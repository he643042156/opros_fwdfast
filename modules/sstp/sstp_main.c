// SPDX-License-Identifier: GPL-2.0-or-later
/*
 * sstp_main.c - module, char device, file operations and task thread for the
 * recovered RouterOS SSTP module (official misc/sstp.ko sha256 a43e9e2c...).
 *
 * Official references: init_module@0x109518, sstp_fopen@0x1004b0,
 * sstp_frelease@0x100460, sstp_fioctl@0x1008c4, sstp_read@0x100b30,
 * sstp_write@0x100684, sstp_poll@0x1003f4, sstp_task_init@0x101070,
 * sstp_task_cleanup@0x101100, sstp_thread@0x1007b8,
 * sstp_task_process@0x100e44.
 */

#include "sstp.h"

#include <linux/module.h>
#include <linux/miscdevice.h>
#include <linux/fs.h>
#include <linux/uaccess.h>
#include <linux/slab.h>
#include <linux/capability.h>
#include <linux/kthread.h>
#include <linux/delay.h>
#include <linux/poll.h>
#include <net/route.h>

#define SSTP_TASK_BUDGET	100

static int sstp_thread(void *data);

int sstp_task_init(struct sstp_task *task)
{
	INIT_LIST_HEAD(&task->sockets);
	INIT_LIST_HEAD(&task->closing);
	INIT_LIST_HEAD(&task->read_ready);
	INIT_LIST_HEAD(&task->write_ready);
	skb_queue_head_init(&task->rxq);
	init_waitqueue_head(&task->readable);
	mutex_init(&task->read_mutex);
	mutex_init(&task->process_lock);
	spin_lock_init(&task->lock);
	return 0;
}

/* Official FUN_001016d4: set pending work and wake the thread if sleeping. */
void sstp_task_wake(struct sstp_task *task)
{
	set_bit(0, &task->flags);
	smp_mb__after_atomic();
	if (test_bit(1, &task->flags))
		wake_up_process(task->thread);
}

static void sstp_task_process(struct sstp_task *task)
{
	int budget;

	mutex_lock(&task->process_lock);

	budget = SSTP_TASK_BUDGET;
	while (budget > 0 && !list_empty(&task->read_ready)) {
		struct sstp_ses *ses;
		int ret;

		spin_lock_bh(&task->lock);
		if (list_empty(&task->read_ready)) {
			spin_unlock_bh(&task->lock);
			break;
		}
		ses = list_first_entry(&task->read_ready, struct sstp_ses,
				       read_node);
		list_del_init(&ses->read_node);
		spin_unlock_bh(&task->lock);
		if (!test_bit(0, &ses->flags))
			continue;
		ret = sstp_socket_read(ses, min(10, budget), &budget);
		spin_lock_bh(&task->lock);
		if (ret > 0 && test_bit(0, &ses->flags) &&
		    list_empty(&ses->read_node))
			list_add_tail(&ses->read_node, &task->read_ready);
		spin_unlock_bh(&task->lock);
	}

	budget = SSTP_TASK_BUDGET;
	while (budget > 0 && !list_empty(&task->write_ready)) {
		struct sstp_ses *ses;
		int ret;

		spin_lock_bh(&task->lock);
		if (list_empty(&task->write_ready)) {
			spin_unlock_bh(&task->lock);
			break;
		}
		ses = list_first_entry(&task->write_ready, struct sstp_ses,
				       write_node);
		list_del_init(&ses->write_node);
		spin_unlock_bh(&task->lock);
		if (!test_bit(0, &ses->flags))
			continue;
		ret = sstp_socket_write(ses, min(10, budget), &budget);
		spin_lock_bh(&task->lock);
		if (ret > 0 && test_bit(0, &ses->flags) &&
		    list_empty(&ses->write_node))
			list_add_tail(&ses->write_node, &task->write_ready);
		spin_unlock_bh(&task->lock);
	}

	mutex_unlock(&task->process_lock);
}

/* Official sstp_thread@0x1007b8. */
static int sstp_thread(void *data)
{
	struct sstp_task *task = data;

	for (;;) {
		if (kthread_should_stop())
			break;
		clear_bit(0, &task->flags);
		sstp_task_process(task);
		if (test_bit(0, &task->flags))
			continue;
		set_bit(1, &task->flags);
		smp_mb__after_atomic();
		if (!test_bit(0, &task->flags) && !kthread_should_stop()) {
			set_current_state(TASK_INTERRUPTIBLE);
			if (!test_bit(0, &task->flags) &&
			    !kthread_should_stop())
				schedule();
			__set_current_state(TASK_RUNNING);
		}
		clear_bit(1, &task->flags);
	}
	return 0;
}

/* Official sstp_task_cleanup@0x101100: tear down all remaining sessions. */
void sstp_task_cleanup(struct sstp_task *task)
{
	for (;;) {
		struct sstp_ses *ses;

		spin_lock_bh(&task->lock);
		if (list_empty(&task->sockets)) {
			spin_unlock_bh(&task->lock);
			break;
		}
		ses = list_first_entry(&task->sockets, struct sstp_ses, list);
		list_del_init(&ses->list);
		spin_unlock_bh(&task->lock);
		sstp_socket_destroy(ses);
	}
}

/* Official sstp_fopen@0x1004b0. */
static int sstp_open(struct inode *inode, struct file *file)
{
	struct sstp_task *task;
	struct task_struct *thread;

	/* Official capable(0x15) == CAP_SYS_ADMIN; failure returns -EBUSY. */
	if (!capable(CAP_SYS_ADMIN))
		return -EBUSY;
	task = kzalloc(sizeof(*task), GFP_KERNEL);
	if (!task)
		return -ENOMEM;
	sstp_task_init(task);
	thread = kthread_create_on_node(sstp_thread, task, NUMA_NO_NODE,
					"sstp");
	if (IS_ERR(thread)) {
		printk("sstp_open: failed to start thread\n");
		kfree(task);
		return PTR_ERR(thread);
	}
	task->thread = thread;
	wake_up_process(thread);
	file->private_data = task;
	return 0;
}

/* Official sstp_frelease@0x100460. */
static int sstp_release(struct inode *inode, struct file *file)
{
	struct sstp_task *task = file->private_data;
	struct sk_buff *skb;

	if (task) {
		sstp_task_cleanup(task);
		kthread_stop(task->thread);
		while ((skb = skb_dequeue(&task->rxq)) != NULL)
			kfree_skb(skb);
		kfree(task);
		file->private_data = NULL;
	}
	return 0;
}

/* Official sstp_read@0x100b30. */
static ssize_t sstp_read(struct file *file, char __user *buf, size_t count,
			 loff_t *ppos)
{
	struct sstp_task *task = file->private_data;
	unsigned long copied;

	if (!task)
		return -ENOTTY;
	if (mutex_lock_interruptible(&task->read_mutex))
		return -ERESTARTSYS;
	for (;;) {
		struct sk_buff *skb;

		spin_lock_bh(&task->lock);
		skb = __skb_dequeue(&task->rxq);
		spin_unlock_bh(&task->lock);
		if (skb) {
			copied = min_t(size_t, count, skb->len);
			if (copy_to_user(buf, skb->data, copied)) {
				mutex_unlock(&task->read_mutex);
				kfree_skb(skb);
				return -EFAULT;
			}
			if (copied < skb->len) {
				skb_pull(skb, copied);
				spin_lock_bh(&task->lock);
				__skb_queue_head(&task->rxq, skb);
				spin_unlock_bh(&task->lock);
				wake_up_interruptible(&task->readable);
			} else {
				kfree_skb(skb);
			}
			mutex_unlock(&task->read_mutex);
			return copied;
		}
		if (file->f_flags & O_NONBLOCK) {
			mutex_unlock(&task->read_mutex);
			return -EAGAIN;
		}
		mutex_unlock(&task->read_mutex);
		if (wait_event_interruptible(task->readable,
					     !skb_queue_empty(&task->rxq)))
			return -ERESTARTSYS;
		if (mutex_lock_interruptible(&task->read_mutex))
			return -ERESTARTSYS;
	}
}

/* Official sstp_write@0x100684. */
static ssize_t sstp_write(struct file *file, const char __user *buf,
			  size_t count, loff_t *ppos)
{
	struct sstp_task *task = file->private_data;
	struct sk_buff *skb;
	__u32 id;
	int err;

	if (!task) {
		printk("sstp_write: no task\n");
		return -ENOTTY;
	}
	if (count < 8) {
		printk("sstp_write: too small packet\n");
		return -EINVAL;
	}
	skb = __netdev_alloc_skb(NULL, count, GFP_KERNEL);
	if (!skb)
		return -ENOMEM;
	if (copy_from_user(skb_put(skb, count), buf, count)) {
		kfree_skb(skb);
		return -EFAULT;
	}
	memcpy(&id, skb->data, 4);
	{
		struct sstp_ses *ses = sstp_find_socket(task, id);

		if (!ses) {
			printk("sstp_write for unknown socket, dropping\n");
			kfree_skb(skb);
			return -ENOTTY;
		}
		skb_pull(skb, 4);
		err = sstp_xmit_record(ses, skb, 0);
	}
	if (err) {
		/* Official maps any encryption failure to -ENOMEM. */
		return -ENOMEM;
	}
	return count;
}

/* Official sstp_poll@0x1003f4. */
static __poll_t sstp_poll(struct file *file, struct poll_table_struct *wait)
{
	struct sstp_task *task = file->private_data;
	__poll_t mask = 0;

	if (!task)
		return 0;
	poll_wait(file, &task->readable, wait);
	spin_lock_bh(&task->lock);
	if (!skb_queue_empty(&task->rxq))
		mask = EPOLLIN | EPOLLRDNORM;	/* official 0x41 */
	spin_unlock_bh(&task->lock);
	return mask;
}

/* Official sstp_fioctl@0x1008c4. */
static long sstp_ioctl(struct file *file, unsigned int cmd, unsigned long arg)
{
	struct sstp_task *task = file->private_data;

	if (!task) {
		printk("sstp_fioctl: no task\n");
		return -ENOTTY;
	}
	switch (cmd) {
	case SSTP_IOC_ADD: {
		struct sstp_ioc ioc;
		struct sstp_ses *ses;

		if (copy_from_user(&ioc, (void __user *)arg, sizeof(ioc)))
			return -EFAULT;
		ses = sstp_socket_create(task, &ioc);
		if (!ses) {
			printk("sstp_fioctl: failed to ADD\n");
			return -EINVAL;
		}
		if (copy_to_user((void __user *)arg, &ioc, sizeof(ioc))) {
			sstp_socket_destroy(ses);
			return -EINVAL;
		}
		return 0;
	}
	case SSTP_IOC_DEL: {
		struct sstp_idreq req;
		struct sstp_ses *ses;

		if (copy_from_user(&req, (void __user *)arg, sizeof(req)))
			return -EFAULT;
		ses = sstp_find_socket(task, req.id);
		if (!ses) {
			printk("sstp_fioctl: failed to DEL - no socket\n");
			return -ENOENT;
		}
		sstp_socket_destroy(ses);
		return 0;
	}
	case SSTP_IOC_GIDLE: {
		struct sstp_idreq req;
		struct sstp_ses *ses;
		u64 v;
		u32 rx, tx;

		if (copy_from_user(&req, (void __user *)arg, sizeof(req)))
			return -EFAULT;
		ses = sstp_find_socket(task, req.id);
		if (!ses) {
			printk("sstp_fioctl: failed to GIDLE - no socket\n");
			return -ENOENT;
		}
		rx = (u32)(jiffies - ses->last_rx_jif) / 100;
		tx = (u32)(jiffies - ses->last_tx_jif) / 100;
		v = ((u64)rx << 32) | tx;
		memcpy((u8 *)&req + 4, &v, 8);
		if (copy_to_user((void __user *)arg, &req, sizeof(req)))
			return -EFAULT;
		return 0;
	}
	case SSTP_IOC_GW: {
		struct sstp_idreq req;
		struct sstp_ses *ses;
		u64 v = 0;

		if (copy_from_user(&req, (void __user *)arg, sizeof(req)))
			return -EFAULT;
		ses = sstp_find_socket(task, req.id);
		if (!ses) {
			printk("sstp_ioctl: failed to GW: no socket\n");
			return -ENOENT;
		}
		if (ses->sk && ses->sk->sk_family != AF_INET6) {
			struct dst_entry *dst = sk_dst_get(ses->sk);

			if (dst) {
				if (ses->sk->sk_family == AF_INET) {
					struct rtable *rt = (struct rtable *)dst;

					if (ses->sk->sk_daddr == rt->rt_gw4)
						v = (u64)rt->dst.dev->ifindex
						    << 32;
					else
						v = (u32)rt->rt_gw4;
				}
				dst_release(dst);
			}
		}
		memcpy((u8 *)&req + 4, &v, 8);
		if (copy_to_user((void __user *)arg, &req, sizeof(req)))
			return -EFAULT;
		return 0;
	}
	default:
		return -ENOTTY;
	}
}

static const struct file_operations sstp_fops = {
	.owner		= THIS_MODULE,
	.open		= sstp_open,
	.release	= sstp_release,
	.read		= sstp_read,
	.write		= sstp_write,
	.poll		= sstp_poll,
	.unlocked_ioctl	= sstp_ioctl,
	.compat_ioctl	= sstp_ioctl,
};

static struct miscdevice sstp_misc = {
	.minor	= MISC_DYNAMIC_MINOR,
	.name	= "sstp",
	.fops	= &sstp_fops,
};

static int __init sstp_init(void)
{
	int err;

	BUILD_BUG_ON(sizeof(struct sstp_ioc) != 0x104);
	err = misc_register(&sstp_misc);
	if (err < 0)
		printk("sstp: failed to register char device\n");
	return err;
}

static void __exit sstp_exit(void)
{
	misc_deregister(&sstp_misc);
}

module_init(sstp_init);
module_exit(sstp_exit);

MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("RouterOS SSTP data plane (kernel TLS record layer + ppp_channel), 6.18 recovery");
MODULE_AUTHOR("XG-040G-MD fwdfast project");
