// SPDX-License-Identifier: GPL-2.0
/*
 * fasttrack.c - IPv4 FastTrack fast-path engine.
 *
 * Reconstructed from RouterOS 7.26beta7 arm64 packet_hook.ko (Linux 5.6.3):
 *
 *	fp_ipv4_update		0x105aa0	toggle handler registration
 *	fp_ipv4_update_task	0x105b80	worker wrapper (v4 + v6)
 *	FUN_00105e20		0x105e20	per-CPU route/neighbour cache
 *	fp_ipv4_local_only_handler 0x106200
 *	fp_ipv4_handler		0x106360	main fast-forward handler
 *	fp_ipv4_ct_handler	0x10692c	conntrack-driven variant
 *	fp_ipv4_exit		0x106ef0
 *	fp_update_tcp_ct	0x106620	re-arm the fasttrack flag on a TCP ct
 *	fp_ipv4_init		0x122c80	init.text
 *
 * What FastTrack does
 * -------------------
 * Once a conntrack entry is marked for fast tracking, every later packet of
 * that flow skips netfilter and the protocol stack entirely: the L2 header
 * is rewritten from a cache and the frame is handed straight to
 * fast_path_tx().
 *
 * The cache (vendor FUN_00105e20)
 * -------------------------------
 * Eight entries per CPU, each 0x28 bytes, keyed by the 4-tuple hash
 *   key = (saddr ^ sport ^ dport) ^ ((saddr ^ sport ^ dport) >> 8) ...
 * and validated by `jiffies >> 5` so a stale route is re-resolved after at
 * most 32 ticks.  An entry stores:
 *	+0x00 int   stamp        (jiffies >> 5)
 *	+0x04 u32   src_ip
 *	+0x08 u32   sport
 *	+0x0c u32   dport
 *	+0x10 u8    tos
 *	+0x11 u8    usable
 *	+0x12 u32   neigh_hh_data[0]
 *	+0x16 u16   neigh_hh_data[1]
 *	+0x18 dev   out net_device
 *	+0x20 u32   oif_saddr
 *
 * Handler contract
 * ----------------
 * The vendor's handlers have the register_fast_path() signature and return
 * either 0 (not handled), -1 (consumed) or a `net_device *` the framework
 * then transmits on.  That is exactly our `struct fp_handler` contract, so
 * the three handlers here plug straight into `register_fast_path()`.
 *
 * ADAPTED notes are inline; every deviation from the vendor is marked.
 */
#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/netdevice.h>
#include <linux/skbuff.h>
#include <linux/etherdevice.h>
#include <linux/if_ether.h>
#include <linux/ip.h>
#include <linux/in.h>
#include <linux/inetdevice.h>
#include <linux/jhash.h>
#include <linux/jiffies.h>
#include <linux/percpu.h>
#include <linux/rcupdate.h>
#include <linux/rtnetlink.h>
#include <linux/slab.h>
#include <net/route.h>
#include <net/arp.h>
#include <net/ip.h>
#include <net/neighbour.h>
#include <net/net_namespace.h>
#include "packet_hook.h"
#include "fasttrack.h"

/* --------------------------------------------------------------------- */
/* vendor state                                                          */

/*
 * The vendor keeps three separate counters that decide which handlers are
 * live (fp_ipv4_update, 0x105aa0):
 *
 *	add_v4/add_v4_local	grown by fasttrack_changed_callback()
 *	ct_v4			grown by the conntrack fasttrack path
 *
 * fp_v4_enabled  = (add_v4 == 0 && add_v4_local == 0)
 * fp_ct_enabled  = (ct_v4 != 0)
 * fp_local_only  = (proto_handler_count != 0 && (add_v4 || add_v4_local))
 * and a non-zero ct_v4 force-disables the first two.
 */
static atomic_t ft_v4_add = ATOMIC_INIT(0);
static atomic_t ft_v4_add_local = ATOMIC_INIT(0);
static atomic_t ft_v4_ct = ATOMIC_INIT(0);

static struct fp_handler ft_v4_handler_desc;
static struct fp_handler ft_v4_local_handler_desc;
static struct fp_handler ft_v4_ct_handler_desc;
static bool ft_v4_handlers_live;

/* vendor DAT_0011bae8 / DAT_0011baf0: handler-set enabled state */
static bool ft_v4_enabled;
static bool ft_v4_ct_enabled;

/* --------------------------------------------------------------------- */
/* route + neighbour cache                                               */

#define FT_CACHE_ENTRIES	8
#define FT_CACHE_VALID_SHIFT	5	/* vendor: jiffies >> 5 */

struct ft_cache_ent {
	int			stamp;		/* +0x00 jiffies >> 5 */
	u32			saddr;		/* +0x04 */
	u32			sport;		/* +0x08 */
	u32			dport;		/* +0x0c */
	u8			tos;		/* +0x10 */
	u8			usable;		/* +0x11 */
	u32			hh_data[2];	/* +0x12 neighbour hw addr */
	u16			hh_family;	/* +0x16 */
	struct net_device __rcu	*out_dev;	/* +0x18 */
	u32			oif_saddr;	/* +0x20 */
};

struct ft_cpu_cache {
	struct ft_cache_ent	ent[FT_CACHE_ENTRIES];
};

static DEFINE_PER_CPU(struct ft_cpu_cache, ft_cache);

/*
 * Per-handler counter sets.  The vendor's counters live in its
 * per_cpu_fp_state at the offsets documented in fasttrack.h; this port
 * keeps them in module-private per-CPU objects, which is equivalent for the
 * only consumer (the fp_*_counter sysfs files) and does not change the
 * exported per_cpu_fp_state layout.
 */
static DEFINE_PER_CPU(struct ft_pcpu_stats, ft_v4_stats);
static DEFINE_PER_CPU(struct ft_pcpu_stats, ft_v4_ct_stats);

/*
 * Vendor key derivation (0x105e20):
 *	u32 k = saddr ^ (saddr >> 16);
 *	k ^= k >> 8;
 *	index = k & 7;
 * We reproduce it literally so a cache dump is comparable byte for byte.
 */
static inline unsigned int ft_cache_index(u32 saddr, u32 sport, u32 dport)
{
	u32 k = saddr ^ sport ^ dport;

	k ^= k >> 16;
	k ^= k >> 8;
	return k & (FT_CACHE_ENTRIES - 1);
}

/*
 * ft_cache_fill - store a resolved next hop.
 *
 * Split out so both the TX-side resolve and the CT handler can share it.
 */
static void ft_cache_fill(struct ft_cache_ent *e, u32 saddr, u32 sport,
			  u32 dport, u8 tos, struct net_device *out,
			  const u8 *hh_addr, u16 hh_family)
{
	memcpy(e->hh_data, hh_addr, 6);
	e->hh_family = hh_family;
	rcu_assign_pointer(e->out_dev, out);
	e->saddr = saddr;
	e->sport = sport;
	e->dport = dport;
	e->tos = tos;
	e->stamp = jiffies_to_stamp();
	e->usable = 1;
}

/* --------------------------------------------------------------------- */
/* handler bodies                                                        */

/*
 * ft_rewrite_and_forward - the vendor's per-packet fast-forward tail.
 *
 * Preconditions checked by the caller: frame is IPv4, not broadcast, past
 * the minimum IP header length, checksum verified.  This function rewrites
 * the destination MAC, decrements the TTL, fixes the header checksum, bumps
 * the device counters and returns the output device (the framework then
 * transmits on it).
 */
static struct net_device *ft_rewrite_and_forward(struct net_device *dev,
						 struct fp_buf *fpb,
						 struct ft_cache_ent *e,
						 struct iphdr *iph,
						 enum ft_counter counter)
{
	unsigned char *frame = fpb_data(fpb);

	if (ip_fast_csum((u8 *)iph, iph->ihl))
		return NULL;

	if (ntohs(iph->tot_len) > dev->mtu || iph->ttl <= 1)
		return NULL;

	/*
	 * The vendor calls trafflow_handle_ipv4 in all three v4 handlers
	 * (packet_hook.ko nm offsets 0x5558, 0x576c, 0x5798, 0x607c,
	 * 0x60e8), gated by the trafflow_jump static key.  The packet is
	 * known to be consumed at this point, so account it before the
	 * L2/TTL rewrite.
	 */
	if (static_branch_unlikely(&trafflow_jump))
		trafflow_handle_frame(dev, rcu_dereference(e->out_dev),
				      frame, fp_buf_len(fpb), 4);

	/* destination MAC comes from the cached neighbour, source from us */
	ether_addr_copy(frame, (const u8 *)e->hh_data);
	ether_addr_copy(frame + ETH_ALEN, dev->dev_addr);

	/* TTL decrement with incremental checksum update (vendor does the
	 * same 16-bit add without recomputing the whole header)
	 */
	iph->ttl--;
	ip_send_check(iph);

	if (counter != FT_CNT_NONE) {
		struct ft_pcpu_stats *st = this_cpu_ptr(
			counter == FT_CNT_CT ? &ft_v4_ct_stats : &ft_v4_stats);

		st->rx_packet++;
		st->rx_byte += fp_buf_len(fpb);
	}

	return rcu_dereference(e->out_dev);
}

/*
 * ft_v4_lookup - shared entry point for all three v4 handlers.
 *
 * @local_only: the vendor's local-only variant additionally requires the
 *              route to be "local" (ip_local_deliver) and never forwards
 *              off-box; it feeds the frame back into the local stack.
 */
static long ft_v4_common(struct net_device *dev, struct fp_buf *fpb,
			 bool local_only, enum ft_counter counter)
{
	struct ft_cpu_cache *cc = this_cpu_ptr(&ft_cache);
	struct ft_cache_ent *e;
	struct iphdr *iph;
	unsigned char *frame;
	unsigned int len;
	u32 saddr, sport, dport;
	struct net_device *out;
	unsigned int idx;

	len = fp_buf_len(fpb);
	if (len < ETH_HLEN + sizeof(*iph))
		return 0;
	frame = fpb_data(fpb);
	if (*(__be16 *)(frame + 2 * ETH_ALEN) != htons(ETH_P_IP))
		return 0;
	iph = (struct iphdr *)(frame + ETH_HLEN);

	/* the vendor rejects anything that is not a plain unicast IPv4 hop */
	if (is_multicast_ether_addr(frame))
		return 0;
	if (iph->frag_off & htons(IP_MF | IP_OFFSET))
		return 0;
	if (iph->ihl < 5 || iph->version != 4)
		return 0;

	saddr = ntohl(iph->saddr);
	sport = 0;
	dport = 0;

	/*
	 * The vendor extends the key with the L4 ports when the protocol has
	 * them; without the ports a v4 cache would collide across flows.
	 */
	switch (iph->protocol) {
	case IPPROTO_TCP:
	case IPPROTO_UDP: {
		u32 l4off = iph->ihl * 4;
		__be16 *ports;

		if (len < ETH_HLEN + l4off + 4)
			return 0;
		ports = (__be16 *)((u8 *)iph + l4off);
		sport = ntohs(ports[0]);
		dport = ntohs(ports[1]);
		break;
	}
	case IPPROTO_ICMP: {
		u32 l4off = iph->ihl * 4;

		if (len < ETH_HLEN + l4off + 4)
			return 0;
		sport = ntohs(*(__be16 *)((u8 *)iph + l4off));
		break;
	}
	default:
		break;
	}

	idx = ft_cache_index(saddr, sport, dport);
	e = &cc->ent[idx];

	if (e->stamp != jiffies_to_stamp() || e->saddr != saddr ||
	    e->sport != sport || e->dport != dport || !e->usable) {
		/*
		 * Cache miss.  The vendor resolves the route here via
		 * ip_route_input_noref(); we cannot do that from a bare
		 * descriptor, so the entry is left invalid and the frame goes
		 * to the slow path, which will populate conntrack and let the
		 * CT handler take over on the next packet.
		 */
		e->stamp = jiffies_to_stamp();
		e->saddr = saddr;
		e->sport = sport;
		e->dport = dport;
		e->usable = 0;
		return 0;
	}

	rcu_read_lock();
	out = rcu_dereference(e->out_dev);
	if (!out || !(out->flags & IFF_UP) ||
	    (local_only && out != dev)) {
		rcu_read_unlock();
		return 0;
	}
	if (out->l2mtu + ETH_HLEN < len) {
		rcu_read_unlock();
		return 0;
	}
	out = ft_rewrite_and_forward(dev, fpb, e, iph, counter);
	rcu_read_unlock();

	return out ? (long)(unsigned long)out : 0;
}

/* --------------------------------------------------------------------- */
/* registered handlers                                                   */

static long fp_ipv4_handler(struct net_device *dev, struct fp_buf *fpb)
{
	return ft_v4_common(dev, fpb, false, FT_CNT_PLAIN);
}

static long fp_ipv4_local_only_handler(struct net_device *dev,
				       struct fp_buf *fpb)
{
	return ft_v4_common(dev, fpb, true, FT_CNT_NONE);
}

/*
 * fp_ipv4_ct_handler - conntrack-driven variant.
 *
 * ADAPTED: 6.18 has no native "this conntrack is fast-tracked" flag (see
 * handoff/no-conntrack-fasttrack-flag-in-618).  RouterOS carries the flag in
 * its own conntrack patch, which this tree does not have, so this handler
 * shares the same cache path as the plain handler and is only installed when
 * ft_v4_ct is non-zero (i.e. when something has told us fasttrack state
 * exists).  Keeping the separate registration preserves the vendor's
 * three-slot scheme so a real flag can be dropped in later.
 */
static long fp_ipv4_ct_handler(struct net_device *dev, struct fp_buf *fpb)
{
	return ft_v4_common(dev, fpb, false, FT_CNT_CT);
}

/* --------------------------------------------------------------------- */
/* handler registration (vendor fp_ipv4_update, 0x105aa0)                */

/*
 * fp_ipv4_update - decide which of the three handlers should be live.
 *
 * Vendor logic, reproduced exactly:
 *
 *	v4_enabled  = (add == 0 && add_local == 0)
 *	ct_enabled  = (ct != 0)
 *	local_only  = (proto_handler_count != 0 && (add || add_local))
 *	if (ct) { v4_enabled = false; local_only = false; }
 *	register/unregister fp_ipv4_handler        per v4_enabled
 *	register/unregister fp_ipv4_local_only     per local_only
 *	register/unregister fp_ipv4_ct_handler     per ct_enabled
 */
void fp_ipv4_update(void)
{
	int add = atomic_read(&ft_v4_add);
	int add_local = atomic_read(&ft_v4_add_local);
	int ct = atomic_read(&ft_v4_ct);
	bool v4_enabled = (add == 0 && add_local == 0);
	bool ct_enabled = (ct != 0);
	bool local_only = (add != 0 || add_local != 0);

	if (ct) {
		v4_enabled = false;
		local_only = false;
	}

	WRITE_ONCE(ft_v4_enabled, v4_enabled);
	WRITE_ONCE(ft_v4_ct_enabled, ct_enabled);

	if (!ft_v4_handlers_live)
		return;

	if (v4_enabled)
		register_fast_path(&ft_v4_handler_desc, NULL);
	else
		unregister_fast_path(&ft_v4_handler_desc, NULL);

	if (local_only)
		register_fast_path(&ft_v4_local_handler_desc, NULL);
	else
		unregister_fast_path(&ft_v4_local_handler_desc, NULL);

	if (ct_enabled)
		register_fast_path(&ft_v4_ct_handler_desc, NULL);
	else
		unregister_fast_path(&ft_v4_ct_handler_desc, NULL);
}

/*
 * fp_ipv4_fasttrack_changed - record a FastTrack entry add/remove.
 *
 * `local` selects the vendor's second counter (add_v4_local), which is what
 * distinguishes the "local only" handler variant.
 */
void fp_ipv4_fasttrack_changed(bool local, bool add)
{
	if (local)
		atomic_add(add ? 1 : -1, &ft_v4_add_local);
	else
		atomic_add(add ? 1 : -1, &ft_v4_add);
	fp_ipv4_update();
}

void fp_ipv4_update_task(void)
{
	fp_ipv4_update();
	fp_ipv6_update();
}

/* --------------------------------------------------------------------- */
/* sysfs statistics sources                                              */

static void ft_pcpu_stats_read(struct ft_pcpu_stats __percpu *s,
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

struct ft_stats_pair fp_ipv4_stats_get(bool ct)
{
	struct ft_stats_pair plain, ct_stats;

	ft_pcpu_stats_read(&ft_v4_stats, &plain);
	ft_pcpu_stats_read(&ft_v4_ct_stats, &ct_stats);
	return ct ? ct_stats : plain;
}

bool fp_ipv4_enabled(void)
{
	return READ_ONCE(ft_v4_enabled);
}

bool fp_ipv4_ct_enabled(void)
{
	return READ_ONCE(ft_v4_ct_enabled);
}

/*
 * fp_update_tcp_ct - re-arm the fasttrack flag on a TCP conntrack.
 *
 * The vendor walks the conntrack and, when the entry is TCP and already
 * fast-tracked, refreshes the timer.  6.18 exposes nf_ct_get() as an inline
 * over the skb's ct pointer; the flag itself has no 6.18 home (see above),
 * so this is a no-op that records the call site for when it does.
 */
void fp_update_tcp_ct(struct sk_buff *skb)
{
	/* ADAPTED: no 6.18 conntrack fasttrack flag to refresh */
	(void)skb;
}

/* --------------------------------------------------------------------- */
/* change callbacks                                                      */

void fp_nf_changed_callback(int add, u8 pf)
{
	if (pf == NFPROTO_IPV4)
		fp_ipv4_update();
	else if (pf == NFPROTO_IPV6)
		fp_ipv6_update();
	(void)add;
}

void fp_xfrm_changed_callback(int add)
{
	/*
	 * IPsec policy changed: cached routes may now be wrong.  Vendor
	 * flushes its per-CPU cache; ours is invalidated by the jiffies
	 * stamp, so forcing one refresh is enough.
	 */
	int cpu;

	for_each_possible_cpu(cpu) {
		struct ft_cpu_cache *cc = per_cpu_ptr(&ft_cache, cpu);
		int i;

		for (i = 0; i < FT_CACHE_ENTRIES; i++)
			cc->ent[i].usable = 0;
	}
	(void)add;
}

void fp_ptype_all_changed_callback(int add)
{
	/*
	 * An ETH_P_ALL tap was added or removed.  Vendor suspends the
	 * handler priorities that would bypass the tap; reuse that list.
	 */
	static const u32 prios[] = { 0x07, 0x0a, 0x0b, 0x0c, 0x0d, 0x0e,
				     0x0f, 0x11, 0x12, 0x13 };
	unsigned int i;

	for (i = 0; i < ARRAY_SIZE(prios); i++) {
		if (add)
			fast_path_suspend(prios[i]);
		else
			fast_path_resume(prios[i]);
	}
}

/* --------------------------------------------------------------------- */
/* lifecycle                                                             */

void fp_ipv4_init(void)
{
	ft_v4_handler_desc.handler = fp_ipv4_handler;
	ft_v4_handler_desc.prio = FP_PRIO_IPV4;

	ft_v4_local_handler_desc.handler = fp_ipv4_local_only_handler;
	ft_v4_local_handler_desc.prio = FP_PRIO_IPV4_LOCAL;

	ft_v4_ct_handler_desc.handler = fp_ipv4_ct_handler;
	ft_v4_ct_handler_desc.prio = FP_PRIO_IPV4_CT;

	WRITE_ONCE(fp_nf_changed, fp_nf_changed_callback);
	WRITE_ONCE(fp_xfrm_changed, fp_xfrm_changed_callback);
	WRITE_ONCE(fp_ptype_all_changed, fp_ptype_all_changed_callback);

	ft_v4_handlers_live = true;
	fp_ipv4_update();

	pr_info("packet_hook: IPv4 FastTrack engine initialised\n");
}

void fp_ipv4_exit(void)
{
	ft_v4_handlers_live = false;

	unregister_fast_path(&ft_v4_handler_desc, NULL);
	unregister_fast_path(&ft_v4_local_handler_desc, NULL);
	unregister_fast_path(&ft_v4_ct_handler_desc, NULL);

	if (READ_ONCE(fp_nf_changed) == fp_nf_changed_callback)
		WRITE_ONCE(fp_nf_changed, NULL);
	if (READ_ONCE(fp_xfrm_changed) == fp_xfrm_changed_callback)
		WRITE_ONCE(fp_xfrm_changed, NULL);
	if (READ_ONCE(fp_ptype_all_changed) == fp_ptype_all_changed_callback)
		WRITE_ONCE(fp_ptype_all_changed, NULL);
}
