// SPDX-License-Identifier: GPL-2.0
/*
 * alder_phy_qca81xx.c - QCA81xx (QCA8081/803x family) PHY driver embedded in
 * MikroTik alder_eth.ko (RouterOS 7.26beta7, Linux 5.6.3).
 *
 * Ported functions (Ghidra addresses):
 *	phy_qca81xx_enable		0x10739c
 *	phy_qca81xx_disable		0x1073e4
 *	phy_qca81xx_set_settings	0x1073f8
 *	phy_qca81xx_get_settings	0x1076d4
 *	phy_qca81xx_init		0x107988
 *	FUN_00107360/0x107378/0x107648	link-mode bitmap helpers
 *	qca81xx_phy_read/write_mmd, set/clear_bits_mmd	0x10b308..0x10b37c
 *	qca81xx_phy_debug_write/read	0x10b454/0x10b4a4
 *	qca81xx_soc_read/write/modify	0x10b4dc..0x10b5dc (soc_modify exported)
 *	qca81xx_phy_modify_mmd_changed	0x10b77c
 *	qca81xx_phy_debug_modify	0x10b7d4
 *	qca81xx_phy_speed_clk_set	0x10b820
 *	qca81xx_phy_speed_fixup		0x10b930
 *	qca81xx_phy_init		0x10bacc
 *	FUN_0010b2c0/0x10b3bc/0x10b60c/0x10b650/0x10b694/0x10b708
 *
 * The vendor PHY callbacks receive a struct switch_phy whose private tail
 * (active/requested 0x88-byte settings blocks) is the phy_helper ABI.  WP1's
 * struct switch_phy froze only the port-visible part, so the blocks are
 * addressed by their vendor offsets with a local packed view.
 */
#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/types.h>
#include <linux/delay.h>
#include <linux/mii.h>
#include <linux/ktime.h>
#include <linux/timekeeping.h>
#include <linux/bitops.h>
#include <linux/string.h>

#include "alder_eth.h"
#include "alder_phy.h"
#include "alder_uniphy.h"
#include "alder_compat.h"

#define MDIO_CL45_FLAG			0x40000000u

/* Prototypes for the vendor-global symbols this file defines. */
int qca81xx_phy_speed_fixup(u32 phy_addr);
void qca81xx_soc_modify(int phy_addr, u32 regaddr, u32 clear, u32 set);
u32 qca81xx_phy_debug_read(u32 phy_addr, u16 reg);
void qca81xx_phy_init(u32 phy_addr);

/* -------------------------------------------------- vendor settings block */

/*
 * struct wp2_phy_settings - the 0x88-byte vendor settings block.
 *
 * Layout recovered from phy_helper.ko (struct phy_settings_block): an 8-byte
 * link header, the 0x60-byte private ethtool blob at +0x08, pause params at
 * +0x68 and FEC at +0x78.  phy->settings is at +0x58, requested at +0xe0.
 */
struct wp2_phy_settings {
	u16	link;			/* +0x00 */
	u16	mac_link;		/* +0x02 */
	u32	reserved_04;		/* +0x04 */
	u32	cmd;			/* +0x08 settings view +0x00 */
	u32	speed;			/* +0x0c settings view +0x04 */
	u8	duplex;			/* +0x10 settings view +0x08 */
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
static_assert(offsetof(struct wp2_phy_settings, mode_map0) == 0x24);
static_assert(offsetof(struct wp2_phy_settings, supported) == 0x38);
static_assert(offsetof(struct wp2_phy_settings, advertising) == 0x48);
static_assert(offsetof(struct wp2_phy_settings, lp_advertising) == 0x58);

#define WP2_ACTIVE(phy) \
	((struct wp2_phy_settings *)((u8 *)(phy) + 0x58))
#define WP2_REQUESTED(phy) \
	((struct wp2_phy_settings *)((u8 *)(phy) + 0xe0))

/* ------------------------------------------------------- provider externs */

extern struct switch_phy_ops phy_default_ops;		/* phy_helper.ko */
extern void phy_default_set_adv(struct switch_phy *phy, u32 speed, char duplex,
				char sfp, u32 flags);
extern void phy_resolve_pause2(struct switch_phy *phy, void *block, u32 bmsr,
			       u32 bmsr_lp);

/* alder_ssdk_mht.c / alder_uniphy.c (WP3) */
extern int mht_uniphy_xpcs_autoneg_restart(int port);
extern int mht_port_speed_clock_set(u32 port, int speed);
extern int mht_uniphy_xpcs_speed_set(u32 port, int speed);
extern int ssdk_mht_port_clk_en_set(u32 port, u32 clk, int enable);
extern int ssdk_mht_port_clk_reset(u32 port, u32 clk);
extern int mht_uniphy_uqxgmii_function_reset(int port);

/* ------------------------------------------------------ default-op chain */

/*
 * The vendor walks phy->ops->default_ops while the requested slot is NULL.
 * phy_helper.ko installs phy_default_ops in the first slot of every backend
 * table, so this is the usual "call the generic implementation" path.
 */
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
		if (slot == 1 && ops->init)
			return ops;
		if (slot == 3 && ops->enable)
			return ops;
		ops = ops->default_ops;
	}

	return NULL;
}

static void wp2_call_default_init(struct switch_phy *phy)
{
	const struct switch_phy_ops *ops = wp2_find_slot(phy, 1);

	if (ops)
		ops->init(phy);
}

static void wp2_call_default_enable(struct switch_phy *phy)
{
	const struct switch_phy_ops *ops = wp2_find_slot(phy, 3);

	if (ops)
		ops->enable(phy);
}

/* ----------------------------------------------- vendor bitmap helpers */

static void wp2_bit_set(u64 *mask, u32 bit)
{
	mask[0] |= 1ULL << (bit & 0x3f);
}

static void wp2_bit_set_cond(u64 *mask, u32 bit, bool on)
{
	if (on)
		wp2_bit_set(mask, bit);
	else
		mask[0] &= ~(1ULL << (bit & 0x3f));
}

/*
 * FUN_00107648: convert a 16-bit MMD ability word into the vendor 128-bit
 * link-mode mask.  Bits 5..8 -> ethtool 0..3, bit 10 -> 13, bit 11 -> 14,
 * bit 14 -> 6 (Autoneg).
 */
static void wp2_modes_from_reg(u64 *mask, u32 val)
{
	mask[0] = 0;
	mask[1] = 0;
	wp2_bit_set_cond(mask, 0, !!(val & 0x20));
	wp2_bit_set_cond(mask, 1, !!(val & 0x40));
	wp2_bit_set_cond(mask, 2, !!(val & 0x80));
	wp2_bit_set_cond(mask, 3, !!(val & 0x100));
	wp2_bit_set_cond(mask, 0xd, !!(val & 0x400));
	wp2_bit_set_cond(mask, 0xe, !!(val & 0x800));
	if (val & 0x4000)
		wp2_bit_set(mask, 6);
}

/* --------------------------------------------------------- MMD accessors */

static u32 qca81xx_phy_read_mmd(u32 phy_addr, int mmd, u32 reg)
{
	return alder_mdio_read(0, phy_addr,
			       (reg & 0xffff) |
			       ((u32)(mmd & 0x1f) << 16) |
			       MDIO_CL45_FLAG);
}

static int qca81xx_phy_write_mmd(u32 phy_addr, int mmd, u32 reg, u32 val)
{
	alder_mdio_write(0, phy_addr,
			 (reg & 0xffff) |
			 ((u32)(mmd & 0x1f) << 16) |
			 MDIO_CL45_FLAG,
			 val & 0xffff);

	return 0;
}

/* 0x10b344 */
static int qca81xx_phy_set_bits_mmd(u32 phy_addr, int mmd, u32 reg,
				    u32 bits)
{
	u32 val = qca81xx_phy_read_mmd(phy_addr, mmd, reg);

	if ((int)val < 0)
		return (int)val;

	return qca81xx_phy_write_mmd(phy_addr, mmd, reg, val | bits);
}

/* 0x10b37c */
static void qca81xx_phy_clear_bits_mmd(u32 phy_addr, int mmd, u32 reg,
				       u32 bits)
{
	u32 val = qca81xx_phy_read_mmd(phy_addr, mmd, reg);

	if ((int)val < 0)
		return;

	qca81xx_phy_write_mmd(phy_addr, mmd, reg, val & ~(bits & 0xffff));
}

/* 0x10b77c */
static int qca81xx_phy_modify_mmd_changed(u32 phy_addr, int mmd, u32 reg,
					  u32 clear, u32 set)
{
	u32 old, new;

	old = qca81xx_phy_read_mmd(phy_addr, mmd, reg);
	if ((int)old < 0)
		return 0;

	new = (old & ~clear) | (set & 0xffff);
	if (old == new)
		return 0;

	return qca81xx_phy_write_mmd(phy_addr, mmd, reg, new);
}

/*
 * FUN_0010b2c0 (formally uniphy_clk/WP3): modify an MMD register at
 * PHY address + 1.  Reimplemented here as a private helper so this file does
 * not depend on a WP3-internal symbol name; behaviour is instruction-exact.
 */
static void qca81xx_mmd_modify_next(u32 phy_addr, int mmd, u32 reg,
				    u32 clear, u32 set)
{
	u32 addr, val;

	addr = (reg & 0xffff) | ((u32)(mmd & 0x1f) << 16) | MDIO_CL45_FLAG;
	val = alder_mdio_read(0, phy_addr + 1, addr);
	alder_mdio_write(0, phy_addr + 1, addr,
			 (val & ~(clear & 0xffff)) | (set & 0xffff));
}

/* ------------------------------------------------------ debug port access */

/* 0x10b454 */
static int qca81xx_phy_debug_write(u32 phy_addr, u16 reg, u16 val)
{
	alder_mdio_write(0, phy_addr, 0x401f001d, reg);
	alder_mdio_write(0, phy_addr, 0x401f001e, val);

	return 0;
}

/* 0x10b4a4 */
u32 qca81xx_phy_debug_read(u32 phy_addr, u16 reg)
{
	alder_mdio_write(0, phy_addr, 0x401f001d, reg);
	return alder_mdio_read(0, phy_addr, 0x401f001e);
}

/* 0x10b7d4 */
static void qca81xx_phy_debug_modify(u32 phy_addr, u16 reg, u16 clear,
				     u16 set)
{
	alder_mdio_write(0, phy_addr, 0x401f001d, reg);
	qca81xx_phy_modify_mmd_changed(phy_addr, 0x1f, 0x1e, clear, set);
}

/* -------------------------------------------------- SoC register window */

/*
 * Secure-control register access.  register address encoding (vendor):
 *	bits 31:24  software address OR'ed with (phy_addr + 2)
 *	bits 23:20  indirect command/page selector
 *	bits 19:4   page+address payload
 *	bits  3:2   register index (read/write 16-bit halves at [idx] and
 *		    [idx + 4])
 * The 32-bit value is transferred as two 16-bit MDIO registers.
 */
static u32 qca81xx_soc_read(int phy_addr, u32 regaddr)
{
	u32 addr, phy, page_reg, idx, lo, hi;

	addr = regaddr | ((u32)(phy_addr + 2) << 24);
	phy = (addr >> 24) & 0x1f;
	page_reg = (((addr >> 20) & 0xf) << 1) | 1;
	idx = (addr << 1) & 0x18;

	alder_mdio_write(0, phy, page_reg, (addr >> 4) & 0xffff);
	udelay(100);

	lo = alder_mdio_read(0, phy, idx);
	hi = alder_mdio_read(0, phy, idx + 4);

	return (lo & 0xffff) | (hi << 16);
}

static int qca81xx_soc_write(int phy_addr, u32 regaddr, u32 val)
{
	u32 addr, phy, page_reg, idx;

	addr = regaddr | ((u32)(phy_addr + 2) << 24);
	phy = (addr >> 24) & 0x1f;
	page_reg = (((addr >> 20) & 0xf) << 1) | 1;
	idx = (addr << 1) & 0x18;

	alder_mdio_write(0, phy, page_reg, (addr >> 4) & 0xffff);
	udelay(100);

	alder_mdio_write(0, phy, idx, val & 0xffff);
	alder_mdio_write(0, phy, idx + 4, val >> 16);

	return 0;
}

/*
 * 0x10b5dc - the only symbol exported by the vendor alder_eth.ko.
 */
void qca81xx_soc_modify(int phy_addr, u32 regaddr, u32 clear, u32 set)
{
	u32 val = qca81xx_soc_read(phy_addr, regaddr);

	qca81xx_soc_write(phy_addr, regaddr, (val & ~clear) | set);
}
EXPORT_SYMBOL(qca81xx_soc_modify);

/* --------------------------------------------------------- init helpers */

/* FUN_0010b60c */
static void qca81xx_soc_gpio0(u32 phy_addr, u8 value)
{
	qca81xx_soc_modify((int)phy_addr, 0x800014, 1, value);
	qca81xx_soc_modify((int)phy_addr, 0x80002c, 1, value);
}

/* FUN_0010b650 */
static void qca81xx_soc_gpio1(u32 phy_addr, u8 value)
{
	qca81xx_soc_modify((int)phy_addr, 0x800028, 1, value);
	qca81xx_soc_modify((int)phy_addr, 0x800010, 1, value);
}

/* FUN_0010b694 */
static void qca81xx_soc_pulse0(u32 phy_addr)
{
	qca81xx_soc_modify((int)phy_addr, 0x800014, 4, 4);
	qca81xx_soc_modify((int)phy_addr, 0x80002c, 4, 4);
	mdelay(1);
	qca81xx_soc_modify((int)phy_addr, 0x800014, 4, 0);
	qca81xx_soc_modify((int)phy_addr, 0x80002c, 4, 0);
}

/* FUN_0010b708 */
static void qca81xx_soc_pulse1(u32 phy_addr)
{
	qca81xx_soc_modify((int)phy_addr, 0x800010, 4, 4);
	qca81xx_soc_modify((int)phy_addr, 0x800028, 4, 4);
	mdelay(1);
	qca81xx_soc_modify((int)phy_addr, 0x800010, 4, 0);
	qca81xx_soc_modify((int)phy_addr, 0x800028, 4, 0);
}

/* FUN_0010b3bc: xpcs soft reset with 10 ms assert. */
static int qca81xx_xpcs_reset(u32 phy_addr)
{
	int ret;

	ret = qca81xx_phy_set_bits_mmd(phy_addr, 0x1f, 0x10, 8);
	if (ret)
		return ret;

	qca81xx_phy_set_bits_mmd(phy_addr, 1, 0, 0x800);
	mdelay(10);
	qca81xx_phy_clear_bits_mmd(phy_addr, 1, 0, 0x800);
	mdelay(1);
	qca81xx_mmd_modify_next(phy_addr, 0x1f, 0x10, 8, 0);

	return ret;
}

/* ---------------------------------------------------- speed clock select */

/* 0x10b820 */
static void qca81xx_phy_speed_clk_set(u32 phy_addr, u32 speed_bits)
{
	u32 div = 0, sel = 0;

	switch (speed_bits) {
	case 0x280:	/* 5000M */
		div = 1;
		sel = 1;
		break;
	case 0x200:	/* 2500M */
		div = 3;
		sel = 1;
		break;
	case 0x180:	/* 10000M */
		div = 0;
		sel = 1;
		break;
	case 0x100:	/* 1000M */
		div = 0;
		sel = 4;
		break;
	case 0x80:	/* 100M */
		div = 4;
		sel = 4;
		break;
	default:	/* 10M / unknown */
		div = 0;
		sel = 0;
		break;
	}

	qca81xx_soc_modify((int)phy_addr, 0x800004, 0x1f, sel);
	qca81xx_soc_modify((int)phy_addr, 0x800008, 0xf, div);
	qca81xx_soc_modify((int)phy_addr, 0x800000, 1, 1);
	qca81xx_soc_modify((int)phy_addr, 0x80001c, 0x1f, sel);
	qca81xx_soc_modify((int)phy_addr, 0x800020, 0xf, div);
	qca81xx_soc_modify((int)phy_addr, 0x800018, 1, 1);
}

/* 0x10b930 */
int qca81xx_phy_speed_fixup(u32 phy_addr)
{
	u32 status, speed_bits;
	int link, ret;

	status = alder_mdio_read(0, phy_addr, 0x401f0011);
	link = !!(status & 0x400);
	speed_bits = alder_mdio_read(0, phy_addr, 0x401f0011) & 0x380;

	if (speed_bits == 0x180 && link) {
		u32 v = alder_mdio_read(0, phy_addr, 0x40070021);
		u32 set = (v & 0x4000) ? 0x9300 : 0x5500;

		qca81xx_phy_modify_mmd_changed(phy_addr, 3, 0xa04b, 0xff00,
					       set);
	}

	qca81xx_mmd_modify_next(phy_addr, 0x1f, 0x8002, 1, 0);
	mdelay(10);

	if (link) {
		qca81xx_phy_speed_clk_set(phy_addr, speed_bits);
		qca81xx_soc_modify((int)phy_addr, 0x800014, 4, 4);
	}

	qca81xx_soc_gpio1(phy_addr, link);
	qca81xx_soc_gpio0(phy_addr, link);
	mdelay(10);
	qca81xx_soc_pulse1(phy_addr);
	qca81xx_soc_pulse0(phy_addr);

	qca81xx_mmd_modify_next(phy_addr, 3, 0x8000, 0x400, 0x400);
	qca81xx_phy_modify_mmd_changed(phy_addr, 0x1f, 0x19, 3, 0);
	mdelay(1);

	if (!link)
		return 0;

	ret = qca81xx_phy_modify_mmd_changed(phy_addr, 0x1f, 0x19, 3, 3);

	return ret;
}

/* ------------------------------------------------------ link ksettings */

/* 0x10739c */
static int phy_qca81xx_enable(struct switch_phy *phy)
{
	u32 phy_addr = (u32)phy->mii.phy_id;

	qca81xx_phy_clear_bits_mmd(phy_addr, 1, 0, 0x800);
	wp2_call_default_enable(phy);

	return 0;
}

/* 0x1073e4 */
static int phy_qca81xx_disable(struct switch_phy *phy)
{
	qca81xx_phy_set_bits_mmd((u32)phy->mii.phy_id, 1, 0, 0x800);

	return 0;
}

/* 0x1073f8 */
static int phy_qca81xx_set_settings(struct switch_phy *phy,
				    const struct ethtool_link_ksettings *cmd)
{
	const struct wp2_phy_settings *s = (const void *)cmd;
	u32 phy_addr = (u32)phy->mii.phy_id;
	u32 v1, v2, speed, val;

	if (s->autoneg == 1) {
		u64 adv = s->advertising[0];
		u32 mii_adv;

		mii_adv = ((adv >> 0xd) & 1) << 10 |
			  ((adv >> 3) & 1) << 8 |
			  ((adv >> 0xe) & 1) << 11 |
			  ((adv >> 1) & 1) << 6 |
			  ((adv >> 2) & 1) << 7 |
			  (adv & 1) << 5;

		qca81xx_phy_modify_mmd_changed(phy_addr, 7, 0x10, 0xfe0,
					       mii_adv);
		phy->mii.advertising = (int)mii_adv;

		qca81xx_phy_modify_mmd_changed(phy_addr, 0x1f, 9, 0x200,
					       ((adv >> 4) & 1) << 8 |
					       ((adv >> 5) & 1) << 9);

		qca81xx_phy_modify_mmd_changed(phy_addr, 7, 0x20, 0x1180,
					       (u32)(adv & 0x1000) |
					       (u32)((adv >> 0x30) & 1) << 8 |
					       (u32)((adv >> 0x2f) & 1) << 7);
		goto autoneg_tail;
	}

	v1 = qca81xx_phy_read_mmd(phy_addr, 1, 0);
	v2 = qca81xx_phy_read_mmd(phy_addr, 1, 7);
	v1 &= 0xffffde83;
	v2 &= 0xffffffc0;

	speed = s->speed;
	switch (speed) {
	case 10000:
		v1 |= 0x2040;
		v2 |= 9;
		break;
	case 5000:
		v1 |= 0x205c;
		break;
	case 2500:
		v1 |= 0x2058;
		break;
	case 1000:
		v1 |= 0x40;
		v2 |= 0xc;
		break;
	case 100:
		v1 |= 0x2000;
		v2 |= 0xe;
		break;
	case 10:
		v2 |= 0xf;
		break;
	default:
		break;
	}

	val = v1;
	if (s->duplex == 1)
		val |= 0x100;

	qca81xx_phy_write_mmd(phy_addr, 1, 0, val);
	qca81xx_phy_write_mmd(phy_addr, 1, 7, v2);
	qca81xx_phy_clear_bits_mmd(phy_addr, 7, 0, 0x1200);
	qca81xx_phy_write_mmd(phy_addr, 1, 0, val);

autoneg_tail:
	if (s->autoneg == 1)
		qca81xx_phy_set_bits_mmd(phy_addr, 7, 0, 0x1200);

	return 0;
}

/* 0x1076d4 */
static int phy_qca81xx_get_settings(struct switch_phy *phy,
				    struct ethtool_link_ksettings *cmd)
{
	struct wp2_phy_settings *s = (void *)cmd;
	struct wp2_phy_settings *req = WP2_REQUESTED(phy);
	u32 phy_addr = (u32)phy->mii.phy_id;
	u64 status = phy->status;
	u16 old_link = s->link;
	u32 reg31, link, v;

	reg31 = qca81xx_phy_read_mmd(phy_addr, 0x1f, 0x11);

	if (req->autoneg == 1) {
		v = qca81xx_phy_read_mmd(phy_addr, 7, 1);
		link = (v >> 2) & 1;
		if ((v & 0x80000020) != 0x20)
			link = 0;
	} else {
		link = (reg31 >> 10) & 1;
	}

	s->link = (u16)link;

	if ((old_link != 0) == link && !(status >> 0x24 & 1))
		return 0;

	phy->state &= ~0x10;
	memset(s->lp_advertising, 0, sizeof(s->lp_advertising));

	if (req->autoneg == 1) {
		v = qca81xx_phy_read_mmd(phy_addr, 7, 1);
		if ((v >> 5) & 1) {
			u32 lp_ability, lo_ability;
			u32 pause9, pause10, mmd7_20, mmd7_21;

			s->link = (u16)((v >> 2) & 1);
			lp_ability = qca81xx_phy_read_mmd(phy_addr, 7, 0x13);
			lo_ability = qca81xx_phy_read_mmd(phy_addr, 7, 0x10);

			memset(s->lp_advertising, 0,
			       sizeof(s->lp_advertising));
			wp2_modes_from_reg(s->lp_advertising, lp_ability);
			wp2_modes_from_reg(s->advertising, lo_ability);
			phy_resolve_pause2(phy, s, lo_ability, lp_ability);

			pause9 = qca81xx_phy_read_mmd(phy_addr, 0x1f, 9);
			wp2_bit_set_cond(s->advertising, 4,
					 !!(pause9 & 0x100));
			wp2_bit_set_cond(s->advertising, 5,
					 !!(pause9 & 0x200));

			mmd7_20 = qca81xx_phy_read_mmd(phy_addr, 7, 0x20);
			if (mmd7_20 & 0x80)
				wp2_bit_set(s->advertising, 0x2f);
			if (mmd7_20 & 0x100)
				wp2_bit_set(s->advertising, 0x30);
			if (mmd7_20 & 0x1000)
				wp2_bit_set(s->advertising, 0xc);

			mmd7_21 = qca81xx_phy_read_mmd(phy_addr, 7, 0x21);
			if (mmd7_21 & 0x800)
				wp2_bit_set(s->lp_advertising, 0xc);
			if (mmd7_21 & 0x40)
				wp2_bit_set(s->lp_advertising, 0x30);
			if (mmd7_21 & 0x20)
				wp2_bit_set(s->lp_advertising, 0x2f);
			if ((reg31 & 0x380) == 0x200)
				wp2_bit_set(s->lp_advertising, 0x2f);

			pause10 = qca81xx_phy_read_mmd(phy_addr, 0x1f, 10);
			wp2_bit_set_cond(s->lp_advertising, 4,
					 !!(pause10 & 0x400));
			wp2_bit_set_cond(s->lp_advertising, 5,
					 !!(pause10 & 0x800));

			s->autoneg = 1;
		}

	} else {
		if (!(reg31 >> 10 & 1))
			return 0;
	}

	switch (reg31 & 0x380) {
	case 0x280:
		s->speed = 5000;
		break;
	case 0x200:
		s->speed = 2500;
		break;
	case 0x180:
		s->speed = 10000;
		break;
	case 0x80:
		s->speed = 100;
		break;
	case 0x100:
		s->speed = 1000;
		break;
	default:
		break;
	}

	s->duplex = (u8)((reg31 >> 13) & 1);

	return 0;
}

/* 0x107988 */
static int phy_qca81xx_init(struct switch_phy *phy)
{
	u32 phy_addr = (u32)phy->mii.phy_id;

	wp2_call_default_init(phy);
	WP2_ACTIVE(phy)->supported[0] &= ~0x5ULL;
	phy_default_set_adv(phy, 10000, 1, 1, 0);

	qca81xx_phy_modify_mmd_changed(phy_addr, 1, 7, 0xf, 9);
	qca81xx_phy_modify_mmd_changed(phy_addr, 7, 0x10, 0xfe0, 0xde0);
	qca81xx_phy_set_bits_mmd(phy_addr, 0x1f, 9, 0x200);
	qca81xx_phy_modify_mmd_changed(phy_addr, 7, 0x20, 0x1180, 0x1180);
	qca81xx_phy_set_bits_mmd(phy_addr, 7, 0, 0x1200);
	WP2_ACTIVE(phy)->supported[0] &= ~0x17ULL;

	return 0;
}

/* 0x10bacc: full PHY bring-up for the QCA81xx port-6 PHY. */
void qca81xx_phy_init(u32 phy_addr)
{
	ktime_t deadline;
	u32 v;
	int i, ret;

	qca81xx_soc_modify((int)phy_addr, 0x90f018, 0x100000, 0);
	mdelay(10);

	qca81xx_phy_modify_mmd_changed(phy_addr, 3, 0xa04a, 4, 0);
	qca81xx_phy_modify_mmd_changed(phy_addr, 3, 0xa056, 0x80, 0x80);
	qca81xx_phy_modify_mmd_changed(phy_addr, 3, 0xa016, 0x2000, 0x2000);
	qca81xx_phy_modify_mmd_changed(phy_addr, 3, 0xa034, 0x4000, 0);
	qca81xx_phy_modify_mmd_changed(phy_addr, 3, 0xa101, 0x4000, 0);
	qca81xx_phy_modify_mmd_changed(phy_addr, 3, 0xa02a, 4, 4);
	qca81xx_phy_modify_mmd_changed(phy_addr, 1, 0x801b, 8, 8);
	qca81xx_phy_modify_mmd_changed(phy_addr, 3, 0xa015, 0xe020, 0xc020);

	qca81xx_soc_gpio0(phy_addr, 0);
	qca81xx_soc_gpio1(phy_addr, 0);

	qca81xx_soc_modify((int)phy_addr, 0x80007c, 1, 1);
	qca81xx_soc_modify((int)phy_addr, 0x80007c, 4, 4);
	mdelay(1);
	qca81xx_soc_modify((int)phy_addr, 0x80007c, 4, 0);
	qca81xx_soc_modify((int)phy_addr, 0x80030c, 1, 1);

	qca81xx_mmd_modify_next(phy_addr, 1, 0x11b, 0x1f00, 0x1000);
	qca81xx_soc_pulse1(phy_addr);
	qca81xx_soc_pulse0(phy_addr);
	qca81xx_mmd_modify_next(phy_addr, 1, 0x1e0, 0x40, 0);
	mdelay(1);
	qca81xx_mmd_modify_next(phy_addr, 1, 0x1e0, 0x40, 0x40);

	deadline = ktime_add_ns(ktime_get(), 100000000);
	usleep_range(251, 1000);
	while (!((alder_mdio_read(0, phy_addr + 1, 0x40010078) >> 7) & 1)) {
		if (ktime_after(ktime_get(), deadline)) {
			if (!((alder_mdio_read(0, phy_addr + 1,
					       0x40010078) >> 7) & 1))
				alder_pr_err("qca81xx_phy_init: 10G link up timeout\n");
			break;
		}
		usleep_range(251, 1000);
		cond_resched();
	}

	qca81xx_mmd_modify_next(phy_addr, 1, 0x20, 8, 8);
	qca81xx_soc_modify((int)phy_addr, 0x800028, 1, 1);
	qca81xx_soc_modify((int)phy_addr, 0x80030c, 1, 0);

	ret = qca81xx_xpcs_reset(phy_addr);
	if (ret)
		return;

	qca81xx_mmd_modify_next(phy_addr, 3, 7, 0xf, 0);

	deadline = ktime_add_ns(ktime_get(), 500000000);
	usleep_range(2501, 10000);
	while (!((alder_mdio_read(0, phy_addr + 1, 0x40030020) >> 12) & 1)) {
		if (ktime_after(ktime_get(), deadline)) {
			if (!((alder_mdio_read(0, phy_addr + 1,
					       0x40030020) >> 12) & 1))
				return;
			break;
		}
		usleep_range(2501, 10000);
		cond_resched();
	}

	qca81xx_mmd_modify_next(phy_addr, 3, 0x8000, 0x200, 0x200);
	qca81xx_mmd_modify_next(phy_addr, 3, 0x8000, 0x8000, 0x8000);

	deadline = ktime_add_ns(ktime_get(), 100000000);
	usleep_range(251, 1000);
	while ((alder_mdio_read(0, phy_addr + 1, 0x40038000) >> 15) & 1) {
		if (ktime_after(ktime_get(), deadline)) {
			if ((alder_mdio_read(0, phy_addr + 1,
					     0x40038000) >> 15) & 1) {
				alder_pr_err("qca81xx_phy_init: xpcs reset timeout\n");
				return;
			}
			break;
		}
		usleep_range(251, 1000);
		cond_resched();
	}

	qca81xx_mmd_modify_next(phy_addr, 0x1f, 0x8001, 0x109, 9);
	qca81xx_mmd_modify_next(phy_addr, 0x1f, 0x8000, 1, 1);
	qca81xx_mmd_modify_next(phy_addr, 0x1f, 0, 0x1000, 0x1000);
	qca81xx_mmd_modify_next(phy_addr, 3, 0x8006, 0xf40, 0x140);
	qca81xx_mmd_modify_next(phy_addr, 3, 0x8008, 0x1fff, 0x16ca);
	qca81xx_mmd_modify_next(phy_addr, 3, 0x8009, 0x1fff, 0x1cc8);
	qca81xx_mmd_modify_next(phy_addr, 3, 0x800b, 0x101, 0x101);
	qca81xx_mmd_modify_next(phy_addr, 3, 0x8006, 3, 3);

	v = qca81xx_soc_read((int)phy_addr, 0x800040);
	if ((v & 0x71f) != 0x305) {
		qca81xx_soc_modify((int)phy_addr, 0x800040, 0x71f, 0x305);
		qca81xx_soc_modify((int)phy_addr, 0x80003c, 1, 1);
	}
	qca81xx_soc_modify((int)phy_addr, 0x80008c, 0x71f, 3);
	qca81xx_soc_modify((int)phy_addr, 0x800088, 1, 1);
	qca81xx_soc_modify((int)phy_addr, 0x800004, 0x700, 0x400);
	qca81xx_soc_modify((int)phy_addr, 0x80001c, 0x700, 0x300);

	qca81xx_phy_modify_mmd_changed(phy_addr, 3, 0x8007, 0x1f0, 0);
	qca81xx_phy_modify_mmd_changed(phy_addr, 3, 0xa028, 0x3f00, 0x5a00);
	alder_mdio_write(0, phy_addr, 0x40018108, 0x1b);
	qca81xx_soc_modify((int)phy_addr, 0x90f008, 0x80, 0x80);
	qca81xx_soc_modify((int)phy_addr, 0x90f010, 1, 1);

	for (i = 0x400000; i != 0x405000; i += 0x1000)
		qca81xx_soc_modify((int)phy_addr, (u32)i, 0x3c, 4);

	alder_mdio_write(0, phy_addr, 0x40038073, 0xb03f);
	alder_mdio_write(0, phy_addr, 0x40038074, 0xc040);
	alder_mdio_write(0, phy_addr, 0x40038075, 0xa060);
	alder_mdio_write(0, phy_addr, 0x40038076, 0xc040);
	alder_mdio_write(0, phy_addr, 0x40038077, 0xa060);
	alder_mdio_write(0, phy_addr, 0x40038078, 0xae50);
	alder_mdio_write(0, phy_addr, 0x4003807a, 0xc060);
	alder_mdio_write(0, phy_addr, 0x4003807e, 0xb060);
	alder_mdio_write(0, phy_addr, 0x4003807f, 0x9cb0);

	qca81xx_phy_modify_mmd_changed(phy_addr, 3, 0xa110, 0x80, 0x80);
	qca81xx_phy_modify_mmd_changed(phy_addr, 7, 0x8029, 3, 3);
	qca81xx_phy_debug_modify(phy_addr, 0xbd80, 0x1fff, 0xdc3);
	qca81xx_phy_debug_write(phy_addr, 0x2f80, 0x5868);
	qca81xx_phy_debug_write(phy_addr, 0x3080, 0x6858);
	qca81xx_phy_debug_write(phy_addr, 0x4d80, 0x2528);
	qca81xx_phy_debug_write(phy_addr, 0x4e80, 0x2825);
	qca81xx_phy_debug_modify(phy_addr, 0x9180, 0x80, 0x80);
	qca81xx_phy_modify_mmd_changed(phy_addr, 3, 0xa048, 0x801, 1);
	qca81xx_phy_modify_mmd_changed(phy_addr, 3, 0xa01f, 0x80, 0);
	qca81xx_phy_modify_mmd_changed(phy_addr, 1, 0x8020, 0x7ff, 0x419);
	alder_mdio_write(0, phy_addr, 0x40018022, 0x5dd9);
	qca81xx_phy_modify_mmd_changed(phy_addr, 3, 0xa102, 0xff, 0x30);
	qca81xx_phy_modify_mmd_changed(phy_addr, 3, 0xa017, 0x30, 0x10);

	ret = qca81xx_xpcs_reset(phy_addr);
	if (!ret)
		alder_mdio_write(0, phy_addr, 0x4007003c, 0);
}

/* ------------------------------------------------------------- ops table */

struct switch_phy_ops phy_qca81xx_ops = {
	.default_ops	= &phy_default_ops,
	.init		= phy_qca81xx_init,
	.enable		= phy_qca81xx_enable,
	.disable	= phy_qca81xx_disable,
	.set_settings	= phy_qca81xx_set_settings,
	.get_settings	= phy_qca81xx_get_settings,
};
