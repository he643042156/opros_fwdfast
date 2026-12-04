// SPDX-License-Identifier: GPL-2.0
/*
 * merge_gate_c3.c - C3 MIB counter gate, ported from
 * wp12c8c3_qemu/wp12c8c3_harness.c onto the merged build.  Runs the
 * production ethtool ops against the fake MIB window.
 */
#include "merge_gate_common.h"

int mg_c3_gate(struct switch_port *port);
int mg_c3_gate(struct switch_port *port)
{
	const struct ethtool_ops *eops = port->dev->ethtool_ops;
	u8 names[NSTAT * ETH_GSTRING_LEN];
	u64 stats[NSTAT];
	char nm[ETH_GSTRING_LEN + 1];
	u32 base = MT7530_PORT_MIB_COUNTER(port->id);
	int n, ok;

	n = eops->get_sset_count(port->dev, ETH_SS_STATS);
	CHECK(m3, n == NSTAT, "C3.a get_sset_count == %d (got %d)", NSTAT, n);
	if (n != NSTAT)
		return -EINVAL;

	memset(stats, 0, sizeof(stats));
	eops->get_ethtool_stats(port->dev, NULL, stats);
	memset(names, 0, sizeof(names));
	eops->get_strings(port->dev, ETH_SS_STATS, names);

	ok = 1;
	{
		static const struct { int idx; const char *name; } want[] = {
			{ 45, "rx control" },
			{ 47, "rx length err" },
			{ 91, "policy drop packet" },
			{ 92, "custom drop packet" },
			{ 95, "rx unicast" },
			{ 96, "tx unicast" },
			{ 16, "rx byte" },
		};
		unsigned int w;

		for (w = 0; w < ARRAY_SIZE(want); w++) {
			const char *s = names + (2 + want[w].idx) *
				ETH_GSTRING_LEN;

			memcpy(nm, s, ETH_GSTRING_LEN);
			nm[ETH_GSTRING_LEN] = 0;
			if (strcmp(nm, want[w].name)) {
				pr_warn(TAG ": C3 name[%d]='%s' want '%s'\n",
					want[w].idx, nm, want[w].name);
				ok = 0;
			}
		}
	}
	{
		const char *s29 = names + (2 + 29) * ETH_GSTRING_LEN;

		memcpy(nm, s29, ETH_GSTRING_LEN);
		nm[ETH_GSTRING_LEN] = 0;
		CHECK(m3, nm[0] == 0, "C3.a tx byte (29) stays unpublished");
	}
	CHECK(m3, ok, "C3.a C3 counters present by name");

	{
		u64 f0 = stats[0], f1 = stats[1];
		u64 v45 = stats[2 + 45], v47 = stats[2 + 47];
		u64 v91 = stats[2 + 91], v92 = stats[2 + 92];
		u64 v95 = stats[2 + 95], v96 = stats[2 + 96];
		u64 v16 = stats[2 + 16], v29 = stats[2 + 29];
		int bits = (f0 & (1ULL << 45)) && (f0 & (1ULL << 47)) &&
			   (f1 & (1ULL << (91 - 64))) &&
			   (f1 & (1ULL << (92 - 64))) &&
			   (f1 & (1ULL << (95 - 64))) &&
			   (f1 & (1ULL << (96 - 64)));

		pr_info(TAG ": C3 port%u flags0=0x%016llx flags1=0x%016llx\n",
			port->id, (unsigned long long)f0,
			(unsigned long long)f1);
		CHECK(m3, bits, "C3.b flags bits 45/47/91/92/95/96 set");
		pr_info(TAG ": C3 mib port%u v45=0x%llx v47=0x%llx v91=0x%llx v92=0x%llx v95=0x%llx v96=0x%llx v16=0x%llx v29=0x%llx\n",
			port->id, (unsigned long long)v45,
			(unsigned long long)v47, (unsigned long long)v91,
			(unsigned long long)v92, (unsigned long long)v95,
			(unsigned long long)v96, (unsigned long long)v16,
			(unsigned long long)v29);
		CHECK(m3, v45 == (0x5a000000u | ((base + 0xb0) & 0xffffu)),
		      "C3.c rx control (0xb0)");
		CHECK(m3, v47 == (0x5a000000u | ((base + 0x64) & 0xffffu)),
		      "C3.c rx length err (0x64)");
		CHECK(m3, v91 == (0x5a000000u | ((base + 0xb8) & 0xffffu)),
		      "C3.c policy drop (0xb8)");
		CHECK(m3, v92 == (0x5a000000u | ((base + 0xb4) & 0xffffu)),
		      "C3.c custom drop (0xb4)");
		CHECK(m3, v95 == (0x5a000000u | ((base + 0x68) & 0xffffu)),
		      "C3.c rx unicast (0x68)");
		CHECK(m3, v96 == (0x5a000000u | ((base + 0x08) & 0xffffu)),
		      "C3.c tx unicast (0x08)");
		CHECK(m3, v16 == (0x5a000000u | ((base + 0xa8) & 0xffffu)) |
		      ((u64)(0x5a000000u | ((base + 0xac) & 0xffffu)) << 32),
		      "C3.c rx byte (ROC 0xa8/0xac, 64-bit)");
		CHECK(m3, v29 == (u64)(0x5a000000u | ((base + 0x48) & 0xffffu)) |
		      ((u64)(0x5a000000u | ((base + 0x4c) & 0xffffu)) << 32),
		      "C3.c tx byte (TOC 0x48/0x4c, 64-bit, invalid bit)");
	}

	pr_info(TAG ": C3 RESULT pass=%d fail=%d\n", m3_pass, m3_fail);
	return m3_fail ? -EINVAL : 0;
}
