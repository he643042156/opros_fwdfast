// SPDX-License-Identifier: GPL-2.0
/*
 * alder_uniphy.c - UNIPHY bring-up, MAC-mode selection and resets for
 *                  MikroTik alder_eth (IPQ9574 "Alder" / IPQ5332 "Miami").
 *
 * Vendor: alder_eth.ko 7.26beta7 (Linux 5.6.3), Ghidra image base 0x100000.
 * Host:   Linux 6.18.60.
 *
 * Function map (vendor address):
 *	uniphy_init			0x112698
 *	uniphy_mac_mode_init		0x1123a4
 *	cfg_port_from_uniphy_mac_mode	0x1124f0
 *	uniphy_mac_mode			0x113fb4
 *	uniphy_mac_mode_set		0x113f40
 *	uniphy_mac_mode_by_port		0x1140f0
 *	uniphy_mode_and_ppe_port_reinit	0x113f70
 *	FUN_00112bc8 (afe reg field RMW)	0x112bc8
 *	afe_common_settings		0x112d38
 *	FUN_00113c20/13c40/13d34/13da8/13e2c/13e54
 *	FUN_00113fe0/114068 (port reg rd/wr)	0x113fe0/0x114068
 *	disable_10g_r			0x114100
 *	_adpt_hppe_uniphy_10g_r_mode_set	0x114124
 *	__adpt_hppe_uniphy_10g_r_linkup	0x114280
 *	__adpt_hppe_uniphy_uxgmii_mode_set	0x114310
 *	__adpt_hppe_uniphy_usxgmii_mode_set	0x114730
 *	uniphy_sgmii_link_status	0x1149b0
 *	uniphy_usxgmii_autoneg_completed 0x114a14
 *	uniphy_usxgmii_speed_set	0x114bb8
 *	uniphy_usxgmii_duplex_set	0x114cc0
 *	uniphy_speed_force_mode_set/get	0x114d30/0x115170
 *	__adpt_hppe_uniphy_sgmii_mode_set	0x114d6c
 *	__adpt_hppe_uniphy_sgmiiplus_mode_set 0x114ff0
 *	FUN_00115188 (reset toggle)	0x115188
 *	FUN_00115280 (port mac reset)	0x115280
 *	FUN_001154b8 (uniphy port adapter reset) 0x1154b8
 *	ssdk_uniphy_reset		0x115510
 *	misc_resets			0x1155e0
 *	ssdk_port_mac_clock_reset	0x1156d8
 *	uniphy_port_adapter_reset	0x115708
 *
 * Vendor behaviour is authoritative.  6.18 substitutions are marked
 * "6.18:" and listed in NOTES_WP3.md.
 *
 * Cross-work-package symbols (implemented by WP2/WP4/WP5):
 *	qca_uniphy_reg_read/write		WP5 alder_sfp.c
 *	adpt_hppe_port_get_by_uniphy, ppe_port_reinit	WP4
 *	qca808x_phy_* / FUN_00107b*		WP2 / WP4
 *	qca8084_phy_interface_set_mode		WP2
 * This file deliberately folds the two trivial helpers FUN_001121e0
 * (be32_to_cpu) and FUN_001121e8 (nsscc writel) inline instead of calling
 * the sfp-cluster copies; see NOTES_WP3.md overlap section.
 */
#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/types.h>
#include <linux/io.h>
#include <linux/delay.h>
#include <linux/of.h>
#include <linux/of_address.h>
#include <linux/byteorder/generic.h>
#include <linux/clk.h>
#include <linux/err.h>
#include <linux/string.h>
#include <asm/barrier.h>

#include "alder_eth.h"
#include "alder_phy.h"
#include "alder_uniphy.h"

/* ------------------------------------------------ cross-WP declarations */

u32 qca_uniphy_reg_read(u32 uniphy, u32 offset);
void qca_uniphy_reg_write(u32 uniphy, u32 offset, u32 value);

u32 adpt_hppe_port_get_by_uniphy(u32 uniphy, u32 port);
void ppe_port_reinit(u32 port_id);

u16 qca808x_phy_mmd_read(u32 phy_addr, u32 mmd, u32 reg);
void qca808x_phy_modify_mmd(u32 phy_addr, u32 mmd, u32 reg, u16 mask,
			    u16 val);
void qca808x_phy_modify_mii(u32 phy_addr, u32 reg, u16 mask, u16 val);
void qca808x_phy_reset(u32 phy_addr);
int qca808x_phy_fix_get_status(u32 phy_addr, int *status);
int qca8084_phy_interface_set_mode(u32 port, u32 mode);

u16 FUN_00107b58(u32 mmd, u32 reg);
void FUN_00107b7c(u32 mmd, u32 reg, u16 val);
void FUN_00107bbc(u32 mmd, u32 reg, u16 mask, u16 val);
void FUN_00107bf8(u32 port, u32 reg, u16 mask, u16 val);

/* Defined in alder_clk.c. */
void qca_gcc_uniphy_port_clock_set(int uniphy, int port, int enable);
void ssdk_port_speed_clock_set(int port, unsigned long rate);
void ssdk_uniphy_raw_clock_reset(u32 uniphy);
void ssdk_uniphy_raw_clock_set(u32 uniphy, u32 dir, unsigned long rate);
void alder_uniphy_raw_clocks_enable(u32 uniphy, int enable);

/* Global prototypes (kept local; WP1 headers are frozen). */
void ssdk_uniphy_reset(u32 uniphy, int assert);
void ssdk_gcc_uniphy_sys_set(u32 uniphy, int param);
void qca_gcc_mac_port_clock_set(int port, int enable);
void gcc_port_speed_clock_set(u32 port, u32 speed);
void misc_resets(u32 mode);
void ssdk_port_mac_clock_reset(u32 port);
void uniphy_port_adapter_reset(int port);
u32 __adpt_hppe_uniphy_10g_r_linkup(u32 uniphy, u64 flags);
void disable_10g_r(u32 uniphy);
u32 uniphy_sgmii_link_status(u32 uniphy, u32 *out);
void uniphy_usxgmii_autoneg_completed(int port);
void uniphy_usxgmii_speed_set(u32 port, u32 speed);
void uniphy_usxgmii_duplex_set(u32 port, int duplex);
void uniphy_speed_force_mode_set(u32 uniphy, int enable);
u32 uniphy_speed_force_mode_get(u32 uniphy);

/* Forward declarations for the mode setters used by uniphy_mac_mode_init. */
static void __adpt_hppe_uniphy_sgmii_mode_set(u32 uniphy, u32 mode);
static void __adpt_hppe_uniphy_sgmiiplus_mode_set(u32 uniphy);
static void _adpt_hppe_uniphy_10g_r_mode_set(u32 uniphy);
static void __adpt_hppe_uniphy_uxgmii_mode_set(u32 uniphy, u32 mode);
static void __adpt_hppe_uniphy_usxgmii_mode_set(u32 uniphy);

/* Vendor MPPE state saved across afe_common_settings (bss DAT_0013dfdc). */
static u32 alder_uniphy_saved_7d8;

/* ------------------------------------------------------------- helpers */

/*
 * Vendor glb.port[] is reached as (glb+0x18) + (port_id-1)*8 and the code
 * occasionally indexes port_id 0, which lands on the aliased header slot
 * glb+0x10.  Reproduce that mapping without out-of-bounds C indexing.
 */
static u64 alder_glb_port_raw(int idx)
{
	if (idx < 0)
		return glb.port_zero.raw;
	if (idx < 6)
		return glb.port[idx].raw;
	return 0;
}

static u8 *alder_glb_port_state(int idx)
{
	if (idx < 0)
		return &glb.port_zero.state;
	if (idx < 6)
		return &glb.port[idx].state;
	return &glb.port_zero.state;
}

/* Vendor FUN_001121e8: write a nsscc register with the vendor barriers. */
static void alder_nsscc_write(u32 offset, u32 val)
{
	dmb(oshst);
	writel(val, g_ioregs.nsscc_base + offset);
	dsb(st);
}

static u32 alder_nsscc_read(u32 offset)
{
	u32 val;

	dmb(oshld);
	val = readl(g_ioregs.nsscc_base + offset);
	return val;
}

/* Vendor FUN_001121e0 folded in: DT cells are big-endian. */
static int alder_of_read_reg_raw(struct device_node *np, u64 *base, u64 *size)
{
	int len = 0;
	const __be32 *p = dts_of_get_property(0, np, "reg", &len);

	if (!p || len < 8)
		return -EINVAL;
	*base = be32_to_cpu(p[0]);
	*size = be32_to_cpu(p[1]);
	return 0;
}

/* ------------------------------------------------------------ mac modes */

u8 uniphy_mac_mode(int uniphy)
{
	if (uniphy >= 0 && uniphy < 3)
		return glb.switch_mac_mode[uniphy];
	return ALDER_MAC_MODE_NONE;
}

int uniphy_mac_mode_set(u32 uniphy, u8 mode)
{
	if (uniphy < 3) {
		glb.switch_mac_mode[uniphy] = mode;
		return 0;
	}
	return -EINVAL;
}

u8 uniphy_mac_mode_by_port(int port_id)
{
	return uniphy_mac_mode(port_id_to_uniphy_index(port_id));
}

/* Vendor FUN_00113c20. */
static bool FUN_00113c20(u32 uniphy)
{
	return (g_board_info & ALDER_BOARD_IPQ9574) && uniphy == 0;
}

/* --------------------------------------------------------------- init */

int uniphy_init(void)
{
	struct device_node *np;
	u64 phys, size;
	u32 val;
	char name[32];
	int i;

	g_ioregs.field_50 = 0x01800000;

	np = dts_of_find_node_by_name(0, "ess-uniphy");
	if (!np)
		return -ENODEV;
	if (alder_of_read_reg_raw(np, &phys, &size)) {
		of_node_put(np);
		return -ENODEV;
	}
	g_ioregs.uniphy_phys = phys;
	g_ioregs.uniphy_size = size;
	/* 6.18: __ioremap(prot) -> ioremap(); see NOTES_WP3.md. */
	g_ioregs.uniphy_base = ioremap(phys, size);
	of_node_put(np);
	if (!g_ioregs.uniphy_base) {
		alder_pr_err("uniphy ioremap failed");
		return -ENODEV;
	}

	np = dts_of_find_node_by_name(0, "nsscc");
	if (!np)
		return -ENODEV;
	if (alder_of_read_reg_raw(np, &phys, &size)) {
		of_node_put(np);
		return -ENODEV;
	}
	g_ioregs.nsscc_phys = phys;
	g_ioregs.nsscc_size = size;
	g_ioregs.nsscc_base = ioremap(phys, size);
	of_node_put(np);
	if (!g_ioregs.nsscc_base) {
		alder_pr_err("nsscc ioremap failed");
		return -ENODEV;
	}

	np = dts_of_find_node_by_name(0, "ess-switch");
	if (!np)
		return -ENODEV;
	if (alder_of_read_reg_raw(np, &phys, &size)) {
		of_node_put(np);
		return -ENODEV;
	}
	g_ioregs.ppe_phys = phys;
	g_ioregs.ppe_size = size;
	g_ioregs.ppe_base = ioremap(phys, size);
	if (!g_ioregs.ppe_base) {
		alder_pr_err("ppe ioremap failed");
		of_node_put(np);
		return -ENODEV;
	}

	for (i = 0; i < 3; i++) {
		snprintf(name, sizeof(name), "switch_mac_mode%c",
			 i == 0 ? '\0' : (char)('0' + i));
		if (dts_of_property_read_u32(0, np, name, &val))
			val = ALDER_MAC_MODE_NONE;
		glb.switch_mac_mode[i] = (u8)val;
	}

	glb.cmn_ahb_clk = dts_of_clk_get_by_name(0, np, "cmn_ahb_clk");
	if (IS_ERR_OR_NULL(glb.cmn_ahb_clk)) {
		alder_pr_err("cmn_ahb_clk CLK failed!");
		of_node_put(np);
		return -ENODEV;
	}

	ssdk_clock_init();

	/* Vendor: IPQ5332-only nsscc switch-core block programming. */
	if (g_board_info & ALDER_BOARD_IPQ5332) {
		u32 r[6];
		u32 t;

		for (i = 0; i < 6; i++)
			r[i] = alder_nsscc_read(0x450 + i * 4);

		alder_nsscc_write(0x454, (r[1] & 0xfffff8e0) | 0x301);
		alder_nsscc_write(0x458, r[2] & 0xfffffe00);
		alder_nsscc_write(0x450, r[0] | 1);
		t = (r[4] & 0xfffff8e0) | 0x401;
		alder_nsscc_write(0x460, t);
		alder_nsscc_write(0x464, r[5] & 0xfffffe00);
		alder_nsscc_write(0x45c, r[3] | 1);

		alder_mdelay(100);
		alder_nsscc_write(0x4b4, 1);
		alder_mdelay(100);
		alder_nsscc_write(0x4b8, 1);
		alder_mdelay(100);
	}

	if (dts_of_property_read_u32(0, np, "tm_tick_mode", &val) == 0)
		glb.tm_tick_mode = (u8)val;
	if (dts_of_property_read_u32(0, np, "bm_tick_mode", &val) == 0)
		glb.bm_tick_mode = (u8)val;

	{
		int len = 0;
		u32 trunk[6];

		if (dts_of_get_property(1, np, "trunk_ports", &len) &&
		    len != 0) {
			int count = len >> 2;

			if (count < 7) {
				dts_of_property_read_u32_array(0, np,
					"trunk_ports", trunk, count);
				for (i = 0; i < count; i++) {
					if (trunk[i] == 0 ||
					    trunk[i] > ipq->port_num) {
						alder_pr_err("trunk port %u is out of range!",
							     trunk[i]);
						continue;
					}
					glb.port[trunk[i] - 1].flags |= 1;
				}
			}
		}
	}

	if (dts_of_find_property(1, np, "acl-rfs", NULL))
		glb.acl_rfs = 1;

	for (i = 0; i < ipq->uniphy_num; i++)
		uniphy_mac_mode_init(i);
	for (i = 1; i <= ipq->port_num; i++)
		cfg_port_from_uniphy_mac_mode(i);

	of_node_put(np);
	return 0;
}

/* ------------------------------------------------------- mac mode setup */

void cfg_port_from_uniphy_mac_mode(int port_id)
{
	int u = (int)port_id_to_uniphy_index(port_id);
	u8 m0 = uniphy_mac_mode(0);
	u8 m;
	u8 st;
	u64 raw;

	*alder_glb_port_state(port_id - 1) = 0;

	switch (m0) {
	case 8:
	case 0xc:
	case 0xf:
	case 0x14:
		if (port_id == 1) {
			*alder_glb_port_state(0) = 1;
			if (m0 == 0xc &&
			    (g_board_info & ALDER_BOARD_IPQ5332))
				*alder_glb_port_state(0) = 2;
		}
		break;
	case 9:
	case 0x10:
		if (port_id == 2)
			*alder_glb_port_state(1) = 1;
		break;
	case 0xa:
	case 0x11:
		if (port_id == 5)
			*alder_glb_port_state(4) = 1;
		break;
	case 0xd:
	case 0xe:
		if (port_id == 1)
			*alder_glb_port_state(0) = 2;
		break;
	case 0x15:
	case 0x16:
		if ((unsigned int)(port_id - 1) < 4)
			*alder_glb_port_state(port_id - 1) = 2;
		break;
	}

	if (u != 0 && u != -1) {
		m = uniphy_mac_mode(u);
		if (m == 0x14) {
			st = 1;
		} else if (m > 0x14) {
			goto out;
		} else if (m == 0xf) {
			st = 1;
		} else if (m > 0xe) {
			goto out;
		} else if (m < 0xd) {
			if (m == 8)
				st = 1;
			else if (m != 0xc)
				goto out;
			else
				st = 2;
		} else {
			st = 2;	/* 0x0d, 0x0e */
		}
		*alder_glb_port_state(port_id - 1) = st;
	}
out:
	raw = alder_glb_port_raw(port_id - 1);
	alder_pr_info("SET: phy port %u%s, Uniphy%u, mode 0x%02x, type %u",
		      port_id, (raw >> 49 & 1) ? " (SFP)" : "", u,
		      uniphy_mac_mode(u), *alder_glb_port_state(port_id - 1));
}

/* Vendor 0x1132c0's port5 helper uses uniphy1's mode through this. */
void uniphy_mac_mode_init(int uniphy)
{
	u8 mode = uniphy_mac_mode(uniphy);
	unsigned long rate;

	if (mode > 0x17) {
		if (mode == ALDER_MAC_MODE_NONE)
			goto disable;
		goto unsupported;
	}
	if (mode < 8)
		goto unsupported;

	switch (mode) {
	case 8:
	case 0xf:
	case 0x14:
		__adpt_hppe_uniphy_sgmii_mode_set(uniphy, 0);
		rate = 125000000;
		goto set_clocks;
	case 9:
	case 0x10:
		__adpt_hppe_uniphy_sgmii_mode_set(uniphy, 1);
		rate = 125000000;
		goto set_clocks;
	case 10:
	case 0x11:
		__adpt_hppe_uniphy_sgmii_mode_set(uniphy, 4);
		rate = 125000000;
		goto set_clocks;
	case 0xc:
		__adpt_hppe_uniphy_sgmiiplus_mode_set(uniphy);
		break;
	case 0xd:
		__adpt_hppe_uniphy_usxgmii_mode_set(uniphy);
		break;
	case 0xe:
		_adpt_hppe_uniphy_10g_r_mode_set(uniphy);
		if (g_board_info & ALDER_BOARD_AL6011) {
			rate = (uniphy == 2) ? 125000000 : 312500000;
			goto set_clocks;
		}
		break;
	case 0x15:
	case 0x16:
	case 0x17:
		__adpt_hppe_uniphy_uxgmii_mode_set(uniphy, mode);
		break;
	}
	rate = 312500000;
set_clocks:
	ssdk_uniphy_raw_clock_set(uniphy, 0, rate);
	ssdk_uniphy_raw_clock_set(uniphy, 1, rate);
	alder_uniphy_raw_clocks_enable(uniphy, 1);
	return;

unsupported:
	alder_pr_err("Unsupported Uniphy%d mode 0x%02x!", uniphy, mode);
disable:
	alder_uniphy_raw_clocks_enable(uniphy, 0);
	ssdk_uniphy_raw_clock_reset(uniphy);
}

void uniphy_mode_and_ppe_port_reinit(u32 uniphy, char mode, u32 port_id)
{
	uniphy_mac_mode_set(uniphy, (u8)mode);
	uniphy_mac_mode_init(uniphy);
	if ((u8)mode != ALDER_MAC_MODE_NONE)
		cfg_port_from_uniphy_mac_mode(port_id);
	ppe_port_reinit(port_id);
}

/* -------------------------------------------------- afe register fields */

/* Vendor .rodata+0x22b4: register offsets for afe field selectors 0..5. */
static const u32 alder_afe_regs[6] = {
	0x024, 0x19c, 0x7c0, 0x7b0, 0x7c4, 0x7d8
};

/*
 * Vendor FUN_00112bc8: program one two/three-field afe register and report
 * whether it changed (1) or already matched (0).
 */
static int FUN_00112bc8(int sel, u32 uniphy, u32 desc[3])
{
	u32 off = alder_afe_regs[sel];
	u32 r = qca_uniphy_reg_read(uniphy, off);
	u32 v = desc[0];
	u32 old, f1, nv;
	bool same;

	switch (sel) {
	case 5:
		old = r & 0x7f;
		f1 = (r >> 8) & 0x7f;
		nv = (r & 0xffff0000) | (desc[2] & 0x7f) |
		     ((desc[1] & 0x7f) << 8) | ((v & 1) << 15) | (r & 0x80);
		same = ((r >> 15) & 1) == (v & 1) &&
		       f1 == (desc[1] & 0x7f) && old == (desc[2] & 0x7f);
		break;
	case 4:
		old = r & 0xf;
		f1 = (r >> 4) & 7;
		nv = (r & 0xffff0000) | (r & 0xffffe080) |
		     (desc[2] & 0xf) | ((desc[1] & 7) << 4) |
		     ((v & 0x1f) << 8);
		same = ((r >> 8) & 0x1f) == (v & 0x1f) &&
		       f1 == (desc[1] & 7) && old == (desc[2] & 0xf);
		break;
	case 3:
		nv = (r & 0xffff0000) | (r & 0xffffc080) |
		     (desc[1] & 0x7f) | ((v & 0x3f) << 8);
		same = ((r >> 8) & 0x3f) == (v & 0x3f) &&
		       (r & 0x7f) == (desc[1] & 0x7f);
		break;
	case 2:
		nv = (r & 0xffffff80) | (r & 0xf) | ((v & 7) << 4);
		same = ((r >> 4) & 7) == (v & 7);
		break;
	case 1:
		nv = (r & 0xffffffe0) | (r & 0xf) | ((v & 1) << 4);
		same = ((r >> 4) & 1) == (v & 1);
		break;
	default:	/* sel 0 */
		nv = (r & 0xffffff00) | (r & 0x3f) | ((v & 3) << 6);
		same = ((r >> 6) & 3) == (v & 3);
		break;
	}
	if (same)
		return 0;
	qca_uniphy_reg_write(uniphy, off, nv);
	qca_uniphy_reg_read(uniphy, off);
	return 1;
}

/*
 * Vendor afe_common_settings 0x112d38.
 * Only runs on IPQ9574 + board bit2 (AL660/QCA81xx port 6), on an SFP port
 * whose mux/mode nibble is non-zero.
 */
static void afe_common_settings(u32 uniphy)
{
	u32 d[3];
	u32 port;
	u64 raw;
	int sum;

	if ((~g_board_info) & 0x10000004)
		return;
	if (uniphy_mac_mode(uniphy) == ALDER_MAC_MODE_NONE)
		return;
	port = adpt_hppe_port_get_by_uniphy(uniphy, 0);
	if (!port)
		return;
	raw = alder_glb_port_raw((int)port - 1);
	if (!(raw >> 49 & 1))
		return;

	if (((raw >> 52) & 3) - 1 < 2) {
		d[0] = 0; d[1] = 0; d[2] = 0;
		sum = FUN_00112bc8(0, uniphy, d);
		d[0] = 1;
		sum += FUN_00112bc8(1, uniphy, d);
		d[0] = 0;
		sum += FUN_00112bc8(2, uniphy, d);
		d[0] = 0; d[1] = 0x3f; d[2] = 0;
		sum += FUN_00112bc8(3, uniphy, d);
		d[0] = 0x1d; d[1] = 7; d[2] = 0xf;
		sum += FUN_00112bc8(4, uniphy, d);
		if (alder_uniphy_saved_7d8 == 0)
			alder_uniphy_saved_7d8 =
				qca_uniphy_reg_read(uniphy, 0x7d8);
		d[0] = 1; d[1] = 0x3a; d[2] = 0x3f;
		sum += FUN_00112bc8(5, uniphy, d);
	} else {
		d[0] = 1; d[1] = 0; d[2] = 0;
		sum = FUN_00112bc8(0, uniphy, d);
		d[0] = 0;
		sum += FUN_00112bc8(1, uniphy, d);
		d[0] = 3;
		sum += FUN_00112bc8(2, uniphy, d);
		d[0] = 0xa; d[1] = 0x28; d[2] = 0;
		sum += FUN_00112bc8(3, uniphy, d);
		d[0] = 0xf; d[1] = 4; d[2] = 4;
		sum += FUN_00112bc8(4, uniphy, d);
		if (alder_uniphy_saved_7d8 != 0) {
			qca_uniphy_reg_write(uniphy, 0x7d8,
					     alder_uniphy_saved_7d8);
			msleep(100);
			return;
		}
		alder_uniphy_saved_7d8 = qca_uniphy_reg_read(uniphy, 0x7d8);
	}
	if (sum != 0)
		msleep(100);
}

/* ------------------------------------------------------ small helpers */

/* Vendor FUN_00113c40: XPCS 2.5G misc programming. */
static void FUN_00113c40(u32 uniphy)
{
	u32 v;

	v = qca_uniphy_reg_read(uniphy, 0x38006);
	qca_uniphy_reg_write(uniphy, 0x38006, (v & 0xfffff0bf) | 0x140);
	v = qca_uniphy_reg_read(uniphy, 0x38008);
	qca_uniphy_reg_write(uniphy, 0x38008, (v & 0xffffe000) | 0x16ca);
	v = qca_uniphy_reg_read(uniphy, 0x38009);
	qca_uniphy_reg_write(uniphy, 0x38009, (v & 0xffffc000) | 0x1cc8);
	v = qca_uniphy_reg_read(uniphy, 0x3800b);
	qca_uniphy_reg_write(uniphy, 0x3800b, v | 0x101);
	v = qca_uniphy_reg_read(uniphy, 0x38006);
	qca_uniphy_reg_write(uniphy, 0x38006, v | 3);
}

/* Vendor FUN_00113d34: uniphy calibration restart (Miami). */
static void FUN_00113d34(u32 uniphy)
{
	u32 v;

	if (uniphy >= 2) {
		alder_pr_err("MPPE. Uniphy%u out of range!", uniphy);
		return;
	}
	v = qca_uniphy_reg_read(uniphy, 0xb4);
	qca_uniphy_reg_write(uniphy, 0xb4, v | 0x4000);
	msleep(10);
	qca_uniphy_reg_write(uniphy, 0xb4, v & 0xffffbfff);
	msleep(10);
}

/* Vendor FUN_00113da8: uniphy soft/sys reset pair. */
static void FUN_00113da8(u32 uniphy)
{
	u32 a, b;

	if (uniphy > 2)
		return;
	switch (uniphy) {
	case 0:	a = 10; b = 0; break;
	case 1:	a = 11; b = 2; break;
	default:a = 12; b = 4; break;
	}
	ssdk_uniphy_reset(a, 1);
	ssdk_uniphy_reset(b, 1);
	msleep(100);
	ssdk_uniphy_reset(a, 0);
	ssdk_uniphy_reset(b, 0);
	msleep(100);
}

/* Vendor FUN_00113e2c: reset uniphy*2+1 and wait 100 ms. */
static void FUN_00113e2c(u32 uniphy, int assert)
{
	if (uniphy < 3) {
		ssdk_uniphy_reset(uniphy * 2 + 1, assert);
		msleep(100);
	}
}

/* Vendor FUN_00113e54: afe settings + 200 ms calibration poll on 0x1e0/7. */
static void FUN_00113e54(u32 uniphy)
{
	int i;

	afe_common_settings(uniphy);
	for (i = 0; i < 200; i++) {
		u32 v;

		alder_mdelay(1);
		v = qca_uniphy_reg_read(uniphy, 0x1e0);
		if ((v >> 7) & 1)
			return;
	}
	alder_pr_err("Uniphy%u calibration time out", uniphy);
}

/* Vendor FUN_00113fe0: read the per-port PCS register. */
static u32 FUN_00113fe0(u32 uniphy, int port)
{
	u32 off;

	if (port == 1 || (unsigned int)(port - 5) < 2) {
		off = 0x1f0000;
	} else {
		if (!(g_board_info & ALDER_BOARD_IPQ9574))
			return 0;
		if (((uniphy_mac_mode(uniphy) - 0x15) & 0xff) > 1 ||
		    (unsigned int)(port - 2) > 2)
			return 0;
		off = port * 0x10000 + 0x180000;
	}
	return qca_uniphy_reg_read(uniphy, off);
}

/* Vendor FUN_00114068: write the per-port PCS register. */
static void FUN_00114068(u32 uniphy, int port, u32 val)
{
	u32 off;

	if (port == 1 || (unsigned int)(port - 5) < 2) {
		off = 0x1f0000;
	} else {
		if (!(g_board_info & ALDER_BOARD_IPQ9574))
			return;
		if (((uniphy_mac_mode(uniphy) - 0x15) & 0xff) > 1 ||
		    (unsigned int)(port - 2) > 2)
			return;
		off = port * 0x10000 + 0x180000;
	}
	qca_uniphy_reg_write(uniphy, off, val);
}

/* ------------------------------------------------------ 10G-R and XPCS */

void disable_10g_r(u32 uniphy)
{
	FUN_00113e2c(uniphy, 1);
	qca_gcc_uniphy_port_clock_set(uniphy, 1, 0);
}

static void _adpt_hppe_uniphy_10g_r_mode_set(u32 uniphy)
{
	u32 v, u;
	u32 sel;
	u32 port;

	alder_pr_info("Uniphy%u setting mode 10GBASE-R...", uniphy);
	FUN_00113e2c(uniphy, 1);
	qca_gcc_uniphy_port_clock_set(uniphy, 1, 0);

	v = qca_uniphy_reg_read(uniphy, 0x46c);
	qca_uniphy_reg_write(uniphy, 0x46c,
		(v & 0xffff0000) | (v & 0xff) |
		((((v >> 8) & 0xe0) | 0x10) << 8));

	u = qca_uniphy_reg_read(uniphy, 0x570);
	if (!(g_board_info & ALDER_BOARD_IPQ9574)) {
		sel = 7;
	} else {
		port = adpt_hppe_port_get_by_uniphy(uniphy, 0);
		sel = (-(u32)((alder_glb_port_raw((int)port - 1) >> 49) & 1)) & 7;
	}
	qca_uniphy_reg_write(uniphy, 0x570,
		(u & 0xfffffe00) | (u & 0x3f) | (sel << 6));

	FUN_00113da8(uniphy);
	FUN_00113e54(uniphy);

	if (g_board_info & ALDER_BOARD_IPQ9574) {
		if (uniphy == 1)
			ssdk_port_speed_clock_set(5, 312500000);
		else if (uniphy == 2)
			ssdk_port_speed_clock_set(6, 312500000);
	}
	qca_gcc_uniphy_port_clock_set(uniphy, 1, 1);
	FUN_00113e2c(uniphy, 0);
	alder_pr_info("Uniphy%u mode 10GBASE-R", uniphy);
}

u32 __adpt_hppe_uniphy_10g_r_linkup(u32 uniphy, u64 flags)
{
	int i = (flags & 2) ? 0 : 200;
	u32 v;

	for (;;) {
		v = qca_uniphy_reg_read(uniphy, 0x30020);
		if ((v >> 12) & 1)
			return (v >> 12) & 1;
		if (i == 0) {
			if (!(flags & 1))
				alder_pr_err("timeout (Uniphy%u)", uniphy);
			return (v >> 12) & 1;
		}
		i--;
		alder_mdelay(1);
	}
}

static void __adpt_hppe_uniphy_uxgmii_mode_set(u32 uniphy, u32 mode)
{
	const char *name;
	u32 v;
	u32 n;

	name = (mode == 0x15) ? "UQXGMII" :
	       (mode == 0x16) ? "UDXGMII" :
	       (mode == 0x17) ? "UQXGMII_3CHANNELS" : NULL;
	if (!name) {
		alder_pr_err("Invalid mode (%u)", mode);
		return;
	}
	alder_pr_info("Uniphy%u setting mode %s...", uniphy, name);

	n = mdio_get_dev_count(0x4dd180);
	if (uniphy != 0 || n != 4)
		alder_pr_err("Expected Uniphy0 (%u) and 4 ports (%u) of '%s'",
			     uniphy, n, helper_switch_id_str(0x4dd180, NULL));

	qca_uniphy_reg_write(uniphy, 0x218, 0x70);
	qca_uniphy_reg_write(uniphy, 0x780, 0x2bf);
	msleep(200);
	qca_uniphy_reg_write(uniphy, 0x780, 0x2ff);
	msleep(200);
	for (v = 1; v < 5; v++)
		qca_gcc_uniphy_port_clock_set(uniphy, v, 0);
	FUN_00113e2c(uniphy, 1);

	v = qca_uniphy_reg_read(uniphy, 0x46c);
	qca_uniphy_reg_write(uniphy, 0x46c,
		(v & 0xffff0000) | (v & 0xe08e) | 0x1021);
	v = qca_uniphy_reg_read(uniphy, 0x584);
	qca_uniphy_reg_write(uniphy, 0x584, v | 1);

	FUN_00113da8(uniphy);
	FUN_00113e54(uniphy);

	for (v = 1; v < 5; v++)
		qca_gcc_uniphy_port_clock_set(uniphy, v, 1);
	FUN_00113e2c(uniphy, 0);
	__adpt_hppe_uniphy_10g_r_linkup(uniphy, 1);

	v = qca_uniphy_reg_read(uniphy, 0x38000);
	qca_uniphy_reg_write(uniphy, 0x38000, v | 0x200);

	v = qca_uniphy_reg_read(uniphy, 0x38007);
	if (mode == 0x15) {
		v = (v & 0xffffe000) | (v & 0x3ff) | 0x1400;
		n = qca_uniphy_reg_read(uniphy, 0x3800a);
		qca_uniphy_reg_write(uniphy, 0x3800a,
				     (n & 0xffff8000) | 0x6018);
	} else {
		n = (v >> 10) & 7;
		if (mode == 0x16)
			n = 3;
		v = (v & 0xffffe000) | (v & 0x3ff) | (n << 10);
	}
	qca_uniphy_reg_write(uniphy, 0x38007, v);

	v = qca_uniphy_reg_read(uniphy, 0x38000);
	qca_uniphy_reg_write(uniphy, 0x38000, v | 0x8000);

	v = qca_uniphy_reg_read(uniphy, 0x1f8001);
	v = (v & 0xffff0000) | (v & 0xffff) | 0x101;
	qca_uniphy_reg_write(uniphy, 0x1f8001, v);
	qca_uniphy_reg_write(uniphy, 0x1a8001, v);
	qca_uniphy_reg_write(uniphy, 0x1b8001, v);
	qca_uniphy_reg_write(uniphy, 0x1c8001, v);

	v = qca_uniphy_reg_read(uniphy, 0x1f8004);
	v |= 1;
	qca_uniphy_reg_write(uniphy, 0x1f8004, v);
	qca_uniphy_reg_write(uniphy, 0x1a8004, v);
	qca_uniphy_reg_write(uniphy, 0x1b8004, v);
	qca_uniphy_reg_write(uniphy, 0x1c8004, v);

	v = qca_uniphy_reg_read(uniphy, 0x1f0000);
	v = (v & 0xffff0000) | (v & 0xce9f) | 0x3140;
	qca_uniphy_reg_write(uniphy, 0x1f0000, v);
	qca_uniphy_reg_write(uniphy, 0x1a0000, v);
	qca_uniphy_reg_write(uniphy, 0x1b0000, v);
	qca_uniphy_reg_write(uniphy, 0x1c0000, v);

	FUN_00113c40(uniphy);

	if (mode == 0x15)
		qca8084_phy_interface_set_mode(1, 0x15);

	__adpt_hppe_uniphy_10g_r_linkup(uniphy, 0);
	alder_pr_info("Uniphy%u mode %s", uniphy, name);
}

static void __adpt_hppe_uniphy_usxgmii_mode_set(u32 uniphy)
{
	u32 v, port;

	alder_pr_info("Uniphy%u setting mode USXGMII...", uniphy);
	qca_uniphy_reg_write(uniphy, 0x218, 0x70);
	qca_uniphy_reg_write(uniphy, 0x780, 0x2bf);
	msleep(200);
	qca_uniphy_reg_write(uniphy, 0x780, 0x2ff);
	msleep(200);

	qca_gcc_uniphy_port_clock_set(uniphy, 1, 0);
	FUN_00113e2c(uniphy, 1);

	v = qca_uniphy_reg_read(uniphy, 0x46c);
	qca_uniphy_reg_write(uniphy, 0x46c,
		(v & 0xffff0000) | (v & 0xe08e) | 0x1021);

	if (g_board_info & ALDER_BOARD_IPQ9574) {
		port = adpt_hppe_port_get_by_uniphy(uniphy, 0);
		if (!(alder_glb_port_raw((int)port - 1) >> 49 & 1)) {
			v = qca_uniphy_reg_read(uniphy, 0x570);
			qca_uniphy_reg_write(uniphy, 0x570, v & 0xfffffe3f);
		}
	}

	FUN_00113da8(uniphy);
	FUN_00113e54(uniphy);

	qca_gcc_uniphy_port_clock_set(uniphy, 1, 1);
	FUN_00113e2c(uniphy, 0);
	__adpt_hppe_uniphy_10g_r_linkup(uniphy, 0);

	v = qca_uniphy_reg_read(uniphy, 0x38000);
	qca_uniphy_reg_write(uniphy, 0x38000, v | 0x200);

	v = qca_uniphy_reg_read(uniphy, 0x1f8001);
	v = (v & 0xffff0000) | (v & 0xffff) | 0x101;
	qca_uniphy_reg_write(uniphy, 0x1f8001, v);
	qca_uniphy_reg_write(uniphy, 0x1a8001, v);
	qca_uniphy_reg_write(uniphy, 0x1b8001, v);
	qca_uniphy_reg_write(uniphy, 0x1c8001, v);

	v = qca_uniphy_reg_read(uniphy, 0x1f0000);
	v = (v & 0xffff0000) | (v & 0xce9f) | 0x3140;
	qca_uniphy_reg_write(uniphy, 0x1f0000, v);
	qca_uniphy_reg_write(uniphy, 0x1a0000, v);
	qca_uniphy_reg_write(uniphy, 0x1b0000, v);
	qca_uniphy_reg_write(uniphy, 0x1c0000, v);

	if (FUN_00113c20(uniphy)) {
		v = qca_uniphy_reg_read(uniphy, 0x584);
		qca_uniphy_reg_write(uniphy, 0x584, v | 1);
		FUN_00113c40(uniphy);
	}
	alder_pr_info("Uniphy%u mode USXGMII", uniphy);
}

/* ------------------------------------------------- SGMII/SGMII+ modes */

static void __adpt_hppe_uniphy_sgmii_mode_set(u32 uniphy, u32 mode)
{
	u8 mac_mode = uniphy_mac_mode(uniphy);
	bool uniphy0 = FUN_00113c20(uniphy);
	u32 loops = uniphy0 ? 5 : 1;
	u32 v, f, port;
	u64 raw;
	u32 i;

	if (uniphy0 && (g_board_info & 0x20000008))
		loops = 1;

	alder_pr_info("Uniphy%u channel %u setting mode (0x%02x) SGMII...",
		      uniphy, mode, mac_mode);

	qca_uniphy_reg_write(uniphy, 0x218, 0x30);
	if (!(g_board_info & ALDER_BOARD_IPQ5332)) {
		qca_uniphy_reg_write(uniphy, 0x780, 0x2bf);
		msleep(200);
		qca_uniphy_reg_write(uniphy, 0x780, 0x2ff);
		msleep(200);
	}
	FUN_00113e2c(uniphy, 1);
	for (i = 1; i <= loops; i++)
		qca_gcc_uniphy_port_clock_set(uniphy, i, 0);

	v = qca_uniphy_reg_read(uniphy, 0x46c);
	port = adpt_hppe_port_get_by_uniphy(uniphy, mode);
	raw = alder_glb_port_raw((int)port - 1);
	if ((raw >> 49 & 1) && mac_mode == 0x14) {
		v &= 0xffffff8f;
	} else {
		f = (v >> 4) & 7;
		if (!(g_board_info & ALDER_BOARD_IPQ5332))
			f = 2;
		v = (v & 0xffffff80) | (v & 0xf) | (f << 4);
	}
	v &= 0xffffe4fe;

	if (uniphy0) {
		v |= 0x400;
	} else {
		u32 m = mode;

		if (m == 4)
			v = (v & 0xfffffbf9) | 4;
		else if (m == 0)
			v &= 0xfffffbf9;
		else if (m == 1)
			v = (v & 0xfffffbf9) | 2;
		/* modes 2..4: only the low byte differs from the vendor path */
		v = (v & 0xfffffb00) | (v & 0xff);
	}
	qca_uniphy_reg_write(uniphy, 0x46c, v);

	uniphy_speed_force_mode_set(uniphy, (g_board_info >> 3) & 1);
	if (!(g_board_info & ALDER_BOARD_IPQ5332))
		FUN_00113da8(uniphy);
	else
		FUN_00113d34(uniphy);
	FUN_00113e54(uniphy);

	for (i = 1; i <= loops; i++)
		qca_gcc_uniphy_port_clock_set(uniphy, i, 1);

	alder_pr_info("Uniphy%u channel %u mode SGMII", uniphy, mode);

	if ((g_board_info & 6) == 0)
		return;
	ssdk_uniphy_raw_clock_reset(uniphy);
	ssdk_uniphy_raw_clock_set(uniphy, 0, 125000000);
	ssdk_uniphy_raw_clock_set(uniphy, 1, 125000000);
	alder_uniphy_raw_clocks_enable(uniphy, 1);
}

static void __adpt_hppe_uniphy_sgmiiplus_mode_set(u32 uniphy)
{
	u32 v, f, port;
	u64 raw;
	bool uniphy0;

	alder_pr_info("Uniphy%u setting mode SGMII+...", uniphy);

	if (uniphy == 0) {
		qca_uniphy_reg_write(0, 0x21c, 0xa882);
		uniphy_speed_force_mode_set(0, 1);
	}
	qca_uniphy_reg_write(uniphy, 0x218, 0x50);
	if (g_board_info & ALDER_BOARD_IPQ9574) {
		qca_uniphy_reg_write(uniphy, 0x780, 0x2bf);
		msleep(400);
		qca_uniphy_reg_write(uniphy, 0x780, 0x2ff);
		msleep(400);
	}
	FUN_00113e2c(uniphy, 1);
	qca_gcc_uniphy_port_clock_set(uniphy, 1, 0);

	v = qca_uniphy_reg_read(uniphy, 0x46c);
	port = adpt_hppe_port_get_by_uniphy(uniphy, 0);
	raw = alder_glb_port_raw((int)port - 1);
	f = (v >> 4) & 7;
	if (raw >> 49 & 1)
		f = 2;
	uniphy0 = FUN_00113c20(uniphy);
	qca_uniphy_reg_write(uniphy, 0x46c,
		(v & 0xffff0000) |
		((((f & 0xfff) << 4) | ((u32)(uniphy0 ^ 1) << 0xb)) & 0x1f71) |
		(v & 0xe08e));

	if (!(g_board_info & ALDER_BOARD_IPQ5332))
		FUN_00113da8(uniphy);
	else
		FUN_00113d34(uniphy);
	FUN_00113e54(uniphy);
	qca_gcc_uniphy_port_clock_set(uniphy, 1, 1);
	alder_pr_info("Uniphy%u mode SGMII+", uniphy);
}

/* ----------------------------------------------------- link/status API */

u32 uniphy_sgmii_link_status(u32 uniphy, u32 *out)
{
	u8 *b = (u8 *)out;
	u32 v = qca_uniphy_reg_read(uniphy, 0x488);
	u32 f = (v >> 4) & 3;
	u32 speed;

	if (f == 2)
		speed = 1000;
	else if (f == 3)
		speed = 0xffffffff;
	else if (f == 0)
		speed = 10;
	else
		speed = 100;

	out[0] = speed;
	b[4] = (v >> 6) & 1;
	b[6] = (v >> 1) & 1;
	b[5] = v & 1;
	return (v >> 7) & 1;
}

void uniphy_usxgmii_autoneg_completed(int port)
{
	u32 uniphy = port_id_to_uniphy_index(port);
	u32 rd_off;
	bool special;
	int i;

	if (uniphy > 2) {
		alder_pr_err("Invalid arguments");
		return;
	}
	rd_off = 0x188002 + ((u32)port << 16);
	special = (port == 1 || (unsigned int)(port - 5) < 2);

	for (i = 0; i < 100; i++) {
		u32 v;
		u32 wr_off;

		alder_mdelay(1);
		if (special) {
			wr_off = 0x1f8002;
			v = qca_uniphy_reg_read(uniphy, wr_off);
		} else {
			if (!(g_board_info & ALDER_BOARD_IPQ9574) ||
			    ((uniphy_mac_mode(uniphy) - 0x15) & 0xff) > 1 ||
			    (unsigned int)(port - 2) > 2) {
				v = 0;
				wr_off = rd_off;
			} else {
				wr_off = rd_off;
				v = qca_uniphy_reg_read(uniphy, wr_off);
			}
		}
		if (v & 1) {
			qca_uniphy_reg_write(uniphy, wr_off, v & 0xfffffffe);
			return;
		}
	}
	alder_pr_err("Uniphy%u port %d autoneg time out", uniphy, port);
}

void uniphy_usxgmii_speed_set(u32 port, u32 speed)
{
	u32 uniphy = port_id_to_uniphy_index(port);
	u32 old, v;

	if (uniphy > 2) {
		alder_pr_err("Invalid arguments");
		return;
	}
	old = FUN_00113fe0(uniphy, port);
	v = old | 0x100;

	if (speed == 10000) {
		v = 0x2040;
		v = (old & 0xffffdf9f) | 0x100 | v;
	} else if (speed > 10000) {
		/* keep old | 0x100 */
	} else if (speed == 5000) {
		v = (old & 0xffffdf9f) | 0x100 | 0x2020;
	} else if (speed > 5000) {
		/* keep old | 0x100 */
	} else if (speed == 2500) {
		v = (old & 0xffffdf9f) | 0x120;
	} else if (speed > 2500) {
		/* keep old | 0x100 */
	} else if (speed == 1000) {
		v = (old & 0xffffdf9f) | 0x140;
	} else if (speed > 1000) {
		/* keep old | 0x100 */
	} else if (speed == 10) {
		v = (old & 0xffffdf9f) | 0x100;
	} else if (speed == 100) {
		v = (old & 0xffffdf9f) | 0x2100;
	} else {
		v = (old & 0xffff) | 0x100;
	}
	FUN_00114068(uniphy, port, (old & 0xffff0000) | (v & 0xffff));
}

void uniphy_usxgmii_duplex_set(u32 port, int duplex)
{
	u32 uniphy = port_id_to_uniphy_index(port);
	u32 v;

	if (uniphy > 2) {
		alder_pr_err("Invalid arguments");
		return;
	}
	v = FUN_00113fe0(uniphy, port);
	FUN_00114068(uniphy, port,
		     (v & 0xfffffe00) | (v & 0xff) |
		     ((u32)(duplex == 1) << 8));
}

void uniphy_speed_force_mode_set(u32 uniphy, int enable)
{
	u32 v = qca_uniphy_reg_read(uniphy, 0x480);

	qca_uniphy_reg_write(uniphy, 0x480,
			     (v & 0xfffffff0) | (v & 7) |
			     ((u32)(enable != 0) << 3));
}

u32 uniphy_speed_force_mode_get(u32 uniphy)
{
	return (qca_uniphy_reg_read(uniphy, 0x480) >> 3) & 1;
}

/* ------------------------------------------------------------- resets */

/*
 * Vendor reset descriptor, 12 bytes:
 *	u32 offset; u32 bit-or-mask; u8 flags; u8 pad[3]
 * flags: bit0 valid, bit1 absolute GCC address (offset + field_50, ioremap),
 *	  bit2 bit field holds a mask instead of a bit index.
 */
struct alder_reset_desc {
	u32	offset;
	u32	bit;
	u8	flags;
	u8	pad[3];
};

static const struct alder_reset_desc alder_uniphy_rst_ipq9574[19] = {
	{ 0x28a24, 0x0000ffc000, 0x05 }, { 0x17050, 0x2, 0x03 },
	{ 0x28a24, 0x0000c000, 0x05 },   { 0x17060, 0x2, 0x03 },
	{ 0x28a24, 0x00003000, 0x05 },   { 0x17070, 0x2, 0x03 },
	{ 0x28a24, 0x00c00000, 0x05 },   { 0x28a24, 0x00300000, 0x05 },
	{ 0x28a24, 0x000c0000, 0x05 },   { 0x28a24, 0x00030000, 0x05 },
	{ 0x17050, 0x0, 0x03 },          { 0x17060, 0x0, 0x03 },
	{ 0x17070, 0x0, 0x03 },
	{ 0, 0, 0 }, { 0, 0, 0 }, { 0, 0, 0 }, { 0, 0, 0 },
	{ 0, 0, 0 }, { 0, 0, 0 },
};

static const struct alder_reset_desc alder_uniphy_rst_miami[19] = {
	{ 0x16000, 0x0, 0x03 }, { 0x16050, 0x0, 0x03 },
	{ 0x16014, 0x0, 0x03 }, { 0x16060, 0x0, 0x03 },
	{ 0, 0, 0 }, { 0, 0, 0 }, { 0, 0, 0 }, { 0, 0, 0 },
	{ 0, 0, 0 }, { 0, 0, 0 },
	{ 0x1600c, 0x2, 0x03 }, { 0x16018, 0x2, 0x03 },
	{ 0, 0, 0 },
	{ 0x16010, 0x2, 0x03 }, { 0x1601c, 0x2, 0x03 },
	{ 0x4b4, 0x2, 0x01 }, { 0x4b8, 0x2, 0x01 },
	{ 0x4bc, 0x2, 0x01 }, { 0x4c0, 0x2, 0x01 },
};

static const struct alder_reset_desc alder_port_mac_rst_ipq9574[6] = {
	{ 0x28a08, 0x0b, 0x01 }, { 0x28a08, 0x0a, 0x01 },
	{ 0x28a08, 0x09, 0x01 }, { 0x28a08, 0x08, 0x01 },
	{ 0x28a08, 0x07, 0x01 }, { 0x28a08, 0x06, 0x01 },
};

static const struct alder_reset_desc alder_port_mac_rst_miami[2] = {
	{ 0x428, 0x2, 0x01 }, { 0x430, 0x2, 0x01 },
};

static const struct alder_reset_desc alder_port_mac_aux_ipq9574[6] = {
	{ 0x28a24, 0x00000c00, 0x05 }, { 0x28a24, 0x00000300, 0x05 },
	{ 0x28a24, 0x000000c0, 0x05 }, { 0x28a24, 0x00000030, 0x05 },
	{ 0x28a24, 0x0000000c, 0x05 }, { 0x28a24, 0x00000003, 0x05 },
};

static const struct alder_reset_desc alder_port_mac_aux_miami[4] = {
	{ 0x480, 0x2, 0x01 }, { 0x488, 0x2, 0x01 },
	{ 0x490, 0x2, 0x01 }, { 0x498, 0x2, 0x01 },
};

static const struct alder_reset_desc alder_misc_rst_ipq9574[2] = {
	{ 0x28a08, 0x001e0000, 0x05 }, { 0x28a08, 0x00018000, 0x05 },
};

static const struct alder_reset_desc alder_misc_rst_miami[3] = {
	{ 0x3e4, 0x0, 0x01 }, { 0x414, 0x2, 0x01 }, { 0x41c, 0x2, 0x01 },
};

/*
 * Vendor FUN_00115188: assert/deassert one reset line.
 * Normal descriptors live in the nsscc window; flags bit1 descriptors are
 * GCC registers at field_50 (0x01800000) and are ioremapped per toggle,
 * exactly like the vendor.
 */
static void FUN_00115188(const struct alder_reset_desc *d, int assert)
{
	void __iomem *p;
	u32 mask, val;
	bool mapped = false;

	if (!(d->flags & 2)) {
		p = g_ioregs.nsscc_base + d->offset;
	} else {
		/* 6.18: __ioremap(prot) -> ioremap() */
		p = ioremap((u64)d->offset + g_ioregs.field_50, 4);
		if (!p) {
			alder_pr_err("ioremap(0x%08x,0x04) failed",
				     d->offset + g_ioregs.field_50);
			return;
		}
		mapped = true;
	}

	mask = (d->flags & 4) ? d->bit : (1u << (d->bit & 0x1f));
	dmb(oshld);
	val = readl(p);
	if (assert)
		val |= mask;
	else
		val &= ~mask;
	dmb(oshst);
	writel(val, p);

	if (mapped)
		iounmap(p);
	msleep(10);
}

void ssdk_uniphy_reset(u32 uniphy, int assert)
{
	const struct alder_reset_desc *t;
	u32 n;

	if (g_board_info & ALDER_BOARD_IPQ9574) {
		t = alder_uniphy_rst_ipq9574;
		n = ARRAY_SIZE(alder_uniphy_rst_ipq9574);
	} else if (g_board_info & ALDER_BOARD_IPQ5332) {
		t = alder_uniphy_rst_miami;
		n = ARRAY_SIZE(alder_uniphy_rst_miami);
	} else {
		alder_pr_err("uniphy reset %u invalid", uniphy);
		return;
	}
	if (uniphy >= n) {
		alder_pr_err("uniphy reset %u invalid", uniphy);
		return;
	}
	if (!t[uniphy].flags) {
		alder_pr_err("uniphy reset %u not exist", uniphy);
		return;
	}
	FUN_00115188(&t[uniphy], assert);
}

/* Vendor FUN_00115280: port MAC reset (rx/tx pairs per board). */
static void FUN_00115280(u32 port, int assert)
{
	const struct alder_reset_desc *d;
	u32 n, idx;

	if (g_board_info & ALDER_BOARD_IPQ9574) {
		d = alder_port_mac_rst_ipq9574;
		n = ARRAY_SIZE(alder_port_mac_rst_ipq9574);
	} else if (g_board_info & ALDER_BOARD_IPQ5332) {
		d = alder_port_mac_rst_miami;
		n = ARRAY_SIZE(alder_port_mac_rst_miami);
	} else {
		alder_pr_err("port_mac reset %u invalid", port - 1);
		return;
	}
	if ((unsigned int)(port - 1) >= n) {
		if (g_board_info & ALDER_BOARD_IPQ5332)
			alder_pr_err("Miami port %u reset invalid!", port);
		else
			alder_pr_err("port_mac reset %u invalid", port - 1);
		return;
	}
	if (!d[port - 1].flags) {
		alder_pr_err("port_mac reset %u not exist", port - 1);
		return;
	}
	FUN_00115188(&d[port - 1], assert);

	if (g_board_info & ALDER_BOARD_IPQ9574) {
		if (port <= 6 && d[port - 1].flags) {
			if (alder_port_mac_aux_ipq9574[port - 1].flags)
				FUN_00115188(
					&alder_port_mac_aux_ipq9574[port - 1],
					assert);
			else
				alder_pr_err("Alder port %u reset not exist!",
					     port);
		} else {
			alder_pr_err("Alder port %u reset not exist!", port);
		}
		return;
	}

	/* Miami: two descriptors per port (rx then tx). */
	if (port * 2 < 5) {
		idx = (port - 1) * 2;
		if (!alder_port_mac_aux_miami[idx].flags) {
			alder_pr_err("Miami port %u rx reset not exist!", port);
			return;
		}
		FUN_00115188(&alder_port_mac_aux_miami[idx], assert);
		if (alder_port_mac_aux_miami[idx + 1].flags)
			FUN_00115188(&alder_port_mac_aux_miami[idx + 1],
				     assert);
		else
			alder_pr_err("Miami port %u tx reset not exist!", port);
	} else {
		alder_pr_err("Miami port %u reset invalid!", port);
	}
}

void misc_resets(u32 idx)
{
	const struct alder_reset_desc *t;
	u32 n;

	if (g_board_info & ALDER_BOARD_IPQ9574) {
		t = alder_misc_rst_ipq9574;
		n = ARRAY_SIZE(alder_misc_rst_ipq9574);
	} else if (g_board_info & ALDER_BOARD_IPQ5332) {
		t = alder_misc_rst_miami;
		n = ARRAY_SIZE(alder_misc_rst_miami);
	} else {
		alder_pr_err("misc reset %u invalid", idx);
		return;
	}
	if (idx >= n) {
		alder_pr_err("misc reset %u invalid", idx);
		return;
	}
	if (!t[idx].flags) {
		alder_pr_err("misc reset %u not exist", idx);
		return;
	}
	FUN_00115188(&t[idx], 1);
	msleep(100);
	FUN_00115188(&t[idx], 0);
	msleep(100);
}

void ssdk_port_mac_clock_reset(u32 port)
{
	FUN_00115280(port, 1);
	msleep(50);
	FUN_00115280(port, 0);
	msleep(50);
}

/* Vendor FUN_001154b8: pulse the uniphy port adapter reset bit 11. */
static void FUN_001154b8(u32 uniphy, int port)
{
	u32 off, v;

	if ((unsigned int)(port - 1) >= 5)
		return;
	off = port * 0x18 + 0x468;
	v = qca_uniphy_reg_read(uniphy, off);
	qca_uniphy_reg_write(uniphy, off, v & 0xfffff7ff);
	qca_uniphy_reg_write(uniphy, off, (v & 0xfffff7ff) | 0x800);
}

void uniphy_port_adapter_reset(int port)
{
	u32 uniphy = port_id_to_uniphy_index(port);
	u8 mode = uniphy_mac_mode(uniphy);
	u32 v, off;

	if (mode == ALDER_MAC_MODE_NONE)
		return;

	if (mode == 0x15)
		goto uqxgmii;
	if (mode > 0x15)
		return;
	if (mode == 0x14) {
		if (uniphy != 0)
			FUN_001154b8(uniphy, 1);
		else
			FUN_001154b8(0, port);
		return;
	}
	if (mode > 0xc) {
		if (mode != 0xd)
			return;
		goto uqxgmii;
	}
	if (mode <= 0xa)
		return;
	/* mode 0x0b / 0x0c */
	if (uniphy != 0) {
		if (mode == 0xc)
			FUN_001154b8(uniphy, 1);
		return;
	}
	FUN_001154b8(0, port);
	return;

uqxgmii:
	if (port == 1 || (unsigned int)(port - 5) < 2) {
		v = qca_uniphy_reg_read(uniphy, 0x38000);
		qca_uniphy_reg_write(uniphy, 0x38000, v | 0x400);
	} else if ((g_board_info & ALDER_BOARD_IPQ9574) &&
		   ((uniphy_mac_mode(uniphy) - 0x15) & 0xff) <= 1 &&
		   (unsigned int)(port - 2) <= 2) {
		off = port * 0x10000 + 0x188000;
		v = qca_uniphy_reg_read(uniphy, off);
		qca_uniphy_reg_write(uniphy, off, v | 0x20);
	}
}
