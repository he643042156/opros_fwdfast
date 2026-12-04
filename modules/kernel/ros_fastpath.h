/* SPDX-License-Identifier: GPL-2.0 */
/*
 * RouterOS-compatible fast-path kernel interfaces.
 *
 * These declarations mirror the private hook points and per-net_device
 * state used by RouterOS 7.x (Linux 5.6.3), reconstructed for the
 * 6.18.60 kernel copy used by this project.  No fwdfast code is used.
 *
 * Hooks (RouterOS Image726 addresses):
 *	rx_handler_hook		0xBCF758
 *	tx_handler_hook		0xBCF748
 *	netif_receive_try_fp	0xBCF790
 *	fp_ptype_all_changed	0xBCF730
 *	fp_nf_changed		0xBCF7A0
 *	fp_xfrm_changed		0xBCF798
 *	rx_handler_jump		0xBCF780
 *	tx_handler_jump		0xBCF770
 */
#ifndef _LINUX_ROS_FASTPATH_H
#define _LINUX_ROS_FASTPATH_H

#include <linux/types.h>
#include <linux/list.h>
#include <linux/percpu.h>
#include <linux/jump_label.h>
#include <linux/rcupdate.h>

struct sk_buff;
struct net_device;

/*
 * Fast-path buffer descriptor: bits [47:0] kernel address, bits [63:48]
 * frame length.  Handlers exchange this with NIC drivers and fast_path_tx().
 */
struct fp_buf {
	u64 buf;
};

struct fp_dev_pcpu_stats {
	u32 sp_rx_packet;
	u32 sp_tx_packet;
	u32 sp_rx_byte;
	u32 sp_tx_byte;
	u32 fp_rx_packet;
	u32 fp_tx_packet;
	u32 fp_rx_byte;
	u32 fp_tx_byte;
	u32 queue_stopped_drop;
	u32 tx_drop;
	u32 prev_fp_tx_packet;
	u32 in_xmit;
};

struct fp_stuff;
struct fp_stats_rcu;

/* Per-net_device state, embedded in struct net_device (old dev->fp). */
struct fp_dev {
	struct fp_stuff __rcu *stuff;
	unsigned char dev_addr[6];
	int (*xmit)(struct net_device *dev, struct fp_buf *fpb);
	struct hlist_node list;
	struct fp_dev_pcpu_stats __percpu *stats;
	struct fp_stats_rcu *stats_rcu;
	struct net_device __rcu *forward_dev;
	u64 sp_rx_packet;
	u64 sp_tx_packet;
	u64 sp_rx_byte;
	u64 sp_tx_byte;
	u64 fp_rx_packet;
	u64 fp_tx_packet;
	u64 fp_rx_byte;
	u64 fp_tx_byte;
	u64 queue_stopped_drop;
	u64 tx_drop;
};

/* Private hook pointers (0 when unused). */
extern int (*rx_handler_hook)(struct sk_buff *skb);
extern int (*tx_handler_hook)(struct sk_buff *skb);
extern void (*netif_receive_try_fp)(struct sk_buff *skb);
extern void (*fp_ptype_all_changed)(int add);
extern void (*fp_nf_changed)(int add, u8 pf);
extern void (*fp_xfrm_changed)(int add);

extern struct static_key_false rx_handler_jump;
extern struct static_key_false tx_handler_jump;

DECLARE_PER_CPU(int, per_cpu_netif_receive_depth);
DECLARE_PER_CPU(struct net_device *, per_cpu_port);
DECLARE_PER_CPU(u32, per_cpu_xmit_switched);

/* Non-coherent I/O flag (RouterOS: global 1-byte data symbol). */
extern int arm_noncoherent_io;

/* qdisc lockless classification hook (cls_fw installs it). */
typedef void (*dev_lockless_classify_t)(struct sk_buff *skb, void *root,
					u64 *res);
extern dev_lockless_classify_t dev_lockless_classify;

/* Add l2mtu/mplsmtu change notifications (RouterOS netdev events). */
void netdev_l2mtu_change(struct net_device *dev);

#endif /* _LINUX_ROS_FASTPATH_H */
