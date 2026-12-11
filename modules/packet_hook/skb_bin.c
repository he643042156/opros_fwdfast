// SPDX-License-Identifier: GPL-2.0
/*
 * skb_bin.c - buffer bins and fp_buf <-> skb conversion.
 *
 * Reconstructed from packet_hook.ko:
 *	skb_bin_update_max_len   0x107d00
 *	skb_bin_request          0x108028
 *	skb_bin_release          0x108140
 *	skb_bin_alloc_buffer     0x108448
 *	skb_bin_free_buffer      0x1082e8
 *	FUN_00101de0 (skb -> fp_buf)
 *	FUN_00102150 (fp_buf -> skb)
 *
 * The vendor's implementation was a zero-copy buffer pool shared with the
 * NIC drivers: fp_buf pointed straight at DMA memory and skb->head was
 * attached to it.  The portable reconstruction copies between the fp_buf
 * and a normal skb; this keeps the ABI and all handler semantics while
 * removing the driver-specific ownership rules.
 *
 * The vendor free path is not a plain kfree(): the fast path hands buffers
 * upward at base + 0x40 (driver headroom; alder writes its port tag at
 * base + 0x3f and pulls it back) and the handlers advance the descriptor
 * past VLAN/PPPoE/MPLS/... headers, so a consumer frees an interior
 * pointer.  skb_bin_free_buffer() therefore rounds the address down with
 * skb_bin_state.mask (vendor offset +0x208) before calling kfree().  The
 * vendor sets mask = ksize - 1 of its bin allocation (update_max_len
 * 0x107d00 probes a power-of-two kmalloc and BUGs if ksize is not a power
 * of two); its init probe asks for round_up(0x5ee, 64) + 0x180 = 0x780,
 * which lands in the 2 KiB class, so the initial vendor mask is
 * 2048 - 1 = 0x7ff.
 *
 * This reconstruction pins the same 0x800 granule.  skb_bin_request()
 * clamps the frame length to the fp_buf ABI maximum (16 bits) and the bin
 * allocation is never smaller than 0x800, so every kmalloc request is
 * larger than 1 KiB: kmalloc serves it from a power-of-two size class of
 * at least 2 KiB, and SLUB places such objects at multiples of the class
 * size in a slab aligned to at least the class size.  Every allocation
 * base is therefore 0x800-aligned, masking with ~0x7ff is the identity on
 * an exact base, and an interior offset below 0x800 (the driver tag plus
 * the L2/L3 header pulls) rounds back to the base.
 *
 * The vendor grow path (update_max_len 0x107d00) is reproduced: when a
 * request raises the global class, every other registered netdev is
 * closed, the new class is installed, each online CPU purges and replays
 * its bin, and the closed devices are opened again.  The vendor order is
 * close -> set class -> per-CPU rebuild -> open; the device being
 * requested is never bounced.  dev_close()/dev_open() require RTNL, and
 * every request site in this tree (ndo_open/ndo_stop/ndo_change_l2mtu and
 * traffic_gen's SET_PORT ioctl) holds it.
 */
#include <linux/module.h>
#include <linux/slab.h>
#include <linux/skbuff.h>
#include <linux/netdevice.h>
#include <linux/workqueue.h>
#include <linux/irqflags.h>
#include <linux/sched.h>
#include <linux/string.h>
#include <net/net_namespace.h>
#include "packet_hook.h"

/* Maximum frame the bin will allocate (jumbo frame plus headroom). */
#define SKB_BIN_MAX_LEN		(SKB_WITH_OVERHEAD(65536) + 0x180)

/*
 * Initial bin allocation size.  The vendor's update_max_len(0) probe asks
 * for round_up(0x5ee, 64) + 0x180 = 0x780, kmalloc serves that from the
 * 2 KiB class (ksize 2048), and the vendor records max_len = ksize - 0x180
 * = 0x680.  Requesting the class size itself makes the class choice
 * explicit: skb_bin_max_len is the kmalloc request and skb_bin_state.max_len
 * is the frame capacity (skb_bin_max_len - 0x180), exactly the vendor
 * numbers.
 */
#define SKB_BIN_MIN_LEN		0x800

/*
 * Free-path rounding granule.  The vendor's mask is ksize - 1 and the
 * arithmetic below is only valid for pointers inside an allocation that is
 * aligned to the granule.  Keep the mask fixed at the smallest allowed
 * class: even though the grow path now bounces the registered netdevs,
 * the port's ABI also carries name-only requests (traffic_gen) that have
 * no net_device to bounce, and in-flight buffers of an older class can
 * survive the transition, so only the smallest granule is correct for all
 * of them.
 */
#define SKB_BIN_GRANULE		0x800UL
#define SKB_BIN_MASK		(SKB_BIN_GRANULE - 1)

/*
 * fp_buf stores the frame length in 16 bits (bits 63:48 of the word), so
 * no representable frame is longer than 0xffff.  Clamping the request to
 * that value keeps len + 0x180 from overflowing and preserves the vendor
 * class choice for the largest caller (traffic_gen requests 65536; the
 * clamp still rounds to the same 0x10180 kmalloc request).
 */
#define SKB_BIN_MAX_REQ_LEN	0xffffU

/*
 * Per-name request registry (vendor skb_bin_state.iface[] semantics).
 *
 * The vendor's 32-entry table is keyed by struct net_device pointer:
 * skb_bin_request() records {dev, len}, skb_bin_release() clears the entry,
 * and skb_bin_update_max_len() (0x107d00) recomputes the maximum, closes
 * every *other* registered device while it rebuilds the per-CPU bins and
 * opens it again afterwards.  The recomputation is grow-only: when the new
 * maximum does not exceed the current class the function returns early, so
 * a release never lowers the global class.
 *
 * This port's public ABI (fwdfast.h) passes interface names, and its
 * skb_bin has no allocation pool (every caller allocates from the current
 * global class), so the table is keyed by a copied name.  Growth still
 * reproduces the vendor close/rebuild/open order: a registered name is
 * resolved back to its net_device with dev_get_by_name() and bounced.
 * Name-only requests (traffic_gen) have no net_device and are skipped
 * with the same tolerance as an unknown release.  The observable
 * request/release/grow semantics are kept:
 *
 *   request(name, len): register or refresh len; grow the class if the
 *                       maximum of all registered lengths needs it
 *   release(name):      drop the entry; the class is never lowered
 *
 * Deliberate safety deviations from the vendor (which BUG_ONs at 0x800):
 *   - a repeated request for a registered name updates the entry instead
 *     of trapping: this tree's en7581 MTU-change paths legitimately ask
 *     again with a new size
 *   - releasing an unknown name warns and returns
 *   - a name-only registration (traffic_gen) has no net_device, so the
 *     grow path skips its close/open bounce
 *   - a request that arrives re-entrantly while a bounce is running is
 *     handled tolerantly (an equal-size request returns silently like the
 *     vendor; a different size is logged and recorded, not BUG_ON)
 */
#define SKB_BIN_IFACES		32
#define SKB_BIN_NAME_LEN	IFNAMSIZ

struct skb_bin_req {
	char	name[SKB_BIN_NAME_LEN];
	u32	len;
};

static DEFINE_MUTEX(skb_bin_lock);
static struct skb_bin_req skb_bin_reqs[SKB_BIN_IFACES];

static unsigned int skb_bin_req_max_locked(void)
{
	unsigned int max = 0x5ee;	/* vendor floor (update_max_len) */
	int i;

	for (i = 0; i < SKB_BIN_IFACES; i++) {
		if (!skb_bin_reqs[i].name[0])
			continue;
		if (skb_bin_reqs[i].len > max)
			max = skb_bin_reqs[i].len;
	}
	return max;
}

static unsigned int skb_bin_max_len = SKB_BIN_MIN_LEN;

/*
 * Vendor resize guard (DAT_0011c7b8) and the per-CPU update work items
 * queued by update_max_len 0x107d00.  skb_bin_resize_owner lets the
 * recursive ndo_stop()/ndo_open() calls made by dev_close()/dev_open()
 * during a bounce take the vendor resize path without re-taking
 * skb_bin_lock (the vendor keys that path off its plain counter; this
 * port serializes with a mutex, so it also records the owner).
 */
static int skb_bin_resize;
static struct task_struct *skb_bin_resize_owner;
static DEFINE_PER_CPU(struct work_struct, skb_bin_max_len_work);

/*
 * Vendor layout (528 bytes): 32 x {dev, len}, max_len at +0x200 and the
 * allocation mask at +0x208.  The definition is shared with the drivers
 * through <fwdfast.h>; the free path below uses mask for address rounding.
 */
struct fp_skb_bin_state skb_bin_state;
EXPORT_SYMBOL_GPL(skb_bin_state);

void *skb_bin_alloc_buffer(int gfp)
{
	/*
	 * skb_bin_max_len is in [SKB_BIN_MIN_LEN, 0x10180] and only grows,
	 * so this request is always > 1 KiB and never wraps: kmalloc returns
	 * an object from a >= 2 KiB power-of-two class, i.e. 0x800-aligned.
	 */
	return kmalloc(skb_bin_max_len, gfp);
}
EXPORT_SYMBOL_GPL(skb_bin_alloc_buffer);

void skb_bin_free_buffer(void *addr)
{
	unsigned long mask = (unsigned long)READ_ONCE(skb_bin_state.mask);

	/*
	 * Vendor semantics: round the (possibly interior) fp_buf address
	 * down to the allocation base before freeing.  An exact base is
	 * 0x800-aligned and passes through unchanged.
	 */
	kfree((void *)((unsigned long)addr & ~mask));
}
EXPORT_SYMBOL_GPL(skb_bin_free_buffer);

/*
 * skb_bin_purge_pcpu - vendor skb_bin_purge_cpu 0x1081f0 for this port's
 * bin layout: drop the per-CPU recycle list.  The port allocates plain
 * kmalloc buffers, so the list is only populated by ABI consumers such as
 * alder_eth; it is still emptied so a class change never leaves buffers
 * of the old class behind.
 */
static void skb_bin_purge_pcpu(void)
{
	struct skb_bin_pcpu *bin = this_cpu_ptr(&per_cpu_skb_bin);
	u32 i, count = READ_ONCE(bin->count);

	for (i = 0; i < count && i < ARRAY_SIZE(bin->free); i++)
		kfree((void *)(unsigned long)READ_ONCE(bin->free[i]));
	WRITE_ONCE(bin->count, 0);
}

/*
 * skb_bin_update_max_len_cpu - vendor skb_bin_update_max_len_cpu 0x1082a0:
 * purge the CPU bin, then adopt the new global class (+0x2034).
 */
static void skb_bin_update_max_len_cpu(struct work_struct *work)
{
	unsigned long flags;

	local_irq_save(flags);
	skb_bin_purge_pcpu();
	WRITE_ONCE(this_cpu_ptr(&per_cpu_skb_bin)->max_len,
		   READ_ONCE(skb_bin_state.max_len));
	local_irq_restore(flags);
}

/* True when the current task is the one running a class change. */
static bool skb_bin_resize_reentrant(void)
{
	return READ_ONCE(skb_bin_resize) &&
	       READ_ONCE(skb_bin_resize_owner) == current;
}

/*
 * skb_bin_grow_locked - vendor skb_bin_update_max_len 0x107d00 growth
 * path, in the vendor order:
 *
 *   1. raise the resize guard and print the new class
 *   2. close every *other* registered netdev (dev_close)
 *   3. install the new class (the fixed 0x7ff mask is kept, see above)
 *   4. queue + flush skb_bin_update_max_len_cpu on every online CPU
 *      (purge the per-CPU bin, adopt the new class)
 *   5. open the devices closed in step 2 (dev_open)
 *   6. drop the resize guard
 *
 * Skipped devices: the requester itself (vendor param_1) and names with
 * no net_device (traffic_gen).  dev_close()/dev_open() require RTNL; every
 * request site in this tree holds it.  The caller holds skb_bin_lock.
 */
static void skb_bin_grow_locked(const char *requester, unsigned int want)
{
	struct net_device *closed[SKB_BIN_IFACES];
	unsigned int new_len = round_up(want, 64);
	int i, cpu, nclosed = 0;

	WRITE_ONCE(skb_bin_resize_owner, current);
	WRITE_ONCE(skb_bin_resize, 1);

	pr_info("skb_bin: max frame length %u\n", new_len);

	/* vendor: close the other registered devices first */
	for (i = 0; i < SKB_BIN_IFACES; i++) {
		struct net_device *dev;

		if (!skb_bin_reqs[i].name[0] ||
		    !strcmp(skb_bin_reqs[i].name, requester))
			continue;
		dev = dev_get_by_name(&init_net, skb_bin_reqs[i].name);
		if (!dev)
			continue;
		pr_info("skb_bin_update_max_len: close %s\n", dev->name);
		dev_close(dev);
		closed[nclosed++] = dev;
	}

	skb_bin_max_len = new_len;
	skb_bin_state.max_len = new_len - 0x180;

	/* vendor: purge and rebuild every online CPU's bin */
	for_each_online_cpu(cpu) {
		struct work_struct *work =
			per_cpu_ptr(&skb_bin_max_len_work, cpu);

		INIT_WORK(work, skb_bin_update_max_len_cpu);
		queue_work_on(cpu, system_wq, work);
	}
	for_each_online_cpu(cpu)
		flush_work(per_cpu_ptr(&skb_bin_max_len_work, cpu));

	/* vendor: reopen what was closed once the bins are consistent */
	for (i = 0; i < nclosed; i++) {
		pr_info("skb_bin_update_max_len: open %s\n", closed[i]->name);
		dev_open(closed[i], NULL);
		dev_put(closed[i]);
	}

	WRITE_ONCE(skb_bin_resize, 0);
	WRITE_ONCE(skb_bin_resize_owner, NULL);
}

void skb_bin_request(const char *ifname, int len)
{
	unsigned int want, max;
	int i;

	/* fp_buf length is 16 bits; reject hostile/overflowing MTUs. */
	if (len < 0)
		len = 0;
	if (len > (int)SKB_BIN_MAX_REQ_LEN)
		len = SKB_BIN_MAX_REQ_LEN;

	if (skb_bin_resize_reentrant()) {
		/*
		 * Recursive call from ndo_stop()/ndo_open() inside a bounce.
		 * The vendor returns silently for an equal-size request while
		 * a resize is in progress and BUGs otherwise; keep the
		 * tolerant equivalent.  The registry is safe to touch: every
		 * request site holds RTNL, so the resize owner is the only
		 * task inside this function.
		 */
		for (i = 0; i < SKB_BIN_IFACES; i++) {
			if (skb_bin_reqs[i].name[0] &&
			    !strcmp(skb_bin_reqs[i].name, ifname))
				break;
		}
		if (i < SKB_BIN_IFACES) {
			if (skb_bin_reqs[i].len == (u32)len)
				return;
			pr_info("skb_bin_request: %s %u->%u during resize\n",
				ifname, skb_bin_reqs[i].len, len);
			skb_bin_reqs[i].len = len;
			return;
		}
		pr_info("skb_bin_request: %s ignored during resize\n",
			ifname);
		return;
	}

	mutex_lock(&skb_bin_lock);

	/* vendor request: refresh a matching entry or take a free slot */
	for (i = 0; i < SKB_BIN_IFACES; i++) {
		if (skb_bin_reqs[i].name[0] &&
		    !strcmp(skb_bin_reqs[i].name, ifname))
			break;
	}
	if (i == SKB_BIN_IFACES) {
		for (i = 0; i < SKB_BIN_IFACES; i++) {
			if (!skb_bin_reqs[i].name[0])
				break;
		}
	}
	if (i == SKB_BIN_IFACES) {
		/*
		 * Vendor table is fixed at 32 entries; keep the class correct
		 * for this request even when it cannot be recorded.
		 */
		pr_warn("skb_bin_request: %s iface table full\n", ifname);
		max = (unsigned int)len;
	} else {
		if (skb_bin_reqs[i].name[0] &&
		    skb_bin_reqs[i].len != (u32)len)
			pr_info("skb_bin_request: %s %u->%u (update)\n",
				ifname, skb_bin_reqs[i].len, len);
		strscpy(skb_bin_reqs[i].name, ifname, SKB_BIN_NAME_LEN);
		skb_bin_reqs[i].len = len;
		max = skb_bin_req_max_locked();
	}
	if ((unsigned int)len > max)
		max = (unsigned int)len;

	want = max + 0x180;
	if (want > skb_bin_max_len)
		skb_bin_grow_locked(ifname, want);

	mutex_unlock(&skb_bin_lock);
}
EXPORT_SYMBOL_GPL(skb_bin_request);

/*
 * skb_bin_release - vendor skb_bin_release 0x108140.
 *
 * Unregister the caller's request.  The vendor then calls
 * skb_bin_update_max_len(0), which recomputes the maximum but never lowers
 * the class (the function returns early when the probe does not exceed the
 * current size), so this path only forgets the entry.
 */
void skb_bin_release(const char *ifname)
{
	int i;

	/*
	 * Vendor: a resize in progress ignores releases.  The slot must
	 * survive the close/open bounce so the requester's own ndo_stop()
	 * does not unregister the device that is being put back.
	 */
	if (skb_bin_resize_reentrant())
		return;

	mutex_lock(&skb_bin_lock);
	for (i = 0; i < SKB_BIN_IFACES; i++) {
		if (skb_bin_reqs[i].name[0] &&
		    !strcmp(skb_bin_reqs[i].name, ifname))
			break;
	}
	if (i == SKB_BIN_IFACES) {
		/* vendor: printk + BUG_ON; keep the port tolerant */
		pr_info("skb_bin_release: %s iface not found\n", ifname);
	} else {
		skb_bin_reqs[i].name[0] = '\0';
		skb_bin_reqs[i].len = 0;
		/* vendor recompute; grow-only, therefore a no-op here */
		(void)skb_bin_req_max_locked();
	}
	mutex_unlock(&skb_bin_lock);
}
EXPORT_SYMBOL_GPL(skb_bin_release);

int skb_bin_init(void)
{
	/*
	 * Invariant behind the fixed 0x7ff mask: the smallest allocation
	 * request must not fit a < 2 KiB kmalloc class, and the granule must
	 * be a power of two.
	 */
	BUILD_BUG_ON(SKB_BIN_MIN_LEN <= 0x400);
	BUILD_BUG_ON(SKB_BIN_GRANULE & SKB_BIN_MASK);

	memset(skb_bin_reqs, 0, sizeof(skb_bin_reqs));
	WRITE_ONCE(skb_bin_resize, 0);
	WRITE_ONCE(skb_bin_resize_owner, NULL);
	skb_bin_max_len = SKB_BIN_MIN_LEN;
	skb_bin_state.max_len = skb_bin_max_len - 0x180;
	skb_bin_state.mask = SKB_BIN_MASK;
	return 0;
}

void skb_bin_exit(void)
{
}

/*
 * fp_buf_to_skb - build an skb from a fast-path buffer and release the
 * source buffer.  The returned skb contains a linear copy of the frame.
 */
struct sk_buff *fp_buf_to_skb(struct net_device *dev, struct fp_buf *fpb)
{
	const void *src = fp_buf_addr(fpb);
	unsigned int len = fp_buf_len(fpb);
	struct sk_buff *skb;

	skb = netdev_alloc_skb(dev, len + NET_SKB_PAD);
	if (!skb) {
		skb_bin_free_buffer((void *)src);
		return NULL;
	}
	skb_reserve(skb, NET_SKB_PAD);
	memcpy(skb_put(skb, len), src, len);
	skb_bin_free_buffer((void *)src);
	return skb;
}

/*
 * skb_to_fp_buf - copy an skb's linear data into a fast-path buffer.
 * The caller owns both the skb and the returned buffer.
 */
int skb_to_fp_buf(struct sk_buff *skb, struct fp_buf *fpb)
{
	void *dst;
	unsigned int len = skb->len;

	if (len == 0 || len > 0xffff)
		return -EMSGSIZE;
	dst = skb_bin_alloc_buffer(GFP_ATOMIC);
	if (!dst)
		return -ENOMEM;
	if (skb_copy_bits(skb, 0, dst, len) < 0) {
		skb_bin_free_buffer(dst);
		return -EFAULT;
	}
	fp_buf_set(fpb, dst, len);
	return 0;
}
