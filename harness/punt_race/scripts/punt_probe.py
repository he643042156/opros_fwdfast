#!/usr/bin/env python3
"""Environment probe for the S-11r3 punt harness QEMU baseline.

Read-only except for one create/destroy of the harness bridge object.
Run with SSHPASS in the environment (source the lab rosenv.sh).
"""
import json
import os
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from punt_cli import CliSession, dbgsh  # noqa: E402

HOST = os.environ.get("PUNT_HOST", "127.0.0.1")
SSH_PORT = int(os.environ.get("PUNT_SSH_PORT", "22394"))
DBG_PORT = int(os.environ.get("PUNT_DBG_PORT", "22322"))
BR = "pb-test"
BR_MAC = "02:11:22:33:44:55"


def main():
    c = CliSession(HOST, SSH_PORT).connect()
    out = {}
    try:
        out["identity"] = c.run("/system identity print")
        out["interfaces"] = c.run("/interface print detail")
        out["ethernet"] = c.run("/interface ethernet print detail")
        out["kernel_links"], _ = dbgsh(HOST, DBG_PORT,
                                       "ls /sys/class/net; echo ---; "
                                       "ip -4 addr show; echo ---; "
                                       "cat /sys/kernel/fp_bridge_counter; "
                                       "cat /sys/kernel/fp_bridge_active; "
                                       "ls /sys/kernel/debug 2>&1")
        # pick the bridge port by MAC 52:54:00:12:35:12 (QEMU l2 NIC)
        port = None
        for line in (out["ethernet"] or "").split("\n"):
            if "52:54:00:12:35:12" in line:
                port = "ether2"
        out["port_guess"] = port or "ether2"

        for _ in range(3):
            try:
                c.run("/interface bridge add name=%s protocol-mode=none "
                      "auto-mac=no admin-mac=%s comment=punt-probe" %
                      (BR, BR_MAC), timeout=30)
                break
            except Exception:  # noqa: BLE001
                time.sleep(1)
        c.run("/interface bridge port add bridge=%s interface=%s "
              "comment=punt-probe" % (BR, out["port_guess"]), timeout=30)
        c.run("/ip address add address=192.168.71.1/24 interface=%s "
              "comment=punt-probe" % BR, timeout=30)
        c.run("/ip address add address=192.168.72.1/24 interface=ether1 "
              "comment=punt-probe", timeout=30)
        c.run("/ip arp add address=192.168.72.9 mac-address=%s "
              "interface=ether1 comment=punt-probe" % BR_MAC, timeout=30)
        time.sleep(3)
        out["bridge"] = c.run("/interface bridge print detail where name=%s" % BR)
        out["port"] = c.run("/interface bridge port print detail where bridge=%s" % BR)
        out["addr"] = c.run("/ip address print detail where comment=punt-probe")
        out["arp"] = c.run("/ip arp print detail where comment=punt-probe")
        out["kernel_state"], _ = dbgsh(
            HOST, DBG_PORT,
            "ls -d /sys/class/net/br* 2>/dev/null; for d in /sys/class/net/br*; "
            "do echo DEV=$d; cat $d/address; cat $d/statistics/rx_packets; "
            "done; echo ---; ip link show | grep -E 'br|eth'; echo ---; "
            "cat /sys/kernel/fp_bridge_counter")
        # one injection attempt (busybox nc)
        out["inject"], _ = dbgsh(
            HOST, DBG_PORT,
            "busybox dd if=/dev/zero bs=64 count=1 2>/dev/null | "
            "busybox timeout 8 busybox nc -u -w 2 -s 192.168.72.1 "
            "192.168.72.9 5233; echo UDP_RC=$?")
        time.sleep(1)
        out["after"], _ = dbgsh(
            HOST, DBG_PORT,
            "for n in eth0 eth1 eth2; do echo $n.rx=$(cat "
            "/sys/class/net/$n/statistics/rx_packets 2>/dev/null) "
            "$n.tx=$(cat /sys/class/net/$n/statistics/tx_packets "
            "2>/dev/null); done; echo ---; "
            "cat /sys/kernel/fp_bridge_counter")
        out["relay_stats"] = open("/tmp/wp12s11r3_punt/relay.stats.json",
                                  encoding="utf-8").read() \
            if os.path.exists("/tmp/wp12s11r3_punt/relay.stats.json") else ""
    finally:
        for cmd in ("/ip arp remove [find where comment=punt-probe]",
                    "/ip address remove [find where comment=punt-probe]",
                    "/interface bridge port remove [find where "
                    "comment=punt-probe]",
                    "/interface bridge remove [find where comment=punt-probe]"):
            try:
                c.run(cmd, timeout=25)
            except Exception:  # noqa: BLE001
                pass
        c.close()
    print(json.dumps(out, indent=1, ensure_ascii=False))


if __name__ == "__main__":
    main()
