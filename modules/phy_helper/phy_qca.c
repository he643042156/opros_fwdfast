// SPDX-License-Identifier: GPL-2.0
/*
 * phy_qca.c - QCA8081 / Atheros PHY backends.
 *
 * Reconstructed from RouterOS 7.26beta7 arm64 phy_helper.ko (Linux 5.6.3):
 *
 *   phy_qca8081_ops     .data+0x88  base phy_default_ops, init
 *                                   phy_qca8081_init, cleanup
 *                                   phy_atheros_led_cleanup, enable
 *                                   phy_qca8081_enable, set_settings
 *                                   phy_qca8081_set_settings, get_settings
 *                                   phy_qca8081_get_settings, dump
 *                                   phy_qca8081_dump
 *   phy_atheros_led_ops .data+0xd8  base phy_default_ops, init
 *                                   phy_atheros_led_init, cleanup
 *                                   phy_atheros_led_cleanup, enable
 *                                   phy_atheros_led_enable
 *   phy_atheros_ops     .data+0x128 base phy_default_ops, init
 *                                   phy_atheros_init, cleanup
 *                                   phy_atheros_led_cleanup, enable
 *                                   phy_atheros_enable
 *
 * The QCA parts expose their extended registers through a pair of clause-22
 * registers: write the 16-bit register index to .data+0x80 (default 0x1d)
 * and read/write the value at .data+0x84 (default 0x1e).  The Motorcom PHY
 * ID 0x4f51e91b switches the pair to 0x1e/0x1f at runtime, exactly like the
 * vendor globals.
 *
 * 6.18 adaptations (see NOTES_P3.md): the vendor BUG()s in the LED paths and
 * frees a still-registered led_classdev; the port logs/returns and calls
 * led_classdev_unregister() before kfree().
 */
#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/export.h>
#include <linux/string.h>
#include <linux/of.h>
#include <linux/bitops.h>
#include <linux/leds.h>
#include "phy_helper.h"
#include "phy_airoha.h"

/* Vendor .data+0x80 / .data+0x84. */
static u16 qca_addr_reg = 0x1d;
static u16 qca_data_reg = 0x1e;

/* Vendor FUN_00103ce8: indirect register read. */
static u16 qca_ireg_rd(struct phy *phy, u32 reg)
{
	phy_cl22_wr(phy, qca_addr_reg, (u16)reg);
	return phy_cl22_rd(phy, qca_data_reg);
}

/*
 * Vendor FUN_00103d18(phy, reg, clear, set):
 *	new = (old | set) & ~clear; write only if it changed.
 */
static void qca_ireg_rmw(struct phy *phy, u32 reg, u32 clear, u32 set)
{
	u32 v = qca_ireg_rd(phy, reg);
	u32 nv = (v | set) & ~clear;

	if (v == nv)
		return;
	phy_cl22_wr(phy, qca_addr_reg, (u16)reg);
	phy_cl22_wr(phy, qca_data_reg, (u16)nv);
}

/* ------------------------------------------------------- QCA8081 enable */
/* Vendor 0x103d90 */
static void phy_qca8081_enable(struct phy *phy)
{
	phy_default_enable(phy);
	phy_mmd_wr(phy, 7, 0x3c, 0);
	qca_ireg_rmw(phy, 0x0b, 0x8000, 0);
}

/* ------------------------------------------------------- Atheros enable */
/* Vendor 0x103dc8 */
static void phy_atheros_enable(struct phy *phy)
{
	u32 id, mode;
	u64 hit;

	phy_default_enable(phy);

	id = ((u32)phy_cl22_rd(phy, 2) << 16) | phy_cl22_rd(phy, 3);

	if (id < 0x4dd075) {
		if (id < 0x4dd070) {
			if (id == 0x10a)
				return;
			goto tail;
		}
		hit = 0x15U >> ((id - 0x4dd070) & 0x3f);
	} else if ((u32)(id - 0x4dd082) > 0x3e) {
		if (id == 0x4f51e91b) {
			printk("Motorcom PHY\n");
			qca_addr_reg = 0x1e;
			qca_data_reg = 0x1f;
			qca_ireg_rmw(phy, 0xa00c, 0, 0x70);
			printk("LED0_CFG = 0x%x\n", qca_ireg_rd(phy, 0xa00c));
			return;
		}
		goto tail;
	} else {
		hit = 0x4001c00000000001ULL >>
		      ((id - 0x4dd082) & 0x3f);
	}

	if (hit & 1) {
		phy_mmd_wr(phy, 3, 0x805d, 0x1000);
		phy_mmd_wr(phy, 7, 0x3c, 0);
	}

tail:
	mode = phy->status_lo;
	if (mode - 9U < 2)
		qca_ireg_rmw(phy, 0, 0, 0x8000);
	if ((mode & 0xfffffffd) == 9)
		qca_ireg_rmw(phy, 5, 0, 0x100);
}

/* ------------------------------------------------------------ LED paths */

/* Vendor 0x103f50: low nibble of reg 0x19 maps the activity source. */
static void phy_atheros_led_act_set(struct led_classdev *cdev,
				    enum led_brightness brightness)
{
	struct phy_led_priv *led = container_of(cdev, struct phy_led_priv,
						cdev);
	struct phy *phy = led->phy;
	int value = (int)brightness;
	u16 v;

	led->value = value;
	v = phy_cl22_rd(phy, 0x19) & 0xfff0;
	if (value != -1) {
		if (value == 0)
			v |= 0x0a;
		else
			v |= 0x0f;
	}
	phy_cl22_wr(phy, 0x19, v);
}

/* Vendor 0x103fbc */
static void phy_qca8075_led_act_set(struct led_classdev *cdev,
				    enum led_brightness brightness)
{
	struct phy_led_priv *led = container_of(cdev, struct phy_led_priv,
						cdev);
	struct phy *phy = led->phy;
	int value = (int)brightness;
	u16 cfg;

	led->value = value;
	if (value == 0) {
		phy_mmd_wr(phy, 7, 0x8074, 0);
		cfg = 0;
	} else if (phy_board_cmp("c52-cp") == 0 ||
		   phy_board_cmp("c53-cp") == 0) {
		phy_mmd_wr(phy, 7, 0x8074, 0x630);
		cfg = 0x670;
	} else if (phy_board_cmp("s53-cp") == 0) {
		phy_mmd_wr(phy, 7, 0x8074, 0x670);
		cfg = 0x40;
	} else {
		return;
	}
	phy_mmd_wr(phy, 7, 0x8076, cfg);
}

/* Vendor 0x10436c */
static void phy_qca8081_led_act_set(struct led_classdev *cdev,
				    enum led_brightness brightness)
{
	struct phy_led_priv *led = container_of(cdev, struct phy_led_priv,
						cdev);
	struct phy *phy = led->phy;
	int value = (int)brightness;
	u16 cfg8078;

	led->value = value;

	if (value == 0) {
		if (!of_machine_is_compatible("ma53m")) {
			if (of_machine_is_compatible("ma00g") ||
			    phy_board_cmp("c53-cp") == 0 ||
			    phy_board_cmp("c22-cp") == 0) {
				phy_mmd_wr(phy, 7, 0x8074, 0);
				phy_mmd_wr(phy, 7, 0x901a, 0);
			} else if (phy_board_cmp("s53-cp") == 0) {
				phy_mmd_wr(phy, 7, 0x8074, 0x40);
				phy_mmd_wr(phy, 7, 0x901a, 0x40);
			}
		} else if (phy->mii.phy_id == 0) {
			phy_mmd_wr(phy, 7, 0x8074, 0);
			phy_mmd_wr(phy, 7, 0x901a, 0);
		} else {
			phy_mmd_wr(phy, 7, 0x8074, 0x40);
			phy_mmd_wr(phy, 7, 0x901a, 0x40);
		}
		phy_mmd_wr(phy, 7, 0x8078, 0);
		return;
	}

	if (phy_board_cmp("s53-cp") == 0) {
		phy_mmd_wr(phy, 7, 0x8074, 0);
		phy_mmd_wr(phy, 7, 0x901a, 0x46);
		phy_mmd_wr(phy, 7, 0x8076, 0x8000);
		cfg8078 = 0x3e70;
	} else {
		if (phy_board_cmp("c53-cp") == 0 ||
		    phy_board_cmp("c22-cp") == 0) {
			phy_mmd_wr(phy, 7, 0x8074, 0);
			phy_mmd_wr(phy, 7, 0x901a, 6);
			cfg8078 = 0;
		} else if (of_machine_is_compatible("ma53m")) {
			if (phy->mii.phy_id == 0) {
				phy_mmd_wr(phy, 7, 0x8074, 0x40);
				phy_mmd_wr(phy, 7, 0x901a, 6);
			} else {
				phy_mmd_wr(phy, 7, 0x8074, 0);
				phy_mmd_wr(phy, 7, 0x901a, 0x46);
			}
			cfg8078 = 0x8000;
		} else if (of_machine_is_compatible("ma00g")) {
			phy_mmd_wr(phy, 7, 0x8074, 0x40);
			phy_mmd_wr(phy, 7, 0x901a, 6);
			cfg8078 = 0x8000;
		} else {
			cfg8078 = 0x8000;
		}
		phy_mmd_wr(phy, 7, 0x8076, 0x8670);
	}
	phy_mmd_wr(phy, 7, 0x8078, cfg8078);
}

/* Vendor FUN_001045b8: register the "%s-phy" classdev. */
static void phy_qca_led_classdev_register(struct phy *phy,
					  phy_led_set_fn set)
{
	phy_led_register(phy, set, "dark-mode-trigger");
}

/* Vendor 0x1047c0 (no default trigger) */
static void phy_atheros_led_init(struct phy *phy)
{
	if (!phy_led_register(phy, phy_atheros_led_act_set, NULL))
		return;
	phy_default_init(phy);
}

/* Vendor 0x1040b0 */
static void phy_atheros_led_enable(struct phy *phy)
{
	if (!phy_priv_get(phy)) {
		/* ADAPTED: vendor BUG()s on a missing classdev. */
		pr_err("%s: LED classdev not registered\n", phy_name(phy));
		return;
	}
	phy_atheros_enable(phy);
	phy_cl22_wr(phy, 0x18, 0x5200);
	phy_cl22_wr(phy, 0x12, 0x4d80);
	phy_cl22_rd(phy, 0x13);
}

/* Vendor 0x103fa4 */
static void phy_atheros_led_cleanup(struct phy *phy)
{
	struct phy_led_priv *led = phy_priv_get(phy);

	if (!led)
		return;
	phy_priv_set(phy, NULL);
	/* ADAPTED: vendor kfree()s a still-registered classdev. */
	phy_led_unregister(led);
}

/* -------------------------------------------------------------- dump */
/* Vendor 0x1040f8 */
static void phy_qca8081_dump(struct phy *phy)
{
	u32 i;

	printk("MMD1 0x00: %04x\n", phy_mmd_rd(phy, 1, 0x00));
	printk("MMD1 0x07: %04x\n", phy_mmd_rd(phy, 1, 0x07));
	printk("MMD3 0x00: %04x\n", phy_mmd_rd(phy, 3, 0x00));
	printk("MMD7 0x20: %04x\n", phy_mmd_rd(phy, 7, 0x20));
	printk("MMD7 0x21: %04x\n", phy_mmd_rd(phy, 7, 0x21));
	printk("MMD7 0x3c: %04x\n", phy_mmd_rd(phy, 7, 0x3c));
	printk("DEBUG-REGS:\n");
	for (i = 0; i < 0x20; i++) {
		printk("\001c%04x ", qca_ireg_rd(phy, i));
		if ((i & 7) == 7)
			printk("\001c\n");
	}
}

/* ---------------------------------------------------- settings ops */
/* Vendor 0x104240 */
static void phy_qca8081_set_settings(struct phy *phy, const void *settings)
{
	const struct phy_settings_block *req = settings;
	u16 v20, ctrl, data;
	u32 speed;

	v20 = phy_mmd_rd(phy, 7, 0x20);
	if (req->advertising[0] & BIT_ULL(47))
		v20 |= 0x80;
	else
		v20 &= ~0x80;
	phy_mmd_wr(phy, 7, 0x20, v20);

	phy_default_set_settings(phy, settings);
	if (req->autoneg != 0)
		return;

	ctrl = phy_mmd_rd(phy, 1, 7);
	data = phy_mmd_rd(phy, 1, 0);
	data &= 0xdfa3;
	speed = req->speed;
	if (speed == 10) {
		ctrl = 0xf;
	} else if (speed == 100) {
		data |= 0x2000;
		ctrl = 0xe;
	} else if (speed == 1000) {
		data |= 0x40;
		ctrl = 0xc;
	} else if (speed == 2500) {
		ctrl = 0x30;
		data |= 0x2058;
	}
	phy_mmd_wr(phy, 1, 0, data);
	phy_mmd_wr(phy, 1, 7, ctrl);
	phy_cl22_wr(phy, 0, req->duplex == 0 ? 0x40 : 0x140);
}

/* Vendor 0x104850 */
static void phy_qca8081_get_settings(struct phy *phy, void *settings)
{
	struct phy_settings_block *b = settings;
	u16 v;

	phy_default_get_settings(phy, settings);

	v = phy_cl22_rd(phy, 0x11);
	if ((v & 0xb80) == 0xa00) {
		b->speed = 2500;
		if ((v >> 13) & 1)
			b->duplex = 1;
	}
	if (b->autoneg == 0 && b->link != 0)
		b->speed = PHY_REQUESTED_BLOCK(phy)->speed;

	v = phy_mmd_rd(phy, 7, 0x21);
	if ((v >> 5) & 1)
		b->lp_advertising[0] |= BIT_ULL(47);
	v = phy_mmd_rd(phy, 7, 0x20);
	if ((v >> 7) & 1)
		b->advertising[0] |= BIT_ULL(47);
}

/* ------------------------------------------------------------- inits */
/* Vendor 0x104660 */
static void phy_atheros_init(struct phy *phy)
{
	phy_default_init(phy);

	if (phy_board_cmp("c52-cp") != 0 &&
	    phy_board_cmp("s53-cp") != 0 &&
	    phy_board_cmp("c53-cp") != 0)
		return;

	phy_qca_led_classdev_register(phy, phy_qca8075_led_act_set);
}

/* Vendor 0x1046f8 */
static void phy_qca8081_init(struct phy *phy)
{
	phy_default_init(phy);
	phy->settings.supported[0] |= BIT_ULL(47);

	if (of_machine_is_compatible("ma53m") ||
	    of_machine_is_compatible("ma00g") ||
	    phy_board_cmp("s53-cp") == 0 ||
	    phy_board_cmp("c22-cp") == 0 ||
	    phy_board_cmp("c53-cp") == 0)
		phy_qca_led_classdev_register(phy, phy_qca8081_led_act_set);
}

/* --------------------------------------------------------------- tables */

struct phy_ops phy_qca8081_ops = {
	.base		= &phy_default_ops,
	.init		= phy_qca8081_init,
	.cleanup	= phy_atheros_led_cleanup,
	.enable		= phy_qca8081_enable,
	.set_settings	= phy_qca8081_set_settings,
	.get_settings	= phy_qca8081_get_settings,
	.dump		= phy_qca8081_dump,
};
EXPORT_SYMBOL(phy_qca8081_ops);

struct phy_ops phy_atheros_led_ops = {
	.base		= &phy_default_ops,
	.init		= phy_atheros_led_init,
	.cleanup	= phy_atheros_led_cleanup,
	.enable		= phy_atheros_led_enable,
};
EXPORT_SYMBOL(phy_atheros_led_ops);

struct phy_ops phy_atheros_ops = {
	.base		= &phy_default_ops,
	.init		= phy_atheros_init,
	.cleanup	= phy_atheros_led_cleanup,
	.enable		= phy_atheros_enable,
};
EXPORT_SYMBOL(phy_atheros_ops);
