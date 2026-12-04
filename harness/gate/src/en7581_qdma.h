/* SPDX-License-Identifier: GPL-2.0 */
/*
 * en7581_qdma.h - private WP2 interface for the EN7581 QDMA engine.
 *
 * This header is shared by en7581_qdma.c (engine, IRQ banks, NAPI,
 * start/stop) and en7581_ring.c (descriptor rings, skb_bin buffers, door
 * bells).  It also carries the small surface that WP3's movers
 * (en7581_txrx.c) consume; see the "WP3 contract" block at the bottom.
 *
 * The register-level ABI lives in the frozen en7581_fp.h / en7581_regs.h;
 * nothing here may redefine it.  The only constants added are the IRQ-bank
 * pin maps and the QDMA interrupt-register indices that the upstream driver
 * keeps in airoha_eth.h (outside the frozen register map), plus WP2-private
 * limits.
 */
#ifndef _EN7581_QDMA_H
#define _EN7581_QDMA_H

#include "en7581_fp.h"

/*
 * Phase 1 owns QDMA0 only (LAN).  QDMA1 is the PON block and belongs to
 * WP8; en7581_qdma_init() deliberately leaves it un-programmed.
 */
#define EN7581_QDMA0			0

/*
 * Four CPU-affine TX rings feed the four master queues of the frozen
 * switch_type queue map (design section 9.1 / open decision 6).  The
 * en7581_tx_ring array keeps the upstream-sized 32 slots so a later wave
 * can widen this without touching en7581_fp.h; rings >= this count are
 * never initialised (ndesc stays 0 and every walker skips them).
 */
#define EN7581_ACTIVE_TX_RINGS		4

/*
 * skb_bin allocation granularity assumed by the design (DESIGN section
 * 8.3): every skb_bin_alloc_buffer() result is at least 2 KiB and 2 KiB
 * aligned, so an interior fp_buf address can be rounded down to its
 * allocation base.  kmalloc caches of 2 KiB and larger have power-of-two
 * object sizes, and each object is placed at a multiple of that size from
 * a page-aligned slab.  en7581_qdma_rx_fill() rejects (and frees) any
 * buffer that violates the assumption instead of risking a bad kfree().
 */
#define EN7581_SKB_BIN_ALIGN		0x800
#define EN7581_SKB_BIN_ALIGN_MASK	(EN7581_SKB_BIN_ALIGN - 1)

/* Fallback payload when skb_bin_state.max_len has not been requested yet. */
#define EN7581_SKB_BIN_MIN_PAYLOAD	0x5ee

/* Name of the dummy netdev that owns the NAPI instances (upstream name is
 * "qdma_eth"; keep the backend prefix so it is obvious who created it).
 */
#define EN7581_QDMA_NAPI_NAME		"en7581_qdma"

/* QDMA interrupt-register indices, upstream airoha_eth.h QDMA_INT_REG_*. */
enum en7581_qdma_int_reg {
	EN7581_QDMA_INT_REG_IDX0,
	EN7581_QDMA_INT_REG_IDX1,
	EN7581_QDMA_INT_REG_IDX2,
	EN7581_QDMA_INT_REG_IDX3,
	EN7581_QDMA_INT_REG_IDX4,
	EN7581_QDMA_INT_REG_MAX,
};

/*
 * RX completion pins per IRQ bank, upstream airoha_eth.h.  A ring is
 * serviced by the bank whose map contains its bit; the RX NAPI poll
 * re-enables the ring's done-interrupt in every such bank.
 */
#define EN7581_RX_IRQ0_BANK_PIN_MASK	0x0000839f
#define EN7581_RX_IRQ1_BANK_PIN_MASK	0xffe00000
#define EN7581_RX_IRQ2_BANK_PIN_MASK	0x00000020
#define EN7581_RX_IRQ3_BANK_PIN_MASK	0x00000040

static inline u32 en7581_rx_irq_bank_pin_mask(int bank)
{
	switch (bank) {
	case 0:
		return EN7581_RX_IRQ0_BANK_PIN_MASK;
	case 1:
		return EN7581_RX_IRQ1_BANK_PIN_MASK;
	case 2:
		return EN7581_RX_IRQ2_BANK_PIN_MASK;
	case 3:
		return EN7581_RX_IRQ3_BANK_PIN_MASK;
	default:
		return 0;
	}
}

/* ------------------------------------------------------- ring helpers */

/* en7581_ring.c: allocation / programming of one descriptor ring. */
int en7581_ring_init_rx(struct en7581_qdma *q, unsigned int qid,
			struct net_device *napi_dev);
int en7581_ring_init_tx(struct en7581_qdma *q, unsigned int qid);
int en7581_ring_init_tx_irq(struct en7581_qdma *q, unsigned int id,
			    struct net_device *napi_dev);
int en7581_ring_init_hfwd(struct en7581_qdma *q);

/* NAPI poll wrappers implemented in en7581_qdma.c, registered above. */
int en7581_qdma_rx_napi_poll(struct napi_struct *napi, int budget);
int en7581_qdma_tx_napi_poll(struct napi_struct *napi, int budget);

/*
 * Fill every free RX slot of @qid with a fresh skb_bin buffer, DMA-map it
 * from base + EN7581_RX_DATA_OFFSET and publish the producer index.
 * Returns the number of buffers posted.  WP3 calls this at the end of every
 * RX poll (see the contract below); qdma_start() calls it for all rings.
 */
int en7581_qdma_rx_refill(struct en7581_qdma *q, unsigned int qid);

/* Tear a ring down (unmap/free every buffer, reset descriptors/indices). */
void en7581_qdma_rx_drain(struct en7581_qdma *q, unsigned int qid);
void en7581_qdma_tx_drain(struct en7581_qdma *q, unsigned int qid);

/*
 * WP3 completion primitives.
 *
 * en7581_qdma_rx_unmap() syncs and unmaps slot @idx of RX ring @qid and
 * returns the exact skb_bin allocation base (or NULL when the slot is
 * empty).  The caller owns the buffer from that point: it may write the
 * port byte at base + 0x3f and hand base + 0x3f / len + 1 to
 * switch_rx_fast(), or hand base + 0x40 / len to
 * fast_path_rx_noinvalidate_nostats().
 *
 * en7581_qdma_tx_release() unmaps and frees the buffer recorded in TX ring
 * @qid slot @idx.  The base is derived from the exact fp_buf word stored by
 * the TX mover (rounded down to the skb_bin alignment, never from a
 * speculative pointer), so every free is allocation-exact.
 */
void *en7581_qdma_rx_unmap(struct en7581_qdma *q, unsigned int qid,
			   unsigned int idx);
void en7581_qdma_tx_release(struct en7581_qdma *q, unsigned int qid,
			    unsigned int idx);

/* ------------------------------------------------------ misc accessors */

/* Map a ring/tx-irq pointer back to its owning QDMA block. */
static inline struct en7581_qdma *
en7581_ring_to_qdma(const void *ring)
{
	struct en7581_fp *fp = READ_ONCE(en7581_fp);
	uintptr_t p = (uintptr_t)ring, start;
	struct en7581_qdma *q;
	int i;

	if (!fp)
		return NULL;

	for (i = 0; i < EN7581_NUM_QDMA; i++) {
		q = &fp->qdma[i];
		start = (uintptr_t)&q->rx[0];
		if (p >= start && p < start + sizeof(q->rx))
			return q;
		start = (uintptr_t)&q->tx[0];
		if (p >= start && p < start + sizeof(q->tx))
			return q;
		start = (uintptr_t)&q->tx_irq[0];
		if (p >= start && p < start + sizeof(q->tx_irq))
			return q;
	}

	return NULL;
}

static inline unsigned int
en7581_rx_ring_qid(const struct en7581_qdma *q,
		   const struct en7581_rx_ring *rx)
{
	return (unsigned int)(rx - q->rx);
}

static inline unsigned int
en7581_tx_ring_qid(const struct en7581_qdma *q,
		   const struct en7581_tx_ring *tx)
{
	return (unsigned int)(tx - q->tx);
}

static inline struct en7581_qdma *
en7581_rx_ring_qdma(const struct en7581_rx_ring *rx)
{
	return en7581_ring_to_qdma(rx);
}

static inline struct en7581_qdma *
en7581_tx_irq_qdma(const struct en7581_tx_irq *irq)
{
	return en7581_ring_to_qdma(irq);
}

static inline unsigned int
en7581_tx_irq_id(const struct en7581_qdma *q,
		 const struct en7581_tx_irq *irq)
{
	return (unsigned int)(irq - q->tx_irq);
}

/* TX ring space check for the WP3 enqueue path. */
static inline unsigned int
en7581_tx_ring_free(const struct en7581_tx_ring *tx)
{
	return tx->ndesc - 1 - tx->queued;
}

static inline bool en7581_tx_ring_full(const struct en7581_tx_ring *tx)
{
	return en7581_tx_ring_free(tx) == 0;
}

/*
 * Doorbells.  Both indices are free-running u16 values; the hardware
 * register takes the low 16 bits.  writel() already orders the descriptor
 * stores against the MMIO write on arm64 (__iowmb), matching the upstream
 * airoha_qdma_rmw() sequence.
 */
static inline void en7581_qdma_tx_kick(struct en7581_qdma *q,
				       unsigned int qid)
{
	struct en7581_tx_ring *tx = &q->tx[qid];

	en7581_qdma_rmw(q, REG_TX_CPU_IDX(qid), TX_RING_CPU_IDX_MASK,
			FIELD_PREP(TX_RING_CPU_IDX_MASK, tx->head));
}

static inline void en7581_qdma_rx_kick(struct en7581_qdma *q,
				       unsigned int qid)
{
	struct en7581_rx_ring *rx = &q->rx[qid];

	en7581_qdma_rmw(q, REG_RX_CPU_IDX(qid), RX_RING_CPU_IDX_MASK,
			FIELD_PREP(RX_RING_CPU_IDX_MASK, rx->head));
}

/* TX completion-queue status (WP3 reads head/length from this). */
static inline u32 en7581_qdma_tx_irq_status(struct en7581_qdma *q,
					    unsigned int id)
{
	return en7581_qdma_rr(q, REG_IRQ_STATUS(id));
}

/*
 * Turn an interior fp_buf address into its skb_bin allocation base using
 * the design's 0x800 alignment convention.  Every RX buffer posted by this
 * module satisfies it; TX movers must use this (or store the base directly
 * when they allocate a fresh buffer with skb_bin_alloc_buffer()).
 */
static inline void *en7581_fp_buf_base(const struct fp_buf *fpb)
{
	return (void *)((unsigned long)fp_buf_addr(fpb) &
			~(unsigned long)EN7581_SKB_BIN_ALIGN_MASK);
}

/* ----------------------------------------------------------- WP3 contract
 *
 * WP3 implements these two movers in en7581_txrx.c.  WP2 registers its NAPI
 * poll wrappers with them; the wrappers own napi_complete(), the interrupt
 * re-arms and the TX completion-queue acknowledgement, so the movers only
 * touch descriptors, buffers and the switch accounting.
 *
 * int en7581_qdma_rx_process(struct en7581_rx_ring *rx, int budget)
 *   - consume up to @budget descriptors whose QDMA_DESC_DONE_MASK is set;
 *   - per descriptor: remember desc->ctrl/msg0/msg1 and the capacity
 *     rx->bufs[rx->tail].map_len (en7581_qdma_rx_unmap() clears it), then
 *     compute slot = rx->tail, call en7581_qdma_rx_unmap(q, qid, slot) to
 *     get the exact base (this syncs/unmaps the buffer), advance
 *     rx->tail = (rx->tail + 1) % rx->ndesc;
 *   - clamp the frame length to that capacity; a mismatch means the ring
 *     was programmed with a stale buffer and must be dropped;
 *   - GSW (GDM1): *(u8 *)(base + 0x3f) = sptag & 0x7;
 *     fp_buf_set(&fpb, base + 0x3f, len + 1); switch_rx_fast(mac, &fpb);
 *   - GDM4: fp_buf_set(&fpb, base + 0x40, len);
 *     dev_sw_netstats_rx_add(eth1, len);
 *     fast_path_rx_noinvalidate_nostats(eth1, &fpb);
 *   - frames with QDMA_DESC_DROP_MASK (RX overflow), CRC/runt/long errors,
 *     unknown SPORT or length 0: unmap, free the base with
 *     skb_bin_free_buffer(), count a drop;
 *   - always finish with en7581_qdma_rx_refill(q, qid) so the producer
 *     index is republished even when the budget was exhausted;
 *   - return the number of descriptors consumed.
 *
 * int en7581_qdma_tx_process(struct en7581_tx_irq *irq, int budget)
 *   - read status = en7581_qdma_tx_irq_status(q, id);
 *     head = FIELD_GET(IRQ_HEAD_IDX_MASK, status) % irq->size,
 *     queued = FIELD_GET(IRQ_ENTRY_LEN_MASK, status);
 *   - consume up to @budget entries; each entry is
 *     FIELD_GET(IRQ_RING_IDX_MASK, val) = tx ring id and
 *     FIELD_GET(IRQ_DESC_IDX_MASK, val) = descriptor index; mark the entry
 *     0xff, read desc->ctrl, ignore slots whose DONE/DROP bits are clear;
 *   - call en7581_qdma_tx_release(q, qid, index), then account the
 *     completion into the per-queue count that switch_tx(mac, qid, count)
 *     consumes (design section 9.4: one switch_tx() per run per queue);
 *   - return the number of entries consumed.  Do NOT write
 *     REG_IRQ_CLEAR_LEN or re-enable the interrupt: the WP2 NAPI wrapper
 *     performs both from the return value.
 *
 * The mover must hold the ring lock (tx->lock, spin_lock_bh) while it
 * manipulates the TX ring; RX descriptors are owned exclusively by their
 * NAPI context.
 */
int en7581_qdma_rx_process(struct en7581_rx_ring *rx, int budget);
int en7581_qdma_tx_process(struct en7581_tx_irq *irq, int budget);

#endif /* _EN7581_QDMA_H */
