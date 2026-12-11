// SPDX-License-Identifier: GPL-2.0
/*
 * netfilter module for userspace packet logging daemons (RouterOS ULOG).
 *
 * Source scaffold: MikroTik GPL 7.25.1 drop gpl/.../ulog/ulog.c
 * Behaviour authority: official RouterOS 7.26beta7 misc/ulog.ko
 *   (sha256 0x...; REA decompile-all: ulog_target @ text+0x1f8 size 1160,
 *   ulog_timer, ulog_alloc_skb, init_module, cleanup_module).
 *   The official binary builds one 0xa8-byte ulog_packet_msg (7.26 ABI) per
 *   packet and broadcasts it on NETLINK_NFLOG group nlgroup+1 through a
 *   32-group kernel socket.  See ulog.h for the byte-level message contract.
 *
 * 6.18.60 adaptation notes:
 *   - skb->ingress_priority was removed from mainline after 5.6; the field is
 *     emitted as 0.  skb->priority is emitted as egress_prio as before.
 *   - nf_bridge_info.physindev/physoutdev became physinif/physoutdev;
 *     nf_bridge_get_physinif()/nf_bridge_get_physoutdev() are used.
 *   - The dead 7.25.1 "qlen" global check is not reproduced; the official
 *     7.26 binary only checks ub->qlen against qthreshold, as implemented.
 */
#define EXPORT_SYMTAB

#include <linux/netlink.h>
#include <linux/ip.h>
#include <linux/ipv6.h>
#include <linux/module.h>
#include <linux/timer.h>
#include <linux/jiffies.h>
#include <linux/netfilter_bridge.h>
#include <net/netfilter/nf_conntrack.h>
#include "ulog.h"

EXPORT_SYMBOL(ulog_target);

MODULE_LICENSE("GPL");
MODULE_AUTHOR("Harald Welte <laforge@gnumonks.org>");
MODULE_DESCRIPTION("RouterOS 7.26 ULOG userspace logging module");

#define ULOG_NL_EVENT		111
#define ULOG_MAXNLGROUPS	32

#define PRINTR(format, args...) do { if (net_ratelimit()) pr_info(format, ## args); } while (0)

static int nlbufsiz = 4096;
module_param(nlbufsiz, int, 0);
MODULE_PARM_DESC(nlbufsiz, "netlink buffer size");

static int flushtimeout = HZ / 10;
module_param(flushtimeout, int, 0);
MODULE_PARM_DESC(flushtimeout, "buffer flush timeout");

typedef struct {
	unsigned int qlen;		/* number of nlmsgs in the skb */
	struct nlmsghdr *lastnlh;	/* netlink header of last msg in skb */
	struct sk_buff *skb;		/* the pre-allocated skb */
	struct timer_list timer;	/* the timer function */
} ulog_buff_t;

static ulog_buff_t ulog_buffers[ULOG_MAXNLGROUPS];
static struct sock *nflognl;
static DEFINE_SPINLOCK(ulog_lock);

static void ulog_send(unsigned int nlgroupnum)
{
	ulog_buff_t *ub = &ulog_buffers[nlgroupnum];

	if (timer_pending(&ub->timer))
		timer_delete(&ub->timer);

	/* last nlmsg needs NLMSG_DONE */
	if (ub->qlen > 1)
		ub->lastnlh->nlmsg_type = NLMSG_DONE;

	NETLINK_CB(ub->skb).dst_group = nlgroupnum + 1;
	netlink_broadcast(nflognl, ub->skb, 0, nlgroupnum + 1, GFP_ATOMIC);

	ub->qlen = 0;
	ub->skb = NULL;
	ub->lastnlh = NULL;
}

static void ulog_timer(struct timer_list *t)
{
	ulog_buff_t *ub = container_of(t, ulog_buff_t, timer);

	spin_lock_bh(&ulog_lock);
	ulog_send(ub - &ulog_buffers[0]);
	spin_unlock_bh(&ulog_lock);
}

static struct sk_buff *ulog_alloc_skb(unsigned int size)
{
	struct sk_buff *skb;

	skb = alloc_skb(nlbufsiz, GFP_ATOMIC);
	if (!skb) {
		PRINTR("ULOG: can't alloc whole buffer %ub!\n", nlbufsiz);
		skb = alloc_skb(size, GFP_ATOMIC);
		if (!skb)
			PRINTR("ULOG: can't even allocate %ub\n", size);
	}

	return skb;
}

void ulog_target(const struct sk_buff *skb, const struct net_device *in,
		 const struct net_device *out,
		 struct ulog_info *loginfo, char type)
{
	ulog_buff_t *ub;
	ulog_packet_msg_t *pm;
	unsigned int size, copy_len;
	struct nlmsghdr *nlh;
	enum ip_conntrack_info ctinfo;
	const struct nf_bridge_info *nf_bridge;
	struct nf_conn *ct = nf_ct_get(skb, &ctinfo);
	unsigned int groupnum = ffs(loginfo->nl_group) - 1;
	unsigned int flags;

	/* Official 7.26 refuses an empty/out-of-range nl_group. */
	if (!loginfo->nl_group || groupnum > 31) {
		if (net_ratelimit())
			pr_info("ULOG: invalid nl_group\n");
		return;
	}

	if (loginfo->copy_range == 0 || loginfo->copy_range > skb->len)
		copy_len = skb->len;
	else
		copy_len = loginfo->copy_range;

	size = NLMSG_SPACE(sizeof(*pm) + copy_len);

	ub = &ulog_buffers[groupnum];

	spin_lock_bh(&ulog_lock);

	if (!ub->skb) {
		if (!(ub->skb = ulog_alloc_skb(size)))
			goto alloc_failure;
	} else if (ub->qlen >= loginfo->qthreshold ||
		   size > skb_tailroom(ub->skb)) {
		ulog_send(groupnum);
		if (!(ub->skb = ulog_alloc_skb(size)))
			goto alloc_failure;
	}

	nlh = nlmsg_put(ub->skb, 0, ub->qlen, ULOG_NL_EVENT,
			size - sizeof(*nlh), 0);
	if (!nlh)
		goto nlmsg_failure;
	ub->qlen++;

	pm = NLMSG_DATA(nlh);
	memset(pm, 0, sizeof(*pm));

	if (loginfo->prefix[0] != '\0')
		strncpy(pm->prefix, loginfo->prefix, sizeof(pm->prefix));

	if (skb_network_header(skb) - skb_mac_header(skb) == sizeof(struct ethhdr))
		memcpy(pm->mac, eth_hdr(skb)->h_source, ETH_ALEN);

	if (in)
		pm->indev_idx = in->ifindex;
	if (out)
		pm->outdev_idx = out->ifindex;

	pm->ingress_prio = 0;		/* 5.6 skb->ingress_priority, removed */
	pm->egress_prio = skb->priority;
	pm->type = type;

	pm->inphysdev_idx = -1;
	pm->outphysdev_idx = -1;
	nf_bridge = nf_bridge_info_get(skb);
	if (nf_bridge) {
		int inif = nf_bridge_get_physinif(skb);
		struct net_device *physoutdev = nf_bridge_get_physoutdev(skb);

		if (inif)
			pm->inphysdev_idx = inif;
		if (physoutdev)
			pm->outphysdev_idx = physoutdev->ifindex;
	}

	pm->mark = skb->mark;

	/* Official 7.26 ct state/NAT flags word. */
	if (!ct) {
		flags = (ctinfo == IP_CT_UNTRACKED) ? 0x100 : 1;
	} else {
		flags = 1 << (ctinfo % 3 + 1);
		if (ct->status & IPS_SRC_NAT)
			flags |= 0x40;
		if (ct->status & IPS_DST_NAT)
			flags |= 0x80;
	}
	pm->flags = flags;

	pm->ext_u32 = loginfo->ext_u32;
	if (loginfo->ext_str[0] != '\0')
		strncpy(pm->ext_str, loginfo->ext_str, sizeof(pm->ext_str));

	if (ct) {
		struct nf_conntrack_tuple *src =
			&ct->tuplehash[IP_CT_DIR_ORIGINAL].tuple;
		struct nf_conntrack_tuple *dst =
			&ct->tuplehash[IP_CT_DIR_REPLY].tuple;

		pm->ct = true;
		if (ctinfo < IP_CT_IS_REPLY) {
			memcpy(pm->ct_src1, &src->src.u3, sizeof(pm->ct_src1));
			memcpy(pm->ct_src2, &dst->dst.u3, sizeof(pm->ct_src2));
			memcpy(pm->ct_dst1, &src->dst.u3, sizeof(pm->ct_dst1));
			memcpy(pm->ct_dst2, &dst->src.u3, sizeof(pm->ct_dst2));
			pm->ct_src1_port = src->src.u.all;
			pm->ct_src2_port = dst->dst.u.all;
			pm->ct_dst1_port = src->dst.u.all;
			pm->ct_dst2_port = dst->src.u.all;
		} else {
			memcpy(pm->ct_src1, &dst->src.u3, sizeof(pm->ct_src1));
			memcpy(pm->ct_src2, &src->dst.u3, sizeof(pm->ct_src2));
			memcpy(pm->ct_dst1, &dst->dst.u3, sizeof(pm->ct_dst1));
			memcpy(pm->ct_dst2, &src->src.u3, sizeof(pm->ct_dst2));
			pm->ct_src1_port = dst->src.u.all;
			pm->ct_src2_port = src->dst.u.all;
			pm->ct_dst1_port = dst->dst.u.all;
			pm->ct_dst2_port = src->src.u.all;
		}
#if IS_ENABLED(CONFIG_NF_CONNTRACK_MARK)
		/* Official: 32-bit store of a 16-bit load from ct->mark. */
		pm->ct_mark16 = (__u16)ct->mark;
#endif
	}

	if (copy_len) {
		if (type == 0)
			memcpy(pm->payload, skb_mac_header(skb), copy_len);
		else if (type == 1)
			memcpy(pm->payload, ip_hdr(skb), copy_len);
		else if (type == 2)
			memcpy(pm->payload, ipv6_hdr(skb), copy_len);
	}

	/* check if we are building multi-part messages */
	if (ub->qlen > 1)
		ub->lastnlh->nlmsg_flags |= NLM_F_MULTI;

	ub->lastnlh = nlh;

	/* if timer isn't already running, start it */
	if (!timer_pending(&ub->timer))
		mod_timer(&ub->timer, jiffies + flushtimeout);

	spin_unlock_bh(&ulog_lock);
	return;

nlmsg_failure:
	PRINTR("ULOG: error during NLMSG_PUT\n");
alloc_failure:
	PRINTR("ULOG: Error building netlink message\n");
	spin_unlock_bh(&ulog_lock);
}

static int __init ulog_init(void)
{
	struct netlink_kernel_cfg cfg = {
		.groups = ULOG_MAXNLGROUPS,
	};
	int i;

	if (nlbufsiz >= 128 * 1024) {
		pr_info("Netlink buffer has to be <= 128kB\n");
		return -EINVAL;
	}

	for (i = 0; i < ULOG_MAXNLGROUPS; i++)
		timer_setup(&ulog_buffers[i].timer, ulog_timer, 0);

	nflognl = netlink_kernel_create(&init_net, NETLINK_NFLOG, &cfg);
	if (!nflognl)
		return -ENOMEM;

	return 0;
}

static void __exit ulog_fini(void)
{
	ulog_buff_t *ub;
	int i;

	netlink_kernel_release(nflognl);
	nflognl = NULL;

	for (i = 0; i < ULOG_MAXNLGROUPS; i++) {
		ub = &ulog_buffers[i];
		if (timer_pending(&ub->timer))
			timer_delete(&ub->timer);
		if (ub->skb) {
			kfree_skb(ub->skb);
			ub->skb = NULL;
		}
	}
}

module_init(ulog_init);
module_exit(ulog_fini);
