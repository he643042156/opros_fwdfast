// SPDX-License-Identifier: GPL-2.0
/*
 * sch_agr.c - RouterOS packet packing qdisc (kind "agr").
 *
 * Recovered from the official RouterOS 7.26beta7 module
 *   net/sched/sch_agr.ko
 *   sha256 0fcdc29a2bbb5f2fc7cfb15b8553540d4b8f5a6fe23feca9acbd2707834ee029
 *   vermagic "5.6.3 SMP mod_unload aarch64" (no license string in .modinfo).
 *
 * Official behaviour (REA corpus G05/rea/sch_agr/functions/):
 *   Qdisc_ops "agr" @.data 0x1026b0:
 *     enqueue @0x101f30, dequeue @0x1025e8, peek @0x101f00,
 *     init @0x1024f8, reset @0x101c48, destroy @0x1022d8,
 *     change @0x102330, dump @0x101bd0, class ops @0x102768.
 *   Private data layout (priv_size 0x48): sch+0  child qdisc+8,
 *   timer+0x10, packed counter +0x38, target list +0x40.
 *   Target layout (0x60): timestamp+0, compressor state+8 (0x38),
 *   MAC+0x40, mode+0x48, blog+0x4c, min+0x50, next+0x58.
 *   change() parses TCA_OPTIONS as an array of 20-byte target entries
 *   { mac[6], pad[2], u32 mode, u32 blog, u32 min } (host endian).
 *   Enqueue puts packets into an internal pfifo child; agr_run drains it,
 *   packs packets whose EtherType is IPv4, whose source MAC equals the
 *   egress device address and whose destination MAC equals a configured
 *   target.  When the target buffer is full or older than 10000 (ktime
 *   units) a packed frame is built (dst=target, src=dev_addr,
 *   EtherType 0x9000 for mode==1 else 0x9001) and queued on sch->q;
 *   proto_agr de-aggregates it on the peer.
 *
 * Inter-module contract: see proto_agr.c; both modules statically link the
 * same agr_compr.c codec.  No symbols are exchanged between the modules.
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
#include <linux/timer.h>
#include <linux/jiffies.h>
#include <linux/ktime.h>
#include <linux/slab.h>
#include <linux/rtnetlink.h>
#include <net/sch_generic.h>
#include <net/pkt_sched.h>
#include <net/netlink.h>

#include "agr_compr.h"

struct agr_target {
	ktime_t ts;			/* 0x00 last buffer-start timestamp */
	struct agr_compr c;		/* 0x08 compressor state (0x38 bytes) */
	u8 mac[6];			/* 0x40 */
	u16 pad;			/* 0x46 */
	u32 mode;			/* 0x48 */
	u32 blog;			/* 0x4c */
	u32 min;			/* 0x50 parsed but unused by this build */
	u32 pad2;			/* 0x54 */
	struct agr_target *next;	/* 0x58 */
};

struct agr_sched {
	struct Qdisc *sch;		/* 0x00 */
	struct Qdisc *child;		/* 0x08 internal pfifo */
	struct timer_list timer;	/* 0x10 watchdog */
	u32 packed;			/* 0x38 */
	u32 pad;
	struct agr_target *targets;	/* 0x40 */
};

/*
 * Official FUN_00101908 @0x101908 (sch_agr flavour): append to the qdisc
 * private skb list and bump qlen; no backlog accounting (vendor behaviour).
 */
static void agr_qtail(struct sk_buff *skb, struct qdisc_skb_head *qh)
{
	struct sk_buff *last = qh->tail;

	if (last) {
		skb->next = NULL;
		last->next = skb;
		qh->tail = skb;
	} else {
		qh->tail = skb;
		qh->head = skb;
	}
	qh->qlen++;
}

/*
 * Official FUN_00101b18 @0x101b18: finish and queue the current packed
 * frame for transmission.  Mode 1 uses EtherType 0x9000 (simple), other
 * modes 0x9001 (compressed).  skb->protocol is always set to 0x9000 as in
 * the official module.
 */
static void agr_flush_target(struct Qdisc *sch, struct agr_sched *priv,
			     struct agr_target *t)
{
	struct sk_buff *skb = agr_get_compressed(&t->c);
	struct net_device *dev = qdisc_dev(sch);
	u8 *data = skb->data;

	memcpy(data, t->mac, 6);
	memcpy(data + 6, dev->dev_addr, 6);
	skb->protocol = htons(0x9000);
	*(__be16 *)(data + 12) = htons(t->mode == 1 ? 0x9000 : 0x9001);
	skb->dev = dev;
	agr_qtail(skb, &sch->q);
	agr_reset_compress(&t->c);
}

/*
 * Official FUN_00101cf8 @0x101cf8: drain the internal child qdisc, pack
 * matching packets, flush aged targets and arm the watchdog.
 *
 * Note: the official enqueue comparison treats a child enqueue return of 1
 * as success and anything else as a drop (the 5.6.3 stack returns
 * NET_XMIT_SUCCESS == 0); this doubles as a correct drop indication when
 * returned to dev_queue_xmit() but mis-accounts the qdisc bstats/qstats.
 * The quirk is preserved verbatim.
 */
static void agr_run(struct Qdisc *sch, struct agr_sched *priv)
{
	ktime_t now = ktime_get();
	struct net_device *dev = qdisc_dev(sch);
	struct agr_target *t;
	struct sk_buff *skb;
	u8 *data;

drain:
	do {
		skb = priv->child->dequeue(priv->child);
		if (!skb)
			break;
		data = skb->data;
		if (*(__be16 *)(data + 12) == htons(ETH_P_IP) &&
		    memcmp(data + 6, dev->dev_addr, ETH_ALEN) == 0) {
			for (t = priv->targets; t; t = t->next) {
				bool flushed = false;

				if (memcmp(data, t->mac, ETH_ALEN))
					continue;
				if (skb_is_nonlinear(skb) &&
				    !__pskb_pull_tail(skb, skb->data_len))
					break;
				if (!agr_compress_packet(&t->c,
						skb_network_header(skb))) {
					agr_flush_target(sch, priv, t);
					if (!agr_compress_packet(&t->c,
							skb_network_header(skb))) {
						agr_reset_compress(&t->c);
						break;
					}
					flushed = true;
					priv->packed++;
					t->ts = now;
				} else {
					priv->packed++;
					if (agr_get_pcount(&t->c) == 1)
						t->ts = now;
				}
				kfree_skb(skb);
				if (!flushed)
					goto drain;
				goto cond;
			}
		}
		agr_qtail(skb, &sch->q);
cond:
		;
	} while (sch->q.qlen < 2);

	/* Flush targets whose buffer has waited longer than 10000. */
	for (t = priv->targets; t; t = t->next) {
		if (agr_get_pcount(&t->c) &&
		    (u64)(now - t->ts) > 10000) {
			agr_flush_target(sch, priv, t);
			if (sch->q.qlen > 1)
				return;
		}
	}

	if (sch->q.qlen == 0 && priv->packed &&
	    !timer_pending(&priv->timer)) {
		priv->timer.expires = jiffies + 1;
		add_timer(&priv->timer);
	}
}

static int agr_enqueue(struct sk_buff *skb, struct Qdisc *sch,
		       struct sk_buff **to_free)
{
	struct agr_sched *priv = qdisc_priv(sch);
	int ret;

	if (skb->ip_summed == CHECKSUM_PARTIAL) {
		skb->csum_start = skb->transport_header;
		if (skb_checksum_help(skb)) {
			kfree_skb(skb);
			return false;
		}
	}

	ret = qdisc_enqueue(skb, priv->child, to_free);
	if (ret != 1)
		qdisc_qstats_drop(sch);
	else
		qdisc_bstats_update(sch, skb);

	if (sch->q.qlen == 0)
		agr_run(sch, priv);

	return ret == 1;
}

static struct sk_buff *agr_dequeue(struct Qdisc *sch)
{
	struct agr_sched *priv = qdisc_priv(sch);
	struct sk_buff *skb = sch->q.head;
	struct sk_buff *next;

	if (!skb) {
		agr_run(sch, priv);
		skb = sch->q.head;
		if (!skb)
			return NULL;
	}
	next = skb->next;
	sch->q.head = next;
	sch->q.qlen--;
	if (!next)
		sch->q.tail = NULL;
	skb->next = NULL;
	return skb;
}

static struct sk_buff *agr_peek(struct Qdisc *sch)
{
	struct agr_sched *priv = qdisc_priv(sch);

	if (!sch->q.head)
		agr_run(sch, priv);
	return sch->q.head;
}

static void agr_watchdog(struct timer_list *t)
{
	struct agr_sched *priv = timer_container_of(priv, t, timer);

	__netif_schedule(priv->sch);
}

static int agr_change(struct Qdisc *sch, struct nlattr *opt,
		      struct netlink_ext_ack *extack);

static int agr_init(struct Qdisc *sch, struct nlattr *opt,
		    struct netlink_ext_ack *extack)
{
	struct agr_sched *priv = qdisc_priv(sch);

	printk("agr_init\n");
	priv->sch = sch;
	if (qdisc_dev(sch)->type != ARPHRD_ETHER) {
		printk("  failed to create - dev->type != ARPHRD_ETHER\n");
		return -EINVAL;
	}
	priv->child = qdisc_create_dflt(sch->dev_queue, &pfifo_qdisc_ops,
					sch->handle, extack);
	if (!priv->child) {
		printk("  failed to create default qdisc for class\n");
		priv->child = &noop_qdisc;
	}
	timer_setup(&priv->timer, agr_watchdog, 0);
	priv->packed = 0;
	priv->targets = NULL;
	return agr_change(sch, opt, extack);
}

static void agr_reset(struct Qdisc *sch)
{
	struct agr_sched *priv = qdisc_priv(sch);
	struct agr_target *t;

	printk("agr_reset\n");
	timer_delete_sync(&priv->timer);
	qdisc_reset(priv->child);
	for (t = priv->targets; t; t = t->next)
		agr_reset_compress(&t->c);
	ASSERT_RTNL();
	if (sch->q.qlen != 0) {
		rtnl_kfree_skbs(sch->q.head, sch->q.tail);
		sch->q.head = NULL;
		sch->q.tail = NULL;
		sch->q.qlen = 0;
	}
}

static void agr_destroy(struct Qdisc *sch)
{
	struct agr_sched *priv = qdisc_priv(sch);
	struct agr_target *t;

	printk("agr_destroy\n");
	qdisc_put(priv->child);
	while ((t = priv->targets) != NULL) {
		agr_uninit_compress(&t->c);
		priv->targets = t->next;
		kfree(t);
	}
}

static int agr_dump(struct Qdisc *sch, struct sk_buff *skb)
{
	u32 v = 0xdeadbeef;

	printk("agr_dump\n");
	if (nla_put(skb, TCA_OPTIONS, 4, &v)) {
		skb_trim(skb, skb->len);
		return -1;
	}
	return skb->len;
}

static int agr_change(struct Qdisc *sch, struct nlattr *opt,
		      struct netlink_ext_ack *extack)
{
	struct agr_sched *priv = qdisc_priv(sch);
	struct agr_target *t;

	sch_tree_lock(sch);
	while ((t = priv->targets) != NULL) {
		if (agr_get_pcount(&t->c))
			agr_flush_target(sch, priv, t);
		agr_uninit_compress(&t->c);
		priv->targets = t->next;
		kfree(t);
	}

	if (!opt) {
		printk("  no attributes\n");
	} else {
		/* The official module reads the raw nlattr: nla_len field
		 * (payload + 4) minus 4, i.e. the payload length.  Kernel
		 * nla_len() already returns the payload length. */
		u8 *entry = nla_data(opt);
		int len = nla_len(opt);

		while (len > 0x13) {
			printk("agr: target %02x:%02x:%02x:%02x:%02x:%02x, mode: %02x, blog: %d, min %d\n",
			       entry[0], entry[1], entry[2], entry[3],
			       entry[4], entry[5],
			       *(u32 *)(entry + 8), *(u32 *)(entry + 12),
			       *(u32 *)(entry + 16));
			for (t = priv->targets; t; t = t->next) {
				if (memcmp(entry, t->mac, ETH_ALEN) == 0) {
					printk("  duplicate target\n");
					goto next_entry;
				}
			}
			t = kmalloc(128, GFP_ATOMIC);
			if (!t) {
				printk("failed to allocate target\n");
				printk("agr: could not add target\n");
				goto next_entry;
			}
			memset(t, 0, 0x60);
			memcpy(t->mac, entry, ETH_ALEN);
			memcpy(&t->pad, entry + 6, 2);
			t->mode = *(u32 *)(entry + 8);
			t->blog = *(u32 *)(entry + 12);
			t->min = *(u32 *)(entry + 16);
			if (!agr_init_compress(&t->c, t->mode, t->blog) ||
			    !agr_reset_compress(&t->c)) {
				agr_uninit_compress(&t->c);
				printk("agr: could not add target\n");
				/* official module leaks t on this error path */
				goto next_entry;
			}
			t->next = priv->targets;
			priv->targets = t;
next_entry:
			entry += 0x14;
			len -= 0x14;
		}
	}
	sch_tree_unlock(sch);
	return 0;
}

/* ------------------------------ class ops ------------------------------ */

static struct tcf_block *agr_class_tcf_block(struct Qdisc *sch,
					     unsigned long cl,
					     struct netlink_ext_ack *extack)
{
	return NULL;
}

static unsigned long agr_class_bind_tcf(struct Qdisc *sch, unsigned long parent,
					u32 classid)
{
	return 0;
}

static void agr_class_unbind_tcf(struct Qdisc *sch, unsigned long arg)
{
}

static int agr_class_dump(struct Qdisc *sch, unsigned long cl,
			  struct sk_buff *skb, struct tcmsg *tcm)
{
	struct agr_sched *priv = qdisc_priv(sch);

	printk("agr_class_dump\n");
	if (cl == (unsigned long)&priv->child) {
		tcm->tcm_parent = TC_H_ROOT;
		tcm->tcm_handle = sch->handle;
		tcm->tcm_info = priv->child->handle;
		return skb->len;
	}
	printk("  refering not to our class\n");
	return -ENOENT;
}

static void agr_class_walk(struct Qdisc *sch, struct qdisc_walker *arg)
{
	struct agr_sched *priv = qdisc_priv(sch);

	printk("agr_class_walk\n");
	if (arg->stop) {
		printk("  returning because stop set\n");
		return;
	}
	if (arg->count < arg->skip) {
		arg->count++;
		printk("  count < skip\n");
		return;
	}
	if (arg->fn(sch, (unsigned long)&priv->child, arg) < 0) {
		arg->stop = 1;
		printk("  setting stop\n");
	} else {
		arg->count++;
		printk("  success, incing count\n");
	}
}

static unsigned long agr_class_find(struct Qdisc *sch, u32 classid)
{
	struct agr_sched *priv = qdisc_priv(sch);

	printk("agr_class_get\n");
	if (sch->handle == classid)
		return (unsigned long)&priv->child;
	printk("  qdisc handle != cid: 0x%x\n", classid);
	return 0;
}

static int agr_class_change(struct Qdisc *sch, u32 classid, u32 parent,
			    struct nlattr **tb, unsigned long *arg,
			    struct netlink_ext_ack *extack)
{
	struct agr_sched *priv = qdisc_priv(sch);

	printk("agr_class_change\n");
	sch_tree_lock(sch);
	if (!*arg) {
		printk("  no class reference\n");
	} else if (parent == (u32)-1) {
		if (*arg == (unsigned long)&priv->child) {
			printk("  all ok\n");
			sch_tree_unlock(sch);
			return 0;
		}
		printk("  refering not to our class\n");
	} else {
		printk("  pid is not TC_H_ROOT\n");
	}
	sch_tree_unlock(sch);
	return -EINVAL;
}

static int agr_class_delete(struct Qdisc *sch, unsigned long cl,
			    struct netlink_ext_ack *extack)
{
	struct agr_sched *priv = qdisc_priv(sch);

	printk("agr_class_delete\n");
	sch_tree_lock(sch);
	if (cl != (unsigned long)&priv->child)
		printk("  request to delete not our class: 0x%lx\n", cl);
	sch_tree_unlock(sch);
	return -EBUSY;
}

static struct Qdisc *agr_class_leaf(struct Qdisc *sch, unsigned long cl)
{
	struct agr_sched *priv = qdisc_priv(sch);

	printk("agr_class_leaf\n");
	if (cl == (unsigned long)&priv->child)
		return priv->child;
	printk("  refering not to our class\n");
	return NULL;
}

static int agr_class_graft(struct Qdisc *sch, unsigned long cl,
			   struct Qdisc *new, struct Qdisc **old,
			   struct netlink_ext_ack *extack)
{
	struct agr_sched *priv = qdisc_priv(sch);
	struct Qdisc *oldq;

	printk("agr_class_graft\n");
	if (cl != (unsigned long)&priv->child) {
		printk("  refering not to our class\n");
		return -ENOENT;
	}
	if (!new) {
		new = qdisc_create_dflt(sch->dev_queue, &pfifo_qdisc_ops,
					sch->handle, extack);
		if (!new) {
			printk("  failed to create default qdisc\n");
			return -ENOBUFS;
		}
		printk("  created new default qdisc\n");
	}
	sch_tree_lock(sch);
	oldq = priv->child;
	priv->child = new;
	*old = oldq;
	if (oldq) {
		printk("  reseting old qdisc\n");
		qdisc_reset(oldq);
	}
	sch_tree_unlock(sch);
	return 0;
}

static const struct Qdisc_class_ops agr_class_ops = {
	.graft		= agr_class_graft,
	.leaf		= agr_class_leaf,
	.find		= agr_class_find,
	.change		= agr_class_change,
	.delete		= agr_class_delete,
	.walk		= agr_class_walk,
	.tcf_block	= agr_class_tcf_block,
	.bind_tcf	= agr_class_bind_tcf,
	.unbind_tcf	= agr_class_unbind_tcf,
	.dump		= agr_class_dump,
};

static struct Qdisc_ops agr_qdisc_ops = {
	.cl_ops		= &agr_class_ops,
	.id		= "agr",
	.priv_size	= sizeof(struct agr_sched),
	.enqueue	= agr_enqueue,
	.dequeue	= agr_dequeue,
	.peek		= agr_peek,
	.init		= agr_init,
	.reset		= agr_reset,
	.destroy	= agr_destroy,
	.change		= agr_change,
	.dump		= agr_dump,
	.owner		= THIS_MODULE,
};

static int __init sch_agr_init(void)
{
	int err = register_qdisc(&agr_qdisc_ops);

	if (err)
		printk("AGR: registering qdisc failed: %d\n", err);
	return err;
}

static void __exit sch_agr_exit(void)
{
	unregister_qdisc(&agr_qdisc_ops);
}

module_init(sch_agr_init);
module_exit(sch_agr_exit);

MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("RouterOS packet packing qdisc (recovered from sch_agr.ko)");
