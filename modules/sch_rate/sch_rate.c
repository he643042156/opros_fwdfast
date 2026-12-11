// SPDX-License-Identifier: GPL-2.0
/*
 * sch_rate.c - MikroTik-compatible "rate" classful qdisc for Linux 6.18.
 *
 * Reconstruction of the vendor sch_rate.ko shipped in RouterOS 7.26beta7
 * (built for the vendor 5.6.3 kernel; binary analysed at
 *  .../rootfs/lib/modules/5.6.3/net/sched/sch_rate.ko).
 *
 * The qdisc is a single-class token bucket in front of an internal pfifo
 * child.  Qdisc creation carries the rate as the raw first word of
 * TCA_OPTIONS (vendor rate_init reads nla_len(opt)-4 > 3 then the first
 * payload word; rate_dump emits the same 4-byte raw TCA_OPTIONS payload).
 * tokens start at one second's worth of bytes and refill at the configured
 * rate; a child dequeue only happens while tokens are positive, otherwise a
 * 1-jiffy timer reschedules the qdisc (vendor rate_dequeue/rate_timer).
 *
 * User-visible behaviour reproduced from the vendor module:
 *  - id "rate", one implicit class whose classid is sch->handle;
 *  - TCA_OPTIONS raw u32 rate (bytes/second), initial tokens = rate;
 *  - child pfifo limit forced to >= 100;
 *  - dequeue refill: elapsed_ns <= 1999999999 ns ? tokens = min(tokens +
 *    elapsed_us * rate / 1000000, rate) : tokens = rate;
 *  - class dump: parent=TC_H_ROOT, handle=sch->handle, info=child->handle;
 *  - qdisc change is rejected with -EINVAL; class delete with -EBUSY.
 *
 * The vendor module was declared intree; its source is not present in the
 * GPL drop, so this file is a source reconstruction (not a copy).
 */
#include <linux/module.h>
#include <linux/skbuff.h>
#include <linux/rtnetlink.h>
#include <linux/timer.h>
#include <linux/ktime.h>
#include <net/sch_generic.h>
#include <net/pkt_sched.h>

#define RATE_MIN_CHILD_LIMIT	100
#define RATE_MAX_ELAPSED_NS	1999999999ULL	/* vendor 0x773593ff */
#define RATE_NS_PER_US		1000ULL
#define RATE_US_PER_SEC		1000000ULL

struct rate_sched {
	struct Qdisc	*qdisc;		/* internal pfifo child */
	u32		rate;		/* bytes per second */
	s32		tokens;		/* current bucket, signed like vendor */
	ktime_t		last;		/* last refill timestamp */
	struct timer_list timer;
};

static struct sk_buff *rate_peek(struct Qdisc *sch)
{
	struct rate_sched *q = qdisc_priv(sch);
	const struct Qdisc_ops *ops = q->qdisc->ops;

	if (ops->peek)
		return ops->peek(q->qdisc);
	return NULL;
}

static int rate_enqueue(struct sk_buff *skb, struct Qdisc *sch,
			struct sk_buff **to_free)
{
	struct rate_sched *q = qdisc_priv(sch);
	int ret;

	ret = qdisc_enqueue(skb, q->qdisc, to_free);
	if (ret) {
		qdisc_qstats_drop(sch);
		return NET_XMIT_DROP;
	}

	qdisc_bstats_update(sch, skb);
	return NET_XMIT_SUCCESS;
}

static struct sk_buff *rate_dequeue(struct Qdisc *sch)
{
	struct rate_sched *q = qdisc_priv(sch);
	struct sk_buff *skb;
	s32 tokens = q->tokens;

	if (tokens <= 0) {
		ktime_t now = ktime_get();
		u64 elapsed = ktime_to_ns(ktime_sub(now, q->last));

		q->last = now;
		if (elapsed <= RATE_MAX_ELAPSED_NS) {
			u64 add = div_u64(elapsed, RATE_NS_PER_US) *
				  (u64)(s32)q->rate;

			add = div_u64(add, RATE_US_PER_SEC);
			tokens = q->tokens + (s32)add;
			if (tokens > (s32)q->rate)
				tokens = (s32)q->rate;
		} else {
			/* vendor: a >2 s gap refills the bucket completely */
			tokens = (s32)q->rate;
		}
		q->tokens = tokens;
	}

	if (tokens <= 0) {
		mod_timer(&q->timer, jiffies + 1);
		return NULL;
	}

	skb = q->qdisc->dequeue(q->qdisc);
	if (!skb)
		return NULL;

	__netif_schedule(sch);
	q->tokens = tokens - skb->len;
	return skb;
}

static void rate_timer(struct timer_list *t)
{
	struct rate_sched *q = timer_container_of(q, t, timer);

	__netif_schedule(qdisc_from_priv(q));
}

static void rate_reset(struct Qdisc *sch)
{
	struct rate_sched *q = qdisc_priv(sch);

	timer_delete_sync(&q->timer);
	qdisc_reset(q->qdisc);
}

static void rate_destroy(struct Qdisc *sch)
{
	struct rate_sched *q = qdisc_priv(sch);

	timer_delete_sync(&q->timer);
	if (q->qdisc && q->qdisc != &noop_qdisc)
		qdisc_put(q->qdisc);
}

static int rate_change(struct Qdisc *sch, struct nlattr *opt,
		       struct netlink_ext_ack *extack)
{
	/* vendor rate_change: -EINVAL */
	pr_info("sch_rate: change rejected (opt_len=%u)\n",
		opt ? nla_len(opt) : 0);
	return -EINVAL;
}

static int rate_dump(struct Qdisc *sch, struct sk_buff *skb)
{
	struct rate_sched *q = qdisc_priv(sch);

	if (nla_put(skb, TCA_OPTIONS, sizeof(q->rate), &q->rate))
		return -EMSGSIZE;
	return 0;
}

static int rate_init(struct Qdisc *sch, struct nlattr *opt,
		     struct netlink_ext_ack *extack)
{
	struct rate_sched *q = qdisc_priv(sch);

	q->qdisc = qdisc_create_dflt(sch->dev_queue, &pfifo_qdisc_ops,
				     sch->handle, extack);
	if (!q->qdisc) {
		pr_err("sch_rate: failed to create default qdisc for class\n");
		q->qdisc = &noop_qdisc;
	}
	if (q->qdisc->limit < RATE_MIN_CHILD_LIMIT)
		q->qdisc->limit = RATE_MIN_CHILD_LIMIT;

	timer_setup(&q->timer, rate_timer, 0);

	if (opt && nla_len(opt) >= sizeof(u32)) {
		q->rate = *(u32 *)nla_data(opt);
		q->tokens = (s32)q->rate;
	}
	pr_info("sch_rate: init handle=%x opt=%u first=%u rate=%u\n",
		sch->handle, opt ? nla_len(opt) : 0,
		(opt && nla_len(opt) >= sizeof(u32)) ?
			*(u32 *)nla_data(opt) : 0, q->rate);
	q->last = ktime_get();
	return 0;
}

static unsigned long rate_find(struct Qdisc *sch, u32 classid)
{
	return (classid == sch->handle) ? 1UL : 0UL;
}

static int rate_class_change(struct Qdisc *sch, u32 classid, u32 parentid,
			     struct nlattr **tca, unsigned long *arg,
			     struct netlink_ext_ack *extack)
{
	return 0;
}

static int rate_class_delete(struct Qdisc *sch, unsigned long cl,
			     struct netlink_ext_ack *extack)
{
	return -EBUSY;
}

static struct Qdisc *rate_class_leaf(struct Qdisc *sch, unsigned long cl)
{
	struct rate_sched *q = qdisc_priv(sch);

	return cl ? q->qdisc : NULL;
}

static int rate_class_graft(struct Qdisc *sch, unsigned long cl,
			    struct Qdisc *new, struct Qdisc **old,
			    struct netlink_ext_ack *extack)
{
	struct rate_sched *q = qdisc_priv(sch);

	if (!cl)
		return -ENOENT;

	if (!new) {
		new = qdisc_create_dflt(sch->dev_queue, &pfifo_qdisc_ops,
					sch->handle, extack);
		if (!new)
			return -ENOBUFS;
	}

	*old = q->qdisc;
	q->qdisc = new;
	if (*old)
		qdisc_reset(*old);
	return 0;
}

static void rate_class_walk(struct Qdisc *sch, struct qdisc_walker *arg)
{
	if (arg->stop)
		return;
	if (arg->count < arg->skip) {
		arg->count++;
		return;
	}
	if (arg->fn(sch, 1UL, arg) < 0) {
		arg->stop = 1;
		return;
	}
	arg->count++;
}

static struct tcf_block *rate_tcf_block(struct Qdisc *sch, unsigned long cl,
					struct netlink_ext_ack *extack)
{
	return NULL;
}

static unsigned long rate_bind_tcf(struct Qdisc *sch, unsigned long parent,
				   u32 classid)
{
	return 0;
}

static void rate_unbind_tcf(struct Qdisc *sch, unsigned long cl)
{
}

static int rate_class_dump(struct Qdisc *sch, unsigned long cl,
			   struct sk_buff *skb, struct tcmsg *tcm)
{
	struct rate_sched *q = qdisc_priv(sch);

	tcm->tcm_parent = TC_H_ROOT;
	tcm->tcm_handle = sch->handle;
	tcm->tcm_info = q->qdisc ? q->qdisc->handle : 0;
	return 0;
}

static const struct Qdisc_class_ops rate_class_ops = {
	.graft		= rate_class_graft,
	.leaf		= rate_class_leaf,
	.find		= rate_find,
	.change		= rate_class_change,
	.delete		= rate_class_delete,
	.walk		= rate_class_walk,
	.tcf_block	= rate_tcf_block,
	.bind_tcf	= rate_bind_tcf,
	.unbind_tcf	= rate_unbind_tcf,
	.dump		= rate_class_dump,
};

static struct Qdisc_ops rate_qdisc_ops __read_mostly = {
	.cl_ops		= &rate_class_ops,
	.id		= "rate",
	.priv_size	= sizeof(struct rate_sched),
	.enqueue	= rate_enqueue,
	.dequeue	= rate_dequeue,
	.peek		= rate_peek,
	.init		= rate_init,
	.reset		= rate_reset,
	.destroy	= rate_destroy,
	.change		= rate_change,
	.dump		= rate_dump,
	.owner		= THIS_MODULE,
};

static int __init rate_module_init(void)
{
	int ret = register_qdisc(&rate_qdisc_ops);

	pr_info("sch_rate: registered, ret=%d\n", ret);
	return ret;
}

static void __exit rate_module_exit(void)
{
	unregister_qdisc(&rate_qdisc_ops);
}

module_init(rate_module_init);
module_exit(rate_module_exit);

MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("MikroTik-compatible rate qdisc (reconstruction)");
MODULE_ALIAS("sch_rate");
