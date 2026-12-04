// SPDX-License-Identifier: GPL-2.0
/*
 * romon.c - MikroTik RoMON (RouterOS Management) fast-path handler.
 *
 * Reconstructed from RouterOS 7.26beta7 arm64 romon.ko (Linux 5.6.3):
 *	rmn_nl_packetout	0x10033c
 *	rmn_nl_packetin		0x100418 (FUN_00100418)
 *	rmn_rx			0x100568
 *	rmn_fp_rx		0x100668
 *	rmn_nl_cleanup		0x100780
 *	init_module		0x100900
 *	cleanup_module		0x100988
 *
 * The module owns EtherType 0x88bf (RoMON) and registers:
 *   - a generic-netlink family "ROMON" (version 1, command 1 = packet out,
 *     multicast group "rmn_packetin") used by the userspace /nova/bin/romon
 *     daemon;
 *   - a raw RX hook (priority 925 in the vendor raw-hook namespace) and a
 *     fast-path handler (priority 6) which hand received RoMON frames to
 *     that multicast group and consume them.
 *
 * Netlink ABI (verified against the kernel module and /nova/bin/romon):
 *   packet out  (userspace -> kernel, cmd 1, NLM_F_REQUEST):
 *	attr 1 (u32)	  output interface ifindex
 *	attr 2 (binary)	  full Ethernet frame (up to 0x4000 bytes)
 *   packet in   (kernel -> userspace, cmd 0, group "rmn_packetin"):
 *	attr 1 (u32)	  ingress interface ifindex
 *	attr 2 (binary)	  full Ethernet frame
 *
 * The multicast notification carries the frame starting at its Ethernet
 * header, i.e. including the 14-byte MAC header.
 */
#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/skbuff.h>
#include <linux/netdevice.h>
#include <linux/etherdevice.h>
#include <linux/if_arp.h>
#include <linux/if_ether.h>
#include <linux/if_vlan.h>
#include <linux/numa.h>
#include <linux/genetlink.h>
#include <net/genetlink.h>
#include <net/net_namespace.h>
#include "fwdfast.h"

/* Vendor: EtherType and destination MAC of RoMON frames. */
#define RMN_ETH_P		0x88bf
#define RMN_ETH_ALEN		6
#define RMN_MAX_FRAME_LEN	0x4000

/*
 * Raw skb hook ordering value, recovered from the vendor .data object
 * (romon.ko .data+0x90 = 0x39d).  It is a separate namespace from the
 * fast-path handler priorities; traffic_gen uses 900 and dot1x 912.
 */
#define RMN_RX_HOOK_PRIO	925

enum rmn_attr {
	RMN_ATTR_UNSPEC,
	RMN_ATTR_IFINDEX,	/* u32 */
	RMN_ATTR_FRAME,		/* binary */
	__RMN_ATTR_MAX,
};
#define RMN_ATTR_MAX (__RMN_ATTR_MAX - 1)

enum rmn_cmd {
	RMN_CMD_PACKETIN = 0,	/* kernel -> userspace notification */
	RMN_CMD_PACKETOUT,	/* userspace -> kernel transmit request */
};

/* Destination MAC of RoMON broadcast frames (vendor .bss, set in init). */
static const u8 rmn_mac[RMN_ETH_ALEN] = {
	0x01, 0x80, 0xc2, 0x00, 0x88, 0xbf,
};

static const struct nla_policy rmn_policy[__RMN_ATTR_MAX] = {
	[RMN_ATTR_IFINDEX] = { .type = NLA_U32 },
	[RMN_ATTR_FRAME] = { .type = NLA_BINARY, .len = RMN_MAX_FRAME_LEN },
};

static int rmn_nl_packetout(struct sk_buff *skb, struct genl_info *info);

static const struct genl_ops rmn_ops[] = {
	{
		.cmd		= RMN_CMD_PACKETOUT,
		.doit		= rmn_nl_packetout,
	},
};

static const struct genl_multicast_group rmn_mcgrps[] = {
	{ .name = "rmn_packetin" },
};

static struct genl_family rmn_family = {
	.name		= "ROMON",
	.version	= 1,
	.maxattr	= RMN_ATTR_MAX,
	.policy		= rmn_policy,
	.netnsok	= false,
	.module		= THIS_MODULE,
	.ops		= rmn_ops,
	.n_ops		= ARRAY_SIZE(rmn_ops),
	.mcgrps		= rmn_mcgrps,
	.n_mcgrps	= ARRAY_SIZE(rmn_mcgrps),
};

/*
 * rmn_nl_packetin - broadcast one received RoMON frame to userspace.
 *
 * Vendor FUN_00100418: allocate a generic-netlink message, add the ingress
 * ifindex (attr 1) and the Ethernet frame (attr 2), then broadcast it to
 * the first multicast group of the family.  The original allocation size
 * is reproduced verbatim; only nlmsg_len matters on the wire.
 */
static void rmn_nl_packetin(u32 ifindex, const void *frame, unsigned int len)
{
	struct sk_buff *skb;
	struct nlmsghdr *nlh;
	void *hdr;
	u32 size;

	size = ((len + 0x87) & ~3U) + 0x10;
	skb = __alloc_skb(size, GFP_ATOMIC, 0, NUMA_NO_NODE);
	if (!skb)
		return;

	hdr = genlmsg_put(skb, 0, 0, &rmn_family, 0, RMN_CMD_PACKETIN);
	if (!hdr)
		goto err;

	nlh = (struct nlmsghdr *)((char *)hdr - GENL_HDRLEN - NLMSG_HDRLEN);
	if (nla_put_u32(skb, RMN_ATTR_IFINDEX, ifindex) ||
	    nla_put(skb, RMN_ATTR_FRAME, len, frame))
		goto trim;

	nlh->nlmsg_len = skb->len;

	/* The vendor BUG()s if the family has no multicast group. */
	if (WARN_ON_ONCE(!rmn_family.n_mcgrps))
		goto err;

	genlmsg_multicast_netns(&rmn_family, &init_net, skb, 0, 0,
				GFP_ATOMIC);
	return;

trim:
	skb_trim(skb, (unsigned int)((char *)nlh - (char *)skb->data));
err:
	kfree_skb(skb);
}

/*
 * rmn_nl_packetout - genl command 1: transmit a frame on an interface.
 *
 * Userspace hands us a complete Ethernet frame; the vendor copies it into
 * a freshly allocated skb, sets skb->dev and derives skb->protocol from
 * the EtherType field of the frame, then feeds it to dev_queue_xmit().
 */
static int rmn_nl_packetout(struct sk_buff *skb, struct genl_info *info)
{
	struct net_device *dev;
	struct sk_buff *out;
	const void *frame;
	unsigned int len;

	if (!info->attrs[RMN_ATTR_IFINDEX] || !info->attrs[RMN_ATTR_FRAME])
		return -EINVAL;

	dev = dev_get_by_index(&init_net,
			       nla_get_u32(info->attrs[RMN_ATTR_IFINDEX]));
	if (!dev)
		return -ENODEV;

	frame = nla_data(info->attrs[RMN_ATTR_FRAME]);
	len = nla_len(info->attrs[RMN_ATTR_FRAME]);

	out = __netdev_alloc_skb(NULL, len, GFP_ATOMIC);
	if (!out) {
		dev_put(dev);
		return -ENOMEM;
	}

	skb_put_data(out, frame, len);
	out->dev = dev;
	/* vendor reads the EtherType from the copied frame */
	out->protocol = *(__be16 *)(out->data + 12);

	dev_queue_xmit(out);
	dev_put(dev);
	return 0;
}

/*
 * rmn_rx - raw RX hook for the slow path.
 *
 * Vendor rmn_rx: ignore VLAN-tagged skbs and non-RoMON EtherTypes (do not
 * consume).  Every other RoMON frame is linearised if necessary, reported
 * through the genl multicast group when it is an Ethernet frame that is
 * either unicast or addressed to the RoMON MAC, and then dropped.
 */
static int rmn_rx(struct sk_buff *skb)
{
	unsigned char *mac;

	if (skb_vlan_tag_present(skb) || skb->protocol != htons(RMN_ETH_P))
		return 0;

	if (skb->pkt_type != PACKET_OTHERHOST &&
	    skb->pkt_type != PACKET_LOOPBACK &&
	    skb->dev->type == ARPHRD_ETHER) {
		mac = skb_mac_header(skb);
		if (!(mac[0] & 1) || ether_addr_equal(mac, rmn_mac)) {
			if (skb->data_len) {
				struct sk_buff *clone;

				if (refcount_read(&skb->users) != 1) {
					clone = skb_clone(skb, GFP_ATOMIC);
					if (!clone)
						goto drop;
					kfree_skb(skb);
					skb = clone;
				}
				if (!__pskb_pull_tail(skb, skb->data_len))
					goto drop;
			}
			mac = skb_mac_header(skb);
			rmn_nl_packetin(skb->dev->ifindex, mac,
					skb->len + (skb->data - mac));
		}
	}
drop:
	kfree_skb(skb);
	return 1;
}

/*
 * rmn_fp_rx - fast-path handler, priority 6.
 *
 * Vendor rmn_fp_rx: accept frames of at least 14 bytes with EtherType
 * 0x88bf; report them if the destination is the RoMON multicast MAC or
 * the address of the receiving device.  The vendor then queues the buffer
 * in the per-CPU skb bin for deferred release and returns -1 (consumed).
 *
 * This tree skb_bin is a plain kmalloc/kfree pool with no deferred-drain
 * consumer, so the buffer is released directly; it is the same operation
 * the vendor performs once its bin is drained.
 */
static long rmn_fp_rx(struct net_device *dev, struct fp_buf *fpb)
{
	unsigned int len = fp_buf_len(fpb);
	u8 *frame = fp_buf_addr(fpb);
	const u8 *cmp;

	if (!dev)
		return 0;
	if (len < ETH_HLEN || *(__be16 *)(frame + 12) != htons(RMN_ETH_P))
		return 0;

	cmp = (frame[0] & 1) ? rmn_mac : dev->dev_addr;
	if (!memcmp(frame, cmp, ETH_ALEN))
		rmn_nl_packetin(dev->ifindex, frame, len);

	skb_bin_free_buffer(frame);
	return -1;
}

static struct fp_rx_handler rmn_rx_handler = {
	.prio		= RMN_RX_HOOK_PRIO,
	.handler	= rmn_rx,
};

static struct fp_handler rmn_fp_handler = {
	.handler	= rmn_fp_rx,
	.prio		= FP_PRIO_ROMON,
};

static void rmn_nl_cleanup(void)
{
	genl_unregister_family(&rmn_family);
}

static int __init rmn_init(void)
{
	int err;

	err = genl_register_family(&rmn_family);
	if (err)
		return -EIO;

	pr_info("rmn_nl_init: id %u\n", rmn_family.id);

	register_rx_handler_ignorefastpath(&rmn_rx_handler);
	register_fast_path(&rmn_fp_handler, NULL);
	return 0;
}

static void __exit rmn_exit(void)
{
	unregister_fast_path(&rmn_fp_handler, NULL);
	unregister_rx_handler_ignorefastpath(&rmn_rx_handler);
	synchronize_net();
	rmn_nl_cleanup();
}

module_init(rmn_init);
module_exit(rmn_exit);

MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("MikroTik RoMON fast-path handler (reconstructed from RouterOS romon.ko)");
