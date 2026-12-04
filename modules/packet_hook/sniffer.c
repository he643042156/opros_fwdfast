// SPDX-License-Identifier: GPL-2.0
/*
 * sniffer.c - fast-path packet sniffer character device.
 *
 * Reconstructed from packet_hook.ko (RouterOS 7.26beta7 arm64, Linux 5.6.3):
 *	sniffer_init		0x122d60
 *	sniffer_exit		0x107c80
 *	sniffer_open		0x107680
 *	sniffer_release		0x107560
 *	sniffer_rcu_free	0x1075f0
 *	sniffer_ioctl		0x107700
 *	fp_sniffer_capture	0x10788c
 *	fp_sniffer_tx_handler	0x107a40
 *	fp_sniffer_rx_handler	0x107aa0
 *	sniffer_poll		0x107b00
 *	sniffer_read		0x107b64
 *
 * A misc character device (dynamic minor) instance owns a 1000-entry FIFO
 * of captured frames.  Capture is enabled by ioctl 0x7802, which also
 * installs the two global fast-path handlers (RX prio 2, TX prio 25) the
 * first time any instance is started; they are removed again when the last
 * started instance is closed.  ioctl 0x40047801 appends an ifindex to the
 * instance's whitelist.  read() returns 0x14 bytes of fixed header followed
 * by the frame bytes, poll() reports EPOLLIN while the queue is non-empty.
 *
 * Record/entry layout (vendor offsets):
 *	entry +0x00	list_head
 *	entry +0x10	u32 ifindex
 *	entry +0x14	u32 direction (0 = RX, 1 = TX)
 *	entry +0x18	u32 seconds (truncated)
 *	entry +0x1c	u32 nanoseconds
 *	entry +0x20	u16 frame length
 *	entry +0x22	u16 CPU
 *	entry +0x24	frame bytes
 * State layout: list +0x00, rcu_head +0x10, filter +0x20, filter count
 * +0x28, wait_queue_head +0x30, queued count +0x48, queue list +0x50.
 */
#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/fs.h>
#include <linux/miscdevice.h>
#include <linux/slab.h>
#include <linux/overflow.h>
#include <linux/poll.h>
#include <linux/wait.h>
#include <linux/jiffies.h>
#include <linux/ktime.h>
#include <linux/time64.h>
#include <linux/uaccess.h>
#include <linux/smp.h>
#include <linux/percpu.h>
#include <linux/preempt.h>
#include <linux/rcupdate.h>
#include <linux/rculist.h>
#include <linux/list.h>
#include <linux/limits.h>
#include <linux/net.h>
#include <linux/netdevice.h>
#include "packet_hook.h"

/* Vendor ioctls: _IO(0x78, 2) start and _IOW(0x78, 1, u32) add filter. */
#define FP_SNIFFER_IOCTL_START		0x7802
#define FP_SNIFFER_IOCTL_ADD_FILTER	0x40047801

#define FP_SNIFFER_QUEUE_MAX		1000
#define FP_SNIFFER_RECORD_HDR		0x14
#define FP_SNIFFER_ALLOC_EXTRA		0x28

/*
 * The vendor kept a bare u32 ifindex array at state+0x20 and its length at
 * state+0x28.  ADAPTED: the array is wrapped in a small object with the
 * length embedded so that the lockless capture path always dereferences a
 * pointer whose length field is valid; the old object is released after an
 * RCU grace period instead of being kfree()d under the readers.
 */
struct fp_sniffer_filter {
	u32 count;
	u32 ifindex[];
};

struct fp_sniffer_hdr {
	u32 ifindex;
	u32 dir;
	u32 sec;
	u32 nsec;
	u16 len;
	u16 cpu;
} __packed;

struct fp_sniffer_entry {
	struct list_head list;		/* +0x00 */
	struct fp_sniffer_hdr hdr;	/* +0x10, 0x14 bytes */
	u8 data[];			/* +0x24 */
};

struct fp_sniffer_state {
	struct list_head list;			/* +0x00 */
	struct rcu_head rcu;			/* +0x10 */
	struct fp_sniffer_filter *filter;	/* +0x20 */
	struct wait_queue_head wqh;		/* +0x30 */
	unsigned int queue_count;		/* +0x48 */
	struct list_head queue;			/* +0x50 */
};

static LIST_HEAD(fp_sniffer_list);
static DEFINE_MUTEX(fp_sniffer_mutex);

static long fp_sniffer_rx_handler(struct net_device *dev, struct fp_buf *fpb);
static long fp_sniffer_tx_handler(struct net_device *dev, struct fp_buf *fpb);

static struct fp_handler fp_sniffer_rx_object = {
	.handler = fp_sniffer_rx_handler,
	.prio = FP_PRIO_SNIFFER_RX,
};

static struct fp_handler fp_sniffer_tx_object = {
	.handler = fp_sniffer_tx_handler,
	.prio = FP_PRIO_SNIFFER_TX,
};

/*
 * ADAPTED: the vendor's global registrations live in its separate
 * global_lo/global_hi tables (old stuff+0x228/+0x330), so the prio-25 TX
 * handler is never reached by fast_path_rx_noinvalidate_nostats().  The
 * reconstructed core keeps every registration in one stuff->handlers array
 * and has no TX-handler dispatch, which would make the TX handler run on
 * every received frame as well.  The RX handler records the descriptor it
 * last handled on this CPU and the TX handler ignores the matching call that
 * immediately follows it in the same RX traversal.  A genuine TX handler
 * invocation (not present in the current core) has no matching tag and
 * captures normally.
 */
static DEFINE_PER_CPU(u64, fp_sniffer_rx_tag);
static DEFINE_PER_CPU(unsigned long, fp_sniffer_rx_tag_time);
static DEFINE_PER_CPU(bool, fp_sniffer_rx_tag_valid);

static bool fp_sniffer_wanted(const struct fp_sniffer_state *st, u32 ifindex)
{
	struct fp_sniffer_filter *f = rcu_dereference(st->filter);
	u32 i;

	if (!f)
		return true;
	/* Vendor: a non-NULL filter with zero entries captures nothing. */
	if (!f->count)
		return false;
	for (i = 0; i < f->count; i++) {
		if (f->ifindex[i] == ifindex)
			return true;
	}
	return false;
}

/*
 * fp_sniffer_capture - copy one frame into an instance's queue.
 *
 * Vendor 0x10788c: whitelist check, kmalloc(len + 0x28, GFP_ATOMIC), stamp
 * ifindex/direction/realtime/CPU/length, memcpy the payload, then take the
 * wait-queue lock and append.  More than 999 queued records are dropped with
 * "queue too long".  The first record on an idle queue wakes the readers
 * while the lock is still held.
 */
static void fp_sniffer_capture(struct fp_sniffer_state *st, u32 ifindex,
			       u32 dir, const struct fp_buf *fpb)
{
	struct fp_sniffer_entry *e;
	struct timespec64 ts;
	unsigned int len = fp_buf_len(fpb);
	unsigned long flags;

	if (!fp_sniffer_wanted(st, ifindex))
		return;

	e = kmalloc((size_t)len + FP_SNIFFER_ALLOC_EXTRA, GFP_ATOMIC);
	if (!e) {
		if (net_ratelimit())
			pr_info("sniffer_fast_path: could not allocate buffer\n");
		return;
	}

	e->hdr.ifindex = ifindex;
	e->hdr.dir = dir;
	ktime_get_real_ts64(&ts);
	e->hdr.sec = (u32)ts.tv_sec;
	e->hdr.nsec = (u32)ts.tv_nsec;
	e->hdr.len = (u16)len;
	/* Vendor reads the raw per-CPU cpu_number; keep the unannotated
	 * accessor so a process-context fast path does not trip debug checks. */
	e->hdr.cpu = (u16)raw_smp_processor_id();
	memcpy(e->data, fp_buf_addr(fpb), len);

	spin_lock_irqsave(&st->wqh.lock, flags);
	if (st->queue_count > FP_SNIFFER_QUEUE_MAX - 1) {
		spin_unlock_irqrestore(&st->wqh.lock, flags);
		if (net_ratelimit())
			pr_info("sniffer_fast_path: queue too long\n");
		kfree(e);
		return;
	}
	list_add_tail(&e->list, &st->queue);
	st->queue_count++;
	if (st->queue_count == 1 && !list_empty(&st->wqh.head))
		__wake_up_locked_key(&st->wqh, TASK_NORMAL, NULL);
	spin_unlock_irqrestore(&st->wqh.lock, flags);
}

static long fp_sniffer_rx_handler(struct net_device *dev, struct fp_buf *fpb)
{
	struct fp_sniffer_state *st;

	preempt_disable();
	this_cpu_write(fp_sniffer_rx_tag, fpb->buf);
	this_cpu_write(fp_sniffer_rx_tag_time, jiffies);
	this_cpu_write(fp_sniffer_rx_tag_valid, true);
	preempt_enable();

	rcu_read_lock();
	list_for_each_entry_rcu(st, &fp_sniffer_list, list)
		fp_sniffer_capture(st, dev->ifindex, 0, fpb);
	rcu_read_unlock();
	return 0;
}

static long fp_sniffer_tx_handler(struct net_device *dev, struct fp_buf *fpb)
{
	struct fp_sniffer_state *st;
	u64 tag;
	unsigned long tag_time;
	bool tag_valid;

	preempt_disable();
	tag_valid = this_cpu_read(fp_sniffer_rx_tag_valid);
	tag = this_cpu_read(fp_sniffer_rx_tag);
	tag_time = this_cpu_read(fp_sniffer_rx_tag_time);
	preempt_enable();
	if (tag_valid && tag == fpb->buf &&
	    time_before_eq(jiffies, tag_time + 2))
		return 0;

	rcu_read_lock();
	list_for_each_entry_rcu(st, &fp_sniffer_list, list)
		fp_sniffer_capture(st, dev->ifindex, 1, fpb);
	rcu_read_unlock();
	return 0;
}

static int fp_sniffer_open(struct inode *inode, struct file *file)
{
	struct fp_sniffer_state *st;

	st = kzalloc(sizeof(*st), GFP_KERNEL);
	if (!st)
		return -ENOMEM;

	INIT_LIST_HEAD(&st->list);
	init_waitqueue_head(&st->wqh);
	INIT_LIST_HEAD(&st->queue);
	file->private_data = st;
	return 0;
}

static void fp_sniffer_rcu_free(struct rcu_head *rcu)
{
	struct fp_sniffer_state *st =
		container_of(rcu, struct fp_sniffer_state, rcu);
	struct fp_sniffer_entry *e, *tmp;

	list_for_each_entry_safe(e, tmp, &st->queue, list) {
		list_del(&e->list);
		kfree(e);
	}
	kfree(st->filter);
	kfree(st);
}

/*
 * Vendor 0x107560: unlink the state, drop both handlers once the global
 * list is empty, and free the state after an RCU grace period.  The vendor
 * list_del()s unconditionally; list_del_rcu() on a never-started node whose
 * list_head is self-initialised is equally harmless.
 */
static int fp_sniffer_release(struct inode *inode, struct file *file)
{
	struct fp_sniffer_state *st = file->private_data;

	if (!st)
		return 0;

	mutex_lock(&fp_sniffer_mutex);
	list_del_rcu(&st->list);
	if (list_empty(&fp_sniffer_list)) {
		unregister_fast_path(&fp_sniffer_rx_object, NULL);
		unregister_fast_path(&fp_sniffer_tx_object, NULL);
	}
	mutex_unlock(&fp_sniffer_mutex);

	call_rcu(&st->rcu, fp_sniffer_rcu_free);
	return 0;
}

/*
 * Vendor 0x107700.
 *
 * START: register the two global handlers when this is the first started
 * instance, then link the state into the global list.  Registration results
 * are ignored, as in the vendor.
 *
 * ADD_FILTER: append arg (an ifindex) to the instance whitelist.  The vendor
 * grew a bare u32 array in place using ksize(); the wrapped object is
 * reallocated and published with RCU here.  The vendor returns -ENOMEM when
 * that allocation fails.
 */
static long fp_sniffer_ioctl(struct file *file, unsigned int cmd,
			     unsigned long arg)
{
	struct fp_sniffer_state *st = file->private_data;
	struct fp_sniffer_filter *old, *new;
	u32 count;

	switch (cmd) {
	case FP_SNIFFER_IOCTL_START:
		mutex_lock(&fp_sniffer_mutex);
		/*
		 * ADAPTED: the vendor list_add()s unconditionally, which
		 * corrupts the list if userspace calls START twice; only add
		 * the state when it is not linked yet.
		 */
		if (list_empty(&st->list)) {
			if (list_empty(&fp_sniffer_list)) {
				register_fast_path(&fp_sniffer_rx_object, NULL);
				register_fast_path(&fp_sniffer_tx_object, NULL);
			}
			list_add_rcu(&st->list, &fp_sniffer_list);
		}
		mutex_unlock(&fp_sniffer_mutex);
		return 0;

	case FP_SNIFFER_IOCTL_ADD_FILTER:
		mutex_lock(&fp_sniffer_mutex);
		old = st->filter;
		count = old ? old->count : 0;
		/* ADAPTED: guard the vendor's unchecked count + 1 growth. */
		if (count == U32_MAX) {
			mutex_unlock(&fp_sniffer_mutex);
			return -ENOMEM;
		}
		new = kmalloc(struct_size(new, ifindex, (size_t)count + 1),
			      GFP_KERNEL);
		if (!new) {
			mutex_unlock(&fp_sniffer_mutex);
			return -ENOMEM;
		}
		new->count = count + 1;
		if (old)
			memcpy(new->ifindex, old->ifindex,
			       count * sizeof(u32));
		new->ifindex[count] = (u32)arg;
		rcu_assign_pointer(st->filter, new);
		if (old) {
			synchronize_rcu();
			kfree(old);
		}
		mutex_unlock(&fp_sniffer_mutex);
		return 0;

	default:
		return -EINVAL;
	}
}

/*
 * Vendor 0x107b64: a short buffer is -EINVAL; an empty queue is -EBUSY;
 * otherwise pop the oldest record and copy min(count, len + 0x14) bytes of
 * header+payload.  The vendor returns -ENOMEM when copy_to_user() faults.
 */
static ssize_t fp_sniffer_read(struct file *file, char __user *buf,
			       size_t count, loff_t *ppos)
{
	struct fp_sniffer_state *st = file->private_data;
	struct fp_sniffer_entry *e;
	size_t copy_len;
	unsigned long flags;
	long ret;

	if (count < FP_SNIFFER_RECORD_HDR)
		return -EINVAL;

	spin_lock_irqsave(&st->wqh.lock, flags);
	if (!st->queue_count) {
		spin_unlock_irqrestore(&st->wqh.lock, flags);
		return -EBUSY;
	}
	e = list_first_entry(&st->queue, struct fp_sniffer_entry, list);
	list_del(&e->list);
	st->queue_count--;
	spin_unlock_irqrestore(&st->wqh.lock, flags);

	copy_len = (size_t)e->hdr.len + FP_SNIFFER_RECORD_HDR;
	if (copy_len > count)
		copy_len = count;
	ret = copy_to_user(buf, &e->hdr, copy_len) ? -ENOMEM : (long)copy_len;
	kfree(e);
	return ret;
}

/* Vendor 0x107b00: returns EPOLLIN (vendor bool 1) when records wait. */
static __poll_t fp_sniffer_poll(struct file *file,
				struct poll_table_struct *wait)
{
	struct fp_sniffer_state *st = file->private_data;
	__poll_t mask = 0;
	unsigned long flags;

	poll_wait(file, &st->wqh, wait);
	spin_lock_irqsave(&st->wqh.lock, flags);
	if (st->queue_count)
		mask = EPOLLIN;
	spin_unlock_irqrestore(&st->wqh.lock, flags);
	return mask;
}

static const struct file_operations fp_sniffer_fops = {
	.owner = THIS_MODULE,
	.open = fp_sniffer_open,
	.release = fp_sniffer_release,
	.read = fp_sniffer_read,
	.poll = fp_sniffer_poll,
	.unlocked_ioctl = fp_sniffer_ioctl,
	.compat_ioctl = fp_sniffer_ioctl,
};

static struct miscdevice fp_sniffer_misc = {
	.minor = MISC_DYNAMIC_MINOR,
	.name = "fast_path_sniffer",
	.fops = &fp_sniffer_fops,
};

void sniffer_init(void)
{
	misc_register(&fp_sniffer_misc);
}

void sniffer_exit(void)
{
	misc_deregister(&fp_sniffer_misc);
}

/*
 * Vendor addresses implemented in this file:
 *	sniffer_init		0x122d60
 *	sniffer_exit		0x107c80
 *	sniffer_open		0x107680
 *	sniffer_release		0x107560
 *	sniffer_rcu_free	0x1075f0
 *	sniffer_ioctl		0x107700
 *	fp_sniffer_capture	0x10788c
 *	fp_sniffer_tx_handler	0x107a40
 *	fp_sniffer_rx_handler	0x107aa0
 *	sniffer_poll		0x107b00
 *	sniffer_read		0x107b64
 *	misc device object	0x117028
 *	global state mutex	0x116fd8
 *	global instance list	0x116ff8
 *	rx/tx handler objects	0x117008 / 0x117018
 */
