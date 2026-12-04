// SPDX-License-Identifier: GPL-2.0
/*
 * net/sched/cls_linear.c - RouterOS 7.26beta7 "linear" classifier port
 *
 * Reconstructed from the official 7.26beta7 net/sched/cls_linear.ko
 * (sha256 a6efb87274f081d12b3d0406b43fbb51c41338b07b10e437e4b796d99168a2cd)
 * for the local Linux 6.18.60 #134 tree.  Behaviour truth is the 7.26 REA
 * corpus; field names (never 5.6 offsets) are used in the code.
 *
 * Evidence index (CL726 = $R/work/pseudocode/lib__modules__5.6.3__net__sched__cls_linear):
 *   0x100330 linear_init                 0x100338 linear_walk
 *   0x1003e4 arm invalidate timer        0x10047c linear_dump
 *   0x1003c4 spin_unlock_bh idiom        0x100568/0x1005ac lock_bh idiom
 *   0x1005c0 linear_lookup (key+cache)   0x100a74 linear_lockless_classify
 *   0x100ab8 linear_classify             0x100afc sysfs rules (P-14, not ported)
 *   0x100ce8 cache grow                  0x100e20 linear_delete
 *   0x100f58 linear_change               0x1012d8 purge dead list
 *   0x101348/0x101378 state cleanup/free 0x101390 invalidate timer callback
 *   0x1013d4 state_clear (destroy)       0x10148c linear_destroy
 *   0x1014c8 linear_get                  0x101504 init_module
 *   0x101618 cleanup_module
 * CONTRACT_ENGINE_726.md: 2.5.3.1 (sizes), 2.5.3.2 (0x50 key), 2.5.3.3
 * (attrs/state), 2.5.3.4 (lockless lookup), 2.5.3.5 (cache/timer/RCU),
 * 4-b (two global states), 4-c (0x50 bytes), 4-g1 (nextid order).
 * ENGINE_PORT_DESIGN.md: C4a/C4b/C4c.
 *
 * Pending points kept in the code as P-xx markers:
 *   P-01  names of key +0x00/+0x04 and packet iif/oif sources
 *   P-03  producer source field of attr3 (nextid); consumer is implemented
 *   P-06  reachability of attr1=0xffffffff private states from imq
 *   P-13  vendor's special skb shapes (active_extensions gates, _nfct
 *         branch, non-linear headers).  Only the linear main path is ported.
 *   P-14  sysfs "linear_print_rules" group (debug only, not data plane)
 */

#include <linux/module.h>
#include <linux/slab.h>
#include <linux/types.h>
#include <linux/kernel.h>
#include <linux/string.h>
#include <linux/errno.h>
#include <linux/skbuff.h>
#include <linux/netlink.h>
#include <linux/rtnetlink.h>
#include <linux/if_ether.h>
#include <linux/jhash.h>
#include <linux/rculist.h>
#include <linux/vmalloc.h>
#include <linux/log2.h>
#include <linux/cpumask.h>
#include <linux/random.h>
#include <linux/timer.h>
#include <linux/jiffies.h>
#include <linux/build_bug.h>
#include <net/netlink.h>
#include <net/pkt_cls.h>
#include <net/sch_generic.h>
#include <net/dst.h>

/* KO726:cls_linear.ko .bss = 0x120 = 2 * 0x90 (CONTRACT 4-b). */
#define LINEAR_STATE_COUNT		2
/* Vendor policy array maxtype = 4 (KO726 .rodata 0x00..0x4f). */
#define LINEAR_MAX_ATTR			4
/* linear_change: 0xffff < rule_count rejects; max accepted count is 0x10000. */
#define LINEAR_MAX_RULES		0x10000u
/* linear_cache_grow: want capped at 0x100000 entries. */
#define LINEAR_HASH_MAX			0x100000u

/* Vendor TCA_OPTIONS nested attribute numbers (not upstream tc enums). */
enum {
	LINEAR_ATTR_UNSPEC,
	LINEAR_ATTR_TREE_ID,	/* u32: 0/1 global state, 0xffffffff private */
	LINEAR_ATTR_CLASSID,	/* u32: HTB target classid */
	LINEAR_ATTR_NEXT_ID,	/* u32: 0=tail, else insert before handle */
	LINEAR_ATTR_KEY,	/* binary, exactly 0x50 */
};

/**
 * struct linear_key - 0x50-byte match key, copied verbatim from attr4.
 *
 * CONTRACT 2.5.3.2 / sec1 §3.3.  Layout is locked by the on-wire format:
 * NET:0x931cc inserts 0x50 bytes (OBJ:0x931cc @0x93358) and
 * CL726:0x100f58 does memcpy(f + 0x4c, nla_data(attr4), 0x50).
 * +0x00/+0x04 are the two scalar constraints (packet iif/oif); semantic
 * names remain P-01.  proto is the raw u16 value of skb->protocol
 * (0x0300 = ETH_P_ALL wildcard on little endian).
 */
struct linear_key {
	u32	iif;		/* +0x00: 0 = wildcard, else must equal pkt iif */
	u32	oif;		/* +0x04: 0 = wildcard, else must equal pkt oif */
	u8	iif_required;	/* +0x08: require pkt iif != 0 */
	u8	oif_required;	/* +0x09: require pkt oif != 0 */
	u16	proto;		/* +0x0a: raw skb->protocol, 0x0300 = any */
	u32	src[4];		/* +0x0c: IPv4 uses [0] only */
	u32	srcmask[4];	/* +0x1c */
	u32	dst[4];		/* +0x2c */
	u32	dstmask[4];	/* +0x3c */
	u32	mark;		/* +0x4c: 12-bit mark, 0xffffffff = wildcard */
};

static_assert(sizeof(struct linear_key) == 0x50);

struct linear_cache_entry;
struct linear_filter;

/**
 * struct linear_cache - 0x28-byte generation-tagged lookup cache.
 *
 * CL726:0x100ce8 allocates this object (kmalloc zeroed), generation=1,
 * random hash_seed, hash_size entries of 0x40 bytes via vzalloc.
 */
struct linear_cache {
	struct rcu_head		rcu;		/* +0x00 */
	u32			generation;	/* +0x10 */
	u32			hash_seed;	/* +0x14 */
	u32			hash_size;	/* +0x18 */
	u32			pad;		/* +0x1c */
	struct linear_cache_entry *hash;	/* +0x20 */
};

static_assert(sizeof(struct linear_cache) == 0x28);

/**
 * struct linear_cache_entry - 0x40-byte bucket.
 *
 * CL726:0x1005c0: lock +0x00, generation +0x04, 11 x u32 key at +0x08,
 * cached filter pointer at +0x38.  The key copy is 0x2c bytes.
 */
struct linear_cache_entry {
	spinlock_t			lock;		/* +0x00 */
	u32				generation;	/* +0x04 */
	u32				key[11];	/* +0x08 (0x2c bytes) */
	u32				pad;		/* +0x34 */
	struct linear_filter __rcu	*filter;	/* +0x38 */
};

static_assert(sizeof(struct linear_cache_entry) == 0x40);

/**
 * struct linear_filter - 0xb0-byte filter object.
 *
 * CONTRACT 2.5.3.1 / sec2 §2.3.1.  CL726:0x1005c0 reaches the key at
 * filter+0x4c, classid at +0xa0 and qdisc at +0xa8; CL726:0x100a74 copies
 * classid+pad and qdisc into the 16-byte ll_classify_result.
 * Vendor leaves 4 unused bytes at +0x9c..+0x9f between the key and
 * classid; keep the explicit pad so the documented offsets hold.
 */
struct linear_filter {
	struct rcu_head		rcu;		/* +0x00: kfree_rcu(f, rcu) */
	struct rb_node		node;		/* +0x10: key = handle */
	struct list_head	list;		/* +0x28: state->filters */
	struct list_head	dead;		/* +0x38: state->dead */
	u32			handle;		/* +0x48: tcm_handle, rb key */
	struct linear_key	key;		/* +0x4c: 0x50-byte match key */
	u32			pad;		/* +0x9c: vendor hole */
	u32			classid;	/* +0xa0 */
	struct Qdisc __rcu	*qdisc;		/* +0xa8: tcf_block_q() at change */
};

static_assert(sizeof(struct linear_filter) == 0xb0);
static_assert(offsetof(struct linear_filter, key) == 0x4c);
static_assert(offsetof(struct linear_filter, classid) == 0xa0);
static_assert(offsetof(struct linear_filter, qdisc) == 0xa8);

/**
 * struct linear_state - 0x90-byte classifier state.
 *
 * CONTRACT 2.5.3.1.  Two global instances live in .bss; attr1=0xffffffff
 * creates a private one for non-imq tcf_proto users.  is_global is set
 * for the static array only and makes linear_destroy a no-op.
 */
struct linear_state {
	u8			is_global;	/* +0x00 */
	u8			pad0[7];
	struct rcu_head		rcu;		/* +0x08 */
	struct rb_root		rb_root;	/* +0x18: handle indexed */
	struct list_head	filters;	/* +0x20: ordered match list */
	struct list_head	dead;		/* +0x30: RCU-deferred free */
	spinlock_t		lock;		/* +0x40 */
	u32			rule_count;	/* +0x44 */
	u32			src_constrained;/* +0x48 */
	u32			dst_constrained;/* +0x4c */
	u32			mark_constrained;/* +0x50 */
	u32			pad1;
	struct linear_cache	*cache;		/* +0x58 */
	unsigned long		last_invalidate;/* +0x60 */
	struct timer_list	timer;		/* +0x68 */
};

static_assert(sizeof(struct linear_state) == 0x90);

/* Two global states only: TREE (type0) is served by cls_fw. */
static struct linear_state linear_states[LINEAR_STATE_COUNT];

/* 6.18 prerequisite: C1.patch defines ll_classify_result in sch_generic.h. */
void linear_lockless_classify(struct sk_buff *skb, u32 clstreeid,
			      struct ll_classify_result *res);

static const struct nla_policy linear_policy[LINEAR_MAX_ATTR + 1] = {
	[LINEAR_ATTR_TREE_ID]	= { .type = NLA_U32 },
	[LINEAR_ATTR_CLASSID]	= { .type = NLA_U32 },
	[LINEAR_ATTR_NEXT_ID]	= { .type = NLA_U32 },
	/* Vendor NLA_BINARY len=0x50, but 5.6 only checked attrlen > 0x50;
	 * 6.18 enforces the exact length as a hardening (design K6).
	 */
	[LINEAR_ATTR_KEY]	= NLA_POLICY_EXACT_LEN(sizeof(struct linear_key)),
};

static void linear_cache_free(struct linear_cache *cache)
{
	if (cache->hash)
		vfree(cache->hash);
	kfree(cache);
}

/* CL726:0x100458: call_rcu callback for a replaced cache. */
static void linear_cache_rcu_free(struct rcu_head *head)
{
	linear_cache_free(container_of(head, struct linear_cache, rcu));
}

/* CL726:0x1012d8: unlink every filter from state->dead and free via RCU. */
static void __linear_purge_dead(struct linear_state *st)
{
	struct linear_filter *f, *tmp;

	list_for_each_entry_safe(f, tmp, &st->dead, dead) {
		list_del(&f->dead);
		kfree_rcu(f, rcu);
	}
}

/* CL726:0x1013d4: clear all filters of a state (private destroy / module exit). */
static void linear_state_clear(struct linear_state *st)
{
	struct linear_filter *f, *tmp;

	spin_lock_bh(&st->lock);
	list_for_each_entry_safe(f, tmp, &st->filters, list) {
		list_del_rcu(&f->list);
		rb_erase(&f->node, &st->rb_root);
		WRITE_ONCE(f->classid, 0);
		smp_wmb();			/* vendor dsb st */
		WRITE_ONCE(f->qdisc, NULL);
		smp_wmb();			/* vendor dsb st */
		list_add(&f->dead, &st->dead);
	}
	spin_unlock_bh(&st->lock);
	st->rule_count = 0;
}

/*
 * CL726:0x101348: free cache/timer/dead list of a detached state.
 *
 * Vendor order is cache free -> del_timer_sync, but its timer callback
 * dereferences st->cache; stopping the timer first removes a UAF window
 * when the RCU callback races the invalidation timer (6.18 hardening).
 */
static void linear_state_rcu_cleanup(struct rcu_head *head)
{
	struct linear_state *st = container_of(head, struct linear_state, rcu);

	timer_delete_sync(&st->timer);
	if (st->cache) {
		linear_cache_free(st->cache);
		st->cache = NULL;
	}
	__linear_purge_dead(st);
}

/* CL726:0x101378: private state release. */
static void linear_state_rcu_free(struct rcu_head *head)
{
	struct linear_state *st = container_of(head, struct linear_state, rcu);

	linear_state_rcu_cleanup(head);
	kfree(st);
}

/*
 * CL726:0x101390: invalidate cached lookups and drain the dead list.
 * Vendor increments the cache generation (skipping 0), issues a barrier,
 * then takes the state lock while purging dead filters.
 */
static void linear_state_invalidate_timer(struct timer_list *timer)
{
	struct linear_state *st = timer_container_of(st, timer, timer);
	struct linear_cache *cache = READ_ONCE(st->cache);
	u32 generation;

	if (cache) {
		generation = cache->generation + 1;
		if (!generation)
			generation = 1;
		WRITE_ONCE(cache->generation, generation);
		smp_wmb();			/* vendor dsb st */
	}

	spin_lock_bh(&st->lock);
	__linear_purge_dead(st);
	spin_unlock_bh(&st->lock);
}

/*
 * CL726:0x1003e4: arm the invalidation timer.
 *
 * Vendor uses literal jiffies+100 and last_invalidate+1000.  With the
 * RouterOS/6.18 HZ=100 configuration this is nominally 1 s / 10 s; the
 * CONTRACT's "~100 ms / 1 s" wording assumes HZ=1000.  Tick counts are
 * kept identical to the vendor binary.
 */
static void linear_arm_invalidate(struct linear_state *st)
{
	if (!timer_pending(&st->timer))
		st->last_invalidate = jiffies;
	else if (time_after(jiffies, st->last_invalidate + 1000))
		return;
	mod_timer(&st->timer, jiffies + 100);
}

/*
 * CL726:0x100ce8: grow the lookup cache.
 *
 * want = roundup_pow_of_two(max(rule_count, 2) * num_online_cpus * 4),
 * capped at 0x100000 entries of 0x40 bytes.  An existing cache large
 * enough is kept.  The old cache is released through call_rcu.
 */
static void linear_cache_grow(struct linear_state *st)
{
	struct linear_cache *cache, *old;
	u32 want = st->rule_count;

	if (want < 2)
		want = 2;
	want *= num_online_cpus();
	want *= 4;
	want = roundup_pow_of_two(want);
	if (want > LINEAR_HASH_MAX)
		want = LINEAR_HASH_MAX;

	old = READ_ONCE(st->cache);
	if (old && old->hash_size >= want)
		return;

	cache = kzalloc(sizeof(*cache), GFP_KERNEL);
	if (!cache)
		return;
	cache->generation = 1;
	get_random_bytes(&cache->hash_seed, sizeof(cache->hash_seed));
	cache->hash_size = want;
	cache->hash = vzalloc((size_t)want * sizeof(struct linear_cache_entry));
	if (!cache->hash) {
		pr_err("linear: could not alloc %u\n", want << 6);
		linear_cache_free(cache);
		return;
	}

	pr_info("linear %p: new cache rule_count:%u hash_size:%u\n",
		st, st->rule_count, want);
	WRITE_ONCE(st->cache, cache);
	if (old)
		call_rcu(&old->rcu, linear_cache_rcu_free);
}

/*
 * Read the packet addresses for the 11 x u32 lookup key.
 *
 * Vendor CL726:0x1005c0 reads directly from skb->head + skb->network_header
 * (offsets +0x0c/+0x10 for IPv4, +0x08.. for IPv6) and has a special
 * _nfct-based branch; the latter is P-13 and is not ported.  For 6.18 we use
 * skb_network_offset()/skb_header_pointer() so non-linear or truncated skbs
 * cannot make the classifier read past the buffer (design C4c hardening).
 * Returns false when the packet is not IPv4/IPv6 or the headers are not
 * available; the caller then reports no match.
 */
static bool linear_pkt_addrs(const struct sk_buff *skb, u16 proto,
			     u32 *src, u32 *dst)
{
	int off = skb_network_offset(skb);
	int i;

	for (i = 0; i < 4; i++) {
		src[i] = 0;
		dst[i] = 0;
	}

	if (unlikely(off < 0))
		return false;

	if (proto == htons(ETH_P_IP)) {
		if (likely(off + 20 <= skb_headlen(skb))) {
			const u8 *p = skb->data + off + 12;

			memcpy(src, p, sizeof(u32));
			memcpy(dst, p + 4, sizeof(u32));
		} else {
			u8 buf[8];
			const u8 *p = skb_header_pointer(skb, off + 12,
							 sizeof(buf), buf);

			if (!p)
				return false;
			memcpy(src, p, sizeof(u32));
			memcpy(dst, p + 4, sizeof(u32));
		}
		return true;
	}

	if (proto == htons(ETH_P_IPV6)) {
		if (likely(off + 40 <= skb_headlen(skb))) {
			const u8 *p = skb->data + off + 8;

			memcpy(src, p, 16);
			memcpy(dst, p + 16, 16);
		} else {
			u8 buf[32];
			const u8 *p = skb_header_pointer(skb, off + 8,
							 sizeof(buf), buf);

			if (!p)
				return false;
			memcpy(src, p, 16);
			memcpy(dst, p + 16, 16);
		}
		return true;
	}

	return false;
}

/*
 * Output interface for the key (+0x04 / oif constraint).
 *
 * CL726:0x1005c0: only when the POST_ROUTING marker (skb->layer7seen) is
 * set, the refdst is present and dst->xfrm is NULL does the vendor use
 * dst->dev->ifindex; otherwise 0.  layer7seen is added to 6.18 by the WP-B
 * B-kernel.patch (B1).  P-13: vendor's active_extensions override for the
 * iif/oif pair is not reproduced because 6.18's skb_ext_id assignments
 * differ from the 5.6 layout.
 */
static u32 linear_pkt_oif(const struct sk_buff *skb)
{
	struct dst_entry *dst;

	if (!skb->layer7seen)
		return 0;

	dst = skb_dst(skb);
	if (!dst || !dst->dev || dst_xfrm(dst))
		return 0;

	return dst->dev->ifindex;
}

static bool linear_key_src_masked(const struct linear_key *key)
{
	int i;

	for (i = 0; i < 4; i++)
		if (key->srcmask[i])
			return true;
	return false;
}

static bool linear_key_dst_masked(const struct linear_key *key)
{
	int i;

	for (i = 0; i < 4; i++)
		if (key->dstmask[i])
			return true;
	return false;
}

/*
 * Filter match test, CL726:0x1005c0.
 *
 * Order follows the vendor condition tree: required flags, scalar iif/oif,
 * protocol, address masks, mark.  All tests are pure AND so the order is
 * not semantically significant.
 */
static bool linear_key_match(const struct linear_key *key, const u32 *pkt)
{
	int i;

	if (key->iif_required && !pkt[1])
		return false;
	if (key->oif_required && !pkt[2])
		return false;
	if (key->iif && key->iif != pkt[1])
		return false;
	if (key->oif && key->oif != pkt[2])
		return false;
	if (key->proto != htons(ETH_P_ALL) && key->proto != (u16)pkt[0])
		return false;

	for (i = 0; i < 4; i++)
		if ((pkt[3 + i] & key->srcmask[i]) != key->src[i])
			return false;
	for (i = 0; i < 4; i++)
		if ((pkt[7 + i] & key->dstmask[i]) != key->dst[i])
			return false;

	if (key->mark != 0xffffffff &&
	    key->mark != ((pkt[0] >> 16) & 0xfff))
		return false;

	return true;
}

static struct linear_filter *linear_find(const struct linear_state *st,
					 u32 handle)
{
	struct rb_node *node = st->rb_root.rb_node;

	while (node) {
		struct linear_filter *f =
			rb_entry(node, struct linear_filter, node);

		if (handle < f->handle)
			node = node->rb_left;
		else if (handle > f->handle)
			node = node->rb_right;
		else
			return f;
	}
	return NULL;
}

static void linear_rb_insert(struct linear_state *st, struct linear_filter *f)
{
	struct rb_node **p = &st->rb_root.rb_node;
	struct rb_node *parent = NULL;

	while (*p) {
		struct linear_filter *tmp;

		parent = *p;
		tmp = rb_entry(parent, struct linear_filter, node);
		if (f->handle < tmp->handle)
			p = &parent->rb_left;
		else
			p = &parent->rb_right;
	}

	rb_link_node(&f->node, parent, p);
	rb_insert_color(&f->node, &st->rb_root);
}

/*
 * CL726:0x1005c0 (FUN_001005c0): generation-tagged cache + ordered scan.
 *
 * Lockless callers reach this under local_bh_disable(); the cache entry lock
 * protects key+generation+filter.  Filters are RCU-freed: list_del_rcu()
 * keeps f->list.next intact so a concurrent forward scan can finish, and
 * the actual free happens after the invalidation timer in __linear_purge_dead.
 */
static struct linear_filter *linear_lookup(struct sk_buff *skb,
					   struct linear_state *st)
{
	struct linear_cache *cache = READ_ONCE(st->cache);
	struct linear_cache_entry *ce;
	struct linear_filter *f, *found = NULL;
	u32 k[11];
	u32 hash, index, generation;
	u16 proto;

	if (unlikely(!cache))
		return NULL;

	proto = (u16)skb->protocol;
	k[0] = proto;
	if (st->mark_constrained)
		k[0] |= ((skb->mark >> 12) & 0xfff) << 16;
	/* P-13: vendor zeroes iif when active_extensions bit1 is set. */
	k[1] = skb->skb_iif;
	k[2] = linear_pkt_oif(skb);

	if (!linear_pkt_addrs(skb, proto, &k[3], &k[7]))
		return NULL;

	/* Unconstrained key halves are zeroed to improve cache reuse. */
	if (!st->src_constrained)
		memset(&k[3], 0, 4 * sizeof(u32));
	if (!st->dst_constrained)
		memset(&k[7], 0, 4 * sizeof(u32));

	hash = jhash2(k, ARRAY_SIZE(k), cache->hash_seed);
	index = hash & (cache->hash_size - 1);
	ce = &cache->hash[index];

	spin_lock_bh(&ce->lock);

	generation = READ_ONCE(cache->generation);
	if (READ_ONCE(ce->generation) == generation &&
	    !memcmp(ce->key, k, sizeof(k))) {
		found = rcu_dereference_protected(ce->filter,
						  lockdep_is_held(&ce->lock));
		spin_unlock_bh(&ce->lock);
		return found;
	}

	WRITE_ONCE(ce->generation, generation);
	memcpy(ce->key, k, sizeof(k));

	list_for_each_entry(f, &st->filters, list) {
		if (linear_key_match(&f->key, k)) {
			found = f;
			break;
		}
	}

	rcu_assign_pointer(ce->filter, found);
	spin_unlock_bh(&ce->lock);

	return found;
}

/*
 * CL726:0x100a74: exported lockless entry point.
 *
 * clstreeid is an integer (0 = CLS_IN_OUT, 1 = CLS_TOTAL), not a pointer;
 * imq calls it directly from its NF hook / type cascade.  Vendor does not
 * range check; the clstreeid >= 2 guard is a 6.18 hardening (design C4c).
 * P-06: private states (attr1=0xffffffff) are only reachable through
 * tp->root, never through this global-state array.
 */
void linear_lockless_classify(struct sk_buff *skb, u32 clstreeid,
			      struct ll_classify_result *res)
{
	struct linear_state *st;
	struct linear_filter *f;

	if (unlikely(clstreeid >= LINEAR_STATE_COUNT))
		return;

	st = &linear_states[clstreeid];
	if (!READ_ONCE(st->rule_count))
		return;

	f = linear_lookup(skb, st);
	if (!f)
		return;

	res->classid = READ_ONCE(f->classid);
	res->pad = 0;			/* vendor copies classid+pad as one u64 */
	res->qdisc = READ_ONCE(f->qdisc);
}
EXPORT_SYMBOL(linear_lockless_classify);

/* CL726:0x100ab8: locked tcf_proto_ops.classify. */
static int linear_classify(struct sk_buff *skb, const struct tcf_proto *tp,
			   struct tcf_result *res)
{
	struct linear_state *st = rcu_dereference_bh(tp->root);
	struct linear_filter *f;
	u32 classid;

	if (!st)
		return -1;

	f = linear_lookup(skb, st);
	if (!f)
		return -1;

	classid = READ_ONCE(f->classid);
	if (!classid)
		return -1;

	res->class = 0;
	res->classid = classid;
	return 0;
}

/* CL726:0x100330: nothing to allocate for tcf_proto init. */
static int linear_init(struct tcf_proto *tp)
{
	return 0;
}

/*
 * CL726:0x100f58: create a filter (vendor does not support replacement,
 * hence *arg must be NULL).
 *
 * attr1 selects the state: 0/1 -> global array; 0xffffffff -> new private
 * state hung off tp->root; everything else is rejected.  Vendor has no upper
 * bound (attr1=2 is explicitly -EINVAL, larger values index OOB); 6.18
 * rejects all values outside 0/1/0xffffffff (design K6).
 */
static int linear_change(struct net *net, struct sk_buff *in_skb,
			 struct tcf_proto *tp, unsigned long base,
			 u32 handle, struct nlattr **tca, void **arg,
			 u32 flags, struct netlink_ext_ack *extack)
{
	struct linear_state *st;
	struct linear_filter *f, *anchor = NULL;
	struct nlattr *opt = tca[TCA_OPTIONS];
	struct nlattr *tb[LINEAR_MAX_ATTR + 1];
	u32 tree_id, next_id;
	int err;

	if (!opt || !handle)
		return -EINVAL;
	if (*arg)
		return -EINVAL;

	err = nla_parse_nested_deprecated(tb, LINEAR_MAX_ATTR, opt,
					  linear_policy, extack);
	if (err < 0)
		return err;

	if (!tb[LINEAR_ATTR_TREE_ID] || !tb[LINEAR_ATTR_CLASSID] ||
	    !tb[LINEAR_ATTR_NEXT_ID] || !tb[LINEAR_ATTR_KEY])
		return -EINVAL;

	if (nla_len(tb[LINEAR_ATTR_KEY]) != (int)sizeof(struct linear_key)) {
		NL_SET_ERR_MSG_MOD(extack, "linear: key must be exactly 0x50 bytes");
		return -EINVAL;
	}

	if (tcf_block_shared(tp->chain->block)) {
		NL_SET_ERR_MSG_MOD(extack, "linear: shared blocks are not supported");
		return -EOPNOTSUPP;
	}

	st = rtnl_dereference(tp->root);
	if (!st) {
		tree_id = nla_get_u32(tb[LINEAR_ATTR_TREE_ID]);

		if (tree_id == 0xffffffffu) {
			st = kzalloc(sizeof(*st), GFP_KERNEL);
			if (!st)
				return -ENOMEM;
			INIT_LIST_HEAD(&st->filters);
			INIT_LIST_HEAD(&st->dead);
			spin_lock_init(&st->lock);
			timer_setup(&st->timer,
				    linear_state_invalidate_timer, 0);
			linear_cache_grow(st);
			if (!st->cache) {
				kfree(st);
				return -ENOMEM;
			}
			rcu_assign_pointer(tp->root, st);
		} else if (tree_id < LINEAR_STATE_COUNT) {
			st = &linear_states[tree_id];
			linear_cache_grow(st);
			if (!st->cache)
				return -ENOMEM;
			rcu_assign_pointer(tp->root, st);
		} else {
			return -EINVAL;
		}
	}

	f = kzalloc(sizeof(*f), GFP_KERNEL);
	if (!f)
		return -ENOMEM;

	f->handle = handle;

	if (st->rule_count >= LINEAR_MAX_RULES) {
		kfree(f);
		pr_err("linear %p: rule_count %u >= %u\n",
		       st, st->rule_count, LINEAR_MAX_RULES);
		return -ENOSPC;
	}

	memcpy(&f->key, nla_data(tb[LINEAR_ATTR_KEY]), sizeof(f->key));
	f->classid = nla_get_u32(tb[LINEAR_ATTR_CLASSID]);
	RCU_INIT_POINTER(f->qdisc, tcf_block_q(tp->chain->block));

	/*
	 * attr3 nextid: 0 appends at the tail; non-zero finds the filter with
	 * that handle and inserts the new one immediately before it.  A miss
	 * is fatal (-EINVAL) exactly as in the vendor.  P-03: the producer of
	 * this field inside nova/bin/net 0x999a0 is still unnamed.
	 */
	next_id = nla_get_u32(tb[LINEAR_ATTR_NEXT_ID]);
	if (next_id) {
		anchor = linear_find(st, next_id);
		if (!anchor) {
			kfree(f);
			pr_err("linear %p: change no nextid:%x\n", st, next_id);
			return -EINVAL;
		}
	}

	st->rule_count++;
	if (linear_key_src_masked(&f->key))
		st->src_constrained++;
	if (linear_key_dst_masked(&f->key))
		st->dst_constrained++;
	if (f->key.mark != 0xffffffff)
		st->mark_constrained++;

	linear_cache_grow(st);

	if (anchor)
		list_add_tail_rcu(&f->list, &anchor->list);
	else
		list_add_tail_rcu(&f->list, &st->filters);

	linear_arm_invalidate(st);

	linear_rb_insert(st, f);
	*arg = f;
	return 0;
}

/*
 * CL726:0x100e20: delete a filter.
 *
 * Unlink from list/rb, adjust counters, arm cache invalidation, publish
 * classid=0 before qdisc=NULL (with barriers), then park the filter on the
 * dead list.  The timer drains that list via kfree_rcu(); *last tells the
 * caller whether the rule set became empty.
 */
static int linear_delete(struct tcf_proto *tp, void *arg, bool *last,
			 bool rtnl_held, struct netlink_ext_ack *extack)
{
	struct linear_state *st = rtnl_dereference(tp->root);
	struct linear_filter *f = arg;

	if (!st || !f)
		return -EINVAL;

	list_del_rcu(&f->list);
	rb_erase(&f->node, &st->rb_root);

	if (st->rule_count)
		st->rule_count--;
	if (linear_key_src_masked(&f->key))
		st->src_constrained--;
	if (linear_key_dst_masked(&f->key))
		st->dst_constrained--;
	if (f->key.mark != 0xffffffff)
		st->mark_constrained--;

	linear_arm_invalidate(st);
	linear_cache_grow(st);

	WRITE_ONCE(f->classid, 0);
	smp_wmb();			/* vendor dsb st */
	WRITE_ONCE(f->qdisc, NULL);
	smp_wmb();			/* vendor dsb st */

	spin_lock_bh(&st->lock);
	list_add(&f->dead, &st->dead);
	spin_unlock_bh(&st->lock);

	*last = (st->rule_count == 0);
	return 0;
}

/* CL726:0x10148c: private states are RCU-freed; global states are static. */
static void linear_destroy(struct tcf_proto *tp, bool rtnl_held,
			   struct netlink_ext_ack *extack)
{
	struct linear_state *st = rtnl_dereference(tp->root);

	if (!st || st->is_global)
		return;

	linear_state_clear(st);
	call_rcu(&st->rcu, linear_state_rcu_free);
}

/* CL726:0x1014c8: rb-tree lookup by handle. */
static void *linear_get(struct tcf_proto *tp, u32 handle)
{
	struct linear_state *st = tp->root;

	if (!st)
		return NULL;
	return linear_find(st, handle);
}

/* CL726:0x100338: walk the ordered filter list. */
static void linear_walk(struct tcf_proto *tp, struct tcf_walker *arg,
			bool rtnl_held)
{
	struct linear_state *st = tp->root;
	struct linear_filter *f;

	if (!st) {
		arg->stop = 1;
		return;
	}
	if (arg->stop)
		return;

	list_for_each_entry(f, &st->filters, list) {
		if (!tc_cls_stats_dump(tp, arg, f))
			return;
	}
}

/*
 * CL726:0x10047c: dump handle, attr2 classid and attr4 key inside
 * TCA_OPTIONS.  attr1 (tree id) and attr3 (nextid) are producer-side only
 * and are not dumped, matching the vendor.
 */
static int linear_dump(struct net *net, struct tcf_proto *tp, void *fh,
		       struct sk_buff *skb, struct tcmsg *t, bool rtnl_held)
{
	struct linear_filter *f = fh;
	struct nlattr *nest;

	if (!f)
		return skb->len;

	t->tcm_handle = f->handle;

	if (!READ_ONCE(f->classid))
		return skb->len;

	nest = nla_nest_start_noflag(skb, TCA_OPTIONS);
	if (!nest)
		goto nla_put_failure;

	if (nla_put_u32(skb, LINEAR_ATTR_CLASSID, READ_ONCE(f->classid)))
		goto nla_put_failure;
	if (nla_put(skb, LINEAR_ATTR_KEY, sizeof(f->key), &f->key))
		goto nla_put_failure;

	nla_nest_end(skb, nest);
	return skb->len;

nla_put_failure:
	nla_nest_cancel(skb, nest);
	return -1;
}

static struct tcf_proto_ops cls_linear_ops __read_mostly = {
	.kind		= "linear",
	.classify	= linear_classify,
	.init		= linear_init,
	.destroy	= linear_destroy,
	.get		= linear_get,
	.change		= linear_change,
	.delete		= linear_delete,
	.walk		= linear_walk,
	.dump		= linear_dump,
	.owner		= THIS_MODULE,
};

/*
 * CL726:0x101504 / 0x101618: initialize the two static states, register the
 * classifier, and on exit detach filters and wait for all RCU callbacks.
 * Vendor also creates the "linear_print_rules" sysfs group; that debug-only
 * facility is deferred (P-14) and does not participate in classification.
 */
static int __init cls_linear_init(void)
{
	int i;

	for (i = 0; i < LINEAR_STATE_COUNT; i++) {
		struct linear_state *st = &linear_states[i];

		st->is_global = 1;
		INIT_LIST_HEAD(&st->filters);
		INIT_LIST_HEAD(&st->dead);
		spin_lock_init(&st->lock);
		timer_setup(&st->timer, linear_state_invalidate_timer, 0);
	}

	return register_tcf_proto_ops(&cls_linear_ops);
}

static void __exit cls_linear_exit(void)
{
	int i;

	unregister_tcf_proto_ops(&cls_linear_ops);

	for (i = 0; i < LINEAR_STATE_COUNT; i++) {
		linear_state_clear(&linear_states[i]);
		call_rcu(&linear_states[i].rcu, linear_state_rcu_cleanup);
	}
	rcu_barrier();
}

module_init(cls_linear_init);
module_exit(cls_linear_exit);

MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("RouterOS 7.26 linear classifier");
MODULE_ALIAS_NET_CLS("linear");
