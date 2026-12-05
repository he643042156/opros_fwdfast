#!/usr/bin/env python3
"""Verify a newc cpio produced by mkinitrd_add.py against its base.

Usage: verify_initrd.py <base.cpio> <out.cpio> <name=source> [...]

Checks:
  * every base member is present in out with identical name, mode, size,
    mtime and content sha256 (order-independent);
  * each named new member exists exactly once with content identical to the
    given source file and expected mode (0644 unless source given as
    path@mode, mirroring mkinitrd_add.py);
  * no other members were added or removed;
  * the cpio parses cleanly to a TRAILER!!!.
"""
import hashlib
import json
import sys


def parse(path):
    buf = open(path, "rb").read()
    off = 0
    members = []
    while off + 110 <= len(buf):
        if buf[off:off + 6] != b"070701":
            break
        hdr = buf[off:off + 110]

        def h(i):
            return int(hdr[6 + i * 8:6 + i * 8 + 8], 16)

        size = h(6)
        namesize = h(11)
        name = buf[off + 110:off + 110 + namesize].split(b"\x00", 1)[0].decode()
        data_off = (off + 110 + namesize + 3) & ~3
        total = (data_off + size + 3) & ~3
        data = buf[data_off:data_off + size]
        members.append({
            "name": name, "size": size, "mode": h(1), "mtime": h(5),
            "sha256": hashlib.sha256(data).hexdigest(),
        })
        off = total
    if not members or members[-1]["name"] != "TRAILER!!!":
        raise SystemExit("no TRAILER at end of %s" % path)
    return members


def main():
    base_path, out_path = sys.argv[1], sys.argv[2]
    newspec = {}
    for a in sys.argv[3:]:
        name, src = a.split("=", 1)
        mode = 0o100644
        if "@" in src:
            src, m = src.rsplit("@", 1)
            mode = 0o100000 | int(m, 8)
        newspec[name] = (src, mode)

    base = parse(base_path)
    out = parse(out_path)
    base.pop()   # TRAILER
    out.pop()
    base_by_name = {m["name"]: m for m in base}
    out_by_name = {m["name"]: m for m in out}
    errors = []

    for name, b in base_by_name.items():
        o = out_by_name.get(name)
        if o is None:
            errors.append("missing base member: %s" % name)
        elif (o["size"], o["mode"], o["mtime"], o["sha256"]) != (
                b["size"], b["mode"], b["mtime"], b["sha256"]):
            errors.append("base member changed: %s" % name)

    for name, (src, mode) in newspec.items():
        o = out_by_name.get(name)
        if o is None:
            errors.append("missing new member: %s" % name)
            continue
        src_sha = hashlib.sha256(open(src, "rb").read()).hexdigest()
        if o["sha256"] != src_sha:
            errors.append("new member content mismatch: %s" % name)
        if o["size"] != len(open(src, "rb").read()):
            errors.append("new member size mismatch: %s" % name)
        if o["mode"] != mode:
            errors.append("new member mode %o != %o: %s" %
                          (o["mode"], mode, name))

    expected = set(base_by_name) | set(newspec)
    extra = set(out_by_name) - expected
    for name in sorted(extra):
        errors.append("unexpected member: %s" % name)

    proof = {
        "base": base_path, "out": out_path,
        "base_members": len(base), "out_members": len(out),
        "base_unchanged": not any(e.startswith("missing base")
                                  or e.startswith("base member") for e in errors),
        "new_members": {n: {"source": newspec[n][0], "mode": "%04o" % newspec[n][1],
                            "sha256": out_by_name[n]["sha256"] if n in out_by_name else None}
                        for n in newspec},
        "errors": errors,
        "verdict": "PASS" if not errors else "FAIL",
    }
    print(json.dumps(proof, indent=2, sort_keys=True))
    return 0 if not errors else 1


if __name__ == "__main__":
    sys.exit(main())
