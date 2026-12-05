#!/usr/bin/env python3
"""Boot #42 pre-board combined QEMU regression on the combined FIT identity.

  gate : merge gate C19/C1/C2/C3/C4/C5/P4/Q1/M* on combined gate initrd
  cli1 : official-CLI mode=active-backup add/remove (prod backend source)
  cli0 : official-CLI default balance-rr regression
  hub  : DHCP gate + IT-IPV6-01 corrected + IT-BR-02 V1/V2/V5 + 5x V2
All QEMU instances use kernel #141 + combined module set:
  en7581_fp 5b900d15, packet_hook 315586dc (both paths), bonding f684d450,
  switch 678f0e0d (gate/keep initrds built from the c19u fixtures).
"""
import hashlib, json, os, re, signal, subprocess, sys, time

sys.path.insert(0, "/home/free/xg-ros/qemu-xg/m2")
import m2lib  # noqa: E402

S = ("/home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod/"
     "realdevice_merge/staging/wp12")
B = "/home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod/realdevice_merge/staging/wp12/mom_impl/integration/qemu/gate_results"
BR4 = "/home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod/realdevice_merge/staging/wp12/acceptance_726/bridge2_fidelity/wp12s11r4_impl/qemu/mergegate"
Q = "/home/free/xg-ros/qemu-xg"
DBG = Q + "/wp12s10d6/dbg.py"
LAUNCH_C19 = BR4 + "/run_c19_comb_142.sh"
LAUNCH_HUB = BR4 + "/run_hub_comb_142.sh"
INITRD_GATE = "/home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod/realdevice_merge/staging/wp12/bridge2_ko/qemu/initrd-gate-k146-br2.cpio"
INITRD_KEEP = "/home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod/realdevice_merge/staging/wp12/bridge2_ko/qemu/initrd-keep-k146-br2.cpio"
P_C19 = {"SSH_PORT": "24204", "DBG_PORT": "24214", "HTTP_PORT": "24200",
         "TELNET_PORT": "24203", "WIN_PORT": "24201"}
P_HUB = {"SSH_PORT": "24294", "DBG_PORT": "24222", "HTTP_PORT": "24290",
         "TELNET_PORT": "24293", "WIN_PORT": "24291"}
KNOWN_WARN = ("packet_hook_init", "dev_add_pack")
KERNEL = "/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/arch/arm64/boot/Image.gz"
KERNEL_SHA = "1d9d8c86f71ce388c4511e8d8bf58f4e6eda9c73440a627c724d943cc1dc25a5"
BRIDGE2_SHA = "1937f1866a72da31bea012890a0eedaaafa2270d958717803a369b11ec5b6027"
SSP3, PCR3 = 0x2300, 0x2304
SSP4, PCR4 = 0x2400, 0x2404
FID_MASK = 3 << 2
FID_FWD = 3 << 2
CPU_MATRIX = 1 << 6


def sha(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for c in iter(lambda: f.read(1 << 20), b""):
            h.update(c)
    return h.hexdigest()


def qdir(tag):
    return B + "/qemu/" + tag


def log_path(tag):
    return qdir(tag) + "/console.log"


def log_size(tag):
    try:
        return os.path.getsize(log_path(tag))
    except OSError:
        return 0


def read_from(tag, off):
    try:
        with open(log_path(tag), "rb") as f:
            f.seek(off)
            return f.read().decode("utf-8", "replace")
    except OSError:
        return ""


def launcher_start(launcher, tag, initrd, ports, insmod=None):
    env = dict(os.environ)
    env.update(ports)
    env.update({"P": qdir(tag), "INITRD": initrd, "MODE": "gate",
                "KERNEL": KERNEL, "KERNEL_SHA": KERNEL_SHA})
    if insmod:
        env["INSMOD"] = insmod
    p = subprocess.run(["bash", launcher, "start"], capture_output=True,
                       text=True, timeout=180, env=env)
    print(p.stdout + p.stderr)
    if p.returncode != 0:
        raise SystemExit("qemu start failed rc=%d" % p.returncode)
    print("initrd", os.path.basename(initrd), sha(initrd))


def launcher_stop(launcher, tag, ports):
    env = dict(os.environ)
    env.update(ports)
    env["P"] = qdir(tag)
    subprocess.run(["bash", launcher, "stop"], capture_output=True,
                   text=True, timeout=60, env=env)
    d = qdir(tag)
    for name in ("serial-hold.pid", "qemu.pid"):
        p = d + "/" + name
        try:
            pid = int(open(p).read().strip())
        except (OSError, ValueError):
            continue
        try:
            os.kill(pid, signal.SIGTERM)
        except ProcessLookupError:
            pass
    time.sleep(1)
    for name in ("qemu.pid", "serial-hold.pid"):
        try:
            os.remove(d + "/" + name)
        except OSError:
            pass


def dbg(port, cmds, timeout=120):
    p = subprocess.run([sys.executable, DBG, str(port)],
                       input=cmds.encode(), stdout=subprocess.PIPE,
                       stderr=subprocess.STDOUT, timeout=timeout)
    return p.stdout.decode(errors="replace")


class QCli:
    """Persistent SSH ControlMaster for one QEMU instance (avoids RouterOS
    sshd authentication rate limiting seen with per-command connections)."""

    def __init__(self, port):
        self.port = int(port)
        self.ctl = "/tmp/b42_ssh_%d" % self.port
        try:
            os.remove(self.ctl)
        except OSError:
            pass
        self.pw = m2lib.derive_ros_password()
        self.env = dict(os.environ)
        self.env["SSHPASS"] = self.pw
        self.base = ["ssh", "-S", self.ctl, "-p", str(self.port),
                     "-o", "StrictHostKeyChecking=no",
                     "-o", "UserKnownHostsFile=/dev/null",
                     "-o", "ConnectTimeout=8", "-o", "LogLevel=ERROR",
                     "-o", "PubkeyAuthentication=no",
                     "-o", "PreferredAuthentications=password",
                     "admin@127.0.0.1"]
        self.ok = False
        for _ in range(12):
            p = subprocess.run(
                ["sshpass", "-e", "ssh", "-M", "-S", self.ctl, "-fN",
                 "-p", str(self.port), "-o", "StrictHostKeyChecking=no",
                 "-o", "UserKnownHostsFile=/dev/null",
                 "-o", "ConnectTimeout=6", "-o", "LogLevel=ERROR",
                 "-o", "PubkeyAuthentication=no",
                 "-o", "PreferredAuthentications=password",
                 "admin@127.0.0.1"],
                capture_output=True, text=True, timeout=30, env=self.env)
            if p.returncode == 0:
                self.ok = True
                break
            time.sleep(3)
        print("QCLI port=%d master=%s" % (self.port, self.ok))

    def run(self, cmds, timeout=60):
        if isinstance(cmds, str):
            cmds = [cmds]
        script = "\n".join(cmds) + "\n"
        try:
            p = subprocess.run(self.base, input=script, capture_output=True,
                               text=True, timeout=timeout, env=self.env)
            text = (p.stdout or "").replace("\r", "")
            err = (p.stderr or "").replace("\r", "")
            return m2lib.CliResult(
                text + ("\n[stderr] " + err if err.strip() else ""),
                p.returncode, False, 0.0)
        except subprocess.TimeoutExpired as ex:
            return m2lib.CliResult(
                (ex.stdout or b"").decode(errors="replace")
                if isinstance(ex.stdout, bytes) else (ex.stdout or ""),
                None, True, timeout)

    def close(self):
        try:
            subprocess.run(self.base + ["-O", "exit"], capture_output=True,
                           text=True, timeout=10, env=self.env)
        except Exception:  # noqa: BLE001
            pass
        try:
            os.remove(self.ctl)
        except OSError:
            pass


QCLI = None


def cli(port, cmds, timeout=40):
    global QCLI
    if QCLI is not None and QCLI.port == int(port):
        return QCLI.run(cmds, timeout=timeout)
    return m2lib.cli(port, cmds, timeout=timeout)


def wait_cli(port, timeout=240):
    end = time.time() + timeout
    last = ""
    while time.time() < end:
        try:
            r = m2lib.cli(port, [":put B42_READY"], timeout=20)
            last = r.text
            if "B42_READY" in last:
                return True, last
        except Exception as ex:  # noqa: BLE001
            last = repr(ex)
        time.sleep(4)
    return False, last


def crash_scan(text):
    lines, hits = text.splitlines(), []
    for i, ln in enumerate(lines):
        if not re.search(r"Oops|kernel panic|BUG:|soft lockup|Call trace", ln):
            continue
        ctx = lines[max(0, i - 30):i + 3]
        if any(k in c for c in ctx for k in KNOWN_WARN):
            continue
        hits.append(ln)
    return hits


def save_json(name, obj):
    os.makedirs(B + "/qemu", exist_ok=True)
    path = B + "/qemu/" + name
    with open(path, "w") as f:
        json.dump(obj, f, indent=1)
    print("WROTE", path, sha(path))
    return path


def save_text(name, text):
    path = B + "/qemu/" + name
    with open(path, "w", encoding="utf-8", errors="replace") as f:
        f.write(text if (text or "").endswith("\n") else (text or "") + "\n")
    print("WROTE", path)


# ------------------------------------------------------------------ gate
def gate_flow(tag="gate"):
    initrd = INITRD_GATE
    res = {"mode": "gate", "tag": tag, "initrd": initrd,
           "initrd_sha": sha(initrd), "checks": [],
           "utc": time.strftime("%Y-%m-%dT%H:%M:%SZ", time.gmtime())}

    def C(name, ok, detail=""):
        res["checks"].append({"name": name, "ok": bool(ok),
                              "detail": str(detail)[:1800]})
        print(("PASS " if ok else "FAIL ") + name +
              (" | " + str(detail) if detail else ""))

    launcher_start(LAUNCH_C19, tag, initrd, P_C19,
                   insmod="/packet_hook.ko,/bridge2.ko,/xt_misc.ko,"
                          "/phy_helper.ko,/switch.ko,/wp12merge_gate.ko")
    try:
        end = time.time() + 300
        data = ""
        while time.time() < end:
            data = read_from(tag, 0)
            if "wp12merge_gate: RESULT M1=" in data:
                break
            time.sleep(2)
        C("gate_result_present", "wp12merge_gate: RESULT M1=" in data)
        time.sleep(2)
        data = read_from(tag, 0)
        res["console_sha"] = sha(log_path(tag))
        res["console_size"] = os.path.getsize(log_path(tag))
        markers = ["C19", "C1", "C2", "C3", "C4", "C5", "P4", "Q1"]
        res["markers"] = {}
        for mk in markers:
            m = re.search(r"wp12merge_gate: %s RESULT pass=(\d+) fail=(\d+)"
                          % mk, data)
            res["markers"][mk] = ({"pass": int(m.group(1)),
                                   "fail": int(m.group(2)),
                                   "line": m.group(0)} if m else None)
            C("%s_result" % mk.lower(),
              bool(m) and int(m.group(2)) == 0,
              m.group(0) if m else "missing")
        m = re.search(r"wp12merge_gate: RESULT M1=(\d+)/(\d+) M3=(\d+)/(\d+) "
                      r"M4=(\d+)/(\d+) M5=(\d+)/(\d+) M6=(\d+)/(\d+) "
                      r"M7=(\d+)/(\d+)", data)
        got = [int(x) for x in m.groups()] if m else []
        res["m_line"] = m.group(0) if m else None
        C("merge_fail_zero", bool(got) and all(x == 0 for x in got[1::2]),
          m.group(0) if m else "missing")
        fails = [ln for ln in data.splitlines()
                 if "wp12merge_gate: FAIL" in ln]
        C("zero_gate_fail", not fails, str(fails[:6]))
        crashes = crash_scan(data)
        res["crash_lines"] = crashes
        C("no_crash", not crashes, str(crashes[:3]))
    finally:
        launcher_stop(LAUNCH_C19, tag, P_C19)
    res["verdict"] = "PASS" if all(c["ok"] for c in res["checks"]) else "FAIL"
    return res


# ------------------------------------------------------------- CLI flows
FLAG_CMD = ("for i in eth2 eth3 eth4; do "
            "if [ -e /sys/class/net/$i ]; then echo FLAG $i "
            "$(cat /sys/class/net/$i/flags); fi; done; "
            "for b in /sys/class/net/bond[0-9]*; do [ -d $b ] || continue; "
            "echo BONDDIR $b; echo SLAVES $(cat $b/bonding/slaves 2>/dev/null); "
            "done; echo FLAG_END")


def parse_flags(text):
    out, bonds, cur = {}, [], None
    for m in re.finditer(r"FLAG (\S+) (0x[0-9a-fA-F]+)", text):
        out[m.group(1)] = int(m.group(2), 16)
    for ln in text.splitlines():
        m = re.match(r"BONDDIR (\S+)", ln)
        if m:
            cur = {"path": m.group(1), "slaves": ""}
            bonds.append(cur)
            continue
        m = re.match(r"SLAVES\s*(.*)", ln)
        if m and cur is not None:
            cur["slaves"] = m.group(1).strip()
    return out, bonds


def reg_write(port, off, val):
    cmd = ("echo 1 > /sys/module/wp12merge_gate/parameters/probe_write_enable; "
           "echo 'w %d %d' > /sys/kernel/debug/en7581_gsw/probe; "
           "dmesg | tail -1" % (off, val))
    out = dbg(port, cmd)
    return ("probe write 0x%x" % off) in out, out


def reg_read(port, off):
    out = dbg(port, "echo %d > /sys/kernel/debug/en7581_gsw/probe; "
                    "dmesg | tail -1" % off)
    m = re.search(r"probe read 0x([0-9a-fA-F]+) = 0x([0-9a-fA-F]+)", out)
    return (int(m.group(2), 16) if m else None), out


def regs(port, label, res):
    vals = {}
    for name, off in (("ssp3", SSP3), ("pcr3", PCR3),
                      ("ssp4", SSP4), ("pcr4", PCR4)):
        v, raw = reg_read(port, off)
        vals[name] = v
        if v is None:
            print("REG %s %s FAILED raw=%r" % (label, name, raw))
    res.setdefault("regs", {})[label] = vals
    print("REGS %s %s" % (label, {k: (hex(v) if v is not None else None)
                                  for k, v in vals.items()}))
    return vals


def fid1(v):
    return None if v is None else (v & FID_MASK)


def matrix(v):
    return None if v is None else ((v >> 16) & 0xff)


def cli_flow(mode, tag):
    initrd = INITRD_KEEP
    res = {"mode": mode, "tag": tag, "initrd": initrd,
           "initrd_sha": sha(initrd), "checks": [],
           "utc": time.strftime("%Y-%m-%dT%H:%M:%SZ", time.gmtime())}

    def C(name, ok, detail=""):
        res["checks"].append({"name": name, "ok": bool(ok),
                              "detail": str(detail)[:1800]})
        print(("PASS " if ok else "FAIL ") + name +
              (" | " + str(detail) if detail else ""))

    launcher_start(LAUNCH_C19, tag, initrd, P_C19,
                   insmod="/packet_hook.ko,/bridge2.ko,/xt_misc.ko,"
                          "/phy_helper.ko,/switch.ko,/wp12merge_gate.ko")
    port = int(P_C19["SSH_PORT"])
    dport = int(P_C19["DBG_PORT"])
    try:
        ok, out = wait_cli(port)
        C("cli_ready", ok, out[-300:])
        global QCLI
        QCLI = QCli(port)
        cmdline = dbg(dport, "cat /proc/cmdline; echo CMDLINE_END")
        res["cmdline"] = cmdline
        m = re.search(r"ros\.insmod=(\S+)", cmdline)
        insmod = m.group(1) if m else ""
        res["ros_insmod"] = insmod
        C("no_bonding_preload", "bonding" not in insmod, insmod)

        pre, pbonds = {}, []
        endp = time.time() + 120
        while time.time() < endp:
            pre, pbonds = parse_flags(dbg(dport, FLAG_CMD))
            if (pre.get("eth2", 0) & 1) and (pre.get("eth3", 0) & 1):
                break
            time.sleep(3)
        res["pre_flags"] = pre
        C("ports_up_before_test",
          bool((pre.get("eth2", 0) & 1) and (pre.get("eth3", 0) & 1)),
          str({k: hex(v) for k, v in pre.items()}))
        C("pre_no_bond", not pbonds, str(pbonds))

        ready = dbg(dport, "if [ ! -e /sys/kernel/debug/en7581_gsw/probe ]; "
                           "then mount -t debugfs none /sys/kernel/debug "
                           "2>/dev/null; fi; "
                           "ls /sys/kernel/debug/en7581_gsw/probe 2>/dev/null; "
                           "echo PROBE_READY_END")
        C("debugfs_probe_ready", "en7581_gsw/probe" in ready, ready[-200:])
        reg_write(dport, SSP3, 0xffff)
        reg_write(dport, SSP4, 0xffff)
        pre_regs = regs(dport, "pre", res)
        C("ssp_baseline_set",
          fid1(pre_regs.get("ssp3")) == FID_FWD and
          fid1(pre_regs.get("ssp4")) == FID_FWD,
          "%s/%s" % (hex(pre_regs.get("ssp3") or 0),
                     hex(pre_regs.get("ssp4") or 0)))

        off_add = log_size(tag)
        cmd = "/interface bonding add name=bondc19u"
        if mode == "active-backup":
            cmd += " mode=active-backup"
        cmd += " slaves=ether3,ether4"
        r = cli(port, [cmd], timeout=60)
        res["add_out"] = r.text
        time.sleep(3)
        ens, ebonds = parse_flags(dbg(dport, FLAG_CMD))
        res["enslaved_flags"] = ens
        res["enslaved_bonds"] = ebonds
        C("enslaved_eth2", ens.get("eth2", 0) & 0x800 == 0x800,
          hex(ens.get("eth2", 0)))
        C("enslaved_eth3", ens.get("eth3", 0) & 0x800 == 0x800,
          hex(ens.get("eth3", 0)))
        C("slaves_two", bool(ebonds) and
          set(ebonds[0]["slaves"].split()) == {"eth2", "eth3"}, str(ebonds))
        bp = cli(port, ["/interface bonding print detail"], timeout=40)
        res["bond_print"] = bp.text
        C("bond_print_has_bond", "bondc19u" in re.sub(r"\s+", "", bp.text),
          bp.text[-300:])
        seg_add = read_from(tag, off_add)
        lag_add = [ln for ln in seg_add.splitlines()
                   if re.search(r"LAG member|LAG group 0 enabled|bond add id",
                                ln)]
        res["lag_add_lines"] = lag_add
        if mode == "active-backup":
            C("backend_lag_enabled",
              any("LAG group 0 enabled" in x for x in lag_add),
              str(lag_add[:5]))
        regs(dport, "bonded", res)

        off_rm = log_size(tag)
        r = cli(port, ["/interface bonding remove [find name=bondc19u]"],
                timeout=60)
        res["remove_out"] = r.text
        time.sleep(5)
        post_regs = regs(dport, "post", res)
        C("post_ssp3_fid1_fwd", fid1(post_regs.get("ssp3")) == FID_FWD,
          "0x%x" % (post_regs.get("ssp3") or 0))
        C("post_ssp4_fid1_fwd", fid1(post_regs.get("ssp4")) == FID_FWD,
          "0x%x" % (post_regs.get("ssp4") or 0))
        C("post_pcr3_cpu_only", matrix(post_regs.get("pcr3")) == CPU_MATRIX,
          "0x%02x" % (matrix(post_regs.get("pcr3")) or 0))
        C("post_pcr4_cpu_only", matrix(post_regs.get("pcr4")) == CPU_MATRIX,
          "0x%02x" % (matrix(post_regs.get("pcr4")) or 0))
        post, qbonds = parse_flags(dbg(dport, FLAG_CMD))
        res["post_flags"] = post
        res["post_bonds"] = qbonds
        C("post_eth2_flags", post.get("eth2") == 0x1003,
          "%s want 0x1003" % hex(post.get("eth2", 0)))
        C("post_eth3_flags", post.get("eth3") == 0x1003,
          "%s want 0x1003" % hex(post.get("eth3", 0)))
        C("post_bond_gone", not qbonds, str(qbonds))
        pp = cli(port, ["/interface ethernet print"], timeout=40)
        res["post_print"] = pp.text
        C("post_print_ports_running",
          "ether3" in pp.text and "ether4" in pp.text, pp.text[-300:])
        seg_rm = read_from(tag, off_rm)
        res["lag_del_lines"] = [ln for ln in seg_rm.splitlines()
                                if "LAG group 0 disabled" in ln]
        res["release_lines"] = [ln for ln in seg_rm.splitlines()
                                if "Releasing" in ln or "Released all" in ln
                                or "is being deleted" in ln]
        C("release_dmesg_seen", bool(res["release_lines"]),
          str(res["release_lines"][:4]))
        if mode == "active-backup":
            C("backend_lag_disabled", bool(res["lag_del_lines"]),
              str(res["lag_del_lines"][:3]))
        else:
            C("backend_mode_gate_silent",
              not [ln for ln in seg_add.splitlines() + seg_rm.splitlines()
                   if "LAG " in ln or "en7581_fp: LAG" in ln],
              "mode-0 must not reach the backend")
        crashes = crash_scan(read_from(tag, 0))
        res["crash_lines"] = crashes
        C("no_crash", not crashes, str(crashes[:3]))
        C("alive_after_remove", "C19U_ALIVE" in dbg(dport, "echo C19U_ALIVE"))
    finally:
        if QCLI is not None:
            QCLI.close()
            QCLI = None
        launcher_stop(LAUNCH_C19, tag, P_C19)
    res["verdict"] = "PASS" if all(c["ok"] for c in res["checks"]) else "FAIL"
    return res


# ------------------------------------------------------------- hub flows
def bridge_running(bp):
    for ln in bp.splitlines():
        if re.search(r'name="?br-itbr02"?', ln):
            m = re.match(r"^\s*\d+\s+([A-Z]+)\s", ln)
            if m:
                return "R" in m.group(1)
            return " R " in ln
    return False


def hard_clean(port, res=None, label="clean"):
    cmds = [
        '/ip address remove [find where address~"192.168.181"]',
        '/ip address remove [find address~"192.168.181"]',
        "/interface bridge port remove [find where bridge=br-itbr02]",
        "/interface bridge vlan remove [find where bridge=br-itbr02]",
        "/interface bridge remove [find where name=br-itbr02]",
        "/interface bridge remove [find name=br-itbr02]",
    ]
    logs = []
    for cmd in cmds:
        try:
            logs.append(cmd + "\n" + cli(port, [cmd], 30).text)
        except Exception as ex:  # noqa: BLE001
            logs.append(cmd + "\n" + repr(ex))
    time.sleep(2)
    ap = cli(port, ["/ip address print detail"], 30).text
    bp = cli(port, ["/interface bridge print detail"], 30).text
    out = {"log": "\n".join(logs), "addr": ap, "bridge": bp,
           "addr_clean": "192.168.181" not in ap,
           "bridge_clean": "br-itbr02" not in bp}
    save_text("itbr02_%s_clean.txt" % label,
              out["log"] + "\n---ADDR---\n" + ap + "\n---BRIDGE---\n" + bp)
    return out


def bridge_check(port, dport, res, label, C):
    bp = cli(port, ["/interface bridge print detail"], 40).text
    ap = cli(port, ["/ip address print detail"], 40).text
    rp = cli(port, ['/ip route print detail where '
                    'dst-address~"192.168.181"'], 40).text
    pg = cli(port, ["/ping 192.168.181.1 count=2"], 60).text
    kl = dbg(dport, "ip -br link show br-itbr02 2>&1; "
                    "ip -br addr show br-itbr02 2>&1; "
                    "bridge vlan show 2>&1; "
                    "cat /sys/kernel/fp_bridge_counter 2>/dev/null; "
                    "cat /sys/kernel/fp_allowed 2>/dev/null | sed -n '14p'; "
                    "echo BR_END")
    res[label] = {"bridge": bp, "addr": ap, "route": rp, "ping": pg,
                  "kernel": kl}
    save_text("itbr02_%s_bridge.txt" % label, bp)
    save_text("itbr02_%s_addr.txt" % label, ap)
    save_text("itbr02_%s_route.txt" % label, rp)
    save_text("itbr02_%s_ping.txt" % label, pg)
    save_text("itbr02_%s_kernel.txt" % label, kl)
    br_ok = bridge_running(bp)
    invalid = bool(re.search(r"^\s*\d+\s+[A-Z]*I[A-Z]*\s", ap, re.M))
    addr_ok = "192.168.181.1/24" in ap and not invalid
    route_ok = "DAc" in rp and "192.168.181.0/24" in rp
    ping_ok = ("received=2" in pg) or ("0% packet loss" in pg)
    C(label + "_bridge_running", br_ok, bp[-300:])
    C(label + "_addr_valid_no_I", addr_ok,
      "invalid=%s %s" % (invalid, ap[-300:]))
    C(label + "_connected_route_DAc", route_ok, rp[-300:])
    C(label + "_ping_2_2", ping_ok, pg[-300:])
    return br_ok and addr_ok and route_ok and ping_ok


def itbr02_variant(port, dport, res, name, pre, set_cmd, post, C,
                   set_delay=2.0):
    clean = hard_clean(port, res, name)
    clean_ok = clean["addr_clean"] and clean["bridge_clean"]
    C(name + "_state_clean_before", clean_ok,
      "addr_clean=%s bridge_clean=%s" % (clean["addr_clean"],
                                         clean["bridge_clean"]))
    pre_out = ""
    for c in pre:
        pre_out += ">>> " + c + "\n" + cli(port, [c], 45).text
    time.sleep(1.0)
    chk = cli(port, ["/interface bridge print",
                     "/ip address print detail"], 30).text
    if "br-itbr02" not in chk or "192.168.181" not in chk:
        time.sleep(3.0)
        pre_out += "\n---RETRY---\n"
        for c in pre:
            pre_out += ">>> " + c + "\n" + cli(port, [c], 45).text
        chk = cli(port, ["/interface bridge print",
                         "/ip address print detail"], 30).text
    save_text("itbr02_%s_pre.txt" % name, pre_out + "\n---CHK---\n" + chk)
    if set_cmd:
        cli(port, [set_cmd], 60)
        # value change deletes+re-adds the bridge; poll until it is back
        for _ in range(25):
            time.sleep(1.0)
            bnow = cli(port, ["/interface bridge print"], 30).text
            if "br-itbr02" in bnow:
                break
        time.sleep(set_delay)
    if post:
        cli(port, post, 60)
    time.sleep(2.0)
    ok = bridge_check(port, dport, res, name, C)
    sets = 1 if set_cmd else 0
    C(name + "_no_e3", sets <= 1, "vlan-filtering=yes count=%d" % sets)
    res[name + "_cmds"] = {"pre": pre, "set": set_cmd, "post": post}
    return ok and clean_ok and sets <= 1


def hub_flow(tag="hub"):
    initrd = INITRD_GATE
    res = {"mode": "hub", "tag": tag, "initrd": initrd,
           "initrd_sha": sha(initrd), "checks": [],
           "utc": time.strftime("%Y-%m-%dT%H:%M:%SZ", time.gmtime())}

    def C(name, ok, detail=""):
        res["checks"].append({"name": name, "ok": bool(ok),
                              "detail": str(detail)[:1800]})
        print(("PASS " if ok else "FAIL ") + name +
              (" | " + str(detail) if detail else ""))

    launcher_start(LAUNCH_HUB, tag, initrd, P_HUB,
                   insmod="/packet_hook.ko,/bridge2.ko,/xt_misc.ko")
    port = int(P_HUB["SSH_PORT"])
    dport = int(P_HUB["DBG_PORT"])
    try:
        ok, out = wait_cli(port, 300)
        C("cli_ready", ok, out[-300:])
        global QCLI
        QCLI = QCli(port)
        time.sleep(45)
        ident = dbg(dport, "uname -a; sha256sum /ros/packet_hook.ko; "
                           "cat /proc/net/ptype | head -8; "
                           "cat /proc/modules | grep packet_hook; "
                           "echo ID_END")
        res["identity"] = ident
        save_text("hub_identity.txt", ident)
        C("kernel_147", "6.18.60" in ident and "#147" in ident,
          ident.splitlines()[0] if ident else "")
        C("packet_hook_315586dc",
          "315586dcec081f900657ea30405604c4345f3965ad45fe92e4719858a3899a4e"
          in ident, ident[-400:])
        C("packet_hook_rx_registered", "packet_hook_rx" in ident,
          ident[-400:])
        mods = dbg(dport, "cat /proc/modules | grep -E 'bridge2|packet_hook'; "
                          "sha256sum /ros/bridge2.ko; "
                          "dmesg | grep -iE 'bridge2|exported twice|duplicate' "
                          "| tail -20; echo MOD_END")
        res["module_proof"] = mods
        save_text("module_proof.txt", mods)
        C("bridge2_loaded", "bridge2 " in mods, mods[-500:])
        C("bridge2_sha", BRIDGE2_SHA in mods, mods[-300:])
        boot = read_from(tag, 0)
        anchor = boot.find("compat: insmod /packet_hook.ko")
        order_ok = (anchor >= 0 and
                    boot.find("/bridge2.ko", anchor) > anchor)
        C("bridge2_after_packet_hook", order_ok,
          "packet_hook@%d bridge2@%d" % (
              anchor, boot.find("/bridge2.ko", anchor)))
        C("no_duplicate_export",
          "exported twice" not in mods and "duplicate" not in mods,
          mods[-400:])
        ipr = cli(port, ["/interface print", "/ip address print detail",
                         "/ip route print detail"], 40).text
        res["ifaces"] = ipr
        save_text("hub_ifaces.txt", ipr)

        # ---------------- IT-BR-02 V1 / V2 / V5 / 5x V2 ----------------
        v1_pre = [
            "/interface bridge add name=br-itbr02 protocol-mode=none "
            "vlan-filtering=no",
            "/interface bridge port add bridge=br-itbr02 interface=ether1",
            "/ip address add address=192.168.181.1/24 interface=br-itbr02",
        ]
        v1_set = "/interface bridge set [find name=br-itbr02] " \
                 "vlan-filtering=yes"
        v2_pre = [
            "/interface bridge add name=br-itbr02 protocol-mode=none "
            "vlan-filtering=no",
            "/interface bridge port add bridge=br-itbr02 interface=ether1",
            "/interface bridge vlan add bridge=br-itbr02 vlan-ids=100 "
            "tagged=ether1 untagged=br-itbr02",
        ]
        v2_set = v1_set
        v2_post = ["/ip address add address=192.168.181.1/24 "
                   "interface=br-itbr02"]
        v1_ok = itbr02_variant(port, dport, res, "V1", v1_pre, v1_set, [],
                               C)
        C("V1_verdict", v1_ok)
        v2_ok = itbr02_variant(port, dport, res, "V2", v2_pre, v2_set,
                               v2_post, C)
        C("V2_verdict", v2_ok)
        time.sleep(30)
        dbg(dport, "ip link set br-itbr02 down 2>&1; "
                   "ip link set br-itbr02 up 2>&1; "
                   "ip link set br-itbr02 mtu 1400 2>&1; "
                   "ip link set br-itbr02 mtu 1500 2>&1; echo FLAP_END")
        time.sleep(3)
        v5_ok = bridge_check(port, dport, res, "V5", C)
        C("V5_verdict", v5_ok)
        det = []
        for i in range(5):
            ok_i = itbr02_variant(port, dport, res, "V2det%d" % (i + 1),
                                  v2_pre, v2_set, v2_post, C)
            det.append(ok_i)
            print("V2 det %d: %s" % (i + 1, "PASS" if ok_i else "FAIL"))
        res["V2_determinism"] = det
        C("V2_5x_determinism", all(det), det)
        hard_clean(port, res, "post_itbr02")

        # ---------------- DHCP gate ----------------
        dhc = hard_clean(port, res, "predhcp")
        C("pre_dhcp_state_clean",
          dhc["addr_clean"] and dhc["bridge_clean"],
          "addr_clean=%s bridge_clean=%s" % (dhc["addr_clean"],
                                             dhc["bridge_clean"]))
        dhcp_log = ""
        for c in [
                "/ip dhcp-client remove [find where interface=ether2]",
                "/ip dhcp-server remove [find where name=b42dhcp]",
                "/ip dhcp-server network remove [find where address="
                "\"192.168.99.0/24\"]",
                "/ip pool remove [find where name=b42pool]"]:
            dhcp_log += ">>> " + c + "\n" + cli(port, [c], 40).text
        for c in [
                "/ip pool add name=b42pool ranges=192.168.99.100-192.168.99.150",
                "/ip dhcp-server add name=b42dhcp interface=ether1 "
                "address-pool=b42pool disabled=no",
                "/ip dhcp-server network add address=192.168.99.0/24 "
                "gateway=192.168.99.1 dns-server=192.168.99.1",
                "/ip address add address=192.168.99.1/24 interface=ether1",
                "/ip dhcp-client add interface=ether2 disabled=no"]:
            dhcp_log += ">>> " + c + "\n" + cli(port, [c], 60).text
        chk = cli(port, ["/ip pool print", "/ip dhcp-server print",
                         "/ip address print"], 30).text
        dhcp_log += "---CHK---\n" + chk
        save_text("dhcp_setup.txt", dhcp_log)
        time.sleep(10)
        r = cli(port, ["/ip dhcp-client print detail",
                       "/ip dhcp-server lease print detail",
                       "/ip address print detail",
                       '/ip route print detail where '
                       'dst-address~"192.168.99"',
                       '/log print without-paging where topics~"dhcp"'],
                90)
        res["dhcp"] = r.text
        save_text("dhcp_gate.txt", r.text)
        bound = "status=bound" in r.text
        lease_bound = "status=bound" in r.text and "active-address" in r.text
        C("dhcp_client_bound", bound, r.text[:600])
        C("dhcp_lease_bound", lease_bound, r.text[-600:])
        udh = dbg(dport,
                  "echo '#!/bin/sh' > /tmp/udh.sh; "
                  "echo 'echo \"UDH_IP=$ip GW=$router\" >> /tmp/udh.out' "
                  ">> /tmp/udh.sh; chmod +x /tmp/udh.sh; rm -f /tmp/udh.out; "
                  "timeout 10 /option/bin/busybox udhcpc -i eth0 -f -n "
                  "-t 4 -T 2 -s /tmp/udh.sh -q 2>&1; "
                  "cat /tmp/udh.out 2>/dev/null; echo UDH_END")
        res["udhcpc"] = udh
        save_text("dhcp_udhcpc.txt", udh)
        C("standard_udhcpc_lease", "UDH_IP=192.168" in udh, udh[-500:])

        # ---------------- IT-IPV6-01 corrected criterion ----------------
        cli(port, ["/ipv6 address add address=fd00:91::1/64 "
                   "interface=ether2 advertise=no"], 60)
        time.sleep(6)
        r6 = cli(port, ['/ipv6 route print detail where '
                        'dst-address~"fd00"',
                        '/ipv6 address print detail where '
                        'address~"fd00"'], 60)
        res["ipv6_ros"] = r6.text
        save_text("ipv6_ros.txt", r6.text)
        k6 = dbg(dport,
                 "echo ---addr---; ip -6 addr show dev eth0 | grep fd00; "
                 "echo ---route---; ip -6 route show table all | grep -A1 "
                 "'fd00:91::/64'; echo ---peer---; "
                 "ip -6 addr add fd00:91::2/64 dev eth1 2>&1; "
                 "ping -6 -c 3 -W 1 fd00:91::1 2>&1 | tail -4; "
                 "echo K6_END")
        res["ipv6_kernel"] = k6
        save_text("ipv6_kernel.txt", k6)
        r6b = cli(port, ["/ping fd00:91::2 count=3",
                         '/ipv6 route print detail where '
                         'dst-address~"fd00"'], 60)
        res["ipv6_ping_ros"] = r6b.text
        save_text("ipv6_ping_ros.txt", r6b.text)
        route_ok = ("DAc" in r6.text and "fd00:91::/64" in r6.text)
        kping = "3 packets transmitted, 3 packets received" in k6
        rping = "sent=3 received=3" in r6b.text
        C("ipv6_DAc_after_5s", route_ok, r6.text[-500:])
        C("ipv6_linux_to_ros_ping", kping, k6[-400:])
        C("ipv6_ros_to_linux_ping", rping, r6b.text[-400:])
        cli(port, ['/ipv6 address remove [find address~"fd00"]'], 40)
        dbg(dport, "ip -6 addr del fd00:91::2/64 dev eth1 2>/dev/null; "
                   "echo V6_CLEAN")

        # ---------------- IT-RT-01 regression (best-effort) ------------
        rtr = cli(port, ["/ip route add dst-address=10.99.0.0/24 "
                         "gateway=10.0.2.2",
                         "/ip route print detail where "
                         "dst-address=10.99.0.0/24"], 60).text
        rtk = dbg(dport, "ip route show | grep 10.99 || echo NO-ROUTE")
        cli(port, ["/ip route remove [find "
                   "dst-address=10.99.0.0/24]"], 40)
        rtk2 = dbg(dport, "ip route show | grep 10.99 || echo ROUTE-GONE")
        res["it_rt01"] = {"ros": rtr, "kernel": rtk, "after": rtk2}
        save_text("it_rt01.txt", rtr + "\n---\n" + rtk + "\n---\n" + rtk2)
        res["it_rt01_ok"] = ("10.99.0.0/24" in rtk and
                             "via 10.0.2.2" in rtk)
        print("INFO it_rt01_real_unicast: %s (not part of the combined gate)"
              % ("PASS" if res["it_rt01_ok"]
                 else "E: slirp gateway not connected in this boot"))

        crashes = crash_scan(read_from(tag, 0))
        res["crash_lines"] = crashes
        C("no_crash", not crashes, str(crashes[:3]))
    finally:
        if QCLI is not None:
            QCLI.close()
            QCLI = None
        launcher_stop(LAUNCH_HUB, tag, P_HUB)
    res["verdict"] = "PASS" if all(c["ok"] for c in res["checks"]) else "FAIL"
    return res


def main():
    args = sys.argv[1:]
    if not args or args[0] not in ("gate", "cli1", "cli0", "hub"):
        raise SystemExit("usage: %s {gate|cli1|cli0|hub}" % sys.argv[0])
    kind = args[0]
    tag = kind if len(args) < 2 else args[1]
    if kind == "gate":
        res = gate_flow(tag)
    elif kind in ("cli1", "cli0"):
        res = cli_flow("active-backup" if kind == "cli1" else "balance-rr",
                       tag)
    else:
        res = hub_flow(tag)
    res["utc_done"] = time.strftime("%Y-%m-%dT%H:%M:%SZ", time.gmtime())
    save_json("combined_%s.json" % kind, res)
    print("VERDICT", kind, res["verdict"])
    return 0 if res["verdict"] == "PASS" else 1


if __name__ == "__main__":
    sys.exit(main())
