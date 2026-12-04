/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * en7581_gsw_regs.h - Airoha EN7581 integrated GSW (MT7531-family) registers.
 *
 * PROVENANCE (WP0): salvaged from the PONWRT pre-removal ffsw tree,
 * /tmp/ffsw_survey/drivers/net/dsa/mt7530.h (which is the in-tree
 * drivers/net/dsa/mt7530.h plus the ffsw additions), and cross-checked
 * against drivers/net/dsa/mt7530.c and mt7530-ffsw.c.  The EN7581 GSW
 * exposes the MT7531 register interface: 32-bit MMIO over a 0x8000 window,
 * indirect PHY access through MT7531_PHY_IAC at 0x701c.
 *
 * The register values are facts read out of the GPL driver; the definitions
 * are re-expressed here so the backend never includes a DSA-private header.
 * WP4 (en7581_gsw.c / en7581_switch_ops.c) consumes this file.
 *
 * Salvage notes:
 *  - MT7531_GPIO_MODE1 and MT753X_CPORT_SPTAG_CFG are the same offset
 *    (0x7c10).  On EN7581 it is CPORT_SPTAG_CFG; the GPIO meaning belongs
 *    to MT7531 boards.  Keep both names but never program GPIO mode here.
 *  - ffsw's mt7530_ffsw_setup() is the reference init sequence; the exact
 *    register writes are reproduced in WP4, not in this header.
 *  - The MTK special tag is NOT inserted in the frame by this backend: the
 *    same 16-bit value travels in the QDMA TX/RX descriptor SP_TAG/SPTAG
 *    fields (see en7581_regs.h).  MTK_HDR_* below document the encoding.
 *
 * FFsw sequence map for WP4 (source: mt7530-ffsw.c, section 6 of
 * EVIDENCE_FFSW_SALVAGE.md) and the register groups this header provides:
 *
 *   mt7530_ffsw_setup()            MT753X_MFC, MIB_CCR, PMCR, PCR, PSC,
 *                                  MT7531_DBG_CNT, PVC, MT7531_CFC, AGC,
 *                                  MT753X_CPORT_SPTAG_CFG, VTU (vlan0),
 *                                  FDB flush; plus the DSA setup half:
 *                                  SYS_CTRL, TRAP, CREV, TOP_SIG_SR,
 *                                  GPIO_MODE0/1, CORE_PLL_GROUP*.
 *   _port_enable/_disable          PCR matrix + PMCR force bits
 *   _link_up/_link_down            MT753X_PMCR_P
 *   _set_port_matrix               MT7530_PCR_P
 *   _vlan_add/_vlan_del/_filtering VAWD1/VAWD2/VTCR, PPBV1, PVC
 *   _fdb_add/_fdb_add_static/_del  ATA1/ATA2/ATWD/ATC/TSRA1/TSRA2/ATRD
 *   _stp_set                       MT7530_SSP_P
 *   _bridge_flags                  MT753X_MFC, PSC SA_DIS
 *   _set_ageing_time               MT7530_AAC
 *   _change_mtu                    MT7530_GMACCR
 *   _get_stats64/_ethtool_stats    MT7530_PORT_MIB_COUNTER + MIB_CCR
 *   _set_pvid/_frame_types/        MT7530_PPBV1_P, PVC ACC_FRM
 *   _ingress_filtering/_learning   PSC SA_DIS
 *   _dump                          all of the above (debug)
 */
#ifndef _EN7581_GSW_REGS_H
#define _EN7581_GSW_REGS_H

#include <linux/types.h>
#include <linux/bits.h>
#include <linux/bitfield.h>
#include <linux/build_bug.h>

/* ------------------------------------------------------------------ */
/* GSW global / chip identification                                   */
/* ------------------------------------------------------------------ */

#define EN7581_GSW_NUM_PORTS		7
#define EN7581_GSW_NUM_PHYS		5
#define EN7581_GSW_NUM_FDB_RECORDS	2048
#define EN7581_GSW_ALL_MEMBERS		0xff
#define EN7581_GSW_CPU_PORT		6
#define EN7581_GSW_USER_PMAP		(BIT(2) | BIT(3) | BIT(4))

/* ARL global control */
#define MT753X_AGC			0x0c
#define  LOCAL_EN			BIT(7)

/* MAC forward control (broadcast/unknown-multicast/unknown-unicast FFP) */
#define MT753X_MFC			0x10
#define  BC_FFP_MASK			GENMASK(31, 24)
#define  BC_FFP(x)			FIELD_PREP(BC_FFP_MASK, x)
#define  UNM_FFP_MASK			GENMASK(23, 16)
#define  UNM_FFP(x)			FIELD_PREP(UNM_FFP_MASK, x)
#define  UNU_FFP_MASK			GENMASK(15, 8)
#define  UNU_FFP(x)			FIELD_PREP(UNU_FFP_MASK, x)
#define  MT7530_CPU_EN			BIT(7)
#define  MT7530_CPU_PORT_MASK		GENMASK(6, 4)
#define  MT7530_CPU_PORT(x)		FIELD_PREP(MT7530_CPU_PORT_MASK, x)
#define  MT7530_MIRROR_EN		BIT(3)
#define  MT7530_MIRROR_PORT_MASK	GENMASK(2, 0)
#define  MT7530_MIRROR_PORT_GET(x)	FIELD_GET(MT7530_MIRROR_PORT_MASK, x)
#define  MT7530_MIRROR_PORT_SET(x)	FIELD_PREP(MT7530_MIRROR_PORT_MASK, x)
#define  MT7531_QRY_FFP_MASK		GENMASK(7, 0)
#define  MT7531_QRY_FFP(x)		FIELD_PREP(MT7531_QRY_FFP_MASK, x)

/* CPU forward control */
#define MT7531_CFC			0x4
#define  MT7531_MIRROR_EN		BIT(19)
#define  MT7531_MIRROR_PORT_MASK	GENMASK(18, 16)
#define  MT7531_MIRROR_PORT_GET(x)	FIELD_GET(MT7531_MIRROR_PORT_MASK, x)
#define  MT7531_MIRROR_PORT_SET(x)	FIELD_PREP(MT7531_MIRROR_PORT_MASK, x)
#define  MT7531_CPU_PMAP_MASK		GENMASK(7, 0)
#define  MT7531_CPU_PMAP(x)		FIELD_PREP(MT7531_CPU_PMAP_MASK, x)

/* System control / reset (reference: mt7530.c mt7530_setup) */
#define MT7530_SYS_CTRL			0x7000
#define  SYS_CTRL_PHY_RST		BIT(2)
#define  SYS_CTRL_SW_RST		BIT(1)
#define  SYS_CTRL_REG_RST		BIT(0)

#define MT7530_SYS_INT_EN		0x7008
#define MT7530_SYS_INT_STS		0x700c

/* Chip revision / ID */
#define MT7530_CREV			0x7ffc
#define  CHIP_NAME_SHIFT		16
#define  MT7530_ID			0x7530

#define MT7531_CREV			0x781c
#define MT7531_CHIP_REV			0x781c	/* same register, DSA name */
#define  CHIP_REV_M			0x0f
#define  MT7531_ID			0x7531

/*
 * GSW setup-sequence registers.  mt7531_setup()/mt7531_setup_common() use
 * these; ffsw's mt7530_ffsw_setup() ran *after* the DSA setup, so the
 * standalone backend must reproduce both halves (see NOTES section 11.2).
 */
#define MT7530_TOP_SIG_CTRL		0x7808
#define  TOP_SIG_CTRL_NORMAL		(BIT(17) | BIT(16))

#define MT7531_TOP_SIG_SR		0x780c
#define  PAD_DUAL_SGMII_EN		BIT(1)
#define  PAD_MCM_SMI_EN			BIT(0)

#define MT7530_IO_DRV_CR		0x7810
#define  P5_IO_CLK_DRV(x)		((x) & 0x3)
#define  P5_IO_DATA_DRV(x)		(((x) & 0x3) << 4)

#define MT7531_GPIO_MODE0		0x7c0c
#define  MT7531_GPIO0_MASK		GENMASK(3, 0)
#define  MT7531_GPIO0_INTERRUPT		1

/* MT7531: GPIO 11/12 MDC/MDIO mux; EN7581: CPORT_SPTAG_CFG (0x7c10). */
#define MT7531_GPIO_MODE1		0x7c10
#define  MT7531_GPIO11_RG_RXD2_MASK	GENMASK(15, 12)
#define  MT7531_EXT_P_MDC_11		(2 << 12)
#define  MT7531_GPIO12_RG_RXD3_MASK	GENMASK(19, 16)
#define  MT7531_EXT_P_MDIO_12		(2 << 16)

#define MT7531_PLLGP_EN			0x7820
#define  EN_COREPLL			BIT(2)
#define  SW_CLKSW			BIT(1)
#define  SW_PLLGP			BIT(0)

#define MT7531_PLLGP_CR0		0x78a8
#define  RG_COREPLL_EN			BIT(22)
#define  RG_COREPLL_POSDIV_S		23
#define  RG_COREPLL_POSDIV_M		0x3800000
#define  RG_COREPLL_SDM_PCW_S		1
#define  RG_COREPLL_SDM_PCW_M		0x3ffffe
#define  RG_COREPLL_SDM_PCW_CHG		BIT(0)

#define MT7531_ANA_PLLGP_CR2		0x78b0
#define MT7531_ANA_PLLGP_CR5		0x78bc

/* RGMII/SGMII clock generation (mt7531_pll_setup reference) */
#define MT7531_CLKGEN_CTRL		0x7500
#define  CLK_SKEW_OUT(x)		(((x) & 0x3) << 8)
#define  CLK_SKEW_OUT_MASK		GENMASK(9, 8)
#define  CLK_SKEW_IN(x)			(((x) & 0x3) << 6)
#define  CLK_SKEW_IN_MASK		GENMASK(7, 6)
#define  RXCLK_NO_DELAY			BIT(5)
#define  TXCLK_NO_REVERSE		BIT(4)
#define  GP_MODE(x)			(((x) & 0x3) << 1)
#define  GP_MODE_MASK			GENMASK(2, 1)
#define  GP_CLK_EN			BIT(0)

/* Internal GPHY C45 MMD registers (MDIO_MMD_VEND2), core PLL group. */
#define CORE_PLL_GROUP2			0x401
#define  RG_SYSPLL_EN_NORMAL		BIT(15)
#define  RG_SYSPLL_VODEN		BIT(14)
#define  RG_SYSPLL_LF			BIT(13)
#define  RG_SYSPLL_RST_DLY(x)		(((x) & 0x3) << 12)
#define  RG_SYSPLL_LVROD_EN		BIT(10)
#define  RG_SYSPLL_PREDIV(x)		(((x) & 0x3) << 8)
#define  RG_SYSPLL_POSDIV(x)		(((x) & 0x3) << 5)
#define  RG_SYSPLL_FBKSEL		BIT(4)
#define  RT_SYSPLL_EN_AFE_OLT		BIT(0)

#define CORE_PLL_GROUP4			0x403
#define  RG_SYSPLL_DDSFBK_EN		BIT(12)
#define  RG_SYSPLL_BIAS_EN		BIT(11)
#define  RG_SYSPLL_BIAS_LPF_EN		BIT(10)
#define  MT7531_RG_SYSPLL_DMY2		BIT(6)
#define  MT7531_PHY_PLL_OFF		BIT(5)
#define  MT7531_PHY_PLL_BYPASS_MODE	BIT(4)

#define CORE_PLL_GROUP5			0x404
#define  RG_LCDDS_PCW_NCPO1(x)		((x) & 0xffff)

#define CORE_PLL_GROUP6			0x405
#define  RG_LCDDS_PCW_NCPO0(x)		((x) & 0xffff)

#define CORE_PLL_GROUP7			0x406
#define  RG_LCDDS_PWDB			BIT(15)
#define  RG_LCDDS_ISO_EN		BIT(13)
#define  RG_LCCDS_C(x)			(((x) & 0x7) << 4)
#define  RG_LCDDS_PCW_NCPO_CHG		BIT(3)

#define CORE_PLL_GROUP10		0x409
#define  RG_LCDDS_SSC_DELTA(x)		((x) & 0xfff)

#define CORE_PLL_GROUP11		0x40a
#define  RG_LCDDS_SSC_DELTA1(x)		((x) & 0xfff)

#define CORE_GSWPLL_GRP1		0x40d
#define  RG_GSWPLL_PREDIV(x)		(((x) & 0x3) << 14)
#define  RG_GSWPLL_POSDIV_200M(x)	(((x) & 0x3) << 12)
#define  RG_GSWPLL_EN_PRE		BIT(11)
#define  RG_GSWPLL_FBKSEL		BIT(10)
#define  RG_GSWPLL_BP			BIT(9)
#define  RG_GSWPLL_BR			BIT(8)
#define  RG_GSWPLL_FBKDIV_200M(x)	((x) & 0xff)

#define CORE_GSWPLL_GRP2		0x40e
#define  RG_GSWPLL_POSDIV_500M(x)	(((x) & 0x3) << 8)
#define  RG_GSWPLL_FBKDIV_500M(x)	((x) & 0xff)

#define CORE_TRGMII_GSW_CLK_CG		0x410
#define  REG_GSWCK_EN			BIT(0)
#define  REG_TRGMIICK_EN		BIT(1)

/* Control-PHY address derivation (the GSW PHYs sit above the MDIO bus
 * address of the switch itself, as in the DSA driver). */
#define MT753X_CTRL_PHY_ADDR(addr)	(((addr) + 1) & 0x1f)

/* EN7581: CPORT special-tag control (shares 0x7c10 with MT7531 GPIO_MODE1) */
#define MT753X_CPORT_SPTAG_CFG		0x7c10
#define  CPORT_SW2FE_STAG_EN		BIT(1)
#define  CPORT_FE2SW_STAG_EN		BIT(0)

/* EN7581: internal GEPHY connection configuration (AN7583 additions) */
#define AN7583_GEPHY_CONN_CFG		0x7c14
#define  AN7583_CSR_DPHY_CKIN_SEL	BIT(31)
#define  AN7583_CSR_PHY_CORE_REG_CLK_SEL BIT(30)
#define  AN7583_CSR_ETHER_AFE_PWD	GENMASK(28, 24)

/* Trap / system interrupt */
#define MT753X_TRAP			0x7800
#define  MT7530_XTAL_MASK		(BIT(10) | BIT(9))
#define  MT7530_XTAL_25MHZ		(BIT(10) | BIT(9))
#define  MT7530_XTAL_40MHZ		BIT(10)
#define  MT7530_XTAL_20MHZ		BIT(9)
#define  MT7531_XTAL25			BIT(7)

#define MT753X_MTRAP			0x7804
#define  MT7530_P5_PHY0_SEL		BIT(20)
#define  MT7530_CHG_TRAP		BIT(16)
#define  MT7530_P5_MAC_SEL		BIT(13)
#define  MT7530_P6_DIS			BIT(8)
#define  MT7530_P5_RGMII_MODE		BIT(7)
#define  MT7530_P5_DIS			BIT(6)
#define  MT7530_PHY_INDIRECT_ACCESS	BIT(5)
#define  MT7531_CHG_STRAP		BIT(8)
#define  MT7531_PHY_EN			BIT(6)

/* P6 interface mode */
#define MT7530_P6ECR			0x7830
#define  P6_INTF_MODE_MASK		0x3
#define  P6_INTF_MODE(x)		((x) & 0x3)

/* ------------------------------------------------------------------ */
/* Per-port registers (stride 0x100 from 0x2000; PMCR at 0x3000)      */
/* ------------------------------------------------------------------ */

/* Port STP state (port MAC forwarding) */
#define MT7530_SSP_P(x)			(0x2000 + ((x) * 0x100))
#define  FID_PST(fid, state)		(((state) & 0x3) << ((fid) * 2))
#define  FID_PST_MASK(fid)		FID_PST(fid, 0x3)

enum en7581_gsw_stp_state {
	EN7581_GSW_STP_DISABLED = 0,
	EN7581_GSW_STP_BLOCKING = 1,
	EN7581_GSW_STP_LISTENING = 1,
	EN7581_GSW_STP_LEARNING = 2,
	EN7581_GSW_STP_FORWARDING = 3,
};

/* Port control: port matrix + VLAN mode */
#define MT7530_PCR_P(x)			(0x2004 + ((x) * 0x100))
#define  PORT_TX_MIR			BIT(9)
#define  PORT_RX_MIR			BIT(8)
#define  PORT_VLAN(x)			((x) & 0x3)

enum en7581_gsw_port_mode {
	EN7581_GSW_PORT_MATRIX_MODE = PORT_VLAN(0),
	EN7581_GSW_PORT_FALLBACK_MODE = PORT_VLAN(1),
	EN7581_GSW_PORT_SECURITY_MODE = PORT_VLAN(3),
};

#define  PCR_MATRIX(x)			(((x) & 0xff) << 16)
#define  PORT_PRI(x)			(((x) & 0x7) << 24)
#define  EG_TAG(x)			(((x) & 0x3) << 28)
#define  PCR_MATRIX_MASK		PCR_MATRIX(0xff)
#define  PCR_MATRIX_CLR			PCR_MATRIX(0)
#define  PCR_PORT_VLAN_MASK		PORT_VLAN(3)

/* Port security control */
#define MT7530_PSC_P(x)			(0x200c + ((x) * 0x100))
#define  SA_DIS				BIT(4)

/* Port VLAN control */
#define MT7530_PVC_P(x)			(0x2010 + ((x) * 0x100))
#define  PORT_SPEC_TAG			BIT(5)
#define  PVC_EG_TAG(x)			(((x) & 0x7) << 8)
#define  PVC_EG_TAG_MASK		PVC_EG_TAG(7)
#define  VLAN_ATTR(x)			(((x) & 0x3) << 6)
#define  VLAN_ATTR_MASK			VLAN_ATTR(3)
#define  ACC_FRM_MASK			GENMASK(1, 0)

enum en7581_gsw_vlan_port_eg_tag {
	EN7581_GSW_VLAN_EG_DISABLED = 0,
	EN7581_GSW_VLAN_EG_CONSISTENT = 1,
	EN7581_GSW_VLAN_EG_UNTAGGED = 4,
};

enum en7581_gsw_vlan_port_attr {
	EN7581_GSW_VLAN_USER = 0,
	EN7581_GSW_VLAN_TRANSPARENT = 3,
};

enum en7581_gsw_vlan_port_acc_frm {
	EN7581_GSW_VLAN_ACC_ALL = 0,
	EN7581_GSW_VLAN_ACC_TAGGED = 1,
	EN7581_GSW_VLAN_ACC_UNTAGGED = 2,
};

#define  STAG_VPID			(((x) & 0xffff) << 16)

/* Port-and-protocol based VLAN 1 (hardware PVID) */
#define MT7530_PPBV1_P(x)		(0x2014 + ((x) * 0x100))
#define  G0_PORT_VID(x)			(((x) & 0xfff) << 0)
#define  G0_PORT_VID_MASK		G0_PORT_VID(0xfff)
#define  G0_PORT_VID_DEF		G0_PORT_VID(0)

/* Port MAC control */
#define MT753X_PMCR_P(x)		(0x3000 + ((x) * 0x100))
#define  PMCR_IFG_XMIT_MASK		GENMASK(19, 18)
#define  PMCR_IFG_XMIT(x)		FIELD_PREP(PMCR_IFG_XMIT_MASK, x)
#define  PMCR_EXT_PHY			BIT(17)
#define  PMCR_MAC_MODE			BIT(16)
#define  MT7530_FORCE_MODE		BIT(15)
#define  PMCR_MAC_TX_EN			BIT(14)
#define  PMCR_MAC_RX_EN			BIT(13)
#define  PMCR_BACKOFF_EN		BIT(9)
#define  PMCR_BACKPR_EN			BIT(8)
#define  PMCR_FORCE_EEE1G		BIT(7)
#define  PMCR_FORCE_EEE100		BIT(6)
#define  PMCR_FORCE_RX_FC_EN		BIT(5)
#define  PMCR_FORCE_TX_FC_EN		BIT(4)
#define  PMCR_FORCE_SPEED_1000		BIT(3)
#define  PMCR_FORCE_SPEED_100		BIT(2)
#define  PMCR_FORCE_FDX			BIT(1)
#define  PMCR_FORCE_LNK			BIT(0)

#define  MT7531_FORCE_MODE_LNK		BIT(31)
#define  MT7531_FORCE_MODE_SPD		BIT(30)
#define  MT7531_FORCE_MODE_DPX		BIT(29)
#define  MT7531_FORCE_MODE_RX_FC	BIT(28)
#define  MT7531_FORCE_MODE_TX_FC	BIT(27)
#define  MT7531_FORCE_MODE_EEE100	BIT(26)
#define  MT7531_FORCE_MODE_EEE1G	BIT(25)
#define  MT7531_FORCE_MODE_MASK		(MT7531_FORCE_MODE_LNK | \
					 MT7531_FORCE_MODE_SPD | \
					 MT7531_FORCE_MODE_DPX | \
					 MT7531_FORCE_MODE_RX_FC | \
					 MT7531_FORCE_MODE_TX_FC | \
					 MT7531_FORCE_MODE_EEE100 | \
					 MT7531_FORCE_MODE_EEE1G)

#define  PMCR_LINK_SETTINGS_MASK	(PMCR_MAC_TX_EN | PMCR_MAC_RX_EN | \
					 PMCR_FORCE_EEE1G | \
					 PMCR_FORCE_EEE100 | \
					 PMCR_FORCE_RX_FC_EN | \
					 PMCR_FORCE_TX_FC_EN | \
					 PMCR_FORCE_SPEED_1000 | \
					 PMCR_FORCE_SPEED_100 | \
					 PMCR_FORCE_FDX | PMCR_FORCE_LNK)

/* Port MAC status (read-only link/speed mirror) */
#define MT7530_PMSR_P(x)		(0x3008 + (x) * 0x100)
#define  PMSR_EEE1G			BIT(7)
#define  PMSR_EEE100M			BIT(6)
#define  PMSR_RX_FC			BIT(5)
#define  PMSR_TX_FC			BIT(4)
#define  PMSR_SPEED_1000		BIT(3)
#define  PMSR_SPEED_100			BIT(2)
#define  PMSR_SPEED_10			0x00
#define  PMSR_SPEED_MASK		(PMSR_SPEED_100 | PMSR_SPEED_1000)
#define  PMSR_DPX			BIT(1)
#define  PMSR_LINK			BIT(0)

/* Port debug counter knock-out bit (required by the ffsw setup sequence) */
#define MT7531_DBG_CNT(x)		(0x3018 + (x) * 0x100)
#define  MT7531_DIS_CLR			BIT(31)

/* ------------------------------------------------------------------ */
/* Scheduler block: per-port egress rate limiter (TBF)                */
/*                                                                    */
/* Reference: MT7531 Reference Manual section 3 (Scheduler) and the   */
/* upstream DSA driver mt753x_tc_setup_qdisc_tbf() (mt7530.c:3298).   */
/* Each port owns a 0x100-stride block starting at 0x1040; the last   */
/* port (6) reaches 0x1640, so the Scheduler block spans 0x1000-0x16ff. */
/* The block is distinct from the PMCR/PCR/VTU windows this backend    */
/* already drives, and no vendor module on this board ever touches it. */
/* ------------------------------------------------------------------ */
#define MT753X_ERLCR_P(x)		(0x1040 + ((x) * 0x100))
#define  ERLCR_CIR_MASK			GENMASK(31, 16)
#define  ERLCR_EN_MASK			BIT(15)
#define  ERLCR_EXP_MASK			GENMASK(11, 8)
#define  ERLCR_TBF_MODE_MASK		BIT(7)
#define  ERLCR_MANT_MASK		GENMASK(6, 0)

/* Global egress rate-limiter control: burst credit accounting mode. */
#define MT753X_GERLCR			0x10e0
#define  EGR_BC_MASK			GENMASK(7, 0)
#define  EGR_BC_CRC			0x4	/* crc */
#define  EGR_BC_CRC_IPG_PREAMBLE	0x18	/* crc + ipg + preamble */

/* Scheduler aperture guard (do not widen without a hardware probe). */
#define EN7581_GSW_SCHED_START		0x1000
#define EN7581_GSW_SCHED_END		0x16ff

/* Global max RX packet length (frame size policy) */
#define MT7530_GMACCR			0x30e0
#define  MAX_RX_JUMBO(x)		((x) << 2)
#define  MAX_RX_JUMBO_MASK		GENMASK(5, 2)
#define  MAX_RX_PKT_LEN_MASK		GENMASK(1, 0)
#define  MAX_RX_PKT_LEN_1522		0x0
#define  MAX_RX_PKT_LEN_1536		0x1
#define  MAX_RX_PKT_LEN_1552		0x2
#define  MAX_RX_PKT_LEN_JUMBO		0x3

/* ------------------------------------------------------------------ */
/* MIB counters (per port 0x100 block at 0x4000)                      */
/* ------------------------------------------------------------------ */

#define MT7530_PORT_MIB_COUNTER(x)	(0x4000 + (x) * 0x100)
#define   MT7530_PORT_MIB_TX_DROP	0x00
#define   MT7530_PORT_MIB_TX_CRC_ERR	0x04
#define   MT7530_PORT_MIB_TX_UNICAST	0x08
#define   MT7530_PORT_MIB_TX_MULTICAST	0x0c
#define   MT7530_PORT_MIB_TX_BROADCAST	0x10
#define   MT7530_PORT_MIB_TX_COLLISION	0x14
#define   MT7530_PORT_MIB_TX_SINGLE_COLLISION 0x18
#define   MT7530_PORT_MIB_TX_MULTIPLE_COLLISION 0x1c
#define   MT7530_PORT_MIB_TX_DEFERRED	0x20
#define   MT7530_PORT_MIB_TX_LATE_COLLISION 0x24
#define   MT7530_PORT_MIB_TX_EXCESSIVE_COLLISION 0x28
#define   MT7530_PORT_MIB_TX_PAUSE	0x2c
#define   MT7530_PORT_MIB_TX_PKT_SZ_64	0x30
#define   MT7530_PORT_MIB_TX_PKT_SZ_65_TO_127 0x34
#define   MT7530_PORT_MIB_TX_PKT_SZ_128_TO_255 0x38
#define   MT7530_PORT_MIB_TX_PKT_SZ_256_TO_511 0x3c
#define   MT7530_PORT_MIB_TX_PKT_SZ_512_TO_1023 0x40
#define   MT7530_PORT_MIB_TX_PKT_SZ_1024_TO_MAX 0x44
#define   MT7530_PORT_MIB_TX_BYTES	0x48 /* 64 bytes */
#define   MT7530_PORT_MIB_RX_DROP	0x60
#define   MT7530_PORT_MIB_RX_FILTERING	0x64
#define   MT7530_PORT_MIB_RX_UNICAST	0x68
#define   MT7530_PORT_MIB_RX_MULTICAST	0x6c
#define   MT7530_PORT_MIB_RX_BROADCAST	0x70
#define   MT7530_PORT_MIB_RX_ALIGN_ERR	0x74
#define   MT7530_PORT_MIB_RX_CRC_ERR	0x78
#define   MT7530_PORT_MIB_RX_UNDER_SIZE_ERR 0x7c
#define   MT7530_PORT_MIB_RX_FRAG_ERR	0x80
#define   MT7530_PORT_MIB_RX_OVER_SZ_ERR 0x84
#define   MT7530_PORT_MIB_RX_JABBER_ERR	0x88
#define   MT7530_PORT_MIB_RX_PAUSE	0x8c
#define   MT7530_PORT_MIB_RX_PKT_SZ_64	0x90
#define   MT7530_PORT_MIB_RX_PKT_SZ_65_TO_127 0x94
#define   MT7530_PORT_MIB_RX_PKT_SZ_128_TO_255 0x98
#define   MT7530_PORT_MIB_RX_PKT_SZ_256_TO_511 0x9c
#define   MT7530_PORT_MIB_RX_PKT_SZ_512_TO_1023 0xa0
#define   MT7530_PORT_MIB_RX_PKT_SZ_1024_TO_MAX 0xa4
#define   MT7530_PORT_MIB_RX_BYTES	0xa8 /* 64 bytes */
#define   MT7530_PORT_MIB_RX_CTRL_DROP	0xb0
#define   MT7530_PORT_MIB_RX_INGRESS_DROP 0xb4
#define   MT7530_PORT_MIB_RX_ARL_DROP	0xb8

#define MT7530_MIB_CCR			0x4fe0
#define  CCR_MIB_ENABLE			BIT(31)
#define  CCR_RX_OCT_CNT_GOOD		BIT(7)
#define  CCR_RX_OCT_CNT_BAD		BIT(6)
#define  CCR_TX_OCT_CNT_GOOD		BIT(5)
#define  CCR_TX_OCT_CNT_BAD		BIT(4)
#define  CCR_MIB_FLUSH			(CCR_RX_OCT_CNT_GOOD | \
					 CCR_RX_OCT_CNT_BAD | \
					 CCR_TX_OCT_CNT_GOOD | \
					 CCR_TX_OCT_CNT_BAD)
#define  CCR_MIB_ACTIVATE		(CCR_MIB_ENABLE | \
					 CCR_RX_OCT_CNT_GOOD | \
					 CCR_RX_OCT_CNT_BAD | \
					 CCR_TX_OCT_CNT_GOOD | \
					 CCR_TX_OCT_CNT_BAD)

/* ------------------------------------------------------------------ */
/* ATU / FDB (address table)                                          */
/* ------------------------------------------------------------------ */

#define MT7530_ATA1			0x74
#define  STATIC_EMP			0
#define  STATIC_ENT			3
#define MT7530_ATA2			0x78
#define  ATA2_IVL			BIT(15)
#define  ATA2_FID(x)			(((x) & 0x7) << 12)

#define MT7530_ATWD			0x7c

#define MT7530_ATC			0x80
#define  ATC_HASH(x)			(((x) & 0xfff) << 16)
#define  ATC_BUSY			BIT(15)
#define  ATC_SRCH_END			BIT(14)
#define  ATC_SRCH_HIT			BIT(13)
#define  ATC_INVALID			BIT(12)
#define  ATC_MAT(x)			(((x) & 0xf) << 8)
#define  ATC_MAT_MACTAB			ATC_MAT(0)

enum en7581_gsw_fdb_cmd {
	EN7581_GSW_FDB_READ = 0,
	EN7581_GSW_FDB_WRITE = 1,
	EN7581_GSW_FDB_FLUSH = 2,
	EN7581_GSW_FDB_START = 4,
	EN7581_GSW_FDB_NEXT = 5,
};

#define MT7530_TSRA1			0x84
#define  MAC_BYTE_0			24
#define  MAC_BYTE_1			16
#define  MAC_BYTE_2			8
#define  MAC_BYTE_3			0
#define  MAC_BYTE_MASK			0xff

#define MT7530_TSRA2			0x88
#define  MAC_BYTE_4			24
#define  MAC_BYTE_5			16
#define  CVID				0
#define  CVID_MASK			0xfff

#define MT7530_ATRD			0x8c
#define  AGE_TIMER			24
#define  AGE_TIMER_MASK			0xff
#define  PORT_MAP			4
#define  PORT_MAP_MASK			0xff
#define  ENT_STATUS			2
#define  ENT_STATUS_MASK		0x3

/* ------------------------------------------------------------------ */
/* VTU / VLAN                                                         */
/* ------------------------------------------------------------------ */

#define MT7530_VTCR			0x90
#define  VTCR_BUSY			BIT(31)
#define  VTCR_INVALID			BIT(16)
#define  VTCR_FUNC(x)			(((x) & 0xf) << 12)
#define  VTCR_VID(x)			((x) & 0xfff)

enum en7581_gsw_vlan_cmd {
	EN7581_GSW_VTCR_RD_VID = 0,
	EN7581_GSW_VTCR_WR_VID = 1,
};

#define MT7530_VAWD1			0x94
#define  PORT_STAG			BIT(31)
#define  IVL_MAC			BIT(30)
#define  EG_CON				BIT(29)
#define  VTAG_EN			BIT(28)
#define  PORT_MEM(x)			(((x) & 0xff) << 16)
#define  FID(x)				(((x) & 0x7) << 1)
#define  VLAN_VALID			BIT(0)
#define  PORT_MEM_SHFT			16
#define  PORT_MEM_MASK			0xff

enum en7581_gsw_fid {
	EN7581_GSW_FID_STANDALONE = 0,
	EN7581_GSW_FID_BRIDGED = 1,
};

#define MT7530_VAWD2			0x98
#define  ETAG_CTRL_P(p, x)		(((x) & 0x3) << ((p) << 1))
#define  ETAG_CTRL_P_MASK(p)		ETAG_CTRL_P(p, 3)

enum en7581_gsw_vlan_egress_attr {
	EN7581_GSW_VLAN_EGRESS_UNTAG = 0,
	EN7581_GSW_VLAN_EGRESS_TAG = 2,
	EN7581_GSW_VLAN_EGRESS_STACK = 3,
};

/* Address ageing control */
#define MT7530_AAC			0xa0
#define  AGE_DIS			BIT(20)
#define  AGE_CNT_MASK			GENMASK(19, 12)
#define  AGE_CNT_MAX			0xff
#define  AGE_CNT(x)			(AGE_CNT_MASK & ((x) << 12))
#define  AGE_UNIT_MASK			GENMASK(11, 0)
#define  AGE_UNIT_MAX			0xfff
#define  AGE_UNIT(x)			(AGE_UNIT_MASK & (x))

/* ------------------------------------------------------------------ */
/* GSW MDIO indirect access (C22/C45)                                 */
/* ------------------------------------------------------------------ */

#define MT7531_PHY_IAC			0x701c
#define  MT7531_PHY_ACS_ST		BIT(31)
#define  MT7531_MDIO_REG_ADDR_MASK	(0x1f << 25)
#define  MT7531_MDIO_PHY_ADDR_MASK	(0x1f << 20)
#define  MT7531_MDIO_CMD_MASK		(0x3 << 18)
#define  MT7531_MDIO_ST_MASK		(0x3 << 16)
#define  MT7531_MDIO_RW_DATA_MASK	(0xffff)
#define  MT7531_MDIO_REG_ADDR(x)	(((x) & 0x1f) << 25)
#define  MT7531_MDIO_DEV_ADDR(x)	(((x) & 0x1f) << 25)
#define  MT7531_MDIO_PHY_ADDR(x)	(((x) & 0x1f) << 20)
#define  MT7531_MDIO_CMD(x)		(((x) & 0x3) << 18)
#define  MT7531_MDIO_ST(x)		(((x) & 0x3) << 16)

enum en7581_gsw_mdio_iac_cmd {
	EN7581_GSW_MDIO_ADDR = 0,
	EN7581_GSW_MDIO_WRITE = 1,
	EN7581_GSW_MDIO_READ = 2,
	EN7581_GSW_MDIO_READ_CL45 = 3,
};

enum en7581_gsw_mdio_st {
	EN7581_GSW_MDIO_ST_CL45 = 0,
	EN7581_GSW_MDIO_ST_CL22 = 1,
};

#define  MT7531_MDIO_CL22_READ		(MT7531_MDIO_ST(MT7531_MDIO_ST_CL22) | \
					 MT7531_MDIO_CMD(MT7531_MDIO_READ))
#define  MT7531_MDIO_CL22_WRITE		(MT7531_MDIO_ST(MT7531_MDIO_ST_CL22) | \
					 MT7531_MDIO_CMD(MT7531_MDIO_WRITE))
#define  MT7531_MDIO_CL45_ADDR		(MT7531_MDIO_ST(MT7531_MDIO_ST_CL45) | \
					 MT7531_MDIO_CMD(MT7531_MDIO_ADDR))
#define  MT7531_MDIO_CL45_READ		(MT7531_MDIO_ST(MT7531_MDIO_ST_CL45) | \
					 MT7531_MDIO_CMD(MT7531_MDIO_READ))
#define  MT7531_MDIO_CL45_WRITE		(MT7531_MDIO_ST(MT7531_MDIO_ST_CL45) | \
					 MT7531_MDIO_CMD(MT7531_MDIO_WRITE))

/* ------------------------------------------------------------------ */
/* MTK special-tag encoding (descriptor transport only)               */
/* ------------------------------------------------------------------ */

#define EN7581_MTK_HDR_LEN		4
#define EN7581_MTK_TPID_UNTAGGED	0
#define EN7581_MTK_TPID_8100		1
#define EN7581_MTK_TPID_88A8		2
#define EN7581_MTK_TPID_OFFSET		12	/* after the source MAC */

/* QDMA TX/RX SP_TAG value: (tpid << 8) | dp_bitmap */
#define EN7581_SP_TAG(_tpid, _pmap)	((((_tpid) & 0xff) << 8) | ((_pmap) & 0xff))
#define EN7581_SPTAG_PORT(_sptag)	((_sptag) & 0x7)

/* ------------------------------------------------------------------ */
/* Port trunking / LAG (MT7531 RM 2.6.3, pages 60-65)                 */
/*                                                                    */
/* EN7581 exposes three 2-port groups.  Every register below lives in  */
/* the ARL aperture 0x0000-0x0130 and is asserted at compile time; the */
/* backend additionally routes each access through gsw_valid_off() and */
/* a local 0x100-0x120 range check before writing.                     */
/*                                                                    */
/* There is NO per-member enable and NO per-member state bit: a group  */
/* is a static pair, LINK_DWN (bit 1) is read-only status, and the     */
/* only writable controls are the two member ids, SA_LRN_PORT,         */
/* ACL_TNK and EN.  See wp12c19_lag_impl.md section 3.                 */
/* ------------------------------------------------------------------ */

#define EN7581_GSW_TRUNK_GROUPS		3

/* Port Trunking Control (reset 0x0000FE00: INFO_SEL = 0x7f, BUSY = 0) */
#define MT7531_PTC			0x100
#define  PTC_INFO_SEL_MASK		GENMASK(15, 9)
#define  PTC_INFO_SEL(x)		FIELD_PREP(PTC_INFO_SEL_MASK, (x) & 0x7f)
/* INFO_SEL bitmap, RM p.60: bit0 source port, bit1 MAC SA, bit2 MAC DA,
 * bit3 IPv4/IPv6 SIP, bit4 DIP, bit5 TCP/UDP SPORT, bit6 DPORT.
 */
#define  PTC_INFO_SEL_SRC_PORT		BIT(0)
#define  PTC_INFO_SEL_MAC_SA		BIT(1)
#define  PTC_INFO_SEL_MAC_DA		BIT(2)
#define  PTC_INFO_SEL_SIP		BIT(3)
#define  PTC_INFO_SEL_DIP		BIT(4)
#define  PTC_INFO_SEL_SPORT		BIT(5)
#define  PTC_INFO_SEL_DPORT		BIT(6)
#define  PTC_BUSY			BIT(1)	/* RO */

/* Port Trunking Algorithm Seed (reset 0x0000FFFF) */
#define MT7531_PTHS			0x104
#define  PTHS_SEED_MASK			GENMASK(15, 0)

/* Port Trunking Group Control 0/1/2 (reset 0x1012 / 0x4312 / 0x6512) */
#define MT7531_PTGC_P(x)		(0x108 + ((x) * 4))
#define  PTGC_GRP_PORT1_MASK		GENMASK(14, 12)
#define  PTGC_GRP_PORT1(x)		FIELD_PREP(PTGC_GRP_PORT1_MASK, (x) & 0x7)
#define  PTGC_GRP_PORT0_MASK		GENMASK(10, 8)
#define  PTGC_GRP_PORT0(x)		FIELD_PREP(PTGC_GRP_PORT0_MASK, (x) & 0x7)
#define  PTGC_ACL_TNK			BIT(6)
#define  PTGC_SA_LRN_PORT_MASK		GENMASK(5, 4)
#define  PTGC_SA_LRN_PORT(x)		FIELD_PREP(PTGC_SA_LRN_PORT_MASK, (x) & 0x3)
#define  PTGC_SA_LRN_INGRESS		0
#define  PTGC_SA_LRN_GRP_PORT0		1
#define  PTGC_SA_LRN_GRP_PORT1		2
#define  PTGC_LINK_DWN			BIT(1)	/* RO */
#define  PTGC_EN			BIT(0)

/* Documented reset values, used to restore a group to "standalone". */
#define MT7531_PTGC_RESET0		0x00001012u	/* GRP (0,1) */
#define MT7531_PTGC_RESET1		0x00004312u	/* GRP (3,4) */
#define MT7531_PTGC_RESET2		0x00006512u	/* GRP (5,6) */

/* Port Trunking Group Security Control 0/1/2 (reset 0x0000FFF8) */
#define MT7531_PTGSC_P(x)		(0x114 + ((x) * 4))
#define  PTGSC_MAX_SA_CNT_MASK		GENMASK(15, 3)
#define  PTGSC_MAX_SA_CNT(x)		FIELD_PREP(PTGSC_MAX_SA_CNT_MASK, (x) & 0x1fff)
#define  PTGSC_SA_CNT_EN		BIT(0)
#define MT7531_PTGSC_RESET		0x0000FFF8u

/* Port Trunking Table Control (reset 0x84F0012C) */
#define MT7531_SPTC0			0x120
#define  SPTC_TBL1_GRP_MASK		GENMASK(31, 30)
#define  SPTC_TBL1_EN			BIT(28)
#define  SPTC_TBL0_GRP_MASK		GENMASK(27, 26)
#define  SPTC_TBL0_EN			BIT(24)
#define  SPTC_INFO_SEL_MASK		GENMASK(23, 20)
#define  SPTC_INFO_SEL(x)		FIELD_PREP(SPTC_INFO_SEL_MASK, (x) & 0xf)
#define  SPTC_AGE_CNT_MASK		GENMASK(19, 0)
#define  SPTC_AGE_CNT(x)		FIELD_PREP(SPTC_AGE_CNT_MASK, (x) & 0xfffff)
#define MT7531_SPTC0_RESET		0x84F0012Cu

/* ------------------------------------------------------------------ */
/* Layout checks                                                      */
/* ------------------------------------------------------------------ */

static_assert(MT7530_PCR_P(0) == 0x2004);
static_assert(MT7530_PCR_P(6) == 0x2604);
static_assert(MT753X_PMCR_P(6) == 0x3600);
static_assert(MT7530_PPBV1_P(4) == 0x2414);
static_assert(MT7530_PORT_MIB_COUNTER(4) == 0x4400);
static_assert(MT753X_CPORT_SPTAG_CFG == 0x7c10);
static_assert(MT7531_PHY_IAC == 0x701c);
static_assert(MT7530_CREV == 0x7ffc);
static_assert(MT7530_SYS_CTRL == 0x7000);
static_assert(MT7531_TOP_SIG_SR == 0x780c);
static_assert(MT7531_CLKGEN_CTRL == 0x7500);
static_assert(MT7531_GPIO_MODE0 == 0x7c0c);
static_assert(MT7531_PLLGP_EN == 0x7820);
static_assert(MT7531_ANA_PLLGP_CR2 == 0x78b0);
static_assert(MT753X_ERLCR_P(0) == 0x1040);
static_assert(MT753X_ERLCR_P(6) == 0x1640);
static_assert(MT753X_GERLCR == 0x10e0);
static_assert(EN7581_GSW_SCHED_START <= MT753X_ERLCR_P(0));
static_assert(EN7581_GSW_SCHED_END >= MT753X_ERLCR_P(6));

/* C19: the whole trunking block is inside the ARL aperture 0x0000-0x0130. */
static_assert(MT7531_PTC == 0x100);
static_assert(MT7531_PTHS == 0x104);
static_assert(MT7531_PTGC_P(0) == 0x108);
static_assert(MT7531_PTGC_P(1) == 0x10c);
static_assert(MT7531_PTGC_P(2) == 0x110);
static_assert(MT7531_PTGSC_P(0) == 0x114);
static_assert(MT7531_PTGSC_P(1) == 0x118);
static_assert(MT7531_PTGSC_P(2) == 0x11c);
static_assert(MT7531_SPTC0 == 0x120);
static_assert(MT7531_PTGC_P(EN7581_GSW_TRUNK_GROUPS - 1) < 0x130);
static_assert(MT7531_SPTC0 < 0x130);

#endif /* _EN7581_GSW_REGS_H */
