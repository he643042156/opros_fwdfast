// SPDX-License-Identifier: GPL-2.0
/*
 * en7581_phy.c - EN7581 fast-path PHY wiring (WP5).
 *
 * Two PHY stacks are wired here, both without touching the frozen
 * phy_helper.ko:
 *
 *   - GSW front-panel ports (eth2..eth4): the frozen switch.ko embeds a
 *     struct switch_phy in every switch_port and installs its MDIO
 *     callbacks on the master mac->mii.  switch.ko itself only *weakly*
 *     references phy_helper's phy_setup()/phy_enable()/phy_disable()/
 *     phy_cleanup(), and switch.ko is loaded before phy_helper, so those
 *     pointers are permanently NULL in the frozen module.  WP5 therefore
 *     drives the phy_helper lifecycle itself:
 *       - phy_get_ops_from_dt() selects the per-port ops table (default
 *         chain for the internal 10/11/12 PHYs, phy_airoha_ops when the DT
 *         PHY node says "en8801");
 *       - phy_setup() at probe/master-open, phy_enable()/phy_disable()
 *         around every port up/down, via a wrapper installed over
 *         switch_type->set_enabled (the only per-port callback the frozen
 *         switch core invokes without a NULL check);
 *       - phy_cleanup() at master stop / probe unwind.
 *
 *   - eth1 (GDM4, EN8811H): standard phylink + the in-tree
 *     PCS_AIROHA_AN7581 provider + air_en8811h.ko, as the upstream
 *     airoha_eth driver does.  The GSW MDIO engine (WP4's IAC accessors) is
 *     registered as a private mii_bus that carries exactly the EN8811H
 *     phy_device described by DT; phylink_of_phy_connect() then attaches it
 *     when eth1 opens.  No phy_helper call is used on this path.
 *
 * The MDIO bus and the GDM4 phylink instance outlive en7581_phy_cleanup()
 * when eth1 is still up during module removal (the foundation calls
 * phy_cleanup before dp_cleanup); en7581_dp_cleanup() finishes the teardown
 * through en7581_phy_gdm4_destroy()/en7581_phy_mdio_release().
 */
#include <linux/bits.h>
#include <linux/compiler.h>
#include <linux/device.h>
#include <linux/err.h>
#include <linux/errno.h>
#include <linux/etherdevice.h>
#include <linux/fwnode_mdio.h>
#include <linux/if_ether.h>
#include <linux/kernel.h>
#include <linux/mdio.h>
#include <linux/mii.h>
#include <linux/module.h>
#include <linux/netdevice.h>
#include <linux/of.h>
#include <linux/of_mdio.h>
#include <linux/pcs/pcs.h>
#include <linux/phy.h>
#include <linux/phylink.h>
#include <linux/property.h>
#include <linux/rtnetlink.h>
#include <linux/string.h>
#include <linux/types.h>

#include "en7581_dp.h"
#include "en7581_fp.h"

/*
 * phy_helper ABI subset.  phy_helper.h cannot be included next to
 * switch.h (struct phy vs struct switch_phy), and switch.h already declares
 * phy_setup/phy_enable/phy_disable/phy_cleanup as weak externs with the
 * switch_phy pointer type.  Only phy_get_ops_from_dt is missing; its real
 * return type is struct phy_ops * (0x50 bytes, layout-compatible with
 * switch_phy_ops: base/default_ops in the first slot).
 */
struct phy_ops;
extern const struct phy_ops *phy_get_ops_from_dt(struct device_node *np);

static struct mii_bus *en7581_phy_mdio_bus;

/*
 * Saved switch_type->set_enabled around the WP5 per-port PHY wrapper.
 * The type pointer is recorded separately: on ->remove the frozen
 * switch_cleanup() sets mac->type = NULL before phy_cleanup() runs, but the
 * module-global en7581_switch_type must still be restored for a driver
 * unbind/rebind that does not reload the module.
 */
static int (*en7581_phy_set_enabled_orig)(struct switch_mac *mac,
					  struct switch_port *port,
					  int state);
static struct switch_type *en7581_phy_set_enabled_type;

/* --------------------------------------------------------- MDIO engine */

static int en7581_phy_mdio_read(struct mii_bus *bus, int addr, int regnum)
{
	struct en7581_fp *fp = bus->priv;

	if (!fp || !fp->sw.base)
		return 0xffff;
	return en7581_gsw_mdio_read(fp, addr, regnum);
}

static int en7581_phy_mdio_write(struct mii_bus *bus, int addr, int regnum,
				 u16 val)
{
	struct en7581_fp *fp = bus->priv;

	if (fp && fp->sw.base)
		en7581_gsw_mdio_write(fp, addr, regnum, val);
	return 0;
}

/* EN8811H phy node: the GDM4 phy-handle first, then the parsed MDIO list. */
static struct device_node *en7581_phy_find_en8811(struct en7581_fp *fp)
{
	struct en7581_gdm *gdm = &fp->gdm[EN7581_GDM4_IDX - 1];
	unsigned int i;

	if (gdm->phy.present && gdm->phy.np)
		return of_node_get(gdm->phy.np);

	for (i = 0; i < fp->nr_mdio_phys; i++) {
		if (fp->mdio_phys[i].addr == EN7581_GDM4_PHY_ADDR &&
		    fp->mdio_phys[i].np)
			return of_node_get(fp->mdio_phys[i].np);
	}

	return NULL;
}

/*
 * Register a private MDIO bus over the GSW IAC engine and populate exactly
 * the EN8811H phy_device.
 *
 * of_mdiobus_register() cannot be used: it would register every child of the
 * mdio container, including the three internal GSW PHYs that are driven by
 * phy_helper through mac->mii and whose PHY IDs are not phylib's business.
 * A masked bus plus one explicit fwnode registration keeps the two stacks
 * separate and makes phylink_of_phy_connect() find the EN8811H by its DT
 * node.
 */
static int en7581_phy_mdio_register(struct en7581_fp *fp)
{
	struct device_node *mdio_np, *phy_np;
	struct mii_bus *bus;
	u32 addr;
	int ret;

	phy_np = en7581_phy_find_en8811(fp);
	if (!phy_np) {
		dev_warn(fp->dev,
			 "no EN8811H PHY node (GDM4 phy-handle/reg 15); eth1 will not attach\n");
		return 0;
	}

	if (of_property_read_u32(phy_np, "reg", &addr) ||
	    addr >= PHY_MAX_ADDR) {
		dev_err(fp->dev, "EN8811H node %pOF has no valid reg\n", phy_np);
		of_node_put(phy_np);
		return -EINVAL;
	}

	mdio_np = of_get_child_by_name(fp->dev->of_node, "mdio");
	if (!mdio_np && fp->sw.np)
		mdio_np = of_get_child_by_name(fp->sw.np, "mdio");
	if (!mdio_np)
		dev_warn(fp->dev,
			 "no mdio container in DT; using a private GSW MDIO bus for PHY %u\n",
			 addr);

	bus = mdiobus_alloc();
	if (!bus) {
		of_node_put(mdio_np);
		of_node_put(phy_np);
		return -ENOMEM;
	}

	bus->name = "en7581-gsw-mdio";
	snprintf(bus->id, MII_BUS_ID_SIZE, "en7581-gsw");
	bus->parent = fp->dev;
	bus->priv = fp;
	bus->read = en7581_phy_mdio_read;
	bus->write = en7581_phy_mdio_write;
	/* Auto-scan disabled: only the DT-described EN8811H is registered. */
	bus->phy_mask = ~0u;

	ret = mdiobus_register(bus);
	if (ret) {
		dev_err(fp->dev, "mdiobus_register failed: %d\n", ret);
		mdiobus_free(bus);
		of_node_put(mdio_np);
		of_node_put(phy_np);
		return ret;
	}

	ret = fwnode_mdiobus_register_phy(bus, of_fwnode_handle(phy_np), addr);
	if (ret) {
		dev_warn(fp->dev,
			 "EN8811H phy_device registration at %u failed: %d\n",
			 addr, ret);
		mdiobus_unregister(bus);
		mdiobus_free(bus);
		of_node_put(mdio_np);
		of_node_put(phy_np);
		return 0;
	}

	en7581_phy_mdio_bus = bus;

	dev_info(fp->dev, "GSW MDIO bus registered, EN8811H at %u\n", addr);
	of_node_put(mdio_np);
	of_node_put(phy_np);
	return 0;
}

void en7581_phy_mdio_release(struct en7581_fp *fp)
{
	(void)fp;

	if (!en7581_phy_mdio_bus)
		return;

	mdiobus_unregister(en7581_phy_mdio_bus);
	mdiobus_free(en7581_phy_mdio_bus);
	en7581_phy_mdio_bus = NULL;
}

/* Log the PHY IDs once so board bring-up can compare against the stock
 * boot dump.  Failures are informational only.
 */
static void en7581_phy_log_mdio(struct en7581_fp *fp)
{
	unsigned int i;

	for (i = 0; i < fp->nr_mdio_phys; i++) {
		struct en7581_dt_phy *phy = &fp->mdio_phys[i];
		int id1, id2;

		id1 = en7581_gsw_mdio_read(fp, (int)phy->addr, MII_PHYSID1);
		id2 = en7581_gsw_mdio_read(fp, (int)phy->addr, MII_PHYSID2);
		dev_info(fp->dev, "MDIO %u: id %04x:%04x%s\n", phy->addr,
			 id1 & 0xffff, id2 & 0xffff,
			 phy->np == fp->gdm[EN7581_GDM4_IDX - 1].phy.np ?
			 " (GDM4)" : "");
	}
}

/* --------------------------------------------------- GSW port PHY glue */

/* Select phy_helper's per-port ops table from the port's "phy" phandle. */
static void en7581_phy_select_ops(struct switch_port *port)
{
	const struct phy_ops *ops;
	struct device_node *np;

	if (!port || !port->dev || !port->of_node)
		return;

	np = of_parse_phandle(port->of_node, "phy", 0);
	if (!np)
		return;

	ops = phy_get_ops_from_dt(np);
	if (ops && (const void *)ops != (const void *)&phy_default_ops)
		port->phy.ops =
			(const struct switch_phy_ops *)(const void *)ops;

	of_node_put(np);
}

int en7581_phy_ports_start(struct en7581_fp *fp)
{
	struct switch_mac *mac;
	u32 i;

	if (!fp)
		return -EINVAL;

	mac = fp->mac;
	if (!mac || !mac->type)
		return 0;

	for (i = 0; i < mac->port_count && i < 128; i++) {
		struct switch_port *port = mac->ports[i];

		if (!port || !port->dev)
			continue;

		en7581_phy_select_ops(port);
		if (!(port->phy.state & EN7581_PHY_ST_SETUP))
			(void)phy_setup(&port->phy);
	}

	return 0;
}

void en7581_phy_ports_stop(struct en7581_fp *fp)
{
	struct switch_mac *mac;
	u32 i;

	if (!fp)
		return;

	mac = fp->mac;
	if (!mac || !mac->type)
		return;

	for (i = 0; i < mac->port_count && i < 128; i++) {
		struct switch_port *port = mac->ports[i];

		if (!port || !port->dev)
			continue;

		if (port->phy.state & EN7581_PHY_ST_ENABLED)
			phy_disable(&port->phy);
		if (port->phy.state & EN7581_PHY_ST_SETUP)
			phy_cleanup(&port->phy);
	}
}

/*
 * switch_type->set_enabled wrapper.  The frozen switch core calls this for
 * every port open, close, master start (state 2 for already-IFF_UP ports)
 * and stop.  Running the phy_helper lifecycle here gives per-port
 * enable/disable semantics that the frozen weak phy_enable/phy_disable
 * calls cannot provide.
 */
static int en7581_phy_set_enabled(struct switch_mac *mac,
				  struct switch_port *port, int state)
{
	int ret = 0;

	if (en7581_phy_set_enabled_orig)
		ret = en7581_phy_set_enabled_orig(mac, port, state);

	if (!port || !port->dev)
		return ret;

	if (state) {
		en7581_phy_select_ops(port);
		if (!(port->phy.state & EN7581_PHY_ST_SETUP))
			(void)phy_setup(&port->phy);
		if (!(port->phy.state & EN7581_PHY_ST_ENABLED))
			phy_enable(&port->phy);
	} else if (port->phy.state & EN7581_PHY_ST_ENABLED) {
		phy_disable(&port->phy);
	}

	return ret;
}

/*
 * Ports registered by the frozen switch core can already be IFF_UP before
 * phy_init() runs (the probe window between switch_init_of() and this
 * file's init).  Their ndo_open ran before the wrapper existed, so enable
 * them now; the wrapper handles every later open/close.
 */
static void en7581_phy_enable_up_port(struct switch_port *port)
{
	if (!port || !port->dev || !(port->dev->flags & IFF_UP))
		return;

	en7581_phy_select_ops(port);
	if (!(port->phy.state & EN7581_PHY_ST_SETUP))
		(void)phy_setup(&port->phy);
	if (!(port->phy.state & EN7581_PHY_ST_ENABLED))
		phy_enable(&port->phy);
}

static void en7581_phy_enable_up_ports(struct en7581_fp *fp)
{
	struct switch_mac *mac = fp->mac;
	u32 i;

	if (!mac || !mac->type)
		return;

	for (i = 0; i < mac->port_count && i < 128; i++)
		en7581_phy_enable_up_port(mac->ports[i]);
}

/* Select the DT ops for every port without running phy_setup(). */
static void en7581_phy_select_all_ops(struct en7581_fp *fp)
{
	struct switch_mac *mac = fp->mac;
	u32 i;

	if (!mac || !mac->type)
		return;

	for (i = 0; i < mac->port_count && i < 128; i++) {
		if (mac->ports[i] && mac->ports[i]->dev)
			en7581_phy_select_ops(mac->ports[i]);
	}
}

static void en7581_phy_install_set_enabled(struct switch_mac *mac)
{
	struct switch_type *type;

	if (!mac || !mac->type)
		return;

	type = mac->type;
	if (type->set_enabled == en7581_phy_set_enabled) {
		/* Already installed (probe retry); keep the saved type. */
		en7581_phy_set_enabled_type = type;
		return;
	}

	en7581_phy_set_enabled_orig = type->set_enabled;
	en7581_phy_set_enabled_type = type;
	WRITE_ONCE(type->set_enabled, en7581_phy_set_enabled);
}

static void en7581_phy_uninstall_set_enabled(struct switch_mac *mac)
{
	struct switch_type *type = en7581_phy_set_enabled_type;

	/* ->remove has already cleared mac->type; fall back to the type
	 * recorded at install time so the module-global instance is restored.
	 */
	if (!type && mac)
		type = mac->type;

	if (type && type->set_enabled == en7581_phy_set_enabled &&
	    en7581_phy_set_enabled_orig)
		WRITE_ONCE(type->set_enabled, en7581_phy_set_enabled_orig);

	en7581_phy_set_enabled_orig = NULL;
	en7581_phy_set_enabled_type = NULL;
}

/* ------------------------------------------------------ GDM4 phylink */

static int en7581_phy_fill_pcs(struct phylink_config *config,
			       struct phylink_pcs **available,
			       unsigned int num_possible)
{
	return fwnode_phylink_pcs_parse(dev_fwnode(config->dev), available,
					num_possible);
}

static void en7581_phy_mac_config(struct phylink_config *config,
				  unsigned int mode,
				  const struct phylink_link_state *state)
{
	(void)config;
	(void)mode;
	(void)state;
}

static void en7581_phy_mac_link_down(struct phylink_config *config,
				     unsigned int mode,
				     phy_interface_t interface)
{
	(void)config;
	(void)mode;
	(void)interface;
}

/*
 * GDM4 TX/RX MBI fragment size follows the negotiated speed exactly like
 * airoha_mac_link_up().  nbq selects the SGMII0 lane group for lan1
 * (ethernet-port@0).
 */
static void en7581_phy_mac_link_up(struct phylink_config *config,
				   struct phy_device *phy, unsigned int mode,
				   phy_interface_t interface, int speed,
				   int duplex, bool tx_pause, bool rx_pause)
{
	struct en7581_gdm_priv *priv = container_of(config,
						    struct en7581_gdm_priv,
						    phylink_config);
	struct en7581_fp *fp = priv->fp;
	u32 tx_frag, rx_frag;

	(void)phy;
	(void)mode;
	(void)interface;
	(void)duplex;
	(void)tx_pause;
	(void)rx_pause;

	if (!fp || priv->gdm_id != EN7581_GDM4_IDX)
		return;

	switch (speed) {
	case SPEED_10000:
	case SPEED_5000:
		tx_frag = 8;
		rx_frag = 8;
		break;
	case SPEED_2500:
		tx_frag = 2;
		rx_frag = 1;
		break;
	default:
		tx_frag = 1;
		rx_frag = 0;
		break;
	}

	if (priv->nbq == 1) {
		en7581_fe_rmw(fp, REG_FE_GDM4_TMBI_FRAG,
			      GDM4_SGMII1_TX_FRAG_SIZE_MASK,
			      FIELD_PREP(GDM4_SGMII1_TX_FRAG_SIZE_MASK,
					 tx_frag));
		en7581_fe_rmw(fp, REG_FE_GDM4_RMBI_FRAG,
			      GDM4_SGMII1_RX_FRAG_SIZE_MASK,
			      FIELD_PREP(GDM4_SGMII1_RX_FRAG_SIZE_MASK,
					 rx_frag));
	} else {
		en7581_fe_rmw(fp, REG_FE_GDM4_TMBI_FRAG,
			      GDM4_SGMII0_TX_FRAG_SIZE_MASK,
			      FIELD_PREP(GDM4_SGMII0_TX_FRAG_SIZE_MASK,
					 tx_frag));
		en7581_fe_rmw(fp, REG_FE_GDM4_RMBI_FRAG,
			      GDM4_SGMII0_RX_FRAG_SIZE_MASK,
			      FIELD_PREP(GDM4_SGMII0_RX_FRAG_SIZE_MASK,
					 rx_frag));
	}
}

static const struct phylink_mac_ops en7581_phylink_ops = {
	.mac_config	= en7581_phy_mac_config,
	.mac_link_up	= en7581_phy_mac_link_up,
	.mac_link_down	= en7581_phy_mac_link_down,
};

/*
 * Pick the DT node used as the phylink fwnode (PCS lookup) and the node
 * that carries phy-handle (PHY attach).  The design puts pcs-handle on the
 * GDM node and phy-handle on the ethernet-port child; the interim PONWRT
 * DT puts both on the GDM node.  Accept either layout.
 */
static struct device_node *en7581_phy_pcs_node(struct en7581_fp *fp,
					       struct en7581_gdm_priv *priv,
					       bool *has_pcs)
{
	struct device_node *gdm_np = fp->gdm[EN7581_GDM4_IDX - 1].np;

	*has_pcs = false;

	if (priv->port_np &&
	    (of_find_property(priv->port_np, "pcs-handle", NULL) ||
	     of_find_property(priv->port_np, "pcs-handles", NULL))) {
		*has_pcs = true;
		return of_node_get(priv->port_np);
	}
	if (gdm_np &&
	    (of_find_property(gdm_np, "pcs-handle", NULL) ||
	     of_find_property(gdm_np, "pcs-handles", NULL))) {
		*has_pcs = true;
		return of_node_get(gdm_np);
	}

	if (priv->port_np)
		return of_node_get(priv->port_np);
	return gdm_np ? of_node_get(gdm_np) : NULL;
}

int en7581_phy_gdm4_setup(struct en7581_fp *fp, struct net_device *dev)
{
	struct en7581_gdm_priv *priv;
	struct en7581_gdm *gdm;
	struct phylink_config *config;
	struct phylink *pl;
	struct device_node *pcs_np, *saved_np;
	phy_interface_t mode;
	bool has_pcs;
	int ret;

	if (!fp || !dev)
		return -EINVAL;

	priv = netdev_priv(dev);
	if (priv->phylink)
		return 0;

	gdm = &fp->gdm[EN7581_GDM4_IDX - 1];

	pcs_np = en7581_phy_pcs_node(fp, priv, &has_pcs);
	if (!pcs_np) {
		dev_err(fp->dev, "GDM4 has no DT node for phylink\n");
		return -ENODEV;
	}

	priv->pcs_np = pcs_np;
	/*
	 * PCS lookup runs on dev_fwnode(config->dev) inside phylink_create()
	 * only, so point the netdev's fwnode at the pcs-handle node just for
	 * the create call and restore the port/GDM node afterwards (the
	 * netdev keeps the same DT association as upstream airoha_eth).
	 * phylink holds its own reference to the fwnode argument, and the
	 * initial PCS list is built during phylink_create().
	 */
	saved_np = dev->dev.of_node ?: priv->port_np;
	dev->dev.of_node = pcs_np;

	config = &priv->phylink_config;
	config->dev = &dev->dev;
	config->type = PHYLINK_NETDEV;
	config->mac_capabilities = MAC_ASYM_PAUSE | MAC_SYM_PAUSE |
				   MAC_10 | MAC_100 | MAC_1000 |
				   MAC_2500FD | MAC_5000FD | MAC_10000FD;

	__set_bit(PHY_INTERFACE_MODE_SGMII, config->supported_interfaces);
	__set_bit(PHY_INTERFACE_MODE_1000BASEX,
		  config->supported_interfaces);
	__set_bit(PHY_INTERFACE_MODE_2500BASEX,
		  config->supported_interfaces);
	__set_bit(PHY_INTERFACE_MODE_10GBASER,
		  config->supported_interfaces);
	__set_bit(PHY_INTERFACE_MODE_USXGMII, config->supported_interfaces);
	phy_interface_copy(config->pcs_interfaces,
			   config->supported_interfaces);

	if (has_pcs) {
		config->num_possible_pcs =
			fwnode_phylink_pcs_count(dev_fwnode(&dev->dev));
		if (config->num_possible_pcs)
			config->fill_available_pcs = en7581_phy_fill_pcs;
	}

	if (gdm->phy.present && gdm->phy.mode != PHY_INTERFACE_MODE_NA)
		mode = gdm->phy.mode;
	else
		mode = gdm->mode;
	if (mode == PHY_INTERFACE_MODE_NA)
		mode = PHY_INTERFACE_MODE_2500BASEX;

	/*
	 * Do not publish an ERR_PTR to a concurrent ndo_open(): eth1 is
	 * already registered, and this function runs outside RTNL.  Store the
	 * result locally and only assign priv->phylink on success.
	 */
	pl = phylink_create(config, of_fwnode_handle(pcs_np), mode,
			    &en7581_phylink_ops);
	dev->dev.of_node = saved_np;
	if (IS_ERR(pl)) {
		ret = PTR_ERR(pl);
		of_node_put(priv->pcs_np);
		priv->pcs_np = NULL;
		dev_err(fp->dev, "phylink_create failed: %d\n", ret);
		return ret;
	}

	priv->phylink = pl;

	dev_info(fp->dev, "GDM4 phylink created (%s, PCS %s)\n",
		 phy_modes(mode), has_pcs ? "yes" : "no");
	return 0;
}

void en7581_phy_gdm4_destroy(struct en7581_fp *fp)
{
	struct en7581_gdm_priv *priv;
	struct net_device *dev;

	if (!fp)
		return;

	dev = fp->eth_gdm[EN7581_GDM4_IDX - 1];
	if (!dev)
		return;

	priv = netdev_priv(dev);
	if (!priv->phylink)
		return;

	if (priv->phylink_started) {
		phylink_stop(priv->phylink);
		priv->phylink_started = false;
	}
	if (priv->phylink_connected) {
		phylink_disconnect_phy(priv->phylink);
		priv->phylink_connected = false;
	}

	phylink_destroy(priv->phylink);
	priv->phylink = NULL;
}

int en7581_phy_gdm4_open(struct net_device *dev)
{
	struct en7581_gdm_priv *priv;
	int ret;

	if (!dev)
		return -EINVAL;

	priv = netdev_priv(dev);
	if (!priv->phylink)
		return -ENODEV;

	if (!priv->phylink_connected && priv->port_np &&
	    of_find_property(priv->port_np, "phy-handle", NULL)) {
		ret = phylink_of_phy_connect(priv->phylink, priv->port_np, 0);
		if (ret) {
			netdev_err(dev, "phylink_of_phy_connect failed: %d\n",
				   ret);
			return ret;
		}
		priv->phylink_connected = true;
	}

	if (!priv->phylink_started) {
		phylink_start(priv->phylink);
		priv->phylink_started = true;
	}

	return 0;
}

void en7581_phy_gdm4_stop(struct net_device *dev)
{
	struct en7581_gdm_priv *priv;

	if (!dev)
		return;

	priv = netdev_priv(dev);
	if (!priv->phylink)
		return;

	if (priv->phylink_started) {
		phylink_stop(priv->phylink);
		priv->phylink_started = false;
	}
	if (priv->phylink_connected) {
		phylink_disconnect_phy(priv->phylink);
		priv->phylink_connected = false;
	}
}

/* ------------------------------------------------------- WP5 entry points */

int en7581_phy_init(struct en7581_fp *fp)
{
	struct net_device *eth1;
	int ret;

	if (!fp)
		return -EINVAL;

	ret = en7581_phy_mdio_register(fp);
	if (ret)
		return ret;

	/*
	 * Port PHYs are set up lazily, not at probe: en7581_dp_open() (master
	 * open) and the set_enabled wrapper (port open) run under RTNL and
	 * have a paired teardown in en7581_dp_stop()/phy_cleanup().  Only
	 * ports that userspace already opened in the probe window are set up
	 * here, and their running master guarantees dp_stop will clean them.
	 *
	 * phy_enable()/phy_disable() and the phy_helper poll list assume the
	 * RTNL critical section used by the frozen switch core.  en7581_probe()
	 * calls phy_init() without RTNL, so take it around the wrapper install
	 * and this IFF_UP pass.
	 */
	rtnl_lock();
	en7581_phy_install_set_enabled(fp->mac);
	en7581_phy_select_all_ops(fp);
	en7581_phy_enable_up_ports(fp);
	rtnl_unlock();

	eth1 = fp->eth_gdm[EN7581_GDM4_IDX - 1];
	if (eth1) {
		ret = en7581_phy_gdm4_setup(fp, eth1);
		if (ret)
			goto err_wrapper;
	}

	en7581_phy_log_mdio(fp);
	return 0;

err_wrapper:
	rtnl_lock();
	en7581_phy_uninstall_set_enabled(fp->mac);
	en7581_phy_ports_stop(fp);
	rtnl_unlock();
	en7581_phy_mdio_release(fp);
	return ret;
}

void en7581_phy_cleanup(struct en7581_fp *fp)
{
	struct net_device *eth1;
	bool eth1_up, probe_unwind;

	if (!fp)
		return;

	/*
	 * EN7581_STATE_SWITCH_INIT discriminates the two call contexts:
	 * the probe unwind (bit set, no RTNL, switch_port objects alive) and
	 * ->remove (bit cleared by en7581_remove() before switch_cleanup()
	 * freed the ports, RTNL held).  phy_disable()/the phy_helper poll list
	 * need the switch core's RTNL critical section, so take it only in
	 * the probe-unwind case.
	 */
	probe_unwind = test_bit(EN7581_STATE_SWITCH_INIT, &fp->state);
	if (probe_unwind)
		rtnl_lock();
	if (probe_unwind)
		en7581_phy_ports_stop(fp);

	en7581_phy_uninstall_set_enabled(fp->mac);
	if (probe_unwind)
		rtnl_unlock();

	eth1 = fp->eth_gdm[EN7581_GDM4_IDX - 1];
	eth1_up = eth1 && netif_running(eth1);
	if (eth1_up) {
		/* en7581_main.c calls phy_cleanup() before dp_cleanup(); the
		 * running eth1 still owns the phylink instance and the
		 * EN8811H phy_device.  dp_cleanup() finishes both after the
		 * netdev has been stopped and unregistered.
		 */
		dev_info(fp->dev,
			 "GDM4 up; deferring phylink/MDIO teardown to dp_cleanup\n");
		return;
	}

	en7581_phy_gdm4_destroy(fp);
	en7581_phy_mdio_release(fp);
}
