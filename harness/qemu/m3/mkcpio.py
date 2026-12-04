#!/usr/bin/env python3
"""wp12l: minimal newc cpio builder (supports device nodes without root).
Usage: mkcpio.py OUT.cpio SPEC...
SPEC: "file:HOSTPATH:INODEPATH[|mode]" or "dev:INODEPATH:MAJ:MIN:MODE" or
      "dir:INODEPATH:MODE" or "sym:INODEPATH:TARGET"."""
import os, stat, sys, time

def entry(name, mode, data=b"", rdev=(0,0)):
    namez = name.encode() + b"\0"
    fields = [0, mode, 0, 0, 1, int(time.time()), len(data), 0, 0, rdev[0], rdev[1], len(namez), 0]
    hdr = b"070701" + b"".join(b"%08x" % f for f in fields)
    out = hdr + namez
    out += b"\0" * ((4 - len(out) % 4) % 4)
    out += data
    out += b"\0" * ((4 - len(data) % 4) % 4)
    return out

def main():
    out = sys.argv[1]; buf = b""
    for spec in sys.argv[2:]:
        parts = spec.split(":")
        kind = parts[0]
        if kind == "file":
            path, ino = parts[1], parts[2]
            mode = int(parts[3], 8) if len(parts) > 3 else (0o100755 if os.access(path, os.X_OK) else 0o100644)
            buf += entry(ino, mode, open(path, "rb").read())
        elif kind == "dir":
            ino = parts[1]; mode = int(parts[2], 8) if len(parts) > 2 else 0o040755
            buf += entry(ino, mode | 0o040000)
        elif kind == "dev":
            ino, maj, mn = parts[1], int(parts[2]), int(parts[3])
            mode = int(parts[4], 8) if len(parts) > 4 else 0o020600
            buf += entry(ino, stat.S_IFCHR | mode, b"", (maj, mn))
        elif kind == "sym":
            ino, target = parts[1], parts[2]
            buf += entry(ino, 0o120777, target.encode())
        else:
            sys.exit("bad spec " + spec)
    buf += entry("TRAILER!!!", 0)
    open(out, "wb").write(buf)
    print("wrote", out, len(buf), "bytes")

main()
