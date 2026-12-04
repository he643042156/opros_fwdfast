/* SPDX-License-Identifier: GPL-2.0 */
/*
 * packet_hook.h - internal definitions for the reconstructed packet_hook.
 *
 * Source layout follows the original module's function groups:
 *	main.c		init/exit, netdev notifier, netlink, sysfs
 *	handler.c	fast-path handler and raw skb hook registration
 *	fastpath.c	TX/RX fast path and statistics
 *	skb_bin.c	buffer bins and fp_buf <-> skb conversion
 *	log.c		log_message()/vlog_message()
 */
#ifndef _PACKET_HOOK_INTERNAL_H
#define _PACKET_HOOK_INTERNAL_H

#include <linux/types.h>
#include <linux/skbuff.h>
#include <linux/netdevice.h>
#include <linux/netlink.h>
#include <linux/notifier.h>
#include <linux/mutex.h>
#include <linux/rculist.h>
#include <linux/rcupdate.h>
#include <linux/sysfs.h>
#include <linux/percpu.h>
#include <linux/jump_label.h>
#include "fwdfast.h"

#define PH_MAX_HANDLERS		FP_MAX_HANDLERS
#define PH_NETLINK_PROTO	FP_NETLINK_PROTO

/*
 * Number of per-priority rows in the vendor fast-path state (the
 * /sys/kernel/fp_allowed table in packet_hook.ko .data covered priorities
 * 0..25; priority 24 is the low/high table split and 25 the highest user).
 */
#define FP_PRIO_COUNT		26

/*
 * struct fp_stuff - per-netns handler state (reconstruction of the vendor's
 * 0x450-byte struct fp_stuff).
 *
 * The vendor used two copies of this structure: a global one for init_net
 * and one owned by each net namespace, with the per-device list copied in
 * and out under a mutex.  We keep the same logical contents but store
 * handler pointers instead of duplicating the 16-byte records.
 */
struct fp_stuff {
	struct mutex lock;
	struct net *net;
	struct list_head dev_list;

	/* per-device dispatch list, sorted by prio (old +0x18 .. +0x118) */
	struct fp_handler *handlers[PH_MAX_HANDLERS];
	unsigned int nr_handlers;

	/* global priority tables (old +0x228 / +0x330) */
	struct fp_handler *global_lo[PH_MAX_HANDLERS];
	unsigned int nr_global_lo;
	struct fp_handler *global_hi[PH_MAX_HANDLERS];
	unsigned int nr_global_hi;

	struct rcu_head rcu;
};

/*
 * per_cpu_fp_state / per_cpu_skb_bin are defined in the shared ABI header
 * (include/fwdfast.h) because switch.ko and alder_eth.ko import them; the
 * layout must stay vendor-compatible.
 */

extern struct fp_stuff *fp_stuff_global;

DECLARE_PER_CPU(u32, per_cpu_id_start);
extern u32 per_cpu_id_count;

/* per-device state (vendor dev->fp) ------------------------------------ */
struct fp_dev *fp_dev_lookup(struct net_device *dev);
struct fp_dev *fp_dev_create(struct net_device *dev);
void fp_dev_destroy(struct net_device *dev);

/* handler.c ------------------------------------------------------------ */
extern struct list_head ph_rx_handlers;
extern struct list_head ph_tx_handlers;
extern struct mutex ph_handler_lock;
extern u32 ph_suspended_lo;
extern u32 ph_suspended_hi;

void fp_suspend_prio(u32 prio);
void fp_resume_prio(u32 prio);
int fp_prio_suspend_count(u32 prio);

/* fastpath.c ----------------------------------------------------------- */
int fast_path_tx_regular(struct net_device *dev, struct fp_buf *fpb);
int fast_path_tx_queue(struct net_device *dev, struct fp_buf *fpb);
void fast_path_rx_slow(struct net_device *dev, struct fp_buf *fpb);
void fp_stats_work(struct work_struct *work);

/* skb_bin.c ------------------------------------------------------------ */
struct sk_buff *fp_buf_to_skb(struct net_device *dev, struct fp_buf *fpb);
int skb_to_fp_buf(struct sk_buff *skb, struct fp_buf *fpb);
void skb_bin_exit(void);
int skb_bin_init(void);

/* addrlist.c ----------------------------------------------------------- */
int addrlist_create(u32 id, u8 family);
void addrlist_destroy(u32 id);

/* main.c --------------------------------------------------------------- */
extern struct sock *ph_nl_sk;

/* vlan.c --------------------------------------------------------------- */
void fp_vlan_init(void);
void fp_vlan_exit(void);

/* bond.c --------------------------------------------------------------- */
void fp_bond_init(void);
void fp_bond_exit(void);

/* util.c --------------------------------------------------------------- */
int util_init(void);
void util_exit(void);

/* tunnel.c ------------------------------------------------------------- */
void fp_tunnel_init(void);
void fp_tunnel_exit(void);

/* rps.c ---------------------------------------------------------------- */
int fp_rps_init(void);
void fp_rps_exit(void);

/* sniffer.c ------------------------------------------------------------ */
void sniffer_init(void);
void sniffer_exit(void);

/* vrrp.c --------------------------------------------------------------- */
int vrrp_init(void);
void vrrp_exit(void);

/* ptp.c ---------------------------------------------------------------- */
int ptp_hook_init(void);
void ptp_hook_exit(void);

/* trafflow.c ----------------------------------------------------------- */
int trafflow_init(void);
void trafflow_exit(void);
void trafflow_handle_ipv4(struct sk_buff *skb, struct net_device *in,
			  struct net_device *out);
void trafflow_handle_ipv6(struct sk_buff *skb, struct net_device *in,
			  struct net_device *out);
void trafflow_handle_frame(struct net_device *in, struct net_device *out,
			   const void *frame, u32 len, int fam);
extern struct static_key_false trafflow_jump;

/* log.c ---------------------------------------------------------------- */
int log_init(void);
void log_exit(void);
struct fp_tunnel;
int fp_tunnel_register(struct net_device *dev, u16 proto, __be16 key1,
		       __be16 key2, bool ipv6, bool eoip);
void fp_tunnel_unregister(struct net_device *dev);
int fp_tunnel_fast_xmit(struct net_device *dev, struct fp_buf *fpb);

#endif /* _PACKET_HOOK_INTERNAL_H */
