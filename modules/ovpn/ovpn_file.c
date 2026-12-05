// SPDX-License-Identifier: GPL-2.0
/*
 * ovpn_file.c - /dev/ovpn file operations.
 *
 * REA evidence:
 *   ovpn_fopen    0x100480
 *   ovpn_frelease 0x100444
 *   ovpn_read     0x1005d0
 *   ovpn_poll     0x1003d8
 *   ovpn_fioctl   0x1008ac
 *
 * ioctl return values observed in the vendor pseudocode:
 *   -0x0e EFAULT   copy_{to,from}_user failure / ADD key failure
 *   -0x16 EINVAL   ADD create failure, no socket for MSS/IVPROTO/GIDLE
 *   -0x19 ENOTTY   unknown command, no task
 *   -0x02 ENOENT   DEL with unknown id
 */

#include <linux/kernel.h>
#include <linux/module.h>
#include <linux/fs.h>
#include <linux/uaccess.h>
#include <linux/slab.h>
#include <linux/kthread.h>
#include <linux/poll.h>
#include <linux/jiffies.h>

#include "ovpn.h"

long ovpn_fioctl(struct file *filp, unsigned int cmd, unsigned long arg);
ssize_t ovpn_read(struct file *filp, char __user *buf, size_t count,
		  loff_t *ppos);
__poll_t ovpn_poll(struct file *filp, struct poll_table_struct *wait);
int ovpn_fopen(struct inode *inode, struct file *filp);
int ovpn_frelease(struct inode *inode, struct file *filp);

int ovpn_fopen(struct inode *inode, struct file *filp)
{
	struct ovpn_task *t;
	struct task_struct *thread;

	/* REA ovpn_fopen: capable(0x15) == CAP_SYS_ADMIN */
	if (!capable(CAP_SYS_ADMIN))
		return -EPERM;

	t = kzalloc(sizeof(*t), GFP_KERNEL);
	if (!t)
		return -ENOMEM;

	filp->private_data = t;

	if (ovpn_task_init(t)) {
		filp->private_data = NULL;
		kfree(t);
		return -EINVAL;
	}

	thread = kthread_create_on_node(ovpn_thread, t, NUMA_NO_NODE, "ovpn");
	if (IS_ERR(thread)) {
		pr_err("ovpn_open: failed to start thread\n");
		filp->private_data = NULL;
		kfree(t);
		return PTR_ERR(thread);
	}
	t->thread = thread;
	wake_up_process(thread);

	return 0;
}

int ovpn_frelease(struct inode *inode, struct file *filp)
{
	struct ovpn_task *t = filp->private_data;

	if (!t)
		return 0;

	ovpn_task_cleanup(t);
	kthread_stop(t->thread);
	kfree(t);
	filp->private_data = NULL;

	return 0;
}

/*
 * read() returns the packet queue built by ovpn_rx()/ovpn_add_len_and_fd():
 *   u32 session id, u16 payload length (network order), payload.
 * A short user buffer causes the remainder to be pushed back to the head
 * of the queue (REA 0x1005d0).
 */
ssize_t ovpn_read(struct file *filp, char __user *buf, size_t count,
		  loff_t *ppos)
{
	struct ovpn_task *t = filp->private_data;
	struct sk_buff *skb;
	size_t n;
	int err;

	if (!t) {
		pr_info("ovpn_read: no task\n");
		return -ENOTTY;
	}

	err = mutex_lock_interruptible(&t->mutex);
	if (err)
		return -ERESTARTSYS;

	for (;;) {
		skb = skb_dequeue(&t->rxq);
		if (skb) {
			n = min_t(size_t, count, skb->len);
			if (copy_to_user(buf, skb->data, n)) {
				mutex_unlock(&t->mutex);
				return -EFAULT;
			}
			if (n < skb->len) {
				skb_pull(skb, n);
				skb_queue_head(&t->rxq, skb);
				mutex_unlock(&t->mutex);
				wake_up_interruptible(&t->readable_wq);
				return n;
			}
			kfree_skb(skb);
			mutex_unlock(&t->mutex);
			return n;
		}

		mutex_unlock(&t->mutex);

		if (filp->f_flags & O_NONBLOCK)
			return -EAGAIN;

		/*
		 * REA 0x1005d0: wait_event_interruptible on t->readable
		 * (task+0x68) while the skb list is empty.
		 */
		err = wait_event_interruptible(t->readable_wq,
					       !skb_queue_empty(&t->rxq));
		if (err)
			return -ERESTARTSYS;

		err = mutex_lock_interruptible(&t->mutex);
		if (err)
			return -ERESTARTSYS;
	}
}

__poll_t ovpn_poll(struct file *filp, struct poll_table_struct *wait)
{
	struct ovpn_task *t = filp->private_data;
	__poll_t mask;

	if (!t)
		return 0;

	mutex_lock(&t->mutex);
	if (wait)
		poll_wait(filp, &t->readable_wq, wait);

	mask = skb_queue_empty(&t->rxq) ? 0 : (POLLIN | POLLRDNORM);
	mutex_unlock(&t->mutex);

	return mask;
}

/*
 * ADD is special: if no session exists for add->fd one is created; otherwise
 * the new key material is installed as a pending key (rekey).  The 0x144
 * byte structure is copied back to user space afterwards because the kernel
 * fills in name, IPv4/IPv6 gateway and ifindex.
 */
long ovpn_fioctl(struct file *filp, unsigned int cmd, unsigned long arg)
{
	struct ovpn_task *t = filp->private_data;
	struct ovpn_ioc_add add;
	struct ovpn_ioc_mss mss;
	struct ovpn_ioc_ivproto ivp;
	struct ovpn_ioc_gidle idle;
	struct ovpn_socket *s;
	long ret;

	if (!t) {
		pr_info("ovpn_fioctl: no task\n");
		return -ENOTTY;
	}

	switch (cmd) {
	case OVPN_IOC_ADD:
		if (copy_from_user(&add, (void __user *)arg, sizeof(add)))
			return -EFAULT;

		s = ovpn_task_findsocket(t, add.fd);
		if (!s) {
			s = ovpn_socket_create(t, &add);
			if (!s) {
				pr_info("ovpn_fioctl: failed to ADD\n");
				return -EINVAL;
			}
			if (copy_to_user((void __user *)arg, &add, sizeof(add)))
				return -EFAULT;
			return 0;
		}

		ret = ovpn_socket_add_key(s, &add);
		if (ret) {
			ovpn_socket_destroy(s);
			return -EFAULT;
		}
		if (copy_to_user((void __user *)arg, &add, sizeof(add)) &&
		    net_ratelimit())
			pr_info("ovpn_fioctl: warning - copy_to_user failed\n");
		return 0;

	case OVPN_IOC_DEL:
		s = ovpn_task_findsocket(t, (u32)arg);
		if (!s) {
			pr_info("ovpn_fioctl: failed to DEL - no socket\n");
			return -ENOENT;
		}
		ovpn_socket_destroy(s);
		return 0;

	case OVPN_IOC_CHANGEMSS:
		if (copy_from_user(&mss, (void __user *)arg, sizeof(mss)))
			return -EFAULT;
		s = ovpn_task_findsocket(t, mss.id);
		if (!s) {
			pr_info("ovpn_fioctl: failed to CHANGEMSS - no socket\n");
			return -EINVAL;
		}
		ovpn_socket_set_mss(s, mss.mss);
		return 0;

	case OVPN_IOC_CHANGEIVPROTO:
		if (copy_from_user(&ivp, (void __user *)arg, sizeof(ivp)))
			return -EFAULT;
		s = ovpn_task_findsocket(t, ivp.id);
		if (!s) {
			pr_info("ovpn_fioctl: failed to CHANGEIVPROTO - no socket\n");
			return -EINVAL;
		}
		return ovpn_socket_set_iv_proto(s, &ivp);

	case OVPN_IOC_GIDLE:
		if (copy_from_user(&idle, (void __user *)arg, sizeof(idle)))
			return -EFAULT;
		s = ovpn_task_findsocket(t, idle.id);
		if (!s) {
			pr_info("ovpn_fioctl: failed to GIDLE - no socket\n");
			return -EINVAL;
		}
		/*
		 * REA 0x1008ac: (u32)((int)jiffies - (int)s->tx_idle) / 100.
		 * Units are centiseconds.
		 */
		idle.idle_tx = (u32)((int)jiffies - (int)s->tx_idle_jiffies) / 100;
		idle.idle_rx = (u32)((int)jiffies - (int)s->rx_idle_jiffies) / 100;
		if (copy_to_user((void __user *)arg, &idle, sizeof(idle)))
			return -EFAULT;
		return 0;

	default:
		return -ENOTTY;
	}
}
