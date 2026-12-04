// SPDX-License-Identifier: GPL-2.0
/*
 * alder_clk.c - SSDK/GCC clock bring-up for MikroTik alder_eth.
 *
 * Vendor: alder_eth.ko 7.26beta7 (Linux 5.6.3), Ghidra image base 0x100000.
 * Host:   Linux 6.18.60.
 *
 * This file owns the clock half of the WP3 cluster:
 *	ssdk_clock_init			0x113748
 *	ssdk_clock_rate_set_and_enable	0x113688
 *	uniphy_clks_recalc_rate		0x112f90
 *	uniphy_clks_determine_rate	0x112f98
 *	uniphy_clks_set_rate		0x112fc0
 *	FUN_00112ff0 (prepare+enable)	0x112ff0
 *	FUN_00113030 (nss port clk en)	0x113030
 *	FUN_001130b0 (port5 parent)	0x1130b0
 *	FUN_00113150 (nss port set rate)0x113150
 *	qca_gcc_uniphy_port_clock_set	0x1131b8
 *	qca_gcc_mac_port_clock_set	0x113280
 *	ssdk_port_speed_clock_set	0x1132c0
 *	ssdk_uniphy_raw_clock_reset	0x113334
 *	ssdk_uniphy_raw_clock_set	0x1133f0
 *	uniphy_raw_clocks_enable	0x113580
 *	ssdk_gcc_uniphy_sys_set		0x113938
 *	sgmiiplus/sgmii/pqsgmii/usxgmii_speed_clock_set 0x113a88-0x113ae0
 *	gcc_port_speed_clock_set	0x113b78
 *
 * Vendor behaviour is authoritative.  Every 6.18 substitution is marked
 * "6.18:" below and repeated in NOTES_WP3.md.
 *
 * Vendor static tables reproduced here (decoded from .rodata/.data of the
 * vendor image):
 *	ess-switch clock table		.rodata+0x23e0 (12 x {flags,name,rate})
 *	14 port-mac/PPE clock names	.rodata+0x2500
 *	28 NSS port clock names		.rodata+0x2580
 *	6 uniphy gcc clk objects	.data+0x2540..0x2780
 *	clk_ops				.rodata+0x26a8
 */
#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/types.h>
#include <linux/clk.h>
#include <linux/clk-provider.h>
#include <linux/device.h>
#include <linux/of.h>
#include <linux/delay.h>
#include <linux/err.h>
#include <linux/slab.h>

#include "alder_eth.h"
#include "alder_uniphy.h"

#define ALDER_ESS_CLK_NUM	12
#define ALDER_MAC_CLK_NUM	14
#define ALDER_NSS_CLK_NUM	28
#define ALDER_UNIPHY_CLK_NUM	6

/* Vendor rates. */
#define ALDER_CLK_24M		24000000UL
#define ALDER_CLK_100M		100000000UL
#define ALDER_CLK_125M		125000000UL
#define ALDER_CLK_312M5		312500000UL
#define ALDER_CLK_342M857	342857143UL
#define ALDER_CLK_353M		353000000UL

/* ------------------------------------------------------------------ state */

/*
 * One vendor uniphy gcc clock (vendor .data object, 0x60 bytes):
 *	+0x00 struct clk_hw
 *	+0x18 u8 uniphy index
 *	+0x19 u8 0 = rx, 1 = tx
 *	+0x20 unsigned long rate
 *	+0x28 struct clk_init_data
 */
struct alder_uniphy_clk {
	struct clk_hw		hw;
	u8			uniphy;
	u8			is_tx;
	unsigned long		rate;
	struct clk_init_data	init;
};

/* Vendor DAT_0013dfe0: 28 clock handles looked up on the ess-switch node. */
static struct clk *alder_nss_clks[ALDER_NSS_CLK_NUM];

/* Vendor PTR_DAT_00117b18: six uniphy gcc clocks, order [uniphy*2 + tx]. */
static struct alder_uniphy_clk alder_uniphy_clks[ALDER_UNIPHY_CLK_NUM];

static const char *const alder_uniphy_clk_names[ALDER_UNIPHY_CLK_NUM] = {
	"uniphy0_gcc_rx_clk", "uniphy0_gcc_tx_clk",
	"uniphy1_gcc_rx_clk", "uniphy1_gcc_tx_clk",
	"uniphy2_gcc_rx_clk", "uniphy2_gcc_tx_clk",
};

/* Vendor .rodata+0x23e0: {flags, name, rate}.  bit4 = uniphy gated,
 * bits0-1 = uniphy index. */
struct alder_ess_clk_entry {
	u8		flags;
	const char	*name;
	unsigned long	rate;
};

static const struct alder_ess_clk_entry alder_ess_clks[ALDER_ESS_CLK_NUM] = {
	{ 0x00, "cmn_ahb_clk",		0 },
	{ 0x00, "cmn_sys_clk",		0 },
	{ 0x00, "gcc_nsscc_clk",	ALDER_CLK_100M },
	{ 0x00, "gcc_nssnoc_nsscc_clk",	ALDER_CLK_100M },
	{ 0x00, "gcc_nssnoc_snoc_clk",	ALDER_CLK_342M857 },
	{ 0x00, "gcc_nssnoc_snoc_1_clk", ALDER_CLK_342M857 },
	{ 0x10, "uniphy0_sys_clk",	ALDER_CLK_24M },
	{ 0x11, "uniphy1_sys_clk",	ALDER_CLK_24M },
	{ 0x12, "uniphy2_sys_clk",	ALDER_CLK_24M },
	{ 0x10, "uniphy0_ahb_clk",	ALDER_CLK_100M },
	{ 0x11, "uniphy1_ahb_clk",	ALDER_CLK_100M },
	{ 0x12, "uniphy2_ahb_clk",	ALDER_CLK_100M },
};

/* Vendor .rodata+0x2500: port/PPE clocks programmed to 353 MHz. */
static const char *const alder_mac_clks[ALDER_MAC_CLK_NUM] = {
	"port1_mac_clk", "port2_mac_clk", "port3_mac_clk", "port4_mac_clk",
	"port5_mac_clk", "port6_mac_clk",
	"nss_ppe_clk", "nss_ppe_cfg_clk", "nssnoc_ppe_clk",
	"nssnoc_ppe_cfg_clk", "nss_edma_clk", "nss_edma_cfg_clk",
	"nss_ppe_ipe_clk", "nss_ppe_btq_clk",
};

/* Vendor .rodata+0x2580. */
static const char *const alder_nss_clk_names[ALDER_NSS_CLK_NUM] = {
	"nss_port1_rx_clk", "nss_port1_tx_clk",
	"nss_port2_rx_clk", "nss_port2_tx_clk",
	"nss_port3_rx_clk", "nss_port3_tx_clk",
	"nss_port4_rx_clk", "nss_port4_tx_clk",
	"nss_port5_rx_clk", "nss_port5_tx_clk",
	"nss_port6_rx_clk", "nss_port6_tx_clk",
	"uniphy0_port1_rx_clk", "uniphy0_port1_tx_clk",
	"uniphy0_port2_rx_clk", "uniphy0_port2_tx_clk",
	"uniphy0_port3_rx_clk", "uniphy0_port3_tx_clk",
	"uniphy0_port4_rx_clk", "uniphy0_port4_tx_clk",
	"uniphy0_port5_rx_clk", "uniphy0_port5_tx_clk",
	"uniphy1_port5_rx_clk", "uniphy1_port5_tx_clk",
	"uniphy2_port6_rx_clk", "uniphy2_port6_tx_clk",
	"nss_port5_rx_clk_src", "nss_port5_tx_clk_src",
};

/* -------------------------------------------------- vendor entry points */

/* Defined in alder_uniphy.c (vendor 0x115510). */
void ssdk_uniphy_reset(u32 uniphy, int assert);

/* Global prototypes (kept local; WP1 headers are frozen). */
void qca_gcc_uniphy_port_clock_set(int uniphy, int port, int enable);
void qca_gcc_mac_port_clock_set(int port, int enable);
void ssdk_port_speed_clock_set(int port, unsigned long rate);
void ssdk_uniphy_raw_clock_reset(u32 uniphy);
void ssdk_uniphy_raw_clock_set(u32 uniphy, u32 dir, unsigned long rate);
void alder_uniphy_raw_clocks_enable(u32 uniphy, int enable);
void ssdk_gcc_uniphy_sys_set(u32 uniphy, int param);
void gcc_port_speed_clock_set(u32 port, u32 speed);

/* --------------------------------------------------------- clk provider */

static unsigned long
uniphy_clks_recalc_rate(struct clk_hw *hw, unsigned long parent_rate)
{
	struct alder_uniphy_clk *c = container_of(hw, struct alder_uniphy_clk, hw);

	(void)parent_rate;
	return c->rate;
}

/*
 * Vendor 0x112f98.  The vendor 5.6.3 kernel carries the modern
 * struct clk_rate_request API (QSDK backport); 6.18 has the same shape.
 */
static int uniphy_clks_determine_rate(struct clk_hw *hw,
				      struct clk_rate_request *req)
{
	(void)hw;
	req->rate = (req->rate < (ALDER_CLK_125M + 1)) ?
			ALDER_CLK_125M : ALDER_CLK_312M5;
	return 0;
}

static int uniphy_clks_set_rate(struct clk_hw *hw, unsigned long rate,
				unsigned long parent_rate)
{
	struct alder_uniphy_clk *c = container_of(hw, struct alder_uniphy_clk, hw);

	(void)parent_rate;
	if (rate != ALDER_CLK_125M && rate != ALDER_CLK_312M5)
		return -EINVAL;
	c->rate = rate;
	return 0;
}

static const struct clk_ops alder_uniphy_clk_ops = {
	.recalc_rate	= uniphy_clks_recalc_rate,
	.determine_rate	= uniphy_clks_determine_rate,
	.set_rate	= uniphy_clks_set_rate,
};

/* ------------------------------------------------------------- helpers */

/* Vendor FUN_00112ff0: clk_prepare() + clk_enable(), unprepare on failure. */
static int alder_clk_prepare_enable(struct clk *clk)
{
	int ret;

	if (IS_ERR_OR_NULL(clk))
		return -ENODEV;
	ret = clk_prepare(clk);
	if (ret)
		return ret;
	ret = clk_enable(clk);
	if (ret)
		clk_unprepare(clk);
	return ret;
}

static struct clk *alder_uniphy_gcc_clk(u32 uniphy, u32 is_tx)
{
	struct clk *clk;

	if (uniphy >= ALDER_UNIPHY_CLK_NUM / 2)
		return NULL;
	clk = alder_uniphy_clks[uniphy * 2 + is_tx].hw.clk;
	/* 6.18: safety guard; the vendor dereferences unconditionally. */
	return IS_ERR_OR_NULL(clk) ? NULL : clk;
}

/* Vendor FUN_00113030: enable/disable one of the 28 NSS port clocks. */
static void alder_uniphy_clock_enable(u32 idx, int enable)
{
	struct clk *clk;

	if (idx >= ALDER_NSS_CLK_NUM)
		return;
	clk = alder_nss_clks[idx];
	if (IS_ERR_OR_NULL(clk)) {
		alder_pr_err("Uniphy port CLK %u not found!", idx);
		return;
	}
	if (enable) {
		alder_clk_prepare_enable(clk);
		return;
	}
	if (clk_hw_is_prepared(__clk_get_hw(clk))) {
		clk_disable(clk);
		clk_unprepare(clk);
	}
}

/* Vendor FUN_00113150: clk_set_rate() on one of the 28 NSS port clocks. */
static void alder_uniphy_clock_rate_set(u32 idx, unsigned long rate)
{
	struct clk *clk;

	if (idx < ALDER_NSS_CLK_NUM)
		clk = alder_nss_clks[idx];
	else
		clk = NULL;
	if (!IS_ERR_OR_NULL(clk) && rate != 0) {
		if (clk_set_rate(clk, rate) == 0)
			return;
	}
	alder_pr_err("Uniphy CLK %u set rate %lu fail!", idx, rate);
}

/*
 * Vendor FUN_001130b0: route nss_port5_{rx,tx}_clk_src (indices 26/27)
 * from either uniphy1's gcc clocks (uVar2 = 1) or uniphy0's (uVar2 = 0).
 * Called as port5_clock_parent_set(-1) at the end of ssdk_clock_init and
 * as port5_clock_parent_set(1) when port 5 changes speed.
 */
static void alder_port5_clock_parent_set(int select)
{
	u32 base;
	int i;

	if (select == -1)
		base = (uniphy_mac_mode(1) != ALDER_MAC_MODE_NONE) ? 2 : 0;
	else
		base = (u32)select * 2;

	for (i = 0; i < 2; i++) {
		struct clk *parent = alder_uniphy_clks[base + i].hw.clk;

		/* 6.18: guard; vendor passes ERR_PTR to clk_set_parent(). */
		if (IS_ERR_OR_NULL(parent) ||
		    IS_ERR_OR_NULL(alder_nss_clks[26 + i])) {
			alder_pr_err("CLK set parent fail!");
			continue;
		}
		if (clk_set_parent(alder_nss_clks[26 + i], parent))
			alder_pr_err("CLK set parent fail!");
	}
}

/* ------------------------------------------------ exported clock setters */

/*
 * Vendor qca_gcc_uniphy_port_clock_set 0x1131b8.
 * Note the vendor uses the *nss/uniphy port* clock indices, not the raw
 * uniphy gcc clocks: IPQ9574 uniphy1 owns indices 0x14/0x15, uniphy2 0x18/0x19
 * and uniphy0 uses 0x0c/0x0d for port 1 and port*2+10/11 for ports 2..4.
 */
void qca_gcc_uniphy_port_clock_set(int uniphy, int port, int enable)
{
	int a, b;

	if (uniphy == 1) {
		if (!(g_board_info & ALDER_BOARD_IPQ9574)) {
			a = 0x16;
			b = 0x17;
		} else {
			a = 0x14;
			b = 0x15;
		}
	} else if (uniphy == 2) {
		a = 0x18;
		b = 0x19;
	} else if (uniphy == 0 && (unsigned int)(port - 1) < 4) {
		if ((unsigned int)(port - 2) < 3) {
			a = port * 2 + 10;
			b = port * 2 + 11;
		} else {
			a = 0x0c;
			b = 0x0d;
		}
	} else {
		alder_pr_err("Invalid: Uniphy%d Port%d en:%d", uniphy, port,
			     enable);
		return;
	}
	alder_uniphy_clock_enable(a, enable);
	alder_uniphy_clock_enable(b, enable);
}

/* Vendor qca_gcc_mac_port_clock_set 0x113280. */
void qca_gcc_mac_port_clock_set(int port, int enable)
{
	if ((unsigned int)(port - 1) >= 6)
		return;
	alder_uniphy_clock_enable((port - 1) * 2, enable);
	alder_uniphy_clock_enable(port * 2 - 1, enable);
}

/* Vendor ssdk_port_speed_clock_set 0x1132c0. */
void ssdk_port_speed_clock_set(int port, unsigned long rate)
{
	if ((unsigned int)(port - 1) > 5)
		return;
	alder_uniphy_clock_rate_set((port - 1) * 2, rate);
	alder_uniphy_clock_rate_set(port * 2 - 1, rate);
	if (port == 5 && uniphy_mac_mode(1) != ALDER_MAC_MODE_NONE)
		alder_port5_clock_parent_set(1);
}

/* Vendor ssdk_uniphy_raw_clock_reset 0x113334. */
void ssdk_uniphy_raw_clock_reset(u32 uniphy)
{
	struct clk *clk;

	if (uniphy >= ipq->uniphy_num)
		return;
	clk = alder_uniphy_gcc_clk(uniphy, 0);
	if (IS_ERR_OR_NULL(clk) || clk_set_rate(clk, ALDER_CLK_125M))
		alder_pr_err("Uniphy raw CLK %u reset fail!", uniphy * 2);
	clk = alder_uniphy_gcc_clk(uniphy, 1);
	if (IS_ERR_OR_NULL(clk) || clk_set_rate(clk, ALDER_CLK_125M))
		alder_pr_err("Uniphy raw CLK %u reset fail!", uniphy * 2 + 1);
}

/* Vendor ssdk_uniphy_raw_clock_set 0x1133f0 (dir 0 = rx, 1 = tx). */
void ssdk_uniphy_raw_clock_set(u32 uniphy, u32 dir, unsigned long rate)
{
	struct clk *clk;

	if (uniphy >= ipq->uniphy_num || dir > 1 ||
	    (rate != ALDER_CLK_125M && rate != ALDER_CLK_312M5)) {
		alder_pr_err("args: uniphy%u, dir=%u", uniphy, dir);
		return;
	}
	clk = alder_uniphy_gcc_clk(uniphy, dir);
	if (IS_ERR_OR_NULL(clk)) {
		alder_pr_err("Uniphy%u raw CLK %u set rate %lu fail!",
			     uniphy, uniphy * 2 + dir, rate);
		return;
	}
	clk_get_rate(clk);	/* vendor reads the rate and discards it */

	if ((g_board_info & ALDER_BOARD_IPQ9574) && uniphy == 1)
		alder_uniphy_clock_rate_set((dir != 0) + 8, ALDER_CLK_24M);

	if (clk_set_rate(clk, rate))
		alder_pr_err("Uniphy%u raw CLK %u set rate %lu fail!",
			     uniphy, uniphy * 2 + dir, rate);

	if (g_board_info & ALDER_BOARD_IPQ9574) {
		bool cond;

		if (uniphy == 0)
			cond = (uniphy_mac_mode(1) == ALDER_MAC_MODE_NONE);
		else
			cond = (uniphy == 1);
		if (cond && IS_ERR_OR_NULL(alder_nss_clks[dir + 26])) {
			alder_pr_err("CLK set parent fail!");
		} else if (cond &&
			   clk_set_parent(alder_nss_clks[dir + 26], clk)) {
			alder_pr_err("CLK set parent fail!");
		}
	}
}

/* Vendor uniphy_raw_clocks_enable 0x113580 (called from alder_uniphy.c). */
void alder_uniphy_raw_clocks_enable(u32 uniphy, int enable)
{
	struct clk *clk0, *clk1;
	int ret = 0;

	if (uniphy >= ipq->uniphy_num)
		return;
	clk0 = alder_uniphy_gcc_clk(uniphy, 0);
	clk1 = alder_uniphy_gcc_clk(uniphy, 1);

	if (!enable) {
		if (!IS_ERR_OR_NULL(clk0) &&
		    clk_hw_is_prepared(__clk_get_hw(clk0))) {
			clk_disable(clk0);
			clk_unprepare(clk0);
		}
		if (!IS_ERR_OR_NULL(clk1) &&
		    clk_hw_is_prepared(__clk_get_hw(clk1))) {
			clk_disable(clk1);
			clk_unprepare(clk1);
		}
		return;
	}
	ret = alder_clk_prepare_enable(clk0);
	ret |= alder_clk_prepare_enable(clk1);
	if (ret)
		alder_pr_err("failed enable uniphy%u raw CLKs", uniphy);
}

/*
 * Vendor ssdk_gcc_uniphy_sys_set 0x113938.
 * Resets the uniphy sys/soft reset lines in reverse array order.
 * Tables decoded from .rodata:
 *	IPQ9574: first = {0,2,4}[uniphy], extra = {10,11,12}[uniphy]
 *	IPQ5332: {0x0f,0x10} / {0x11,0x12} pairs
 */
void ssdk_gcc_uniphy_sys_set(u32 uniphy, int param)
{
	u32 local[6];
	u32 n;
	u32 i;

	if (uniphy >= ipq->uniphy_num)
		return;

	if (!(g_board_info & ALDER_BOARD_IPQ5332)) {
		static const u32 first[3] = { 0, 2, 4 };
		static const u32 extra[3] = { 10, 11, 12 };
		u8 m0, m1;

		local[0] = first[uniphy];
		m0 = uniphy_mac_mode(0);
		m1 = uniphy_mac_mode(1);
		n = 1;
		if (uniphy == 1 && (m0 == 0 || m0 == 0x13))
			n = (m1 != ALDER_MAC_MODE_NONE);
		if (m0 == ALDER_MAC_MODE_NONE && uniphy == 0 &&
		    m1 != ALDER_MAC_MODE_NONE) {
			local[n - 1] = 6;
			local[n] = 7;
			i = n + 3;
			local[n + 1] = 8;
			local[n + 2] = 9;
			n = i;
		}
		local[n] = extra[uniphy];
	} else {
		static const u32 miami_pair[6] = {
			0x0f, 0x10, 0x11, 0x12, 0x00, 0x02
		};

		n = 2;
		local[0] = miami_pair[uniphy * 2];
		local[1] = miami_pair[uniphy * 2 + 1];
		local[2] = 0;	/* overwritten below, vendor does the same */
	}

	/* local[n] is the extra index; walk backwards to local[0]. */
	for (i = n + 1; i-- > 0;)
		ssdk_uniphy_reset(local[i], param == 0);
}

/* Vendor speed wrappers 0x113a88..0x113b78. */
static void __maybe_unused sgmiiplus_speed_clock_set(int port)
{
	ssdk_port_speed_clock_set(port, ALDER_CLK_312M5);
}

static void sgmii_speed_clock_set(int port, u32 speed)
{
	unsigned long rate;

	if (speed == 1000)
		rate = ALDER_CLK_125M;
	else if (speed > 1000)
		return;
	else if (speed == 10)
		rate = 2500000;
	else if (speed == 100)
		rate = 25000000;
	else
		return;
	ssdk_port_speed_clock_set(port, rate);
}

static void __maybe_unused pqsgmii_speed_clock_set(int port, u32 speed)
{
	sgmii_speed_clock_set(port, speed);
}

static void usxgmii_speed_clock_set(int port, u32 speed)
{
	unsigned long rate;

	switch (speed) {
	case 10000:
		rate = ALDER_CLK_312M5;
		break;
	case 5000:
		rate = 156250000;
		break;
	case 2500:
		rate = 78125000;
		break;
	case 1000:
		rate = ALDER_CLK_125M;
		break;
	case 10:
		rate = 1250000;
		break;
	case 100:
		rate = 12500000;
		break;
	default:
		return;
	}
	ssdk_port_speed_clock_set(port, rate);
}

/* Vendor gcc_port_speed_clock_set 0x113b78. */
void gcc_port_speed_clock_set(u32 port, u32 speed)
{
	u8 mode = uniphy_mac_mode_by_port(port);
	u32 sel = (u32)(mode - 8) & 0xff;

	if (sel < 0xe) {
		u32 bit = 1u << sel;

		if (bit & 0x1889) {
			sgmii_speed_clock_set(port, speed);
			return;
		}
		if (bit & 0x2060) {
			usxgmii_speed_clock_set(port, speed);
			return;
		}
		if (sel == 4) {		/* mode 0x0c */
			ssdk_port_speed_clock_set(port, ALDER_CLK_312M5);
			return;
		}
	}
	alder_pr_err("Unknown uniphy mode %d for phy port %u!", mode, port);
}

/* ---------------------------------------------------------------- init */

/*
 * Vendor ssdk_clock_init 0x113748.
 *
 * 1. program the 12 ess-switch clocks (uniphy ones only when the uniphy has
 *    a mac mode),
 * 2. program the 14 port-mac/PPE clocks to 353 MHz (Miami skips indices 2..5),
 * 3. register 6 (IPQ9574) or 4 uniphy gcc clocks,
 * 4. look up and enable the 28 NSS/uniphy port clocks, skipping the raw
 *    uniphy1/2 rows on IPQ9574 and applying the Miami bitmap 0xc0300f,
 * 5. on IPQ9574, set the nss_port5_*_clk_src parents.
 */
int ssdk_clock_init(void)
{
	struct device_node *node;
	struct clk *clk;
	u32 i, n;

	node = dts_of_find_node_by_name(0, "ess-switch");
	if (!node)
		return -ENODEV;

	for (i = 0; i < ALDER_ESS_CLK_NUM; i++) {
		const struct alder_ess_clk_entry *e = &alder_ess_clks[i];

		if ((e->flags & 0x10) &&
		    ((e->flags & 3) >= ipq->uniphy_num ||
		     uniphy_mac_mode(e->flags & 3) == ALDER_MAC_MODE_NONE))
			continue;
		ssdk_clock_rate_set_and_enable(node, e->name, e->rate);
	}

	for (i = 0; i < ALDER_MAC_CLK_NUM; i++) {
		if ((g_board_info & ALDER_BOARD_IPQ5332) &&
		    ((0x3cUL >> i) & 1))
			continue;
		ssdk_clock_rate_set_and_enable(node, alder_mac_clks[i],
					       ALDER_CLK_353M);
	}

	n = (g_board_info & ALDER_BOARD_IPQ9574) ? 6 : 4;
	for (i = 0; i < n; i++) {
		struct alder_uniphy_clk *c = &alder_uniphy_clks[i];

		c->uniphy = i / 2;
		c->is_tx = i & 1;
		c->rate = ALDER_CLK_125M;
		c->init.name = alder_uniphy_clk_names[i];
		c->init.ops = &alder_uniphy_clk_ops;
		c->init.num_parents = 0;
		c->init.flags = 0;
		c->hw.init = &c->init;
		clk = clk_register(NULL, &c->hw);
		if (IS_ERR_OR_NULL(clk))
			alder_pr_err("CLK register %u fail!", i);
	}

	for (i = 0; i < ALDER_NSS_CLK_NUM; i++) {
		if ((g_board_info & ALDER_BOARD_IPQ9574) &&
		    (1 < (u32)(i - 0x16)))
			continue;
		if ((g_board_info & ALDER_BOARD_IPQ5332) &&
		    !((0xc0300fUL >> i) & 1))
			continue;
		clk = dts_of_clk_get_by_name(0, node, alder_nss_clk_names[i]);
		alder_nss_clks[i] = clk;
		if (1 < (u32)(i - 0x1a))
			alder_uniphy_clock_enable(i, 1);
	}

	if (g_board_info & ALDER_BOARD_IPQ9574)
		alder_port5_clock_parent_set(-1);

	of_node_put(node);
	return 0;
}

/*
 * Vendor ssdk_clock_rate_set_and_enable 0x113688.
 *
 * 6.18: the frozen WP1 prototype returns int; the vendor returns the clk
 * pointer (callers ignore it).  We return 0 on success, -ENODEV when the
 * clock is absent.
 */
int ssdk_clock_rate_set_and_enable(struct device_node *node,
				   const char *clk_name, unsigned long rate)
{
	struct clk *clk;
	int ret;

	clk = dts_of_clk_get_by_name(0, node, clk_name);
	if (IS_ERR_OR_NULL(clk)) {
		alder_pr_err("Failed to get CLK %s!", clk_name);
		return -ENODEV;
	}
	if (rate != 0) {
		ret = clk_set_rate(clk, rate);
		if (ret)
			alder_pr_err("CLK %s set rate %lu failed %d!",
				     clk_name, rate, ret);
	}
	ret = alder_clk_prepare_enable(clk);
	if (ret)
		alder_pr_err("CLK %s enable failed %d!", clk_name, ret);
	return ret;
}
