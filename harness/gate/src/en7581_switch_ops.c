// SPDX-License-Identifier: GPL-2.0
/*
 * en7581_switch_ops.c - EN7581 GSW backend: the strong struct switch_type
 * instance (id 51 / variant 39) and its ops table.
 *
 * Contract: ../airoha_binding/DESIGN_EN7581_BACKEND.md section 7.2 and the
 * frozen ../switch/switch.h ABI.  The instance replaces the WP0 weak
 * skeleton (id 51, minimal ops); every slot below is either implemented in
 * en7581_gsw.c or deliberately left NULL per the design.
 *
 * Deliberate NULL slots (design section 7.2):
 *   set_isolation, set_mac_address, set_bridge (phase 1:
 *   membership reaches the chip through PCR/PVID ops), flush_vlan,
 *   self_test, ioctl, reserved_1a0, reserved_1a8.
 *   bond_flush/bond_add/bond_set_state are filled by C19 (below).
 *
 * Filled after the design baseline (each slot keeps its frozen offset):
 *   +0x048 set_bandwidth        C2, SIOCDEVPRIVATE 0x89F2/0x89F3 -> ERLCR
 *   +0x158 set_mirror           C1, SIOCDEVPRIVATE 0x89F5 (master)
 *   +0x160 set_mirror_port      C1, SIOCDEVPRIVATE 0x89F5 (port netdev)
 *   +0x0d8 mdb_set              C4, switchdev PORT/HOST_MDB -> ATU
 *   +0x0e0 mdb_update           C4, MROUTER state -> flood rebuild
 *   +0x0e8 update_mc_flooding   C4, MFC.UNM_FFP rebuild
 *   +0x180 dump                C5, 0x89FB -> bounded ATU snapshot
 *   +0x188 dump2               C5, 0x89FC (net 10-tick timer)
 *
 * vlan_bitmap_size stays 0 (alder precedent): switch_port_sync_stp() then
 * never runs the per-VLAN replay path.
 *
 * C19 adds the three bond slots and a non-zero bond_count.  See
 * wp12c19_lag_impl.md: this enables ONE 2-port hardware LAG built from a
 * configurable pair of {lan2, lan3, lan4}.
 */
#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/types.h>
#include <linux/netdevice.h>
#include <linux/skbuff.h>

#include "en7581_gsw.h"

/* ------------------------------------------------------------- wrappers */

static int en7581_ops_set_switched(struct switch_port *port,
				   unsigned long *set, unsigned long *clear)
{
	return en7581_gsw_port_set_switched(port, set, clear);
}

static int en7581_ops_set_enabled(struct switch_mac *mac,
				  struct switch_port *port, int state)
{
	return en7581_gsw_port_set_enabled(mac, port, state);
}

static int en7581_ops_port_xmit(struct switch_port *port, struct sk_buff *skb,
				u32 cpu, void *iso_ctx)
{
	return en7581_gsw_port_xmit(port, skb, cpu, iso_ctx);
}

static int en7581_ops_port_xmit_fast(struct switch_port *port,
				     struct fp_buf *fpb, void *iso_ctx)
{
	return en7581_gsw_port_xmit_fast(port, fpb, iso_ctx);
}

static void en7581_ops_link_changed(struct switch_port *port)
{
	en7581_gsw_port_link_changed(port);
}

static int en7581_ops_info(struct switch_port *port, void *out)
{
	return en7581_gsw_port_info(port, out);
}

static int en7581_ops_set_stp(struct switch_port *port, u32 mst, u32 state)
{
	return en7581_gsw_set_stp(port, mst, state);
}

static int en7581_ops_set_aging(struct switch_mac *mac, u32 aging)
{
	return en7581_gsw_set_aging(mac, aging);
}

static int en7581_ops_set_opts(struct switch_port *port)
{
	return en7581_gsw_port_set_opts(port);
}

static int en7581_ops_port_flush(struct switch_port *port, u32 vid)
{
	return en7581_gsw_port_flush(port, vid);
}

static int en7581_ops_port_add_vlan(struct switch_mac *mac,
				    struct switch_port *port, u16 vid,
				    u32 flags)
{
	return en7581_gsw_port_add_vlan(mac, port, vid, flags);
}

static int en7581_ops_port_del_vlan(struct switch_mac *mac,
				    struct switch_port *port, u16 vid)
{
	return en7581_gsw_port_del_vlan(mac, port, vid);
}

static int en7581_ops_port_set_vlan_opts(struct switch_port *port, u32 flags)
{
	return en7581_gsw_port_set_vlan_opts(port, flags);
}

static int en7581_ops_fdb_set(struct switch_mac *mac, u32 port, u8 flags,
			      void *fdb)
{
	return en7581_gsw_fdb_set(mac, port, flags, fdb);
}

static int en7581_ops_fdb_get(struct switch_mac *mac, const u8 *key,
			      void *out)
{
	return en7581_gsw_fdb_get(mac, key, out);
}

static int en7581_ops_dump(struct switch_mac *mac, void __user *ubuf)
{
	return en7581_gsw_dump(mac, ubuf);
}

static int en7581_ops_dump2(struct switch_mac *mac, void __user *ubuf)
{
	return en7581_gsw_dump2(mac, ubuf);
}

static void en7581_ops_bond_add(struct switch_port *port, u16 bond_idx,
				int active)
{
	en7581_gsw_bond_add(port, bond_idx, active);
}

static void en7581_ops_bond_set_state(struct switch_port *port, u16 bond_idx,
				      u32 state, struct switch_port **active)
{
	en7581_gsw_bond_set_state(port, bond_idx, state, active);
}

static int en7581_ops_bond_flush(struct switch_mac *mac, u32 bond, u16 vid)
{
	return en7581_gsw_bond_flush(mac, bond, vid);
}

static int en7581_ops_set_mirror(struct switch_mac *mac, u32 mirror, u32 flags)
{
	return en7581_gsw_set_mirror(mac, mirror, flags);
}

static int en7581_ops_set_mirror_port(struct switch_port *port, u32 enable,
				      u32 ingress, u32 mirror_port)
{
	return en7581_gsw_set_mirror_port(port, enable, ingress, mirror_port);
}

static int en7581_ops_mdb_set(struct switch_mac *mac, struct switch_port *port,
			      void *entry, int add, int is_new)
{
	return en7581_gsw_mdb_set(mac, port, entry, add, is_new);
}

static void en7581_ops_mdb_update(struct switch_mac *mac,
				  struct switch_port *port, u8 flags)
{
	en7581_gsw_mdb_update(mac, port, flags);
}

static void en7581_ops_update_mc_flooding(struct switch_mac *mac)
{
	en7581_gsw_update_mc_flooding(mac);
}

/* ------------------------------------------------------------ lifecycle */

static int en7581_ops_init(struct switch_mac *mac)
{
	struct en7581_fp *fp = en7581_fp;
	struct switch_type *type;
	u32 i;

	if (!fp || !fp->sw.base || fp->mac != mac)
		return -ENODEV;

	type = mac->type;

	/*
	 * switch_port_create() already installed type->phy_ops on every
	 * port (the 0x50-byte switch_phy_ops table whose default_ops slot
	 * chains to phy_default_ops).  Re-assert it and make sure the
	 * internal GSW PHYs advertise GMII capabilities, as the DSA driver
	 * does for the MT7531-family internal PHYs.
	 */
	for (i = 0; i < mac->port_count; i++) {
		struct switch_port *port = mac->ports[i];

		if (!port)
			continue;
		port->phy.ops = type->phy_ops;
		if (port->dev)
			port->phy.mii.supports_gmii = 1;
	}

	/* CPU port special tag, CPU matrix and MIB start. */
	en7581_gsw_cpu_port_config(fp);
	en7581_gsw_mib_reset(fp);

	return 0;
}

static void en7581_ops_cleanup(struct switch_mac *mac)
{
	struct en7581_fp *fp = en7581_fp;

	if (!fp || fp->mac != mac)
		return;
	en7581_gsw_cleanup(fp);
}

static void en7581_ops_reset(struct switch_mac *mac)
{
	struct en7581_fp *fp = en7581_fp;

	if (!fp || fp->mac != mac)
		return;
	en7581_gsw_apply_static(fp);
}

static int en7581_ops_check(struct switch_mac *mac)
{
	struct en7581_fp *fp = en7581_fp;

	if (!fp || !fp->sw.base || fp->mac != mac)
		return -ENODEV;
	return en7581_gsw_identify(fp);
}

static void en7581_ops_stop(struct switch_mac *mac)
{
	struct en7581_fp *fp = en7581_fp;
	unsigned long flags;

	if (!fp || fp->mac != mac)
		return;

	/*
	 * C19: drop the LAG notifier and every trunking group before the
	 * ports are disabled.  switch_stop() calls this with no RTNL held,
	 * which is what unregister_netdevice_notifier() wants on 6.18.
	 */
	en7581_gsw_lag_stop(fp);

	spin_lock_irqsave(&fp->gsw_lock, flags);
	en7581_gsw_disable_ports(fp);
	spin_unlock_irqrestore(&fp->gsw_lock, flags);
}

static int en7581_ops_rx(struct switch_mac *mac, struct sk_buff *skb)
{
	return en7581_gsw_rx(mac, skb);
}

static int en7581_ops_rx_fast(struct switch_mac *mac, struct fp_buf *fpb)
{
	return en7581_gsw_rx_fast(mac, fpb);
}

static int en7581_ops_set_l2mtu(struct switch_mac *mac, u32 l2mtu)
{
	return en7581_gsw_set_l2mtu(mac, l2mtu);
}

static int en7581_ops_set_bandwidth(struct switch_port *port, u32 tx, u32 rx)
{
	return en7581_gsw_set_bandwidth(port, tx, rx);
}

static int en7581_ops_read(struct switch_mac *mac, u32 reg)
{
	return en7581_gsw_reg_read(mac, reg);
}

static int en7581_ops_write(struct switch_mac *mac, u32 reg, u32 val)
{
	return en7581_gsw_reg_write(mac, reg, val);
}

static void en7581_ops_update_stats(struct switch_mac *mac)
{
	en7581_gsw_update_stats(mac);
	/*
	 * WP3 integration (NOTES_EN7581_WP3.md 8.3): also publish the
	 * throttled QDMA per-CPU snapshot and refresh packet_hook's
	 * dev->fp.xmit state.  Without this call en7581_stats_update()
	 * has no caller on the ethtool/stats path.
	 */
	en7581_stats_update(mac);
}

/* --------------------------------------------------- switch_type object */

struct switch_type en7581_switch_type = {
	.id			= EN7581_SWITCH_TYPE_ID,
	.tx_reserve		= 1,
	.overhead		= 0,
	.flags			= 1,	/* supports_gmii for port mii_if_info */
	.max_l2mtu		= EN7581_L2MTU_MAX,
	.fdb_size		= 0,
	/* C19: enable the three bond slots (switch_type.c:433 allocates
	 * mac->bonds only when bond_count is non-zero; the frozen core
	 * indexes the array from 1, so usable slots = bond_count - 1).
	 */
	.bond_count		= EN7581_BOND_COUNT,
	.vlan_bitmap_size	= 0,
	.flags2			= 0,
	.queue_map		= en7581_queue_map,
	.phy_ops		= &en7581_switch_type.phy_ops_store,

	/* Implemented slots (design section 7.2). */
	.set_switched		= en7581_ops_set_switched,
	.set_enabled		= en7581_ops_set_enabled,
	.port_xmit		= en7581_ops_port_xmit,
	.port_xmit_fast		= en7581_ops_port_xmit_fast,
	.link_changed		= en7581_ops_link_changed,
	.info			= en7581_ops_info,
	.set_stp		= en7581_ops_set_stp,
	.set_aging		= en7581_ops_set_aging,
	.set_opts		= en7581_ops_set_opts,
	.port_flush		= en7581_ops_port_flush,
	.port_add_vlan		= en7581_ops_port_add_vlan,
	.port_del_vlan		= en7581_ops_port_del_vlan,
	.port_set_vlan_opts	= en7581_ops_port_set_vlan_opts,
	.set_bandwidth		= en7581_ops_set_bandwidth,
	.fdb_set		= en7581_ops_fdb_set,
	.fdb_get		= en7581_ops_fdb_get,
	.dump			= en7581_ops_dump,		/* C5: 0x89FB */
	.dump2			= en7581_ops_dump2,		/* C5: 0x89FC */
	.mdb_set		= en7581_ops_mdb_set,
	.mdb_update		= en7581_ops_mdb_update,
	.update_mc_flooding	= en7581_ops_update_mc_flooding,
	.set_mirror		= en7581_ops_set_mirror,
	.bond_add		= en7581_ops_bond_add,		/* C19 */
	.bond_set_state		= en7581_ops_bond_set_state,	/* C19 */
	.bond_flush		= en7581_ops_bond_flush,	/* C19 */
	.set_mirror_port	= en7581_ops_set_mirror_port,
	.init			= en7581_ops_init,
	.cleanup		= en7581_ops_cleanup,
	.reset			= en7581_ops_reset,
	.check			= en7581_ops_check,
	.stop			= en7581_ops_stop,
	.rx			= en7581_ops_rx,
	.rx_fast		= en7581_ops_rx_fast,
	.set_l2mtu		= en7581_ops_set_l2mtu,
	.read			= en7581_ops_read,
	.write			= en7581_ops_write,
	.update_stats		= en7581_ops_update_stats,

	/*
	 * Deliberate NULL slots.  The design leaves these unset exactly as
	 * the vendor alder instance did; see the file header for the list.
	 * set_bridge is NULL in phase 1: bridge membership is applied
	 * through the PCR/PVID operations above.  fdb_get is implemented
	 * below (0x89FE sub 11); the vendor only wired that slot for its
	 * Marvell variants, so the ATU variant body is the Airoha ATU key
	 * probe described in en7581_gsw_fdb_get().
	 *
	 * The C1/C2/C4 slots named in the file header are NOT NULL any
	 * more and must not be listed here; only the slots above stay
	 * deliberate NULLs.
	 */

	.phy_ops_store		= {
		.default_ops	= &phy_default_ops,
	},
};
