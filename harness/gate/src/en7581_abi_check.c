// SPDX-License-Identifier: GPL-2.0
/*
 * en7581_abi_check.c - compile-time gate for the frozen recovered ABIs.
 *
 * WP0 deliverable (design sections 7.2 and 14.1).  Every offset here was
 * recovered from the vendor modules and is asserted independently by
 * switch/switch_abi_check.c; this copy exists so a drift in switch.h (or
 * in the vendor kernel header extensions) breaks the en7581_fp build
 * immediately instead of corrupting memory at probe time.
 *
 * This translation unit emits no code; static_assert() is C11 and is
 * available through <linux/build_bug.h>.
 */
#include <linux/build_bug.h>
#include <linux/types.h>
#include <linux/stddef.h>

#include "en7581_fp.h"

/* ------------------------------------------------------ struct fp_buf ABI */

static_assert(sizeof(struct fp_buf) == 8);
static_assert(offsetof(struct fp_buf, buf) == 0);

/* --------------------------------------------------- struct switch_phy_ops */

static_assert(sizeof(struct switch_phy_ops) == 0x50);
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

/* ---------------------------------------------------------- switch_phy */

static_assert(sizeof(struct switch_phy) == 0x2c0);
static_assert(offsetof(struct switch_phy, ops) == 0x000);
static_assert(offsetof(struct switch_phy, mii) == 0x008);
static_assert(offsetof(struct switch_phy, link_changed) == 0x038);
static_assert(offsetof(struct switch_phy, status) == 0x188);
static_assert(offsetof(struct switch_phy, state) == 0x18c);
static_assert(offsetof(struct switch_phy, misc_ops) == 0x2b0);
static_assert(offsetof(struct switch_phy, group) == 0x2b8);

static_assert(sizeof(struct switch_phy_group) == 0x20);
static_assert(offsetof(struct switch_phy_group, of_node) == 0x00);
static_assert(offsetof(struct switch_phy_group, ports) == 0x08);
static_assert(offsetof(struct switch_phy_group, lanes) == 0x18);

/* --------------------------------------------------------- switch_port */

static_assert(sizeof(struct switch_port) == 0x27c0);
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
static_assert(offsetof(struct switch_port, iso_bitmap) == 0x0730);
static_assert(offsetof(struct switch_port, bond) == 0x0740);
static_assert(offsetof(struct switch_port, tx_queues) == 0x0780);
static_assert(offsetof(struct switch_port, opts) == 0x2784);
static_assert(offsetof(struct switch_port, stp_state) == 0x2786);
static_assert(offsetof(struct switch_port, vlan_bitmap) == 0x2788);
static_assert(offsetof(struct switch_port, flags2) == 0x2790);
static_assert(offsetof(struct switch_port, of_node) == 0x2798);

/* ---------------------------------------------------------- switch_mac */

static_assert(sizeof(struct switch_mac) == 0x5380);
static_assert(offsetof(struct switch_mac, dev) == 0x0000);
static_assert(offsetof(struct switch_mac, id) == 0x0008);
static_assert(offsetof(struct switch_mac, variant) == 0x000c);
static_assert(offsetof(struct switch_mac, switch_index) == 0x0010);
static_assert(offsetof(struct switch_mac, tx_buffer_count) == 0x0014);
static_assert(offsetof(struct switch_mac, l2mtu_limit) == 0x0018);
static_assert(offsetof(struct switch_mac, flags) == 0x0020);
static_assert(offsetof(struct switch_mac, mii) == 0x0058);
static_assert(offsetof(struct switch_mac, of_node) == 0x0098);
static_assert(offsetof(struct switch_mac, type) == 0x00a0);
static_assert(offsetof(struct switch_mac, stat_count) == 0x00a8);
static_assert(offsetof(struct switch_mac, reserved_c0) == 0x00c0);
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
static_assert(offsetof(struct switch_mac, switchdev_nb) == 0x52c0);
static_assert(offsetof(struct switch_mac, blk_nb) == 0x52d8);
static_assert(offsetof(struct switch_mac, wq) == 0x52f0);
static_assert(offsetof(struct switch_mac, fdb_mutex) == 0x52f8);
static_assert(offsetof(struct switch_mac, stopping) == 0x5318);

/* -------------------------------------------------------- switch_type */

static_assert(sizeof(struct switch_type) == 0x200);
static_assert(offsetof(struct switch_type, list) == 0x000);
static_assert(offsetof(struct switch_type, id) == 0x010);
static_assert(offsetof(struct switch_type, tx_reserve) == 0x014);
static_assert(offsetof(struct switch_type, overhead) == 0x018);
static_assert(offsetof(struct switch_type, flags) == 0x01c);
static_assert(offsetof(struct switch_type, max_l2mtu) == 0x020);
static_assert(offsetof(struct switch_type, fdb_size) == 0x024);
static_assert(offsetof(struct switch_type, bond_count) == 0x028);
static_assert(offsetof(struct switch_type, vlan_bitmap_size) == 0x02c);
static_assert(offsetof(struct switch_type, flags2) == 0x030);
static_assert(offsetof(struct switch_type, reserved_34) == 0x034);
static_assert(offsetof(struct switch_type, queue_map) == 0x038);
static_assert(offsetof(struct switch_type, phy_ops) == 0x040);
static_assert(offsetof(struct switch_type, set_bandwidth) == 0x048);
static_assert(offsetof(struct switch_type, set_switched) == 0x050);
static_assert(offsetof(struct switch_type, set_isolation) == 0x058);
static_assert(offsetof(struct switch_type, set_enabled) == 0x060);
static_assert(offsetof(struct switch_type, set_mac_address) == 0x068);
static_assert(offsetof(struct switch_type, port_xmit) == 0x070);
static_assert(offsetof(struct switch_type, port_xmit_fast) == 0x078);
static_assert(offsetof(struct switch_type, link_changed) == 0x080);
static_assert(offsetof(struct switch_type, info) == 0x088);
static_assert(offsetof(struct switch_type, set_stp) == 0x090);
static_assert(offsetof(struct switch_type, set_bridge) == 0x098);
static_assert(offsetof(struct switch_type, set_aging) == 0x0a0);
static_assert(offsetof(struct switch_type, set_opts) == 0x0a8);
static_assert(offsetof(struct switch_type, port_flush) == 0x0b0);
static_assert(offsetof(struct switch_type, port_add_vlan) == 0x0b8);
static_assert(offsetof(struct switch_type, port_del_vlan) == 0x0c0);
static_assert(offsetof(struct switch_type, port_set_vlan_opts) == 0x0c8);
static_assert(offsetof(struct switch_type, flush_vlan) == 0x0d0);
static_assert(offsetof(struct switch_type, mdb_set) == 0x0d8);
static_assert(offsetof(struct switch_type, mdb_update) == 0x0e0);
static_assert(offsetof(struct switch_type, update_mc_flooding) == 0x0e8);
static_assert(offsetof(struct switch_type, bond_flush) == 0x0f0);
static_assert(offsetof(struct switch_type, bond_add) == 0x0f8);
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

/* ------------------------------------------- backend register ABI facts */

/* FE/GDM/QDMA register map spot checks against the upstream header. */
static_assert(PSE_BASE == 0x0100);
static_assert(CDM1_BASE == 0x0400);
static_assert(GDM1_BASE == 0x0500);
static_assert(GDM2_BASE == 0x1500);
static_assert(GDM3_BASE == 0x1100);
static_assert(GDM4_BASE == 0x2500);
static_assert(REG_FE_LAN_MAC_H == 0x0040);
static_assert(REG_FE_MAC_LMIN(REG_FE_LAN_MAC_H) == 0x0044);
static_assert(REG_FE_MAC_LMAX(REG_FE_LAN_MAC_H) == 0x0048);
static_assert(REG_GDM_FWD_CFG(4) == 0x2500);
static_assert(REG_GDM_LEN_CFG(1) == 0x0514);
static_assert(REG_GDM_INGRESS_CFG(4) == 0x2510);
static_assert(REG_QDMA_GLOBAL_CFG == 0x0004);
static_assert(REG_TX_RING_BASE(0) == 0x0100);
static_assert(REG_TX_RING_BASE(8) == 0x0b00);
static_assert(REG_RX_RING_BASE(15) == 0x03e0);
static_assert(REG_RX_RING_BASE(16) == 0x0e00);
static_assert(REG_RX_SCATTER_CFG(31) == 0x0e14 + (15 << 5));

/* PSE destination ids, from airoha_eth.h. */
static_assert(EN7581_PSE_PORT_CDM1 == 0);
static_assert(EN7581_PSE_PORT_GDM1 == 1);
static_assert(EN7581_PSE_PORT_GDM4 == 9);
static_assert(EN7581_PSE_PORT_DROP == 0xf);

/* Switch family identity used by the frozen match table. */
static_assert(EN7581_SWITCH_TYPE_ID == 51);
static_assert(EN7581_SWITCH_TYPE_VARIANT == 39);

/* Queue-map record shape: five 16-byte records, sentinel included. */
static_assert(EN7581_NUM_SWITCH_QUEUES == 4);

/* Ring-state overlays are sized to the design: 32 TX + 32 RX rings, two
 * TX-completion queues, four IRQ banks, 1024-descriptor TX rings and the
 * upstream RX descriptor-count table (design sections 8.4 / 9.4). */
static_assert(EN7581_NUM_TX_RING == 32);
static_assert(EN7581_NUM_RX_RING == 32);
static_assert(EN7581_NUM_TX_IRQ == 2);
static_assert(EN7581_NUM_IRQ_BANKS == 4);
static_assert(EN7581_NUM_QDMA == 2);
static_assert(EN7581_NUM_GDM == 4);
static_assert(EN7581_TX_DSCP_NUM == 1024);
static_assert(EN7581_RX_DSCP_NUM(0) == 1024);
static_assert(EN7581_RX_DSCP_NUM(2) == 128);
static_assert(EN7581_RX_DSCP_NUM(4) == 128);
static_assert(EN7581_RX_DSCP_NUM(11) == 128);
static_assert(EN7581_RX_DSCP_NUM(15) == 128);
static_assert(EN7581_RX_DSCP_NUM(1) == 32);
static_assert(EN7581_IRQ_QUEUE_LEN(0) == 2048);
static_assert(EN7581_IRQ_QUEUE_LEN(1) == 1024);

/* MT7531-family tag/descriptor encodings. */
static_assert(EN7581_SPTAG_PORT(0x2a) == 2);
static_assert(EN7581_SP_TAG(EN7581_MTK_TPID_8100, BIT(3)) == 0x0108);

/* The RX/TX data offsets are part of the packet_hook buffer convention. */
static_assert(EN7581_RX_DATA_OFFSET == 0x40);
static_assert(EN7581_RX_TAG_OFFSET == 0x3f);
