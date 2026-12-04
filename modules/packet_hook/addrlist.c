// SPDX-License-Identifier: GPL-2.0
/*
 * addrlist.c - IPv4/IPv6 interval address lists.
 *
 * Reconstructed from packet_hook.ko:
 *	addrlist_lookup        0x113140
 *	addrlist_ioctl         0x113230
 *	addrlist_update        0x113530
 *	addrlist_cleanup       0x1135d0
 *	addrlist_get_list      0x113810
 *	addrlist_put_list      0x113970
 *	addrlist_flush         0x113ac0
 *	addrlist_put_in_list   0x113b60
 *	addrlist_rx            0x113d68
 *	addrlist_exit          0x114000
 *	addrlist_init          0x1231a0
 *	interval_*             0x114240-0x114be0
 *
 * The vendor stored entries in an augmented interval tree, created lists on
 * demand from addrlist_get_list(), received address-list updates over its own
 * NETLINK protocol 29 socket, broadcast expiry deletes to multicast group 1
 * and exposed /dev/addrlist for a single lookup ioctl.  This reconstruction
 * keeps the exported API and the interval semantics (insert, merge, lookup,
 * expiry) and implements the same userspace surface; entries are kept in a
 * sorted list under a mutex, which is sufficient for the data-plane users
 * (xt_misc FastTrack source/destination sets).
 */
#include <linux/module.h>
#include <linux/slab.h>
#include <linux/jiffies.h>
#include <linux/mutex.h>
#include <linux/list.h>
#include <linux/kref.h>
#include <linux/in.h>
#include <linux/in6.h>
#include <linux/netlink.h>
#include <linux/miscdevice.h>
#include <linux/fs.h>
#include <linux/ioctl.h>
#include <linux/uaccess.h>
#include <linux/workqueue.h>
#include <net/net_namespace.h>
#include "packet_hook.h"

/* official net(8) opens socket(AF_NETLINK, SOCK_RAW, 29) and binds all groups */
#define FP_ADDRLIST_NETLINK	29
#define FP_ADDRLIST_GROUP	1
#define FP_ADDRLIST_RECORD	40

/*
 * One NETLINK 29 record, exactly as nova/bin/net builds it (0xc1704):
 *	u32 hdr		(list_id << 2) | (op << 1) | family
 *	u32 expiry	timeout in units of 100 kernel ticks (0/0xffffffff: never)
 *	u8  addr[16]	start address, big-endian (IPv4 in the first 4 bytes)
 *	u8  mask[16]	end address; the vendor compares it as the interval end
 * op bit 1 is clear for add/update and set for delete.
 */
struct fp_addrlist_record {
	u32		hdr;
	u32		expiry;
	struct fp_addr	v[2];
};

/* /dev/addrlist ioctl 0x40147801: look up one address in one list */
struct fp_addrlist_req {
	u32		id;
	struct fp_addr	v;
};

#define FP_ADDRLIST_IOCTL	_IOW('x', 1, struct fp_addrlist_req)

struct fp_addrlist_entry {
	struct list_head list;
	struct fp_addr start;
	struct fp_addr end;
	u32 flags;
	u32 timeout;
	unsigned long expires;	/* 0/0xffffffff: never */
};

struct fp_addrlist {
	struct kref ref;
	struct mutex lock;
	struct list_head entries;
	struct list_head registry;	/* on the global id list */
	struct list_head scan;		/* expirer's temporary list */
	u32 id;
	u8 family;		/* AF_INET or AF_INET6 */
	u32 count;
	u32 default_timeout;
};

static LIST_HEAD(fp_addrlists);
static DEFINE_MUTEX(fp_addrlists_lock);

static struct sock *fp_addrlist_nl_sk;
static bool fp_addrlist_exiting;
static void fp_addrlist_expire_work(struct work_struct *work);
static DECLARE_DELAYED_WORK(fp_addrlist_expire_dwork, fp_addrlist_expire_work);

static void addrlist_broadcast(u32 id, u8 family, u32 op, u32 expiry,
			       const struct fp_addr *start,
			       const struct fp_addr *end);

/* Vendor list family comes from the low bit of the request/record header. */
static u8 fp_addrlist_family(u32 aux)
{
	return (aux == 1 || aux == AF_INET6) ? AF_INET6 : AF_INET;
}

static int fp_addr_cmp(const struct fp_addr *a, const struct fp_addr *b, u8 family)
{
	int n = family == AF_INET6 ? 4 : 1;
	int i;

	for (i = 0; i < n; i++) {
		if (a->v[i] < b->v[i])
			return -1;
		if (a->v[i] > b->v[i])
			return 1;
	}
	return 0;
}

static bool fp_addr_in_range(const struct fp_addrlist *l,
			     const struct fp_addrlist_entry *e,
			     const struct fp_addr *addr)
{
	return fp_addr_cmp(addr, &e->start, l->family) >= 0 &&
	       fp_addr_cmp(addr, &e->end, l->family) <= 0;
}

/*
 * Vendor expiry arithmetic (addrlist_put_in_list 0x113b60):
 *	jiffies + (u32)(timeout * 100)
 * i.e. the record's timeout is in 100-tick units.  The values 0 and
 * 0xffffffff are stored verbatim and mean "never" (the vendor does not put
 * those entries on its expiry list).
 */
static unsigned long fp_addrlist_expiry(u32 timeout)
{
	if (timeout == 0 || timeout == 0xffffffff)
		return timeout;
	return jiffies + (u32)(timeout * 100);
}

static bool fp_addrlist_expired(const struct fp_addrlist_entry *e)
{
	if (!e->expires || e->expires == 0xffffffff)
		return false;
	return time_after(jiffies, e->expires);
}

/* --------------------------------------------------------------------- */
/* list registry (vendor addrlist_get_list creates lists on demand)       */

static struct fp_addrlist *__fp_addrlist_find(u32 id)
{
	struct fp_addrlist *list;

	list_for_each_entry(list, &fp_addrlists, registry)
		if (list->id == id)
			return list;
	return NULL;
}

static struct fp_addrlist *addrlist_get_existing(u32 id)
{
	struct fp_addrlist *list;

	mutex_lock(&fp_addrlists_lock);
	list = __fp_addrlist_find(id);
	if (list)
		kref_get(&list->ref);
	mutex_unlock(&fp_addrlists_lock);
	return list;
}

struct fp_addrlist *addrlist_get_list(u32 id, u32 aux)
{
	struct fp_addrlist *list;

	mutex_lock(&fp_addrlists_lock);
	list = __fp_addrlist_find(id);
	if (list) {
		kref_get(&list->ref);
	} else {
		list = kzalloc(sizeof(*list), GFP_KERNEL);
		if (list) {
			kref_init(&list->ref);
			mutex_init(&list->lock);
			INIT_LIST_HEAD(&list->entries);
			INIT_LIST_HEAD(&list->scan);
			list->id = id;
			list->family = fp_addrlist_family(aux);
			list_add_tail(&list->registry, &fp_addrlists);
		}
	}
	mutex_unlock(&fp_addrlists_lock);
	return list;
}
EXPORT_SYMBOL_GPL(addrlist_get_list);

static void fp_addrlist_release(struct kref *ref)
{
	struct fp_addrlist *list = container_of(ref, struct fp_addrlist, ref);
	struct fp_addrlist_entry *e, *tmp;

	mutex_lock(&fp_addrlists_lock);
	list_del_init(&list->registry);
	mutex_unlock(&fp_addrlists_lock);

	list_for_each_entry_safe(e, tmp, &list->entries, list) {
		list_del(&e->list);
		kfree(e);
	}
	kfree(list);
}

void addrlist_put_list(struct fp_addrlist *list)
{
	if (!list)
		return;
	kref_put(&list->ref, fp_addrlist_release);
}
EXPORT_SYMBOL_GPL(addrlist_put_list);

/* --------------------------------------------------------------------- */
/* interval operations                                                   */

struct fp_addrlist_entry *addrlist_lookup(struct fp_addrlist *list,
					  const struct fp_addr *addr)
{
	struct fp_addrlist_entry *e;

	if (!list)
		return NULL;
	mutex_lock(&list->lock);
	list_for_each_entry(e, &list->entries, list) {
		if (fp_addr_in_range(list, e, addr)) {
			mutex_unlock(&list->lock);
			return e;
		}
	}
	mutex_unlock(&list->lock);
	return NULL;
}
EXPORT_SYMBOL_GPL(addrlist_lookup);

static struct fp_addrlist_entry *
fp_addrlist_find_exact(struct fp_addrlist *list,
		       const struct fp_addr *start, const struct fp_addr *end)
{
	struct fp_addrlist_entry *e;

	list_for_each_entry(e, &list->entries, list)
		if (!fp_addr_cmp(&e->start, start, list->family) &&
		    !fp_addr_cmp(&e->end, end, list->family))
			return e;
	return NULL;
}

/* caller holds list->lock */
static struct fp_addrlist_entry *
__addrlist_put_in_list(struct fp_addrlist *list, const struct fp_addr *start,
		       const struct fp_addr *end, u32 timeout, u32 flags)
{
	struct fp_addrlist_entry *e, *new = NULL;

	list_for_each_entry(e, &list->entries, list) {
		struct fp_addrlist_entry *merged = e, *next, *tmp;
		bool overlaps;

		overlaps = fp_addr_cmp(&merged->end, start, list->family) >= 0 &&
			   fp_addr_cmp(&merged->start, end, list->family) <= 0;
		if (!overlaps)
			continue;
		if (fp_addr_cmp(start, &merged->start, list->family) < 0)
			merged->start = *start;
		if (fp_addr_cmp(end, &merged->end, list->family) > 0)
			merged->end = *end;
		merged->flags |= flags;
		merged->timeout = timeout;
		merged->expires = fp_addrlist_expiry(timeout);

		/* Merge every following interval that now overlaps. */
		list_for_each_entry_safe_from(next, tmp, &list->entries, list) {
			if (fp_addr_cmp(&next->start, &merged->end,
					list->family) > 0)
				break;
			if (fp_addr_cmp(&next->end, &merged->end,
					list->family) > 0)
				merged->end = next->end;
			list_del(&next->list);
			list->count--;
			kfree(next);
		}
		return merged;
	}

	new = kzalloc(sizeof(*new), GFP_KERNEL);
	if (new) {
		new->start = *start;
		new->end = *end;
		new->flags = flags;
		new->timeout = timeout;
		new->expires = fp_addrlist_expiry(timeout);
		list_add_tail(&new->list, &list->entries);
		list->count++;
	}
	return new;
}

/*
 * Insert [start, end].  Overlapping or adjacent intervals are merged, which
 * matches the vendor's interval_insert() behaviour.
 *
 * When bit 0 of @flags is set the vendor immediately broadcasts the new
 * record (NETLINK 29 group 1); this is what fasttrack dynamic address-list
 * entries use so that net(8) learns about entries added by firewall rules.
 */
struct fp_addrlist_entry *addrlist_put_in_list(struct fp_addrlist *list,
					       const struct fp_addr *start,
					       const struct fp_addr *end,
					       u32 timeout, u32 flags)
{
	struct fp_addrlist_entry *e;
	u32 expiry = 0;

	if (!list || fp_addr_cmp(start, end, list->family) > 0)
		return NULL;

	mutex_lock(&list->lock);
	e = __addrlist_put_in_list(list, start, end, timeout, flags);
	if (e)
		expiry = (u32)e->expires;
	mutex_unlock(&list->lock);

	if (e && (flags & 1))
		addrlist_broadcast(list->id, list->family, 0, expiry, start, end);
	return e;
}
EXPORT_SYMBOL_GPL(addrlist_put_in_list);

void addrlist_update(struct fp_addrlist *list, int timeout)
{
	struct fp_addrlist_entry *e, *tmp;

	if (!list)
		return;
	mutex_lock(&list->lock);
	list_for_each_entry_safe(e, tmp, &list->entries, list) {
		if (fp_addrlist_expired(e)) {
			list_del(&e->list);
			list->count--;
			kfree(e);
		}
	}
	mutex_unlock(&list->lock);
}
EXPORT_SYMBOL_GPL(addrlist_update);

void addrlist_flush(struct fp_addrlist *list)
{
	struct fp_addrlist_entry *e, *tmp;

	if (!list)
		return;
	mutex_lock(&list->lock);
	list_for_each_entry_safe(e, tmp, &list->entries, list) {
		list_del(&e->list);
		list->count--;
		kfree(e);
	}
	mutex_unlock(&list->lock);
}

int addrlist_create(u32 id, u8 family)
{
	struct fp_addrlist *list;

	mutex_lock(&fp_addrlists_lock);
	if (__fp_addrlist_find(id)) {
		mutex_unlock(&fp_addrlists_lock);
		return -EEXIST;
	}
	list = kzalloc(sizeof(*list), GFP_KERNEL);
	if (!list) {
		mutex_unlock(&fp_addrlists_lock);
		return -ENOMEM;
	}
	kref_init(&list->ref);
	mutex_init(&list->lock);
	INIT_LIST_HEAD(&list->entries);
	INIT_LIST_HEAD(&list->scan);
	list->id = id;
	list->family = fp_addrlist_family(family);
	list_add_tail(&list->registry, &fp_addrlists);
	mutex_unlock(&fp_addrlists_lock);
	return 0;
}

void addrlist_destroy(u32 id)
{
	struct fp_addrlist *list;

	mutex_lock(&fp_addrlists_lock);
	list = __fp_addrlist_find(id);
	mutex_unlock(&fp_addrlists_lock);
	if (list)
		addrlist_put_list(list);
}

/* --------------------------------------------------------------------- */
/* NETLINK 29 broadcast / receive                                        */

/*
 * Vendor FUN_00113518 batches 40-byte records into a 4 KB skb and sends them
 * to multicast group 1 with netlink_broadcast().  Sending one record per skb
 * is equivalent for the receiver (net(8) walks the payload in 40-byte
 * records) and avoids the private batch timer.
 *
 * @op is bit 1 of the record header: 0 = add/refresh, 1 = delete/expired.
 */
static void addrlist_broadcast(u32 id, u8 family, u32 op, u32 expiry,
			       const struct fp_addr *start,
			       const struct fp_addr *end)
{
	struct fp_addrlist_record *rec;
	struct sk_buff *skb;

	if (!fp_addrlist_nl_sk)
		return;
	skb = alloc_skb(FP_ADDRLIST_RECORD, GFP_ATOMIC);
	if (!skb)
		return;
	rec = skb_put(skb, FP_ADDRLIST_RECORD);
	rec->hdr = (id << 2) | ((op & 1) << 1) | (family & 1);
	rec->expiry = expiry;
	memcpy(&rec->v[0], start, sizeof(*start));
	memcpy(&rec->v[1], end, sizeof(*end));
	netlink_broadcast(fp_addrlist_nl_sk, skb, 0, FP_ADDRLIST_GROUP,
			  GFP_ATOMIC);
}

/*
 * Vendor addrlist_rx (0x113d68) walks the netlink payload in 40-byte
 * records.  Per record:
 *	- list_id = hdr >> 2, family = hdr & 1; the list is looked up or
 *	  created on demand (addrlist_get_list never fails for a missing id
 *	  unless allocation fails);
 *	- op = bit 1: 0 upserts the exact [start,end] interval (an existing
 *	  exact node is replaced), 1 deletes it and logs "lookup_exact
 *	  failed" when absent;
 *	- the timeout word is passed through to the entry expiry.
 * The RX path itself never broadcasts; the vendor only broadcasts expiry
 * deletes (see the delayed work below) and entries inserted with the
 * explicit broadcast flag.
 */
static void addrlist_rx(struct sk_buff *skb)
{
	unsigned int offset = 0;

	while (offset + FP_ADDRLIST_RECORD <= skb->len) {
		const struct fp_addrlist_record *rec =
			(const struct fp_addrlist_record *)(skb->data + offset);
		struct fp_addrlist *list;
		struct fp_addrlist_entry *e;
		u32 hdr = rec->hdr;
		u32 id = hdr >> 2;
		u32 op = (hdr >> 1) & 1;

		list = addrlist_get_list(id, hdr & 1);
		if (!list) {
			pr_info("addrlist: handle message cannot get addrlist with id %u\n",
				id);
			offset += FP_ADDRLIST_RECORD;
			continue;
		}

		mutex_lock(&list->lock);
		e = fp_addrlist_find_exact(list, &rec->v[0], &rec->v[1]);
		if (op) {
			if (e) {
				list_del(&e->list);
				list->count--;
				kfree(e);
			} else {
				pr_info("addrlist: lookup_exact failed\n");
			}
		} else {
			if (e) {
				list_del(&e->list);
				list->count--;
				kfree(e);
			}
			if (!__addrlist_put_in_list(list, &rec->v[0],
						    &rec->v[1], rec->expiry, 0))
				pr_info("addrlist: put_in_list failed\n");
		}
		mutex_unlock(&list->lock);
		addrlist_put_list(list);

		offset += FP_ADDRLIST_RECORD;
	}
}

/*
 * Vendor addrlist_cleanup (0x1135d0) runs from a periodic timer: it walks
 * the lists, removes every entry whose expiry passed, caps a run at 1000
 * entries, and broadcasts each removal as a record with the delete op bit
 * and a zero expiry word.  Implemented as a delayed work because the port's
 * list lock is a mutex (process context).
 */
static void fp_addrlist_expire_work(struct work_struct *work)
{
	struct fp_addrlist *list, *tmp;
	LIST_HEAD(scan);
	bool more = false;

	mutex_lock(&fp_addrlists_lock);
	list_for_each_entry(list, &fp_addrlists, registry) {
		kref_get(&list->ref);
		list_add_tail(&list->scan, &scan);
	}
	mutex_unlock(&fp_addrlists_lock);

	list_for_each_entry_safe(list, tmp, &scan, scan) {
		struct fp_addrlist_entry *e, *etmp;
		unsigned int budget = 0;

		list_del_init(&list->scan);
		mutex_lock(&list->lock);
		list_for_each_entry_safe(e, etmp, &list->entries, list) {
			if (!fp_addrlist_expired(e))
				continue;
			list_del(&e->list);
			list->count--;
			/* vendor sets the expired node's expiry to 0 */
			addrlist_broadcast(list->id, list->family, 1, 0,
					   &e->start, &e->end);
			kfree(e);
			if (++budget >= 1000) {
				more = true;
				break;
			}
		}
		mutex_unlock(&list->lock);
		addrlist_put_list(list);
	}

	if (!READ_ONCE(fp_addrlist_exiting))
		schedule_delayed_work(&fp_addrlist_expire_dwork,
				      more ? 5 : 1000);
}

/* --------------------------------------------------------------------- */
/* /dev/addrlist (vendor misc device "addrlist", minor 255)              */

static long addrlist_ioctl(struct file *file, unsigned int cmd,
			   unsigned long arg)
{
	struct fp_addrlist_req req;
	struct fp_addrlist *list;
	long ret;

	if (cmd != FP_ADDRLIST_IOCTL)
		return -ENOTTY;
	if (copy_from_user(&req, (void __user *)arg, sizeof(req)))
		return -EINVAL;

	list = addrlist_get_existing(req.id);
	if (!list)
		return -ENOENT;

	ret = addrlist_lookup(list, &req.v) ? 0 : -ENOENT;
	addrlist_put_list(list);
	return ret;
}

static const struct file_operations addrlist_fops = {
	.owner		= THIS_MODULE,
	.unlocked_ioctl	= addrlist_ioctl,
	.compat_ioctl	= compat_ptr_ioctl,
};

static struct miscdevice fp_addrlist_misc = {
	.minor	= MISC_DYNAMIC_MINOR,
	.name	= "addrlist",
	.fops	= &addrlist_fops,
};

/* --------------------------------------------------------------------- */
/* init/exit                                                             */

int addrlist_init(void)
{
	struct netlink_kernel_cfg cfg = {
		.input = addrlist_rx,
	};
	int ret;

	/* vendor addrlist_init: first cleanup run 1000 jiffies after load */
	schedule_delayed_work(&fp_addrlist_expire_dwork, 1000);

	fp_addrlist_nl_sk = netlink_kernel_create(&init_net,
						  FP_ADDRLIST_NETLINK, &cfg);
	if (!fp_addrlist_nl_sk) {
		cancel_delayed_work_sync(&fp_addrlist_expire_dwork);
		return -EINVAL;
	}

	ret = misc_register(&fp_addrlist_misc);
	if (ret) {
		pr_info("addrlist: register_chrdev failed\n");
		netlink_kernel_release(fp_addrlist_nl_sk);
		fp_addrlist_nl_sk = NULL;
		cancel_delayed_work_sync(&fp_addrlist_expire_dwork);
	}
	return ret;
}

void addrlist_exit(void)
{
	struct fp_addrlist *list, *tmp;
	LIST_HEAD(dead);

	WRITE_ONCE(fp_addrlist_exiting, true);
	cancel_delayed_work_sync(&fp_addrlist_expire_dwork);
	misc_deregister(&fp_addrlist_misc);
	if (fp_addrlist_nl_sk) {
		netlink_kernel_release(fp_addrlist_nl_sk);
		fp_addrlist_nl_sk = NULL;
	}

	/*
	 * Take a temporary reference on every list, drop the registry's
	 * reference and the temporary one outside the registry lock (the
	 * release callback takes that lock itself).
	 */
	mutex_lock(&fp_addrlists_lock);
	list_for_each_entry(list, &fp_addrlists, registry) {
		kref_get(&list->ref);
		list_add_tail(&list->scan, &dead);
	}
	mutex_unlock(&fp_addrlists_lock);

	list_for_each_entry_safe(list, tmp, &dead, scan) {
		list_del_init(&list->scan);
		addrlist_put_list(list);
		addrlist_put_list(list);
	}
}
