// SPDX-License-Identifier: GPL-2.0
/*
 * RouterOS 7.26beta7 private WireGuard logging generic-netlink family.
 *
 * Recovered from the MikroTik GPL 7.25.1 source drop (linux-5.6.3.patch
 * creates drivers/net/wireguard/logger.c; the patched tree is
 * /home/free/ros-work/linux-5.6.3-mtk) and cross-checked against the official
 * 7.26beta7 wireguard.ko ("wglog" family, two "wglog" strings: family name
 * and multicast-group name).
 *
 * Official contract:
 *   genl family  : name "wglog", version 1, maxattr WGLOG_A_MAX (5),
 *                  hdrsize 0, one multicast group named "wglog"; no ops.
 *   attributes   : WGLOG_A_MESSAGE (string), WGLOG_A_DEV_IFNAME (string),
 *                  WGLOG_A_DEV_IFINDEX (s32), WGLOG_A_PEER_PUBLIC_KEY (raw
 *                  NOISE_PUBLIC_KEY_LEN bytes), WGLOG_A_LEVEL (s32).
 *   levels       : WGLOG_LEVEL_DEBUG=0, WGLOG_LEVEL_ERROR=1.
 * RouterOS net (0xdc5d4) resolves the family and joins multicast group 1;
 * every wg_log() emits one multicast message to that group.
 *
 * Upstream wireguard has no such family.  This file is integrated into the
 * 6.18 wireguard module at the same points the official 5.6.3 module logs
 * (device/peer/socket/timers).  The official failure-path skb leak after a
 * failed genlmsg_put() is preserved verbatim.
 */
#include "messages.h"
#include "peer.h"

#include <uapi/linux/wireguard.h>
#include "wglog_uapi.h"

#include <linux/netdevice.h>
#include <net/genetlink.h>

static spinlock_t wglog_lock;

static const struct genl_multicast_group wglog_mcgrps[] = {
	{ .name = WGLOG_GENL_NAME, },
};

static struct genl_family wglog_genl_family = {
	.hdrsize	= 0,
	.name		= WGLOG_GENL_NAME,
	.version	= WGLOG_GENL_VERSION,
	.maxattr	= WGLOG_A_MAX,
	.mcgrps		= wglog_mcgrps,
	.n_mcgrps	= ARRAY_SIZE(wglog_mcgrps),
};

void wg_log(int level, const struct net_device *dev,
	    const struct wg_peer *peer, const char *fmt, ...)
{
	struct sk_buff *skb;
	void *hdr;
	int ret;
	char msg[512];
	va_list args;

	spin_lock_bh(&wglog_lock);

	va_start(args, fmt);
	vsnprintf(msg, sizeof(msg), fmt, args);
	va_end(args);

	skb = genlmsg_new(NLMSG_GOODSIZE, GFP_ATOMIC);
	if (!skb) {
		pr_info("error: genlmsg_new\n");
		goto end;
	}

	hdr = genlmsg_put(skb, 0, 0, &wglog_genl_family, 0, 0);
	if (!hdr) {
		pr_info("error: genlmsg_put\n");
		goto end;
	}

	ret = nla_put_s32(skb, WGLOG_A_LEVEL, level);
	if (ret)
		pr_info("error: nla_put_s32\n");

	ret = nla_put_string(skb, WGLOG_A_MESSAGE, msg);
	if (ret)
		pr_info("error: nla_put_string\n");

	if (dev) {
		ret = nla_put_string(skb, WGLOG_A_DEV_IFNAME, dev->name);
		if (ret)
			pr_info("error: nla_put_string\n");

		ret = nla_put_s32(skb, WGLOG_A_DEV_IFINDEX, dev->ifindex);
		if (ret)
			pr_info("error: nla_put_s32\n");
	}

	if (peer) {
		ret = nla_put(skb, WGLOG_A_PEER_PUBLIC_KEY,
			      NOISE_PUBLIC_KEY_LEN,
			      peer->handshake.remote_static);
		if (ret)
			pr_info("error: nla_put\n");
	}

	genlmsg_end(skb, hdr);

	ret = genlmsg_multicast(&wglog_genl_family, skb, 0, 0, GFP_ATOMIC);
	if (ret)
		pr_info("error: genlmsg_multicast\n");

end:
	spin_unlock_bh(&wglog_lock);
}

int __init wg_logger_init(void)
{
	spin_lock_init(&wglog_lock);
	return genl_register_family(&wglog_genl_family);
}

void __exit wg_logger_uninit(void)
{
	genl_unregister_family(&wglog_genl_family);
}
