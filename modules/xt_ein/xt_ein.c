// SPDX-License-Identifier: GPL-2.0
/*
 * RouterOS 7.26beta7 EINAT target: endpoint-independent NAT for UDP.
 *
 * No GPL source ships for xt_ein.ko.  This file is a full recovery from the
 * official 5.6.3 arm64 net/netfilter/xt_ein.ko performed with REA
 * 6.10.1/Ghidra 12.2 on 2026-12-11.  Official functions used as authority
 * (module .text offsets / REA addresses):
 *   init_module        0x102608  alloc_ordered_workqueue("xt_ein", ...) +
 *                                xt_register_targets(EINAT, 1)
 *   ein_target         0x100838  SNAT (POST_ROUTING) / DNAT (PRE_ROUTING)
 *   ein_check_entry    0x1004a0  requires type==1, nf_ct_netns_get()
 *   ein_destroy_entry  0x100458  module refcount -> first/last netlink sock
 *   ein_add_expired_tuple 0x100e88  ctnetlink destroy-event tuple stash
 *   ein_cleanup_expired_conns 0x100ce0  delayed-work tuple expiry
 *   ein_init_nl_sock   0x101068  AF_NETLINK/SOCK_RAW/NETLINK_NETFILTER,
 *                                bind nl_groups=0xc, sk_data_ready hook
 *   ein_data_ready     0x101240  parse ctnetlink DELETE events (family IPv4)
 *   ein_get_tuple      0x101108  parse nested CTA_TUPLE_IP/PROTO attributes
 *   cleanup_module     0x100f50
 *
 * Supporting evidence: .data registration bytes read with REA read-bytes
 * (name "EINAT", rev 0, family 2, size 20, hooks 0x11, target=0x100838,
 * checkentry=0x1004a0, destroy=0x100458).  The two hash tables are 256
 * buckets each; buckets are keyed by the official multiplicative hashes:
 *   H1 = ein_hash_ap(orig_src_ip, orig_src_port_host), bucket = H1*0x61C88647>>24
 *   H2 = nat_port_host * 0x61C88647 >> 24
 * Modelled on the official private status flags: SNAT success sets bit
 * 0x200000, DNAT success sets bit 0x100000 on ct->status.
 *
 * 6.18.60 adaptation notes:
 *   - prandom_u32() was removed upstream; get_random_u32() is used for the
 *     port-range offset (same role; distribution is not bit-identical to the
 *     retired global PRNG).
 *   - kmem_cache_alloc(kmalloc_caches[...]) is replaced by kmalloc/kzalloc of
 *     the same object sizes.
 *   - A NULL conntrack is guarded (the official code would dereference it for
 *     untracked packets; untracked POST_ROUTING packets are not expected).
 *   - nf_conntrack_find_get() references are released with nf_ct_put(),
 *     mirroring the official refcount decrement/destroy sequence.
 */
#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/skbuff.h>
#include <linux/ip.h>
#include <linux/udp.h>
#include <linux/in.h>
#include <linux/net.h>
#include <linux/netlink.h>
#include <linux/workqueue.h>
#include <linux/spinlock.h>
#include <linux/mutex.h>
#include <linux/rcupdate.h>
#include <linux/inetdevice.h>
#include <linux/random.h>
#include <linux/netfilter.h>
#include <linux/netfilter/x_tables.h>
#include <linux/netfilter/nfnetlink.h>
#include <linux/netfilter/nf_conntrack_common.h>
#include <net/net_namespace.h>
#include <net/netlink.h>
#include <net/ip.h>
#include <net/netfilter/nf_conntrack.h>
#include <net/netfilter/nf_conntrack_core.h>
#include <net/netfilter/nf_conntrack_zones.h>
#include <net/netfilter/nf_nat.h>

#include "xt_ein.h"

#define EIN_HASH_SIZE		256
#define EIN_WORK_DELAY		10	/* jiffies, official queue delay */
#define EIN_STATUS_SNAT		0x200000UL
#define EIN_STATUS_DNAT		0x100000UL

struct ein_tuple {
	struct nf_conntrack_tuple tuple;
	struct list_head list;
};

struct ein_conn {
	__be32 addr;			/* 0x00 */
	u16 port;			/* 0x04 host order */
	u16 pad0;
	struct hlist_node addr_node;	/* 0x08 */
	u32 ifindex;			/* 0x18 */
	u16 nat_port;			/* 0x1c host order */
	u16 pad1;
	struct hlist_node port_node;	/* 0x20 */
	struct list_head tuples;	/* 0x30 */
	u32 ntups;			/* 0x40 */
};

struct ein_expired {
	struct nf_conntrack_tuple orig;		/* 0x00 */
	struct nf_conntrack_tuple reply;	/* 0x28 */
	struct list_head list;			/* 0x50 */
};

static struct hlist_head ein_by_addr[EIN_HASH_SIZE];
static struct hlist_head ein_by_port[EIN_HASH_SIZE];
static DEFINE_SPINLOCK(ein_conn_lock);
static DEFINE_SPINLOCK(ein_exp_lock);
static LIST_HEAD(ein_expired_list);
static struct workqueue_struct *ein_wq;
static struct socket *ein_nl_sock;
static DEFINE_MUTEX(ein_mutex);
static unsigned int ein_refs;

static void ein_cleanup_expired_conns(struct work_struct *work);
static DECLARE_DELAYED_WORK(ein_expired_work, ein_cleanup_expired_conns);
static void ein_data_ready(struct sock *sk);

static inline u32 ein_ror32(u32 x, unsigned int n)
{
	return (x >> n) | (x << (32 - n));
}

/* Official FUN_001005a0: (address, host-order port) mixing function. */
static u32 ein_hash_ap(u32 addr, u32 port)
{
	u32 a = port + 0xdeadbef7u;
	u32 b = (a ^ 0xdeadbef7u) - ein_ror32(a, 18);
	u32 c = ((addr + 0xdeadbef7u) ^ b) - ein_ror32(b, 21);

	a = (a ^ c) - ein_ror32(c, 7);
	b = (b ^ a) - ein_ror32(a, 16);
	c = (c ^ b) - ein_ror32(b, 28);
	a = (a ^ c) - ein_ror32(c, 18);
	return (b ^ a) - ein_ror32(a, 8);
}

static inline u32 ein_bucket(u32 h)
{
	return (h * 0x61c88647u) >> 24;
}

static struct ein_conn *ein_find_addr_port(__be32 addr, u16 port)
{
	struct ein_conn *c;
	u32 b = ein_bucket(ein_hash_ap(addr, port));

	hlist_for_each_entry(c, &ein_by_addr[b], addr_node) {
		if (c->addr == addr && c->port == port)
			return c;
	}
	return NULL;
}

static struct ein_conn *ein_find_nat_port(u16 nat_port, u32 ifindex)
{
	struct ein_conn *c;
	u32 b = ein_bucket((u32)nat_port * 0x61c88647u);

	hlist_for_each_entry(c, &ein_by_port[b], port_node) {
		if (c->nat_port == nat_port && c->ifindex == ifindex)
			return c;
	}
	return NULL;
}

static void ein_conn_free(struct ein_conn *c)
{
	struct ein_tuple *t, *tmp;

	list_for_each_entry_safe(t, tmp, &c->tuples, list) {
		list_del(&t->list);
		kfree(t);
	}
	hlist_del(&c->addr_node);
	hlist_del(&c->port_node);
	kfree(c);
}

/*
 * Official FUN_001006d8 (ein_confirm_conn): drop tuples whose conntrack has
 * disappeared; keep the mapping while at least one tuple is still backed by a
 * live conntrack; free the mapping when the last tuple dies.
 * Caller holds ein_conn_lock.
 */
static bool ein_confirm_conn(struct ein_conn *c, struct nf_conn *ct)
{
	struct ein_tuple *t, *tmp;
	struct net *net;

	if (!c)
		return false;
	net = nf_ct_net(ct);

	list_for_each_entry_safe(t, tmp, &c->tuples, list) {
		struct nf_conntrack_tuple_hash *h;

		h = nf_conntrack_find_get(net, &nf_ct_zone_dflt, &t->tuple);
		if (h) {
			nf_ct_put(nf_ct_tuplehash_to_ctrack(h));
			continue;
		}
		list_del(&t->list);
		kfree(t);
		c->ntups--;
	}

	if (c->ntups > 0)
		return true;

	ein_conn_free(c);
	return false;
}

/* Official FUN_00100518: stash a copy of the original conntrack tuple. */
static void ein_conn_add_tuple(struct ein_conn *c,
			       const struct nf_conntrack_tuple *tuple)
{
	struct ein_tuple *n;

	n = kmalloc(sizeof(*n), GFP_ATOMIC);
	if (!n) {
		pr_info("ein_conn_add_tuple: out of memory\n");
		return;
	}
	n->tuple = *tuple;
	list_add(&n->list, &c->tuples);
	c->ntups++;
}

static void ein_conn_insert(struct ein_conn *c)
{
	hlist_add_head(&c->port_node,
		       &ein_by_port[ein_bucket((u32)c->nat_port * 0x61c88647u)]);
	hlist_add_head(&c->addr_node,
		       &ein_by_addr[ein_bucket(ein_hash_ap(c->addr, c->port))]);
}

/*
 * Official FUN_001003b8 + helpers: remove a stored tuple from a mapping.
 * Caller holds ein_conn_lock.
 */
static void ein_conn_del_tuple(struct ein_conn *c,
			       const struct nf_conntrack_tuple *tuple)
{
	struct ein_tuple *t, *tmp;

	list_for_each_entry_safe(t, tmp, &c->tuples, list) {
		if (memcmp(&t->tuple.src.u3, &tuple->src.u3,
			   sizeof(t->tuple.src.u3)) ||
		    t->tuple.src.u.all != tuple->src.u.all ||
		    t->tuple.src.l3num != tuple->src.l3num ||
		    memcmp(&t->tuple.dst.u3, &tuple->dst.u3,
			   sizeof(t->tuple.dst.u3)) ||
		    t->tuple.dst.u.all != tuple->dst.u.all ||
		    t->tuple.dst.protonum != tuple->dst.protonum)
			continue;
		list_del(&t->list);
		kfree(t);
		c->ntups--;
	}

	if (c->ntups < 1)
		ein_conn_free(c);
}

/* Official dispatch uses the output device's first non-secondary address. */
static __be32 ein_default_saddr(struct sk_buff *skb)
{
	struct in_device *in_dev;
	struct in_ifaddr *ifa;
	__be32 addr = 0;

	if (!skb->dev)
		return 0;
	rcu_read_lock();
	in_dev = __in_dev_get_rcu(skb->dev);
	if (in_dev) {
		in_dev_for_each_ifa_rcu(ifa, in_dev) {
			if (!(ifa->ifa_flags & IFA_F_SECONDARY)) {
				addr = ifa->ifa_local;
				break;
			}
		}
	}
	rcu_read_unlock();
	return addr;
}

/*
 * Official SNAT port selection block inside ein_target.
 * Returns the chosen host-order port.
 */
static u16 ein_select_port(struct nf_conn *ct, const struct ein_tginfo *ti,
			   u32 ifindex, u16 orig_port)
{
	u32 min = 0x400, max = 0xffff;
	u32 random_only = ti->flags & 4;
	u32 off, cand, v, range;
	u16 chosen = 0;
	bool found = false;

	if (ti->flags & 2) {
		min = ntohs(ti->port_min);
		max = ntohs(ti->port_max);
	}

	if (!random_only && min <= orig_port) {
		if (orig_port > max) {
			off = 0;
			goto probe;
		}
		if (ein_confirm_conn(ein_find_nat_port(orig_port, ifindex), ct)) {
			off = 0;
			goto probe;
		}
		return orig_port;
	}

	if (!random_only) {
		off = 0;
		goto probe;
	}

	range = max + 1 - min;
	off = range ? get_random_u32() % range : 0;

probe:
	cand = (min + off) & 0xffff;
	v = cand;
	for (;;) {
		if (max < ((v - off) & 0xffff)) {
			struct ein_conn *c = ein_find_nat_port(cand, ifindex);

			if (c)
				ein_conn_free(c);
			chosen = cand;
			found = true;
			break;
		}
		cand = ((min - 1) + (v - max)) & 0xffff;
		if (v <= max)
			cand = v;
		{
			struct ein_conn *c = ein_find_nat_port(cand, ifindex);

			v = (v + 1) & 0xffff;
			if (!c || !ein_confirm_conn(c, ct)) {
				chosen = cand;
				found = true;
				break;
			}
		}
	}
	if (!found)
		return 0;
	return chosen;
}

/* ---------------- target ---------------- */

static unsigned int ein_target(struct sk_buff *skb,
			       const struct xt_action_param *par)
{
	const struct ein_tginfo *ti = par->targinfo;
	const struct nf_hook_state *state = par->state;
	struct nf_conn *ct;
	enum ip_conntrack_info ctinfo;
	struct nf_conntrack_tuple orig;
	struct ein_conn *conn;
	struct nf_nat_range2 range;
	unsigned int verdict;
	u16 sel_port, nat_port;
	u32 ifindex;

	ct = nf_ct_get(skb, &ctinfo);

	if (state->hook == NF_INET_POST_ROUTING) {	/* SNAT */
		__be32 amin, amax;

		if (!ct)
			return NF_ACCEPT;
		orig = ct->tuplehash[IP_CT_DIR_ORIGINAL].tuple;
		if (orig.dst.protonum != IPPROTO_UDP) {
			if (net_ratelimit())
				pr_info("ein_do_snat: endpoint-independent-nat supports only udp connections\n");
			return NF_DROP;
		}

		ifindex = state->out ? state->out->ifindex : 0;
		if (ti->flags & 1) {
			amin = ti->addr_min;
			amax = ti->addr_max;
		} else {
			amin = amax = ein_default_saddr(skb);
		}

		spin_lock_bh(&ein_conn_lock);
		conn = ein_find_addr_port(orig.src.u3.ip, ntohs(orig.src.u.all));
		if (conn && !ein_confirm_conn(conn, ct))
			conn = NULL;

		if (conn) {
			sel_port = conn->nat_port;
			nat_port = sel_port;
		} else {
			sel_port = ein_select_port(ct, ti, ifindex,
						   ntohs(orig.src.u.all));
			nat_port = sel_port;
		}

		memset(&range, 0, sizeof(range));
		range.flags = NF_NAT_RANGE_MAP_IPS |
			      NF_NAT_RANGE_PROTO_SPECIFIED;
		range.min_addr.ip = amin;
		range.max_addr.ip = amax;
		range.min_proto.all = htons(sel_port);
		range.max_proto.all = htons(sel_port);

		verdict = nf_nat_setup_info(ct, &range, NF_NAT_MANIP_SRC);
		if (verdict == NF_ACCEPT) {
			ct->status |= EIN_STATUS_SNAT;
			if (!conn) {
				nat_port = ntohs(ct->tuplehash[IP_CT_DIR_REPLY]
						 .tuple.dst.u.all);
				conn = kzalloc(sizeof(*conn), GFP_ATOMIC);
				if (!conn) {
					pr_info("ein_alloc_conn: out of memory\n");
				} else {
					conn->addr = orig.src.u3.ip;
					conn->port = ntohs(orig.src.u.all);
					conn->ifindex = ifindex;
					conn->nat_port = nat_port;
					INIT_HLIST_NODE(&conn->addr_node);
					INIT_HLIST_NODE(&conn->port_node);
					INIT_LIST_HEAD(&conn->tuples);
					conn->ntups = 0;
					ein_conn_insert(conn);
				}
			}
			if (conn)
				ein_conn_add_tuple(conn, &orig);
		}
		spin_unlock_bh(&ein_conn_lock);
		return verdict;
	}

	if (state->hook != NF_INET_PRE_ROUTING)
		return XT_CONTINUE;		/* official returns -1 */

	/* DNAT */
	if (!ct)
		return XT_CONTINUE;
	orig = ct->tuplehash[IP_CT_DIR_ORIGINAL].tuple;
	if (orig.dst.protonum != IPPROTO_UDP) {
		if (net_ratelimit())
			pr_info("ein_do_dnat: endpoint-independent-nat supports only udp connections\n");
		return XT_CONTINUE;
	}

	{
		struct net_device *dev;

		dev = __ip_dev_find(nf_ct_net(ct), orig.dst.u3.ip, true);
		if (dev) {
			ifindex = dev->ifindex;
			dev_put(dev);
		} else if (state->in) {
			ifindex = state->in->ifindex;
		} else {
			ifindex = 0;
		}
	}

	verdict = XT_CONTINUE;
	spin_lock_bh(&ein_conn_lock);
	conn = ein_find_nat_port(ntohs(orig.dst.u.all), ifindex);
	if (conn && ein_confirm_conn(conn, ct)) {
		memset(&range, 0, sizeof(range));
		range.flags = NF_NAT_RANGE_MAP_IPS |
			      NF_NAT_RANGE_PROTO_SPECIFIED;
		range.min_addr.ip = conn->addr;
		range.max_addr.ip = conn->addr;
		range.min_proto.all = htons(conn->nat_port);
		range.max_proto.all = htons(conn->nat_port);
		verdict = nf_nat_setup_info(ct, &range, NF_NAT_MANIP_DST);
		if (verdict == NF_ACCEPT) {
			ct->status |= EIN_STATUS_DNAT;
			ein_conn_add_tuple(conn, &orig);
		}
	}
	spin_unlock_bh(&ein_conn_lock);
	return verdict;
}

/* ---------------- ctnetlink destroy-event listener ---------------- */

static void ein_get_tuple(const struct nlattr *attr, int len,
			  struct nf_conntrack_tuple *tuple)
{
	for (; nla_ok(attr, len); attr = nla_next(attr, &len)) {
		int type = nla_type(attr) & 0x7fff;

		if (type == 1) {		/* CTA_TUPLE_IP */
			const struct nlattr *a;
			int l = nla_len(attr) - NLA_HDRLEN;

			for (a = nla_data(attr); nla_ok(a, l);
			     a = nla_next(a, &l)) {
				int t = nla_type(a) & 0x7fff;

				if (t == 1)
					tuple->src.u3.ip = nla_get_be32(a);
				else if (t == 2)
					tuple->dst.u3.ip = nla_get_be32(a);
			}
		} else if (type == 2) {		/* CTA_TUPLE_PROTO */
			const struct nlattr *a;
			int l = nla_len(attr) - NLA_HDRLEN;

			for (a = nla_data(attr); nla_ok(a, l);
			     a = nla_next(a, &l)) {
				int t = nla_type(a) & 0x7fff;

				if (t == 1)
					tuple->dst.protonum = nla_get_u8(a);
				else if (t == 2)
					tuple->src.u.all = nla_get_be16(a);
				else if (t == 3)
					tuple->dst.u.all = nla_get_be16(a);
			}
		}
	}
}

static void ein_add_expired_tuple(const struct nf_conntrack_tuple *orig,
				  const struct nf_conntrack_tuple *reply);

static void ein_data_ready(struct sock *sk)
{
	struct sk_buff *skb;
	struct nlmsghdr *nlh;
	struct nfgenmsg *nfg;
	struct nf_conntrack_tuple orig, reply;
	struct nlattr *attr;
	int err = 0, len;

	skb = skb_recv_datagram(sk, 0, &err);
	if (!skb) {
		if (net_ratelimit())
			pr_info("ein_data_ready: err %d\n", err);
		return;
	}

	nlh = (struct nlmsghdr *)skb->data;
	if (skb->len < NLMSG_HDRLEN + sizeof(*nfg) ||
	    nlh->nlmsg_len < NLMSG_HDRLEN + sizeof(*nfg))
		goto out;
	if ((nlh->nlmsg_type & 0x0f) != 2)	/* IPCTNL_MSG_CT_DELETE */
		goto out;
	nfg = (struct nfgenmsg *)((char *)nlh + NLMSG_HDRLEN);
	if (nfg->nfgen_family != AF_INET)
		goto out;

	memset(&orig, 0, sizeof(orig));
	memset(&reply, 0, sizeof(reply));
	len = nlh->nlmsg_len - NLMSG_HDRLEN - sizeof(*nfg);
	attr = (struct nlattr *)((char *)nfg + sizeof(*nfg));
	for (; nla_ok(attr, len); attr = nla_next(attr, &len)) {
		int type = nla_type(attr) & 0x7fff;

		if (type == 1)
			ein_get_tuple(nla_data(attr),
				      nla_len(attr) - NLA_HDRLEN, &orig);
		else if (type == 2)
			ein_get_tuple(nla_data(attr),
				      nla_len(attr) - NLA_HDRLEN, &reply);
	}

	if (orig.dst.protonum == IPPROTO_UDP) {
		orig.src.l3num = AF_INET;
		reply.src.l3num = AF_INET;
		ein_add_expired_tuple(&orig, &reply);
	}
out:
	kfree_skb(skb);
}

static void ein_add_expired_tuple(const struct nf_conntrack_tuple *orig,
				  const struct nf_conntrack_tuple *reply)
{
	struct ein_expired *n;

	n = kmalloc(sizeof(*n), GFP_ATOMIC);
	if (!n) {
		pr_info("ein_add_expired_tuple: out of memory\n");
		return;
	}
	n->orig = *orig;
	n->reply = *reply;

	spin_lock_bh(&ein_exp_lock);
	list_add_tail(&n->list, &ein_expired_list);
	spin_unlock_bh(&ein_exp_lock);

	queue_delayed_work_on(WORK_CPU_UNBOUND, ein_wq, &ein_expired_work,
			      EIN_WORK_DELAY);
}

static void ein_init_nl_sock(void)
{
	struct socket *sock;
	struct sockaddr_nl addr;
	int err;

	err = sock_create(AF_NETLINK, SOCK_RAW, NETLINK_NETFILTER, &sock);
	if (err < 0) {
		pr_info("ein_init_nl_sock: failed to create socket\n");
		return;
	}
	ein_nl_sock = sock;
	sock->sk->sk_data_ready = ein_data_ready;

	memset(&addr, 0, sizeof(addr));
	addr.nl_family = AF_NETLINK;
	addr.nl_pid = 0;
	addr.nl_groups = 0xc;		/* official bind mask */
	err = sock->ops->bind(sock, (struct sockaddr_unsized *)&addr, sizeof(addr));
	if (err) {
		pr_info("ein_init_nl_sock: netlink socket bind error %d\n", err);
		sock_release(sock);
		ein_nl_sock = NULL;
	}
}

static void ein_close_nl_sock(void)
{
	if (ein_nl_sock) {
		sock_release(ein_nl_sock);
		ein_nl_sock = NULL;
	}
}

/* Official delayed work: consume stashed destroy-event tuples. */
static void ein_cleanup_expired_conns(struct work_struct *work)
{
	struct ein_expired *n, *tmp;
	LIST_HEAD(local);

	spin_lock_bh(&ein_exp_lock);
	list_splice_init(&ein_expired_list, &local);
	spin_unlock_bh(&ein_exp_lock);

	spin_lock_bh(&ein_conn_lock);
	list_for_each_entry_safe(n, tmp, &local, list) {
		struct ein_conn *c;

		list_del(&n->list);
		c = ein_find_addr_port(n->orig.src.u3.ip,
				       ntohs(n->orig.src.u.all));
		if (!c)
			c = ein_find_addr_port(n->reply.src.u3.ip,
					       ntohs(n->reply.src.u.all));
		if (c)
			ein_conn_del_tuple(c, &n->orig);
		kfree(n);
	}
	spin_unlock_bh(&ein_conn_lock);
}

/* ---------------- registration ---------------- */

static int ein_check_entry(const struct xt_tgchk_param *par)
{
	const struct ein_tginfo *ti = par->targinfo;
	int ret;

	if (ti->type != 1)
		return -EINVAL;
	ret = nf_ct_netns_get(par->net, par->family);
	if (ret < 0)
		return ret;

	mutex_lock(&ein_mutex);
	ein_refs++;
	if (ein_refs == 1)
		ein_init_nl_sock();
	mutex_unlock(&ein_mutex);
	return 0;
}

static void ein_destroy_entry(const struct xt_tgdtor_param *par)
{
	mutex_lock(&ein_mutex);
	if (ein_refs) {
		ein_refs--;
		if (!ein_refs)
			ein_close_nl_sock();
	}
	mutex_unlock(&ein_mutex);
}

static struct xt_target ein_target_reg __read_mostly = {
	.name		= "EINAT",
	.revision	= 0,
	.family		= NFPROTO_IPV4,
	.target		= ein_target,
	.targetsize	= sizeof(struct ein_tginfo),
	.checkentry	= ein_check_entry,
	.destroy	= ein_destroy_entry,
	.hooks		= (1 << NF_INET_PRE_ROUTING) |
			  (1 << NF_INET_POST_ROUTING),
	.me		= THIS_MODULE,
};

static int __init ein_init(void)
{
	int ret;

	ein_wq = alloc_ordered_workqueue("xt_ein", WQ_MEM_RECLAIM);
	if (!ein_wq) {
		pr_info("ein_init: failed to create workqueue\n");
		return -ENOMEM;
	}

	ret = xt_register_targets(&ein_target_reg, 1);
	if (ret) {
		destroy_workqueue(ein_wq);
		ein_wq = NULL;
	}
	return ret;
}

static void __exit ein_fini(void)
{
	unsigned int i;

	xt_unregister_targets(&ein_target_reg, 1);
	ein_close_nl_sock();
	cancel_delayed_work_sync(&ein_expired_work);
	flush_workqueue(ein_wq);
	destroy_workqueue(ein_wq);
	ein_wq = NULL;

	ein_cleanup_expired_conns(NULL);

	spin_lock_bh(&ein_conn_lock);
	for (i = 0; i < EIN_HASH_SIZE; i++) {
		while (!hlist_empty(&ein_by_addr[i])) {
			struct ein_conn *c =
				hlist_entry(ein_by_addr[i].first,
					    struct ein_conn, addr_node);

			ein_conn_free(c);
		}
	}
	spin_unlock_bh(&ein_conn_lock);
}

module_init(ein_init);
module_exit(ein_fini);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("RouterOS 7.26 EINAT endpoint-independent NAT target");
