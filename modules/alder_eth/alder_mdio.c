// SPDX-License-Identifier: GPL-2.0
/*
 * alder_mdio.c - MDIO bus layer for MikroTik alder_eth (IPQ9574/IPQ5332).
 *
 * Ported from RouterOS 7.26beta7 alder_eth.ko (Linux 5.6.3), functions:
 *	alder_mdio_timer			0x106280
 *	mdio_init				0x106390
 *	mdio_cleanup				0x1065f8
 *	mdio_addr_fixup				0x106620
 *	mdio_get_phy_id_by_index		0x1066d8
 *	mdio_phy_addr_to_port_id_get		0x106730
 *	mdio_port_id_to_phy_addr_get		0x106788
 *	mdio_port_id_to_phy_addr_set		0x1067d0
 *	mdio_get_dev_count			0x106818
 *	mdio_get_ids_by_phy_id			0x106878
 *	mdio_section_lock/unlock/read/write	0x1068b8..0x106ae8
 *	alder_mdio_read/write, cux_*		0x106a48..0x106bd0
 *	mdio_scan_devices			0x106c18
 *	alder_mdio_bulk				0x107020
 *
 * The vendor MDIO block is a polled 16-bit controller at g_ioregs.mdio_base
 * (IPQ9574: 0x90000).  Register map recovered from FUN_00105fd8/0x106110/
 * 0x106180/0x1061c0:
 *	+0x40 command (0x1500f CL22, 0x1510f CL45)
 *	+0x44 PHY address << 8 | device/register
 *	+0x48 write data / indirect register address
 *	+0x4c read data
 *	+0x50 control/status: bit16 busy, 0x100 start, 0x101 write, 0x102 CL45
 *
 * The controller supports one outstanding transaction; the vendor serialises
 * it with a "section lock": a raw spinlock plus a random token that every
 * section_read/section_write call must present.  The token protocol is kept
 * because qca_mht_mii_* in alder_ssdk_mht.c (WP3) uses the same helpers.
 */
#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/types.h>
#include <linux/io.h>
#include <linux/delay.h>
#include <linux/random.h>
#include <linux/hrtimer.h>
#include <linux/ktime.h>
#include <linux/wait.h>
#include <linux/mutex.h>
#include <linux/spinlock.h>
#include <linux/gpio/consumer.h>
#include <linux/of.h>
#include <linux/net.h>
#include <linux/ratelimit.h>
#include <linux/string.h>

#include "alder_eth.h"
#include "alder_phy.h"
#include "alder_compat.h"

/* Not declared in alder_phy.h (frozen); used by alder_ssdk_mht.c too. */
u32 mdio_section_lock(void);
int mdio_section_unlock(u32 token);

/*
 * MHT clock database/helpers: inventory phy_drv 0x109c50..0x10a178.  WP3's
 * alder_ssdk_mht.c calls these by their Ghidra names, so they are global
 * here even though they are conceptually WP3 clock code.
 */
void *FUN_00109f88(const char *name);
int FUN_00109c50(u32 port, u32 clk_type, const char **out);
void FUN_0010a080(const char *name, int parent);
int FUN_0010a178(const char *name, u32 rate);

/* alder_ssdk_mht.c (WP3) */
extern int qca_mht_mii_read(u32 addr, u32 *val);
extern int qca_mht_mii_write(u32 addr, u32 val);
extern int qca_mht_mii_update(u32 addr, u32 mask, u32 value);

/* ------------------------------------------------------------ register map */

#define MDIO_PHY_MAX			0x20
#define MDIO_REG_CMD			0x40
#define MDIO_REG_ADDR			0x44
#define MDIO_REG_DATA			0x48
#define MDIO_REG_RDATA			0x4c
#define MDIO_REG_CTRL			0x50

#define MDIO_CMD_CL22			0x1500f
#define MDIO_CMD_CL45			0x1510f
#define MDIO_CTRL_START			0x100
#define MDIO_CTRL_WRITE			0x101
#define MDIO_CTRL_CL45			0x102
#define MDIO_CTRL_BUSY			BIT(16)

#define MDIO_CL45_FLAG			BIT(30)
#define MDIO_SCAN_CL45_BASE		0x40010000u

/* One bulk-transfer record (vendor: array of 3 u16 terminated by cmd bit0). */
struct alder_mdio_xfer {
	u16	cmd;
	u16	reg;
	u16	data;
};

void alder_mdio_bulk(void *ctx, struct alder_mdio_xfer *xfer);

/*
 * Vendor mdio private state (.bss+0x23188, 0x104 bytes).  Field order is the
 * vendor layout where it matters for behaviour notes; nothing outside this
 * file (except the section helpers) touches it.
 */
struct alder_mdio_state {
	struct gpio_desc	*phy_reset_gpio;	/* +0x00 */
	struct gpio_desc	*switch_reset_gpio;	/* +0x08 */
	struct hrtimer		timer;			/* +0x10 */
	struct mutex		bulk_lock;		/* vendor .data+0x3b0 */
	struct alder_mdio_xfer	*xfer;			/* +0x50 */
	u32			retries;		/* +0x58 */
	bool			bulk_done;		/* WP2 helper */
	wait_queue_head_t	wait;			/* +0x60 */
	u32			phy_id[MDIO_PHY_MAX];	/* +0x78, 32 x u32 */
	u32			flags;			/* +0xf8, bit0 fixup done */
	spinlock_t		section_lock;		/* +0xfc */
	u32			section_token;		/* +0x100 */
};

static struct alder_mdio_state mdio;

/* ------------------------------------------------------- vendor externs */

/* alder_ssdk_mht.c (WP3) */
extern int qca_mht_cfg_addr(int phy_addr, int phy_addr2);

/* ------------------------------------------------------ low-level helpers */

static inline void __iomem *mdio_base(void)
{
	return g_ioregs.mdio_base;
}

/*
 * FUN_00105fd8: poll the busy bit (10 x 30 us).  Note the vendor returns
 * -110 here, but every caller only tests for zero.
 */
static int mdio_wait_busy(void)
{
	int retries = 10;

	do {
		if (!(readl(mdio_base() + MDIO_REG_CTRL) & MDIO_CTRL_BUSY))
			return 0;
		udelay(30);
	} while (--retries);

	if (net_ratelimit())
		alder_pr_err("mdio_wait_busy\n");

	return -ETIMEDOUT;
}

/* FUN_00106180: CL22 command setup (register field is taken as-is). */
static void mdio_cmd_cl22(int phy_addr, u32 reg)
{
	writel(MDIO_CMD_CL22, mdio_base() + MDIO_REG_CMD);
	writel(((u32)phy_addr << 8) | (reg & 0xffff),
	       mdio_base() + MDIO_REG_ADDR);
}

/*
 * FUN_00106110: CL45 command setup.  devad is the MMD device address; the
 * vendor encodes it in bits 20:16 of the 32-bit MDIO address and extracts it
 * when the explicit parameter is -1.
 */
static void mdio_cmd_cl45_raw(int phy_addr, u32 devad, u32 reg)
{
	writel(MDIO_CMD_CL45, mdio_base() + MDIO_REG_CMD);
	writel(((u32)phy_addr << 8) | (devad & 0x1f),
	       mdio_base() + MDIO_REG_ADDR);
	writel(reg & 0xffff, mdio_base() + MDIO_REG_DATA);
	writel(MDIO_CTRL_START, mdio_base() + MDIO_REG_CTRL);
	mdio_wait_busy();
}

static void mdio_cmd_cl45(int phy_addr, u32 reg)
{
	mdio_cmd_cl45_raw(phy_addr, (reg >> 16) & 0x1f, reg);
}

/* --------------------------------------------------------- section lock */

/*
 * FUN_001060b0/0x1068b8/0x106918: the vendor takes a raw spinlock with
 * local_bh_disable() and hands out a random 32-bit token; section_read/
 * section_write refuse to touch the controller unless the caller presents
 * the live token.  get_random_u32() is atomic-safe; the vendor used
 * get_random_bytes(&token, 4).
 *
 * These two helpers are deliberately global: qca_mht_mii_read/write in
 * alder_ssdk_mht.c (WP3) call them and are not declared in alder_phy.h yet.
 */
u32 mdio_section_lock(void)
{
	u32 token;

	spin_lock_bh(&mdio.section_lock);
	token = get_random_u32();
	if (!token)
		token = 1;
	mdio.section_token = token;

	return token;
}

int mdio_section_unlock(u32 token)
{
	if (!token || token != mdio.section_token)
		return -1;

	mdio.section_token = 0;
	spin_unlock_bh(&mdio.section_lock);

	return 0;
}

/*
 * FUN_00106ae8: CL22/CL45 write.  token == 0 is the vendor "bus 0"
 * sentinel and is rejected; phy_addr == -1 means "no device".
 */
void mdio_section_write(int token, int phy_addr, u32 reg, u32 val)
{
	if (!token || token != (int)mdio.section_token || phy_addr == -1)
		return;

	if (mdio_wait_busy())
		return;

	if (reg & MDIO_CL45_FLAG)
		mdio_cmd_cl45(phy_addr, reg);
	else
		mdio_cmd_cl22(phy_addr, reg);

	writel(val, mdio_base() + MDIO_REG_DATA);
	writel(MDIO_CTRL_WRITE, mdio_base() + MDIO_REG_CTRL);
	mdio_wait_busy();
}

/*
 * FUN_00106ae8 sibling (0x106970): CL22/CL45 read.  For CL45 the vendor
 * issues the 0x100 start inside mdio_cmd_cl45_raw() and then writes 0x102,
 * so the controller sees both control values; that quirk is preserved.
 */
int mdio_section_read(int token, int phy_addr, u32 reg)
{
	if (!token || token != (int)mdio.section_token || phy_addr == -1)
		return 0xffff;

	if (mdio_wait_busy())
		return 0xffff;

	if (reg & MDIO_CL45_FLAG) {
		mdio_cmd_cl45(phy_addr, reg);
		writel(MDIO_CTRL_CL45, mdio_base() + MDIO_REG_CTRL);
	} else {
		mdio_cmd_cl22(phy_addr, reg);
		writel(MDIO_CTRL_START, mdio_base() + MDIO_REG_CTRL);
	}

	if (mdio_wait_busy())
		return 0xffff;

	return (int)(readl(mdio_base() + MDIO_REG_RDATA) & 0xffff);
}

/* ------------------------------------------------------------ public read */

/* 0x106a48: the first argument (bus) is ignored by the vendor. */
u32 alder_mdio_read(int bus, u32 phy_addr, u32 reg)
{
	u32 token, val;

	(void)bus;

	if (phy_addr >= MDIO_PHY_MAX)
		return 0xffff;

	token = mdio_section_lock();
	val = (u32)mdio_section_read(token, (int)phy_addr, reg);
	mdio_section_unlock(token);

	return val;
}

/* 0x106a98: same but force the CL45 address bit. */
u32 cux_alder_mdio_read(int bus, u32 phy_addr, u32 reg)
{
	u32 token, val;

	(void)bus;

	if (phy_addr >= MDIO_PHY_MAX)
		return 0xffff;

	token = mdio_section_lock();
	val = (u32)mdio_section_read(token, (int)phy_addr,
				     reg | MDIO_CL45_FLAG);
	mdio_section_unlock(token);

	return val;
}

/* 0x106b98 */
void alder_mdio_write(int bus, u32 phy_addr, u32 reg, u32 val)
{
	u32 token;

	(void)bus;

	if (phy_addr >= MDIO_PHY_MAX)
		return;

	token = mdio_section_lock();
	mdio_section_write(token, (int)phy_addr, reg, val);
	mdio_section_unlock(token);
}

/* 0x106bd0 */
void cux_alder_mdio_write(int bus, u32 phy_addr, u32 reg, u32 val)
{
	u32 token;

	(void)bus;

	if (phy_addr >= MDIO_PHY_MAX)
		return;

	token = mdio_section_lock();
	mdio_section_write(token, (int)phy_addr, reg | MDIO_CL45_FLAG, val);
	mdio_section_unlock(token);
}

/* --------------------------------------------------------- phy-id table */

/*
 * 0x1066d8: index-th matching entry.  phy_id 0 and -1 are wildcards (the
 * vendor tests (phy_id - 1) > 0xfffffffd as unsigned).  Empty entries
 * (0xffff) never match.
 */
int mdio_get_phy_id_by_index(int index, int phy_id)
{
	u32 i, filter = (u32)phy_id;

	for (i = 0; i < MDIO_PHY_MAX; i++) {
		if (mdio.phy_id[i] == 0xffff)
			continue;

		if (filter - 1U > 0xfffffffdU ||
		    mdio.phy_id[i] == filter) {
			if (index == 0)
				return (int)i;
			index--;
		}
	}

	return -1;
}

/* 0x106818: number of non-empty ids matching the wildcard/filter rule. */
int mdio_get_dev_count(int bus)
{
	u32 i, filter = (u32)bus;
	int count = 0;

	for (i = 0; i < MDIO_PHY_MAX; i++) {
		if (mdio.phy_id[i] == 0xffff ||
		    mdio.phy_id[i] == 0xdeadbeef)
			continue;

		if (filter - 1U > 0xfffffffdU ||
		    mdio.phy_id[i] == filter)
			count++;
	}

	return count;
}

/* 0x106878: return the raw id stored at @phy_id (index), -1 if empty. */
int mdio_get_ids_by_phy_id(u32 phy_id)
{
	u32 id;

	if (phy_id >= MDIO_PHY_MAX)
		return -1;

	id = mdio.phy_id[phy_id];
	if (id == 0xffff || id == 0xdeadbeef)
		return -1;

	return (int)id;
}

/* --------------------------------------------------- address <-> port map */

/* 0x106730 */
int mdio_phy_addr_to_port_id_get(u32 phy_addr)
{
	u32 port;

	if (phy_addr >= MDIO_PHY_MAX)
		return -1;

	for (port = 1; port <= ipq->port_num; port++) {
		if ((u8)glb.port[port - 1].phy_addr == phy_addr)
			return (int)port;
	}

	return -1;
}

/* 0x106788: vendor returns the sign-extended byte, so 0xff -> -1. */
int mdio_port_id_to_phy_addr_get(u32 port_id)
{
	if (port_id == 0 || port_id > ipq->port_num)
		return -1;

	return (int)(s8)glb.port[port_id - 1].phy_addr;
}

/* 0x1067d0 */
void mdio_port_id_to_phy_addr_set(u32 port_id, u32 phy_addr)
{
	if (port_id == 0 || port_id > ipq->port_num)
		return;

	if (phy_addr > 0x1f)
		phy_addr = 0xff;

	glb.port[port_id - 1].phy_addr = (u8)phy_addr;
}

/* ------------------------------------------------------ reset GPIO helpers */

/*
 * The vendor keeps an ERR_PTR in the state slot and tests it on every use.
 * GPIOD_OUT_HIGH matches the vendor flag value 3.
 */
static struct gpio_desc *mdio_get_reset_gpio(struct device_node *np,
					     const char *con_id,
					     const char *label)
{
	struct gpio_desc *desc;

	desc = fwnode_gpiod_get_index(of_fwnode_handle(np), con_id, 0,
				      GPIOD_OUT_HIGH, label);
	if (IS_ERR(desc)) {
		/* Vendor repeats the identical lookup on error. */
		desc = fwnode_gpiod_get_index(of_fwnode_handle(np), con_id, 0,
					      GPIOD_OUT_HIGH, label);
	}
	if (IS_ERR(desc))
		alder_pr_warn("PHY reset gpio not found (%ld)\n",
			      PTR_ERR(desc));

	return desc;
}

static void mdio_gpio_set(struct gpio_desc *desc, int value)
{
	if (!desc || IS_ERR(desc))
		return;

	gpiod_set_value_cansleep(desc, value);
}

/* --------------------------------------------------------- async engine */

static void mdio_xfer_start(void)
{
	struct alder_mdio_xfer *x = mdio.xfer;
	u32 phy_addr, cmd, ctrl;

	if (!x)
		return;

	cmd = x->cmd;
	phy_addr = (cmd >> 3) & 0x1f;

	if (!(cmd & 0x2)) {
		/* CL22 */
		mdio_cmd_cl22((int)phy_addr, x->reg);
		ctrl = (cmd & 0x4) ? MDIO_CTRL_START : MDIO_CTRL_WRITE;
	} else {
		/* CL45: bits 12:8 carry the MMD device address */
		mdio_cmd_cl45_raw((int)phy_addr, (cmd >> 8) & 0x1f, x->reg);
		ctrl = (cmd & 0x4) ? MDIO_CTRL_CL45 : MDIO_CTRL_WRITE;
	}

	if (!(cmd & 0x4))
		writel(x->data, mdio_base() + MDIO_REG_DATA);

	writel(ctrl, mdio_base() + MDIO_REG_CTRL);

	/* FUN_001061c0 clears the timeout counter after issuing a command. */
	mdio.retries = 0;
}

/*
 * 0x106280: hrtimer callback for the bulk engine.  The vendor ignores the
 * timer argument and uses the global timer; the callback polls the busy bit,
 * stores the read result, advances to the next 6-byte record and stops when
 * the following record's cmd bit0 marks the terminator.
 */
static enum hrtimer_restart alder_mdio_timer(struct hrtimer *timer)
{
	struct alder_mdio_xfer *x;
	bool failed = false;
	u32 busy;

	busy = readl(mdio_base() + MDIO_REG_CTRL) & MDIO_CTRL_BUSY;
	if (busy) {
		mdio.retries++;
		if (mdio.retries < 10) {
			hrtimer_forward(timer, hrtimer_cb_get_time(timer),
					ns_to_ktime(30000));
			return HRTIMER_RESTART;
		}
		if (net_ratelimit())
			alder_pr_err("alder_mdio_timer\n");
		failed = true;
	}

	x = mdio.xfer;
	if (x && (x->cmd & 0x4)) {
		/* read transaction: latch the result (0xffff on failure) */
		x->data = failed ? 0xffff :
			(u16)(readl(mdio_base() + MDIO_REG_RDATA) & 0xffff);
	}

	if (x) {
		u16 next_cmd;

		mdio.xfer = x + 1;
		next_cmd = mdio.xfer->cmd;
		if (next_cmd & 0x1) {
			mdio.bulk_done = true;
			wake_up(&mdio.wait);
			mdio.retries = 0;
			return HRTIMER_NORESTART;
		}
	}

	mdio_xfer_start();

	hrtimer_forward(timer, hrtimer_cb_get_time(timer), ns_to_ktime(30000));

	return HRTIMER_RESTART;
}

/*
 * 0x107020: synchronously run a bulk transfer chain.  No in-module caller in
 * the vendor binary; kept for ABI/behaviour completeness.  The vendor
 * manually queues the current task and relies on the hrtimer to wake it; we
 * express the same wait with wait_event() and the bulk_done latch.
 */
void alder_mdio_bulk(void *ctx, struct alder_mdio_xfer *xfer)
{
	(void)ctx;

	mutex_lock(&mdio.bulk_lock);
	mdio.xfer = xfer;
	mdio.retries = 0;
	mdio.bulk_done = false;

	mdio_xfer_start();
	hrtimer_start(&mdio.timer, ns_to_ktime(30000), HRTIMER_MODE_REL);
	wait_event(mdio.wait, mdio.bulk_done);

	mutex_unlock(&mdio.bulk_lock);
}

/* -------------------------------------------------------------- mdio_init */

/* 0x106390 */
int mdio_init(void)
{
	struct device_node *np, *child;
	int ret = -ENODEV;
	u32 manhattan;

	memset(mdio.phy_id, 0xff, sizeof(mdio.phy_id));
	spin_lock_init(&mdio.section_lock);
	mutex_init(&mdio.bulk_lock);
	init_waitqueue_head(&mdio.wait);

	np = dts_of_find_node_by_name(0, "mdio");
	if (!np)
		return -ENODEV;

	if (g_board_info & ALDER_BOARD_MDIO_RESET_GPIO) {
		mdio.phy_reset_gpio =
			mdio_get_reset_gpio(np, "phy-reset", "phy-reset");
		mdio.switch_reset_gpio =
			mdio_get_reset_gpio(np, "switch-reset",
					    "switch-reset");
	}

	g_ioregs.mdio_base = dts_of_iomap(0, np, 0);
	if (!g_ioregs.mdio_base) {
		ret = -EFAULT;
		goto out_put;
	}

	if (g_board_info & (ALDER_BOARD_AL6011 | ALDER_BOARD_AL660)) {
		for (child = of_get_next_child(np, NULL); child;
		     child = of_get_next_child(np, child)) {
			u32 addr = (u32)mdio_mahattan_phy_addr;

			manhattan = 0;
			dts_of_read_property_value(child, "manhattan", 0,
						   &manhattan);
			if (manhattan) {
				dts_of_read_property_value(child, "reg", addr,
							   &addr);
				mdio_mahattan_phy_addr = (int)addr;
				break;
			}
		}
		alder_pr_info("Manhattan MDIO dynamic address: %d\n",
			      mdio_mahattan_phy_addr);
	}

	alder_pr_info("do rest phy and switch\n");

	if (g_board_info & ALDER_BOARD_MDIO_RESET_GPIO) {
		mdio_gpio_set(mdio.phy_reset_gpio, 0);
		mdio_gpio_set(mdio.switch_reset_gpio, 0);
		msleep(50);
		mdio_gpio_set(mdio.phy_reset_gpio, 1);
		mdio_gpio_set(mdio.switch_reset_gpio, 1);
		msleep(100);
	}

	/*
	 * Vendor: hrtimer_init(&timer, CLOCK_MONOTONIC, HRTIMER_MODE_ABS)
	 * and __init_waitqueue_head(&wait, "&mdio_wait", &flags).
	 */
	hrtimer_setup(&mdio.timer, alder_mdio_timer, CLOCK_MONOTONIC,
		      HRTIMER_MODE_ABS);
	ret = 0;

out_put:
	of_node_put(np);

	return ret;
}

/* 0x1065f8 */
void mdio_cleanup(void)
{
	hrtimer_cancel(&mdio.timer);

	if (!IS_ERR_OR_NULL(mdio.phy_reset_gpio))
		gpiod_put(mdio.phy_reset_gpio);
	if (!IS_ERR_OR_NULL(mdio.switch_reset_gpio))
		gpiod_put(mdio.switch_reset_gpio);
	mdio.phy_reset_gpio = NULL;
	mdio.switch_reset_gpio = NULL;

	if (g_ioregs.mdio_base) {
		iounmap(g_ioregs.mdio_base);
		g_ioregs.mdio_base = NULL;
	}
}

/* 0x106620 */
int mdio_addr_fixup(void)
{
	int i, ret;

	if (!(g_board_info & (ALDER_BOARD_AL6011 | ALDER_BOARD_AL660)) ||
	    mdio_mahattan_phy_addr == -1)
		return 0;

	ret = qca_mht_cfg_addr(mdio_mahattan_phy_addr,
			       mdio_mahattan_phy_addr + 4);
	if (ret) {
		alder_pr_err("mdio_addr_fixup\n");
		return -EINVAL;
	}

	mdio.flags |= 1;
	for (i = 0; i < 20; i++)
		udelay(1000);

	return 0;
}

/* --------------------------------------------------------- mdio_scan_devices */

/*
 * CL22/CL45 id probe with the vendor's vendor-id correction and the
 * Manhattan verification pass.  Table entries are raw 32-bit ids
 * (reg2 << 16 | reg3); 0xffff marks an empty slot and 0xdeadbeef a bad id.
 */
int mdio_scan_devices(void)
{
	u32 i, id, hi, lo, base;
	int attempt, found = 0;

	for (i = 0; i < MDIO_PHY_MAX; i++) {
		base = 0;
		attempt = 0;

		for (;;) {
			hi = alder_mdio_read(0, i, base | 2);
			mdio.phy_id[i] = hi;
			if (hi == 0xffff)
				goto retry;

			lo = alder_mdio_read(0, i, base | 3);
			id = lo | (hi << 16);
			mdio.phy_id[i] = id;

			if ((g_board_info & 0xf) && base == 0) {
				if (i < 0x10) {
					if (!(g_board_info &
					      ALDER_BOARD_AL6011))
						goto scanned;

					if ((lo & 0xffff) == 0x1920) {
						mdio.phy_id[i] = 0x1920;
						alder_pr_info("mdio_scan_correction: phy 0x%02x -> 0x1920\n",
							      i);
						goto scanned;
					} else {
						int known = 0;

						helper_switch_id_str(id, &known);
						if (!known) {
							u32 token;
							int tries = 0xb;
							int v = 0xffff;

							token = mdio_section_lock();
							mdio_section_write(token,
									   (int)i,
									   0,
									   0x9823);
							while ((u32)mdio_section_read(token,
										      (int)i,
										      0) &
							       0x8000) {
								if (--tries == 0) {
									v = 0xffff;
									break;
								}
								udelay(30);
							}
							if (tries)
								v = mdio_section_read(token,
										      (int)i,
										      1);
							mdio_section_unlock(token);
							if (v == 0x1920)
								mdio.phy_id[i] =
									0x10001920;
						}
					}
				} else {
					int known = 0;

					helper_switch_id_str(id, &known);
					if (!known)
						mdio.phy_id[i] = 0xffff0001;
				}
			}

scanned:
			if (mdio.phy_id[i] == 0)
				goto retry;

			found++;
			break;

retry:
			if (attempt)
				break;
			attempt = 1;
			base = MDIO_SCAN_CL45_BASE;
		}
	}

	if (!found) {
		alder_pr_err("mdio_scan_devices: no PHY found\n");
		return -ENODEV;
	}

	/* Run-length report of the probed addresses. */
	for (i = 0; i < MDIO_PHY_MAX; ) {
		int known = 0;
		const char *name;
		char range[16];
		u32 start = i, end, id_print, len;

		if (mdio.phy_id[i] == 0xffff ||
		    mdio.phy_id[i] == 0xdeadbeef) {
			i++;
			continue;
		}

		id = mdio.phy_id[i];
		end = i;
		do {
			if (id != mdio.phy_id[end])
				break;
			end++;
		} while (end != MDIO_PHY_MAX);

		name = helper_switch_id_str(id, &known);
		id_print = id;
		if (known) {
			if (id == 0x10001920)
				id_print = 0x1920;
			else if (id == 0xffff0001)
				id_print = 0;
		}

		len = end - start;
		if (len == 1)
			snprintf(range, sizeof(range), "0x%02x     ", start);
		else
			snprintf(range, sizeof(range), "0x%02x-0x%02x",
				 start, end - 1);

		alder_pr_info("PHY %s (%u): 0x%08x %s\n", range, len,
			      id_print, name ? name : "");
		i = end;
	}

	/* Manhattan PHY verification when mdio_addr_fixup() ran. */
	if (mdio.flags & 1) {
		int addr = mdio_mahattan_phy_addr;
		int start, stop;

		start = addr < 0 ? 0 : addr;
		stop = addr + 4;
		if (stop > MDIO_PHY_MAX)
			stop = MDIO_PHY_MAX;
		for (i = (u32)start; i < (u32)stop; i++) {
			if (mdio.phy_id[i] != 0x4dd180)
				alder_pr_err("mdio_check_fixup: phy %u expected 0x4dd180 (%s)\n",
					     i,
					     helper_switch_id_str(0x4dd180,
								  NULL));
		}

		start = addr + 4;
		if (start < 0)
			start = 0;
		stop = addr + 7;
		if (stop > MDIO_PHY_MAX)
			stop = MDIO_PHY_MAX;
		for (i = (u32)start; i < (u32)stop; i++) {
			if (mdio.phy_id[i] == 0x1a241cc7)
				continue;

			if (mdio.phy_id[i] == 0xffff ||
			    mdio.phy_id[i] == 0xdeadbeef)
				alder_pr_info("mdio_check_fixup: phy %u missing 0x1a241cc7\n",
					      i);
			else
				alder_pr_err("mdio_check_fixup: phy %u expected 0x1a241cc7 (%s)\n",
					     i,
					     helper_switch_id_str(0x1a241cc7,
								  NULL));
		}
	}

	return 0;
}

/* ======================================================================
 * MHT clock database (vendor .data+0x470, 64 x 0x38)
 *
 * WP3's alder_ssdk_mht.c implements the clock enable/assert/rate code and
 * calls FUN_00109f88()/0x109c50()/0x10a080()/0x10a178().  The vendor table
 * below was extracted from the alder_eth.ko .data section (all fields and
 * pointer arrays resolved through .rela.data), so the WP2/WP3 split is
 * data-exact.  Field layout:
 *	+0x00 s32  rate/mux register offset  (clock + 0xc800000)
 *	+0x04 u32  optional mux register offset (0: mux shares +0x00)
 *	+0x08 s32  gate/status register offset
 *	+0x0c u32  gate/assert bit mask  <- WP3's struct alder_mht_clk_desc
 *	+0x10 char *name
 *	+0x18 u64 *rates; +0x20 count
 *	+0x28 struct parent { u64 rate; s32 id; u32 mux; } *; +0x30 count
 * ====================================================================== */

struct alder_mht_clk_parent {
	u64	rate;
	s32	id;
	u32	mux;
};

struct alder_mht_clk_desc_v {
	s32		rate_base;
	u32		mux_base;
	s32		gate_base;
	u32		gate_mask;
	const char	*name;
	const u64	*rates;
	u32		nr_rates;
	u32		pad24;
	const struct alder_mht_clk_parent *parents;
	u32		nr_parents;
	u32		pad34;
};

static_assert(sizeof(struct alder_mht_clk_parent) == 0x10);
static_assert(sizeof(struct alder_mht_clk_desc_v) == 0x38);
static_assert(offsetof(struct alder_mht_clk_desc_v, gate_base) == 0x08);
static_assert(offsetof(struct alder_mht_clk_desc_v, gate_mask) == 0x0c);
static_assert(offsetof(struct alder_mht_clk_desc_v, name) == 0x10);
static_assert(offsetof(struct alder_mht_clk_desc_v, rates) == 0x18);
static_assert(offsetof(struct alder_mht_clk_desc_v, parents) == 0x28);

/* Generated from the vendor .data table at .data+0x470 (64 x 0x38). */
static const u64 mht_rates_0[] = { 312500000ULL };
static const u64 mht_rates_1[] = { 2500000ULL, 25000000ULL, 125000000ULL, 312500000ULL };
static const u64 mht_rates_2[] = { 2500000ULL, 25000000ULL, 125000000ULL, 312500000ULL, 78125000ULL };
static const u64 mht_rates_3[] = { 50000000ULL, 104160000ULL };
static const u64 mht_rates_4[] = { 25000000ULL };

static const struct alder_mht_clk_parent mht_parents_0[] = {
	{ 50000000ULL, 0, 0 },
	{ 312500000ULL, 6, 1 },
};
static const struct alder_mht_clk_parent mht_parents_1[] = {
	{ 50000000ULL, 0, 0 },
	{ 125000000ULL, 4, 2 },
	{ 312500000ULL, 4, 2 },
};
static const struct alder_mht_clk_parent mht_parents_2[] = {
	{ 50000000ULL, 0, 0 },
	{ 125000000ULL, 3, 1 },
	{ 125000000ULL, 4, 2 },
	{ 312500000ULL, 3, 1 },
	{ 312500000ULL, 4, 2 },
};
static const struct alder_mht_clk_parent mht_parents_3[] = {
	{ 50000000ULL, 0, 0 },
	{ 312500000ULL, 6, 6 },
	{ 312500000ULL, 5, 7 },
};
static const struct alder_mht_clk_parent mht_parents_4[] = {
	{ 50000000ULL, 0, 0 },
	{ 312500000ULL, 6, 6 },
};
static const struct alder_mht_clk_parent mht_parents_5[] = {
	{ 50000000ULL, 0, 0 },
	{ 125000000ULL, 1, 1 },
	{ 312500000ULL, 1, 1 },
	{ 312500000ULL, 6, 3 },
	{ 312500000ULL, 5, 7 },
};
static const struct alder_mht_clk_parent mht_parents_6[] = {
	{ 50000000ULL, 0, 0 },
	{ 125000000ULL, 2, 2 },
	{ 312500000ULL, 2, 2 },
	{ 312500000ULL, 6, 3 },
};
static const struct alder_mht_clk_parent mht_parents_7[] = {
	{ 50000000ULL, 0, 0 },
	{ 125000000ULL, 2, 2 },
	{ 312500000ULL, 2, 2 },
	{ 125000000ULL, 4, 7 },
	{ 312500000ULL, 4, 7 },
};
static const struct alder_mht_clk_parent mht_parents_8[] = {
	{ 50000000ULL, 0, 0 },
	{ 125000000ULL, 1, 1 },
	{ 125000000ULL, 2, 2 },
	{ 312500000ULL, 1, 1 },
	{ 312500000ULL, 2, 2 },
	{ 125000000ULL, 4, 7 },
	{ 312500000ULL, 4, 7 },
};
static const struct alder_mht_clk_parent mht_parents_9[] = {
	{ 50000000ULL, 0, 0 },
	{ 312500000ULL, 6, 2 },
};
static const struct alder_mht_clk_parent mht_parents_10[] = {
	{ 50000000ULL, 0, 0 },
};

static const struct alder_mht_clk_desc_v alder_mht_clk_table[] = {
	{ 4, 0, 8, 0x4, "mht_gcc_switch_core_clk", mht_rates_0, 1, 0, mht_parents_0, 2, 0 },
	{ 4, 0, 16, 0x4, "mht_gcc_apb_bridge_clk", mht_rates_0, 1, 0, mht_parents_0, 2, 0 },
	{ 24, 28, 32, 0x4, "mht_gcc_mac0_tx_clk", mht_rates_1, 4, 0, mht_parents_1, 3, 0 },
	{ 24, 28, 36, 0x4, "mht_gcc_mac0_tx_srds1_clk", mht_rates_1, 4, 0, mht_parents_1, 3, 0 },
	{ 44, 48, 52, 0x4, "mht_gcc_mac0_rx_clk", mht_rates_1, 4, 0, mht_parents_2, 5, 0 },
	{ 44, 48, 60, 0x4, "mht_gcc_mac0_rx_srds1_clk", mht_rates_1, 4, 0, mht_parents_2, 5, 0 },
	{ 68, 72, 80, 0x4, "mht_gcc_mac1_srds1_ch0_rx_clk", mht_rates_2, 5, 0, mht_parents_3, 3, 0 },
	{ 68, 72, 84, 0x4, "mht_gcc_mac1_tx_clk", mht_rates_2, 5, 0, mht_parents_3, 3, 0 },
	{ 68, 72, 88, 0x4, "mht_gcc_mac1_gephy0_tx_clk", mht_rates_2, 5, 0, mht_parents_3, 3, 0 },
	{ 68, 76, 92, 0x4, "mht_gcc_mac1_srds1_ch0_xgmii_rx_clk", mht_rates_2, 5, 0, mht_parents_3, 3, 0 },
	{ 100, 104, 112, 0x4, "mht_gcc_mac1_srds1_ch0_tx_clk", mht_rates_2, 5, 0, mht_parents_4, 2, 0 },
	{ 100, 104, 116, 0x4, "mht_gcc_mac1_rx_clk", mht_rates_2, 5, 0, mht_parents_4, 2, 0 },
	{ 100, 104, 120, 0x4, "mht_gcc_mac1_gephy0_rx_clk", mht_rates_2, 5, 0, mht_parents_4, 2, 0 },
	{ 100, 108, 124, 0x4, "mht_gcc_mac1_srds1_ch0_xgmii_tx_clk", mht_rates_2, 5, 0, mht_parents_4, 2, 0 },
	{ 132, 136, 144, 0x4, "mht_gcc_mac2_srds1_ch1_rx_clk", mht_rates_2, 5, 0, mht_parents_3, 3, 0 },
	{ 132, 136, 148, 0x4, "mht_gcc_mac2_tx_clk", mht_rates_2, 5, 0, mht_parents_3, 3, 0 },
	{ 132, 136, 152, 0x4, "mht_gcc_mac2_gephy1_tx_clk", mht_rates_2, 5, 0, mht_parents_3, 3, 0 },
	{ 132, 140, 156, 0x4, "mht_gcc_mac2_srds1_ch1_xgmii_rx_clk", mht_rates_2, 5, 0, mht_parents_3, 3, 0 },
	{ 164, 168, 176, 0x4, "mht_gcc_mac2_srds1_ch1_tx_clk", mht_rates_2, 5, 0, mht_parents_4, 2, 0 },
	{ 164, 168, 180, 0x4, "mht_gcc_mac2_rx_clk", mht_rates_2, 5, 0, mht_parents_4, 2, 0 },
	{ 164, 168, 184, 0x4, "mht_gcc_mac2_gephy1_rx_clk", mht_rates_2, 5, 0, mht_parents_4, 2, 0 },
	{ 164, 172, 188, 0x4, "mht_gcc_mac2_srds1_ch1_xgmii_tx_clk", mht_rates_2, 5, 0, mht_parents_4, 2, 0 },
	{ 196, 200, 208, 0x4, "mht_gcc_mac3_srds1_ch2_rx_clk", mht_rates_2, 5, 0, mht_parents_3, 3, 0 },
	{ 196, 200, 212, 0x4, "mht_gcc_mac3_tx_clk", mht_rates_2, 5, 0, mht_parents_3, 3, 0 },
	{ 196, 200, 216, 0x4, "mht_gcc_mac3_gephy2_tx_clk", mht_rates_2, 5, 0, mht_parents_3, 3, 0 },
	{ 196, 204, 220, 0x4, "mht_gcc_mac3_srds1_ch2_xgmii_rx_clk", mht_rates_2, 5, 0, mht_parents_3, 3, 0 },
	{ 228, 232, 240, 0x4, "mht_gcc_mac3_srds1_ch2_tx_clk", mht_rates_2, 5, 0, mht_parents_4, 2, 0 },
	{ 228, 232, 244, 0x4, "mht_gcc_mac3_rx_clk", mht_rates_2, 5, 0, mht_parents_4, 2, 0 },
	{ 228, 232, 248, 0x4, "mht_gcc_mac3_gephy2_rx_clk", mht_rates_2, 5, 0, mht_parents_4, 2, 0 },
	{ 228, 236, 252, 0x4, "mht_gcc_mac3_srds1_ch2_xgmii_tx_clk", mht_rates_2, 5, 0, mht_parents_4, 2, 0 },
	{ 260, 264, 272, 0x4, "mht_gcc_mac4_srds1_ch3_rx_clk", mht_rates_2, 5, 0, mht_parents_5, 5, 0 },
	{ 260, 264, 276, 0x4, "mht_gcc_mac4_tx_clk", mht_rates_2, 5, 0, mht_parents_5, 5, 0 },
	{ 260, 264, 280, 0x4, "mht_gcc_mac4_gephy3_tx_clk", mht_rates_2, 5, 0, mht_parents_5, 5, 0 },
	{ 260, 268, 284, 0x4, "mht_gcc_mac4_srds1_ch3_xgmii_rx_clk", mht_rates_2, 5, 0, mht_parents_5, 5, 0 },
	{ 292, 296, 304, 0x4, "mht_gcc_mac4_srds1_ch3_tx_clk", mht_rates_2, 5, 0, mht_parents_6, 4, 0 },
	{ 292, 296, 308, 0x4, "mht_gcc_mac4_rx_clk", mht_rates_2, 5, 0, mht_parents_6, 4, 0 },
	{ 292, 296, 312, 0x4, "mht_gcc_mac4_gephy3_rx_clk", mht_rates_2, 5, 0, mht_parents_6, 4, 0 },
	{ 292, 300, 316, 0x4, "mht_gcc_mac4_srds1_ch3_xgmii_tx_clk", mht_rates_2, 5, 0, mht_parents_6, 4, 0 },
	{ 324, 328, 332, 0x4, "mht_gcc_mac5_tx_clk", mht_rates_1, 4, 0, mht_parents_7, 5, 0 },
	{ 324, 328, 336, 0x4, "mht_gcc_mac5_tx_srds0_clk", mht_rates_1, 4, 0, mht_parents_7, 5, 0 },
	{ 344, 348, 352, 0x4, "mht_gcc_mac5_rx_clk", mht_rates_1, 4, 0, mht_parents_8, 7, 0 },
	{ 344, 348, 356, 0x4, "mht_gcc_mac5_rx_srds0_clk", mht_rates_1, 4, 0, mht_parents_8, 7, 0 },
	{ 364, 0, 368, 0x4, "mht_gcc_ahb_clk", mht_rates_3, 2, 0, mht_parents_9, 2, 0 },
	{ 364, 0, 372, 0x4, "mht_gcc_sec_ctrl_ahb_clk", mht_rates_3, 2, 0, mht_parents_9, 2, 0 },
	{ 364, 0, 376, 0x4, "mht_gcc_tlmm_clk", mht_rates_3, 2, 0, mht_parents_9, 2, 0 },
	{ 364, 0, 400, 0x4, "mht_gcc_tlmm_ahb_clk", mht_rates_3, 2, 0, mht_parents_9, 2, 0 },
	{ 364, 0, 404, 0x4, "mht_gcc_cnoc_ahb_clk", mht_rates_3, 2, 0, mht_parents_9, 2, 0 },
	{ 364, 0, 408, 0x4, "mht_gcc_mdio_ahb_clk", mht_rates_3, 2, 0, mht_parents_9, 2, 0 },
	{ 364, 0, 412, 0x4, "mht_gcc_mdio_master_ahb_clk", mht_rates_3, 2, 0, mht_parents_9, 2, 0 },
	{ 420, 0, 424, 0x4, "mht_gcc_srds0_sys_clk", mht_rates_4, 1, 0, mht_parents_10, 1, 0 },
	{ 420, 0, 428, 0x4, "mht_gcc_srds1_sys_clk", mht_rates_4, 1, 0, mht_parents_10, 1, 0 },
	{ 420, 0, 432, 0x4, "mht_gcc_gephy0_sys_clk", mht_rates_4, 1, 0, mht_parents_10, 1, 0 },
	{ 420, 0, 436, 0x4, "mht_gcc_gephy1_sys_clk", mht_rates_4, 1, 0, mht_parents_10, 1, 0 },
	{ 420, 0, 440, 0x4, "mht_gcc_gephy2_sys_clk", mht_rates_4, 1, 0, mht_parents_10, 1, 0 },
	{ 420, 0, 444, 0x4, "mht_gcc_gephy3_sys_clk", mht_rates_4, 1, 0, mht_parents_10, 1, 0 },
	{ 452, 0, 456, 0x4, "mht_gcc_sec_ctrl_clk", mht_rates_4, 1, 0, mht_parents_10, 1, 0 },
	{ 452, 0, 464, 0x4, "mht_gcc_sec_ctrl_sense_clk", mht_rates_4, 1, 0, mht_parents_10, 1, 0 },
	{ 0, 0, 772, 0x1, "mht_gephy_p0_mdc_sw_rst", NULL, 0, 0, NULL, 0, 0 },
	{ 0, 0, 772, 0x2, "mht_gephy_p1_mdc_sw_rst", NULL, 0, 0, NULL, 0, 0 },
	{ 0, 0, 772, 0x4, "mht_gephy_p2_mdc_sw_rst", NULL, 0, 0, NULL, 0, 0 },
	{ 0, 0, 772, 0x8, "mht_gephy_p3_mdc_sw_rst", NULL, 0, 0, NULL, 0, 0 },
	{ 0, 0, 772, 0x10, "mht_gephy_dsp_hw_rst", NULL, 0, 0, NULL, 0, 0 },
	{ 0, 0, 776, 0x1, "mht_gcc_global_rst", NULL, 0, 0, NULL, 0, 0 },
	{ 0, 0, 780, 0x1, "mht_uniphy_xpcs_rst", NULL, 0, 0, NULL, 0, 0 },
};
static const unsigned int alder_mht_clk_table_size = 64;

/*
 * Vendor .bss DAT_0013ddd8..DAT_0013ddf0: the four default parent rates.
 * The vendor's ssdk_mht_gcc_clock_init() lazily fills them with 312.5 MHz;
 * WP3 keeps its own copy, so treat a zero entry as 312.5 MHz here.
 */
static u64 alder_mht_parent_rate[4];
#define ALDER_MHT_DEFAULT_PARENT_RATE	312500000ULL

/* FUN_00109ff8: set bit0 of @addr and poll for self-clear (1000 x 1 us). */
static int alder_mht_clk_update(u32 addr)
{
	int ret, tries = 1000;
	u32 val;

	ret = qca_mht_mii_read(addr, &val);
	if (!ret) {
		val |= 1;
		qca_mht_mii_write(addr, val);
		do {
			ret = qca_mht_mii_read(addr, &val);
			if (ret)
				break;
			if (!(val & 1))
				return 0;
			udelay(1);
		} while (--tries);
	}

	alder_pr_err("ssdk_mht_clk_update\n");

	return -1;
}

/* 0x109f88: descriptor lookup by (prefix) name. */
void *FUN_00109f88(const char *name)
{
	size_t len = strlen(name);
	unsigned int i;

	for (i = 0; i < ARRAY_SIZE(alder_mht_clk_table); i++) {
		if (!strncmp(name, alder_mht_clk_table[i].name, len))
			return (void *)&alder_mht_clk_table[i];
	}

	return NULL;
}

/*
 * 0x109c50: build the per-port clock-name list used by
 * ssdk_mht_port_clk_reset()/ssdk_mht_port_clk_en_set().
 * clk_type bits: 4 = MAC tx/rx pair, 2 = SERDES/xgmii group, 1 = gephy pair.
 */
int FUN_00109c50(u32 port, u32 clk_type, const char **out)
{
	const char **p = out;
	const char *n1, *n2;

	if (port == 5) {
		if (clk_type & 4) {
			p = out + 2;
			out[0] = "mht_gcc_mac5_tx_clk";
			out[1] = "mht_gcc_mac5_rx_clk";
		}
		if (!(clk_type & 2))
			return 0;
		n1 = "mht_gcc_mac5_tx_srds0_clk";
		n2 = "mht_gcc_mac5_rx_srds0_clk";
	} else if (port > 5) {
		alder_pr_err("ssdk_mht_clk_ids_get: bad port %u\n", port);
		return -1;
	} else if (port == 4) {
		if (clk_type & 4) {
			p = out + 2;
			out[0] = "mht_gcc_mac4_tx_clk";
			out[1] = "mht_gcc_mac4_rx_clk";
		}
		if (clk_type & 2) {
			const char **q = p;

			p = q + 4;
			q[0] = "mht_gcc_mac4_srds1_ch3_rx_clk";
			q[1] = "mht_gcc_mac4_srds1_ch3_tx_clk";
			q[2] = "mht_gcc_mac4_srds1_ch3_xgmii_rx_clk";
			q[3] = "mht_gcc_mac4_srds1_ch3_xgmii_tx_clk";
		}
		if (!(clk_type & 1))
			return 0;
		n1 = "mht_gcc_mac4_gephy3_tx_clk";
		n2 = "mht_gcc_mac4_gephy3_rx_clk";
	} else if (port == 3) {
		if (clk_type & 4) {
			p = out + 2;
			out[0] = "mht_gcc_mac3_tx_clk";
			out[1] = "mht_gcc_mac3_rx_clk";
		}
		if (clk_type & 2) {
			const char **q = p;

			p = q + 4;
			q[0] = "mht_gcc_mac3_srds1_ch2_rx_clk";
			q[1] = "mht_gcc_mac3_srds1_ch2_tx_clk";
			q[2] = "mht_gcc_mac3_srds1_ch2_xgmii_rx_clk";
			q[3] = "mht_gcc_mac3_srds1_ch2_xgmii_tx_clk";
		}
		if (!(clk_type & 1))
			return 0;
		n1 = "mht_gcc_mac3_gephy2_tx_clk";
		n2 = "mht_gcc_mac3_gephy2_rx_clk";
	} else if (port == 2) {
		if (clk_type & 4) {
			p = out + 2;
			out[0] = "mht_gcc_mac2_tx_clk";
			out[1] = "mht_gcc_mac2_rx_clk";
		}
		if (clk_type & 2) {
			const char **q = p;

			p = q + 4;
			q[0] = "mht_gcc_mac2_srds1_ch1_rx_clk";
			q[1] = "mht_gcc_mac2_srds1_ch1_tx_clk";
			q[2] = "mht_gcc_mac2_srds1_ch1_xgmii_rx_clk";
			q[3] = "mht_gcc_mac2_srds1_ch1_xgmii_tx_clk";
		}
		if (!(clk_type & 1))
			return 0;
		n1 = "mht_gcc_mac2_gephy1_tx_clk";
		n2 = "mht_gcc_mac2_gephy1_rx_clk";
	} else if (port == 0) {
		if (clk_type & 4) {
			p = out + 2;
			out[0] = "mht_gcc_mac0_tx_clk";
			out[1] = "mht_gcc_mac0_rx_clk";
		}
		if (!(clk_type & 2))
			return 0;
		n1 = "mht_gcc_mac0_tx_srds1_clk";
		n2 = "mht_gcc_mac0_rx_srds1_clk";
	} else {
		if (clk_type & 4) {
			p = out + 2;
			out[0] = "mht_gcc_mac1_tx_clk";
			out[1] = "mht_gcc_mac1_rx_clk";
		}
		if (clk_type & 2) {
			const char **q = p;

			p = q + 4;
			q[0] = "mht_gcc_mac1_srds1_ch0_rx_clk";
			q[1] = "mht_gcc_mac1_srds1_ch0_tx_clk";
			q[2] = "mht_gcc_mac1_srds1_ch0_xgmii_rx_clk";
			q[3] = "mht_gcc_mac1_srds1_ch0_xgmii_tx_clk";
		}
		if (!(clk_type & 1))
			return 0;
		n1 = "mht_gcc_mac1_gephy0_tx_clk";
		n2 = "mht_gcc_mac1_gephy0_rx_clk";
	}

	p[0] = n1;
	p[1] = n2;

	return 0;
}

/* 0x10a080: select the parent/mux value for a clock. */
void FUN_0010a080(const char *name, int parent)
{
	const struct alder_mht_clk_desc_v *d = FUN_00109f88(name);
	const struct alder_mht_clk_parent *p = NULL;
	u32 i, addr, val;
	int ret;

	if (!d) {
		alder_pr_err("ssdk_mht_clk_parent_set: %s not found\n", name);
		return;
	}

	for (i = 0; i < d->nr_parents; i++) {
		if (d->parents[i].id == parent) {
			p = &d->parents[i];
			break;
		}
	}
	if (!p) {
		alder_pr_err("ssdk_mht_clk_parent_set: %s parent %d not found\n",
			     name, parent);
		return;
	}

	addr = (u32)(0xc800000 + d->rate_base);
	ret = qca_mht_mii_read(addr, &val);
	if (ret)
		return;

	if (((val >> 8) & 7) != p->mux) {
		val = (val & 0xfffff8ff) | (p->mux << 8);
		qca_mht_mii_write(addr, val);
		alder_mht_clk_update((u32)(0xc7ffffc + d->rate_base));
	}
}

/*
 * 0x10a178: set a clock rate.  The rate must be in the descriptor's rate
 * table; the divider is computed from the current parent's rate and the
 * mux is reprogrammed when the descriptor has a separate mux register.
 */
int FUN_0010a178(const char *name, u32 rate)
{
	const struct alder_mht_clk_desc_v *d = FUN_00109f88(name);
	const struct alder_mht_clk_parent *p = NULL;
	u64 parent_rate, div;
	u32 i, addr, mux_addr, val, mux;
	int ret;

	if (!d) {
		alder_pr_err("ssdk_mht_clk_rate_set: %s not found\n", name);
		return -1;
	}

	for (i = 0; i < d->nr_rates; i++) {
		if (d->rates[i] == rate)
			break;
	}
	if (i == d->nr_rates) {
		alder_pr_err("ssdk_mht_clk_rate_set: %s rate %u not supported\n",
			     name, rate);
		return -1;
	}

	addr = (u32)(0xc800000 + d->rate_base);
	mux_addr = d->mux_base ? (u32)(0xc800000 + d->mux_base) : 0;

	ret = qca_mht_mii_read(addr, &val);
	if (ret)
		return -1;

	mux = (val >> 8) & 7;
	for (i = 0; i < d->nr_parents; i++) {
		if (d->parents[i].mux == mux) {
			p = &d->parents[i];
			break;
		}
	}
	if (!p) {
		alder_pr_err("ssdk_mht_clk_rate_set: %s mux %u has no parent\n",
			     name, mux);
		return -1;
	}

	if ((u32)(p->id - 1) < 4) {
		parent_rate = alder_mht_parent_rate[p->id - 1];
		if (!parent_rate)
			parent_rate = ALDER_MHT_DEFAULT_PARENT_RATE;
	} else {
		parent_rate = p->rate;
	}
	if (!parent_rate) {
		alder_pr_err("ssdk_mht_clk_rate_set: %s parent rate is zero\n",
			     name);
		return -1;
	}

	if (rate == 78125000) {
		if (parent_rate != ALDER_MHT_DEFAULT_PARENT_RATE) {
			alder_pr_err("ssdk_mht_clk_rate_set: %s bad parent %llu\n",
				     name, parent_rate);
			return -1;
		}
		div = 0;
		mux = 3;
		if (!mux_addr) {
			alder_pr_err("ssdk_mht_clk_rate_set: %s has no mux reg\n",
				     name);
			return -1;
		}
	} else {
		div = ((parent_rate << 1) / rate) - 1;
		if (div > 0x1f) {
			parent_rate /= 10;
			mux = 9;
			div = ((parent_rate << 1) / rate) - 1;
			if (!mux_addr) {
				alder_pr_err("ssdk_mht_clk_rate_set: %s has no mux reg\n",
					     name);
				return -1;
			}
		} else {
			if (!mux_addr)
				goto write_div;
			mux = 0;
		}
	}

	qca_mht_mii_update(mux_addr, 0xf, mux);

write_div:
	val = (val & 0xffffffe0) | (u32)div;
	qca_mht_mii_write(addr, val);

	return alder_mht_clk_update((u32)(0xc7ffffc + d->rate_base));
}
