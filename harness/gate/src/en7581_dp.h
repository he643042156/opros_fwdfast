/* SPDX-License-Identifier: GPL-2.0 */
/*
 * en7581_dp.h - WP5-private interface shared by en7581_dp.c and
 * en7581_phy.c.
 *
 * The frozen internal ABI lives in en7581_fp.h.  This header only adds the
 * private data of the backend GDM netdevs (eth0 = GDM1 management conduit,
 * eth1 = GDM4 2.5G, eth5 = GDM2 WP8-lite PON) and the small cross-file
 * surface between the data-plane file and the PHY-glue file:
 *
 *	en7581_dp.c	 netdev creation/ops, GDM1/GDM4 TX paths, WP8-lite
 *			 eth5, dp lifecycle
 *	en7581_phy.c	 GSW port PHY helper glue, EN8811H MDIO bus,
 *			 GDM4 phylink instance
 *
 * No frozen module, kernel-tree file or landed WP file is touched by this
 * work package.
 */
#ifndef _EN7581_DP_H
#define _EN7581_DP_H

#include <linux/device.h>
#include <linux/netdevice.h>
#include <linux/phylink.h>
#include <linux/types.h>

#include "en7581_fp.h"

/* Netdev names required by the design: eth0 = GDM1 CPU conduit, eth1 = GDM4
 * EN8811H, eth5 = GDM2 PON (WP8-lite, carrier off, no QDMA1/data path).  The
 * switch.ko front-panel ports take eth2..eth4 *only* when eth0/eth1 exist
 * before switch_init_of(); eth5 is registered afterwards and must keep this
 * literal name because RouterOS portinfo matches by name (MERGE_DESIGN 3.3).
 */
#define EN7581_GDM1_NAME		"eth0"
#define EN7581_GDM4_NAME		"eth1"
#define EN7581_PON_GDM_NAME		"eth5"

/* GDM4 NBOQ for the single lan1 ethernet-port child (design section 10.2). */
#define EN7581_GDM4_NBOQ		0

/*
 * phy_helper state bits (phy_helper.h PHY_ST_*).  phy_helper.h cannot be
 * included next to switch.h (struct phy vs struct switch_phy), so the two
 * bits WP5 tests are mirrored here.  The switch_phy.status/state union at
 * +0x188 has the same layout (asserted by switch_abi_check.c and
 * en7581_abi_check.c).
 */
#define EN7581_PHY_ST_SETUP		0x0002
#define EN7581_PHY_ST_ENABLED		0x0004

/*
 * struct en7581_gdm_priv - private data of one backend GDM net_device.
 *
 * port_np is the DT node that carries phy-handle/phy-mode (an
 * "airoha,eth-port" child when present, otherwise the GDM node).  pcs_np is
 * the node used as the netdev fwnode for phylink, i.e. the node that
 * carries pcs-handle(s); it may be the same node.  Both hold a reference
 * that en7581_dp_cleanup() releases after the netdev is unregistered.
 *
 * The WP8-lite eth5 netdev reuses this struct with gdm_id = 2 and leaves
 * phylink/master_held/port_np/pcs_np zero, so none of the GDM1/GDM4 paths
 * can be entered from it.
 */
struct en7581_gdm_priv {
	struct net_device	*dev;
	struct en7581_fp	*fp;
	u32			gdm_id;		/* 1, 2 (WP8-lite PON) or 4 */
	u32			nbq;		/* GDM4 eth-port reg */
	bool			master_held;	/* this dev owns one mac open ref */
	struct device_node	*port_np;	/* phy-handle node, ref held */
	struct device_node	*pcs_np;	/* phylink fwnode, ref held */
	struct phylink		*phylink;	/* GDM4 only */
	struct phylink_config	phylink_config;
	bool			phylink_connected;
	bool			phylink_started;
};

/* ------------------------------------------------------------ en7581_dp.c */

/* Program GDM forwarding toward CDM1 and the receive length limit. */
void en7581_dp_program_gdm(struct en7581_fp *fp, u32 gdm, u32 l2mtu);
/* Program the shared FE LAN MAC high word and the min/max low range. */
void en7581_dp_program_lan_macs(struct en7581_fp *fp);

/* ----------------------------------------------------------- en7581_phy.c */

/* Select per-port phy_helper ops from the DT PHY node and run phy_setup()
 * for every port that has a net_device (probe-time bring-up).
 */
int en7581_phy_ports_start(struct en7581_fp *fp);

/* phy_disable() + phy_cleanup() for every port; safe only while the
 * switch.ko port objects still exist (switch0 stop, or probe unwind).
 */
void en7581_phy_ports_stop(struct en7581_fp *fp);

/* Create/destroy the GDM4 phylink instance (called from phy_init/cleanup). */
int en7581_phy_gdm4_setup(struct en7581_fp *fp, struct net_device *dev);
void en7581_phy_gdm4_destroy(struct en7581_fp *fp);

/* phylink connect/start and stop/disconnect for eth1 ndo_open/ndo_stop. */
int en7581_phy_gdm4_open(struct net_device *dev);
void en7581_phy_gdm4_stop(struct net_device *dev);

/* Release the EN8811H MDIO bus (after eth1 has been unregistered). */
void en7581_phy_mdio_release(struct en7581_fp *fp);

#endif /* _EN7581_DP_H */
