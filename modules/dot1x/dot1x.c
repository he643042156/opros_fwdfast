// SPDX-License-Identifier: GPL-2.0
/*
 * dot1x.c - 802.1X EAPOL fast-path filter.
 *
 * Reconstructed from RouterOS 7.26beta7 dot1x.ko (Linux 5.6.3):
 *	dot1x_unregister_global_rx	0x100368
 *	dot1x_rx			0x100548
 *	dot1x_fp_rx			0x1005a0
 *	dot1x_file_ioctl		0x100680
 *	init_module / cleanup_module	0x100d50 / 0x100d98
 *
 * The module exposes /dev/dot1x.  IOCTL SET adds an interface (and arms the
 * global RX hooks), IOCTL DEL removes it, IOCTL GET returns the last seen
 * source information.  Frames are dropped from the fast path unless they
 * are EAPOL (ethertype 0x888e) or the interface has the "accept all" flag.
 */
#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/miscdevice.h>
#include <linux/fs.h>
#include <linux/uaccess.h>
#include <linux/slab.h>
#include <linux/list.h>
#include <linux/mutex.h>
#include <linux/jiffies.h>
#include <linux/netdevice.h>
#include <linux/etherdevice.h>
#include <linux/if_ether.h>
#include "fwdfast.h"

#define DOT1X_IOCTL_SET	0x40107801	/* _IOW('x', 1, 16 bytes) */
#define DOT1X_IOCTL_DEL	0x40047802	/* _IOW('x', 2, 4 bytes)  */
#define DOT1X_IOCTL_GET	0xc00c7803	/* _IOWR('x', 3, 12 bytes) */

#define DOT1X_ETH_P_EAPOL	0x888e
#define DOT1X_REFRESH_MS	500

struct dot1x_cfg {
	__s32 ifindex;
	__u32 mark;
	__u16 proto;
	__u16 vlan;
	__u8 flags;		/* bit0: accept non-EAPOL frames */
	__u8 pad[3];
};

struct dot1x_if {
	struct list_head list;
	struct rcu_head rcu;
	__s32 ifindex;
	u8 mac[ETH_ALEN];
	u8 flags;
	u8 pad;
	u32 last_a;
	u16 last_b;
	u16 last_c;
	u8 last_d;
	unsigned long last_seen;
};

static LIST_HEAD(dot1x_list);
static DEFINE_MUTEX(dot1x_lock);
static bool dot1x_global_rx;

static struct dot1x_if *dot1x_find(__s32 ifindex)
{
	struct dot1x_if *e;

	list_for_each_entry(e, &dot1x_list, list) {
		if (e->ifindex == ifindex)
			return e;
	}
	return NULL;
}

/* Vendor FUN_001004a0: refresh last-seen info, filter EAPOL. */
static bool dot1x_should_drop(struct dot1x_if *e, const u8 *pkt)
{
	if (time_after(jiffies, e->last_seen +
		       msecs_to_jiffies(DOT1X_REFRESH_MS))) {
		e->last_a = *(const u32 *)(pkt + 6);
		e->last_b = *(const u16 *)(pkt + 10);
		e->last_c = *(const u16 *)(pkt + 12);
		e->last_d = *(const u8 *)(pkt + 14);
		e->last_seen = jiffies;
	}
	if (e->flags & 1)
		return false;
	return *(const __be16 *)(pkt + 12) != htons(DOT1X_ETH_P_EAPOL);
}

/* --------------------------------------------------------------------- */
/* RX hooks                                                              */

static int dot1x_rx(struct sk_buff *skb)
{
	struct dot1x_if *e;

	if (!skb->dev)
		return 0;
	mutex_lock(&dot1x_lock);
	e = dot1x_find(skb->dev->ifindex);
	if (e && dot1x_should_drop(e, skb_mac_header(skb))) {
		mutex_unlock(&dot1x_lock);
		kfree_skb(skb);
		return 1;
	}
	mutex_unlock(&dot1x_lock);
	return 0;
}

static long dot1x_fp_rx(struct net_device *dev, struct fp_buf *fpb)
{
	struct dot1x_if *e;
	unsigned int len = fp_buf_len(fpb);
	u8 *pkt = fp_buf_addr(fpb);

	if (!dev)
		return 0;
	mutex_lock(&dot1x_lock);
	e = dot1x_find(dev->ifindex);
	if (!e) {
		mutex_unlock(&dot1x_lock);
		return 0;
	}
	if (len < ETH_HLEN || dot1x_should_drop(e, pkt)) {
		mutex_unlock(&dot1x_lock);
		skb_bin_free_buffer(pkt);
		return -1;
	}
	mutex_unlock(&dot1x_lock);
	return 0;
}

static struct fp_rx_handler dot1x_rx_node = {
	.prio = 20,
	.handler = dot1x_rx,
};

static struct fp_handler dot1x_fp_handler = {
	.handler = dot1x_fp_rx,
	.prio = 20,
};

static void dot1x_unregister_global_rx(void)
{
	if (!dot1x_global_rx)
		return;
	unregister_rx_handler_ignorefastpath(&dot1x_rx_node);
	unregister_fast_path(&dot1x_fp_handler, NULL);
	dot1x_global_rx = false;
	pr_info("[dot1x] global rx handlers un-registered\n");
}

static void dot1x_register_global_rx(void)
{
	if (dot1x_global_rx)
		return;
	register_fast_path(&dot1x_fp_handler, NULL);
	register_rx_handler_ignorefastpath(&dot1x_rx_node);
	dot1x_global_rx = true;
	pr_info("[dot1x] global rx handlers registered\n");
}

/* --------------------------------------------------------------------- */
/* ioctl                                                                 */

static long dot1x_file_ioctl(struct file *file, unsigned int cmd,
			     unsigned long arg)
{
	struct dot1x_cfg cfg;
	struct dot1x_if *e, *new;
	struct net_device *dev;
	__s32 ifindex;
	int err = -EINVAL;

	if (cmd == DOT1X_IOCTL_SET) {
		if (copy_from_user(&cfg, (void __user *)arg, sizeof(cfg)))
			return -EFAULT;
		pr_info("[dot1x] IOCTL SET on ifidx: %d\n", cfg.ifindex);

		err = -ENODEV;
		dev = dev_get_by_index(&init_net, cfg.ifindex);
		if (!dev) {
			pr_info("[dot1x][ERR] iface index not found\n");
			return err;
		}
		dev_put(dev);

		new = kmalloc(sizeof(*new), GFP_KERNEL);
		if (!new) {
			pr_info("[dot1x][WARN] out of mem\n");
			return -ENOMEM;
		}
		memset(new, 0, sizeof(*new));
		new->ifindex = cfg.ifindex;
		new->flags = cfg.flags;
		new->last_seen = jiffies - msecs_to_jiffies(DOT1X_REFRESH_MS);

		mutex_lock(&dot1x_lock);
		e = dot1x_find(cfg.ifindex);
		if (e) {
			e->flags = cfg.flags;
			kfree(new);
		} else {
			list_add(&new->list, &dot1x_list);
		}
		dot1x_register_global_rx();
		mutex_unlock(&dot1x_lock);
		return 0;
	}

	if (cmd == DOT1X_IOCTL_DEL) {
		if (copy_from_user(&ifindex, (void __user *)arg, sizeof(ifindex)))
			return -EFAULT;
		pr_info("[dot1x] IOCTL DEL on ifidx: %d\n", ifindex);
		mutex_lock(&dot1x_lock);
		e = dot1x_find(ifindex);
		if (e) {
			list_del_rcu(&e->list);
			mutex_unlock(&dot1x_lock);
			synchronize_rcu();
			kfree(e);
		} else {
			mutex_unlock(&dot1x_lock);
		}
		mutex_lock(&dot1x_lock);
		if (list_empty(&dot1x_list))
			dot1x_unregister_global_rx();
		mutex_unlock(&dot1x_lock);
		return 0;
	}

	if (cmd == DOT1X_IOCTL_GET) {
		if (copy_from_user(&ifindex, (void __user *)arg, sizeof(ifindex)))
			return -EFAULT;
		mutex_lock(&dot1x_lock);
		e = dot1x_find(ifindex);
		if (!e) {
			mutex_unlock(&dot1x_lock);
			return -ENODEV;
		}
		cfg.ifindex = e->ifindex;
		cfg.mark = e->last_a;
		cfg.proto = e->last_b;
		cfg.vlan = e->last_c;
		cfg.flags = e->last_d;
		mutex_unlock(&dot1x_lock);
		if (copy_to_user((void __user *)arg, &cfg, sizeof(cfg)))
			return -EFAULT;
		return 0;
	}

	return err;
}

static const struct file_operations dot1x_fops = {
	.owner		= THIS_MODULE,
	.unlocked_ioctl	= dot1x_file_ioctl,
#ifdef CONFIG_COMPAT
	.compat_ioctl	= dot1x_file_ioctl,
#endif
};

static struct miscdevice dot1x_misc = {
	.minor	= MISC_DYNAMIC_MINOR,
	.name	= "dot1x",
	.fops	= &dot1x_fops,
};

static int __init dot1x_init(void)
{
	int err = misc_register(&dot1x_misc);

	if (err)
		pr_err("[dot1x][ERR] register miscdev failed\n");
	else
		pr_info("[dot1x] init ok\n");
	return err;
}

static void __exit dot1x_exit(void)
{
	struct dot1x_if *e, *tmp;

	misc_deregister(&dot1x_misc);
	mutex_lock(&dot1x_lock);
	dot1x_unregister_global_rx();
	list_for_each_entry_safe(e, tmp, &dot1x_list, list) {
		list_del_rcu(&e->list);
		kfree_rcu(e, rcu);
	}
	mutex_unlock(&dot1x_lock);
	synchronize_rcu();
	pr_info("[dot1x] exit ok\n");
}

module_init(dot1x_init);
module_exit(dot1x_exit);

MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("802.1X EAPOL fast-path filter (reconstructed from RouterOS dot1x.ko)");
