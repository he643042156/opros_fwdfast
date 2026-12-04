// SPDX-License-Identifier: GPL-2.0
/*
 * alder_dts.c - device-tree parsing, data-plane scheduling and the vendor
 *               scheduler-table parser (init_dt cluster, WP1).
 *
 * Ported from Ghidra pseudocode:
 *	dts_of_* wrappers		0x100db8 .. 0x101558
 *	dts_node_name_or_null		0x100d98 (FUN_00100d98)
 *	dts_get_value_from_handle	0x1015b8
 *	dts_get_data_plane_port{,_name}	0x100ce8 / 0x100d30
 *	dts_load_data_planes_delayed	0x100ae0
 *	alder_dp_load_schedule		0x100990 (FUN_00100990)
 *	dp_load_work_fun		0x100a48
 *	alder_bswap32			0x101670 (FUN_00101670)
 *	ssdk_read_port_id		0x101678 (FUN_00101678)
 *	ssdk_dt_parse_l0_queue_cfg	0x1016e8 (FUN_001016e8)
 *	ssdk_bootup_shceduler_cfg_get	0x1018d0
 *	dts_edma_of_get_data		0x101da0
 *	alder_edma_dt_cleanup		0x102060 (FUN_00102060)
 */
#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/slab.h>
#include <linux/string.h>
#include <linux/of.h>
#include <linux/of_address.h>
#include <linux/of_platform.h>
#include <linux/clk.h>
#include <linux/ioport.h>
#include <linux/io.h>

#include "alder_eth.h"
#include "alder_edma.h"
#include "alder_ppe.h"
#include "switch.h"

/* --------------------------------------------------------- DT-owned globals */

struct device_node *alder_edma_node;
struct platform_device *alder_edma_pdev;
u32 alder_edma_phys;
void __iomem *alder_edma_base;
struct resource *alder_edma_region;

/* ------------------------------------------------------------ name helper */

const char *dts_node_name_or_null(struct device_node *node)
{
	return node ? node->name : g_str_null;
}

/* ----------------------------------------------------------- generic wrappers */

int dts_of_machine_is_compatible(u32 flags, const char *compat)
{
	const char *shortname = strchr(compat, ',');
	int ret;

	if (shortname && shortname[1])
		shortname++;
	else
		shortname = compat;

	ret = of_machine_is_compatible(compat);
	/* Vendor quiet bit is bit1, not bit0. */
	if (ret && !(flags & 2))
		pr_info(ALDER_ETH_NAME ": '%s' compatible machine detected\n",
			shortname);
	return ret;
}

struct device_node *dts_of_find_node_by_name(u32 flags, const char *name)
{
	struct device_node *node;

	node = of_find_node_by_name(NULL, name);
	if (!node && !(flags & 1))
		pr_err(ALDER_ETH_NAME ": %s: error: Failed to find node named '%s'\n",
		       __func__, name);
	return node;
}

struct device_node *dts_of_find_node_by_name_ex(u32 flags,
						struct device_node *from,
						const char *name)
{
	struct device_node *node;

	/*
	 * of_find_node_by_name() drops the caller's reference to @from while
	 * walking to the next node.  Take an extra reference so our callers
	 * can keep using the parent afterwards, as the vendor source assumes.
	 */
	if (from)
		of_node_get(from);
	node = of_find_node_by_name(from, name);
	if (!node && !(flags & 1))
		pr_err(ALDER_ETH_NAME ": %s: error: Failed to find node named '%s' in '%s'\n",
		       __func__, name, dts_node_name_or_null(from));
	return node;
}

struct platform_device *dts_of_find_device_by_node(u32 flags,
						   struct device_node *node)
{
	struct platform_device *pdev;

	pdev = of_find_device_by_node(node);
	if (!pdev && !(flags & 1))
		pr_err(ALDER_ETH_NAME ": %s: error: Platform device for node '%s' not found\n",
		       __func__, dts_node_name_or_null(node));
	return pdev;
}

static const void *dts_get_property_common(u32 flags,
					   struct device_node *node,
					   const char *name, int *len,
					   bool value)
{
	bool quiet = flags & 1;
	int local_len = 0;
	int *lp = len;
	const void *prop;

	if (!lp && (flags & 4))
		lp = &local_len;

	if (value)
		prop = of_get_property(node, name, lp);
	else
		prop = of_find_property(node, name, lp);

	if (prop && (flags & 4) && *lp < 1) {
		if (!quiet)
			pr_err(ALDER_ETH_NAME ": %s: error: Node '%s' property '%s' size is invalid\n",
			       __func__, dts_node_name_or_null(node), name);
		return NULL;
	}

	if (!prop && !quiet)
		pr_err(ALDER_ETH_NAME ": %s: error: Failed to find property '%s' in node '%s'\n",
		       __func__, name, dts_node_name_or_null(node));

	return prop;
}

struct property *dts_of_find_property(u32 flags, struct device_node *node,
				      const char *name, int *len)
{
	return (struct property *)dts_get_property_common(flags, node, name,
							   len, false);
}

void *dts_of_get_property(u32 flags, struct device_node *node,
			  const char *name, int *len)
{
	return (void *)dts_get_property_common(flags, node, name, len, true);
}

struct clk *dts_of_clk_get_by_name(u32 flags, struct device_node *node,
				   const char *name)
{
	struct clk *clk;
	const char *suffix = "";

	clk = of_clk_get_by_name(node, name);
	if (IS_ERR_OR_NULL(clk) && !(flags & 1)) {
		if (!clk)
			suffix = " (return NULL)";
		pr_err(ALDER_ETH_NAME ": %s: error: Failed to retrieve '%s' clock from node '%s'%s\n",
		       __func__, name, dts_node_name_or_null(node), suffix);
	}
	return clk;
}

int dts_of_property_read_u8(u32 flags, struct device_node *node,
			    const char *name, u8 *out)
{
	int ret;

	ret = of_property_read_variable_u8_array(node, name, out, 1, 0);
	if (ret < 0 && !(flags & 1))
		pr_err(ALDER_ETH_NAME ": %s: error: Failed to read property '%s' from node '%s' [ret=%d]\n",
		       __func__, name, dts_node_name_or_null(node), ret);
	return ret;
}

int dts_of_property_read_u8_array(u32 flags, struct device_node *node,
				  const char *name, u8 *out, size_t count)
{
	int ret;

	ret = of_property_read_variable_u8_array(node, name, out, count, 0);
	if (ret < 0 && !(flags & 1))
		pr_err(ALDER_ETH_NAME ": %s: error: Failed to read property '%s' array from node '%s' [ret=%d]\n",
		       __func__, name, dts_node_name_or_null(node), ret);
	return ret;
}

int dts_of_property_read_u32(u32 flags, struct device_node *node,
			     const char *name, u32 *out)
{
	int ret;

	ret = of_property_read_variable_u32_array(node, name, out, 1, 0);
	if (ret < 0 && !(flags & 1))
		pr_err(ALDER_ETH_NAME ": %s: error: Failed to read property '%s' from node '%s' [ret=%d]\n",
		       __func__, name, dts_node_name_or_null(node), ret);
	return ret;
}

int dts_of_property_read_u32_array(u32 flags, struct device_node *node,
				   const char *name, u32 *out, size_t count)
{
	int ret;

	ret = of_property_read_variable_u32_array(node, name, out, count, 0);
	if (ret < 0 && !(flags & 1))
		pr_err(ALDER_ETH_NAME ": %s: error: Failed to read property '%s' array from node '%s' [ret=%d]\n",
		       __func__, name, dts_node_name_or_null(node), ret);
	return ret;
}

int dts_of_address_to_resource(u32 flags, struct device_node *node, int index,
			       struct resource *res)
{
	int ret;

	ret = of_address_to_resource(node, index, res);
	if (ret && !(flags & 1))
		pr_err(ALDER_ETH_NAME ": %s: error: Failed to get resources from node %s!\n",
		       __func__, dts_node_name_or_null(node));
	return ret;
}

int dts_of_read_property_value(struct device_node *node, const char *name,
			       u32 default_value, u32 *out)
{
	void *prop;
	int len = 0;
	u8 v8;
	int ret;

	*out = default_value;
	prop = dts_of_get_property(1, node, name, &len);
	if (!prop)
		return 0;

	if (len == 4)
		return dts_of_property_read_u32(0, node, name, out);

	if (len == 0) {
		*out = 1;
		return 0;
	}

	if (len == 1) {
		*out = 0;
		ret = dts_of_property_read_u8(0, node, name, &v8);
		if (ret)
			return ret;
		*out = v8;
		return 0;
	}

	pr_err(ALDER_ETH_NAME ": %s: error: Unsupported length %d!\n",
	       __func__, len);
	return -1;
}

int dts_of_read_property_bytes(struct device_node *node, const char *name,
			       u8 *buf, size_t count)
{
	void *prop;
	int len = 0;

	prop = dts_of_get_property(1, node, name, &len);
	if (!prop)
		return -1;

	if (len)
		dts_of_property_read_u8_array(0, node, name, buf, count);

	return 0;
}

void __iomem *dts_of_iomap(u32 flags, struct device_node *node, int index)
{
	void __iomem *base;

	base = of_iomap(node, index);
	if (!base && !(flags & 1))
		pr_err(ALDER_ETH_NAME ": %s: error: Failed to mapping address from device node '%s'\n",
		       __func__, dts_node_name_or_null(node));
	return base;
}

/*
 * Vendor dts_get_value_from_handle 0x1015b8: decode "phy = <&phandle index>"
 * into the phandle node's "reg" base plus the index.  Returns -1 on error.
 */
int dts_get_value_from_handle(struct device_node *node, const char *prop)
{
	struct of_phandle_args args;
	u32 reg = 0;
	int base, ret;

	ret = of_parse_phandle_with_args(node, prop, "#phy-cells", 0, &args);
	if (ret)
		return -1;

	base = (args.args_count == 1) ? args.args[0] : 0;

	ret = of_property_read_variable_u32_array(args.np, "reg", &reg, 1, 0);
	if (ret >= 0) {
		of_node_put(args.np);
		return base + reg;
	}

	pr_err(ALDER_ETH_NAME ": %s: error: %s:%s: cannot read\n",
	       __func__, dts_node_name_or_null(node),
	       dts_node_name_or_null(args.np));
	of_node_put(args.np);
	return -1;
}

/* ------------------------------------------------------- data-plane child */

const char *dts_get_data_plane_port_name(struct device_node *node)
{
	const char *name = NULL;
	int ret;

	if (!node)
		return NULL;
	ret = of_property_read_string(node, "ros-name", &name);
	if (ret || !name || !*name)
		return NULL;
	return name;
}

struct device_node *dts_get_data_plane_port(struct device_node *parent,
					    struct device_node *prev,
					    const char **name_out,
					    u32 *reg_out)
{
	struct device_node *child;
	const char *name = NULL;
	u32 reg = 0;

	if (name_out)
		*name_out = NULL;
	if (reg_out)
		*reg_out = 0;

	for (child = of_get_next_child(parent, prev); child;
	     child = of_get_next_child(parent, child)) {
		name = dts_get_data_plane_port_name(child);
		if (name)
			break;
	}

	if (!child)
		return NULL;

	reg = 0xffffffff;
	dts_of_read_property_value(child, "reg", 0xffffffff, &reg);
	if (name_out)
		*name_out = name;
	if (reg_out)
		*reg_out = reg;
	return child;
}

/* --------------------------------------------------- data-plane load queue */

void alder_dp_load_schedule(int immediate)
{
	unsigned int i;

	if (!netinstall) {
		if (alder_dp_entries) {
			for (i = 0; i < ipq->port_num; i++) {
				if (alder_dp_entries[i].node) {
					unsigned long delay =
						(immediate & 1) ? 100 : 300;

					alder_queue_delayed_work(
						&alder_dp_load_work, delay);
					return;
				}
			}
		}
	}

	pr_info(ALDER_ETH_NAME ": data planes loading finished\n");
	kfree(alder_dp_entries);
	alder_dp_entries = NULL;
}

void dp_load_work_fun(struct work_struct *work)
{
	unsigned int i;

	if (!alder_dp_entries)
		return;

	for (i = 0; i < ipq->port_num; i++) {
		struct alder_dp_entry *entry = &alder_dp_entries[i];

		if (!entry->node)
			continue;

		if (!entry->data ||
		    switch_find_type((const int *)entry->data))
			nss_data_plane_init(entry->pdev, entry->node,
					    entry->data);
		else if (!netinstall)
			continue;	/* vendor retries this entry later */

		entry->node = NULL;
	}

	alder_dp_load_schedule(0);
}

void dts_load_data_planes_delayed(struct platform_device *pdev)
{
	struct device_node *node;
	void *data = NULL;
	unsigned int count = 0;
	u32 type;
	bool available;

	/*
	 * kcalloc, not the vendor's bare __kmalloc: the work function walks
	 * all port_num slots, so unused slots must have node == NULL.
	 */
	alder_dp_entries = kcalloc(ipq->port_num, sizeof(*alder_dp_entries),
				   GFP_KERNEL);
	if (!alder_dp_entries) {
		pr_err(ALDER_ETH_NAME ": %s: error: memory allocation\n",
		       __func__);
		return;
	}

	node = switch_find_node(pdev->dev.of_node, &data);
	while (node) {
		if (count >= ipq->port_num) {
			pr_err(ALDER_ETH_NAME ": %s: error: too much data planes\n",
			       __func__);
			break;
		}

		type = data ? ((const u32 *)data)[1] : 0xffffffff;
		available = of_device_is_available(node);
		pr_info(ALDER_ETH_NAME ": data plane %s (type %d) %s\n",
			node->name, type, available ? "found" : "skip");

		if (available) {
			struct alder_dp_entry *entry =
				&alder_dp_entries[count++];

			entry->pdev = pdev;
			entry->node = node;
			entry->data = data;
		}

		node = switch_find_node_next(node, &data);
	}

	if (!count) {
		pr_err(ALDER_ETH_NAME ": %s: error: no data planes found\n",
		       __func__);
		kfree(alder_dp_entries);
		alder_dp_entries = NULL;
		return;
	}

	if (!netinstall) {
		INIT_DELAYED_WORK(&alder_dp_load_work, dp_load_work_fun);
		alder_dp_work_initialized = true;
		pr_info(ALDER_ETH_NAME ": scheduled %d data plane(s) for loading\n",
			count);
		alder_dp_load_schedule(1);
	} else {
		pr_info(ALDER_ETH_NAME ": %d data plane(s) found\n", count);
		dp_load_work_fun(NULL);
	}
}

/* ------------------------------------------------- scheduler-table parser */

/* Vendor FUN_00101670: __builtin_bswap32 of a raw big-endian DT cell. */
u32 alder_bswap32(u32 value)
{
	u32 v = ((value & 0xff00ff00) >> 8) |
		((value & 0x00ff00ff) << 8);

	return (v >> 16) | (v << 16);
}

/*
 * Vendor FUN_00101678: read "port_id", accepted range [0, 7].
 * Returns 0 on success, -1 on error.
 */
int ssdk_read_port_id(struct device_node *node, u32 *port_id)
{
	int ret;

	ret = dts_of_property_read_u32(0, node, "port_id", port_id);
	if (!ret && *port_id < 8)
		return 0;

	pr_err(ALDER_ETH_NAME ": %s: error: %s: invalid port_id (%d)!\n",
	       __func__, dts_node_name_or_null(node),
	       ret ? -1 : (int)*port_id);
	return -1;
}

/*
 * Vendor FUN_001016e8: fill the L0 queue records for one l0scheduler group.
 * @port_id is the parent port@N property, @queue_prop is "ucast_queue" or
 * "mcast_queue", @loop_pri_prop the matching "*_loop_pri".
 */
void ssdk_dt_parse_l0_queue_cfg(u8 port_id, struct device_node *node,
				const char *queue_prop,
				const char *loop_pri_prop,
				struct alder_sched_cfg *cfg)
{
	const u32 *qlist;
	u32 cfg_bytes[5] = { 0 };
	u32 ucast_max_pri = 8;
	u32 loop_pri = 0;
	u32 n, i;
	int len = 0;
	int rc;

	qlist = dts_of_get_property(1, node, queue_prop, &len);
	if (!qlist)
		return;

	n = len / 4;
	if (dts_of_property_read_u32_array(0, node, "cfg", cfg_bytes, 5))
		return;

	dts_of_property_read_u32(1, node, "ucast_max_pri", &ucast_max_pri);
	rc = dts_of_property_read_u32(1, node, loop_pri_prop, &loop_pri);

	if (rc == 0) {
		u32 q, group, off;

		if (n != 1) {
			pr_err(ALDER_ETH_NAME ": %s: error: should one SP for loop!\n",
			       __func__);
			return;
		}

		q = alder_bswap32(qlist[0]);
		if (q >= 300) {
			pr_err(ALDER_ETH_NAME ": %s: error: %s: invalid parameter for queue (%d)\n",
			       __func__, dts_node_name_or_null(node), q);
			return;
		}

		for (i = 0; i < loop_pri; i++) {
			struct alder_sched_l0_record *r;

			/* Safety bound; vendor trusts the DT. */
			if (q + i >= ARRAY_SIZE(cfg->l0))
				break;

			group = ucast_max_pri ? i / ucast_max_pri : 0;
			off = i - group * ucast_max_pri;

			r = &cfg->l0[q + i];
			r->queues = (u8)n;
			r->port_id = port_id;
			r->cfg1 = (u8)(cfg_bytes[1] + off);
			r->cfg2 = (u8)(cfg_bytes[2] + i);
			r->cfg3 = (u8)(cfg_bytes[3] + off);
			r->cfg4 = (u8)(cfg_bytes[4] + i);
			r->cfg0 = (u8)(cfg_bytes[0] + group);
		}
		return;
	}

	for (i = 0; i < n; i++) {
		struct alder_sched_l0_record *r;
		u32 q = alder_bswap32(qlist[i]);

		if (q >= 300) {
			pr_err(ALDER_ETH_NAME ": %s: error: %s: invalid parameter for queue (%d)\n",
			       __func__, dts_node_name_or_null(node), q);
			return;
		}

		r = &cfg->l0[q];
		r->queues = 1;
		r->port_id = port_id;
		r->cfg1 = (u8)cfg_bytes[1];
		r->cfg2 = (u8)cfg_bytes[2];
		r->cfg3 = (u8)cfg_bytes[3];
		r->cfg4 = (u8)cfg_bytes[4];
		r->cfg0 = (u8)cfg_bytes[0];
	}
}

static int ssdk_read_queue_pair(struct device_node *node, const char *name,
				u16 out[2])
{
	u32 v[2];
	int ret;

	ret = dts_of_property_read_u32_array(0, node, name, v, 2);
	if (ret)
		return -1;
	out[0] = (u16)v[0];
	out[1] = (u16)v[1];
	return 0;
}

static int ssdk_read_byte_pair(struct device_node *node, const char *name,
			       u8 out[2])
{
	u32 v[2];
	int ret;

	ret = dts_of_property_read_u32_array(0, node, name, v, 2);
	if (ret)
		return -1;
	out[0] = (u8)v[0];
	out[1] = (u8)v[1];
	return 0;
}

/*
 * Parse one l1scheduler group.  Returns true when parsing should stop (any
 * malformed property), matching the vendor's "goto l0scheduler" behaviour.
 */
static bool ssdk_parse_l1_group(struct device_node *grp, u32 port_id,
				struct alder_sched_cfg *cfg)
{
	const u32 *sp_raw;
	u32 cfg_bytes[4];
	u32 loop_pri = 0;
	u32 n, i;
	int len = 0;

	sp_raw = dts_of_get_property(0, grp, "sp", &len);
	if (!sp_raw)
		return true;

	n = len / 4;

	if (dts_of_property_read_u32_array(0, grp, "cfg", cfg_bytes, 4))
		return true;

	if (dts_of_property_read_u32(1, grp, "sp_loop_pri", &loop_pri)) {
		for (i = 0; i < n; i++) {
			struct alder_sched_l1_record *r;
			u32 sp = alder_bswap32(sp_raw[i]);

			if (sp > 63) {
				pr_err(ALDER_ETH_NAME ": %s: error: %s: invalid sp (%d)\n",
				       __func__, dts_node_name_or_null(grp),
				       sp);
				return true;
			}

			r = &cfg->l1[sp];
			r->valid = 1;
			r->port_id = (u8)port_id;
			r->cfg0 = (u8)cfg_bytes[0];
			r->cfg1 = (u8)cfg_bytes[1];
			r->cfg2 = (u8)cfg_bytes[2];
			r->cfg3 = (u8)cfg_bytes[3];
		}
		return false;
	}

	if (n != 1) {
		pr_err(ALDER_ETH_NAME ": %s: error: should one SP for loop!\n",
		       __func__);
		return true;
	}

	{
		u32 sp = alder_bswap32(sp_raw[0]);

		if (sp > 63) {
			pr_err(ALDER_ETH_NAME ": %s: error: %s: invalid sp (%d)\n",
			       __func__, dts_node_name_or_null(grp), sp);
			return true;
		}

		for (i = 0; i < loop_pri; i++) {
			struct alder_sched_l1_record *r;
			u32 idx = sp + i;

			/* Safety bound; vendor relies on the DT being sane. */
			if (idx > 63)
				break;

			r = &cfg->l1[idx];
			r->valid = 1;
			r->port_id = (u8)port_id;
			r->cfg0 = (u8)(cfg_bytes[0] + (i & 7));
			r->cfg1 = (u8)(cfg_bytes[1] + i);
			r->cfg2 = (u8)(cfg_bytes[2] + (i & 7));
			r->cfg3 = (u8)(cfg_bytes[3] + i);
		}
	}

	return false;
}

int ssdk_bootup_shceduler_cfg_get(struct alder_sched_cfg *cfg)
{
	struct device_node *sw, *res, *cfg_node, *port, *grp, *l1, *l0;

	memset(cfg, 0, sizeof(*cfg));

	sw = dts_of_find_node_by_name(0, "ess-switch");
	if (!sw)
		return -1;

	res = dts_of_find_node_by_name_ex(0, sw, "port_scheduler_resource");
	if (!res)
		return -1;

	for (grp = of_get_next_available_child(res, NULL); grp;
	     grp = of_get_next_available_child(res, grp)) {
		struct alder_sched_resource *r;
		u32 port_id;

		if (!strcasecmp(grp->name, "reserved")) {
			r = &cfg->reserved;
		} else {
			if (ssdk_read_port_id(grp, &port_id))
				return -1;
			r = &cfg->resource[port_id];
		}

		if (ssdk_read_queue_pair(grp, "ucast_queue", r->ucast_queue) ||
		    ssdk_read_queue_pair(grp, "mcast_queue", r->mcast_queue) ||
		    ssdk_read_byte_pair(grp, "l0sp", r->l0sp) ||
		    ssdk_read_byte_pair(grp, "l0cdrr", r->l0cdrr) ||
		    ssdk_read_byte_pair(grp, "l0edrr", r->l0edrr) ||
		    ssdk_read_byte_pair(grp, "l1cdrr", r->l1cdrr) ||
		    ssdk_read_byte_pair(grp, "l1edrr", r->l1edrr))
			return -1;
	}

	cfg_node = dts_of_find_node_by_name_ex(0, sw, "port_scheduler_config");
	if (!cfg_node)
		return -1;

	for (port = of_get_next_available_child(cfg_node, NULL); port;
	     port = of_get_next_available_child(cfg_node, port)) {
		u32 port_id;

		if (ssdk_read_port_id(port, &port_id))
			return -1;

		l1 = dts_of_find_node_by_name_ex(0, port, "l1scheduler");
		if (l1) {
			for (grp = of_get_next_available_child(l1, NULL); grp;
			     grp = of_get_next_available_child(l1, grp)) {
				if (ssdk_parse_l1_group(grp, port_id, cfg))
					break;
			}
		}

		l0 = dts_of_find_node_by_name_ex(0, port, "l0scheduler");
		if (l0) {
			for (grp = of_get_next_available_child(l0, NULL); grp;
			     grp = of_get_next_available_child(l0, grp)) {
				ssdk_dt_parse_l0_queue_cfg(port_id, grp,
							   "ucast_queue",
							   "ucast_loop_pri",
							   cfg);
				ssdk_dt_parse_l0_queue_cfg(port_id, grp,
							   "mcast_queue",
							   "mcast_loop_pri",
							   cfg);
			}
		}
	}

	return 0;
}

/* ------------------------------------------------------ EDMA DT parsing */

/*
 * Vendor dts_edma_of_get_data 0x101da0.
 *
 * Finds "edma", keeps the node/platform_device for edma_module_init(), maps
 * resource 0 into @res, and reads the four ring windows:
 *	qcom,<txdesc|txcmpl|rxfill|rxdesc>-ring-start
 *	qcom,<txdesc|txcmpl|rxfill|rxdesc>-rings
 * Validation mirrors the vendor: start < platform max, count <= 4 and
 * count <= max, end = start + count <= max.
 */
int dts_edma_of_get_data(struct resource *res)
{
	static const char * const ring_names[] = {
		"txdesc", "txcmpl", "rxfill", "rxdesc"
	};
	struct alder_edma_ring_info *info[] = {
		&edma_hw.txdesc, &edma_hw.txcmpl,
		&edma_hw.rxfill, &edma_hw.rxdesc,
	};
	const u32 *max[] = {
		&ipq->txdesc_ring_max, &ipq->txcmpl_ring_max,
		&ipq->rxfill_ring_max, &ipq->rxdesc_ring_max,
	};
	char prop[64];
	unsigned int i;

	alder_edma_node = dts_of_find_node_by_name(0, "edma");
	if (!alder_edma_node)
		return -EINVAL;

	alder_edma_pdev = dts_of_find_device_by_node(0, alder_edma_node);
	if (!alder_edma_pdev)
		return -EINVAL;

	if (dts_of_address_to_resource(0, alder_edma_node, 0, res))
		return -EINVAL;

	for (i = 0; i < ARRAY_SIZE(ring_names); i++) {
		u32 start, count, end;

		snprintf(prop, sizeof(prop), "qcom,%s-ring-start",
			 ring_names[i]);
		if (dts_of_property_read_u32(0, alder_edma_node, prop, &start))
			return -EINVAL;

		if (*max[i] <= start) {
			pr_err(ALDER_ETH_NAME ": %s: error: Incorrect %s-ring-start (%u)\n",
			       __func__, ring_names[i], start);
			return -EINVAL;
		}

		snprintf(prop, sizeof(prop), "qcom,%s-rings", ring_names[i]);
		if (dts_of_property_read_u32(0, alder_edma_node, prop, &count))
			return -EINVAL;

		if (*max[i] < count || count > 4) {
			pr_err(ALDER_ETH_NAME ": %s: error: Incorrect %s-rings (%u)\n",
			       __func__, ring_names[i], count);
			return -EINVAL;
		}

		end = start + count;
		if (*max[i] < end) {
			pr_err(ALDER_ETH_NAME ": %s: error: Invalid %s configuration (end=%u)\n",
			       __func__, ring_names[i], end);
			return -EINVAL;
		}

		info[i]->start = start;
		info[i]->count = count;
		info[i]->end = end;
	}

	return 0;
}

/* Vendor FUN_00102060: release the EDMA DT resources. */
void alder_edma_dt_cleanup(void)
{
	if (alder_edma_base) {
		iounmap(alder_edma_base);
		alder_edma_base = NULL;
	}
	if (alder_edma_region) {
		__release_region(&iomem_resource, alder_edma_region->start,
				 resource_size(alder_edma_region));
		alder_edma_region = NULL;
	}
	if (alder_edma_node) {
		of_node_put(alder_edma_node);
		alder_edma_node = NULL;
	}
}
