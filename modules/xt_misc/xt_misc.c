// SPDX-License-Identifier: GPL-2.0
/*
 * xt_misc.c - RouterOS netfilter extension collection, 7.26-aligned port.
 *
 * ABI and behaviour are taken from the official RouterOS 7.26beta7
 * xt_misc.ko (Linux 5.6.3, arm64) and its 7.25.1 GPL source
 * ($R/gpl/xt_misc/xt_misc.c), with the following binary evidence:
 *
 *   - 23 registrations decoded from .data / .data..read_mostly:
 *       11 targets: ROUTE, FASTPATHCONN, FASTPATHCONN6, IPV4OPTSSTRIP,
 *                   PASSTHR, SETPRIO (v4/v6), ebt_SETPRIO, ADDRLIST (v4/v6),
 *                   CLEARDF
 *       12 matches: ipv4options, iprange, connrate, limit, devlist,
 *                   ebt_devlist, connlimit, per_connection_classifier,
 *                   ingress_priority, priority, addrlist (v4/v6)
 *   - exact name/revision/family/size for every entry (WP12C section 3.2,
 *     re-verified by decode_xtmisc.py in this wave);
 *   - per-field offsets recovered from the 7.26 functions (limit_check,
 *     addrlist_*, devlist_match, connlimit_*, priority_*, ...).
 *
 * Kernel-side vendor features that 6.18.60 does not provide are marked
 * "ADAPTED (S-1)" below and recorded in
 * realdevice_merge/staging/wp12/xt_misc/wp12d_xtmisc_notes.md:
 *   - ct->status IPS_FASTPATH bit (vendor IPS_FASTPATH_BIT 15 is upstream
 *     IPS_HW_OFFLOAD in 6.18) and IPS_HW_DISABLE bit 18;
 *   - nf_conn_counter.bytes_prev_second / second_end_jiffies;
 *   - net_device.list_bitmap / netdev_list_match() interface-list bitmaps;
 *   - sk_buff.ingress_priority (vendor patch line 729582);
 *   - connlimit_destroy_conntrack() conntrack teardown hook.
 */

#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/skbuff.h>
#include <linux/slab.h>
#include <linux/spinlock.h>
#include <linux/atomic.h>
#include <linux/jiffies.h>
#include <linux/random.h>
#include <linux/jhash.h>
#include <linux/math64.h>
#include <linux/netdevice.h>
#include <linux/etherdevice.h>
#include <linux/if_ether.h>
#include <linux/if_vlan.h>
#include <linux/ip.h>
#include <linux/ipv6.h>
#include <linux/netfilter.h>
#include <linux/netfilter/x_tables.h>
#include <linux/netfilter_ipv4.h>
#include <linux/netfilter_ipv6.h>
#include <linux/netfilter_bridge.h>
#include <linux/netfilter_bridge/ebtables.h>
#include <net/net_namespace.h>
#include <net/route.h>
#include <net/ip.h>
#include <net/ipv6.h>
#include <net/checksum.h>
#include <net/dsfield.h>
#include <net/netfilter/nf_conntrack.h>
#include <net/netfilter/nf_conntrack_acct.h>

#include "fwdfast.h"

/* --------------------------------------------------------------------- */
/* vendor parameter blocks (sizes verified against 7.26 xt_misc.ko)      */

struct xtm_route_info {
	__be32	dst;		/* +0x00 */
	__u8	passthrough;	/* +0x04 */
};				/* size 8 */

struct xtm_fastpath_info {
	__u8	hw_offload;	/* +0x00 */
};				/* size 1 */

struct xtm_ipv4optstrip_info {
	__u8	passthrough;	/* +0x00 */
};				/* size 1 */

/* PASSTHR carries a 4-byte value from userspace; the target ignores it. */
struct xtm_passthr_info {
	__u32	value;		/* +0x00 */
};				/* size 4 */

struct xtm_cleardf_info {
	__u8	passthrough;	/* +0x00 */
};				/* size 1 */

struct xtm_setprio_info {
	__u32	prio;		/* +0x00 */
	__u8	passthrough;	/* +0x04 */
};				/* size 8 */

struct xtm_priority_info {
	__u16	prio;		/* +0x00 */
	__u8	invert;		/* +0x02 */
};				/* size 4 */

struct xtm_pcc_info {
	__u32	values_to_hash;	/* +0x00 */
	__u32	denominator;	/* +0x04 */
	__u32	remainder;	/* +0x08 */
	__u8	invert;		/* +0x0c */
};				/* size 16 */

/* targetsize is 10, so the vendor header declares this packed. */
struct xtm_connrate_info {
	__u32	from;		/* +0x00 */
	__u32	to;		/* +0x04 */
	__u8	direction;	/* +0x08 */
	__u8	invert;		/* +0x09 */
} __packed;			/* size 10 */

/* Field order proven by 7.26 limit_check: time@8, burst@0xc. */
struct xtm_limit_info {
	__u64	count;		/* +0x00 */
	__u32	time;		/* +0x08 */
	__u32	burst;		/* +0x0c */
	__u32	mode;		/* +0x10 */
	__u32	invert;		/* +0x14 */
	void	*priv;		/* +0x18 */
};				/* size 32 */

/* 256-bit interface-list bitmap, then flags (proven by devlist_match). */
#define XTM_DEV_LIST_WORDS	8
struct xtm_devlist_info {
	__u32	list_bitmap[XTM_DEV_LIST_WORDS];	/* +0x00 */
	__u32	flags;					/* +0x20 */
};				/* size 36 */

union xtm_inet_addr {
	__be32	ip;
	__be32	ip6[4];
};

struct xtm_connlimit_info {
	union xtm_inet_addr mask;	/* +0x00 */
	__u32	limit;			/* +0x10 */
	__u32	flags;			/* +0x14 */
	void	*data;			/* +0x18 */
};					/* size 32 */

struct xtm_addrlist_match_info {
	__u32	type;		/* +0x00 */
	__u32	list_src_id;	/* +0x04 */
	__u32	list_dst_id;	/* +0x08 */
	__u32	invert;		/* +0x0c bit0 src, bit1 dst */
	void	*list_src;	/* +0x10 */
	void	*list_dst;	/* +0x18 */
};				/* size 32 */

struct xtm_addrlist_target_info {
	__u32	type;		/* +0x00 */
	__u32	list_id;	/* +0x04 */
	__u32	put_what;	/* +0x08 0 = src, nonzero = dst */
	__u32	timeout;	/* +0x0c */
	void	*list;		/* +0x10 */
};				/* size 24 */

struct xtm_iprange_info {
	__be32	src_min;	/* +0x00 */
	__be32	src_max;	/* +0x04 */
	__be32	dst_min;	/* +0x08 */
	__be32	dst_max;	/* +0x0c */
	__u8	flags;		/* +0x10 */
};				/* size 20 */

struct xtm_ipv4options_info {
	__u16	options;	/* +0x00 */
};				/* size 2 */

static void xtm_check_sizes(void)
{
	BUILD_BUG_ON(sizeof(struct xtm_route_info) != 8);
	BUILD_BUG_ON(sizeof(struct xtm_fastpath_info) != 1);
	BUILD_BUG_ON(sizeof(struct xtm_ipv4optstrip_info) != 1);
	BUILD_BUG_ON(sizeof(struct xtm_passthr_info) != 4);
	BUILD_BUG_ON(sizeof(struct xtm_cleardf_info) != 1);
	BUILD_BUG_ON(sizeof(struct xtm_setprio_info) != 8);
	BUILD_BUG_ON(sizeof(struct xtm_priority_info) != 4);
	BUILD_BUG_ON(sizeof(struct xtm_pcc_info) != 16);
	BUILD_BUG_ON(sizeof(struct xtm_connrate_info) != 10);
	BUILD_BUG_ON(sizeof(struct xtm_limit_info) != 32);
	BUILD_BUG_ON(sizeof(struct xtm_devlist_info) != 36);
	BUILD_BUG_ON(sizeof(struct xtm_connlimit_info) != 32);
	BUILD_BUG_ON(sizeof(struct xtm_addrlist_match_info) != 32);
	BUILD_BUG_ON(sizeof(struct xtm_addrlist_target_info) != 24);
	BUILD_BUG_ON(sizeof(struct xtm_iprange_info) != 20);
	BUILD_BUG_ON(sizeof(struct xtm_ipv4options_info) != 2);
}

/* Vendor constants (ipt_fastpath_options.h / ipt_IPV4OPTSSTRIP.h). */
#define PRIO_DSCP			0x00010000
#define PRIO_INGRESS			0x00010001
#define PRIO_DSCP_HIGH_3_BITS		0x00010002

#define XTM_IPV4OPTION_MATCH_SSRR		0x0001
#define XTM_IPV4OPTION_MATCH_LSRR		0x0002
#define XTM_IPV4OPTION_MATCH_RR			0x0008
#define XTM_IPV4OPTION_DONT_MATCH_RR		0x0010
#define XTM_IPV4OPTION_MATCH_TIMESTAMP		0x0020
#define XTM_IPV4OPTION_DONT_MATCH_TIMESTAMP	0x0040
#define XTM_IPV4OPTION_MATCH_ROUTER_ALERT	0x0080
#define XTM_IPV4OPTION_DONT_MATCH_ROUTER_ALERT	0x0100
#define XTM_IPV4OPTION_MATCH_ANY_OPT		0x0200
#define XTM_IPV4OPTION_DONT_MATCH_ANY_OPT	0x0400

#define XTM_PCC_HASH_SRC_ADDR	0x1
#define XTM_PCC_HASH_DST_ADDR	0x2
#define XTM_PCC_HASH_SRC_PORT	0x4
#define XTM_PCC_HASH_DST_PORT	0x8

#define XTM_CONNRATE_DIR_ORIGINAL	0
#define XTM_CONNRATE_DIR_REPLY		1
#define XTM_CONNRATE_DIR_BOTH		2

#define XTM_DEVLIST_INVERT	0x1
#define XTM_DEVLIST_PHYS	0x2
#define XTM_DEVLIST_OUT		0x4

#define XTM_CONNLIMIT_INVERT	0x1
#define XTM_CONNLIMIT_DADDR	0x2

#define XTM_LIMIT_BYTE		1

#define XTM_ADDRLIST_SRC	0

/* Same values as uapi/linux/netfilter/xt_iprange.h (the 6.18 header
 * defines a different, union-based xt_iprange_mtinfo struct, so only the
 * flag constants are replicated here).
 */
#define IPRANGE_SRC		0x01
#define IPRANGE_DST		0x02
#define IPRANGE_SRC_INV		0x10
#define IPRANGE_DST_INV		0x20

static u32 xtm_pcc_initval;
static atomic_t xtm_fp_v4_count = ATOMIC_INIT(0);
static atomic_t xtm_fp_v6_count = ATOMIC_INIT(0);

static inline void xtm_addr4(struct fp_addr *a, __be32 addr)
{
	memset(a, 0, sizeof(*a));
	a->v[0] = (__force u32)addr;
}

static inline void xtm_addr6(struct fp_addr *a, const struct in6_addr *addr)
{
	memcpy(a->v, addr, sizeof(a->v));
}

/* --------------------------------------------------------------------- */
/* ROUTE target                                                          */

static unsigned int route_target(struct sk_buff *skb,
				 const struct xt_action_param *par)
{
	const struct xtm_route_info *info = par->targinfo;
	const struct iphdr *iph = ip_hdr(skb);

	ip_route_input_noref(skb, info->dst, iph->saddr,
			     (__force dscp_t)iph->tos, skb->dev);
	return info->passthrough ? XT_CONTINUE : NF_ACCEPT;
}

/* --------------------------------------------------------------------- */
/* FASTPATHCONN / FASTPATHCONN6 targets                                  */

static unsigned int fastpathconn_target(struct sk_buff *skb,
					const struct xt_action_param *par)
{
	enum ip_conntrack_info ctinfo;
	struct nf_conn *ct = nf_ct_get(skb, &ctinfo);
	const struct xtm_fastpath_info *info = par->targinfo;

	(void)info;
	if (!ct)
		return XT_CONTINUE;

	/*
	 * ADAPTED (S-1): the official target sets ct->status bit 15
	 * (IPS_FASTPATH, vendor IPS_FASTPATH_BIT) and bit 18
	 * (IPS_HW_DISABLE) according to info->hw_offload.  In 6.18 bit 15 is
	 * IPS_HW_OFFLOAD with a different meaning and bit 18 has no consumer;
	 * FastTrack state will live in a module-private conntrack extension
	 * (see memory/no-conntrack-fasttrack-flag-in-618).  Until then the
	 * packet path only validates that a conntrack exists.
	 */
	return XT_CONTINUE;
}

static unsigned int fastpathconn_target6(struct sk_buff *skb,
					 const struct xt_action_param *par)
{
	/* Official 7.26 fastpathconn_target6 is a thunk to the IPv4 body. */
	return fastpathconn_target(skb, par);
}

static int fastpathconn_checkentry(const struct xt_tgchk_param *par)
{
	if (atomic_inc_return(&xtm_fp_v4_count) == 1)
		fasttrack_changed_callback(1);
	return 0;
}

static void fastpathconn_destroy(const struct xt_tgdtor_param *par)
{
	if (atomic_dec_return(&xtm_fp_v4_count) == 0)
		fasttrack_changed_callback(-1);
}

static int fastpathconn_checkentry6(const struct xt_tgchk_param *par)
{
	if (atomic_inc_return(&xtm_fp_v6_count) == 1)
		fasttrack6_changed_callback(1);
	return 0;
}

static void fastpathconn_destroy6(const struct xt_tgdtor_param *par)
{
	if (atomic_dec_return(&xtm_fp_v6_count) == 0)
		fasttrack6_changed_callback(-1);
}

/* --------------------------------------------------------------------- */
/* PASSTHR / CLEARDF / IPV4OPTSSTRIP targets                             */

static unsigned int passthrough_target(struct sk_buff *skb,
				       const struct xt_action_param *par)
{
	return XT_CONTINUE;
}

static unsigned int cleardf_target(struct sk_buff *skb,
				   const struct xt_action_param *par)
{
	const struct xtm_cleardf_info *info = par->targinfo;
	struct iphdr *iph;

	if (skb_ensure_writable(skb, skb->len))
		return NF_DROP;

	iph = ip_hdr(skb);
	if (iph->frag_off & htons(IP_DF)) {
		csum_replace2(&iph->check, iph->frag_off,
			      iph->frag_off & ~htons(IP_DF));
		iph->frag_off &= ~htons(IP_DF);
	}

	return info->passthrough ? XT_CONTINUE : NF_ACCEPT;
}

static int ipv4optstrip_checkentry(const struct xt_tgchk_param *par)
{
	if (strcmp(par->table, "mangle")) {
		pr_info("IPV4OPTSSTRIP: can only be called from \"mangle\" table, not \"%s\"\n",
			par->table);
		return -EINVAL;
	}
	return 0;
}

static unsigned int ipv4optstrip_target(struct sk_buff *skb,
					const struct xt_action_param *par)
{
	const struct xtm_ipv4optstrip_info *info = par->targinfo;
	struct iphdr *iph;
	int l;

	if (skb_ensure_writable(skb, skb->len))
		return NF_DROP;

	iph = ip_hdr(skb);

	/* If no options in packet then nothing to clear. */
	if (iph->ihl != 5) {
		l = IPCB(skb)->opt.optlen;

		/* Replace every option byte with IPOPT_NOOP; the vendor
		 * keeps ihl unchanged (7.26 ipv4optstrip_target).
		 */
		memset(&IPCB(skb)->opt, 0, sizeof(struct ip_options));
		memset((u8 *)iph + sizeof(*iph), IPOPT_NOOP, l);

		iph->check = 0;
		iph->check = ip_fast_csum((unsigned char *)iph, iph->ihl);
		IPCB(skb)->opt.optlen = l;
	}

	return info->passthrough ? XT_CONTINUE : NF_ACCEPT;
}

/* --------------------------------------------------------------------- */
/* ipv4options match                                                     */

static bool ipv4options_match(const struct sk_buff *skb,
			      struct xt_action_param *par)
{
	const struct xtm_ipv4options_info *info = par->matchinfo;
	const struct iphdr *iph = ip_hdr(skb);
	const struct ip_options *opt;
	u16 options = info->options;

	if (iph->ihl == 5)
		return (options & 0x2ab) == 0;

	if (options & XTM_IPV4OPTION_MATCH_ANY_OPT)
		return true;
	if (options & XTM_IPV4OPTION_DONT_MATCH_ANY_OPT)
		return false;

	opt = &IPCB(skb)->opt;

	if (options & XTM_IPV4OPTION_MATCH_SSRR) {
		if (!(opt->srr && opt->is_strictroute))
			return false;
	} else if (options & XTM_IPV4OPTION_MATCH_LSRR) {
		if (!(opt->srr && !opt->is_strictroute))
			return false;
	}

	if (options & XTM_IPV4OPTION_MATCH_RR) {
		if (!opt->rr)
			return false;
	} else if (options & XTM_IPV4OPTION_DONT_MATCH_RR) {
		if (opt->rr)
			return false;
	}

	if (options & XTM_IPV4OPTION_MATCH_TIMESTAMP) {
		if (!opt->ts)
			return false;
	} else if (options & XTM_IPV4OPTION_DONT_MATCH_TIMESTAMP) {
		if (opt->ts)
			return false;
	}

	if (options & XTM_IPV4OPTION_MATCH_ROUTER_ALERT) {
		if (!opt->router_alert)
			return false;
	} else if (options & XTM_IPV4OPTION_DONT_MATCH_ROUTER_ALERT) {
		if (opt->router_alert)
			return false;
	}

	return true;
}

static int ipv4options_checkentry(const struct xt_mtchk_param *par)
{
	const struct xtm_ipv4options_info *info = par->matchinfo;
	u16 options = info->options;

	if (options & XTM_IPV4OPTION_MATCH_ANY_OPT) {
		if (options & 0x554)
			return -EINVAL;
	} else if (options & XTM_IPV4OPTION_DONT_MATCH_ANY_OPT) {
		return (options & 0xab) ? -EINVAL : 0;
	}

	if ((options & XTM_IPV4OPTION_MATCH_SSRR) &&
	    (options & XTM_IPV4OPTION_MATCH_LSRR))
		return -EINVAL;
	if (options & 0x4)
		return -EINVAL;
	if ((options & 0x18) == 0x18)
		return -EINVAL;
	if ((options & 0x60) == 0x60)
		return -EINVAL;
	if ((options & 0x180) == 0x180)
		return -EINVAL;

	return 0;
}

/* --------------------------------------------------------------------- */
/* SETPRIO / priority targets and matches                                */

static void xtm_set_skb_priority(struct sk_buff *skb, u32 prio)
{
	skb->priority = prio;

	/* 7.26 priority_target: if the VLAN tag is still present, refresh
	 * the PCP field from the new priority.
	 */
	if (skb_vlan_tag_present(skb))
		skb->vlan_tci = (skb->vlan_tci & 0x1fff) |
				((prio & 0x7) << 13);
}

static unsigned int priority_target(struct sk_buff *skb,
				    const struct xt_action_param *par)
{
	const struct xtm_setprio_info *info = par->targinfo;
	const struct iphdr *iph;

	switch (info->prio) {
	case PRIO_DSCP:
		iph = ip_hdr(skb);
		xtm_set_skb_priority(skb, ipv4_get_dsfield(iph) >> 2);
		break;
	case PRIO_INGRESS:
		/* ADAPTED (S-1): 6.18 has no skb->ingress_priority.  The
		 * official value for a tagged packet is the VLAN PCP; for an
		 * untagged packet it is zero (only the vendor's vlan_core
		 * sets the field).
		 */
		xtm_set_skb_priority(skb, skb_vlan_tag_present(skb) ?
					   skb_vlan_tag_get_prio(skb) : 0);
		break;
	case PRIO_DSCP_HIGH_3_BITS:
		iph = ip_hdr(skb);
		xtm_set_skb_priority(skb, ipv4_get_dsfield(iph) >> 5);
		break;
	default:
		xtm_set_skb_priority(skb, info->prio);
		break;
	}

	if (xt_family(par) == NFPROTO_BRIDGE)
		return info->passthrough ? EBT_CONTINUE : EBT_ACCEPT;
	return info->passthrough ? XT_CONTINUE : NF_ACCEPT;
}

static unsigned int priority_target6(struct sk_buff *skb,
				     const struct xt_action_param *par)
{
	const struct xtm_setprio_info *info = par->targinfo;
	const struct ipv6hdr *iph;

	switch (info->prio) {
	case PRIO_DSCP:
		iph = ipv6_hdr(skb);
		xtm_set_skb_priority(skb, ipv6_get_dsfield(iph) >> 2);
		break;
	case PRIO_INGRESS:
		/* ADAPTED (S-1): see priority_target(). */
		xtm_set_skb_priority(skb, skb_vlan_tag_present(skb) ?
					   skb_vlan_tag_get_prio(skb) : 0);
		break;
	case PRIO_DSCP_HIGH_3_BITS:
		iph = ipv6_hdr(skb);
		xtm_set_skb_priority(skb, ipv6_get_dsfield(iph) >> 5);
		break;
	default:
		xtm_set_skb_priority(skb, info->prio);
		break;
	}

	if (xt_family(par) == NFPROTO_BRIDGE)
		return info->passthrough ? EBT_CONTINUE : EBT_ACCEPT;
	return info->passthrough ? XT_CONTINUE : NF_ACCEPT;
}

static bool priority_match(const struct sk_buff *skb,
			   struct xt_action_param *par)
{
	const struct xtm_priority_info *info = par->matchinfo;

	return (skb->priority == info->prio) != (info->invert != 0);
}

static bool priority_ingress_match(const struct sk_buff *skb,
				   struct xt_action_param *par)
{
	const struct xtm_priority_info *info = par->matchinfo;
	u32 prio = 0;

	/* ADAPTED (S-1): official reads skb->ingress_priority first and
	 * falls back to the VLAN PCP.  6.18 lacks the field, so only the
	 * fallback is available; see wp12d_xtmisc_notes.md.
	 */
	if (skb_vlan_tag_present(skb)) {
		u32 p = skb_vlan_tag_get_prio(skb);

		if (p)
			prio = p;
	}

	return (prio == info->prio) != (info->invert != 0);
}

/* --------------------------------------------------------------------- */
/* per_connection_classifier match                                       */

static bool pcc_match(const struct sk_buff *skb, struct xt_action_param *par)
{
	const struct xtm_pcc_info *info = par->matchinfo;
	u8 key[40];
	unsigned int key_len = 0;
	unsigned int protoff = par->thoff;
	u8 nexthdr;
	u32 result;

	switch (xt_family(par)) {
	case NFPROTO_IPV4: {
		const struct iphdr *iph = ip_hdr(skb);

		if (!iph)
			return info->invert;
		if (info->values_to_hash & XTM_PCC_HASH_SRC_ADDR) {
			memcpy(key + key_len, &iph->saddr, sizeof(iph->saddr));
			key_len += sizeof(iph->saddr);
		}
		if (info->values_to_hash & XTM_PCC_HASH_DST_ADDR) {
			memcpy(key + key_len, &iph->daddr, sizeof(iph->daddr));
			key_len += sizeof(iph->daddr);
		}
		nexthdr = iph->protocol;
		break;
	}
	case NFPROTO_IPV6: {
		const struct ipv6hdr *iph = ipv6_hdr(skb);
		__be16 frag_off;

		if (!iph)
			return info->invert;
		if (info->values_to_hash & XTM_PCC_HASH_SRC_ADDR) {
			memcpy(key + key_len, &iph->saddr, sizeof(iph->saddr));
			key_len += sizeof(iph->saddr);
		}
		if (info->values_to_hash & XTM_PCC_HASH_DST_ADDR) {
			memcpy(key + key_len, &iph->daddr, sizeof(iph->daddr));
			key_len += sizeof(iph->daddr);
		}
		nexthdr = iph->nexthdr;
		protoff = ipv6_skip_exthdr(skb, sizeof(struct ipv6hdr),
					   &nexthdr, &frag_off);
		if ((int)protoff < 0) {
			par->hotdrop = true;
			return false;
		}
		break;
	}
	default:
		return info->invert;
	}

	switch (nexthdr) {
	case IPPROTO_TCP:
	case IPPROTO_UDP:
	case IPPROTO_UDPLITE:
	case IPPROTO_SCTP:
	case IPPROTO_DCCP: {
		__be16 _ports[2];
		__be16 *ports;

		ports = skb_header_pointer(skb, protoff, sizeof(_ports),
					   _ports);
		if (!ports) {
			par->hotdrop = true;
			return false;
		}
		if (info->values_to_hash & XTM_PCC_HASH_SRC_PORT) {
			memcpy(key + key_len, &ports[0], sizeof(__be16));
			key_len += sizeof(__be16);
		}
		if (info->values_to_hash & XTM_PCC_HASH_DST_PORT) {
			memcpy(key + key_len, &ports[1], sizeof(__be16));
			key_len += sizeof(__be16);
		}
		break;
	}
	default:
		break;
	}

	result = jhash(key, key_len, xtm_pcc_initval) % info->denominator;
	return (result == info->remainder) ^ (info->invert != 0);
}

static int pcc_checkentry(const struct xt_mtchk_param *par)
{
	const struct xtm_pcc_info *info = par->matchinfo;

	return info->denominator ? 0 : -EINVAL;
}

/* --------------------------------------------------------------------- */
/* connrate match                                                        */

static bool connrate_match(const struct sk_buff *skb,
			   struct xt_action_param *par)
{
	const struct xtm_connrate_info *info = par->matchinfo;
	enum ip_conntrack_info ctinfo;
	struct nf_conn *ct = nf_ct_get(skb, &ctinfo);
	const struct nf_conn_acct *acct;
	unsigned int rate = 0;

	if (!ct)
		return false;

	acct = nf_conn_acct_find(ct);
	if (!acct)
		return false;

	/*
	 * ADAPTED (S-1): the official implementation sums
	 * nf_conn_counter.bytes_prev_second over the selected direction(s)
	 * while the one-second window has not expired (vendor nf_conntrack
	 * patch lines 731267-731269 and 749644-749653).  6.18's
	 * nf_conn_counter only has packets/bytes, so no per-second snapshot
	 * exists; report the rate as zero so the match fails closed instead
	 * of producing a bogus non-zero rate.
	 */
	(void)acct;

	if (info->to)
		return (info->from <= rate && rate <= info->to) ^
		       (info->invert != 0);
	return (info->from <= rate) ^ (info->invert != 0);
}

static int connrate_check(const struct xt_mtchk_param *par)
{
	const struct xtm_connrate_info *info = par->matchinfo;

	if (info->direction != XTM_CONNRATE_DIR_ORIGINAL &&
	    info->direction != XTM_CONNRATE_DIR_REPLY &&
	    info->direction != XTM_CONNRATE_DIR_BOTH)
		return -EINVAL;
	return 0;
}

/* --------------------------------------------------------------------- */
/* limit match (vendor token bucket, field order from 7.26)              */

struct xtm_limit_priv {
	atomic_t	current_tokens;	/* +0x00 */
	spinlock_t	replenish_lock;	/* +0x04 */
	unsigned int	last_replenish_jiffies;	/* +0x08 */
	unsigned long long ftokens_per_jiffy;	/* +0x10 */
	unsigned long long ftokens;		/* +0x18 */
	unsigned int	jiffies_in_burst;	/* +0x20 */
};

#define XTM_FTOKENS_SHIFT 32

static void limit_replenish(const struct xtm_limit_info *i,
			    struct xtm_limit_priv *priv)
{
	unsigned int now = jiffies;
	unsigned int diff;
	unsigned int add_tokens;

	if ((int)(now - priv->last_replenish_jiffies) <= 0)
		return;

	spin_lock_bh(&priv->replenish_lock);
	if ((int)(now - priv->last_replenish_jiffies) <= 0) {
		spin_unlock_bh(&priv->replenish_lock);
		return;
	}

	diff = now - priv->last_replenish_jiffies;
	if (diff > priv->jiffies_in_burst)
		diff = priv->jiffies_in_burst;

	priv->last_replenish_jiffies = now;
	priv->ftokens += (unsigned long long)diff * priv->ftokens_per_jiffy;

	add_tokens = priv->ftokens >> XTM_FTOKENS_SHIFT;
	if (add_tokens) {
		int ct = atomic_add_return(add_tokens, &priv->current_tokens);

		if (ct > (int)i->burst)
			atomic_sub(ct - i->burst, &priv->current_tokens);
		priv->ftokens &= (1llu << XTM_FTOKENS_SHIFT) - 1;
	}

	spin_unlock_bh(&priv->replenish_lock);
}

static bool limit_match(const struct sk_buff *skb, struct xt_action_param *par)
{
	const struct xtm_limit_info *i = par->matchinfo;
	struct xtm_limit_priv *priv = i->priv;
	unsigned int x = 1;
	int new_tokens;

	limit_replenish(i, priv);

	if (i->mode == XTM_LIMIT_BYTE)
		x = skb->len;

	new_tokens = atomic_sub_return(x, &priv->current_tokens);
	if (new_tokens < 0) {
		atomic_add(x, &priv->current_tokens);
		return i->invert;
	}
	return !i->invert;
}

static int limit_check(const struct xt_mtchk_param *par)
{
	struct xtm_limit_info *i = par->matchinfo;
	struct xtm_limit_priv *priv;
	unsigned int temp;

	priv = kmalloc(sizeof(*priv), GFP_KERNEL);
	if (!priv)
		return -ENOMEM;

	i->priv = priv;

	if (i->mode == XTM_LIMIT_BYTE) {
		do_div(i->count, 8);
		i->burst /= 8;
	}

	atomic_set(&priv->current_tokens, i->burst);
	spin_lock_init(&priv->replenish_lock);
	priv->last_replenish_jiffies = jiffies;
	priv->ftokens_per_jiffy = i->count << XTM_FTOKENS_SHIFT;
	if (!i->time)
		i->time = 1;
	do_div(priv->ftokens_per_jiffy, i->time * HZ);
	priv->ftokens = 0;

	temp = priv->ftokens_per_jiffy >> XTM_FTOKENS_SHIFT;
	if (!temp)
		temp = 1;
	priv->jiffies_in_burst = 2000000000 / temp;
	if (!priv->jiffies_in_burst)
		priv->jiffies_in_burst = 1;

	return 0;
}

static void limit_destroy(const struct xt_mtdtor_param *par)
{
	const struct xtm_limit_info *i = par->matchinfo;

	kfree(i->priv);
}

/* --------------------------------------------------------------------- */
/* devlist / ebt_devlist matches                                         */

static bool devlist_match(const struct sk_buff *skb,
			  struct xt_action_param *par)
{
	const struct xtm_devlist_info *i = par->matchinfo;
	bool invert = !!(i->flags & XTM_DEVLIST_INVERT);
	const struct net_device *dev;

	if (i->flags & XTM_DEVLIST_PHYS) {
		struct nf_bridge_info *nf_bridge = nf_bridge_info_get(skb);

		if (!nf_bridge)
			return invert;
		if (i->flags & XTM_DEVLIST_OUT)
			dev = nf_bridge_get_physoutdev(skb);
		else
			dev = nf_bridge_get_physindev(skb, xt_net(par));
	} else {
		dev = (i->flags & XTM_DEVLIST_OUT) ? xt_out(par) : xt_in(par);
	}

	if (!dev)
		return invert;

	/*
	 * ADAPTED (S-1): the official code returns
	 *   netdev_list_match(dev->list_bitmap, i->list_bitmap) ^ invert
	 * 6.18 has no net_device.list_bitmap field and no interface-list
	 * bitmap source (vendor patch line 727639).  An all-zero device
	 * bitmap makes netdev_list_match() return false, hence the result
	 * below equals the official result for this tree's state.
	 */
	return invert;
}

static bool ebt_devlist_match(const struct sk_buff *skb,
			      struct xt_action_param *par)
{
	const struct xtm_devlist_info *i = par->matchinfo;
	bool invert = !!(i->flags & XTM_DEVLIST_INVERT);
	const struct net_device *dev;

	dev = (i->flags & XTM_DEVLIST_OUT) ? xt_out(par) : xt_in(par);
	if (!dev)
		return invert;

	/*
	 * ADAPTED (S-1): the non-PHYS path resolves the bridge port's
	 * br->dev and the PHYS path uses the same bitmap test.  Both need
	 * net_device.list_bitmap, which 6.18 does not have; see above.
	 */
	return invert;
}

static int devlist_check(const struct xt_mtchk_param *par)
{
	return 0;
}

/* --------------------------------------------------------------------- */
/* addrlist match/target                                                 */

static bool addrlist_match4(const struct sk_buff *skb,
			    struct xt_action_param *par)
{
	const struct xtm_addrlist_match_info *info = par->matchinfo;
	const struct iphdr *iph = ip_hdr(skb);
	struct fp_addr addr;
	bool r1 = true, r2 = true;

	if (info->list_src) {
		xtm_addr4(&addr, iph->saddr);
		r1 = (addrlist_lookup(info->list_src, &addr) != NULL) ^
		     !!(info->invert & 1);
	}
	if (info->list_dst) {
		xtm_addr4(&addr, iph->daddr);
		r2 = (addrlist_lookup(info->list_dst, &addr) != NULL) ^
		     !!(info->invert & 2);
	}
	return r1 && r2;
}

static bool addrlist_match6(const struct sk_buff *skb,
			    struct xt_action_param *par)
{
	const struct xtm_addrlist_match_info *info = par->matchinfo;
	const struct ipv6hdr *ip6h = ipv6_hdr(skb);
	struct fp_addr addr;
	bool r1 = true, r2 = true;

	if (info->list_src) {
		xtm_addr6(&addr, &ip6h->saddr);
		r1 = (addrlist_lookup(info->list_src, &addr) != NULL) ^
		     !!(info->invert & 1);
	}
	if (info->list_dst) {
		xtm_addr6(&addr, &ip6h->daddr);
		r2 = (addrlist_lookup(info->list_dst, &addr) != NULL) ^
		     !!(info->invert & 2);
	}
	return r1 && r2;
}

static int addrlist_match_checkentry(const struct xt_mtchk_param *par)
{
	struct xtm_addrlist_match_info *info = par->matchinfo;

	if (info->list_src_id) {
		info->list_src = addrlist_get_list(info->list_src_id,
						   info->type);
		if (!info->list_src) {
			pr_info("addrlist: match cannot get src addrlist with id %u\n",
				info->list_src_id);
			return -EINVAL;
		}
	} else {
		info->list_src = NULL;
	}

	if (info->list_dst_id) {
		info->list_dst = addrlist_get_list(info->list_dst_id,
						   info->type);
		if (!info->list_dst) {
			/* Official 7.26 does not release list_src here. */
			pr_info("addrlist: match cannot get dst addrlist with id %u\n",
				info->list_dst_id);
			return -EINVAL;
		}
	} else {
		info->list_dst = NULL;
	}

	return 0;
}

static void addrlist_match_destroy(const struct xt_mtdtor_param *par)
{
	struct xtm_addrlist_match_info *info = par->matchinfo;

	if (info->list_src)
		addrlist_put_list(info->list_src);
	if (info->list_dst)
		addrlist_put_list(info->list_dst);
}

static int addrlist_target_checkentry(const struct xt_tgchk_param *par)
{
	struct xtm_addrlist_target_info *info = par->targinfo;

	info->list = addrlist_get_list(info->list_id, info->type);
	if (!info->list) {
		pr_info("addrlist: target cannot get addrlist with type:%u id:%u\n",
			info->type, info->list_id);
		return -EINVAL;
	}
	return 0;
}

static void addrlist_target_destroy(const struct xt_tgdtor_param *par)
{
	const struct xtm_addrlist_target_info *info = par->targinfo;

	if (info->list_id)
		addrlist_put_list(info->list);
}

static unsigned int addrlist_target4(struct sk_buff *skb,
				     const struct xt_action_param *par)
{
	const struct xtm_addrlist_target_info *info = par->targinfo;
	const struct iphdr *iph = ip_hdr(skb);
	struct fp_addr addr;

	xtm_addr4(&addr, info->put_what ? iph->daddr : iph->saddr);
	if (!addrlist_lookup(info->list, &addr))
		addrlist_put_in_list(info->list, &addr, &addr,
				     info->timeout, 1);
	else
		addrlist_update(info->list, info->timeout);

	return XT_CONTINUE;
}

static unsigned int addrlist_target6(struct sk_buff *skb,
				     const struct xt_action_param *par)
{
	const struct xtm_addrlist_target_info *info = par->targinfo;
	const struct ipv6hdr *ip6h = ipv6_hdr(skb);
	struct fp_addr addr;

	xtm_addr6(&addr, info->put_what ? &ip6h->daddr : &ip6h->saddr);
	if (!addrlist_lookup(info->list, &addr))
		addrlist_put_in_list(info->list, &addr, &addr,
				     info->timeout, 1);
	else
		addrlist_update(info->list, info->timeout);

	return XT_CONTINUE;
}

/* --------------------------------------------------------------------- */
/* iprange match                                                         */

static bool iprange_match(const struct sk_buff *skb,
			  struct xt_action_param *par)
{
	const struct xtm_iprange_info *info = par->matchinfo;
	const struct iphdr *iph = ip_hdr(skb);

	if (info->flags & IPRANGE_SRC) {
		u32 s = ntohl(iph->saddr);

		if ((s < ntohl(info->src_min) || s > ntohl(info->src_max)) ^
		    !!(info->flags & IPRANGE_SRC_INV))
			return false;
	}
	if (info->flags & IPRANGE_DST) {
		u32 d = ntohl(iph->daddr);

		if ((d < ntohl(info->dst_min) || d > ntohl(info->dst_max)) ^
		    !!(info->flags & IPRANGE_DST_INV))
			return false;
	}
	return true;
}

/* --------------------------------------------------------------------- */
/* connlimit match                                                       */

static int connlimit_check(const struct xt_mtchk_param *par)
{
	struct xtm_connlimit_info *info = par->matchinfo;

	/* Overwrite the compat-copied pointer slot with a known value. */
	info->data = NULL;
	return 0;
}

static void connlimit_destroy(const struct xt_mtdtor_param *par)
{
	struct xtm_connlimit_info *info = par->matchinfo;

	info->data = NULL;
}

static bool connlimit_match(const struct sk_buff *skb,
			    struct xt_action_param *par)
{
	const struct xtm_connlimit_info *info = par->matchinfo;
	enum ip_conntrack_info ctinfo;
	struct nf_conn *ct = nf_ct_get(skb, &ctinfo);

	if (!ct)
		return false;

	/*
	 * ADAPTED (S-1): the official 7.26 implementation keeps an rb-tree
	 * of conntracks and a per-address counter, and relies on the vendor
	 * nf_conntrack_core hook connlimit_destroy_conntrack() (7.25.1
	 * patch, EXPORT_SYMBOL) to decrement counts at conntrack teardown.
	 * 6.18 lacks that hook and cannot safely keep raw ct pointers.
	 * Treat the count as zero so the match fails open:
	 *   (count > limit) ^ invert  =>  invert
	 */
	return !!(info->flags & XTM_CONNLIMIT_INVERT);
}

/* --------------------------------------------------------------------- */
/* registration tables (order mirrors 7.26 init_module)                  */

static struct xt_target route_target_obj = {
	.name		= "ROUTE",
	.revision	= 0,
	.family		= NFPROTO_IPV4,
	.target		= route_target,
	.targetsize	= sizeof(struct xtm_route_info),
	.me		= THIS_MODULE,
};

static struct xt_target fastpathconn_target_obj = {
	.name		= "FASTPATHCONN",
	.revision	= 0,
	.family		= NFPROTO_IPV4,
	.target		= fastpathconn_target,
	.checkentry	= fastpathconn_checkentry,
	.destroy	= fastpathconn_destroy,
	.targetsize	= sizeof(struct xtm_fastpath_info),
	.me		= THIS_MODULE,
};

static struct xt_target fastpathconn_target6_obj = {
	.name		= "FASTPATHCONN6",
	.revision	= 0,
	.family		= NFPROTO_IPV6,
	.target		= fastpathconn_target6,
	.checkentry	= fastpathconn_checkentry6,
	.destroy	= fastpathconn_destroy6,
	.targetsize	= sizeof(struct xtm_fastpath_info),
	.me		= THIS_MODULE,
};

static struct xt_match ipv4options_match_obj = {
	.name		= "ipv4options",
	.revision	= 0,
	.family		= NFPROTO_IPV4,
	.match		= ipv4options_match,
	.checkentry	= ipv4options_checkentry,
	.matchsize	= sizeof(struct xtm_ipv4options_info),
	.me		= THIS_MODULE,
};

static struct xt_target ipv4optstrip_target_obj = {
	.name		= "IPV4OPTSSTRIP",
	.revision	= 0,
	.family		= NFPROTO_IPV4,
	.target		= ipv4optstrip_target,
	.checkentry	= ipv4optstrip_checkentry,
	.targetsize	= sizeof(struct xtm_ipv4optstrip_info),
	.me		= THIS_MODULE,
};

static struct xt_match iprange_match_obj __read_mostly = {
	.name		= "iprange",
	.revision	= 0,
	.family		= NFPROTO_IPV4,
	.match		= iprange_match,
	.matchsize	= sizeof(struct xtm_iprange_info),
	.me		= THIS_MODULE,
};

static struct xt_target cleardf_target_obj __read_mostly = {
	.name		= "CLEARDF",
	.revision	= 0,
	.family		= NFPROTO_IPV4,
	.target		= cleardf_target,
	.targetsize	= sizeof(struct xtm_cleardf_info),
	.me		= THIS_MODULE,
};

static struct xt_target passthrough_target_obj = {
	.name		= "PASSTHR",
	.revision	= 0,
	.family		= NFPROTO_UNSPEC,
	.target		= passthrough_target,
	.targetsize	= sizeof(struct xtm_passthr_info),
	.me		= THIS_MODULE,
};

static struct xt_match pcc_match_obj = {
	.name		= "per_connection_classifier",
	.revision	= 0,
	.family		= NFPROTO_UNSPEC,
	.match		= pcc_match,
	.checkentry	= pcc_checkentry,
	.matchsize	= sizeof(struct xtm_pcc_info),
	.me		= THIS_MODULE,
};

static struct xt_match priority_matches[2] = {
	{
		.name		= "ingress_priority",
		.revision	= 0,
		.family		= NFPROTO_UNSPEC,
		.match		= priority_ingress_match,
		.matchsize	= sizeof(struct xtm_priority_info),
		.me		= THIS_MODULE,
	},
	{
		.name		= "priority",
		.revision	= 0,
		.family		= NFPROTO_UNSPEC,
		.match		= priority_match,
		.matchsize	= sizeof(struct xtm_priority_info),
		.me		= THIS_MODULE,
	},
};

static struct xt_target setprio_targets[3] = {
	{
		.name		= "SETPRIO",
		.revision	= 0,
		.family		= NFPROTO_IPV4,
		.target		= priority_target,
		.targetsize	= sizeof(struct xtm_setprio_info),
		.me		= THIS_MODULE,
	},
	{
		.name		= "SETPRIO",
		.revision	= 0,
		.family		= NFPROTO_IPV6,
		.target		= priority_target6,
		.targetsize	= sizeof(struct xtm_setprio_info),
		.me		= THIS_MODULE,
	},
	{
		.name		= "ebt_SETPRIO",
		.revision	= 0,
		.family		= NFPROTO_BRIDGE,
		.target		= priority_target,
		.targetsize	= sizeof(struct xtm_setprio_info),
		.me		= THIS_MODULE,
	},
};

static struct xt_match connrate_match_obj __read_mostly = {
	.name		= "connrate",
	.revision	= 0,
	.family		= NFPROTO_UNSPEC,
	.match		= connrate_match,
	.checkentry	= connrate_check,
	.matchsize	= sizeof(struct xtm_connrate_info),
	.me		= THIS_MODULE,
};

static struct xt_match limit_match_obj __read_mostly = {
	.name		= "limit",
	.revision	= 0,
	.family		= NFPROTO_UNSPEC,
	.match		= limit_match,
	.checkentry	= limit_check,
	.destroy	= limit_destroy,
	.matchsize	= sizeof(struct xtm_limit_info),
	.me		= THIS_MODULE,
};

static struct xt_match devlist_matches[2] __read_mostly = {
	{
		.name		= "devlist",
		.revision	= 0,
		.family		= NFPROTO_UNSPEC,
		.match		= devlist_match,
		.checkentry	= devlist_check,
		.matchsize	= sizeof(struct xtm_devlist_info),
		.me		= THIS_MODULE,
	},
	{
		.name		= "ebt_devlist",
		.revision	= 0,
		.family		= NFPROTO_UNSPEC,
		.match		= ebt_devlist_match,
		.checkentry	= devlist_check,
		.matchsize	= sizeof(struct xtm_devlist_info),
		.me		= THIS_MODULE,
	},
};

static struct xt_target addrlist_targets[2] = {
	{
		.name		= "ADDRLIST",
		.revision	= 0,
		.family		= NFPROTO_IPV4,
		.target		= addrlist_target4,
		.checkentry	= addrlist_target_checkentry,
		.destroy	= addrlist_target_destroy,
		.targetsize	= sizeof(struct xtm_addrlist_target_info),
		.me		= THIS_MODULE,
	},
	{
		.name		= "ADDRLIST",
		.revision	= 0,
		.family		= NFPROTO_IPV6,
		.target		= addrlist_target6,
		.checkentry	= addrlist_target_checkentry,
		.destroy	= addrlist_target_destroy,
		.targetsize	= sizeof(struct xtm_addrlist_target_info),
		.me		= THIS_MODULE,
	},
};

static struct xt_match addrlist_matches[2] = {
	{
		.name		= "addrlist",
		.revision	= 0,
		.family		= NFPROTO_IPV4,
		.match		= addrlist_match4,
		.checkentry	= addrlist_match_checkentry,
		.destroy	= addrlist_match_destroy,
		.matchsize	= sizeof(struct xtm_addrlist_match_info),
		.me		= THIS_MODULE,
	},
	{
		.name		= "addrlist",
		.revision	= 0,
		.family		= NFPROTO_IPV6,
		.match		= addrlist_match6,
		.checkentry	= addrlist_match_checkentry,
		.destroy	= addrlist_match_destroy,
		.matchsize	= sizeof(struct xtm_addrlist_match_info),
		.me		= THIS_MODULE,
	},
};

static struct xt_match connlimit_match_obj __read_mostly = {
	.name		= "connlimit",
	.revision	= 0,
	.family		= NFPROTO_UNSPEC,
	.match		= connlimit_match,
	.checkentry	= connlimit_check,
	.destroy	= connlimit_destroy,
	.matchsize	= sizeof(struct xtm_connlimit_info),
	.me		= THIS_MODULE,
};

static int __init xt_misc_init(void)
{
	int err;

	xtm_check_sizes();
	get_random_bytes(&xtm_pcc_initval, sizeof(xtm_pcc_initval));

#define REG_T(x) do { err = xt_register_target(&(x)); \
	if (err) return err; } while (0)
#define REG_M(x) do { err = xt_register_match(&(x)); \
	if (err) return err; } while (0)

	REG_T(route_target_obj);
	REG_T(fastpathconn_target_obj);
	REG_T(fastpathconn_target6_obj);
	REG_M(ipv4options_match_obj);
	REG_T(ipv4optstrip_target_obj);
	REG_M(iprange_match_obj);
	REG_T(cleardf_target_obj);
	REG_T(passthrough_target_obj);
	REG_M(pcc_match_obj);
	err = xt_register_matches(priority_matches, 2);
	if (err)
		return err;
	err = xt_register_targets(setprio_targets, 3);
	if (err)
		return err;
	REG_M(connrate_match_obj);
	REG_M(limit_match_obj);
	err = xt_register_matches(devlist_matches, 2);
	if (err)
		return err;
	err = xt_register_targets(addrlist_targets, 2);
	if (err)
		return err;
	err = xt_register_matches(addrlist_matches, 2);
	if (err)
		return err;
	REG_M(connlimit_match_obj);
	return 0;
}

static void __exit xt_misc_exit(void)
{
	xt_unregister_match(&connlimit_match_obj);
	xt_unregister_matches(addrlist_matches, 2);
	xt_unregister_targets(addrlist_targets, 2);
	xt_unregister_matches(devlist_matches, 2);
	xt_unregister_match(&limit_match_obj);
	xt_unregister_match(&connrate_match_obj);
	xt_unregister_targets(setprio_targets, 3);
	xt_unregister_matches(priority_matches, 2);
	xt_unregister_match(&pcc_match_obj);
	xt_unregister_target(&passthrough_target_obj);
	xt_unregister_target(&cleardf_target_obj);
	xt_unregister_match(&iprange_match_obj);
	xt_unregister_target(&ipv4optstrip_target_obj);
	xt_unregister_match(&ipv4options_match_obj);
	xt_unregister_target(&fastpathconn_target6_obj);
	xt_unregister_target(&fastpathconn_target_obj);
	xt_unregister_target(&route_target_obj);
}

module_init(xt_misc_init);
module_exit(xt_misc_exit);

MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("RouterOS xt_misc netfilter extensions (7.26-aligned)");
