// SPDX-License-Identifier: GPL-2.0
/*
 * phy_hwmon.c - hwmon temperature attributes for the Marvell 88X PHYs.
 *
 * Vendor addresses: hwmon_show_temp_label 0x106ba4,
 * hwmon_show_temp_x36x0 0x106bc8, hwmon_show_temp_e21x0_x35x0 0x106c40,
 * hwmon_show_temp_x33x0 0x106ca0.
 *
 * P4 registers the hwmon device (phy_mv_88x3310_init); these callbacks only
 * read the PHY through the clause-45 helpers.  The vendor reads the parent
 * phy from dev+0x78; on 6.18 the hwmon device is registered with the phy as
 * drvdata, so dev_get_drvdata() is the equivalent.
 */
#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/device.h>
#include <linux/rtnetlink.h>
#include "phy_helper.h"

static struct phy *hwmon_phy(struct device *dev)
{
	return dev_get_drvdata(dev);
}

ssize_t hwmon_show_temp_label(struct device *dev,
			      struct device_attribute *attr, char *buf)
{
	strcpy(buf, "phy\n");
	return 4;
}

/* Vendor 0x106bc8: 88X36x0 internal temperature, signed 12-bit. */
ssize_t hwmon_show_temp_x36x0(struct device *dev,
			      struct device_attribute *attr, char *buf)
{
	struct phy *phy = hwmon_phy(dev);
	u32 v;
	s32 raw, milli;

	rtnl_lock();
	v = phy_cl45_rd(phy, 3, 0xdb0c);
	rtnl_unlock();

	if (v & 0x800)
		raw = (s32)(v | 0xfffff000);
	else
		raw = v & 0xfff;
	milli = (raw * 0x389 + 0x111ed0) / 10;
	return sprintf(buf, "%d\n", milli);
}

/* Vendor 0x106c40: 88X21x0 / 88X35x0 temperature. */
ssize_t hwmon_show_temp_e21x0_x35x0(struct device *dev,
				    struct device_attribute *attr, char *buf)
{
	struct phy *phy = hwmon_phy(dev);
	u32 v;

	rtnl_lock();
	v = phy_cl45_rd(phy, 3, 0x8042);
	rtnl_unlock();

	return sprintf(buf, "%d\n", (int)(((v & 0xff) - 0x4b) * 1000));
}

/* Vendor 0x106ca0: 88X33x0 temperature. */
ssize_t hwmon_show_temp_x33x0(struct device *dev,
			      struct device_attribute *attr, char *buf)
{
	struct phy *phy = hwmon_phy(dev);
	u32 v;

	rtnl_lock();
	v = phy_cl45_rd(phy, 0x1f, 0xf08a);
	rtnl_unlock();

	return sprintf(buf, "%d\n", (int)(((v & 0xff) - 0x4b) * 1000));
}
