// SPDX-License-Identifier: GPL-2.0
/*
 * phy_airoha.c - Airoha EN8801S / EN8811 and MediaTek PHY backends.
 *
 * Reconstructed from RouterOS 7.26beta7 arm64 phy_helper.ko (Linux 5.6.3):
 *
 *   phy_airoha_ops   .data+0x610  init phy_airoha_init, cleanup
 *                                phy_airoha_cleanup, enable phy_airoha_enable,
 *                                get_settings en8801s_read_status
 *   phy_en8811_ops   .data+0x5c0  init phy_en8811_init, enable
 *                                phy_en8811_enable, set/get_settings
 *   phy_mediatek_ops .data+0x660  init phy_mediatek_init, cleanup
 *                                phy_mediatek_cleanup, enable
 *                                phy_mediatek_enable, set/get_settings
 *
 * All three tables chain .base = &phy_default_ops, so the slots they leave
 * NULL (cleanup/disable/dump/eeprom where the vendor leaves them empty) are
 * served by the default table exactly as in the vendor base-chain walk.
 *
 * Access model.  The vendor SDK talks to sub-devices on the PHY's internal
 * MDIO bus by calling mii.mdio_read/mdio_write with addresses 0, 1 or
 * mii.phy_id+1 and an extended 32-bit register encoding:
 *
 *	reg[31:6] -> register 0x1f (page/address high bits)
 *	reg[5:2]  -> register index, low 16 data bits in that register
 *	reg[1:0]  -> implicit (not exposed)
 *	high 16 data bits -> register 0x10
 *
 * The EN8801S PBUS uses a second, command/data interface on MDIO address 0
 * (registers 0xd/0xe and 0x10/0x11/0x12).  The en8811 "own address"
 * indirect access uses page 4 and registers 0x15..0x18.  All of these are
 * reproduced verbatim; only P1's phy_cl22_rd/wr wrappers (which target the
 * PHY's own address) are used for the own-address accesses.
 *
 * 6.18 adaptations (all documented in NOTES_P3.md):
 *  - __const_udelay(0x418958/0x8312b0) -> udelay(1000)/udelay(2000); the
 *    vendor constant encodes microseconds for its timer base, so the port
 *    spells the physical delay out.
 *  - the vendor BUG()s on a duplicate LED allocation / missing LED object;
 *    the port logs and returns like P1's other BUG() adaptations.
 *  - led_classdev_unregister() is called before kfree() in the LED cleanup
 *    paths; the vendor frees a still-registered classdev.
 *  - phy_board_name() may be NULL on 6.18 (get_hcfg absent); the vendor
 *    strcmp()s it unconditionally.
 */
#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/export.h>
#include <linux/slab.h>
#include <linux/string.h>
#include <linux/delay.h>
#include <linux/jiffies.h>
#include <linux/of.h>
#include <linux/bitops.h>
#include <linux/leds.h>
#include <linux/swab.h>
#include "phy_helper.h"
#include "phy_airoha.h"

/* Vendor u32 at phy+0x190 (P1 exposes it as reserved_190[]): EN8801S PBUS
 * initialisation phase, 0 = idle, 1 = phase 1 done, 2 = phase 2 done. */
static_assert(offsetof(struct phy, reserved_190) == 0x190);

static inline u32 *en8801_phase_state(struct phy *phy)
{
	return (u32 *)((u8 *)phy + 0x190);
}

/* ------------------------------------------------- raw MDIO accessors */
/*
 * These address sub-devices (0, 1, mii.phy_id + 1), so they cannot use the
 * P1 phy_cl22_* wrappers, which always target mii.phy_id.  The value is
 * passed as a full int like struct mii_if_info.mdio_write() expects: the
 * vendor encodes 24-bit page values in registers 0x1f.
 */
static void phy_raw_wr(struct phy *phy, int addr, int reg, u32 val)
{
	if (phy->mii.mdio_write)
		phy->mii.mdio_write(phy->mii.dev, addr, reg, val);
}

static u16 phy_raw_rd(struct phy *phy, int addr, int reg)
{
	if (!phy->mii.mdio_read)
		return 0xffff;
	return (u16)phy->mii.mdio_read(phy->mii.dev, addr, reg);
}

/* ------------------------------------------------ shared board helpers */

/*
 * Vendor FUN_001190c8.  get_hcfg() returns NULL on 6.18 (the vendor symbol
 * is absent), so make an unknown board compare unequal to every name; that
 * is what a valid but unlisted RouterOS board name would do in the vendor.
 */
int phy_board_cmp(const char *name)
{
	const char *board = phy_board_name();

	if (!board)
		return 1;
	return strcmp(board, name);
}

/* ---------------------------------------------------- shared LED object */

struct phy_led_priv *phy_led_register(struct phy *phy, phy_led_set_fn set,
				      const char *trigger)
{
	struct phy_led_priv *led;
	int err;

	if (phy_priv_get(phy)) {
		/* ADAPTED: vendor BUG()s on a duplicate classdev. */
		pr_err("%s: LED classdev already registered\n", phy_name(phy));
		return NULL;
	}

	led = kzalloc(sizeof(*led), GFP_KERNEL);
	if (!led)
		return NULL;

	led->phy = phy;
	snprintf(led->name, sizeof(led->name), "%s-phy", phy_name(phy));
	led->cdev.name = led->name;
	led->cdev.brightness_set = set;
	led->cdev.default_trigger = trigger;

	err = led_classdev_register_ext(NULL, &led->cdev, NULL);
	if (err) {
		pr_warn("%s: led_classdev_register_ext failed: %d\n",
			phy_name(phy), err);
		kfree(led);
		return NULL;
	}

	led->registered = true;
	phy_priv_set(phy, led);
	return led;
}

void phy_led_unregister(struct phy_led_priv *led)
{
	if (!led)
		return;
	if (led->registered)
		led_classdev_unregister(&led->cdev);
	kfree(led);
}

/* -------------------------------------------- Airoha "own address" SMI */
/*
 * Vendor FUN_00119260: 32-bit read through page 4, address registers
 * 0x15/0x16 and data registers 0x17 (high) / 0x18 (low).
 */
static u32 en8811_indirect_rd(struct phy *phy, u32 reg)
{
	u16 hi, lo;

	phy_cl22_wr(phy, 0x1f, 4);
	phy_cl22_wr(phy, 0x10, 0);
	phy_cl22_wr(phy, 0x15, (reg >> 16) & 0xffff);
	phy_cl22_wr(phy, 0x16, reg & 0xffff);
	hi = phy_cl22_rd(phy, 0x17);
	lo = phy_cl22_rd(phy, 0x18);
	phy_cl22_wr(phy, 0x1f, 0);
	return ((u32)hi << 16) | lo;
}

/* Vendor FUN_00119388: select MMD7 register 0x20 (AN control). */
static void en8811_smi_page(struct phy *phy)
{
	phy_cl22_wr(phy, 0x0d, 7);
	phy_cl22_wr(phy, 0x0e, 0x20);
	phy_cl22_wr(phy, 0x0d, 0x4007);
}

/* Vendor FUN_001193c0: 100M-F / 1000M-F / 2500M-F advertisement bits. */
static void en8811_sgmii_adv(struct phy *phy, int full100, int full1000,
			     int full2500)
{
	u16 v;

	phy_cl22_mod(phy, 4, 0x100, (full100 & 1) << 8);
	phy_cl22_mod(phy, 9, 0x200, (full1000 & 1) << 9);
	en8811_smi_page(phy);
	v = phy_cl22_rd(phy, 0x0e);
	en8811_smi_page(phy);
	phy_cl22_wr(phy, 0x0e, (v & ~0x80) | ((full2500 & 1) << 7));
}

/* ---------------------------------------------- Airoha SDK / PBUS access */
/*
 * Vendor FUN_00118fc8: 32-bit indirect write to mii.phy_id + 1 using the
 * page/index/data split described at the top of the file.
 */
static void airoha_smi_wr(struct phy *phy, u32 reg, u32 val)
{
	int addr = phy->mii.phy_id + 1;

	phy_raw_wr(phy, addr, 0x1f, (reg >> 6) & 0x3ffffff);
	phy_raw_wr(phy, addr, (reg >> 2) & 0xf, val & 0xffff);
	phy_raw_wr(phy, addr, 0x10, (val >> 16) & 0xffff);
}

/* Vendor FUN_0011903c: read-modify-write of the above. */
static void airoha_smi_rmw(struct phy *phy, u32 reg, u32 clear, u32 set)
{
	int addr = phy->mii.phy_id + 1;
	u32 low, high;

	phy_raw_wr(phy, addr, 0x1f, (reg >> 6) & 0x3ffffff);
	low = phy_raw_rd(phy, addr, (reg >> 2) & 0xf);
	high = phy_raw_rd(phy, addr, 0x10);
	airoha_smi_wr(phy, reg, ((low | (high << 16)) & ~clear) | set);
}

/* Vendor FUN_00119a78: PBUS command/data write on MDIO address 0. */
static void airoha_pbus_wr(struct phy *phy, u32 cmd, u16 val)
{
	phy_raw_wr(phy, 0, 0x0d, 0x1e);
	phy_raw_wr(phy, 0, 0x0e, cmd);
	phy_raw_wr(phy, 0, 0x0d, 0x401e);
	phy_raw_wr(phy, 0, 0x0e, val);
}

/* Vendor FUN_00119af8: PBUS read-back on MDIO address 0. */
static void airoha_pbus_rd(struct phy *phy, u32 cmd, u16 *val)
{
	phy_raw_wr(phy, 0, 0x0d, 0x1e);
	phy_raw_wr(phy, 0, 0x0e, cmd);
	phy_raw_wr(phy, 0, 0x0d, 0x401e);
	*val = phy_raw_rd(phy, 0, 0x0e);
}

/* Vendor FUN_00119be0: PBUS command with 32-bit payload (page 0x52b5). */
static void airoha_pbus_cmd(struct phy *phy, u32 cmd, u32 data)
{
	phy_raw_wr(phy, 0, 0x1f, 0x52b5);
	phy_raw_wr(phy, 0, 0x11, data & 0xffff);
	phy_raw_wr(phy, 0, 0x12, (data >> 16) & 0xffff);
	phy_raw_wr(phy, 0, 0x10, cmd | 0x8000);
	phy_raw_wr(phy, 0, 0x1f, 0);
}

/* Vendor FUN_00119b84: 32-bit indirect write, explicit MDIO address. */
static void airoha_indirect_wr(struct phy *phy, int addr, u32 reg, u32 val)
{
	phy_raw_wr(phy, addr, 0x1f, (reg >> 6) & 0xffffffff);
	phy_raw_wr(phy, addr, (reg >> 2) & 0xf, val & 0xffff);
	phy_raw_wr(phy, addr, 0x10, (val >> 16) & 0xffff);
}

/* Vendor FUN_00119cb4: 32-bit indirect read, explicit MDIO address. */
static u32 airoha_indirect_rd(struct phy *phy, int addr, u32 reg)
{
	u16 low, high;

	phy_raw_wr(phy, addr, 0x1f, (reg >> 6) & 0xffffffff);
	low = phy_raw_rd(phy, addr, (reg >> 2) & 0xf);
	high = phy_raw_rd(phy, addr, 0x10);
	return ((u32)high << 16) | low;
}

/* Vendor FUN_00119c60: indirect write on the hard-coded address 1. */
static void airoha_indirect_wr1(struct phy *phy, u32 reg, u32 val)
{
	airoha_indirect_wr(phy, 1, reg, val);
}

/* Vendor FUN_00119d08: indirect read-modify-write on address 1. */
static void airoha_indirect_rmw1(struct phy *phy, u32 reg, u32 set, u32 clear)
{
	u32 v = airoha_indirect_rd(phy, 1, reg);

	airoha_indirect_wr(phy, 1, reg, (v & ~clear) | set);
}

/* ------------------------------------------------ board / DT profile */
/*
 * These two helpers are classified "marvell_sdk" in the survey but are only
 * called from the Airoha EN8801S code.  The machine strings are the vendor
 * RouterOS board identities.
 */
static u32 get_sgmii_cfg(void)
{
	if (of_machine_is_compatible("marvell,alleycat5") ||
	    of_machine_is_compatible("econet,en7523") ||
	    of_machine_is_compatible("CRS830-8XB-16XP-4XS-2XQ") ||
	    of_machine_is_compatible("CRS830-24XG-4XS-2XQ"))
		return 0x8140;
	return 0x9140;
}

static u8 get_polarity_cfg(void)
{
	if (of_machine_is_compatible("waprax"))
		return 3;
	if (phy_board_is("crs304-ac5") || of_machine_is_compatible("e50"))
		return 0;
	if (of_machine_is_compatible("e62"))
		return 1;
	if (of_machine_is_compatible("e60gpon"))
		return 3;
	return 2;
}

/*
 * Vendor FUN_001190f4: read a 32-bit big-endian property from the
 * "airoha-phy" device tree node.  The vendor caches the node pointer in a
 * static without ever dropping the reference; the port looks the node up
 * per call and releases it (low-frequency, init/LED-change paths only).
 */
static u32 airoha_dt_prop_u32(const char *prop, u32 def)
{
	struct device_node *np;
	const u32 *v;

	np = of_find_node_by_name(NULL, "airoha-phy");
	if (!np)
		return def;
	v = of_get_property(np, prop, NULL);
	if (v)
		def = swab32(*v);
	of_node_put(np);
	return def;
}

/* Vendor FUN_00119170: amber LED index (property gated). */
static u32 airoha_led_amber_index(void)
{
	if (!phy_board_is("e62") && !phy_board_is("crs419w-hk") &&
	    !phy_board_is("crs419-hk"))
		return airoha_dt_prop_u32("amber-led", 9);
	return 3;
}

/* Vendor FUN_001191d8: green LED index (property gated). */
static u32 airoha_led_green_index(void)
{
	if (!phy_board_is("e62") && !phy_board_is("crs419w-hk") &&
	    !phy_board_is("crs419-hk"))
		return airoha_dt_prop_u32("green-led", 3);
	return 9;
}

/* --------------------------------------------------- Airoha LED setup */
/*
 * Vendor 0x1197c8.  Programs the EN8801S LED source groups through MMD
 * 0x1f / indirect registers 0x186c and 0x1870+base.  The board-name and DT
 * property tests only affect the "invert" defaults and the LED indices.
 */
static void phy_airoha_setup_leds(struct phy *phy)
{
	struct phy_led_priv *led = phy_priv_get(phy);
	u32 amber, a2, green, g2, g3;
	u32 reg, clear, set;
	u16 green_cfg, amber_cfg;

	if (led && led->value == 0)
		return;

	if (of_machine_is_compatible("e50")) {
		phy_mmd_wr(phy, 0x1f, 0x24, 0x8007);
		phy_mmd_wr(phy, 0x1f, 0x25, 0x3f);
		airoha_smi_rmw(phy, 0x186c, 0, 0x200);
		reg = 0x1878;
		clear = 0x700;
		set = 0;
	} else {
		if (!phy_board_is("crs419w-hk") &&
		    !phy_board_is("crs419-hk") &&
		    !phy_board_is("crs304-ac5"))
			green_cfg = airoha_dt_prop_u32("invert-green", 0) ?
					0xc001 : 0x8001;
		else
			green_cfg = 0xc001;

		if (!phy_board_is("crs320-ac") &&
		    !phy_board_is("wapr-ax") && !phy_board_is("e62"))
			amber_cfg = airoha_dt_prop_u32("invert-amber", 0) ?
					0xc008 : 0x8008;
		else
			amber_cfg = 0xc008;

		phy_mmd_wr(phy, 0x1f, 0x24, green_cfg);
		phy_mmd_wr(phy, 0x1f, 0x25, 0);
		phy_mmd_wr(phy, 0x1f, 0x26, amber_cfg);
		phy_mmd_wr(phy, 0x1f, 0x27, 0x3f);

		amber = airoha_led_amber_index();
		green = airoha_led_green_index();
		airoha_smi_rmw(phy, 0x186c, 0,
			       (1U << (amber & 0x3f)) |
			       (1U << (green & 0x3f)));

		amber = airoha_led_amber_index();
		a2 = airoha_led_amber_index();
		(void)airoha_led_amber_index();	/* vendor calls it 3x */
		airoha_smi_rmw(phy, (amber & 0xfffffffc) + 0x1870,
			       7U << ((a2 & 3) << 3), 0);

		green = airoha_led_green_index();
		g2 = airoha_led_green_index();
		g3 = airoha_led_green_index();
		reg = (green & 0xfffffffc) + 0x1870;
		clear = 7U << ((g2 & 3) << 3);
		set = 1U << ((g3 & 3) << 3);
	}

	airoha_smi_rmw(phy, reg, clear, set);
}

/* ------------------------------------------------- EN8801S phase 2 init */
/* Vendor 0x119d50.  Runs on the "PBUS type 4" part after phase 1. */
static void en8801s_phase2_init(struct phy *phy)
{
	u16 local;
	u32 v, poll, c30;
	int i;

	airoha_indirect_rmw1(phy, 0x1690, 0x80000000, 0);
	airoha_indirect_wr1(phy, 0x600, 0x0c000c00);
	airoha_indirect_wr1(phy, 0x10, 0xd801);
	airoha_indirect_wr1(phy, 0x0, get_sgmii_cfg());
	airoha_indirect_wr1(phy, 0xa14, 3);
	airoha_indirect_wr1(phy, 0x600, 0x0c000c00);
	airoha_indirect_wr1(phy, 0x1404, 0x4b);
	airoha_indirect_wr1(phy, 0x140c, 7);
	airoha_indirect_wr1(phy, 0x142c, 0x5050505);
	airoha_indirect_rmw1(phy, 0x1440, 0, 0x800);
	airoha_indirect_rmw1(phy, 0x1408, 0x20, 0);
	msleep(0xf);

	airoha_pbus_cmd(phy, 0xf82, 0x6fb90a);
	airoha_pbus_cmd(phy, 0xfb0, 0xe2f00);
	airoha_pbus_cmd(phy, 0x168c, 0x2ebaef);
	airoha_pbus_cmd(phy, 0x16a2, 0x40001);
	airoha_pbus_cmd(phy, 0x1686, 4);
	airoha_pbus_cmd(phy, 0x16b8, 0x3210);
	airoha_pbus_cmd(phy, 0x16a8, 0x24a);
	airoha_pbus_cmd(phy, 0x1698, 0x704d);
	airoha_pbus_cmd(phy, 0x169a, 0x2314f);
	airoha_pbus_cmd(phy, 0x16a0, 0x5010);
	airoha_pbus_cmd(phy, 0x169e, 0x3028);
	airoha_pbus_cmd(phy, 0xecc, 0x444444);
	airoha_pbus_cmd(phy, 0x3aa, 0x55a0);

	phy_raw_wr(phy, phy->mii.phy_id, 0x1f, 3);
	v = phy_raw_rd(phy, phy->mii.phy_id, 0x1c);
	phy_raw_wr(phy, phy->mii.phy_id, 0x1c,
		   (v & 0xc000) | (v & 0xff) | 0xc00);
	phy_raw_wr(phy, phy->mii.phy_id, 0x1c, 0xc92);
	phy_raw_wr(phy, phy->mii.phy_id, 0x1d, 1);
	phy_raw_wr(phy, phy->mii.phy_id, 0x1f, 0);

	airoha_pbus_wr(phy, 0x120, 0x8014);
	airoha_pbus_wr(phy, 0x122, 0xffff);
	airoha_pbus_wr(phy, 0x123, 0xffff);
	airoha_pbus_wr(phy, 0x144, 0x200);
	airoha_pbus_wr(phy, 0x14a, 0xee20);
	airoha_pbus_wr(phy, 0x189, 0x110);
	airoha_pbus_wr(phy, 0x19b, 0x111);
	airoha_pbus_wr(phy, 0x234, 0x181);
	airoha_pbus_wr(phy, 0x238, 0x120);
	airoha_pbus_wr(phy, 0x239, 0x117);
	airoha_pbus_wr(phy, 0x268, 0x7f4);
	airoha_pbus_wr(phy, 0x2d1, 0x733);
	airoha_pbus_wr(phy, 0x323, 0x11);
	airoha_pbus_wr(phy, 0x324, 0x13f);
	airoha_pbus_wr(phy, 0x326, 0x37);

	airoha_pbus_rd(phy, 0x324, &local);
	v = local;
	airoha_pbus_wr(phy, 0x324, v & 0xfdff);
	airoha_pbus_wr(phy, 0x19e, 0xc2);
	airoha_pbus_wr(phy, 0x013, 0);

	airoha_indirect_wr1(phy, 0x1c08, 0x40000040);
	for (i = 0; i < 5; i++) {
		udelay(1000);		/* vendor __const_udelay(0x418958) */
		poll = airoha_indirect_rd(phy, 1, 0x1c08);
		if (!((poll >> 30) & 1))
			break;
	}

	c30 = airoha_indirect_rd(phy, 1, 0x1c38);
	airoha_pbus_rd(phy, 0x12, &local);
	airoha_pbus_wr(phy, 0x12, (local & ~0x3f) | (c30 & 0x3f));
	airoha_pbus_rd(phy, 0x17, &local);
	airoha_pbus_wr(phy, 0x17, (local & ~0x3f) | ((c30 >> 8) & 0x3f));

	airoha_indirect_wr1(phy, 0x1c08, 0x40400040);
	for (i = 0; i < 5; i++) {
		udelay(1000);
		poll = airoha_indirect_rd(phy, 1, 0x1c08);
		if (!((poll >> 30) & 1))
			break;
	}

	c30 = airoha_indirect_rd(phy, 1, 0x1c30);
	airoha_pbus_wr(phy, 0x324, (v & 0xfffffc00) | (v & 0x1ff) |
				    (((c30 >> 0xc) & 1) << 9));
	phy_airoha_setup_leds(phy);
	printk("Phase2 initialize OK !\n");
}

/* ------------------------------------------------- EN8801S phase 1 init */
/* Vendor 0x11a208: PBUS firmware boot, SMI address and polarity setup. */
static void en8801s_phase1_init(struct phy *phy)
{
	u32 addr = 0x1e;
	u32 v, v2;
	u64 nv;
	u16 pol;
	int i, tries;

	msleep(0x5dc);			/* 1500 ms */

	/* Probe the PBUS sub-device: 0x1e first, then address 1. */
	for (i = 0; ; i++) {
		if (airoha_indirect_rd(phy, addr, 0x19a4) == 0x17a5)
			break;
		addr = 1;
		if (i == 1) {
			printk("EN8801 Probe fail!\n");
			return;
		}
	}

	printk("PBUS addr 0x%x: Start initialized.\n", addr);
	airoha_indirect_wr(phy, addr, 0x1a20, 3);
	for (i = 0; i < 10; i++)
		udelay(1000);

	v = airoha_indirect_rd(phy, addr, 0xcf8);
	pol = get_polarity_cfg();
	airoha_indirect_wr(phy, addr, 0xcf8,
			   (v & 0xffffffec) | pol | 0x10);
	for (i = 0; i < 500; i++)
		udelay(1000);

	v2 = airoha_indirect_rd(phy, addr, 0x18e0) & 0xf;
	if (v2 == 4)
		airoha_indirect_wr(phy, addr, 0x1900, 0x101009f);

	nv = airoha_indirect_rd(phy, addr, 0x19a8);
	nv &= (v2 == 4) ? 0xfffe0000ULL : 0xffff0000ULL;
	nv |= 0x100;
	printk("SMI_ADDR=%lx (renew)\n", (unsigned long)nv);
	for (i = 0; i < 10; i++)
		udelay(1000);
	airoha_indirect_wr(phy, addr, 0x19a8, (u32)nv);
	for (i = 0; i < 10; i++)
		udelay(1000);

	/* Wait for the PHY ID to appear after the PBUS boot. */
	for (tries = 5; ; ) {
		for (i = 0; i < 10; i++)
			udelay(1000);
		if (phy_raw_rd(phy, phy->mii.phy_id, 3) == 0x9461)
			break;
		if (--tries == 0) {
			printk("Initialize fail !\n");
			return;
		}
	}

	/* Release BMCR reset and wait for the self-clear. */
	v = phy_raw_rd(phy, phy->mii.phy_id, 0);
	phy_raw_wr(phy, phy->mii.phy_id, 0, v | 0x8000);
	for (tries = 5; ; ) {
		for (i = 0; i < 10; i++)
			udelay(1000);
		v = phy_raw_rd(phy, phy->mii.phy_id, 0);
		if (--tries == 0)
			break;
		if (!(v & 0x8000)) {
			*en8801_phase_state(phy) = 1;
			if (v2 == 4) {
				en8801s_phase2_init(phy);
				*en8801_phase_state(phy) = 2;
			}
			printk("Phase1 initialize OK ! (%s)\n",
			       "1.1.9_Generic");
			return;
		}
	}
	printk("Reset fail !\n");
}

/* ---------------------------------------------------- Airoha operations */

/* Vendor 0x119240 */
static void phy_airoha_cleanup(struct phy *phy)
{
	struct phy_led_priv *led = phy_priv_get(phy);

	if (!led)
		return;
	phy_priv_set(phy, NULL);
	/* ADAPTED: vendor kfree()s a still-registered classdev. */
	phy_led_unregister(led);
}

/* Vendor 0x119a30: LED brightness callback (vendor offsets -0x20 / -0x04). */
static void phy_airoha_led_act_set(struct led_classdev *cdev,
				   enum led_brightness brightness)
{
	struct phy_led_priv *led = container_of(cdev, struct phy_led_priv,
						cdev);
	struct phy *phy = led->phy;
	int value = (int)brightness;

	led->value = value;
	if (value == 0) {
		phy_mmd_wr(phy, 0x1f, 0x24, 0);
		phy_mmd_wr(phy, 0x1f, 0x26, 0);
		return;
	}
	phy_airoha_setup_leds(phy);
}

/* Vendor 0x119500 */
static void phy_airoha_init(struct phy *phy)
{
	en8801s_phase1_init(phy);
	phy_default_set_adv(phy, 1000, 0, 0, 0);

	if (phy_board_is("e50") || phy_board_is("e60") ||
	    phy_board_is("e62"))
		phy_led_register(phy, phy_airoha_led_act_set,
				 "dark-mode-trigger");

	phy_force_disable(phy);
}

/* Vendor 0x119a18 */
static void phy_airoha_enable(struct phy *phy)
{
	phy_airoha_setup_leds(phy);
	phy_default_enable(phy);
}

/* Vendor 0x11a4b0: phy_airoha_ops.get_settings (aka en8801s_read_status). */
static void en8801s_read_status(struct phy *phy, void *settings)
{
	struct phy_settings_block *b = settings;
	u32 speed, val;

	phy_default_get_settings(phy, settings);

	if (b->link == 0) {
		speed = 0;
		PHY_ACTIVE_BLOCK(phy)->speed = 0;
	} else {
		speed = b->speed;
	}

	if (*en8801_phase_state(phy) == 2) {
		airoha_indirect_rmw1(phy, 0x19e0, 1, 0);
		msleep(2);
		airoha_indirect_rmw1(phy, 0x19e0, 0, 1);
		*en8801_phase_state(phy) = 0;
	}

	if (PHY_ACTIVE_BLOCK(phy)->speed == speed)
		return;
	if (b->link == 0)
		return;
	if (*en8801_phase_state(phy) == 1) {
		en8801s_phase2_init(phy);
		*en8801_phase_state(phy) = 2;
	}

	airoha_indirect_wr1(phy, 0x600, 0x0c000c00);
	if (speed == 1000) {
		airoha_indirect_wr1(phy, 0x10, 0xd801);
		airoha_indirect_wr1(phy, 0x0, 0x140);
		airoha_indirect_wr1(phy, 0x0, get_sgmii_cfg());
		airoha_indirect_wr1(phy, 0xa14, 3);
		airoha_indirect_wr1(phy, 0x600, 0x0c000c00);
		udelay(2000);	/* vendor __const_udelay(0x8312b0) */
		val = 0x4b;
	} else if (speed == 100) {
		airoha_indirect_wr1(phy, 0x10, 0xd401);
		airoha_indirect_wr1(phy, 0x0, 0x140);
		airoha_indirect_wr1(phy, 0x0, get_sgmii_cfg());
		airoha_indirect_wr1(phy, 0xa14, 7);
		airoha_indirect_wr1(phy, 0x600, 0xc11);
		udelay(2000);
		val = 0x27;
	} else if (speed == 10) {
		airoha_indirect_wr1(phy, 0x10, 0xd001);
		airoha_indirect_wr1(phy, 0x0, 0x140);
		airoha_indirect_wr1(phy, 0x0, get_sgmii_cfg());
		airoha_indirect_wr1(phy, 0xa14, 0xb);
		airoha_indirect_wr1(phy, 0x600, 0xc11);
		udelay(2000);
		val = 0x27;
	} else {
		goto tail;
	}

	airoha_indirect_wr1(phy, 0x1404, val);
	airoha_indirect_wr1(phy, 0x140c, 7);

tail:
	airoha_indirect_rmw1(phy, 0x1690, 0x80000000, 0);
	airoha_indirect_rmw1(phy, 0x1694,
			     speed == 10 ? 0x80000000 : 0, 0x80000000);
	*en8801_phase_state(phy) = 2;
}

/* ----------------------------------------------------- EN8811 operation */

/* Vendor 0x11969c */
static void phy_en8811_init(struct phy *phy)
{
	phy_default_init(phy);
	phy->settings.supported[0] =
		(phy->settings.supported[0] & ~0x17ULL) | BIT_ULL(47);
}

/* Vendor 0x1192ec */
static void phy_en8811_enable(struct phy *phy)
{
	if (phy_cl22_rd(phy, 2) != 0xc0ff) {
		phy_default_enable(phy);
		return;
	}

	phy_cl22_clear(phy, 0, 0x800);
	airoha_smi_wr(phy, 0x5cf9f8, 0x10000);
	airoha_smi_wr(phy, 0x5cf9fc, 0);
	msleep(0x32);
	airoha_smi_wr(phy, 0x5cf9fc, 0x10000);
	airoha_smi_wr(phy, 0x5cf9f8, 0x10001);
	msleep(0x32);
}

/* Vendor 0x119434 */
static void phy_en8811_set_settings(struct phy *phy, const void *settings)
{
	const struct phy_settings_block *b = settings;
	u64 adv = b->advertising[0];

	phy_default_set_settings(phy, settings);

	if (b->autoneg != 0) {
		en8811_sgmii_adv(phy, (adv >> 3) & 1, (adv >> 5) & 1,
				 (adv >> 47) & 1);
		phy_cl22_set(phy, 0, 0x1000);
		goto tail;
	}

	switch (b->speed) {
	case 2500:
		en8811_sgmii_adv(phy, 0, 0, 1);
		break;
	case 100:
		en8811_sgmii_adv(phy, 1, 0, 0);
		break;
	case 1000:
		en8811_sgmii_adv(phy, 0, 1, 0);
		break;
	default:
		printk("EN8811: unknown speed option %d\n", b->speed);
		break;
	}

tail:
	phy_cl22_set(phy, 0, 0x200);
}

/* Vendor 0x119600 */
static void phy_en8811_get_settings(struct phy *phy, void *settings)
{
	struct phy_settings_block *b = settings;
	u32 v;

	phy_default_get_settings(phy, settings);

	v = en8811_indirect_rd(phy, 0x109d4);
	if ((v >> 4) & 1) {
		b->speed = 2500;
		b->duplex = 1;
	}
	if (b->autoneg == 0 && b->link != 0)
		b->speed = PHY_REQUESTED_BLOCK(phy)->speed;

	v = en8811_indirect_rd(phy, 0x3b30);
	if (v & 1)
		b->lp_advertising[0] |= BIT_ULL(47);

	en8811_smi_page(phy);
	if (phy_cl22_rd(phy, 0x0e) & 0x80)
		b->advertising[0] |= BIT_ULL(47);
}

/* -------------------------------------------------- MediaTek operation */
/* The vendor uses the same 0x38-byte private area with a state struct. */
struct phy_mediatek_priv {
	unsigned long stamp;	/* +0x2d0, jiffies of the forced-link latch */
	u32 speed;		/* +0x2d8 */
	u32 duplex;		/* +0x2dc */
	u8 flags;		/* +0x2e0, bit0 = link latch armed */
};

static_assert(sizeof(struct phy_mediatek_priv) <= sizeof(((struct phy *)0)->priv));

static struct phy_mediatek_priv *mtk_priv(struct phy *phy)
{
	return (struct phy_mediatek_priv *)phy->priv;
}

/* Speed table at vendor .rodata.cst8+0: 100, 1000, 2500. */
static const u16 mtk_speed_tab[3] = { 100, 1000, 2500 };

/* Vendor 0x11a6e8 */
static void phy_mediatek_cleanup(struct phy *phy)
{
}

/* Vendor 0x11ab00 */
static void phy_mediatek_init(struct phy *phy)
{
	u16 v;

	phy_default_init(phy);
	phy->settings.supported[0] =
		(phy->settings.supported[0] & ~0x17ULL) | BIT_ULL(47);

	v = phy_cl45_rd(phy, 0x1f, 0x40000024);
	phy_cl45_wr(phy, 0x1f, 0x40000024, (v & 0xbfff) | 0x87);
	phy_cl45_wr(phy, 0x1f, 0x40000026, 0x30);
	phy_force_disable(phy);
}

/* Vendor 0x11a958 */
static void phy_mediatek_enable(struct phy *phy)
{
	struct phy_mediatek_priv *p = mtk_priv(phy);
	const struct phy_settings_block *req = PHY_REQUESTED_BLOCK(phy);

	p->stamp = 0;
	p->speed = 0;
	p->duplex = 0;
	p->flags &= ~1U;
	phy_cl22_reset(phy);
	msleep(10);
	if (req->cmd == 0 || req->autoneg == 1) {
		phy_cl22_wr(phy, 0, 0x1200);
		phy_mmd_wr(phy, 7, 0x3c, 0);
	}
}

/* Vendor 0x11a6ec */
static void phy_mediatek_set_settings(struct phy *phy, const void *settings)
{
	const struct phy_settings_block *req = settings;
	struct phy_mediatek_priv *p = mtk_priv(phy);
	u16 v1, v2;
	u32 speed, duplex;

	if (req->autoneg == 0 &&
	    (p->speed == 0 || p->speed != req->speed ||
	     (u32)req->duplex != p->duplex)) {
		phy_cl22_wr(phy, 0, 0x800);
		msleep(0x14);
		phy_cl22_reset(phy);
		msleep(0x14);
		phy_cl22_clear(phy, 0, 0x800);
	}

	phy_default_set_settings(phy, settings);

	if (req->autoneg != 0) {
		p->speed = 0;
		p->duplex = 0;
		p->flags &= ~1U;
		phy_cl45_bit(phy, 7, 0x40000020, 7,
			     (PHY_REQUESTED_BLOCK(phy)->advertising[0] >> 47) & 1);
		phy_cl45_set(phy, 7, 0x40000000, 0x1200);
		return;
	}

	if (req->speed != p->speed || (u32)req->duplex != p->duplex) {
		p->flags &= ~1U;
		p->speed = req->speed;
		p->duplex = req->duplex;
	}

	duplex = req->duplex;
	speed = req->speed;
	v1 = phy_cl45_rd(phy, 1, 0x40000000);
	v2 = phy_cl45_rd(phy, 1, 0x40000007);
	v1 &= 0xde83;
	v2 &= 0xffc0;

	if (speed == 2500) {
		v2 |= 0x30;
		v1 |= 0x2058;
	} else if (speed < 2500) {
		if (speed == 100) {
			v1 |= 0x2000;
			v2 |= 0x0e;
		} else {
			if (speed == 1000)
				v1 |= 0x40;
			if (speed == 1000)
				v2 |= 0x0c;
		}
	}

	if (duplex == 1)
		v1 |= 0x100;
	phy_cl45_wr(phy, 1, 0x40000000, v1);
	phy_cl45_wr(phy, 1, 0x40000007, v2);
	phy_cl22_clear(phy, 0, 0x1200);
	phy_cl45_clear(phy, 7, 0x40000000, 0x1200);
	phy_cl45_bit(phy, 7, 0x40000020, 7, 0);

	if ((phy_cl22_rd(phy, 1) & 4) && (p->flags & 1) &&
	    (long)(jiffies - 100 - p->stamp) >= 0) {
		PHY_ACTIVE_BLOCK(phy)->link = 1;
		PHY_ACTIVE_BLOCK(phy)->speed = req->speed;
		PHY_ACTIVE_BLOCK(phy)->duplex = req->duplex;
	}
}

/* Vendor 0x11a9c4 */
static void phy_mediatek_get_settings(struct phy *phy, void *settings)
{
	struct phy_settings_block *b = settings;
	struct phy_mediatek_priv *p = mtk_priv(phy);
	const struct phy_settings_block *req = PHY_REQUESTED_BLOCK(phy);
	u32 v, idx, speed;

	phy_default_get_settings(phy, settings);

	if (b->autoneg == 1 &&
	    ((phy_cl45_rd(phy, 7, 0x40000001) >> 5) & 1)) {
		if ((phy_cl45_rd(phy, 7, 0x40000021) >> 5) & 1)
			b->lp_advertising[0] |= BIT_ULL(47);
		if ((phy_cl45_rd(phy, 7, 0x40000020) >> 7) & 1)
			b->advertising[0] |= BIT_ULL(47);

		v = phy_cl22_rd(phy, 0x1d);
		idx = ((v >> 2) & 7) - 1;
		speed = 10;
		if (idx < 3)
			speed = mtk_speed_tab[idx];
		if (b->link != 0) {
			b->speed = speed;
			b->duplex = 1;
		}
	}

	if (req->cmd == 0 || req->autoneg != 0 || b->link == 0) {
		p->flags &= ~1U;
	} else {
		if (!(p->flags & 1)) {
			p->flags |= 1;
			p->stamp = jiffies;
		} else if ((long)(jiffies - 100 - p->stamp) >= 0) {
			return;
		}
		b->link = 0;
	}
}

/* --------------------------------------------------------------- tables */

struct phy_ops phy_en8811_ops = {
	.base		= &phy_default_ops,
	.init		= phy_en8811_init,
	.enable		= phy_en8811_enable,
	.set_settings	= phy_en8811_set_settings,
	.get_settings	= phy_en8811_get_settings,
};
EXPORT_SYMBOL(phy_en8811_ops);

struct phy_ops phy_airoha_ops = {
	.base		= &phy_default_ops,
	.init		= phy_airoha_init,
	.cleanup	= phy_airoha_cleanup,
	.enable		= phy_airoha_enable,
	.get_settings	= en8801s_read_status,
};
EXPORT_SYMBOL(phy_airoha_ops);

struct phy_ops phy_mediatek_ops = {
	.base		= &phy_default_ops,
	.init		= phy_mediatek_init,
	.cleanup	= phy_mediatek_cleanup,
	.enable		= phy_mediatek_enable,
	.set_settings	= phy_mediatek_set_settings,
	.get_settings	= phy_mediatek_get_settings,
};
EXPORT_SYMBOL(phy_mediatek_ops);
