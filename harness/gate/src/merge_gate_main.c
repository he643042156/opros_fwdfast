// SPDX-License-Identifier: GPL-2.0
/*
 * merge_gate_main.c - unified QEMU gate for the wp12merge five-patch tree.
 *
 * Collapses the four per-wave scaffolds onto the one merged en7581_fp build
 * so the combined artifact is regression-tested as a single unit:
 *   M1 C8 one-shot probe (debugfs probe attribute + module params)
 *   M3 C3 MIB counters (production ethtool ops)
 *   M4 C1 port mirror (46-check matrix)
 *   M5 C2 port rate limit (10-check matrix)
 *   M6 C4 multicast MDB (11-check matrix)
 *   M7 C5 ATU full-table dump (9-check matrix)
 *   P4 wp12p4 write guards on the real 0x89F8/0x89F9 path
 *
 * QEMU-only; never loaded on the board.
 */
#include "merge_gate_common.h"

static bool gate_keep_ports = true;
module_param(gate_keep_ports, bool, 0444);
MODULE_PARM_DESC(gate_keep_ports,
		 "keep synthetic switch port netdevs registered after the C19 gate");


int mg_c1_gate(void);
int mg_c2_gate(void);
int mg_c4_gate(void);
int mg_c5_gate(void);
int mg_p4_gate(void);
int mg_q1_gate(void);
int mg_c19_gate(void);
int mg_c3_gate(struct switch_port *port);
int mg_win_setup(void);
int mg_win_teardown(void);
struct switch_port *mg_first_port(void);
struct switch_port *mg_port_by_id(u32 id);
extern unsigned long mg_kprobe_addr(const char *name);
extern int en7581_fp_init_orig(void);
extern void en7581_fp_exit_orig(void);

/*
 * The C8 gate proper runs from userland (/ros/wp12c8c3_probe) against the
 * live debugfs attribute, exactly as the wp12c8c3 wave did.  The kernel
 * side only proves the attribute exists while a GSW window is mapped.
 */
static int mg_c8_gate(void)
{
	struct dentry *de;

	de = debugfs_lookup("en7581_gsw", NULL);
	CHECK(m1, de != NULL, "C8 debugfs/en7581_gsw present");
	if (!de)
		return -ENOENT;
	{
		struct dentry *probe = debugfs_lookup("probe", de);

		CHECK(m1, probe != NULL, "C8 debugfs/en7581_gsw/probe present");
		if (probe)
			dput(probe);
	}
	dput(de);
	return 0;
}

static void mg_teardown_ports(void)
{
	u32 i;

	rtnl_lock();
	for (i = 0; i < wmac->port_count && i < 128; i++) {
		struct switch_port *port = wmac->ports[i];

		if (!port || !port->dev)
			continue;
		if (netif_running(port->dev))
			dev_close(port->dev);
		unregister_netdevice(port->dev);
	}
	rtnl_unlock();
}

static int __init wp12merge_gate_init(void)
{
	static const u32 pmap[] = { (0u << 16) | 2u, (0u << 16) | 3u,
				    (0u << 16) | 4u, (0u << 16) | 5u,
				    (0u << 16) | 6u, 0xffffffffu };
	struct switch_port *port;
	unsigned long setter = 0;
	int id = EN7581_SWITCH_TYPE_ID;
	u32 i;
	int ret;

	/* Register the backend exactly as the production module_init does
	 * (switch_type id 51 + platform driver).  The board DTB node is
	 * absent under qemu -M virt, so the platform probe never runs. */
	ret = en7581_fp_init_orig();
	if (ret) {
		pr_err(TAG ": backend init failed: %d\n", ret);
		return ret;
	}
	if (!switch_find_type(&id)) {
		pr_err(TAG ": switch_type id %d not registered\n", id);
		return -ENOENT;
	}
	{
		struct kprobe kp = { .symbol_name = "en7581_gsw_qemu_set_fp" };

		if (register_kprobe(&kp) == 0) {
			setter = (unsigned long)kp.addr;
			unregister_kprobe(&kp);
		}
	}
	if (!setter) {
		pr_err(TAG ": qemu setter symbol missing\n");
		return -ENOENT;
	}

	ret = mg_win_setup();
	if (ret) {
		pr_err(TAG ": window setup failed: %d\n", ret);
		return ret;
	}
	for (i = 0; i < WIN_BYTES; i += 4)
		*(u32 *)(fake_buf + i) = 0x5a000000u | (i & 0xffffu);
	/* type->check() runs en7581_gsw_identify(), which needs the CREV
	 * name field to read EN7581 (0x7581) in either CREV word. */
	*(u32 *)(fake_buf + 0x7ffc) = 0x7581u << 16;
	*(u32 *)(fake_buf + 0x781c) = 0x7581u << 16;

	wdev = alloc_switchdev(-1, sizeof(struct switch_mac), 4);
	if (!wdev)
		return -ENOMEM;
	wmac = netdev_priv(wdev);
	wmac->dev = wdev;
	wmac->id = EN7581_SWITCH_TYPE_ID;
	wmac->variant = 39;
	wmac->tx_buffer_count = 0x800;
	strscpy(wdev->name, "mergeqemu0", IFNAMSIZ);
	wdev->netdev_ops = &mg_master_ndo;

	/* Negative-control netdev for the C4 G8 check: a plain ethernet
	 * device that is NOT a switch port.  Registered so switchdev
	 * object add reaches the notifier chain and is refused. */
	wnot = alloc_netdev(0, "mergeqect0", NET_NAME_UNKNOWN, ether_setup);
	if (!wnot) {
		pr_err(TAG ": negative-control netdev alloc failed\n");
		return -ENOMEM;
	}
	wnot->netdev_ops = &mg_master_ndo;
	rtnl_lock();
	ret = register_netdevice(wnot);
	rtnl_unlock();
	if (ret) {
		pr_err(TAG ": negative-control netdev register: %d\n", ret);
		free_netdev(wnot);
		wnot = NULL;
		return ret;
	}

	rtnl_lock();
	ret = register_netdevice(wdev);
	rtnl_unlock();
	if (ret) {
		pr_err(TAG ": register_netdevice: %d\n", ret);
		return ret;
	}

	/* First pass: resolves id 51 then fails in the real type->init(). */
	rtnl_lock();
	ret = switch_init_add_overhead(wmac, pmap,
				       (const u8 *)wdev->dev_addr, 0);
	rtnl_unlock();
	if (!wmac->type) {
		pr_err(TAG ": type not resolved: %d\n", ret);
		return ret ? ret : -ENOENT;
	}
	memset(wmac->ports, 0, sizeof(wmac->ports));
	memset(wmac->ports_by_id, 0, sizeof(wmac->ports_by_id));
	memset(wmac->cpu_ids, 0, sizeof(wmac->cpu_ids));
	memset(wmac->cpu_index_by_port, 0, sizeof(wmac->cpu_index_by_port));
	bitmap_zero(wmac->port_bitmap, 128);
	bitmap_zero(wmac->cpu_bitmap, 128);
	wmac->port_count = 0;
	wmac->cpu_port_count = 0;
	wmac->stat_group_count = 0;

	memcpy(&ltype, wmac->type, sizeof(ltype));
	ltype.init = NULL;
	ltype.reset = NULL;
	ltype.stop = NULL;
	/* set_l2mtu programs the QDMA GDM frame size, which does not exist
	 * under qemu -M virt; the C2/C3/C4 gates do not need it. */
	ltype.set_l2mtu = NULL;
	wmac->type = &ltype;

	/* Publish the synthetic fp first: the second pass runs the full
	 * type->init(), which needs fp->mac == wmac. */
	gfp->mac = wmac;
	gfp->master = wdev;
	((void (*)(struct en7581_fp *))setter)(gfp);

	rtnl_lock();
	ret = switch_init_add_overhead(wmac, pmap,
				       (const u8 *)wdev->dev_addr, 0);
	rtnl_unlock();
	if (ret) {
		pr_err(TAG ": port build failed: %d\n", ret);
		return ret;
	}

	port = mg_first_port();
	pr_info(TAG ": READY %s ports=%u first=%s\n", wdev->name,
		wmac->port_count, port && port->dev ? port->dev->name : "-");

	/* Bring the frozen switchdev notifiers live exactly as the board
	 * start path does: switch_pre_start() registers them and allocates
	 * the ordered workqueue, so PORT_MDB/MROUTER objects reach the
	 * backend slots through the real dispatch chain. */
	ret = switch_pre_start(wmac);
	if (ret) {
		pr_err(TAG ": switch_pre_start failed: %d\n", ret);
		goto err_out;
	}

	/* M1: C8 one-shot probe (debugfs attribute must exist for live fp). */
	en7581_gsw_debugfs_init(gfp);
	mg_c8_gate();

	/* Bring the GSW window up exactly as the board probe does: the
	 * first add-overhead pass ran type->init() (CPU port config + MIB
	 * reset), then type->reset() runs the static setup half.  The
	 * production type->reset is en7581_ops_reset; the gate copy nulled
	 * it to survive the first failing pass, so call the live static
	 * setup directly. */
	en7581_gsw_apply_static(gfp);

	/* M3: C3 MIB through the production ethtool ops. */
	if (port)
		mg_c3_gate(port);
	else
		CHECK(m3, 0, "C3 no port netdev");

	/*
	 * C19: must run BEFORE mg_teardown_ports() (the bond path dereferences
	 * the real port netdevs) and OUTSIDE rtnl_lock() (lag_start registers
	 * a netdevice notifier, which takes RTNL itself).  This is also the
	 * point where the backend's own probe would arm LAG.
	 */
	mg_c19_gate();

	/* Quiesce the synthetic ports before the remaining gates so the
	 * guest IPv6 stack never transmits into the absent data path.
	 * wp12c19r: gate_keep_ports=1 keeps them registered for the
	 * post-boot real-bonding (patched bonding.ko) test. */
	if (!gate_keep_ports) {
		mg_teardown_ports();
		gfp->mac = NULL;
		gfp->master = NULL;
	}

	/* M4/M5/M6 drive the type slots directly + the frozen ioctl paths. */
	rtnl_lock();
	mg_c1_gate();
	mg_c2_gate();
	mg_c4_gate();
	mg_c5_gate();
	/* wp12p4: write guards on the real 0x89F8/0x89F9 path. */
	mg_p4_gate();
	mg_q1_gate();
	rtnl_unlock();

	pr_info(TAG ": RESULT M1=%d/%d M3=%d/%d M4=%d/%d M5=%d/%d M6=%d/%d M7=%d/%d\n",
		m1_pass, m1_fail, m3_pass, m3_fail, m4_pass, m4_fail,
		m5_pass, m5_fail, m6_pass, m6_fail, m7_pass, m7_fail);

	/*
	 * Stay resident: the userland C8 gate (/ros/wp12merge_probe) drives
	 * the debugfs probe against this fake window after init returns.
	 * Everything is released in wp12merge_gate_exit().
	 */
	pr_info(TAG ": window kept alive for the userland C8 probe\n");
	return 0;

err_out:
	en7581_gsw_debugfs_exit();
	mg_win_teardown();
	rtnl_lock();
	if (wdev)
		unregister_netdevice(wdev);
	if (wnot) {
		unregister_netdevice(wnot);
		free_netdev(wnot);
		wnot = NULL;
	}
	rtnl_unlock();
	if (wdev)
		free_netdev(wdev);
	wdev = NULL;
	wmac = NULL;
	en7581_fp_exit_orig();
	return ret;
}

static void __exit wp12merge_gate_exit(void)
{
	if (wmac) {
		en7581_gsw_debugfs_exit();
		switch_stop(wmac);
		if (wmac->mdb) {
			unsigned long addr = mg_kprobe_addr("switch_mdb_destroy");

			if (addr)
				((void (*)(struct switch_mac *))addr)(wmac);
		}
	}
	mg_win_teardown();
	rtnl_lock();
	if (wdev)
		unregister_netdevice(wdev);
	if (wnot) {
		unregister_netdevice(wnot);
		free_netdev(wnot);
		wnot = NULL;
	}
	rtnl_unlock();
	if (wdev) {
		free_netdev(wdev);
		wdev = NULL;
	}
	wmac = NULL;
	en7581_fp_exit_orig();
	pr_info(TAG ": unloaded\n");
}

module_init(wp12merge_gate_init);
module_exit(wp12merge_gate_exit);

MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("wp12merge unified QEMU gate (C8/C3/C1/C2/C4)");
