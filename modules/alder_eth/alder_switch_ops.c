// SPDX-License-Identifier: GPL-2.0
/*
 * alder_switch_ops.c - MikroTik alder_eth switch.ko backend ops.
 *
 * Vendor: RouterOS 7.26beta7 arm64 alder_eth.ko (Linux 5.6.3)
 * Target: Linux 6.18.60, board XG-040G-MD (IPQ9574 / Alder)
 *
 * This file carries the switch_ops cluster (INVENTORY.md), the static
 * struct switch_type instance at vendor .data+0x22f0 and the two op
 * helpers WP4 calls (ppe_apply_port_opts / __ppe_flush_qid).  The three
 * separate vendor data tables are reconstructed from the vendor
 * .data/.rodata images:
 *
 *	alder_queue_map		.rodata+0x1fa8, 43 x 16-byte entries
 *	alder_switch_type	.data+0x22f0 (0x200 bytes, id 0x29)
 *	alder_switch_ppe_sfp_ops .data+0x21f0 (0x50 bytes, alder_sfp.c)
 *	alder_miami_sfp_ops	.data+0x24f0 (0x50 bytes, alder_miami.c)
 *
 * Functions that the vendor implemented in other clusters are called, not
 * re-implemented: ppe_initialize_port / ppe_set_port_frame_size /
 * ppe_reset_hardware / FUN_001110e4 / FUN_001111c0 / FUN_0010f928 (WP4),
 * port_id_to_uniphy_index / qca_uniphy_reg_* / uniphy_* (WP3/WP5 split),
 * qca808{4,x}_phy_* / qca81xx_phy_* (WP2), ppe_reset_stats_items /
 * ppe_update_stats_switch_alder_ppe / edma_alder_switch_port_xmit_fast
 * (WP7).
 */
#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/io.h>
#include <linux/delay.h>
#include <linux/etherdevice.h>
#include <linux/if_ether.h>
#include <linux/netdevice.h>
#include <linux/of.h>
#include <linux/swab.h>
#include <linux/string.h>
#include <linux/unaligned.h>

#include "alder_eth.h"
#include "alder_ppe.h"
#include "alder_phy.h"
#include "alder_switch.h"
#include "alder_uniphy.h"
#include "alder_edma.h"
#include "alder_wp5.h"
#include "fwdfast.h"
#include "switch.h"

/* Provider PHY ops tables (phy_helper.ko, layout == switch_phy_ops). */
extern struct switch_phy_ops phy_default_ops;
extern struct switch_phy_ops phy_airoha_ops;
extern struct switch_phy_ops phy_mv_88x3540_ops;

/*
 * Vendor .rodata+0x1fa8: sparse queue->port map consumed by switch.ko's
 * port constructor and stat-group bitmap builder as a const u16 * with a
 * 16-byte stride.  u16[0] is the entry's port selector, u16[1] the queue
 * number; a u16[0] == 0xffff in the next entry terminates the walk.
 */
static const u16 alder_queue_map[344] = {
	0x0000, 0x0000, 0x0000, 0x0000, 0x0000, 0x0000, 0x0000, 0x0000, /* 0 */
	0x0001, 0x0001, 0x0000, 0x0000, 0x0000, 0x0000, 0x0000, 0x0000, /* 1 */
	0x0000, 0x0002, 0x0000, 0x0000, 0x0000, 0x0000, 0x0000, 0x0000, /* 2 */
	0x0001, 0x0003, 0x0000, 0x0000, 0x0000, 0x0000, 0x0000, 0x0000, /* 3 */
	0x0001, 0x0004, 0x0000, 0x0000, 0x0000, 0x0000, 0x0000, 0x0000, /* 4 */
	0x0001, 0x0005, 0x0000, 0x0000, 0x0000, 0x0000, 0x0000, 0x0000, /* 5 */
	0x0001, 0x0006, 0x0000, 0x0000, 0x0000, 0x0000, 0x0000, 0x0000, /* 6 */
	0x0000, 0x0007, 0x0000, 0x0000, 0x0000, 0x0000, 0x0000, 0x0000, /* 7 */
	0x0000, 0x0008, 0x0000, 0x0000, 0x0000, 0x0000, 0x0000, 0x0000, /* 8 */
	0x0000, 0x0009, 0x0000, 0x0000, 0x0000, 0x0000, 0x0000, 0x0000, /* 9 */
	0x0000, 0x000a, 0x0000, 0x0000, 0x0000, 0x0000, 0x0000, 0x0000, /* 10 */
	0x0000, 0x000b, 0x0000, 0x0000, 0x0000, 0x0000, 0x0000, 0x0000, /* 11 */
	0x0000, 0x000c, 0x0000, 0x0000, 0x0000, 0x0000, 0x0000, 0x0000, /* 12 */
	0x0000, 0x000d, 0x0000, 0x0000, 0x0000, 0x0000, 0x0000, 0x0000, /* 13 */
	0x0001, 0x000e, 0x0000, 0x0000, 0x0000, 0x0000, 0x0000, 0x0000, /* 14 */
	0x0000, 0x0010, 0x0000, 0x0000, 0x0000, 0x0000, 0x0000, 0x0000, /* 15 */
	0x0000, 0xffff, 0x0000, 0x0000, 0x0000, 0x0000, 0x0000, 0x0000, /* 16 */
	0x0000, 0xffff, 0x0000, 0x0000, 0x0000, 0x0000, 0x0000, 0x0000, /* 17 */
	0x0000, 0xffff, 0x0000, 0x0000, 0x0000, 0x0000, 0x0000, 0x0000, /* 18 */
	0x0001, 0x000f, 0x0000, 0x0000, 0x0000, 0x0000, 0x0000, 0x0000, /* 19 */
	0x0001, 0xffff, 0x0000, 0x0000, 0x0000, 0x0000, 0x0000, 0x0000, /* 20 */
	0x0000, 0x0011, 0x0000, 0x0000, 0x0000, 0x0000, 0x0000, 0x0000, /* 21 */
	0x0000, 0x0012, 0x0000, 0x0000, 0x0000, 0x0000, 0x0000, 0x0000, /* 22 */
	0x0000, 0x0013, 0x0000, 0x0000, 0x0000, 0x0000, 0x0000, 0x0000, /* 23 */
	0x0001, 0x0014, 0x0000, 0x0000, 0x0000, 0x0000, 0x0000, 0x0000, /* 24 */
	0x0000, 0x0015, 0x0000, 0x0000, 0x0000, 0x0000, 0x0000, 0x0000, /* 25 */
	0x0000, 0x0016, 0x0000, 0x0000, 0x0000, 0x0000, 0x0000, 0x0000, /* 26 */
	0x0000, 0x0017, 0x0000, 0x0000, 0x0000, 0x0000, 0x0000, 0x0000, /* 27 */
	0x0000, 0x0018, 0x0000, 0x0000, 0x0000, 0x0000, 0x0000, 0x0000, /* 28 */
	0x0000, 0x0019, 0x0000, 0x0000, 0x0000, 0x0000, 0x0000, 0x0000, /* 29 */
	0x0000, 0x001a, 0x0000, 0x0000, 0x0000, 0x0000, 0x0000, 0x0000, /* 30 */
	0x0000, 0x001b, 0x0000, 0x0000, 0x0000, 0x0000, 0x0000, 0x0000, /* 31 */
	0x0001, 0x001c, 0x0000, 0x0000, 0x0000, 0x0000, 0x0000, 0x0000, /* 32 */
	0x0000, 0x001d, 0x0000, 0x0000, 0x0000, 0x0000, 0x0000, 0x0000, /* 33 */
	0x0000, 0xffff, 0x0000, 0x0000, 0x0000, 0x0000, 0x0000, 0x0000, /* 34 */
	0x0001, 0x001e, 0x0000, 0x0000, 0x0000, 0x0000, 0x0000, 0x0000, /* 35 */
	0x0001, 0x001f, 0x0000, 0x0000, 0x0000, 0x0000, 0x0000, 0x0000, /* 36 */
	0x0001, 0x0020, 0x0000, 0x0000, 0x0000, 0x0000, 0x0000, 0x0000, /* 37 */
	0x0001, 0x0021, 0x0000, 0x0000, 0x0000, 0x0000, 0x0000, 0x0000, /* 38 */
	0x0001, 0x0022, 0x0000, 0x0000, 0x0000, 0x0000, 0x0000, 0x0000, /* 39 */
	0x0001, 0x0023, 0x0000, 0x0000, 0x0000, 0x0000, 0x0000, 0x0000, /* 40 */
	0x0001, 0x0024, 0x0000, 0x0000, 0x0000, 0x0000, 0x0000, 0x0000, /* 41 */
	0xffff, 0xffff, 0x0000, 0x0000, 0x0000, 0x0000, 0x0000, 0x0000, /* 42 */
};
static_assert(sizeof(alder_queue_map) == 344 * sizeof(u16));

/*
 * Vendor per-port option cache at .bss DAT_0013df50 (0x8c bytes): seven
 * 0x14-byte records.  Record N (N = 1..6) is at N*0x14 and holds the
 * switched-port mask byte at +0, the four ppe_ops_set_opts() bytes at
 * +4/+8/+0xc/+0x10.  ppe_ops_set_switched() writes record N-1 during its
 * walk; ppe_apply_port_opts() reads record N.  The vendor quirk is kept
 * (including the 0x8c memset in ppe_ops_init()).
 */
static u8 alder_ppe_opts[7 * 0x14];
static_assert(sizeof(alder_ppe_opts) == 0x8c);

/* --------------------------------------------------------- small helpers */

static struct net_device *alder_ppe_netdev(u32 idx)
{
	return *ALDER_EDMA_HW_PTR(&edma_hw, 0x620 + idx * 8,
				  struct net_device *);
}

/* Vendor FUN_001104d8: constant zero (kept for the ratelimit branch shape). */
static inline int alder_flush_ratelimit_ok(void)
{
	return 0;
}

/*
 * Vendor FUN_00110540: set/clear the two queue-enable windows for one queue
 * (or all 300 queues when queue == 0xffffffff).  Both windows receive the
 * same inverted value.
 */
static void ppe_qid_enable(u32 queue, u32 val)
{
	u32 v = val ^ 1;
	u32 off;

	if (queue == 0xffffffffu) {
		for (off = 0x85c000; off != 0x85d2c0; off += 0x10) {
			alder_ppe_wr32(off, v);
			alder_ppe_wr32(off - 0x42c000, v);
		}
	} else if (queue < 300) {
		off = (queue + 0x85c00) * 0x10;
		alder_ppe_wr32(off, v);
		alder_ppe_wr32(off - 0x42c000, v);
	}
}

/* Vendor __ppe_flush_qid() failed-attempt counter (DAT_0013df48). */
static u32 alder_flush_busy_count;

/*
 * 0x11085c.  Flow-table queue flush.  Vendor FUN_0011085c; the string
 * "ppe_flush_flow:..." reveals the name.  The 0x111df8/0x111e14 Ghidra
 * bodies are compiler splits of the ratelimit print and atomic counter and
 * are folded here.
 */
int __ppe_flush_qid(u32 queue, u32 hash)
{
	u32 cfg, v, i;

	ppe_qid_enable(queue, 0);

	cfg = (queue & 0x1ff) | 0x80000000u;
	v = alder_ppe_rd32(0x800000);
	alder_ppe_wr32(0x800000,
		       ((hash & 7) << 21) | cfg | (v & 0x7e1ffe00u));

	for (i = 0; i < 0x4000; i++) {
		v = alder_ppe_rd32(0x800000);
		if (!(v & 0x80000000u))
			break;
		cpu_relax();
	}

	ppe_qid_enable(queue & 0xffffffffu, 1);

	if (i == 0x4000) {
		if (net_ratelimit() && !alder_flush_ratelimit_ok())
			alder_pr_err("%s:error: ppe_flush_flow: flush_busy timeout qid=%d port=%d cfg=0x%08x (cnt=%d)",
				     __func__, (int)queue, (int)hash, v,
				     (int)++alder_flush_busy_count);
		return -ETIMEDOUT;
	}

	if (!(v & (1u << 10))) {
		if (net_ratelimit())
			alder_pr_err("%s:error: ppe_flush_flow: flush failed qid=%d port=%d (status=0)",
				     __func__, (int)queue, (int)hash);
		return -EIO;
	}

	return 0;
}

/*
 * 0x111648 / vendor FUN_00111648: program the per-port PPE port-config
 * window (0x63800 + port*0x10, 64-bit), the per-port status word
 * (0x60300 + port*4), the scheduler selector window (0x204000 + port*0x10)
 * and the shared 0x63880 word, then flush all flows.  The control flow and
 * the vendor dead store to the second-loop buffer are reproduced from the
 * disassembly rather than from the Ghidra expression tree.
 */
void ppe_apply_port_opts(void)
{
	u8 *e = alder_ppe_opts;
	u64 cfg16[2] = { 0, 0 };
	union {
		u64 raw;
		u8 b[8];
	} last;
	u64 rd;
	u32 port;

	memset(&last, 0, sizeof(last));

	for (port = 1; port <= ipq->port_num; port++, e += 0x14) {
		u32 status = 0;
		u32 off_cfg = 0x63800 + port * 0x10;
		u32 off_status = 0x60300 + port * 4;

		if (e[0x14] != 0) {
			u8 m = e[0x14] | 1;

			last.b[0] = m;
			last.b[1] = *(u32 *)(e + 0x1c) ? m : 0;
			last.b[2] = *(u32 *)(e + 0x20) ? m : 0;
			last.b[3] = *(u32 *)(e + 0x24) ? m : 0;
			if (*(u32 *)(e + 0x18))
				last.b[4] &= ~9;
			else
				last.b[4] = (last.b[4] & ~9) | 9;
			status = ((u32)m << 8) | 0x30009u;
		}

		ppe_read_regs(off_cfg, &rd, 8);
		if (rd != last.raw || alder_ppe_rd32(off_status) != status) {
			ppe_write_regs(off_cfg, last.b, 8);
			usleep_range(100, 100);
			alder_ppe_wr32(off_status, status);
			usleep_range(100, 100);
		}
	}

	cfg16[0] = 0x20000000000ULL;
	for (port = 1; port <= ipq->port_num; port++) {
		u32 hi = (u32)(cfg16[0] >> 32);
		u32 sel = ((u32)last.b[0] >> port) & 1;

		hi = (hi & 0xffff03ffu) | (((sel ? port : 8) & 0x3f) << 10);
		cfg16[0] = ((u64)hi << 32) | (u32)cfg16[0];
		ppe_write_regs(0x204000 + port * 0x10, cfg16, 0x10);
		usleep_range(100, 100);
	}

	ppe_read_regs(0x63880, &rd, 8);
	if (rd != last.raw) {
		ppe_write_regs(0x63880, last.b, 8);
		usleep_range(100, 100);
	}

	ppe_flush_flow(0xffffffffu, 0);
}

/* ---------------------------------------------------------------- VLAN */

/*
 * 0x110978 / vendor FUN_00110978.  Walk the 128-entry egress VLAN table at
 * 0x21000 (stride 0x10, vid in word[2] bits 17..28), and optionally reserve
 * the first free slot: @alloc == 1 mirrors the vendor's arg-2 (the vendor
 * subtracts 2 and allocates when the internal value is -1); @alloc == 0
 * only searches.
 */
static int ppe_vlan_entry_find(u16 vid, int alloc)
{
	u32 d[3];
	u32 base = 0x21000;
	int first_free = alloc - 2;
	int idx;

	for (idx = 0; idx < 0x80; idx++, base += 0x10) {
		ppe_read_regs(base, d, 0xc);
		if (((d[2] >> 17) & 0xfff) == (u32)vid)
			return idx;
		ppe_read_regs(base + 0x6000, d, 8);
		if (!(d[0] & 1) && first_free == -1)
			first_free = idx;
	}

	if (first_free >= 0) {
		u32 off = (first_free + 0x2700) * 0x10;
		u32 zero[3] = { 0, 0, 0 };

		ppe_write_regs(off, zero, 8);
		ppe_write_regs(off - 0x6000, zero, 0xc);
	}

	return first_free;
}

/* 0x110a3c */
static int ppe_ops_port_add_vlan(struct switch_mac *mac,
				 struct switch_port *port, u16 vid, u32 flags)
{
	u32 pid = port ? port->id : 0;
	u32 d[3];
	u64 q[2];
	int idx;

	(void)mac;

	if (vid == 1)
		return 0;

	if (flags & 4)
		alder_pr_info("SW_VLAN_UNTAGGED, WHAT TO DO?");
	if (flags & 8)
		alder_pr_info("SW_VLAN_FORCE, WHAT TO DO?");
	if (!(flags & 2))
		return 0;

	alder_pr_info("SW_VLAN_PVID, WHAT TO DO?");

	idx = ppe_vlan_entry_find(vid, 1);
	if (idx < 0) {
		alder_pr_err("%s:error: EG VLAN table full!", __func__);
		return 0;
	}

	{
		u32 off = (idx + 0x2100) * 0x10;
		u32 m;

		ppe_read_regs(off, d, 0xc);
		d[0] = ((u32)(vid & 0xfff) << 17) | 0x8000 |
		       (d[0] & 0xe0007fffu);
		ppe_write_regs(off, d, 0xc);

		ppe_read_regs(off + 0x6000, q, 8);
		m = ((1u << (pid & 0x1f)) | ((u32)(q[0] >> 1) & 0xff)) & 0xff;
		q[0] = ((u64)m << 1) | 0x380000e0001ULL |
		       (q[0] & 0xfffffc7ffff1fe00ULL);
		ppe_write_regs(off + 0x6000, q, 8);
	}

	return 0;
}

/* 0x110b88 */
static int ppe_ops_port_del_vlan(struct switch_mac *mac,
				 struct switch_port *port, u16 vid)
{
	u64 d[2];
	int idx;

	(void)mac;

	if (port) {
		u32 off = (port->id + 0x8008) * 4;
		u32 v = alder_ppe_rd32(off);

		alder_ppe_wr32(off, v & 0xfffffff9u);
	}

	idx = ppe_vlan_entry_find(vid, 0);
	if (idx < 0) {
		alder_pr_err("%s:error: Couldn't find vid entry in EG VLAN table",
			     __func__);
		return 0;
	}

	{
		u32 off = (idx + 0x2700) * 0x10;

		ppe_read_regs(off, d, 8);
		d[0] &= ~1ULL;
		ppe_write_regs(off, d, 8);
	}

	return 0;
}

/* ------------------------------------------------------------- ops table */

/* 0x1105b0 */
static int ppe_ops_set_bandwidth(struct switch_port *port, u32 tx, u32 rx)
{
	(void)port;
	(void)tx;
	(void)rx;
	return 0;
}

/* 0x1105b4 */
static int ppe_ops_set_aging(struct switch_mac *mac, u32 aging)
{
	(void)mac;
	alder_ppe_wr32(0x60034, aging & 0xfffff);
	return 0;
}

/* 0x1105c4 */
static int ppe_ops_set_mirror(struct switch_mac *mac, u32 mirror, u32 flags)
{
	u32 i, val;

	(void)mac;

	alder_ppe_wr32(0x60040, 0);
	for (i = 0; i < 8; i++)
		alder_ppe_wr32(0x60800 + i * 4, 0);

	if (flags == 0xffffffffu)
		return 0;

	val = (flags == 0xfffffffeu) ? 0 : flags + 1;
	val &= 0x3f;
	alder_ppe_wr32(0x60040, val | (val << 8));
	alder_ppe_wr32((mirror + 0x18201) * 4, 3);

	return 0;
}

/* 0x11064c */
static int ppe_ops_read(struct switch_mac *mac, u32 reg)
{
	(void)mac;
	return (int)alder_ppe_rd32(reg);
}

/* 0x110654 */
static int ppe_ops_write(struct switch_mac *mac, u32 reg, u32 val)
{
	(void)mac;
	alder_ppe_wr32(reg, val);
	return 0;
}

/* 0x110660 */
static int ppe_ops_rx(struct switch_mac *mac, struct sk_buff *skb)
{
	(void)mac;
	(void)skb;
	alder_pr_err("%s:error: !!!!!!!!!!!!!!!!! NOT SUPPORTED!!!!!!!!!!!!!!!!",
		     __func__);
	return 0;
}

/* 0x110690 */
void ppe_ops_cleanup(struct switch_mac *mac)
{
	(void)mac;
	alder_pr_info("TODO: implement %s", __func__);
}

/* 0x1106b0 */
static int ppe_ops_fdb_set(struct switch_mac *mac, u32 port, u8 flags,
			   void *fdb)
{
	(void)mac;
	(void)port;
	(void)flags;
	(void)fdb;
	alder_pr_info("TODO: implement %s", __func__);
	return 0;
}

/* 0x1106d0 */
static int ppe_ops_port_set_vlan_opts(struct switch_port *port, u32 flags)
{
	(void)port;
	(void)flags;
	alder_pr_info("TODO: implement %s", __func__);
	return 0;
}

/* 0x1106f0 */
static int ppe_ops_set_bridge(struct switch_mac *mac, u32 *bridge)
{
	(void)mac;
	(void)bridge;
	alder_pr_info("TODO: implement %s", __func__);
	return 0;
}

/* 0x110710 */
static int ppe_ops_set_stp(struct switch_port *port, u32 mst, u32 state)
{
	u32 id = port->id;
	u32 val;

	(void)mst;

	if (id == 0 || id > ipq->port_num) {
		alder_pr_err("%s:error: port->num: %u", __func__, id);
		return 0;
	}

	switch (state) {
	case 1:
		val = 1;
		break;
	case 2:
		val = 2;
		break;
	case 3:
		val = 3;
		break;
	default:
		val = 0;
		break;
	}

	alder_ppe_wr32((id + 0x18040) * 4, val);
	return 0;
}

/* 0x110790 */
static int ppe_ops_set_mac_address(struct switch_port *port, const u8 *addr)
{
	u32 id = port->id;
	u32 off;

	if (id == 0 || id > ipq->port_num) {
		alder_pr_err("%s:error: port->num: %u", __func__, id);
		return 0;
	}

	off = (id - 1) * 0x200;
	alder_ppe_wr32(off + 0x1008, (u32)addr[4] | ((u32)addr[5] << 8));
	alder_ppe_wr32(off + 0x100c, swab32(get_unaligned_le32(addr)));

	return 0;
}

/* 0x11081c */
static int ppe_ops_info(struct switch_port *port, void *out)
{
	if (!(port->cfg & 3)) {
		*(u32 *)((u8 *)out + 4) = 0;
		return 0;
	}

	return alder_switch_ppe_ops_info_sfp_sub(port, out);
}

/* 0x110834 */
static int ppe_ops_rx_fast(struct switch_mac *mac, struct fp_buf *fpb)
{
	u8 port;

	(void)mac;

	port = *(u8 *)fp_buf_addr(fpb);
	fpb_pull(fpb, 1);

	return port;
}

/*
 * 0x111880.  Vendor signature is (port, a, b, c, d) with the four option
 * bytes derived by the vendor switch.ko from the ioctl word.  Our recovered
 * switch.ko stashes them in port->opts before calling type->set_opts(port),
 * so derive the same four values from that word:
 *	opts bit0 = arg0, bit2 = arg1, bit3 = arg2, bit4 = arg3
 * (bit1 carries the fifth vendor argument, which alder ignores).
 */
static int ppe_ops_set_opts(struct switch_port *port)
{
	u32 id = port->id;
	u16 opts = port->opts;
	u8 *e;

	if (id > 6)
		return 0;

	e = alder_ppe_opts + id * 0x14;
	*(u32 *)(e + 4) = opts & 1;
	*(u32 *)(e + 8) = (opts >> 2) & 1;
	*(u32 *)(e + 0xc) = (opts >> 3) & 1;
	*(u32 *)(e + 0x10) = (opts >> 4) & 1;

	ppe_apply_port_opts();
	return 0;
}

/* 0x1118b8 */
static int ppe_ops_set_enabled(struct switch_mac *mac,
			       struct switch_port *port, int state)
{
	u32 id = port->id;
	u32 uniphy;

	(void)mac;

	if (id == 0 || id > ipq->port_num) {
		alder_pr_err("%s:error: port->num: %u", __func__, id);
		return 0;
	}

	if (state == 0) {
		uniphy = port_id_to_uniphy_index(id);
		qca_gcc_uniphy_port_clock_set(uniphy, id, 0);
		port_mac_tx_status_set(id, 0);
		port_mac_rx_status_set(id, 0);
		FUN_001110e4(id);
	} else if (state == 1 || state == 2) {
		port_mac_tx_status_set(id, 1);
		port_mac_rx_status_set(id, 1);
		uniphy = port_id_to_uniphy_index(id);
		qca_gcc_uniphy_port_clock_set(uniphy, id, 1);
	}

	ppe_apply_port_opts();
	return 0;
}

/*
 * 0x111980.  The vendor handler ignores the second argument and consumes
 * the third (switch.ko's "clr" bitmap):  for port 1..6 it writes the low
 * byte of that bitmap into record port-1 and flushes any port whose bit is
 * clear while its record was non-zero.  Record 0 is written with the mask
 * and is never read by ppe_apply_port_opts() (vendor quirk).
 */
static int ppe_ops_set_switched(struct switch_port *port,
				unsigned long *set, unsigned long *clr)
{
	u8 *e = alder_ppe_opts;
	u32 mask;
	u32 i = 0;

	(void)port;
	(void)set;

	if (!clr)
		return 0;
	mask = (u32)*clr;

	do {
		u32 v = mask;

		for (;;) {
			i++;
			e[0] = (u8)v;
			if (i == 7) {
				ppe_apply_port_opts();
				return 0;
			}
			e += 0x14;
			if ((mask >> (i & 0x1f)) & 1)
				break;
			if (e[0])
				FUN_001110e4(i);
			v = 0;
		}
	} while (1);
}

/* 0x1119e8 */
void setup_napa(struct switch_phy *phy)
{
	if (phy->mii.phy_id == 0)
		qca808x_phy_init((u32)phy->mii.phy_id);
}

/* 0x111a2c */
static void ppe_ops_reset(struct switch_mac *mac)
{
	/*
	 * Vendor field map inside the (recovered) switch_mac:
	 *	+0xa8 = stat_count -> 1
	 *	+0xb0 u64 bit0 set (init latch)
	 *	+0xc0 = 0, +0xc4 = 0xffffffff
	 *	+0xc8 = 0
	 * These bytes fall into header padding; keep the byte offsets.
	 */
	*(u32 *)((u8 *)mac + 0xa8) = 1;
	*(u32 *)((u8 *)mac + 0xc8) = 0;
	*(u64 *)((u8 *)mac + 0xb0) |= 1;
	*(u64 *)((u8 *)mac + 0xc0) = 0xffffffff00000000ULL;

	ppe_reset_hardware();
}

/* 0x110818 (4-byte tail branch to the WP7 implementation) */
static void ppe_ops_update_stats(struct switch_mac *mac)
{
	ppe_update_stats_switch_alder_ppe(mac);
}

/* 0x110fa0 */
static int ppe_ops_set_l2mtu(struct switch_mac *mac, u32 l2mtu)
{
	return ppe_ndo_set_l2mtu(mac->dev, (int)l2mtu);
}

/* 0x111638 */
static void ppe_ops_link_changed(struct switch_port *port)
{
	FUN_001111c0(port, NULL);
}

/* 0x111640 */
static int ppe_ops_port_flush(struct switch_port *port, u32 vid)
{
	(void)vid;
	FUN_001110e4(port->id);
	return 0;
}

/* -------------------------------------------------------------- init */

/* 0x111af0: mii_if_info adapters for the WP2 MDIO entry points. */
static int alder_port_mdio_read(struct net_device *dev, int phy_id, int loc)
{
	(void)dev;
	return (int)alder_mdio_read(0, (u32)phy_id, (u32)loc);
}

static void alder_port_mdio_write(struct net_device *dev, int phy_id,
				  int loc, int val)
{
	(void)dev;
	alder_mdio_write(0, (u32)phy_id, (u32)loc, (u32)val);
}

static int cux_port_mdio_read(struct net_device *dev, int phy_id, int loc)
{
	(void)dev;
	return (int)cux_alder_mdio_read(0, (u32)phy_id, (u32)loc);
}

static void cux_port_mdio_write(struct net_device *dev, int phy_id,
				int loc, int val)
{
	(void)dev;
	cux_alder_mdio_write(0, (u32)phy_id, (u32)loc, (u32)val);
}

/* 0x111af8 */
int ppe_ops_init(struct switch_mac *mac)
{
	u32 i;

	for (i = 0; i < mac->port_count; i++) {
		struct switch_port *port = mac->ports[i];
		u32 phy_id;

		if (!port)
			continue;

		if (port->cfg & 3) {
			struct alder_port_info *pi;
			int ret;

			ret = alder_switch_ppe_ops_init_sfp_sub(port);
			pi = alder_glb_port(port->id);
			if (pi) {
				pi->flags &= 0xcf;
				if (ret)
					pi->flags |= 4;
				pi->flags |= 2;
			}
			if (ret) {
				char cfg[64];
				const char *name;

				name = dts_get_data_plane_port_name(port->of_node);
				helper_port_config_str(port->cfg, cfg,
						       sizeof(cfg));
				alder_pr_err("%s:error: Switch[%02d][%02d]: phy%d phy_id:%d (%s;%s); %sERROR",
					     __func__, (int)mac->variant, (int)i,
					     (int)port->id,
					     port->phy.mii.phy_id,
					     port->dev ? port->dev->name :
							 "(null)",
					     name ? name : "(null)", cfg);
			}
			continue;
		}

		phy_id = (u32)port->phy.mii.phy_id;
		if (port->id >= 1 && port->id <= 4) {
			if (!(g_board_info & ALDER_BOARD_AIROHA_PORTS14)) {
				mdio_port_id_to_phy_addr_set(port->id, phy_id);
				port->phy.ops = &phy_qca8084_ops;
				qca808x_phy_led_init(phy_id);
				qca808x_phy_init(phy_id);
			} else {
				mdio_port_id_to_phy_addr_set(port->id, phy_id);
				port->phy.ops = &phy_airoha_ops;
				port->phy.mii.mdio_read = alder_port_mdio_read;
				port->phy.mii.mdio_write = alder_port_mdio_write;
			}
		} else if (port->id == 5) {
			port->phy.mii.phy_id = -1;
		} else if (port->id == 6) {
			if (g_board_info & ALDER_BOARD_MV88X3540_PORT6) {
				u8 *p = (u8 *)port;

				mdio_port_id_to_phy_addr_set(6, phy_id);
				/*
				 * Vendor struct phy->priv writes (Marvell), at
				 * port+0x2d8 = phy+0x2d0; the bytes are inside
				 * switch_port's unknown_2d0 region and mirror
				 * phy_helper's struct phy priv[].
				 */
				*(u64 *)(p + 0x2d8) = 0x100000001ULL;
				port->phy.ops = &phy_mv_88x3540_ops;
				*(u64 *)(p + 0x2f0) = 0x12c00000001ULL;
				*(u32 *)(p + 0x2f8) = 0x5c;
				port->phy.mii.mdio_read = cux_port_mdio_read;
				port->phy.mii.mdio_write = cux_port_mdio_write;
			} else if (g_board_info & ALDER_BOARD_QCA81XX_PORT6) {
				port->phy.ops = &phy_qca81xx_ops;
				port->phy.mii.mdio_read = alder_port_mdio_read;
				port->phy.mii.mdio_write = alder_port_mdio_write;
				qca81xx_phy_init(phy_id);
			} else {
				port->phy.mii.phy_id = -1;
			}
		}
	}

	for (i = 0; i < mac->port_count; i++) {
		struct switch_port *port = mac->ports[i];

		if (port)
			ppe_initialize_port(port->id);
	}

	alder_ppe_wr32(0x6003c, 0);
	memset(alder_ppe_opts, 0, sizeof(alder_ppe_opts));

	return 0;
}

/* ---------------------------------------------------- switch_type data */

/*
 * Vendor .data+0x22f0.  Every slot value comes from the .rela.data table:
 * NULL slots are intentionally left unset (set_isolation, port_xmit,
 * bond_*, fdb_get, check, stop, dump/dump2/self_test/ioctl).
 * port_xmit_fast is WP7's edma_alder_switch_port_xmit_fast().
 */
struct switch_type alder_switch_type = {
	.id			= 0x29,
	.tx_reserve		= 1,
	.overhead		= 0,
	.flags			= 1,
	.max_l2mtu		= 9198,
	.fdb_size		= 0,
	.bond_count		= 0,
	.vlan_bitmap_size	= 0,
	.flags2			= 0,
	.queue_map		= alder_queue_map,
	.phy_ops		= &alder_switch_type.phy_ops_store,
	.set_bandwidth		= ppe_ops_set_bandwidth,
	.set_switched		= ppe_ops_set_switched,
	.set_enabled		= ppe_ops_set_enabled,
	.set_mac_address	= ppe_ops_set_mac_address,
	.port_xmit_fast		= edma_alder_switch_port_xmit_fast,
	.link_changed		= ppe_ops_link_changed,
	.info			= ppe_ops_info,
	.set_stp		= ppe_ops_set_stp,
	.set_bridge		= ppe_ops_set_bridge,
	.set_aging		= ppe_ops_set_aging,
	.set_opts		= ppe_ops_set_opts,
	.port_flush		= ppe_ops_port_flush,
	.port_add_vlan		= ppe_ops_port_add_vlan,
	.port_del_vlan		= ppe_ops_port_del_vlan,
	.port_set_vlan_opts	= ppe_ops_port_set_vlan_opts,
	.fdb_set		= ppe_ops_fdb_set,
	.init			= ppe_ops_init,
	.cleanup		= ppe_ops_cleanup,
	.reset			= ppe_ops_reset,
	.rx			= ppe_ops_rx,
	.rx_fast		= ppe_ops_rx_fast,
	.set_l2mtu		= ppe_ops_set_l2mtu,
	.set_mirror		= ppe_ops_set_mirror,
	.read			= ppe_ops_read,
	.write			= ppe_ops_write,
	.update_stats		= ppe_ops_update_stats,
	.phy_ops_store		= {
		.default_ops	= &phy_default_ops,
	},
};

/* 0x111db8 */
int switch_alder_ppe_init(void)
{
	register_switch_type(&alder_switch_type);
	return 0;
}

/* 0x111dd8 */
void switch_alder_ppe_exit(void)
{
	unregister_switch_type(&alder_switch_type);
}

/* ----------------------------------------------------- ndo change_l2mtu */

/*
 * 0x110c30.  Vendor L2-MTU ndo.  The per-netdev state uses the layout that
 * WP6 fixed and that WP7 owns:
 *	mac+0x5340  u32 base port id (0-based)
 *	mac+0x5360  flags: bit2 = netdev up, bit3 = closed for L2-MTU change,
 *		    bit4 = "L2-MTU configured once" latch
 *	edma_hw+0x620 netdev[6]
 * The vendor closes and reopens the master and the other up data-plane
 * netdevs while changing frame sizes; the control flow below matches the
 * disassembly exactly (including the quirk that the other netdevs are only
 * reopened when the changed netdev was already up).
 */
int ppe_ndo_set_l2mtu(struct net_device *dev, int new_l2mtu)
{
	struct switch_mac *mac;
	u8 *fl;
	u32 size, base, was_up;
	bool no_up_peer;
	u32 i;

	if (!dev) {
		alder_pr_err("%s:error: %s: invalid netdev%s", __func__,
			     "(null)", "");
		return 0;
	}

	mac = netdev_priv(dev);
	if (!mac)
		return 0;

	if (new_l2mtu < 0x44 || mac->l2mtu_limit < (u32)new_l2mtu) {
		alder_pr_err("%s:error: %s:invalid MTU %d", __func__, dev->name,
			     new_l2mtu);
		return -EINVAL;
	}

	size = (u32)new_l2mtu + 0x12;
	base = *(u32 *)((u8 *)mac + 0x5340) + 1;
	fl = (u8 *)mac + 0x5360;

	if ((u32)new_l2mtu == dev->l2mtu) {
		if (*fl & 0x10)
			return 0;
	} else if (*fl & 0x10) {
		if (mac->variant == 0x29) {
			for (i = 0; i < mac->port_count; i++) {
				struct switch_port *p = mac->ports[i];

				if (p &&
				    port_mac_get(port_mac_max_frame_size_get,
						 p->id) != size)
					break;
			}
			if (i >= mac->port_count)
				return 0;
		} else {
			if (port_mac_get(port_mac_max_frame_size_get, base) ==
			    size)
				return 0;
		}
	}

	*fl |= 0x10;
	was_up = (*(u64 *)fl >> 2) & 1;

	if (was_up) {
		alder_pr_info("closing %s", dev->name);
		dev_close(dev);
	}

	if (mac->variant == 0x29) {
		for (i = 0; i < mac->port_count; i++) {
			struct switch_port *p = mac->ports[i];

			if (p)
				ppe_set_port_frame_size(p->id, size);
		}
	} else {
		ppe_set_port_frame_size(base, size);
		if (mac->variant == 0x2c)
			_isisc_frame_max_size_set(size);
	}

	no_up_peer = true;
	if (dev->l2mtu < (u32)new_l2mtu) {
		for (i = 0; i < 6; i++) {
			struct net_device *nd = alder_ppe_netdev(i);

			if (!nd || nd == dev)
				continue;
			if ((u32)new_l2mtu <= nd->l2mtu &&
			    ((*(u64 *)((u8 *)netdev_priv(nd) + 0x5360) >> 2) &
			     1)) {
				no_up_peer = false;
				break;
			}
		}

		dev->l2mtu = (u32)new_l2mtu;

		if (!no_up_peer)
			goto reopen_self;

		for (i = 0; i < 6; i++) {
			struct net_device *nd = alder_ppe_netdev(i);
			u8 *nfl;

			if (!nd || nd == dev)
				continue;
			nfl = (u8 *)netdev_priv(nd) + 0x5360;
			if (!((*(u64 *)nfl >> 2) & 1))
				continue;
			alder_pr_info("closing %s...", nd->name);
			dev_close(nd);
			*nfl |= 8;
		}

		if (!was_up)
			goto reopen_others;

		alder_pr_info("opening %s", dev->name);
		dev_open(dev, NULL);
		goto reopen_others;
	}

	dev->l2mtu = (u32)new_l2mtu;

reopen_self:
	if (!was_up)
		return 0;

	alder_pr_info("opening %s", dev->name);
	dev_open(dev, NULL);
	return 0;

reopen_others:
	for (i = 0; i < 6; i++) {
		struct net_device *nd = alder_ppe_netdev(i);
		u8 *nfl;

		if (!nd || nd == dev)
			continue;
		nfl = (u8 *)netdev_priv(nd) + 0x5360;
		if ((*(u64 *)nfl & 0xc) != 8)
			continue;
		*nfl &= ~8u;
		alder_pr_info("opening %s...", nd->name);
		dev_open(nd, NULL);
	}

	return 0;
}
