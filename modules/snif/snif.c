// SPDX-License-Identifier: GPL-2.0
/*
 * RouterOS 7.26beta7 SNIF packet-streaming core.
 *
 * No GPL source ships for this module.  Recovered from the official
 * 5.6.3 arm64 misc/snif.ko by REA 6.10.1/Ghidra 12.2:
 *   snif_target   @ text+0xf8, 1240 bytes  (main sender, decompiled in full)
 *   snif_add      @ text+0x608, 200 bytes  (collector add / refcount)
 *   snif_remove   @ text+0x44,  164 bytes  (collector del / RCU free)
 *   snif_free, dst_cache_rcu_free, snif_destructor (4-byte no-op ret)
 * Exported contract used by ipt_snif.ko / ebt_snif.ko:
 *   snif_add(info) / snif_remove(info) / snif_target(skb, info, bridge)
 *
 * Behaviour notes (official offsets translated to 6.18 field names):
 *   - The target emits IPv4/UDP datagrams to the configured collector
 *     (target address, same UDP source and destination port), TTL 0xff,
 *     using the route-chosen source address, and dst_output().
 *   - A packet already addressed to any configured collector is not re-sent.
 *   - skb->destructor is set to the no-op snif_destructor; skbs carrying it
 *     are ignored (loop breaker).
 *   - The official module caches one dst per collector.  This port resolves
 *     the route per emitted packet and keeps no per-collector dst cache
 *     (simplification documented in the campaign report; observable wire
 *     format is unchanged).
 *
 * 6.18.60 adaptation notes:
 *   - prandom_u32()/global PRNG removed upstream; not needed here.
 *   - skb offset helpers (skb_network_header/skb_mac_header/skb_tail_pointer)
 *     replace the 5.6 numeric sk_buff offsets used by the official binary.
 *   - __ip_select_ident()/ip_send_check()/ip_route_output_ports() are the
 *     same primitives the official module uses.
 */

#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/skbuff.h>
#include <linux/ip.h>
#include <linux/udp.h>
#include <linux/in.h>
#include <linux/if_ether.h>
#include <linux/netdevice.h>
#include <linux/rtnetlink.h>
#include <linux/rcupdate.h>
#include <linux/refcount.h>
#include <linux/mutex.h>
#include <linux/ktime.h>
#include <net/net_namespace.h>
#include <net/route.h>
#include <net/ip.h>
#include <net/dst.h>

#include "snif.h"

struct snif_entry {
	struct list_head list;
	struct rcu_head rcu;
	refcount_t refs;
	__be32 addr;
	u32 port;
};

static LIST_HEAD(snif_head);
static DEFINE_MUTEX(snif_mutex);

static void snif_destructor(struct sk_buff *skb)
{
}

static struct snif_entry *snif_find_locked(__be32 addr, u32 port)
{
	struct snif_entry *e;

	list_for_each_entry(e, &snif_head, list) {
		if (e->addr == addr && e->port == port)
			return e;
	}
	return NULL;
}

void snif_add(void *inf)
{
	struct snif_info *info = inf;
	struct snif_entry *e;

	mutex_lock(&snif_mutex);
	e = snif_find_locked(info->addr, info->port);
	if (e) {
		refcount_inc(&e->refs);
	} else {
		e = kzalloc(sizeof(*e), GFP_KERNEL);
		if (e) {
			refcount_set(&e->refs, 1);
			e->addr = info->addr;
			e->port = info->port;
			list_add_rcu(&e->list, &snif_head);
		}
	}
	mutex_unlock(&snif_mutex);
}
EXPORT_SYMBOL(snif_add);

void snif_remove(void *inf)
{
	struct snif_info *info = inf;
	struct snif_entry *e;

	mutex_lock(&snif_mutex);
	e = snif_find_locked(info->addr, info->port);
	if (e && refcount_dec_and_test(&e->refs)) {
		list_del_rcu(&e->list);
		kfree_rcu(e, rcu);
	}
	mutex_unlock(&snif_mutex);
}
EXPORT_SYMBOL(snif_remove);

/*
 * Return true when this packet is already a SNIF stream datagram for any
 * configured collector (official loop breaker; the official code parses a
 * fixed 20-byte IPv4 header and the UDP destination port).
 */
static bool snif_is_stream_packet(struct sk_buff *skb)
{
	struct snif_entry *e;
	const struct iphdr *iph;
	const struct udphdr *uh;

	if (skb->protocol != htons(ETH_P_IP))
		return false;
	iph = (const struct iphdr *)skb_network_header(skb);
	uh = (const struct udphdr *)((const u8 *)iph + 20);
	if (iph->protocol != IPPROTO_UDP)
		return false;

	list_for_each_entry_rcu(e, &snif_head, list) {
		if (e->addr == iph->daddr && e->port == ntohs(uh->dest))
			return true;
	}
	return false;
}

static unsigned int snif_payload_len(struct sk_buff *skb,
				     const struct snif_info *info,
				     int bridge)
{
	unsigned int len = skb->len;
	int l3diff = skb_network_header(skb) - skb_mac_header(skb);
	bool vlan = (skb->vlan_proto == htons(ETH_P_8021Q) ||
		     skb->vlan_proto == htons(ETH_P_8021AD));

	if (info->mode == 0) {
		if (bridge)
			/* whole frame from the MAC header */
			return 5 + (skb->data - skb_mac_header(skb)) + len;
		if (vlan && l3diff == ETH_HLEN)
			return 5 + 16 + (skb_tail_pointer(skb) -
					 skb_network_header(skb)) + 2;
		/* normal IP frame or synthesized Ethernet header */
		return 5 + 14 + len;
	}
	/* timestamp mode: official adds 14 bytes on the IP path */
	return 12 + len + (bridge ? (skb->data - skb_mac_header(skb)) : ETH_HLEN);
}

static void snif_send_copy(struct snif_entry *e, const struct snif_info *info,
			   struct sk_buff *skb, int bridge)
{
	struct rtable *rt;
	struct flowi4 fl4;
	struct sk_buff *out;
	struct iphdr *iph;
	struct udphdr *uh;
	unsigned int plen, iplen, headroom;
	const u8 *src;
	u8 *p;

	plen = snif_payload_len(skb, info, bridge);
	iplen = 20 + 8 + plen;
	if (iplen > 0xffff)
		return;

	rt = ip_route_output_ports(&init_net, &fl4, NULL, e->addr, 0,
				   htons((u16)e->port), htons((u16)e->port),
				   IPPROTO_UDP, 0, 0);
	if (IS_ERR(rt)) {
		if (net_ratelimit())
			pr_info("snif: failed to find route %ld\n", PTR_ERR(rt));
		return;
	}

	headroom = LL_RESERVED_SPACE(rt->dst.dev);
	out = alloc_skb(iplen + headroom + 15, GFP_ATOMIC);
	if (!out) {
		dst_release(&rt->dst);
		return;
	}
	skb_reserve(out, headroom);
	skb_reset_network_header(out);
	iph = skb_put(out, 20);
	out->transport_header = out->network_header + 20;
	uh = skb_put(out, 8 + plen);

	iph->version = 4;
	iph->ihl = 5;
	iph->tos = 0;
	iph->tot_len = htons(iplen);
	iph->id = 0;
	iph->frag_off = 0;
	iph->ttl = 0xff;
	iph->protocol = IPPROTO_UDP;
	iph->saddr = fl4.saddr;
	iph->daddr = e->addr;
	__ip_select_ident(&init_net, iph, 1);
	ip_send_check(iph);

	uh->source = htons((u16)e->port);
	uh->dest = htons((u16)e->port);
	uh->len = htons(8 + plen);
	uh->check = 0;

	p = (u8 *)(uh + 1);
	if (info->mode == 0) {
		p[0] = 0x01;
		p[1] = 0x00;
		p[2] = 0x00;
		p[3] = 0x01;
		p[4] = 0x01;
		p += 5;

		if (!bridge) {
			if (skb->vlan_proto == htons(ETH_P_8021Q) ||
			    skb->vlan_proto == htons(ETH_P_8021AD)) {
				if (skb_network_header(skb) -
				    skb_mac_header(skb) == ETH_HLEN) {
					memcpy(p, skb_mac_header(skb), 12);
					memcpy(p + 12, &skb->vlan_proto, 2);
					*(__be16 *)(p + 14) =
						cpu_to_be16(skb->vlan_tci);
					src = skb_network_header(skb) - 2;
					plen = (skb_tail_pointer(skb) -
						skb_network_header(skb)) + 2;
					memcpy(p + 16, src, plen);
					goto out_send;
				}
			} else if (skb_network_header(skb) -
				   skb_mac_header(skb) == ETH_HLEN) {
				src = skb_mac_header(skb);
				plen = skb_tail_pointer(skb) -
				       skb_mac_header(skb);
				memcpy(p, src, plen);
				goto out_send;
			}
			/* No L2 header: synthesize a zero-MAC Ethernet header */
			memset(p, 0, 14);
			memcpy(p + 12, &skb->protocol, 2);
			memcpy(p + 14, skb->data, skb->len);
			goto out_send;
		}
		/* bridge target: whole frame from the MAC header */
		src = skb_mac_header(skb);
		plen = skb_tail_pointer(skb) - skb_mac_header(skb);
		memcpy(p, src, plen);
		goto out_send;
	}

	/* timestamp mode */
	{
		struct timespec64 ts;
		u64 usec;
		u32 sec, frac;

		ktime_get_real_ts64(&ts);
		usec = ts.tv_nsec / 1000;
		sec = (u32)ts.tv_sec + 2208988800u;	/* NTP epoch 1900 */
		frac = (u32)(usec * 0x10c6 + ((usec * 0x7bd) >> 11));
		*(__be32 *)p = cpu_to_be32(info->ident);
		*(__be32 *)(p + 4) = cpu_to_be32(sec);
		*(__be32 *)(p + 8) = cpu_to_be32(frac);
		memcpy(p + 12, skb->data, skb->len);
	}

out_send:
	out->destructor = snif_destructor;
	skb_dst_set(out, &rt->dst);
	dst_output(&init_net, out->sk, out);
}

void snif_target(struct sk_buff *skb, void *inf, int bridge)
{
	struct snif_info *info = inf;
	struct snif_entry *e;

	if (skb->destructor == snif_destructor)
		return;

	rcu_read_lock();
	if (snif_is_stream_packet(skb)) {
		rcu_read_unlock();
		return;
	}
	e = NULL;
	list_for_each_entry_rcu(e, &snif_head, list) {
		if (e->addr == info->addr && e->port == info->port)
			break;
	}
	if (!e || &e->list == &snif_head) {
		rcu_read_unlock();
		return;
	}
	snif_send_copy(e, info, skb, bridge);
	rcu_read_unlock();
}
EXPORT_SYMBOL(snif_target);

static int __init snif_init(void)
{
	return 0;
}

static void __exit snif_exit(void)
{
	struct snif_entry *e, *tmp;

	mutex_lock(&snif_mutex);
	list_for_each_entry_safe(e, tmp, &snif_head, list) {
		list_del_rcu(&e->list);
		kfree_rcu(e, rcu);
	}
	mutex_unlock(&snif_mutex);
}

module_init(snif_init);
module_exit(snif_exit);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("RouterOS 7.26 SNIF packet streaming core");
