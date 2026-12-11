// SPDX-License-Identifier: GPL-2.0
/*
 * traffic_gen.c - RouterOS packet traffic generator.
 *
 * Reconstructed from RouterOS 7.26beta7 arm64 traffic_gen.ko (Linux 5.6.3):
 *
 *	init_module			0x1024f8
 *	traffic_gen_open		0x100978
 *	traffic_gen_release		0x100418
 *	traffic_gen_ioctl		0x101430
 *	traffic_gen_prepare_cpu		0x100538
 *	traffic_gen_tx_task		0x100b10
 *	traffic_gen_hrtimer		0x101070
 *	traffic_gen_device_changed	0x1011d0
 *	traffic_gen_rx_fast		0x1023a8
 *	traffic_gen_rx			0x102440
 *	traffic_gen_rx_account		0x102168
 *	traffic_gen_ring_reset		0x10068c / 0x100650
 *	traffic_gen_dev_free		0x100a68
 *	traffic_gen_packet_builder_*		0x102cbc .. 0x102e68
 *	traffic_gen_packet_builder_fill_footer	0x1027bc
 *
 * What it does
 * ------------
 * A per-CPU traffic generator: an hrtimer on each CPU fires at a configured
 * interval, queues the CPU's TX work item, and the work item walks the
 * configured ports emitting frames built by a chain of packet-builder
 * stages.  Emitted frames go straight out through the fast path
 * (fast_path_tx()) or, in RX test mode, are re-injected locally.
 *
 * Every completed hand-off is accounted in the vendor's measurement ring:
 * one 0x3d00-byte statistics block per CPU holding 50 stream slots of
 * 0x138 bytes.  Each port keeps two such rings; every 100 jiffies exactly
 * one CPU wins the cmpxchg on the swap deadline (vendor ctx+0x428), resets
 * the retired ring, swaps it to active and bumps the generation counter
 * (vendor ctx+0x430).  GET_STATS drains the retired ring, so the snapshot
 * is not torn by concurrent TX/RX accounting.
 *
 * Control plane
 * -------------
 * A misc device `/dev/traffic_gen` with seven ioctls.  Numbers recovered
 * from the vendor's compare chain in traffic_gen_ioctl (0x101430) and
 * decoded with _IOC():
 *
 *	0x400c7801  _IOW ('x', 1, 0x0c)		set global config
 *	0x43d07802  _IOW ('x', 2, 0x3d0)	set one port's config
 *	0xfd407803  _IOWR('x', 3, 0x3d40)	get statistics (vendor allocates
 *						0x3d40 and returns it)
 *	0xc0107804  _IOWR('x', 4, 0x10)		start/stop one CPU
 *	0xc0147805  _IOWR('x', 5, 0x14)		start/stop all CPUs
 *	0xc0387806  _IOWR('x', 6, 0x38)		query generator state
 *	0xc8087807  _IOWR('x', 7, 0x808)	read counters
 *
 * The vendor's arg structs live at fixed offsets in the 0x3d0-byte port
 * config; the fields this reconstruction uses are listed below.  Anything
 * the vendor read at an offset whose meaning could not be recovered is
 * marked ADAPTED and left at a safe default.
 *
 * Registration contract with packet_hook
 * --------------------------------------
 * The vendor registers a fast-path handler at priority 4
 * (FP_PRIO_TRAFFIC_GEN) and a raw rx handler with
 * register_rx_handler_ignorefastpath().  Registration is lazy: a non-zero
 * SET_GLOBAL interval registers the pair (the field-2 ifindex selects the
 * device used for reinjection) and a zero interval unregisters it, because
 * packet_hook allows one handler per priority value.
 *
 * skb_bin contract (official traffic_gen.ko): init_module (0x1024f8) makes
 * NO skb_bin_request().  Only the set-stream ioctl path (0x101430) grows
 * the shared bins: when the configured frame no longer fits and the
 * attached device dummy MTU is larger than the recorded request, it takes
 * rtnl_lock(), releases the previous request (when one was made), records
 * dev->mtu and requests dev->mtu + 0xe.  This port reconstructs exactly
 * that path in tg_bin_prepare(); loading the module therefore leaves the
 * global skb_bin class untouched.
 */
#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/moduleparam.h>
#include <linux/miscdevice.h>
#include <linux/fs.h>
#include <linux/uaccess.h>
#include <linux/slab.h>
#include <linux/vmalloc.h>
#include <linux/mm.h>
#include <linux/skbuff.h>
#include <linux/netdevice.h>
#include <linux/etherdevice.h>
#include <linux/if_ether.h>
#include <linux/if_arp.h>
#include <linux/ip.h>
#include <linux/ipv6.h>
#include <linux/tcp.h>
#include <linux/udp.h>
#include <linux/icmp.h>
#include <linux/random.h>
#include <linux/hrtimer.h>
#include <linux/workqueue.h>
#include <linux/percpu.h>
#include <linux/cpumask.h>
#include <linux/stddef.h>
#include <linux/build_bug.h>
#include <linux/rtnetlink.h>
#include <linux/atomic.h>
#include <linux/jiffies.h>
#include <linux/rwsem.h>
#include <linux/rcupdate.h>
#include <linux/byteorder/generic.h>
#include <net/ip.h>
#include <net/route.h>
#include <net/checksum.h>
#include <net/net_namespace.h>
#include "fwdfast.h"

/* --------------------------------------------------------------------- */
/* ioctl numbers (recovered from the vendor compare chain)               */

#define TG_IOC_SET_GLOBAL	0x400c7801
#define TG_IOC_SET_PORT		0x43d07802
#define TG_IOC_GET_STATS	0xfd407803
#define TG_IOC_CPU_CTL		0xc0107804
#define TG_IOC_ALL_CTL		0xc0147805
#define TG_IOC_GET_STATE	0xc0387806
#define TG_IOC_GET_COUNTERS	0xc8087807

#define TG_NAME			"traffic_gen"
/*
 * Vendor skb_bin request name: REA 0x103280 rodata string, referenced by
 * traffic_gen_ioctl 0x1017a0.  The misc device keeps TG_NAME.
 */
#define TG_BIN_NAME		"trafficgen"
#define TG_MAX_PORTS		64
#define TG_CFG_SIZE		0x3d0
#define TG_STATS_SIZE		0x3d40

/* --------------------------------------------------------------------- */
/* measurement ring (vendor traffic_gen_tx_task 0x100b10)                */

/*
 * The vendor keeps one double-buffered statistics area per
 * traffic_gen_dev_state (0x3de180 bytes): 50 stream slots of 0x480 bytes
 * followed by two 0x1e8000-byte ring areas.  The ring pointers live at
 * dev_state+0xe140 (active) and dev_state+0xe148 (retired); each ring is
 * split into one 0x3d00-byte block per CPU:
 *
 *	0x0000..0x3cef	50 x 0x138 stream slots
 *	0x3cf0		u32 rx_drops
 *	0x3cf4		u32 rx_drop_bytes
 *	0x3cf8		u32 reserved[2]
 *
 * The vendor's FUN_0010068c (0x10068c) resets every online CPU block via
 * FUN_00100650 (0x100650): memset(block, 0, 0x3d00) and lat_min = -1 in
 * all 50 slots.
 */
#define TG_STREAM_SLOTS		50
#define TG_SLOT_SIZE		0x138
#define TG_BLOCK_SIZE		0x3d00
#define TG_RING_NR		2
#define TG_SWAP_JIFFIES		100
#define TG_FOOTER_LEN		18
#define TG_FOOTER_MAGIC		0x3512
/*
 * Vendor ctx+0x18 is the latency histogram shift.  It is zero after init;
 * ioctl 0xc0107804 would set it in the vendor, but that number carries CPU
 * start/stop in this reconstruction's ABI, so the shift stays at its power-on
 * value (latency in counter cycles, histogram usually empty).
 */
#define TG_LAT_SHIFT		0

struct tg_ring_slot {
	u32	pending_pkts;	/* 0x00 fast_path_tx() returned 0 */
	u32	pending_bytes;	/* 0x04 */
	u32	tx_pkts;	/* 0x08 */
	u32	rx_pkts;	/* 0x0c */
	u64	tx_bytes;	/* 0x10 */
	u64	rx_bytes;	/* 0x18 */
	u32	seq_err;	/* 0x20 */
	u32	csum_err;	/* 0x24 */
	u32	lat_min;	/* 0x28; 0xffffffff when empty */
	u32	lat_max;	/* 0x2c */
	u64	lat_sum;	/* 0x30 */
	u32	hist[64];	/* 0x38 */
};

struct tg_ring_cpu {
	struct tg_ring_slot	slot[TG_STREAM_SLOTS];	/* 0x0000 */
	u32			rx_drops;		/* 0x3cf0 */
	u32			rx_drop_bytes;		/* 0x3cf4 */
	u32			reserved[2];		/* 0x3cf8 */
};

/*
 * Per-port runtime state.  tg_ports[] keeps the decoded config and the
 * builder, exactly as before; this side table adds what the vendor kept in
 * traffic_gen_dev_state: the attached device (dev_state+0x38), the stream
 * slot index and the two ring pointers.
 */
struct tg_port_state {
	struct net_device __rcu *dev;
	struct tg_ring_cpu	*rings[TG_RING_NR];	/* stable after alloc */
	u8			slot;
	/* Vendor builder+0x440: highest sequence seen by rx_account. */
	u32			expected_seq;
};

/* 18-byte measurement footer, vendor fill_footer 0x1027bc. */
struct tg_footer {
	__le16	magic;
	__le16	checksum;
	__le16	constant_random;
	u8	flag;
	u8	stream;
	__be16	csum_len;
	__be32	seq;
	__be32	timestamp;
} __packed;

/* --------------------------------------------------------------------- */
/* packet builder                                                        */

/*
 * The builder is a list of stages: each configured field installs one
 * callback that rewrites the frame as it is built.  The vendor's
 * traffic_gen_packet_builder_init() (0x102cbc) walks a fixed set of
 * "is this field configured?" tests at known offsets in the port config and
 * appends the matching callback.  The tests, in vendor order:
 *
 *	cfg+0x12c != 0	-> set_random_bytes
 *	cfg+0x150 != 0	-> set_random_u8s
 *	cfg+0x154 != 0	-> set_random_u16s
 *	cfg+0x158 != 0	-> set_random_u32s
 *	cfg+0x39c & 1	-> set_ip_header0_fields
 *	cfg+0x3a4 & 1	-> set_ip_header1_fields
 *	cfg+0x3ac & 1	-> set_ipv6_header0_fields
 *	cfg+0x3b4 & 1	-> set_ipv6_header1_fields
 *	cfg+0x3c8 != 0	-> set_data
 *	cfg+0x3cd & 1	-> fill_footer
 *	cfg+0x3bc != -1	-> set_udp_len (+ set_udp_checksum if cfg+0x3c0 & 1)
 *	cfg+0x3c4 != -1	-> set_tcp_header_fields
 */
/* Set by the per-port config, read by the stages. */
struct tg_port_cfg {
	/*
	 * Vendor traffic_gen_ioctl 0x101430 request prefix (32-bit fields):
	 *	+0x00	mode (0 removes the slot; nonzero stores it)
	 *	+0x04	ifindex (ldr w1,[x23,#0x4] @0x1016b0)
	 *	+0x08	slot, must be < 0x32 (ldr w21,[x23,#0x8] @0x1016c0)
	 *	+0x10	frame_len (ldr w2,[x23,#0x10] @0x101724)
	 */
	__u32	mode;
	__s32	ifindex;
	__u32	slot;
	__u32	frame_len;
	__u16	ethertype;
	__u8	smac[ETH_ALEN];
	__u8	dmac[ETH_ALEN];
	__u32	random_seed;
	__be32	saddr, daddr;
	__be32	saddr2, daddr2;
	__be16	sport, dport;
	__u8	tos;
	__u8	ttl;
	__u8	protocol;
	__u8	ipv6;
	__u32	fill_pattern;
	__u32	udp_len;
	__u8	add_udp_csum;
	__u8	fill_footer;
	/*
	 * Vendor builder+0x3ce: number of leading frame bytes excluded from
	 * the footer checksum, or 0xffff to disable it (fill_footer 0x1027bc).
	 * ADAPTED: read from the raw 0x3d0 blob because tg_port_cfg_from_user
	 * previously did not decode this offset.
	 */
	__u16	csum_len;
	__u32	tcp_flags;
	__u32	payload_len;
	__u8	payload[64];
	bool	set_random_bytes;
	bool	set_random_u8s;
	bool	set_random_u16s;
	bool	set_random_u32s;
	bool	ip_hdr0;
	bool	ip_hdr1;
	bool	ipv6_hdr0;
	bool	ipv6_hdr1;
	bool	set_data;
	bool	use_udp;
	bool	use_tcp;
};


struct tg_builder;

typedef void (*tg_stage_fn)(struct tg_builder *b, unsigned char *frame,
			    unsigned int len);

#define TG_MAX_STAGES		16

struct tg_builder {
	unsigned int		nr_stages;
	tg_stage_fn		stage[TG_MAX_STAGES];
	/*
	 * The stages need the port's configured fields; the vendor's builder
	 * object carried them inline (that is why the stage callbacks take
	 * only the builder).  A copy is kept here so tg_build() needs no
	 * second argument at the call sites the vendor used.
	 */
	struct tg_port_cfg	cfg;
	/*
	 * Measurement state the vendor kept in the builder object beyond the
	 * 0x3d0-byte config copy: the frame's stream index (builder+0x08),
	 * the sequence number (builder+0x43c, starts at 1) and the checksum
	 * split point (builder+0x3ce, mirrored in cfg.csum_len).
	 */
	u8			stream;
	u32			seq;
};

static struct tg_prandom_state {
	u32	seed;
} per_cpu_tg_rand;

static void tg_set_random_bytes(struct tg_builder *b, unsigned char *frame,
				unsigned int len)
{
	/* vendor fills the payload area with prandom bytes */
	if (len > ETH_HLEN)
		get_random_bytes(frame + ETH_HLEN, len - ETH_HLEN);
}

static void tg_set_random_u8s(struct tg_builder *b, unsigned char *frame,
			      unsigned int len)
{
	unsigned int i;

	for (i = ETH_HLEN; i < len; i++)
		frame[i] = (u8)get_random_u32();
}

static void tg_set_random_u16s(struct tg_builder *b, unsigned char *frame,
			       unsigned int len)
{
	unsigned int i;

	for (i = ETH_HLEN; i + 2 <= len; i += 2)
		*(__le16 *)(frame + i) = (__le16)get_random_u32();
}

static void tg_set_random_u32s(struct tg_builder *b, unsigned char *frame,
			       unsigned int len)
{
	unsigned int i;

	for (i = ETH_HLEN; i + 4 <= len; i += 4)
		*(__le32 *)(frame + i) = get_random_u32();
}

static void tg_set_ip_hdr0(struct tg_builder *b, unsigned char *frame,
			   unsigned int len)
{
	struct iphdr *iph = (struct iphdr *)(frame + ETH_HLEN);

	if (len < ETH_HLEN + sizeof(*iph))
		return;
	iph->version = 4;
	iph->ihl = 5;
	iph->tos = b->cfg.tos;
	iph->ttl = b->cfg.ttl;
	iph->protocol = b->cfg.protocol;
	iph->saddr = b->cfg.saddr;
	iph->daddr = b->cfg.daddr;
	iph->tot_len = htons(len - ETH_HLEN);
	iph->check = 0;
	iph->check = ip_fast_csum((u8 *)iph, iph->ihl);
}

static void tg_set_ip_hdr1(struct tg_builder *b, unsigned char *frame,
			   unsigned int len)
{
	struct iphdr *iph = (struct iphdr *)(frame + ETH_HLEN);

	if (len < ETH_HLEN + sizeof(*iph))
		return;
	iph->saddr = b->cfg.saddr2;
	iph->daddr = b->cfg.daddr2;
	iph->check = 0;
	iph->check = ip_fast_csum((u8 *)iph, iph->ihl);
}

static void tg_set_ipv6_hdr0(struct tg_builder *b, unsigned char *frame,
			     unsigned int len)
{
	struct ipv6hdr *ip6h = (struct ipv6hdr *)(frame + ETH_HLEN);

	if (len < ETH_HLEN + sizeof(*ip6h))
		return;
	ip6h->version = 6;
	ip6h->priority = 0;
	ip6h->hop_limit = b->cfg.ttl;
	ip6h->nexthdr = b->cfg.protocol;
	ip6h->payload_len = htons(len - ETH_HLEN - sizeof(*ip6h));
	memcpy(&ip6h->saddr, &b->cfg.saddr, 4);
	memcpy(&ip6h->daddr, &b->cfg.daddr, 4);
}

static void tg_set_ipv6_hdr1(struct tg_builder *b, unsigned char *frame,
			     unsigned int len)
{
	struct ipv6hdr *ip6h = (struct ipv6hdr *)(frame + ETH_HLEN);

	if (len < ETH_HLEN + sizeof(*ip6h))
		return;
	memcpy(&ip6h->saddr, &b->cfg.saddr2, 4);
	memcpy(&ip6h->daddr, &b->cfg.daddr2, 4);
}

static void tg_set_data(struct tg_builder *b, unsigned char *frame,
			unsigned int len)
{
	unsigned int off = ETH_HLEN + sizeof(struct iphdr);
	unsigned int n;

	if (b->cfg.payload_len == 0 || len <= off)
		return;
	n = min_t(unsigned int, b->cfg.payload_len,
		  min_t(unsigned int, sizeof(b->cfg.payload), len - off));
	memcpy(frame + off, b->cfg.payload, n);
}

/*
 * Measurement context fields shared by the footer writer and rx_account.
 * The vendor kept them at ctx+0x1c (flag), ctx+0x1d (sequence enable) and
 * ctx+0x18 (histogram shift); the constant random word is compared by the
 * receiver to identify frames that carry a latency sample.
 */
static u16 tg_constant_random;
static u32 tg_lat_shift = TG_LAT_SHIFT;
static u8 tg_footer_flag;
static u8 tg_seq_enable;

static u64 tg_read_cntpct(void)
{
	u64 v;

	asm volatile("mrs %0, cntpct_el0" : "=r"(v));
	return v;
}

/*
 * tg_fill_footer - vendor traffic_gen_packet_builder_fill_footer 0x1027bc.
 *
 * Writes the 18-byte measurement footer at the end of the frame:
 *
 *	+0	u16 magic 0x3512 (written as a u32 with checksum, so the
 *		checksum field starts out zero)
 *	+2	u16 checksum (host order; 0xffff means "computed value was 0")
 *	+4	u16 constant_random, the per-load random tag
 *	+6	u8  flags (vendor ctx+0x1c, copied into builder+0x438)
 *	+7	u8  stream index (low byte of builder+0x08)
 *	+8	be16 length of the checksummed region
 *	+10	be32 sequence (0 when sequence tracking is off)
 *	+14	be32 low 32 bits of cntpct_el0
 *
 * When cfg.csum_len != 0xffff and at least one byte follows that offset,
 * ip_compute_csum() covers frame[csum_len .. len), i.e. the region includes
 * the footer.  The checksum field is zero while it is computed and 0xffff is
 * substituted for a zero result so that account 0x102168 can tell "disabled"
 * (0) from "computed zero" (0xffff).
 */
static void tg_fill_footer(struct tg_builder *b, unsigned char *frame,
			   unsigned int len)
{
	struct tg_footer *f;
	u32 v;
	u16 off;

	if (len < TG_FOOTER_LEN)
		return;
	f = (struct tg_footer *)(frame + len - TG_FOOTER_LEN);
	f->magic = cpu_to_le16(TG_FOOTER_MAGIC);
	f->checksum = 0;
	f->constant_random = cpu_to_le16(READ_ONCE(tg_constant_random));
	f->flag = READ_ONCE(tg_footer_flag);
	f->stream = b->stream;
	f->csum_len = 0;
	if (READ_ONCE(tg_seq_enable)) {
		f->seq = cpu_to_be32(b->seq);
		b->seq++;
	} else {
		f->seq = 0;
	}
	f->timestamp = cpu_to_be32((u32)tg_read_cntpct());

	off = b->cfg.csum_len;
	if (off != 0xffff && len > off) {
		unsigned int region = len - off;

		f->csum_len = cpu_to_be16((u16)region);
		v = ip_compute_csum(frame + off, region);
		f->checksum = cpu_to_le16((u16)(v ? v : 0xffff));
	}
}

static void tg_set_udp_len(struct tg_builder *b, unsigned char *frame,
			   unsigned int len)
{
	struct iphdr *iph = (struct iphdr *)(frame + ETH_HLEN);
	struct udphdr *uh;

	if (len < ETH_HLEN + sizeof(*iph) + sizeof(*uh))
		return;
	uh = (struct udphdr *)(frame + ETH_HLEN + sizeof(*iph));
	uh->source = b->cfg.sport;
	uh->dest = b->cfg.dport;
	uh->len = htons(b->cfg.udp_len ? b->cfg.udp_len : (len - ETH_HLEN - sizeof(*iph)));
}

static void tg_set_udp_checksum(struct tg_builder *b, unsigned char *frame,
				unsigned int len)
{
	struct iphdr *iph = (struct iphdr *)(frame + ETH_HLEN);
	struct udphdr *uh;
	__wsum csum;
	unsigned int ulen;

	if (len < ETH_HLEN + sizeof(*iph) + sizeof(*uh))
		return;
	uh = (struct udphdr *)(frame + ETH_HLEN + sizeof(*iph));
	uh->check = 0;
	ulen = ntohs(uh->len);
	if (ulen > len - ETH_HLEN - sizeof(*iph))
		ulen = len - ETH_HLEN - sizeof(*iph);
	csum = csum_partial(uh, ulen, 0);
	uh->check = csum_tcpudp_magic(iph->saddr, iph->daddr, ulen,
				      IPPROTO_UDP, csum);
	if (uh->check == 0)
		uh->check = CSUM_MANGLED_0;
}

static void tg_set_tcp_hdr(struct tg_builder *b, unsigned char *frame,
			   unsigned int len)
{
	struct iphdr *iph = (struct iphdr *)(frame + ETH_HLEN);
	struct tcphdr *th;

	if (len < ETH_HLEN + sizeof(*iph) + sizeof(*th))
		return;
	th = (struct tcphdr *)(frame + ETH_HLEN + sizeof(*iph));
	th->source = b->cfg.sport;
	th->dest = b->cfg.dport;
	th->seq = htonl(1);
	th->ack_seq = htonl(1);
	th->doff = 5;
	th->window = htons(65535);
	th->syn = (b->cfg.tcp_flags & 0x02) ? 1 : 0;
	th->ack = (b->cfg.tcp_flags & 0x10) ? 1 : 0;
	th->fin = (b->cfg.tcp_flags & 0x01) ? 1 : 0;
	th->rst = (b->cfg.tcp_flags & 0x04) ? 1 : 0;
}

/*
 * tg_builder_init - vendor traffic_gen_packet_builder_init (0x102cbc).
 * Appends a stage per configured field, in the vendor's order.
 */
static void tg_builder_init(struct tg_builder *b, const struct tg_port_cfg *c)
{
	b->nr_stages = 0;
	b->cfg = *c;
	if (c->set_random_bytes)
		b->stage[b->nr_stages++] = tg_set_random_bytes;
	if (c->set_random_u8s)
		b->stage[b->nr_stages++] = tg_set_random_u8s;
	if (c->set_random_u16s)
		b->stage[b->nr_stages++] = tg_set_random_u16s;
	if (c->set_random_u32s)
		b->stage[b->nr_stages++] = tg_set_random_u32s;
	if (c->ip_hdr0)
		b->stage[b->nr_stages++] = tg_set_ip_hdr0;
	if (c->ip_hdr1)
		b->stage[b->nr_stages++] = tg_set_ip_hdr1;
	if (c->ipv6_hdr0)
		b->stage[b->nr_stages++] = tg_set_ipv6_hdr0;
	if (c->ipv6_hdr1)
		b->stage[b->nr_stages++] = tg_set_ipv6_hdr1;
	if (c->set_data)
		b->stage[b->nr_stages++] = tg_set_data;
	if (c->fill_footer)
		b->stage[b->nr_stages++] = tg_fill_footer;
	if (c->use_udp) {
		b->stage[b->nr_stages++] = tg_set_udp_len;
		if (c->add_udp_csum)
			b->stage[b->nr_stages++] = tg_set_udp_checksum;
	}
	if (c->use_tcp)
		b->stage[b->nr_stages++] = tg_set_tcp_hdr;
}

/*
 * tg_build - fill a frame buffer using the configured stages.
 *
 * Layout: [eth][ip/ip6][l4][payload], frame_len bytes total.  The builder
 * owns the L2 header; the stages rewrite L3/L4 in the order the vendor's
 * list gives.
 */
static void tg_build(struct tg_builder *b, unsigned char *frame,
		     unsigned int len)
{
	struct ethhdr *eth = (struct ethhdr *)frame;
	unsigned int i;

	memset(frame, 0, len);
	ether_addr_copy(eth->h_dest, b->cfg.dmac);
	ether_addr_copy(eth->h_source, b->cfg.smac);
	eth->h_proto = htons(b->cfg.ipv6 ? ETH_P_IPV6 : b->cfg.ethertype);

	for (i = 0; i < b->nr_stages; i++)
		b->stage[i]((struct tg_builder *)b, frame, len);
}

/* --------------------------------------------------------------------- */
/* per-CPU generator state                                               */

struct tg_cpu {
	struct hrtimer		timer;
	struct work_struct	work;
	unsigned int		cpu;
	bool			running;
	u64			interval_ns;
	u64			packets;
	u64			bytes;
	u64			errors;
};

static DEFINE_PER_CPU(struct tg_cpu, tg_cpus);

/* Global generator config, protected by tg_lock. */
static DEFINE_MUTEX(tg_lock);
static bool tg_running;
static u64 tg_interval_ns = 1000000;	/* 1 ms == 1000 pps/CPU by default */
static unsigned int tg_nr_ports;
static struct tg_port_cfg tg_ports[TG_MAX_PORTS];
static struct tg_builder tg_builders[TG_MAX_PORTS];

/* The vendor's counter-frequency scale (init_module, 0x1024f8). */
static u32 tg_ns_per_cycle;

/*
 * Vendor DAT_001034a8: the dummy frame length last requested from
 * packet_hook, or 0 when no request is outstanding.  Written only by the
 * set-stream grow path, under RTNL.
 */
static u32 tg_bin_len;

/* --------------------------------------------------------------------- */
/* measurement runtime (vendor ctx and per-dev_state state)              */

/*
 * Vendor layout this side table stands in for:
 *
 *	ctx+0x008	dev_state list
 *	ctx+0x018	latency histogram shift
 *	ctx+0x01c	footer flag byte
 *	ctx+0x01d	sequence-tracking byte
 *	ctx+0x428	next ring-swap deadline in jiffies
 *	ctx+0x430	ring generation
 *	ctx+0x434	swap lock byte
 *	dev_state+0x038	attached net_device
 *	dev_state+0xe140	active statistics ring
 *	dev_state+0xe148	retired statistics ring
 *
 * The vendor keeps one dev_state per attached key/ifindex; this
 * reconstruction keeps one tg_port_state per configured port, so
 * TG_MAX_PORTS dev_states share the context fields above.
 */
static struct tg_port_state tg_port_states[TG_MAX_PORTS];
/*
 * Protects the dev pointers and their references.  The netdevice notifier
 * runs in atomic context and cannot take tg_rx_sem, so it clears a
 * disappearing device here while SET_PORT/attach/detach (which also take
 * this lock) are the only writers.
 */
static DEFINE_SPINLOCK(tg_dev_lock);
static DEFINE_SPINLOCK(tg_ring_lock);
static unsigned int tg_ring_active;	/* 0/1, protected by tg_ring_lock */
static unsigned int tg_ring_blocks;	/* blocks per ring, set at init */
static u64 tg_swap_jiffies;		/* vendor ctx+0x428 */
static u32 tg_swap_gen;			/* vendor ctx+0x430 */

/*
 * RX test mode.  SET_GLOBAL field 2 attaches one device; its handlers are
 * registered on the first attach and unregistered on the last detach (see
 * the registration contract in the file header).  tg_rx_sem serialises
 * attach/detach/device-unregister against an in-flight injection, which is
 * the only path that calls the priority-4 handler without packet_hook's own
 * module reference.
 */
static bool tg_rx_attached;
static bool tg_rx_registered;	/* raw skb node */
static bool tg_fast_registered;	/* priority-4 fast handler */
static struct net_device __rcu *tg_rx_dev;
static DECLARE_RWSEM(tg_rx_sem);

/*
 * tg_ring_block - per-CPU statistics block for the active (or retired) ring
 * of @ps.  Returns NULL when no ring has been allocated yet.
 *
 * ADAPTED: vendor dev_state+0xe140/+0xe148 hold raw pointers into one
 * vmalloc'ed 0x3de180-byte dev_state; here each port owns two vzalloc'ed
 * ring arrays and the block is derived from the CPU index.
 */
static struct tg_ring_cpu *tg_ring_block(struct tg_port_state *ps,
					 unsigned int which,
					 unsigned int cpu)
{
	struct tg_ring_cpu *ring;

	if (cpu >= tg_ring_blocks)
		return NULL;
	ring = smp_load_acquire(&ps->rings[which & 1]);
	if (!ring)
		return NULL;
	return (struct tg_ring_cpu *)((u8 *)ring +
				      (size_t)cpu * TG_BLOCK_SIZE);
}

/*
 * tg_ring_reset - vendor FUN_00100650 via FUN_0010068c (0x100650/0x10068c).
 *
 * memset one 0x3d00 block and seed lat_min with 0xffffffff so account can
 * tell "no sample" from a real zero-latency sample.
 */
static void tg_ring_reset(struct tg_ring_cpu *ring)
{
	unsigned int cpu, i;

	for_each_online_cpu(cpu) {
		struct tg_ring_cpu *blk =
			(struct tg_ring_cpu *)((u8 *)ring +
					       (size_t)cpu * TG_BLOCK_SIZE);

		memset(blk, 0, TG_BLOCK_SIZE);
		for (i = 0; i < TG_STREAM_SLOTS; i++)
			blk->slot[i].lat_min = 0xffffffff;
	}
}

/*
 * tg_ring_alloc - allocate the two statistics rings of a port.
 *
 * ADAPTED: the vendor vmallocs a fixed 0x3de180-byte dev_state (SET_GLOBAL
 * path in ioctl 0x101430) whose two 0x1e8000 rings cover 128 CPU blocks.
 * Here the size follows nr_cpu_ids and the rings are allocated on first
 * configuration and kept until module exit; only the pointers are
 * published, and the contents are reset per swap.
 */
static int tg_ring_alloc(struct tg_port_state *ps)
{
	size_t size = (size_t)tg_ring_blocks * TG_BLOCK_SIZE;
	unsigned int i;

	if (smp_load_acquire(&ps->rings[0]))
		return 0;
	for (i = 0; i < TG_RING_NR; i++) {
		struct tg_ring_cpu *ring = vzalloc(size);

		if (!ring) {
			while (i--)
				vfree(ps->rings[i]);
			ps->rings[0] = NULL;
			ps->rings[1] = NULL;
			return -ENOMEM;
		}
		tg_ring_reset(ring);
		smp_store_release(&ps->rings[i], ring);
	}
	return 0;
}

/* 64-bit time_after_eq for the jiffies deadline (avoids unsigned long) */
static inline bool tg_after_eq64(u64 a, u64 b)
{
	return (s64)(a - b) >= 0;
}

/*
 * tg_maybe_swap - vendor traffic_gen_tx_task 0x100b10 ring hand-off.
 *
 * Every TX work item tests the deadline at ctx+0x428.  Exactly one CPU wins
 * the cmpxchg (old -> old + 100); it bumps the generation at ctx+0x430,
 * resets the retired ring of every port and swaps active/retired.  Losing
 * CPUs return immediately, as the vendor does.
 */
static void tg_maybe_swap(void)
{
	u64 old = READ_ONCE(tg_swap_jiffies);
	u64 now = jiffies;
	struct tg_port_state *ps;
	unsigned int i;

	if (!tg_after_eq64(now, old))
		return;
	for (;;) {
		u64 new = old + TG_SWAP_JIFFIES;

		if (new == old)
			return;
		if (try_cmpxchg64(&tg_swap_jiffies, &old, new))
			break;
		now = jiffies;
		if (!tg_after_eq64(now, old))
			return;
	}

	spin_lock_bh(&tg_ring_lock);
	tg_swap_gen++;
	for (i = 0; i < TG_MAX_PORTS; i++) {
		struct tg_ring_cpu *retired;

		ps = &tg_port_states[i];
		retired = smp_load_acquire(&ps->rings[tg_ring_active ^ 1]);
		if (retired)
			tg_ring_reset(retired);
	}
	tg_ring_active ^= 1;
	spin_unlock_bh(&tg_ring_lock);
}

/*
 * tg_rearm - vendor FUN_001010a0 (0x1010a0).
 *
 * The vendor recomputes each CPU's interval from the configured stream rates
 * and queues the work item on every CPU with a non-zero interval.  This
 * reconstruction has a single global interval and queued work, so re-arming
 * means kicking every CPU whose generator is currently enabled.
 */
static void tg_rearm(void)
{
	int cpu;

	if (!READ_ONCE(tg_running))
		return;
	for_each_online_cpu(cpu) {
		struct tg_cpu *tc = per_cpu_ptr(&tg_cpus, cpu);

		if (READ_ONCE(tc->running))
			queue_work_on(cpu, system_wq, &tc->work);
	}
}

/*
 * tg_port_by_dev - find a port_state attached to @dev.
 *
 * The vendor walks ctx+0x008 and compares dev_state+0x038.  Callers run
 * under packet_hook's RCU read lock (rx_handler_do and
 * fast_path_rx_noinvalidate_nostats).  ADAPTED: one flat port table stands
 * in for the list, still compared by the cached net_device pointer.
 */
static struct tg_port_state *tg_port_by_dev(struct net_device *dev)
{
	struct tg_port_state *ps;
	unsigned int i;

	if (!dev)
		return NULL;
	for (i = 0; i < TG_MAX_PORTS; i++) {
		ps = &tg_port_states[i];
		if (rcu_access_pointer(ps->dev) == dev)
			return ps;
	}
	return NULL;
}

/*
 * tg_rx_account - vendor traffic_gen_rx_account 0x102168.
 *
 * Accounts one measured frame in the active ring block of the current CPU.
 * Returns 1 when the frame was valid enough to consume, 0 otherwise.  Only
 * a bad magic or a bad flag byte advances the drop counters; frames whose
 * stream byte is outside 0..49 are ignored without counters (vendor checks
 * stream > 0x31 first).  Checksum errors, sequence regressions and latency
 * are folded into the stream's slot.
 *
 * f is deliberately non-const: on the fast path it points into the frame
 * and the vendor zeroes the checksum field before hashing; on the skb path
 * it points at a stack copy and only the copy is zeroed.  Keep both
 * behaviours identical to the vendor call sites.
 */
static int tg_rx_account(struct tg_port_state *ps, struct tg_footer *f,
			 const unsigned char *frame, unsigned int len)
{
	struct tg_ring_cpu *blk;
	struct tg_ring_slot *slot;
	unsigned int cpu = raw_smp_processor_id();
	unsigned int stream, bucket;
	u32 csum, clen, lat, ts;

	blk = tg_ring_block(ps, READ_ONCE(tg_ring_active), cpu);
	if (!blk)
		return 0;

	if (le16_to_cpu(f->magic) != TG_FOOTER_MAGIC)
		goto drop;
	stream = f->stream;
	if (stream >= TG_STREAM_SLOTS)
		return 0;

	if (f->flag != READ_ONCE(tg_footer_flag))
		goto drop;

	csum = le16_to_cpu(f->checksum);
	if (csum) {
		csum = csum == 0xffff ? 0 : csum;
		clen = be16_to_cpu(f->csum_len);
		f->checksum = 0;
		if (len < clen ||
		    (u16)ip_compute_csum(frame + (len - clen), clen) != csum) {
			blk->slot[stream].csum_err++;
			return 1;
		}
	}

	slot = &blk->slot[stream];
	slot->rx_pkts++;
	slot->rx_bytes += len;

	if (READ_ONCE(tg_seq_enable)) {
		u32 seq = be32_to_cpu(f->seq);

		if ((s32)(ps->expected_seq - seq) < 0)
			ps->expected_seq = seq;
		else
			slot->seq_err++;
	}

	if (le16_to_cpu(f->constant_random) == READ_ONCE(tg_constant_random)) {
		ts = be32_to_cpu(f->timestamp);
		lat = (u32)tg_read_cntpct() - ts;
		if (lat < slot->lat_min)
			slot->lat_min = lat;
		if (slot->lat_max < lat)
			slot->lat_max = lat;
		slot->lat_sum += lat;
		bucket = lat >> (READ_ONCE(tg_lat_shift) & 0x1f);
		if (bucket < ARRAY_SIZE(slot->hist))
			slot->hist[bucket]++;
	}
	return 1;
drop:
	blk->rx_drops++;
	blk->rx_drop_bytes += len;
	return 0;
}

/*
 * tg_rx_fast - vendor traffic_gen_rx_fast 0x1023a8, priority 4.
 *
 * Called by fast_path_rx_noinvalidate_nostats() for every fast-path frame.
 * Match the frame's device against the configured ports, account it and,
 * when consumed, release the bin buffer and return -1.  Returning 0 lets
 * the remaining handlers (and finally the priority-23 slow path) take it.
 */
static long tg_rx_fast(struct net_device *dev, struct fp_buf *fpb)
{
	struct tg_port_state *ps;
	struct tg_footer *f;
	unsigned char *addr = fp_buf_addr(fpb);
	unsigned int len = fp_buf_len(fpb);

	if (!dev || !addr || len < TG_FOOTER_LEN)
		return 0;
	f = (struct tg_footer *)(addr + len - TG_FOOTER_LEN);
	ps = tg_port_by_dev(dev);
	if (!ps)
		return 0;
	if (!tg_rx_account(ps, f, addr, len))
		return 0;
	skb_bin_free_buffer(addr);
	return -1;
}

/*
 * tg_rx - vendor traffic_gen_rx 0x102440, raw skb handler.
 *
 * The vendor copies 18 footer bytes out of the skb and hands account
 * skb_network_header()+skb->len+(data-network_header) as frame/length,
 * reconstituting the L3-relative window from the 5.6 sk_buff offsets
 * (head at 0xc8, data at 0xd0, len at 0x78, network_header at 0xbe).
 * The 6.18 accessors below express the same arithmetic.  A consumed skb is
 * freed with consume_skb() (vendor FUN_00100830) and the handler returns 1.
 */
static int tg_rx(struct sk_buff *skb)
{
	struct tg_port_state *ps;
	struct tg_footer f;
	unsigned char *frame;
	unsigned int len;

	if (!skb || !skb->dev || skb->len < TG_FOOTER_LEN)
		return 0;
	if (skb_copy_bits(skb, skb->len - TG_FOOTER_LEN, &f, TG_FOOTER_LEN))
		return 0;
	ps = tg_port_by_dev(skb->dev);
	if (!ps)
		return 0;
	frame = skb_network_header(skb);
	len = skb->len + (skb->data - frame);
	if (!tg_rx_account(ps, &f, frame, len))
		return 0;
	consume_skb(skb);
	return 1;
}

static struct fp_handler tg_fp_handler = {
	.handler	= tg_rx_fast,
	.prio		= FP_PRIO_TRAFFIC_GEN,
};

static struct fp_rx_handler tg_rx_node = {
	.prio		= FP_PRIO_TRAFFIC_GEN,
	.handler	= tg_rx,
};

/* Vendor SET_GLOBAL registers the raw node first, then the fast handler. */
static void tg_rx_register(void)
{
	if (tg_rx_registered)
		return;
	register_rx_handler_ignorefastpath(&tg_rx_node);
	if (register_fast_path(&tg_fp_handler, NULL))
		pr_warn("traffic_gen: priority-%u fast-path handler busy\n",
			FP_PRIO_TRAFFIC_GEN);
	else
		tg_fast_registered = true;
	tg_rx_registered = true;
}

/* Vendor release unregisters the raw node first, then the fast handler. */
static void tg_rx_unregister(void)
{
	if (!tg_rx_registered)
		return;
	unregister_rx_handler_ignorefastpath(&tg_rx_node);
	if (tg_fast_registered) {
		unregister_fast_path(&tg_fp_handler, NULL);
		tg_fast_registered = false;
	}
	tg_rx_registered = false;
	/* unregister_fast_path has no RCU barrier of its own */
	synchronize_net();
}

/*
 * tg_rx_attach - SET_GLOBAL with a non-zero interval.
 *
 * Vendor traffic_gen_set_iface registers the raw and fast handlers the
 * first time any interface is configured, then resolves the ifindex with
 * dev_get_by_index(); a failed lookup leaves that dev_state without a
 * device and still returns success.  Registration must therefore happen
 * even when ifindex is zero or unresolvable.
 *
 * ADAPTED: one attach slot instead of the vendor's keyed dev_state list, so
 * a second interface is refused with -EBUSY until the current one is
 * detached; an unresolvable ifindex keeps the current device rather than
 * replacing it with NULL.
 */
static int tg_rx_attach(u32 ifindex)
{
	struct net_device *dev = NULL, *old;

	if (ifindex)
		dev = dev_get_by_index(&init_net, (int)ifindex);

	down_write(&tg_rx_sem);
	old = rcu_dereference_protected(tg_rx_dev, 1);
	if (!dev) {
		tg_rx_attached = true;
		tg_rx_register();
		up_write(&tg_rx_sem);
		return 0;
	}
	if (old == dev) {
		tg_rx_register();
		up_write(&tg_rx_sem);
		dev_put(dev);
		return 0;
	}
	if (tg_rx_attached && old) {
		up_write(&tg_rx_sem);
		dev_put(dev);
		return -EBUSY;
	}
	spin_lock_bh(&tg_dev_lock);
	rcu_assign_pointer(tg_rx_dev, dev);
	tg_rx_attached = true;
	spin_unlock_bh(&tg_dev_lock);
	tg_rx_register();
	up_write(&tg_rx_sem);

	if (old)
		dev_put(old);
	return 0;
}

/* tg_rx_detach - SET_GLOBAL field 2 zero: last detach unregisters. */
static void tg_rx_detach(void)
{
	struct net_device *dev;

	down_write(&tg_rx_sem);
	spin_lock_bh(&tg_dev_lock);
	dev = rcu_dereference_protected(tg_rx_dev, 1);
	RCU_INIT_POINTER(tg_rx_dev, NULL);
	tg_rx_attached = false;
	spin_unlock_bh(&tg_dev_lock);
	tg_rx_unregister();
	up_write(&tg_rx_sem);
	if (dev)
		dev_put(dev);
}

/*
 * tg_dev_forget - drop every reference this module holds on @dev.
 *
 * Called from the (atomic) netdevice notifier and from exit.  The port and
 * RX-attach references are cleared under tg_dev_lock and released after the
 * lock, matching the vendor's dev_put() in traffic_gen_device_changed.  The
 * handlers stay registered: RX test mode is still enabled, the device is
 * simply gone, and frames can no longer match a port state.
 */
static void tg_dev_forget(struct net_device *dev)
{
	struct tg_port_state *ps;
	unsigned int i, refs = 0;

	spin_lock_bh(&tg_dev_lock);
	for (i = 0; i < TG_MAX_PORTS; i++) {
		ps = &tg_port_states[i];
		if (rcu_access_pointer(ps->dev) == dev) {
			RCU_INIT_POINTER(ps->dev, NULL);
			refs++;
		}
	}
	if (rcu_access_pointer(tg_rx_dev) == dev) {
		RCU_INIT_POINTER(tg_rx_dev, NULL);
		tg_rx_attached = false;
		refs++;
	}
	spin_unlock_bh(&tg_dev_lock);

	while (refs--)
		dev_put(dev);
}

/*
 * tg_port_set_dev - cache the configured interface in the port state.
 *
 * The vendor holds dev_state+0x038 with a reference obtained from
 * dev_get_by_index() at SET_GLOBAL/SET_PORT time.  Caching it here lets the
 * TX worker skip a lookup and gives the RX handlers a stable comparison
 * target.  A missing or zero ifindex drops the reference instead of
 * failing the config, preserving the previous permissive ABI.
 */
static void tg_port_set_dev(struct tg_port_state *ps, s32 ifindex)
{
	struct net_device *dev = NULL, *old;

	if (ifindex > 0)
		dev = dev_get_by_index(&init_net, ifindex);

	spin_lock_bh(&tg_dev_lock);
	old = rcu_dereference_protected(ps->dev, 1);
	rcu_assign_pointer(ps->dev, dev);
	spin_unlock_bh(&tg_dev_lock);
	if (old)
		dev_put(old);
}

/* --------------------------------------------------------------------- */
/* transmission                                                          */

/*
 * tg_tx_ring_account - vendor traffic_gen_tx_task 0x100b10 accounting.
 *
 * The vendor keeps the pending packet/byte pair in the first 8 bytes of the
 * stream's ring slot: a frame the device refused (return 0) is counted
 * there and merged into tx_pkts/tx_bytes as soon as a transmission
 * succeeds; a hard error drops it, and the next ring reset clears it.
 *
 * ADAPTED: the vendor drains up to 32 frames per stream in one tx_task and
 * resolves the pending pair at the end of that call (FUN_001003b8); this
 * reconstruction attempts one frame per stream per hrtimer tick, so the
 * pair simply survives in the slot until the next success, a hard error or
 * the ring swap.
 */
static void tg_tx_ring_account(struct tg_port_state *ps, unsigned int len,
			       int ret)
{
	struct tg_ring_cpu *blk;
	struct tg_ring_slot *slot;
	unsigned int cpu;

	if (ps->slot >= TG_STREAM_SLOTS)
		return;

	cpu = get_cpu();
	blk = tg_ring_block(ps, READ_ONCE(tg_ring_active), cpu);
	if (!blk) {
		put_cpu();
		return;
	}

	slot = &blk->slot[ps->slot];
	if (ret >= 1) {
		slot->tx_pkts++;
		slot->tx_bytes += len;
		slot->tx_pkts += slot->pending_pkts;
		slot->tx_bytes += slot->pending_bytes;
		slot->pending_pkts = 0;
		slot->pending_bytes = 0;
	} else if (ret == 0) {
		slot->pending_pkts++;
		slot->pending_bytes += len;
	} else {
		slot->pending_pkts = 0;
		slot->pending_bytes = 0;
	}
	put_cpu();
}

/*
 * tg_emit_one - build and send one frame for @port.
 *
 * Vendor traffic_gen_tx_task builds the frame and hands it to the ring
 * descriptor path.  Here the cached dev_state+0x038 device is used (a
 * reference is taken for the duration), and the frame either goes back into
 * the local stack when its device is the RX-test attach point, or through
 * the packet_hook fast path exactly as before.  The RX-test branch is
 * serialised against handler deregistration by tg_rx_sem.
 */
static int tg_emit_one(int port_idx, gfp_t gfp)
{
	struct tg_port_state *ps = &tg_port_states[port_idx];
	struct tg_port_cfg *c = &tg_ports[port_idx];
	struct net_device *dev;
	unsigned char *buf;
	unsigned int len;
	int ret;

	if (!c->ifindex)
		return -EINVAL;

	rcu_read_lock();
	dev = rcu_dereference(ps->dev);
	if (dev)
		dev_hold(dev);
	rcu_read_unlock();
	if (!dev)
		return -ENODEV;

	len = c->frame_len;
	if (len < ETH_HLEN)
		len = ETH_HLEN;
	if (len > 0xffff)
		len = 0xffff;

	buf = skb_bin_alloc_buffer(gfp);
	if (!buf) {
		dev_put(dev);
		return -ENOMEM;
	}

	tg_build(&tg_builders[port_idx], buf, len);

	{
		struct fp_buf fpb;

		fp_buf_set(&fpb, buf, len);
		down_read(&tg_rx_sem);
		if (rcu_access_pointer(tg_rx_dev) == dev &&
		    rcu_access_pointer(dev->fp.stuff)) {
			/* vendor RX test: reinject through priority 4 */
			fast_path_rx_noinvalidate_nostats(dev, &fpb);
			ret = 1;
		} else {
			ret = fast_path_tx(dev, &fpb);
		}
		up_read(&tg_rx_sem);
	}

	dev_put(dev);

	tg_tx_ring_account(ps, len, ret);

	if (ret >= 1) {
		struct tg_cpu *tc = this_cpu_ptr(&tg_cpus);

		tc->packets++;
		tc->bytes += len;
	}
	return ret;
}

static void tg_tx_work(struct work_struct *work)
{
	struct tg_cpu *tc = container_of(work, struct tg_cpu, work);
	unsigned int i;

	if (!READ_ONCE(tg_running) || !tc->running)
		return;

	tg_maybe_swap();

	for (i = 0; i < READ_ONCE(tg_nr_ports); i++) {
		int ret = tg_emit_one(i, GFP_ATOMIC);

		if (ret < 0 && ret != -ENODEV && ret != -EINVAL)
			tc->errors++;
	}
}

static enum hrtimer_restart tg_hrtimer(struct hrtimer *t)
{
	struct tg_cpu *tc = container_of(t, struct tg_cpu, timer);

	if (!READ_ONCE(tg_running) || !tc->running)
		return HRTIMER_NORESTART;

	/* vendor: queue_work_on(cpu, system_wq, &work) */
	queue_work_on(tc->cpu, system_wq, &tc->work);
	hrtimer_forward_now(t, ns_to_ktime(tc->interval_ns));
	return HRTIMER_RESTART;
}

/* --------------------------------------------------------------------- */
/* start / stop                                                          */

static int tg_start_cpu(int cpu)
{
	struct tg_cpu *tc = per_cpu_ptr(&tg_cpus, cpu);

	if (tc->running)
		return 0;
	tc->running = true;
	tc->interval_ns = READ_ONCE(tg_interval_ns);
	hrtimer_start(&tc->timer, ns_to_ktime(tc->interval_ns),
		      HRTIMER_MODE_REL_PINNED);
	return 0;
}

static void tg_stop_cpu(int cpu)
{
	struct tg_cpu *tc = per_cpu_ptr(&tg_cpus, cpu);

	if (!tc->running)
		return;
	tc->running = false;
	hrtimer_cancel(&tc->timer);
	cancel_work_sync(&tc->work);
}

static void tg_start_all(void)
{
	int cpu;

	if (!READ_ONCE(tg_running))
		WRITE_ONCE(tg_swap_jiffies, jiffies + TG_SWAP_JIFFIES);
	WRITE_ONCE(tg_running, true);
	for_each_online_cpu(cpu)
		tg_start_cpu(cpu);
}

static void tg_stop_all(void)
{
	int cpu;

	WRITE_ONCE(tg_running, false);
	for_each_online_cpu(cpu)
		tg_stop_cpu(cpu);
}

/* --------------------------------------------------------------------- */
/* control plane                                                         */

/*
 * tg_dev_event - vendor traffic_gen_device_changed 0x1011d0.
 *
 * The vendor only acts on event 6 (NETDEV_UNREGISTER): it walks the
 * dev_state list, matches dev_state+0x038, prints the device name, drops
 * the reference with dev_put(), clears the cached pointer and re-arms the
 * TX work (FUN_001010a0).  The notifier runs in atomic context, so the
 * bookkeeping is done under tg_dev_lock and the handler pair is left
 * registered; a later SET_GLOBAL disable or module exit releases it.
 */
static int tg_dev_event(struct notifier_block *nb, unsigned long event,
			void *ptr)
{
	struct net_device *dev = netdev_notifier_info_to_dev(ptr);

	if (event != NETDEV_UNREGISTER)
		return NOTIFY_DONE;

	pr_info("traffic_gen: unregister device: %s\n", dev->name);
	tg_dev_forget(dev);
	tg_rearm();
	return NOTIFY_DONE;
}

static struct notifier_block tg_notifier = {
	.notifier_call = tg_dev_event,
};

static int tg_open(struct inode *inode, struct file *file)
{
	return 0;
}

static int tg_release(struct inode *inode, struct file *file)
{
	return 0;
}

/*
 * tg_port_cfg_from_user - copy the 0x3d0-byte port config.
 *
 * ADAPTED: the vendor's struct is a dense binary layout whose field offsets
 * are visible in traffic_gen_packet_builder_init (the tests listed above).
 * Only the fields this reconstruction interprets are copied; the remaining
 * bytes stay opaque and do not affect the ioctl result.
 */
static int tg_port_cfg_from_user(struct tg_port_cfg *cfg,
				 const void __user *arg)
{
	u8 *raw;

	memset(cfg, 0, sizeof(*cfg));

	raw = kzalloc(TG_CFG_SIZE, GFP_KERNEL);
	if (!raw)
		return -ENOMEM;
	if (copy_from_user(raw, arg, TG_CFG_SIZE)) {
		kfree(raw);
		return -EFAULT;
	}

	/*
	 * Vendor request prefix (REA instruction evidence, 0x101430):
	 *	0x1016b0 ldr w1,[x23,#0x4]	ifindex
	 *	0x1016c0 ldr w21,[x23,#0x8]	slot
	 *	0x1016e0 ldr w1,[x23,#0x0]	mode
	 *	0x101724 ldr w2,[x23,#0x10]	frame_len
	 * The previous decode used a non-vendor layout here; the builder
	 * header-template mapping (vendor cfg+0x28/+0x2c) stays a recorded
	 * residual, so the remaining L2/L3 builder fields are zeroed.
	 */
	cfg->mode		= *(u32 *)(raw + 0x00);
	cfg->ifindex		= *(s32 *)(raw + 0x04);
	cfg->slot		= *(u32 *)(raw + 0x08);
	cfg->frame_len		= *(u32 *)(raw + 0x10);

	cfg->set_random_bytes	= *(u32 *)(raw + 0x12c) != 0;
	cfg->set_random_u8s	= *(u32 *)(raw + 0x150) != 0;
	cfg->set_random_u16s	= *(u32 *)(raw + 0x154) != 0;
	cfg->set_random_u32s	= *(u32 *)(raw + 0x158) != 0;
	cfg->ip_hdr0		= raw[0x39c] & 1;
	cfg->ip_hdr1		= raw[0x3a4] & 1;
	cfg->ipv6_hdr0		= raw[0x3ac] & 1;
	cfg->ipv6_hdr1		= raw[0x3b4] & 1;
	cfg->use_udp		= *(s32 *)(raw + 0x3bc) != -1;
	cfg->add_udp_csum	= raw[0x3c0] & 1;
	cfg->use_tcp		= *(s32 *)(raw + 0x3c4) != -1;
	cfg->set_data		= *(u32 *)(raw + 0x3c8) != 0;
	cfg->fill_footer	= raw[0x3cd] & 1;
	/* vendor builder+0x3ce: checksum split point, 0xffff disables */
	cfg->csum_len		= *(u16 *)(raw + 0x3ce);

	kfree(raw);
	return 0;
}

/*
 * tg_rx_dev_get - take a reference on the SET_GLOBAL attach device.
 *
 * tg_rx_dev is RCU-published and cleared by the netdevice notifier; holding
 * a reference keeps the device alive across the RTNL section below.
 */
static struct net_device *tg_rx_dev_get(void)
{
	struct net_device *dev;

	rcu_read_lock();
	dev = rcu_dereference(tg_rx_dev);
	if (dev)
		dev_hold(dev);
	rcu_read_unlock();
	return dev;
}

/*
 * tg_bin_prepare - vendor traffic_gen_ioctl 0x101430 set-stream bin growth.
 *
 * Official behavior: a stream config whose frame does not fit the current
 * skb_bin frame capacity, or exceeds the attached device dummy MTU + 0xe,
 * first grows the shared bins when dev->mtu is larger than the recorded
 * request: rtnl_lock(); release the previous request; record dev->mtu;
 * request dev->mtu + 0xe; rtnl_unlock().  A frame that still does not fit
 * afterwards is rejected with -EINVAL ("too big packet for %s"), exactly
 * like the vendor.
 *
 * ADAPTED: the vendor compares the frame length against the per-CPU
 * per_cpu_skb_bin.max_len (per_cpu_skb_bin+0x2034); this port has one
 * global class, so skb_bin_state.max_len is the equivalent capacity.  With
 * no SET_GLOBAL device attached the vendor skips both checks; this port
 * grows the class for the frame itself so tg_build() can never write past
 * the bin.
 */
static int tg_bin_prepare(u32 frame_len)
{
	struct net_device *dev = tg_rx_dev_get();
	u32 cap = READ_ONCE(skb_bin_state.max_len);
	u32 l2mtu, mtu;
	int ret = 0;

	if (!dev) {
		/* adaptation: vendor skips all checks without a dev_state */
		if (frame_len <= cap)
			goto out;
		rtnl_lock();
		if (tg_bin_len)
			skb_bin_release(TG_BIN_NAME);
		tg_bin_len = frame_len;
		pr_info("traffic_gen_set_stream: bigger dummy mtu %u\n",
			tg_bin_len);
		skb_bin_request(TG_BIN_NAME, (int)tg_bin_len + 0xe);
		rtnl_unlock();
		goto out;
	}

	/* vendor 0x101720/0x10172c: l2mtu short-circuits the mtu growth */
	l2mtu = READ_ONCE(dev->l2mtu);
	if (l2mtu) {
		if (l2mtu + 0xe < frame_len) {
			pr_info("traffic_gen_set_stream: too big packet for %s\n",
				dev->name);
			ret = -EINVAL;
		}
		goto out;
	}

	mtu = READ_ONCE(dev->mtu);
	/* vendor 0x101748/0x101758/0x101764: within bin and mtu+0xe */
	if (frame_len <= cap && frame_len <= mtu + 0xe)
		goto out;

	/* vendor 0x101768: grow only when dev->mtu exceeds the record */
	if (mtu > tg_bin_len) {
		rtnl_lock();
		if (tg_bin_len)
			skb_bin_release(TG_BIN_NAME);
		tg_bin_len = mtu;
		pr_info("traffic_gen_set_stream: bigger dummy mtu %u\n",
			tg_bin_len);
		skb_bin_request(TG_BIN_NAME, (int)tg_bin_len + 0xe);
		rtnl_unlock();
		cap = READ_ONCE(skb_bin_state.max_len);
	}

	/* vendor 0x1017b0/0x1017c0: still too big -> -EINVAL (0xffffffea) */
	if (frame_len > cap || frame_len > mtu + 0xe) {
		pr_info("traffic_gen_set_stream: too big packet for %s\n",
			dev->name);
		ret = -EINVAL;
	}
out:
	if (dev)
		dev_put(dev);
	return ret;
}

static long tg_ioctl(struct file *file, unsigned int cmd, unsigned long arg)
{
	void __user *uarg = (void __user *)arg;
	long ret = 0;

	switch (cmd) {
	case TG_IOC_SET_GLOBAL: {
		u8 cfg[0x0c];
		u32 usec, ifindex;
		int c;

		if (copy_from_user(cfg, uarg, sizeof(cfg)))
			return -EFAULT;
		/*
		 * Vendor traffic_gen_set_iface (inside ioctl 0x101430):
		 *   +0 interval in microseconds, 0 removes the dev_state
		 *   +4 key used to look the dev_state up
		 *   +8 ifindex of the RX-test device
		 * A non-zero interval also lazily registers the handler pair.
		 */
		usec = *(u32 *)cfg;
		ifindex = *(u32 *)(cfg + 8);

		if (usec) {
			mutex_lock(&tg_lock);
			tg_interval_ns = (u64)usec * 1000ULL;
			/* vendor FUN_001010a0: running CPUs pick up the period */
			for_each_online_cpu(c) {
				struct tg_cpu *tc = per_cpu_ptr(&tg_cpus, c);

				if (!READ_ONCE(tc->running))
					continue;
				tc->interval_ns = tg_interval_ns;
				hrtimer_start(&tc->timer,
					      ns_to_ktime(tc->interval_ns),
					      HRTIMER_MODE_REL_PINNED);
			}
			mutex_unlock(&tg_lock);
			ret = tg_rx_attach(ifindex);
		} else {
			tg_rx_detach();
		}
		return ret;
	}

	case TG_IOC_SET_PORT: {
		struct tg_port_cfg cfg;
		struct tg_builder *b;
		struct tg_port_state *ps;
		u32 slot;

		/* vendor 0x101430: the 0x3d0 request carries mode/ifindex/slot */
		ret = tg_port_cfg_from_user(&cfg, uarg);
		if (ret)
			return ret;
		/* vendor 0x1016c4: slot must be < 0x32, else -EINVAL */
		slot = cfg.slot;
		if (slot >= TG_STREAM_SLOTS)
			return -EINVAL;

		/* vendor 0x1016f4: mode 0 removes the slot, no size checks */
		if (!cfg.mode) {
			mutex_lock(&tg_lock);
			ps = &tg_port_states[slot];
			memset(&tg_ports[slot], 0, sizeof(tg_ports[slot]));
			tg_builder_init(&tg_builders[slot], &tg_ports[slot]);
			ps->slot = 0xff;
			ps->expected_seq = 0;
			mutex_unlock(&tg_lock);
			tg_port_set_dev(ps, 0);
			tg_rearm();
			return 0;
		}

		/* vendor 0x1016fc: an already valid slot is rejected */
		mutex_lock(&tg_lock);
		if (tg_ports[slot].mode) {
			mutex_unlock(&tg_lock);
			pr_info("traffic_gen_set_stream: already valid\n");
			return -EINVAL;
		}
		mutex_unlock(&tg_lock);

		/* vendor 0x101430: grow/reject before the stream is stored */
		ret = tg_bin_prepare(cfg.frame_len);
		if (ret)
			return ret;

		mutex_lock(&tg_lock);
		ps = &tg_port_states[slot];
		ret = tg_ring_alloc(ps);
		if (ret) {
			mutex_unlock(&tg_lock);
			return ret;
		}
		tg_ports[slot] = cfg;
		b = &tg_builders[slot];
		tg_builder_init(b, &cfg);
		ps->slot = (u8)slot;
		ps->expected_seq = 0;
		/* vendor builder+0x08 / +0x43c */
		b->stream = ps->slot;
		b->seq = 1;
		if ((int)slot + 1 > tg_nr_ports)
			tg_nr_ports = slot + 1;
		mutex_unlock(&tg_lock);

		tg_port_set_dev(ps, cfg.ifindex);
		tg_rearm();
		return 0;
	}

	case TG_IOC_GET_STATS: {
		void *buf = vzalloc(TG_STATS_SIZE);
		u32 key = 0;
		unsigned int which, i, h;
		int c;

		if (!buf)
			return -ENOMEM;
		/* vendor reads the requested key from the user buffer */
		(void)get_user(key, (u32 __user *)uarg);

		mutex_lock(&tg_lock);
		{
			u64 *p = buf;
			u64 pkts = 0, bytes = 0;

			for_each_online_cpu(c) {
				struct tg_cpu *tc = per_cpu_ptr(&tg_cpus, c);

				pkts += tc->packets;
				bytes += tc->bytes;
			}
			p[0] = pkts;
			p[1] = bytes;
			p[2] = tg_nr_ports;
			p[3] = tg_interval_ns;
		}

		/*
		 * ADAPTED: the vendor's 0x3d40 reply starts with key/generation
		 * at 0/4.  The pre-existing ioctl ABI above already occupies
		 * 0..0x1f, so the vendor block is placed at its documented slot
		 * offsets with key at 0x40 and generation at 0x44: 50 slots of
		 * 0x138 bytes from 0x48, per-CPU blocks aggregated, then the
		 * rx drop totals at 0x3d30/0x3d34.
		 */
		*(u32 *)((u8 *)buf + 0x40) = key;
		*(u32 *)((u8 *)buf + 0x44) = READ_ONCE(tg_swap_gen);
		for (i = 0; i < TG_STREAM_SLOTS; i++) {
			u8 *dst = (u8 *)buf + 0x48 + i * TG_SLOT_SIZE;

			memset(dst, 0, 0x130);
			*(u32 *)(dst + 0x20) = 0xffffffff;
		}

		spin_lock_bh(&tg_ring_lock);
		which = tg_ring_active ^ 1;	/* read the retired ring */
		{
			u32 drops = 0, drop_bytes = 0;

			for (i = 0; i < TG_STREAM_SLOTS; i++) {
				struct tg_port_state *ps = &tg_port_states[i];
				struct tg_ring_slot agg;
				u8 *dst = (u8 *)buf + 0x48 +
					  i * TG_SLOT_SIZE;

				if (ps->slot != i)
					continue;
				memset(&agg, 0, sizeof(agg));
				agg.lat_min = 0xffffffff;
				for_each_online_cpu(c) {
					struct tg_ring_cpu *blk;
					struct tg_ring_slot *s;

					blk = tg_ring_block(ps, which, c);
					if (!blk)
						continue;
					s = &blk->slot[i];
					agg.tx_pkts += s->tx_pkts;
					agg.rx_pkts += s->rx_pkts;
					agg.tx_bytes += s->tx_bytes;
					agg.rx_bytes += s->rx_bytes;
					agg.seq_err += s->seq_err;
					agg.csum_err += s->csum_err;
					if (s->lat_min < agg.lat_min)
						agg.lat_min = s->lat_min;
					if (s->lat_max > agg.lat_max)
						agg.lat_max = s->lat_max;
					agg.lat_sum += s->lat_sum;
					for (h = 0; h < 64; h++)
						agg.hist[h] += s->hist[h];
					drops += blk->rx_drops;
					drop_bytes += blk->rx_drop_bytes;
				}
				*(u32 *)(dst + 0x00) = agg.tx_pkts;
				*(u32 *)(dst + 0x04) = agg.rx_pkts;
				*(u64 *)(dst + 0x08) = agg.tx_bytes;
				*(u64 *)(dst + 0x10) = agg.rx_bytes;
				*(u32 *)(dst + 0x18) = agg.seq_err;
				*(u32 *)(dst + 0x1c) = agg.csum_err;
				*(u32 *)(dst + 0x20) = agg.lat_min;
				*(u32 *)(dst + 0x24) = agg.lat_max;
				*(u64 *)(dst + 0x28) = agg.lat_sum;
				memcpy(dst + 0x30, agg.hist, sizeof(agg.hist));
			}
			*(u32 *)((u8 *)buf + 0x3d30) = drops;
			*(u32 *)((u8 *)buf + 0x3d34) = drop_bytes;
		}
		spin_unlock_bh(&tg_ring_lock);
		mutex_unlock(&tg_lock);

		ret = copy_to_user(uarg, buf, TG_STATS_SIZE) ? -EFAULT : 0;
		vfree(buf);
		return ret;
	}

	case TG_IOC_CPU_CTL: {
		struct { s32 cpu; s32 start; u32 pad[2]; } ctl;

		if (copy_from_user(&ctl, uarg, sizeof(ctl)))
			return -EFAULT;
		if (ctl.cpu < 0 || ctl.cpu >= nr_cpu_ids)
			return -EINVAL;
		if (!cpu_online(ctl.cpu))
			return -ENODEV;
		if (ctl.start) {
			WRITE_ONCE(tg_running, true);
			tg_start_cpu(ctl.cpu);
		} else {
			tg_stop_cpu(ctl.cpu);
		}
		return 0;
	}

	case TG_IOC_ALL_CTL: {
		s32 start;

		if (get_user(start, (s32 __user *)uarg))
			return -EFAULT;
		if (start)
			tg_start_all();
		else
			tg_stop_all();
		return 0;
	}

	case TG_IOC_GET_STATE: {
		struct {
			u32 running;
			u32 nr_ports;
			u64 interval_ns;
			u64 ns_per_cycle;
			u8  pad[0x18];
		} st = {};

		st.running = READ_ONCE(tg_running);
		st.nr_ports = READ_ONCE(tg_nr_ports);
		st.interval_ns = READ_ONCE(tg_interval_ns);
		st.ns_per_cycle = tg_ns_per_cycle;
		return copy_to_user(uarg, &st, sizeof(st)) ? -EFAULT : 0;
	}

	case TG_IOC_GET_COUNTERS: {
		u8 *buf = kzalloc(0x808, GFP_KERNEL);
		int cpu, i;

		if (!buf)
			return -ENOMEM;
		mutex_lock(&tg_lock);
		i = 0;
		for_each_online_cpu(cpu) {
			struct tg_cpu *tc = per_cpu_ptr(&tg_cpus, cpu);

			if (8 + i * 16 + 16 > 0x808)
				break;
			*(u64 *)(buf + 8 + i * 16) = tc->packets;
			*(u64 *)(buf + 16 + i * 16) = tc->bytes;
			i++;
		}
		*(u32 *)buf = nr_cpu_ids;
		mutex_unlock(&tg_lock);
		ret = copy_to_user(uarg, buf, 0x808) ? -EFAULT : 0;
		kfree(buf);
		return ret;
	}

	default:
		return -ENOTTY;
	}
}

static const struct file_operations tg_fops = {
	.owner		= THIS_MODULE,
	.open		= tg_open,
	.release	= tg_release,
	.unlocked_ioctl	= tg_ioctl,
	.compat_ioctl	= tg_ioctl,
	.llseek		= noop_llseek,
};

static struct miscdevice tg_miscdev = {
	.minor	= MISC_DYNAMIC_MINOR,
	.name	= TG_NAME,
	.fops	= &tg_fops,
	.mode	= 0600,
};

/* --------------------------------------------------------------------- */
/* init / exit                                                           */

static int __init tg_init(void)
{
	unsigned long freq = 0;
	unsigned int i;
	int cpu, err;

	/* vendor: read cntfrq_el0 and derive ns-per-cycle x 2^24 */
	asm volatile("mrs %0, cntfrq_el0" : "=r"(freq));
	if ((freq & 0xffffffff) != 0)
		tg_ns_per_cycle = (u32)(0x3b9aca00000000ULL / (freq & 0xffffffff));

	/* the ring and footer layouts are a hard ABI with the vendor */
	BUILD_BUG_ON(sizeof(struct tg_ring_slot) != TG_SLOT_SIZE);
	BUILD_BUG_ON(offsetof(struct tg_ring_cpu, rx_drops) != 0x3cf0);
	BUILD_BUG_ON(sizeof(struct tg_ring_cpu) != TG_BLOCK_SIZE);
	BUILD_BUG_ON(sizeof(struct tg_footer) != TG_FOOTER_LEN);

	get_random_bytes(&per_cpu_tg_rand.seed, 2);
	get_random_bytes(&tg_constant_random, sizeof(tg_constant_random));
	tg_ring_blocks = nr_cpu_ids > 0 ? (unsigned int)nr_cpu_ids : 1;
	tg_swap_jiffies = jiffies + TG_SWAP_JIFFIES;
	for (i = 0; i < TG_MAX_PORTS; i++)
		tg_port_states[i].slot = 0xff;

	/*
	 * ADAPTED: the vendor resolves ip6_route_output_flags with
	 * __symbol_get() because it builds IPv6 outer headers at runtime.
	 * This reconstruction only emits L2 frames through fast_path_tx(),
	 * so the symbol is not needed; the get/put pair is omitted rather
	 * than left dangling (__symbol_put() BUG_ONs when absent).
	 */

	for_each_possible_cpu(cpu) {
		struct tg_cpu *tc = per_cpu_ptr(&tg_cpus, cpu);

		tc->cpu = cpu;
		/* ADAPTED: 6.18 replaced hrtimer_init()+function assignment with
		 * the single hrtimer_setup() call.
		 */
		hrtimer_setup(&tc->timer, tg_hrtimer, CLOCK_MONOTONIC,
			      HRTIMER_MODE_REL);
		INIT_WORK(&tc->work, tg_tx_work);
	}

	err = register_netdevice_notifier(&tg_notifier);
	if (err) {
		pr_err("traffic_gen: register_netdevice_notifier failed\n");
		return err;
	}

	err = misc_register(&tg_miscdev);
	if (err) {
		unregister_netdevice_notifier(&tg_notifier);
		pr_err("traffic_gen: failed to register char device\n");
		return err;
	}

	/*
	 * Official init_module (0x1024f8) performs no skb_bin_request();
	 * the set-stream path grows the bins on demand (tg_bin_prepare).
	 */

	pr_info("traffic_gen: loaded (%u CPUs)\n", nr_cpu_ids);
	return 0;
}

static void __exit tg_exit(void)
{
	struct net_device *rxdev;
	unsigned int i;
	int cpu;

	tg_stop_all();
	for_each_possible_cpu(cpu) {
		struct tg_cpu *tc = per_cpu_ptr(&tg_cpus, cpu);

		cancel_work_sync(&tc->work);
	}
	misc_deregister(&tg_miscdev);
	unregister_netdevice_notifier(&tg_notifier);

	/* no TX work can inject any more; drop the RX handler pair */
	down_write(&tg_rx_sem);
	tg_rx_unregister();
	up_write(&tg_rx_sem);

	rxdev = rcu_access_pointer(tg_rx_dev);
	if (rxdev)
		tg_dev_forget(rxdev);

	for (i = 0; i < TG_MAX_PORTS; i++) {
		struct tg_port_state *ps = &tg_port_states[i];
		struct net_device *dev;

		spin_lock_bh(&tg_dev_lock);
		dev = rcu_dereference_protected(ps->dev, 1);
		RCU_INIT_POINTER(ps->dev, NULL);
		spin_unlock_bh(&tg_dev_lock);
		if (dev)
			dev_put(dev);
		if (ps->rings[0])
			vfree(ps->rings[0]);
		if (ps->rings[1])
			vfree(ps->rings[1]);
		ps->rings[0] = NULL;
		ps->rings[1] = NULL;
	}
	/*
	 * Official cleanup_module (0x1025a0) leaves its dummy request
	 * registered; that would keep a pointer into this module rodata after
	 * unload.  Release only a request this module actually made.
	 */
	if (tg_bin_len) {
		skb_bin_release(TG_BIN_NAME);
		tg_bin_len = 0;
	}
}

module_init(tg_init);
module_exit(tg_exit);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("RouterOS traffic generator (reconstructed)");
MODULE_AUTHOR("RouterOS reverse-engineering project");
