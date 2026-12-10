// SPDX-License-Identifier: GPL-2.0-or-later
/*
 * pptp.ko - RouterOS PPTP data-plane module, recovered for Linux 6.18.60.
 *
 * Behaviour source: official RouterOS 7.26beta7
 *   bndl/ppp/lib/modules/5.6.3/net/pptp.ko
 *   sha256 1e304d5d9204ef9bfd6f6eca40d261890e81b7f64e6ed44734e96053460404e0
 * REA corpus: gap_fix_20261210_work/G16/rea/pptp (Ghidra 12.2 pseudocode).
 *
 * The official module is a misc char device (/dev/pptp) that links a PPP
 * channel to a GREv1 (PPTP) peer.  It is not the mainline AF_PPPOX driver:
 * it registers a GRE protocol handler (vendor register_gre_proto, protocol
 * field 0x880b) and uses the ppp_channel API (ppp_register_channel/ppp_input).
 *
 * Userspace contract (official /nova/bin/ppp, bndl/ppp):
 *   open("/dev/pptp", O_RDWR)
 *   ioctl 0x400c3101: struct pptp_ioc { u32 saddr, daddr; u16 local_call_id,
 *                      peer_call_id; } host byte order -> link session
 *   ioctl 0x3102    : get ppp channel index (u32 out)
 *   ioctl 0x3103    : get outer gateway IPv4 (u32 out, network order)
 *   close()         : unlink and free
 * All unknown ioctls return 0 (official quirk, reproduced).
 *
 * 6.18 adaptations (documented in gapfix_G16_20261210.md):
 *   - register_gre_proto(struct vendor_gre_proto *) -> gre_add_protocol(
 *     &gre_protocol, GREPROTO_PPTP) plus an explicit GRE protocol field check
 *     (the vendor demux dispatched on the protocol field, mainline dispatches
 *     on the GRE version nibble).
 *   - ppp_get_device() was removed upstream -> ppp_dev_name()+dev_get_by_name().
 *   - rtable+0x84 gateway -> rt->rt_gw4.
 *   - manual dst/conntrack scrubbing on RX -> skb_scrub_packet().
 *   - struct layouts are rebuilt from the official offsets (see comments).
 */

#include <linux/module.h>
#include <linux/miscdevice.h>
#include <linux/fs.h>
#include <linux/uaccess.h>
#include <linux/slab.h>
#include <linux/ppp_channel.h>
#include <linux/if_ether.h>
#include <linux/if_ppp.h>
#include <linux/if_tunnel.h>
#include <linux/in.h>
#include <linux/ip.h>
#include <linux/netdevice.h>
#include <linux/rcupdate.h>
#include <linux/rtnetlink.h>
#include <linux/spinlock.h>
#include <linux/timer.h>
#include <linux/jiffies.h>
#include <linux/skbuff.h>
#include <net/gre.h>
#include <net/icmp.h>
#include <net/ip.h>
#include <net/route.h>

#define PPTP_HASH_BITS		12
#define PPTP_HASH_SIZE		(1 << PPTP_HASH_BITS)
#define PPTP_HDR_ROOM		0xa6	/* chan->hdrlen (official +0x4c) */
#define PPTP_ACK_DELAY		10	/* jiffies, official mod_timer(+10) */
#define PPTP_REORDER_BYTES	0x400	/* seq window (official) */
#define PPTP_REORDER_MAX	0x40	/* queue cap (official 0x40) */
#define PPP_MPPE		0x00fd	/* RFC 3078 protocol field */

/* Official ioctl numbers, literal values taken from pptp_ioctl@0x10043c. */
#define PPTP_IOC_LINK		0x400c3101	/* _IOW('1', 1, 12) */
#define PPTP_IOC_CHAN		0x3102		/* get ppp channel index */
#define PPTP_IOC_GW		0x3103		/* get outer gateway */

struct pptp_ioc {
	__u32 saddr;		/* host order */
	__u32 daddr;		/* host order */
	__u16 local_call_id;	/* host order */
	__u16 peer_call_id;	/* host order */
};

/*
 * Session layout mirrors the official 200-byte object, in particular:
 *   +0x18 saddr, +0x1c daddr, +0x20 local call id, +0x22 peer call id,
 *   +0x28 hash node, +0x38 ppp_channel, +0x60 ack timer, +0x88 lock,
 *   +0x8c seq_sent, +0x90 reorder last seq, +0x98 last reorder jiffies,
 *   +0xa0 ack pending, +0xa4 ack seq, +0xa8 gateway, +0xb0 tx skb queue.
 */
struct pptp_ses {
	u32			linked;		/* +0x00 */
	struct rcu_head		rcu;		/* +0x08 */
	__be32			saddr;		/* +0x18 */
	__be32			daddr;		/* +0x1c */
	__be16			local_call_id;	/* +0x20 */
	__be16			peer_call_id;	/* +0x22 */
	struct list_head	hash;		/* +0x28 */
	struct ppp_channel	chan;		/* +0x38 */
	struct timer_list	ack_timer;	/* +0x60 */
	spinlock_t		lock;		/* +0x88 */
	u32			seq_sent;	/* +0x8c */
	u32			last_reorder;	/* +0x90, init 0xfff */
	unsigned long		last_reorder_jif; /* +0x98 */
	u32			ack_pending;	/* +0xa0 */
	u32			ack_seq;	/* +0xa4 */
	u32			gateway;	/* +0xa8, rt->rt_gw4 */
	struct sk_buff_head	txq;		/* +0xb0 */
};

static struct list_head pptp_hash[PPTP_HASH_SIZE];
static DEFINE_RWLOCK(pptp_hash_lock);
static unsigned long pptp_last_ack_jif;

static int pptp_open(struct inode *inode, struct file *file)
{
	file->private_data = NULL;
	return 0;
}

static void pptp_free_rcu(struct rcu_head *head)
{
	kfree(container_of(head, struct pptp_ses, rcu));
}

/* Official pptp_ses_unlink@0x100830. */
static void pptp_ses_unlink(struct pptp_ses *ses)
{
	struct sk_buff *skb;

	write_lock_bh(&pptp_hash_lock);
	if (!ses->linked) {
		write_unlock_bh(&pptp_hash_lock);
		return;
	}
	ses->linked = 0;
	list_del_init(&ses->hash);
	write_unlock_bh(&pptp_hash_lock);

	spin_lock_bh(&ses->lock);
	while ((skb = __skb_dequeue(&ses->txq)) != NULL)
		kfree_skb(skb);
	spin_unlock_bh(&ses->lock);
}

static void pptp_net_acktimer(struct timer_list *t)
{
	struct pptp_ses *ses = timer_container_of(ses, t, ack_timer);
	struct sk_buff *skb;
	__be32 ack;
	struct flowi4 fl4 = {};
	struct rtable *rt;
	struct net_device *pppdev = NULL;
	struct iphdr *iph;
	struct gre_base_hdr *gre;
	__be16 flags = GRE_KEY | GRE_VERSION_1 | GRE_ACK;
	int ret;

	if (!READ_ONCE(ses->linked))
		return;

	skb = __netdev_alloc_skb(NULL, PPTP_HDR_ROOM + 4, GFP_ATOMIC);
	if (!skb)
		return;
	skb_reserve(skb, PPTP_HDR_ROOM);
	ack = htonl(ses->ack_seq);
	skb_put_data(skb, &ack, sizeof(ack));

	fl4.daddr = ses->daddr;
	fl4.saddr = ses->saddr;
	fl4.flowi4_proto = IPPROTO_GRE;
	rt = ip_route_output_flow(&init_net, &fl4, NULL);
	if (IS_ERR(rt))
		goto drop;
	{
		char *name = ppp_dev_name(&ses->chan);
		if (name)
			pppdev = dev_get_by_name(&init_net, name);
	}
	if (pppdev == rt->dst.dev) {
		if (pppdev)
			dev_put(pppdev);
		dst_release(&rt->dst);
		goto drop;
	}
	if (pppdev)
		dev_put(pppdev);

	ses->gateway = rt->rt_gw4;
	skb_scrub_packet(skb, true);
	skb_dst_set(skb, &rt->dst);
	skb_push(skb, sizeof(struct iphdr) + 8);
	skb_reset_network_header(skb);
	iph = ip_hdr(skb);
	iph->version = 4;
	iph->ihl = 5;
	iph->tos = 0;
	iph->tot_len = htons(skb->len);
	__ip_select_ident(&init_net, iph, 1);
	iph->frag_off = 0;
	iph->ttl = 0x40;
	iph->protocol = IPPROTO_GRE;
	iph->saddr = ses->saddr;
	iph->daddr = ses->daddr;
	ip_send_check(iph);
	skb_set_transport_header(skb, sizeof(struct iphdr));
	gre = (struct gre_base_hdr *)skb_transport_header(skb);
	gre->flags = flags;
	gre->protocol = htons(ETH_P_PPP_SES);
	*(__be16 *)(gre + 1) = htons(0);	/* payload length */
	*((__be16 *)(gre + 1) + 1) = ses->peer_call_id;
	ret = dst_output(dev_net(rt->dst.dev), NULL, skb);
	if (ret == 0)
		return;
drop:
	kfree_skb(skb);
}

static int pptp_net_rcv(struct sk_buff *skb);

static const struct gre_protocol pptp_gre_protocol = {
	.handler = pptp_net_rcv,
};

static u32 pptp_hash_key(__be32 addr, __be16 call_id)
{
	u32 a = (__force u32)addr;
	u16 c = (__force u16)call_id;

	return (a >> 10 ^ a >> 20 ^ a ^ c) & (PPTP_HASH_SIZE - 1);
}

static int pptp_net_rcv(struct sk_buff *skb)
{
	struct gre_base_hdr *gre;
	struct pptp_ses *ses = NULL;
	struct list_head *pos;
	__be16 flags;
	u16 hdr_len, payload_len, call_id;
	__be32 saddr;
	int seq_present, ack_present;
	unsigned long flags_irq;

	if (!pskb_may_pull(skb, 8))
		goto drop;

	gre = (struct gre_base_hdr *)skb->data;
	if (gre->protocol != htons(ETH_P_PPP_SES))
		goto drop;
	flags = gre->flags;
	if ((ntohs(flags) & 0xef7f) != 0x2001) {
		printk("pptp_rcv: bad flags %x\n", ntohs(flags));
		goto drop;
	}
	seq_present = !!(ntohs(flags) & 0x1000);
	ack_present = !!(ntohs(flags) & 0x0080);
	hdr_len = (seq_present ? 12 : 8) + (ack_present ? 4 : 0);
	payload_len = ntohs(*(__be16 *)(skb->data + 4));
	call_id = *((__be16 *)skb->data + 3);

	if (!pskb_may_pull(skb, hdr_len + payload_len))
		goto drop;

	saddr = ip_hdr(skb)->saddr;
	read_lock_bh(&pptp_hash_lock);
	list_for_each(pos, &pptp_hash[pptp_hash_key(saddr, call_id)]) {
		struct pptp_ses *s = list_entry(pos, struct pptp_ses, hash);

		if (s->daddr == saddr && s->local_call_id == call_id) {
			ses = s;
			break;
		}
	}
	if (!ses || !ses->linked) {
		read_unlock_bh(&pptp_hash_lock);
		icmp_send(skb, ICMP_DEST_UNREACH, ICMP_PROT_UNREACH, 0);
		goto drop;
	}

	if (seq_present) {
		u32 seq = ntohl(*(__be32 *)(skb->data + 8));

		spin_lock_irqsave(&ses->lock, flags_irq);
		if ((int)(seq - ses->ack_seq) < 0) {
			if (ses->ack_seq - seq > PPTP_REORDER_BYTES) {
				spin_unlock_irqrestore(&ses->lock, flags_irq);
				read_unlock_bh(&pptp_hash_lock);
				goto drop;
			}
		} else {
			ses->ack_seq = seq;
		}
		ses->ack_pending = 1;
		spin_unlock_irqrestore(&ses->lock, flags_irq);
	}

	if (jiffies != READ_ONCE(pptp_last_ack_jif)) {
		WRITE_ONCE(pptp_last_ack_jif, jiffies);
		mod_timer(&ses->ack_timer, jiffies + PPTP_ACK_DELAY);
	}

	if (payload_len) {
		skb_pull(skb, hdr_len);
		/* Official quirk: payload_length 0x100 skips ACFC stripping. */
		if (payload_len != 0x100) {
			if (skb->len >= 2 && skb->data[0] == 0xff &&
			    skb->data[1] == 0x03)
				skb_pull(skb, 2);
		}
		/* Official clears dst/conntrack/ext by hand; 6.18 helper. */
		skb_scrub_packet(skb, true);
		read_unlock_bh(&pptp_hash_lock);
		ppp_input(&ses->chan, skb);
	} else {
		read_unlock_bh(&pptp_hash_lock);
		kfree_skb(skb);
	}

	return 0;

drop:
	kfree_skb(skb);
	return 0;
}

/* Official FUN_00100a10@0x100a10: build outer IPv4 + GRE base header. */
static int pptp_build_gre(struct pptp_ses *ses, struct sk_buff *skb,
			  __be16 gre_flags, u16 payload_len)
{
	struct flowi4 fl4 = {};
	struct rtable *rt;
	struct net_device *pppdev = NULL;
	struct iphdr *iph;
	struct gre_base_hdr *gre;

	fl4.daddr = ses->daddr;
	fl4.saddr = ses->saddr;
	fl4.flowi4_proto = IPPROTO_GRE;
	rt = ip_route_output_flow(&init_net, &fl4, NULL);
	if (IS_ERR(rt)) {
		if (net_ratelimit())
			printk("pptp: route lookup failed\n");
		return 0;
	}
	{
		char *name = ppp_dev_name(&ses->chan);
		if (name)
			pppdev = dev_get_by_name(&init_net, name);
	}
	if (pppdev == rt->dst.dev) {
		if (pppdev)
			dev_put(pppdev);
		printk("pptp: dropping because of loop\n");
		dst_release(&rt->dst);
		return 0;
	}
	if (pppdev)
		dev_put(pppdev);

	ses->gateway = rt->rt_gw4;
	skb_scrub_packet(skb, true);
	skb_dst_set(skb, &rt->dst);
	skb_push(skb, sizeof(struct iphdr) + 8);
	skb_reset_network_header(skb);
	iph = ip_hdr(skb);
	iph->version = 4;
	iph->ihl = 5;
	iph->tos = 0;
	iph->tot_len = htons(skb->len);
	__ip_select_ident(&init_net, iph, 1);
	iph->frag_off = 0;
	iph->ttl = 0x40;
	iph->protocol = IPPROTO_GRE;
	iph->saddr = ses->saddr;
	iph->daddr = ses->daddr;
	ip_send_check(iph);
	skb_set_transport_header(skb, sizeof(struct iphdr));
	gre = (struct gre_base_hdr *)skb_transport_header(skb);
	gre->flags = gre_flags;
	gre->protocol = htons(ETH_P_PPP_SES);
	*(__be16 *)(gre + 1) = htons(payload_len);
	*((__be16 *)(gre + 1) + 1) = ses->peer_call_id;
	return 1;
}

static u16 pptp_mppe_seq(const struct sk_buff *skb)
{
	return ntohs(get_unaligned((const __be16 *)(skb->data + 2))) & 0xfff;
}

/*
 * Official pptp_net_xmit@0x101048.  Data path with the MPPE 12-bit sequence
 * reorder queue (official checks PPP protocol 0x00fd and keeps packets in
 * order inside a 0x400 window, at most 0x40 queued).
 */
static void pptp_net_xmit(struct pptp_ses *ses, struct sk_buff *skb)
{
	while (skb) {
		u16 plen = skb->len;
		__be16 gre_flags;
		int have_ack = 0;
		int rc;

		if (!READ_ONCE(ses->linked)) {
			printk("pptp_net_xmit: not linked\n");
			kfree_skb(skb);
			return;
		}
		spin_lock_bh(&ses->lock);
		if (skb->len >= 2 && get_unaligned((__be16 *)skb->data) ==
					htons(PPP_MPPE)) {
			u16 seq = pptp_mppe_seq(skb);

			if (((seq - ses->last_reorder) & 0xfff) != 1) {
				struct sk_buff *q;
				bool inserted = false;

				if (((seq - ses->last_reorder) >> 11) & 1) {
					spin_unlock_bh(&ses->lock);
					kfree_skb(skb);
					return;
				}
				skb_queue_walk(&ses->txq, q) {
					u16 qseq = pptp_mppe_seq(q);

					if (((seq - qseq) >> 11) & 1) {
						__skb_queue_before(&ses->txq, q, skb);
						inserted = true;
						break;
					}
				}
				if (!inserted)
					__skb_queue_tail(&ses->txq, skb);
				if ((jiffies - ses->last_reorder_jif < 2) &&
				    ses->txq.qlen < PPTP_REORDER_MAX) {
					spin_unlock_bh(&ses->lock);
					return;
				}
				skb = __skb_dequeue(&ses->txq);
				if (!skb) {
					spin_unlock_bh(&ses->lock);
					return;
				}
				seq = pptp_mppe_seq(skb);
			}
			ses->last_reorder = seq;
			ses->last_reorder_jif = jiffies;
		}

		/* PPP address/control bytes (official pushes 0xff 0x03). */
		{
			u8 *p = skb_push(skb, 2);

			p[0] = 0xff;
			p[1] = 0x03;
		}
		gre_flags = GRE_KEY | GRE_VERSION_1 | GRE_SEQ;
		if (ses->ack_pending) {
			__be32 ack = htonl(ses->ack_seq);
			u8 *p = skb_push(skb, 4);

			memcpy(p, &ack, 4);
			gre_flags = GRE_KEY | GRE_VERSION_1 | GRE_SEQ |
				    GRE_ACK;
			have_ack = 1;
		}
		{
			__be32 seq = htonl(++ses->seq_sent);
			u8 *p = skb_push(skb, 4);

			memcpy(p, &seq, 4);
		}
		spin_unlock_bh(&ses->lock);
		if (have_ack)
			timer_delete(&ses->ack_timer);

		rc = pptp_build_gre(ses, skb, gre_flags, plen + 2);
		if (rc) {
			struct net *net = dev_net(skb_dst(skb)->dev);

			dst_output(net, NULL, skb);
		} else {
			kfree_skb(skb);
		}
		skb = __skb_dequeue(&ses->txq);
	}
}

/* Official pptp_xmit@0x100638 (ppp_channel_ops.start_xmit). */
static int pptp_xmit(struct ppp_channel *chan, struct sk_buff *skb)
{
	struct pptp_ses *ses = chan->private;
	struct sk_buff *nskb;

	if (skb_headroom(skb) < PPTP_HDR_ROOM || skb_cloned(skb)) {
		nskb = skb_realloc_headroom(skb, PPTP_HDR_ROOM);
		kfree_skb(skb);
		if (!nskb)
			return 1;
		skb = nskb;
	}
	pptp_net_xmit(ses, skb);
	return 1;
}

static const struct ppp_channel_ops pptp_chan_ops = {
	.start_xmit = pptp_xmit,
};

/* Official pptp_ses_link@0x100710. */
static int pptp_ses_link(struct pptp_ses *ses, __be32 saddr, __be32 daddr,
			 __be16 local_call_id, __be16 peer_call_id)
{
	u32 bucket;
	int err;

	ses->saddr = saddr;
	ses->daddr = daddr;
	ses->linked = 1;
	ses->local_call_id = local_call_id;
	ses->peer_call_id = peer_call_id;
	timer_setup(&ses->ack_timer, pptp_net_acktimer, 0);
	spin_lock_init(&ses->lock);
	ses->ack_seq = 0;
	ses->last_reorder = 0xfff;
	ses->ack_pending = 0;
	ses->gateway = 0;
	ses->seq_sent = 0;
	ses->last_reorder_jif = jiffies;
	skb_queue_head_init(&ses->txq);
	ses->chan.private = ses;
	ses->chan.ops = &pptp_chan_ops;
	ses->chan.hdrlen = PPTP_HDR_ROOM;

	err = ppp_register_channel(&ses->chan);
	if (err)
		return err;

	bucket = pptp_hash_key(daddr, local_call_id);
	write_lock_bh(&pptp_hash_lock);
	list_add(&ses->hash, &pptp_hash[bucket]);
	write_unlock_bh(&pptp_hash_lock);
	return 0;
}

static long pptp_ioctl(struct file *file, unsigned int cmd, unsigned long arg)
{
	struct pptp_ses *ses = file->private_data;
	long ret = 0;

	switch (cmd) {
	case PPTP_IOC_LINK: {
		struct pptp_ioc ioc;
		struct pptp_ses *new;

		if (ses) {
			printk("pptp: attempt to link when already linked\n");
			return -EBUSY;
		}
		if (copy_from_user(&ioc, (void __user *)arg, sizeof(ioc)))
			return -EFAULT;
		new = kzalloc(sizeof(*new), GFP_KERNEL);
		if (!new) {
			printk("pptp: could not allocate session\n");
			return -ENOMEM;
		}
		file->private_data = new;
		ret = pptp_ses_link(new, htonl(ioc.saddr), htonl(ioc.daddr),
				    htons(ioc.local_call_id),
				    htons(ioc.peer_call_id));
		if (ret) {
			kfree(new);
			file->private_data = NULL;
		}
		break;
	}
	case PPTP_IOC_CHAN: {
		u32 index;

		if (!ses) {
			printk("pptp: attempt to get channel when not linked\n");
			return -EIO;
		}
		index = ppp_channel_index(&ses->chan);
		if (copy_to_user((void __user *)arg, &index, sizeof(index)))
			return -EFAULT;
		break;
	}
	case PPTP_IOC_GW: {
		/* Official has no NULL check here; a faulting read returns
		 * -EFAULT via the uaccess exception table.  Reproduce -EFAULT.
		 */
		if (!ses)
			return -EFAULT;
		if (copy_to_user((void __user *)arg, &ses->gateway,
				 sizeof(ses->gateway)))
			return -EFAULT;
		break;
	}
	default:
		/* Official pptp_ioctl returns 0 for every unknown command. */
		break;
	}
	return ret;
}

static int pptp_release(struct inode *inode, struct file *file)
{
	struct pptp_ses *ses = file->private_data;

	if (ses) {
		file->private_data = NULL;
		pptp_ses_unlink(ses);
		timer_delete_sync(&ses->ack_timer);
		ppp_unregister_channel(&ses->chan);
		call_rcu(&ses->rcu, pptp_free_rcu);
	}
	return 0;
}

static const struct file_operations pptp_fops = {
	.owner		= THIS_MODULE,
	.open		= pptp_open,
	.release	= pptp_release,
	.unlocked_ioctl	= pptp_ioctl,
	.compat_ioctl	= pptp_ioctl,
};

static struct miscdevice pptp_misc = {
	.minor	= MISC_DYNAMIC_MINOR,
	.name	= "pptp",
	.fops	= &pptp_fops,
};

static int __init pptp_init(void)
{
	int i, err;

	for (i = 0; i < PPTP_HASH_SIZE; i++)
		INIT_LIST_HEAD(&pptp_hash[i]);
	err = gre_add_protocol(&pptp_gre_protocol, GREPROTO_PPTP);
	if (err)
		return err;
	err = misc_register(&pptp_misc);
	if (err) {
		printk("pptp: failed to register char device\n");
		gre_del_protocol(&pptp_gre_protocol, GREPROTO_PPTP);
	}
	return err;
}

static void __exit pptp_exit(void)
{
	misc_deregister(&pptp_misc);
	gre_del_protocol(&pptp_gre_protocol, GREPROTO_PPTP);
}

module_init(pptp_init);
module_exit(pptp_exit);

MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("RouterOS PPTP data plane (GREv1 over ppp_channel), 6.18 recovery");
MODULE_AUTHOR("XG-040G-MD fwdfast project");
