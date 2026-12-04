// SPDX-License-Identifier: GPL-2.0
/*
 * vlan.c - 802.1Q / 802.1ad fast-path support for packet_hook.
 *
 * Reconstructed from packet_hook.ko (RouterOS 7.26beta7 arm64, Linux 5.6.3):
 *	vlan_dev_fast_path_xmit   0x1072a8
 *	fp_vlan_handler           0x107180
 *	fp_vlan_device_changed    0x107020
 *	fp_vlan_init              0x122d20
 *	fp_vlan_exit              0x1073a0
 *	vlan_dev_get_stats64      0x107108
 *
 * The vendor gives VLAN devices a private ndo_fast_path_xmit that pushes the
 * 802.1Q header at fp_buf level and transmits on the real device, plus a
 * per-real-device fast-path RX handler that pops the tag and re-injects the
 * frame into the VLAN net_device.
 *
 * Decoded net_device offsets (vendor, 5.6.3):
 *	+0x1f0	netdev_ops
 *	+0x2d0	vlan_info
 *	+0x300	dev_addr
 *	+0x6f8	dev->fp
 *	+0x720	fp.stats		(percpu fp_dev_pcpu_stats)
 *	+0x758	fp_rx_packet	(+0x760 fp_tx_packet, +0x768 fp_rx_byte,
 *				 +0x770 fp_tx_byte - all inside dev->fp)
 *	+0x92c	bit 7: use the vendor-private secondary stats block
 *	+0x930	real_dev
 * Netdev notifier events decoded from the image: 5 (NETDEV_REGISTER),
 * 6 (NETDEV_UNREGISTER), 0xe (NETDEV_PRE_UP).  Handler priority is 10
 * (FP_PRIO_VLAN), read from the vendor .data handler object.
 */
#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/netdevice.h>
#include <linux/if_vlan.h>
#include <linux/if_ether.h>
#include <linux/etherdevice.h>
#include <linux/rtnetlink.h>
#include <linux/notifier.h>
#include <linux/rcupdate.h>
#include <linux/slab.h>
#include <linux/percpu.h>
#include "packet_hook.h"
#include "vendor_compat.h"

/*
 * FP_PRIO_VLAN is defined by include/fwdfast.h.  The fallback keeps this
 * file self-contained until that definition lands; the value is the one the
 * vendor handler object in .data carries (u16 at +0x10 == 10).
 */
#ifndef FP_PRIO_VLAN
#define FP_PRIO_VLAN	10
#endif

static long fp_vlan_handler(struct net_device *dev, struct fp_buf *fpb);
static int vlan_dev_fast_path_xmit(struct net_device *dev,
				   struct fp_buf *fpb);
static void vlan_dev_get_stats64(struct net_device *dev,
				 struct rtnl_link_stats64 *stats);

static void fp_vlan_register(struct net_device *real_dev);
static void fp_vlan_unregister(struct net_device *real_dev);

/*
 * Vendor keeps the ingress 802.1p priority of the frame being re-injected in
 * a per-CPU byte (old DAT_00123788).  Its fp_buf -> skb builder
 * (FUN_00102150) read it back to stamp skb->priority; the reconstruction
 * builds skbs by copying, so nothing consumes it today, but the handler's
 * write/clear sequence is kept.
 */
static DEFINE_PER_CPU(u8, vlan_prio_hint);

/*
 * The vendor installs ONE shared net_device_ops copy on every VLAN device
 * (built at old .bss+0x1ad8, 0x230 bytes) and keeps the unmodified original
 * next to it (old .bss+0x1ae0 region) so that vlan_dev_get_stats64 can chain
 * to the real vlan_dev_get_stats64.  Mirror that with two structs.
 */
static struct net_device_ops vlan_ops_orig;
static struct net_device_ops vlan_ops_live;

/*
 * fp_vlan_install_ops - install the fast-path ndo pair on a VLAN device.
 *
 * Vendor (0x107020): when the device's ops differ from the saved original
 * (it compares ndo_open, at ops+0x10 in both 5.6.3 and 6.18), copy the ops
 * twice, patch ndo_fast_path_xmit (+0x28) and ndo_get_stats64 (+0x98) in the
 * second copy, and point the device at that copy.
 */
static void fp_vlan_install_ops(struct net_device *dev)
{
	const struct net_device_ops *ops = dev->netdev_ops;

	if (!ops)
		return;

	if (vlan_ops_orig.ndo_open != ops->ndo_open) {
		/* ADAPTED: vendor memcpy()s a fixed 0x230 bytes; copy the
		 * struct so this stays correct as the ops table grows. */
		memcpy(&vlan_ops_orig, ops, sizeof(vlan_ops_orig));
		memcpy(&vlan_ops_live, ops, sizeof(vlan_ops_live));
		vlan_ops_live.ndo_fast_path_xmit = vlan_dev_fast_path_xmit;
		vlan_ops_live.ndo_get_stats64 = vlan_dev_get_stats64;
	}

	WRITE_ONCE(dev->netdev_ops, &vlan_ops_live);
}

/* --------------------------------------------------------------------- */
/* transmit: push the 802.1Q header                                      */

/*
 * vlan_dev_fast_path_xmit - ndo_fast_path_xmit of a VLAN device.
 *
 * Vendor (0x1072a8), instruction for instruction:
 *	if ((skb_bin_max_len & len_word) < 4)
 *		goto slow;		(headroom check, see below)
 *	if (len + 4 > real_dev->l2mtu)
 *		goto slow;
 *	bump dev->fp fp_tx_packet / fp_tx_byte
 *	len += 4; addr -= 4;		(descriptor grows by the tag)
 *	frame[3] = frame[2]; frame[2] = frame[1]; frame[1] = frame[0];
 *		(MACs slide up by 4, i.e. memmove(addr, addr + 4, 12))
 *	*(__be16 *)(addr + 12) = dev->vlan_proto;	(old +0x928)
 *	*(__be16 *)(addr + 14) = ntohs/htons(dev->vlan_id)	(old +0x92a)
 *	return fast_path_tx(real_dev, fpb);	(tail call)
 *	slow: fast_path_tx_slow(dev, fpb);
 *
 * The in-place form needs 4 bytes of headroom in front of the frame.  The
 * vendor's buffer bins reserve 0x40 bytes for exactly this; our skb_bin
 * copies frames to offset 0, so the tagged frame is assembled in a fresh bin
 * buffer instead.  The resulting layout is byte-identical to the vendor's:
 * [dst][src][proto][TCI][old ethertype][old payload].
 */
static int vlan_dev_fast_path_xmit(struct net_device *dev, struct fp_buf *fpb)
{
	struct vlan_dev_priv *vlan;
	struct net_device *real_dev;
	struct vlan_ethhdr *veth;
	struct fp_dev_pcpu_stats *st;
	unsigned int len = fpb_len(fpb);
	unsigned int l2mtu;
	unsigned char *src, *buf;

	/*
	 * Vendor's first guard ANDs skb_bin_max_len with the raw fp_buf word
	 * and rejects anything under 4, i.e. it tests that the frame length
	 * (bits [63:48]) is at least 4 and that the maximum frame length
	 * covers the tag.  Our bins have no headroom by design, so the length
	 * half is what matters; ETH_HLEN is the smallest frame the push makes
	 * sense for, and it is stricter than the vendor's 4.
	 */
	if (len < ETH_HLEN)
		return fast_path_tx_slow(dev, fpb);

	vlan = vlan_dev_priv(dev);
	if (!vlan)
		return fast_path_tx_slow(dev, fpb);
	real_dev = READ_ONCE(vlan->real_dev);
	if (!real_dev)
		return fast_path_tx_slow(dev, fpb);

	/*
	 * Vendor compares len + 4 against the real device's L2 MTU (old
	 * real_dev+0x22c).  Use the same "l2mtu else mtu" rule the patched
	 * kernel uses in net/mpls/af_mpls.c, because l2mtu stays 0 on drivers
	 * that do not account for L2 overhead.
	 */
	l2mtu = READ_ONCE(real_dev->l2mtu);
	if (!l2mtu)
		l2mtu = READ_ONCE(real_dev->mtu);
	if (len + VLAN_HLEN > l2mtu)
		return fast_path_tx_slow(dev, fpb);

	src = fpb_data(fpb);
	/* ADAPTED: no headroom in our bins, so build the tagged frame. */
	buf = skb_bin_alloc_buffer(GFP_ATOMIC);
	if (!buf)
		return fast_path_tx_slow(dev, fpb);	/* fpb owns src still */

	/*
	 * Vendor bumps the tx counters after both guards and before the push.
	 * Kept here rather than earlier so the slow-path fallbacks above do not
	 * double-count.
	 *
	 * TX is EITHER/OR (unlike RX, which always bumps fp_dev and may add the
	 * secondary sink): bit 7 of the u16 at old dev+0x92c clear selects the
	 * fp_dev percpu counters (+0x14 packet, +0x1c byte); set selects a
	 * second percpu block reached through old dev+0x950 (+0x00 packet,
	 * +0x08 byte), and if that pointer is NULL nothing is counted at all.
	 * TODO(vlan): that +0x950 block is vendor-private net_device state with
	 * no equivalent field here, so the fp_dev counters are used in both
	 * cases.  The accounting difference is invisible unless a user reads the
	 * vendor-private counter, which nothing in this tree does.
	 */
	if (dev->fp.stats) {
		st = this_cpu_ptr(dev->fp.stats);
		st->fp_tx_packet++;
		st->fp_tx_byte += len;
	}

	/*
	 * [dst][src][proto][TCI][old ethertype][old payload].  The vendor
	 * slides the two MAC addresses up by 4 and then writes proto+TCI into
	 * the 4 bytes that opened up; everything from the old ethertype on
	 * stays put.  Reproduce that layout in the fresh buffer.
	 */
	memcpy(buf, src, 2 * ETH_ALEN);
	veth = (struct vlan_ethhdr *)buf;
	veth->h_vlan_proto = vlan->vlan_proto;
	veth->h_vlan_TCI = htons(vlan->vlan_id);
	/* From the old ethertype onward, unchanged. */
	memcpy(buf + 2 * ETH_ALEN + VLAN_HLEN, src + 2 * ETH_ALEN,
	       len - 2 * ETH_ALEN);
	skb_bin_free_buffer(src);
	fp_buf_set(fpb, buf, len + VLAN_HLEN);

	return fast_path_tx(real_dev, fpb);
}

/* --------------------------------------------------------------------- */
/* receive: pop the tag and re-inject into the VLAN device               */

/* fp_vlan_handler_object - the vendor's 16-byte registration object. */
static struct fp_handler fp_vlan_handler_object = {
	.handler = fp_vlan_handler,
	.prio = FP_PRIO_VLAN,
};

/*
 * fp_vlan_handler - fast-path RX handler registered on the real device.
 *
 * Vendor (0x107180):
 *	if (len <= 17) return 0;
 *	if (h_vlan_proto != 0x8100 && h_vlan_proto != 0x88a8) return 0;
 *	if (!dev->vlan_info) return 0;
 *	vlan_dev = vlan_info->grp.arrays[proto_idx][vid >> 9][vid & 0x1ff];
 *	if (!vlan_dev) return 0;
 *	memmove(frame + 4, frame, 12);		(MACs move up)
 *	fpb_pull(fpb, 4);			(descriptor advances)
 *	this_cpu(vlan_prio_hint) = TCI >> 13;	(3-bit 802.1p)
 *	bump vlan_dev->fp fp_rx_packet / fp_rx_byte (always)
 *	if (bit 7 of u16 at vlan_dev+0x92c && vlan_dev+0x950)
 *		bump the secondary sink there too (+0x18 packet, +0x20 byte)
 *	fast_path_rx_noinvalidate_nostats(vlan_dev, fpb);
 *	this_cpu(vlan_prio_hint) = 0;
 *	return -1;
 */
static long fp_vlan_handler(struct net_device *dev, struct fp_buf *fpb)
{
	struct vlan_ethhdr *veth;
	struct net_device *vlan_dev;
	struct fp_dev_pcpu_stats *st;
	unsigned int len = fpb_len(fpb);
	__be16 proto;
	u16 tci;
	u8 *data;

	/* Vendor: `cmp len, #0x11; b.hi` - accepts len >= 18, i.e. it needs a
	 * complete VLAN header.  VLAN_ETH_HLEN is 18, so this is the same. */
	if (len < VLAN_ETH_HLEN)
		return 0;

	data = fpb_data(fpb);
	veth = (struct vlan_ethhdr *)data;
	proto = veth->h_vlan_proto;
	/* Vendor compares against 0x8100 and 0x88a8 explicitly; this is the
	 * 6.18 helper for exactly that test. */
	if (!eth_type_vlan(proto))
		return 0;
	if (!rcu_access_pointer(dev->vlan_info))
		return 0;

	tci = ntohs(veth->h_vlan_TCI);

	rcu_read_lock();
	/*
	 * SIMPLIFIED: the vendor walks vlan_info->grp.arrays directly, which
	 * is precisely the two-level lookup __vlan_find_dev_deep_rcu(dev,
	 * proto, vid) performs (proto index + vid/512, then vid%512), and the
	 * helper additionally follows bonding upper devices.
	 */
	vlan_dev = __vlan_find_dev_deep_rcu(dev, proto, tci & VLAN_VID_MASK);
	if (!vlan_dev) {
		rcu_read_unlock();
		return 0;
	}

	/* Pop the outer tag: MACs slide up over proto+TCI, descriptor +4. */
	memmove(data + VLAN_HLEN, data, 2 * ETH_ALEN);
	fpb_pull(fpb, VLAN_HLEN);
	len -= VLAN_HLEN;

	this_cpu_write(vlan_prio_hint, (tci >> VLAN_PRIO_SHIFT) & 0x7);

	/*
	 * The fp_dev counters are bumped unconditionally (old vlan_dev+0x720
	 * percpu block, rx packet at +0x10, rx byte at +0x18).  When bit 7 of
	 * the u16 at old vlan_dev+0x92c is set the vendor ALSO bumps a second
	 * percpu block reachable through old vlan_dev+0x950 (same +0x18/+0x20
	 * pair); that is an extra accounting sink, not a replacement.
	 * TODO(vlan): the +0x950 block hangs off a vendor-private net_device
	 * field with no equivalent in this tree, so the extra sink is dropped.
	 */
	if (vlan_dev->fp.stats) {
		st = this_cpu_ptr(vlan_dev->fp.stats);
		st->fp_rx_packet++;
		st->fp_rx_byte += len;
	}

	fast_path_rx_noinvalidate_nostats(vlan_dev, fpb);
	this_cpu_write(vlan_prio_hint, 0);
	rcu_read_unlock();
	return -1;
}

/* --------------------------------------------------------------------- */
/* statistics                                                            */

/*
 * vlan_dev_get_stats64 - ndo_get_stats64 wrapper for VLAN devices.
 *
 * Vendor (0x107108): refresh the per-device counters, chain to the saved
 * original vlan_dev_get_stats64 and add the four fast-path counters.
 * The chain target is the ORIGINAL op (old DAT_0011c3f0 = saved_orig+0x98),
 * not the patched copy, so there is no recursion.
 */
static void vlan_dev_get_stats64(struct net_device *dev,
				 struct rtnl_link_stats64 *stats)
{
	struct fp_dev *fpd = &dev->fp;

	fast_path_update_stats(dev);

	if (vlan_ops_orig.ndo_get_stats64)
		vlan_ops_orig.ndo_get_stats64(dev, stats);

	/* Vendor adds only the fast-path counters (old +0x758..+0x770). */
	stats->rx_packets += fpd->fp_rx_packet;
	stats->tx_packets += fpd->fp_tx_packet;
	stats->rx_bytes += fpd->fp_rx_byte;
	stats->tx_bytes += fpd->fp_tx_byte;
}

/* --------------------------------------------------------------------- */
/* netdevice notifier                                                    */

/*
 * fp_vlan_device_changed - track VLAN devices coming and going.
 *
 * Vendor (0x107020): only IFF_802_1Q_VLAN devices matter.  On
 * NETDEV_REGISTER (5) and NETDEV_PRE_UP (0xe) it installs the patched ops on
 * the VLAN device and registers fp_vlan_handler on its real device; on
 * NETDEV_UNREGISTER (6) it unregisters the handler once the real device has
 * no vlan_info left (i.e. the last VLAN on it is gone).  Every other event
 * is ignored.
 */
static int fp_vlan_device_changed(struct notifier_block *nb,
				  unsigned long event, void *ptr)
{
	struct net_device *dev = netdev_notifier_info_to_dev(ptr);
	struct net_device *real_dev;

	if (!(dev->priv_flags & IFF_802_1Q_VLAN))
		return NOTIFY_DONE;

	/*
	 * ADAPTED: the vendor reads a cached real-device pointer at old
	 * dev+0x930; vlan_dev_priv()->real_dev is the same object and is the
	 * accessor 6.18 provides.
	 */
	real_dev = READ_ONCE(vlan_dev_priv(dev)->real_dev);
	if (!real_dev)
		return NOTIFY_DONE;

	switch (event) {
	case NETDEV_REGISTER:
	case NETDEV_PRE_UP:
		fp_vlan_install_ops(dev);
		fp_vlan_register(real_dev);
		break;
	case NETDEV_UNREGISTER:
		/* Vendor unregisters only when the last VLAN is gone. */
		if (!rcu_access_pointer(real_dev->vlan_info))
			fp_vlan_unregister(real_dev);
		break;
	default:
		break;
	}
	return NOTIFY_DONE;
}

static struct notifier_block fp_vlan_notifier = {
	.notifier_call = fp_vlan_device_changed,
};

/*
 * Real devices that currently have fp_vlan_handler registered.
 *
 * The vendor registers the handler with the DEVICE as the key (param_2 !=
 * NULL) and its register_fast_path keeps one handler per priority in a
 * GLOBAL priority table, so a second register at priority 10 is refused.
 * Every VLAN on the same real device would hit that check.  Track the real
 * device here and register exactly once.
 *
 * TODO(vlan): this is a linear list rather than the vendor's per-device
 * state because fp_dev has no "vlan handler installed" flag; VLAN counts
 * are small, and the notifier runs under rtnl.
 */
struct fp_vlan_reg {
	struct list_head list;
	struct net_device *real_dev;
};

static LIST_HEAD(fp_vlan_regs);

static bool fp_vlan_registered(const struct net_device *real_dev)
{
	struct fp_vlan_reg *r;

	list_for_each_entry(r, &fp_vlan_regs, list)
		if (r->real_dev == real_dev)
			return true;
	return false;
}

static void fp_vlan_register(struct net_device *real_dev)
{
	struct fp_vlan_reg *r;

	if (fp_vlan_registered(real_dev))
		return;
	r = kmalloc(sizeof(*r), GFP_KERNEL);
	if (!r)
		return;
	r->real_dev = real_dev;
	register_fast_path(&fp_vlan_handler_object, real_dev);
	list_add(&r->list, &fp_vlan_regs);
}

static void fp_vlan_unregister(struct net_device *real_dev)
{
	struct fp_vlan_reg *r;

	list_for_each_entry(r, &fp_vlan_regs, list) {
		if (r->real_dev == real_dev) {
			unregister_fast_path(&fp_vlan_handler_object, real_dev);
			list_del(&r->list);
			kfree(r);
			return;
		}
	}
}

static void fp_vlan_unregister_all(void)
{
	struct fp_vlan_reg *r, *tmp;

	list_for_each_entry_safe(r, tmp, &fp_vlan_regs, list) {
		unregister_fast_path(&fp_vlan_handler_object, r->real_dev);
		list_del(&r->list);
		kfree(r);
	}
}

/* --------------------------------------------------------------------- */
/* init/exit                                                             */

void fp_vlan_init(void)
{
	register_netdevice_notifier(&fp_vlan_notifier);
}

void fp_vlan_exit(void)
{
	unregister_netdevice_notifier(&fp_vlan_notifier);
	fp_vlan_unregister_all();
}
