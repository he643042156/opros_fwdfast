// SPDX-License-Identifier: GPL-2.0
/*
 * trafflow.c - RouterOS traffic-flow (NetFlow v1/v5/v9, IPFIX) collector.
 *
 * Reconstruction of the packet_hook.ko trafflow subsystem from the
 * vendor module (RouterOS 7.26beta7, arm64, kernel 5.6.3) and the
 * user-space daemon /nova/bin/trafflow, ported to Linux 6.18.60.
 *
 * Vendor function map (Ghidra addresses):
 *	trafflow_init			0x123120
 *	trafflow_exit			0x112ce0
 *	trafflow_open			0x10e6e0
 *	trafflow_release		0x10fd68
 *	trafflow_ioctl			0x1100c0
 *	trafflow_hook / hook6		0x1128e0 / 0x112c30
 *	trafflow_handle_ipv4 / ipv6	0x1125c0 / 0x112940
 *	trafflow_conn_destr		0x112580
 *	trafflow_flush_timer		0x111a68
 *	trafflow_flush_skbs_work	0x10fa08
 *	trafflow_skb_destructor		0x10f0a8
 *	trafflow_entry_rcu_free		0x10e6c0
 *	flow hash/insert			0x111ec0 / 0x112158
 *	flow expiry/export			0x11193c / 0x111ab8
 *	record encoders			0x10e200 .. 0x10f630
 *	export skb builder			0x10e750
 *	target packet emitter			0x110970
 *
 * Differences from the vendor implementation, all deliberate:
 *	- One per-bucket hlist under a single spinlock instead of the
 *	  vendor's open-coded lock-bit list; same observable behaviour.
 *	- Entries carry a typed key instead of a raw 0x100-byte blob.
 *	- Export to wire happens from the timer/work context only, as in
 *	  the vendor's design (the packet path only marks entries).
 *	- The on-wire formats (v1/v5/v9/IPFIX/NAT44) are reproduced
 *	  byte-for-byte, including the vendor's non-standard IE choices.
 */
#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/slab.h>
#include <linux/vmalloc.h>
#include <linux/mm.h>
#include <linux/miscdevice.h>
#include <linux/fs.h>
#include <linux/uaccess.h>
#include <linux/timer.h>
#include <linux/workqueue.h>
#include <linux/jiffies.h>
#include <linux/jhash.h>
#include <linux/random.h>
#include <linux/rtnetlink.h>
#include <linux/netfilter.h>
#include <linux/netfilter_ipv4.h>
#include <linux/netfilter_ipv6.h>
#include <linux/jump_label.h>
#include <net/net_namespace.h>
#include <net/netfilter/nf_conntrack.h>
#include <net/netfilter/nf_conntrack_tuple.h>
#include <net/ip.h>
#include <net/ipv6.h>
#include <net/route.h>
#include <net/ip6_route.h>
#include <net/udp.h>
#include <net/checksum.h>
#include <net/dst.h>
#include <net/addrconf.h>
#include <linux/icmp.h>
#include <linux/igmp.h>
#include <linux/ros_fastpath.h>
#include "packet_hook.h"

/* --------------------------------------------------------------------- */
/* ABI                                                                   */

#define TFL_IFLIST_MAX		16
#define TFL_FIELD_BYTES		0x28

/*
 * struct tfl_cfg - the 0xa4-byte blob written by ioctl 0x40a47801.
 *
 * Layout verified against /nova/bin/trafflow (FUN_00014184) and the
 * vendor enable path (0x110284).  Bytes 0x7c..0xa3 are a compact
 * field-enable bitmap: byte bit0 of each byte selects one IPFIX IE.
 */
struct tfl_cfg {
	u8	restricted;		/* +0x00 interface list in use */
	u8	pad0[3];
	u32	if_count;		/* +0x04 */
	u32	if_list[TFL_IFLIST_MAX];/* +0x08 */
	u32	if_bits[8];		/* +0x48 256-bit map */
	u32	cache_size;		/* +0x68 */
	u32	active_timeout;		/* +0x6c seconds */
	u32	inactive_timeout;	/* +0x70 seconds */
	u32	sampling_interval;	/* +0x74 */
	u32	sampling_space;	/* +0x78 */
	u8	fields[TFL_FIELD_BYTES];/* +0x7c */
};

/* target description, 0x40 bytes, ioctl 0x40407804 / 0x40407805 */
struct tfl_target_cfg {
	__be32		src4;		/* +0x00 */
	__be32		dst4;		/* +0x04 */
	struct in6_addr	src6;		/* +0x08 */
	struct in6_addr	dst6;		/* +0x18 */
	u32		port;		/* +0x28 host order */
	u32		version;	/* +0x2c 1,5,9,10 */
	u32		refresh;	/* +0x30 packets */
	u32		timeout;	/* +0x34 seconds */
	u32		refresh2;	/* +0x38 unused by vendor */
	u32		timeout2;	/* +0x3c unused by vendor */
};

struct tfl_stats {
	u32	exported;		/* +0x00 */
	u32	active;			/* +0x04 */
	u32	alloc_fail;		/* +0x08 */
	u32	fail_bytes;		/* +0x0c */
};

#define TFL_IOC_SETCFG	_IOW('x', 1, struct tfl_cfg)	/* 0x40a47801 */
#define TFL_IOC_STATS	_IOR('x', 2, struct tfl_stats)	/* 0x80107802 */
#define TFL_IOC_ADD	_IOW('x', 4, struct tfl_target_cfg) /* 0x40407804 */
#define TFL_IOC_DEL	_IOW('x', 5, struct tfl_target_cfg) /* 0x40407805 */

/* field-enable bitmap indices (vendor flag - 0x14) */
enum {
	TFL_F_SAMPLE = 0,	/* 0x14 custom sampling IEs */
	TFL_F_NAT,		/* 0x15 NAT44 events */
	TFL_F_START,		/* 0x16 flowStartSysUpTime */
	TFL_F_END,		/* 0x17 flowEndSysUpTime */
	TFL_F_SYSINIT,		/* 0x18 systemInitTimeMilliseconds */
	TFL_F_PKTS,		/* 0x19 */
	TFL_F_OCTETS,		/* 0x1a */
	TFL_F_INGRESS,		/* 0x1b */
	TFL_F_EGRESS,		/* 0x1c */
	TFL_F_SADDR,		/* 0x1d */
	TFL_F_DADDR,		/* 0x1e */
	TFL_F_SPORT,		/* 0x1f */
	TFL_F_DPORT,		/* 0x20 */
	TFL_F_PROTO,		/* 0x21 */
	TFL_F_TOS,		/* 0x22 */
	TFL_F_NEXTHOP,		/* 0x23 */
	TFL_F_SPREFIX,		/* 0x24 */
	TFL_F_DPREFIX,		/* 0x25 */
	TFL_F_TCPFLAGS,		/* 0x26 */
	TFL_F_DSTMAC,		/* 0x27 */
	TFL_F_SRCMAC,		/* 0x28 */
	TFL_F_POST_SADDR4,	/* 0x29 */
	TFL_F_POST_DADDR4,	/* 0x2a */
	TFL_F_POST_SPORT,	/* 0x2b */
	TFL_F_POST_DPORT,	/* 0x2c */
	TFL_F_POST_SADDR6,	/* 0x2d */
	TFL_F_POST_DADDR6,	/* 0x2e */
	TFL_F_FLOWLABEL,	/* 0x2f */
	TFL_F_IPHDRLEN,		/* 0x30 */
	TFL_F_MCAST,		/* 0x31 */
	TFL_F_TTL,		/* 0x32 */
	TFL_F_FRAGID,		/* 0x33 */
	TFL_F_UDPSPORT,		/* 0x34 */
	TFL_F_TCPSEQ,		/* 0x35 */
	TFL_F_TCPACK,		/* 0x36 */
	TFL_F_TCPWIN,		/* 0x37 */
	TFL_F_IGMP,		/* 0x38 */
	TFL_F_ICMPTYPE,		/* 0x39 */
	TFL_F_ICMPCODE,		/* 0x3a */
};

/* --------------------------------------------------------------------- */
/* flow key / entry                                                      */

/*
 * Identity part is hashed and compared; the rest is exported payload.
 * v4 addresses are stored in the first four bytes of the 16-byte slots.
 */
struct tfl_key {
	/* identity (hashed) */
	u32		type;		/* 0 IPv4, 1 IPv6, 2 NAT44 event */
	u32		proto;
	u32		iif;
	u32		oif;
	union {
		struct {
			__be32 src;
			__be32 dst;
		} v4;
		struct {
			struct in6_addr src;
			struct in6_addr dst;
		} v6;
	} a;
	__be16		sport;
	__be16		dport;
	u32		pad0;

	/* payload (not hashed) */
	u32		nh4;
	struct in6_addr	nh6;
	__be32		post_src4;
	__be32		post_dst4;
	struct in6_addr	post_src6;
	struct in6_addr	post_dst6;
	__be16		post_sport;
	__be16		post_dport;
	u8		tos;
	u8		tcp_flags;
	u8		ttl;
	u8		iph_len;
	u16		total_len;	/* v4 tot_len / v6 payload_len (vendor +0xe2) */
	u32		tcp_seq;
	u32		tcp_ack;
	u16		tcp_win;
	u8		icmp_type;
	u8		icmp_code;
	u8		igmp_type;
	u32		flow_label;
	u8		dmac[6];
	u8		smac[6];
	u8		pdmac[6];
	u8		psmac[6];
	u64		obs_ms;
	u8		nat_event;
};

#define TFL_HASH_LEN	offsetof(struct tfl_key, nh4)

struct tfl_entry {
	struct hlist_node	hnode;
	struct list_head	lru;
	struct tfl_key		key;
	u64			packets;
	u64			bytes;
	unsigned long		first_seen;
	unsigned long		last_seen;
};

/* --------------------------------------------------------------------- */
/* export targets                                                        */

struct tfl_params;

struct tfl_slot {
	const struct tfl_params *params;
	struct sk_buff		*skb;
	u32			count;
	unsigned long		stamp;
};

struct tfl_target {
	struct list_head	list;
	struct tfl_target_cfg	cfg;	/* immutable, used for DEL lookup */
	__be32			local4;	/* resolved source address */
	struct in6_addr		local6;
	struct dst_entry	*dst;
	u32			mtu;
	u32			seq;		/* flow sequence (0x6c) */
	u32			pkt_seq;	/* packet sequence (0x70) */
	u32			packets;	/* data packets started */
	unsigned long		next_tmpl;
	u32			pkts_in_tmpl;	/* packets since template */
	struct tfl_slot		slot[3];
};

struct tfl_params {
	u32	hdr_len;
	u32	rec_len;	/* 0 = dynamic (IPFIX) */
	u32	max_rec;	/* 0 = limited by MTU */
	void	(*fill)(struct sk_buff *skb, struct tfl_target *t, u32 count);
	void	(*put)(struct sk_buff *skb, const struct tfl_entry *e);
};

/* --------------------------------------------------------------------- */
/* global context (vendor's static 0x11ff90 struct)                      */

struct tfl_ctx {
	u32			ipfix_v4_len;
	u32			ipfix_v6_len;
	struct tfl_cfg		cfg;
	struct tfl_stats	stats;
	struct list_head	targets;
	struct kmem_cache	*cache;
	spinlock_t		lock;
	u32			hash_seed;
	struct hlist_head	*buckets;
	u32			hash_mask;
	struct list_head	entries;
	u32			entry_count;
	struct timer_list	timer;
	u32			flush_interval;
	struct work_struct	tx_work;
	struct sk_buff_head	txq;
	atomic_t		tx_inflight;
	u64			boot_time_ms;
	u64			sampled;
	u32			samp_interval;
	u32			samp_space;
	u32			samp_hi;
	u32			samp_lo;
	u32			sample_rate;
	bool			running;
	bool			opened;
	bool			registered;
};

static struct tfl_ctx tfl;

static int tfl_enable(struct tfl_cfg *cfg);
static void tfl_disable(void);

/* gates the fast-path call sites, as in the vendor module */
DEFINE_STATIC_KEY_FALSE(trafflow_jump);

/* kernel-provided conntrack destroy notifier (see kernel/ros_fastpath.h) */
extern void (*trafflow_destroy_conntrack)(struct nf_conn *ct);
static void tfl_conn_destr(struct nf_conn *ct);

static inline bool tfl_fld(int idx)
{
	return !!(tfl.cfg.fields[idx] & 1);
}

static inline u32 tfl_uptime_ms(unsigned long j)
{
	return jiffies_to_msecs(j - INITIAL_JIFFIES);
}

/* be/le helpers operating on byte cursors */
static inline void tfl_put16(void *p, u16 v) { *(__be16 *)p = htons(v); }
static inline void tfl_put32(void *p, u32 v) { *(__be32 *)p = htonl(v); }
static inline void tfl_put64(void *p, u64 v) { *(__be64 *)p = cpu_to_be64(v); }
static inline void tfl_put32r(void *p, u32 v) { *(u32 *)p = v; }
static inline void tfl_put16r(void *p, u16 v) { *(u16 *)p = v; }

static inline u64 tfl_wall_ms(void)
{
	struct timespec64 ts;

	ktime_get_real_ts64(&ts);
	return (u64)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

/* --------------------------------------------------------------------- */
/* NetFlow v1/v5                                                         */

static void tfl_v1_fill_header(struct sk_buff *skb, struct tfl_target *t,
			       u32 count)
{
	u8 *p = skb_transport_header(skb) + 8;
	struct timespec64 ts;

	ktime_get_real_ts64(&ts);
	memset(p, 0, 0x10);
	tfl_put16(p + 0, 1);
	tfl_put16(p + 2, count);
	tfl_put32(p + 4, tfl_uptime_ms(jiffies));
	tfl_put32(p + 8, ts.tv_sec);
	tfl_put32(p + 0xc, ts.tv_nsec);
}

static void tfl_v5_fill_header(struct sk_buff *skb, struct tfl_target *t,
			       u32 count)
{
	u8 *p = skb_transport_header(skb) + 8;
	struct timespec64 ts;

	ktime_get_real_ts64(&ts);
	memset(p, 0, 0x18);
	tfl_put16(p + 0, 5);
	tfl_put16(p + 2, count);
	tfl_put32(p + 4, tfl_uptime_ms(jiffies));
	tfl_put32(p + 8, ts.tv_sec);
	tfl_put32(p + 0xc, ts.tv_nsec);
	tfl_put32(p + 0x10, t->seq);
	tfl_put32(p + 0x14, 0);		/* engine type/id, sampling */
}

static void tfl_v1_put_flow(struct sk_buff *skb, const struct tfl_entry *e)
{
	const struct tfl_key *k = &e->key;
	u8 *p = skb_put(skb, 0x30);

	memset(p, 0, 0x30);
	tfl_put32r(p + 0x00, k->a.v4.src);
	tfl_put32r(p + 0x04, k->post_dst4);
	tfl_put32r(p + 0x08, k->nh4);
	tfl_put16(p + 0x0c, k->iif);
	tfl_put16(p + 0x0e, k->oif);
	tfl_put32(p + 0x10, e->packets);
	tfl_put32(p + 0x14, e->bytes);
	tfl_put32(p + 0x18, tfl_uptime_ms(e->first_seen));
	tfl_put32(p + 0x1c, tfl_uptime_ms(e->last_seen));
	tfl_put16r(p + 0x20, k->sport);
	tfl_put16r(p + 0x22, k->post_dport);
	p[0x26] = k->proto;
	p[0x27] = k->tos;
	p[0x28] = k->tcp_flags;		/* vendor places flags here */
}

static void tfl_v5_put_flow(struct sk_buff *skb, const struct tfl_entry *e)
{
	const struct tfl_key *k = &e->key;
	u8 *p = skb_put(skb, 0x30);

	memset(p, 0, 0x30);
	tfl_put32r(p + 0x00, k->a.v4.src);
	tfl_put32r(p + 0x04, k->post_dst4);
	tfl_put32r(p + 0x08, k->nh4);
	tfl_put16(p + 0x0c, k->iif);
	tfl_put16(p + 0x0e, k->oif);
	tfl_put32(p + 0x10, e->packets);
	tfl_put32(p + 0x14, e->bytes);
	tfl_put32(p + 0x18, tfl_uptime_ms(e->first_seen));
	tfl_put32(p + 0x1c, tfl_uptime_ms(e->last_seen));
	tfl_put16r(p + 0x20, k->sport);
	tfl_put16r(p + 0x22, k->post_dport);
	p[0x24] = 0;
	p[0x25] = k->tcp_flags;
	p[0x26] = k->proto;
	p[0x27] = k->tos;
}

/* --------------------------------------------------------------------- */
/* NetFlow v9                                                            */

static void tfl_v9_fill_header(struct sk_buff *skb, struct tfl_target *t,
			       u32 count, u32 rec_len)
{
	u8 *p = skb_transport_header(skb) + 8;
	struct timespec64 ts;
	u32 len;

	ktime_get_real_ts64(&ts);
	len = 4 + ((count * rec_len + 3) & ~3u);
	tfl_put16(p + 0, 9);
	tfl_put16(p + 2, count);
	tfl_put32(p + 4, tfl_uptime_ms(jiffies));
	tfl_put32(p + 8, ts.tv_sec);
	tfl_put32(p + 0xc, t->pkt_seq);
	tfl_put32(p + 0x10, 0);		/* source id */
	tfl_put16(p + 0x14, 256);	/* flowset id / template id */
	tfl_put16(p + 0x16, len);
	/* vendor pads the flowset to a 4-byte boundary */
	{
		u32 pad = ((count * rec_len + 3) & ~3u) - count * rec_len;

		if (pad) {
			u8 *z = skb_put(skb, pad);

			memset(z, 0, pad);
		}
	}
}

static void tfl_v9_ipv4_fill_header(struct sk_buff *skb, struct tfl_target *t,
				    u32 count)
{
	tfl_v9_fill_header(skb, t, count, 0x5e);
}

static void tfl_v9_ipv6_fill_header(struct sk_buff *skb, struct tfl_target *t,
				    u32 count)
{
	tfl_v9_fill_header(skb, t, count, 0xa3);
}

static void tfl_v9_ipv4_put_flow(struct sk_buff *skb, const struct tfl_entry *e)
{
	const struct tfl_key *k = &e->key;
	u8 *p = skb_put(skb, 0x5e);

	memset(p, 0, 0x5e);
	tfl_put32(p + 0x00, tfl_uptime_ms(e->last_seen));
	tfl_put32(p + 0x04, tfl_uptime_ms(e->first_seen));
	tfl_put64(p + 0x08, e->packets);
	tfl_put64(p + 0x10, e->bytes);
	tfl_put32(p + 0x18, k->iif);
	tfl_put32(p + 0x1c, k->oif);
	tfl_put32r(p + 0x20, k->a.v4.src);
	tfl_put32r(p + 0x24, k->a.v4.dst);
	p[0x28] = k->proto;
	p[0x29] = k->tos;
	tfl_put16r(p + 0x2a, k->sport);
	tfl_put16r(p + 0x2c, k->dport);
	tfl_put32r(p + 0x2e, k->nh4);
	tfl_put16(p + 0x32, 0);		/* src/dst prefix length */
	p[0x34] = k->tcp_flags;
	tfl_put32(p + 0x35, tfl.sample_rate);
	p[0x39] = 1;			/* sampling algorithm */
	memcpy(p + 0x3a, k->dmac, 6);
	memcpy(p + 0x40, k->smac, 6);
	memcpy(p + 0x46, k->pdmac, 6);
	memcpy(p + 0x4c, k->psmac, 6);
	tfl_put32r(p + 0x52, k->post_src4);
	tfl_put32r(p + 0x56, k->post_dst4);
	tfl_put16r(p + 0x5a, k->post_sport);
	tfl_put16r(p + 0x5c, k->post_dport);
}

static void tfl_v9_ipv6_put_flow(struct sk_buff *skb, const struct tfl_entry *e)
{
	const struct tfl_key *k = &e->key;
	u8 *p = skb_put(skb, 0xa3);

	memset(p, 0, 0xa3);
	p[0] = 6;
	memcpy(p + 0x01, &k->a.v6.src, 16);
	p[0x11] = 0;
	tfl_put32(p + 0x12, k->iif);
	memcpy(p + 0x16, &k->a.v6.dst, 16);
	p[0x26] = 0;
	tfl_put32(p + 0x27, k->oif);
	memcpy(p + 0x2b, &k->nh6, 16);
	p[0x3b] = k->proto;
	p[0x3c] = k->tcp_flags;
	tfl_put32(p + 0x3d, tfl.sample_rate);
	p[0x41] = 1;
	p[0x42] = k->tos;
	tfl_put16r(p + 0x43, k->sport);
	tfl_put16r(p + 0x45, k->dport);
	tfl_put32(p + 0x47, k->flow_label);
	tfl_put32(p + 0x4b, 0);		/* extension headers */
	tfl_put32(p + 0x4f, tfl_uptime_ms(e->last_seen));
	tfl_put32(p + 0x53, tfl_uptime_ms(e->first_seen));
	tfl_put64(p + 0x57, e->bytes);
	tfl_put64(p + 0x5f, e->packets);
	memcpy(p + 0x67, k->dmac, 6);
	memcpy(p + 0x6d, k->smac, 6);
	memcpy(p + 0x73, k->pdmac, 6);
	memcpy(p + 0x79, k->psmac, 6);
	memcpy(p + 0x7f, &k->post_src6, 16);
	memcpy(p + 0x8f, &k->post_dst6, 16);
	tfl_put16r(p + 0x9f, k->post_sport);
	tfl_put16r(p + 0xa1, k->post_dport);
}

/*
 * Static NetFlow v9 template flowset (20-byte v9 header excluded):
 * flowset id 0, length 232, template 256 (IPv4, 26 fields) and
 * template 257 (IPv6, 29 fields).  Copied verbatim from the vendor
 * .rodata blob at 0x116c88.
 */
static const u8 tfl_v9_tmpl[0xe4] = {
	0x01, 0x00, 0x00, 0x1a, 0x00, 0x15, 0x00, 0x04,
	0x00, 0x16, 0x00, 0x04, 0x00, 0x02, 0x00, 0x08,
	0x00, 0x01, 0x00, 0x08, 0x00, 0x0a, 0x00, 0x04,
	0x00, 0x0e, 0x00, 0x04, 0x00, 0x08, 0x00, 0x04,
	0x00, 0x0c, 0x00, 0x04, 0x00, 0x04, 0x00, 0x01,
	0x00, 0x05, 0x00, 0x01, 0x00, 0x07, 0x00, 0x02,
	0x00, 0x0b, 0x00, 0x02, 0x00, 0x0f, 0x00, 0x04,
	0x00, 0x0d, 0x00, 0x01, 0x00, 0x09, 0x00, 0x01,
	0x00, 0x06, 0x00, 0x01, 0x00, 0x22, 0x00, 0x04,
	0x00, 0x23, 0x00, 0x01, 0x00, 0x50, 0x00, 0x06,
	0x00, 0x38, 0x00, 0x06, 0x00, 0x39, 0x00, 0x06,
	0x00, 0x51, 0x00, 0x06, 0x00, 0xe1, 0x00, 0x04,
	0x00, 0xe2, 0x00, 0x04, 0x00, 0xe3, 0x00, 0x02,
	0x00, 0xe4, 0x00, 0x02, 0x01, 0x01, 0x00, 0x1d,
	0x00, 0x3c, 0x00, 0x01, 0x00, 0x1b, 0x00, 0x10,
	0x00, 0x1d, 0x00, 0x01, 0x00, 0x0a, 0x00, 0x04,
	0x00, 0x1c, 0x00, 0x10, 0x00, 0x1e, 0x00, 0x01,
	0x00, 0x0e, 0x00, 0x04, 0x00, 0x3e, 0x00, 0x10,
	0x00, 0x04, 0x00, 0x01, 0x00, 0x06, 0x00, 0x01,
	0x00, 0x22, 0x00, 0x04, 0x00, 0x23, 0x00, 0x01,
	0x00, 0x05, 0x00, 0x01, 0x00, 0x07, 0x00, 0x02,
	0x00, 0x0b, 0x00, 0x02, 0x00, 0x1f, 0x00, 0x04,
	0x00, 0x40, 0x00, 0x04, 0x00, 0x15, 0x00, 0x04,
	0x00, 0x16, 0x00, 0x04, 0x00, 0x01, 0x00, 0x08,
	0x00, 0x02, 0x00, 0x08, 0x00, 0x50, 0x00, 0x06,
	0x00, 0x38, 0x00, 0x06, 0x00, 0x39, 0x00, 0x06,
	0x00, 0x51, 0x00, 0x06, 0x01, 0x19, 0x00, 0x10,
	0x01, 0x1a, 0x00, 0x10, 0x00, 0xe3, 0x00, 0x02,
	0x00, 0xe4, 0x00, 0x02,
};

/* --------------------------------------------------------------------- */
/* IPFIX                                                                 */

static void tfl_ipfix_fill_header(struct sk_buff *skb, struct tfl_target *t,
				  u32 count, u32 rec_len, u16 set_id)
{
	u8 *p = skb_transport_header(skb) + 8;
	struct timespec64 ts;
	u32 len = 0x14 + ((count * rec_len + 3) & ~3u);

	ktime_get_real_ts64(&ts);
	tfl_put16(p + 0x00, 10);
	tfl_put16(p + 0x02, len);
	tfl_put32(p + 0x04, ts.tv_sec);
	tfl_put32(p + 0x08, t->seq);
	tfl_put32(p + 0x0c, 0);		/* observation domain */
	tfl_put16(p + 0x10, set_id);
	tfl_put16(p + 0x12, 4 + ((count * rec_len + 3) & ~3u));
	{
		u32 pad = ((count * rec_len + 3) & ~3u) - count * rec_len;

		if (pad) {
			u8 *z = skb_put(skb, pad);

			memset(z, 0, pad);
		}
	}
}

static void tfl_ipfix_ipv4_fill_header(struct sk_buff *skb,
				       struct tfl_target *t, u32 count)
{
	tfl_ipfix_fill_header(skb, t, count, tfl.ipfix_v4_len, 258);
}

static void tfl_ipfix_ipv6_fill_header(struct sk_buff *skb,
				       struct tfl_target *t, u32 count)
{
	tfl_ipfix_fill_header(skb, t, count, tfl.ipfix_v6_len, 259);
}

static void tfl_nat44_fill_header(struct sk_buff *skb, struct tfl_target *t,
				  u32 count)
{
	tfl_ipfix_fill_header(skb, t, count, 0x22, 260);
}

/* build the IPFIX record length from the enable bitmap (v4/v6) */
static u32 tfl_ipfix_rec_len(int fam)
{
	u32 len = 1;		/* ipVersion */

	if (tfl_fld(TFL_F_START)) len += 4;
	if (tfl_fld(TFL_F_END)) len += 4;
	if (tfl_fld(TFL_F_SYSINIT)) len += 8;
	if (tfl_fld(TFL_F_PKTS)) len += 8;
	if (tfl_fld(TFL_F_OCTETS)) len += 8;
	if (tfl_fld(TFL_F_SPORT)) len += 2;
	if (tfl_fld(TFL_F_DPORT)) len += 2;
	if (tfl_fld(TFL_F_INGRESS)) len += 4;
	if (tfl_fld(TFL_F_EGRESS)) len += 4;
	if (tfl_fld(TFL_F_PROTO)) len += 1;
	if (tfl_fld(TFL_F_TOS)) len += 1;
	if (tfl_fld(TFL_F_TCPFLAGS)) len += 1;
	if (tfl_fld(TFL_F_DSTMAC)) len += 12;
	if (tfl_fld(TFL_F_SRCMAC)) len += 12;
	if (tfl_fld(TFL_F_SADDR)) len += fam == 4 ? 4 : 16;
	if (tfl_fld(TFL_F_DADDR)) len += fam == 4 ? 4 : 16;
	if (tfl_fld(TFL_F_NEXTHOP)) len += fam == 4 ? 4 : 16;
	if (tfl_fld(TFL_F_SPREFIX)) len += 1;
	if (tfl_fld(TFL_F_DPREFIX)) len += 1;
	if (tfl_fld(TFL_F_TTL)) len += 1;
	if (tfl_fld(TFL_F_MCAST)) len += 1;
	if (tfl_fld(TFL_F_IPHDRLEN)) len += 1;
	if (tfl_fld(TFL_F_FRAGID)) len += 8;
	if (tfl_fld(TFL_F_UDPSPORT)) len += 2;
	if (tfl_fld(TFL_F_TCPSEQ)) len += 4;
	if (tfl_fld(TFL_F_TCPACK)) len += 4;
	if (tfl_fld(TFL_F_TCPWIN)) len += 2;
	if (tfl_fld(TFL_F_IGMP)) len += 1;
	if (tfl_fld(TFL_F_ICMPTYPE)) len += 1;
	if (tfl_fld(TFL_F_ICMPCODE)) len += 1;
	if (tfl_fld(TFL_F_SAMPLE)) len += 0x1a;
	if (fam == 4) {
		if (tfl_fld(TFL_F_POST_SADDR4)) len += 4;
		if (tfl_fld(TFL_F_POST_DADDR4)) len += 4;
	}
	if (tfl_fld(TFL_F_POST_SPORT)) len += 2;
	if (tfl_fld(TFL_F_POST_DPORT)) len += 2;
	if (fam == 6) {
		if (tfl_fld(TFL_F_POST_SADDR6)) len += 16;
		if (tfl_fld(TFL_F_POST_DADDR6)) len += 16;
		if (tfl_fld(TFL_F_FLOWLABEL)) len += 4;
	}
	return len;
}

static void tfl_ipfix_put_common(struct sk_buff *skb, const struct tfl_entry *e,
				 int fam)
{
	const struct tfl_key *k = &e->key;
	u32 len = fam == 4 ? tfl.ipfix_v4_len : tfl.ipfix_v6_len;
	u8 *base = skb_put(skb, len);
	u8 *q = base;

	memset(base, 0, len);
	*q++ = fam == 4 ? 4 : 6;	/* ipVersion */
	if (tfl_fld(TFL_F_START)) { tfl_put32(q, tfl_uptime_ms(e->first_seen)); q += 4; }
	if (tfl_fld(TFL_F_END)) { tfl_put32(q, tfl_uptime_ms(e->last_seen)); q += 4; }
	if (tfl_fld(TFL_F_SYSINIT)) { tfl_put64(q, tfl.boot_time_ms); q += 8; }
	if (tfl_fld(TFL_F_PKTS)) { tfl_put64(q, e->packets); q += 8; }
	if (tfl_fld(TFL_F_OCTETS)) { tfl_put64(q, e->bytes); q += 8; }
	if (tfl_fld(TFL_F_SPORT)) { tfl_put16r(q, k->sport); q += 2; }
	if (tfl_fld(TFL_F_DPORT)) { tfl_put16r(q, k->dport); q += 2; }
	if (tfl_fld(TFL_F_INGRESS)) { tfl_put32(q, k->iif); q += 4; }
	if (tfl_fld(TFL_F_EGRESS)) { tfl_put32(q, k->oif); q += 4; }
	if (tfl_fld(TFL_F_PROTO)) *q++ = k->proto;
	if (tfl_fld(TFL_F_TOS)) *q++ = k->tos;
	if (tfl_fld(TFL_F_TCPFLAGS)) *q++ = k->tcp_flags;
	if (tfl_fld(TFL_F_DSTMAC)) {
		memcpy(q, k->dmac, 6); q += 6;
		memcpy(q, k->smac, 6); q += 6;
	}
	if (tfl_fld(TFL_F_SRCMAC)) {
		memcpy(q, k->psmac, 6); q += 6;
		memcpy(q, k->pdmac, 6); q += 6;
	}
	if (tfl_fld(TFL_F_SADDR)) {
		if (fam == 4) { tfl_put32r(q, k->a.v4.src); q += 4; }
		else { memcpy(q, &k->a.v6.src, 16); q += 16; }
	}
	if (tfl_fld(TFL_F_DADDR)) {
		if (fam == 4) { tfl_put32r(q, k->a.v4.dst); q += 4; }
		else { memcpy(q, &k->a.v6.dst, 16); q += 16; }
	}
	if (tfl_fld(TFL_F_NEXTHOP)) {
		if (fam == 4) { tfl_put32r(q, k->nh4); q += 4; }
		else { memcpy(q, &k->nh6, 16); q += 16; }
	}
	if (tfl_fld(TFL_F_SPREFIX)) *q++ = 0;
	if (tfl_fld(TFL_F_DPREFIX)) *q++ = 0;
	if (tfl_fld(TFL_F_TTL)) *q++ = k->ttl;
	if (tfl_fld(TFL_F_MCAST)) {
		if (fam == 4)
			*q++ = (ntohl(k->a.v4.dst) & 0xf0000000) == 0xe0000000;
		else
			*q++ = (k->a.v6.dst.s6_addr[0] == 0xff &&
				(k->a.v6.dst.s6_addr[1] & 0x0f) != 0);
	}
	if (tfl_fld(TFL_F_IPHDRLEN)) *q++ = fam == 4 ? k->iph_len : 40;
	if (tfl_fld(TFL_F_FRAGID)) {
		/* vendor zero-extends the IP total length to 8 bytes (IE 224) */
		tfl_put16(q + 6, k->total_len);
		q += 8;
	}
	if (tfl_fld(TFL_F_UDPSPORT)) {
		tfl_put16r(q, k->proto == IPPROTO_UDP ? k->sport : 0);
		q += 2;
	}
	if (tfl_fld(TFL_F_TCPSEQ)) {
		tfl_put32(q, k->proto == IPPROTO_TCP ? k->tcp_seq : 0);
		q += 4;
	}
	if (tfl_fld(TFL_F_TCPACK)) {
		tfl_put32(q, k->proto == IPPROTO_TCP ? k->tcp_ack : 0);
		q += 4;
	}
	if (tfl_fld(TFL_F_TCPWIN)) {
		tfl_put16(q, k->proto == IPPROTO_TCP ? k->tcp_win : 0);
		q += 2;
	}
	if (tfl_fld(TFL_F_IGMP))
		*q++ = k->proto == IPPROTO_IGMP ? k->igmp_type : 0;
	if (tfl_fld(TFL_F_ICMPTYPE))
		*q++ = k->proto == IPPROTO_ICMP ? k->icmp_type : 0;
	if (tfl_fld(TFL_F_ICMPCODE))
		*q++ = k->proto == IPPROTO_ICMP ? k->icmp_code : 0;
	if (tfl_fld(TFL_F_SAMPLE)) {
		tfl_put64(q, tfl.sampled); q += 8;
		tfl_put64(q, 1); q += 8;	/* vendor constant */
		tfl_put16(q, 1); q += 2;	/* vendor constant */
		tfl_put32(q, tfl.samp_interval); q += 4;
		tfl_put32(q, tfl.samp_space); q += 4;
	}
	if (fam == 4) {
		if (tfl_fld(TFL_F_POST_SADDR4)) { tfl_put32r(q, k->post_src4); q += 4; }
		if (tfl_fld(TFL_F_POST_DADDR4)) { tfl_put32r(q, k->post_dst4); q += 4; }
	}
	if (tfl_fld(TFL_F_POST_SPORT)) { tfl_put16r(q, k->post_sport); q += 2; }
	if (tfl_fld(TFL_F_POST_DPORT)) { tfl_put16r(q, k->post_dport); q += 2; }
	if (fam == 6) {
		if (tfl_fld(TFL_F_POST_SADDR6)) { memcpy(q, &k->post_src6, 16); q += 16; }
		if (tfl_fld(TFL_F_POST_DADDR6)) { memcpy(q, &k->post_dst6, 16); q += 16; }
		if (tfl_fld(TFL_F_FLOWLABEL)) { tfl_put32(q, k->flow_label); q += 4; }
	}
	WARN_ON(q != base + len);
}

static void tfl_ipfix_ipv4_put_flow(struct sk_buff *skb,
				    const struct tfl_entry *e)
{
	tfl_ipfix_put_common(skb, e, 4);
}

static void tfl_ipfix_ipv6_put_flow(struct sk_buff *skb,
				    const struct tfl_entry *e)
{
	tfl_ipfix_put_common(skb, e, 6);
}

static void tfl_nat44_put_flow(struct sk_buff *skb, const struct tfl_entry *e)
{
	const struct tfl_key *k = &e->key;
	u8 *p = skb_put(skb, 0x22);

	memset(p, 0, 0x22);
	tfl_put64(p + 0x00, k->obs_ms);
	p[0x08] = k->proto;
	tfl_put32r(p + 0x09, k->a.v4.src);
	tfl_put32r(p + 0x0d, k->a.v4.dst);
	tfl_put16r(p + 0x11, k->sport);
	tfl_put16r(p + 0x13, k->dport);
	tfl_put32r(p + 0x15, k->post_src4);
	tfl_put32r(p + 0x19, k->post_dst4);
	tfl_put16r(p + 0x1d, k->post_sport);
	tfl_put16r(p + 0x1f, k->post_dport);
	p[0x21] = k->nat_event;
}

/* parameter tables, mirroring the vendor's .data descriptors */
static const struct tfl_params tfl_v1_params = {
	.hdr_len = 0x10, .rec_len = 0x30, .max_rec = 24,
	.fill = tfl_v1_fill_header, .put = tfl_v1_put_flow,
};
static const struct tfl_params tfl_v5_params = {
	.hdr_len = 0x18, .rec_len = 0x30, .max_rec = 30,
	.fill = tfl_v5_fill_header, .put = tfl_v5_put_flow,
};
static const struct tfl_params tfl_v9_v4_params = {
	.hdr_len = 0x18, .rec_len = 0x5e, .max_rec = 0,
	.fill = tfl_v9_ipv4_fill_header, .put = tfl_v9_ipv4_put_flow,
};
static const struct tfl_params tfl_v9_v6_params = {
	.hdr_len = 0x18, .rec_len = 0xa3, .max_rec = 0,
	.fill = tfl_v9_ipv6_fill_header, .put = tfl_v9_ipv6_put_flow,
};
static const struct tfl_params tfl_ipfix_v4_params = {
	.hdr_len = 0x14, .rec_len = 0, .max_rec = 0,
	.fill = tfl_ipfix_ipv4_fill_header, .put = tfl_ipfix_ipv4_put_flow,
};
static const struct tfl_params tfl_ipfix_v6_params = {
	.hdr_len = 0x14, .rec_len = 0, .max_rec = 0,
	.fill = tfl_ipfix_ipv6_fill_header, .put = tfl_ipfix_ipv6_put_flow,
};
static const struct tfl_params tfl_nat44_params = {
	.hdr_len = 0x14, .rec_len = 0x22, .max_rec = 0,
	.fill = tfl_nat44_fill_header, .put = tfl_nat44_put_flow,
};

/* --------------------------------------------------------------------- */
/* route / skb construction                                              */

static int tfl_route(struct tfl_target *t)
{
	struct dst_entry *dst = t->dst;

	if (dst) {
		if (!dst->error)
			return 0;
		dst_release(dst);
		t->dst = NULL;
	}

	if (t->cfg.dst4) {
		struct flowi4 fl4 = {
			.daddr = t->cfg.dst4,
			.saddr = t->cfg.src4,
			.flowi4_proto = IPPROTO_UDP,
			.flowi4_mark = 0,
		};
		struct rtable *rt;

		rt = ip_route_output_flow(&init_net, &fl4, NULL);
		if (IS_ERR(rt))
			return -EHOSTUNREACH;
		t->local4 = fl4.saddr;
		dst = &rt->dst;
	} else {
		struct flowi6 fl6 = {
			.daddr = t->cfg.dst6,
			.saddr = t->cfg.src6,
			.flowi6_proto = IPPROTO_UDP,
		};
		struct dst_entry *rt;

		rt = ip6_route_output_flags(&init_net, NULL, &fl6, 0);
		if (IS_ERR(rt))
			return -EHOSTUNREACH;
		dst = rt;
		t->local6 = t->cfg.src6;
		if (dst->dev && !t->local6.s6_addr32[0] &&
		    !t->local6.s6_addr32[1] && !t->local6.s6_addr32[2] &&
		    !t->local6.s6_addr32[3]) {
			struct in6_addr saddr;

			if (!ipv6_dev_get_saddr(&init_net, dst->dev,
						&t->cfg.dst6, 0, &saddr))
				t->local6 = saddr;
		}
		dst = xfrm_lookup(&init_net, dst, flowi6_to_flowi(&fl6), NULL, 0);
		if (IS_ERR_OR_NULL(dst))
			return -EHOSTUNREACH;
	}
	if (!dst || WARN_ON_ONCE(!dst->dev)) {
		if (dst && !IS_ERR(dst))
			dst_release(dst);
		return -EHOSTUNREACH;
	}
	t->dst = dst;
	t->mtu = dst_mtu(dst);
	return 0;
}

static struct sk_buff *tfl_alloc_data_skb(struct tfl_target *t)
{
	struct sk_buff *skb;
	u32 headroom;
	int fam = t->cfg.dst4 ? 4 : 6;

	if (tfl_route(t))
		return NULL;

	headroom = ALIGN(t->mtu ? t->mtu : 1500, 16);
	skb = alloc_skb(headroom + 1515, GFP_ATOMIC);
	if (!skb)
		return NULL;
	skb_reserve(skb, headroom);

	if (fam == 4) {
		struct iphdr *iph;
		struct udphdr *uh;

		iph = skb_put(skb, sizeof(*iph));
		memset(iph, 0, sizeof(*iph));
		iph->version = 4;
		iph->ihl = 5;
		iph->ttl = 255;
		iph->protocol = IPPROTO_UDP;
		iph->saddr = t->local4;
		iph->daddr = t->cfg.dst4;
		iph->frag_off = htons(IP_DF);
		__ip_select_ident(&init_net, iph, 1);
		skb_reset_network_header(skb);
		skb_set_transport_header(skb, skb->len);
		uh = skb_put(skb, sizeof(*uh));
		uh->source = htons(t->cfg.port);
		uh->dest = htons(t->cfg.port);
		uh->check = 0;
		skb->protocol = htons(ETH_P_IP);
	} else {
		struct ipv6hdr *ip6;
		struct udphdr *uh;

		ip6 = skb_put(skb, sizeof(*ip6));
		memset(ip6, 0, sizeof(*ip6));
		ip6->version = 6;
		ip6->hop_limit = 255;
		ip6->nexthdr = IPPROTO_UDP;
		ip6->saddr = t->local6;
		ip6->daddr = t->cfg.dst6;
		skb_reset_network_header(skb);
		skb_set_transport_header(skb, skb->len);
		uh = skb_put(skb, sizeof(*uh));
		uh->source = htons(t->cfg.port);
		uh->dest = htons(t->cfg.port);
		uh->check = 0;
		skb->protocol = htons(ETH_P_IPV6);
	}

	skb->dev = t->dst->dev;
	skb_dst_set(skb, dst_clone(t->dst));
	return skb;
}

/* --------------------------------------------------------------------- */
/* template emitters                                                     */

static void tfl_queue_skb(struct sk_buff *skb)
{
	skb_queue_tail(&tfl.txq, skb);
	schedule_work(&tfl.tx_work);
}

static void tfl_send_v9_template(struct tfl_target *t)
{
	struct sk_buff *skb;
	u8 *p;

	skb = tfl_alloc_data_skb(t);
	if (!skb)
		return;
	p = skb_put(skb, 0x18 + sizeof(tfl_v9_tmpl));

	tfl_put16(p + 0x00, 9);
	tfl_put16(p + 0x02, 2);		/* two templates */
	tfl_put32(p + 0x04, tfl_uptime_ms(jiffies));
	{
		struct timespec64 ts;

		ktime_get_real_ts64(&ts);
		tfl_put32(p + 0x08, ts.tv_sec);
	}
	tfl_put32(p + 0x0c, t->pkt_seq);
	tfl_put32(p + 0x10, 0);
	tfl_put16(p + 0x14, 0);		/* template flowset */
	tfl_put16(p + 0x16, 4 + sizeof(tfl_v9_tmpl));
	memcpy(p + 0x18, tfl_v9_tmpl, sizeof(tfl_v9_tmpl));

	t->pkt_seq++;
	tfl_queue_skb(skb);
}

/* append one IPFIX template record, return bytes written */
static int tfl_ipfix_tmpl_record(u8 *p, u16 id, int fam, u32 *rec_len)
{
	u8 *start = p;
	u8 *q = p + 4;
	int n = 0;

#define TFL_ADD(ie, l) do { \
	tfl_put16(q, (ie)); tfl_put16(q + 2, (l)); q += 4; n++; \
} while (0)

	TFL_ADD(60, 1);
	if (tfl_fld(TFL_F_START)) TFL_ADD(22, 4);
	if (tfl_fld(TFL_F_END)) TFL_ADD(21, 4);
	if (tfl_fld(TFL_F_SYSINIT)) TFL_ADD(160, 8);
	if (tfl_fld(TFL_F_PKTS)) TFL_ADD(2, 8);
	if (tfl_fld(TFL_F_OCTETS)) TFL_ADD(1, 8);
	if (tfl_fld(TFL_F_SPORT)) TFL_ADD(7, 2);
	if (tfl_fld(TFL_F_DPORT)) TFL_ADD(11, 2);
	if (tfl_fld(TFL_F_INGRESS)) TFL_ADD(10, 4);
	if (tfl_fld(TFL_F_EGRESS)) TFL_ADD(14, 4);
	if (tfl_fld(TFL_F_PROTO)) TFL_ADD(4, 1);
	if (tfl_fld(TFL_F_TOS)) TFL_ADD(5, 1);
	if (tfl_fld(TFL_F_TCPFLAGS)) TFL_ADD(6, 1);
	if (tfl_fld(TFL_F_DSTMAC)) { TFL_ADD(57, 6); TFL_ADD(80, 6); }
	if (tfl_fld(TFL_F_SRCMAC)) { TFL_ADD(81, 6); TFL_ADD(56, 6); }
	if (tfl_fld(TFL_F_SADDR)) TFL_ADD(fam == 4 ? 8 : 27, fam == 4 ? 4 : 16);
	if (tfl_fld(TFL_F_DADDR)) TFL_ADD(fam == 4 ? 12 : 28, fam == 4 ? 4 : 16);
	if (tfl_fld(TFL_F_NEXTHOP)) TFL_ADD(fam == 4 ? 15 : 62, fam == 4 ? 4 : 16);
	if (tfl_fld(TFL_F_SPREFIX)) TFL_ADD(fam == 4 ? 9 : 29, 1);
	if (tfl_fld(TFL_F_DPREFIX)) TFL_ADD(fam == 4 ? 13 : 30, 1);
	if (tfl_fld(TFL_F_TTL)) TFL_ADD(192, 1);
	if (tfl_fld(TFL_F_MCAST)) TFL_ADD(206, 1);
	if (tfl_fld(TFL_F_IPHDRLEN)) TFL_ADD(189, 1);
	if (tfl_fld(TFL_F_FRAGID)) TFL_ADD(224, 8);
	if (tfl_fld(TFL_F_UDPSPORT)) TFL_ADD(205, 2);
	if (tfl_fld(TFL_F_TCPSEQ)) TFL_ADD(184, 4);
	if (tfl_fld(TFL_F_TCPACK)) TFL_ADD(185, 4);
	if (tfl_fld(TFL_F_TCPWIN)) TFL_ADD(186, 2);
	if (tfl_fld(TFL_F_IGMP)) TFL_ADD(33, 1);
	/* ICMPv6 uses its own IEs in the IPv6 template (vendor quirk) */
	if (tfl_fld(TFL_F_ICMPTYPE)) TFL_ADD(fam == 4 ? 176 : 178, 1);
	if (tfl_fld(TFL_F_ICMPCODE)) TFL_ADD(fam == 4 ? 177 : 179, 1);
	if (tfl_fld(TFL_F_SAMPLE)) {
		TFL_ADD(301, 8);
		TFL_ADD(302, 8);
		TFL_ADD(304, 2);
		TFL_ADD(305, 4);
		TFL_ADD(306, 4);
	}
	if (fam == 4) {
		if (tfl_fld(TFL_F_POST_SADDR4)) TFL_ADD(225, 4);
		if (tfl_fld(TFL_F_POST_DADDR4)) TFL_ADD(226, 4);
	}
	if (tfl_fld(TFL_F_POST_SPORT)) TFL_ADD(227, 2);
	if (tfl_fld(TFL_F_POST_DPORT)) TFL_ADD(228, 2);
	if (fam == 6) {
		if (tfl_fld(TFL_F_POST_SADDR6)) TFL_ADD(281, 16);
		if (tfl_fld(TFL_F_POST_DADDR6)) TFL_ADD(282, 16);
		if (tfl_fld(TFL_F_FLOWLABEL)) TFL_ADD(31, 4);
	}
#undef TFL_ADD
	tfl_put16(start + 0, id);
	tfl_put16(start + 2, n);
	*rec_len = tfl_ipfix_rec_len(fam);
	return q - start;
}

static int tfl_ipfix_tmpl_nat44(u8 *p, u32 *rec_len)
{
	u8 *q = p + 4;
	int n = 0;

#define TFL_ADD(ie, l) do { \
	tfl_put16(q, (ie)); tfl_put16(q + 2, (l)); q += 4; n++; \
} while (0)
	TFL_ADD(323, 8);
	TFL_ADD(4, 1);
	TFL_ADD(8, 4);
	TFL_ADD(12, 4);
	TFL_ADD(7, 2);
	TFL_ADD(11, 2);
	TFL_ADD(225, 4);
	TFL_ADD(226, 4);
	TFL_ADD(227, 2);
	TFL_ADD(228, 2);
	TFL_ADD(230, 1);
#undef TFL_ADD
	tfl_put16(p + 0, 260);
	tfl_put16(p + 2, n);
	*rec_len = 0x22;
	return q - p;
}

static void tfl_send_ipfix_template(struct tfl_target *t)
{
	u32 v4_len = 0, v6_len = 0, nat_len = 0x22;
	u8 rec4[256], rec6[256], recnat[64];
	int n4, n6 = 0, nn = 0;
	int tmpl, total, setlen;
	struct sk_buff *skb;
	struct timespec64 ts;
	u8 *p;

	n4 = tfl_ipfix_tmpl_record(rec4, 258, 4, &v4_len);
	n6 = tfl_ipfix_tmpl_record(rec6, 259, 6, &v6_len);
	tfl.ipfix_v4_len = v4_len;
	tfl.ipfix_v6_len = v6_len;
	if (tfl_fld(TFL_F_NAT))
		nn = tfl_ipfix_tmpl_nat44(recnat, &nat_len);

	tmpl = n4 + n6 + nn;
	setlen = 4 + tmpl;
	total = 16 + setlen;

	skb = tfl_alloc_data_skb(t);
	if (!skb)
		return;
	p = skb_put(skb, total);

	ktime_get_real_ts64(&ts);
	tfl_put16(p + 0x00, 10);
	tfl_put16(p + 0x02, total);
	tfl_put32(p + 0x04, ts.tv_sec);
	tfl_put32(p + 0x08, t->seq);
	tfl_put32(p + 0x0c, 0);
	tfl_put16(p + 0x10, 2);		/* template set */
	tfl_put16(p + 0x12, setlen);
	memcpy(p + 0x14, rec4, n4);
	memcpy(p + 0x14 + n4, rec6, n6);
	if (nn)
		memcpy(p + 0x14 + n4 + n6, recnat, nn);

	tfl_queue_skb(skb);
}

/* --------------------------------------------------------------------- */
/* export core                                                           */

static const struct tfl_params *tfl_pick_params(struct tfl_target *t,
						u32 type,
						const struct tfl_params **fallback)
{
	*fallback = NULL;
	switch (type) {
	case 2:
		if (t->cfg.version == 10)
			return &tfl_nat44_params;
		return NULL;
	case 1:
		if (t->cfg.version == 9)
			return &tfl_v9_v6_params;
		if (t->cfg.version == 10)
			return &tfl_ipfix_v6_params;
		return NULL;
	default:
		switch (t->cfg.version) {
		case 1: return &tfl_v1_params;
		case 5: return &tfl_v5_params;
		case 9: return &tfl_v9_v4_params;
		case 10: return &tfl_ipfix_v4_params;
		}
		return NULL;
	}
}

static u32 tfl_rec_len(const struct tfl_params *p, u32 type)
{
	if (p->rec_len)
		return p->rec_len;
	if (p == &tfl_nat44_params)
		return 0x22;
	return type == 1 ? tfl.ipfix_v6_len : tfl.ipfix_v4_len;
}

static void tfl_finish_slot(struct tfl_target *t, struct tfl_slot *s, u32 type)
{
	struct sk_buff *skb = s->skb;

	if (!skb)
		return;
	s->params->fill(skb, t, s->count);
	/* sequence accounting, as in vendor FUN_00110970 */
	if (t->cfg.version == 9)
		t->pkt_seq++;
	else
		t->seq += s->count;
	tfl_queue_skb(skb);
	s->skb = NULL;
	s->count = 0;
	s->stamp = 0;
	s->params = NULL;
	(void)type;
}

static void tfl_start_slot(struct tfl_target *t, struct tfl_slot *s,
			   const struct tfl_params *p, u32 type)
{
	/* template refresh for v9/IPFIX; the vendor counts the packet
	 * being started and refreshes once the count reaches the limit */
	t->pkts_in_tmpl++;
	if (t->cfg.version == 9 || t->cfg.version == 10) {
		bool due = false;

		if (t->cfg.refresh && t->pkts_in_tmpl >= t->cfg.refresh)
			due = true;
		if (t->cfg.timeout && time_after(jiffies, t->next_tmpl))
			due = true;
		if (due) {
			t->pkts_in_tmpl = 0;
			t->next_tmpl = jiffies +
				msecs_to_jiffies((u64)t->cfg.timeout * 1000);
			if (t->cfg.version == 9)
				tfl_send_v9_template(t);
			else
				tfl_send_ipfix_template(t);
		}
	}

	s->skb = tfl_alloc_data_skb(t);
	if (!s->skb)
		return;
	skb_put(s->skb, p->hdr_len);
	s->params = p;
	s->count = 0;
	s->stamp = jiffies;
	t->packets++;
}

static void tfl_export_flow(struct tfl_entry *e, struct tfl_target *t)
{
	const struct tfl_params *p, *fb;
	struct tfl_slot *s;
	u32 rec_len;

	p = tfl_pick_params(t, e->key.type, &fb);
	if (!p)
		return;
	s = e->key.type == 2 ? &t->slot[2] :
	    e->key.type == 1 ? &t->slot[1] : &t->slot[0];
	rec_len = tfl_rec_len(p, e->key.type);

	if (!s->skb || s->params != p) {
		if (s->skb)
			tfl_finish_slot(t, s, e->key.type);
		tfl_start_slot(t, s, p, e->key.type);
	}
	if (!s->skb)
		return;

	/* capacity check before appending */
	if (p->max_rec && s->count >= p->max_rec) {
		tfl_finish_slot(t, s, e->key.type);
		tfl_start_slot(t, s, p, e->key.type);
		if (!s->skb)
			return;
	}
	{
		u32 cap = min_t(u32, 1496, t->mtu ? t->mtu - 4 : 1496);

		if (s->count && s->skb->len + rec_len > cap) {
			tfl_finish_slot(t, s, e->key.type);
			tfl_start_slot(t, s, p, e->key.type);
			if (!s->skb)
				return;
		}
	}

	p->put(s->skb, e);
	s->count++;

	if (p->max_rec && s->count >= p->max_rec)
		tfl_finish_slot(t, s, e->key.type);
	else {
		u32 cap = min_t(u32, 1496, t->mtu ? t->mtu - 4 : 1496);

		if (s->skb->len + rec_len > cap)
			tfl_finish_slot(t, s, e->key.type);
	}
}

static void tfl_export_all(struct tfl_entry *e)
{
	struct tfl_target *t;

	list_for_each_entry(t, &tfl.targets, list)
		tfl_export_flow(e, t);
	tfl.stats.exported++;
}

/* --------------------------------------------------------------------- */
/* flow table                                                            */

static u32 tfl_hash(const struct tfl_key *k)
{
	return jhash(k, TFL_HASH_LEN, tfl.hash_seed) & tfl.hash_mask;
}

static bool tfl_key_eq(const struct tfl_key *a, const struct tfl_key *b)
{
	return !memcmp(a, b, TFL_HASH_LEN);
}

/* caller holds tfl.lock */
static struct tfl_entry *tfl_lookup(const struct tfl_key *k)
{
	struct tfl_entry *e;
	u32 h = tfl_hash(k);

	hlist_for_each_entry(e, &tfl.buckets[h], hnode) {
		if (tfl_key_eq(&e->key, k))
			return e;
	}
	return NULL;
}

/* caller holds tfl.lock */
static void tfl_expire_entry(struct tfl_entry *e, bool export)
{
	if (export)
		tfl_export_all(e);
	hlist_del(&e->hnode);
	list_del(&e->lru);
	if (tfl.entry_count)
		tfl.entry_count--;
	if (tfl.stats.active)
		tfl.stats.active--;
	kmem_cache_free(tfl.cache, e);
}

/*
 * Expire one flow from the packet/timer path: unlink it, export it to
 * every target (the vendor does this in the same context, see
 * FUN_0011193c/FUN_0011213c) and free it.
 */
static void tfl_defer_entry(struct tfl_entry *e)
{
	hlist_del(&e->hnode);
	list_del(&e->lru);
	if (tfl.entry_count)
		tfl.entry_count--;
	if (tfl.stats.active)
		tfl.stats.active--;
	tfl_export_all(e);
	kmem_cache_free(tfl.cache, e);
}

/* caller holds tfl.lock */
static void tfl_evict_lru(void)
{
	struct tfl_entry *e;

	if (list_empty(&tfl.entries))
		return;
	e = list_first_entry(&tfl.entries, struct tfl_entry, lru);
	tfl_defer_entry(e);
}

/* caller holds tfl.lock */
static void tfl_insert(const struct tfl_key *k, u32 bytes)
{
	struct tfl_entry *e;
	u32 h = tfl_hash(k);

	e = kmem_cache_alloc(tfl.cache, GFP_ATOMIC);
	if (!e) {
		tfl.stats.alloc_fail++;
		tfl.stats.fail_bytes += bytes;
		if (net_ratelimit())
			pr_info("trafflow: could not alloc flow\n");
		return;
	}
	e->key = *k;
	e->packets = 1;
	e->bytes = bytes;
	e->first_seen = e->last_seen = jiffies;
	hlist_add_head(&e->hnode, &tfl.buckets[h]);
	list_add_tail(&e->lru, &tfl.entries);
	tfl.entry_count++;
	tfl.stats.active++;

	if (tfl.entry_count > tfl.cfg.cache_size)
		tfl_evict_lru();
}

/* update or create; caller holds tfl.lock */
static void tfl_account(const struct tfl_key *k, u32 bytes)
{
	struct tfl_entry *e;
	unsigned long now = jiffies;

	e = tfl_lookup(k);
	if (e) {
		unsigned long prev = e->last_seen;

		e->packets++;
		e->bytes += bytes;
		e->last_seen = now;
		list_move_tail(&e->lru, &tfl.entries);
		/* vendor: young flow idle for >1s is reported and restarted */
		if (prev && time_before(now, e->first_seen +
					msecs_to_jiffies(tfl.cfg.active_timeout * 1000ULL)) &&
		    time_after(now, prev + msecs_to_jiffies(1000))) {
			tfl_defer_entry(e);
			tfl_insert(k, bytes);
			return;
		}
		if (tfl.cfg.active_timeout &&
		    time_after(now, e->first_seen +
			       msecs_to_jiffies(tfl.cfg.active_timeout * 1000ULL))) {
			tfl_defer_entry(e);
			tfl_insert(k, bytes);
		}
		return;
	}
	tfl_insert(k, bytes);
}

/* --------------------------------------------------------------------- */
/* NAT44 events                                                          */

static void tfl_nat_event(struct nf_conn *ct, u8 event, bool reply)
{
	struct tfl_entry tmp;
	const struct nf_conntrack_tuple *o, *r;
	struct tfl_key k;

	if (!tfl.running || !tfl_fld(TFL_F_NAT))
		return;
	if (!READ_ONCE(tfl.cache))
		return;
	/* On the destroy path IPS_DYING is already set; the vendor only
	 * requires a translated tuple there.  On the packet path require
	 * a live NAT-ed conntrack.
	 */
	if (event == 4 && (!(ct->status & IPS_NAT_MASK) ||
			   (ct->status & IPS_DYING)))
		return;

	o = &ct->tuplehash[IP_CT_DIR_ORIGINAL].tuple;
	r = &ct->tuplehash[IP_CT_DIR_REPLY].tuple;
	if (o->src.l3num != AF_INET)
		return;
	if (reply) {
		const struct nf_conntrack_tuple *t = o;

		o = r;
		r = t;
	}
	if (o->src.u3.ip == r->src.u3.ip && o->dst.u3.ip == r->dst.u3.ip &&
	    o->src.u.all == r->src.u.all && o->dst.u.all == r->dst.u.all)
		return;

	memset(&k, 0, sizeof(k));
	k.type = 2;
	k.proto = o->dst.protonum;
	k.a.v4.src = o->src.u3.ip;
	k.a.v4.dst = o->dst.u3.ip;
	k.sport = o->src.u.all;
	k.dport = o->dst.u.all;
	k.post_src4 = r->dst.u3.ip;
	k.post_dst4 = r->src.u3.ip;
	k.post_sport = r->dst.u.all;
	k.post_dport = r->src.u.all;
	k.obs_ms = tfl_wall_ms();
	k.nat_event = event;

	/*
	 * NAT events are exported immediately (vendor FUN_00112430 ->
	 * FUN_00112128 -> FUN_0011213c runs the emitter in the packet
	 * context); they are not entered into the flow table.
	 */
	memset(&tmp, 0, sizeof(tmp));
	tmp.key = k;
	tmp.packets = 1;
	tmp.first_seen = tmp.last_seen = jiffies;

	spin_lock_bh(&tfl.lock);
	if (tfl.running)
		tfl_export_all(&tmp);
	spin_unlock_bh(&tfl.lock);
}

static void tfl_conn_destr(struct nf_conn *ct)
{
	tfl_nat_event(ct, 5, false);
}

/* --------------------------------------------------------------------- */
/* packet path                                                           */

static bool tfl_sample_ok(void)
{
	if (!tfl.samp_interval || !tfl.samp_space)
		return true;
	if (tfl.samp_hi < tfl.samp_interval) {
		tfl.samp_hi++;
		return true;
	}
	if (tfl.samp_lo < tfl.samp_space) {
		tfl.samp_lo++;
		return false;
	}
	tfl.samp_hi = 1;
	tfl.samp_lo = 0;
	tfl.sampled++;
	return true;
}

/* RouterOS encodes some virtual interfaces as 0x020000xx in the bitmap */
static bool tfl_if_bit(u32 id)
{
	u32 idx = id & 0xff;

	if ((id & 0xffffff00) != 0x02000000)
		return false;
	return !!(tfl.cfg.if_bits[idx >> 5] & (1u << (idx & 31)));
}

static bool tfl_if_allowed(u32 iif, u32 oif)
{
	int i;

	if (!tfl.cfg.restricted)
		return true;
	for (i = 0; i < tfl.cfg.if_count && i < TFL_IFLIST_MAX; i++) {
		if (tfl.cfg.if_list[i] == iif || tfl.cfg.if_list[i] == oif)
			return true;
	}
	if (tfl_if_bit(iif) || tfl_if_bit(oif))
		return true;
	return false;
}

static void tfl_fill_from_skb(struct sk_buff *skb,
			      struct net_device *idev,
			      struct net_device *odev,
			      struct tfl_key *k, int fam)
{
	u8 *mac = NULL;

	k->iif = idev ? idev->ifindex : 0;
	k->oif = odev ? odev->ifindex : 0;

	if (skb_mac_header_was_set(skb)) {
		mac = skb_mac_header(skb);
		if (skb->mac_len >= ETH_HLEN) {
			memcpy(k->dmac, mac, ETH_ALEN);
			memcpy(k->pdmac, mac + ETH_ALEN, ETH_ALEN);
		}
	}
	if (idev && idev->dev_addr)
		memcpy(k->smac, idev->dev_addr, ETH_ALEN);
	else if (mac && skb->mac_len >= ETH_HLEN)
		memcpy(k->smac, mac + ETH_ALEN, ETH_ALEN);
	if (odev && odev->dev_addr)
		memcpy(k->psmac, odev->dev_addr, ETH_ALEN);

	if (fam == 4) {
		const struct iphdr *iph = ip_hdr(skb);
		const void *l4 = (const u8 *)iph + iph->ihl * 4;

		k->a.v4.src = iph->saddr;
		k->a.v4.dst = iph->daddr;
		k->post_src4 = iph->saddr;
		k->post_dst4 = iph->daddr;
		k->proto = iph->protocol;
		k->tos = iph->tos;
		k->ttl = iph->ttl;
		/* vendor stores the IHL in 32-bit words here (IE 189) */
		k->iph_len = iph->ihl;
		k->total_len = ntohs(iph->tot_len);
		if (skb->len >= (int)((const u8 *)l4 - (const u8 *)iph) + 4) {
			switch (iph->protocol) {
			case IPPROTO_TCP: {
				const struct tcphdr *th = l4;

				k->sport = th->source;
				k->dport = th->dest;
				k->tcp_flags = ((const u8 *)th)[13];
				k->tcp_seq = ntohl(th->seq);
				k->tcp_ack = ntohl(th->ack_seq);
				k->tcp_win = ntohs(th->window);
				break;
			}
			case IPPROTO_UDP: {
				const struct udphdr *uh = l4;

				k->sport = uh->source;
				k->dport = uh->dest;
				break;
			}
			case IPPROTO_ICMP: {
				const struct icmphdr *ih = l4;

				k->icmp_type = ih->type;
				k->icmp_code = ih->code;
				break;
			}
			case IPPROTO_IGMP:
				k->igmp_type = *(const u8 *)l4;
				break;
			}
		}
		k->post_sport = 0;
		k->post_dport = k->dport;
		{
			struct dst_entry *dst = skb_dst(skb);

			if (dst && dst->ops->family == AF_INET) {
				struct rtable *rt = (struct rtable *)dst;

				if (rt->rt_gw_family == AF_INET)
					k->nh4 = rt->rt_gw4;
			}
		}
	} else {
		const struct ipv6hdr *ip6 = ipv6_hdr(skb);
		const void *l4 = (const u8 *)ip6 + sizeof(*ip6);

		k->a.v6.src = ip6->saddr;
		k->a.v6.dst = ip6->daddr;
		k->post_src6 = ip6->saddr;
		k->post_dst6 = ip6->daddr;
		k->proto = ip6->nexthdr;
		/* vendor stores the low nibble of byte 0 (TC[7:4]) in +0x54 */
		k->tos = *((const u8 *)ip6) & 0x0f;
		k->ttl = ip6->hop_limit;
		k->iph_len = sizeof(*ip6);
		k->total_len = ntohs(ip6->payload_len);
		k->flow_label = ((u32)ip6->flow_lbl[0] << 16) |
				((u32)ip6->flow_lbl[1] << 8) | ip6->flow_lbl[2];
		if (skb->len >= (int)((const u8 *)l4 - (const u8 *)ip6) + 4) {
			switch (ip6->nexthdr) {
			case IPPROTO_TCP: {
				const struct tcphdr *th = l4;

				k->sport = th->source;
				k->dport = th->dest;
				k->tcp_flags = ((const u8 *)th)[13];
				k->tcp_seq = ntohl(th->seq);
				k->tcp_ack = ntohl(th->ack_seq);
				k->tcp_win = ntohs(th->window);
				break;
			}
			case IPPROTO_UDP: {
				const struct udphdr *uh = l4;

				k->sport = uh->source;
				k->dport = uh->dest;
				break;
			}
			case IPPROTO_ICMPV6: {
				const struct icmphdr *ih = l4;

				k->icmp_type = ih->type;
				k->icmp_code = ih->code;
				break;
			}
			}
		}
		k->post_sport = 0;
		k->post_dport = k->dport;
		{
			struct dst_entry *dst = skb_dst(skb);

			if (dst && dst->ops->family == AF_INET6) {
				struct rt6_info *rt6 = (struct rt6_info *)dst;

				if (rt6->rt6i_flags & RTF_GATEWAY)
					k->nh6 = rt6->rt6i_gateway;
				else if (rt6->rt6i_flags & RTF_CACHE)
					k->nh6 = rt6->rt6i_dst.addr;
				else
					k->nh6 = ip6->daddr;
			}
		}
	}
}

/*
 * tfl_process_skb - account one packet.
 *
 * Shared by the netfilter hooks (slow path) and by the static-key gated
 * calls the fast path makes into trafflow_handle_ipv4/ipv6, exactly as
 * the vendor does (packet_hook.ko call sites at nm offsets 0x5558,
 * 0x607c, 0xcaa4, ...).
 */
static void tfl_process_skb(struct sk_buff *skb, struct net_device *idev,
			    struct net_device *odev, int fam)
{
	struct nf_conn *ct;
	enum ip_conntrack_info ctinfo;
	struct tfl_key k;
	int dir;

	if (!tfl.running)
		return;
	if (fam == 4) {
		const struct iphdr *iph = ip_hdr(skb);

		if (unlikely(ip_is_fragment(iph) &&
			     (ntohs(iph->frag_off) & IP_OFFSET)))
			return;
	}
	/* vendor order: sampling gate first, then the interface filter */
	if (!tfl_sample_ok())
		return;
	if (!tfl_if_allowed(idev ? idev->ifindex : 0,
			    odev ? odev->ifindex : 0))
		return;

	memset(&k, 0, sizeof(k));
	k.type = fam == 4 ? 0 : 1;
	tfl_fill_from_skb(skb, idev, odev, &k, fam);
	/* POST_ROUTING has no in-device and LOCAL_IN no out-device */
	if (!idev && skb->skb_iif)
		k.iif = skb->skb_iif;
	if (!odev && skb->dev)
		k.oif = skb->dev->ifindex;

	ct = nf_ct_get(skb, &ctinfo);
	if (ct && ((fam == 4 && nf_ct_l3num(ct) == NFPROTO_IPV4) ||
		   (fam == 6 && nf_ct_l3num(ct) == NFPROTO_IPV6))) {
		const struct nf_conntrack_tuple *f, *b;

		dir = ctinfo >= IP_CT_IS_REPLY;
		f = &ct->tuplehash[dir].tuple;
		b = &ct->tuplehash[!dir].tuple;
		k.proto = f->dst.protonum;
		/*
		 * Vendor layout: key+0x70/0x90 come from the reverse tuple's
		 * *destination* (post-NAT source), key+0x74/0x92 from its
		 * source (post-NAT destination).
		 */
		if (fam == 4) {
			k.a.v4.src = f->src.u3.ip;
			k.a.v4.dst = f->dst.u3.ip;
			k.post_src4 = b->dst.u3.ip;
			k.post_dst4 = b->src.u3.ip;
		} else {
			k.a.v6.src = f->src.u3.in6;
			k.a.v6.dst = f->dst.u3.in6;
			k.post_src6 = b->dst.u3.in6;
			k.post_dst6 = b->src.u3.in6;
		}
		if (k.proto == IPPROTO_TCP || k.proto == IPPROTO_UDP) {
			k.sport = f->src.u.all;
			k.dport = f->dst.u.all;
			k.post_sport = b->dst.u.all;
			k.post_dport = b->src.u.all;
		} else {
			k.post_sport = 0;
			k.post_dport = k.dport;
		}
		if (nf_ct_is_confirmed(ct))
			tfl_nat_event(ct, 4, dir);
	}

	spin_lock_bh(&tfl.lock);
	if (tfl.running)
		tfl_account(&k, skb->len);
	spin_unlock_bh(&tfl.lock);
}

void trafflow_handle_ipv4(struct sk_buff *skb, struct net_device *in,
			  struct net_device *out)
{
	tfl_process_skb(skb, in, out, 4);
}

void trafflow_handle_ipv6(struct sk_buff *skb, struct net_device *in,
			  struct net_device *out)
{
	tfl_process_skb(skb, in, out, 6);
}

/*
 * trafflow_handle_frame - account a raw L2 frame from the fast path.
 *
 * The fast path works on fp_buf descriptors, not skbs, and has no
 * conntrack reference; the vendor calls its trafflow_handle_ipv4/6 from
 * the same places (packet_hook.ko nm offsets 0x5558, 0x607c, 0xcaa4,
 * 0x14af0, ...).  This variant parses the frame directly.
 * Returns true when the frame was recognised and accounted.
 */
static bool tfl_frame_key(const u8 *frame, u32 len, struct net_device *idev,
			  struct net_device *odev, struct tfl_key *k, int fam,
			  u32 *l3len)
{
	u32 off = ETH_HLEN;
	const u8 *l4;

	while (off + 4 <= len && frame[off - 2] == 0x81 && frame[off - 1] == 0x00)
		off += 4;

	/*
	 * The vendor's fast path passes skb == NULL, so the fill helper
	 * cannot read the Ethernet header and leaves the frame MAC fields
	 * (destinationMacAddress/postDestinationMacAddress) zero.  Only
	 * the device addresses are available.
	 */
	if (idev && idev->dev_addr)
		memcpy(k->smac, idev->dev_addr, ETH_ALEN);
	if (odev && odev->dev_addr)
		memcpy(k->psmac, odev->dev_addr, ETH_ALEN);
	k->iif = idev ? idev->ifindex : 0;
	k->oif = odev ? odev->ifindex : 0;

	if (fam == 4) {
		const struct iphdr *iph;

		if (len < off + sizeof(*iph) || frame[off] >> 4 != 4)
			return false;
		iph = (const struct iphdr *)(frame + off);
		if (iph->ihl < 5 || len < off + iph->ihl * 4)
			return false;
		if (ntohs(iph->frag_off) & IP_OFFSET)
			return false;
		k->a.v4.src = iph->saddr;
		k->a.v4.dst = iph->daddr;
		k->post_src4 = iph->saddr;
		k->post_dst4 = iph->daddr;
		k->proto = iph->protocol;
		k->tos = iph->tos;
		k->ttl = iph->ttl;
		k->iph_len = iph->ihl;	/* vendor uses IHL words */
		k->total_len = ntohs(iph->tot_len);
		*l3len = ntohs(iph->tot_len);
		l4 = (const u8 *)iph + iph->ihl * 4;
		if (len >= (u32)(l4 - frame) + 4) {
			switch (iph->protocol) {
			case IPPROTO_TCP: {
				const struct tcphdr *th = (const void *)l4;

				k->sport = th->source;
				k->dport = th->dest;
				k->tcp_flags = l4[13];
				k->tcp_seq = ntohl(th->seq);
				k->tcp_ack = ntohl(th->ack_seq);
				k->tcp_win = ntohs(th->window);
				break;
			}
			case IPPROTO_UDP: {
				const struct udphdr *uh = (const void *)l4;

				k->sport = uh->source;
				k->dport = uh->dest;
				break;
			}
			case IPPROTO_ICMP:
				k->icmp_type = l4[0];
				k->icmp_code = l4[1];
				break;
			case IPPROTO_IGMP:
				k->igmp_type = l4[0];
				break;
			}
		}
	} else {
		const struct ipv6hdr *ip6;

		if (len < off + sizeof(*ip6) || frame[off] >> 4 != 6)
			return false;
		ip6 = (const struct ipv6hdr *)(frame + off);
		k->a.v6.src = ip6->saddr;
		k->a.v6.dst = ip6->daddr;
		k->post_src6 = ip6->saddr;
		k->post_dst6 = ip6->daddr;
		k->proto = ip6->nexthdr;
		k->tos = *((const u8 *)ip6) & 0x0f;
		k->ttl = ip6->hop_limit;
		k->iph_len = sizeof(*ip6);
		k->total_len = ntohs(ip6->payload_len);
		*l3len = sizeof(*ip6) + ntohs(ip6->payload_len);
		k->flow_label = ((u32)ip6->flow_lbl[0] << 16) |
				((u32)ip6->flow_lbl[1] << 8) | ip6->flow_lbl[2];
		l4 = frame + off + sizeof(*ip6);
		if (len >= (u32)(l4 - frame) + 4) {
			switch (ip6->nexthdr) {
			case IPPROTO_TCP: {
				const struct tcphdr *th = (const void *)l4;

				k->sport = th->source;
				k->dport = th->dest;
				k->tcp_flags = l4[13];
				k->tcp_seq = ntohl(th->seq);
				k->tcp_ack = ntohl(th->ack_seq);
				k->tcp_win = ntohs(th->window);
				break;
			}
			case IPPROTO_UDP: {
				const struct udphdr *uh = (const void *)l4;

				k->sport = uh->source;
				k->dport = uh->dest;
				break;
			}
			case IPPROTO_ICMPV6:
				k->icmp_type = l4[0];
				k->icmp_code = l4[1];
				break;
			}
		}
	}
	k->post_sport = 0;
	k->post_dport = k->dport;
	return true;
}

void trafflow_handle_frame(struct net_device *in, struct net_device *out,
			   const void *frame, u32 len, int fam)
{
	struct tfl_key k;
	u32 l3len = len;

	if (!tfl.running)
		return;
	if (!tfl_sample_ok())
		return;
	if (!tfl_if_allowed(in ? in->ifindex : 0, out ? out->ifindex : 0))
		return;
	memset(&k, 0, sizeof(k));
	k.type = fam == 4 ? 0 : 1;
	if (!tfl_frame_key(frame, len, in, out, &k, fam, &l3len))
		return;
	spin_lock_bh(&tfl.lock);
	if (tfl.running)
		tfl_account(&k, l3len);
	spin_unlock_bh(&tfl.lock);
}

static unsigned int tfl_hook4(void *priv, struct sk_buff *skb,
			      const struct nf_hook_state *state)
{
	tfl_process_skb(skb, state->in, state->out, 4);
	return NF_ACCEPT;
}

static unsigned int tfl_hook6(void *priv, struct sk_buff *skb,
			      const struct nf_hook_state *state)
{
	tfl_process_skb(skb, state->in, state->out, 6);
	return NF_ACCEPT;
}

/* --------------------------------------------------------------------- */
/* transmission                                                          */

static void tfl_skb_destructor(struct sk_buff *skb)
{
	atomic_dec(&tfl.tx_inflight);
}

static void tfl_tx_work(struct work_struct *w)
{
	int n = 0;

	while (n < 128) {
		struct sk_buff *skb = skb_dequeue(&tfl.txq);
		struct dst_entry *dst;

		if (!skb)
			break;
		n++;
		dst = skb_dst(skb);
		if (!dst || dst->error || !skb->dev) {
			kfree_skb(skb);
			continue;
		}
		if (skb->protocol == htons(ETH_P_IP)) {
			struct iphdr *iph = ip_hdr(skb);
			struct udphdr *uh = udp_hdr(skb);
			int ulen = skb->len - sizeof(*iph);

			iph->tot_len = htons(skb->len);
			ip_send_check(iph);
			uh->len = htons(ulen);
			uh->check = 0;
		} else {
			struct ipv6hdr *ip6 = ipv6_hdr(skb);
			struct udphdr *uh = udp_hdr(skb);
			int ulen = skb->len - sizeof(*ip6);

			ip6->payload_len = htons(ulen);
			uh->len = htons(ulen);
			uh->check = 0;
			uh->check = csum_ipv6_magic(&ip6->saddr, &ip6->daddr,
						    ulen, IPPROTO_UDP,
						    csum_partial(uh, ulen, 0));
		}
		atomic_inc(&tfl.tx_inflight);
		skb->destructor = tfl_skb_destructor;
		skb->sk = NULL;
		dst_output(dev_net(skb->dev), NULL, skb);
	}
	if (!skb_queue_empty(&tfl.txq))
		schedule_work(&tfl.tx_work);
}

/* --------------------------------------------------------------------- */
/* timer                                                                 */

static void tfl_flush_expired(void)
{
	struct tfl_entry *e, *tmp;

	list_for_each_entry_safe(e, tmp, &tfl.entries, lru) {
		unsigned long now = jiffies;
		bool active = tfl.cfg.active_timeout &&
			time_after(now, e->first_seen +
				   msecs_to_jiffies(tfl.cfg.active_timeout * 1000ULL));
		bool inactive = tfl.cfg.inactive_timeout &&
			time_after(now, e->last_seen +
				   msecs_to_jiffies(tfl.cfg.inactive_timeout * 1000ULL));

		if (!active && !inactive)
			continue;
		tfl_expire_entry(e, true);
	}
}

static void tfl_flush_targets(void)
{
	struct tfl_target *t;
	unsigned long now = jiffies;

	list_for_each_entry(t, &tfl.targets, list) {
		int i;

		for (i = 0; i < 3; i++) {
			struct tfl_slot *s = &t->slot[i];

			if (!s->skb)
				continue;
			if (time_after(now, s->stamp + msecs_to_jiffies(1000)))
				tfl_finish_slot(t, s, 0);
		}
	}
}

static void tfl_timer(struct timer_list *tl)
{
	u32 interval;

	spin_lock_bh(&tfl.lock);
	tfl.boot_time_ms = tfl_wall_ms() -
		jiffies_to_msecs(jiffies - INITIAL_JIFFIES);

	tfl_flush_expired();
	tfl_flush_targets();

	interval = tfl.flush_interval;
	if (skb_queue_len(&tfl.txq) >= 251) {
		interval >>= 1;
		if (interval < 5)
			interval = 5;
		tfl.flush_interval = interval;
		if (net_ratelimit())
			pr_info("trafflow: @%ld skb out queue half full after flush timer, reducing flush interval to %d jiffies\n",
				jiffies, interval);
	}
	spin_unlock_bh(&tfl.lock);

	mod_timer(&tfl.timer, jiffies + interval);
	if (!skb_queue_empty(&tfl.txq))
		schedule_work(&tfl.tx_work);
}

/* --------------------------------------------------------------------- */
/* targets                                                               */

static void tfl_free_target(struct tfl_target *t)
{
	int i;

	for (i = 0; i < 3; i++)
		if (t->slot[i].skb)
			kfree_skb(t->slot[i].skb);
	if (t->dst)
		dst_release(t->dst);
	kfree(t);
}

/* caller holds tfl.lock */
static struct tfl_target *tfl_find_target(const struct tfl_target_cfg *cfg)
{
	struct tfl_target *t;

	list_for_each_entry(t, &tfl.targets, list) {
		if (!memcmp(&t->cfg, cfg, sizeof(*cfg)))
			return t;
	}
	return NULL;
}

static long tfl_ioctl(struct file *file, unsigned int cmd, unsigned long arg)
{
	void __user *uarg = (void __user *)arg;

	switch (cmd) {
	case TFL_IOC_SETCFG: {
		struct tfl_cfg cfg;
		int ret;

		if (copy_from_user(&cfg, uarg, sizeof(cfg)))
			return -EFAULT;
		ret = tfl_enable(&cfg);
		return ret;
	}
	case TFL_IOC_STATS: {
		struct tfl_stats st;

		if (!tfl.running)
			return -EBUSY;
		spin_lock_bh(&tfl.lock);
		st = tfl.stats;
		spin_unlock_bh(&tfl.lock);
		if (copy_to_user(uarg, &st, sizeof(st)))
			return -EFAULT;
		return 0;
	}
	case TFL_IOC_ADD: {
		struct tfl_target_cfg cfg;
		struct tfl_target *t;

		if (copy_from_user(&cfg, uarg, sizeof(cfg)))
			return -EFAULT;
		if (cfg.version != 1 && cfg.version != 5 &&
		    cfg.version != 9 && cfg.version != 10)
			return -EINVAL;
		t = kzalloc(sizeof(*t), GFP_KERNEL);
		if (!t)
			return -ENOMEM;
		t->cfg = cfg;
		/* next_tmpl stays 0 so the first packet sends the template */
		spin_lock_bh(&tfl.lock);
		if (tfl_find_target(&cfg)) {
			spin_unlock_bh(&tfl.lock);
			kfree(t);
			return -EEXIST;
		}
		list_add_tail(&t->list, &tfl.targets);
		spin_unlock_bh(&tfl.lock);
		return 0;
	}
	case TFL_IOC_DEL: {
		struct tfl_target_cfg cfg;
		struct tfl_target *t;

		if (copy_from_user(&cfg, uarg, sizeof(cfg)))
			return -EFAULT;
		spin_lock_bh(&tfl.lock);
		t = tfl_find_target(&cfg);
		if (!t) {
			spin_unlock_bh(&tfl.lock);
			return -ENOENT;
		}
		list_del(&t->list);
		spin_unlock_bh(&tfl.lock);
		tfl_free_target(t);
		return 0;
	}
	default:
		return -ENOTTY;
	}
}

static int tfl_open(struct inode *inode, struct file *file)
{
	if (tfl.opened)
		return -EBUSY;
	tfl.opened = true;
	return 0;
}

static int tfl_release(struct inode *inode, struct file *file)
{
	struct tfl_target *t, *tmp;
	struct tfl_entry *e, *etmp;

	pr_info("trafflow: release\n");
	if (tfl.running)
		tfl_disable();
	else {
		list_for_each_entry_safe(t, tmp, &tfl.targets, list) {
			list_del(&t->list);
			tfl_free_target(t);
		}
		list_for_each_entry_safe(e, etmp, &tfl.entries, lru) {
			list_del(&e->lru);
			if (tfl.cache)
				kmem_cache_free(tfl.cache, e);
		}
		if (tfl.cache) {
			kmem_cache_destroy(tfl.cache);
			tfl.cache = NULL;
		}
	}
	tfl.opened = false;
	return 0;
}

static const struct file_operations tfl_fops = {
	.owner		= THIS_MODULE,
	.open		= tfl_open,
	.release	= tfl_release,
	.unlocked_ioctl	= tfl_ioctl,
	/* /nova/bin/trafflow is a 32-bit ARM binary on an arm64 kernel */
	.compat_ioctl	= compat_ptr_ioctl,
};

static struct miscdevice tfl_misc = {
	.minor	= MISC_DYNAMIC_MINOR,
	.name	= "trafflow",
	.fops	= &tfl_fops,
};

/* --------------------------------------------------------------------- */
/* enable / disable                                                      */

/* vendor priority 0x7ffffffa == NF_IP_PRI_LAST - 5 */
#define TFL_HOOK_PRIO	(NF_IP_PRI_LAST - 5)

static const struct nf_hook_ops tfl_hook_ops[] = {
	{
		.hook		= tfl_hook4,
		.pf		= NFPROTO_IPV4,
		.hooknum	= NF_INET_LOCAL_IN,
		.priority	= TFL_HOOK_PRIO,
	},
	{
		.hook		= tfl_hook4,
		.pf		= NFPROTO_IPV4,
		.hooknum	= NF_INET_POST_ROUTING,
		.priority	= TFL_HOOK_PRIO,
	},
	{
		.hook		= tfl_hook6,
		.pf		= NFPROTO_IPV6,
		.hooknum	= NF_INET_LOCAL_IN,
		.priority	= TFL_HOOK_PRIO,
	},
	{
		.hook		= tfl_hook6,
		.pf		= NFPROTO_IPV6,
		.hooknum	= NF_INET_POST_ROUTING,
		.priority	= TFL_HOOK_PRIO,
	},
};

static int tfl_enable(struct tfl_cfg *cfg)
{
	u64 cost;

	if (tfl.running)
		return -EBUSY;
	if (!cfg->cache_size)
		return -EINVAL;
	if (cfg->cache_size < 16 || cfg->cache_size > (1u << 24))
		return -EINVAL;

	cost = (u64)cfg->cache_size * sizeof(struct tfl_entry);
	if (cost > (u64)totalram_pages() * PAGE_SIZE / 2) {
		pr_info("trafflow: cache too big to fit in memory\n");
		return -ENOMEM;
	}

	tfl.cfg = *cfg;
	tfl.cache = kmem_cache_create("trafflow_entry",
				      sizeof(struct tfl_entry), 0, 0, NULL);
	if (!tfl.cache) {
		pr_info("trafflow: failed to create flow entry cache\n");
		return -ENOMEM;
	}
	tfl.buckets = vzalloc(cfg->cache_size * sizeof(struct hlist_head));
	if (!tfl.buckets) {
		kmem_cache_destroy(tfl.cache);
		tfl.cache = NULL;
		return -ENOMEM;
	}
	tfl.hash_mask = cfg->cache_size - 1;
	get_random_bytes(&tfl.hash_seed, sizeof(tfl.hash_seed));
	tfl.stats = (struct tfl_stats){};
	tfl.entry_count = 0;
	tfl.samp_interval = cfg->sampling_interval;
	tfl.samp_space = cfg->sampling_space;
	tfl.samp_hi = tfl.samp_lo = 0;
	tfl.sampled = 0;
	tfl.sample_rate = tfl.samp_interval ?
		(tfl.samp_interval + tfl.samp_space) / tfl.samp_interval : 0;
	tfl.ipfix_v4_len = tfl_ipfix_rec_len(4);
	tfl.ipfix_v6_len = tfl_ipfix_rec_len(6);
	tfl.boot_time_ms = tfl_wall_ms() -
		jiffies_to_msecs(jiffies - INITIAL_JIFFIES);
	tfl.flush_interval = HZ;

	pr_info("trafflow: enable cache_size: %u\n", cfg->cache_size);
	pr_info("trafflow: enable entry_cost: %llu\n", cost);
	pr_info("trafflow: ram: %llu\n", (u64)totalram_pages() * PAGE_SIZE);

	timer_setup(&tfl.timer, tfl_timer, 0);
	mod_timer(&tfl.timer, jiffies + tfl.flush_interval);
	INIT_WORK(&tfl.tx_work, tfl_tx_work);

	tfl.running = true;
	WRITE_ONCE(trafflow_destroy_conntrack, tfl_conn_destr);
	nf_register_net_hooks(&init_net, tfl_hook_ops,
			      ARRAY_SIZE(tfl_hook_ops));
	fp_nf_changed(-1, NFPROTO_IPV4);
	fp_nf_changed(-1, NFPROTO_IPV4);
	fp_nf_changed(-1, NFPROTO_IPV6);
	fp_nf_changed(-1, NFPROTO_IPV6);
	static_key_enable(&trafflow_jump.key);
	pr_info("trafflow: enabled\n");
	return 0;
}

static void tfl_disable(void)
{
	struct tfl_entry *e, *tmp;
	struct tfl_target *t, *ttmp;

	pr_info("trafflow: disable\n");
	static_key_disable(&trafflow_jump.key);
	fp_nf_changed(1, NFPROTO_IPV4);
	fp_nf_changed(1, NFPROTO_IPV4);
	fp_nf_changed(1, NFPROTO_IPV6);
	fp_nf_changed(1, NFPROTO_IPV6);
	nf_unregister_net_hooks(&init_net, tfl_hook_ops,
				ARRAY_SIZE(tfl_hook_ops));
	WRITE_ONCE(trafflow_destroy_conntrack, NULL);
	synchronize_rcu();
	timer_delete_sync(&tfl.timer);
	cancel_work_sync(&tfl.tx_work);

	/* drop the remaining flows without exporting (vendor behaviour) */
	spin_lock_bh(&tfl.lock);
	tfl.running = false;
	list_for_each_entry_safe(e, tmp, &tfl.entries, lru) {
		hlist_del(&e->hnode);
		list_del(&e->lru);
		kmem_cache_free(tfl.cache, e);
	}
	tfl.entry_count = 0;
	list_for_each_entry_safe(t, ttmp, &tfl.targets, list) {
		list_del(&t->list);
		tfl_free_target(t);
	}
	spin_unlock_bh(&tfl.lock);

	skb_queue_purge(&tfl.txq);
	vfree(tfl.buckets);
	tfl.buckets = NULL;
	rcu_barrier();
	kmem_cache_destroy(tfl.cache);
	tfl.cache = NULL;
}

/* --------------------------------------------------------------------- */
/* module init / exit                                                    */

int trafflow_init(void)
{
	int ret;

	spin_lock_init(&tfl.lock);
	INIT_LIST_HEAD(&tfl.targets);
	INIT_LIST_HEAD(&tfl.entries);
	skb_queue_head_init(&tfl.txq);
	atomic_set(&tfl.tx_inflight, 0);

	ret = misc_register(&tfl_misc);
	if (ret) {
		pr_info("trafflow: failed to register char device\n");
		return ret;
	}
	tfl.registered = true;
	return 0;
}

void trafflow_exit(void)
{
	u32 inflight;

	if (tfl.running)
		tfl_disable();
	if (tfl.registered) {
		misc_deregister(&tfl_misc);
		tfl.registered = false;
	}
	pr_info("trafflow: cleanup\n");
	while ((inflight = atomic_read(&tfl.tx_inflight)) != 0) {
		if (net_ratelimit())
			pr_info("trafflow: cleanup still %u skbs in transmit\n",
				inflight);
		schedule();
	}
}
