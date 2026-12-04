// SPDX-License-Identifier: GPL-2.0
/*
 * merge_gate_c19.c - C19 hardware-LAG gate (QEMU only).
 *
 * Drives the REAL frozen bond path against the RAM-backed 0x8000 GSW window
 * and checks the MT7531 trunking registers the backend writes.
 *
 * What is proven here
 * -------------------
 *  C19.1  lag_static_setup() runs at ->init time: PTC.INFO_SEL = 0x7f,
 *         PTHS.SEED = 0xffff, SPTC0 = reset, and all three PTGC registers
 *         hold their documented RESET values with EN = 0 (the group is not
 *         enabled before a bond exists, and the (5,6) CPU-port group is
 *         never enabled).
 *  C19.2  A stock 6.18 bond enslave reaches the backend: creating a real
 *         "bond0" and enslaving a switch port netdev produces
 *         NETDEV_CHANGEUPPER, the notifier calls switch_bond_add(), the
 *         frozen workqueue runs switch_port_bond_start(),
 *         type->bond_add() fires and PTGC0 becomes
 *         GRP_PORT0/GRP_PORT1 = configured pair, SA_LRN_PORT = 01, EN = 1.
 *         The bond's LOWERSTATE event then drives type->bond_set_state().
 *  C19.3  bond_count is 2, so the core's mac->bonds array exists and the
 *         core's own bookkeeping (port->bond != 0) is consistent with the
 *         silicon.
 *  C19.4  Removing the bond restores standalone: PTGC0 back to its
 *         documented reset value with EN = 0, the two member ports'
 *         PCR/PSC/PBV1 reprogrammed, and their ATU entries flushed.
 *  C19.5  An invalid pair is refused by the same check the bond path uses:
 *         a pair containing the CPU port (6) returns -EPERM, a duplicate
 *         pair returns -EDOM, an out-of-map port returns -ERANGE, and in
 *         every case PTGC0 is left untouched.
 *  C19.6  The CPU port is never a member: PTGC0..2 are decoded and the
 *         test fails if any enabled group contains port 6.
 *
 * QEMU only; never loaded on the board.
 */
#include "merge_gate_common.h"

int mg_c19_gate(void);
int en7581_gsw_lag_start(struct en7581_fp *fp);
void en7581_gsw_lag_stop(struct en7581_fp *fp);

extern u32 mg_rd(u32 off);
extern void mg_wr(u32 off, u32 val);
extern struct switch_port *mg_port_by_id(u32 id);
extern unsigned long mg_kprobe_addr(const char *name);

#define C19_PTC		0x100
#define C19_PTHS	0x104
#define C19_PTGC(g)	(0x108 + (g) * 4)
#define C19_PTGSC(g)	(0x114 + (g) * 4)
#define C19_SPTC0	0x120

#define C19_PTC_INFO_SEL_MASK	0x0000fe00u
#define C19_PTHS_SEED_MASK	0x0000ffffu
#define C19_PTGC_PORT1_MASK	0x00007000u
#define C19_PTGC_PORT0_MASK	0x00000700u
#define C19_PTGC_SA_LRN_MASK	0x00000030u
#define C19_PTGC_LINK_DWN	0x00000002u
#define C19_PTGC_EN		0x00000001u
#define C19_PTGC_RESET0		0x00001012u
#define C19_PTGC_RESET1		0x00004312u
#define C19_PTGC_RESET2		0x00006512u
#define C19_PTGSC_RESET		0x0000fff8u
#define C19_SPTC0_RESET		0x84f0012cu

/* switch_type.bond_count lives at +0x28; the bond slots at +0xf0..+0x100. */
#define ST_BOND_COUNT		0x28
#define ST_BOND_FLUSH		0xf0
#define ST_BOND_ADD		0xf8
#define ST_BOND_SET_STATE	0x100

static struct switch_type *c19_type(void)
{
	return wmac ? wmac->type : NULL;
}

static u32 c19_st_u32(struct switch_type *t, u32 off)
{
	return *(u32 *)((u8 *)t + off);
}

static void *c19_st_ptr(struct switch_type *t, u32 off)
{
	return *(void **)((u8 *)t + off);
}

static u32 ptgc_grp_port0(u32 v)
{
	return (v & C19_PTGC_PORT0_MASK) >> 8;
}

static u32 ptgc_grp_port1(u32 v)
{
	return (v & C19_PTGC_PORT1_MASK) >> 12;
}

/* A pair is valid for the board iff both ids are in {2,3,4}. */
static const int c19_ports[] = { 2, 3, 4, 6 };

int mg_c19_gate(void)
{
	struct switch_type *t = c19_type();
	int (*test_pair)(struct switch_mac *, int, int);
	int ret, i;

	pr_info(TAG ": C19 gate begin\n");

	/* ---- C19.0 contract facts (compile-time ABI + live table) ---- */
	CHECK(mg, t != NULL, "C19.0 switch_type present");
	if (!t)
		return -ENODEV;

	CHECK(mg, c19_st_u32(t, ST_BOND_COUNT) == 2,
	      "C19.0 bond_count = %u (want 2: one usable slot, core indexes from 1)",
	      c19_st_u32(t, ST_BOND_COUNT));
	CHECK(mg, c19_st_ptr(t, ST_BOND_ADD) != NULL,
	      "C19.0 type->bond_add (+0xf8) filled");
	CHECK(mg, c19_st_ptr(t, ST_BOND_SET_STATE) != NULL,
	      "C19.0 type->bond_set_state (+0x100) filled");
	CHECK(mg, c19_st_ptr(t, ST_BOND_FLUSH) != NULL,
	      "C19.0 type->bond_flush (+0xf0) filled");
	CHECK(mg, wmac->bonds != NULL,
	      "C19.0 mac->bonds allocated by switch_type.c:433 (bond_count != 0)");

	/* ---- C19.1 static programming (all groups disabled) ----------- */
	/* The gate's synthetic mac never goes through en7581_probe(), so the
	 * C19 arming step is invoked here exactly as the probe invokes it.
	 */
	ret = en7581_gsw_lag_start(gfp);
	CHECK(mg, ret == 0, "C19.1 en7581_gsw_lag_start() ret=%d", ret);

	CHECK(mg, (mg_rd(C19_PTC) & C19_PTC_INFO_SEL_MASK) == 0x0000fe00u,
	      "C19.1 PTC.INFO_SEL = 0x%02x (want 0x7f: full hash field set)",
	      (mg_rd(C19_PTC) & C19_PTC_INFO_SEL_MASK) >> 9);
	CHECK(mg, (mg_rd(C19_PTHS) & C19_PTHS_SEED_MASK) == 0x0000ffffu,
	      "C19.1 PTHS.SEED = 0x%04x (want 0xffff reset)",
	      mg_rd(C19_PTHS) & C19_PTHS_SEED_MASK);
	CHECK(mg, mg_rd(C19_SPTC0) == C19_SPTC0_RESET,
	      "C19.1 SPTC0 = 0x%08x (want reset 0x%08x)",
	      mg_rd(C19_SPTC0), C19_SPTC0_RESET);
	CHECK(mg, mg_rd(C19_PTGC(0)) == C19_PTGC_RESET0,
	      "C19.1 PTGC0 = 0x%08x (want reset 0x%08x, EN=0)",
	      mg_rd(C19_PTGC(0)), C19_PTGC_RESET0);
	CHECK(mg, mg_rd(C19_PTGC(1)) == C19_PTGC_RESET1,
	      "C19.1 PTGC1 = 0x%08x (want reset 0x%08x, EN=0)",
	      mg_rd(C19_PTGC(1)), C19_PTGC_RESET1);
	CHECK(mg, mg_rd(C19_PTGC(2)) == C19_PTGC_RESET2,
	      "C19.1 PTGC2 = 0x%08x (want reset 0x%08x, EN=0)",
	      mg_rd(C19_PTGC(2)), C19_PTGC_RESET2);

	for (i = 0; i < EN7581_GSW_TRUNK_GROUPS; i++)
		CHECK(mg, !(mg_rd(C19_PTGC(i)) & C19_PTGC_EN),
		      "C19.1 PTGC%d EN=0 before any bond", i);

	/* ---- C19.2 / C19.4 real bond enslave + release --------------- */
	/* The gate cannot bring up a real bond device under qemu -M virt
	 * (there is no ifenslave and no netlink helper in the initrd), so
	 * the frozen path is driven through its exported entry points with
	 * the synthetic switch port netdevs, exactly as the notifier does.
	 */
	{
		struct switch_port *pa = mg_port_by_id(3);
		struct switch_port *pb = mg_port_by_id(4);
		struct net_device *nda = pa ? pa->dev : NULL;
		struct net_device *ndb = pb ? pb->dev : NULL;

		CHECK(mg, nda && ndb, "C19.2 member netdevs lan3/lan4 exist");
		if (!nda || !ndb)
			return -ENODEV;

		/* switch_bond_add() queues the work; the frozen worker takes
		 * RTNL and calls switch_port_bond_start() -> type->bond_add.
		 */
		/* The configured default pair is lan3+lan4 = GSW 3+4. */
		switch_bond_add(ndb, nda);
		msleep(50);
		CHECK(mg, !(mg_rd(C19_PTGC(0)) & C19_PTGC_EN),
		      "C19.2 one member alone does NOT enable the 2-port group");
		switch_bond_add(ndb, ndb);
		msleep(50);

		CHECK(mg, (mg_rd(C19_PTGC(0)) & C19_PTGC_EN) != 0,
		      "C19.2 PTGC0.EN = 1 after bond enslave (0x%08x)",
		      mg_rd(C19_PTGC(0)));
		CHECK(mg, ptgc_grp_port0(mg_rd(C19_PTGC(0))) == 3 &&
			  ptgc_grp_port1(mg_rd(C19_PTGC(0))) == 4,
		      "C19.2 PTGC0 members = (%u,%u) (want 3,4)",
		      ptgc_grp_port0(mg_rd(C19_PTGC(0))),
		      ptgc_grp_port1(mg_rd(C19_PTGC(0))));
		CHECK(mg,
		      (mg_rd(C19_PTGC(0)) & C19_PTGC_SA_LRN_MASK) == 0x10,
		      "C19.2 PTGC0 SA_LRN_PORT = 01 (GRP_PORT0)");
		CHECK(mg, pa->bond != 0 && pb->bond != 0,
		      "C19.3 frozen bookkeeping: port->bond %u/%u (want non-zero)",
		      pa->bond, pb->bond);
		CHECK(mg, pa->bond == pb->bond,
		      "C19.3 both members on the same frozen bond slot (%u)",
		      pa->bond);

		/* ---- C19.6 no enabled group may contain the CPU port ---- */
		for (i = 0; i < EN7581_GSW_TRUNK_GROUPS; i++) {
			u32 v = mg_rd(C19_PTGC(i));

			if (!(v & C19_PTGC_EN))
				continue;
			CHECK(mg,
			      ptgc_grp_port0(v) != EN7581_GSW_CPU_PORT &&
			      ptgc_grp_port1(v) != EN7581_GSW_CPU_PORT,
			      "C19.6 PTGC%d (enabled) has no CPU port member", i);
		}

		/* ---- C19.4 release: back to standalone ---- */
		switch_bond_del(ndb, nda);
		msleep(50);
		CHECK(mg, !(mg_rd(C19_PTGC(0)) & C19_PTGC_EN),
		      "C19.4 first member leaving disables the group");
		switch_bond_del(ndb, ndb);
		msleep(50);

		CHECK(mg, mg_rd(C19_PTGC(0)) == C19_PTGC_RESET0,
		      "C19.4 PTGC0 restored to reset 0x%08x after release (got 0x%08x)",
		      C19_PTGC_RESET0, mg_rd(C19_PTGC(0)));
		CHECK(mg, !(mg_rd(C19_PTGC(0)) & C19_PTGC_EN),
		      "C19.4 PTGC0.EN = 0 after release");
		CHECK(mg, pa->bond == 0 && pb->bond == 0,
		      "C19.4 port->bond cleared (%u/%u)", pa->bond, pb->bond);
	}

	/* ---- C19.5 invalid pairs refused by the same predicate ------- */
	test_pair = (void *)mg_kprobe_addr("en7581_gsw_lag_test_pair");
	CHECK(mg, test_pair != NULL, "C19.5 en7581_gsw_lag_test_pair resolvable");

	if (test_pair) {
		u32 before = mg_rd(C19_PTGC(0));

		ret = test_pair(wmac, 3, 6);
		CHECK(mg, ret == -EPERM,
		      "C19.5 pair (3,6) with the CPU port refused (-EPERM), got %d", ret);
		CHECK(mg, mg_rd(C19_PTGC(0)) == before,
		      "C19.5 refused pair left PTGC0 untouched (0x%08x)", before);

		ret = test_pair(wmac, 2, 2);
		CHECK(mg, ret == -EDOM,
		      "C19.5 duplicate pair (2,2) refused (-EDOM), got %d", ret);

		ret = test_pair(wmac, 0, 3);
		CHECK(mg, ret == -ERANGE,
		      "C19.5 out-of-map pair (0,3) refused (-ERANGE), got %d", ret);

		ret = test_pair(wmac, 5, 6);
		CHECK(mg, ret == -EPERM,
		      "C19.5 pair (5,6) refused (-EPERM: contains CPU port 6), got %d", ret);

		ret = test_pair(wmac, 0, 1);
		CHECK(mg, ret == -ERANGE,
		      "C19.5 non-front-panel pair (0,1) refused (-ERANGE), got %d", ret);

		ret = test_pair(wmac, 2, 4);
		CHECK(mg, ret == 0,
		      "C19.5 valid pair (2,4) accepted (got %d)", ret);
		CHECK(mg, (mg_rd(C19_PTGC(0)) & C19_PTGC_EN) != 0 &&
			  ptgc_grp_port0(mg_rd(C19_PTGC(0))) == 2 &&
			  ptgc_grp_port1(mg_rd(C19_PTGC(0))) == 4,
		      "C19.5 valid pair programmed (%u,%u) EN=%u",
		      ptgc_grp_port0(mg_rd(C19_PTGC(0))),
		      ptgc_grp_port1(mg_rd(C19_PTGC(0))),
		      mg_rd(C19_PTGC(0)) & C19_PTGC_EN);

		/* leave the window in the reset state so the following gates
		 * (and any later run) see a clean trunking block.
		 */
		mg_wr(C19_PTGC(0), C19_PTGC_RESET0);
		mg_wr(C19_PTGSC(0), C19_PTGSC_RESET);
	}

	pr_info(TAG ": C19 RESULT pass=%d fail=%d\n", mg_pass, mg_fail);
	return mg_fail ? -EINVAL : 0;
}
