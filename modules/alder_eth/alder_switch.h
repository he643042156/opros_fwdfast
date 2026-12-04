/* SPDX-License-Identifier: GPL-2.0 */
/*
 * alder_switch.h - switch-backend declarations for alder_eth.
 *
 * The real struct switch_type ABI lives in ../switch/switch.h (already
 * recovered and asserted by switch_abi_check.c).  WP1 only declares the
 * static instance and the entry points that the vendor registers; WP5 fills
 * the ops table and WP4 calls switch_alder_ppe_init() at the end of
 * ppe_init().
 *
 * WP5 provides the strong struct switch_type instance; the WP1 provisional
 * stub file (alder_wip_stubs.c) has been deleted at integration.
 */
#ifndef _ALDER_SWITCH_H
#define _ALDER_SWITCH_H

#include <linux/types.h>

#include "alder_eth.h"
#include "switch.h"

/* Family id 0x29, max L2 MTU 9198, 0x200-byte ABI (ABI_NOTES.md 5.1). */
extern struct switch_type alder_switch_type;

int switch_alder_ppe_init(void);
void switch_alder_ppe_exit(void);

int ppe_ops_init(struct switch_mac *mac);
void ppe_ops_cleanup(struct switch_mac *mac);

#endif /* _ALDER_SWITCH_H */
