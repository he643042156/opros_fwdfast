// SPDX-License-Identifier: GPL-2.0
/*
 * ptp.c - PTP (IEEE 1588) RX/TX timestamp hooks and NETLINK 30 transport.
 *
 * Reconstructed from packet_hook.ko (RouterOS 7.26beta7 arm64, Linux 5.6.3):
 *	ptp_hook_init		0x1232a0
 *	ptp_hook_exit		0x1150e8
 *	ptp_hook_on_tx_tstamp	0x114c20
 *	ptp_hook_on_rx_tstamp	0x114c80
 *	ptp_hook_inc		0x114d80
 *	ptp_hook_dec		0x114de8
 *	ptp_hook_ptype_rx	0x114e28
 *	ptp_hook_netlink_input	0x115028
 *
 * ABI
 * ---
 * NETLINK protocol 30, kernel socket on init_net, input callback only.  The
 * vendor requests no multicast groups (cfg.groups = 0); the netlink core
 * rounds that up to 32, so userspace can subscribe to group 1 (RX
 * timestamps) and group 2 (TX timestamps).
 *
 * Every message begins with a 12-byte host-order header:
 *	u32 ifindex;
 *	u64 tstamp;
 * followed by frame bytes.  RX messages carry the complete Ethernet frame
 * (header included); TX messages carry the skb handed to
 * ptp_hook_on_tx_tstamp() with a 12-byte header pushed in front of its data
 * pointer.
 *
 * While at least one driver holds a reference through ptp_hook_inc(), two
 * packet_type taps are registered: ETH_P_IP first, ETH_P_1588 second.  The
 * kernel dispatches by skb->protocol, so each frame reaches
 * ptp_hook_ptype_rx() at most once; the IPv4 case additionally requires a
 * UDP destination port of 319 (event) or 320 (general).
 *
 * The vendor exports four symbols without GPL restriction:
 *	ptp_hook_on_tx_tstamp(), ptp_hook_on_rx_tstamp(),
 *	ptp_hook_inc(), ptp_hook_dec().
 */
#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/types.h>
#include <linux/skbuff.h>
#include <linux/netdevice.h>
#include <linux/etherdevice.h>
#include <linux/if_ether.h>
#include <linux/in.h>
#include <linux/netlink.h>
#include <linux/net_namespace.h>
#include <linux/unaligned.h>
#include <linux/numa.h>
#include <linux/percpu.h>
#include "packet_hook.h"

#define PTP_NL_PROTO		30
#define PTP_NL_GROUP_RX		1
#define PTP_NL_GROUP_TX		2

/* Vendor frame header: ifindex at +0, 64-bit timestamp at +4. */
#define PTP_HDR_LEN		12
/* Vendor rejects netlink messages shorter than 0x2e bytes. */
#define PTP_NL_MIN_LEN		0x2e

struct ptp_tstamp_hdr {
	u32 ifindex;
	u64 tstamp;
} __packed;

static struct sock *ptp_nl_sk;
static unsigned int ptp_refcnt;

static int ptp_hook_ptype_rx(struct sk_buff *skb, struct net_device *dev,
			     struct packet_type *pt, struct net_device *orig_dev);
static void ptp_hook_netlink_input(struct sk_buff *skb);

void ptp_hook_on_tx_tstamp(struct sk_buff *skb, u64 tstamp);
void ptp_hook_on_rx_tstamp(struct sk_buff *skb, u64 tstamp);
void ptp_hook_inc(void);
void ptp_hook_dec(void);

/*
 * Both taps share one receive function.  Vendor objects: 0x1201b8
 * (ETH_P_IP, registered first) and 0x1201f8 (ETH_P_1588).
 */
static struct packet_type ptp_ptype_ip __read_mostly = {
	.type = htons(ETH_P_IP),
	.func = ptp_hook_ptype_rx,
};

static struct packet_type ptp_ptype_1588 __read_mostly = {
	.type = htons(ETH_P_1588),
	.func = ptp_hook_ptype_rx,
};

/*
 * Vendor 0x114c20.  The switch driver passes the frame it is about to send
 * plus the hardware TX timestamp.  With a socket and 12 bytes of headroom
 * the vendor pushes the header, stores the timestamp at offset 4 and
 * broadcasts the skb to group 2 (netlink_broadcast() consumes it);
 * otherwise the skb is freed.
 *
 * ADAPTED: the vendor never initialises the ifindex word (bytes 0..3), so
 * userspace received uninitialised headroom there.  Fill it from skb->dev,
 * matching the RX header.
 */
void ptp_hook_on_tx_tstamp(struct sk_buff *skb, u64 tstamp)
{
	struct ptp_tstamp_hdr *hdr;

	if (ptp_nl_sk && skb_headroom(skb) >= PTP_HDR_LEN) {
		hdr = skb_push(skb, PTP_HDR_LEN);
		hdr->ifindex = skb->dev ? skb->dev->ifindex : 0;
		hdr->tstamp = tstamp;
		netlink_broadcast(ptp_nl_sk, skb, 0, PTP_NL_GROUP_TX,
				  GFP_ATOMIC);
		return;
	}

	kfree_skb(skb);
}
EXPORT_SYMBOL(ptp_hook_on_tx_tstamp);

/*
 * Vendor 0x114c80.  Push the Ethernet header back in front of skb->data,
 * then build a group-1 message consisting of the 12-byte header and the
 * whole frame.  The vendor allocates skb->len + 0x1a bytes and skb_put()s
 * all of them before filling the two header words; the explicit two-step
 * skb_put() below is equivalent.  The original skb is always freed
 * afterwards; the broadcast consumes the new skb.
 */
void ptp_hook_on_rx_tstamp(struct sk_buff *skb, u64 tstamp)
{
	struct ptp_tstamp_hdr *hdr;
	struct sk_buff *out;
	unsigned int len;

	if (ptp_nl_sk && skb_headroom(skb) >= ETH_HLEN) {
		len = skb->len;
		skb_push(skb, ETH_HLEN);
		out = __alloc_skb(len + PTP_HDR_LEN + ETH_HLEN, GFP_ATOMIC,
				  0, NUMA_NO_NODE);
		if (!out) {
			kfree_skb(skb);
			return;
		}
		hdr = skb_put(out, PTP_HDR_LEN);
		/*
		 * ADAPTED: the vendor reads skb->dev without a NULL check; a
		 * NULL dev cannot be represented in the ifindex field, use 0.
		 */
		hdr->ifindex = skb->dev ? skb->dev->ifindex : 0;
		hdr->tstamp = tstamp;
		if (skb_copy_bits(skb, 0, skb_put(out, skb->len),
				  skb->len)) {
			kfree_skb(out);
			kfree_skb(skb);
			return;
		}
		netlink_broadcast(ptp_nl_sk, out, 0, PTP_NL_GROUP_RX,
				  GFP_ATOMIC);
	}

	kfree_skb(skb);
}
EXPORT_SYMBOL(ptp_hook_on_rx_tstamp);

/*
 * Vendor 0x114e28.  Protocol tap for the two packet_type registrations.
 *
 * The vendor first requires the reception port to be one of its switch
 * ports: bit 31 set in the u32 at dev+0x21c, bit 8 set in the u16 at
 * dev+0xa14 ("PTP capable"), and a driver ops table at dev+0xb38 whose +8
 * slot is a non-NULL rx_tstamp callback.
 *
 * ADAPTED: those are private fields of the vendor switch driver and have no
 * equivalent in this tree.  The gate is skipped; every net_device is
 * eligible and the protocol/port checks below are the whole filter.
 *
 * A matching frame is cloned with its data still at L3, the clone's dev is
 * replaced by the port and the clone is reported.  ADAPTED: the vendor
 * hands event messages (msgtype & 0xc == 0) to the driver callback with
 * code 0x42 for L2 or 0x12 for IPv4 and only non-event messages to
 * ptp_hook_on_rx_tstamp(clone, 0).  No driver callback exists here, so both
 * classes take the general path and are broadcast on group 1 with timestamp
 * 0.
 *
 * The original skb is freed and 0 is returned, letting the normal protocol
 * stack process its own reference.
 */
static int ptp_hook_ptype_rx(struct sk_buff *skb, struct net_device *dev,
			     struct packet_type *pt,
			     struct net_device *orig_dev)
{
	struct net_device *port;
	unsigned char *l3, *eth;
	struct sk_buff *clone;
	unsigned int len, ihl, ulen;

	port = *this_cpu_ptr(&per_cpu_port);
	if (!port)
		port = dev;

	/*
	 * ADAPTED: the vendor dereferences the header assuming a linear frame
	 * (its data_len guard can never fire); drop paged skbs instead of
	 * reading beyond the linear area.
	 */
	if (skb->data_len || skb_headroom(skb) < ETH_HLEN)
		goto drop;

	l3 = skb->data;
	eth = l3 - ETH_HLEN;
	len = skb->len;

	if (get_unaligned_be16(eth + 12) == ETH_P_1588) {
		/* Vendor requires len + 14 > 0x2f. */
		if (len + ETH_HLEN <= 0x2f)
			goto drop;
	} else if (get_unaligned_be16(eth + 12) == ETH_P_IP) {
		/* Vendor requires len + 14 > 0x21, UDP and a full header. */
		if (len + ETH_HLEN <= 0x21)
			goto drop;
		if (l3[9] != IPPROTO_UDP)
			goto drop;
		ihl = (l3[0] & 0x0f) * 4;
		if (ihl + 0x38 > len + ETH_HLEN)
			goto drop;
		ulen = ETH_HLEN + ihl;
		if (get_unaligned_be16(eth + ulen + 2) != 319 &&
		    get_unaligned_be16(eth + ulen + 2) != 320)
			goto drop;
	} else {
		goto drop;
	}

	clone = skb_clone(skb, GFP_ATOMIC);
	if (!clone)
		goto drop;
	clone->dev = port;
	ptp_hook_on_rx_tstamp(clone, 0);

drop:
	kfree_skb(skb);
	return 0;
}

/*
 * Vendor 0x115028.  Called by the NETLINK 30 core with the raw userspace
 * skb: the first host-order word is the target ifindex and at least 0x2e
 * bytes are required.  The vendor then applies the same private switch-port
 * gate, skb_pull()s the 12-byte header, clones the rest, points the clone at
 * the device and feeds it to the driver's ops+0x10 TX timestamp callback.
 * The original skb is left alone for the netlink core to consume.
 *
 * ADAPTED: no switch driver ops ABI exists in this kernel, so the message is
 * validated and dropped.
 */
static void ptp_hook_netlink_input(struct sk_buff *skb)
{
	struct net_device *dev;
	u32 ifindex;

	if (skb->len < PTP_NL_MIN_LEN)
		return;
	memcpy(&ifindex, skb->data, sizeof(ifindex));
	dev = dev_get_by_index(&init_net, ifindex);
	if (!dev)
		return;
	/* ADAPTED: vendor's driver handoff (skb_pull(12), clone, ops+0x10)
	 * has no equivalent; the request is dropped after validation. */
	dev_put(dev);
}

static void ptp_packs_add(void)
{
	dev_add_pack(&ptp_ptype_ip);
	dev_add_pack(&ptp_ptype_1588);
}

static void ptp_packs_del(void)
{
	dev_remove_pack(&ptp_ptype_1588);
	dev_remove_pack(&ptp_ptype_ip);
}

/* Vendor 0x114d80: the first reference installs both taps. */
void ptp_hook_inc(void)
{
	ptp_refcnt++;
	if (ptp_refcnt == 1)
		ptp_packs_add();
}
EXPORT_SYMBOL(ptp_hook_inc);

/* Vendor 0x114de8: the last reference removes both taps. */
void ptp_hook_dec(void)
{
	if (!ptp_refcnt)
		return;
	ptp_refcnt--;
	if (!ptp_refcnt)
		ptp_packs_del();
}
EXPORT_SYMBOL(ptp_hook_dec);

/*
 * Vendor 0x1232a0: protocol 30 with an input callback and no requested
 * groups.  The vendor ignores socket creation failure and always returns 0;
 * do the same (main.c treats the subsystem init as void).
 */
int ptp_hook_init(void)
{
	struct netlink_kernel_cfg cfg = {
		.groups = 0,
		.input = ptp_hook_netlink_input,
	};

	ptp_nl_sk = netlink_kernel_create(&init_net, PTP_NL_PROTO, &cfg);
	ptp_refcnt = 0;
	return 0;
}

/*
 * Vendor 0x1150e8: release the socket, then remove the taps if a driver
 * still holds references (the vendor zeroes the count without a lock).
 */
void ptp_hook_exit(void)
{
	if (ptp_nl_sk) {
		netlink_kernel_release(ptp_nl_sk);
		ptp_nl_sk = NULL;
	}
	if (ptp_refcnt) {
		ptp_packs_del();
		ptp_refcnt = 0;
	}
}

/*
 * Vendor addresses implemented in this file:
 *	ptp_hook_init		0x1232a0
 *	ptp_hook_exit		0x1150e8
 *	ptp_hook_on_tx_tstamp	0x114c20
 *	ptp_hook_on_rx_tstamp	0x114c80
 *	ptp_hook_inc		0x114d80
 *	ptp_hook_dec		0x114de8
 *	ptp_hook_ptype_rx	0x114e28
 *	ptp_hook_netlink_input	0x115028
 *	netlink socket ptr	0x1201a8
 *	reference count		0x1201b0
 *	packet_type ETH_P_IP	0x1201b8
 *	packet_type ETH_P_1588	0x1201f8
 */
