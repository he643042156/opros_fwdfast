// SPDX-License-Identifier: GPL-2.0
/*
 * alder_port_mac.c - vendor port-MAC register layer (WP4).
 *
 * Recovered from RouterOS 7.26beta7 alder_eth.ko (Ghidra image base
 * 0x100390 for .text).  Every function below is a byte-faithful port of the
 * vendor disassembly; the register offsets and read-modify-write masks are
 * taken from the AArch64 instructions, not from the decompiler output (the
 * decompiler lost several RMW masks and call arguments).
 *
 * Functions (vendor name -> source symbol):
 *	0x10df10 get_port_type			port_mac_type_get()
 *	0x10df98 port_mac_get			port_mac_get()
 *	0x10dfb8 port_mac_speed_set		port_mac_speed_set()
 *	0x10e178 port_mac_duplex_set		port_mac_duplex_set()
 *	0x10e1d0 port_mac_tx_status_set		port_mac_tx_status_set()
 *	0x10e258 port_mac_tx_status_set_both	port_mac_tx_status_set_both()
 *	0x10e27c port_mac_tx_status_get		port_mac_tx_status_get()
 *	0x10e2f8 port_mac_rx_status_set		port_mac_rx_status_set()
 *	0x10e388 port_mac_rx_status_set_both	port_mac_rx_status_set_both()
 *	0x10e3ac port_mac_rx_status_get		port_mac_rx_status_get()
 *	0x10e420 port_mac_txfc_status_set	port_mac_txfc_status_set()
 *	0x10e4b8 port_mac_txfc_status_set_both	port_mac_txfc_status_set_both()
 *	0x10e4dc port_mac_txfc_status_get	port_mac_txfc_status_get()
 *	0x10e558 port_mac_rxfc_status_set	port_mac_rxfc_status_set()
 *	0x10e5e8 port_mac_rxfc_status_set_both	port_mac_rxfc_status_set_both()
 *	0x10e60c port_mac_rxfc_status_get	port_mac_rxfc_status_get()
 *	0x10e688 port_bridge_txmac_set		port_bridge_txmac_set()
 *	0x10e6e0 port_mac_max_frame_size_set	port_mac_max_frame_size_set()
 *	0x10e858 port_mac_max_frame_size_set_both
 *	0x10e87c port_mac_max_frame_size_get	port_mac_max_frame_size_get()
 *	0x10e8f8 port_mac_reset_stats		port_mac_reset_stats()
 *	0x10e990 port_mac_reset_stats_both	port_mac_reset_stats_both()
 *	0x10e9ac port_mac_mib_status_set	port_mac_mib_status_set()
 *	0x10ea58 port_mac_mib_status_set_both	port_mac_mib_status_set_both()
 *	0x10deb8/0x10dee8/0x10df10/0x10ea80/0x10eab0  register accessor clones
 *	0x107a68 _isisc_frame_max_size_set
 *	0x107b10 _isisc_frame_max_size_get
 *	0x107b58/0x107b7c/0x107bbc/0x107bf8  MHT XMMD helpers
 *
 * Port encoding: the "port argument" is (port_id & 0xffff) |
 * (forced_mac_type << 16).  Forced type 1 selects the GMAC register block at
 * port_id*0x200, forced type 2 the XGMAC block at 0x4fc000 + port_id*0x4000.
 * With no forced type the per-port MAC class is read from
 * glb.port[port_id - 1].state (1 = GMAC, 2 = XGMAC).
 *
 * Cross-package dependencies (implemented by WP2/WP3, not here):
 *	qca_mht_mii_field_set/get, qca_mht_serdes_addr_get
 *	qca808x_phy_mmd_read/write
 * WP1 headers do not declare them; the prototypes below are the vendor
 * signatures and must be matched by the owning work package (documented in
 * NOTES_WP4.md).
 */
#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/io.h>
#include <linux/delay.h>

#include "alder_eth.h"
#include "alder_ppe.h"
#include "alder_uniphy.h"

/* defined in alder_adpt_hppe.c */
void adpt_hppe_port_xgmac_promiscuous_mode_set(u32 port);

/* ------------------------------------------------ external WP2/WP3 helpers */

extern int qca_mht_mii_field_set(u32 addr, u32 lsb, u32 width, u32 val);
extern int qca_mht_mii_field_get(u32 addr, u32 lsb, u32 width, u32 *val);
extern u32 qca_mht_serdes_addr_get(u32 idx);
extern u16 qca808x_phy_mmd_read(u32 phy_addr, u32 mmd, u32 reg);
extern void qca808x_phy_mmd_write(u32 phy_addr, u32 mmd, u32 reg, u16 val);

/* -------------------------------------------------- WP4 exported functions */

u32 port_mac_type_get(const char *caller, u32 *port_cfg);
u32 port_mac_get(void (*get)(u32 port_cfg, u32 *val), u32 port_cfg);
void port_mac_speed_set(u32 port_cfg, u32 speed);
void port_mac_duplex_set(u32 port_cfg, int duplex);
void port_mac_tx_status_set(u32 port_cfg, int enable);
void port_mac_tx_status_set_both(u32 port, int enable);
void port_mac_tx_status_get(u32 port_cfg, u32 *out);
void port_mac_rx_status_set(u32 port_cfg, int enable);
void port_mac_rx_status_set_both(u32 port, int enable);
void port_mac_rx_status_get(u32 port_cfg, u32 *out);
void port_mac_txfc_status_set(u32 port_cfg, int enable);
void port_mac_txfc_status_set_both(u32 port, int enable);
void port_mac_txfc_status_get(u32 port_cfg, u32 *out);
void port_mac_rxfc_status_set(u32 port_cfg, int enable);
void port_mac_rxfc_status_set_both(u32 port, int enable);
void port_mac_rxfc_status_get(u32 port_cfg, u32 *out);
void port_bridge_txmac_set(u32 port_cfg, int enable);
void port_mac_max_frame_size_set(u32 port_cfg, u32 size);
void port_mac_max_frame_size_set_both(u32 port, u32 size);
void port_mac_max_frame_size_get(u32 port_cfg, u32 *out);
void port_mac_reset_stats(u32 port_cfg);
void port_mac_reset_stats_both(u32 port);
void port_mac_mib_status_set(u32 port_cfg, u32 enable);
void port_mac_mib_status_set_both(u32 port, u32 enable);
int _isisc_frame_max_size_set(u32 size);
int _isisc_frame_max_size_get(u32 *size);
u16 FUN_00107b58(u32 mmd, u32 reg);
void FUN_00107b7c(u32 mmd, u32 reg, u16 val);
void FUN_00107bbc(u32 mmd, u32 reg, u16 mask, u16 val);
void FUN_00107bf8(u32 port, u32 reg, u16 mask, u16 val);

/* ------------------------------------------------------- register accessor */

/*
 * Vendor clones at 0x10deb8 (read) and 0x10dee8 (write): dmb oshld after the
 * load, dmb oshst before the store and dsb st after it.
 */
static inline u32 pmac_rd(u32 off)
{
	u32 val = readl(g_ioregs.ppe_base + off);

	asm volatile("dmb oshld" ::: "memory");
	return val;
}

static inline void pmac_wr(u32 off, u32 val)
{
	asm volatile("dmb oshst" ::: "memory");
	writel(val, g_ioregs.ppe_base + off);
	asm volatile("dsb st" ::: "memory");
}

/* ------------------------------------------------------------- port type */

/*
 * 0x10df10.  Splits the encoded port argument, validates the port id against
 * ipq->port_num and returns the MAC class: 1 = GMAC, 2 = XGMAC.  The upper
 * 16 bits of the caller's argument override the per-port class.  The vendor
 * truncates the caller's u32 in place before reading the override, so the
 * override must be captured first.
 */
u32 port_mac_type_get(const char *caller, u32 *port_cfg)
{
	u32 cfg = *port_cfg;
	u32 port = cfg & 0xffff;
	u32 type = cfg >> 16;

	*port_cfg = port;

	if (port == 0 || port > ipq->port_num) {
		alder_pr_err("%s: error: %s() - invalid port %d!\n",
			     __func__, caller, port);
		return 0;
	}

	if (type)
		return type;

	return glb.port[port - 1].state;
}

/*
 * 0x10df98.  Generic getter trampoline.  The getter writes the value through
 * the second argument and the trampoline returns it.
 */
u32 port_mac_get(void (*get)(u32 port_cfg, u32 *val), u32 port_cfg)
{
	u32 val = 0;

	get(port_cfg, &val);
	return val;
}

/* --------------------------------------------------------------- GMAC/XGMAC */

#define PMAC_GMAC_CTRL2(port)		((port) * 0x200 + 0xe00)
#define PMAC_GMAC_SPEED(port)		((port) * 0x200 + 0xe04)
#define PMAC_GMAC_MAXFRM(port)		((port) * 0x200 + 0x1030)
#define PMAC_GMAC_MAXFRM2(port)		((port) * 0x200 + 0x1018)
#define PMAC_GMAC_MAXFRM3(port)		((port) * 0x200 + 0x101c)
#define PMAC_GMAC_MAXFRM_RD(port)	((port) * 0x200 + 0xe18)
#define PMAC_GMAC_STATS(port)		((port) * 0x200 + 0xe34)

#define PMAC_XGMAC_CFG(port)		((port) * 0x4000 + 0x4fc004)
#define PMAC_XGMAC_TXFC(port)		((port) * 0x4000 + 0x4fc070)
#define PMAC_XGMAC_RXFC(port)		((port) * 0x4000 + 0x4fc090)
#define PMAC_XGMAC_STATS(port)		((port) * 0x4000 + 0x4fc800)
#define PMAC_XGMAC_MAXFRM(port)		((port) * 0x4000 + 0x500004)
#define PMAC_XGMAC_MAXFRM2(port)	((port) * 0x4000 + 0x50000c)

void port_mac_speed_set(u32 port_cfg, u32 speed)
{
	u32 port = port_cfg;
	u32 type = port_mac_type_get(__func__, &port);
	u32 reg, val, hi, byte, mode;
	bool is_d;

	if (type == 1) {
		reg = PMAC_GMAC_SPEED(port);
		(void)pmac_rd(reg);

		switch (speed) {
		case 2500:
			alder_pr_warn("warning: phy port %d: try to set GMAC to 2.5G!\n",
				      port);
			/*
			 * Vendor: only when the board is both IPQ9574 and the
			 * 0x01000000 runtime bit is set is the 2.5G encoding (4)
			 * used, otherwise plain 1000M (2).
			 */
			val = ((g_board_info & 0x11000000) == 0x11000000) ?
			      4 : 2;
			break;
		case 1000:
			val = 2;
			break;
		case 10:
			val = 0;
			break;
		case 100:
			val = 1;
			break;
		default:
			return;
		}
		/* Vendor writes the 2-bit speed code only (no RMW). */
		pmac_wr(reg, val);
		return;
	}

	if (type != 2)
		return;

	mode = uniphy_mac_mode_by_port(port);
	if (mode == 0xff)
		return;

	reg = (port + 0x13f) << 14;
	val = pmac_rd(reg);
	hi = (val >> 24) & 0x1f;
	is_d = (mode == 0x0d || mode == 0x15);

	switch (speed) {
	case 10000:
		byte = hi | (is_d ? 0x80 : 0);
		break;
	case 5000:
		byte = hi | 0xa0;
		break;
	case 2500:
		byte = hi | 0x40 | (is_d ? 0x80 : 0);
		break;
	case 1000:
	case 100:
	case 10:
		byte = hi | 0x60;
		break;
	default:
		pmac_wr(reg, val | 0x10000);
		return;
	}

	pmac_wr(reg, (val & 0x00ffffff) | (byte << 24) | 0x10000);
}

void port_mac_duplex_set(u32 port_cfg, int duplex)
{
	u32 port = port_cfg;
	u32 type = port_mac_type_get(__func__, &port);
	u32 reg, val;

	if (type != 1)
		return;

	reg = PMAC_GMAC_CTRL2(port);
	val = pmac_rd(reg);
	val = (val & ~0x10u) | ((duplex != 0) ? 0x10 : 0);
	pmac_wr(reg, val);
}

void port_mac_tx_status_set(u32 port_cfg, int enable)
{
	u32 port = port_cfg;
	u32 type = port_mac_type_get(__func__, &port);
	u32 reg, val;
	u32 en = (enable != 0);

	if (type == 1) {
		reg = PMAC_GMAC_CTRL2(port);
		val = pmac_rd(reg);
		val = (val & ~2u) | (en << 1);
		pmac_wr(reg, val);
	} else if (type == 2) {
		reg = (port + 0x13f) << 14;
		val = pmac_rd(reg);
		val = (val & ~1u) | en;
		pmac_wr(reg, val);
	}
}

void port_mac_tx_status_set_both(u32 port, int enable)
{
	port_mac_tx_status_set((port & 0xffff) | 0x10000, enable);
	port_mac_tx_status_set((port & 0xffff) | 0x20000, enable);
}

void port_mac_tx_status_get(u32 port_cfg, u32 *out)
{
	u32 port = port_cfg;
	u32 type;

	if (!out)
		return;

	type = port_mac_type_get(__func__, &port);
	if (type == 1) {
		*out = (pmac_rd(PMAC_GMAC_CTRL2(port)) >> 1) & 1;
	} else if (type == 2) {
		*out = pmac_rd(PMAC_XGMAC_CFG(port)) & 1;
	} else {
		*out = 0;
	}
}

void port_mac_rx_status_set(u32 port_cfg, int enable)
{
	u32 port = port_cfg;
	u32 type = port_mac_type_get(__func__, &port);
	u32 reg, val;
	u32 en = (enable != 0);

	if (type == 1) {
		reg = PMAC_GMAC_CTRL2(port);
		val = pmac_rd(reg);
		val = (val & ~1u) | en;
		pmac_wr(reg, val);
	} else if (type == 2) {
		reg = PMAC_XGMAC_CFG(port);
		val = pmac_rd(reg);
		val = (val & ~7u) | (en | 6);
		pmac_wr(reg, val);
	}
}

void port_mac_rx_status_set_both(u32 port, int enable)
{
	port_mac_rx_status_set((port & 0xffff) | 0x10000, enable);
	port_mac_rx_status_set((port & 0xffff) | 0x20000, enable);
}

void port_mac_rx_status_get(u32 port_cfg, u32 *out)
{
	u32 port = port_cfg;
	u32 type;

	if (!out)
		return;

	type = port_mac_type_get(__func__, &port);
	if (type == 1) {
		*out = pmac_rd(PMAC_GMAC_CTRL2(port)) & 1;
	} else if (type == 2) {
		*out = pmac_rd(PMAC_XGMAC_CFG(port)) & 1;
	} else {
		*out = 0;
	}
}

void port_mac_txfc_status_set(u32 port_cfg, int enable)
{
	u32 port = port_cfg;
	u32 type = port_mac_type_get(__func__, &port);
	u32 reg, val;
	u32 en = (enable != 0);

	if (type == 1) {
		reg = PMAC_GMAC_CTRL2(port);
		val = pmac_rd(reg);
		val = (val & ~0x40u) | (en << 6);
		pmac_wr(reg, val);
	} else if (type == 2) {
		reg = PMAC_XGMAC_TXFC(port);
		val = pmac_rd(reg);
		/*
		 * Vendor: disabling clears bit1 only; enabling ORs
		 * 0xffff0002 into the whole register.
		 */
		val = enable ? (val | 0xffff0002u) : (val & ~2u);
		pmac_wr(reg, val);
	}
}

void port_mac_txfc_status_set_both(u32 port, int enable)
{
	port_mac_txfc_status_set((port & 0xffff) | 0x10000, enable);
	port_mac_txfc_status_set((port & 0xffff) | 0x20000, enable);
}

void port_mac_txfc_status_get(u32 port_cfg, u32 *out)
{
	u32 port = port_cfg;
	u32 type;

	if (!out)
		return;

	type = port_mac_type_get(__func__, &port);
	if (type == 1) {
		*out = (pmac_rd(PMAC_GMAC_CTRL2(port)) >> 6) & 1;
	} else if (type == 2) {
		*out = (pmac_rd(PMAC_XGMAC_TXFC(port)) >> 1) & 1;
	} else {
		*out = 0;
	}
}

void port_mac_rxfc_status_set(u32 port_cfg, int enable)
{
	u32 port = port_cfg;
	u32 type = port_mac_type_get(__func__, &port);
	u32 reg, val;
	u32 en = (enable != 0);

	if (type == 1) {
		reg = PMAC_GMAC_CTRL2(port);
		val = pmac_rd(reg);
		val = (val & ~0x20u) | (en << 5);
		pmac_wr(reg, val);
	} else if (type == 2) {
		reg = PMAC_XGMAC_RXFC(port);
		val = pmac_rd(reg);
		val = (val & ~1u) | en;
		pmac_wr(reg, val);
	}
}

void port_mac_rxfc_status_set_both(u32 port, int enable)
{
	port_mac_rxfc_status_set((port & 0xffff) | 0x10000, enable);
	port_mac_rxfc_status_set((port & 0xffff) | 0x20000, enable);
}

void port_mac_rxfc_status_get(u32 port_cfg, u32 *out)
{
	u32 port = port_cfg;
	u32 type;

	if (!out)
		return;

	type = port_mac_type_get(__func__, &port);
	if (type == 1) {
		*out = (pmac_rd(PMAC_GMAC_CTRL2(port)) >> 5) & 1;
	} else if (type == 2) {
		*out = pmac_rd(PMAC_XGMAC_RXFC(port)) & 1;
	} else {
		*out = 0;
	}
}

/*
 * 0x10e688.  Bridge TX-MAC enable lives in the shared port bridge register
 * ((port_id + 0x180c0) * 4 == 0x60300 + port_id*4), bit 16.
 */
void port_bridge_txmac_set(u32 port_cfg, int enable)
{
	u32 port = port_cfg;
	u32 reg, val;

	port_mac_type_get(__func__, &port);
	reg = (port + 0x180c0) << 2;
	val = pmac_rd(reg);
	val = (val & ~0x10000u) | ((enable != 0) ? 0x10000 : 0);
	pmac_wr(reg, val);
}

void port_mac_max_frame_size_set(u32 port_cfg, u32 size)
{
	u32 port = port_cfg;
	u32 type = port_mac_type_get(__func__, &port);
	u32 reg, val;

	if (size > 0x2400) {
		alder_pr_err("%s: error: frame %u > max %u\n",
			     __func__, size, 0x2400);
		return;
	}

	if (type == 1) {
		reg = PMAC_GMAC_MAXFRM(port - 1);
		val = pmac_rd(reg);
		val = (val & ~0x3fffu) | (size & 0x3fff);
		pmac_wr(reg, val);

		reg = PMAC_GMAC_MAXFRM2(port - 1);
		val = pmac_rd(reg);
		val = (val & 0xf0c000bfu) | ((size & 0x3fff) << 8) |
		      0x01000000u;
		pmac_wr(reg, val);

		reg = PMAC_GMAC_MAXFRM3(port - 1);
		val = pmac_rd(reg);
		val = (val & 0xffff00ffu) | 0xc00;
		pmac_wr(reg, val);
	} else if (type == 2) {
		reg = (port + 0x13f) << 14;
		val = pmac_rd(reg);
		pmac_wr(reg, val | 0x10000);

		reg = PMAC_XGMAC_MAXFRM(port - 1);
		val = pmac_rd(reg);
		val = (val & 0xc000ff3fu) | ((size & 0x3fff) << 16) | 0x40;
		pmac_wr(reg, val);

		reg = PMAC_XGMAC_MAXFRM2(port - 1);
		val = pmac_rd(reg);
		val = (val & 0xffff0000u) | ((val & 0xfef0u) | 0x10b);
		pmac_wr(reg, val);

		adpt_hppe_port_xgmac_promiscuous_mode_set(port);
	}
}

void port_mac_max_frame_size_set_both(u32 port, u32 size)
{
	port_mac_max_frame_size_set((port & 0xffff) | 0x10000, size);
	port_mac_max_frame_size_set((port & 0xffff) | 0x20000, size);
}

void port_mac_max_frame_size_get(u32 port_cfg, u32 *out)
{
	u32 port = port_cfg;
	u32 type;

	if (!out)
		return;

	type = port_mac_type_get(__func__, &port);
	if (type == 1) {
		*out = (pmac_rd(PMAC_GMAC_MAXFRM_RD(port)) >> 8) & 0x3fff;
	} else if (type == 2) {
		*out = (pmac_rd(PMAC_XGMAC_CFG(port)) >> 16) & 0x3fff;
	} else {
		*out = 0;
	}
}

void port_mac_reset_stats(u32 port_cfg)
{
	u32 port = port_cfg;
	u32 type = port_mac_type_get(__func__, &port);
	u32 reg, val, val2;

	if (type == 1) {
		reg = PMAC_GMAC_STATS(port);
		val = pmac_rd(reg);
		val2 = val | 2;
		pmac_wr(reg, val2);
		/* second write: ((val | 2) & ~3) | 1, upper bits kept */
		pmac_wr(reg, (val2 & ~3u) | 1);
	} else if (type == 2) {
		reg = PMAC_XGMAC_STATS(port);
		val = pmac_rd(reg);
		pmac_wr(reg, (val & 0xffffff00u) | ((val & 0xf7u) | 1));
	}
}

void port_mac_reset_stats_both(u32 port)
{
	port_mac_reset_stats((port & 0xffff) | 0x10000);
	port_mac_reset_stats((port & 0xffff) | 0x20000);
}

void port_mac_mib_status_set(u32 port_cfg, u32 enable)
{
	u32 port = port_cfg;
	u32 type = port_mac_type_get(__func__, &port);
	u32 reg, val, add;

	if (type == 1) {
		reg = PMAC_GMAC_STATS(port);
		val = pmac_rd(reg);
		add = ((enable != 0) << 2) | 1;
		pmac_wr(reg, (val & 0xffffff00u) |
			     ((val & 0xf9u) | add));
	} else if (type == 2) {
		reg = PMAC_XGMAC_STATS(port);
		val = pmac_rd(reg);
		add = (enable & 1) << 2;
		pmac_wr(reg, (val & 0xffffff00u) |
			     ((val & 0xf3u) | add));
	}
}

void port_mac_mib_status_set_both(u32 port, u32 enable)
{
	port_mac_mib_status_set((port & 0xffff) | 0x10000, enable);
	port_mac_mib_status_set((port & 0xffff) | 0x20000, enable);
}

/* --------------------------------------------------------- ISISC / MHT XMMD */

/*
 * 0x107a68.  ISISC frame size: max 0x2400, then program MMD 0x0e at
 * "address 0x78, device 0" and the 0x0b field of "address 0xc8, device 8".
 */
int _isisc_frame_max_size_set(u32 size)
{
	int ret;

	if (size > 0x2400) {
		alder_pr_err("%s: error: frame %u > max %u\n",
			     __func__, size, 0x2400);
		return -1;
	}

	ret = qca_mht_mii_field_set(0x78, 0, 0x0e, size);
	if (ret) {
		alder_pr_err("%s: error: mht mii field set failed (%d)\n",
			     __func__, ret);
		return ret;
	}

	ret = qca_mht_mii_field_set(200, 8, 8, 0x0b);
	if (ret)
		alder_pr_err("%s: error: mht mii field set failed (%d)\n",
			     __func__, ret);

	return ret;
}

int _isisc_frame_max_size_get(u32 *size)
{
	int ret;

	ret = qca_mht_mii_field_get(0x78, 0, 0x0e, size);
	if (ret)
		alder_pr_err("%s: error: mht mii field get failed (%d)\n",
			     __func__, ret);

	return ret;
}

/*
 * The four MHT XMMD helpers are exported because WP3's alder_ssdk_mht.c
 * calls them (vendor cross-cluster calls 0x108358 -> 0x107bbc/0x107bf8).
 * Signatures are the ones WP3 declares in its own extern block.
 */
#define MHT_SERDES_DEV	2

/* 0x107b58: read MMD register through the MHT serdes address. */
u16 FUN_00107b58(u32 mmd, u32 reg)
{
	u32 addr = qca_mht_serdes_addr_get(MHT_SERDES_DEV);

	return qca808x_phy_mmd_read(addr, mmd, reg);
}

/* 0x107b7c: write MMD register, then read it back. */
void FUN_00107b7c(u32 mmd, u32 reg, u16 val)
{
	u32 addr = qca_mht_serdes_addr_get(MHT_SERDES_DEV);

	qca808x_phy_mmd_write(addr, mmd, reg, val);
	(void)FUN_00107b58(mmd, reg);
}

/* 0x107bbc: read/modify/write an MMD register with an explicit mask. */
void FUN_00107bbc(u32 mmd, u32 reg, u16 mask, u16 val)
{
	u16 cur = FUN_00107b58(mmd, reg);

	FUN_00107b7c(mmd, reg, (cur & ~mask) | val);
}

/*
 * 0x107bf8.  Per-XPCS-port MMD device translation, then modify.  The vendor
 * byte table lives in .rodata.cst4 (0x1429b8): 1f 1a 1b 1c.
 */
void FUN_00107bf8(u32 port, u32 reg, u16 mask, u16 val)
{
	static const u8 xpcs_port_to_mmd[4] = { 0x1f, 0x1a, 0x1b, 0x1c };
	u32 dev;

	if (port - 1 < 4) {
		dev = xpcs_port_to_mmd[port - 1];
	} else {
		alder_pr_err("%s: error: invalid port %d!\n",
			     "mht_uniphy_xpcs_port_to_mmd", port);
		dev = 0xffffffffu;
	}

	FUN_00107bbc(dev, reg, mask, val);
}
