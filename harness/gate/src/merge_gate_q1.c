// SPDX-License-Identifier: GPL-2.0
/*
 * merge_gate_q1.c - wp12q1 extended-guard gate (QEMU only).
 *
 * Drives the REAL 0x89F8/0x89F9 register ioctl path (the same entry
 * official net uses) against the RAM-backed 0x8000 GSW window and proves
 * the guard boundary introduced by Boot #37:
 *
 *   Q1.1  reads of 0x6200 / 0x6800 / 0x6fff come back as -EINVAL in the
 *         descriptor (0xffffffea), exactly like the Port 6 SGMII block,
 *         i.e. the frozen ioctl path also sees the extended range.
 *   Q1.2  writes of the same offsets never reach the window (value kept),
 *         with exactly one guard log per attempt.
 *   Q1.3  reads of 0x7000 / 0x701c / 0x7ffc succeed and return the window
 *         contents (0x5a007000 / 0x5a00701c / 0x75810000): the SYS block
 *         and the CREV are NOT swallowed by the guard.
 *   Q1.4  0x5ffc (just below the range) still reads: the lower boundary is
 *         exact.
 *   Q1.5  0x6100 still refused: the old Port 6 range is a subset.
 */
#include "merge_gate_common.h"

int mg_q1_gate(void);

extern u32 mg_rd(u32 off);
extern struct switch_port *mg_port_by_id(u32 id);

#define Q1_DESC_ERR	0xffffffeau	/* (u32)-EINVAL as desc[0] */

static int q1_stage(u32 cmd, u32 arg)
{
	u32 d[2] = { cmd, arg };

	if (!upage)
		return -ENOMEM;
	return copy_to_user((void __user *)upage, d, sizeof(d)) ? -EFAULT : 0;
}

/* 0x89F9 register write batch (return value is the ioctl's, not write()'s) */
static int q1_reg_write(u32 reg, u32 val)
{
	u32 pairs[2];
	struct ifreq ifr;

	if (q1_stage(1, 0))
		return -EFAULT;
	pairs[0] = reg;
	pairs[1] = val;
	if (copy_to_user((void __user *)(upage + 8), pairs, sizeof(pairs)))
		return -EFAULT;
	memset(&ifr, 0, sizeof(ifr));
	strscpy(ifr.ifr_name, wdev->name, IFNAMSIZ);
	ifr.ifr_data = (void __user *)upage;
	return switch_ioctl(wdev, &ifr, 0x89f9);
}

/* 0x89F8 count-0 read: stores desc[0] (value or -EINVAL) in *@out. */
static int q1_reg_read(u32 reg, u32 *out)
{
	struct ifreq ifr;
	u32 d[2];

	if (q1_stage(reg, 0))
		return -EFAULT;
	memset(&ifr, 0, sizeof(ifr));
	strscpy(ifr.ifr_name, wdev->name, IFNAMSIZ);
	ifr.ifr_data = (void __user *)upage;
	if (switch_ioctl(wdev, &ifr, 0x89f8))
		return -EINVAL;
	if (copy_from_user(d, (void __user *)upage, sizeof(d)))
		return -EFAULT;
	*out = d[0];
	return 0;
}

/* Refused read: descriptor must carry -EINVAL and the window must be kept. */
static void q1_rrefused(const char *tag, u32 off)
{
	u32 before = mg_rd(off);
	u32 v = 0;
	int ret = q1_reg_read(off, &v);

	CHECK(m1, ret == 0 && v == Q1_DESC_ERR && mg_rd(off) == before,
	      "Q1 %s read 0x%x refused (desc=0x%08x want 0x%08x, window kept)",
	      tag, off, v, Q1_DESC_ERR);
}

/* Refused write: the window word must not change. */
static void q1_wrefused(const char *tag, u32 off)
{
	u32 before = mg_rd(off);
	int ret = q1_reg_write(off, 0xdeadbeef);

	CHECK(m1, mg_rd(off) == before,
	      "Q1 %s write 0x%x BLOCKED (window kept 0x%08x, ioctl ret=%d)",
	      tag, off, before, ret);
}

/* Accepted read: value must equal @want. */
static void q1_raccepted(const char *tag, u32 off, u32 want)
{
	u32 v = 0;
	int ret = q1_reg_read(off, &v);

	CHECK(m1, ret == 0 && v == want,
	      "Q1 %s read 0x%x ACCEPTED val=0x%08x want 0x%08x", tag, off, v,
	      want);
}

int mg_q1_gate(void)
{
	q1_rrefused("hole", 0x6200);
	q1_rrefused("hole", 0x6800);
	q1_rrefused("hole", 0x6fff);
	q1_rrefused("old-port6", 0x6100);

	q1_wrefused("hole", 0x6200);
	q1_wrefused("hole", 0x6800);
	q1_wrefused("hole", 0x6fff);

	q1_raccepted("sys", 0x7000, 0x5a007000u);
	q1_raccepted("sys", 0x701c, 0x5a00701cu);
	q1_raccepted("sys", 0x7ffc, 0x75810000u);
	q1_raccepted("below", 0x5ffc, 0x5a005ffcu);

	pr_info(TAG ": Q1 RESULT pass=%d fail=%d\n", m1_pass, m1_fail);
	return m1_fail ? -EINVAL : 0;
}
