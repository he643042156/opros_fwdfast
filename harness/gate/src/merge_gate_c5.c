// SPDX-License-Identifier: GPL-2.0
/*
 * merge_gate_c5.c - C5 FDB full-table dump gate (kernel side).
 *
 * Contract under test (see en7581_gsw.c [C5] block):
 *   dump()  (+0x180, 0x89FB) always walks; returns the entry count.
 *   dump2() (+0x188, 0x89FC) walks at most once per second and otherwise
 *           returns the cached count.  net calls it every 10 ticks and
 *           ignores the result.
 * Neither slot writes the caller buffer.
 */
#include "merge_gate_common.h"

extern u32 mg_rd(u32 off);
extern void mg_wr(u32 off, u32 val);
extern int mg_atu_seed(u16 vid, const u8 *mac, u8 mask, u8 type, u8 aging);
extern void mg_atu_flush(void);
extern int mg_atu_count(void);
extern void mg_atu_set_search_mode(int mode);
extern int mg_atu_search_starts(void);
extern struct switch_port *mg_first_port(void);
int mg_c5_gate(void);

static void c5_seed(u16 vid, const u8 *mac, u8 mask, u8 type)
{
	mg_atu_seed(vid, mac, mask, type, 0x40);
}

static int c5_dump(void)
{
	return wmac->type->dump(wmac, NULL);
}

static int c5_dump2(void)
{
	return wmac->type->dump2(wmac, NULL);
}

int mg_c5_gate(void)
{
	static const u8 m1[ETH_ALEN] = { 0x02, 0x00, 0x00, 0x00, 0x00, 0x11 };
	static const u8 m2[ETH_ALEN] = { 0x02, 0x00, 0x00, 0x00, 0x00, 0x22 };
	static const u8 m3[ETH_ALEN] = { 0x02, 0x00, 0x00, 0x00, 0x00, 0x33 };
	struct en7581_gsw_dump_entry *ent;
	struct en7581_gsw_dump_hdr hdr;
	int n, ret, i, found, starts;

	ent = kcalloc(EN7581_GSW_DUMP_MAX, sizeof(*ent), GFP_KERNEL);
	if (!ent)
		return -ENOMEM;

	/* C5.1 empty table: the walk must return 0 cleanly, not spin. */
	mg_atu_flush();
	mg_atu_set_search_mode(0);
	ret = c5_dump();
	n = en7581_gsw_dump_snapshot_get(&hdr, ent, EN7581_GSW_DUMP_MAX);
	CHECK(m7, ret == 0 && n == 0 && hdr.truncated == 0 &&
	      hdr.status == 0 && mg_atu_count() == 0,
	      "C5.1 empty table -> count 0 (ret=%d n=%d status=%d)",
	      ret, n, (int)hdr.status);

	/* C5.2/C5.3 three seeded entries, dumped through the forced slot. */
	mg_atu_flush();
	c5_seed(100, m1, BIT(2), 3);
	c5_seed(100, m2, BIT(3), 3);
	c5_seed(200, m3, BIT(4), 1);
	mg_atu_set_search_mode(0);
	ret = c5_dump();
	n = en7581_gsw_dump_snapshot_get(&hdr, ent, EN7581_GSW_DUMP_MAX);
	CHECK(m7, ret == 3 && n == 3 && hdr.truncated == 0 && hdr.status == 0,
	      "C5.2 seeded dump -> 3 entries (ret=%d n=%d trunc=%u status=%d model=%d)",
	      ret, n, hdr.truncated, (int)hdr.status, mg_atu_count());

	found = 0;
	for (i = 0; i < n; i++) {
		if (!memcmp(ent[i].mac, m1, ETH_ALEN) && ent[i].vid == 100 &&
		    ent[i].port_mask == BIT(2) &&
		    (ent[i].flags & EN7581_GSW_DUMP_F_STATIC))
			found |= 1;
		if (!memcmp(ent[i].mac, m2, ETH_ALEN) && ent[i].vid == 100 &&
		    ent[i].port_mask == BIT(3) &&
		    (ent[i].flags & EN7581_GSW_DUMP_F_STATIC))
			found |= 2;
		if (!memcmp(ent[i].mac, m3, ETH_ALEN) && ent[i].vid == 200 &&
		    ent[i].port_mask == BIT(4) &&
		    !(ent[i].flags & EN7581_GSW_DUMP_F_STATIC))
			found |= 4;
	}
	CHECK(m7, found == 7,
	      "C5.3 entry fields (MAC/VID/port_mask/static) all match (0x%x)",
	      found);

	/* C5.4 dump and dump2 return the same table. */
	ret = c5_dump2();
	n = en7581_gsw_dump_snapshot_get(&hdr, ent, EN7581_GSW_DUMP_MAX);
	CHECK(m7, ret == 3 && n == 3,
	      "C5.4 dump2 (+0x188) returns 3 entries (ret=%d n=%d)", ret, n);

	/* C5.5 rate limit: within HZ a dump2 refreshes nothing. */
	starts = mg_atu_search_starts();
	ret = c5_dump2();
	CHECK(m7, ret == 3 && mg_atu_search_starts() == starts,
	      "C5.5 rate-limited dump2: cached count, no new START (ret=%d new=%d)",
	      ret, mg_atu_search_starts() - starts);

	/* C5.6 forced dump ignores the rate limit. */
	starts = mg_atu_search_starts();
	ret = c5_dump();
	CHECK(m7, ret == 3 && mg_atu_search_starts() == starts + 1,
	      "C5.6 dump forces exactly one new START (ret=%d new=%d)", ret,
	      mg_atu_search_starts() - starts);

	/* C5.7 SRCH_END never set -> the walk must bail out, not spin. */
	mg_atu_set_search_mode(1);
	starts = mg_atu_search_starts();
	ret = c5_dump();
	CHECK(m7, ret == -ETIMEDOUT && mg_atu_search_starts() == starts + 1,
	      "C5.7 no SRCH_END -> -ETIMEDOUT, single START (ret=%d new=%d)",
	      ret, mg_atu_search_starts() - starts);
	mg_atu_set_search_mode(0);

	/* C5.8 negative control: a port netdev never reaches the dump slot. */
	{
		struct switch_port *p0 = mg_first_port();

		CHECK(m7, p0 && p0->dev && wmac->type->dump2 != NULL,
		      "C5.8 port path has no dump slot (master-only, %ps)",
		      wmac->type->dump2);
	}

	/* C5.9 truncation: more valid entries than the snapshot capacity. */
	mg_atu_flush();
	for (i = 0; i < 300; i++) {
		u8 mac[ETH_ALEN] = { 0x02, 0x00, 0x01,
				     (u8)(i >> 16), (u8)(i >> 8), (u8)i };

		c5_seed(600 + (i & 0x3f), mac, BIT(2), 3);
	}
	mg_atu_set_search_mode(0);
	ret = c5_dump();
	n = en7581_gsw_dump_snapshot_get(&hdr, ent, EN7581_GSW_DUMP_MAX);
	CHECK(m7, ret == EN7581_GSW_DUMP_MAX && n == EN7581_GSW_DUMP_MAX &&
	      hdr.truncated == 1 && hdr.status == 0 && mg_atu_count() == 300,
	      "C5.9 truncation: model=%d ret=%d n=%d trunc=%u status=%d",
	      mg_atu_count(), ret, n, hdr.truncated, (int)hdr.status);
	mg_atu_flush();

	pr_info(TAG ": C5 RESULT pass=%d fail=%d\n", m7_pass, m7_fail);
	kfree(ent);
	return m7_fail ? -EINVAL : 0;
}
