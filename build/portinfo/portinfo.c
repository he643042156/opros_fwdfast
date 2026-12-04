// SPDX-License-Identifier: GPL-2.0
/*
 * portinfo - report RouterOS port-capability flags through ETHTOOL_GDRVINFO.
 *
 * RouterOS 7.26 /nova/bin/net asks every adopted ethernet port for
 * ETHTOOL_GDRVINFO (SIOCETHTOOL, cmd 3).  If the driver fills
 * drvinfo.reserved2 with the vendor magic 0xafaf4554, net copies the two
 * following u32 words into the interface object:
 *
 *   reserved2[0] = 0xafaf4554      magic
 *   reserved2[4] = capabilities    -> iface+0xc4 in net
 *   reserved2[8] = extra value     -> iface+0xf8 in net
 *
 * The capability word decides whether net builds the internal port-info
 * object at iface+0x154:
 *
 *   bit 0 (0x00000001)  single-lane cage, type 0
 *   bit 6 (0x00000040)  single-lane cage, type 0
 *   bit 11(0x00000800)  single-lane cage, type 0
 *   bits 0x21400        QSFP split port, type 1/2
 *   bit 9 (0x00000200)  instantiates the PON in-band control receiver
 *
 * The /interface/ethernet/pon object is created only for a type-0
 * port-info object, and only when nv::hasPackage("pon") is true.  This
 * module is the QEMU (and later board) shim that supplies the magic; it
 * is our own component and does not modify any official file.
 *
 * The ethtool_ops tables are const and shared between ports of one
 * driver, so we install a copy per unique table with get_drvinfo
 * replaced; every other callback still points at the original.
 *
 * Debug helper: with pon_scan=1 the module waits 12 s after the first
 * GDRVINFO call, finds the "net" task and walks its address space for
 * the live PonTrex object (vtable 0x1a71f0, +0x5c/+0x60 = "drivers/" and
 * "trex"), then dumps the 20-byte module-vector elements and resolves
 * their string pointers.  access_process_vm() is GPL-exported.
 */
#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/netdevice.h>
#include <linux/rtnetlink.h>
#include <linux/ethtool.h>
#include <linux/string.h>
#include <linux/unaligned.h>
#include <linux/atomic.h>
#include <linux/sched/signal.h>
#include <linux/sched/task.h>
#include <linux/workqueue.h>
#include <linux/mm.h>
#include <linux/slab.h>
#include <linux/rcupdate.h>
#include <linux/delay.h>

#define ROS_GDRVINFO_MAGIC	0xafaf4554u
#define MAX_OPS_PAIRS		8
#define PON_VTABLE_RUNTIME	0x1a71f0u
#define PON_VTABLE_INIT		0x1a717cu
#define PON_DRIVERS_STR		0x00189234u
#define PON_TREX_STR		0x0018923du

static unsigned int flags = 0x1;
module_param(flags, uint, 0644);
MODULE_PARM_DESC(flags, "Capability word reported to RouterOS net (default 0x1)");

#ifndef PORTINFO_DEFAULT_IFNAME
#define PORTINFO_DEFAULT_IFNAME ""
#endif

static char *ifname = PORTINFO_DEFAULT_IFNAME;
module_param(ifname, charp, 0644);
MODULE_PARM_DESC(ifname, "Only hook this netdev (empty: all eth*)");

static unsigned int extra;
module_param(extra, uint, 0644);
MODULE_PARM_DESC(extra, "Extra vendor word reported at reserved2[8] (iface+0xf8)");

#ifndef PORTINFO_DEFAULT_SCAN
#define PORTINFO_DEFAULT_SCAN true
#endif

static bool pon_scan = PORTINFO_DEFAULT_SCAN;
module_param(pon_scan, bool, 0444);
MODULE_PARM_DESC(pon_scan, "Dump the live PonTrex module vector from net memory");

static unsigned long scan_start = 0x1000000;
module_param(scan_start, ulong, 0444);
static unsigned long scan_end = 0x2000000;
module_param(scan_end, ulong, 0444);

struct ops_pair {
	const struct ethtool_ops *orig;
	struct ethtool_ops copy;
};

static struct ops_pair pairs[MAX_OPS_PAIRS];
static int npairs;
static unsigned int hooked;

static struct workqueue_struct *pon_wq;
static struct delayed_work pon_work;
static atomic_t scan_queued = ATOMIC_INIT(0);

static const struct ethtool_ops *ros_orig_of(const struct net_device *dev)
{
	int i;

	for (i = 0; i < npairs; i++)
		if (dev->ethtool_ops == &pairs[i].copy)
			return pairs[i].orig;
	return NULL;
}

/* ---- live PonTrex introspection (debug) ---------------------------- */

static int read_va(struct task_struct *t, unsigned long va, void *buf, int len)
{
	int n = access_process_vm(t, va, buf, len, 0);

	return n < 0 ? -EFAULT : n;
}

static void dump_val(struct task_struct *t, u32 va)
{
	u32 len = 0;
	char b[65];

	if (read_va(t, va, &b, 64) < 8) {
		pr_info("      %#010x: <unreadable>\n", va);
		return;
	}
	b[64] = 0;

	/* Raw C string at va? */
	if ((unsigned char)b[0] >= 32 && (unsigned char)b[0] < 127) {
		pr_info("      %#010x: \"%s\"\n", va, b);
		return;
	}

	/* RouterOS string block: u32 len, chars at +4. */
	len = *(u32 *)b;
	if (len > 0 && len <= 64 && read_va(t, va + 4, b, len) == len) {
		b[len] = 0;
		pr_info("      %#010x: ROS string[%u] \"%s\"\n", va, len, b);
		return;
	}
	pr_info("      %#010x: <unknown>\n", va);
}

static void cstr_va(struct task_struct *t, u32 va, char *out, size_t outsz)
{
	char b[65];
	size_t n;

	out[0] = 0;
	if (!va || read_va(t, va, b, 64) < 2)
		return;
	b[64] = 0;
	/* Prefer a raw C string. */
	if ((unsigned char)b[0] >= 32 && (unsigned char)b[0] < 127) {
		n = strnlen(b, 64);
		if (n >= outsz)
			n = outsz - 1;
		memcpy(out, b, n);
		out[n] = 0;
		return;
	}
	/* Else RouterOS string block. */
	{
		u32 len = *(u32 *)b;

		if (len > 0 && len <= 60 && read_va(t, va + 4, b, len) == len) {
			b[len] = 0;
			n = len;
			if (n >= outsz)
				n = outsz - 1;
			memcpy(out, b, n);
			out[n] = 0;
		}
	}
}

static void scan_elements(struct task_struct *t, u32 begin, u32 end, u32 s56,
			  u32 s60)
{
	unsigned int count = (end - begin) / 20;
	char s_drv[80], s_base[80];
	unsigned int i;
	u32 *el;

	if (end <= begin || count == 0 || count > 64) {
		pr_info("portinfo: odd module vector %#x..%#x\n", begin, end);
		return;
	}
	el = kmalloc(count * 20, GFP_KERNEL);
	if (!el)
		return;
	if (read_va(t, begin, el, count * 20) != (int)(count * 20)) {
		pr_info("portinfo: cannot read module vector\n");
		kfree(el);
		return;
	}
	cstr_va(t, s56, s_drv, sizeof(s_drv));
	cstr_va(t, s60, s_base, sizeof(s_base));
	pr_info("portinfo: module vector %u entries (prefix '%s' base '%s')\n",
		count, s_drv, s_base);

	for (i = 0; i < count; i++) {
		u32 *e = &el[i * 5];
		char p0[80] = "", p1[80] = "", p2[80] = "";
		char first[256] = "", fin[320] = "";
		u8 flag = (e[4] >> 0) & 0xff;

		cstr_va(t, e[0], p0, sizeof(p0));
		cstr_va(t, e[1], p1, sizeof(p1));
		cstr_va(t, e[2], p2, sizeof(p2));
		pr_info("portinfo: elem%u: %08x %08x %08x %u %u\n", i,
			e[0], e[1], e[2], e[3], e[4]);
		pr_info("    p0='%s' p1='%s' p2='%s'\n", p0, p1, p2);
		dump_val(t, e[0]);
		dump_val(t, e[1]);
		dump_val(t, e[2]);

		/* Reconstruct the loadAll() path builder for this entry. */
		snprintf(first, sizeof(first), "%s%s/%s", s_drv, s_base, p0);
		if (flag) {
			if (p1[0])
				snprintf(fin, sizeof(fin), "%s%s_%s.ko",
					 first, s_base, p1);
			else
				snprintf(fin, sizeof(fin), "%s%s.ko",
					 first, s_base);
		} else {
			snprintf(fin, sizeof(fin), "%s%s.ko", first, p1);
		}
		pr_info("    guess path: /lib/modules/6.18.60/%s\n", fin);
	}
	kfree(el);
}

static struct task_struct *find_net_task(void)
{
	struct task_struct *p, *ret = NULL;

	rcu_read_lock();
	for_each_process(p) {
		if (strcmp(p->comm, "net") == 0) {
			get_task_struct(p);
			ret = p;
			break;
		}
	}
	rcu_read_unlock();
	return ret;
}

static void pon_scan_work(struct work_struct *w)
{
	struct task_struct *t;
	u8 *pg;
	unsigned long va;
	int found = 0;

	t = find_net_task();
	if (!t) {
		pr_info("portinfo: scan: no net task\n");
		return;
	}
	pg = kmalloc(0x1000, GFP_KERNEL);
	if (!pg) {
		put_task_struct(t);
		return;
	}
	pr_info("portinfo: scan net pid=%d va=%#lx..%#lx\n", t->pid,
		scan_start, scan_end);
	for (va = scan_start; va < scan_end && !found; va += 0x1000) {
		int r = read_va(t, va, pg, 0x1000);
		int off;

		if (r < 0xc0)
			continue;
		for (off = 0; off + 0xc0 <= r; off += 4) {
			u32 *o = (u32 *)(pg + off);
			u32 beg, end;

			if (o[0] != PON_VTABLE_RUNTIME &&
			    o[0] != PON_VTABLE_INIT)
				continue;
			if (o[0x5c / 4] != PON_DRIVERS_STR ||
			    o[0x60 / 4] != PON_TREX_STR)
				continue;
			pr_info("portinfo: PonTrex @ va=%#lx\n", va + off);
			{
				int i;

				for (i = 0; i < 0x30; i += 4)
					pr_info("    +%02x: %08x\n", i, o[i / 4]);
			}
			beg = o[0x54 / 4];
			end = o[0x58 / 4];
			pr_info("    vector: %#x..%#x\n", beg, end);
			scan_elements(t, beg, end, o[0x5c / 4],
				      o[0x60 / 4]);
			found = 1;
			break;
		}
	}
	if (!found)
		pr_info("portinfo: scan: PonTrex not found\n");
	kfree(pg);
	put_task_struct(t);
}

/* ---- ethtool hook -------------------------------------------------- */

static atomic_t drvinfo_calls = ATOMIC_INIT(0);

static void ros_get_drvinfo(struct net_device *dev,
			    struct ethtool_drvinfo *info)
{
	const struct ethtool_ops *orig = ros_orig_of(dev);
	int n = atomic_inc_return(&drvinfo_calls);

	if (orig && orig->get_drvinfo)
		orig->get_drvinfo(dev, info);

	put_unaligned(ROS_GDRVINFO_MAGIC, (u32 *)(info->reserved2 + 0));
	put_unaligned(flags, (u32 *)(info->reserved2 + 4));
	put_unaligned(extra, (u32 *)(info->reserved2 + 8));

	if (n <= 8)
		pr_info("portinfo: get_drvinfo #%d dev=%s cmd=%u driver='%s' -> flags=%#x\n",
			n, dev->name, info->cmd, info->driver, flags);

	if (pon_scan && pon_wq && atomic_xchg(&scan_queued, 1) == 0) {
		pr_info("portinfo: scheduling PonTrex memory scan\n");
		queue_delayed_work(pon_wq, &pon_work, 12 * HZ);
	}
}

static bool ros_match(const struct net_device *dev)
{
	if (!dev)
		return false;
	if (ifname && ifname[0])
		return strcmp(dev->name, ifname) == 0;
	return strncmp(dev->name, "eth", 3) == 0;
}

static const struct ethtool_ops *ros_copy_of(const struct ethtool_ops *orig)
{
	int i;

	for (i = 0; i < npairs; i++)
		if (pairs[i].orig == orig)
			return &pairs[i].copy;
	if (npairs >= MAX_OPS_PAIRS)
		return NULL;
	pairs[npairs].orig = orig;
	pairs[npairs].copy = *orig;
	pairs[npairs].copy.get_drvinfo = ros_get_drvinfo;
	return &pairs[npairs++].copy;
}

static void ros_hook_dev(struct net_device *dev)
{
	const struct ethtool_ops *copy;

	if (!ros_match(dev) || !dev->ethtool_ops)
		return;
	if (ros_orig_of(dev))
		return;
	copy = ros_copy_of(dev->ethtool_ops);
	if (!copy) {
		pr_warn("portinfo: too many distinct ethtool_ops tables\n");
		return;
	}
	dev->ethtool_ops = copy;
	hooked++;
	pr_info("portinfo: hooked %s flags=%#x extra=%#x magic=%#x\n",
		dev->name, flags, extra, ROS_GDRVINFO_MAGIC);
}

static void ros_unhook_dev(struct net_device *dev)
{
	const struct ethtool_ops *orig = ros_orig_of(dev);

	if (orig)
		dev->ethtool_ops = orig;
}

static int ros_netdev_event(struct notifier_block *nb, unsigned long event,
			    void *ptr)
{
	struct net_device *dev = netdev_notifier_info_to_dev(ptr);

	switch (event) {
	case NETDEV_REGISTER:
		ros_hook_dev(dev);
		break;
	case NETDEV_UNREGISTER:
		ros_unhook_dev(dev);
		break;
	}
	return NOTIFY_DONE;
}

static struct notifier_block ros_nb = {
	.notifier_call = ros_netdev_event,
};

static int __init portinfo_init(void)
{
	struct net_device *dev;

	pr_info("portinfo: loading (flags=%#x extra=%#x ifname='%s' pon_scan=%d)\n",
		flags, extra, ifname ? ifname : "", pon_scan);
	if (pon_scan) {
		pon_wq = alloc_ordered_workqueue("portinfo_scan", 0);
		if (!pon_wq) {
			pr_warn("portinfo: cannot allocate scan workqueue\n");
			pon_scan = false;
		} else {
			INIT_DELAYED_WORK(&pon_work, pon_scan_work);
		}
	}
	register_netdevice_notifier(&ros_nb);
	rtnl_lock();
	for_each_netdev(&init_net, dev)
		ros_hook_dev(dev);
	rtnl_unlock();
	pr_info("portinfo: %u port(s) hooked\n", hooked);
	return 0;
}

static void __exit portinfo_exit(void)
{
	struct net_device *dev;

	unregister_netdevice_notifier(&ros_nb);
	rtnl_lock();
	for_each_netdev(&init_net, dev)
		ros_unhook_dev(dev);
	rtnl_unlock();
	if (pon_wq) {
		cancel_delayed_work_sync(&pon_work);
		destroy_workqueue(pon_wq);
	}
	pr_info("portinfo: unloaded\n");
}

module_init(portinfo_init);
module_exit(portinfo_exit);

MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("RouterOS ethtool GDRVINFO port-capability shim");
