// SPDX-License-Identifier: GPL-2.0
/*
 * appmark.c - RouterOS /dev/appmark application marking and statistics.
 *
 * Recovered from the official misc/appmark.ko shipped in RouterOS
 * 7.26beta7 (Linux 5.6.3, arm64,
 * sha256 48d2c31266ed9e44577e5fcb34f08bfd04d350e0bd1d2ec2435de643580a8ae4)
 * with server-side REA (Ghidra 12.2).  Pseudocode provenance:
 *
 *   init_module          0x109918   misc_register; xt_register_match
 *   cleanup_module       0x109968   deregister + free both hash tables
 *   appmark_ioctl        0x100aa0   8 commands (see appmark_uapi.h)
 *   appmark_mt           0x100958   xt match on the conntrack mark
 *   appmark_mt_check     0x100398   always 0
 *   appmark_conn_destr   0x1009cc   conntrack teardown statistics
 *   FUN_001007c8         0x1007c8   derive app id into ct->mark
 *   FUN_0010055c         0x10055c   address -> app id lookup
 *   FUN_00100610         0x100610   per-app-id byte accounting add
 *   FUN_00100710         0x100710   ensure per-app-id accounting node
 *   FUN_00100420         0x100420   jhash2(address, 4 words, 0)
 *   FUN_00100344         0x100344   atomic64 add
 *
 * Data model (verified from the official .ko data/relocations):
 *   - xt match "appmark", revision 1, matchsize 12:
 *         struct appmark_mtinfo { u32 id; u32 mask; u8 invert; };
 *   - misc device "appmark", MISC_DYNAMIC_MINOR, fops with
 *     unlocked_ioctl = compat_ioctl = appmark_ioctl.
 *   - image-scope state layout (official .bss, in this order):
 *         hlist_head app_hash[128];   spinlock app_lock;
 *         u64 app_global[2];          spinlock addr_lock;
 *         hlist_head addr_hash[4096];
 *   - app id is kept in the upper 15 bits of the nf_conntrack mark:
 *         bit31 = matched by source address; bits30..16 = app id;
 *         bits15..0 preserved from whatever was already there.
 *     The vendor accounting extension is read at conntrack teardown and
 *     in the statistics ioctl to accumulate per-app byte counters.
 *
 * Vendor kernel dependency: the official module leaves
 * appmark_destroy_conntrack undefined and installs appmark_conn_destr in
 * the kernel's exported conntrack-destroy hook (same mechanism as
 * connlimit_destroy_conntrack and trafflow_destroy_conntrack; REA of the
 * official 5.6.3 nf_conntrack_core destroy_conntrack at image address
 * 0x662e00 shows all three calls).  Our 6.18.60 kernel gets the identical
 * hook from appmark_kernel_hook.patch (ROS_FASTPATH_HOOKS block, next to
 * trafflow_destroy_conntrack).  W-INTEG must refresh the kernel with that
 * patch; until then the symbol is unresolved at insmod time (QEMU smoke
 * uses a scratch kernel built with the patch).
 *
 * Documented 6.18 deviations (all recorded in gapfix_G02_20261210.md):
 *   D1. The vendor accounting extension has the extra fast-path counters
 *       fp_packets/fp_bytes (linux-5.6.3.patch: nf_conn_counter grows to
 *       0x30 bytes: packets, bytes, fp_packets, fp_bytes,
 *       bytes_prev_second, bytes_this_second, second_end_jiffies).
 *       6.18's struct nf_conn_counter only has packets/bytes, so the
 *       per-direction byte value used here is the slow-path byte counter
 *       (+0x08 of the vendor block); the +0x18 fast-path byte counter is
 *       0.  The userspace ABI is unchanged.
 *   D2. The official statistics walk does not take rcu_read_lock(); we
 *       take it (required by 6.18 list rules), and the address lookup is
 *       protected by rcu_read_lock() instead of relying on BH-disable.
 *   D3. Statistics buffer is kzalloc()ed instead of kmalloc() (the
 *       official leaves rows beyond the last written one uninitialised).
 *       A size < 20 request is rejected with -EINVAL instead of
 *       underflowing size/20 - 1.
 *   D4. Mark writes use READ_ONCE()/WRITE_ONCE(); accounting updates use
 *       the module spinlock instead of lockless atomic64 adds.
 *   D5. The conntrack destroy hook is invoked from nf_ct_destroy() in
 *       6.18, after the master reference is dropped but while tuples and
 *       the extension area are still valid (official calls it first thing
 *       in destroy_conntrack()).
 */

#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/fs.h>
#include <linux/miscdevice.h>
#include <linux/slab.h>
#include <linux/spinlock.h>
#include <linux/rcupdate.h>
#include <linux/rculist.h>
#include <linux/list_nulls.h>
#include <linux/uaccess.h>
#include <linux/jhash.h>
#include <linux/atomic.h>
#include <linux/if_ether.h>
#include <linux/netfilter.h>
#include <linux/netfilter/x_tables.h>
#include <net/netfilter/nf_conntrack.h>
#include <net/netfilter/nf_conntrack_core.h>
#include <net/netfilter/nf_conntrack_acct.h>
#include <net/netfilter/nf_conntrack_tuple.h>

#include "appmark_uapi.h"

/* 5.6.3 appmark_ioctl() constants. */
#define APPMARK_ACCT_BUCKETS	0x80
#define APPMARK_ADDR_BUCKETS	0x1000
#define APPMARK_HASH_GOLDEN	0x61c88647u
#define APPMARK_ACCT_SHIFT	25	/* 128 buckets  */
#define APPMARK_ADDR_SHIFT	20	/* 4096 buckets */
#define APPMARK_MARK_MAGIC	0x7fff0000u
#define APPMARK_SRC_BIT		0x80000000u

/*
 * Conntrack destroy hook exported by our 6.18.60 kernel (see
 * appmark_kernel_hook.patch).  Declared locally so this source also
 * builds against a kernel tree that has not been patched yet.
 */
extern void (*appmark_destroy_conntrack)(struct nf_conn *ct);

/* Rule node, official layout: id@0x00 port@0x04 proto@0x06 list@0x08 rcu@0x18 */
struct appmark_rule {
	u32			id;
	u16			port;
	u8			proto;
	struct list_head	list;
	struct rcu_head		rcu;
};

/* Per-app-id accounting node: id@0x00 bytes[2]@0x08 node@0x18 rcu@0x28 */
struct appmark_acct {
	u32			id;
	u32			pad;
	u64			bytes[2];
	struct hlist_node	node;
	struct rcu_head		rcu;
};

/* Address node: addr[4]@0x00 id@0x10 node@0x18 rcu@0x28 */
struct appmark_addr {
	u32			addr[4];
	u32			id;
	u32			pad;
	struct hlist_node	node;
	struct rcu_head		rcu;
};

/* Official image-scope state, same order as the vendor .bss. */
static struct hlist_head	appmark_acct_hash[APPMARK_ACCT_BUCKETS];
static DEFINE_SPINLOCK(appmark_acct_lock);
static u64			appmark_global[2];
static DEFINE_SPINLOCK(appmark_addr_lock);
static struct hlist_head	appmark_addr_hash[APPMARK_ADDR_BUCKETS];
static LIST_HEAD(appmark_rules);

static void appmark_conn_destr(struct nf_conn *ct);

/* FUN_00100420: jhash2((u32 *)addr, 4, 0) */
static u32 appmark_addr_jhash(const u32 addr[4])
{
	return jhash2(addr, 4, 0);
}

static u32 appmark_acct_bucket(u32 id)
{
	return (id * APPMARK_HASH_GOLDEN) >> APPMARK_ACCT_SHIFT;
}

static u32 appmark_addr_bucket(u32 hash)
{
	return (hash * APPMARK_HASH_GOLDEN) >> APPMARK_ADDR_SHIFT;
}

/*
 * FUN_00100710: make sure a per-app-id accounting node exists.
 * Official allocation happens under the accounting lock; keep GFP_ATOMIC
 * for that reason (kzalloc under spin_lock_bh).
 */
static void appmark_acct_ensure(u32 id)
{
	struct appmark_acct *e;
	u32 bucket = appmark_acct_bucket(id);

	spin_lock_bh(&appmark_acct_lock);
	hlist_for_each_entry(e, &appmark_acct_hash[bucket], node) {
		if (e->id == id)
			goto out;
	}
	e = kzalloc(sizeof(*e), GFP_ATOMIC);
	if (e) {
		e->id = id;
		hlist_add_head_rcu(&e->node, &appmark_acct_hash[bucket]);
	}
out:
	spin_unlock_bh(&appmark_acct_lock);
}

/* FUN_00100610: add two byte counts to one app id (if it has a node). */
static void appmark_acct_add(u32 id, u64 a, u64 b)
{
	struct appmark_acct *e;
	u32 bucket = appmark_acct_bucket(id);

	spin_lock_bh(&appmark_acct_lock);
	hlist_for_each_entry(e, &appmark_acct_hash[bucket], node) {
		if (e->id == id) {
			e->bytes[0] += a;
			e->bytes[1] += b;
			break;
		}
	}
	spin_unlock_bh(&appmark_acct_lock);
}

/* FUN_0010055c: 16-byte address -> app id (0 = not found). */
static u32 appmark_addr_lookup(const u32 addr[4])
{
	struct appmark_addr *e;
	u32 bucket = appmark_addr_bucket(appmark_addr_jhash(addr));
	u32 id = 0;

	rcu_read_lock();
	hlist_for_each_entry_rcu(e, &appmark_addr_hash[bucket], node) {
		if (!memcmp(e->addr, addr, sizeof(e->addr))) {
			id = e->id;
			break;
		}
	}
	rcu_read_unlock();
	return id;
}

/*
 * FUN_001007c8: derive the application id and store it in ct->mark.
 *   - source address match  -> id | APPMARK_SRC_BIT
 *   - destination match     -> id
 *   - proto/port rule match -> id
 *   - no match              -> keep mark if it already has an app id,
 *                              otherwise 0x7fff0000 (unknown)
 * The low 16 bits of mark are always preserved.
 */
static void appmark_refresh(struct nf_conn *ct)
{
	const struct nf_conntrack_tuple *t =
		&ct->tuplehash[IP_CT_DIR_ORIGINAL].tuple;
	u32 src[4] = { 0, 0, 0, 0 };
	u32 dst[4] = { 0, 0, 0, 0 };
	u32 s, d, mark, nm;

	if (t->src.l3num == AF_INET) {
		src[0] = t->src.u3.ip;
		dst[0] = t->dst.u3.ip;
	} else if (t->src.l3num == AF_INET6) {
		memcpy(src, t->src.u3.ip6, sizeof(src));
		memcpy(dst, t->dst.u3.ip6, sizeof(dst));
	}
	/* any other l3num: official looks up the all-zero address */

	s = appmark_addr_lookup(src);
	d = appmark_addr_lookup(dst);
	mark = READ_ONCE(ct->mark);

	if (s) {
		nm = ((s & APPMARK_ID_MASK) << 16) | (mark & 0xffff) |
		     APPMARK_SRC_BIT;
		if (READ_ONCE(ct->mark) != nm)
			WRITE_ONCE(ct->mark, nm);
		return;
	}

	if (d) {
		nm = ((d & APPMARK_ID_MASK) << 16) | (mark & 0xffff);
		if (READ_ONCE(ct->mark) != nm)
			WRITE_ONCE(ct->mark, nm);
		return;
	}

	{
		struct appmark_rule *r;
		u16 dport = ntohs(t->dst.u.all);
		bool found = false;

		rcu_read_lock();
		list_for_each_entry_rcu(r, &appmark_rules, list) {
			if (r->proto == t->dst.protonum && r->port == dport) {
				nm = ((r->id & APPMARK_ID_MASK) << 16) |
				     (mark & 0xffff);
				if (READ_ONCE(ct->mark) != nm)
					WRITE_ONCE(ct->mark, nm);
				found = true;
				break;
			}
		}
		rcu_read_unlock();
		if (found)
			return;
	}

	if (mark >= 0x10000)
		return;
	nm = mark | APPMARK_MARK_MAGIC;
	if (READ_ONCE(ct->mark) != nm)
		WRITE_ONCE(ct->mark, nm);
}

/*
 * Pick the two row/node counters from the two direction byte counters.
 * Official behaviour: bit31 set -> (original, reply); otherwise
 * (reply, original).
 */
static void appmark_pick_counters(u32 mark, u64 d0, u64 d1,
				  u64 *a, u64 *b)
{
	if (mark & APPMARK_SRC_BIT) {
		*a = d0;
		*b = d1;
	} else {
		*a = d1;
		*b = d0;
	}
}

/* Read the two direction byte counters from the conntrack acct extension. */
static bool appmark_ct_bytes(const struct nf_conn *ct, u64 *d0, u64 *d1)
{
	const struct nf_conn_acct *acct = nf_conn_acct_find(ct);

	if (!acct)
		return false;
	*d0 = atomic64_read(&acct->counter[IP_CT_DIR_ORIGINAL].bytes);
	*d1 = atomic64_read(&acct->counter[IP_CT_DIR_REPLY].bytes);
	return true;
}

/*
 * appmark_conn_destr - conntrack teardown accounting (official 0x1009cc).
 * Called from nf_ct_destroy() by the kernel hook.
 */
static void appmark_conn_destr(struct nf_conn *ct)
{
	u64 d0, d1, a, b;
	u32 mark, id;
	bool have_acct;

	have_acct = nf_conn_acct_find(ct) != NULL;
	mark = READ_ONCE(ct->mark);
	if (mark < 0x10000)
		appmark_refresh(ct);
	if (!have_acct)
		return;
	if (!appmark_ct_bytes(ct, &d0, &d1))
		return;

	mark = READ_ONCE(ct->mark);
	id = (mark >> 16) & APPMARK_ID_MASK;
	appmark_pick_counters(mark, d0, d1, &a, &b);
	if (id == APPMARK_ID_UNKNOWN) {
		spin_lock_bh(&appmark_acct_lock);
		appmark_global[0] += a;
		appmark_global[1] += b;
		spin_unlock_bh(&appmark_acct_lock);
		return;
	}
	appmark_acct_add(id, a, b);
}

/* appmark_mt - official 0x100958 */
static bool appmark_mt(const struct sk_buff *skb, struct xt_action_param *par)
{
	const struct appmark_mtinfo *info = par->matchinfo;
	enum ip_conntrack_info ctinfo;
	struct nf_conn *ct = nf_ct_get(skb, &ctinfo);
	u32 v;

	if (!ct)
		return false;

	if ((READ_ONCE(ct->mark) & info->mask) == 0)
		appmark_refresh(ct);

	v = READ_ONCE(ct->mark) & info->mask;
	if (v == APPMARK_MARK_MAGIC)
		v = 0;
	return (info->id == v) != (info->invert != 0);
}

/* appmark_mt_check - official 0x100398 (always accepts the rule). */
static int appmark_mt_check(const struct xt_mtchk_param *par)
{
	return 0;
}

/* ioctl 0x7806 - reset statistics (official 0x100aa0 case 0x7806). */
static void appmark_reset_stats(void)
{
	struct appmark_acct *e;
	int i;

	spin_lock_bh(&appmark_acct_lock);
	for (i = 0; i < APPMARK_ACCT_BUCKETS; i++) {
		hlist_for_each_entry(e, &appmark_acct_hash[i], node) {
			e->bytes[0] = 0;
			e->bytes[1] = 0;
		}
	}
	appmark_global[0] = 0;
	appmark_global[1] = 0;
	spin_unlock_bh(&appmark_acct_lock);
}

/* ioctl 0x80047801 - number of proto/port rules. */
static u32 appmark_rule_count(void)
{
	struct appmark_rule *r;
	u32 count = 0;

	rcu_read_lock();
	list_for_each_entry_rcu(r, &appmark_rules, list)
		count++;
	rcu_read_unlock();
	return count;
}

/* ioctl 0x80047804 - statistics row count = 1 + number of app ids. */
static u32 appmark_row_count(void)
{
	struct appmark_acct *e;
	u32 count = 1;
	int i;

	rcu_read_lock();
	for (i = 0; i < APPMARK_ACCT_BUCKETS; i++) {
		hlist_for_each_entry_rcu(e, &appmark_acct_hash[i], node)
			count++;
	}
	rcu_read_unlock();
	return count;
}

/* Add the live conntrack counters to the statistics buffer. */
static void appmark_stats_live(u8 *buf, u32 max_rows)
{
	struct hlist_nulls_node *node;
	u32 i;

	rcu_read_lock();
	for (i = 0; i < nf_conntrack_htable_size; i++) {
		for (node = rcu_dereference(nf_conntrack_hash[i].first);
		     !is_a_nulls(node);
		     node = rcu_dereference(node->next)) {
			struct nf_conntrack_tuple *t;
			struct nf_conn *ct;
			u64 d0, d1, a, b;
			u32 mark, id, j;
			u8 *row;

			/*
			 * Both directions live in the same hash table; the
			 * tuple's dst.dir is at the same offset from either
			 * hlist node, exactly like the official check
			 * (node + 0x37 == tuplehash[X].tuple.dst.dir).
			 */
			t = (struct nf_conntrack_tuple *)(node + 1);
			if (t->dst.dir != IP_CT_DIR_ORIGINAL)
				continue;

			ct = container_of(node, struct nf_conn,
					  tuplehash[IP_CT_DIR_ORIGINAL].hnnode);
			mark = READ_ONCE(ct->mark);
			if (mark < 0x10000) {
				appmark_refresh(ct);
				mark = READ_ONCE(ct->mark);
			}
			if (!appmark_ct_bytes(ct, &d0, &d1))
				continue;

			id = (mark >> 16) & APPMARK_ID_MASK;
			appmark_pick_counters(mark, d0, d1, &a, &b);

			if (id == APPMARK_ID_UNKNOWN) {
				/* totals row is the last row */
				row = buf + (size_t)max_rows * APPMARK_ROW_SIZE;
				*(u64 *)(row + 4) += a;
				*(u64 *)(row + 12) += b;
				continue;
			}
			for (j = 0; j < max_rows; j++) {
				row = buf + (size_t)j * APPMARK_ROW_SIZE;
				if (*(u32 *)row == id) {
					*(u64 *)(row + 4) += a;
					*(u64 *)(row + 12) += b;
					break;
				}
			}
		}
	}
	rcu_read_unlock();
}

/* ioctl 0xc0087805 - fill the statistics rows and copy them out. */
static long appmark_stats_ioctl(void __user *uarg)
{
	struct appmark_stats_req req;
	struct appmark_acct *e;
	u8 *buf;
	u32 max_rows, nr = 0, i;
	int err = 0;

	if (copy_from_user(&req, uarg, sizeof(req)))
		return -EINVAL;	/* official: -22 on copy failure */

	/*
	 * 6.18 deviation D3: official computes size/20 - 1 without a guard,
	 * underflowing for size < 20.  Reject such requests.
	 */
	if (req.size < APPMARK_ROW_SIZE)
		return -EINVAL;

	buf = kzalloc(req.size, GFP_KERNEL);
	if (!buf)
		return -ENOMEM;

	max_rows = req.size / APPMARK_ROW_SIZE - 1;

	/* per-app-id dead-connection counters, official bucket order */
	rcu_read_lock();
	for (i = 0; i < APPMARK_ACCT_BUCKETS && nr < max_rows; i++) {
		hlist_for_each_entry_rcu(e, &appmark_acct_hash[i], node) {
			u8 *row;

			if (nr >= max_rows)
				break;
			row = buf + (size_t)nr * APPMARK_ROW_SIZE;
			*(u32 *)row = e->id;
			*(u64 *)(row + 4) = e->bytes[0];
			*(u64 *)(row + 12) = e->bytes[1];
			nr++;
		}
	}
	rcu_read_unlock();

	/* totals row (last row), official DAT_00101828/DAT_00101830 */
	{
		u8 *row = buf + (size_t)max_rows * APPMARK_ROW_SIZE;

		*(u32 *)row = 0;
		spin_lock_bh(&appmark_acct_lock);
		*(u64 *)(row + 4) = appmark_global[0];
		*(u64 *)(row + 12) = appmark_global[1];
		spin_unlock_bh(&appmark_acct_lock);
	}

	/* add currently live conntrack counters */
	appmark_stats_live(buf, max_rows);

	if (copy_to_user((void __user *)(unsigned long)req.buf, buf, req.size))
		err = -EINVAL;
	kfree(buf);
	return err;
}

static long appmark_ioctl(struct file *file, unsigned int cmd,
			  unsigned long arg)
{
	void __user *uarg = (void __user *)arg;

	switch (cmd) {
	case APPMARK_IOC_RESET:
		appmark_reset_stats();
		return 0;

	case APPMARK_IOC_RULE_COUNT:
	case APPMARK_IOC_ROW_COUNT: {
		u32 count = (cmd == APPMARK_IOC_RULE_COUNT) ?
			    appmark_rule_count() : appmark_row_count();

		if (copy_to_user(uarg, &count, sizeof(count)))
			return -EINVAL;
		return 0;
	}

	case APPMARK_IOC_RULE_ADD: {
		struct appmark_rule_info in;
		struct appmark_rule *r;

		if (copy_from_user(&in, uarg, sizeof(in)))
			return -EINVAL;
		r = kzalloc(sizeof(*r), GFP_KERNEL);
		if (!r)
			return -ENOMEM;
		r->id = in.id;
		r->port = (u16)in.port;
		r->proto = (u8)in.proto;
		list_add_rcu(&r->list, &appmark_rules);
		appmark_acct_ensure(in.id);
		if (READ_ONCE(appmark_destroy_conntrack) == NULL)
			WRITE_ONCE(appmark_destroy_conntrack,
				   appmark_conn_destr);
		return 0;
	}

	case APPMARK_IOC_RULE_DEL: {
		struct appmark_rule_info in;
		struct appmark_rule *r;
		bool found = false;

		if (copy_from_user(&in, uarg, sizeof(in)))
			return -EINVAL;
		rcu_read_lock();
		list_for_each_entry_rcu(r, &appmark_rules, list) {
			if (r->id == in.id && (u32)r->port == in.port &&
			    (u32)r->proto == in.proto) {
				list_del_rcu(&r->list);
				found = true;
				break;
			}
		}
		rcu_read_unlock();
		if (found)
			kfree_rcu(r, rcu);
		synchronize_rcu();
		return 0;
	}

	case APPMARK_IOC_ADDR_ADD: {
		struct appmark_addr_info in;
		struct appmark_addr *e;
		struct hlist_node *tmp;
		u32 bucket;
		bool exists = false;

		if (copy_from_user(&in, uarg, sizeof(in))) {
			pr_info("add_address_entry: can't copy address_info\n");
			return -EINVAL;
		}
		bucket = appmark_addr_bucket(appmark_addr_jhash(in.addr));

		spin_lock_bh(&appmark_addr_lock);
		hlist_for_each_entry_safe(e, tmp, &appmark_addr_hash[bucket],
					  node) {
			if (memcmp(e->addr, in.addr, sizeof(e->addr)))
				continue;
			if (e->id == in.id) {
				exists = true;
				break;
			}
			/* same address, another id: replace it */
			hlist_del_rcu(&e->node);
			kfree_rcu(e, rcu);
		}
		if (exists) {
			spin_unlock_bh(&appmark_addr_lock);
			return 0;
		}
		e = kzalloc(sizeof(*e), GFP_ATOMIC);
		if (!e) {
			spin_unlock_bh(&appmark_addr_lock);
			return -ENOMEM;
		}
		memcpy(e->addr, in.addr, sizeof(e->addr));
		e->id = in.id;
		hlist_add_head_rcu(&e->node, &appmark_addr_hash[bucket]);
		spin_unlock_bh(&appmark_addr_lock);

		if (READ_ONCE(appmark_destroy_conntrack) == NULL)
			WRITE_ONCE(appmark_destroy_conntrack,
				   appmark_conn_destr);
		appmark_acct_ensure(in.id);
		return 0;
	}

	case APPMARK_IOC_ADDR_DEL: {
		struct appmark_addr_info in;
		struct appmark_addr *e;
		struct hlist_node *tmp;
		u32 bucket;

		if (copy_from_user(&in, uarg, sizeof(in))) {
			pr_info("remove_address_entry: can't copy address_info\n");
			return -EINVAL;
		}
		bucket = appmark_addr_bucket(appmark_addr_jhash(in.addr));

		spin_lock_bh(&appmark_addr_lock);
		hlist_for_each_entry_safe(e, tmp, &appmark_addr_hash[bucket],
					  node) {
			if (!memcmp(e->addr, in.addr, sizeof(e->addr)) &&
			    e->id == in.id) {
				hlist_del_rcu(&e->node);
				kfree_rcu(e, rcu);
			}
		}
		spin_unlock_bh(&appmark_addr_lock);
		synchronize_rcu();
		return 0;
	}

	case APPMARK_IOC_STATS:
		return appmark_stats_ioctl(uarg);

	default:
		pr_info("appmark_ioctl: invalid command\n");
		return -EINVAL;
	}
}

static const struct file_operations appmark_fops = {
	.owner		= THIS_MODULE,
	.unlocked_ioctl	= appmark_ioctl,
#ifdef CONFIG_COMPAT
	.compat_ioctl	= appmark_ioctl,
#endif
};

static struct miscdevice appmark_misc = {
	.minor	= MISC_DYNAMIC_MINOR,
	.name	= "appmark",
	.fops	= &appmark_fops,
};

/*
 * Official .data..read_mostly match record: name "appmark", revision 1,
 * match appmark_mt, checkentry appmark_mt_check, matchsize 12,
 * hooks 0, proto 0, family 0 (NFPROTO_UNSPEC), me = THIS_MODULE.
 */
static struct xt_match appmark_match __read_mostly = {
	.name		= "appmark",
	.revision	= APPMARK_XT_REVISION,
	.match		= appmark_mt,
	.checkentry	= appmark_mt_check,
	.matchsize	= sizeof(struct appmark_mtinfo),
	.hooks		= 0,
	.proto		= 0,
	.family		= NFPROTO_UNSPEC,
	.me		= THIS_MODULE,
};

static int __init appmark_init(void)
{
	int err;

	err = misc_register(&appmark_misc);
	if (err) {
		pr_info("appmark: failed to register char device\n");
		return err;
	}
	/* Official ignores xt_register_match() failure. */
	xt_register_match(&appmark_match);
	return 0;
}

static void __exit appmark_exit(void)
{
	struct appmark_rule *r, *rtmp;
	struct appmark_acct *a;
	struct appmark_addr *e;
	struct hlist_node *tmp;
	int i;

	misc_deregister(&appmark_misc);
	xt_unregister_match(&appmark_match);

	list_for_each_entry_safe(r, rtmp, &appmark_rules, list) {
		list_del_rcu(&r->list);
		kfree_rcu(r, rcu);
	}
	synchronize_rcu();

	WRITE_ONCE(appmark_destroy_conntrack, NULL);
	/* 6.18 hygiene: let an in-flight destroy callback finish. */
	synchronize_rcu();

	spin_lock_bh(&appmark_acct_lock);
	for (i = 0; i < APPMARK_ACCT_BUCKETS; i++) {
		hlist_for_each_entry_safe(a, tmp, &appmark_acct_hash[i], node) {
			hlist_del_rcu(&a->node);
			kfree_rcu(a, rcu);
		}
	}
	spin_unlock_bh(&appmark_acct_lock);

	spin_lock_bh(&appmark_addr_lock);
	for (i = 0; i < APPMARK_ADDR_BUCKETS; i++) {
		hlist_for_each_entry_safe(e, tmp, &appmark_addr_hash[i], node) {
			hlist_del_rcu(&e->node);
			kfree_rcu(e, rcu);
		}
	}
	spin_unlock_bh(&appmark_addr_lock);
}

module_init(appmark_init);
module_exit(appmark_exit);

MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("Module for user application marking and statistics");
MODULE_AUTHOR("Mikrotik");
