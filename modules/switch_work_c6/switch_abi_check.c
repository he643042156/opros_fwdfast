// SPDX-License-Identifier: GPL-2.0
/*
 * switch_abi_check.c - compile-time assertions for the recovered vendor ABI.
 *
 * These offsets are not cosmetic: the chip backend is compiled against
 * struct switch_type, and switch.ko itself indexes the per-mac/per-port
 * structures by the vendor's offsets.  Any layout drift fails this
 * translation unit instead of corrupting a function pointer at runtime.
 *
 * Sources:
 *   struct switch_type / switch_phy_ops  alder_eth.ko .data relocation table
 *   struct switch_mac / switch_port / switch_phy / queue structs
 *                                        switch.ko instruction operands
 */
#include <linux/module.h>
#include <linux/build_bug.h>
#include <linux/stddef.h>
#include "switch.h"

/* ------------------------------------------------------ ops table ABI */

/* struct switch_type, recovered from alder_eth.ko .data+0x22f0 */
static_assert(offsetof(struct switch_type, list) == 0x00);
static_assert(offsetof(struct switch_type, id) == 0x10);
static_assert(offsetof(struct switch_type, tx_reserve) == 0x14);
static_assert(offsetof(struct switch_type, overhead) == 0x18);
static_assert(offsetof(struct switch_type, flags) == 0x1c);
static_assert(offsetof(struct switch_type, max_l2mtu) == 0x20);
static_assert(offsetof(struct switch_type, fdb_size) == 0x24);
static_assert(offsetof(struct switch_type, bond_count) == 0x28);
static_assert(offsetof(struct switch_type, vlan_bitmap_size) == 0x2c);
static_assert(offsetof(struct switch_type, flags2) == 0x30);
static_assert(offsetof(struct switch_type, reserved_34) == 0x34);
static_assert(offsetof(struct switch_type, queue_map) == 0x38);
static_assert(offsetof(struct switch_type, phy_ops) == 0x40);

static_assert(offsetof(struct switch_type, set_bandwidth) == 0x48);
static_assert(offsetof(struct switch_type, set_switched) == 0x50);
static_assert(offsetof(struct switch_type, set_isolation) == 0x58);
static_assert(offsetof(struct switch_type, set_enabled) == 0x60);
static_assert(offsetof(struct switch_type, set_mac_address) == 0x68);
static_assert(offsetof(struct switch_type, port_xmit) == 0x70);
static_assert(offsetof(struct switch_type, port_xmit_fast) == 0x78);
static_assert(offsetof(struct switch_type, link_changed) == 0x80);
static_assert(offsetof(struct switch_type, info) == 0x88);
static_assert(offsetof(struct switch_type, set_stp) == 0x90);
static_assert(offsetof(struct switch_type, set_bridge) == 0x98);
static_assert(offsetof(struct switch_type, set_aging) == 0xa0);
static_assert(offsetof(struct switch_type, set_opts) == 0xa8);
static_assert(offsetof(struct switch_type, port_flush) == 0xb0);
static_assert(offsetof(struct switch_type, port_add_vlan) == 0xb8);
static_assert(offsetof(struct switch_type, port_del_vlan) == 0xc0);
static_assert(offsetof(struct switch_type, port_set_vlan_opts) == 0xc8);
static_assert(offsetof(struct switch_type, flush_vlan) == 0xd0);
static_assert(offsetof(struct switch_type, mdb_set) == 0xd8);
static_assert(offsetof(struct switch_type, mdb_update) == 0xe0);
static_assert(offsetof(struct switch_type, update_mc_flooding) == 0xe8);
static_assert(offsetof(struct switch_type, bond_flush) == 0xf0);
static_assert(offsetof(struct switch_type, bond_add) == 0xf8);
static_assert(offsetof(struct switch_type, bond_set_state) == 0x100);
static_assert(offsetof(struct switch_type, fdb_set) == 0x108);
static_assert(offsetof(struct switch_type, fdb_get) == 0x110);
static_assert(offsetof(struct switch_type, init) == 0x118);
static_assert(offsetof(struct switch_type, cleanup) == 0x120);
static_assert(offsetof(struct switch_type, reset) == 0x128);
static_assert(offsetof(struct switch_type, check) == 0x130);
static_assert(offsetof(struct switch_type, stop) == 0x138);
static_assert(offsetof(struct switch_type, rx) == 0x140);
static_assert(offsetof(struct switch_type, rx_fast) == 0x148);
static_assert(offsetof(struct switch_type, set_l2mtu) == 0x150);
static_assert(offsetof(struct switch_type, set_mirror) == 0x158);
static_assert(offsetof(struct switch_type, set_mirror_port) == 0x160);
static_assert(offsetof(struct switch_type, read) == 0x168);
static_assert(offsetof(struct switch_type, write) == 0x170);
static_assert(offsetof(struct switch_type, update_stats) == 0x178);
static_assert(offsetof(struct switch_type, dump) == 0x180);
static_assert(offsetof(struct switch_type, dump2) == 0x188);
static_assert(offsetof(struct switch_type, self_test) == 0x190);
static_assert(offsetof(struct switch_type, ioctl) == 0x198);
static_assert(offsetof(struct switch_type, reserved_1a0) == 0x1a0);
static_assert(offsetof(struct switch_type, reserved_1a8) == 0x1a8);

static_assert(offsetof(struct switch_type, phy_ops_store) == 0x1b0);
static_assert(sizeof(struct switch_type) == 0x200);

/* struct switch_phy_ops, embedded at switch_type+0x1b0 */
static_assert(offsetof(struct switch_phy_ops, default_ops) == 0x00);
static_assert(offsetof(struct switch_phy_ops, init) == 0x08);
static_assert(offsetof(struct switch_phy_ops, reserved_10) == 0x10);
static_assert(offsetof(struct switch_phy_ops, enable) == 0x18);
static_assert(offsetof(struct switch_phy_ops, disable) == 0x20);
static_assert(offsetof(struct switch_phy_ops, set_settings) == 0x28);
static_assert(offsetof(struct switch_phy_ops, get_settings) == 0x30);
static_assert(offsetof(struct switch_phy_ops, dump) == 0x38);
static_assert(offsetof(struct switch_phy_ops, reserved_40) == 0x40);
static_assert(offsetof(struct switch_phy_ops, reserved_48) == 0x48);
static_assert(sizeof(struct switch_phy_ops) == 0x50);

/* ---------------------------------------------------- phy structs ABI */

static_assert(offsetof(struct switch_phy_group, of_node) == 0x00);
static_assert(offsetof(struct switch_phy_group, ports) == 0x08);
static_assert(offsetof(struct switch_phy_group, lanes) == 0x18);
static_assert(sizeof(struct switch_phy_group) == 0x20);

static_assert(offsetof(struct switch_phy, ops) == 0x000);
static_assert(offsetof(struct switch_phy, mii) == 0x008);
static_assert(offsetof(struct switch_phy, mii.dev) == 0x020);
static_assert(offsetof(struct switch_phy, mii.mdio_read) == 0x028);
static_assert(offsetof(struct switch_phy, mii.mdio_write) == 0x030);
static_assert(offsetof(struct switch_phy, link_changed) == 0x038);
static_assert(offsetof(struct switch_phy, state) == 0x18c);
static_assert(offsetof(struct switch_phy, misc_ops) == 0x2b0);
static_assert(offsetof(struct switch_phy, group) == 0x2b8);
static_assert(sizeof(struct switch_phy) == 0x2c0);

/* struct mii_if_info is a kernel type; the vendor's use must match 6.18 */
static_assert(offsetof(struct mii_if_info, phy_id) == 0x00);
static_assert(offsetof(struct mii_if_info, advertising) == 0x04);
static_assert(offsetof(struct mii_if_info, phy_id_mask) == 0x08);
static_assert(offsetof(struct mii_if_info, reg_num_mask) == 0x0c);
static_assert(offsetof(struct mii_if_info, dev) == 0x18);
static_assert(offsetof(struct mii_if_info, mdio_read) == 0x20);
static_assert(offsetof(struct mii_if_info, mdio_write) == 0x28);
static_assert(sizeof(struct mii_if_info) == 0x30);

/* ------------------------------------------------- queue structs ABI */

static_assert(offsetof(struct switch_tx_queue, ring) == 0x00);
static_assert(offsetof(struct switch_tx_queue, producer) == 0x08);
static_assert(offsetof(struct switch_tx_queue, consumer) == 0x0c);
static_assert(sizeof(struct switch_tx_queue) == 0x40);

static_assert(offsetof(struct switch_port_queue, index) == 0x00);
static_assert(offsetof(struct switch_port_queue, in_transmit) == 0x04);
static_assert(sizeof(struct switch_port_queue) == 0x40);

/* hang detector state (7 words); mac->hang_stats[4] at +0x4cc8 */
static_assert(offsetof(struct switch_hang_stat, last_tx_packets) == 0x00);
static_assert(offsetof(struct switch_hang_stat, last_tx_bytes) == 0x04);
static_assert(offsetof(struct switch_hang_stat, last_rx_packets) == 0x08);
static_assert(offsetof(struct switch_hang_stat, last_rx_bytes) == 0x0c);
static_assert(offsetof(struct switch_hang_stat, tx_progress) == 0x10);
static_assert(offsetof(struct switch_hang_stat, tx_stale) == 0x14);
static_assert(offsetof(struct switch_hang_stat, rx_stale) == 0x18);
static_assert(sizeof(struct switch_hang_stat) == 0x1c);

/* ------------------------------------------------------ switch_port ABI */

static_assert(offsetof(struct switch_port, dev) == 0x0000);
static_assert(offsetof(struct switch_port, phy) == 0x0008);
static_assert(offsetof(struct switch_port, sfp) == 0x02c8);
static_assert(offsetof(struct switch_port, queue_bitmap) == 0x0318);
static_assert(offsetof(struct switch_port, cfg) == 0x0708);
static_assert(offsetof(struct switch_port, id) == 0x070a);
static_assert(offsetof(struct switch_port, mac) == 0x0710);
static_assert(offsetof(struct switch_port, tx_bandwidth) == 0x0718);
static_assert(offsetof(struct switch_port, rx_bandwidth) == 0x071c);
static_assert(offsetof(struct switch_port, isolation) == 0x0720);
static_assert(offsetof(struct switch_port, lanes) == 0x0724);
static_assert(offsetof(struct switch_port, iso_prev) == 0x0728);
static_assert(offsetof(struct switch_port, iso_bitmap) == 0x0730);
static_assert(offsetof(struct switch_port, bond) == 0x0740);
static_assert(offsetof(struct switch_port, bond_active) == 0x0742);
static_assert(offsetof(struct switch_port, tx_queues) == 0x0780);
static_assert(offsetof(struct switch_port, opts) == 0x2784);
static_assert(offsetof(struct switch_port, stp_state) == 0x2786);
static_assert(offsetof(struct switch_port, vlan_bitmap) == 0x2788);
static_assert(offsetof(struct switch_port, flags2) == 0x2790);
static_assert(offsetof(struct switch_port, of_node) == 0x2798);
static_assert(sizeof(struct switch_port) == 0x27c0);

/* ------------------------------------------------------- switch_mac ABI */

static_assert(offsetof(struct switch_mac, dev) == 0x0000);
static_assert(offsetof(struct switch_mac, id) == 0x0008);
static_assert(offsetof(struct switch_mac, variant) == 0x000c);
static_assert(offsetof(struct switch_mac, switch_index) == 0x0010);
static_assert(offsetof(struct switch_mac, tx_buffer_count) == 0x0014);
static_assert(offsetof(struct switch_mac, l2mtu_limit) == 0x0018);
static_assert(offsetof(struct switch_mac, flags) == 0x0020);
static_assert(offsetof(struct switch_mac, mii) == 0x0058);
static_assert(offsetof(struct switch_mac, mii.dev) == 0x0070);
static_assert(offsetof(struct switch_mac, mii.mdio_read) == 0x0078);
static_assert(offsetof(struct switch_mac, mii.mdio_write) == 0x0080);
static_assert(offsetof(struct switch_mac, of_node) == 0x0098);
static_assert(offsetof(struct switch_mac, type) == 0x00a0);
static_assert(offsetof(struct switch_mac, stat_count) == 0x00a8);
static_assert(offsetof(struct switch_mac, reserved_c0) == 0x00c0);
static_assert(offsetof(struct switch_mac, unknown_c4) == 0x00c4);
static_assert(offsetof(struct switch_mac, cpu_port_count) == 0x02c8);
static_assert(offsetof(struct switch_mac, cpu_bitmap) == 0x02d0);
static_assert(offsetof(struct switch_mac, cpu_ids) == 0x02e0);
static_assert(offsetof(struct switch_mac, cpu_index_by_port) == 0x02f0);
static_assert(offsetof(struct switch_mac, fdb) == 0x04f0);
static_assert(offsetof(struct switch_mac, switch_macs) == 0x04f8);
static_assert(offsetof(struct switch_mac, port_count) == 0x0508);
static_assert(offsetof(struct switch_mac, port_bitmap) == 0x0510);
static_assert(offsetof(struct switch_mac, max_tx_buffers_per_port) == 0x0520);
static_assert(offsetof(struct switch_mac, ports_by_id) == 0x0528);
static_assert(offsetof(struct switch_mac, ports) == 0x0928);
static_assert(offsetof(struct switch_mac, open_count) == 0x0d28);
static_assert(offsetof(struct switch_mac, wake_cursor) == 0x0d2c);
static_assert(offsetof(struct switch_mac, tx_queues) == 0x0d40);
static_assert(offsetof(struct switch_mac, stat_group_count) == 0x2d40);
static_assert(offsetof(struct switch_mac, stat_region) == 0x2d48);
static_assert(offsetof(struct switch_mac, stat_values) == 0x3d08);
static_assert(offsetof(struct switch_mac, hang_stats) == 0x4cc8);
static_assert(offsetof(struct switch_mac, cpumask) == 0x4d38);
static_assert(offsetof(struct switch_mac, iso_bitmap) == 0x4d78);
static_assert(offsetof(struct switch_mac, master_phy) == 0x4f78);
static_assert(offsetof(struct switch_mac, restart_work) == 0x5288);
static_assert(offsetof(struct switch_mac, bonds) == 0x52a8);
static_assert(offsetof(struct switch_mac, mdb) == 0x52b0);
static_assert(offsetof(struct switch_mac, bridge_id) == 0x52b8);
static_assert(offsetof(struct switch_mac, unknown_52bc) == 0x52bc);
static_assert(offsetof(struct switch_mac, switchdev_nb) == 0x52c0);
static_assert(offsetof(struct switch_mac, blk_nb) == 0x52d8);
static_assert(offsetof(struct switch_mac, wq) == 0x52f0);
static_assert(offsetof(struct switch_mac, fdb_mutex) == 0x52f8);
static_assert(offsetof(struct switch_mac, stopping) == 0x5318);
static_assert(sizeof(struct switch_mac) == 0x5380);

/* The framework is arm64-only; pointer-sized counters are u64. */
static_assert(sizeof(unsigned long) == 8);
