/* SPDX-License-Identifier: GPL-2.0 */
/*
 * bridge_multicast_br_fields.h - multicast region of struct net_bridge.
 *
 * Included from bridge2.h in the middle of struct net_bridge so the
 * multicast snooping state (vendor br+0x218..+0x3d8) stays in one block.
 * Offsets marked "vendor" are decoded from the pseudocode; the rest
 * follows the upstream 5.6 field set.
 */
#ifndef _BRIDGE2_MCAST_BR_FIELDS_H
#define _BRIDGE2_MCAST_BR_FIELDS_H

	/* ---- multicast snooping state, vendor br+0x218..+0x3d8 ---- */

	u32				multicast_last_member_count;
	u32				multicast_startup_query_count;
	u8				igmp_version;		/* vendor +0x224 */
	u8				multicast_router;	/* vendor +0x225 */
	u8				mld_version;		/* vendor +0x226 */

	unsigned long			multicast_last_member_interval;
	unsigned long			multicast_membership_interval;
	unsigned long			multicast_querier_interval;
	unsigned long			multicast_query_interval;
	unsigned long			multicast_query_response_interval;
	unsigned long			multicast_startup_query_interval;

	/* Querier state.  vendor +0x300: nonzero while a querier is elected
	 * (gates the local delivery when multicast_router == 1). */
	struct bridge_mcast_querier	ip4_querier;
	struct bridge_mcast_querier	ip6_querier;
	void				*mc_querier_active;	/* vendor +0x300 */

	/* Router-port tracking: vendor +0x328 ip4 router list head,
	 * vendor +0x348 ip4 router expiry, vendor +0x3b0 ip6 list,
	 * vendor +0x3d0 ip6 expiry. */
	struct list_head		ip4_router_list;	/* vendor +0x328 */
	unsigned long			ip4_router_expiry;	/* vendor +0x348 */
	struct list_head		ip6_router_list;	/* vendor +0x3b0 */
	unsigned long			ip6_router_expiry;	/* vendor +0x3d0 */

	/* MDB hash (br_mdb_hash_init/fini, vendor layout refined) */
	struct rhashtable		mdb_hash;

#endif /* _BRIDGE2_MCAST_BR_FIELDS_H */
