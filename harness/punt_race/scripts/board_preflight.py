#!/usr/bin/env python3
"""Boot #47 preflight for the S-11r3 board run (read-only).

Checks the exact Boot #46 preconditions: official CLI + dbgsh reachable,
lan2/lan3 link-ok (short in place), no leftover bridge/bond objects,
fp_allowed line 14 = 1, GSW debugfs atu/matrix present, ethtool MIB names,
no kernel crash signature.  Writes preflight.json and exits nonzero on any
critical failure.  Nothing is created or removed.
"""
import argparse
import json
import os
import re
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from punt_cli import CliSession, dbgsh  # noqa: E402

BOARD = "192.168.50.136"


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--host", default=BOARD)
    ap.add_argument("--ssh-port", type=int, default=22)
    ap.add_argument("--dbg-port", type=int, default=2222)
    ap.add_argument("--out", required=True)
    a = ap.parse_args()
    os.makedirs(a.out, exist_ok=True)
    res = {"utc": time.strftime("%Y-%m-%dT%H:%M:%SZ", time.gmtime()),
           "checks": {}}

    def chk(name, ok, detail="", optional=False):
        res["checks"][name] = {"ok": bool(ok), "optional": optional,
                               "detail": str(detail)[:600]}
        print("%-42s %s %s" % (name, "PASS" if ok else "FAIL", str(detail)[:80]))

    try:
        c = CliSession(a.host, a.ssh_port).connect(timeout=40)
    except Exception as e:  # noqa: BLE001
        chk("cli_connect", False, e)
        c = None
    try:
        if c:
            ident = c.run("/system identity print", timeout=30)
            chk("cli_identity", "name:" in (ident or ""), ident)
            res["identity"] = ident
            mon = c.run("/interface ethernet monitor ether3,lan2,lan3,lan4 "
                        "once", timeout=45)
            res["monitor"] = mon
            st = {}
            lines = (mon or "").split("\n")
            for i, ln in enumerate(lines):
                if "name:" in ln:
                    names = ln.split("name:", 1)[1].split()
                    for j in range(i + 1, min(i + 4, len(lines))):
                        if "status:" in lines[j]:
                            vals = lines[j].split("status:", 1)[1].split()
                            for k, nm in enumerate(names):
                                if k < len(vals):
                                    st[nm] = vals[k]
                            break
            res["links"] = st
            chk("lan2_link_ok", st.get("lan2") == "link-ok", st)
            chk("lan3_link_ok", st.get("lan3") == "link-ok", st)
            chk("ether3_link_ok", st.get("ether3") == "link-ok", st,
                optional=True)
            br = c.run("/interface bridge print", timeout=30)
            bd = c.run("/interface bonding print", timeout=30)
            res["bridge_print"] = br
            res["bonding_print"] = bd
            chk("no_leftover_bridge", "name=" not in (br or ""), br[:200])
            chk("no_leftover_bond", "name=" not in (bd or ""), bd[:200])
            brdetail = c.run("/interface ethernet print detail", timeout=30)
            res["ethernet"] = brdetail
            m = re.search(r'name="lan3"[^\n]*\n?[^\n]*mac-address='
                          r'([0-9A-Fa-f:]{17})', brdetail or "")
            if not m:
                # blocks are multi-line; fall back to a per-block scan
                for blk in re.split(r"(?m)^\s*\d+\s+", brdetail or ""):
                    if 'name="lan3"' in blk:
                        mm = re.search(r"mac-address=([0-9A-Fa-f:]{17})",
                                       blk)
                        if mm:
                            m = mm
                            break
            res["lan3_mac"] = m.group(1) if m else None
            chk("lan3_mac_discovered", bool(res["lan3_mac"]),
                res.get("lan3_mac"))
            for nm in ("lan2", "lan3"):
                pos = (brdetail or "").find('name="%s"' % nm)
                pre = (brdetail or "")[max(0, pos - 240):pos]
                chk("%s_running_flag" % nm,
                    pos >= 0 and re.search(r"(?m)^\d+\s+R\b", pre) is not None,
                    pre[-120:])
            addr = c.run("/ip address print detail", timeout=30)
            res["addresses"] = addr
            chk("lab_eth3_addr_present", "192.168.70.1" in (addr or ""),
                addr[:300], optional=True)
        # dbgsh side
        k = {}
        for cmd in ("uname -a", "cat /proc/modules",
                    "cat /sys/kernel/fp_allowed",
                    "cat /sys/kernel/fp_bridge_active",
                    "cat /sys/kernel/fp_bridge_counter",
                    "ls /sys/kernel/debug/en7581_gsw",
                    "ethtool -S eth2 2>&1 | busybox grep -E 'rx unicast|rx packet'",
                    "dmesg | grep -cE 'Oops|BUG:|kernel panic'; echo X"):
            out, err = dbgsh(a.host, a.dbg_port, cmd + "; echo __DONE__",
                             timeout=30)
            k[cmd] = out
        res["dbg"] = k
        fp = k.get("cat /sys/kernel/fp_allowed", "")
        m14 = re.search(r"^14:\s*(\d+)", fp, re.M)
        chk("fp_allowed_14_is_1", bool(m14 and m14.group(1) == "1"),
            m14.group(0) if m14 else fp[:200])
        gsw = k.get("ls /sys/kernel/debug/en7581_gsw", "")
        chk("gsw_atu_present", "atu" in gsw, gsw[:200])
        chk("gsw_matrix_present", "matrix" in gsw, gsw[:200])
        res["cpu_mib_present"] = "cpu_mib" in gsw
        chk("gsw_cpu_mib_present", "cpu_mib" in gsw,
            "optional instrumentation absent" if "cpu_mib" not in gsw
            else "instrumented module loaded", optional=True)
        mib = k.get("ethtool -S eth2 2>&1 | busybox grep -E 'rx unicast|rx packet'", "")
        chk("mib_rx_unicast_present", "rx unicast" in mib, mib[:200])
        chk("mib_rx_packet_present", "rx packet" in mib, mib[:200])
        mods = k.get("cat /proc/modules", "")
        for mod in ("packet_hook", "switch", "en7581_fp", "xt_misc"):
            chk("module_%s_live" % mod, mod in mods, mods[:400])
        crash = k.get("dmesg | grep -cE 'Oops|BUG:|kernel panic'; echo X",
                      "")
        cm = re.search(r"^(?:~ #\s*)?(\d+)\s*$", crash, re.M)
        chk("no_kernel_crash", bool(cm and cm.group(1) == "0"), crash)
        # short loop sanity: lan2/lan3 have no ip addresses
        if c:
            addr = res.get("addresses", "")
            chk("lan2_lan3_no_ip",
                not re.search(r"interface=lan[23]\b", addr or ""),
                addr[:400])
    finally:
        if c:
            c.close()
    res["ok"] = all(v["ok"] for v in res["checks"].values()
                    if not v.get("optional"))
    with open(os.path.join(a.out, "preflight.json"), "w",
              encoding="utf-8") as f:
        json.dump(res, f, indent=1, ensure_ascii=False)
    print("PREFLIGHT_%s" % ("PASS" if res["ok"] else "FAIL"))
    return 0 if res["ok"] else 1


if __name__ == "__main__":
    sys.exit(main())
