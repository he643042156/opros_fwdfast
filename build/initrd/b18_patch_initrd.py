#!/usr/bin/env python3
"""wp12y: byte-exact newc cpio multi-member replacement.

Modeled on wp12w_patch_initrd.py (single member).  Parses the archive,
rewrites only the payloads of the named members (rewriting each filesize
field), and asserts:
  * entry count/order unchanged,
  * every non-target entry raw-identical (header + padding + payload),
  * each target payload equals the requested bytes.
Usage: wp12y_patch_initrd.py <src.cpio> <dst.cpio> <name1> <file1> [<name2> <file2> ...]
"""
import sys

a = sys.argv[1:]
if len(a) < 4 or (len(a) - 2) % 2:
    raise SystemExit(__doc__)
SRC, DST = a[0], a[1]
pairs = [(a[i], a[i + 1]) for i in range(2, len(a), 2)]
PATCH = {}
for name, path in pairs:
    if name in PATCH:
        raise SystemExit("duplicate target " + name)
    PATCH[name] = open(path, "rb").read()


def parse(data):
    entries = []
    off = 0
    n = len(data)
    while off + 110 <= n:
        hdr = data[off:off + 110]
        if hdr[:6] not in (b"070701", b"070702"):
            raise SystemExit("bad magic at %d: %r" % (off, hdr[:6]))
        f = [int(hdr[6 + 8 * i:6 + 8 * (i + 1)], 16) for i in range(13)]
        (ino, mode, uid, gid, nlink, mtime, fsize,
         devmaj, devmin, rdevmaj, rdevmin, namesize, chk) = f
        name_start = off + 110
        name = data[name_start:name_start + namesize - 1]
        data_start = (name_start + namesize + 3) & ~3
        data_end = data_start + fsize
        if data_end > n:
            raise SystemExit("truncated entry %r" % name)
        entries.append({"hdr": hdr, "name": name, "fsize": fsize,
                        "payload": data[data_start:data_end],
                        "raw": data[off:data_end]})
        off = (data_end + 3) & ~3
        if name == b"TRAILER!!!":
            return entries, off, data[off:]
    raise SystemExit("no TRAILER!!!")


def emit(entries):
    out = bytearray()
    for e in entries:
        payload = PATCH.get(e["name"].decode("latin1"), e["payload"])
        hdr = bytearray(e["hdr"])
        hdr[54:62] = ("%08x" % len(payload)).encode()
        out += bytes(hdr)
        out += e["name"] + b"\0"
        while len(out) & 3:
            out += b"\0"
        out += payload
        while len(out) & 3:
            out += b"\0"
    return bytes(out)


src = open(SRC, "rb").read()
entries, used, tail = parse(src)
if used != len(src):
    raise SystemExit("trailing bytes after TRAILER: %d" % (len(src) - used))
names = [e["name"].decode("latin1") for e in entries]
for t in PATCH:
    c = names.count(t)
    if c != 1:
        raise SystemExit("target %s count=%d" % (t, c))
    print("target=%s old_size=%d new_size=%d"
          % (t, entries[names.index(t)]["fsize"], len(PATCH[t])))
out = emit(entries)
head = emit(entries[:-1])
# trailer must round-trip byte-identical and be at the same offset
src_trailer_off = len(src) - len(tail) - (len(entries[-1]["raw"]) +
                                          ((4 - len(entries[-1]["raw"]) % 4) % 4))
if not out.endswith(tail):
    raise SystemExit("trailing tail changed")
entries2, used2, tail2 = parse(out)
assert len(entries2) == len(entries), "entry count changed"
changed = 0
for x, y in zip(entries, entries2):
    if x["name"] != y["name"]:
        raise SystemExit("name order changed: %r %r" % (x["name"], y["name"]))
    nm = x["name"].decode("latin1")
    if nm in PATCH:
        if y["payload"] != PATCH[nm]:
            raise SystemExit("payload not replaced: " + nm)
        changed += 1
    elif x["raw"] != y["raw"]:
        raise SystemExit("unrelated entry changed: %r" % x["name"])
assert changed == len(PATCH), "changed=%d" % changed
open(DST, "wb").write(out)
print("wrote %s size=%d entries=%d changed_entries=%d tail_preserved=1"
      % (DST, len(out), len(entries2), changed))
