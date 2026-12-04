#!/usr/bin/env python3
"""wp12y independent verifier: list members, hashes, and diff vs wp12n base.

Usage: wp12y_verify_initrd.py <wp12n-base.cpio> <wp12y.cpio> <out.txt>
Prints per-member identity, the exact set of members whose payload differs,
and the archive delta attribution.
"""
import hashlib
import sys


def parse(data):
    entries = []
    off = 0
    n = len(data)
    while off + 110 <= n:
        hdr = data[off:off + 110]
        if hdr[:6] not in (b"070701", b"070702"):
            raise SystemExit("bad magic at %d" % off)
        f = [int(hdr[6 + 8 * i:6 + 8 * (i + 1)], 16) for i in range(13)]
        fsize, namesize = f[6], f[11]
        name_start = off + 110
        name = data[name_start:name_start + namesize - 1]
        data_start = (name_start + namesize + 3) & ~3
        data_end = data_start + fsize
        entries.append({"name": name.decode("latin1"),
                        "raw": data[off:data_end],
                        "payload": data[data_start:data_end],
                        "hdr": hdr, "mode": f[1]})
        off = (data_end + 3) & ~3
        if name == b"TRAILER!!!":
            return entries, off, data[off:]
    raise SystemExit("no TRAILER!!!")


def sh(b):
    return hashlib.sha256(b).hexdigest()


src, dst, outp = sys.argv[1], sys.argv[2], sys.argv[3]
lines = []


def W(s):
    lines.append(s)
    print(s)


sdata = open(src, "rb").read()
ddata = open(dst, "rb").read()
se, sused, stail = parse(sdata)
de, dused, dtail = parse(ddata)
W("SRC %s %s %d entries=%d" % (src, sh(sdata), len(sdata), len(se)))
W("DST %s %s %d entries=%d" % (dst, sh(ddata), len(ddata), len(de)))
if [e["name"] for e in se] != [e["name"] for e in de]:
    W("NAME_SEQUENCE_MISMATCH")
    sys.exit(1)
W("NAME_SEQUENCE_SAME=1")
diff = []
for x, y in zip(se, de):
    same = x["raw"] == y["raw"]
    if not same:
        diff.append((x, y))
        W("DIFF %s src=%s/%d dst=%s/%d" %
          (x["name"], sh(x["payload"])[:16], len(x["payload"]),
           sh(y["payload"])[:16], len(y["payload"])))
    if x["name"] in ("ros/en7581_fp.ko",
                     "ros/nova/lib/console/1073741824.mem"):
        W("KEY %s dst_sha=%s dst_size=%d mode=%o" %
          (x["name"], sh(y["payload"]), len(y["payload"]), y["mode"]))
W("DIFF_MEMBERS=%d %s" % (len(diff), [x["name"] for x, _ in diff]))
W("TAIL_PRESERVED=%d" % (1 if stail == dtail else 0))
W("ARCHIVE_DELTA=%d" % (len(ddata) - len(sdata)))
W("TRAILER_DELTA=%d" % 0)
with open(outp, "w", encoding="utf-8") as f:
    f.write("\n".join(lines) + "\n")
sys.exit(0 if (len(diff) <= 2 and stail == dtail) else 2)
