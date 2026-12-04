/* SPDX-License-Identifier: GPL-2.0 */
/*
 * alder_phy.h - MDIO/PHY layer interface (WP2) and shared PHY ops tables.
 *
 * The vendor MDIO block keeps a private 32-entry PHY-id table and a
 * hrtimer/waitqueue "MDIO section" lock; WP2 owns all of that.  WP1 only
 * needs the entry points called from module init/exit.  The switch_phy_ops
 * type is the switch.ko ABI (see ../switch/switch.h).
 */
#ifndef _ALDER_PHY_H
#define _ALDER_PHY_H

#include <linux/types.h>
#include <linux/device.h>
#include <linux/of.h>

#include "alder_eth.h"
#include "switch.h"

/* ------------------------------------------------------------- MDIO access */

int mdio_init(void);
void mdio_cleanup(void);
int mdio_addr_fixup(void);
int mdio_scan_devices(void);

/* Vendor signature: (index, phy_id), phy_id 0x4dd180 is the Manhattan port. */
int mdio_get_phy_id_by_index(int index, int phy_id);
int mdio_get_dev_count(int bus);
int mdio_get_ids_by_phy_id(u32 phy_id);

/* Vendor address <-> port helpers (1-based port ids). */
int mdio_phy_addr_to_port_id_get(u32 phy_addr);
int mdio_port_id_to_phy_addr_get(u32 port_id);
void mdio_port_id_to_phy_addr_set(u32 port_id, u32 phy_addr);

/* Raw section-locked transactions; first argument is the MDIO bus index. */
u32 alder_mdio_read(int bus, u32 phy_addr, u32 reg);
void alder_mdio_write(int bus, u32 phy_addr, u32 reg, u32 val);
u32 cux_alder_mdio_read(int bus, u32 phy_addr, u32 reg);
void cux_alder_mdio_write(int bus, u32 phy_addr, u32 reg, u32 val);
int mdio_section_read(int bus, int phy_addr, u32 reg);
void mdio_section_write(int bus, int phy_addr, u32 reg, u32 val);

/* ------------------------------------------------------------- PHY ops ABI */

/*
 * Tables defined by WP2 and selected by ppe_ops_init() (WP5):
 *	phy_qca8084_ops		ports 1..4 (unless board bit3 selects Airoha)
 *	phy_qca81xx_ops		port 6 on AL660 boards
 *	alder_switch_ppe_sfp_ops	SFP ports (needs port->sfp)
 * The provider phy_default_ops / phy_airoha_ops / phy_mv_88x3540_ops /
 * phy_en8811_ops come from phy_helper.ko and are declared weak in switch.h.
 */
extern struct switch_phy_ops phy_qca8084_ops;
extern struct switch_phy_ops phy_qca81xx_ops;
extern struct switch_phy_ops alder_switch_ppe_sfp_ops;

#endif /* _ALDER_PHY_H */
