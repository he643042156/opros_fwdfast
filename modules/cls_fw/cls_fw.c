// SPDX-License-Identifier: GPL-2.0-or-later
/*
 * net/sched/cls_fw.c	Classifier mapping ipchains' fwmark to traffic class.
 *
 * Authors:	Alexey Kuznetsov, <kuznet@ms2.inr.ac.ru>
 *
 * Changes:
 * Karlis Peisenieks <karlis@mt.lv> : 990415 : fw_walk off by one
 * Karlis Peisenieks <karlis@mt.lv> : 990415 : fw_delete killed all the filter (and kernel).
 * Alex <alex@pilotsoft.com> : 2004xxyy: Added Action extension
 */

#include <linux/module.h>
#include <linux/slab.h>
#include <linux/types.h>
#include <linux/kernel.h>
#include <linux/string.h>
#include <linux/errno.h>
#include <linux/ros_fastpath.h>
#include <linux/skbuff.h>
#include <net/netlink.h>
#include <net/act_api.h>
#include <net/pkt_cls.h>
#include <net/sch_generic.h>
#include <net/tc_wrapper.h>

/* RouterOS uses 512 buckets (vendor .bss fw_head is 0x1010 bytes). */
#define HTSIZE 512

/*
 * <linux/ros_fastpath.h> provides the canonical dev_lockless_classify_t
 * (16-byte ll_classify_result: classid + captured qdisc).  The header
 * deliberately does not declare the dev_lockless_classify object because
 * the frozen baseline source redeclares it with the vendor u64*
 * prototype; this patched source uses the canonical type, so declare the
 * object here.  imq.ko calls the exported fw_lockless_classify with the
 * same 16-byte result slot.
 */
extern dev_lockless_classify_t dev_lockless_classify;


/*
 * The rcu_head is kept first: 6.18's kfree_rcu() rejects offsets >= 4096,
 * which a 512-bucket table would otherwise hit.  RouterOS used a 5.6 kernel
 * without that check.
 *
 * ht[] sits at +0x10 so the vendor prefix matches the 7.26 .bss object
 * (rcu 0x10 + ht[512] x 8 = 0x1010; CONTRACT 2.5.2 and cross-check 4-a:
 * DAT_001008e0).  mask is a 6.18-only tail for the upstream TCA_FW_MASK
 * path; 7.26 userspace neither sends nor sees it.
 */
struct fw_head {
	struct rcu_head		rcu;		/* +0x00 */
	struct fw_filter __rcu	*ht[HTSIZE];	/* +0x10 */
	u32			mask;		/* 6.18 tail */
};
static_assert(offsetof(struct fw_head, ht) == 0x10);

/*
 * 7.26 filter layout (CF726:fw_change 0x100730 writes id at +0x10, classid
 * at +0x18 and the qdisc at +0x20; fw_lockless_classify 0x100398 reads the
 * same offsets; CONTRACT 2.5.2):
 *
 *   +0x00 next  +0x08 pprev  +0x10 id  +0x18 classid  +0x20 qdisc
 *
 * The hole fields keep the vendor byte offsets.  pprev is the vendor O(1)
 * unlink slot; this change set keeps the existing list walk, so it is
 * preserved for layout only.  The 6.18-only tail (tcf_result / ifindex /
 * exts / tp / rcu_work) serves the normal tc filter path and takes the
 * place of the vendor rcu_head at +0x28.  All accesses use field names.
 */
struct fw_filter {
	struct fw_filter __rcu	*next;		/* +0x00 */
	struct fw_filter __rcu	**pprev;	/* +0x08: 7.26 unlink slot */
	u32			id;		/* +0x10 = tcm_handle */
	u32			__hole0;	/* +0x14: 7.26 layout hole */
	u32			classid;	/* +0x18 = TCA_FW_CLASSID */
	u32			__hole1;	/* +0x1c: 7.26 layout hole */
	struct Qdisc __rcu	*qdisc;		/* +0x20 = tcf_block_q() */
	/* 6.18-only tail, not part of the 7.26 object */
	struct tcf_result	res;
	int			ifindex;
	struct tcf_exts		exts;
	struct tcf_proto	*tp;
	struct rcu_work		rwork;
};
static_assert(offsetof(struct fw_filter, id) == 0x10);
static_assert(offsetof(struct fw_filter, classid) == 0x18);
static_assert(offsetof(struct fw_filter, qdisc) == 0x20);

/*
 * 7.26 global default head: cls_fw.ko .bss[0], Ghidra DAT_001008e0, size
 * 0x1010 (CONTRACT 2.5.2.1 / cross-check 4-a).  imq qdiscs point tp->root
 * here and fw_lockless_classify(skb, NULL, res) falls back to it.
 */
static struct fw_head fw_default_head;

/*
 * 7.26 fw_hash (CF726:0x100310; vendor cls_fw.ko .text+0x0):
 *
 *	lsr	w1, w0, #9
 *	and	w2, w0, #0x1ff
 *	eor	w1, w1, w0, lsr #18
 *	eor	w0, w2, w0, lsr #27
 *	and	w1, w1, #0x1ff
 *	eor	w0, w1, w0
 *
 * The live value is
 *	((((handle >> 9) & 0x7fffff) ^ (handle >> 18)) & 0x1ff) ^
 *	(handle & 0x1ff) ^ (handle >> 27).
 * The `& 0x7fffff` is a no-op for a u32, and every surviving term only
 * contributes to bits 0..8 (handle >> 27 is at most 0x1f), so this is
 * bit-identical to the XOR fold below for every u32 (verified
 * exhaustively on all 2^32 inputs).  The previous upstream hash
 * (`x ^= x >> 16; x ^= x >> 8; x % 512`) assigns 3840 of the 4096
 * 12-bit RouterOS keys to a different bucket; install (fw_change),
 * lookup (fw_classify/fw_lockless_classify/fw_get) and delete
 * (fw_delete) all use this function, so it must match 7.26.
 */
static u32 fw_hash(u32 handle)
{
	return (handle ^ (handle >> 9) ^ (handle >> 18) ^ (handle >> 27)) &
	       (HTSIZE - 1);
}
static_assert(HTSIZE == 512);

TC_INDIRECT_SCOPE int fw_classify(struct sk_buff *skb,
				  const struct tcf_proto *tp,
				  struct tcf_result *res)
{
	struct fw_head *head = rcu_dereference_bh(tp->root);
	struct fw_filter *f;
	int r;
	/*
	 * RouterOS stores the classifier key in skb->mark bits 23:12
	 * (vendor fw_classify: mark >> 0xc & 0xfff).
	 */
	u32 id = (skb->mark >> 12) & 0xfff;

	if (head != NULL) {
		for (f = rcu_dereference_bh(head->ht[fw_hash(id)]); f;
		     f = rcu_dereference_bh(f->next)) {
			if (f->id == id) {
				*res = f->res;
				if (!tcf_match_indev(skb, f->ifindex))
					continue;
				r = tcf_exts_exec(skb, &f->exts, res);
				if (r < 0)
					continue;

				return r;
			}
		}
	} else {
		struct Qdisc *q;

		/* Old method: classify the packet using its skb mark. */
		if (tcf_block_shared(tp->chain->block))
			return -1;

		q = tcf_block_q(tp->chain->block);
		if (id && (TC_H_MAJ(id) == 0 ||
			   !(TC_H_MAJ(id ^ q->handle)))) {
			res->classid = id;
			res->class = 0;
			return 0;
		}
	}

	return -1;
}

/*
 * fw_lockless_classify - vendor 0x100398 (CONTRACT 2.5.1 / 2.5.2).
 *
 * Called from the qdisc lockless fast path (arg = q->lockless_classify_arg)
 * and directly by imq with arg == NULL.  The result is the vendor 16-byte
 * ll_classify_result: classid from filter+0x18, qdisc captured by fw_change
 * from filter+0x20.  It must never return the locked path's res.class.
 *
 * Exported non-GPL exactly as the single 7.26 __ksymtab entry
 * (__kstrtabns_fw_lockless_classify is empty); imq.ko has an undefined
 * reference to this symbol.
 *
 * The dereferences are plain rcu_dereference(), not _bh: imq calls this
 * from a netfilter hook under rcu_read_lock(), where BH need not be held.
 */
void fw_lockless_classify(struct sk_buff *skb, void *arg,
			  struct ll_classify_result *res)
{
	struct fw_head *head = arg ? arg : &fw_default_head;
	struct fw_filter *f;
	u32 id = (skb->mark >> 12) & 0xfff;

	for (f = rcu_dereference(head->ht[fw_hash(id)]); f;
	     f = rcu_dereference(f->next)) {
		if (f->id == id) {
			/*
			 * CF726:0x100398: res[0] = f[3] (classid at
			 * filter+0x18), res[1] = f[4] (qdisc at
			 * filter+0x20).  A zero classid means "miss"; the
			 * pad word is left as the caller zeroed it.
			 */
			res->classid = READ_ONCE(f->classid);
			res->qdisc = rcu_dereference(f->qdisc);
			return;
		}
	}
}
EXPORT_SYMBOL(fw_lockless_classify);

static void *fw_get(struct tcf_proto *tp, u32 handle)
{
	struct fw_head *head = rtnl_dereference(tp->root);
	struct fw_filter *f;

	if (head == NULL)
		return NULL;

	f = rtnl_dereference(head->ht[fw_hash(handle)]);
	for (; f; f = rtnl_dereference(f->next)) {
		if (f->id == handle)
			return f;
	}
	return NULL;
}

static int fw_init(struct tcf_proto *tp)
{
	/* We don't allocate fw_head here, because in the old method
	 * we don't need it at all.
	 */
	return 0;
}

/*
 * Publish / retract the filter head on the owning qdisc so the lockless
 * classification path can reach it without taking the qdisc lock.
 *
 * The vendor keeps this pointer in the qdisc (qdisc+0x100); the kernel
 * support patch adds the matching `lockless_classify_arg` field plus the
 * __dev_xmit_skb call site.  The linkage in 6.18 is
 * tcf_proto -> chain -> block -> q; a shared block has q == NULL and there
 * is nothing to publish to.
 *
 * Called under rtnl (fw_change/fw_destroy run there), so the qdisc cannot
 * disappear underneath us.
 *
 * The #ifdef keeps this module buildable against an unpatched kernel: with
 * the field absent there is simply no lockless path to feed, and the module
 * still provides all normal (locked) classification.  This matters because
 * cls_fw is one of the modules that must stay at rc=0 independently of the
 * kernel rebuild schedule.
 */
#ifdef ROS_FASTPATH_QDISC_ARG
static void fw_publish_arg(struct tcf_proto *tp, struct fw_head *head)
{
	struct tcf_block *block = tp->chain ? tp->chain->block : NULL;
	struct Qdisc *q = block ? block->q : NULL;

	if (q)
		rcu_assign_pointer(q->lockless_classify_arg, head);
}

static void fw_retract_arg(struct tcf_proto *tp, struct fw_head *head)
{
	struct tcf_block *block = tp->chain ? tp->chain->block : NULL;
	struct Qdisc *q = block ? block->q : NULL;

	if (q && rcu_access_pointer(q->lockless_classify_arg) == head)
		RCU_INIT_POINTER(q->lockless_classify_arg, NULL);
}
#else
/*
 * Kernel built without the qdisc lockless-classify extension: there is no
 * field to publish into, and no call site that would read it.  Normal
 * (locked) classification is unaffected.
 */
static void fw_publish_arg(struct tcf_proto *tp, struct fw_head *head) { }
static void fw_retract_arg(struct tcf_proto *tp, struct fw_head *head) { }
#endif

static void __fw_delete_filter(struct fw_filter *f)
{
	tcf_exts_destroy(&f->exts);
	tcf_exts_put_net(&f->exts);
	kfree(f);
}

static void fw_delete_filter_work(struct work_struct *work)
{
	struct fw_filter *f = container_of(to_rcu_work(work),
					   struct fw_filter,
					   rwork);
	rtnl_lock();
	__fw_delete_filter(f);
	rtnl_unlock();
}

static void fw_destroy(struct tcf_proto *tp, bool rtnl_held,
		       struct netlink_ext_ack *extack)
{
	struct fw_head *head = rtnl_dereference(tp->root);
	struct fw_filter *f;
	int h;

	if (head == NULL)
		return;

	/*
	 * 7.26 keeps the imq global table for the module lifetime: return
	 * without freeing it and without retracting the published arg
	 * (CF726:fw_destroy 0x10066c; CONTRACT 2.5.2.1 / 4-a).  Only a
	 * private, non-imq head is released here.
	 */
	if (head == &fw_default_head)
		return;

	/* stop the lockless egress path from reaching the freed head */
	fw_retract_arg(tp, head);

	for (h = 0; h < HTSIZE; h++) {
		while ((f = rtnl_dereference(head->ht[h])) != NULL) {
			RCU_INIT_POINTER(head->ht[h],
					 rtnl_dereference(f->next));
			/*
			 * 7.26 destroy order (CF726:0x10066c): clear
			 * classid, dsb st, then clear qdisc, so a lockless
			 * reader that already owns f sees a miss instead of
			 * a qdisc that is about to disappear.
			 */
			WRITE_ONCE(f->classid, 0);
			smp_wmb();
			RCU_INIT_POINTER(f->qdisc, NULL);
			tcf_unbind_filter(tp, &f->res);
			if (tcf_exts_get_net(&f->exts))
				tcf_queue_work(&f->rwork, fw_delete_filter_work);
			else
				__fw_delete_filter(f);
		}
	}
	kfree_rcu(head, rcu);
}

static int fw_delete(struct tcf_proto *tp, void *arg, bool *last,
		     bool rtnl_held, struct netlink_ext_ack *extack)
{
	struct fw_head *head = rtnl_dereference(tp->root);
	struct fw_filter *f = arg;
	struct fw_filter __rcu **fp;
	struct fw_filter *pfp;
	int ret = -EINVAL;
	int h;

	if (head == NULL || f == NULL)
		goto out;

	fp = &head->ht[fw_hash(f->id)];

	for (pfp = rtnl_dereference(*fp); pfp;
	     fp = &pfp->next, pfp = rtnl_dereference(*fp)) {
		if (pfp == f) {
			RCU_INIT_POINTER(*fp, rtnl_dereference(f->next));
			/*
			 * 7.26 delete clears classid before qdisc
			 * (CF726:0x1004f0: classid=0, dsb st, qdisc=NULL)
			 * and does not retract q->lockless_classify_arg.
			 */
			WRITE_ONCE(f->classid, 0);
			smp_wmb();
			RCU_INIT_POINTER(f->qdisc, NULL);
			tcf_unbind_filter(tp, &f->res);
			tcf_exts_get_net(&f->exts);
			tcf_queue_work(&f->rwork, fw_delete_filter_work);
			ret = 0;
			break;
		}
	}

	*last = true;
	for (h = 0; h < HTSIZE; h++) {
		if (rcu_access_pointer(head->ht[h])) {
			*last = false;
			break;
		}
	}

out:
	return ret;
}

static const struct nla_policy fw_policy[TCA_FW_MAX + 1] = {
	[TCA_FW_CLASSID]	= { .type = NLA_U32 },
	[TCA_FW_INDEV]		= { .type = NLA_STRING, .len = IFNAMSIZ },
	[TCA_FW_MASK]		= { .type = NLA_U32 },
};

static int fw_set_parms(struct net *net, struct tcf_proto *tp,
			struct fw_filter *f, struct nlattr **tb,
			struct nlattr **tca, unsigned long base, u32 flags,
			struct netlink_ext_ack *extack)
{
	struct fw_head *head = rtnl_dereference(tp->root);
	u32 mask;
	int err;

	err = tcf_exts_validate(net, tp, tb, tca[TCA_RATE], &f->exts, flags,
				extack);
	if (err < 0)
		return err;

	if (tb[TCA_FW_INDEV]) {
		int ret;
		ret = tcf_change_indev(net, tb[TCA_FW_INDEV], extack);
		if (ret < 0)
			return ret;
		f->ifindex = ret;
	}

	err = -EINVAL;
	if (tb[TCA_FW_MASK]) {
		mask = nla_get_u32(tb[TCA_FW_MASK]);
		if (mask != head->mask)
			return err;
	} else if (head->mask != 0xFFFFFFFF)
		return err;

	if (tb[TCA_FW_CLASSID]) {
		/*
		 * 7.26 stores classid at filter+0x18 from TCA_FW_CLASSID
		 * (CF726:fw_change 0x100730).  Mirror it into tcf_result
		 * for the locked/ordinary tc path.
		 */
		f->classid = nla_get_u32(tb[TCA_FW_CLASSID]);
		f->res.classid = f->classid;
		tcf_bind_filter(tp, &f->res, base);
	}

	return 0;
}

static int fw_change(struct net *net, struct sk_buff *in_skb,
		     struct tcf_proto *tp, unsigned long base,
		     u32 handle, struct nlattr **tca, void **arg,
		     u32 flags, struct netlink_ext_ack *extack)
{
	struct fw_head *head = rtnl_dereference(tp->root);
	struct fw_filter *f = *arg;
	struct nlattr *opt = tca[TCA_OPTIONS];
	struct nlattr *tb[TCA_FW_MAX + 1];
	struct Qdisc *q;
	int err;

	/*
	 * CF726:fw_change 0x100730 (.text+0x0..0x1c): tca[TCA_OPTIONS] is
	 * loaded and NULL is rejected with -EINVAL; the 5.6 upstream "old
	 * method" success path does not exist in the official binary.
	 * RouterOS net always sends TCA_OPTIONS/TCA_FW_CLASSID (nova net
	 * RTM_NEWTFILTER 0x934dc/0x978dc), so this only changes the result
	 * of classid-less third-party tc requests to match 7.26.
	 */
	if (!opt)
		return -EINVAL;

	err = nla_parse_nested_deprecated(tb, TCA_FW_MAX, opt, fw_policy,
					  NULL);
	if (err < 0)
		return err;

	if (f) {
		struct fw_filter *pfp, *fnew;
		struct fw_filter __rcu **fp;

		if (f->id != handle && handle)
			return -EINVAL;

		fnew = kzalloc(sizeof(struct fw_filter), GFP_KERNEL_ACCOUNT);
		if (!fnew)
			return -ENOBUFS;

		fnew->id = f->id;
		fnew->classid = f->classid;
		rcu_assign_pointer(fnew->qdisc,
				   tcf_block_q(tp->chain->block));
		fnew->ifindex = f->ifindex;
		fnew->tp = f->tp;

		err = tcf_exts_init(&fnew->exts, net, TCA_FW_ACT,
				    TCA_FW_POLICE);
		if (err < 0) {
			kfree(fnew);
			return err;
		}

		err = fw_set_parms(net, tp, fnew, tb, tca, base, flags, extack);
		if (err < 0) {
			tcf_exts_destroy(&fnew->exts);
			kfree(fnew);
			return err;
		}

		fp = &head->ht[fw_hash(fnew->id)];
		for (pfp = rtnl_dereference(*fp); pfp;
		     fp = &pfp->next, pfp = rtnl_dereference(*fp))
			if (pfp == f)
				break;

		RCU_INIT_POINTER(fnew->next, rtnl_dereference(pfp->next));
		rcu_assign_pointer(*fp, fnew);
		tcf_unbind_filter(tp, &f->res);
		tcf_exts_get_net(&f->exts);
		tcf_queue_work(&f->rwork, fw_delete_filter_work);

		*arg = fnew;
		return err;
	}

	/*
	 * CF726:fw_change 0x100730: `str w24, [x19, #0x10]` stores the raw
	 * tcm_handle in f->id (.text+0x4c0, before the qdisc/head work);
	 * there is no `if (!handle) handle = TCA_FW_CLASSID`.  The classid
	 * is only copied to f->classid at +0x18 (`ldr w0,[x0,#4];
	 * str w0,[x19,#0x18]`, .text+0x4c4..0x4c8), and tb[TCA_FW_CLASSID]
	 * must be present (`ldr x0,[sp,#72]; cbz -> -EINVAL`,
	 * .text+0x494).  Handle 0 stays a legal key, exactly as on 7.26.
	 */
	if (!tb[TCA_FW_CLASSID])
		return -EINVAL;

	/*
	 * The 7.26 filter captures the owning qdisc at change time
	 * (filter+0x20 = tcf_block_q(block); CF726:0x100730) and hands
	 * it to imq through the lockless result.  Keep it in a local so
	 * the imq name check below and the filter write use one qdisc.
	 */
	q = tcf_block_q(tp->chain->block);

	if (!head) {
		/*
		 * imq special case (CF726:0x100730: strncmp(dev->name,
		 * "imq", 3) -> &DAT_001008e0; CONTRACT 2.5.2.1 / 4-a):
		 * every imq type-0 qdisc shares the one global table that
		 * fw_lockless_classify(skb, NULL, res) looks up.  All other
		 * devices get a private head.
		 *
		 * q == NULL only on a shared block (tcf_block_q warns and
		 * returns NULL); RouterOS never uses one and the vendor
		 * BUG_ONs there.  Keep a private head in that out-of-scope
		 * case; rejecting shared blocks is deferred (DESIGN C3a #8).
		 * 待证 P-25: board tc -s filter confirms the official net
		 * lands on an imq qdisc and exercises this branch.
		 */
		if (q && !strncmp(qdisc_dev(q)->name, "imq", 3)) {
			head = &fw_default_head;
		} else {
			u32 mask = 0xFFFFFFFF;

			if (tb[TCA_FW_MASK])
				mask = nla_get_u32(tb[TCA_FW_MASK]);

			head = kzalloc(sizeof(*head), GFP_KERNEL);
			if (!head)
				return -ENOBUFS;
			head->mask = mask;
		}

		rcu_assign_pointer(tp->root, head);
	}

	/*
	 * 7.26 publishes on every change, not only when it allocates the
	 * head (CF726:0x100730: `*(q + 0x100) = head`).  An imq qdisc also
	 * gets the global pointer; only non-imq devices consume the arg on
	 * the egress fast path, and fw_destroy retracts it only for a
	 * private head.
	 */
	fw_publish_arg(tp, head);

	f = kzalloc(sizeof(struct fw_filter), GFP_KERNEL_ACCOUNT);
	if (f == NULL)
		return -ENOBUFS;

	err = tcf_exts_init(&f->exts, net, TCA_FW_ACT, TCA_FW_POLICE);
	if (err < 0)
		goto errout;
	f->id = handle;
	rcu_assign_pointer(f->qdisc, q);
	f->tp = tp;

	err = fw_set_parms(net, tp, f, tb, tca, base, flags, extack);
	if (err < 0)
		goto errout;

	RCU_INIT_POINTER(f->next, head->ht[fw_hash(handle)]);
	rcu_assign_pointer(head->ht[fw_hash(handle)], f);

	*arg = f;
	return 0;

errout:
	tcf_exts_destroy(&f->exts);
	kfree(f);
	return err;
}

/*
 * CF726:fw_walk 0x10044c: the vendor walks only head->ht[0..0x1ff] and
 * calls arg->fn(tp, f, arg) for real bucket entries (the disassembly at
 * .text+0x184..0x1d8 dereferences x1 = ht[h] and skips NULL); it never
 * emits a synthetic f == NULL "root" node.  The `FILTER handle=0
 * kind=fw` line in a netlink dump is cls_api's tcf_proto node
 * (tcf_chain_dump -> tcf_fill_node(fh = NULL)), not a filter and not
 * produced here.  Keep this walk free of a root call.
 */
static void fw_walk(struct tcf_proto *tp, struct tcf_walker *arg,
		    bool rtnl_held)
{
	struct fw_head *head = rtnl_dereference(tp->root);
	int h;

	if (head == NULL)
		arg->stop = 1;

	if (arg->stop)
		return;

	for (h = 0; h < HTSIZE; h++) {
		struct fw_filter *f;

		for (f = rtnl_dereference(head->ht[h]); f;
		     f = rtnl_dereference(f->next)) {
			if (!tc_cls_stats_dump(tp, arg, f))
				return;
		}
	}
}

static int fw_dump(struct net *net, struct tcf_proto *tp, void *fh,
		   struct sk_buff *skb, struct tcmsg *t, bool rtnl_held)
{
	struct fw_head *head = rtnl_dereference(tp->root);
	struct fw_filter *f = fh;
	struct nlattr *nest;

	/*
	 * CF726:fw_dump 0x100588: fh == NULL returns skb->len immediately
	 * and does not touch tcm_handle or emit TCA_OPTIONS (`.text+0x278:
	 * cbnz x2; ldr w0,[x3,#0x78]; ret`), same as upstream.  For the
	 * fh == NULL tp node tcf_fill_node() skips ->dump entirely, so no
	 * dummy handle=0 filter can originate here either.
	 */
	if (f == NULL)
		return skb->len;

	t->tcm_handle = f->id;

	if (!f->res.classid && !tcf_exts_has_actions(&f->exts))
		return skb->len;

	nest = nla_nest_start_noflag(skb, TCA_OPTIONS);
	if (nest == NULL)
		goto nla_put_failure;

	if (f->res.classid &&
	    nla_put_u32(skb, TCA_FW_CLASSID, f->res.classid))
		goto nla_put_failure;
	if (f->ifindex) {
		struct net_device *dev;
		dev = __dev_get_by_index(net, f->ifindex);
		if (dev && nla_put_string(skb, TCA_FW_INDEV, dev->name))
			goto nla_put_failure;
	}
	if (head->mask != 0xFFFFFFFF &&
	    nla_put_u32(skb, TCA_FW_MASK, head->mask))
		goto nla_put_failure;

	if (tcf_exts_dump(skb, &f->exts) < 0)
		goto nla_put_failure;

	nla_nest_end(skb, nest);

	if (tcf_exts_dump_stats(skb, &f->exts) < 0)
		goto nla_put_failure;

	return skb->len;

nla_put_failure:
	nla_nest_cancel(skb, nest);
	return -1;
}

static void fw_bind_class(void *fh, u32 classid, unsigned long cl, void *q,
			  unsigned long base)
{
	struct fw_filter *f = fh;

	tc_cls_bind_class(classid, cl, q, &f->res, base);
}

static struct tcf_proto_ops cls_fw_ops __read_mostly = {
	.kind		=	"fw",
	.classify	=	fw_classify,
	.init		=	fw_init,
	.destroy	=	fw_destroy,
	.get		=	fw_get,
	.change		=	fw_change,
	.delete		=	fw_delete,
	.walk		=	fw_walk,
	.dump		=	fw_dump,
	.bind_class	=	fw_bind_class,
	.owner		=	THIS_MODULE,
};
MODULE_ALIAS_NET_CLS("fw");

static int __init init_fw(void)
{
	int err;

	/*
	 * 6.18-only tail on the 7.26 global head: vendor policy only accepts
	 * TCA_FW_CLASSID (KO726 .rodata array[1] = NLA_U32, array[2..5] = 0),
	 * but this port keeps the upstream mask check.  A zero mask would
	 * make fw_set_parms() reject the classid-only filters RouterOS net
	 * installs on imq qdiscs, so make the global head permissive.
	 */
	fw_default_head.mask = 0xFFFFFFFF;

	/* Vendor init_module: install the lockless classification hook. */
	WRITE_ONCE(dev_lockless_classify, fw_lockless_classify);
	err = register_tcf_proto_ops(&cls_fw_ops);
	if (err)
		WRITE_ONCE(dev_lockless_classify, NULL);
	return err;
}

static void __exit exit_fw(void)
{
	unregister_tcf_proto_ops(&cls_fw_ops);
	if (READ_ONCE(dev_lockless_classify) == fw_lockless_classify)
		WRITE_ONCE(dev_lockless_classify, NULL);
}

module_init(init_fw)
module_exit(exit_fw)
MODULE_DESCRIPTION("SKB mark based TC classifier");
MODULE_LICENSE("GPL");
