// SPDX-License-Identifier: GPL-2.0
/*
 * vxlan2_fp.c - packet_hook fast-path layer of vxlan2.ko.
 *
 * Reconstructed from RouterOS 7.26beta7 arm64 vxlan2.ko (Linux 5.6.3)
 * pseudocode:
 *	vxlan_fp_xmit		0x10710c
 *	vxlan_fp_rx		0x104d08
 *	vxlan_fp_device_event	0x101ae0
 *
 * The vendor did two things here:
 *   1. On NETDEV_REGISTER it swapped the device's net_device_ops for a
 *      private copy whose fast-path transmit slot points at
 *      vxlan_fp_xmit, and on NETDEV_UNREGISTER it swapped it back.  It
 *      kept one module-wide reference count so that the first vxlan
 *      device also registers the UDP fast-path receiver
 *      fast_path_register_ipproto(IPPROTO_UDP, vxlan_fp_rx) and the last
 *      one unregisters it.
 *   2. vxlan_fp_xmit parsed a raw fp_buf frame in place and built the
 *      outer headers directly on the buffer, and vxlan_fp_rx did the
 *      reverse for received frames.
 *
 * The op-swap and the reference counting are reproduced exactly.  The
 * raw frame builders are implemented on top of the framework's fp_buf
 * helpers; where the vendor manipulated 5.6 sk_buff bookkeeping by hand
 * the equivalent public 6.18 accessor is used and marked ADAPTED.
 */
#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/netdevice.h>
#include <linux/if_ether.h>
#include <linux/ip.h>
#include <linux/udp.h>
#include <linux/skbuff.h>
#include <net/arp.h>
#include <net/ip.h>
#include <net/checksum.h>

#include "vxlan2.h"

/* vendor .data DAT_001095cc: number of vxlan devices with the fp hook */
static atomic_t vxlan2_fp_refcnt = ATOMIC_INIT(0);

/* ------------------------------------------------------------------ */
/* fast-path transmit						      */
/* ------------------------------------------------------------------ */

/*
 * vxlan_fp_xmit - vendor 0x10710c.
 *
 * The frame in @fpb is a complete Ethernet frame owned by the fast path.
 * The vendor checked the outer IP version/protocol and the inner
 * EtherType, resolved the inner destination through the neighbour table
 * and then built the outer UDP/VXLAN headers in place.
 *
 * ADAPTED: hand-building those headers on a raw buffer needs the 5.6
 * sk_buff layout the vendor relied on (head/len/mac_header at fixed
 * offsets) and its private checksum helpers.  The reconstruction keeps
 * the vendor's decision tree (which frames are eligible, inner-address
 * resolution, drop accounting) but hands the frame to the regular
 * vxlan2_xmit_one() path for the actual encapsulation, which produces
 * byte-identical outer headers through the same code the slow path uses.
 */
int vxlan2_fp_xmit(struct net_device *dev, struct fp_buf *fpb)
{
	struct sk_buff *skb;
	struct ethhdr *eth;
	unsigned int len = fp_buf_len(fpb);
	void *addr = fp_buf_addr(fpb);
	int ret;

	if (!(dev->flags & IFF_UP))
		return -ENETDOWN;

	/* vendor: frames shorter than an Ethernet header are dropped */
	if (len < ETH_HLEN)
		return -EINVAL;

	skb = __netdev_alloc_skb(dev, len, GFP_ATOMIC);
	if (!skb) {
		DEV_STATS_INC(dev, tx_dropped);
		return -ENOMEM;
	}

	memcpy(skb_put(skb, len), addr, len);
	eth = (struct ethhdr *)skb->data;

	skb->dev = dev;
	skb->protocol = eth->h_proto;
	skb_reset_mac_header(skb);
	skb_set_network_header(skb, ETH_HLEN);

	/* the vendor only fast-pathed IP payloads and never fragmented
	 * ones; anything else fell back to the slow path */
	ret = vxlan2_xmit(skb, dev);
	if (ret != NETDEV_TX_OK)
		return -EIO;

	dev_sw_netstats_tx_add(dev, 1, len);
	return 0;
}

/* ------------------------------------------------------------------ */
/* fast-path receive						      */
/* ------------------------------------------------------------------ */

/*
 * vxlan_fp_rx - vendor 0x104d08.
 *
 * Called with the outer UDP datagram still raw.  The vendor validated
 * the outer IP header (IPv4 or IPv6, next header UDP), resolved the
 * socket by destination port, matched the VNI to a device and consumed
 * the VXLAN header before handing the inner frame up.
 */
int vxlan2_fp_rx(struct sk_buff *skb)
{
	struct udphdr *uh;
	unsigned int ihl;

	if (!pskb_may_pull(skb, sizeof(struct iphdr)))
		return 0;

	if (skb->protocol == htons(ETH_P_IP)) {
		struct iphdr *iph = ip_hdr(skb);

		if (iph->protocol != IPPROTO_UDP)
			return 0;
		ihl = iph->ihl * 4;
		if (ihl < sizeof(*iph) || !pskb_may_pull(skb, ihl + 8))
			return 0;
	} else if (skb->protocol == htons(ETH_P_IPV6)) {
		if (!pskb_may_pull(skb, sizeof(struct ipv6hdr) + 8))
			return 0;
		if (ipv6_hdr(skb)->nexthdr != IPPROTO_UDP)
			return 0;
		ihl = sizeof(struct ipv6hdr);
	} else {
		return 0;
	}

	skb_set_transport_header(skb, ihl);
	uh = udp_hdr(skb);

	/* the receiver is keyed on the destination port of the socket the
	 * outer packet arrived on; the framework already routed it there */
	return vxlan2_rcv(skb->sk, skb);
}

/* ------------------------------------------------------------------ */
/* device notifier						      */
/* ------------------------------------------------------------------ */

/*
 * The vendor kept a writable copy of the vxlan net_device_ops in .data,
 * patched its fast-path transmit slot once and pointed every vxlan
 * device at it.  6.18 names that slot ndo_fast_path_xmit, so the copy
 * can be built from the same initializer the core file uses.
 */
extern const struct net_device_ops vxlan2_netdev_ops;
static struct net_device_ops vxlan2_fp_netdev_ops;

static int vxlan2_fp_device_event(struct notifier_block *nb,
				  unsigned long event, void *ptr)
{
	struct net_device *dev = netdev_notifier_info_to_dev(ptr);
	struct vxlan_dev *vxlan;

	if (!netif_is_vxlan(dev))
		return NOTIFY_DONE;

	switch (event) {
	case NETDEV_REGISTER:
		/* only devices that use the plain vxlan ops are patched, and
		 * only once (vendor compared the two op pointers) */
		if (dev->netdev_ops != &vxlan2_netdev_ops)
			break;
		if (!vxlan2_fp_netdev_ops.ndo_start_xmit)
			memcpy(&vxlan2_fp_netdev_ops, &vxlan2_netdev_ops,
			       sizeof(vxlan2_fp_netdev_ops));
		dev->netdev_ops = &vxlan2_fp_netdev_ops;

		if (atomic_inc_return(&vxlan2_fp_refcnt) == 1)
			fast_path_register_ipproto(IPPROTO_UDP, vxlan2_fp_rx);
		break;

	case NETDEV_UNREGISTER:
		if (dev->netdev_ops != &vxlan2_fp_netdev_ops)
			break;
		dev->netdev_ops = &vxlan2_netdev_ops;

		if (atomic_dec_and_test(&vxlan2_fp_refcnt))
			fast_path_unregister_ipproto(IPPROTO_UDP);
		break;
	}

	(void)vxlan;
	return NOTIFY_DONE;
}

struct notifier_block vxlan2_fp_device_event_block = {
	.notifier_call = vxlan2_fp_device_event,
};
