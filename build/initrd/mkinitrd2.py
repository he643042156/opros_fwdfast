#!/usr/bin/env python3
# Build a new cpio by replacing single members of an existing newc archive,
# leaving every other member byte-identical (including its mtime).
#
# Usage: _lag_mkinitrd2.py <src.cpio> <dst.cpio> <name=path> [<name=path> ...]
import sys

NEWC = b"070701"
NUL = b"\x00"


def members(buf):
    """Yield (name, header_offset, data_offset, total_len, mode, size)."""
    off = 0
    n = len(buf)
    while off + 110 <= n:
        if buf[off:off + 6] != NEWC:
            break
        hdr = buf[off:off + 110]

        def h(i):
            return int(hdr[6 + i * 8: 6 + i * 8 + 8], 16)

        size = h(6)
        namesize = h(11)
        name_off = off + 110
        raw = buf[name_off:name_off + namesize]
        name = raw.split(NUL, 1)[0].decode()
        # cpio pads to a 4-byte boundary of the RUNNING file offset, not of
        # the field length, so the header (110) + name length determines the
        # data start.  110 is 2 mod 4, hence the "+2" cases.
        data_off = (name_off + namesize + 3) & ~3
        total = (data_off + size + 3) & ~3
        yield (name, off, data_off, total, h(1), size)
        off = total


def main():
    src, dst = sys.argv[1], sys.argv[2]
    repl = {}
    for a in sys.argv[3:]:
        name, path = a.split("=", 1)
        repl[name] = path

    buf = open(src, "rb").read()
    out = bytearray()
    changed = 0
    last_total = 0
    for (name, hoff, doff, total, mode, size) in members(buf):
        if name in repl:
            data = open(repl[name], "rb").read()
            hdr = bytearray(buf[hoff:hoff + 110])
            hdr[6 + 6 * 8: 6 + 6 * 8 + 8] = b"%08x" % len(data)
            hdr[6 + 12 * 8: 6 + 12 * 8 + 8] = b"00000000"
            out += hdr
            out += buf[hoff + 110: doff]
            out += data
            out += NUL * ((-len(data)) % 4)
            changed += 1
            print("replaced %s: %d -> %d bytes" % (name, size, len(data)))
        else:
            out += buf[hoff:total]
        last_total = total

    out += buf[last_total:]
    open(dst, "wb").write(bytes(out))
    print("wrote %s size=%d changed=%d" % (dst, len(out), changed))


main()
