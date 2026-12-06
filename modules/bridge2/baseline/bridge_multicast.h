/* SPDX-License-Identifier: GPL-2.0 */
/*
 * bridge_multicast.h - IGMP/MLD snooping structures and prototypes.
 *
 * Included from bridge2.h.  Vendor offsets are annotated where decoded;
 * the layouts follow the upstream 5.6 shapes with the RouterOS deltas
 * from the pseudocode (skb tag marking, switch-port flood awareness).
 */
#ifndef _BRIDGE2_MCAST_H
#define _BRIDGE2_MCAST_H

#include <net/addrconf.h>
#include <net/ipv6.h>

/* Multicast group key (5.6 shape). */
struct br_ip {
	union {
		__be32			ip4;
		struct in6_addr		ip6;
	} u;
	u16				vid;
	u8				proto;
};

static inline bool br_ip_equal(const struct br_ip *a, const struct br_ip *b)
{
	if (a->proto != b->proto || a->vid != b->vid)
		return false;
	switch (a->proto) {
	case htons(ETH_P_IP):
		return a->u.ip4 == b->u.ip4;
	case htons(ETH_P_IPV6):
		return ipv6_addr_equal(&a->u.ip6, &b->u.ip6);
	default:
		return false;
	}
}

static inline int br_ip_hash(const struct br_ip *ip, u32 seed)
{
	switch (ip->proto) {
	case htons(ETH_P_IP):
		return jhash_2words((__force u32)ip->u.ip4, ip->vid, seed);
	case htons(ETH_P_IPV6):
		return jhash(&ip->u.ip6, sizeof(ip->u.ip6), seed) ^ ip->vid;
	default:
		return jhash(ip, sizeof(*ip), seed);
	}
}

/* vendor: querier election state, 5.6 shape. */
struct bridge_mcast_querier {
	struct br_ip			addr;
	struct net_bridge_port __rcu	*port;
};

/* MDB entry: br_mdb_get() returns this; br_multicast_flood() walks
 * ->ports.  Vendor annotation: mdb+0x60 u16 checked in the RX path,
 * mdb+100 (0x64) bit0 = host joined.  Full layout refined from the
 * br_multicast pseudocode; kept in this header. */
struct net_bridge_mdb_entry {
	struct rhash_head		rhnode;
	struct br_ip			addr;
	struct list_head		ports;
	struct rcu_head			rcu;
	struct timer_list		timer;
	u16				rtr_flags;	/* vendor +0x60 */
	bool				host_joined;	/* vendor +0x64 bit0 */
	struct net_bridge		*br;
};

/* Per-port multicast group (flood targets). */
struct net_bridge_port_group {
	struct net_bridge_port		*port;
	struct list_head		list;
	struct rcu_head			rcu;
	struct timer_list		timer;
	struct br_ip			key;
	unsigned char			flags;
};

/* Per-port multicast state (vendor p+0x1d0 pointer target).  Timers are
 * added by bridge_multicast.c once their vendor offsets are decoded. */
struct net_bridge_mcast_port {
	struct timer_list		router_timer;
	struct list_head		ip4_rlist;
	struct list_head		ip6_rlist;
};

#endif /* _BRIDGE2_MCAST_H */
