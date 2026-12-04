// SPDX-License-Identifier: GPL-2.0
/*
 * alder_sfp.c - MikroTik alder_eth SFP glue and sfp-cluster helpers.
 *
 * Vendor: RouterOS 7.26beta7 arm64 alder_eth.ko (Linux 5.6.3)
 * Target: Linux 6.18.60, board XG-040G-MD (IPQ9574 / Alder)
 *
 * The vendor's struct switch_phy (switch.h) is layout-compatible with the
 * first 0x2c0 bytes of phy_helper's struct phy, and the two 0x88-byte
 * vendor settings blocks at phy+0x58 (active) and phy+0xe0 (requested) are
 * phy_helper's struct phy_settings_block.  The SFP set/get_settings
 * callbacks are invoked by phy_helper with a struct alder_phy_settings_block *
 * even though switch.h types the slot as ethtool_link_ksettings *; both
 * ported sides share the vendor 0x60-byte settings view.
 *
 * Alias maps used below:
 *	FUN_0010f928 -> alder_ppe_port_by_phy()		(WP4 alias)
 *	FUN_0010faa0 -> ppe_sfp_adv_flag()		(this file)
 *	FUN_001100e8 -> alder_ppe_rd32()			(this file)
 */
#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/io.h>
#include <linux/delay.h>
#include <linux/etherdevice.h>
#include <linux/if_ether.h>
#include <linux/netdevice.h>
#include <linux/of.h>
#include <linux/bits.h>
#include <linux/string.h>

#include "alder_eth.h"
#include "alder_ppe.h"
#include "alder_phy.h"
#include "alder_switch.h"
#include "alder_uniphy.h"
#include "alder_wp5.h"
#include "switch.h"

/* ------------------------------------------------------- vendor tables */

/*
 * Vendor .rodata+0x1bd0, symbol eth_stat_items_alder_gmac: 16-byte entries,
 * {s16 string_index, s16 stat_index, 12 bytes zero}, {-1,-1} terminator.
 * Both fields are used through struct alder_gmac_stat_item (alder_wp5.h)
 * by FUN_001101d8 and by WP7's ppe_reset_stats_items().
 */
const struct alder_gmac_stat_item eth_stat_items_alder_gmac[] = {
	{ 0, 0 }, /* 0 */
	{ 0, 1 }, /* 1 */
	{ 0, 2 }, /* 2 */
	{ 0, 3 }, /* 3 */
	{ 0, 4 }, /* 4 */
	{ 0, 5 }, /* 5 */
	{ 0, 6 }, /* 6 */
	{ 0, -1 }, /* 7 */
	{ 0, -1 }, /* 8 */
	{ 0, 7 }, /* 9 */
	{ 0, 8 }, /* 10 */
	{ 0, 9 }, /* 11 */
	{ 0, 10 }, /* 12 */
	{ 0, 11 }, /* 13 */
	{ 0, 12 }, /* 14 */
	{ 0, 13 }, /* 15 */
	{ 0, 14 }, /* 16 */
	{ 0, 16 }, /* 17 */
	{ 0, -1 }, /* 18 */
	{ 0, -1 }, /* 19 */
	{ 0, -1 }, /* 20 */
	{ 0, -1 }, /* 21 */
	{ 0, -1 }, /* 22 */
	{ 0, -1 }, /* 23 */
	{ 0, 17 }, /* 24 */
	{ 0, 18 }, /* 25 */
	{ 0, 19 }, /* 26 */
	{ 0, 20 }, /* 27 */
	{ 0, 21 }, /* 28 */
	{ 0, 22 }, /* 29 */
	{ 0, 23 }, /* 30 */
	{ 0, 24 }, /* 31 */
	{ 0, 25 }, /* 32 */
	{ 0, 26 }, /* 33 */
	{ 0, 27 }, /* 34 */
	{ 0, 29 }, /* 35 */
	{ 0, -1 }, /* 36 */
	{ 0, 30 }, /* 37 */
	{ 0, 31 }, /* 38 */
	{ 0, 32 }, /* 39 */
	{ 0, 33 }, /* 40 */
	{ 0, 34 }, /* 41 */
	{ 0, 35 }, /* 42 */
	{ 0, 36 }, /* 43 */
};
static_assert(ARRAY_SIZE(eth_stat_items_alder_gmac) == 44);

/*
 * Vendor unnamed .data+0x2240 table: 29 6-byte entries.  FUN_00110118
 * walks exactly 0xae bytes and skips entries whose first field is negative.
 */
const struct alder_vsi_stat_item alder_vsi_stat_items[] = {
	{ 17, 36, 1 }, /* 0 */
	{ 19, 44, 1 }, /* 1 */
	{ 96, 100, 1 }, /* 2 */
	{ 21, 52, 1 }, /* 3 */
	{ 22, 60, 1 }, /* 4 */
	{ 23, 68, 1 }, /* 5 */
	{ 24, 76, 1 }, /* 6 */
	{ 25, 84, 1 }, /* 7 */
	{ 100, 92, 1 }, /* 8 */
	{ 29, 132, 1 }, /* 9 */
	{ 52, 140, 1 }, /* 10 */
	{ 18, 148, 1 }, /* 11 */
	{ 20, 124, 1 }, /* 12 */
	{ 44, 256, 1 }, /* 13 */
	{ 47, 376, 1 }, /* 14 */
	{ 16, 272, 1 }, /* 15 */
	{ 0, 280, 1 }, /* 16 */
	{ 2, 288, 1 }, /* 17 */
	{ 95, 368, 1 }, /* 18 */
	{ 3, 296, 1 }, /* 19 */
	{ 7, 320, 1 }, /* 20 */
	{ 8, 328, 1 }, /* 21 */
	{ 9, 336, 1 }, /* 22 */
	{ 10, 344, 1 }, /* 23 */
	{ 11, 352, 1 }, /* 24 */
	{ 99, 360, 1 }, /* 25 */
	{ 1, 392, 1 }, /* 26 */
	{ 51, 428, 1 }, /* 27 */
	{ 50, 308, 0 }, /* 28 */
};
static_assert(ARRAY_SIZE(alder_vsi_stat_items) == 29);

/*
 * Link-mode masks used by the SFP speed selection.  These are bit numbers
 * of the vendor ethtool link-mode bitmap (advertising[0] except the single
 * advertising[1] bit 2 test in ppe_sfp_eeprom_pigtail()).
 */
#define ALDER_SFP_ADV0_MASK	(BIT_ULL(38) | BIT_ULL(59) | BIT_ULL(34) | \
				 BIT_ULL(54) | BIT_ULL(24) | BIT_ULL(31) | \
				 BIT_ULL(42) | BIT_ULL(12) | BIT_ULL(48) | \
				 BIT_ULL(47) | BIT_ULL(5) | BIT_ULL(4) | \
				 BIT_ULL(3) | BIT_ULL(2) | BIT_ULL(1) | \
				 BIT_ULL(0))

/* ------------------------------------------------------------- helpers */

static u32 alder_mib_trim(u32 v)
{
	return v > 0x80000000u ? (v & 0x7fffffffu) : v;
}

/*
 * 0x10faa0.  Set or clear bit 48 of the supported and advertising masks in
 * the vendor settings block.  @set != 0 sets the bit.
 */
static void ppe_sfp_adv_flag(struct alder_phy_settings_block *b, int set)
{
	u64 *sup = (u64 *)((u8 *)b +
			   offsetof(struct alder_phy_settings_block, supported));
	u64 *adv = (u64 *)((u8 *)b +
			   offsetof(struct alder_phy_settings_block, advertising));

	if (set) {
		sup[0] |= 1ULL << 48;
		adv[0] |= 1ULL << 48;
	} else {
		sup[0] &= ~(1ULL << 48);
		adv[0] &= ~(1ULL << 48);
	}
}

/* ---------------------------------------------------- SFP phy ops table */

/* 0x10fe90, called by ppe_ops_init() for SFP ports. */
int alder_switch_ppe_ops_init_sfp_sub(struct switch_port *port)
{
	port->phy.mii.phy_id = -1;

	if (!port->sfp) {
		alder_pr_err("%s:error: phy port %d: no sfp signals",
			     __func__, port->id);
		return -1;
	}

	port->phy.ops = &alder_switch_ppe_sfp_ops;
	port->phy.state |= ALDER_PHY_ST_SFP;

	return 0;
}

/* 0x10fef8, called by ppe_ops_info() for SFP ports. */
int alder_switch_ppe_ops_info_sfp_sub(struct switch_port *port, void *out)
{
	u32 v = 0x41;

	*(u32 *)((u8 *)out + 4) = v;
	v |= sfp_get_drvinfo((struct phy *)(void *)port->sfp);
	*(u32 *)((u8 *)out + 4) = v;

	return 0;
}

/* 0x10f9f0 */
static int ppe_sfp_disable(struct switch_phy *phy)
{
	struct switch_port *port = FUN_0010f928(phy);
	struct alder_port_info *pi;
	u32 uniphy;

	if (!port)
		return 0;

	uniphy = port_id_to_uniphy_index(port->id);
	alder_pr_info("SFP phy port %u (Uniphy%d): module absent",
		      port->id, uniphy);

	pi = alder_glb_port(port->id);
	if (pi)
		pi->flags &= 0xcf;

	uniphy_mode_and_ppe_port_reinit(uniphy, (char)-1, port->id);
	disable_10g_r(uniphy);

	return 0;
}

/* 0x10fa78 */
static int ppe_sfp_init(struct switch_phy *phy)
{
	phy_default_set_adv((struct phy *)(void *)phy, 10000, 0, 1, 1);

	return ppe_sfp_disable(phy);
}

/* 0x10ff98 */
static u32 ppe_sfp_eeprom_pigtail(struct switch_phy *phy,
				  struct alder_phy_settings_block *b)
{
	u8 byte2 = 0;
	u8 byte12 = 0;
	u64 adv0, adv1;
	int (*read_eeprom)(struct switch_phy *, void *, u32, u32);

	if (!phy->ops || !phy->ops->reserved_40) {
		alder_pr_err("%s:error: no read_eeprom function", __func__);
		return 0;
	}

	read_eeprom = (int (*)(struct switch_phy *, void *, u32, u32))
		      phy->ops->reserved_40;

	read_eeprom(phy, &byte2, 2, 1);
	read_eeprom(phy, &byte12, 0x12, 1);

	adv0 = b->advertising[0];
	adv1 = b->advertising[1];
	if (!((adv1 >> 2) & 1) && !(adv0 & ALDER_SFP_ADV0_MASK))
		return 0;
	if (byte2 != 0x21)
		return 0;

	return (byte12 > 4) ? 2 : 1;
}

/* 0x1100c8 */
static int ppe_sfp_eeprom_read(struct switch_phy *phy, void *data,
			       u32 off, u32 len)
{
	struct ethtool_eeprom ee = {
		.cmd	= 0,
		.magic	= 0,
		.offset	= off,
		.len	= len,
	};

	return phy_read_eeprom((struct phy *)(void *)phy, data, &ee);
}

/* 0x10fae0 */
static int ppe_sfp_set_settings(struct switch_phy *phy,
				const struct ethtool_link_ksettings *cmd)
{
	struct alder_phy_settings_block *b = (struct alder_phy_settings_block *)(void *)cmd;
	struct switch_port *port = FUN_0010f928(phy);
	struct alder_port_info *pi;
	u64 adv0, raw;
	u32 mode, uniphy, r;

	if (!port) {
		alder_pr_err("%s:error: SFP phy port not found", __func__);
		return 0;
	}

	uniphy = port_id_to_uniphy_index(port->id);

	pi = alder_glb_port(port->id);
	if (pi)
		pi->flags = (pi->flags & 0xf0) | (pi->flags & 7) |
			    (b->autoneg == 1 ? 8 : 0);

	alder_pr_info("SFP phy port %u (Uniphy%d): status changed",
		      port->id, uniphy);

	r = ppe_sfp_eeprom_pigtail(phy, b);

	pi = alder_glb_port(port->id);
	if (pi)
		pi->flags = (pi->flags & 0xc0) | (pi->flags & 0xf) |
			    ((r & 3) << 4);

	adv0 = b->advertising[0];
	raw = alder_glb_port_raw(port->id);

	if ((adv0 >> 42) & 1)
		mode = 0xe;
	else if ((adv0 >> 43) & 1)
		mode = 0xe;
	else if ((adv0 >> 12) & 1)
		mode = 0xe;
	else if (!((raw >> 51) & 1) &&
		 (((adv0 >> 47) & 1) || ((adv0 >> 15) & 1)))
		mode = 0xc;
	else {
		mode = 0x14;
		if (!(raw & 0x30000000000000ULL)) {
			if ((b->advertising[1] >> 2) & 1)
				mode = 0xf;
			else if (adv0 & (ALDER_SFP_ADV0_MASK & ~1ULL))
				mode = 0xf;
			else
				mode = (adv0 & 1) ? 0xf : 0x14;
		}
	}

	ppe_sfp_adv_flag(b, (alder_glb_port_raw(port->id) &
			     0x30000000000000ULL) == 0);
	uniphy_mode_and_ppe_port_reinit(uniphy, (char)mode, port->id);
	uniphy_speed_force_mode_set(uniphy,
				    (int)(((alder_glb_port_raw(port->id) >> 51) &
					   1) ^ 1));

	pi = alder_glb_port(port->id);
	ppe_reset_stats_items((u8 *)port + 0x318, pi ? pi->state : 0, 1);

	return 0;
}

/* 0x10fd10 */
static int ppe_sfp_get_settings(struct switch_phy *phy,
				struct ethtool_link_ksettings *cmd)
{
	struct alder_phy_settings_block *b = (struct alder_phy_settings_block *)(void *)cmd;
	struct switch_port *port = FUN_0010f928(phy);
	struct {
		u32 speed;
		u8 duplex;
		u8 pad[3];
	} st = { };
	u32 uniphy, mode, link, speed;
	u8 duplex;

	if (!port)
		return 0;

	uniphy = port_id_to_uniphy_index(port->id);
	mode = uniphy_mac_mode(uniphy);

	if (mode == ALDER_MAC_MODE_NONE) {
		alder_pr_err("%s:error: Can't get sfp port status", __func__);
		link = 0;
		speed = 0xffffffffu;
		duplex = 0;
	} else if (mode == 0xe) {
		if (__adpt_hppe_uniphy_10g_r_linkup(uniphy, 3) &&
		    !(b->sfp_flags & 2)) {
			link = 1;
			speed = 10000;
			duplex = 1;
		} else {
			link = 0;
			speed = 0xffffffffu;
			duplex = 0;
		}
	} else {
		u32 ok = uniphy_sgmii_link_status(uniphy, &st.speed);

		if (mode == 0xc) {
			if (ok && !(b->sfp_flags & 2)) {
				link = 1;
				speed = 2500;
				duplex = 1;
			} else {
				link = 0;
				speed = 0xffffffffu;
				duplex = 0;
			}
		} else {
			u32 v = qca_uniphy_reg_read(uniphy, 0x478);

			link = (v >> 15) & 1;
			speed = st.speed;
			duplex = st.duplex & 1;
		}
	}

	b->link = (u16)link;
	b->speed = speed;
	b->duplex = duplex;

	ppe_sfp_adv_flag(b, (alder_glb_port_raw(port->id) &
			     0x30000000000000ULL) == 0);

	if (mode == 0x14) {
		b->speed = 1000;
		b->duplex = 1;
		b->link = (b->sfp_flags & 2) ? 0 : 1;
	} else if ((mode > 0x14 || (mode & 0xfd) != 0xc) &&
		   uniphy_speed_force_mode_get(uniphy)) {
		b->speed = *(u32 *)((u8 *)phy + 0xec);
		b->duplex = *(u8 *)((u8 *)phy + 0xf0);
	}

	return 0;
}

/*
 * Vendor .data+0x21f0, 0x50 bytes.  The default ops chain is empty (no
 * relocation in .rela.data) and slot +0x40 is the SFP EEPROM callback that
 * phy_helper invokes as read_eeprom(phy, buf, off, len); switch.h calls
 * that byte offset "reserved_40".
 */
struct switch_phy_ops alder_switch_ppe_sfp_ops = {
	.init		= ppe_sfp_init,
	.disable	= ppe_sfp_disable,
	.set_settings	= ppe_sfp_set_settings,
	.get_settings	= ppe_sfp_get_settings,
	.reserved_40	= (void (*)(void))ppe_sfp_eeprom_read,
};

/* ------------------------------------------------------ uniphy mapping */

/*
 * 0x112280.  Alder: ports 1..4 -> uniphy 0, port 5 -> uniphy 1, port 6 ->
 * uniphy 2.  On Miami (ipq5332, board bit 29) ports 2..4 share uniphy 1.
 */
u32 port_id_to_uniphy_index(u32 port_id)
{
	if (port_id == 6)
		return 2;
	if (port_id < 7) {
		if (port_id == 5)
			return 1;
		if (port_id == 1)
			return 0;
		if (port_id - 2 < 3)
			return (g_board_info >> 29) & 1;
	}
	return 0xffffffff;
}

/* ------------------------------------------------- UNIPHY register window */

/*
 * 0x112210 / vendor FUN_00112210: three 0x10000-byte UNIPHY windows based
 * at g_ioregs.uniphy_base.
 */
static void __iomem *alder_uniphy_base(u32 uniphy)
{
	if (uniphy == 2)
		return g_ioregs.uniphy_base + 0x20000;
	if (uniphy > 2) {
		alder_pr_err("%s:error: Uniphy%d - out of range!",
			     "uniphy_base", uniphy);
		return NULL;
	}
	if (uniphy == 0)
		return g_ioregs.uniphy_base;

	return g_ioregs.uniphy_base + 0x10000;
}

/* 0x1122e0 */
u32 qca_uniphy_reg_read(u32 uniphy, u32 offset)
{
	void __iomem *base = alder_uniphy_base(uniphy);
	u32 val;

	if (!base)
		return 0xffffffff;

	if (offset > 0x7fff) {
		asm volatile("dmb oshst" ::: "memory");
		writel((offset >> 8) & 0xffff, base + 0x83fc);
		offset = ((offset & 0xff) << 2) | 0x8000;
	}

	val = readl(base + offset);
	asm volatile("dmb oshld" ::: "memory");

	return val;
}

/* 0x112340 */
void qca_uniphy_reg_write(u32 uniphy, u32 offset, u32 value)
{
	void __iomem *base = alder_uniphy_base(uniphy);

	if (!base)
		return;

	if (offset > 0x7fff) {
		asm volatile("dmb oshst" ::: "memory");
		writel((offset >> 8) & 0xffff, base + 0x83fc);
		offset = ((offset & 0xff) << 2) | 0x8000;
	}

	asm volatile("dmb oshst" ::: "memory");
	writel(value, base + offset);
}

/* ------------------------------------------------------- stats helpers */

/*
 * 0x110118.  VSI/PPE per-port counter group.  @port is the zero-based
 * port index, @stats the 0x3f0-byte block whose first two u64 words are
 * the validity bitmap.  Registers are 32-bit, at
 * 0x500800 + port*0x4000 + table.register; wide entries add +4 and keep
 * the low word raw (the vendor only trims the high word).
 */
void FUN_00110118(u32 port, void *stats)
{
	u32 i;

	for (i = 0; i < ARRAY_SIZE(alder_vsi_stat_items); i++) {
		const struct alder_vsi_stat_item *it = &alder_vsi_stat_items[i];
		u32 off, v;
		u64 out;

		if (it->idx < 0)
			continue;

		off = (u16)it->reg + port * 0x4000 + 0x500800;
		v = alder_ppe_rd32(off);
		if (!it->wide) {
			out = alder_mib_trim(v);
		} else {
			u32 v2 = alder_ppe_rd32(off + 4);

			out = (u64)v | ((u64)alder_mib_trim(v2) << 32);
		}

		*(u64 *)((u8 *)stats + ((u32)it->idx + 2) * 8) = out;
	}
}

/*
 * 0x1101d8.  GMAC per-port counter group.  The register window starts at
 * 0x1040 + port*0x200 and advances by 4 bytes for every table entry (the
 * vendor overlaps the two-counter entries with the next slot).  Slot 0x10
 * and 0x1d are 64-bit counters built from two raw reads.
 */
void FUN_001101d8(u32 port, void *stats)
{
	u64 vals[ARRAY_SIZE(eth_stat_items_alder_gmac) - 1] = { };
	u32 off = 0x1040 + port * 0x200;
	u32 i, j;

	for (i = 0, j = 0; i < ARRAY_SIZE(eth_stat_items_alder_gmac); i++) {
		const struct alder_gmac_stat_item *it =
			&eth_stat_items_alder_gmac[i];

		if (it->str_idx == -1)
			break;

		if (it->stat_idx >= 0) {
			u32 v = alder_ppe_rd32(off);

			if (it->stat_idx == 0x10 || it->stat_idx == 0x1d)
				vals[j] = (u64)v |
					  ((u64)alder_ppe_rd32(off + 4) << 32);
			else
				vals[j] = alder_mib_trim(v);
		}

		off += 4;
		j++;
	}

	for (i = 0, j = 0; i < ARRAY_SIZE(eth_stat_items_alder_gmac); i++) {
		const struct alder_gmac_stat_item *it =
			&eth_stat_items_alder_gmac[i];

		if (it->str_idx == -1)
			break;

		if (it->stat_idx >= 0)
			*(u64 *)((u8 *)stats + 0x10 +
				 (u32)it->stat_idx * 8) = vals[j];
		j++;
	}
}
