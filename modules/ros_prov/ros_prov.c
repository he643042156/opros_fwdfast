// SPDX-License-Identifier: GPL-2.0
/*
 * ros_prov - RouterOS 7.26 platform proc/sysfs providers for the
 * XG-040G-MD port (Airoha EN7581, kernel 6.18.60 #149).
 *
 * The official 7.26beta7 userspace reads four vendor kernel surfaces that
 * our 6.18 tree does not publish.  All four were recovered from the official
 * 7.26beta7 arm64 kernel image (work/kernel726/Image726.elf, sha256
 * 2c79f464b5857123443de79d5f8914e713441ae3d14deb6a0ffef4dc978baa86) and
 * from the official userspace consumers:
 *
 *  G17  /proc/net/arpn
 *       Vendor net/ipv4/arp.c registers both "arp" and "arpn"
 *       (Image726.elf 0x6ab320..0x6ab39c).  The shared show function
 *       (0x6ab948) prints the raw n->nud_state in the third column when the
 *       start wrapper passes the 0x10000 vendor flag (0x6ab3a0, arpn) and
 *       arp_state_to_flags() otherwise (0x6ab3c4, arp).  Header becomes
 *       "... HW type     State ..." for arpn; proxy entries print state 0x80
 *       (NUD_PERMANENT) with the fixed MAC 00:00:00:00:00:00.
 *       Consumer: nova/bin/net FUN_00050858 (REA corpus
 *       work/pseudocode_user/nova__bin__net/functions/0x50858.c): opens
 *       /proc/net/arpn, falls back to /proc/net/arp, fgets() the header,
 *       sscanf("%s %s %s %s %s %s"), parses token 3 with sscanf("0x%x") and
 *       tests (flags & 0xde) and (flags & 0xc2) -- i.e. NUD state bits.
 *
 *  G18  /sys/kernel/boot_part_size
 *       Vendor RouterBOARD NAND probe/attribute code (Image726.elf
 *       0x541634 show/store, 0x541698 show, 0x541754 layout, 0x5416f0
 *       sysfs_create_file_ns on kernel_kobj).  Show is sprintf("%d") with
 *       NO trailing newline; store is kstrtoull() and accepts only
 *       0x200000..0x1000000 (2 MiB..16 MiB), 0x40000 (256 KiB) aligned,
 *       while the RouterBOARD NAND object exists.  Consumers: libumsg
 *       nv::getMainPartSize (0x5eaa0), sbin/sysinit 0x17458, partd 0x1357c,
 *       sys2 0x1e5a4, lcdstat 0x2ddc8, installer 0x14194/0x29314/0x30fd4;
 *       installer 0x29314 is the writer (nv::writeFile).  All readers use
 *       atoi() and only test for non-zero.
 *
 *  G19  /sys/class/mtd/mtdN/written_sectors
 *       Vendor mtdcore increments a u64 at mtd_info+0x3b8 by ops->retlen in
 *       mtd_write_oob (Image726.elf 0x52b3a0..0x52b3ac); the sysfs show
 *       (0x52a990) prints "%llu\n" of written_bytes >> writesize_shift
 *       (mtd_info+0x30, 10 when zero).  Attribute mode 0444.  Consumers:
 *       sys2 0x1f304/0x1e5a4, sysinit 0x169d8, lcdstat 0x2ddc8,
 *       installer 0x30fd4, nandfix 0x10240 (strtoull sums mtd0..mtd19).
 *       Our counter uses the real mtd_write_oob retlen as well, so it stays
 *       zero on a RAM-only boot and only moves on genuine MTD writes.
 *
 *  G20  /sys/devices/virtual/net/<if>/ros_prbs and ros_phy_prbs
 *       Vendor ABI recovered from drivers/net/prestera_dx_mac.ko
 *       ros_prbs_show/ros_phy_prbs_show/ros_prbs_store (REA corpus
 *       work/module/prestera_dx_mac/functions/0x178cd0.c etc.): the file
 *       contains "%u %llu %llu %llu\n" (state, speed/clock, counter, counter)
 *       and store parses an int (0/1 = enable/disable, 2 = latch/query).
 *       Consumer: nova/bin/net 0x661b0 (write) and 0x6cfb0 (ifstream read of
 *       four tokens) via "/sys/devices/virtual/net/%s/ros_%sprbs" with the
 *       prefix selected between "phy_" and "" (strings at 0x18b418 /
 *       0x192099).  The official 7.26beta7 kernel image and every shipped
 *       .ko contain no ros_*prbs provider at all (byte search of
 *       Image726.elf and all 295 rootfs .ko: zero hits), i.e. official
 *       EN7581 behaviour is "file absent -> diagnostics unavailable".
 *       We therefore create the attributes only while a real PRBS backend is
 *       registered; without one, no file is created (faithful to official)
 *       and net's ifstream takes its clean ENOENT branch.  A selftest
 *       backend (module parameter prbs_selftest=1, never used on board)
 *       exists solely to verify the exact file format in QEMU.
 */

#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/init.h>
#include <linux/types.h>
#include <linux/err.h>
#include <linux/string.h>
#include <linux/atomic.h>
#include <linux/mutex.h>
#include <linux/slab.h>
#include <linux/list.h>
#include <linux/rculist.h>
#include <linux/rcupdate.h>
#include <linux/proc_fs.h>
#include <linux/seq_file.h>
#include <linux/namei.h>
#include <linux/kobject.h>
#include <linux/sysfs.h>
#include <linux/netdevice.h>
#include <linux/neighbour.h>
#include <net/arp.h>
#include <net/net_namespace.h>
#include <linux/if_arp.h>
#include <linux/mtd/mtd.h>
#include <linux/kprobes.h>
#include <asm/ptrace.h>

#define ROS_PROV_TAG "ros_prov: "

/* ---------------------------------------------------------------- G17 --- */

#define ROS_ARPN_HEADER \
	"IP address       HW type     State       HW address            Mask     Device\n"

static void ros_arpn_format_neigh(struct seq_file *seq, struct neighbour *n)
{
	char hbuf[3 * MAX_ADDR_LEN];
	char tbuf[16];
	struct net_device *dev = n->dev;
	int hatype = dev->type;
	int k, j;

	read_lock(&n->lock);
	for (k = 0, j = 0; k < (int)sizeof(hbuf) - 3 && j < dev->addr_len;
	     j++) {
		hbuf[k++] = hex_asc_hi(n->ha[j]);
		hbuf[k++] = hex_asc_lo(n->ha[j]);
		hbuf[k++] = ':';
	}
	if (k)
		--k;
	hbuf[k] = 0;

	snprintf(tbuf, sizeof(tbuf), "%pI4", n->primary_key);
	/* Vendor Image726.elf 0x6abae4 path: raw nud_state, %-17s MAC. */
	seq_printf(seq, "%-16s 0x%-10x0x%-10x%-17s     *        %s\n",
		   tbuf, hatype, n->nud_state, hbuf, dev->name);
	read_unlock(&n->lock);
}

static void ros_arpn_format_pneigh(struct seq_file *seq,
				   struct pneigh_entry *n)
{
	struct net_device *dev = n->dev;
	int hatype = dev ? dev->type : 0;
	char tbuf[16];

	snprintf(tbuf, sizeof(tbuf), "%pI4", n->key);
	/* Vendor 0x6ab9c0: arpn proxy rows carry state 0x80 (NUD_PERMANENT). */
	seq_printf(seq, "%-16s 0x%-10x0x%-10x%s     *        %s\n",
		   tbuf, hatype, NUD_PERMANENT, "00:00:00:00:00:00",
		   dev ? dev->name : "*");
}

static int ros_arpn_show(struct seq_file *seq, void *v)
{
	struct neigh_seq_state *state = seq->private;

	if (v == SEQ_START_TOKEN) {
		seq_puts(seq, ROS_ARPN_HEADER);
		return 0;
	}
	if (state->flags & NEIGH_SEQ_IS_PNEIGH)
		ros_arpn_format_pneigh(seq, v);
	else
		ros_arpn_format_neigh(seq, v);
	return 0;
}

static void *ros_arpn_start(struct seq_file *seq, loff_t *pos)
{
	return neigh_seq_start(seq, pos, &arp_tbl, NEIGH_SEQ_SKIP_NOARP);
}

static const struct seq_operations ros_arpn_seq_ops = {
	.start	= ros_arpn_start,
	.next	= neigh_seq_next,
	.stop	= neigh_seq_stop,
	.show	= ros_arpn_show,
};

static struct proc_dir_entry *ros_arpn_entry;
static int arpn;
module_param(arpn, int, 0444);
MODULE_PARM_DESC(arpn,
		 "1 = register /proc/net/arpn if roscompat.ko has not already done so (production image: roscompat owns it; default 0)");

static bool ros_proc_present(const char *path)
{
	struct path p;

	if (kern_path(path, LOOKUP_FOLLOW, &p))
		return false;
	path_put(&p);
	return true;
}

static int ros_arpn_init(void)
{
	if (!arpn) {
		/* roscompat.ko already provides /proc/net/arpn in the
		 * production image; proc_register() WARNs on duplicates, so
		 * never even attempt the registration unless asked. */
		pr_info(ROS_PROV_TAG "proc/net/arpn owned by roscompat (fallback disabled)\n");
		return 0;
	}
	if (ros_proc_present("/proc/net/arpn")) {
		pr_info(ROS_PROV_TAG "proc/net/arpn already present, deferring\n");
		return 0;
	}
	ros_arpn_entry = proc_create_net("arpn", 0444, init_net.proc_net,
					 &ros_arpn_seq_ops,
					 sizeof(struct neigh_seq_state));
	if (!ros_arpn_entry) {
		pr_warn(ROS_PROV_TAG "proc/net/arpn registration failed\n");
		return 0;
	}
	pr_info(ROS_PROV_TAG "proc/net/arpn registered (State view)\n");
	return 0;
}

static void ros_arpn_exit(void)
{
	if (ros_arpn_entry)
		proc_remove(ros_arpn_entry);
	ros_arpn_entry = NULL;
}

/* ---------------------------------------------------------------- G18 --- */

#define ROS_BOOT_PART_MIN	0x200000ULL	/* vendor 0x541634 */
#define ROS_BOOT_PART_MAX	0x1000000ULL
#define ROS_BOOT_PART_ALIGN	0x40000ULL

static u32 ros_boot_part_size;
static atomic_t ros_mtd_count = ATOMIC_INIT(0);
static struct kobj_attribute ros_boot_part_attr;

static ssize_t ros_boot_part_show(struct kobject *kobj,
				  struct kobj_attribute *attr, char *buf)
{
	/* Vendor 0x541698: sprintf(buf, "%d", value) -- no newline. */
	return sysfs_emit(buf, "%d", (int)ros_boot_part_size);
}

static ssize_t ros_boot_part_store(struct kobject *kobj,
				   struct kobj_attribute *attr,
				   const char *buf, size_t count)
{
	unsigned long long val;
	int ret;

	/* Vendor 0x541634: kstrtoull(buf, 0, &val); range+alignment checks;
	 * gated on the RouterBOARD NAND object being present.  Our analogue
	 * of that object is "at least one MTD device is registered".
	 */
	ret = kstrtoull(buf, 0, &val);
	if (ret)
		return ret;
	if (val < ROS_BOOT_PART_MIN || val > ROS_BOOT_PART_MAX)
		return -EINVAL;
	if (val & (ROS_BOOT_PART_ALIGN - 1))
		return -EINVAL;
	if (!atomic_read(&ros_mtd_count))
		return -EINVAL;
	ros_boot_part_size = (u32)val;
	return count;
}

static struct kobj_attribute ros_boot_part_attr =
	__ATTR(boot_part_size, 0644, ros_boot_part_show, ros_boot_part_store);

static int ros_boot_part_init(void)
{
	int ret = sysfs_create_file(kernel_kobj, &ros_boot_part_attr.attr);

	if (ret) {
		pr_warn(ROS_PROV_TAG "sysfs boot_part_size failed: %d\n", ret);
		return ret;
	}
	pr_info(ROS_PROV_TAG "sys/kernel/boot_part_size registered (0644, 0)\n");
	return 0;
}

static void ros_boot_part_exit(void)
{
	sysfs_remove_file(kernel_kobj, &ros_boot_part_attr.attr);
}

/* ---------------------------------------------------------------- G19 --- */

struct ros_mtd_prov {
	struct list_head list;
	struct rcu_head rcu;
	struct mtd_info *mtd;
	struct device_attribute dev_attr;
	atomic64_t bytes;
};

static LIST_HEAD(ros_mtd_list);
static DEFINE_MUTEX(ros_mtd_mutex);

static ssize_t ros_written_sectors_show(struct device *dev,
					struct device_attribute *attr,
					char *buf)
{
	struct ros_mtd_prov *e = container_of(attr, struct ros_mtd_prov,
					      dev_attr);
	unsigned int shift = READ_ONCE(e->mtd->writesize_shift);
	u64 bytes = (u64)atomic64_read(&e->bytes);

	if (!shift)
		shift = 10;	/* vendor 0x52a990 fallback */
	return sysfs_emit(buf, "%llu\n", bytes >> shift);
}

static struct ros_mtd_prov *ros_mtd_find(struct mtd_info *mtd)
{
	struct ros_mtd_prov *e;

	list_for_each_entry_rcu(e, &ros_mtd_list, list)
		if (e->mtd == mtd)
			return e;
	return NULL;
}

static void ros_mtd_add(struct mtd_info *mtd)
{
	struct ros_mtd_prov *e;

	e = kzalloc(sizeof(*e), GFP_KERNEL);
	if (!e)
		return;
	e->mtd = mtd;
	e->dev_attr.attr.name = "written_sectors";
	e->dev_attr.attr.mode = 0444;
	e->dev_attr.show = ros_written_sectors_show;
	atomic64_set(&e->bytes, 0);

	mutex_lock(&ros_mtd_mutex);
	list_add_rcu(&e->list, &ros_mtd_list);
	mutex_unlock(&ros_mtd_mutex);
	atomic_inc(&ros_mtd_count);

	if (device_create_file(&mtd->dev, &e->dev_attr)) {
		pr_warn(ROS_PROV_TAG "written_sectors mtd%d failed\n",
			mtd->index);
		mutex_lock(&ros_mtd_mutex);
		list_del_rcu(&e->list);
		mutex_unlock(&ros_mtd_mutex);
		atomic_dec(&ros_mtd_count);
		kfree(e);
		return;
	}
	pr_info(ROS_PROV_TAG "written_sectors on mtd%d (%s)\n",
		mtd->index, mtd->name);
}

static void ros_mtd_remove(struct mtd_info *mtd)
{
	struct ros_mtd_prov *e;

	mutex_lock(&ros_mtd_mutex);
	e = ros_mtd_find(mtd);
	if (e) {
		list_del_rcu(&e->list);
		atomic_dec(&ros_mtd_count);
	}
	mutex_unlock(&ros_mtd_mutex);
	if (!e)
		return;
	device_remove_file(&mtd->dev, &e->dev_attr);
	kfree_rcu(e, rcu);
}

static struct mtd_notifier ros_mtd_notifier = {
	.add	= ros_mtd_add,
	.remove	= ros_mtd_remove,
};

struct ros_wr_data {
	struct mtd_info *mtd;
	struct mtd_oob_ops *ops;
};

static int ros_mtd_write_entry(struct kretprobe_instance *ri,
			       struct pt_regs *regs)
{
	struct ros_wr_data *d = (struct ros_wr_data *)ri->data;

#if defined(CONFIG_ARM64)
	d->mtd = (struct mtd_info *)regs->regs[0];
	d->ops = (struct mtd_oob_ops *)regs->regs[2];
	return 0;
#else
	return -EINVAL;
#endif
}

static int ros_mtd_write_return(struct kretprobe_instance *ri,
				struct pt_regs *regs)
{
	struct ros_wr_data *d = (struct ros_wr_data *)ri->data;
	struct ros_mtd_prov *e;

	if (!d->mtd || !d->ops)
		return 0;
	rcu_read_lock();
	e = ros_mtd_find(d->mtd);
	if (e)
		atomic64_add((u64)READ_ONCE(d->ops->retlen), &e->bytes);
	rcu_read_unlock();
	return 0;
}

static struct kretprobe ros_mtd_krp = {
	.kp.symbol_name	= "mtd_write_oob",
	.entry_handler	= ros_mtd_write_entry,
	.handler	= ros_mtd_write_return,
	.data_size	= sizeof(struct ros_wr_data),
	.maxactive	= 64,
};

static int ros_mtd_init(void)
{
	int ret;

	register_mtd_user(&ros_mtd_notifier);

	ret = register_kretprobe(&ros_mtd_krp);
	if (ret) {
		pr_warn(ROS_PROV_TAG "mtd_write_oob kretprobe failed: %d "
			"(counter stays 0)\n", ret);
		return 0;
	}
	pr_info(ROS_PROV_TAG "mtd_write_oob accounting armed\n");
	return 0;
}

static void ros_mtd_exit(void)
{
	unregister_kretprobe(&ros_mtd_krp);
	/* Invokes ros_mtd_remove() for every present device. */
	unregister_mtd_user(&ros_mtd_notifier);
	synchronize_rcu();
}

/* ---------------------------------------------------------------- G20 --- */

struct ros_prov_prbs_ops {
	int (*read)(struct net_device *dev, bool phy, u32 *state,
		    u64 *speed, u64 *cnt2, u64 *cnt3);
	int (*write)(struct net_device *dev, bool phy, int value);
};

struct ros_prbs_dev;

struct ros_prbs_attr {
	struct device_attribute attr;
	struct ros_prbs_dev *pdev;
	bool phy;
};

struct ros_prbs_dev {
	struct list_head list;
	struct net_device *dev;
	const struct ros_prov_prbs_ops *ops;
	struct ros_prbs_attr prbs;
	struct ros_prbs_attr phy_prbs;
};

static LIST_HEAD(ros_prbs_list);
static DEFINE_MUTEX(ros_prbs_mutex);
static int prbs_selftest;

int ros_prov_prbs_register(struct net_device *dev,
			   const struct ros_prov_prbs_ops *ops);
void ros_prov_prbs_unregister(struct net_device *dev);
module_param(prbs_selftest, int, 0444);
MODULE_PARM_DESC(prbs_selftest,
		 "1 = create synthetic ros_prbs/ros_phy_prbs entries for QEMU ABI verification only (never on board)");

static ssize_t ros_prbs_show_common(struct device *dev,
				    struct device_attribute *attr, char *buf)
{
	struct ros_prbs_attr *ra = container_of(attr, struct ros_prbs_attr,
						attr);
	struct ros_prbs_dev *p = ra->pdev;
	u32 state = 0;
	u64 speed = 0, c2 = 0, c3 = 0;
	int ret;

	if (!p->ops || !p->ops->read)
		return -ENODEV;
	ret = p->ops->read(p->dev, ra->phy, &state, &speed, &c2, &c3);
	if (ret)
		return ret;
	/* Vendor prestera_dx_mac ros_prbs_show/ros_phy_prbs_show:
	 * sprintf("%u %llu %llu %llu\n", ...).
	 */
	return sysfs_emit(buf, "%u %llu %llu %llu\n", state, speed, c2, c3);
}

static ssize_t ros_prbs_store_common(struct device *dev,
				     struct device_attribute *attr,
				     const char *buf, size_t count)
{
	struct ros_prbs_attr *ra = container_of(attr, struct ros_prbs_attr,
						attr);
	struct ros_prbs_dev *p = ra->pdev;
	int value, ret;

	/* Vendor ros_prbs_store: sscanf(buf, "%d\n", &value). */
	ret = kstrtoint(buf, 0, &value);
	if (ret)
		return ret;
	if (!p->ops || !p->ops->write)
		return -ENODEV;
	ret = p->ops->write(p->dev, ra->phy, value);
	return ret ? ret : count;
}

static int ros_prbs_selftest_read(struct net_device *dev, bool phy,
				  u32 *state, u64 *speed, u64 *c2, u64 *c3)
{
	*state = 1;
	*speed = phy ? 1250000000ULL : 1000000000ULL;
	*c2 = 0;
	*c3 = 0;
	return 0;
}

static int ros_prbs_selftest_write(struct net_device *dev, bool phy, int value)
{
	return 0;
}

static const struct ros_prov_prbs_ops ros_prbs_selftest_ops = {
	.read	= ros_prbs_selftest_read,
	.write	= ros_prbs_selftest_write,
};

static int ros_prbs_attach_locked(struct net_device *dev,
				  const struct ros_prov_prbs_ops *ops)
{
	struct ros_prbs_dev *p;
	int ret;

	list_for_each_entry(p, &ros_prbs_list, list)
		if (p->dev == dev)
			return -EEXIST;
	p = kzalloc(sizeof(*p), GFP_KERNEL);
	if (!p)
		return -ENOMEM;
	p->dev = dev;
	p->ops = ops;
	p->prbs.pdev = p;
	p->prbs.phy = false;
	p->prbs.attr.attr.name = "ros_prbs";
	p->prbs.attr.attr.mode = 0644;
	p->prbs.attr.show = ros_prbs_show_common;
	p->prbs.attr.store = ros_prbs_store_common;
	p->phy_prbs.pdev = p;
	p->phy_prbs.phy = true;
	p->phy_prbs.attr.attr.name = "ros_phy_prbs";
	p->phy_prbs.attr.attr.mode = 0644;
	p->phy_prbs.attr.show = ros_prbs_show_common;
	p->phy_prbs.attr.store = ros_prbs_store_common;

	ret = device_create_file(&dev->dev, &p->prbs.attr);
	if (ret)
		goto err_free;
	ret = device_create_file(&dev->dev, &p->phy_prbs.attr);
	if (ret)
		goto err_remove;
	list_add(&p->list, &ros_prbs_list);
	return 0;

err_remove:
	device_remove_file(&dev->dev, &p->prbs.attr);
err_free:
	kfree(p);
	return ret;
}

static void ros_prbs_detach_locked(struct net_device *dev)
{
	struct ros_prbs_dev *p, *tmp;

	list_for_each_entry_safe(p, tmp, &ros_prbs_list, list) {
		if (p->dev != dev)
			continue;
		list_del(&p->list);
		device_remove_file(&dev->dev, &p->prbs.attr);
		device_remove_file(&dev->dev, &p->phy_prbs.attr);
		kfree(p);
		return;
	}
}

/**
 * ros_prov_prbs_register - attach a real PRBS backend to a net_device
 * @dev: net_device whose /sys/devices/virtual/net/<if>/ros*prbs files appear
 * @ops: read/write callbacks; both may be NULL (entries then return -ENODEV)
 *
 * Exported for a future EN7581 serdes/PHY PRBS driver.  The official
 * 7.26beta7 image has no such driver, so nothing calls this today.
 */
int ros_prov_prbs_register(struct net_device *dev,
			   const struct ros_prov_prbs_ops *ops)
{
	int ret;

	if (!dev || !ops)
		return -EINVAL;
	mutex_lock(&ros_prbs_mutex);
	ret = ros_prbs_attach_locked(dev, ops);
	mutex_unlock(&ros_prbs_mutex);
	return ret;
}
EXPORT_SYMBOL_GPL(ros_prov_prbs_register);

void ros_prov_prbs_unregister(struct net_device *dev)
{
	if (!dev)
		return;
	mutex_lock(&ros_prbs_mutex);
	ros_prbs_detach_locked(dev);
	mutex_unlock(&ros_prbs_mutex);
}
EXPORT_SYMBOL_GPL(ros_prov_prbs_unregister);

static int ros_prbs_netdev_event(struct notifier_block *nb,
				 unsigned long event, void *ptr)
{
	struct net_device *dev = netdev_notifier_info_to_dev(ptr);

	if (event == NETDEV_REGISTER) {
		if (prbs_selftest) {
			mutex_lock(&ros_prbs_mutex);
			ros_prbs_attach_locked(dev, &ros_prbs_selftest_ops);
			mutex_unlock(&ros_prbs_mutex);
			pr_info(ROS_PROV_TAG "selftest ros_prbs on %s\n",
				dev->name);
		}
	} else if (event == NETDEV_UNREGISTER) {
		mutex_lock(&ros_prbs_mutex);
		ros_prbs_detach_locked(dev);
		mutex_unlock(&ros_prbs_mutex);
	}
	return NOTIFY_DONE;
}

static struct notifier_block ros_prbs_netdev_nb = {
	.notifier_call = ros_prbs_netdev_event,
};

static int ros_prbs_init(void)
{
	int ret = register_netdevice_notifier(&ros_prbs_netdev_nb);

	if (ret) {
		pr_warn(ROS_PROV_TAG "netdev notifier failed: %d\n", ret);
		return ret;
	}
	if (prbs_selftest)
		pr_info(ROS_PROV_TAG "PRBS selftest mode: synthetic entries\n");
	else
		pr_info(ROS_PROV_TAG "PRBS: no backend, no entries (official parity)\n");
	return 0;
}

static void ros_prbs_exit(void)
{
	struct ros_prbs_dev *p, *tmp;

	unregister_netdevice_notifier(&ros_prbs_netdev_nb);
	mutex_lock(&ros_prbs_mutex);
	list_for_each_entry_safe(p, tmp, &ros_prbs_list, list) {
		list_del(&p->list);
		device_remove_file(&p->dev->dev, &p->prbs.attr);
		device_remove_file(&p->dev->dev, &p->phy_prbs.attr);
		kfree(p);
	}
	mutex_unlock(&ros_prbs_mutex);
}

/* --------------------------------------------------------------- init --- */

static int __init ros_prov_init(void)
{
	int ret;

	ret = ros_arpn_init();
	if (ret)
		return ret;
	ret = ros_boot_part_init();
	if (ret)
		goto err_arpn;
	ret = ros_mtd_init();
	if (ret)
		goto err_boot;
	ret = ros_prbs_init();
	if (ret)
		goto err_mtd;
	pr_info(ROS_PROV_TAG "ready (arpn/boot_part_size/written_sectors/prbs)\n");
	return 0;

err_mtd:
	ros_mtd_exit();
err_boot:
	ros_boot_part_exit();
err_arpn:
	ros_arpn_exit();
	return ret;
}

static void __exit ros_prov_exit(void)
{
	ros_prbs_exit();
	ros_mtd_exit();
	ros_boot_part_exit();
	ros_arpn_exit();
	pr_info(ROS_PROV_TAG "unloaded\n");
}

module_init(ros_prov_init);
module_exit(ros_prov_exit);

MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("RouterOS 7.26 platform proc/sysfs providers (arpn, boot_part_size, written_sectors, ros_*prbs)");
MODULE_AUTHOR("XG-040G-MD fwdfast project");
