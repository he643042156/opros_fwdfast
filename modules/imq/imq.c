// SPDX-License-Identifier: GPL-2.0
/*
 * imq.c - MikroTik RouterOS 7.26 imq driver for Linux 6.18.60.
 *
 * RouterOS' net binary brings up 3 x max(8, num_online_cpus()) imq devices
 * (imq0..imq23 on the 4-core EN7581) and attaches its HTB/queue filters to
 * them.  The vendor driver redirects packets at netfilter LOCAL_IN and
 * POST_ROUTING into the filter's qdisc through the lockless classifiers,
 * cascades type 0 -> 1 -> 2 and finally reinjects the skb through the saved
 * okfn.
 *
 * Field-level source of truth (R-01):
 *   IMQ726  RouterOS 7.26beta7 drivers/net/imq.ko REA pseudocode,
 *           work/pseudocode/lib__modules__5.6.3__drivers__net__imq/functions/
 *   CONTRACT CONTRACT_ENGINE_726.md section 2.3 (device model) and 2.4
 *           (data plane)
 * The GPL 7.25.1 imq/imq.c is only the structural reference; every 7.26
 * difference is listed in
 *   realdevice_merge/staging/wp12/imq/wp12_imq_notes.md
 *
 * This is the WP12 data-plane implementation.  It needs the WP-B kernel
 * support (skb->okfn, skb->layer7seen, Qdisc_ops.enqueue_classified) and the
 * exported fw/linear lockless classifiers.  See the notes for build order.
 *
 * Deliberately not ported: skb_bin (the GPL file includes the header but the
 * 7.26 object has no skb_bin_* undefined symbol), the DEBUG statistics block
 * and the GPL three-field skb_cb layout (does not fit 6.18's 48-byte cb).
 */

#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/init.h>
#include <linux/types.h>
#include <linux/errno.h>
#include <linux/slab.h>
#include <linux/string.h>
#include <linux/spinlock.h>
#include <linux/rcupdate.h>
#include <linux/net.h>
#include <linux/netdevice.h>
#include <linux/if.h>
#include <linux/if_arp.h>
#include <linux/if_ether.h>
#include <linux/byteorder/generic.h>
#include <linux/skbuff.h>
#include <linux/rtnetlink.h>
#include <linux/percpu.h>
#include <linux/ipv6.h>
#include <linux/netfilter.h>
#include <linux/bottom_half.h>
#include <linux/ros_fastpath.h>
#include <net/net_namespace.h>
#include <net/dst.h>
#include <net/pkt_sched.h>
#include <net/sch_generic.h>

/* IMQ726:imq_setup 0x1003a0 / init_module 0x100f60; CONTRACT 2.3.4. */
#define IMQ_TYPE_MAX		3

enum imq_type {
	IMQ_TYPE_TREE		= 0,	/* fw classifier, clstreeid 0 */
	IMQ_TYPE_SIMPLE_IN_OUT	= 1,	/* linear state 0: CLS_IN_OUT */
	IMQ_TYPE_SIMPLE_TOTAL	= 2,	/* linear state 1: CLS_TOTAL */
};

/* 7.26 CLS_IN_OUT / CLS_TOTAL; 0x100f60 writes priv->clstreeid = 0/1. */
#define CLS_IN_OUT		0
#define CLS_TOTAL		1

/*
 * KO726:imq.ko .data contains four nf_hook_ops with raw priority bytes
 * fe ff ff 7f (0x7ffffffe), i.e. the vendor NF_IP_PRI_IMQ / NF_IP6_PRI_IMQ
 * values.  The 6.18 WP-B support header <linux/ros_fastpath.h> provides
 * NF_IP_PRI_IMQ (== NF_IP6_PRI_IMQ == 0x7ffffffe), so use it instead of a
 * private copy (CONTRACT 2.4.2, difference D9).
 */
#define MAX_DEQUEUED_SKBS	4

/* IMQ726:init_module 0x100f60: 12-byte private area (type/num/clstreeid). */
struct imq_priv {
	unsigned int type;
	unsigned int num;
	unsigned int clstreeid;
};

/*
 * 7.26 lockless classification result (PATCH L744055-744058):
 *   struct ll_classify_result { u32 classid; u32 pad; struct Qdisc *qdisc; };
 * 16 bytes on arm64.  The WP-C1 kernel patch defines this struct (with
 * static_asserts) in <net/sch_generic.h>, which is included above, so imq
 * uses the canonical definition rather than a private copy.
 *
 * Exported by the freshly aligned 7.26 classifiers (WP-C, DESIGN C3a/C4a):
 *   cls_fw.ko		fw_lockless_classify(skb, NULL, &res)
 *   cls_linear.ko	linear_lockless_classify(skb, clstreeid, &res)
 * The second linear argument is an integer 0/1, not a pointer (CONTRACT
 * 2.5.1).  Both symbols are non-GPL EXPORT_SYMBOL in 7.26.
 */
extern void fw_lockless_classify(struct sk_buff *skb, void *arg,
				 struct ll_classify_result *res);
extern void linear_lockless_classify(struct sk_buff *skb, u32 clstreeid,
				     struct ll_classify_result *res);

static unsigned int imq_dev_count;
static struct net_device **imq_devs[IMQ_TYPE_MAX];
static unsigned int open_devs;

/*
 * Per-CPU recursion depth around the immediate ndo_start_xmit window
 * (IMQ726:0x100770/0x100934, GPL L174-236).  Only a forwarded packet seen
 * outside this window is dequeued and transmitted inline; nested cascades
 * just schedule the qdisc.
 */
DEFINE_PER_CPU(unsigned int, per_cpu_imq_depth);

/*
 * enable_hooks=0 keeps the WP11 "device model only" fallback: the 3 x n
 * devices exist but no netfilter hook is registered.  Read-only after load
 * so that open/close accounting cannot diverge (WP12 addition, DESIGN 2.3
 * fallback switch).
 */
static bool enable_hooks = true;
module_param(enable_hooks, bool, 0444);
MODULE_PARM_DESC(enable_hooks,
		 "Register imq netfilter redirect hooks (default 1; 0 = WP11 device-model-only fallback)");

/*
 * 7.26 imq_skb_cb (IMQ726:imq_hook 0x1009d0, imq_reinject 0x100480):
 * two 24-byte inet6_skb_parm blocks, no orig_destructor field.
 * 2 x 24 = 48 = sizeof_field(struct sk_buff, cb) in 6.18, so this fits;
 * the GPL 7.25.1 layout (2 x parm + destructor pointer) would not.
 */
struct imq_skb_cb {
	struct inet6_skb_parm orig_inet6_skb_parm;	/* cb+0x00 */
	struct inet6_skb_parm copy_inet6_skb_parm;	/* cb+0x18 */
};

/* IMQ726:0x1009d0: copy cb+0x00..0x17 to cb+0x18..0x2f, zero the original. */
static inline void imq_save_cb(struct sk_buff *skb)
{
	struct imq_skb_cb *cb = (struct imq_skb_cb *)skb->cb;

	cb->copy_inet6_skb_parm = cb->orig_inet6_skb_parm;
	memset(&cb->orig_inet6_skb_parm, 0, sizeof(cb->orig_inet6_skb_parm));
}

/* IMQ726:imq_reinject 0x100480: reverse copy, zero the copy. */
static inline void imq_restore_cb(struct sk_buff *skb)
{
	struct imq_skb_cb *cb = (struct imq_skb_cb *)skb->cb;

	cb->orig_inet6_skb_parm = cb->copy_inet6_skb_parm;
	memset(&cb->copy_inet6_skb_parm, 0, sizeof(cb->copy_inet6_skb_parm));
}

/*
 * imq_destructor - IMQ726:0x100ca0; CONTRACT 2.4.4.
 *
 * 7.26 only does dev_put(skb->dev) (the vendor object drops the per-CPU
 * dev refcount at dev+0x478).  It does not restore the cb and does not
 * call an original destructor: skb_orphan() already consumed that on the
 * way in (difference D3 vs GPL 7.25.1 L105-114).
 */
static void imq_destructor(struct sk_buff *skb)
{
	dev_put(skb->dev);
}

static void imq_reinject(struct sk_buff *skb);

/*
 * imq_enqueue - IMQ726:0x100770 (wrapper) -> 0x100cf8 (lock) ->
 * 0x100934 (body); GPL 7.25.1 L174-236; CONTRACT 2.4.5.
 *
 * classid != 0 uses only q->ops->enqueue_classified; a missing slot means
 * "not consumed" and there is no fallback to q->enqueue (vendor and WP-C
 * ruling).  q->enqueue's return value is ignored for classid == 0.
 *
 * Immediate dequeue applies only to received/forwarded skbs (skb_iif != 0)
 * that are not already inside an immediate-xmit window (*depth == 0); this
 * is the vendor's TCP receive-path deadlock avoidance (GPL L139-171).
 */
static inline bool imq_enqueue(struct sk_buff *skb, struct net_device *imq,
			       struct Qdisc *q, u32 classid)
{
	bool ret = true;
	unsigned int *depth = raw_cpu_ptr(&per_cpu_imq_depth);
	struct sk_buff *dequeued[MAX_DEQUEUED_SKBS];
	unsigned int n = 0, i;
	int skb_iif = skb->skb_iif;
	struct sk_buff *to_free = NULL;

	spin_lock(qdisc_lock(q));

	if (classid) {
		if (likely(q->ops->enqueue_classified))
			ret = q->ops->enqueue_classified(skb, q, &to_free,
							 classid);
		else
			ret = false;
	} else {
		q->enqueue(skb, q, &to_free);
	}

	if (skb_iif && !*depth) {
		for (i = 0; i < MAX_DEQUEUED_SKBS; i++) {
			dequeued[i] = q->ops->dequeue(q);
			if (!dequeued[i])
				break;
			n++;
		}
	}

	spin_unlock(qdisc_lock(q));

	if (unlikely(to_free))
		kfree_skb_list(to_free);

	if (n) {
		*depth += 1;
		for (i = 0; i < n; i++)
			imq->netdev_ops->ndo_start_xmit(dequeued[i], imq);
		*depth -= 1;
	} else {
		__netif_schedule(q);
	}

	return ret;	/* true = consumed; false = caller must reinject */
}

/*
 * imq_xmit - IMQ726:imq_xmit 0x100948; CONTRACT 2.4.6.
 *
 * Dequeued from a type-N qdisc: classify with the next type's linear state.
 * The next type is always 1 or 2, so fw is never called here.  Any miss or
 * enqueue failure reinjects; the skb must stay valid for that path.
 */
static netdev_tx_t imq_xmit(struct sk_buff *skb, struct net_device *imq)
{
	struct imq_priv *priv = netdev_priv(imq);
	unsigned int next = priv->type + 1;
	struct ll_classify_result res = { 0 };

	if (next >= IMQ_TYPE_MAX) {
		imq_reinject(skb);
		return NETDEV_TX_OK;
	}

	imq = imq_devs[next][0];
	priv = netdev_priv(imq);

	linear_lockless_classify(skb, priv->clstreeid,
				 &res);
	if (!res.classid) {
		imq_reinject(skb);
		return NETDEV_TX_OK;
	}

	if (!imq_enqueue(skb, imq, res.qdisc, res.classid)) {
		imq_reinject(skb);
		return NETDEV_TX_OK;
	}

	return NETDEV_TX_OK;
}

/*
 * imq_try_queue - 7.26 inlined into imq_hook 0x1009d0; GPL L285-333;
 * CONTRACT 2.4.3/2.4.4.
 *
 * On a hit: skb_dst_force, save okfn, orphan the skb (calls the old
 * destructor), save the inet6 parm, install imq_destructor, hold the device
 * and enqueue.  On enqueue failure the cb/destructor/dev ref are rolled
 * back and NF_ACCEPT lets the caller try the next type.
 *
 * Classification tables are global; the real target queue is the qdisc
 * captured inside the matching filter (res.qdisc).
 */
static inline unsigned int
imq_try_queue(struct sk_buff *skb,
	      int (*okfn)(struct net *, struct sock *, struct sk_buff *),
	      unsigned int type)
{
	struct ll_classify_result res = { 0 };
	struct net_device *imq = imq_devs[type][0];
	struct imq_priv *priv = netdev_priv(imq);

	if (type != IMQ_TYPE_TREE) {
		linear_lockless_classify(skb, priv->clstreeid,
					 &res);
		if (!res.classid)
			return NF_ACCEPT;
	} else {
		fw_lockless_classify(skb, NULL, &res);
		if (!res.classid)
			return NF_ACCEPT;
	}

	skb_dst_force(skb);
	skb->okfn = okfn;
	skb_orphan(skb);

	imq_save_cb(skb);
	skb->destructor = imq_destructor;
	dev_hold(skb->dev);

	if (!imq_enqueue(skb, imq, res.qdisc, res.classid)) {
		dev_put(skb->dev);
		skb->destructor = NULL;
		imq_restore_cb(skb);
		return NF_ACCEPT;
	}

	return NF_STOLEN;
}

/*
 * imq_hook - IMQ726:0x1009d0; GPL L336-405; CONTRACT 2.4.2/2.4.3.
 *
 * Fix up a missing skb->dev (vendor comment: occasional IPv6 ICMP replies
 * and af_packet), publish the hook direction through layer7seen, then run
 * the three type classifiers in order.  NF_STOLEN stops the chain;
 * NF_ACCEPT continues with the next type and finally lets netfilter
 * continue normally.
 */
static unsigned int imq_hook(void *priv, struct sk_buff *skb,
			     const struct nf_hook_state *st)
{
	unsigned int i, ret;

	if (!skb->dev) {
		struct dst_entry *dst = skb_dst(skb);

		if (dst && dst->dev) {
			skb->dev = dst->dev;
		} else {
			skb->dev = st->out;
			if (!skb->dev) {
				/* 7.26 BUG()s here; keep the GPL WARN and
				 * continue (WP12 hardening, see notes).
				 */
				printk("imq: eventually this will crash in af_packet\n");
				WARN_ON_ONCE(1);
			}
		}
	}

	/*
	 * Reuse layer7seen to pass the hook direction to cls_linear: true
	 * means "this packet comes from POST_ROUTING", so linear may
	 * evaluate the output interface (CONTRACT 2.4.7).
	 */
	skb->layer7seen = (st->hook == NF_INET_POST_ROUTING);

	local_bh_disable();
	for (i = 0; i < IMQ_TYPE_MAX; i++) {
		ret = imq_try_queue(skb, st->okfn, i);
		if (ret != NF_ACCEPT) {
			local_bh_enable();
			return ret;
		}
	}
	local_bh_enable();

	return NF_ACCEPT;
}

/*
 * imq_hook6 - IMQ726:0x100c88; GPL L407-417.
 * Locally generated IPv6 packets may have skb->protocol set too late; the
 * vendor forces it before entering the common hook.
 */
static unsigned int imq_hook6(void *priv, struct sk_buff *skb,
			      const struct nf_hook_state *st)
{
	skb->protocol = htons(ETH_P_IPV6);
	return imq_hook(priv, skb, st);
}

/*
 * Four hooks, priority 0x7ffffffe (KO726 .data 0xa0 bytes, .rela.data
 * 0x00/0x28 -> imq_hook, 0x50/0x78 -> imq_hook6; CONTRACT 2.4.2).
 * 6.18 struct nf_hook_ops has list/rcu/hook_ops_type prefixes, hence
 * designated initializers instead of the vendor .data image.
 */
static struct nf_hook_ops imq_hooks[4] = {
	{
		.hook		= imq_hook,
		.pf		= PF_INET,
		.hooknum	= NF_INET_LOCAL_IN,
		.priority	= NF_IP_PRI_IMQ,
	},
	{
		.hook		= imq_hook,
		.pf		= PF_INET,
		.hooknum	= NF_INET_POST_ROUTING,
		.priority	= NF_IP_PRI_IMQ,
	},
	{
		.hook		= imq_hook6,
		.pf		= PF_INET6,
		.hooknum	= NF_INET_LOCAL_IN,
		.priority	= NF_IP6_PRI_IMQ,
	},
	{
		.hook		= imq_hook6,
		.pf		= PF_INET6,
		.hooknum	= NF_INET_POST_ROUTING,
		.priority	= NF_IP6_PRI_IMQ,
	},
};

/*
 * imq_run_later_postrouting_hooks - 7.26 imq_reinject 0x100480 tail;
 * GPL L446-479; CONTRACT 2.4.7.
 *
 * The imq hook sits at priority 0x7ffffffe, just below the conntrack
 * confirm hooks (INT_MAX).  Because imq stops the nf_hook_slow walk with
 * NF_STOLEN, the later POST_ROUTING hooks must be run by hand before the
 * saved okfn.  6.18 has no public "resume after entry X" API, so this is
 * an independent helper using only nf_hook_entries fields and
 * nf_hook_entries_get_hook_ops(); no hard-coded offsets.
 *
 * 6.18 hardening over the vendor: rcu_read_lock() around the entries walk
 * and an e == NULL check.  Vendor path was deferrable (U7).  待证 P-11 / U7
 * (first smoke image: IPv4 POST_ROUTING must still see conntrack confirm).
 */
static bool imq_run_later_postrouting_hooks(struct sk_buff *skb)
{
	const struct nf_hook_entries *e;
	struct nf_hook_ops **ops;
	unsigned int i = 0, n;
	int ret;

	rcu_read_lock();

	e = rcu_dereference(init_net.nf.hooks_ipv4[NF_INET_POST_ROUTING]);
	if (!e) {
		rcu_read_unlock();
		return true;
	}

	n = e->num_hook_entries;
	ops = nf_hook_entries_get_hook_ops(e);

	/* Find our own POST_ROUTING entry (imq_hooks[1]), resume after it. */
	for (; i < n && ops[i] != &imq_hooks[1]; i++)
		;

	for (i++; i < n; i++) {
		struct nf_hook_state st = {
			.in	= NULL,
			.out	= skb->dev,
			.okfn	= skb->okfn,
		};

		/*
		 * Vendor fidelity: 7.26 passes the nf_hook_ops pointer itself
		 * as the hook priv, not ops[i]->priv.  6.18 nf_hook_slow would
		 * pass reg->priv (nf_hook_entry_hookfn), so this deliberately
		 * copies the vendor call shape.  The only later POST_ROUTING
		 * hook is the IPv4 conntrack confirm at INT_MAX, which ignores
		 * its priv argument (P-11 smoke check).
		 */
		ret = ops[i]->hook(ops[i], skb, &st);
		if (ret == NF_DROP) {
			rcu_read_unlock();
			kfree_skb(skb);
			return false;
		}
		if (ret != NF_ACCEPT) {
			/* 7.26 BUG()s; degrade to WARN + drop (K12). */
			rcu_read_unlock();
			WARN_ON_ONCE(1);
			kfree_skb(skb);
			return false;
		}
	}

	rcu_read_unlock();
	return true;
}

/*
 * imq_universal_client_hook - 7.26 0x100480 tail; CONTRACT 2.4.7.
 * Only IPv4 POST_ROUTING skbs (layer7seen) need the manual continuation;
 * everything else returns true and is handed straight to okfn.
 */
static bool imq_universal_client_hook(struct sk_buff *skb)
{
	if (skb->protocol != htons(ETH_P_IP) || !skb->layer7seen)
		return true;

	return imq_run_later_postrouting_hooks(skb);
}

/*
 * imq_reinject - IMQ726:0x100480; GPL L117-135; CONTRACT 2.4.7.
 *
 * Restore the cb and clear the destructor (7.26 does not restore an
 * "original destructor": skb_orphan consumed it on entry), then either run
 * the remaining POST_ROUTING hooks or call the saved okfn directly.
 *
 * The destructor check is a vendor invariant: an skb coming out of an imq
 * qdisc must still carry imq_destructor.  7.26 prints/skb_dump/BUGs;
 * STRICT_REINJECT restores that byte-for-byte, the default keeps a WARN
 * plus a safe restore so a production board does not panic (K2).
 */
static void imq_reinject(struct sk_buff *skb)
{
	if (skb->destructor == imq_destructor) {
		dev_put(skb->dev);
		imq_restore_cb(skb);
		skb->destructor = NULL;
	} else {
#ifdef CONFIG_ROS_IMQ_STRICT_REINJECT
		if (net_ratelimit())
			printk(KERN_WARNING "imq_reinject skb->destructor:%pS\n",
			       skb->destructor);
		skb_dump(KERN_WARNING "imq_reinject", skb, false);
		BUG();
#else
		WARN_ON_ONCE(1);
		imq_restore_cb(skb);
		skb->destructor = NULL;
#endif
	}

	if (!imq_universal_client_hook(skb))
		return;

	skb->okfn(&init_net, NULL, skb);
}

/*
 * imq_open - IMQ726:0x1006e0; GPL L481-490; CONTRACT 2.4.2.
 * The first open registers all four hooks; later opens only count.
 * enable_hooks=0 skips registration so the WP11 model stays available.
 */
static int imq_open(struct net_device *dev)
{
	if (enable_hooks) {
		if (!open_devs) {
			if (nf_register_net_hooks(&init_net, imq_hooks,
						  ARRAY_SIZE(imq_hooks)))
				return -EINVAL;
			pr_info("imq: netfilter redirect hooks registered (4)\n");
		}
		open_devs++;
	}

	netif_start_queue(dev);
	return 0;
}

/*
 * imq_close - IMQ726:0x100660 + 0x1006bc; GPL L492-499; CONTRACT 2.4.2.
 * The last close unregisters the hooks.
 */
static int imq_close(struct net_device *dev)
{
	netif_stop_queue(dev);

	if (enable_hooks && open_devs && --open_devs == 0) {
		nf_unregister_net_hooks(&init_net, imq_hooks,
					ARRAY_SIZE(imq_hooks));
		pr_info("imq: netfilter redirect hooks unregistered\n");
	}

	return 0;
}

static const struct net_device_ops imq_netdev_ops = {
	.ndo_open	= imq_open,
	.ndo_stop	= imq_close,
	.ndo_start_xmit	= imq_xmit,
};

/*
 * imq_setup - IMQ726:imq_setup 0x1003a0; GPL L507-519; CONTRACT 2.4.1.
 *
 * 7.26 stores the same mask 0x7ffff1869 into four feature fields
 * (5.6 patched layout +0xc8 features, +0xd0 hw_features, +0xe0
 * vlan_features, +0xe8 hw_enc_features; wanted_features at +0xd8 is not
 * touched).  The mask is SG | HW_CSUM | HIGHDMA | FRAGLIST | GSO | LLTX |
 * all SKB_GSO_* bits 16..34; 6.18 deleted LLTX (bit 12), so the equal
 * symbol set below is used and the deviation is recorded (P-10/D7).
 * NETIF_F_GSO_ACCECN (new 6.18 bit 35) is not in the 7.26 mask.
 */
static void imq_setup(struct net_device *dev)
{
	netdev_features_t features;

	dev->type = ARPHRD_VOID;
	dev->mtu = 16000;
	dev->flags = IFF_NOARP;
	dev->tx_queue_len = 0;

	features = NETIF_F_SG | NETIF_F_HW_CSUM | NETIF_F_HIGHDMA |
		   NETIF_F_FRAGLIST | NETIF_F_GSO |
		   NETIF_F_TSO | NETIF_F_GSO_ROBUST | NETIF_F_TSO_ECN |
		   NETIF_F_TSO_MANGLEID | NETIF_F_TSO6 | NETIF_F_FSO |
		   NETIF_F_GSO_GRE | NETIF_F_GSO_GRE_CSUM |
		   NETIF_F_GSO_IPXIP4 | NETIF_F_GSO_IPXIP6 |
		   NETIF_F_GSO_UDP_TUNNEL | NETIF_F_GSO_UDP_TUNNEL_CSUM |
		   NETIF_F_GSO_PARTIAL | NETIF_F_GSO_TUNNEL_REMCSUM |
		   NETIF_F_GSO_SCTP | NETIF_F_GSO_ESP |
		   NETIF_F_GSO_UDP | NETIF_F_GSO_UDP_L4 |
		   NETIF_F_GSO_FRAGLIST;
	dev->features = features;
	dev->hw_features = features;
	dev->vlan_features = features;
	dev->hw_enc_features = features;

	dev->priv_flags &= ~(IFF_XMIT_DST_RELEASE |
			     IFF_XMIT_DST_RELEASE_PERM);
	dev->priv_flags |= IFF_NO_QUEUE;
}

/*
 * imq_init_dev - IMQ726:init_module 0x100f60 (init_dev inline);
 * GPL L521-549; CONTRACT 2.3.4/2.4.1.
 *
 * Device numbering is global type*n + num; the private type/num/clstreeid
 * live in netdev_priv.  type 0 does not write clstreeid (allocated priv is
 * zero); type 1 = CLS_IN_OUT (0), type 2 = CLS_TOTAL (1).
 */
static int __init imq_init_dev(unsigned int type, unsigned int num)
{
	struct net_device *dev;
	struct imq_priv *priv;

	dev = alloc_netdev_mqs(sizeof(struct imq_priv), "imq%d",
			       NET_NAME_UNKNOWN, imq_setup, 1, 1);
	if (!dev)
		return -ENOMEM;

	priv = netdev_priv(dev);
	priv->type = type;
	priv->num = num;
	if (type == IMQ_TYPE_SIMPLE_IN_OUT)
		priv->clstreeid = CLS_IN_OUT;
	else if (type == IMQ_TYPE_SIMPLE_TOTAL)
		priv->clstreeid = CLS_TOTAL;

	dev->netdev_ops = &imq_netdev_ops;
	dev->needs_free_netdev = true;

	if (register_netdevice(dev) < 0) {
		free_netdev(dev);
		return -EINVAL;
	}

	imq_devs[type][num] = dev;
	return 0;
}

/*
 * imq_cleanup_devs - IMQ726:imq_cleanup_devs 0x100400; GPL L551-570.
 * 7.26 uses the batched unregister_netdevice_queue(dev, NULL).
 */
static void imq_cleanup_devs(void)
{
	unsigned int i, j;

	rtnl_lock();
	for (i = 0; i < IMQ_TYPE_MAX; i++) {
		if (!imq_devs[i])
			continue;
		for (j = 0; j < imq_dev_count; j++) {
			if (imq_devs[i][j])
				unregister_netdevice_queue(imq_devs[i][j],
							   NULL);
		}
		kfree(imq_devs[i]);
		imq_devs[i] = NULL;
	}
	rtnl_unlock();
}

/*
 * imq_init_module - IMQ726:init_module 0x100f60; GPL L631-673;
 * CONTRACT 2.3.3/2.3.4.
 *
 * n = num_online_cpus(); if (n > 1 && n < 8) n = 8; 3 x n devices, all of
 * type 0 first, then type 1 and type 2.  EN7581 (4 CPUs) -> n = 8 -> 24
 * devices, matching the WP11 baseline and the official net binary.
 */
static int __init imq_init_module(void)
{
	unsigned int i, j;
	int err = -EINVAL;

	BUILD_BUG_ON(sizeof(struct imq_skb_cb) >
		     sizeof_field(struct sk_buff, cb));

	rtnl_lock();

	imq_dev_count = num_online_cpus();
	if (imq_dev_count > 1 && imq_dev_count < 8)
		imq_dev_count = 8;

	for (i = 0; i < IMQ_TYPE_MAX; i++) {
		imq_devs[i] = kcalloc(imq_dev_count, sizeof(*imq_devs[i]),
				      GFP_KERNEL);
		if (!imq_devs[i])
			goto err_unlock;

		for (j = 0; j < imq_dev_count; j++) {
			if (imq_init_dev(i, j))
				goto err_unlock;
		}
	}

	rtnl_unlock();

	/*
	 * WP11 ADAPT (D13): RouterOS moduler's startup pass unloads modules
	 * it did not load itself.  The official imq is a permanent facility,
	 * so hold a self reference; delete_module then fails with -EBUSY.
	 */
	try_module_get(THIS_MODULE);

	pr_info("imq: %u devices imq0..imq%u, hooks=%s, self-retained\n",
		imq_dev_count * IMQ_TYPE_MAX,
		imq_dev_count * IMQ_TYPE_MAX - 1,
		enable_hooks ? "on" : "off");
	return 0;

err_unlock:
	rtnl_unlock();
	imq_cleanup_devs();
	return err;
}

/* IMQ726:cleanup_module 0x101100; GPL L675-681. */
static void __exit imq_exit_module(void)
{
	printk("imq: exit module\n");
	imq_cleanup_devs();
}

module_init(imq_init_module);
module_exit(imq_exit_module);

MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("RouterOS 7.26 imq redirect driver for Linux 6.18.60 (WP12)");
MODULE_AUTHOR("XG-040G-MD fwdfast reconstruction");
