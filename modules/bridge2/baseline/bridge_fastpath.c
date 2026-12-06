// SPDX-License-Identifier: GPL-2.0
/*
 * bridge_fastpath.c - RouterOS bridge fast-path layer.
 *
 * Reconstructed from bridge2.ko pseudocode:
 *	fast_path_handler	0x10fb48 (fp RX, per bridge port, prio 0x0d)
 *	br_dev_fast_path_xmit	0x10f940 (ndo_fast_path_xmit of bridge devs)
 *	fast_forward_handler	0x10f8a0 (2-port shortcut, prio 0x0e)
 *	br_update_fast_forward	0x1081a0
 *	FUN_0010f720		vlan egress retag for the fast path
 *	is_transp_layer_pkt	0x11fe50
 *	fast_path_vlan_level	0x11fa88
 *	br_dhcp_snooping_needs_slow_path 0x11d680 (frame part; full DHCP
 *					handling lives in bridge_dhcp.c)
 *	validate_checksum	0x11f940
 *	check_ipv6hdr		0x11fda0
 *	is_ipv6_ext_header	0x11faec
 *	skip_ipv6_ext_headers	0x11fbd0
 *	bridge_fast_path_init	0x12c840 / bridge_fast_path_exit 0x12caa0
 *	bridge_counter_show	0x10f6a0 / bridge_active_show 0x10f6e0
 *
 * fp handler ABI (fwdfast.h): returns 0 (not handled), -1 (consumed) or
 * an egress net_device * which the framework transmits via fast_path_tx().
 */
#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/skbuff.h>
#include <linux/netdevice.h>
#include <linux/if_ether.h>
#include <linux/if_vlan.h>
#include <linux/in6.h>
#include <net/ipv6.h>
#include "bridge2.h"

/* ------------------------------------------------------------------ */
/* Per-cpu mirrors (see bridge2.h for the kernel-side story).          */
/* ------------------------------------------------------------------ */
DEFINE_PER_CPU(struct net_device *, br2_per_cpu_port);
DEFINE_PER_CPU(int, br2_per_cpu_xmit_switched);
DEFINE_PER_CPU(u64, br2_fp_rx_packets);
DEFINE_PER_CPU(u64, br2_fp_rx_bytes);
DEFINE_PER_CPU(u64, br2_fp_fwd_packets);
DEFINE_PER_CPU(u64, br2_fp_fwd_bytes);

/* vendor .bss DAT_00129b08: zero while the fast path is usable. */
static int br2_fp_blocked;

/* ------------------------------------------------------------------ */
/* /sys/kernel bridge fast-path attributes (bridge_fast_path_init).    */
/* ------------------------------------------------------------------ */

/* bridge_counter_show 0x10f6a0: "<fp rx pkts> <fp rx bytes> <fp fwd
 * pkts> <fp fwd bytes>\n" accumulated over all cpus. */
static ssize_t bridge_counter_show(struct kobject *kobj,
				   struct kobj_attribute *attr, char *buf)
{
	u64 rx_pkts = 0, rx_bytes = 0, fwd_pkts = 0, fwd_bytes = 0;
	int cpu;

	for_each_possible_cpu(cpu) {
		rx_pkts += per_cpu(br2_fp_rx_packets, cpu);
		rx_bytes += per_cpu(br2_fp_rx_bytes, cpu);
		fwd_pkts += per_cpu(br2_fp_fwd_packets, cpu);
		fwd_bytes += per_cpu(br2_fp_fwd_bytes, cpu);
	}
	return sprintf(buf, "%llu %llu %llu %llu\n",
		      rx_pkts, rx_bytes, fwd_pkts, fwd_bytes);
}

/* bridge_active_show 0x10f6e0 */
static ssize_t bridge_active_show(struct kobject *kobj,
				  struct kobj_attribute *attr, char *buf)
{
	return sprintf(buf, "%d\n", br2_fp_blocked == 0);
}

static struct kobj_attribute bridge_counter_attr =
	__ATTR(bridge_counter, 0444, bridge_counter_show, NULL);
static struct kobj_attribute bridge_active_attr =
	__ATTR(bridge_active, 0444, bridge_active_show, NULL);

static struct attribute *bridge_fp_attrs[] = {
	&bridge_counter_attr.attr,
	&bridge_active_attr.attr,
	NULL,
};

static const struct attribute_group bridge_fp_group = {
	.name = "bridge_fast_path",
	.attrs = bridge_fp_attrs,
};

/* bridge_fast_path_init 0x12c840 */
void bridge_fast_path_init(void)
{
	if (!sysfs_create_group(kernel_kobj, &bridge_fp_group))
		br2_fp_blocked = 0;
}

/* bridge_fast_path_exit 0x12caa0 */
void bridge_fast_path_exit(void)
{
	sysfs_remove_group(kernel_kobj, &bridge_fp_group);
}
