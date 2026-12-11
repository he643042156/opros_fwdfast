/* SPDX-License-Identifier: GPL-2.0 */
/*
 * RouterOS wglog generic-netlink UAPI supplement.
 *
 * The official 7.26beta7 wireguard.ko carries the WGLOG block in
 * include/uapi/linux/wireguard.h (recovered verbatim from the MikroTik GPL
 * 7.25.1 patch, line 736728..736751).  The out-of-tree build uses the
 * unmodified 6.18 uapi header, so this header supplies the same definitions
 * when the uapi header does not provide them.  When the kernel patch that
 * adds the block to include/uapi/linux/wireguard.h is applied, the guard
 * makes this header a no-op.
 */
#ifndef WGLOG_GENL_NAME
#define WGLOG_GENL_NAME "wglog"
#define WGLOG_GENL_VERSION 1

enum wglog_attribute {
	WGLOG_A_UNSPEC,
	WGLOG_A_MESSAGE,
	WGLOG_A_DEV_IFNAME,
	WGLOG_A_DEV_IFINDEX,
	WGLOG_A_PEER_PUBLIC_KEY,
	WGLOG_A_LEVEL,
	__WGLOG_A_MAX
};
#define WGLOG_A_MAX (__WGLOG_A_MAX - 1)

enum wglog_level {
	WGLOG_LEVEL_DEBUG,
	WGLOG_LEVEL_ERROR
};
#endif /* WGLOG_GENL_NAME */
