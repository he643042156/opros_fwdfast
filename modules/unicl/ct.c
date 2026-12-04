// SPDX-License-Identifier: GPL-2.0
/*
 * ct.c - module-local conntrack with a small TCP state machine.
 *
 * Reconstructed from RouterOS 7.26beta7 unicl.ko (Linux 5.6.3):
 *	conntrack_init		0x104d00
 *	conntrack_cleanup	0x104dc8
 *	ct_hash			0x104574	(FUN_00104574)
 *	init_conn_tuple		0x104714
 *	find_ct_with_lock	0x10476c
 *	update_ct_timer	0x104868
 *	unlock_ct		0x1048d0
 *	ct_timeout		0x104958	(timer callback)
 *	remove_and_unlock_ct	0x1049a0
 *	new_conntrack		0x1049c8
 *	add_conntrack_with_lock	0x104ac8
 *	clean_ct_list		0x104bd8
 *	modify_ct_list		0x104c40
 *	get_tcp_timeout	0x104ef0
 *	tcp_packet		0x104f20
 *	unicl_tcp_seq_fix	0x104e80	(FUN_00104e80)
 * The ct_lock spinlock wrappers (FUN_00104650/620/6ac/c0/e8/ec and
 * friends) collapse into spin_lock_bh()/spin_unlock_bh() on
 * unicl_ct_lock; the refcount helpers become atomic_t operations.
 *
 * TCP state transition table and per-state timeouts are ported
 * verbatim from .rodata+0xd0 / .data+0x368 of the vendor binary.
 */
#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/slab.h>
#include <linux/timer.h>
#include <linux/vmalloc.h>
#include <linux/random.h>
#include <linux/ip.h>
#include <linux/tcp.h>
#include <net/tcp.h>
#include <net/checksum.h>
#include "unicl.h"

static DEFINE_SPINLOCK(unicl_ct_lock);		/* .bss DAT_00105af8 */
u32 unicl_ct_seed;				/* .bss DAT_00105af0 */
u32 unicl_ct_buckets;				/* .bss DAT_00105af4 */
struct list_head *unicl_ct_table;		/* .bss DAT_00105b00 */
int unicl_ct_count;				/* .bss DAT_00105b08 */
int unicl_ct_max;				/* .bss DAT_00105b0c */

void ct_lock_bh(void)					/* FUN_00104650 */
{
	spin_lock_bh(&unicl_ct_lock);
}

void ct_unlock_bh(void)					/* FUN_00104620 */
{
	spin_unlock_bh(&unicl_ct_lock);
}

/*
 * Per-state TCP timeouts (vendor .data+0x368..0x3a0, referenced
 * through the .rodata+0x88 pointer table in get_tcp_timeout).
 */
static const unsigned long tcp_state_tmo[8] = {
	0,			/* state 0: fresh, no timer */
	UNICL_TCP_TMO_1,	/* state 1 */
	UNICL_TCP_TMO_2,	/* state 2: established, 5 days @HZ=100 */
	UNICL_TCP_TMO_3,	/* state 3 */
	UNICL_TCP_TMO_4,	/* state 4 */
	UNICL_TCP_TMO_5,	/* state 5 */
	UNICL_TCP_TMO_6,	/* state 6: time-wait-ish, 10 s */
	UNICL_TCP_TMO_7,	/* state 7 */
};

/*
 * TCP transition table (.rodata+0xd0): row = dir*5 + event,
 * column = current state (0..7).  8 is the invalid/dead marker.
 * Events: 0=SYN, 1=FIN, 2=ACK, 3=RST, 4=no flags.
 */
static const u8 tcp_trans[2][5][8] = {
	{ /* dir 0: client -> server */
		{ 2, 1, 2, 3, 2, 2, 2, 2 },	/* SYN */
		{ 5, 4, 2, 5, 4, 5, 6, 5 },	/* FIN */
		{ 1, 1, 2, 1, 4, 5, 6, 7 },	/* ACK */
		{ 6, 6, 2, 6, 6, 5, 6, 6 },	/* RST */
		{ 8, 8, 8, 8, 8, 8, 8, 8 },	/* no flags: invalid */
	},
	{ /* dir 1: server -> client */
		{ 8, 8, 8, 8, 3, 1, 3, 3 },	/* SYN */
		{ 6, 7, 2, 5, 5, 5, 6, 7 },	/* FIN */
		{ 6, 1, 2, 3, 4, 5, 6, 7 },	/* ACK */
		{ 6, 6, 6, 6, 6, 6, 6, 6 },	/* RST */
		{ 8, 8, 8, 8, 8, 8, 8, 8 },	/* no flags: invalid */
	},
};

/*
 * ct_hash - bucket for one tuple half (FUN_00104574).  Vendor mix
 * ported operation-for-operation; returns bucket for the requested
 * direction (the table has ct_buckets buckets per direction).
 */
u32 ct_hash(const struct unicl_ct_tuple *tuple, u32 dir)	/* 0x104574 */
{
	u32 s = unicl_ct_seed - 0x21524105u;
	u32 t = tuple->sport;
	u32 x1 = ((tuple->proto ^ tuple->daddr)) + s;
	u32 x2 = (x1 ^ (t + s)) - (x1 >> 18 | x1 * 0x4000u);
	u32 x3 = ((s + tuple->saddr) ^ x2) - (x2 >> 21 | x2 * 0x800u);
	u32 x4 = (x1 ^ x3) - (x3 >> 7 | x3 * 0x2000000u);
	u32 x5 = (x2 ^ x4) - (x4 >> 16 | x4 * 0x10000u);
	u32 x6 = (x3 ^ x5) - (x5 >> 28 | x5 * 0x10u);
	u32 x7 = (x4 ^ x6) - (x6 >> 18 | x6 * 0x4000u);
	u32 h = (x5 ^ x7) - (x7 >> 8 | x7 * 0x1000000u);

	return h % unicl_ct_buckets + unicl_ct_buckets * dir;
}

/* conntrack_init - allocate the hash table (0x104d00). */
int conntrack_init(u32 max_entries)			/* 0x104d00 */
{
	int i;

	unicl_ct_max = max_entries * 2;
	unicl_ct_buckets = unicl_ct_max / 4;

	unicl_ct_table = vmalloc(array_size(unicl_ct_buckets * 2,
					    sizeof(struct list_head)));
	if (!unicl_ct_table) {
		printk("3unicl: unable to create conntrack_hash\n");
		return -ENOMEM;
	}
	for (i = 0; i < unicl_ct_buckets * 2; i++)
		INIT_LIST_HEAD(&unicl_ct_table[i]);

	spin_lock_bh(&unicl_ct_lock);
	get_random_bytes(&unicl_ct_seed, sizeof(unicl_ct_seed));
	spin_unlock_bh(&unicl_ct_lock);

	printk("unicl: conntrack init done, entries = %u/%u, ram = %u/%u\n",
	       unicl_ct_buckets, unicl_ct_max,
	       unicl_ct_buckets * 2 * (u32)sizeof(struct list_head),
	       unicl_ct_max * (u32)sizeof(struct unicl_ct));
	return 0;
}

/* conntrack_cleanup - free the hash table (0x104dc8). */
void conntrack_cleanup(void)				/* 0x104dc8 */
{
	struct list_head *table;

	spin_lock_bh(&unicl_ct_lock);
	if (unicl_ct_count != 0) {
		printk("3conntrack_cleanup BUG: table is not empty (%d entries)!\n",
		       unicl_ct_count);
		unicl_ct_count = 0;
	}
	table = unicl_ct_table;
	unicl_ct_table = NULL;
	spin_unlock_bh(&unicl_ct_lock);

	if (table)
		vfree(table);
}

/* init_conn_tuple - tuple from an IP header (0x104714). */
void init_conn_tuple(const u8 *iph, struct unicl_ct_tuple *tuple)	/* 0x104714 */
{
	const struct iphdr *hdr = (const struct iphdr *)iph;

	tuple->saddr = hdr->saddr;
	tuple->daddr = hdr->daddr;
	tuple->proto = hdr->protocol;
	if (hdr->protocol == IPPROTO_TCP ||
	    hdr->protocol == IPPROTO_UDP) {
		int ihl = hdr->ihl * 4;
		const struct tcphdr *th = (const void *)(iph + ihl);

		tuple->sport = th->source;
		tuple->dport = th->dest;
	} else {
		tuple->sport = 0;
		tuple->dport = 0;
	}
}

/* get_tcp_timeout - per-state timeout in jiffies (0x104ef0). */
unsigned long get_tcp_timeout(struct unicl_ct *ct)	/* 0x104ef0 */
{
	u32 state = ct->state;

	if (state - 1 < 7)
		return tcp_state_tmo[state];
	return 0;
}

/* update_ct_timer - true while the flow is inside its state window. */
bool update_ct_timer(struct unicl_ct *ct)		/* 0x104868 */
{
	unsigned long timeout;

	if (ct->tuple[0].proto == IPPROTO_TCP)
		timeout = get_tcp_timeout(ct);
	else
		timeout = UNICL_CT_TMO_OTHER;

	if ((long)(jiffies - (timeout + ct->last)) < 0) {
		ct->flags &= ~UNICL_CT_F_DEAD;
		mod_timer(&ct->timer, timeout + ct->last);
		return true;
	}
	return false;
}

/* ct_timeout - flow expiry timer callback (0x104958). */
static void ct_timeout(struct timer_list *t)		/* 0x104958 */
{
	struct unicl_ct *ct = container_of(t, struct unicl_ct, timer);

	if (!update_ct_timer(ct)) {
		atomic_inc(&ct->refcount);
		ct->flags |= UNICL_CT_F_DEAD;
		unlock_ct(ct);
	}
}

/*
 * unicl_tcp_seq_fix - apply a pending payload-rewrite delta to one
 * 32-bit TCP field with incremental checksum update (FUN_00104e80).
 * The tracker holds separate deltas for new data and retransmits;
 * mult is +1 for the direction's own sequence and -1 for the peer's
 * acknowledgement.
 */
static void unicl_tcp_seq_fix(struct unicl_ct_seqadj *adj,
			      __be32 *fieldp, __sum16 *checkp, int mult)
{
	__be32 old = *fieldp;
	u32 val = ntohl(old);
	s32 delta;
	__be32 new;

	if ((s32)(adj->last_seq - val) >= 0)
		delta = adj->delta;
	else
		delta = adj->delta2;
	if (!delta)
		return;

	new = htonl(val + delta * mult);
	csum_replace4(checkp, old, new);
	*fieldp = new;
}

/*
 * find_ct_with_lock - lookup by tuple, direction selects orig/reply
 * bucket set (0x10476c).  Returns with the reference taken.
 */
struct unicl_ct *find_ct_with_lock(const struct unicl_ct_tuple *tuple,
				   u32 dir)			/* 0x10476c */
{
	struct unicl_ct *ct = NULL;
	struct list_head *bucket;
	const struct unicl_ct_tuple *t;
	bool match = false;

	spin_lock_bh(&unicl_ct_lock);
	if (unicl_ct_table) {
		bucket = &unicl_ct_table[ct_hash(tuple, dir)];
		/*
		 * ADAPTED: list_for_each_entry() needs a member name at
		 * compile time, so the vendor's dir-dependent member
		 * selection becomes two separate walks.  Both share the
		 * same match test through @match.
		 */
		if (dir) {
			list_for_each_entry(ct, bucket, reply_hash) {
				t = &ct->tuple[dir];
				if (t->daddr == tuple->daddr &&
				    t->saddr == tuple->saddr &&
				    t->sport == tuple->sport &&
				    t->dport == tuple->dport &&
				    t->proto == tuple->proto) {
					match = true;
					break;
				}
			}
		} else {
			list_for_each_entry(ct, bucket, orig_hash) {
				t = &ct->tuple[dir];
				if (t->daddr == tuple->daddr &&
				    t->saddr == tuple->saddr &&
				    t->sport == tuple->sport &&
				    t->dport == tuple->dport &&
				    t->proto == tuple->proto) {
					match = true;
					break;
				}
			}
		}
		if (match) {
			atomic_inc(&ct->refcount);
			spin_unlock_bh(&unicl_ct_lock);
			return ct;
		}
		ct = NULL;
	}
	spin_unlock_bh(&unicl_ct_lock);
	return ct;
}

/*
 * new_conntrack - fresh entry with the reply tuple inverted
 * (0x1049c8).  Returns NULL when the table is full or OOM.
 */
struct unicl_ct *new_conntrack(const struct unicl_ct_tuple *tuple,
			       u32 dir)			/* 0x1049c8 */
{
	struct unicl_ct *ct;

	if (unicl_ct_count >= unicl_ct_max) {
		printk("4new_conntrack: conntrack table full.\n");
		return NULL;
	}

	ct = kzalloc(sizeof(*ct), GFP_ATOMIC);
	if (!ct) {
		printk("3new_conntrack failed: out of memory\n");
		return NULL;
	}

	ct->tuple[dir] = *tuple;
	ct->tuple[dir ^ 1].saddr = tuple->daddr;
	ct->tuple[dir ^ 1].sport = tuple->dport;
	ct->tuple[dir ^ 1].daddr = tuple->saddr;
	ct->tuple[dir ^ 1].dport = tuple->sport;
	ct->tuple[dir ^ 1].proto = tuple->proto;
	atomic_set(&ct->refcount, 0);
	timer_setup(&ct->timer, ct_timeout, 0);
	return ct;
}

/*
 * add_conntrack_with_lock - link a fresh entry into the rule's ct list
 * and both bucket sets (0x104ac8).
 */
bool add_conntrack_with_lock(struct unicl_ct **ctp,
			     struct unicl_rule *rule)	/* 0x104ac8 */
{
	struct unicl_ct *ct = *ctp;
	u32 orig_bucket, reply_bucket;

	if (!ct)
		return false;
	orig_bucket = ct_hash(&ct->tuple[0], 0);
	reply_bucket = ct_hash(&ct->tuple[1], 1);

	spin_lock_bh(&unicl_ct_lock);
	if (!unicl_ct_table) {
		spin_unlock_bh(&unicl_ct_lock);
		printk("4add_conntrack failed: no conntrack table.\n");
		kfree(*ctp);
		*ctp = NULL;
		return false;
	}

	unicl_ct_count++;
	list_add(&ct->entry_ct, &rule->ct_list);
	list_add(&ct->orig_hash, &unicl_ct_table[orig_bucket]);
	list_add(&ct->reply_hash, &unicl_ct_table[reply_bucket]);
	ct->last = jiffies;
	update_ct_timer(ct);
	atomic_inc(&ct->refcount);
	spin_unlock_bh(&unicl_ct_lock);
	return true;
}

/*
 * unlock_ct - drop one reference; a dead entry frees itself when the
 * last reference goes away (0x1048d0).
 */
void unlock_ct(struct unicl_ct *ct)			/* 0x1048d0 */
{
	atomic_dec(&ct->refcount);
	if (!(ct->flags & UNICL_CT_F_DEAD))
		return;

	spin_lock_bh(&unicl_ct_lock);
	if (atomic_read(&ct->refcount) == 0) {
		list_del(&ct->orig_hash);
		list_del(&ct->reply_hash);
		list_del(&ct->entry_ct);
		unicl_ct_count--;
		kfree(ct);
	}
	spin_unlock_bh(&unicl_ct_lock);
}

/* remove_and_unlock_ct - mark dead and drop the reference (0x1049a0). */
void remove_and_unlock_ct(struct unicl_ct *ct, const char *why)
{
	timer_delete_sync(&ct->timer);
	ct->flags |= UNICL_CT_F_DEAD;
	unlock_ct(ct);
}

/*
 * clean_ct_list - drop every conntrack of one rule (0x104bd8).
 * Used when the rule loses its NAT address.
 */
void clean_ct_list(struct list_head *head)		/* 0x104bd8 */
{
	struct unicl_ct *ct;

	spin_lock_bh(&unicl_ct_lock);
	while (!list_empty(head)) {
		ct = list_first_entry(head, struct unicl_ct, entry_ct);
		atomic_inc(&ct->refcount);
		spin_unlock_bh(&unicl_ct_lock);
		remove_and_unlock_ct(ct, "clean_ct_list");
		spin_lock_bh(&unicl_ct_lock);
	}
	spin_unlock_bh(&unicl_ct_lock);
}

/*
 * modify_ct_list - rewrite the NAT address of every conntrack of one
 * rule and rehash both bucket sets (0x104c40).
 */
void modify_ct_list(struct list_head *head, __be32 new_ip)	/* 0x104c40 */
{
	struct unicl_ct *ct;

	spin_lock_bh(&unicl_ct_lock);
	list_for_each_entry(ct, head, entry_ct) {
		u32 ob, rb;

		ct->tuple[0].saddr = new_ip;
		list_del(&ct->orig_hash);
		ob = ct_hash(&ct->tuple[0], 0);
		list_add(&ct->orig_hash, &unicl_ct_table[ob]);

		ct->tuple[1].daddr = new_ip;
		list_del(&ct->reply_hash);
		rb = ct_hash(&ct->tuple[1], 1);
		list_add(&ct->reply_hash, &unicl_ct_table[rb]);
	}
	spin_unlock_bh(&unicl_ct_lock);
}

/*
 * tcp_packet - advance the TCP state machine for one segment
 * (0x104f20).  Returns -1 for invalid headers/transitions (the
 * caller drops the packet), otherwise 0.  *ctp is cleared when the
 * flow was removed.
 */
int tcp_packet(u8 *iph, u32 len, struct unicl_ct **ctp, u32 dir)	/* 0x104f20 */
{
	struct unicl_ct *ct = *ctp;
	struct tcphdr *th;
	u32 ihl = iph[0] & 0xf;
	u32 flags, event, new_state, seen;
	int ret = 0;

	th = (struct tcphdr *)(iph + ihl * 4);
	if ((th->doff + ihl) * 4 > len)
		return -1;

	flags = tcp_flag_byte(th);
	if (flags & TCP_FLAG_RST)
		event = 3;
	else if (flags & TCP_FLAG_SYN)
		event = 0;
	else if (flags & TCP_FLAG_FIN)
		event = 1;
	else if (flags & TCP_FLAG_ACK)
		event = 2;
	else
		event = 4;

	new_state = tcp_trans[dir][event][ct->state];
	if (new_state == 8)
		return -1;

	unicl_tcp_seq_fix(&ct->seqadj[dir], &th->seq, &th->check, 1);
	if (flags & TCP_FLAG_ACK)
		unicl_tcp_seq_fix(&ct->seqadj[dir ^ 1], &th->ack_seq,
				  &th->check, -1);

	seen = ct->flags & UNICL_CT_F_SEEN_REPLY;
	if (!seen && (flags & TCP_FLAG_RST)) {
		remove_and_unlock_ct(ct, "tcp_packet (rst in reply)");
		*ctp = NULL;
		return seen;
	}

	if (ct->state != new_state) {
		ct->state = new_state;
		if (!update_ct_timer(ct)) {
			remove_and_unlock_ct(ct,
					     "tcp_packet (update_ct_timer failed)");
			*ctp = NULL;
			return 0;
		}
	}
	return ret;
}
