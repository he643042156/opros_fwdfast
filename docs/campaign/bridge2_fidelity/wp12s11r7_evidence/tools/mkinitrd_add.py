#!/usr/bin/env python3
"""Insert new members into an existing newc cpio, keeping every existing
member byte-identical.  New entries are placed immediately before the
TRAILER!!! entry (parent directories must already exist).

Usage: mkinitrd_add.py <src.cpio> <dst.cpio> <name=path> [<name=path> ...]
"""
import sys


def parse(buf):
    off = 0
    members = []
    while off + 110 <= len(buf):
        if buf[off:off + 6] != b"070701":
            break
        hdr = buf[off:off + 110]

        def h(i):
            return int(hdr[6 + i * 8: 6 + i * 8 + 8], 16)

        size = h(6)
        namesize = h(11)
        name = buf[off + 110:off + 110 + namesize].split(b"\x00", 1)[0]
        data_off = (off + 110 + namesize + 3) & ~3
        total = (data_off + size + 3) & ~3
        members.append({"name": name, "off": off, "data_off": data_off,
                        "total": total, "size": size, "hdr": hdr})
        off = total
    return members, off


def newc_entry(ino, name, data, mode=0o100644):
    nb = name.encode() + b"\x00"
    hdr = b"070701"
    hdr += b"%08x" % ino
    hdr += b"%08x" % mode
    hdr += b"00000000"  # uid
    hdr += b"00000000"  # gid
    hdr += b"00000001"  # nlink
    hdr += b"00000000"  # mtime
    hdr += b"%08x" % len(data)
    hdr += b"00000000"  # devmajor
    hdr += b"00000000"  # devminor
    hdr += b"00000000"  # rdevmajor
    hdr += b"00000000"  # rdevminor
    hdr += b"%08x" % len(nb)
    hdr += b"00000000"  # check
    out = bytearray(hdr)
    out += nb
    out += b"\x00" * ((-(110 + len(nb))) % 4)
    out += data
    out += b"\x00" * ((-len(data)) % 4)
    return bytes(out)


def main():
    if len(sys.argv) < 4:
        raise SystemExit(__doc__)
    src, dst = sys.argv[1], sys.argv[2]
    repl = {}
    for a in sys.argv[3:]:
        name, path = a.split("=", 1)
        mode = 0o100644
        if "@" in path:
            path, m = path.rsplit("@", 1)
            mode = 0o100000 | int(m, 8)
        repl[name] = (path, mode)
    buf = open(src, "rb").read()
    members, end = parse(buf)
    if not members or members[-1]["name"] != b"TRAILER!!!":
        raise SystemExit("no TRAILER at end")
    existing = {m["name"].decode() for m in members}
    for name in repl:
        if name in existing:
            raise SystemExit("member already exists: %s" % name)
    trailer = members[-1]
    out = bytearray(buf[:trailer["off"]])
    ino = 900000
    for name, (path, mode) in repl.items():
        data = open(path, "rb").read()
        out += newc_entry(ino, name, data, mode)
        ino += 1
        print("added %s <- %s (%d bytes)" % (name, path, len(data)))
    out += buf[trailer["off"]:end]
    out += buf[end:]
    open(dst, "wb").write(bytes(out))
    print("wrote %s size=%d" % (dst, len(out)))


if __name__ == "__main__":
    main()
