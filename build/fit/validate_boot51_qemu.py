#!/usr/bin/env python3
"""Boot #51 production-image QEMU validation (S-5).

Covers:
  (a) official /interface ovpn-client add regression: sub-second return,
      client object, ppp alive, ovpn.ko refcount >= 1, /ros/dev/ovpn present;
  (b) capacity / cfg-store: no ENOSPC, /ipv6 menu present, config write+read;
  (c) standard regression: 19-module production load order, module path
      resolution, mesh 0x9aaa wire spot, macsec official add spot.

Env: P (instance dir), SSH_PORT, DBG_PORT.  Evidence goes to P/evidence/.
"""
import json
import os
import re
import sys
import time

sys.path.insert(0, "/home/free/xg-ros/qemu-xg/m2")
import m2lib  # noqa: E402

P = os.environ["P"]
SSH = int(os.environ.get("SSH_PORT", "24964"))
DBG = int(os.environ.get("DBG_PORT", "24965"))
OUT = os.path.join(P, "evidence")
os.makedirs(OUT, exist_ok=True)
CONSOLE = os.path.join(P, "console.log")

EXPECTED_INSMOD = [
    "packet_hook.ko", "phy_helper.ko", "switch.ko", "bridge2.ko",
    "air_en8811h.ko", "en7581_fp.ko", "xt_misc.ko", "cls_linear.ko",
    "cls_fw.ko", "ebtables.ko", "ebtable_filter.ko", "ebtable_nat.ko",
    "portinfo.ko", "ipip.ko", "sit.ko", "ip6_tunnel.ko", "ip6_gre.ko",
    "sch_htb.ko", "imq.ko",
]
checks = []


def C(name, ok, detail=""):
    checks.append({"check": name, "ok": bool(ok), "detail": str(detail)[:3000]})
    print(("PASS " if ok else "FAIL ") + name +
          (" | " + str(detail)[:400] if detail else ""))


def save(name, text):
    with open(os.path.join(OUT, name), "w") as f:
        f.write(text if isinstance(text, str) else repr(text))


def cli(cmds, t=90):
    r = m2lib.cli(SSH, cmds, timeout=t)
    save("cli_last.txt", "rc=%s timed_out=%s dt=%.2f\n%s\n" %
         (r.rc, r.timed_out, r.dt, r.text))
    return r


def dbg(cmd, t=40):
    o = m2lib.dbg(cmd, port=DBG, timeout=t) or ""
    save("dbg_last.txt", o)
    return o


def read_console():
    try:
        return open(CONSOLE, "rb").read().decode("utf-8", "replace")
    except OSError:
        return ""


def main():
    meta = {"p": P, "ssh_port": SSH, "dbg_port": DBG,
            "utc_start": time.strftime("%Y-%m-%dT%H:%M:%SZ", time.gmtime())}

    # ---- 0. pre-state: the compat node must exist before ovpn.ko ----------
    pre = dbg("ls -l /dev/ovpn /ros/dev/ovpn 2>&1; echo '---'; "
              "grep -E 'ovpn|ppp' /proc/modules; echo '---'; "
              "ps | grep -E 'ppp' | grep -v grep; echo PRE_END")
    save("00_pre_ovpn.txt", pre)
    lines = pre.splitlines()
    ros_node = [l for l in lines if "/ros/dev/ovpn" in l and "10, 251" in l]
    host_missing = [l for l in lines if re.search(r"/dev/ovpn: .*(No such|not found)", l)]
    C("pre_chroot_node_present_10_251", bool(ros_node), pre[:600])
    C("pre_host_node_absent_module_unloaded", bool(host_missing), pre[:600])
    C("pre_no_ovpn_module", "ovpn" not in pre.split("---")[1], pre[:600])

    # ---- 1. ipv6 menu + capacity -----------------------------------------
    v6 = cli(["/ipv6 settings print", ":put IPV6_END"], 40)
    save("01_ipv6_menu.txt", v6.text)
    C("ipv6_menu_present", "IPV6_END" in v6.text and
      "bad command name" not in v6.text.lower(), v6.text[-600:])
    res = cli(["/system resource print", ":put RES_END"], 40)
    save("02_resource.txt", res.text)
    m = re.search(r"free-hdd-space:\s*([0-9.]+)\s*([KMGT]?i?B)", res.text)
    free_hdd = float(m.group(1)) if m else -1.0
    C("capacity_free_hdd_positive", m is not None and free_hdd > 0,
      m.group(0) if m else res.text[-400:])

    # ---- 2. cfg-store write + readback -----------------------------------
    cfg = cli(["/system identity set name=xg040g-b51-cfgstore",
               "/system identity print", ":put CFG_END"], 40)
    save("03_cfg_store.txt", cfg.text)
    C("cfg_store_write_readback", "xg040g-b51-cfgstore" in cfg.text,
      cfg.text[-600:])
    cli(["/system identity set name=MikroTik", ":put RESTORE_END"], 40)
    log1 = cli(["/log print without-paging", ":put LOG1_END"], 40)
    save("04_log_after_cfg.txt", log1.text)
    enospc = re.search(r"not enough (storage|space)|cfg store ERROR|No space left",
                       log1.text, re.I)
    C("no_enospc_cfg_store_errors", enospc is None,
      enospc.group(0) if enospc else "clean")
    dm = dbg("dmesg | grep -iE 'no space|enospc|Out of memory' ; echo DMESG_END", 30)
    save("05_dmesg_space.txt", dm)
    C("dmesg_no_space_errors", "no space" not in dm.lower() and
      "enospc" not in dm.lower() and "out of memory" not in dm.lower(), dm[-400:])

    # ---- 3. trigger ppp, then the official ovpn add ----------------------
    cli(["/ppp profile print", ":put TRIG_END"], 40)
    time.sleep(2)
    ppp = dbg("ps | grep -E 'ppp' | grep -v grep; ls -l /ros/dev/ovpn; "
              "echo PPP_END")
    save("06_ppp_up.txt", ppp)
    # One-time test-only credentials (not real accounts); override with env.
    ovpn_user = os.environ.get("OVPN_TEST_USER", "testonly")
    ovpn_pass = os.environ.get("OVPN_TEST_PASSWORD", "testonly")
    ADD = ("/interface ovpn-client add name=qtoc connect-to=192.168.70.2 "
           "port=1194 mode=ip user=%s password=%s auth=sha256 "
           "cipher=aes256-cbc verify-server-certificate=no"
           % (ovpn_user, ovpn_pass))
    add = cli([ADD, ":put ADD_DONE"], 95)
    save("07_add_transcript.txt",
         "rc=%s timed_out=%s dt=%.2f\n%s\n" %
         (add.rc, add.timed_out, add.dt, add.text))
    C("ovpn_add_no_action_timeout", "action timed out" not in add.text,
      add.text[-800:])
    C("ovpn_add_subsecond_to_seconds", (not add.timed_out) and add.dt < 10.0,
      "dt=%.2f rc=%s" % (add.dt, add.rc))
    C("ovpn_add_done_marker", "ADD_DONE" in add.text, add.text[-400:])

    post = dbg("ls -l /dev/ovpn /ros/dev/ovpn 2>&1; echo '---'; "
               "grep ovpn /proc/modules; echo '---'; "
               "ps | grep -E 'ppp' | grep -v grep; echo POST_END")
    save("08_after_add.txt", post)
    host_ok = any("/dev/ovpn" in l and "10, 251" in l for l in post.splitlines()
                  if "/ros/dev/ovpn" not in l)
    ros_ok = any("/ros/dev/ovpn" in l and "10, 251" in l
                 for l in post.splitlines())
    C("post_host_node_present", host_ok, post[:600])
    C("post_chroot_node_present", ros_ok, post[:600])
    mref = re.search(r"ovpn\s+\d+\s+(\d+)\s+-\s+Live", post)
    C("ovpn_module_refcount_ge_1", bool(mref) and int(mref.group(1)) >= 1,
      mref.group(0) if mref else "no ovpn Live line")
    C("ppp_alive_after_add", any("ppp" in l and "grep" not in l
                                 for l in post.split("---")[-1].splitlines()),
      post.split("---")[-1][:400])

    cp = cli(["/interface ovpn-client print detail where name=qtoc",
              ":put CP_END"], 40)
    save("09_client_print.txt", cp.text)
    C("client_object_created", 'name="qtoc"' in cp.text, cp.text[-800:])
    log2 = cli(["/log print without-paging", ":put LOG2_END"], 40)
    save("10_log_after_add.txt", log2.text)
    C("log_device_added_or_ovpn_info",
      ("device added" in log2.text) or ("ovpn,info" in log2.text),
      log2.text[-1200:])

    # ---- 4. 19-module production load order ------------------------------
    con = read_console()
    # Kernel printk output can interleave inside a compat line, e.g.
    #   "compat: insmod [ 1.94] sizeof(struct phy):784\n...\n/bridge2.ko"
    # so find the next /NAME.ko after every "compat: insmod " occurrence.
    got = []
    for m in re.finditer(r"compat: insmod ", con):
        pm = re.search(r"(/[A-Za-z0-9_.-]+\.ko)", con[m.end():m.end() + 8192])
        if pm:
            got.append(os.path.basename(pm.group(1)))
    C("insmod_19_order", got == EXPECTED_INSMOD, "got=%s" % got)
    mods = dbg("cat /proc/modules | grep ' Live ' | wc -l; echo '---'; "
               "cat /proc/modules | awk '{print $1}' | sort | tr '\\n' ' '; "
               "echo MOD_END", 40)
    save("11_proc_modules.txt", mods)
    # At this point: 19 production insmod + roscompat + ovpn (loaded by the
    # official ppp during the add) = 21.  The shell prompt may prefix line 1.
    live = re.search(r"(\d+)", mods.split("---")[0])
    live_n = int(live.group(1)) if live else -1
    C("modules_live_21_19plus_roscompat_ovpn", live_n == 21,
      "live=%d" % live_n)
    modnames = mods.split("---")[-1]
    C("modules_named_19_all_present",
      all((n[:-3] in modnames) for n in EXPECTED_INSMOD), modnames[-800:])

    paths = dbg("ls -l /ros/lib/modules/6.18.60/mesh.ko "
                "/ros/lib/modules/6.18.60/misc/ovpn.ko "
                "/ros/lib/modules/6.18.60/kernel/drivers/net/macsec.ko "
                "/ros/lib/modules/6.18.60/net/l2tp.ko "
                "/ros/lib/modules/6.18.60/kernel/net/sched/sch_htb.ko; "
                "echo PATHS_END", 30)
    save("12_module_paths.txt", paths)
    C("production_module_paths_resolve",
      paths.count("Error") == 0 and "No such file" not in paths and
      all(x in paths for x in ("mesh.ko", "ovpn.ko", "macsec.ko",
                               "l2tp.ko", "sch_htb.ko")), paths[-800:])

    # ---- 5. mesh 0x9aaa wire spot ----------------------------------------
    ifs = dbg("for i in eth0 eth1 eth2 eth3; do [ -r /sys/class/net/$i/address ] "
              "&& echo IF $i $(cat /sys/class/net/$i/address); done; echo IF_END", 30)
    save("13_ifaces.txt", ifs)
    hub = None
    for l in ifs.splitlines():
        m = re.search(r"IF (\S+) (52:54:00:12:35:[0-9a-f]{2})", l)
        if m:
            hub = m.group(1)
            break
    C("hub_port_found", hub is not None, ifs[-500:])
    if hub:
        mesh = dbg("insmod /ros/lib/modules/6.18.60/mesh.ko; "
                   "echo MESH_INSMOD_RC=$?; "
                   "/ros/lib/mesh_probe encap %s 02:11:22:33:44:55 "
                   "MESH-9AAA-PROBE; echo PROBE_RC=$?; "
                   "/ros/lib/mesh_probe cleanup %s; echo CLEAN_RC=$?; "
                   "rmmod mesh; echo RMMOD_RC=$?" % (hub, hub), 60)
        save("14_mesh_probe.txt", mesh)
        C("mesh_insmod_probe_cleanup",
          "MESH_INSMOD_RC=0" in mesh and "PROBE_RC=0" in mesh and
          "RESULT PASS: 0 failure(s)" in mesh and "CLEAN_RC=0" in mesh and
          "RMMOD_RC=0" in mesh, mesh[-1200:])
        time.sleep(1.5)
        pattern = bytes.fromhex("ffffffffffff0211223344559aaa")
        wire = {}
        for hp in ("hub2.pcap", "hub3.pcap"):
            try:
                data = open(os.path.join(P, hp), "rb").read()
            except OSError:
                data = b""
            wire[hp] = pattern in data
        save("15_mesh_wire.txt", json.dumps(wire))
        C("mesh_9aaa_wire_both_hubports", all(wire.values()), wire)

    # ---- 6. macsec official add spot (daemon loads macsec.ko by path) ----
    CAK = "00112233445566778899aabbccddeeff"
    CKN = "0102030405060708090a0b0c0d0e0f10"
    m1 = cli(["/interface macsec add name=s11ma interface=ether1 cak=%s ckn=%s" % (CAK, CKN),
              ":put MAC1_END"], 40)
    m2 = cli(["/interface macsec add name=s11mb interface=ether2 cak=%s ckn=%s" % (CAK, CKN),
              ":put MAC2_END"], 40)
    save("16_macsec_add.txt", m1.text + "\n---\n" + m2.text)
    C("macsec_add_rc", "MAC1_END" in m1.text and "MAC2_END" in m2.text,
      (m1.text + m2.text)[-800:])
    time.sleep(6)
    mp = cli(["/interface macsec print detail", ":put MACP_END"], 40)
    save("17_macsec_print.txt", mp.text)
    C("macsec_two_open_encrypted", mp.text.count("open-encrypted") >= 2,
      mp.text[-1000:])
    mon = cli(["/interface macsec monitor [find name=s11ma] once", ":put MON_END"], 40)
    save("18_macsec_monitor.txt", mon.text)
    C("macsec_monitor_aes_gcm_128", "aes-gcm-128" in mon.text, mon.text[-600:])
    md = dbg("grep macsec /proc/modules; echo '---'; ip link | grep macsec; "
             "echo MAC_END", 30)
    save("19_macsec_module.txt", md)
    C("macsec_module_live_from_daemon",
      re.search(r"macsec\s+\d+\s+\d+\s+-\s+Live", md) is not None, md[-800:])

    # ---- 7. cleanup (objects only; QEMU stop is the caller's job) --------
    c1 = cli(["/interface ovpn-client remove [find where name=qtoc]",
              ":put OVR_END"], 60)
    c2 = cli(["/interface macsec remove [find]", ":put MR_END"], 60)
    st = cli(["/interface ovpn-client print where name=qtoc",
              "/interface macsec print detail", ":put STATE_END"], 40)
    if 'name="qtoc"' in st.text:  # transient CLI hiccup: retry once
        c1 = cli(["/interface ovpn-client remove [find where name=qtoc]",
                  ":put OVR_RETRY_END"], 60)
        st = cli(["/interface ovpn-client print where name=qtoc",
                  "/interface macsec print detail", ":put STATE_END"], 40)
    save("20_cleanup.txt", c1.text + "\n---\n" + c2.text + "\n---\n" + st.text)
    C("cleanup_ovpn_object_absent", 'name="qtoc"' not in st.text,
      st.text[-500:])
    C("cleanup_macsec_objects_absent",
      'name="s11ma"' not in st.text and 'name="s11mb"' not in st.text,
      st.text[-500:])

    meta["checks"] = checks
    meta["pass"] = sum(1 for c in checks if c["ok"])
    meta["fail"] = sum(1 for c in checks if not c["ok"])
    meta["verdict"] = "PASS" if meta["fail"] == 0 else "FAIL"
    meta["utc_done"] = time.strftime("%Y-%m-%dT%H:%M:%SZ", time.gmtime())
    with open(os.path.join(OUT, "validation_result.json"), "w") as f:
        json.dump(meta, f, indent=2, sort_keys=True)
    print("VERDICT %s %d/%d" % (meta["verdict"], meta["pass"],
                                meta["pass"] + meta["fail"]))
    return 0 if meta["fail"] == 0 else 1


if __name__ == "__main__":
    sys.exit(main())
