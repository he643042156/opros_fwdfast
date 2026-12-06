#!/usr/bin/env python3
"""Independent Boot #51 initrd member proof (second implementation).

Compares the Boot #50 production initrd with the Boot #51 initrd and proves:
  * the output member set == base set minus exactly the 5.6.3 reference trees;
  * every retained member is raw-identical (header, name, padding, payload),
    except /init whose header differs only in c_filesize/c_check;
  * /init payload equals the rebuilt compat binary;
  * the result parses to TRAILER!!! with no trailing bytes.

Usage: verify_initrd_boot51.py <base.cpio> <new.cpio> <new-init> <proof.json>
"""
import hashlib
import json
import os
import sys

BASE_SHA = "3383bcd4a9a37e88d4ffe4e3fc2a2bc9728ba645d0ee45e2f84e5eb3dc9624b7"
NEW_SHA = "b6c836f26a597af49a601e7f4e38ef2b03178f33cb7fc7286297e40bc5ecc658"
NEW_INIT_SHA = "a61e2478c6b48bb354b24723f0bb065161e6437ba7da453c04f70261e53eef20"
TRIM = 400


def parse(path):
    data = open(path, "rb").read()
    off, n, out = 0, len(data), []
    while off + 110 <= n:
        hdr = data[off:off + 110]
        if hdr[:6] != b"070701":
            raise SystemExit("bad magic at %d" % off)
        f = [int(hdr[6 + 8 * i:14 + 8 * i], 16) for i in range(13)]
        fsize, namesize = f[6], f[11]
        name = data[off + 110:off + 110 + namesize - 1]
        ds = (off + 110 + namesize + 3) & ~3
        de = ds + fsize
        out.append({"name": name, "hdr": hdr, "fsize": fsize,
                    "payload": data[ds:de], "raw": data[off:de],
                    "raw_pad": data[off:((de + 3) & ~3)]})
        off = (de + 3) & ~3
        if name == b"TRAILER!!!":
            return out, off, data[off:], data
    raise SystemExit("no TRAILER")


def is_563(name):
    return b"/lib/modules/5.6.3" in name or name.endswith(b"/lib/modules/5.6.3")


def h(b):
    return hashlib.sha256(b).hexdigest()


def main():
    base_p, new_p, init_p, out_p = sys.argv[1:5]
    base, bu, btail, braw = parse(base_p)
    new, nu, ntail, nraw = parse(new_p)
    new_init = open(init_p, "rb").read()
    errors = []
    if h(braw) != BASE_SHA:
        errors.append("base sha mismatch")
    if h(nraw) != NEW_SHA:
        errors.append("new sha mismatch")
    if h(new_init) != NEW_INIT_SHA:
        errors.append("new init sha mismatch")
    if bu != len(braw) or nu != len(nraw) or btail != ntail:
        errors.append("trailer/tail mismatch")
    bnames = [e["name"] for e in base]
    nnames = [e["name"] for e in new]
    removed = [e for e in base if is_563(e["name"])]
    kept = [e for e in base if not is_563(e["name"])]
    if len(removed) != TRIM:
        errors.append("removed %d != %d" % (len(removed), TRIM))
    if [e["name"] for e in kept] != nnames:
        errors.append("member order/set mismatch")
    init_replaced = 0
    for a, b in zip(kept, new):
        if a["name"] == b"init":
            if b["payload"] != new_init:
                errors.append("init payload mismatch")
            if a["hdr"][:54] != b["hdr"][:54] or a["hdr"][62:] != b["hdr"][62:]:
                errors.append("init header fields changed")
            init_replaced += 1
        elif a["raw_pad"] != b["raw_pad"]:
            errors.append("member changed: %s" % a["name"].decode())
    proof = {
        "base": {"path": base_p, "sha256": h(braw), "size": len(braw),
                 "members_excl_trailer": len(base) - 1},
        "new": {"path": new_p, "sha256": h(nraw), "size": len(nraw),
                "members_excl_trailer": len(new) - 1},
        "init": {"sha256": h(new_init), "size": len(new_init),
                 "old_size": [e["fsize"] for e in base if e["name"] == b"init"][0],
                 "replaced_once": init_replaced == 1},
        "trim": {"removed_members": len(removed),
                 "removed_payload_bytes": sum(e["fsize"] for e in removed),
                 "removed_names_sha256": h(b"\n".join(
                     sorted(e["name"] for e in removed))),
                 "removed_payload_sha256": h(b"".join(
                     e["payload"] for e in sorted(removed,
                                                  key=lambda x: x["name"])))},
        "size_delta": len(nraw) - len(braw),
        "errors": errors,
        "verdict": "PASS" if not errors else "FAIL",
    }
    json.dump(proof, open(out_p, "w"), indent=2, sort_keys=True)
    print(json.dumps(proof, indent=2, sort_keys=True))
    return 0 if not errors else 1


if __name__ == "__main__":
    sys.exit(main())
