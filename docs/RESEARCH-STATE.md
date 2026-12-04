# RESEARCH-STATE — 交付后终态（Boot #41 完成，2026-12-04）

本文件是仓库的“当前状态快照”，优先级高于各历史报告中的旧结论。历史文档保留原样，
以保留审计链；冲突时以本文件 + 最新 Boot 记录为准。

## 1. 平台与基线

| 项 | 值 |
|---|---|
| 板卡 | Nokia XG-040G-MD（Airoha EN7581 / AN7581） |
| 官方用户态 | RouterOS 7.26beta7 arm64 |
| 内核 | Linux 6.18.60 realdev，`#140`（`.version=140`） |
| 内核 `Image.gz` | `14d272659463982a4a84d2da1a46055e3d69b9bcdd88dd1bd61848d057e92e73` |
| PONWRT 基线 | `f6977f2947eb355b106470354feae3d14868fbdd` |
| 最终后端 | `en7581_fp_work_lag`，模式门后源码 `en7581_gsw.c` = `3678fccd…` |
| 最终后端 `.ko` | `en7581_fp.ko` = `2b03144e305af68ebfc10df7450149b02c4987ae3dd0c99296a1f67288d797e7`（1,354,936 B） |
| 最终 switch | `switch_work_c6/switch.ko` = `678f0e0d5a411cc49843566a5879099691b66d1dbcebfee0603ebe727aa9f039` |
| patched bonding | `bonding.ko` = `f684d450bb3f2853adb200fbb96e25c0836951f2f418972beafa527fbd372dac`（1,280,216 B；C19R enslave + D-3 release 并集） |
| Boot #41 FIT | `xg-md-fwdfast-p0-wp12c41-mem.itb` = `006631497988ed200e01bad2abb9c534e27fd438e7911a37a923c54cebea8886`（127,489,079 B） |
| Boot #41 initrd | `4df645fe25735e30981654636af96b97f42807a499eac8835eb82c4eb96354f3`（110,252,860 B；唯一成员差异 `bonding.ko`） |
| 上一镜像（Boot #40） | FIT `accb420a…`/127,488,943 B；initrd `d30f688c…`/110,252,724 B |

## 2. 已闭环（真机证明）

### 2.1 C5 / C6 — 真机 Boot #38 证明

- **C6（FDB 删除）**：真硅 **PASS 34/34**。`bridge host add` 后 ATU 快照 count 10→11，
  `02:dd:57:38:c6:01 VID 1 port_mask 0x04 static 1`；`bridge host remove` 后条目消失、
  count 回 10；重复一轮仍成立；`0x89FE` 独立交叉命中 port=2。
- **C5（ATU 全表 dump）**：真硅 **PASS 26/26**。debugfs `en7581_gsw/atu` 三次读取
  0.043/0.043/0.044 s，`count=10 table=2048 truncated=0`，`seq` 递增；无
  `ATU search failed`、无 soft lockup。
- 证据：`docs/board/reports/board21_wp12c38/wp12c38_board38_report.md`。
- 注意：C5 的“硅上 `-ETIMEDOUT` 逃逸路径”无法在健康硅上强制，其有界性由墙钟 + 源码
  上限 + QEMU C5.7 三重证据给出（标记 **假设/待证**，见 F-38-06）。

### 2.2 C19 — CLOSED：软件 LAG 官方奇偶交付（2026-12-04 用户裁定）

- **官方语义（C-R3 REA）**：官方 5.6.3 bonding 仅对 **mode∈{1,2,4}**（且从设备
  `priv_flags` 位 31）调用 `switch_bond_add/set_state/del`；**默认 mode 0（balance-rr）
  官方从不编程 trunk 块**。官方 `bond_netdev_event` 无 CHANGEUPPER 分支。
- **内核对齐**：`wp12c19r_bond_enslave_align.patch`（build-time，见 `kernel/PATCHES.md`）
  使 stock 6.18 在 enslave up 从设备时按官方语义 `dev_close` 后继续；
  `wp12c19t_bond_release_reopen_align.patch` 使 release 后按官方语义恢复 up；
  并集 `bonding.ko=f684d450…` 已上板（Boot #41），官方路径回归 G2 36/36 不受影响。
  Boot #41 mode-1（后端活动）暴露 C19 teardown 残留：最后离开成员的端口未重放
  standalone 配置 → lan4 不转发（内核 flags/IP/路由均正常）；已记录为后续项。
- **官方模式门**：`wp12c19s_wedge/fix/wp12c19s_c19_mode_gate.patch` 已应用，源
  `en7581_gsw.c=3678fccd…` → `en7581_fp.ko=2b03144e…`/1,354,936 B。mode 0 后端静默
  （与官方一致）；mode∈{1,2,4} 才进入 C19 后端。
- **Boot #40 真硅**：
  - **T4B（mode-1，lag_enable=Y）：后端在硅上真实生效**——`LAG member 3 present` →
    `LAG group 0 enabled: ports 3+4 (bond 1)` → 释放 `LAG group 0 disabled`，板卡存活；
  - **T4A（mode-1，lag_enable=0）**：后端静默，存活（对照）；
  - **T1/T1LIVE/T7/T5/T2（mode-0 + 模式门）**：后端零 LAG 行，全部存活；T1LIVE 与
    #39-2 使用同一交互式 SSH 触发通道仍安全 → 触发通道非变量。
- **硬件 LAG 结论（用户裁定，2026-12-04）**：**EN7581 硬件 LAG 卸载不可用（未证实
  可用）**。trunk 块 `0x100–0x120` 读恒 0；写入被接受（`errno=0`）但读回仍 0
  （Boot #38/#39 P1 与 Boot #40 T9 同证）。T9 短接线 SA 学习功能探针**不可执行**：
  官方/冻结配置关闭 SA 学习（ATU `count=0` 共 13 次 dump；PSC `SA_DIS` 强制置位；
  官方 port 菜单无 learn 控件），无法观测 PTGC0 写的转发效果 → **H-A/H-B 歧义保留**。
  官方 net 从不编程该块；无任何 write-effective 证据。Airoha EN7581 GSW 文档待获得
  （H-C/H-A2 暂不可解）。
- **交付**：官方同型软件 LAG + 显式能力声明；能力矩阵两份副本最终
  **`a58abb4e…`**（`doc/20261203_2159/` 与 `doc/20261203_workload/`，逐字节相同；
  仓库内为 LF 文本，同哈希）。

### 2.3 lan4-enslave wedge — 交付配置下不可复现（微故障待证）

- **唯一正例**：Boot #39-2（mode-0 balance-rr enslave + **未门控** C19 后端 + 交互触发）。
- **Boot #40 真机矩阵（11 次启动：10 个 T 轮 + 1 次 SysRq DIAG）**：T6/T1/T1LIVE/T2/T4A/
  T4B/T5/T7 **全部 SURVIVED**；**10 个 T 轮每轮 G1 61/61、cleanup 24/24**；T6 轮 G2
  **36/36**。SysRq DIAG 轮为轻量身份检查（`diag_result.json`；两处 OOB 读取时序假 FAIL，
  Boot #39 镜像身份由 FIT sha `606301b2…`/U-Boot `tftp_bytes` 钉死），非完整 G1。
  - **T6（纯 lan4 `disabled=yes; :delay 1s; disabled=no`）SURVIVED**（串口证 eth4
    link down/up）→ **基础端口关闭路径单独不构成硬挂（H1 作为独立充分条件被排除）**。
  - T1LIVE 复刻 #39-2 的同一交互触发通道仍存活 → 触发通道不是变量。
  - mode-0 的 scheduler/静默/was_up=0/首从 lan4 各变体均存活；mode-1 后端活跃（T4B）
    亦存活 → **后端存在本身不触发硬挂**。
- **最小必要组合（真硅差分）**：`mode-0 balance-rr` 的 enslave 序列 + **C19 后端活动**；
  后端内部确切卡点（PTGC 写 vs 工作队列/RTNL 竞态 vs 时序交互）**待证**；强时序/状态
  敏感——用 Boot #39 镜像 + 简化触发**故意复现未成功**（DIAG 轮板卡存活、peer 可达）。
- **交付配置判定**：模式门后（官方语义）在本轮全部对抗性变体中不可复现；**唯一正例
  仍是 #39-2**，其现场保留为后续 REA/差分的第一手证据。
- **用户决定（2026-12-04）**：wedge 微机制调查**关闭为“待证”**，本波不再投入；SysRq
  双通道（OOB `/proc/sysrq-trigger` 与串口 BREAK+'h'）已证，作为未来窗口的第一动作。
- **SysRq 取证通道已证**：健康态 OOB `echo h > /proc/sysrq-trigger` 与串口 BREAK+'h'
  均在串口打印 HELP（**两通道 PASS**）；本轮无 wedge 窗口，`l`/`t` 未执行；协议与工具
  就绪，作为未来正例的第一动作。诊断例外 `echo 1 > /proc/sys/kernel/sysrq`（RAM）。
- 证据：`docs/board/reports/board22_wp12c39/`（正例）与
  `docs/board/reports/board23_wp12c40/`（矩阵/SysRq）。

### 2.4 Boot #40 Phase P（服务器侧）与 QEMU

- **P1 模式门构建 PASS**：source `3678fccd…`、`en7581_fp.ko=2b03144e…`、8 参数不变、
  `Module.symvers=8d6da9db…`。
- **P2 QEMU 回归 PASS，0 FAIL**：C3 12/0、C19 37/0、C1 47/0、C2 11/0、C4 11/0、C5 9/0、
  P4 23/0、Q1 34/0；官方 CLI mode-0 后端零 LAG、mode-1 `LAG member`/`LAG group 0
  enabled`；唯一 crash 行为既有 packet_hook `dev_add_pack` WARN（历史同型）。
- **P3 FIT PASS**：`accb420a…`/127,488,943 B；kernel/fdt 与 Boot #39 逐字节相同，唯一
  成员差异 `ros/en7581_fp.ko`；布局门通过，TFTP 实传同值。

## 3. 待证 / 未闭环

### 3.1 T9（trunk 块功能探针）— 不可执行

官方/冻结配置关闭 SA 学习（ATU `count=0`；PSC `SA_DIS`；官方无 learn 控件），短接线
SA 学习功能探针无法观测；H-A/H-B 保留。需 Airoha 文档或受控 PSC 学习实验（超出既有
授权窗口）。

### 3.2 T8 调试内核 — 推迟（ABI 原因，DO-NOT-BOOT）

- 最小 NMI 集需 `PERF_EVENTS=y`（arm64 `HAVE_HARDLOCKUP_DETECTOR_PERF` 条件）。
- `-dbg` 构建产物：`Image.gz=5070fff6…`、FIT `b9506a64…`；QEMU 预验证同生产模块集启动
  时 `roscompat` 在 `mod_sysfs_setup` Oops → init panic（配置增量 ABI 不兼容）。
- **T8/Phase D 推迟**；`-dbg` FIT 已标注 **DO-NOT-BOOT**。未来需一次性重建
  roscompat + 全部 18 个模块（接受二进制变化），并设
  `CONFIG_MAGIC_SYSRQ_DEFAULT_ENABLE=0xffff`。

### 3.3 D-3 — CLOSED：`bond_release` 恢复 UP 已对齐（Boot #41 真硅）

stock 6.18 `bond_release` 移除 bond 后不恢复从设备 up；官方 5.6.3 `__bond_release_one
@0x104dd8`（行 26 快照 IFF_UP、行 116 `dev_close`、行 123–125 条件 `dev_open`，且不受
`all/unregister` 门控）会恢复。S-1 补丁 `wp12c19t_bond_release_reopen_align.patch`
（与 C19R 并集构建 `bonding.ko=f684d450…`）已上板：
- **mode-0**（模式门后端静默）：释放后 eth3/eth4 `0x1003`，管理路径 +32.0 s 下降、
  **+43.2 s 自行恢复（无 OOB 协助）**；PASS。
- **mode-1**（后端活动）：LAG enabled→disabled、0 crash；释放后 OOB flags
  eth3/eth4 均 `0x1003`（eth4 state UP、IP/路由在）→ 内核恢复成立；管理路径异常
  归因 C19 teardown（见 §2.2），不改变 D-3 结论。
- QEMU：pos0 0x1003、neg0 对照 0x1002、pos1 0x1003 + LAG、合并门 0 FAIL。
证据：`docs/board/reports/board24_wp12c41/wp12c41_board41_report.md`、
`docs/notes/wp12c19t_bond_release_align_notes.md`。

### 3.4 Airoha EN7581 厂商文档

交换/寄存器与 trunking 机制的厂商文档仍 **待获取/待核实**。现有 MT7531 公开 RM 只能
部分参考（`0x6000–0x61ff` 为 Port 6 SGMII，不是通用 trunk 块），不能替代 EN7581 事实。
在该文档到位前，涉及 PTC/PTGC 与未公开寄存器的结论一律标 **假设/待证**。

### 3.5 T3（非管理口流量）— 不可按原设计执行

lan3 入 bond 即 `dev_close(eth3)`，lan2↔lan3 短接线在绑定态无法承载流量；按拓扑事实
记录，未做未授权的环回风暴实验。管理口流量有/无已由 T1/T2 覆盖。

### 3.6 其他

- C5 硅上 `-ETIMEDOUT` 逃逸：无法在健康硅强制（**假设/待证**；三重间接证据）。
- 构建逐字节可复现：**有条件**（同工具链/配置/路径）。
- QEMU DTB fixture：`.dts` 源未保存（**假设/待证**）。
- PONWRT 最小构建路径：`target/linux/prepare`/`compile` 未单独留证（**假设/待证**）。

## 4. Boot #40 结果速览（2026-12-04，11 次启动）

| 轮次 | 关键条件 | 结果 |
|---|---|---|
| T6 | 纯 lan4 disable/enable（官方 CLI） | **SURVIVED**；G2 36/36；H1 独立充分性排除 |
| T1 | mode-0 + 模式门；scheduler `set slaves=lan3,lan4` | **SURVIVED**（后端零 LAG） |
| T1LIVE | mode-0 + 模式门；#39-2 同交互 SSH 通道 | **SURVIVED**（peer 全程可达） |
| T4B | mode-1 + lag_enable=Y | **SURVIVED**；`LAG group 0 enabled: ports 3+4 (bond 1)` |
| T4A | mode-1 + lag_enable=0 | **SURVIVED**（后端静默） |
| T7 | was_up=0（预禁用 lan4） | **SURVIVED** |
| T5 | 首从=lan4 | **SURVIVED**（后端零 LAG） |
| T2 | 静默关闭（无管理流量） | **SURVIVED** |
| T9 ×2 | 短接线 SA 学习探针 | **NOT EXECUTABLE**（官方 SA 学习关闭；H-A/H-B 保留） |
| DIAG | SysRq；Boot #39 镜像故意复现 | 双通道 `h` PASS；复现**未成功**（无 wedge 窗口） |
| T8 | 诊断内核（NMI/lockdep） | **DEFERRED**；`-dbg` FIT DO-NOT-BOOT |

- 10 个 T 轮每轮 G0 preflight **24/24**、G1 **61/61**、cleanup **24/24**；SysRq DIAG
  轮为轻量身份检查（不含完整 G1）；每轮 `write-sect 0/0`，`/export` 对 Boot #28 基线
  0/0（板可达轮次）。
- 终态：板卡断电（每轮 relay `c1 10` ≥32 s，ping 100% 丢包；最后 DIAG 32.3 s）；单飞锁
  释放；`Module.symvers=8d6da9db…`；零 git（R-09）。

## 4.1 Boot #41 结果速览（2026-12-04，三次启动）

- 镜像 `00663149…`/127,489,079 B；唯一成员差异 6.18.60 `bonding.ko`→`f684d450…`；
  kernel/fdt 与 #40 逐字节相同。
- 轮次：#41-1 夹具缺陷安全中止（scheduler 非一次性）；#41-2 mode-0 PASS / mode-1
  管理路径异常；**#41-3 最终**（测试前官方 CLI 配 ether3 OOB 地址；mode-1 无协助
  窗口 120 s；+180 s 官方端口重初始化仅清理用）。
- G0 24/24；G1 61/61（板侧 bonding `f684d450…`）；G2 36/36；cleanup 24/24。
- D-3：mode-0 PASS（drop 32.0→back 43.2，0x1003）；mode-1 内核 PASS（OOB 0x1003 ×2，
  LAG enabled/disabled，0 crash），唯一 FAIL=`mode1_mgmt_recovered_no_oob`（C19 teardown）。
- G6：`write-sect 0/0`、`/export` 对 #28 基线 0/0、residue/tmp 全清；串口 136,211 B
  `3b4ef641…`；断电 `c1 10` ≥32 s；板卡 OFF；锁释放。

## 5. 已知未闭环 / 待证清单

| 项 | 状态 | 说明 |
|---|---|---|
| D-3 `bond_release` 对齐 | **CLOSED** | Boot #41：mode-0/mode-1 释放后 flags 0x1003；mode-0 管理路径无协助恢复；mode-1 管理路径异常归因 C19 teardown |
| 后端硬挂确切机制 | **CLOSED（待证）** | 用户 2026-12-04 决定关闭调查；唯一正例 #39-2；SysRq 双通道已证 |
| T9 H-A/H-B（trunk 写效果） | **不可执行** | 官方 SA 学习关闭，无 write-effective 证据 |
| T8 调试内核（NMI/lockdep） | **推迟** | PERF_EVENTS 配置增量 ABI 不兼容；需重建 18 模块 |
| Airoha EN7581 厂商文档 | **待获取** | 未公开寄存器/trunking 结论只能标假设 |
| C5 `-ETIMEDOUT` 硅上逃逸 | **假设/待证** | 健康硅无法强制，三重间接证据 |
| `0x89FE sub-11` / `0x89F1` 等官方协议面 | 见历史文档 | 部分为基线豁免，见 `docs/exemptions/` |
| 构建逐字节可复现 | **有条件** | 需同工具链/同配置/同路径；哈希为实验基线 |

## 6. 状态口径

- **PROVEN**：真机实测通过；
- **IMPLEMENTED**：已实现且 QEMU 通过、待真机；
- **CLOSED / 裁定**：用户已裁定交付口径（C19 = 软件 LAG 官方奇偶）；
- **GAP/BLOCKED**：缺口/官方用户态门控；
- **假设/待证**：证据不足，不得对外表述为已验证。

最终能力矩阵见 `docs/SWITCH_OFFLOAD_CAPABILITY_MATRIX.md`（2026-12-04 最终，
`a58abb4e…`）；C1–C6/C19/P4/Q1 的状态以本文件与矩阵第 23 行/§2 W2/§3.4/§4 为准。
