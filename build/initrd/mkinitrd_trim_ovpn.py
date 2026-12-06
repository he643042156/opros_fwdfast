#!/usr/bin/env python3
"""wp12s11r12: byte-faithful newc cpio edit.

  * replace the /init member payload with a rebuilt compat init binary
    (only filesize/checksum fields change in its header; mode/uid/gid/mtime,
    name and the entry order stay untouched);
  * remove every member of the never-loaded 5.6.3 reference module trees
    (name contains "/lib/modules/5.6.3" or ends with "/lib/modules/5.6.3");
  * every other member is copied raw from the source archive (header,
    padding and payload), so the result is byte-identical for those members;
  * assertions: source sha256 matches the expected Boot #50 initrd, target
    counts are exact, removed set is exactly the 5.6.3 tree, kept raw bytes
    are identical, output parses cleanly to the trailer.

Usage: mkinitrd_trim_ovpn.py <src.cpio> <dst.cpio> <new-init> <proof.json>
"""
import hashlib
import json
import os
import sys

SRC_SHA = "3383bcd4a9a37e88d4ffe4e3fc2a2bc9728ba645d0ee45e2f84e5eb3dc9624b7"
SRC_SIZE = 120927380
SRC_MEMBERS = 1578
EXPECT_TRIM = 400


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
        entries.append({
            "hdr": hdr, "name": name, "fsize": fsize, "mode": mode,
            "payload": data[data_start:data_end],
            "raw": data[off:data_end],
            "raw_with_pad": data[off:((data_end + 3) & ~3)],
        })
        off = (data_end + 3) & ~3
        if name == b"TRAILER!!!":
            return entries, off, data[off:]
    raise SystemExit("no TRAILER!!!")


def is_563(name):
    return b"/lib/modules/5.6.3" in name or name.endswith(b"/lib/modules/5.6.3")


def main():
    src_path, dst_path, init_path, proof_path = sys.argv[1:5]
    src = open(src_path, "rb").read()
    src_sha = hashlib.sha256(src).hexdigest()
    if src_sha != SRC_SHA:
        raise SystemExit("source sha mismatch: %s" % src_sha)
    if len(src) != SRC_SIZE:
        raise SystemExit("source size mismatch: %d" % len(src))
    new_init = open(init_path, "rb").read()

    entries, used, tail = parse(src)
    if used != len(src):
        raise SystemExit("trailing bytes after TRAILER: %d" % (len(src) - used))
    names = [e["name"] for e in entries]
    if len(entries) != SRC_MEMBERS + 1:
        raise SystemExit("member count %d != expected %d" %
                         (len(entries), SRC_MEMBERS + 1))
    if names.count(b"init") != 1:
        raise SystemExit("no unique /init member")

    keep, drop = [], []
    for e in entries:
        (drop if is_563(e["name"]) else keep).append(e)
    if len(drop) != EXPECT_TRIM:
        raise SystemExit("5.6.3 trim count %d != expected %d" %
                         (len(drop), EXPECT_TRIM))
    if len(keep) != SRC_MEMBERS - EXPECT_TRIM + 1:
        raise SystemExit("keep count %d" % len(keep))
    if sum(e["fsize"] for e in drop) != 11111437:
        raise SystemExit("5.6.3 payload bytes %d != 11111437" %
                         sum(e["fsize"] for e in drop))

    out = bytearray()
    replaced = 0
    for e in keep:
        if e["name"] == b"init":
            hdr = bytearray(e["hdr"])
            hdr[54:62] = b"%08x" % len(new_init)  # c_filesize field
            hdr[102:110] = b"00000000"            # c_check
            out += bytes(hdr)
            out += e["name"] + b"\0"
            while len(out) & 3:
                out += b"\0"
            out += new_init
            while len(out) & 3:
                out += b"\0"
            replaced += 1
        else:
            out += e["raw_with_pad"]
    out += tail

    # --- self checks ---------------------------------------------------
    entries2, used2, tail2 = parse(bytes(out))
    if used2 != len(out) or tail2 != tail:
        raise SystemExit("output trailer mismatch")
    if len(entries2) != SRC_MEMBERS - EXPECT_TRIM + 1:
        raise SystemExit("output member count %d" % len(entries2))
    kept_src = [e for e in entries if not is_563(e["name"])]
    if len(kept_src) != len(entries2):
        raise SystemExit("kept/out count mismatch")
    changed = 0
    for a, b in zip(kept_src, entries2):
        if a["name"] != b["name"]:
            raise SystemExit("name order changed: %r %r" % (a["name"], b["name"]))
        if a["name"] == b"init":
            if b["payload"] != new_init:
                raise SystemExit("init payload not replaced")
            if b["hdr"][:54] != a["hdr"][:54] or b["hdr"][62:] != a["hdr"][62:]:
                raise SystemExit("init header fields changed")
            if b["mode"] != a["mode"]:
                raise SystemExit("init mode changed")
            changed += 1
        elif a["raw_with_pad"] != b["raw_with_pad"]:
            raise SystemExit("kept member changed: %r" % a["name"])
    if changed != 1:
        raise SystemExit("init replacement not unique")
    if any(is_563(e["name"]) for e in entries2):
        raise SystemExit("5.6.3 member survived")

    open(dst_path, "wb").write(bytes(out))
    proof = {
        "source": {"path": src_path, "sha256": src_sha, "size": len(src),
                   "members": SRC_MEMBERS},
        "output": {"path": dst_path,
                   "sha256": hashlib.sha256(bytes(out)).hexdigest(),
                   "size": len(out), "members": len(entries2)},
        "init_replacement": {
            "path": init_path, "sha256": hashlib.sha256(new_init).hexdigest(),
            "size": len(new_init), "old_size": entries[names.index(b"init")]["fsize"],
        },
        "trim_5_6_3": {
            "removed_members": len(drop),
            "removed_payload_bytes": sum(e["fsize"] for e in drop),
            "removed_names": sorted(e["name"].decode() for e in drop),
            "removed_names_sha256": hashlib.sha256(
                "\n".join(sorted(e["name"].decode() for e in drop)).encode()
            ).hexdigest(),
            "removed_payload_sha256": hashlib.sha256(
                b"".join(e["payload"] for e in sorted(drop, key=lambda x: x["name"]))
            ).hexdigest(),
        },
        "size_delta": len(out) - len(src),
        "kept_members_raw_identical": True,
        "verdict": "PASS",
    }
    json.dump(proof, open(proof_path, "w"), indent=2, sort_keys=True)
    print(json.dumps({k: proof[k] for k in
                      ("source", "output", "init_replacement", "size_delta",
                       "verdict")}, indent=2, sort_keys=True))
    print("trim removed %d members / %d payload bytes" %
          (len(drop), sum(e["fsize"] for e in drop)))


if __name__ == "__main__":
    main()
