/* SPDX-License-Identifier: GPL-2.0 */
/*
 * Header for the RouterOS 7.26beta7 ULOG userspace logging extension.
 *
 * Source scaffold: MikroTik GPL 7.25.1 source drop
 *   gpl/mikrotik-gpl-7.25.1/2025-03-19/ulog/ulog.h
 * Behaviour authority: official 7.26beta7
 *   lib/modules/5.6.3/{misc/ulog.ko,net/ipv4/netfilter/ipt_ulog.ko,
 *                       net/bridge/ebt_ulog.ko}
 * recovered by REA 6.10.1/Ghidra 12.2 (decompile-all + read-bytes).
 *
 * The 7.26 ABI differs from the 7.25.1 GPL drop:
 *   - struct ulog_info is 64 bytes, not 48.  The official ulog_target reads
 *     nl_group @0x00, copy_range @0x04, qthreshold @0x08, prefix[32] @0x0c,
 *     a vendor u32 @0x2c and a vendor char[16] @0x30.  The last two are copied
 *     verbatim into the netlink message at data offsets 0x94 and 0x98.
 *   - struct ulog_packet_msg is 0xa8 bytes, not the 7.25.1 layout.  Official
 *     ulog_target (misc/ulog.ko, symbol offset 0x1f8, size 1160) writes:
 *       data+0x00 indev_idx        data+0x04 outdev_idx
 *       data+0x08 ingress_prio     data+0x0a egress_prio
 *       data+0x0c prefix[32]       data+0x2c type
 *       data+0x2d mac[6]           data+0x34 inphysdev_idx
 *       data+0x38 outphysdev_idx   data+0x3c skb->mark
 *       data+0x40 flags            data+0x44 ct (bool)
 *       data+0x48 ct_src1[4]       data+0x58 ct_src2[4]
 *       data+0x68 ct_dst1[4]       data+0x78 ct_dst2[4]
 *       data+0x88 ct_src1_port     data+0x8a ct_src2_port
 *       data+0x8c ct_dst1_port     data+0x8e ct_dst2_port
 *       data+0x90 (u32)(u16)ct->mark   data+0x94 ulog_info.ext_u32
 *       data+0x98 ulog_info.ext_str[16]
 *       data+0xa8 payload[] (payload copy follows the copied header)
 *     The "flags" word is computed from ctinfo/status:
 *       no ct: ctinfo==IP_CT_UNTRACKED -> 0x100, otherwise 1
 *       ct:    1 << (ctinfo % 3 + 1) | (IPS_SRC_NAT ? 0x40 : 0)
 *                                     | (IPS_DST_NAT ? 0x80 : 0)
 *     All of the above is byte-for-byte what the official module emits; the
 *     semantic names of ext_u32/ext_str are not established by the binary.
 */
#ifndef _ULOG_H
#define _ULOG_H

#include <linux/types.h>
#include <linux/if_ether.h>

#define ULOG_PREFIX_LEN		32
#define ULOG_EXTRA_STR_LEN	16

#define ULOG_MAX_QLEN		50

/* private data structure for each rule with a ULOG target (7.26 ABI, 64 B) */
struct ulog_info {
	unsigned int nl_group;		/* 0x00 */
	unsigned int copy_range;	/* 0x04 */
	unsigned int qthreshold;	/* 0x08 */
	char prefix[ULOG_PREFIX_LEN];	/* 0x0c */
	unsigned int ext_u32;		/* 0x2c vendor extension */
	char ext_str[ULOG_EXTRA_STR_LEN];	/* 0x30 vendor extension */
};

/* Format of the ULOG packets passed through netlink (7.26 ABI, 0xa8 hdr) */
typedef struct ulog_packet_msg {
	int indev_idx;			/* 0x00 */
	int outdev_idx;			/* 0x04 */
	unsigned short ingress_prio;	/* 0x08 */
	unsigned short egress_prio;	/* 0x0a */
	char prefix[ULOG_PREFIX_LEN];	/* 0x0c */
	char type;			/* 0x2c 0=ebt 1=ipt 2=ip6t */
	unsigned char mac[6];		/* 0x2d */
	unsigned char pad0;		/* 0x33 */
	int inphysdev_idx;		/* 0x34 */
	int outphysdev_idx;		/* 0x38 */
	unsigned int mark;		/* 0x3c skb->mark */
	unsigned int flags;		/* 0x40 ct state/NAT flags */
	bool ct;			/* 0x44 */
	unsigned char pad1[3];		/* 0x45 */
	unsigned int ct_src1[4];	/* 0x48 */
	unsigned int ct_src2[4];	/* 0x58 */
	unsigned int ct_dst1[4];	/* 0x68 */
	unsigned int ct_dst2[4];	/* 0x78 */
	unsigned short ct_src1_port;	/* 0x88 */
	unsigned short ct_src2_port;	/* 0x8a */
	unsigned short ct_dst1_port;	/* 0x8c */
	unsigned short ct_dst2_port;	/* 0x8e */
	unsigned int ct_mark16;		/* 0x90 (u32)(u16)ct->mark */
	unsigned int ext_u32;		/* 0x94 ulog_info.ext_u32 */
	char ext_str[ULOG_EXTRA_STR_LEN];	/* 0x98 ulog_info.ext_str */
	unsigned char payload[];	/* 0xa8 */
} ulog_packet_msg_t;

#ifdef __KERNEL__

#include <linux/build_bug.h>

static_assert(sizeof(struct ulog_info) == 64,
	      "ulog_info must match official 7.26 targetsize 64");
static_assert(sizeof(ulog_packet_msg_t) == 0xa8,
	      "ulog_packet_msg header must match official 7.26 0xa8");
static_assert(offsetof(ulog_packet_msg_t, type) == 0x2c, "ABI");
static_assert(offsetof(ulog_packet_msg_t, mark) == 0x3c, "ABI");
static_assert(offsetof(ulog_packet_msg_t, flags) == 0x40, "ABI");
static_assert(offsetof(ulog_packet_msg_t, ct) == 0x44, "ABI");
static_assert(offsetof(ulog_packet_msg_t, ct_src1) == 0x48, "ABI");
static_assert(offsetof(ulog_packet_msg_t, ct_src1_port) == 0x88, "ABI");
static_assert(offsetof(ulog_packet_msg_t, ct_mark16) == 0x90, "ABI");
static_assert(offsetof(ulog_packet_msg_t, ext_u32) == 0x94, "ABI");
static_assert(offsetof(ulog_packet_msg_t, ext_str) == 0x98, "ABI");
static_assert(offsetof(ulog_packet_msg_t, payload) == 0xa8, "ABI");

void ulog_target(const struct sk_buff *skb, const struct net_device *in,
		 const struct net_device *out,
		 struct ulog_info *loginfo, char type);

#endif

#endif /* _ULOG_H */
