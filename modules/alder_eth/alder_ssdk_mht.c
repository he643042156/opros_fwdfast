// SPDX-License-Identifier: GPL-2.0
/*
 * alder_ssdk_mht.c - Miami (IPQ5332) SSDK/MHT clock and SerDes helpers.
 *
 * Vendor: alder_eth.ko 7.26beta7 (Linux 5.6.3), Ghidra image base 0x100000.
 * Host:   Linux 6.18.60.
 *
 * Function map (vendor address):
 *	mht_interface_uqxgmii_mode_set	0x107c68
 *	mht_uniphy_mode_check		0x1081e8
 *	mht_port_speed_clock_set	0x108230
 *	mht_uniphy_xpcs_speed_set	0x1082d0
 *	mht_uniphy_uqxgmii_function_reset 0x108358
 *	mht_uniphy_xpcs_autoneg_restart	0x108408
 *	mht_port_link_update		0x1084f8
 *	qca_mht_mem_ctrl_set		0x1085d0
 *	qca_mht_serdes_addr_get		0x108650
 *	qca_mht_ephy_addr_get		0x1086c8
 *	qca_mht_port_id_get		0x108740
 *	qca_mht_cfg_addr		0x108790
 *	ssdk_mht_clk_is_asserted/assert/deassert/enable/disable/reset
 *					0x10a3a0..0x10a5d0
 *	ssdk_mht_port_clk_reset/en_set	0x10a608/0x10a670
 *	ssdk_mht_gcc_clock_init		0x10a6f0
 *	ssdk_mht_port_clk_rate_set	0x10ac18
 *	FUN_0010acf8			0x10acf8
 *	ssdk_mht_pinctrl_init		0x10ad14
 *	qca_mht_mii_read/write/update	0x10b040/0x10b0e0/0x10b170
 *	qca_mht_mii_field_get/set	0x10b1c4/0x10b230
 *	FUN_0010b2c0			0x10b2c0
 *
 * The Miami block has no mainline reference; the vendor code is authoritative.
 *
 * Cross-work-package dependencies (WP2 phy_drv):
 *	FUN_00109f88	MHT clock descriptor lookup by name
 *	FUN_00109c50	MHT per-port clock id list builder
 *	FUN_0010a080	MHT clock parent (mux) set
 *	FUN_0010a178	MHT clock rate set
 * plus the named MDIO/PHY helpers.  Those Ghidra-only names are the only
 * contract available; see the overlap section of NOTES_WP3.md.
 *
 * 6.18 substitutions:
 *	__const_udelay(0x418958/0x10c7/0xa7c6/0x68dbc) -> mdelay/udelay
 *	mdio_section_lock/unlock token API kept (WP1 header prototype is
 *	 narrower; declared locally here).
 */
#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/types.h>
#include <linux/delay.h>
#include <linux/of.h>
#include <linux/err.h>
#include <linux/string.h>

#include "alder_eth.h"
#include "alder_uniphy.h"

/* ------------------------------------------------ cross-WP declarations */

/* WP2: section-locked MDIO transactions (vendor returns a random token). */
u32 mdio_section_lock(void);
int mdio_section_unlock(u32 token);
u32 mdio_section_read(u32 token, int phy_addr, u32 reg);
void mdio_section_write(u32 token, int phy_addr, u32 reg, u32 val);

u32 alder_mdio_read(int bus, u32 phy_addr, u32 reg);
void alder_mdio_write(int bus, u32 phy_addr, u32 reg, u32 val);

int mdio_port_id_to_phy_addr_get(u32 port_id);

u16 qca808x_phy_mmd_read(u32 phy_addr, u32 mmd, u32 reg);
void qca808x_phy_modify_mmd(u32 phy_addr, u32 mmd, u32 reg, u16 mask,
			    u16 val);
void qca808x_phy_modify_mii(u32 phy_addr, u32 reg, u16 mask, u16 val);
void qca808x_phy_reset(u32 phy_addr);
int qca808x_phy_fix_get_status(u32 phy_addr, int *status);

u16 FUN_00107b58(u32 mmd, u32 reg);
void FUN_00107b7c(u32 mmd, u32 reg, u16 val);
void FUN_00107bbc(u32 mmd, u32 reg, u16 mask, u16 val);
void FUN_00107bf8(u32 port, u32 reg, u16 mask, u16 val);

/*
 * WP2 MHT clock database.  FUN_00109f88 returns a pointer to a 0x38-byte
 * record whose base offset is at +8 and whose enable/assert mask is at +0xc.
 */
struct alder_mht_clk_desc {
	u32	pad0;
	u32	pad1;
	s32	base;
	u32	mask;
};

void *FUN_00109f88(const char *name);
int FUN_00109c50(u32 port, u32 clk_type, const char **out);
void FUN_0010a080(const char *name, int parent);
int FUN_0010a178(const char *name, u32 rate);

/* Global prototypes (kept local; WP1 headers are frozen). */
int qca_mht_mii_read(u32 addr, u32 *val);
int qca_mht_mii_write(u32 addr, u32 val);
int qca_mht_mii_update(u32 addr, u32 mask, u32 value);
int qca_mht_mii_field_get(u32 addr, u32 lsb, u32 width, u32 *out);
int qca_mht_mii_field_set(u32 addr, u32 lsb, u32 width, u32 value);
void qca_mht_mem_ctrl_set(u32 flags, u32 val);
int qca_mht_cfg_addr(u32 serdes, u32 ephy);
u32 qca_mht_serdes_addr_get(u32 id);
u32 qca_mht_ephy_addr_get(u32 id);
int qca_mht_port_id_get(int addr);
void FUN_0010b2c0(int phy, int reg, u32 hi, u16 mask, u16 val);
bool ssdk_mht_clk_is_asserted(const char *name);
int ssdk_mht_clk_assert(const char *name);
int ssdk_mht_clk_deassert(const char *name);
int ssdk_mht_clk_enable(const char *name);
int ssdk_mht_clk_disable(const char *name);
int ssdk_mht_clk_reset(const char *name);
int ssdk_mht_port_clk_reset(u32 port, u32 type);
int ssdk_mht_port_clk_en_set(u32 port, u32 type, int enable);
int ssdk_mht_port_clk_rate_set(u32 port, u32 rate);
void ssdk_mht_gcc_clock_init(u32 mode, u64 bitmap);
int ssdk_mht_pinctrl_init(void);
int mht_uniphy_mode_check(u32 serdes_id, u16 mask);
int mht_port_speed_clock_set(u32 port, u32 speed);
int mht_uniphy_xpcs_speed_set(u32 port, u32 speed);
int mht_uniphy_uqxgmii_function_reset(int port);
int mht_uniphy_xpcs_autoneg_restart(int port);
int mht_port_link_update(u32 port, int link, int speed, int duplex);
int mht_interface_uqxgmii_mode_set(void);

/* Vendor MHT GCC first-init latch and rate defaults (.bss). */
static u32 alder_mht_gcc_inited;	/* DAT_0013ddf8 */
static u32 alder_mht_rate_0;		/* DAT_0013ddd8 */
static u32 alder_mht_rate_1;		/* DAT_0013dde0 */
static u32 alder_mht_rate_2;		/* DAT_0013dde8 */
static u32 alder_mht_rate_3;		/* DAT_0013ddf0 */

#define MHT_GCC_BASE	0xc800000u

/* ------------------------------------------------------------ MII layer */

/*
 * MHT indirect MII access.  The 32-bit "address" encodes
 *	bits 24..31 : device
 *	bits  5..23 : register (upper part in the device write)
 *	bits  2..4  : lane
 *	bits  0..1  : half-word select
 * The MHT block is not an MDIO bus, so the vendor borrows the MDIO section
 * lock and its read/write primitives directly.
 */
int qca_mht_mii_read(u32 addr, u32 *val)
{
	u32 dev = (addr >> 24) & 0xff;
	u32 token, reg, off, lo, hi;

	token = mdio_section_lock();
	mdio_section_write(token, (dev >> 5) | 0x18, dev & 0x1f,
			   (addr >> 8) & 0xffff);
	udelay(100);
	reg = (addr >> 5) & 7;
	off = addr & 0x1c;
	lo = mdio_section_read(token, reg | 0x10, off);
	hi = mdio_section_read(token, reg | 0x10, off + 2);
	*val = (lo & 0xffff) | (hi << 16);
	mdio_section_unlock(token);
	return -(*val == 0xdeadbeaf);
}

int qca_mht_mii_write(u32 addr, u32 val)
{
	u32 dev = (addr >> 24) & 0xff;
	u32 token, reg, off;

	token = mdio_section_lock();
	mdio_section_write(token, (dev >> 5) | 0x18, dev & 0x1f,
			   (addr >> 8) & 0xffff);
	udelay(100);
	reg = ((addr >> 5) & 7) | 0x10;
	off = addr & 0x1c;
	mdio_section_write(token, reg, off, val & 0xffff);
	mdio_section_write(token, reg, off + 2, val >> 16);
	mdio_section_unlock(token);
	return 0;
}

int qca_mht_mii_update(u32 addr, u32 mask, u32 value)
{
	u32 old;
	int ret;

	ret = qca_mht_mii_read(addr, &old);
	if (ret)
		return -1;
	mask = (old ^ value) & mask;
	if (mask) {
		ret = qca_mht_mii_write(addr, old ^ mask);
		if (ret)
			return ret;
	}
	return 0;
}

int qca_mht_mii_field_get(u32 addr, u32 lsb, u32 width, u32 *out)
{
	u32 v;
	int ret;

	*out = 0;
	if (width - 1 >= 0x20 || lsb >= 0x20)
		return -1;
	ret = qca_mht_mii_read(addr, &v);
	if (ret)
		return -1;
	if (width != 0x20)
		v = (v >> (lsb & 0x1f)) & (u32)((1ULL << width) - 1);
	*out = v;
	return 0;
}

int qca_mht_mii_field_set(u32 addr, u32 lsb, u32 width, u32 value)
{
	u32 old, mask;
	int ret;

	if (width - 1 >= 0x20 || lsb >= 0x20)
		return -1;
	ret = qca_mht_mii_read(addr, &old);
	if (ret)
		return -1;
	if (width != 0x20) {
		mask = (u32)((1ULL << width) - 1);
		old &= ~(mask << (lsb & 0x1f));
		old |= (mask & value) << (lsb & 0x1f);
		value = old;
	}
	return qca_mht_mii_write(addr, value);
}

/* Vendor FUN_0010acf8 (only reachable from the type-3 pin records). */
static void __maybe_unused FUN_0010acf8(int port, u32 value)
{
	qca_mht_mii_field_set((port + 0xc400) * 0x1000, 9, 1, value);
}

/* Vendor FUN_0010b2c0: indirect PHY register modify through MDIO reg 0x1f. */
void FUN_0010b2c0(int phy, int reg, u32 hi, u16 mask, u16 val)
{
	u32 a = hi | ((u32)reg << 16);
	u16 old;

	old = alder_mdio_read(0, phy + 1, a | 0x40000000);
	alder_mdio_write(0, phy + 1, a | 0x40000000,
			 val | (old & (mask ^ 0xffff)));
}

/* ------------------------------------------------------ address helpers */

u32 qca_mht_serdes_addr_get(u32 id)
{
	u32 v;

	qca_mht_mii_read(0xc90f014, &v);
	if (id == 2)
		return (v >> 10) & 0x1f;
	if (id < 3) {
		u32 r = v;

		if (id != 0)
			r = v >> 5;
		return r & 0x1f;
	}
	alder_pr_err("failed for serdes_id=%u", id);
	return 0xffffffff;
}

u32 qca_mht_ephy_addr_get(u32 id)
{
	u32 v;

	qca_mht_mii_read(0xc90f018, &v);
	if (id == 4)
		return (v >> 15) & 0x1f;
	if (id < 5) {
		if (id == 3)
			return (v >> 10) & 0x1f;
		if (id == 1)
			return v & 0x1f;
		if (id == 2)
			return (v >> 5) & 0x1f;
	}
	return 0xffffffff;
}

int qca_mht_port_id_get(int addr)
{
	int i;

	for (i = 1; i < 5; i++) {
		if (qca_mht_ephy_addr_get(i) == (u32)addr)
			return i;
	}
	return -1;
}

void qca_mht_mem_ctrl_set(u32 flags, u32 val)
{
	u32 v;

	qca_mht_mii_read(0xc90f044, &v);
	v &= 0xffffffcf;
	if (flags & 0x10) {
		v |= 0x10;
		qca_mht_mii_write(0xc90f044, v);
	}
	if (flags & 0x20) {
		v |= 0x20;
		qca_mht_mii_write(0xc90f044, v);
	}
	qca_mht_mii_write(0xc90f048, val);
}

int qca_mht_cfg_addr(u32 serdes, u32 ephy)
{
	u64 used = 0xffff0000ULL;
	u32 u, v;
	int ret;

	if ((s32)(serdes | ephy) < 0)
		return -1;

	for (u = serdes; (s32)u < (s32)(serdes + 4); u++) {
		if ((s32)u > 0x1f)
			return -1;
		if ((used >> (u & 0x3f)) & 1)
			return -1;
		used |= 1ULL << (u & 0x3f);
	}
	for (u = ephy; (s32)u < (s32)(ephy + 3); u++) {
		if ((s32)u > 0x1f)
			return -1;
		if ((used >> (u & 0x3f)) & 1)
			return -1;
	}

	ret = qca_mht_mii_read(0xc90f018, &v);
	if (ret) {
		alder_pr_err("EPHY_CFG_OFFSET");
		return -1;
	}
	v = ((v & 0xffffffe0) | serdes) & 0xfffffc1f;
	v = (v | ((serdes + 1) << 5)) & 0xffff83ff;
	v = (v | ((serdes + 2) << 10)) & 0xfff07fff;
	v |= (serdes + 3) << 15;
	qca_mht_mii_write(0xc90f018, v);

	ret = qca_mht_mii_read(0xc90f014, &v);
	if (ret) {
		alder_pr_err("SERDES_CFG_OFFSET");
		return -1;
	}
	v = ((v & 0xffffffe0) | ephy) & 0xfffffc1f;
	v = (v | ((ephy + 1) << 5)) & 0xffff83ff;
	v = (v | ((ephy + 2) << 10));
	qca_mht_mii_write(0xc90f014, v);
	return 0;
}

/* ------------------------------------------------------- MHT gcc clocks */

static struct alder_mht_clk_desc *alder_mht_clk_get(const char *name)
{
	return (struct alder_mht_clk_desc *)FUN_00109f88(name);
}

static u32 alder_mht_clk_addr(const struct alder_mht_clk_desc *d)
{
	return (u32)d->base + MHT_GCC_BASE;
}

bool ssdk_mht_clk_is_asserted(const char *name)
{
	struct alder_mht_clk_desc *d = alder_mht_clk_get(name);
	u32 v;

	if (!d) {
		alder_pr_err("CLK %s is not found!", name);
		return false;
	}
	if (qca_mht_mii_read(alder_mht_clk_addr(d), &v))
		return false;
	return (d->mask & v) != 0;
}

int ssdk_mht_clk_assert(const char *name)
{
	struct alder_mht_clk_desc *d = alder_mht_clk_get(name);

	if (!d) {
		alder_pr_err("CLK %s is not found!", name);
		return -1;
	}
	qca_mht_mii_update(alder_mht_clk_addr(d), d->mask, d->mask);
	return 0;
}

int ssdk_mht_clk_deassert(const char *name)
{
	struct alder_mht_clk_desc *d = alder_mht_clk_get(name);

	if (!d) {
		alder_pr_err("CLK %s is not found!", name);
		return -1;
	}
	qca_mht_mii_update(alder_mht_clk_addr(d), d->mask, 0);
	return 0;
}

int ssdk_mht_clk_enable(const char *name)
{
	struct alder_mht_clk_desc *d = alder_mht_clk_get(name);
	u32 addr, v;

	if (!d) {
		alder_pr_err("CLK %s is not found!", name);
		return -1;
	}
	addr = alder_mht_clk_addr(d);
	qca_mht_mii_update(addr, 1, 1);
	udelay(1);
	if (qca_mht_mii_read(addr, &v)) {
		alder_pr_err("CLK %s cannot read!", name);
		return -1;
	}
	if (v & 0x80000000) {
		alder_pr_err("CLK %s is not enabled!", name);
		return -1;
	}
	return 0;
}

int ssdk_mht_clk_disable(const char *name)
{
	struct alder_mht_clk_desc *d = alder_mht_clk_get(name);

	if (!d) {
		alder_pr_err("CLK %s is not found!", name);
		return -1;
	}
	qca_mht_mii_update(alder_mht_clk_addr(d), 1, 0);
	return 0;
}

int ssdk_mht_clk_reset(const char *name)
{
	int ret;

	ret = ssdk_mht_clk_assert(name);
	if (ret)
		return -1;
	udelay(10);
	ret = ssdk_mht_clk_deassert(name);
	return ret ? -1 : 0;
}

int ssdk_mht_port_clk_reset(u32 port, u32 type)
{
	const char *ids[9] = { 0 };
	int i, ret;

	ret = FUN_00109c50(port, type, ids);
	if (ret)
		return -1;
	for (i = 0; i < ARRAY_SIZE(ids) && ids[i]; i++) {
		ret = ssdk_mht_clk_reset(ids[i]);
		if (ret)
			return -1;
	}
	return 0;
}

int ssdk_mht_port_clk_en_set(u32 port, u32 type, int enable)
{
	const char *ids[9] = { 0 };
	int i, ret, err = 0;

	ret = FUN_00109c50(port, type, ids);
	if (ret)
		return -1;
	for (i = 0; i < ARRAY_SIZE(ids) && ids[i]; i++) {
		if (enable)
			ret = ssdk_mht_clk_enable(ids[i]);
		else
			ret = ssdk_mht_clk_disable(ids[i]);
		err += ret;
	}
	return err ? -1 : 0;
}

/*
 * Vendor .rodata+0x15b0/0x15e0/0x1610/0x1640 tables used by the port clock
 * rate setter: macN tx, srds1_chN xgmii tx, srds1_chN xgmii rx, macN rx.
 */
static const char *const alder_mht_mac_tx[6] = {
	"mht_gcc_mac0_tx_clk", "mht_gcc_mac1_tx_clk", "mht_gcc_mac2_tx_clk",
	"mht_gcc_mac3_tx_clk", "mht_gcc_mac4_tx_clk", "mht_gcc_mac5_tx_clk",
};

static const char *const alder_mht_mac_rx[6] = {
	"mht_gcc_mac0_rx_clk", "mht_gcc_mac1_rx_clk", "mht_gcc_mac2_rx_clk",
	"mht_gcc_mac3_rx_clk", "mht_gcc_mac4_rx_clk", "mht_gcc_mac5_rx_clk",
};

static const char *const alder_mht_srds_tx[6] = {
	NULL,
	"mht_gcc_mac1_srds1_ch0_xgmii_tx_clk",
	"mht_gcc_mac2_srds1_ch1_xgmii_tx_clk",
	"mht_gcc_mac3_srds1_ch2_xgmii_tx_clk",
	"mht_gcc_mac4_srds1_ch3_xgmii_tx_clk",
	NULL,
};

static const char *const alder_mht_srds_rx[6] = {
	NULL,
	"mht_gcc_mac1_srds1_ch0_xgmii_rx_clk",
	"mht_gcc_mac2_srds1_ch1_xgmii_rx_clk",
	"mht_gcc_mac3_srds1_ch2_xgmii_rx_clk",
	"mht_gcc_mac4_srds1_ch3_xgmii_rx_clk",
	NULL,
};

int ssdk_mht_port_clk_rate_set(u32 port, u32 rate)
{
	int ret;

	if (port >= 6) {
		alder_pr_err("Unsupported mht_port_id %d", port);
		return -1;
	}
	ret = FUN_0010a178(alder_mht_mac_rx[port], rate);
	ret += FUN_0010a178(alder_mht_mac_tx[port], rate);
	if (alder_mht_srds_rx[port] && alder_mht_srds_tx[port]) {
		u32 r = (rate == 312500000) ? 78125000 : rate;

		ret += FUN_0010a178(alder_mht_srds_rx[port], r);
		ret += FUN_0010a178(alder_mht_srds_tx[port], r);
	}
	return ret ? -1 : 0;
}

/*
 * Vendor ssdk_mht_gcc_clock_init 0x10a6f0.
 *
 * mode selects the MHT GCC flavour (0x10/0x20/0x27/0x2f); bitmap is the
 * per-port enable map.  The vendor only programs ports whose local[] entry
 * is non-zero.
 */
void ssdk_mht_gcc_clock_init(u32 mode, u64 bitmap)
{
	static const char *const mac_tx[6] = {
		"mht_gcc_mac0_tx_clk", "mht_gcc_mac1_tx_clk",
		"mht_gcc_mac2_tx_clk", "mht_gcc_mac3_tx_clk",
		"mht_gcc_mac4_tx_clk", "mht_gcc_mac5_tx_clk",
	};
	static const char *const mac_rx[6] = {
		"mht_gcc_mac0_rx_clk", "mht_gcc_mac1_rx_clk",
		"mht_gcc_mac2_rx_clk", "mht_gcc_mac3_rx_clk",
		"mht_gcc_mac4_rx_clk", "mht_gcc_mac5_rx_clk",
	};
	u8 local[6] = { 0, 0, 0, 0, 0, 0 };
	bool first;
	u32 i, u, parent_tx, parent_rx;

	if (mode != 0x2f) {
		if (mode > 0x2f)
			goto unsupported;
		if (mode != 0x27) {
			if (mode > 0x27 || (mode != 0x10 && mode != 0x20))
				goto unsupported;
			/* bitmap form */
			u = 0;
			while (bitmap) {
				if (bitmap & 1) {
					/* 6.18: bound u; vendor can overrun
					 * local[6] with a wide DT bitmap. */
					if (u >= ARRAY_SIZE(local))
						break;
					local[u] = ((0x21UL >> u) & 1) ? 6 : 5;
				}
				u++;
				bitmap >>= 1;
			}
			if (mode == 0x20) {
				local[4] = 1;
				local[5] = 2;
			}
			first = true;
			goto done_local;
		}
	}
	/* explicit forms */
	local[0] = 0;
	local[1] = 3;
	local[2] = 3;
	local[3] = 3;
	if (mode == 0x27) {
		local[4] = 1;
		local[5] = 2;
	} else {
		local[4] = 3;
		local[5] = 0;
	}
	first = false;

done_local:
	if (!(alder_mht_gcc_inited & 1)) {
		FUN_0010a080("mht_gcc_switch_core_clk", 6);
		FUN_0010a178("mht_gcc_switch_core_clk", 312500000);
		if ((mode & 0xfffffff7) == 0x27)
			ssdk_mht_clk_disable("mht_gcc_switch_core_clk");
		else
			ssdk_mht_clk_enable("mht_gcc_switch_core_clk");
		ssdk_mht_clk_enable("mht_gcc_apb_bridge_clk");
		FUN_0010a080("mht_gcc_ahb_clk", 6);
		FUN_0010a178("mht_gcc_ahb_clk", 0x06355b00);	/* 104160000 */
		ssdk_mht_clk_enable("mht_gcc_ahb_clk");
		ssdk_mht_clk_enable("mht_gcc_sec_ctrl_ahb_clk");
		ssdk_mht_clk_enable("mht_gcc_tlmm_clk");
		ssdk_mht_clk_enable("mht_gcc_tlmm_ahb_clk");
		ssdk_mht_clk_enable("mht_gcc_cnoc_ahb_clk");
		ssdk_mht_clk_enable("mht_gcc_mdio_ahb_clk");
		ssdk_mht_clk_enable("mht_gcc_mdio_master_ahb_clk");
		FUN_0010a080("mht_gcc_srds0_sys_clk", 0);
		FUN_0010a178("mht_gcc_srds0_sys_clk", 25000000);
		if (mode == 0x2f)
			ssdk_mht_clk_assert("mht_gcc_srds0_sys_clk");
		else if (mode != 0x10)
			ssdk_mht_clk_enable("mht_gcc_srds0_sys_clk");
		ssdk_mht_clk_enable("mht_gcc_srds1_sys_clk");
		ssdk_mht_clk_enable("mht_gcc_gephy0_sys_clk");
		ssdk_mht_clk_enable("mht_gcc_gephy1_sys_clk");
		ssdk_mht_clk_enable("mht_gcc_gephy2_sys_clk");
		ssdk_mht_clk_enable("mht_gcc_gephy3_sys_clk");
		FUN_0010a080("mht_gcc_sec_ctrl_clk", 0);
		FUN_0010a178("mht_gcc_sec_ctrl_clk", 25000000);
		ssdk_mht_clk_enable("mht_gcc_sec_ctrl_clk");
		ssdk_mht_clk_enable("mht_gcc_sec_ctrl_sense_clk");
		alder_mht_gcc_inited |= 1;
		if (!alder_mht_rate_0)
			alder_mht_rate_0 = 312500000;
		if (!alder_mht_rate_1)
			alder_mht_rate_1 = 312500000;
		if (!alder_mht_rate_2)
			alder_mht_rate_2 = 312500000;
		if (!alder_mht_rate_3)
			alder_mht_rate_3 = 312500000;
	}

	parent_tx = (mode == 0x2f) ? 5 : 6;
	parent_rx = 6;

	for (i = 0; i < ARRAY_SIZE(local); i++) {
		u8 b = local[i];

		if (!b)
			continue;

		/* Defaults; per-case overrides follow the vendor tree. */
		parent_tx = ((mode & 0xfffffff7) == 0x27) ? 5 : 6;
		parent_rx = 6;

		switch (i) {
		case 0:
			parent_tx = 4;
			parent_rx = 3;
			break;
		case 1:
		case 2:
		case 3:
			break;
		case 4:
			if (mode == 0x2f) {
				parent_tx = 5;
				parent_rx = 6;
			} else if (mode == 0x20 || mode == 0x27) {
				parent_tx = 1;
				parent_rx = 2;
			} else {
				parent_tx = 6;
				parent_rx = 6;
			}
			break;
		case 5:
			if (mode == 0x20 || mode == 0x27)
				qca_mht_mii_update(0xc800300, 3, 0);
			else
				qca_mht_mii_update(0xc800300, 3, 3);
			parent_tx = (mode == 0x10) ? 4 : 2;
			parent_rx = 1;
			break;
		}

		FUN_0010a080(mac_tx[i], parent_tx);
		FUN_0010a080(mac_rx[i], parent_rx);
		if ((b >> 2) & 1)
			ssdk_mht_port_clk_en_set(i, 4, 1);
		if (((b >> 1) & 1) && first)
			ssdk_mht_port_clk_en_set(i, 2, 1);
	}
	return;

unsupported:
	alder_pr_err("Unsupported CLK mode %d", mode);
}

/* ------------------------------------------------------- Miami pinmux */

/* Vendor .data 0x119318: 14 records, all type 2 in this image. */
struct alder_mht_pin_record {
	u32 type;
	u32 pad;
	u32 port;
	u32 value;
};

static const struct alder_mht_pin_record alder_mht_pin_cfg[14] = {
	{ 2, 0, 0, 1 }, { 2, 0, 1, 1 }, { 2, 0, 6, 3 }, { 2, 0, 7, 2 },
	{ 2, 0, 8, 2 }, { 2, 0, 9, 3 }, { 2, 0, 10, 1 }, { 2, 0, 11, 1 },
	{ 2, 0, 12, 1 }, { 2, 0, 13, 1 }, { 2, 0, 14, 1 }, { 2, 0, 15, 1 },
	{ 2, 0, 20, 1 }, { 2, 0, 21, 1 },
};

int ssdk_mht_pinctrl_init(void)
{
	u32 version_id = 0, mfg_id = 0, start_bit = 0;
	int set_err, rev_err;
	u32 i, ret = 0;
	int tbl_err = 0;

	set_err = qca_mht_mii_field_set(0xc500000, 2, 1, 1);
	set_err += qca_mht_mii_field_set(0xc500000, 1, 1, 1);
	set_err += qca_mht_mii_field_set(0xc500000, 0, 1, 1);

	rev_err = qca_mht_mii_field_get(0xc510010, 0x1c, 4, &version_id);
	rev_err += qca_mht_mii_field_get(0xc510010, 1, 0xb, &mfg_id);
	rev_err += qca_mht_mii_field_get(0xc510010, 0, 1, &start_bit);

	if (rev_err) {
		alder_pr_err("Pinctrl: version read failed (%d)!", rev_err);
		ret = 0xffffffff;
		alder_pr_err("failed:%d", (set_err != 0) ? -1 : 0);
	} else if (version_id != 0 || mfg_id != 0x70 || start_bit != 1) {
		alder_pr_err("Pinctrl: wrong version (version_id:0x%x mfg_id:0x%x start_bit:0x%x)",
			     version_id, mfg_id, start_bit);
		ret = 0xffffffff;
		alder_pr_err("failed:%d", (set_err != 0) ? -1 : 0);
	} else {
		alder_pr_info("Pinctrl: version OK");
		if (set_err) {
			ret = 0xffffffff;
			alder_pr_err("failed:%d", (set_err != 0) ? -1 : 0);
		}
	}

	for (i = 0; i < ARRAY_SIZE(alder_mht_pin_cfg); i++) {
		const struct alder_mht_pin_record *r = &alder_mht_pin_cfg[i];

		if (r->type == 2)
			tbl_err += qca_mht_mii_field_set(
				(r->port + 0xc400) * 0x1000, 2, 4, r->value);
		/* The vendor's type-3 records have no entries in this image. */
	}
	if (tbl_err) {
		ret = 0xffffffff;
		alder_pr_err("failed:%d", tbl_err);
	}
	return ret;
}

/* ---------------------------------------------------- Miami mode setup */

int mht_uniphy_mode_check(u32 serdes_id, u16 mask)
{
	u32 addr = qca_mht_serdes_addr_get(serdes_id);
	u16 v;

	if ((s32)addr == -1)
		return 0;
	v = qca808x_phy_mmd_read(addr, 1, 0x11b);
	if (v == 0xffff)
		return 0;
	return (v & mask) != 0;
}

int mht_port_speed_clock_set(u32 port, u32 speed)
{
	u32 rate;
	int ret;

	if (speed == 2500)
		rate = 312500000;
	else if (speed > 2500)
		goto unsupported;
	else if (speed == 1000)
		rate = 125000000;
	else if (speed > 1000)
		goto unsupported;
	else if (speed == 10)
		rate = 2500000;
	else if (speed == 100)
		rate = 25000000;
	else
		goto unsupported;

	ret = ssdk_mht_port_clk_rate_set(port, rate);
	if (ret == 0)
		return 0;
	alder_pr_err("Failed!");
	return -1;

unsupported:
	alder_pr_err("Not supported speed!");
	return -1;
}

int mht_uniphy_xpcs_speed_set(u32 port, u32 speed)
{
	u32 v;

	if (speed == 2500)
		v = 0x20;
	else if (speed > 2500)
		goto unsupported;
	else if (speed == 1000)
		v = 0x40;
	else if (speed > 1000)
		goto unsupported;
	else if (speed == 10)
		v = 0;
	else if (speed == 100)
		v = 0x2000;
	else
		goto unsupported;

	FUN_00107bf8(port, 0, 0x2060, v);
	return 0;

unsupported:
	alder_pr_err("Not supported speed!");
	return -1;
}

int mht_uniphy_uqxgmii_function_reset(int port)
{
	u32 addr = qca_mht_serdes_addr_get(1);
	u32 bit;

	if ((s32)addr == -1)
		return -1;
	bit = 1u << ((port - 1) & 0x1f);
	qca808x_phy_modify_mmd(addr, 1, 0x18c, bit, 0);
	alder_mdelay(1);
	qca808x_phy_modify_mmd(addr, 1, 0x18c, bit, bit);
	if (port == 1)
		FUN_00107bbc(3, 0x8000, 0x400, 0x400);
	else
		FUN_00107bf8(port, 0x8000, 0x20, 0x20);
	return 0;
}

int mht_uniphy_xpcs_autoneg_restart(int port)
{
	static const u8 port_to_mmd[4] = { 31, 26, 27, 28 };
	u32 mmd;
	u32 v;
	int i;

	if ((unsigned int)(port - 1) < 4) {
		mmd = port_to_mmd[port - 1];
	} else {
		alder_pr_err("failed for mht_port_id=%u", port);
		mmd = 0xffffffff;
	}
	FUN_00107bbc(mmd, 0, 0x200, 0x200);
	i = 501;
	alder_mdelay(1);
	v = FUN_00107b58(mmd, 0xffff8002);
	for (;;) {
		if (v & 1) {
			FUN_00107b7c(mmd, 0xffff8002, v & 0xfffe);
			return 0;
		}
		alder_mdelay(1);
		if (--i == 0)
			break;
		v = FUN_00107b58(mmd, 0xffff8002);
	}
	alder_pr_err("xpcs uniphy autoneg restart timeout");
	return -1;
}

int mht_port_link_update(u32 port, int link, int speed, int duplex)
{
	int st[3];
	int exp_speed = 1000, exp_duplex;
	u32 phy;
	int ret;

	if (link == 0)
		exp_duplex = 1;
	else {
		exp_speed = speed;
		exp_duplex = duplex;
	}
	phy = mdio_port_id_to_phy_addr_get(port);
	ret = qca808x_phy_fix_get_status(phy, st);
	if (ret) {
		alder_pr_err("%s() failed (%d)", "mht_port_link_update", -1);
		return -1;
	}
	if (st[0] != link || st[1] != exp_speed ||
	    (st[0] != 0 && st[2] != exp_duplex))
		alder_pr_warn("Link phy_port=%u phy_addr=%u set/cur: status=%d/%d speed=%d/%d duplex=%d/%d",
			      port, phy, link, st[0], exp_speed, st[1],
			      exp_duplex, st[2]);
	return 0;
}

/*
 * Vendor mht_interface_uqxgmii_mode_set 0x107c68.
 * Brings up SERDES1 + the XPCS for the UQXGMII (2.5G/5G/10G) path.
 */
int mht_interface_uqxgmii_mode_set(void)
{
	u32 addr, v;
	int port, ret;
	int i;

	if (ssdk_mht_clk_is_asserted("mht_gcc_srds1_sys_clk") &&
	    ssdk_mht_clk_deassert("mht_gcc_srds1_sys_clk")) {
		alder_pr_err("ssdk_mht_clk_deassert()");
		return -1;
	}

	addr = qca_mht_serdes_addr_get(1);
	if ((s32)addr == -1) {
		alder_pr_err("invalid uniphy_addr");
		return -1;
	}

	qca808x_phy_modify_mmd(addr, 1, 0x189, 0xfff, 0);

	for (port = 1; port < 5; port++) {
		ret = ssdk_mht_port_clk_en_set(port, 3, 0);
		if (ret) {
			alder_pr_err("ssdk_mht_port_clk_en_set()");
			return -1;
		}
	}

	if (ssdk_mht_clk_assert("mht_uniphy_xpcs_rst")) {
		alder_pr_err("reset xpcs");
		return -1;
	}

	qca808x_phy_modify_mii(addr, 6, 0x30, 0x30);
	qca808x_phy_modify_mmd(addr, 1, 0x11b, 0x1f00, 0x1000);
	qca808x_phy_modify_mmd(addr, 1, 0x180, 1, 1);

	for (port = 1; port < 5; port++) {
		ret = ssdk_mht_port_clk_reset(port, 3);
		if (ret) {
			alder_pr_err("ssdk_mht_port_clk_reset()");
			return -1;
		}
	}

	alder_mdelay(10);
	qca808x_phy_modify_mii(addr, 0, 0x40, 0);
	for (i = 0; i < 100; i++) {
		alder_mdelay(1);
		v = qca808x_phy_mmd_read(addr, 1, 0x78);
		if ((v >> 7) & 1)
			goto calibrated;
	}
	alder_pr_err("timeout");
	alder_pr_err("mht_uniphy_calibration()");
	return -1;

calibrated:
	qca808x_phy_modify_mmd(addr, 1, 0x20, 8, 8);

	if (ssdk_mht_clk_deassert("mht_uniphy_xpcs_rst")) {
		alder_pr_err("release XPCS");
		return -1;
	}

	for (port = 1; port < 5; port++) {
		u32 ephy = qca_mht_ephy_addr_get(port);

		if ((s32)ephy == -1) {
			alder_pr_err("ethphy software reset");
			return -1;
		}
		qca808x_phy_reset(ephy);
	}

	/* XPCS 10G-R link-up poll. */
	FUN_00107bbc(3, 7, 0xf, 0);
	for (i = 0; i < 100; i++) {
		alder_mdelay(1);
		v = FUN_00107b58(3, 0x20);
		if ((v & 0xffff) == 0xffff)
			continue;
		if ((v >> 12) & 1)
			break;
	}
	if (i == 100) {
		alder_pr_err("mht_uniphy_xpcs_10g_r_linkup()");
		return -1;
	}

	FUN_00107bbc(3, 0x8000, 0x200, 0x200);
	FUN_00107bbc(3, 0x8007, 0x1c00, 0x1400);
	FUN_00107b7c(3, 0xffff800a, 0x6018);
	FUN_00107bbc(3, 0x8000, 0x8000, 0x8000);

	/* XPCS software reset poll. */
	for (i = 0; i < 100; i++) {
		alder_mdelay(1);
		v = FUN_00107b58(3, 0xffff8000);
		if ((v & 0xffff) == 0xffff)
			continue;
		if (!((v >> 15) & 1))
			break;
	}
	if (i == 100) {
		alder_pr_err("xpcs software reset");
		return -1;
	}

	for (port = 1; port < 5; port++) {
		FUN_00107bf8(port, 0x8001, 0x109, 9);
		FUN_00107bf8(port, 0, 0x3060, 0x1040);
		FUN_00107bf8(port, 0x8004, 1, 1);
	}

	v = FUN_00107b58(3, 0x14);
	if ((v & 0xffff) == 0xffff) {
		alder_pr_err("PHY_INVALID_DATA from 0x%02x, %s", 3,
			     "MHT_UNIPHY_MMD3_AN_LP_BASE_ABL2");
		return -1;
	}
	if (!(((v & 0xffff) >> 6) & 1)) {
		alder_pr_err("!MHT_UNIPHY_MMD3_XPCS_EEE_CAP (0x%08x)", v);
		return -1;
	}

	FUN_00107bbc(3, 0x8006, 0xf40, 0x140);
	FUN_00107bbc(3, 0x8008, 0x1fff, 0x16ca);
	FUN_00107bbc(3, 0x8009, 0x1fff, 0x1cc8);
	FUN_00107bbc(3, 0x800b, 0x101, 0x101);
	FUN_00107bbc(3, 0x8006, 3, 3);

	for (port = 1; port < 5; port++) {
		ret = ssdk_mht_port_clk_en_set(port, 3, 1);
		if (ret)
			return ret;
		ret = ssdk_mht_port_clk_reset(port, 3);
		if (ret)
			return ret;
	}
	return 0;
}
