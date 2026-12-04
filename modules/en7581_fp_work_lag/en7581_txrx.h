/* SPDX-License-Identifier: GPL-2.0 */
/*
 * en7581_txrx.h - private WP3 interface for the EN7581 packet movers.
 *
 * Shared by en7581_txrx.c (RX/TX movers, doorbell, commit-list upkeep) and
 * en7581_stats.c (per-CPU counter aggregation).  The frozen contracts live
 * in en7581_fp.h and en7581_qdma.h; nothing here redefines them.
 *
 * Counter design: the movers update a per-CPU struct en7581_txrx_stats with
 * plain non-atomic increments.  Every caller runs with bottom halves
 * disabled (NAPI softirq for RX/TX completion, ndo_start_xmit /
 * ndo_fast_path_xmit for the enqueue side), so a CPU only ever touches its
 * own block and preemption is already disabled.  en7581_stats_snapshot()
 * sums the online CPUs from process context for the throttled
 * en7581_stats_update() report.
 */
#ifndef _EN7581_TXRX_H
#define _EN7581_TXRX_H

#include <linux/bits.h>
#include <linux/percpu.h>
#include <linux/types.h>

#include "en7581_qdma.h"

/*
 * Publish interval for en7581_stats_update().  The frozen header gives WP3
 * en7581_fp.stats_stamp ([3]) exactly as this throttle timestamp; 90
 * jiffies matches the WP4 GSW MIB refresh interval.
 */
#define EN7581_TXRX_STATS_INTERVAL	90

/*
 * en7581_tx_buf.port marker for a frame that did not pass through
 * switch.ko's port transmit path and therefore has no mac->tx_queues[]
 * ring slot to reap.  Valid GSW port ids are 0..7, so 0xff is free.
 *
 * switch.ko pushes one mac tx-ring byte in switch_port_xmit() /
 * switch_port_xmit_fast() for every frame the backend accepts; the TX
 * completion must call switch_tx() exactly once per pushed byte.  Frames
 * queued by en7581_tx_skb() (the master/management slow path) never get
 * such a push and must not consume one.
 */
#define EN7581_TX_PORT_UNACCOUNTED	0xff

/*
 * Management/CPU-conduit destination map: flood to the three front-panel
 * GSW ports 2..4 when the master (or eth0) stack path transmits and no
 * per-port latch is available (DESIGN 9.5).  The QDMA SP_TAG carries the
 * port bitmap in bits 7:0 and the TPID selector in bits 15:8.
 */
#define EN7581_TX_FLOOD_PORT_MASK	(BIT(2) | BIT(3) | BIT(4))

/* Per-reason RX drop accounting (DESIGN risk 2), one slot per reason. */
enum en7581_rx_drop_reason {
	EN7581_RX_DROP_NO_BUFFER = 0,	/* en7581_qdma_rx_unmap() empty */
	EN7581_RX_DROP_DESC_OVERFLOW,	/* QDMA_DESC_DROP_MASK */
	EN7581_RX_DROP_CRC,		/* RXMSG_CRC_ERR */
	EN7581_RX_DROP_RUNT,		/* RXMSG_RUNT */
	EN7581_RX_DROP_LONG,		/* RXMSG_LONG */
	EN7581_RX_DROP_MORE,		/* QDMA_DESC_MORE (SG off) */
	EN7581_RX_DROP_BAD_LEN,		/* len 0 or > mapped capacity */
	EN7581_RX_DROP_UNKNOWN_SPORT,	/* GDM2/PON, GDM3, PCIe, garbage */
	EN7581_RX_DROP_NO_NETDEV,	/* GDM4 eth1 not created yet */
	EN7581_RX_DROP_COUNT,
};

/*
 * Flat counter block.  A per-CPU instance is summed by
 * en7581_stats_snapshot(); the fields are deliberately all u64 so the
 * arm64 load in process context is single-copy atomic.
 */
struct en7581_txrx_stats {
	u64	rx_packets;		/* descriptors handed to the stack */
	u64	rx_bytes;		/* frame bytes (without the tag) */
	u64	rx_drops[EN7581_RX_DROP_COUNT];

	u64	tx_packets;		/* frames accepted into a TX ring */
	u64	tx_bytes;		/* padded on-wire bytes */
	u64	tx_drops;		/* backend-owned frees (any reason) */
	u64	tx_ring_full;		/* enqueue rejected, ring full */
	u64	tx_map_errors;		/* dma_map_single() failure */
	u64	tx_irq_invalid;		/* completion with no live slot */
	u64	tx_completed[EN7581_ACTIVE_TX_RINGS];
	u64	tx_hw_drops[EN7581_ACTIVE_TX_RINGS];	/* DESC_DROP */
};

DECLARE_PER_CPU(struct en7581_txrx_stats, en7581_txrx_pcpu);

static inline struct en7581_txrx_stats *en7581_txrx_stats_this_cpu(void)
{
	return this_cpu_ptr(&en7581_txrx_pcpu);
}

/* Sum every online CPU's block into @out (out is zeroed first). */
void en7581_stats_snapshot(struct en7581_txrx_stats *out);

/*
 * Remove the backend master from every CPU's frozen packet_hook commit
 * list (per_cpu_fp_state.xmit_switched[]).  en7581_tx_fast() appends the
 * device per the frozen ndo_xmit_commit contract; the list is only ever
 * drained by packet_hook's fast_path_start_xmit(), which the forwarding
 * path never runs, so a device teardown must purge the stale pointers
 * before the netdev is freed.  WP5 calls this from en7581_dp_stop() /
 * module exit; it sleeps (on_each_cpu), so process context only.
 */
void en7581_tx_commit_purge(void);

#endif /* _EN7581_TXRX_H */
