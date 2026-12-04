// SPDX-License-Identifier: GPL-2.0
/*
 * alder_phy_qca808x.c - QCA8084/QCA808x PHY driver embedded in MikroTik
 * alder_eth.ko (RouterOS 7.26beta7, Linux 5.6.3).
 *
 * Ported functions (Ghidra addresses):
 *	phy_qca8084_enable/set_settings/init/get_settings
 *						0x107134..0x107268
 *	qca8084_phy_hw_init			0x108900
 *	qca8084_phy_interface_set_mode		0x1089d8
 *	qca8084_phy_fixup_ability		0x108a68
 *	qca8084_phy_fifo/function_reset		0x108b04/0x108b28
 *	qca8084_phy_speed_fixup			0x108b68
 *	qca8084_phy_*_eee*			0x108cb0..0x108d64
 *	qca808x_phy_mmd_read/write/modify_mmd	0x108dcc..0x108e14
 *	FUN_00108dac/FUN_00108db0		MII read helper
 *	FUN_00108e54				serdes/PCS FIFO reset
 *	qca808x_phy_modify_mii/reset		0x108e98/0x108ed8
 *	qca808x_phy_read/write/modify_debug	0x108f04..0x108fa8
 *	qca808x_phy_get_partner_ability		0x109070
 *	qca808x_phy_get_ability			0x109198
 *	qca808x_phy_set_autoneg_advertisement	0x109328
 *	qca808x_phy_set_force_speed		0x109470
 *	qca808x_phy_get_status			0x1095e0
 *	qca808x_phy_2500caps			0x1096a8
 *	qca808x_phy_fix_get_status		0x109710
 *	qca808x_phy_function_reset		0x1097f8
 *	qca808x_phy_restart_autoneg		0x109844
 *	qca808x_phy_led_init			0x109880
 *	qca808x_phy_init			0x1099cc
 *
 * Register semantics follow the vendor disassembly; the 6.18 mainline
 * qca808x driver only supplies register-name context (it is a different
 * driver model).  The vendor PHY callbacks receive the phy_helper private
 * struct phy: settings block at +0x58, requested at +0xe0.
 */
#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/types.h>
#include <linux/delay.h>
#include <linux/mii.h>
#include <linux/random.h>
#include <linux/string.h>

#include "alder_eth.h"
#include "alder_phy.h"
#include "alder_uniphy.h"
#include "alder_compat.h"

#define MDIO_CL45_FLAG			0x40000000u

/* Functions in this cluster that other WPs reference by vendor symbol. */
int qca8084_phy_fifo_reset(u32 phy_addr, int down);
int qca8084_phy_speed_fixup(u32 phy_addr, int *status);
int qca8084_phy_interface_set_mode(int ctx, int mode);
int qca808x_phy_fix_get_status(u32 phy_addr, int *status);
int qca808x_phy_led_init(u32 phy_addr);
int qca808x_phy_init(u32 phy_addr);
void qca8084_phy_hw_init(u32 phy_addr);
void qca8084_phy_function_reset(u32 phy_addr);
void qca8084_phy_fixup_ability(u32 phy_addr, u32 *ability);
int qca8084_phy_set_eee_adv(u32 phy_addr, u64 adv);
int qca8084_phy_get_eee_adv(u32 phy_addr, u32 *adv);
int qca8084_phy_get_eee_partner_adv(u32 phy_addr, u32 *adv);
int qca8084_phy_get_eee_cap(u32 phy_addr, u32 *adv);
int qca8084_phy_get_eee_status(u32 phy_addr, u32 *status);
u32 qca808x_phy_get_partner_ability(u32 phy_addr);
int qca808x_phy_function_reset(u32 phy_addr);
int qca808x_phy_restart_autoneg(u32 phy_addr);
/* Shared with alder_ssdk_mht.c / alder_uniphy.c (WP3). */
u16 qca808x_phy_mmd_read(u32 phy_addr, u32 mmd, u32 reg);
void qca808x_phy_mmd_write(u32 phy_addr, u32 mmd, u32 reg, u16 val);
void qca808x_phy_modify_mmd(u32 phy_addr, u32 mmd, u32 reg, u16 mask,
			    u16 val);
void qca808x_phy_modify_mii(u32 phy_addr, u32 reg, u16 mask, u16 val);
void qca808x_phy_reset(u32 phy_addr);

/* alder_ssdk_mht.c / alder_uniphy.c (WP3) */
extern int qca_mht_mem_ctrl_set(u32 reg, int value);
extern int mht_interface_uqxgmii_mode_set(void);
extern void ssdk_mht_gcc_clock_init(u32 clock, unsigned long rate);
extern int ssdk_mht_pinctrl_init(void);
extern int mht_uniphy_mode_check(int uniphy, u32 mask);
extern int qca_mht_port_id_get(u32 phy_addr);
extern int mht_uniphy_xpcs_autoneg_restart(int port);
extern int mht_port_speed_clock_set(u32 port, int speed);
extern int mht_uniphy_xpcs_speed_set(u32 port, int speed);
extern int ssdk_mht_port_clk_en_set(u32 port, u32 clk, int enable);
extern int ssdk_mht_port_clk_reset(u32 port, u32 clk);
extern int mht_uniphy_uqxgmii_function_reset(int port);

/* MDIO section helpers (alder_mdio.c; not in the frozen header). */
u32 mdio_section_lock(void);
int mdio_section_unlock(u32 token);

/* -------------------------------------------------- vendor settings block */

struct wp2_phy_settings {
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
	u8	pause[16];		/* +0x68 */
	u8	fec[16];		/* +0x78 */
} __packed;

static_assert(sizeof(struct wp2_phy_settings) == 0x88);
static_assert(offsetof(struct wp2_phy_settings, speed) == 0x0c);
static_assert(offsetof(struct wp2_phy_settings, duplex) == 0x10);
static_assert(offsetof(struct wp2_phy_settings, autoneg) == 0x13);
static_assert(offsetof(struct wp2_phy_settings, supported) == 0x38);
static_assert(offsetof(struct wp2_phy_settings, advertising) == 0x48);

#define WP2_ACTIVE(phy) \
	((struct wp2_phy_settings *)((u8 *)(phy) + 0x58))
#define WP2_REQUESTED(phy) \
	((struct wp2_phy_settings *)((u8 *)(phy) + 0xe0))

/* ------------------------------------------------------- provider externs */

extern struct switch_phy_ops phy_default_ops;		/* phy_helper.ko */

static const struct switch_phy_ops *wp2_base_ops(struct switch_phy *phy)
{
	if (phy->ops)
		return phy->ops->default_ops;

	return &phy_default_ops;
}

static const struct switch_phy_ops *wp2_find_slot(struct switch_phy *phy,
						  unsigned int slot)
{
	const struct switch_phy_ops *ops = wp2_base_ops(phy);
	int guard = 8;

	while (ops && guard--) {
		switch (slot) {
		case 0:
			if (ops->init)
				return ops;
			break;
		case 1:
			if (ops->enable)
				return ops;
			break;
		case 2:
			if (ops->set_settings)
				return ops;
			break;
		case 3:
			if (ops->get_settings)
				return ops;
			break;
		default:
			return NULL;
		}
		ops = ops->default_ops;
	}

	return NULL;
}

static void wp2_call_default_init(struct switch_phy *phy)
{
	const struct switch_phy_ops *ops = wp2_find_slot(phy, 0);

	if (ops)
		ops->init(phy);
}

static void wp2_call_default_enable(struct switch_phy *phy)
{
	const struct switch_phy_ops *ops = wp2_find_slot(phy, 1);

	if (ops)
		ops->enable(phy);
}

static void wp2_call_default_set_settings(struct switch_phy *phy,
					  const void *settings)
{
	const struct switch_phy_ops *ops = wp2_find_slot(phy, 2);

	if (ops)
		ops->set_settings(phy, settings);
}

static void wp2_call_default_get_settings(struct switch_phy *phy,
					  void *settings)
{
	const struct switch_phy_ops *ops = wp2_find_slot(phy, 3);

	if (ops)
		ops->get_settings(phy, settings);
}

/* --------------------------------------------------------- MMD accessors */

u16 qca808x_phy_mmd_read(u32 phy_addr, u32 mmd, u32 reg)
{
	return (u16)alder_mdio_read(0, phy_addr,
				    ((mmd & 0x1f) << 16) | (reg & 0xffff) |
				    MDIO_CL45_FLAG);
}

void qca808x_phy_mmd_write(u32 phy_addr, u32 mmd, u32 reg, u16 val)
{
	alder_mdio_write(0, phy_addr,
			 ((mmd & 0x1f) << 16) | (reg & 0xffff) |
			 MDIO_CL45_FLAG, val);
}

void qca808x_phy_modify_mmd(u32 phy_addr, u32 mmd, u32 reg, u16 mask,
			    u16 val)
{
	u32 old = qca808x_phy_mmd_read(phy_addr, mmd, reg);

	qca808x_phy_mmd_write(phy_addr, mmd, reg,
			      (old & ~(u32)mask) | val);
}

/* FUN_00108db0: plain CL22 read used by the ability/status helpers. */
static u32 qca808x_mii_read(u32 phy_addr, u32 reg)
{
	return alder_mdio_read(0, phy_addr, reg);
}

/* 0x108e98 */
void qca808x_phy_modify_mii(u32 phy_addr, u32 reg, u16 mask, u16 val)
{
	u32 old = qca808x_mii_read(phy_addr, reg);

	alder_mdio_write(0, phy_addr, reg, (old & ~(u32)mask) | val);
}

/* 0x108ed8 */
void qca808x_phy_reset(u32 phy_addr)
{
	u32 val = qca808x_mii_read(phy_addr, 0);

	alder_mdio_write(0, phy_addr, 0, (val | 0x8000) & 0xffff);
}

/* ------------------------------------------------------ debug port access */

/* 0x108f04 */
static u32 qca808x_phy_read_debug(u32 phy_addr, u32 reg)
{
	u32 token, val;

	token = mdio_section_lock();
	mdio_section_write((int)token, (int)phy_addr, 0x1d, reg);
	val = (u32)mdio_section_read((int)token, (int)phy_addr, 0x1e);
	mdio_section_unlock(token);

	return val;
}

/* 0x108f58 */
static void qca808x_phy_write_debug(u32 phy_addr, u32 reg, u32 val)
{
	u32 token;

	token = mdio_section_lock();
	mdio_section_write((int)token, (int)phy_addr, 0x1d, reg);
	mdio_section_write((int)token, (int)phy_addr, 0x1e, val);
	mdio_section_unlock(token);
}

/* 0x108fa8 */
static void qca808x_phy_modify_debug(u32 phy_addr, u32 reg, u32 clear,
				     u32 set)
{
	u32 token, val;

	token = mdio_section_lock();
	mdio_section_write((int)token, (int)phy_addr, 0x1d, reg);
	val = (u32)mdio_section_read((int)token, (int)phy_addr, 0x1e);
	if (val == 0xffff) {
		alder_pr_err("%s: QCA808X_DEBUG_PORT_DATA\n", __func__);
	} else {
		mdio_section_write((int)token, (int)phy_addr, 0x1d, reg);
		mdio_section_write((int)token, (int)phy_addr, 0x1e,
				   (val & ~clear) | set);
	}
	mdio_section_unlock(token);
}

/*
 * FUN_00108e54: toggle the serdes/PCS FIFO reset.  On the QCA8084 package
 * (board runtime bit 24) this is the package FIFO reset; otherwise it is bit
 * 11 of MMD1 register 0x9072 at PHY address + 1.
 */
static int qca808x_phy_fifo_reset_ctl(u32 phy_addr, int down)
{
	u32 set;

	if (g_board_info & ALDER_BOARD_RT_MANHATTAN_PORT)
		return qca8084_phy_fifo_reset(phy_addr, down);

	set = down ? 0 : 0x800;
	qca808x_phy_modify_mmd(phy_addr + 1, 1, 0x9072, 0x800, set);

	return 0;
}

/* 0x108b04 */
int qca8084_phy_fifo_reset(u32 phy_addr, int down)
{
	qca808x_phy_modify_mii(phy_addr, 0x19, 3, down ? 0 : 3);

	return 0;
}

/* 0x108b28 */
void qca8084_phy_function_reset(u32 phy_addr)
{
	qca8084_phy_fifo_reset(phy_addr, 1);
	mdelay(50);
	qca8084_phy_fifo_reset(phy_addr, 0);
}

/* 0x108900 */
void qca8084_phy_hw_init(u32 phy_addr)
{
	qca808x_phy_mmd_write(phy_addr, 3, 0x8074, 0xc040);
	qca808x_phy_mmd_write(phy_addr, 3, 0x8075, 0xa060);
	qca808x_phy_mmd_write(phy_addr, 3, 0x8076, 0xc040);
	qca808x_phy_mmd_write(phy_addr, 3, 0x8077, 0xa060);
	qca808x_phy_mmd_write(phy_addr, 3, 0x8078, 0xc050);
	qca808x_phy_mmd_write(phy_addr, 3, 0x807a, 0xc060);
	qca808x_phy_mmd_write(phy_addr, 3, 0x807e, 0xb060);
	qca808x_phy_mmd_write(phy_addr, 3, 0x807f, 0x1eb0);
	qca808x_phy_modify_debug(phy_addr, 0x8b80, 0xf0, 0xf0);
	qca808x_phy_reset(phy_addr);
	qca808x_phy_mmd_write(phy_addr, 1, 0x800a, 0x51c6);
}

/* 0x1089d8 */
int qca8084_phy_interface_set_mode(int ctx, int mode)
{
	int ret;

	(void)ctx;

	if (mode != 0x15) {
		alder_pr_err("%s: unsupported mode 0x%02x\n", __func__, mode);
		return -1;
	}

	alder_pr_info("Configure Manhattan phy as UQXGMII\n");
	qca_mht_mem_ctrl_set(0x20, 0);
	ret = mht_interface_uqxgmii_mode_set();
	if (ret) {
		alder_pr_err("%s: mht_interface_uqxgmii_mode_set failed\n",
			     __func__);
		return ret;
	}

	ssdk_mht_gcc_clock_init(0x2f, 0);
	ssdk_mht_pinctrl_init();

	return 0;
}

/* 0x108a68 */
void qca8084_phy_fixup_ability(u32 phy_addr, u32 *ability)
{
	int m1 = mht_uniphy_mode_check(1, 0x1000);
	int m0 = mht_uniphy_mode_check(0, 0x10);
	u32 v;

	if ((m0 && qca_mht_port_id_get(phy_addr) == 4) || m1) {
		*ability &= ~0x5;
		v = alder_mdio_read(0, phy_addr, 4);
		if (v & 0xa0)
			alder_mdio_write(0, phy_addr, 4, v & 0xff5f);
	}
}

/* 0x108b68 */
int qca8084_phy_speed_fixup(u32 phy_addr, int *status)
{
	int port, link, speed, ret;

	port = mdio_phy_addr_to_port_id_get(phy_addr);
	if (port == -1) {
		ret = -6;
		goto err;
	}

	if (uniphy_mac_mode_by_port(port) != 0x15)
		return 0;

	link = status[0];
	speed = status[1];

	port = mdio_phy_addr_to_port_id_get(phy_addr);
	if (port == -1) {
		ret = -1;
		goto err;
	}

	ret = mht_uniphy_xpcs_autoneg_restart(port);
	if (ret)
		goto err;

	ret = mht_port_speed_clock_set((u32)port, speed);
	if (ret)
		goto err;

	ret = mht_uniphy_xpcs_speed_set((u32)port, speed);
	if (ret)
		goto err;

	ret = ssdk_mht_port_clk_en_set((u32)port, 3, link != 0);
	if (ret)
		goto err;

	mdelay(100);

	ret = ssdk_mht_port_clk_reset((u32)port, 3);
	if (ret)
		goto err;

	ret = mht_uniphy_uqxgmii_function_reset(port);
	if (ret)
		goto err;

	if (link == 0)
		qca8084_phy_fifo_reset(phy_addr, 1);
	else
		qca8084_phy_function_reset(phy_addr);

	qca808x_phy_modify_mmd(phy_addr, 7, 0x901d, 1, speed == 1000);

	return 0;

err:
	ret = ret ? ret : -1;
	alder_pr_err("%s: failed (%d)\n", __func__, ret);
	return ret;
}

/* ------------------------------------------------------------ EEE blocks */

/* 0x108cb0 */
int qca8084_phy_set_eee_adv(u32 phy_addr, u64 adv)
{
	qca808x_phy_modify_mmd(phy_addr, 7, 0x3e, 1, (adv >> 3) & 1);

	return 0;
}

/* 0x108cd4 */
int qca8084_phy_get_eee_adv(u32 phy_addr, u32 *adv)
{
	u32 v = qca808x_phy_mmd_read(phy_addr, 7, 0x3e);

	if (v & 1)
		*adv |= 8;

	return 0;
}

/* 0x108d04 */
int qca8084_phy_get_eee_partner_adv(u32 phy_addr, u32 *adv)
{
	u32 v = qca808x_phy_mmd_read(phy_addr, 7, 0x3f);

	if (v & 1)
		*adv |= 8;

	return 0;
}

/* 0x108d34 */
int qca8084_phy_get_eee_cap(u32 phy_addr, u32 *adv)
{
	u32 v = qca808x_phy_mmd_read(phy_addr, 3, 0x15);

	if (v & 1)
		*adv |= 8;

	return 0;
}

/* 0x108d64 */
int qca8084_phy_get_eee_status(u32 phy_addr, u32 *status)
{
	u32 local = 0, partner = 0;

	qca8084_phy_get_eee_adv(phy_addr, &local);
	qca8084_phy_get_eee_partner_adv(phy_addr, &partner);
	*status |= local & partner;

	return 0;
}

/* ------------------------------------------------------ ability helpers */

/* 0x109070 */
u32 qca808x_phy_get_partner_ability(u32 phy_addr)
{
	u32 v5, v10, ability;

	v5 = qca808x_mii_read(phy_addr, 5);
	if ((v5 & 0xffff) == 0xffff) {
		alder_pr_err("%s: QCA808X_LINK_PARTNER_ABILITY\n",
			     __func__);
		return 0;
	}

	ability = ((v5 >> 14) & 1) << 6 | (v5 & 0xc00) >> 6;
	if (v5 & 0x20)
		ability |= 1;
	ability |= (v5 & 0x1c0) >> 5;

	v10 = qca808x_mii_read(phy_addr, 10);
	if ((v10 & 0xffff) == 0xffff)
		alder_pr_err("%s: QCA808X_1000BASET_STATUS\n", __func__);
	else
		ability |= (v10 & 0xc00) >> 2;

	v5 = alder_mdio_read(0, phy_addr, 0x40070021);
	if ((v5 & 0xffff) == 0xffff)
		alder_pr_err("%s: QCA808X_PHY_MMD7_LP_2500M_ABILITY\n",
			     __func__);
	else if (v5 & 0x20)
		ability |= 0x1000;

	return ability;
}

/* 0x109198 */
static u32 qca808x_phy_get_ability(u32 phy_addr)
{
	u32 ability = 0x30;
	u32 status, ext, v;

	status = qca808x_mii_read(phy_addr, 1);
	if ((status & 0xffff) == 0xffff) {
		alder_pr_err("%s: QCA808X_PHY_STATUS\n", __func__);
		return 0;
	}

	status &= 0xffff;
	if (status & 0x8)
		ability |= 0x40;
	if (status & 0x800)
		ability |= 1;
	if (status & 0x1000)
		ability |= 2;
	if (status & 0x2000)
		ability |= 4;
	if (status & 0x4000)
		ability |= 8;

	if (status & 0x100) {
		ext = qca808x_mii_read(phy_addr, 0xf);
		if ((ext & 0xffff) == 0xffff)
			alder_pr_err("%s: QCA808X_EXTENDED_STATUS\n",
				     __func__);
		else if ((ext >> 13) & 1)
			ability |= 0x200;
	}

	v = alder_mdio_read(0, phy_addr, 0x40010004);
	if ((v & 0xffff) == 0xffff)
		alder_pr_err("%s: QCA808X_MMD1_PMA_CAP_REG\n", __func__);
	else if ((v >> 13) & 1)
		ability |= 0x1000;

	if (g_board_info & ALDER_BOARD_RT_MANHATTAN_PORT)
		qca8084_phy_fixup_ability(phy_addr, &ability);

	return ability;
}

/* 0x109328 */
static int qca808x_phy_set_autoneg_advertisement(u32 phy_addr)
{
	u32 ability, v4, v9, v;
	int ret;

	ability = qca808x_phy_get_ability(phy_addr);
	if (!ability)
		return -1;

	v4 = qca808x_mii_read(phy_addr, 4);
	if ((v4 & 0xffff) == 0xffff)
		return -1;

	v4 &= 0xf21f;
	if (ability & 8)
		v4 |= 0x100;
	if (ability & 4)
		v4 |= 0x80;
	if (ability & 2)
		v4 |= 0x40;
	v4 |= (ability & 1) << 5;
	if (ability & 0x10)
		v4 |= 0x400;
	if (ability & 0x20)
		v4 |= 0x800;
	alder_mdio_write(0, phy_addr, 4, v4);

	ret = -1;
	v9 = qca808x_mii_read(phy_addr, 9);
	if (v9 != 0xffff) {
		alder_mdio_write(0, phy_addr, 9,
				 (ability & 0x300) | (v9 & 0xfcff));
		ret = 0;
	}

	v = alder_mdio_read(0, phy_addr, 0x40070020);
	if (v != 0xffff) {
		u32 nv = v & 0xff7f;

		if (ability & 0x1000)
			nv |= 0x80;
		alder_mdio_write(0, phy_addr, 0x40070020, nv);
		return ret;
	}

	return -1;
}

/* 0x109470 */
static int qca808x_phy_set_force_speed(u32 phy_addr, int speed, int full)
{
	u32 pma, type, val;

	pma = alder_mdio_read(0, phy_addr, 0x40010000);
	if (pma == 0xffff) {
		alder_pr_err("%s: QCA808X_PHY_MMD1_PMA_CONTROL\n", __func__);
		return -1;
	}

	val = full ? (pma & 0xdfa3) : (pma & 0xdfbf);

	type = alder_mdio_read(0, phy_addr, 0x40010007);
	if (type == 0xffff) {
		alder_pr_err("%s: QCA808X_PHY_MMD1_PMA_TYPE\n", __func__);
		return -1;
	}

	type &= 0xffc0;
	switch (speed) {
	case 2500:
		type |= 0x30;
		val |= full ? 0x2058 : 0x2040;
		break;
	case 1000:
		type |= 0xc;
		val |= 0x40;
		break;
	case 100:
		type |= 0xe;
		val |= 0x2000;
		break;
	case 10:
		type |= 0xf;
		break;
	default:
		return -1;
	}

	alder_mdio_write(0, phy_addr, 0x40010000, val);
	alder_mdio_write(0, phy_addr, 0x40010007, type);

	return 0;
}

/* 0x1095e0 */
static int qca808x_phy_get_status(u32 phy_addr, int *status)
{
	u32 v;

	status[0] = 0;
	status[1] = 0;
	status[2] = 0;
	status[3] = 0;
	status[4] = 0;

	v = qca808x_mii_read(phy_addr, 0x11);
	if ((v & 0xffff) == 0xffff) {
		alder_pr_err("%s: QCA808X_PHY_SPEC_STATUS\n", __func__);
		return -1;
	}

	v &= 0xffff;
	status[0] = (v >> 10) & 1;

	switch (v & 0x380) {
	case 0x200:
		status[1] = 2500;
		break;
	case 0x100:
		status[1] = 1000;
		break;
	case 0x0:
		status[1] = 10;
		break;
	case 0x80:
		status[1] = 100;
		break;
	default:
		return -1;
	}

	status[2] = (v >> 13) & 1;
	status[3] = (v >> 3) & 1;
	status[4] = (v >> 2) & 1;

	return 0;
}

/* 0x1096a8 */
static u32 qca808x_phy_2500caps(u32 phy_addr)
{
	u32 caps, v;

	if (g_board_info & ALDER_BOARD_RT_MANHATTAN_PORT)
		return 1;

	caps = g_board_info & ALDER_BOARD_RT_MANHATTAN_PORT;
	v = alder_mdio_read(0, phy_addr, 0x40010004);
	if ((v >> 13) & 1) {
		v = alder_mdio_read(0, phy_addr, 0x4007901d);
		caps = ~v & 1;
	}

	return caps;
}

/* 0x109710 */
int qca808x_phy_fix_get_status(u32 phy_addr, int *status)
{
	int local[5];
	int *st = status ? status : local;
	u32 v;

	if (qca808x_phy_get_status(phy_addr, st))
		return -1;

	if (!(g_board_info & ALDER_BOARD_RT_MANHATTAN_PORT)) {
		qca808x_phy_fifo_reset_ctl(phy_addr, st[0] == 0);

		if (st[0] == 0 && qca808x_phy_2500caps(phy_addr)) {
			u32 seed = get_random_u32();

			qca808x_phy_modify_debug(phy_addr, 9, 0x1ffc,
						 (seed % 0x32) * 4);
			v = qca808x_mii_read(phy_addr, 10);
			if ((v >> 15) & 1)
				qca808x_phy_modify_debug(phy_addr, 9, 2, 0);
		}

		return 0;
	}

	if (st[0] == 0)
		st[1] = 1000;

	return qca8084_phy_speed_fixup(phy_addr, st);
}

/* 0x1097f8 */
int qca808x_phy_function_reset(u32 phy_addr)
{
	int ret;

	ret = qca808x_phy_fifo_reset_ctl(phy_addr, 1);
	mdelay(50);
	ret += qca808x_phy_fifo_reset_ctl(phy_addr, 0);

	return ret;
}

/* 0x109844 */
int qca808x_phy_restart_autoneg(u32 phy_addr)
{
	int ret;

	ret = qca808x_phy_fifo_reset_ctl(phy_addr, 1);
	qca808x_phy_modify_mii(phy_addr, 0, 0x1200, 0x1200);

	return ret;
}

/* ------------------------------------------------------------ LED setup */

/*
 * Local copy of qca_mht_mii_write (0x10b0e0, formally uniphy_clk/WP3):
 * indirect MHT register write through the section-locked MDIO controller.
 */
static u32 qca808x_mht_mii_write(u32 reg, u32 val)
{
	u32 sw = (reg >> 24) & 0xff;
	u32 token, page;
	u32 r;

	token = mdio_section_lock();

	mdio_section_write((int)token, (int)((sw >> 5) | 0x18), sw & 0x1f,
			   (reg >> 8) & 0xffff);
	udelay(100);

	r = reg & 0x1c;
	page = ((reg >> 5) & 7) | 0x10;
	mdio_section_write((int)token, (int)page, r, val & 0xffff);
	mdio_section_write((int)token, (int)page, r + 2, val >> 16);

	mdio_section_unlock(token);

	return 0;
}

/* 0x109880 */
int qca808x_phy_led_init(u32 phy_addr)
{
	alder_mdio_write(0, phy_addr, 0x40078078, 0x8670);
	alder_mdio_write(0, phy_addr, 0x40078074, 0x8670);
	alder_mdio_write(0, phy_addr, 0x40078076, 0x8670);
	qca808x_mht_mii_write(0xc402000, 0);
	qca808x_mht_mii_write(0xc403000, 0xc5);
	qca808x_mht_mii_write(0xc404000, 0xc5);
	qca808x_mht_mii_write(0xc405000, 0xc5);
	qca808x_mht_mii_write(0xc406000, 0xcf);
	qca808x_mht_mii_write(0xc407000, 0xcb);
	qca808x_mht_mii_write(0xc408000, 0xcb);
	qca808x_mht_mii_write(0xc409000, 0xcf);
	qca808x_mht_mii_write(0xc410000, 0xc5);
	alder_mdio_write(0, phy_addr, 0x4007901a, 0x46);
	alder_mdio_write(0, phy_addr, 0x40078078, 0x8000);
	alder_mdio_write(0, phy_addr, 0x40078074, 0x8000);
	alder_mdio_write(0, phy_addr, 0x40078076, 0x8670);

	return 0;
}

/* --------------------------------------------------------------- phy ops */

/* 0x107134 */
static int phy_qca8084_enable(struct switch_phy *phy)
{
	u32 phy_addr = (u32)phy->mii.phy_id;

	wp2_call_default_enable(phy);
	qca808x_phy_mmd_write(phy_addr, 7, 0x3c, 0);
	qca808x_phy_set_autoneg_advertisement(phy_addr);

	return 0;
}

/* 0x107174 */
static int phy_qca8084_set_settings(struct switch_phy *phy,
				    const struct ethtool_link_ksettings *cmd)
{
	const struct wp2_phy_settings *s = (const void *)cmd;
	u32 phy_addr = (u32)phy->mii.phy_id;
	u32 v;

	v = qca808x_phy_mmd_read(phy_addr, 7, 0x20);
	if (s->advertising[0] & 0x800000000000ULL)
		v |= 0x80;
	else
		v &= ~0x80;
	qca808x_phy_mmd_write(phy_addr, 7, 0x20, v);

	wp2_call_default_set_settings(phy, cmd);

	if (s->autoneg)
		return 0;

	qca808x_phy_set_force_speed(phy_addr, s->speed, 1);
	alder_mdio_write(0, phy_addr, 0, s->duplex == 1 ? 0x140 : 0x40);

	return 0;
}

/* 0x107230 */
static int phy_qca8084_init(struct switch_phy *phy)
{
	wp2_call_default_init(phy);
	WP2_ACTIVE(phy)->supported[0] |= 0x800000000000ULL;

	return 0;
}

/* 0x107268 */
static int phy_qca8084_get_settings(struct switch_phy *phy,
				    struct ethtool_link_ksettings *cmd)
{
	struct wp2_phy_settings *s = (void *)cmd;
	struct wp2_phy_settings *req = WP2_REQUESTED(phy);
	u32 phy_addr = (u32)phy->mii.phy_id;
	u64 status = phy->status;
	u16 old_link = s->link;
	u32 v;

	wp2_call_default_get_settings(phy, s);

	if (((old_link != 0) != s->link) || (status >> 0x24 & 1)) {
		v = alder_mdio_read(0, phy_addr, 0x11);
		if ((v & 0xb80) == 0xa00) {
			s->speed = 2500;
			if ((v >> 13) & 1)
				s->duplex = 1;
		}

		if (s->autoneg == 0 && s->link != 0)
			s->speed = req->speed;

		v = qca808x_phy_mmd_read(phy_addr, 7, 0x20);
		if ((v >> 7) & 1)
			s->mode_map0 |= 0x800000000000ULL;

		v = qca808x_phy_mmd_read(phy_addr, 7, 0x21);
		if ((v >> 5) & 1)
			s->mode_map1 |= 0x800000000000ULL;
	}

	return 0;
}

/* 0x1099cc */
int qca808x_phy_init(u32 phy_addr)
{
	u32 v;

	alder_mdio_write(0, phy_addr, 0x40038008, 0x1c32);
	alder_mdio_write(0, phy_addr, 0x40070020, 0xa1);
	alder_mdio_write(0, phy_addr, 0x40010093, 1);
	alder_mdio_write(0, phy_addr, 0x40018014, 0x529);
	alder_mdio_write(0, phy_addr, 0x4001800e, 0x341);
	alder_mdio_write(0, phy_addr, 0x4001801e, 0x419);
	alder_mdio_write(0, phy_addr, 0x40018020, 0x341);
	alder_mdio_write(0, phy_addr, 0x40070040, 8);
	alder_mdio_write(0, phy_addr, 0x4007901c, 0);
	alder_mdio_write(0, phy_addr, 0x4003a100, 0x9203);
	alder_mdio_write(0, phy_addr, 0x4003a105, 0x8001);
	alder_mdio_write(0, phy_addr, 0x4003a106, 0x1111);
	alder_mdio_write(0, phy_addr, 0x4003a103, 0x1698);
	alder_mdio_write(0, phy_addr, 0x4003a011, 0x5f85);
	alder_mdio_write(0, phy_addr, 0x4003a101, 0x48ad);

	v = qca808x_phy_read_debug(phy_addr, 0x2c80);
	qca808x_phy_write_debug(phy_addr, 0x2c80, (v & 0xffffff00) | 0xf0);

	v = qca808x_phy_read_debug(phy_addr, 0xb);
	qca808x_phy_write_debug(phy_addr, 0xb, v & 0xffff7fff);

	if (!(g_board_info & ALDER_BOARD_RT_MANHATTAN_PORT)) {
		alder_mdio_write(0, phy_addr, 0x40038074, 0xc040);
		alder_mdio_write(0, phy_addr, 0x40038076, 0xc040);
		alder_mdio_write(0, phy_addr, 0x40038077, 0xa060);
		alder_mdio_write(0, phy_addr, 0x40038078, 0xc24c);
		alder_mdio_write(0, phy_addr, 0x4003807a, 0xc060);
		alder_mdio_write(0, phy_addr, 0x4003807e, 0xb060);
	} else {
		qca8084_phy_hw_init(phy_addr);
	}

	alder_mdio_write(0, phy_addr, 0x4007003e, 0);

	return 0;
}

/* 0x107134 ops table (ABI_NOTES 5.2) */
struct switch_phy_ops phy_qca8084_ops = {
	.default_ops	= &phy_default_ops,
	.init		= phy_qca8084_init,
	.enable		= phy_qca8084_enable,
	.set_settings	= phy_qca8084_set_settings,
	.get_settings	= phy_qca8084_get_settings,
};
