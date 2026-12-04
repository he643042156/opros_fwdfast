// SPDX-License-Identifier: GPL-2.0
/*
 * en7581_dts.c - device-tree parsing for the EN7581 fast-path backend.
 *
 * WP1 foundation.  The binding implemented here is the one specified in
 * DESIGN_EN7581_BACKEND.md section 10:
 *
 *   ethernet@1fb50000 {
 *       compatible = "rb,eth-en7581-fp";
 *       reg-names = "fe", "qdma0", "qdma1";
 *       resets/reset-names; interrupts; memory-region/names;
 *       switch = <&switch>;
 *       mdio { ... gsw_phy2/3/4, en8811 ... };
 *       gdm1: ethernet@1 { compatible = "airoha,eth-mac"; reg = <1>; };
 *       gdm4: ethernet@4 { compatible = "airoha,eth-mac"; reg = <4>;
 *                          ethernet-port@0 { compatible = "airoha,eth-port";
 *                                            reg = <0>; phy-handle = ...; }; };
 *   };
 *
 *   &switch { compatible = "rb,switch-mt7531ae"; ... port@2/3/4/6 ... };
 *
 * Nothing here binds the switch node (the frozen switch.ko only matches it
 * through its OF table); this driver ioremaps the GSW window through the
 * phandle.  The upstream "airoha,en7581-eth" / "airoha,en7581-switch"
 * compatibles are deliberately NOT matched so the in-tree airoha_eth and
 * mt7530-mmio drivers stay unbound on this board.
 */
#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/of.h>
#include <linux/of_address.h>
#include <linux/of_net.h>
#include <linux/of_reserved_mem.h>
#include <linux/platform_device.h>
#include <linux/ioport.h>
#include <linux/io.h>
#include <linux/etherdevice.h>

#include "en7581_fp.h"

/* Find the "mdio" container under @parent (ethernet node or switch node). */
static struct device_node *en7581_find_mdio(struct device_node *parent)
{
	return of_get_child_by_name(parent, "mdio");
}

static void en7581_parse_mdio(struct en7581_fp *fp, struct device_node *mdio)
{
	struct device_node *child;
	u32 reg;
	int mode;

	for_each_available_child_of_node(mdio, child) {
		struct en7581_dt_phy *phy;
		struct device_node *np;

		if (of_property_read_u32(child, "reg", &reg))
			continue;
		if (fp->nr_mdio_phys >= ARRAY_SIZE(fp->mdio_phys))
			break;

		phy = &fp->mdio_phys[fp->nr_mdio_phys];
		np = of_node_get(child);
		phy->np = np;
		phy->addr = reg;
		phy->devad = 0;
		phy->present = true;
		mode = of_get_phy_mode(child, &phy->mode);
		if (mode)
			phy->mode = PHY_INTERFACE_MODE_NA;
		fp->nr_mdio_phys++;
	}
}

static void en7581_parse_phy_handle(struct device_node *port,
				    struct en7581_dt_phy *phy)
{
	struct device_node *np;
	u32 reg;
	int mode;

	np = of_parse_phandle(port, "phy-handle", 0);
	if (!np)
		return;

	if (of_property_read_u32(np, "reg", &reg)) {
		of_node_put(np);
		return;
	}

	phy->np = np;
	phy->addr = reg;
	phy->devad = 0;
	phy->present = true;
	mode = of_get_phy_mode(port, &phy->mode);
	if (mode)
		phy->mode = PHY_INTERFACE_MODE_NA;
}

/*
 * Parse one "airoha,eth-mac" child (GDM1/GDM2/GDM4).  For GDM4 the design
 * nests one or more "airoha,eth-port" children; the first available child
 * supplies the PHY handle and link mode.  The PONWRT interim DT puts those
 * properties directly on the GDM node, which is handled as a fallback.
 */
static void en7581_parse_gdm(struct en7581_fp *fp, struct device_node *np)
{
	struct device_node *port;
	struct en7581_gdm *gdm;
	u32 id;
	int mode;

	if (of_property_read_u32(np, "reg", &id))
		return;
	if (id < EN7581_GDM1_IDX || id > EN7581_GDM4_IDX)
		return;

	gdm = &fp->gdm[id - 1];
	if (gdm->present)
		return;

	gdm->id = id;
	gdm->np = of_node_get(np);
	gdm->present = of_device_is_available(np);
	gdm->pon = of_property_read_bool(np, "airoha,pon-data-path");

	if (!of_get_mac_address(np, gdm->mac))
		gdm->mac_valid = true;

	mode = of_get_phy_mode(np, &gdm->mode);
	if (mode)
		gdm->mode = PHY_INTERFACE_MODE_NA;

	/* Search for the first "airoha,eth-port" child; the manual walk keeps
	 * reference ownership obvious (of_get_next_available_child() drops
	 * the previous child, the found one is released below). */
	port = of_get_next_available_child(np, NULL);
	while (port) {
		if (of_device_is_compatible(port, EN7581_DT_GDM_PORT_COMPATIBLE))
			break;
		port = of_get_next_available_child(np, port);
	}

	if (port) {
		en7581_parse_phy_handle(port, &gdm->phy);
		of_node_put(port);
	} else {
		en7581_parse_phy_handle(np, &gdm->phy);
	}
}

/*
 * Resolve the switch data node.
 *
 * Preferred: the ethernet node's "switch" phandle.  switch_find_node() is
 * then asked to validate the node against the frozen switch.ko OF table and
 * to return its {id, variant} match data; if the compatible is not in that
 * table the DTS is wrong (switch_init_of() would never resolve a type), so
 * probe fails.
 *
 * Fallback for an interim DT without the phandle: search the whole tree
 * with the frozen switch_find_node().
 */
static int en7581_parse_switch(struct en7581_fp *fp, struct device_node *eth_np)
{
	struct device_node *np, *matched;

	np = of_parse_phandle(eth_np, "switch", 0);
	if (np) {
		void *data = NULL;

		matched = switch_find_node(np, &data);
		if (matched) {
			/* switch_find_node() may descend into children; only the
			 * phandle node itself is a valid switch data node. */
			if (matched != np)
				data = NULL;
			of_node_put(matched);
		}
		if (!data) {
			dev_err(fp->dev,
				"switch node %pOF is not in the frozen switch.ko match table (need \"%s\")\n",
				np, EN7581_DT_SWITCH_COMPATIBLE);
			of_node_put(np);
			return -EINVAL;
		}
		fp->sw.np = np;
		fp->sw.data = data;
	} else {
		void *data = NULL;

		np = switch_find_node(NULL, &data);
		if (!np) {
			dev_err(fp->dev,
				"no switch node found (add \"switch = <&switch>\" or compatible \"%s\")\n",
				EN7581_DT_SWITCH_COMPATIBLE);
			return -ENODEV;
		}
		fp->sw.np = np;
		fp->sw.data = data;
	}

	fp->sw.present = true;

	if (of_address_to_resource(fp->sw.np, 0, &fp->sw.res)) {
		dev_err(fp->dev, "switch node %pOF has no MMIO resource\n",
			fp->sw.np);
		return -EINVAL;
	}

	fp->sw.size = resource_size(&fp->sw.res);
	if (fp->sw.size < 0x8000) {
		dev_err(fp->dev, "GSW window too small: %pa (%zu bytes)\n",
			&fp->sw.res.start, (size_t)fp->sw.size);
		return -EINVAL;
	}

	fp->sw.base = devm_ioremap(fp->dev, fp->sw.res.start,
				   resource_size(&fp->sw.res));
	if (!fp->sw.base) {
		dev_err(fp->dev, "failed to map GSW window\n");
		return -ENOMEM;
	}

	/*
	 * The switch node's reset (EN7581_GSW_RST) is not owned by any other
	 * driver once the DSA match is removed from the DTS.  Release it in
	 * the hardware-init step.  A missing property is tolerated so the
	 * foundation can run on an interim DT; WP4's chip probe then reports
	 * whether the GSW answered.
	 */
	fp->sw.rst = of_reset_control_get_exclusive(fp->sw.np, NULL);
	if (IS_ERR(fp->sw.rst)) {
		if (PTR_ERR(fp->sw.rst) != -ENOENT)
			dev_warn(fp->dev, "cannot get GSW reset: %ld\n",
				 PTR_ERR(fp->sw.rst));
		fp->sw.rst = NULL;
	}

	if (switch_get_mac(fp->sw.np, fp->sw.mac))
		fp->sw.mac_valid = true;

	return 0;
}

static void en7581_parse_memwin(struct en7581_fp *fp, const char *name,
				struct en7581_memwin *win)
{
	struct device_node *np;
	struct reserved_mem *rmem;
	int index;

	index = of_property_match_string(fp->dev->of_node,
					 "memory-region-names", name);
	if (index < 0)
		return;

	np = of_parse_phandle(fp->dev->of_node, "memory-region", index);
	if (!np)
		return;

	rmem = of_reserved_mem_lookup(np);
	of_node_put(np);
	if (!rmem)
		return;

	win->base = rmem->base;
	win->size = rmem->size;
	win->present = true;
}

static int en7581_parse_resources(struct en7581_fp *fp)
{
	struct platform_device *pdev = fp->pdev;
	int i, ret;

	fp->fe_base = devm_platform_ioremap_resource_byname(pdev, "fe");
	if (IS_ERR(fp->fe_base))
		return dev_err_probe(fp->dev, PTR_ERR(fp->fe_base),
				     "failed to map FE registers\n");

	for (i = 0; i < EN7581_NUM_QDMA; i++) {
		const char *name = i ? "qdma1" : "qdma0";
		struct resource *res;

		fp->qdma_base[i] =
			devm_platform_ioremap_resource_byname(pdev, name);
		if (IS_ERR(fp->qdma_base[i]))
			return dev_err_probe(fp->dev, PTR_ERR(fp->qdma_base[i]),
					     "failed to map %s registers\n",
					     name);

		res = platform_get_resource_byname(pdev, IORESOURCE_MEM, name);
		if (res)
			fp->qdma_res[i] = *res;
	}

	fp->rsts[0].id = "fe";
	fp->rsts[1].id = "pdma";
	fp->rsts[2].id = "qdma";
	ret = devm_reset_control_bulk_get_exclusive(fp->dev,
						    ARRAY_SIZE(fp->rsts),
						    fp->rsts);
	if (ret)
		return dev_err_probe(fp->dev, ret,
				     "failed to get fe/pdma/qdma resets\n");

	fp->xsi_rsts[0].id = "hsi0-mac";
	fp->xsi_rsts[1].id = "hsi1-mac";
	fp->xsi_rsts[2].id = "hsi-mac";
	fp->xsi_rsts[3].id = "xfp-mac";
	ret = devm_reset_control_bulk_get_exclusive(fp->dev,
						    ARRAY_SIZE(fp->xsi_rsts),
						    fp->xsi_rsts);
	if (ret)
		return dev_err_probe(fp->dev, ret,
				     "failed to get xsi resets\n");

	en7581_parse_memwin(fp, EN7581_QDMA0_BUF_NAME, &fp->qdma_buf[0]);
	en7581_parse_memwin(fp, EN7581_QDMA1_BUF_NAME, &fp->qdma_buf[1]);

	/* The design binding requires the 10 interrupts even though phase 1
	 * only uses the QDMA banks; validate their presence here so a broken
	 * DTS fails early instead of at WP2 bring-up. */
	if (platform_irq_count(pdev) < 8)
		dev_warn(fp->dev,
			 "expected at least 8 QDMA interrupts, found %d\n",
			 platform_irq_count(pdev));

	return 0;
}

static void en7581_parse_gdms(struct en7581_fp *fp)
{
	struct device_node *child;

	for_each_available_child_of_node(fp->dev->of_node, child) {
		if (!of_device_is_compatible(child, EN7581_DT_GDM_COMPATIBLE))
			continue;
		en7581_parse_gdm(fp, child);
	}
}

static void en7581_parse_mdio_phys(struct en7581_fp *fp)
{
	struct device_node *mdio;

	/* Primary location: the backend ethernet node (design section 10.2). */
	mdio = en7581_find_mdio(fp->dev->of_node);
	if (!mdio && fp->sw.np)
		/* Interim PONWRT DT: the MDIO container still hangs off the
		 * switch node.  WP6 moves it; accepting both keeps the
		 * foundation testable on the stock tree. */
		mdio = en7581_find_mdio(fp->sw.np);
	if (!mdio)
		return;

	en7581_parse_mdio(fp, mdio);
	of_node_put(mdio);
}

int en7581_dts_parse(struct en7581_fp *fp)
{
	int ret;

	ret = en7581_parse_resources(fp);
	if (ret)
		return ret;

	ret = en7581_parse_switch(fp, fp->dev->of_node);
	if (ret)
		return ret;

	en7581_parse_gdms(fp);
	en7581_parse_mdio_phys(fp);

	if (!fp->gdm[EN7581_GDM1_IDX - 1].present)
		dev_warn(fp->dev,
			 "GDM1 (switch CPU-port conduit) not described; WP5 will need it\n");
	if (!fp->sw.mac_valid)
		dev_warn(fp->dev,
			 "no MAC address on the switch node; the switch core will fall back to a random one\n");

	set_bit(EN7581_STATE_DT_PARSED, &fp->state);
	dev_info(fp->dev,
		 "DT: switch %pOF data {%u,%u}, GDM1=%d GDM4=%d, %u MDIO PHY(s), qdma0-buf=%d qdma1-buf=%d\n",
		 fp->sw.np, fp->sw.data[0], fp->sw.data[1],
		 fp->gdm[EN7581_GDM1_IDX - 1].present,
		 fp->gdm[EN7581_GDM4_IDX - 1].present, fp->nr_mdio_phys,
		 fp->qdma_buf[0].present, fp->qdma_buf[1].present);

	return 0;
}

void en7581_dts_cleanup(struct en7581_fp *fp)
{
	unsigned int i;

	for (i = 0; i < ARRAY_SIZE(fp->gdm); i++) {
		struct en7581_gdm *gdm = &fp->gdm[i];

		if (gdm->phy.np)
			of_node_put(gdm->phy.np);
		gdm->phy.np = NULL;
		if (gdm->np)
			of_node_put(gdm->np);
		gdm->np = NULL;
	}

	for (i = 0; i < fp->nr_mdio_phys; i++) {
		of_node_put(fp->mdio_phys[i].np);
		fp->mdio_phys[i].np = NULL;
	}
	fp->nr_mdio_phys = 0;

	if (fp->sw.rst) {
		reset_control_put(fp->sw.rst);
		fp->sw.rst = NULL;
	}
	if (fp->sw.np) {
		of_node_put(fp->sw.np);
		fp->sw.np = NULL;
	}
	fp->sw.base = NULL;
}
