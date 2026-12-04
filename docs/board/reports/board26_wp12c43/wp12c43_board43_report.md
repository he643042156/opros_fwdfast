# wp12c43 — XG040G-PPP-LIFECYCLE-001 K1 修复：SIOCGPPPSTATS 44 B 对齐、QEMU 预验与 Boot #43 板级闭环

- 波次：wp12c43 / 2026-12-04（服务器 ax3lab；自有 QEMU；真板 RAM-only）
- 目标：实施 CONFIRMED 的 K1 修复（`SIOCGPPPSTATS` 由 76 B 改为 44 B），
  QEMU 预验证（S-5）后上板复核（Boot #43），关闭 PPPoE 生命周期台账行与仓库。
- 权威输入（根因，不重推导）：
  - `$S/ppp_lifecycle/wp12s10_ppp_got_trigger.md`
    （sha256 `e85681d7c98545f00ca0d897c587fe3c941adef48be5e2e7d6dea3ea8ba9441d`）
  - `$S/ppp_lifecycle/wp12s10_ppp_lifecycle_wedge_rea.md`
    （sha256 `77bc67abb82ce6a50c6365adbc1e9abd975b868f24840565ce725991d9b17f4b`）
- 纪律：R-01/R-03（官方二进制语义唯一）、S-1（冻结模块豁免 + 可回退）、
  S-5（QEMU 先验）、S-10（未证实不写成事实）、R-06（单飞/RAM-only）。

---

## 0. 结论速览

| 项 | 结论 | 证据 |
|---|---|---|
| **K1 补丁** | `ppp_net_siocdevprivate()` 的 `SIOCGPPPSTATS` 分支 `copy_to_user` 长度由 `sizeof(struct ppp_stats)`（76 B）改为 `sizeof(struct pppstat)`（44 B）；保留 76 B 局部与 `ppp_get_stats` 76 B 语义（无内核栈越界） | `$S/ppp_lifecycle/patches/K1_ppp_siocgpppstats_44b.patch`（sha256 `42270065…`） |
| **构建** | 新 `ppp_generic.ko` = **`6f9851ace2f1bc3a6c1c304cbcb1c8f1e8c4cd65a20e991859981829695420cb` / 556,816 B**；反汇编 `ppp_net_siocdevprivate+0xac: mov x2,#0x2c`，与官方 `970e0d34…` 的 `0x2ff8 mov x2,#0x2c` 同型；与交付 `8d580091…` 的 `.text` 仅 2 字节差异（copy 长度 `0x4c→0x2c` 及 `access_ok` 边界 `0xffb4→0xffd4`） | §2；`Module.symvers` 已恢复 `8d6da9db…` |
| **QEMU（S-5）** | **PASS**：strict canary 恰写 44 B（第 45 字节起 `0xAA` 存活），`SIOCGPPPCSTATS` 仍 80 B；会话建立后 T1/T10/TA 的 `arm64_force_sig_fault` 计数 **0**（阳性对照 segv=1）；`/ppp active print` 0.27–0.59 s；`server remove`（活会话）**0.87 s**；client/active/monitor/stats 全响应；merge gate `fail=0` | `$S/ppp_lifecycle/evidence_k1/`；§3 |
| **Boot #43** | **PASS**：G0 preflight PASS；G1 fails=0（两处 6.18.60 ppp_generic = K1，官方 5.6.3 `970e0d34…`/44,440 B 未动；`#141`；write-sect 0/0）；G2 官方奇偶 **36/36**；PPPoE 生命周期全 PASS（**server remove with active session 0.17 s**，T1/T10/TA asff=0，ppp/ppp-worker S、0 tick）；G6 cleanup PASS（write-sect 0/0、`/export` 0/0、0 crash、断电 ≥32 s、板卡 OFF、锁释放） | §4 |
| **台账** | 追加 4 行 `BOOT43`：`TC-INTERFACE-PPPOE-CLIENT-MONITOR` PASS、`...SERVER-MONITOR` PASS、`TC-PPP-ACTIVE` PASS、`XG040G-PPP-LIFECYCLE-001` PASS | §5 |
| **仓库** | 补丁 + 豁免 + 两份 REA 报告 + 本报告 + RESEARCH-STATE/BOOT_LEDGER/MANIFEST/ledger 快照；commit/push 见 §6 | §6 |

**一句话**：官方 ppp 守护进程的 44 B `ifr_data` 不再被 76 B `struct ppp_stats` 写穿；
K1 后 QEMU 与真板均不再出现 SIGSEGV 环，活会话下的 `server remove`、
`/ppp active print`、client 打印与统计显示全部以毫秒级返回，CHR 基线行为在本栈上复现。

---

## 1. 机制回顾（权威输入摘要）

1. 官方 ppp 守护进程 `FUN_0006dc38` 在栈上构造 ifreq：`ifr_data = B+0x20`，
   数据区仅 44 B（`B+0x20..B+0x4b`）；其后 `B+0x4c/+0x50/+0x54/+0x58` 是保存的
   `r4/r5/r6/LR`。
2. 我方 6.18.60 `ppp_generic`（GPL 5.6.3 源树语义）对 `SIOCGPPPSTATS` 复制
   76 B `struct ppp_stats`，把保存寄存器覆盖为 `vjstat` 的 0 → `pop {r4,r5,r6,pc}`
   弹出 PC=0 → SIGSEGV；libumsg 的 `siglongjmp` 放大为 ~900 次/s 常驻环。
3. 官方 7.26beta7 arm64 NPK `ppp_generic.ko`（`970e0d34…`/44,440 B）只复制
   `0x2c`（44 B）；CHR 因此干净。**官方二进制是唯一语义依据（R-01/R-03）。**
4. K1 只改响应长度，不改 PPP 协议/FSM/poll/通道/PPPoE 语义；官方用户态只读前
   44 B（`ibytes@4, ipackets@12, obytes@24, opackets@32`），无回归。

---

## 2. K1 实施与构建

### 2.1 补丁

- 文件：`$S/ppp_lifecycle/patches/K1_ppp_siocgpppstats_44b.patch`
  （sha256 `422700654356c0bc25c5c376f1a7eae51019f1db308c537254232ae11054b153`，529 B）
- 逻辑：`copy_to_user(addr, &stats, sizeof(struct pppstat))`（44 B）；
  局部仍为 `struct ppp_stats stats`，`ppp_get_stats()` 仍写满 76 B。
- 双向 dry-run：对内核树正向应用成功；`patch -p1 -R --dry-run` 通过（可回退）。
- S-1 豁免条目：`$S/ppp_lifecycle/patches/K1_EXEMPTION_ENTRY.md`
  （sha256 `84f6dcdd…`；证据 = 官方二进制 `0x2c` + 确定性 canary + 寄存器覆写链）。

### 2.2 构建（内核树 `#141`）

- 命令：`make -C $K ARCH=arm64 CROSS_COMPILE=aarch64-openwrt-linux-musl- modules`。
- 产物：`$K/drivers/net/ppp/ppp_generic.ko`
  = `6f9851ace2f1bc3a6c1c304cbcb1c8f1e8c4cd65a20e991859981829695420cb`，556,816 B。
- 指令级核对：`ppp_net_siocdevprivate+0xac`（`0x37ec`）`mov x2,#0x2c`；
  `access_ok` 常量由 `movk x1,#0xffb4` 变为 `#0xffd4`（76→44 的第二个差异）。
  与交付 `8d580091…` 的 `.text`（28,108 B）逐字节比对仅上述 2 字节不同；
  `.modinfo` 因 `depends: slhc` 增加 4 B（交付件为空依赖），其余节一致。
- `Module.symvers`：构建后从备份恢复并复验
  `8d6da9db5ce4ff59b5532d0db282842a2d023a1846e6c8a7a08d148c90476b7f`（与保护值一致）。

---

## 3. QEMU 预验证（S-5，#141，无 bonding 预载）

实例：自有 QEMU（kernel `#141` `6b8e4630…`；initrd
`59376287945b5326952f6fc31e915eeaef8b986ae63b17086454815e384d4614`，
113,585,792 B，仅替换两处 ppp 成员；DTB `7c1859f6…`；2 vCPU/2 GiB）。
驱动：`$S/ppp_lifecycle/rig2/k1_qemu_verify.py`；证据：
`$S/ppp_lifecycle/evidence_k1/k1_qemu_verify.{txt,json}`
（json sha256 `edf225fc…`、txt `7d7fe3f3…`）。

| 判据 | 结果 |
|---|---|
| 两处 6.18.60 模块 = `6f9851ac…`（guest sha256sum） | PASS |
| asff kprobe 安装 + 阳性对照（`segv_probe`）= 1 条 `sig=0xb code=0x1 addr=0x0` | PASS |
| strict canary44：写止于 `data+0x2b`（44 B），`data+0x2c..` 全 `0xAA` | PASS |
| 原 canary（预清零 0x50）：`data+0x30..` canary 存活 | PASS |
| `SIOCGPPPCSTATS` 仍写 80 B | PASS |
| 活会话（10.88.0.100）；`/ppp active print` dt=0.59 s | PASS |
| T1/T10/TA `arm64_force_sig_fault` 计数 | **0 / 0 / 0** |
| ppp-worker 状态 / 3 s stime 增量 | S / 0 tick |
| `/interface print stats` 连贯；ping 5/5；ping 后 RX/TX 字节 48/496 | PASS |
| `server remove`（活会话） | **rc=0，0.87 s** |
| 之后 client/active print、`/export` | 0.28/0.29/6.78 s，active 空表 |
| merge gate（K1 initrd） | **PASS**：C19 42/0、C1 47/0、C2 11/0、C3 12/0、C4 11/0、C5 9/0、P4 23/0、Q1 34/0；M1=34/0 M3=12/0 M4=47/0 M5=11/0 M6=11/0 M7=9/0；`zero_gate_fail`；`no_crash` |

证据：`evidence_k1/combined_gate_k1gate.json`（`7f8862b0…`）与
`merge_gate_console_k1gate.log`（`dda69dc7…`）。

> **诚实异常（QEMU）**：`combined_driver.py` 的 `save_json()` 固定写
> `board25_wp12c42/qemu/combined_gate.json`，不随 tag 变化，故本次 K1 运行覆盖了
> Boot #42 的派生 JSON（原 sha `66ddf59e…`，记录在 `SHA256SUMS.b42`）。B42 的
> 一手证据 `qemu/gate/console.log`（`bf4009f0…`）完好；K1 副本已另存
> `evidence_k1/combined_gate_k1gate.json`，并在原目录留下
> `combined_gate.json.K1_OVERWRITE_NOTE.txt`。结论不受影响（两次均为 PASS，且
> 本次是更强的新 initrd 运行）。

---

## 4. Boot #43 板级（RAM-only）

### 4.1 制品

- 基线：`xg-md-fwdfast-p0-wp12c42-mem.itb`（`96ea3aa1…`，127,519,283 B）。
- 新 initrd：`fc1a9c7118dc45fb103152c77bb6ebd10657ad8802f715e627b16e6f90deba8e`，
  110,283,124 B；成员差分：`added=[] removed=[]`，
  **changed=2**（两处 6.18.60 ppp_generic `8d580091…→6f9851ac…`），
  unchanged=1564；官方 5.6.3 成员 `970e0d34…` 未动。
- 新 FIT：`13b17800ca148e9334ca095e120fabd49415bff11bd773a787842a3485c09bad`，
  127,519,347 B（`/srv/tftp/xg-md/xg-md-fwdfast-p0-wp12c43-mem.itb`）。
  成员证明：kernel `6b8e4630…` 与 fdt `61c47d1d…` 和基线 FIT 逐字节相同；
  ramdisk 成员 = 新 initrd（`fc1a9c71…`）。

### 4.2 门结果

| 门 | 结果 | 关键证据 |
|---|---|---|
| **G0 preflight** | **PASS** | 外部 flock、板卡断电（ping 100% loss）、relay `c1 10`、TFTP FIT sha/size、initrd sha/size、6 个模块源身份（含 K1 ppp + 官方 5.6.3 ppp）、K1 QEMU 判据、merge gate PASS、无并发 boot driver、export 基线在位 |
| **G1** | **PASS（fails=0）** | 串口 `#141` banner、1 次 `Starting kernel`、0 Oops/panic/BUG/Unknown/ENOEXEC/OOM；`tftp_bytes=127519347`；compat `uname` `#141`；18 模块 Live 且加载顺序正确；`en7581_fp=5b900d15…`、`switch=678f0e0d…`、bonding `f684d450…`、packet_hook `b6f4d15f…`（两路径）、**ppp_generic `6f9851ac…`/556,816 B（两处）**、官方 5.6.3 ppp `970e0d34…`/44,440 B 未动；8 参数默认；`.mem=5a566ab8…`；write-sect **0/0**；switch1/端口打印正常；无桥/无 bond |
| **G2** | **PASS 36/36** | unicast-fdb 快速返回、五类 print、0x89FE ATU、wp12v_ioctl、`/export` 对 #28 基线 0/0、port6 SGMII reject、0 crash |
| **PPPoE 生命周期** | **PASS** | 见 §4.3 |
| **G6 cleanup** | **PASS** | 对象清理 22 条命令；write-sect **0/0**；`/export` 对 #28 基线 **0/0**；residue 全清；串口 0 Oops/panic/BUG/Unknown/ENOEXEC/unable/OOM；relay `c1 10` 断电 32 s、ping 100% loss；**板卡 OFF**；锁释放 |

### 4.3 PPPoE 生命周期（K1，决定性）

拓扑：`lan2`（server）↔`lan3`（client）短接；profile `10.99.0.1`/`10.99.0.100`。
安全准备：先装 `arm64_force_sig_fault` kprobe 并用 `segv_probe` 做阳性对照
（命中 1 条 `sig=0xb`）；OOB 已武装（板 `ether3=192.168.70.1/24`，
peer `192.168.70.2` 经 `nc` 到板 `dbgsh` 返回 `OOB_ARMED`）。

- **尝试 1（判据缺陷）**：会话实际已活（`/ppp active` uptime 1m32s），但首版
  `session_live` 判据查找 `pppoe-client print detail` 中的
  `link established/status=connected` 字符串——RouterOS 7.26 的 print detail
  不输出这些字段（monitor 才有），故等待满 90 s 且行被标 E。**底层所有生命周期
  检查仍全部 PASS**：T1/T10/TA asff=0、server remove 0.16 s、post prints 0.15–0.17 s、
  stats 连贯、ping 5/5、进程 S/0 tick。证据保存在
  `$S/board26_wp12c43/attempts/43-1_live_predicate/`。
- **尝试 2（修正判据后的验收轮）**：判据改为
  `/ppp active print detail` 含 `service=pppoe` 且 `10.99.0.100`。结果：
  - 会话建立后 **uptime=1s** 即被识别；`/ppp active print` **0.16 s**；
  - **T1 asff=0**、**T10 asff=0**、**TA asff=0**；`ppp`/`ppp-worker` 均 **S**，
    3 s stime 增量 **0 tick**；
  - client monitor、server monitor 均 **0.16 s** 且有 connected/user/caller-id；
  - PPP 上 ping `10.99.0.1` **5/5**，stats 字节从 0 增至 **944**（RX/TX 连贯）；
  - **`/interface pppoe-server server remove`（活会话）rc=0，0.17 s**；
  - 之后 client print **0.16 s**、active print **0.17 s**（空表）、`/export` **3.33 s**；
  - 台账 4 行全部 **PASS**（`PPPOE_DONE fails=0`）。

### 4.4 与 CHR 基线对照

CHR 官方配对（Boot #42 前序 REA 波）：server remove 0.11 s、client print 0.03 s、
active 0.03 s。本板 0.17 s / 0.16 s / 0.17 s，同数量级且无任何挂起；此前
Boot #19/#22/#42 的 E 型（session 活但 print/teardown 挂起）不再出现。

---

## 5. 台账闭包

- 源台账：`/home/free/xg-040g-md/fwdfast_rea/work/cli_test_726/results.jsonl`
  （append-only）；本波追加 4 行 `batch=BOOT43`：
  `TC-INTERFACE-PPPOE-CLIENT-MONITOR` PASS、`TC-INTERFACE-PPPOE-SERVER-MONITOR` PASS、
  `TC-PPP-ACTIVE` PASS、`XG040G-PPP-LIFECYCLE-001` PASS。
- 台账 sha256：`0df2f2496f185773efb787102ce13a267946574455d7a0b966980d68d28caa5c`
  → `7bdb95de95c126492119f8b9cb35dd80390769cd769457162454b9152475bffc`（+4 行）；
  逐行结果见 `$S/board26_wp12c43/90_cleanup/ledger_append.json`。
- 仓库内 ledger 快照：`docs/campaign/ledger/results.jsonl`（本次追加后的全量副本）。

---

## 6. 仓库

- 提交：本报告随 K1 内容提交入库；推送 `origin` 与 `github` 双远端，
  `ls-remote` 核验记录见服务器交付报告与 `docs/board/BOARD_BOOT_LEDGER.md`
  （仓库内文件避免自引用提交哈希，最终值以服务器交付报告为准）。
- 推送：`git push origin main && git push github main`（两者均需 `ls-remote` 复核）。
- 新增/更新：
  - `kernel/patches/0002-ros-ppp-siocgpppstats-44b.patch`
  - `docs/exemptions/wp12c43_ppp_generic_k1_exemption.md`
  - `docs/notes/ppp/wp12s10_ppp_lifecycle_wedge_rea.md`、
    `docs/notes/ppp/wp12s10_ppp_got_trigger.md`
  - `docs/board/reports/board26_wp12c43/wp12c43_board43_report.md`（本报告）
  - `docs/board/BOARD_BOOT_LEDGER.md`（Boot #43 条目）
  - `docs/RESEARCH-STATE.md`（PPP 生命周期家族 CLOSED）
  - `kernel/PATCHES.md`、`docs/README.md`、`MANIFEST.md`、`SHA256SUMS`
  - `docs/campaign/ledger/results.jsonl`（ledger 快照）

---

## 7. 诚实异常与待证

| ID | 项 | 状态/说明 |
|---|---|---|
| A-1 | QEMU `combined_gate.json` 被本次 K1 运行覆盖（`save_json` 固定路径，不随 tag） | 已知并留注；B42 一手 console 完好（`bf4009f0…`），K1 结果另存；两次均 PASS |
| A-2 | 板级尝试 1 的 `session_live` 判据缺陷（查了 print detail 不存在的字段） | 已定位、已修正；尝试 1 全部底层生命周期检查 PASS，证据保留；尝试 2 为验收轮 |
| A-3 | G1 板侧官方 5.6.3 模块身份 | **已复核**：板侧 `/ros/bndl/ppp/lib/modules/5.6.3/.../ppp_generic.ko` sha256 = `970e0d34…`/44,440 B，与 7.26beta7 arm64 NPK 同哈希；44 B 语义由同一二进制的前序 REA 反汇编确立。无板上 objdump 需求（逐字节同一） |
| G4 | 官方模块与 GPL 5.6.3 源树在该函数上的差异来源（源树滞后/二进制补丁） | **仍 待证**；文档/合规问题，不影响 K1 |
| G2-stats | 统计**数值**语义（我方 `ppp_get_stats` 走 `dev->tstats`，官方走 vendor 内部计数） | **仍 待证**；行为连贯（RX/TX 随流量增长、显示无异常），精确数值 parity 属后续项 |
| A-4 | 尝试 1/2 cleanup 日志出现 `can't create kprobe_events: Resource busy` | 清理时 tracefs 实例仍被占用；kprobe 仅存 RAM，断电即消失；不影响 0/0 与断电判据 |
| A-5 | `Module.symvers` 单模块 modpost 会改写全局清单 | 已按纪律从备份恢复并复验 `8d6da9db…`；全量 `make modules` 后同样恢复 |

---

## 8. 证据清单与自检

| 路径 | 内容 |
|---|---|
| `$S/ppp_lifecycle/patches/K1_ppp_siocgpppstats_44b.patch` | K1 补丁（`42270065…`） |
| `$S/ppp_lifecycle/patches/K1_EXEMPTION_ENTRY.md` | S-1 豁免条目（`84f6dcdd…`） |
| `$S/ppp_lifecycle/evidence_k1/k1_qemu_verify.json` / `.txt` | QEMU 判据（`edf225fc…` / `7d7fe3f3…`） |
| `$S/ppp_lifecycle/evidence_k1/combined_gate_k1gate.json` / `merge_gate_console_k1gate.log` | merge gate（`7f8862b0…` / `dda69dc7…`） |
| `$S/board26_wp12c43/build/initrd_member_diff.txt` | 成员差分（changed=2，unchanged=1564） |
| `$S/board26_wp12c43/20_g2/g2_result.json` | G2 36/36 |
| `$S/board26_wp12c43/30_pppoe/pppoe_result.json` | PPPoE 生命周期（fails=0，4 行 PASS） |
| `$S/board26_wp12c43/90_cleanup/final_cleanup_result.json` | G6（write-sect 0/0、export 0/0、断电） |
| `$S/board26_wp12c43/attempts/43-1_live_predicate/` | 尝试 1（判据缺陷）原始证据 |
| `$S/board26_wp12c43/logs/` | flight/G1/G2/PPPoE/cleanup 日志 |
| 本目录 `SHA256SUMS.board43` | 本波文本证据自校验 |

自检：`sha256sum -c SHA256SUMS.board43` 0 fail（大件 FIT/initrd 不入清单，哈希在报告中）。
