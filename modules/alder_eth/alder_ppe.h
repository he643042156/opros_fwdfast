/* SPDX-License-Identifier: GPL-2.0 */
/*
 * alder_ppe.h - PPE register-window and scheduler-table definitions.
 *
 * Shared by WP4 (PPE core), WP5 (switch ops) and WP1's DT scheduler parser.
 * The 0xa56-byte scheduler object is exactly the vendor's kmem_cache object
 * filled by ssdk_bootup_shceduler_cfg_get() (Ghidra 0x1018d0, vendor typo
 * "shceduler" preserved) and consumed by ppe_init().
 */
#ifndef _ALDER_PPE_H
#define _ALDER_PPE_H

#include <linux/types.h>
#include <linux/io.h>

#include "alder_eth.h"

struct switch_mac;

/* ------------------------------------------------ scheduler resource record */

/*
 * One port_scheduler_resource child (vendor stride 0x12).
 *
 *	+0x00 u16 ucast_queue[2]	(first, last)
 *	+0x04 u16 mcast_queue[2]
 *	+0x08 u8  l0sp[2]
 *	+0x0a u8  l0cdrr[2]
 *	+0x0c u8  l0edrr[2]
 *	+0x0e u8  l1cdrr[2]
 *	+0x10 u8  l1edrr[2]
 *
 * Children are addressed by their "port_id" property; the special child
 * named "reserved" is stored in alder_sched_cfg.reserved at +0xa44.
 */
struct alder_sched_resource {
	u16	ucast_queue[2];
	u16	mcast_queue[2];
	u8	l0sp[2];
	u8	l0cdrr[2];
	u8	l0edrr[2];
	u8	l1cdrr[2];
	u8	l1edrr[2];
} __packed;
static_assert(sizeof(struct alder_sched_resource) == 0x12);

/*
 * L0 queue configuration record (vendor stride 7, 300 slots at +0x90).
 *
 * The bytes are opaque scheduler selectors.  Recovered writes:
 *	+0 queue count (loop form) or constant 1 (single-queue form)
 *	+1 port id
 *	+2 cfg[1] + (queue_index % ucast_max_pri)
 *	+3 cfg[2] + queue_index
 *	+4 cfg[3] + (queue_index % ucast_max_pri)
 *	+5 cfg[4] + queue_index
 *	+6 cfg[0] + (queue_index / ucast_max_pri)
 * The single-queue form uses the cfg[] bytes without the loop increments.
 */
struct alder_sched_l0_record {
	u8	queues;
	u8	port_id;
	u8	cfg1;
	u8	cfg2;
	u8	cfg3;
	u8	cfg4;
	u8	cfg0;
} __packed;
static_assert(sizeof(struct alder_sched_l0_record) == 7);

/*
 * L1 scheduler record (vendor stride 6, 64 slots at +0x8c4):
 *	+0 valid = 1
 *	+1 port id
 *	+2..+5 cfg[0..3] (+ loop index in the sp_loop_pri form)
 */
struct alder_sched_l1_record {
	u8	valid;
	u8	port_id;
	u8	cfg0;
	u8	cfg1;
	u8	cfg2;
	u8	cfg3;
} __packed;
static_assert(sizeof(struct alder_sched_l1_record) == 6);

/*
 * Full vendor scheduler object, 0xa56 bytes.  Layout recovered from the
 * parser's destination offsets:
 *	+0x000 8 x 0x12 port_scheduler_resource
 *	+0x090 300 x 7  L0 queue records
 *	+0x8c4 64 x 6   L1 scheduler records
 *	+0xa44 reserved child resource record
 */
struct alder_sched_cfg {
	struct alder_sched_resource	resource[8];	/* +0x000 */
	struct alder_sched_l0_record	l0[300];	/* +0x090 */
	struct alder_sched_l1_record	l1[64];		/* +0x8c4 */
	struct alder_sched_resource	reserved;	/* +0xa44 */
} __packed;
static_assert(sizeof(struct alder_sched_cfg) == 0xa56);
static_assert(offsetof(struct alder_sched_cfg, l0) == 0x090);
static_assert(offsetof(struct alder_sched_cfg, l1) == 0x8c4);
static_assert(offsetof(struct alder_sched_cfg, reserved) == 0xa44);

/* ------------------------------------------------------------ PPE registers */

/*
 * PPE accesses are 32-bit words at a byte offset into the ioremapped
 * ess-switch window g_ioregs.ppe_base (vendor DAT_0011abc8).  The vendor
 * accessors are ppe_read_regs(off, buf, bytes), ppe_write_regs(off, buf,
 * bytes) and ppe_read_reg64(off); WP4 implements them with the PPE window
 * and the required dsb() barriers.
 */
void ppe_read_regs(u32 offset, void *buf, size_t bytes);
void ppe_write_regs(u32 offset, const void *buf, size_t bytes);
u64 ppe_read_reg64(u32 offset);

/* --------------------------------------------------------------- entry points */

int ssdk_bootup_shceduler_cfg_get(struct alder_sched_cfg *cfg);

int ppe_init(void);
int ppe_ops_init(struct switch_mac *mac);
void ppe_ops_cleanup(struct switch_mac *mac);

#endif /* _ALDER_PPE_H */
