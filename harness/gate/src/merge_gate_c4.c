// SPDX-License-Identifier: GPL-2.0
/*
 * merge_gate_c4.c - C4 multicast-MDB 11-check matrix, ported from
 * wp12c4_qemu/wp12c4_harness.c onto the merged build.  Drives the frozen
 * switchdev notifiers exactly as the per-wave scaffold did.
 */
#include "merge_gate_common.h"

extern u32 mg_rd(u32 off);
extern int mg_atu_find(u16 vid, const u8 *mac);
extern u8 mg_atu_mask(int idx);
extern void mg_atu_clear(int idx);
extern struct switch_port *mg_port_by_id(u32 id);
int mg_c4_gate(void);

static int c4_obj(struct net_device *dev, const u8 *mac, u16 vid,
		  enum switchdev_obj_id id, struct net_device *orig_dev,
		  bool add)
{
	struct switchdev_obj_port_mdb mdb;

	memset(&mdb, 0, sizeof(mdb));
	mdb.obj.id = id;
	mdb.obj.orig_dev = orig_dev;
	memcpy(mdb.addr, mac, ETH_ALEN);
	mdb.vid = vid;
	if (add)
		return switchdev_port_obj_add(dev, &mdb.obj, NULL);
	return switchdev_port_obj_del(dev, &mdb.obj);
}

static int c4_mrouter(struct net_device *dev, bool on)
{
	struct switchdev_attr attr;

	memset(&attr, 0, sizeof(attr));
	attr.id = SWITCHDEV_ATTR_ID_PORT_MROUTER;
	attr.orig_dev = dev;
	attr.u.mrouter = on;
	return switchdev_port_attr_set(dev, &attr, NULL);
}

/* MFC.UNM_FFP uses the MT7530 bit layout (BIT(port) per port, no shift);
 * the C4 backend programs it through UNM_FFP()/UNM_FFP_MASK. */
static u32 unm_ffp(void)
{
	return (mg_rd(MFC_OFF) & UNM_FFP_MASK) >> 16;
}

int mg_c4_gate(void)
{
	static const u8 g1[ETH_ALEN] = { 0x01, 0x00, 0x5e, 0x00, 0x00, 0x01 };
	static const u8 g8[ETH_ALEN] = { 0x01, 0x00, 0x5e, 0x00, 0x00, 0x08 };
	static const u8 g9[ETH_ALEN] = { 0x02, 0x00, 0x00, 0x00, 0x00, 0x09 };
	struct switch_port *p0, *p1;
	struct mg_mdb_view *mdb = wmac->mdb;
	u16 vid = 100;
	int idx, ret;

	CHECK(m6, mdb != NULL, "C4 G0 mac->mdb allocated (mdb_set non-NULL)");
	if (!mdb)
		return -EINVAL;

	p0 = mg_port_by_id(2);
	p1 = mg_port_by_id(3);
	if (!p0 || !p1 || !p0->dev || !p1->dev) {
		CHECK(m6, 0, "C4 need two port netdevs");
		return -EINVAL;
	}

	ret = c4_obj(p0->dev, g1, vid, SWITCHDEV_OBJ_ID_PORT_MDB, p0->dev, true);
	idx = mg_atu_find(vid, g1);
	CHECK(m6, ret == 0 && idx >= 0 && mg_atu_mask(idx) == BIT(p0->id),
	      "C4 G1 PORT_MDB add -> ATU insert (ret=%d mask=0x%02x)", ret,
	      mg_atu_mask(idx));

	ret = c4_obj(p1->dev, g1, vid, SWITCHDEV_OBJ_ID_PORT_MDB, p1->dev, true);
	idx = mg_atu_find(vid, g1);
	CHECK(m6, ret == 0 && idx >= 0 &&
	      mg_atu_mask(idx) == (BIT(p0->id) | BIT(p1->id)),
	      "C4 G2 second PORT_MDB add -> union (ret=%d mask=0x%02x)", ret,
	      mg_atu_mask(idx));

	ret = c4_obj(p0->dev, g1, vid, SWITCHDEV_OBJ_ID_PORT_MDB, p0->dev, false);
	idx = mg_atu_find(vid, g1);
	CHECK(m6, ret == 0 && idx >= 0 && mg_atu_mask(idx) == BIT(p1->id),
	      "C4 G3 PORT_MDB del -> remaining member (ret=%d mask=0x%02x)",
	      ret, mg_atu_mask(idx));

	ret = c4_obj(p1->dev, g1, vid, SWITCHDEV_OBJ_ID_PORT_MDB, p1->dev, false);
	CHECK(m6, ret == 0 && mg_atu_find(vid, g1) < 0,
	      "C4 G4 last PORT_MDB del -> ATU entry erased (ret=%d)", ret);

	/*
	 * G5: bridge-master object.  The frozen core only produces this case
	 * for a real bridge master and QEMU has no bridge module here, so
	 * call +0xd8 with exactly the arguments the core passes for it
	 * (port == NULL, entry in the frozen wire layout).
	 */
	{
		struct mg_mdb_entry e;
		static const u8 g2[ETH_ALEN] = { 0x01, 0x00, 0x5e, 0x00, 0x00, 0x02 };

		memset(&e, 0, sizeof(e));
		memcpy(&e.key_lo, g2, ETH_ALEN);
		e.vid_type = (u32)vid << 16;
		e.ports[0] = BIT(63);
		ret = wmac->type->mdb_set(wmac, NULL, &e, 1, 1);
		idx = mg_atu_find(vid, g2);
		CHECK(m6, ret == 0 && idx >= 0 &&
		      mg_atu_mask(idx) == BIT(EN7581_GSW_CPU_PORT),
		      "C4 G5 HOST_MDB add -> CPU port bit (ret=%d mask=0x%02x)",
		      ret, mg_atu_mask(idx));
		mg_atu_clear(idx);
	}

	mdb->active_ipv4 = 1;
	mdb->active_ipv6 = 0;
	ret = c4_mrouter(p0->dev, true);
	CHECK(m6, ret == 0 &&
	      unm_ffp() == (BIT(p0->id) | BIT(EN7581_GSW_CPU_PORT)),
	      "C4 G6 PORT_MROUTER -> UNM_FFP == BIT(p0)|BIT(cpu) (ret=%d ffp=0x%02x)",
	      ret, unm_ffp());
	ret = c4_mrouter(p0->dev, false);
	CHECK(m6, ret == 0 && unm_ffp() == BIT(EN7581_GSW_CPU_PORT),
	      "C4 G7 PORT_MROUTER clear -> UNM_FFP == BIT(cpu) (ret=%d ffp=0x%02x)",
	      ret, unm_ffp());
	mdb->active_ipv4 = 0;

	p1->opts |= BIT(3);
	ret = c4_mrouter(p0->dev, false);
	CHECK(m6, ret == 0 && (unm_ffp() & BIT(p1->id)) &&
	      (unm_ffp() & BIT(EN7581_GSW_CPU_PORT)),
	      "C4 G7b no querier -> UNM_FFP follows port mcast-flood (ffp=0x%02x)",
	      unm_ffp());
	p1->opts &= ~BIT(3);

	if (wnot && (wnot->flags & IFF_UP) == 0 && wnot->reg_state == NETREG_REGISTERED) {
		ret = c4_obj(wnot, g8, vid, SWITCHDEV_OBJ_ID_PORT_MDB, wnot,
			     true);
		CHECK(m6, ret == -EOPNOTSUPP && mg_atu_find(vid, g8) < 0,
		      "C4 G8 negative control non-switch dev ret=%d (want %d)",
		      ret, -EOPNOTSUPP);
	} else {
		pr_info(TAG ": C4 G8 SKIP (negative-control netdev not registered)\n");
	}

	{
		struct en7581_gsw_fdb_key k2;
		u8 k9[9] = { 0, 200 & 0xff, 200 >> 8,
			     g9[0], g9[1], g9[2], g9[3], g9[4], g9[5] };
		u8 out[0x18];
		int fret;

		memset(&k2, 0, sizeof(k2));
		k2.vid = 200;
		memcpy(k2.addr, g9, ETH_ALEN);
		/* wp12p3 staging adaptation (p3 doc section 6): key byte 8 is
		 * the vendor add/delete selector, so the fixture's direct add
		 * must set it explicitly.  QEMU gate only; product code
		 * unchanged.
		 */
		k2.is_add = 1;
		fret = wmac->type->fdb_set(wmac, p1->id, 1, &k2);
		memset(out, 0xa5, sizeof(out));
		if (!fret)
			fret = wmac->type->fdb_get(wmac, k9, out);
		CHECK(m6, fret == 0 && out[0] == (u8)p1->id,
		      "C4 G9 fdb_set/fdb_get round trip (ret=%d out0=0x%02x)",
		      fret, out[0]);
		idx = mg_atu_find(200, g9);
		if (idx >= 0)
			mg_atu_clear(idx);
	}

	pr_info(TAG ": C4 RESULT pass=%d fail=%d\n", m6_pass, m6_fail);
	return m6_fail ? -EINVAL : 0;
}
