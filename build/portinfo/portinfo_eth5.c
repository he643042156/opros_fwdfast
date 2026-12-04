// SPDX-License-Identifier: GPL-2.0
/*
 * Board variant of portinfo: only report RouterOS port-capability flags
 * for the onboard PON GDM netdev (kernel name eth5, RouterOS display name
 * pon1 on XG-040G-MD).  All other eth* ports keep the original
 * ETHTOOL_GDRVINFO reply, so net only creates PON@pon1.
 */
#define PORTINFO_DEFAULT_IFNAME "eth5"
#define PORTINFO_DEFAULT_SCAN false
#include "../portinfo/portinfo.c"
