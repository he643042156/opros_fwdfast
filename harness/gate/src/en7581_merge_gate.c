// SPDX-License-Identifier: GPL-2.0
/*
 * en7581_merge_gate.c - unified QEMU gate for the wp12merge five-patch tree.
 *
 * Collapses the four per-wave scaffolds (wp12c8c3_harness, wp12c1_mirror,
 * wp12c2_gate, wp12c4_harness) onto one merged en7581_fp build so the
 * combined artifact is regression-tested as a single unit:
 *
 *   M1  fake 0x8000 GSW window + synthetic fp published through the
 *       C4 seam (en7581_gsw_qemu_set_fp, now export-free, resolved by
 *       kprobe like the other text symbols);
 *   M2  C8 one-shot probe: debugfs/en7581_gsw/probe exists, a normal read
 *       answers with the window pattern, 0x6020 is refused, writes are
 *       refused until probe_write_enable=1, unknown windows warn once;
 *   M3  C3 MIB: the production ethtool ops report the 41 counters, the
 *       six C3 indices are valid and read the right offsets;
 *   M4  C1 mirror: 46-check matrix (lan4 allowed, CPU refused, dup
 *       -EEXIST, delete semantics, CPU_PMAP preserved);
 *   M5  C2 rate: 10-check encoding matrix (1M/10M/100M/500M/disable,
 *       GERLCR, -ERANGE, -EOPNOTSUPP);
 *   M6  C4 MDB: 11-check matrix (PORT_MDB add/del/union, HOST_MDB CPU
 *       bit, MROUTER flood, negative control, fdb round trip).
 *
 * The C1/C2/C4 gates drive the *frozen core* dispatch (switch_ioctl /
 * switch_port_ioctl / switchdev notifiers) exactly as the per-wave
 * scaffolds did; each check keeps the original gates name so the merged
