// SPDX-License-Identifier: GPL-2.0-or-later
/*
 * RouterOS bridge2 fast-path glue.
 *
 * Port of the vendor net/bridge/fast_path.c.  It registers two FW-layer
 * handlers with packet_hook:
 *
 *	FP_PRIO_BRIDGE  (14)  fast_path_handler      - L2 bridge lookup
 *	FP_PRIO_FORWARD (13)  fast_forward_handler   - two-port relay shortcut
 *
 * and installs br_dev_fast_path_xmit() as the bridge netdev's
 * ndo_fast_path_xmit(), which is what packet_hook calls when it has a
 * classification result for a frame originated on the bridge device.
 *
 * ADAPTED: in-kernel bridge2 -> module indirection.  The vendor bridge2.ko
 * was a module and linked directly against packet_hook.ko's exported
 * register_fast_path()/fast_path_tx()/...  Our bridge is built into the
 * kernel, so it cannot link a module.  Every packet_hook entry point is
 * therefore resolved lazily through symbol_get() (same pattern as
 * drivers/misc/roscompat/roscompat_fastpath.c) and degrades to a no-op
 * fast path when packet_hook.ko is not loaded.
 */
#include <linux/kernel.h>
#include <linux/module.h>
#include <linux/netdevice.h>
#include <linux/etherdevice.h>
#include <linux/sysfs.h>
#include <linux/kobject.h>
#include <linux/slab.h>
#include <linux/rcupdate.h>
#include <linux/percpu.h>
#include <linux/skbuff.h>
#include <linux/unaligned.h>
#include <linux/ros_fastpath.h>

#include "br_private.h"

/* ADAPTED: 6.18 defines these per-CPU words in net/core/dev.c but does not
 * declare them in a header; the vendor's linux/packet_hook.h did.
 */
DECLARE_PER_CPU(struct net_device *, per_cpu_port);

/* ---------------------------------------------------------------- symbols */

/* packet_hook.ko exports; weak so the kernel still links without it. */
extern int register_fast_path(void *h, struct net_device *dev)
	__attribute__((weak));
extern void unregister_fast_path(void *h, struct net_device *dev)
	__attribute__((weak));
extern int fast_path_tx(struct net_device *dev, struct fp_buf *fpb)
	__attribute__((weak));
extern int fast_path_tx_slow(struct net_device *dev, struct fp_buf *fpb)
	__attribute__((weak));
extern void fast_path_rx_noinvalidate_nostats(struct net_device *dev,
					      struct fp_buf *fpb)
	__attribute__((weak));
extern void packet_hook_send(u32 group, int ifindex, struct sk_buff *skb)
	__attribute__((weak));
extern void custom_packet_hook_rx(struct sk_buff *skb)
	__attribute__((weak));
extern void log_message(const char *fmt, ...)
	__attribute__((weak));

static typeof(register_fast_path) *ph_register_fast_path;
static typeof(unregister_fast_path) *ph_unregister_fast_path;
static typeof(fast_path_tx) *ph_fast_path_tx;
static typeof(fast_path_tx_slow) *ph_fast_path_tx_slow;
static typeof(fast_path_rx_noinvalidate_nostats)
	*ph_fast_path_rx_noinvalidate_nostats;
static typeof(packet_hook_send) *ph_packet_hook_send;
static typeof(custom_packet_hook_rx) *ph_custom_packet_hook_rx;
static typeof(log_message) *ph_log_message;

/* One "got" flag per pointer: symbol_put() is NOT a safe no-op -- it is
 * __symbol_put() -> BUG_ON(!find_symbol()).  A put must therefore only ever
 * run for a symbol whose symbol_get() actually succeeded, which the flags
 * below record exactly.
 */
static bool got_register_fast_path;
static bool got_unregister_fast_path;
static bool got_fast_path_tx;
static bool got_fast_path_tx_slow;
static bool got_fast_path_rx_noinvalidate_nostats;
static bool got_packet_hook_send;
static bool got_custom_packet_hook_rx;
static bool got_log_message;

/* Set once every packet_hook entry point has been resolved. */
static bool br2_resolved;

/* Last resolution attempt, for the negative cache in br2_symbols_get().
 * The boolean exists because jiffies wraps into INITIAL_JIFFIES at boot, so
 * "last_attempt == 0" is not a reliable "never tried" test.
 */
static unsigned long br2_last_attempt;
static bool br2_attempted;

/* symbol_get() is non-sleeping (RCU lookup + try_module_get), so a spinlock
 * serialises a double symbol_get() from two CPUs without ever sleeping.
 */
static DEFINE_SPINLOCK(br2_symbols_lock);

#define BR2_SYM_GET(sym, field, got)					\
	do {								\
		if (!(field)) {						\
			(field) = symbol_get(sym);			\
			if (field)					\
				(got) = true;				\
		}							\
	} while (0)

#define BR2_SYM_PUT(sym, field, got)					\
	do {								\
		if (got) {						\
			symbol_put(sym);				\
			(field) = NULL;					\
			(got) = false;					\
		}							\
	} while (0)

/* Resolve packet_hook.ko's entry points.
 *
 * ADAPTED: this must NOT be called from a packet path.  symbol_get() warns
 * through pr_warn() every time it fails, and packet_hook may legitimately be
 * absent, so calling it per skb would flood dmesg.  It is only reached from
 * br_fast_path_init() (boot) and br2_register_fast_path() (bridge-port add,
 * i.e. after packet_hook has been loaded in the RouterOS boot order).  The
 * data-path wrappers below only ever use the cached pointers.
 *
 * TODO(br2): a bridge whose ports are all configured before packet_hook.ko
 * loads will not pick the fast path up until the next port add/del; add a
 * netdevice-notifier edge here if that order ever matters.
 */
static void br2_symbols_get(void)
{
	unsigned long flags;

	if (br2_resolved)
		return;

	/* Negative cache: a failed lookup warns in __symbol_get(), so retry at
	 * most once a second.  packet_hook.ko may be loaded at any time; this
	 * still notices it within one second without flooding dmesg when the
	 * module is simply not part of the boot.
	 */
	if (br2_attempted &&
	    time_before(jiffies, READ_ONCE(br2_last_attempt) + HZ))
		return;

	spin_lock_irqsave(&br2_symbols_lock, flags);
	if (br2_resolved)
		goto out;
	br2_last_attempt = jiffies;
	br2_attempted = true;

	BR2_SYM_GET(register_fast_path, ph_register_fast_path,
		    got_register_fast_path);
	BR2_SYM_GET(unregister_fast_path, ph_unregister_fast_path,
		    got_unregister_fast_path);
	BR2_SYM_GET(fast_path_tx, ph_fast_path_tx, got_fast_path_tx);
	BR2_SYM_GET(fast_path_tx_slow, ph_fast_path_tx_slow,
		    got_fast_path_tx_slow);
	BR2_SYM_GET(fast_path_rx_noinvalidate_nostats,
		    ph_fast_path_rx_noinvalidate_nostats,
		    got_fast_path_rx_noinvalidate_nostats);
	BR2_SYM_GET(packet_hook_send, ph_packet_hook_send,
		    got_packet_hook_send);
	BR2_SYM_GET(custom_packet_hook_rx, ph_custom_packet_hook_rx,
		    got_custom_packet_hook_rx);
	BR2_SYM_GET(log_message, ph_log_message, got_log_message);

	br2_resolved = ph_register_fast_path && ph_unregister_fast_path &&
		       ph_fast_path_tx && ph_fast_path_tx_slow &&
		       ph_fast_path_rx_noinvalidate_nostats &&
		       ph_packet_hook_send && ph_custom_packet_hook_rx &&
		       ph_log_message;
out:
	spin_unlock_irqrestore(&br2_symbols_lock, flags);
}

static bool br2_fast_path_available(void)
{
	return br2_resolved;
}

static bool br2_xmit_op_wanted;

/* Install/remove .ndo_fast_path_xmit in br_netdev_ops.
 *
 * ADAPTED: the vendor wrote the op statically into br_netdev_ops.  All
 * bridges share that one ops table (br_dev_setup() points every bridge at
 * it), so the op is toggled once for all of them.
 *
 * A built-in bridge can exist before packet_hook.ko is loaded, and
 * packet_hook decides between its ring path and fast_path_tx_regular() by
 * probing this same op (packet_hook/fastpath.c:fast_path_update_stats()), so
 * advertising the op while the module is absent would make every frame take
 * a path that can only return -ENOENT.  The op therefore appears only once
 * all packet_hook entry points resolved.
 */
void br2_set_fast_path_xmit(bool enable)
{
	if (br2_xmit_op_wanted == enable)
		return;
	br2_xmit_op_wanted = enable;

	WRITE_ONCE(br_netdev_ops.ndo_fast_path_xmit,
		   enable ? br_dev_fast_path_xmit : NULL);
}

/* Only called from br_fast_path_exit(); each put is paired exactly with a
 * successful get through its flag, so the BUG_ON in __symbol_put() can never
 * trigger.
 */
static void br2_symbols_put(void)
{
	unsigned long flags;

	spin_lock_irqsave(&br2_symbols_lock, flags);
	BR2_SYM_PUT(register_fast_path, ph_register_fast_path,
		    got_register_fast_path);
	BR2_SYM_PUT(unregister_fast_path, ph_unregister_fast_path,
		    got_unregister_fast_path);
	BR2_SYM_PUT(fast_path_tx, ph_fast_path_tx, got_fast_path_tx);
	BR2_SYM_PUT(fast_path_tx_slow, ph_fast_path_tx_slow,
		    got_fast_path_tx_slow);
	BR2_SYM_PUT(fast_path_rx_noinvalidate_nostats,
		    ph_fast_path_rx_noinvalidate_nostats,
		    got_fast_path_rx_noinvalidate_nostats);
	BR2_SYM_PUT(packet_hook_send, ph_packet_hook_send,
		    got_packet_hook_send);
	BR2_SYM_PUT(custom_packet_hook_rx, ph_custom_packet_hook_rx,
		    got_custom_packet_hook_rx);
	BR2_SYM_PUT(log_message, ph_log_message, got_log_message);
	br2_resolved = false;
	spin_unlock_irqrestore(&br2_symbols_lock, flags);
}

/* ------------------------------------------------------------ indirection */

int br2_register_fast_path(void *handler, struct net_device *dev)
{
	br2_symbols_get();
	if (!ph_register_fast_path)
		return -ENOENT;

	/* packet_hook probes devices for ndo_fast_path_xmit at
	 * NETDEV_REGISTER; a bridge that predates the module gets the op on
	 * its first port add, which is also the first moment a handler can
	 * actually be installed.  Publish the op only when the full set
	 * resolved, so it can never be the sole reason the module picks the
	 * ring path.
	 */
	br2_set_fast_path_xmit(br2_fast_path_available());

	return ph_register_fast_path(handler, dev);
}

void br2_unregister_fast_path(void *handler, struct net_device *dev)
{
	if (!ph_unregister_fast_path)
		return;
	ph_unregister_fast_path(handler, dev);
}

/* The tx/rx wrappers below are data-path code: they must never call
 * br2_symbols_get() (see the comment there).  They only read the pointers
 * cached by br_fast_path_init()/br2_register_fast_path().
 */
int br2_fast_path_tx(struct net_device *dev, struct fp_buf *fpb)
{
	if (!ph_fast_path_tx)
		return -ENOENT;
	return ph_fast_path_tx(dev, fpb);
}

int br2_fast_path_tx_slow(struct net_device *dev, struct fp_buf *fpb)
{
	if (!ph_fast_path_tx_slow)
		return -ENOENT;
	return ph_fast_path_tx_slow(dev, fpb);
}

void br2_fast_path_rx_noinvalidate(struct net_device *dev, struct fp_buf *fpb)
{
	if (!ph_fast_path_rx_noinvalidate_nostats)
		return;
	ph_fast_path_rx_noinvalidate_nostats(dev, fpb);
}

void br2_custom_packet_hook_rx(struct sk_buff *skb)
{
	if (!ph_custom_packet_hook_rx)
		return;
	ph_custom_packet_hook_rx(skb);
}

void br2_packet_hook_send(u32 group, int ifindex, struct sk_buff *skb)
{
	if (!ph_packet_hook_send)
		return;
	ph_packet_hook_send(group, ifindex, skb);
}

/* ------------------------------------------------------------- counters */

DEFINE_PER_CPU(struct br2_fp_counters, br2_fp_state);
struct br2_fp_counters br2_fp_global;

/* SIMPLIFIED: the vendor read packet_hook's per-CPU per_cpu_fp_state and its
 * fp_global, which are module-private percpu objects we cannot address from
 * built-in code.  We keep the same counters locally; the sysfs file below
 * aggregates them.  roscompat.ko's fp_bridge_counter (fed by fwdfast) may
 * own the /sys/kernel name instead; see the tolerant registration.
 */
static void br2_fp_fold(struct br2_fp_counters *dst)
{
	int cpu;

	for_each_possible_cpu(cpu) {
		const struct br2_fp_counters *s =
			per_cpu_ptr(&br2_fp_state, cpu);

		dst->bridge_packets += s->bridge_packets;
		dst->bridge_bytes += s->bridge_bytes;
		dst->forward_packets += s->forward_packets;
		dst->forward_bytes += s->forward_bytes;
	}
}

static void br2_fp_account(unsigned int len, bool forward)
{
	struct br2_fp_counters *fps = this_cpu_ptr(&br2_fp_state);

	if (forward) {
		fps->forward_packets++;
		fps->forward_bytes += len;
	} else {
		fps->bridge_packets++;
		fps->bridge_bytes += len;
	}
}

void br2_sp_rx_inc(struct net_device *dev, unsigned int len)
{
	struct fp_dev_pcpu_stats __percpu *st = dev->fp.stats;

	if (!st)
		return;
	this_cpu_inc(st->sp_rx_packet);
	this_cpu_add(st->sp_rx_byte, len);
}

void br2_sp_tx_inc(struct net_device *dev, unsigned int len)
{
	struct fp_dev_pcpu_stats __percpu *st = dev->fp.stats;

	if (!st)
		return;
	this_cpu_inc(st->sp_tx_packet);
	this_cpu_add(st->sp_tx_byte, len);
}

/* ------------------------------------------------------------- handlers */

#define BR2_FAST_PATH_CONSUMED	((long)-1)

static inline int fp_check_hw(const struct net_bridge_port *p,
			      unsigned int from_switch_group)
{
	return p->switch_group == BR_NOSWITCH ||
	       p->switch_group != from_switch_group;
}

static inline int fp_should_deliver(const struct net_bridge_port *p,
				    const struct net_device *src,
				    unsigned int horizon)
{
	return src != p->dev && p->state == BR_STATE_FORWARDING &&
	       (horizon == BR_NOHORIZON || horizon != p->horizon);
}

/* ndo_fast_path_xmit: the bridge device got a frame from the stack. */
int br_dev_fast_path_xmit(struct net_device *dev, struct fp_buf *fpb)
{
	struct net_bridge *br = netdev_priv(dev);
	struct net_bridge_fdb_entry *fdb;
	struct net_device *dst;

	if (is_multicast_ether_addr(fpb_data(fpb)))
		goto slow_path;
	if (br_opt_get(br, BROPT_VLAN_ENABLED))
		goto slow_path;

	fdb = br_fdb_find_rcu(br, fpb_data(fpb), 0);
	if (!fdb || !fdb->dst)
		goto slow_path;
	if (fdb->dst->state != BR_STATE_FORWARDING)
		goto slow_path;

	dst = fdb->dst->dev;
	if (dst->l2mtu + ETH_HLEN < fpb_len(fpb))
		goto slow_path;

	br2_fp_account(fpb_len(fpb), true);
	return br2_fast_path_tx(dst, fpb);

slow_path:
	return br2_fast_path_tx_slow(dev, fpb);
}

/* Two-port relay shortcut: only frames between the two bridged ports where
 * neither source nor destination is the bridge's own address qualify.
 */
static long fast_forward_handler(struct net_device *dev, struct fp_buf *fpb)
{
	unsigned char *data = fpb_data(fpb);
	struct net_device *dst = dev->fp.forward_dev;
	unsigned int a1 = get_unaligned((unsigned int *)data);
	unsigned short a2 = get_unaligned((unsigned short *)&data[4]);
	unsigned int x;

	if (unlikely(!dst))
		return 0;
	if (unlikely(is_multicast_ether_addr(data)))
		return 0;

	x = *(unsigned int *)dev->fp.dev_addr - a1;
	x |= *(unsigned short *)&dev->fp.dev_addr[4] - a2;
	if (unlikely(!x))
		return 0;

	x = *(unsigned int *)dst->fp.dev_addr - a1;
	x |= *(unsigned short *)&dst->fp.dev_addr[4] - a2;
	if (unlikely(!x))
		return 0;

	if (unlikely(dst->l2mtu + ETH_HLEN < fpb_len(fpb)))
		return 0;

	br2_fp_account(fpb_len(fpb), true);

	return (long)(unsigned long)dst;
}

/* Main L2 bridge fast path.  Returns 0 (not ours), -1 (consumed) or the
 * destination net_device to transmit through. */
static long fast_path_handler(struct net_device *src, struct fp_buf *fpb)
{
	struct ethhdr *eth = (struct ethhdr *)fpb_data(fpb);
	struct net_bridge_port *src_port, *dst_port;
	struct net_bridge_fdb_entry *fdb;
	struct net_bridge *br;
	struct net_device *dst;

	src_port = br_port_get_check_rcu(src);
	if (!src_port || src_port->state != BR_STATE_FORWARDING)
		return 0;

	br = src_port->br;
	if (br_opt_get(br, BROPT_VLAN_ENABLED) || br->dhcp_snooping)
		return 0;

	if (fpb_len(fpb) < ETH_HLEN)
		return 0;
	if (is_multicast_ether_addr(eth->h_dest))
		return 0;

	/* update source */
	rcu_read_lock();
	fdb = br_fdb_find_rcu(br, eth->h_source, 0);
	rcu_read_unlock();
	if (!fdb)
		return 0;
	if (test_bit(BR_FDB_LOCAL, &fdb->flags))
		return 0;

	if (fdb->dst != src_port) {
		fdb->dst = src_port;
		/* Can skip since fdb is dumped periodically; vendor does. */
	}
	if (fdb->updated != jiffies)
		fdb->updated = jiffies;

	if (ether_addr_equal(eth->h_dest, br->dev->fp.dev_addr))
		goto rx;

	rcu_read_lock();
	fdb = br_fdb_find_rcu(br, eth->h_dest, 0);
	rcu_read_unlock();
	if (!fdb)
		return 0;

	if (test_bit(BR_FDB_LOCAL, &fdb->flags)) {
rx:
		/* Frames for the bridge's own address must re-enter the stack
		 * with the receiving port recorded (br_pass_frame_up /
		 * nf_hook_bridge_pre use it).
		 */
		if (likely(!*this_cpu_ptr(&per_cpu_port)))
			*this_cpu_ptr(&per_cpu_port) = src;
		br2_fast_path_rx_noinvalidate(br->dev, fpb);
		*this_cpu_ptr(&per_cpu_port) = NULL;
		br2_fp_account(fpb_len(fpb), false);
		return BR2_FAST_PATH_CONSUMED;
	}
	if (!fdb->dst)
		return 0;

	dst_port = fdb->dst;
	dst = dst_port->dev;

	if (!fp_should_deliver(dst_port, src, src_port->horizon) ||
	    !fp_check_hw(dst_port, src_port->switch_group))
		return 0;

	if (dst->l2mtu + ETH_HLEN < fpb_len(fpb))
		return 0;

	br2_fp_account(fpb_len(fpb), false);

	return (long)(unsigned long)dst;
}

struct br2_fp_handler bridge_fast_path_handle = {
	.handler = fast_path_handler,
	.prio = FP_PRIO_BRIDGE,
};

struct br2_fp_handler bridge_fast_forward_handle = {
	.handler = fast_forward_handler,
	.prio = FP_PRIO_FORWARD,
};

/* ---------------------------------------------------------------- sysfs */

static ssize_t bridge_active_show(struct kobject *kobj,
				  struct kobj_attribute *attr, char *buf)
{
	return sysfs_emit(buf, "%d\n", br2_fast_path_available());
}

static ssize_t bridge_counter_show(struct kobject *kobj,
				   struct kobj_attribute *attr, char *buf)
{
	struct br2_fp_counters sum = { };

	br2_fp_fold(&sum);

	return sysfs_emit(buf, "%llu %llu %llu %llu\n",
			  sum.bridge_packets, sum.bridge_bytes,
			  sum.forward_packets, sum.forward_bytes);
}

static struct kobj_attribute bridge_active_attribute =
	__ATTR(fp_bridge_active, 0664, bridge_active_show, NULL);
static struct kobj_attribute bridge_counter_attribute =
	__ATTR(fp_bridge_counter, 0664, bridge_counter_show, NULL);

static struct attribute *br2_fp_attrs[] = {
	&bridge_active_attribute.attr,
	&bridge_counter_attribute.attr,
	NULL,
};

static struct attribute_group br2_fp_attr_group = {
	.attrs = br2_fp_attrs,
};

/* ADAPTED: vendor call sites pass a NULL-terminated topic id array that only
 * packet_hook's log_message() variant understands.  When the module is not
 * loaded (or was built without the topic arrays) fall back to the plain
 * kernel log through the bridge device-less pr_warn path.
 */
void br_log_message(const unsigned *topics, const char *fmt, ...)
{
	struct va_format vaf;
	va_list args;

	va_start(args, fmt);
	vaf.fmt = fmt;
	vaf.va = &args;

	/* Not a data path, but still called under a ratelimit from br_fdb.c;
	 * read the cached pointer only so a missing packet_hook cannot make
	 * symbol_get() warn here.
	 */
	if (ph_log_message)
		ph_log_message("%pV", &vaf);
	else
		pr_warn("bridge: %pV", &vaf);

	va_end(args);
}

int __init br_fast_path_init(void)
{
	int ret;

	/* packet_hook is normally a module loaded later; this call is a
	 * no-op then and the op appears on the first port add.  If it is
	 * already resident (built-in or initramfs), enable immediately.
	 */
	br2_symbols_get();
	br2_set_fast_path_xmit(br2_fast_path_available());

	/* SIMPLIFIED: roscompat.ko already publishes fp_bridge_active and
	 * fp_bridge_counter (fed from fwdfast) on this kernel.  Create the
	 * group only when the names are free; a duplicate is not an error
	 * for us, the control plane still finds both files.
	 */
	ret = sysfs_create_group(kernel_kobj, &br2_fp_attr_group);
	if (ret)
		pr_info("bridge: fp_bridge sysfs not created (%d), already provided?\n",
			ret);

	return 0;
}

void br_fast_path_exit(void)
{
	br2_set_fast_path_xmit(false);
	sysfs_remove_group(kernel_kobj, &br2_fp_attr_group);
	br2_symbols_put();
}
