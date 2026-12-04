// SPDX-License-Identifier: GPL-2.0
/*
 * fastpath.c - TX/RX fast path and statistics.
 *
 * Reconstructed from packet_hook.ko:
 *	fast_path_tx                      0x102670
 *	fast_path_tx_regular              0x102520
 *	fast_path_tx_queue                0x1025b0
 *	fast_path_tx_slow                 0x102488
 *	fast_path_rx_slow                 0x102368
 *	fast_path_rx_noinvalidate_nostats 0x102848
 *	fast_path_start_xmit              0x102068
 *	fast_path_update_stats            0x103060
 *	fast_path_get_stats64             0x1035e0
 *	fast_path_get_eth_stats           0x104e48
 *
 * Per-device state is the vendor-compatible dev->fp field installed by the
 * kernel support patch; offsets in the vendor image were 0x6f8 (stuff),
 * 0x700 (dev_addr), 0x708 (xmit), 0x720 (stats), 0x738..0x788 (counters).
 */
#include <linux/module.h>
#include <linux/slab.h>
#include <linux/rcupdate.h>
#include <linux/rtnetlink.h>
#include <linux/etherdevice.h>
#include <linux/if_arp.h>
#include <linux/netdevice.h>
#include "packet_hook.h"

struct fp_dev *fp_dev_lookup(struct net_device *dev)
{
	return dev ? &dev->fp : NULL;
}

struct fp_dev *fp_dev_create(struct net_device *dev)
{
	struct fp_dev *fpd = &dev->fp;

	if (fpd->stats)
		return fpd;
	fpd->stuff = fp_stuff_global;
	ether_addr_copy(fpd->dev_addr, dev->dev_addr);
	fpd->xmit = fast_path_tx_regular;
	fpd->stats = alloc_percpu(struct fp_dev_pcpu_stats);
	if (!fpd->stats)
		return NULL;
	return fpd;
}

void fp_dev_destroy(struct net_device *dev)
{
	struct fp_dev *fpd = &dev->fp;

	if (fpd->stats) {
		free_percpu(fpd->stats);
		fpd->stats = NULL;
	}
	RCU_INIT_POINTER(fpd->stuff, NULL);
}

/* --------------------------------------------------------------------- */
/* statistics                                                            */

/*
 * The vendor keeps 64-bit extended counters built from the sum of the
 * per-CPU 32-bit counters: the low word is the fresh sum, the high word is
 * incremented on every wrap (vendor fast_path_update_stats 0x103060).
 */
static u64 fp_extend_counter(u64 old, u32 sum)
{
	u64 high = old >> 32;

	if (sum < (u32)old)
		high++;
	return (high << 32) | sum;
}

static void fp_accumulate_stats(struct fp_dev *fpd)
{
	u32 sums[10] = { 0 };
	int cpu;

	if (!fpd->stats)
		return;
	for_each_online_cpu(cpu) {
		struct fp_dev_pcpu_stats *s = per_cpu_ptr(fpd->stats, cpu);

		sums[0] += s->sp_rx_packet;
		sums[1] += s->sp_tx_packet;
		sums[2] += s->sp_rx_byte;
		sums[3] += s->sp_tx_byte;
		sums[4] += s->fp_rx_packet;
		sums[5] += s->fp_tx_packet;
		sums[6] += s->fp_rx_byte;
		sums[7] += s->fp_tx_byte;
		sums[8] += s->queue_stopped_drop;
		sums[9] += s->tx_drop;
	}
	fpd->sp_rx_packet = fp_extend_counter(fpd->sp_rx_packet, sums[0]);
	fpd->sp_tx_packet = fp_extend_counter(fpd->sp_tx_packet, sums[1]);
	fpd->sp_rx_byte = fp_extend_counter(fpd->sp_rx_byte, sums[2]);
	fpd->sp_tx_byte = fp_extend_counter(fpd->sp_tx_byte, sums[3]);
	fpd->fp_rx_packet = fp_extend_counter(fpd->fp_rx_packet, sums[4]);
	fpd->fp_tx_packet = fp_extend_counter(fpd->fp_tx_packet, sums[5]);
	fpd->fp_rx_byte = fp_extend_counter(fpd->fp_rx_byte, sums[6]);
	fpd->fp_tx_byte = fp_extend_counter(fpd->fp_tx_byte, sums[7]);
	fpd->queue_stopped_drop =
		fp_extend_counter(fpd->queue_stopped_drop, sums[8]);
	fpd->tx_drop = fp_extend_counter(fpd->tx_drop, sums[9]);
}

void fast_path_update_stats(struct net_device *dev)
{
	struct fp_dev *fpd = &dev->fp;

	if (!fpd->stats)
		return;
	if (!ether_addr_equal(fpd->dev_addr, dev->dev_addr))
		ether_addr_copy(fpd->dev_addr, dev->dev_addr);
	fp_accumulate_stats(fpd);

	/*
	 * Vendor selects ndo_fast_path_xmit / fast_path_tx_queue when the
	 * device offers the private op; otherwise the regular path is used.
	 */
	if (dev->netdev_ops && dev->netdev_ops->ndo_fast_path_xmit)
		WRITE_ONCE(fpd->xmit, fast_path_tx_queue);
	else
		WRITE_ONCE(fpd->xmit, fast_path_tx_regular);
}
EXPORT_SYMBOL_GPL(fast_path_update_stats);

void fast_path_get_stats64(struct net_device *dev,
			   struct rtnl_link_stats64 *stats)
{
	struct fp_dev *fpd = &dev->fp;

	fast_path_update_stats(dev);
	stats->rx_packets += fpd->sp_rx_packet + fpd->fp_rx_packet;
	stats->tx_packets += fpd->sp_tx_packet + fpd->fp_tx_packet;
	stats->rx_bytes += fpd->sp_rx_byte + fpd->fp_rx_byte;
	stats->tx_bytes += fpd->sp_tx_byte + fpd->fp_tx_byte;
	stats->tx_dropped += fpd->queue_stopped_drop + fpd->tx_drop;
}
EXPORT_SYMBOL_GPL(fast_path_get_stats64);

/*
 * The vendor wrote four u64 counters at fixed offsets of a driver-private
 * ethtool statistics block (0x1f8/0x200/0x208/0x210).  Keep the same
 * offsets so driver call sites remain compatible.
 */
struct fp_eth_stats_block {
	u64 reserved[0x3f];
	u64 rx_packets;	/* 0x1f8 */
	u64 rx_bytes;	/* 0x200 */
	u64 tx_packets;	/* 0x208 */
	u64 tx_bytes;	/* 0x210 */
};

void fast_path_get_eth_stats(struct net_device *dev, void *eth_stats)
{
	struct fp_dev *fpd = &dev->fp;
	struct fp_eth_stats_block *st = eth_stats;

	fast_path_update_stats(dev);
	st->rx_packets = fpd->sp_rx_packet + fpd->fp_rx_packet;
	st->rx_bytes = fpd->sp_rx_byte + fpd->fp_rx_byte;
	st->tx_packets = fpd->sp_tx_packet + fpd->fp_tx_packet;
	st->tx_bytes = fpd->sp_tx_byte + fpd->fp_tx_byte;
}
EXPORT_SYMBOL_GPL(fast_path_get_eth_stats);

/* --------------------------------------------------------------------- */
/* transmit                                                              */

int fast_path_tx_regular(struct net_device *dev, struct fp_buf *fpb)
{
	struct sk_buff *skb;

	skb = fp_buf_to_skb(dev, fpb);
	if (!skb)
		return -1;
	skb->protocol = eth_type_trans(skb, dev);
	skb_reset_mac_len(skb);
	/* Restore the Ethernet header for L2 devices, as the vendor did. */
	if (dev->type == ARPHRD_ETHER || dev->type == 0x304)
		skb_push(skb, ETH_HLEN);
	dev_queue_xmit(skb);
	return 1;
}
EXPORT_SYMBOL_GPL(fast_path_tx_regular);

int fast_path_tx_slow(struct net_device *dev, struct fp_buf *fpb)
{
	struct sk_buff *skb;
	const struct net_device_ops *ops = dev->netdev_ops;

	skb = fp_buf_to_skb(dev, fpb);
	if (!skb)
		return -1;
	skb->protocol = eth_type_trans(skb, dev);
	skb_reset_mac_len(skb);
	if (dev->type == ARPHRD_ETHER || dev->type == 0x304)
		skb_push(skb, ETH_HLEN);
	if (ops && ops->ndo_start_xmit)
		ops->ndo_start_xmit(skb, dev);
	else
		kfree_skb(skb);
	return 1;
}
EXPORT_SYMBOL_GPL(fast_path_tx_slow);

int fast_path_tx_queue(struct net_device *dev, struct fp_buf *fpb)
{
	if (dev->netdev_ops && dev->netdev_ops->ndo_fast_path_xmit &&
	    !netif_queue_stopped(dev))
		return dev->netdev_ops->ndo_fast_path_xmit(dev, fpb);
	return fast_path_tx_regular(dev, fpb);
}
EXPORT_SYMBOL_GPL(fast_path_tx_queue);

/*
 * fast_path_tx - hand a completed frame to a device's fast transmit path.
 *
 * The vendor (packet_hook 0x102670) first picks a TX queue as
 * cpu % dev->num_tx_queues, then tests that queue's state at +0x90: if the
 * queue is busy it bumps the per-device tx_drop counter, frees the buffer
 * and returns -1 rather than queuing behind the qdisc lock.
 *
 * We keep the drop behaviour (it is what stops a fast path from leaking
 * buffers when a queue is congested) but delegate the queue choice to the
 * per-device xmit op: ndo_fast_path_xmit already owns the rings, and in
 * 6.18 the per-queue state is behind netdev_queue's own locking.  The
 * vendor's raw +0x90 probe has no supported equivalent.
 */
int fast_path_tx(struct net_device *dev, struct fp_buf *fpb)
{
	struct fp_dev *fpd = &dev->fp;
	int (*xmit)(struct net_device *, struct fp_buf *);
	struct fp_dev_pcpu_stats *stats;
	int ret;

	xmit = READ_ONCE(fpd->xmit);
	if (!xmit)
		xmit = fast_path_tx_regular;

	if (netif_queue_stopped(dev)) {
		/* queue congested: account the drop and release the buffer */
		stats = this_cpu_ptr(fpd->stats);
		if (stats)
			stats->tx_drop++;
		skb_bin_free_buffer(fp_buf_addr(fpb));
		return -1;
	}

	ret = xmit(dev, fpb);
	if (ret < 0) {
		stats = this_cpu_ptr(fpd->stats);
		if (stats)
			stats->tx_drop++;
	}
	return ret;
}
EXPORT_SYMBOL_GPL(fast_path_tx);

/*
 * fp_xmit_commit_flush - run the deferred ndo_xmit_commit calls.
 *
 * A driver's ndo_fast_path_xmit queues the frame in its ring and appends the
 * device to the per-CPU commit list in per_cpu_fp_state (+0x10 array, +0x90
 * count).  The vendor (packet_hook 0x102068) drains that list after the
 * transmit op; consume it in the same way.
 */
static void fp_xmit_commit_flush(void)
{
	struct fp_state *fps = this_cpu_ptr(&per_cpu_fp_state);
	unsigned int i, count = fps->xmit_switched_count;

	for (i = 0; i < count && i < FP_XMIT_SWITCHED_MAX; i++) {
		struct net_device *dev = fps->xmit_switched[i];

		if (dev && dev->netdev_ops && dev->netdev_ops->ndo_xmit_commit)
			dev->netdev_ops->ndo_xmit_commit(dev);
	}
	fps->xmit_switched_count = 0;
}

/*
 * fast_path_start_xmit - vendor 0x102068; drivers install this directly as
 * their ndo_start_xmit.
 *
 * Vendor contract (verified against the vendor ELF):
 *	1. convert the skb into the per-CPU fp_buf; the conversion consumes
 *	   the skb and returns 1 when the buffer cannot be allocated;
 *	2. let the device ndo_fast_path_xmit queue the frame;
 *	3. flush every device queued on the per-CPU commit list;
 *	4. return 0.  The driver op's return value is deliberately ignored.
 *
 * ADAPTED: the vendor invalidates the dcache when arm_noncoherent_io is set.
 * 6.18 does not export __inval_dcache_area()/dcache_inval_poc() to modules,
 * and arm_noncoherent_io is never set in this tree, so cache maintenance
 * stays with the DMA owner.
 */
int fast_path_start_xmit(struct sk_buff *skb, struct net_device *dev)
{
	struct fp_state *fps;
	struct fp_buf *fpb;

	if (!skb || !dev)
		return 1;

	fps = this_cpu_ptr(&per_cpu_fp_state);
	fpb = &fps->scratch;

	if (skb_to_fp_buf(skb, fpb)) {
		kfree_skb(skb);
		return 1;
	}
	kfree_skb(skb);

	if (dev->netdev_ops && dev->netdev_ops->ndo_fast_path_xmit)
		dev->netdev_ops->ndo_fast_path_xmit(dev, fpb);
	else
		fast_path_tx_slow(dev, fpb);

	fp_xmit_commit_flush();
	return 0;
}
EXPORT_SYMBOL_GPL(fast_path_start_xmit);

/* --------------------------------------------------------------------- */
/* receive                                                               */

/*
 * fast_path_rx_slow - hand an unclaimed frame back to the normal stack.
 *
 * The vendor (packet_hook 0x102368) does two things we must keep:
 *
 *  1. When the frame arrived on a port that was itself entered from another
 *     port (@per_cpu_port is set), and it is addressed to *our* own MAC on
 *     the ingress device, the vendor clears the packet-type field
 *     (skb->pkt_type &= ~PACKET_OUTGOING) so the frame is treated as
 *     received locally rather than echoed back out.
 *  2. It feeds the frame to the per-CPU NAPI instance via napi_gro_receive()
 *     so GRO still coalesces slow-path traffic, falling back to
 *     netif_receive_skb() only when a re-entrant call would nest.
 *
 * We keep (1) verbatim and approximate (2) with netif_receive_skb(): this
 * reconstruction has no per-CPU NAPI instance of its own, and the vendor's
 * GRO trick only pays off when the driver already handed us a NAPI context.
 * Kept as a numbered comment so the divergence is visible.
 */
void fast_path_rx_slow(struct net_device *dev, struct fp_buf *fpb)
{
	struct sk_buff *skb;

	skb = fp_buf_to_skb(dev, fpb);
	if (!skb)
		return;
	skb->protocol = eth_type_trans(skb, dev);
	skb_reset_mac_len(skb);

	/* vendor: same-MAC-on-ingress-port frames are local, not outgoing */
	if (likely(!*this_cpu_ptr(&per_cpu_port))) {
		/* no nesting: plain delivery */
	} else if (ether_addr_equal(skb->data, dev->dev_addr)) {
		skb->pkt_type &= ~PACKET_OUTGOING;
	}

	netif_receive_skb(skb);
}

/*
 * Dispatch a received buffer through the namespace handler list.  The
 * handler contract matches the vendor module:
 *	 0  -> not handled, try the next handler
 *	-1  -> consumed/dropped
 *	other -> net_device pointer to transmit through fast_path_tx()
 */
void fast_path_rx_noinvalidate_nostats(struct net_device *dev,
				       struct fp_buf *fpb)
{
	struct fp_stuff *stuff;
	struct fp_handler *h;
	unsigned int i, n;
	long ret = 0;

	rcu_read_lock();
	stuff = rcu_dereference(dev->fp.stuff);
	if (!stuff)
		goto out;
	n = READ_ONCE(stuff->nr_handlers);
	for (i = 0; i < n; i++) {
		h = READ_ONCE(stuff->handlers[i]);
		if (!h)
			continue;
		if (h->prio < FP_PRIO_SPLIT &&
		    test_bit(h->prio, (unsigned long *)&ph_suspended_lo))
			continue;
		if (h->prio >= FP_PRIO_SPLIT &&
		    test_bit(h->prio - FP_PRIO_SPLIT,
			     (unsigned long *)&ph_suspended_hi))
			continue;
		ret = h->handler(dev, fpb);
		if (ret) {
			if (ret != -1)
				fast_path_tx((struct net_device *)(unsigned long)ret,
					     fpb);
			break;
		}
	}
out:
	rcu_read_unlock();
}
EXPORT_SYMBOL_GPL(fast_path_rx_noinvalidate_nostats);

void fp_stats_work(struct work_struct *work)
{
}
