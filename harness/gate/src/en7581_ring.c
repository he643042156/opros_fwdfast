// SPDX-License-Identifier: GPL-2.0
/*
 * en7581_ring.c - QDMA descriptor rings and skb_bin buffer plumbing (WP2).
 *
 * This translation unit owns everything between the QDMA engine registers
 * and the WP3 movers:
 *
 *   - allocation/programming of the 32 RX descriptor rings (upstream RX
 *     sizes 1024/128/32), the four CPU-affine TX rings and the two TX
 *     completion-IRQ queues;
 *   - the hardware-forwarding (LMGR) queues backed by the qdma0-buf
 *     reserved-memory window;
 *   - RX buffer posting/refill.  Every buffer is a skb_bin_alloc_buffer()
 *     allocation, DMA-mapped from base + EN7581_RX_DATA_OFFSET (0x40).  The
 *     allocation base is kept in struct en7581_rx_buf so a drop or a ring
 *     teardown frees the exact pointer; the 0x3f port-tag byte and the
 *     0x40 data offset are the design's RX convention (DESIGN 8.1/8.3);
 *   - the exact-base TX buffer release used by WP3's completion path.
 *
 * Fidelity: ring register programming and descriptor layout mirror
 * drivers/net/ethernet/airoha/airoha_eth.c (airoha_qdma_init_rx_queue(),
 * airoha_qdma_fill_rx_queue(), airoha_qdma_init_tx_queue(),
 * airoha_qdma_tx_irq_init(), airoha_qdma_init_hfwd_queues()).  The single
 * intended deviation is the RX buffer source: page_pool is replaced by the
 * frozen packet_hook skb_bin model, and scatter-gather is disabled because
 * one skb_bin buffer always holds a complete frame (one descriptor == one
 * frame, which the WP3 rx mover relies on).
 */
#include <linux/dma-mapping.h>
#include <linux/interrupt.h>
#include <linux/iopoll.h>
#include <linux/log2.h>
#include <linux/math64.h>
#include <linux/netdevice.h>
#include <linux/slab.h>
#include <linux/string.h>

#include "en7581_qdma.h"

/* ------------------------------------------------------------ helpers */

static void en7581_rx_desc_reset(struct en7581_qdma_desc *desc)
{
	WRITE_ONCE(desc->tcp_ts_reply, 0);
	WRITE_ONCE(desc->ctrl, 0);
	WRITE_ONCE(desc->addr, 0);
	WRITE_ONCE(desc->data, 0);
	WRITE_ONCE(desc->msg0, 0);
	WRITE_ONCE(desc->msg1, 0);
	WRITE_ONCE(desc->msg2, 0);
	WRITE_ONCE(desc->msg3, 0);
}

static void en7581_tx_desc_reset(struct en7581_qdma_desc *desc)
{
	u32 val = FIELD_PREP(QDMA_DESC_DONE_MASK, 1);

	WRITE_ONCE(desc->tcp_ts_reply, 0);
	WRITE_ONCE(desc->ctrl, cpu_to_le32(val));
	WRITE_ONCE(desc->addr, 0);
	WRITE_ONCE(desc->data, 0);
	WRITE_ONCE(desc->msg0, 0);
	WRITE_ONCE(desc->msg1, 0);
	WRITE_ONCE(desc->msg2, 0);
	WRITE_ONCE(desc->msg3, 0);
}

/*
 * Number of descriptors posted to the hardware in an RX ring.  The ring is
 * a classic producer/consumer pair of u16 indices kept modulo @ndesc; all
 * upstream RX ring sizes are powers of two, so the mask yields the count.
 */
static inline unsigned int en7581_rx_ring_queued(const struct en7581_rx_ring *rx)
{
	return (unsigned int)((rx->head - rx->tail) & (rx->ndesc - 1));
}

/*
 * Payload capacity of one skb_bin buffer starting at +0x40.  DESIGN 8.1:
 * map min(ksize(buffer), skb_bin_state.max_len) bytes total, less the
 * 0x40-byte headroom that carries the port tag.  ksize() is the hard
 * allocation bound; skb_bin_state.max_len is the size class requested by
 * skb_bin_request() and is what the packet_hook consumers assume.
 */
static unsigned int en7581_rx_map_len(void *base)
{
	unsigned int cap = (unsigned int)ksize(base);
	unsigned int req = READ_ONCE(skb_bin_state.max_len);
	unsigned int len;

	if (!req)
		req = EN7581_SKB_BIN_MIN_PAYLOAD;

	len = min(cap, req);
	if (len <= EN7581_RX_DATA_OFFSET)
		return 0;

	len -= EN7581_RX_DATA_OFFSET;

	return min_t(unsigned int, len, QDMA_DESC_LEN_MASK);
}

/* ----------------------------------------------------------- RX rings */

int en7581_ring_init_rx(struct en7581_qdma *q, unsigned int qid,
			struct net_device *napi_dev)
{
	struct device *dev = q->fp->dev;
	struct en7581_rx_ring *rx;
	dma_addr_t dma;
	unsigned int ndesc, thr;

	if (WARN_ON_ONCE(qid >= EN7581_NUM_RX_RING))
		return -EINVAL;
	if (WARN_ON_ONCE(!napi_dev))
		return -EINVAL;

	rx = &q->rx[qid];
	if (rx->ndesc)
		return -EBUSY;

	ndesc = EN7581_RX_DSCP_NUM(qid);
	if (WARN_ON_ONCE(!is_power_of_2(ndesc)))
		return -EINVAL;

	rx->desc = dmam_alloc_coherent(dev, ndesc * sizeof(*rx->desc), &dma,
				       GFP_KERNEL);
	if (!rx->desc)
		return -ENOMEM;
	if (WARN_ON_ONCE(upper_32_bits(dma)))
		return -EINVAL;

	rx->desc_dma = dma;
	rx->bufs = devm_kcalloc(dev, ndesc, sizeof(*rx->bufs), GFP_KERNEL);
	if (!rx->bufs)
		return -ENOMEM;

	rx->ndesc = ndesc;
	rx->head = 0;
	rx->tail = 0;

	netif_napi_add(napi_dev, &rx->napi, en7581_qdma_rx_napi_poll);
	rx->napi_added = true;

	/* Upstream airoha_qdma_init_rx_queue() register programming. */
	en7581_qdma_wr(q, REG_RX_RING_BASE(qid), lower_32_bits(dma));
	en7581_qdma_rmw(q, REG_RX_RING_SIZE(qid), RX_RING_SIZE_MASK,
			FIELD_PREP(RX_RING_SIZE_MASK, ndesc));

	thr = clamp(ndesc >> 3, 1U, 32U);
	en7581_qdma_rmw(q, REG_RX_RING_SIZE(qid), RX_RING_THR_MASK,
			FIELD_PREP(RX_RING_THR_MASK, thr));
	en7581_qdma_rmw(q, REG_RX_DMA_IDX(qid), RX_RING_DMA_IDX_MASK,
			FIELD_PREP(RX_RING_DMA_IDX_MASK, rx->head));

	/*
	 * No page_pool means no sub-2KiB fragments: every descriptor owns a
	 * whole frame buffer, so receive scatter-gather stays disabled.  This
	 * also guarantees the WP3 mover sees exactly one frame per
	 * descriptor (no QDMA_DESC_MORE_MASK aggregation).
	 */
	en7581_qdma_rmw(q, REG_RX_SCATTER_CFG(qid), RX_RING_SG_EN_MASK, 0);

	return 0;
}

/*
 * Post fresh skb_bin buffers into the free part of RX ring @qid.  Called by
 * qdma_start() for every ring and by the WP3 RX mover at the end of every
 * poll.  Allocation is best effort, like upstream's page_pool fill: on
 * OOM the ring keeps whatever was posted and the next poll retries.
 */
int en7581_qdma_rx_refill(struct en7581_qdma *q, unsigned int qid)
{
	struct device *dev = q->fp->dev;
	struct en7581_rx_ring *rx;
	unsigned int filled = 0;

	if (WARN_ON_ONCE(qid >= EN7581_NUM_RX_RING))
		return 0;

	rx = &q->rx[qid];
	if (!rx->ndesc)
		return 0;

	while (en7581_rx_ring_queued(rx) < rx->ndesc - 1) {
		struct en7581_rx_buf *b = &rx->bufs[rx->head];
		struct en7581_qdma_desc *desc = &rx->desc[rx->head];
		unsigned int idx = rx->head;
		unsigned int len;
		dma_addr_t dma;
		void *base;

		if (unlikely(b->base))
			break;

		base = skb_bin_alloc_buffer(GFP_ATOMIC | __GFP_NOWARN);
		if (!base)
			break;

		/*
		 * The TX completion path recovers the allocation base from an
		 * interior fp_buf address by masking with 0x7ff (DESIGN 8.3).
		 * Refuse a buffer that would break that invariant rather than
		 * risk freeing an interior pointer later.
		 */
		if (unlikely((unsigned long)base & EN7581_SKB_BIN_ALIGN_MASK)) {
			dev_warn_once(dev,
				      "skb_bin buffer %p not 0x%x-aligned, RX slot dropped\n",
				      base, EN7581_SKB_BIN_ALIGN);
			skb_bin_free_buffer(base);
			break;
		}

		len = en7581_rx_map_len(base);
		if (!len) {
			skb_bin_free_buffer(base);
			break;
		}

		dma = dma_map_single(dev, (u8 *)base + EN7581_RX_DATA_OFFSET,
				     len, DMA_FROM_DEVICE);
		if (dma_mapping_error(dev, dma) || upper_32_bits(dma)) {
			skb_bin_free_buffer(base);
			break;
		}

		b->base = base;
		b->dma = dma;
		b->map_len = len;

		WRITE_ONCE(desc->tcp_ts_reply, 0);
		WRITE_ONCE(desc->ctrl,
			   cpu_to_le32(FIELD_PREP(QDMA_DESC_LEN_MASK, len)));
		WRITE_ONCE(desc->addr, cpu_to_le32(lower_32_bits(dma)));
		WRITE_ONCE(desc->data,
			   cpu_to_le32(FIELD_PREP(QDMA_DESC_NEXT_ID_MASK,
						  (idx + 1) & (rx->ndesc - 1))));
		WRITE_ONCE(desc->msg0, 0);
		WRITE_ONCE(desc->msg1, 0);
		WRITE_ONCE(desc->msg2, 0);
		WRITE_ONCE(desc->msg3, 0);

		rx->head = (idx + 1) & (rx->ndesc - 1);
		filled++;
	}

	if (filled)
		en7581_qdma_rx_kick(q, qid);

	return filled;
}

/* Release every buffer of one RX ring and reset it to the empty state. */
void en7581_qdma_rx_drain(struct en7581_qdma *q, unsigned int qid)
{
	struct device *dev = q->fp->dev;
	struct en7581_rx_ring *rx;
	unsigned int i;

	if (WARN_ON_ONCE(qid >= EN7581_NUM_RX_RING))
		return;

	rx = &q->rx[qid];
	if (!rx->ndesc)
		return;

	for (i = 0; i < rx->ndesc; i++) {
		struct en7581_rx_buf *b = &rx->bufs[i];

		if (!b->base)
			continue;

		dma_unmap_single(dev, b->dma, b->map_len, DMA_FROM_DEVICE);
		skb_bin_free_buffer(b->base);
		b->base = NULL;
		b->dma = 0;
		b->map_len = 0;
	}

	for (i = 0; i < rx->ndesc; i++)
		en7581_rx_desc_reset(&rx->desc[i]);

	rx->head = 0;
	rx->tail = 0;

	/* Upstream cleanup: tell the QDMA the ring is empty. */
	en7581_qdma_rmw(q, REG_RX_CPU_IDX(qid), RX_RING_CPU_IDX_MASK,
			FIELD_PREP(RX_RING_CPU_IDX_MASK, rx->head));
	en7581_qdma_rmw(q, REG_RX_DMA_IDX(qid), RX_RING_DMA_IDX_MASK,
			FIELD_PREP(RX_RING_DMA_IDX_MASK, rx->tail));
}

/*
 * WP3 RX completion primitive: sync+unmap slot @idx and return the exact
 * skb_bin base.  The slot bookkeeping is cleared so a teardown cannot free
 * the buffer a second time.
 */
void *en7581_qdma_rx_unmap(struct en7581_qdma *q, unsigned int qid,
			   unsigned int idx)
{
	struct device *dev = q->fp->dev;
	struct en7581_rx_buf *b;
	void *base;

	if (WARN_ON_ONCE(qid >= EN7581_NUM_RX_RING))
		return NULL;
	if (WARN_ON_ONCE(idx >= q->rx[qid].ndesc))
		return NULL;

	b = &q->rx[qid].bufs[idx];
	if (!b->base)
		return NULL;

	dma_sync_single_for_cpu(dev, b->dma, b->map_len, DMA_FROM_DEVICE);
	dma_unmap_single(dev, b->dma, b->map_len, DMA_FROM_DEVICE);

	base = b->base;
	b->base = NULL;
	b->dma = 0;
	b->map_len = 0;

	return base;
}

/* ----------------------------------------------------------- TX rings */

int en7581_ring_init_tx(struct en7581_qdma *q, unsigned int qid)
{
	struct device *dev = q->fp->dev;
	struct en7581_tx_ring *tx;
	dma_addr_t dma;
	unsigned int i;

	if (WARN_ON_ONCE(qid >= EN7581_ACTIVE_TX_RINGS))
		return -EINVAL;

	tx = &q->tx[qid];
	if (tx->ndesc)
		return -EBUSY;

	tx->desc = dmam_alloc_coherent(dev,
				       EN7581_TX_DSCP_NUM * sizeof(*tx->desc),
				       &dma, GFP_KERNEL);
	if (!tx->desc)
		return -ENOMEM;
	if (WARN_ON_ONCE(upper_32_bits(dma)))
		return -EINVAL;

	tx->desc_dma = dma;
	tx->bufs = devm_kcalloc(dev, EN7581_TX_DSCP_NUM, sizeof(*tx->bufs),
				GFP_KERNEL);
	if (!tx->bufs)
		return -ENOMEM;

	spin_lock_init(&tx->lock);

	for (i = 0; i < EN7581_TX_DSCP_NUM; i++)
		en7581_tx_desc_reset(&tx->desc[i]);

	tx->ndesc = EN7581_TX_DSCP_NUM;
	tx->head = 0;
	tx->tail = 0;
	tx->queued = 0;

	/* xmit ring drop default setting (upstream init_tx_queue). */
	en7581_qdma_rmw(q, REG_TX_RING_BLOCKING(qid), 0,
			TX_RING_IRQ_BLOCKING_TX_DROP_EN_MASK);

	en7581_qdma_wr(q, REG_TX_RING_BASE(qid), lower_32_bits(dma));
	en7581_qdma_rmw(q, REG_TX_CPU_IDX(qid), TX_RING_CPU_IDX_MASK,
			FIELD_PREP(TX_RING_CPU_IDX_MASK, tx->head));
	en7581_qdma_rmw(q, REG_TX_DMA_IDX(qid), TX_RING_DMA_IDX_MASK,
			FIELD_PREP(TX_RING_DMA_IDX_MASK, tx->tail));

	return 0;
}

int en7581_ring_init_tx_irq(struct en7581_qdma *q, unsigned int id,
			    struct net_device *napi_dev)
{
	struct device *dev = q->fp->dev;
	struct en7581_tx_irq *irq;
	dma_addr_t dma;
	unsigned int size;

	if (WARN_ON_ONCE(id >= EN7581_NUM_TX_IRQ))
		return -EINVAL;
	if (WARN_ON_ONCE(!napi_dev))
		return -EINVAL;

	irq = &q->tx_irq[id];
	if (irq->size)
		return -EBUSY;

	size = EN7581_IRQ_QUEUE_LEN(id);
	irq->q = dmam_alloc_coherent(dev, size * sizeof(*irq->q), &dma,
				     GFP_KERNEL);
	if (!irq->q)
		return -ENOMEM;
	if (WARN_ON_ONCE(upper_32_bits(dma)))
		return -EINVAL;

	memset(irq->q, 0xff, size * sizeof(*irq->q));
	irq->dma = dma;
	irq->size = size;

	netif_napi_add_tx(napi_dev, &irq->napi, en7581_qdma_tx_napi_poll);
	irq->napi_added = true;

	en7581_qdma_wr(q, REG_TX_IRQ_BASE(id), lower_32_bits(dma));
	en7581_qdma_rmw(q, REG_TX_IRQ_CFG(id), TX_IRQ_DEPTH_MASK,
			FIELD_PREP(TX_IRQ_DEPTH_MASK, size));
	en7581_qdma_rmw(q, REG_TX_IRQ_CFG(id), TX_IRQ_THR_MASK,
			FIELD_PREP(TX_IRQ_THR_MASK, 1));

	return 0;
}

/* WP3 TX completion primitive: unmap and free the buffer in slot @idx. */
void en7581_qdma_tx_release(struct en7581_qdma *q, unsigned int qid,
			    unsigned int idx)
{
	struct device *dev = q->fp->dev;
	struct en7581_tx_buf *b;
	void *base;

	if (WARN_ON_ONCE(qid >= EN7581_ACTIVE_TX_RINGS))
		return;
	if (WARN_ON_ONCE(idx >= q->tx[qid].ndesc))
		return;

	b = &q->tx[qid].bufs[idx];
	if (!b->base && !b->dma && !b->fpb.buf)
		return;

	/*
	 * Prefer the exact base the mover recorded; fall back to the design's
	 * fp_buf-word convention when only the tagged word was stored.  Both
	 * resolve to the skb_bin allocation base, never to an interior
	 * address.
	 */
	base = b->base;
	if (!base && b->fpb.buf)
		base = en7581_fp_buf_base(&b->fpb);

	if (b->dma && b->len)
		dma_unmap_single(dev, b->dma, b->len, DMA_TO_DEVICE);
	if (base)
		skb_bin_free_buffer(base);

	memset(b, 0, sizeof(*b));
}

void en7581_qdma_tx_drain(struct en7581_qdma *q, unsigned int qid)
{
	struct en7581_tx_ring *tx;
	unsigned int i;

	if (WARN_ON_ONCE(qid >= EN7581_ACTIVE_TX_RINGS))
		return;

	tx = &q->tx[qid];
	if (!tx->ndesc)
		return;

	spin_lock_bh(&tx->lock);

	for (i = 0; i < tx->ndesc; i++)
		en7581_qdma_tx_release(q, qid, i);

	for (i = 0; i < tx->ndesc; i++)
		en7581_tx_desc_reset(&tx->desc[i]);

	tx->head = 0;
	tx->tail = 0;
	tx->queued = 0;

	en7581_qdma_rmw(q, REG_TX_CPU_IDX(qid), TX_RING_CPU_IDX_MASK,
			FIELD_PREP(TX_RING_CPU_IDX_MASK, tx->head));
	en7581_qdma_rmw(q, REG_TX_DMA_IDX(qid), TX_RING_DMA_IDX_MASK,
			FIELD_PREP(TX_RING_DMA_IDX_MASK, tx->tail));

	spin_unlock_bh(&tx->lock);
}

/* ------------------------------------------------ hardware-forward queues */

/*
 * LMGR / hardware-forwarding queues, mirroring
 * airoha_qdma_init_hfwd_queues().  The backend itself never uses the PPE
 * forwarding path in phase 1, but the QDMA block comes out of reset with
 * the LMGR uninitialised; the upstream driver always programs it, and the
 * qdma0-buf reserved-memory window exists on this board for exactly these
 * buffers.
 *
 * QDMA0 uses 2 KiB payloads and the "qdma0-buf" 32 MiB window; the number
 * of descriptors is derived from the reserved region, like upstream.  If
 * the DT has no window, a coherent 2 KiB x 2048 buffer is allocated.
 */
int en7581_ring_init_hfwd(struct en7581_qdma *q)
{
	struct en7581_fp *fp = q->fp;
	struct device *dev = fp->dev;
	unsigned int id = (unsigned int)(q - fp->qdma);
	u32 buf_size, num_desc = EN7581_HW_DSCP_NUM;
	dma_addr_t buf_dma = 0, desc_dma;
	void *desc_mem;
	u32 status;
	int ret;

	if (WARN_ON_ONCE(id >= EN7581_NUM_QDMA))
		return -EINVAL;

	buf_size = id ? EN7581_MAX_PACKET_SIZE / 2 : EN7581_MAX_PACKET_SIZE;

	if (fp->qdma_buf[id].present && fp->qdma_buf[id].size) {
		u64 n;

		if (upper_32_bits(fp->qdma_buf[id].base))
			return -EINVAL;

		buf_dma = fp->qdma_buf[id].base;
		n = div_u64((u64)fp->qdma_buf[id].size, buf_size);
		if (!n || n > HW_FWD_DESC_NUM_MASK)
			return -EINVAL;
		num_desc = (u32)n;
	} else {
		size_t size = (size_t)buf_size * num_desc;
		void *mem;

		mem = dmam_alloc_coherent(dev, size, &buf_dma, GFP_KERNEL);
		if (!mem)
			return -ENOMEM;
		if (WARN_ON_ONCE(upper_32_bits(buf_dma)))
			return -EINVAL;
	}

	en7581_qdma_wr(q, REG_FWD_BUF_BASE, lower_32_bits(buf_dma));

	/*
	 * The descriptor array is devm-managed and only used by the LMGR
	 * hardware; nothing in the backend reads it, so the pointer is kept
	 * local.  It is released when the platform device is detached.
	 */
	desc_mem = dmam_alloc_coherent(dev,
				       (size_t)num_desc *
				       sizeof(struct en7581_qdma_fwd_desc),
				       &desc_dma, GFP_KERNEL);
	if (!desc_mem)
		return -ENOMEM;
	if (WARN_ON_ONCE(upper_32_bits(desc_dma)))
		return -EINVAL;

	en7581_qdma_wr(q, REG_FWD_DSCP_BASE, lower_32_bits(desc_dma));

	/* QDMA0: 2 KiB payload.  QDMA1 (WP8): 1 KiB payload. */
	en7581_qdma_rmw(q, REG_HW_FWD_DSCP_CFG,
			HW_FWD_DSCP_PAYLOAD_SIZE_MASK,
			FIELD_PREP(HW_FWD_DSCP_PAYLOAD_SIZE_MASK, !!id));
	en7581_qdma_rmw(q, REG_FWD_DSCP_LOW_THR, FWD_DSCP_LOW_THR_MASK,
			FIELD_PREP(FWD_DSCP_LOW_THR_MASK, 128));
	en7581_qdma_rmw(q, REG_LMGR_INIT_CFG,
			LMGR_INIT_START | LMGR_SRAM_MODE_MASK |
			HW_FWD_DESC_NUM_MASK,
			FIELD_PREP(HW_FWD_DESC_NUM_MASK, num_desc) |
			LMGR_INIT_START | LMGR_SRAM_MODE_MASK);

	ret = read_poll_timeout(en7581_qdma_rr, status,
				!(status & LMGR_INIT_START), USEC_PER_MSEC,
				30 * USEC_PER_MSEC, true, q,
				REG_LMGR_INIT_CFG);
	if (ret)
		dev_warn(dev, "QDMA%u LMGR init timeout (%u desc)\n", id,
			 num_desc);

	return ret;
}
