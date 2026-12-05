#!/usr/bin/env python3
"""QEMU-only bridge local-delivery proof for the S-11r3 punt harness.

A raw Ethernet frame (dst = bridge admin MAC, dst IP = bridge IP, UDP to a
guest listener) is injected directly into the guest "lan2" NIC through the
relay control socket.  If the guest's UDP listener receives the marker, the
punt was followed by bridge local delivery in the generic layer.

Positive frame: dst MAC = 02:11:22:33:44:55, dst IP = 192.168.71.1
Negative frame: dst MAC = 02:00:00:00:99:99 (unknown unicast), same IP/UDP
The negative control must NOT be delivered to the bridge IP socket.

This does not exist on the board path (the board injects from its own
stack); it is a QEMU generic-layer check only.
"""
import argparse
import json
import os
import re
import socket
import struct
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from punt_cli import CliSession, dbgsh  # noqa: E402
import punt_harness as H  # noqa: E402


def csum(data):
    if len(data) % 2:
        data += b"\x00"
    s = 0
    for i in range(0, len(data), 2):
        s += (data[i] << 8) | data[i + 1]
    while s >> 16:
        s = (s & 0xffff) + (s >> 16)
    return (~s) & 0xffff


def build_frame(dst_mac, src_mac, src_ip, dst_ip, sport, dport, payload):
    eth = bytes.fromhex(dst_mac.replace(":", "")) + \
        bytes.fromhex(src_mac.replace(":", "")) + b"\x08\x00"
    udp = struct.pack("!HHHH", sport, dport, 8 + len(payload), 0) + payload
    ip = struct.pack("!BBHHHBBH4s4s", 0x45, 0, 20 + len(udp), 0x1234, 0,
                     64, 17, 0, socket.inet_aton(src_ip),
                     socket.inet_aton(dst_ip))
    ip = ip[:10] + struct.pack("!H", csum(ip)) + ip[12:]
    return eth + ip + udp


def ctl_inject(path, frame):
    s = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
    s.settimeout(5)
    s.connect(path)
    s.sendall(json.dumps({"frame_hex": frame.hex()}).encode() + b"\n")
    resp = b""
    while b"\n" not in resp:
        d = s.recv(4096)
        if not d:
            break
        resp += d
    s.close()
    return json.loads(resp.split(b"\n")[0].decode())


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--host", default="127.0.0.1")
    ap.add_argument("--ssh-port", type=int, default=22394)
    ap.add_argument("--dbg-port", type=int, default=22322)
    ap.add_argument("--ctl", default="/tmp/wp12s11r3_punt/relay.ctl")
    ap.add_argument("--out", required=True)
    ap.add_argument("--bridge-name", default="punt-br")
    args = ap.parse_args()
    os.makedirs(args.out, exist_ok=True)
    cli = CliSession(args.host, args.ssh_port).connect()
    res = {"utc": H.utc(), "positive": None, "negative": None}
    try:
        # bridge + addresses, same sequence as the harness
        for cmd in [
            "/ip arp remove [find where comment=s11r3-deliv]",
            "/ip address remove [find where comment=s11r3-deliv]",
            "/interface bridge port remove [find where comment=s11r3-deliv]",
            "/interface bridge remove [find where comment=s11r3-deliv]",
        ]:
            try:
                cli.run(cmd, 20)
            except Exception:
                pass
        cli.run("/interface bridge add name=%s protocol-mode=none auto-mac=no "
                "admin-mac=%s comment=s11r3-deliv" %
                (args.bridge_name, H.BR_MAC), 30)
        cli.run("/interface bridge port add bridge=%s interface=ether2 "
                "comment=s11r3-deliv" % args.bridge_name, 30)
        cli.run("/ip address add address=192.168.71.1/24 interface=%s "
                "comment=s11r3-deliv" % args.bridge_name, 30)
        time.sleep(2.0)
        # UDP listener on the bridge IP
        dbgsh(args.host, args.dbg_port,
              "rm -f /tmp/punt_delivery.out; busybox setsid busybox nc -u -l "
              "-p 5555 -s 192.168.71.1 > /tmp/punt_delivery.out 2>&1 "
              "< /dev/null & echo LPID=$!; sleep 0.5; "
              "busybox ps | busybox grep '[n]c -u -l'; echo LISTEN_DONE", 15)
        time.sleep(0.5)

        def counters():
            txt, _ = dbgsh(args.host, args.dbg_port,
                           "for n in eth0 br0; do echo $n.rx=$(cat "
                           "/sys/class/net/$n/statistics/rx_packets 2>/dev/null); "
                           "done; echo DONE", 15)
            d = {}
            for ln in (txt or "").split("\n"):
                ln = re.sub(r"^(~ #\s*)+", "", ln.strip())
                if "=" in ln:
                    k, v = ln.split("=", 1)
                    if v.strip().isdigit():
                        d[k.strip()] = int(v.strip())
            return d

        def recv_out():
            txt, _ = dbgsh(args.host, args.dbg_port,
                           "cat /tmp/punt_delivery.out 2>/dev/null | "
                           "busybox head -c 200; echo; echo OUT_DONE", 15)
            return txt or ""

        pos = build_frame(H.BR_MAC, "02:aa:bb:cc:dd:ee", H.SRC_IP,
                          "192.168.71.1", 40000, 5555,
                          b"PUNTDELIVERY-S11R3")
        neg = build_frame("02:00:00:00:99:99", "02:aa:bb:cc:dd:ef",
                          H.SRC_IP, "192.168.71.1", 40000, 5555,
                          b"PUNTDELIVERY-NEG")
        c0 = counters()
        r1 = ctl_inject(args.ctl, pos)
        time.sleep(1.0)
        c1 = counters()
        out1 = recv_out()
        res["positive"] = {"ctl": r1, "before": c0, "after": c1,
                           "netdev_delta": {k: c1.get(k, 0) - c0.get(k, 0)
                                            for k in c1},
                           "listener_out": out1,
                           "delivered": "PUNTDELIVERY-S11R3" in out1,
                           "frame_len": len(pos),
                           "frame_hex": pos.hex()}
        dbgsh(args.host, args.dbg_port,
              "rm -f /tmp/punt_delivery.out; echo CLR", 10)
        c2 = counters()
        r2 = ctl_inject(args.ctl, neg)
        time.sleep(1.0)
        c3 = counters()
        out2 = recv_out()
        res["negative"] = {"ctl": r2, "before": c2, "after": c3,
                           "netdev_delta": {k: c3.get(k, 0) - c2.get(k, 0)
                                            for k in c3},
                           "listener_out": out2,
                           "delivered": "PUNTDELIVERY-NEG" in out2,
                           "frame_len": len(neg),
                           "frame_hex": neg.hex()}
        res["ok"] = bool(res["positive"]["delivered"]) and \
            not res["negative"]["delivered"]
    finally:
        try:
            dbgsh(args.host, args.dbg_port,
                  "busybox pkill -f 'nc -u -l -p 5555' 2>/dev/null; echo KILLED",
                  10)
        except Exception:
            pass
        for cmd in [
            "/ip arp remove [find where comment=s11r3-deliv]",
            "/ip address remove [find where comment=s11r3-deliv]",
            "/interface bridge port remove [find where comment=s11r3-deliv]",
            "/interface bridge remove [find where comment=s11r3-deliv]",
        ]:
            try:
                cli.run(cmd, 20)
            except Exception:
                pass
        cli.close()
        with open(os.path.join(args.out, "delivery_result.json"), "w",
                  encoding="utf-8") as f:
            json.dump(res, f, indent=1, ensure_ascii=False)
    print(json.dumps(res, indent=1, ensure_ascii=False))
    return 0 if res.get("ok") else 1


if __name__ == "__main__":
    sys.exit(main())
