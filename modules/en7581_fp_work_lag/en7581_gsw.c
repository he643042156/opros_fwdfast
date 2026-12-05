// SPDX-License-Identifier: GPL-2.0
/*
 * en7581_gsw.c - Airoha EN7581 integrated GSW (MT7531-family) register layer.
 *
 * WP4 deliverable.  This file owns:
 *   - raw 32-bit GSW window access and the indirect MDIO-IAC engine
 *     (C22 for the internal PHYs, C45 for the PLL/EEE bring-up);
 *   - the two chip-initialisation halves, in the order the vendor stack ran
 *     them on this board:
 *       1. the in-tree DSA half.  On this 6.18 tree mt753x_table[ID_EN7581]
 *          .sw_setup == mt7988_setup() (reset + PHY reset + the shared
 *          mt7531_setup_common() sequence), exactly as PONWRT's DSA driver
 *          ran it before ffsw attached;
 *       2. ffsw's mt7530_ffsw_setup() sequence from the pre-removal tree
 *          (/tmp/ffsw_survey/drivers/net/dsa/mt7530-ffsw.c), which repeats
 *          the common block and adds the CPU-port force-link state and the
 *          user-port PCR matrices.
 *     The MT7531-only extras of mt7531_setup() (TRAP wait, CREV 0x7531
 *     check, SYS_CTRL SW/REG reset, GPIO11/12 MDC/MDIO mux, COREPLL and EEE
 *     advertisement) are implemented as well but are gated on the CREV chip
 *     name actually reporting MT7531.  The in-tree EN7581 path never runs
 *     them and the frozen register header warns that 0x7c10 is
 *     CPORT_SPTAG_CFG on EN7581, not MT7531 GPIO_MODE1; programming them on
 *     EN7581 would corrupt the CPU-port special-tag configuration.
 *   - the GSW primitives behind struct switch_type: PCR/MFC matrices, PMCR
 *     link programming, VTU (VLAN), ATU (FDB/flush), AAC ageing, GMACCR
 *     frame size and the port+0x318 MIB statistics block.
 *   - the per-CPU {port,tpid} TX latch consumed by WP3's fast mover.
 *
 * All register values and sequences are re-expressed from GPL sources; the
 * backend links against no in-tree driver and patches no kernel file.
 *
 * Locking: fp->gsw_lock serialises register sequences (irqsave, no sleeping
 * inside); fp->mdio_lock serialises the MDIO-IAC command engine.  The
 * probe-time initialisation runs before any PHY is probed, so the two chip
 * halves use the raw accessors without holding a lock across the msleep()
 * points.
 */
#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/types.h>
#include <linux/delay.h>
#include <linux/iopoll.h>
#include <linux/mdio.h>
#include <linux/mii.h>
#include <linux/if_ether.h>
#include <linux/etherdevice.h>
#include <linux/string.h>
#include <linux/slab.h>
#include <linux/unaligned.h>
#include <linux/debugfs.h>
#include <linux/seq_file.h>
#include <linux/rtnetlink.h>
#include <linux/if_bonding.h>
#include <linux/notifier.h>
#include <net/bonding.h>

#include "en7581_gsw.h"

/* ------------------------------------------------------------- state */

static const char *gsw_chip_name = "unknown";
static bool gsw_chip_is_en7581;
static bool gsw_chip_is_mt7531;

static struct en7581_gsw_port_state gsw_ports[EN7581_GSW_PORTS];

/* Statistics refresh throttle, vendor STATS_UPDATE_INTERVAL = 90 jiffies. */
#define EN7581_GSW_STATS_INTERVAL	90
static unsigned long gsw_stats_stamp;

DEFINE_PER_CPU(struct en7581_tx_tag, en7581_gsw_tx_tag);

/* --------------------------------------------------------- accessors */

static inline u32 gsw_rd(struct en7581_fp *fp, u32 off)
{
	return readl(fp->sw.base + off);
}

static inline void gsw_wr(struct en7581_fp *fp, u32 off, u32 val)
{
	writel(val, fp->sw.base + off);
}

static inline u32 gsw_rmw(struct en7581_fp *fp, u32 off, u32 mask, u32 val)
{
	val |= gsw_rd(fp, off) & ~mask;
	gsw_wr(fp, off, val);
	return val;
}

/*
 * Port 6 SGMII register block (MT7531 Reference Manual section 1.1:
 * 0x6000-0x61ff, 512 bytes) followed by an undecoded hole (0x6200-0x6fff,
 * 6 KiB) that the manual never lists: section 1.1 jumps from 0x61ff
 * straight to 0x7000, and no MTK/upstream/U-Boot/EN7581 header defines
 * anything in between.  Both ranges are absent on the EN7581 GSW aperture:
 * CREV[0x781c] reads 0xdeadbeef, the vendor mtk_eth.ko/switch.ko never
 * touch them, and Boot #35/#36 proved that a single 32-bit read at 0x6200
 * stalls the AXI bus until the SoC watchdog resets the board (same H1
 * signature, zero oops).  The historical name of the block in this file
 * was the MT7530/MT7531 "Music engine" command window; the manual and the
 * official net binary both place the Port 6 SGMII registers here, so the
 * guard covers 0x6000-0x6fff: "Port 6 SGMII + undecoded hole".
 *
 * RouterOS' ufdb sync (net FUN_00078ac0) pushes commands to 0x6020-0x602c
 * through the 0x89F8/0x89F9 register ioctls, and the official net port
 * doSet (net VA 0x61da4) reads/writes 0x6100/0x6104/0x6110/0x6140/0x6150/
 * 0x6154/0x6158/0x615c through the same helpers.  A readl/writel there
 * stalls the AXI bus on this SoC and the board dies inside
 * spin_lock_irqsave() with IRQs off (serial silent, then watchdog reset).
 * Reject the whole block so the bounded userland poll (FUN_000604e0, 1000
 * tries) times out into an empty list instead of wedging the SoC
 * (wp12z H1, wp12z2 fix, wp12ag guard extension).
 */
#define EN7581_GSW_MUSIC_WIN_START	0x6000
#define EN7581_GSW_MUSIC_WIN_END	0x6fff

/*
 * block_music_win - reject accesses to the absent Port 6 SGMII register
 * block plus the undecoded hole behind it (0x6000-0x6fff; historically
 * called the MT7530/MT7531 "Music engine" command window) on the
 * type->read/type->write path (0x89F8/0x89F9).  Default on.  Clearing it
 * restores the raw pass-through; on an EN7581 that can wedge the AXI bus,
 * so it exists only for H1 falsification tests.
 *
 * The parameter name is kept unchanged for compatibility with the wp12z2
 * board note and the module ABI even though the guarded range is now
 * 0x6000-0x6fff ("Port 6 SGMII + undecoded hole"); see
 * wp12ag_guard_extension_and_patch_cleanup.md and the wp12ap 0x6200
 * hazard-scope ruling (Boot #35/#36).
 *
 * wp12p4: the parameter is 0444 (read-only) on purpose.  Boot #34 G4
 * falsified H1 with a *runtime* sysfs write of 0, which turned the guard
 * off for the rest of that boot; the risk is now understood well enough
 * that the capability is no longer wanted.  A falsification run that
 * really needs the raw pass-through must pass block_music_win=0 at load
 * time (rmmod + insmod, or the ros.insmod= line), which is deliberate,
 * visible in the load arguments, and cannot be reached by a stray echo.
 */
static bool block_music_win = true;
module_param(block_music_win, bool, 0444);
MODULE_PARM_DESC(block_music_win,
		 "reject GSW offsets 0x6000-0x6fff (Port 6 SGMII + undecoded hole 0x6200-0x6fff, absent on EN7581) on the register ioctl path (default: on)");

/*
 * C8 one-shot probe guard (wp12ac C8).
 *
 * probe_radius classifies a GSW offset into the windows the wp12ac gap
 * inventory marks as "vendor-known but not implemented by us".  Reading
 * them is harmless (pure readl), but a write there can hit a command
 * register whose protocol is not understood; the probe therefore logs a
 * warning for every access to an unknown window and refuses writes to the
 * Port 6 SGMII + undecoded hole range (0x6000-0x6fff) even when
 * block_music_win is cleared, because 0x6020 and 0x6200 are proven to
 * wedge the AXI bus on this SoC (wp12z H1, wp12ap Boot #35/#36).
 *
 * Both attributes belong to the probe facility only; the frozen
 * 0x89F8/0x89F9 ioctl path keeps the block_music_win rule alone.
 */
static bool probe_write_enable;		/* default false: read-only probe */
module_param(probe_write_enable, bool, 0644);
MODULE_PARM_DESC(probe_write_enable,
		 "allow the debugfs one-shot probe to write a GSW register (default: off)");

/*
 * probe_radius - warn (do not refuse) when the one-shot probe touches one
 * of the GSW windows the wp12ac inventory lists as vendor-known but not
 * implemented by this backend.  A read there is a plain readl; the warning
 * exists so the board log records the risk actually taken.
 */
static bool probe_radius = true;
module_param(probe_radius, bool, 0644);
MODULE_PARM_DESC(probe_radius,
		 "log a warning when the one-shot probe touches an unknown GSW window (default: on)");

/*
 * wp12p4 write-only guards (wp12ak audit, coordinator correction applied).
 *
 * The official net binary writes two register windows our backend never
 * touches and whose EN7581 backing is unproven.  Both are H1-class: the
 * write itself is a command word that the silicon may not decode, and the
 * bus can stall inside writel() with IRQs off.  Only WRITES are refused:
 * reads on these offsets are plain readl() of whatever the aperture
 * returns and are what our own C3 MIB / ethtool -S path depends on for
 * the 0x4030 block.
 *
 * 0x2020-0x2030 is deliberately NOT guarded.  The coordinator established
 * that those are STAG01/STAG23/STAG45/STAG67 in the per-port ARL block
 * (MTK mt753x_regs.h: STAG01 = PORT_CTRL_REG(p, 0x20)); the block
 * demonstrably exists on EN7581 (our PCR at 0x2004 works), and Boot #28
 * ran 4136 s (69 min) with net's 100 ms timer active - a write to absent
 * silicon there would have wedged the board within 100 ms.  Guarding it
 * would only break working hardware access.
 */
#define EN7581_GSW_ACLQ_WIN_START	0x3080
#define EN7581_GSW_ACLQ_WIN_END		0x309f

/*
 * block_aclq_win - reject READS AND WRITES to 0x3080-0x309f, the S17-family
 * ACL/queue-table command window (net FUN_0006de58 / FUN_0006de90 push a
 * 0x80000000 command word to 0x3080 after staging six data words at
 * 0x3088-0x309c, then poll bit 26 for up to 1000 tries).  The MT7531
 * reference manual has no definition for 0x3080-0x309c: the block is a
 * hole inside the MAC register page (0x3000-0x30ff), so an EN7581 GSW is
 * unlikely to decode it either.  The code path is unreachable on variant
 * 39 today (the Ops factory picks MediatekSwitchOps, never S17), but the
 * guard is cheap and the failure mode is a dead board, so it is on by
 * default and defensive.
 *
 * Reads are REJECTED too.  The audit's census of the official net binary
 * shows our own code never reads 0x3080-0x309f (net's own poll does, but
 * only on the unreachable S17 path), so there is nothing to keep working
 * there; refusing the read as well removes a second way to reach the
 * possibly-undecoded window and makes the boundary test unambiguous.
 * Reads elsewhere in 0x3000-0x30ff (PMCR/PMSR/DBG_CNT) are untouched.
 */
static bool block_aclq_win = true;
module_param(block_aclq_win, bool, 0444);
MODULE_PARM_DESC(block_aclq_win,
		 "reject GSW offsets 0x3080-0x309f (S17 ACL/queue command window, absent on EN7581) on the register ioctl path (default: on)");

/*
 * block_qos_win - reject WRITES ONLY to the four QoS/command sub-ranges
 * inside the port-0 MIB page:
 *
 *   0x4030-0x403f  MT7531 RM p.524: 0x4030 = TL64PC_P0, Type RO.
 *                  A read-only packet-length counter cannot also be a
 *                  read/write command register, so net's 0x88000000 /
 *                  0x80000000 / 0x98000000 QoS command words are a
 *                  different chip family's semantics; on EN7581 the write
 *                  is either ignored (harmless) or wedges the bus.
 *   0x4050-0x405f  RM has no definition (net writes 0x4050/0x4054/0x4058;
 *                  the port doSet at net VA 0x61da4 read-modify-writes
 *                  them).
 *   0x406c-0x406f  RM has no definition (net writes 0x406c; the RM's
 *                  RMPC_P0 is 0x406c only in the RX-counter table, so the
 *                  write side is unproven).
 *   0x4070-0x4077  RM has no definition (net's 0x4070/0x4074 QoS table
 *                  dump/load).
 *
 * READS MUST KEEP WORKING on all four: our C3 MIB publishes 0x4030 as
 * "tx 64" (MT7530_PORT_MIB_TX_PKT_SZ_64, offset 0x30) and ethtool -S reads
 * the whole 0x4000 page; the gate proves a read of every range still
 * succeeds while the matching write is refused.
 */
static bool block_qos_win = true;
module_param(block_qos_win, bool, 0444);
MODULE_PARM_DESC(block_qos_win,
		 "reject GSW WRITES to 0x4030-0x403f/0x4050-0x405f/0x406c-0x406f/0x4070-0x4077 (QoS command window; reads stay allowed for C3 MIB) (default: on)");

/*
 * gsw_qos_win_write - is @off inside one of the write-only QoS ranges?
 * Kept as a helper so the ioctl path and the probe path apply the exact
 * same predicate.
 */
static inline bool gsw_qos_win_write(u32 off)
{
	return (off >= 0x4030 && off <= 0x403f) ||
	       (off >= 0x4050 && off <= 0x405f) ||
	       (off >= 0x406c && off <= 0x406f) ||
	       (off >= 0x4070 && off <= 0x4077);
}

#define EN7581_GSW_PROBE_ATTR	"probe"
#define EN7581_GSW_PROBE_MAX	64

/*
 * gsw_probe_window - human name of the unknown window @off falls into,
 * NULL when the offset is inside a window our backend implements.
 */
static const char *gsw_probe_window(u32 off)
{
	/*
	 * wp12p4 warning-only ranges: the audit ranked their reachability
	 * low (variant-39 gated or RM-defined), so they are NOT guarded, but
	 * the probe still records the risk if anything ever touches them.
	 * The specific 0x3060 hole is tested before the broad 0x3000-0x30ff
	 * label, otherwise it would never be named.
	 */
	if (off >= 0x3060 && off <= 0x3067)
		return "mac-hole 0x3060-0x3067 (warning only, unguarded)";
	if (off >= 0x3000 && off <= 0x30ff)
		return "pmcr-ext/queue-map 0x3000-0x30ff";
	if (off >= 0x4030 && off <= 0x4070)
		return "qos-table 0x4030-0x4070";
	/* 0x6040-0x6068 / 0x6004 never reach this classifier: offsets
	 * 0x6000-0x6fff are refused by gsw_valid_off()/the probe first.
	 * Kept for the block_music_win=0 falsification configuration.
	 */
	if (off >= 0x6040 && off <= 0x6068)
		return "acl-policy 0x6040-0x6068";
	if (off >= 0x6100 && off <= 0x615c)
		return "port-attr/mirror 0x6100-0x615c";
	if (off >= 0x2020 && off <= 0x2030)
		return "per-port-arl-stag 0x2020-0x2030 (writable, proven on board)";
	if (off == 0x6004)
		return "unknown 0x6004";
	if (off >= 0x400 && off <= 0x417)
		return "arl-table0-cmd 0x400-0x417 (warning only, unguarded)";
	if (off == 0x13c2)
		return "sched-seed 0x13c2 (warning only, unguarded)";
	return NULL;
}

/*
 * gsw_valid_off - may the register ioctl path touch @off?
 *
 * The Port 6 SGMII rule runs first and does not dereference @fp, so the
 * guard is visible (log + -EINVAL) even when no GSW instance exists; the
 * QEMU gate drives the real 0x89F8/0x89F9 path with @fp == NULL and
 * checks these lines (wp12z2 gate b).  On the board @fp is always
 * non-NULL here, so the ordering has no runtime effect.
 */
static inline bool gsw_valid_off(struct en7581_fp *fp, u32 off)
{
	resource_size_t size;

	if (block_music_win &&
	    off >= EN7581_GSW_MUSIC_WIN_START &&
	    off <= EN7581_GSW_MUSIC_WIN_END) {
		pr_info_ratelimited(EN7581_FP_NAME
				    ": Port 6 SGMII + undecoded hole reg 0x%x rejected (absent on EN7581)\n",
				    off);
		return false;
	}

	if (block_aclq_win &&
	    off >= EN7581_GSW_ACLQ_WIN_START &&
	    off <= EN7581_GSW_ACLQ_WIN_END) {
		pr_info_ratelimited(EN7581_FP_NAME
				    ": S17 ACL/queue window reg 0x%x rejected (absent on EN7581)\n",
				    off);
		return false;
	}

	if (!fp)
		return false;
	size = fp->sw.size ? fp->sw.size : 0x8000;
	return (off <= EN7581_GSW_REG_MAX) && !(off & 3) &&
	       (off + 4 <= size);
}

static struct en7581_fp *gsw_fp_for_mac(struct switch_mac *mac)
{
	struct en7581_fp *fp = en7581_fp;

	if (!fp || !fp->sw.base)
		return NULL;
	if (mac && fp->mac && fp->mac != mac)
		return NULL;
	return fp;
}

/*
 * gsw_poll - wait until (reg & mask) == want.  Atomic variant (udelay), safe
 * under gsw_lock and mdio_lock.  Returns 0 or -ETIMEDOUT.
 */
static int gsw_poll(struct en7581_fp *fp, u32 off, u32 mask, u32 want,
		    u32 timeout_us)
{
	u32 val;

	return readl_poll_timeout_atomic(fp->sw.base + off, val,
					 (val & mask) == want, 20, timeout_us);
}

static int gsw_poll_nonzero(struct en7581_fp *fp, u32 off, u32 timeout_us)
{
	u32 val;

	return readl_poll_timeout_atomic(fp->sw.base + off, val, val != 0,
					 20, timeout_us);
}

/* ------------------------------------------------------------- MDIO */

static int gsw_mdio_iac_wait(struct en7581_fp *fp)
{
	return gsw_poll(fp, MT7531_PHY_IAC, MT7531_PHY_ACS_ST, 0, 100000);
}

/* C22 read/write, caller holds mdio_lock. */
static int gsw_mdio_c22_read_locked(struct en7581_fp *fp, int phy, int reg)
{
	u32 val;
	int ret;

	ret = gsw_mdio_iac_wait(fp);
	if (ret)
		return ret;

	gsw_wr(fp, MT7531_PHY_IAC,
	       EN7581_GSW_MDIO_CL22_READ |
	       MT7531_MDIO_PHY_ADDR(phy & 0x1f) |
	       MT7531_MDIO_REG_ADDR(reg & 0x1f) |
	       MT7531_PHY_ACS_ST);

	ret = gsw_mdio_iac_wait(fp);
	if (ret)
		return ret;

	val = gsw_rd(fp, MT7531_PHY_IAC);
	return val & MT7531_MDIO_RW_DATA_MASK;
}

static int gsw_mdio_c22_write_locked(struct en7581_fp *fp, int phy, int reg,
				     u16 data)
{
	int ret;

	ret = gsw_mdio_iac_wait(fp);
	if (ret)
		return ret;

	gsw_wr(fp, MT7531_PHY_IAC,
	       EN7581_GSW_MDIO_CL22_WRITE |
	       MT7531_MDIO_PHY_ADDR(phy & 0x1f) |
	       MT7531_MDIO_REG_ADDR(reg & 0x1f) |
	       (data & MT7531_MDIO_RW_DATA_MASK) |
	       MT7531_PHY_ACS_ST);

	return gsw_mdio_iac_wait(fp);
}

/* C45 read/write, caller holds mdio_lock.  Used only by the gated
 * MT7531 PLL/EEE bring-up path. */
static int gsw_mdio_c45_read_locked(struct en7581_fp *fp, int phy, int devad,
				    int reg)
{
	u32 val;
	int ret;

	ret = gsw_mdio_iac_wait(fp);
	if (ret)
		return ret;

	gsw_wr(fp, MT7531_PHY_IAC,
	       EN7581_GSW_MDIO_CL45_ADDR |
	       MT7531_MDIO_PHY_ADDR(phy & 0x1f) |
	       MT7531_MDIO_DEV_ADDR(devad & 0x1f) |
	       (reg & 0xffff) |
	       MT7531_PHY_ACS_ST);

	ret = gsw_mdio_iac_wait(fp);
	if (ret)
		return ret;

	gsw_wr(fp, MT7531_PHY_IAC,
	       EN7581_GSW_MDIO_CL45_READ |
	       MT7531_MDIO_PHY_ADDR(phy & 0x1f) |
	       MT7531_MDIO_DEV_ADDR(devad & 0x1f) |
	       MT7531_PHY_ACS_ST);

	ret = gsw_mdio_iac_wait(fp);
	if (ret)
		return ret;

	val = gsw_rd(fp, MT7531_PHY_IAC);
	return val & MT7531_MDIO_RW_DATA_MASK;
}

static int gsw_mdio_c45_write_locked(struct en7581_fp *fp, int phy, int devad,
				     int reg, u16 data)
{
	int ret;

	ret = gsw_mdio_iac_wait(fp);
	if (ret)
		return ret;

	gsw_wr(fp, MT7531_PHY_IAC,
	       EN7581_GSW_MDIO_CL45_ADDR |
	       MT7531_MDIO_PHY_ADDR(phy & 0x1f) |
	       MT7531_MDIO_DEV_ADDR(devad & 0x1f) |
	       (reg & 0xffff) |
	       MT7531_PHY_ACS_ST);

	ret = gsw_mdio_iac_wait(fp);
	if (ret)
		return ret;

	gsw_wr(fp, MT7531_PHY_IAC,
	       EN7581_GSW_MDIO_CL45_WRITE |
	       MT7531_MDIO_PHY_ADDR(phy & 0x1f) |
	       MT7531_MDIO_DEV_ADDR(devad & 0x1f) |
	       (data & MT7531_MDIO_RW_DATA_MASK) |
	       MT7531_PHY_ACS_ST);

	return gsw_mdio_iac_wait(fp);
}

static int gsw_mdio_c45_read(struct en7581_fp *fp, int phy, int devad, int reg)
{
	unsigned long flags;
	int ret;

	spin_lock_irqsave(&fp->mdio_lock, flags);
	ret = gsw_mdio_c45_read_locked(fp, phy, devad, reg);
	spin_unlock_irqrestore(&fp->mdio_lock, flags);
	return ret;
}

static int gsw_mdio_c45_write(struct en7581_fp *fp, int phy, int devad,
			      int reg, u16 data)
{
	unsigned long flags;
	int ret;

	spin_lock_irqsave(&fp->mdio_lock, flags);
	ret = gsw_mdio_c45_write_locked(fp, phy, devad, reg, data);
	spin_unlock_irqrestore(&fp->mdio_lock, flags);
	return ret;
}

/* Strong WP4 replacements for the foundation weak stubs. */
int en7581_gsw_mdio_read(struct en7581_fp *fp, int phy, int reg)
{
	unsigned long flags;
	int ret;

	if (!fp || !fp->sw.base)
		return 0xffff;

	spin_lock_irqsave(&fp->mdio_lock, flags);
	ret = gsw_mdio_c22_read_locked(fp, phy, reg);
	spin_unlock_irqrestore(&fp->mdio_lock, flags);

	if (ret < 0) {
		pr_warn_once(EN7581_FP_NAME
			     ": GSW MDIO read timeout (phy %d reg %d)\n",
			     phy, reg);
		return 0xffff;
	}
	return ret;
}

void en7581_gsw_mdio_write(struct en7581_fp *fp, int phy, int reg, int val)
{
	unsigned long flags;
	int ret;

	if (!fp || !fp->sw.base)
		return;

	spin_lock_irqsave(&fp->mdio_lock, flags);
	ret = gsw_mdio_c22_write_locked(fp, phy, reg, (u16)val);
	spin_unlock_irqrestore(&fp->mdio_lock, flags);

	if (ret < 0)
		pr_warn_once(EN7581_FP_NAME
			     ": GSW MDIO write timeout (phy %d reg %d)\n",
			     phy, reg);
}

/* ------------------------------------------------------- chip identity */

int en7581_gsw_identify(struct en7581_fp *fp)
{
	unsigned long flags;
	u32 crev0, crev1, name0, name1;
	bool is_mt7530;

	if (!fp || !fp->sw.base)
		return -ENODEV;

	spin_lock_irqsave(&fp->gsw_lock, flags);
	crev0 = gsw_rd(fp, MT7530_CREV);
	crev1 = gsw_rd(fp, MT7531_CREV);
	spin_unlock_irqrestore(&fp->gsw_lock, flags);

	name0 = (crev0 >> CHIP_NAME_SHIFT) & 0xffff;
	name1 = (crev1 >> CHIP_NAME_SHIFT) & 0xffff;

	gsw_chip_is_en7581 = (name0 == EN7581_GSW_CHIP_EN7581 ||
			      name1 == EN7581_GSW_CHIP_EN7581);
	gsw_chip_is_mt7531 = !gsw_chip_is_en7581 &&
			     (name0 == EN7581_GSW_CHIP_MT7531 ||
			      name1 == EN7581_GSW_CHIP_MT7531);
	is_mt7530 = !gsw_chip_is_en7581 && !gsw_chip_is_mt7531 &&
		    (name0 == EN7581_GSW_CHIP_MT7530 ||
		     name1 == EN7581_GSW_CHIP_MT7530);

	if (gsw_chip_is_en7581)
		gsw_chip_name = "EN7581";
	else if (gsw_chip_is_mt7531)
		gsw_chip_name = "MT7531";
	else if (is_mt7530)
		gsw_chip_name = "MT7530";
	else
		gsw_chip_name = "unknown";

	dev_info(fp->dev,
		 "GSW id: CREV[0x7ffc]=0x%08x (name 0x%04x) CREV[0x781c]=0x%08x (name 0x%04x) -> %s\n",
		 crev0, name0, crev1, name1, gsw_chip_name);

	if (gsw_chip_is_en7581)
		return 0;
	/*
	 * The frozen match entry is the MT7531-family {51,39} one and the
	 * GSW uses the MT7531 indirect-PHY register interface.  Accept a
	 * literal MT7531 CREV as well so a board whose GSW reports the
	 * family name does not abort switch_pre_start(); the target is
	 * EN7581 and is logged distinctly.
	 */
	if (gsw_chip_is_mt7531)
		return 0;
	/*
	 * The XG-040G-MD GSW straps its CREV name field to the MT7530 family
	 * value (0x7530) and leaves MT7531_CREV reading 0xdeadbeef.  Accept
	 * that name so switch_pre_start()'s type->check() succeeds and
	 * EN7581_STATE_SWITCH_INIT is set; otherwise every netdev open
	 * returns -ENODEV and the RouterOS net service cannot configure the
	 * interfaces.  Keep gsw_chip_is_mt7531 clear: the board still uses
	 * the EN7581/mt7988 setup half below.
	 */
	if (is_mt7530)
		return 0;
	return -ENODEV;
}

const char *en7581_gsw_chip_name(struct en7581_fp *fp)
{
	(void)fp;
	return gsw_chip_name;
}

/* --------------------------------------------------------- MIB / ATU */

void en7581_gsw_mib_reset(struct en7581_fp *fp)
{
	unsigned long flags;

	spin_lock_irqsave(&fp->gsw_lock, flags);
	gsw_wr(fp, MT7530_MIB_CCR, CCR_MIB_FLUSH);
	gsw_wr(fp, MT7530_MIB_CCR, CCR_MIB_ACTIVATE);
	spin_unlock_irqrestore(&fp->gsw_lock, flags);
	udelay(10);
}

static u64 gsw_mib_read(struct en7581_fp *fp, int port, u16 off, bool wide)
{
	u32 reg = MT7530_PORT_MIB_COUNTER(port) + off;
	u64 val;

	val = gsw_rd(fp, reg);
	if (wide)
		val |= (u64)gsw_rd(fp, reg + 4) << 32;
	return val;
}

static int gsw_fdb_cmd(struct en7581_fp *fp, u32 cmd, u32 *rsp)
{
	u32 val;

	gsw_wr(fp, MT7530_ATC, ATC_BUSY | ATC_MAT(0) | cmd);
	if (gsw_poll(fp, MT7530_ATC, ATC_BUSY, 0, 20000))
		return -ETIMEDOUT;

	val = gsw_rd(fp, MT7530_ATC);
	if (cmd == EN7581_GSW_FDB_READ && (val & ATC_INVALID))
		return -EINVAL;
	if (rsp)
		*rsp = val;
	return 0;
}

static void gsw_fdb_write(struct en7581_fp *fp, u16 vid, u8 port_mask,
			  const u8 *mac, u8 aging, u8 type)
{
	u32 reg[3] = { 0, 0, 0 };

	reg[1] |= (u32)(vid & CVID_MASK);
	reg[1] |= ATA2_IVL;
	reg[1] |= ATA2_FID(EN7581_GSW_FID_BRIDGED);
	reg[2] |= ((u32)aging & AGE_TIMER_MASK) << AGE_TIMER;
	reg[2] |= ((u32)port_mask & PORT_MAP_MASK) << PORT_MAP;
	reg[2] |= ((u32)type & ENT_STATUS_MASK) << ENT_STATUS;
	reg[1] |= (u32)mac[5] << MAC_BYTE_5;
	reg[1] |= (u32)mac[4] << MAC_BYTE_4;
	reg[0] |= (u32)mac[3] << MAC_BYTE_3;
	reg[0] |= (u32)mac[2] << MAC_BYTE_2;
	reg[0] |= (u32)mac[1] << MAC_BYTE_1;
	reg[0] |= (u32)mac[0] << MAC_BYTE_0;

	gsw_wr(fp, MT7530_ATA1, reg[0]);
	gsw_wr(fp, MT7530_ATA2, reg[1]);
	gsw_wr(fp, MT7530_ATWD, reg[2]);
}

static void gsw_fdb_read(struct en7581_fp *fp, struct en7581_gsw_fdb *fdb)
{
	u32 reg[3];
	int i;

	for (i = 0; i < 3; i++)
		reg[i] = gsw_rd(fp, MT7530_TSRA1 + i * 4);

	fdb->vid = (reg[1] >> CVID) & CVID_MASK;
	fdb->aging = (reg[2] >> AGE_TIMER) & AGE_TIMER_MASK;
	fdb->port_mask = (reg[2] >> PORT_MAP) & PORT_MAP_MASK;
	fdb->mac[0] = (reg[0] >> MAC_BYTE_0) & MAC_BYTE_MASK;
	fdb->mac[1] = (reg[0] >> MAC_BYTE_1) & MAC_BYTE_MASK;
	fdb->mac[2] = (reg[0] >> MAC_BYTE_2) & MAC_BYTE_MASK;
	fdb->mac[3] = (reg[0] >> MAC_BYTE_3) & MAC_BYTE_MASK;
	fdb->mac[4] = (reg[1] >> MAC_BYTE_4) & MAC_BYTE_MASK;
	fdb->mac[5] = (reg[1] >> MAC_BYTE_5) & MAC_BYTE_MASK;
	fdb->noarp = ((reg[2] >> ENT_STATUS) & ENT_STATUS_MASK) ==
		     STATIC_ENT;
}

/* --------------------------------------------------------- VTU / VLAN */

static int gsw_vlan_cmd(struct en7581_fp *fp, u32 cmd, u16 vid)
{
	u32 val;

	gsw_wr(fp, MT7530_VTCR, VTCR_BUSY | VTCR_FUNC(cmd) | vid);
	if (gsw_poll(fp, MT7530_VTCR, VTCR_BUSY, 0, 20000))
		return -ETIMEDOUT;

	val = gsw_rd(fp, MT7530_VTCR);
	if (val & VTCR_INVALID)
		return -EINVAL;
	return 0;
}

/*
 * gsw_vlan_update - read-modify-write one VTU entry.
 * @egress: EN7581_GSW_VLAN_EGRESS_* attribute for the port (add only).
 */
static int gsw_vlan_update(struct en7581_fp *fp, u16 vid, u8 port, u8 egress,
			   bool add)
{
	u32 v1 = 0, v2 = 0, members;
	int ret;

	ret = gsw_vlan_cmd(fp, EN7581_GSW_VTCR_RD_VID, vid);
	if (!ret) {
		v1 = gsw_rd(fp, MT7530_VAWD1);
		v2 = gsw_rd(fp, MT7530_VAWD2);
	}
	if (!(v1 & VLAN_VALID)) {
		v1 = 0;
		v2 = 0;
	}

	members = (v1 >> PORT_MEM_SHFT) & PORT_MEM_MASK;
	if (add) {
		members |= BIT(port);
		v1 = IVL_MAC | VTAG_EN | PORT_MEM(members) |
		     FID(EN7581_GSW_FID_BRIDGED) | VLAN_VALID;
		v2 &= ~ETAG_CTRL_P_MASK(port);
		v2 |= ETAG_CTRL_P(port, egress);
	} else {
		members &= ~BIT(port);
		if (members) {
			v1 = (v1 & ~PORT_MEM(PORT_MEM_MASK)) |
			     PORT_MEM(members) | VLAN_VALID;
		} else {
			v1 = 0;
			v2 = 0;
		}
		v2 &= ~ETAG_CTRL_P_MASK(port);
	}

	gsw_wr(fp, MT7530_VAWD1, v1);
	gsw_wr(fp, MT7530_VAWD2, v2);
	ret = gsw_vlan_cmd(fp, EN7581_GSW_VTCR_WR_VID, vid);

	/* VTU write completion barrier (ffsw m18 barrier).  The poll above
	 * already waited for BUSY, so a short settle is enough. */
	udelay(50);
	return ret;
}

static int gsw_setup_vlan0(struct en7581_fp *fp)
{
	gsw_wr(fp, MT7530_VAWD1,
	       IVL_MAC | EG_CON | PORT_MEM(EN7581_GSW_ALL_MEMBERS) |
	       FID(EN7581_GSW_FID_BRIDGED) | VLAN_VALID);
	gsw_wr(fp, MT7530_VAWD2, 0);
	return gsw_vlan_cmd(fp, EN7581_GSW_VTCR_WR_VID, 0);
}

/* --------------------------------------------------------- trap frames */

static void gsw_trap_frames(struct en7581_fp *fp)
{
	/* 802.1X PAE and BPDUs to the CPU port, egress tag disabled. */
	gsw_rmw(fp, MT753X_BPC,
		PAE_BPDU_FR | PAE_EG_TAG_MASK | PAE_PORT_FW_MASK |
		BPDU_EG_TAG_MASK | BPDU_PORT_FW_MASK,
		PAE_BPDU_FR |
		PAE_EG_TAG(EN7581_GSW_VLAN_EG_DISABLED) |
		PAE_PORT_FW(EN7581_GSW_TO_CPU_ONLY) |
		BPDU_EG_TAG(EN7581_GSW_VLAN_EG_DISABLED) |
		EN7581_GSW_TO_CPU_ONLY);

	/* :01 and :02 MAC DAs. */
	gsw_rmw(fp, MT753X_RGAC1,
		R02_BPDU_FR | R02_EG_TAG_MASK | R02_PORT_FW_MASK |
		R01_BPDU_FR | R01_EG_TAG_MASK | R01_PORT_FW_MASK,
		R02_BPDU_FR |
		R02_EG_TAG(EN7581_GSW_VLAN_EG_DISABLED) |
		R02_PORT_FW(EN7581_GSW_TO_CPU_ONLY) |
		R01_BPDU_FR |
		R01_EG_TAG(EN7581_GSW_VLAN_EG_DISABLED) |
		EN7581_GSW_TO_CPU_ONLY);

	/* :03 and :0E MAC DAs. */
	gsw_rmw(fp, MT753X_RGAC2,
		R0E_BPDU_FR | R0E_EG_TAG_MASK | R0E_PORT_FW_MASK |
		R03_BPDU_FR | R03_EG_TAG_MASK | R03_PORT_FW_MASK,
		R0E_BPDU_FR |
		R0E_EG_TAG(EN7581_GSW_VLAN_EG_DISABLED) |
		R0E_PORT_FW(EN7581_GSW_TO_CPU_ONLY) |
		R03_BPDU_FR |
		R03_EG_TAG(EN7581_GSW_VLAN_EG_DISABLED) |
		EN7581_GSW_TO_CPU_ONLY);
}

/* ------------------------------------------------------ port primitives */

static bool gsw_port_is_cpu(const struct switch_port *port)
{
	return port->id == EN7581_GSW_CPU_PORT || (port->cfg & 0x100);
}

static u32 gsw_acc_frm(u8 frame_types)
{
	switch (frame_types) {
	case 1:
		return EN7581_GSW_VLAN_ACC_TAGGED;
	case 2:
		return EN7581_GSW_VLAN_ACC_UNTAGGED;
	default:
		return EN7581_GSW_VLAN_ACC_ALL;
	}
}

/*
 * gsw_port_pvid_program - push the cached PVID/acceptable-frame/learning
 * state into PPBV1/PVC/PSC.  The VLAN security mode itself is toggled by
 * port_set_vlan_opts().
 */
static void gsw_port_pvid_program(struct en7581_fp *fp, u8 id)
{
	struct en7581_gsw_port_state *st = &gsw_ports[id];

	gsw_rmw(fp, MT7530_PPBV1_P(id), G0_PORT_VID_MASK,
		G0_PORT_VID(st->pvid));
	gsw_rmw(fp, MT7530_PVC_P(id), ACC_FRM_MASK, gsw_acc_frm(st->frame_types));
	gsw_rmw(fp, MT7530_PSC_P(id), SA_DIS, st->learning ? 0 : SA_DIS);
}

/*
 * gsw_port_matrix - push one isolation group's membership bitmap to every
 * user port.  A member port's PCR matrix is (group members minus itself) |
 * CPU; non-member ports fall back to CPU-only.  The EN7581 GSW PCR is a
 * literal egress set and the hardware does NOT exclude the ingress port,
 * so a member's own bit must not be set (upstream mt7530.c ID_EN7581
 * branch, mt7530_update_port_member(): p->pm = BIT(cpu) | other members).
 * MT753X_MFC is still written once from the union
 * (members|CPU) so a later per-port call cannot clobber the flooding state
 * computed for the group.  Caller holds fp->gsw_lock.
 *
 * REA: wp12e_wedge_rea.md §3.1 (board T1/T3 reflection + upstream
 * mt7530.c); wp12d_bridge_switch_rea.md §3.4; the official alder
 * ppe_ops_set_switched (0x111980) consumes the third (clr) argument and
 * updates the whole port group, not just the calling port.
 */
static void gsw_port_matrix(struct en7581_fp *fp, u32 members)
{
	u32 user = members & EN7581_GSW_USER_PMAP;
	u32 ffp = user | BIT(EN7581_GSW_CPU_PORT);
	u32 i;

	for (i = 0; i < EN7581_GSW_NUM_PORTS; i++) {
		u32 m;

		if (!(EN7581_GSW_USER_PMAP & BIT(i)))
			continue;
		m = (user & BIT(i)) ?
			((user & ~BIT(i)) | BIT(EN7581_GSW_CPU_PORT)) :
			BIT(EN7581_GSW_CPU_PORT);
		gsw_rmw(fp, MT7530_PCR_P(i), PCR_MATRIX_MASK, PCR_MATRIX(m));
	}

	gsw_rmw(fp, MT753X_MFC,
		BC_FFP_MASK | UNM_FFP_MASK | UNU_FFP_MASK,
		BC_FFP(ffp) | UNM_FFP(ffp) | UNU_FFP(ffp));
}

/*
 * gsw_port_link_program_locked - program PMCR from the cached PHY settings
 * (switch_phy active settings block).  Caller holds gsw_lock.  Returns true
 * when the link is up.
 */
static bool gsw_port_link_program_locked(struct en7581_fp *fp,
					 struct switch_port *port)
{
	struct en7581_gsw_link_state *st =
		(struct en7581_gsw_link_state *)&port->phy;
	u32 mcr;
	u8 id = port->id & 0x7;

	if (!st->link) {
		gsw_rmw(fp, MT753X_PMCR_P(id), PMCR_LINK_SETTINGS_MASK, 0);
		return false;
	}

	mcr = PMCR_MAC_RX_EN | PMCR_MAC_TX_EN | PMCR_FORCE_LNK;

	switch (st->speed) {
	case 1000:
	case 2500:
	case 10000:
		mcr |= PMCR_FORCE_SPEED_1000;
		break;
	case 100:
		mcr |= PMCR_FORCE_SPEED_100;
		break;
	default:
		break;
	}

	if (st->duplex) {
		mcr |= PMCR_FORCE_FDX;
		if (st->tx_fc)
			mcr |= PMCR_FORCE_TX_FC_EN;
		if (st->rx_fc)
			mcr |= PMCR_FORCE_RX_FC_EN;
	}

	gsw_rmw(fp, MT753X_PMCR_P(id), PMCR_LINK_SETTINGS_MASK, mcr);
	return true;
}

/* -------------------------------------------------------- setup halves */

void en7581_gsw_cpu_port_config(struct en7581_fp *fp)
{
	unsigned long flags;
	u32 i;

	spin_lock_irqsave(&fp->gsw_lock, flags);

	gsw_wr(fp, MT7530_PVC_P(EN7581_GSW_CPU_PORT), PORT_SPEC_TAG);
	gsw_rmw(fp, MT753X_MFC,
		BC_FFP_MASK | UNM_FFP_MASK | UNU_FFP_MASK,
		BC_FFP(BIT(EN7581_GSW_CPU_PORT)) |
		UNM_FFP(BIT(EN7581_GSW_CPU_PORT)) |
		UNU_FFP(BIT(EN7581_GSW_CPU_PORT)));
	gsw_rmw(fp, MT7531_CFC, MT7531_CPU_PMAP_MASK,
		MT7531_CPU_PMAP(BIT(EN7581_GSW_CPU_PORT)));
	gsw_wr(fp, MT7530_PCR_P(EN7581_GSW_CPU_PORT),
	       PCR_MATRIX(EN7581_GSW_USER_PMAP));
	gsw_rmw(fp, MT7530_PCR_P(EN7581_GSW_CPU_PORT), PCR_PORT_VLAN_MASK,
		EN7581_GSW_PORT_FALLBACK_MODE);
	gsw_rmw(fp, MT753X_PMCR_P(EN7581_GSW_CPU_PORT),
		PMCR_LINK_SETTINGS_MASK,
		PMCR_MAC_RX_EN | PMCR_MAC_TX_EN | PMCR_FORCE_LNK |
		PMCR_FORCE_SPEED_1000 | PMCR_FORCE_FDX |
		PMCR_FORCE_TX_FC_EN | PMCR_FORCE_RX_FC_EN);

	/* EN7581: special-tag both directions between the GSW and the FE. */
	gsw_wr(fp, MT753X_CPORT_SPTAG_CFG,
	       CPORT_SW2FE_STAG_EN | CPORT_FE2SW_STAG_EN);

	/* Allow mirroring frames received on the local monitor port. */
	gsw_rmw(fp, MT753X_AGC, LOCAL_EN, LOCAL_EN);

	for (i = 0; i < EN7581_GSW_NUM_PORTS; i++)
		gsw_port_pvid_program(fp, i);

	spin_unlock_irqrestore(&fp->gsw_lock, flags);
}

/*
 * mt7531_setup_common() equivalent: trap frames, MIB reset, clear flooding,
 * per-port PMCR/PCR/PSC/DBG defaults, CPU port enable, VLAN 0.
 */
static void gsw_dsa_common_half(struct en7581_fp *fp)
{
	u32 i;

	gsw_trap_frames(fp);
	en7581_gsw_mib_reset(fp);

	gsw_rmw(fp, MT753X_MFC, BC_FFP_MASK | UNM_FFP_MASK | UNU_FFP_MASK, 0);

	for (i = 0; i < EN7581_GSW_NUM_PORTS; i++) {
		gsw_rmw(fp, MT753X_PMCR_P(i),
			PMCR_LINK_SETTINGS_MASK | MT7530_FORCE_MODE,
			MT7530_FORCE_MODE);

		gsw_rmw(fp, MT7530_PCR_P(i), PCR_MATRIX_MASK, PCR_MATRIX_CLR);
		gsw_rmw(fp, MT7530_PSC_P(i), SA_DIS, SA_DIS);
		gsw_rmw(fp, MT7531_DBG_CNT(i), MT7531_DIS_CLR,
			MT7531_DIS_CLR);

		if (i == EN7581_GSW_CPU_PORT) {
			gsw_wr(fp, MT7530_PVC_P(i), PORT_SPEC_TAG);
			gsw_rmw(fp, MT753X_MFC,
				BC_FFP_MASK | UNM_FFP_MASK | UNU_FFP_MASK,
				BC_FFP(BIT(i)) | UNM_FFP(BIT(i)) |
				UNU_FFP(BIT(i)));
			gsw_rmw(fp, MT7531_CFC, MT7531_CPU_PMAP_MASK,
				MT7531_CPU_PMAP(BIT(i)));
			gsw_wr(fp, MT7530_PCR_P(i),
			       PCR_MATRIX(EN7581_GSW_USER_PMAP));
			gsw_rmw(fp, MT7530_PCR_P(i), PCR_PORT_VLAN_MASK,
				EN7581_GSW_PORT_FALLBACK_MODE);
		} else {
			/* mt7530_port_disable() + default PVID 0. */
			gsw_rmw(fp, MT7530_PCR_P(i), PCR_MATRIX_MASK,
				PCR_MATRIX_CLR);
			gsw_rmw(fp, MT7530_PPBV1_P(i), G0_PORT_VID_MASK,
				G0_PORT_VID_DEF);
		}

		gsw_rmw(fp, MT7530_PVC_P(i), PVC_EG_TAG_MASK,
			PVC_EG_TAG(EN7581_GSW_VLAN_EG_CONSISTENT));
	}

	gsw_rmw(fp, MT753X_AGC, LOCAL_EN, LOCAL_EN);

	/* EN7581 special-tag enable (mt7531_setup_common ID_EN7581 branch). */
	gsw_wr(fp, MT753X_CPORT_SPTAG_CFG,
	       CPORT_SW2FE_STAG_EN | CPORT_FE2SW_STAG_EN);

	gsw_fdb_cmd(fp, EN7581_GSW_FDB_FLUSH, NULL);
	gsw_setup_vlan0(fp);
}

/*
 * mt7530_ffsw_setup() equivalent.  Runs after the DSA half, as on the board.
 * Adds the CPU-port force-link state and the user-port PCR membership that
 * the common half leaves at the standalone default.
 */
static void gsw_ffsw_half(struct en7581_fp *fp)
{
	u32 i;

	gsw_trap_frames(fp);
	en7581_gsw_mib_reset(fp);

	gsw_rmw(fp, MT753X_MFC, BC_FFP_MASK | UNM_FFP_MASK | UNU_FFP_MASK, 0);

	for (i = 0; i < EN7581_GSW_NUM_PORTS; i++) {
		gsw_rmw(fp, MT753X_PMCR_P(i),
			PMCR_LINK_SETTINGS_MASK | MT7530_FORCE_MODE,
			MT7530_FORCE_MODE);

		gsw_rmw(fp, MT7530_PCR_P(i), PCR_MATRIX_MASK, PCR_MATRIX_CLR);
		gsw_rmw(fp, MT7530_PSC_P(i), SA_DIS, SA_DIS);
		gsw_rmw(fp, MT7531_DBG_CNT(i), MT7531_DIS_CLR,
			MT7531_DIS_CLR);

		if (i == EN7581_GSW_CPU_PORT) {
			gsw_wr(fp, MT7530_PVC_P(i), PORT_SPEC_TAG);
			gsw_rmw(fp, MT753X_MFC,
				BC_FFP_MASK | UNM_FFP_MASK | UNU_FFP_MASK,
				BC_FFP(BIT(i)) | UNM_FFP(BIT(i)) |
				UNU_FFP(BIT(i)));
			gsw_rmw(fp, MT7531_CFC, MT7531_CPU_PMAP_MASK,
				MT7531_CPU_PMAP(BIT(i)));
			gsw_wr(fp, MT7530_PCR_P(i),
			       PCR_MATRIX(EN7581_GSW_USER_PMAP));
			gsw_rmw(fp, MT7530_PCR_P(i), PCR_PORT_VLAN_MASK,
				EN7581_GSW_PORT_FALLBACK_MODE);
			/* Fixed-link CPU port: force 10G/full-duplex, as
			 * mt753x_phylink_mac_link_up() does for DSA. */
			gsw_rmw(fp, MT753X_PMCR_P(i), PMCR_LINK_SETTINGS_MASK,
				PMCR_MAC_RX_EN | PMCR_MAC_TX_EN |
				PMCR_FORCE_LNK | PMCR_FORCE_SPEED_1000 |
				PMCR_FORCE_FDX | PMCR_FORCE_TX_FC_EN |
				PMCR_FORCE_RX_FC_EN);
		} else if (EN7581_GSW_USER_PMAP & BIT(i)) {
			/* Standalone until a bridge membership event. */
			gsw_ports[i].enabled = true;
			gsw_rmw(fp, MT7530_PCR_P(i), PCR_MATRIX_MASK,
				PCR_MATRIX(BIT(EN7581_GSW_CPU_PORT)));
			gsw_rmw(fp, MT7530_PPBV1_P(i), G0_PORT_VID_MASK,
				G0_PORT_VID_DEF);
		} else {
			gsw_rmw(fp, MT7530_PCR_P(i), PCR_MATRIX_MASK,
				PCR_MATRIX_CLR);
			gsw_rmw(fp, MT7530_PPBV1_P(i), G0_PORT_VID_MASK,
				G0_PORT_VID_DEF);
		}

		gsw_rmw(fp, MT7530_PVC_P(i), PVC_EG_TAG_MASK,
			PVC_EG_TAG(EN7581_GSW_VLAN_EG_CONSISTENT));
	}

	gsw_rmw(fp, MT753X_AGC, LOCAL_EN, LOCAL_EN);
	gsw_wr(fp, MT753X_CPORT_SPTAG_CFG,
	       CPORT_SW2FE_STAG_EN | CPORT_FE2SW_STAG_EN);

	gsw_fdb_cmd(fp, EN7581_GSW_FDB_FLUSH, NULL);
	gsw_setup_vlan0(fp);
}

/*
 * The MT7531-only half of mt7531_setup(): COREPLL programming, GPIO11/12
 * MDC/MDIO mux, PHY core PLL tweak and EEE advertisement disable.  Gated on
 * CREV == 0x7531; the in-tree EN7581 path (mt7988_setup) never runs it.
 */
static void gsw_mt7531_pll_setup(struct en7581_fp *fp)
{
	bool xtal25;
	u32 val, top_sig, trap, crev;

	top_sig = gsw_rd(fp, MT7531_TOP_SIG_SR);
	trap = gsw_rd(fp, MT753X_TRAP);
	crev = gsw_rd(fp, MT7531_CREV);

	if ((crev & CHIP_REV_M) > 0)
		xtal25 = !!(top_sig & PAD_MCM_SMI_EN);
	else
		xtal25 = !!(trap & MT7531_XTAL25);

	/* Step 1: disable COREPLL. */
	val = gsw_rd(fp, MT7531_PLLGP_EN);
	val &= ~EN_COREPLL;
	gsw_wr(fp, MT7531_PLLGP_EN, val);

	/* Step 2: switch to XTAL output. */
	val = gsw_rd(fp, MT7531_PLLGP_EN);
	val |= SW_CLKSW;
	gsw_wr(fp, MT7531_PLLGP_EN, val);

	val = gsw_rd(fp, MT7531_PLLGP_CR0);
	val &= ~RG_COREPLL_EN;
	gsw_wr(fp, MT7531_PLLGP_CR0, val);

	/* Step 3: disable PLLGP and enable program PLLGP. */
	val = gsw_rd(fp, MT7531_PLLGP_EN);
	val |= SW_PLLGP;
	gsw_wr(fp, MT7531_PLLGP_EN, val);

	/* Step 4: program COREPLL output to 500 MHz. */
	val = gsw_rd(fp, MT7531_PLLGP_CR0);
	val &= ~RG_COREPLL_POSDIV_M;
	val |= 2 << RG_COREPLL_POSDIV_S;
	gsw_wr(fp, MT7531_PLLGP_CR0, val);
	udelay(30);

	val = gsw_rd(fp, MT7531_PLLGP_CR0);
	val &= ~RG_COREPLL_SDM_PCW_M;
	val |= (xtal25 ? 0x140000 : 0x190000) << RG_COREPLL_SDM_PCW_S;
	gsw_wr(fp, MT7531_PLLGP_CR0, val);

	val = gsw_rd(fp, MT7531_PLLGP_CR0);
	val |= RG_COREPLL_SDM_PCW_CHG;
	gsw_wr(fp, MT7531_PLLGP_CR0, val);
	udelay(15);

	val = gsw_rd(fp, MT7531_PLLGP_CR0);
	val &= ~RG_COREPLL_SDM_PCW_CHG;
	gsw_wr(fp, MT7531_PLLGP_CR0, val);

	/* 325 MHz for SGMII, 250SSC for RGMII. */
	gsw_wr(fp, MT7531_ANA_PLLGP_CR5, 0xad0000);
	gsw_wr(fp, MT7531_ANA_PLLGP_CR2, 0x4f40000);

	/* Step 6: enable the MT7531 PLL. */
	val = gsw_rd(fp, MT7531_PLLGP_CR0);
	val |= RG_COREPLL_EN;
	gsw_wr(fp, MT7531_PLLGP_CR0, val);

	val = gsw_rd(fp, MT7531_PLLGP_EN);
	val |= EN_COREPLL;
	gsw_wr(fp, MT7531_PLLGP_EN, val);
	udelay(30);
}

static void gsw_mt7531_gpio_pll_eee(struct en7581_fp *fp)
{
	u32 val, top_sig;
	int i;
	int ctrl_phy;

	top_sig = gsw_rd(fp, MT7531_TOP_SIG_SR);

	if (!(top_sig & PAD_DUAL_SGMII_EN)) {
		gsw_mt7531_pll_setup(fp);
	} else {
		/* MT7531AE: GPIO11/12 are MDC/MDIO, not RGMII. */
		gsw_rmw(fp, MT7531_GPIO_MODE1, MT7531_GPIO11_RG_RXD2_MASK,
			MT7531_EXT_P_MDC_11);
		gsw_rmw(fp, MT7531_GPIO_MODE1, MT7531_GPIO12_RG_RXD3_MASK,
			MT7531_EXT_P_MDIO_12);
	}

	gsw_rmw(fp, MT7531_GPIO_MODE0, MT7531_GPIO0_MASK,
		MT7531_GPIO0_INTERRUPT);

	/*
	 * The DSA driver derived the internal control-PHY address from the
	 * MDIO device address, typically 0 -> MT753X_CTRL_PHY_ADDR(0) == 1.
	 * Only a literal MT7531 reaches this code in this backend.
	 */
	ctrl_phy = MT753X_CTRL_PHY_ADDR(0);
	val = gsw_mdio_c45_read(fp, ctrl_phy, MDIO_MMD_VEND2,
				CORE_PLL_GROUP4);
	if (val >= 0) {
		val |= MT7531_RG_SYSPLL_DMY2 | MT7531_PHY_PLL_BYPASS_MODE;
		val &= ~MT7531_PHY_PLL_OFF;
		gsw_mdio_c45_write(fp, ctrl_phy, MDIO_MMD_VEND2,
				   CORE_PLL_GROUP4, (u16)val);
	}

	for (i = ctrl_phy; i < ctrl_phy + EN7581_GSW_NUM_PHYS; i++)
		gsw_mdio_c45_write(fp, i, MDIO_MMD_AN, MDIO_AN_EEE_ADV, 0);
}

int en7581_gsw_apply_static(struct en7581_fp *fp)
{
	if (!fp || !fp->sw.base)
		return -ENODEV;

	gsw_dsa_common_half(fp);
	gsw_ffsw_half(fp);

	/* [C1] The half-sequences write PCR wholesale; drop any stale
	 * mirror state so the driver-side bitmaps match the silicon. */
	fp->mirror_rx = 0;
	fp->mirror_tx = 0;

	/*
	 * C2: program the global egress burst-credit mode once, exactly as
	 * mt753x_tc_setup_qdisc_tbf() does before every ERLCR write.  The
	 * per-port ERLCRs themselves stay untouched here (they are written
	 * only by set_bandwidth()), so a fresh boot leaves every port
	 * unshaped until net configures a rate.
	 */
	gsw_rmw(fp, MT753X_GERLCR, EGR_BC_MASK, EGR_BC_CRC_IPG_PREAMBLE);

	dev_info(fp->dev,
		 "GSW %s static setup applied (DSA common + ffsw halves)\n",
		 gsw_chip_name);
	return 0;
}

/* ------------------------------------------------------------ lifecycle */

int en7581_gsw_init(struct en7581_fp *fp)
{
	int ret;

	if (!fp || !fp->sw.base) {
		pr_err(EN7581_FP_NAME ": GSW window not mapped\n");
		return -ENODEV;
	}

	ret = en7581_gsw_identify(fp);
	if (ret)
		dev_warn(fp->dev,
			 "GSW chip id not in the EN7581/MT7531 family; type->check() will fail switch start\n");

	/*
	 * mt7531_setup()/mt7530_setup() wait for MT753X_TRAP to become
	 * non-zero after reset.  WP1 has already pulsed EN7581_GSW_RST and
	 * waited 10 ms.  Keep the poll for fidelity, but do not abort probe
	 * if the EN7581 strap register reads zero: the in-tree EN7581 setup
	 * path (mt7988_setup) does not consult it either.
	 */
	if (gsw_poll_nonzero(fp, MT753X_TRAP, 100000))
		dev_warn(fp->dev,
			 "GSW TRAP poll timed out; continuing (EN7581 mt7988_setup does not gate on it)\n");

	if (gsw_chip_is_mt7531) {
		u32 i;

		dev_info(fp->dev,
			 "GSW reports MT7531: running mt7531_setup reset/PLL/GPIO/EEE half\n");
		for (i = 0; i < EN7581_GSW_NUM_PORTS; i++)
			gsw_wr(fp, MT753X_PMCR_P(i), MT7531_FORCE_MODE_LNK);
		gsw_wr(fp, MT7530_SYS_CTRL,
		       SYS_CTRL_SW_RST | SYS_CTRL_REG_RST);
		udelay(100);
		gsw_mt7531_gpio_pll_eee(fp);
	} else {
		/* mt7988_setup(): reset the switch PHYs, then common setup. */
		gsw_wr(fp, MT7530_SYS_CTRL, SYS_CTRL_PHY_RST);
		usleep_range(1000, 2000);
	}

	return en7581_gsw_apply_static(fp);
}

void en7581_gsw_disable_ports(struct en7581_fp *fp)
{
	u32 i;

	for (i = 0; i < EN7581_GSW_NUM_PORTS; i++) {
		gsw_rmw(fp, MT753X_PMCR_P(i), PMCR_LINK_SETTINGS_MASK, 0);
		gsw_rmw(fp, MT7530_PCR_P(i), PCR_MATRIX_MASK, PCR_MATRIX_CLR);
		gsw_rmw(fp, MT7530_PSC_P(i), SA_DIS, SA_DIS);
	}
}

void en7581_gsw_cleanup(struct en7581_fp *fp)
{
	unsigned long flags;

	if (!fp || !fp->sw.base)
		return;

	spin_lock_irqsave(&fp->gsw_lock, flags);
	en7581_gsw_disable_ports(fp);
	gsw_fdb_cmd(fp, EN7581_GSW_FDB_FLUSH, NULL);
	spin_unlock_irqrestore(&fp->gsw_lock, flags);
}

/* --------------------------------------------------------- type ops */

/*
 * Bridge membership update.  switch.ko passes (set, clear), where clear is
 * the post-operation bitmap of the port's isolation group
 * (switch_core.c switch_port_set_isolation(); vendor 0x105700).  The
 * official alder ppe_ops_set_switched (0x111980) ignores set and applies
 * clr to the whole port group, so consume clear here as well: every user
 * port gets a full PCR matrix (member = group|CPU, non-member = CPU-only)
 * and MFC gets the group union.  Using set[] and writing only the calling
 * port made joins order-dependent and left stale matrices after a port
 * left the bridge (wp12d_bridge_switch_rea.md §3.3/§3.4, §8.1 P0).
 */
int en7581_gsw_port_set_switched(struct switch_port *port,
				 unsigned long *set, unsigned long *clear)
{
	struct en7581_fp *fp = gsw_fp_for_mac(port->mac);
	unsigned long flags;
	u32 members;

	if (!fp)
		return -ENODEV;
	if (gsw_port_is_cpu(port))
		return 0;

	/* The official handler falls back to set only when clr is absent. */
	if (clear)
		members = (u32)clear[0];
	else if (set)
		members = (u32)set[0];
	else
		members = 0;
	members &= EN7581_GSW_USER_PMAP;

	spin_lock_irqsave(&fp->gsw_lock, flags);
	gsw_port_matrix(fp, members);
	spin_unlock_irqrestore(&fp->gsw_lock, flags);

	return 0;
}

int en7581_gsw_port_set_enabled(struct switch_mac *mac,
				struct switch_port *port, int state)
{
	struct en7581_fp *fp = gsw_fp_for_mac(mac);
	struct en7581_gsw_port_state *st;
	unsigned long flags;
	unsigned long snap[2];
	bool link_up = false;
	u8 id;

	if (!fp || !mac)
		return -ENODEV;
	if (!port->dev || gsw_port_is_cpu(port))
		return 0;

	id = port->id & 0x7;
	st = &gsw_ports[id];

	spin_lock_irqsave(&fp->gsw_lock, flags);
	if (state == 0) {
		st->enabled = false;
		gsw_rmw(fp, MT753X_PMCR_P(id), PMCR_LINK_SETTINGS_MASK, 0);
		/*
		 * Keep PCR: the port is still a bridge member while it is
		 * administratively down.  Only the MAC path (PMCR) and
		 * learning (PSC) are disabled; the membership matrix is
		 * replayed on the next up.
		 */
		gsw_rmw(fp, MT7530_PSC_P(id), SA_DIS, SA_DIS);
	} else {
		st->enabled = true;
		/*
		 * Replay the current isolation-group matrix instead of
		 * resetting PCR to CPU-only.  switch.ko keeps the group
		 * bitmap at mac->iso_bitmap; group 1 (+0x10) is the one it
		 * snapshots for set_switched() (switch_core.c
		 * switch_port_set_isolation(), vendor 0x105700:
		 * *(u64 *)(mac + 0x4d88)).  Without the replay a link flap
		 * silently drops bridge membership until net re-sends
		 * 0x89FE sub 10 (wp12d_bridge_switch_rea.md §3.3/§8.1 P0).
		 */
		memcpy(snap, mac->iso_bitmap + 0x10, sizeof(snap));
		gsw_port_matrix(fp, (u32)snap[0]);
		gsw_port_pvid_program(fp, id);
		/* Re-apply the MAC link state: a chip re-init (type->reset)
		 * clears PMCR while phy_helper still caches the link as up
		 * and may not deliver another link_changed event. */
		link_up = gsw_port_link_program_locked(fp, port);
	}
	spin_unlock_irqrestore(&fp->gsw_lock, flags);

	if (state != 0) {
		/*
		 * WP12e F2 (wp12e_wedge_rea.md §3.2): the frozen vendor
		 * switch_port_open() only starts TX queue 0 (switch.ko
		 * 0x1032e8) while switch_port_stop() stopped all queues
		 * (switch_port.c:1148).  6.18 dev_open()/dev_activate()
		 * does not start driver queues, so the carrier-up
		 * linkwatch watchdog fires on the still-stopped queue 1.
		 * The vendor switch_post_start() (0x5ae0, switch_core.c:
		 * 851-874) wakes all queues for IFF_UP ports; mirror it.
		 * Called outside gsw_lock, RTNL contexts only.
		 */
		netif_tx_start_all_queues(port->dev);
		if (link_up)
			netif_carrier_on(port->dev);
		else
			netif_carrier_off(port->dev);
	}

	return 0;
}

/*
 * Boot-time port-id audit (wp12d_bridge_switch_rea.md §2.1, §8.1 P2).
 * The GSW matrix code addresses ports by switch_port->id, which
 * switch_init_of() takes from each DT port node's "reg" property
 * (lan2/lan3/lan4 = 2/3/4 on this board).  The RouterOS net store keys
 * 5/6/7 are not port ids; a non-CPU port outside USER_PMAP would make the
 * PCR loop address a non-existent or CPU port, so warn loudly instead.
 */
void en7581_gsw_validate_ports(struct switch_mac *mac)
{
	u32 i;

	if (!mac)
		return;

	for (i = 0; i < mac->port_count && i < 128; i++) {
		struct switch_port *port = mac->ports[i];

		if (!port || gsw_port_is_cpu(port))
			continue;
		if (port->id >= EN7581_GSW_NUM_PORTS ||
		    !(EN7581_GSW_USER_PMAP & (1u << port->id)))
			WARN(1, "unexpected switch port id %u (front-panel ids are 2/3/4)\n",
			     port->id);
	}
}

/*
 * Slow skb path.  Copy the frame into an skb_bin buffer, latch the egress
 * port/tpid and hand it to WP3's descriptor builder through the master fast
 * path.  en7581_tx_fast() owns the buffer on every return path (the frozen
 * weak stub frees it, and WP3 must do the same); switch.ko only wants one
 * queued-buffer count from us.
 */
int en7581_gsw_port_xmit(struct switch_port *port, struct sk_buff *skb,
			 u32 cpu, void *iso_ctx)
{
	struct en7581_fp *fp = gsw_fp_for_mac(port->mac);
	struct fp_buf fpb;
	u32 len;
	u8 *buf;
	u8 tpid = 0;
	u16 proto;
	int ret;

	(void)cpu;
	(void)iso_ctx;

	if (!fp || !skb)
		goto drop;

	len = skb->len;
	if (len > (u32)fp->mac->dev->l2mtu + EN7581_SKB_BIN_HEADROOM)
		goto drop;

	buf = skb_bin_alloc_buffer(GFP_ATOMIC);
	if (!buf)
		goto drop;

	if (skb_copy_bits(skb, 0, buf + EN7581_RX_DATA_OFFSET, len)) {
		skb_bin_free_buffer(buf);
		goto drop;
	}

	if (len >= EN7581_MTK_TPID_OFFSET + 2) {
		proto = get_unaligned_be16(buf + EN7581_RX_DATA_OFFSET +
					   EN7581_MTK_TPID_OFFSET);
		if (proto == ETH_P_8021Q)
			tpid = EN7581_MTK_TPID_8100;
		else if (proto == ETH_P_8021AD)
			tpid = EN7581_MTK_TPID_88A8;
	}

	en7581_gsw_latch_tx_tag((u8)(port->id & 0x7), tpid);
	fp_buf_set(&fpb, buf + EN7581_RX_DATA_OFFSET, (u16)len);

	if (!fp->mac->dev) {
		skb_bin_free_buffer(buf);
		goto drop;
	}

	ret = en7581_tx_fast(fp->mac->dev, &fpb);
	consume_skb(skb);
	return ret > 0 ? 1 : 0;

drop:
	consume_skb(skb);
	return 0;
}

int en7581_gsw_port_xmit_fast(struct switch_port *port, struct fp_buf *fpb,
			      void *iso_ctx)
{
	void *addr;
	u16 len, proto;
	u8 tpid = 0;

	(void)iso_ctx;

	addr = fp_buf_addr(fpb);
	len = fp_buf_len(fpb);

	if (len >= EN7581_MTK_TPID_OFFSET + 2) {
		proto = get_unaligned_be16((u8 *)addr + EN7581_MTK_TPID_OFFSET);
		if (proto == ETH_P_8021Q)
			tpid = EN7581_MTK_TPID_8100;
		else if (proto == ETH_P_8021AD)
			tpid = EN7581_MTK_TPID_88A8;
	}

	en7581_gsw_latch_tx_tag((u8)(port->id & 0x7), tpid);
	return 0;
}

void en7581_gsw_latch_tx_tag(u8 port, u8 tpid)
{
	struct en7581_tx_tag *tag = this_cpu_ptr(&en7581_gsw_tx_tag);

	tag->port = port & 0x7;
	tag->tpid = tpid;
}

u32 en7581_gsw_tx_tag_value(void)
{
	struct en7581_tx_tag tag = *this_cpu_ptr(&en7581_gsw_tx_tag);

	return ((u32)tag.tpid << 8) | (1u << (tag.port & 0x7));
}

u8 en7581_gsw_tx_tag_port(void)
{
	return this_cpu_read(en7581_gsw_tx_tag.port) & 0x7;
}

u8 en7581_gsw_tx_tag_tpid(void)
{
	return this_cpu_read(en7581_gsw_tx_tag.tpid);
}

void en7581_gsw_port_link_changed(struct switch_port *port)
{
	struct en7581_fp *fp = gsw_fp_for_mac(port->mac);
	struct net_device *dev = port->dev;
	unsigned long flags;
	bool link_up;

	if (!fp || !dev || gsw_port_is_cpu(port))
		return;

	spin_lock_irqsave(&fp->gsw_lock, flags);
	link_up = gsw_port_link_program_locked(fp, port);
	spin_unlock_irqrestore(&fp->gsw_lock, flags);

	if (link_up)
		netif_carrier_on(dev);
	else
		netif_carrier_off(dev);
}

int en7581_gsw_port_info(struct switch_port *port, void *out)
{
	(void)port;
	/* Copper port, no SFP: the vendor marker at reserved2+4 is 0. */
	if (out)
		*(u32 *)((u8 *)out + 4) = 0;
	return 0;
}

int en7581_gsw_set_stp(struct switch_port *port, u32 mst, u32 state)
{
	struct en7581_fp *fp = gsw_fp_for_mac(port->mac);
	unsigned long flags;

	(void)mst;

	if (!fp || gsw_port_is_cpu(port))
		return 0;

	spin_lock_irqsave(&fp->gsw_lock, flags);
	gsw_rmw(fp, MT7530_SSP_P(port->id & 0x7), FID_PST_MASK(EN7581_GSW_FID_BRIDGED),
		FID_PST(EN7581_GSW_FID_BRIDGED, state & 0x3));
	spin_unlock_irqrestore(&fp->gsw_lock, flags);

	return 0;
}

int en7581_gsw_set_aging(struct switch_mac *mac, u32 aging)
{
	struct en7581_fp *fp = gsw_fp_for_mac(mac);
	unsigned long flags;
	unsigned int secs = aging ? aging : 1;
	unsigned int best_cnt = 1, best_unit = 0, best_err = ~0u;
	unsigned int cnt;

	if (!fp)
		return -ENODEV;

	/* Same closest-pair search as mt7530_set_ageing_time(): the applied
	 * timer is (AGE_CNT + 1) * (AGE_UNIT + 1) seconds. */
	for (cnt = 1; cnt <= AGE_CNT_MAX; cnt++) {
		unsigned int unit = secs / (cnt + 1) - 1;
		unsigned int err;

		if (unit > AGE_UNIT_MAX)
			continue;
		err = secs - (cnt + 1) * (unit + 1);
		if (err < best_err) {
			best_err = err;
			best_cnt = cnt;
			best_unit = unit;
			if (!err)
				break;
		}
	}

	spin_lock_irqsave(&fp->gsw_lock, flags);
	gsw_wr(fp, MT7530_AAC, AGE_CNT(best_cnt) | AGE_UNIT(best_unit));
	spin_unlock_irqrestore(&fp->gsw_lock, flags);

	return 0;
}

int en7581_gsw_port_set_opts(struct switch_port *port)
{
	struct en7581_fp *fp = gsw_fp_for_mac(port->mac);
	struct en7581_gsw_port_state *st;
	unsigned long flags;
	u16 opts = port->opts;
	u8 id;

	if (!fp || gsw_port_is_cpu(port))
		return 0;

	id = port->id & 0x7;
	st = &gsw_ports[id];
	st->learning = !!(opts & BIT(0));

	spin_lock_irqsave(&fp->gsw_lock, flags);
	gsw_rmw(fp, MT7530_PSC_P(id), SA_DIS, st->learning ? 0 : SA_DIS);
	gsw_rmw(fp, MT753X_MFC, UNU_FFP(BIT(id)),
		(opts & BIT(2)) ? UNU_FFP(BIT(id)) : 0);
	gsw_rmw(fp, MT753X_MFC, UNM_FFP(BIT(id)),
		(opts & BIT(3)) ? UNM_FFP(BIT(id)) : 0);
	gsw_rmw(fp, MT753X_MFC, BC_FFP(BIT(id)),
		(opts & BIT(4)) ? BC_FFP(BIT(id)) : 0);
	spin_unlock_irqrestore(&fp->gsw_lock, flags);

	return 0;
}

/*
 * Flush one port's ATU entries for @vid (0 = every VID).  The switch has a
 * global FLUSH command only, so collect the matching entries first (the
 * ATU search cursor is invalidated by a write) and then erase/update them.
 */
int en7581_gsw_port_flush(struct switch_port *port, u32 vid)
{
	struct en7581_fp *fp = gsw_fp_for_mac(port->mac);
	struct en7581_gsw_fdb *hit;
	unsigned long flags;
	u32 rsp = 0;
	int n = 0, i, ret = 0;
	u8 id;

	if (!fp || gsw_port_is_cpu(port))
		return 0;

	id = port->id & 0x7;
	hit = kcalloc(EN7581_GSW_NUM_FDB_RECORDS, sizeof(*hit), GFP_KERNEL);
	if (!hit) {
		spin_lock_irqsave(&fp->gsw_lock, flags);
		gsw_fdb_cmd(fp, EN7581_GSW_FDB_FLUSH, NULL);
		spin_unlock_irqrestore(&fp->gsw_lock, flags);
		return 0;
	}

	spin_lock_irqsave(&fp->gsw_lock, flags);
	if (gsw_fdb_cmd(fp, EN7581_GSW_FDB_START, &rsp))
		goto out;

	for (i = 0; i < EN7581_GSW_NUM_FDB_RECORDS; i++) {
		if (rsp & ATC_SRCH_HIT) {
			struct en7581_gsw_fdb fdb;

			gsw_fdb_read(fp, &fdb);
			if ((fdb.port_mask & BIT(id)) &&
			    (!vid || fdb.vid == vid) && n < EN7581_GSW_NUM_FDB_RECORDS)
				hit[n++] = fdb;
		}
		if (rsp & ATC_SRCH_END)
			break;
		if (gsw_fdb_cmd(fp, EN7581_GSW_FDB_NEXT, &rsp))
			break;
	}

	for (i = 0; i < n; i++) {
		u8 mask = hit[i].port_mask & ~BIT(id);

		gsw_fdb_write(fp, hit[i].vid, mask, hit[i].mac, -1,
			      mask ? STATIC_ENT : STATIC_EMP);
		if (gsw_fdb_cmd(fp, EN7581_GSW_FDB_WRITE, NULL)) {
			ret = -ETIMEDOUT;
			break;
		}
	}
out:
	spin_unlock_irqrestore(&fp->gsw_lock, flags);
	kfree(hit);
	return ret;
}

int en7581_gsw_port_add_vlan(struct switch_mac *mac, struct switch_port *port,
			     u16 vid, u32 flags)
{
	struct en7581_fp *fp = gsw_fp_for_mac(mac);
	struct en7581_gsw_port_state *st;
	unsigned long flags_l;
	bool untagged;
	u8 id, egress;

	if (!fp || vid > 4094)
		return -EINVAL;

	if (!port || gsw_port_is_cpu(port))
		return 0;

	/* Official alder/hk semantics (alder 0x110a3c; wp12e_vtu_rea.md
	 * §6.2.1): VID 1 is never programmed into the VTU, including the
	 * PVID join of a bridge port.
	 */
	if (vid == 1)
		return 0;

	id = port->id & 0x7;
	st = &gsw_ports[id];

	/*
	 * VID 0 is RouterOS's "unset"/catch-all.  It has a permanent VTU
	 * entry created by gsw_setup_vlan0(); only a PVID request changes
	 * any state here (ffsw m18 behaviour).
	 */
	if (!vid) {
		if (flags & EN7581_GSW_VLAN_PVID) {
			spin_lock_irqsave(&fp->gsw_lock, flags_l);
			st->pvid = 0;
			if (st->vlan_filtering)
				gsw_rmw(fp, MT7530_PPBV1_P(id),
					G0_PORT_VID_MASK, G0_PORT_VID_DEF);
			gsw_rmw(fp, MT7530_PVC_P(id), ACC_FRM_MASK,
				gsw_acc_frm(st->frame_types));
			spin_unlock_irqrestore(&fp->gsw_lock, flags_l);
		}
		return 0;
	}

	/* Official alder/hk semantics (alder 0x110a3c; wp12e_vtu_rea.md
	 * §6.2.1): UNTAGGED/FORCE are logged as unimplemented and only a
	 * PVID add programs the VTU; a tagged non-PVID add is a no-op.
	 * The official member mask contains the calling port only, so the
	 * CPU port must not be added automatically.
	 */
	if (flags & EN7581_GSW_VLAN_UNTAGGED)
		pr_info("SW_VLAN_UNTAGGED, WHAT TO DO?\n");
	if (flags & EN7581_GSW_VLAN_FORCE)
		pr_info("SW_VLAN_FORCE, WHAT TO DO?\n");
	if (!(flags & EN7581_GSW_VLAN_PVID))
		return 0;
	pr_info("SW_VLAN_PVID, WHAT TO DO?\n");

	untagged = !!(flags & EN7581_GSW_VLAN_UNTAGGED);
	egress = untagged ? EN7581_GSW_VLAN_EGRESS_UNTAG :
			    EN7581_GSW_VLAN_EGRESS_TAG;

	spin_lock_irqsave(&fp->gsw_lock, flags_l);
	gsw_vlan_update(fp, vid, id, egress, true);
	st->pvid = vid;
	if (st->vlan_filtering)
		gsw_rmw(fp, MT7530_PPBV1_P(id), G0_PORT_VID_MASK,
			G0_PORT_VID(vid));
	gsw_rmw(fp, MT7530_PVC_P(id), ACC_FRM_MASK,
		gsw_acc_frm(st->frame_types));
	spin_unlock_irqrestore(&fp->gsw_lock, flags_l);

	return 0;
}

int en7581_gsw_port_del_vlan(struct switch_mac *mac, struct switch_port *port,
			     u16 vid)
{
	struct en7581_fp *fp = gsw_fp_for_mac(mac);
	struct en7581_gsw_port_state *st;
	unsigned long flags;

	if (!fp)
		return -ENODEV;
	if (vid > 4094)
		return -EINVAL;

	/* A CPU-port or bridge-master delete must not remove CPU membership. */
	if (!port || gsw_port_is_cpu(port))
		return 0;
	/* VID 0 is the permanent catch-all; never delete it. */
	if (!vid)
		return 0;

	st = &gsw_ports[port->id & 0x7];

	/* Official alder/hk semantics (alder 0x110b88; wp12e_vtu_rea.md
	 * §6.2.2): drop the port from the member mask.  gsw_vlan_update()
	 * writes VAWD1=VAWD2=0 (entry invalidated) once the last member is
	 * gone, so no CPU-only residue remains.
	 */
	spin_lock_irqsave(&fp->gsw_lock, flags);
	gsw_vlan_update(fp, vid, port->id & 0x7,
			EN7581_GSW_VLAN_EGRESS_UNTAG, false);

	if (st->pvid == vid) {
		st->pvid = G0_PORT_VID_DEF;
		if (st->vlan_filtering)
			gsw_rmw(fp, MT7530_PVC_P(port->id & 0x7),
				ACC_FRM_MASK, EN7581_GSW_VLAN_ACC_TAGGED);
		gsw_rmw(fp, MT7530_PPBV1_P(port->id & 0x7),
			G0_PORT_VID_MASK, G0_PORT_VID_DEF);
	}
	spin_unlock_irqrestore(&fp->gsw_lock, flags);

	return 0;
}

int en7581_gsw_port_set_vlan_opts(struct switch_port *port, u32 flags)
{
	struct en7581_fp *fp = gsw_fp_for_mac(port->mac);
	struct en7581_gsw_port_state *st;
	unsigned long lflags;

	if (!fp || gsw_port_is_cpu(port))
		return 0;

	st = &gsw_ports[port->id & 0x7];
	st->frame_types = flags & 0x3;

	spin_lock_irqsave(&fp->gsw_lock, lflags);
	gsw_rmw(fp, MT7530_PVC_P(port->id & 0x7), ACC_FRM_MASK,
		gsw_acc_frm(st->frame_types));
	spin_unlock_irqrestore(&fp->gsw_lock, lflags);

	return 0;
}

int en7581_gsw_fdb_set(struct switch_mac *mac, u32 port, u8 flags, void *fdb)
{
	struct en7581_fp *fp = gsw_fp_for_mac(mac);
	struct en7581_gsw_fdb_key *key = fdb;
	unsigned long lflags;
	int ret;

	if (!fp || !key)
		return -EINVAL;

	/*
	 * flags bit 0 is the reconstructed core's "direct port" flag: 1 for
	 * an event on one of our port netdevices (port is the switch port
	 * id), 0 for a bridge-master event (port is mac->reserved_c0, not a
	 * hardware port).  Bridge-master events are ignored on the ATU path,
	 * as in the vendor backends (ath8327_fdb_set 0x4d58 and
	 * mv88e6xxx_fdb_op 0x12d4 both gate on the direct-port flag).
	 */
	if (!(flags & 1) || port >= EN7581_GSW_PORTS)
		return 0;

	/*
	 * key->is_add is the vendor add/delete selector (key byte 8).  The
	 * repaired core writes (event == SWITCHDEV_FDB_ADD_TO_DEVICE) there
	 * (wp12c6_fdb_event_type.patch; vendor core 0x3b58-0x3b5c), and both
	 * vendor backends branch on that byte: ath8327_fdb_set 0x4d8c
	 * (ldrb w3,[x3,#8]; cbz -> erase helper) and mv88e6xxx_fdb_op
	 * 0x131c.  An unrepaired core zeroes the byte, so every event then
	 * takes the delete branch.
	 *
	 * The MT7531-family ATU has no separate delete command.  The manual
	 * (MT7531 RM for Development Board v1.0, s2.4.1 "MAC Address Table"
	 * and s2.7 ATC/ATWD) defines AC_CMD as 000 read / 001 write /
	 * 010 clean-all / 100 start-search / 101 next-search, with 011 and
	 * 110-111 reserved, and says of 001: "Supports modify, add, and
	 * remove".  Removal is therefore a single-entry WRITE with the
	 * entry's STATUS field cleared to 00 ("Entry is empty"), which is
	 * exactly the upstream mt7530 erase-by-key idiom
	 * (mt7530_port_fdb_del(), mt7530.c:1773-1787, and
	 * mt7530_port_mdb_del(): gsw_fdb_write(..., STATIC_EMP) followed by
	 * FDB_WRITE).  A write of a key that is not present is a no-op in
	 * the ATU (an empty slot is never matched by MAC+VID), so a delete
	 * of an unknown MAC cannot corrupt a neighbour.
	 *
	 * C4 interaction: the multicast MDB path never reaches this
	 * function.  switchdev PORT_MDB/HOST_MDB objects are dispatched by
	 * switch_port_obj_add/del() to type->mdb_set() (+0xd8), while only
	 * the FDB notifier (switch_switchdev_event(), vendor 0x104290) calls
	 * type->fdb_set() (+0x108).  MDB writes go through
	 * gsw_mdb_atu_probe/commit(), which have their own STATIC_EMP
	 * erase-on-last-member rule and never read key byte 8.
	 */
	spin_lock_irqsave(&fp->gsw_lock, lflags);
	gsw_fdb_write(fp, key->vid ? key->vid : 1, BIT(port), key->addr, -1,
		      key->is_add ? STATIC_ENT : STATIC_EMP);
	ret = gsw_fdb_cmd(fp, EN7581_GSW_FDB_WRITE, NULL);
	spin_unlock_irqrestore(&fp->gsw_lock, lflags);

	return ret;
}

/*
 * en7581_gsw_fdb_get - type->fdb_get (+0x110): the 0x89FE sub-11 FDB lookup.
 *
 * Wire contract (vendor switch.ko switch_ioctl, disassembly 0x6e78-0x6f94):
 * a 9-byte key is copied from udata+8, fdb_get() runs under
 * mac->fdb_mutex, and a 0x18-byte result is copied back to udata+0x20.
 * The vendor shipped fdb_get only in its Marvell backends, and
 * mv88e6xxx_fdb_get (0x103584) reads the key as
 *
 *   key[0]     flags: 0 = match vid+MAC, nonzero = match the MAC in any vid
 *   key[1..2]  vid, little-endian
 *   key[3..8]  MAC address
 *
 * The ATU variant keeps that exact framing.
 *
 * The exact-vid path is the canonical MT7530 ATU key probe
 * (mt7530_port_mdb_add, mt7530.c:1837-1844, and mt7530_ffsw_fdb_add,
 * mt7530-ffsw.c:458-473): write the key with STATIC_EMP (the write-miss
 * type; ffsw relies on such a lookup leaving a matching dynamic entry in
 * place), issue FDB_READ and read the port mask back from ATRD.
 * gsw_fdb_cmd() turns ATC_INVALID into -EINVAL.  The any-vid path walks
 * the ATU with START/NEXT (same cursor idiom as en7581_gsw_port_flush)
 * and matches the MAC only.
 *
 * The result is the vendor Marvell layout (6 u16 words, 0x18 bytes),
 * with the one field the ATU probe cannot reproduce marked below:
 *
 *   [0]      port id (lowest bit of the ATU port mask; 0xff if detached)
 *   [1]      vid, network order
 *   [2..3]   MAC bytes 0..3 / 4..7, network order
 *   [4..5]   entry value: u32 1 for a static ATU entry, 0 for dynamic
 *   [6]      0x100, the vendor entry valid flag word
 *   [7]      ATU location: the ATC hash-bucket number of the exact-vid
 *            probe, or the ATU walk ordinal of an any-vid hit.  The
 *            vendor put its chip-internal scan index here; the ATU probe
 *            has no such cursor, so this is the closest real chip fact.
 *   [8..9]   vid + MAC word echo (u32 view of words 1..2)
 *   [10]     MAC high word echo
 *
 * The frozen core (switch_port.c case 11) leaves the descriptor untouched
 * when fdb_get() fails, so a miss reaches userspace as no result, the
 * same outcome the vendor produced by ignoring the return value.
 *
 * Runs entirely under gsw_lock with the existing atomic ATC poll; nothing
 * sleeps and no register outside the 0x74-0x8c ATU window is touched.
 */
int en7581_gsw_fdb_get(struct switch_mac *mac, const u8 *key, void *out)
{
	struct en7581_fp *fp = gsw_fp_for_mac(mac);
	struct en7581_gsw_fdb fdb = { 0 };
	u32 *res32 = out;
	u16 *res = out;
	unsigned long lflags;
	u32 loc = 0;
	u16 vid;
	int ret;

	if (!fp || !key || !out)
		return -EINVAL;

	if (key[0]) {
		u32 rsp = 0;
		int i;

		ret = -ENOENT;
		spin_lock_irqsave(&fp->gsw_lock, lflags);
		if (gsw_fdb_cmd(fp, EN7581_GSW_FDB_START, &rsp))
			goto out_unlock;
		for (i = 0; i < EN7581_GSW_NUM_FDB_RECORDS; i++) {
			struct en7581_gsw_fdb cand = { 0 };

			if (rsp & ATC_SRCH_HIT) {
				gsw_fdb_read(fp, &cand);
				if (!memcmp(cand.mac, key + 3, ETH_ALEN)) {
					fdb = cand;
					loc = (u32)i;
					ret = 0;
					break;
				}
			}
			if (rsp & ATC_SRCH_END)
				break;
			if (gsw_fdb_cmd(fp, EN7581_GSW_FDB_NEXT, &rsp))
				break;
		}
out_unlock:
		spin_unlock_irqrestore(&fp->gsw_lock, lflags);
		if (ret)
			return ret;
	} else {
		u32 atc = 0;

		vid = (u16)(key[1] | (key[2] << 8));
		if (!vid)
			vid = 1;	/* fdb_set() bridged default */

		spin_lock_irqsave(&fp->gsw_lock, lflags);
		gsw_fdb_write(fp, vid, 0, key + 3, 0, STATIC_EMP);
		ret = gsw_fdb_cmd(fp, EN7581_GSW_FDB_READ, &atc);
		if (!ret) {
			gsw_fdb_read(fp, &fdb);
			loc = (atc >> 16) & 0xfff;
		}
		spin_unlock_irqrestore(&fp->gsw_lock, lflags);

		if (ret)
			return ret;
	}

	memset(res, 0, 12 * sizeof(*res));
	res[0] = fdb.port_mask ? (u16)__ffs(fdb.port_mask) : 0xff;
	res[1] = htons(fdb.vid);
	res[2] = ((u16)fdb.mac[0] << 8) | fdb.mac[1];
	res[3] = ((u16)fdb.mac[2] << 8) | fdb.mac[3];
	res32[2] = fdb.noarp ? 1 : 0;
	res[6] = 0x100;
	res[7] = (u16)loc;
	/* vendor: *(u32 *)(param_3 + 8) = *(u32 *)(param_3 + 1); */
	memcpy(&res[8], &res[1], sizeof(u32));
	res[10] = ((u16)fdb.mac[4] << 8) | fdb.mac[5];

	return 0;
}

/*
 * ---------------------------------------------------------- port mirroring
 *
 * type->set_mirror (+0x158) and type->set_mirror_port (+0x160) are the two
 * slots behind SIOCDEVPRIVATE 0x89F5.  Register semantics follow the
 * upstream mt7530 DSA driver (mt753x_port_mirror_add/_del, mt7530.c:2076
 * and :2114) with the MT7531 field layout:
 *
 *   MT7531_CFC (ARL block, offset 0x04)  one monitor port for the chip
 *       bit 19      MT7531_MIRROR_EN
 *       bits 18..16 MT7531_MIRROR_PORT_MASK (monitor port id)
 *   MT7530_PCR_P(p) = 0x2004 + p*0x100
 *       bit 9       PORT_TX_MIR
 *       bit 8       PORT_RX_MIR
 *
 * Upstream keeps one monitor port per chip and rejects a second one with
 * -EEXIST; mirror_rx/mirror_tx are driver-side bitmaps of the ports that
 * currently carry the ingress/egress mirror bit.  They live in struct
 * en7581_fp so the state survives across ioctls and is cleared with the
 * rest of the static setup in en7581_gsw_apply_static().
 *
 * 0x89F5 wire payload (nova/bin/net + libumsg.so disassembly):
 *
 *   port device (switch_port_ioctl_private, switch_port.c:1893)
 *       desc[0] = sub  = bit0 enable, bit1 ingress   (net 0x174f28 builds
 *                        it from the switch-store +0xf4/+0xf5 bytes)
 *       desc[1] = arg  = monitor port id, or -1
 *
 *   master device (switch_ioctl, switch_port.c:2255)
 *       args[0] = bit0 enable, bit1 ingress, bits 8..15 a port selector
 *       args[1] = monitor port id, either plain (net 0x174f28 style) or
 *                 packed as {u8 monitor, u16 hw port id, pad} (net
 *                 FUN_000f5048 stages {u8 enable; u32 selector; u16 hw
 *                 port; u8 monitor} at ifr_data+8).  0xffffffff, and an
 *                 all-ones top byte, mean "disable".
 *
 * The master-path port selector is a RouterOS port-list index / store key,
 * not a GSW port id (en7581_main.c: front-panel ids are the DTS "reg"
 * values 2/3/4 while the net store uses 5..7), so it is only honoured when
 * it is one of EN7581_GSW_USER_PMAP's bits.  Any other selector makes the
 * call a chip-wide "program the monitor target" request, which is what the
 * vendor alder backend's ppe_ops_set_mirror() does with its port argument.
 * A selector that names the CPU port (6) is rejected with -EINVAL and
 * logged: the CPU port is the conduit to the host, not a front-panel port,
 * and DSA never exposes it as a user port (structural refusal).  Every
 * other port in USER_PMAP -- lan2/lan3/lan4 alike -- is a legal source.
 * Per-port mirroring for the front panel normally arrives through the port
 * device's +0x160 slot, where the source port is unambiguous.
 *
 * MT7531_CFC overlaps MT7531_CPU_PMAP (bits 7..0), and PCR bits 8/9 are
 * outside every field written elsewhere in this file (PCR_MATRIX bits
 * 16..23, PORT_VLAN bits 0..1, PORT_SPEC_TAG bit 5, PORT_PRI bits 24..26,
 * EG_TAG bits 28..29), so the read-modify-writes cannot collide with the
 * matrix/VLAN programming.
 *
 * EN7581 window: 0x04 and 0x2004..0x2604 are inside the valid GSW
 * aperture (EN7581_GSW_REG_MAX 0x7ffc) and outside the guarded Port 6
 * SGMII + undecoded hole range (0x6000..0x6fff), so the types behind
 * gsw_valid_off() admit both.
 * The sequences below use the raw gsw_rd/gsw_wr primitives under
 * fp->gsw_lock, exactly like every other register sequence in this file.
 */

/*
 * gsw_mirror_port_ok - which port ids may take part in mirroring.
 *
 * The CPU port is refused on structural grounds: it is the conduit to the
 * host CPU, not a front-panel port, DSA never registers it as a user port,
 * and mirroring into or out of it has no meaning for the silicon.
 *
 * lan4 (GSW port 4 on this board, DTS "reg" = 4, internal PHY 12) is a
 * normal front-panel port here.  It is deliberately NOT protected: the
 * vendor alder backend's ppe_ops_set_mirror() has no such check, R-01
 * makes official behaviour authoritative, and a board-only guard would be
 * a permanent behavioural divergence from the vendor.  The board is
 * RAM-only and recoverable over the serial console, so a bad mirror
 * configuration is diagnosable rather than fatal (user directive
 * 2026-12-03: do not specially protect lan4).
 */
static bool gsw_mirror_port_ok(u32 port)
{
	return port < EN7581_GSW_PORTS &&
	       port != EN7581_GSW_CPU_PORT;
}

/*
 * gsw_mirror_monitor - decode the monitor word of a 0x89F5 payload.
 * Returns -1 for "disable mirroring", -EINVAL for an unusable id, else a
 * usable port id.
 */
static int gsw_mirror_monitor(u32 arg)
{
	u32 mon;

	if (arg == 0xffffffffu || (arg & 0xff000000u) == 0xff000000u)
		return -1;
	mon = (arg & 0xffffff00u) ? ((arg >> 24) & 0xff) : (arg & 0xff);
	if (!gsw_mirror_port_ok(mon))
		return -EINVAL;
	return (int)mon;
}

/* Write the chip-wide monitor target; @monitor < 0 disables mirroring. */
static void gsw_mirror_target_locked(struct en7581_fp *fp, int monitor)
{
	u32 val = gsw_rd(fp, MT7531_CFC);

	val &= ~(MT7531_MIRROR_EN | MT7531_MIRROR_PORT_MASK);
	if (monitor >= 0)
		val |= MT7531_MIRROR_EN | MT7531_MIRROR_PORT_SET((u32)monitor);
	gsw_wr(fp, MT7531_CFC, val);
}

/* Set or clear one direction bit in PCR(@port); caller holds gsw_lock. */
static void gsw_mirror_port_bit(struct en7581_fp *fp, u32 port, bool ingress,
				bool set)
{
	u32 bit = ingress ? PORT_RX_MIR : PORT_TX_MIR;

	gsw_rmw(fp, MT7530_PCR_P(port), bit, set ? bit : 0);
}

/*
 * gsw_mirror_add_locked - mt753x_port_mirror_add() for one (port,
 * direction) pair.  Caller holds gsw_lock and has validated @monitor.
 */
static int gsw_mirror_add_locked(struct en7581_fp *fp, u32 port, bool ingress,
				 int monitor)
{
	u32 *map = ingress ? &fp->mirror_rx : &fp->mirror_tx;
	u32 cfc;

	if (*map & BIT(port))
		return -EEXIST;

	cfc = gsw_rd(fp, MT7531_CFC);
	if ((cfc & MT7531_MIRROR_EN) &&
	    (int)((cfc & MT7531_MIRROR_PORT_MASK) >> 16) != monitor)
		return -EEXIST;

	gsw_mirror_target_locked(fp, monitor);
	gsw_mirror_port_bit(fp, port, ingress, true);
	*map |= BIT(port);
	return 0;
}

/*
 * gsw_mirror_del_locked - mt753x_port_mirror_del() for one (port,
 * direction) pair.  Drops the direction bit and, once no source port is
 * left, the chip-wide enable.  Caller holds gsw_lock.
 */
static void gsw_mirror_del_locked(struct en7581_fp *fp, u32 port, bool ingress)
{
	u32 *map = ingress ? &fp->mirror_rx : &fp->mirror_tx;

	gsw_mirror_port_bit(fp, port, ingress, false);
	*map &= ~BIT(port);
	if (!fp->mirror_rx && !fp->mirror_tx)
		gsw_mirror_target_locked(fp, -1);
}

/*
 * en7581_gsw_set_mirror - type->set_mirror (+0x158): master 0x89F5.
 *
 * @mirror is args[0] ({enable, ingress, port selector}), @flags is args[1]
 * (monitor port, or the disable sentinel).  With a selector that names a
 * front-panel GSW port the call follows mt753x_port_mirror_add() and
 * reports -EEXIST on a duplicate entry or a conflicting monitor port;
 * without one it programs the chip-wide monitor target only.  The CPU port
 * (6) is refused with -EINVAL; lan4 is an ordinary front-panel port.
 */
int en7581_gsw_set_mirror(struct switch_mac *mac, u32 mirror, u32 flags)
{
	struct en7581_fp *fp = gsw_fp_for_mac(mac);
	bool ingress = !!(mirror & 2);
	unsigned long lflags;
	u32 sel = (mirror >> 8) & 0xff;
	int monitor, ret = 0;

	if (!fp)
		return -EINVAL;

	monitor = gsw_mirror_monitor(flags);
	if (monitor == -EINVAL) {
		pr_info_ratelimited(EN7581_FP_NAME
				    ": mirror: invalid monitor port (args %08x %08x)\n",
				    mirror, flags);
		return -EINVAL;
	}

	spin_lock_irqsave(&fp->gsw_lock, lflags);
	if (monitor < 0) {
		u32 p;

		/* Disable: drop every direction bit and the chip target. */
		for (p = 0; p < EN7581_GSW_PORTS; p++) {
			gsw_mirror_port_bit(fp, p, true, false);
			gsw_mirror_port_bit(fp, p, false, false);
		}
		gsw_mirror_target_locked(fp, -1);
		fp->mirror_rx = 0;
		fp->mirror_tx = 0;
	} else if (sel == EN7581_GSW_CPU_PORT) {
		pr_info_ratelimited(EN7581_FP_NAME
				    ": mirror: source port %u is the CPU port\n",
				    sel);
		ret = -EINVAL;
	} else if (sel && (EN7581_GSW_USER_PMAP & BIT(sel))) {
		ret = gsw_mirror_add_locked(fp, sel, ingress, monitor);
	} else {
		/*
		 * No usable selector: program the chip-wide target.  Refuse
		 * to move the target while source ports are mirrored, or
		 * the driver-side bitmaps and the silicon would disagree;
		 * that is the same -EEXIST the upstream add path returns.
		 */
		u32 cfc = gsw_rd(fp, MT7531_CFC);

		if ((cfc & MT7531_MIRROR_EN) &&
		    (int)((cfc & MT7531_MIRROR_PORT_MASK) >> 16) != monitor &&
		    (fp->mirror_rx || fp->mirror_tx))
			ret = -EEXIST;
		else
			gsw_mirror_target_locked(fp, monitor);
	}
	spin_unlock_irqrestore(&fp->gsw_lock, lflags);

	return ret;
}

/*
 * en7581_gsw_set_mirror_port - type->set_mirror_port (+0x160): port 0x89F5.
 *
 * The frozen core passes (enable, ingress, mirror_port) from desc[0] and
 * desc[1] (switch_port.c:1893); the source port is the netdev's own port.
 * enable=1 follows mt753x_port_mirror_add(), enable=0 follows
 * mt753x_port_mirror_del().  The CPU port is -EINVAL; every front-panel
 * port, lan4 included, is accepted.
 */
int en7581_gsw_set_mirror_port(struct switch_port *port, u32 enable,
			       u32 ingress, u32 mirror_port)
{
	struct en7581_fp *fp;
	unsigned long lflags;
	u32 id;
	int ret = 0;

	if (!port)
		return -EINVAL;
	fp = gsw_fp_for_mac(port->mac);
	if (!fp)
		return -EINVAL;

	id = port->id;
	if (!gsw_mirror_port_ok(id)) {
		pr_info_ratelimited(EN7581_FP_NAME
				    ": mirror: port %u is the CPU port\n", id);
		return -EINVAL;
	}

	spin_lock_irqsave(&fp->gsw_lock, lflags);
	if (enable) {
		int monitor = gsw_mirror_monitor(mirror_port);

		if (monitor < 0) {
			pr_info_ratelimited(EN7581_FP_NAME
					    ": mirror: invalid monitor port %u\n",
					    mirror_port);
			ret = -EINVAL;
		} else {
			ret = gsw_mirror_add_locked(fp, id, !!ingress, monitor);
		}
	} else {
		gsw_mirror_del_locked(fp, id, !!ingress);
	}
	spin_unlock_irqrestore(&fp->gsw_lock, lflags);

	return ret;
}

/* ------------------------------------------------------- multicast MDB */

/*
 * The frozen core (switch/switch_dev.c: vendor 0x102480 / 0x1009c0 /
 * 0x104c48) owns the MDB hash and passes its entry pointer straight to
 * +0xd8.  The entry layout is the vendor wire format the official backends
 * consume (marvell_amethyst.ko and ath8327.ko read exactly these fields):
 *
 *	+0x00 next, +0x08 pprev, +0x10 key_lo, +0x18 key_hi,
 *	+0x20 vid_type (vid << 16 | proto), +0x24 pad,
 *	+0x28 member-port bitmap (128 bits)
 *
 * switch.h only states that the entries keep the vendor wire layout and
 * does not export the struct, so this file mirrors it locally; the
 * static_asserts pin the fields the frozen core writes.
 *
 * Official slot semantics (REA: marvell_amethyst.ko
 * mv88e6xxx_igmp_notify_group/router/update_mc_flooding at 0x2fc4 / 0x304c /
 * 0x30e0; ath8327.ko ath8327_igmp_notify_group/router/update_mc_flooding at
 * 0x5028 / 0x4f8c / 0x4ebc.  Both register through the same switch_type
 * table as this backend, whose +0xd8/+0xe0/+0xe8 slots those three
 * functions occupy):
 *
 *   mdb_set(mac, port, entry, add, is_new)
 *	add != 0: probe the ATU for the key, OR the member port into the
 *		  port map read back and rewrite the entry as static.
 *	add == 0: probe, clear the member port and rewrite the remaining
 *		  mask, erasing the ATU entry when the mask empties (the
 *		  frozen core frees the entry right after the callback).
 *	port == NULL: the object came from the bridge master (HOST_MDB or a
 *		  bridge replay).  Switchdev semantics for that case are
 *		  host/CPU membership, and the official backends program the
 *		  CPU port for it (ath8327_igmp_notify_group ->
 *		  ath8327_fdb_set with the CPU port; mv88e6xxx_igmp_notify_group
 *		  -> mv88e6xxx_fdb_op with the CPU port).  BIT(cpu) is ORed in
 *		  on add and cleared on delete.
 *	The port map read back from the ATU is authoritative, exactly as in
 *	the upstream mt7530 sequence; the entry's software bitmap is only
 *	the frozen core's own bookkeeping.
 *
 *   mdb_update(mac, port, flags)
 *	MROUTER state.  The frozen core has already updated
 *	mdb->port_bitmap (and, for the mac-wide update, mdb->mc_disabled).
 *	The official backends keep no separate router table; the router
 *	membership only changes the multicast flood programming, so the
 *	chip action is the flood rebuild below.
 *
 *   update_mc_flooding(mac)
 *	Rebuild the unknown-multicast flood port map, following the
 *	official algorithm: with no active querier every port's configured
 *	multicast-flood option decides (port->opts bit 3, the BR_MCAST_FLOOD
 *	value the frozen core programs through set_opts); with a querier
 *	present only the router ports recorded in mdb->port_bitmap are
 *	flooded.  The CPU port is always included so unresolved multicast
 *	can still reach the bridge.  (Decoded from ath8327.ko 0x4ebc and
 *	marvell_amethyst.ko 0x30e0: the no-querier test is
 *	active_ipv4 == 0 && active_ipv6 == 0, and the two candidate bits are
 *	the port option word bits 2/3, i.e. the per-port unicast/multicast
 *	flood flags, with the router bitmap replacing the multicast bit when
 *	a querier exists.)
 *
 * mdb_set mirrors the upstream mt7530_port_mdb_add()/mt7530_port_mdb_del()
 * sequence (mt7530.c:1825/1852) exactly: stage the key with port_mask 0 and
 * aging 0 as STATIC_EMP (a staging write, no command), FDB_READ it back,
 * then stage the new map with aging -1 and commit with FDB_WRITE as
 * STATIC_ENT, or as STATIC_EMP when the map empties.  It reuses
 * gsw_fdb_write() (which stamps ATA2_IVL/FID_BRIDGED like
 * mt7530_fdb_write) and gsw_fdb_cmd() under the existing fp->gsw_lock.
 *
 * R-10: every register this section touches is inside the ARL/ATU block
 * 0x0000-0x0fff (ATA1 0x74, ATA2 0x78, ATWD 0x7c, ATC 0x80, ATRD 0x8c) or
 * the documented MFC 0x10; the range assert below is unconditional.
 */

#define EN7581_GSW_ARL_START		0x0000
#define EN7581_GSW_ARL_END		0x0fff

static_assert(MT7530_ATA1 >= EN7581_GSW_ARL_START &&
	      MT7530_ATRD <= EN7581_GSW_ARL_END);
static_assert(MT753X_MFC >= EN7581_GSW_ARL_START &&
	      MT753X_MFC <= EN7581_GSW_ARL_END);

/* Runtime half of the R-10 range gate: no register outside the ARL block
 * may ever reach the MDB register helpers. */
static inline void gsw_mdb_assert_reg(u32 off)
{
	WARN_ON_ONCE(off > EN7581_GSW_ARL_END);
}

/* Mirror of the frozen switch_dev.c struct switch_mdb_entry. */
struct en7581_gsw_mdb_entry {
	void		*next;		/* +0x00 */
	void		**pprev;	/* +0x08 */
	u64		key_lo;		/* +0x10 */
	u64		key_hi;		/* +0x18 */
	u32		vid_type;	/* +0x20 vid << 16 | proto */
	u32		pad_24;		/* +0x24 */
	unsigned long	ports[2];	/* +0x28 128-bit member map */
};
static_assert(offsetof(struct en7581_gsw_mdb_entry, vid_type) == 0x20);
static_assert(offsetof(struct en7581_gsw_mdb_entry, ports) == 0x28);
static_assert(sizeof(struct en7581_gsw_mdb_entry) == 0x38);

/* Read-only overlay of the leading fields of the frozen struct switch_mdb
 * (switch_dev.c).  The frozen core owns the allocation; +0x68/+0x6c are the
 * active querier flags, +0x70 the MC-disabled byte, +0x78 the MROUTER port
 * bitmap. */
struct en7581_gsw_mdb_view {
	void		*mac;		/* +0x00 */
	u8		pad_08[0x58];	/* +0x08 delayed_work and scalars */
	u32		pending_ipv4;	/* +0x60 */
	u32		pending_ipv6;	/* +0x64 */
	u32		active_ipv4;	/* +0x68 */
	u32		active_ipv6;	/* +0x6c */
	u32		mc_disabled;	/* +0x70 */
	u32		pad_74;
	unsigned long	port_bitmap[2];	/* +0x78 MROUTER bitmap */
};
static_assert(offsetof(struct en7581_gsw_mdb_view, pending_ipv4) == 0x60);
static_assert(offsetof(struct en7581_gsw_mdb_view, active_ipv4) == 0x68);
static_assert(offsetof(struct en7581_gsw_mdb_view, mc_disabled) == 0x70);
static_assert(offsetof(struct en7581_gsw_mdb_view, port_bitmap) == 0x78);

/*
 * gsw_mdb_key - extract {vid, MAC} from a frozen MDB entry.  The frozen core
 * stores key_lo as the first 8 bytes of the 6-byte address (zero padded) and
 * vid_type high half as the vid (low half is the vendor key type, 0 = MAC).
 */
static void gsw_mdb_key(const struct en7581_gsw_mdb_entry *entry,
			u16 *vid, u8 mac[ETH_ALEN])
{
	memcpy(mac, &entry->key_lo, ETH_ALEN);
	*vid = (u16)(entry->vid_type >> 16);
}

/*
 * gsw_mdb_atu_probe - upstream mt7530_port_mdb_add()/del() probe half:
 * stage the key with port_mask 0 / aging 0 / STATIC_EMP (a staging write
 * only, no ATC command), then issue FDB_READ.  On a read hit the ATU result
 * registers hold the current entry.  Caller holds fp->gsw_lock.
 * Returns 0 on hit (-ENOENT on miss).
 */
static int gsw_mdb_atu_probe(struct en7581_fp *fp, u16 vid, const u8 *mac,
			     struct en7581_gsw_fdb *out)
{
	gsw_mdb_assert_reg(MT7530_ATA1);
	gsw_mdb_assert_reg(MT7530_ATWD);
	gsw_mdb_assert_reg(MT7530_ATC);
	gsw_mdb_assert_reg(MT7530_ATRD);

	gsw_fdb_write(fp, vid, 0, mac, 0, STATIC_EMP);
	memset(out, 0, sizeof(*out));
	if (gsw_fdb_cmd(fp, EN7581_GSW_FDB_READ, NULL))
		return -ENOENT;
	gsw_fdb_read(fp, out);
	return 0;
}

/*
 * gsw_mdb_atu_commit - upstream tail: stage the entry with aging -1 and
 * commit it with FDB_WRITE.  @type is STATIC_ENT or STATIC_EMP (erase when
 * the member map is empty).  Caller holds fp->gsw_lock.  Returns 0 or
 * -ETIMEDOUT.
 */
static int gsw_mdb_atu_commit(struct en7581_fp *fp, u16 vid, u8 port_mask,
			      const u8 *mac, u8 type)
{
	gsw_mdb_assert_reg(MT7530_ATA1);
	gsw_mdb_assert_reg(MT7530_ATWD);
	gsw_mdb_assert_reg(MT7530_ATC);
	gsw_mdb_assert_reg(MT7530_ATRD);

	gsw_fdb_write(fp, vid, port_mask, mac, -1, type);
	return gsw_fdb_cmd(fp, EN7581_GSW_FDB_WRITE, NULL);
}

/*
 * en7581_gsw_mdb_set - type->mdb_set (+0xd8).
 *
 * Frozen contract (switch_dev.c switch_port_mdb_update): called with the
 * entry after the core has already ORed/cleared @port in entry->ports.
 * @add is 1 for add, 0 for delete; @is_new is the core's "key just created"
 * / "last member gone" flag and carries no extra chip action.
 *
 * @port == NULL means a bridge-master object: the official backends program
 * the CPU port for it, so BIT(EN7581_GSW_CPU_PORT) becomes the member bit.
 */
int en7581_gsw_mdb_set(struct switch_mac *mac, struct switch_port *port,
		       void *entry_arg, int add, int is_new)
{
	struct en7581_fp *fp = gsw_fp_for_mac(mac);
	struct en7581_gsw_mdb_entry *entry = entry_arg;
	struct en7581_gsw_fdb cur;
	unsigned long flags;
	u8 mac_addr[ETH_ALEN];
	u16 vid;
	u8 bit, mask;
	int ret;

	(void)is_new;

	if (!fp || !entry)
		return -EINVAL;

	gsw_mdb_key(entry, &vid, mac_addr);

	/* Member bit: the calling port, or the CPU port for a host object. */
	if (port)
		bit = BIT(port->id & 0x7);
	else
		bit = BIT(EN7581_GSW_CPU_PORT);

	spin_lock_irqsave(&fp->gsw_lock, flags);

	/* Probe: read the current member map straight from the ATU. */
	mask = 0;
	if (!gsw_mdb_atu_probe(fp, vid, mac_addr, &cur))
		mask = cur.port_mask;

	if (add)
		mask |= bit;
	else
		mask &= ~bit;

	/* Commit: static entry while any member remains, erase when empty. */
	ret = gsw_mdb_atu_commit(fp, vid, mask, mac_addr,
				 mask ? STATIC_ENT : STATIC_EMP);
	spin_unlock_irqrestore(&fp->gsw_lock, flags);

	return ret;
}

/*
 * en7581_gsw_mdb_update - type->mdb_update (+0xe0).  MROUTER state.
 *
 * The frozen core updates mdb->port_bitmap and (for the mac-wide update)
 * mdb->mc_disabled before calling here.  No ATU entry changes; the router
 * membership only affects the multicast flood programming, so refresh that.
 * (The core calls update_mc_flooding again right after a mac-wide update;
 * the recompute is idempotent.)
 */
void en7581_gsw_mdb_update(struct switch_mac *mac, struct switch_port *port,
			   u8 flags)
{
	(void)port;
	(void)flags;

	if (mac)
		en7581_gsw_update_mc_flooding(mac);
}

/*
 * en7581_gsw_update_mc_flooding - type->update_mc_flooding (+0xe8).
 *
 * Official algorithm (ath8327.ko 0x4ebc / marvell_amethyst.ko 0x30e0):
 *
 *   no_querier = mdb->active_ipv4 == 0 && mdb->active_ipv6 == 0
 *   for each front-panel port:
 *	no_querier ? port->opts bit 3 (configured multicast flood)
 *		   : BIT(port->id) & mdb->port_bitmap[0] (router port)
 *
 * and the resulting set becomes the unknown-multicast force-forward bitmap.
 * The CPU port is always included so unresolved multicast still reaches the
 * bridge.  MFC's BC_FFP/UNU_FFP are left alone; the frozen core's set_opts
 * path owns those.
 *
 * Marked gap (documented in wp12c4_mdb_impl.md): the official driver folds
 * the per-port result back into its own option word and persists it across
 * calls.  Here port->opts belongs to the frozen core's BR_MCAST_FLOOD path,
 * so this backend only reprograms MFC.UNM_FFP; a later 0x89FE sub-8 set_opts
 * for one port re-asserts that port's configured value until the next
 * router-state change recomputes the mask.  No MFC register address is
 * guessed: MT753X_MFC (0x10) and UNM_FFP are from the in-tree driver.
 */
void en7581_gsw_update_mc_flooding(struct switch_mac *mac)
{
	struct en7581_fp *fp = gsw_fp_for_mac(mac);
	struct en7581_gsw_mdb_view *mdb;
	unsigned long flags;
	bool no_querier;
	u32 mask;
	u32 i;

	if (!fp || !mac)
		return;

	mdb = mac->mdb;
	no_querier = !mdb || (!mdb->active_ipv4 && !mdb->active_ipv6);

	mask = BIT(EN7581_GSW_CPU_PORT);
	for (i = 0; i < mac->port_count && i < 128; i++) {
		struct switch_port *port = mac->ports[i];
		u8 id;

		if (!port || gsw_port_is_cpu(port))
			continue;
		id = port->id & 0x7;
		if (id == EN7581_GSW_CPU_PORT)
			continue;

		if (no_querier) {
			if (port->opts & BIT(3))
				mask |= BIT(id);
		} else if (mdb->port_bitmap[0] & BIT(port->id)) {
			mask |= BIT(id);
		}
	}

	spin_lock_irqsave(&fp->gsw_lock, flags);
	gsw_mdb_assert_reg(MT753X_MFC);
	gsw_rmw(fp, MT753X_MFC, UNM_FFP_MASK, UNM_FFP(mask));
	spin_unlock_irqrestore(&fp->gsw_lock, flags);
}

/* ------------------------------------------------- ATU full-table dump */
/*
 * [C5] FDB full-table dump.
 *
 * Slot/ioctl determination (full evidence in wp12c5_fdb_dump_impl.md):
 *   +0x180 dump  <- master ioctl 0x89FB (frozen switch_port.c:2193-2196)
 *   +0x188 dump2 <- master ioctl 0x89FC (frozen switch_port.c:2197-2200)
 *
 * The official net issues 0x89FC only: net FUN_0006dd08 (disassembly at
 * 0x6dd2c, "movw r2,#35324 @ 0x89fc") is armed by the timer installed in
 * net FUN_0006f084 (addTimer(..., 10, ...)), i.e. every 10 ticks while a
 * switch object exists.  Its buffer is the 12 bytes at object+0x58 of a
 * 0x6ac-byte heap object (net 0x614e4 malloc), and net discards the ioctl
 * return value and never reads that field back.
 *
 * 0x89FB is issued only by net FUN_0006dd50, which is unreachable in this
 * binary: no BL targets it, no literal word points at it, and the only
 * .rodata word that references it (0x1a8b7c) sits in a vtable whose base
 * (0x1a8b60) has no reference anywhere in the file.  On the kernel side
 * no vendor backend fills either slot for the MT7531AE/mt7530 family:
 * switch.ko's compiled-in {id 0x33, variant 0x27} config is data only
 * (register_switch_type is exported but never called), and the six
 * alder/hk/ath/marvell/prestera instances all leave +0x180/+0x188 NULL
 * (verified in .rela.data).  There is therefore no official wire format
 * to reproduce, and a 2048-entry table could not fit net's 12-byte
 * buffer in any case.
 *
 * Implementation contract: both slots refresh a module-owned snapshot and
 * return the number of valid entries; the caller buffer is never written.
 * The snapshot is readable through the existing debugfs ATU file and,
 * with a defined layout, through en7581_gsw_dump_snapshot_get().
 *
 * Walk algorithm (MT7531 RM 2.4.1; upstream mt7530_port_fdb_dump):
 *   ATC.AC_CMD=4 (START) with AC_MAT=0 walks the whole MAC table from
 *   index 0; each completed command leaves SRCH_HIT (bit13) set when the
 *   cursor is on a valid entry (TSRA1/TSRA2/ATRD then hold its fields)
 *   and SRCH_END (bit14) set when the cursor passed the last index.  ATC
 *   command 5 (NEXT) advances.  The loop is bounded by the hardware table
 *   size (EN7581_GSW_NUM_FDB_RECORDS = 2048, MT7531's MTU) plus a small
 *   margin, and returns -ETIMEDOUT if SRCH_END never arrives, so a wedged
 *   command engine can never spin inside gsw_lock.
 *
 * Cost model: a full walk issues one ATC command per scanned index (up to
 * 2048), each with an atomic 20 us poll.  net re-issues 0x89FC every 10
 * ticks, so dump2() rate-limits the refresh to once per second and
 * returns the cached count in between; dump() (0x89FB, not on any timer)
 * always refreshes.  The trade-off is a stale-by-up-to-1 s count on the
 * polled path for a bounded worst-case lock hold on the board.
 */

static struct {
	struct en7581_gsw_dump_hdr	hdr;
	struct en7581_gsw_dump_entry	entry[EN7581_GSW_DUMP_MAX];
} gsw_dump_snapshot;
static DEFINE_SPINLOCK(gsw_dump_lock);
static unsigned long gsw_dump_stamp;

/* Hard ceiling on ATC commands per walk (RM 2.4.1 table size + margin). */
#define EN7581_GSW_DUMP_ITER_MAX	(EN7581_GSW_NUM_FDB_RECORDS + 8)

/* dump2() refresh period; net calls it every 10 ticks. */
#define EN7581_GSW_DUMP_MIN_INTERVAL	HZ

static void gsw_dump_assert_reg(u32 off)
{
	WARN_ON_ONCE(off < EN7581_GSW_ARL_START ||
		     off > EN7581_GSW_ARL_END);
}

static void gsw_dump_fill(struct en7581_gsw_dump_entry *e,
			  const struct en7581_gsw_fdb *fdb, u32 idx)
{
	memset(e, 0, sizeof(*e));
	memcpy(e->mac, fdb->mac, ETH_ALEN);
	e->port_mask = fdb->port_mask;
	e->aging = fdb->aging;
	e->vid = fdb->vid;
	e->flags = EN7581_GSW_DUMP_F_VALID |
		   (fdb->noarp ? EN7581_GSW_DUMP_F_STATIC : 0);
	e->index = idx;
}

/*
 * gsw_dump_walk - read the whole ATU into @dst (capacity @cap entries).
 * Caller holds fp->gsw_lock.  Returns 0 when the walk completed, with
 * *@n entries written (<= cap), *@total valid entries seen and *@trunc
 * set when total > cap; -ETIMEDOUT when SRCH_END never arrived or a NEXT
 * command failed.
 */
static int gsw_dump_walk(struct en7581_fp *fp, struct en7581_gsw_dump_entry *dst,
			 u32 cap, u32 *n, u32 *total, bool *trunc)
{
	u32 idx = 0, rsp = 0;
	int i, ret;

	*n = 0;
	*total = 0;
	*trunc = false;

	gsw_dump_assert_reg(MT7530_ATC);
	gsw_dump_assert_reg(MT7530_TSRA1);
	gsw_dump_assert_reg(MT7530_ATRD);

	ret = gsw_fdb_cmd(fp, EN7581_GSW_FDB_START, &rsp);
	if (ret)
		return ret;

	for (i = 0; i < EN7581_GSW_DUMP_ITER_MAX; i++) {
		if (rsp & ATC_SRCH_HIT) {
			struct en7581_gsw_fdb fdb;

			gsw_fdb_read(fp, &fdb);
			if (*total < cap)
				gsw_dump_fill(&dst[*total], &fdb, idx);
			(*total)++;
		}
		if (rsp & ATC_SRCH_END)
			goto done;
		if (gsw_fdb_cmd(fp, EN7581_GSW_FDB_NEXT, &rsp))
			return -ETIMEDOUT;
		idx++;
	}

	/* SRCH_END never arrived within the table size + margin. */
	return -ETIMEDOUT;

done:
	*n = min(*total, cap);
	*trunc = *total > cap;
	return 0;
}

/*
 * gsw_dump_refresh_locked - body shared by both slots and the accessor.
 * @force: ignore the rate limit (dump()/debugfs path).
 * Returns the entry count, or a negative errno.
 */
static int gsw_dump_refresh_locked(struct switch_mac *mac, bool force)
{
	struct en7581_fp *fp = gsw_fp_for_mac(mac);
	struct en7581_gsw_dump_entry *tmp;
	unsigned long flags;
	u32 n = 0, total = 0, seq;
	bool trunc = false;
	int ret;

	if (!fp)
		return -ENODEV;
	if (!force && time_before(jiffies, gsw_dump_stamp +
				  EN7581_GSW_DUMP_MIN_INTERVAL))
		return (int)READ_ONCE(gsw_dump_snapshot.hdr.count);

	tmp = kcalloc(EN7581_GSW_DUMP_MAX, sizeof(*tmp), GFP_KERNEL);
	if (!tmp)
		return -ENOMEM;

	spin_lock_irqsave(&fp->gsw_lock, flags);
	ret = gsw_dump_walk(fp, tmp, EN7581_GSW_DUMP_MAX, &n, &total, &trunc);
	spin_unlock_irqrestore(&fp->gsw_lock, flags);

	spin_lock_irqsave(&gsw_dump_lock, flags);
	seq = gsw_dump_snapshot.hdr.seq;
	memset(&gsw_dump_snapshot, 0, sizeof(gsw_dump_snapshot));
	gsw_dump_snapshot.hdr.magic = EN7581_GSW_DUMP_MAGIC;
	gsw_dump_snapshot.hdr.entry_size = sizeof(struct en7581_gsw_dump_entry);
	gsw_dump_snapshot.hdr.capacity = EN7581_GSW_DUMP_MAX;
	gsw_dump_snapshot.hdr.count = n;
	gsw_dump_snapshot.hdr.seq = seq + 1;
	gsw_dump_snapshot.hdr.status = ret;
	gsw_dump_snapshot.hdr.truncated = trunc ? 1 : 0;
	gsw_dump_snapshot.hdr.table_size = EN7581_GSW_NUM_FDB_RECORDS;
	if (!ret && n)
		memcpy(gsw_dump_snapshot.entry, tmp, n * sizeof(*tmp));
	spin_unlock_irqrestore(&gsw_dump_lock, flags);

	if (!ret)
		gsw_dump_stamp = jiffies;

	kfree(tmp);
	return ret ? ret : (int)n;
}

/*
 * en7581_gsw_dump_refresh - force a walk and republish the snapshot.
 * Used by the debugfs ATU file and the QEMU gate.  Returns the entry
 * count or -errno.
 */
int en7581_gsw_dump_refresh(struct switch_mac *mac)
{
	return gsw_dump_refresh_locked(mac, true);
}

/*
 * en7581_gsw_dump_snapshot_get - copy the current snapshot out.
 * Returns the entry count (<= @cap), or -errno.  Safe from any context.
 */
int en7581_gsw_dump_snapshot_get(struct en7581_gsw_dump_hdr *hdr,
				 struct en7581_gsw_dump_entry *out, u32 cap)
{
	unsigned long flags;
	u32 n;

	if (!hdr || !out)
		return -EINVAL;

	spin_lock_irqsave(&gsw_dump_lock, flags);
	*hdr = gsw_dump_snapshot.hdr;
	n = min(hdr->count, cap);
	if (n)
		memcpy(out, gsw_dump_snapshot.entry,
		       n * sizeof(struct en7581_gsw_dump_entry));
	spin_unlock_irqrestore(&gsw_dump_lock, flags);

	return (int)n;
}

/*
 * en7581_gsw_dump - type->dump (+0x180, ioctl 0x89FB).
 *
 * Refreshes the snapshot and returns the entry count.  @ubuf is accepted
 * for the frozen signature but deliberately not written: net's buffer is
 * 12 bytes (see the block comment) and the vendor left the slot NULL, so
 * no layout is agreed.
 */
int en7581_gsw_dump(struct switch_mac *mac, void __user *ubuf)
{
	(void)ubuf;
	return gsw_dump_refresh_locked(mac, true);
}

/*
 * en7581_gsw_dump2 - type->dump2 (+0x188, ioctl 0x89FC).
 *
 * net issues this every 10 ticks and ignores the result, so the refresh
 * is rate-limited to once per second; in between the cached count is
 * returned.  A negative value therefore never reaches net's timer path
 * more than once per second.
 */
int en7581_gsw_dump2(struct switch_mac *mac, void __user *ubuf)
{
	(void)ubuf;
	return gsw_dump_refresh_locked(mac, false);
}

int en7581_gsw_set_l2mtu(struct switch_mac *mac, u32 l2mtu)
{
	struct en7581_fp *fp = gsw_fp_for_mac(mac);
	unsigned long lflags;
	u32 length, val;

	if (!fp)
		return -ENODEV;
	if (l2mtu > EN7581_L2MTU_MAX)
		return -EINVAL;

	/* The switch frame limit includes the Ethernet header, the MTK tag
	 * the QDMA descriptor stands for, and the FCS (ffsw _change_mtu). */
	length = l2mtu + ETH_HLEN + EN7581_MTK_HDR_LEN + ETH_FCS_LEN;

	spin_lock_irqsave(&fp->gsw_lock, lflags);
	val = gsw_rd(fp, MT7530_GMACCR);
	val &= ~MAX_RX_PKT_LEN_MASK;
	if (length <= 1522) {
		val |= MAX_RX_PKT_LEN_1522;
	} else if (length <= 1536) {
		val |= MAX_RX_PKT_LEN_1536;
	} else if (length <= 1552) {
		val |= MAX_RX_PKT_LEN_1552;
	} else {
		val &= ~MAX_RX_JUMBO_MASK;
		val |= MAX_RX_JUMBO(DIV_ROUND_UP(length, 1024));
		val |= MAX_RX_PKT_LEN_JUMBO;
	}
	gsw_wr(fp, MT7530_GMACCR, val);
	spin_unlock_irqrestore(&fp->gsw_lock, lflags);

	en7581_gdm_set_frame_size(fp, 1, length);
	en7581_gdm_set_frame_size(fp, 4, length);

	return 0;
}

/*
 * Port egress rate limiter (type->set_bandwidth, ops +0x48).
 *
 * The frozen core calls this from three places with (port, tx, rx):
 *   - switch_port_open()          (switch_port.c:1118, applies both)
 *   - 0x89F3 (rx ioctl)           (switch_port.c:1901, tx=stored, rx=sub)
 *   - 0x89F2 (tx ioctl)           (switch_port.c:1906, tx=sub, rx=stored)
 * The frozen core stores the raw u32 ioctl word into port->tx_bandwidth
 * (0x718) for 0x89F2 or port->rx_bandwidth (0x71c) for 0x89F3 and hands
 * both back verbatim.
 *
 * ERLCR is an *egress* shaper.  Only the tx word is meaningful here; the
 * rx word is accepted for ABI parity but never touches hardware (there is
 * no ingress-rate register in the Scheduler block for this family).
 *
 * Units (R-01, official-binary authority):
 *   The live Mediatek port class for this board is `variant 0x27 ->
 *   MediatekSwitchOps` (net FUN_000927ec / FUN_00067f7c).  Its per-port
 *   apply slot 3 is net 0x8e80c -> FUN_0008e740, whose disassembly at
 *   0x8e760..0x8e7f0 is:
 *
 *       if (port->flag98) r6 = FUN_001866b4(port->tx_lo, port->tx_hi,
 *                                            1000, 0);   // tx / 1000
 *       if (port->flag99) r4 = FUN_001866b4(port->rx_lo, port->rx_hi,
 *                                            1000, 0);   // rx / 1000
 *       ioctl(0x89F3, r6);   // tx
 *       ioctl(0x89F2, r4);   // rx
 *
 *   FUN_001866b4 is a 64-bit divide by 1000, so the 0x89F2/0x89F3 payload
 *   is the configured rate in *kilobits per second* (rate_bps / 1000),
 *   0 meaning "not configured".
 *
 *   (Do NOT confuse this with the ICPlus/Amth port class, whose apply slot
 *   net 0x8e614 sends the 4-bit code from FUN_0008d618 -- 0/4/5/6/7 -- not
 *   a rate.  That class is not selected on variant 0x27.)
 *
 *   Cross-check: the official 6.x switch.ko backend ABI also treats these
 *   words as rates, not codes.  ath8327_set_bandwidth() divides its tx/rx
 *   arguments by 32 or 80 to reach register units; amethyst_set_bandwidth()
 *   reads its rx word as {rate<<16 | rate}.  None of them reads a bucket
 *   code.  The upstream DSA reference mt753x_tc_setup_qdisc_tbf() converts
 *   a byte rate to kbps the same way (rate_bytes_ps / 1000 * 8).
 *
 * Hardware encoding (MT7531 Reference Manual section 3, upstream
 * mt753x_tc_setup_qdisc_tbf mt7530.c:3298), applied to the tx word:
 *   rate_bps  = tx_kbps * 1000                  (net's word * 1000)
 *   rate_kbps = (rate_bps / 1000) << 3          (the reference's *8)
 *   tick      = rate_kbps > 10000 ? 2 : 7       (1/32 ms vs 1 ms)
 *   ERLCR = CIR(rate_kbps >> 5) | EN(!!rate_kbps) | EXP(tick) |
 *           TBF_MODE | MANT(0xf)
 * tx_kbps == 0 disables the shaper (EN=0), matching TC_TBF_DESTROY.
 *
 * A caller that hands over a raw bit/s rate instead of the net kbps word
 * (e.g. a direct SIOCDEVPRIVATE test) is still handled: any value above
 * the plausible kbps ceiling (1,000,000 kbps == 1 Tbps) is treated as
 * bit/s and divided by 1000 first.  This cannot collide with a real net
 * payload, which is always a kbps figure.
 */
#define EN7581_GSW_BW_MAX_KBPS		1000000ULL	/* 1 Tbps sanity cap */

/*
 * en7581_gsw_bw_program - encode the egress rate into the port ERLCR.
 *
 * Caller holds gsw_lock.  Returns 0 or a negative errno.
 */
static int en7581_gsw_bw_program(struct en7581_fp *fp, u8 port, u32 rate_word)
{
	u32 reg = MT753X_ERLCR_P(port);
	u64 kbps, rate;
	u32 tick, val;

	/*
	 * Explicit Scheduler-aperture guard: do not rely on gsw_valid_off()
	 * (that helper is scoped to the 0x89F8/0x89F9 register window and
	 * does not know the scheduler block).  Refuse anything outside
	 * 0x1000-0x16ff so a bogus port id can never program PMCR/VTU.
	 */
	if (reg < EN7581_GSW_SCHED_START || reg > EN7581_GSW_SCHED_END ||
	    (reg & 3))
		return -ERANGE;

	if (rate_word == 0) {
		/* Disable: keep GERLCR consistent, clear the port shaper. */
		gsw_rmw(fp, MT753X_GERLCR, EGR_BC_MASK, EGR_BC_CRC_IPG_PREAMBLE);
		gsw_wr(fp, reg, 0);
		return 0;
	}

	kbps = rate_word;
	if (kbps > EN7581_GSW_BW_MAX_KBPS) {
		/* Non-official caller: reinterpret as bit/s. */
		kbps = div_u64(kbps, 1000);
	}

	/* Upstream reference conversion (kbps -> CIR units, *8). */
	rate = (kbps << 3);
	tick = rate > 10000 ? 2 : 7;

	val = FIELD_PREP(ERLCR_CIR_MASK, (u32)(rate >> 5)) |
	      FIELD_PREP(ERLCR_EN_MASK, !!rate) |
	      FIELD_PREP(ERLCR_EXP_MASK, tick) |
	      ERLCR_TBF_MODE_MASK |
	      FIELD_PREP(ERLCR_MANT_MASK, 0xf);

	gsw_rmw(fp, MT753X_GERLCR, EGR_BC_MASK, EGR_BC_CRC_IPG_PREAMBLE);
	gsw_wr(fp, reg, val);

	dev_dbg(fp->dev,
		"gsw bw port %u tx %u kbps -> ERLCR[0x%x]=0x%08x\n",
		port, rate_word, reg, val);
	return 0;
}

int en7581_gsw_set_bandwidth(struct switch_port *port, u32 tx, u32 rx)
{
	struct en7581_fp *fp = gsw_fp_for_mac(port->mac);
	unsigned long flags;
	int ret;
	u8 id;

	if (!fp)
		return -ENODEV;
	/*
	 * Hidden CPU port has no front-panel egress shaper; refuse rather
	 * than silently program an ERLCR that belongs to a user port.
	 */
	if (gsw_port_is_cpu(port))
		return -EOPNOTSUPP;

	/*
	 * `rx` carries the frozen core's second word but ERLCR is egress
	 * only; the chip has no ingress-rate register in this block, so the
	 * value is deliberately ignored (documented in the file header and
	 * the implementation note).
	 */
	(void)rx;

	id = port->id & 0x7;
	spin_lock_irqsave(&fp->gsw_lock, flags);
	ret = en7581_gsw_bw_program(fp, id, tx);
	spin_unlock_irqrestore(&fp->gsw_lock, flags);

	return ret;
}

int en7581_gsw_reg_read(struct switch_mac *mac, u32 reg)
{
	struct en7581_fp *fp = gsw_fp_for_mac(mac);
	unsigned long flags;
	u32 val;

	if (!gsw_valid_off(fp, reg))
		return -EINVAL;

	spin_lock_irqsave(&fp->gsw_lock, flags);
	val = gsw_rd(fp, reg);
	spin_unlock_irqrestore(&fp->gsw_lock, flags);

	return (int)val;
}

int en7581_gsw_reg_write(struct switch_mac *mac, u32 reg, u32 val)
{
	struct en7581_fp *fp = gsw_fp_for_mac(mac);
	unsigned long flags;

	if (!gsw_valid_off(fp, reg))
		return -EINVAL;

	/*
	 * wp12p4: write-only QoS guard.  The same offsets are valid reads
	 * (C3 MIB publishes 0x4030), so this cannot live in
	 * gsw_valid_off(); refusing the write here leaves reads intact.
	 */
	if (block_qos_win && gsw_qos_win_write(reg)) {
		pr_info_ratelimited(EN7581_FP_NAME
				    ": QoS write-only window reg 0x%x rejected (read-only on EN7581)\n",
				    reg);
		return -EINVAL;
	}

	spin_lock_irqsave(&fp->gsw_lock, flags);
	gsw_wr(fp, reg, val);
	spin_unlock_irqrestore(&fp->gsw_lock, flags);

	return 0;
}

int en7581_gsw_rx(struct switch_mac *mac, struct sk_buff *skb)
{
	(void)mac;
	return ((u8 *)skb->cb)[0];
}

int en7581_gsw_rx_fast(struct switch_mac *mac, struct fp_buf *fpb)
{
	u8 port;

	(void)mac;

	port = *(u8 *)fp_buf_addr(fpb);
	fpb_pull(fpb, 1);
	return port & 0x7;
}

/* -------------------------------------------------------- statistics */

/*
 * MIB item table: {stat name index, register offset, 64-bit wide}.  The
 * value is stored at block->value[idx] and bit idx of block->flags marks it
 * valid (switch_stat_block_names()).  Indices 44 (rx packet) and 52 (tx
 * packet) are sums handled separately; index 29 (tx byte) is filled but
 * deliberately left invalid because the frozen switch_port_get_stats64()
 * treats flags bit 29 as the tx_dropped indicator and would publish bytes
 * as drops.
 *
 * C3 (wp12ac): the MT7531-family MIB block has 41 named per-port counters
 * (RM chapter 6, MTK mt753x_swconfig.c mt753x_mibs[], DSA mt7530.h).  All
 * 41 offsets are defined in en7581_gsw_regs.h.  Every counter is mapped to
 * the frozen 124-name table by name where an exact name exists, otherwise
 * to the closest semantic slot; the assignments below are the contract:
 *
 *   0..57   the original WP4 mapping, unchanged (indices stable)
 *   45      RX_CTRL_DROP 0xb0   "rx control"       (RM: RX CTRL Drop)
 *   47      RX_FILTERING 0x64   "rx length err"    (RM: ARL security /
 *                                                    length / control /
 *                                                    port-map filtering)
 *   91      RX_ARL_DROP  0xb8   "policy drop packet" (storm control,
 *                                                    trTCM, ACL rate limit)
 *   92      RX_INGRESS_DROP 0xb4 "custom drop packet" (ingress rate limiter)
 *   95      RX_UNICAST   0x68   "rx unicast"       (exact)
 *   96      TX_UNICAST   0x08   "tx unicast"       (exact)
 *
 * ROC (0xa8) is the 64-bit RX octet counter and is filled into index 16
 * ("rx byte") by the tail of gsw_stats_refresh_port(); TOC (0x48) spans
 * 0x48/0x4c and is filled into index 29 without a validity bit (see the
 * tx_dropped caveat above).  Both wide reads use gsw_mib_read(...,
 * wide=true), which is the same two-word sequence upstream DSA
 * mt7530_read_port_stats(size=2) performs.
 */
struct en7581_gsw_mib_item {
	u8	idx;
	u16	off;
	bool	wide;
};

static const struct en7581_gsw_mib_item gsw_mib_items[] = {
	{ 0,  MT7530_PORT_MIB_RX_BROADCAST,		false },
	{ 1,  MT7530_PORT_MIB_RX_PAUSE,		false },
	{ 2,  MT7530_PORT_MIB_RX_MULTICAST,		false },
	{ 3,  MT7530_PORT_MIB_RX_CRC_ERR,		false },
	{ 4,  MT7530_PORT_MIB_RX_ALIGN_ERR,		false },
	{ 5,  MT7530_PORT_MIB_RX_UNDER_SIZE_ERR,	false },
	{ 6,  MT7530_PORT_MIB_RX_FRAG_ERR,		false },
	{ 7,  MT7530_PORT_MIB_RX_PKT_SZ_64,		false },
	{ 8,  MT7530_PORT_MIB_RX_PKT_SZ_65_TO_127,	false },
	{ 9,  MT7530_PORT_MIB_RX_PKT_SZ_128_TO_255,	false },
	{ 10, MT7530_PORT_MIB_RX_PKT_SZ_256_TO_511,	false },
	{ 11, MT7530_PORT_MIB_RX_PKT_SZ_512_TO_1023,	false },
	{ 12, MT7530_PORT_MIB_RX_PKT_SZ_1024_TO_MAX,	false },
	{ 14, MT7530_PORT_MIB_RX_OVER_SZ_ERR,		false },
	{ 17, MT7530_PORT_MIB_TX_BROADCAST,		false },
	{ 18, MT7530_PORT_MIB_TX_PAUSE,		false },
	{ 19, MT7530_PORT_MIB_TX_MULTICAST,		false },
	{ 21, MT7530_PORT_MIB_TX_PKT_SZ_64,		false },
	{ 22, MT7530_PORT_MIB_TX_PKT_SZ_65_TO_127,	false },
	{ 23, MT7530_PORT_MIB_TX_PKT_SZ_128_TO_255,	false },
	{ 24, MT7530_PORT_MIB_TX_PKT_SZ_256_TO_511,	false },
	{ 25, MT7530_PORT_MIB_TX_PKT_SZ_512_TO_1023,	false },
	{ 26, MT7530_PORT_MIB_TX_PKT_SZ_1024_TO_MAX,	false },
	{ 30, MT7530_PORT_MIB_TX_COLLISION,		false },
	{ 31, MT7530_PORT_MIB_TX_EXCESSIVE_COLLISION,	false },
	{ 32, MT7530_PORT_MIB_TX_MULTIPLE_COLLISION,	false },
	{ 33, MT7530_PORT_MIB_TX_SINGLE_COLLISION,	false },
	{ 35, MT7530_PORT_MIB_TX_DEFERRED,		false },
	{ 36, MT7530_PORT_MIB_TX_LATE_COLLISION,	false },
	{ 50, MT7530_PORT_MIB_RX_JABBER_ERR,		false },
	{ 51, MT7530_PORT_MIB_RX_DROP,			false },
	{ 55, MT7530_PORT_MIB_TX_DROP,			false },
	{ 57, MT7530_PORT_MIB_TX_CRC_ERR,		false },

	/* C3 additions (see the table contract above). */
	{ 45, MT7530_PORT_MIB_RX_CTRL_DROP,		false },
	{ 47, MT7530_PORT_MIB_RX_FILTERING,		false },
	{ 91, MT7530_PORT_MIB_RX_ARL_DROP,		false },
	{ 92, MT7530_PORT_MIB_RX_INGRESS_DROP,		false },
	{ 95, MT7530_PORT_MIB_RX_UNICAST,		false },
	{ 96, MT7530_PORT_MIB_TX_UNICAST,		false },
};

static void gsw_stats_refresh_port(struct en7581_fp *fp,
				   struct switch_port *port)
{
	struct en7581_gsw_stat_block *blk =
		(struct en7581_gsw_stat_block *)((u8 *)port +
						 EN7581_GSW_PORT_STATS_OFFSET);
	unsigned long flags;
	u8 id = port->id & 0x7;
	u32 i;

	spin_lock_irqsave(&fp->gsw_lock, flags);

	for (i = 0; i < ARRAY_SIZE(gsw_mib_items); i++) {
		const struct en7581_gsw_mib_item *it = &gsw_mib_items[i];

		blk->value[it->idx] = gsw_mib_read(fp, id, it->off, it->wide);
		blk->flags[it->idx >> 6] |= 1ULL << (it->idx & 63);
	}

	/* tx byte (TOC 0x48/0x4c, 64-bit): filled for diagnostics, no
	 * validity bit (see above).
	 */
	blk->value[29] = gsw_mib_read(fp, id, MT7530_PORT_MIB_TX_BYTES, true);

	/* Aggregate packet counters used by switch_port_get_stats64(). */
	blk->value[44] = gsw_mib_read(fp, id, MT7530_PORT_MIB_RX_UNICAST,
				      false) +
			 gsw_mib_read(fp, id, MT7530_PORT_MIB_RX_MULTICAST,
				      false) +
			 gsw_mib_read(fp, id, MT7530_PORT_MIB_RX_BROADCAST,
				      false);
	blk->value[52] = gsw_mib_read(fp, id, MT7530_PORT_MIB_TX_UNICAST,
				      false) +
			 gsw_mib_read(fp, id, MT7530_PORT_MIB_TX_MULTICAST,
				      false) +
			 gsw_mib_read(fp, id, MT7530_PORT_MIB_TX_BROADCAST,
				      false);

	/* rx byte (ROC 0xa8/0xac, 64-bit) and the two packet aggregates
	 * are exposed through the direct branches of
	 * switch_port_get_stats64().
	 */
	blk->value[16] = gsw_mib_read(fp, id, MT7530_PORT_MIB_RX_BYTES, true);
	blk->flags[16 >> 6] |= 1ULL << (16 & 63);
	blk->flags[44 >> 6] |= 1ULL << (44 & 63);
	blk->flags[52 >> 6] |= 1ULL << (52 & 63);

	spin_unlock_irqrestore(&fp->gsw_lock, flags);
}

void en7581_gsw_update_stats(struct switch_mac *mac)
{
	struct en7581_fp *fp = gsw_fp_for_mac(mac);
	u32 i;

	if (!fp || !mac)
		return;

	if (gsw_stats_stamp &&
	    time_before(jiffies, gsw_stats_stamp + EN7581_GSW_STATS_INTERVAL))
		return;
	gsw_stats_stamp = jiffies;

	for (i = 0; i < mac->port_count; i++) {
		struct switch_port *port = mac->ports[i];

		if (!port || !port->dev || gsw_port_is_cpu(port))
			continue;
		gsw_stats_refresh_port(fp, port);
	}
}

/* ------------------------------------------------- C8 one-shot probe */

/*
 * The probe is a distinct facility from the switch_type->read/write ioctl
 * path: it exists so a board window can classify a GSW offset (readable /
 * writable / wedges) without going through RouterOS' net.  Contract:
 *
 *   - exactly ONE 32-bit access per line written to the attribute;
 *   - the offset must pass gsw_valid_off() (alignment, <= 0x7ffc, inside
 *     the mapped window) -- the guard is reused, never weakened;
 *   - writes additionally require probe_write_enable=1 and are refused in
 *     the Port 6 SGMII + undecoded hole range even then, because that
 *     range has no EN7581 backing and a writel there stalls the AXI bus
 *     (wp12z H1, wp12ap Boot #35/#36);
 *   - a read of an "unknown" window (wp12ac C8.2 list) is allowed but
 *     logged with a warning so the test log records the risk taken.
 *
 * The single access runs under fp->gsw_lock exactly like the ioctl path.
 * There is no polling, no retry and no batch form here on purpose: the
 * caller writes one line, reads one line back, and the board survives or
 * it does not.
 */

/*
 * gsw_probe_access - one guarded access.  @write selects the direction.
 * Returns 0 and stores the read value in *@out, or a negative errno with
 * *@err set to a short human reason.
 */
static int gsw_probe_access(struct en7581_fp *fp, u32 off, u32 val,
			    bool write, u32 *out, const char **err)
{
	const char *win;
	unsigned long flags;

	if (!gsw_valid_off(fp, off)) {
		*err = "offset rejected by gsw_valid_off";
		return -EINVAL;
	}

	/*
	 * The probe never relaxes the Port 6 SGMII + undecoded hole rule,
	 * not even when the ioctl guard block_music_win is cleared: the
	 * range has no EN7581 backing and one readl/writel there stalls the
	 * AXI bus (wp12z H1 at 0x6020, wp12ap Boot #35/#36 at 0x6200).
	 * gsw_valid_off() already logged and refused it in the default
	 * configuration; this catches block_music_win=0.
	 */
	if (off >= EN7581_GSW_MUSIC_WIN_START &&
	    off <= EN7581_GSW_MUSIC_WIN_END) {
		pr_warn(EN7581_FP_NAME
			": probe refuses Port 6 SGMII + undecoded hole reg 0x%x (no EN7581 backing)\n",
			off);
		*err = "Port 6 SGMII + undecoded hole refused by the probe (always)";
		return -EINVAL;
	}

	/*
	 * wp12p4: the probe applies the same write-only QoS rule as the
	 * ioctl path.  A probe read of 0x4030 must still work (it is a MIB
	 * counter), and a probe write must not become a second way around
	 * the ioctl guard.
	 */
	if (write && block_qos_win && gsw_qos_win_write(off)) {
		pr_warn(EN7581_FP_NAME
			": probe refuses QoS write-only window reg 0x%x (read-only on EN7581)\n",
			off);
		*err = "QoS write-only window refused by the probe";
		return -EINVAL;
	}

	win = gsw_probe_window(off);
	if (write && !probe_write_enable) {
		*err = "write denied (probe_write_enable=0)";
		return -EPERM;
	}

	if (probe_radius && win)
		pr_warn(EN7581_FP_NAME
			": probe %s unknown window %s (off 0x%x)\n",
			write ? "write" : "read", win, off);

	spin_lock_irqsave(&fp->gsw_lock, flags);
	if (write)
		gsw_wr(fp, off, val);
	else
		*out = gsw_rd(fp, off);
	spin_unlock_irqrestore(&fp->gsw_lock, flags);
	return 0;
}

/*
 * Accept three forms on one write:
 *   "<off>"                read one register
 *   "r <off>"              same, explicit
 *   "w <off> <value>"      write one register (needs probe_write_enable)
 * Offsets/values accept 0x-prefixed hex or decimal.  One line = one access.
 */
static ssize_t gsw_probe_write(struct file *file, const char __user *ubuf,
			       size_t len, loff_t *ppos)
{
	struct en7581_fp *fp = file->private_data;
	char buf[EN7581_GSW_PROBE_MAX];
	const char *err = NULL;
	u32 off = 0, val = 0, out = 0;
	bool write = false;
	int ret, n;

	if (!fp)
		return -ENODEV;
	if (*ppos != 0)
		return -EINVAL;
	if (len == 0 || len >= sizeof(buf))
		return -EINVAL;
	if (copy_from_user(buf, ubuf, len))
		return -EFAULT;
	buf[len] = 0;

	n = sscanf(buf, "w %i %i", &off, &val);
	if (n == 2) {
		write = true;
	} else {
		n = sscanf(buf, "r %i", &off);
		if (n != 1)
			n = sscanf(buf, "%i", &off);
		if (n != 1)
			return -EINVAL;
	}

	ret = gsw_probe_access(fp, off, val, write, &out, &err);
	if (ret) {
		pr_info(EN7581_FP_NAME ": probe off 0x%x refused: %s\n",
			off, err ? err : "?");
		return ret;
	}
	if (!write)
		pr_info(EN7581_FP_NAME ": probe read 0x%x = 0x%08x\n", off, out);
	else
		pr_info(EN7581_FP_NAME ": probe write 0x%x <- 0x%08x\n",
			off, val);
	*ppos += len;
	return len;
}

static const struct file_operations gsw_probe_fops = {
	.owner		= THIS_MODULE,
	.open		= simple_open,
	.write		= gsw_probe_write,
};

/* ------------------------------------------------------------ debugfs */

/*
 * Read-only on-board observability (wp12d_bridge_switch_rea.md §3.4 item
 * 4, §8.1 P1).  Nothing here is on the data path or in the acceptance
 * path; the files exist only so the next board window can verify the PCR
 * matrices, the VTU and the ATU without touching the switch.  All three
 * use the same gsw_lock as the register layer, and none has a write
 * callback.
 */
static struct dentry *gsw_debugfs_dir;

static int gsw_debugfs_matrix_show(struct seq_file *s, void *unused)
{
	struct en7581_fp *fp = s->private;
	struct switch_mac *mac;
	unsigned long flags;
	u32 i, mfc, q;

	(void)unused;
	if (!fp || !fp->sw.base)
		return -ENODEV;

	spin_lock_irqsave(&fp->gsw_lock, flags);
	mfc = gsw_rd(fp, MT753X_MFC);
	seq_printf(s,
		   "MFC=0x%08x BC_FFP=0x%02x UNM_FFP=0x%02x UNU_FFP=0x%02x\n",
		   mfc, (mfc >> 24) & 0xff, (mfc >> 16) & 0xff,
		   (mfc >> 8) & 0xff);
	for (i = 0; i < EN7581_GSW_NUM_PORTS; i++) {
		u32 pcr = gsw_rd(fp, MT7530_PCR_P(i));

		seq_printf(s,
			   "port %u: PCR=0x%08x matrix=0x%02x PMCR=0x%08x PSC=0x%08x PPBV1=0x%08x PVC=0x%08x SSP=0x%08x\n",
			   i, pcr, (pcr >> 16) & 0xff,
			   gsw_rd(fp, MT753X_PMCR_P(i)),
			   gsw_rd(fp, MT7530_PSC_P(i)),
			   gsw_rd(fp, MT7530_PPBV1_P(i)),
			   gsw_rd(fp, MT7530_PVC_P(i)),
			   gsw_rd(fp, MT7530_SSP_P(i)));
	}
	spin_unlock_irqrestore(&fp->gsw_lock, flags);

	/*
	 * WP12e F4 (wp12e_wedge_rea.md §3.4 item 3): read-only isolation
	 * group and per-queue view.  F1 clears the member port's own PCR bit by
	 * design (upstream mt7530.c EN7581 semantics), so membership must be
	 * judged from MFC plus this isolation-group bitmap, not from the port's
	 * own PCR self bit.  The queue view exposes F2/F3 state without waiting
	 * for a NETDEV WATCHDOG.  Both are snapshots; there is no write path.
	 */
	mac = READ_ONCE(fp->mac);
	if (!mac)
		return 0;

	for (i = 0; i < 3; i++) {
		unsigned long *grp =
			(unsigned long *)(mac->iso_bitmap + i * 16);

		seq_printf(s, "iso group %u: 0x%016lx%016lx\n",
			   i, READ_ONCE(grp[1]), READ_ONCE(grp[0]));
	}

	for (i = 0; i < mac->port_count && i < 128; i++) {
		struct switch_port *port = READ_ONCE(mac->ports[i]);
		struct net_device *pdev;

		if (!port || !(pdev = READ_ONCE(port->dev)))
			continue;
		for (q = 0; q < pdev->num_tx_queues && q < 128; q++) {
			struct netdev_queue *txq = netdev_get_tx_queue(pdev, q);

			seq_printf(s,
				   "port %u (%s) queue %u: stopped:%u in_transmit:%u trans_start=%lu\n",
				   port->id, pdev->name, q, netif_xmit_stopped(txq),
				   port->tx_queues[q].in_transmit,
				   READ_ONCE(txq->trans_start));
		}
	}

	return 0;
}

static int gsw_debugfs_vtu_show(struct seq_file *s, void *unused)
{
	struct en7581_fp *fp = s->private;
	unsigned long flags;
	u32 vid;

	(void)unused;
	if (!fp || !fp->sw.base)
		return -ENODEV;

	spin_lock_irqsave(&fp->gsw_lock, flags);
	seq_puts(s,
		 "VID  VAWD1       VAWD2       members fid ivl_mac vtag_en\n");
	for (vid = 0; vid <= 4094; vid++) {
		u32 v1, v2;
		int ret;

		ret = gsw_vlan_cmd(fp, EN7581_GSW_VTCR_RD_VID, (u16)vid);
		if (ret == -ETIMEDOUT) {
			seq_printf(s, "VTU read timed out at vid %u\n", vid);
			break;
		}
		if (ret)
			continue;	/* -EINVAL: no VTU entry for this VID */
		v1 = gsw_rd(fp, MT7530_VAWD1);
		v2 = gsw_rd(fp, MT7530_VAWD2);
		if (!(v1 & VLAN_VALID))
			continue;
		seq_printf(s, "%4u 0x%08x 0x%08x 0x%02x %u %u %u\n",
			   vid, v1, v2,
			   (v1 >> PORT_MEM_SHFT) & PORT_MEM_MASK,
			   (v1 >> 1) & 0x7,	/* FID(x) */
			   (v1 >> 30) & 0x1,	/* IVL_MAC */
			   (v1 >> 28) & 0x1);	/* VTAG_EN */
	}
	spin_unlock_irqrestore(&fp->gsw_lock, flags);

	return 0;
}

static int gsw_debugfs_atu_show(struct seq_file *s, void *unused)
{
	struct en7581_gsw_dump_entry *ent;
	struct en7581_gsw_dump_hdr hdr;
	struct en7581_fp *fp = s->private;
	u32 i, n;
	int ret;

	(void)unused;
	if (!fp || !fp->sw.base)
		return -ENODEV;

	ent = kcalloc(EN7581_GSW_DUMP_MAX, sizeof(*ent), GFP_KERNEL);
	if (!ent)
		return -ENOMEM;

	/* [C5] one bounded walk; the seq_printf loop runs outside the lock */
	ret = en7581_gsw_dump_refresh(fp->mac);
	if (ret < 0) {
		seq_printf(s, "ATU search failed: %d\n", ret);
		kfree(ent);
		return 0;
	}
	n = en7581_gsw_dump_snapshot_get(&hdr, ent, EN7581_GSW_DUMP_MAX);
	if (n < 0) {
		kfree(ent);
		return n;
	}
	seq_printf(s, "count=%u table=%u truncated=%u seq=%u\n",
		   hdr.count, hdr.table_size, hdr.truncated, hdr.seq);
	seq_puts(s, "MAC               VID  port_mask aging static\n");
	for (i = 0; i < (u32)n; i++)
		seq_printf(s, "%pM %4u 0x%02x %3u %u\n",
			   ent[i].mac, ent[i].vid, ent[i].port_mask,
			   ent[i].aging,
			   !!(ent[i].flags & EN7581_GSW_DUMP_F_STATIC));

	kfree(ent);
	return 0;
}

static int gsw_debugfs_matrix_open(struct inode *inode, struct file *file)
{
	return single_open(file, gsw_debugfs_matrix_show, inode->i_private);
}

static int gsw_debugfs_vtu_open(struct inode *inode, struct file *file)
{
	return single_open(file, gsw_debugfs_vtu_show, inode->i_private);
}

static int gsw_debugfs_atu_open(struct inode *inode, struct file *file)
{
	return single_open(file, gsw_debugfs_atu_show, inode->i_private);
}

static const struct file_operations gsw_debugfs_matrix_fops = {
	.owner		= THIS_MODULE,
	.open		= gsw_debugfs_matrix_open,
	.read		= seq_read,
	.llseek		= seq_lseek,
	.release	= single_release,
};

static const struct file_operations gsw_debugfs_vtu_fops = {
	.owner		= THIS_MODULE,
	.open		= gsw_debugfs_vtu_open,
	.read		= seq_read,
	.llseek		= seq_lseek,
	.release	= single_release,
};

static const struct file_operations gsw_debugfs_atu_fops = {
	.owner		= THIS_MODULE,
	.open		= gsw_debugfs_atu_open,
	.read		= seq_read,
	.llseek		= seq_lseek,
	.release	= single_release,
};

void en7581_gsw_debugfs_init(struct en7581_fp *fp)
{
	gsw_debugfs_dir = debugfs_create_dir("en7581_gsw", NULL);
	if (IS_ERR_OR_NULL(gsw_debugfs_dir)) {
		gsw_debugfs_dir = NULL;
		return;
	}

	debugfs_create_file("matrix", 0444, gsw_debugfs_dir, fp,
			    &gsw_debugfs_matrix_fops);
	debugfs_create_file("vtu", 0444, gsw_debugfs_dir, fp,
			    &gsw_debugfs_vtu_fops);
	debugfs_create_file("atu", 0444, gsw_debugfs_dir, fp,
			    &gsw_debugfs_atu_fops);

	/*
	 * C8: the one-shot probe lives in the same directory, but only when
	 * a GSW window actually exists.  QEMU (no window) therefore has no
	 * probe file and no way to fake an access; the board keeps it.
	 */
	if (fp && fp->sw.base)
		debugfs_create_file(EN7581_GSW_PROBE_ATTR, 0600,
				    gsw_debugfs_dir, fp, &gsw_probe_fops);
}

void en7581_gsw_debugfs_exit(void)
{
	debugfs_remove_recursive(gsw_debugfs_dir);
	gsw_debugfs_dir = NULL;
}

/* ------------------------------------------------------------------ */
/* C19: link aggregation (LAG / port trunking)                        */
/*                                                                    */
/* The frozen core drives the bond state machine and calls three       */
/* backend slots; this block owns the silicon.  See                    */
/* wp12c19_lag_impl.md for the full contract analysis and the register */
/* programming rationale.                                              */
/*                                                                    */
/* MT7531 trunking (RM 2.6.3, pages 60-65) has THREE static 2-port      */
/* groups and no per-member enable, no per-member forwarding state and  */
/* no way to run a group with a single member.  On this board only      */
/* ports 2/3/4 are front panels (lan1 bypasses the switch through gdm4) */
/* and port 6 is the CPU conduit, so exactly one usable pair exists per */
/* configuration.  This backend therefore delivers ONE 2-port LAG and   */
/* writes the group registers EXPLICITLY: the documented reset grouping */
/* (0,1)/(3,4)/(5,6) is never relied upon, and no group that contains   */
/* the CPU port is ever enabled.                                       */
/* ------------------------------------------------------------------ */

/*
 * Default LAG member pair: GSW ports 3 and 4 (lan3 + lan4).  That is the
 * only pair that is both front-panel and a documented reset group, and it
 * is the pair the RouterOS-style "/interface/bonding slaves=lan3,lan4"
 * configuration produces first.  Override at load time with
 * en7581_fp.lag_ports=2,4 etc. (any two distinct ports out of {2,3,4}).
 */
static int lag_port_a = 3;
static int lag_port_b = 4;
module_param(lag_port_a, int, 0444);
MODULE_PARM_DESC(lag_port_a, "first LAG member GSW port id (2, 3 or 4; default 3)");
module_param(lag_port_b, int, 0444);
MODULE_PARM_DESC(lag_port_b, "second LAG member GSW port id (2, 3 or 4; default 4)");


/*
 * lag_enable - master switch for C19.
 *
 * Default on.  With 0 the backend reports bond_count 0, leaves the three
 * bond slots NULL and registers no notifier, so the module behaves exactly
 * like the pre-C19 artifact.
 */
static bool lag_enable = true;
module_param(lag_enable, bool, 0644);
MODULE_PARM_DESC(lag_enable, "enable C19 hardware LAG (default: on)");

/* Serialises group programming.  All three slots already run under RTNL,
 * but they can arrive from the frozen workqueue and from the netdevice
 * notifier, so a private mutex keeps the register sequence atomic.
 */
static DEFINE_MUTEX(lag_lock);

/* What this backend actually programmed (the frozen core's mac->bonds is
 * its own copy and is not readable back through the type contract).
 */
static bool lag_group_used;
static u8 lag_group_pa;
static u8 lag_group_pb;
/* Which ports the frozen core currently reports as bond members.  The group
 * is only enabled while BOTH configured members are present: a 2-port group
 * with one member would silently blackhole the other port.
 */
static bool lag_member[EN7581_GSW_NUM_PORTS];

static bool lag_port_ok(int p)
{
	return p >= 0 && p < EN7581_GSW_NUM_PORTS &&
	       (EN7581_GSW_USER_PMAP & BIT(p));
}

/*
 * lag_pair_check - both members front-panel, distinct, never the CPU port.
 *
 * EN7581_GSW_USER_PMAP is {2,3,4}, which already excludes the CPU port 6
 * and the unused ports 0/1/5; the explicit CPU test is a second, documented
 * guard so a future widening of the map cannot silently build a group that
 * steals the CPU conduit.  Returns 0 when the pair may be programmed, so the
 * caller can log the exact reason an invalid pair was refused.
 */
static int lag_pair_check(int pa, int pb)
{
	/* The CPU-port test comes first so a pair containing port 6 is always
	 * reported as the specific -EPERM, never as a generic range error:
	 * that is the one mistake this backend must never make silently.
	 */
	if (pa == EN7581_GSW_CPU_PORT || pb == EN7581_GSW_CPU_PORT)
		return -EPERM;
	if (!lag_port_ok(pa) || !lag_port_ok(pb))
		return -ERANGE;
	if (pa == pb)
		return -EDOM;
	return 0;
}

static bool lag_pair_valid(void)
{
	return lag_pair_check(lag_port_a, lag_port_b) == 0;
}

/*
 * lag_reg_ok - belt and braces on top of gsw_valid_off().
 *
 * The whole trunking block is 0x100..0x120 (inside the ARL aperture
 * 0x0000-0x0130).  en7581_gsw_reg_read/write() already run gsw_valid_off()
 * (Port 6 SGMII hole, S17 ACL window, alignment, window size); this keeps
 * the intent local and prevents a later edit from slipping a scheduler or
 * H1 offset into the LAG path.
 */
static bool lag_reg_ok(u32 off)
{
	return off >= MT7531_PTC && off <= MT7531_SPTC0 && !(off & 3);
}

static int lag_reg_read(struct switch_mac *mac, u32 off, u32 *out)
{
	int ret;

	if (!lag_reg_ok(off))
		return -EINVAL;
	ret = en7581_gsw_reg_read(mac, off);
	if (ret < 0)
		return ret;
	*out = (u32)ret;
	return 0;
}

static int lag_reg_write(struct switch_mac *mac, u32 off, u32 val)
{
	if (!lag_reg_ok(off))
		return -EINVAL;
	return en7581_gsw_reg_write(mac, off, val);
}

/*
 * lag_group_restore - return one group to its documented reset value.
 *
 * EN is 0 in every reset value, so this disables the group; PTGSC goes back
 * to its own reset (SA counter off) as well.
 */
static int lag_group_restore(struct switch_mac *mac, u32 grp)
{
	static const u32 reset[EN7581_GSW_TRUNK_GROUPS] = {
		MT7531_PTGC_RESET0, MT7531_PTGC_RESET1, MT7531_PTGC_RESET2,
	};
	int ret;

	if (grp >= EN7581_GSW_TRUNK_GROUPS)
		return -EINVAL;

	ret = lag_reg_write(mac, MT7531_PTGSC_P(grp), MT7531_PTGSC_RESET);
	if (ret)
		return ret;
	return lag_reg_write(mac, MT7531_PTGC_P(grp), reset[grp]);
}

/*
 * lag_group_program - write one PTGC with the configured pair.
 *
 * The register is written whole (not read-modify-written) so the value on
 * the wire is exactly what this backend intends.  SA_LRN_PORT = GRP_PORT0
 * makes the group teach the ATU one SA -> one logical port, which is what
 * lets the rest of the bridge treat the pair as a single link.
 */
static int lag_group_program(struct switch_mac *mac, u32 grp, u8 pa, u8 pb,
			     bool enable)
{
	u32 val;

	if (grp >= EN7581_GSW_TRUNK_GROUPS)
		return -EINVAL;
	if (pa >= EN7581_GSW_NUM_PORTS || pb >= EN7581_GSW_NUM_PORTS)
		return -EINVAL;

	val = PTGC_GRP_PORT1(pb) | PTGC_GRP_PORT0(pa) |
	      PTGC_SA_LRN_PORT(PTGC_SA_LRN_GRP_PORT0) |
	      (enable ? PTGC_EN : 0);

	return lag_reg_write(mac, MT7531_PTGC_P(grp), val);
}

/*
 * lag_static_setup - program PTC/PTHS/SPTC0 and clear all three groups.
 *
 * PTC.INFO_SEL is pinned to the documented reset bitmap (0x7f: hash on
 * source port, MAC SA/DA, SIP, DIP, SPORT, DPORT) so a later userland write
 * cannot silently change the distribution; PTHS keeps its reset seed; SPTC0
 * stays at reset (both trunking tables disabled).  Only the group registers
 * are touched and every group starts disabled.
 */
static int lag_static_setup(struct switch_mac *mac)
{
	u32 ptc;
	int ret;

	ret = lag_reg_read(mac, MT7531_PTC, &ptc);
	if (ret)
		return ret;
	if ((ptc & PTC_INFO_SEL_MASK) != PTC_INFO_SEL(PTC_INFO_SEL_SRC_PORT |
						      PTC_INFO_SEL_MAC_SA |
						      PTC_INFO_SEL_MAC_DA |
						      PTC_INFO_SEL_SIP |
						      PTC_INFO_SEL_DIP |
						      PTC_INFO_SEL_SPORT |
						      PTC_INFO_SEL_DPORT)) {
		ret = lag_reg_write(mac, MT7531_PTC,
				    PTC_INFO_SEL(PTC_INFO_SEL_SRC_PORT |
						 PTC_INFO_SEL_MAC_SA |
						 PTC_INFO_SEL_MAC_DA |
						 PTC_INFO_SEL_SIP |
						 PTC_INFO_SEL_DIP |
						 PTC_INFO_SEL_SPORT |
						 PTC_INFO_SEL_DPORT));
		if (ret)
			return ret;
	}

	ret = lag_reg_write(mac, MT7531_PTHS, PTHS_SEED_MASK);
	if (ret)
		return ret;

	ret = lag_reg_write(mac, MT7531_SPTC0, MT7531_SPTC0_RESET);
	if (ret)
		return ret;

	ret = lag_group_restore(mac, 0);
	if (ret)
		return ret;
	ret = lag_group_restore(mac, 1);
	if (ret)
		return ret;
	return lag_group_restore(mac, 2);
}

/*
 * lag_program_pair - enable group 0 with the configured pair.
 *
 * Only group 0 is used.  The frozen bond index (1..bond_count-1) identifies
 * a bond, not a silicon group, so binding it to a group would make the wire
 * behaviour depend on how many bonds the core happened to allocate.  One
 * board, one usable pair, one group.
 */
static int lag_program_pair(struct switch_mac *mac)
{
	int ret;

	ret = lag_pair_check(lag_port_a, lag_port_b);
	if (ret)
		return ret;

	ret = lag_group_program(mac, 0, (u8)lag_port_a, (u8)lag_port_b, true);
	if (ret)
		return ret;

	lag_group_used = true;
	lag_group_pa = (u8)lag_port_a;
	lag_group_pb = (u8)lag_port_b;
	return 0;
}

/*
 * lag_flush_member - drop the ATU entries learned on one member port.
 *
 * The chip has no per-group ATU flush, so use the port flush with vid 0
 * ("every VLAN"), which is also what the vendor Marvell backend does.
 */
static void lag_flush_member(struct switch_port *port)
{
	if (!port || !port->dev || gsw_port_is_cpu(port))
		return;
	en7581_gsw_port_flush(port, 0);
}

/*
 * lag_port_reprogram - restore one port to standalone switch-port state.
 *
 * Enabling a trunking group does not touch the per-port ARL state, but the
 * frozen core has just cleared port->bond / port->bond_active and moved the
 * port out of its isolation group, so replay the same per-port primitives
 * the backend uses everywhere else: PCR matrix from the isolation snapshot,
 * PPBV1/PVC/PSC from the cached state, SSP from the core's own stp_state
 * translation.  All three are idempotent.
 */
static void lag_port_reprogram(struct switch_port *port)
{
	struct en7581_fp *fp = en7581_fp;
	unsigned long flags;
	unsigned long snap[2];
	u32 state;
	u8 id;

	if (!fp || !port || !port->dev || !port->mac)
		return;
	if (gsw_port_is_cpu(port))
		return;

	id = port->id & 0x7;

	/* Mirror switch_core.c switch_port_sync_stp(): stp_state 0 means
	 * "no explicit STP configuration" and must reach the chip as
	 * forwarding (3).  The 6.18 release path closes the slave first
	 * (switch_port_stop() clears stp_state) and its workqueue runs only
	 * after RTNL is dropped, so a raw stp_state & 3 here wrote
	 * MT7530_STP_DISABLED (0) into SSP and left the port non-forwarding
	 * after every bond teardown.  A member that is still bonded but not
	 * active keeps the core's blocking rule while it has an isolation
	 * group.
	 */
	state = port->stp_state ? port->stp_state : 3;
	if (port->bond && !port->bond_active)
		state = port->iso_prev ? 1 : state;

	spin_lock_irqsave(&fp->gsw_lock, flags);
	memcpy(snap, port->mac->iso_bitmap + 0x10, sizeof(snap));
	gsw_port_matrix(fp, (u32)snap[0]);
	gsw_port_pvid_program(fp, id);
	gsw_rmw(fp, MT7530_SSP_P(id), FID_PST_MASK(EN7581_GSW_FID_BRIDGED),
		FID_PST(EN7581_GSW_FID_BRIDGED, state & 0x3));
	spin_unlock_irqrestore(&fp->gsw_lock, flags);
}

/*
 * en7581_gsw_lag_test_pair - QEMU-only validation entry (no EXPORT_SYMBOL).
 *
 * Runs the same pair check the bond path uses and, when it passes, programs
 * group 0 exactly as a bond enslave would.  Resolved by the gate through
 * kprobe; nothing on the board calls it.
 */
int en7581_gsw_lag_test_pair(struct switch_mac *mac, int pa, int pb)
{
	int ret;

	if (!mac)
		return -ENODEV;

	ret = lag_pair_check(pa, pb);
	if (ret)
		return ret;

	return lag_group_program(mac, 0, (u8)pa, (u8)pb, true);
}

/* ------------------------------------------------ type slot entry points */

/*
 * en7581_gsw_bond_add - type->bond_add (+0x0f8).
 *
 * Called by switch_port_bond_start() with active = 1 for a new member and by
 * switch_bond_work_del() with active = 0 for a departing one.  Enabling the
 * group is idempotent; a delete additionally flushes the departing member's
 * ATU entries so no SA is left pointing at a port that is no longer in the
 * bond.
 */
void en7581_gsw_bond_add(struct switch_port *port, u16 bond_idx, int active)
{
	struct switch_mac *mac;
	bool both;
	int ret;

	if (!port || !(mac = port->mac) || !mac->type)
		return;
	if (gsw_port_is_cpu(port))
		return;
	if (port->id >= EN7581_GSW_NUM_PORTS)
		return;

	mutex_lock(&lag_lock);

	if (active) {
		lag_member[port->id] = true;
		both = lag_member[lag_port_a] && lag_member[lag_port_b];

		if (both && !lag_group_used) {
			ret = lag_program_pair(mac);
			if (ret) {
				pr_warn_ratelimited(EN7581_FP_NAME
						    ": LAG pair %d/%d rejected (%d); group stays disabled\n",
						    lag_port_a, lag_port_b, ret);
			} else {
				pr_info(EN7581_FP_NAME
					": LAG group 0 enabled: ports %d+%d (bond %u)\n",
					lag_port_a, lag_port_b, bond_idx);
			}
		} else if (!both) {
			pr_info(EN7581_FP_NAME
				": LAG member %u present, waiting for the other member of pair %d/%d\n",
				port->id, lag_port_a, lag_port_b);
		}
	} else {
		lag_member[port->id] = false;
		lag_flush_member(port);

		/*
		 * A member left the bond.  A 2-port group cannot run on one
		 * port, so disable it and put the remaining member back to
		 * standalone until the pair is complete again.
		 */
		if (lag_group_used &&
		    !(lag_member[lag_group_pa] && lag_member[lag_group_pb])) {
			struct switch_port *other;

			lag_group_restore(mac, 0);
			lag_group_used = false;

			other = (port->id == lag_group_pa) ?
				mac->ports_by_id[lag_group_pb] :
				mac->ports_by_id[lag_group_pa];
			if (other) {
				lag_flush_member(other);
				lag_port_reprogram(other);
			}
			pr_info(EN7581_FP_NAME
				": LAG group 0 disabled (member %u left); remaining member restored\n",
				port->id);
		}

		/* Every departing member returns to standalone semantics,
		 * including the last one and the case where the group was
		 * already disabled: the frozen core cleared port->bond before
		 * this callback and the slave was closed, so this replay is
		 * what turns the bonded blocking/disabled SSP back into the
		 * standalone forwarding state.  Idempotent with the
		 * remaining-member replay above.
		 */
		lag_port_reprogram(port);
	}
	mutex_unlock(&lag_lock);
}

/*
 * en7581_gsw_bond_set_state - type->bond_set_state (+0x100).
 *
 * state is the frozen core's bond-up flag (switch_port_bond_start() passes
 * 0, switch_bond_set_active() passes the member's active bit) and active[]
 * lists every port currently active in the bond.  The silicon has no
 * per-member forwarding bit and LINK_DWN is read-only, so a state change
 * writes no register: a group whose sole active member disappears simply
 * reports LINK_DWN, which is how a 2-port trunk is defined.
 */
void en7581_gsw_bond_set_state(struct switch_port *port, u16 bond_idx,
			       u32 state, struct switch_port **active)
{
	(void)active;

	if (!port || !port->mac || !lag_group_used)
		return;

	pr_debug(EN7581_FP_NAME ": LAG bond %u port %u state %u\n",
		 bond_idx, port->id, state);
}

/*
 * en7581_gsw_bond_flush - type->bond_flush (+0x0f0).
 *
 * Reached from switch_port_flush() for every VLAN of a bonded port's range
 * and directly from switch_bond_work_del().  vid is ignored: the chip has no
 * per-group cursor, so both members are flushed across all VLANs.
 */
int en7581_gsw_bond_flush(struct switch_mac *mac, u32 bond, u16 vid)
{
	struct switch_port *port;

	(void)bond;
	(void)vid;

	if (!mac || !lag_group_used)
		return 0;

	port = mac->ports_by_id[lag_group_pa];
	if (port)
		lag_flush_member(port);
	port = mac->ports_by_id[lag_group_pb];
	if (port)
		lag_flush_member(port);
	return 0;
}

/* ------------------------------------------------ netdevice notifier */

static struct switch_port *lag_port_from_netdev(struct net_device *dev)
{
	struct switch_mac *mac = en7581_fp ? en7581_fp->mac : NULL;
	u32 i;

	if (!mac || !dev)
		return NULL;
	for (i = 0; i < mac->port_count && i < 128; i++) {
		struct switch_port *port = mac->ports[i];

		if (port && port->dev == dev)
			return port;
	}
	return NULL;
}

static struct net_device *lag_bond_master_of(struct net_device *dev)
{
	struct net_device *upper = netdev_master_upper_dev_get(dev);

	if (upper && netif_is_bond_master(upper))
		return upper;
	return NULL;
}

/*
 * lag_bond_mode_offloaded - official 5.6.3 bonding mode gate.
 *
 * RouterOS 5.6.3 bonding.ko calls switch_bond_add/set_state/del only for
 * modes 1 (active-backup), 2 (balance-xor) and 4 (802.3ad): bond_enslave
 * @0x1033fc lines 272 and 290-295, bond_release @0x104dd8 lines 35-41.
 * For balance-rr (mode 0) and the remaining modes the official binary never
 * reaches the switch driver, so the C19 notifier must not either.
 */
static bool lag_bond_mode_offloaded(const struct net_device *bond)
{
	const struct bonding *b = netdev_priv(bond);

	switch (BOND_MODE(b)) {
	case BOND_MODE_ACTIVEBACKUP:
	case BOND_MODE_XOR:
	case BOND_MODE_8023AD:
		return true;
	default:
		return false;
	}
}

/*
 * en7581_lag_netdev_event - bridge stock 6.18 bonding to the frozen slots.
 *
 * The 6.18 tree has no caller of the exported switch_bond_add/del/
 * set_state() helpers; the vendor patched bonding.ko to call them through
 * __symbol_get().  A netdevice notifier reaches the same three entry points
 * without touching the kernel tree or the frozen modules.  Every event below
 * is delivered with RTNL held, which is what the frozen work queue and
 * switch_port_set_isolation() expect.
 */
static int en7581_lag_netdev_event(struct notifier_block *nb,
				   unsigned long event, void *ptr)
{
	struct switch_port *port;

	(void)nb;

	if (!lag_enable || !en7581_fp || !en7581_fp->mac)
		return NOTIFY_DONE;

	switch (event) {
	case NETDEV_CHANGEUPPER: {
		struct netdev_notifier_changeupper_info *info = ptr;
		struct net_device *dev = info->info.dev;
		struct net_device *bond = info->upper_dev;

		if (!dev || !bond || !netif_is_bond_master(bond))
			return NOTIFY_DONE;
		if (!lag_port_from_netdev(dev))
			return NOTIFY_DONE;
		if (!lag_bond_mode_offloaded(bond))
			return NOTIFY_DONE;

		if (info->linking)
			switch_bond_add(bond, dev);
		else
			switch_bond_del(bond, dev);
		return NOTIFY_DONE;
	}
	case NETDEV_CHANGELOWERSTATE: {
		struct netdev_notifier_changelowerstate_info *info = ptr;
		struct netdev_lag_lower_state_info *st = info->lower_state_info;
		struct net_device *dev = info->info.dev;
		struct net_device *bond;

		if (!dev || !st)
			return NOTIFY_DONE;
		port = lag_port_from_netdev(dev);
		if (!port)
			return NOTIFY_DONE;
		bond = lag_bond_master_of(dev);
		if (!bond)
			return NOTIFY_DONE;
		if (!lag_bond_mode_offloaded(bond))
			return NOTIFY_DONE;

		/* tx_enabled is 1 for the transmitting (active) member. */
		switch_bond_set_state(bond, dev, st->tx_enabled ? 1 : 0);
		return NOTIFY_DONE;
	}
	default:
		return NOTIFY_DONE;
	}
}

static struct notifier_block en7581_lag_nb = {
	.notifier_call = en7581_lag_netdev_event,
};

/* ------------------------------------------------------- lifecycle */

/*
 * en7581_gsw_lag_start - arm C19 once the mac and its port netdevs exist.
 *
 * Programs the static trunking registers (all groups disabled), then
 * registers the notifier.  Called from the probe after switch_init_of() and
 * after switch_start(); nothing here depends on a port being up.
 */
int en7581_gsw_lag_start(struct en7581_fp *fp)
{
	struct switch_mac *mac = fp ? fp->mac : NULL;
	int ret;

	if (!lag_enable)
		return 0;
	if (!mac || !fp->sw.base)
		return -ENODEV;

	if (!lag_pair_valid()) {
		pr_err(EN7581_FP_NAME
		       ": LAG ports %d/%d invalid (need two distinct front-panel ports out of 2/3/4; CPU port %d is never allowed)\n",
		       lag_port_a, lag_port_b, EN7581_GSW_CPU_PORT);
		return -EINVAL;
	}

	mutex_lock(&lag_lock);
	ret = lag_static_setup(mac);
	mutex_unlock(&lag_lock);
	if (ret) {
		pr_err(EN7581_FP_NAME ": LAG static setup failed: %d\n", ret);
		return ret;
	}

	ret = register_netdevice_notifier(&en7581_lag_nb);
	if (ret) {
		pr_err(EN7581_FP_NAME ": LAG notifier registration failed: %d\n",
		       ret);
		return ret;
	}

	pr_info(EN7581_FP_NAME ": LAG ready (group 0 pair %d+%d, notifier up)\n",
		lag_port_a, lag_port_b);
	return 0;
}

/*
 * en7581_gsw_lag_stop - undo en7581_gsw_lag_start() and every bond.
 *
 * Called from ->stop (switch_stop(), no RTNL held) and from the module exit
 * helper.  Unregisters the notifier, disables the group, restores both
 * members to standalone and drops their ATU entries; safe when nothing ever
 * came up.
 */
void en7581_gsw_lag_stop(struct en7581_fp *fp)
{
	struct switch_mac *mac = fp ? fp->mac : NULL;
	struct switch_port *pa, *pb;

	unregister_netdevice_notifier(&en7581_lag_nb);

	if (!mac)
		return;

	mutex_lock(&lag_lock);
	if (lag_group_used) {
		pa = mac->ports_by_id[lag_group_pa];
		pb = mac->ports_by_id[lag_group_pb];

		lag_group_restore(mac, 0);
		lag_group_used = false;

		if (pa) {
			lag_flush_member(pa);
			lag_port_reprogram(pa);
		}
		if (pb) {
			lag_flush_member(pb);
			lag_port_reprogram(pb);
		}
		pr_info(EN7581_FP_NAME ": LAG group 0 disabled, members restored to standalone\n");
	}
	memset(lag_member, 0, sizeof(lag_member));
	mutex_unlock(&lag_lock);
}

/*
 * QEMU-only seam (same precedent as wp12c8c3): the platform probe never runs
 * under qemu -M virt, so a scaffold module has no way to publish the
 * per-board instance the backend resolves through its private global.  This
 * setter is the only writer besides en7581_probe()/en7581_remove(); nothing
 * on the board path calls it.  It exists so the C4 MDB gate can drive the
 * real ops table against a RAM-backed GSW window.
 */
void en7581_gsw_qemu_set_fp(struct en7581_fp *fp)
{
	en7581_fp = fp;
}
/*
 * No EXPORT_SYMBOL: the C4 QEMU scaffold resolves this text symbol through
 * kprobe (see wp12c4_harness.c sym_addr), and the production artifact must
 * stay export-free.  This is the one deliberate deviation from the C4 patch
 * as delivered (documented in wp12merge_five_patches.md).
 */
