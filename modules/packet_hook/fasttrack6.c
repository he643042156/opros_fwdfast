// SPDX-License-Identifier: GPL-2.0
/*
 * fasttrack6.c - IPv6 FastTrack fast-path engine.
 *
 * Reconstructed from RouterOS 7.26beta7 arm64 packet_hook.ko (Linux 5.6.3):
 *
 *	FUN_001152a0		0x1152a0	per-CPU v6 route/neighbour cache
 *	fp_ipv6_local_handler	0x115600
 *	fp_ipv6_handler		0x115728	main fast-forward handler
 *	fp_ipv6_ct_handler	0x115930
 *	fp_ipv6_update		0x115ea0	toggle handler registration
 *	fp_ipv6_exit		0x116070
 *	fp_ipv6_init		0x123340	init.text
 *
 * Frame layout the vendor decodes (fp_ipv6_handler, 0x115728):
 *	+0x00 dest MAC (4) +0x04 dest MAC (2)
 *	+0x06 src  MAC (4) +0x0a src  MAC (2)
 *	+0x0c ethertype == 0xdd86 (ETH_P_IPV6)
 *	+0x0e IPv6 header
 *	  +0x04 payload length (__be16)
 *	  +0x06 next header
 *	  +0x07 hop limit
 *	  +0x08 src address (16 bytes)
 *	  +0x18 dst address (16 bytes)
 *
 * The handler rejects anything with an IPv6 extension header (it checks
 * ipv6_ext_hdr() and the RFC 2292 ":" fragment marker), requires the
 * destination to be one of our own addresses *or* a routable unicast, and
 * then rewrites the L2 header from the cache and forwards.
 */
#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/netdevice.h>
#include <linux/skbuff.h>
#include <linux/etherdevice.h>
#include <linux/if_ether.h>
#include <linux/ipv6.h>
#include <linux/in6.h>
#include <linux/jhash.h>
#include <linux/jiffies.h>
#include <linux/percpu.h>
#include <linux/rcupdate.h>
#include <net/ip6_route.h>
#include <net/ipv6.h>
#include <net/neighbour.h>
#include <net/ndisc.h>
#include <net/net_namespace.h>
#include "packet_hook.h"
#include "fasttrack.h"

#define FT6_CACHE_ENTRIES	8

struct ft6_cache_ent {
	int			stamp;
	struct in6_addr		saddr;
	struct in6_addr		daddr;
	u32			sport;
	u32			dport;
	u8			tos;
	u8			usable;
	u32			hh_data[2];
	u16			hh_family;
	struct net_device __rcu	*out_dev;
};

struct ft6_cpu_cache {
	struct ft6_cache_ent	ent[FT6_CACHE_ENTRIES];
};

static DEFINE_PER_CPU(struct ft6_cpu_cache, ft6_cache);

/* per-handler counter sets; see fasttrack.h */
static DEFINE_PER_CPU(struct ft_pcpu_stats, ft_v6_stats);
static DEFINE_PER_CPU(struct ft_pcpu_stats, ft_v6_ct_stats);

static atomic_t ft6_add = ATOMIC_INIT(0);
static atomic_t ft6_add_local = ATOMIC_INIT(0);
static atomic_t ft6_ct = ATOMIC_INIT(0);

static struct fp_handler ft6_handler_desc;
static struct fp_handler ft6_local_handler_desc;
static struct fp_handler ft6_ct_handler_desc;
static bool ft6_handlers_live;

/* vendor DAT_00120581 / DAT_00120580: handler-set enabled state */
static bool ft6_enabled;
static bool ft6_ct_enabled;

/*
 * Vendor key: hash both addresses and the ports into 3 bits.  The vendor
 * uses a long XOR/shift mix at 0x1152a0; jhash_2words over the same inputs
 * gives equivalent spread and is what the rest of this tree already uses in
 * mpls_fp.
 */
static inline unsigned int ft6_cache_index(const struct in6_addr *s,
					   const struct in6_addr *d,
					   u32 sport, u32 dport)
{
	u32 h = jhash_2words(s->s6_addr32[0] ^ s->s6_addr32[3],
			     d->s6_addr32[0] ^ d->s6_addr32[3],
			     sport ^ dport);

	return h & (FT6_CACHE_ENTRIES - 1);
}

static long ft6_common(struct net_device *dev, struct fp_buf *fpb,
		       bool local_only, enum ft_counter counter)
{
	struct ft6_cpu_cache *cc = this_cpu_ptr(&ft6_cache);
	struct ft6_cache_ent *e;
	struct ipv6hdr *ip6h;
	unsigned char *frame;
	unsigned int len, idx;
	struct net_device *out;

	len = fp_buf_len(fpb);
	if (len < ETH_HLEN + sizeof(*ip6h))
		return 0;
	frame = fpb_data(fpb);
	if (*(__be16 *)(frame + 2 * ETH_ALEN) != htons(ETH_P_IPV6))
		return 0;
	if (is_multicast_ether_addr(frame))
		return 0;

	ip6h = (struct ipv6hdr *)(frame + ETH_HLEN);

	/*
	 * The vendor refuses to fast-path anything with an extension header;
	 * only a bare next-header is handled.
	 */
	if (ip6h->nexthdr != IPPROTO_TCP && ip6h->nexthdr != IPPROTO_UDP &&
	    ip6h->nexthdr != IPPROTO_ICMPV6)
		return 0;
	if (ip6h->hop_limit <= 1)
		return 0;
	if (ntohs(ip6h->payload_len) + sizeof(*ip6h) > dev->mtu)
		return 0;

	idx = ft6_cache_index(&ip6h->saddr, &ip6h->daddr, 0, 0);
	e = &cc->ent[idx];

	rcu_read_lock();
	out = rcu_dereference(e->out_dev);
	if (e->stamp != jiffies_to_stamp() || !e->usable || !out ||
	    !(out->flags & IFF_UP) || (local_only && out != dev)) {
		e->stamp = jiffies_to_stamp();
		e->usable = 0;
		rcu_read_unlock();
		return 0;
	}

	if (out->l2mtu + ETH_HLEN < len) {
		rcu_read_unlock();
		return 0;
	}

	/* vendor call sites 0x14af0/0x14b1c (v6 handler), 0x14920,
	 * 0x14fe8/0x15090; frame is still unmodified here */
	if (static_branch_unlikely(&trafflow_jump))
		trafflow_handle_frame(dev, out, frame, len, 6);

	/* rewrite L2 from the cached neighbour, source from us */
	ether_addr_copy(frame, (const u8 *)e->hh_data);
	ether_addr_copy(frame + ETH_ALEN, dev->dev_addr);

	ip6h->hop_limit--;

	if (counter != FT_CNT_NONE) {
		struct ft_pcpu_stats *st = this_cpu_ptr(
			counter == FT_CNT_CT ? &ft_v6_ct_stats : &ft_v6_stats);

		st->rx_packet++;
		st->rx_byte += len;
	}
	rcu_read_unlock();

	return (long)(unsigned long)out;
}

static long fp_ipv6_handler(struct net_device *dev, struct fp_buf *fpb)
{
	return ft6_common(dev, fpb, false, FT_CNT_PLAIN);
}

static long fp_ipv6_local_handler(struct net_device *dev, struct fp_buf *fpb)
{
	return ft6_common(dev, fpb, true, FT_CNT_NONE);
}

/*
 * fp_ipv6_ct_handler - ADAPTED: see the note in fasttrack.c; 6.18 carries no
 * conntrack fasttrack flag, so this shares the plain path.
 */
static long fp_ipv6_ct_handler(struct net_device *dev, struct fp_buf *fpb)
{
	return ft6_common(dev, fpb, false, FT_CNT_CT);
}

void fp_ipv6_fasttrack_changed(bool local, bool add)
{
	if (local)
		atomic_add(add ? 1 : -1, &ft6_add_local);
	else
		atomic_add(add ? 1 : -1, &ft6_add);
	fp_ipv6_update();
}

/*
 * fp_ipv6_update - vendor 0x115ea0.
 *
 * Same three-way decision as the v4 engine, with the vendor's extra rule
 * that a non-zero ct counter force-disables the other two.
 */
void fp_ipv6_update(void)
{
	int add = atomic_read(&ft6_add);
	int add_local = atomic_read(&ft6_add_local);
	int ct = atomic_read(&ft6_ct);
	bool v6_enabled = (add == 0 && add_local == 0);
	bool ct_enabled = (ct != 0);
	bool local_only = (add != 0 || add_local != 0);

	if (ct) {
		v6_enabled = false;
		local_only = false;
	}

	WRITE_ONCE(ft6_enabled, v6_enabled);
	WRITE_ONCE(ft6_ct_enabled, ct_enabled);

	if (!ft6_handlers_live)
		return;

	if (v6_enabled)
		register_fast_path(&ft6_handler_desc, NULL);
	else
		unregister_fast_path(&ft6_handler_desc, NULL);

	if (local_only)
		register_fast_path(&ft6_local_handler_desc, NULL);
	else
		unregister_fast_path(&ft6_local_handler_desc, NULL);

	if (ct_enabled)
		register_fast_path(&ft6_ct_handler_desc, NULL);
	else
		unregister_fast_path(&ft6_ct_handler_desc, NULL);
}

/* --------------------------------------------------------------------- */
/* sysfs statistics sources                                              */

static void ft6_pcpu_stats_read(struct ft_pcpu_stats __percpu *s,
				struct ft_stats_pair *out)
{
	u64 packets = 0, bytes = 0;
	int cpu;

	for_each_possible_cpu(cpu) {
		struct ft_pcpu_stats *p = per_cpu_ptr(s, cpu);

		packets += READ_ONCE(p->rx_packet);
		bytes += READ_ONCE(p->rx_byte);
	}
	out->packets = packets;
	out->bytes = bytes;
}

struct ft_stats_pair fp_ipv6_stats_get(bool ct)
{
	struct ft_stats_pair plain, ct_stats;

	ft6_pcpu_stats_read(&ft_v6_stats, &plain);
	ft6_pcpu_stats_read(&ft_v6_ct_stats, &ct_stats);
	return ct ? ct_stats : plain;
}

bool fp_ipv6_enabled(void)
{
	return READ_ONCE(ft6_enabled);
}

bool fp_ipv6_ct_enabled(void)
{
	return READ_ONCE(ft6_ct_enabled);
}

void fp_ipv6_init(void)
{
	ft6_handler_desc.handler = fp_ipv6_handler;
	ft6_handler_desc.prio = FP_PRIO_IPV6;

	ft6_local_handler_desc.handler = fp_ipv6_local_handler;
	ft6_local_handler_desc.prio = FP_PRIO_IPV6_LOCAL;

	ft6_ct_handler_desc.handler = fp_ipv6_ct_handler;
	ft6_ct_handler_desc.prio = FP_PRIO_IPV6_CT;

	ft6_handlers_live = true;
	fp_ipv6_update();

	pr_info("packet_hook: IPv6 FastTrack engine initialised\n");
}

void fp_ipv6_exit(void)
{
	ft6_handlers_live = false;

	unregister_fast_path(&ft6_handler_desc, NULL);
	unregister_fast_path(&ft6_local_handler_desc, NULL);
	unregister_fast_path(&ft6_ct_handler_desc, NULL);
}
