#!/usr/bin/env python3
"""wp12l E1: official 7.26beta7 arm64 NPK/tail-container probe + Image726
identity verification. Read-only on official artifacts; outputs under
m3/artifacts/npk726/."""
import hashlib, lzma, os, struct, sys, zlib

NPK = "/home/free/xg-040g-md/fwdfast_rea/work/routeros-7.26beta7-arm64.npk"
IMG = "/home/free/xg-ros/qemu-xg/m3/artifacts/Image726"
OUT = "/home/free/xg-ros/qemu-xg/m3/artifacts/npk726"
os.makedirs(OUT, exist_ok=True)
b = open(NPK, "rb").read()
print("NPK size", len(b), "sha256", hashlib.sha256(b).hexdigest())
sq = 0x1000
used = struct.unpack("<Q", b[sq+0x28:sq+0x30])[0]
END = sq + used
tr = b[END:]
print("squashfs used", used, "end 0x%x trailer %d" % (END, len(b)-END))

best = None
for i in range(len(tr) - 2):
    if tr[i] == 0x78 and tr[i+1] in (0x01, 0x9c, 0xda, 0x5e):
        try:
            d = zlib.decompressobj(); out = d.decompress(tr[i:]) + d.flush()
            if len(out) > 100000: best = (i, out); break
        except Exception: continue
if not best: sys.exit("no zlib")
zoff, blob = best
print("zlib trailer off 0x%x file off 0x%x decompressed %d sha256 %s" %
      (zoff, END+zoff, len(blob), hashlib.sha256(blob).hexdigest()))
open(os.path.join(OUT, "CntZlibDecompressedData.bin"), "wb").write(blob)

MAGIC = 0x071a6207
def walk(blob):
    off = 0; ents = []
    while off + 30 <= len(blob):
        mode, z0, mt1, magic, mt2, z1, size, nlen = struct.unpack_from("<7IH", blob, off)
        if magic != MAGIC or nlen == 0 or nlen > 256 or off + 30 + nlen > len(blob):
            break
        name = blob[off+30:off+30+nlen].decode("latin1")
        doff = off + 30 + nlen
        if doff + size > len(blob): break
        ents.append((name, mode, size, doff))
        off = doff + size
    return ents, off
ents, consumed = walk(blob)
print("archive entries (%d, consumed %d/%d):" % (len(ents), consumed, len(blob)))
for name, mode, size, off in ents:
    print("  %08o %10d  %s" % (mode, size, name))
    if name == "boot/kernel":
        stub = blob[off:off+size]
        open(os.path.join(OUT, "boot_kernel_stub.elf"), "wb").write(stub)
        e_shoff = struct.unpack_from("<Q", stub, 0x28)[0]
        e_shentsize = struct.unpack_from("<H", stub, 0x3a)[0]
        e_shnum = struct.unpack_from("<H", stub, 0x3c)[0]
        e_shstrndx = struct.unpack_from("<H", stub, 0x3e)[0]
        def sh(i):
            o = e_shoff + i*e_shentsize
            return struct.unpack_from("<IIQQQQ", stub, o)
        st = sh(e_shstrndx)[4]
        def nm(i):
            no = sh(i)[0]; s = stub[st+no:]; return s[:s.index(b"\0")].decode()
        print("  stub sections:")
        for i in range(e_shnum):
            no, typ, flags, addr, offset, size_ = sh(i)
            print("    %-18s type %d addr 0x%x off 0x%x size %d" % (nm(i), typ, addr, offset, size_))
            if nm(i) == ".initrd":
                raw = stub[offset:offset+size_]
                open(os.path.join(OUT, "boot_kernel_initrd.xz"), "wb").write(raw)
                try:
                    dec = lzma.LZMADecompressor(format=lzma.FORMAT_XZ).decompress(raw)
                except Exception as e:
                    print("    initrd xz decompress failed:", e); continue
                open(os.path.join(OUT, "kernel_from_npk"), "wb").write(dec)
                print("    kernel_from_npk len", len(dec), "sha256", hashlib.sha256(dec).hexdigest())

img = open(IMG, "rb").read()
print("Image726 len", len(img), "sha256", hashlib.sha256(img).hexdigest())
p = os.path.join(OUT, "kernel_from_npk")
if os.path.exists(p):
    kn = open(p, "rb").read()
    if kn == img: print("VERDICT: Image726 == NPK-extracted kernel (MATCH)")
    else:
        n = min(len(kn), len(img)); diff = [i for i in range(n) if kn[i] != img[i]]
        print("VERDICT: DIFF sizes %d/%d ndiff %d first %s" %
              (len(kn), len(img), len(diff), hex(diff[0]) if diff else "none"))
i = img.find(b"070701")
print("kernel builtin cpio at", hex(i) if i >= 0 else -1, "trailer at",
      hex(img.find(b"TRAILER!!!", i)) if i >= 0 else -1)
