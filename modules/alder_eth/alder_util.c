// SPDX-License-Identifier: GPL-2.0
/*
 * alder_util.c - vendor helper_* functions (util cluster, WP1).
 *
 * Ported from Ghidra pseudocode:
 *	helper_vstrcat		0x100390
 *	helper_strcat		0x100418
 *	helper_switch_id_str	0x100464
 *	helper_port_config_str	0x1004e8
 *	helper_str_rtrim	0x100568
 *	helper_gpio_reset	0x1005a8
 *	helper_get_boottime_mks	0x100658
 *	helper_request_mem_region 0x100674
 *	helper_dump_regs	0x1006d0
 */
#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/slab.h>
#include <linux/string.h>
#include <linux/gpio.h>
#include <linux/gpio/consumer.h>
#include <linux/delay.h>
#include <linux/ktime.h>
#include <linux/timekeeping.h>
#include <linux/ioport.h>

#include "alder_eth.h"

/* ------------------------------------------------------------------ vstrcat */

char *helper_vstrcat(char *buf, int *remaining, const char *fmt, va_list ap)
{
	int ret, old;
	size_t len;

	if (!buf)
		return NULL;
	if (*remaining == 0)
		return NULL;
	if (!fmt || !*fmt)
		return buf;

	old = *remaining;
	ret = vsnprintf(buf, old, fmt, ap);
	if (ret >= 0 && ret < old) {
		len = strlen(buf);
		*remaining = old - (int)len;
		return buf + len;
	}

	*remaining = 0;
	return NULL;
}

char *helper_strcat(char *buf, int *remaining, const char *fmt, ...)
{
	va_list ap;
	char *ret;

	va_start(ap, fmt);
	ret = helper_vstrcat(buf, remaining, fmt, ap);
	va_end(ap);
	return ret;
}

/* --------------------------------------------------------- switch id table */

/*
 * Vendor table at .rodata+0x0, 36 rows of 16 bytes:
 *	+0x00 u32 id
 *	+0x08 const char *name
 * This is the PHY/switch identification table used by MDIO scan diagnostics.
 */
struct alder_switch_id {
	u32		id;
	const char	*name;
};

static const struct alder_switch_id alder_switch_ids[] = {
	{ 0x004dd076, "QCA8030 PHY" },
	{ 0x004dd074, "QCA8033 PHY" },
	{ 0x004dd072, "QCA8035 PHY" },
	{ 0x004dd0b0, "qca8075 PHY Malibu 5-port v1.0" },
	{ 0x004dd0b1, "qca8075 PHY Malibu 5-port v1.1" },
	{ 0x004dd0b2, "qca8072 PHY Malibu 2-port v1.1" },
	{ 0x004dd100, "qca8081 PHY" },
	{ 0x004dd101, "qca8081 PHY v1.1 NAPA" },
	{ 0x004dd180, "Qualcomm Manhattan Port" },
	{ 0x1a241cc7, "Qualcomm Manhattan SerDes" },
	{ 0xffff0001, "Qualcomm Manhattan Switch" },
	{ 0x004dd1c0, "Qualcomm QCA8112 PHY" },
	{ 0x03a1b4e2, "Aquanta PHY 107" },
	{ 0x03a1b4f2, "Aquanta PHY 108" },
	{ 0x03a1b502, "Aquanta PHY 109" },
	{ 0x03a1b610, "Aquanta PHY 111" },
	{ 0x03a1b612, "Aquanta PHY 111B0" },
	{ 0x03a1b660, "Aquanta PHY 112" },
	{ 0x03a1b792, "Aquanta PHY 112C" },
	{ 0x31c31c10, "Aquanta PHY 113C A0" },
	{ 0x31c31c11, "Aquanta PHY 113C A1" },
	{ 0x31c31c12, "Aquanta PHY 113C B0" },
	{ 0x31c31c13, "Aquanta PHY 113C B1" },
	{ 0x004dd033, "F1V1 PHY" },
	{ 0x004dd034, "F1V2 PHY" },
	{ 0x004dd035, "F1V3 PHY" },
	{ 0x004dd036, "F1V4 PHY (QCA8337_PHY?)" },
	{ 0x004dd042, "F2V1 PHY" },
	{ 0x004dd082, "PHY 805XV2" },
	{ 0x004dd081, "PHY 805XV1" },
	{ 0x03a29461, "PHY EN8801 (Airoha)" },
	{ 0x1a750000, "PHY EN8801 (Airoha) additional?" },
	{ 0x00001920, "88e6191x Amethyst Switch (single-chip mode)" },
	{ 0x10001920, "88e6191x Amethyst Switch (multi-chip mode)" },
	{ 0x002b0bf4, "CUX3610 10G PHY" },
	{ 0x0000ffff, "(empty)" },
};

static char alder_switch_id_scratch[32];

const char *helper_switch_id_str(u32 id, int *found)
{
	unsigned int i;

	if (found)
		*found = 0;

	for (i = 0; i < ARRAY_SIZE(alder_switch_ids); i++) {
		if (alder_switch_ids[i].id == id) {
			if (found)
				*found = 1;
			return alder_switch_ids[i].name;
		}
	}

	snprintf(alder_switch_id_scratch, sizeof(alder_switch_id_scratch),
		 "Unknown (0x%08x)", id);
	return alder_switch_id_scratch;
}

/* ------------------------------------------------------ port config string */

/*
 * Vendor table at .rodata+0x240, 12 x 16-byte rows: {u16 mask, ..., char *}.
 * The result is a semicolon-separated list of the set configuration names.
 */
struct alder_port_cfg_name {
	u16		mask;
	const char	*name;
};

static const struct alder_port_cfg_name alder_port_cfg_names[] = {
	{ 0x0001, "sfp+" },
	{ 0x0002, "sfp" },
	{ 0x0004, "combo" },
	{ 0x0008, "plc" },
	{ 0x0010, "RGMII" },
	{ 0x0040, "qsfpp" },
	{ 0x0080, "sfp28" },
	{ 0x0100, "hidden" },
	{ 0x0200, "qsfp28" },
	{ 0x0400, "sfpdd" },
	{ 0x0800, "sfp256" },
	{ 0x1000, "qsfp256" },
};

char *helper_port_config_str(u16 cfg, char *buf, u32 buflen)
{
	int remaining = buflen;
	unsigned int i;
	char *p = buf;

	*buf = '\0';
	for (i = 0; i < ARRAY_SIZE(alder_port_cfg_names); i++) {
		if (cfg & alder_port_cfg_names[i].mask)
			p = helper_strcat(p, &remaining, "%s; ",
					  alder_port_cfg_names[i].name);
	}
	return buf;
}

/* ------------------------------------------------------------------ rtrim */

char *helper_str_rtrim(char *str)
{
	size_t len = strlen(str);

	while (len && str[len - 1] == ' ')
		str[--len] = '\0';
	return str;
}

/* --------------------------------------------------------------- gpio reset */

/*
 * Legacy GPIO pulse sequence.  The vendor uses gpio_request()/gpio_to_desc()
 * (still present in 6.18) and waits 10 ms in each phase via
 * __const_udelay(0x418958) = udelay(1000).
 */
void helper_gpio_reset(unsigned long gpio, int value)
{
	struct gpio_desc *desc;
	int ret, i;

	ret = gpio_request((unsigned int)gpio, "helper-gpio-reset");
	if (ret)
		pr_err(ALDER_ETH_NAME ": %s: error: gpio_request(%d) returned %d\n",
		       __func__, (int)gpio, ret);

	desc = gpio_to_desc((unsigned int)gpio);
	if (desc)
		gpiod_direction_output_raw(desc, value == 0);
	for (i = 0; i < 10; i++)
		mdelay(1);

	desc = gpio_to_desc((unsigned int)gpio);
	if (desc)
		gpiod_direction_output_raw(desc, value != 0);
	for (i = 0; i < 10; i++)
		mdelay(1);

	gpio_free((unsigned int)gpio);
}

/* ------------------------------------------------------- boot time in usec */

unsigned long helper_get_boottime_mks(void)
{
	/* Vendor ktime_get_with_offset(TK_OFFS_BOOT) / 1000 (ns -> us). */
	return ktime_get_with_offset(TK_OFFS_BOOT) / 1000;
}

/* ----------------------------------------------------------- mem region */

struct resource *helper_request_mem_region(resource_size_t start,
					   resource_size_t size,
					   const char *name)
{
	struct resource *res;

	res = __request_region(&iomem_resource, start, size, name, 0);
	if (!res)
		pr_err(ALDER_ETH_NAME ": %s: error: request_mem_region(%s) failed\n",
		       __func__, name);
	return res;
}

/* ------------------------------------------------------------- dump regs */

/*
 * Diagnostic register dumper; descriptor documented in alder_eth.h.
 * The optional options word selects the number of registers per line:
 * bit0 set and bits 32..39 non-zero => that many per line, else 8.
 */
int helper_dump_regs(struct alder_dump_desc *desc, const u64 *opts)
{
	unsigned int per_line;
	u64 options;
	char *line;
	u32 *vals;
	u32 addr;
	u32 remain;
	int rc = 0;
	size_t line_sz;

	if (!desc || !desc->read || !desc->print || !desc->count)
		return 0;

	options = opts ? *opts : 0;
	per_line = 8;
	if ((options & 1) && ((options >> 32) & 0xff))
		per_line = (options >> 32) & 0xff;

	line_sz = (per_line * 9 + 0xe) & ~3u;
	line = kmalloc(line_sz, GFP_KERNEL);
	if (!line) {
		pr_err(ALDER_ETH_NAME ": %s: error: %s() failed (%d)\n",
		       __func__, "kmalloc", -ENOMEM);
		return -1;
	}

	vals = kmalloc(per_line * sizeof(u32), GFP_KERNEL);
	if (!vals) {
		pr_err(ALDER_ETH_NAME ": %s: error: %s() failed (%d)\n",
		       __func__, "kmalloc", -ENOMEM);
		kfree(line);
		return -1;
	}

	addr = desc->start;
	remain = desc->count;
	while (remain) {
		unsigned int n = per_line;
		unsigned int i;
		char *p;
		bool last = false;

		line[0] = '\0';
		if (remain < n) {
			n = remain;
			remain = 0;
			last = true;
		} else {
			remain -= n;
			if (!remain)
				last = true;
		}

		for (i = 0; i < n; i++)
			vals[i] = desc->read(addr + i * (desc->step ?
							 desc->step : 4));

		sprintf(line, "%08X: ", desc->base + addr);
		p = line + 10;
		for (i = 0; i < n; i++) {
			sprintf(p, "%08X ", vals[i]);
			p += 9;
		}

		p = line + 10 + n * 9;
		if (last)
			p--;
		else
			p[-1] = '\n';
		*p = '\0';

		rc = desc->print(desc->ctx, "%s", line);
		if (rc)
			break;

		addr += (desc->step ? desc->step : 4) * n;
	}

	kfree(line);
	kfree(vals);
	return rc;
}
