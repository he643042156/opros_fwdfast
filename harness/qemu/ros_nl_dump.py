#!/usr/bin/env python3
"""Upload/run/retrieve ro_nl_dump in the QEMU guest over dbgsh (TCP 2222).

ro_nl_dump is the project's aarch64 netlink dump tool used on the board to
validate the vendor xtables registrations (MARK rev2/rev3).  The guest
busybox provides base64/gunzip/sha256sum, so the gz is shipped as base64
chunks through the compat shell.

Usage: ros_nl_dump.py upload|run TAG|get TAG|all TAG
"""
import base64
import hashlib
import os
import re
import sys

sys.path.insert(0, "/home/free/xg-ros/qemu-xg")
import ros_dbgsh  # noqa: E402

GZ = ("/home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod/"
      "realdevice_merge/staging/wp12/board5_diag/tools/ro_nl_dump.gz")
EXPECT_GZ = "64c21ccd9a766f7003cf10e2b7600972c59eb5c91b16d4b0736f6fe86ef509ef"
EXPECT_BIN = "d0e83db6d2abacf272a2fc326dcfa0b55701bf414b817d36c82ba3d7d514abb2"
CHUNK = 3000
KEEP = ("LINK", "QDISC", "CLASS", "FILTER", "IPT", "RO_NL_DUMP")


def upload():
    data = open(GZ, "rb").read()
    if hashlib.sha256(data).hexdigest() != EXPECT_GZ:
        raise SystemExit("local gz hash mismatch")
    b64 = base64.b64encode(data).decode()
    print(ros_dbgsh.run("rm -f /tmp/ro_nl_dump.b64 /tmp/ro_nl_dump "
                        "/tmp/ro_nl_dump*.out"))
    n = 0
    for i in range(0, len(b64), CHUNK):
        part = b64[i:i + CHUNK]
        print(ros_dbgsh.run("printf '%%s' '%s' >> /tmp/ro_nl_dump.b64" % part))
        n += 1
    out = ros_dbgsh.run(
        "busybox base64 -d /tmp/ro_nl_dump.b64 | busybox gunzip "
        "> /tmp/ro_nl_dump; chmod 755 /tmp/ro_nl_dump; "
        "ls -l /tmp/ro_nl_dump; busybox sha256sum /tmp/ro_nl_dump", timeout=60)
    print(out)
    ok = EXPECT_BIN in out
    print("UPLOAD_CHUNKS=%d UPLOAD_OK=%s" % (n, ok))
    return 0 if ok else 1


def run(tag):
    out = ros_dbgsh.run(
        "/tmp/ro_nl_dump > /tmp/ro_nl_dump_%s.out 2>&1; echo RC=$?; "
        "wc -c /tmp/ro_nl_dump_%s.out; busybox sha256sum "
        "/tmp/ro_nl_dump_%s.out" % (tag, tag, tag), timeout=90)
    print(out)
    return 0


def get(tag, out_path=None):
    out = ros_dbgsh.run("cat /tmp/ro_nl_dump_%s.out" % tag, timeout=120)
    lines = []
    for ln in out.split("\n"):
        st = ln.strip()
        if not st:
            continue
        if any(st.startswith(k) for k in KEEP) or st.startswith("RO_NL_DUMP"):
            lines.append(st)
    body = "\n".join(lines) + "\n"
    if out_path:
        open(out_path, "w").write(body)
    print(body)
    marks = [l for l in lines if "MARK" in l]
    print("MARK_LINES=%d" % len(marks))
    return 0


if __name__ == "__main__":
    cmd = sys.argv[1]
    tag = sys.argv[2] if len(sys.argv) > 2 else "qemu"
    if cmd == "upload":
        sys.exit(upload())
    if cmd == "run":
        sys.exit(run(tag))
    if cmd == "get":
        sys.exit(get(tag, sys.argv[3] if len(sys.argv) > 3 else None))
    if cmd == "all":
        rc = upload()
        if rc:
            sys.exit(rc)
        rc = run(tag)
        if rc:
            sys.exit(rc)
        sys.exit(get(tag, sys.argv[3] if len(sys.argv) > 3 else None))
    raise SystemExit("usage: ros_nl_dump.py upload|run TAG|get TAG|all TAG [out]")
