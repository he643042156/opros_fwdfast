// SPDX-License-Identifier: GPL-2.0
/*
 * RouterOS 7.26beta7 ebt_snif target front-end.
 *
 * Official lib/modules/5.6.3/net/bridge/ebt_snif.ko, REA-decoded:
 *   init_module registers one target at .data+0x340 via xt_register_target;
 *   SNIF rev0, family NFPROTO_BRIDGE, targetsize EBT_ALIGN(16); target calls
 *   snif_target(skb, targinfo, 1) and returns EBT_CONTINUE; checkentry calls
 *   snif_add(targinfo), destroy calls snif_remove(targinfo).
 */
#include <linux/module.h>
#include <linux/netfilter/x_tables.h>
#include <linux/netfilter_bridge/ebtables.h>

#include "snif.h"

static unsigned int ebt_snif_target(struct sk_buff *skb,
				    const struct xt_action_param *par)
{
	snif_target(skb, par->targinfo, 1);
	return EBT_CONTINUE;
}

static int ebt_snif_checkentry(const struct xt_tgchk_param *par)
{
	snif_add(par->targinfo);
	return 0;
}

static void ebt_snif_destroy(const struct xt_tgdtor_param *par)
{
	snif_remove(par->targinfo);
}

static struct xt_target ebt_snif_reg = {
	.name		= "SNIF",
	.revision	= 0,
	.family		= NFPROTO_BRIDGE,
	.target		= ebt_snif_target,
	.targetsize	= EBT_ALIGN(sizeof(struct snif_info)),
	.checkentry	= ebt_snif_checkentry,
	.destroy	= ebt_snif_destroy,
	.me		= THIS_MODULE,
};

static int __init ebt_snif_init(void)
{
	int ret = xt_register_target(&ebt_snif_reg);

	return ret ? -EINVAL : 0;
}

static void __exit ebt_snif_fini(void)
{
	xt_unregister_target(&ebt_snif_reg);
}

module_init(ebt_snif_init);
module_exit(ebt_snif_fini);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("RouterOS 7.26 SNIF target (ebtables)");
