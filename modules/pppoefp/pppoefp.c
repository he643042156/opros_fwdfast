// SPDX-License-Identifier: GPL-2.0
/*
 * pppoefp.c - PPPoE fast path.
 *
 * Reconstructed from RouterOS 7.26beta7 pppoefp.ko (Linux 5.6.3):
 *	pppoefp_get_stats64	0x1003b4
 *	pppoefp_ioctl		0x100430
 *	pppoefp_attached	0x1005e8
 *	pppoefp_device_event	0x100604
 *	pppoefp_fast_xmit	0x100700
 *	pppoefp_rx		0x100928
 *	init_module		0x100f00
 *
 * The module intercepts PPPoE session frames before the generic PPP path,
 * rewrites the Ethernet header for the bound ppp net_device and dispatches
 * through fast_path_rx_noinvalidate_nostats().  Transmit installs
 * ndo_fast_path_xmit on the ppp device and builds the PPPoE header there.
 */
#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/netdevice.h>
#include <linux/skbuff.h>
#include <linux/etherdevice.h>
#include <linux/if_ether.h>
#include <linux/if_pppox.h>
#include <linux/ppp_channel.h>
#include <linux/ppp_defs.h>
#include <linux/in.h>
#include <linux/unaligned.h>
#include <linux/uaccess.h>
#include <net/net_namespace.h>
#include <net/netns/generic.h>
#include "fwdfast.h"

#ifndef CONFIG_PPPOE_HASH_BITS
#define CONFIG_PPPOE_HASH_BITS 8
#endif

#define PPPOE_HASH_BITS		CONFIG_PPPOE_HASH_BITS
#define PPPOE_HASH_SIZE		(1 << PPPOE_HASH_BITS)
#define PPPOE_HASH_MASK		(PPPOE_HASH_SIZE - 1)

/* Layout copied from drivers/net/ppp/pppoe.c (struct pppoe_net). */
struct pppoe_net_compat {
	struct pppox_sock __rcu *hash_table[PPPOE_HASH_SIZE];
	spinlock_t hash_lock;
};

extern unsigned int pppoe_net_id;
extern const struct ppp_channel_ops pppoe_chan_ops;
extern int pppoe_xmit(struct ppp_channel *chan, struct sk_buff *skb);
extern netdev_tx_t ppp_start_xmit(struct sk_buff *skb, struct net_device *dev);
extern void ppp_get_stats(void *ppp, void *stats);

static struct net_device_ops *pppoefp_ops(struct net_device *dev)
{
	/* The vendor wrote ndo_fast_path_xmit into the ppp netdev_ops. */
	return (struct net_device_ops *)(unsigned long)dev->netdev_ops;
}

static int pppoe_hash_item(__be16 sid, const unsigned char *addr)
{
	unsigned char hash = 0;
	unsigned int i;

	for (i = 0; i < ETH_ALEN; i++)
		hash ^= addr[i];
	for (i = 0; i < sizeof(u16) * 8; i += 8)
		hash ^= (__force __u32)sid >> i;
	for (i = 8; (i >>= 1) >= PPPOE_HASH_BITS;)
		hash ^= hash >> i;
	return hash & PPPOE_HASH_MASK;
}

static struct pppox_sock *pppoe_lookup(struct net *net, __be16 sid,
					const unsigned char *addr, int ifindex)
{
	struct pppoe_net_compat *pn = net_generic(net, pppoe_net_id);
	struct pppox_sock *po;

	po = rcu_dereference(pn->hash_table[pppoe_hash_item(sid, addr)]);
	while (po) {
		if (po->pppoe_pa.sid == sid &&
		    ether_addr_equal(po->pppoe_pa.remote, addr) &&
		    po->pppoe_ifindex == ifindex)
			return po;
		po = rcu_dereference(po->next);
	}
	return NULL;
}

static struct pppox_sock *pppoe_lookup_dev(struct net *net,
					   struct net_device *dev)
{
	struct pppoe_net_compat *pn = net_generic(net, pppoe_net_id);
	struct pppox_sock *po;
	unsigned int h;

	for (h = 0; h < PPPOE_HASH_SIZE; h++) {
		po = rcu_dereference(pn->hash_table[h]);
		while (po) {
			if (po->pppoe_dev == dev)
				return po;
			po = rcu_dereference(po->next);
		}
	}
	return NULL;
}

/* --------------------------------------------------------------------- */
/* receive                                                               */

/*
 * pppoefp_ipv4_tcp_syn - vendor FUN_0010034c @0x10034c.
 *
 * Returns 1 for the IPv4/TCP connection-setup frames the vendor refuses to
 * fast-path: IPv4, protocol TCP, IHL >= 5, the vendor's byte-swapped
 * fragment test (raw little-endian u16 at IP+6 & 0xff1f == 0) and the TCP
 * SYN flag.  @len is passed exactly as pppoefp_rx passes it in the vendor
 * binary.
 */
static int pppoefp_ipv4_tcp_syn(const u8 *iph, unsigned int len)
{
	unsigned int ihl;

	if (len <= 0x13)
		return 0;
	if (iph[9] != IPPROTO_TCP)
		return 0;
	ihl = iph[0] & 0x0f;
	if (ihl <= 4)
		return 0;
	if ((iph[0] & 0xf0) != 0x40)
		return 0;
	/*
	 * vendor 0x10036c: tst(raw_le16(ip+6), 0xff1f) == 0.  This is the
	 * vendor's byte-swapped IP_OFFSET test: byte 6 must be zero and the
	 * low five bits of byte 7 must be zero (offset bits 7:5 are not
	 * checked).  Mirror it byte for byte, not the textbook ntohs form.
	 */
	if (get_unaligned_le16(iph + 6) & 0xff1f)
		return 0;
	ihl *= 4;
	if (len < ihl + 20)
		return 0;
	/* vendor 0x100380: bit 9 of the LE u16 at TCP+12 == SYN (0x02) */
	return !!(iph[ihl + 13] & 0x02);
}

/*
 * pppoefp_ppp_ethertype - vendor 0x100928 fast-path classification.
 *
 * Only these four PPP protocols take the fast path (REA branches
 * 0x1009b0..0x1009e4 and 0x100b0c..0x100b3c): IPv4 0x0021, IPv6 0x0057,
 * MPLS unicast 0x0281 and MPLS multicast 0x0283.  Everything else (LCP
 * 0xc021, PAP 0xc023, CHAP 0xc223, IPCP 0x8021, IPv6CP 0x8057, ...)
 * returns 0 and must continue on the generic pppoe_rcv path untouched.
 */
static u16 pppoefp_ppp_ethertype(u16 proto)
{
	switch (proto) {
	case PPP_IP:
		return ETH_P_IP;
	case PPP_IPV6:
		return ETH_P_IPV6;
	case PPP_MPLS_UC:
		return ETH_P_MPLS_UC;
	case PPP_MPLS_MC:
		return ETH_P_MPLS_MC;
	}
	return 0;
}

/*
 * pppoefp_ppp_device - resolve the PPP unit net_device for @po.
 *
 * Vendor 0x100b1c walks po->chan.ppp -> pch->ppp -> ppp->dev directly.  In
 * 6.18 struct channel and struct ppp are private to ppp_generic.c, so use
 * the exported ppp_dev_name() gate instead: it returns non-NULL only when
 * chan->ppp, pch->ppp and ppp->dev all exist, i.e. exactly the vendor's
 * channel attached to a unit with a net_device check.  Must be called
 * under the RCU read lock; the returned reference belongs to the caller.
 */
static struct net_device *pppoefp_ppp_device(struct net_device *dev,
					     struct pppox_sock *po)
{
	char name[IFNAMSIZ];
	struct net_device *ppp_dev;
	const char *pname;

	pname = ppp_dev_name(&po->chan);
	if (!pname)
		return NULL;
	strscpy(name, pname, sizeof(name));
	ppp_dev = dev_get_by_name_rcu(dev_net(dev), name);
	if (ppp_dev)
		dev_hold(ppp_dev);
	return ppp_dev;
}

/*
 * pppoefp_rx - vendor 0x100928.
 *
 * Frame layout in the fast-path buffer:
 *	[0x00] Ethernet header (0x0c: 0x8864 PPPoE session)
 *	[0x0e] PPPoE header (ver/type 0x11, code 0, sid, length)
 *	[0x14] PPP protocol
 *	[0x16] payload (IPv4/IPv6/MPLS), or [0x16] MP header + [0x1c] payload
 *
 * Vendor semantics, branch by branch:
 *	- 0x100928..0x100974: not a PPPoE session frame, too short, ver/type
 *	  != 0x11, code != 0, or length beyond the buffer -> return 0; the
 *	  frame continues untouched and the packet_hook priority-23 slow
 *	  handler (packet_hook 0x1588, prio 0x17 in .data+0xb8) reinjects it
 *	  into the stack, where pppoe_rcv (dev_add_pack 0x8864) picks it up.
 *	- 0x100988..0x1009e4 and 0x100acc..0x100b08: PPP protocol must be
 *	  IPv4, IPv6, MPLS UC/MC, or PPP_MP wrapping a complete (B+E = 1)
 *	  uncompressed one of those.  Anything else -> return 0, untouched.
 *	- 0x1009f4/0x100b0c: plain and MP-wrapped IPv4 run the TCP SYN screen
 *	  at 0x10034c (vendor passes len-0x19 for MP, len-0x16 otherwise).
 *	- 0x100a10..0x100b18: session lookup by (sid, remote, ifindex); no
 *	  session or no attached PPP unit (vendor pch->ppp->dev) -> return 0.
 *	- 0x100b1c: the vendor also requires !ppp->closing, no receive
 *	  decompressor (rstate), IFF_UP on ppp->dev and
 *	  ppp->npmode[np] == NPMODE_PASS.  closing/rstate/npmode live in the
 *	  private struct ppp in 6.18 (see the wp12h notes for the divergence).
 *	- 0x100b58..0x100bf0: rewrite the Ethernet header over the 22-byte
 *	  (or 28-byte MP) PPPoE/PPP header, bump ppp_dev->fp.stats rx
 *	  counters, set ppp->last_recv = jiffies, dispatch to the ppp device
 *	  and return -1 (consumed).
 */
static long pppoefp_rx(struct net_device *dev, struct fp_buf *fpb)
{
	unsigned long addr = (unsigned long)fp_buf_addr(fpb);
	unsigned int len = fp_buf_len(fpb);
	struct ethhdr *eth = (struct ethhdr *)addr;
	struct pppoe_hdr *ph;
	struct pppox_sock *po;
	struct net_device *ppp_dev;
	const u8 *payload;
	const u8 *iph;
	u16 proto;
	u16 ethertype;
	unsigned int advance;
	unsigned int syn_len;

	/* vendor 0x100928: PPPoE session frame, at least 22 bytes */
	if (len < ETH_HLEN + sizeof(*ph) + 2)
		return 0;
	if (eth->h_proto != htons(ETH_P_PPP_SES))
		return 0;

	ph = (struct pppoe_hdr *)(addr + ETH_HLEN);
	/* vendor 0x100958: ver/type 0x11 and code 0 on the wire */
	if (ph->ver != 1 || ph->type != 1 || ph->code != 0)
		return 0;
	/* vendor 0x100964: ETH_HLEN + sizeof(*ph) + ph->length <= len */
	if (ntohs(ph->length) + ETH_HLEN + sizeof(*ph) > len)
		return 0;

	payload = (const u8 *)addr + ETH_HLEN + sizeof(*ph);
	proto = get_unaligned_be16(payload);

	if (proto == PPP_MP) {
		/*
		 * vendor 0x100994: PPP multilink is fast-pathed only for a
		 * complete (B+E) fragment with an uncompressed protocol
		 * field.  The 4-byte MP header and embedded protocol are
		 * pulled together with the PPPoE header (advance 8 + 6).
		 */
		if (len < ETH_HLEN + sizeof(*ph) + 2 + 6)
			return 0;
		payload += 2;
		if (payload[0] != 0xc0)
			return 0;
		/* vendor 0x1009a8: compressed protocol fields are skipped */
		if (payload[4] & 0x01)
			return 0;
		proto = get_unaligned_be16(payload + 4);
		ethertype = pppoefp_ppp_ethertype(proto);
		if (!ethertype)
			return 0;
		iph = payload + 6;
		advance = 8 + 6;
		/* vendor passes len-0x19 here, 3 bytes past the IP offset */
		syn_len = len - (ETH_HLEN + sizeof(*ph) + 2 + 3);
	} else {
		ethertype = pppoefp_ppp_ethertype(proto);
		if (!ethertype)
			return 0;
		iph = payload + 2;
		advance = 8;
		syn_len = len - (ETH_HLEN + sizeof(*ph) + 2);
	}

	/* vendor 0x1009f4/0x100b0c: IPv4 TCP SYNs stay on the generic path */
	if (ethertype == ETH_P_IP && pppoefp_ipv4_tcp_syn(iph, syn_len))
		return 0;

	rcu_read_lock();
	po = pppoe_lookup(dev_net(dev), ph->sid, eth->h_source, dev->ifindex);
	if (!po) {
		rcu_read_unlock();
		return 0;
	}
	ppp_dev = pppoefp_ppp_device(dev, po);
	rcu_read_unlock();
	if (!ppp_dev)
		return 0;
	/* vendor 0x100b1c: ppp->dev must be up */
	if (!(ppp_dev->flags & IFF_UP)) {
		dev_put(ppp_dev);
		return 0;
	}

	/*
	 * vendor 0x100b7c: copy the peer address into the new source slot
	 * first; the destination write at addr+advance overlaps the old
	 * Ethernet source bytes.
	 */
	{
		struct ethhdr *neth = (struct ethhdr *)(addr + advance);

		ether_addr_copy(neth->h_source, eth->h_source);
		ether_addr_copy(neth->h_dest, ppp_dev->dev_addr);
		neth->h_proto = htons(ethertype);
	}
	fp_buf_set(fpb, (u8 *)addr + advance, len - advance);

	/* vendor 0x100ba8: bump the ppp device fast-path rx counters */
	if (ppp_dev->fp.stats) {
		struct fp_dev_pcpu_stats *st = this_cpu_ptr(ppp_dev->fp.stats);

		st->fp_rx_packet++;
		st->fp_rx_byte += fp_buf_len(fpb) - ETH_HLEN;
	}
	/* vendor 0x100bd8 also sets ppp->last_recv = jiffies (private here) */

	fast_path_rx_noinvalidate_nostats(ppp_dev, fpb);
	dev_put(ppp_dev);
	return -1;
}

/* --------------------------------------------------------------------- */
/* transmit                                                              */

/*
 * pppoefp_fast_xmit - vendor 0x100700, installed as ndo_fast_path_xmit.
 *
 * The vendor prepends the Ethernet+PPPoE header and forwards through the
 * underlying Ethernet device with fast_path_tx().  When the session or the
 * lower device cannot be resolved the frame falls back to the slow path.
 */
static int pppoefp_fast_xmit(struct net_device *dev, struct fp_buf *fpb)
{
	struct pppox_sock *po;
	struct net_device *lower;
	unsigned long src;
	unsigned int len = fp_buf_len(fpb);
	u8 *buf;

	rcu_read_lock();
	po = pppoe_lookup_dev(dev_net(dev), dev);
	if (!po || !po->pppoe_dev) {
		rcu_read_unlock();
		return fast_path_tx_slow(dev, fpb);
	}
	lower = READ_ONCE(po->pppoe_dev);
	rcu_read_unlock();

	if (!lower)
		return fast_path_tx_slow(dev, fpb);

	buf = skb_bin_alloc_buffer(GFP_ATOMIC);
	if (!buf) {
		skb_bin_free_buffer(fp_buf_addr(fpb));
		return -1;
	}
	src = (unsigned long)fp_buf_addr(fpb);
	memcpy(buf + ETH_HLEN + sizeof(struct pppoe_hdr), (void *)src, len);
	{
		struct ethhdr *eth = (struct ethhdr *)buf;
		struct pppoe_hdr *ph = (struct pppoe_hdr *)(buf + ETH_HLEN);

		ether_addr_copy(eth->h_dest, po->pppoe_pa.remote);
		ether_addr_copy(eth->h_source, lower->dev_addr);
		eth->h_proto = htons(ETH_P_PPP_SES);
		ph->ver = 1;
		ph->type = 1;
		ph->code = 0;
		ph->sid = po->pppoe_pa.sid;
		ph->length = htons(len);
	}
	skb_bin_free_buffer((void *)src);
	fp_buf_set(fpb, buf, len + ETH_HLEN + sizeof(struct pppoe_hdr));
	fast_path_tx(lower, fpb);
	return 1;
}

/* --------------------------------------------------------------------- */
/* attach/detach                                                         */

static void pppoefp_get_stats64(struct net_device *dev,
				struct rtnl_link_stats64 *stats);

static int pppoefp_attached_count;

static int pppoefp_attach(struct net_device *dev)
{
	struct net_device_ops *ops;
	struct pppox_sock *po;

	if (dev->netdev_ops->ndo_start_xmit != ppp_start_xmit)
		return -EOPNOTSUPP;

	rcu_read_lock();
	po = pppoe_lookup_dev(dev_net(dev), dev);
	rcu_read_unlock();
	if (!po || po->chan.ops != &pppoe_chan_ops)
		return -ENOENT;

	ops = pppoefp_ops(dev);
	WRITE_ONCE(ops->ndo_fast_path_xmit, pppoefp_fast_xmit);
	WRITE_ONCE(ops->ndo_get_stats64, pppoefp_get_stats64);
	pppoefp_attached_count++;
	pr_info("registering pppoe fp on %s\n", dev->name);
	return 0;
}

static void pppoefp_detach(struct net_device *dev)
{
	struct net_device_ops *ops = pppoefp_ops(dev);

	if (READ_ONCE(ops->ndo_fast_path_xmit) == pppoefp_fast_xmit) {
		WRITE_ONCE(ops->ndo_fast_path_xmit, NULL);
		if (--pppoefp_attached_count == 0)
			pr_info("unregistering pppoe fp\n");
	}
}

/* --------------------------------------------------------------------- */
/* statistics / ioctl                                                    */

static void pppoefp_get_stats64(struct net_device *dev,
				struct rtnl_link_stats64 *stats)
{
	fast_path_get_stats64(dev, stats);
	stats->rx_errors += dev->stats.rx_errors;
	stats->tx_errors += dev->stats.tx_errors;
	stats->rx_dropped += dev->stats.rx_dropped;
	stats->tx_dropped += dev->stats.tx_dropped;
}

/*
 * pppoefp_ioctl - vendor 0x100430.  RouterOS ioctl 0x89f0 returns the
 * ppp_stats block extended with the fast-path counters.
 */
static int __maybe_unused pppoefp_ioctl(struct net_device *dev, struct ifreq *ifr, int cmd)
{
	struct ppp_stats st;
	void *ppp = netdev_priv(dev);

	if (cmd != 0x89f0)
		return -EOPNOTSUPP;
	if (!capable(CAP_NET_ADMIN))
		return -EPERM;

	memset(&st, 0, sizeof(st));
	fast_path_update_stats(dev);
	ppp_get_stats(ppp, &st);
	if (copy_to_user(ifr->ifr_data, &st, sizeof(st)))
		return -EFAULT;
	return 0;
}

/* --------------------------------------------------------------------- */
/* notifier / module init                                                */

static struct notifier_block pppoefp_notifier;

static int pppoefp_device_event(struct notifier_block *nb, unsigned long event,
				void *ptr)
{
	struct net_device *dev = netdev_notifier_info_to_dev(ptr);

	switch (event) {
	case NETDEV_REGISTER:
	case NETDEV_PRE_UP:
		if (dev->netdev_ops &&
		    dev->netdev_ops->ndo_start_xmit == ppp_start_xmit)
			pppoefp_attach(dev);
		break;
	case NETDEV_UNREGISTER:
		if (dev->netdev_ops &&
		    dev->netdev_ops->ndo_start_xmit == ppp_start_xmit)
			pppoefp_detach(dev);
		break;
	}
	return NOTIFY_DONE;
}

/*
 * Priority 0x10 (16), from the struct fp_handler object in the vendor
 * pppoefp.ko .data.  It must NOT be 10: the vendor framework allows one
 * handler per priority and 10 belongs to fp_vlan_handler.
 */
static struct fp_handler pppoefp_rx_handler = {
	.handler = pppoefp_rx,
	.prio = FP_PRIO_PPPOE,
};

static int __init pppoefp_init(void)
{
	int err;

	pppoefp_notifier.notifier_call = pppoefp_device_event;
	err = register_netdevice_notifier(&pppoefp_notifier);
	if (err)
		return err;
	err = register_fast_path(&pppoefp_rx_handler, NULL);
	if (err)
		unregister_netdevice_notifier(&pppoefp_notifier);
	return err;
}

static void __exit pppoefp_exit(void)
{
	unregister_fast_path(&pppoefp_rx_handler, NULL);
	unregister_netdevice_notifier(&pppoefp_notifier);
}

module_init(pppoefp_init);
module_exit(pppoefp_exit);

MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("PPPoE fast path (reconstructed from RouterOS pppoefp.ko)");
