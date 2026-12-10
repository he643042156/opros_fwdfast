// SPDX-License-Identifier: GPL-2.0
/*
 * xt_layer7.c - "layer7" netfilter match (l7-filter) for RouterOS parity.
 *
 * Recovered from the official RouterOS 7.26beta7 arm64 module
 *   work/rootfs/lib/modules/5.6.3/net/netfilter/xt_layer7.ko
 *   sha256 c533922fdb6ce95278ea8e0dc41621a6906c5fe73b073846bbd8410821f96632
 *
 * REA evidence (Ghidra 12.2, work/module/xt_layer7/functions):
 *   0x101b88 init_module          xt_register_matches(&match, 1)
 *   0x101ba0 cleanup_module       xt_unregister_matches(&match, 1)
 *   0x1003d0 check               pattern compile + global refcounted cache
 *   0x100550 match               l7 data collection + regexp execution
 *   0x100328 destroy             pattern cache refcount drop
 *   0x1015e8 regcomp              Henry Spencer regexp compiler (l7 variant)
 *   0x101780 regexec              matching engine
 *   0x100e24 regerror             printk("<3>Regexp: %s\n", s)
 *   0x100e38 my_strcspn
 *   0x100a18 regmatch / 0x100db8 regtry ...
 * Registration object at file VA 0x101900: name "layer7", revision 0,
 *   family AF_INET (2), matchsize 0x2010, match/check/destroy pointers above.
 *
 * Userspace contract (official net 0xa9d74, REA corpus work/pseudocode_user/
 * nova__bin__net): FUN_000a87a0(rule, "layer7", 0x2010); matchinfo:
 *   +0x0000 u32 protocol id ( /ip firewall layer7-protocol object id )
 *   +0x0004 char pattern[8192]  ( pattern text, copied from /nova/store/net/
 *                                 layer7protos via the protocol object )
 *   +0x2004 u8  invert
 *   +0x2008 u64 kernel-private cache pointer (set by check; zero on input)
 * sizeof == 0x2010.
 *
 * Kernel-side behaviour of the official binary (0x100550):
 *   - only IPv4 TCP/UDP/ICMP, skb must carry a conntrack;
 *   - master conntrack = walk ct->master chain to the root (FTP children);
 *   - give up (no more appending) when master layer7 proto id != 0, when the
 *     conntrack ACCT extension (NF_CT_EXT_ACCT id 3) says more than 10
 *     packets, or when app_data_len == 2048 (maxdatalen);
 *   - otherwise append up to 2047 bytes of application payload, stripping
 *     NULs and lower-casing ASCII, then run the cached regexp;
 *   - regexec may return -1 ("regexp too complex", MikroTik depth patch),
 *     which is logged and treated as no-match;
 *   - on regex match master layer7 proto id := rule proto id;
 *   - per-skb "seen" marker is bit 13 (0x2000) of the vendor skb flag word
 *     at +0x8a, i.e. the RouterOS sk_buff field "layer7seen" (the vendor
 *     nf_reset_ct clears it; see include/linux/skbuff.h in kernel #149).
 *     Our 6.18 kernel carries the same field, so use it directly.
 *
 * 6.18 structural rework (documented deviation, R-01 anchor = official):
 *   - RouterOS patches struct nf_conn with
 *       { u32 app_proto_id; u32 app_data_len; char *app_data; }
 *     at the vendor offsets 0xb8/0xbc/0xc0 (nf_conntrack_free frees
 *     app_data).  Our kernel's struct nf_conn has no such fields and 6.18
 *     no longer allows out-of-tree conntrack extension ids.  We therefore
 *     keep the identical per-master-conntrack state in a module-private
 *     hash table keyed by the master conntrack pointer, with a full-tuple
 *     discriminator against address reuse, and free entries from a
 *     per-netns conntrack event notifier (NF_CT_EV_DESTROY).
 *   - The official "unknown" marker is proto id 0xffffffff; the child
 *     conntrack copy (only used for /proc/net/nf_conntrack l7proto=) is
 *     not reproduced because our kernel's conntrack proc has no l7proto
 *     field; it does not affect match verdicts.
 *   - RouterOS log_message(topics={8,2}, ...) is replaced by
 *     pr_info_ratelimited()/net_ratelimit() (kernel #149 exports no
 *     RouterOS log_message).
 *   - maxdatalen=2048 and num_packets=10 are fixed, exactly like the
 *     official module (no module parameters, no /proc/net/layer7_numpackets).
 */

#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/build_bug.h>
#include <linux/slab.h>
#include <linux/string.h>
#include <linux/spinlock.h>
#include <linux/skbuff.h>
#include <linux/ctype.h>
#include <linux/ip.h>
#include <linux/hash.h>
#include <linux/jhash.h>
#include <linux/netfilter/x_tables.h>
#include <linux/netfilter/nf_conntrack_common.h>
#include <net/net_namespace.h>
#include <net/netfilter/nf_conntrack.h>
#include <net/netfilter/nf_conntrack_acct.h>
#include <net/netfilter/nf_conntrack_ecache.h>
#include <net/netfilter/nf_conntrack_extend.h>
#include <net/netfilter/nf_conntrack_tuple.h>

#include "regexp.h"

#define L7_MAX_PATTERN_LEN	8192	/* official xt_layer7_info.pattern[] */
#define L7_MAXDATALEN		2048	/* official cmp #0x800 */
#define L7_NUM_PACKETS		10	/* official cmp #0xa */

/* Compiled-pattern cache node; mirrors official layout semantics at
 * check() 0x1003d0: next/prev/refcnt/proto/pattern-copy/compiled-regexp.
 */
struct l7_pattern {
	struct list_head list;
	int refcnt;
	u32 protocol_id;
	char *regex_string;	/* lower-cased copy of the rule pattern */
	regexp *pattern;	/* regcomp() result, NULL if compile failed */
};

/*
 * Userspace-visible matchinfo.  Offsets and total size (0x2010) are the
 * ABI contract with the official net binary; do not reorder.
 */
struct xt_layer7_info {
	__u32 protocol;				/* +0x0000 */
	char pattern[L7_MAX_PATTERN_LEN];	/* +0x0004 */
	__u8 invert;				/* +0x2004 */
	__u8 pad[3];				/* +0x2005 */
	struct l7_pattern *cache;		/* +0x2008 (kernel-private) */
} __aligned(8);

static_assert(sizeof(struct xt_layer7_info) == 0x2010);

/* Per-master-conntrack l7 state; replaces the vendor nf_conn fields
 * {app_proto_id, app_data_len, app_data} (vendor offsets 0xb8/0xbc/0xc0).
 */
struct l7_ct_state {
	struct hlist_node node;
	struct nf_conn *master;
	u32 cookie;		/* guards against ct pointer reuse */
	u32 proto_id;		/* 0 = undecided, 0xffffffff = unknown */
	u32 data_len;
	char *data;		/* kmalloc(L7_MAXDATALEN) while undecided */
};

#define L7_CT_HASH_BITS		10
static struct hlist_head l7_ct_hash[1 << L7_CT_HASH_BITS];
static LIST_HEAD(patterns);
static DEFINE_SPINLOCK(layer7_lock);

/* Per-netns conntrack event notifier (6.18 has no custom ext ids; a
 * notifier also switches sysctl_events=2 autodetect to allocate ECACHE).
 */
struct l7_netns {
	struct notifier_block nb;
};
static unsigned int l7_net_id __read_mostly;

static u32 l7_ct_cookie(const struct nf_conn *ct)
{
	const struct nf_conntrack_tuple *t =
		&ct->tuplehash[IP_CT_DIR_ORIGINAL].tuple;

	return jhash_3words((__force u32)t->src.u3.ip,
			    (__force u32)t->dst.u3.ip,
			    ((u32)(__force u16)t->src.u.all << 16) |
			    (u32)(__force u16)t->dst.u.all,
			    0x6c377a7);
}

/* caller holds layer7_lock */
static struct l7_ct_state *l7_state_get(struct nf_conn *master)
{
	struct l7_ct_state *st;
	struct hlist_node *tmp;
	struct hlist_head *head;
	u32 cookie = l7_ct_cookie(master);

	head = &l7_ct_hash[hash_ptr(master, L7_CT_HASH_BITS)];
	hlist_for_each_entry_safe(st, tmp, head, node) {
		if (st->master != master)
			continue;
		if (st->cookie == cookie)
			return st;
		/* Stale entry: conntrack pointer was reused and its destroy
		 * event was not observed.  Drop the old state.
		 */
		hlist_del(&st->node);
		kfree(st->data);
		kfree(st);
	}

	/* Do not create state for an already-dying conntrack: its DESTROY
	 * event may have been delivered before we took the lock.
	 */
	if (nf_ct_is_dying(master))
		return NULL;

	st = kmalloc(sizeof(*st), GFP_ATOMIC);
	if (!st)
		return NULL;
	st->master = master;
	st->cookie = cookie;
	st->proto_id = 0;
	st->data_len = 0;
	st->data = NULL;
	hlist_add_head(&st->node, head);
	return st;
}

/* caller holds layer7_lock */
static void l7_state_drop(struct nf_conn *ct)
{
	struct l7_ct_state *st;
	struct hlist_node *tmp;
	struct hlist_head *head;

	head = &l7_ct_hash[hash_ptr(ct, L7_CT_HASH_BITS)];
	hlist_for_each_entry_safe(st, tmp, head, node) {
		if (st->master != ct)
			continue;
		hlist_del(&st->node);
		kfree(st->data);
		kfree(st);
	}
}

static int l7_conntrack_event(struct notifier_block *nb, unsigned long events,
			      void *ptr)
{
	struct nf_ct_event *item = ptr;

	if ((events & (1UL << IPCT_DESTROY)) && item && item->ct) {
		spin_lock_bh(&layer7_lock);
		l7_state_drop(item->ct);
		spin_unlock_bh(&layer7_lock);
	}
	return NOTIFY_DONE;
}

static int l7_netns_init(struct net *net)
{
	struct l7_netns *ln = net_generic(net, l7_net_id);

	ln->nb.notifier_call = l7_conntrack_event;
	return nf_conntrack_register_notifier(net, &ln->nb);
}

static void l7_netns_exit(struct net *net)
{
	struct l7_netns *ln = net_generic(net, l7_net_id);

	nf_conntrack_unregister_notifier(net, &ln->nb);
}

static struct pernet_operations l7_net_ops = {
	.init = l7_netns_init,
	.exit = l7_netns_exit,
	.id = &l7_net_id,
	.size = sizeof(struct l7_netns),
};

/*
 * Official check (0x1003d0): print "add pattern: %s", look the lower-cased
 * pattern up in the global cache, otherwise compile and prepend it.  The
 * compiled node is stored into matchinfo+0x2008 for match().
 */
static int layer7_check(const struct xt_mtchk_param *par)
{
	struct xt_layer7_info *info = par->matchinfo;
	struct l7_pattern *node;
	char *copy;
	size_t len, i;
	int size = 0;

	len = strnlen(info->pattern, L7_MAX_PATTERN_LEN);
	if (len == L7_MAX_PATTERN_LEN) {
		/* Robustness deviation: official ran strlen() unguarded. */
		pr_info("layer7: pattern is not NUL-terminated\n");
		return -EINVAL;
	}

	printk("add pattern: %s\n", info->pattern);

	spin_lock_bh(&layer7_lock);

	list_for_each_entry(node, &patterns, list) {
		if (!strcmp(node->regex_string, info->pattern)) {
			node->refcnt++;
			info->cache = node;
			spin_unlock_bh(&layer7_lock);
			return 0;
		}
	}

	node = kmalloc(sizeof(*node), GFP_ATOMIC);
	if (!node) {
		info->cache = NULL;
		printk("layer7: could not get pattern\n");
		spin_unlock_bh(&layer7_lock);
		return -ENOMEM;
	}
	copy = kmalloc(len + 1, GFP_ATOMIC);
	if (!copy) {
		kfree(node);
		info->cache = NULL;
		printk("layer7: could not get pattern\n");
		spin_unlock_bh(&layer7_lock);
		return -ENOMEM;
	}

	/* Lower-case ASCII exactly like the official binary (_ctype bit 1
	 * means upper; non-ASCII bytes are kept as-is).
	 */
	for (i = 0; i < len; i++) {
		unsigned char c = (unsigned char)info->pattern[i];

		if (c < 0x80 && isupper(c))
			c += 0x20;
		copy[i] = c;
	}
	copy[len] = '\0';

	node->regex_string = copy;
	node->pattern = regcomp(copy, &size);
	node->refcnt = 1;
	node->protocol_id = info->protocol;

	if (!node->pattern) {
		kfree(node->regex_string);
		kfree(node);
		info->cache = NULL;
		printk("layer7: could not get pattern\n");
		spin_unlock_bh(&layer7_lock);
		return -EINVAL;
	}

	list_add(&node->list, &patterns);
	info->cache = node;
	spin_unlock_bh(&layer7_lock);
	return 0;
}

static void layer7_destroy(const struct xt_mtdtor_param *par)
{
	struct xt_layer7_info *info = par->matchinfo;
	struct l7_pattern *node = info->cache;

	spin_lock_bh(&layer7_lock);
	if (node && --node->refcnt == 0) {
		list_del(&node->list);
		kfree(node->regex_string);
		kfree(node->pattern);
		kfree(node);
	}
	info->cache = NULL;
	spin_unlock_bh(&layer7_lock);
}

/* ------------------------------------------------------------------ */

static inline bool can_handle(const struct sk_buff *skb)
{
	const struct iphdr *iph = ip_hdr(skb);

	if (!iph)
		return false;
	if (iph->protocol != IPPROTO_TCP &&
	    iph->protocol != IPPROTO_UDP &&
	    iph->protocol != IPPROTO_ICMP)
		return false;
	return true;
}

/* Offset into skb->data where application data starts (official
 * app_data_offset; TCP header length cannot use skb->h.th in netfilter).
 */
static inline int app_data_offset(const struct sk_buff *skb)
{
	const struct iphdr *iph = ip_hdr(skb);
	int ip_hl = 4 * iph->ihl;

	if (iph->protocol == IPPROTO_TCP) {
		int tcp_hl = 4 * (skb->data[ip_hl + 12] >> 4);

		return ip_hl + tcp_hl;
	}
	return ip_hl + 8;	/* UDP and ICMP headers are 8 bytes */
}

/* Append application data; returns bytes added (official add_data). */
static int l7_add_data(struct l7_ct_state *st, const char *app_data,
		       int appdatalen)
{
	unsigned int oldlength = st->data_len;
	unsigned int pos = oldlength;
	int i = 0;

	if (!st->data)
		return 0;

	while ((int)pos < L7_MAXDATALEN - 1) {
		unsigned char c;

		do {
			if (i >= appdatalen)
				goto done;
			c = (unsigned char)app_data[i++];
		} while (c == '\0');

		if (c < 0x80 && isupper(c))
			c += 0x20;
		st->data[pos++] = c;
	}
done:
	st->data[pos] = '\0';
	st->data_len = pos;

	return (int)(pos - oldlength);
}

/* Give-up / already-classified path: official match_no_append(). */
static bool layer7_match_no_append(struct l7_ct_state *st, u32 protocol,
				   bool invert)
{
	bool result;

	if (st->data) {
		kfree(st->data);
		st->data = NULL;
	}
	if (st->proto_id == 0)
		st->proto_id = 0xffffffff;	/* "unknown" */
	result = (st->proto_id == protocol);
	return result ^ invert;
}

static bool layer7_match(const struct sk_buff *skbin,
			 struct xt_action_param *par)
{
	struct sk_buff *skb = (struct sk_buff *)skbin;
	const struct xt_layer7_info *info = par->matchinfo;
	struct nf_conn *ct, *master;
	struct nf_conn_acct *acct;
	struct l7_ct_state *st;
	enum ip_conntrack_info ctinfo;
	unsigned int pattern_result;
	int appdatalen, ret;
	char *app_data;
	bool seen;

	if (!can_handle(skb))
		return info->invert;

	ct = nf_ct_get(skb, &ctinfo);
	if (!ct)
		return info->invert;

	/* Treat parent and all its children as one connection (official). */
	master = ct;
	while (master_ct(master))
		master = master_ct(master);

	spin_lock_bh(&layer7_lock);

	st = l7_state_get(master);
	if (!st) {
		spin_unlock_bh(&layer7_lock);
		return info->invert;
	}

	seen = skb->layer7seen;

	acct = nf_conn_acct_find(master);
	if (st->proto_id != 0 ||
	    (acct &&
	     (atomic64_read(&acct->counter[IP_CT_DIR_ORIGINAL].packets) +
	      atomic64_read(&acct->counter[IP_CT_DIR_REPLY].packets)) >
		     L7_NUM_PACKETS) ||
	    st->data_len == L7_MAXDATALEN) {
		skb->layer7seen = 1;
		pattern_result = layer7_match_no_append(st, info->protocol,
							info->invert);
		spin_unlock_bh(&layer7_lock);
		return pattern_result;
	}

	if (skb_is_nonlinear(skb)) {
		if (skb_linearize(skb) != 0) {
			if (net_ratelimit())
				printk("layer7: failed to linearize packet, bailing.\n");
			spin_unlock_bh(&layer7_lock);
			return info->invert;
		}
	}

	app_data = (char *)skb->data + app_data_offset(skb);
	appdatalen = (int)((char *)skb_tail_pointer(skb) - app_data);

	if (appdatalen == 0 || seen) {
		if (!st->data) {	/* no buffer yet: nothing to match */
			spin_unlock_bh(&layer7_lock);
			return info->invert;
		}
		if (!seen && appdatalen == 0) {
			skb->layer7seen = 1;
			spin_unlock_bh(&layer7_lock);
			return info->invert;
		}
	} else if (!st->data) {
		st->data = kmalloc(L7_MAXDATALEN, GFP_ATOMIC);
		if (!st->data) {
			if (net_ratelimit())
				printk("layer7: no memory for packet data\n");
			spin_unlock_bh(&layer7_lock);
			return info->invert;
		}
		st->data[0] = '\0';
	}

	if (!seen) {
		int newbytes = l7_add_data(st, app_data, appdatalen);

		if (newbytes == 0) {
			/* Did not add data: not going to match now. */
			skb->layer7seen = 1;
			spin_unlock_bh(&layer7_lock);
			return info->invert;
		}
	}

	pattern_result = 0;
	if (info->cache && info->cache->pattern) {
		ret = regexec(info->cache->pattern, st->data);
		if (ret == -1) {
			/* MikroTik depth patch: regexp too complex. */
			if (net_ratelimit())
				printk("layer7 match failed, regexp too complex (%s)\n",
				       info->pattern);
			ret = 0;
		} else if (ret == 1) {
			st->proto_id = info->protocol;
		}
		pattern_result = ret ? 1 : 0;
	}

	skb->layer7seen = 1;
	spin_unlock_bh(&layer7_lock);

	return (pattern_result ? true : false) ^ info->invert;
}

static struct xt_match layer7_xt_match __read_mostly = {
	.name		= "layer7",
	.revision	= 0,
	.family		= NFPROTO_IPV4,
	.match		= layer7_match,
	.checkentry	= layer7_check,
	.destroy	= layer7_destroy,
	.matchsize	= sizeof(struct xt_layer7_info),
	.me		= THIS_MODULE,
};

static void l7_free_residual_state(void)
{
	struct l7_ct_state *st;
	struct hlist_node *tmp;
	struct l7_pattern *node, *ntmp;
	int i;

	spin_lock_bh(&layer7_lock);
	for (i = 0; i < (1 << L7_CT_HASH_BITS); i++) {
		hlist_for_each_entry_safe(st, tmp, &l7_ct_hash[i], node) {
			hlist_del(&st->node);
			kfree(st->data);
			kfree(st);
		}
	}
	list_for_each_entry_safe(node, ntmp, &patterns, list) {
		list_del(&node->list);
		kfree(node->regex_string);
		kfree(node->pattern);
		kfree(node);
	}
	spin_unlock_bh(&layer7_lock);
}

static int __init xt_layer7_init(void)
{
	int ret;

	ret = register_pernet_subsys(&l7_net_ops);
	if (ret)
		return ret;

	ret = xt_register_matches(&layer7_xt_match, 1);
	if (ret) {
		unregister_pernet_subsys(&l7_net_ops);
		return ret;
	}

	pr_info("xt_layer7: layer7 match registered, matchsize 0x%zx\n",
		sizeof(struct xt_layer7_info));
	return 0;
}

static void __exit xt_layer7_exit(void)
{
	xt_unregister_matches(&layer7_xt_match, 1);
	unregister_pernet_subsys(&l7_net_ops);
	l7_free_residual_state();
}

module_init(xt_layer7_init);
module_exit(xt_layer7_exit);

MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("layer7 application-layer match, RouterOS xt_layer7 parity");

/* The l7-filter regexp engine is compiled into this translation unit,
 * exactly like the official module (no separate regexp.ko / exports).
 */
#include "regexp.c"
