// SPDX-License-Identifier: GPL-2.0
/*
 * phy_eeprom.c - SFP/PHY EEPROM cache and ethtool eeprom entry points.
 *
 * Vendor addresses: phy_read_eeprom 0x1018ac, phy_write_eeprom 0x1012e4,
 * phy_write_eeprom_from_ethtool 0x101350, phy_read_eeprom_from_ethtool
 * 0x101b38.
 *
 * The 256-byte cache at phy+0x194 holds the SFP A0 page; the A2 diagnostic
 * page is read into the same buffer at +0x80.  A0 checksums live at cache
 * offsets 0x3f/0x5f, A2 checksums at 0xbf/0xdf.  The cache timestamp at
 * phy+0x298 is shared by the lane group (lane 0 owns it).
 */
#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/export.h>
#include <linux/string.h>
#include <linux/jiffies.h>
#include <linux/ethtool.h>
#include "phy_helper.h"

#define PHY_EEPROM_SIZE		0x100
#define PHY_EEPROM_A0_CC_BASE	0x3f
#define PHY_EEPROM_A0_CC_EXT	0x5f
#define PHY_EEPROM_A2_CC_BASE	0xbf
#define PHY_EEPROM_A2_CC_EXT	0xdf
#define PHY_EEPROM_REFRESH	100	/* jiffies */

static const struct phy_ops *phy_first_eeprom_op(struct phy *phy, bool write)
{
	const struct phy_ops *ops;

	for (ops = phy->ops; ops; ops = ops->base) {
		if (write ? ops->write_eeprom : ops->read_eeprom)
			return ops;
	}
	return NULL;
}

/*
 * Validate the vendor page checksums.  The vendor seeds uVar11 with the
 * "SFP present" state bit and only overwrites it when the first checksum
 * matches, so a failed first checksum leaves bit5 set for SFP ports.
 */
static bool phy_eeprom_checksum(struct phy *phy)
{
	bool ok = !!(phy->state & PHY_ST_SFP);
	u8 sum = 0;
	int i;

	if (!(phy->state & PHY_ST_EEPROM_A2)) {
		for (i = 0; i < PHY_EEPROM_A0_CC_BASE; i++)
			sum += phy->eeprom[i];
		if (phy->eeprom[PHY_EEPROM_A0_CC_BASE] != sum)
			return ok;
		sum = 0;
		for (i = PHY_EEPROM_A0_CC_BASE + 1;
		     i < PHY_EEPROM_A0_CC_EXT; i++)
			sum += phy->eeprom[i];
		ok = (phy->eeprom[PHY_EEPROM_A0_CC_EXT] == sum);
	} else {
		for (i = 0x80; i < PHY_EEPROM_A2_CC_BASE; i++)
			sum += phy->eeprom[i];
		if (phy->eeprom[PHY_EEPROM_A2_CC_BASE] != sum)
			return ok;
		sum = 0;
		for (i = PHY_EEPROM_A2_CC_BASE + 1;
		     i < PHY_EEPROM_A2_CC_EXT; i++)
			sum += phy->eeprom[i];
		ok = (phy->eeprom[PHY_EEPROM_A2_CC_EXT] == sum);
	}
	return ok;
}

/* Vendor 0x1018ac */
int phy_read_eeprom(struct phy *phy, void *data, struct ethtool_eeprom *ee)
{
	const struct phy_ops *ops;
	struct phy *lane0;
	u32 off, len;

	if (!(phy->state & PHY_ST_ENABLED)) {
		if (data)
			memset(data, 0, PHY_EEPROM_SIZE);
		return 0;
	}

	if (ee) {
		off = ee->offset;
		len = ee->len;
		if (off < PHY_EEPROM_SIZE && (len - 1 < 0xff) &&
		    off + len < PHY_EEPROM_SIZE + 1) {
			if (phy->state & PHY_ST_SFP) {
				phy_sfp_read_eeprom(phy_lane_sfp(phy), data,
						    off, len);
				return 0;
			}
			memset(phy->eeprom + off, 0, len);
			ops = phy_first_eeprom_op(phy, false);
			if (ops)
				ops->read_eeprom(phy, phy->eeprom, off, len);
			if (data)
				memcpy(data, phy->eeprom + off, len);
			return 0;
		}
	}

	lane0 = phy_lane0(phy);
	if (lane0->eeprom_stamp == 0 ||
	    time_after(jiffies, lane0->eeprom_stamp + PHY_EEPROM_REFRESH)) {
		if (phy->state & PHY_ST_SFP) {
			phy_sfp_read_eeprom(phy_lane_sfp(phy), data, 0,
					    PHY_EEPROM_SIZE);
			lane0->eeprom_stamp = jiffies;
			return 0;
		}

		memset(phy->eeprom, 0, PHY_EEPROM_SIZE);
		ops = phy_first_eeprom_op(phy, false);
		if (ops)
			ops->read_eeprom(phy, phy->eeprom, 0,
					 PHY_EEPROM_SIZE);

		phy->state = (phy->state & ~PHY_ST_EEPROM_OK) |
			     (phy_eeprom_checksum(phy) ? PHY_ST_EEPROM_OK : 0);
		lane0->eeprom_stamp = jiffies;
	}

	if (!data)
		return 0;
	if (!(phy->state & PHY_ST_SFP))
		memcpy(data, phy->eeprom, PHY_EEPROM_SIZE);
	else
		memcpy(data, phy_sfp_get_eeprom(phy_lane_sfp(phy)),
		       PHY_EEPROM_SIZE);
	return 0;
}
EXPORT_SYMBOL(phy_read_eeprom);

/* Vendor 0x1012e4.  The vendor dereferences ee unconditionally. */
int phy_write_eeprom(struct phy *phy, void *data, struct ethtool_eeprom *ee)
{
	const struct phy_ops *ops;

	if (!(phy->state & PHY_ST_ENABLED))
		return -EINVAL;
	if (!ee)
		return -EINVAL;

	if (!(phy->state & PHY_ST_SFP)) {
		ops = phy_first_eeprom_op(phy, true);
		if (ops)
			ops->write_eeprom(phy, data, ee->offset, ee->len);
	} else {
		phy_sfp_write_eeprom(phy_lane_sfp(phy), data, ee->offset,
				     ee->len);
	}
	return 0;
}
EXPORT_SYMBOL(phy_write_eeprom);

/* Vendor 0x101350 */
int phy_write_eeprom_from_ethtool(struct phy *phy, void *data,
				  struct ethtool_eeprom *ee)
{
	const struct phy_ops *ops;

	if (!ee || ee->offset < PHY_EEPROM_SIZE || !data)
		return phy_write_eeprom(phy, data, ee);

	if (phy->state & PHY_ST_SFP)
		return phy_sfp_eeprom_write_direct(phy_lane_sfp(phy), data,
						   ee->offset, ee->len);

	ops = phy_first_eeprom_op(phy, true);
	if (ops)
		ops->write_eeprom(phy, data, ee->offset, ee->len);
	return 0;
}
EXPORT_SYMBOL(phy_write_eeprom_from_ethtool);

/* Vendor 0x101b38 */
int phy_read_eeprom_from_ethtool(struct phy *phy, void *data,
				 struct ethtool_eeprom *ee)
{
	const struct phy_ops *ops;

	if (!ee || ee->offset < PHY_EEPROM_SIZE || !data)
		return phy_read_eeprom(phy, data, ee);

	if (phy->state & PHY_ST_SFP)
		return phy_sfp_eeprom_read_direct(phy_lane_sfp(phy), data,
						  ee->offset, ee->len);

	ops = phy_first_eeprom_op(phy, false);
	if (ops)
		ops->read_eeprom(phy, data, ee->offset, ee->len);
	return 0;
}
EXPORT_SYMBOL(phy_read_eeprom_from_ethtool);
