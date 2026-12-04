#!/usr/bin/env python3
"""Run a command in the guest's compat debug shell (ros.dbgsh, TCP 2222).

The shell is a plain line-based shell (busybox ash) behind QEMU slirp
hostfwd.  Commands are wrapped in D_BEGIN/D_END markers so the output can be
extracted reliably.

Usage: ros_dbgsh.py "cmd1" ["cmd2" ...]
Env:   DBG_HOST (127.0.0.1), DBG_PORT (12222), DBG_TIMEOUT (30)
"""
import os
import re
import socket
import sys
import time

HOST = os.environ.get("DBG_HOST", "127.0.0.1")
PORT = int(os.environ.get("DBG_PORT", "12222"))
TIMEOUT = float(os.environ.get("DBG_TIMEOUT", "30"))

ANSI = re.compile(rb"\x1b\[[0-9;?]*[A-Za-z]|\x1b[()][A-Za-z0-9]|\x1b[=>]")


def run(cmd, timeout=TIMEOUT):
    s = socket.create_connection((HOST, PORT), timeout=5)
    s.settimeout(0.5)
    try:
        s.recv(4096)
    except OSError:
        pass
    time.sleep(0.3)
    s.sendall(("echo D_BEGIN\n" + cmd + "\necho D_END\n").encode())
    out = b""
    end = time.time() + timeout
    while time.time() < end:
        try:
            d = s.recv(65536)
            if not d:
                break
            out += d
            if b"D_END" in out:
                break
        except socket.timeout:
            continue
        except OSError:
            break
    s.close()
    text = ANSI.sub(b"", out).decode(errors="replace")
    lines = []
    for ln in text.replace("\r", "").split("\n"):
        st = ln.strip()
        if re.match(r"^(~ #\s*)?(echo )?D_(BEGIN|END)\s*$", st):
            continue
        if st in ("~ #", "") or "can't access tty" in st:
            continue
        lines.append(ln.rstrip())
    return "\n".join(lines)


def main():
    for cmd in sys.argv[1:]:
        print("==== %s" % cmd)
        print(run(cmd))


if __name__ == "__main__":
    main()
