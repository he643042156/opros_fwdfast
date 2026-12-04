/* SPDX-License-Identifier: GPL-2.0 */
/*
 * vxlan2.h - RouterOS 7.26beta7 vxlan2.ko private declarations.
 *
 * vxlan2.ko is a RouterOS fork of the Linux VXLAN driver (5.14-era core
 * with nexthop FDB support) with the RouterOS packet_hook fast path
 * bolted on.  Device, socket, config and remote-destination structures
 * come straight from the public <net/vxlan.h> of the 6.18.60 target
 * kernel; the per-netns state, the FDB entry and the module glue are
 * private and declared here.
 *
 * Vendor module image sha256 (decompile target):
 *	ccab5bbfe4bba901d3dae3dda0944a859f10531c12950806a963ec940e11a355
 */
#ifndef _VXLAN2_H
#define _VXLAN2_H

#include <linux/kernel.h>
#include <linux/hash.h>
#include <linux/list.h>
#include <linux/netdevice.h>
#include <linux/rhashtable.h>
#include <linux/rcupdate.h>
#include <linux/if_link.h>
#include <linux/neighbour.h>
#include <net/ndisc.h>
#include <net/net_namespace.h>
#include <net/vxlan.h>
#include <net/switchdev.h>
#include <net/nexthop.h>

#include "fwdfast.h"

#define VXLAN2_VERSION	"1.0"

/* Hash sizes used by the vendor module (unchanged in upstream). */
#define PORT_HASH_BITS	8
#define PORT_HASH_SIZE	(1 << PORT_HASH_BITS)

/* Copy of the 5.14-era default ageing timer period (seconds). */
#define FDB_AGE_DEFAULT 300
#define FDB_AGE_INTERVAL (FDB_AGE_DEFAULT * HZ)

/* Per-network namespace state (vendor vxlan_net, from vxlan_init_net
 * 0x101360 and the sock hash at vn+0x10 of the vendor image). */
struct vxlan_net {
	struct list_head	vxlan_list;
	/* sock_list is protected by rtnl lock */
	struct hlist_head	sock_list[PORT_HASH_SIZE];
	struct notifier_block	nexthop_notifier_block;
};

/* FDB hash key: the vendor (5.14 base) keyed its per-device FDB by MAC
 * address only; the vni is part of the key so that the same code also
 * covers flow-based devices. */
struct vxlan2_fdb_key {
	u8			eth_addr[ETH_ALEN];
	__be32			vni;
};

/* Forwarding table entry (vendor struct vxlan_fdb). */
struct vxlan2_fdb {
	struct rhash_head	rhnode;
	struct rcu_head		rcu;
	unsigned long		updated;	/* jiffies */
	unsigned long		used;
	struct list_head	remotes;	/* list of struct vxlan_rdst */
	struct vxlan2_fdb_key	key;
	u16			state;		/* see ndm_state */
	u16			flags;		/* see ndm_flags and below */
	struct list_head	nh_list;	/* list of nexthops referencing this */
	struct hlist_node	fdb_node;	/* linked into vxlan->fdb_list */
	struct nexthop __rcu	*nh;
	struct vxlan_dev __rcu	*vdev;		/* owning device */
};

#define NTF_VXLAN_ADDED_BY_USER	0x100

/* Module globals */
extern unsigned int vxlan_net_id;
extern const struct rhashtable_params vxlan2_fdb_rht_params;
extern const u8 all_zeros_mac[ETH_ALEN + 2];

static inline struct vxlan_net *vxlan2_net(struct net *net)
{
	return net_generic(net, vxlan_net_id);
}

static inline struct vxlan_dev *netdev_to_vxlan(struct net_device *dev)
{
	return netdev_priv(dev);
}

/*
 * The upstream driver keeps these three helpers in the private
 * drivers/net/vxlan/vxlan_private.h, which is not visible to modules.
 * They are re-stated here with the same semantics so vxlan2 can use them.
 */
static inline bool vxlan2_addr_equal(const union vxlan_addr *a,
				     const union vxlan_addr *b)
{
	if (a->sa.sa_family != b->sa.sa_family)
		return false;
#if IS_ENABLED(CONFIG_IPV6)
	if (a->sa.sa_family == AF_INET6)
		return ipv6_addr_equal(&a->sin6.sin6_addr, &b->sin6.sin6_addr);
#endif
	return a->sin.sin_addr.s_addr == b->sin.sin_addr.s_addr;
}

static inline int vxlan2_nla_put_addr(struct sk_buff *skb, int attr,
				      const union vxlan_addr *ip)
{
#if IS_ENABLED(CONFIG_IPV6)
	if (ip->sa.sa_family == AF_INET6)
		return nla_put_in6_addr(skb, attr, &ip->sin6.sin6_addr);
#endif
	return nla_put_in_addr(skb, attr, ip->sin.sin_addr.s_addr);
}

static inline int vxlan2_nla_get_addr(union vxlan_addr *ip,
				      const struct nlattr *nla)
{
	if (nla_len(nla) >= sizeof(struct in6_addr)) {
#if IS_ENABLED(CONFIG_IPV6)
		ip->sin6.sin6_addr = nla_get_in6_addr(nla);
		ip->sa.sa_family = AF_INET6;
		return 0;
#else
		return -EAFNOSUPPORT;
#endif
	} else if (nla_len(nla) >= sizeof(__be32)) {
		ip->sin.sin_addr.s_addr = nla_get_in_addr(nla);
		ip->sa.sa_family = AF_INET;
		return 0;
	}
	return -EAFNOSUPPORT;
}

/* Socket hash head (vendor vs_head 0x1007f0). */
static inline struct hlist_head *vs2_head(struct net *net, __be16 port)
{
	return &vxlan2_net(net)->sock_list[hash_32(ntohs(port), PORT_HASH_BITS)];
}

/* VNI hash head inside a socket (upstream vxlan_private.h helper). */
static inline struct hlist_head *vni_head(struct vxlan_sock *vs, __be32 vni)
{
	return &vs->vni_list[hash_32((__force u32)vni, VNI_HASH_BITS)];
}

/* First remote of an fdb, NULL when the fdb is nexthop-driven. */
static inline struct vxlan_rdst *first_remote_rcu(struct vxlan2_fdb *f)
{
	if (rcu_access_pointer(f->nh))
		return NULL;
	return list_first_or_null_rcu(&f->remotes, struct vxlan_rdst, list);
}

static inline struct vxlan_rdst *first_remote_rtnl(struct vxlan2_fdb *f)
{
	if (rcu_access_pointer(f->nh))
		return NULL;
	if (list_empty(&f->remotes))
		return NULL;
	return list_first_entry(&f->remotes, struct vxlan_rdst, list);
}

/* COMPAT: ___neigh_lookup() is a static inline in include/net/neighbour.h
 * and the struct neigh_table walking helpers are not exported to modules
 * on 6.18.60.  The raw fast path needs a lockless neighbour lookup by
 * destination address, mirroring the vendor's local copies of
 * ___neigh_lookup (0x1003d8), neigh_key_eq32 (0x1003c4) and
 * arp_hashfn (0x1004c8).  Only public struct members are touched. */
struct neighbour *vxlan2_neigh_lookup(struct neigh_table *tbl,
				      const void *pkey,
				      struct net_device *dev);

/*
 * 6.18 provides nexthop_put() as a static inline in <net/nexthop.h>
 * (refcount_dec_and_test + call_rcu(nexthop_free_rcu)), which is exactly
 * the vendor's local copy FUN_00101978, so no module-local helper is
 * needed here.
 */

/* vxlan2_core.c */
int vxlan2_sock_init(void);
void vxlan2_sock_fini(void);

/* vxlan2_fdb.c */
u32 vxlan2_eth_mac_hash(const u8 *addr);
struct vxlan2_fdb *vxlan2_find_mac(struct vxlan_dev *vxlan, const u8 *mac,
				   __be32 vni);
struct vxlan2_fdb *vxlan2_find_mac_rcu(struct vxlan_dev *vxlan, const u8 *mac,
				       __be32 vni);
struct vxlan2_fdb *vxlan2_find_mac_tx(struct vxlan_dev *vxlan, const u8 *mac,
				       __be32 vni);
struct vxlan_rdst *vxlan2_fdb_find_rdst(struct vxlan2_fdb *f,
					const union vxlan_addr *ip,
					__be16 port, __be32 vni,
					u32 ifindex);
int vxlan2_fdb_update(struct vxlan_dev *vxlan, const u8 *mac,
		      const union vxlan_addr *ip, __u16 state, __u16 flags,
		      __be16 port, __be32 src_vni, __be32 vni,
		      __u32 ifindex, __u16 ndm_flags, u32 nhid,
		      bool swdev_notify, struct netlink_ext_ack *extack);
int vxlan2_fdb_delete(struct vxlan_dev *vxlan, const unsigned char *addr,
		      union vxlan_addr ip, __be16 port, __be32 src_vni,
		      __be32 vni, u32 ifindex, bool swdev_notify);
void vxlan2_fdb_destroy(struct vxlan_dev *vxlan, struct vxlan2_fdb *f,
			bool swdev_notify, bool extlearn);
int vxlan2_fdb_notify(struct vxlan_dev *vxlan, struct vxlan2_fdb *f,
		      struct vxlan_rdst *rd, int type, bool swdev_notify,
		      struct netlink_ext_ack *extack);
void vxlan2_fdb_flush(struct vxlan_dev *vxlan, bool skip_static);
void vxlan2_dst_free(struct rcu_head *head);
void vxlan2_snoop(struct net_device *dev, const union vxlan_addr *src_ip,
		  const u8 *src_mac, u32 src_ifindex, __be32 vni);
void vxlan2_migrate(struct vxlan_dev *vxlan, const u8 *mac,
		    struct vxlan_rdst *rdst, const union vxlan_addr *new_ip,
		    bool update);
void vxlan2_default_dst_notify(struct vxlan_dev *vxlan,
			       struct vxlan_rdst *rdst);
int vxlan2_fdb_replay(const struct net_device *dev, __be32 vni,
		      struct notifier_block *nb,
		      struct netlink_ext_ack *extack);
void vxlan2_fdb_clear_offload(const struct net_device *dev, __be32 vni);
int vxlan2_fdb_find_uc(struct net_device *dev, const u8 *mac, __be32 vni,
		       struct switchdev_notifier_vxlan_fdb_info *fdb_info);
int vxlan2_nexthop_event(struct notifier_block *nb, unsigned long event,
			  void *ptr);
extern struct notifier_block vxlan2_switchdev_notifier_block;

/* vxlan2_tunnel.c */
extern const struct net_device_ops vxlan2_netdev_ops;
struct net_device *vxlan2_dev_create(struct net *net, const char *name,
				     u8 name_assign_type,
				     struct vxlan_config *conf);
void vxlan2_xmit_one(struct sk_buff *skb, struct net_device *dev,
		     __be32 default_vni, struct vxlan_rdst *rdst,
		     bool did_rsc);
/* vxlan2_tunnel.c */
struct rtable *vxlan2_route4(struct vxlan_dev *vxlan, __be32 daddr,
			     u8 tos, int ifindex, u32 mark,
			     __be32 saddr, __be16 src_port, __be16 dst_port,
			     struct dst_cache *cache, __be32 *saddr_out);
struct dst_entry *vxlan2_route6(struct vxlan_dev *vxlan,
				const struct in6_addr *daddr, u8 tos,
				int ifindex, u32 mark, __be32 label,
				struct in6_addr *saddr, __be16 src_port,
				__be16 dst_port, struct dst_cache *cache);
int vxlan2_rcv(struct sock *sk, struct sk_buff *skb);
int vxlan2_err_lookup(struct sock *sk, struct sk_buff *skb);
struct sk_buff *vxlan2_gro_receive(struct sock *sk, struct list_head *head,
				   struct sk_buff *skb);
int vxlan2_gro_complete(struct sock *sk, struct sk_buff *skb, int nhoff);
netdev_tx_t vxlan2_xmit(struct sk_buff *skb, struct net_device *dev);

/* vxlan2_core.c */
void vxlan2_sock_release(struct vxlan_dev *vxlan);
struct vxlan_dev *vxlan2_vs_find_vni(struct vxlan_sock *vs, int ifindex,
				     __be32 vni);
static inline bool vxlan2_collect_metadata(const struct vxlan_sock *vs)
{
	return vs->flags & VXLAN_F_COLLECT_METADATA;
}
/* Same predicate the vendor open-coded (FUN_00100e78) before touching
 * a packet: enough linear data for the requested header. */
static inline bool vxlan2_skb_ok(const struct sk_buff *skb, u32 len)
{
	return skb_is_nonlinear(skb) || skb_headlen(skb) >= len;
}
struct vxlan_sock *vxlan2_find_sock(struct net *net, sa_family_t family,
				    __be16 port, u32 flags, int ifindex);

/* vendor 0x1004e0 group: socket by (family, port, flags, ifindex) then
 * device by VNI.  Used by the local-bypass path. */
static inline struct vxlan_dev *vxlan2_find_vni(struct net *net, int ifindex,
						__be32 vni, int addr_family,
						__be16 dst_port, u32 flags)
{
	struct vxlan_sock *vs;

	vs = vxlan2_find_sock(net, addr_family == AF_INET6 ? AF_INET6 :
			      AF_INET, dst_port, flags, ifindex);
	if (!vs)
		return NULL;
	return vxlan2_vs_find_vni(vs, ifindex, vni);
}

/* vxlan2_fp.c */
int vxlan2_fp_xmit(struct net_device *dev, struct fp_buf *fpb);
int vxlan2_fp_rx(struct sk_buff *skb);
extern struct notifier_block vxlan2_fp_device_event_block;

#endif /* _VXLAN2_H */
