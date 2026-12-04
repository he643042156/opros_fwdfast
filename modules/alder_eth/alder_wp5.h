/* SPDX-License-Identifier: GPL-2.0 */
/*
 * alder_wp5.h - private interface of the WP5 switch-ops/SFP/Miami files.
 *
 * Vendor: RouterOS 7.26beta7 arm64 alder_eth.ko (Linux 5.6.3)
 * Target: Linux 6.18.60, XG-040G-MD (IPQ9574)
 *
 * WP1's headers are frozen, so the prototypes that the vendor only exposed
 * as cross-function calls inside alder_eth.ko live here.  This header is
 * WP5-private: do not wire it into WP1's shared headers at integration
 * without folding the declarations into the owner's header first.
 *
 * Cross-package notes (see NOTES_WP5.md):
 *   - port_id_to_uniphy_index, uniphy_* are WP3/WP4 symbols; the identical
 *     declarations in alder_uniphy.h are used where available.
 *   - ppe_read_regs/ppe_write_regs/ppe_read_reg64 come from alder_ppe.h.
 *   - qca_uniphy_reg_read/write are declared by WP3 in alder_uniphy.c but
 *     implemented here (inventory assigns them to the sfp cluster).
 *   - FUN_00110118/FUN_001101d8 and the two static stat tables are WP5's;
 *     WP7's ppe_update_stats_switch_alder_ppe()/ppe_reset_stats_items()
 *     call them / consume the tables.
 *   - edma_alder_switch_port_xmit_fast and ppe_reset_stats_items are WP7
 *     symbols that have not landed yet.
 */
#ifndef _ALDER_WP5_H
#define _ALDER_WP5_H

#include <linux/types.h>
#include <linux/io.h>

#include "alder_eth.h"
#include "alder_ppe.h"
#include "alder_phy.h"
#include "alder_switch.h"
#include "alder_uniphy.h"
#include "switch.h"

struct fp_buf;
struct phy;
struct sfp_of;

/* ----------------------------------------------- phy_helper ABI subset */
/*
 * switch.h declares several phy_helper entry points with a
 * struct switch_phy * signature, while phy_helper.h declares them with
 * struct phy *.  Those two headers cannot be included in one translation
 * unit, so this file carries the minimal private view that WP5 needs.  The
 * vendor 0x88-byte settings block is layout-identical to phy_helper's
 * struct phy_settings_block (and to WP2's file-local wp2_phy_settings);
 * phy_helper calls the chip set/get_settings ops with a pointer to it,
 * even though switch.h types the slot as ethtool_link_ksettings *.
 */
struct alder_phy_settings_block {
	u16	link;			/* +0x00 */
	u16	mac_link;		/* +0x02 */
	u32	reserved_04;		/* +0x04 */
	u32	cmd;			/* +0x08 */
	u32	speed;			/* +0x0c */
	u8	duplex;			/* +0x10 */
	u8	port;			/* +0x11 */
	u8	phy_address;		/* +0x12 */
	u8	autoneg;		/* +0x13 */
	u8	mdio_support;		/* +0x14 */
	u8	eth_tp_mdix;		/* +0x15 */
	u8	eth_tp_mdix_ctrl;	/* +0x16 */
	u8	link_mode_masks_nwords;	/* +0x17 */
	u8	transceiver;		/* +0x18 */
	u8	master_slave_cfg;	/* +0x19 */
	u8	master_slave_state;	/* +0x1a */
	u8	rate_matching;		/* +0x1b */
	u32	sfp_flags;		/* +0x1c */
	u32	reserved_20;		/* +0x20 */
	u64	mode_map0;		/* +0x24 */
	u64	mode_map1;		/* +0x2c */
	u32	reserved_34;		/* +0x34 */
	u64	supported[2];		/* +0x38 */
	u64	advertising[2];		/* +0x48 */
	u64	lp_advertising[2];	/* +0x58 */
	struct {			/* +0x68 vendor pauseparam */
		u32	autoneg;
		u32	rx_pause;
		u32	tx_pause;
		u32	reserved;
	} pause;
	u8	fec[16];		/* +0x78 */
} __packed;
static_assert(sizeof(struct alder_phy_settings_block) == 0x88);
static_assert(offsetof(struct alder_phy_settings_block, speed) == 0x0c);
static_assert(offsetof(struct alder_phy_settings_block, duplex) == 0x10);
static_assert(offsetof(struct alder_phy_settings_block, autoneg) == 0x13);
static_assert(offsetof(struct alder_phy_settings_block, sfp_flags) == 0x1c);
static_assert(offsetof(struct alder_phy_settings_block, supported) == 0x38);
static_assert(offsetof(struct alder_phy_settings_block, advertising) == 0x48);
static_assert(offsetof(struct alder_phy_settings_block, pause) == 0x68);

#define ALDER_PHY_ST_SFP	0x0080

/* active block at phy+0x58, requested block at phy+0xe0 */
#define ALDER_PHY_ACTIVE_BLOCK(p) \
	((struct alder_phy_settings_block *)((u8 *)(p) + 0x58))
#define ALDER_PHY_REQUESTED_BLOCK(p) \
	((struct alder_phy_settings_block *)((u8 *)(p) + 0xe0))

/* phy_helper.ko exports used by the SFP/Miami paths. */
void phy_default_set_adv(struct phy *phy, u32 speed, char duplex, char sfp,
			 u32 flags);
int phy_read_eeprom(struct phy *phy, void *data, struct ethtool_eeprom *ee);
struct sfp_of *sfp_of_init(void);
u32 sfp_get_drvinfo(struct phy *phy);
extern struct switch_phy_ops phy_en8811_ops;

/* ------------------------------------------------- PPE register accessors */
/*
 * Vendor FUN_001104ec (read) and FUN_00110518 (write): 32-bit accesses at a
 * byte offset into the ioremapped PPE window, with the vendor's exact
 * barriers (dmb oshld after a read, dmb oshst before / dsb st after a
 * write).  WP4 has equivalent file-static helpers; these are the copies
 * used by the switch_ops and Miami clusters.
 */
static inline u32 alder_ppe_rd32(u32 off)
{
	u32 val = readl(g_ioregs.ppe_base + off);

	asm volatile("dmb oshld" ::: "memory");
	return val;
}

static inline void alder_ppe_wr32(u32 off, u32 val)
{
	asm volatile("dmb oshst" ::: "memory");
	writel(val, g_ioregs.ppe_base + off);
	asm volatile("dsb st" ::: "memory");
}

/* ------------------------------------------------------ glb port records */
/*
 * Vendor indexing is glb.port[port_id - 1].  A few vendor sites use the
 * array without a range check; keep the same layout but refuse to walk off
 * the end of the 6-entry array (DT-controlled port ids).
 */
static inline struct alder_port_info *alder_glb_port(u32 id)
{
	if (id >= 1 && id <= ARRAY_SIZE(glb.port))
		return &glb.port[id - 1];
	return NULL;
}

static inline u64 alder_glb_port_raw(u32 id)
{
	struct alder_port_info *p = alder_glb_port(id);

	return p ? p->raw : 0;
}

/* ------------------------------------------------ WP5 functions, shared */
int ppe_ndo_set_l2mtu(struct net_device *dev, int new_l2mtu);
void setup_napa(struct switch_phy *phy);

int __ppe_flush_qid(u32 queue, u32 hash);
void ppe_apply_port_opts(void);

/* alder_sfp.c */
int alder_switch_ppe_ops_init_sfp_sub(struct switch_port *port);
int alder_switch_ppe_ops_info_sfp_sub(struct switch_port *port, void *out);

/*
 * Vendor sfp cluster stats helpers (0x110118 / 0x1101d8).  The first
 * argument is the zero-based port index, the second the 0x3f0-byte stats
 * block whose first 16 bytes are the validity bitmap.
 */
void FUN_00110118(u32 port, void *stats);
void FUN_001101d8(u32 port, void *stats);

/* alder_miami.c */
void miami_link(struct switch_phy *phy, int link, int speed, int duplex,
		int force);
void miami_link_changed(struct switch_phy *phy);
void miami_sfp_setup(struct switch_mac *mac, struct device_node *node);

/* --------------------------------------- WP3/WP4 helpers called by WP5 */
void ppe_initialize_port(u32 port);
void ppe_set_port_frame_size(u32 port, u32 size);
void ppe_reset_hardware(void);
void ppe_flush_flow(u32 queue, u32 port);
int _isisc_frame_max_size_set(u32 size);

u32 port_mac_get(void (*get)(u32 port_cfg, u32 *val), u32 port_cfg);
void port_mac_max_frame_size_get(u32 port_cfg, u32 *out);
void port_mac_speed_set(u32 port_cfg, u32 speed);
void port_mac_duplex_set(u32 port_cfg, int duplex);
void port_mac_tx_status_set(u32 port_cfg, int enable);
void port_mac_rx_status_set(u32 port_cfg, int enable);
void port_mac_txfc_status_set(u32 port_cfg, int enable);
void port_mac_rxfc_status_set(u32 port_cfg, int enable);
void port_bridge_txmac_set(u32 port_cfg, int enable);

void FUN_001110e4(u32 port);
void FUN_001111c0(struct switch_port *port, struct switch_phy *phy);
struct switch_port *FUN_0010f928(struct switch_phy *phy);

int _adpt_appe_port_mux_mac_set(u32 port, u32 mac_type);
int adpt_hppe_port_xgmac_reconfig(u32 port);
int adpt_hppe_port_gmac_reconfig(u32 port);

void uniphy_mac_mode_init(int uniphy);
int uniphy_mac_mode_set(u32 uniphy, u8 mode);
u32 uniphy_sgmii_link_status(u32 uniphy, u32 *out);
u32 uniphy_speed_force_mode_get(u32 uniphy);
void uniphy_speed_force_mode_set(u32 uniphy, int enable);
u32 __adpt_hppe_uniphy_10g_r_linkup(u32 uniphy, u64 flags);
void uniphy_port_adapter_reset(int port);
void ssdk_port_mac_clock_reset(u32 port);
void gcc_port_speed_clock_set(u32 port, u32 speed);
void qca_gcc_uniphy_port_clock_set(int uniphy, int port, int enable);
void disable_10g_r(u32 uniphy);
void uniphy_mode_and_ppe_port_reinit(u32 uniphy, char mode, u32 port_id);

int qca808x_phy_led_init(u32 phy_addr);
int qca808x_phy_init(u32 phy_addr);
void qca81xx_phy_init(u32 phy_addr);

/* ------------------------------------------- WP5 sfp cluster (alder_sfp.c) */
u32 qca_uniphy_reg_read(u32 uniphy, u32 offset);
void qca_uniphy_reg_write(u32 uniphy, u32 offset, u32 value);

/*
 * Vendor 44-entry GMAC stat descriptor table (eth_stat_items_alder_gmac,
 * .rodata+0x1bd0): 16-byte entries, {-1,-1} terminator.  The first field is
 * only a terminator/string index in the vendor code; the second is the
 * stats slot.
 */
struct alder_gmac_stat_item {
	s16	str_idx;
	s16	stat_idx;
	u32	pad[3];
};
static_assert(sizeof(struct alder_gmac_stat_item) == 0x10);

/*
 * Vendor VSI stat descriptor table (unnamed .data object at .data+0x2240):
 * 29 6-byte entries, {u16 stat_idx, u16 register_offset, u8 wide, u8 pad}.
 */
struct alder_vsi_stat_item {
	s16	idx;
	s16	reg;
	u8	wide;
	u8	pad;
};
static_assert(sizeof(struct alder_vsi_stat_item) == 6);

extern const struct alder_gmac_stat_item eth_stat_items_alder_gmac[];
extern const struct alder_vsi_stat_item alder_vsi_stat_items[];

/* --------------------------------------------------------- WP7 symbols */
void ppe_reset_stats_items(void *stats, int group, int force);
void ppe_update_stats_switch_alder_ppe(struct switch_mac *mac);
int edma_alder_switch_port_xmit_fast(struct switch_port *port,
				     struct fp_buf *fpb, void *iso_ctx);

#endif /* _ALDER_WP5_H */
