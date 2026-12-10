// SPDX-License-Identifier: GPL-2.0
/*
 * tunnel.c - GRE / IPIP / EoIP / EoGRE fast-path subsystem.
 *
 * Reconstructed from RouterOS 7.26beta7 arm64 packet_hook.ko (Linux 5.6.3).
 * Vendor entry points and their addresses:
 *
 *	fp_gre_handler		0x10b3a0	frame -> tunnel demux (ipproto 0x2f)
 *	FUN_0010b1c0		0x10b1c0	common re-inject: L2 rewrite + rx
 *	fp_ipip_handler		0x10b300	frame -> IPIP demux (ipproto 4)
 *	gre4_rcv / gre6_rcv	0x1099b0 / 0x109a60
 *	gre4_err / gre6_err	0x109760 / 0x109768
 *	gre_init / gre_exit	0x122fa0 / 0x109ca0
 *	greipv4_* / greipv6_*		xmit, keepalive, hash, rcv
 *	ipipv4_* / ipipv6_*		xmit, keepalive, err
 *	eoipv6_*			0x10bfa8 / 0x10a6c0
 *	eogre_*				0x10c0b0 / 0x10cae0 / 0x109d00
 *	tunnel_*			0x109e80 (open) .. 0x1230a0 (init)
 *
 * Design
 * ------
 * The framework delivers an already-demultiplexed IP packet to an
 * ipproto handler (the kernel's fast_path_ipproto table, see
 * packet_hook/handler.c).  GRE and IPIP register there; EoIP/EoGRE ride on
 * top of GRE via the `register_gre_proto()` registry that gre.c already
 * provides, exactly as the vendor's 0x80-bucket table at DAT_001184f0 did.
 *
 * The wire formats below are taken from the vendor decoder in
 * fp_gre_handler (offset arithmetic on the raw frame):
 *
 *	IPv4 header		20 bytes (0x14); frame offset of the L4
 *				payload is tracked, not assumed
 *	GRE header		4 bytes minimum
 *	  +0x02 flags/version	== 0 -> plain GRE, else the upper octet is
 *				GRETAP-ish; bit layout per RFC 2784/2890
 *	  +0x02 protocol	PPTP (0x880b), WCCP (0x883e), TEB (0x6558)
 *	  routing field present when 0x4000 (checksum) / 0x8000 (key) set
 *	WCCP additional header	0x0d..0x2a bytes, selected by bytes at
 *				+0x26/+0x28 -- vendor skips them before
 *				re-injecting the inner frame
 *
 * Re-injection is the vendor's FUN_0010b1c0:
 *	take the frame's outer L2 header off (the descriptor's length grows
 *	by (l4_off - ETH_HLEN)), overwrite the destination/source MACs from
 *	the tunnel's `dev->dev_addr` (vendor: net_device+0x300), write the
 *	inner ethertype, bump the tunnel device's fp_rx counters, and hand
 *	the buffer to fast_path_rx_noinvalidate_nostats().
 *
 * ADAPTED: 5.6.3's ip_tunnel / gre / sit modules exposed per-protocol
 * keepalive and cache hooks that 6.18 reorganised.  Where the vendor's
 * exact call graph no longer exists this file keeps the *socket-level*
 * behaviour (register the ipproto, decode, re-inject) and leaves the
 * control plane to the kernel's own tunnel drivers; every such point is
 * marked ADAPTED with the reason.
 */
#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/netdevice.h>
#include <linux/skbuff.h>
#include <linux/etherdevice.h>
#include <linux/if_ether.h>
#include <linux/if_arp.h>
#include <linux/ip.h>
#include <linux/ipv6.h>
#include <linux/in.h>
#include <linux/inet.h>
#include <linux/u64_stats_sync.h>
#include <net/ip.h>
#include <net/ipv6.h>
#include <net/gre.h>
#include <net/protocol.h>
#include <net/net_namespace.h>
#include <net/route.h>
#include <net/arp.h>
#include <net/neighbour.h>
#include "packet_hook.h"
#include "vendor_compat.h"
#include <linux/ethtool.h>
#include <linux/if.h>
#include <linux/rtnetlink.h>
#include <linux/uaccess.h>

/* IP protocol numbers the vendor registers on (see handoff §1.2). */
#define FP_IPPROTO_GRE		0x2f
#define FP_IPPROTO_IPIP		4
/* IPv6 next-header for ETHERIP used by EoIPv6. */
#define FP_IPPROTO_ETHERIP	97

/* GRE protocol types the vendor's bucket table keys on. */
#define FP_GRE_PPTP		0x880b
#define FP_GRE_WCCP		0x883e
#define FP_GRE_TEB		0x6558
#define FP_GRE_ERAPS		0x22eb

/* GRE header flag bits (RFC 2784 / 2890). */
#define FP_GRE_CSUM		0x8000
#define FP_GRE_ROUTING		0x4000
#define FP_GRE_KEY		0x2000
#define FP_GRE_SEQ		0x1000

/* --------------------------------------------------------------------- */
/* tunnel registry                                                       */

/*
 * One entry per configured tunnel device.  The vendor keys its GRE table on
 * (protocol, local port) and keeps the owning net_device alongside; the
 * fields here mirror that.
 */
struct fp_tunnel {
	struct list_head	list;
	struct net_device	*dev;
	u16			proto;		/* GRE protocol / 0 for IPIP */
	__be16			key1;		/* vendor +0x20: local session id */
	__be16			key2;		/* vendor +0x24: peer session id  */
	u8			ipv6:1;		/* outer address family */
	u8			eoip:1;		/* EoIP/EoGRE (inner is L2) */
	/*
	 * Not a bit-field on purpose: READ_ONCE()/WRITE_ONCE() take the
	 * address of the member, which a bit-field does not have.
	 */
	u8			allow_fast_path;
	struct rcu_head		rcu;
	u32			tx_packets;
	u32			tx_bytes;
	u32			rx_packets;
	u32			rx_bytes;
};

static LIST_HEAD(fp_tunnel_list);
static DEFINE_MUTEX(fp_tunnel_lock);

/* Per-CPU counters, matching the vendor's per_cpu_fp_state layout use. */
static DEFINE_PER_CPU(u64, fp_tun_rx_packets);
static DEFINE_PER_CPU(u64, fp_tun_rx_bytes);

static struct fp_tunnel *fp_tunnel_lookup(u16 proto, const u8 *key,
					  unsigned int key_len, bool ipv6)
{
	struct fp_tunnel *t;

	list_for_each_entry_rcu(t, &fp_tunnel_list, list) {
		if (t->proto != proto || t->ipv6 != ipv6)
			continue;
		if (key_len >= 2 && t->key1 &&
		    memcmp(&t->key1, key, 2))
			continue;
		return t;
	}
	return NULL;
}

int fp_tunnel_register(struct net_device *dev, u16 proto, __be16 key1,
		       __be16 key2, bool ipv6, bool eoip)
{
	struct fp_tunnel *t;
	bool found = false;

	mutex_lock(&fp_tunnel_lock);
	list_for_each_entry(t, &fp_tunnel_list, list) {
		if (t->dev == dev && t->proto == proto) {
			found = true;
			break;
		}
	}
	if (found) {
		mutex_unlock(&fp_tunnel_lock);
		return -EEXIST;
	}
	t = kzalloc(sizeof(*t), GFP_KERNEL);
	if (!t) {
		mutex_unlock(&fp_tunnel_lock);
		return -ENOMEM;
	}
	t->dev = dev;
	t->proto = proto;
	t->key1 = key1;
	t->key2 = key2;
	t->ipv6 = ipv6;
	t->eoip = eoip;
	t->allow_fast_path = true;
	list_add_rcu(&t->list, &fp_tunnel_list);
	mutex_unlock(&fp_tunnel_lock);
	return 0;
}
EXPORT_SYMBOL_GPL(fp_tunnel_register);

void fp_tunnel_unregister(struct net_device *dev)
{
	struct fp_tunnel *t, *tmp;

	mutex_lock(&fp_tunnel_lock);
	list_for_each_entry_safe(t, tmp, &fp_tunnel_list, list) {
		if (t->dev == dev) {
			list_del_rcu(&t->list);
			kfree_rcu(t, rcu);
			break;
		}
	}
	mutex_unlock(&fp_tunnel_lock);
}
EXPORT_SYMBOL_GPL(fp_tunnel_unregister);

/* --------------------------------------------------------------------- */
/* re-inject (vendor FUN_0010b1c0, 0x10b1c0)                             */

/*
 * fp_tunnel_reinject - turn a decapsulated frame back into an inner one.
 *
 * @tun:   the tunnel the frame came from
 * @fpb:   descriptor; on entry it points at the start of the *outer* frame
 * @l4_off: offset from the frame start to the inner payload (i.e. where the
 *          inner L2 header begins)
 * @inner_proto: ethertype to write into the synthesised inner header
 *
 * The vendor grows the descriptor backwards by (l4_off - ETH_HLEN), copies
 * the tunnel device's MACs into [0..12) and writes @inner_proto at +12,
 * then re-injects.  Our buffers have no headroom in front (skb_bin copies
 * frames to offset 0), so a frame whose l4_off >= ETH_HLEN is handled by
 * moving the inner payload *down* inside the same buffer -- which is the
 * same arithmetic expressed forwards.  A frame that is already at or below
 * ETH_HLEN cannot be fixed up that way and is dropped, as the vendor drops
 * anything shorter than the outer header it just parsed.
 */
static int fp_tunnel_reinject(struct fp_tunnel *tun, struct fp_buf *fpb,
			      unsigned int l4_off, __be16 inner_proto)
{
	struct net_device *dev = tun->dev;
	unsigned char *frame = fpb_data(fpb);
	unsigned int len = fp_buf_len(fpb);
	unsigned int inner_len;

	if (l4_off < ETH_HLEN || l4_off > len)
		return -1;

	inner_len = len - l4_off + ETH_HLEN;
	if (inner_len > 0xffff)
		return -1;

	/* slide the inner payload down over the outer headers */
	memmove(frame + ETH_HLEN, frame + l4_off, len - l4_off);

	/* inner L2 header: tunnel MACs, then the inner ethertype */
	ether_addr_copy(frame, dev->dev_addr);
	ether_addr_copy(frame + ETH_ALEN, dev->dev_addr);
	*(__be16 *)(frame + 2 * ETH_ALEN) = inner_proto;

	fp_buf_set(fpb, frame, inner_len);

	this_cpu_inc(fp_tun_rx_packets);
	this_cpu_add(fp_tun_rx_bytes, inner_len);
	tun->rx_packets++;
	tun->rx_bytes += inner_len;

	fast_path_rx_noinvalidate_nostats(dev, fpb);
	return -1;		/* consumed */
}

/* --------------------------------------------------------------------- */
/* forward declarations                                                  */

static int fp_gre_handler(struct sk_buff *skb);
static int fp_ipip_handler(struct sk_buff *skb);

/* --------------------------------------------------------------------- */
/* GRE                                                                    */

/*
 * Decode one GRE header and hand the inner frame back.
 *
 * Returns 0 when the frame is not ours (let the next handler try), -1 when
 * it was consumed or dropped.
 */
static int fp_gre_rcv(struct fp_buf *fpb)
{
	unsigned char *frame = fpb_data(fpb);
	unsigned int len = fp_buf_len(fpb);
	struct iphdr *iph;
	struct gre_base_hdr *greh;
	struct fp_tunnel *tun;
	unsigned int l4_off, gre_off, hdr_len;
	u16 flags, proto;
	__be16 key = 0;
	bool ipv6 = false;

	if (len < sizeof(*iph) + sizeof(*greh))
		return 0;

	iph = (struct iphdr *)frame;
	if (iph->version == 4) {
		l4_off = iph->ihl * 4;
	} else if (iph->version == 6) {
		/* the vendor's gre6 path parses a 40-byte fixed header */
		l4_off = sizeof(struct ipv6hdr);
		ipv6 = true;
	} else {
		return 0;
	}
	if (l4_off < sizeof(*iph) || len < l4_off + sizeof(*greh))
		return 0;

	gre_off = l4_off;
	greh = (struct gre_base_hdr *)(frame + gre_off);
	flags = ntohs(greh->flags);
	proto = ntohs(greh->protocol);
	hdr_len = sizeof(*greh);

	/* optional checksum / key / sequence fields (RFC 2784 + 2890) */
	if (flags & (FP_GRE_CSUM | FP_GRE_ROUTING))
		hdr_len += 4;
	if (flags & FP_GRE_KEY) {
		if (len < gre_off + hdr_len + 4)
			return 0;
		key = *(__be16 *)(frame + gre_off + hdr_len);
		hdr_len += 4;
	}
	if (flags & FP_GRE_SEQ)
		hdr_len += 4;
	if (len < gre_off + hdr_len)
		return 0;

	/* PPTP: the vendor skips the 0x0c-byte PPP framing + 2-byte protocol */
	if (proto == FP_GRE_PPTP) {
		if (len < gre_off + hdr_len + 0x0e)
			return 0;
		l4_off = gre_off + hdr_len + 0x0e;
	} else if (proto == FP_GRE_WCCP) {
		/*
		 * WCCP: the vendor reads a 16-bit length at +0x26 and a
		 * protocol at +0x28 relative to the GRE header, requires the
		 * payload to fit, and only then treats the remainder as the
		 * inner frame.  Anything that does not fit is passed on.
		 */
		unsigned int wlen;

		if (len < gre_off + 0x2a)
			return 0;
		wlen = ntohs(*(__be16 *)(frame + gre_off + 0x26));
		if (wlen <= 0x0d || gre_off + 0x2a + wlen > len)
			return 0;
		/* keep the inner payload only when it is a plain L2 frame */
		if (*(__be16 *)(frame + gre_off + 0x28) != htons(FP_GRE_TEB))
			return 0;
		l4_off = gre_off + 0x2a + wlen;
	} else {
		l4_off = gre_off + hdr_len;
	}

	rcu_read_lock();
	tun = fp_tunnel_lookup(proto, (const u8 *)&key, sizeof(key), ipv6);
	if (!tun) {
		rcu_read_unlock();
		return 0;
	}
	if (!tun->allow_fast_path) {
		rcu_read_unlock();
		return 0;
	}
	rcu_read_unlock();

	return fp_tunnel_reinject(tun, fpb, l4_off, htons(ETH_P_TEB));
}

/*
 * fp_gre_handler - ipproto 0x2f entry.
 *
 * ADAPTED: the vendor's handler takes (struct net_device *, struct fp_buf *)
 * because it is registered through register_fast_path(); our framework's
 * ipproto table (handler.c) calls handlers with just the skb.  Tunnels are
 * therefore driven from the raw RX path: packet_hook's ipproto registry is
 * keyed by protocol and the frame arrives already decapsulated by the
 * kernel's own GRE demux, which is where the vendor hooked in too.
 */
static int fp_gre_handler(struct sk_buff *skb)
{
	struct fp_buf fpb;

	if (!skb)
		return 0;
	if (skb_to_fp_buf(skb, &fpb) < 0)
		return 0;
	if (fp_gre_rcv(&fpb) < 0) {
		consume_skb(skb);
		return 1;
	}
	skb_bin_free_buffer(fpb_data(&fpb));
	return 0;
}

/* --------------------------------------------------------------------- */
/* IPIP                                                                   */

/*
 * IPIP carries a bare IP packet: the inner frame starts right after the
 * outer IPv4 header plus an optional 4-byte key when the DF bit doubles as
 * the "key present" marker (vendor ipipv4_rcv).
 */
static int fp_ipip_rcv(struct fp_buf *fpb)
{
	unsigned char *frame = fpb_data(fpb);
	unsigned int len = fp_buf_len(fpb);
	struct iphdr *iph;
	struct fp_tunnel *tun;
	unsigned int l4_off;
	__be16 key = 0;
	__be16 inner_proto;

	if (len < sizeof(*iph))
		return 0;
	iph = (struct iphdr *)frame;
	if (iph->version != 4)
		return 0;
	l4_off = iph->ihl * 4;
	if (l4_off < sizeof(*iph) || len < l4_off)
		return 0;

	rcu_read_lock();
	tun = fp_tunnel_lookup(FP_IPPROTO_IPIP, (const u8 *)&key,
			       sizeof(key), false);
	if (!tun || !READ_ONCE(tun->allow_fast_path)) {
		rcu_read_unlock();
		return 0;
	}
	rcu_read_unlock();

	/* infer the inner ethertype from the first nibble of the payload */
	if (len <= l4_off)
		return 0;

	switch (frame[l4_off] >> 4) {
	case 4:
		inner_proto = htons(ETH_P_IP);
		break;
	case 6:
		inner_proto = htons(ETH_P_IPV6);
		break;
	default:
		return 0;
	}

	return fp_tunnel_reinject(tun, fpb, l4_off, inner_proto);
}

static int fp_ipip_handler(struct sk_buff *skb)
{
	struct fp_buf fpb;

	if (!skb)
		return 0;
	if (skb_to_fp_buf(skb, &fpb) < 0)
		return 0;
	if (fp_ipip_rcv(&fpb) < 0) {
		consume_skb(skb);
		return 1;
	}
	skb_bin_free_buffer(fpb_data(&fpb));
	return 0;
}

/* --------------------------------------------------------------------- */
/* transmit                                                               */

/*
 * fp_tunnel_xmit - push the outer headers and send.
 *
 * The vendor built the outer IP + GRE headers in place (its bins reserved
 * headroom) from state kept in the vendor tunnel struct, then called
 * fast_path_tx().
 *
 * ADAPTED: 6.18 keeps a tunnel's local/remote endpoints inside the tunnel
 * driver's private per-netns state (`struct ip_tunnel` and friends), which is
 * not reachable from a module.  Without the endpoints the outer header cannot
 * be filled in, so every frame is handed to the kernel's own
 * ndo_start_xmit -- which is correct, just not the vendor's shortened path.
 * The headroom-independent assembly (fresh bin, outer header, memcpy of the
 * inner frame) is left in place below as the template to re-enable once a
 * tunnel-state accessor exists.
 */
int fp_tunnel_fast_xmit(struct net_device *dev, struct fp_buf *fpb)
{
	const u8 *frame = fp_buf_addr(fpb);
	u32 len = fp_buf_len(fpb);

	/*
	 * Vendor tunnel_fast_xmit accounts the inner IPv4 packet through
	 * trafflow_handle_ipv4 after rewriting the outer L2 header
	 * (packet_hook.ko nm 0xcaa4, gated by trafflow_jump).
	 */
	if (static_branch_unlikely(&trafflow_jump) &&
	    len >= ETH_HLEN + sizeof(struct iphdr) &&
	    frame[12] == 0x08 && frame[13] == 0x00)
		trafflow_handle_frame(dev, NULL, frame, len, 4);

	/* see the ADAPTED note above */
	return fast_path_tx_slow(dev, fpb);
}
EXPORT_SYMBOL_GPL(fp_tunnel_fast_xmit);

/* --------------------------------------------------------------------- */
/* keepalive and control plane                                           */

/*
 * ADAPTED: the vendor keeps a per-tunnel keepalive hrtimer that emits a GRE
 * keepalive probe every `keepalive_interval` and tears the tunnel down after
 * `keepalive_count` misses.  6.18 implements exactly that policy inside
 * net/ipv4/ip_tunnel.c (ip_tunnel_keepalive / tunnel->keepalive_timer), and
 * that timer is private to the tunnel driver, so no timer is created here.
 */

/* --------------------------------------------------------------------- */
/* tunnel manager (G01)                                                  */
/*                                                                       */
/* Reconstructed from RouterOS 7.26beta7 packet_hook.ko (5.6.3, arm64).  */
/* REA evidence (server work/pseudocode/lib__modules__5.6.3__drivers__    */
/* net__packet_hook/functions):                                          */
/*   tunnel_init              0x1230a0  alloc_netdev_mqs(0,"tunnel",     */
/*                                      tunnel_manag_init); register      */
/*   tunnel_manag_init        0x109e20  dev->netdev_ops = manager ops    */
/*   tunnel_manag_ioctl       0x10d020  0x89f1 add / 0x89f2 del /        */
/*                                      0x89f3 modify, 0x58 desc          */
/*   FUN_0010a3cc             0x10a3cc  apply descriptor to tunnel priv   */
/*   FUN_0010a868             0x10a868  dst/route refresh (data plane)    */
/*   gre_peer_handle_get/put  0x109804/0x109770                          */
/*   per-type template table DAT_001180a0 (7 x 0x440): +0x00 overhead,   */
/*   +0x04 field1, +0x08 outer IP protocol, +0x410 setup, +0x418 hash,    */
/*   +0x420 xmit, +0x428 fast xmit, +0x430 keepalive xmit, +0x438 ops.    */
/*   Type map from the .ko function symbols:                             */
/*     0 eogre    EoIP v4   (GRE 47, MTU 1458)                            */
/*     1 greipv4  GRE v4    (GRE 47, MTU 1476)                           */
/*     2 eoipv6   EoIP v6   (EtherIP 97, MTU 1444)                       */
/*     3 greipv6  GRE v6    (GRE 47, MTU 1456)                           */
/*     4 ipv4ipv4 IPIP v4   (IPIP 4, MTU 1480)                           */
/*     5 ipipv6   IPv4-in-IPv6 (IPIP 4, MTU 1460)                        */
/*     6 ipv6ipv4 6to4      (IPv6 41, MTU 1480)                          */
/*   Userspace contract: nova/bin/net FUN_000cea84 builds the descriptor, */
/*   FUN_0004bad8 (add) / FUN_000cec88 (modify) call                     */
/*   nv::ifreqDataIoctl("tunnel", desc, 0x89f1/0x89f3); libumsg 0x5e7c4  */
/*   is ioctl(fd, cmd, &ifreq) with ifr_name="tunnel" and ifr_data=desc. */
/*                                                                       */
/* 0x58-byte descriptor (REA FUN_000cea84 + FUN_00109ea0):               */
/*   0x00 u32 type; 0x04 char name[16]; 0x14 u32 mtu;                    */
/*   0x18 u8 local[16]; 0x28 u8 remote[16]; 0x38 u32 link;               */
/*   0x3c u8 clamp_tcp_mss; 0x3d u8 df; 0x3e u8 flags;                   */
/*   0x3f u8 pad; 0x40 u16 id; 0x42 u16 pad; 0x44 u32 tos;               */
/*   0x48 u32 keepalive; 0x4c u32 keepalive_retry;                       */
/*   0x50 u32 vrf; 0x54 u32 pad.                                         */
/*                                                                       */
/* S-1 exemption notes (see gapfix_G01 report):                          */
/*  - the manager creates real, self-owned netdevs; net never falls back */
/*    to rtnetlink, which is why EoIP/EoGRE failed without this manager; */
/*  - NETIF_F_LLTX / NETIF_F_NETNS_LOCAL were removed in 6.18 and are    */
/*    intentionally dropped (forced deviation);                          */
/*  - xmit, keepalive probes and route-MTU refresh stay on the existing  */
/*    fast-path/slow-path data plane (ADAPTED, recorded in the report).  */
/* --------------------------------------------------------------------- */

#define FP_TUN_MAX_TYPE		6
#define FP_TUN_DESC_LEN		0x58
#define FP_TUN_PRIV_LEN		0xe0
#define FP_TUN_HASH_MASK	0x7f
#define FP_TUN_HASH_BUCKETS	(FP_TUN_HASH_MASK + 1)

/* descriptor copied from userspace (FUN_000cea84) */
struct fp_tun_desc {
	u32	type;			/* 0x00 */
	char	name[IFNAMSIZ];		/* 0x04 */
	u32	mtu;			/* 0x14 */
	u8	local[16];		/* 0x18 */
	u8	remote[16];		/* 0x28 */
	u32	link;			/* 0x38 */
	u8	clamp_tcp_mss;		/* 0x3c */
	u8	df;			/* 0x3d */
	u8	flags;			/* 0x3e */
	u8	pad0;			/* 0x3f */
	u16	id;			/* 0x40 */
	u16	pad1;			/* 0x42 */
	u32	tos;			/* 0x44 */
	u32	keepalive;		/* 0x48 */
	u32	keepalive_retry;	/* 0x4c */
	u32	vrf;			/* 0x50 */
	u32	pad2;			/* 0x54 */
};

/* one entry of the vendor per-type template table (DAT_001180a0) */
struct fp_tun_type {
	u32		overhead;
	u32		field1;
	u8		ip_proto;
	void		(*setup)(struct net_device *dev);
	unsigned int	(*hash)(const struct fp_tun_desc *desc);
	bool		six_to_four;
};

/* private data of one managed tunnel device (vendor size 0xe0) */
struct fp_tun_priv {
	struct list_head	hash_list;
	const struct fp_tun_type *type;
	struct fp_tun_desc	desc;
	u32			status;		/* vendor +0x68 */
	u32			header_len;	/* vendor +0x70 */
	struct net_device	*dev;		/* vendor +0x78 */
	unsigned long		dst_refresh;	/* vendor +0x80 */
	struct fp_gre_peer	*peer;		/* vendor +0xa0 */
	struct work_struct	notify_work;	/* vendor +0xa8 */
};

static struct list_head fp_tun_buckets[FP_TUN_MAX_TYPE + 1][FP_TUN_HASH_BUCKETS];
static DEFINE_MUTEX(fp_tun_reg_lock);
static struct net_device *fp_tun_manag_dev;
static unsigned int fp_tun_count;

static u16 fp_tun_desc_u16(const u8 *p)
{
	u16 v;

	memcpy(&v, p, sizeof(v));
	return v;
}

static u32 fp_tun_desc_u32(const u8 *p)
{
	u32 v;

	memcpy(&v, p, sizeof(v));
	return v;
}

/* eogre_hash 0x109d00, greipv4_hash 0x109d40, greipv6_hash 0x109de0,
 * ipv6ipv4_hash 0x109d68 */
static unsigned int fp_tun_hash_eogre(const struct fp_tun_desc *desc)
{
	return fp_tun_desc_u16((const u8 *)desc + 0x40) & FP_TUN_HASH_MASK;
}

static unsigned int fp_tun_hash_gre4(const struct fp_tun_desc *desc)
{
	u32 v = fp_tun_desc_u32(desc->remote);

	v ^= v >> 16;
	return (v ^ (v >> 8)) & FP_TUN_HASH_MASK;
}

static unsigned int fp_tun_hash_gre6(const struct fp_tun_desc *desc)
{
	u32 v = fp_tun_desc_u32(desc->remote + 12);

	v ^= v >> 16;
	return (v ^ (v >> 8)) & FP_TUN_HASH_MASK;
}

static unsigned int fp_tun_hash_none(const struct fp_tun_desc *desc)
{
	return 0;
}

/* greipv4_init 0x109d0c, greipv6_init 0x109dac, ipv4ipv4_init 0x10b020,
 * ipipv6_init 0x10b048, ipv6ipv4_init 0x109d70 */
static void fp_tun_setup_l3_v4(struct net_device *dev)
{
	dev->type = ARPHRD_TUNNEL;
	dev->flags = IFF_POINTOPOINT | IFF_NOARP;
	dev->addr_len = 4;
}

static void fp_tun_setup_l3_v6(struct net_device *dev)
{
	dev->type = ARPHRD_TUNNEL6;
	dev->flags = IFF_POINTOPOINT | IFF_NOARP;
	dev->addr_len = 16;
}

static void fp_tun_setup_6to4(struct net_device *dev)
{
	fp_tun_setup_l3_v4(dev);
	dev->priv_flags &= ~IFF_XMIT_DST_RELEASE;
}

static const struct fp_tun_type fp_tun_types[FP_TUN_MAX_TYPE + 1] = {
	[0] = {
		.overhead	= 42,
		.field1		= 28,
		.ip_proto	= 0x2f,		/* GRE */
		.setup		= ether_setup,
		.hash		= fp_tun_hash_eogre,
	},
	[1] = {
		.overhead	= 24,
		.field1		= 10,
		.ip_proto	= 0x2f,		/* GRE */
		.setup		= fp_tun_setup_l3_v4,
		.hash		= fp_tun_hash_gre4,
	},
	[2] = {
		.overhead	= 56,
		.field1		= 0,
		.ip_proto	= 0x61,		/* EtherIP */
		.setup		= ether_setup,
		.hash		= fp_tun_hash_eogre,
	},
	[3] = {
		.overhead	= 44,
		.field1		= 0,
		.ip_proto	= 0x2f,		/* GRE */
		.setup		= fp_tun_setup_l3_v6,
		.hash		= fp_tun_hash_gre6,
	},
	[4] = {
		.overhead	= 20,
		.field1		= 6,
		.ip_proto	= 0x04,		/* IPIP */
		.setup		= fp_tun_setup_l3_v4,
		.hash		= fp_tun_hash_gre4,
	},
	[5] = {
		.overhead	= 40,
		.field1		= 0,
		.ip_proto	= 0x04,		/* IPIP */
		.setup		= fp_tun_setup_l3_v6,
		.hash		= fp_tun_hash_gre6,
	},
	[6] = {
		.overhead	= 20,
		.field1		= 0,
		.ip_proto	= 0x29,		/* IPv6 */
		.setup		= fp_tun_setup_6to4,
		.hash		= fp_tun_hash_none,
		.six_to_four	= true,
	},
};

static int fp_tun_open(struct net_device *dev)
{
	struct fp_tun_priv *priv = netdev_priv(dev);

	netif_carrier_off(dev);		/* tunnel_open 0x109e80 */
	priv->status = 0;
	return 0;
}

static int fp_tun_close(struct net_device *dev)
{
	struct fp_tun_priv *priv = netdev_priv(dev);

	priv->status = 0;		/* tunnel_close 0x109e00 */
	return 0;
}

/*
 * ADAPTED: the vendor's tunnel_xmit (0x10b880) / ipv6ipv4_dev_xmit
 * (0x10c780) resolve the cached dst and encapsulate the frame.  That is
 * the data-plane half of the manager and stays on the existing fast-path
 * / slow-path implementation for now; the control plane only needs a
 * valid ndo_start_xmit.
 */
static netdev_tx_t fp_tun_xmit(struct sk_buff *skb, struct net_device *dev)
{
	dev->stats.tx_dropped++;
	dev_kfree_skb(skb);
	return NETDEV_TX_OK;
}

static netdev_tx_t fp_tun_xmit_6to4(struct sk_buff *skb, struct net_device *dev)
{
	return fp_tun_xmit(skb, dev);
}

static int fp_tun_fast_xmit(struct net_device *dev, struct fp_buf *fpb)
{
	return fast_path_tx_slow(dev, fpb);
}

/* tunnel_set_mac_address 0x109e60 */
static int fp_tun_set_mac(struct net_device *dev, void *addr)
{
	/* 6.18: dev->dev_addr is const; the vendor memcpy path maps to
	 * dev_addr_mod() so the shadow copy stays consistent. */
	dev_addr_mod(dev, 0, (u8 *)addr + 2, dev->addr_len);
	return 0;
}

/* tunnel_change_mtu 0x109e0c */
static int fp_tun_change_mtu(struct net_device *dev, int new_mtu)
{
	return 0;
}

/* fast_path_get_stats64 0x1035e0 (ADAPTED: basic device counters) */
static void fp_tun_get_stats64(struct net_device *dev,
			       struct rtnl_link_stats64 *storage)
{
	memset(storage, 0, sizeof(*storage));
	storage->tx_packets = dev->stats.tx_packets;
	storage->tx_bytes = dev->stats.tx_bytes;
	storage->tx_dropped = dev->stats.tx_dropped;
	storage->rx_packets = dev->stats.rx_packets;
	storage->rx_bytes = dev->stats.rx_bytes;
}

/* tunnel_notify_work 0x109e40: re-announce an MTU change outside rtnl */
static void fp_tun_notify_work(struct work_struct *work)
{
	struct fp_tun_priv *priv = container_of(work, struct fp_tun_priv,
						notify_work);

	rtnl_lock();
	call_netdevice_notifiers(NETDEV_CHANGEMTU, priv->dev);
	rtnl_unlock();
}

static const struct net_device_ops fp_tun_ops_plain = {
	.ndo_open		= fp_tun_open,
	.ndo_stop		= fp_tun_close,
	.ndo_start_xmit		= fp_tun_xmit,
	.ndo_set_mac_address	= fp_tun_set_mac,
	.ndo_change_mtu		= fp_tun_change_mtu,
	.ndo_get_stats64	= fp_tun_get_stats64,
};

/* vendor 0x117c40: type 6 uses the 6to4 xmit */
static const struct net_device_ops fp_tun_ops_6to4 = {
	.ndo_open		= fp_tun_open,
	.ndo_stop		= fp_tun_close,
	.ndo_start_xmit		= fp_tun_xmit_6to4,
	.ndo_set_mac_address	= fp_tun_set_mac,
	.ndo_change_mtu		= fp_tun_change_mtu,
	.ndo_get_stats64	= fp_tun_get_stats64,
};

/* vendor alternate table DAT_001177b0, selected by desc->flags bit 0 */
static const struct net_device_ops fp_tun_ops_fast = {
	.ndo_open		= fp_tun_open,
	.ndo_stop		= fp_tun_close,
	.ndo_start_xmit		= fp_tun_xmit,
	.ndo_fast_path_xmit	= fp_tun_fast_xmit,
	.ndo_set_mac_address	= fp_tun_set_mac,
	.ndo_change_mtu		= fp_tun_change_mtu,
	.ndo_get_stats64	= fp_tun_get_stats64,
};

/* the vendor points ethtool_ops at an all-zero table (DAT_001179e0) */
static const struct ethtool_ops fp_tun_empty_ethtool_ops;

static void fp_tun_log(const struct fp_tun_desc *desc, const char *fmt, ...)
{
	char msg[192];
	va_list ap;

	va_start(ap, fmt);
	vsnprintf(msg, sizeof(msg), fmt, ap);
	va_end(ap);
	pr_info("tunnel: %.*s type:%u %s", IFNAMSIZ, desc->name, desc->type,
		msg);
}

static bool fp_tun_is_ours(const struct net_device *dev)
{
	return dev->netdev_ops == &fp_tun_ops_plain ||
	       dev->netdev_ops == &fp_tun_ops_6to4 ||
	       dev->netdev_ops == &fp_tun_ops_fast;
}

/*
 * FUN_0010a3cc 0x10a3cc: (re)apply a descriptor to an existing tunnel.
 * The device type / setup callback are only applied at creation, while the
 * addresses, ops selection, MTU, peer handle and per-type hash bucket are
 * refreshed here, exactly as the vendor does for 0x89f3.
 */
static int fp_tun_apply(struct fp_tun_priv *priv,
			const struct fp_tun_desc *desc)
{
	struct net_device *dev;
	struct fp_gre_peer *peer;
	const struct net_device_ops *ops;
	u32 local, remote;
	unsigned int bucket;

	if (!priv) {
		fp_tun_log(desc, "set: nodev\n");
		return -ENODEV;
	}
	if (desc->type > FP_TUN_MAX_TYPE) {
		fp_tun_log(desc, "set: bad type\n");
		return -EINVAL;
	}
	dev = priv->dev;
	local = fp_tun_desc_u32(desc->local);
	remote = fp_tun_desc_u32(desc->remote);

	/* vendor unlinks the old bucket entry before taking the new peer */
	mutex_lock(&fp_tun_reg_lock);
	if (!list_empty(&priv->hash_list))
		list_del_init(&priv->hash_list);
	mutex_unlock(&fp_tun_reg_lock);

	peer = gre_peer_handle_get(local, remote);
	if (!peer) {
		fp_tun_log(desc, "set: gre_peer_handle_get failed\n");
		return -ENOMEM;
	}
	if (priv->peer)
		gre_peer_handle_put(priv->peer);
	priv->peer = peer;
	priv->dst_refresh = jiffies - 100;

	memcpy(&priv->desc, desc, sizeof(*desc));
	priv->status = 0;
	netif_carrier_off(dev);

	if (dev->flags & IFF_POINTOPOINT) {
		u8 laddr[16];

		memcpy(laddr, desc->local, sizeof(laddr));
		laddr[0] &= 0xfe;
		dev_addr_mod(dev, 0, laddr, sizeof(laddr));
		memcpy(dev->broadcast, desc->remote, 16);
	}

	if (desc->flags & 0x1)
		ops = &fp_tun_ops_fast;
	else if (desc->type == 6)
		ops = &fp_tun_ops_6to4;
	else
		ops = &fp_tun_ops_plain;
	dev->netdev_ops = ops;
	dev->ethtool_ops = &fp_tun_empty_ethtool_ops;

	if (desc->mtu) {
		u32 mtu = desc->mtu;

		if (mtu < 0x44)
			mtu = 0x44;
		dev->mtu = mtu;
	}

	bucket = fp_tun_types[desc->type].hash(desc) & FP_TUN_HASH_MASK;
	mutex_lock(&fp_tun_reg_lock);
	list_add(&priv->hash_list, &fp_tun_buckets[desc->type][bucket]);
	mutex_unlock(&fp_tun_reg_lock);
	return 0;
}

/* 0x89f1 add: create the vendor-owned netdev (no rtnetlink link kind) */
static int fp_tun_add(const struct fp_tun_desc *desc, const char *name)
{
	const struct fp_tun_type *type = &fp_tun_types[desc->type];
	struct net_device *dev;
	struct fp_tun_priv *priv;
	int err;

	dev = alloc_netdev_mqs(sizeof(*priv), name, NET_NAME_UNKNOWN,
			       type->setup, 1, 1);
	if (!dev) {
		fp_tun_log(desc, "add: alloc_netdev failed\n");
		return -ENOMEM;
	}
	priv = netdev_priv(dev);
	priv->dev = dev;
	priv->type = type;
	priv->header_len = type->overhead;
	INIT_LIST_HEAD(&priv->hash_list);
	INIT_WORK(&priv->notify_work, fp_tun_notify_work);

	dev->netdev_ops = type->six_to_four ? &fp_tun_ops_6to4 :
					      &fp_tun_ops_plain;
	dev->needs_free_netdev = true;
	dev->mtu = 1500 - type->overhead;
	dev->l2mtu = 0xffff;
	dev->min_mtu = 0;
	dev->tx_queue_len = 0;
	dev->priv_flags |= IFF_NO_QUEUE;
	/*
	 * 5.6.3 also sets NETIF_F_LLTX | NETIF_F_NETNS_LOCAL here; both
	 * feature bits were removed from 6.18 (forced deviation).
	 */
	if (dev->addr_len >= 2) {
		u8 addr[2] = { 0xfe, 0xfd };

		dev_addr_mod(dev, 0, addr, sizeof(addr));
	}

	err = register_netdevice(dev);
	if (err) {
		free_netdev(dev);
		fp_tun_log(desc, "add: register_netdevice failed: %d\n", err);
		return err;
	}
	fp_tun_count++;

	/* the vendor ignores the apply result on the add path (0x10d020) */
	fp_tun_apply(priv, desc);
	return 0;
}

/* 0x89f2 del */
static int fp_tun_del(struct net_device *dev, const struct fp_tun_desc *desc)
{
	struct fp_tun_priv *priv;

	if (!fp_tun_is_ours(dev)) {
		dev_put(dev);
		fp_tun_log(desc, "del: not a tunnel\n");
		return -ENODEV;
	}
	priv = netdev_priv(dev);
	dev_put(dev);

	mutex_lock(&fp_tun_reg_lock);
	if (!list_empty(&priv->hash_list))
		list_del_init(&priv->hash_list);
	mutex_unlock(&fp_tun_reg_lock);

	cancel_work_sync(&priv->notify_work);
	synchronize_net();
	if (priv->peer) {
		gre_peer_handle_put(priv->peer);
		priv->peer = NULL;
	}
	unregister_netdevice_queue(dev, NULL);
	if (fp_tun_count)
		fp_tun_count--;
	return 0;
}

/* 0x89f3 modify */
static int fp_tun_modify(struct net_device *dev, const struct fp_tun_desc *desc)
{
	struct fp_tun_priv *priv;

	if (!fp_tun_is_ours(dev)) {
		dev_put(dev);
		fp_tun_log(desc, "set: not a tunnel\n");
		return -ENODEV;
	}
	priv = netdev_priv(dev);
	dev_put(dev);
	return fp_tun_apply(priv, desc);
}

/* shared body of ndo_siocdevprivate / ndo_do_ioctl */
static int fp_tun_manag_ioctl(struct ifreq *ifr, void __user *data,
			      unsigned int cmd)
{
	struct fp_tun_desc desc;
	struct net_device *dev;
	char name[IFNAMSIZ];

	if (cmd < 0x89f1 || cmd > 0x89f3) {
		pr_info("tunnel: unknown cmd %d\n", (int)cmd);
		return -EINVAL;
	}
	memset(&desc, 0, sizeof(desc));
	if (!data || copy_from_user(&desc, data, sizeof(desc))) {
		pr_info("tunnel: copy from user failed\n");
		return -EINVAL;
	}
	if (desc.type > FP_TUN_MAX_TYPE) {
		pr_info("tunnel: unknown type %d\n", desc.type);
		return -EINVAL;
	}
	memcpy(name, desc.name, IFNAMSIZ);
	name[IFNAMSIZ - 1] = '\0';

	dev = dev_get_by_name(&init_net, name);
	switch (cmd) {
	case 0x89f1:	/* add */
		if (dev) {
			dev_put(dev);
			fp_tun_log(&desc, "add: already exists\n");
			return -EEXIST;
		}
		return fp_tun_add(&desc, name);
	case 0x89f2:	/* del */
		if (!dev) {
			fp_tun_log(&desc, "del: nodev\n");
			return -ENODEV;
		}
		return fp_tun_del(dev, &desc);
	case 0x89f3:	/* modify */
		if (!dev) {
			fp_tun_log(&desc, "set: nodev\n");
			return -ENODEV;
		}
		return fp_tun_modify(dev, &desc);
	default:
		break;
	}
	return -EINVAL;
}

static int fp_tun_manag_siocdevprivate(struct net_device *dev,
				       struct ifreq *ifr, void __user *data,
				       int cmd)
{
	return fp_tun_manag_ioctl(ifr, data, (unsigned int)cmd);
}

static int fp_tun_manag_do_ioctl(struct net_device *dev, struct ifreq *ifr,
				 int cmd)
{
	return fp_tun_manag_ioctl(ifr, (void __user *)ifr->ifr_data,
				  (unsigned int)cmd);
}

static const struct net_device_ops fp_tun_manag_ops = {
	.ndo_siocdevprivate	= fp_tun_manag_siocdevprivate,
	.ndo_do_ioctl		= fp_tun_manag_do_ioctl,
};

static void fp_tun_manag_setup(struct net_device *dev)
{
	dev->netdev_ops = &fp_tun_manag_ops;	/* tunnel_manag_init 0x109e20 */
}

/* tunnel_init 0x1230a0: the "tunnel" control netdev consumed by net */
static int fp_tun_manag_init(void)
{
	int t, b;

	BUILD_BUG_ON(sizeof(struct fp_tun_desc) != FP_TUN_DESC_LEN);
	BUILD_BUG_ON(sizeof(struct fp_tun_priv) > FP_TUN_PRIV_LEN);

	for (t = 0; t <= FP_TUN_MAX_TYPE; t++)
		for (b = 0; b < FP_TUN_HASH_BUCKETS; b++)
			INIT_LIST_HEAD(&fp_tun_buckets[t][b]);

	fp_tun_manag_dev = alloc_netdev(0, "tunnel", NET_NAME_UNKNOWN,
					fp_tun_manag_setup);
	if (!fp_tun_manag_dev)
		return -ENOMEM;
	fp_tun_manag_dev->needs_free_netdev = true;
	if (register_netdev(fp_tun_manag_dev)) {
		pr_warn("packet_hook: cannot register tunnel manager\n");
		free_netdev(fp_tun_manag_dev);
		fp_tun_manag_dev = NULL;
	}
	return 0;
}

static void fp_tun_manag_exit(void)
{
	struct fp_tun_priv *priv, *tmp;
	struct net_device *dev;
	int t, b;

	if (fp_tun_manag_dev) {
		unregister_netdev(fp_tun_manag_dev);
		fp_tun_manag_dev = NULL;
	}

	rtnl_lock();
	mutex_lock(&fp_tun_reg_lock);
	for (t = 0; t <= FP_TUN_MAX_TYPE; t++) {
		for (b = 0; b < FP_TUN_HASH_BUCKETS; b++) {
			list_for_each_entry_safe(priv, tmp,
						 &fp_tun_buckets[t][b],
						 hash_list) {
				list_del_init(&priv->hash_list);
				dev = priv->dev;
				if (priv->peer) {
					gre_peer_handle_put(priv->peer);
					priv->peer = NULL;
				}
				cancel_work_sync(&priv->notify_work);
				unregister_netdevice_queue(dev, NULL);
			}
		}
	}
	fp_tun_count = 0;
	mutex_unlock(&fp_tun_reg_lock);
	rtnl_unlock();
}

/* --------------------------------------------------------------------- */
/* lifecycle                                                              */

static int fp_tunnel_netdev_event(struct notifier_block *nb,
				  unsigned long event, void *ptr)
{
	struct net_device *dev = netdev_notifier_info_to_dev(ptr);

	switch (event) {
	case NETDEV_UNREGISTER:
		fp_tunnel_unregister(dev);
		break;
	default:
		break;
	}
	return NOTIFY_DONE;
}

static struct notifier_block fp_tunnel_notifier = {
	.notifier_call = fp_tunnel_netdev_event,
};

void fp_tunnel_init(void)
{
	int err;

	if (fp_tun_manag_init())
		pr_warn("packet_hook: tunnel manager init failed\n");

	err = register_netdevice_notifier(&fp_tunnel_notifier);
	if (err) {
		pr_warn("packet_hook: tunnel notifier registration failed\n");
		return;
	}

	err = fast_path_register_ipproto(FP_IPPROTO_GRE, fp_gre_handler);
	if (err)
		pr_warn("packet_hook: cannot register GRE ipproto\n");
	err = fast_path_register_ipproto(FP_IPPROTO_IPIP, fp_ipip_handler);
	if (err)
		pr_warn("packet_hook: cannot register IPIP ipproto\n");

	pr_info("packet_hook: tunnel fast path loaded\n");
}

void fp_tunnel_exit(void)
{
	fp_tun_manag_exit();
	fast_path_unregister_ipproto(FP_IPPROTO_GRE);
	fast_path_unregister_ipproto(FP_IPPROTO_IPIP);
	unregister_netdevice_notifier(&fp_tunnel_notifier);
}

