/* SPDX-License-Identifier: GPL-2.0 */
/*
 * fasttrack.h - shared declarations for the FastTrack engines.
 *
 * fasttrack.c  IPv4 (vendor 0x105aa0 .. 0x106ef0)
 * fasttrack6.c IPv6 (vendor 0x115600 .. 0x116070)
 *
 * The two engines are independent but share the registration pattern: each
 * owns three fast-path priority slots and re-registers them whenever the
 * fasttrack state changes.
 */
#ifndef _PACKET_HOOK_FASTTRACK_H
#define _PACKET_HOOK_FASTTRACK_H

#include <linux/types.h>
#include <linux/jiffies.h>
#include <linux/percpu.h>
#include <linux/skbuff.h>
#include <linux/types.h>
#include "fwdfast.h"

/*
 * Cache freshness stamp.  The vendor stores `jiffies >> 5` in each cache
 * entry and re-resolves when it changes, i.e. a cached route lives at most
 * 32 ticks.  Kept as a macro so the comparison in the cache probes reads
 * the same in both engines.
 */
#define jiffies_to_stamp()	(jiffies_to_int_div(jiffies, 32))

static inline int jiffies_to_int_div(unsigned long j, unsigned int d)
{
	return (int)(j / d);
}

/* Per-CPU packet counters used by both engines. */
struct ft_pcpu_stats {
	u64	rx_packet;
	u64	rx_byte;
	u64	tx_packet;
	u64	tx_byte;
};

/*
 * Counter set a handler charges its fast-forwarded packets to.  The vendor
 * keeps a separate per-CPU pair per handler variant:
 *	fp_ipv4_handler		0x123824/0x123828 -> fp_ipv4_counter
 *	fp_ipv4_ct_handler	0x12382c/0x123830 -> fp_ipv4_ct_counter
 *	fp_ipv6_handler		0x12383c/0x123840 -> fp_ipv6_counter
 *	fp_ipv6_ct_handler	0x123844/0x123848 -> fp_ipv6_ct_counter
 * The local-only handlers do not count.
 */
enum ft_counter {
	FT_CNT_NONE = 0,
	FT_CNT_PLAIN,
	FT_CNT_CT,
};

/* Aggregated value of one counter pair (packets, bytes). */
struct ft_stats_pair {
	u64	packets;
	u64	bytes;
};

/* IPv4 engine */
void fp_ipv4_init(void);
void fp_ipv4_exit(void);
void fp_ipv4_update(void);
void fp_ipv4_update_task(void);
void fp_update_tcp_ct(struct sk_buff *skb);

/* IPv6 engine */
void fp_ipv6_init(void);
void fp_ipv6_exit(void);
void fp_ipv6_update(void);

/*
 * Value sources for the vendor's per-family sysfs statistics:
 * fp_ipv4_active / fp_ipv4_ct_active (and the v6 pair) report whether the
 * handler is registered and not suspended; the counter files report the
 * fast-forwarded packet/byte totals of the matching handler.
 */
struct ft_stats_pair fp_ipv4_stats_get(bool ct);
struct ft_stats_pair fp_ipv6_stats_get(bool ct);
bool fp_ipv4_enabled(void);
bool fp_ipv4_ct_enabled(void);
bool fp_ipv6_enabled(void);
bool fp_ipv6_ct_enabled(void);

/*
 * FastTrack state counters.  RouterOS userspace (and the nft rules that mark
 * connections) call fasttrack_changed_callback()/fasttrack6_changed_callback()
 * in packet_hook/main.c; those forward here so the engines can decide which
 * handlers should be live without keeping a second copy of the counters.
 */
void fp_ipv4_fasttrack_changed(bool local, bool add);
void fp_ipv6_fasttrack_changed(bool local, bool add);

/* Shared change callbacks installed into <linux/ros_fastpath.h> hooks. */
void fp_nf_changed_callback(int add, u8 pf);
void fp_xfrm_changed_callback(int add);
void fp_ptype_all_changed_callback(int add);

#endif /* _PACKET_HOOK_FASTTRACK_H */
