// SPDX-License-Identifier: GPL-2.0
/*
 * switch_type.c - switch_type registry and device-tree node lookup.
 *
 * Reconstructed from RouterOS 7.26beta7 arm64 switch.ko (Linux 5.6.3):
 *
 *	register_switch_type	0x100c08
 *	unregister_switch_type	0x100c30
 *	switch_find_type	0x100c50
 *	switch_find_node	0x101b20
 *	switch_find_node_next	0x101ca0
 *
 * The registry is an intrusive circular list: struct switch_type embeds the
 * list_head at +0x00 and the family id at +0x10 (see switch.h; the layout is
 * proven by the alder_eth.ko switch_type instance).
 */
#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/list.h>
#include <linux/netdevice.h>
#include <linux/of.h>
#include <linux/of_platform.h>
#include <linux/string.h>
#include <linux/slab.h>
#include <linux/log2.h>
#include <linux/err.h>
#include "switch.h"

/* --------------------------------------------------------------------- */
/* registry                                                              */

static LIST_HEAD(switch_type_list);

/*
 * register_switch_type - vendor 0x100c08.
 *
 * Vendor disassembly:
 *	head = &switch_type_list;
 *	type->list.next = head->next; head->next->prev = type;
 *	type->list.prev = head; head->next = type;
 * which is list_add(&type->list, head).  The vendor takes no lock because
 * types register from module_init before any switch device exists.
 */
void register_switch_type(struct switch_type *type)
{
	list_add(&type->list, &switch_type_list);
}
EXPORT_SYMBOL(register_switch_type);

/*
 * unregister_switch_type - vendor 0x100c30.
 * list_del() followed by the vendor's LIST_POISON1/2 values, which is
 * exactly what list_del() itself writes.
 */
void unregister_switch_type(struct switch_type *type)
{
	list_del(&type->list);
}
EXPORT_SYMBOL(unregister_switch_type);

/*
 * switch_find_type - vendor 0x100c50.
 * Walks the registry comparing the id at +0x10; returns 1 on match, 0 if the
 * list is exhausted.  The vendor passes the id by pointer.
 */
int switch_find_type(const int *id)
{
	struct switch_type *type;

	list_for_each_entry(type, &switch_type_list, list) {
		if (type->id == *id)
			return 1;
	}
	return 0;
}
EXPORT_SYMBOL(switch_find_type);

/*
 * switch_type_lookup - registry lookup returning the matched type.
 *
 * switch_find_type() above is the vendor 0x100c50 entry point and only
 * reports presence.  switch_init_add_overhead() (vendor 0x108380) needs the
 * struct itself, so this performs the same walk with the same comparison.
 */
static struct switch_type *switch_type_lookup(int id)
{
	struct switch_type *type;

	list_for_each_entry(type, &switch_type_list, list) {
		if (type->id == id)
			return type;
	}
	return NULL;
}

/* --------------------------------------------------------------------- */
/* device-tree walkers (vendor 0x101b20 / 0x101ca0)                      */

/*
 * Vendor match table at .rodata+0x628: 22 of_device_id entries (0xc8 bytes
 * each: name[32] + type[32] + compatible[128] + data, same layout in 5.6.3
 * and 6.18) followed by the all-zero terminator at .rodata+0x1758.
 *
 * Enumerated from the vendor switch.ko .rela.rodata addends and the
 * {u32,u32} descriptor bytes at .rodata+0x1820..0x18c0 (both vendor copies
 * are sha256 f933371fb3167aefde9a4c4e0c5b2c35e548ac601c44d26b856f6cc0e45e7054).
 * switch_init_of() consumes a descriptor as mac->id = data[0] and
 * mac->variant = data[1].  Vendor table order is preserved below.  The
 * generic "rb,switch" node has NULL data on purpose: alder_eth's
 * dts_load_data_planes_delayed() must still initialise its data plane, and
 * "rb,switch-alder-ppe" carries {0x29,0x29} (Alder PPE family id 0x29).
 */
struct switch_of_cfg {
	u32 port_count;
	u32 max_ports;
};

static const struct switch_of_cfg switch_cfg_98dx226s = { 16, 27 };
static const struct switch_of_cfg switch_cfg_98dx8525 = { 17, 23 };
static const struct switch_of_cfg switch_cfg_98dx3255 = { 17, 29 };
static const struct switch_of_cfg switch_cfg_98dx2528 = { 16, 31 };
static const struct switch_of_cfg switch_cfg_98dx2521 = { 16, 46 };
static const struct switch_of_cfg switch_cfg_98cx8410 = { 17, 32 };
static const struct switch_of_cfg switch_cfg_98dx4310 = { 17, 25 };
static const struct switch_of_cfg switch_cfg_mv88e6341 = { 33, 33 };
static const struct switch_of_cfg switch_cfg_mv88e6191x = { 28, 30 };
static const struct switch_of_cfg switch_cfg_98dx7335 = { 50, 36 };
static const struct switch_of_cfg switch_cfg_98dx7335m = { 50, 49 };
static const struct switch_of_cfg switch_cfg_98dx4550m = { 50, 43 };
static const struct switch_of_cfg switch_cfg_98dx3510 = { 50, 37 };
static const struct switch_of_cfg switch_cfg_98dx3530 = { 50, 42 };
static const struct switch_of_cfg switch_cfg_98dx3550 = { 50, 38 };
static const struct switch_of_cfg switch_cfg_98dx1508m = { 50, 40 };
static const struct switch_of_cfg switch_cfg_98dx2556 = { 50, 47 };
static const struct switch_of_cfg switch_cfg_98dx2588 = { 50, 48 };
static const struct switch_of_cfg switch_cfg_mt7531ae = { 51, 39 };
static const struct switch_of_cfg switch_cfg_alder_ppe = { 41, 41 };
static const struct switch_of_cfg switch_cfg_atheros8327 = { 7, 7 };

static const struct of_device_id switch_of_match[] = {
	/* vendor #0, data @ .rodata+0x18c0 */
	{ .compatible = "rb,switch-98dx226s", .data = &switch_cfg_98dx226s },
	/* vendor #1, data @ .rodata+0x18a8 ({17,23}; recovered table had {16,31}) */
	{ .compatible = "rb,switch-98dx8525", .data = &switch_cfg_98dx8525 },
	/* vendor #2, data @ .rodata+0x18a0 */
	{ .compatible = "rb,switch-98dx3255", .data = &switch_cfg_98dx3255 },
	/* vendor #3, data @ .rodata+0x18b8 */
	{ .compatible = "rb,switch-98dx2528", .data = &switch_cfg_98dx2528 },
	/* vendor #4, data @ .rodata+0x18b0 */
	{ .compatible = "rb,switch-98dx2521", .data = &switch_cfg_98dx2521 },
	/* vendor #5, data @ .rodata+0x1898 */
	{ .compatible = "rb,switch-98cx8410", .data = &switch_cfg_98cx8410 },
	/* vendor #6, data @ .rodata+0x1890 */
	{ .compatible = "rb,switch-98dx4310", .data = &switch_cfg_98dx4310 },
	/* vendor #7, data @ .rodata+0x1888 */
	{ .compatible = "rb,switch-mv88e6341", .data = &switch_cfg_mv88e6341 },
	/* vendor #8, data @ .rodata+0x1880 */
	{ .compatible = "rb,switch-mv88e6191x", .data = &switch_cfg_mv88e6191x },
	/* vendor #9: no relocation at data field .rodata+0xdf0 -> NULL data */
	{ .compatible = "rb,switch", .data = NULL },
	/* vendor #10, data @ .rodata+0x1878 */
	{ .compatible = "rb,switch-98dx7335", .data = &switch_cfg_98dx7335 },
	/* vendor #11, data @ .rodata+0x1870 */
	{ .compatible = "rb,switch-98dx7335m", .data = &switch_cfg_98dx7335m },
	/* vendor #12, data @ .rodata+0x1868 */
	{ .compatible = "rb,switch-98dx4550m", .data = &switch_cfg_98dx4550m },
	/* vendor #13, data @ .rodata+0x1860 */
	{ .compatible = "rb,switch-98dx3510", .data = &switch_cfg_98dx3510 },
	/* vendor #14, data @ .rodata+0x1858 */
	{ .compatible = "rb,switch-98dx3530", .data = &switch_cfg_98dx3530 },
	/* vendor #15, data @ .rodata+0x1850 */
	{ .compatible = "rb,switch-98dx3550", .data = &switch_cfg_98dx3550 },
	/* vendor #16, data @ .rodata+0x1848 */
	{ .compatible = "rb,switch-98dx1508m", .data = &switch_cfg_98dx1508m },
	/* vendor #17, data @ .rodata+0x1840 */
	{ .compatible = "rb,switch-98dx2556", .data = &switch_cfg_98dx2556 },
	/* vendor #18, data @ .rodata+0x1838 */
	{ .compatible = "rb,switch-98dx2588", .data = &switch_cfg_98dx2588 },
	/* vendor #19, data @ .rodata+0x1830 */
	{ .compatible = "rb,switch-mt7531ae", .data = &switch_cfg_mt7531ae },
	/* vendor #20, data @ .rodata+0x1828 ({0x29,0x29}) */
	{ .compatible = "rb,switch-alder-ppe", .data = &switch_cfg_alder_ppe },
	/* vendor #21, data @ .rodata+0x1820 */
	{ .compatible = "rb,switch-atheros8327", .data = &switch_cfg_atheros8327 },
	{ }
};

/*
 * switch_find_node - vendor 0x101b20.
 *
 * Returns the first device-tree node, starting at @from (or the root when
 * @from is NULL), that matches the switch compatible table, with a reference
 * held.  @data_out, when non-NULL, receives match->data.
 *
 * ADAPTED: the vendor implements the search as a hand-rolled parent/child
 * loop with paired of_get_next_parent()/of_node_put() walks.  This keeps the
 * same match set and reference ownership but uses a plain depth-first walk:
 * search @from's subtree, then walk up releasing intermediate nodes.  The
 * vendor's dereference of the device_node parent field at +0x40 is not
 * available in 6.18, so ancestors are obtained with of_get_parent().
 */
struct device_node *switch_find_node(struct device_node *from, void **data_out)
{
	struct device_node *start = from;
	struct device_node *node, *parent, *child, *anc, *up;
	const struct of_device_id *match;

	if (!from)
		node = of_node_get(of_root);
	else
		node = from;

	match = of_match_node(switch_of_match, node);
	if (match) {
		struct device_node *ret = of_node_get(node);

		if (data_out)
			*data_out = (void *)match->data;
		if (!start)
			of_node_put(of_root);
		if (!ret)
			pr_info("%s: no matching node found\n", "switch_find_node");
		return ret;
	}

	/* depth-first from @node; on backtrack release intermediate nodes */
	parent = node;
	child = NULL;
	for (;;) {
		struct device_node *next = of_get_next_child(parent, child);

		if (!next) {
			if (parent == start)
				break;
			child = NULL;
			anc = parent;
			parent = of_get_parent(anc);
			if (anc != node)
				of_node_put(anc);
			continue;
		}
		child = next;
		match = of_match_node(switch_of_match, child);
		if (!match) {
			parent = child;
			child = NULL;
			continue;
		}
		if (data_out)
			*data_out = (void *)match->data;
		/* release the ancestors above the match, as the vendor does */
		for (anc = parent; anc && anc != start; anc = up) {
			up = of_get_parent(anc);
			if (anc != node)
				of_node_put(anc);
		}
		if (!start)
			of_node_put(of_root);
		return child;
	}

	if (!start)
		of_node_put(of_root);
	pr_info("%s: no matching node found\n", "switch_find_node");
	return NULL;
}
EXPORT_SYMBOL(switch_find_node);

/*
 * switch_find_node_next - vendor 0x101ca0.
 *
 * Returns the next matching switch node among @from's siblings, or NULL.
 *
 * ADAPTED: the vendor reads the parent pointer straight out of the
 * device_node at +0x40; 6.18 hides that field, so of_get_parent() is used.
 * The parent reference is dropped before returning.
 */
struct device_node *switch_find_node_next(struct device_node *from,
					  void **data_out)
{
	struct device_node *parent, *child, *found;

	if (data_out)
		*data_out = NULL;
	if (!from)
		return NULL;

	parent = of_get_parent(from);
	if (!parent)
		return NULL;

	found = NULL;
	child = from;
	while ((child = of_get_next_child(parent, child))) {
		found = switch_find_node(child, data_out);
		if (found)
			break;
	}
	of_node_put(parent);
	return found;
}
EXPORT_SYMBOL(switch_find_node_next);

/* --------------------------------------------------------------------- */
/* device-tree / port-map initialisation                                 */

/*
 * switch_init_of - vendor 0x108a28 (exported).
 *
 * Backend entry point: records the DT node, reads the board MAC (or the
 * per-port seed), applies the optional "overhead" property and calls
 * switch_init_add_overhead().  The vendor function is void and ignores the
 * init result.  ADAPTED: returns that result as int so a probe failure is
 * visible to the backend instead of being swallowed.
 */
int switch_init_of(struct switch_mac *mac, struct device_node *node,
		   const u32 *data)
{
	u8 mac_addr[ETH_ALEN] = { 0 };
	u32 overhead = 0;

	if (!mac || !node)
		return -EINVAL;

	mac->of_node = node;
	switch_get_mac(node, mac_addr);
	if (data) {
		mac->id = data[0];
		mac->variant = data[1];
	}
	of_property_read_variable_u32_array(node, "overhead", &overhead, 1, 0);
	return switch_init_add_overhead(mac, NULL, mac_addr, (int)overhead);
}
EXPORT_SYMBOL(switch_init_of);

/*
 * switch_init_add_overhead - vendor 0x108380 (exported).
 *
 * Resolves the switch_type when the backend did not preset one, allocates
 * the tx rings, FDB/bond arrays and multicast container, creates every port
 * (from @port_map or from mac->of_node's children), builds the lane groups,
 * initialises the stat-group bitmaps, runs the backend init/reset hooks,
 * computes max_tx_buffers_per_port and links the mac into switch_macs.
 *
 * @mac_addr is the six-byte seed for the first front-panel port.  The vendor
 * advances the caller's buffer in place via the port constructor; a mutable
 * local copy is advanced here so the public const signature stays honest and
 * the per-port address sequence is unchanged.
 *
 * ADAPTED (everything else follows the vendor control flow):
 *  - NULL mac/mac->dev, an oversized queue count and out-of-range port ids
 *    are rejected instead of corrupting adjacent state.
 *  - the vendor's two brk #0x800 sites (missing lane group, zero port count)
 *    become -EINVAL; a failing lane-0 phy_group_alloc() propagates its error
 *    instead of the vendor's accidental "return 0".
 *  - stat-group queue ids are bounded to 0..127 and the loop to the four
 *    recovered 0x3f0-byte groups.
 *  - switch_mdb_destroy() releases the mdb container (the vendor's kfree()
 *    is decompiler elision of a kmem_cache_free()), and the DT walk drops the
 *    failing child reference.
 */
int switch_init_add_overhead(struct switch_mac *mac, const u32 *port_map,
			     const u8 *mac_addr, int overhead)
{
	struct switch_type *type;
	u8 mac_buf[ETH_ALEN];
	u32 i, nq;
	int ret;

	if (!mac || !mac->dev || !mac_addr)
		return -EINVAL;

	mac->stopping = 0;
	type = mac->type;
	if (!type) {
		/*
		 * Vendor id/variant reconciliation: an id of zero is the
		 * variant, and a missing variant is the id.
		 */
		if (mac->id == 0) {
			if (mac->variant)
				mac->id = mac->variant;
		} else if (mac->variant == 0) {
			mac->variant = mac->id;
		}

		if (list_empty(&switch_type_list)) {
			ret = -ENOENT;
			goto err;
		}
		type = switch_type_lookup((int)mac->id);
		if (!type) {
			ret = -ENOENT;
			goto err;
		}
		mac->type = type;

		if (!is_power_of_2(mac->tx_buffer_count)) {
			printk("switch: tx_buffer_count must be power of 2\n");
			ret = -EINVAL;
			goto err;
		}
		mac->stat_count = 1;
		mac->reserved_c0 = -1;
		mac->unknown_c4 = 0xffffffff;

		/*
		 * The vendor only allocates the per-queue rings on this path;
		 * a backend-preset type is expected to have done so itself.
		 */
		nq = mac->dev->num_tx_queues;
		if (nq > ARRAY_SIZE(mac->tx_queues)) {	/* ADAPTED */
			ret = -EINVAL;
			goto err;
		}
		for (i = 0; i < nq; i++) {
			mac->tx_queues[i].ring =
				kmalloc(mac->tx_buffer_count, GFP_KERNEL);
			if (!mac->tx_queues[i].ring) {
				ret = -ENOMEM;
				goto err;
			}
		}
	}

	if (type->fdb_size) {
		mac->fdb = kzalloc(type->fdb_size, GFP_KERNEL);
		if (!mac->fdb) {
			ret = -ENOMEM;
			goto err;
		}
	}
	if (type->bond_count) {
		mac->bonds = kzalloc((size_t)type->bond_count * 0x28,
				     GFP_KERNEL);
		if (!mac->bonds) {
			ret = -ENOMEM;
			goto err;
		}
	}
	if (type->mdb_set || type->mdb_update || type->update_mc_flooding) {
		ret = switch_mdb_create(mac);
		if (ret)
			goto err;
	}

	memcpy(mac_buf, mac_addr, ETH_ALEN);
	if (!mac->of_node) {
		if (!port_map) {
			printk("switch: no port map\n");
			ret = -EINVAL;
			goto err;
		}
		for (i = 0; port_map[i] != 0xffffffff; i++) {
			u32 e = port_map[i];
			u32 cfg = e >> 16;
			u32 lanes = (cfg & 0x1240) ? 4 : 1;

			ret = switch_port_create(mac, (int)(e & 0xffff), cfg,
						 mac_buf, lanes, NULL);
			if (ret)
				goto err;
		}
	} else {
		struct device_node *child;

		for_each_child_of_node(mac->of_node, child) {
			ret = switch_init_of_port(mac, child, mac_buf);
			if (ret) {
				of_node_put(child);
				goto err;
			}
		}
	}

	if (!mac->port_count) {
		printk("switch: no ports\n");
		ret = -EINVAL;
		goto err;
	}

	type->overhead += overhead;

	/*
	 * Attach every multi-lane port to the PHY group owned by its lane 0
	 * port; lane 0 allocates the group itself.  cfg bits 6/9 select the
	 * qsfp families and bit 12 the qsfp56 family.
	 */
	for (i = 0; i < mac->port_count; i++) {
		struct switch_port *port = mac->ports[i];
		struct switch_phy_group *group;
		struct switch_port *leader;
		u32 lanes, lane;

		if (!port)	/* ADAPTED */
			continue;
		if (!(port->cfg & 0x240) && !(port->cfg & 0x1000))
			continue;

		lanes = port->lanes;
		lane = lanes ? port->id % lanes : port->id;
		if (lane) {
			leader = mac->ports_by_id[port->id &
						  (u32)(-(int)lanes)];
			if (!leader || !leader->phy.group) {
				/* vendor executes brk #0x800 here */
				ret = -EINVAL;
				goto err;
			}
			group = leader->phy.group;
			if (lane >= group->lanes) {	/* ADAPTED */
				ret = -EINVAL;
				goto err;
			}
			port->phy.group = group;
			group->ports[lane] = &port->phy;
		} else {
			if (!phy_group_alloc) {	/* ADAPTED: weak helper */
				ret = -EPROBE_DEFER;
				goto err;
			}
			group = phy_group_alloc(lanes, NULL);
			if (IS_ERR(group)) {
				ret = PTR_ERR(group);
				goto err;
			}
			port->phy.group = group;
			group->ports[0] = &port->phy;
		}
	}

	if (type->init) {
		ret = type->init(mac);
		if (ret)
			goto err;
	}
	if (type->reset)
		type->reset(mac);

	/*
	 * Stat-group queue bitmaps.  An all-zero stat_group_count defaults to
	 * stat_count unless the backend asks to skip the bitmap setup.
	 */
	{
		bool build = true;

		if (!mac->stat_group_count) {
			mac->stat_group_count = mac->stat_count;
			if ((type->flags2 & 1) || !mac->stat_count)
				build = false;
		} else if (type->flags2 & 1) {
			build = false;
		}

		if (build) {
			for (i = 0; i < mac->stat_group_count; i++) {
				const u16 *qm = type->queue_map;
				u64 *bits;

				if (i >= 4)	/* ADAPTED: four groups exist */
					break;
				bits = (u64 *)(mac->stat_values + i * 0x3f0);
				bits[0] = 0;
				bits[1] = 0;
				if (!qm || qm[0] == 0xffff)
					continue;
				for (;;) {
					s16 q = (s16)qm[1];

					/* ADAPTED: vendor only checks q >= 0 */
					if (q >= 0 && q < 128)
						bits[q >> 6] |=
							1ULL << (q & 0x3f);
					if (qm[8] == 0xffff)
						break;
					qm += 8;
				}
			}
		}
	}

	for (i = 0; i < mac->port_count; i++) {
		if (mac->ports[i] && phy_setup)	/* ADAPTED: weak helper */
			phy_setup(&mac->ports[i]->phy);
	}

	mac->max_tx_buffers_per_port =
		mac->tx_buffer_count / mac->port_count -
		(u32)type->tx_reserve;

	/*
	 * Vendor 0x108118: the format labels do not match the values passed
	 * (stat_count lands in "cpu_port_count" and stat_group_count in
	 * "stat_count").  Reproduce the vendor argument order exactly; the
	 * first string is mac->dev, whose first member is the interface name.
	 */
	printk("%s: max_tx_buffers_per_port=%d, tx_buffer_count=%d, cpu_port_count=%d, stat_count=%d, port_count=%d, max_tx_buffers_per_pack=%d, num_tx_queues:%d\n",
	       mac->dev->name, mac->max_tx_buffers_per_port,
	       mac->tx_buffer_count, mac->stat_count, mac->stat_group_count,
	       mac->port_count, type->tx_reserve,
	       mac->dev->num_tx_queues);

	if (!mac->switch_macs.prev)
		list_add(&mac->switch_macs, &switch_macs);

	return 0;

err:
	nq = mac->dev ? mac->dev->num_tx_queues : 0;
	if (nq > ARRAY_SIZE(mac->tx_queues))	/* ADAPTED */
		nq = ARRAY_SIZE(mac->tx_queues);
	for (i = 0; i < nq; i++) {
		if (mac->tx_queues[i].ring) {
			kfree(mac->tx_queues[i].ring);
			mac->tx_queues[i].ring = NULL;
		}
	}

	switch_free_ports(mac);

	type = mac->type;
	if (!type)
		return ret;
	if (type->fdb_size && mac->fdb) {
		kfree(mac->fdb);
		mac->fdb = NULL;
	}
	if (type->bond_count && mac->bonds) {
		kfree(mac->bonds);
		mac->bonds = NULL;
	}
	if (mac->mdb)	/* ADAPTED: matches switch_mdb_create() */
		switch_mdb_destroy(mac);
	return ret;
}
EXPORT_SYMBOL(switch_init_add_overhead);

/* --------------------------------------------------------------------- */
/* lifecycle                                                            */

int switch_type_init(void)
{
	INIT_LIST_HEAD(&switch_type_list);
	return 0;
}

void switch_type_exit(void)
{
}
