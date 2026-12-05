// SPDX-License-Identifier: GPL-2.0
/*
 * ovpn_netdev.c - per-session ovpn-out netdevice and packet delivery.
 *
 * REA evidence:
 *   ovpn_netdev_reg          0x104960
 *   ovpn_netdev_free         0x104a40
 *   ovpn_dev_init            0x103ff8
 *   ovpn_dev_open            0x104240
 *   ovpn_dev_close           0x104274
 *   ovpn_dev_xmit           0x104570
 *   ovpn_dev_set_mac_address 0x1040d8
 *   ovpn_dev_changemtu      0x103fd8
 *   ovpn_dev_ioctl          0x10410c  (ifreq 0x89f0, 0x2c byte stats)
 *   change_mss              0x104294
 *   FUN_001014e0            0x1014e0  deliver decrypted packet to tun/tap
 *   FUN_00101400            0x101400  prepend [u32 session][u16 len]
 *
 * Netdevice name: alloc_netdev_mqs(8, "", ...) then strncpy from
 * add->name (0x104960).  The empty format string was read from
 * .rodata address 0x10590f; ppp always supplies "ppp-o%x".
 */

#include <linux/kernel.h>
#include <linux/slab.h>
#include <linux/etherdevice.h>
#include <linux/if_arp.h>
#include <linux/if_ether.h>
#include <linux/ip.h>
#include <linux/ipv6.h>
#include <linux/tcp.h>
#include <linux/uaccess.h>
#include <net/checksum.h>
#include <net/ip.h>
#include <net/tcp.h>

#include "ovpn.h"

netdev_tx_t ovpn_dev_xmit(struct sk_buff *skb, struct net_device *dev);

static int ovpn_dev_open(struct net_device *dev)
{
	struct netdev_queue *txq = netdev_get_tx_queue(dev, 0);

	/* REA 0x104240: clear TX queue stop bit (bit 0 of txq+0x90) */
	netif_tx_start_queue(txq);
	return 0;
}

static int ovpn_dev_close(struct net_device *dev)
{
	struct netdev_queue *txq = netdev_get_tx_queue(dev, 0);

	/* REA 0x104274: set TX queue stop bit */
	netif_tx_stop_queue(txq);
	return 0;
}

/* REA 0x103fd8: 68 <= mtu < 4097 */
static int ovpn_dev_changemtu(struct net_device *dev, int mtu)
{
	if ((unsigned int)(mtu - 68) >= 0xfbd)
		return -EINVAL;
	dev->mtu = mtu;
	return 0;
}

/* REA 0x1040d8 */
static int ovpn_dev_set_mac_address(struct net_device *dev, void *p)
{
	struct sockaddr *addr = p;
	u32 lo = *(u32 *)addr->sa_data;
	u16 hi = *(u16 *)(addr->sa_data + 4);

	if ((lo & 1) || (!lo && !hi))
		return -EADDRNOTAVAIL;

	/* 6.18 netdev bookkeeping: update the dev_addr shadow as well. */
	dev_addr_mod(dev, 0, addr->sa_data, ETH_ALEN);
	return 0;
}

/* REA 0x10410c, ifreq->ifr_data points at a 0x2c-byte stats buffer */
static int ovpn_dev_siocdevprivate(struct net_device *dev, struct ifreq *ifr,
				   void __user *data, int cmd)
{
	struct ovpn_ioc_stats st;

	if (cmd != OVPN_DEV_IOC_STATS)
		return -EINVAL;
	if (!data)
		return -EFAULT;

	memset(&st, 0, sizeof(st));
	/*
	 * Vendor copies the low 32 bits of the 64-bit netdev stats:
	 *   netdev+0x118 rx_bytes, +0x108 rx_packets,
	 *   netdev+0x120 tx_bytes, +0x110 tx_packets
	 * (net_device_stats order).  6.18 uses atomic_long counters.
	 */
	st.rx_bytes = (u32)DEV_STATS_READ(dev, rx_bytes);
	st.rx_packets = (u32)DEV_STATS_READ(dev, rx_packets);
	st.tx_bytes = (u32)DEV_STATS_READ(dev, tx_bytes);
	st.tx_packets = (u32)DEV_STATS_READ(dev, tx_packets);

	if (copy_to_user(data, &st, sizeof(st)))
		return -EFAULT;
	return 0;
}

#define OVPN_TCPOLEN_MSS	4	/* 6.18 only defines TCPOPT_MSS */

static const struct net_device_ops ovpn_netdev_ops = {
	.ndo_open		= ovpn_dev_open,
	.ndo_stop		= ovpn_dev_close,
	.ndo_start_xmit		= ovpn_dev_xmit,
	.ndo_set_mac_address	= ovpn_dev_set_mac_address,
	.ndo_siocdevprivate	= ovpn_dev_siocdevprivate,
	.ndo_change_mtu		= ovpn_dev_changemtu,
};

/* REA 0x103ff8: dev->netdev_ops = &ovpn_netdev_ops (vendor +0x1f0) */
static void ovpn_dev_init(struct net_device *dev)
{
	dev->netdev_ops = &ovpn_netdev_ops;
}

/* REA 0x104960 */
int ovpn_netdev_reg(struct ovpn_socket *s, struct ovpn_ioc_add *add)
{
	struct net_device *dev;

	dev = alloc_netdev_mqs(sizeof(struct ovpn_socket *), "",
			       NET_NAME_UNKNOWN, ovpn_dev_init, 1, 1);
	if (!dev)
		return -ENOBUFS;

	strscpy(dev->name, add->name, IFNAMSIZ);
	*(struct ovpn_socket **)netdev_priv(dev) = s;
	s->dev = dev;

	dev_addr_mod(dev, 0, add->mac, ETH_ALEN);

	if (add->flags & OVPN_ADD_F_TAP) {
		ether_setup(dev);
	} else {
		/* Tun mode, REA 0x104a00: ARPHRD_NONE / 1500 / IFF_NOARP */
		dev->type = ARPHRD_NONE;
		dev->mtu = 1500;
		dev->flags |= IFF_NOARP;
		dev->addr_len = 0;
	}

	/*
	 * REA 0x1049cc: needed_headroom = 0x98 (152), needed_tailroom = 0x20
	 * (32) and the vendor sets NETIF_F_LLTX (bit 12 = 0x1000).  6.18
	 * removed NETIF_F_LLTX; the behaviour is the same for this driver
	 * because .ndo_start_xmit is already lockless (per-session tx_lock).
	 */
	dev->needed_headroom = 0x98;
	dev->needed_tailroom = 0x20;
	dev->needs_free_netdev = true;

	if (register_netdev(dev)) {
		free_netdev(dev);
		s->dev = NULL;
		return -ENODEV;
	}

	/* copy the actual name back into the ioctl structure */
	memcpy(add->name, dev->name, IFNAMSIZ);
	return 0;
}

/* REA 0x104a40 */
void ovpn_netdev_free(struct ovpn_socket *s)
{
	if (s->dev) {
		unregister_netdev(s->dev);
		s->dev = NULL;
	}
}

/* ------------------------------------------------------------------ */
/* Receive side delivery                                               */
/* ------------------------------------------------------------------ */

/*
 * REA FUN_001014e0 0x1014e0.  Deliver a decrypted packet to the tun/tap
 * device.  The two 16/17-byte constants below come from .rodata:
 *   0x104c00: 2a187bf3641eb4cb07ed2d0a981fc748  (RouterOS ping)
 *   0x104c10: 287f346bd4ef7a812d56b8d3afc5459c06 (explicit disconnect)
 * ppp sends them via sendto() (REA ppp 0x43ce8 / 0x43d58) and recognises
 * the 17-byte one on receive (0x455c0).  Decrypted packets starting with
 * the ping magic are dropped; the disconnect magic is forwarded to ppp.
 */
static const u8 ovpn_ping_magic[16] = {
	0x2a, 0x18, 0x7b, 0xf3, 0x64, 0x1e, 0xb4, 0xcb,
	0x07, 0xed, 0x2d, 0x0a, 0x98, 0x1f, 0xc7, 0x48,
};

static const u8 ovpn_disconnect_magic[17] = {
	0x28, 0x7f, 0x34, 0x6b, 0xd4, 0xef, 0x7a, 0x81,
	0x2d, 0x56, 0xb8, 0xd3, 0xaf, 0xc5, 0x45, 0x9c,
	0x06,
};

static void ovpn_change_mss(struct ovpn_socket *s, struct sk_buff *skb);

void ovpn_dev_deliver(struct ovpn_socket *s, struct sk_buff *skb)
{
	struct net_device *dev = s->dev;
	struct iphdr *iph;

	if (!netif_running(dev)) {
		kfree_skb(skb);
		return;
	}

	DEV_STATS_INC(dev, rx_packets);
	DEV_STATS_ADD(dev, rx_bytes, skb->len);

	if (skb->len >= sizeof(ovpn_ping_magic) &&
	    !memcmp(skb->data, ovpn_ping_magic, sizeof(ovpn_ping_magic))) {
		kfree_skb(skb);
		return;
	}

	if (skb->len >= sizeof(ovpn_disconnect_magic) &&
	    skb->len != 16 &&
	    s->sock->type == SOCK_DGRAM &&
	    !memcmp(skb->data, ovpn_disconnect_magic,
		    sizeof(ovpn_disconnect_magic))) {
		struct sk_buff *out = ovpn_add_len_and_fd(s->fd, skb->len, skb);

		if (out)
			ovpn_rx(s->task, out);
		return;
	}

	skb->dev = dev;
	skb_reset_mac_header(skb);

	if (!(s->add_flags & OVPN_ADD_F_TAP)) {
		u16 proto = htons(ETH_P_IP);

		if (skb->len && (skb->data[0] & 0xf0) == 0x60)
			proto = htons(ETH_P_IPV6);
		skb->protocol = proto;
		skb_reset_network_header(skb);
	} else {
		skb->protocol = eth_type_trans(skb, dev);
	}

	skb_scrub_packet(skb, false);

	/* REA: clear checksum state before injecting into the stack */
	skb->ip_summed = CHECKSUM_NONE;
	skb->csum = 0;
	skb->csum_start = 0;
	skb->csum_offset = 0;

	ovpn_change_mss(s, skb);
	netif_rx(skb);
}

/*
 * REA FUN_00101400 0x101400: prepend [u32 session id][u16 length, be] to a
 * packet handed to user space.  Returns the skb to queue (possibly a copy).
 */
struct sk_buff *ovpn_add_len_and_fd(u32 id, u32 len, struct sk_buff *skb)
{
	struct sk_buff *nskb = skb;
	u16 l = htons((u16)len);

	if (skb_headroom(skb) < 6 || skb_cloned(skb) || skb_shared(skb)) {
		nskb = skb_copy_expand(skb, 6, 0, GFP_ATOMIC);
		if (!nskb) {
			if (net_ratelimit())
				pr_info("ovpn_add_len_and_fd: skb_copy_expand failed\n");
			kfree_skb(skb);
			return NULL;
		}
		kfree_skb(skb);
	}

	skb_push(nskb, 2);
	memcpy(nskb->data, &l, 2);
	skb_push(nskb, 4);
	memcpy(nskb->data, &id, 4);
	return nskb;
}

/* ------------------------------------------------------------------ */
/* MSS clamping, REA change_mss 0x104294 (IPv4/TCP only)               */
/* ------------------------------------------------------------------ */

static void ovpn_change_mss(struct ovpn_socket *s, struct sk_buff *skb)
{
	struct iphdr *iph;
	struct tcphdr *th;
	u8 *opt;
	unsigned int ihl, thl, optlen, i;
	__be16 new_mss;

	if (!s->mss)
		return;
	if (skb->protocol != htons(ETH_P_IP))
		return;
	if (!pskb_may_pull(skb, sizeof(*iph)))
		return;

	iph = ip_hdr(skb);
	ihl = iph->ihl * 4;
	if (iph->version != 4 || iph->ihl < 5 ||
	    iph->protocol != IPPROTO_TCP ||
	    (iph->frag_off & htons(IP_MF | IP_OFFSET)))
		return;

	if (!pskb_may_pull(skb, ihl + sizeof(*th)))
		return;
	th = (struct tcphdr *)((u8 *)iph + ihl);
	thl = th->doff * 4;
	if (thl < sizeof(*th) || !pskb_may_pull(skb, ihl + thl))
		return;

	opt = (u8 *)(th + 1);
	optlen = thl - sizeof(*th);
	new_mss = htons((u16)s->mss);

	/* find an existing MSS option */
	for (i = 0; i < optlen;) {
		if (opt[i] == TCPOPT_EOL)
			break;
		if (opt[i] == TCPOPT_NOP) {
			i++;
			continue;
		}
		if (opt[i] == TCPOPT_MSS) {
			if (i + 3 < optlen && opt[i + 1] == OVPN_TCPOLEN_MSS) {
				u16 cur = ntohs(*(__be16 *)(opt + i + 2));

				if (cur > s->mss) {
					*(__be16 *)(opt + i + 2) = new_mss;
					goto rechecksum;
				}
			}
			return;
		}
		i += opt[i] ?: 1;
	}

	/*
	 * No MSS option: insert one if the header has room (doff < 15) and
	 * the skb can grow by four bytes.  REA 0x104294 requires tailroom
	 * >= 4 and doff < 15.
	 */
	if (th->doff >= 15 || skb_tailroom(skb) < 4)
		return;

	skb_put(skb, 4);
	memmove(opt + 4, opt, optlen);
	opt[0] = TCPOPT_MSS;
	opt[1] = OVPN_TCPOLEN_MSS;
	*(__be16 *)(opt + 2) = new_mss;
	th->doff += 1;

	iph->tot_len = htons(ntohs(iph->tot_len) + 4);
	ip_send_check(iph);

rechecksum:
	/*
	 * The vendor adjusts both checksums incrementally with
	 * inet_proto_csum_replace4(); recomputing yields the identical wire
	 * value and avoids depending on skb csum state.  待证: byte-identical
	 * incremental arithmetic not reproduced.
	 */
	th->check = 0;
	th->check = tcp_v4_check(skb->len - ihl, iph->saddr, iph->daddr,
				 csum_partial((char *)th, skb->len - ihl, 0));
}

/* ------------------------------------------------------------------ */
/* Transmit                                                            */
/* ------------------------------------------------------------------ */

/* REA FUN_00104010: make sure the IP header is writable/linear. */
static bool ovpn_skb_make_writable(struct sk_buff *skb, unsigned int len)
{
	if (skb_is_nonlinear(skb) || skb_cloned(skb) ||
	    skb_shared(skb) || skb->len < len) {
		if (pskb_expand_head(skb, 0, 0, GFP_ATOMIC))
			return false;
	}
	return pskb_may_pull(skb, len);
}

netdev_tx_t ovpn_dev_xmit(struct sk_buff *skb, struct net_device *dev)
{
	struct ovpn_socket *s = *(struct ovpn_socket **)netdev_priv(dev);
	struct netdev_queue *txq = netdev_get_tx_queue(dev, 0);
	struct ovpn_crypto *ci;
	struct ovpn_skb_cb *cb;
	unsigned int blocksize, headroom, tailroom;
	u32 *pidp;
	unsigned long flags;
	int ret;

	if (netif_xmit_stopped(txq))
		goto drop;

	if (!test_bit(OVPN_SOCK_F_ACTIVE, &s->flags) ||
	    !s->cryptos || !s->cryptos->cur)
		goto drop;

	ci = s->cryptos->cur;
	blocksize = ci->tx.blocksize;
	headroom = ALIGN(s->header_len, 4);
	tailroom = blocksize > 1 ?
		blocksize - ((skb->len + 4) & (blocksize - 1)) : 0;

	if (skb_headroom(skb) < headroom || skb_tailroom(skb) < tailroom ||
	    skb_cloned(skb) || skb_is_nonlinear(skb)) {
		struct sk_buff *nskb;

		nskb = skb_copy_expand(skb, headroom, tailroom, GFP_ATOMIC);
		if (!nskb) {
			if (net_ratelimit())
				pr_info("ovpn_expand_skb: skb_copy_expand failed\n");
			goto drop;
		}
		dev_kfree_skb_any(skb);
		skb = nskb;
	}

	if (!ovpn_skb_make_writable(skb, skb->len)) {
		if (net_ratelimit())
			pr_info("ovpn_expand_skb: skb_linearize failed\n");
		goto drop;
	}

	ovpn_change_mss(s, skb);

	spin_lock_irqsave(&s->tx_lock, flags);
	if (ovpn_egress_queue_full(s))
		netif_tx_stop_queue(txq);
	spin_unlock_irqrestore(&s->tx_lock, flags);

	DEV_STATS_INC(dev, tx_packets);
	DEV_STATS_ADD(dev, tx_bytes, skb->len);

	if (txq->trans_start != jiffies)
		txq->trans_start = jiffies;

	skb_scrub_packet(skb, true);

	spin_lock_irqsave(&s->tx_lock, flags);
	if (s->lame && s->cryptos->prev) {
		ci = s->cryptos->prev;
		pidp = &s->pid_old;
	} else {
		ci = s->cryptos->cur;
		pidp = &s->pid_cur;
	}

	if (!*pidp) {
		if (ci->tx.cipher & OVPN_CIPHER_GCM_MASK) {
			pr_info("ovpn_dev_xmit: error - pid rollover in gcm mode\n");
			spin_unlock_irqrestore(&s->tx_lock, flags);
			OVPN_SKB_CB(skb)->state = OVPN_SKB_ERROR;
			smp_mb__after_atomic();
			ovpn_socket_queue_tx(s, skb);
			return NETDEV_TX_OK;
		}
		*pidp = 1;
	}

	cb = OVPN_SKB_CB(skb);
	cb->state = OVPN_SKB_BUSY;
	cb->seq = (*pidp)++;
	cb->tx_key_id = (u8)ci->rx.key_id;
	cb->sock = s;
	spin_unlock_irqrestore(&s->tx_lock, flags);

	ret = ovpn_socket_queue_tx(s, skb);
	if (ret)
		goto drop;

	ret = ovpn_socket_queue_encrypt(s, skb);
	if (ret) {
		OVPN_SKB_CB(skb)->state = OVPN_SKB_ERROR;
		smp_mb__after_atomic();
	}

	return NETDEV_TX_OK;

drop:
	kfree_skb(skb);
	return NETDEV_TX_OK;
}
