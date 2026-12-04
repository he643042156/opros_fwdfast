/* SPDX-License-Identifier: GPL-2.0 */
/*
 * phy_helper.h - frozen public ABI of the RouterOS phy_helper.ko port.
 *
 * Reconstructed from RouterOS 7.26beta7 arm64 phy_helper.ko (Linux 5.6.3,
 * module author "Airoha", description "Airoha EN8801S PHY drivers") for the
 * XG-040G-MD / IPQ9574 target and Linux 6.18.60.
 *
 * This module is a pure PHY library: it registers no character device, no
 * netlink family and no proc entry.  Consumers (switch.ko, alder_eth.ko)
 * embed struct phy inside their own per-port objects and call the exported
 * functions below.  The layout of struct phy, struct phy_ops and the two
 * 0x88-byte settings blocks is therefore hard ABI and is asserted at build
 * time.
 *
 * Byte offsets come from the vendor disassembly (see NOTES_P1.md):
 *   - struct phy            0x310 bytes, verified by the vendor init_module
 *                           printk("sizeof(struct phy):%u\n", 0x310)
 *   - struct phy_ops        0x50 bytes, 10 pointers, base-chain lookup
 *   - settings block        0x88 bytes: 8-byte link header, then a 0x60-byte
 *                           vendor-private ethtool blob, pause and FEC params
 *
 * IMPORTANT: the 0x60-byte settings view is the VENDOR PRIVATE ethtool
 * layout.  It happens to align with the 6.18 struct ethtool_link_ksettings
 * (speed 0x04, duplex 0x08, autoneg 0x0b, link_modes.supported 0x30,
 * advertising 0x40, lp_advertising 0x50 inside the view), so
 * phy_get_settings()/phy_set_settings() can memcpy it directly into the
 * kernel ethtool structure.  The compile-time asserts below prove that
 * alignment and must never be relaxed.
 */
#ifndef _PHY_HELPER_H
#define _PHY_HELPER_H

#include <linux/types.h>
#include <linux/list.h>
#include <linux/mii.h>
#include <linux/ethtool.h>
#include <linux/of.h>
#include <linux/timer.h>
#include <linux/workqueue.h>
#include <linux/device.h>

struct phy;
struct phy_ops;
struct phy_group;
struct phy_sfp;
struct sfp_of;

/* ---------------------------------------------------------------- state */

/*
 * phy->state is the u16 at phy+0x18c (the middle word of the u64 at
 * phy+0x188).  The vendor tests it as a word and, in a few places, as bit
 * 0x27/0x2a of the combined u64; both spellings are equivalent.
 */
#define PHY_ST_DUPLEX		0x0001	/* current duplex (full=1) */
#define PHY_ST_SETUP		0x0002	/* phy_setup() ran */
#define PHY_ST_ENABLED		0x0004	/* phy_enable() ran */
#define PHY_ST_REGS_DEBUG	0x0008	/* phy_cl22/cl45 trace printing */
#define PHY_ST_LINK_VALID	0x0010	/* settings valid / re-read needed */
#define PHY_ST_EEPROM_OK	0x0020	/* A0/A2 checksum result */
#define PHY_ST_EEPROM_A2	0x0040	/* validate the A2 page */
#define PHY_ST_SFP		0x0080	/* SFP/QSFP cage present (u64 bit39) */
#define PHY_ST_USE_MAC_LINK	0x0200	/* phy_get_link() returns mac_link */
#define PHY_ST_CARRIER		0x0400	/* carrier-on seen by the poll path */

/* ------------------------------------------------------------ settings */

/*
 * struct phy_settings - the 0x60-byte vendor-private ethtool blob.
 *
 * This is the view at block+0x08 (phy+0x60 active, phy+0xe8 requested).
 * phy_get_settings()/phy_set_settings() memcpy exactly these 0x60 bytes.
 * Field names follow the 6.18 ethtool_link_settings where the offset lines
 * up; sfp_flags/mode_map* are vendor-private (they live in the reserved
 * area of the kernel structure and are ignored by the kernel).
 */
struct phy_settings {
	u32	cmd;			/* +0x00 */
	u32	speed;			/* +0x04 Mbps */
	u8	duplex;			/* +0x08 */
	u8	port;			/* +0x09 */
	u8	phy_address;		/* +0x0a */
	u8	autoneg;		/* +0x0b (requested block: media/sfp mode) */
	u8	mdio_support;		/* +0x0c (vendor: duplex + 1) */
	u8	eth_tp_mdix;		/* +0x0d */
	u8	eth_tp_mdix_ctrl;	/* +0x0e */
	u8	link_mode_masks_nwords;	/* +0x0f */
	u8	transceiver;		/* +0x10 */
	u8	master_slave_cfg;	/* +0x11 */
	u8	master_slave_state;	/* +0x12 */
	u8	rate_matching;		/* +0x13 */
	u32	sfp_flags;		/* +0x14 vendor SFP status bits */
	u32	reserved_18;		/* +0x18 */
	u64	mode_map0;		/* +0x1c vendor link-mode mask */
	u64	mode_map1;		/* +0x24 vendor link-mode mask */
	u32	reserved_2c;		/* +0x2c */
	u64	supported[2];		/* +0x30 ETHTOOL_LINK_MODE mask */
	u64	advertising[2];		/* +0x40 ETHTOOL_LINK_MODE mask */
	u64	lp_advertising[2];	/* +0x50 ETHTOOL_LINK_MODE mask */
} __packed;

/*
 * Vendor pause/FEC parameter layouts (5.6.3 order).  The 6.18 kernel UAPI
 * structs differ: ethtool_pauseparam grew a separate "autoneg" word and
 * ethtool_fecparam swapped active_fec/fec.  The block keeps the vendor
 * byte layout; the exported wrappers translate field by field.
 */
struct phy_pauseparam {
	u32	autoneg;	/* +0x68 */
	u32	rx_pause;	/* +0x6c */
	u32	tx_pause;	/* +0x70 */
	u32	reserved;	/* +0x74 vendor second pause-mode flag */
} __packed;

struct phy_fecparam {
	u32	cmd;		/* +0x78 */
	u32	fec;		/* +0x7c */
	u32	active_fec;	/* +0x80 */
	u32	reserved;	/* +0x84 */
} __packed;

/*
 * struct phy_settings_block - one 0x88-byte vendor settings block.
 *
 * phy->settings (active) is at phy+0x58, phy->requested is at phy+0xe0.
 * The first 8 bytes are the vendor link header, then the ethtool blob at
 * +0x08, pause at +0x68 and FEC at +0x78.
 *
 * The task-level field map "speed 0x0c, duplex 0x10, autoneg 0x13" refers
 * to this block view; "bitmaps 0x40/0x50" refer to the embedded settings
 * view (supported[1]/advertising[1] here coincide with those bytes).
 */
struct phy_settings_block {
	u16	link;			/* +0x00 */
	u16	mac_link;		/* +0x02 */
	u32	reserved_04;		/* +0x04 */
	u32	cmd;			/* +0x08 settings view +0x00 */
	u32	speed;			/* +0x0c settings view +0x04 */
	u8	duplex;			/* +0x10 settings view +0x08 */
	u8	port;			/* +0x11 settings view +0x09 */
	u8	phy_address;		/* +0x12 settings view +0x0a */
	u8	autoneg;		/* +0x13 settings view +0x0b */
	u8	mdio_support;		/* +0x14 settings view +0x0c */
	u8	eth_tp_mdix;		/* +0x15 settings view +0x0d */
	u8	eth_tp_mdix_ctrl;	/* +0x16 settings view +0x0e */
	u8	link_mode_masks_nwords;	/* +0x17 settings view +0x0f */
	u8	transceiver;		/* +0x18 settings view +0x10 */
	u8	master_slave_cfg;	/* +0x19 settings view +0x11 */
	u8	master_slave_state;	/* +0x1a settings view +0x12 */
	u8	rate_matching;		/* +0x1b settings view +0x13 */
	u32	sfp_flags;		/* +0x1c settings view +0x14 */
	u32	reserved_20;		/* +0x20 */
	u64	mode_map0;		/* +0x24 settings view +0x1c */
	u64	mode_map1;		/* +0x2c settings view +0x24 */
	u32	reserved_34;		/* +0x34 */
	u64	supported[2];		/* +0x38 settings view +0x30 */
	u64	advertising[2];		/* +0x48 settings view +0x40 */
	u64	lp_advertising[2];	/* +0x58 settings view +0x50 */
	struct phy_pauseparam pause;	/* +0x68 (16 bytes) */
	struct phy_fecparam	fec;	/* +0x78 (16 bytes) */
} __packed;

/* ------------------------------------------------------------- ops table */

/*
 * struct phy_ops - 0x50 bytes, base-chain dispatch.
 *
 * Lookup semantics: walk ->base until a non-NULL slot is found.  The
 * exported default table (phy_default_ops) fills init/enable/disable/
 * set_settings/get_settings/dump; backend tables (P3/P4) fill the rest.
 */
struct phy_ops {
	const struct phy_ops *base;	/* +0x00 */
	void (*init)(struct phy *phy);	/* +0x08 */
	void (*cleanup)(struct phy *phy);	/* +0x10 */
	void (*enable)(struct phy *phy);	/* +0x18 */
	void (*disable)(struct phy *phy);	/* +0x20 */
	void (*set_settings)(struct phy *phy, const void *settings); /* +0x28 */
	void (*get_settings)(struct phy *phy, void *settings);	/* +0x30 */
	void (*dump)(struct phy *phy);	/* +0x38 */
	int (*read_eeprom)(struct phy *phy, void *buf, u32 off, u32 len);
					/* +0x40 */
	int (*write_eeprom)(struct phy *phy, void *buf, u32 off, u32 len);
					/* +0x48 */
};

/* --------------------------------------------------------------- group */

/*
 * struct phy_group - lanes sharing one PHY address group.
 * Allocated with kzalloc(128) by phy_group_alloc(); ports[] is a separate
 * lanes*8-byte array.
 */
struct phy_group {
	struct device_node *of_node;	/* +0x00 */
	struct phy **ports;		/* +0x08 */
	void *priv;			/* +0x10 (mtd/firmware context) */
	u16 lanes;			/* +0x18 */
	u8 flags;			/* +0x1a (SFP FSM latch) */
	u8 reserved_1b[5];		/* +0x1b */
};

/* -------------------------------------------------------------- struct phy */

/*
 * struct phy - the 0x310-byte per-port PHY object.
 *
 * The consumer allocates and zeroes it and fills in mii, link_changed and
 * (optionally) sfp_of.  The first 0x2c0 bytes are layout-compatible with
 * the ported switch.ko struct switch_phy; the remaining 0x50 bytes hold the
 * SFP runtime/private/SDK state.
 */
struct phy {
	const struct phy_ops *ops;		/* +0x000 */
	struct mii_if_info mii;			/* +0x008 */
	void (*link_changed)(struct phy *phy);	/* +0x038 */
	u32 retry;				/* +0x040 poll retry counter */
	u32 reserved_044;			/* +0x044 */
	struct list_head poll_list;		/* +0x048 global poll list */
	struct phy_settings_block settings;	/* +0x058 active block */
	struct phy_settings_block requested;	/* +0x0e0 requested block */
	struct {				/* +0x168 SFP lane mode state */
		void *mode;			/* +0x168 */
		u32 lane;			/* +0x170 */
		u32 reserved_174;		/* +0x174 */
		u64 data0;			/* +0x178 */
		u64 data1;			/* +0x180 */
	} sfp_mode;				/* +0x168..+0x187 */
	union {
		u64 status;			/* +0x188 */
		struct {
			u32 status_lo;		/* +0x188 */
			u16 state;		/* +0x18c */
			u16 status_hi;		/* +0x18e */
		};
	};
	u8 reserved_190[4];			/* +0x190 */
	u8 eeprom[0x100];			/* +0x194 A0 page, A2 at +0x80 */
	u32 reserved_294;			/* +0x294 */
	unsigned long eeprom_stamp;		/* +0x298 */
	u8 reserved_2a0[8];			/* +0x2a0 */
	unsigned long link_down_stamp;		/* +0x2a8 */
	void *misc_ops;				/* +0x2b0 */
	struct phy_group *group;		/* +0x2b8 */
	struct sfp_of *sfp_of;			/* +0x2c0 (switch_port->sfp) */
	struct phy_sfp *sfp;			/* +0x2c8 SFP runtime */
	u8 priv[0x38];				/* +0x2d0 per-driver private */
	void *mtd;				/* +0x308 Marvell SDK context */
};

#define PHY_HELPER_PHY_SIZE		0x310
#define PHY_HELPER_OPS_SIZE		0x50
#define PHY_HELPER_GROUP_SIZE		0x20
#define PHY_HELPER_SETTINGS_SIZE	0x88
#define PHY_HELPER_SETTINGS_VIEW_SIZE	0x60

/*
 * Byte-address helpers.  The vendor structs are packed (u64 bitmaps sit at
 * 4-byte-aligned offsets), so never take the address of a packed member
 * directly: these macros cast through u8 * instead.
 */
#define PHY_ACTIVE_BLOCK(p) \
	((struct phy_settings_block *)((u8 *)(p) + offsetof(struct phy, settings)))
#define PHY_REQUESTED_BLOCK(p) \
	((struct phy_settings_block *)((u8 *)(p) + offsetof(struct phy, requested)))
#define PHY_BLOCK_MEMBER(b, m) \
	((void *)((u8 *)(b) + offsetof(struct phy_settings_block, m)))
#define PHY_FORCED_MODE(p) \
	(*(u8 *)((u8 *)PHY_REQUESTED_BLOCK(p) + \
		 offsetof(struct phy_settings_block, mode_map0) + 4))

/* ------------------------------------------------------- link-mode table */

/* One entry of the vendor .rodata+0x3e8 table (34 entries, 8 bytes each). */
struct phy_link_mode {
	u32 speed;		/* Mbps */
	u8 mode;		/* ETHTOOL_LINK_MODE_*_BIT */
	u8 lanes;		/* lanes required by this mode */
	u8 reserved[2];
};

extern const struct phy_link_mode phy_link_mode_table[34];

/* ------------------------------------------------------------ macsec blobs */

/* The vendor exports two zero-initialised 0x98-byte .bss blobs. */
struct phy_macsec_blob {
	u8 raw[0x98];
};

/* -------------------------------------------------------- exported data */

extern struct phy_ops phy_default_ops;

extern struct phy_ops phy_qca8081_ops;
extern struct phy_ops phy_atheros_led_ops;
extern struct phy_ops phy_atheros_ops;
extern struct phy_ops phy_mv_88e1780_ops;
extern struct phy_ops phy_mv_88e1545_ops;
extern struct phy_ops phy_mv_88e1548_ops;
extern struct phy_ops phy_marvel_ops;
extern struct phy_ops phy_mv_88x3610_ops;
extern struct phy_ops phy_mv_88x3540_ops;
extern struct phy_ops phy_mv_88e2110_ops;
extern struct phy_ops phy_mv_88x3310_ops;
extern struct phy_ops phy_en8811_ops;
extern struct phy_ops phy_airoha_ops;
extern struct phy_ops phy_mediatek_ops;

extern struct phy_macsec_blob macsec_empty_ops;
extern struct phy_macsec_blob macsec_nss_ops;

/* ------------------------------------------- exported core: cl22/cl45/mmd */

u16 phy_cl22_rd(struct phy *phy, int reg);
void phy_cl22_wr(struct phy *phy, int reg, u16 val);
bool phy_cl22_is_ready(struct phy *phy);
void phy_cl22_set(struct phy *phy, int reg, u16 bits);
void phy_cl22_clear(struct phy *phy, int reg, u16 bits);
void phy_cl22_mod(struct phy *phy, int reg, u16 mask, u16 val);
void phy_cl22_reset(struct phy *phy);
void phy_cl22_dump(struct phy *phy, u32 first, u32 last);

u16 phy_cl45_rd(struct phy *phy, int devad, int reg);
void phy_cl45_wr(struct phy *phy, int devad, int reg, u16 val);
void phy_cl45_bit(struct phy *phy, int devad, int reg, u16 mask, int value);
void phy_cl45_set(struct phy *phy, int devad, int reg, u16 bits);
void phy_cl45_clear(struct phy *phy, int devad, int reg, u16 bits);
void phy_cl45_mod(struct phy *phy, int devad, int reg, u16 mask, u16 val);
void phy_cl45_wait(struct phy *phy, int devad, int reg, u16 mask, u16 val,
		   int timeout);

u16 phy_mmd_rd(struct phy *phy, int devad, int reg);
void phy_mmd_wr(struct phy *phy, int devad, int reg, u16 val);

/* --------------------------------------------- exported core: lifecycle */

struct phy_group *phy_group_alloc(u32 lanes, struct device_node *np);
void phy_group_free(struct phy_group *group);
const struct phy_ops *phy_get_ops_from_dt(struct device_node *np);
void phy_setup(struct phy *phy);
void phy_cleanup(struct phy *phy);
void phy_enable(struct phy *phy);
void phy_disable(struct phy *phy);
void phy_force_disable(struct phy *phy);
void phy_reapply_settings(struct phy *phy);
void phy_manual_update(struct phy *phy);
u16 phy_get_link(struct phy *phy);
void phy_dump(struct phy *phy);

/* ---------------------------------------------- exported core: settings */

int phy_get_settings(struct phy *phy, struct ethtool_link_ksettings *cmd);
int phy_set_settings(struct phy *phy,
		     const struct ethtool_link_ksettings *cmd);
void phy_get_pauseparam(struct phy *phy, struct ethtool_pauseparam *p);
int phy_set_pauseparam(struct phy *phy, const struct ethtool_pauseparam *p);
void phy_get_fecparam(struct phy *phy, struct ethtool_fecparam *f);
int phy_set_fecparam(struct phy *phy, const struct ethtool_fecparam *f);

void phy_default_init(struct phy *phy);
void phy_default_enable(struct phy *phy);
void phy_default_disable(struct phy *phy);
void phy_default_dump(struct phy *phy);
void phy_default_get_settings(struct phy *phy, void *settings);
void phy_default_set_settings(struct phy *phy, const void *settings);
void phy_default_set_adv(struct phy *phy, u32 speed, char duplex, char sfp,
			 u32 flags);
void phy_default_set_adv_sfp(struct phy *phy, u64 speed, u64 flags, u32 mode);
void phy_resolve_pause2(struct phy *phy, struct phy_settings_block *b,
			u32 bmsr, u32 bmsr_lp);

/* ------------------------------------------------ exported core: eeprom */

int phy_read_eeprom(struct phy *phy, void *data, struct ethtool_eeprom *ee);
int phy_write_eeprom(struct phy *phy, void *data, struct ethtool_eeprom *ee);
int phy_read_eeprom_from_ethtool(struct phy *phy, void *data,
				 struct ethtool_eeprom *ee);
int phy_write_eeprom_from_ethtool(struct phy *phy, void *data,
				  struct ethtool_eeprom *ee);

/* ------------------------------------------------- exported: SFP (WP P2) */

struct sfp_of *sfp_of_init(void);
struct sfp_of *sfp_of_get(struct device_node *from);
void sfp_request_gpios(struct sfp_of *sfp);
void sfp_free_gpios(struct sfp_of *sfp);
u32 sfp_get_drvinfo(struct phy *phy);

/* -------------------------------------------- exported: i2c-gpio (WP P2) */

void i2c_gpio_init(void *cfg, u32 arg1, u32 arg2);
void i2c_gpio_config(struct device *dev, u32 line, unsigned long flags,
		     u32 arg);
void i2c_gpio_set(struct device *dev, unsigned long line, u32 value);
bool i2c_gpio_get(struct device *dev, u32 line);
void i2c_sfp_reset(void *sfp);
void i2c_sfp_set(struct device *dev, u8 *buf, u32 len);
void i2c_sfp_try_get(void *adapter, void *buf, u16 addr, u16 reg, u32 len);

/* ---------------------------------- internal cross-package: SFP runtime */
/*
 * Implemented by P2 (phy_sfp*.c).  P1 only calls these; the partial P1
 * module links against weak stubs in phy_stubs_wip.c until P2 lands.
 */
struct phy_sfp *phy_sfp_create(struct sfp_of *sfp_of, struct phy *phy);
void phy_sfp_destroy(struct phy_sfp *sfp);
void phy_sfp_check_state(struct phy_sfp *sfp);
void phy_sfp_get_state(struct phy_sfp *sfp, u32 *state);	/* 8 lanes */
bool phy_sfp_set_state(struct phy_sfp *sfp, const u32 *state);
void *phy_sfp_get_eeprom(struct phy_sfp *sfp);
int phy_sfp_read_eeprom(struct phy_sfp *sfp, void *buf, u32 off, u32 len);
int phy_sfp_write_eeprom(struct phy_sfp *sfp, void *buf, u32 off, u32 len);
int phy_sfp_eeprom_read_direct(struct phy_sfp *sfp, void *buf, u32 off,
			       u32 len);
int phy_sfp_eeprom_write_direct(struct phy_sfp *sfp, void *buf, u32 off,
				u32 len);
bool phy_sfp_has_adv_ctrl(struct phy_sfp *sfp);
bool phy_sfp_has_mac_mode_ctrl(struct phy_sfp *sfp);
bool phy_sfp_has_rate_matching(struct phy_sfp *sfp);
bool phy_sfp_copper_adjust_mac_mode(struct phy_sfp *sfp);
void phy_sfp_copper_set_link_modes(struct phy_sfp *sfp, u32 modes);
u32 phy_sfp_get_copper_speed(struct phy_sfp *sfp);
void phy_sfp_get_supported(struct phy_sfp *sfp, u64 *modes);

/* ------------------------------------------ internal cross-package: mtd */
/*
 * P5 owns marvell_mtd.h; P4's phy_marvell_88x.c includes it directly.
 * P1 deliberately does not redeclare mtd_init()/mtd_get()/mtd_cleanup() to
 * avoid type drift with the concurrently written SDK header.
 */

/* ---------------------------------------------- internal cross-package: hwmon */
/* Owned and registered by P4 (phy_mv_88x3310_init); P1 provides callbacks. */
ssize_t hwmon_show_temp_label(struct device *dev,
			      struct device_attribute *attr, char *buf);
ssize_t hwmon_show_temp_x36x0(struct device *dev,
			      struct device_attribute *attr, char *buf);
ssize_t hwmon_show_temp_e21x0_x35x0(struct device *dev,
				    struct device_attribute *attr, char *buf);
ssize_t hwmon_show_temp_x33x0(struct device *dev,
			      struct device_attribute *attr, char *buf);

/* ------------------------------------------------ internal core helpers */

const char *phy_name(struct phy *phy);
void phy_reset_settings(struct phy_settings_block *b);
void phy_reset_status_block(struct phy *phy);
void phy_call_set_settings(struct phy *phy);
void phy_reinit_lane(struct phy *phy);
void phy_force_requested_settings(struct phy *phy);
u32 phy_get_capabilities(struct phy *phy);
void phy_update_state(struct phy *phy);
void phy_update_link_modes(struct phy *phy, struct phy_settings_block *req);
void phy_refresh_settings(struct phy *phy);
void phy_get_sfp_settings(struct phy *phy, struct phy_settings_block *b,
			  struct phy_sfp *sfp);
void phy_default_set_pause(struct phy *phy, struct phy_settings_block *b);
struct phy_link_mode *phy_calc_link_modes(struct phy *phy,
					  struct phy_settings_block *req,
					  unsigned long *modes);

bool phy_sfp_of_is_sfp(const struct sfp_of *sfp_of);
bool phy_sfp_of_is_qsfp(const struct sfp_of *sfp_of);
bool phy_is_lane0(struct phy *phy);
struct phy *phy_lane0(struct phy *phy);
struct phy_sfp *phy_lane_sfp(struct phy *phy);

void phy_link_mode_set(u64 *map, unsigned int bit);
bool phy_link_mode_test(const u64 *map, unsigned int bit);

int phy_core_init(void);
void phy_core_exit(void);

/* Board-name shims for the vendor get_hcfg()/is_ampere_routerboard(). */
const char *phy_board_name(void);
bool phy_is_ampere_routerboard(void);

/* -------------------------------------------------------- layout checks */

static_assert(sizeof(struct phy_settings) == 0x60);
static_assert(sizeof(struct phy_settings_block) == 0x88);
static_assert(sizeof(struct phy_ops) == 0x50);
static_assert(sizeof(struct phy_group) == 0x20);
static_assert(sizeof(struct phy) == PHY_HELPER_PHY_SIZE);

static_assert(offsetof(struct phy, ops) == 0x000);
static_assert(offsetof(struct phy, mii) == 0x008);
static_assert(offsetof(struct phy, mii.dev) == 0x020);
static_assert(offsetof(struct phy, mii.mdio_read) == 0x028);
static_assert(offsetof(struct phy, mii.mdio_write) == 0x030);
static_assert(offsetof(struct phy, link_changed) == 0x038);
static_assert(offsetof(struct phy, retry) == 0x040);
static_assert(offsetof(struct phy, poll_list) == 0x048);
static_assert(offsetof(struct phy, settings) == 0x058);
static_assert(offsetof(struct phy, requested) == 0x0e0);
static_assert(offsetof(struct phy, sfp_mode) == 0x168);
static_assert(offsetof(struct phy, status) == 0x188);
static_assert(offsetof(struct phy, state) == 0x18c);
static_assert(offsetof(struct phy, eeprom) == 0x194);
static_assert(offsetof(struct phy, eeprom_stamp) == 0x298);
static_assert(offsetof(struct phy, link_down_stamp) == 0x2a8);
static_assert(offsetof(struct phy, misc_ops) == 0x2b0);
static_assert(offsetof(struct phy, group) == 0x2b8);
static_assert(offsetof(struct phy, sfp_of) == 0x2c0);
static_assert(offsetof(struct phy, sfp) == 0x2c8);
static_assert(offsetof(struct phy, priv) == 0x2d0);
static_assert(offsetof(struct phy, mtd) == 0x308);

/* settings block views (assembly-verified) */
static_assert(offsetof(struct phy_settings_block, link) == 0x00);
static_assert(offsetof(struct phy_settings_block, mac_link) == 0x02);
static_assert(offsetof(struct phy_settings_block, cmd) == 0x08);
static_assert(offsetof(struct phy_settings_block, speed) == 0x0c);
static_assert(offsetof(struct phy_settings_block, duplex) == 0x10);
static_assert(offsetof(struct phy_settings_block, autoneg) == 0x13);
static_assert(offsetof(struct phy_settings_block, sfp_flags) == 0x1c);
static_assert(offsetof(struct phy_settings_block, mode_map0) == 0x24);
static_assert(offsetof(struct phy_settings_block, mode_map1) == 0x2c);
static_assert(offsetof(struct phy_settings_block, supported) == 0x38);
static_assert(offsetof(struct phy_settings_block, advertising) == 0x48);
static_assert(offsetof(struct phy_settings_block, lp_advertising) == 0x58);
static_assert(offsetof(struct phy_settings_block, pause) == 0x68);
static_assert(offsetof(struct phy_settings_block, pause.reserved) == 0x74);
static_assert(offsetof(struct phy_settings_block, fec) == 0x78);
static_assert(offsetof(struct phy, settings.cmd) == 0x060);
static_assert(offsetof(struct phy, requested.cmd) == 0x0e8);

/*
 * The vendor-private 0x60-byte view must stay byte-compatible with the
 * 6.18 kernel ethtool structure, because switch.ko passes a kernel
 * ethtool_link_ksettings pointer straight through.
 */
static_assert(offsetof(struct phy_settings, cmd) ==
	      offsetof(struct ethtool_link_ksettings, base.cmd));
static_assert(offsetof(struct phy_settings, speed) ==
	      offsetof(struct ethtool_link_ksettings, base.speed));
static_assert(offsetof(struct phy_settings, duplex) ==
	      offsetof(struct ethtool_link_ksettings, base.duplex));
static_assert(offsetof(struct phy_settings, autoneg) ==
	      offsetof(struct ethtool_link_ksettings, base.autoneg));
static_assert(offsetof(struct phy_settings, supported) ==
	      offsetof(struct ethtool_link_ksettings, link_modes.supported));
static_assert(offsetof(struct phy_settings, advertising) ==
	      offsetof(struct ethtool_link_ksettings, link_modes.advertising));
static_assert(offsetof(struct phy_settings, lp_advertising) ==
	      offsetof(struct ethtool_link_ksettings,
		       link_modes.lp_advertising));

/* The vendor prints sizeof(struct phy) verbatim. */
static_assert(sizeof(struct phy) == 0x310);

/* ====================================================================== */
/* P2 addition: SFP/QSFP descriptors (the sanctioned P2 header append).   */
/*                                                                        */
/* The vendor allocates both objects with kmalloc (sfp_of = 128 bytes,   */
/* phy_sfp = 1024 bytes) and keeps them opaque to the consumer modules.  */
/* P1 only requires that sfp_of starts with the u32 "type" field         */
/* (phy_sfp_of_is_sfp/qsfp() cast the pointer to u32 *).                 */
/* ====================================================================== */

struct gpio_desc;
struct i2c_adapter;
struct i2c_mux_core;
struct platform_device;
struct phy;

/*
 * struct sfp_of - one SFP/QSFP cage parsed from the device tree.
 *
 * Field map (vendor sfp_of_get layout, kept byte-compatible in the
 * consumer-visible prefix; the vendor stores legacy GPIO numbers, P2 keeps
 * both the numbers and the 6.18 gpio_desc pointers):
 *   +0x00 u32  type                 0=SFP, 1=QSFP, 2=QSFP-DD
 *   +0x04 s32  module_present_gpio  legacy gpio number, -1 if absent
 *   +0x08 u8   module_present_polarity
 *   +0x0c s32  tx_disable_gpio      SFP tx-disable / QSFP resetn
 *   +0x10 s32  tx_fault_gpio        SFP tx-fault / QSFP lp-mode
 *   +0x14 s32  rx_lose_gpio         SFP rx-lose / QSFP mod-seln
 *   +0x18 s32  rate_select0_gpio    SFP only
 *   +0x1c s32  rate_select1_gpio    SFP only
 *   +0x20 u8   tx_disable_polarity  (SFP)
 *   +0x21 u8   tx_fault_polarity
 *   +0x22 u8   rx_lose_polarity
 *   +0x23 u8   rate_select0_polarity
 *   +0x24 u8   rate_select1_polarity
 *   +0x25 u8   resetn_polarity      QSFP (vendor stored this at +0x1c)
 *   +0x26 u8   lp_mode_polarity     QSFP (vendor +0x1d)
 *   +0x27 u8   mod_seln_polarity    QSFP (vendor +0x1e)
 *   +0x28 u32  i2c_nr               adapter->nr of the "i2c-bus" phandle
 *   +0x30 ptr  platform_dev         optional i2c-gpio platform device
 *
 * The descriptor pointers are a P2-private extension used for 6.18 gpiod
 * access; consumer modules must not dereference them.
 */
struct sfp_of {
	u32	type;				/* +0x00 */
	s32	module_present_gpio;		/* +0x04 */
	u8	module_present_polarity;	/* +0x08 */
	u8	reserved_09[3];
	s32	tx_disable_gpio;		/* +0x0c */
	s32	tx_fault_gpio;			/* +0x10 */
	s32	rx_lose_gpio;			/* +0x14 */
	s32	rate_select0_gpio;		/* +0x18 */
	s32	rate_select1_gpio;		/* +0x1c */
	u8	tx_disable_polarity;		/* +0x20 */
	u8	tx_fault_polarity;		/* +0x21 */
	u8	rx_lose_polarity;		/* +0x22 */
	u8	rate_select0_polarity;		/* +0x23 */
	u8	rate_select1_polarity;		/* +0x24 */
	u8	resetn_polarity;		/* +0x25 */
	u8	lp_mode_polarity;		/* +0x26 */
	u8	mod_seln_polarity;		/* +0x27 */
	u32	i2c_nr;				/* +0x28 */
	u32	reserved_2c;
	struct platform_device *platform_dev;	/* +0x30 */

	/* P2 private: 6.18 GPIO descriptors (requested by sfp_of_get). */
	struct gpio_desc *module_present_desc;
	struct gpio_desc *tx_disable_desc;	/* QSFP resetn */
	struct gpio_desc *tx_fault_desc;	/* QSFP lp-mode */
	struct gpio_desc *rx_lose_desc;		/* QSFP mod-seln */
	struct gpio_desc *rate_select0_desc;
	struct gpio_desc *rate_select1_desc;
	struct gpio_desc *resetn_desc;		/* QSFP alias of tx_disable */
	struct gpio_desc *lp_mode_desc;		/* QSFP alias of tx_fault */
	struct gpio_desc *mod_seln_desc;	/* QSFP alias of rx_lose */
};

/*
 * struct phy_sfp - the SFP/QSFP runtime (vendor 1024-byte allocation).
 *
 * Field map (vendor phy_sfp_create/check_state offsets).  The vendor keeps
 * a table of callback pointers at +0x1c8..+0x210; the port stores an enum
 * kind + FSM state instead and dispatches with a switch.
 *   +0x000 struct phy *phy                 parent PHY
 *   +0x008 struct i2c_adapter *i2c         adapter of the "i2c-bus" phandle
 *   +0x010 struct i2c_mux_core *muxc       pca954x mux core, optional
 *   +0x018 u32 type                        0=SFP 1=QSFP 2=QSFP-DD
 *   +0x01c u32 lanes                       1 for SFP, DT lanes for QSFP
 *   +0x020 u64 supported[2]                ETHTOOL link-mode mask
 *   +0x030 unsigned long flags             bit0 vendor-name, 1 adv-ctrl,
 *                                          2 mac-mode-ctrl, 3 rate-matching
 *   +0x038 unsigned long work_stamp        100-jiffy periodic work stamp
 *   +0x040 u32 copper_speed                Mbps from A2[0x78]
 *   +0x044 u8  copper_speed_changed
 *   +0x046 u16 copper_link_modes           last written link-mode payload
 *   +0x048 u32 copper_write_state          1 pending, 2 written, 3 verify
 *   +0x04c gpio[6]                         present, tx-disable/resetn,
 *                                          tx-fault/lp-mode, los/mod-seln,
 *                                          rs0, rs1
 *   +0x064 gpio_alt[4]                     QSFP resetn/mod-seln/lp-mode/rs0
 *   +0x074 u32 gpio_pol                    raw polarity bitmap
 *   +0x078 u32 gpio_mask                   present-output/input bitmap
 *   +0x07c u32 output_state                cached raw output bitmap
 *   +0x080 u32 i2c_block                   max i2c transfer chunk (0x10/0x20)
 *   +0x084 u32 t_start_up, +0x088 t_wait, +0x08c t_init  (ms)
 *   +0x090 u8  eeprom[0x100]               A0 cache; A2 page at +0x80
 *   +0x190 u32 page                        QSFP page-select cache
 *   +0x194 u32 adapter_nr
 *   +0x198 u8 *qbuf                        4*0x80 QSFP paged buffer
 *   +0x1a0 u32 state_mask                  0x30430
 *   +0x1a4 u32 caps_mask                   0x3fdf2
 *   +0x1a8 u32 state[8]                    per-lane state
 *   +0x208 unsigned long timer             jiffies deadline
 *   +0x218 u8 retries, +0x21c u32 retry_delay_ms, +0x220 u8 probe_attempts
 */
struct phy_sfp {
	struct phy *phy;			/* +0x000 */
	struct i2c_adapter *i2c;		/* +0x008 */
	struct i2c_mux_core *muxc;		/* +0x010 */
	u32	type;				/* +0x018 */
	u32	lanes;				/* +0x01c */
	u64	supported[2];			/* +0x020 */
	unsigned long flags;			/* +0x030 */
	unsigned long work_stamp;		/* +0x038 */
	u32	copper_speed;			/* +0x040 */
	u8	copper_speed_changed;		/* +0x044 */
	u8	reserved_045;
	u16	copper_link_modes;		/* +0x046 */
	u32	copper_write_state;		/* +0x048 */
	struct gpio_desc *gpio[6];		/* +0x04c */
	struct gpio_desc *gpio_alt[4];		/* +0x064 */
	u32	gpio_pol;			/* +0x074 */
	u32	gpio_mask;			/* +0x078 */
	u32	output_state;			/* +0x07c */
	u32	i2c_block;			/* +0x080 */
	u32	t_start_up;			/* +0x084 ms */
	u32	t_wait;				/* +0x088 ms */
	u32	t_init;				/* +0x08c ms */
	u8	eeprom[0x100];			/* +0x090 */
	u32	page;				/* +0x190 */
	u32	adapter_nr;			/* +0x194 */
	u8	*qbuf;				/* +0x198 */
	u32	state_mask;			/* +0x1a0 */
	u32	caps_mask;			/* +0x1a4 */
	u32	state[8];			/* +0x1a8 */
	u32	kind;				/* P2: SFP/QSFP/QSFP-DD ops */
	u32	gpio_kind;			/* P2: SFP or QSFP GPIO face */
	unsigned long timer;			/* +0x208 */
	u32	fsm;				/* P2: FSM state */
	u8	retries;			/* +0x218 */
	u8	retry_seen;
	u16	reserved_21a;
	u32	retry_delay_ms;			/* +0x21c */
	u8	probe_attempts;			/* +0x220 */
};

#endif /* _PHY_HELPER_H */
