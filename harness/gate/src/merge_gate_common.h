/* SPDX-License-Identifier: GPL-2.0 */
#ifndef _MERGE_GATE_COMMON_H
#define _MERGE_GATE_COMMON_H
#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/kthread.h>
#include <linux/delay.h>
#include <linux/netdevice.h>
#include <linux/if.h>
#include <linux/if_bridge.h>
#include <linux/rtnetlink.h>
#include <linux/slab.h>
#include <linux/vmalloc.h>
#include <linux/mm.h>
#include <linux/mman.h>
#include <linux/uaccess.h>
#include <linux/etherdevice.h>
#include <linux/platform_device.h>
#include <linux/debugfs.h>
#include <linux/bitfield.h>
#include <net/switchdev.h>
#include "switch.h"
#include "en7581_fp.h"
#include "en7581_gsw.h"
#include "en7581_gsw_regs.h"

#define TAG "wp12merge_gate"
#define WIN_BYTES 0x8000UL
#define NSTAT 126
#define IFF_PORT_MARK 0x80000000U

#define ATA1_OFF	0x74
#define ATA2_OFF	0x78
#define ATWD_OFF	0x7c
#define ATC_OFF		0x80
#define TSRA1_OFF	0x84
#define TSRA2_OFF	0x88
#define ATRD_OFF	0x8c
#define MFC_OFF		0x10
#define ATC_BUSY_BIT	BIT(15)
#define ATC_INVALID_BIT	BIT(12)
#define ENT_STATUS_SHIFT 2
#define PORT_MAP_SHIFT	4
#define AGE_TIMER_SHIFT	24
#define MFC_UNM_SHIFT	16
#define G_ERLCR(p)	(0x1040 + (p) * 0x100)
#define G_GERLCR	0x10e0
#define C1_ARGS(en, ing, sel) \
	(((en) & 1u) | (((ing) & 1u) << 1) | (((sel) & 0xffu) << 8))

struct mg_mdb_entry {
	void		*next;
	void		**pprev;
	u64		key_lo;
	u64		key_hi;
	u32		vid_type;
	u32		pad_24;
	unsigned long	ports[2];
};
static_assert(offsetof(struct mg_mdb_entry, vid_type) == 0x20);
static_assert(sizeof(struct mg_mdb_entry) == 0x38);

struct mg_mdb_view {
	void		*mac;
	u8		pad_08[0x58];
	u32		pending_ipv4;
	u32		pending_ipv6;
	u32		active_ipv4;
	u32		active_ipv6;
	u32		mc_disabled;
	u32		pad_74;
	unsigned long	port_bitmap[2];
};
static_assert(offsetof(struct mg_mdb_view, active_ipv4) == 0x68);
static_assert(offsetof(struct mg_mdb_view, port_bitmap) == 0x78);

extern struct en7581_fp *en7581_fp;
extern void en7581_gsw_qemu_set_fp(struct en7581_fp *fp);

extern struct net_device *wdev, *wnot;
extern struct switch_mac *wmac;
extern struct switch_type ltype;
extern struct en7581_fp *gfp;
extern struct platform_device *gpdev;
extern u8 *fake_buf;
extern unsigned long upage;
extern const struct net_device_ops mg_master_ndo;
extern const struct net_device_ops mg_port_ndo;
extern struct task_struct *atu_thread;
extern bool atu_stop;
extern spinlock_t model_lock;
extern int mg_pass, mg_fail;
extern int m1_pass, m1_fail, m3_pass, m3_fail, m4_pass, m4_fail,
	   m5_pass, m5_fail, m6_pass, m6_fail, m7_pass, m7_fail;

#define CHECK(cnt, cond, fmt, ...)					\
	do {								\
		if (cond) {						\
			cnt##_pass++;					\
			pr_info(TAG ": PASS " fmt "\n", ##__VA_ARGS__);	\
		} else {						\
			cnt##_fail++;					\
			pr_err(TAG ": FAIL " fmt "\n", ##__VA_ARGS__);	\
		}							\
	} while (0)

#endif
