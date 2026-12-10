/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * RTSP extension for IP connection tracking.
 * (C) 2003 by Tom Marshall <tmarshall at real.com>
 * based on ip_conntrack_irc.h
 *
 * 2013-03-04: Il'inykh Sergey <sergeyi at inango-sw.com>. Inango Systems Ltd
 *	- conditional compilation for kernel 3.7
 *	- port mapping improvements
 *
 * Recovered for the XG-040G-MD RouterOS port (wave W-NF2, 2026-12-10) from
 * the official RouterOS 7.26beta7 module
 *   nf_conntrack_rtsp.ko  sha256 b6acf56557949f100d891927dee6b006a48c236d54fe3c514a4c45de6aecd667
 * REA (server-side, Ghidra 12.2) evidence:
 *  - struct ip_ct_rtsp_expect layout: zero-init at 0x1005ac/0x1005b0 covers
 *    len (0xc0), pbtype (0xc4), loport (0xc8), hiport (0xca) only; the
 *    post-2018 srvaddr/cltaddr members are absent from the official binary.
 *  - nf_ct_expect_init call at 0x10068c..0x1006ac passes saddr=ct+0x58
 *    (tuplehash[!dir].tuple.src.u3) and daddr=ct+0x6c.
 *  - pbtype dispatch at 0x1006b8 (pbtype-1 <= 1) covers pb_range AND pb_discon.
 *  - no in4_pton / nf_ct_expect_find_get imports; rodata has no "RTSP/",
 *    "source=" or "destination=" strings (no post-2018 SETUP-URI/help_in code).
 */
#ifndef _IP_CONNTRACK_RTSP_H
#define _IP_CONNTRACK_RTSP_H

#include <linux/types.h>
#include <linux/skbuff.h>
#include <linux/netfilter.h>
#include <net/netfilter/nf_conntrack_expect.h>

#define IP_NF_RTSP_VERSION "0.7"

#ifdef __KERNEL__
/* port block types */
typedef enum {
    pb_single,  /* client_port=x */
    pb_range,   /* client_port=x-y */
    pb_discon   /* client_port=x/y (rtspbis) */
} portblock_t;

/* We record seq number and length of rtsp headers here, all in host order. */
struct ip_ct_rtsp_expect
{
    u_int32_t   len;        /* length of header block */
    portblock_t pbtype;     /* Type of port block that was requested */
    u_int16_t   loport;     /* Port that was requested, low or first */
    u_int16_t   hiport;     /* Port that was requested, high or second */
};

extern unsigned int (*nf_nat_rtsp_hook)(struct sk_buff *skb,
					enum ip_conntrack_info ctinfo,
					unsigned int protoff,
					unsigned int matchoff,
					unsigned int matchlen,
					struct ip_ct_rtsp_expect *prtspexp,
					struct nf_conntrack_expect *rtp_exp,
					struct nf_conntrack_expect *rtcp_exp);

#define RTSP_PORT   554

#endif /* __KERNEL__ */

#endif /* _IP_CONNTRACK_RTSP_H */
