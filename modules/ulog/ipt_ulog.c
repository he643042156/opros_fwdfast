// SPDX-License-Identifier: GPL-2.0
/*
 * RouterOS 7.26beta7 ipt_ulog target/match front-end.
 *
 * Behaviour authority: official lib/modules/5.6.3/net/ipv4/netfilter/
 * ipt_ulog.ko, REA-decompiled: init_module registers two ULOG targets
 * (AF_INET, AF_INET6) with targetsize 64 and two "ulog" matches with
 * matchsize 64, revision 0, no checkentry/destroy.  Each callback tail-calls
 * ulog_target(skb, xt_in(par), xt_out(par), info, 1|2) and returns
 * XT_CONTINUE (target) / true (match).
 */
#include <linux/module.h>
#include <linux/netfilter/x_tables.h>
#include <linux/netfilter_ipv4/ip_tables.h>

#include "ulog.h"

static unsigned int ipt_ulog_target(struct sk_buff *skb,
				    const struct xt_action_param *par)
{
	ulog_target(skb, xt_in(par), xt_out(par),
		    (struct ulog_info *)par->targinfo, 1);
	return XT_CONTINUE;
}

static unsigned int ip6t_ulog_target(struct sk_buff *skb,
				     const struct xt_action_param *par)
{
	ulog_target(skb, xt_in(par), xt_out(par),
		    (struct ulog_info *)par->targinfo, 2);
	return XT_CONTINUE;
}

static bool ipt_ulog_match(const struct sk_buff *skb,
			   struct xt_action_param *par)
{
	ulog_target(skb, xt_in(par), xt_out(par),
		    (struct ulog_info *)par->matchinfo, 1);
	return true;
}

static bool ip6t_ulog_match(const struct sk_buff *skb,
			    struct xt_action_param *par)
{
	ulog_target(skb, xt_in(par), xt_out(par),
		    (struct ulog_info *)par->matchinfo, 2);
	return true;
}

static struct xt_target xt_ulog[] = {
	{
		.name		= "ULOG",
		.revision	= 0,
		.family		= NFPROTO_IPV4,
		.target		= ipt_ulog_target,
		.targetsize	= sizeof(struct ulog_info),
		.me		= THIS_MODULE,
	},
	{
		.name		= "ULOG",
		.revision	= 0,
		.family		= NFPROTO_IPV6,
		.target		= ip6t_ulog_target,
		.targetsize	= sizeof(struct ulog_info),
		.me		= THIS_MODULE,
	},
};

static struct xt_match xt_ulog_match[] = {
	{
		.name		= "ulog",
		.revision	= 0,
		.family		= NFPROTO_IPV4,
		.match		= ipt_ulog_match,
		.matchsize	= sizeof(struct ulog_info),
		.me		= THIS_MODULE,
	},
	{
		.name		= "ulog",
		.revision	= 0,
		.family		= NFPROTO_IPV6,
		.match		= ip6t_ulog_match,
		.matchsize	= sizeof(struct ulog_info),
		.me		= THIS_MODULE,
	},
};

static int __init ipt_ulog_init(void)
{
	int ret;

	ret = xt_register_targets(xt_ulog, ARRAY_SIZE(xt_ulog));
	if (ret)
		return ret;
	ret = xt_register_matches(xt_ulog_match, ARRAY_SIZE(xt_ulog_match));
	if (ret)
		xt_unregister_targets(xt_ulog, ARRAY_SIZE(xt_ulog));
	return ret;
}

static void __exit ipt_ulog_fini(void)
{
	xt_unregister_matches(xt_ulog_match, ARRAY_SIZE(xt_ulog_match));
	xt_unregister_targets(xt_ulog, ARRAY_SIZE(xt_ulog));
}

module_init(ipt_ulog_init);
module_exit(ipt_ulog_fini);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("RouterOS 7.26 ULOG target/match (iptables)");
