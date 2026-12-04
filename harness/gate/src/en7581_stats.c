// SPDX-License-Identifier: GPL-2.0
/*
 * en7581_stats.c - EN7581 fast-path statistics aggregation (WP3).
 *
 * The movers in en7581_txrx.c maintain a per-CPU struct en7581_txrx_stats
 * with one counter per RX drop reason, per TX completion queue and per
 * backend-owned failure.  This file:
 *
 *	- defines that per-CPU block;
 *	- sums it into a module-wide snapshot on a 90-jiffy throttle;
 *	- folds packet_hook's per-CPU fp_dev counters into the netdev-visible
 *	  fields by calling the foundation's en7581_update_fp_stats(), which
 *	  runs fast_path_update_stats() for the master, every front-panel port
 *	  and every backend GDM device.
 *
 * The master slow path (en7581_tx_skb()) additionally updates the
 * dev->fp.stats sp_tx_packet/sp_tx_byte/tx_drop fields directly, because
 * those are the fast_path_get_stats64() inputs the foundation already
 * publishes; no per-ring counter is copied into fp_dev to avoid double
 * counting frames that packet_hook's own handlers have already accounted.
 *
 * en7581_stats_update() is a strong replacement for the WP0 weak stub.  It
 * is meant to become the backend's switch_type->update_stats() body (or be
 * called from it next to en7581_gsw_update_stats()); see the integration
 * instructions in NOTES_EN7581_WP3.md.
 */
#include <linux/atomic.h>
#include <linux/jiffies.h>
#include <linux/kernel.h>
#include <linux/percpu.h>
#include <linux/spinlock.h>
#include <linux/string.h>
#include <linux/types.h>

#include "en7581_fp.h"
#include "en7581_txrx.h"

DEFINE_PER_CPU(struct en7581_txrx_stats, en7581_txrx_pcpu);

/* Last complete aggregation, readable by a future debugfs/WP5 consumer. */
static struct en7581_txrx_stats en7581_totals;
static DEFINE_SPINLOCK(en7581_totals_lock);

/*
 * One updater at a time.  fast_path_update_stats() folds the per-CPU
 * counters with a plain read-modify-write on the device's u64 totals, so
 * two concurrent refreshes would corrupt them.  The ethtool/stats call
 * sites are process context, but a trylock keeps an accidental atomic
 * caller from sleeping and simply skips that refresh.
 */
static DEFINE_SPINLOCK(en7581_stats_update_lock);

static void en7581_stats_accum(struct en7581_txrx_stats *acc,
			       const struct en7581_txrx_stats *s)
{
	unsigned int i;

	acc->rx_packets += s->rx_packets;
	acc->rx_bytes += s->rx_bytes;
	for (i = 0; i < EN7581_RX_DROP_COUNT; i++)
		acc->rx_drops[i] += s->rx_drops[i];

	acc->tx_packets += s->tx_packets;
	acc->tx_bytes += s->tx_bytes;
	acc->tx_drops += s->tx_drops;
	acc->tx_ring_full += s->tx_ring_full;
	acc->tx_map_errors += s->tx_map_errors;
	acc->tx_irq_invalid += s->tx_irq_invalid;

	for (i = 0; i < EN7581_ACTIVE_TX_RINGS; i++) {
		acc->tx_completed[i] += s->tx_completed[i];
		acc->tx_hw_drops[i] += s->tx_hw_drops[i];
	}
}

void en7581_stats_snapshot(struct en7581_txrx_stats *out)
{
	int cpu;

	if (!out)
		return;

	memset(out, 0, sizeof(*out));

	/*
	 * Every block is only ever written by its own CPU with bottom halves
	 * disabled; a 64-bit load on arm64 is single-copy atomic, so the
	 * snapshot may tear only across fields, never inside one.
	 */
	for_each_online_cpu(cpu)
		en7581_stats_accum(out, per_cpu_ptr(&en7581_txrx_pcpu, cpu));
}

/*
 * en7581_stats_update - refresh the fast-path counters on a 90-jiffy
 * throttle.
 *
 * Callers: switch_type->update_stats() (ethtool / ndo_get_stats64 path) and
 * the master open path after a link/queue reset.  The frozen header gives
 * WP3 en7581_fp.stats_stamp for the timestamp.
 */
void en7581_stats_update(struct switch_mac *mac)
{
	struct en7581_fp *fp = READ_ONCE(en7581_fp);
	struct en7581_txrx_stats now;
	unsigned long flags;

	if (!fp || !mac)
		return;

	if (!spin_trylock_irqsave(&en7581_stats_update_lock, flags))
		return;
	if (time_before(jiffies, fp->stats_stamp + EN7581_TXRX_STATS_INTERVAL))
		goto out;
	fp->stats_stamp = jiffies;

	/* Aggregate the per-ring/per-queue counters (bring-up diagnostics). */
	en7581_stats_snapshot(&now);
	spin_lock(&en7581_totals_lock);
	en7581_totals = now;
	spin_unlock(&en7581_totals_lock);

	/*
	 * Fold packet_hook's per-CPU fp_dev counters and re-select the
	 * per-device transmit path (fast_path_tx_queue when the device has
	 * ndo_fast_path_xmit).  This is the foundation helper that feeds
	 * fast_path_get_stats64()/ethtool.
	 */
	en7581_update_fp_stats(mac);
out:
	spin_unlock_irqrestore(&en7581_stats_update_lock, flags);
}
