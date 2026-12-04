/* SPDX-License-Identifier: GPL-2.0 */
/*
 * en7581_gsw.h - WP4 private interface: EN7581 GSW register layer.
 *
 * This header is private to the WP4 translation units (en7581_gsw.c and
 * en7581_switch_ops.c) plus the WP3 movers, which consume the per-CPU
 * {port,tpid} latch this file declares.  It is NOT part of the frozen
 * internal ABI in en7581_fp.h; it only adds the pieces that the frozen
 * register header deliberately leaves to WP4:
 *
 *   - the BPDU/PAE trap-frame control registers used by the in-tree
 *     mt7530_setup_common() sequence (0x24/0x28/0x2c);
 *   - the chip-name constants for the EN7581/MT7531 CREV registers;
 *   - the switch_port+0x318 statistics block and switch_phy link overlays
 *     that switch.h keeps as padding;
 *   - the TX-tag latch API (design section 9.1 step 3: port_xmit_fast
 *     stores {port,tpid}; the master fast path consumes the encoded
 *     SP_TAG=(tpid<<8)|(1<<port)).
 */
#ifndef _EN7581_GSW_H
#define _EN7581_GSW_H

#include <linux/types.h>
#include <linux/bits.h>
#include <linux/build_bug.h>
#include <linux/if_ether.h>
#include <linux/netdevice.h>
#include <linux/percpu.h>
#include <linux/skbuff.h>

#include "en7581_fp.h"

/* Raw GSW window is 0x8000 bytes; registers are 32-bit and aligned. */
#define EN7581_GSW_REG_MAX		0x7ffc

/*
 * EN7581_BOND_COUNT - switch_type.bond_count.
 *
 * The frozen core only allocates mac->bonds (and only reaches the three
 * bond slots) when this is non-zero, and it indexes the slot array from 1
 * (switch_dev.c:762, 804, 876), so a value of 2 reserves exactly one usable
 * bond.  One is all this board can express: the silicon has three 2-port
 * groups but only ports 2/3/4 are front panels, so a second bond could not
 * be given a group without colliding with the first.
 */
#define EN7581_BOND_COUNT	2

/* CREV chip-name fields (bit 16..31) read at MT7530_CREV / MT7531_CREV. */
#define EN7581_GSW_CHIP_EN7581		0x7581
#define EN7581_GSW_CHIP_MT7531		0x7531
/* The XG-040G-MD GSW straps its name field to the MT7530 family value; the
 * MT7531 CREV register reads 0xdeadbeef on that part. */
#define EN7581_GSW_CHIP_MT7530		0x7530

/* ------------------------------------------------------------------ */
/* BPDU/PAE trap control (in-tree drivers/net/dsa/mt7530.h block).     */
/* The frozen en7581_gsw_regs.h does not carry these because the ffsw  */
/* setup sequence used the DSA helpers through an #include.  Keep the  */
/* upstream names and values verbatim; guard the whole block.          */
/* ------------------------------------------------------------------ */
#ifndef MT753X_BPC
#define MT753X_BPC			0x24
#define  PAE_BPDU_FR			BIT(25)
#define  PAE_EG_TAG_MASK		GENMASK(24, 22)
#define  PAE_EG_TAG(x)			FIELD_PREP(PAE_EG_TAG_MASK, x)
#define  PAE_PORT_FW_MASK		GENMASK(18, 16)
#define  PAE_PORT_FW(x)			FIELD_PREP(PAE_PORT_FW_MASK, x)
#define  BPDU_EG_TAG_MASK		GENMASK(8, 6)
#define  BPDU_EG_TAG(x)			FIELD_PREP(BPDU_EG_TAG_MASK, x)
#define  BPDU_PORT_FW_MASK		GENMASK(2, 0)

#define MT753X_RGAC1			0x28
#define  R02_BPDU_FR			BIT(25)
#define  R02_EG_TAG_MASK		GENMASK(24, 22)
#define  R02_EG_TAG(x)			FIELD_PREP(R02_EG_TAG_MASK, x)
#define  R02_PORT_FW_MASK		GENMASK(18, 16)
#define  R02_PORT_FW(x)			FIELD_PREP(R02_PORT_FW_MASK, x)
#define  R01_BPDU_FR			BIT(9)
#define  R01_EG_TAG_MASK		GENMASK(8, 6)
#define  R01_EG_TAG(x)			FIELD_PREP(R01_EG_TAG_MASK, x)
#define  R01_PORT_FW_MASK		GENMASK(2, 0)

#define MT753X_RGAC2			0x2c
#define  R0E_BPDU_FR			BIT(25)
#define  R0E_EG_TAG_MASK		GENMASK(24, 22)
#define  R0E_EG_TAG(x)			FIELD_PREP(R0E_EG_TAG_MASK, x)
#define  R0E_PORT_FW_MASK		GENMASK(18, 16)
#define  R0E_PORT_FW(x)			FIELD_PREP(R0E_PORT_FW_MASK, x)
#define  R03_BPDU_FR			BIT(9)
#define  R03_EG_TAG_MASK		GENMASK(8, 6)
#define  R03_EG_TAG(x)			FIELD_PREP(R03_EG_TAG_MASK, x)
#define  R03_PORT_FW_MASK		GENMASK(2, 0)

enum en7581_gsw_to_cpu_fw {
	EN7581_GSW_TO_CPU_DEFAULT,
	EN7581_GSW_TO_CPU_EXCLUDE = 4,
	EN7581_GSW_TO_CPU_INCLUDE = 5,
	EN7581_GSW_TO_CPU_ONLY = 6,
	EN7581_GSW_TO_CPU_DROP = 7,
};
#endif /* MT753X_BPC */

/*
 * MDIO-IAC command words.  The frozen en7581_gsw_regs.h carries the field
 * macros and the EN7581_GSW_MDIO_* enum, but its MT7531_MDIO_CL22_* /
 * MT7531_MDIO_CL45_* convenience macros still spell the enum with the
 * pre-salvage MT7531_MDIO_* names that the header itself does not define.
 * Re-derive the four words here from the exported field macros.
 */
#define EN7581_GSW_MDIO_CL22_READ	\
	(MT7531_MDIO_ST(EN7581_GSW_MDIO_ST_CL22) | \
	 MT7531_MDIO_CMD(EN7581_GSW_MDIO_READ))
#define EN7581_GSW_MDIO_CL22_WRITE	\
	(MT7531_MDIO_ST(EN7581_GSW_MDIO_ST_CL22) | \
	 MT7531_MDIO_CMD(EN7581_GSW_MDIO_WRITE))
#define EN7581_GSW_MDIO_CL45_ADDR	\
	(MT7531_MDIO_ST(EN7581_GSW_MDIO_ST_CL45) | \
	 MT7531_MDIO_CMD(EN7581_GSW_MDIO_ADDR))
#define EN7581_GSW_MDIO_CL45_READ	\
	(MT7531_MDIO_ST(EN7581_GSW_MDIO_ST_CL45) | \
	 MT7531_MDIO_CMD(EN7581_GSW_MDIO_READ))
#define EN7581_GSW_MDIO_CL45_WRITE	\
	(MT7531_MDIO_ST(EN7581_GSW_MDIO_ST_CL45) | \
	 MT7531_MDIO_CMD(EN7581_GSW_MDIO_WRITE))

/* switch_port VLAN ioctl flag bits (RouterOS 0x89FE sub 6 / sub 4..5).
 * Values mirror the bridge VLAN flags used by the vendor backend and by
 * alder_eth's ppe_ops_port_add_vlan(). */
#define EN7581_GSW_VLAN_PVID		BIT(1)	/* 0x2 */
#define EN7581_GSW_VLAN_UNTAGGED	BIT(2)	/* 0x4 */
#define EN7581_GSW_VLAN_FORCE		BIT(3)	/* 0x8 */

/* ------------------------------------------------------------------ */
/* Vendor-private overlays                                            */
/* ------------------------------------------------------------------ */

/*
 * struct en7581_gsw_stat_block - the 0x3f0-byte vendor statistics block at
 * switch_port+0x318 (headers name the first 16 bytes "queue_bitmap"; the
 * core treats the whole region as the block):
 *
 *   flags[0..1]  128-bit validity bitmap, bit i = stat name i is valid
 *   value[0..123] u64 value of stat name i at value[i]
 *
 * switch_port_get_ethtool_stats() first writes the four fast-path counters
 * at offset 0x1f8 (value[61..64]) and marks bits 61..64 valid, so WP4 must
 * preserve those words and OR its own validity bits instead of clearing.
 */
struct en7581_gsw_stat_block {
	u64	flags[2];
	u64	value[124];
};
static_assert(sizeof(struct en7581_gsw_stat_block) == 0x3f0);

#define EN7581_GSW_PORT_STATS_OFFSET	0x318
static_assert(offsetof(struct switch_port, queue_bitmap) ==
	      EN7581_GSW_PORT_STATS_OFFSET);
static_assert(offsetof(struct switch_port, cfg) ==
	      EN7581_GSW_PORT_STATS_OFFSET +
	      sizeof(struct en7581_gsw_stat_block));

/*
 * struct en7581_gsw_link_state - the switch_phy fields the vendor's link
 * handler reads.  switch.h recovers mii_if_info at +0x08 and the status
 * word at +0x188 but keeps the active settings block as padding; the
 * byte offsets below are the phy_helper ABI (struct phy_settings_block at
 * phy+0x58, same overlay alder_ppe_link_changed_sub uses).
 */
struct en7581_gsw_link_state {
	u8	pad0[0x58];
	u16	link;		/* +0x58 active link (0/1) */
	u8	pad1[0x0a];
	u32	speed;		/* +0x64 Mbps */
	u8	duplex;		/* +0x68 1 = full */
	u8	pad2[0x5f];
	u32	rx_fc;		/* +0xc8 pause.rx_pause */
	u32	tx_fc;		/* +0xcc pause.tx_pause */
};
static_assert(offsetof(struct en7581_gsw_link_state, link) == 0x58);
static_assert(offsetof(struct en7581_gsw_link_state, speed) == 0x64);
static_assert(offsetof(struct en7581_gsw_link_state, duplex) == 0x68);
static_assert(offsetof(struct en7581_gsw_link_state, rx_fc) == 0xc8);
static_assert(offsetof(struct en7581_gsw_link_state, tx_fc) == 0xcc);

/*
 * switch_fdb_event key handed to type->fdb_set() (switch_dev.c).
 *
 * Byte 8 is the vendor add/delete selector the repaired core writes
 * (C6 / wp12c6_fdb_event_type.patch): switch_fdb_enqueue() stores
 * (event == SWITCHDEV_FDB_ADD_TO_DEVICE) there, exactly as the vendor
 * core does at 0x3b58-0x3b5c (cmp x24,#3 / cset / strb w0,[x2,#40]).
 * The 8-byte prefix (vid, addr) is unchanged, so an unrepaired core
 * (which leaves byte 8 zero) stays layout-compatible.
 */
struct en7581_gsw_fdb_key {
	u16	vid;
	u8	addr[ETH_ALEN];
	u8	is_add;		/* vendor +0x28: event == ADD_TO_DEVICE */
} __packed;
static_assert(offsetof(struct en7581_gsw_fdb_key, is_add) == 8);

/* Decoded ATU entry (mt7530_fdb). */
struct en7581_gsw_fdb {
	u8	mac[ETH_ALEN];
	u16	vid;
	u8	port_mask;
	u8	aging;
	bool	noarp;
};

/* [C5] ATU full-table dump support (0x89FB/0x89FC -> +0x180/+0x188).
 *
 * The official net only ever issues 0x89FC, from its switch-object timer
 * (net 0x6dd08, armed by 0x6f084 every 10 ticks), with the buffer at
 * object+0x58 inside a 0x6ac-byte heap object.  It ignores the ioctl
 * return value and never reads those 12 bytes back, and the vendor
 * backends leave both dump slots NULL, so there is no official layout to
 * match.  Writing a table into that buffer would therefore be guesswork
 * against a peer whose size is unknown; the dump instead keeps a
 * module-owned snapshot and reports the entry count as the return value
 * (a positive count would even be visible to net if it ever looked).
 * The snapshot is exposed to userspace through /proc/en7581_gsw/atu (text)
 * and a char device (binary struct + optional mmap), which is the only
 * path with a defined layout.
 */
#define EN7581_GSW_DUMP_MAX	256
#define EN7581_GSW_DUMP_MAGIC	0x45474d44	/* "EGMD" */

/* One dumped ATU entry, 32 bytes, packed (userspace ABI, little-endian). */
struct en7581_gsw_dump_entry {
	u8	mac[6];		/* +0x00 */
	u8	port_mask;	/* +0x06 ATRD port map */
	u8	aging;		/* +0x07 ATRD age field */
	u16	vid;		/* +0x08 CVID */
	u16	flags;		/* +0x0a bit0 static, bit1 valid */
	u32	index;		/* +0x0c ATU walk ordinal */
	u32	reserved[4];	/* +0x10 */
};
static_assert(sizeof(struct en7581_gsw_dump_entry) == 0x20);

#define EN7581_GSW_DUMP_F_STATIC	BIT(0)
#define EN7581_GSW_DUMP_F_VALID		BIT(1)

/* Snapshot header: magic, entry size, capacity, count, seq, status. */
struct en7581_gsw_dump_hdr {
	u32	magic;		/* +0x00 */
	u32	entry_size;	/* +0x04 */
	u32	capacity;	/* +0x08 EN7581_GSW_DUMP_MAX */
	u32	count;		/* +0x0c entries in entries[] */
	u32	seq;		/* +0x10 bump on every refresh */
	u32	status;		/* +0x14 0 ok, -errno on walk failure */
	u32	truncated;	/* +0x18 1 if the ATU held more than capacity */
	u32	table_size;	/* +0x1c EN7581_GSW_NUM_FDB_RECORDS */
};
static_assert(sizeof(struct en7581_gsw_dump_hdr) == 0x20);

/* Per-port software mirror of the VLAN/security knobs. */
struct en7581_gsw_port_state {
	u16	pvid;
	u8	frame_types;
	bool	ingress_filtering;
	bool	learning;
	bool	vlan_filtering;
	bool	enabled;
};

#define EN7581_GSW_PORTS		EN7581_GSW_NUM_PORTS	/* 7 */

/* ------------------------------------------------------------------ */
/* TX tag latch (design section 9.1; consumed by WP3 en7581_tx_fast()) */
/* ------------------------------------------------------------------ */

struct en7581_tx_tag {
	u8	port;
	u8	tpid;
	u16	pad;
};

DECLARE_PER_CPU(struct en7581_tx_tag, en7581_gsw_tx_tag);

void en7581_gsw_latch_tx_tag(u8 port, u8 tpid);
u32 en7581_gsw_tx_tag_value(void);	/* (tpid<<8)|(1<<port), 0 if unset */
u8 en7581_gsw_tx_tag_port(void);
u8 en7581_gsw_tx_tag_tpid(void);

/* ------------------------------------------------------------------ */
/* WP4 register layer entry points                                     */
/* ------------------------------------------------------------------ */

/* Lifecycle (strong replacements of the foundation weak stubs). */
int en7581_gsw_init(struct en7581_fp *fp);
void en7581_gsw_cleanup(struct en7581_fp *fp);
int en7581_gsw_mdio_read(struct en7581_fp *fp, int phy, int reg);
void en7581_gsw_mdio_write(struct en7581_fp *fp, int phy, int reg, int val);

/* Chip identification: 0 when the CREV name is EN7581/MT7531 family. */
int en7581_gsw_identify(struct en7581_fp *fp);
const char *en7581_gsw_chip_name(struct en7581_fp *fp);

/* Full two-half setup (DSA common then ffsw), also used by type->reset. */
int en7581_gsw_apply_static(struct en7581_fp *fp);

/* Register primitives. */
/* C19: link aggregation.  arming/disarming is driven from the backend's
 * ->stop and the probe; the three bond slots are installed in
 * en7581_switch_ops.c.
 */
struct en7581_fp;
int en7581_gsw_lag_start(struct en7581_fp *fp);
void en7581_gsw_lag_stop(struct en7581_fp *fp);
void en7581_gsw_bond_add(struct switch_port *port, u16 bond_idx, int active);
void en7581_gsw_bond_set_state(struct switch_port *port, u16 bond_idx,
			       u32 state, struct switch_port **active);
int en7581_gsw_bond_flush(struct switch_mac *mac, u32 bond, u16 vid);
/* QEMU-only validation entry: same pair check as the bond path, then
 * program group 0 with @pa/@pb.  No EXPORT_SYMBOL; the gate resolves this
 * text symbol through kprobe.
 */
int en7581_gsw_lag_test_pair(struct switch_mac *mac, int pa, int pb);

int en7581_gsw_reg_read(struct switch_mac *mac, u32 reg);
int en7581_gsw_reg_write(struct switch_mac *mac, u32 reg, u32 val);

/* switch_type operations implemented in en7581_gsw.c. */
int en7581_gsw_port_set_switched(struct switch_port *port,
				 unsigned long *set, unsigned long *clear);
int en7581_gsw_port_set_enabled(struct switch_mac *mac,
				struct switch_port *port, int state);
int en7581_gsw_port_xmit(struct switch_port *port, struct sk_buff *skb,
			 u32 cpu, void *iso_ctx);
int en7581_gsw_port_xmit_fast(struct switch_port *port, struct fp_buf *fpb,
			      void *iso_ctx);
void en7581_gsw_port_link_changed(struct switch_port *port);
int en7581_gsw_port_info(struct switch_port *port, void *out);
int en7581_gsw_set_stp(struct switch_port *port, u32 mst, u32 state);
int en7581_gsw_set_aging(struct switch_mac *mac, u32 aging);
int en7581_gsw_port_set_opts(struct switch_port *port);
int en7581_gsw_port_flush(struct switch_port *port, u32 vid);
int en7581_gsw_port_add_vlan(struct switch_mac *mac,
			     struct switch_port *port, u16 vid, u32 flags);
int en7581_gsw_port_del_vlan(struct switch_mac *mac,
			     struct switch_port *port, u16 vid);
int en7581_gsw_port_set_vlan_opts(struct switch_port *port, u32 flags);
int en7581_gsw_fdb_set(struct switch_mac *mac, u32 port, u8 flags, void *fdb);
int en7581_gsw_fdb_get(struct switch_mac *mac, const u8 *key, void *out);
/* [C2] 0x89F2/0x89F3 rate limit: +0x48 set_bandwidth slot. */
int en7581_gsw_set_bandwidth(struct switch_port *port, u32 tx, u32 rx);
/* [C1] 0x89F5 mirroring: +0x158 master slot and +0x160 port slot. */
int en7581_gsw_set_mirror(struct switch_mac *mac, u32 mirror, u32 flags);
int en7581_gsw_set_mirror_port(struct switch_port *port, u32 enable,
			       u32 ingress, u32 mirror_port);
/* [C4] multicast MDB offload: +0xd8 / +0xe0 / +0xe8. */
int en7581_gsw_mdb_set(struct switch_mac *mac, struct switch_port *port,
		       void *entry, int add, int is_new);
void en7581_gsw_mdb_update(struct switch_mac *mac, struct switch_port *port,
			   u8 flags);
void en7581_gsw_update_mc_flooding(struct switch_mac *mac);
/* [C5] ATU full-table dump: +0x180 dump and +0x188 dump2. */
int en7581_gsw_dump(struct switch_mac *mac, void __user *ubuf);
int en7581_gsw_dump2(struct switch_mac *mac, void __user *ubuf);
int en7581_gsw_dump_refresh(struct switch_mac *mac);
int en7581_gsw_dump_snapshot_get(struct en7581_gsw_dump_hdr *hdr,
				 struct en7581_gsw_dump_entry *out, u32 cap);
int en7581_gsw_set_l2mtu(struct switch_mac *mac, u32 l2mtu);
int en7581_gsw_rx(struct switch_mac *mac, struct sk_buff *skb);
int en7581_gsw_rx_fast(struct switch_mac *mac, struct fp_buf *fpb);
void en7581_gsw_update_stats(struct switch_mac *mac);

/* Per-port static programming helpers shared with the ops file. */
void en7581_gsw_cpu_port_config(struct en7581_fp *fp);
void en7581_gsw_mib_reset(struct en7581_fp *fp);
void en7581_gsw_disable_ports(struct en7581_fp *fp);

#endif /* _EN7581_GSW_H */
