/* SPDX-License-Identifier: GPL-2.0 */
/*
 * fwdfast.h - RouterOS packet_hook fast-path ABI.
 *
 * Reconstructed from RouterOS 7.26beta7 arm64 packet_hook.ko (Linux 5.6.3)
 * pseudocode and adapted to the Linux 6.18.60 kernel interfaces used by
 * this build tree.
 *
 * The descriptor format, handler priorities and handler return values are
 * kept compatible with the original module.  Per-net_device state lives in
 * the vendor-compatible dev->fp field added to struct net_device by the
 * kernel support patch (kernel/apply_kernel_support.py).
 */
#ifndef _FWDFAST_H
#define _FWDFAST_H

#include <linux/types.h>
#include <linux/skbuff.h>
#include <linux/netdevice.h>
#include <linux/rtnetlink.h>
#include <linux/list.h>
#include <linux/percpu.h>
#include <linux/mutex.h>
#include <linux/ros_fastpath.h>

#define FP_MAX_HANDLERS		16
#define FP_PRIO_SPLIT		24	/* handler->prio >= 24 goes to table B */
#define FP_NETLINK_PROTO	27
#define FP_NETLINK_GROUPS	8

/*
 * Fast-path handler priorities.
 *
 * Recovered from the `struct fp_handler` objects in the vendor modules'
 * .data sections (see tools/scan_handler_prios.py).  The vendor permits
 * exactly ONE handler per priority value, so this table is a global
 * reservation map: never reuse a slot.
 *
 *	 1  fp_rps_handler			packet_hook
 *	 2  sniffer_rx_handler			packet_hook
 *	10  fp_vlan_handler			packet_hook
 *	11  fp_vrrp_handler			packet_hook
 *	12  fp_bond_handler			packet_hook
 *	13  fast_forward_handler (FP_PRIO_FORWARD)	bridge2
 *	14  fast_path_handler    (FP_PRIO_BRIDGE)	bridge2
 *	15  MPLS handler				mpls_fp
 *	17  fp_ipv4_handler			packet_hook
 *	18  fp_ipv4_local_only_handler		packet_hook
 *	19  fp_ipv4_ct_handler			packet_hook
 *	20  fp_ipv6_handler			packet_hook
 *	21  fp_ipv6_ct_handler			packet_hook
 *	22  fp_ipv6_local_handler			packet_hook
 *	23  fast_path_rx_slow			packet_hook
 *	25  sniffer_tx_handler			packet_hook
 *
 * Handlers owned by the sibling modules, same scan method:
 *
 *	 4  traffic_gen.ko
 *	 5  dot1x.ko
 *	 6  romon.ko
 *	 8  fp_usbnet.ko / mbim.ko / quectel_mhi.ko (modem passthrough)
 *	15  mpls_fp.ko
 *	16  pppoefp.ko
 */
#define FP_PRIO_RPS		1
#define FP_PRIO_SNIFFER_RX	2
#define FP_PRIO_TRAFFIC_GEN	4
#define FP_PRIO_DOT1X		5
#define FP_PRIO_ROMON		6
#define FP_PRIO_MODEM_PASSTHROUGH 8
#define FP_PRIO_VLAN		10
#define FP_PRIO_VRRP		11
#define FP_PRIO_BOND		12
#define FP_PRIO_FORWARD		13
#define FP_PRIO_BRIDGE		14
#define FP_PRIO_MPLS		15
#define FP_PRIO_PPPOE		16
#define FP_PRIO_IPV4		17
#define FP_PRIO_IPV4_LOCAL	18
#define FP_PRIO_IPV4_CT		19
#define FP_PRIO_IPV6		20
#define FP_PRIO_IPV6_CT		21
#define FP_PRIO_IPV6_LOCAL	22
#define FP_PRIO_RX_SLOW		23
#define FP_PRIO_SNIFFER_TX	25

/*
 * struct fp_buf is declared in <linux/ros_fastpath.h>: a single 64-bit word
 * with bits [47:0] kernel virtual address and bits [63:48] packet length.
 * The address is sign extended with 0xffff000000000000 when dereferenced.
 *
 * The accessors themselves also live in <linux/ros_fastpath.h>, because
 * in-kernel consumers (the ported bridge2) need them and cannot include a
 * module-private header.  This file used to define its own copies; that
 * produced "redefinition of fp_buf_addr" as soon as the kernel header grew
 * them.  Guard on the macro that header defines so exactly one definition
 * is ever visible, and keep the module-side spellings as the fallback for
 * an older kernel header.
 */
#ifndef FP_BUF_ADDR_MASK
#define FP_BUF_ADDR_MASK	0x0000ffffffffffffULL
#define FP_BUF_ADDR_EXT		0xffff000000000000ULL

static inline void *fp_buf_addr(const struct fp_buf *fpb)
{
	return (void *)(unsigned long)((fpb->buf & FP_BUF_ADDR_MASK) |
				       FP_BUF_ADDR_EXT);
}

static inline u16 fp_buf_len(const struct fp_buf *fpb)
{
	return (u16)(fpb->buf >> 48);
}

static inline void fp_buf_set(struct fp_buf *fpb, const void *addr, u16 len)
{
	fpb->buf = ((u64)(unsigned long)addr & FP_BUF_ADDR_MASK) |
		   ((u64)len << 48);
}

/*
 * GPL-side spellings of the same accessors (drivers and the RouterOS
 * bridge fork use these names).  fpb_pull() advances the frame past a
 * header: the address moves up and the recorded length shrinks.
 */
static inline void *fpb_data(const struct fp_buf *fpb)
{
	return fp_buf_addr(fpb);
}

static inline u16 fpb_len(const struct fp_buf *fpb)
{
	return fp_buf_len(fpb);
}

static inline void fpb_pull(struct fp_buf *fpb, unsigned int len)
{
	u16 plen = fp_buf_len(fpb);

	if (len > plen)
		len = plen;
	fp_buf_set(fpb, (u8 *)fp_buf_addr(fpb) + len, plen - len);
}
#endif /* FP_BUF_ADDR_MASK */

/*
 * struct fp_handler - per-device fast-path handler.
 *
 * Layout is exactly the original 16-byte registration object:
 *	+0x00 handler
 *	+0x08 u16 index (filled by register_fast_path)
 *	+0x0a u16 priority (input)
 */
struct fp_handler {
	long (*handler)(struct net_device *dev, struct fp_buf *fpb);
	u16 idx;
	u16 prio;
	u32 reserved;
};

/*
 * struct fp_rx_handler / fp_tx_handler - raw skb hook nodes.
 *
 * Original node layout: list_head at +0x00, u32 priority at +0x10,
 * callback at +0x18.  The callback returns 1 when it consumed the skb.
 */
struct fp_rx_handler {
	struct list_head list;
	u32 prio;
	u32 reserved;
	int (*handler)(struct sk_buff *skb);
};

struct fp_tx_handler {
	struct list_head list;
	u32 prio;
	u32 reserved;
	int (*handler)(struct sk_buff *skb);
};

/*
 * struct fp_dev and struct fp_dev_pcpu_stats are declared in
 * <linux/ros_fastpath.h> and embedded in struct net_device as dev->fp,
 * mirroring the vendor kernel ABI (old offset 0x6f8).
 */

/*
 * Per-CPU fast-path state exported by packet_hook.ko (vendor
 * .data..percpu per_cpu_fp_state, 11336 bytes).
 *
 * The layout is the vendor one, verified against packet_hook.ko,
 * alder_eth.ko and bridge2.ko:
 *
 *   +0x00  scratch fp_buf used by the skb -> fp_buf conversion
 *   +0x10  net_device commit list: a driver ndo_fast_path_xmit appends its
 *          master device here and packet_hook runs each ndo_xmit_commit
 *          after the transmit (16 slots, +0x90 count)
 *   +0x94  bridge2/GPL counter view (u32 bridge/forward packets/bytes),
 *          matching the vendor bridge2 fast_path.c accesses
 *
 * The vendor keeps further per-CPU state in the tail; keep the exact
 * 11336-byte footprint.
 */
#define FP_XMIT_SWITCHED_MAX	16

struct fp_state {
	struct fp_buf		scratch;		/* +0x00 */
	u64			reserved;		/* +0x08 */
	struct net_device	*xmit_switched[FP_XMIT_SWITCHED_MAX];
							/* +0x10 */
	u32			xmit_switched_count;	/* +0x90 */
	u32			bridge_packets;		/* +0x94 */
	u32			bridge_bytes;		/* +0x98 */
	u32			forward_packets;	/* +0x9c */
	u32			forward_bytes;		/* +0xa0 */
	u8			pad[0x2c48 - 0xa4];	/* vendor footprint */
};
#define fast_path_state fp_state

DECLARE_PER_CPU(struct fp_state, per_cpu_fp_state);

/*
 * per_cpu_skb_bin - per-CPU buffer bin exported by packet_hook.ko
 * (vendor .data..percpu object, 0x2040 bytes).  The vendor keeps a LIFO
 * recycle list at +0x30 and its count/max_len at +0x2030/+0x2034; the
 * reconstruction allocates from skb_bin_alloc_buffer() instead of the
 * recycle list, but consumers still use the vendor offsets.
 */
struct skb_bin_pcpu {
	u8	pad[0x30];
	u64	free[0x400];	/* +0x30 */
	u32	count;		/* +0x2030 */
	u32	max_len;	/* +0x2034 */
	u8	tail[8];	/* +0x2038 */
};

DECLARE_PER_CPU(struct skb_bin_pcpu, per_cpu_skb_bin);

/*
 * skb_bin_state - vendor .bss registry of buffer-requesting interfaces
 * (528 bytes, exported by packet_hook.ko).  Layout verified against
 * packet_hook.ko and alder_eth.ko:
 *
 *   +0x000  32 x { struct net_device *dev; u32 len; }
 *   +0x200  u32 max_len
 *   +0x208  u64 mask   - allocation-size mask used by the vendor's
 *                        page-cache free path; 0 in this kmalloc-based
 *                        reconstruction, so rounding the buffer address
 *                        down to the allocation base is a no-op.
 */
#define FP_SKB_BIN_IFACES	32

struct fp_skb_bin_iface {
	struct net_device	*dev;
	u32			len;
	u32			pad;
};

struct fp_skb_bin_state {
	struct fp_skb_bin_iface iface[FP_SKB_BIN_IFACES];	/* +0x000 */
	u32			max_len;				/* +0x200 */
	u32			pad;					/* +0x204 */
	u64			mask;					/* +0x208 */
};

extern struct fp_skb_bin_state skb_bin_state;

/* Fast-path framework API (exported by packet_hook). */
int register_fast_path(struct fp_handler *h, struct net_device *dev);
void unregister_fast_path(struct fp_handler *h, struct net_device *dev);
int fast_path_tx(struct net_device *dev, struct fp_buf *fpb);
void fast_path_rx_noinvalidate_nostats(struct net_device *dev,
				       struct fp_buf *fpb);
int fast_path_tx_slow(struct net_device *dev, struct fp_buf *fpb);
int fast_path_start_xmit(struct sk_buff *skb, struct net_device *dev);
void fast_path_update_stats(struct net_device *dev);
void fast_path_get_stats64(struct net_device *dev,
			   struct rtnl_link_stats64 *stats);
void fast_path_get_eth_stats(struct net_device *dev, void *eth_stats);
void fast_path_suspend(u32 prio);
void fast_path_resume(u32 prio);

/* Address interval lists (addrlist.c). */
struct fp_addr {
	u32 v[4];		/* AF_INET uses v[0]; AF_INET6 uses all four */
};
struct fp_addrlist;
struct fp_addrlist_entry;

struct fp_addrlist *addrlist_get_list(u32 id, u32 aux);
void addrlist_put_list(struct fp_addrlist *list);
struct fp_addrlist_entry *addrlist_lookup(struct fp_addrlist *list,
					  const struct fp_addr *addr);
struct fp_addrlist_entry *addrlist_put_in_list(struct fp_addrlist *list,
					       const struct fp_addr *start,
					       const struct fp_addr *end,
					       u32 timeout, u32 flags);
void addrlist_update(struct fp_addrlist *list, int timeout);
void addrlist_flush(struct fp_addrlist *list);
int addrlist_init(void);
void addrlist_exit(void);

/* Raw skb hook registration. */
void register_rx_handler(struct fp_rx_handler *h);
void unregister_rx_handler(struct fp_rx_handler *h);
void register_rx_handler_ignorefastpath(struct fp_rx_handler *h);
void unregister_rx_handler_ignorefastpath(struct fp_rx_handler *h);
void register_tx_handler(struct fp_tx_handler *h);
void unregister_tx_handler(struct fp_tx_handler *h);

/* IP protocol dispatch used by tunnels. */
int fast_path_register_ipproto(u8 proto,
			       int (*handler)(struct sk_buff *skb));
void fast_path_unregister_ipproto(u8 proto);
bool fast_path_ipproto_allowed(u8 proto);

/* netfilter conntrack offload. */
int register_nfct_offload_handler(void *handler);
int unregister_nfct_offload_handler(void *handler);

/* GRE protocol registry and peer handles (gre.c). */
struct fp_gre_proto {
	struct list_head list;
	u64 pad;
	u16 type;
};
struct fp_gre_peer;

int register_gre_proto(struct fp_gre_proto *p);
void unregister_gre_proto(struct fp_gre_proto *p);
int register_gre6_proto(struct fp_gre_proto *p);
void unregister_gre6_proto(struct fp_gre_proto *p);
struct fp_gre_peer *gre_peer_handle_get(u32 key1, u32 key2);
void gre_peer_handle_put(struct fp_gre_peer *p);

/* FastTrack state change notifications. */
void fasttrack_changed_callback(int add);
void fasttrack6_changed_callback(int add);

/* Netlink notifications (NETLINK_PACKETHOOK / protocol 27). */
void packet_hook_send(u32 group, int ifindex, struct sk_buff *skb);
void packet_hook_send_raw(u32 group, u32 id, struct sk_buff *skb);
void custom_packet_hook_rx(struct sk_buff *skb);

/* Logging. */
void log_message(const char *fmt, ...);
void vlog_message(const char *fmt, va_list args);

/* Buffer bins. */
void *skb_bin_alloc_buffer(int gfp);
void skb_bin_free_buffer(void *addr);
void skb_bin_request(const char *ifname, int len);
void skb_bin_release(const char *ifname);

/*
 * Shared data exported to drivers and sibling modules.  Types are local
 * reconstructions; consumers in this tree agree on them.
 */
struct fp_global_state {
	u64 buf_mask;		/* 0x00: 0xffff000000000000 */
	u64 pad[15];
};

extern struct fp_global_state fp_global;
extern struct fp_stuff *fp_stuff_global;

/*
 * per-CPU tunnel id allocator exported by packet_hook (vendor .data..percpu
 * per_cpu_id_start / .rodata per_cpu_id_count).  l2tp and the GRE handler
 * both key their tunnel state off these.
 */
DECLARE_PER_CPU(u32, per_cpu_id_start);
extern u32 per_cpu_id_count;

/*
 * Kernel-side per-CPU fast-path state installed by the kernel support patch
 * (<linux/ros_fastpath.h>).  per_cpu_port records the port a frame entered
 * through, so the slow path can tell a locally-destined frame from an echoed
 * one; bridge2 and the driver fast paths also read it.
 */
DECLARE_PER_CPU(struct net_device *, per_cpu_port);
DECLARE_PER_CPU(u32, per_cpu_xmit_switched);

#endif /* _FWDFAST_H */
