#!/usr/bin/env python3
"""S-11r3 IT-BR-01 CPU-punt race harness (N=50 x 2 arms).

Evidence-first harness for the intermittent GSW CPU-punt failure found at
Boot #46: a unicast frame to the bridge admin MAC is injected out lan3,
crosses the lan2<->lan3 short, ingresses lan2 (GSW port), and must be
punted to the CPU.  Boot #46 saw 0/30 punts in four runs, then 17/17 in
three later runs with identical configuration.

Per frame the harness captures the hop chain:
  inject tx -> lan2 wire MIB -> lan2 netdev rx (punt) -> bridge fdb/br0 rx
and, per iteration, full ATU/MFC/PCR/VTU snapshots (board only) plus the
fp_bridge_counter/active tuple.

Arms:
  churn  : 50 x (create bridge exact Boot #46 sequence -> 1+3 frames -> destroy)
  steady : one bridge -> 50 x (1+3 frames)
Optional --fdb-probe deletes the source-MAC software FDB entry before each
frame and records whether it is re-learned (bridge-software receipt).

Backends:
  qemu  : official RouterOS 7.26beta7 CLI over 127.0.0.1:22394, dbgsh via
          127.0.0.1:22322, bridge port = QEMU l2 NIC (ether2), inject NIC =
          ether1, wire truth from the host relay stats (punt_relay.py).
          No GSW -> ATU/MFC/VTU are recorded as N/A.
  board : official CLI 192.168.50.136:22, dbgsh 192.168.50.136:2222,
          port = lan2 (eth2), inject = lan3 (eth3), ATU/MFC/VTU from
          /sys/kernel/debug/en7581_gsw/{atu,matrix}.  MUST NOT be run
          without the Boot #47 single-flight lock.

No module changes; read-only except the harness bridge/address/ARP objects.
"""
import argparse
import json
import math
import os
import re
import socket
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from punt_cli import CliSession, dbgsh, RosError  # noqa: E402

BR_MAC = "02:11:22:33:44:55"
SRC_IP = "192.168.72.1"
DST_IP = "192.168.72.9"
DST_PORT = 5233
TAG = "s11r3-punt"
QEMU_PORT_MAC = "52:54:00:12:35:12"
QEMU_INJECT_ORIG_MAC = "52:54:00:12:35:11"

CTR_FIELDS = ("rx_packets", "tx_packets", "rx_bytes", "tx_bytes",
              "rx_dropped", "tx_dropped")


def utc():
    return time.strftime("%Y-%m-%dT%H:%M:%SZ", time.gmtime())


def iso():
    return time.strftime("%Y%m%dT%H%M%SZ", time.gmtime())


def wilson(k, n, z=1.96):
    if n == 0:
        return None
    p = k / n
    d = 1 + z * z / n
    c = p + z * z / (2 * n)
    r = z * math.sqrt((p * (1 - p) + z * z / (4 * n)) / n)
    return [round((c - r) / d, 4), round((c + r) / d, 4)]


def parse_mib(text):
    named = {}
    for ln in (text or "").split("\n"):
        m = re.match(r"\s*([A-Za-z][A-Za-z0-9 _/-]*?):\s*(\d+)\s*$", ln)
        if m:
            named[m.group(1).strip()] = int(m.group(2))
    return named


ATU_RE = re.compile(
    r"^\s*([0-9a-fA-F]{2}(?::[0-9a-fA-F]{2}){5})\s+(\d+)\s+"
    r"0x([0-9a-fA-F]+)\s+(\d+)\s+([01])\s*$")


def parse_atu(text):
    entries = []
    for ln in (text or "").split("\n"):
        ln = re.sub(r"^(~ #\s*)+", "", ln)
        m = ATU_RE.match(ln)
        if m:
            entries.append({"mac": m.group(1).lower(),
                            "vid": int(m.group(2)),
                            "port_mask": int(m.group(3), 16),
                            "aging": int(m.group(4)),
                            "static": int(m.group(5))})
    return entries


def parse_matrix(text):
    d = {}
    for ln in (text or "").split("\n"):
        m = re.search(r"MFC=0x([0-9a-fA-F]+) BC_FFP=0x([0-9a-fA-F]+) "
                      r"UNM_FFP=0x([0-9a-fA-F]+) UNU_FFP=0x([0-9a-fA-F]+)",
                      ln)
        if m:
            d["MFC"] = int(m.group(1), 16)
            d["BC_FFP"] = int(m.group(2), 16)
            d["UNM_FFP"] = int(m.group(3), 16)
            d["UNU_FFP"] = int(m.group(4), 16)
        m = re.search(r"port (\d+): PCR=0x([0-9a-fA-F]+) "
                      r"matrix=0x([0-9a-fA-F]+) PMCR=0x([0-9a-fA-F]+) "
                      r"PSC=0x([0-9a-fA-F]+)"
                      r"(?: PPBV1=0x([0-9a-fA-F]+) PVC=0x([0-9a-fA-F]+) "
                      r"SSP=0x([0-9a-fA-F]+))?", ln)
        if m:
            rec = {"pcr": int(m.group(2), 16),
                   "matrix": int(m.group(3), 16),
                   "pmcr": int(m.group(4), 16),
                   "psc": int(m.group(5), 16)}
            if m.group(6) is not None:
                rec["ppbv1"] = int(m.group(6), 16)
                rec["pvc"] = int(m.group(7), 16)
                rec["ssp"] = int(m.group(8), 16)
            d["port%s" % m.group(1)] = rec
    return d


def parse_ctr(text):
    d = {}
    for m in re.finditer(r"(?:^|\s)([\w.-]+)\.(rx_packets|tx_packets|"
                         r"rx_bytes|tx_bytes|rx_dropped|tx_dropped)=(\d+)",
                         text or ""):
        d[m.group(1) + "." + m.group(2)] = int(m.group(3))
    return d


def section(text, name):
    m = re.search(r"__%s__\n(.*?)(?=\n__[A-Z_]+__\n|\Z)" % name,
                  text or "", re.S)
    return m.group(1) if m else ""


class Harness:
    def __init__(self, a):
        self.a = a
        self.backend = a.backend
        self.host = a.host
        self.ssh_port = a.ssh_port
        self.dbg_port = a.dbg_port
        self.n = a.n
        self.out = os.path.abspath(a.out)
        os.makedirs(self.out, exist_ok=True)
        self.cli = None
        self.logf = open(os.path.join(self.out, "transcript.log"), "w",
                         encoding="utf-8", buffering=1)
        self.frames = []
        self.iters = []
        self.meta = {
            "harness": "wp12s11r3 punt_harness",
            "backend": self.backend,
            "start_utc": utc(),
            "args": vars(a),
            "bridge_mac": BR_MAC,
        }
        self.br_if = a.bridge_name or ("br-test" if a.backend == "board"
                                       else "punt-br")
        self.port_if = a.port_if
        self.inject_if = a.inject_if
        self.port_kdev = a.port_kdev
        self.inject_kdev = a.inject_kdev
        self.br_kdev = a.br_kdev or "br0"
        self.mgmt_kdev = None
        self.mib_supported = False
        self.gsw_debugfs = False
        self.relay_stats = a.relay_stats

    # ------------------------------------------------------------- logging
    def log(self, s=""):
        self.logf.write(s + "\n")

    def save(self, rel, text):
        p = os.path.join(self.out, rel)
        os.makedirs(os.path.dirname(p), exist_ok=True)
        with open(p, "w", encoding="utf-8") as f:
            f.write(text if text.endswith("\n") else text + "\n")
        return p

    def q(self, cmd, timeout=40):
        self.log(">>> CLI " + cmd)
        try:
            out = self.cli.run(cmd, timeout=timeout)
        except RosError as e:
            self.log("!! CLI ERROR %s" % e)
            raise
        self.log(out if out else "(empty)")
        return out

    def d(self, cmd, timeout=25):
        out, err = dbgsh(self.host, self.dbg_port, cmd, timeout=timeout)
        self.log(">>> DBG " + cmd)
        self.log(out if out else "(empty)")
        if err:
            self.log("!! DBG ERROR %s" % err)
        return out or ""

    # ------------------------------------------------------------ discovery
    def discover(self):
        eth = self.q("/interface ethernet print detail")
        self.save("discover/ethernet.txt", eth)
        blocks = []
        cur = {}
        for ln in (eth or "").split("\n"):
            m = re.search(r'name="([^"]+)"', ln)
            if m:
                if cur:
                    blocks.append(cur)
                cur = {"name": m.group(1)}
            m = re.search(r"mac-address=([0-9A-Fa-f:]{17})", ln)
            if m and cur:
                cur.setdefault("mac", m.group(1).lower())
            m = re.search(r"orig-mac-address=([0-9A-Fa-f:]{17})", ln)
            if m and cur:
                cur["orig_mac"] = m.group(1).lower()
        if cur:
            blocks.append(cur)
        self.log("ETH BLOCKS " + json.dumps(blocks))
        if self.backend == "qemu":
            if not self.port_if:
                for b in blocks:
                    if b.get("mac") == QEMU_PORT_MAC:
                        self.port_if = b["name"]
            if not self.inject_if:
                for b in blocks:
                    if b.get("orig_mac") == QEMU_INJECT_ORIG_MAC:
                        self.inject_if = b["name"]
            if not self.inject_if:
                for b in blocks:
                    if b.get("name") not in (self.port_if, "lo"):
                        if b.get("mac") != "52:54:00:12:34:56":
                            self.inject_if = b["name"]
                            break
        self.port_if = self.port_if or "lan2"
        self.inject_if = self.inject_if or "lan3"
        if not self.a.src_mac:
            for b in blocks:
                if b.get("name") == self.inject_if:
                    self.a.src_mac = b.get("mac")
        self.a.src_mac = self.a.src_mac or (
            "02:dd:57:d4:b6:a3" if self.backend == "board"
            else "52:54:00:12:34:56")
        self.log("IFACE port=%s inject=%s bridge=%s src_mac=%s" %
                 (self.port_if, self.inject_if, self.br_if, self.a.src_mac))

        links = self.d("ip -d link show 2>/dev/null; echo __LINKS_DONE__", 25)
        self.save("discover/links.txt", links)
        # Parse "N: name: ... link/ether MAC ... permaddr MAC"
        parsed = []
        for chunk in re.split(r"(?m)^(?=\d+:\s)", links):
            m = re.match(r"\d+:\s+([^:@\s]+)", chunk)
            if not m:
                continue
            name = m.group(1)
            mm = re.search(r"link/ether\s+([0-9a-f:]{17})", chunk)
            pm = re.search(r"permaddr\s+([0-9a-f:]{17})", chunk)
            parsed.append({"name": name,
                           "mac": mm.group(1).lower() if mm else None,
                           "permaddr": pm.group(1).lower() if pm else None})
        self.log("LINKS " + json.dumps(parsed))
        self.save("discover/links_parsed.json", json.dumps(parsed, indent=1))
        port_mac = None
        inject_mac = None
        for b in blocks:
            if b.get("name") == self.port_if:
                port_mac = b.get("mac")
            if b.get("name") == self.inject_if:
                inject_mac = b.get("orig_mac") or b.get("mac")
        if not self.port_kdev:
            for p in parsed:
                if port_mac and p["mac"] == port_mac:
                    self.port_kdev = p["name"]
        if not self.inject_kdev:
            for p in parsed:
                if inject_mac and (p["permaddr"] == inject_mac or
                                   p["mac"] == inject_mac):
                    if p["name"] != self.port_kdev:
                        self.inject_kdev = p["name"]
        if not self.inject_kdev:
            cands = [p["name"] for p in parsed
                     if p["name"].startswith(("eth", "lan"))]
            cands = [x for x in cands if x != self.port_kdev]
            if cands:
                self.inject_kdev = cands[0]
        self.port_kdev = self.port_kdev or ("eth2" if self.backend == "board"
                                            else "eth0")
        self.inject_kdev = self.inject_kdev or (
            "eth3" if self.backend == "board" else "eth1")
        # mgmt = first remaining eth*
        for p in parsed:
            if p["name"].startswith("eth") and p["name"] not in (
                    self.port_kdev, self.inject_kdev):
                self.mgmt_kdev = p["name"]
                break
        self.log("KDEV port=%s inject=%s mgmt=%s br=%s" %
                 (self.port_kdev, self.inject_kdev, self.mgmt_kdev,
                  self.br_kdev))

        # MIB support probe
        mib = self.d("ethtool -S %s 2>&1; echo __MIB_DONE__" %
                     self.port_kdev, 25)
        self.save("discover/mib_probe.txt", mib)
        self.mib_supported = "rx unicast" in (mib or "") or \
            "rx packet" in (mib or "")
        # GSW debugfs probe
        gsw = self.d("ls /sys/kernel/debug/en7581_gsw 2>&1; "
                     "echo __GSW_DONE__", 20)
        self.gsw_debugfs = "atu" in (gsw or "") and "matrix" in (gsw or "")
        self.save("discover/gsw_debugfs.txt", gsw)
        self.meta.update({
            "port_if": self.port_if, "inject_if": self.inject_if,
            "bridge_if": self.br_if, "port_kdev": self.port_kdev,
            "inject_kdev": self.inject_kdev, "mgmt_kdev": self.mgmt_kdev,
            "mib_supported": self.mib_supported,
            "gsw_debugfs": self.gsw_debugfs,
            "interfaces": blocks,
            "links": parsed,
        })
        if not self.a.no_check:
            self.q("/system identity print")
            self.q("/interface bridge print")

    # -------------------------------------------------------------- bridge
    def cleanup_cmds(self, tag=TAG):
        return [
            "/ip arp remove [find where comment=%s]" % tag,
            "/ip address remove [find where comment=%s]" % tag,
            "/interface bridge port remove [find where comment=%s]" % tag,
            "/interface bridge remove [find where comment=%s]" % tag,
        ]

    def setup_bridge(self):
        rec = {"t": utc(), "cmds": []}
        for cmd in self.cleanup_cmds():
            try:
                out = self.q(cmd, 25)
                rec["cmds"].append([cmd, out[-300:]])
            except RosError as e:
                rec["cmds"].append([cmd, "ERR %s" % e])
        seq = [
            "/interface bridge add name=%s protocol-mode=none auto-mac=no "
            "admin-mac=%s comment=%s" % (self.br_if, BR_MAC, TAG),
            "/interface bridge port add bridge=%s interface=%s comment=%s" %
            (self.br_if, self.port_if, TAG),
            "/ip address add address=192.168.71.1/24 interface=%s comment=%s" %
            (self.br_if, TAG),
            "/ip address add address=%s/24 interface=%s comment=%s" %
            (SRC_IP, self.inject_if, TAG),
            "/ip arp add address=%s mac-address=%s interface=%s comment=%s" %
            (DST_IP, BR_MAC, self.inject_if, TAG),
        ]
        ok = True
        for cmd in seq:
            try:
                out = self.q(cmd, 30)
                rec["cmds"].append([cmd, out[-400:]])
                if re.search(r"failure:|Script Error|bad command", out or ""):
                    ok = False
            except RosError as e:
                ok = False
                rec["cmds"].append([cmd, "ERR %s" % e])
        if self.a.setup_wait > 0:
            time.sleep(self.a.setup_wait)
        br = self.q("/interface bridge print detail where name=%s" % self.br_if)
        pt = self.q("/interface bridge port print detail where bridge=%s" %
                    self.br_if)
        ad = self.q("/ip address print detail where comment=%s" % TAG)
        ar = self.q("/ip arp print detail where comment=%s" % TAG)
        rec.update({"bridge": br, "port": pt, "addr": ad, "arp": ar})
        checks = {
            "bridge_running": "RUNNING" in (br or ""),
            "port_present": ("interface=%s" % self.port_if) in (pt or ""),
            "br_addr": "192.168.71.1" in (ad or ""),
            "src_addr": SRC_IP in (ad or ""),
            "arp": BR_MAC in (ar or ""),
        }
        rec["checks"] = checks
        rec["ok"] = ok and all(checks.values())
        self.save("setup/%s.json" % rec["t"].replace(":", ""),
                  json.dumps(rec, indent=1, ensure_ascii=False))
        # discover br kernel name by MAC each setup
        fdb = self.d("ls -d /sys/class/net/br* 2>/dev/null; for d in "
                     "/sys/class/net/br*; do echo DEV=$d "
                     "$(cat $d/address 2>/dev/null); done; "
                     "echo __BR_DONE__", 15)
        self.log("BR KDEV PROBE " + fdb)
        for m in re.finditer(r"DEV=/sys/class/net/(\w+) ([0-9a-f:]{17})", fdb):
            if m.group(2).lower() == BR_MAC:
                self.br_kdev = m.group(1)
        return rec

    def teardown_bridge(self):
        rec = {"t": utc(), "cmds": []}
        for cmd in self.cleanup_cmds():
            try:
                out = self.q(cmd, 25)
                rec["cmds"].append([cmd, out[-200:]])
            except RosError as e:
                rec["cmds"].append([cmd, "ERR %s" % e])
        rec["ok"] = True
        return rec

    # ----------------------------------------------------------- snapshots
    def ctr_cmd(self):
        devs = [self.inject_kdev, self.port_kdev]
        if self.mgmt_kdev:
            devs.append(self.mgmt_kdev)
        devs = list(dict.fromkeys(devs))
        parts = []
        for n in devs + [self.br_kdev]:
            for f in CTR_FIELDS:
                parts.append('echo "%s.%s=$(cat /sys/class/net/%s/'
                             'statistics/%s 2>/dev/null)"' % (n, f, n, f))
        parts.append('echo "FP=$(cat /sys/kernel/fp_bridge_counter '
                     '2>/dev/null | busybox tr "\\n" " ")"')
        parts.append('echo "FPACTIVE=$(cat /sys/kernel/fp_bridge_active '
                     '2>/dev/null)"')
        parts.append("echo \"FPALLOWED14=$(busybox sed -n 's/^14: //p' "
                     "/sys/kernel/fp_allowed 2>/dev/null)\"")
        parts.append('echo FDB_BEGIN')
        parts.append('bridge fdb show br %s 2>/dev/null | busybox head -40' %
                     self.br_kdev)
        parts.append('echo FDB_END')
        # Optional en7581_fp instrumentation: CPU-port (GSW port 6) MIB.
        # Absent on the production module and on QEMU -> empty section.
        parts.append('echo CPUMIB_BEGIN')
        parts.append('cat /sys/kernel/debug/en7581_gsw/cpu_mib 2>/dev/null')
        parts.append('echo CPUMIB_END')
        return "; ".join(parts)

    def parse_ctr_blob(self, blob):
        d = parse_ctr(blob)
        m = re.search(r"^FP=(.*)$", blob or "", re.M)
        d["_fp"] = m.group(1).strip() if m else None
        m = re.search(r"^FPACTIVE=(.*)$", blob or "", re.M)
        d["_fp_active"] = m.group(1).strip() if m else None
        m = re.search(r"^FPALLOWED14=(.*)$", blob or "", re.M)
        d["_fp_allowed14"] = m.group(1).strip() if m else None
        m = re.search(r"FDB_BEGIN\n(.*?)\nFDB_END", blob or "", re.S)
        d["_fdb"] = m.group(1) if m else ""
        cpu = {}
        m = re.search(r"CPUMIB_BEGIN\n(.*?)\nCPUMIB_END", blob or "", re.S)
        if m:
            for ln in m.group(1).split("\n"):
                mm = re.match(r"\s*([a-z_]+)\s+(\d+)\s*$", ln)
                if mm:
                    cpu[mm.group(1)] = int(mm.group(2))
        d["_cpu_mib"] = cpu
        return d

    def mib_cmd(self):
        if not self.mib_supported:
            return "echo __MIB_NA__"
        return "ethtool -S %s 2>&1" % self.port_kdev

    def bundle_cmd(self):
        """One dbgsh round trip: counters+FDB+CPU MIB, then port MIB."""
        return (self.ctr_cmd() + "; echo __CTR_END__; " + self.mib_cmd() +
                "; echo __MIB_END__")

    def parse_bundle(self, text):
        m = re.search(r"(?m)^(?:~ #\s*)?__CTR_END__\s*$", text or "")
        if m:
            ctr_text = (text or "")[:m.start()]
            mib_text = (text or "")[m.end():]
        else:
            ctr_text = text or ""
            mib_text = ""
        ctr = self.parse_ctr_blob(ctr_text)
        mib = parse_mib(mib_text) if self.mib_supported else None
        return ctr, mib

    def full_snapshot(self, tag):
        d = {"tag": tag, "t": utc()}
        if self.gsw_debugfs:
            d["atu"] = self.d("cat /sys/kernel/debug/en7581_gsw/atu "
                              "2>&1; echo __ATU_DONE__", 60)
            d["matrix"] = self.d("cat /sys/kernel/debug/en7581_gsw/matrix "
                                 "2>&1; echo __MTX_DONE__", 45)
            entries = parse_atu(d["atu"])
            src = (self.a.src_mac or "").lower()
            d["atu_entries"] = len(entries)
            d["atu_br"] = [e for e in entries
                           if e["mac"] == BR_MAC.lower()]
            d["atu_src"] = [e for e in entries if e["mac"] == src]
            d["matrix_parsed"] = parse_matrix(d["matrix"])
        else:
            d["atu"] = None
            d["matrix"] = None
            d["note"] = "no en7581_gsw debugfs (QEMU has no GSW)"
        d["ctr"], d["mib"] = self.parse_bundle(
            self.d(self.bundle_cmd(), 40))
        return d

    def relay_read(self):
        if not self.relay_stats or not os.path.exists(self.relay_stats):
            return None
        try:
            with open(self.relay_stats, encoding="utf-8") as f:
                s = json.load(f)
            return {"A_match": s.get("A", {}).get("match", 0),
                    "A_frames": s.get("A", {}).get("frames", 0),
                    "B_frames": s.get("B", {}).get("frames", 0),
                    "B_injected": s.get("B", {}).get("injected",
                                                     s.get("fwd", {}).get(
                                                         "frames", 0)),
                    "fwd": s.get("fwd", {}).get("frames", 0),
                    "ts": s.get("last", [{}])[-1].get("ts") if s.get("last")
                    else None}
        except (OSError, ValueError):
            return None

    # ------------------------------------------------------------ injection
    def fdb_probe_pre(self):
        if not self.a.fdb_probe:
            return ""
        src = self.a.src_mac
        # NB: the master flag is required by iproute2 for a dynamic entry
        # learned on a bridge port; without it the delete returns ENOENT
        # and the entry stays (verified on the QEMU guest).
        return ("bridge fdb del %s dev %s master 2>/dev/null; "
                "echo FDB_DEL_DONE; " % (src, self.port_kdev))

    def inject_and_probe(self, arm, it, idx):
        pre_relay = self.relay_read()
        want_atu = (self.a.atu_every and self.gsw_debugfs and
                    (it % max(1, self.a.atu_every_n) == 0))
        pre_full = None
        if want_atu and idx == 0:
            pre_full = self.full_snapshot("iter%03d_pre" % it)
        # Counters are sampled after the (slow) ATU/matrix dump so the
        # pre/post window around the injection stays short.
        pre_ctr, pre_mib = self.parse_bundle(self.d(self.bundle_cmd(), 40))
        # One dbgsh command brackets the actual wire emission with /sys
        # reads, then kills the in-guest nc that would otherwise hold 2 s.
        settle = self.a.settle
        inj = ("busybox dd if=/dev/zero bs=%d count=1 2>/dev/null | "
               "busybox timeout 6 busybox nc -u -w 2 -s %s %s %d"
               % (self.a.payload, SRC_IP, DST_IP, DST_PORT))
        cmd = ("%s (%s) >/dev/null 2>&1 & P=$!; busybox sleep %d; %s; "
               "kill $P 2>/dev/null; wait $P 2>/dev/null; echo __INJ_DONE__"
               % (self.fdb_probe_pre(), inj, max(1, int(round(settle))), self.bundle_cmd()))
        t0 = time.time()
        raw = self.d(cmd, 45)
        dt = time.time() - t0
        time.sleep(self.a.relay_settle)
        post_relay = self.relay_read()
        post_ctr, post_mib = self.parse_bundle(raw)
        post_full = None
        if want_atu and idx == 3:
            post_full = self.full_snapshot("iter%03d_post" % it)

        delta = {}
        for k, v in post_ctr.items():
            if isinstance(v, int) and isinstance(pre_ctr.get(k), int):
                delta[k] = v - pre_ctr[k]
        mib_delta = {}
        if pre_mib is not None and post_mib is not None:
            for k in set(pre_mib) | set(post_mib):
                mib_delta[k] = post_mib.get(k, 0) - pre_mib.get(k, 0)
        cpu_mib_delta = {}
        pre_cpu = pre_ctr.get("_cpu_mib") or {}
        post_cpu = post_ctr.get("_cpu_mib") or {}
        for k in set(pre_cpu) | set(post_cpu):
            cpu_mib_delta[k] = post_cpu.get(k, 0) - pre_cpu.get(k, 0)
        relay_delta = None
        if pre_relay and post_relay:
            relay_delta = {k: post_relay.get(k, 0) - pre_relay.get(k, 0)
                           for k in ("A_match", "A_frames", "B_frames",
                                     "B_injected", "fwd")}
        # hop attribution numbers (counts where available)
        punt = delta.get(self.port_kdev + ".rx_packets", 0)
        br_rx = delta.get(self.br_kdev + ".rx_packets", 0)
        if relay_delta is not None:
            wire_left_n = relay_delta["A_match"]
            wire_seen_n = relay_delta["B_injected"]
        else:
            wire_left_n = delta.get(self.inject_kdev + ".tx_packets", 0)
            wire_seen_n = (mib_delta.get("rx unicast", 0) or
                           mib_delta.get("rx packet", 0))
            if not self.mib_supported:
                wire_seen_n = punt
        wire_left = wire_left_n >= 1
        wire_seen = wire_seen_n >= 1
        fdb_present = False
        src = self.a.src_mac
        for ln in (post_ctr.get("_fdb") or "").split("\n"):
            if src and src in ln and ("dev %s" % self.port_kdev) in ln:
                fdb_present = True
        if not wire_left:
            hop = "inject_tx"
        elif not wire_seen:
            hop = "l3_to_l2"
        elif punt < 1:
            hop = "cpu_punt"
        else:
            hop = "delivered"
        rec = {
            "backend": self.backend, "arm": arm, "iter": it, "frame": idx,
            "t_utc": utc(), "elapsed_s": round(dt, 3),
            "inject_cmd": inj,
            "src_mac": src,
            "ctr_pre": pre_ctr, "ctr_post": post_ctr,
            "delta": delta,
            "mib_pre": pre_mib, "mib_post": post_mib,
            "mib_delta": mib_delta,
            "relay_pre": pre_relay, "relay_post": post_relay,
            "relay_delta": relay_delta,
            "cpu_mib_pre": pre_cpu, "cpu_mib_post": post_cpu,
            "cpu_mib_delta": cpu_mib_delta,
            "wire_left": bool(wire_left),
            "wire_seen": bool(wire_seen),
            "wire_left_n": wire_left_n,
            "wire_seen_n": wire_seen_n,
            "noisy": punt > max(1, wire_seen_n),
            "punt": punt,
            "br_rx": br_rx,
            "fdb_src_present": fdb_present,
            "fp": post_ctr.get("_fp"),
            "fp_active": post_ctr.get("_fp_active"),
            "fp_allowed14": post_ctr.get("_fp_allowed14"),
            "hop": hop,
            "ok": hop == "delivered",
            "raw": raw[-4000:],
        }
        if pre_full is not None:
            rec["full_pre"] = pre_full
        if post_full is not None:
            rec["full_post"] = post_full
        if not rec["ok"] and self.gsw_debugfs:
            # Failure moment: capture the switch state immediately even when
            # this frame index is not the arm's scheduled snapshot point.
            try:
                rec["full_fail"] = self.full_snapshot(
                    "iter%03d_fail%d" % (it, idx))
            except Exception as e:  # noqa: BLE001
                rec["full_fail"] = {"error": str(e)}
            rec["dmesg_tail"] = self.d("dmesg | busybox tail -20; "
                                       "echo __DMESG_DONE__", 20)
            if self.backend == "board":
                try:
                    rec["bridge_host"] = self.q(
                        "/interface bridge host print detail where "
                        "bridge=%s" % self.br_if, 30)
                except RosError as e:
                    rec["bridge_host"] = "ERR %s" % e
        return rec

    # -------------------------------------------------------------- run
    def run_iteration(self, arm, it):
        t0 = time.time()
        rec = {"arm": arm, "iter": it, "t_start_utc": utc()}
        if arm == "churn":
            rec["setup"] = self.setup_bridge()
            if not rec["setup"].get("ok"):
                rec["ok"] = False
                rec["note"] = "setup failed; frames skipped"
                rec["teardown"] = self.teardown_bridge()
                rec["elapsed_s"] = round(time.time() - t0, 2)
                self.iters.append(rec)
                return rec
        frames = []
        for idx in range(4):
            if idx > 0 and self.a.frame_gap > 0:
                time.sleep(self.a.frame_gap)
            if self.a.atu_every and idx == 0:
                pass  # pre snapshot is taken inside inject_and_probe
            fr = self.inject_and_probe(arm, it, idx)
            frames.append(fr)
            self.frames.append(fr)
            self.log("FRAME arm=%s iter=%d idx=%d hop=%s punt=%d "
                     "wire_left=%s wire_seen=%s br_rx=%d fdb=%s" %
                     (arm, it, idx, fr["hop"], fr["punt"], fr["wire_left"],
                      fr["wire_seen"], fr["br_rx"], fr["fdb_src_present"]))
        rec["frames"] = frames
        rec["ok"] = all(f["ok"] for f in frames)
        rec["fail_frames"] = [f["frame"] for f in frames if not f["ok"]]
        if arm == "churn":
            rec["teardown"] = self.teardown_bridge()
            if self.a.teardown_wait > 0:
                time.sleep(self.a.teardown_wait)
        rec["elapsed_s"] = round(time.time() - t0, 2)
        self.iters.append(rec)
        return rec

    def run_arm(self, arm):
        n = self.a.n
        if arm == "steady":
            setup = self.setup_bridge()
            if not setup.get("ok"):
                raise SystemExit("steady arm setup failed")
            self.save("setup/steady.json", json.dumps(setup, indent=1,
                                                      ensure_ascii=False))
        for it in range(1, n + 1):
            rec = self.run_iteration(arm, it)
            self.log("ITER arm=%s %d/%d ok=%s elapsed=%ss" %
                     (arm, it, n, rec.get("ok"), rec.get("elapsed_s")))
            print("[%s] iter %d/%d ok=%s frames=%s" %
                  (arm, it, n, rec.get("ok"),
                   ",".join(f["hop"] for f in rec.get("frames", []))),
                  flush=True)
            with open(os.path.join(self.out, "iterations.jsonl"), "a",
                      encoding="utf-8") as f:
                slim = dict(rec)
                slim["frames"] = [{k: v for k, v in fr.items()
                                   if k not in ("full_pre", "full_post")}
                                  for fr in rec.get("frames", [])]
                f.write(json.dumps(slim, ensure_ascii=False) + "\n")
            if self.a.stop_on_fail and not rec.get("ok") and it >= self.a.n:
                break
        if arm == "steady":
            teardown = self.teardown_bridge()
            self.save("setup/steady_teardown.json",
                      json.dumps(teardown, indent=1))

    # ----------------------------------------------------------- summary
    def summarize(self):
        out = {"meta": self.meta, "arms": {}}
        with open(os.path.join(self.out, "frames.jsonl"), "w",
                  encoding="utf-8") as f:
            for fr in self.frames:
                f.write(json.dumps(fr, ensure_ascii=False) + "\n")
        for arm in ("churn", "steady"):
            frames = [f for f in self.frames if f["arm"] == arm]
            iters = [i for i in self.iters if i["arm"] == arm]
            if not frames and not iters:
                continue
            ok = sum(1 for f in frames if f["ok"])
            hops = {}
            for f in frames:
                hops[f["hop"]] = hops.get(f["hop"], 0) + 1
            by_idx = {}
            for f in frames:
                v = by_idx.setdefault(str(f["frame"]), [0, 0])
                v[1] += 1
                if f["ok"]:
                    v[0] += 1
            first_fail = None
            for i in iters:
                if not i.get("ok"):
                    first_fail = i["iter"]
                    break
            drop_sums = {"policy drop packet": 0,
                         "custom drop packet": 0,
                         "rx drop": 0, "rx filtering": 0}
            for f in frames:
                for k in drop_sums:
                    drop_sums[k] += f.get("mib_delta", {}).get(k, 0)
            atu = {"snapshots": 0, "br_absent": 0, "br_entries": 0,
                   "br_on_gsw_port": 0, "br_on_cpu": 0,
                   "src_on_gsw_port": 0, "mfc": {}, "unu_ffp": {},
                   "regs": {}}
            for itr in iters:
                for fr in itr.get("frames", []):
                    for key in ("full_pre", "full_post", "full_fail"):
                        snap = fr.get(key)
                        if not isinstance(snap, dict) or "atu_br" not in snap:
                            continue
                        atu["snapshots"] += 1
                        brs = snap.get("atu_br") or []
                        if not brs:
                            atu["br_absent"] += 1
                        for e in brs:
                            atu["br_entries"] += 1
                            if e.get("port_mask", 0) & 0x0c:
                                atu["br_on_gsw_port"] += 1
                            if e.get("port_mask", 0) & 0x40:
                                atu["br_on_cpu"] += 1
                        for e in snap.get("atu_src") or []:
                            if e.get("port_mask", 0) & 0x0c:
                                atu["src_on_gsw_port"] += 1
                        mx = snap.get("matrix_parsed") or {}
                        if "MFC" in mx:
                            k = "0x%02x" % mx["MFC"]
                            atu["mfc"][k] = atu["mfc"].get(k, 0) + 1
                        if "UNU_FFP" in mx:
                            k = "0x%02x" % mx["UNU_FFP"]
                            atu["unu_ffp"][k] = atu["unu_ffp"].get(k, 0) + 1
                        for port in ("port2", "port3", "port6"):
                            po = mx.get(port) or {}
                            for fld in ("matrix", "pcr", "pmcr", "psc",
                                        "ppbv1", "pvc", "ssp"):
                                if fld in po:
                                    k = "%s.%s=0x%08x" % (port, fld,
                                                          po[fld])
                                    atu["regs"][k] = atu["regs"].get(k, 0) + 1
            out["arms"][arm] = {
                "n_iters": len(iters),
                "n_frames": len(frames),
                "frames_ok": ok,
                "frame_rate": round(ok / len(frames), 4) if frames else None,
                "wilson95": wilson(ok, len(frames)),
                "iters_all_ok": sum(1 for i in iters if i.get("ok")),
                "first_failure_iter": first_fail,
                "hops": hops,
                "by_frame_index": by_idx,
                "mib_drop_deltas": drop_sums,
                "fdb_present_frames": sum(
                    1 for f in frames if f.get("fdb_src_present")),
                "atu": atu,
                "cpu_mib_available": any(
                    f.get("cpu_mib_pre") for f in frames),
                "cpu_mib_rx_packet_sum": sum(
                    f.get("cpu_mib_delta", {}).get("cpu_rx_packet", 0)
                    for f in frames),
                "noisy_frames": sum(
                    1 for f in frames if f.get("noisy")),
                "elapsed_sum_s": round(sum(i.get("elapsed_s", 0)
                                           for i in iters), 1),
            }
        with open(os.path.join(self.out, "summary.json"), "w",
                  encoding="utf-8") as f:
            json.dump(out, f, indent=1, ensure_ascii=False)
        lines = ["# S-11r3 punt harness summary", "",
                 "- backend: `%s`" % self.backend,
                 "- bridge MAC: `%s`" % BR_MAC,
                 "- port: `%s`/`%s`, inject: `%s`/`%s`" %
                 (self.port_if, self.port_kdev, self.inject_if,
                  self.inject_kdev),
                 "- MIB supported: `%s`; GSW debugfs: `%s`" %
                 (self.mib_supported, self.gsw_debugfs), ""]
        for arm, s in out["arms"].items():
            lines += ["## arm `%s`" % arm,
                      "| metric | value |", "|---|---:|",
                      "| iterations | %d |" % s["n_iters"],
                      "| frames | %d |" % s["n_frames"],
                      "| punt ok | %d (%.2f%%) |" %
                      (s["frames_ok"], 100 * (s["frame_rate"] or 0)),
                      "| Wilson 95%% CI | %s |" % s["wilson95"],
                      "| iterations all-ok | %d |" % s["iters_all_ok"],
                      "| first failure iteration | %s |" %
                      s["first_failure_iter"],
                      "| hop counts | `%s` |" % json.dumps(s["hops"]),
                      "| by frame idx (ok/total) | `%s` |" %
                      json.dumps(s["by_frame_index"]),
                      "| MIB drop deltas | `%s` |" %
                      json.dumps(s["mib_drop_deltas"]),
                      "| FDB source present frames | %d |" %
                      s["fdb_present_frames"],
                      "| ATU snapshots | %s |" % json.dumps(s["atu"]),
                      "| elapsed sum (s) | %.1f |" %
                      s["elapsed_sum_s"], ""]
        with open(os.path.join(self.out, "summary.md"), "w",
                  encoding="utf-8") as f:
            f.write("\n".join(lines) + "\n")
        return out

    def finish(self):
        self.summarize()
        self.meta["end_utc"] = utc()
        with open(os.path.join(self.out, "run_meta.json"), "w",
                  encoding="utf-8") as f:
            json.dump(self.meta, f, indent=1, ensure_ascii=False)
        self.logf.close()

    # -------------------------------------------------------------- main
    def main(self):
        self.cli = CliSession(self.host, self.ssh_port).connect()
        try:
            self.discover()
            for arm in (["churn", "steady"] if self.a.arm == "both"
                        else [self.a.arm]):
                self.run_arm(arm)
        finally:
            try:
                self.cli.close()
            except Exception:
                pass
            self.finish()
            print("summary: %s" % os.path.join(self.out, "summary.md"))
        return 0


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--backend", choices=("qemu", "board"), default="qemu")
    ap.add_argument("--arm", choices=("churn", "steady", "both"),
                    default="both")
    ap.add_argument("--n", type=int, default=50)
    ap.add_argument("--out", required=True)
    ap.add_argument("--host", default=None)
    ap.add_argument("--ssh-port", type=int, default=22)
    ap.add_argument("--dbg-port", type=int, default=2222)
    ap.add_argument("--bridge-name", default=None)
    ap.add_argument("--port-if", default=None)
    ap.add_argument("--inject-if", default=None)
    ap.add_argument("--port-kdev", default=None)
    ap.add_argument("--inject-kdev", default=None)
    ap.add_argument("--br-kdev", default=None)
    ap.add_argument("--src-mac", default=None)
    ap.add_argument("--payload", type=int, default=64)
    ap.add_argument("--setup-wait", type=float, default=3.0)
    ap.add_argument("--frame-gap", type=float, default=1.0)
    ap.add_argument("--teardown-wait", type=float, default=1.0)
    ap.add_argument("--settle", type=float, default=0.4)
    ap.add_argument("--relay-settle", type=float, default=0.2)
    ap.add_argument("--relay-stats", default=None)
    ap.add_argument("--atu-every", action="store_true", default=True)
    ap.add_argument("--no-atu", dest="atu_every", action="store_false")
    ap.add_argument("--atu-every-n", type=int, default=1,
                    help="full ATU/matrix snapshots every N iterations "
                         "(default 1; failures always snapshot)")
    ap.add_argument("--fdb-probe", action="store_true")
    ap.add_argument("--stop-on-fail", action="store_true")
    ap.add_argument("--no-check", action="store_true")
    args = ap.parse_args()
    if args.backend == "qemu":
        args.host = args.host or "127.0.0.1"
        args.ssh_port = args.ssh_port if args.ssh_port != 22 else 22394
        args.dbg_port = args.dbg_port if args.dbg_port != 2222 else 22322
        args.port_if = args.port_if or "ether2"
        args.inject_if = args.inject_if or "ether1"
    else:
        args.host = args.host or "192.168.50.136"
        args.port_if = args.port_if or "lan2"
        args.inject_if = args.inject_if or "lan3"
        args.port_kdev = args.port_kdev or "eth2"
        args.inject_kdev = args.inject_kdev or "eth3"
    h = Harness(args)
    return h.main()


if __name__ == "__main__":
    sys.exit(main())
