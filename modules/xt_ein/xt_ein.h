/* SPDX-License-Identifier: GPL-2.0 */
/*
 * RouterOS 7.26beta7 EINAT (endpoint-independent NAT) target ABI.
 *
 * No GPL source ships for xt_ein.ko.  Recovered by REA 6.10.1/Ghidra 12.2
 * from the official 5.6.3 arm64 net/netfilter/xt_ein.ko:
 *   xt_target registration at .data base 0x102698:
 *     name "EINAT", revision 0, family NFPROTO_IPV4,
 *     targetsize 20 (0x14), hooks 0x11
 *     (bit0 NF_INET_PRE_ROUTING | bit4 NF_INET_POST_ROUTING),
 *     target=ein_target, checkentry=ein_check_entry, destroy=ein_destroy_entry.
 *   checkentry requires targinfo->type == 1 (otherwise -EINVAL) and calls
 *   nf_ct_netns_get(net, family); destroy only drops the module refcount.
 *
 * Userspace target data (20 bytes, net emits target_size 0x20+XT_ALIGN(20)=0x38):
 *   +0x00 u32 type       : must be 1
 *   +0x04 u32 flags      : bit0 = explicit address range,
 *                          bit1 = explicit port range,
 *                          bit2 = random port only (do not try original port)
 *   +0x08 __be32 addr_min: explicit source/NAT address range (flags bit0)
 *   +0x0c __be32 addr_max
 *   +0x10 __be16 port_min: explicit port range, network order (flags bit1)
 *   +0x12 __be16 port_max
 */
#ifndef _XT_EIN_H
#define _XT_EIN_H

#include <linux/types.h>

struct ein_tginfo {
	__u32 type;		/* 0x00 */
	__u32 flags;		/* 0x04 */
	__be32 addr_min;	/* 0x08 */
	__be32 addr_max;	/* 0x0c */
	__be16 port_min;	/* 0x10 */
	__be16 port_max;	/* 0x12 */
};

#endif /* _XT_EIN_H */
