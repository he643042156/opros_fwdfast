#!/usr/bin/env python3
"""wp12y FIT layout check: 4 regions, 6 pairwise half-open interval tests.

Asserts the actual on-disk sizes first (gzip kernel decompressed size is not
knowable without inflating; the uncompressed Image size is the conservative
bound).  Same thresholds as wp12n: FIT-end -> fdt load must exceed 1.5 MiB.
"""
import os
import sys

K = "/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev"
ITB = sys.argv[1]
IB = os.path.getsize(ITB)
KGZ = os.path.getsize(K + "/arch/arm64/boot/Image.gz")
KIMG = os.path.getsize(K + "/arch/arm64/boot/Image")
DTB = os.path.getsize("/srv/tftp/xg-md/xg-md-fp-p0-wp9dbg.dtb")
RD = os.path.getsize(sys.argv[2])

regions = [
    ("FIT src", 0x88000000, IB),
    ("kernel", 0x82000000, KIMG),
    ("fdt", 0x8FC00000, DTB),
    ("ramdisk", 0x90000000, RD),
]
print("DRAM: [0x80000000, 0xA0000000) 512 MiB")
print("%-10s %10s %12s %12s %12s %12s" %
      ("region", "start", "end(excl)", "size", "2MiB-aligned", "in DRAM"))
ok = True
for n, s, sz in regions:
    e = s + sz
    al = (s % (2 << 20) == 0)
    dr = 0x80000000 <= s and e <= 0xA0000000
    ok &= al and dr
    print("%-10s 0x%08X 0x%08X %12d %12s %12s" % (n, s, e, sz, al, dr))
print()
for i in range(len(regions)):
    for j in range(i + 1, len(regions)):
        a, b = regions[i], regions[j]
        ae, be = a[1] + a[2], b[1] + b[2]
        dis = ae <= b[1] or be <= a[1]
        ok &= dis
        print("pair %-8s/%-8s %s" % (a[0], b[0], "OK" if dis else "OVERLAP"))
fit_end = 0x88000000 + IB
margin = 0x8FC00000 - fit_end
f2r = 0x90000000 - (0x8FC00000 + DTB)
r2top = 0xA0000000 - (0x90000000 + RD)
k2fit = 0x88000000 - (0x82000000 + KIMG)
print()
print("FIT source end -> fdt load      : {:,} B (0x{:08X}) [> 1.5 MiB threshold]"
      .format(margin, margin))
print("fdt end -> ramdisk load         : {:,} B".format(f2r))
print("ramdisk end -> DRAM top         : {:,} B".format(r2top))
print("kernel img end -> FIT src start : {:,} B".format(k2fit))
print("RESULT: %s" % ("PASS" if ok and margin > 0x180000 else "FAIL"))
print("SIZES itb=%d image=%d imagegz=%d dtb=%d ramdisk=%d"
      % (IB, KIMG, KGZ, DTB, RD))
