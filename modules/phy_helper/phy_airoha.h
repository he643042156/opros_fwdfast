/* SPDX-License-Identifier: GPL-2.0 */
/*
 * phy_airoha.h - internal helpers shared by the P3 backends
 * (phy_airoha.c: Airoha EN8801S/EN8811/MediaTek, phy_qca.c: QCA/Atheros).
 *
 * This file is NOT part of the frozen phy_helper.h ABI.  Nothing declared
 * here is exported from the module or visible to consumers; the symbols
 * only cross the phy_airoha.o <-> phy_qca.o object boundary inside the
 * single phy_helper.ko.
 */
#ifndef _PHY_AIROHA_INTERNAL_H
#define _PHY_AIROHA_INTERNAL_H

#include <linux/string.h>
#include <linux/leds.h>
#include "phy_helper.h"

/*
 * Vendor LED private object.  The vendor keeps only an 8-byte pointer to
 * it in phy->priv (+0x2d0) and allocates the object from a kmem_cache;
 * the port uses kzalloc().  The vendor writes the last brightness value at
 * object+0x1c and embeds struct led_classdev at object+0x20.  We keep the
 * same semantics with real 6.18 structure members instead of hard offsets.
 */
struct phy_led_priv {
	struct phy *phy;		/* vendor +0x00 */
	int value;			/* vendor +0x1c: last brightness */
	bool registered;
	char name[20];			/* "%s-phy": IFNAMSIZ-1 + 4 + NUL */
	struct led_classdev cdev;	/* vendor +0x20 */
};

typedef void (*phy_led_set_fn)(struct led_classdev *cdev,
			       enum led_brightness brightness);

struct phy_led_priv *phy_led_register(struct phy *phy, phy_led_set_fn set,
				      const char *trigger);
void phy_led_unregister(struct phy_led_priv *led);

/* Vendor FUN_001190c8: strcmp(get_hcfg(0x17, 0), name), NULL-safe. */
int phy_board_cmp(const char *name);

static inline bool phy_board_is(const char *name)
{
	return phy_board_cmp(name) == 0;
}

/*
 * The vendor private area phy+0x2d0 is a per-backend union (see
 * ABI_NOTES.md 3.1).  These accessors move the LED pointer through memcpy
 * so the u8[] member never gets an aliasing/alignment warning.
 */
static inline void *phy_priv_get(struct phy *phy)
{
	void *p;

	memcpy(&p, phy->priv, sizeof(p));
	return p;
}

static inline void phy_priv_set(struct phy *phy, void *p)
{
	memcpy(phy->priv, &p, sizeof(p));
}

#endif /* _PHY_AIROHA_INTERNAL_H */
