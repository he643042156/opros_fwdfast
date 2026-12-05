#!/usr/bin/env python3
"""QEMU smoke: exact Boot #46 bridge sequence + repeated 1-frame injections."""
import os
import re
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from punt_cli import CliSession, dbgsh  # noqa: E402

HOST = os.environ.get("PUNT_HOST", "127.0.0.1")
SSH_PORT = int(os.environ.get("PUNT_SSH_PORT", "22394"))
DBG_PORT = int(os.environ.get("PUNT_DBG_PORT", "22322"))
BR = "pb-smoke"
BR_MAC = "02:11:22:33:44:55"


def ctr():
    cmd = ("for n in eth0 eth1 eth2 br0; do echo $n.rx=$(cat "
           "/sys/class/net/$n/statistics/rx_packets 2>/dev/null) "
           "$n.tx=$(cat /sys/class/net/$n/statistics/tx_packets 2>/dev/null); "
           "done; echo FDB; bridge fdb show br br0 2>/dev/null | busybox head -20; "
           "echo FP; cat /sys/kernel/fp_bridge_counter; "
           "cat /sys/kernel/fp_bridge_active")
    txt, _ = dbgsh(HOST, DBG_PORT, cmd, timeout=20)
    d = {}
    for m in re.finditer(r"([\w.]+)\.(rx|tx)=(\d+)", txt or ""):
        d[m.group(1) + "." + m.group(2)] = int(m.group(3))
    d["fdb"] = "\n".join((txt or "").split("FDB")[1:])[:600] \
        if "FDB" in (txt or "") else ""
    return d, txt


def inject():
    return dbgsh(HOST, DBG_PORT,
                 "busybox dd if=/dev/zero bs=64 count=1 2>/dev/null | "
                 "busybox timeout 8 busybox nc -u -w 2 -s 192.168.72.1 "
                 "192.168.72.9 5233; echo UDP_RC=$?", timeout=15)


def main():
    c = CliSession(HOST, SSH_PORT).connect()
    try:
        for cmd in (
            "/ip arp remove [find where comment=punt-smoke]",
            "/ip address remove [find where comment=punt-smoke]",
            "/interface bridge port remove [find where comment=punt-smoke]",
            "/interface bridge remove [find where comment=punt-smoke]",
        ):
            try:
                c.run(cmd, timeout=25)
            except Exception:
                pass
        c.run("/interface bridge add name=%s protocol-mode=none auto-mac=no "
              "admin-mac=%s comment=punt-smoke" % (BR, BR_MAC), timeout=30)
        c.run("/interface bridge port add bridge=%s interface=ether2 "
              "comment=punt-smoke" % BR, timeout=30)
        c.run("/ip address add address=192.168.71.1/24 interface=%s "
              "comment=punt-smoke" % BR, timeout=30)
        c.run("/ip address add address=192.168.72.1/24 interface=ether1 "
              "comment=punt-smoke", timeout=30)
        c.run("/ip arp add address=192.168.72.9 mac-address=%s "
              "interface=ether1 comment=punt-smoke" % BR_MAC, timeout=30)
        time.sleep(3)
        print(c.run("/interface bridge print detail where name=%s" % BR))
        print(c.run("/interface bridge port print detail where bridge=%s" % BR))
        prev, _ = ctr()
        print("PRE", {k: v for k, v in prev.items() if k != "fdb"})
        for i in range(4):
            out, _ = inject()
            time.sleep(1.0)
            cur, raw = ctr()
            delta = {k: cur.get(k, 0) - prev.get(k, 0)
                     for k in cur if isinstance(cur.get(k), int)}
            print("ITER", i, "delta", delta)
            print("RAW", raw)
            prev = cur
    finally:
        for cmd in ("/ip arp remove [find where comment=punt-smoke]",
                    "/ip address remove [find where comment=punt-smoke]",
                    "/interface bridge port remove [find where "
                    "comment=punt-smoke]",
                    "/interface bridge remove [find where comment=punt-smoke]"):
            try:
                c.run(cmd, timeout=25)
            except Exception:
                pass
        c.close()


if __name__ == "__main__":
    main()
