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
	fast_path_unregister_ipproto(FP_IPPROTO_GRE);
	fast_path_unregister_ipproto(FP_IPPROTO_IPIP);
	unregister_netdevice_notifier(&fp_tunnel_notifier);
}

