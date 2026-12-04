// SPDX-License-Identifier: GPL-2.0
/*
 * nf.c - netfilter hooks and the per-packet NAT/conntrack driver.
 *
 * Reconstructed from RouterOS 7.26beta7 unicl.ko (Linux 5.6.3):
 *	unicl_nf_pre		0x100b04
 *	unicl_nf_pre_nat	0x100a60
 *	unicl_nf_post		0x100750
 *	unicl_nf_arpin		0x100f20
 *	unicl_nf_arpout	0x100560
 *	unicl_device_event	0x100414
 *	register_hooks		0x1014c0
 *	unregister_hooks	0x1014f8
 *	process_ippacket	0x104110
 *	fix_csum_on_ip_change	0x104028
 *	unicl_skb_nf_bridge	0x1003f4	(FUN_001003f4)
 *
 * Hook array recovered from .data+0x000 of the vendor binary:
 *	post    IPV4 / POST_ROUTING / prio INT_MAX
 *	pre     IPV4 / PRE_ROUTING   / prio INT_MIN + 10
 *	pre_nat IPV4 / PRE_ROUTING   / prio -90 (after NAT_DST)
 *	pre_nat IPV4 / LOCAL_OUT     / prio -90
 *	arpin   ARP  / ARP_IN        / prio INT_MIN
 *	arpout  ARP  / ARP_OUT       / prio INT_MAX
 */
#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/netfilter.h>
#include <linux/netfilter_arp.h>
#include <linux/netfilter_bridge.h>
#include <linux/netdevice.h>
#include <linux/if_arp.h>
#include <linux/if_ether.h>
#include <linux/ip.h>
#include <linux/udp.h>
#include <linux/tcp.h>
#include <linux/icmp.h>
#include <net/arp.h>
#include <net/route.h>
#include <linux/inetdevice.h>
#include <net/l3mdev.h>
#include <net/ip.h>
#include "unicl.h"

/* unicl_arphdr - vendor arp header view (all fields network order). */
struct unicl_arphdr {
	__be16	ar_hrd;
	__be16	ar_pro;
	u8	ar_hln;
	u8	ar_pln;
	__be16	ar_op;
	u8	ar_sha[ETH_ALEN];
	__be32	ar_spa;
	u8	ar_tha[ETH_ALEN];
	__be32	ar_tpa;
} __packed;

/* vendor .rodata+0x00: 12 zero bytes used as a fake ethernet header for
 * packets without a mac header (locally generated) */
static const u8 unicl_fake_eth[12];

static struct nf_hook_ops unicl_nf_hooks[6];

static int unicl_device_event(struct notifier_block *nb, unsigned long event,
			      void *ptr);

static struct notifier_block unicl_device_notifier = {
	.notifier_call = unicl_device_event,
};

void register_hooks(void)					/* 0x1014c0 */
{
	nf_register_net_hooks(&init_net, unicl_nf_hooks,
			      ARRAY_SIZE(unicl_nf_hooks));
	register_netdevice_notifier(&unicl_device_notifier);
}

void unregister_hooks(void)					/* 0x1014f8 */
{
	unregister_netdevice_notifier(&unicl_device_notifier);
	nf_unregister_net_hooks(&init_net, unicl_nf_hooks,
				ARRAY_SIZE(unicl_nf_hooks));
}

/*
 * unicl_skb_nf_bridge - bridge netfilter info of the packet
 * (FUN_001003f4).  5.6 kept a struct net_device * at nf_bridge_info+8;
 * 6.18 stores the plain ifindex in ->physinif, so callers use
 * unicl_skb_brifindex().
 */
static struct nf_bridge_info *unicl_skb_nf_bridge(struct sk_buff *skb)
{
#if IS_ENABLED(CONFIG_BRIDGE_NETFILTER)
	return nf_bridge_info_get(skb);
#else
	return NULL;
#endif
}

/*
 * ADAPTED: the vendor read nf_bridge_info->physinif directly.  6.18 hides
 * the member behind nf_bridge_get_physinif() (netfilter_bridge.h), which
 * also carries the NULL check, so that is what this module uses.
 */
int unicl_skb_brifindex(struct sk_buff *skb)
{
#if IS_ENABLED(CONFIG_BRIDGE_NETFILTER)
	return nf_bridge_get_physinif(skb);
#else
	return 0;
#endif
}

/*
 * fix_csum_on_ip_change - incremental checksum fixup after replacing
 * one IPv4 address in a header (0x104028).  l4check optionally fixes
 * a second checksum field with the replacement reversed (ICMP error
 * quotes use it for the outer ICMP checksum).
 */
void fix_csum_on_ip_change(u8 *iph, u32 len, __be32 old_ip,
			   __be32 new_ip, __sum16 *l4check,
			   struct sk_buff *skb)			/* 0x104028 */
{
	int ihl = (iph[0] & 0xf) * 4;

	csum_replace4((__sum16 *)(iph + 10), old_ip, new_ip);

	if (iph[9] == IPPROTO_TCP) {
		if (ihl + 0x12 > len)
			return;
		inet_proto_csum_replace4((__sum16 *)(iph + ihl + 0x10),
					 skb, old_ip, new_ip, 1);
		if (!l4check)
			return;
		inet_proto_csum_replace4(l4check, skb, new_ip, old_ip, 1);
	} else if (iph[9] == IPPROTO_UDP) {
		if (ihl + 8 > len || !*(__sum16 *)(iph + ihl + 6))
			return;
		inet_proto_csum_replace4((__sum16 *)(iph + ihl + 6),
					 skb, old_ip, new_ip, 1);
		if (!l4check)
			return;
		inet_proto_csum_replace4(l4check, skb, new_ip, old_ip, 1);
	}
}

/* Byte-limit accounting shared by the pre/post hooks. */
static void unicl_blimit_check(struct unicl_rule *rule, u64 *counter,
			       u64 limit, u64 other, u64 other_limit)
{
	if (((limit && limit <= *counter) ||
	     (other_limit && other_limit <= *counter + other)) &&
	    !(rule->cfg.flags & UNICL_R_F_BLIMIT_NOTIFIED)) {
		notify_blimit(rule);
		rule->cfg.flags |= UNICL_R_F_BLIMIT_NOTIFIED;
	}
}

/*
 * process_ippacket - rewrite addresses, advance conntrack and run
 * helpers for one packet of a bound client (0x104110).
 * dir 0 = from the client (PRE_ROUTING), 1 = to the client
 * (POST_ROUTING).  Returns 1 normally, 0 to drop, -1 for an invalid
 * TCP header.
 */
unsigned int process_ippacket(struct sk_buff *skb,
			      struct unicl_rule *rule, u32 dir)	/* 0x104110 */
{
	struct unicl_ct_tuple tuple;
	struct unicl_ct *ct;
	struct iphdr *iph;
	struct icmphdr *icmph;
	u8 *p, *l4;
	u32 len = skb->len;

	if (skb_ensure_writable(skb, skb->len))
		return 0;

	p = skb_network_header(skb);
	iph = (struct iphdr *)p;

	if (iph->protocol == IPPROTO_ICMP) {
		u32 ihl = iph->ihl * 4;
		u8 type;

		if (len < ihl + 8) {
			printk("process_icmp: len < sizeof(icmp): %u\n", len);
			return 0;
		}
		icmph = (struct icmphdr *)(p + ihl);
		type = icmph->type;
		if (type < 13) {
			if (type < 11) {
				if (type == ICMP_ECHOREPLY &&
				    icmph->code == 0 &&
				    !icmph->un.echo.id &&
				    !icmph->un.echo.sequence &&
				    iph->tot_len == htons(50) &&
				    !memcmp(icmph + 1, &rule->cfg, 0x16)) {
					/* our own send_icmp_ping came back */
					if (rule->arp_pings >= 0x7ffffffeu)
						return 0;
					rule->arp_pings++;
					if (rule->arp_pings == 3)
						printk("unicl: host %pI4 "
						       "(to_addr %pI4) does not "
						       "answer to arp pings "
						       "=> using icmp\n",
						       &rule->cfg.addr,
						       &rule->cfg.toaddr);
					return 0;
				} else if (type == 3 || type == 4) {
					goto embedded;
				}
			} else {
embedded:
				/* fix the quoted header inside an ICMP error */
				if ((((u8 *)icmph)[8] & 0xf) << 2 <=
				    len - (ihl + 8)) {
					struct iphdr *emb =
						(struct iphdr *)((u8 *)icmph + 8);

					if (dir == 0) {
						if (emb->daddr != rule->cfg.toaddr) {
							fix_csum_on_ip_change(
								(u8 *)emb, len,
								emb->daddr,
								rule->cfg.toaddr,
								&icmph->checksum, skb);
							emb->daddr = rule->cfg.toaddr;
						}
					} else if (dir == 1 &&
						   emb->saddr != rule->cfg.addr) {
						fix_csum_on_ip_change(
							(u8 *)emb, len,
							emb->saddr,
							rule->cfg.addr,
							&icmph->checksum, skb);
						emb->saddr = rule->cfg.addr;
					}
				}
			}
		}
	} else if (iph->protocol == IPPROTO_TCP) {
		l4 = p + iph->ihl * 4;
		if (len < (((struct tcphdr *)l4)->doff + iph->ihl) * 4) {
			if (net_ratelimit())
				printk("process_ippacket: invalid tcp header.\n");
			return -1;
		}
	}

	if (dir == 0 && iph->saddr != rule->cfg.toaddr) {
		fix_csum_on_ip_change(p, len, iph->saddr,
				      rule->cfg.toaddr, NULL, skb);
		iph->saddr = rule->cfg.toaddr;
	}

	if (iph->protocol == IPPROTO_TCP) {
		struct tcphdr *th;
		struct unicl_ftp_module *mod;
		int i;

		l4 = p + iph->ihl * 4;
		th = (struct tcphdr *)l4;
		init_conn_tuple(p, &tuple);
		ct = find_ct_with_lock(&tuple, dir);

		if (dir == 0 && iph->saddr != rule->cfg.addr && th->syn) {
			list_for_each_entry(mod, &unicl_module_list, list) {
				for (i = 0; i < 8 && mod->ports[i]; i++)
					if (th->dest == mod->ports[i]) {
						if (!ct) {
							ct = new_conntrack(&tuple, 0);
							if (ct)
								add_conntrack_with_lock(&ct, rule);
						}
						if (!ct)
							return 1;
						ct->helper = mod;
						goto have_ct;
					}
			}
		}
have_ct:
		if (ct) {
			unsigned int ret;

			if (dir == 1)
				ct->flags |= UNICL_CT_F_SEEN_REPLY;
			ct->last = jiffies;
			if (ct->tuple[0].proto == IPPROTO_TCP) {
				ret = tcp_packet(p, len, &ct, dir);
				if (ret == -1) {
					if (ct)
						unlock_ct(ct);
					return 0;
				}
				if (ct && ct->helper) {
					u32 mask = 0;

					for (i = 0; i < 8 && ct->helper->ports[i]; i++) {
						if (th->source == ct->helper->ports[i])
							mask |= 2;
						if (th->dest == ct->helper->ports[i])
							mask |= 1;
					}
					if (!mask) {
						printk("process_helper BUG: helper "
						       "without matching ports!\n");
						ct->helper = NULL;
					} else {
						ret = ct->helper->translate(skb, ct,
									    rule, dir, mask);
						if (!ret) {
							if (ct)
								unlock_ct(ct);
							return 0;
						}
					}
				}
			}
			if (ct)
				unlock_ct(ct);
		}
	}

	if (dir == 1 && iph->daddr != rule->cfg.addr) {
		fix_csum_on_ip_change(p, len, iph->daddr,
				      rule->cfg.addr, NULL, skb);
		iph->daddr = rule->cfg.addr;
	}
	return 1;
}

/*
 * unicl_nf_pre - hotspot gate (0x100b04).  Traffic from bound clients
 * is NATted, classified and counted; unknown sources are queued to
 * userspace and stolen; bound-but-unauthorized clients are dropped.
 */
static unsigned int unicl_nf_pre(void *priv, struct sk_buff *skb,
				  const struct nf_hook_state *state)
{
	struct unicl_iface *iface;
	struct unicl_rule *rule;
	struct iphdr *iph;
	const u8 *eth, *mac = unicl_fake_eth + 6;
	struct unicl_ct_tuple desc = {};

	if (skb->pkt_type == PACKET_LOOPBACK)
		return NF_ACCEPT;

	iph = (struct iphdr *)skb_network_header(skb);
	if (!iph->saddr)
		return NF_ACCEPT;
	if (!state->in)
		return NF_ACCEPT;

	iface = find_iface_ifindex_rlock(state->in->ifindex);
	if (!iface)
		return NF_ACCEPT;

	if (skb_mac_header_was_set(skb)) {
		eth = skb_mac_header(skb);
		mac = eth + ETH_ALEN;
	} else {
		eth = unicl_fake_eth;
	}

	rule = find_src_entry(iface, mac, iph->saddr);
	if (rule) {
		if (rule->last_seen == 0xdead && !rule->cfg.toaddr)
			rule = NULL;
		else {
			rule->stats.rx_last = jiffies;
			rule->last_seen = jiffies;
		}
	}

	if (iph->protocol == IPPROTO_UDP) {
		struct udphdr *uh = (void *)((u8 *)iph + iph->ihl * 4);

		if (skb->len < iph->ihl * 4 + sizeof(*uh)) {
			if (net_ratelimit())
				printk("unicl_nf_pre: invalid udp header.\n");
			goto drop_unlock;
		}
		if (uh->dest == htons(67) &&
		    (iph->daddr == htonl(0xffffffff) ||
		     inet_addr_type(&init_net, iph->daddr) == RTN_LOCAL))
			goto accept_unlock;	/* DHCP passes untouched */
	}

	if (rule && rule->cfg.toaddr) {
		int brif = unicl_skb_brifindex(skb);
		u16 vid = skb_vlan_tag_get_id(skb);

		/* bridge-device and vlan tracking (notify_brdev) */
		if (brif && brif != rule->cfg.ifindex) {
			rule->cfg.ifindex = brif;
			notify_brdev(rule);
		}
		if (vid != rule->cfg.vlan &&
		    (vid || skb->pkt_type == PACKET_BROADCAST)) {
			rule->cfg.vlan = vid;
			notify_brdev(rule);
		}

		if (!process_ippacket(skb, rule, 0))
			goto drop_unlock;

		/* fastpath classification marks (bits 29..31) */
		{
			u32 mark = 3;		/* NAT-eligible */
			bool count = true;

			if ((rule->cfg.flags & 0x0101) != 0x0001)
				mark = 1;	/* plain client */
			if (iph->protocol == IPPROTO_TCP) {
				struct tcphdr *th =
					(void *)((u8 *)iph + iph->ihl * 4);

				if ((rule->cfg.flags & UNICL_R_F_REDIRECT) &&
				    th->dest == htons(80))
					mark |= 0x10;
				else if (rule->cfg.redir_addr &&
					 iph->daddr == rule->cfg.redir_addr &&
					 th->dest == rule->cfg.redir_port)
					mark |= 0x10;
				if (iph->daddr == iface->cfg.hs_addr1 ||
				    iph->daddr == iface->cfg.hs_addr2 ||
				    iph->daddr == unicl_iface_ipv4(iface))
					mark |= 4;	/* to hotspot itself */

				/* port 80/443 of marked flows are free */
				if ((mark & 1) &&
				    (th->dest == htons(80) ||
				     th->dest == htons(443)))
					count = false;
			}
			skb->mark = (skb->mark & 0x7ffffffu) | mark << 29;

			if (count) {
				rule->stats.rx_bytes += skb->len;
				unicl_blimit_check(rule, &rule->stats.rx_bytes,
						   rule->cfg.rx_limit,
						   rule->stats.tx_bytes,
						   rule->cfg.total_limit);
				rule->stats.rx_pkts++;
			}
		}
		goto accept_unlock;
	}

	/* no rule (or not authorized): broadcast dst is dropped, others
	 * are stolen and queued for the daemon */
	if (eth[0] & 1)
		goto drop_unlock;

	desc.daddr = iph->daddr;
	desc.proto = iph->protocol;
	{
		u8 *l4 = (u8 *)iph + iph->ihl * 4;

		if (iph->protocol == IPPROTO_TCP ||
		    iph->protocol == IPPROTO_UDP) {
			if (skb->len >= iph->ihl * 4 + 8) {
				desc.sport = *(__be16 *)l4;
				desc.dport = *(__be16 *)(l4 + 2);
			}
		} else if (iph->protocol == IPPROTO_ICMP &&
			   skb->len >= iph->ihl * 4 + 8) {
			desc.sport = htons(l4[0]);	/* type */
			desc.dport = htons(l4[1]);	/* code */
		}
	}

	if (request_ip(iface, mac, iph->saddr, skb,
		       unicl_skb_nf_bridge(skb), &desc))
		goto stolen_unlock;
	goto drop_unlock;

accept_unlock:
	read_unlock_bh(&unicl_iftable_lock);
	return NF_ACCEPT;
drop_unlock:
	read_unlock_bh(&unicl_iftable_lock);
	return NF_DROP;
stolen_unlock:
	read_unlock_bh(&unicl_iftable_lock);
	return NF_STOLEN;
}

/*
 * unicl_nf_pre_nat - classify known destinations for the fastpath
 * (0x100a60), PRE_ROUTING and LOCAL_OUT after NAT.
 */
static unsigned int unicl_nf_pre_nat(void *priv, struct sk_buff *skb,
				     const struct nf_hook_state *state)
{
	struct iphdr *iph;
	struct unicl_rule *rule;
	u32 mark;

	if (skb->mark >= 0x8000000u)
		return NF_ACCEPT;
	if (skb->pkt_type == PACKET_LOOPBACK)
		return NF_ACCEPT;

	read_lock_bh(&unicl_iftable_lock);
	iph = (struct iphdr *)skb_network_header(skb);
	rule = find_dst_entry(iph->daddr);
	if (rule) {
		mark = 0;
		if (!(rule->cfg.flags & UNICL_R_F_NO_MARK)) {
			mark = 8;
			if ((rule->cfg.flags & 0x0101) == 0x0001)
				mark = 10;	/* NAT handled by unicl */
		}
		skb->mark = (skb->mark & 0x7ffffffu) | mark << 29;
	}
	read_unlock_bh(&unicl_iftable_lock);
	return NF_ACCEPT;
}

/*
 * unicl_nf_post - towards a hotspot interface (0x100750): NAT back to
 * the client address, count egress bytes, probe unknown targets.
 */
static unsigned int unicl_nf_post(void *priv, struct sk_buff *skb,
				  const struct nf_hook_state *state)
{
	struct unicl_iface *iface;
	struct unicl_rule *rule;
	struct iphdr *iph;

	iph = (struct iphdr *)skb_network_header(skb);
	if (iph->daddr == htonl(0xffffffff))
		return NF_ACCEPT;
	if ((ntohl(iph->daddr) & 0xf0000000) == 0xe0000000)
		return NF_ACCEPT;
	if (!state->out)
		return NF_ACCEPT;

	iface = find_iface_ifindex_rlock(state->out->ifindex);
	if (!iface)
		return NF_ACCEPT;

	if (iph->protocol == IPPROTO_UDP) {
		struct udphdr *uh = (void *)((u8 *)iph + iph->ihl * 4);

		if (skb->len < iph->ihl * 4 + sizeof(*uh)) {
			if (net_ratelimit())
				printk("unicl_nf_post: invalid udp header.\n");
			goto drop_unlock;
		}
		if (uh->source == htons(67) &&
		    inet_addr_type(&init_net, iph->daddr) == RTN_LOCAL) {
			/* DHCP replies become broadcasts */
			__be32 old = iph->daddr;

			iph->daddr = htonl(0xffffffff);
			fix_csum_on_ip_change((u8 *)iph, skb->len, old,
					      iph->daddr, NULL, skb);
			goto accept_unlock;
		}
	}

	rule = find_dst_entry(iph->daddr);
	if (!rule) {
		bool arp_enabled = iface->cfg.flags & UNICL_IF_F_ARP;
		struct net_device *dev = iface->dev;

		read_unlock_bh(&unicl_iftable_lock);

		/* probe an unknown target, rate limited per peer */
		if (refcount_read(&skb->users) < 2)
			return NF_ACCEPT;
		if (!unicl_xrlim_allow(iph->daddr,
				       l3mdev_master_ifindex_rcu(dev)))
			return NF_ACCEPT;
		if (arp_enabled && dev)
			arp_send(ARPOP_REQUEST, ETH_P_ARP, iph->daddr, dev,
				 unicl_iface_ipv4(iface), NULL,
				 dev->dev_addr, NULL);
		return NF_DROP;
	}

	if (!process_ippacket(skb, rule, 1))
		goto drop_unlock;

	iph = (struct iphdr *)skb_network_header(skb);
	if (iph->protocol == IPPROTO_TCP) {
		struct tcphdr *th = (void *)((u8 *)iph + iph->ihl * 4);
		__be16 dport = th->dest;

		if ((dport == htons(80) || dport == htons(443)) &&
		    (iph->saddr == iface->cfg.hs_addr1 ||
		     iph->saddr == iface->cfg.hs_addr2 ||
		     iph->saddr == unicl_iface_ipv4(iface)))
			goto accept_unlock;	/* our own proxy traffic */
	}

	rule->stats.tx_bytes += skb->len;
	unicl_blimit_check(rule, &rule->stats.tx_bytes, rule->cfg.tx_limit,
			  rule->stats.rx_bytes, rule->cfg.total_limit);
	rule->stats.tx_pkts++;

accept_unlock:
	read_unlock_bh(&unicl_iftable_lock);
	return NF_ACCEPT;
drop_unlock:
	read_unlock_bh(&unicl_iftable_lock);
	return NF_DROP;
}

/*
 * unicl_nf_arpin - ARP towards a hotspot interface (0x100f20).
 * Answers requests for bound clients (proxy ARP with our own mac),
 * refreshes liveness on replies, and converts the custom op-0xff
 * probes from unicl_nf_arpout into replies for the local stack.
 * Unknown ops fall through to the request path, exactly like the
 * vendor code.
 */
static unsigned int unicl_nf_arpin(void *priv, struct sk_buff *skb,
				   const struct nf_hook_state *state)
{
	struct net_device *dev = skb->dev;
	struct unicl_iface *iface;
	struct unicl_arphdr *arp;
	u32 iface_flags;
	__be32 spa, tip;

	if (skb->protocol != htons(ETH_P_ARP)) {
		printk("unicl_nf_arpin: invalid ethernet protocol: 0x%02x\n",
		       ntohs(skb->protocol));
		return NF_ACCEPT;
	}
	if (skb->pkt_type == PACKET_LOOPBACK)
		return NF_ACCEPT;
	if (!dev)
		return NF_ACCEPT;

	iface = find_iface_ifindex_rlock(dev->ifindex);
	if (!iface)
		return NF_ACCEPT;
	iface_flags = iface->cfg.flags;
	read_unlock_bh(&unicl_iftable_lock);

	if (dev->type != ARPHRD_ETHER) {
		printk("unicl_nf_arpin: not an ethernet device type: 0x%02x\n",
		       dev->type);
		return NF_ACCEPT;
	}

	arp = (struct unicl_arphdr *)skb_network_header(skb);
	if (arp->ar_hrd != htons(ARPHRD_ETHER)) {
		printk("unicl_nf_arpin: invalid arp hwd type: 0x%02x\n",
		       ntohs(arp->ar_hrd));
		return NF_ACCEPT;
	}
	if (arp->ar_pro != htons(ETH_P_IP)) {
		printk("unicl_nf_arpin: invalid arp protocol type: 0x%02x\n",
		       ntohs(arp->ar_pro));
		return NF_ACCEPT;
	}
	if (arp->ar_hln != ETH_ALEN) {
		printk("unicl_nf_arpin: invalid arp hwd addr length: 0x%02x\n",
		       arp->ar_hln);
		return NF_ACCEPT;
	}
	if (arp->ar_pln != 4) {
		printk("unicl_nf_arpin: invalid arp proto addr length: 0x%02x\n",
		       arp->ar_pln);
		return NF_ACCEPT;
	}

	spa = arp->ar_spa;
	tip = arp->ar_tpa;

	if (arp->ar_op == htons(0xff)) {
		/* unicl probe: become a reply for the local stack */
		arp->ar_op = htons(ARPOP_REPLY);
		return NF_ACCEPT;
	}

	if (arp->ar_op == htons(ARPOP_REPLY) &&
	    skb_mac_header_was_set(skb)) {
		const u8 *eth = skb_mac_header(skb);

		if (!memcmp(arp->ar_tha, dev->dev_addr, ETH_ALEN) &&
		    !memcmp(eth + ETH_ALEN, arp->ar_sha, ETH_ALEN) &&
		    !memcmp(eth, arp->ar_tha, ETH_ALEN)) {
			iface = find_iface_ifindex_rlock(dev->ifindex);
			if (iface) {
				struct unicl_rule *rule =
					find_src_entry(iface, arp->ar_sha, spa);

				if (!rule) {
					struct unicl_ct_tuple desc = {};

					desc.daddr = tip;
					desc.proto = 0xfd; /* ARP-discovered */
					request_ip(iface, arp->ar_sha, spa,
						   NULL, NULL, &desc);
				} else {
					rule->stats.rx_last = jiffies;
					rule->last_seen = jiffies;
					rule->arp_pings = 0xffffffffu;
				}
				read_unlock_bh(&unicl_iftable_lock);
			}
			return (iface_flags & UNICL_IF_F_ARP) ? NF_DROP
							      : NF_ACCEPT;
		}
		return NF_ACCEPT;
	}

	/* request path (also reached for unknown ops, as in the vendor) */
	if (!(iface_flags & UNICL_IF_F_ARP))
		return NF_ACCEPT;
	if (!spa || tip == spa)
		return NF_DROP;

	if ((ntohl(tip) & 0xff000000) == 0x7f000000 ||
	    (ntohl(tip) & 0xf0000000) == 0xe0000000 || !tip) {
		if (net_ratelimit())
			printk("unicl_nf_arpin: invalid IP requested: %pI4\n",
			       &tip);
		return NF_DROP;
	}

	read_lock_bh(&unicl_iftable_lock);
	{
		struct unicl_rule *r1 = find_dst_entry(tip);
		struct unicl_rule *r2;

		if (r1 && r1->iface->cfg.ifindex == dev->ifindex &&
		    r1->cfg.addr == tip &&
		    (r1->cfg.flags & UNICL_R_F_NO_MARK)) {
			r2 = find_dst_entry(spa);
			if (r2 && r2->iface->cfg.ifindex == dev->ifindex &&
			    r2->cfg.addr == spa &&
			    (r2->cfg.flags & UNICL_R_F_NO_MARK)) {
				read_unlock_bh(&unicl_iftable_lock);
				return NF_DROP;	/* 1:1 rules: stack handles */
			}
		}
	}
	read_unlock_bh(&unicl_iftable_lock);

	/* refresh the requesting client's liveness */
	iface = find_iface_ifindex_rlock(dev->ifindex);
	if (iface) {
		struct unicl_rule *rule = find_src_entry(iface, arp->ar_sha, spa);

		if (rule) {
			rule->stats.rx_last = jiffies;
			rule->last_seen = jiffies;
		}
		read_unlock_bh(&unicl_iftable_lock);
	}

	arp_send(ARPOP_REPLY, ETH_P_ARP, tip, dev, spa, arp->ar_sha,
		 dev->dev_addr, arp->ar_sha);
	return NF_DROP;
}

/*
 * unicl_nf_arpout - ARP leaving a hotspot interface (0x100560):
 * when the stack asks for a bound client's address, answer it
 * ourselves by looping an op-0xff probe back through netif_rx();
 * unicl_nf_arpin converts it into a reply.
 */
static unsigned int unicl_nf_arpout(void *priv, struct sk_buff *skb,
				    const struct nf_hook_state *state)
{
	struct net_device *dev = skb->dev;
	struct unicl_iface *iface;
	struct unicl_arphdr *arp;
	struct unicl_rule *rule;
	struct sk_buff *nskb;
	__be32 spa, tip;

	if (skb->protocol != htons(ETH_P_ARP)) {
		printk("unicl_nf_arpout: invalid ethernet protocol: 0x%02x\n",
		       ntohs(skb->protocol));
		return NF_ACCEPT;
	}
	if (skb->pkt_type == PACKET_LOOPBACK)
		return NF_ACCEPT;
	if (!dev)
		return NF_ACCEPT;

	if (dev->type != ARPHRD_ETHER) {
		printk("unicl_nf_arpout: not an ethernet device type: 0x%02x\n",
		       dev->type);
		return NF_ACCEPT;
	}

	arp = (struct unicl_arphdr *)skb_network_header(skb);
	if (arp->ar_hrd != htons(ARPHRD_ETHER)) {
		printk("unicl_nf_arpout: invalid arp hwd type: 0x%02x\n",
		       ntohs(arp->ar_hrd));
		return NF_ACCEPT;
	}
	if (arp->ar_pro != htons(ETH_P_IP)) {
		printk("unicl_nf_arpout: invalid arp protocol type: 0x%02x\n",
		       ntohs(arp->ar_pro));
		return NF_ACCEPT;
	}
	if (arp->ar_hln != ETH_ALEN) {
		printk("unicl_nf_arpout: invalid arp hwd addr length: 0x%02x\n",
		       arp->ar_hln);
		return NF_ACCEPT;
	}
	if (arp->ar_pln != 4) {
		printk("unicl_nf_arpout: invalid arp proto addr length: 0x%02x\n",
		       arp->ar_pln);
		return NF_ACCEPT;
	}
	if (arp->ar_op != htons(ARPOP_REQUEST))
		return NF_ACCEPT;

	spa = arp->ar_spa;
	tip = arp->ar_tpa;

	iface = find_iface_ifindex_rlock(dev->ifindex);
	if (!iface)
		return NF_ACCEPT;
	rule = find_src_entry(iface, NULL, tip);
	read_unlock_bh(&unicl_iftable_lock);
	if (!rule)
		return NF_ACCEPT;		/* not one of ours */

	if (!spa || tip == spa)
		return NF_ACCEPT;

	if ((ntohl(tip) & 0xff000000) == 0x7f000000 ||
	    (ntohl(tip) & 0xf0000000) == 0xe0000000 || !tip) {
		if (net_ratelimit())
			printk("unicl_nf_arpout: invalid IP requested: %pI4\n",
			       &tip);
	} else {
		nskb = arp_create(0xff, ETH_P_ARP, spa, dev, tip, NULL,
				  rule->cfg.mac, dev->dev_addr);
		if (!nskb) {
			printk("unicl_nf_arpout: arp_create() failed\n");
		} else {
			nskb->protocol = eth_type_trans(nskb, dev);
			netif_rx(nskb);
		}
	}
	return NF_DROP;
}

/*
 * unicl_device_event - drop the netdevice reference when an interface
 * goes away (0x100414).  Vendor checks event == 6 (NETDEV_UNREGISTER).
 */
static int unicl_device_event(struct notifier_block *nb, unsigned long event,
			      void *ptr)					/* 0x100414 */
{
	struct net_device *dev = netdev_notifier_info_to_dev(ptr);
	struct unicl_iface *iface;

	if (event != NETDEV_UNREGISTER)
		return NOTIFY_DONE;

	iface = find_iface_ifindex_wlock(dev->ifindex);
	if (!iface)
		return NOTIFY_DONE;

	if (iface->dev) {
		dev_put(iface->dev);
		iface->dev = NULL;
		printk("6unicl: removing netdevice for iface %u\n",
		       iface->cfg.srvid);
	}
	remove_iprequests(iface->cfg.srvid);
	iftable_write_unlock();
	return NOTIFY_DONE;
}

/*
 * ADAPTED: the vendor kept nf_hook_ops[6] fully initialized in .data; the
 * reconstruction fills the same table at module init instead, so the
 * priorities and hook functions are documented in one place.
 */
int __init unicl_nf_init_ops(void)
{
	unicl_nf_hooks[0].hook = unicl_nf_post;
	unicl_nf_hooks[0].pf = NFPROTO_IPV4;
	unicl_nf_hooks[0].hooknum = NF_INET_POST_ROUTING;
	unicl_nf_hooks[0].priority = INT_MAX;

	unicl_nf_hooks[1].hook = unicl_nf_pre;
	unicl_nf_hooks[1].pf = NFPROTO_IPV4;
	unicl_nf_hooks[1].hooknum = NF_INET_PRE_ROUTING;
	unicl_nf_hooks[1].priority = INT_MIN + 10;

	unicl_nf_hooks[2].hook = unicl_nf_pre_nat;
	unicl_nf_hooks[2].pf = NFPROTO_IPV4;
	unicl_nf_hooks[2].hooknum = NF_INET_PRE_ROUTING;
	unicl_nf_hooks[2].priority = -90;

	unicl_nf_hooks[3].hook = unicl_nf_pre_nat;
	unicl_nf_hooks[3].pf = NFPROTO_IPV4;
	unicl_nf_hooks[3].hooknum = NF_INET_LOCAL_OUT;
	unicl_nf_hooks[3].priority = -90;

	unicl_nf_hooks[4].hook = unicl_nf_arpin;
	unicl_nf_hooks[4].pf = NFPROTO_ARP;
	unicl_nf_hooks[4].hooknum = NF_ARP_IN;
	unicl_nf_hooks[4].priority = INT_MIN;

	unicl_nf_hooks[5].hook = unicl_nf_arpout;
	unicl_nf_hooks[5].pf = NFPROTO_ARP;
	unicl_nf_hooks[5].hooknum = NF_ARP_OUT;
	unicl_nf_hooks[5].priority = INT_MAX;

	return 0;
}
