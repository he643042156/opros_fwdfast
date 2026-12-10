// SPDX-License-Identifier: GPL-2.0
/*
 * sch_pcq.c -- RouterOS 7.26beta7 PCQ qdisc (kind=pcq), reconstructed for
 * Linux 6.18.60 (XG-040G-MD #149).  Wave W-G34 / gaps G03.
 *
 * 官方二进制：work/rootfs/lib/modules/5.6.3/net/sched/sch_pcq.ko
 *             sha256 233fee7499819af7c91f0531ae396b16e74870e5fbf5aa35c184021958f5d5c8
 * REA 语料：work/module/sch_pcq/functions/0x100328.c ... 0x101598.c
 *           （Ghidra 12.2，profile 79602b89...，另含本波补读的 .text 反汇编）
 * 厂商补丁：/home/free/ros-work/linux-5.6.3.patch（Qdisc_ops 新增槽
 *           dump_stats_ext/enqueue_classified，L731345-L731355；
 *           struct Qdisc 增 union rb_node tree_node/rb_root tree_root，
 *           dev_queue 位于 +0x58；qdisc_pkt_len()=skb->len，L731359 起）
 *
 * 行为等价性：本文件按伪代码逐函数重建。厂商私有结构（priv、queue、
 * 72 字节 TCA_OPTIONS 配置）的字段偏移在注释中以 5.6.3 官方 .ko 的
 * sch-相对偏移标注；我方实现使用 6.18 字段/API，但语义、计数与
 * 判定顺序保持一致。
 *
 * 已知显式偏差（详见 staging 报告 gapfix_G34_20261210.md §6）：
 *   D-G34-1 非 IP 报文：厂商对 local_2c/local_28/local_4（栈上未初始化）
 *           做哈希与比较（C 未定义行为）；本实现确定性清零 -> 所有非 IP
 *           报文共用一个 proto=0 的队列。IPv4/IPv6 路径无偏差。
 *   D-G34-2 私有锁：厂商用 local_bh_disable + bit_spin_lock(0) 字节锁
 *           （0x100518/0x10055c/0x100328）；本实现用 spinlock_t +
 *           spin_lock_bh（语义等价，均为 BH 关闭 + 不可睡眠临界区）。
 *   D-G34-3 队列分配：厂商 kmem_cache_alloc(kmalloc_caches[KMALLOC_NORMAL][9],
 *           GFP_ATOMIC|__GFP_ZERO)；本实现 kzalloc(0x158, GFP_ATOMIC)
 *           （同一 kmalloc-512 缓存、同样清零）。
 */

#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/types.h>
#include <linux/slab.h>
#include <linux/string.h>
#include <linux/errno.h>
#include <linux/random.h>
#include <linux/jiffies.h>
#include <linux/ktime.h>
#include <linux/timer.h>
#include <linux/list.h>
#include <linux/rbtree.h>
#include <linux/skbuff.h>
#include <linux/netdevice.h>
#include <linux/netlink.h>
#include <linux/if_ether.h>
#include <linux/ip.h>
#include <linux/ipv6.h>
#include <linux/build_bug.h>
#include <net/sch_generic.h>
#include <net/pkt_sched.h>
#include <net/gen_stats.h>
#include <net/ip.h>
#include <net/ipv6.h>
#include <net/netfilter/nf_conntrack.h>

#define PCQ_HASH_BUCKETS	1024	/* 厂商 priv+0x18..0x4017 的 1024 个 list_head */
#define PCQ_CLASSES		16	/* 厂商 priv+0x4038..0x42b7 的 16 个 class 链 */

/*
 * 速率常量：0x77359400000 = 8,192,000,000,000 ns/KiB @ 1 bit/s
 * （1024 B x 8 bit x 1e9 ns/s）。REA 0x100398 使用该常量除以
 * pcq-rate / pcq-burst-rate（单位 bit/s）。厂商以 >>10 把
 * "len x ns_per_kib" 换算成 ns。
 */
#define PCQ_NS_PER_KIB		0x77359400000ULL

/*
 * 分类键，对应厂商栈上 local_30..local_1c（0x30 字节，memcpy 到 queue+0）。
 * 字序与出现在伪代码中的偏移严格一致：
 *   key[0]=proto(0x800/0x86dd/0), key[1]=v4 src, key[2]=v4 dst,
 *   key[3..6]=src6, key[7..10]=dst6, key[11]=ports。
 */
struct pcq_key {
	u32	proto;		/* +0x00 */
	u32	src;		/* +0x04 */
	u32	dst;		/* +0x08 */
	u32	src6[4];	/* +0x0c */
	u32	dst6[4];	/* +0x1c */
	u32	ports;		/* +0x2c (src port | dst port << 16) */
};
static_assert(sizeof(struct pcq_key) == 0x30);

/*
 * TCA_OPTIONS 载荷（厂商 change 要求 nla_len == 0x4c，即 0x48 载荷）。
 * 由 REA 0x100570/0x1006a0 与反汇编字段读取推断：
 *   +0x04/+0x08 v4 掩码；+0x0c/+0x1c v6 掩码；+0x2c/+0x2e 端口掩码；
 *   +0x30 rate；+0x34 burst-rate；+0x38 burst-threshold；+0x3c burst-time；
 *   +0x40 limit（change 内 x1000 -> 字节）；+0x44 total-limit（同）。
 *   +0x00 在厂商驱动中从不读取，原样保存/回显（dump 回 0x48 字节）。
 */
struct pcq_qopt {
	u32		reserved;	/* +0x00 不透明，厂商未使用 */
	__be32		src_mask;	/* +0x04 */
	__be32		dst_mask;	/* +0x08 */
	struct in6_addr	src6_mask;	/* +0x0c */
	struct in6_addr	dst6_mask;	/* +0x1c */
	__be16		src_port_mask;	/* +0x2c */
	__be16		dst_port_mask;	/* +0x2e */
	u32		rate;		/* +0x30 bit/s */
	u32		burst_rate;	/* +0x34 bit/s */
	u32		burst_threshold;/* +0x38 bit/s */
	u32		burst_time;	/* +0x3c 秒 */
	u32		limit;		/* +0x40 KiB（change 后为字节） */
	u32		total_limit;	/* +0x44 KiB（change 后为字节） */
};
static_assert(sizeof(struct pcq_qopt) == 0x48);

/*
 * 每流队列，对应厂商 "struct queue"（init_module 打印 sizeof = 0x158）。
 * 偏移为 5.6.3 官方 .ko 内 queue 的相对地址。
 */
struct pcq_queue {
	struct pcq_key	key;		/* +0x00 */
	struct sk_buff_head skbq;	/* +0x30 */
	u32		bytes;		/* +0x48 */
	u32		__pad0;		/* +0x4c */
	struct list_head all_node;	/* +0x50  all_queues 链 */
	struct list_head hash_node;	/* +0x60  hash bucket 链 */
	struct list_head idle_node;	/* +0x70  idle_queues 链 */
	struct list_head class_node;	/* +0x80  class_lists[] 链 */
	u32		class_idx;	/* +0x90 */
	u32		__pad1;		/* +0x94 */
	struct rb_node	rate_node;	/* +0x98  rate_tree（按 next_tx） */
	ktime_t		last_tx;	/* +0xb0 */
	ktime_t		next_tx;	/* +0xb8 令牌桶时间戳 */
	u64		ns_per_kb;	/* +0xc0 当前生效的 ns/KiB */
	u64		class_bytes[PCQ_CLASSES]; /* +0xc8 速率滑窗 */
	u64		interval_bytes;	/* +0x148 */
	u64		tick_bytes;	/* +0x150 */
};
static_assert(sizeof(struct pcq_queue) == 0x158);

/*
 * qdisc 私有数据。注释给出 5.6.3 官方 priv 的偏移（priv = sch+0x180），
 * 6.18 的 timer/spinlock 布局不同，偏移仅作证据对照。
 */
struct pcq_sched_data {
	struct Qdisc	*sch;			/* +0x0000 回指 */
	struct list_head all_queues;		/* +0x0008 */
	struct list_head hash[PCQ_HASH_BUCKETS];/* +0x0018 */
	u32		hash_seed;		/* +0x4018 */
	struct rb_root	rate_tree;		/* +0x4020 */
	struct list_head idle_queues;		/* +0x4028 */
	struct list_head class_lists[PCQ_CLASSES];/* +0x4038 */
	int		active_queues;		/* +0x4138（dump_stats_ext 上报） */
	spinlock_t	lock;			/* +0x413c 厂商为 bit_spin_lock */
	struct timer_list schedule_timer;	/* +0x4140 */
	struct timer_list flush_timer;		/* +0x4168 */
	struct timer_list rate_timer;		/* +0x4190 */
	u32		rate_class_idx;		/* +0x41b8 速率滑窗轮转槽 */
	struct pcq_qopt	cfg;			/* +0x41bc */
	u64		basic_ns_per_kb;	/* +0x4208 */
	u64		burst_ns_per_kb;	/* +0x4210 */
	u64		max_bucket_time;	/* +0x4218 */
	u32		size_class_divider;	/* +0x4220 */
	u32		rate_timer_interval;	/* +0x4224 (jiffies) */
};

/* ------------------------------------------------------------------ */
/* 内部工具                                                            */
/* ------------------------------------------------------------------ */

static inline u32 pcq_rotr(u32 v, unsigned int n)
{
	return (v >> n) | (v << (32 - n));
}

/* 端口掩码在厂商驱动中按 TCA_OPTIONS +0x2c 的 32 位小端读取：
 * 低 16 位 src port mask，高 16 位 dst port mask（arm64 LE ABI）。 */
static inline u32 pcq_port_mask(const struct pcq_qopt *cfg)
{
	return (u32)cfg->src_port_mask | ((u32)cfg->dst_port_mask << 16);
}

/*
 * REA 0x100b1c 哈希：IPv4 路径 seed = hash_seed + 0xdeadbefb，
 * 初值 (h, h+src, h+dst)，随后 6 步 xor/rotr 混合；桶号 = (x^z - z>>8) & 0x3ff。
 */
static u32 pcq_hash_ipv4(u32 seed, const struct pcq_key *k)
{
	u32 h = seed + 0xdeadbefb;
	u32 a = h + k->src;
	u32 b = h + k->dst;
	u32 x, y, z;

	x = (b ^ (h + k->ports)) - pcq_rotr(b, 18);
	y = (a ^ x) - pcq_rotr(x, 21);
	z = (b ^ y) - pcq_rotr(y, 7);
	x = (x ^ z) - pcq_rotr(z, 16);
	y = (y ^ x) - pcq_rotr(x, 28);
	z = (z ^ y) - pcq_rotr(y, 18);
	return ((x ^ z) - (z >> 8)) & (PCQ_HASH_BUCKETS - 1);
}

/*
 * REA 0x100b1c 哈希：IPv6 路径 seed = hash_seed + 0xdeadbf13，
 * 先对 src6/dst6 的 8 个字做两轮 3-word 混合（消费顺序见下），
 * 再累加 dst6[3]/dst6[2]，最后走与 IPv4 相同的尾部混合。
 * 每轮对应伪代码 do-while 的一次迭代（puVar10 += 3）。
 */
#define PCQ_HASH_MIX3(d3, d4, d5)					\
do {									\
	u32 s_ = v2 + (d4);						\
	u32 i9_ = s_ + v1;						\
	u32 i3_;							\
	v1 += (d5);							\
	v0 = (((d3) - v1) + v0) ^ pcq_rotr(v1, 28);			\
	v1 = (s_ - v0) ^ pcq_rotr(v0, 26);				\
	i3_ = v0 + i9_;							\
	v2 = (i9_ - v1) ^ pcq_rotr(v1, 24);				\
	i9_ = v1 + i3_;							\
	v0 = (i3_ - v2) ^ pcq_rotr(v2, 16);				\
	i3_ = v2 + i9_;							\
	v2 = (i9_ - v0) ^ pcq_rotr(v0, 13);				\
	v0 += i3_;							\
	v1 = (i3_ - v2) ^ pcq_rotr(v2, 28);				\
	v2 += v0;							\
} while (0)

static u32 pcq_hash_ipv6(u32 seed, const struct pcq_key *k)
{
	u32 v0 = seed + 0xdeadbf13;	/* 伪代码 uVar14 */
	u32 v1 = v0;			/* 伪代码 uVar18 */
	u32 v2 = v0;			/* 伪代码 uVar8 */
	u32 x, y, z;

	/* 迭代 1：消费 src6[2], src6[0], src6[1] */
	PCQ_HASH_MIX3(k->src6[0], k->src6[1], k->src6[2]);
	/* 迭代 2：消费 dst6[1], src6[3], dst6[0] */
	PCQ_HASH_MIX3(k->src6[3], k->dst6[0], k->dst6[1]);
	v2 += k->dst6[3];
	v0 += k->dst6[2];

	x = (v2 ^ (v1 + k->ports)) - pcq_rotr(v2, 18);
	y = (v0 ^ x) - pcq_rotr(x, 21);
	z = (v2 ^ y) - pcq_rotr(y, 7);
	x = (x ^ z) - pcq_rotr(z, 16);
	y = (y ^ x) - pcq_rotr(x, 28);
	z = (z ^ y) - pcq_rotr(y, 18);
	return ((x ^ z) - (z >> 8)) & (PCQ_HASH_BUCKETS - 1);
}

static bool pcq_key_match(const struct pcq_key *a, const struct pcq_key *b)
{
	if (a->proto != b->proto)
		return false;
	if (a->proto == 0x86dd)
		return !memcmp(a->src6, b->src6, sizeof(a->src6)) &&
		       !memcmp(a->dst6, b->dst6, sizeof(a->dst6)) &&
		       a->ports == b->ports;
	return a->src == b->src && a->dst == b->dst && a->ports == b->ports;
}

/* REA 0x100460：按 next_tx 插入速率树（小者向左，取最左者出队）。 */
static void pcq_rate_insert(struct pcq_sched_data *priv, struct pcq_queue *q)
{
	struct rb_node **p = &priv->rate_tree.rb_node;
	struct rb_node *parent = NULL;

	while (*p) {
		struct pcq_queue *cur = rb_entry(*p, struct pcq_queue, rate_node);

		parent = *p;
		if (q->next_tx < cur->next_tx)
			p = &parent->rb_left;
		else
			p = &parent->rb_right;
	}
	rb_link_node(&q->rate_node, parent, p);
	rb_insert_color(&q->rate_node, &priv->rate_tree);
}

/* REA 0x100910：按队列当前字节数选择 0..15 档，链入 class_lists[]。 */
static void pcq_update_class(struct pcq_sched_data *priv, struct pcq_queue *q)
{
	u32 cls = 0;

	if (priv->size_class_divider)
		cls = q->bytes / priv->size_class_divider;
	if (cls > PCQ_CLASSES - 1)
		cls = PCQ_CLASSES - 1;
	if (q->class_idx == cls)
		return;
	list_del(&q->class_node);
	list_add(&q->class_node, &priv->class_lists[cls]);
	q->class_idx = cls;
}

/* REA 0x10097c：从全部链表中摘除并释放一条流队列。 */
static void pcq_remove_queue(struct pcq_sched_data *priv, struct pcq_queue *q)
{
	if (!q) {
		pr_warn("remove_queue BUG: q == NULL\n");
		return;
	}
	list_del(&q->all_node);
	list_del(&q->hash_node);
	list_del(&q->class_node);
	if (skb_queue_empty(&q->skbq)) {
		list_del(&q->idle_node);
	} else {
		rb_erase(&q->rate_node, &priv->rate_tree);
		skb_queue_purge(&q->skbq);
	}
	kfree(q);
	priv->active_queues--;
}

/* REA 0x100398：由配置重算速率常量与轮转定时器。 */
static void pcq_recalc_rates(struct pcq_sched_data *priv)
{
	u64 basic = 0, burst = 0;
	u32 x;

	if (priv->cfg.rate)
		basic = PCQ_NS_PER_KIB / priv->cfg.rate;
	priv->basic_ns_per_kb = basic;
	if (priv->cfg.burst_rate)
		burst = PCQ_NS_PER_KIB / priv->cfg.burst_rate;
	priv->burst_ns_per_kb = burst;

	x = priv->cfg.rate >> 5;
	if (x < 0x2800)
		x = 0x2800;
	priv->max_bucket_time = ((u64)x * priv->basic_ns_per_kb) >> 10;
	priv->size_class_divider = priv->cfg.limit >> 4;

	if (!priv->cfg.burst_rate) {
		priv->rate_timer_interval = 0;
		return;
	}
	/* 厂商 (burst_time * 100) >> 4 jiffies；HZ=100（厂商与 #149 相同），
	 * 即 burst_time/16 秒的滑窗步长。 */
	priv->rate_timer_interval = (priv->cfg.burst_time * 100) >> 4;
	mod_timer(&priv->rate_timer, jiffies + priv->rate_timer_interval);
}

/* ------------------------------------------------------------------ */
/* 定时器                                                              */
/* ------------------------------------------------------------------ */

/* REA 0x100448：出队节流到期 -> 重新调度该 txq 的 qdisc。 */
static void pcq_schedule_timer(struct timer_list *t)
{
	struct pcq_sched_data *priv = timer_container_of(priv, t, schedule_timer);

	netif_schedule_queue(priv->sch->dev_queue);
}

/* REA 0x101498：每 100 jiffies 清理空闲超过 burst_time 秒的流队列。 */
static void pcq_flush_timer(struct timer_list *t)
{
	struct pcq_sched_data *priv = timer_container_of(priv, t, flush_timer);
	struct pcq_queue *q, *tmp;
	ktime_t now;
	u32 idle = priv->cfg.burst_time;

	if (idle < 3)
		idle = 3;
	now = ktime_get();
	spin_lock_bh(&priv->lock);
	list_for_each_entry_safe(q, tmp, &priv->idle_queues, idle_node) {
		if (q->last_tx < now - (s64)idle * NSEC_PER_SEC)
			pcq_remove_queue(priv, q);
	}
	mod_timer(&priv->flush_timer, jiffies + 100);
	spin_unlock_bh(&priv->lock);
}

/*
 * REA 0x100818：burst-rate 存在时，每 burst_time/16 秒更新一次每队列
 * ns/KiB。class_bytes[] 是 16 槽滑窗（每槽对应一个轮转 tick）；实测速率
 * = 窗内字节数 / burst_time，低于 burst-threshold（bit/s）用 burst 速率，
 * 否则用基本速率。
 */
static void pcq_rate_calc_timer(struct timer_list *t)
{
	struct pcq_sched_data *priv = timer_container_of(priv, t, rate_timer);
	struct pcq_queue *q;
	u32 idx = priv->rate_class_idx;
	u32 tick = priv->cfg.burst_time;

	spin_lock_bh(&priv->lock);
	list_for_each_entry(q, &priv->all_queues, all_node) {
		u64 bytes = q->tick_bytes + q->interval_bytes -
			    q->class_bytes[idx];
		u64 rate = 0;

		q->interval_bytes = bytes;
		q->class_bytes[idx] = q->tick_bytes;
		q->tick_bytes = 0;
		if (tick)
			rate = bytes / tick;
		if (rate * 8 < priv->cfg.burst_threshold)
			q->ns_per_kb = priv->burst_ns_per_kb;
		else
			q->ns_per_kb = priv->basic_ns_per_kb;
	}
	idx++;
	if (idx > PCQ_CLASSES - 1)
		idx = 0;
	priv->rate_class_idx = idx;
	mod_timer(&priv->rate_timer, jiffies + priv->rate_timer_interval);
	spin_unlock_bh(&priv->lock);
}

/* ------------------------------------------------------------------ */
/* enqueue                                                             */
/* ------------------------------------------------------------------ */

/*
 * 选一个 victim 队列丢包：当全局 total_limit 超限时，从最高 class（15）
 * 向 0 扫描，把该 class 首个队列移到链尾（轮转），丢弃其队尾 skb。
 * 若轮到的正是当前入队队列、或 victim 的 skbq.qlen < 2 / 为空，
 * 则改为丢弃当前 skb（返回 false）。
 * REA 0x100b1c 的 LAB_001010c0 循环。
 */
static bool pcq_drop_victim(struct pcq_sched_data *priv, struct Qdisc *sch,
			    struct pcq_queue *self, struct sk_buff **to_free)
{
	int cls;

	for (cls = PCQ_CLASSES - 1; cls >= 0; cls--) {
		struct list_head *head = &priv->class_lists[cls];
		struct pcq_queue *q;
		struct sk_buff *skb;

		if (list_empty(head))
			continue;
		q = list_first_entry(head, struct pcq_queue, class_node);
		list_move_tail(&q->class_node, head);
		if (q == self)
			return false;
		if (q->skbq.qlen < 2)
			return false;
		skb = q->skbq.prev;
		if (!skb || skb == (struct sk_buff *)&q->skbq)
			return false;
		__skb_unlink(skb, &q->skbq);
		q->bytes -= skb->len;
		sch->qstats.backlog -= skb->len;
		sch->q.qlen--;
		qdisc_qstats_drop(sch);
		__qdisc_drop(skb, to_free);
		pcq_update_class(priv, q);
		return true;
	}
	return false;
}

static int pcq_enqueue(struct sk_buff *skb, struct Qdisc *sch,
		       struct sk_buff **to_free)
{
	struct pcq_sched_data *priv = qdisc_priv(sch);
	struct pcq_key key = {};
	struct pcq_queue *q;
	struct list_head *bucket;
	u32 idx;

	/* ---- 分类键（REA 0x100b1c 0x100b64..0x100c0c） ---- */
	if (skb->protocol == htons(ETH_P_IP)) {
		const struct iphdr *iph = ip_hdr(skb);

		key.proto = 0x800;
		/*
		 * 厂商：skb->_nfct 有效时读取 nf_conn 的 tuplehash[ORIGINAL]
		 * 与 [REPLY] 的 tuple.src.u3.ip（sch+0x68 载入，&~7 为 ct，
		 * 低 3 位为 ip_conntrack_info；info < 3 视为非 reply）。
		 * 非 reply: src=original.src, dst=reply.src；reply 交换。
		 * 目的：按 NAT 前连接方向稳定分类。REA 0x100b1c 0x100bb0 附近。
		 */
		{
			enum ip_conntrack_info ctinfo;
			struct nf_conn *ct = nf_ct_get(skb, &ctinfo);

			if (ct) {
				u32 orig = (__force u32)
					ct->tuplehash[IP_CT_DIR_ORIGINAL].tuple.src.u3.ip;
				u32 reply = (__force u32)
					ct->tuplehash[IP_CT_DIR_REPLY].tuple.src.u3.ip;

				if (ctinfo < IP_CT_IS_REPLY) {
					key.src = orig;
					key.dst = reply;
				} else {
					key.src = reply;
					key.dst = orig;
				}
			} else {
				key.src = (__force u32)iph->saddr;
				key.dst = (__force u32)iph->daddr;
			}
		}
		key.src &= (__force u32)priv->cfg.src_mask;
		key.dst &= (__force u32)priv->cfg.dst_mask;
		key.ports = 0;
		if (pcq_port_mask(&priv->cfg)) {
			if (iph->protocol == IPPROTO_TCP ||
			    iph->protocol == IPPROTO_UDP) {
				u32 ports;

				memcpy(&ports, (const u8 *)iph + iph->ihl * 4, 4);
				key.ports = ports & pcq_port_mask(&priv->cfg);
			}
		}
	} else if (skb->protocol == htons(ETH_P_IPV6)) {
		const struct ipv6hdr *ip6h = ipv6_hdr(skb);
		int i;

		key.proto = 0x86dd;
		for (i = 0; i < 4; i++) {
			key.src6[i] = ((const u32 *)&ip6h->saddr)[i] &
				      ((const u32 *)&priv->cfg.src6_mask)[i];
			key.dst6[i] = ((const u32 *)&ip6h->daddr)[i] &
				      ((const u32 *)&priv->cfg.dst6_mask)[i];
		}
		key.ports = 0;
		if (pcq_port_mask(&priv->cfg)) {
			unsigned int off = 0;
			int nexthdr = ipv6_find_hdr(skb, &off, -1, NULL, NULL);

			if (nexthdr == IPPROTO_TCP || nexthdr == IPPROTO_UDP) {
				u32 ports = 0;

				if ((int)skb_headlen(skb) - (int)off < 4) {
					if (skb_copy_bits(skb, off, &ports, 4) < 0)
						ports = 0;
				} else {
					memcpy(&ports, skb->data + off, 4);
				}
				key.ports = ports & pcq_port_mask(&priv->cfg);
			}
		}
	} else {
		/* D-G34-1：非 IP。厂商 local_30=0 后直接哈希未初始化栈槽；
		 * 本实现 key 已确定性清零，所有非 IP 共用一个队列。 */
		key.proto = 0;
	}

	spin_lock_bh(&priv->lock);

	idx = (key.proto == 0x86dd) ? pcq_hash_ipv6(priv->hash_seed, &key)
				    : pcq_hash_ipv4(priv->hash_seed, &key);
	bucket = &priv->hash[idx];

	q = NULL;
	list_for_each_entry(q, bucket, hash_node) {
		if (pcq_key_match(&q->key, &key))
			break;
	}
	if (&q->hash_node == bucket) {
		/* 未命中：新建流队列（REA 0x100b1c new_queue 段）。 */
		q = kzalloc(sizeof(*q), GFP_ATOMIC);
		if (!q) {
			if (net_ratelimit())
				pr_warn("new_queue: out of memory\n");
			spin_unlock_bh(&priv->lock);
			kfree_skb(skb);
			return -ENOMEM;
		}
		q->key = key;
		skb_queue_head_init(&q->skbq);
		q->last_tx = ktime_get();
		q->next_tx = q->last_tx - (s64)priv->max_bucket_time;
		q->ns_per_kb = priv->burst_ns_per_kb;
		list_add(&q->all_node, &priv->all_queues);
		list_add(&q->hash_node, bucket);
		list_add(&q->idle_node, &priv->idle_queues);
		list_add(&q->class_node, &priv->class_lists[0]);
		q->class_idx = 0;
		priv->active_queues++;
	}

	/* ---- 入队限额（REA 0x100b1c LAB_00101054/LAB_001010c0） ---- */
	if (q->bytes >= priv->cfg.limit)
		goto drop_own;
	for (;;) {
		if (priv->cfg.total_limit < sch->qstats.backlog) {
			if (!pcq_drop_victim(priv, sch, q, to_free))
				goto drop_own;
			continue;
		}
		break;
	}

	/* 队列由空转非空：摘出 idle 链并挂入速率树（REA 0x100460）。 */
	if (skb_queue_empty(&q->skbq)) {
		list_del(&q->idle_node);
		pcq_rate_insert(priv, q);
	}
	__skb_queue_tail(&q->skbq, skb);
	q->bytes += skb->len;
	sch->qstats.backlog += skb->len;
	sch->q.qlen++;
	pcq_update_class(priv, q);
	spin_unlock_bh(&priv->lock);
	return NET_XMIT_SUCCESS;

drop_own:
	spin_unlock_bh(&priv->lock);
	__qdisc_drop(skb, to_free);
	qdisc_qstats_drop(sch);
	return NET_XMIT_DROP;
}

/* ------------------------------------------------------------------ */
/* dequeue / peek                                                      */
/* ------------------------------------------------------------------ */

/* REA 0x101250 */
static struct sk_buff *pcq_dequeue(struct Qdisc *sch)
{
	struct pcq_sched_data *priv = qdisc_priv(sch);
	struct pcq_queue *q;
	struct rb_node *node;
	struct sk_buff *skb;
	ktime_t now;
	u64 pkt_ns, next;

	now = ktime_get();
	if (!sch->q.qlen)
		return NULL;

	spin_lock_bh(&priv->lock);
	node = rb_first(&priv->rate_tree);
	if (!node) {
		spin_unlock_bh(&priv->lock);
		return NULL;
	}
	q = rb_entry(node, struct pcq_queue, rate_node);
	skb = skb_peek(&q->skbq);
	if (!skb) {
		pr_warn("pcq_dequeue BUG: found empty skb in queue\n");
		spin_unlock_bh(&priv->lock);
		return NULL;
	}

	/* 令牌桶：next = next_tx + len*ns_per_kb>>10 */
	pkt_ns = (u64)skb->len * q->ns_per_kb;
	next = q->next_tx + (pkt_ns >> 10);
	if (now < next) {
		unsigned long delay = nsecs_to_jiffies(next - now);

		/* 厂商 sch+0x58->dev_queue->dev->_tx[0].state bit0：
		 * netif_queue_stopped(dev)；停队时不重挂定时器。 */
		if (!netif_queue_stopped(sch->dev_queue->dev))
			mod_timer(&priv->schedule_timer, jiffies + 1 + delay);
		qdisc_qstats_overlimit(sch);
		spin_unlock_bh(&priv->lock);
		return NULL;
	}

	rb_erase(node, &priv->rate_tree);
	next = q->next_tx + (pkt_ns >> 10);
	q->next_tx = next;
	{
		ktime_t floor = now - (s64)priv->max_bucket_time;

		if (q->next_tx < floor)
			q->next_tx = floor;
	}
	q->last_tx = now;

	skb = __skb_dequeue(&q->skbq);
	if (unlikely(!skb)) {
		pr_warn("pcq_dequeue BUG: found empty skb in queue\n");
		/* 队列已被掏空：与厂商一致，放回 idle 链 */
		list_add(&q->idle_node, &priv->idle_queues);
		pcq_update_class(priv, q);
		spin_unlock_bh(&priv->lock);
		return NULL;
	}
	qdisc_bstats_update(sch, skb);
	qdisc_qstats_backlog_dec(sch, skb);

	if (skb_queue_empty(&q->skbq))
		list_add(&q->idle_node, &priv->idle_queues);
	else
		pcq_rate_insert(priv, q);

	q->bytes -= skb->len;
	q->tick_bytes += skb->len;
	pcq_update_class(priv, q);
	sch->q.qlen--;
	if (!sch->q.qlen && sch->qstats.backlog) {
		pr_warn("pcq BUG: empty pcq contains %u bytes\n",
			sch->qstats.backlog);
		sch->qstats.backlog = 0;
	}
	spin_unlock_bh(&priv->lock);
	return skb;
}

/* REA 0x100abc */
static struct sk_buff *pcq_peek(struct Qdisc *sch)
{
	struct pcq_sched_data *priv = qdisc_priv(sch);
	struct rb_node *node;
	struct sk_buff *skb = NULL;

	spin_lock_bh(&priv->lock);
	node = rb_first(&priv->rate_tree);
	if (node)
		skb = skb_peek(&rb_entry(node, struct pcq_queue,
					 rate_node)->skbq);
	spin_unlock_bh(&priv->lock);
	return skb;
}

/* ------------------------------------------------------------------ */
/* init / change / reset / destroy / dump                              */
/* ------------------------------------------------------------------ */

static int pcq_change(struct Qdisc *sch, struct nlattr *opt,
		      struct netlink_ext_ack *extack);

/* REA 0x1006a0 */
static int pcq_init(struct Qdisc *sch, struct nlattr *opt,
		    struct netlink_ext_ack *extack)
{
	struct pcq_sched_data *priv = qdisc_priv(sch);
	int i;

	memset(priv, 0, sizeof(*priv));
	priv->sch = sch;
	INIT_LIST_HEAD(&priv->all_queues);
	for (i = 0; i < PCQ_HASH_BUCKETS; i++)
		INIT_LIST_HEAD(&priv->hash[i]);
	get_random_bytes(&priv->hash_seed, sizeof(priv->hash_seed));
	priv->rate_tree = RB_ROOT;
	INIT_LIST_HEAD(&priv->idle_queues);
	for (i = 0; i < PCQ_CLASSES; i++)
		INIT_LIST_HEAD(&priv->class_lists[i]);
	spin_lock_init(&priv->lock);

	timer_setup(&priv->schedule_timer, pcq_schedule_timer, 0);
	timer_setup(&priv->flush_timer, pcq_flush_timer, 0);
	timer_setup(&priv->rate_timer, pcq_rate_calc_timer, 0);
	mod_timer(&priv->flush_timer, jiffies + 100);

	/* 官方 pcq_init 默认值：limit=30000、total_limit=2000000，
	 * v4 掩码全 1，端口掩码 0，rate/burst 0。 */
	priv->cfg.limit = 30000;
	priv->cfg.total_limit = 2000000;
	priv->cfg.src_mask = 0xffffffff;
	priv->cfg.dst_mask = 0xffffffff;
	pcq_recalc_rates(priv);
	sch->q.qlen = 0;

	return pcq_change(sch, opt, extack);
}

/* REA 0x100570 */
static int pcq_change(struct Qdisc *sch, struct nlattr *opt,
		      struct netlink_ext_ack *extack)
{
	struct pcq_sched_data *priv = qdisc_priv(sch);
	struct pcq_qopt *cfg = &priv->cfg;

	if (!opt) {
		pr_info("pcq_change: no attributes\n");
		return 0;
	}
	/* 厂商 0x100570 检查的是 nlattr->nla_len 原始字段（含 4 字节头），
	 * 即 0x4c = 4 + 0x48 载荷；内核 nla_len() 辅助函数返回的是去掉
	 * 头之后的载荷长度，不能用于此处。 */
	if (opt->nla_len != 0x4c) {
		pr_warn("pcq_change: invalid attribute length\n");
		return -EINVAL;
	}

	spin_lock_bh(&priv->lock);
	memcpy(cfg, nla_data(opt), sizeof(*cfg));
	/* 厂商将 limit/total_limit（KiB）原地 x1000 转字节。 */
	cfg->limit *= 1000;
	cfg->total_limit *= 1000;
	pcq_recalc_rates(priv);
	spin_unlock_bh(&priv->lock);

	pr_info("pcq_change: rate=%u, limit=%ukB, total_limit=%ukB, "
		"srcmask=%pI4:%04x, dstmask=%pI4:%04x, "
		"src6mask=%pI6c dst6mask=%pI6c, "
		"basic_nanoseconds_per_kb=%llu, burst_nanoseconds_per_kb=%llu, "
		"max_bucket_time=%llu, size_class_divider=%u\n",
		cfg->rate, cfg->limit / 1000, cfg->total_limit / 1000,
		&cfg->src_mask, be16_to_cpu(cfg->src_port_mask),
		&cfg->dst_mask, be16_to_cpu(cfg->dst_port_mask),
		&cfg->src6_mask, &cfg->dst6_mask,
		priv->basic_ns_per_kb, priv->burst_ns_per_kb,
		priv->max_bucket_time, priv->size_class_divider);
	return 0;
}

/* REA 0x100a10 */
static void pcq_reset(struct Qdisc *sch)
{
	struct pcq_sched_data *priv = qdisc_priv(sch);
	struct pcq_queue *q, *tmp;

	spin_lock_bh(&priv->lock);
	list_for_each_entry_safe(q, tmp, &priv->all_queues, all_node)
		pcq_remove_queue(priv, q);
	timer_delete(&priv->schedule_timer);
	sch->q.qlen = 0;
	sch->qstats.backlog = 0;
	spin_unlock_bh(&priv->lock);
}

/* REA 0x100a8c */
static void pcq_destroy(struct Qdisc *sch)
{
	struct pcq_sched_data *priv = qdisc_priv(sch);

	pcq_reset(sch);
	timer_delete_sync(&priv->flush_timer);
	timer_delete_sync(&priv->rate_timer);
}

/* REA 0x100348：TCA_OPTIONS 回显 0x48 字节配置；失败时按厂商做
 * (tail-data) 裁剪（等价 skb_trim(skb, skb->len)）并返回 -1。 */
static int pcq_dump(struct Qdisc *sch, struct sk_buff *skb)
{
	struct pcq_sched_data *priv = qdisc_priv(sch);

	if (nla_put(skb, TCA_OPTIONS, sizeof(priv->cfg), &priv->cfg))
		goto nla_put_failure;
	return skb->len;

nla_put_failure:
	skb_trim(skb, (unsigned int)(skb_tail_pointer(skb) - skb->data));
	return -1;
}

/*
 * REA 0x1004c0：RouterOS Qdisc_ops.dump_stats_ext。向 gnet_dump 追加
 * attr type 5 / 4 字节 —— 当前活跃流队列数（厂商 sch+0x42b8）。
 * 失败时与厂商一致：若 d->lock 存在则就地 spin_unlock_bh（厂商调用
 * 0x100328 = queued_spin_unlock + local_bh_enable）。
 */
static int pcq_dump_stats(struct Qdisc *sch, struct gnet_dump *d)
{
	struct pcq_sched_data *priv = qdisc_priv(sch);
	u32 count;

	if (!d->tail)
		return 0;
	count = priv->active_queues;
	if (nla_put(d->skb, 5, sizeof(count), &count)) {
		if (d->lock)
			spin_unlock_bh(d->lock);
		return -1;
	}
	return 0;
}

/* ------------------------------------------------------------------ */
/* module                                                              */
/* ------------------------------------------------------------------ */

static struct Qdisc_ops pcq_qdisc_ops __read_mostly = {
	.id		= "pcq",
	.priv_size	= sizeof(struct pcq_sched_data),
	.enqueue	= pcq_enqueue,
	.dequeue	= pcq_dequeue,
	.peek		= pcq_peek,
	.init		= pcq_init,
	.reset		= pcq_reset,
	.destroy	= pcq_destroy,
	.change		= pcq_change,
	.dump		= pcq_dump,
	.dump_stats_ext	= pcq_dump_stats,
	.owner		= THIS_MODULE,
};

static int __init pcq_module_init(void)
{
	pr_info("sizeof(struct queue): %u\n", (unsigned int)sizeof(struct pcq_queue));
	return register_qdisc(&pcq_qdisc_ops);
}

static void __exit pcq_module_exit(void)
{
	unregister_qdisc(&pcq_qdisc_ops);
}

module_init(pcq_module_init);
module_exit(pcq_module_exit);

MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("RouterOS PCQ qdisc (kind=pcq) recovered from 7.26beta7 sch_pcq.ko");
MODULE_AUTHOR("W-G34 reconstruction");
