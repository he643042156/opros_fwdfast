/* SPDX-License-Identifier: GPL-2.0 */
/*
 * bridge2.h - private definitions for the reconstructed RouterOS bridge2.
 *
 * Reconstructed from RouterOS 7.26beta7 arm64 bridge2.ko (a Linux 5.6.3 fork
 * of net/bridge with a packet_hook fast path), REA/Ghidra pseudocode in
 * module/bridge2/functions/*.c.  Vendor struct offsets are annotated as
 * "vendor +0xNN"; they document the original module ABI (priv_size 0x530,
 * kmem_cache "bridge_fdb_cache" size 0x80) and were used to decode the
 * pseudocode.  Internal layouts follow the vendor where annotated so the
 * reconstruction stays reviewable against the binary.
 *
 * Kernel-struct accesses use the real (patched) 6.18.60 field names:
 * dev->fp (struct fp_dev, kernel/apply_kernel_support.py), dev->l2mtu,
 * netdev_ops->ndo_fast_path_xmit, dev->rx_handler_data, dev->priv_flags.
 */
#ifndef _BRIDGE2_H
#define _BRIDGE2_H

#include <linux/kernel.h>
#include <linux/module.h>
#include <linux/spinlock.h>
#include <linux/list.h>
#include <linux/netdevice.h>
#include <linux/etherdevice.h>
#include <linux/rhashtable.h>
#include <linux/timer.h>
#include <linux/workqueue.h>
#include <linux/kobject.h>
#include <linux/if_vlan.h>
#include <linux/if_bridge.h>
#include <linux/if_ether.h>
#include <linux/in.h>
#include <linux/jhash.h>
#include <linux/random.h>
#include <linux/skbuff.h>
#include <linux/neighbour.h>
#include <linux/rtnetlink.h>
#include <linux/percpu.h>
#include <net/ip.h>
#include <net/switchdev.h>
#include "fwdfast.h"

#define BR_PORT_BITS		64
#define BR_MAX_PORTS		1024
#define BR_FDB_CACHE_NAME	"bridge_fdb_cache"

/* ------------------------------------------------------------------ */
/* Vendor port flag bits (net_bridge_port.flags, vendor +0x20).        */
/* The RouterOS numbering differs from upstream 5.6; decoded from the  */
/* br_sysfs_if store_* handlers (0x124700..0x124f90).                  */
/* ------------------------------------------------------------------ */
enum {
	BR_HAIRPIN_MODE		= 0,	/* 0x1 */
	BR_BPDU_GUARD		= 1,	/* 0x2 */
	BR_ROOT_BLOCK		= 2,	/* 0x4 */
	BR_MULTICAST_FAST_LEAVE	= 3,	/* 0x8 */
	BR_ADMIN_COST		= 4,	/* 0x10 */
	BR_LEARNING		= 5,	/* 0x20 */
	BR_UNICAST_FLOOD	= 6,	/* 0x40 */
	BR_PROMISC		= 7,	/* 0x80, managed by br_manage_promisc() */
	BR_PROXYARP		= 8,	/* 0x100 */
	BR_PORT_FLAG9		= 9,	/* 0x200, unused in pseudocode */
	BR_PROXYARP_WIFI	= 10,	/* 0x400 */
	BR_MULTICAST_FLOOD	= 11,	/* 0x800 */
	BR_MULTICAST_TO_UNICAST	= 12,	/* 0x1000 */
	BR_VLAN_TUNNEL		= 13,	/* 0x2000 */
	BR_BCAST_FLOOD		= 14,	/* 0x4000 */
	BR_NEIGH_SUPPRESS	= 15,	/* 0x8000 */
	BR_ISOLATED		= 16,	/* 0x10000 */
	BR_PORT_TRUST_RA	= 27,	/* 0x8000000: switch port may take RAs */
	BR_PORT_TAG_F29		= 29,	/* 0x20000000: mirrored to skb tag bit6 */
	BR_PORT_NO_SWXMIT	= 30,	/* 0x40000000: block switch shortcut xmit */
};

/* ------------------------------------------------------------------ */
/* Vendor bridge options bitmap (net_bridge.options, vendor +0x28).   */
/* Bits verified against the sysfs shows and the RX paths.            */
/* ------------------------------------------------------------------ */
enum {
	BROPT_VLAN_ENABLED		= 0,	/* __br_vlan_filter_toggle */
	BROPT_MC_QUERIER			= 7,	/* multicast_querier_show */
	BROPT_MC_QUERY_USE_IFADDR		= 8,
	BROPT_MC_STATS_ENABLED			= 9,
	BROPT_MC_QUERIER_ELECTED		= 10,	/* with bit7 in RX delivery */
	BROPT_USE_IP_FW6			= 11,	/* gates ND suppression checks */
	BROPT_NO_LL_LEARN			= 14,	/* no_linklocal_learn_show */
};

static inline void br2_opt_set(struct net_bridge *br, unsigned long bit)
{
	set_bit(bit, (unsigned long *)&br->options);
}

static inline void br2_opt_clear(struct net_bridge *br, unsigned long bit)
{
	clear_bit(bit, (unsigned long *)&br->options);
}

static inline bool br2_opt_get(const struct net_bridge *br, unsigned long bit)
{
	return !!test_bit(bit, (const unsigned long *)&br->options);
}

/* Vendor fast-forward word (net_bridge.ff_word, vendor +0x51c, u16). */
#define BR_FF_ENABLED		0	/* user setting: fast-forward on */
#define BR_FF_ACTIVE		1	/* two-port shortcut is registered */
#define BR_FF_BOPT1		2	/* br_boolopt ids 1..3 live at bits 2..4 */
#define BR_FF_INIT5		5	/* set once by br_dev_setup() */
#define BR_USE_IP_FIREWALL	6	/* RouterOS use-ip-firewall */
#define BR_USE_IP_FW_VLAN	7	/* RouterOS use-ip-firewall-for-vlan */

/* Vendor DHCP/ARP snooping byte (net_bridge.snoop, vendor +0x528). */
#define BR_SNOOP_DHCP		0	/* dhcp snooping enabled */
#define BR_SNOOP_OPT82		1	/* insert/remove option 82 */
#define BR_SNOOP_BIT4		4	/* set: DHCP never needs slow path */
#define BR_SNOOP_ARP		5	/* arp frames take the slow path */

/* ------------------------------------------------------------------ */
/* RouterOS per-skb scratch in skb->cb (vendor skb +0x28..0x3f).      */
/* Cleared by br_handle_frame() on entry (vendor clears 24 bytes).     */
/* ------------------------------------------------------------------ */
struct br2_skb_cb {
	struct net_device	*brdev;		/* cb[0..7], vendor skb+0x28 */
	u8			pad0[2];	/* cb[8..9], vendor skb+0x30 */
	u8			mc_type;	/* cb[10],   vendor skb+0x32 */
	u16			tag;		/* cb[11..12], vendor skb+0x33 */
	u8			pad1;
};

#define BR2_CB(_skb)		((struct br2_skb_cb *)(_skb)->cb)
#define BR2_TAG(_skb)		(BR2_CB(_skb)->tag)

#define BR2_TAG_IGMPMLD	BIT(0)		/* br_multicast_rcv consumed it */
#define BR2_TAG_BIT1	BIT(1)		/* used with port+0x226 bit0 */
#define BR2_TAG_VLAN	BIT(2)		/* vlan header was touched */
#define BR2_TAG_DHCP	BIT(3)		/* br_dhcp_rcv saw DHCP */
#define BR2_TAG_ARPSUP	BIT(4)		/* ARP proxy-suppress candidate */
#define BR2_TAG_ISOLATED	BIT(5)		/* source port isolated */
#define BR2_TAG_PORTF29	BIT(6)		/* source port flags bit29 */
#define BR2_TAG_SWPORT	BIT(7)		/* source port is a switch port */
#define BR2_TAG_BIT10	BIT(10)
#define BR2_TAG_DHCPRET	BIT(11)		/* option82 inserted */
#define BR2_TAG_IPV6EXT	BIT(12)		/* br_check_ra found ext hdrs */
#define BR2_TAG_SW_BLOCK	(BR2_TAG_BIT10 | BR2_TAG_IPV6EXT)

/* ------------------------------------------------------------------ */
/* Per-CPU state the vendor keeps inside the kernel image:            */
/*   per_cpu_port (0x9F47D0)  - AF_PACKET capture attribution         */
/*   per_cpu_xmit_switched     - TX switch shortcut marker           */
/* 6.18.60 does not export them, so module-private mirrors are kept.  */
/* The kernel-side consumers cannot see them; documented in README.   */
/* ------------------------------------------------------------------ */
DECLARE_PER_CPU(struct net_device *, br2_per_cpu_port);
DECLARE_PER_CPU(int, br2_per_cpu_xmit_switched);

/* bridge fast-path per-cpu counters (printed by bridge_counter_show) */
DECLARE_PER_CPU(u64, br2_fp_rx_packets);
DECLARE_PER_CPU(u64, br2_fp_rx_bytes);
DECLARE_PER_CPU(u64, br2_fp_fwd_packets);
DECLARE_PER_CPU(u64, br2_fp_fwd_bytes);

static inline void br2_fp_rx_account(struct net_device *dev, u16 len)
{
	struct fp_dev_pcpu_stats __percpu *s = dev->fp.stats;

	if (s) {
		this_cpu_inc(s->sp_rx_packet);
		this_cpu_add(s->sp_rx_byte, len);
	}
	this_cpu_inc(br2_fp_rx_packets);
	this_cpu_add(br2_fp_rx_bytes, len);
}

static inline void br2_fp_fwd_account(u16 len)
{
	this_cpu_inc(br2_fp_fwd_packets);
	this_cpu_add(br2_fp_fwd_bytes, len);
}

/* Vendor net_device priv_flags mask: "device is managed by a hardware
 * switch" (0x80000000 is a RouterOS-only bit; 0x4 matches a vendor
 * IFF_ switch marker).  Kept as a constant so the fast path
 * eligibility rules stay identical to the vendor binary.
 */
#define BR2_DEV_SWITCHED_MASK	0x80000004u

/* ------------------------------------------------------------------ */
/* Basic shapes                                                         */
/* ------------------------------------------------------------------ */

struct br_id {
	u16			prio;
	u8			addr[ETH_ALEN];
};

/* upstream 5.6 enum br_pkt_type */
enum br_pkt_type {
	BR_PKT_UNICAST		= 0,
	BR_PKT_MULTICAST	= 1,
	BR_PKT_BROADCAST	= 2,
};

/* ------------------------------------------------------------------ */
/* VLAN.  Semantic bits decoded from FUN_0010f720 (fast-path retag),  */
/* fast_path_handler ingress path, and the sysfs vlan shows.           */
/* ------------------------------------------------------------------ */

/* net_bridge_vlan.flags, vendor +0x12 (u16):
 *  bit0: PVID (paired reject rule in fast path)
 *  bit2: egress untagged for this port
 *  bit5: vendor fast-path override
 * plus upstream BRIDGE_VLAN_INFO_* where used by netlink/sysfs.
 */
#define BR_VLFLAG_PVID		BIT(0)
#define BR_VLFLAG_UNTAG		BIT(2)
#define BR_VLFLAG_FP_OK		BIT(5)
#define BR_VLFLAG_MASTER	BIT(8)		/* port vlan is a master copy */
#define BR_VLFLAG_GLOBAL	BIT(9)		/* vlan exists in the global list */

struct net_bridge_vlan_group {
	struct rhashtable		vlan_hash;	/* vendor +0x00 */
	struct rhashtable		tunnel_hash;
	struct list_head		vlan_list;
	u16				pvid_flags;	/* vendor +0x120, PVID cache flags */
	u16				pvid_vid;	/* vendor +0x122, PVID vid */
	u8				pvid_state;	/* vendor +0x124, PVID port state */
	struct rcu_head			rcu;
};

struct net_bridge_vlan_stats {
	struct u64_stats_sync		syncp;
	u64				packets;
	u64				bytes;
};

struct net_bridge_vlan {
	struct rhash_head		vnode;		/* vendor +0x00 */
	struct rcu_head			rcu;
	struct net_bridge_vlan_group	*vg;
	u16				vid;
	u16				flags;		/* vendor +0x12 */
	u8				state;		/* vendor +0x16 */
	u8				priv_flags;
	struct net_bridge		*br;
	struct net_bridge_vlan		*brvlan;	/* global (master) copy */
	struct net_bridge_port		*port;		/* NULL for global vlans */
	struct list_head		vlist;		/* group list node */
	struct net_bridge_vlan_stats __percpu *stats;
	struct metadata_dst __rcu	*tinfo;		/* vlan tunnel dst */
	struct rcu_head			rcu_free;
};

struct net_bridge_vlan_group *br_vlan_group(const struct net_bridge *br);
struct net_bridge_vlan_group *nbp_vlan_group(const struct net_bridge_port *p);
struct net_bridge_vlan *br_vlan_find(struct net_bridge_vlan_group *vg, u16 vid);
int br_vlan_init(struct net_bridge *br);
int nbp_vlan_init(struct net_bridge_port *p);
void br_vlan_flush(struct net_bridge *br);
void nbp_vlan_flush(struct net_bridge_port *p);
int br_vlan_add(struct net_bridge *br, u16 vid, u16 flags, bool *changed,
		struct netlink_ext_ack *extack);
int nbp_vlan_add(struct net_bridge_port *p, u16 vid, u16 flags, bool *changed,
		 struct netlink_ext_ack *extack);
int br_vlan_delete(struct net_bridge *br, u16 vid);
int nbp_vlan_delete(struct net_bridge_port *p, u16 vid);
void br_vlan_notify(struct net_bridge *br, const struct net_bridge_port *p,
		    u16 vid, u16 vid_flags, int type);
void nbp_vlan_rcu_free(struct rcu_head *rcu);
int br_vlan_filter_toggle(struct net_bridge *br, unsigned long val,
			  struct netlink_ext_ack *extack);
bool br_vlan_enabled(const struct net_bridge *br);
void br_vlan_port_event(struct net_bridge_port *p, unsigned long event);
int br_vlan_bridge_event(struct net_device *dev, unsigned long event,
			 void *ptr);
int br_vlan_rtnl_init(void);
void br_vlan_rtnl_uninit(void);
bool br_allowed_ingress(const struct net_bridge *br,
			struct net_bridge_vlan_group *vg, u32 vlan_mode,
			struct sk_buff *skb, u16 *vid, u8 *verdict);
bool br_allowed_egress(struct net_bridge_vlan_group *vg,
		       const struct sk_buff *skb);
struct sk_buff *br_handle_vlan(const struct net_bridge *br,
			       const struct net_bridge_port *p,
			       struct net_bridge_vlan_group *vg,
			       struct sk_buff *skb);
struct sk_buff *br_handle_vlan_switch(struct net_bridge *br,
				      struct sk_buff *skb);
bool br_should_learn(struct net_bridge_port *p, struct sk_buff *skb, u16 *vid);

/* ------------------------------------------------------------------ */
/* FDB (vendor cache 0x80 bytes, kmem_cache "bridge_fdb_cache").      */
/* ------------------------------------------------------------------ */

/* fdb->flags bits, vendor +0x28 (u64).  NOTE: the vendor bit order
 * differs from mainline: added_by_user and offloaded are swapped and
 * three RouterOS-only bits (5,6,7) exist. */
#define BR_FDB_LOCAL			BIT(0)
#define BR_FDB_STATIC			BIT(1)
#define BR_FDB_OFFLOADED		BIT(2)	/* netlink NTF_OFFLOADED view   */
#define BR_FDB_ADDED_BY_USER		BIT(3)
#define BR_FDB_ADDED_BY_EXT_LEARN	BIT(4)
#define BR_FDB_OFFLOADED_DRV		BIT(5)	/* switchdev/driver offloaded   */
#define BR_FDB_HOST_COUNTED		BIT(6)	/* counted in br->num_entries    */
#define BR_FDB_CPU_CONTROL		BIT(7)	/* RouterOS cpu_control          */

/* RouterOS "switch-neighbor-db" record hung off fdb->sndb
 * (vendor fdb+0x48) when DHCP/sndb snooping is on. */
struct br2_sndb_rec {
	u32				state;		/* vendor sndb+0x00 */
	u32				pad08;
	u64				pad10;
	u64				timestamp;	/* vendor sndb+0x40, jiffies */
	u32				pad28;
};

struct net_bridge_fdb_entry {
	struct rhash_head		rhnode;		/* vendor +0x00 */
	struct net_bridge_port		*dst;		/* vendor +0x08 */
	unsigned char			addr[ETH_ALEN];	/* vendor +0x10, key mac */
	u16				vid;		/* vendor +0x16, key vid */
	struct hlist_node		fdb_node;	/* vendor +0x18, dump list */
	u64				flags;		/* vendor +0x28 */
	unsigned long			used;		/* vendor +0x40, traffic hit */
	struct br2_sndb_rec		*sndb;		/* vendor +0x48, RouterOS */
	unsigned long			updated;	/* vendor +0x50, admin change */
	struct rcu_head			rcu;		/* vendor +0x58 */
};

int br_fdb_init(void);
void br_fdb_fini(void);
void br_fdb_flush(struct net_bridge *br);
void br_fdb_cleanup(struct work_struct *work);
void br_fdb_delete_by_port(struct net_bridge *br,
			   const struct net_bridge_port *p, u16 vid, int do_all);
void br_fdb_changeaddr(struct net_bridge_port *p, const unsigned char *newaddr);
void br_fdb_change_mac_address(struct net_bridge *br, const u8 *newaddr);
void br_fdb_cleanup_entries(struct net_bridge *br, unsigned long deadline,
			     bool always);
void fdb_notify(struct net_bridge *br, const struct net_bridge_fdb_entry *fdb,
		int type, bool swdev_notify);
struct net_bridge_fdb_entry *br_fdb_find_rcu(struct net_bridge *br,
					     const unsigned char *addr,
					     u16 vid);
void br_fdb_update(struct net_bridge *br, struct net_bridge_port *source,
		   const unsigned char *addr, u16 vid, unsigned long flags,
		   struct sk_buff *skb);
int br_fdb_insert(struct net_bridge *br, struct net_bridge_port *source,
		   const unsigned char *addr, u16 vid);
int br_fdb_add(struct ndmsg *ndm, struct nlattr *tb[], struct net_device *dev,
	       const unsigned char *addr, u16 vid, u16 nlh_flags,
	       bool swdev_notify, struct netlink_ext_ack *extack);
int br_fdb_delete(struct ndmsg *ndm, struct nlattr *tb[], struct net_device *dev,
		  const unsigned char *addr, u16 vid, struct netlink_ext_ack *extack);
int br_fdb_dump(struct sk_buff *skb, struct netlink_callback *cb,
		struct net_device *dev, struct net_device *fdev, int *idx);
int br_fdb_get(struct sk_buff *skb, struct nlattr *tb[], struct net_device *dev,
	       const unsigned char *addr, u16 vid, u32 portid, u32 seq,
	       int type, unsigned int flags);
void br_fdb_offloaded_set(struct net_bridge *br, const unsigned char *addr,
			  u16 vid, bool offloaded);
void br_fdb_cpu_control_set(struct net_bridge *br, const unsigned char *addr,
			    u16 vid, bool cpu_control);
void br_fdb_offloaded_set_and_clear(struct net_bridge *br,
				     struct net_bridge_port *p, bool offload);
void br_fdb_clear_offload(struct net_device *dev, u16 vid);
void br_fdb_external_learn_add(struct net_bridge *br,
			       struct net_bridge_port *p,
			       const unsigned char *addr, u16 vid, bool swdev_notify);
void br_fdb_external_learn_del(struct net_bridge *br,
			       struct net_bridge_port *p,
			       const unsigned char *addr, u16 vid, bool swdev_notify);
void br_fdb_sync_static(struct net_bridge *br, struct net_bridge_port *p);
void br_fdb_unsync_static(struct net_bridge *br, struct net_bridge_port *p);
int br_fdb_add_or_refresh_by_netdev(struct net_device *dev,
				    const unsigned char *addr, u16 vid,
				    u16 nlh_flags);
void br_fdb_hash_init(struct net_bridge *br);
void br_fdb_hash_fini(struct net_bridge *br);
struct net_device *br_fdb_find_port(struct net_device *dev,
				     const unsigned char *addr, u16 vid);
struct net_device *br_fdb_find_port_hold(struct net_device *dev,
					  const unsigned char *addr, u16 vid);
int br_fdb_fillbuf(struct net_bridge *br, void *buf, int maxnum, int skip);
int fdb_fill_info(struct sk_buff *skb, const struct net_bridge *br,
		  const struct net_bridge_fdb_entry *fdb, u32 portid, u32 seq,
		  int type, unsigned int flags);
void br_fdb_delete_local(struct net_bridge *br, const struct net_bridge_port *p,
			 struct net_bridge_fdb_entry *fdb);

/* ------------------------------------------------------------------ */
/* Bridge/port core                                                     */
/* ------------------------------------------------------------------ */
static inline struct net_bridge_port *br_port_get_rcu(const struct net_device *dev)
{
	return rcu_dereference(dev->rx_handler_data);
}

static inline struct net_bridge_port *br_port_get_rtnl(const struct net_device *dev)
{
	return rcu_dereference_rtnl(dev->rx_handler_data);
}

static inline bool br_port_flag_is_set(const struct net_bridge_port *p,
				       unsigned long flag)
{
	return !!(p->flags & BIT(flag));
}

int br_add_bridge(struct net *net, const char *name);
int br_del_bridge(struct net *net, const char *name);
int br_add_if(struct net_bridge *br, struct net_device *dev,
	      struct netlink_ext_ack *extack);
int br_del_if(struct net_bridge *br, struct net_device *dev);
void br_dev_delete(struct net_device *dev, struct list_head *head);
void br_port_flags_change(struct net_bridge_port *p, unsigned long mask);
void br_manage_promisc(struct net_bridge *br);
void br_port_carrier_check(struct net_bridge_port *p, bool *notified);
int nbp_backup_change(struct net_bridge_port *p, struct net_device *dev);
void br_features_recompute(struct net_bridge *br);
void br_set_state(struct net_bridge_port *p, u8 state);
void br_init_port(struct net_bridge_port *p);
void br_stp_port_timer_init(struct net_bridge_port *p);
struct net_bridge_port *br_get_port(struct net_bridge *br, u16 port_no);
void br_change_l2mtu(struct net_device *dev, int mtu);
int br_change_mtu(struct net_device *dev, int mtu);
int __set_ageing_time(struct net_device *dev, unsigned long t);
void br_set_state_to_expired(struct net_bridge *br,
			     const unsigned char *addr, u16 vid);
void br_delete_sndb_entry(struct net_bridge *br,
			  const struct net_bridge_fdb_entry *fdb);
void br_update_fast_forward(struct net_bridge *br);

/* ------------------------------------------------------------------ */
/* RX/TX                                                                */
/* ------------------------------------------------------------------ */
rx_handler_result_t br_handle_frame(struct sk_buff **pskb);
int br_handle_frame_finish(struct net *net, struct sock *sk, struct sk_buff *skb);
int br_handle_local_finish(struct net *net, struct sock *sk, struct sk_buff *skb);
int br_netif_receive_skb(struct net *net, struct sock *sk, struct sk_buff *skb);
int br_pass_frame_up(struct sk_buff *skb);
netdev_tx_t br_dev_xmit(struct sk_buff *skb, struct net_device *dev);
int br_dev_queue_push_xmit(struct net *net, struct sock *sk, struct sk_buff *skb);
int br_forward_finish(struct net *net, struct sock *sk, struct sk_buff *skb);
void br_forward(const struct net_bridge_port *to, struct sk_buff *skb,
		bool local_rcv, bool local_orig, int src_switch_id,
		u16 src_switch_port);
void br_flood(struct net_bridge *br, struct sk_buff *skb, enum br_pkt_type pkt,
	      bool local_rcv, bool local_orig, int src_switch_id,
	      u16 src_switch_port);

/* ------------------------------------------------------------------ */
/* Fast path (bridge_fastpath.c)                                        */
/* ------------------------------------------------------------------ */
long fast_path_handler(struct net_device *dev, struct fp_buf *fpb);
long fast_forward_handler(struct net_device *dev, struct fp_buf *fpb);
int br_dev_fast_path_xmit(struct net_device *dev, struct fp_buf *fpb);
void bridge_fast_path_init(void);
void bridge_fast_path_exit(void);
bool is_transp_layer_pkt(const struct net_bridge_port *p, struct fp_buf *fpb);
int fast_path_vlan_level(struct fp_buf *fpb, u16 *inner_proto);
int br_fp_vlan_egress(struct net_bridge_port *p, struct fp_buf *fpb,
		      u16 vid, bool *tagged);
int validate_checksum(struct sk_buff *skb);
int check_ipv6hdr(struct sk_buff *skb);
int skip_ipv6_ext_headers(struct sk_buff *skb, int nhoff, u8 *nexthdr,
			   u8 *ext_flags);
int is_ipv6_ext_header(u8 nexthdr, u8 *flags);

/* ------------------------------------------------------------------ */
/* DHCP/option-82 snooping + loop protect capture (bridge_dhcp.c)       */
/* ------------------------------------------------------------------ */
bool br_dhcp_snooping_needs_slow_path(u8 snoop, const void *frame, u16 len);
int br_dhcp_rcv(struct net_bridge *br, struct net_bridge_port *p,
		struct sk_buff **pskb, u16 vid);
int br_dhcpv6_rcv(struct net_bridge *br, struct net_bridge_port *p,
		  struct sk_buff **pskb, u16 vid);
struct sk_buff *br_dhcp_remove_agent_info(struct sk_buff *skb);
int br_check_ra(struct net_bridge *br, struct net_bridge_port *p,
		struct sk_buff *skb, u16 vid);

/* ------------------------------------------------------------------ */
/* Proxy ARP / ND suppression (bridge_arp_nd.c)                          */
/* ------------------------------------------------------------------ */
void br_do_proxy_suppress_arp(struct sk_buff *skb, struct net_bridge *br,
			      u16 vid, struct net_bridge_port *p);
void br_do_suppress_nd(struct sk_buff *skb, struct net_bridge *br, u16 vid,
		       struct net_bridge_port *p, int nd_type);
int br_is_nd_neigh_msg(struct sk_buff *skb, void *nd_buf);
void br_recalculate_neigh_suppress_enabled(struct net_bridge *br);

/* ------------------------------------------------------------------ */
/* Multicast snooping / MDB (bridge_multicast.c, bridge_mdb.c)          */
/* ------------------------------------------------------------------ */
int br_multicast_rcv(struct net_bridge *br, struct net_bridge_port *p,
		     struct sk_buff *skb, u16 vid, int flag);
struct net_bridge_mdb_entry *br_mdb_get(struct net_bridge *br,
					struct sk_buff *skb, u16 vid);
void br_multicast_flood(struct net_bridge_mdb_entry *mdst,
			struct sk_buff *skb, bool local_rcv, bool local_orig,
			int src_switch_id, u16 src_switch_port);
void br_multicast_count(struct net_bridge *br, const struct net_bridge_port *p,
			const struct sk_buff *skb, u8 type, int dir);
void br_multicast_init(struct net_bridge *br);
void br_multicast_stop(struct net_bridge *br);
void br_multicast_dev_del(struct net_bridge *br);
void br_multicast_del_port(struct net_bridge_port *p);
int br_multicast_add_port(struct net_bridge_port *p);
void br_multicast_enable_port(struct net_bridge_port *p);
void br_multicast_disable_port(struct net_bridge_port *p);
int br_multicast_set_router(struct net_bridge *br, unsigned long val);
int br_multicast_set_port_router(struct net_bridge_port *p, unsigned long val);
void br_multicast_toggle(struct net_bridge *br);
void br_mdb_hash_init(struct net_bridge *br);
void br_mdb_hash_fini(struct net_bridge *br);
void br_mdb_notify(struct net_bridge *br, const struct net_bridge_port *port,
		   struct br_ip *group, int type, u8 flags);
void br_rtr_notify(struct net_bridge *br, struct net_bridge_port *port, int type);
void br_multicast_host_join(struct net_bridge_mdb_entry *mp, bool notify);
void br_multicast_host_leave(struct net_bridge_mdb_entry *mp, bool notify);
int br_mdb_add(struct sk_buff *skb, struct nlmsghdr *nlh,
	       struct netlink_ext_ack *extack);
int br_mdb_del(struct sk_buff *skb, struct nlmsghdr *nlh,
	       struct netlink_ext_ack *extack);
int br_mdb_dump(struct sk_buff *skb, struct netlink_callback *cb);
int br_mdb_get(struct sk_buff *skb, struct nlmsghdr *nlh,
	       struct netlink_ext_ack *extack);

/* ------------------------------------------------------------------ */
/* Netlink glue (bridge_netlink.c)                                      */
/* ------------------------------------------------------------------ */
int br_netlink_init(void);
void br_netlink_fini(void);
void br_ifinfo_notify(int event, const struct net_bridge_port *port);
int br_setlink(struct net_device *dev, struct nlmsghdr *nlh, u16 flags,
	       struct netlink_ext_ack *extack);
int br_dellink(struct net_device *dev, struct nlmsghdr *nlh, u16 flags);
int br_getlink(struct sk_buff *skb, u32 pid, u32 seq, struct net_device *dev,
	       u32 filter_mask, int nlflags);
int br_process_vlan_info(struct net_bridge *br, struct net_bridge_port *p,
			 u16 vid, unsigned long flags, bool *changed,
			 struct netlink_ext_ack *extack);

/* ------------------------------------------------------------------ */
/* Sysfs (bridge_sysfs.c)                                               */
/* ------------------------------------------------------------------ */
int br_sysfs_addbr(struct net_device *dev);
void br_sysfs_delbr(struct net_device *dev);
int br_sysfs_addif(struct net_bridge_port *p);
int br_sysfs_renameif(struct net_bridge_port *p);

/* ------------------------------------------------------------------ */
/* STP (bridge_stp.c)                                                   */
/* ------------------------------------------------------------------ */
void br_stp_timer_init(struct net_bridge *br);
void br_stp_enable_bridge(struct net_bridge *br);
void br_stp_disable_bridge(struct net_bridge *br);
void br_stp_enable_port(struct net_bridge_port *p);
void br_stp_disable_port(struct net_bridge_port *p);
void br_stp_disable_port_no_flush(struct net_bridge_port *p);
void br_stp_set_enabled(struct net_bridge *br, unsigned long val,
			 struct netlink_ext_ack *extack);
void br_stp_change_bridge_id(struct net_bridge *br, const unsigned char *addr);
bool br_stp_recalculate_bridge_id(struct net_bridge *br);
void br_stp_set_bridge_priority(struct net_bridge *br, u16 newprio);
void br_stp_set_port_priority(struct net_bridge_port *p, unsigned long newprio);
void br_stp_set_path_cost(struct net_bridge_port *p, unsigned long newcost);
void br_stp_rcv(struct stp_proto *proto, struct sk_buff *skb, struct net_device *dev);
void br_transmit_config(struct net_bridge_port *p);
void br_port_state_selection(struct net_bridge *br);

/* ------------------------------------------------------------------ */
/* Switchdev glue (bridge_switchdev.c)                                  */
/* ------------------------------------------------------------------ */
int br_switchdev_event(struct notifier_block *nb, unsigned long event, void *ptr);
int nbp_switchdev_mark_set(struct net_bridge_port *p);
void nbp_switchdev_frame_mark(const struct net_bridge_port *p, struct sk_buff *skb);
bool nbp_switchdev_allowed_egress(const struct net_bridge_port *p,
				   const struct sk_buff *skb);
int br_switchdev_set_port_flag(struct net_bridge_port *p, unsigned long flags,
			       unsigned long mask);
void br_switchdev_fdb_notify(struct net_bridge *br,
			     const struct net_bridge_fdb_entry *fdb, int type);
int br_switchdev_port_vlan_add(struct net_device *dev, u16 vid, u16 flags,
			       struct netlink_ext_ack *extack);
int br_switchdev_port_vlan_del(struct net_device *dev, u16 vid, u16 flags);

/* COMPAT: RouterOS kernel export consumed by bridge2 for hardware
 * multicast flood scheduling; the reconstructed packet_hook does not
 * provide it, so a no-op keeps the call sites intact. */
void switch_sched_mc_flood_update(struct net_bridge *br);

/* ------------------------------------------------------------------ */
/* netfilter core pieces (bridge_nf_core.c)                              */
/* ------------------------------------------------------------------ */
struct br_nf_br_ops {
	int (*br_dev_xmit_hook)(struct net *net, struct sock *sk,
				struct sk_buff *skb);
};
extern const struct br_nf_br_ops __rcu *br_nf_br_ops;
void br_netfilter_rtable_init(struct net_bridge *br);
void br_nf_core_init(void);
void br_nf_core_fini(void);

/* ------------------------------------------------------------------ */
/* net_bridge_port - vendor layout fully decoded from                  */
/* br_sysfs_if shows, br_add_if (0x109228) and the fast path.          */
/* ------------------------------------------------------------------ */
struct net_bridge_port {
	struct net_bridge		*br;		/* vendor +0x00 */
	struct net_device		*dev;		/* vendor +0x08 */
	struct list_head		list;		/* vendor +0x10 */

	unsigned long			flags;		/* vendor +0x20 */
	struct net_bridge_vlan_group __rcu *vlans;	/* vendor +0x28 */
	struct net_bridge_port		*backup_port;	/* vendor +0x30 */

	/* STP (vendor +0x38..) */
	u8				priority;	/* vendor +0x38 */
	u8				state;		/* vendor +0x39 */
	u16				port_id;	/* vendor +0x3a */
	u16				port_no;	/* vendor +0x3c */
	u8				change_ack;	/* vendor +0x3e */
	u8				config_pending;	/* vendor +0x3f */
	u16				designated_port;/* vendor +0x42 */
	struct br_id			designated_root;/* vendor +0x44 */
	struct br_id			designated_bridge; /* vendor +0x4c */
	u32				path_cost;	/* vendor +0x54 */
	u32				designated_cost;/* vendor +0x58 */
	unsigned long			designated_age;	/* vendor +0x5c */

	struct timer_list		forward_delay_timer; /* vendor +0x68 */
	struct timer_list		hold_timer;	   /* vendor +0x90 */
	struct timer_list		message_age_timer; /* vendor +0xb8 */

	struct kobject			kobj;		/* vendor +0xe0 */
	struct rcu_head			rcu;

	struct net_bridge_mcast_port	*mcast;		/* multicast port ctx */
	u16				group_fwd_mask;	/* vendor +0x1ec */

	/* RouterOS hardware-switch identity (fast path).  switch_id 0 means
	 * "not on a switch"; switch_port 0xffff (LE -1) means the same. */
	int				switch_id;	/* vendor +0x220 */
	u16				switch_port;	/* vendor +0x224 */
	u16				switch_flags;	/* vendor +0x226, bit0 used */
};

/* ------------------------------------------------------------------ */
/* net_bridge - vendor priv_size 0x530 (br_add_bridge 0x108020);       */
/* br lives at netdev_priv(br->dev), vendor net_device +0x880.         */
/* ------------------------------------------------------------------ */
struct net_bridge {
	spinlock_t			lock;		/* vendor +0x00 */
	spinlock_t			hash_lock;	/* vendor +0x04 */
	struct list_head		port_list;	/* vendor +0x08 */
	struct net_device		*dev;		/* vendor +0x18 */
	struct pcpu_sw_netstats __percpu *stats;	/* vendor +0x20 */
	unsigned long			options;	/* vendor +0x28 */
	__be16				vlan_proto;	/* vendor +0x30 */
	struct net_bridge_vlan_group __rcu *vlans;	/* vendor +0x38 */

	/* STP (vendor offsets from br_sysfs_br shows, minus kobj base) */
	u16				group_fwd_mask_required; /* vendor +0x1b0 */
	u16				group_fwd_mask;	   /* vendor +0x1b2 */
	struct br_id			designated_root;   /* vendor +0x1b4 */
	struct br_id			bridge_id;	   /* vendor +0x1bc */
	unsigned char			topology_change;  /* vendor +0x1c4 */
	unsigned char			topology_change_detected; /* vendor +0x1c5 */
	u16				root_port;	   /* vendor +0x1c6 */
	unsigned long			max_age;	   /* vendor +0x1c8 */
	unsigned long			hello_time;	   /* vendor +0x1d0 */
	unsigned long			forward_delay;	   /* vendor +0x1d8 */
	unsigned long			ageing_time;	   /* vendor +0x1e0 */
	unsigned long			bridge_max_age;	   /* vendor +0x1e8 */
	unsigned long			bridge_hello_time; /* vendor +0x1f0 */
	unsigned long			bridge_forward_delay; /* vendor +0x1f8 */
	unsigned long			gc_interval;	   /* vendor +0x200 */
	u32				root_path_cost;   /* vendor +0x208 */
	unsigned char			group_addr[ETH_ALEN]; /* vendor +0x20c */
	u32				stp_enabled;	   /* vendor +0x214 */

	/* multicast block, vendor +0x218..+0x3d8 */
#include "bridge_multicast_br_fields.h"

	/* FDB table (vendor +0x40), host-entry accounting (vendor +0x504
	 * num_entries, +0x508 hash_max limit, 0 = unlimited) and the dump
	 * list (vendor +0x510). */
	struct rhashtable		fdb_hash;	/* vendor +0x40 */
	u32				hash_elasticity;
	int				num_entries;	/* vendor +0x504 */
	int				hash_max;	/* vendor +0x508 */
	struct hlist_head		fdb_list;	/* vendor +0x510 */

	/* STP timers (vendor offsets from the br_sysfs_br timer shows) */
	struct timer_list		hello_timer;	/* vendor +0x428 */
	struct timer_list		tcn_timer;	/* vendor +0x450 */
	struct timer_list		topology_change_timer; /* vendor +0x478 */

	struct delayed_work		gc_work;	/* vendor +0x4a0, fdb GC
							 * (gc_timer at +0x4c0
							 * is gc_work.timer) */
	unsigned long			gc_timer_interval;

	int				num_learning_ports; /* vendor +0x500:
							  * ports with LEARNING or
							  * UNICAST_FLOOD set */
	u64				port_state_word;	/* vendor +0x518: low int
							  * = port count, bit33 =
							  * fast-forward active */
	u16				ff_word;	/* vendor +0x51c */
	u32				vlan_admit;	/* vendor +0x520: ingress
							  * vlan admit mode for
							  * br->dev (like a port) */
	u32				log_level;	/* vendor +0x524 */
	u8				snoop;		/* vendor +0x528: DHCP/ARP
							  * snooping flags */
};

/* ------------------------------------------------------------------ */
/* Multicast snooping.  Vendor offsets decoded so far:                  */
/*   br+0x224 igmp_version, br+0x225 multicast_router,                 */
/*   br+0x226 mld_version, br+0x328/+0x348 ip4 router list/expiry,     */
/*   br+0x3b0/+0x3d0 ip6 router list/expiry.  The full layouts live    */
/*   in bridge_multicast.h so the core header stays readable.          */
/* ------------------------------------------------------------------ */
#include "bridge_multicast.h"

#endif /* _BRIDGE2_H */
