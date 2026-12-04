/* SPDX-License-Identifier: GPL-2.0 */
/*
 * phy_sfp.h - P2-private definitions for the phy_helper SFP/QSFP subsystem.
 *
 * Everything here is internal to phy_sfp.c / phy_sfp_fsm.c /
 * phy_sfp_eeprom.c / phy_sfp_quirks.c / phy_i2c_gpio.c.  The two
 * consumer-visible objects (struct sfp_of, struct phy_sfp) live in
 * phy_helper.h because they are part of the module ABI.
 */
#ifndef _PHY_SFP_H
#define _PHY_SFP_H

#include <linux/types.h>
#include <linux/i2c.h>
#include <linux/gpio/consumer.h>
#include <linux/of.h>
#include <linux/of_gpio.h>
#include <linux/platform_device.h>
#include <linux/mutex.h>
#include <linux/jiffies.h>
#include <linux/delay.h>
#include <linux/bitops.h>
#include <linux/bitmap.h>
#include <linux/slab.h>
#include <linux/string.h>
#include <linux/module.h>
#include "phy_helper.h"

/* ------------------------------------------------------------ constants */

/* SFP module identifier values (SFF-8024 / SFF-8636). */
#define SFP_ID_QSFP		0x0c
#define SFP_ID_QSFP_PLUS	0x0d
#define SFP_ID_QSFP28		0x11
#define SFP_ID_QSFP_DD		0x18
#define SFP_ID_QSFP56		0x1e
#define SFP_ID_QSFP_CMIS	0x20

/* Per-lane state bits (vendor phy_sfp.state[] numbering). */
#define SFP_ST_PRESENT		0x00001
#define SFP_ST_TX_DISABLE	0x00002
#define SFP_ST_TX_FAULT		0x00004
#define SFP_ST_LOS		0x00008
#define SFP_ST_RS0		0x00010
#define SFP_ST_RS1		0x00020
#define SFP_ST_QSFP_RESETN	0x00040
#define SFP_ST_QSFP_MODSELN	0x00080
#define SFP_ST_QSFP_LPMODE	0x00100
#define SFP_ST_QSFP_RS0		0x00200
/* Vendor bits with less obvious names, used by the FSM. */
#define SFP_ST_EEPROM_OK	0x00800
#define SFP_ST_AUTONEG_OFF	0x00400
#define SFP_ST_A0_PENDING	0x02000
#define SFP_ST_A0_VALID		0x04000
#define SFP_ST_FSM_ERROR	0x01000	/* set by the module_error state */
#define SFP_ST_VENDOR_QUIRK	0x08000	/* GPON/ONU vendor-name quirk */
#define SFP_ST_SPECIAL		0x10000
#define SFP_ST_ATTACHED		0x20000

/* sfp->flags (vendor +0x30). */
#define SFP_FLAG_VENDOR_QTAG	BIT(0)
#define SFP_FLAG_ADV_CTRL	BIT(1)
#define SFP_FLAG_MAC_MODE_CTRL	BIT(2)
#define SFP_FLAG_RATE_MATCHING	BIT(3)

/* GPIO face bits (vendor +0x74/+0x78 numbering). */
#define SFP_GPIO_PRESENT	0
#define SFP_GPIO_TX_DISABLE	1
#define SFP_GPIO_TX_FAULT	2
#define SFP_GPIO_LOS		3
#define SFP_GPIO_RS0		4
#define SFP_GPIO_RS1		5
#define SFP_GPIO_QSFP_RESETN	6
#define SFP_GPIO_QSFP_MODSELN	7
#define SFP_GPIO_QSFP_LPMODE	8
#define SFP_GPIO_QSFP_RS0	9
#define SFP_GPIO_OUTPUT_MASK	0x1f2	/* bits driven as outputs */

/* Firmware timing defaults (ms), vendor FUN_00109b8c. */
#define SFP_T_START_UP_SLOW	400
#define SFP_T_START_UP		300
#define SFP_T_START_UP_RM	90000
#define SFP_T_WAIT		300
#define SFP_T_INIT_QSFP		2000
#define SFP_T_INIT_SFP		1000
#define SFP_T_RETRY_DEFAULT	1000

/* FSM state ids (vendor phy_sfp+0x210 function pointers). */
enum sfp_fsm_state {
	SFP_SM_NONE = 0,
	SFP_SM_MODULE_NOT_READY,
	SFP_SM_MODULE_PROBE,
	SFP_SM_MODULE_HIGH_POWER,
	SFP_SM_TX_ENABLE,
	SFP_SM_TX_OK,
	SFP_SM_MODULE_ERROR,
};

/* FSM events.  Values are the vendor's; several are unnamed in 5.6.3. */
enum sfp_sm_event {
	SFP_E_ZERO		= 0,
	SFP_E_INSERT		= 1,	/* module state changed / enter */
	SFP_E_REMOVE		= 2,	/* exit / detach */
	SFP_E_DEV_DOWN		= 3,
	SFP_E_DEV_UP		= 4,
	SFP_E_DEV_DOWN2		= 5,
	SFP_E_DEV_UP2		= 6,
	SFP_E_TX_FAULT		= 7,
	SFP_E_TX_CLEAR		= 8,
	SFP_E_LOS_HIGH		= 9,
	SFP_E_LOS_LOW		= 10,
	SFP_E_STATE_CHANGED	= 11,
	SFP_E_AUX_LOW		= 12,
	SFP_E_AUX_HIGH		= 13,
	SFP_E_OUTPUTS		= 14,
	SFP_E_TIMEOUT		= 15,
};

/* Operations class selected from the module identifier. */
enum sfp_kind {
	SFP_KIND_SFP = 0,
	SFP_KIND_QSFP,
	SFP_KIND_QSFP_DD,
};

/* GPIO face: vendor used the sfp_gpio_* or qsfp_gpio_* callbacks. */
enum sfp_gpio_kind {
	SFP_GPIO_FACE_SFP = 0,
	SFP_GPIO_FACE_QSFP,
};

/* --------------------------------------------------- i2c-gpio objects */
/*
 * The bit-banged/expander i2c helpers are exported for other RouterOS
 * modules (al.ko, qca_nss_gmac.ko, ath8327.ko).  The vendor object layouts
 * are reproduced exactly; alignment is natural (u32 first).
 *
 * struct phy_i2c_gpio is the PCA9555-compatible expander state:
 *   regs 0/1 input, 2/3 output, 4/5 config A, 6/7 config B (1 = input).
 */
struct phy_i2c_gpio {
	u32		adapter_nr;	/* +0x00 */
	u32		address;	/* +0x04 8-bit i2c address */
	u8		in[2];		/* +0x08 input cache */
	u8		out[2];		/* +0x0a output registers */
	u8		config_a[2];	/* +0x0c regs 4/5 */
	u8		config_b[2];	/* +0x0e regs 6/7 (1 = input) */
	unsigned long	stamp;		/* +0x10 jiffies of last input read */
};

/*
 * struct phy_i2c_sfp - 0x100-byte SFP EEPROM cache plus the adapter number
 * used by i2c_sfp_try_get()/i2c_sfp_set().
 */
struct phy_i2c_sfp {
	u8		eeprom[0x100];	/* +0x000 A0; A2 at +0x80 */
	u8		valid;		/* +0x100 bit0: A0 page loaded */
	u8		reserved_101[3];
	u32		adapter_nr;	/* +0x104 */
};

/* ------------------------------------------------------ cross-file API */

/* phy_sfp.c - identifier and state helpers. */
bool sfp_ident_is_qsfp(u8 ident);
bool sfp_ident_is_qsfpdd(u8 ident);
bool sfp_ident_is_qsfp_plus(u8 ident);
bool sfp_ident_is_qsfpdd_family(u8 ident);
bool sfp_ident_is_qsfp_family(u8 ident);
bool sfp_is_sfp_like(struct phy_sfp *sfp);
int sfp_ident_changed(u8 old_ident, u8 new_ident);
bool sfp_state_has(struct phy_sfp *sfp, u32 mask);
bool sfp_supports_feature(struct phy_sfp *sfp, u32 mask);
bool sfp_rate_match_allowed(struct phy_sfp *sfp, u32 mask);
void sfp_output_update(struct phy_sfp *sfp, u32 state0);
void sfp_apply_state(struct phy_sfp *sfp, const u32 *state);
void sfp_set_tx_disable_all(struct phy_sfp *sfp, bool disable);
void sfp_set_legacy_modes(struct phy_sfp *sfp, bool enable);
void sfp_set_timer_ms(struct phy_sfp *sfp, u32 ms);
void sfp_select_ops(struct phy_sfp *sfp, u8 ident);
void sfp_set_timings(struct phy_sfp *sfp);
bool sfp_qsfp_ready(struct phy_sfp *sfp);
bool sfp_alloc_qbuf(struct phy_sfp *sfp);
void sfp_qsfp_set_present(struct phy_sfp *sfp, bool present);
int sfp_rate_select_config(struct phy_sfp *sfp, bool enable);
const char *sfp_name(struct phy_sfp *sfp);

/* phy_sfp.c - GPIO faces. */
u32 sfp_gpio_state_get(struct phy_sfp *sfp);
void sfp_gpio_state_set(struct phy_sfp *sfp, u32 state);
u32 sfp_qsfp_gpio_state_get(struct phy_sfp *sfp);
void sfp_qsfp_gpio_state_set(struct phy_sfp *sfp, u32 state);

/* phy_sfp.c - soft (EEPROM register) state. */
int sfp_soft_set_state(struct phy_sfp *sfp, const u32 *state);
int sfp_soft_get_state(struct phy_sfp *sfp, u32 *state);
bool sfp_soft_los_status(struct phy_sfp *sfp, bool raw);

/* phy_sfp_eeprom.c - raw i2c and EEPROM access. */
int sfp_i2c_read(struct phy_sfp *sfp, u8 page, u8 off, void *buf, size_t len);
int sfp_i2c_write_byte(struct phy_sfp *sfp, u8 page, u8 off, u8 val);
int sfp_i2c_set_page(struct phy_sfp *sfp, u8 page);
void sfp_mux_deselect(struct phy_sfp *sfp);
int sfp_find_i2c_mux_core(struct device *dev, void *data);
int sfp_sfp_eeprom_read(struct phy_sfp *sfp, void *buf, u32 off, u32 len);
int sfp_sfp_eeprom_write(struct phy_sfp *sfp, void *buf, u32 off, u32 len);
int sfp_qsfp_eeprom_read(struct phy_sfp *sfp, void *buf, u32 off, u32 len);
int sfp_qsfp_eeprom_write(struct phy_sfp *sfp, void *buf, u32 off, u32 len);
int sfp_qsfp_page_read(struct phy_sfp *sfp, u32 start, u32 end);

/* phy_sfp_fsm.c */
void sfp_sm_event(struct phy_sfp *sfp, u32 event);
int sfp_sm_probe_eeprom(struct phy_sfp *sfp);

/* phy_sfp_quirks.c */
void sfp_link_mode_defaults(struct phy_sfp *sfp);
void sfp_qsfp_mode_fixup(struct phy_sfp *sfp);
void sfp_get_vendor_name(struct phy_sfp *sfp, char *dst);
bool sfp_vendor_is_rj02(struct phy_sfp *sfp);
bool sfp_vendor_is_rj10(struct phy_sfp *sfp);
int sfp_copper_write_link_modes(struct phy_sfp *sfp, u16 modes);

/* Mode-bitmap helpers used by the FSM/quirks files. */
static inline void sfp_mode_set_public(struct phy_sfp *sfp, unsigned int bit)
{
	phy_link_mode_set(sfp->supported, bit);
}

static inline void sfp_mode_clear_public(struct phy_sfp *sfp,
					 unsigned int bit)
{
	if (bit < 64)
		sfp->supported[0] &= ~BIT_ULL(bit);
	else if (bit < 128)
		sfp->supported[1] &= ~BIT_ULL(bit - 64);
}

/* phy_helper.h declares the exported/internal entry points themselves. */

#endif /* _PHY_SFP_H */
