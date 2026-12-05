/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * ctl.h - RouterOS bridge2 private control ABI (port of vendor ctl.h).
 *
 * These are the ioctl command numbers and structures used by the RouterOS
 * control plane (bridge/switch daemons) through the legacy SIOCDEVPRIVATE
 * path.  The vendor kernel implemented them in net/bridge/br_ioctl.c; the
 * port services them from br_ioctl.c as well.
 *
 * NOTE: the vendor file is included from br_private.h *inside the kernel*,
 * so the userspace BIT() fallback and the <linux/types.h> include are kept
 * for the few userland helpers that also include this file.
 */
#ifndef ADDITIONAL_BRCTL_H
#define ADDITIONAL_BRCTL_H

#include <linux/types.h>

#ifndef __KERNEL__
#define BIT(x) (1 << (x))
#endif

/* Extra per-port flags, beyond the ones in <linux/if_bridge.h>.
 * The low bits (0..24) intentionally mirror the upstream numbering so that
 * the vendor daemon's flag word maps 1:1 onto p->flags.
 */
#define BR_MULTICAST_FAST_LEAVE	BIT(3)
#define BR_LEARNING		BIT(5)
#define BR_FLOOD		BIT(6)
#define BR_AUTO_MASK		(BR_FLOOD | BR_LEARNING)
#define BR_MCAST_FLOOD		BIT(11)
#define BR_BCAST_FLOOD		BIT(14)
#define BR_MLAG_PEER_LINK	BIT(29)
#define BR_MLAG_DUAL_LINK	BIT(30)
#define BR_TRUSTED_PORT		BIT(31)

#define BR_DEFAULT		(BR_LEARNING | BR_FLOOD | BR_MCAST_FLOOD | BR_BCAST_FLOOD)

#define BR_NOHORIZON 0
/*
 * RouterOS 7.26beta7 switch-group sentinel is a 16-bit 0xffff.
 *
 * Official userspace (/ros/nova/bin/bridge2, sha256 38870f2c...,
 * FUN_0002b5c4 @0x2b5c4) passes 0xffff for a port that is not
 * hardware-switched; official bridge2.ko (sha256 e492c37e...,
 * br_handle_frame_finish @0x105f40) loads p->switch_group with a
 * 16-bit ldrh and compares it against 0xffff (cmp #0xffff; cset ne).
 * The vendor GPL source's 32-bit -1u never matches 0xffff, which
 * misclassifies such a port as hardware-switched (S-1 exemption
 * wp12s11r4).
 */
#define BR_NOSWITCH 0xffff

#define BRFDB_LOCAL 0
#define BRFDB_STATIC 10
#define BRFDB_LEARNED 20
#define BRFDB_ALL 0xffff

/* VLAN ingress control word (p->vlan_ingress / br->vlan_ingress):
 *   bits 1:0 frame types admitted
 *   bit  2   ingress filtering
 *   bit  3   allow tag stacking
 */
#define BR_IN_FRAME_TYPES_OFF 0
#define BR_IN_FRAME_TYPES 0x3
#define BR_PORT_FRAME_ADMIT_ALL 0
#define BR_PORT_FRAME_ADMIT_TAGGED 1
#define BR_PORT_FRAME_ADMIT_UNTAGGED 2
#define BR_IN_FILTERING_OFF 2
#define BR_IN_FILTERING BIT(BR_IN_FILTERING_OFF)
#define BR_IN_TAG_STACKING_OFF 3
#define BR_IN_TAG_STACKING BIT(BR_IN_TAG_STACKING_OFF)

#define ABRCTL_FDB_INSERT 100
#define ABRCTL_FDB_DELETE 101
#define ABRCTL_SET_STP_STATE 102 /* port in arg0, mstid in arg1, state in arg2 */
#define ABRCTL_SET_PORTHORIZON 103 /* port in arg0, horizon in arg1 */
#define ABRCTL_SET_SWITCH_GROUP 104 /* port in arg0, switch_group in arg1 */
#define ABRCTL_GET_MDB 105
#define ABRCTL_GET_MC_ROUTER 106
#define ABRCTL_FDB_FLUSH 107 /* port in arg0, vid in arg1, dynamic/static in arg1 */
#define ABRCTL_ADD_VLAN 108 /* port in arg1, vid in arg2, flags in arg3 */
#define ABRCTL_DEL_VLAN 109 /* port in arg1, vid in arg2 */
#define ABRCTL_SET_INSTANCE 110 /* abrctl_vlan_range */
#define ABRCTL_DEL_INSTANCE 111 /* mstid in arg1 */
#define ABRCTL_SET_VLAN_OPTS 112 /* port in arg1, frameType in arg2, ingFilter in arg3 */
#define ABRCTL_SET_PORT_OPTS 113 /* port in arg1, flags in arg2 */
#define ABRCTL_SET_INFO_OPT 114 /* port in arg1, bridge_info_opt in arg2 */
#define ABRCTL_SET_MC_ROUTER 115
#define ABRCTL_SET_MC_OPTS 116
#define ABRCTL_GET_FAST_FORWARD 117
#define ABRCTL_GET_MC_QUERIER 118

struct abrctl_fdb_insert {
	unsigned char addr[6];
	unsigned type;
	unsigned portidx;
};

/* Layout must stay compatible with the vendor struct __fdb_entry-based
 * buffer returned by BRCTL_GET_FDB_ENTRIES; the fields intentionally
 * mirror the vendor's abrctl_fdb_entry.
 */
struct abrctl_fdb_entry {
	__u8 mac_addr[6];
	__u8 port_no;
	__u8 is_local;
	__u32 ageing_timer_value;
	__u8 port_hi;
	__u8 is_static;
	__u16 vlan_id;
};

struct abrctl_mdb_entry {
	__u32 ifindex;
#define MDB_TEMPORARY 0
#define MDB_PERMANENT 1
	__u16 vid;
	struct {
		union {
			__be32 ip4;
			struct in6_addr ip6;
		} u;
		__be16 proto;
	} addr;
};

struct abrctl_vlan_range {
	unsigned	arg;
	unsigned	range_count;
	const unsigned	*vlan_ranges;
};

struct bridge_vlan_range {
	unsigned	range_count;
	__u16		*vlan_ranges;
};

struct bridge_info_opt {
	unsigned circuit_id_size;
	unsigned circuit_id;
	unsigned remote_id_size;
	unsigned remote_id;
};

struct abrctl_mc_opts {
	unsigned last_member_count;
	unsigned startup_query_count;
	unsigned last_member_interval;
	unsigned membership_interval;
	unsigned querier_interval;
	unsigned query_interval;
	unsigned query_response_interval;
	unsigned startup_query_interval;
	unsigned char querier;
	unsigned char igmp_version;
	unsigned char mld_version;
};

struct abrctl_mc_querier {
	struct {
		union {
			__be32 ip4;
			struct in6_addr ip6;
		} u;
	} addr;
	unsigned portidx;
};

#endif /* ADDITIONAL_BRCTL_H */
