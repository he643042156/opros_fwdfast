// SPDX-License-Identifier: GPL-2.0
/*
 * alder_miami.c - MikroTik alder_eth Miami (IPQ5332) link/SFP handlers.
 *
 * Vendor: RouterOS 7.26beta7 arm64 alder_eth.ko (Linux 5.6.3)
 * Target: Linux 6.18.60, board XG-040G-MD (IPQ9574 / Alder)
 *
 * Miami is the ipq5332 variant (g_board_info & ALDER_BOARD_IPQ5332,
 * vendor bit 29).  WP7 wires these functions when it initialises a data
 * plane:
 *   - data-plane node compatible "sfp": miami_sfp_setup(mac, node) stores
 *     the phy_helper sfp_of object in master_phy.sfp_of, installs the Miami
 *     SFP ops and sets PHY_ST_SFP (0x80);
 *   - otherwise master_phy.link_changed = miami_link_changed() (vendor
 *     nss_data_plane_init; skipped when the node has a "has-sfp" property).
 *
 * The vendor miami_link()/miami_link_changed() operate on a struct
 * switch_phy and read mac+0x5340 (base port id, WP6 layout) through
 * phy->mii.dev; the 6.18 port uses netdev_priv() instead of the vendor's
 * dev+0x880 spelling.
 */
#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/io.h>
#include <linux/delay.h>
#include <linux/netdevice.h>
#include <linux/of.h>
#include <linux/string.h>

#include "alder_eth.h"
#include "alder_ppe.h"
#include "alder_phy.h"
#include "alder_switch.h"
#include "alder_uniphy.h"
#include "alder_wp5.h"
#include "switch.h"

/* 0x111e40 */
static int miami_sfp_init(struct switch_phy *phy)
{
	(void)phy;
	pr_info("MIAMI: sfp_init\n");
	return 0;
}

/* 0x111e30 */
static int miami_sfp_disable(struct switch_phy *phy)
{
	(void)phy;
	pr_info("MIAMI: sfp_disable\n");
	return 0;
}

/*
 * 0x111e50.  Miami link update.  @phy->mii.dev is the port net_device;
 * mac = netdev_priv(dev) and mac+0x5340 holds the zero-based base port id.
 * The function reprograms the per-port MAC/uniphy path and refreshes the
 * per-port stat-group selection.
 */
void miami_link(struct switch_phy *phy, int link, int speed, int duplex,
		int force)
{
	struct net_device *dev = phy->mii.dev;
	struct switch_mac *mac;
	struct alder_port_info *pi;
	struct alder_phy_settings_block *sb;
	u32 base, port, uniphy, uniphy2, modeclass;

	if (!dev)
		return;

	mac = netdev_priv(dev);
	base = *(u32 *)((u8 *)mac + 0x5340);
	port = base + 1;
	uniphy = port_id_to_uniphy_index(port);

	pr_info("LINK_CHANGED PORT(%d) LINK(%d)\n", (int)port, link);

	qca_gcc_uniphy_port_clock_set(uniphy, port, 0);
	port_bridge_txmac_set(port, 0);
	msleep(10);
	port_mac_tx_status_set(port, 0);
	port_mac_rx_status_set(port, 0);

	if (link == 0)
		return;

	base = *(u32 *)((u8 *)mac + 0x5340);
	port = base + 1;
	uniphy2 = port_id_to_uniphy_index(port);

	port_mac_rxfc_status_set(port, 0);
	port_mac_txfc_status_set(port, 0);

	if (speed == 10000) {
		modeclass = 2;
		uniphy_mac_mode_set(uniphy2, 0xe);
	} else if (speed == 2500) {
		modeclass = 2;
		uniphy_mac_mode_set(uniphy2, 0xc);
	} else {
		uniphy_mac_mode_set(uniphy2, 8);
		modeclass = (speed > 100) ? 2 : 1;
	}

	pi = alder_glb_port(port);
	if (pi)
		pi->state = (u8)modeclass;

	uniphy_mac_mode_init(uniphy2);
	port_mac_speed_set(port, (u32)speed);
	port_mac_duplex_set(port, duplex);
	gcc_port_speed_clock_set(port, (u32)speed);
	ssdk_port_mac_clock_reset(port);

	if (modeclass == 2)
		adpt_hppe_port_xgmac_reconfig(port);
	else
		adpt_hppe_port_gmac_reconfig(port);

	sb = ALDER_PHY_ACTIVE_BLOCK((struct phy *)(void *)phy);
	port_mac_txfc_status_set(port, sb->pause.reserved);
	port_mac_rxfc_status_set(port, sb->pause.tx_pause);

	_adpt_appe_port_mux_mac_set(port, modeclass);

	if (force)
		uniphy_speed_force_mode_set(uniphy, 1);

	qca_gcc_uniphy_port_clock_set(uniphy, port, 1);
	uniphy_port_adapter_reset((int)port);
	port_mac_tx_status_set(port, 1);
	port_mac_rx_status_set(port, 1);
	port_bridge_txmac_set(port, 1);

	ppe_reset_stats_items((u8 *)mac + 0x35c8, pi ? pi->state : 0, 1);
}

/* 0x112144 */
void miami_link_changed(struct switch_phy *phy)
{
	struct alder_phy_settings_block *sb;
	u32 speed;
	u16 link;
	u8 duplex;

	if (phy->ops == &phy_en8811_ops) {
		pr_info("EN8811 speed mode\n");
		link = *(const u16 *)((const u8 *)phy + 0x58);
		speed = 2500;
		duplex = 1;
	} else {
		sb = ALDER_PHY_ACTIVE_BLOCK((struct phy *)(void *)phy);
		link = sb->link;
		speed = sb->speed;
		duplex = sb->duplex;
	}

	miami_link(phy, link, (int)speed, duplex, 0);
}

/* 0x112098 */
static int miami_sfp_get_settings(struct switch_phy *phy,
				  struct ethtool_link_ksettings *cmd)
{
	struct alder_phy_settings_block *b = (struct alder_phy_settings_block *)(void *)cmd;
	struct net_device *dev = phy->mii.dev;
	struct switch_mac *mac;
	struct {
		u32 speed;
		u8 duplex;
		u8 pad[3];
	} st = { };
	u32 uniphy, link;

	if (!dev)
		return 0;

	mac = netdev_priv(dev);
	uniphy = port_id_to_uniphy_index(*(u32 *)((u8 *)mac + 0x5340) + 1);
	link = uniphy_sgmii_link_status(uniphy, &st.speed) & 0xffff;
	b->link = (u16)link;

	if (link) {
		if (b->autoneg == 0) {
			b->speed = *(u32 *)((u8 *)phy + 0xec);
			b->duplex = *(u8 *)((u8 *)phy + 0xf0);
		} else {
			b->speed = st.speed;
			b->duplex = st.duplex;
		}
	}

	if (*(u16 *)((u8 *)phy + 0x58) != link)
		miami_link(phy, (int)link, (int)b->speed, b->duplex, 1);

	return 0;
}

/* 0x112130 */
static int miami_sfp_set_settings(struct switch_phy *phy,
				  const struct ethtool_link_ksettings *cmd)
{
	(void)cmd;

	miami_link(phy, 1, *(const u32 *)((const u8 *)phy + 0xec),
		   *(const u8 *)((const u8 *)phy + 0xf0), 1);
	return 0;
}

/* Vendor .data+0x24f0, 0x50 bytes (slots init/disable/set/get only). */
static struct switch_phy_ops alder_miami_sfp_ops = {
	.init		= miami_sfp_init,
	.disable	= miami_sfp_disable,
	.set_settings	= miami_sfp_set_settings,
	.get_settings	= miami_sfp_get_settings,
};

/* 0x1121a0 */
void miami_sfp_setup(struct switch_mac *mac, struct device_node *node)
{
	struct sfp_of *sfp;

	/*
	 * ADAPTED: the vendor passes the data-plane node to sfp_of_init();
	 * the ported phy_helper exposes sfp_of_init(void) (sfp_of_get(NULL),
	 * whole-tree search).  Both return NULL on failure.
	 */
	(void)node;
	sfp = sfp_of_init();

	/* mac+0x5238 = master_phy+0x2c0 = struct phy->sfp_of (WP6 layout). */
	*(struct sfp_of **)((u8 *)mac + 0x5238) = sfp;
	mac->master_phy.ops = &alder_miami_sfp_ops;
	mac->master_phy.state |= ALDER_PHY_ST_SFP;
}
