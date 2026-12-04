// SPDX-License-Identifier: GPL-2.0
/*
 * merge_gate_p4.c - wp12p4 write-guard gate (QEMU only).
 *
 * Drives the REAL 0x89F8/0x89F9 register ioctl path (switch_ioctl, the
 * same entry official net uses) against the RAM-backed 0x8000 GSW window.
 *
 * Frozen-core semantics the gate must respect (switch/switch_port.c):
 *   - 0x89F9 calls type->write() per pair and IGNORES its return value, so
 *     a refused write still returns 0 to userland.  The judge is therefore
 *     "did the value reach the window" plus the guard log line (checked
 *     from userland by /ros/wp12p4_probe).
 *   - 0x89F8 with count 0 returns type->read() through desc[0], so a
 *     refused read comes back as 0xFFFFFFEA (-EINVAL) in the descriptor.
 *
 * Proves:
 *   P1  block_aclq_win: writes of 0x3080/0x3088/0x3090/0x309c never reach
 *       the window and a read of 0x3080 returns -EINVAL; 0x30a0 outside
 *       the window still writes.
 *   P2  block_qos_win: writes of 0x4030/0x4054/0x406c/0x4074 never reach
 *       the window, while reads of the same four return the window
 *       pattern -- and the C3 MIB ethtool path still reads the port MIB
 *       page (tx-64 of port 2) with the guard on.
 *   P3  0x2020-0x2030 is NOT guarded: all five STAG words accept a write.
 */
#include "merge_gate_common.h"

int mg_p4_gate(void);

extern u32 mg_rd(u32 off);
extern struct switch_port *mg_port_by_id(u32 id);

#define P4_DESC_ERR	0xffffffeau	/* (u32)-EINVAL as desc[0] */

static int p4_stage(u32 cmd, u32 arg)
{
	u32 d[2] = { cmd, arg };

	if (!upage)
		return -ENOMEM;
	return copy_to_user((void __user *)upage, d, sizeof(d)) ? -EFAULT : 0;
}

/* 0x89F9 register write batch (return value is the ioctl's, not write()'s) */
static int p4_reg_write(u32 reg, u32 val)
{
	u32 pairs[2];
	struct ifreq ifr;

	if (p4_stage(1, 0))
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
static int p4_reg_read(u32 reg, u32 *out)
{
	struct ifreq ifr;
	u32 d[2];

	if (p4_stage(reg, 0))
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

static u32 p4_pattern(u32 off)
{
	return 0x5a000000u | (off & 0xffffu);
}

/* Write that must be refused: the window word must not change. */
static void p4_wrefused(const char *tag, u32 off)
{
	u32 before = mg_rd(off);
	int ret = p4_reg_write(off, 0xdeadbeef);

	CHECK(m1, mg_rd(off) == before,
	      "P4 %s write 0x%x BLOCKED (window kept 0x%08x, ioctl ret=%d)",
	      tag, off, before, ret);
}

/* Write that must be allowed: the window word must take the new value. */
static void p4_waccepted(const char *tag, u32 off, u32 val)
{
	int ret = p4_reg_write(off, val);

	CHECK(m1, ret == 0 && mg_rd(off) == val,
	      "P4 %s write 0x%x ACCEPTED ret=%d val=0x%08x", tag, off, ret,
	      mg_rd(off));
}

int mg_p4_gate(void)
{
	static const u32 aclq[] = { 0x3080, 0x3088, 0x3090, 0x309c };
	static const u32 qos[] = { 0x4030, 0x4054, 0x406c, 0x4074 };
	static const u32 stag[] = { 0x2020, 0x2024, 0x2028, 0x202c, 0x2030 };
	unsigned int i;
	u32 v;

	/* ---- P1: S17 ACL/queue window, both directions ---- */
	for (i = 0; i < ARRAY_SIZE(aclq); i++)
		p4_wrefused("P1 aclq", aclq[i]);

	v = 0;
	CHECK(m1, p4_reg_read(0x3080, &v) == 0 && v == P4_DESC_ERR,
	      "P4 P1 aclq read 0x3080 refused (desc=0x%08x, want 0x%08x)", v,
	      P4_DESC_ERR);
	/* 0x30a0 lies outside the window and must still write. */
	p4_waccepted("P1 aclq-boundary", 0x30a0, 0xa5a50000u | 0x00a0);

	/* ---- P2: QoS write-only ranges ---- */
	for (i = 0; i < ARRAY_SIZE(qos); i++)
		p4_wrefused("P2 qos", qos[i]);

	for (i = 0; i < ARRAY_SIZE(qos); i++) {
		u32 off = qos[i];

		v = 0;
		CHECK(m1, p4_reg_read(off, &v) == 0 && v == p4_pattern(off),
		      "P4 P2 qos read 0x%x ACCEPTED val=0x%08x (C3 MIB)", off,
		      v);
	}

	/*
	 * The C3 MIB reads the same page through gsw_mib_read(); prove the
	 * production ethtool op still sees the counters with the guard on.
	 * Port 2's "tx 64" is MT7530_PORT_MIB_TX_PKT_SZ_64 (0x30) inside
	 * its 0x4200 page.
	 */
	{
		struct switch_port *p2 = mg_port_by_id(2);
		const struct ethtool_ops *eops;
		u64 stats[NSTAT];
		u32 want = p4_pattern(0x4230);

		if (p2 && p2->dev && p2->dev->ethtool_ops) {
			eops = p2->dev->ethtool_ops;
			memset(stats, 0, sizeof(stats));
			eops->get_ethtool_stats(p2->dev, NULL, stats);
			CHECK(m1, stats[2 + 21] == want,
			      "P4 P2 C3 MIB port2 tx64 (0x4230) = 0x%llx want 0x%x",
			      (unsigned long long)stats[2 + 21], want);
		} else {
			CHECK(m1, 0, "P4 P2 port2/ethtool missing");
		}
	}
	/* The guard is port-0 only: port 2's MIB page stays writable. */
	p4_waccepted("P2 mib-port2-boundary", 0x4230, p4_pattern(0x4230));

	/* ---- P3: 0x2020-0x2030 must stay writable ---- */
	for (i = 0; i < ARRAY_SIZE(stag); i++)
		p4_waccepted("P3 per-port ARL (deliberately unguarded)", stag[i],
			     0xc0de0000u | (stag[i] & 0xffffu));

	pr_info(TAG ": P4 RESULT pass=%d fail=%d\n", m1_pass, m1_fail);
	return m1_fail ? -EINVAL : 0;
}
