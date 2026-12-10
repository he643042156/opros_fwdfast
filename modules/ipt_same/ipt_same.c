// SPDX-License-Identifier: GPL-2.0
/*
 * ipt_SAME - netfilter SAME target, recovered from the official RouterOS
 * 7.26beta7 vendor module.
 *
 * Recovery basis (R-01 / S-7):
 *   - official binary: /lib/modules/5.6.3/net/ipv4/netfilter/ipt_SAME.ko
 *     sha256 4aa9bbce5e1d526cebbeab7b0cf3d93ed2c74dcd05af790f1daf8c58c6081c75
 *   - REA corpus: work/module/ipt_SAME (Ghidra 12.2)
 *     same_destroy@0x10030c, same_check@0x100318, same_target@0x10042c,
 *     init_module@0x1004f8, cleanup_module@0x100508
 *   - registration struct @0x100520: name "SAME", revision 0,
 *     targetsize 0xb8, table "nat", hooks 0x11 (PRE_ROUTING|POST_ROUTING),
 *     family AF_INET.
 *
 * The target data layout is dictated by the official module (and therefore
 * by what the official net writes for action=same):
 *
 *   struct ipt_same_info {            offset
 *       __u8  flags;                  +0x00  bit0: do not add src to hash
 *       __u8  pad[3];
 *       __u32 num_ranges;             +0x04  1..10
 *       __u32 count;                  +0x08  kernel-computed number of ips
 *       __u32 pad2;                   +0x0c
 *       __u64 iparray;                +0x10  kernel-private host-order array
 *       struct ipt_same_ip ip[10];    +0x18
 *   };
 *   struct ipt_same_ip {             16 bytes
 *       __u32 flags;                  +0x00  nf_nat_range.flags (bit0 set)
 *       __u32 min;                    +0x04  network order
 *       __u32 max;                    +0x08  network order
 *       __u16 min_port;               +0x0c
 *       __u16 max_port;               +0x0e
 *   };
 *   sizeof(struct ipt_same_info) == 0xb8 == official targetsize.
 */
#include <linux/module.h>
#include <linux/skbuff.h>
#include <linux/netfilter/x_tables.h>
#include <linux/netfilter_ipv4/ip_tables.h>
#include <net/netfilter/nf_nat.h>
#include <net/netfilter/nf_conntrack.h>

#define IPT_SAME_MAX_RANGE 10

struct ipt_same_ip {
	__u32 flags;
	__u32 min;
	__u32 max;
	__u16 min_port;
	__u16 max_port;
};

struct ipt_same_info {
	__u8 flags;
	__u8 pad[3];
	__u32 num_ranges;
	__u32 count;
	__u32 pad2;
	__u64 iparray;
	struct ipt_same_ip ip[IPT_SAME_MAX_RANGE];
};

static void same_destroy(const struct xt_tgdtor_param *par)
{
	const struct ipt_same_info *info = par->targinfo;

	kfree((void *)(unsigned long)info->iparray);
}

static int same_check(const struct xt_tgchk_param *par)
{
	struct ipt_same_info *info = par->targinfo;
	u32 count = 0;
	int i;

	/* same_check@0x100318: num_ranges must be 1..10 */
	info->count = 0;
	if (info->num_ranges - 1 >= IPT_SAME_MAX_RANGE)
		return -EINVAL;

	for (i = 0; i < info->num_ranges; i++) {
		u32 min = ntohl(info->ip[i].min);
		u32 max = ntohl(info->ip[i].max);
		u32 len;

		if (min > max)
			return -EINVAL;
		/* range flags bit0 must be set (official tbz w5,#0) */
		if (!(info->ip[i].flags & 1))
			return -EINVAL;
		len = max + 1 - min;
		if (len == 0) {
			/* 0xffffffff wrap: only legal when max == 0xffffffff */
			if (max != 0)
				return -EINVAL;
		} else if (count + len < count) {
			return -EINVAL;
		}
		count += len;
		info->count = count;
	}

	if (count == 0)
		return -EINVAL;

	info->iparray = (__u64)(unsigned long)kmalloc(count * sizeof(u32),
						     GFP_KERNEL);
	if (!info->iparray)
		return -EINVAL;

	{
		u32 n = 0;
		u32 *array = (u32 *)(unsigned long)info->iparray;

		for (i = 0; i < info->num_ranges; i++) {
			u32 cur = ntohl(info->ip[i].min);
			u32 max = ntohl(info->ip[i].max);

			while (cur <= max) {
				if (n >= info->count)
					goto err_free;
				array[n++] = cur;
				if (cur == 0xffffffff)
					break;
				cur++;
			}
		}
	}
	return 0;
err_free:
	kfree((void *)(unsigned long)info->iparray);
	info->iparray = 0;
	return -EINVAL;
}

static unsigned int same_target(struct sk_buff *skb,
				const struct xt_action_param *par)
{
	const struct ipt_same_info *info = par->targinfo;
	struct nf_nat_range2 range;
	const struct nf_conntrack_tuple *tuple;
	enum ip_conntrack_info ctinfo;
	struct nf_conn *ct;
	u32 hash, idx;
	u32 addr;

	memset(&range, 0, sizeof(range));

	/* official same_target@0x10042c only accepts PRE/POST_ROUTING */
	if (xt_hooknum(par) != NF_INET_PRE_ROUTING &&
	    xt_hooknum(par) != NF_INET_POST_ROUTING) {
		WARN_ON_ONCE(1);
		return NF_DROP;
	}

	ct = nf_ct_get(skb, &ctinfo);
	if (!ct)
		return NF_DROP;
	tuple = nf_ct_tuple(ct, IP_CT_DIR_ORIGINAL);

	/* hash over original source, optionally mixed with original dst */
	hash = ntohl(tuple->src.u3.ip);
	if (!(info->flags & 1))
		hash += ntohl(tuple->dst.u3.ip);
	if (!info->count)
		return NF_DROP;
	idx = hash % info->count;
	addr = htonl(((const u32 *)(unsigned long)info->iparray)[idx]);

	range.flags = info->ip[0].flags;
	range.min_addr.ip = addr;
	range.max_addr.ip = addr;
	range.min_proto.all = info->ip[0].min_port;
	range.max_proto.all = info->ip[0].max_port;

	nf_nat_setup_info(ct, &range,
			  xt_hooknum(par) == NF_INET_POST_ROUTING ?
			  NF_NAT_MANIP_SRC : NF_NAT_MANIP_DST);
	return NF_DROP;
}

static struct xt_target same_tg_reg __read_mostly = {
	.name		= "SAME",
	.revision	= 0,
	.family		= NFPROTO_IPV4,
	.table		= "nat",
	.hooks		= (1 << NF_INET_PRE_ROUTING) |
			  (1 << NF_INET_POST_ROUTING),
	.target		= same_target,
	.checkentry	= same_check,
	.destroy	= same_destroy,
	.targetsize	= sizeof(struct ipt_same_info),
	.me		= THIS_MODULE,
};

static int __init same_init(void)
{
	BUILD_BUG_ON(sizeof(struct ipt_same_info) != 0xb8);
	return xt_register_target(&same_tg_reg);
}

static void __exit same_exit(void)
{
	xt_unregister_target(&same_tg_reg);
}

module_init(same_init);
module_exit(same_exit);

MODULE_LICENSE("GPL");
MODULE_AUTHOR("RouterOS vendor module recovered for XG-040G-MD");
MODULE_DESCRIPTION("iptables SAME target (recovered from RouterOS 7.26beta7)");
MODULE_ALIAS("ipt_SAME");
