// SPDX-License-Identifier: GPL-2.0
/*
 * bond.c - bonding fast-path support for packet_hook.
 *
 * Reconstructed from packet_hook.ko (RouterOS 7.26beta7 arm64, Linux 5.6.3):
 *	fp_bond_handler            0x107420
 *	fp_bond_device_changed     0x1073c0
 *	fp_bond_init               0x122d40
 *	fp_bond_exit               0x107540
 *
 * The vendor installs fp_bond_handler as a fast-path handler on each bonding
 * SLAVE: the notifier that drives registration is NETDEV_CHANGEUPPER, whose
 * info->dev is the lower (slave) device and whose info->upper_dev is the
 * master.  A frame received on the slave is then forwarded through the
 * MASTER's handler chain.
 *
 * Decoded net_device offsets (vendor, 5.6.3):
 *	+0x0	not used here
 *	+0x1f0	netdev_ops
 *	+0x218	flags
 *	+0x21c	priv_flags
 *	+0x300	dev_addr
 *	+0x330	rx_handler_data		-> struct slave (bond_slave_get_rcu)
 *	+0x6f8	dev->fp
 *	+0x720	fp.stats		(percpu fp_dev_pcpu_stats)
 * Decoded struct slave offsets (vendor, 5.6.3):
 *	+0x00	dev
 *	+0x08	bond
 *	+0x20	last_rx
 *	+0xa8	link (byte) / link_new_state (byte) / bit-field byte
 *		(backup:0, inactive:1, should_notify:2, ...) / duplex (byte)
 * Decoded struct bonding offsets (vendor, 5.6.3):
 *	+0x00	dev			(the master)
 *	+0x30	recv_probe
 *	+0x118	params.mode		(6 == BOND_MODE_ALB)
 *	+0x128	params.arp_interval
 * Netdev notifier values decoded from the image: event 0x15 with a
 * changeupper payload.  Handler priority is 12 (FP_PRIO_BOND), read from the
 * vendor .data handler object.
 */
#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/netdevice.h>
#include <linux/if_ether.h>
#include <linux/etherdevice.h>
#include <linux/rtnetlink.h>
#include <linux/notifier.h>
#include <linux/rcupdate.h>
#include <linux/jiffies.h>
#include <linux/percpu.h>
#include <net/bonding.h>
#include "packet_hook.h"
#include "vendor_compat.h"

/*
 * FP_PRIO_BOND is defined by include/fwdfast.h.  The fallback keeps this
 * file self-contained until that definition lands; the value is the one the
 * vendor handler object in .data carries (u16 at +0x10 == 12).
 */
#ifndef FP_PRIO_BOND
#define FP_PRIO_BOND	12
#endif

/*
 * per_cpu_port - the device whose fast-path handler is currently running on
 * this CPU.  Declared in <linux/ros_fastpath.h> and exported by the kernel
 * support patch; shared with the bridge2 fast path.
 */
DECLARE_PER_CPU(struct net_device *, per_cpu_port);

/*
 * fp_bond_handler - fast-path handler installed on a bonding slave.
 *
 * Vendor (0x107420), in the image's order:
 *	slave = rcu_dereference(dev->rx_handler_data)
 *	bond  = slave->bond
 *	if (bond->recv_probe && (frame[12] == 0x8809 || frame[12] == 0x0806))
 *		return 0;		ARP/LACP monitors need those frames
 *	if (bond->params.arp_interval &&
 *	    slave->last_rx != jiffies)
 *		slave->last_rx = jiffies;	ARP-monitor bookkeeping
 *	if (slave flags bit "inactive")
 *		return 0;
 *	if (bond->params.mode == BOND_MODE_ALB &&
 *	    (frame[0] & 0xffffffffffff) == (bond->dev->dev_addr ? 6 bytes : 6 bytes))
 *		copy bond->dev->dev_addr[0..5] -> frame[0..5];
 *	if (!this_cpu(per_cpu_port))
 *		this_cpu(per_cpu_port) = dev;
 *	bump bond->dev->fp fp_rx_packet / fp_rx_byte
 *	fast_path_rx_noinvalidate_nostats(bond->dev, fpb)
 *	this_cpu(per_cpu_port) = NULL
 *	return -1
 */
static long fp_bond_handler(struct net_device *dev, struct fp_buf *fpb)
{
	struct slave *slave;
	struct bonding *bond;
	struct net_device *bond_dev;
	struct fp_dev_pcpu_stats *st;
	struct ethhdr *eth;
	unsigned int len;
	__be16 proto;

	slave = rcu_dereference(dev->rx_handler_data);
	if (!slave)
		return 0;

	bond = READ_ONCE(slave->bond);
	if (!bond)
		return 0;
	bond_dev = READ_ONCE(bond->dev);
	if (!bond_dev)
		return 0;

	len = fpb_len(fpb);
	if (len < ETH_HLEN)
		return 0;
	eth = fpb_data(fpb);
	proto = eth->h_proto;

	/*
	 * Vendor loads the 16-bit word at frame+12 and compares it with
	 * 0x0988 and 0x0608.  On the wire these are ETH_P_SLOW (0x8809) and
	 * ETH_P_ARP (0x0806); the literal constants are the little-endian
	 * views of those same bytes, so compare against the real tags.
	 * They are skipped only while the bond runs a recv_probe.
	 */
	if (READ_ONCE(bond->recv_probe) &&
	    (proto == htons(ETH_P_SLOW) || proto == htons(ETH_P_ARP)))
		return 0;

	/*
	 * ARP-monitor bookkeeping.  The vendor refreshes the slave's last_rx
	 * stamp whenever the bond has an ARP interval configured; older
	 * bonding updated it here, 6.18 only reads it.
	 */
	if (READ_ONCE(bond->params.arp_interval) &&
	    READ_ONCE(slave->last_rx) != jiffies)
		WRITE_ONCE(slave->last_rx, jiffies);

	/*
	 * Vendor loads the 32-bit word at slave+0xa8 and tests bit 17, i.e.
	 * bit 1 of its second byte (slave+0xa9).  In 5.6.3 that word holds
	 * `s8 link` (0xa8), `s8 link_new_state` (0xa9), the bit-field byte
	 * (0xaa: backup:1, inactive:1, ...) and `u8 duplex` (0xab), so the
	 * tested bit is `inactive`.  It is a bit-field, hence no READ_ONCE().
	 */
	if (slave->inactive)
		return 0;

	/*
	 * ALB: if the frame is addressed to the slave itself, write the
	 * MASTER's address over the destination MAC.  The vendor compares
	 * frame[0..5] against dev->dev_addr (dev being the slave the handler
	 * was invoked on) and copies bond->dev->dev_addr into the frame.
	 */
	if (BOND_MODE(bond) == BOND_MODE_ALB &&
	    ether_addr_equal(eth->h_dest, dev->dev_addr))
		ether_addr_copy(eth->h_dest, bond_dev->dev_addr);

	/*
	 * per_cpu_port records which device's fast path is running so nested
	 * handlers can tell where the frame came from.  Vendor sets it only
	 * when still NULL and always clears it again below.
	 */
	if (!this_cpu_read(per_cpu_port))
		this_cpu_write(per_cpu_port, dev);

	/* Vendor bumps the MASTER's fast-path RX counters. */
	if (bond_dev->fp.stats) {
		st = this_cpu_ptr(bond_dev->fp.stats);
		st->fp_rx_packet++;
		st->fp_rx_byte += len;
	}

	fast_path_rx_noinvalidate_nostats(bond_dev, fpb);

	this_cpu_write(per_cpu_port, NULL);
	return -1;
}

/* --------------------------------------------------------------------- */
/* registration object                                                   */

static struct fp_handler fp_bond_handler_object = {
	.handler = fp_bond_handler,
	.prio = FP_PRIO_BOND,
};

/* --------------------------------------------------------------------- */
/* netdevice notifier                                                    */

/*
 * fp_bond_device_changed - attach/detach the bond fast path.
 *
 * Vendor (0x1073c0), decoded with the changeupper payload layout:
 *	event must be NETDEV_CHANGEUPPER (0x15)
 *	upper = info->upper_dev must have IFF_MASTER in ->flags and
 *		IFF_BONDING in ->priv_flags (netif_is_bond_master())
 *	info->linking ? register_fast_path(&obj, info->dev)  (the slave)
 *	              : unregister_fast_path(&obj, info->dev)
 */
static int fp_bond_device_changed(struct notifier_block *nb,
				  unsigned long event, void *ptr)
{
	struct netdev_notifier_changeupper_info *info = ptr;
	struct net_device *upper, *slave_dev;

	if (event != NETDEV_CHANGEUPPER)
		return NOTIFY_DONE;

	upper = info->upper_dev;
	if (!upper)
		return NOTIFY_DONE;
	/* Vendor: flags bit 10 and priv_flags bit 2, i.e. exactly this. */
	if (!netif_is_bond_master(upper))
		return NOTIFY_DONE;

	slave_dev = netdev_notifier_info_to_dev(&info->info);
	if (!slave_dev)
		return NOTIFY_DONE;

	if (info->linking)
		register_fast_path(&fp_bond_handler_object, slave_dev);
	else
		unregister_fast_path(&fp_bond_handler_object, slave_dev);

	return NOTIFY_DONE;
}

static struct notifier_block fp_bond_notifier = {
	.notifier_call = fp_bond_device_changed,
};

/* --------------------------------------------------------------------- */
/* init/exit                                                             */

void fp_bond_init(void)
{
	register_netdevice_notifier(&fp_bond_notifier);
}

void fp_bond_exit(void)
{
	unregister_netdevice_notifier(&fp_bond_notifier);
}
