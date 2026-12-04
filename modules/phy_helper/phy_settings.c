// SPDX-License-Identifier: GPL-2.0
/*
 * phy_settings.c - vendor-private settings blocks and ethtool wrappers.
 *
 * The vendor keeps two 0x88-byte blocks per PHY:
 *	phy->settings  at phy+0x58  (active / current)
 *	phy->requested at phy+0xe0  (user requested)
 * Each block is an 8-byte link header followed by a 0x60-byte private
 * ethtool blob, a 0x10-byte pause parameter and a 0x10-byte FEC parameter.
 * The 0x60-byte view is byte-compatible with the 6.18 kernel
 * struct ethtool_link_ksettings (asserted in phy_helper.h).
 *
 * Vendor addresses: phy_default_get_settings 0x100f64,
 * phy_default_set_adv 0x101530, phy_default_set_adv_sfp 0x101668,
 * phy_default_set_settings 0x101e78, phy_default_set_pause 0x101de0,
 * phy_get_settings 0x102f30, phy_set_settings 0x1032d8,
 * phy_get/set_pauseparam 0x102f80/0x103368, phy_get/set_fecparam
 * 0x102fd8/0x1033c0, phy_get_sfp_settings 0x1028f0,
 * phy_resolve_pause2 0x10078c, phy_call_set_settings 0x1030b8.
 */
#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/export.h>
#include <linux/sched.h>
#include <linux/string.h>
#include <linux/ethtool.h>
#include "phy_helper.h"

/* -------------------------------------------------------------- helpers */

void phy_link_mode_set(u64 *map, unsigned int bit)
{
	map[bit >> 6] |= 1ULL << (bit & 63);
}

bool phy_link_mode_test(const u64 *map, unsigned int bit)
{
	return !!(map[bit >> 6] & (1ULL << (bit & 63)));
}

/*
 * Vendor FUN_00100764: decode the 16-bit MII advertisement register into
 * the legacy ETHTOOL_LINK_MODE 32-bit mask used by the vendor bitmaps.
 */
static u32 phy_mii_adv_to_legacy(u32 adv)
{
	u32 v = (adv >> 5) & 0xf;

	if (adv & 0x400)
		v |= 0x2000;
	if (adv & 0x800)
		v |= 0x4000;
	return v | (((adv >> 14) & 1) << 6);
}

/* Vendor FUN_0010103c is inlined: clear the 0x20-byte status scratch. */
void phy_reset_status_block(struct phy *phy)
{
	phy->sfp_mode.mode = NULL;
	phy->sfp_mode.lane = 0;
	phy->sfp_mode.data0 = 0;
	phy->sfp_mode.data1 = 0;
}

/* Vendor 0x101d4c */
void phy_reset_settings(struct phy_settings_block *b)
{
	b->link = 0;
	b->speed = 0;
	b->duplex = 0;
	b->autoneg = 0;
	b->sfp_flags = 0;
	b->mode_map0 = 0;
	b->mode_map1 = 0;
	b->supported[0] = 0;
	b->supported[1] = 0;
	b->advertising[0] = 0;
	b->advertising[1] = 0;
	b->lp_advertising[0] = 0;
	b->lp_advertising[1] = 0;
}

/* --------------------------------------------------- pause negotiation */

/* Vendor 0x10078c */
void phy_resolve_pause2(struct phy *phy, struct phy_settings_block *b,
			u32 bmsr, u32 bmsr_lp)
{
	int req_tx = phy->requested.pause.tx_pause;
	int tx, mode;
	u32 common, asym;

	if (phy->requested.autoneg == 0) {
		b->pause.tx_pause = req_tx;
		b->pause.reserved = phy->requested.pause.reserved;
		return;
	}

	common = bmsr & bmsr_lp;
	if (!(common & 0x400)) {		/* no symmetric pause */
		if (!(common & 0x800)) {	/* no asymmetric pause */
			tx = 0;
		} else if (!(bmsr & 0x400)) {
			asym = (bmsr_lp >> 10) & 1;
			tx = 0;
			goto resolved;
		} else {
			tx = 1;
		}
		asym = 0;
	} else {
		tx = 1;
		asym = 1;
	}
resolved:
	if (req_tx == 2)
		req_tx = tx;
	b->pause.tx_pause = req_tx;
	mode = phy->requested.pause.reserved;
	if (phy->requested.pause.reserved == 2)
		mode = asym;
	b->pause.reserved = mode;
}
EXPORT_SYMBOL(phy_resolve_pause2);

/* Vendor 0x101de0 */
void phy_default_set_pause(struct phy *phy, struct phy_settings_block *b)
{
	u64 *bm = PHY_BLOCK_MEMBER(b, advertising);

	if (b->autoneg != 1)
		return;

	*bm &= ~0x6000ULL;
	if (b->pause.tx_pause != 0) {
		phy_link_mode_set(bm, 0xd);
		phy_link_mode_set(bm, 0xe);
		if (b->pause.reserved != 0) {
			if (!(*bm & 0x4000))
				phy_link_mode_set(bm, 0xe);
			else
				*bm &= ~0x4000ULL;
		}
		return;
	}
	if (b->pause.reserved != 0) {
		if (*bm & 0x4000)
			*bm &= ~0x4000ULL;
		else
			phy_link_mode_set(bm, 0xe);
	}
}

/* ------------------------------------------------------- default settings */

/* Vendor 0x100f64 */
void phy_default_get_settings(struct phy *phy, void *settings)
{
	struct phy_settings_block *b = settings;
	u16 old_link = b->link;
	u32 bmsr, bmcr, adv, lpa, reg9 = 0, reg10 = 0;
	bool link_up;
	u32 speed = 0;
	u8 duplex = 0;

	bmsr = phy_cl22_rd(phy, MII_BMSR);
	schedule();
	link_up = (bmsr >> 2) & 1;

	if ((old_link != 0) == link_up) {
		if (!(phy->state & PHY_ST_LINK_VALID))
			return;
	} else if (!(phy->state & PHY_ST_LINK_VALID)) {
		goto refresh;
	}
	phy->state &= ~PHY_ST_LINK_VALID;

refresh:
	bmcr = phy_cl22_rd(phy, MII_BMCR);
	schedule();
	adv = phy_cl22_rd(phy, MII_ADVERTISE);
	schedule();
	lpa = phy_cl22_rd(phy, MII_LPA);
	schedule();
	if (phy->mii.supports_gmii) {
		reg9 = phy_cl22_rd(phy, MII_CTRL1000);
		schedule();
		reg10 = phy_cl22_rd(phy, MII_STAT1000);
		schedule();
	}

	if (!(bmcr & BMCR_ANENABLE)) {
		b->autoneg = 0;
		if (!(bmcr & BMCR_SPEED1000))
			speed = (bmcr & BMCR_SPEED100) ? 100 : 10;
		else
			speed = (bmcr & BMCR_SPEED100) ? 100 : 1000;
		duplex = (bmcr >> 8) & 1;
	} else {
		u32 a, l;

		b->autoneg = 1;
		a = phy_mii_adv_to_legacy(adv) | 0x2c0;
		if (phy->mii.supports_gmii)
			a |= (reg9 & 0x300) >> 4;
		l = bmsr & 0x20;
		if (bmsr & 0x20)
			l = phy_mii_adv_to_legacy(lpa) | ((reg10 & 0xc00) >> 6);
		ethtool_convert_legacy_u32_to_link_mode((unsigned long *)b->advertising, a);
		ethtool_convert_legacy_u32_to_link_mode((unsigned long *)b->lp_advertising, l);
		a &= l;
		if (a & 0x30) {
			duplex = (a >> 5) & 1;
			speed = 1000;
		} else if (a & 0xc) {
			duplex = (a >> 3) & 1;
			speed = 100;
		} else {
			duplex = (a >> 1) & 1;
			speed = 10;
		}
	}

	b->speed = speed;
	b->duplex = duplex;
	phy->state = (phy->state & ~PHY_ST_DUPLEX) | duplex;
	b->link = link_up;
	phy_resolve_pause2(phy, b, adv, lpa);
	b->fec.fec = 1;			/* ETHTOOL_FEC_OFF */
}
EXPORT_SYMBOL(phy_default_get_settings);

/*
 * Vendor 0x101530.  The vendor writes the supported mask at phy+0x90
 * (block A +0x38) and the port/address/mdio bytes into the settings view.
 */
void phy_default_set_adv(struct phy *phy, u32 speed, char duplex, char sfp,
			 u32 flags)
{
	u32 legacy = phy->mii.supports_gmii ? 0x2ff : 0x2cf;
	u32 f = flags & 0xff;

	ethtool_convert_legacy_u32_to_link_mode((unsigned long *)phy->settings.supported, legacy);

	if (phy_sfp_of_is_sfp(phy->sfp_of) ||
	    phy_sfp_of_is_qsfp(phy->sfp_of) || (flags & 1)) {
		f = 1;
		phy_link_mode_set(phy->settings.supported, 0x29);
	}
	phy->settings.port = 2;
	phy->settings.transceiver = 0;
	phy->settings.phy_address = phy->mii.phy_id & 0xff;

	if (speed > 2500 && sfp) {
		phy_link_mode_set(phy->settings.supported, 0x2f);
		if (f & 1)
			phy_link_mode_set(phy->settings.supported, 0xf);
	}
	if (sfp && speed > 4999)
		phy_link_mode_set(phy->settings.supported, 0x30);
	if (speed > 9999) {
		phy_link_mode_set(phy->settings.supported, 0xc);
		if (f & 1) {
			phy_link_mode_set(phy->settings.supported, 0x2a);
			phy_link_mode_set(phy->settings.supported, 0x2b);
		}
		if (speed > 24999 && speed != 40000) {
			phy_link_mode_set(phy->settings.supported, 0x1f);
			phy_link_mode_set(phy->settings.supported, 0x21);
		}
	}
	/* Vendor stores duplex + 1 in the ethtool mdio_support byte. */
	phy->settings.mdio_support = duplex + 1;
}
EXPORT_SYMBOL(phy_default_set_adv);

/* Vendor 0x101668 */
void phy_default_set_adv_sfp(struct phy *phy, u64 speed, u64 flags, u32 mode)
{
	u32 sp = (u32)speed;
	u32 m = 0;

	phy_default_set_adv(phy, sp, 0, 1, 0);

	if ((mode == 1 && sp == 50000) || sp > 199999) {
		phy_link_mode_set(phy->settings.supported, 0x35);
		m = 1;
		phy_link_mode_set(phy->settings.supported, 0x36);
		phy_link_mode_set(phy->settings.supported, 0x37);
		phy_link_mode_set(phy->settings.supported, 0x38);
	}
	if (sp > 49999 && mode > 1 && !(flags & 1)) {
		phy_link_mode_set(phy->settings.supported, 0x22);
		phy_link_mode_set(phy->settings.supported, 0x28);
		if (m) {
			phy_link_mode_set(phy->settings.supported, 0x3b);
			phy_link_mode_set(phy->settings.supported, 0x3a);
			phy_link_mode_set(phy->settings.supported, 0x3c);
			phy_link_mode_set(phy->settings.supported, 0x3d);
		}
	}
	if (sp > 39999 && mode > 3 && !(flags & 3)) {
		phy_link_mode_set(phy->settings.supported, 0x18);
		m &= 1;
		phy_link_mode_set(phy->settings.supported, 0x19);
		phy_link_mode_set(phy->settings.supported, 0x1a);
		if (sp < 100000) {
			if (!m)
				return;
		} else {
			phy_link_mode_set(phy->settings.supported, 0x26);
			phy_link_mode_set(phy->settings.supported, 0x25);
			phy_link_mode_set(phy->settings.supported, 0x27);
			if (!m)
				goto check_400g;
		}
		phy_link_mode_set(phy->settings.supported, 0x3f);
		phy_link_mode_set(phy->settings.supported, 0x40);
		phy_link_mode_set(phy->settings.supported, 0x41);
		phy_link_mode_set(phy->settings.supported, 0x42);
	}
check_400g:
	if (sp >= 400000 && mode >= 8 && !(flags & 7)) {
		phy_link_mode_set(phy->settings.supported, 0x46);
		phy_link_mode_set(phy->settings.supported, 0x47);
		phy_link_mode_set(phy->settings.supported, 0x48);
		phy_link_mode_set(phy->settings.supported, 0x49);
	}
}
EXPORT_SYMBOL(phy_default_set_adv_sfp);

/* Vendor 0x101e78 */
void phy_default_set_settings(struct phy *phy, const void *settings)
{
	const struct phy_settings_block *b = settings;
	u64 bm = b->advertising[0];
	u16 v;

	phy_default_set_pause(phy, (struct phy_settings_block *)b);

	if (b->autoneg == 1) {
		v = phy_cl22_rd(phy, MII_ADVERTISE);
		u32 nv = (((bm >> 13) & 1) << 10) | (((bm >> 3) & 1) << 8) |
			 (((bm >> 14) & 1) << 11) | (((bm >> 2) & 1) << 7) |
			 (((bm >> 1) & 1) << 6) | ((bm & 1) << 5) |
			 (v & 0xfffff01f);

		if (v != nv) {
			phy_cl22_wr(phy, MII_ADVERTISE, nv);
			phy->mii.advertising = nv;
		}
		if (phy->mii.supports_gmii) {
			u16 r9 = phy_cl22_rd(phy, MII_CTRL1000);
			u32 n9 = (((bm >> 4) & 1) << 8) |
				 (((bm >> 5) & 1) << 9) | (r9 & 0xfffffcff);

			if (r9 != n9)
				phy_cl22_wr(phy, MII_CTRL1000, n9);
		}
		v = phy_cl22_rd(phy, MII_BMCR);
		v = (v & ~0x4000) | 0x1200;
	} else {
		u16 bmcr = phy_cl22_rd(phy, MII_BMCR);
		u16 nv = bmcr & 0x8ebf;

		if (b->speed == 1000)
			nv |= 0x40;
		else if (b->speed == 100)
			nv |= 0x2000;
		if (b->duplex == 1)
			nv |= 0x100;
		if (bmcr == nv)
			return;
		v = nv;
	}
	phy_cl22_wr(phy, MII_BMCR, v);
}
EXPORT_SYMBOL(phy_default_set_settings);

/* ------------------------------------------------------------- wrappers */

/* Vendor 0x102f30 */
int phy_get_settings(struct phy *phy, struct ethtool_link_ksettings *cmd)
{
	struct phy_settings_block *b = PHY_ACTIVE_BLOCK(phy);

	if (!(phy->state & PHY_ST_SETUP))
		return -EINVAL;
	if ((phy->state & PHY_ST_ENABLED) && b->cmd == 0)
		phy_update_state(phy);
	memcpy(cmd, PHY_BLOCK_MEMBER(b, cmd), PHY_HELPER_SETTINGS_VIEW_SIZE);
	return 0;
}
EXPORT_SYMBOL(phy_get_settings);

/* Vendor 0x1032d8 */
int phy_set_settings(struct phy *phy,
		     const struct ethtool_link_ksettings *cmd)
{
	struct phy_settings_block *req = PHY_REQUESTED_BLOCK(phy);
	struct phy_settings_block old;

	memcpy(&old, req, sizeof(old));
	memcpy(PHY_BLOCK_MEMBER(req, cmd), cmd, PHY_HELPER_SETTINGS_VIEW_SIZE);
	if (memcmp(req, &old, sizeof(old))) {
		u32 cap = phy_get_capabilities(phy);

		if ((cap & 0x100) && phy_sfp_of_is_sfp(phy->sfp_of))
			phy_reinit_lane(phy);
		phy_reset_settings(PHY_ACTIVE_BLOCK(phy));
		phy->state |= PHY_ST_LINK_VALID;
		phy_call_set_settings(phy);
	}
	return 0;
}
EXPORT_SYMBOL(phy_set_settings);

/*
 * 6.18 struct ethtool_pauseparam is {cmd, autoneg, rx_pause, tx_pause};
 * the vendor block keeps the 5.6.3 order {autoneg, rx_pause, tx_pause,
 * reserved}.  Translate field by field and leave the caller's cmd intact
 * (the ethtool core pre-fills it and copies the struct back to user space).
 */
void phy_get_pauseparam(struct phy *phy, struct ethtool_pauseparam *p)
{
	struct phy_settings_block *b = PHY_ACTIVE_BLOCK(phy);

	if (!(phy->state & PHY_ST_SETUP))
		return;
	if ((phy->state & PHY_ST_ENABLED) && b->cmd == 0)
		phy_update_state(phy);
	p->autoneg = b->pause.autoneg;
	p->rx_pause = b->pause.rx_pause;
	p->tx_pause = b->pause.tx_pause;
}
EXPORT_SYMBOL(phy_get_pauseparam);

int phy_set_pauseparam(struct phy *phy, const struct ethtool_pauseparam *p)
{
	struct phy_settings_block *req = PHY_REQUESTED_BLOCK(phy);
	struct phy_settings_block old;

	memcpy(&old, req, sizeof(old));
	req->pause.autoneg = p->autoneg;
	req->pause.rx_pause = p->rx_pause;
	req->pause.tx_pause = p->tx_pause;
	req->pause.reserved = 0;
	if (memcmp(req, &old, sizeof(old)))
		phy_call_set_settings(phy);
	return 0;
}
EXPORT_SYMBOL(phy_set_pauseparam);

/* 6.18 struct ethtool_fecparam is {cmd, active_fec, fec, reserved}. */
void phy_get_fecparam(struct phy *phy, struct ethtool_fecparam *f)
{
	struct phy_settings_block *b = PHY_ACTIVE_BLOCK(phy);

	if (!(phy->state & PHY_ST_SETUP))
		return;
	if ((phy->state & PHY_ST_ENABLED) && b->cmd == 0)
		phy_update_state(phy);
	f->active_fec = b->fec.active_fec;
	f->fec = b->fec.fec;
}
EXPORT_SYMBOL(phy_get_fecparam);

int phy_set_fecparam(struct phy *phy, const struct ethtool_fecparam *f)
{
	struct phy_settings_block *req = PHY_REQUESTED_BLOCK(phy);
	struct phy_settings_block old;

	memcpy(&old, req, sizeof(old));
	req->fec.cmd = f->cmd;
	req->fec.fec = f->fec;
	req->fec.active_fec = f->active_fec;
	req->fec.reserved = f->reserved;
	if (memcmp(req, &old, sizeof(old)))
		phy_call_set_settings(phy);
	return 0;
}
EXPORT_SYMBOL(phy_set_fecparam);

/* Vendor FUN_00101854: apply the requested block with mode word bit1 set. */
void phy_force_requested_settings(struct phy *phy)
{
	struct phy_settings_block b;
	const struct phy_ops *ops;

	memcpy(&b, PHY_REQUESTED_BLOCK(phy), sizeof(b));
	b.reserved_20 = (b.reserved_20 & ~3U) | 2U;
	for (ops = phy->ops; ops; ops = ops->base) {
		if (ops->set_settings) {
			ops->set_settings(phy, &b);
			break;
		}
	}
}

/* Vendor FUN_00101d74: reset one lane and re-apply or disable it. */
void phy_reinit_lane(struct phy *phy)
{
	const struct phy_ops *ops;

	if (!(phy->state & PHY_ST_ENABLED))
		return;
	phy_reset_settings(PHY_ACTIVE_BLOCK(phy));
	phy_reset_status_block(phy);
	if (phy_get_capabilities(phy) & 0x100) {
		phy_force_requested_settings(phy);
		return;
	}
	for (ops = phy->ops; ops; ops = ops->base) {
		if (ops->disable) {
			ops->disable(phy);
			break;
		}
	}
}

/*
 * Vendor 0x1030b8.  For SFP cages the vendor re-derives link modes and
 * (when the private netdev capability bit 8 is set) forces the mode word
 * at block+0x20 to 1 before the backend set_settings callback.
 */
void phy_call_set_settings(struct phy *phy)
{
	struct phy_settings_block b;
	const struct phy_ops *ops;

	if (!(phy->state & PHY_ST_ENABLED))
		return;

	memcpy(&b, PHY_REQUESTED_BLOCK(phy), sizeof(b));

	if (!(phy->state & PHY_ST_SFP)) {
		for (ops = phy->ops; ops; ops = ops->base) {
			if (ops->set_settings) {
				ops->set_settings(phy, &b);
				return;
			}
		}
		return;
	}

	phy_reset_status_block(phy);
	if (phy_get_capabilities(phy) & 0x100) {
		b.reserved_20 = (b.reserved_20 & ~3U) | 1U;
		for (ops = phy->ops; ops; ops = ops->base) {
			if (ops->set_settings) {
				ops->set_settings(phy, &b);
				break;
			}
		}
	}
	phy_update_link_modes(phy, PHY_ACTIVE_BLOCK(phy));
}

/*
 * Vendor 0x101d18.  The vendor calls dev->ethtool_ops->get_drvinfo() and
 * reads a private u32 out of the drvinfo buffer (net_device+0x1f8 in the
 * 5.6.3 kernel).  There is no equivalent 6.18 contract: the field is not
 * part of struct ethtool_drvinfo and the buffer index does not match any
 * mainline member.  Return "no capabilities" so the optional capability-
 * gated paths take the default branch.  ADAPTED (documented in NOTES_P1).
 */
u32 phy_get_capabilities(struct phy *phy)
{
	return 0;
}

/* Vendor 0x1028f0: build the SFP-derived settings view. */
void phy_get_sfp_settings(struct phy *phy, struct phy_settings_block *b,
			  struct phy_sfp *sfp)
{
	u32 s[8];
	u32 lane = 0, flags;

	if (phy_sfp_of_is_qsfp(phy->sfp_of) && phy->group) {
		u16 i;

		for (i = 0; i < phy->group->lanes; i++) {
			if (phy->group->ports[i] == phy) {
				lane = i;
				break;
			}
		}
	}

	phy_sfp_get_state(sfp, s);
	b->link = 0;
	b->mode_map0 = 0;
	b->mode_map1 = 0;

	flags = ((s[0] >> 8) & 0x40) | ((s[0] & 0x1000) >> 7) |
		((((s[0] >> 11) & 1) ^ 1) << 4) | (s[0] & 1) |
		((s[0] >> 8) & 0x80);
	b->sfp_flags = flags;

	if (s[0] & 0x800) {		/* module present */
		u32 v = s[lane];

		b->sfp_flags = (v & 4) | flags | ((v & 8) >> 2);
		phy_sfp_get_supported(sfp, PHY_BLOCK_MEMBER(b, mode_map0));
		b->autoneg = 1;
		if (phy->requested.autoneg == 0) {
			b->autoneg = 0;
			b->speed = phy->requested.speed;
			b->duplex = phy->requested.duplex;
			b->pause.tx_pause = phy->requested.pause.tx_pause;
			b->pause.reserved = phy->requested.pause.reserved;
		}
	}
}

/* ------------------------------------------------------------- exports */

/* The .data table is filled in phy_core.c's default-ops definition. */
