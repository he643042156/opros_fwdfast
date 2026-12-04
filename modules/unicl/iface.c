// SPDX-License-Identifier: GPL-2.0
/*
 * iface.c - hotspot interface table.
 *
 * Reconstructed from RouterOS 7.26beta7 unicl.ko (Linux 5.6.3):
 *	check_num_ifaces	0x101ab4
 *	find_first_iface	0x1017a8	(FUN_001017a8)
 *	find_iface_ifindex_nolock 0x1015d0	(FUN_001015d0)
 *	find_iface_ifindex_rlock	0x101c68
 *	find_iface_ifindex_wlock	0x101d18
 *	find_iface_srvid		0x101d50
 *	new_iface			0x101d98
 *	set_iface_cfg			0x102448
 *	remove_iface_wunlock		0x102750
 *	remove_all_ifaces		0x102830
 *	init_cli			0x10284c
 *	unicl_jhash			0x1016c8	(FUN_001016c8)
 *	unicl_dst_hash			0x101720	(FUN_00101720)
 *	unicl_src_hash			0x101808	(FUN_00101808)
 * plus the compiler-generated rwlock slowpath wrappers
 * (FUN_001004c8/fc/510/550, 0x101530/548/560/568/57c, 0x101758/76c,
 * 0x102d00/d14/d50/d88/da0/de0, 0x1028d8/e0/e8/f4) which are collapsed
 * into read_lock_bh()/write_lock_bh() on unicl_iftable_lock.
 */
#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/mm.h>		/* totalram_pages */
#include <linux/vmalloc.h>
#include <linux/random.h>
#include <linux/netdevice.h>
#include <net/net_namespace.h>
#include "unicl.h"

rwlock_t unicl_iftable_lock;				/* .bss+0x108 */
struct list_head unicl_ifindex_hash[16];		/* .bss+0x000 */
struct list_head unicl_srvid_hash[16];			/* .bss+0x110 */
u32 unicl_hash_seed;					/* .bss+0x100 */
u32 unicl_dst_buckets;					/* .bss+0x104 */
u32 unicl_iface_buckets;				/* .bss+0x210 */
int unicl_iface_count;					/* .bss+0x218 */
struct list_head *unicl_dst_table;			/* .bss+0x220 */

void iftable_write_lock(void)		/* FUN_0010176c / 0x102d14 */
{
	write_lock_bh(&unicl_iftable_lock);
}

void iftable_write_unlock(void)		/* FUN_00101628 / 0x102cd0 */
{
	write_unlock_bh(&unicl_iftable_lock);
}

/*
 * unicl_jhash - vendor address hash (FUN_001016c8).  A Jenkins-style
 * 32-bit finalizer; ported operation-for-operation from the decompiler
 * output so bucket distribution matches the vendor module.
 */
u32 unicl_jhash(u32 a, u32 b)				/* 0x1016c8 */
{
	u32 t = b >> 18 | b << 14;
	u32 n = -t;
	u32 x1 = ((a + b) ^ n) - (n >> 21 | t * 0xfffff800u);
	u32 x2 = (b ^ x1) - (x1 >> 7 | x1 * 0x2000000u);
	u32 x3 = (n ^ x2) - (x2 >> 16 | x2 * 0x10000u);
	u32 x4 = (x1 ^ x3) - (x3 >> 28 | x3 * 0x10u);
	u32 x5 = (x2 ^ x4) - (x4 >> 18 | x4 * 0x4000u);

	return (x3 ^ x5) - (x5 >> 8 | x5 * 0x1000000u);
}

/* unicl_dst_hash - rule hash bucket by client address (FUN_00101720). */
u32 unicl_dst_hash(u32 addr)				/* 0x101720 */
{
	return unicl_jhash(addr, unicl_hash_seed - 0x2152410du) %
	       unicl_dst_buckets;
}

/* unicl_src_hash - per-iface rule hash bucket (FUN_00101808). */
u32 unicl_src_hash(u32 addr)				/* 0x101808 */
{
	return unicl_jhash(addr, unicl_hash_seed - 0x2152410du) %
	       unicl_iface_buckets;
}

/*
 * init_cli - initialize the two 16-bucket interface hash tables
 * (vendor .bss DAT_001058b8 and DAT_001059c8).
 */
void init_cli(void)					/* 0x10284c */
{
	int i;

	for (i = 0; i < UNICL_SRVID_HASH_BUCKETS; i++) {
		INIT_LIST_HEAD(&unicl_ifindex_hash[i]);
		INIT_LIST_HEAD(&unicl_srvid_hash[i]);
	}
}

/*
 * check_num_ifaces - create or tear down the global tables depending on
 * whether any hotspot interface remains.  The table size is derived from
 * the machine's RAM exactly like the vendor code did by walking
 * node_states[]/NODE_DATA()->node_present_pages; we use totalram_pages,
 * which yields the same "4 bytes per present page" sizing.
 */
int check_num_ifaces(bool adding)			/* 0x101ab4 */
{
	unsigned long total, size;
	struct list_head *table;
	int i;

	if (unicl_iface_count > 0 ||
	    (unicl_dst_table != NULL) == adding)
		return 0;

	if (unicl_dst_table == NULL) {
		/* "3unicl: failed to allocate iphash_head: OOM" path uses
		 * the same doubling ladder as the vendor code. */
		size = 0x1000;
		for (i = 0; i < 5; i++) {
			total = totalram_pages() * 4;
			if (total < size + 0x4000)
				break;
			size <<= 1;
		}
		if (i == 5)
			size = 0x20000;

		printk("6unicl: creating tables before first iface (%lu hosts)\n",
		       size >> 2);
		unicl_dst_buckets = size >> 3;
		unicl_iface_buckets = unicl_dst_buckets;

		if (conntrack_init(size >> 2) < 0)
			return -12;

		unicl_dst_table = vmalloc(array_size(unicl_dst_buckets,
						     sizeof(struct list_head)));
		if (!unicl_dst_table) {
			printk("3unicl: failed to allocate iphash_head: OOM\n");
			conntrack_cleanup();
			return -12;
		}
		for (i = 0; i < unicl_dst_buckets; i++)
			INIT_LIST_HEAD(&unicl_dst_table[i]);

		get_random_bytes(&unicl_hash_seed, sizeof(unicl_hash_seed));
		register_hooks();
		return 0;
	}

	printk("unicl: removing tables after last iface\n");
	unregister_hooks();

	iftable_write_lock();
	table = unicl_dst_table;
	unicl_dst_table = NULL;
	iftable_write_unlock();

	vfree(table);
	conntrack_cleanup();
	return 0;
}

/*
 * find_iface_ifindex_nolock - raw ifindex hash walk (FUN_001015d0).
 * The negative-ifindex sign game of the vendor code (hashing
 * -(ifindex & 0xf) for negative values) is preserved.
 */
struct unicl_iface *find_iface_ifindex_nolock(int ifindex)	/* 0x1015d0 */
{
	int h = ifindex & 0xf;
	struct list_head *bucket;
	struct unicl_iface *iface;

	if (ifindex < 0)
		h = -((-ifindex) & 0xf);
	bucket = &unicl_ifindex_hash[h];

	list_for_each_entry(iface, bucket, ifindex_hash)
		if (iface->cfg.ifindex == ifindex)
			return iface;
	return NULL;
}

struct unicl_iface *find_iface_ifindex_rlock(int ifindex)	/* 0x101c68 */
{
	struct unicl_iface *iface;

	read_lock_bh(&unicl_iftable_lock);
	iface = find_iface_ifindex_nolock(ifindex);
	if (!iface)
		read_unlock_bh(&unicl_iftable_lock);
	return iface;
}

struct unicl_iface *find_iface_ifindex_wlock(int ifindex)	/* 0x101d18 */
{
	struct unicl_iface *iface;

	iftable_write_lock();
	iface = find_iface_ifindex_nolock(ifindex);
	if (!iface)
		iftable_write_unlock();
	return iface;
}

struct unicl_iface *find_iface_srvid(u32 srvid)		/* 0x101d50 */
{
	struct list_head *bucket = &unicl_srvid_hash[srvid & 0xf];
	struct unicl_iface *iface;

	list_for_each_entry(iface, bucket, srvid_hash)
		if (iface->cfg.srvid == srvid)
			return iface;
	return NULL;
}

/* find_first_iface - first interface of the srvid hash (FUN_001017a8). */
struct unicl_iface *find_first_iface(void)			/* 0x1017a8 */
{
	int i;

	iftable_write_lock();
	for (i = 0; i < UNICL_SRVID_HASH_BUCKETS; i++)
		if (!list_empty(&unicl_srvid_hash[i])) {
			struct unicl_iface *iface =
				list_first_entry(&unicl_srvid_hash[i],
						 struct unicl_iface,
						 srvid_hash);
			return iface;	/* leave table write-locked! */
		}
	iftable_write_unlock();
	return NULL;
}

/*
 * new_iface - UNICL_IOCTL_NEW_IF (0x40247501).  Returns 0 or -errno.
 * Vendor: 0x101d98.
 */
int new_iface(const struct unicl_iface_cfg *cfg)		/* 0x101d98 */
{
	struct unicl_iface *iface;
	struct net_device *dev;
	struct list_head *src_hash;
	int ret, i;
	struct list_head *table __maybe_unused;

	ret = check_num_ifaces(true);
	if (ret)
		return ret;

	src_hash = vmalloc(array_size(unicl_iface_buckets,
				      sizeof(struct list_head)));
	if (!src_hash) {
		printk("3unicl: new_iface: vmalloc failed\n");
		ret = -12;
		goto out_tables;
	}

	iface = kzalloc(sizeof(*iface), GFP_KERNEL);
	if (!iface) {
		printk("3unicl: new_iface: kmalloc failed\n");
		ret = -12;
		goto out_hash;
	}

	iftable_write_lock();
	if (find_iface_srvid(cfg->srvid) ||
	    find_iface_ifindex_nolock(cfg->ifindex)) {
		printk("unicl: new_iface %u:%d already exists\n",
		       cfg->srvid, cfg->ifindex);
		ret = -17;
		goto out_unlock;
	}

	dev = dev_get_by_index(&init_net, cfg->ifindex);
	if (!dev) {
		printk("unicl: new_iface: no net_device for ifindex %d\n",
		       cfg->ifindex);
		ret = -2;
		goto out_unlock;
	}

	iface->cfg = *cfg;
	iface->dev = dev;
	iface->src_hash = src_hash;
	for (i = 0; i < unicl_iface_buckets; i++)
		INIT_LIST_HEAD(&src_hash[i]);
	INIT_LIST_HEAD(&iface->rules);

	list_add(&iface->ifindex_hash,
		 &unicl_ifindex_hash[cfg->ifindex & 0xf]);
	list_add(&iface->srvid_hash, &unicl_srvid_hash[cfg->srvid & 0xf]);
	unicl_iface_count++;

	printk("6unicl: new_iface %u (total %d): ifindex=%d, arp=%u, "
	       "idle=%u, ping=%u, https=%u, proxy=%pI4:%u\n",
	       iface->cfg.srvid, unicl_iface_count, iface->cfg.ifindex,
	       iface->cfg.flags & UNICL_IF_F_ARP, iface->cfg.idle_timeout,
	       iface->cfg.ping_timeout, ntohs(iface->cfg.https_port),
	       &iface->cfg.proxy_addr, ntohs(iface->cfg.proxy_port));

	iftable_write_unlock();
	return 0;

out_unlock:
	iftable_write_unlock();
	kfree(iface);
out_hash:
	vfree(src_hash);
out_tables:
	check_num_ifaces(false);
	return ret;
}

/*
 * set_iface_cfg - UNICL_IOCTL_SET_IF (0x40247502).  Vendor 0x102448.
 * When the idle or ping timeout shrinks, every rule without its own
 * override gets its timers refreshed so the shorter limit applies.
 */
int set_iface_cfg(struct unicl_iface *iface,
		  const struct unicl_iface_cfg *cfg)		/* 0x102448 */
{
	u32 old_idle = iface->cfg.idle_timeout ?: 0xffffffffu;
	u32 old_ping = iface->cfg.ping_timeout ?: 0xffffffffu;
	u32 new_idle, new_ping, tmo_jiffies;
	unsigned long now, grace;
	struct unicl_rule *rule;

	if (iface->cfg.ifindex != cfg->ifindex) {
		printk("unicl: set_iface: ifindex cannot be changed\n");
		return -EINVAL;
	}

	new_idle = cfg->idle_timeout ?: 0xffffffffu;
	new_ping = cfg->ping_timeout ?: 0xffffffffu;
	iface->cfg = *cfg;

	if (new_idle < old_idle || new_ping < old_ping) {
		tmo_jiffies = cfg->ping_timeout * 100;
		if (tmo_jiffies < 0x17701)
			grace = tmo_jiffies > 12000 ? 6000 : tmo_jiffies >> 1;
		else
			grace = tmo_jiffies >> 4;
		now = jiffies - grace;

		list_for_each_entry(rule, &iface->rules, rules) {
			if (new_idle < old_idle &&
			    rule->cfg.idle_timeout == 0)
				rule_idle_expired(rule);
			if (new_ping < old_ping &&
			    rule->cfg.ping_timeout == 0) {
				if ((long)(grace - jiffies + rule->ping_last) < 0) {
					rule->stats.ping_grace = now;
					rule->ping_last = now;
				}
				rule_ping_expired(rule);
			}
		}
	}

	printk("6unicl: set_iface %u: ifindex=%d, arp=%u, idle=%u, ping=%u, "
	       "https=%u, proxy=%pI4:%u\n",
	       iface->cfg.srvid, iface->cfg.ifindex,
	       iface->cfg.flags & UNICL_IF_F_ARP, iface->cfg.idle_timeout,
	       iface->cfg.ping_timeout, ntohs(iface->cfg.https_port),
	       &iface->cfg.proxy_addr, ntohs(iface->cfg.proxy_port));
	return 0;
}

/*
 * remove_iface_wunlock - remove one interface; the caller holds the
 * iftable write lock and drops it here (vendor 0x102750).
 */
void remove_iface_wunlock(struct unicl_iface *iface)	/* 0x102750 */
{
	struct unicl_rule *rule, *rn;
	struct net_device *dev = iface->dev;
	struct list_head *src_hash = iface->src_hash;

	list_for_each_entry_safe(rule, rn, &iface->rules, rules)
		remove_nat_entry(rule);

	remove_iprequests(iface->cfg.srvid);

	list_del(&iface->srvid_hash);
	list_del(&iface->ifindex_hash);
	if (dev)
		dev_put(dev);
	unicl_iface_count--;
	printk("unicl: remove_iface %u (%d left)\n", iface->cfg.srvid,
	       unicl_iface_count);

	iftable_write_unlock();
	kfree(iface);
	vfree(src_hash);
	check_num_ifaces(false);
}

void remove_all_ifaces(void)				/* 0x102830 */
{
	struct unicl_iface *iface;

	while ((iface = find_first_iface()) != NULL)
		remove_iface_wunlock(iface);
}
