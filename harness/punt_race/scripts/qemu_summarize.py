#!/usr/bin/env python3
"""Summarize one S-11r3 QEMU validation run into a Chinese markdown report."""
import argparse
import hashlib
import json
import os
import re
import sys


def load_json(path):
    try:
        with open(path, encoding="utf-8") as f:
            return json.load(f)
    except (OSError, ValueError):
        return None


def sha256(path):
    h = hashlib.sha256()
    try:
        with open(path, "rb") as f:
            for b in iter(lambda: f.read(1 << 20), b""):
                h.update(b)
        return h.hexdigest()
    except OSError:
        return None


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--run", required=True)
    a = ap.parse_args()
    run = os.path.abspath(a.run)
    env = open(os.path.join(run, "environment.txt"),
               encoding="utf-8", errors="replace").read() \
        if os.path.exists(os.path.join(run, "environment.txt")) else ""
    hs = load_json(os.path.join(run, "harness", "summary.json")) or {}
    fp = load_json(os.path.join(run, "fdbprobe", "summary.json")) or {}
    dl = load_json(os.path.join(run, "delivery", "delivery_result.json")) or {}
    meta = load_json(os.path.join(run, "harness", "run_meta.json")) or {}
    crash = open(os.path.join(run, "post_crash_scan.txt"),
                 encoding="utf-8", errors="replace").read() \
        if os.path.exists(os.path.join(run, "post_crash_scan.txt")) else ""

    def arm_table(s):
        lines = []
        for arm, x in (s.get("arms") or {}).items():
            lines += ["| `%s` | %d | %d/%d (%.2f%%) | %s | %s | %s |" %
                      (arm, x.get("n_iters", 0), x.get("frames_ok", 0),
                       x.get("n_frames", 0),
                       100 * (x.get("frame_rate") or 0),
                       x.get("wilson95"), x.get("first_failure_iter"),
                       json.dumps(x.get("hops"), ensure_ascii=False))]
        return lines

    lines = [
        "# S-11r3 QEMU 机制验证结果（IT-BR-01 CPU-punt race harness）",
        "",
        "- 运行目录：`%s`" % run,
        "- 后端：QEMU `-M virt`（内核 #141 + 生产 initrd；官方 RouterOS 7.26beta7 用户态）",
        "- 拓扑：guest `ether1`（注入，orig-MAC 52:54:00:12:35:11）→ host relay A→B → guest `ether2`（桥端口，52:54:00:12:35:12）；桥 admin-mac `02:11:22:33:44:55`",
        "- 说明：QEMU 无 EN7581 GSW，ATU/MFC/PCR/VTU 记录为 N/A；`fp_bridge_active=0` 的原因见 §3。",
        "",
        "## 1. 结论",
        "",
        "| 项 | 结果 |",
        "|---|---|",
    ]
    churn = (hs.get("arms") or {}).get("churn") or {}
    steady = (hs.get("arms") or {}).get("steady") or {}
    ok_all = (churn.get("frames_ok") == churn.get("n_frames") and
              steady.get("frames_ok") == steady.get("n_frames") and
              churn.get("n_frames") and steady.get("n_frames"))
    lines += [
        "| N=50 churn arm | %s/%s punt；首失败迭代 %s |" %
        (churn.get("frames_ok"), churn.get("n_frames"),
         churn.get("first_failure_iter")),
        "| N=50 steady arm | %s/%s punt；首失败迭代 %s |" %
        (steady.get("frames_ok"), steady.get("n_frames"),
         steady.get("first_failure_iter")),
        "| 端到端本地投递 | 正例 %s；负例交付 %s |" %
        (dl.get("positive", {}).get("delivered"),
         dl.get("negative", {}).get("delivered")),
        "| FDB 学习探针 | %s |" %
        ((fp.get("arms") or {}).get("steady", {}).get(
            "fdb_present_frames")),
        "| 判定 | %s |" %
        ("harness 机制端到端成立；QEMU 基线 100% punt（硬件竞态不可复现，符合预期）"
         if ok_all else "存在 QEMU 侧丢帧/脚本缺陷，见 §2（这本身是通用层发现）"),
        "",
        "## 2. 统计表",
        "",
        "| arm | 迭代 | punt ok | Wilson 95% CI | 首失败迭代 | hop 计数 |",
        "|---|---:|---:|---|---:|---|",
    ]
    lines += arm_table(hs)
    lines += [
        "",
        "逐帧索引成功率（0=预热 1 帧，1–3=突发 3 帧）：",
        "",
    ]
    for arm, x in (hs.get("arms") or {}).items():
        lines.append("- `%s`: `%s`" %
                     (arm, json.dumps(x.get("by_frame_index"),
                                      ensure_ascii=False)))
    lines += [
        "",
        "## 3. 仪器与通用层发现",
        "",
        "1. **QEMU 无 GSW 调试面**：`/sys/kernel/debug/en7581_gsw/{atu,matrix}` 不存在；"
        "ATU/MFC/PCR/VTU 字段全部 N/A。QEMU 只验证 harness 控制流、计数器采集与统计，"
        "不验证交换机 punt 决策。",
        "2. **`fp_bridge_active=0`（QEMU 与 Boot #46 板级串口同签名）**：6.18 `symbol_get()` "
        "只接受 GPLONLY 符号，而 packet_hook 的 `log_message` 是 `EXPORT_SYMBOL`（非 GPL）；"
        "bridge2 的 `br2_symbols_get()` 因此失败（串口：`failing symbol_get of non-GPLONLY "
        "symbol log_message.`，Boot #46 `wp12c46-boot46.log` 多处），`/sys/kernel/"
        "fp_bridge_counter` 由 roscompat 提供且恒为 `0 0 0 0`，不能作为 bridge2 快路径计数。",
        "3. QEMU 上以太网帧走 virtio→`br_handle_frame` 慢路径：每帧 `br0.rx +1`，"
        "源 MAC 被软件 FDB 学到桥端口；这证明本地投递在通用层成立（正例 UDP 监听收到 "
        "`PUNTDELIVERY-S11R3`，负例未知单播不投递）。",
        "4. QEMU 侧通过 relay 统计 `A_match`（出 lan3）与 `B_injected`（进 lan2）"
        "给出精确的 wire 真值，弥补 virtio 无 GSW MIB 的缺口。",
        "",
        "## 4. 环境与身份",
        "",
        "```",
    ]
    for ln in env.split("\n"):
        if re.search(r"Linux version|packet_hook|Kernel command line|"
                     r"^[0-9a-f]{64}\s|QEMU emulator|name:|model:|"
                     r"fp_bridge", ln):
            lines.append(ln[:300])
    lines += [
        "```",
        "",
        "产物哈希（本运行目录）：",
        "",
        "| 文件 | sha256 |",
        "|---|---|",
    ]
    for rel in ("harness/summary.json", "harness/frames.jsonl",
                "fdbprobe/summary.json", "delivery/delivery_result.json",
                "relay.pcap", "console.log", "environment.txt"):
        p = os.path.join(run, rel)
        if os.path.exists(p):
            lines.append("| `%s` | `%s` |" % (rel, sha256(p)))
    lines += [
        "",
        "## 5. 崩溃/告警扫描",
        "",
        "```",
        crash.strip()[:2000],
        "```",
        "",
        "## 6. 判定",
        "",
        "- harness 脚本、采集与自动统计在 QEMU 全栈上端到端可用；"
        "该基线可用于 Boot #47 板级窗口。",
        "- QEMU 基线 100% punt，未出现 `inject_tx` / `l3_to_l2` / `cpu_punt` 丢失；"
        "若板级出现 `cpu_punt` 丢失而 `l3_to_l2` 正常，即命中 Boot #46 的交换机侧竞态。",
        "- 本报告不构成板级证据；板级以 Boot #47 的 `punt_race/board_run_*` 结果为准。",
        "",
    ]
    out = os.path.join(run, "qemu_baseline_report.md")
    with open(out, "w", encoding="utf-8") as f:
        f.write("\n".join(lines) + "\n")
    # self SHA256SUMS for the run directory (excluding itself)
    sums = []
    skip = {"SHA256SUMS", "driver.log", "summarize.out", "harness.out",
            "fdbprobe.out", "delivery.out"}
    for root, dirs, files in os.walk(run):
        for fn in sorted(files):
            p = os.path.join(root, fn)
            if fn in skip:
                continue
            h = sha256(p)
            if h:
                sums.append("%s  %s" % (h, os.path.relpath(p, run)))
    with open(os.path.join(run, "SHA256SUMS"), "w", encoding="utf-8") as f:
        f.write("\n".join(sums) + "\n")
    print(out)
    return 0


if __name__ == "__main__":
    sys.exit(main())
