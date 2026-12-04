# WP12c40 真机执行报告（Boot #40：C19 官方模式门上板；T 矩阵；硬挂归因收敛；SysRq 诊断）

- 角色：板级波次 agent（Boot #40；本波唯一持板）
- 日期：2026-12-04（UTC 00:09–02:00 / CST 08:09–10:00）
- 平台：Nokia XG-040G-MD（Airoha EN7581），官方 RouterOS 7.26beta7 用户态 + 我方内核 `6.18.60 #140 SMP`
- 镜像：Boot #40 生产 FIT `accb420a…`（= Boot #39 FIT `606301b2…` 仅替换 `ros/en7581_fp.ko` 为官方模式门重建件 `2b03144e…`）
- 证据树：`$S/board23_wp12c40/`，`$S=/home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod/realdevice_merge/staging/wp12`
- 规范：R-01/R-05/R-06/R-07/R-09/R-10、S-1/S-3/S-4/S-5；RAM-only；零 git；Windows 模块镜像树未写（`E:\project\ipq_router\XG-040G-MD\fwdfast\fwdfast\fwdfast_kmod\`）

---

## 0. 结论速览

| 门 | 判定 | 一句话 |
|---|---|---|
| **P1 模式门构建** | **PASS** | `wp12c19s_c19_mode_gate.patch` 已应用（source `3678fccd…`）；`en7581_fp.ko=2b03144e…`/1,354,936 B；8 参数不变；`Module.symvers=8d6da9db…` 保持 |
| **P2 QEMU 回归（S-5）** | **PASS，0 FAIL** | 模式门 gate 全套 0 FAIL；官方 CLI mode-0 → 后端零 `LAG member/LAG group/bond add id`；mode-1 → `LAG member 3` + `LAG group 0 enabled: ports 3+4`；Q1/P4 用户态探针 PASS；唯一 crash 行=既有 packet_hook `dev_add_pack` WARN |
| **P3 Boot #40 FIT** | **PASS** | `accb420a…`/127,488,943 B；kernel/fdt 与 #39 逐字节相同；唯一成员差异 `ros/en7581_fp.ko`；布局门 PASS；TFTP 实传同值 |
| **P4 T8 诊断内核** | **不可行，记录后推迟** | 最小 NMI 集需 `PERF_EVENTS=y`（arm64 `HAVE_HARDLOCKUP_DETECTOR_PERF` 条件）；`Image.gz=5070fff6…`、`-dbg` FIT `b9506a64…`；QEMU 预验证 roscompat 在 `mod_sysfs_setup` Oops → init panic（配置增量 ABI 不兼容），同模块集不可运行 |
| **G0/G1/G2** | **PASS** | 每轮 preflight 24/24；每轮 G1 **61/61**；T6 首轮 G2 **36/36**；每轮 cleanup **24/24** |
| **T6 纯端口 down/up** | **SURVIVED** | `ethernet set lan4 disabled=yes;:delay 1;disabled=no` 官方路径下板卡存活（串口 `eth4` link down/up）→ **基础端口关闭路径单独不构成硬挂** |
| **T1 mode-0+模式门（scheduler 触发）** | **SURVIVED** | 后端零 LAG 行；`set slaves=lan3,lan4` 管理口关闭后板卡存活 |
| **T1LIVE mode-0+模式门（#39-2 交互式触发）** | **SURVIVED** | 与 #39-2 同一 SSH exec 通道（客户端 25 s 超时）；peer 全程可达；恢复后管理返回 → **触发通道不是变量，模式门消除硬挂** |
| **T4A mode-1 lag_enable=0** | **SURVIVED** | 后端静默 |
| **T4B mode-1 lag_enable=1** | **SURVIVED** | 后端真硅建组：`LAG member 3 present` → `LAG group 0 enabled: ports 3+4 (bond 1)`；释放 `LAG group 0 disabled`；板卡存活 |
| **T7 lan4 预禁用（was_up=0）** | **SURVIVED** | mode-0+模式门；管理按预置恢复脚本返回 |
| **T5 首从=lan4** | **SURVIVED** | mode-0+模式门；管理口首从 enslave 后板卡存活 |
| **T2 静默关闭（无管理流量）** | **SURVIVED** | 与 T1 同路径、触发前关闭全部管理会话/流量；存活 |
| **T9 P2 短接线 SA 学习探针** | **不可执行（诚实负结果）** | 官方/冻结配置关闭 SA 学习：ATU `count=0`（13 次 dump）；官方 port 菜单无 learn 控件；PSC `SA_DIS` 强制置位；官方 ping 出帧已证（`sent=2`）；probe 写 `0x108=0x3221` 被接受、读回 0 → **H-A/H-B 歧义保留** |
| **T3 非管理口流量** | **不可按原设计执行** | lan3 入 bond 即 `dev_close`（端口关闭），lan2↔lan3 短接线无法在绑定态承载流量；按拓扑事实记录，未强行实验 |
| **SysRq（主 agent 追加指令）** | **两通道均证** | OOB `echo h > /proc/sysrq-trigger` 与串口 BREAK+'h' 均在串口打印 HELP；故意复现 #39-2 硬挂**未成功**（板卡存活、peer 可达）→ 本波无 wedge 窗口可执行 l/t |
| **C19 定位** | **已按用户裁定落盘** | 两副本能力矩阵（`a58abb4e…` 同哈希）第 23 行 + §2 W2 + §3.4 + §4 已更新：硬件 LAG 卸载不可用（未证实可用）→ 软件 LAG 官方奇偶交付；Airoha 文档待获得 |
| **终态** | **板子断电** | 每轮 relay `c1 10` ≥32 s、ping 100% 丢包；最后一轮 DIAG 断电 32.3 s；单飞锁释放；`Module.symvers=8d6da9db…`；零 git |

> **总判**：模式门（官方 mode∈{1,2,4}）在本轮全部安全变体（mode-0 三种触发/流量/时序、mode-1 后端活跃、was_up=0、首从 lan4、静默关闭）下**均未复现 #39-2 硬挂**；#39-2 仍是唯一正例（mode-0 + 未门控后端 + 交互触发）。真硅差分把硬挂的最小必要组合收敛为 **mode-0 balance-rr enslave + C19 后端活动**，基础端口关闭与 stock 6.18 D-5（MAC/MTU/dev_open）均被排除为充分原因。T9 因官方 SA 学习关闭不可执行，trunk 块仍读恒 0，硬件 LAG 保持“不可用（未证实可用）”。

---

## 1. 镜像与成员证明

| 项 | 值 |
|---|---|
| FIT | `/srv/tftp/xg-md/xg-md-fwdfast-p0-wp12c40-mem.itb`，sha256 **`accb420a5c89b75b1644377d8506d9a6da41ba9d5dea3084450468ad976d8eb3`**，**127,488,943 B**（服务器与 U-Boot `tftp_bytes` 同值） |
| initrd | `$S/board23_wp12c40/build/initrd-fp-p0-wp12c40-mem.cpio`，sha256 **`d30f688cdf6f7360303df4784e728709897688fa185aef5448e5e84617bb59bd`**，110,252,724 B，1,567 成员 |
| 源基座 | Boot #39 FIT `606301b2…`/127,482,807 B；initrd `21434cc4…`/110,246,588 B |
| 成员替换 | `b18_patch_initrd.py`：唯一目标 `ros/en7581_fp.ko`，`old=ed6d7b80…/1,348,800 → new=2b03144e…/1,354,936`；`entries=1567 changed_entries=1 tail_preserved=1`；`ARCHIVE_DELTA=6136` |
| 独立校验 | `b18_verify_initrd.py`：`DIFF_MEMBERS=1`（仅 `ros/en7581_fp.ko`）；`KEY` fp=`2b03144e…`/1,354,936；`.mem`=`5a566ab8…`/2,162,712；`TAIL_PRESERVED=1` |
| FIT 成员 | kernel `14d27265…`（17,210,138 B）**与 #39 逐字节相同**；fdt `61c47d1d…`（24,281 B）**逐字节相同**；ramdisk 新 initrd `d30f688c…` |
| 布局门 | `RESULT: PASS`（4 区 6 对区间 OK；FIT 源尾→fdt load 2,534,481 B > 1.5 MiB） |
| ITS | `9f3dd1bd…`（仅 description 与 ramdisk 路径相对 #39 改变） |
| 板侧 G1 成员 | fp=`2b03144e…`/1,354,936；switch=`678f0e0d…`/549,336；6.18.60 bonding=`6b806fa7…`/1,280,080；5.6.3 bonding=`a316a3a9…`/164,416；`.mem`=`5a566ab8…`（十轮 G1 全同） |

---

## 2. Phase P（服务器侧）

### 2.1 P1 官方模式门构建

- 补丁：`wp12c19s_wedge/fix/wp12c19s_c19_mode_gate.patch`（S-1 豁免条目见同目录 notes）。
- 应用对象：`$W/en7581_fp_work_lag/en7581_gsw.c`；`patch -p1 --dry-run` 通过后应用，source sha256 **`3678fccd…`**（patch 前 `73971b8c…`）。
- 语义：`en7581_lag_netdev_event` 的 CHANGEUPPER/CHANGELOWERSTATE 分支增加 `lag_bond_mode_offloaded()` 门（`BOND_MODE_ACTIVEBACKUP/XOR/8023AD`），与官方 5.6.3 bonding 的 mode∈{1,2,4} 调用集合逐点对齐；mode 0（balance-rr，板级默认）**零后端调用**，与官方一致。
- 构建：`make -C $K M=$W ARCH=arm64 CROSS_COMPILE=aarch64-openwrt-linux-musl- KBUILD_EXTRA_SYMBOLS=... modules`（绝对路径；clean 后全量重建）。
- 产物：`en7581_fp.ko` sha256 **`2b03144e305af68ebfc10df7450149b02c4987ae3dd0c99296a1f67288d797e7`**，**1,354,936 B**（#39 件 `ed6d7b80…`/1,348,800，+6,136 B）。
- `modinfo`：depends `switch,packet_hook,phy_helper`；vermagic `6.18.60 SMP mod_unload aarch64`；8 参数（`block_music_win/probe_write_enable/probe_radius/block_aclq_win/block_qos_win/lag_port_a/lag_port_b/lag_enable`）。
- 构建后 `$K/Module.symvers` 从 `$S/evidence/wp12f_Module.symvers_k138` 恢复并复核 **`8d6da9db…`**（多次构建均同）。

### 2.2 P2 QEMU 回归（S-5）

- 夹具：keep-ports 全并集 gate 以模式门源重建：`wp12c40_qemu/wp12merge_gate.ko` = **`253ec3be…`/1,843,592 B**；initrd（keep 基座 `e9c67035…` 仅换 gate）= **`43ec3c25…`/114,825,304 B**；kernel `14d27265…`、dtb `7c1859f6…`；`ros.insmod` 不预载 bonding（方法学负结果沿用）。
- 内核 gate 全套（0 FAIL）：`C3 12/0`、`C19 37/0`、`C1 47/0`、`C2 11/0`、`C4 11/0`、`C5 9/0`、`P4 23/0`、`Q1 34/0`、`RESULT M1=34/0 M3=12/0 M4=47/0 M5=11/0 M6=11/0 M7=9/0`。
- 官方 CLI 行为门（同一 gate/bonding 6b806fa7）：
  - **mode-0 默认 bond**：`add slaves=ether3` + `set slaves=ether3,ether4` → **后端零 LAG/bond add/del 行**（官方 parity）；bond 正常成形。
  - **mode-1 active-backup**：`add mode=active-backup slaves=ether3` → `LAG member 3 present`；`set slaves=ether3,ether4` → `LAG group 0 enabled: ports 3+4 (bond 1)`；释放 → `LAG group 0 disabled`。
- 用户态探针：`wp12q1_probe RESULT fails=0`、`wp12p4_probe RESULT fails=0`。
- crash 扫描：唯一 marker=`packet_hook_init → dev_add_pack+0x104` WARN（既有；`wp12c19r/*`、`wp12c19r_qemu/*` 全部历史 QEMU 日志同型）；REPARSE 后 `remaining=0`，verdict PASS。
- 证据：`20_p2_qemu/{qemu_c40_results.json,qemu_c40_summary.txt,qemu_test_run.log,console_wp12c40_gate.log(593a68dd…/85,022),qemu_c40_reparse.py}`。

### 2.3 P3 Boot #40 生产 FIT

见 §1。构建命令：`b18_patch_initrd.py` → `b18_verify_initrd.py` → ITS sed（仅 description/ramdisk 路径）→ `mkimage -f` → `b18_layout_check.py` → TFTP 放置并复核 sha。成员提取（`dumpimage -T flat_dt -p 0/1/2`）：kernel `A0=B0=14d27265…`、fdt `A1=B1=61c47d1d…`、ramdisk `A2=21434cc4… vs B2=d30f688c…`（预期差异，且 B2=新 initrd）。没有替换 kernel/fdt/bonding/switch/.mem。

### 2.4 P4 T8 诊断内核（构建完成；运行不可行，T8/Phase D 推迟）

- 配置检查（生产与 scratch 均）：`CONFIG_MAGIC_SYSRQ=y`、`CONFIG_MAGIC_SYSRQ_DEFAULT_ENABLE=0x1`、`CONFIG_MAGIC_SYSRQ_SERIAL=y`、`CONFIG_MAGIC_SYSRQ_SERIAL_SEQUENCE=""`。
- 构建：全树拷贝 `linux-6.18.60-b40dbg`（`make mrproper` + 生产 `.config`）→ `scripts/config` 增 `PERF_EVENTS/HARDLOCKUP_DETECTOR_PERF/ARM64_PSEUDO_NMI/DEBUG_ATOMIC_SLEEP`，`PANIC_ON_OOPS` 关闭 → `olddefconfig`（42 行配置差异）→ `make -j12 Image.gz`。
- 产物：`Image.gz` sha256 **`5070fff6…`**/17,596,883 B；`-dbg` FIT **`b9506a64…`/127,875,687 B**（同一 Boot #40 initrd/fdt；布局 margin 2,147,737 B PASS）。已在 `build/` 标注 DO-NOT-BOOT（诊断专用，非交付件）。
- **关键裁决**：arm64 的 `HAVE_HARDLOCKUP_DETECTOR_PERF` 由 `PERF_EVENTS && HW_PERF_EVENTS && HAVE_PERF_EVENTS_NMI` 选择；生产配置 `PERF_EVENTS` 未开 → 仅 buddy detector（无法打断关中断自旋）。开启 PERF_EVENTS 后配置可满足 NMI；但 **QEMU 预验证失败**：同一生产 initrd/模块集启动时，`roscompat` 模块在 `mod_sysfs_setup+0x228` Oops（`Unable to handle kernel paging request`）→ `Attempted to kill init! exitcode=0x0000000b` 内核 panic。配置增量（PERF_EVENTS/UPROBES/PREEMPT_COUNT 等）与生产模块/roscompat 的二进制 ABI 不兼容；要运行须以调试配置重建 roscompat + 全部 18 个模块（改变二进制/时序，超出本波范围，且违背“same modules”要求）。
- `CONFIG_PROVE_LOCKING` 未启用：lockdep 会改变 `spinlock_t/mutex` 等布局，与生产模块 ABI 不兼容（与 T8 同因）；配置文档允许的最小 NMI 集优先。
- **T8/Phase D 结论：推迟**（本波未 boot `-dbg`；`-dbg` FIT 仅作实验记录，不进入任何基线）。后续如需 lockdep，须一次性重建 roscompat+18 模块并接受二进制变化。
- 追加指令要求：未来 T8 重建应设 `CONFIG_MAGIC_SYSRQ_DEFAULT_ENABLE=0xffff`（本波生产/调试配置均为 0x1）。

---

## 3. Phase B 真机 T 矩阵

### 3.1 轮次总表（每项独立启动；G1 每轮 61/61；清理每轮 24/24）

| 轮次 | UTC | G0/G1/G2 | 结果 | 备注 |
|---|---|---|---|---|
| T6 | 00:09:26→00:16:59 | PRE 24/24；G1 61/61；**G2 36/36** | **SURVIVED_PORT_TOGGLE** | 官方 `ethernet set lan4 disabled=yes;:delay 1s;disabled=no`（scheduler +30 s）；串口 `[123.32] eth4: phy already enabled`、`[125.73] eth4: phy link up (1000/full)` |
| T1 | 00:17:24→00:30:00 | G1 61/61 | **SURVIVED** | mode-0+模式门；scheduler `set slaves=lan3,lan4`；后端零 LAG 行；管理经恢复返回 |
| T4B | 00:30:33→00:40:22 | G1 61/61 | **SURVIVED（后端活跃）** | mode-1 lag_enable=Y；`[70.20] LAG member 3 present` → `[101.75] LAG group 0 enabled: ports 3+4 (bond 1)` → `[190.82] LAG group 0 disabled` |
| T4A | 00:40:35→00:50:24 | G1 61/61 | **SURVIVED** | mode-1 lag_enable=0（运行期写入并复核 Y/N）；无后端行 |
| T1LIVE | 00:50:31→01:00:03 | G1 61/61 | **SURVIVED** | 与 #39-2 同一交互式 SSH exec 触发（`rc=null timeout=true dt=25.0`）；peer 全程 true；恢复后 mgmt true |
| T9 a1 | 01:00:03→01:07:34 | G1 61/61 | **T9_INCONCLUSIVE** | 脚本缺陷：busybox `ip neigh replace` 不支持（`invalid argument 'replace'`）→ 无刺激 |
| T9 a2 | 01:07:52→01:15:47 | G1 61/61 | **T9_INCONCLUSIVE** | 改官方路径（`/ip address`+`/ip arp`+官方 ping `sent=2`）；ATU `count=0`（13 次 dump）→ 官方 SA 学习关闭；probe 写被接受、读回 0 |
| T7 | 01:16:31→01:28:18 | G1 61/61 | **SURVIVED** | was_up=0：+30 s 禁 lan4 → +60 s `set slaves=lan3,lan4`；恢复 +240 s；mgmt 于 t≈318 s 返回 |
| T5 | 01:28:20→01:38:27 | G1 61/61 | **SURVIVED** | 首从=lan4（`add slaves=lan4` 由 pre-armed scheduler）；后端零 LAG；恢复返回 |
| T2 | 01:38:28→01:48:14 | G1 61/61 | **SURVIVED** | 静默关闭：触发前关闭全部管理会话/流量；后端零 LAG；恢复返回 |
| DIAG（SysRq） | 01:49:53→01:59:25 | 轻量身份 | SysRq h×2 PASS；故意复现**未成功**；断电 32.3 s | 追加指令；见 §5 |

> 顺序适配（R-10）：计划建议 T6→T4→T1；本波按 **T6→T1（决定性模式门复现）→T4B→T4A→T1LIVE→T9×2→T7→T5→T2→DIAG** 执行；每项独立启动、独立断电。

### 3.2 T6（决定性：纯端口 down/up）

- 官方 CLI（scheduler `b40-set`，interval 30 s，首跳=创建+30 s）：`/interface ethernet set [find name=lan4] disabled=yes; :delay 1s; ... disabled=no`。
- 服务器持续 ping（0.2 s）；OOB peer 预检（`oob_ether3_addr`/`oob_peer_ping`/`oob_peer_dbgsh` 全 PASS）。
- 结果：板卡存活；串口证端口真实 down/up；管理恢复；后端零 LAG 行。
- 判读：**dev_close/端口关闭序列单独不是充分触发点**（H1 作为独立充分条件被排除；不排除其在 bond 上下文中被并发放大）。

### 3.3 T1 / T1LIVE（模式门复现）

- T1：`add name=b40-t1 slaves=lan3`（live）；pre-armed `set slaves=lan3,lan4`（+30 s）+ recovery（+120 s）。管理口关闭期间 `mgmt=false`、peer=true、串口增长；后端零 LAG 行；恢复后 `management_recovered` PASS、`bond_removed_after_recover` PASS。
- T1LIVE：与 #39-2 完全相同通道——服务器 `sshpass ssh admin@192.168.50.136 "/interface bonding set [find name=b40-t1live] slaves=lan3,lan4"`；SSH 客户端 25 s 超时（管理口被 dev_close），peer 全程可达（t=80/90/92 s 记录），恢复后 mgmt=true。
- 判读：**在官方模式门之后，#39-2 的同一操作（含同一交互触发通道）不再硬挂**。结合 #39-2 的唯一正例，模式门消除的恰是“mode-0 + C19 后端活动”组合。

### 3.4 T4A / T4B（后端必要性）

- T4A（mode-1，`lag_enable=0` 运行期写入并复核）：后端静默，存活。
- T4B（mode-1，`lag_enable=Y`）：后端真硅建组成功（`LAG member`/`LAG group 0 enabled`），板卡存活；恢复 `LAG group 0 disabled`。
- 判读：**C19 后端在官方模式集合（1/2/4）内可安全编程 PTGC0 组**；因此 #39-2 的硬挂不是“后端存在即挂”，而是 mode-0 特有交互。T4B 的 `lag_enable_runtime_1` 检查因输出带 `~ #` 前缀的谓词缺陷记 FAIL，原始文件显示 `Y`（R-10 记录；后续轮次已修 regex）。

### 3.5 T7（was_up=0）

- 全部动作 pre-armed：+30 s `set lan4 disabled=yes`（管理掉）；+60 s `add name=b40-t7 slaves=lan3`；+90 s `set slaves=lan3,lan4`（lan4 down → was_up=0）；+240 s recovery（remove + lan3/lan4 disable/enable 翻转）。
- 结果：monitor 190 s 内 peer 全程可达、串口有增长；mgmt 于 t≈318 s 恢复；后端零 LAG；`bond_removed_after_recover` PASS。
- 判读：**was_up=0 分支（不需 bond_enslave 内 dev_close）在模式门下同样安全**；#39-2 的 dev_close（was_up=1）不是唯一可疑点，且仅凭该分支不能解释正例。

### 3.6 T5（首从=lan4）

- pre-armed `add name=b40-t5 slaves=lan4`（+30 s）；恢复 +150 s；服务器 ping 持续。
- 结果：管理口首从 enslave 时 mgmt=false、peer=true、串口静默 ~20-40 s（无内核活动，但 peer 可达，非 wedge）；恢复后 mgmt=true；后端零 LAG；存活。
- 判读：**首从/端口 4 的 enslave 在模式门下安全**；#39-2 的第二成员阶段不是唯一可疑点。

### 3.7 T2（静默关闭）

- 触发前关闭全部管理会话与服务器 ping，仅保留 OOB peer；scheduler 在 +30 s 执行 `set slaves=lan3,lan4`；+120 s 恢复。
- 结果：存活；后端零 LAG；恢复后 mgmt=true。与 T1（有管理流量）同结果 → **管理流量-at-close 不是必要条件**（在模式门之后）。

### 3.8 T9（P2 短接线 SA 学习探针）——不可执行

- 拓扑（用户确认）：lan2↔lan3 物理短接；ether3/GDM4 为 OOB；lan4 经 192.168.50.1 RouterOS 传输；pon1 悬空。
- 尝试 1（Linux 侧）：busybox `ip neigh replace` 不支持 → 无静态邻居；ATU 无条目（脚本缺陷）。
- 尝试 2（官方路径）：`/ip address add 10.99.2.1/24 interface=lan3`、`/ip arp add 10.99.2.2 mac-address=02:AA:BB:CC:DD:EE interface=lan3`、官方 `/ping 10.99.2.2 count=2` → **`sent=2 received=0`（出帧已证）**；但 13 次 ATU dump 全部 `count=0 table=2048 truncated=0`，`02:dd:57:d4:b6:a3`（lan3 MAC）从未出现。
- 原因：官方/冻结配置关闭 SA 学习——`en7581_gsw.c:1000/1058/1303/1389` 初始化/复位/端口路径强制 `PSC.SA_DIS`，`855/1672` 依冻结核心 `st->learning`（默认关闭）；官方 `/interface ethernet switch port` 仅 NAME/SWITCH/DEFAULT-VLAN-ID，无 learn 控件。写 PSC（0x22xx）属 W4，不在本波授权的 “proven-safe W2 window”，未做。
- probe 写入：`param 1; w 0x108 0x3221` → `ret=14 errno=0`；`r 0x108` → `value=0x00000000`（与 #38/#39 一致）。
- 判读：**T9 功能探针不可执行**；trunk 块“读恒 0、写后读回 0”的证据保持，**H-A/H-B 歧义保留**。没有任何 write-effective 学习的证据 → 不构成对“硬件 LAG 不可用”重新定位的反证。

### 3.9 T3（非管理口流量）——不可按原设计执行

- 原设计：lan2↔lan3 短接，板卡持续 ping 使 lan3 有 RX/TX，然后 bond 首从 lan3。
- 事实：bond enslave lan3 即 `dev_close(eth3)`（端口关闭；串口在 T7/T1 均可见 `eth2: phy link down`——短接线对端随 lan3 关闭而 carrier down）。绑定态下短接线无法承载流量；若在非绑定窗口注入，未知单播/ARP 会在短接环内泛洪，风险不可控。
- 处理：按事实记录为不可执行；未做未授权的环回风暴实验。其对“任意 switch 口流量-at-close”这一命题的信息，由 T1/T2（管理口流量有/无）与 T6（纯端口翻转）覆盖。

---

## 4. 硬挂归因（C-R3 假设的收敛）

| 组合 | 观测 | 结论 |
|---|---|---|
| mode-0，后端**未门控**，#39-2 交互触发（Boot #39 镜像） | **HARD WEDGE**（历史正例） | 唯一正例 |
| mode-0，后端门控，scheduler 触发（T1） | 存活 | 门控消除 |
| mode-0，后端门控，#39-2 同交互触发（T1LIVE） | 存活 | 触发通道非变量 |
| mode-0，后端门控，静默（T2） | 存活 | 流量非必要 |
| mode-0，后端门控，was_up=0（T7） | 存活 | dev_close 分支非充分 |
| mode-0，后端门控，首从 lan4（T5） | 存活 | 端口4/首从非充分 |
| 纯端口翻转（T6） | 存活 | 基础端口路径非充分 |
| mode-1 + 后端活跃（T4B） | 存活，且组编程成功 | 后端在官方模式集合可安全运行 |
| mode-1 + 后端关闭（T4A） | 存活 | 对照 |

- **最小必要组合（真硅差分）**：`mode-0 balance-rr` 的 enslave 序列 + C19 后端（`switch_bond_add` 工作队列/PTGC 编程）。官方 bonding 对 mode 0 从不调用 switch（C-R3 REA：`0x1033fc` 行 272/290–295、`0x104dd8` 行 35–41、`bond_netdev_event` 无 CHANGEUPPER），因此官方模式门即官方语义，且在本波全部安全变体中未再触发硬挂。
- **已排除/削弱**：基础 `dev_close`/端口关闭（T6）；stock 6.18 D-5（MAC/MTU/`dev_open` 在所有门控测试中仍执行）；管理流量必要性（T2）；was_up=1 必要性（T7）；首从/端口4（T5）；“后端存在即挂”（T4B）。
- **仍未定位**：后端内部确切卡点（PTGC 寄存器写 vs 工作队列/RTNL 竞态 vs 与 enslave 的时序交互）。故意用 #39 镜像+简化触发复现**未成功**（板卡存活、peer 可达）→ 强时序/状态敏感性；#39-2 现场仍为唯一正例。H1（端口关闭路径）作为独立充分条件排除；H2/H3 未被本波正例证据区分（历史正例串口静默+peer 不可达仍与“控制台锁/关中断自旋”一致）。
- **D-3 真硅实证（新发现）**：stock 6.18 `bond_release` 在移除 bond 后不恢复从设备 up（官方 5.6.3 会 `dev_open`）。T1 首轮移除 bond 后 lan4 保持 DOWN（`flags 0x1002`），官方 `enable` 因 disabled=no 已是 no-op，管理不返回；经 OOB `ip link set eth4 up` 恢复（测试基建，非验收证据）。后续测试的恢复脚本改为官方 `disabled=yes; :delay 1; disabled=no` 翻转，均成功恢复管理。**建议后续 S-1 扩展对齐 `bond_release`（D-3）**，避免软件 LAG 拆除后管理口滞留 down。

---

## 5. SysRq 诊断（主 agent 追加指令，2026-12-04）

### 5.1 配置检查（Phase P 项）

- 生产 `$K/.config` 与 T8 scratch 配置均：`CONFIG_MAGIC_SYSRQ=y`、`CONFIG_MAGIC_SYSRQ_DEFAULT_ENABLE=0x1`、`CONFIG_MAGIC_SYSRQ_SERIAL=y`、`CONFIG_MAGIC_SYSRQ_SERIAL_SEQUENCE=""`。
- 注：未来 T8 重建建议设 `DEFAULT_ENABLE=0xffff`（本波未重建）。

### 5.2 健康态双通道证明（DIAG 轮，Boot #39 镜像，kernel 同一 `14d27265…`）

- OOB：peer dbgsh 读 `/proc/sys/kernel/sysrq`；诊断例外 `echo 1 > /proc/sys/kernel/sysrq`（RAM，记录）；`echo h > /proc/sysrq-trigger` → 串口 `[62.06] sysrq: HELP : loglevel(0-9) … show-backtrace-all-active-cpus(l) … show-task-states(t) …`。**PASS**。
- 串口：`sendbreak_char.pl /dev/ttyACM1 h`（`POSIX::tcsendbreak` + 'h'）→ 串口 `[69.56] sysrq: HELP : …`。**PASS**（串口写方向 + BREAK 解码链路已证）。
- 只使用允许键 h；未触碰 b/c/o 等重启/崩溃键。

### 5.3 wedge 窗口尝试

- 为获得 wedge 窗口，DIAG 轮使用 **Boot #39 未门控镜像**（fp `ed6d7b80…`、bonding `6b806fa7…`）执行简化版 #39-2：`add name=b39diag slaves=lan3` + 交互式 `set slaves=lan3,lan4` + 服务器 ping。
- 结果：**未复现硬挂**（monitor 150 s 内 peer 全程 true、板卡存活；无 wedge 窗口）。因此串口 BREAK `l`/`t` 与 OOB `echo l/t > /proc/sysrq-trigger` 的 wedge 窗口步骤**未被执行**（无正例可用）；协议与工具已就绪，记录为后续正例的第一动作。
- 历史对照：#39-2 硬挂时串口静默且 peer 不可达（OOB 无响应）——该事实仍支持“控制台锁死亡/全 CPU 关中断自旋”方向（H3/H1 变体），但未在本波重新取得正例。
- 诊断例外台账：`echo 1 > /proc/sys/kernel/sysrq`（RAM-only）。

---

## 6. C19 定位与交付（Phase K）

### 6.1 用户裁定（2026-12-04，authoritative）

C19 重新定位为：**EN7581 硬件 LAG 卸载不可用（未证实可用）；交付官方同型软件 LAG + 显式能力声明**。Airoha EN7581 GSW 厂商文档用户暂未持有（H-C/H-A2 记为暂不可解，待文档到达后再评）。

### 6.2 证据对裁定的支持

- 官方 net 从不写 `0x100–0x120`（trunk）——Boot #38/#39 探针与 REA 一致；官方默认 mode 0 不触发 switch LAG。
- trunk 块读恒 0；probe 写（`0x100–0x120` 多项、`0x108=0x3221`）均 `errno=0` 但读回 0。
- T9 功能探针不可执行（官方 SA 学习关闭），**无任何 write-effective 证据**。
- Boot #40 模式门（官方 mode 集合）修复 #39-2 的 mode-0+后端硬挂；软件 bonding 在全部测试变体安全。
- T4B 证后端可对 mode-1 编程 PTGC0 组且板卡存活——但无数据面证据、无官方使用路径、读回仍 0，故不改变“不可用（未证实可用）”的交付裁定。

### 6.3 已落盘

- 两副本能力矩阵（`doc/20261203_2159/` 与 `doc/20261203_workload/`，更新后均 **`a58abb4e…`**，逐字节相同）：第 23 行 LAG、§2 W2、§3.4、§4 已更新（含用户裁定、T9 不可执行、楔形矩阵结论、Airoha 文档待获得）。
- 服务器 NOTES `NOTES_WP7_REALDEV.md`：已追加 WP12 Boot #39/#40 小节（见 §6.4 文本）。
- 活动哈希登记：`b19_common.py`/`b20_common.py`/`b21_common.py`/`b39_common.py` 的 `FP_SHA/FP_SIZE` 全部更新为 `2b03144e…`/1,354,936（含 Boot #40 注释）；`b40_common.py` 原生即新模式门件。
- 本报告 + `SHA256SUMS.b40` 自校验。

### 6.4 NOTES 追加文本（服务器）

已在 `/home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod/realdevice_merge/NOTES_WP7_REALDEV.md` 末尾追加 `## WP12 — Boot #39/#40：C19 官方对齐、模式门、真硅硬挂归因与软件 LAG 最终交付（2026-12-04）`，内容覆盖：Boot #39 结果（G2 36/36、G5' 硬挂、P0/P1 分支 C）；C-R1/C-R2/C-R3 结论；Boot #40 模式门构建/QEMU/FIT/T 矩阵/SysRq；D-3 新发现；硬挂最小必要组合；用户裁定；遗留项。

---

## 7. G6 收尾与终态

- 每轮 cleanup 24/24 PASS：对象清理（bond/scheduler/script/address/ARP）、`write-sect 0/0`、`/export` 对 Boot #28 基线 0/0（在板可达轮次；T1 首轮因 D-3 管理未返回，经 OOB 恢复后 cleanup 24/24）、tmp 探针清除、串口最终副本、按精确 PID 停止驱动、relay `c1 10` 断电 ≥32 s、ping 100% 丢包。
- 最后一轮 DIAG：断电保持 **32.3 s**，relay 回复 `c1 10`，ping 100% 丢包；板子 **OFF**。
- `Module.symvers` 多次构建后均恢复并复核 **`8d6da9db…`**。
- 零 git（R-09）；Windows 模块镜像树未写。

---

## 8. 异常、脚本缺陷与负结果（R-10 如实登记）

1. **服务器网络中断（2026-12-04 ~07:56–08:03 服务器本地时间）**：Phase P 诊断内核构建完成后服务器从 192.168.50.112 失联约 5–7 分钟（ping 目标不可达、SSH 超时）；恢复后 `uptime -s=2026-11-28`（5 天 11 小时）→ **未重启**，为网络/交换路径中断，非内核构建所致。期间无法访问服务器；恢复后继续，产物完好。
2. **T4B `lag_enable_runtime_1` 假 FAIL**：dbgsh 输出 `~ # Y`（提示符与值同行），严格 `^...$` 谓词未匹配；原始文件 `lag_enable_set.txt` 明确 `Y`。已修 regex；后续 T4A 复核 PASS。属脚本谓词缺陷。
3. **T9 尝试 1 脚本缺陷**：busybox `ip neigh replace` 不支持（`invalid argument 'replace'`），静态邻居未装 → ATU 无条目；无越界访问。属脚本缺陷，非板级。
4. **T9 尝试 2 不可执行**：官方路径已证出帧（`sent=2`），但 ATU `count=0`；SA 学习被官方/冻结配置关闭（PSC `SA_DIS`；官方无 learn 控件）。记录为**功能探针不可执行**，不补造数据；H-A/H-B 歧义保留。
5. **T1 首轮恢复依赖 OOB 介入**：stock `bond_release`（D-3）不恢复从设备 up，lan4 保持 DOWN，官方 `enable` no-op；经 OOB `ip link set eth4 up` 恢复管理（测试基建，不作为验收证据）；后续恢复脚本改用官方 disable/enable 翻转。`management_recovered` 在介入后 PASS，如实登记。
6. **T3 不可按原设计执行**：binding 使 lan3 端口关闭，短接线无法在绑定态承载流量；为避免短接环泛洪未做未授权实验；按拓扑事实记录。
7. **DIAG 身份检查假 FAIL**：OOB `busybox sha256sum /ros/...` 输出在该次 wait 内未返回（identity.txt 仅见回显）；#39 镜像身份由 TFTP sha `606301b2…` 与 U-Boot `tftp_bytes=127,482,807` 钉死，成员哈希见 `board22_wp12c39` 成员证明。属 OOB 读取时序缺陷。
8. **DIAG wedge 未复现**：简化版 #39-2 触发存活；hardwedge 强时序/状态敏感。#39-2 仍是唯一正例。
9. **T8 不可行**：见 §2.4（PERF_EVENTS ABI/roscompat panic）；`-dbg` FIT 未 boot。
10. **SysRq 诊断例外**：`echo 1 > /proc/sys/kernel/sysrq`（RAM-only，记录）。

---

## 9. 交付物与哈希（详见 `SHA256SUMS.b40` + `.verify`）

| 交付物 | 路径 | 关键值 |
|---|---|---|
| 本报告 | `board23_wp12c40/wp12c40_board40_report.md` | 见 SHA256SUMS |
| 生产 FIT | `build/xg-md-fwdfast-p0-wp12c40-mem.itb`（TFTP 同名） | `accb420a…`/127,488,943 B |
| initrd | `build/initrd-fp-p0-wp12c40-mem.cpio` | `d30f688c…`/110,252,724 B |
| ITS | `build/xg-md-fwdfast-p0-wp12c40-mem.its` | `9f3dd1bd…` |
| 成员证明 | `build/memberproof/`（A0–A2 vs B0–B2） | kernel/fdt 同，#39→#40 仅 fp |
| 模式门 ko | `en7581_fp_work_lag/en7581_fp.ko` | `2b03144e…`/1,354,936 B |
| P1 证据 | `10_p1_build/`（patch、source/build 哈希、symvers） | — |
| P2 证据 | `20_p2_qemu/`（gate、initrd、console `593a68dd…`、results/reparse） | 0 FAIL |
| P4 证据 | `build/mkimage_dbg.log`、`hashes_dbg.txt`、`build/DO_NOT_BOOT_b40_dbg.md` | `5070fff6…`/`b9506a64…` |
| 真机证据 | `attempts/<TEST>/{00_preflight,10_g1,20_g2,30_board,90_cleanup}` | 每轮 G1 61/61、cleanup 24/24 |
| SysRq 证据 | `40_sysrq_diag/`（sysrq_oob_h_serial.txt、sysrq_serial_h_serial.txt、wedge_timeline.json、diag_result.json） | 两通道 PASS |
| 串口（每轮） | `attempts/<TEST>/90_cleanup/serial_boot40_final.log` | 哈希见 SHA256SUMS |
| 能力矩阵 | Windows 两副本 | `a58abb4e…`（相同） |

---

## 10. 终态声明

- 板卡：**断电**（最后 DIAG 轮 relay `c1 10`、保持 32.3 s；ping 100% 丢包）。
- 单飞锁：本波结束释放（holder 精确 PID 停止 + `flock -n` 实测 LOCK_FREE）。
- 服务器：仅 `board23_wp12c40/`、TFTP 两个新 FIT（`wp12c40-mem`/`wp12c40-dbg`）、`/home/free/real/wp11/{run_b40_boot.sh,run_b40_dbg_boot.sh,run_b40_diag.sh,sendbreak_char.pl,wp12a_bootargs_b40dbg.txt,wp12c40-boot40.log,wp12c40-diag.log}`；**Windows 模块镜像树未写**。
- 冻结模块源码：零改动；官方二进制：零改动；内核生产树：零改动（`Image.gz=14d27265…` 未替换）；`Module.symvers=8d6da9db…`；零 git（R-09）。
