// SPDX-License-Identifier: GPL-2.0
/*
 * rps.c - receive packet steering fast-path handler.
 *
 * The vendor registers a priority-1 handler on a device requested through
 * the "fast_path_rps" misc ioctl.  Frames whose flow hash selects another
 * CPU are stolen from the ingress CPU, staged per (source CPU, target CPU)
 * and later moved into a 4096-entry per-target ring.  The target CPU's NAPI
 * poll re-injects every entry through fast_path_rx_noinvalidate_nostats().
 *
 * Reconstructed from packet_hook.ko:
 *	fp_rps_init		0x1233e0
 *	fp_rps_cleanup		0x116128
 *	fp_rps_handler		0x116380
 *	fp_rps_napi_poll	0x1168f0
 *	fp_rps_ioctl		0x116a88
 *	fp_rps_xmit_commit	0x116600
 *	fp_rps_netdev_init	0x116100
 *	fp_rps_exit		0x116bd0
 *	queue flush / commit	0x116338, 0x1168b0, 0x116c0c
 *	napi wake helper	0x116124
 */
#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/netdevice.h>
#include <linux/net_namespace.h>
#include <linux/etherdevice.h>
#include <linux/if_ether.h>
#include <linux/miscdevice.h>
#include <linux/fs.h>
#include <linux/slab.h>
#include <linux/mm.h>
#include <linux/spinlock.h>
#include <linux/rcupdate.h>
#include <linux/smp.h>
#include <linux/interrupt.h>
#include <linux/percpu.h>
#include <linux/bitops.h>
#include <linux/bitmap.h>
#include "packet_hook.h"

#define FP_RPS_MISC_NAME	"fast_path_rps"
#define FP_RPS_NETDEV_NAME	"fp_rps"
#define FP_RPS_RING_ENTRIES	4096u
#define FP_RPS_STAGE_DEPTH	64u
#define FP_RPS_RING_BYTES	(FP_RPS_RING_ENTRIES * sizeof(struct fp_rps_entry))

/* ioctls recovered from fp_rps_ioctl (arg is the ifindex, not a pointer). */
#define FP_RPS_IOCTL_ENABLE	0x40047801
#define FP_RPS_IOCTL_DISABLE	0x40047802
/* Vendor returns this raw negative value (not an errno) when the device
 * lacks ndo_fast_path_xmit. */
#define FP_RPS_UNSUPPORTED	(-1000)

/* One ring slot.  fpb first, exactly like the vendor's 16-byte entry. */
struct fp_rps_entry {
	u64 fpb;
	struct net_device *dev;
};

/*
 * Per-CPU RPS state.
 *
 * Vendor offsets (.data..percpu fp_rps_pcpu): napi at +0x000, csd at
 * +0x1a0, stage pointer array at +0x1c0, stage counts at +0x5c0, pending
 * CPU bitmap at +0x640, ring pointer at +0x650, ring head at +0x680,
 * ring tail at +0x6c0, in-poll flag at +0x6c4, pending counter at +0x6c8,
 * per-target flush lock at +0x6cc.
 */
struct fp_rps_pcpu {
	struct napi_struct napi;
	call_single_data_t csd;
	struct fp_rps_entry *stage[NR_CPUS];
	u8 stage_count[NR_CPUS];
	DECLARE_BITMAP(pending, NR_CPUS);
	u32 head;
	u32 tail;
	u32 in_poll;
	u32 pending_count;
	u32 napi_added;
	spinlock_t flush_lock;
	struct fp_rps_entry *ring;
};

static DEFINE_PER_CPU(struct fp_rps_pcpu, fp_rps_pcpu);

static struct net_device *fp_rps_dev;
static bool fp_rps_netdev_registered;
static bool fp_rps_misc_registered;

static int fp_rps_napi_poll(struct napi_struct *napi, int budget);
static int fp_rps_xmit_commit(struct net_device *dev);

static const struct net_device_ops fp_rps_netdev_ops = {
	.ndo_xmit_commit = fp_rps_xmit_commit,
};

static void fp_rps_netdev_init(struct net_device *dev)
{
	dev->netdev_ops = &fp_rps_netdev_ops;
}

/* Runs on the target CPU through smp_call_function_single_async(). */
static void fp_rps_schedule_napi_poll(void *info)
{
	__napi_schedule(info);
}

static void fp_rps_noop(void *info)
{
}

/*
 * Portable unaligned little-endian loads.  The vendor is an aarch64
 * little-endian module and reads these fields with plain ldr/ldrh.
 */
static inline u16 fp_rps_get16(const u8 *p)
{
	u16 v;

	memcpy(&v, p, sizeof(v));
	return v;
}

static inline u32 fp_rps_get32(const u8 *p)
{
	u32 v;

	memcpy(&v, p, sizeof(v));
	return v;
}

static inline u64 fp_rps_get64(const u8 *p)
{
	u64 v;

	memcpy(&v, p, sizeof(v));
	return v;
}

/*
 * Flow hash recovered from fp_rps_handler 0x116380.
 *
 * The parser walks VLAN tags (up to five), the vendor-specific 0x4305
 * encapsulation and PPPoE sessions, then hashes IPv4 addresses/protocol or
 * the IPv6 address pair and L4 ports.  All constants below are the values
 * the vendor's little-endian halfword loads compare against, i.e. the wire
 * EtherTypes 0x0800, 0x8100, 0x88a8, 0x4305, 0x86dd and 0x8864.
 *
 * ADAPTED: the vendor reads these headers without any length check.  We
 * bound every access with fp_buf_len() so a short or malformed frame can
 * only end up with a less distributed hash, never with an out-of-bounds
 * read.
 */
static u32 fp_rps_hash(const u8 *p, unsigned int len)
{
	unsigned int off = 0;
	unsigned int hash, vlan = 5;
	u16 proto;

	if (len < ETH_HLEN + 4)
		return 0;

	hash = fp_rps_get32(p + 2) ^ fp_rps_get32(p + 10);

	for (;;) {
		if (off + 0x10 > len)
			goto hash_done;
		proto = fp_rps_get16(p + off + 0xc);

		if (proto == 0x0008)			/* wire 0x0800 */
			goto ipv4;
		if (proto == 0x0081 || proto == 0xa888) {	/* 0x8100/0x88a8 */
			hash ^= fp_rps_get32(p + off + 0xc) & 0xff0fffff;
			if (!vlan)
				goto hash_done;
			off += 4;
		} else if (proto == 0x0543) {		/* wire 0x4305 */
			if (p[off + 0xe] != 0x40 || p[off + 0xf] != 0x0f ||
			    !vlan)
				goto hash_done;
			off += 0x18;
		} else if (proto == 0xdd86) {		/* wire 0x86dd */
			u16 nh;

			if (off + 0x16 > len)
				goto hash_done;
			hash ^= fp_rps_get16(p + off + 0x10);
			nh = fp_rps_get16(p + off + 0x14);
			if (nh == 0x2100) {
				off += 8;
				goto ipv4;
			}
			off += 8;
			if (nh != 0x5700)
				goto hash_done;
			goto ipv6;
		} else if (proto == 0x6488) {		/* wire 0x8864 PPPoE */
			u16 ppp;

			if (off + 0x18 > len)
				goto hash_done;
			hash ^= fp_rps_get16(p + off + 0x10);
			ppp = fp_rps_get16(p + off + 0x14);
			if (ppp == 0x2100) {		/* PPP_IP */
				off += 8;
				goto ipv4;
			}
			off += 8;
			if (ppp != 0x5700)		/* PPP_IPV6 */
				goto hash_done;
			goto ipv6;
		} else {
			goto hash_done;
		}
		vlan--;
	}

ipv4:
	if (off + 0x22 > len)
		goto hash_done;
	hash ^= fp_rps_get32(p + off + 0x1a) ^
		fp_rps_get32(p + off + 0x1e);
	if ((p[off + 0x17] == 6 || p[off + 0x17] == 0x11) &&
	    (fp_rps_get16(p + off + 0x14) >> 8) == 0 &&
	    (fp_rps_get16(p + off + 0x14) & 0x1f) == 0) {
		unsigned int l4 = off + 0xe + ((p[off + 0xe] & 0xf) << 2);

		if (l4 + 4 <= len)
			hash ^= fp_rps_get32(p + l4);
	}
	goto hash_done;

ipv6:
	if (off + 0x3a > len)
		goto hash_done;
	{
		u64 a = fp_rps_get64(p + off + 0x16) ^
			fp_rps_get64(p + off + 0x1e);
		u64 b = fp_rps_get64(p + off + 0x26) ^
			fp_rps_get64(p + off + 0x2e);

		hash ^= (u32)(a >> 32) ^ (u32)(b >> 32) ^ (u32)a ^ (u32)b;
		if ((p[off + 0x14] == 6 || p[off + 0x14] == 0x11) &&
		    off + 0x3a <= len)
			hash ^= fp_rps_get32(p + off + 0x36);
	}

hash_done:
	hash ^= hash >> 16;
	hash ^= hash >> 8;
	return hash;
}

/*
 * Move one target CPU's staging slots into that CPU's ring.
 *
 * The vendor serialises flushers with the target's flush lock (+0x6cc),
 * writes ring slots, advances head, and wakes the target NAPI through a
 * pre-initialised per-CPU csd.  Runs with this source CPU's staging array
 * owned exclusively by us (handler/commit are serialised per CPU).
 */
static void fp_rps_flush_target(unsigned int target)
{
	struct fp_rps_pcpu *src = this_cpu_ptr(&fp_rps_pcpu);
	struct fp_rps_pcpu *dst;
	struct fp_rps_entry *ring;
	unsigned int count, i;
	u32 head, tail;
	bool wrote = false;
	unsigned long flags;

	if (target >= nr_cpu_ids)
		return;
	dst = per_cpu_ptr(&fp_rps_pcpu, target);
	if (!dst->ring)
		return;

	count = src->stage_count[target];
	if (!count)
		return;

	ring = dst->ring;
	spin_lock_irqsave(&dst->flush_lock, flags);
	head = READ_ONCE(dst->head);
	tail = READ_ONCE(dst->tail);

	for (i = 0; i < count; i++) {
		struct fp_rps_entry *e = &src->stage[target][i];

		if (head - tail >= FP_RPS_RING_ENTRIES) {
			struct fp_dev_pcpu_stats *st;

			/* vendor bumps queue_stopped_drop for the target dev
			 * on the CPU doing the flush, then frees the buffer. */
			st = this_cpu_ptr(e->dev->fp.stats);
			if (st)
				st->queue_stopped_drop++;
			skb_bin_free_buffer(fp_buf_addr((struct fp_buf *)&e->fpb));
			continue;
		}
		ring[head & (FP_RPS_RING_ENTRIES - 1)] = *e;
		head++;
		wrote = true;
	}

	src->stage_count[target] = 0;
	smp_wmb();
	WRITE_ONCE(dst->head, head);

	if (wrote && napi_schedule_prep(&dst->napi))
		smp_call_function_single_async(target, &dst->csd);
	spin_unlock_irqrestore(&dst->flush_lock, flags);
}

/*
 * Per-CPU commit path (vendor fp_rps_xmit_commit 0x116600 and helpers).
 *
 * The vendor defers this to a per-CPU commit list which the core fast-path
 * code drains; this reconstruction's fastpath core has no such commit
 * hook, so fp_rps_handler() calls this inline after staging a frame.
 * ADAPTED: vendor queued the fp_rps net_device in per_cpu_fp_state and the
 * core called its ndo_xmit_commit later; we keep the same flush/wake logic
 * but run it from the staging site.  The fake fp_rps netdev still exports
 * ndo_xmit_commit so out-of-tree users can drive the commit path.
 */
static void fp_rps_commit(void)
{
	struct fp_rps_pcpu *pcpu = this_cpu_ptr(&fp_rps_pcpu);
	unsigned int target;

	local_bh_disable();
	pcpu->pending_count = 0;
	while ((target = find_first_bit(pcpu->pending, nr_cpu_ids)) < nr_cpu_ids) {
		fp_rps_flush_target(target);
		clear_bit(target, pcpu->pending);
	}
	bitmap_zero(pcpu->pending, NR_CPUS);
	local_bh_enable();
}

static int fp_rps_xmit_commit(struct net_device *dev)
{
	fp_rps_commit();
	return 0;
}

/*
 * Priority-1 handler (vendor 0x116380).
 *
 * Return 0 to let the frame continue on this CPU; return -1 after stealing
 * it into the staging queue for another CPU.
 */
static long fp_rps_handler(struct net_device *dev, struct fp_buf *fpb)
{
	struct fp_rps_pcpu *src = this_cpu_ptr(&fp_rps_pcpu);
	struct fp_rps_entry *e;
	struct fp_rps_pcpu *dst;
	const u8 *p;
	unsigned int len, hash, target;

	/* vendor skips steering while its own NAPI poll is draining */
	if (src->in_poll)
		return 0;

	len = fp_buf_len(fpb);
	if (len < ETH_HLEN)
		return 0;
	p = fp_buf_addr(fpb);

	hash = fp_rps_hash(p, len);
	target = hash % nr_cpu_ids;
	if (target == smp_processor_id())
		return 0;

	dst = per_cpu_ptr(&fp_rps_pcpu, target);
	/* hotplug safety: the vendor assumes every id in nr_cpu_ids is
	 * online; without a ring there is no target NAPI to wake. */
	if (!dst->ring)
		return 0;
	if (src->stage_count[target] >= FP_RPS_STAGE_DEPTH)
		return 0;

	e = &src->stage[target][src->stage_count[target]];
	e->fpb = fpb->buf;
	e->dev = dev;
	src->stage_count[target]++;
	src->pending_count++;
	set_bit(target, src->pending);

	fp_rps_commit();
	return -1;
}

static struct fp_handler fp_rps_handler_obj = {
	.handler = fp_rps_handler,
	.prio = FP_PRIO_RPS,
};

/* NAPI poll on the target CPU (vendor 0x1168f0). */
static int fp_rps_napi_poll(struct napi_struct *napi, int budget)
{
	struct fp_rps_pcpu *rps = this_cpu_ptr(&fp_rps_pcpu);
	u32 tail, head;
	int done = 0;

	head = smp_load_acquire(&rps->head);
	tail = rps->tail;
	rps->in_poll = 1;

	while (done < budget && tail != head) {
		struct fp_rps_entry *e =
			&rps->ring[tail & (FP_RPS_RING_ENTRIES - 1)];

		done++;
		fast_path_rx_noinvalidate_nostats(e->dev,
						  (struct fp_buf *)&e->fpb);
		tail++;
	}

	rps->in_poll = 0;
	WRITE_ONCE(rps->tail, tail);

	if (done < budget)
		napi_complete_done(napi, 0);

	head = smp_load_acquire(&rps->head);
	if (head != tail && napi_schedule_prep(napi))
		__napi_schedule(napi);

	/*
	 * ADAPTED: the vendor also flushes its per-CPU GRO list here and
	 * drains the per-CPU ndo_xmit_commit list.  This reconstruction has
	 * neither a private GRO NAPI nor a core commit list (the RPS commit
	 * runs inline), so there is nothing to do for those two steps.
	 */
	return done;
}

static long fp_rps_ioctl(struct file *file, unsigned int cmd,
			 unsigned long arg)
{
	struct net_device *dev;
	u32 ifindex = (u32)arg;

	switch (cmd) {
	case FP_RPS_IOCTL_ENABLE:
		dev = dev_get_by_index(&init_net, ifindex);
		if (!dev) {
			pr_info("fp_rps_enable: dev not found %d \n", ifindex);
			return -EINVAL;
		}
		if (!dev->netdev_ops || !dev->netdev_ops->ndo_fast_path_xmit) {
			pr_info("fp_rps_enable: fp is not supported on %s \n",
				dev->name);
			dev_put(dev);
			return FP_RPS_UNSUPPORTED;
		}
		pr_info("fp_rps_enable: register rps fp on %s \n", dev->name);
		/* vendor ignores the registration result */
		if (register_fast_path(&fp_rps_handler_obj, dev))
			pr_warn("fp_rps_enable: register_fast_path failed\n");
		dev_put(dev);
		return 0;

	case FP_RPS_IOCTL_DISABLE:
		dev = dev_get_by_index(&init_net, ifindex);
		if (!dev)
			return -EINVAL;
		if (!dev->netdev_ops || !dev->netdev_ops->ndo_fast_path_xmit) {
			dev_put(dev);
			return FP_RPS_UNSUPPORTED;
		}
		unregister_fast_path(&fp_rps_handler_obj, dev);
		dev_put(dev);
		return 0;

	default:
		return -EINVAL;
	}
}

static const struct file_operations fp_rps_fops = {
	.owner		= THIS_MODULE,
	.unlocked_ioctl	= fp_rps_ioctl,
	.compat_ioctl	= fp_rps_ioctl,
};

static struct miscdevice fp_rps_misc = {
	.minor	= MISC_DYNAMIC_MINOR,
	.name	= FP_RPS_MISC_NAME,
	.fops	= &fp_rps_fops,
};

/* Release fp_bufs still parked in rings or staging arrays at teardown. */
static void fp_rps_free_leftovers(void)
{
	int cpu;
	unsigned int i, j;

	for_each_online_cpu(cpu) {
		struct fp_rps_pcpu *rps = per_cpu_ptr(&fp_rps_pcpu, cpu);
		u32 tail, head;

		if (rps->ring) {
			tail = rps->tail;
			head = READ_ONCE(rps->head);
			while (tail != head) {
				struct fp_rps_entry *e =
					&rps->ring[tail &
						   (FP_RPS_RING_ENTRIES - 1)];

				skb_bin_free_buffer(
					fp_buf_addr((struct fp_buf *)&e->fpb));
				tail++;
			}
		}
		for (j = 0; j < nr_cpu_ids; j++) {
			for (i = 0; i < rps->stage_count[j]; i++) {
				struct fp_rps_entry *e = &rps->stage[j][i];

				skb_bin_free_buffer(
					fp_buf_addr((struct fp_buf *)&e->fpb));
			}
			rps->stage_count[j] = 0;
		}
	}
}

static void fp_rps_cleanup(void)
{
	int cpu;
	unsigned int j;

	/* vendor fp_rps_cleanup 0x116128 */
	unregister_fast_path(&fp_rps_handler_obj, NULL);
	synchronize_rcu();
	on_each_cpu(fp_rps_noop, NULL, 1);

	for_each_online_cpu(cpu) {
		struct fp_rps_pcpu *rps = per_cpu_ptr(&fp_rps_pcpu, cpu);

		if (!rps->napi_added)
			continue;
		napi_disable(&rps->napi);
		netif_napi_del(&rps->napi);
		rps->napi_added = 0;
	}

	/* ADAPTED: the vendor frees the ring and staging allocations without
	 * walking them.  We release the fp_bufs still queued there first so
	 * unloading the module cannot leak skb-bin buffers. */
	fp_rps_free_leftovers();

	for_each_online_cpu(cpu) {
		struct fp_rps_pcpu *rps = per_cpu_ptr(&fp_rps_pcpu, cpu);

		for (j = 0; j < nr_cpu_ids; j++) {
			kfree(rps->stage[j]);
			rps->stage[j] = NULL;
		}
		if (rps->ring) {
			free_pages((unsigned long)rps->ring,
				   get_order(FP_RPS_RING_BYTES));
			rps->ring = NULL;
		}
	}

	if (fp_rps_misc_registered) {
		misc_deregister(&fp_rps_misc);
		fp_rps_misc_registered = false;
	}
	if (fp_rps_dev) {
		if (fp_rps_netdev_registered) {
			unregister_netdev(fp_rps_dev);
			fp_rps_netdev_registered = false;
		}
		free_netdev(fp_rps_dev);
		fp_rps_dev = NULL;
	}
}

int fp_rps_init(void)
{
	int cpu, ret;

	if (nr_cpu_ids < 2)
		return 0;

	fp_rps_dev = alloc_netdev_mqs(0, FP_RPS_NETDEV_NAME, NET_NAME_UNKNOWN,
				      fp_rps_netdev_init, 1, 1);
	if (!fp_rps_dev)
		return -EINVAL;

	for_each_online_cpu(cpu) {
		struct fp_rps_pcpu *rps = per_cpu_ptr(&fp_rps_pcpu, cpu);
		unsigned int j;

		memset(rps, 0, sizeof(*rps));
		spin_lock_init(&rps->flush_lock);
		for (j = 0; j < nr_cpu_ids; j++) {
			rps->stage[j] = kzalloc(FP_RPS_STAGE_DEPTH *
						 sizeof(struct fp_rps_entry),
						 GFP_KERNEL);
			if (!rps->stage[j])
				goto err;
		}
		rps->ring = (struct fp_rps_entry *)
			__get_free_pages(GFP_KERNEL | __GFP_ZERO,
					 get_order(FP_RPS_RING_BYTES));
		if (!rps->ring)
			goto err;
		INIT_CSD(&rps->csd, fp_rps_schedule_napi_poll, &rps->napi);
	}

	rtnl_lock();
	ret = register_netdevice(fp_rps_dev);
	rtnl_unlock();
	if (ret) {
		pr_info("fp_rps: register_netdev failed: %d\n", ret);
		goto err;
	}
	fp_rps_netdev_registered = true;

	for_each_online_cpu(cpu) {
		struct fp_rps_pcpu *rps = per_cpu_ptr(&fp_rps_pcpu, cpu);

		netif_napi_add_weight(fp_rps_dev, &rps->napi,
				      fp_rps_napi_poll, NAPI_POLL_WEIGHT);
		napi_enable(&rps->napi);
		rps->napi_added = 1;
	}

	ret = misc_register(&fp_rps_misc);
	if (ret) {
		pr_info("fp_rps: misc_register failed: %d\n", ret);
		goto err;
	}
	fp_rps_misc_registered = true;
	return 0;

err:
	fp_rps_cleanup();
	return -EINVAL;
}

void fp_rps_exit(void)
{
	/* vendor fp_rps_exit 0x116bd0 */
	if (nr_cpu_ids < 2)
		return;
	fp_rps_cleanup();
}
