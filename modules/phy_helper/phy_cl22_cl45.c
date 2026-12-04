// SPDX-License-Identifier: GPL-2.0
/*
 * phy_cl22_cl45.c - clause 22 / clause 45 / MMD register primitives.
 *
 * The vendor talks to the MAC through the struct mii_if_info at phy+0x08:
 * mii.dev (phy+0x20), mii.mdio_read (phy+0x28) and mii.mdio_write
 * (phy+0x30).  It never touches the Linux PHY core, so there is no
 * phy_device/phylink migration here.  The mii_if_info layout is identical
 * in 5.6.3 and 6.18.60 (asserted in phy_helper.h).
 *
 * Vendor addresses (REA/Ghidra):
 *	phy_cl22_rd	0x100850
 *	phy_cl22_is_ready 0x1008b8
 *	phy_cl22_wr	0x1008f8
 *	phy_cl22_set/clear/mod 0x100978/0x10099c/0x1009c0
 *	phy_cl22_dump	0x100a44
 *	phy_cl22_reset	0x100e54
 *	phy_cl45_rd	0x100b14
 *	phy_cl45_wr	0x100b90
 *	phy_cl45_bit/set/clear/mod 0x100c18/0x100c58/0x100c84/0x100cb0
 *	phy_mmd_rd/wr	0x100ce0/0x100d58
 *	phy_cl45_wait	0x100de0
 */
#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/export.h>
#include <linux/delay.h>
#include <linux/mii.h>
#include <linux/netdevice.h>
#include "phy_helper.h"

/*
 * Vendor DAT_0011c44f: the string used when mii.dev is NULL (the vendor
 * passes "null" as the %s argument in that case).
 */
const char *phy_name(struct phy *phy)
{
	if (phy && phy->mii.dev)
		return phy->mii.dev->name;
	return "null";
}

static bool phy_regs_debug(struct phy *phy)
{
	return !!(phy->state & PHY_ST_REGS_DEBUG);
}

/* -------------------------------------------------------------- clause 22 */

/* Vendor 0x100850 */
u16 phy_cl22_rd(struct phy *phy, int reg)
{
	u16 val;

	if (!phy->mii.mdio_read)
		return 0xffff;

	val = phy->mii.mdio_read(phy->mii.dev, phy->mii.phy_id, reg);
	if (phy_regs_debug(phy))
		printk("%s: phy rd %02d %04x\n", phy_name(phy), reg, val);
	return val;
}
EXPORT_SYMBOL(phy_cl22_rd);

/* Vendor 0x1008f8 */
void phy_cl22_wr(struct phy *phy, int reg, u16 val)
{
	if (phy_regs_debug(phy))
		printk("%s: phy wr %02d %04x\n", phy_name(phy), reg, val);
	if (phy->mii.mdio_write)
		phy->mii.mdio_write(phy->mii.dev, phy->mii.phy_id, reg, val);
}
EXPORT_SYMBOL(phy_cl22_wr);

/*
 * Vendor 0x1008b8: the PHY is "ready" when the combined ID registers
 * (reg 2 << 16 | reg 3) are neither 0 nor all-ones.  The vendor computes
 * that with a single unsigned subtract; keep the same test.
 */
bool phy_cl22_is_ready(struct phy *phy)
{
	u32 id;

	id = (u32)phy_cl22_rd(phy, MII_PHYSID1) << 16;
	id |= phy_cl22_rd(phy, MII_PHYSID2);
	return (id - 1) < 0xfffffffeU;
}
EXPORT_SYMBOL(phy_cl22_is_ready);

/* Vendor 0x100978 */
void phy_cl22_set(struct phy *phy, int reg, u16 bits)
{
	u16 v = phy_cl22_rd(phy, reg);

	phy_cl22_wr(phy, reg, v | bits);
}
EXPORT_SYMBOL(phy_cl22_set);

/* Vendor 0x10099c */
void phy_cl22_clear(struct phy *phy, int reg, u16 bits)
{
	u16 v = phy_cl22_rd(phy, reg);

	phy_cl22_wr(phy, reg, v & ~bits);
}
EXPORT_SYMBOL(phy_cl22_clear);

/* Vendor 0x1009c0 */
void phy_cl22_mod(struct phy *phy, int reg, u16 mask, u16 val)
{
	u16 v = phy_cl22_rd(phy, reg);

	phy_cl22_wr(phy, reg, (v & ~mask) | val);
}
EXPORT_SYMBOL(phy_cl22_mod);

/*
 * Vendor 0x100e54: clear BMCR_PDOWN, assert BMCR_RESET and poll for the
 * reset-done bit.  The vendor waits 1 ms per iteration, up to 1000 times.
 */
void phy_cl22_reset(struct phy *phy)
{
	int i;

	phy_cl22_mod(phy, MII_BMCR, BMCR_PDOWN, BMCR_RESET);
	for (i = 0; i < 1000; i++) {
		if (!(phy_cl22_rd(phy, MII_BMCR) & BMCR_RESET))
			return;
		udelay(1000);
	}
}
EXPORT_SYMBOL(phy_cl22_reset);

/*
 * Vendor 0x100a44.  The vendor format strings are "\001c%d:%04x " and
 * "\001c\n": log level 1 followed by a literal 'c' RouterOS marker.
 * Registers 2 and 0xd are skipped by the vendor's unsigned range test.
 */
void phy_cl22_dump(struct phy *phy, u32 first, u32 last)
{
	u32 reg;

	printk("%s phy: ", phy_name(phy));
	for (reg = first; reg <= last; reg++) {
		if (1 < reg - 2U && 1 < reg - 0xdU)
			printk("\001c%d:%04x ", reg, phy_cl22_rd(phy, reg));
	}
	printk("\001c\n");
}
EXPORT_SYMBOL(phy_cl22_dump);

/* -------------------------------------------------------------- clause 45 */

/* Vendor 0x100b14.  devad is encoded in bits 20:16 of the register index. */
u16 phy_cl45_rd(struct phy *phy, int devad, int reg)
{
	u16 val;

	if (!phy->mii.mdio_read)
		return 0xffff;

	val = phy->mii.mdio_read(phy->mii.dev, phy->mii.phy_id,
				 reg | (devad << 16));
	if (phy_regs_debug(phy))
		printk("%s: phy rd %d.%04x %04x\n", phy_name(phy), devad,
		       reg, val);
	return val;
}
EXPORT_SYMBOL(phy_cl45_rd);

/* Vendor 0x100b90 */
void phy_cl45_wr(struct phy *phy, int devad, int reg, u16 val)
{
	if (phy_regs_debug(phy))
		printk("%s: phy wr %d.%04x %04x\n", phy_name(phy), devad,
		       reg, val);
	if (phy->mii.mdio_write)
		phy->mii.mdio_write(phy->mii.dev, phy->mii.phy_id,
				    reg | (devad << 16), val);
}
EXPORT_SYMBOL(phy_cl45_wr);

/* Vendor 0x100c18 */
void phy_cl45_bit(struct phy *phy, int devad, int reg, u16 mask, int value)
{
	u16 v = phy_cl45_rd(phy, devad, reg);

	if (value)
		v |= mask;
	else
		v &= ~mask;
	phy_cl45_wr(phy, devad, reg, v);
}
EXPORT_SYMBOL(phy_cl45_bit);

/* Vendor 0x100c58 */
void phy_cl45_set(struct phy *phy, int devad, int reg, u16 bits)
{
	u16 v = phy_cl45_rd(phy, devad, reg);

	phy_cl45_wr(phy, devad, reg, v | bits);
}
EXPORT_SYMBOL(phy_cl45_set);

/* Vendor 0x100c84 */
void phy_cl45_clear(struct phy *phy, int devad, int reg, u16 bits)
{
	u16 v = phy_cl45_rd(phy, devad, reg);

	phy_cl45_wr(phy, devad, reg, v & ~bits);
}
EXPORT_SYMBOL(phy_cl45_clear);

/* Vendor 0x100cb0 */
void phy_cl45_mod(struct phy *phy, int devad, int reg, u16 mask, u16 val)
{
	u16 v = phy_cl45_rd(phy, devad, reg);

	phy_cl45_wr(phy, devad, reg, (v & ~mask) | val);
}
EXPORT_SYMBOL(phy_cl45_mod);

/*
 * Vendor 0x100de0: poll (reg & mask) == val, waiting 1 us per iteration.
 * The vendor ignores the timeout result; keep that behaviour.
 */
void phy_cl45_wait(struct phy *phy, int devad, int reg, u16 mask, u16 val,
		   int timeout)
{
	int i;

	for (i = 0; i < timeout; i++) {
		if ((phy_cl45_rd(phy, devad, reg) & mask) == val)
			break;
		udelay(1);
	}
}
EXPORT_SYMBOL(phy_cl45_wait);

/* Vendor FUN_001009f0: program the MMD address through registers 0xd/0xe. */
static void phy_mmd_set_addr(struct phy *phy, u16 devad, u16 reg)
{
	phy_cl22_wr(phy, 0xd, devad);
	phy_cl22_wr(phy, 0xe, reg);
	phy_cl22_wr(phy, 0xd, devad | 0x4000);
}

/* Vendor 0x100ce0 */
u16 phy_mmd_rd(struct phy *phy, int devad, int reg)
{
	u16 val;

	phy_mmd_set_addr(phy, devad, reg);
	val = phy_cl22_rd(phy, 0xe);
	if (phy_regs_debug(phy))
		printk("%s: mmd %d rd 0x%04x 0x%04x\n", phy_name(phy), devad,
		       reg, val);
	return val;
}
EXPORT_SYMBOL(phy_mmd_rd);

/* Vendor 0x100d58 */
void phy_mmd_wr(struct phy *phy, int devad, int reg, u16 val)
{
	if (phy_regs_debug(phy))
		printk("%s: mmd %d wr 0x%04x 0x%04x\n", phy_name(phy), devad,
		       reg, val);
	phy_mmd_set_addr(phy, devad, reg);
	phy_cl22_wr(phy, 0xe, val);
}
EXPORT_SYMBOL(phy_mmd_wr);
