/* SPDX-License-Identifier: GPL-2.0 */
/*
 * vendor_compat.h - 5.6.3 -> 6.18.60 compatibility helpers shared by the
 * reconstructed RouterOS data-plane modules (bridge2, switch, traffic_gen,
 * packet_hook).
 *
 * The vendor kernels are Linux 5.6.3; the target is Linux 6.18.60.  Several
 * helpers the GPL sources call directly were inlined, renamed, gained a
 * "_noprof" twin, or were dropped entirely upstream.  This header keeps the
 * substitutions in one place so the ported files read like the vendor
 * source instead of being littered with 6.18 spellings.
 *
 * Every entry below was checked against the patched tree
 * (/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60) and its
 * Module.symvers; "EXPORTED" comments mean a module may call it directly.
 *
 * NOT here on purpose: printk() is still spelled printk() in 6.18 (the
 * macro in <linux/printk.h> expands to the exported _printk()), and
 * kfree_skb()/consume_skb() are static inline in <linux/skbuff.h> unless
 * CONFIG_TRACEPOINTS is on, in which case consume_skb() is an exported
 * symbol.  Both spellings work for modules in either configuration, so no
 * wrapper is needed.
 */
#ifndef _VENDOR_COMPAT_H
#define _VENDOR_COMPAT_H

#include <linux/types.h>
#include <linux/skbuff.h>
#include <linux/netdevice.h>
#include <linux/percpu.h>
#include <linux/slab.h>
#include <linux/mm.h>
#include <linux/string.h>
#include <linux/printk.h>
#include <linux/rhashtable.h>
#include <linux/percpu_counter.h>
#include <linux/timer.h>

/* ---- allocation ------------------------------------------------------ */
/*
 * 6.18 exports only the "_noprof" entry points used by raw allocators.
 * The _noprof suffix skips the size-profiling instrumentation hooks; it
 * does not change GFP semantics.
 */
#define vendor_kmalloc(size, gfp)		__kmalloc_noprof(size, gfp)
#define vendor_kmem_cache_alloc(c, gfp)		\
	kmem_cache_alloc_noprof(c, gfp)
#define vendor_kmem_cache_alloc_node(c, gfp, node) \
	kmem_cache_alloc_node_noprof(c, gfp, node)

/*
 * kmem_cache_create() is a _Generic() macro in 6.18 taking 4 args (new
 * shape) or 5 (legacy shape with align+ctor).  The vendor sources use the
 * 5-argument form, which the macro still accepts -- no wrapper needed.
 * The symbol a module actually binds to is __kmem_cache_create_args().
 */

/*
 * alloc_percpu_gfp(): __alloc_percpu_gfp() is no longer exported, but the
 * alloc_percpu_gfp()/alloc_percpu() macros in <linux/percpu.h> expand to
 * it in a way the compiler can still bind to the exported
 * pcpu_alloc-style entry.  Use the macros, not the raw symbol.
 */
#define vendor_alloc_percpu(type)		alloc_percpu(type)
#define vendor_alloc_percpu_gfp(type, gfp)	alloc_percpu_gfp(type, gfp)

/* ---- skb ------------------------------------------------------------- */
/*
 * kfree_skb()/consume_skb() are static inline when CONFIG_TRACEPOINTS=n
 * (the case for this kernel); both remain callable from modules either
 * way.  netif_rx_ni() was folded into netif_rx() (BH state is already
 * handled by the caller in 6.18).
 */
#define vendor_netif_rx_ni(skb)			netif_rx(skb)

/* skb_recycle() was removed after 5.6; closest 6.18 equivalent. */
#define vendor_skb_recycle(skb)			kfree_skb(skb)

/* ---- timers ---------------------------------------------------------- */
/* del_timer/del_timer_sync/try_to_del_timer_sync -> timer_delete* (5.15+). */
#define vendor_del_timer(t)			timer_delete(t)
#define vendor_del_timer_sync(t)		timer_delete_sync(t)
#define vendor_try_to_del_timer_sync(t)		timer_delete_sync_try(t)

/* ---- rhashtable ------------------------------------------------------ */
/*
 * rhashtable_init() is a macro over rhashtable_init_noprof() (EXPORTED).
 * The macro in <linux/rhashtable.h> keeps the vendor spelling working.
 */

/* ---- percpu counters ------------------------------------------------- */
/*
 * percpu_counter_init() is a macro over __percpu_counter_init_many()
 * (EXPORTED).  The vendor spelling works unchanged.
 */

/* ---- net device ------------------------------------------------------ */
/*
 * dev_get_iflink() is exported; dev_get_flags()/dev_get_port_parent_id()
 * are not (they are EXPORT_SYMBOL_GPL in this tree, so a GPL module may
 * still use them -- these inlines exist only where the vendor code took
 * the address of the symbol rather than calling it).
 */
static inline unsigned int vendor_dev_flags(const struct net_device *dev)
{
	return dev->flags;
}

#endif /* _VENDOR_COMPAT_H */
