// SPDX-License-Identifier: GPL-2.0
/*
 * phy_main.c - module init/exit and the optional vendor-symbol shims.
 *
 * Vendor init_module 0x11e1e0:
 *	printk("sizeof(struct phy):%u\n", 0x310)
 *	init_timer_key(&timer, phy_poll_timer, ...)
 *	INIT_WORK(&work, phy_poll_task)
 * Vendor cleanup_module 0x11e258 is a 4-byte no-op.  The port still tears
 * the timer/work down on unload so an armed 10-jiffy timer cannot fire
 * after the text is freed (ADAPTED; see NOTES_P1.md).
 *
 * get_hcfg() lives in the vendor flash.ko and is_ampere_routerboard() in
 * the vendor vmlinux; neither exists on 6.18.  Both are optional weak
 * imports resolved once at init through symbol_get(), and only symbol_put()
 * when the matching get succeeded (the 6.18 symbol_put BUG_ONs otherwise).
 */
#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/export.h>
#include <linux/types.h>
#include <linux/timer.h>
#include <linux/workqueue.h>
#include "phy_helper.h"

/* Provided by the vendor flash.ko; absent on 6.18. */
extern const char *get_hcfg(int index, int sub) __weak;
/* Provided by the vendor vmlinux; absent on 6.18. */
extern bool is_ampere_routerboard(void) __weak;

static const char *(*get_hcfg_fn)(int, int);
static bool (*is_ampere_routerboard_fn)(void);
static bool got_get_hcfg;
static bool got_is_ampere_routerboard;

const char *phy_board_name(void)
{
	if (get_hcfg_fn)
		return get_hcfg_fn(0x17, 0);
	return NULL;
}

bool phy_is_ampere_routerboard(void)
{
	return is_ampere_routerboard_fn ? is_ampere_routerboard_fn() : false;
}

static void phy_vendor_symbols_init(void)
{
	get_hcfg_fn = symbol_get(get_hcfg);
	if (get_hcfg_fn)
		got_get_hcfg = true;

	is_ampere_routerboard_fn = symbol_get(is_ampere_routerboard);
	if (is_ampere_routerboard_fn)
		got_is_ampere_routerboard = true;
}

static void phy_vendor_symbols_exit(void)
{
	if (got_get_hcfg) {
		symbol_put(get_hcfg);
		got_get_hcfg = false;
		get_hcfg_fn = NULL;
	}
	if (got_is_ampere_routerboard) {
		symbol_put(is_ampere_routerboard);
		got_is_ampere_routerboard = false;
		is_ampere_routerboard_fn = NULL;
	}
}

int phy_core_init(void);
void phy_core_exit(void);

static int __init phy_helper_init(void)
{
	pr_info("sizeof(struct phy):%u\n", (unsigned int)sizeof(struct phy));
	phy_core_init();
	phy_vendor_symbols_init();
	return 0;
}

static void __exit phy_helper_exit(void)
{
	phy_core_exit();
	phy_vendor_symbols_exit();
}

module_init(phy_helper_init);
module_exit(phy_helper_exit);

MODULE_LICENSE("GPL");
MODULE_AUTHOR("Airoha");
MODULE_DESCRIPTION("Airoha EN8801S PHY drivers");
