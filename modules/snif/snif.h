/* SPDX-License-Identifier: GPL-2.0 */
/*
 * RouterOS 7.26beta7 vendor SNIF (packet sniffer streaming) core ABI.
 *
 * No GPL source ships for snif.ko / ipt_snif.ko / ebt_snif.ko; this contract
 * was recovered by REA 6.10.1/Ghidra 12.2 from the official 5.6.3 arm64
 * modules:
 *   misc/snif.ko                     (snif_target @text+0xf8, 1240 bytes;
 *                                     snif_add, snif_remove, snif_destructor)
 *   net/ipv4/netfilter/ipt_snif.ko   (SNIF target, AF_INET/AF_INET6, size 16)
 *   net/bridge/ebt_snif.ko           (SNIF target, NFPROTO_BRIDGE, size 16)
 *
 * Userspace ABI (16 bytes, what net writes into the xt target):
 *   +0x00 u32 mode     : 0 = raw frame mode, non-zero = timestamp mode
 *   +0x04 __be32 addr  : collector IPv4 address (network order)
 *   +0x08 u32  port    : collector UDP port (host order, low 16 used)
 *   +0x0c u32  ident   : timestamp-mode identifier (stored network order)
 *
 * Wire format emitted by snif_target (IPv4/UDP to addr:port):
 *   mode 0 payload: 01 00 00 01 01  followed by a 14-byte Ethernet header
 *                   (real frame header, or a synthesized zero-MAC header with
 *                   skb->protocol as ethertype) then L2/L3 bytes.  For
 *                   VLAN-tagged IP packets the tag is reconstructed from
 *                   skb->vlan_proto/vlan_tci.
 *   mode 1 payload: 4-byte ident, 4-byte NTP seconds (epoch 1900),
 *                   4-byte NTP fraction, then the raw L3 packet.
 */
#ifndef _SNIF_H
#define _SNIF_H

#include <linux/types.h>
#include <linux/skbuff.h>

#define SNIF_INFO_SIZE	16

struct snif_info {
	__u32 mode;		/* 0x00 */
	__be32 addr;		/* 0x04 */
	__u32 port;		/* 0x08 (host order) */
	__u32 ident;		/* 0x0c */
};

#ifdef __KERNEL__

void snif_add(void *info);
void snif_remove(void *info);
void snif_target(struct sk_buff *skb, void *info, int bridge);

#endif

#endif /* _SNIF_H */
