// SPDX-License-Identifier: GPL-2.0
/*
 * proto_agr.c - RouterOS packet packing de-aggregation protocol handler.
 *
 * Recovered from the official RouterOS 7.26beta7 module
 *   net/sched/proto_agr.ko
 *   sha256 a6704f361283f1c3c0f9e1b35c6df320e962299b6f49d771a4d47302e975d19d
 *   vermagic "5.6.3 SMP mod_unload aarch64" (vendor module has no license
 *   string: official .modinfo is "depends= intree=Y name=proto_agr").
 *
 * Official behaviour (REA corpus G05/rea/proto_agr/functions/):
 *   init_module @0x101c90    dev_add_pack(&ptype_0x9000); dev_add_pack(&ptype_0x9001)
 *   cleanup_module @0x101cd0 dev_remove_pack() for both
 *   agr_rcv @0x101918        ETH_P 0x9000: simple packing, records are raw
 *                            IPv4 packets back-to-back
 *   agr_decompr @0x101a90    ETH_P 0x9001: header/payload compressed stream
 *   linearize helper @0x101908 (FUN_00101908)
 *
 * Both handlers run for any ARPHRD_ETHER device (packet_type.dev == NULL),
 * require PACKET_HOST and free the outer skb themselves.
 *
 * Inter-module contract: sch_agr (packing qdisc) emits Ethernet frames with
 * destination = configured target MAC, source = egress device address and
 * EtherType 0x9000 (mode 1, "packing-simple") or 0x9001 (mode with header/
 * payload compression, "packing-compr").  proto_agr consumes exactly those
 * two EtherTypes and reinjects the inner IPv4 packets via netif_rx().
 * There is no shared symbol between the two modules: both statically link
 * the same codec (agr_compr.c), which defines the wire format.
 */
#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/types.h>
#include <linux/skbuff.h>
#include <linux/netdevice.h>
#include <linux/etherdevice.h>
#include <linux/if_ether.h>
#include <linux/if_arp.h>
#include <linux/spinlock.h>
#include <linux/slab.h>

#include "agr_compr.h"

#define AGR_ETH_SIMPLE	0x9000
#define AGR_ETH_COMPR	0x9001

/* Global payload dictionary, official .bss object protected by a spinlock
 * (agr_decompr @0x101a90 locks at 0x101d08, unlocks at 0x101b7c).
 */
static struct agr_lzw agr_lzw;
static DEFINE_SPINLOCK(agr_lzw_lock);

/* Official FUN_00101908 @0x101908: skb_linearize()-style helper that only
 * pulls the tail when the skb is nonlinear; the return value is ignored.
 */
static void agr_linearize(struct sk_buff *skb)
{
	if (skb_is_nonlinear(skb))
		__pskb_pull_tail(skb, skb->data_len);
}

/*
 * Official agr_rcv @0x101918: de-aggregate a simple packed frame.
 * Each record is a raw IPv4 packet; the length at record+2 (total length)
 * delimits it.  The inner Ethernet header copies the outer addresses and
 * forces ETH_P_IP.
 */
static int agr_rcv(struct sk_buff *skb, struct net_device *dev,
		   struct packet_type *pt, struct net_device *orig_dev)
{
	const u8 *src;
	u32 len;
	struct ethhdr *eth;

	if (dev->type != ARPHRD_ETHER) {
		printk("deagr: packet not from ETHER device\n");
		goto drop;
	}
	if ((skb->pkt_type & 7) != PACKET_HOST) {
		printk("deagr: packet type %d (not PACKET_HOST)\n",
		       skb->pkt_type & 7);
		goto drop;
	}

	agr_linearize(skb);
	src = skb->data;
	len = skb->len;
	while (len > 0x13) {
		u32 plen = ntohs(*(__be16 *)(src + 2));
		struct sk_buff *nskb;

		if ((int)plen > (int)len)
			break;
		if (plen < 0x14) {
			printk("deagr: bogus IP packet, len %d\n", plen);
			goto drop;
		}
		nskb = __netdev_alloc_skb(NULL, plen + 0x10, GFP_ATOMIC);
		if (!nskb) {
			printk("deagr: failed to allocate packet\n");
			goto drop;
		}
		skb_reserve(nskb, 2);
		eth = skb_put(nskb, ETH_HLEN);
		memcpy(eth, skb_mac_header(skb), 12);
		eth->h_proto = htons(ETH_P_IP);
		memcpy(skb_put(nskb, plen), src, plen);
		nskb->dev = dev;
		nskb->protocol = eth_type_trans(nskb, dev);
		netif_rx(nskb);
		src += plen;
		len -= plen;
	}

drop:
	kfree_skb(skb);
	return 0;
}

/*
 * Official agr_decompr @0x101a90: de-aggregate a compressed frame.
 * Records are reconstructed into new skbs; up to eight are kept in a ring
 * (header delta history) and the oldest is released as soon as a newer one
 * arrives.  On frame end (or a decode error) the ring is flushed in order.
 * The payload dictionary is global and serialised by agr_lzw_lock.
 */
static int agr_decompr(struct sk_buff *skb, struct net_device *dev,
		       struct packet_type *pt, struct net_device *orig_dev)
{
	struct agr_decompress_state st;
	struct sk_buff *nskb, *oldest;
	u32 olen;
	int i;

	if (dev->type != ARPHRD_ETHER) {
		printk("deagr: packet not from ETHER device\n");
		goto drop;
	}
	if ((skb->pkt_type & 7) != PACKET_HOST) {
		printk("deagr: packet type %d (not PACKET_HOST)\n",
		       skb->pkt_type & 7);
		goto drop;
	}

	agr_linearize(skb);
	spin_lock(&agr_lzw_lock);
	agr_init_decompress(&st, skb->data, skb->len);
	while ((olen = agr_get_original_len(&st)) != 0) {
		struct ethhdr *eth;

		nskb = __netdev_alloc_skb(NULL, olen + 0x10, GFP_ATOMIC);
		if (!nskb) {
			printk("deagr: failed to allocate packet\n");
			break;
		}
		skb_reserve(nskb, 2);
		eth = skb_put(nskb, ETH_HLEN);
		memcpy(eth, skb_mac_header(skb), 12);
		eth->h_proto = htons(ETH_P_IP);
		skb_put(nskb, olen);
		oldest = agr_get_oldest(&st);
		if (!agr_decompress_packet(&st, &agr_lzw, nskb)) {
			consume_skb(nskb);
			break;
		}
		if (oldest) {
			oldest->dev = dev;
			oldest->protocol = eth_type_trans(oldest, dev);
			netif_rx(oldest);
		}
	}
	spin_unlock(&agr_lzw_lock);

	/* Flush the remaining ring oldest -> newest (official flush loop). */
	for (i = AGR_HIST_MAX - 1; i >= 0; i--) {
		nskb = st.ring[i];
		if (nskb) {
			nskb->dev = dev;
			nskb->protocol = eth_type_trans(nskb, dev);
			netif_rx(nskb);
		}
	}

drop:
	kfree_skb(skb);
	return 0;
}

static struct packet_type agr_ptype_simple = {
	.type = cpu_to_be16(AGR_ETH_SIMPLE),
	.func = agr_rcv,
};

static struct packet_type agr_ptype_compr = {
	.type = cpu_to_be16(AGR_ETH_COMPR),
	.func = agr_decompr,
};

static int __init proto_agr_init(void)
{
	printk("deagr: registering proto\n");
	dev_add_pack(&agr_ptype_simple);
	dev_add_pack(&agr_ptype_compr);
	return 0;
}

static void __exit proto_agr_exit(void)
{
	printk("deagr: unregistering proto\n");
	dev_remove_pack(&agr_ptype_simple);
	dev_remove_pack(&agr_ptype_compr);
}

module_init(proto_agr_init);
module_exit(proto_agr_exit);

MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("RouterOS packet packing de-aggregation (recovered from proto_agr.ko)");
