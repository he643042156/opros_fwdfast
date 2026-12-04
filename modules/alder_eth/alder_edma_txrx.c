// SPDX-License-Identifier: GPL-2.0
/*
 * alder_edma_txrx.c - MikroTik alder_eth EDMA RX/TX fast-path movers.
 *
 * Vendor: RouterOS 7.26beta7 arm64 alder_eth.ko (Linux 5.6.3)
 * Target: Linux 6.18.60, board XG-040G-MD (IPQ9574 / Alder)
 *
 * Recovered functions (Ghidra image base 0x100000, .text at 0x100390):
 *	0x1043b8 edma_alder_switch_port_xmit_fast
 *	0x104084 edma_switch_xmit_fast
 *	0x10409c edma_standalone_xmit_fast
 *	0x1040a0 edma_alder_switch_xmit_fast
 *	0x104338 edma_standalone_start_xmit
 *	0x104e88 edma_clean_rx
 *	0x1056a8 edma_clean_tx
 *	0x105960 edma_ring_xmit_fast
 *	0x105678 edma_xmit_commit
 * folded: 0x105480 readl, 0x1054a0/0x104e18 buffer free, 0x1054f0 and
 *	0x105588 doorbell + queue-wake, 0x1058c8 ring reclaim, 0x105c70
 *	atomic queue stop, 0x105c88/0x105c90 per-CPU helpers.
 *
 * Adaptations required by the P0 contract and by 6.18:
 *  - buffer allocation uses skb_bin_alloc_buffer(gfp)/skb_bin_free_buffer()
 *    (the vendor skb_bin recycle handshake is not ported, P0 rule 5);
 *  - DMA uses dma_map_single()/dma_unmap_single() plus
 *    dma_sync_single_for_cpu()/for_device() on the WP6 rings instead of the
 *    vendor's manual virt_to_phys + cache maintenance (P0 rule 6);
 *  - the TX descriptor is built with the vendor layout verified from the
 *    disassembly: word +0x10 = 0x20000000 | (port << 16), +0x14 = frame
 *    length (WP6's header comment swaps these two fields; the instructions
 *    are authoritative);
 *  - the vendor per-CPU txdesc ring record names are inverted vs WP6's
 *    alder_edma.h accessors: +0x2a is the software producer, +0x2c the
 *    cached hardware consumer.  WP7 uses local accessors and leaves the
 *    frozen header untouched.
 */
#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/types.h>
#include <linux/slab.h>
#include <linux/io.h>
#include <linux/delay.h>
#include <linux/dma-mapping.h>
#include <linux/netdevice.h>
#include <linux/skbuff.h>
#include <linux/etherdevice.h>
#include <linux/rtnetlink.h>
#include <linux/smp.h>
#include <asm/barrier.h>

#include "alder_eth.h"
#include "alder_edma.h"
#include "alder_ppe.h"
#include "alder_wp5.h"
#include "alder_wp7.h"
#include "fwdfast.h"
#include "switch.h"

/* ------------------------------------------------------- register blocks */
/* TXDESC ring: producer doorbell +0x1004, hardware consumer +0x1008. */
#define EDMA_TXDESC_PRODUCER	0x1004
#define EDMA_TXDESC_CONSUMER	0x1008
/* TXCMPL ring: hardware producer +0x79004, software consumer +0x79008. */
#define EDMA_TXCMPL_PRODUCER	0x79004
#define EDMA_TXCMPL_CONSUMER	0x79008
/* RXFILL ring: software producer +0x29004, hardware consumer +0x29008. */
#define EDMA_RXFILL_PRODUCER	0x29004
#define EDMA_RXFILL_CONSUMER	0x29008
/* RXDESC ring: hardware producer +0x39004, software consumer +0x39008. */
#define EDMA_RXDESC_PRODUCER	0x39004
#define EDMA_RXDESC_CONSUMER	0x39008

#define EDMA_TXDESC_DESC_SIZE	0x20
#define EDMA_TXCMPL_DESC_SIZE	0x10
#define EDMA_RXFILL_DESC_SIZE	0x10
#define EDMA_RXDESC_DESC_SIZE	0x20
#define EDMA_RING_REC_SIZE	0x40

/* Vendor TX descriptor, 0x20 bytes. */
struct edma_txdesc {
	u32	addr;		/* +0x00 buffer DMA address (low 32) */
	u32	pad_04;
	u32	buf_index;	/* +0x08 buffer-table slot */
	u32	pad_0c;
	u32	port_flags;	/* +0x10 0x20000000 | port << 16 */
	u32	frame_len;	/* +0x14 frame length */
	u32	pad_18[2];
};
static_assert(sizeof(struct edma_txdesc) == EDMA_TXDESC_DESC_SIZE);

/* Vendor RX descriptor, hardware written. */
struct edma_rxdesc {
	u32	pad_00[4];
	u32	status;		/* +0x10 0x2xxx: PPE port tag in bits 11:0 */
	u32	length;		/* +0x14 frame length, bits 17:0 */
	u32	pad_18[2];
};
static_assert(sizeof(struct edma_rxdesc) == EDMA_RXDESC_DESC_SIZE);

/* Vendor rxfill descriptor, one per RX slot. */
struct edma_rxfill_desc {
	u32	addr;		/* +0x00 payload DMA address (low 32) */
	u32	len;		/* +0x04 mapped length << 16 */
	u32	index;		/* +0x08 slot */
	u32	pad_0c;
};
static_assert(sizeof(struct edma_rxfill_desc) == EDMA_RXFILL_DESC_SIZE);

/* ------------------------------- vendor txdesc-record field accessors */
/* WP6's header labels these the other way around; see the file comment. */
static inline u16 *edma_txdesc_producer(struct alder_edma_txdesc_ring *r)
{
	return (u16 *)((u8 *)r + 0x2a);
}

static inline u16 *edma_txdesc_cached_consumer(struct alder_edma_txdesc_ring *r)
{
	return (u16 *)((u8 *)r + 0x2c);
}

static inline u8 *edma_txdesc_switched(struct alder_edma_txdesc_ring *r)
{
	return (u8 *)r + 0x2f;
}

static inline u32 edma_rd32(u32 off)
{
	return readl((u8 __iomem *)alder_edma_base + off);
}

static inline void edma_wr32(u32 off, u32 val)
{
	writel(val, (u8 __iomem *)alder_edma_base + off);
}

/* Per-CPU port/iso context latched by the switch port_xmit_fast hook. */
static DEFINE_PER_CPU(u32, edma_port_num);
static DEFINE_PER_CPU(u32, edma_vsi_num);

/* --------------------------------------------------------------------- */
/* helpers                                                               */

static inline u16 edma_ring_mask(u16 entries)
{
	return (u16)(entries - 1);
}

static struct alder_edma_txdesc_ring *
edma_txdesc_rec(struct alder_edma_hw *hw, u32 slot)
{
	if (!hw->txdesc_ring_mem || slot >= hw->txdesc.count)
		return NULL;
	return (struct alder_edma_txdesc_ring *)
		((u8 *)hw->txdesc_ring_mem + (size_t)slot * EDMA_RING_REC_SIZE);
}

static struct alder_edma_txcmpl_ring *
edma_txcmpl_rec(struct alder_edma_hw *hw, u32 slot)
{
	if (!hw->txcmpl_ring_mem || slot >= hw->txcmpl.count)
		return NULL;
	return (struct alder_edma_txcmpl_ring *)
		((u8 *)hw->txcmpl_ring_mem + (size_t)slot * EDMA_RING_REC_SIZE);
}

/* Mirrors WP6's edma_rx_buffer_len(); the helper itself is file-static. */
static u32 edma_rx_buffer_len(void)
{
	struct skb_bin_pcpu *bin = this_cpu_ptr(&per_cpu_skb_bin);
	u32 len = READ_ONCE(bin->max_len);

	if (!len)
		len = READ_ONCE(skb_bin_state.max_len);
	/* packet_hook's SKB_BIN_MIN_LEN is 0x5ee + 0x180. */
	return len ? len : 0x5ee;
}

/*
 * edma_tx_wake - vendor FUN_001054f0: release TX queue space after a
 * completion batch.
 *
 * For switch modes (variant != -1) the vendor tail-calls switch.ko's
 * switch_tx(), which pops the per-queue completed port ids and wakes the
 * port netdev queues.  In standalone mode (variant == -1) it refreshes the
 * cached txdesc consumer and wakes the data-plane queue when at least 32
 * slots became available.
 */
static void edma_tx_wake(struct switch_mac *mac, u32 q, int count)
{
	struct alder_edma_txdesc_ring *rec;
	struct netdev_queue *txq;
	u16 entries, mask, producer, cons;
	u32 rid;

	if (!mac || count <= 0)
		return;

	if (mac->variant != (u32)-1) {
		switch_tx(mac, q, count);
		return;
	}

	if (!mac->dev || q >= mac->dev->num_tx_queues)
		return;

	rec = edma_txdesc_rec(&edma_hw, q);
	if (!rec || !rec->entries)
		return;
	entries = rec->entries;
	mask = edma_ring_mask(entries);
	txq = netdev_get_tx_queue(mac->dev, q);
	if (!test_bit(__QUEUE_STATE_DRV_XOFF, &txq->state))
		return;

	rid = rec->index;
	cons = (u16)(edma_rd32(rid * 0x1000 + EDMA_TXDESC_CONSUMER) & mask);
	*edma_txdesc_cached_consumer(rec) = cons;
	producer = *edma_txdesc_producer(rec);

	if ((((u16)(cons - 1) - producer) & mask) > 0x1f)
		netif_tx_wake_queue(txq);
}

/*
 * edma_tx_kick - vendor FUN_00105588: publish the TX ring tail.
 *
 * Refresh the cached consumer from the hardware register, ring the txdesc
 * producer doorbell, then stop the queue when fewer than nine slots remain
 * (standalone mode only).  @clear_switched mirrors the vendor's flags bit0:
 * edma_xmit_commit() passes true and clears the per-ring commit latch.
 */
static void edma_tx_kick(struct alder_edma_hw *hw, u32 cpu,
			 struct switch_mac *mac, bool clear_switched)
{
	struct alder_edma_txdesc_ring *rec = edma_txdesc_rec(hw, cpu);
	struct netdev_queue *txq;
	u16 entries, mask, producer, cons;
	u32 rid;

	if (!rec || !rec->desc || !rec->entries)

		return;

	entries = rec->entries;
	mask = edma_ring_mask(entries);
	rid = rec->index;

	cons = (u16)(edma_rd32(rid * 0x1000 + EDMA_TXDESC_CONSUMER) & mask);
	*edma_txdesc_cached_consumer(rec) = cons;

	dsb(st);
	producer = *edma_txdesc_producer(rec);
	edma_wr32(rid * 0x1000 + EDMA_TXDESC_PRODUCER, producer);

	/* Stop this queue when the ring is within eight slots of full. */
	if (mac && mac->variant == (u32)-1 && mac->dev &&
	    cpu < mac->dev->num_tx_queues) {
		txq = netdev_get_tx_queue(mac->dev, cpu);
		if (!test_bit(__QUEUE_STATE_DRV_XOFF, &txq->state) &&
		    (((u16)(cons - 1) - producer) & mask) <= 8)
			netif_tx_stop_queue(txq);
	}

	if (clear_switched)
		*edma_txdesc_switched(rec) = 0;
}

/*
 * edma_tx_reclaim - vendor FUN_00105538: reclaim completions inline when the
 * producer slot is still owned by the hardware.  Runs under local_bh_disable
 * exactly like the vendor (0x200 added to preempt_count around clean_tx and
 * the doorbell).
 */
static void edma_tx_reclaim(struct alder_edma_hw *hw, u32 cpu,
			    struct switch_mac *mac)
{
	struct alder_edma_txcmpl_ring *cmpl = edma_txcmpl_rec(hw, cpu);

	if (!cmpl)
		return;

	local_bh_disable();
	edma_clean_tx(hw, cmpl);
	edma_tx_kick(hw, cpu, mac, false);
	local_bh_enable();
}

static void edma_tx_unmap(struct alder_edma_hw *hw, u32 rel, u32 slot)
{
	struct alder_edma_txdesc_ring *tr = edma_txdesc_rec(hw, rel);
	struct edma_txdesc *td;

	if (!tr || !tr->desc || slot >= tr->entries)
		return;
	td = (struct edma_txdesc *)((u8 *)tr->desc +
				    (size_t)slot * EDMA_TXDESC_DESC_SIZE);
	if (!td->addr || !td->frame_len)
		return;

	dma_unmap_single(&hw->pdev->dev, (dma_addr_t)td->addr,
			 td->frame_len, DMA_TO_DEVICE);
}

/* --------------------------------------------------------------------- */
/* TX completion                                                         */

/*
 * edma_clean_tx - vendor 0x1056a8.
 *
 * Walk the hardware TX completion ring, release each completed buffer,
 * unmap its DMA address (6.18 addition) and batch the per-device queue
 * wakeups exactly like the vendor.  Returns the number of completions.
 */
int edma_clean_tx(struct alder_edma_hw *hw,
		  struct alder_edma_txcmpl_ring *ring)
{
	struct net_device *batch_dev = NULL;
	struct edma_txcmpl_desc_local {
		u32 buf_index;
		u32 status[3];
	};
	u32 rid, rel, processed = 0;
	u16 entries, producer, consumer;
	int batch = 0;

	if (!hw || !ring || !hw->pdev || !ring->desc)
		return 0;

	entries = ring->entries;
	if (entries < 2)
		return 0;

	rid = ring->index;
	producer = (u16)(edma_rd32(rid * 0x1000 + EDMA_TXCMPL_PRODUCER) &
			 0xffff);
	consumer = (u16)(edma_rd32(rid * 0x1000 + EDMA_TXCMPL_CONSUMER) &
			 0xffff);
	if (producer == consumer)
		return 0;

	rel = rid - hw->txcmpl.start;
	if (rel >= hw->txcmpl.count)
		return 0;

	while (consumer != producer) {
		struct edma_txcmpl_desc_local *d =
			(struct edma_txcmpl_desc_local *)((u8 *)ring->desc +
				(size_t)consumer * EDMA_TXCMPL_DESC_SIZE);
		/* The vendor loads the full 64-bit completion word and
		 * rejects anything >= entries, so a non-zero status word in
		 * the upper half is treated as an invalid store index too.
		 */
		u64 word = *(u64 *)(void *)d;
		u32 buf_index = (u32)word;

		if (word >= entries) {
			if (net_ratelimit())
				alder_pr_err("%s:error: Invalid TXCMPL store index %llu",
					     __func__, (unsigned long long)buf_index);
		} else {
			void **slotp = alder_edma_txdesc_buf_slot(hw, rel,
								  buf_index);
			u8 *portp = alder_edma_txdesc_port_slot(hw, rel,
								buf_index);
			unsigned long tagged = (unsigned long)*slotp;
			u8 port = *portp;

			*slotp = NULL;
			*portp = 0;

			if (!tagged) {
				if (net_ratelimit())
					alder_pr_err("%s:error: Empty buf reference",
						     __func__);
			} else {
				void *buf = (void *)((tagged & FP_BUF_ADDR_MASK) |
						     FP_BUF_ADDR_EXT);

				edma_tx_unmap(hw, rel, buf_index);
				skb_bin_free_buffer(buf);

				if (!port || port > ipq->port_num) {
					if (net_ratelimit())
						alder_pr_err("%s:error: Invalid port %d",
							     __func__, port);
				} else {
					struct net_device *nd =
						alder_edma_lead(hw)->netdev[port - 1];

					if (!nd) {
						/* ADAPTED: vendor would batch a NULL
						 * device; skip the wakeup instead.
						 */
					} else if (nd != batch_dev) {
						if (batch && batch_dev)
							edma_tx_wake(netdev_priv(batch_dev),
								     rel, batch);
						batch_dev = nd;
						batch = 1;
					} else {
						batch++;
					}
				}
			}
		}

		consumer = (u16)((consumer + 1) & edma_ring_mask(entries));
		processed++;
	}

	if (batch && batch_dev)
		edma_tx_wake(netdev_priv(batch_dev), rel, batch);

	dsb(st);
	edma_wr32(rid * 0x1000 + EDMA_TXCMPL_CONSUMER, consumer);

	return (int)processed;
}

/* --------------------------------------------------------------------- */
/* TX enqueue                                                            */

/*
 * edma_ring_xmit_fast - vendor 0x105960.
 *
 * Build one 0x20-byte txdesc from a tagged fp_buf, map the payload for DMA,
 * advance the per-CPU producer and append the data-plane net_device to the
 * packet_hook per-CPU commit list once per ring burst (latch at +0x2f,
 * cleared by edma_xmit_commit()).  Returns 1 when the frame was queued,
 * 0 when it was dropped.
 */
static int edma_ring_xmit_fast(struct switch_mac *mac, struct fp_buf *fpb,
			       u32 port, u32 vsi)
{
	struct alder_edma_hw *hw = &edma_hw;
	struct alder_edma_txdesc_ring *rec;
	struct fp_state *fps;
	struct edma_txdesc *d;
	struct device *dma_dev;
	unsigned long tagged;
	void *buf, **slotp;
	u8 *portp;
	u16 entries, mask, producer, cons, slot;
	u32 cpu, rid, len;
	dma_addr_t dma;

	(void)vsi;	/* vendor passes it but 0x105960 never reads it */

	if (!fpb)
		return 0;
	buf = fp_buf_addr(fpb);
	tagged = (unsigned long)fpb->buf;
	if (!mac || !mac->dev || !hw->pdev || !hw->txdesc_ring_mem) {
		skb_bin_free_buffer(buf);
		return 0;
	}

	dma_dev = &hw->pdev->dev;
	cpu = raw_smp_processor_id();
	/* ADAPTED: the vendor indexes the ring array by CPU unguarded. */
	if (cpu >= hw->txdesc.count)
		cpu = 0;

	len = fp_buf_len(fpb);

	/* The vendor accounts the frame before the ring-space check. */
	dev_sw_netstats_tx_add(mac->dev, 1, len);

	rec = edma_txdesc_rec(hw, cpu);
	if (!rec || !rec->desc || !rec->entries) {
		skb_bin_free_buffer(buf);
		return 0;
	}

	entries = rec->entries;
	mask = edma_ring_mask(entries);
	rid = rec->index;
	producer = *edma_txdesc_producer(rec);
	cons = *edma_txdesc_cached_consumer(rec);
	slot = (u16)(producer & mask);
	slotp = alder_edma_txdesc_buf_slot(hw, cpu, slot);

	/* Full ring, or a stale buffer in the target slot: reclaim inline. */
	if (((u16)((producer + 1) & mask) == cons) || *slotp)
		edma_tx_reclaim(hw, cpu, mac);

	if (*slotp) {
		if (net_ratelimit())
			alder_pr_err("%s:error: store %d buffer %d is not empty %p",
				     __func__, rid, slot, *slotp);
		skb_bin_free_buffer(buf);
		return 0;
	}

	/* Store the canonical (sign-extended) buffer VA in the WP6 table. */
	*slotp = (void *)((tagged & FP_BUF_ADDR_MASK) | FP_BUF_ADDR_EXT);
	portp = alder_edma_txdesc_port_slot(hw, cpu, slot);
	*portp = (u8)port;

	d = (struct edma_txdesc *)((u8 *)rec->desc +
				   (size_t)slot * EDMA_TXDESC_DESC_SIZE);
	if (!d) {
		if (net_ratelimit())
			alder_pr_err("%s:error: txpdesc == NULL!", __func__);
		*slotp = NULL;
		*portp = 0;
		skb_bin_free_buffer(buf);
		return 0;
	}

	memset(d, 0, sizeof(*d));

	dma = dma_map_single(dma_dev, buf, len, DMA_TO_DEVICE);
	if (dma_mapping_error(dma_dev, dma) || upper_32_bits(dma)) {
		if (net_ratelimit())
			alder_pr_err("%s:error: skb_bin_alloc_buffer() failed",
				     __func__);
		*slotp = NULL;
		*portp = 0;
		skb_bin_free_buffer(buf);
		return 0;
	}

	d->addr = lower_32_bits(dma);
	d->buf_index = slot;
	d->port_flags = 0x20000000u | ((port & 0xfff) << 16);
	d->frame_len = len;

	dma_wmb();

	producer = (u16)((producer + 1) & mask);
	*edma_txdesc_producer(rec) = producer;

	/*
	 * P0 rule 2: append the device once per ring burst.  The vendor
	 * leaves the list bounded only by the per-CPU hardware queue depth;
	 * packet_hook's list is 16 entries, so if it is already full kick the
	 * doorbell immediately rather than overrun it.
	 */
	if (!*edma_txdesc_switched(rec)) {
		*edma_txdesc_switched(rec) = 1;
		fps = this_cpu_ptr(&per_cpu_fp_state);
		if (fps->xmit_switched_count < FP_XMIT_SWITCHED_MAX)
			fps->xmit_switched[fps->xmit_switched_count++] =
				mac->dev;
		else
			edma_tx_kick(hw, cpu, mac, true);
	}

	return 1;
}

/* --------------------------------------------------------------------- */
/* vendor ndo_fast_path_xmit wrappers                                    */

/*
 * 0x1043b8.  switch.ko's port_xmit_fast hook latches the PPE port id (and
 * the isolation-context flag shifted to bit 3) for the data-plane xmit that
 * follows immediately in switch_port_xmit_fast().
 */
int edma_alder_switch_port_xmit_fast(struct switch_port *port,
				     struct fp_buf *fpb, void *iso_ctx)
{
	(void)fpb;
	this_cpu_write(edma_port_num, port ? (u32)port->id : 0);
	this_cpu_write(edma_vsi_num, iso_ctx ? 8u : 0u);
	return 0;
}

/* 0x1040a0 */
int edma_alder_switch_xmit_fast(struct net_device *dev, struct fp_buf *fpb)
{
	struct switch_mac *mac = netdev_priv(dev);

	return edma_ring_xmit_fast(mac, fpb, this_cpu_read(edma_port_num),
				   this_cpu_read(edma_vsi_num));
}

/* 0x104084 */
int edma_switch_xmit_fast(struct net_device *dev, struct fp_buf *fpb)
{
	struct switch_mac *mac = netdev_priv(dev);
	u32 port = *(u32 *)((u8 *)mac + 0x5340) + 1;

	return edma_ring_xmit_fast(mac, fpb, port, 0);
}

/* 0x10409c: the vendor's standalone entry is an alias of the switch one. */
int edma_standalone_xmit_fast(struct net_device *dev, struct fp_buf *fpb)
{
	struct switch_mac *mac = netdev_priv(dev);
	u32 port = *(u32 *)((u8 *)mac + 0x5340) + 1;

	return edma_ring_xmit_fast(mac, fpb, port, 0);
}

/*
 * 0x105678.  packet_hook drains the per-CPU xmit_switched[] list after the
 * transmit and through NAPI; each entry's ndo_xmit_commit rings the doorbell
 * of the txdesc ring owned by the current CPU.
 */
int edma_xmit_commit(struct net_device *dev)
{
	struct switch_mac *mac = dev ? netdev_priv(dev) : NULL;
	u32 cpu = raw_smp_processor_id();

	if (!alder_edma_base || !edma_hw.txdesc_ring_mem)
		return 0;
	if (cpu >= edma_hw.txdesc.count)
		cpu = 0;

	edma_tx_kick(&edma_hw, cpu, mac, true);
	return 0;
}

/*
 * 0x104338.  Standalone-mode ndo_start_xmit: pad short frames to ETH_ZLEN
 * (the vendor's 0x3c) and hand the skb to packet_hook.  The vendor bumps
 * skb->len/truesize directly; 6.18 uses skb_put() after __skb_pad().
 */
int edma_standalone_start_xmit(struct sk_buff *skb, struct net_device *dev)
{
	unsigned int pad;

	if (skb->len < ETH_ZLEN) {
		pad = ETH_ZLEN - skb->len;
		if (__skb_pad(skb, pad, true))
			return 1;
		skb_put(skb, pad);
	}

	(void)fast_path_start_xmit(skb, dev);
	return 0;
}

/* --------------------------------------------------------------------- */
/* RX completion                                                         */

/*
 * edma_clean_rx - vendor 0x104e88.
 *
 * For every completed rxdesc entry: sync the DMA buffer for the CPU, build
 * the tagged fp_buf, unmap it (6.18 replacement for the vendor's manual
 * invalidation), and hand it to the switch fast path (alder variant: the PPE
 * port byte is prepended into the 0x40-byte headroom) or to packet_hook
 * directly (standalone).  Then re-post consumed buffers to the rxfill ring.
 *
 * The vendor performs two passes over the completion range (invalidate,
 * then process); WP7 syncs and processes each descriptor in one pass, which
 * is observationally equivalent and simpler.  Budget semantics and the
 * register writes are unchanged.
 */
unsigned int edma_clean_rx(struct alder_edma_hw *hw,
			   struct alder_edma_rxdesc_ring *ring,
			   unsigned int budget)
{
	struct net_device *nd;
	struct switch_mac *mac;
	struct fp_buf *fpb;
	void *buf, **slotp;
	u16 entries, producer, consumer, slot, cached;
	u32 rid, rel_desc, frame_len, map_len, st, maxlen;
	unsigned int done = 0;

	if (!hw || !ring || !hw->pdev || !ring->desc || !ring->rxfill ||
	    !ring->rxfill->desc)
		return 0;

	entries = ring->entries;
	if (entries < 2)
		return 0;

	rid = ring->index;
	producer = (u16)(edma_rd32(rid * 0x1000 + EDMA_RXDESC_PRODUCER) &
			 0xffff);
	consumer = (u16)(edma_rd32(rid * 0x1000 + EDMA_RXDESC_CONSUMER) &
			 0xffff);

	rel_desc = rid - hw->rxdesc.start;
	if (rel_desc >= hw->rxdesc.count)
		return 0;

	/* Buffer-slot cursor maintained by the driver (vendor rxdesc+0x32). */
	cached = *alder_edma_rxdesc_cached_consumer(ring);
	slot = cached;

	while (consumer != producer && done < budget) {
		struct edma_rxdesc *d =
			(struct edma_rxdesc *)((u8 *)ring->desc +
				(size_t)consumer * EDMA_RXDESC_DESC_SIZE);
		struct edma_rxfill_desc *fd =
			(struct edma_rxfill_desc *)((u8 *)ring->rxfill->desc +
				(size_t)slot * EDMA_RXFILL_DESC_SIZE);
		u16 port = 0;
		dma_addr_t dma = 0;

		st = d->status;
		if ((st & 0xf000) == 0x2000)
			port = (u16)(st & 0xfff);

		slotp = alder_edma_rxdesc_buf_slot(hw, rel_desc, slot);
		buf = *slotp;
		if (!buf) {
			if (net_ratelimit())
				alder_pr_err("%s:error: Empty buf reference",
					     __func__);
			goto next;
		}

		dma = (dma_addr_t)fd->addr;
		map_len = fd->len >> 16;
		if (dma && map_len)
			dma_sync_single_for_cpu(&hw->pdev->dev, dma, map_len,
						DMA_FROM_DEVICE);

		/* The buffer leaves the hardware ring now. */
		*slotp = NULL;

		if (!port || port > ipq->port_num) {
			if (net_ratelimit())
				alder_pr_err("%s:error: Invalid port %d, drop skb!",
					     __func__, port);
			goto drop;
		}

		nd = alder_edma_lead(hw)->netdev[port - 1];
		if (!nd) {
			if (net_ratelimit())
				alder_pr_err("%s:error: Invalid net device, drop skb!",
					     __func__);
			goto drop;
		}

		frame_len = d->length & 0x3ffff;
		maxlen = edma_rx_buffer_len();	/* per-CPU max payload */
		if (frame_len > maxlen)
			frame_len = maxlen;

		fpb = &this_cpu_ptr(&per_cpu_fp_state)->scratch;
		fp_buf_set(fpb, (u8 *)buf + 0x40, (u16)frame_len);

		/*
		 * The stack/packet_hook consumers free the buffer through
		 * skb_bin_free_buffer(), so the DMA mapping must be dropped
		 * before the frame is handed over.
		 */
		if (dma && map_len)
			dma_unmap_single(&hw->pdev->dev, dma, map_len,
					 DMA_FROM_DEVICE);

		mac = netdev_priv(nd);
		if (mac->variant == (u32)-1) {
			dev_sw_netstats_rx_add(nd, frame_len);
			fast_path_rx_noinvalidate_nostats(nd, fpb);
		} else {
			if (mac->variant == 0x29) {
				/* Prepend the PPE port byte (vendor 0x104e88
				 * alder branch: address-1, length+1).
				 */
				*(u8 *)((u8 *)buf + 0x3f) = (u8)port;
				fp_buf_set(fpb, (u8 *)buf + 0x3f,
					   (u16)(frame_len + 1));
			}
			switch_rx_fast(mac, fpb);
		}
		goto next;

drop:
		if (dma && map_len)
			dma_unmap_single(&hw->pdev->dev, dma, map_len,
					 DMA_FROM_DEVICE);
		skb_bin_free_buffer(buf);
next:
		consumer = (u16)((consumer + 1) & edma_ring_mask(entries));
		slot = (u16)((slot + 1) & edma_ring_mask(entries));
		done++;
	}

	*alder_edma_rxdesc_cached_consumer(ring) = slot;

	/* ---------------------------------------------------------- refill */
	if (ring->rxfill->desc) {
		struct alder_edma_rxfill_ring *fill = ring->rxfill;
		u32 frel = fill->index - hw->rxfill.start;
		u16 fentries = *alder_edma_rxfill_entries(fill);

		if (frel < hw->rxfill.count && fentries >= 2) {
			u16 fmask = edma_ring_mask(fentries);
			u16 fprod = (u16)(edma_rd32(fill->index * 0x1000 +
						   EDMA_RXFILL_PRODUCER) & fmask);
			u16 fcons = (u16)(edma_rd32(fill->index * 0x1000 +
						   EDMA_RXFILL_CONSUMER) & 0xffff);
			unsigned int produced = 0;

			while ((u16)((fprod + 1) & fmask) != fcons) {
				void **fslotp =
					alder_edma_rxdesc_buf_slot(hw, frel,
								   fprod);
				struct edma_rxfill_desc *nfd;
				u32 nlen;
				void *nbuf;
				dma_addr_t ndma;

				if (*fslotp)
					break;

				nbuf = skb_bin_alloc_buffer(GFP_ATOMIC |
							    __GFP_NOWARN);
				if (!nbuf) {
					if (net_ratelimit())
						alder_pr_err("%s:error: skb_bin_alloc_buffer() failed",
							     __func__);
					break;
				}

				nlen = edma_rx_buffer_len();
				ndma = dma_map_single(&hw->pdev->dev,
						      (u8 *)nbuf + 0x40,
						      nlen, DMA_FROM_DEVICE);
				if (dma_mapping_error(&hw->pdev->dev, ndma) ||
				    upper_32_bits(ndma)) {
					skb_bin_free_buffer(nbuf);
					if (net_ratelimit())
						alder_pr_err("%s:error: __skb_bin_get_buffer() failed",
							     __func__);
					break;
				}

				nfd = (struct edma_rxfill_desc *)
					((u8 *)fill->desc +
					 (size_t)fprod *
					 EDMA_RXFILL_DESC_SIZE);
				nfd->addr = lower_32_bits(ndma);
				nfd->len = nlen << 16;
				nfd->index = fprod;
				nfd->pad_0c = 0;
				*fslotp = nbuf;

				fprod = (u16)((fprod + 1) & fmask);
				produced++;
			}

			if (produced) {
				dsb(st);
				edma_wr32(fill->index * 0x1000 +
					  EDMA_RXFILL_PRODUCER, fprod);
			}
		}
	}

	dsb(st);
	edma_wr32(rid * 0x1000 + EDMA_RXDESC_CONSUMER, consumer);

	return done;
}
