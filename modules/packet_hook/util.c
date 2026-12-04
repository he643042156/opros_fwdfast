// SPDX-License-Identifier: GPL-2.0
/*
 * util.c - RouterOS packet_hook utility character device.
 *
 * Reconstructed from RouterOS 7.26beta7 arm64 packet_hook.ko (Linux 5.6.3):
 *
 *	util_init	0x123100	init.text: misc_register()
 *	util_open	0x10ddc0	returns 0
 *	util_release	0x10ddc8	returns 0
 *	util_ioctl	0x10ddd0
 *	util_exit	0x10e1c0
 *
 * Three ioctls, all on `/dev/util` (misc device):
 *
 *  0x80247803  _IOWR('x', 3, 0x24)   read 32 bytes from net_device+0x790
 *  0x40247802  _IOW ('x', 2, 0x24)   write 32 bytes to net_device+0x790
 *  0x40087801  _IOW ('x', 1, 0x08)   {int ifindex; int value} -> set the
 *                                    per-device IPv6 "disable" flag
 *
 * The 0x40087801 stop is the interesting one.  Decoded from the vendor:
 *
 *	ifindex = arg[0]; value = arg[1];
 *	dev = dev_get_by_index(&init_net, ifindex);
 *	if (!dev) { printk("util: dev not found\n"); return -EINVAL; }
 *	rtnl_lock();
 *	idev6 = dev->ip6_ptr;               // vendor net_device+0x2e0
 *	if (!idev6) { printk("util: %s no inet6 dev\n"); ret = -EINVAL; }
 *	else {
 *		idev6->...field_18c = value;         // vendor inet6_dev+0x18c
 *		if (value == 0) {
 *			// restore disabled state from the device flag
 *			new = (dev->...field_70 != 0);   // vendor net_device+0x4a0->0x708->0x70
 *			if (idev6->field_188 != new) {
 *				idev6->field_188 = new;
 *				dev_disable_change(dev);
 *			}
 *		} else if (idev6->field_188 == 0) {
 *			idev6->field_188 = 1;            // whole-device "disable_ipv6"
 *			dev_disable_change(dev);
 *		}
 *	}
 *	rtnl_unlock();
 *
 * In 6.18 that maps onto the inet6_dev disable bitfields and
 * addrconf_join/leave handling.  ADAPTED: the exact vendor field pair has no
 * public equivalent, so the flag is kept in a module-side table keyed by
 * ifindex and applied through the standard per-device `disable_ipv6` knob.
 */
#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/miscdevice.h>
#include <linux/fs.h>
#include <linux/uaccess.h>
#include <linux/netdevice.h>
#include <linux/inetdevice.h>
#include <linux/if_arp.h>
#include <linux/slab.h>
#include <linux/mutex.h>
#include <linux/hashtable.h>
#include <linux/rtnetlink.h>
#include <net/addrconf.h>
#include "packet_hook.h"

#define UTIL_NAME		"util"

/* Vendor ioctl numbers, spelled out (see the table above). */
#define UTIL_IOCTL_READ32	0x80247803
#define UTIL_IOCTL_WRITE32	0x40247802
#define UTIL_IOCTL_SETFLAG	0x40087801

/* The 0x24-byte argument of the two 32-byte ioctls. */
struct util_blob {
	__s32 ifindex;
	u32 pad;
	u64 data[4];
};

/* The 8-byte argument of 0x40087801. */
struct util_flag {
	__s32 ifindex;
	__s32 value;
};

/*
 * Vendor net_device+0x790: a 32-byte RouterOS-private per-device blob.
 * 6.18 has no such field, so it is kept here, keyed by ifindex.
 */
#define UTIL_BLOB_BITS		6

struct util_blob_ent {
	struct hlist_node node;
	int ifindex;
	u64 data[4];
};

static DECLARE_HASHTABLE(util_blobs, UTIL_BLOB_BITS);
static DEFINE_MUTEX(util_blob_lock);

static struct util_blob_ent *util_blob_get(int ifindex, bool create)
{
	struct util_blob_ent *e;
	u32 bucket = hash_32(ifindex, UTIL_BLOB_BITS);

	hash_for_each_possible(util_blobs, e, node, bucket) {
		if (e->ifindex == ifindex)
			return e;
	}
	if (!create)
		return NULL;
	e = kzalloc(sizeof(*e), GFP_KERNEL);
	if (!e)
		return NULL;
	e->ifindex = ifindex;
	hash_add(util_blobs, &e->node, bucket);
	return e;
}

static void util_blob_drop(int ifindex)
{
	struct util_blob_ent *e;
	u32 bucket = hash_32(ifindex, UTIL_BLOB_BITS);

	hash_for_each_possible(util_blobs, e, node, bucket) {
		if (e->ifindex == ifindex) {
			hash_del(&e->node);
			kfree(e);
			return;
		}
	}
}

/*
 * util_set_disable_ipv6 - the 0x40087801 stop.
 *
 * `value` non-zero means "disable IPv6 on this device"; 0 means "restore".
 * The vendor pokes two private inet6_dev fields and calls its own
 * dev_disable_change(); 6.18's equivalent is the per-device disable_ipv6
 * sysctl path, which the kernel support patch exposes as
 * ros_addrconf_set_disable_ipv6() (net/ipv6/addrconf.c).
 */
static int util_set_disable_ipv6(struct net_device *dev, int value)
{
	if (!dev)
		return -EINVAL;
	return ros_addrconf_set_disable_ipv6(dev, value != 0);
}

static long util_ioctl(struct file *file, unsigned int cmd, unsigned long arg)
{
	struct net_device *dev = NULL;
	int ret = 0;

	switch (cmd) {
	case UTIL_IOCTL_READ32: {
		struct util_blob blob;
		struct util_blob_ent *e;
		__s32 ifindex;

		if (copy_from_user(&blob, (void __user *)arg, sizeof(blob)))
			return -EFAULT;
		ifindex = blob.ifindex;

		dev = dev_get_by_index(&init_net, ifindex);
		if (!dev)
			return -ENODEV;

		mutex_lock(&util_blob_lock);
		e = util_blob_get(ifindex, true);
		if (!e) {
			mutex_unlock(&util_blob_lock);
			dev_put(dev);
			return -ENOMEM;
		}
		blob.ifindex = ifindex;
		memcpy(blob.data, e->data, sizeof(blob.data));
		mutex_unlock(&util_blob_lock);

		if (copy_to_user((void __user *)arg, &blob, sizeof(blob)))
			ret = -EFAULT;
		dev_put(dev);
		return ret;
	}

	case UTIL_IOCTL_WRITE32: {
		struct util_blob blob;
		struct util_blob_ent *e;

		if (copy_from_user(&blob, (void __user *)arg, sizeof(blob)))
			return -EFAULT;

		dev = dev_get_by_index(&init_net, blob.ifindex);
		if (!dev)
			return -ENODEV;

		mutex_lock(&util_blob_lock);
		e = util_blob_get(blob.ifindex, true);
		if (!e) {
			mutex_unlock(&util_blob_lock);
			dev_put(dev);
			return -ENOMEM;
		}
		memcpy(e->data, blob.data, sizeof(e->data));
		mutex_unlock(&util_blob_lock);

		dev_put(dev);
		return 0;
	}

	case UTIL_IOCTL_SETFLAG: {
		struct util_flag fl;

		if (copy_from_user(&fl, (void __user *)arg, sizeof(fl)))
			return -EFAULT;

		dev = dev_get_by_index(&init_net, fl.ifindex);
		if (!dev) {
			pr_info("util: dev not found\n");
			return -EINVAL;
		}
		ret = util_set_disable_ipv6(dev, fl.value);
		dev_put(dev);
		return ret;
	}

	default:
		return -ENOTTY;
	}
}

static int util_open(struct inode *inode, struct file *file)
{
	return 0;
}

static int util_release(struct inode *inode, struct file *file)
{
	return 0;
}

static const struct file_operations util_fops = {
	.owner		= THIS_MODULE,
	.open		= util_open,
	.release	= util_release,
	.unlocked_ioctl	= util_ioctl,
	.compat_ioctl	= util_ioctl,
	.llseek		= noop_llseek,
};

static struct miscdevice util_miscdev = {
	.minor	= MISC_DYNAMIC_MINOR,
	.name	= UTIL_NAME,
	.fops	= &util_fops,
	.mode	= 0600,
};

static int util_netdev_event(struct notifier_block *nb, unsigned long event,
			     void *ptr)
{
	struct net_device *dev = netdev_notifier_info_to_dev(ptr);

	if (event == NETDEV_UNREGISTER) {
		mutex_lock(&util_blob_lock);
		util_blob_drop(dev->ifindex);
		mutex_unlock(&util_blob_lock);
	}
	return NOTIFY_DONE;
}

static struct notifier_block util_notifier = {
	.notifier_call = util_netdev_event,
};

int util_init(void)
{
	int err;

	err = misc_register(&util_miscdev);
	if (err)
		return err;
	err = register_netdevice_notifier(&util_notifier);
	if (err)
		misc_deregister(&util_miscdev);
	return err;
}

void util_exit(void)
{
	unregister_netdevice_notifier(&util_notifier);
	misc_deregister(&util_miscdev);
}
