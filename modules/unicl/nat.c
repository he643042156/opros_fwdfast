// SPDX-License-Identifier: GPL-2.0
/*
 * nat.c - address rules ("nat entries") for the hotspot listener.
 *
 * Reconstructed from RouterOS 7.26beta7 unicl.ko (Linux 5.6.3):
 *	find_src_entry		0x101fd0
 *	find_dst_entry		0x102070
 *	new_nat_entry		0x1020d8
 *	remove_nat_entry	0x1022e8
 *	cleanup_dead_list	0x102360
 *	rule_idle_expired	0x1023c8	(FUN_001023c8)
 *	rule_ping_expired	0x102408	(FUN_00102408)
 *	set_nat_cfg		0x1025e8
 *	rule_move_dead		0x101880	(FUN_00101880)
 *	nat_entry_timeout	0x1018d8	(timer callback)
 *	nat_entry_pingto	0x101a78	(timer callback)
 *	rule_timeout_refresh	0x101648	(FUN_00101648)
 *	rule_ping_check		0x101914	(FUN_00101914)
 *	send_arp_ping		0x101470
 *	send_icmp_ping		0x1012b0
 *	queue_xmit		0x1009f0	(FUN_001009f0)
 *	skb_xmit_work		0x1003d8
 *	unicl_iface_ipv4	0x1003ac	(FUN_001003ac)
 * The nat_lock spinlock wrappers (FUN_00101840, 0x104e28/44/5c style
 * copies) collapse into spin_lock_bh()/spin_unlock_bh() on unicl_nat_lock.
 */
#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/slab.h>
#include <linux/timer.h>
#include <linux/workqueue.h>
#include <linux/if_arp.h>
#include <linux/if_ether.h>
#include <linux/ip.h>
#include <linux/icmp.h>
#include <net/arp.h>
#include <net/ip.h>
#include <linux/inetdevice.h>
#include "unicl.h"

static DEFINE_SPINLOCK(unicl_nat_lock);		/* .bss DAT_00105acc */
/* unicl_dead_rules is defined once in main.c (.data+0x108, 0x105620) */

void nat_lock_bh(void)					/* FUN_00101840 */
{
	spin_lock_bh(&unicl_nat_lock);
}

void nat_unlock_bh(void)				/* FUN_00101628 */
{
	spin_unlock_bh(&unicl_nat_lock);
}

/*
 * skb_xmit_work - transmit one skb from process context (0x1003d8).
 * The vendor allocated the work item from the same kmalloc cache as
 * its other small objects; we allocate a dedicated one.
 */
struct unicl_skb_work {
	struct work_struct work;
	struct sk_buff *skb;
};

static void skb_xmit_work(struct work_struct *work)	/* 0x1003d8 */
{
	struct unicl_skb_work *w =
		container_of(work, struct unicl_skb_work, work);

	dev_queue_xmit(w->skb);
	kfree(w);
}

/* queue_xmit - hand an skb to the unbound workqueue (FUN_001009f0). */
void queue_xmit(struct sk_buff *skb)			/* 0x1009f0 */
{
	struct unicl_skb_work *w;

	w = kmalloc(sizeof(*w), GFP_ATOMIC);
	if (!w) {
		kfree_skb(skb);
		return;
	}
	INIT_WORK(&w->work, skb_xmit_work);
	w->skb = skb;
	queue_work_on(WORK_CPU_UNBOUND, system_unbound_wq, &w->work);
}

/*
 * unicl_iface_ipv4 - first configured address of the hotspot interface
 * (cfg.hs_addr1), falling back to the net_device's primary IPv4 address
 * (FUN_001003ac; the vendor walked dev->ip_ptr->ifa_list directly).
 */
__be32 unicl_iface_ipv4(const struct unicl_iface *iface)	/* 0x1003ac */
{
	__be32 addr = iface->cfg.hs_addr1;

	if (!addr && iface->dev) {
		struct in_device *in_dev;

		rcu_read_lock();
		in_dev = __in_dev_get_rcu(iface->dev);
		if (in_dev && in_dev->ifa_list)
			addr = in_dev->ifa_list->ifa_local;
		rcu_read_unlock();
	}
	return addr;
}

/* find_src_entry - rule by (client addr[, mac]) (0x101fd0). */
struct unicl_rule *find_src_entry(struct unicl_iface *iface,
				  const u8 *mac, __be32 addr)
{
	struct unicl_rule *rule;

	if (!iface) {
		printk("unicl ASSERT find_src_entry: iface == 0\n");
		return NULL;
	}

	list_for_each_entry(rule, &iface->src_hash[unicl_src_hash(addr)],
			    src_hash) {
		if (rule->cfg.addr != addr)
			continue;
		if (!mac || !memcmp(rule->cfg.mac, mac, ETH_ALEN))
			return rule;
	}
	return NULL;
}

/* find_dst_entry - rule by public/NAT address (0x102070). */
struct unicl_rule *find_dst_entry(__be32 addr)		/* 0x102070 */
{
	struct unicl_rule *rule;

	if (!unicl_dst_table)
		return NULL;

	list_for_each_entry(rule, &unicl_dst_table[unicl_dst_hash(addr)],
			    dst_hash)
		if (rule->cfg.toaddr == addr)
			return rule;
	return NULL;
}

/*
 * find_rule_cfg - ioctl helper: rule by toaddr when the request carries
 * one, otherwise by (srvid, addr, mac) (FUN_00102bd8).
 */
struct unicl_rule *find_rule_cfg(const struct unicl_rule_cfg *cfg,
				  int use_toaddr)		/* 0x102bd8 */
{
	struct unicl_iface *iface;

	if (use_toaddr && cfg->toaddr)
		return find_dst_entry(cfg->toaddr);

	iface = find_iface_srvid(cfg->srvid);
	if (!iface)
		return NULL;
	return find_src_entry(iface, cfg->mac, cfg->addr);
}

/* Timeout/backoff helper shared by the timeout timer (FUN_00101648). */
int rule_timeout_refresh(struct unicl_rule *rule)	/* 0x101648 */
{
	u32 tmo = rule->cfg.idle_timeout;
	unsigned long expires, delta;

	if (!tmo)
		tmo = rule->iface->cfg.idle_timeout;
	if (tmo - 1 >= 0xfffffffeu)	/* 0 or ~0: no idle timeout */
		return 1;

	expires = rule->last_seen + (unsigned long)tmo * 100;
	delta = expires - jiffies;
	if ((long)delta > 0) {
		if (delta > 0xfff)
			expires -= delta >> 3;
		mod_timer(&rule->timeout_timer, expires);
		return 1;
	}
	return 0;
}

/*
 * rule_ping_check - ping watchdog state machine (FUN_00101914).
 * Returns 0 when the ping deadline fully expired (caller notifies the
 * daemon), 1 while the entry is still considered alive.
 */
int rule_ping_check(struct unicl_rule *rule)		/* 0x101914 */
{
	u32 tmo = rule->cfg.ping_timeout;
	unsigned long deadline, grace, remaining, next;

	if (!rule->cfg.toaddr)
		return 1;
	if (!tmo)
		tmo = rule->iface->cfg.ping_timeout;
	if (tmo - 1 >= 0xfffffffeu)
		return 1;

	deadline = (unsigned long)tmo * 100;
	if (deadline < 0x17701)
		grace = deadline > 12000 ? 6000 : deadline >> 1;
	else
		grace = deadline >> 4;

	if ((long)(jiffies - (rule->ping_last + grace)) < 0) {
		mod_timer(&rule->ping_timer, rule->ping_last + grace);
		return 1;
	}

	deadline = rule->ping_last + (unsigned long)tmo * 100;
	if ((long)(jiffies - deadline) >= 0)
		return 0;			/* fully expired */

	remaining = deadline - jiffies;
	if (remaining < 0x17701) {
		if (remaining < 0x5dd)
			next = 0;
		else if (remaining < 0x2ee1)
			next = (remaining >> 1) - 0x2ee;
		else
			next = 6000;
	} else {
		next = remaining >> 4;
	}
	next += ((jiffies ^ (rule->last_seen >> 6)) + rule->cfg.addr) % 0x93 +
		0x5a;
	if (next >= (unsigned long)tmo * 100)
		next = (unsigned long)tmo * 100 - 1;

	mod_timer(&rule->ping_timer, jiffies + next);
	if ((s32)rule->arp_pings > 2 ||
	    (send_arp_ping(rule), (s32)rule->arp_pings >= 0))
		send_icmp_ping(rule);
	return 1;
}

/* nat_entry_timeout - idle timer callback (0x1018d8). */
static void nat_entry_timeout(struct timer_list *t)	/* 0x1018d8 */
{
	struct unicl_rule *rule = container_of(t, struct unicl_rule,
						 timeout_timer);

	if (rule_timeout_refresh(rule))
		return;
	if (!rule->cfg.toaddr)
		rule_move_dead(rule);
	else
		notify_timeout(rule);
}

/* nat_entry_pingto - ping watchdog timer callback (0x101a78). */
static void nat_entry_pingto(struct timer_list *t)	/* 0x101a78 */
{
	struct unicl_rule *rule = container_of(t, struct unicl_rule,
						 ping_timer);

	if (rule_ping_check(rule))
		return;
	if (!rule->cfg.toaddr)
		rule_move_dead(rule);
	else
		notify_pingto(rule);
}

/*
 * new_nat_entry - UNICL_IOCTL_NEW_RULE (0x406c750b), vendor 0x1020d8.
 * Returns 0, -ENOENT (unknown iface), -EEXIST or -ENOMEM.
 */
int new_nat_entry(const struct unicl_rule_cfg *cfg)	/* 0x1020d8 */
{
	struct unicl_iface *iface;
	struct unicl_rule *rule;

	iface = find_iface_srvid(cfg->srvid);
	if (!iface) {
		printk("6unicl: new_nat_entry failed: unknown iface %u\n",
		       cfg->srvid);
		return -ENOENT;
	}

	if (find_src_entry(iface, cfg->mac, cfg->addr)) {
		printk("unicl: new_nat_entry failed: <mac,addr> already used\n");
		return -EEXIST;
	}

	if (cfg->toaddr && find_dst_entry(cfg->toaddr)) {
		printk("unicl: %s failed: toaddr %pI4 already used\n",
		       "new_nat_entry", &cfg->toaddr);
		return -EEXIST;
	}

	rule = kzalloc(sizeof(*rule), GFP_KERNEL);
	if (!rule) {
		printk("unicl: new_nat_entry failed: out of memory\n");
		return -ENOMEM;
	}

	rule->iface = iface;
	rule->cfg = *cfg;			/* 0x44 bytes */

	rule->stats.rx_last = jiffies;
	rule->stats.ping_grace = jiffies;
	rule->last_seen = jiffies;
	rule->ping_last = jiffies;
	rule->arp_pings = 0;

	INIT_LIST_HEAD(&rule->notify);
	list_add(&rule->rules, &iface->rules);

	if (!cfg->toaddr) {
		INIT_LIST_HEAD(&rule->dst_hash);
	} else {
		list_add(&rule->dst_hash,
			 &unicl_dst_table[unicl_dst_hash(cfg->toaddr)]);
	}
	list_add(&rule->src_hash,
		 &iface->src_hash[unicl_src_hash(cfg->addr)]);
	INIT_LIST_HEAD(&rule->ct_list);

	timer_setup(&rule->timeout_timer, nat_entry_timeout, 0);
	timer_setup(&rule->ping_timer, nat_entry_pingto, 0);

	rule_timeout_refresh(rule);
	rule_ping_check(rule);
	return 0;
}

/*
 * set_nat_cfg - UNICL_IOCTL_SET_RULE (0xc06c750d), vendor 0x1025e8.
 * The daemon refreshes an existing binding.
 */
int set_nat_cfg(struct unicl_rule *rule,
		const struct unicl_rule_cfg *cfg)	/* 0x1025e8 */
{
	__be32 old_toaddr = rule->cfg.toaddr;
	u32 old_idle = rule->cfg.idle_timeout;
	u32 old_ping = rule->cfg.ping_timeout;

	if (cfg->toaddr != old_toaddr) {
		if (cfg->toaddr && find_dst_entry(cfg->toaddr)) {
			printk("unicl: %s failed: toaddr %pI4 already used\n",
			       "set_nat_cfg", &cfg->toaddr);
			return -EEXIST;
		}
		if (!cfg->toaddr) {
			list_del_init(&rule->dst_hash);
			clean_ct_list(&rule->ct_list);
		} else {
			list_move(&rule->dst_hash,
				  &unicl_dst_table[unicl_dst_hash(cfg->toaddr)]);
			modify_ct_list(&rule->ct_list, cfg->toaddr);
		}
		/* COMPAT: not exported by 6.18.60 */
		unicl_nf_conntrack_change_ip(old_toaddr, cfg->toaddr);
	}

	/*
	 * COMPAT: the vendor copied the tail of the 0x44-byte configuration
	 * (idle_timeout .. redir_port) in one memcpy.  FORTIFY rejects that
	 * through a typed member pointer, so the same byte range is copied
	 * through char pointers; the destination still runs past
	 * rule->cfg.idle_timeout into the following fields, which is exactly
	 * the intended layout.
	 */
	memcpy((char *)&rule->cfg + offsetof(struct unicl_rule_cfg, idle_timeout),
	       (const char *)&cfg->idle_timeout,
	       offsetofend(struct unicl_rule_cfg, redir_port) -
	       offsetof(struct unicl_rule_cfg, idle_timeout));

	if (rule->cfg.idle_timeout != old_idle ||
	    rule->cfg.ping_timeout != old_ping) {
		notify_del(rule);
		if (rule->cfg.idle_timeout != old_idle)
			rule_idle_expired(rule);
		if (rule->cfg.ping_timeout != old_ping) {
			rule->stats.rx_last = jiffies;
			rule->ping_last = jiffies;
			rule_ping_expired(rule);
		}
	}
	return 0;
}

/* rule_move_dead - park a rule on the dead list (FUN_00101880). */
void rule_move_dead(struct unicl_rule *rule)		/* 0x101880 */
{
	spin_lock_bh(&unicl_nat_lock);
	rule->last_seen = 0xdead;		/* "not found" marker */
	list_move_tail(&rule->dst_hash, &unicl_dead_rules);
	spin_unlock_bh(&unicl_nat_lock);
}

/* remove_nat_entry - unlink and free one rule (0x1022e8). */
void remove_nat_entry(struct unicl_rule *rule)		/* 0x1022e8 */
{
	if (!rule) {
		printk("unicl: ASSERT remove_nat_entry: entry == 0\n");
		return;
	}
	timer_delete_sync(&rule->timeout_timer);
	timer_delete_sync(&rule->ping_timer);

	spin_lock_bh(&unicl_nat_lock);
	list_del(&rule->dst_hash);
	spin_unlock_bh(&unicl_nat_lock);

	clean_ct_list(&rule->ct_list);
	list_del(&rule->src_hash);
	list_del(&rule->rules);
	notify_del(rule);
	kfree(rule);
}

/* cleanup_dead_list - free all parked rules (0x102360). */
void cleanup_dead_list(void)				/* 0x102360 */
{
	struct unicl_rule *rule;

	spin_lock_bh(&unicl_nat_lock);
	while (!list_empty(&unicl_dead_rules)) {
		rule = list_first_entry(&unicl_dead_rules, struct unicl_rule,
					dst_hash);
		spin_unlock_bh(&unicl_nat_lock);
		remove_nat_entry(rule);
		spin_lock_bh(&unicl_nat_lock);
	}
	spin_unlock_bh(&unicl_nat_lock);
}

/*
 * rule_idle_expired - idle timeout elapsed for one rule
 * (FUN_001023c8).  Re-arms the timer if the rule was refreshed in the
 * meantime; rules without NAT are freed immediately, others are
 * reported to userspace.
 */
void rule_idle_expired(struct unicl_rule *rule)		/* 0x1023c8 */
{
	if (rule_timeout_refresh(rule))
		return;
	if (!rule->cfg.toaddr) {
		remove_nat_entry(rule);
		return;
	}
	timer_delete_sync(&rule->timeout_timer);
	notify_timeout(rule);
}

/*
 * rule_ping_expired - ping deadline elapsed for one rule
 * (FUN_00102408).
 */
void rule_ping_expired(struct unicl_rule *rule)		/* 0x102408 */
{
	if (rule_ping_check(rule))
		return;
	if (!rule->cfg.toaddr) {
		remove_nat_entry(rule);
		return;
	}
	timer_delete_sync(&rule->ping_timer);
	notify_pingto(rule);
}

/*
 * send_arp_ping - probe the client MAC with an ARP request
 * (0x101470).  The reply path (unicl_nf_arpin) resets arp_pings to
 * 0xffffffff when the client answers.
 */
void send_arp_ping(struct unicl_rule *rule)		/* 0x101470 */
{
	struct net_device *dev;
	struct sk_buff *skb;

	if (!rule->iface->dev)
		return;

	dev = rule->iface->dev;
	skb = arp_create(ARPOP_REQUEST, ETH_P_ARP, rule->cfg.addr, dev,
			 unicl_iface_ipv4(rule->iface), NULL, dev->dev_addr,
			 rule->cfg.mac);
	if (!skb)
		return;
	queue_xmit(skb);
}

/*
 * send_icmp_ping - echo request whose payload is a 0x16-byte copy of
 * the rule config (0x1012b0).  process_ippacket matches echo replies
 * by comparing this payload back, which also drives the "host does
 * not answer to arp pings => using icmp" switch.
 */
void send_icmp_ping(struct unicl_rule *rule)		/* 0x1012b0 */
{
	struct net_device *dev = rule->iface->dev;
	unsigned int headroom;
	struct sk_buff *skb;
	struct iphdr *iph;
	struct icmphdr *icmph;
	u8 *eth;

	if (!dev)
		return;

	headroom = (dev->hard_header_len + 0xf) & ~0xf;
	skb = alloc_skb(headroom + 0x41, GFP_ATOMIC);
	if (!skb)
		return;

	skb->dev = dev;
	skb->pkt_type = PACKET_OUTGOING;
	skb_reserve(skb, headroom);

	iph = skb_put(skb, sizeof(*iph));
	iph->version = 4;
	iph->ihl = 5;
	iph->tos = 0;
	iph->tot_len = htons(sizeof(*iph) + 8 + 0x16);
	iph->id = 0;
	iph->frag_off = 0;
	iph->ttl = 0xff;
	iph->protocol = IPPROTO_ICMP;
	iph->saddr = unicl_iface_ipv4(rule->iface);
	iph->daddr = rule->cfg.addr;
	ip_send_check(iph);

	icmph = skb_put(skb, 8);
	icmph->type = ICMP_ECHO;
	icmph->code = 0;
	icmph->checksum = 0;
	icmph->un.echo.id = 0;
	icmph->un.echo.sequence = 0;
	memcpy(skb_put(skb, 0x16), &rule->cfg, 0x16);
	icmph->checksum = ip_compute_csum(icmph, 8 + 0x16);

	if (skb_headroom(skb) < ETH_HLEN) {
		printk("sendPacket: not enough headroom in skb\n");
		kfree_skb(skb);
		return;
	}
	eth = skb_push(skb, ETH_HLEN);
	memcpy(eth, rule->cfg.mac, ETH_ALEN);
	memcpy(eth + ETH_ALEN, dev->dev_addr, ETH_ALEN);
	eth[12] = ETH_P_IP & 0xff;
	eth[13] = ETH_P_IP >> 8;

	queue_xmit(skb);
}
