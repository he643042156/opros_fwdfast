#!/usr/bin/env python3
"""Boot #50 FIT load-address layout check (6 regions).

Usage: fit_layout_check.py <itb-file> [fit_load_base]

Default FIT load base is 0x86000000: the U-Boot tftpboot/bootm address fixed
by the Boot #49 overrun analysis.  Regions and their evidence:

  uboot-low   [0x80000000,0x82000000)  U-Boot reserve; kernel load=0x82000000
  fit-src     [FIT_BASE, +fit_size)    U-Boot FIT source buffer (boot-time)
  kernel-gz   [0x82000000, +17,089,243) compressed member phase (contained in kernel)
  kernel      [0x82000000, +42,270,720) arm64 header image_size (runtime footprint)
  fdt         [0x8FC00000, +24,293)     unchanged DTB (sha256 83ba0217...)
  ramdisk     [0x90000000, +120,518,944) combined newc cpio

Verdict requires: kernel-gz contained in kernel; every other pair disjoint;
all regions inside 512 MiB DRAM [0x80000000,0xA0000000); FIT end < fdt load.
"""
import os
import sys

DRAM_BASE = 0x80000000
DRAM_TOP = 0x80000000 + 512 * 1024 * 1024
DEFAULT_FIT_BASE = 0x86000000

K_LOAD = 0x82000000
K_GZ_SIZE = 17_089_243
K_RUNTIME = 42_270_720       # Image header image_size (includes BSS)
K_FILE = 41_879_560          # on-disk Image
F_LOAD, F_SIZE = 0x8FC00000, 24_293
R_LOAD, R_SIZE = 0x90000000, 120927380
UBOOT_LOW = (DRAM_BASE, K_LOAD)


def hx(v):
    return "0x%08X" % v


def main():
    fit_path = sys.argv[1]
    fit_base = int(sys.argv[2], 0) if len(sys.argv) > 2 else DEFAULT_FIT_BASE
    fit_size = os.stat(fit_path).st_size
    fit_end = fit_base + fit_size

    regions = [
        ("uboot-low", UBOOT_LOW[0], UBOOT_LOW[1], UBOOT_LOW[1] - UBOOT_LOW[0]),
        ("fit-src", fit_base, fit_end, fit_size),
        ("kernel-gz", K_LOAD, K_LOAD + K_GZ_SIZE, K_GZ_SIZE),
        ("kernel", K_LOAD, K_LOAD + K_RUNTIME, K_RUNTIME),
        ("fdt", F_LOAD, F_LOAD + F_SIZE, F_SIZE),
        ("ramdisk", R_LOAD, R_LOAD + R_SIZE, R_SIZE),
    ]

    print("FIT file: %s" % fit_path)
    print("FIT size: {:,} B = {}".format(fit_size, hx(fit_size)))
    print("FIT load base: %s (U-Boot tftpboot/bootm address)" % hx(fit_base))
    print("DRAM: [{}, {}) 512 MiB".format(hx(DRAM_BASE), hx(DRAM_TOP)))
    print()
    print("Region table (half-open intervals):")
    print("%-10s %10s %10s %10s %14s %10s" %
          ("region", "start", "end(excl)", "end-1", "size", "in DRAM"))
    for name, s, e, sz in regions:
        print("%-10s %10s %10s %10s %14s %10s" %
              (name, hx(s), hx(e), hx(e - 1), "{:,}".format(sz),
               str(DRAM_BASE <= s and e <= DRAM_TOP)))

    print()
    print("Pairwise overlap matrix:")
    bad = 0
    for i in range(len(regions)):
        for j in range(i + 1, len(regions)):
            ni, si, ei = regions[i][0], regions[i][1], regions[i][2]
            nj, sj, ej = regions[j][0], regions[j][1], regions[j][2]
            ov = max(0, min(ei, ej) - max(si, sj))
            if ov:
                if {ni, nj} == {"kernel-gz", "kernel"}:
                    # Phase-coincident by design: the compressed member is
                    # expanded in place at the same load address.
                    contained = (ei <= ej) if ni == "kernel-gz" else (ej <= ei)
                    status = ("CONTAINED (phase-coincident, allowed)"
                              if contained else "OVERLAP %s" % hx(ov))
                    if not contained:
                        bad += 1
                else:
                    status = "OVERLAP {:,} B".format(ov)
                    bad += 1
            else:
                status = "OK"
            print("  %-10s vs %-10s: %s" % (ni, nj, status))

    print()
    print("Margins:")
    print("  uboot-low end -> fit-src start : {:,} B ({})".format(
        fit_base - UBOOT_LOW[1], hx(fit_base - UBOOT_LOW[1])))
    print("  kernel end -> fit-src start    : {:,} B ({})".format(
        fit_base - (K_LOAD + K_RUNTIME), hx(fit_base - (K_LOAD + K_RUNTIME))))
    print("  FIT src end -> fdt start       : {:,} B ({})".format(
        F_LOAD - fit_end, hx(F_LOAD - fit_end)))
    print("  fdt end -> ramdisk start       : {:,} B ({})".format(
        R_LOAD - (F_LOAD + F_SIZE), hx(R_LOAD - (F_LOAD + F_SIZE))))
    print("  ramdisk end -> DRAM top        : {:,} B ({})".format(
        DRAM_TOP - (R_LOAD + R_SIZE), hx(DRAM_TOP - (R_LOAD + R_SIZE))))
    print()
    print("Supplementary: FIT kernel member (gzip) destination:")
    print("  {} + {:,} = {} vs kernel end {} (contained: {})".format(
        hx(K_LOAD), K_GZ_SIZE, hx(K_LOAD + K_GZ_SIZE),
        hx(K_LOAD + K_RUNTIME), K_LOAD + K_GZ_SIZE <= K_LOAD + K_RUNTIME))
    print("  on-disk Image {:,} B <= header image_size {:,} B: {}".format(
        K_FILE, K_RUNTIME, K_FILE <= K_RUNTIME))

    checks = [
        fit_end - fit_base == fit_size,
        fit_end < F_LOAD,                   # the Boot #49 failure mode
        fit_base >= K_LOAD + K_RUNTIME,     # FIT source above kernel runtime
        F_LOAD + F_SIZE <= R_LOAD,          # unchanged fixed layout
        all(DRAM_BASE <= s and e <= DRAM_TOP for _, s, e, _ in regions),
        K_FILE <= K_RUNTIME,
        bad == 0,
    ]
    ok = all(checks)
    print()
    print("RESULT: %s" % ("PASS" if ok else "FAIL"))
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
