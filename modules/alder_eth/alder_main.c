// SPDX-License-Identifier: GPL-2.0
/*
 * alder_main.c - module init/exit, board detection and global state.
 *
 * Ported from the vendor .init.text (nss_alder_module_init 0x142390,
 * nss_alder_module_exit 0x142648) and the .data descriptors returned by
 * ipq_get_alder (0x100950) / ipq_get_miami (0x100960).
 *
 * Init ordering is load-bearing and must not change:
 *	board detect -> mdio_init -> mdio_addr_fixup -> mdio_scan_devices
 *	-> uniphy_init -> ppe_init -> edma_module_init
 *	-> platform_driver_register (probe schedules the data planes)
 *
 * Board detection replaces the absent vendor get_hcfg(0x17, 0) with
 * module parameter > DT property > machine default.  See NOTES_WP1.md.
 */
#include <linux/module.h>
#include <linux/moduleparam.h>
#include <linux/of_device.h>
#include <linux/platform_device.h>
#include <linux/string.h>

#include "alder_eth.h"
#include "alder_edma.h"
#include "alder_phy.h"
#include "alder_ppe.h"
#include "alder_uniphy.h"

/* --------------------------------------------------------------- globals */

/*
 * Platform constants, byte-for-byte from vendor .data:
 *	alder .data+0x08, miami .data+0x30.
 */
const struct alder_ipq_desc alder_ipq_alder = {
	.uniphy_num	= 3,
	.port_num	= 6,
	.field_08	= 15,
	.field_0c	= 13,
	.field_10	= 8,
	.frame_len	= 0x60e,
	.rxdesc_ring_max = 24,
	.rxfill_ring_max = 8,
	.txcmpl_ring_max = 32,
	.txdesc_ring_max = 32,
};

const struct alder_ipq_desc alder_ipq_miami = {
	.uniphy_num	= 2,
	.port_num	= 2,
	.field_08	= 10,
	.field_0c	= 9,
	.field_10	= 8,
	.frame_len	= 0x168,
	.rxdesc_ring_max = 16,
	.rxfill_ring_max = 8,
	.txcmpl_ring_max = 24,
	.txdesc_ring_max = 24,
};

const struct alder_ipq_desc *ipq;	/* vendor symbol `ipq` */
struct alder_glb glb;			/* vendor symbol `glb` */
struct alder_ioregs g_ioregs;		/* vendor symbol `g_ioregs` */
u32 g_board_info;
u32 alder_init_flags;
int mdio_mahattan_phy_addr = -1;
const char *g_str_null = "(Null)";

struct alder_dp_entry *alder_dp_entries;
struct delayed_work alder_dp_load_work;
bool alder_dp_work_initialized;

/*
 * Vendor module parameter `netinstall:int`: non-zero loads the data planes
 * synchronously from the probe instead of queueing a delayed work.
 */
int netinstall;
module_param(netinstall, int, 0);
MODULE_PARM_DESC(netinstall, "Load data planes immediately (vendor semantics)");

/*
 * New board-detection override; see alder_board_hw_config().
 */
static char *hw_config;
module_param(hw_config, charp, 0644);
MODULE_PARM_DESC(hw_config, "Hardware config name (al6006, al6011, al6011_rm, al660, crs830, ma53, ma53m, any)");

const struct alder_ipq_desc *ipq_get_alder(void)
{
	return &alder_ipq_alder;
}

const struct alder_ipq_desc *ipq_get_miami(void)
{
	return &alder_ipq_miami;
}

/* ------------------------------------------------------- board detection */

/*
 * Vendor hardware-config table (.rodata+0x350), 8 x 16-byte rows:
 *	+0x00 const char *name
 *	+0x08 u32 board bits
 *	+0x0c u8 MDIO PHY address
 * The vendor indexes the table with get_hcfg()'s string; a miss falls off the
 * end and reads the following .rodata byte.  We keep the same rows but treat
 * a miss as phy address -1 instead of reading out of bounds (documented
 * divergence in NOTES_WP1.md).
 */
struct alder_board_row {
	const char	*name;
	u32		bits;
	u8		phy_addr;
};

static const struct alder_board_row alder_board_table[8] = {
	{ "al6006",    ALDER_BOARD_AL6006, 0xff },
	{ "al6011",    ALDER_BOARD_AL6011, 3    },
	{ "al6011_rm", ALDER_BOARD_AL6011, 3    },
	{ "al660",     ALDER_BOARD_AL660,  1    },
	{ "crs830",    ALDER_BOARD_CRS830, 0xff },
	{ "ma53",      ALDER_BOARD_MA53,   0xff },
	{ "ma53m",     ALDER_BOARD_MA53M,  0xff },
	{ "any",       ALDER_BOARD_ANY,    0xff },
};

static const char *alder_dt_hw_config(void)
{
	struct device_node *np;
	const char *name = NULL;

	np = of_find_node_by_name(NULL, "ess-switch");
	if (np) {
		if (of_property_read_string(np, "mikrotik,hw-config", &name))
			if (of_property_read_string(np, "routeros,hw-config",
						    &name))
				name = NULL;
		of_node_put(np);
	}
	return name;
}

/*
 * get_hcfg(0x17, 0) replacement.
 *
 * Resolution order:
 *   1. hw_config module parameter,
 *   2. "mikrotik,hw-config" on the ess-switch node, then the RouterOS-native
 *      "routeros,hw-config" spelling,
 *   3. machine default: ipq9574 (Alder) -> "any"; ipq5332 (Miami) -> "ma53m".
 *
 * "any" is the table's fallback row (board bit 0x8000, no PHY address), which
 * leaves the per-port PHY choice to the DT data planes and the MDIO scan.
 * The integration DTS should set the real board name once it is known.
 */
const char *alder_board_hw_config(void)
{
	const char *name;

	if (hw_config && hw_config[0])
		return hw_config;

	name = alder_dt_hw_config();
	if (name && name[0])
		return name;

	if (of_machine_is_compatible("qcom,ipq9574"))
		return "any";
	if (of_machine_is_compatible("qcom,ipq5332"))
		return "ma53m";
	return NULL;
}

/* ------------------------------------------------------ data-plane probe */

static int nss_alder_module_dp_probe(struct platform_device *pdev)
{
	dts_load_data_planes_delayed(pdev);
	return 0;
}

static void nss_alder_module_dp_remove(struct platform_device *pdev)
{
	/* Vendor 0x100970 returned 0 and performed no teardown. */
}

static const struct of_device_id nss_alder_eth_compatible_dt_ids[] = {
	{ .compatible = "qcom,ess-switch-ipq95xx" },
	{ .compatible = "qcom,ess-switch-ipq53xx" },
	{ }
};
MODULE_DEVICE_TABLE(of, nss_alder_eth_compatible_dt_ids);

static struct platform_driver nss_alder_module_dp_driver = {
	.probe	= nss_alder_module_dp_probe,
	.remove	= nss_alder_module_dp_remove,
	.driver	= {
		.name		= ALDER_ETH_NAME,
		.of_match_table	= nss_alder_eth_compatible_dt_ids,
	},
};

/* ----------------------------------------------------------- init / exit */

static int __init nss_alder_module_init(void)
{
	const struct alder_board_row *row;
	const char *hw;
	int i, ret;

	pr_info(ALDER_ETH_NAME ": loading...\n");

	ipq = ipq_get_alder();
	memset(&glb, 0, sizeof(glb));

	/*
	 * Vendor initialisation loop (module init 0x44..0x54): six 8-byte
	 * slots starting at glb+0x10, i.e. the aliased header slot plus
	 * ports 1..5.  Port 6 is left zeroed and is configured explicitly by
	 * ppe_ops_init() / MDIO later.  Reproduce the exact range.
	 */
	for (i = 0; i < 6; i++) {
		struct alder_port_info *pi =
			(struct alder_port_info *)((u8 *)&glb + 0x10 + i * 8);

		pi->link = -1;
		pi->phy_addr = 0xff;
	}

	g_board_info = 0;
	if (dts_of_machine_is_compatible(0, "qcom,ipq5332"))
		g_board_info |= ALDER_BOARD_IPQ5332;

	if (dts_of_machine_is_compatible(0, "qcom,ipq9574")) {
		g_board_info |= ALDER_BOARD_IPQ9574;
	} else if (!g_board_info) {
		pr_err(ALDER_ETH_NAME ": Not a compatible machine found!\n");
		return -1;
	}

	hw = alder_board_hw_config();
	if (!hw)
		hw = "unknown";

	row = NULL;
	for (i = 0; i < ARRAY_SIZE(alder_board_table); i++) {
		if (!strcmp(hw, alder_board_table[i].name)) {
			row = &alder_board_table[i];
			break;
		}
	}
	if (row) {
		g_board_info |= row->bits;
		mdio_mahattan_phy_addr = (s8)row->phy_addr;
	} else {
		/* Vendor read past the table here; fail safe instead. */
		alder_pr_warn("Board: %s - not in hardware-config table, using no board bits\n",
			      hw);
		mdio_mahattan_phy_addr = -1;
	}

	if ((g_board_info & 0x20ffffff) == 0) {
		pr_err(ALDER_ETH_NAME ": Board: %s - unknown!\n", hw);
		return -1;
	}
	pr_info(ALDER_ETH_NAME ": Board: %s\n", hw);

	if (!(g_board_info & ALDER_BOARD_IPQ9574)) {
		if (!(g_board_info & ALDER_BOARD_IPQ5332)) {
			pr_err(ALDER_ETH_NAME ": cpu global constants set absent\n");
			return -1;
		}
		ipq = ipq_get_miami();
	} else {
		ipq = ipq_get_alder();
	}

	ret = mdio_init();
	if (ret)
		return ret;
	alder_init_flags |= ALDER_INIT_MDIO;

	ret = mdio_addr_fixup();
	if (ret)
		return ret;

	ret = mdio_scan_devices();
	if (ret)
		return ret;

	if ((g_board_info & ALDER_BOARD_IPQ9574) &&
	    mdio_get_phy_id_by_index(0, 0x4dd180) != -1)
		g_board_info |= ALDER_BOARD_RT_MANHATTAN_PORT;

	ret = uniphy_init();
	if (ret)
		return ret;

	ret = ppe_init();
	if (ret)
		return ret;

	ret = edma_module_init();
	if (ret)
		return ret;
	alder_init_flags |= ALDER_INIT_EDMA;

	ret = __platform_driver_register(&nss_alder_module_dp_driver,
					 THIS_MODULE);
	if (ret) {
		pr_err(ALDER_ETH_NAME ": Driver registration failed: %d\n", ret);
		return ret;
	}
	alder_init_flags |= ALDER_INIT_PLATFORM;
	pr_info(ALDER_ETH_NAME ": Driver registered successfully\n");

	return 0;
}

static void __exit nss_alder_module_exit(void)
{
	/*
	 * Safety additions over the vendor exit path (which only checked its
	 * init bits): drop a pending data-plane work and its array before the
	 * backends go away, so rmmod cannot UAF.  Vendor cleanup order is
	 * otherwise preserved, including the platform driver going last.
	 */
	if (alder_dp_work_initialized)
		cancel_delayed_work_sync(&alder_dp_load_work);
	kfree(alder_dp_entries);
	alder_dp_entries = NULL;

	if (alder_init_flags & ALDER_INIT_EDMA)
		edma_module_cleanup();
	if (alder_init_flags & ALDER_INIT_MDIO)
		mdio_cleanup();
	if (alder_init_flags & ALDER_INIT_PLATFORM)
		platform_driver_unregister(&nss_alder_module_dp_driver);
}

module_init(nss_alder_module_init);
module_exit(nss_alder_module_exit);

MODULE_LICENSE("GPL");
MODULE_AUTHOR("Mikrotik");
MODULE_DESCRIPTION("Qualcomm ipq95xx (Alder and Bells) NSS Driver");
