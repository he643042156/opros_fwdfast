/* SPDX-License-Identifier: GPL-2.0 */
/*
 * alder_compat.h - Linux 5.6.3 -> 6.18.60 compatibility helpers for
 *                  MikroTik's alder_eth.ko (IPQ9574/IPQ5332 NSS ethernet).
 *
 * The vendor module was built against kernel 5.6.3.  This header carries the
 * few source-level shims that WP1 needs; every WP must use these instead of
 * open-coding a version check.  See the project memory
 * ros-kernel-618-api-drift.md for the generic substitution table.
 */
#ifndef _ALDER_COMPAT_H
#define _ALDER_COMPAT_H

#include <linux/version.h>
#include <linux/kernel.h>
#include <linux/types.h>

#define ALDER_ETH_NAME			"alder_eth"

#if LINUX_VERSION_CODE < KERNEL_VERSION(6, 0, 0)
#error "alder_eth is ported to Linux 6.18; older kernels are not supported"
#endif

/*
 * Vendor log strings all start with "alder_eth:" and a syslog-level prefix
 * byte (0x01/0x03/0x06).  The helpers below keep the same visible prefix but
 * let the kernel choose the level through pr_*().
 */
#define alder_pr_err(fmt, ...)					\
	pr_err(ALDER_ETH_NAME ": " fmt, ##__VA_ARGS__)
#define alder_pr_warn(fmt, ...)					\
	pr_warn(ALDER_ETH_NAME ": " fmt, ##__VA_ARGS__)
#define alder_pr_info(fmt, ...)					\
	pr_info(ALDER_ETH_NAME ": " fmt, ##__VA_ARGS__)

/*
 * Delayed-work queueing.
 *
 * The vendor calls queue_delayed_work_on(0x80, system_wq, work, delay); its
 * NR_CPUS is 128, so 0x80 is WORK_CPU_UNBOUND.  Our kernel builds with
 * CONFIG_NR_CPUS=4, therefore the literal would be an invalid CPU.  Always
 * use WORK_CPU_UNBOUND (or queue_delayed_work()) via this wrapper.
 */
static inline bool alder_queue_delayed_work(struct delayed_work *dwork,
					    unsigned long delay)
{
	return queue_delayed_work_on(WORK_CPU_UNBOUND, system_wq, dwork,
				     delay);
}

/*
 * The vendor busy-waits with __const_udelay(0x418958), which is exactly
 * udelay(1000) on its arm64 build.  mdelay(1) is the portable spelling.
 * Keep the helper so the timing loops stay obvious in the ported source.
 */
static inline void alder_mdelay(unsigned int msecs)
{
	while (msecs--)
		mdelay(1);
}

/*
 * 6.18: platform_driver.remove is void (*)(struct platform_device *).
 * Vendor: int (*)(struct platform_device *).  The ported driver uses the
 * 6.18 signature directly, so no shim is required; this note exists so the
 * later WPs do not reintroduce the 5.6 signature.
 *
 * 6.18: of_find_device_by_node() still returns struct platform_device *.
 * 6.18: gpio_request()/gpio_free()/gpio_to_desc() are still exported
 *       (gpiolib-legacy.c); gpiod_get_from_of_node() is gone, use
 *       fwnode_gpiod_get_index(of_fwnode_handle(np), ...).
 */

#endif /* _ALDER_COMPAT_H */
