// SPDX-License-Identifier: GPL-2.0
/*
 * phy_i2c_gpio.c - bit-banged/expander i2c helpers of phy_helper.ko.
 *
 * Vendor functions (Ghidra addresses):
 *   0x103418 atomic and-not helper         0x103430 atomic or helper
 *   0x103448 i2c_sfp_reset                 0x103468 expander register read
 *   0x103520 i2c_gpio_get                  0x1035e8 two-byte i2c send
 *   0x1036c8 i2c_sfp_set                   0x103710 expander register write
 *   0x1037a0 i2c_gpio_set                  0x103848 i2c_gpio_config
 *   0x1038e8 i2c_gpio_init                 0x103980 write offset + read
 *   0x103ac0 read-with-retries             0x103b1c i2c_sfp_try_get
 *   0x103ce8 indirect phy read             0x103d18 indirect phy modify
 *
 * The vendor's expander is a PCA9555-compatible device reached through a
 * regular i2c adapter: registers 0/1 input ports, 2/3 output ports, 4/5
 * config A and 6/7 config B (a set bit means "input").  The legacy
 * i2c_smbus_* calls and the hand-built i2c_client are replaced with plain
 * i2c_msg transfers against a real adapter, which is functionally
 * equivalent and avoids the 5.6.3 private i2c_client layout.
 */
#include <linux/i2c.h>
#include <linux/mutex.h>
#include <linux/jiffies.h>
#include <linux/delay.h>
#include <linux/err.h>
#include "phy_sfp.h"

static DEFINE_MUTEX(phy_i2c_gpio_lock);

#define PHY_I2C_GPIO_REFRESH	5	/* jiffies */

/* Vendor 0x103418: *p &= ~mask done with an atomic read-modify-write. */
static __maybe_unused void phy_i2c_atomic_andnot(unsigned long *p,
						 unsigned long mask)
{
	atomic_long_andnot(mask, (atomic_long_t *)p);
}

/* Vendor 0x103430: *p |= mask. */
static __maybe_unused void phy_i2c_atomic_or(unsigned long *p,
					     unsigned long mask)
{
	atomic_long_or(mask, (atomic_long_t *)p);
}

/* ---------------------------------------------------- expander transfers */

/*
 * Vendor 0x103468: read one expander register.  Returns the byte value or
 * 0 on any error (the vendor collapses errors onto 0 as well).
 */
static u8 phy_i2c_expander_read_reg(struct phy_i2c_gpio *g, u8 reg)
{
	struct i2c_adapter *adap;
	struct i2c_msg msgs[2];
	u8 val = 0;
	int ret;

	adap = i2c_get_adapter(g->adapter_nr);
	if (!adap) {
		pr_err_ratelimited("phy_helper: i2c_helper: could not get adapter %u\n",
				   g->adapter_nr);
		return 0;
	}

	msgs[0].addr = g->address >> 1;
	msgs[0].flags = 0;
	msgs[0].len = 1;
	msgs[0].buf = &reg;
	msgs[1].addr = g->address >> 1;
	msgs[1].flags = I2C_M_RD;
	msgs[1].len = 1;
	msgs[1].buf = &val;

	ret = i2c_transfer(adap, msgs, ARRAY_SIZE(msgs));
	i2c_put_adapter(adap);
	if (ret != ARRAY_SIZE(msgs)) {
		pr_err_ratelimited("phy_helper: i2c_master_read addr:%x %d\n",
				   g->address, ret);
		return 0;
	}
	return val;
}

/* Vendor 0x103710: write one expander register. */
static void phy_i2c_expander_write_reg(struct phy_i2c_gpio *g, u8 reg, u8 val)
{
	struct i2c_adapter *adap;
	struct i2c_msg msg;
	u8 buf[2] = { reg, val };
	int ret;

	adap = i2c_get_adapter(g->adapter_nr);
	if (!adap) {
		pr_err_ratelimited("phy_helper: i2c_helper: could not get adapter %u\n",
				   g->adapter_nr);
		return;
	}

	msg.addr = g->address >> 1;
	msg.flags = 0;
	msg.len = sizeof(buf);
	msg.buf = buf;
	ret = i2c_transfer(adap, &msg, 1);
	i2c_put_adapter(adap);
	if (ret < 0)
		pr_err_ratelimited("phy_helper: i2c_master_send1 addr:%x %d\n",
				   g->address, ret);
}

/*
 * Vendor 0x1035e8: send two bytes to the fixed SFP write address 0x51.
 * The vendor builds a throw-away i2c_client with addr = 0x51; a plain
 * i2c_msg is equivalent.
 */
static int phy_i2c_send2(u32 adapter_nr, u8 b0, u8 b1)
{
	struct i2c_adapter *adap;
	struct i2c_msg msg;
	u8 buf[2] = { b0, b1 };
	int ret;

	adap = i2c_get_adapter(adapter_nr);
	if (!adap) {
		pr_err_ratelimited("phy_helper: i2c_helper: could not get adapter %u\n",
				   adapter_nr);
		return -ENODEV;
	}
	msg.addr = 0x51;
	msg.flags = 0;
	msg.len = sizeof(buf);
	msg.buf = buf;
	ret = i2c_transfer(adap, &msg, 1);
	i2c_put_adapter(adap);
	if (ret != 1)
		pr_err_ratelimited("phy_helper: i2c_master_send adap:%u addr:%x off:%u len:%u %d\n",
				   adapter_nr, 0xa2, (u32)b0, 2, ret);
	return ret == 1 ? 0 : -EIO;
}

/* ------------------------------------------------------- exported GPIO */

/* Vendor 0x1038e8 */
void i2c_gpio_init(void *cfg, u32 arg1, u32 arg2)
{
	struct phy_i2c_gpio *g = cfg;
	int i;

	if (!g)
		return;

	mutex_lock(&phy_i2c_gpio_lock);
	g->adapter_nr = arg1;
	g->address = arg2;
	memset(g->in, 0, sizeof(g->in));
	memset(g->out, 0, sizeof(g->out));
	memset(g->config_a, 0, sizeof(g->config_a));
	memset(g->config_b, 0, sizeof(g->config_b));
	g->stamp = 0;
	g->config_b[0] = 0xff;
	g->config_b[1] = 0xff;
	for (i = 0; i < 6; i++) {
		const u8 *src;

		switch (i) {
		case 0: src = &g->out[0]; break;
		case 1: src = &g->out[1]; break;
		case 2: src = &g->config_a[0]; break;
		case 3: src = &g->config_a[1]; break;
		case 4: src = &g->config_b[0]; break;
		default: src = &g->config_b[1]; break;
		}
		phy_i2c_expander_write_reg(g, 2 + i, *src);
	}
	mutex_unlock(&phy_i2c_gpio_lock);
}
EXPORT_SYMBOL(i2c_gpio_init);

/* Vendor 0x103848 */
void i2c_gpio_config(struct device *dev, u32 line, unsigned long flags,
		     u32 arg)
{
	struct phy_i2c_gpio *g = (struct phy_i2c_gpio *)dev;
	u32 idx = (line >> 3) & 1;
	u8 bit = BIT(line & 7);

	if (!g)
		return;

	mutex_lock(&phy_i2c_gpio_lock);
	if (flags & 1)
		g->config_b[idx] |= bit;
	else
		g->config_b[idx] &= ~bit;
	if (arg & 1)
		g->config_a[idx] |= bit;
	else
		g->config_a[idx] &= ~bit;
	phy_i2c_expander_write_reg(g, idx + 4, g->config_a[idx]);
	phy_i2c_expander_write_reg(g, idx + 6, g->config_b[idx]);
	mutex_unlock(&phy_i2c_gpio_lock);
}
EXPORT_SYMBOL(i2c_gpio_config);

/* Vendor 0x1037a0 */
void i2c_gpio_set(struct device *dev, unsigned long line, u32 value)
{
	struct phy_i2c_gpio *g = (struct phy_i2c_gpio *)dev;
	u32 idx = (line >> 3) & 1;
	u8 bit = BIT(line & 7);

	if (!g)
		return;

	if (g->config_b[idx] & bit) {
		/* Vendor BUG()s here; keep the box alive instead. */
		pr_err("phy_helper: i2c_gpio_set: %u not output\n", bit);
		return;
	}

	mutex_lock(&phy_i2c_gpio_lock);
	if (value & 1)
		g->out[idx] |= bit;
	else
		g->out[idx] &= ~bit;
	phy_i2c_expander_write_reg(g, idx + 2, g->out[idx]);
	mutex_unlock(&phy_i2c_gpio_lock);
}
EXPORT_SYMBOL(i2c_gpio_set);

/* Vendor 0x103520 */
bool i2c_gpio_get(struct device *dev, u32 line)
{
	struct phy_i2c_gpio *g = (struct phy_i2c_gpio *)dev;
	u32 idx = (line >> 3) & 1;
	u8 bit = BIT(line & 7);
	u8 v;

	if (!g)
		return false;

	if (!(g->config_b[idx] & bit)) {
		pr_err("phy_helper: i2c_gpio_set: %u not input\n", bit);
		return false;
	}

	if (g->stamp == 0 || time_after(jiffies, g->stamp + PHY_I2C_GPIO_REFRESH)) {
		mutex_lock(&phy_i2c_gpio_lock);
		g->in[0] = phy_i2c_expander_read_reg(g, 0);
		g->in[1] = phy_i2c_expander_read_reg(g, 1);
		mutex_unlock(&phy_i2c_gpio_lock);
		g->stamp = jiffies;
	}
	v = g->in[idx];
	return !!(v & bit);
}
EXPORT_SYMBOL(i2c_gpio_get);

/* -------------------------------------------------------- SFP EEPROM IO */

/* Vendor 0x103448 */
void i2c_sfp_reset(void *sfp)
{
	struct phy_i2c_sfp *s = sfp;

	if (!s)
		return;
	memset(s->eeprom, 0, sizeof(s->eeprom));
	s->valid = 0;
}
EXPORT_SYMBOL(i2c_sfp_reset);

/* Vendor 0x1036c8 */
void i2c_sfp_set(struct device *dev, u8 *buf, u32 len)
{
	struct phy_i2c_sfp *s = (struct phy_i2c_sfp *)dev;

	if (!s || !buf)
		return;
	mutex_lock(&phy_i2c_gpio_lock);
	phy_i2c_send2(s->adapter_nr, buf[0], (u8)len);
	mutex_unlock(&phy_i2c_gpio_lock);
}
EXPORT_SYMBOL(i2c_sfp_set);

/*
 * Vendor 0x103980: write the EEPROM offset byte and read len bytes.
 * Returns true on success (the vendor returns 1 on success, 0 on error).
 */
static bool phy_i2c_sfp_read_raw(u32 adapter_nr, u16 addr8, void *buf,
				 u8 off, u32 len)
{
	struct i2c_adapter *adap;
	struct i2c_msg msgs[2];
	int ret;

	adap = i2c_get_adapter(adapter_nr);
	if (!adap) {
		pr_err_ratelimited("phy_helper: i2c_helper: could not get adapter %u\n",
				   adapter_nr);
		return false;
	}

	msgs[0].addr = addr8 >> 1;
	msgs[0].flags = 0;
	msgs[0].len = 1;
	msgs[0].buf = &off;
	msgs[1].addr = addr8 >> 1;
	msgs[1].flags = I2C_M_RD;
	msgs[1].len = len;
	msgs[1].buf = buf;

	ret = i2c_transfer(adap, msgs, ARRAY_SIZE(msgs));
	i2c_put_adapter(adap);
	if (ret != ARRAY_SIZE(msgs)) {
		pr_err_ratelimited("phy_helper: i2c_master_recv adap:%u addr:%x off:%u len:%u %d\n",
				   adapter_nr, addr8, off, len, ret);
		return false;
	}
	return true;
}

/* Vendor 0x103ac0: retry a read until success or attempts exhausted. */
static bool phy_i2c_sfp_read_retry(u32 adapter_nr, u16 addr8, void *buf,
				   u8 off, u32 len, u32 attempts)
{
	u32 i;

	for (i = 0; i < attempts; i++) {
		if (phy_i2c_sfp_read_raw(adapter_nr, addr8, buf, off, len))
			return true;
	}
	return false;
}

static bool phy_i2c_sfp_a0_checksum(const u8 *cache)
{
	u8 sum = 0;
	int i;

	for (i = 0; i < 0x3f; i++)
		sum += cache[i];
	if (cache[0x3f] != sum)
		return false;
	sum = 0;
	for (i = 0x40; i < 0x5f; i++)
		sum += cache[i];
	return cache[0x5f] == sum;
}

/*
 * Vendor 0x103b1c.
 *
 * NOTE: the frozen prototype names the last three arguments
 * (addr, reg, len); the vendor uses them as (offset, length, retries).
 * The buffer is treated as a 0x100-byte SFP EEPROM image, exactly like the
 * vendor (it memsets/memcpys 0x100 bytes regardless of the length
 * argument).
 */
void i2c_sfp_try_get(void *adapter, void *buf, u16 addr, u16 reg, u32 len)
{
	struct phy_i2c_sfp *s = adapter;
	u32 off = addr;
	u32 n = reg;
	u32 attempts = len;
	u32 chunk;

	if (!s || !buf)
		return;

	mutex_lock(&phy_i2c_gpio_lock);

	if (!(s->valid & 1)) {
		if (!phy_i2c_sfp_read_retry(s->adapter_nr, 0xa0, s->eeprom, 0,
					    0x80, attempts))
			goto zero;

		if (!phy_i2c_sfp_a0_checksum(s->eeprom))
			goto copy;

		s->valid |= 1;
		if (s->eeprom[0x5c] & 0x40) {
			if (!phy_i2c_sfp_read_retry(s->adapter_nr, 0xa2,
						    s->eeprom + 0x80, 0, 0x80,
						    attempts))
				goto zero;
		}
		goto copy;
	}

	if ((n == 0x100 && off == 0) || n == 0) {
		if (s->eeprom[0x5c] & 0x40)
			phy_i2c_sfp_read_retry(s->adapter_nr, 0xa2,
					       s->eeprom + 0xb8, 0x38, 0x3e,
					       attempts);
		goto copy;
	}

	if (off < 0x80) {
		chunk = min_t(u32, 0x80 - off, n);
		if (!phy_i2c_sfp_read_retry(s->adapter_nr, 0xa0,
					    s->eeprom + off, off, chunk,
					    attempts))
			goto zero;
		n -= chunk;
		off += chunk;
	}

	if (off >= 0x81 && off <= 0xff && n) {
		u32 a2off = off - 0x80;
		u32 lim = 0x80 - a2off;

		chunk = min_t(u32, lim, n);
		if (!phy_i2c_sfp_read_retry(s->adapter_nr, 0xa2,
					    s->eeprom + off, a2off, chunk,
					    attempts))
			goto zero;
	}

copy:
	memcpy(buf, s->eeprom, 0x100);
	mutex_unlock(&phy_i2c_gpio_lock);
	return;

zero:
	memset(buf, 0, 0x100);
	mutex_unlock(&phy_i2c_gpio_lock);
}
EXPORT_SYMBOL(i2c_sfp_try_get);

/* --------------------------------------- indirect PHY register access */

/*
 * Vendor 0x103ce8 / 0x103d18.  These access an indirect register pair
 * through clause-22 registers 0x1d/0x1e; no in-module caller survives, but
 * they are part of the vendor cluster and kept for completeness.
 */
static __maybe_unused u16 phy_i2c_indirect_read(struct phy *phy, u16 reg)
{
	phy_cl22_wr(phy, 0x1d, reg);
	return phy_cl22_rd(phy, 0x1e);
}

static __maybe_unused void phy_i2c_indirect_mod(struct phy *phy, u16 reg,
						u16 clear, u16 set)
{
	u16 old = phy_i2c_indirect_read(phy, reg);
	u16 new = (old | set) & ~clear;

	if (old == new)
		return;
	phy_cl22_wr(phy, 0x1d, reg);
	phy_cl22_wr(phy, 0x1e, new);
}
