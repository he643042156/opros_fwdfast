/* SPDX-License-Identifier: GPL-2.0 */
/*
 * switch.h - RouterOS switch framework ABI and shared declarations.
 *
 * Reconstructed from RouterOS 7.26beta7 arm64 switch.ko (Linux 5.6.3) and
 * the chip backend alder_eth.ko.  The struct switch_type layout below is not
 * guessed: it is recovered from the relocation table of the alder_eth.ko
 * switch_type instance at .data+0x22f0 (which is followed by the next object
 * at .data+0x24f0, proving the 0x200 size).
 *
 *	.data+0x22f0  struct switch_type "alder" instance
 *	.data+0x24f0  next object (miami sfp phy ops)
 *
 * The per-device structures (switch_mac / switch_port / switch_phy) and their
 * offsets were recovered instruction-by-instruction from switch.ko; every
 * offset below is a vendor offset and is asserted in switch_abi_check.c.
 *
 * ADAPTED: the vendor compiled the layouts with assembler-level padding.
 * This header uses natural C plus explicit pad arrays; the BUILD_BUG_ONs in
 * switch_abi_check.c keep every member at the vendor offset.  Do not reorder
 * members.  The pad arrays named "unknown" cover vendor state whose meaning
 * was not recovered (stat regions, per-queue entry tail); they are preserved
 * only so that offsets after them stay correct.
 */
#ifndef _ROS_SWITCH_H
#define _ROS_SWITCH_H

#include <linux/types.h>
#include <linux/list.h>
#include <linux/netdevice.h>
#include <linux/skbuff.h>
#include <linux/if.h>
#include <linux/if_ether.h>
#include <linux/ethtool.h>
#include <linux/bitops.h>
#include <linux/workqueue.h>
#include <linux/mutex.h>
#include <linux/notifier.h>
#include <linux/mii.h>
#include <linux/netlink.h>
#include <linux/percpu.h>

struct switch_type;
struct device_node;
struct switch_mac;
struct switch_port;
struct switch_phy;
struct switch_phy_group;
struct fp_buf;
struct switchdev_obj;

/* ------------------------------------------------------------ phy ops ABI */

/*
 * struct switch_phy_ops - operations the PHY abstraction layer invokes.
 * Size 0x50, recovered from the alder .data layout (embedded in switch_type
 * at +0x1b0 and from the miami_sfp_* instance at .data+0x24f0).
 *
 * The first member points at the default ops table that phy_helper uses for
 * the callbacks the chip does not override; alder sets
 * switch_type.phy_ops = &switch_type.phy_ops_store and
 * phy_ops_store.default_ops = &phy_default_ops.
 */
struct switch_phy_ops {
	const struct switch_phy_ops *default_ops;	/* +0x00 */
	int (*init)(struct switch_phy *phy);		/* +0x08 */
	void (*reserved_10)(void);			/* +0x10 */
	int (*enable)(struct switch_phy *phy);		/* +0x18 */
	int (*disable)(struct switch_phy *phy);		/* +0x20 */
	int (*set_settings)(struct switch_phy *phy,
			    const struct ethtool_link_ksettings *cmd); /* +0x28 */
	int (*get_settings)(struct switch_phy *phy,
			    struct ethtool_link_ksettings *cmd); /* +0x30 */
	void (*dump)(struct switch_phy *phy, void __user *ubuf); /* +0x38 */
	void (*reserved_40)(void);			/* +0x40 */
	void (*reserved_48)(void);			/* +0x48 */
};

/* --------------------------------------------------------------- phy core */

/*
 * struct switch_phy_group - lanes that share one PHY address group.
 *
 *	+0x00  of_node of the "phys" group
 *	+0x08  array of switch_phy pointers
 *	+0x18  lane count (u16; 8 bytes of vendor padding follow the array
 *	       pointer)
 */
struct switch_phy_group {
	struct device_node	*of_node;	/* +0x00 */
	struct switch_phy	**ports;	/* +0x08 */
	u8			pad_10[8];	/* +0x10 */
	u16			lanes;		/* +0x18 */
	u8			pad_1a[6];	/* +0x1a */
};

/*
 * struct switch_phy - per-port PHY state embedded at switch_port+0x08.
 *
 * Recovered layout: a standard struct mii_if_info at +0x08 (so mii.dev is
 * phy+0x20, mii.mdio_read phy+0x28, mii.mdio_write phy+0x30), the chip
 * link-change callback at +0x38, the PHY driver status word at +0x188, a
 * second ops pointer at +0x2b0 and the lane group at +0x2b8.
 *
 * switch_port_mdio_read/write (installed by the port constructor) are the
 * mii_if_info callbacks; switch_port_link_changed is the +0x38 callback and
 * forwards to mac->type->link_changed(port) after deriving the port from
 * phy->mii.dev (vendor 0x1007ac).
 *
 * state bit2 is the "phy enabled" latch that switch_stop_all_ports and
 * switch_port_stop test before calling phy_disable().
 */
struct switch_phy {
	const struct switch_phy_ops *ops;	/* +0x000 */
	struct mii_if_info	mii;		/* +0x008 */
	void (*link_changed)(struct switch_phy *phy);	/* +0x038 */
	u8			pad_040[0x148];	/* +0x040 */
	union {
		u64 status;			/* +0x188 */
		struct {
			u32 status_lo;		/* +0x188 */
			u16 state;		/* +0x18c */
			u16 status_hi;		/* +0x18e */
		};
	};
	u8			pad_190[0x120];	/* +0x190 */
	void			*misc_ops;	/* +0x2b0 (misc ioctl table) */
	struct switch_phy_group	*group;		/* +0x2b8 */
};

/* ------------------------------------------------------- per-queue state */

/*
 * struct switch_tx_queue - mac-level tx ring bookkeeping, 128 slots at
 * switch_mac+0xd40, stride 0x40.
 *
 *	+0x00  ring pointer (kfree'd by switch_cleanup)
 *	+0x08  producer index (ports appended by port_xmit)
 *	+0x0c  consumer index (advanced by switch_tx)
 *
 * Both indices are free-running u32; the ring is indexed modulo the
 * per-mac tx_buffer_count, which is always a power of two.
 */
struct switch_tx_queue {
	void		*ring;		/* +0x00 */
	u32		producer;	/* +0x08 */
	u32		consumer;	/* +0x0c */
	u8		pad_10[0x30];	/* +0x10 */
};

/*
 * struct switch_port_queue - per-port xmit accounting, 128 slots at
 * switch_port+0x780, stride 0x40.
 *
 * The vendor's switch_tx() decrements in_transmit at [port + q*0x40 + 0x784]
 * after a transmit and compares it with mac->max_tx_buffers_per_port.
 * switch_pre_start zeroes 0x2000 bytes starting at +0x784, i.e. q0.index is
 * deliberately preserved.
 */
struct switch_port_queue {
	u32		index;		/* +0x00 queue index */
	u32		in_transmit;	/* +0x04 in-flight buffers */
	u8		pad_08[0x38];	/* +0x08 */
};

/*
 * struct switch_hang_stat - one detector state machine (0x1c bytes).
 * mac->hang_stats[4] sits at switch_mac+0x4cc8.
 */
struct switch_hang_stat {
	u32	last_tx_packets;	/* +0x00 */
	u32	last_tx_bytes;		/* +0x04 */
	u32	last_rx_packets;	/* +0x08 */
	u32	last_rx_bytes;		/* +0x0c */
	u32	tx_progress;		/* +0x10 */
	u32	tx_stale;		/* +0x14 */
	u32	rx_stale;		/* +0x18 */
};

/* ------------------------------------------------------------- switch_port */

/*
 * struct switch_port - private data of one front-panel port net_device.
 * Size 0x27c0.  The 0x2d0..0x317 range and the tail of each per-queue entry
 * were not recovered; they are preserved as padding.
 */
struct switch_port {
	struct net_device	*dev;		/* +0x0000 */
	struct switch_phy	phy;		/* +0x0008 */
	void			*sfp;		/* +0x02c8 */
	u8			unknown_2d0[0x48];	/* +0x02d0 */
	unsigned long		queue_bitmap[2];	/* +0x0318 (128 bits) */
	u8			unknown_328[0x3e0];	/* +0x0328 */
	u16			cfg;		/* +0x0708 */
	u16			id;		/* +0x070a */
	u8			pad_70c[4];	/* +0x070c */
	struct switch_mac	*mac;		/* +0x0710 */
	u32			tx_bandwidth;	/* +0x0718 */
	u32			rx_bandwidth;	/* +0x071c */
	u32			isolation;	/* +0x0720 */
	u32			lanes;		/* +0x0724 */
	u32			iso_prev;	/* +0x0728 */
	u8			pad_72c[4];	/* +0x072c (unrecovered) */
	u8			iso_bitmap[16];	/* +0x0730 */
	u16			bond;		/* +0x0740 */
	u8			bond_active;	/* +0x0742 */
	u8			pad_743[0x3d];	/* +0x0743 */
	struct switch_port_queue tx_queues[128];	/* +0x0780 (0x2000) */
	u8			pad_2780[4];	/* +0x2780 */
	u16			opts;		/* +0x2784 */
	u8			stp_state;	/* +0x2786 */
	u8			pad_2787[1];	/* +0x2787 */
	u8			*vlan_bitmap;	/* +0x2788 */
	u32			flags2;		/* +0x2790 bit0: stp active */
	u8			pad_2794[4];	/* +0x2794 */
	struct device_node	*of_node;	/* +0x2798 */
	u8			pad_27a0[0x20];	/* +0x27a0 */
};

/* -------------------------------------------------------------- switch_mac */

/*
 * struct switch_mac - private data of the switch net_device.
 * Size 0x5380.  cpu_ids[] holds the raw port number of each CPU port as a
 * 32-bit word (the vendor constructor stores a word per slot, at most four);
 * cpu_index_by_port[] at +0x2f0 maps a port id back to its CPU slot.  Both
 * extents are proven by the fixed offsets of cpu_index_by_port/fdb.
 */
struct switch_mac {
	struct net_device	*dev;		/* +0x0000 */
	u32			id;		/* +0x0008 */
	u32			variant;	/* +0x000c */
	u32			switch_index;	/* +0x0010 */
	u32			tx_buffer_count;/* +0x0014 */
	u32			l2mtu_limit;	/* +0x0018 */
	u8			pad_1c[4];	/* +0x001c */
	u32			flags;		/* +0x0020 bit0: fdb/stats wired */
	u8			pad_24[0x34];	/* +0x0024 */
	struct mii_if_info	mii;		/* +0x0058 (dev +0x70, r/w +0x78/+0x80) */
	u8			pad_88[0x10];	/* +0x0088 */
	struct device_node	*of_node;	/* +0x0098 */
	struct switch_type	*type;		/* +0x00a0 */
	u32			stat_count;	/* +0x00a8 */
	u8			pad_ac[0x14];	/* +0x00ac */
	int			reserved_c0;	/* +0x00c0 (init -1) */
	u32			unknown_c4;	/* +0x00c4 */
	u8			pad_c8[0x200];	/* +0x00c8 */
	u32			cpu_port_count;	/* +0x02c8 */
	unsigned long		cpu_bitmap[2];	/* +0x02d0 (128 bits) */
	u32			cpu_ids[4];	/* +0x02e0 raw CPU port numbers */
	int			cpu_index_by_port[128];	/* +0x02f0 */
	void			*fdb;		/* +0x04f0 */
	struct list_head	switch_macs;	/* +0x04f8 */
	u32			port_count;	/* +0x0508 */
	u8			pad_50c[4];	/* +0x050c */
	unsigned long		port_bitmap[2];	/* +0x0510 (128 bits) */
	u32			max_tx_buffers_per_port; /* +0x0520 */
	u8			pad_524[4];	/* +0x0524 */
	struct switch_port	*ports_by_id[128];	/* +0x0528 */
	struct switch_port	*ports[128];	/* +0x0928 */
	u32			open_count;	/* +0x0d28 */
	u32			wake_cursor;	/* +0x0d2c (atomic cursor) */
	u8			pad_d30[0x10];	/* +0x0d30 */
	struct switch_tx_queue	tx_queues[128];	/* +0x0d40 (0x2000) */
	u32			stat_group_count;	/* +0x2d40 */
	u8			pad_2d44[4];	/* +0x2d44 */
	u8			stat_region[0xfc0];	/* +0x2d48 (4 x 0x3f0) */
	u8			stat_values[0xfc0];	/* +0x3d08 (4 x 0x3f0) */
	struct switch_hang_stat	hang_stats[4];	/* +0x4cc8 */
	unsigned long		cpumask[8];	/* +0x4d38 (512 bits) */
	u8			iso_bitmap[0x200];	/* +0x4d78, 32 x 16-byte groups */
	struct switch_phy	master_phy;	/* +0x4f78 (master port PHY) */
	u8			pad_5238[0x50];	/* +0x5238 */
	struct work_struct	restart_work;	/* +0x5288 */
	void			*bonds;		/* +0x52a8 */
	void			*mdb;		/* +0x52b0 */
	u32			bridge_id;	/* +0x52b8 (set_bridge source) */
	u32			unknown_52bc;	/* +0x52bc */
	struct notifier_block	switchdev_nb;	/* +0x52c0 */
	struct notifier_block	blk_nb;		/* +0x52d8 */
	struct workqueue_struct	*wq;		/* +0x52f0 */
	struct mutex		fdb_mutex;	/* +0x52f8 */
	u32			stopping;	/* +0x5318 */
	u8			pad_531c[0x64];	/* +0x531c */
};

/* ----------------------------------------------------------- ops table ABI */

/*
 * Every member offset below was verified against the alder_eth.ko
 * .rela.data table for the switch_type at .data+0x22f0.  Argument lists are
 * recovered from switch.ko call sites; where a member is NULL in alder the
 * call site is the only source and is noted "low confidence".
 */
struct switch_type {
	struct list_head	list;		/* +0x00 registry links */
	int			id;		/* +0x10 switch family id (0x29 = alder) */
	int			tx_reserve;	/* +0x14 tx buffers reserved per port */
	int			overhead;	/* +0x18 mutable L2 headroom */
	u32			flags;		/* +0x1c bit0: port mdio flags bit2 */
	u32			max_l2mtu;	/* +0x20 */
	u32			fdb_size;	/* +0x24 kmalloc() size of FDB hash */
	u32			bond_count;	/* +0x28 bond slots, stride 0x28 */
	u32			vlan_bitmap_size; /* +0x2c port vlan bitmap bytes */
	u32			flags2;		/* +0x30 bit0: skip queue/stat bitmap */
	u32			reserved_34;	/* +0x34 */
	const u16		*queue_map;	/* +0x38 static queue->port table */
	struct switch_phy_ops	*phy_ops;	/* +0x40 -> &phy_ops_store */

	int  (*set_bandwidth)(struct switch_port *port, u32 tx, u32 rx);
						/* +0x48 */
	int  (*set_switched)(struct switch_port *port, unsigned long *set,
			     unsigned long *clear);	/* +0x50 */
	int  (*set_isolation)(struct switch_port *port, u32 old, u32 new);
						/* +0x58 */
	int  (*set_enabled)(struct switch_mac *mac, struct switch_port *port,
			    int state);		/* +0x60 */
	int  (*set_mac_address)(struct switch_port *port, const u8 *addr);
						/* +0x68 */
	int  (*port_xmit)(struct switch_port *port, struct sk_buff *skb,
			  u32 cpu, void *iso_ctx);	/* +0x70 */
	int  (*port_xmit_fast)(struct switch_port *port, struct fp_buf *fpb,
			       void *iso_ctx);	/* +0x78 */
	void (*link_changed)(struct switch_port *port);	/* +0x80 */
	int  (*info)(struct switch_port *port, void *out);	/* +0x88 */
	int  (*set_stp)(struct switch_port *port, u32 mst, u32 state);
						/* +0x90 */
	int  (*set_bridge)(struct switch_mac *mac, u32 *bridge);
						/* +0x98 */
	int  (*set_aging)(struct switch_mac *mac, u32 aging);	/* +0xa0 */
	int  (*set_opts)(struct switch_port *port);	/* +0xa8 */
	int  (*port_flush)(struct switch_port *port, u32 vid);	/* +0xb0 */
	int  (*port_add_vlan)(struct switch_mac *mac, struct switch_port *port,
			      u16 vid, u32 flags);	/* +0xb8 */
	int  (*port_del_vlan)(struct switch_mac *mac, struct switch_port *port,
			      u16 vid);			/* +0xc0 */
	int  (*port_set_vlan_opts)(struct switch_port *port, u32 flags);
							/* +0xc8 */
	int  (*flush_vlan)(struct switch_mac *mac, u32 bond, u16 vid);
							/* +0xd0 (NULL on alder) */
	int  (*mdb_set)(struct switch_mac *mac, struct switch_port *port,
			void *entry, int add, int is_new);	/* +0xd8 */
	void (*mdb_update)(struct switch_mac *mac, struct switch_port *port,
			   u8 flags);			/* +0xe0 low confidence */
	void (*update_mc_flooding)(struct switch_mac *mac);	/* +0xe8 */
	int  (*bond_flush)(struct switch_mac *mac, u32 bond, u16 vid);
						/* +0xf0 */
	void (*bond_add)(struct switch_port *port, u16 bond_idx, int active);
						/* +0xf8 */
	void (*bond_set_state)(struct switch_port *port, u16 bond_idx,
			       u32 state, struct switch_port **active);
						/* +0x100 */
	int  (*fdb_set)(struct switch_mac *mac, u32 port, u8 flags, void *fdb);
						/* +0x108 */
	int  (*fdb_get)(struct switch_mac *mac, const u8 *key, void *out);
						/* +0x110 */
	int  (*init)(struct switch_mac *mac);		/* +0x118 */
	void (*cleanup)(struct switch_mac *mac);	/* +0x120 */
	void (*reset)(struct switch_mac *mac);		/* +0x128 */
	int  (*check)(struct switch_mac *mac);		/* +0x130 */
	void (*stop)(struct switch_mac *mac);		/* +0x138 */
	int  (*rx)(struct switch_mac *mac, struct sk_buff *skb); /* +0x140 */
	int  (*rx_fast)(struct switch_mac *mac, struct fp_buf *fpb);
						/* +0x148 */
	int  (*set_l2mtu)(struct switch_mac *mac, u32 l2mtu);	/* +0x150 */
	int  (*set_mirror)(struct switch_mac *mac, u32 mirror, u32 flags);
						/* +0x158 */
	int  (*set_mirror_port)(struct switch_port *port, u32 enable,
				u32 ingress, u32 mirror_port);	/* +0x160 */
	int  (*read)(struct switch_mac *mac, u32 reg);	/* +0x168 */
	int  (*write)(struct switch_mac *mac, u32 reg, u32 val);	/* +0x170 */
	void (*update_stats)(struct switch_mac *mac);	/* +0x178
				 * call sites pass the mac in x0; alder's
				 * ppe_ops_update_stats indexes mac+0x530 */
	int  (*dump)(struct switch_mac *mac, void __user *ubuf);	/* +0x180 */
	int  (*dump2)(struct switch_mac *mac, void __user *ubuf);	/* +0x188 */
	void (*self_test)(struct switch_mac *mac, u32 flags, u32 reserved,
			  u32 len, u32 data_low);	/* +0x190 */
	int  (*ioctl)(struct switch_port *port, u32 cmd, u32 reg,
		      u32 a4, u32 a5);			/* +0x198 */
	void (*reserved_1a0)(void);			/* +0x1a0 */
	void (*reserved_1a8)(void);			/* +0x1a8 */

	struct switch_phy_ops	phy_ops_store;	/* +0x1b0, 0x50 bytes */
};

/* ---------------------------------------------------------------- registry */

void register_switch_type(struct switch_type *type);
void unregister_switch_type(struct switch_type *type);
int switch_find_type(const int *id);

/*
 * Vendor 0x101b20 / 0x101ca0 are device-tree walkers, not netdev lookups:
 * they match nodes against the "rb,switch-98dx226s"/"rb,switch-98dx8525"
 * table and return the matched node.  On a match @data_out receives
 * match->data, the per-compatible {u32,u32} descriptor.
 */
struct device_node *switch_find_node(struct device_node *from,
				     void **data_out);
struct device_node *switch_find_node_next(struct device_node *from,
					  void **data_out);

/* ------------------------------------------------------------- operations */

/*
 * alloc_switchdev - vendor 0x100e40 (exported).
 *
 * index >= 0 creates "switch%d"; index < 0 uses alloc_etherdev_mqs().  The
 * vendor returns the struct net_device * (netdev_priv(dev) is the
 * switch_mac); callers pass it to register_netdevice().  The net_device is
 * NOT registered and mac->dev is NOT filled in here: the chip backend sets
 * it during its init, exactly as switch.ko expects.
 */
struct net_device *alloc_switchdev(int index, int priv_size, int queues);

/*
 * switch_get_mac - vendor 0x102980 (exported).
 *
 * Reads "mac-offset" from @node.  With the property present the address is
 * taken from the root node, so every port can share the board MAC with a
 * per-port offset; otherwise @node's own address is used.  Falls back to the
 * RouterOS bootloader MAC (copy_rb_mac_address) when the root has none, then
 * to a random address.  Returns true when a MAC was written.
 */
bool switch_get_mac(struct device_node *node, u8 addr[ETH_ALEN]);

int switch_init_add_overhead(struct switch_mac *mac, const u32 *port_map,
			     const u8 *mac_addr, int overhead);
u32 ioremap_reg(unsigned long phys, u32 mask, u32 val);
int switch_init_of_port(struct switch_mac *mac, struct device_node *node,
			const u8 *mac_addr);
int switch_init_of(struct switch_mac *mac, struct device_node *node,
		   const u32 *data);

/*
 * switch_port_create - vendor FUN_00102800 (0x102800).
 *
 * Builds one port.  @mac_addr points at a mutable six-byte buffer: the
 * vendor advances it in place after programming each front-panel port, so
 * sequential ports receive sequential addresses.  cfg bit 8 creates a
 * hidden CPU port (no net_device).
 */
int switch_port_create(struct switch_mac *mac, int port_num, u32 cfg,
		       u8 *mac_addr, u32 lanes, struct device_node *node);

/* device/mac lifecycle - all take the switch private data, as the vendor did */
int switch_pre_start(struct switch_mac *mac);
void switch_post_start(struct switch_mac *mac);
int switch_start(struct switch_mac *mac);
void switch_stop(struct switch_mac *mac);
void switch_cleanup(struct switch_mac *mac);
void switch_restart_task(struct work_struct *work);
void switch_tx_timeout(struct net_device *dev, unsigned int txqueue);

/*
 * Vendor-local helpers (not vendor exports) shared by the reconstructed
 * translation units.  These are recovered functions inside switch.ko, kept
 * non-static so switch_port.c/switch_dev.c can use them as the vendor does.
 */
void switch_port_sync_stp(struct switch_port *port, u16 vid, u16 value,
			  u8 store);
void switch_port_bond_start(struct switch_port *port);
int switch_port_set_isolation(struct switch_port *port, u32 iso);
void switch_close_all_ports(struct switch_mac *mac, unsigned long *bitmap);
void switch_free_ports(struct switch_mac *mac);
void switch_phy_enable(struct switch_phy *phy);
void switch_phy_disable(struct switch_phy *phy);

/* per-port queue helpers, exported by the vendor */
void switch_stop_all_port_queue(struct switch_mac *mac, u32 queue);
void switch_stop_all_port_queues(struct switch_mac *mac);
void switch_wake_all_port_queue(struct switch_mac *mac, u32 queue);
void switch_wake_all_port_queues(struct switch_mac *mac);

/* ------------------------------------------------- switch_port.c entry points */

/*
 * Port net_device ops (vendor 6.18-adapted shapes; each ndo signature is the
 * 6.18 one so switch_init_of() can install them directly):
 */
netdev_tx_t switch_port_xmit(struct sk_buff *skb, struct net_device *dev);
int switch_port_xmit_fast(struct net_device *dev, struct fp_buf *fpb);
netdev_tx_t switch_port_fast_path_start_xmit(struct sk_buff *skb,
					     struct net_device *dev);
netdev_features_t switch_port_features_check(struct sk_buff *skb,
					     struct net_device *dev,
					     netdev_features_t features);
u16 switch_port_select_queue(struct net_device *dev, struct sk_buff *skb,
			     struct net_device *sb_dev);
int switch_port_open(struct net_device *dev);
int switch_port_stop(struct net_device *dev);
int switch_port_change_mtu(struct net_device *dev, int new_mtu);
int switch_port_change_l2mtu(struct net_device *dev, int new_l2mtu);
int switch_port_set_mac_address(struct net_device *dev, void *addr);
void switch_port_get_stats64(struct net_device *dev,
			     struct rtnl_link_stats64 *stats);
void switch_port_tx_timeout(struct net_device *dev, unsigned int txqueue);
int switch_port_mdio_read(struct net_device *dev, int phy_id, int loc);
void switch_port_mdio_write(struct net_device *dev, int phy_id, int loc,
			    int val);
void switch_port_flush(struct switch_port *port, unsigned long vid_range);
void switch_port_link_changed(struct switch_phy *phy);
void switch_port_self_test(struct net_device *dev, struct ethtool_test *test,
			   u64 *data);

/* Port ethtool_ops callbacks (vendor family after 0x1009b0/0x101420). */
void switch_port_get_drvinfo(struct net_device *dev,
			     struct ethtool_drvinfo *info);
int switch_port_get_eeprom_len(struct net_device *dev);
int switch_port_get_eeprom(struct net_device *dev, struct ethtool_eeprom *ee,
			   u8 *data);
int switch_port_set_eeprom(struct net_device *dev, struct ethtool_eeprom *ee,
			   u8 *data);
int switch_port_get_fecparam(struct net_device *dev,
			     struct ethtool_fecparam *f);
int switch_port_set_fecparam(struct net_device *dev,
			     struct ethtool_fecparam *f);
int switch_port_get_settings(struct net_device *dev,
			     struct ethtool_link_ksettings *cmd);
int switch_port_set_settings(struct net_device *dev,
			     const struct ethtool_link_ksettings *cmd);
int switch_port_get_pauseparam(struct net_device *dev,
			       struct ethtool_pauseparam *p);
int switch_port_set_pauseparam(struct net_device *dev,
			       struct ethtool_pauseparam *p);
int switch_port_get_sset_count(struct net_device *dev, int sset);
void switch_port_get_strings(struct net_device *dev, u32 stringset, u8 *data);
void switch_port_get_ethtool_stats(struct net_device *dev,
				   struct ethtool_stats *stats, u64 *data);

/*
 * Vendor ndo_do_ioctl split across the two 6.18 callbacks.  The private
 * 0x89f0..0x89fe range goes through ndo_siocdevprivate; SIOCGMIIPHY/REG
 * through ndo_eth_ioctl.  Both enter switch_port_ioctl().
 */
int switch_port_ioctl(struct net_device *dev, struct ifreq *ifr, int cmd);
int switch_port_siocdevprivate(struct net_device *dev, struct ifreq *ifr,
			       void __user *data, int cmd);
int switch_port_eth_ioctl(struct net_device *dev, struct ifreq *ifr, int cmd);

/*
 * switchdev object callbacks.  The vendor took a struct switchdev_trans *
 * third argument; 6.18 dropped phase-2 transactions, so these carry the
 * 6.18 switchdev_handle_port_obj_add/del callback shape (ctx/extack) and
 * always run the commit step.  See the ADAPTED notes in switch_port.c.
 */
int switch_port_obj_add(struct net_device *dev, const void *ctx,
			const struct switchdev_obj *obj,
			struct netlink_ext_ack *extack);
int switch_port_obj_del(struct net_device *dev, const void *ctx,
			const struct switchdev_obj *obj);
void switch_port_mdb_update(struct switch_port *port,
			    const struct switchdev_obj *obj, int add);

/*
 * Master (switch net_device) helpers living in switch_port.c.  The vendor
 * exported only some of them; the exported shape is kept where the vendor
 * exported it.
 */
void switch_tx(struct switch_mac *mac, u32 queue, int count);
void switch_rx(struct switch_mac *mac, struct sk_buff *skb);
void switch_rx_fast(struct switch_mac *mac, struct fp_buf *fpb);
u16 switch_select_queue(struct net_device *dev, struct sk_buff *skb,
			struct net_device *sb_dev);
int switch_change_mtu(struct net_device *dev, int new_mtu);
int switch_change_l2mtu(struct net_device *dev, int new_l2mtu);
int switch_set_mac_address(struct net_device *dev, void *addr);
int switch_ioctl(struct net_device *dev, struct ifreq *ifr, int cmd);
int switch_siocdevprivate(struct net_device *dev, struct ifreq *ifr,
			  void __user *data, int cmd);
int switch_eth_ioctl(struct net_device *dev, struct ifreq *ifr, int cmd);
void switch_self_test(struct switch_mac *mac, struct ethtool_test *test,
		      u64 *data);

/* port ioctl split into the 6.18 ndo entry points */
int switch_port_ioctl(struct net_device *dev, struct ifreq *ifr, int cmd);
int switch_port_siocdevprivate(struct net_device *dev, struct ifreq *ifr,
			       void __user *data, int cmd);
int switch_port_eth_ioctl(struct net_device *dev, struct ifreq *ifr, int cmd);

/*
 * family 5 (switch_dev.c) bond hooks.  The vendor exports take the bonded
 * net_device and the member port net_device (not a slot index): 0x104128,
 * 0x104130 and 0x104140, all void.
 */
void switch_bond_add(struct net_device *bond_dev, struct net_device *port_dev);
void switch_bond_del(struct net_device *bond_dev, struct net_device *port_dev);
void switch_bond_set_state(struct net_device *bond_dev,
			   struct net_device *port_dev, u32 state);
void switch_sched_mc_flood_update(struct net_device *dev, u32 is_ipv4,
				  u32 value, unsigned long delay);

int switch_get_settings(struct net_device *dev,
			struct ethtool_link_ksettings *cmd);
int switch_set_settings(struct net_device *dev,
			const struct ethtool_link_ksettings *cmd);
int switch_get_pauseparam(struct net_device *dev,
			  struct ethtool_pauseparam *p);
int switch_set_pauseparam(struct net_device *dev,
			  const struct ethtool_pauseparam *p);
void switch_get_strings(struct net_device *dev, u32 stringset, u8 *data);
int switch_get_sset_count(struct net_device *dev, int sset);
void switch_get_ethtool_stats(struct net_device *dev,
			      struct ethtool_stats *stats, u64 *data);
int switch_get_eeprom(struct net_device *dev, struct ethtool_eeprom *e,
		      u8 *data);
int switch_set_eeprom(struct net_device *dev, struct ethtool_eeprom *e,
		      u8 *data);
int switch_get_eeprom_len(struct net_device *dev);
int switch_get_fecparam(struct net_device *dev, struct ethtool_fecparam *f);
int switch_set_fecparam(struct net_device *dev, struct ethtool_fecparam *f);

/* ------------------------------------------------------ switchdev notifiers */

int switch_switchdev_event(struct notifier_block *nb, unsigned long event,
			   void *ptr);
int switch_switchdev_blk_event(struct notifier_block *nb, unsigned long event,
			       void *ptr);

/* --------------------------------------------------------------- globals */

/* list of registered switch_mac instances; vendor exports the head itself */
extern struct list_head switch_macs;

/*
 * Vendor per-CPU "xmit must set the switched bit" latch.  port_xmit and
 * port_xmit_fast consume it and, while set, pass the per-port isolation
 * bitmap context to the chip backend.
 *
 * ADAPTED: the type is u32 to match <linux/ros_fastpath.h>; the variable is
 * defined and exported by the patched vmlinux (EXPORT_PER_CPU_SYMBOL_GPL),
 * not by switch.ko, because built-in bridge2 also references it.
 */
DECLARE_PER_CPU(u32, per_cpu_xmit_switched);

/*
 * switch_mdb_create/destroy - vendor MDB container (switch.ko private).
 * The entries passed to type->mdb_set keep the vendor wire layout; the
 * container itself is implemented in switch_dev.c.
 */
int switch_mdb_create(struct switch_mac *mac);
void switch_mdb_destroy(struct switch_mac *mac);
void switch_update_mc_flooding(struct work_struct *work);

/* -------------------------------------------------- chip phy layer (weak) */

/*
 * The vendor ships these in the PHY helper module.  They are declared weak
 * so this module loads and starts even when that module is absent; every
 * call site guards the pointer.
 */
extern void phy_enable(struct switch_phy *phy);
extern void phy_disable(struct switch_phy *phy);
extern void phy_cleanup(struct switch_phy *phy);
extern void phy_group_free(struct switch_phy_group *group);
extern struct switch_phy_group *phy_group_alloc(u32 lanes,
						struct device_node *node);
extern void sfp_free_gpios(void *sfp);
extern void *sfp_of_get(struct device_node *node);
extern void phy_dump(struct switch_phy *phy);
extern int phy_setup(struct switch_phy *phy);
extern u32 phy_mmd_rd(struct switch_phy *phy, u16 devad, u16 reg);
extern void phy_mmd_wr(struct switch_phy *phy, u16 devad, u16 reg,
		       u32 val);
extern int phy_get_settings(struct switch_phy *phy,
			    struct ethtool_link_ksettings *cmd);
extern int phy_set_settings(struct switch_phy *phy,
			    const struct ethtool_link_ksettings *cmd);
extern int phy_get_pauseparam(struct switch_phy *phy,
			      struct ethtool_pauseparam *p);
extern int phy_set_pauseparam(struct switch_phy *phy,
			      const struct ethtool_pauseparam *p);
extern int phy_get_fecparam(struct switch_phy *phy,
			    struct ethtool_fecparam *f);
extern int phy_set_fecparam(struct switch_phy *phy,
			    struct ethtool_fecparam *f);
extern int phy_read_eeprom_from_ethtool(struct switch_phy *phy, void *data,
					struct ethtool_eeprom *eeprom);
extern int phy_write_eeprom_from_ethtool(struct switch_phy *phy, void *data,
					 struct ethtool_eeprom *eeprom);

/* -------------------------------------------------------------- lifecycle */

int switch_type_init(void);
void switch_type_exit(void);

/* module init/exit glue for the static hang delayed work */
int switch_core_init(void);
void switch_core_exit(void);

/* ------------------------------------------------------------ NETLINK 31 */

int switch_netlink_init(void);
void switch_netlink_cleanup(void);

/*
 * Vendor netlink message builder hooks.  The netlink-ex exports fill a
 * nlmsghdr with type=(op << 8) | (obj & 0xff), three u32 payload words and
 * then call @builder(skb, nlh, data) to append the message body.
 */
typedef int (*switch_netlink_builder_t)(struct sk_buff *skb,
					struct nlmsghdr *nlh, void *data);

int switch_netlink_unicast_ex(u32 portid, u32 op, u32 obj, u32 seq, u32 flags,
			      u32 a, u32 b, u32 c,
			      switch_netlink_builder_t builder, void *data);
int switch_netlink_multicast_ex(u32 group, u32 obj, u32 seq, u32 flags,
				u32 a, u32 b, u32 c,
				switch_netlink_builder_t builder, void *data);

#endif /* _ROS_SWITCH_H */
