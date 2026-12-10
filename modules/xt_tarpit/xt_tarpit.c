// SPDX-License-Identifier: GPL-2.0
/*
 * xt_tarpit - netfilter TARPIT target, recovered from the official RouterOS
 * 7.26beta7 vendor module.
 *
 * Recovery basis (R-01 / S-7):
 *   - official binary: /lib/modules/5.6.3/net/ipv4/netfilter/ipt_TARPIT.ko
 *     sha256 e56f5a653070ef05c31ba527baa69eb0dbaac9e7e7b9387ce1d0a5a733c7664b
 *   - REA corpus: work/module/ipt_TARPIT (Ghidra 12.2)
 *     check@0x100330, tarpit@0x100390 (instruction-level re-check in
 *     GNF/rea/ipt_TARPIT_tarpit_insns.json), init_module@0x100b50
 *   - registration struct @0x100a80: name "TARPIT", revision 0,
 *     targetsize 0, table NULL (check() forces "filter"), hooks 0,
 *     family AF_INET.
 *
 * Wire behaviour recovered from tarpit@0x100390:
 *   - only ihl == 5, only first fragment (frag_off & IP_OFFSET == 0),
 *     FIN/RST packets are dropped; TCP checksum must verify.
 *   - SYN (without ACK): reply SYN|ACK, seq = secure_tcp_seq(swapped
 *     saddr/daddr, swapped ports), ack_seq = orig seq + 1, window 0x0005.
 *   - ACK (no SYN): reply ACK (rate limited), seq = orig ack_seq,
 *     ack_seq = orig seq, window 0.
 *   - SYN|ACK: reply RST, seq = orig ack_seq, ack_seq = 0.
 *   - doff=5 (TCP options stripped), DF set, id 0, IP checksum and
 *     pseudohdr TCP checksum recomputed; reply is routed to the original
 *     source and transmitted directly (no netfilter re-entry).
 *
 * 6.18 adaptations (documented deviations):
 *   - inet_getpeer()/inet_peer_xrlim_allow() are not exported when
 *     CONFIG_IPV6=y in 6.18 (EXPORT_IPV6_MOD); the per-peer token bucket
 *     (6*timeout burst, 100 jiffies refill) is reimplemented locally.
 *   - TCP checksum validation uses skb_checksum() so non-linear skbs are
 *     handled (vendor read the linear area only).
 *   - TTL uses ip4_dst_hoplimit() instead of the vendor net->ipv4 sysctl
 *     lookup (same default 64 on this platform).
 */
#include <linux/module.h>
#include <linux/skbuff.h>
#include <linux/jiffies.h>
#include <linux/spinlock.h>
#include <linux/ip.h>
#include <linux/tcp.h>
#include <linux/in_route.h>
#include <net/checksum.h>
#include <net/ip.h>
#include <net/tcp.h>
#include <net/route.h>
#include <net/secure_seq.h>
#include <net/neighbour.h>
#include <net/l3mdev.h>
#include <linux/netfilter/x_tables.h>
#include <linux/netfilter_ipv4/ip_tables.h>

#define TARPIT_RL_TIMEOUT	100	/* jiffies, same argument as vendor */
#define TARPIT_RL_BURST		6	/* XRLIM_BURST_FACTOR */
#define TARPIT_RL_SLOTS		256

struct tarpit_rl {
	__be32 addr;
	unsigned long tokens;
	unsigned long last;
};

static DEFINE_SPINLOCK(tarpit_rl_lock);
static struct tarpit_rl tarpit_rl_table[TARPIT_RL_SLOTS];

static bool tarpit_xrlim_allow(__be32 addr, int timeout)
{
	struct tarpit_rl *p;
	unsigned long flags, now, token, otoken, delta;
	bool rc = false;
	u32 hash = (__force u32)addr;

	hash ^= hash >> 16;
	hash ^= hash >> 8;
	p = &tarpit_rl_table[hash & (TARPIT_RL_SLOTS - 1)];

	spin_lock_irqsave(&tarpit_rl_lock, flags);
	if (p->addr != addr) {
		p->addr = addr;
		p->tokens = 0;
		p->last = 0;
	}
	token = otoken = p->tokens;
	now = jiffies;
	delta = now - p->last;
	if (delta) {
		p->last = now;
		token += delta;
		if (token > (unsigned long)TARPIT_RL_BURST * timeout)
			token = (unsigned long)TARPIT_RL_BURST * timeout;
	}
	if (token >= (unsigned long)timeout) {
		token -= timeout;
		rc = true;
	}
	if (token != otoken)
		p->tokens = token;
	spin_unlock_irqrestore(&tarpit_rl_lock, flags);
	return rc;
}

/* Send the crafted reply directly, mirroring the vendor ip_direct_send path. */
static void tarpit_send(struct sk_buff *nskb, const struct sk_buff *skb)
{
	struct flowi4 fl4;
	struct rtable *rt;
	struct neighbour *neigh;
	struct net_device *dev;
	struct iphdr *niph;
	struct tcphdr *ntcph;
	__be32 daddr;
	u8 tos;

	/* pskb_expand_head() below may relocate skb->head, so header
	 * pointers are (re)derived from nskb on every use.
	 */
	niph = ip_hdr(nskb);
	daddr = niph->daddr;
	tos = niph->tos;

	flowi4_init_output(&fl4, l3mdev_master_ifindex_rcu(skb->dev), 0,
			   tos, RT_SCOPE_UNIVERSE, IPPROTO_TCP, 0,
			   daddr, 0, 0, 0, KUIDT_INIT(0));

	rt = ip_route_output_flow(&init_net, &fl4, NULL);
	if (IS_ERR(rt)) {
		kfree_skb(nskb);
		return;
	}

	skb_dst_drop(nskb);
	skb_dst_set(nskb, &rt->dst);

	if (nskb->len > dst_mtu(&rt->dst)) {
		kfree_skb(nskb);
		return;
	}

	dev = rt->dst.dev;
	if (skb_headroom(nskb) < LL_RESERVED_SPACE(dev) &&
	    pskb_expand_head(nskb,
			     LL_RESERVED_SPACE(dev) - skb_headroom(nskb),
			     0, GFP_ATOMIC)) {
		kfree_skb(nskb);
		return;
	}

	niph = ip_hdr(nskb);
	ntcph = (struct tcphdr *)((u8 *)niph + niph->ihl * 4);
	niph->ttl = ip4_dst_hoplimit(&rt->dst);
	ip_send_check(niph);
	ntcph->check = 0;
	ntcph->check = tcp_v4_check(sizeof(struct tcphdr), niph->saddr,
				    niph->daddr,
				    csum_partial(ntcph, sizeof(struct tcphdr), 0));

	nskb->dev = dev;
	neigh = dst_neigh_lookup(&rt->dst, &fl4.daddr);
	if (neigh) {
		neigh_output(neigh, nskb, false);
		neigh_release(neigh);
		return;
	}

	if (net_ratelimit())
		pr_info("TARPIT ip_direct_send: no header cache and no neighbor!\n");
	kfree_skb(nskb);
}

static unsigned int tarpit_target(struct sk_buff *skb,
				  const struct xt_action_param *par)
{
	const struct iphdr *iph;
	const struct tcphdr *tcph;
	struct sk_buff *nskb;
	struct iphdr *niph;
	struct tcphdr *ntcph;
	u32 tcplen;
	__wsum csum;

	if (skb->len < sizeof(struct iphdr) + sizeof(struct tcphdr))
		goto drop;
	if (!pskb_may_pull(skb, sizeof(struct iphdr)))
		goto drop;

	iph = ip_hdr(skb);
	if (iph->ihl != 5)
		goto drop;
	if (iph->frag_off & htons(IP_OFFSET))
		goto drop;
	if (!pskb_may_pull(skb, iph->ihl * 4 + sizeof(struct tcphdr)))
		goto drop;

	tcph = (const struct tcphdr *)((const u8 *)iph + iph->ihl * 4);
	if (tcph->fin || tcph->rst)
		goto drop;

	tcplen = skb->len - iph->ihl * 4;
	if (tcplen < sizeof(struct tcphdr))
		goto drop;

	/* vendor validates the TCP checksum (fold == 0xffff) */
	csum = skb_checksum(skb, iph->ihl * 4, tcplen, 0);
	if (csum_fold(csum_tcpudp_nofold(iph->saddr, iph->daddr, tcplen,
					 IPPROTO_TCP, csum)))
		goto drop;

	/* SYN always answered; plain ACK replies rate limited per peer */
	if (!tcph->syn &&
	    (!tcph->ack || !tarpit_xrlim_allow(iph->daddr, TARPIT_RL_TIMEOUT)))
		goto drop;

	nskb = skb_copy(skb, GFP_ATOMIC);
	if (!nskb)
		goto drop;

	/* copy carries a conntrack reference; official drops it and zeroes */
	nf_reset_ct(nskb);

	niph = ip_hdr(nskb);
	ntcph = (struct tcphdr *)((u8 *)niph + niph->ihl * 4);

	/* strip TCP options: doff = 5 (bfi 0x1c,0x3 with 5) */
	ntcph->doff = 5;
	skb_trim(nskb, niph->ihl * 4 + sizeof(struct tcphdr));

	niph->tot_len = htons(nskb->len);

	{
		__be32 saddr = niph->saddr;
		__be16 sport = ntcph->source;

		niph->saddr = niph->daddr;
		niph->daddr = saddr;
		ntcph->source = ntcph->dest;
		ntcph->dest = sport;
	}

	/* sequence: ACK input uses peer ack_seq, otherwise secure seq */
	if (tcph->ack)
		ntcph->seq = tcph->ack_seq;
	else
		ntcph->seq = htonl(secure_tcp_seq(niph->saddr, niph->daddr,
						  ntcph->source, ntcph->dest));

	ntcph->fin = 0;
	ntcph->syn = 0;
	ntcph->rst = 0;
	ntcph->psh = 0;
	ntcph->ack = 0;
	ntcph->urg = 0;
	ntcph->urg_ptr = 0;
	/* vendor stores raw 0x0500 into the __be16 field => wire 0x0005 */
	ntcph->window = (tcph->syn && !tcph->ack) ? htons(0x0005) : 0;

	if (tcph->syn && tcph->ack) {
		/* SYN|ACK input: answer RST, ack_seq 0 */
		ntcph->rst = 1;
		ntcph->ack_seq = 0;
	} else {
		ntcph->ack = 1;
		ntcph->syn = tcph->syn;
		ntcph->ack_seq = htonl(ntohl(tcph->seq) + (tcph->syn ? 1 : 0));
	}

	niph->ttl = 64;
	niph->frag_off = htons(IP_DF);
	niph->id = 0;
	niph->check = 0;

	/* tarpit_send() recomputes the IP/TCP checksums after routing. */
	tarpit_send(nskb, skb);
	return NF_DROP;

drop:
	return NF_DROP;
}

static int tarpit_check(const struct xt_tgchk_param *par)
{
	const struct ipt_entry *e = par->entryinfo;

	if (strcmp(par->table, "filter") != 0)
		return -EINVAL;
	/* official: hook_mask may only contain PRE_ROUTING/FORWARD/POST_ROUTING */
	if (par->hook_mask & ~((1 << NF_INET_PRE_ROUTING) |
			       (1 << NF_INET_FORWARD) |
			       (1 << NF_INET_POST_ROUTING)))
		return -EINVAL;
	if (e->ip.proto != IPPROTO_TCP)
		return -EINVAL;
	if (e->ip.invflags & IPT_INV_PROTO)
		return -EINVAL;
	return 0;
}

static struct xt_target tarpit_tg_reg __read_mostly = {
	.name		= "TARPIT",
	.revision	= 0,
	.family		= NFPROTO_IPV4,
	.target		= tarpit_target,
	.checkentry	= tarpit_check,
	.targetsize	= 0,
	.me		= THIS_MODULE,
};

static int __init tarpit_init(void)
{
	return xt_register_target(&tarpit_tg_reg);
}

static void __exit tarpit_exit(void)
{
	xt_unregister_target(&tarpit_tg_reg);
}

module_init(tarpit_init);
module_exit(tarpit_exit);

MODULE_LICENSE("GPL");
MODULE_AUTHOR("RouterOS vendor module recovered for XG-040G-MD");
MODULE_DESCRIPTION("iptables TARPIT target (recovered from RouterOS 7.26beta7)");
MODULE_ALIAS("ipt_TARPIT");
