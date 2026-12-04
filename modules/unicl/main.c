// SPDX-License-Identifier: GPL-2.0
/*
 * main.c - misc char device control plane of the hotspot listener.
 *
 * Reconstructed from RouterOS 7.26beta7 unicl.ko (Linux 5.6.3):
 *	init_module		0x1068d0
 *	cleanup_module		0x106960
 *	unicl_open		0x1029b8
 *	unicl_release		0x102994
 *	unicl_poll		0x102c18
 *	unicl_read		0x1034dc
 *	unicl_dump_list	0x102938	(FUN_00102938)
 *	unicl_unlock_ioctl	0x1034c0
 *	unicl_compat_ioctl	0x1034cc
 *	unicl_ioctl_dispatch	0x103050	(FUN_00103050)
 *	unicl_copy_in		0x102b48	(FUN_00102b48)
 *	unicl_copy_out		0x102e30	(FUN_00102e30)
 *	hsclinfo		0x102e90	(nf getsockopt)
 *	request_ip		0x1037a8
 *	ipreq_find		0x102a10	(FUN_00102a10)
 *	ipreq_find_pending	0x102a8c	(FUN_00102a8c)
 *	ipreq_free		0x102af0	(FUN_00102af0)
 *	remove_iprequests	0x103948
 *	notify_del		0x1039f0
 *	notify_timeout		0x103a28
 *	notify_pingto		0x103a98
 *	notify_blimit		0x103b08
 *	notify_brdev		0x103b60
 *	notify_list_remove_addr	0x102fe8	(FUN_00102fe8)
 *
 * Vendor .data anchors: miscdevice at +0x190 (minor 241, "unicl"),
 * nf_sockopt_ops at +0x1e0 (SO_HSCLINFO = 0x59, exclusive max 0x5a),
 * file_operations at +0x230.
 *
 * COMPAT shims (see README):
 *	unicl_xrlim_allow()	replaces inet_getpeer() +
 *				inet_peer_xrlim_allow() + inet_putpeer()
 *	unicl_nf_conntrack_change_ip()
 *				replaces the vendor kernel export of the
 *				same name
 */
#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/slab.h>
#include <linux/uaccess.h>
#include <linux/miscdevice.h>
#include <linux/poll.h>
#include <linux/netfilter.h>
#include <linux/netfilter_bridge.h>
#include <linux/netdevice.h>
#include <linux/inetdevice.h>
#include <net/net_namespace.h>
#include <net/sock.h>
#include "unicl.h"

/* notify/request lists, waitqueue (vendor .data+0x108..) */
struct list_head unicl_dead_rules = LIST_HEAD_INIT(unicl_dead_rules);
struct list_head unicl_req_free = LIST_HEAD_INIT(unicl_req_free);
struct list_head unicl_req_pending = LIST_HEAD_INIT(unicl_req_pending);
struct list_head unicl_nl_timeout = LIST_HEAD_INIT(unicl_nl_timeout);
struct list_head unicl_nl_pingto = LIST_HEAD_INIT(unicl_nl_pingto);
struct list_head unicl_nl_blimit = LIST_HEAD_INIT(unicl_nl_blimit);
struct list_head unicl_nl_brdev = LIST_HEAD_INIT(unicl_nl_brdev);
DECLARE_WAIT_QUEUE_HEAD(unicl_waitqueue);		/* DAT_00105650 */

static DEFINE_SPINLOCK(unicl_req_lock);			/* .bss DAT_00105ae8 */
static int unicl_open_count;				/* DAT_00105ae0 */
static int unicl_req_count;				/* DAT_00105ae4 */

void req_lock_bh(void)					/* FUN_00102df0 */
{
	spin_lock_bh(&unicl_req_lock);
}

void req_unlock_bh(void)					/* FUN_00102ca0 */
{
	spin_unlock_bh(&unicl_req_lock);
}

/* ------------------------------------------------------------------ */
/* COMPAT: inet_getpeer()/inet_peer_xrlim_allow()/inet_putpeer() are  */
/* not exported by 6.18.60.  A tiny module-local peer cache provides  */
/* the same "at most one probe per peer per interval" behavior.      */
/* ------------------------------------------------------------------ */
#define UNICL_PEER_BUCKETS	64
#define UNICL_PEER_MAX		1024

struct unicl_peer {
	struct list_head list;
	__be32		daddr;
	u32		vif;
	unsigned long	rate_last;
};

static struct list_head *unicl_peer_table;
static DEFINE_SPINLOCK(unicl_peer_lock);
static int unicl_peer_count;

static int __init unicl_peer_init(void)
{
	int i;

	unicl_peer_table = kmalloc_array(UNICL_PEER_BUCKETS,
					 sizeof(struct list_head), GFP_KERNEL);
	if (!unicl_peer_table)
		return -ENOMEM;
	for (i = 0; i < UNICL_PEER_BUCKETS; i++)
		INIT_LIST_HEAD(&unicl_peer_table[i]);
	return 0;
}

static void unicl_peer_exit(void)
{
	struct unicl_peer *p, *n;
	int i;

	if (!unicl_peer_table)
		return;
	for (i = 0; i < UNICL_PEER_BUCKETS; i++)
		list_for_each_entry_safe(p, n, &unicl_peer_table[i], list)
			kfree(p);
	kfree(unicl_peer_table);
	unicl_peer_table = NULL;
}

bool unicl_xrlim_allow(__be32 daddr, u32 vif)
{
	struct unicl_peer *p;
	struct list_head *bucket = &unicl_peer_table[ntohl(daddr) &
						     (UNICL_PEER_BUCKETS - 1)];
	bool allow = false;

	spin_lock_bh(&unicl_peer_lock);
	list_for_each_entry(p, bucket, list) {
		if (p->daddr == daddr && p->vif == vif)
			break;
	}
	if (&p->list == bucket) {
		/* not found: remember this peer (bounded) */
		if (unicl_peer_count < UNICL_PEER_MAX) {
			p = kmalloc(sizeof(*p), GFP_ATOMIC);
			if (p) {
				p->daddr = daddr;
				p->vif = vif;
				p->rate_last = jiffies - UNICL_PING_RATE_JIFFIES;
				list_add(&p->list, bucket);
				unicl_peer_count++;
			} else {
				p = NULL;
			}
		} else {
			p = NULL;
		}
	}
	if (p && time_is_before_eq_jiffies(p->rate_last +
					   UNICL_PING_RATE_JIFFIES)) {
		p->rate_last = jiffies;
		allow = true;
	}
	spin_unlock_bh(&unicl_peer_lock);
	return allow;
}

/*
 * COMPAT: not exported by 6.18.60.  The vendor kernel exported
 * nf_conntrack_change_ip() to rewrite the kernel conntrack tuples of
 * a renamed host.  6.18 offers no exported walk-and-mutate API for
 * module use, so this reconstruction only rewrites the module's own
 * conntrack (set_nat_cfg -> modify_ct_list).  Kernel conntracks of
 * the old address simply age out.
 */
void unicl_nf_conntrack_change_ip(__be32 old_ip, __be32 new_ip)
{
}

/* ------------------------------------------------------------------ */
/* request queue                                                      */
/* ------------------------------------------------------------------ */

static struct unicl_ipreq *ipreq_find(struct list_head *head, __be32 addr,
				       u32 srvid, const u8 *mac)	/* 0x102a10 */
{
	struct unicl_ipreq *req;

	list_for_each_entry(req, head, list)
		if (req->addr == addr && req->srvid == srvid &&
		    !memcmp(req->mac, mac, ETH_ALEN))
			return req;
	return NULL;
}

static struct unicl_ipreq *ipreq_find_pending(__be32 addr, u32 srvid,
					      const u8 *mac)	/* 0x102a8c */
{
	struct unicl_ipreq *req;

	req = ipreq_find(&unicl_req_pending, addr, srvid, mac);
	if (!req)
		req = ipreq_find(&unicl_req_free, addr, srvid, mac);
	return req;
}

static void ipreq_free(struct unicl_ipreq *req)		/* 0x102af0 */
{
	list_del_init(&req->list);
	unicl_req_count--;
	if (req->skb)
		kfree_skb(req->skb);
	kfree(req);
}

/*
 * request_ip - queue an "unknown client" request for the daemon and
 * park the stolen skb on it (0x1037a8).
 */
int request_ip(struct unicl_iface *iface, const u8 *mac, __be32 addr,
	       struct sk_buff *skb, const void *br,
	       const struct unicl_ct_tuple *desc)		/* 0x1037a8 */
{
	struct unicl_ipreq *req;

	if (unicl_req_count >= UNICL_MAX_PENDING_REQS)
		return 0;

	req_lock_bh();
	req = ipreq_find_pending(addr, iface->cfg.srvid, mac);
	if (req && (long)(jiffies - UNICL_REQ_AGING_JIFFIES - req->jiffies) >= 0) {
		ipreq_free(req);
		req = NULL;
	}
	if (req) {
		if (skb) {
			if (req->skb)
				kfree_skb(req->skb);
			req->skb = skb;
		}
		spin_unlock_bh(&unicl_req_lock);
		return 1;
	}

	req = kmalloc(sizeof(*req), GFP_ATOMIC);
	if (!req) {
		spin_unlock_bh(&unicl_req_lock);
		printk("4unicl: request_ip: out of memory\n");
		return 0;
	}
	memset(req, 0, sizeof(*req));
	req->srvid = iface->cfg.srvid;
	req->addr = addr;
	memcpy(req->mac, mac, ETH_ALEN);
	req->daddr = desc->daddr;
	req->sport = desc->sport;
	req->dport = desc->dport;
	req->proto = desc->proto;
	req->skb = skb;
	req->jiffies = jiffies;
	list_add_tail(&req->list, &unicl_req_pending);
	unicl_req_count++;
	spin_unlock_bh(&unicl_req_lock);
	wake_up_interruptible(&unicl_waitqueue);
	return 1;
}

/* remove_iprequests - drop every request of one service (0x103948). */
void remove_iprequests(u32 srvid)				/* 0x103948 */
{
	struct unicl_ipreq *req, *rn;

	req_lock_bh();
	list_for_each_entry_safe(req, rn, &unicl_req_pending, list)
		if (req->srvid == srvid)
			ipreq_free(req);
	list_for_each_entry_safe(req, rn, &unicl_req_free, list)
		if (req->srvid == srvid)
			ipreq_free(req);
	req_unlock_bh();
}

/* ------------------------------------------------------------------ */
/* notifications to userspace                                          */
/* ------------------------------------------------------------------ */

void notify_del(struct unicl_rule *rule)			/* 0x1039f0 */
{
	req_lock_bh();
	if (!list_empty(&rule->notify))
		list_del_init(&rule->notify);
	req_unlock_bh();
}

static void unicl_notify_list(struct unicl_rule *rule,
			      struct list_head *head)
{
	req_lock_bh();
	if (!list_empty(&rule->notify))
		list_del_init(&rule->notify);
	list_add_tail(&rule->notify, head);
	req_unlock_bh();
	wake_up_interruptible(&unicl_waitqueue);
}

void notify_timeout(struct unicl_rule *rule)			/* 0x103a28 */
{
	unicl_notify_list(rule, &unicl_nl_timeout);
}

void notify_pingto(struct unicl_rule *rule)			/* 0x103a98 */
{
	unicl_notify_list(rule, &unicl_nl_pingto);
}

static void unicl_notify_once(struct unicl_rule *rule,
			       struct list_head *head)
{
	req_lock_bh();
	if (list_empty(&rule->notify)) {
		list_add_tail(&rule->notify, head);
		wake_up_interruptible(&unicl_waitqueue);
	}
	req_unlock_bh();
}

void notify_blimit(struct unicl_rule *rule)			/* 0x103b08 */
{
	unicl_notify_once(rule, &unicl_nl_blimit);
}

void notify_brdev(struct unicl_rule *rule)			/* 0x103b60 */
{
	unicl_notify_once(rule, &unicl_nl_brdev);
}

/*
 * notify_list_remove_addr - pull one address out of a notify list
 * (FUN_00102fe8); used when the daemon removes or reconfigures a
 * rule that was still parked in the timeout/pingto queues.
 */
static void notify_list_remove_addr(__be32 addr, struct list_head *head,
				    const char *why)		/* 0x102fe8 */
{
	struct unicl_rule *rule;

	req_lock_bh();
	list_for_each_entry(rule, head, notify) {
		if (rule->cfg.toaddr != addr)
			continue;
		list_del_init(&rule->notify);
		printk("6unicl ASSERT: ip %pI4 removed from %s list\n",
		       &addr, why);
		break;
	}
	req_unlock_bh();
}

/* ------------------------------------------------------------------ */
/* char device                                                        */
/* ------------------------------------------------------------------ */

static int unicl_open(struct inode *inode, struct file *file)	/* 0x1029b8 */
{
	int count = unicl_open_count;

	unicl_open_count++;
	if (unicl_open_count < 2)
		return 0;
	unicl_open_count = count;
	printk("3unicl module is already opened!\n");
	return -EBUSY;
}

static int unicl_release(struct inode *inode, struct file *file)	/* 0x102994 */
{
	unicl_open_count--;
	return 0;
}

static __poll_t unicl_poll(struct file *file, poll_table *wait)	/* 0x102c18 */
{
	poll_wait(file, &unicl_waitqueue, wait);

	if (!list_empty(&unicl_nl_timeout) || !list_empty(&unicl_nl_pingto) ||
	    !list_empty(&unicl_nl_blimit) || !list_empty(&unicl_nl_brdev) ||
	    !list_empty(&unicl_req_pending))
		return EPOLLIN | EPOLLRDNORM;
	return 0;
}

/* unicl_dump_list - magic + toaddr u32s of a notify list (FUN_00102938). */
static size_t unicl_dump_list(struct list_head *head, u8 *out,
			       size_t len, u32 magic)
{
	struct unicl_rule *rule;
	u32 words = (len - 4) >> 2;
	u32 n = 1;

	*(u32 *)out = magic;
	if (!words)
		return 0;
	list_for_each_entry(rule, head, notify) {
		if (n == words)
			break;
		*(u32 *)(out + n * 4) = rule->cfg.toaddr;
		n++;
	}
	return n * 4;
}

/*
 * unicl_read - hand one kind of event to the daemon (0x1034dc):
 *	0x12345678 + u32 toaddrs	for idle timeouts
 *	0x3456789a + u32 toaddrs	for ping timeouts
 *	0x56789abc + u32 toaddrs	for byte-limit hits
 *	0x789abcde + 0xc records {toaddr, ifindex, vlan} for bridge moves
 *	0xbcdef012 + 0x1f records (struct unicl_ipreq head) for new
 *	clients; the requests move to the free list and are freed once
 *	they are older than 11 seconds.
 */
static ssize_t unicl_read(struct file *file, char __user *buf,
			  size_t len, loff_t *ppos)			/* 0x1034dc */
{
	u8 out[0x1e0];
	size_t outlen = 0;

	if (len > sizeof(out))
		len = sizeof(out);

	req_lock_bh();
	if (list_empty(&unicl_nl_timeout)) {
		if (list_empty(&unicl_nl_pingto)) {
			if (list_empty(&unicl_nl_blimit)) {
				if (list_empty(&unicl_nl_brdev)) {
					struct unicl_ipreq *req, *rn;
					size_t count;

					if (list_empty(&unicl_req_pending) ||
					    len < 0x23) {
						spin_unlock_bh(&unicl_req_lock);
						return 0;
					}
					/* new clients: 0x1f-byte records */
					*(u32 *)out = UNICL_MAGIC_REQUEST;
					count = (len - 4) / 0x1f;
					outlen = 4;
					list_for_each_entry_safe(req, rn,
							&unicl_req_pending,
							list) {
						if (count-- == 0)
							break;
						memcpy(out + outlen, req, 0x1f);
						outlen += 0x1f;
						list_move_tail(&req->list,
							       &unicl_req_free);
						req->jiffies = jiffies;
					}
					/* expire unanswered requests */
					list_for_each_entry_safe(req, rn,
							&unicl_req_free, list) {
						if ((long)(jiffies -
							   UNICL_REQ_AGING_JIFFIES -
							   req->jiffies) < 0)
							break;
						ipreq_free(req);
					}
				} else {
					/* bridge device changes */
					struct unicl_rule *rule;
					u32 words = (len - 4) >> 2, n = 1;

					*(u32 *)out = UNICL_MAGIC_BRDEV;
					if (words < 3) {
						spin_unlock_bh(&unicl_req_lock);
						return 0;
					}
					list_for_each_entry(rule,
							    &unicl_nl_brdev,
							    notify) {
						if (n + 3 > words)
							break;
						*(u32 *)(out + n * 4) =
							rule->cfg.toaddr;
						*(u32 *)(out + (n + 1) * 4) =
							rule->cfg.ifindex;
						*(u32 *)(out + (n + 2) * 4) =
							rule->cfg.vlan;
						n += 3;
						list_del_init(&rule->notify);
					}
					outlen = n * 4;
				}
			} else {
				outlen = unicl_dump_list(&unicl_nl_blimit, out,
							 len, UNICL_MAGIC_BLIMIT);
			}
		} else {
			outlen = unicl_dump_list(&unicl_nl_pingto, out, len,
						 UNICL_MAGIC_PINGTO);
		}
	} else {
		outlen = unicl_dump_list(&unicl_nl_timeout, out, len,
					 UNICL_MAGIC_TIMEOUT);
	}
	req_unlock_bh();

	if (!outlen)
		return 0;
	if (outlen > sizeof(out)) {
		__warn_printk("Buffer overflow detected (%d < %d)!\n",
			     (int)sizeof(out), (int)outlen);
		outlen = sizeof(out);
	}
	if (copy_to_user(buf, out, outlen)) {
		printk("6unicl_read failed: invalid memory reference for "
		       "user\n");
		return -EFAULT;
	}
	return outlen;
}

/* unicl_copy_in - vendor copy_from_user wrapper (FUN_00102b48). */
static long unicl_copy_in(void *dst, const void __user *src,
			   size_t len)					/* 0x102b48 */
{
	unsigned long n = copy_from_user(dst, src, len);

	if (n)
		memset(dst + (len - n), 0, n);
	return n;
}

/* unicl_copy_out - vendor copy_to_user wrapper (FUN_00102e30). */
static long unicl_copy_out(void __user *dst, const void *src,
			   size_t len)					/* 0x102e30 */
{
	return copy_to_user(dst, src, len);
}

/*
 * unicl_ioctl_dispatch - all daemon commands (FUN_00103050).
 * cfg layouts are documented in unicl.h.
 */
static long unicl_ioctl_dispatch(unsigned int cmd, unsigned long arg)
{
	struct unicl_iface_cfg iface_cfg;
	struct unicl_rule_cfg rule_cfg;
	struct unicl_rule_stats stats;
	struct unicl_iface *iface;
	struct unicl_rule *rule;
	struct unicl_ipreq *req;
	struct sk_buff *skb = NULL;
	long ret;

	switch (cmd) {
	case UNICL_IOCTL_NEW_IF:				/* 0x40247501 */
		if (!arg)
			return -EFAULT;
		if (unicl_copy_in(&iface_cfg, (void __user *)arg,
				  sizeof(iface_cfg)))
			return -EFAULT;
		return new_iface(&iface_cfg);

	case UNICL_IOCTL_SET_IF:					/* 0x40247502 */
		if (!arg)
			return -EFAULT;
		if (unicl_copy_in(&iface_cfg, (void __user *)arg,
				  sizeof(iface_cfg)))
			return -EFAULT;
		iftable_write_lock();
		cleanup_dead_list();
		iface = find_iface_srvid(iface_cfg.srvid);
		if (iface)
			return set_iface_cfg(iface, &iface_cfg);
		iftable_write_unlock();
		printk("6set_if %d failed: unknown iface\n", iface_cfg.srvid);
		return -ENOENT;

	case UNICL_IOCTL_REMOVE_IF:				/* 0x40047503 */
		if ((long)arg == -1) {
			printk("6remove_if: removing all ifaces\n");
			remove_all_ifaces();
			return 0;
		}
		iftable_write_lock();
		cleanup_dead_list();
		iface = find_iface_srvid((u32)arg);
		if (iface) {
			remove_iface_wunlock(iface);
			return 0;
		}
		iftable_write_unlock();
		printk("6remove_if %d failed: unknown interface\n", (u32)arg);
		return -ENOENT;

	case UNICL_IOCTL_SET_MODULE:				/* 0x4011751f */
	{
		struct { u8 index; __be16 port; } mod;

		if (!arg)
			return -EFAULT;
		if (unicl_copy_in(&mod, (void __user *)arg, sizeof(mod)))
			return -EFAULT;
		if (mod.index != 1) {
			printk("set_module failed: unknown module index %d\n",
			       mod.index);
			return -ENOENT;
		}
		iftable_write_lock();
		if (!mod.port) {
			if (ftp_module.ports[0]) {
				ftp_module.ports[0] = 0;
				remove_module(&ftp_module);
			}
		} else {
			__be16 old = ftp_module.ports[0];

			ftp_module.ports[0] = mod.port;
			if (!old)
				add_module(&ftp_module);
		}
		iftable_write_unlock();
		return 0;
	}

	case UNICL_IOCTL_NEW_RULE:				/* 0x406c750b */
		if (!arg)
			return -EFAULT;
		if (unicl_copy_in(&rule_cfg, (void __user *)arg,
				  sizeof(rule_cfg)))
			return -EFAULT;
		iftable_write_lock();
		cleanup_dead_list();
		req_lock_bh();
		req = ipreq_find_pending(rule_cfg.addr, rule_cfg.srvid,
					 rule_cfg.mac);
		ret = new_nat_entry(&rule_cfg);
		if (ret < 0) {
			if (req) {
				ipreq_free(req);
				req = NULL;
			}
		} else if (req) {
			skb = req->skb;
			req->skb = NULL;
			ipreq_free(req);
		}
		req_unlock_bh();
		iftable_write_unlock();
		if (skb) {
			/*
			 * Re-inject the stolen packet via the bridge device
			 * it came in on.  The vendor read the 5.6
			 * nf_bridge_info->physinif directly; 6.18 moved that
			 * field behind the nf_bridge_get_physinif() accessor
			 * and struct nf_bridge_info is opaque outside
			 * netfilter_bridge.h.  unicl_skb_brifindex() (nf.c)
			 * is the module's wrapper around the same value.
			 */
			int ifindex = unicl_skb_brifindex(skb);

			if (ifindex > 0) {
				struct net_device *dev =
					__dev_get_by_index(&init_net,
							   ifindex);
				if (dev)
					skb->dev = dev;
			}
			netif_rx(skb);
		}
		return ret;

	case UNICL_IOCTL_REMOVE_RULE:				/* 0xc06c750c */
		if (!arg)
			return -EFAULT;
		if (unicl_copy_in(&rule_cfg, (void __user *)arg,
				  sizeof(rule_cfg)))
			return -EFAULT;
		iftable_write_lock();
		cleanup_dead_list();
		rule = find_rule_cfg(&rule_cfg, 1);
		if (rule) {
			memcpy(&stats, &rule->stats, sizeof(stats));
			remove_nat_entry(rule);
			iftable_write_unlock();
			ret = 0;
			goto copy_stats;
		}
		iftable_write_unlock();
		printk("6remove_rule %pI4 failed: rule not found\n",
		       &rule_cfg.toaddr);
		req_lock_bh();
		notify_list_remove_addr(rule_cfg.toaddr, &unicl_nl_timeout,
					"timeouted");
		notify_list_remove_addr(rule_cfg.toaddr, &unicl_nl_pingto,
					"pingto");
		req_unlock_bh();
		return -ENOENT;

	case UNICL_IOCTL_SET_RULE:				/* 0xc06c750d */
		if (!arg)
			return -EFAULT;
		if (unicl_copy_in(&rule_cfg, (void __user *)arg,
				  sizeof(rule_cfg)))
			return -EFAULT;
		iftable_write_lock();
		cleanup_dead_list();
		rule = find_rule_cfg(&rule_cfg, 0);
		if (!rule) {
			iftable_write_unlock();
			printk("6set_rule %pI4 failed: rule not found\n",
			       &rule_cfg.toaddr);
			return -ENOENT;
		}
		rule->cfg.ifindex = rule_cfg.ifindex;
		ret = set_nat_cfg(rule, &rule_cfg);
		if (ret >= 0)
			memcpy(&stats, &rule->stats, sizeof(stats));
		iftable_write_unlock();
		goto copy_stats;

	case UNICL_IOCTL_GET_RULE:				/* 0xc06c750e */
		if (!arg)
			return -EFAULT;
		if (unicl_copy_in(&rule_cfg, (void __user *)arg,
				  sizeof(rule_cfg)))
			return -EFAULT;
		iftable_write_lock();
		cleanup_dead_list();
		rule = find_rule_cfg(&rule_cfg, 1);
		if (!rule) {
			iftable_write_unlock();
			printk("6get_rule %pI4 failed: rule not found\n",
			       &rule_cfg.toaddr);
			return -ENOENT;
		}
		memcpy(&stats, &rule->stats, sizeof(stats));
		iftable_write_unlock();
		ret = 0;

copy_stats:
		if (!ret && unicl_copy_out((void __user *)arg + sizeof(rule_cfg),
					   &stats, sizeof(stats)))
			printk("4unicl: copy_to_user failed!\n");
		return ret;

	default:
		printk("4unicl_ioctl: unknown cmd: 0x%x, arg: 0x%lx\n",
		       cmd, arg);
		return -EINVAL;
	}
}

static long unicl_unlock_ioctl(struct file *file, unsigned int cmd,
			       unsigned long arg)			/* 0x1034c0 */
{
	return unicl_ioctl_dispatch(cmd, arg);
}

static long unicl_compat_ioctl(struct file *file, unsigned int cmd,
			       unsigned long arg)			/* 0x1034cc */
{
	return unicl_ioctl_dispatch(cmd, (unsigned long)compat_ptr(arg));
}

static const struct file_operations unicl_fops = {
	.owner		= THIS_MODULE,
	.read		= unicl_read,
	.poll		= unicl_poll,
	.unlocked_ioctl	= unicl_unlock_ioctl,
	.compat_ioctl	= unicl_compat_ioctl,
	.open		= unicl_open,
	.release	= unicl_release,
};

static struct miscdevice unicl_miscdev = {
	.minor		= 241,			/* vendor value 0xf1 */
	.name		= "unicl",
	.fops		= &unicl_fops,
};

/* ------------------------------------------------------------------ */
/* SO_HSCLINFO getsockopt                                             */
/* ------------------------------------------------------------------ */

/*
 * hsclinfo - answer "is this address a hotspot client and which
 * proxy serves it" for TCP sockets (0x102e90).  The reply is
 * {u32 flags, u32 srvid, u64 {proxy_addr, proxy_port, https_port}}.
 * With *len == 0 the vendor looked up the address passed as the
 * optval pointer value itself; that quirk is preserved.
 */
static int hsclinfo(struct sock *sk, int optval, void __user *user,
		    int *len)						/* 0x102e90 */
{
	struct {
		u32	flags;
		u32	srvid;
		__be32	proxy_addr;
		__be16	proxy_port;
		__be16	https_port;
	} reply;
	struct unicl_rule *rule;
	struct unicl_iface *iface;
	__be32 query;
	u32 flags;

	if (!*len) {
		/* pure existence probe (address passed via optval) */
		read_lock_bh(&unicl_iftable_lock);
		rule = find_dst_entry((__force __be32)(uintptr_t)user);
		read_unlock_bh(&unicl_iftable_lock);
		return rule ? 0 : -ENOENT;
	}

	if (*len < 16) {
		printk("SO_HSCLINFO: len %d too small (at least %d required)\n",
		       *len, 16);
		return -EINVAL;
	}
	if (sk->sk_protocol != IPPROTO_TCP) {
		printk("SO_HSCLINFO: Not a TCP socket\n");
		return -ENOPROTOOPT;
	}
	if (unicl_copy_in(&query, user, sizeof(query)))
		return -EFAULT;

	read_lock_bh(&unicl_iftable_lock);
	rule = find_dst_entry(query);
	if (!rule) {
		read_unlock_bh(&unicl_iftable_lock);
		return -ENOENT;
	}
	iface = rule->iface;
	flags = rule->cfg.flags | (rule->cfg.toaddr << 16 >> 16);
	flags = rule->cfg.flags;
	if (query) {
		if (query == iface->cfg.hs_addr1 || query == iface->cfg.hs_addr2) {
			flags |= 8;
		} else if (!iface->cfg.hs_addr1 && iface->dev) {
			struct in_device *in_dev = __in_dev_get_rcu(iface->dev);

			if (in_dev && in_dev->ifa_list &&
			    in_dev->ifa_list->ifa_local == query)
				flags |= 8;
		}
	}
	reply.flags = flags;
	reply.srvid = iface->cfg.srvid;
	reply.proxy_addr = iface->cfg.proxy_addr;
	reply.proxy_port = iface->cfg.proxy_port;
	reply.https_port = iface->cfg.https_port;
	read_unlock_bh(&unicl_iftable_lock);

	if (unicl_copy_out(user, &reply, sizeof(reply)))
		return -EFAULT;
	return 0;
}

static struct nf_sockopt_ops unicl_sockopt = {
	.pf		= NFPROTO_IPV4,
	.set_optmin	= 0,
	.set_optmax	= 0,
	.set		= NULL,
	.get_optmin	= SO_HSCLINFO,
	.get_optmax	= SO_HSCLINFO + 1,
	.get		= hsclinfo,
	.owner		= THIS_MODULE,
};

/* ------------------------------------------------------------------ */

static int __init unicl_init(void)				/* 0x1068d0 */
{
	int ret;

	ret = misc_register(&unicl_miscdev);
	if (ret < 0) {
		printk("4unicl: failed to register char device: %d\n", ret);
		return ret;
	}

	ret = nf_register_sockopt(&unicl_sockopt);
	if (ret) {
		printk("3unicl: unable to register hotspot socket option\n");
		misc_deregister(&unicl_miscdev);
		return ret;
	}

	ret = unicl_peer_init();
	if (ret) {
		nf_unregister_sockopt(&unicl_sockopt);
		misc_deregister(&unicl_miscdev);
		return ret;
	}

	unicl_nf_init_ops();
	init_cli();
	printk("unicl: init done\n");
	return 0;
}

static void __exit unicl_fini(void)				/* 0x106960 */
{
	printk("unicl: fini\n");
	misc_deregister(&unicl_miscdev);
	remove_all_ifaces();
	nf_unregister_sockopt(&unicl_sockopt);
	unicl_peer_exit();
	printk("unicl: fini over\n");
}

module_init(unicl_init);
module_exit(unicl_fini);

MODULE_LICENSE("GPL");
MODULE_AUTHOR("MikroTik (reconstructed)");
MODULE_DESCRIPTION("RouterOS hotspot unicast address listener (unicl)");
MODULE_VERSION("7.26beta7");
