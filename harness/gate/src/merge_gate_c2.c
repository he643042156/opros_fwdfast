// SPDX-License-Identifier: GPL-2.0
/*
 * merge_gate_c2.c - C2 port rate-limit 10-check matrix, ported from
 * en7581_fp_work_c2/gate/wp12c2_gate.c onto the merged build.
 */
#include "merge_gate_common.h"

extern u32 mg_rd(u32 off);
extern struct switch_port *mg_port_by_id(u32 id);
int mg_c2_gate(void);

extern unsigned long mg_kprobe_addr(const char *name);

static int c2_siocdevprivate(struct net_device *dev, struct ifreq *ifr,
			     void __user *data, int cmd)
{
	unsigned long addr = mg_kprobe_addr("switch_port_ioctl");
	int (*fn)(struct net_device *, struct ifreq *, int);

	(void)data;
	if (!addr)
		return -ENOENT;
	fn = (void *)addr;
	return fn(dev, ifr, cmd);
}

static const struct net_device_ops c2_ndo = {
	.ndo_siocdevprivate	= c2_siocdevprivate,
};

/* Expected ERLCR for a kbps word, computed exactly as
 * mt753x_tc_setup_qdisc_tbf() and en7581_gsw_bw_program() do.
 */
static u32 expect_erlcr(u32 kbps)
{
	u64 rate_bps = (u64)kbps * 1000;
	u32 rate, tick, val;

	if (!kbps)
		return 0;
	rate = (u32)(div_u64(rate_bps, 1000) << 3);
	tick = rate > 10000 ? 2 : 7;
	val = FIELD_PREP(0xffff0000u, (rate >> 5)) |
	      FIELD_PREP(0x00008000u, !!rate) |
	      FIELD_PREP(0x00000f00u, tick) |
	      0x00000080u |
	      FIELD_PREP(0x0000007fu, 0xf);
	return val;
}

/* Drive 0x89F2 (tx) / 0x89F3 (rx) on a port netdev the way net does. */
static int drive_ioctl(struct net_device *ndev, int cmd, u32 sub, u32 arg)
{
	struct ifreq ifr;
	u64 desc = (u64)sub | ((u64)arg << 32);

	if (!upage)
		return -ENOMEM;
	/* The frozen ioctl path copy_from_user()s the descriptor, so it must
	 * live in a real user mapping (a kernel stack address is rejected by
	 * access_ok() and comes back as -EINVAL). */
	if (copy_to_user((void __user *)upage, &desc, sizeof(desc)))
		return -EFAULT;
	memset(&ifr, 0, sizeof(ifr));
	ifr.ifr_data = (void __user *)upage;
	/* The frozen port ndo is switch_port_ioctl (unexported); the port
	 * netdev carries it in ndo_do_ioctl / ndo_siocdevprivate. */
	if (ndev->netdev_ops->ndo_siocdevprivate)
		return ndev->netdev_ops->ndo_siocdevprivate(ndev, &ifr,
							   ifr.ifr_data, cmd);
	return -ENODEV;
}

static void run_case(struct net_device *ndev, int port, u32 kbps)
{
	u32 got, exp;
	int r1, r2;

	r1 = drive_ioctl(ndev, 0x89f2, kbps, 0);
	r2 = drive_ioctl(ndev, 0x89f3, 0, 0);
	got = mg_rd(G_ERLCR(port));
	exp = expect_erlcr(kbps);
	CHECK(m5, r1 == 0 && r2 == 0 && got == exp,
	      "C2 CASE port=%d tx_kbps=%u ret=%d/%d ERLCR=0x%08x exp=0x%08x",
	      port, kbps, r1, r2, got, exp);
}

int mg_c2_gate(void)
{
	struct switch_type *type = wmac->type;
	struct switch_port *p2, *p5, *p6;
	struct switch_port fake;
	u32 gerlcr, before;
	int ret;

	if (!type->set_bandwidth) {
		CHECK(m5, 0, "C2 set_bandwidth slot NULL");
		return -EINVAL;
	}
	CHECK(m5, 1, "C2 set_bandwidth=%ps", type->set_bandwidth);

	p2 = mg_port_by_id(2);
	p5 = mg_port_by_id(5);
	p6 = mg_port_by_id(6);
	if (!p2 || !p2->dev) {
		CHECK(m5, 0, "C2 no port2 netdev");
		return -EINVAL;
	}
	if (p2->dev->netdev_ops != &c2_ndo)
		pr_info(TAG ": C2 port2 ndo is not the gate table (driver n/a)\n");

	run_case(p2->dev, 2, 1000);
	run_case(p2->dev, 2, 10000);
	run_case(p2->dev, 2, 100000);
	run_case(p2->dev, 2, 0);
	run_case(p2->dev, 2, 500000);

	gerlcr = mg_rd(G_GERLCR);
	CHECK(m5, (gerlcr & 0xff) == 0x18, "C2 GERLCR=0x%08x expect low8=0x18",
	      gerlcr);

	/* Guard: port 7 -> ERLCR_P(7)=0x1740 outside 0x1000-0x16ff. */
	memset(&fake, 0, sizeof(fake));
	fake.id = 7;
	fake.mac = wmac;
	before = mg_rd(0x1740);
	ret = en7581_gsw_set_bandwidth(&fake, 1000, 0);
	CHECK(m5, ret == -ERANGE && mg_rd(0x1740) == before,
	      "C2 GUARD port7 ret=%d (expect -ERANGE) ERLCR0x1740 untouched",
	      ret);

	/* Edge: port 5 is the last in-block port. */
	if (p5 && p5->dev) {
		run_case(p5->dev, 5, 1000);
		CHECK(m5, mg_rd(G_ERLCR(5)) == expect_erlcr(1000),
		      "C2 EDGE port5 ERLCR0x1540=0x%08x", mg_rd(G_ERLCR(5)));
	} else {
		CHECK(m5, 0, "C2 EDGE port5 netdev missing");
	}

	/* CPU port 6 must be refused structurally. */
	memset(&fake, 0, sizeof(fake));
	fake.id = 6;
	fake.mac = wmac;
	before = mg_rd(G_ERLCR(6));
	ret = en7581_gsw_set_bandwidth(&fake, 1000, 0);
	CHECK(m5, ret == -EOPNOTSUPP && mg_rd(G_ERLCR(6)) == before,
	      "C2 CPU port6 ret=%d (expect -EOPNOTSUPP) ERLCR0x1640 untouched",
	      ret);

	pr_info(TAG ": C2 RESULT pass=%d fail=%d\n", m5_pass, m5_fail);
	return m5_fail ? -EINVAL : 0;
}
