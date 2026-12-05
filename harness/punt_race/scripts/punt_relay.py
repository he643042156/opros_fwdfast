#!/usr/bin/env python3
"""S-11r3 CPU-punt race harness: userspace L2 relay with exact counters.

Topology (QEMU mechanics validation):
    guest NIC "l3"  ---connect-->  relay port A
    guest NIC "l2"  <--connect---  relay port B
    relay forwards A->B only frames whose destination MAC matches
    --filter-dst (default: the bridge admin MAC).  This emulates the
    Boot #46 lan3 -> short -> lan2 injection path at L2 without a switch.

The QEMU socket netdev wire format is: 4-byte big-endian length + frame.
Counters are published atomically to --stats as JSON so the statistical
harness can take per-frame deltas without touching the guest.

No board access; no kernel module; host-side only.
"""
import argparse
import json
import os
import select
import signal
import socket
import struct
import sys
import time


def mac(b):
    return ":".join("%02x" % x for x in b)


class Pcap:
    def __init__(self, path):
        self.f = open(path, "wb")
        # pcap global header, linktype 1 (Ethernet)
        self.f.write(struct.pack("<IHHiIII", 0xa1b2c3d4, 2, 4, 0, 0,
                                 65535, 1))
        self.f.flush()

    def write(self, frame):
        ts = time.time()
        sec = int(ts)
        usec = int((ts - sec) * 1e6)
        self.f.write(struct.pack("<IIII", sec, usec, len(frame), len(frame)))
        self.f.write(frame)
        self.f.flush()


def recv_frames(buf):
    """Extract complete QEMU socket frames from a bytearray."""
    out = []
    while len(buf) >= 4:
        ln = struct.unpack("!I", buf[:4])[0]
        if ln > 65535:
            raise ValueError("frame length %d out of range" % ln)
        if len(buf) < 4 + ln:
            break
        out.append(bytes(buf[4:4 + ln]))
        del buf[:4 + ln]
    return out


class End:
    def __init__(self, name, sock):
        self.name = name
        self.sock = sock
        self.buf = bytearray()
        self.bytes_in = 0
        self.frames_in = 0


def atomic_json(path, obj):
    tmp = path + ".tmp"
    with open(tmp, "w", encoding="utf-8") as f:
        json.dump(obj, f, indent=1, sort_keys=True)
        f.write("\n")
    os.replace(tmp, path)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--host", default="127.0.0.1")
    ap.add_argument("--a-port", type=int, required=True)
    ap.add_argument("--b-port", type=int, required=True)
    ap.add_argument("--log", required=True)
    ap.add_argument("--pcap", default="")
    ap.add_argument("--stats", required=True)
    ap.add_argument("--ready-file", default="")
    ap.add_argument("--filter-dst", default="02:11:22:33:44:55",
                    help="forward only frames to this MAC; empty = all")
    ap.add_argument("--ctl", default="",
                    help="UNIX stream socket for raw frame injection "
                         "(QEMU delivery proof)")
    ap.add_argument("--drop-match", action="store_true",
                    help="negative control: count matching A frames but do "
                         "not forward them into B")
    args = ap.parse_args()

    filt = bytes(int(x, 16) for x in args.filter_dst.split(":")) \
        if args.filter_dst else None
    log = open(args.log, "a", buffering=1)
    pcap = Pcap(args.pcap) if args.pcap else None
    stop = {"v": False}

    def on_sig(signum, frame):
        stop["v"] = True

    signal.signal(signal.SIGTERM, on_sig)
    signal.signal(signal.SIGINT, on_sig)

    def say(msg):
        log.write("%.6f %s\n" % (time.time(), msg))

    listeners = {}
    for name, port in (("A", args.a_port), ("B", args.b_port)):
        s = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
        s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        s.bind((args.host, port))
        s.listen(1)
        listeners[name] = s
        say("LISTENING %s %s:%d" % (name, args.host, port))

    stats = {
        # A.frames = frames received FROM the guest "lan3" NIC
        # B.frames = frames received FROM the guest "lan2" NIC (bridge tx)
        # B.injected = frames the relay wrote INTO the guest "lan2" NIC
        "A": {"frames": 0, "bytes": 0, "match": 0},
        "B": {"frames": 0, "bytes": 0, "injected": 0},
        "fwd": {"frames": 0, "bytes": 0},
        "inject": {"frames": 0, "bytes": 0},
        "dropped": {"frames": 0, "bytes": 0},
        "last": [],
        "start": time.time(),
    }
    atomic_json(args.stats, stats)
    if args.ready_file:
        with open(args.ready_file, "w", encoding="utf-8") as f:
            f.write("ready %d %d\n" % (args.a_port, args.b_port))

    ctl_listener = None
    ctl_conns = []
    if args.ctl:
        os.makedirs(os.path.dirname(args.ctl) or ".", exist_ok=True)
        try:
            os.unlink(args.ctl)
        except OSError:
            pass
        ctl_listener = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
        ctl_listener.bind(args.ctl)
        ctl_listener.listen(4)
        say("CTL %s" % args.ctl)

    def handle_ctl(conn):
        try:
            conn.settimeout(1.0)
            data = b""
            while b"\n" not in data and len(data) < 100000:
                d = conn.recv(65536)
                if not d:
                    break
                data += d
            req = json.loads(data.split(b"\n")[0].decode())
            frame = bytes.fromhex(req["frame_hex"])
            if len(frame) < 14 or len(frame) > 65535:
                raise ValueError("bad frame length %d" % len(frame))
            ends["B"].sock.sendall(struct.pack("!I", len(frame)) + frame)
            stats["inject"]["frames"] += 1
            stats["inject"]["bytes"] += len(frame)
            stats["B"]["injected"] += 1
            rec = {"seq": stats["inject"]["frames"], "dir": "CTL>B",
                   "ts": round(time.time(), 6), "len": len(frame),
                   "dst": mac(frame[0:6]), "src": mac(frame[6:12]),
                   "et": "0x%04x" % struct.unpack("!H", frame[12:14])[0],
                   "match": True, "fwd": True, "ctl": True}
            stats["last"].append(rec)
            stats["last"] = stats["last"][-12:]
            atomic_json(args.stats, stats)
            say("CTL>B len=%d dst=%s src=%s et=%s" %
                (len(frame), rec["dst"], rec["src"], rec["et"]))
            conn.sendall(b'{"ok":true}\n')
        except Exception as e:  # noqa: BLE001
            try:
                conn.sendall(json.dumps({"ok": False,
                                         "error": str(e)}).encode() + b"\n")
            except OSError:
                pass
        finally:
            try:
                conn.close()
            except OSError:
                pass

    ends = {}
    pending = dict(listeners)
    while len(ends) < 2 and not stop["v"]:
        r, _, _ = select.select(list(pending.values()), [], [], 1.0)
        for s in r:
            name = [k for k, v in pending.items() if v is s][0]
            c, addr = s.accept()
            c.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
            ends[name] = End(name, c)
            del pending[name]
            say("ACCEPT %s peer=%s:%d" % (name, addr[0], addr[1]))
    for s in listeners.values():
        s.close()
    if len(ends) < 2:
        say("EXIT no peers")
        atomic_json(args.stats, stats)
        return 1

    socks = {e.sock: e for e in ends.values()}
    while not stop["v"]:
        watch = list(socks) + list(ctl_conns)
        if ctl_listener is not None:
            watch.append(ctl_listener)
        r, _, _ = select.select(watch, [], [], 1.0)
        for s in r:
            if ctl_listener is not None and s is ctl_listener:
                try:
                    c, _ = ctl_listener.accept()
                    ctl_conns.append(c)
                except OSError:
                    pass
                continue
            if s in ctl_conns:
                ctl_conns.remove(s)
                handle_ctl(s)
                continue
            e = socks.get(s)
            if e is None:
                continue
            try:
                d = s.recv(65536)
            except OSError:
                d = b""
            if not d:
                say("EOF %s" % e.name)
                stop["v"] = True
                break
            e.buf.extend(d)
            e.bytes_in += len(d)
            for frame in recv_frames(e.buf):
                e.frames_in += 1
                direction = "%s>%s" % (e.name,
                                       "B" if e.name == "A" else "A")
                dst_ok = (len(frame) >= 14 and
                          (filt is None or frame[0:6] == filt))
                rec = {
                    "seq": stats[e.name]["frames"],
                    "dir": direction,
                    "ts": round(time.time(), 6),
                    "len": len(frame),
                    "dst": mac(frame[0:6]) if len(frame) >= 6 else "",
                    "src": mac(frame[6:12]) if len(frame) >= 12 else "",
                    "et": ("0x%04x" % struct.unpack(
                        "!H", frame[12:14])[0]) if len(frame) >= 14 else "",
                    "match": bool(dst_ok),
                    "fwd": False,
                }
                stats[e.name]["frames"] += 1
                stats[e.name]["bytes"] += len(frame)
                if e.name == "A" and dst_ok:
                    stats["A"]["match"] += 1
                    if args.drop_match:
                        stats["dropped"]["frames"] += 1
                        stats["dropped"]["bytes"] += len(frame)
                        rec["dropped"] = True
                    else:
                        other = ends["B"]
                        try:
                            other.sock.sendall(struct.pack("!I",
                                                           len(frame)) +
                                               frame)
                            stats["fwd"]["frames"] += 1
                            stats["fwd"]["bytes"] += len(frame)
                            stats["B"]["injected"] += 1
                            rec["fwd"] = True
                        except OSError:
                            stop["v"] = True
                if pcap:
                    pcap.write(frame)
                stats["last"].append(rec)
                stats["last"] = stats["last"][-12:]
                atomic_json(args.stats, stats)
                say("%s len=%d dst=%s src=%s et=%s match=%s fwd=%s" %
                    (direction, rec["len"], rec["dst"], rec["src"],
                     rec["et"], rec["match"], rec["fwd"]))
    for e in ends.values():
        try:
            e.sock.close()
        except OSError:
            pass
    for c in ctl_conns:
        try:
            c.close()
        except OSError:
            pass
    if ctl_listener is not None:
        try:
            ctl_listener.close()
            os.unlink(args.ctl)
        except OSError:
            pass
    stats["stop"] = time.time()
    atomic_json(args.stats, stats)
    say("SUMMARY %s" % json.dumps(
        {"A": stats["A"], "B": stats["B"], "fwd": stats["fwd"],
         "inject": stats["inject"]},
        sort_keys=True))
    log.close()
    if pcap:
        pcap.f.close()
    return 0


if __name__ == "__main__":
    sys.exit(main())
