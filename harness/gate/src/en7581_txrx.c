// SPDX-License-Identifier: GPL-2.0
/*
 * en7581_txrx.c - EN7581 QDMA packet movers, doorbell and commit upkeep (WP3).
 *
 * This translation unit implements the packet movers promised by the WP3
 * contract in en7581_qdma.h:
 *
 *	en7581_qdma_rx_process()  RX completion ring walker
 *	en7581_qdma_tx_process()  TX completion-queue walker
 *	en7581_tx_skb()           master/management slow skb transmit
 *	en7581_tx_fast()          ndo_fast_path_xmit fp_buf enqueue
 *	en7581_tx_commit()        idempotent ndo_xmit_commit callback
 *
 * Register and descriptor layouts come from en7581_regs.h.  The TX message
 * encoding is the design's (DESIGN 9.1):
 *
 *	msg0 CHAN=qid/8, QUEUE=qid%8, SP_TAG=(tpid<<8)|(1<<port)
 *	msg1 FPORT=FE_PSE_PORT_GDM1, METER=0x7f, NBOQ=0
 *
 * RX buffer ownership (the mandatory WP3 analysis, see
 * NOTES_EN7581_WP3.md): every RX buffer is an skb_bin_alloc_buffer()
 * allocation whose exact base WP2 stores in en7581_rx_buf.base.  The
 * backend itself only ever frees that base (drop, error, TX completion).
 * The buffer is handed to the frozen layer in the established convention:
 *
 *	GDM1/GSW: port byte at base+0x3f, fp_buf = base+0x3f / len+1,
 *		  switch_rx_fast() pulls the byte back to base+0x40;
 *	GDM4:	  fp_buf = base+0x40 / len,
 *		  fast_path_rx_noinvalidate_nostats().
 *
 * Frozen packet_hook consumers free fp_buf_addr(fpb) with a plain kfree()
 * (skb_bin.c skb_bin_free_buffer(), mask ignored), so every consumer free
 * of an RX buffer is interior.  No backend-side offset can change that: the
 * GSW tag pull alone guarantees at least +0x40, and VLAN/PPPoE/MPLS handlers
 * pull further.  This is documented as a frozen-layer defect in the WP3
 * notes; the movers keep the design offsets so a corrected free path (mask
 * 0x7ff) recovers the exact base at any pull depth.
 *
 * The TX doorbell is rung inside en7581_tx_fast() for every frame: the
 * frozen packet_hook drains its per-CPU ndo_xmit_commit list only inside
 * fast_path_start_xmit(), while the forwarding path is fast_path_tx() ->
 * ndo_fast_path_xmit().  A deferred kick would never run for forwarded
 * frames (DESIGN 9.3 / risk 4).  ndo_xmit_commit is therefore an idempotent
 * no-op; the device is still appended to the frozen per-CPU commit list so
 * the documented contract holds, and en7581_tx_commit_purge() removes it
 * before teardown.
 */
#include <linux/bits.h>
#include <linux/compiler.h>
#include <linux/dma-mapping.h>
#include <linux/etherdevice.h>
#include <linux/if_ether.h>
#include <linux/irqflags.h>
#include <linux/kernel.h>
#include <linux/module.h>
#include <linux/netdevice.h>
#include <linux/percpu.h>
#include <linux/skbuff.h>
#include <linux/smp.h>
#include <linux/string.h>
#include <linux/types.h>
#include <linux/unaligned.h>

#include "en7581_fp.h"
#include "en7581_qdma.h"
#include "en7581_gsw.h"
#include "en7581_txrx.h"

/* TX queue selection: one CPU-affine ring per master queue (DESIGN 9.1). */
static inline unsigned int en7581_tx_qid(void)
{
	return smp_processor_id() & (EN7581_ACTIVE_TX_RINGS - 1);
}

/* TPID selector for a frame that carries an 0x8100/0x88a8 header at +12. */
static u8 en7581_tx_tpid(const void *frame, unsigned int len)
{
	u16 proto;

	if (len < EN7581_MTK_TPID_OFFSET + 2)
		return EN7581_MTK_TPID_UNTAGGED;

	proto = get_unaligned_be16((const u8 *)frame + EN7581_MTK_TPID_OFFSET);
	if (proto == ETH_P_8021Q)
		return EN7581_MTK_TPID_8100;
	if (proto == ETH_P_8021AD)
		return EN7581_MTK_TPID_88A8;
	return EN7581_MTK_TPID_UNTAGGED;
}

/* --------------------------------------------------- frozen commit list */

/*
 * Append @dev to this CPU's frozen packet_hook commit list, once.  The list
 * holds at most FP_XMIT_SWITCHED_MAX entries; it is only drained by
 * fast_path_start_xmit()'s fp_xmit_commit_flush(), so skipping an append
 * when full is harmless: our commit callback is a no-op and the doorbell
 * was already rung in enqueue.
 */
static void en7581_tx_commit_append(struct net_device *dev)
{
	struct fp_state *fps;
	unsigned long flags;
	unsigned int i, count;

	if (!dev)
		return;

	/*
	 * en7581_tx_commit_purge() rewrites remote per-CPU lists from an IPI.
	 * IRQs are disabled here so the purge callback can never interrupt a
	 * half-finished append on this CPU.
	 */
	local_irq_save(flags);
	fps = this_cpu_ptr(&per_cpu_fp_state);
	count = READ_ONCE(fps->xmit_switched_count);
	if (count < FP_XMIT_SWITCHED_MAX) {
		for (i = 0; i < count; i++)
			if (fps->xmit_switched[i] == dev)
				goto out;

		fps->xmit_switched[count] = dev;
		WRITE_ONCE(fps->xmit_switched_count, count + 1);
	}
out:
	local_irq_restore(flags);
}

static void en7581_tx_commit_purge_cpu(void *info)
{
	struct fp_state *fps = this_cpu_ptr(&per_cpu_fp_state);
	struct net_device *dev = info;
	unsigned int i, n, out = 0;

	n = READ_ONCE(fps->xmit_switched_count);
	if (n > FP_XMIT_SWITCHED_MAX)
		n = FP_XMIT_SWITCHED_MAX;

	for (i = 0; i < n; i++) {
		struct net_device *entry = fps->xmit_switched[i];

		if (entry == dev)
			continue;
		fps->xmit_switched[out++] = entry;
	}
	for (i = out; i < FP_XMIT_SWITCHED_MAX; i++)
		fps->xmit_switched[i] = NULL;

	WRITE_ONCE(fps->xmit_switched_count, out);
}

void en7581_tx_commit_purge(void)
{
	struct en7581_fp *fp = READ_ONCE(en7581_fp);

	if (!fp || !fp->master)
		return;

	on_each_cpu(en7581_tx_commit_purge_cpu, fp->master, 1);
}

/* -------------------------------------------------------------- TX core */

/*
 * en7581_tx_enqueue - build one QDMA TX descriptor and ring the doorbell.
 *
 * Consumes the buffer on every path: it is either handed to the device (1)
 * or freed through @base and an error is returned.  @base is the exact
 * skb_bin allocation base, never an interior pointer.
 *
 * @port is stored in the slot bookkeeping only: EN7581_TX_PORT_UNACCOUNTED
 * tells the completion walker that switch.ko did not push a mac tx-ring
 * slot for this frame and switch_tx() must not be called for it.
 */
static int en7581_tx_enqueue(struct en7581_fp *fp, struct fp_buf *fpb,
			     void *base, u32 sp_tag, u8 port, u8 tpid)
{
	struct en7581_qdma *q;
	struct en7581_tx_ring *tx;
	struct en7581_tx_buf *b;
	struct en7581_qdma_desc *desc;
	struct en7581_txrx_stats *st = en7581_txrx_stats_this_cpu();
	struct device *dma_dev;
	void *addr;
	unsigned int len;
	unsigned int max_len;
	unsigned int qid, idx;
	dma_addr_t dma;

	if (!fp || !fpb || !base)
		return -EINVAL;
	if (!fp->mac || !fp->mac->dev || !fp->dev)
		goto drop;

	addr = fp_buf_addr(fpb);
	len = fp_buf_len(fpb);
	dma_dev = fp->dev;

	if (len < ETH_HLEN || len > 0xffff)
		goto drop;

	max_len = READ_ONCE(skb_bin_state.max_len);
	if (!max_len)
		max_len = EN7581_SKB_BIN_MIN_PAYLOAD;
	if (len > max_len)
		goto drop;

	/*
	 * The GSW never sees a runt.  The skb_bin class always has room
	 * (>= max_len + 0x180 bytes); the frame starts at base + 0x40 (or
	 * later after header pulls), still inside the allocation.
	 */
	if (len < ETH_ZLEN) {
		memset((u8 *)addr + len, 0, ETH_ZLEN - len);
		len = ETH_ZLEN;
	}

	q = &fp->qdma[EN7581_QDMA0];
	qid = en7581_tx_qid();
	tx = &q->tx[qid];
	if (!tx->ndesc)
		goto drop;

	spin_lock_bh(&tx->lock);
	if (en7581_tx_ring_free(tx) == 0) {
		spin_unlock_bh(&tx->lock);
		st->tx_ring_full++;
		goto drop;
	}

	idx = tx->head;
	desc = &tx->desc[idx];

	dma = dma_map_single(dma_dev, addr, len, DMA_TO_DEVICE);
	if (dma_mapping_error(dma_dev, dma) || upper_32_bits(dma)) {
		spin_unlock_bh(&tx->lock);
		st->tx_map_errors++;
		goto drop;
	}

	b = &tx->bufs[idx];
	memset(b, 0, sizeof(*b));
	b->fpb = *fpb;
	b->base = base;
	b->dma = dma;
	b->len = (u16)len;
	b->port = port;
	b->tpid = tpid;

	WRITE_ONCE(desc->tcp_ts_reply, 0);
	WRITE_ONCE(desc->addr, cpu_to_le32(lower_32_bits(dma)));
	WRITE_ONCE(desc->data,
		   cpu_to_le32(FIELD_PREP(QDMA_DESC_NEXT_ID_MASK,
					  (idx + 1) & (tx->ndesc - 1))));
	WRITE_ONCE(desc->msg0,
		   cpu_to_le32(FIELD_PREP(QDMA_ETH_TXMSG_CHAN_MASK,
					  EN7581_QDMA_CHAN(qid)) |
			       FIELD_PREP(QDMA_ETH_TXMSG_QUEUE_MASK,
					  EN7581_QDMA_QUEUE(qid)) |
			       FIELD_PREP(QDMA_ETH_TXMSG_SP_TAG_MASK, sp_tag)));
	WRITE_ONCE(desc->msg1,
		   cpu_to_le32(FIELD_PREP(QDMA_ETH_TXMSG_FPORT_MASK,
					  EN7581_PSE_PORT_GDM1) |
			       FIELD_PREP(QDMA_ETH_TXMSG_METER_MASK,
					  EN7581_QDMA_METER_NONE)));
	WRITE_ONCE(desc->msg2, cpu_to_le32(0xffff));
	WRITE_ONCE(desc->msg3, 0);
	/* DONE is written back by the QDMA engine; enqueue stores length only. */
	WRITE_ONCE(desc->ctrl,
		   cpu_to_le32(FIELD_PREP(QDMA_DESC_LEN_MASK, len)));

	tx->head = (idx + 1) & (tx->ndesc - 1);
	tx->queued++;

	/*
	 * Ring the doorbell while the producer lock is held: with more CPUs
	 * than rings (or a vCPU pair sharing a ring) an unlocked kick could
	 * publish an older head after another CPU published a newer one.
	 */
	en7581_qdma_tx_kick(q, qid);
	spin_unlock_bh(&tx->lock);

	st->tx_packets++;
	st->tx_bytes += len;
	return 1;

drop:
	skb_bin_free_buffer(base);
	st->tx_drops++;
	return -ENOSPC;
}

/* ------------------------------------------------------------- RX mover */

static void en7581_rx_drop_frame(struct en7581_txrx_stats *st, void *base,
				 enum en7581_rx_drop_reason reason)
{
	/* Backend drop paths always free the exact skb_bin allocation base. */
	skb_bin_free_buffer(base);
	st->rx_drops[reason]++;
}

/*
 * en7581_qdma_rx_process - consume up to @budget completed RX descriptors.
 *
 * The RX ring is owned exclusively by its NAPI context, so no lock is
 * needed.  Runs with the descriptor fields and the mapped capacity sampled
 * before en7581_qdma_rx_unmap() clears the slot.  Always republishes the
 * producer index via en7581_qdma_rx_refill(), even when the budget was
 * exhausted (#WP2 contract).
 */
int en7581_qdma_rx_process(struct en7581_rx_ring *rx, int budget)
{
	struct en7581_qdma *q = en7581_rx_ring_qdma(rx);
	struct en7581_txrx_stats *st;
	struct switch_mac *mac;
	struct en7581_fp *fp;
	unsigned int qid;
	int done = 0;

	if (!q || !rx || !rx->ndesc || budget <= 0)
		return 0;

	fp = q->fp;
	if (!fp)
		return 0;

	qid = en7581_rx_ring_qid(q, rx);
	mac = fp->mac;
	st = en7581_txrx_stats_this_cpu();

	while (done < budget) {
		unsigned int slot = rx->tail;
		struct en7581_qdma_desc *desc = &rx->desc[slot];
		struct fp_buf fpb;
		u32 ctrl, msg0, msg1, len, cap, sport, sptag;
		void *base;

		/*
		 * A free slot keeps the ctrl word of its previous ownership,
		 * DONE bit included, until refill() reprograms it.  The DONE
		 * bit alone therefore cannot bound the walk once the posted
		 * descriptors are exhausted (budget 64 > the 32-slot rings);
		 * a slot without a buffer is not owned by the hardware and
		 * must never be consumed.  This is the same stale-DONE hazard
		 * the reference driver carries; the backend closes it here.
		 */
		if (unlikely(!READ_ONCE(rx->bufs[slot].base)))
			break;

		ctrl = le32_to_cpu(READ_ONCE(desc->ctrl));
		if (!(ctrl & QDMA_DESC_DONE_MASK))
			break;
		dma_rmb();

		msg0 = le32_to_cpu(READ_ONCE(desc->msg0));
		msg1 = le32_to_cpu(READ_ONCE(desc->msg1));
		cap = READ_ONCE(rx->bufs[slot].map_len);

		base = en7581_qdma_rx_unmap(q, qid, slot);
		rx->tail = (slot + 1) & (rx->ndesc - 1);
		done++;

		if (unlikely(!base)) {
			st->rx_drops[EN7581_RX_DROP_NO_BUFFER]++;
			continue;
		}

		/*
		 * Scatter-gather is disabled on every ring, so an oversized
		 * frame is reported as an overflow DROP instead of being
		 * split into descriptors the one-frame-per-slot mover would
		 * mistake for separate frames.
		 */
		if (ctrl & QDMA_DESC_DROP_MASK) {
			en7581_rx_drop_frame(st, base,
					     EN7581_RX_DROP_DESC_OVERFLOW);
			continue;
		}
		if (msg0 & QDMA_ETH_RXMSG_CRC_ERR_MASK) {
			en7581_rx_drop_frame(st, base, EN7581_RX_DROP_CRC);
			continue;
		}
		if (msg0 & QDMA_ETH_RXMSG_RUNT_MASK) {
			en7581_rx_drop_frame(st, base, EN7581_RX_DROP_RUNT);
			continue;
		}
		if (msg0 & QDMA_ETH_RXMSG_LONG_MASK) {
			en7581_rx_drop_frame(st, base, EN7581_RX_DROP_LONG);
			continue;
		}
		if (ctrl & QDMA_DESC_MORE_MASK) {
			en7581_rx_drop_frame(st, base, EN7581_RX_DROP_MORE);
			continue;
		}

		len = FIELD_GET(QDMA_DESC_LEN_MASK, ctrl);
		if (!len || len > cap || len >= 0xffff) {
			/* 0xffff cannot be carried as len+1 in fp_buf_set(). */
			en7581_rx_drop_frame(st, base,
					     EN7581_RX_DROP_BAD_LEN);
			continue;
		}

		sport = FIELD_GET(QDMA_ETH_RXMSG_SPORT_MASK, msg1);

		if (sport >= EN7581_SPORT_GDM1_MIN &&
		    sport <= EN7581_SPORT_GDM1_MAX) {
			/* GSW frame: the front-panel port arrives in SPTAG. */
			if (unlikely(!mac)) {
				en7581_rx_drop_frame(st, base,
						     EN7581_RX_DROP_NO_NETDEV);
				continue;
			}

			sptag = FIELD_GET(QDMA_ETH_RXMSG_SPTAG, msg0);
			*(u8 *)((u8 *)base + EN7581_RX_TAG_OFFSET) =
				(u8)(sptag & 0x7);
			fp_buf_set(&fpb,
				   (u8 *)base + EN7581_RX_TAG_OFFSET,
				   (u16)(len + 1));
			switch_rx_fast(mac, &fpb);

			st->rx_packets++;
			st->rx_bytes += len;
		} else if (sport == EN7581_SPORT_GDM4_ETH ||
			   sport == EN7581_SPORT_GDM4_USB) {
			struct net_device *eth =
				fp->eth_gdm[EN7581_GDM4_IDX - 1];

			if (unlikely(!eth)) {
				en7581_rx_drop_frame(st, base,
						     EN7581_RX_DROP_NO_NETDEV);
				continue;
			}

			fp_buf_set(&fpb,
				   (u8 *)base + EN7581_RX_DATA_OFFSET,
				   (u16)len);
			dev_sw_netstats_rx_add(eth, len);
			fast_path_rx_noinvalidate_nostats(eth, &fpb);

			st->rx_packets++;
			st->rx_bytes += len;
		} else {
			/*
			 * GDM2/PON (0x02..0x04), GDM3/PCIe and reserved
			 * source ports are not part of phase 1.
			 */
			en7581_rx_drop_frame(st, base,
					     EN7581_RX_DROP_UNKNOWN_SPORT);
		}
	}

	en7581_qdma_rx_refill(q, qid);
	return done;
}

/* ------------------------------------------------------------- TX mover */

/*
 * en7581_qdma_tx_process - reap up to @budget TX completion entries.
 *
 * The queue length reported in REG_IRQ_STATUS is authoritative: a valid
 * completion for TX ring 0 / descriptor 255 encodes to 0x000000ff and must
 * not be mistaken for the 0xff sentinel (WP2 risk 12).  Entries outside the
 * reported length are never read.  The slot is only released when its
 * descriptor reports DONE or DROP.
 *
 * The WP2 NAPI wrapper acknowledges REG_IRQ_CLEAR_LEN with the return value
 * and re-arms the TX interrupt; the mover never touches those registers.
 */
int en7581_qdma_tx_process(struct en7581_tx_irq *irq, int budget)
{
	struct en7581_qdma *q = en7581_tx_irq_qdma(irq);
	struct en7581_txrx_stats *st;
	struct switch_mac *mac;
	unsigned int counts[EN7581_ACTIVE_TX_RINGS] = { 0 };
	unsigned int id, head, queued;
	u32 status;
	int done = 0;

	if (!q || !irq || !irq->q || !irq->size || budget <= 0)
		return 0;

	mac = q->fp ? q->fp->mac : NULL;
	st = en7581_txrx_stats_this_cpu();
	id = en7581_tx_irq_id(q, irq);
	status = en7581_qdma_tx_irq_status(q, id);
	head = FIELD_GET(IRQ_HEAD_IDX_MASK, status) % irq->size;
	queued = FIELD_GET(IRQ_ENTRY_LEN_MASK, status);
	if (queued > irq->size)
		queued = irq->size;

	while (queued && done < budget) {
		struct en7581_tx_ring *tx;
		struct en7581_tx_buf *b;
		struct en7581_qdma_desc *desc;
		u32 val, ctrl;
		unsigned int qid, idx;
		u8 port;

		val = READ_ONCE(irq->q[head]);
		dma_rmb();
		WRITE_ONCE(irq->q[head], 0xff);
		head = (head + 1) % irq->size;
		queued--;
		done++;

		qid = FIELD_GET(IRQ_RING_IDX_MASK, val);
		idx = FIELD_GET(IRQ_DESC_IDX_MASK, val);
		if (qid >= EN7581_ACTIVE_TX_RINGS) {
			st->tx_irq_invalid++;
			continue;
		}

		tx = &q->tx[qid];
		if (!tx->ndesc || idx >= tx->ndesc) {
			st->tx_irq_invalid++;
			continue;
		}

		spin_lock_bh(&tx->lock);
		if (!tx->queued) {
			spin_unlock_bh(&tx->lock);
			st->tx_irq_invalid++;
			continue;
		}

		desc = &tx->desc[idx];
		ctrl = le32_to_cpu(READ_ONCE(desc->ctrl));
		if (!(ctrl & QDMA_DESC_DONE_MASK) &&
		    !(ctrl & QDMA_DESC_DROP_MASK)) {
			/* Completion entry raced the descriptor writeback. */
			spin_unlock_bh(&tx->lock);
			st->tx_irq_invalid++;
			continue;
		}

		b = &tx->bufs[idx];
		if (!b->base && !b->dma && !b->fpb.buf) {
			/* Stale completion for a slot that owns nothing. */
			spin_unlock_bh(&tx->lock);
			st->tx_irq_invalid++;
			continue;
		}
		port = b->port;
		if (ctrl & QDMA_DESC_DROP_MASK)
			st->tx_hw_drops[qid]++;

		en7581_qdma_tx_release(q, qid, idx);
		tx->tail = (idx + 1) & (tx->ndesc - 1);
		tx->queued--;
		spin_unlock_bh(&tx->lock);

		st->tx_completed[qid]++;
		if (port != EN7581_TX_PORT_UNACCOUNTED)
			counts[qid]++;
	}

	if (mac) {
		unsigned int i;

		for (i = 0; i < EN7581_ACTIVE_TX_RINGS; i++)
			if (counts[i])
				switch_tx(mac, i, counts[i]);
	}

	return done;
}

/* -------------------------------------------------------- slow skb path */

/*
 * en7581_tx_skb - master/CPU-conduit slow transmit (ndo_start_xmit).
 *
 * Copies the skb into a fresh skb_bin buffer at +0x40, picks the management
 * flood tag (DESIGN 9.5) and hands the frame to the common enqueue.  The
 * skb is consumed on every return path and the buffer is either queued or
 * freed exactly.  No switch.ko port ring slot is pushed for this path, so
 * the completion walker skips switch_tx() for it.
 */
int en7581_tx_skb(struct net_device *dev, struct sk_buff *skb)
{
	struct en7581_fp *fp = READ_ONCE(en7581_fp);
	struct en7581_txrx_stats *st;
	struct fp_dev_pcpu_stats *fst;
	struct fp_buf fpb;
	unsigned int len;
	void *base;
	u8 tpid;
	u32 tag;
	int ret;

	if (!skb)
		return -EINVAL;

	st = en7581_txrx_stats_this_cpu();

	if (!fp || !fp->mac || !fp->mac->dev)
		goto drop;

	if (!dev)
		dev = fp->master;

	len = skb->len;
	if (!len || len > 0xffff)
		goto drop;

	base = skb_bin_alloc_buffer(GFP_ATOMIC | __GFP_NOWARN);
	if (!base)
		goto drop;

	if (skb_copy_bits(skb, 0, (u8 *)base + EN7581_RX_DATA_OFFSET, len) < 0) {
		skb_bin_free_buffer(base);
		goto drop;
	}

	/* Mirror switch.ko's slow path: pad before signalling the length. */
	if (len < ETH_ZLEN) {
		memset((u8 *)base + EN7581_RX_DATA_OFFSET + len, 0,
		       ETH_ZLEN - len);
		len = ETH_ZLEN;
	}

	tpid = en7581_tx_tpid((u8 *)base + EN7581_RX_DATA_OFFSET, len);
	tag = EN7581_SP_TAG(tpid, EN7581_TX_FLOOD_PORT_MASK);

	fp_buf_set(&fpb, (u8 *)base + EN7581_RX_DATA_OFFSET, (u16)len);
	ret = en7581_tx_enqueue(fp, &fpb, base, tag,
				EN7581_TX_PORT_UNACCOUNTED, tpid);

	if (ret > 0) {
		en7581_tx_commit_append(dev);
		if (dev->fp.stats) {
			fst = this_cpu_ptr(dev->fp.stats);
			fst->sp_tx_packet++;
			fst->sp_tx_byte += len;
		}
	} else if (dev->fp.stats) {
		fst = this_cpu_ptr(dev->fp.stats);
		fst->tx_drop++;
	}

	dev_kfree_skb_any(skb);
	return ret;

drop:
	dev_kfree_skb_any(skb);
	st->tx_drops++;
	return -EINVAL;
}

/* -------------------------------------------------------- fast fp_buf TX */

/*
 * en7581_tx_fast - ndo_fast_path_xmit body (packet_hook / switch.ko).
 *
 * The per-CPU latch was filled by WP4's port_xmit_fast() immediately before
 * this call; its SP_TAG selects the GSW egress port and TPID.  The doorbell
 * is rung inside enqueue, so a frame forwarded through fast_path_tx() is
 * transmitted even though packet_hook never runs its commit flush on that
 * path.
 */
int en7581_tx_fast(struct net_device *dev, struct fp_buf *fpb)
{
	struct en7581_fp *fp = READ_ONCE(en7581_fp);
	u8 port = EN7581_TX_PORT_UNACCOUNTED;
	u8 tpid = EN7581_MTK_TPID_UNTAGGED;
	void *base;
	u32 tag;
	int ret;

	if (!fpb)
		return -EINVAL;
	/* A descriptor with no address cannot own a buffer to free. */
	if (!(fpb->buf & FP_BUF_ADDR_MASK))
		return -EINVAL;

	base = en7581_fp_buf_base(fpb);

	/* The frame is owned by this path even after a module teardown race. */
	if (unlikely(!fp)) {
		skb_bin_free_buffer(base);
		return -ENODEV;
	}

	tag = en7581_gsw_tx_tag_value();
	if (tag) {
		port = en7581_gsw_tx_tag_port();
		tpid = en7581_gsw_tx_tag_tpid();
	} else {
		/*
		 * Not reached through switch.ko's port path (no {port,tpid}
		 * latch).  Fall back to the management flood map so a
		 * master-originated fast frame still has a destination; it is
		 * not switch-accounted and the completion walker skips
		 * switch_tx() for it.
		 */
		tpid = en7581_tx_tpid(fp_buf_addr(fpb), fp_buf_len(fpb));
		tag = EN7581_SP_TAG(tpid, EN7581_TX_FLOOD_PORT_MASK);
	}

	ret = en7581_tx_enqueue(fp, fpb, base, tag, port, tpid);
	if (ret > 0)
		en7581_tx_commit_append(dev ? dev : fp->master);

	return ret;
}

/*
 * en7581_tx_commit - idempotent ndo_xmit_commit.
 *
 * Every frame was kicked when its descriptor was published, so there is
 * never a pending doorbell to flush.  The callback exists for the frozen
 * per-CPU commit contract and may run any number of times.
 */
int en7581_tx_commit(struct net_device *dev)
{
	(void)dev;
	return 0;
}
