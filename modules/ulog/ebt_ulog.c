// SPDX-License-Identifier: GPL-2.0
/*
 * RouterOS 7.26beta7 ebt_ulog bridge target/match front-end.
 *
 * Behaviour authority: official lib/modules/5.6.3/net/bridge/ebt_ulog.ko,
 * REA-decoded: one ULOG target and one "ulog" match, revision 0, family
 * NFPROTO_BRIDGE, size 64, no checkentry/destroy; callbacks pass type 0 to
 * ulog_target and return EBT_CONTINUE / true.
 */
#include <linux/module.h>
#include <linux/netfilter/x_tables.h>
#include <linux/netfilter_bridge/ebtables.h>

#include "ulog.h"

static unsigned int ebt_ulog_target(struct sk_buff *skb,
				    const struct xt_action_param *par)
{
	ulog_target(skb, xt_in(par), xt_out(par),
		    (struct ulog_info *)par->targinfo, 0);
	return EBT_CONTINUE;
}

static bool ebt_ulog_match(const struct sk_buff *skb,
			   struct xt_action_param *par)
{
	ulog_target(skb, xt_in(par), xt_out(par),
		    (struct ulog_info *)par->matchinfo, 0);
	return true;
}

static struct xt_target ebt_ulog_t = {
	.name		= "ULOG",
	.revision	= 0,
	.family		= NFPROTO_BRIDGE,
	.target		= ebt_ulog_target,
	.targetsize	= EBT_ALIGN(sizeof(struct ulog_info)),
	.me		= THIS_MODULE,
};

static struct xt_match ebt_ulog_m = {
	.name		= "ulog",
	.revision	= 0,
	.family		= NFPROTO_BRIDGE,
	.match		= ebt_ulog_match,
	.matchsize	= EBT_ALIGN(sizeof(struct ulog_info)),
	.me		= THIS_MODULE,
};

static int __init ebt_ulog_init(void)
{
	int ret;

	ret = xt_register_target(&ebt_ulog_t);
	if (ret)
		return ret;
	ret = xt_register_match(&ebt_ulog_m);
	if (ret)
		xt_unregister_target(&ebt_ulog_t);
	return ret;
}

static void __exit ebt_ulog_fini(void)
{
	xt_unregister_match(&ebt_ulog_m);
	xt_unregister_target(&ebt_ulog_t);
}

module_init(ebt_ulog_init);
module_exit(ebt_ulog_fini);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("RouterOS 7.26 ULOG target/match (ebtables)");
