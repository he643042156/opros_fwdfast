/* SPDX-License-Identifier: GPL-2.0 */
/* RouterOS wglog logger declarations (official logger.h + init hooks). */
#ifndef _WG_LOGGER_H
#define _WG_LOGGER_H

#include <linux/types.h>
#include <uapi/linux/wireguard.h>
#include "wglog_uapi.h"

struct net_device;
struct wg_peer;

void wg_log(int level, const struct net_device *dev,
	    const struct wg_peer *peer, const char *fmt, ...)
	__printf(4, 5);

int wg_logger_init(void);
void wg_logger_uninit(void);

#endif /* _WG_LOGGER_H */
