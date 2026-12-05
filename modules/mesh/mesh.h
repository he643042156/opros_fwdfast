/* SPDX-License-Identifier: GPL-2.0 */
/*
 * mesh.h - MikroTik RouterOS 7.26beta7 "mesh" vendor module, kernel side.
 *
 * Recovered by REA (Ghidra 12.2) from lib/modules/5.6.3/misc/mesh.ko,
 * sha256 5dea8195650c1a0cb83a1e711a2085719a996f0126c5afb48953f0505142c4bb,
 * and adapted to the Linux 6.18.60 interfaces used by this build tree.
 *
 * Every structure below is derived from the pseudocode of the function(s)
 * cited next to it; no field was invented.  Offsets that are part of the
 * userspace ABI are subject to static_assert() checks in mesh_abi_check.c.
 *
 * Userspace contract (REA: nova/bin/mesh 0x1fb7c, libumsg.so 0x5b1c0):
 *   - nv::kernelSocket() = socket(AF_INET, SOCK_DGRAM, 0) singleton;
 *     ioctl() on that fd with SIOCDEVPRIVATE+1/+5/+6/+7 and a struct ifreq
 *     whose ifr_name selects the device and whose ifr_data points at the
 *     argument below.
 *   - 0x89f5 / 0x89f6 are served by the fixed dummy netdev "mesh"
 *     (mesh_dummy_ioctl, REA 0x1007d0).
 *   - 0x89f7 is served by a mesh instance netdev (mesh_ioctl, REA 0x101770).
 *   - 0x89f1 is NOT implemented by mesh.ko; the daemon sends it to a port
 *     device (REA nova/bin/mesh 0x153f4).  See the deliverable dossier.
 *   - kernel -> userspace notifications use netlink unit 25 with 32 groups;
 *     the daemon binds two sockets, group 1 and group 2 (REA lib.../mesh
 *     0x1bba0, 0x14ce0) and parses the 16-byte header described in
 *     mesh_notify.c.
 */
#ifndef _MESH_H
#define _MESH_H

#include <linux/types.h>
#include <linux/list.h>
#include <linux/spinlock.h>
#include <linux/timer.h>
#include <linux/netdevice.h>
#include <linux/skbuff.h>
#include <linux/if.h>
#include <linux/if_ether.h>

#include "fwdfast.h"		/* struct fp_rx_handler, register_rx_handler() */

/* ---------------------------------------------------------------- ioctls */

/* SIOCDEVPRIVATE + n (0x89f0 + n). */
#define MESH_IOCTL_IFACE_ADD	0x89f5	/* dummy dev: create mesh iface */
#define MESH_IOCTL_IFACE_DEL	0x89f6	/* dummy dev: destroy mesh iface */
#define MESH_IOCTL_INSTANCE	0x89f7	/* mesh dev: 16 io_* commands  */

/* 0x89f1 (SIOCDEVPRIVATE+1, "local seqnum") is handled outside mesh.ko. */

/*
 * struct mesh_iface_arg - argument of 0x89f5/0x89f6, copied 0x14 bytes from
 * ifr->ifr_data (REA 0x1007d0).  On add the kernel writes the new ifindex
 * into ->value and copies all 0x14 bytes back; on delete it copies the
 * user's bytes back unchanged.
 */
struct mesh_iface_arg {
	char name[IFNAMSIZ];	/* 0x00, NUL terminated by user           */
	__u32 value;		/* 0x10, out: ifindex on add               */
};

/*
 * struct mesh_ioc - argument of 0x89f7, copied 0x214 bytes from
 * ifr->ifr_data (REA 0x101770).  Layout verified against the userspace
 * builder nova/bin/mesh 0x155cc:
 *   +0x000 cmd        one of MESH_CMD_*
 *   +0x004 ifindex    device index, 0 = none (dev_get_by_index)
 *   +0x008 data[512]  command payload (userspace caps len at 0x200)
 *   +0x208 len        payload length
 *   +0x20c out        single 32-bit output slot
 *   +0x210 outlen     output length supplied by userspace
 * The vendor module copies the structure in and never copies it back (see
 * the dossier, "0x89f7 out 回写缺失" - kept bit-for-bit faithful here).
 */
struct mesh_ioc {
	__u32 cmd;
	__s32 ifindex;
	__u8 data[512];
	__u32 len;
	__u32 out;
	__u32 outlen;
};

/* The 16 io_* commands, recovered from DAT_00102cf0 (16 * 0x18 entries). */
enum mesh_cmd_id {
	MESH_CMD_SETCFG		= 1,
	MESH_CMD_PORT_ADD	= 2,
	MESH_CMD_PORT_DEL	= 3,
	MESH_CMD_PORT_SETCFG	= 4,
	MESH_CMD_FDB_ADD	= 5,
	MESH_CMD_FDB_DEL	= 6,
	MESH_CMD_FDB_SETCFG	= 7,
	MESH_CMD_FDB_GETCFG	= 8,
	MESH_CMD_SEND		= 9,
	MESH_CMD_FLOOD		= 10,
	MESH_CMD_REXMIT		= 11,
	MESH_CMD_RERECEIVE	= 12,
	MESH_CMD_FLOOD_REQUEST	= 13,
	MESH_CMD_RECEIVE_LOCAL	= 14,
	MESH_CMD_FORWARD_LOCAL	= 15,
	MESH_CMD_TX_SLAVE	= 16,
};

/* Command table flags (REA 0x101770). */
#define MESH_CMD_F_DEV_REQUIRED	0x1	/* dev must be resolvable        */
#define MESH_CMD_F_PORT_REQUIRED 0x2	/* dev must be a port of this mesh */
#define MESH_CMD_F_VAR_LEN	0x4	/* len >= minlen instead of ==    */
#define MESH_CMD_F_VAR_OUTLEN	0x8	/* outlen >= min instead of ==    */

struct mesh_priv;

/*
 * Uniform handler prototype.  The vendor table stores functions with
 * differing C prototypes and relies on the AAPCS convention; the recovered
 * source uses one prototype for all of them (behaviourally identical, the
 * extra arguments are simply ignored by the callee).
 */
typedef int (*mesh_cmd_fn)(struct mesh_priv *priv, struct net_device *dev,
			   void *data, u32 len, u32 *out, u32 outlen);

struct mesh_cmd {
	u32 cmd;
	u32 minlen;
	u32 outlen;
	u32 flags;
	mesh_cmd_fn fn;
};

/* ------------------------------------------------------------- datapath */

/*
 * EtherTypes stored in host (CPU) byte order, exactly as the vendor module
 * does with plain 16-bit stores:
 *   MESH_ETH_P_SHIM 0xAA9A  -> wire bytes 9a aa, canonical EtherType 0x9AAA
 *   MESH_ETH_P_CTRL 0xAB9A  -> wire bytes 9a ab, canonical EtherType 0x9AAB
 * skb->protocol is compared to these host-order constants, matching the
 * userspace (nova/bin/mesh 0x18f34 checks frame[12..13] as 0xab9a).
 */
#define MESH_ETH_P_SHIM		0xAA9A
#define MESH_ETH_P_CTRL		0xAB9A

/* The 4-byte sequence number sits right after the 0xAA9A shim EtherType. */
#define MESH_SHIM_SEQ_OFF	0x0e

/* Port configuration bits (struct mesh_port::cfg, set by io_port_add/
 * io_port_setcfg from the userspace flags; userspace values seen:
 * 0x18101, 0x23a02, 0x3c504 - REA nova/bin/mesh 0x1c190). */
#define MESH_PCFG_ROUTE_A	0x00000100	/* bit 8  */
#define MESH_PCFG_ENCAP		0x00000200	/* bit 9  */
#define MESH_PCFG_FLOOD_REQ	0x00000400	/* bit 10 */
#define MESH_PCFG_ACCEPT_SHIM	0x00000800	/* bit 11: process 0xAA9A */
#define MESH_PCFG_NOSRC_NOTIFY	0x00001000	/* bit 12 */
#define MESH_PCFG_ALIEN		0x00002000	/* bit 13 */
#define MESH_PCFG_NOSRC_NOTIFY2	0x00004000	/* bit 14 */
#define MESH_PCFG_UNKNOWN_DST0	0x00008000	/* bit 15 */
#define MESH_PCFG_ACCEPT_PLAIN	0x00010000	/* bit 16: process plain   */
#define MESH_PCFG_CTRL_NOTIFY	0x00020000	/* bit 17: 0xAB9A feedback */

/* FDB entry flags (struct mesh_fdb_entry::flags).  Names follow the
 * observed effect in m_xmit/m_receive; several bits have no recovered
 * name and are used numerically with a comment. */
#define MESH_FDB_ROUTE_A	0x00000100	/* bit 8  */
#define MESH_FDB_ROUTE_B	0x00000200	/* bit 9  */
#define MESH_FDB_FORWARD	0x00000400	/* bit 10: forwarding enabled */
#define MESH_FDB_DROP5		0x00000800	/* bit 11: xmit reason 5 */
#define MESH_FDB_ENCAP		0x00001000	/* bit 12: encap on direct */
#define MESH_FDB_B13		0x00002000
#define MESH_FDB_B14		0x00004000
#define MESH_FDB_B15		0x00008000
#define MESH_FDB_B16		0x00010000
#define MESH_FDB_ENCAP_US	0x00020000	/* bit 17: "we encap for him" */
#define MESH_FDB_B18		0x00040000
#define MESH_FDB_B19		0x00080000
#define MESH_FDB_B20		0x00100000
#define MESH_FDB_B21		0x00200000
#define MESH_FDB_B22		0x00400000
#define MESH_FDB_ROOT		0x00800000	/* bit 23: root entry */
#define MESH_FDB_B24		0x01000000

/* --------------------------------------------------------------- structs */

/*
 * FDB entry, 0x50 bytes.  REA: m_fdb_add 0x100534, m_fdb_lookup 0x10049c,
 * m_fdb_delete 0x1004ec, replay check in m_receive 0x1026a8.
 * Layout: next(+0), pprev(+8), mac[6](+0x10), seq_last(+0x18),
 * seq_window(+0x20), seq_tx(+0x28), last_used(+0x30), win_time(+0x38),
 * flags(+0x40), age(+0x44), port(+0x48).
 */
struct mesh_fdb_entry {
	struct mesh_fdb_entry *next;
	struct mesh_fdb_entry **pprev;
	u8 mac[6];
	u16 pad0;
	u64 seq_last;
	u32 seq_window;
	u32 pad1;
	u64 seq_tx;
	u64 last_used;
	u64 win_time;
	u32 flags;
	u32 age;
	struct mesh_port *port;
};

/* FDB, 0x80c bytes: 256 buckets, "root" entry and entry count. */
struct mesh_fdb {
	struct mesh_fdb_entry *bucket[256];	/* +0x000 .. +0x7ff */
	struct mesh_fdb_entry *root;		/* +0x800 */
	u32 count;				/* +0x808 */
};

/*
 * Mesh port, 0x28 bytes.  REA: io_port_add 0x100b68, io_port_del 0x100d1c.
 * The vendor keeps this object in dev->rx_handler_data of the enslaved port
 * and never registers a real rx_handler on the port; the global
 * packet_hook rx handler (mesh_receive) finds ports through that pointer.
 */
struct mesh_port {
	struct net_device *dev;		/* +0x00 */
	struct mesh_priv *mesh;		/* +0x08 */
	u32 cfg;			/* +0x10 */
	u32 pad;			/* +0x14 */
	struct list_head node;		/* +0x18 */
};

/*
 * Mesh interface private area, 0x870 bytes on the vendor build.
 * REA: m_iface_add 0x101c08, m_iface_del 0x101cf8, io_port_add 0x100b68,
 * mesh_fdbage 0x101ab8, io_fdb_setcfg 0x100e30.
 */
struct mesh_priv {
	struct net_device *dev;		/* +0x000 */
	spinlock_t lock;		/* +0x008 */
	struct list_head iface_list;	/* +0x010, global mesh iface list */
	u32 cfg;			/* +0x020, io_setcfg */
	u32 port_flags;			/* +0x024, derived from ports  */
	struct list_head ports;		/* +0x028 */
	struct mesh_fdb fdb;		/* +0x038 */
	struct timer_list fdbage_timer;	/* +0x848 */
};

/* 12-byte record of the type-0x0e aged-FDB netlink notification. */
struct mesh_aged_rec {
	__u32 ifindex;
	u8 mac[6];
	__u16 pad;
} __packed;

/* ---------------------------------------------------------- prototypes */

/* mesh_main.c */
extern struct list_head mesh_ifaces;	/* global list of mesh instances */
int mesh_open(struct net_device *dev);
int mesh_close(struct net_device *dev);
void mesh_setup(struct net_device *dev);
int mesh_set_mac_address(struct net_device *dev, void *addr);
struct mesh_priv *m_iface_add(const char *name);
void m_iface_del(struct mesh_priv *priv);
void mesh_delport(struct mesh_port *port);
void m_iface_devunreg(struct mesh_port *port);
void mesh_update_port_flags(struct mesh_priv *priv);

/* mesh_fdb.c */
int m_fdb_init(struct mesh_fdb *fdb);
void m_fdb_cleanup(struct mesh_fdb *fdb);
struct mesh_fdb_entry *m_fdb_lookup(struct mesh_fdb *fdb, const void *mac);
void m_fdb_delete(struct mesh_fdb *fdb, struct mesh_fdb_entry *e);
struct mesh_fdb_entry *m_fdb_add(struct mesh_fdb *fdb, const void *mac,
				 const u32 *cfg, struct mesh_port *port);
/* UAPI bound: struct mesh_ioc.data is 512 bytes; the kernel copies 0x214
 * bytes from user and the userspace wrapper (nova/bin/mesh 0x155cc) copies
 * at most 0x200 payload bytes.  Any larger len cannot be represented. */
#define MESH_IOC_DATA_LEN	512

/* cfg[0] = flags, cfg[1] = age in clock_t units (vendor clock_t_to_jiffies) */
int m_fdb_delete_byport(struct mesh_fdb *fdb, struct mesh_port *port);
void m_fdb_age(struct mesh_fdb *fdb, struct mesh_priv *priv);
void mesh_fdbage(struct timer_list *t);

/* mesh_notify.c */
int m_notify_init(void);
void m_notify_cleanup(void);
void m_notify_xmit(struct mesh_priv *priv, u32 type, struct sk_buff *skb);
void m_notify_receive(struct mesh_port *port, u32 type, struct sk_buff *skb);
struct sk_buff *m_notify_aged_alloc(struct mesh_priv *priv);
int m_notify_aged_add(struct sk_buff *skb, struct mesh_fdb_entry *e);
void m_notify_aged_send(struct sk_buff *skb);

/* mesh_ioctl.c */
int mesh_dummy_ioctl(struct net_device *dev, struct ifreq *ifr,
		     void __user *data, int cmd);
int mesh_ioctl(struct net_device *dev, struct ifreq *ifr,
	       void __user *data, int cmd);
int io_port_del(struct mesh_priv *priv, struct net_device *dev,
		void *data, u32 len, u32 *out, u32 outlen);

/* mesh_dp.c */
int mesh_receive(struct sk_buff *skb);
void m_receive(struct mesh_port *port, struct sk_buff *skb, int from_mesh);
void m_xmit(struct mesh_priv *priv, struct sk_buff *skb, int notify);
struct sk_buff *m_encap_same(struct mesh_fdb_entry *e, struct sk_buff *skb);
struct sk_buff *m_encap_copy(struct mesh_fdb_entry *e, struct sk_buff *skb);
struct sk_buff *m_decap(struct sk_buff *skb);
void m_local(struct mesh_priv *priv, struct sk_buff *skb);
int mesh_preq_fix(struct sk_buff *skb);

#endif /* _MESH_H */
