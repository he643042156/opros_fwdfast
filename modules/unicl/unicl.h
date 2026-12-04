/* SPDX-License-Identifier: GPL-2.0 */
/*
 * unicl.h - RouterOS 7.26beta7 hotspot unicast listener (unicl.ko).
 *
 * Reconstructed from the vendor net/ipv4/unicl.ko (Linux 5.6.3, bundle
 * "hotspot") Ghidra pseudocode and adapted to Linux 6.18.60.
 *
 * The module is the in-kernel half of the RouterOS hotspot address
 * broker: it gates traffic from unknown clients on hotspot interfaces,
 * queues "who is this?" requests to the userspace daemon over a misc
 * char device, applies 1:1 address rules (idle/ping timeouts, byte
 * limits, NAT to a public "toaddr"), tracks TCP flows with a small
 * module-local conntrack, and rewrites FTP control payloads
 * (PORT/EPRT/227) so data connections follow the NAT.
 *
 * Vendor data layout notes (recovered from .data/.rodata of the .ko):
 *	.data+0x000	nf_hook_ops unicl_hooks[6]
 *	.data+0x0f0	struct netdevice_notifier unicl_device_notifier
 *	.data+0x108	dead nat-rule list head
 *	.data+0x118	free ip-request list head   (Ghidra 0x105630)
 *	.data+0x128	pending ip-request list head (Ghidra 0x105640)
 *	.data+0x138	poll waitqueue head (Ghidra 0x105650)
 *	.data+0x140	timeout notify list (0x105668)
 *	.data+0x150	pingto notify list  (0x105678)
 *	.data+0x160	blimit notify list  (0x105688)
 *	.data+0x170	brdev notify list  (0x105698)
 *	.data+0x190	struct miscdevice (minor 241, name "unicl")
 *	.data+0x1e0	struct nf_sockopt_ops (get_optmin 0x59 = SO_HSCLINFO)
 *	.data+0x230	struct file_operations
 *	.data+0x330	struct unicl_ftp_module ftp_module
 *	.data+0x358	helper module list head (0x105870)
 *	.data+0x368..	tcp state timeout values
 *	.rodata+0x10	FTP command match table
 *	.rodata+0x88	per-state timeout pointer table (get_tcp_timeout)
 *	.rodata+0xd0	TCP state transition table
 *	.bss+0x000	ifindex hash (16 buckets, 0x1058b8)
 *	.bss+0x100	jhash seed (0x1059b8), dst bucket count (0x1059bc)
 *	.bss+0x108	iftable_lock rwlock
 *	.bss+0x110	srvid hash (16 buckets, 0x1059c8)
 *	.bss+0x210	per-iface bucket count (0x105ac8), nat lock (0x105acc)
 *	...		iface count, dst table, open/req counts, req lock,
 *			ct seed/buckets/lock/table/count/max
 */
#ifndef _UNICL_H
#define _UNICL_H

#include <linux/types.h>
#include <linux/atomic.h>
#include <linux/list.h>
#include <linux/spinlock.h>
#include <linux/rwlock.h>
#include <linux/timer.h>
#include <linux/skbuff.h>
#include <linux/netdevice.h>
#include <linux/miscdevice.h>
#include <linux/wait.h>

#define UNICL_SRVID_HASH_BUCKETS	16	/* .bss ifindex/srvid hash sizes */
#define UNICL_MIN_DST_BUCKETS	(0x1000 >> 3)
#define UNICL_MAX_DST_BUCKETS	(0x20000 >> 3)
#define UNICL_PING_RATE_JIFFIES	10	/* inet_peer_xrlim_allow(peer, 10) */
#define UNICL_REQ_AGING_JIFFIES	0x44c	/* free un-answered requests after this */
#define UNICL_MAX_PENDING_REQS	100	/* request_ip: DAT_00105ae4 < 100 */

/* Notify/read record magics (unicl_read). */
#define UNICL_MAGIC_TIMEOUT	0x12345678u
#define UNICL_MAGIC_PINGTO	0x3456789au
#define UNICL_MAGIC_BLIMIT	0x56789abcu
#define UNICL_MAGIC_BRDEV	0x789abcdeu
#define UNICL_MAGIC_REQUEST	0xbcdef012u

/* ioctl commands (dir/size/type 'u'/nr recovered from FUN_00103050). */
#define UNICL_IOCTL_NEW_IF	0x40247501u	/* new_iface, cfg 0x24 */
#define UNICL_IOCTL_SET_IF	0x40247502u	/* set_iface, cfg 0x24 */
#define UNICL_IOCTL_REMOVE_IF	0x40047503u	/* arg = srvid, -1 = all */
#define UNICL_IOCTL_SET_MODULE	0x4011751fu	/* {u8 idx, u16 port}, 0x11 */
#define UNICL_IOCTL_NEW_RULE	0x406c750bu	/* new_nat_entry, cfg 0x44 */
#define UNICL_IOCTL_REMOVE_RULE	0xc06c750cu	/* remove_rule, cfg 0x44 */
#define UNICL_IOCTL_SET_RULE	0xc06c750du	/* set_nat_cfg, cfg 0x44 */
#define UNICL_IOCTL_GET_RULE	0xc06c750eu	/* stats query, cfg 0x44 */

/* nf getsockopt number (nf_sockopt_ops.get_optmin, exclusive max 0x5a). */
#define SO_HSCLINFO		0x59

/* iface cfg flags (u32 at +0x20) */
#define UNICL_IF_F_ARP		0x1u	/* answer ARP for this interface */

/* rule flags (u16 at rule+0x3a inside the 64-bit word at +0x38) */
#define UNICL_R_F_NAT		0x0001u	/* translate to ->toaddr */
#define UNICL_R_F_NO_MARK	0x0002u	/* do not touch skb->mark */
#define UNICL_R_F_BLIMIT_NOTIFIED 0x0004u /* runtime: blimit already told */
#define UNICL_R_F_NO_FASTPATH	0x0100u	/* pre_nat marks 8 instead of 10 */
#define UNICL_R_F_REDIRECT	0x0200u	/* rewrite port-80 flows */

/*
 * struct unicl_iface_cfg - hotspot interface configuration (0x24 bytes,
 * copied verbatim from the user ioctl buffer).
 */
struct unicl_iface_cfg {
	u32	srvid;			/* +0x00 service id */
	u32	ifindex;		/* +0x04 net_device ifindex */
	u32	idle_timeout;		/* +0x08 secs, 0 = no idle timeout */
	u32	ping_timeout;		/* +0x0c secs, 0 = no ping check */
	__be32	proxy_addr;		/* +0x10 hotspot proxy address */
	__be16	proxy_port;		/* +0x14 */
	__be16	https_port;		/* +0x16 */
	__be32	hs_addr1;		/* +0x18 own address candidates */
	__be32	hs_addr2;		/* +0x1c */
	u32	flags;			/* +0x20 UNICL_IF_F_* */
} __packed;

/* struct unicl_iface - one hotspot interface (vendor kmalloc, ~0x60). */
struct unicl_iface {
	/* config, byte offsets as in the vendor object */
	struct unicl_iface_cfg cfg;		/* +0x00 */
	/* vendor +0x28: device held with dev_get_by_index() */
	struct net_device *dev;
	/* vendor +0x30: node in ifindex_hash[] */
	struct list_head ifindex_hash;
	/* vendor +0x40: node in srvid_hash[] */
	struct list_head srvid_hash;
	/* vendor +0x50: head of rules list */
	struct list_head rules;
	/* vendor +0x60: vmalloc'd per-iface src hash (16-byte buckets) */
	struct list_head *src_hash;
};

/*
 * struct unicl_rule_cfg - address rule configuration (0x44 bytes).
 * The first 0x16 bytes also form the ip-request record handed to
 * userspace.  Field offsets are the vendor ones (packed).
 */
struct unicl_rule_cfg {
	u32	srvid;			/* +0x00 */
	u32	ifindex;		/* +0x04 runtime-updated (brdev) */
	u32	vlan;			/* +0x08 runtime-updated (brdev) */
	__be32	addr;			/* +0x0c client address */
	u8	mac[6];			/* +0x10 */
	u32	idle_timeout;		/* +0x16 secs */
	u32	ping_timeout;		/* +0x1a secs */
	u64	rx_limit;		/* +0x1e bytes, 0 = unlimited */
	u64	tx_limit;		/* +0x26 bytes */
	u64	total_limit;		/* +0x2e bytes */
	__be32	toaddr;			/* +0x36 public/NAT address */
	u32	pad0;			/* +0x38 */
	u16	flags;			/* +0x3a UNICL_R_F_* */
	u16	pad1;			/* +0x3c */
	__be32	redir_addr;		/* +0x3e redirect exception dst */
	__be16	redir_port;		/* +0x42 */
} __packed;

/* Runtime counters returned by UNICL_IOCTL_GET_RULE (vendor +0x44, 0x28). */
struct unicl_rule_stats {
	u32	rx_last;		/* +0x44 jiffies of last rx */
	u32	ping_grace;		/* +0x48 */
	u64	rx_bytes;		/* +0x4c */
	u64	tx_bytes;		/* +0x54 */
	u64	rx_pkts;		/* +0x5c */
	u64	tx_pkts;		/* +0x64 */
} __packed;

/* struct unicl_rule - one address binding (vendor kmalloc-512, 0x130). */
struct unicl_rule {
	struct unicl_rule_cfg cfg;		/* +0x00 */
	struct unicl_rule_stats stats;		/* +0x44 */
	u32	arp_pings;		/* +0x78 0xffffffff = arp reply seen */
	/* +0x80/+0x88 jiffies markers */
	unsigned long last_seen;
	unsigned long ping_last;
	struct list_head rules;			/* +0x90 iface->rules */
	struct list_head dst_hash;		/* +0xa0 dst table bucket */
	/* +0xb0 node in iface->src_hash bucket */
	struct list_head src_hash;
	struct list_head ct_list;		/* +0xc0 owned conntracks */
	struct timer_list timeout_timer;	/* +0xd0 nat_entry_timeout */
	struct timer_list ping_timer;		/* +0xf8 nat_entry_pingto */
	/* +0x120 node in one of the notify lists */
	struct list_head notify;
	struct unicl_iface *iface;		/* +0x70 */
};

/*
 * struct unicl_ipreq - queued "unknown client" request (vendor kmalloc,
 * ~0x40).  The first 0x1f bytes are the record copied to userspace
 * (without the list node).
 */
struct unicl_ipreq {
	u32	srvid;			/* +0x00 */
	u32	ifindex;		/* +0x04 */
	u32	vlan;			/* +0x08 */
	__be32	addr;			/* +0x0c */
	u8	mac[6];			/* +0x10 */
	__be32	daddr;			/* +0x16 */
	__be16	sport;			/* +0x1a */
	__be16	dport;			/* +0x1c */
	u8	proto;			/* +0x1e */
	struct sk_buff *skb;		/* +0x20 stolen packet */
	unsigned long jiffies;		/* +0x28 */
	struct list_head list;		/* +0x30 */
};

/* struct unicl_ftp_module - helper module registration (vendor .data). */
struct unicl_ct;
struct unicl_ftp_module {
	__be16	ports[8];		/* +0x00 control ports, 0 terminated */
	int	(*translate)(struct sk_buff *skb, struct unicl_ct *ct,
			     struct unicl_rule *rule, u32 dir, u32 mask);
					/* +0x10 */
	struct list_head list;		/* +0x18 module list node */
};

/*
 * struct unicl_ct - module conntrack entry (vendor kmalloc-256, 0xc0).
 * Tuple layout: {saddr, sport, daddr, dport, proto} (0x14 bytes).
 */
struct unicl_ct_tuple {
	__be32	saddr;
	__be16	sport;
	__be32	daddr;
	__be16	dport;
	u8	proto;
	u8	pad[3];
} __packed;

struct unicl_ct_seqadj {			/* ct+0x30 + dir*0x0c */
	s32	last_seq;		/* +0x00 last seq seen this dir */
	s32	delta;			/* +0x04 pending seq delta */
	s32	delta2;			/* +0x08 */
};

struct unicl_ct {
	struct unicl_ct_tuple tuple[2];		/* +0x00 orig, +0x14 reply */
	u64 flags;				/* +0x28 */
	struct unicl_ct_seqadj seqadj[2];	/* +0x30 */
	u32 state;				/* +0x48 tcp state */
	struct list_head orig_hash;		/* +0x50 */
	struct list_head reply_hash;		/* +0x60 */
	struct timer_list timer;		/* +0x70 ct_timeout */
	atomic_t refcount;			/* +0x98 */
	unsigned long last;			/* +0xa0 */
	struct unicl_ftp_module *helper;	/* +0xa8 */
	struct list_head entry_ct;		/* +0xb0 rule->ct_list node */
};

#define UNICL_CT_F_SEEN_REPLY	0x1u	/* reply direction seen */
#define UNICL_CT_F_DEAD		0x2u	/* timer/dead marker */

/* CT state timeouts (vendor .data+0x368.., via .rodata pointer table). */
#define UNICL_TCP_TMO_1		0x02932e00ul	/* state 1: 5 days @ HZ=100 */
#define UNICL_TCP_TMO_2		12000ul		/* state 2: 120 s */
#define UNICL_TCP_TMO_3		6000ul		/* state 3: 60 s */
#define UNICL_TCP_TMO_4		12000ul
#define UNICL_TCP_TMO_5		12000ul
#define UNICL_TCP_TMO_6		1000ul		/* state 6: 10 s */
#define UNICL_TCP_TMO_7		6000ul
#define UNICL_CT_TMO_OTHER	3000ul		/* non-TCP: 30 s */

/* iface.c */
int check_num_ifaces(bool adding);			/* 0x101ab4 */
struct unicl_iface *find_iface_ifindex_rlock(int ifindex);	/* 0x101c68 */
struct unicl_iface *find_iface_ifindex_wlock(int ifindex);	/* 0x101d18 */
struct unicl_iface *find_iface_srvid(u32 srvid);		/* 0x101d50 */
struct unicl_iface *find_first_iface(void);			/* 0x1017a8 */
struct unicl_iface *find_iface_ifindex_nolock(int ifindex);	/* 0x1015d0 */
int new_iface(const struct unicl_iface_cfg *cfg);		/* 0x101d98 */
int set_iface_cfg(struct unicl_iface *iface,
		   const struct unicl_iface_cfg *cfg);		/* 0x102448 */
void remove_iface_wunlock(struct unicl_iface *iface);		/* 0x102750 */
void remove_all_ifaces(void);					/* 0x102830 */
void init_cli(void);						/* 0x10284c */
void iftable_write_lock(void);
void iftable_write_unlock(void);
u32 unicl_jhash(u32 a, u32 b);					/* 0x1016c8 */
u32 unicl_dst_hash(u32 addr);					/* 0x101720 */
u32 unicl_src_hash(u32 addr);					/* 0x101808 */

/* nat.c */
struct unicl_rule *find_src_entry(struct unicl_iface *iface,
				  const u8 *mac, __be32 addr);	/* 0x101fd0 */
struct unicl_rule *find_dst_entry(__be32 addr);			/* 0x102070 */
int new_nat_entry(const struct unicl_rule_cfg *cfg);		/* 0x1020d8 */
void remove_nat_entry(struct unicl_rule *rule);			/* 0x1022e8 */
int set_nat_cfg(struct unicl_rule *rule,
		const struct unicl_rule_cfg *cfg);		/* 0x1025e8 */
struct unicl_rule *find_rule_cfg(const struct unicl_rule_cfg *cfg,
				  int use_toaddr);		/* 0x102bd8 */
void cleanup_dead_list(void);					/* 0x102360 */
void rule_idle_expired(struct unicl_rule *rule);		/* 0x1023c8 */
void rule_ping_expired(struct unicl_rule *rule);		/* 0x102408 */
int rule_timeout_refresh(struct unicl_rule *rule);		/* 0x101648 */
int rule_ping_check(struct unicl_rule *rule);			/* 0x101914 */
void rule_move_dead(struct unicl_rule *rule);			/* 0x101880 */
void send_arp_ping(struct unicl_rule *rule);			/* 0x101470 */
void send_icmp_ping(struct unicl_rule *rule);			/* 0x1012b0 */
void queue_xmit(struct sk_buff *skb);				/* 0x1009f0 */
__be32 unicl_iface_ipv4(const struct unicl_iface *iface);	/* 0x1003ac */
void nat_lock_bh(void);
void nat_unlock_bh(void);

/* nf.c */
int unicl_nf_init_ops(void);
void register_hooks(void);					/* 0x1014c0 */
void unregister_hooks(void);					/* 0x1014f8 */
/* netfilter_bridge physinif wrapper shared with main.c (FUN_001003f4) */
int unicl_skb_brifindex(struct sk_buff *skb);
unsigned int process_ippacket(struct sk_buff *skb,
			      struct unicl_rule *rule, u32 dir);	/* 0x104110 */
void fix_csum_on_ip_change(u8 *iph, u32 len, __be32 old_ip,
			   __be32 new_ip, __sum16 *l4check,
			   struct sk_buff *skb);
								/* 0x104028 */

/* ct.c */
int conntrack_init(u32 max_entries);				/* 0x104d00 */
void conntrack_cleanup(void);					/* 0x104dc8 */
void init_conn_tuple(const u8 *iph, struct unicl_ct_tuple *tuple);/* 0x104714 */
struct unicl_ct *find_ct_with_lock(const struct unicl_ct_tuple *tuple,
				   u32 dir);			/* 0x10476c */
struct unicl_ct *new_conntrack(const struct unicl_ct_tuple *tuple,
			       u32 dir);			/* 0x1049c8 */
bool add_conntrack_with_lock(struct unicl_ct **ctp,
			      struct unicl_rule *rule);		/* 0x104ac8 */
void unlock_ct(struct unicl_ct *ct);				/* 0x1048d0 */
void remove_and_unlock_ct(struct unicl_ct *ct, const char *why);	/* 0x1049a0 */
void clean_ct_list(struct list_head *head);			/* 0x104bd8 */
void modify_ct_list(struct list_head *head, __be32 new_ip);	/* 0x104c40 */
bool update_ct_timer(struct unicl_ct *ct);			/* 0x104868 */
int tcp_packet(u8 *iph, u32 len, struct unicl_ct **ctp, u32 dir);/* 0x104f20 */
unsigned long get_tcp_timeout(struct unicl_ct *ct);		/* 0x104ef0 */
u32 ct_hash(const struct unicl_ct_tuple *tuple, u32 dir);	/* 0x104574 */
void ct_lock_bh(void);
void ct_unlock_bh(void);

/* ftp.c */
int add_module(struct unicl_ftp_module *mod);			/* 0x103f40 */
int remove_module(struct unicl_ftp_module *mod);		/* 0x103fb0 */
int translate_ftp(struct sk_buff *skb, struct unicl_ct *ct,
		  struct unicl_rule *rule, u32 dir, u32 mask);	/* 0x103d24 */
int change_tcp_packet(struct sk_buff *skb, struct unicl_ct *ct,
		      u32 dir, u32 offset, u32 old_len,
		      const void *new_buf, u32 new_len);		/* 0x105068 */
extern struct list_head unicl_module_list;	/* .data+0x358 (0x105870) */
extern struct unicl_ftp_module ftp_module;
extern u16 ftp_module_port;		/* vendor set_module u16 state */

/* main.c (control plane) */
void unicl_nf_conntrack_change_ip(__be32 old_ip, __be32 new_ip);
void notify_del(struct unicl_rule *rule);			/* 0x1039f0 */
void notify_timeout(struct unicl_rule *rule);			/* 0x103a28 */
void notify_pingto(struct unicl_rule *rule);			/* 0x103a98 */
void notify_blimit(struct unicl_rule *rule);			/* 0x103b08 */
void notify_brdev(struct unicl_rule *rule);			/* 0x103b60 */
void remove_iprequests(u32 srvid);				/* 0x103948 */
bool unicl_xrlim_allow(__be32 daddr, u32 vif);
int request_ip(struct unicl_iface *iface, const u8 *mac, __be32 addr,
	       struct sk_buff *skb, const void *br,
	       const struct unicl_ct_tuple *desc);		/* 0x1037a8 */
void req_lock_bh(void);
void req_unlock_bh(void);
struct nf_bridge_info;			/* 6.18: netfilter_bridge.h */

/* Shared globals (vendor .bss layout order). */
extern rwlock_t unicl_iftable_lock;		/* iftable_lock */
extern struct list_head unicl_ifindex_hash[16];	/* DAT_001058b8 */
extern struct list_head unicl_srvid_hash[16];	/* DAT_001059c8 */
extern u32 unicl_hash_seed;			/* DAT_001059b8 */
extern u32 unicl_dst_buckets;			/* DAT_001059bc */
extern u32 unicl_iface_buckets;			/* DAT_00105ac8 */
extern int unicl_iface_count;			/* DAT_00105ad0 */
extern struct list_head *unicl_dst_table;	/* DAT_00105ad8 */
extern u32 unicl_ct_seed;			/* DAT_00105af0 */
extern u32 unicl_ct_buckets;			/* DAT_00105af4 */
extern struct list_head *unicl_ct_table;	/* DAT_00105b00 */
extern int unicl_ct_count;			/* DAT_00105b08 */
extern int unicl_ct_max;			/* DAT_00105b0c */

/* notify list heads (also used from timer/ioctl paths) */
extern struct list_head unicl_dead_rules;	/* DAT_00105620 */
extern struct list_head unicl_req_free;		/* PTR_LOOP_00105630 */
extern struct list_head unicl_req_pending;	/* PTR_LOOP_00105640 */
extern struct list_head unicl_nl_timeout;	/* PTR_LOOP_00105668 */
extern struct list_head unicl_nl_pingto;	/* PTR_LOOP_00105678 */
extern struct list_head unicl_nl_blimit;	/* PTR_LOOP_00105688 */
extern struct list_head unicl_nl_brdev;		/* PTR_LOOP_00105698 */
extern wait_queue_head_t unicl_waitqueue;	/* DAT_00105650 */

#endif /* _UNICL_H */
