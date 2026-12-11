// SPDX-License-Identifier: GPL-2.0
/*
 * main.c - packet_hook init/exit, netdevice notifier, netlink and sysfs.
 *
 * Reconstructed from packet_hook.ko:
 *	init_module                 0x122700
 *	fp_init                     0x122940
 *	fp_exit                     0x105990
 *	fp_device_changed           0x102b28
 *	fp_allowed_show/store       0x101d08 / 0x104220
 *	fp_dump_show                0x104700
 *	packet_hook_send            0x100f40
 *	packet_hook_send_raw        0x100de0
 *	packet_hook_netlink_rx      0x101000
 *	packet_hook_rx              0x101488
 *	custom_packet_hook_rx       0x101148
 *	netif_receive_try_fp_func   0x1042a8
 */
#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/netdevice.h>
#include <linux/netlink.h>
#include <linux/rtnetlink.h>
#include <linux/sysfs.h>
#include <linux/kobject.h>
#include <linux/etherdevice.h>
#include <linux/if_arp.h>
#include <linux/if_ether.h>
#include <linux/ip.h>
#include <linux/udp.h>
#include <linux/sprintf.h>
#include <linux/ros_fastpath.h>
#include "packet_hook.h"
#include "fasttrack.h"

MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("RouterOS packet_hook fast-path framework (reconstructed)");
MODULE_AUTHOR("RouterOS reverse-engineering project");

struct fp_stuff *fp_stuff_global;
EXPORT_SYMBOL_GPL(fp_stuff_global);

struct sock *ph_nl_sk;
EXPORT_SYMBOL_GPL(ph_nl_sk);

struct fp_global_state fp_global = {
	.buf_mask = FP_BUF_ADDR_EXT,
};
EXPORT_SYMBOL_GPL(fp_global);

DEFINE_PER_CPU(struct fp_state, per_cpu_fp_state);
EXPORT_PER_CPU_SYMBOL_GPL(per_cpu_fp_state);

DEFINE_PER_CPU(struct skb_bin_pcpu, per_cpu_skb_bin);
EXPORT_PER_CPU_SYMBOL_GPL(per_cpu_skb_bin);

u8 pt_state[832] __aligned(64);
EXPORT_SYMBOL_GPL(pt_state);

DEFINE_PER_CPU(u32, per_cpu_id_start);
EXPORT_PER_CPU_SYMBOL_GPL(per_cpu_id_start);

u32 per_cpu_id_count;
EXPORT_SYMBOL_GPL(per_cpu_id_count);

DEFINE_MUTEX(fpb_dump_lock);
EXPORT_SYMBOL_GPL(fpb_dump_lock);

static struct notifier_block fp_notifier;

/* --------------------------------------------------------------------- */
/* sysfs                                                                 */

/*
 * Vendor fp_allowed (packet_hook.ko .data 0x11ab18, 26 rows of 16 bytes):
 * a per-priority u8 "allowed" flag next to an s16 suspend counter.
 * Userspace (nova/bin/net) writes "<prio> <0|1>" for priorities
 * 14/17/18/19/20/21/22; a change calls fast_path_resume() or
 * fast_path_suspend() for that priority and the show side prints
 *	"%u: %u %u\n"   priority, allowed, suspend count
 * for all 26 rows, exactly like the vendor implementation.
 */
static u8 fp_allowed[FP_PRIO_COUNT] = {
	[0 ... FP_PRIO_COUNT - 1] = 1,
};

static ssize_t fp_allowed_show(struct kobject *kobj, struct kobj_attribute *attr,
			       char *buf)
{
	ssize_t len = 0;
	unsigned int prio;

	mutex_lock(&ph_handler_lock);
	for (prio = 0; prio < FP_PRIO_COUNT; prio++)
		len += sysfs_emit_at(buf, len, "%u: %u %d\n", prio,
				     fp_allowed[prio],
				     fp_prio_suspend_count(prio));
	mutex_unlock(&ph_handler_lock);
	return len;
}

static ssize_t fp_allowed_store(struct kobject *kobj, struct kobj_attribute *attr,
				const char *buf, size_t count)
{
	unsigned int prio = 0, val = 0;
	u8 allowed;

	sscanf(buf, "%u %u", &prio, &val);
	if (prio >= FP_PRIO_COUNT)
		return count;

	allowed = val != 0;
	if (allowed != fp_allowed[prio]) {
		fp_allowed[prio] = allowed;
		if (allowed)
			fast_path_resume(prio);
		else
			fast_path_suspend(prio);
	}
	return count;
}

static ssize_t fp_dump_show(struct kobject *kobj, struct kobj_attribute *attr,
			    char *buf)
{
	struct fp_handler *h;
	ssize_t len = 0;
	unsigned int i;

	mutex_lock(&fp_stuff_global->lock);
	len += sysfs_emit_at(buf, len, "handlers %u\n",
			     fp_stuff_global->nr_handlers);
	for (i = 0; i < fp_stuff_global->nr_handlers; i++) {
		h = fp_stuff_global->handlers[i];
		len += sysfs_emit_at(buf, len, "%u %ps\n", h->prio,
				     h->handler);
	}
	mutex_unlock(&fp_stuff_global->lock);
	return len;
}

/*
 * Per-family fast-path statistics, vendor packet_hook.ko:
 *	fp_ipv4_active	fp_ipv4_handler registered and suspend count 0
 *	fp_ipv4_counter	per-CPU fast-forwarded packets/bytes, plain v4
 *	fp_ipv4_ct_active	v4 CT handler state, same rule
 *	fp_ipv4_ct_counter	per-CPU counters of the v4 CT handler
 * and the IPv6 mirror images.  Userspace polls all eight every ~50 ticks.
 */
static ssize_t fp_ipv4_active_show(struct kobject *kobj,
				   struct kobj_attribute *attr, char *buf)
{
	bool active = fp_ipv4_enabled() &&
		      !fp_prio_suspend_count(FP_PRIO_IPV4);

	return sysfs_emit(buf, "%d\n", active ? 1 : 0);
}

static ssize_t fp_ipv4_counter_show(struct kobject *kobj,
				    struct kobj_attribute *attr, char *buf)
{
	struct ft_stats_pair s = fp_ipv4_stats_get(false);

	return sysfs_emit(buf, "%llu %llu\n",
			  (unsigned long long)s.packets,
			  (unsigned long long)s.bytes);
}

static ssize_t fp_ipv4_ct_active_show(struct kobject *kobj,
				      struct kobj_attribute *attr, char *buf)
{
	bool active = fp_ipv4_ct_enabled() &&
		      !fp_prio_suspend_count(FP_PRIO_IPV4_CT);

	return sysfs_emit(buf, "%d\n", active ? 1 : 0);
}

static ssize_t fp_ipv4_ct_counter_show(struct kobject *kobj,
				       struct kobj_attribute *attr, char *buf)
{
	struct ft_stats_pair s = fp_ipv4_stats_get(true);

	return sysfs_emit(buf, "%llu %llu\n",
			  (unsigned long long)s.packets,
			  (unsigned long long)s.bytes);
}

static ssize_t fp_ipv6_active_show(struct kobject *kobj,
				   struct kobj_attribute *attr, char *buf)
{
	bool active = fp_ipv6_enabled() &&
		      !fp_prio_suspend_count(FP_PRIO_IPV6);

	return sysfs_emit(buf, "%d\n", active ? 1 : 0);
}

static ssize_t fp_ipv6_counter_show(struct kobject *kobj,
				    struct kobj_attribute *attr, char *buf)
{
	struct ft_stats_pair s = fp_ipv6_stats_get(false);

	return sysfs_emit(buf, "%llu %llu\n",
			  (unsigned long long)s.packets,
			  (unsigned long long)s.bytes);
}

static ssize_t fp_ipv6_ct_active_show(struct kobject *kobj,
				      struct kobj_attribute *attr, char *buf)
{
	bool active = fp_ipv6_ct_enabled() &&
		      !fp_prio_suspend_count(FP_PRIO_IPV6_CT);

	return sysfs_emit(buf, "%d\n", active ? 1 : 0);
}

static ssize_t fp_ipv6_ct_counter_show(struct kobject *kobj,
				       struct kobj_attribute *attr, char *buf)
{
	struct ft_stats_pair s = fp_ipv6_stats_get(true);

	return sysfs_emit(buf, "%llu %llu\n",
			  (unsigned long long)s.packets,
			  (unsigned long long)s.bytes);
}

static struct kobj_attribute fp_allowed_attr =
	__ATTR(fp_allowed, 0664, fp_allowed_show, fp_allowed_store);
static struct kobj_attribute fp_dump_attr =
	__ATTR(fp_dump, 0664, fp_dump_show, NULL);
static struct kobj_attribute fp_ipv4_active_attr =
	__ATTR(fp_ipv4_active, 0664, fp_ipv4_active_show, NULL);
static struct kobj_attribute fp_ipv4_counter_attr =
	__ATTR(fp_ipv4_counter, 0664, fp_ipv4_counter_show, NULL);
static struct kobj_attribute fp_ipv4_ct_active_attr =
	__ATTR(fp_ipv4_ct_active, 0664, fp_ipv4_ct_active_show, NULL);
static struct kobj_attribute fp_ipv4_ct_counter_attr =
	__ATTR(fp_ipv4_ct_counter, 0664, fp_ipv4_ct_counter_show, NULL);
static struct kobj_attribute fp_ipv6_active_attr =
	__ATTR(fp_ipv6_active, 0664, fp_ipv6_active_show, NULL);
static struct kobj_attribute fp_ipv6_counter_attr =
	__ATTR(fp_ipv6_counter, 0664, fp_ipv6_counter_show, NULL);
static struct kobj_attribute fp_ipv6_ct_active_attr =
	__ATTR(fp_ipv6_ct_active, 0664, fp_ipv6_ct_active_show, NULL);
static struct kobj_attribute fp_ipv6_ct_counter_attr =
	__ATTR(fp_ipv6_ct_counter, 0664, fp_ipv6_ct_counter_show, NULL);

static struct attribute *fp_attrs[] = {
	&fp_dump_attr.attr,
	&fp_allowed_attr.attr,
	NULL,
};

static struct attribute *fp_ipv4_attrs[] = {
	&fp_ipv4_active_attr.attr,
	&fp_ipv4_counter_attr.attr,
	&fp_ipv4_ct_active_attr.attr,
	&fp_ipv4_ct_counter_attr.attr,
	NULL,
};

static struct attribute *fp_ipv6_attrs[] = {
	&fp_ipv6_active_attr.attr,
	&fp_ipv6_counter_attr.attr,
	&fp_ipv6_ct_active_attr.attr,
	&fp_ipv6_ct_counter_attr.attr,
	NULL,
};

static const struct attribute_group fp_attr_group = {
	.attrs = fp_attrs,
};

static const struct attribute_group fp_ipv4_attr_group = {
	.attrs = fp_ipv4_attrs,
};

static const struct attribute_group fp_ipv6_attr_group = {
	.attrs = fp_ipv6_attrs,
};

/* --------------------------------------------------------------------- */
/* netdevice notifier                                                    */

static int fp_device_changed(struct notifier_block *nb, unsigned long event,
			     void *ptr)
{
	struct net_device *dev = netdev_notifier_info_to_dev(ptr);
	struct fp_dev *fpd;

	switch (event) {
	case NETDEV_REGISTER:
		if (!fp_dev_create(dev))
			pr_warn("fp: cannot allocate state for %s\n", dev->name);
		break;
	case NETDEV_UNREGISTER:
		fp_dev_destroy(dev);
		break;
	case NETDEV_CHANGEADDR:
	case NETDEV_PRE_UP:
		fpd = fp_dev_lookup(dev);
		if (fpd)
			ether_addr_copy(fpd->dev_addr, dev->dev_addr);
		break;
	case NETDEV_GOING_DOWN:
		fpd = fp_dev_lookup(dev);
		if (fpd)
			WRITE_ONCE(fpd->xmit, fast_path_tx_regular);
		break;
	default:
		break;
	}
	return NOTIFY_DONE;
}

/* --------------------------------------------------------------------- */
/* netlink                                                               */

void packet_hook_send_raw(u32 group, u32 id, struct sk_buff *skb)
{
	struct sk_buff *nskb;
	__be32 *hdr;
	void *start;
	int start_off;
	int len;

	if (!ph_nl_sk || !netlink_has_listeners(ph_nl_sk, group))
		return;
	if (!skb || !skb->data)
		return;
	start = skb->data;
	/*
	 * Vendor 0x100de0 payload start (disassembly: ldrh mac_header at
	 * skb+0xbe, ldrh network_header at skb+0xbc, ldr features at dev+0x218
	 * and tst #0x10): when the skb carries a proper 14-byte Ethernet
	 * header (network_header - mac_header == ETH_HLEN) and the device does
	 * not advertise NETIF_F_IPV6_CSUM, the broadcast starts at the MAC
	 * header, so userspace receives the complete L2 frame.  Otherwise it
	 * starts at the network header.  The DHCP daemons parse the L2 frame
	 * (dhcp FUN_00046d5c reads the IPv4 header at frame + 0xe), so the L2
	 * start is required for DHCP service.
	 */
	if (skb_mac_header_was_set(skb) &&
	    skb_network_header(skb) - skb_mac_header(skb) == ETH_HLEN) {
		if (skb->dev && (skb->dev->features & NETIF_F_IPV6_CSUM))
			start = skb_network_header(skb);
		else
			start = skb_mac_header(skb);
	} else if (skb->dev && (skb->dev->features & NETIF_F_IPV6_CSUM)) {
		start = skb_network_header(skb);
	}
	start_off = (int)((u8 *)start - skb->data);
	if (start_off >= (int)skb->len)
		return;
	len = (int)skb->len - start_off;
	if (len <= 0)
		return;
	nskb = alloc_skb(len + 8, GFP_ATOMIC);
	if (!nskb)
		return;
	hdr = skb_put(nskb, 8);
	hdr[0] = group == 5 ? (id | 0x80000000U) : id;
	hdr[1] = 0;
	if (skb_copy_bits(skb, start_off, skb_put(nskb, len), len) < 0) {
		kfree_skb(nskb);
		return;
	}
	netlink_broadcast(ph_nl_sk, nskb, 0, group, GFP_ATOMIC);
}
EXPORT_SYMBOL_GPL(packet_hook_send_raw);

void packet_hook_send(u32 group, int ifindex, struct sk_buff *skb)
{
	packet_hook_send_raw(group, ifindex, skb);
}
EXPORT_SYMBOL_GPL(packet_hook_send);

/*
 * NETLINK 27 injection (vendor packet_hook_netlink_rx 0x101000).
 *
 * Frame contract: a native-endian {u32 ifindex; u32 priority} header
 * followed by the complete L2 frame.  The vendor looks the device up with
 * the raw ifindex word, consumes the header, copies the priority word into
 * skb->priority and transmits the frame with the network header positioned
 * after the Ethernet header (0xbc = headroom + 14 for ARPHRD_ETHER, plain
 * headroom otherwise).
 *
 * ADAPTED: the vendor hardcodes skb->protocol = htons(ETH_P_IP) (store of 8
 * at sk_buff +0xb8).  That breaks injection of anything but IPv4, so the
 * EtherType is taken from the frame when it is a real Ethernet frame and
 * only falls back to ETH_P_IP for non-Ethernet devices, which matches the
 * vendor's fallback framing.
 */
static void packet_hook_netlink_rx(struct sk_buff *skb)
{
	struct net_device *dev;
	u32 *hdr;
	u32 ifindex, priority;
	int len;

	if (skb->len < 8)
		return;
	hdr = (u32 *)skb->data;
	ifindex = hdr[0];
	priority = hdr[1];
	len = skb->len - 8;
	dev = dev_get_by_index(&init_net, ifindex);
	if (!dev) {
		pr_info("packet_hook: inject on nonexisting dev: %u\n", ifindex);
		return;
	}
	if (len > 0) {
		struct sk_buff *nskb = netdev_alloc_skb(dev, len + NET_SKB_PAD);

		if (nskb) {
			skb_reserve(nskb, NET_SKB_PAD);
			skb_copy_bits(skb, 8, skb_put(nskb, len), len);
			nskb->dev = dev;
			nskb->priority = priority;
			if (dev->type == ARPHRD_ETHER && len >= ETH_HLEN) {
				nskb->protocol =
					*(__be16 *)(nskb->data + 2 * ETH_ALEN);
				skb_reset_mac_header(nskb);
				skb_set_network_header(nskb, ETH_HLEN);
			} else {
				nskb->protocol = htons(ETH_P_IP);
				skb_set_network_header(nskb, 0);
			}
			dev_queue_xmit(nskb);
		}
	}
	dev_put(dev);
}

/* --------------------------------------------------------------------- */
/* packet_type / fast path entry points                                  */

static void netif_receive_try_fp_func(struct sk_buff *skb);


/*
 * NETLINK 27 RX taps - reconstructed from packet_hook.ko FUN_0010117c
 * (0x10117c), which the vendor reaches from packet_hook_rx (0x101488)
 * through custom_packet_hook_rx (0x101148) -> FUN_00101550 (0x101550) ->
 * FUN_00101480 (0x101480).
 *
 * The vendor forwards RouterOS control-plane IPv4/UDP datagrams to the
 * userspace daemon groups of NETLINK protocol 27:
 *	dport 5678  MNDP                     -> group 2
 *	dport 20561 RoMON (payload[1] 0/4/5) -> group 1
 *	dport 67    DHCPv4 client -> server  -> group 3
 *	dport 68    DHCPv4 server -> client  -> group 3
 * The DHCP daemons (/pckg/dhcp/nova/bin/dhcp and its dhcpclient argv0)
 * bind nl_groups=0x4, i.e. group 3, and expect the complete L3 datagram
 * behind the 8-byte {ifindex, priority} prefix produced by
 * packet_hook_send_raw().
 *
 * The vendor additionally emits group 5 (header id high bit set) for a
 * DHCP request whose 5.6.3 sk_buff +0x87 bit1 is set.  That sk_buff field
 * has not been identified yet (待证); group 5 has no DHCP listener, so the
 * omission does not affect DHCP service.
 *
 * ADAPTED: headers are parsed with skb_header_pointer() instead of the
 * vendor skb_clone()/pskb_pull_tail() sequence, so this receive path never
 * modifies or consumes the caller skb.  packet_hook_send_raw() copies the
 * L3 payload exactly like the vendor helper.
 */
static void fp_packet_hook_udp_tap(struct sk_buff *skb)
{
	struct iphdr iph_buf;
	struct udphdr udph_buf;
	const struct iphdr *iph;
	const struct udphdr *udph;
	unsigned int ihl;
	u8 p1_buf, *p1;
	int net_off;

	if (!skb || !skb->dev || skb->len < 0x1c)
		return;
	if (skb->protocol != htons(ETH_P_IP))
		return;
	net_off = skb_network_offset(skb);
	iph = skb_header_pointer(skb, net_off, sizeof(iph_buf), &iph_buf);
	if (!iph || iph->version != 4 || iph->protocol != IPPROTO_UDP)
		return;
	ihl = (unsigned int)iph->ihl * 4;
	if (ihl < sizeof(struct iphdr))
		return;
	udph = skb_header_pointer(skb, net_off + ihl, sizeof(udph_buf),
				  &udph_buf);
	if (!udph)
		return;
	switch (ntohs(udph->dest)) {
	case 5678:			/* MNDP neighbour discovery */
		packet_hook_send(2, skb->dev->ifindex, skb);
		break;
	case 20561:			/* RoMON */
		p1 = skb_header_pointer(skb,
					net_off + ihl + sizeof(udph_buf) + 1,
					1, &p1_buf);
		if (p1 && skb_mac_header_was_set(skb) &&
		    skb->data - skb_mac_header(skb) == ETH_HLEN &&
		    (*p1 == 0 || *p1 == 4 || *p1 == 5))
			packet_hook_send(1, skb->dev->ifindex, skb);
		break;
	case 67:			/* DHCPv4 client -> server */
	case 68:			/* DHCPv4 server -> client */
		packet_hook_send(3, skb->dev->ifindex, skb);
		break;
	default:
		break;
	}
}

static int packet_hook_rx(struct sk_buff *skb, struct net_device *dev,
			  struct packet_type *pt, struct net_device *orig_dev)
{
	/* ETH_P_ALL observer: the fast path itself is driven by drivers or
	 * by netif_receive_try_fp (when the kernel provides a call site).
	 * Vendor 0x101488 also runs the NETLINK 27 userspace packet tap.
	 *
	 * deliver_skb() hands this packet_type handler its own reference
	 * (refcount_inc before the call), so it must be consumed here.
	 * Vendor 0x101488 balances it with refcount_dec(&skb->users) after
	 * custom_packet_hook_rx(); our copy-only tap takes no extra
	 * reference, so consume_skb() drops exactly the delivered one.
	 * Do not drop a reference in custom_packet_hook_rx(): that caller
	 * (bridge2) owns and frees its own reference. */
	fp_packet_hook_udp_tap(skb);
	consume_skb(skb);
	return 0;
}

void custom_packet_hook_rx(struct sk_buff *skb)
{
	struct fp_buf fpb;
	struct net_device *dev = skb->dev;

	if (!dev || skb->len < 0x1c)
		return;
	fp_packet_hook_udp_tap(skb);
	if (skb_to_fp_buf(skb, &fpb) < 0)
		return;
	/*
	 * WP10: ownership fix (BR-03 double free).  The bridge2 caller
	 * (br_handle_frame default/STP branch) keeps its own reference to
	 * @skb and frees it right after this call.  The vendor function is
	 * reference-balanced: it takes a reference (skb_get) before working
	 * on the skb and releases it at the end, so it never steals the
	 * caller's reference.  The old reconstruction called consume_skb()
	 * here with no matching skb_get(), dropping the caller's reference
	 * and making br_handle_frame's kfree_skb_reason() a double free
	 * (SLUB BUG_ON(object == fp) in set_freepointer).  The re-injection
	 * below uses an independent skb_to_fp_buf() copy, so the caller's
	 * skb must stay alive until it returns.
	 */
	fast_path_rx_noinvalidate_nostats(dev, &fpb);
}
EXPORT_SYMBOL_GPL(custom_packet_hook_rx);

static void netif_receive_try_fp_func(struct sk_buff *skb)
{
	struct net_device *dev = skb->dev;
	struct fp_buf fpb;

	if (!dev)
		return;
	if (skb_to_fp_buf(skb, &fpb) < 0)
		return;
	consume_skb(skb);
	fast_path_rx_noinvalidate_nostats(dev, &fpb);
}

/*
 * Vendor init_module (0x122700) registers this packet_type for
 * htons(ETH_P_IP): .data 0x11a888 holds 8 (little-endian u16) and
 * 0x11a898 holds packet_hook_rx (0x101488).  The IPv4-only registration
 * is also why the vendor RX tap does not test the EtherType.
 *
 * ADAPTED: the former ETH_P_ALL registration never took effect on 6.18 -
 * ptype_head() rejects an ETH_P_ALL packet_type that has neither a device
 * nor an af_packet_net (it returns NULL, so dev_add_pack() warns and
 * drops the handler).
 */
static struct packet_type ph_packet_type __read_mostly = {
	.type = htons(ETH_P_IP),
	.func = packet_hook_rx,
};

/*
 * Slow-path handler: reinjects frames no earlier handler claimed.
 *
 * Priority 0x17 (23) is the vendor value, recovered from the struct
 * fp_handler object in packet_hook.ko's .data (see
 * tools/scan_handler_prios.py).  It must stay the LAST handler in the low
 * half: the vendor table is one-handler-per-priority and reserves 1..25,
 * with 0x19 (sniffer_tx_handler) above it in the same half.
 */
static long fp_rx_slow_handler(struct net_device *dev, struct fp_buf *fpb)
{
	fast_path_rx_slow(dev, fpb);
	return -1;
}

static struct fp_handler fp_rx_slow = {
	.handler = fp_rx_slow_handler,
	.prio = FP_PRIO_RX_SLOW,
};

/* --------------------------------------------------------------------- */
/* FastTrack change notifications                                        */

static atomic_t fp_fasttrack_count = ATOMIC_INIT(0);
static atomic_t fp_fasttrack6_count = ATOMIC_INIT(0);

void fasttrack_changed_callback(int add)
{
	int v = atomic_add_return(add, &fp_fasttrack_count);

	if (v < 2 && v > -2)
		fp_ipv4_fasttrack_changed(false, add > 0);
}
EXPORT_SYMBOL_GPL(fasttrack_changed_callback);

void fasttrack6_changed_callback(int add)
{
	int v = atomic_add_return(add, &fp_fasttrack6_count);

	if (v < 0) {
		atomic_set(&fp_fasttrack6_count, 0);
		v = 0;
	}
	if (v <= 1)
		fp_ipv6_fasttrack_changed(false, add > 0);
}
EXPORT_SYMBOL_GPL(fasttrack6_changed_callback);

/* --------------------------------------------------------------------- */
/* init/exit                                                             */

static int fp_core_init(void)
{
	fp_stuff_global = kzalloc(sizeof(*fp_stuff_global), GFP_KERNEL);
	if (!fp_stuff_global)
		return -ENOMEM;
	mutex_init(&fp_stuff_global->lock);
	INIT_LIST_HEAD(&fp_stuff_global->dev_list);
	fp_stuff_global->net = &init_net;

	if (register_fast_path(&fp_rx_slow, NULL))
		pr_warn("fp: cannot register slow-path handler\n");

	WRITE_ONCE(netif_receive_try_fp, netif_receive_try_fp_func);
	return 0;
}

static void fp_core_exit(void)
{
	WRITE_ONCE(netif_receive_try_fp, NULL);
	unregister_fast_path(&fp_rx_slow, NULL);
	kfree(fp_stuff_global);
	fp_stuff_global = NULL;
}

/* --------------------------------------------------------------------- */
/* subsystem bring-up                                                    */

/*
 * The per-subsystem modules register themselves on top of the core.  Their
 * vendor init/exit entry points are named fp_<subsys>_init/fp_<subsys>_exit
 * and all return void, so a failure here cannot be propagated; each one logs
 * on its own.  Prototypes live in packet_hook.h.
 */
static void fp_subsystems_init(void)
{
	fp_vlan_init();
	fp_bond_init();
	fp_tunnel_init();
	fp_ipv4_init();
	fp_ipv6_init();
	vrrp_init();
	sniffer_init();
	log_init();
	util_init();
	trafflow_init();
	ptp_hook_init();
	fp_rps_init();
}

static void fp_subsystems_exit(void)
{
	fp_rps_exit();
	ptp_hook_exit();
	trafflow_exit();
	util_exit();
	log_exit();
	sniffer_exit();
	vrrp_exit();
	fp_ipv6_exit();
	fp_ipv4_exit();
	fp_tunnel_exit();
	fp_bond_exit();
	fp_vlan_exit();
}

static int __init packet_hook_init(void)
{
	int ret;

	ret = skb_bin_init();
	if (ret)
		return ret;
	ret = addrlist_init();
	if (ret)
		goto err_bin;
	ret = fp_core_init();
	if (ret)
		goto err_addr;

	ret = sysfs_create_group(kernel_kobj, &fp_attr_group);
	if (ret)
		goto err_core;

	ret = sysfs_create_group(kernel_kobj, &fp_ipv4_attr_group);
	if (ret)
		goto err_sysfs;

	ret = sysfs_create_group(kernel_kobj, &fp_ipv6_attr_group);
	if (ret)
		goto err_sysfs_v4;

	fp_notifier.notifier_call = fp_device_changed;
	ret = register_netdevice_notifier(&fp_notifier);
	if (ret)
		goto err_sysfs_v6;

	{
		struct netlink_kernel_cfg cfg = {
			.input = packet_hook_netlink_rx,
			.flags = NL_CFG_F_NONROOT_RECV,
		};

		ph_nl_sk = netlink_kernel_create(&init_net, PH_NETLINK_PROTO,
						 &cfg);
	}
	if (!ph_nl_sk) {
		ret = -ENOMEM;
		goto err_notifier;
	}

	dev_add_pack(&ph_packet_type);

	fp_subsystems_init();

	pr_info("packet_hook: fast path framework loaded\n");
	return 0;

err_notifier:
	unregister_netdevice_notifier(&fp_notifier);
err_sysfs_v6:
	sysfs_remove_group(kernel_kobj, &fp_ipv6_attr_group);
err_sysfs_v4:
	sysfs_remove_group(kernel_kobj, &fp_ipv4_attr_group);
err_sysfs:
	sysfs_remove_group(kernel_kobj, &fp_attr_group);
err_core:
	fp_core_exit();
err_addr:
	addrlist_exit();
err_bin:
	skb_bin_exit();
	return ret;
}

static void __exit packet_hook_exit(void)
{
	fp_subsystems_exit();
	dev_remove_pack(&ph_packet_type);
	if (ph_nl_sk) {
		netlink_kernel_release(ph_nl_sk);
		ph_nl_sk = NULL;
	}
	unregister_netdevice_notifier(&fp_notifier);
	sysfs_remove_group(kernel_kobj, &fp_ipv6_attr_group);
	sysfs_remove_group(kernel_kobj, &fp_ipv4_attr_group);
	sysfs_remove_group(kernel_kobj, &fp_attr_group);
	fp_core_exit();
	addrlist_exit();
	skb_bin_exit();
}

module_init(packet_hook_init);
module_exit(packet_hook_exit);
