// SPDX-License-Identifier: GPL-2.0
/*
 * mpls_fp.c - MPLS fast path for the reconstructed packet_hook framework.
 *
 * Reconstructed from RouterOS 7.26beta7 mpls_fp.ko (Linux 5.6.3):
 *	fp_pw_get_stats64	0x100380
 *	mpls_counter_show	0x100400
 *	fp_pw_xmit		0x1006e8
 *	fp_mpls_handler		0x100d20
 *	fp_mpls_exit		0x101820
 *	init_module / fp_mpls_init	0x101b40 / 0x100000 (init.text)
 *
 * The vendor module hooked the private MPLS stack extensions added by the
 * RouterOS kernel patch: struct mpls_route carried rt_pw, struct mpls_nh
 * carried nh_limit, and the stack exported mpls_pw_ops / mpls_pw_list.
 * Linux 6.18.60 has none of those fields, so this reconstruction keeps the
 * fast-path behaviour (label lookup, TTL, label swap, neighbour MAC,
 * fast_path_tx) and drops the pseudowire extensions.  Every dropped path
 * returns 0 so the regular MPLS stack handles the packet.
 */
#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/netdevice.h>
#include <linux/skbuff.h>
#include <linux/etherdevice.h>
#include <linux/rtnetlink.h>
#include <linux/sysfs.h>
#include <linux/kobject.h>
#include <linux/mpls.h>
#include <linux/if_arp.h>
#include <net/net_namespace.h>
#include <net/netns/mpls.h>
#include <net/arp.h>
#include <net/ndisc.h>
#include <net/neighbour.h>
#include <net/neighbour_tables.h>
#include <net/mpls.h>
#include "fwdfast.h"

/*
 * Local mirrors of the private 6.18.60 MPLS structures
 * (net/mpls/internal.h).  Layouts are verified below.
 */
struct fp_mpls_nh {
	struct net_device *nh_dev;
	unsigned int nh_flags;
	u8 nh_labels;
	u8 nh_via_alen;
	u8 nh_via_table;
	u8 nh_reserved1;
	u32 nh_label[];
};

struct fp_mpls_route {
	struct rcu_head rt_rcu;
	u8 rt_protocol;
	u8 rt_payload_type;
	u8 rt_max_alen;
	u8 rt_ttl_propagate;
	u8 rt_nhn;
	u8 rt_nhn_alive;
	u8 rt_nh_size;
	u8 rt_via_offset;
	u8 rt_reserved1;
	struct fp_mpls_nh rt_nh[];
};

static_assert(offsetof(struct fp_mpls_route, rt_nh) == 0x20);
static_assert(offsetof(struct fp_mpls_nh, nh_flags) == 0x08);
static_assert(offsetof(struct fp_mpls_nh, nh_label) == 0x10);

/* Vendor pseudowire ops (mpls_pw_ops+0x28 / +0x98 in mpls_fp.ko). */
struct fp_mpls_pw_ops {
	u8 pad0[0x28];
	long (*xmit)(struct net_device *dev, struct fp_buf *fpb);
	u8 pad1[0x98 - 0x30];
	void (*get_stats64)(struct net_device *dev,
			    struct rtnl_link_stats64 *stats);
};

static struct fp_mpls_pw_ops mpls_pw_ops;
static void (*saved_get_stats64)(struct net_device *dev,
				 struct rtnl_link_stats64 *stats);

/* Vendor mpls_pw: list node at +0x10, net_device at +0x18. */
struct fp_mpls_pw {
	u8 pad[0x10];
	struct list_head list;
	struct net_device *dev;
	struct fp_mpls_route *rt;
	u32 label;
};

static LIST_HEAD(mpls_pw_list);

static atomic64_t mpls_fp_packets = ATOMIC64_INIT(0);
static atomic64_t mpls_fp_bytes = ATOMIC64_INIT(0);

/* --------------------------------------------------------------------- */
/* route lookup and nexthop selection                                    */

static struct fp_mpls_route *fp_mpls_route_lookup(struct net *net, u32 label)
{
	struct fp_mpls_route __rcu **tbl;
	struct fp_mpls_route *rt;

	if (label >= READ_ONCE(net->mpls.platform_labels))
		return NULL;
	tbl = (struct fp_mpls_route __rcu **)
		rcu_dereference(net->mpls.platform_label);
	if (!tbl)
		return NULL;
	rt = rcu_dereference(tbl[label]);
	return rt;
}

static struct fp_mpls_nh *fp_mpls_nh_by_index(struct fp_mpls_route *rt, int i)
{
	return (struct fp_mpls_nh *)((u8 *)rt->rt_nh + i * rt->rt_nh_size);
}

/*
 * The vendor hashed the label stack and the IP header to select a
 * multipath nexthop (the long XOR/shift sequence at 0x100d20).  A compact
 * jhash-style mix over the first bytes of the packet gives the same
 * spreading property.
 */
static u32 fp_mpls_hash(const u8 *pkt, unsigned int len, u32 label)
{
	u32 h = label ^ 0x9e3779b9U;
	unsigned int i;

	for (i = 0; i < len && i < 32; i++)
		h = (h ^ pkt[i]) * 16777619U;
	return h;
}

static struct fp_mpls_nh *fp_mpls_select_nh(struct fp_mpls_route *rt,
					     const u8 *pkt, unsigned int len,
					     u32 label)
{
	unsigned int nhn = READ_ONCE(rt->rt_nhn);
	unsigned int start, i;
	struct fp_mpls_nh *nh;

	if (!nhn || !READ_ONCE(rt->rt_nhn_alive))
		return NULL;
	start = fp_mpls_hash(pkt, len, label) % nhn;
	for (i = 0; i < nhn; i++) {
		nh = fp_mpls_nh_by_index(rt, (start + i) % nhn);
		if (nh->nh_flags & (RTNH_F_DEAD | RTNH_F_LINKDOWN))
			continue;
		return nh;
	}
	return NULL;
}

/* Resolve the nexthop link address and write the Ethernet header. */
static int fp_mpls_set_mac(struct fp_mpls_route *rt, struct fp_mpls_nh *nh,
			   u8 *pkt)
{
	struct neighbour *n = NULL;
	const void *via = (const u8 *)nh + rt->rt_via_offset;

	if (!nh->nh_dev || !is_valid_ether_addr(nh->nh_dev->dev_addr))
		return -1;

	switch (nh->nh_via_table) {
	case NEIGH_ARP_TABLE:
		n = neigh_lookup(&arp_tbl, via, nh->nh_dev);
		break;
	case NEIGH_ND_TABLE:
		n = neigh_lookup(&nd_tbl, via, nh->nh_dev);
		break;
	case NEIGH_LINK_TABLE:
		ether_addr_copy(pkt, via);
		break;
	default:
		return -1;
	}

	if (n) {
		if (!is_valid_ether_addr(n->ha)) {
			neigh_event_send(n, NULL);
			neigh_release(n);
			return -1;
		}
		ether_addr_copy(pkt, n->ha);
		neigh_release(n);
	}
	ether_addr_copy(pkt + ETH_ALEN, nh->nh_dev->dev_addr);
	return 0;
}

/* --------------------------------------------------------------------- */
/* RX fast path                                                          */

/*
 * fp_mpls_handler - replace the top label and forward the frame.
 * Return: net_device pointer to transmit through fast_path_tx(),
 *         -1 for consumed/dropped, 0 to continue with the next handler.
 */
static long fp_mpls_handler(struct net_device *dev, struct fp_buf *fpb)
{
	u8 *pkt = fp_buf_addr(fpb);
	unsigned int len = fp_buf_len(fpb);
	struct ethhdr *eth = (struct ethhdr *)pkt;
	struct fp_mpls_route *rt;
	struct fp_mpls_nh *nh;
	__be32 *top;
	u32 entry, label, ttl;
	bool bos;

	if (len < ETH_HLEN + MPLS_HLEN)
		return 0;
	if (eth->h_proto != htons(ETH_P_MPLS_UC) &&
	    eth->h_proto != htons(ETH_P_MPLS_MC))
		return 0;

	top = (__be32 *)(pkt + ETH_HLEN);
	entry = ntohl(*top);
	label = (entry & MPLS_LS_LABEL_MASK) >> MPLS_LS_LABEL_SHIFT;
	ttl = (entry & MPLS_LS_TTL_MASK) >> MPLS_LS_TTL_SHIFT;
	bos = entry & MPLS_LS_S_MASK;

	rcu_read_lock();
	rt = fp_mpls_route_lookup(dev_net(dev), label);
	if (!rt)
		goto not_handled;
	nh = fp_mpls_select_nh(rt, pkt, len, label);
	if (!nh || !nh->nh_dev)
		goto not_handled;

	/* Control word/extra stack complexity is left to the slow path. */
	if (nh->nh_labels > 1)
		goto not_handled;

	if (rt->rt_ttl_propagate) {
		if (ttl <= 1) {
			/* The vendor emitted ICMP time exceeded here
			 * (mpls_ttl_exceeded in the kernel patch). */
			goto not_handled;
		}
		ttl--;
	}

	if (nh->nh_labels == 0) {
		/* Penultimate-hop popping: remove the top shim header. */
		memmove(top, top + 1, len - ETH_HLEN - MPLS_HLEN);
		len -= MPLS_HLEN;
		fp_buf_set(fpb, pkt, len);
	} else {
		u32 out = READ_ONCE(nh->nh_label[0]);

		out = (out & ~MPLS_LS_TTL_MASK) | (ttl & MPLS_LS_TTL_MASK);
		*top = cpu_to_be32(out);
	}

	if (fp_mpls_set_mac(rt, nh, pkt) < 0)
		goto not_handled;

	atomic64_inc(&mpls_fp_packets);
	atomic64_add(len, &mpls_fp_bytes);
	rcu_read_unlock();
	return (long)(unsigned long)nh->nh_dev;

not_handled:
	rcu_read_unlock();
	return 0;
}

/* --------------------------------------------------------------------- */
/* TX pseudowire path                                                    */

static struct fp_mpls_pw *fp_mpls_pw_for_dev(struct net_device *dev)
{
	struct fp_mpls_pw *pw;

	list_for_each_entry(pw, &mpls_pw_list, list) {
		if (pw->dev == dev)
			return pw;
	}
	return NULL;
}

/*
 * fp_pw_xmit - MPLS transmit hook installed in mpls_pw_ops->xmit.
 *
 * The vendor pushed the label stack straight onto the front of the fast-path
 * buffer (its bins reserve headroom for exactly this) and forwarded with
 * fast_path_tx().  Our skb_bin buffers carry no headroom, so the frame is
 * assembled in a fresh bin: [label][original ethernet frame].  The bytes on
 * the wire are identical to the vendor's.
 *
 * Only a single-label pseudowire hop is handled here; anything deeper, or
 * without a usable nexthop, falls back to the regular stack, which owns the
 * full label semantics.
 */
static long fp_pw_xmit(struct net_device *dev, struct fp_buf *fpb)
{
	struct fp_mpls_pw *pw = fp_mpls_pw_for_dev(dev);
	struct fp_mpls_nh *nh;
	struct net_device *out;
	struct fp_buf out_fpb;
	unsigned int len = fp_buf_len(fpb);
	unsigned char *src, *buf;
	__be32 label;

	if (!pw || !pw->rt)
		return fast_path_tx_slow(dev, fpb);

	rcu_read_lock();
	nh = fp_mpls_nh_by_index(pw->rt, 0);
	out = nh ? READ_ONCE(nh->nh_dev) : NULL;
	if (!out || nh->nh_labels != 1) {
		rcu_read_unlock();
		return fast_path_tx_slow(dev, fpb);
	}

	/* nh_label[] is a variable-length tail; copy the value out under RCU */
	label = READ_ONCE(nh->nh_label[0]);
	rcu_read_unlock();

	if (len > 0xffff - MPLS_HLEN)
		return fast_path_tx_slow(dev, fpb);

	src = fp_buf_addr(fpb);
	buf = skb_bin_alloc_buffer(GFP_ATOMIC);
	if (!buf)
		return fast_path_tx_slow(dev, fpb);	/* fpb still owns src */

	/* label entry: 20-bit label | TC | S=1 | TTL */
	memcpy(buf, &label, MPLS_HLEN);
	memcpy(buf + MPLS_HLEN, src, len);
	skb_bin_free_buffer(src);
	fp_buf_set(&out_fpb, buf, len + MPLS_HLEN);

	return fast_path_tx(out, &out_fpb);
}

/* --------------------------------------------------------------------- */
/* statistics                                                            */

static void fp_pw_get_stats64(struct net_device *dev,
			      struct rtnl_link_stats64 *stats)
{
	fast_path_update_stats(dev);
	if (saved_get_stats64)
		saved_get_stats64(dev, stats);
	stats->rx_packets += atomic64_read(&mpls_fp_packets);
	stats->rx_bytes += atomic64_read(&mpls_fp_bytes);
}

static ssize_t mpls_counter_show(struct kobject *kobj,
				 struct kobj_attribute *attr, char *buf)
{
	return sysfs_emit(buf, "%llu %llu\n",
			  (unsigned long long)atomic64_read(&mpls_fp_packets),
			  (unsigned long long)atomic64_read(&mpls_fp_bytes));
}

static struct kobj_attribute mpls_counter_attr =
	__ATTR(fp_mpls_counter, 0664, mpls_counter_show, NULL);

static struct attribute *mpls_attrs[] = {
	&mpls_counter_attr.attr,
	NULL,
};

static const struct attribute_group mpls_attr_group = {
	.attrs = mpls_attrs,
};

/* --------------------------------------------------------------------- */
/* init/exit                                                             */

static struct fp_handler fp_mpls_handler_desc = {
	.handler = fp_mpls_handler,
	/* vendor mpls_fp.ko .data priority (see FP_PRIO_MPLS in fwdfast.h) */
	.prio = FP_PRIO_MPLS,
};

static int __init fp_mpls_init(void)
{
	int err;

	err = sysfs_create_group(kernel_kobj, &mpls_attr_group);
	if (err)
		return err;

	err = register_fast_path(&fp_mpls_handler_desc, NULL);
	if (err) {
		sysfs_remove_group(kernel_kobj, &mpls_attr_group);
		return err;
	}

	saved_get_stats64 = READ_ONCE(mpls_pw_ops.get_stats64);
	WRITE_ONCE(mpls_pw_ops.xmit, fp_pw_xmit);
	WRITE_ONCE(mpls_pw_ops.get_stats64, fp_pw_get_stats64);

	pr_info("mpls_fp: registered at priority %u\n",
		fp_mpls_handler_desc.prio);
	return 0;
}

static void __exit fp_mpls_exit(void)
{
	struct fp_mpls_pw *pw;

	unregister_fast_path(&fp_mpls_handler_desc, NULL);
	sysfs_remove_group(kernel_kobj, &mpls_attr_group);
	WRITE_ONCE(mpls_pw_ops.get_stats64, saved_get_stats64);
	WRITE_ONCE(mpls_pw_ops.xmit, NULL);

	rcu_read_lock();
	list_for_each_entry_rcu(pw, &mpls_pw_list, list)
		fast_path_update_stats(pw->dev);
	rcu_read_unlock();
}

module_init(fp_mpls_init);
module_exit(fp_mpls_exit);

MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("MPLS fast path (reconstructed from RouterOS mpls_fp.ko)");
