// SPDX-License-Identifier: GPL-2.0
/*
 * RouterOS 7.26beta7 ipt_snif target front-end.
 *
 * Official lib/modules/5.6.3/net/ipv4/netfilter/ipt_snif.ko, REA-decoded:
 *   init_module registers two targets at .data+0x340 with
 *   xt_register_targets(...,2); entries are SNIF rev0, size 16,
 *   families AF_INET and AF_INET6; target returns XT_CONTINUE,
 *   checkentry calls snif_add(targinfo), destroy calls snif_remove(targinfo).
 */
#include <linux/module.h>
#include <linux/netfilter/x_tables.h>
#include <linux/netfilter_ipv4/ip_tables.h>

#include "snif.h"

static unsigned int ipt_snif_target(struct sk_buff *skb,
				    const struct xt_action_param *par)
{
	snif_target(skb, par->targinfo, 0);
	return XT_CONTINUE;
}

static int ipt_snif_checkentry(const struct xt_tgchk_param *par)
{
	snif_add(par->targinfo);
	return 0;
}

static void ipt_snif_destroy(const struct xt_tgdtor_param *par)
{
	snif_remove(par->targinfo);
}

static struct xt_target ipt_snif_reg[] = {
	{
		.name		= "SNIF",
		.revision	= 0,
		.family		= NFPROTO_IPV4,
		.target		= ipt_snif_target,
		.targetsize	= sizeof(struct snif_info),
		.checkentry	= ipt_snif_checkentry,
		.destroy	= ipt_snif_destroy,
		.me		= THIS_MODULE,
	},
	{
		.name		= "SNIF",
		.revision	= 0,
		.family		= NFPROTO_IPV6,
		.target		= ipt_snif_target,
		.targetsize	= sizeof(struct snif_info),
		.checkentry	= ipt_snif_checkentry,
		.destroy	= ipt_snif_destroy,
		.me		= THIS_MODULE,
	},
};

static int __init ipt_snif_init(void)
{
	return xt_register_targets(ipt_snif_reg, ARRAY_SIZE(ipt_snif_reg));
}

static void __exit ipt_snif_fini(void)
{
	xt_unregister_targets(ipt_snif_reg, ARRAY_SIZE(ipt_snif_reg));
}

module_init(ipt_snif_init);
module_exit(ipt_snif_fini);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("RouterOS 7.26 SNIF target (iptables)");
