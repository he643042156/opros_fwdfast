// SPDX-License-Identifier: GPL-2.0
/*
 * handler.c - fast-path handler and raw skb hook registration.
 *
 * Reconstructed from packet_hook.ko:
 *	register_fast_path             0x104f70
 *	unregister_fast_path           0x1047e0
 *	register_rx_handler            0x101b30
 *	register_rx_handler_ignorefastpath 0x1019a8
 *	unregister_rx_handler          0x101a80
 *	unregister_rx_handler_ignorefastpath 0x101770
 *	register_tx_handler            0x101880
 *	unregister_tx_handler          0x1017d0
 *	rx_handler_do                  0x101580
 *	tx_handler_do                  0x1015f0
 *	register_nfct_offload_handler  0x101660
 *	unregister_nfct_offload_handler 0x1016e0
 */
#include <linux/module.h>
#include <linux/slab.h>
#include <linux/ros_fastpath.h>
#include "packet_hook.h"

int rx_handler_do(struct sk_buff *skb);
int tx_handler_do(struct sk_buff *skb);

struct list_head ph_rx_handlers = LIST_HEAD_INIT(ph_rx_handlers);
struct list_head ph_tx_handlers = LIST_HEAD_INIT(ph_tx_handlers);
DEFINE_MUTEX(ph_handler_lock);

/* Priorities disabled while a raw hook owns the packet. */
u32 ph_suspended_lo;
u32 ph_suspended_hi;

static void *nfct_offload_handler;
static DEFINE_STATIC_KEY_FALSE(nfct_offload_jump);

/* IP protocol handlers delivered by tunnels (fast_path_register_ipproto). */
struct fp_ipproto {
	int (*handler)(struct sk_buff *skb);
};
static struct fp_ipproto fp_ipproto[256];
static unsigned int fp_ipproto_count;
static DEFINE_MUTEX(fp_ipproto_lock);

int fast_path_register_ipproto(u8 proto, int (*handler)(struct sk_buff *skb))
{
	int ret = 0;

	mutex_lock(&fp_ipproto_lock);
	if (fp_ipproto[proto].handler)
		ret = -EBUSY;
	else {
		fp_ipproto[proto].handler = handler;
		fp_ipproto_count++;
	}
	mutex_unlock(&fp_ipproto_lock);
	return ret;
}
EXPORT_SYMBOL_GPL(fast_path_register_ipproto);

void fast_path_unregister_ipproto(u8 proto)
{
	mutex_lock(&fp_ipproto_lock);
	if (fp_ipproto[proto].handler) {
		fp_ipproto[proto].handler = NULL;
		fp_ipproto_count--;
	}
	mutex_unlock(&fp_ipproto_lock);
}
EXPORT_SYMBOL_GPL(fast_path_unregister_ipproto);

bool fast_path_ipproto_allowed(u8 proto)
{
	return READ_ONCE(fp_ipproto[proto].handler) != NULL;
}
EXPORT_SYMBOL_GPL(fast_path_ipproto_allowed);

/*
 * Keep the handler arrays sorted by ascending priority.  Equal priorities
 * keep registration order, matching the original insertion loop
 * (skip while existing->prio <= new->prio).
 */
static void fp_insert_sorted(struct fp_handler **arr, unsigned int *nr,
			     unsigned int max, struct fp_handler *h)
{
	unsigned int i = 0;

	while (i < *nr && arr[i]->prio <= h->prio)
		i++;
	if (*nr >= max)
		return;
	memmove(&arr[i + 1], &arr[i], (*nr - i) * sizeof(arr[0]));
	arr[i] = h;
	(*nr)++;
	h->idx = i;
}

static void fp_remove(struct fp_handler **arr, unsigned int *nr,
		      struct fp_handler *h)
{
	unsigned int i;

	for (i = 0; i < *nr; i++) {
		if (arr[i] == h) {
			memmove(&arr[i], &arr[i + 1],
				(*nr - i - 1) * sizeof(arr[0]));
			(*nr)--;
			return;
		}
	}
}

/*
 * register_fast_path - register a per-device fast-path handler.
 *
 * The vendor stored handlers in a per-netns struct fp_stuff shared by all
 * devices of the namespace (old dev->fp.stuff).  We do the same: the
 * handler is visible to every device in the namespace of @dev, or to
 * init_net when @dev is NULL.
 */
int register_fast_path(struct fp_handler *h, struct net_device *dev)
{
	struct fp_stuff *stuff;
	struct fp_dev *fpd = NULL;
	unsigned int i;

	if (!h)
		return -EINVAL;

	if (dev) {
		fpd = fp_dev_lookup(dev);
		if (!fpd)
			return -ENODEV;
		if (!fpd->stuff && !fp_dev_create(dev))
			return -ENOMEM;
		stuff = rcu_dereference_protected(fpd->stuff,
						  lockdep_is_held(&ph_handler_lock));
	} else {
		stuff = fp_stuff_global;
	}
	if (!stuff)
		return -ENODEV;

	mutex_lock(&stuff->lock);
	for (i = 0; i < stuff->nr_handlers; i++) {
		if (stuff->handlers[i]->prio == h->prio &&
		    stuff->handlers[i]->handler != h->handler) {
			pr_warn("register fast path with same prio that is different than before\n");
			mutex_unlock(&stuff->lock);
			return -EEXIST;
		}
	}
	fp_insert_sorted(stuff->handlers, &stuff->nr_handlers,
			 PH_MAX_HANDLERS, h);
	if (h->prio < FP_PRIO_SPLIT)
		fp_insert_sorted(stuff->global_lo, &stuff->nr_global_lo,
				 PH_MAX_HANDLERS, h);
	else
		fp_insert_sorted(stuff->global_hi, &stuff->nr_global_hi,
				 PH_MAX_HANDLERS, h);
	mutex_unlock(&stuff->lock);
	return 0;
}
EXPORT_SYMBOL_GPL(register_fast_path);

void unregister_fast_path(struct fp_handler *h, struct net_device *dev)
{
	struct fp_stuff *stuff;
	struct fp_dev *fpd;

	if (!h)
		return;
	if (dev) {
		fpd = fp_dev_lookup(dev);
		if (!fpd)
			return;
		stuff = rcu_dereference_protected(fpd->stuff,
						  lockdep_is_held(&ph_handler_lock));
	} else {
		stuff = fp_stuff_global;
	}
	if (!stuff)
		return;

	mutex_lock(&stuff->lock);
	fp_remove(stuff->handlers, &stuff->nr_handlers, h);
	fp_remove(stuff->global_lo, &stuff->nr_global_lo, h);
	fp_remove(stuff->global_hi, &stuff->nr_global_hi, h);
	mutex_unlock(&stuff->lock);
}
EXPORT_SYMBOL_GPL(unregister_fast_path);

/*
 * The vendor keeps a per-priority s16 suspend counter next to the u8
 * "allowed" flag (fp_allowed table at 0x11ab18, 26 rows of 16 bytes).
 * fast_path_suspend()/resume() are reference counted on that counter and
 * only add/remove the priority from the dispatch bitmap when it crosses
 * zero; the handler object mirrors the counter at +8 and the vendor's
 * fp_*_active stats files test it.  Keep the same counting so a priority
 * suspended by two independent users is not resumed by the first one.
 */
static unsigned int fp_suspend_count[FP_PRIO_COUNT];
static DEFINE_SPINLOCK(fp_suspend_lock);

static void fp_suspend_set(u32 prio, bool suspended)
{
	if (prio < FP_PRIO_SPLIT) {
		if (suspended)
			set_bit(prio, (unsigned long *)&ph_suspended_lo);
		else
			clear_bit(prio, (unsigned long *)&ph_suspended_lo);
	} else {
		if (suspended)
			set_bit(prio - FP_PRIO_SPLIT,
				(unsigned long *)&ph_suspended_hi);
		else
			clear_bit(prio - FP_PRIO_SPLIT,
				 (unsigned long *)&ph_suspended_hi);
	}
}

void fp_suspend_prio(u32 prio)
{
	unsigned long flags;

	if (prio >= FP_PRIO_COUNT)
		return;
	spin_lock_irqsave(&fp_suspend_lock, flags);
	fp_suspend_count[prio]++;
	if (fp_suspend_count[prio] == 1)
		fp_suspend_set(prio, true);
	spin_unlock_irqrestore(&fp_suspend_lock, flags);
}

void fp_resume_prio(u32 prio)
{
	unsigned long flags;

	if (prio >= FP_PRIO_COUNT)
		return;
	spin_lock_irqsave(&fp_suspend_lock, flags);
	if (fp_suspend_count[prio])
		fp_suspend_count[prio]--;
	if (!fp_suspend_count[prio])
		fp_suspend_set(prio, false);
	spin_unlock_irqrestore(&fp_suspend_lock, flags);
}

int fp_prio_suspend_count(u32 prio)
{
	unsigned long flags;
	unsigned int count;

	if (prio >= FP_PRIO_COUNT)
		return 0;
	spin_lock_irqsave(&fp_suspend_lock, flags);
	count = fp_suspend_count[prio];
	spin_unlock_irqrestore(&fp_suspend_lock, flags);
	return count;
}

void fast_path_suspend(u32 prio)
{
	fp_suspend_prio(prio);
}
EXPORT_SYMBOL_GPL(fast_path_suspend);

void fast_path_resume(u32 prio)
{
	fp_resume_prio(prio);
}
EXPORT_SYMBOL_GPL(fast_path_resume);

/* Priorities the original module suspends while the raw TX hook is active. */
static const u32 ph_tx_suspend_prios[] = {
	0x07, 0x0a, 0x0b, 0x0c, 0x0d, 0x0e, 0x0f, 0x11, 0x12, 0x13,
};

static void ph_raw_hooks_enable(bool rx)
{
	WRITE_ONCE(rx_handler_hook, rx_handler_do);
	WRITE_ONCE(tx_handler_hook, tx_handler_do);
	if (rx)
		static_branch_inc(&rx_handler_jump);
	else
		static_branch_inc(&tx_handler_jump);
}

static void ph_raw_hooks_disable(bool rx)
{
	if (rx)
		static_branch_dec(&rx_handler_jump);
	else
		static_branch_dec(&tx_handler_jump);
	if (list_empty(&ph_rx_handlers))
		WRITE_ONCE(rx_handler_hook, NULL);
	if (list_empty(&ph_tx_handlers))
		WRITE_ONCE(tx_handler_hook, NULL);
}

static void ph_insert_rx(struct fp_rx_handler *h, bool suspend_fastpath)
{
	struct fp_rx_handler *pos;
	unsigned int i;

	if (suspend_fastpath)
		for (i = 0; i < ARRAY_SIZE(ph_tx_suspend_prios); i++)
			fast_path_suspend(ph_tx_suspend_prios[i]);

	mutex_lock(&ph_handler_lock);
	ph_raw_hooks_enable(true);
	list_for_each_entry(pos, &ph_rx_handlers, list) {
		if (pos->prio > h->prio)
			break;
	}
	list_add_tail(&h->list, &pos->list);
	mutex_unlock(&ph_handler_lock);
}

static void ph_remove_rx(struct fp_rx_handler *h, bool resume_fastpath)
{
	unsigned int i;

	mutex_lock(&ph_handler_lock);
	list_del_init(&h->list);
	ph_raw_hooks_disable(true);
	mutex_unlock(&ph_handler_lock);

	if (resume_fastpath)
		for (i = 0; i < ARRAY_SIZE(ph_tx_suspend_prios); i++)
			fast_path_resume(ph_tx_suspend_prios[i]);
	synchronize_net();
}

void register_rx_handler(struct fp_rx_handler *h)
{
	ph_insert_rx(h, true);
}
EXPORT_SYMBOL_GPL(register_rx_handler);

void register_rx_handler_ignorefastpath(struct fp_rx_handler *h)
{
	ph_insert_rx(h, false);
}
EXPORT_SYMBOL_GPL(register_rx_handler_ignorefastpath);

void unregister_rx_handler(struct fp_rx_handler *h)
{
	ph_remove_rx(h, true);
}
EXPORT_SYMBOL_GPL(unregister_rx_handler);

void unregister_rx_handler_ignorefastpath(struct fp_rx_handler *h)
{
	ph_remove_rx(h, false);
}
EXPORT_SYMBOL_GPL(unregister_rx_handler_ignorefastpath);

void register_tx_handler(struct fp_tx_handler *h)
{
	struct fp_tx_handler *pos;
	unsigned int i;

	for (i = 0; i < ARRAY_SIZE(ph_tx_suspend_prios); i++)
		fast_path_suspend(ph_tx_suspend_prios[i]);

	mutex_lock(&ph_handler_lock);
	ph_raw_hooks_enable(false);
	list_for_each_entry(pos, &ph_tx_handlers, list) {
		if (pos->prio > h->prio)
			break;
	}
	list_add_tail(&h->list, &pos->list);
	mutex_unlock(&ph_handler_lock);
}
EXPORT_SYMBOL_GPL(register_tx_handler);

void unregister_tx_handler(struct fp_tx_handler *h)
{
	unsigned int i;

	mutex_lock(&ph_handler_lock);
	list_del_init(&h->list);
	ph_raw_hooks_disable(false);
	mutex_unlock(&ph_handler_lock);

	for (i = 0; i < ARRAY_SIZE(ph_tx_suspend_prios); i++)
		fast_path_resume(ph_tx_suspend_prios[i]);
	synchronize_net();
}
EXPORT_SYMBOL_GPL(unregister_tx_handler);

/*
 * rx_handler_do / tx_handler_do - called from the kernel's private
 * rx_handler_hook / tx_handler_hook pointers (see fwdfast_hooks.h).
 * Return 1 when a handler consumed the skb.
 */
int rx_handler_do(struct sk_buff *skb)
{
	struct fp_rx_handler *h;
	int ret = 0;

	rcu_read_lock();
	list_for_each_entry_rcu(h, &ph_rx_handlers, list) {
		ret = h->handler(skb);
		if (ret)
			break;
	}
	rcu_read_unlock();
	return ret ? 1 : 0;
}
EXPORT_SYMBOL_GPL(rx_handler_do);

int tx_handler_do(struct sk_buff *skb)
{
	struct fp_tx_handler *h;
	int ret = 0;

	rcu_read_lock();
	list_for_each_entry_rcu(h, &ph_tx_handlers, list) {
		ret = h->handler(skb);
		if (ret)
			break;
	}
	rcu_read_unlock();
	return ret ? 1 : 0;
}
EXPORT_SYMBOL_GPL(tx_handler_do);

int register_nfct_offload_handler(void *handler)
{
	int ret = 0;

	mutex_lock(&ph_handler_lock);
	if (!nfct_offload_handler) {
		nfct_offload_handler = handler;
		static_branch_enable(&nfct_offload_jump);
	} else if (nfct_offload_handler != handler) {
		ret = -EBUSY;
	}
	mutex_unlock(&ph_handler_lock);
	return ret;
}
EXPORT_SYMBOL_GPL(register_nfct_offload_handler);

int unregister_nfct_offload_handler(void *handler)
{
	int ret = 0;

	mutex_lock(&ph_handler_lock);
	if (nfct_offload_handler == handler) {
		static_branch_disable(&nfct_offload_jump);
		nfct_offload_handler = NULL;
	} else {
		ret = nfct_offload_handler ? -EBUSY : -EINVAL;
	}
	mutex_unlock(&ph_handler_lock);
	return ret;
}
EXPORT_SYMBOL_GPL(unregister_nfct_offload_handler);
