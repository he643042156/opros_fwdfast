// SPDX-License-Identifier: GPL-2.0
/*
 * phy_core.c - PHY lifecycle, group/DT handling, poll engine and link modes.
 *
 * Reconstructed from RouterOS 7.26beta7 phy_helper.ko (Linux 5.6.3):
 *	phy_group_alloc/free	0x1011d0 / 0x101164
 *	phy_get_ops_from_dt	0x101188
 *	phy_setup/cleanup	0x101488 / 0x101428
 *	phy_enable/disable	0x103168 / 0x102750
 *	phy_force_disable	0x1028b0
 *	phy_reapply_settings	0x1028c0
 *	phy_manual_update	0x102fbc
 *	phy_get_link/dump	0x1007fc / 0x10082c
 *	phy_poll_timer/task	0x101248 / 0x103018
 *	phy_update_state	FUN_00102cb8 0x102cb8
 *	phy_update_link_modes	FUN_00102388 0x102388
 *	phy_refresh_settings	FUN_00102a0c 0x102a0c
 *	phy_calc_link_modes	0x101fe0
 *	phy_default_init/enable/disable/dump 0x101814/0x100ea4/0x100a38/0x100ae8
 *
 * The poll engine is a 10-jiffy timer that queues phy_poll_task on system_wq;
 * the task walks the global list under RTNL and refreshes each PHY.
 */
#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/export.h>
#include <linux/slab.h>
#include <linux/err.h>
#include <linux/string.h>
#include <linux/jiffies.h>
#include <linux/sched.h>
#include <linux/netdevice.h>
#include <linux/rtnetlink.h>
#include <linux/of.h>
#include <linux/bitops.h>
#include <linux/delay.h>
#include <linux/ktime.h>
#include "phy_helper.h"

/* The 34-entry vendor link-mode table at .rodata+0x3e8. */
const struct phy_link_mode phy_link_mode_table[34] = {
	{ 400000, 0x49, 8 }, { 400000, 0x46, 8 },
	{ 200000, 0x42, 4 }, { 200000, 0x3f, 4 },
	{ 100000, 0x26, 4 }, { 100000, 0x25, 4 },
	{ 100000, 0x3b, 2 }, { 100000, 0x3a, 2 },
	{  50000, 0x22, 2 }, {  50000, 0x28, 2 },
	{  50000, 0x36, 1 }, {  50000, 0x35, 1 },
	{  40000, 0x18, 4 }, {  40000, 0x19, 4 },
	{  25000, 0x1f, 1 }, {  25000, 0x21, 1 },
	{  10000, 0x2a, 1 }, {  10000, 0x2b, 1 },
	{  10000, 0x0c, 1 },
	{   5000, 0x30, 1 },
	{   2500, 0x2f, 1 }, {   2500, 0x0f, 1 },
	{   1000, 0x29, 1 }, {   1000, 0x11, 1 },
	{   1000, 0x05, 1 }, {   1000, 0x04, 1 },
	{   1000, 0x44, 1 },
	{    100, 0x03, 1 }, {    100, 0x43, 1 },
	{    100, 0x02, 1 }, {    100, 0x5b, 1 },
	{    100, 0x5a, 1 },
	{     10, 0x01, 1 }, {     10, 0x00, 1 },
};

/* ------------------------------------------------------------- globals */

static LIST_HEAD(phy_poll_list);
static struct timer_list phy_poll_timer_obj;
static struct work_struct phy_poll_work;

/* ------------------------------------------------------------- helpers */

bool phy_sfp_of_is_sfp(const struct sfp_of *sfp_of)
{
	const u32 *type = (const u32 *)sfp_of;

	return type && *type == 0;
}

bool phy_sfp_of_is_qsfp(const struct sfp_of *sfp_of)
{
	const u32 *type = (const u32 *)sfp_of;

	if (!type)
		return false;
	return (u32)(*type - 1) <= 1;
}

/* Vendor FUN_001012b8: the shared SFP runtime of the lane group. */
struct phy *phy_lane0(struct phy *phy)
{
	if (phy_sfp_of_is_qsfp(phy->sfp_of) && phy->group &&
	    phy->group->lanes > 0)
		return phy->group->ports[0];
	return phy;
}

struct phy_sfp *phy_lane_sfp(struct phy *phy)
{
	return phy_lane0(phy)->sfp;
}

/* Vendor FUN_001013d0: true when this PHY is lane 0 of a QSFP group. */
bool phy_is_lane0(struct phy *phy)
{
	if (!phy_sfp_of_is_qsfp(phy->sfp_of))
		return false;
	if (!phy->group || phy->group->lanes == 0)
		return false;
	return phy->group->ports[0] == phy;
}

static bool phy_adv_valid(u32 sfp_flags)
{
	if (!(sfp_flags & 1))
		return false;
	return !(sfp_flags & 0x30);
}

/* --------------------------------------------------------------- group */

/* Vendor 0x1011d0.  The vendor uses the kmalloc-128 cache zeroed. */
struct phy_group *phy_group_alloc(u32 lanes, struct device_node *np)
{
	struct phy_group *g;

	g = kzalloc(128, GFP_KERNEL);
	if (!g)
		return ERR_PTR(-ENOMEM);

	g->ports = kcalloc(lanes, sizeof(*g->ports), GFP_KERNEL);
	if (!g->ports) {
		kfree(g);
		return ERR_PTR(-ENOMEM);
	}
	g->of_node = of_node_get(np);
	g->lanes = lanes;
	return g;
}
EXPORT_SYMBOL(phy_group_alloc);

/* Vendor 0x101164 */
void phy_group_free(struct phy_group *group)
{
	if (!group)
		return;
	kfree(group->ports);
	of_node_put(group->of_node);
	kfree(group);
}
EXPORT_SYMBOL(phy_group_free);

/* ------------------------------------------------------------ DT lookup */

/* .rodata of_device_id table: compatible at +0x40, data at +0xc0. */
static const struct of_device_id phy_of_match[] = {
	{ .compatible = "en8801", .data = &phy_airoha_ops },
	{ .compatible = "en8811", .data = &phy_en8811_ops },
	{ .compatible = "atheros", .data = &phy_atheros_ops },
	{ .compatible = "qca8081", .data = &phy_qca8081_ops },
	{ }
};

/* Vendor 0x101188 */
const struct phy_ops *phy_get_ops_from_dt(struct device_node *np)
{
	const struct of_device_id *m = of_match_node(phy_of_match, np);

	if (!m)
		return &phy_default_ops;
	return m->data;
}
EXPORT_SYMBOL(phy_get_ops_from_dt);

/* ---------------------------------------------------------- lifecycle */

/* Vendor 0x101488 */
void phy_setup(struct phy *phy)
{
	phy->state |= PHY_ST_SETUP;

	if (phy->state & PHY_ST_SFP) {
		struct phy_sfp *sfp;

		/* phy+0xd8: FEC active_fec is latched to 1 for SFP ports. */
		phy->settings.fec.active_fec = 1;

		if (phy_sfp_of_is_sfp(phy->sfp_of) || phy_is_lane0(phy)) {
			sfp = phy_sfp_create(phy->sfp_of, phy);
			if (IS_ERR(sfp)) {
				/*
				 * ADAPTED: the vendor BUG()s here.  A failed
				 * SFP setup must not take the box down.
				 */
				pr_warn("failed to setup SFP %ld\n",
					PTR_ERR(sfp));
				sfp = NULL;
			}
			phy->sfp = sfp;
		}
	}

	{
		const struct phy_ops *ops;

		for (ops = phy->ops; ops; ops = ops->base) {
			if (ops->init) {
				ops->init(phy);
				break;
			}
		}
	}
}
EXPORT_SYMBOL(phy_setup);

/* Vendor 0x101428 */
void phy_cleanup(struct phy *phy)
{
	const struct phy_ops *ops;

	for (ops = phy->ops; ops; ops = ops->base) {
		if (ops->cleanup) {
			ops->cleanup(phy);
			break;
		}
	}

	phy->state &= ~PHY_ST_SETUP;

	if ((phy->state & PHY_ST_SFP) &&
	    (phy_sfp_of_is_sfp(phy->sfp_of) || phy_is_lane0(phy))) {
		phy_sfp_destroy(phy->sfp);
		phy->sfp = NULL;
	}
}
EXPORT_SYMBOL(phy_cleanup);

/* Vendor 0x103168 */
void phy_enable(struct phy *phy)
{
	const struct phy_ops *ops;

	if (phy->state & PHY_ST_ENABLED) {
		/*
		 * ADAPTED: the vendor BUG()s on a double enable.  The
		 * ported switch checks the bit before calling, but a
		 * repeated enable must not panic a production box.
		 */
		pr_err("%s: phy already enabled\n", phy_name(phy));
		return;
	}

	phy->state |= PHY_ST_ENABLED | PHY_ST_LINK_VALID;
	phy->retry = 0x14;
	phy->link_down_stamp = jiffies;
	phy_reset_settings(PHY_ACTIVE_BLOCK(phy));
	memset(phy->eeprom, 0, sizeof(phy->eeprom));
	phy->eeprom_stamp = 0;
	phy->state &= ~PHY_ST_EEPROM_OK;

	if (phy->mii.dev)
		netif_carrier_off(phy->mii.dev);

	for (ops = phy->ops; ops; ops = ops->base) {
		if (ops->enable) {
			ops->enable(phy);
			break;
		}
	}

	if (list_empty(&phy_poll_list))
		mod_timer(&phy_poll_timer_obj, jiffies + 10);

	if (!phy->poll_list.prev)
		list_add_tail(&phy->poll_list, &phy_poll_list);

	if (phy->requested.cmd != 0 || phy->requested.fec.cmd != 0) {
		phy_call_set_settings(phy);
		return;
	}
	if (!phy_sfp_of_is_qsfp(phy->sfp_of)) {
		phy->requested.autoneg = 1;
		ethtool_convert_legacy_u32_to_link_mode((unsigned long *)PHY_REQUESTED_BLOCK(phy)->advertising,
							0x3f);
	}
}
EXPORT_SYMBOL(phy_enable);

/* Vendor 0x102750 */
void phy_disable(struct phy *phy)
{
	const struct phy_ops *ops;

	if (!(phy->state & PHY_ST_ENABLED)) {
		/* ADAPTED: vendor BUG()s; report and return instead. */
		pr_err("%s: phy already disabled\n", phy_name(phy));
		return;
	}

	phy->state &= ~PHY_ST_ENABLED;

	if (phy->poll_list.prev) {
		list_del(&phy->poll_list);
		/* Vendor leaves the node re-addable (prev == NULL). */
		phy->poll_list.next = NULL;
		phy->poll_list.prev = NULL;
	}

	if (list_empty(&phy_poll_list))
		timer_delete_sync(&phy_poll_timer_obj);

	for (ops = phy->ops; ops; ops = ops->base) {
		if (ops->disable) {
			ops->disable(phy);
			break;
		}
	}

	if (!phy_sfp_of_is_qsfp(phy->sfp_of)) {
		if ((phy->state & PHY_ST_SFP) &&
		    phy_sfp_of_is_sfp(phy->sfp_of))
			phy_reset_status_block(phy);
	} else if (phy->group) {
		u16 i;

		for (i = 0; i < phy->group->lanes; i++)
			phy_reset_status_block(phy->group->ports[i]);
	}

	phy_update_link_modes(phy, PHY_ACTIVE_BLOCK(phy));
	phy_reset_settings(PHY_ACTIVE_BLOCK(phy));
	memset(phy->eeprom, 0, sizeof(phy->eeprom));
	phy->eeprom_stamp = 0;
	phy->state &= ~PHY_ST_EEPROM_OK;

	if (phy->mii.dev)
		netif_carrier_off(phy->mii.dev);
}
EXPORT_SYMBOL(phy_disable);

/* Vendor 0x1028b0: set ENABLED and tail-call phy_disable(). */
void phy_force_disable(struct phy *phy)
{
	phy->state |= PHY_ST_ENABLED;
	phy_disable(phy);
}
EXPORT_SYMBOL(phy_force_disable);

/* Vendor 0x1028c0 */
void phy_reapply_settings(struct phy *phy)
{
	if (!(phy->state & PHY_ST_ENABLED))
		return;
	if (!(phy->state & PHY_ST_SFP))
		return;
	phy_reset_status_block(phy);
	phy_update_link_modes(phy, PHY_ACTIVE_BLOCK(phy));
}
EXPORT_SYMBOL(phy_reapply_settings);

/* Vendor 0x102fbc */
void phy_manual_update(struct phy *phy)
{
	rtnl_lock();
	phy_update_state(phy);
	rtnl_unlock();
}
EXPORT_SYMBOL(phy_manual_update);

/* Vendor 0x1007fc */
u16 phy_get_link(struct phy *phy)
{
	u16 link = phy->settings.link;

	if ((phy->state & PHY_ST_USE_MAC_LINK) && link)
		return phy->settings.mac_link != 0;
	return link;
}
EXPORT_SYMBOL(phy_get_link);

/* Vendor 0x10082c */
void phy_dump(struct phy *phy)
{
	const struct phy_ops *ops;

	for (ops = phy->ops; ops; ops = ops->base) {
		if (ops->dump) {
			ops->dump(phy);
			return;
		}
	}
}
EXPORT_SYMBOL(phy_dump);

/* ------------------------------------------------------- default ops */

void phy_default_init(struct phy *phy)
{
	phy_default_set_adv(phy, 1000, 0, 0, 0);
	phy_default_disable(phy);
}
EXPORT_SYMBOL(phy_default_init);

/* Vendor 0x100ea4 */
void phy_default_enable(struct phy *phy)
{
	static int first = 1;
	ktime_t t0;
	s64 ns = 0;

	phy_cl22_reset(phy);
	phy_cl22_wr(phy, MII_BMCR, BMCR_ANENABLE | BMCR_ANRESTART);

	if (first) {
		first = 0;
		t0 = ktime_get();
		phy_cl22_rd(phy, MII_BMCR);
		ns = ktime_to_ns(ktime_sub(ktime_get(), t0));
		printk("%s: phy reg access: %lluns\n", phy_name(phy),
		       (unsigned long long)ns);
	}
}
EXPORT_SYMBOL(phy_default_enable);

/* Vendor 0x100a38 */
void phy_default_disable(struct phy *phy)
{
	phy_cl22_wr(phy, MII_BMCR, BMCR_PDOWN);
}
EXPORT_SYMBOL(phy_default_disable);

/* Vendor 0x100ae8 */
void phy_default_dump(struct phy *phy)
{
	if (!phy_cl22_is_ready(phy))
		return;
	phy_cl22_dump(phy, 0, 0xf);
}
EXPORT_SYMBOL(phy_default_dump);

/*
 * The vendor exports two zero-initialised 0x98-byte .bss blobs.  switch.ko
 * imports macsec_empty_ops and qca_nss_macsec.ko imports macsec_nss_ops;
 * phy_helper itself never writes or reads them.
 */
struct phy_macsec_blob macsec_empty_ops;
EXPORT_SYMBOL(macsec_empty_ops);
struct phy_macsec_blob macsec_nss_ops;
EXPORT_SYMBOL(macsec_nss_ops);

struct phy_ops phy_default_ops = {
	.base		= NULL,
	.init		= phy_default_init,
	.cleanup	= NULL,
	.enable		= phy_default_enable,
	.disable	= phy_default_disable,
	.set_settings	= phy_default_set_settings,
	.get_settings	= phy_default_get_settings,
	.dump		= phy_default_dump,
	.read_eeprom	= NULL,
	.write_eeprom	= NULL,
};
EXPORT_SYMBOL(phy_default_ops);

/* ------------------------------------------------------------ poll path */

/* Vendor 0x101248 */
static void phy_poll_timer_fn(struct timer_list *t)
{
	mod_timer(&phy_poll_timer_obj, jiffies + 10);
	queue_work_on(WORK_CPU_UNBOUND, system_wq, &phy_poll_work);
}

/* Vendor 0x103018 */
static void phy_poll_task(struct work_struct *work)
{
	struct phy *phy;

	rtnl_lock();

	list_for_each_entry(phy, &phy_poll_list, poll_list) {
		int old = phy->retry;

		phy->retry = old - 1;
		if ((phy->retry >= 0 || old == -9)) {
			phy_update_state(phy);
			if (phy->retry < 0)
				phy->retry = 0;
		}
		schedule();
	}

	list_for_each_entry(phy, &phy_poll_list, poll_list) {
		if (phy_sfp_of_is_qsfp(phy->sfp_of) && phy->group)
			phy->group->flags = 0;
	}

	rtnl_unlock();
}

/* ------------------------------------------------ state refresh FSM */

/*
 * Vendor FUN_00101bb8: notify the port and handle the vendor DAC quirk
 * (MikroTik XS+* modules get two A2 bytes rewritten when the link comes up).
 */
static void phy_link_changed(struct phy *phy)
{
	static const char * const quirk_ids[] = {
		"XS+31LC10D", "XS+27LC15D", "XS+33LC15D",
	};
	const u8 *part = &phy->eeprom[0x28];
	struct ethtool_eeprom ee;
	int i;

	if (!phy->link_changed)
		return;
	phy->link_changed(phy);

	if (phy_get_link(phy) && phy_adv_valid(phy->settings.sfp_flags) &&
	    !(phy->state & PHY_ST_EEPROM_OK))
		phy_read_eeprom(phy, NULL, NULL);

	if ((phy->state & PHY_ST_SFP) || !phy_get_link(phy))
		return;
	if (!(phy->state & PHY_ST_EEPROM_OK))
		return;

	for (i = 0; i < ARRAY_SIZE(quirk_ids); i++) {
		if (strncmp(part, quirk_ids[i], 10))
			continue;
		{
			u8 val = (phy->settings.speed != 10000) ? 8 : 0;

			memset(&ee, 0, sizeof(ee));
			ee.offset = 0x6e;
			ee.len = 1;
			phy_write_eeprom(phy, &val, &ee);
			val |= 3;
			ee.offset = 0x76;
			phy_write_eeprom(phy, &val, &ee);
		}
		return;
	}
}

/* Vendor 0x102cb8 */
void phy_update_state(struct phy *phy)
{
	struct net_device *dev = phy->mii.dev;
	bool old_adv = phy_adv_valid(phy->settings.sfp_flags);
	int old_link = phy_get_link(phy);
	u8 old_duplex = phy->settings.duplex;
	u32 old_speed = phy->settings.speed;
	u64 old_status = phy->status;
	bool old_carrier = dev ? netif_carrier_ok(dev) : false;
	bool adv, same, link_changed, carrier_match;
	u32 flags;

	phy_refresh_settings(phy);
	flags = phy->settings.sfp_flags;
	adv = phy_adv_valid(flags);

	same = (phy->settings.duplex == old_duplex) &&
	       (phy->settings.speed == old_speed) &&
	       !(old_status & BIT_ULL(42));
	link_changed = (!!old_link != !!phy_get_link(phy));
	carrier_match = dev ? (!!old_link == old_carrier) : true;

	if (adv == old_adv && !link_changed && carrier_match && same)
		return;

	if (!dev) {
		phy_link_changed(phy);
		return;
	}

	if (time_after(jiffies, phy->link_down_stamp) && !old_adv &&
	    (flags & 1)) {
		phy_link_changed(phy);
		return;
	}

	if (!old_carrier && phy_get_link(phy) &&
	    time_after(jiffies, phy->link_down_stamp)) {
		unsigned int i;

		phy_link_changed(phy);
		printk("%s: phy link up (%u/%s)\n", phy_name(phy),
		       phy->settings.speed,
		       phy->settings.duplex ? "full" : "half");
		for (i = 0; i < dev->num_tx_queues; i++)
			WRITE_ONCE(netdev_get_tx_queue(dev, i)->trans_start,
				   jiffies);
		netif_carrier_on(dev);
		phy->retry = 0;
	} else {
		if (phy->state & PHY_ST_CARRIER)
			phy->state &= ~PHY_ST_CARRIER;

		if (old_carrier && (phy_get_link(phy) == 0 || old_link == 0)) {
			if (phy->state & PHY_ST_USE_MAC_LINK)
				printk("%s: phy link down (mac:%u phy:%u)\n",
				       phy_name(phy), phy->settings.mac_link,
				       phy->settings.link);
			else
				printk("%s: phy link down\n", phy_name(phy));
			netif_carrier_off(dev);
			phy->retry = 0x14;
			phy->link_down_stamp = jiffies + 100;
			phy_link_changed(phy);
		}
	}
}

/*
 * Vendor FUN_00102a0c: merge requested settings + SFP state into the
 * active block, re-derive link modes and let the backend see the result.
 * The control flow below mirrors the vendor labels:
 *	LAB_00102b68 capability-gated mode apply
 *	LAB_00102bb4 sFP advertisement validation
 *	LAB_00102ae4 per-lane reinit
 *	LAB_00102bf0 copy back
 */
void phy_refresh_settings(struct phy *phy)
{
	struct phy_settings_block b;
	struct phy_settings_block *cur = PHY_ACTIVE_BLOCK(phy);
	struct phy_sfp *sfp;
	bool sfp_type0 = phy_sfp_of_is_sfp(phy->sfp_of);
	bool qsfp = phy_sfp_of_is_qsfp(phy->sfp_of);
	bool mode_bit;
	u32 old_flags = cur->sfp_flags;
	u32 cap;

	memcpy(&b, cur, sizeof(b));
	b.cmd = 1;
	b.pause.autoneg = 0x12;
	memcpy((u8 *)&b + offsetof(struct phy_settings_block, pause.tx_pause),
	       (u8 *)PHY_REQUESTED_BLOCK(phy) +
	       offsetof(struct phy_settings_block, pause.tx_pause), 8);
	memcpy((u8 *)&b + offsetof(struct phy_settings_block, fec),
	       (u8 *)PHY_REQUESTED_BLOCK(phy) +
	       offsetof(struct phy_settings_block, fec),
	       sizeof(b.fec));
	b.fec.fec = 0;

	/*
	 * Vendor tbz status,#39: on non-SFP (copper) ports call the
	 * backend get_settings result directly and commit, skipping all
	 * of the SFP machinery below (vendor path 0x102a5c -> 0x102ca0).
	 */
	if (!(phy->state & PHY_ST_SFP)) {
		const struct phy_ops *ops;

		for (ops = phy->ops; ops; ops = ops->base) {
			if (ops->get_settings) {
				ops->get_settings(phy, &b);
				break;
			}
		}
		goto commit;
	}

	sfp = phy_lane_sfp(phy);

	if (!sfp_type0) {
		if (qsfp && phy->group) {
			u16 i;

			for (i = 0; i < phy->group->lanes; i++) {
				struct phy *p = phy->group->ports[i];

				if ((p->state & PHY_ST_ENABLED) &&
				    !(phy->group->flags & 1)) {
					phy_sfp_check_state(sfp);
					phy->group->flags = 1;
					break;
				}
			}
		}
	} else if (sfp) {
		phy_sfp_check_state(sfp);
	}

	phy_get_sfp_settings(phy, &b, sfp);
	mode_bit = !!(b.mode_map0 & 1);

	if (sfp_type0 && sfp && phy_sfp_has_mac_mode_ctrl(sfp) &&
	    phy->requested.autoneg == 1 &&
	    (phy->requested.advertising[0] & BIT_ULL(47)) &&
	    phy_sfp_copper_adjust_mac_mode(sfp)) {
		phy->sfp_mode.mode = NULL;
		if (!mode_bit)
			goto check_adv;
		goto cap_apply;
	}
	if (!mode_bit) {
		if (!(old_flags & 1))
			goto check_adv;
		goto reinit_lanes;
	}
	if (!phy->sfp_mode.mode)
		goto cap_apply;

check_adv:
	if (phy_adv_valid(old_flags) && !phy_adv_valid(b.mode_map0))
		goto reinit_lanes;
	goto tail;

cap_apply:
	cap = phy_get_capabilities(phy);
	{
		u32 mb = phy->requested.reserved_20 & 3;

		if (!(cap & 0x100) ||
		    (mb != 1 && (mb == 2 || phy_get_link(phy) == 0 ||
				 (phy->settings.fec.cmd & 3) != 1)))
			phy_update_link_modes(phy, &b);
	}
	goto check_adv;

reinit_lanes:
	if (sfp_type0) {
		phy_reinit_lane(phy);
	} else if (qsfp && phy->group) {
		u16 i;

		for (i = 0; i < phy->group->lanes; i++)
			phy_reinit_lane(phy->group->ports[i]);
	}

tail:
	cap = phy_get_capabilities(phy);
	if (phy->sfp_mode.mode || (cap & 0x100)) {
		const struct phy_ops *ops;

		for (ops = phy->ops; ops; ops = ops->base) {
			if (ops->get_settings) {
				ops->get_settings(phy, &b);
				break;
			}
		}
	}

commit:
	if (b.link == 0) {
		b.speed = 0;
		b.duplex = 0;
	}
	memcpy(cur, &b, sizeof(b));

	if (!phy_adv_valid(cur->sfp_flags))
		phy->state &= ~PHY_ST_EEPROM_OK;
}

/*
 * Vendor FUN_00102388: assign QSFP lane modes from the SFP state and push
 * the selected mode through the backend set_settings callback.
 */
void phy_update_link_modes(struct phy *phy, struct phy_settings_block *req)
{
	struct phy_group one = { .ports = &phy, .lanes = 1 };
	struct phy_group *g;
	struct phy_sfp *sfp;
	u32 state[8], masked[8];
	u32 lane_span = 1;
	bool sfp_type0;
	u16 i;

	sfp_type0 = phy_sfp_of_is_sfp(phy->sfp_of);
	g = sfp_type0 ? &one : phy->group;
	if (!g || !g->ports)
		return;

	for (i = 0; i < g->lanes; i++) {
		struct phy *p = g->ports[i];

		if (p->requested.cmd == 0)
			return;
		if (p->settings.fec.active_fec != 0 &&
		    !(p->settings.fec.active_fec & 1) &&
		    p->requested.fec.cmd == 0)
			return;
	}

	sfp = phy_lane_sfp(phy);
	phy_sfp_get_state(sfp, state);

	for (i = 0; i < g->lanes; i++) {
		struct phy *p = g->ports[i];
		u32 v = state[i] & 0xfffcfbcf;

		if (p->state & PHY_ST_ENABLED)
			v |= 0x20000;
		if (sfp_type0 || phy_is_lane0(p)) {
			/* phy+0x100 aliases requested.reserved_20 */
			if (p->requested.reserved_20 & 0x04)
				v |= 0x30;
			if (p->requested.autoneg == 0)
				v |= 0x400;
			if (p->requested.reserved_20 & 0x10)
				v |= 0x10000;
		}
		masked[i] = v;
	}

	if (phy_sfp_set_state(sfp, masked))
		return;
	if (!phy_adv_valid(req->sfp_flags))
		return;

	if (phy_sfp_of_is_qsfp(phy->sfp_of) && g->lanes) {
		u32 idx = 0, w0, w1, v;
		struct phy *port;

		for (i = 0; i < g->lanes; i++) {
			if (g->ports[i] == phy) {
				idx = i;
				break;
			}
		}
		w0 = 1 - idx;
		w1 = idx;
		for (;;) {
			v = (w0 + w1) & 0xff;
			if (g->lanes <= w1)
				break;
			port = g->ports[w1];
			w1++;
			if (!(port->state & PHY_ST_ENABLED))
				break;
		}
		lane_span = v;
	}

	for (i = 0; i < g->lanes; i++) {
		struct phy *p = g->ports[i];
		unsigned long modes[2];
		struct phy_link_mode *mode;
		struct phy_settings_block copy;

		if (!(p->state & PHY_ST_ENABLED))
			continue;

		mode = phy_calc_link_modes(p, req, modes);
		if (!mode) {
			u8 cur = 0;

			if (p->sfp_mode.mode)
				cur = ((struct phy_link_mode *)
				       p->sfp_mode.mode)->mode;
			printk("%s: %s lane %d no link mode, curr %d\n",
			       phy_name(p), "phy_qsfp_set_settings", i, cur);
			if (p->sfp_mode.mode)
				phy_reinit_lane(p);
			continue;
		}

		memcpy(&copy, PHY_REQUESTED_BLOCK(p), sizeof(copy));
		if ((mode == p->sfp_mode.mode) &&
		    (i == p->sfp_mode.lane))
			continue;
		if ((mode->lanes - 1) & i)
			continue;
		if (mode->lanes + i > g->lanes)
			continue;

		pr_info("%s: %s lane %d set to mode %d lane_count %d\n",
			phy_name(p), "phy_qsfp_set_settings", i, mode->mode,
			mode->lanes);
		if (mode->lanes > 1) {
			u32 j;

			for (j = i; j < mode->lanes + i; j++)
				phy_reinit_lane(g->ports[j]);
		}
		p->sfp_mode.mode = mode;
		p->sfp_mode.lane = i;
		p->sfp_mode.data0 = modes[0];
		p->sfp_mode.data1 = modes[1];
		copy.reserved_20 = (copy.reserved_20 & ~3U) | 2U;
		{
			const struct phy_ops *ops;

			for (ops = p->ops; ops; ops = ops->base) {
				if (ops->set_settings) {
					ops->set_settings(p, &copy);
					break;
				}
			}
		}
	}
}

/*
 * Vendor 0x101fe0.  Returns the selected table entry or NULL.  The forced
 * single-lane mode index lives at phy+0x108, which aliases byte 4 of the
 * requested mode_map0 bitmap (the vendor overlays the fields; see the
 * PHY_FORCED_MODE macro in phy_helper.h).
 */
struct phy_link_mode *phy_calc_link_modes(struct phy *phy,
					  struct phy_settings_block *req,
					  unsigned long *modes)
{
	const struct phy_link_mode *e;
	u64 m0, m1;
	u32 lane_span = 1;
	unsigned int i;

	if (phy->requested.autoneg == 1) {
		m0 = phy->settings.supported[0];
		m1 = phy->settings.supported[1];
		modes[0] = m0;
		modes[1] = m1;
		m0 = phy->requested.advertising[0] & m0;
		modes[0] = m0;
		modes[0] = req->mode_map0 & m0;
		m1 = phy->requested.advertising[1] & m1;
		modes[1] = m1;
		modes[1] = req->mode_map1 & m1;
	} else {
		unsigned int forced = PHY_FORCED_MODE(phy);

		modes[0] = 0;
		modes[1] = 0;
		if (phy_link_mode_test((const u64 *)phy->settings.supported, forced))
			phy_link_mode_set((u64 *)modes, forced);
	}

	if (phy_sfp_of_is_qsfp(phy->sfp_of) && phy->group) {
		u32 idx = 0, w0, w1, v;
		struct phy *p;

		for (i = 0; i < phy->group->lanes; i++) {
			if (phy->group->ports[i] == phy) {
				idx = i;
				break;
			}
		}
		w0 = 1 - idx;
		w1 = idx;
		for (;;) {
			v = (w0 + w1) & 0xff;
			if (phy->group->lanes <= w1)
				break;
			p = phy->group->ports[w1];
			w1++;
			if (!(p->state & PHY_ST_ENABLED))
				break;
		}
		lane_span = v;
	}

	if (phy_sfp_of_is_sfp(phy->sfp_of)) {
		struct phy_sfp *sfp = phy_lane_sfp(phy);

		if (phy_sfp_has_adv_ctrl(sfp)) {
			u32 legacy = 0;
			unsigned int bit;

			for_each_set_bit(bit, modes, 0x5c) {
				switch (bit) {
				case 0x30: legacy |= 0x80; break;
				case 0x2f: legacy |= 0x40; break;
				case 0x0c: legacy |= 0x100; break;
				case 5: legacy |= 0x20; break;
				case 4: legacy |= 0x10; break;
				case 3: legacy |= 0x08; break;
				case 2: legacy |= 0x04; break;
				case 0: legacy |= 0x01;
					fallthrough;
				case 1: legacy |= 0x02; break;
				default: break;
				}
			}
			phy_sfp_copper_set_link_modes(sfp, legacy);
		}

		if (phy->requested.autoneg == 1) {
			bool all_clear = !(modes[0] & 0x3f) &&
					 !(modes[1] & 0x18);

			if (!phy_sfp_has_mac_mode_ctrl(sfp) ||
			    !(modes[0] & BIT_ULL(47)) || all_clear) {
				if (phy_sfp_has_rate_matching(sfp) &&
				    find_next_bit(modes, 0x5c, 0) != 0x5c) {
					u64 isect[2];

					isect[0] = phy->settings.supported[0] &
						   req->mode_map0;
					isect[1] = phy->settings.supported[1] &
						   req->mode_map1;
					for (i = 0; i < ARRAY_SIZE(phy_link_mode_table); i++) {
						e = &phy_link_mode_table[i];
						if (phy_link_mode_test((const u64 *)isect, e->mode))
							return (struct phy_link_mode *)e;
					}
				}
			} else {
				u32 speed = phy_sfp_get_copper_speed(sfp);

				if (speed != 2500)
					speed = 1000;
				for (i = 0; i < ARRAY_SIZE(phy_link_mode_table); i++) {
					e = &phy_link_mode_table[i];
					if (e->speed <= speed &&
					    phy_link_mode_test((const u64 *)modes, e->mode))
						return (struct phy_link_mode *)e;
				}
			}
		}
	}

	for (i = 0; i < ARRAY_SIZE(phy_link_mode_table); i++) {
		e = &phy_link_mode_table[i];
		if (phy->requested.autoneg == 1) {
			if (!phy_link_mode_test((const u64 *)modes, e->mode))
				continue;
			if (e->lanes <= lane_span)
				return (struct phy_link_mode *)e;
			modes[e->mode >> 6] &= ~(1UL << (e->mode & 63));
		} else {
			if (e->mode != PHY_FORCED_MODE(phy))
				continue;
			if (phy_link_mode_test((const u64 *)modes, e->mode))
				return (struct phy_link_mode *)e;
		}
	}
	return NULL;
}

/* ------------------------------------------------------- init / exit */

int phy_core_init(void)
{
	timer_setup(&phy_poll_timer_obj, phy_poll_timer_fn, 0);
	INIT_WORK(&phy_poll_work, phy_poll_task);
	return 0;
}

void phy_core_exit(void)
{
	timer_delete_sync(&phy_poll_timer_obj);
	cancel_work_sync(&phy_poll_work);
}
