// SPDX-License-Identifier: GPL-2.0
/*
 * alder_dp.c - MikroTik alder_eth data-plane netdev, open/close, ethtool.
 *
 * Vendor: RouterOS 7.26beta7 arm64 alder_eth.ko (Linux 5.6.3)
 * Target: Linux 6.18.60, board XG-040G-MD (IPQ9574 / Alder)
 *
 * Recovered functions (Ghidra image base 0x100000, .text at 0x100390):
 *	0x1043f8 nss_data_plane_init
 *	0x104180 nss_dp_close
 *	0x104230 nss_dp_open
 *	0x104030 alder_nss_dp_ethtool_stats
 *	0x104070 alder_nss_dp_self_test
 *	0x1040d8 alder_nss_dp_get_drvinfo
 *	0x1102a8 ppe_update_stats
 *	0x110330 ppe_update_stats_switch_alder_ppe
 *	0x110420 ppe_reset_stats_items
 * folded: 0x104208/0x104310 (open/close bodies), 0x103f70 (constant 0),
 *	0x103f84 (per-CPU base), 0x103f8c (open/close state check).
 *
 * 6.18 substitutions are called out in NOTES_WP7.md.  The two load-bearing
 * ones here:
 *  - net_device fields are addressed by name (the vendor net_device layout
 *    was heavily patched: e.g. l2mtu at dev+0x22c and its per-CPU stats
 *    pointer at dev+0x720 do not exist at those offsets in 6.18);
 *  - the data-plane device requests NETDEV_PCPU_STAT_TSTATS so that
 *    register_netdevice() allocates dev->tstats, which the TX/RX movers
 *    update through dev_sw_netstats_{tx,rx}_add().
 */
#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/types.h>
#include <linux/slab.h>
#include <linux/io.h>
#include <linux/delay.h>
#include <linux/dma-mapping.h>
#include <linux/netdevice.h>
#include <linux/etherdevice.h>
#include <linux/ethtool.h>
#include <linux/of.h>
#include <linux/of_net.h>
#include <linux/rtnetlink.h>
#include <linux/jiffies.h>
#include <linux/string.h>

#include "alder_eth.h"
#include "alder_edma.h"
#include "alder_ppe.h"
#include "alder_phy.h"
#include "alder_wp5.h"
#include "alder_wp7.h"
#include "fwdfast.h"
#include "switch.h"

/* WP4/WP5 symbols not pulled in by alder_wp5.h. */
void ppe_sw_tx_timeout(struct net_device *dev, u32 txqueue);
void ppe_phy_link_changed(struct switch_phy *phy);

/* phy_helper ABI subset (phy_helper.h cannot coexist with switch.h). */
struct phy_ops;
extern struct switch_phy_ops phy_default_ops;
const struct phy_ops *phy_get_ops_from_dt(struct device_node *np);
struct alder_mdio_xfer;
void alder_mdio_bulk(void *ctx, struct alder_mdio_xfer *xfer);

/* Raw switch_mac tail fields shared with WP5/WP6 (see NOTES_WP5/WP6). */
#define ALDER_MAC_BASE_PORT_ID		0x5340	/* u32, zero-based */
#define ALDER_MAC_PDEV			0x5348	/* struct platform_device * */
#define ALDER_MAC_STATS_STAMP		0x5350	/* unsigned long, jiffies */
#define ALDER_MAC_UP_FLAGS		0x5360	/* bit2 up, bit3 closed,
						 * bit4 l2mtu configured
						 */
#define ALDER_MAC_SFP_OF		0x5238	/* struct sfp_of * */

/* switch_port 0x3f0-byte MIB region used by the stat helpers. */
#define ALDER_PORT_STATS		0x318

/* Vendor STATS_UPDATE_INTERVAL: 0x5a jiffies (vendor HZ=100). */
#define ALDER_STATS_INTERVAL		90

static unsigned int alder_dp_switch_index;
static unsigned long alder_ppe_stats_stamp;

/* --------------------------------------------------------------------- */
/* MDIO adapters for the master mac->mii                                 */

static int alder_dp_mdio_read(struct net_device *dev, int phy_id, int loc)
{
	(void)dev;
	return (int)alder_mdio_read(0, (u32)phy_id, (u32)loc);
}

static void alder_dp_mdio_write(struct net_device *dev, int phy_id, int loc,
				int val)
{
	(void)dev;
	alder_mdio_write(0, (u32)phy_id, (u32)loc, (u32)val);
}

/* --------------------------------------------------------------------- */
/* PPE statistics (vendor ethtool_stats cluster)                         */

/*
 * ppe_reset_stats_items - vendor 0x110420.
 *
 * Clear the two-word validity bitmap that starts the 0x3f0-byte stat block
 * and set one bit per present item.  Group 1 is the 44-entry GMAC table
 * (eth_stat_items_alder_gmac), group 2 the 29-entry VSI table
 * (alder_vsi_stat_items).  @force marks the four fast-path counters valid.
 */
void ppe_reset_stats_items(void *stats, int group, int force)
{
	u64 *bits = stats;
	u32 i;

	if (!stats)
		return;

	bits[0] = 0;
	bits[1] = 0;

	if (group == 1) {
		for (i = 0; eth_stat_items_alder_gmac[i].str_idx != -1; i++) {
			s16 idx = eth_stat_items_alder_gmac[i].stat_idx;

			if (idx >= 0 && idx < 128)
				bits[idx >> 6] |= 1ULL << (idx & 63);
		}
	} else if (group == 2) {
		for (i = 0; i < 29; i++) {
			s16 idx = alder_vsi_stat_items[i].idx;

			if (idx >= 0 && idx < 128)
				bits[idx >> 6] |= 1ULL << (idx & 63);
		}
	}

	if (force) {
		bits[0] |= 0xe000000000000000ULL;
		bits[1] |= 1ULL;
	}
}

/*
 * ppe_update_stats_switch_alder_ppe - vendor 0x110330.
 *
 * Refresh the per-port GMAC/VSI MIB blocks (switch_port+0x318) for every
 * populated port of an alder switch, at most every 90 jiffies.  The stat
 * group selector comes from glb.port[port_id - 1].state (1 = GMAC,
 * 2 = VSI).
 */
void ppe_update_stats_switch_alder_ppe(struct switch_mac *mac)
{
	u32 i;

	if (!mac)
		return;

	if (alder_ppe_stats_stamp &&
	    time_before(jiffies, alder_ppe_stats_stamp + ALDER_STATS_INTERVAL))
		return;
	alder_ppe_stats_stamp = jiffies;

	for (i = 0; i < ipq->port_num; i++) {
		struct switch_port *p = mac->ports_by_id[i + 1];
		u8 state;

		if (!p)
			continue;
		state = glb.port[i].state;

		if (state == 1)
			FUN_001101d8(i, (u8 *)p + ALDER_PORT_STATS);
		else if (state == 2)
			FUN_00110118(i, (u8 *)p + ALDER_PORT_STATS);
	}
}

/*
 * ppe_update_stats - vendor 0x1102a8.
 *
 * Refresh the MAC-level stat_region block that the ethtool callback exposes
 * (mac+0x2d48), throttled per mac.  Only the alder PPE variant has MIBs.
 */
static void ppe_update_stats(struct switch_mac *mac)
{
	unsigned long *stamp;
	u32 base;
	u8 state;

	if (!mac || mac->variant != 0x29)
		return;

	stamp = (unsigned long *)((u8 *)mac + ALDER_MAC_STATS_STAMP);
	if (*stamp && !time_after(jiffies, *stamp + ALDER_STATS_INTERVAL))
		return;
	*stamp = jiffies;

	base = *(u32 *)((u8 *)mac + ALDER_MAC_BASE_PORT_ID);
	if (base >= ARRAY_SIZE(glb.port))
		return;
	state = glb.port[base].state;

	if (state == 1)
		FUN_001101d8(base, mac->stat_region);
	else if (state == 2)
		FUN_00110118(base, mac->stat_region);
}

/* --------------------------------------------------------------------- */
/* ethtool callbacks                                                      */

/*
 * 0x104030.  fast_path_get_eth_stats() fills the vendor counters at
 * offsets 0x1f8..0x210 of the first stat block, then the PPE MIB refresh
 * runs and switch.ko copies all region/value blocks to the user buffer.
 */
static void alder_nss_dp_ethtool_stats(struct net_device *dev,
				       struct ethtool_stats *stats, u64 *data)
{
	struct switch_mac *mac = netdev_priv(dev);

	fast_path_get_eth_stats(dev, mac->stat_region);
	ppe_update_stats(mac);
	switch_get_ethtool_stats(dev, stats, data);
}

/* 0x104070 */
static void alder_nss_dp_self_test(struct net_device *dev,
				   struct ethtool_test *test, u64 *data)
{
	struct switch_mac *mac = netdev_priv(dev);

	if (!mac->type)
		return;
	switch_self_test(mac, test, data);
}

/* 0x1040d8.  The three reserved2 words are vendor ABI, preserve them. */
static void alder_nss_dp_get_drvinfo(struct net_device *dev,
				     struct ethtool_drvinfo *info)
{
	struct switch_mac *mac = netdev_priv(dev);
	struct sfp_of *sfp = *(struct sfp_of **)((u8 *)mac +
						 ALDER_MAC_SFP_OF);
	u32 sfp_flags = 0;
	u32 magic = 0xafaf4554;
	u32 l2mtu = mac->l2mtu_limit;

	strscpy(info->driver, "alder_eth", sizeof(info->driver));
	strscpy(info->version, "1.0", sizeof(info->version));
	snprintf(info->bus_info, sizeof(info->bus_info), "alder_eth_mac%d",
		 *(int *)((u8 *)mac + ALDER_MAC_BASE_PORT_ID));

	if (sfp && *(const u32 *)(const void *)sfp <= 2)
		sfp_flags = sfp_get_drvinfo((struct phy *)(void *)sfp) | 0x41;

	memcpy(&info->reserved2[0], &magic, sizeof(magic));
	memcpy(&info->reserved2[4], &sfp_flags, sizeof(sfp_flags));
	memcpy(&info->reserved2[8], &l2mtu, sizeof(l2mtu));
}

/*
 * 6.18's pause slots are (void getter, non-const setter) while switch.ko's
 * exports are (int getter, const setter); adapt both.
 */
static void alder_nss_dp_get_pauseparam(struct net_device *dev,
					struct ethtool_pauseparam *p)
{
	(void)switch_get_pauseparam(dev, p);
}

static int alder_nss_dp_set_pauseparam(struct net_device *dev,
				       struct ethtool_pauseparam *p)
{
	return switch_set_pauseparam(dev, p);
}

static const struct ethtool_ops alder_nss_dp_ethtool_ops = {
	.get_drvinfo		= alder_nss_dp_get_drvinfo,
	.get_link		= ethtool_op_get_link,
	.get_eeprom_len		= switch_get_eeprom_len,
	.get_eeprom		= switch_get_eeprom,
	.set_eeprom		= switch_set_eeprom,
	.get_pauseparam		= alder_nss_dp_get_pauseparam,
	.set_pauseparam		= alder_nss_dp_set_pauseparam,
	.self_test		= alder_nss_dp_self_test,
	.get_strings		= switch_get_strings,
	.get_ethtool_stats	= alder_nss_dp_ethtool_stats,
	.get_sset_count		= switch_get_sset_count,
	.get_link_ksettings	= switch_get_settings,
	.set_link_ksettings	= switch_set_settings,
};

/* --------------------------------------------------------------------- */
/* ndo open/stop                                                          */

/*
 * The vendor's nss_dp_open_close_check (0x103f8c): bit2 of mac+0x5360 is
 * the "netdev up" latch; both operations reject a mismatched state.
 */
static struct switch_mac *alder_dp_up_check(struct net_device *dev, int up)
{
	struct switch_mac *mac;
	u8 fl;

	if (!dev)
		return NULL;
	mac = netdev_priv(dev);
	if (!mac)
		return NULL;

	fl = *(u8 *)((u8 *)mac + ALDER_MAC_UP_FLAGS);
	if (((fl >> 2) & 1) != (u8)up)
		return mac;

	alder_pr_err("%s:error: %s: interface already %s", __func__,
		     dev->name, up ? "open" : "close");
	return NULL;
}

/* 0x104230 */
static int nss_dp_open(struct net_device *dev)
{
	struct switch_mac *mac = alder_dp_up_check(dev, 1);
	struct netdev_queue *txq;
	u8 *fl;
	int ret;

	if (!mac)
		return -EINVAL;

	/* The vendor primes the port frame size through the same ndo. */
	if (dev->netdev_ops && dev->netdev_ops->ndo_change_l2mtu)
		dev->netdev_ops->ndo_change_l2mtu(dev, (int)dev->l2mtu);

	skb_bin_request(dev->name, (int)dev->l2mtu + 0x52);

	ret = edma_session_init(&edma_hw, dev);
	if (ret) {
		skb_bin_release(dev->name);
		return -EIO;
	}

	fl = (u8 *)mac + ALDER_MAC_UP_FLAGS;
	if (!(*fl & 1))
		*fl |= 1;

	txq = netdev_get_tx_queue(dev, 0);
	netif_tx_wake_queue(txq);

	if (mac->variant == (u32)-1)
		phy_enable(&mac->master_phy);
	else
		switch_start(mac);

	edma_session_prepare(&edma_hw);

	*fl |= 4;
	return 0;
}

/* 0x104180 */
static int nss_dp_close(struct net_device *dev)
{
	struct switch_mac *mac = alder_dp_up_check(dev, 0);
	u8 *fl;

	if (!mac)
		return -EINVAL;

	fl = (u8 *)mac + ALDER_MAC_UP_FLAGS;
	netif_tx_stop_queue(netdev_get_tx_queue(dev, 0));

	if (mac->variant == (u32)-1)
		phy_disable(&mac->master_phy);
	else
		switch_stop(mac);

	edma_session_unprepare(&edma_hw);
	edma_session_cleanup(&edma_hw);
	skb_bin_release(dev->name);

	*fl &= ~4u;
	return 0;
}

/*
 * packet_hook's fast_path_start_xmit() is the vendor ndo_start_xmit body but
 * the reconstructed export returns int, so the 6.18 netdev_tx_t slot needs
 * this one-line adapter.
 */
static netdev_tx_t alder_dp_fast_start_xmit(struct sk_buff *skb,
					    struct net_device *dev)
{
	fast_path_start_xmit(skb, dev);
	return NETDEV_TX_OK;
}

static netdev_tx_t alder_dp_standalone_start_xmit(struct sk_buff *skb,
						  struct net_device *dev)
{
	edma_standalone_start_xmit(skb, dev);
	return NETDEV_TX_OK;
}

/*
 * The three vendor netdev_ops variants.  Layouts were recovered from
 * alder_eth.ko .rodata+0x950 (alder PPE), +0xb80 (standalone) and +0xdb0
 * (generic switch); the 6.18 struct is reordered, so the semantic slot map
 * is what is preserved here.
 */
static const struct net_device_ops alder_dp_switch_ops = {
	.ndo_open		= nss_dp_open,
	.ndo_stop		= nss_dp_close,
	.ndo_start_xmit		= alder_dp_fast_start_xmit,
	.ndo_fast_path_xmit	= edma_alder_switch_xmit_fast,
	.ndo_xmit_commit	= edma_xmit_commit,
	.ndo_select_queue	= switch_select_queue,
	.ndo_set_mac_address	= switch_set_mac_address,
	.ndo_validate_addr	= eth_validate_addr,
	.ndo_do_ioctl		= switch_ioctl,
	.ndo_change_mtu		= switch_change_mtu,
	.ndo_change_l2mtu	= ppe_ndo_set_l2mtu,
	.ndo_tx_timeout		= ppe_sw_tx_timeout,
	.ndo_get_stats64	= fast_path_get_stats64,
};

static const struct net_device_ops alder_dp_standalone_ops = {
	.ndo_open		= nss_dp_open,
	.ndo_stop		= nss_dp_close,
	.ndo_start_xmit		= alder_dp_standalone_start_xmit,
	.ndo_fast_path_xmit	= edma_standalone_xmit_fast,
	.ndo_xmit_commit	= edma_xmit_commit,
	.ndo_select_queue	= switch_select_queue,
	.ndo_set_mac_address	= switch_set_mac_address,
	.ndo_validate_addr	= eth_validate_addr,
	.ndo_do_ioctl		= switch_ioctl,
	.ndo_change_mtu		= switch_change_mtu,
	.ndo_change_l2mtu	= ppe_ndo_set_l2mtu,
	.ndo_tx_timeout		= switch_tx_timeout,
	.ndo_get_stats64	= fast_path_get_stats64,
};

static const struct net_device_ops alder_dp_generic_switch_ops = {
	.ndo_open		= nss_dp_open,
	.ndo_stop		= nss_dp_close,
	.ndo_start_xmit		= alder_dp_fast_start_xmit,
	.ndo_fast_path_xmit	= edma_switch_xmit_fast,
	.ndo_xmit_commit	= edma_xmit_commit,
	.ndo_select_queue	= switch_select_queue,
	.ndo_set_mac_address	= switch_set_mac_address,
	.ndo_validate_addr	= eth_validate_addr,
	.ndo_do_ioctl		= switch_ioctl,
	.ndo_change_mtu		= switch_change_mtu,
	.ndo_change_l2mtu	= ppe_ndo_set_l2mtu,
	.ndo_tx_timeout		= switch_tx_timeout,
	.ndo_get_stats64	= fast_path_get_stats64,
};

/*
 * switch.ko creates the front-panel port netdevs with alloc_etherdev_mqs()
 * and never asks register_netdevice() for per-CPU stats (the vendor kernel
 * allocated its per-CPU stats block unconditionally).  On 6.18 a device with
 * pcpu_stat_type == NONE has dev->tstats == NULL, and switch.ko's RX/TX
 * accounting calls dev_sw_netstats_{rx,tx}_add() on those port devices.
 * Allocate the standard pcpu_sw_netstats block once the ports exist; the
 * netdev teardown path frees it based on pcpu_stat_type.
 */
static void alder_dp_init_port_stats(struct switch_mac *mac)
{
	u32 i;

	for (i = 0; i < mac->port_count; i++) {
		struct switch_port *p = mac->ports[i];
		struct pcpu_sw_netstats __percpu *st;

		if (!p || !p->dev)
			continue;
		if (p->dev->pcpu_stat_type != NETDEV_PCPU_STAT_NONE)
			continue;

		st = netdev_alloc_pcpu_stats(struct pcpu_sw_netstats);
		if (!st)
			continue;
		p->dev->tstats = st;
		p->dev->pcpu_stat_type = NETDEV_PCPU_STAT_TSTATS;
	}
}

/* --------------------------------------------------------------------- */
/* data-plane creation                                                    */

/*
 * Vendor MAC-offset arithmetic (nss_data_plane_init 0x1043f8): the offset
 * is added to the big-endian 24-bit field formed by bytes 3..5; a carry is
 * propagated only into byte 3 exactly like the vendor code.
 */
static void alder_dp_add_mac_offset(u8 addr[ETH_ALEN], u32 offset)
{
	u32 v = ((u32)addr[3] << 16) | ((u32)addr[4] << 8) | addr[5];

	v += offset;
	addr[3] = (u8)(v >> 16);
	addr[4] = (u8)(v >> 8);
	addr[5] = (u8)v;
}

/*
 * nss_data_plane_init - vendor 0x1043f8.
 *
 * @data is the switch-core device match data ({u32 id, u32 variant}) or
 * NULL for the generic "rb,switch" node.  The variant word drives the
 * netdev_ops flavour: 0x29 = alder PPE switch, -1 = standalone, anything
 * else = generic switch.ko backend.
 */
int nss_data_plane_init(struct platform_device *pdev,
			struct device_node *node, void *data)
{
	struct alder_edma_hw_lead *lead = alder_edma_lead(&edma_hw);
	struct device_node *port_node = NULL;
	struct device_node *prev = NULL;
	struct net_device *dev;
	struct switch_mac *mac;
	const char *port_name = NULL;
	u32 standalone = 0;
	u32 parent_port = 0xffffffff;
	u32 mac_offset = 0;
	u32 port_reg = 0;
	u32 port0 = 0;
	u32 base_port = 0;
	u32 mask = 0;
	u32 nports = 0;
	u32 i;
	u8 addr[ETH_ALEN];
	int variant;
	int phy_handle;
	int phy_id;
	int switch_index;
	int ret;

	if (!pdev || !node)
		return -1;

	variant = data ? (int)((const u32 *)data)[1] : -1;

	(void)dts_of_read_property_value(node, "standalone", 0, &standalone);

	if (!standalone) {
		if (variant == -1) {
			alder_pr_err("%s:error: %s: compatible switch not found",
				     __func__, node->name);
			goto failed;
		}
		switch_index = (int)alder_dp_switch_index++;
	} else {
		if (variant != -1) {
			alder_pr_err("%s:error: %s: switch could not be a standalone",
				     __func__, node->name);
			goto failed;
		}
		switch_index = -1;
	}

	(void)dts_of_read_property_value(node, "parent-phy-port", 0xffffffff,
					 &parent_port);
	phy_handle = dts_get_value_from_handle(node, "phy");
	phy_id = phy_handle;

	if (variant == 0x29 || variant == -1) {
		if (parent_port != 0xffffffff)
			alder_pr_warn("%s:warning: %s: parent-phy-port=%d ignoring",
				      __func__, node->name, parent_port);
		if (phy_handle != -1) {
			phy_id = -1;
			alder_pr_warn("%s:warning: %s: phy=%d ignoring",
				      __func__, node->name, phy_handle);
		}
	} else {
		if (parent_port == 0xffffffff) {
			alder_pr_err("%s:error: %s: parent port not specified",
				     __func__, node->name);
			goto failed;
		}
		if (!parent_port || parent_port > ipq->port_num) {
			alder_pr_err("%s:error: %s: invalid parent port",
				     __func__, node->name);
			goto failed;
		}
	}

	/*
	 * MAC address.  With "mac-offset" present the address comes from the
	 * root node (vendor behaviour); otherwise from the data-plane node.
	 */
	if (of_property_read_u32(node, "mac-offset", &mac_offset) == 0) {
		u8 node_addr[ETH_ALEN];

		if (of_get_mac_address(node, node_addr) == 0)
			alder_pr_warn("%s:warning: both mac-offset and mac-address (ignoring)",
				      __func__);
		ret = of_get_mac_address(of_root, addr);
	} else {
		ret = of_get_mac_address(node, addr);
	}
	if (ret) {
		alder_pr_err("%s:error: %s: no mac-address", __func__,
			     node->name);
		goto failed;
	}
	if (is_zero_ether_addr(addr)) {
		alder_pr_err("%s:error: %s: mac-address is zero", __func__,
			     node->name);
		goto failed;
	}
	if (mac_offset)
		alder_dp_add_mac_offset(addr, mac_offset);

	/* Data-plane port enumeration (vendor dts_get_data_plane_port walk). */
	if (variant == -1) {
		port_node = dts_get_data_plane_port(node, NULL, &port_name,
						    &port_reg);
		if (!port_node) {
			alder_pr_err("%s:error: %s: have no port node", __func__,
				     node->name);
			goto failed;
		}
		phy_id = dts_get_value_from_handle(port_node, "phy");
		port0 = port_reg;
		if (!port0 || port0 > ipq->port_num) {
			alder_pr_err("%s:error: %s: invalid phy port", __func__,
				     node->name);
			of_node_put(port_node);
			goto failed;
		}
		mask = 1u << port0;
		nports = 1;
	} else {
		struct device_node *p;

		while ((p = dts_get_data_plane_port(node, prev, &port_name,
						    &port_reg))) {
			if (variant == 0x29) {
				if (!port_reg || port_reg > ipq->port_num) {
					alder_pr_err("%s:error: %s: invalid phy port",
						     __func__, node->name);
					goto failed;
				}
				mask |= 1u << port_reg;
			}
			port0 = port_reg;
			nports++;
			prev = p;
		}
		if (variant == 0x29) {
			if (!mask) {
				alder_pr_err("%s:error: %s: no ports", __func__,
					     node->name);
				goto failed;
			}
		} else {
			if (!nports) {
				alder_pr_err("%s:error: %s: no ports", __func__,
					     node->name);
				goto failed;
			}
			mask = 1u << port0;
		}
	}

	dev = alloc_switchdev(switch_index, 0x5380, 4);
	if (!dev) {
		alder_pr_err("%s:error: %s() failed (%d)", __func__,
			     "alloc_switchdev", -ENOMEM);
		if (port_node)
			of_node_put(port_node);
		goto failed;
	}

	dev->l2mtu = 0x640;
	dev->watchdog_timeo = 500;
	dev->pcpu_stat_type = NETDEV_PCPU_STAT_TSTATS;
	dev->ethtool_ops = &alder_nss_dp_ethtool_ops;

	if (variant == 0x29) {
		dev->netdev_ops = &alder_dp_switch_ops;
	} else {
		/* Vendor LLTX (features/hw_features = 0x1000) has no 6.18
		 * equivalent; IFF_NO_QUEUE is the vendor's standalone/switch
		 * priv_flag and alloc_switchdev() also sets it.
		 */
		dev->priv_flags |= IFF_NO_QUEUE;
		if (variant == -1) {
			dev->netdev_ops = &alder_dp_standalone_ops;
			dev->dev.of_node = port_node;
		} else {
			dev->netdev_ops = &alder_dp_generic_switch_ops;
		}
	}

	/*
	 * Vendor switch_setup_dev() never sets addr_len (the vendor writes the
	 * six MAC bytes straight through dev->dev_addr).  6.18 tracks a
	 * dev_addr_shadow and warns on direct writes at dev_open(), so set the
	 * length and go through eth_hw_addr_set().
	 */
	dev->addr_len = ETH_ALEN;
	eth_hw_addr_set(dev, addr);

	mac = netdev_priv(dev);
	mac->dev = dev;
	mac->variant = (u32)variant;
	mac->tx_buffer_count = 0x800;
	mac->l2mtu_limit = 0x23ee;
	mac->flags |= 1;	/* vendor bss+0x8a0 = 1 */

	/*
	 * Vendor base-port quirk: for an alder PPE data plane the vendor takes
	 * the base port from "parent-phy-port" and warns that it is ignored;
	 * the value is nevertheless stored at mac+0x5340.  Fall back to the
	 * enumerated port when the property is absent/out of range so a
	 * malformed DT cannot make the base 0xfffffffe (the vendor's raw
	 * subtraction would).
	 */
	base_port = port0;
	if (variant == 0x29 && parent_port != 0xffffffff &&
	    parent_port >= 1 && parent_port <= ipq->port_num)
		base_port = parent_port;
	*(u32 *)((u8 *)mac + ALDER_MAC_BASE_PORT_ID) = base_port - 1;
	*(struct platform_device **)((u8 *)mac + ALDER_MAC_PDEV) = pdev;

	/* Master PHY MDIO plumbing (vendor nss_data_plane_init 0x1045xx). */
	mac->mii.phy_id = phy_id;
	mac->mii.phy_id_mask = 0x1f;
	mac->mii.reg_num_mask = 0x1f;
	mac->mii.supports_gmii = 1;
	mac->mii.dev = dev;
	mac->mii.mdio_read = alder_dp_mdio_read;
	mac->mii.mdio_write = alder_dp_mdio_write;
	*(void **)((u8 *)mac + 0x88) = (void *)alder_mdio_bulk;
	/* Vendor copies the 0x30-byte mii_if_info both into the mac shadow
	 * slot at +0x28 and into master_phy.mii at +0x4f80.
	 */
	memcpy((u8 *)mac + 0x28, &mac->mii, sizeof(struct mii_if_info));
	memcpy(&mac->master_phy.mii, &mac->mii, sizeof(struct mii_if_info));

	if (g_board_info & ALDER_BOARD_IPQ5332) {
		if (of_find_property(node, "has-sfp", NULL))
			mac->master_phy.link_changed = NULL;
		else
			mac->master_phy.link_changed = miami_link_changed;
	} else {
		mac->master_phy.link_changed = ppe_phy_link_changed;
	}

	if (g_board_info & ALDER_BOARD_NAPA_MASK)
		setup_napa(&mac->master_phy);

	SET_NETDEV_DEV(dev, &pdev->dev);

	rtnl_lock();
	ret = register_netdevice(dev);
	if (ret) {
		rtnl_unlock();
		alder_pr_err("%s:error: %s() failed (%d)", __func__,
			     "register_netdevice", ret);
		free_netdev(dev);
		goto failed;
	}

	for (i = 1; i <= ipq->port_num; i++) {
		if (mask & (1u << i))
			lead->netdev[i - 1] = dev;
	}

	if (variant == 0x29) {
		ret = switch_init_of(mac, node, data);
		if (ret) {
			alder_pr_err("%s:error: %s() failed (%d)", __func__,
				     "switch_init_of", ret);
			goto err_unregister;
		}
		ppe_reset_stats_items(mac->stat_region, 0, 1);
		ppe_reset_stats_items(mac->stat_values, 0, 0);
	} else {
		ppe_initialize_port(port0);
		ppe_reset_hardware();

		if (variant == -1) {
			if (of_device_is_compatible(node, "sfp")) {
				miami_sfp_setup(mac, node);
			} else {
				mac->master_phy.ops =
					(const struct switch_phy_ops *)(const void *)
					phy_get_ops_from_dt(node);
			}

			if ((const void *)mac->master_phy.ops !=
			    (const void *)&phy_default_ops) {
				alder_pr_info("Standalone: phy%d (%s;%s), phy_id: %02d 0x%02x",
					      port0,
					      port_node && port_node->name ?
					      port_node->name : "?",
					      port_name ? port_name : "?",
					      mac->mii.phy_id,
					      mac->mii.phy_id);
				phy_setup(&mac->master_phy);
				ppe_reset_stats_items(mac->stat_region,
						      glb.port[base_port - 1].state,
						      1);
				rtnl_unlock();
				alder_pr_info("Data plane %s added [%s, type:%d, port(s):%d]",
					      node->name, dev->name, mac->variant,
					      nports);
				return 0;
			}

			alder_pr_err("%s:error: standalone have no phy_ops",
				     __func__);
			goto err_unregister;
		}

		ret = switch_init_of(mac, node, data);
		if (ret) {
			alder_pr_err("%s:error: %s() failed (%d)", __func__,
				     "switch_init_of", ret);
			goto err_unregister;
		}
		ppe_reset_stats_items(mac->stat_region,
				      glb.port[base_port - 1].state, 1);
	}

	alder_dp_init_port_stats(mac);

	/* Vendor per-port summary and per-port MIB bitmap reset (alder). */
	nports = 0;
	for (i = 0; i < mac->port_count; i++) {
		struct switch_port *p = mac->ports[i];
		char cfgbuf[64];
		u8 state;

		if (!p)
			continue;
		nports++;

		state = (p->id >= 1 && p->id <= ARRAY_SIZE(glb.port)) ?
			glb.port[p->id - 1].state : 0;
		if (variant == 0x29)
			ppe_reset_stats_items((u8 *)p + ALDER_PORT_STATS,
					      state, 1);

		helper_port_config_str(p->cfg, cfgbuf, sizeof(cfgbuf));
		alder_pr_info("Switch[%02d][%02d]: phy%d port->num:%02d phy_id: %d 0x%02x (%s;%s); %s",
			      mac->variant, i, p->id, p->id,
			      p->phy.mii.phy_id, p->phy.mii.phy_id,
			      p->dev ? p->dev->name : "(null)",
			      dts_get_data_plane_port_name(p->of_node) ?: "?",
			      cfgbuf);
	}

	rtnl_unlock();
	alder_pr_info("Data plane %s added [%s, type:%d, port(s):%d]",
		      node->name, dev->name, mac->variant, nports);
	return 0;

err_unregister:
	for (i = 1; i <= ipq->port_num; i++) {
		if (mask & (1u << i))
			lead->netdev[i - 1] = NULL;
	}
	unregister_netdevice_queue(dev, NULL);
	rtnl_unlock();
	free_netdev(dev);
	/* fall through */
failed:
	alder_pr_err("%s:error: Data plane '%s' failed", __func__,
		     node->name);
	return -1;
}
