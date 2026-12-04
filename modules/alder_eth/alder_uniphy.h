/* SPDX-License-Identifier: GPL-2.0 */
/*
 * alder_uniphy.h - UNIPHY / clock / reset interface (WP3).
 *
 * Vendor switch_mac_mode values recovered from cfg_port_from_uniphy_mac_mode
 * (Ghidra 0x1124f0).  The vendor stores them in the DT properties
 * switch_mac_mode / switch_mac_mode1 / switch_mac_mode2 and compares them as
 * raw numbers; the symbolic names below are for readability only, the
 * numeric values are the ABI.
 */
#ifndef _ALDER_UNIPHY_H
#define _ALDER_UNIPHY_H

#include <linux/types.h>
#include <linux/clk.h>

#include "alder_eth.h"

enum alder_mac_mode {
	ALDER_MAC_MODE_8	= 8,
	ALDER_MAC_MODE_9	= 9,
	ALDER_MAC_MODE_10	= 10,
	ALDER_MAC_MODE_12	= 12,
	ALDER_MAC_MODE_13	= 13,
	ALDER_MAC_MODE_14	= 14,
	ALDER_MAC_MODE_15	= 15,
	ALDER_MAC_MODE_16	= 16,
	ALDER_MAC_MODE_17	= 17,
	ALDER_MAC_MODE_20	= 20,
	ALDER_MAC_MODE_21	= 21,
	ALDER_MAC_MODE_22	= 22,
	ALDER_MAC_MODE_NONE	= 0xff,
};

int uniphy_init(void);
void uniphy_mac_mode_init(int uniphy);
u8 uniphy_mac_mode(int uniphy);
int uniphy_mac_mode_set(u32 uniphy, u8 mode);
u8 uniphy_mac_mode_by_port(int port_id);
void cfg_port_from_uniphy_mac_mode(int port_id);
u32 port_id_to_uniphy_index(u32 port_id);
void uniphy_mode_and_ppe_port_reinit(u32 uniphy, char mode, u32 port_id);

int ssdk_clock_init(void);
int ssdk_clock_rate_set_and_enable(struct device_node *node,
				   const char *clk_name,
				   unsigned long rate);
void misc_resets(u32 mode);

#endif /* _ALDER_UNIPHY_H */
