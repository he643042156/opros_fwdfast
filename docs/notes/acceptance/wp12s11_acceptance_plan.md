# WP12S11 — 官方 CLI 全面验收计划（RouterOS 7.26beta7 / XG-040G-MD / EN7581）

- 文档 ID：`WP12S11-ACCEPTANCE-PLAN-20261205`
- 生成日期：2026-12-05（服务器 ax3lab CST）
- 角色：研究/规划子代理交付。**本波零上板、零 flock、零 git、零台账写入、零构建**；只读服务器证据与公开手册。
- 验收对象：官方 RouterOS **7.26beta7**（build 2026-11-19 12:13:35）用户态 + 我方 6.18.60 内核 **#141** + 交付模块集：
  - `en7581_fp.ko` = `5b900d15a6c4d38b86903bd75bb66cc7370cf257115282e17c1b758dcb813ce0` / 1,355,264 B
  - `packet_hook.ko` = `b6f4d15f812e7e6af33368b5f411f5c8224d2a6543be13d41243859763035a76` / 1,308,744 B（两路径）
  - `bonding.ko` = `f684d450bb3f2853adb200fbb96e25c0836951f2f418972beafa527fbd372dac` / 1,280,216 B
  - `switch.ko` = `678f0e0d5a411cc49843566a5879099691b66d1dbcebfee0603ebe727aa9f039` / 549,336 B
  - `ppp_generic.ko` = `6f9851ace2f1bc3a6c1c304cbcb1c8f1e8c4cd65a20e991859981829695420cb` / 556,816 B（K1；官方 5.6.3 `970e0d34…` 未动）
  - `.mem` = `5a566ab8d959db12f317ed55a3b80462d2e18b94ac044a50f45b2b7619200b13`（Lever B，S-8 授权件）
  - 基线 FIT：`xg-md-fwdfast-p0-wp12c43-mem.itb` = `13b17800ca148e9334ca095e120fabd49415bff11bd773a787842a3485c09bad` / 127,519,347 B（Boot #43 终态；内核 #141 `6b8e4630…`）
- 拓扑口径（用户 2026-12-05 确认）：lan2/lan3 **无电缆**（短接线已移除）；lan4 = 管理链（服务器 → 192.168.50.1 → 板 192.168.50.136，仅传输）；ether3（2.5G/GDM4）→ OpenWrt peer 为**唯一数据面对端**；pon1 浮空。
- 规则：R-01（未知行为先 REA、官方二进制为准）、R-06（单飞/串口/断电 ≥30 s）、R-10（逐项证据、负结果保留）、S-10（先 REA 后设计）、PON R1/R5/R10（官方用户态零改、RAM-only、凭据不入库）。
- 手册定位：`https://manual.mikrotik.com/docs/cli-reference/`（sitemap 实测 **docs-version 7.26**，1,115 个 CLI 页面、44 个顶层节）。手册是**覆盖面清单**，不是行为权威；设备侧 7.26beta7 CLI（既有 REA/板级证据）是行为基准。

---

## 0. 结论速览

| 项 | 数值/结论 |
|---|---:|
| 台账复核（自算 latest-by-id） | 物理行 **1,242** / 唯一 Gate **1,137** / 全部状态：PASS 470、H 249、E 113、P 127、DIFF-V 95、N 24、X 25、DIFF 9、FAIL 8、FAIL-STAB 3、D 3、PARTIAL-by-design 10、NOT-CLOSED 1 |
| latest-by-id PARTIAL | **0**（S-10 的 60 个 A 类已由 Boot #42/#43 全部处置） |
| 本计划测试项（feature/menu 粒度） | **151 个测试 ID** = Cat-A 96（含 14 项 `A(条件)`、3 项 `A(R)`、2 项 `A(OOB)`）+ Cat-B 32 + Cat-C 9 族/**27 Gate** + Cat-D 14；另有 §4 未分类-待证 7 |
| Cat-A 无条件下可执行 | **82 项**（仅需 OpenWrt peer + 管理链；其中数据面项依赖 PRE-01 对端探针） |
| Cat-A 预计板时（全量） | **约 7 h 35 min**（含前置/清理；3–4 次启动，每次断电 ≥32 s；加 20% 余量约 9 h） |
| Cat-A 预计板时（复用 Boot #42/#43 已 PASS 证据，仅跑增量） | **约 4 h 55 min**（2 次启动；加余量约 5.5–6 h） |
| 分类计数（按测试项） | A 96 / B 32 / C 9 族（27 Gate）/ D 14；另有 §4 未分类-待证 7 项 |
| 需先跑的对端能力探针 | iperf3/iperf、udhcpc/udhcpd/dnsmasq、pppd/pppoe、IPv6、tcpdump/nc、snmpd、ntpd、radvd/odhcpd、bird/quagga、strongSwan、RADIUS、HTTP 服务、ACME；见 §3.1 |

**一句话**：全台账 latest-by-id PASS 470（其中 Boot #42 追加 43 行 PASS、Boot #43 追加 4 行 PASS）；本计划把手册 44 节对到设备实际剖面后，把“现在就能验”的 82 项收敛为 7 个板级批次，把 GSW 端口数据面（短接线移除后无对端）与 2.5G 速率等 32 项如实归 B，把 mesh/ovpn/macsec、隧道模块、硬件 LAG、DHCP option 数据表等 27 个 Gate 归 C，把 PON/无线/存储等 14 类归 D，并留下 7 个有明确缺口的待证项。

---

## 1. CLI 表面地图：手册 44 节 × 设备 7.26beta7

### 1.1 设备侧权威结构（先看这个）

| 事实 | 内容 | 证据 |
|---|---|---|
| 官方 console `.mem` | 2,162,712 B / 5,967 条记录 / 根记录 `0x40019a3c` / **根子菜单 80 项**（含脚本关键字） | `$S/switch/mem_evidence/08_full_record_tree.txt`（`3212f732…`），sha `77810ccc…` |
| 包集合（官方 bundle） | `/bndl/` 仅 **advanced-tools / dhcp / hotspot / ipv6 / ppp / security / wifi**；`/system package print` 仅 routeros 7.26beta7（13.3 MiB） | 服务器 `work/rootfs/bndl/` 清单；`$C/baseline/package.txt` |
| 交换机剖面 | `switch0 id=51 variant=39` → 官方 `net` 固定映射 `MediatekSwitchOps`；console 只挂载 S1 的 **root/host/port/port-isolation/rule/vlan/reset-counters**；S2/S3 的 40 个 Music/CRS 子菜单不挂载 | `$S/switch/wp12e_switch_submenus_rea.md`（`ae40ae71…`）、`wp12aq`（位集 `{2,6,0x0e}`） |
| 实况接口 | `ether2`=GDM1 CPU conduit；`ether3`=2.5G EN8811H（**非 GSW 口**）；`lan2/3/4`=MT7531AE 交换口 2/3/4；`pon1`=GDM2 PON；`switch1`=MT7531AE | `$C/B1_REPORT.md` “Live interface map” |
| 管理链 | 服务器 `ens18` 192.168.50.112 → 192.168.50.1 → 板 lan4 192.168.50.136（RouterOS 内核 `ros.ip`，非 `/ip address` 对象） | `$C/B1_REPORT.md`；`$S/board25_wp12c42/wp12c42_board42_report.md` §7.3 |
| 数据面对端 | ether3 板侧 `192.168.70.1/24`，OpenWrt peer `192.168.70.2`（OpenWrt Chaos Calmer 15.05.1，peer 控制台 `/dev/ttyUSB2`）；peer→板 dbgsh 2222 可作 OOB | `$S/board24_wp12c41/tools/b41_common.py`（`PEER=192.168.70.2`、`BOARD_ETH3=192.168.70.1`）；`$S/board26_wp12c43/wp12c43_board43_report.md` §4.3 |

> **地址口径冲突（R-10 留档）**：2026-12-05 任务书写作“peer 192.168.70.1/24”，而 Boot #41/#42/#43 工具与报告记录为“板 .1、peer .2”。本计划以 `<PEER_IP>`/`<BOARD_ETH3_IP>` 占位，执行前由 PRE-01 探针与 ping 实测判定；两套地址不得混用。

### 1.2 手册 44 节逐节映射（页数 = sitemap 7.26 页面数；台账行数 = latest-by-id 且 path 以该节开头）

| 手册节 | 页数 | 设备侧状态（7.26beta7） | 证据（台账/结构） |
|---|---:|---|---|
| `app` | 10 | **包缺失（P）**：官方 bundle 无 app-management | `TC-APP-*` 10 行 P；bndl 清单 |
| `beep` | 1 | **硬件缺失（H）**：无蜂鸣器 | `TC-ROOT-BEEP` H |
| `blink` | 1 | **硬件缺失（H）**：根 `/blink` 无 LED 控制；`/interface ethernet blink` 另有 PASS | `TC-ROOT-BLINK` H；`TC-INTERFACE-BLINK` PASS |
| `caps-man` | 24 | **硬件缺失（H）**：无射频；包未装 | `TC-CAPS-MAN-*` 24 行 H |
| `certificate` | 26 | **存在**：`.mem` root 28 kids；12 PASS（B42）+ 3 E（ACME） | `$S/board25_wp12c42` §6.4；`TC-CERTIFICATE-*` |
| `cmr` | 32 | **版本差异（DIFF-V 32）**：`.mem` 仅 `/cmr`→`client` 空壳；官方 bundle 无 cmr 包 | `TC-CMR-*`/`TC-ROOT-CMR` DIFF-V |
| `compare-versions` | 1 | 菜单不存在（DIFF-V；工具页） | `TC-ROOT-COMPARE-VERSIONS` DIFF-V |
| `console` | 2 | **存在**：inspect/settings PASS | `TC-CONSOLE-*` |
| `container` | 14 | **包缺失（P）** | `TC-CONTAINER-*` 14 行 P |
| `disk` | 30 | **硬件缺失（H）**：无 USB/NVMe；NAND 写禁 | `TC-DISK-*` 30 行 H |
| `dude` | 23 | **包缺失（P）** | `TC-DUDE-*` 23 行 P |
| `environment` | 1 | **硬件缺失（H）**：无环境传感器 | `TC-ROOT-ENVIRONMENT` H |
| `file` | 8 | **存在**：copy/head/read/tail/print/remove PASS；`sync`/`rsync-daemon` DIFF-V（beta7 无） | `TC-FILE-*` |
| `import` | 1 | **存在**：PASS | `TC-ROOT-IMPORT` |
| `interface` | 292 | **存在**（269 行）：72 PASS / 129 H（无线/LTE/PoE 等）/ 50 DIFF-V（switch 40 + pwr-line 9 + veth）/ 9 DIFF（7 隧道模块 + switch vlan/rule）/ 3 FAIL-STAB（桥复位路径）/ 3 N / 3 PARTIAL-by-design（WG 私钥） | `TC-INTERFACE-*`；`$C/B1_REPORT.md` |
| `iot` | 61 | **硬件/包缺失（H 21 + P 41）**：无 Bluetooth/LoRa/Modbus 等 | `TC-IOT-*` |
| `ip` | 158 | **存在**（156 行）：76 PASS / 72 E（cloud/ipsec/proxy/hotspot 等）/ 4 FAIL（DHCP option ×3 + VRF）/ 4 N | `TC-IP-*`；§4-2 |
| `ipv6` | 40 | **存在**（40 行）：36 PASS / 4 FAIL（DHCP option 数据类型） | `TC-IPV6-*`；§2.3 C-06 |
| `lcd` | 11 | **硬件缺失（H）**：无面板 | `TC-LCD-*` 11 行 H |
| `log` | 1 | **存在**：PASS | `TC-ROOT-LOG` |
| `mpls` | 19 | **存在**：18 PASS / 1 N（TE flow 只读） | `TC-MPLS-*`；B42 IT-MPLS-01 PASS |
| `openflow` | 5 | **包缺失（P）** | `TC-OPENFLOW-*` 5 行 P |
| `partitions` | 6 | **硬件缺失（H）**：无用户盘；NAND 写禁 | `TC-PARTITIONS-*` 6 行 H |
| `password` | 1 | **存在**：PASS（仅存在性/只读口径） | `TC-ROOT-PASSWORD` |
| `port` | 2 | 根 PASS；`remote-access` H（无板载串口外设） | `TC-ROOT-PORT` / `TC-PORT-REMOTE-ACCESS` |
| `ppp` | 5 | **存在**：4 PASS（aaa/l2tp-secret/profile/secret） | `TC-PPP-*` |
| `queue` | 9 | **存在**：7 PASS（interface/monitor/simple/tree/type + reset-counters） | `TC-QUEUE-*` |
| `quit` | 1 | **存在**：PASS | `TC-ROOT-QUIT`（B42） |
| `radius` | 6 | **环境受限（E）**：无 RADIUS 服务 | `TC-RADIUS-*` 6 行 E |
| `redo` | 1 | **存在**：PASS | `TC-ROOT-REDO` |
| `root` | 1 | `/terminal` 为命令组（N），非对象菜单 | `TC-ROOT-TERMINAL` N |
| `routing` | 83 | **存在**（78 行）：71 PASS / 3 E（BGP dump、RPKI×2）/ 3 N / 1 DIFF-V（bfd/authentication 不存在） | `TC-ROUTING-*` |
| `safe-mode` | 1 | **存在**：PASS | `TC-ROOT-SAFE-MODE` |
| `snmp` | 3 | **存在**：3 PASS | `TC-ROOT-SNMP`/`TC-SNMP-*` |
| `special-login` | 1 | **硬件缺失（H）**：无板载串口终端设备 | `TC-ROOT-SPECIAL-LOGIN` H |
| `system` | 119 | **存在**（110 行）：41 PASS / 19 H / 9 E / 7 DIFF-V / 25 X（flash/license 禁改）/ 6 N / 3 D（reboot/shutdown 未执行） | `TC-SYSTEM-*` |
| `task` | 4 | **存在**：3 PASS | `TC-ROOT-TASK`/`TC-TASK-*` |
| `tool` | 66 | **存在**（65 行）：45 PASS / 6 N / 5 E / 6 PARTIAL-by-design（device-mode）/ 3 H | `TC-TOOL-*` |
| `tr069-client` | 1 | **包缺失（P）** | `TC-ROOT-TR069-CLIENT` P |
| `undo` | 1 | **存在**：PASS | `TC-ROOT-UNDO` |
| `user` | 10 | **存在**：8 PASS（含 ssh-keys 2 项，B42） | `TC-USER-*` |
| `user-manager` | 26 | **包缺失（P）** | `TC-USER-MANAGER-*` 26 行 P |
| `zerotier` | 6 | **包缺失（P）** | `TC-ZEROTIER-*` 6 行 P |

**合计**：44 节 / 1,115 页。设备侧“核心 `.mem` 根菜单”为 80 项（含 `certificate cmr console disk environment file import interface ip lcd log mpls partitions port queue radius routing snmp special-login system task tool user` 等）；`ipv6/ppp/dhcp/hotspot/dot1x/ipsec/wifi` 等由 bndl 包在运行期注册。**手册是设备家族并集**：P/H/DIFF-V 三类合计 471 行（P 127 + H 249 + DIFF-V 95），均不是“我方可修缺口”，而是包/硬件/版本剖面差异。

### 1.3 关键深水区：交换机菜单（手册 `interface/ethernet/switch` 40 子页）

| 组 | 设备侧 | 证据 |
|---|---|---|
| 可见 7 组 | root / host / port / port-isolation / rule / vlan / reset-counters | B1 `TC-INTERFACE-ETHERNET-SWITCH-*` PASS 6 + DIFF 2 |
| 40 个 DIFF-V 子菜单 | Music/CRS 家族（acl/dscp/egress-vlan/mac-based-vlan/multicast-fdb/one2one/protocol-based/qos-group/shaper/trunk/unicast-fdb/port-leakage/reserved-fdb…）与 S1 未挂载扩展页（l3hw-settings/qos 全家） | `wp12e` §3 全表；ledger DIFF-V |
| `vlan add` / `rule add` | 官方 `net` 在 variant 39 直接短路/能力门拒绝：`failure: not supported for this switch` → **parity-error**，不是后端缺口 | `wp12e` §4.4；B1 DIFF |
| `rule/reset-counters(-all)` | 命令条目（非菜单），探针语法假阴性候选；需按正确语法复测 | `wp12e` §3.1、§5.2 |

> 结论：`/interface ethernet switch` 的**适用面 = 7 组可见菜单**；40 个 Music/CRS 菜单属于官方 MediaTek 剖面不挂载，验收中只做“bad command name 一致性”parity 记录（A-SW-13）。

---

## 2. 测试项总表

### 2.0 口径与判据说明

1. **粒度**：一个测试项 = 一个可独立判定、可独立写台账的验收 Gate（菜单/特性级）。同一菜单的属性在该项的“官方 CLI 过程”里一次覆盖；属性名以设备 `?` 帮助为准，若属性不存在，按“官方版本差异”记录而不是判 FAIL。
2. **状态词汇**：沿用台账既有词汇 `PASS / E / H / N / DIFF-V / PARTIAL-by-design / NOT-CLOSED / FAIL`；本计划新增 `PASS(R)` 表示“官方拒绝行为一致”的通过。
3. **证据键**：`E1` 能力矩阵（`doc/20261203_2159/SWITCH_OFFLOAD_CAPABILITY_MATRIX.md`，最终 `a58abb4e…`）；`E2` 台账 `results.jsonl`（`7bdb95de…`，1,242 行，latest-by-id 自算）；`E3` S-10 清点（`wp12s10_partial_inventory.md`，`067365e6…`）；`E4` S-10 改判册（`wp12s10_reclass_register.md`）；`E5` S-10 重跑计划（`wp12s10_rerun_campaign_plan.md`）；`E6` DHCP/IPv6 修复报告（`wp12s10_dhcp_ipv6_fix.md`）；`E7` Boot #35/#36 报告（`board19_wp12merge/wp12merge_board35_report.md`）；`E8` Boot #38 报告（`board21_wp12c38`）；`E9` Boot #39/#40/#41（`board22/23/24`）；`E10` Boot #42 报告（`board25_wp12c42/wp12c42_board42_report.md`）；`E11` Boot #43 报告（`board26_wp12c43`）；`E12` 交换机子菜单 REA（`wp12e_switch_submenus_rea.md`，`ae40ae71…`）；`E13` Class B 可达性（`wp12an_classb_userspace_reachability.md`）；`E14` 位图/可行性（`wp12aq`/`wp12as`）；`E15` B1 报告（`$C/B1_REPORT.md`）；`E16` B4 报告（`$C/B4_REPORT.md`）；`E17` B3C1/B3C2 报告；`E18` IT-BR-01/02 REA（`wp12s10_itbr01_rx_burst_rea.md`、`wp12s10_itbr02_vlan_addr_rea.md`）；`E19` 规则 `AGENT_RULES.md`；`E20` 手册 sitemap（7.26，1,115 页）。`$S = /home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod/realdevice_merge/staging/wp12`；`$C = /home/free/xg-040g-md/fwdfast_rea/work/cli_test_726`。
4. **拓扑列**：`PEER` = ether3↔OpenWrt（唯一数据面）；`MGMT` = lan4 管理链；`NONE` = 无需对端（纯 CLI/寄存器）；`LAN2/3` = 无电缆；`PON` = pon1 浮空。`OOB` = 管理风险项，执行前必须 peer→板 dbgsh 返回 `OOB_ARMED`。
5. **条件项**（标 `A(条件)`）：前置为 PRE-01 对端探针结果；探针不满足 → 自动降级为 Cat-B 并在台账记 `E`（原因“peer capability absent”），**不得强判**。

---

### 2.1 Cat-A：已实现、当前拓扑可验收（96 项）

#### A-PRE 前置（3 项）

| ID | 目标/手册节 | 官方 CLI 过程（精确命令） | 预期与通过判据 | 拓扑 | 时长 | 类别 |
|---|---|---|---|---|---|---|
| WP12S11-PRE-01 | 对端能力探针（`tool`/`interface` 数据面前置） | 经 peer 控制台 `/dev/ttyUSB2`（`lxc exec xgser -- …peer_run.pl`）执行 §3.1 探针脚本；输出逐项 yes/no | 产出 `peer_caps.json`：OpenWrt 版本、`iperf3/iperf`、`udhcpc/udhcpd/dnsmasq`、`pppd/pppoe`、IPv6、`tcpdump/nc`、`snmpd`、`ntpd`、`radvd/odhcpd`、`bird/quagga`、`strongSwan`、RADIUS、HTTP、ACME | PEER | 5 min | A |
| WP12S11-PRE-02 | OOB/基线（R-06） | 板 `ether3` 配 `<BOARD_ETH3_IP>/24`；peer `<PEER_IP>`；peer 经 `nc <BOARD_ETH3_IP> 2222` 返回 `OOB_ARMED`；串口 logger 起；`flock -n $C/.lock`；`/system resource print` 核 `write-sect 0/0`；`/export terse` 基线 | OOB_ARMED=true；串口 0 字节丢；锁唯一；write-sect 0/0；export 基线哈希入 `pre/` | MGMT+PEER+OOB | 7 min | A |
| WP12S11-PRE-03 | 镜像/模块身份 | `uname -a`（compat dbgsh）、`lsmod`、`sha256sum` 5 模块、`/system resource print`、`/interface ethernet switch print`、`dmesg | grep -c crash` | `#141`；en7581_fp `5b900d15…`、packet_hook `b6f4d15f…`（两处）、bonding `f684d450…`、switch `678f0e0d…`、ppp_generic `6f9851ac…`；18 模块 Live；switch1 MT7531AE；0 Oops/panic/BUG | MGMT | 5 min | A |

#### A-SYS 系统/用户/文件（14 项）

| ID | 目标/手册节 | 官方 CLI 过程（精确命令） | 预期与通过判据 | 拓扑 | 时长 | 类别 |
|---|---|---|---|---|---|---|
| WP12S11-SYS-01 | `system` resource/health/routerboard/license/identity/clock | `/system resource print`；`/system health print`；`/system routerboard print`；`/system license print`；`/system identity print`；`/system clock print` | 全部返回；型号 XG-040G-MD、版本 7.26beta7、license level 6；`write-sect-since-reboot=0`/`write-sect-total=0`；health 字段可读 | MGMT | 3 min | A |
| WP12S11-SYS-02 | `system/ntp` | `/system ntp client print`；`/system ntp client set enabled=yes servers=<PEER_IP>`；print 回读；若 peer ntpd 可用则 `/system ntp client monitor`（有界 5 s） | 配置回读一致；peer ntpd 可用时 `synced=yes`；不可用则配置级 PASS + 同步维度 `E` | PEER(条件) | 4 min | A(条件) |
| WP12S11-SYS-03 | `system` package/history/logging/note/watchdog/console | `/system package print`；`/system history print`；`/system logging print`；`/system note print`；`/system watchdog print`；`/system console print` | 仅 routeros 包；history 有 CLI 记录；logging 默认规则可读；watchdog/console 只读字段一致 | NONE | 3 min | A |
| WP12S11-SYS-04 | `system/scheduler`+`system/script` | `/system script add name=s11s owner=admin source=":put (/system identity get name)"`；`/system script run s11s`；`/system scheduler add name=s11sch interval=1d on-event=s11s`；print；remove 两者 | 脚本运行输出 identity；scheduler 条目出现/删除；`/export` 无残留（marker） | NONE | 4 min | A |
| WP12S11-SYS-05 | `log`+`system/logging` | `/log print`（tail 有界）；`/system logging add topics=info prefix=s11log`；`/log info "wp12s11"`；`/log print where prefix~"s11log"`；remove 规则 | log 规则出现/删除；info 行可检索；无残留 | NONE | 3 min | A |
| WP12S11-SYS-06 | `file`+`system/backup` | `/system backup save name=wp12s11`；`/file print`；`/file read [find name~"wp12s11"]`（有界）；`/file remove [find name~"wp12s11"]` | backup 文件生成并可见；删除后消失；不执行 load（Cat-B） | NONE | 3 min | A |
| WP12S11-SYS-07 | `export`+`import` | `/export terse`；经 dbgsh 写 `/ros/flash/rw/pckg/s11import.rsc`；`/import file-name=s11import.rsc`；`/export terse` diff | import 成功；export 与基线 0/0（或仅 marker）；文件删除 | NONE | 4 min | A |
| WP12S11-SYS-08 | `system/check-installation` | `/system check-installation`（≥120 s 有界，分页处理） | 返回原始输出；记录 `status/checked` 与 `damaged system package: bad image`（RAM initrd 语义）；无挂起（B42 PASS） | NONE | 3 min | A |
| WP12S11-SYS-09 | `system/dashboard`+`sup-output` | `/system dashboard settings print`；`/system dashboard show`（2 s 后 Ctrl-C）；`/system sup-output`（2 s 后 Ctrl-C） | 帧含 model/version/total-bw；sup-output 有进度输出；退出干净（B42 PASS） | NONE | 3 min | A |
| WP12S11-SYS-10 | `system/device-mode` | `/system device-mode print`（只读） | 打印当前模式；**不执行 update**（X 项） | NONE | 1 min | A |
| WP12S11-SYS-11 | `user` | `/user group print`；`/user active print`；`/user settings print`；`/user expire-password print`；`/user add name=s11u group=read password=<一次性>`；print；remove s11u | 条目出现/删除；active 显示会话；默认组字段一致 | MGMT | 3 min | A |
| WP12S11-SYS-12 | `ip/ssh`+`user/ssh-keys` | `/ip ssh import-host-key`（PKCS#8，确认 y）；`/ip ssh regenerate-host-key`（确认 y）；指纹前后对比 + 新登录；`/user ssh-keys import public-key-file=…`；`/user ssh-keys private import private-key-file=…`；print；remove | 指纹变化且登录成功；公/私钥条目出现在正确子菜单（private 在 `/user ssh-keys private`）；私钥正文不入证据（B42 PASS） | MGMT+dbgsh | 8 min | A |
| WP12S11-SYS-13 | `snmp` | `/snmp community print`；`/snmp community add name=s11ro addresses=0.0.0.0/0`；`/snmp send-trap print`；remove；若 peer `snmpd` 可用：`/tool snmp-get address=<PEER_IP> oid=1.3.6.1.2.1.1.1.0` | community 生命周期；snmp-get 返回 sysDescr（有条件）；不可用则配置级 PASS | PEER(条件) | 4 min | A(条件) |
| WP12S11-SYS-14 | `tool/fetch` | 若 peer HTTP 可用：`/tool fetch url="http://<PEER_IP>/s11.txt" dst-path=s11.txt`；`/file print`；remove | 文件下载成功、大小/内容一致；无 HTTP 则 `E`（转 Cat-B-29） | PEER(条件) | 3 min | A(条件) |

#### A-CERT 证书链（5 项）

| ID | 目标/手册节 | 官方 CLI 过程（精确命令） | 预期与通过判据 | 拓扑 | 时长 | 类别 |
|---|---|---|---|---|---|---|
| WP12S11-CERT-01 | `certificate`（本地 CA） | `/certificate add name=s11ca common-name=s11ca key-usage=key-cert-sign,crl-sign`；`/certificate sign s11ca`；`/certificate print detail where name=s11ca`；`/certificate settings print` | CA 出现且 flags 含 K/A；sign 成功；settings 可读（B42 证书链 PASS） | NONE | 4 min | A |
| WP12S11-CERT-02 | `certificate`（CSR/签发/导入导出） | `/certificate add name=s11tpl common-name=s11tpl`；`/certificate create-certificate-request template=s11tpl key-passphrase=<一次性> file-name=s11csr`（分页处理、超时 ≥60 s）；`/certificate sign-certificate-request file-name=s11csr name=s11signed`；`/certificate export-certificate s11signed file-name=s11crt`；`/certificate import file-name=s11crt passphrase=""`；print | CSR/证书文件生成；须签发出现在 print；export 生成 .crt；import 幂等（计数 0 可接受，对象已在）；模板负向 `Templates are not exportable!` 保留（B42 PASS） | NONE | 12 min | A |
| WP12S11-CERT-03 | `certificate/crl`+`issued-revoke` | `/certificate issued-revoke s11signed`；`/certificate crl print`；`/certificate crl flush`（确认 y）；print 重读 | revoked 时间出现；flush 返回且 CRL 状态一致（幂等）；B42 PASS | NONE | 4 min | A |
| WP12S11-CERT-04 | `certificate/scep-server` 链 | `/certificate scep-server add ca-cert=s11ca path=/scep/s11`；`/certificate scep-server ra add server-url=http://<BOARD_ETH3_IP>/scep/s11 template=s11tpl`；`/certificate add-scep name=s11cli scep-url=…`；轮询 `/certificate scep-server requests print`；`requests grant <客户端请求 index>`；`/certificate scep-renew s11cli` | pending→granted；客户端证书 `status=idle`；renew 接受；全部对象清理（B42 PASS；grant 必须选客户端请求而非 RA 事务——S-10 修正轮教训） | MGMT | 10 min | A |
| WP12S11-CERT-05 | `interface/dot1x`（client，软件链） | `/interface dot1x client add interface=lan2 eap-methods=eap-tls certificate=s11signed`；print；monitor（有界）；remove | add 被接受（eap-methods 以参数形式）；条目出现/删除；证书字段正确（B42 PASS；QEMU 同型） | LAN2 | 4 min | A |

> `enable-ssl-certificate`（ACME）→ Cat-B-21；`scep-server/ra/renew`（NOT-CLOSED）→ §4-1。

#### A-IF 接口/桥/绑定/隧道（15 项）

| ID | 目标/手册节 | 官方 CLI 过程（精确命令） | 预期与通过判据 | 拓扑 | 时长 | 类别 |
|---|---|---|---|---|---|---|
| WP12S11-IF-01 | `interface/ethernet` 只读 | `/interface ethernet print detail`；`/interface ethernet monitor [find name=ether3] once`；`... lan2/lan3/lan4 once`；`/interface ethernet blink [find name=lan2]`（有界）；`/interface ethernet reset-counters [find name=lan2]` | 5 口字段可读；ether3 link-ok；blink 返回；reset-counters 后计数 0；lan4 仅 monitor，不 blink | NONE | 4 min | A |
| WP12S11-IF-02 | `interface/ethernet` 端口使能（非管理口） | `/interface ethernet set [find name=lan2] disabled=yes`；`... disabled=no`；同样对 lan3；每步 `/interface ethernet print` 与 debugfs `matrix` 快照 | lan2/lan3 状态切换；PCR2/3 link/SA_DIS 位按官方语义变化；板卡存活；**lan4 不参与** | LAN2/3 | 4 min | A |
| WP12S11-IF-03 | `interface/ethernet/reset-mac-address` | `/interface ethernet print detail where name=lan2`（记原 MAC）；`/interface ethernet reset-mac-address [find name=lan2]`；print 对比；如变化则恢复原 MAC（RAM-only） | 命令执行；MAC 记录/恢复；lan4 不参与（B42 PASS） | LAN2 | 3 min | A |
| WP12S11-IF-04 | `interface/list`+`detect-internet` | `/interface list add name=s11list`；`/interface list member add list=s11list interface=lan2`；`/interface list print`；`/interface detect-internet print`；remove member/list | 列表/成员生命周期；detect-internet 只读字段一致 | NONE | 2 min | A |
| WP12S11-IF-05 | `interface/bridge`（生命周期/监视） | `/interface bridge add name=s11br protocol-mode=none`；`/interface bridge monitor s11br once`；`/interface bridge msti add bridge=s11br identifier=1`；`/interface bridge msti monitor [find bridge=s11br] once`；`/interface bridge port add bridge=s11br interface=ether3`；print；remove port/bridge | monitor 输出 state/mac/bridge-id/root-bridge/port-count；MSTI 字段；桥/端口清理（B42 PASS；桥只含 ether3，避免 GSW 无电缆口）；**ether3 入桥期间其 192.168.70.1 地址不可用，管理链 lan4 与串口保持；测试后删桥恢复地址** | PEER | 6 min | A |
| WP12S11-IF-06 | `interface/bridge/host`（C6） | `/interface bridge add name=s11fdb protocol-mode=none`；`/interface bridge port add bridge=s11fdb interface=lan2`；`/interface bridge host add mac-address=02:dd:57:38:c6:11 bridge=s11fdb interface=lan2`；debugfs `en7581_gsw/atu` 快照；`host remove [find mac-address=…]`；再快照 | add 后 ATU count +1 且条目 `VID 1 port_mask 0x04 static 1`；remove 后 count 回基线、条目消失；两轮一致（Boot #38 C6 34/34） | LAN2 | 6 min | A |
| WP12S11-IF-07 | `interface/bridge/mdb`（C4） | `/interface bridge add name=s11mdb protocol-mode=none igmp-snooping=yes`；`/interface bridge port add bridge=s11mdb interface=lan2`；`/interface bridge mdb add group=239.1.1.1 vid=1 interface=lan2`；`/interface bridge mdb print`；ATU 快照；remove mdb/port/bridge | mdb print 列出；ATU `port=2 static=1`；remove 后条目消失（Boot #35 G6 22/22） | LAN2 | 5 min | A |
| WP12S11-IF-08 | `interface/bridge`（VLAN filtering + 自愈） | `/interface bridge add name=s11v protocol-mode=none vlan-filtering=no`；`/interface bridge port add bridge=s11v interface=ether3`；`/ip address add address=192.168.181.1/24 interface=s11v`；`/interface bridge set [find name=s11v] vlan-filtering=yes`（**只下发一次，不做 E3 重下发**）；等待 ≥10 s；`/interface bridge print detail where name=s11v`；`/ip address print detail`；`/ip route print detail where dst-address~"192.168.181"`；peer `ping -c2 192.168.181.1` | 桥 RUNNING、测试地址无 `I`、connected `DAc`、peer ping 2/2；只下发一次 vlan-filtering 即自愈（IT-BR-02 V1/V2/V5 判据；Boot #42 PASS）；peer 侧需加 192.168.181.2/24；ether3 原 192.168.70.1 在入桥期间不可用（管理链 lan4 保持） | PEER | 6 min | A |
| WP12S11-IF-09 | `interface/bonding`（生命周期/监视） | `/interface bonding add name=s11bond slaves=lan2 mode=active-backup`；`/interface bonding monitor s11bond once`；`/interface bonding monitor-slaves s11bond`（有界 2 s + Ctrl-C）；print；remove s11bond | 单从口 bond 建立/删除；monitor 返回 mode/slaves；monitor-slaves 输出从口状态；从口恢复；**不 enslave lan4**（B42 PASS） | LAN2 | 6 min | A |
| WP12S11-IF-10 | `interface/vlan`（ether3） | `/interface vlan add name=s11vlan100 interface=ether3 vlan-id=100`；`/ip address add address=192.168.100.1/24 interface=s11vlan100`；peer 建 `eth4.100` + 192.168.100.2；双向 ping | 若 peer 支持 802.1Q 子接口：双向 ping 2/2；否则配置级 PASS + 数据面 `E`（转 B-02 同族） | PEER(条件) | 5 min | A(条件) |
| WP12S11-IF-11 | `interface/macvlan|vxlan|vpls|vrrp|wireguard`（配置级） | 各自 add→print→remove：`macvlan`（interface=ether3）、`vxlan`（vni=100）、`vpls`（vpls-id=1:1）、`vrrp`（interface=ether3 vrid=1 priority=100）、`wireguard`（listen-port=13241 + peer 公钥一次性） | 对象生命周期成立、无 crash、清理干净；WireGuard 不导出/不打印私钥（R-10） | NONE | 10 min | A |
| WP12S11-IF-12 | `interface/l2tp-*|pptp-*|sstp-*|ovpn-server` | 逐协议 add（connect-to=192.0.2.1、user/pass 一次性）→ print → monitor once（有界）→ remove；OVPN server add + monitor | monitor 返回 status/user 类字段；无活会话时不挂起（B42 PASS） | MGMT | 8 min | A |
| WP12S11-IF-13 | `interface/l2tp-ether`+`xfrm` | `l2tp-ether` add/print/remove；`/interface xfrm` add/print/remove（配置级） | 条目生命周期；无 crash；清理 | NONE | 3 min | A |
| WP12S11-IF-14 | `interface/monitor-traffic` | `/interface monitor-traffic [find name=ether3] once`（2 s 后 Ctrl-C） | 输出 rx/tx 速率帧；退出干净 | PEER | 2 min | A |
| WP12S11-IF-15 | `interface/dot1x/server`+guest-vlan | `/interface dot1x server print`；`/interface dot1x server set guest-vlan-id=…`（只读/配置级）；`/interface dot1x server state print`；`/interface dot1x server active print` | 条目/字段可读；guest-vlan-id 属性存在（B3C1 PASS；芯片锁不可达属 parity，见 A-SW-12） | NONE | 3 min | A |

#### A-SW 交换机表面（15 项；寄存器读仅限白名单地址）

| ID | 目标/手册节 | 官方 CLI 过程（精确命令） | 预期与通过判据 | 拓扑 | 时长 | 类别 |
|---|---|---|---|---|---|---|
| WP12S11-SW-01 | `interface/ethernet/switch`（只读基线） | `/interface ethernet switch print detail`；`... host print`；`... port print detail`；`... port-isolation print`；`... vlan print`；`... rule print`；`... reset-counters`（如交互则 n） | 7 组可见菜单全部秒级返回；`switch1 MediaTek-MT7531AE`；`unicast-fdb print` 0.15 s 空返回；B42 G2 36/36 同型 | NONE | 5 min | A |
| WP12S11-SW-02 | 端口矩阵（`set_switched/+0x50`） | `/interface bridge add name=s11mx protocol-mode=none`；`/interface bridge port add bridge=s11mx interface=lan2`；debugfs `en7581_gsw/matrix`（PCR2）；`/interface bridge port remove [find interface=lan2]`；再读 | 加入后 PCR2 matrix=0x44（`0x00440001`）、移除后回 0x40（`0x00400000`）；CPU 位保持；板卡存活（Boot #10 T1/T3、矩阵行 4） | LAN2 | 5 min | A |
| WP12S11-SW-03 | 端口使能/链路回调（`set_enabled/+0x60`） | `/interface ethernet set [find name=lan2] disabled=yes`；debugfs matrix/PCR 快照；`... disabled=no`；再快照 | down 时 PCR link 位清、SA_DIS 置位、matrix 0x40；up 后恢复 0x44；无 watchdog（Boot #10 T4 同型；注意 T4 的突发 wedge 在无电缆下不触发） | LAN2 | 5 min | A |
| WP12S11-SW-04 | STP（`set_stp/+0x90`） | `/interface bridge add name=s11stp protocol-mode=rstp`；`/interface bridge port add bridge=s11stp interface=lan2`；`/interface bridge port add bridge=s11stp interface=lan3`；等待 5 s；`/interface bridge port print detail`；`/interface bridge port monitor [find interface=lan2] once`；对 lan2 `/interface bridge port disable [find interface=lan2]` 后重复 monitor；恢复；删除 | 端口 state 字段随桥/端口状态变化（forwarding↔disabled/blocking）；无挂起；**寄存器读可选且不作为判据**：SSP 地址 0x2000+0x100*port 仅 port0 窗口（0x2000–0x20ff）有板级存在性证据，port2/3/4（0x2200/0x2300/0x2400）未逐地址证实，默认不读；如主 agent 书面确认安全后再单读记录 | LAN2/3 | 8 min | A |
| WP12S11-SW-05 | 老化（`set_aging/+0xa0`） | `/interface ethernet switch set [find name=switch1] aging-time=300`；`/interface ethernet switch print detail`；恢复默认/0；如属性名不存在，记录设备 `?` 输出并判 DIFF-V | CLI 接受并回读一致；恢复后一致；无 crash（矩阵行 7） | NONE | 3 min | A |
| WP12S11-SW-06 | 端口限速（`set_bandwidth/+0x48`） | `/interface ethernet switch port set [find name=lan2] egress-rate=1M`；等 1 s；debugfs probe 读 ERLCR 0x1240；`... egress-rate=0`；再读；`... ingress-rate=1M`；读 0x1240；清零 | egress-rate=1M → ERLCR=`0x00fa878f`（逐位一致）；清零回 0；ingress-rate **不动** ERLCR（Boot #35 G4 PROVEN） | NONE | 5 min | A |
| WP12S11-SW-07 | 端口镜像（`+0x158/+0x160`） | `/interface ethernet switch set [find name=switch1] mirror-source=lan2 mirror-target=lan3`；等 1 s；debugfs probe 读 CFC（EN/monitor）与 PCR2 RX_MIR；`mirror-source=none mirror-target=none`；再读 | CFC EN=1、monitor=3（lan3）、PCR2 RX_MIR=1；清除后全 0；**用 lan3 作 target 而非 lan4**（避免管理风险；短接线已移除，lan3 作 target 不会形成镜像环；Boot #35 G5 用 lan2→lan4 同型证明） | LAN2/3 | 5 min | A |
| WP12S11-SW-08 | MIB/RMON（`update_stats/+0x178`） | dbgsh `ethtool -S eth2`（lan2 的 compat 名）；记录 ≥41 具名计数器；`/ip address add 192.168.97.1/24 interface=lan2`；`/ip arp add 192.168.97.2 mac-address=02:00:00:00:97:02 interface=lan2`；`/ping 192.168.97.2 interface=lan2 count=30 size=1200 interval=20ms`；再 `ethtool -S eth2`；静默 10 s 后再读 | 计数器表含 rx/tx unicast、rx byte、rx control、rx length err、policy/custom drop；**tx unicast 增长**；静默期增量 0；rx 增长需真对端→B-05（Boot #35 G7；eth2 映射以 G1 的 `switch port print` 为准） | LAN2 | 8 min | A |
| WP12S11-SW-09 | MTU/巨型帧（`set_l2mtu/+0x150`） | `/interface ethernet set [find name=lan2] l2mtu=9000`；`/interface ethernet print detail where name=lan2`；`... mtu=9000`；恢复 1500；ether3 同样一次 | 记录接受/拒绝的精确输出；若 no-op/reject，与 7.23.8/官方基线对照后判 parity（台账 TC-INTERFACE-ETHERNET 注记：driver keeps 1500）；矩阵行 17 的寄存器级由后端/QEMU 证据支撑，CLI 不作为唯一判据 | NONE | 4 min | A |
| WP12S11-SW-10 | ATU 全表 dump（C5） | debugfs `en7581_gsw/atu` 连续 3 次读；记录墙钟；`seq` 递增；与 SW-02/IF-06 快照交叉 | 三次读 <1 s；`count=table>truncated=0`；行格式 `MAC VID port_mask aging static` 可解析；无 `ATU search failed`（Boot #38 C5 26/26） | NONE | 4 min | A |
| WP12S11-SW-11 | MDB 静态项 ATU 交叉（C4 独立判据） | 复用 IF-07 的 mdb；读 ATU 条目字段；删 mdb 后再读 | ATU `port=2 static=1 loc=…`；删除即消（Boot #35 G6） | LAN2 | 2 min | A |
| WP12S11-SW-12 | 拒绝-parity（位图门控） | `/interface ethernet switch port set [find name=lan2] storm-rate=1M` → 期望 `storm rate not supported`；`... default-vlan-id=100` → 期望接受（位 2）；`/interface ethernet switch vlan add vlan-id=100 ports=lan2` → `not supported for this switch`；`/interface ethernet switch rule add …` → `not supported for this switch`；`... rule reset-counters`（无 print，确认 n） | 逐条记录精确错误串；storm-rate 拒绝**与官方位图模型一致**（E13/E14）；default-vlan-id 成功证明同属性通道可用；vlan/rule 为 parity-error；若设备行为与模型不符 → 记 `NOT-CLOSED` 并回 REA | NONE | 6 min | A(R) |
| WP12S11-SW-13 | 40 个 DIFF-V 子菜单探针 | 对 `acl/dscp-qos-map/dscp-to-dscp/egress-vlan-*/ingress-*/mac-based-vlan/multicast-fdb/one2one/protocol-based/qos-group/shaper/trunk/unicast-fdb/port-leakage/reserved-fdb/l3hw-settings/qos…` 逐一 `<path> print`（约 40 条，有界） | 全部 `bad command name`/`syntax error`，与 E12/E15 清单一致；无 crash；记录为平台剖面 parity（不作为 FAIL） | NONE | 8 min | A(R) |
| WP12S11-SW-14 | 镜像 target=lan4（管理风险，最后执行） | OOB_ARMED 后：`/interface ethernet switch set [find name=switch1] mirror-source=lan2 mirror-target=lan4`；等 1 s；probe 读 CFC/PCR；`mirror-source=none mirror-target=none`；**期间不主动灌流量**；ping 管理链 5/5 | CFC EN=1/monitor=4、PCR2 RX_MIR=1；清除后全 0；管理链 ping 5/5、无丢会话（Boot #35 G5；lan4 无特殊保护，用户 2026-12-03 指令） | MGMT+OOB | 5 min | A(OOB) |
| WP12S11-SW-15 | C19 软件 LAG 生命周期（管理风险，最后执行） | OOB_ARMED 后：`/interface bonding add name=s11lag mode=active-backup slaves=lan3,lan4`（若 lan3 down 导致 add 拒绝，改用 `slaves=lan4` 或记 E，不得强判）；等 10 s；debugfs/内核观察 `LAG group 0 enabled: ports 3+4`；`/interface bonding print`；`remove s11lag`；观察释放日志；恢复后 ping 管理链 | mode-1 建组/释放；SSP FID1=3、PCR matrix=0x40、从口恢复；管理掉线约 32 s 后**自行恢复**（Boot #42 C19 teardown PASS；Boot #41 的 lan4 不转发已闭环）；若 120 s 未恢复 → 立即串口/断电，记 FAIL | MGMT+LAN3+OOB | 10 min | A(OOB) |

> 交换机寄存器读取白名单（仅这些地址可由 debugfs probe 单读）：`0x7ffc`、`0x4000`（port0 判读为 deadbeef 属正常）、`0x10e0`、`0x1240`、`0x1340`、`0x2000`（仅限 0x2000–0x20ff 已证窗口）。`0x2200/0x2300/0x2400`（port2/3/4 per-port 窗口）**未逐地址证实，默认不读**。**绝对禁止**触碰 `0x6000–0x6fff`（含 `0x6200`，两次挂板实证，Boot #35/#36；守卫为 0444）。探针写仅 `param=1` 且仅限已证安全地址。

#### A-IP / A-IP6（19 项）

| ID | 目标/手册节 | 官方 CLI 过程（精确命令） | 预期与通过判据 | 拓扑 | 时长 | 类别 |
|---|---|---|---|---|---|---|
| WP12S11-IP-01 | `ip/address|arp|neighbor` | `/ip address add address=192.168.70.1/24 interface=ether3`（若未配）；`/ip arp add address=192.168.70.99 mac-address=02:00:00:00:70:99 interface=ether3`；print；`/ip neighbor print`；remove 测试 ARP | 地址/ARP 生命周期；neighbor 可读；清理 | PEER | 3 min | A |
| WP12S11-IP-02 | `ip/route`（静态 FIB） | `/ping <PEER_IP> count=3`；`/ip route add dst-address=10.99.0.2/32 gateway=<PEER_IP>`；peer 加 `10.99.0.2/32` 到 lo；board `/ping 10.99.0.2 count=3`；`/ip route remove …`；再 ping | 初始 3/3；撤销后不可达；内核路由为真实单播（非 blackhole）；B42 IT-RT-01 PASS | PEER | 5 min | A |
| WP12S11-IP-03 | `ip/route/rule|table|nexthop` | `/routing table add name=s11t fib`；`/ip route rule add dst-address=10.99.0.0/24 table=s11t`；`/ip route add dst-address=10.99.0.0/24 gateway=<PEER_IP> table=s11t`；print；remove | 对象生命周期；rule/table 可见；清理 | PEER | 4 min | A |
| WP12S11-IP-04 | `ip/dns` | `/ip dns set servers=<PEER_IP> allow-remote-requests=yes`；print；peer `nslookup`/`dig` 查询板 DNS（若 peer 有客户端） | 配置回读；peer 查询得到应答（条件）；否则配置级 PASS + 查询维度 E | PEER(条件) | 4 min | A(条件) |
| WP12S11-IP-05 | `ip/firewall/filter`（input 数据面） | `/ip firewall filter add chain=input in-interface=ether3 action=accept protocol=icmp src-address=<PEER_IP> comment=s11`；peer `ping -c3 <BOARD_ETH3_IP>`；`/ip firewall filter print stats`；再加 `in-interface=ether3` 限定的 drop 规则复测；remove；**所有规则必须限定 in-interface=ether3，确保不影响 lan4 管理** | accept 时 ping 3/3、计数器增长；drop 时 0/3 且 drop 计数增长；清理（B1 17 项 firewall PASS 的同型扩展） | PEER | 6 min | A |
| WP12S11-IP-06 | `ip/firewall/nat|mangle|raw`（配置级） | nat：`/ip firewall nat add chain=srcnat action=masquerade out-interface=ether3 comment=s11`；mangle：mark-packet/mark-connection；raw：prerouting drop 规则；逐条 print；remove | 对象生命周期；无 crash；数据面 NAT 需第二网络 → B-08 | NONE | 5 min | A |
| WP12S11-IP-07 | `ip/dhcp-client` | peer 起 `udhcpd`/`dnsmasq`（192.168.70.0/24，pool .100-.150）；**测试前移除 ether3 的静态 192.168.70.1/24（RAM-only，记录原值）**；板 `/ip dhcp-client add interface=ether3 disabled=no`；等 ≥10 s；`/ip dhcp-client print detail`；`/ip address print detail`；`/log print where topics~"dhcp"`；remove client | `status=bound` 且 address ∈ pool；动态地址出现；日志 got IP；测试后移除 client 并恢复 192.168.70.1；E6 判据（Boot #42 IT-DHCP-01 为 server 侧；本项为 client 侧） | PEER(条件) | 6 min | A(条件) |
| WP12S11-IP-08 | `ip/dhcp-server` | 板 `/ip pool add name=s11pool ranges=192.168.71.100-192.168.71.150`；`/ip dhcp-server add name=s11dhcp interface=ether3 address-pool=s11pool disabled=no`；`/ip dhcp-server network add address=192.168.71.0/24 gateway=192.168.71.1 dns-server=192.168.71.1`；**测试期把 ether3 的 192.168.70.1/24 临时替换为 192.168.71.1/24**（单地址，避免 server-id 取首地址；E6 §2.6）；peer `udhcpc -i eth4`；板 `lease print detail` | peer 获 lease；lease `status=bound`；日志 assigned/got IP；测试后移除地址/服务并恢复 192.168.70.1；**该项期间 peer→板 192.168.70.1 dbgsh OOB 不可用（管理链 lan4 保持，串口保持）** | PEER(条件) | 8 min | A(条件) |
| WP12S11-IP-09 | `ip/dhcp-relay` | `/ip dhcp-relay add name=s11relay interface=lan2 dhcp-server=<PEER_IP> local-address=192.168.70.1`；print；remove | 配置级生命周期；端到端 relay 需第二网络 → B-07 | NONE | 3 min | A |
| WP12S11-IP-10 | `ip/service|settings|ssh` | `/ip service print`；`/ip settings print`；`/ip ssh print`；只读字段核对（不修改管理端口） | 字段可读；SSH 端口/认证设置与基线一致 | MGMT | 2 min | A |
| WP12S11-IP-11 | `ip/tftp|smb` | `/ip tftp print`；`/ip tftp settings print`；`/ip smb print`；`/ip smb shares print`；配置级 add/remove | 配置级生命周期；TFTP 端到端若 peer 有 tftp 客户端则做（条件） | PEER(条件) | 3 min | A |
| WP12S11-IP-12 | `ip/kid-control|packing` | kid-control profile/add/remove；`/ip packing print` + 配置；print | 生命周期；无 crash；清理 | NONE | 3 min | A |
| WP12S11-IP-13 | `ip/vrf`（复测） | `/ip vrf add name=s11vrf interfaces=ether3`；print；remove（执行前确认 ether3 无其它 VRF 绑定；执行后立即删除，避免影响路由） | 期望 add 成功（#140+ CONFIG_NET_VRF；B42 TC-ROUTING-BGP-VPN PASS 声称 VRF 对象可用）；若仍 `failed to create device` → 记 FAIL 并转 Cat-C-09（台账 B2 行与 B42 行矛盾，**必须现场判定**） | NONE | 3 min | A |
| WP12S11-IP6-01 | `ipv6/address`（DAc+ping6） | `/ipv6 address add address=fd00:91::1/64 interface=ether3 advertise=no`；等 ≥5 s（勿立即读）；`/ipv6 route print detail where dst-address~"fd00"`；`/ipv6 address print detail where address~"fd00"`；peer `ip -6 addr add fd00:91::2/64 dev eth4`；板 `/ping fd00:91::2 count=3`；peer `ping6 -c3 fd00:91::1` | `DAc fd00:91::/64 gateway=ether3`；地址 G/valid；双向 ping 3/3；**不再要求 proto kernel**（E6 修正判据；B42 PASS） | PEER | 6 min | A |
| WP12S11-IP6-02 | `ipv6/nd|neighbor` | `/ipv6 nd print`；`/ipv6 nd add interface=ether3 ra-interval=…`（如菜单支持）；`/ipv6 neighbor print`；remove | ND/邻居对象可读；配置级生命周期；清理 | PEER | 3 min | A |
| WP12S11-IP6-03 | `ipv6/firewall/filter`（input） | `/ipv6 firewall filter add chain=input in-interface=ether3 action=accept protocol=icmpv6 src-address=fd00:91::2 comment=s11`；peer ping6；print stats；`in-interface=ether3` 限定的 drop 复测；remove；**不得影响 lan4 管理** | accept 3/3 + 计数增长；drop 0/3 + 计数；清理（B1 14 项 IPv6 firewall PASS） | PEER | 5 min | A |
| WP12S11-IP6-04 | `ipv6/dhcp-client|server|relay` | client：`/ipv6 dhcp-client add interface=ether3`（peer 起 odhcpd/radvd 时）；server：pool/network/server 配置；relay 配置级；print/remove | 配置级生命周期；若 peer 有 DHCPv6 服务则 client 获地址（条件）；否则 E | PEER(条件) | 6 min | A(条件) |
| WP12S11-IP6-05 | `ipv6/route|pool|settings` | `/ipv6 route print`；`/ipv6 pool add name=s11p6 prefix=fd00:92::/64`；`/ipv6 settings print`；add/remove | 生命周期；字段一致；清理 | NONE | 3 min | A |
| WP12S11-IP6-06 | `ipv6/pool` 与 `address` 组合 | 用 pool 分配前缀到 ether3（如有 `from-pool` 属性）；print | 配置级成立；无 crash | NONE | 2 min | A |

#### A-RT / A-MPLS / A-PPP / A-Q / A-TOOL（23 项）

| ID | 目标/手册节 | 官方 CLI 过程（精确命令） | 预期与通过判据 | 拓扑 | 时长 | 类别 |
|---|---|---|---|---|---|---|
| WP12S11-RT-01 | `routing/bfd/configuration` | `/routing bfd configuration add interfaces=ether3 min-tx=100ms min-rx=100ms multiplier=3`；print；remove；print 空 | add 被接受（7.26beta7 **无 keyring 前置**）；字段回读；清理（B42 PASS；S-10 计划修正） | NONE | 3 min | A |
| WP12S11-RT-02 | `routing/bgp`（配置级/VPN） | `/routing bgp instance add name=s11bgp as=65001`；`/routing bgp template add name=s11tpl`；`/routing bgp connection add name=s11conn remote.address=<PEER_IP> …`；`/routing bgp vpn add …`（VRF 前置 A-IP-13）；print；remove | 对象被接受/打印；BGP 会话数据面需对端 daemon → B-13；B42 PASS（配置级） | PEER(条件) | 8 min | A(条件) |
| WP12S11-RT-03 | `routing/ospf|rip|isis`（配置级） | 各协议 instance/area/interface/template add→print→remove（interface=ether3；不启会话） | 对象生命周期；无 crash；清理（B3C1 PASS 同型） | NONE | 6 min | A |
| WP12S11-RT-04 | `routing/filter` | `/routing filter test-as-path-regexp regexp="^65001" as-path=65001,65002`；`^65009` 负向；`/routing filter add chain=s11 chain=… rule=…`；print；remove | 正/负样例匹配正确；规则生命周期（B42 PASS） | NONE | 4 min | A |
| WP12S11-RT-05 | `routing/stats` | `/routing stats process print`；取 index；`/routing stats process kill <index>`；重读 | kill 成功；进程重启/新 PID 可接受（B42 PASS） | NONE | 3 min | A |
| WP12S11-RT-06 | `routing/igmp-proxy|pimsm`（配置级） | `/routing igmp-proxy interface add interface=ether3`；`/routing pimsm …` add/print/remove | 配置级生命周期；清理 | NONE | 3 min | A |
| WP12S11-RT-07 | `routing/rpki`（配置级） | `/routing rpki print`；如支持 add（address=<PEER_IP>）；remove | 菜单存在；配置级；check/query 需 validator → B-20 | PEER(条件) | 3 min | A(条件) |
| WP12S11-MPLS-01 | `mpls/interface|ldp|forwarding-table|mangle` | `/mpls interface add interface=ether3`；`/mpls ldp add …`；`/mpls ldp local-mapping add …`；`/mpls forwarding-table print`；`/mpls mangle add …`；print；remove | 配置接受并清理；LDP 邻居空（无对端，E）；B42 IT-MPLS-01 PASS（配置级） | NONE | 6 min | A |
| WP12S11-MPLS-02 | `mpls/traffic-eng|settings` | `/mpls traffic-eng …` 配置级；`/mpls settings print`；remove | 配置级；TE flow 只读（N）；清理 | NONE | 3 min | A |
| WP12S11-PPP-01 | `ppp` | `/ppp profile add name=s11prof local-address=10.99.0.1 remote-address=10.99.0.100`；`/ppp secret add name=s11u password=<一次性> service=pppoe profile=s11prof`；`/ppp aaa print`；`/ppp l2tp-secret print`；remove | 对象生命周期；字段一致；清理（B3C1 PASS） | NONE | 4 min | A |
| WP12S11-PPP-02 | `interface/pppoe-server|client`（条件） | 若 peer 有 `pppd`/`pppoe`：板 `/interface pppoe-server server add service-name=s11 interface=ether3 …`；peer `pppd pty …` 或 `pppoe-client`；板 `/ppp active print`、client/server monitor；活会话下 `server remove`；peer 无 PPPoE → B-11 | 会话建立（/ppp active 含 service=pppoe + 10.99.0.100）；client/server monitor 0.2 s 级；server remove rc=0 且 <1 s；无 SIGSEGV（K1/Boot #43 判据） | PEER(条件) | 10 min | A(条件) |
| WP12S11-PPP-03 | `interface/l2tp-*|pptp-*|sstp-*` 配置+监视 | 逐协议 add（connect-to=192.0.2.1、user/pass 一次性）→ print → monitor once → remove | 条目/监视字段；无挂起（B42 PASS） | MGMT | 6 min | A |
| WP12S11-PPP-04 | `interface/ovpn-server`（配置级） | `/interface ovpn-server server add name=s11ovpn …`；`monitor [find] once`；remove | 配置对象 + monitor 字段（user 类）；无挂起（B42 PASS）；client 栈 → C-02 | NONE | 4 min | A |
| WP12S11-PPP-05 | `ppp/active`+统计（K1） | 活会话存在时 `/ppp active print detail`、`/interface pppoe-client print detail`、`/interface pppoe-server print detail`、`/interface print stats`；每次记录耗时 | 全部 <1 s 返回；无 SIGSEGV 环；server remove 后 active 空表（Boot #43 PASS；无会话则跳过并记 E） | PEER(条件) | 4 min | A(条件) |
| WP12S11-Q-01 | `queue/simple|tree|type` | `/queue type print`；`/queue simple add name=s11q target=ether3 max-limit=10M/10M`；print；`/queue tree add name=s11t parent=global max-limit=10M`；print；reset-counters；remove | 对象生命周期；reset-counters 计数清零；无 crash（IT-QOS-01 PASS；P-17 total-* 负结果保留） | NONE | 5 min | A |
| WP12S11-Q-02 | `queue/monitor|interface` | `/queue monitor [find name=s11q] once`（2 s）；`/queue interface print` | 输出速率帧；接口队列可读；退出干净 | NONE | 2 min | A |
| WP12S11-Q-03 | 队列整形数据面（条件） | 若 peer 有 iperf3：板 `/queue simple set s11q max-limit=5M/5M`；peer `iperf3 -c <BOARD_ETH3_IP> -t 10 -P 1`；板 `/queue simple print stats`；对照无队列 | 吞吐 ≤ 限额（±10%）；计数增长；无队列对照显著更高；否则 B-12 | PEER(条件) | 8 min | A(条件) |
| WP12S11-TOOL-01 | `tool/ping|traceroute` | `/ping <PEER_IP> count=5`；`/traceroute <PEER_IP>`（有界） | 5/5；traceroute 返回 1 跳或直接可达；无挂起 | PEER | 3 min | A |
| WP12S11-TOOL-02 | `tool/sniffer` | `/tool sniffer quick interface=ether3`（2 s Ctrl-C）；`/tool sniffer print`；`/tool sniffer file print` | 抓包帧数 >0（peer ping 期间）；无 crash（B1 9/9 PASS） | PEER | 3 min | A |
| WP12S11-TOOL-03 | `tool/torch|profile|traffic-monitor` | `/tool torch interface=ether3`（2 s Ctrl-C）；`/tool profile`（2 s）；`/tool traffic-monitor print` + 配置 | 输出帧；退出干净；无 crash | PEER | 4 min | A |
| WP12S11-TOOL-04 | `tool/romon|mac-server|mac-telnet` | `/tool romon print`；`/tool romon set enabled=yes`（若需）；`/tool mac-server print`；`/tool mac-server mac-winbox print`；配置级 add/remove | 配置级生命周期；清理 | NONE | 3 min | A |
| WP12S11-TOOL-05 | `tool/graphing|netwatch|wol|ip-scan|mac-scan` | 各自配置级 add/print/remove；`/tool ip-scan 192.168.70.0/24`（有界）；`/tool mac-scan interface=ether3`（有界） | 命令返回；条目生命周期；无 crash | PEER | 5 min | A |
| WP12S11-TOOL-06 | 设备模式拒绝-parity | `/tool flood-ping address=192.0.2.1 duration=1s`；`/tool ping-speed address=<PEER_IP> duration=1s`；`/tool traffic-generator inject …`/`quick`/`start`；`/tool traffic-generator inject-pcap …`（真实 pcap 经 dbgsh 投递） | 全部 `not allowed by device-mode`（或同义拒绝）；不启用 device-mode；记录精确串（B1/B3C2/B42 PARTIAL-by-design 6+1 行） | PEER+dbgsh | 6 min | A(R) |

#### A-TOOL 补充 / A-BR 补充（2 项）

| ID | 目标/手册节 | 官方 CLI 过程（精确命令） | 预期与通过判据 | 拓扑 | 时长 | 类别 |
|---|---|---|---|---|---|---|
| WP12S11-TOOL-07 | `tool/bandwidth-test`（server 模式） | 板 `/tool bandwidth-test server print`；若 peer 有 client 则 `bandwidth-test address=<PEER_IP> direction=both duration=5`；否则配置级 | server 配置可读；client 可达则吞吐帧；否则 E→B-26 | PEER(条件) | 4 min | A(条件) |
| WP12S11-BR-01 | `interface/bridge` igmp-snooping（软件路径） | `/interface bridge set [find name=s11mdb] igmp-snooping=yes`；`/interface bridge mdb print`；`/routing igmp-proxy print`（若开） | 软件 snooping 配置成立；mdb 表可读；芯片硬件 snooping 不涉及（C18 属 parity，E13） | NONE | 2 min | A |

> Cat-A 小计：**96 项**（含 14 项 `A(条件)`、5 项 `A(R)`/`A(OOB)`）。其中 **82 项无条件**；14 项条件项在 PRE-01 探针失败时降 Cat-B 并记 E。

---

### 2.2 Cat-B：已实现但当前拓扑/环境不可验收（32 项）

| ID | 项 | 目标/菜单 | 不可验收原因（证据） | 解除条件 | 类别 |
|---|---|---|---|---|---|
| WP12S11-B-01 | GSW 端口桥数据面（IT-BR-01 原始形态） | `interface/bridge`（lan2/lan3） | lan2/lan3 无电缆；Boot #42 IT-BR-01 记 H（E1 拓扑改线不可远程执行）；E10/E16/E18 | 恢复 lan2↔lan3 短接或把 peer 移到 lan2/lan3 | B |
| WP12S11-B-02 | GSW 标签 VLAN 数据面 + frame-types/ingress-filtering | `interface/bridge/vlan` | 需 GSW 口对端；Boot #10 T2 依赖短接；IT-BR-02 V1/V2/V5 用短接，现已移除 | 同上 | B |
| WP12S11-B-03 | LAG bond 数据面 | `interface/bonding`（lan3+lan4） | lan3 无电缆；仅 lan4 管理链，不能作数据面吞吐 | 接 lan2/lan3 对端 | B |
| WP12S11-B-04 | 镜像帧级验证（GSW 源有流量） | switch mirror | 源口无流量；寄存器级已 A-SW-07 覆盖，帧级需源/目标都对端 | 源口与目标口各接对端/tap | B |
| WP12S11-B-05 | MIB rx 增量/静默负向（有流量） | switch MIB | lan2 无对端，rx 不增长；tx 增量已在 A-SW-08 | 接 lan2/lan3 对端 | B |
| WP12S11-B-06 | 2.5G 速率/吞吐数字 | ether3 | peer 2.5G 能力/协商速率未确认（`b7_evidence/08_env_limited_cite.txt`） | 确认 peer 2.5G NIC + 直连 | B/D |
| WP12S11-B-07 | DHCP relay 端到端 | `ip/dhcp-relay` | 需第二网络/第二对端；当前仅 ether3 单链路 | 增加 lan2 客户端网络 | B |
| WP12S11-B-08 | NAT/forward 数据面 | `ip/firewall/nat` | 需两个网络（内/外）；单链路只能 input 过滤 | 增加第二网络 | B |
| WP12S11-B-09 | 板 DNS server 端到端（peer 查询） | `ip/dns` | 依赖 peer 有查询客户端（PRE-01） | peer 具备 dig/nslookup | B(条件) |
| WP12S11-B-10 | DHCPv6 数据面 | `ipv6/dhcp-*` | 依赖 peer odhcpd/radvd（PRE-01） | peer 具备 | B(条件) |
| WP12S11-B-11 | PPPoE 生命周期（peer 无 PPPoE 时） | `interface/pppoe-*` | 需 peer PPPoE client/server（PRE-01）；否则 LAN2/3 已断 | peer 具备 pppd/pppoe，或恢复短接 | B(条件) |
| WP12S11-B-12 | 队列整形数据面（peer 无 iperf 时） | `queue/simple` | 需 peer iperf3（PRE-01） | peer 具备 | B(条件) |
| WP12S11-B-13 | BGP/OSPF 邻居/会话数据面 | `routing/bgp|ospf` | 需 peer bird/quagga（PRE-01）；否则无对端 | peer 具备 | B(条件) |
| WP12S11-B-14 | MPLS LDP 邻居/标签转发 | `mpls/ldp` | 需 LDP 对端；实验室无 | 部署 LDP peer | B |
| WP12S11-B-15 | IPsec 数据面 | `ip/ipsec` | 无 IKE 对端（B4 IT-VPN-01 E 保留） | peer strongSwan 或第二设备 | B |
| WP12S11-B-16 | Hotspot 端到端 | `ip/hotspot` | 无客户端/门户测试环境（B2/B3 E） | 加客户端 + portal | B |
| WP12S11-B-17 | proxy/socks/upnp/nat-pmp/reverse-proxy | `ip/*` | 无客户端/外网服务（E 行） | 增加服务/客户端 | B |
| WP12S11-B-18 | IP cloud | `ip/cloud` | 无外网/cloud 服务（E 行） | 外网 | B |
| WP12S11-B-19 | RADIUS | `radius` | 无 RADIUS 服务（6 E 行） | 部署 RADIUS | B |
| WP12S11-B-20 | RPKI check/query、BGP dump | `routing/rpki|bgp/session` | 无 validator/BGP 会话（b2 改判 E） | 部署服务 | B |
| WP12S11-B-21 | ACME / enable-ssl-certificate | `certificate/acme-*` | 无 ACME 服务/外网（b2 E；QEMU ENV-BLOCKED） | 部署 ACME 测试 CA | B |
| WP12S11-B-22 | backup load 后恢复校验 | `system/backup/load` | RAM-only/TFTP 下备份文件不持久、restore+reboot 后不可见（B42 E） | 持久后端或接受“命令行为 PASS” | B |
| WP12S11-B-23 | SSH/SSH-EXEC/TELNET 客户端交互认证 | `system/ssh*|telnet` | 凭据自动化策略（B42 E；不写凭据） | 授权一次性凭据注入机制 | B |
| WP12S11-B-24 | traffic-generator inject-pcap | `tool/traffic-generator` | device-mode 拒绝（b1 设计性 PARTIAL；真实 pcap 仍拒） | 不解除（官方安全策略） | B |
| WP12S11-B-25 | CMR 子树 | `cmr` | 官方 7.26beta7 bundle 无 cmr 包（DIFF-V 32） | 安装 cmr 包（X 禁改 flash） | B |
| WP12S11-B-26 | speed-test/e-mail/dns-update/bandwidth-test 外服 | `tool/*` | 无外部服务（E 行） | 外部服务 | B |
| WP12S11-B-27 | reboot/shutdown | `system/reboot|shutdown` | RAM-only 下不可逆/会终止镜像（D 行） | 明确恢复流程后单列 | B |
| WP12S11-B-28 | package/license/device-mode update | `system/package|license|device-mode/update` | X：flash/身份动作禁止（项目红线） | 用户书面授权 + 持久后端 | B |
| WP12S11-B-29 | password 变更/凭据自动化 | `password|user` | 凭据不得入库；管理会话风险 | 一次性凭据机制 | B |
| WP12S11-B-30 | /tool fetch 到 ax3lab（192.168.50.112:18081） | `tool/fetch` | Boot #42 fixup 实测 TCP `Host is unreachable`（管理链/防火墙阻断）；peer HTTP 路径已由 A-SYS-14 覆盖 | 放通管理链 TCP 或使用 peer HTTP | B |
| WP12S11-B-31 | SNMP get/walk（peer 无 snmpd 时） | `tool/snmp-*` | 依赖 peer agent | peer 具备 | B(条件) |
| WP12S11-B-32 | 版本差异菜单（DIFF-V 非交换机族） | `file/sync|rsync-daemon`、`pwr-line`、`veth`、`system/ptp`、`system/check-disk`、`console/screen`、`routing/bfd/authentication`、`system/default-configuration/wps-sync-mode-script` | 7.26beta7 设备无此菜单（DIFF-V 26 行）；官方版本差异 | 升级到含该菜单的版本（超范围） | B |

> Cat-B 小计：**32 项**。其中 6 项为条件项（B-09/10/11/12/13/31，A 的降级出口），4 项为设计性/策略性不可执行（B-24/27/28/29），其余为环境/硬件对端缺失。

---

### 2.3 Cat-C：未实现/真实缺口（9 族 / 27 个 Gate）

| ID | 缺口 | 影响的 Gate（台账 latest） | 现状与证据 | 关闭路径 | 类别 |
|---|---|---|---|---|---|
| WP12S11-C-01 | `mesh.ko` 6.18.60 恢复 | `TC-INTERFACE-MESH`、`-MESH-PORT`、`-MESH-TRACEROUTE`（E） | 官方 NPK 仅随包 5.6.3 `mesh.ko`；我方无 6.18.60 移植；add 静默挂起（QEMU HANG）；Boot #42 判定 official-present → 真实模块缺口（E10 §3） | 按 S-7 五步移植 mesh（REA→源码→QEMU→板→入库） | C |
| WP12S11-C-02 | `ovpn.ko` 客户端 | `TC-INTERFACE-OVPN-CLIENT`、`-IMPORT-OVPN-CONFIGURATION`、`-MONITOR`（E） | `CONFIG_OVPN` 未开；官方仅 5.6.3 `ovpn.ko`；add 挂起；server 侧配置/监视已 PASS（B42） | 启用/移植 OVPN；先做模块决策 | C |
| WP12S11-C-03 | `macsec.ko` | `TC-INTERFACE-MACSEC-MONITOR`（E） | `CONFIG_MACSEC` 未开；官方仅 5.6.3 `macsec.ko`；add 挂起；Boot #42 official-present（E10 §3） | 开 CONFIG_MACSEC + 恢复 6.18 模块 + QEMU/板 | C |
| WP12S11-C-04 | 硬件 LAG/trunk offload | trunk 块（0x100–0x120） | 读恒 0、写后读回仍 0（Boot #38/#39/#40）；官方模式门外不编程；最终交付 = 软件 LAG（用户 2026-12-04 裁定）；E1 行 23 | 需 Airoha EN7581 GSW 文档 + 功能探针；当前不排期 | C |
| WP12S11-C-05 | 隧道接口内核模块 | `TC-INTERFACE-6TO4`、`EOIP`、`EOIPV6`、`GRE`、`GRE6`、`IPIP`、`IPIPV6`（DIFF 7） | `ipip/gre/sit/ip6_tunnel` 未编入 fp-p0 镜像；`add returns failed to add tunnel`（B1/B2 DIFF） | 内核配置增量 + 模块加载顺序 + QEMU/板 | C |
| WP12S11-C-06 | DHCP option 数据类型表 | `/ip/dhcp-client/option`、`/ip/dhcp-server/option`、`/ip/dhcp-server/option/sets`、`/ipv6/dhcp-client/option`、`/ipv6/dhcp-relay/option`、`/ipv6/dhcp-server/option`、`/ipv6/dhcp-server/option/sets`（FAIL 7；另 `/ip vrf` 见 C-09） | `option add` → `failure: Unknown data type!`；IP/IPv6 同族（E2 FAIL 行）；疑为 compat 数据表/包数据缺失 | REA 官方 dhcp option 类型注册路径 + 补数据表；QEMU/板 | C |
| WP12S11-C-07 | bridge port monitor / mst-override 板复位 | `TC-INTERFACE-BRIDGE-PORT-MONITOR`、`-MST-OVERRIDE`、`-MST-OVERRIDE-MONITOR`（FAIL-STAB 3） | B1 实测 `port monitor + port remove`/`mst-override on mstp+vlan-filtering` 触发板复位到 U-Boot（`evidence/.../transcript-crash.txt`）；bridge2 teardown 缺陷 | 先修 bridge2 teardown（S-1/后端），QEMU 复现 → 板；**修复前禁测** | C |
| WP12S11-C-08 | SCEP RA renew 行为未闭环 | `TC-CERTIFICATE-SCEP-SERVER-RA-RENEW`（NOT-CLOSED） | QEMU/B42：RA idle 后 `ra renew` 仍 `no such item (4)`；原因待 REA；B42 记 NOT-CLOSED | REA 官方 net 的 renew 选择器/事务路径；判 b1 或缺陷 | C |
| WP12S11-C-09 | `/ip vrf`（条件） | `TC-IP-VRF`（FAIL） | B2 行 `failed to create device`（无 CONFIG_NET_VRF）；但 B42 TC-ROUTING-BGP-VPN PASS 声称 VRF 对象可用；两行矛盾 | A-IP-13 现场复测：成功→移出 C；失败→补内核 VRF/兼容层 | C(条件) |

> Cat-C 小计：**9 族 / 27 个 Gate**（mesh 3 + ovpn 3 + macsec 1 + LAG 1 能力 + 隧道 7 + DHCP option 7 + bridge 复位 3 + RA renew 1 + VRF 1 条件）。其中 C-05/C-06/C-07 是**新增的、S-10 未覆盖的真实缺口**，必须在计划中显式保留。

---

### 2.4 Cat-D：硬件/环境阻断（14 类）

| ID | 项 | 依赖硬件/环境 | 当前证据 | 重接线/换环境后的升级路径 | 类别 |
|---|---|---|---|---|---|
| WP12S11-D-01 | PON/OLT 数据面 | OLT + 光纤 | pon1 浮空、no-link；IT-PON-01 H（B4 §2 #1） | 接 OLT → PON 数据面/OMCI 类项目升级 | D |
| WP12S11-D-02 | pon1 SFP 模块识别/光功率 | SFP + 光纤 | 无模块/无光 | 插 SFP + OLT | D |
| WP12S11-D-03 | 2.5G 速率数字 | 2.5G-capable peer | peer 档位/协商未确认（`08_env_limited_cite.txt`） | 确认 peer 2.5G NIC → B-06 升级 Cat-A | D |
| WP12S11-D-04 | GSW 端口数据面（lan2/lan3） | 电缆/对端 | 短接线已移除（2026-12-05） | **恢复 lan2↔lan3 短接** → B-01/B-02/B-05、PPPoE、DHCP-GSW、MIB-rx、镜像帧级、LAG 2 口数据面升级 Cat-A；**把 peer 移到 lan2 或 lan3** → GSW 对端数据面/标签 VLAN/速率升级 Cat-A | D |
| WP12S11-D-05 | CMR 硬件/服务 | CMR 控制器/被管设备 | 无 cmr 包、无 CMR 服务（DIFF-V 32） | 安装 cmr 包 + 控制器（X 禁改 flash，需持久后端） | D |
| WP12S11-D-06 | 无线/caps-man/wifi/wireless/w60g | 射频硬件 | 122 行 H（无 radio/NIC；B1 接口图） | 换无线板/外接 radio | D |
| WP12S11-D-07 | LTE 模组 | 蜂窝 modem | 22 行 H（无 modem） | 接 USB/PCIe modem | D |
| WP12S11-D-08 | disk/partitions/USB/NVMe | 用户存储 | 36 行 H（无盘；NAND 写禁） | 接 USB/NVMe（仍禁 NAND 写） | D |
| WP12S11-D-09 | LCD/触摸 | 面板 | 11 行 H | 接面板 | D |
| WP12S11-D-10 | 蓝牙/IoT 射频 | BT/LoRa/Modbus 硬件 | 21 行 H | 接对应模块 | D |
| WP12S11-D-11 | PoE | PoE 控制器 | 4 行 H | 换 PoE 板 | D |
| WP12S11-D-12 | GPS/UPS/环境传感器 | 对应外设 | 8 行 H | 接外设 | D |
| WP12S11-D-13 | 板载串口/console 外设 | 串口终端设备 | special-login 1 + port/remote-access 1 H（B4 §1.3：串口均在主机侧） | 接板载串口外设 | D |
| WP12S11-D-14 | LED/蜂鸣器 | LED/buzzer | 2 行 H | 换硬件 | D |

> Cat-D 小计：**14 类**。核心 5 类（D-01..D-05）即用户点名的 PON/2.5G/GSW 重接线/pon1 SFP/CMR；其余 9 类为 H 行硬件缺失的完整归档。

---

## 3. 板级执行批次设计（Cat-A）

### 3.1 对端能力探针（PRE-01，板波次第一条命令）

经 peer 控制台（`/dev/ttyUSB2`，`lxc exec xgser -- perl /home/free/real/wp11/peer_run.pl /dev/ttyUSB2 <wait> <cmd...>`）执行，输出 `$S/acceptance_726/peer_caps.json`：

```sh
# 身份/版本
uname -a; cat /etc/openwrt_release 2>/dev/null; cat /proc/cpuinfo | head -5
# 数据面工具
for c in iperf3 iperf udhcpc udhcpd dnsmasq pppd pppoe pppoe-client tcpdump nc \
         snmpd ntpd radvd odhcpd bird bgpd zebra strongswan ipsec l2tpd xl2tpd \
         pppd radiusd freeradius httpd uhttpd python3 curl wget; do
  command -v $c >/dev/null 2>&1 && echo "$c=yes" || echo "$c=no"
done
# IPv6
ip -6 addr show 2>/dev/null | head -20; ping6 -c1 -W1 ::1 >/dev/null 2>&1 && echo ipv6=yes || echo ipv6=no
# 2.5G/链路
ethtool eth4 2>/dev/null | grep -E "Speed|Duplex|Link detected"
# 内核/模块
lsmod 2>/dev/null | head -30
```

判定：任一 `=yes` 驱动对应条件项（A-SYS-02/13/14、A-IF-10、A-IP-04/07/08、A-IP6-04、A-RT-02/07、A-PPP-02/05、A-Q-03、A-TOOL-07）；全部 `=no` 或探针不可达 → 条件项记 `E` 并转 Cat-B。

### 3.2 批次总表

| 批次 | 内容（Cat-A ID） | 前置 | 预计时长 | 管理风险 | 主要判据 |
|---|---|---|---:|---|---|
| **B11-0** 前置 | PRE-01/02/03 | 板断电；锁；串口；relay 身份；peer 控制台 | 20 min | 无 | OOB_ARMED、write-sect 0/0、模块身份 |
| **B11-1** 系统/证书/用户/密钥 | SYS-01..14、CERT-01..05 | B11-0；dbgsh 文件投递 | 75 min | 低（SYS-11/12 用 MGMT） | Boot #42 同型 PASS；证书链/SCEP；0 crash |
| **B11-2** 接口/桥/绑定/隧道配置 | IF-01..15、BR-01 | B11-0；peer IPv6 | 75 min | 中（IF-02/03 非管理口；IF-05 桥含 ether3） | monitor 字段、桥/绑定生命周期、清理 0/0 |
| **B11-3** 交换机表面 A（无管理风险） | SW-01..13 | B11-0；debugfs 挂载；probe 工具 | 80 min | 低（仅 lan2/lan3） | ERLCR=0x00fa878f、ATU 加/删、MDB、MIB tx 增长、拒绝 parity |
| **B11-4** 交换机表面 B（管理风险，最后） | SW-14、SW-15 | OOB_ARMED；串口；恢复脚本 | 20 min | **高**（lan4 镜像/target/绑定） | CFC/PCR 读回；管理链 ping 恢复；120 s 未恢复即断电 |
| **B11-5** IP/IPv6/防火墙/DHCP | IP-01..13、IP6-01..06 | B11-0；peer 探针结果 | 75 min | 低（地址变更限于 ether3） | DHCP bound/lease；DAc+双向 ping6；firewall counters |
| **B11-6** 路由/MPLS/PPP/队列/工具 | RT-01..07、MPLS-01/02、PPP-01..05、Q-01..03、TOOL-01..07 | B11-0；peer 条件项 | 90 min | 低（PPP/队列在 ether3） | 配置级生命周期；条件数据面；K1 响应性 |
| **B11-7** 清理/收尾/台账 | 全部对象的 remove；`/export terse` diff；write-sect；串口扫描；断电 | 各批结束 | 20 min | 无 | 0 残留、0 Oops、write-sect 0/0、断电 ≥32 s |

**总计**：约 **7 h 35 min**（含前置/清理；不含重试余量）。按经验加 20% 余量 → **约 9 h**。若复用 Boot #42/#43 已 PASS 的 SYS/CERT/IF 监视器/PPP 配置级证据（仅跑交换机、IP/IPv6 数据面、条件项与增量），可压到 **约 4 h 55 min（含余量 5.5–6 h）/ 2 次启动**。

### 3.3 执行纪律（每批）

1. **单飞**：`flock -n $C/.lock`；同一时刻仅一个板级 agent。
2. **G0**：板断电不可达（ping 100% loss）→ relay `C0 01` 返回 `c1 …` → 断电 ≥32 s → TFTP FIT sha/大小复核 → 无并发 boot driver。
3. **G1**：`#141`、5 模块哈希、18 模块 Live、`write-sect 0/0`、`.mem 5a566ab8`、0 crash。
4. **串口**：全程 `$S/board27_wp12s11/logs/serial_*.log`；每批扫描 `oops|panic|BUG|Unknown symbol|ENOEXEC|OOM|soft lockup`。
5. **安全性**：寄存器 probe 仅白名单地址；`0x6000–0x6fff` 绝对禁止；`probe_write_enable` 默认 N，写仅 param=1 且事后复位；`block_music_win` 保持默认 Y。
6. **管理风险**：SW-14/SW-15 放在 B11-4 最后；执行前 OOB_ARMED 复核；执行中保持串口；120 s 未恢复 → 断电重启并记录 FAIL。
7. **清理**：每批对象 remove；`/export terse` 对基线 0/0（允许 Boot #35 已知的 `egress-rate=0bps` 单行残留，需 `unset`）；`write-sect 0/0`；断电 ≥32 s。
8. **负结果**：任何失败/超时/挂起按 R-10 原样记录，不强迫 PASS。

### 3.4 台账追加计划（append-only，batch=WP12S11）

- **不修改任何既有行**；每项执行后向 `$C/results.jsonl` 追加一行：
  - 复用既有 Gate 的重验项：`id` 用原 Gate ID（如 `TC-INTERFACE-BRIDGE-MONITOR`），`batch="WP12S11"`，`campaign=726`，`ops=<命令数>`，`status` 按判据，`note` 含“WP12S11 re-verify; evidence=$S/board27_wp12s11/...; criteria=...”。
  - 新项：`id="WP12S11-<FAMILY>-<NN>"`（如 `WP12S11-SW-06`），`path` 为对应菜单，`action` 为命令摘要，`applicability=Y`，`note` 含证据路径与判据。
  - 条件项未执行：`status="E"`，`note="peer capability absent: <probe item>; downgraded to Cat-B <ID>"`。
  - 拒绝-parity：`status="PASS"`，`note` 必须含**原始拒绝串**（如 `storm rate not supported`）。
  - 管理风险项：`note` 含 `OOB_ARMED=true`、掉线时长、恢复时间。
- 追加后自算：物理行数、唯一 ID、latest-by-id 状态分布；与追加前 sha256 做前缀比对（append-only 证明）；快照写入 `$S/board27_wp12s11/90_cleanup/ledger_append.json`。
- **本波不执行任何台账写入**（计划阶段）。

### 3.5 板时/资源估算

| 项 | 全量 | 增量（复用 B42/B43） |
|---|---:|---:|
| B11-0 前置 | 20 min | 20 min |
| B11-1 系统/证书/密钥 | 75 min | 15 min（仅复核证书/密钥指纹） |
| B11-2 接口/桥/绑定 | 75 min | 35 min（桥/绑定/IF-02/03） |
| B11-3 交换机 A | 80 min | 80 min |
| B11-4 交换机 B（风险） | 20 min | 20 min |
| B11-5 IP/IPv6 | 75 min | 60 min（DHCP/IPv6/firewall） |
| B11-6 路由/PPP/队列/工具 | 90 min | 45 min（条件项为主） |
| B11-7 清理 | 20 min | 20 min |
| **合计** | **7 h 35 min** | **4 h 55 min** |
| 启动次数 | 3–4 | 2 |

---

## 4. 未分类-待证（7 项）

| # | 项 | 已证事实 | 缺失事实/缺口 | 处置建议 |
|---:|---|---|---|---|
| 1 | SCEP `ra renew` 行为 | RA 达到 `status=idle`；QEMU/B42 下 `ra renew` 裸命令/位置参数均 `no such item (4)`（NOT-CLOSED） | 官方 `net` 的 renew 选择器/事务路径未 REA；无法判定 b1 还是缺陷 | 按 S-10 先 REA `net` 的 renew 处理函数，再决定改判/修复；**不得强判 PASS** |
| 2 | `/ip vrf` 状态矛盾 | B2 行 FAIL（`failed to create device`，无 CONFIG_NET_VRF）；B42 `TC-ROUTING-BGP-VPN` PASS 声称 VRF/BGP VPN 对象可用 | #140/#141 下 `/ip vrf add` 是否真的成功，台账两行未对齐 | A-IP-13 现场复测（3 min）；成功→补注 PASS；失败→Cat-C-09 |
| 3 | 矩阵行 5 STP 的“PROVEN”强度 | `set_stp` 已实现（源码+REA）；矩阵行 5 标 PROVEN | 未找到专门板级 STP Gate：board10 T5 RSTP **未执行**（T4 wedge 阻断）；Boot #35/#36 G 门未含 STP | A-SW-04 作为**首次板级 STP 验收**；通过前矩阵行 5 只能算“实现+未板验” |
| 4 | “mirror-on-ether3”口径 | 任务书 Cat-A 写 mirror-on-ether3 | ether3 是 2.5G EN8811H **CPU 口，不是 GSW 端口**；switch mirror 只能选 lan2/lan3/lan4 | 本计划改判为 SW-07（lan2→lan3，无管理风险）+ SW-14（target lan4，OOB）；请主 agent 确认此口径修正 |
| 5 | MTU/巨型帧 CLI 与矩阵行 17 的关系 | 矩阵行 17 标 PROVEN（后端 `set_l2mtu/+0x150`）；台账 `TC-INTERFACE-ETHERNET` 记录 `set l2mtu` no-op、MTU 变更被拒 | CLI 属性是否应触发 GMACCR 编程、官方 7.26beta7 的真实行为未单独 REA | A-SW-09 记录精确行为；若与 7.23.8 基线一致则记 parity；否则回 REA |
| 6 | 任务书 peer 地址（192.168.70.1）vs 记录（板 .1/peer .2） | 板级工具与报告一致记录 `BOARD_ETH3=192.168.70.1`、`PEER=192.168.70.2` | 2026-12-05 任务书写 peer `.1` | PRE-01/02 以 ping 实测判定；本节留档，不猜 |
| 7 | 8/9 个“用户态门控包”的验收口径 | C17 storm-rate：net 自拒（属性存在）；C18 IGMP/hip：软件路径（bridge2）；C20/C21/C22：菜单未挂载；C23 EEE：无菜单；C24 loop-protect：软件 raw L2；C25 802.1x：软件 dot1x（E13） | 任务书把它们并称“8 个包”；REA 证明它们并非同一种“拒绝” | 本计划拆分：C17→A-SW-12 拒绝 parity；C20/21/22→A-SW-13 菜单缺失 parity；C23→仅归档；C18/C24/C25→A-IF-08/A-IF-15/软件路径测试；请主 agent 确认此拆分 |

---

## 5. 证据索引、哈希与自校验

### 5.1 本计划引用的服务器证据（只读）

| 证据 | 路径 | 哈希/身份 |
|---|---|---|
| 能力矩阵 | `E:\project\ipq_router\XG-040G-MD\fwdfast\doc\20261203_2159\SWITCH_OFFLOAD_CAPABILITY_MATRIX.md` | 任务书给定 `a58abb4e…` |
| 台账（权威） | `$C/results.jsonl` | `7bdb95de95c126492119f8b9cb35dd80390769cd769457162454b9152475bffc` / 1,242 行 |
| S-10 清点 | `$S/partial_closure/wp12s10_partial_inventory.md` | `067365e644bd8f0506004f51e6b7ad6c1ac8bfb404964fc263fa87be14b34935` |
| S-10 改判册 | `$S/partial_closure/wp12s10_reclass_register.md` | 台账追加前 `48c10eff…` → 追加后 `72c51066…`（本计划复核时已被 Boot #42/#43 继续追加至 `7bdb95de…`） |
| S-10 重跑计划 | `$S/partial_closure/wp12s10_rerun_campaign_plan.md` | 输入台账 `72c51066…` |
| DHCP/IPv6 修复 | `$S/partial_closure/wp12s10_dhcp_ipv6_fix.md` | packet_hook `b6f4d15f…`；initrd `baa01e5f…`；Image #140 `14d27265…` |
| Boot #35/#36 | `$S/board19_wp12merge/wp12merge_board35_report.md` | FIT `f8e637a3…`；串口 `381cfb3c…` |
| Boot #38 | `$S/board21_wp12c38/wp12c38_board38_report.md` | C5/C6 PASS |
| Boot #42 | `$S/board25_wp12c42/wp12c42_board42_report.md` | FIT `96ea3aa1…`；61 行台账；IT-BR-01 H / IT-BR-02 PASS / C19 PASS |
| Boot #43 | `$S/board26_wp12c43/wp12c43_board43_report.md` | FIT `13b17800…`；K1 `6f9851ac…`；4 行 PASS |
| 交换机子菜单 REA | `$S/switch/wp12e_switch_submenus_rea.md` | `ae40ae711ed8deafef23c1f67363c90d8f37aca3619792d4592c63365ad55629` |
| Class B 可达性 | `$S/switch/wp12an_classb_userspace_reachability.md` | C17–C25 逐项 |
| 位图/可行性 | `$S/switch/wp12aq_capability_bitmap_decode.md`、`wp12as_s8_s9_feasibility.md` | 位集 `{2,6,0x0e}`；S-8/S-9 结论 |
| B1 报告 | `$C/B1_REPORT.md` | 接口图；switch 48 行（6 PASS/40 DIFF-V/2 DIFF） |
| B4 报告 | `$C/B4_REPORT.md` | IT-BR/RT/DHCP/IPv6/MPLS/PON |
| 手册 sitemap | `https://manual.mikrotik.com/sitemap.xml` | docs-version 7.26；1,115 个 CLI 页；44 节 |
| 研究状态快照 | `/home/free/xg-040g-md/fwdfast_rea/git/opros_fwdfast/docs/RESEARCH-STATE.md` | Boot #43 终态；能力矩阵 `a58abb4e…`；台账 `7bdb95de…`；开放项（与 §4 一致） |
| 板卡启动台账 | `$S/BOARD_BOOT_LEDGER.md` | `d5807fba…`（RESEARCH-STATE §7）；Boot #1–#43 |
| 规则 | `$S/AGENT_RULES.md` | R-01/R-06/R-10/S-10 |

### 5.2 本目录交付物

- `wp12s11_acceptance_plan.md`（本文件）
- `wp12s11_ledger_aggregate.txt`（本计划第 0/1 节数字的自算底稿：台账 sha、物理/唯一行数、状态分布、逐节行数、DIFF-V 分组、Boot #42/#43 追加行）
- `SHA256SUMS`（生成后 `sha256sum -c` 自校验）

### 5.3 自校验

```sh
cd $S/acceptance_726 && sha256sum -c SHA256SUMS
```

---

## 6. 分类判断说明（供主 agent 复核）

1. **A/B 边界**：判据是“当前拓扑下是否存在可观测的通过证据”，不是“功能是否实现”。因此 GSW 端口数据面（lan2/lan3 无电缆）一律 B/D，即使代码已 PROVEN；ether3 上的数据面（DHCP/IPv6/firewall/queue/PPP）为 A。
2. **条件项**：A 中 14 项依赖 PRE-01 对端探针；探针失败必须降 B 并记 E，不允许用 QEMU/历史证据冒充板级数据面。
3. **拒绝-parity**：C17 storm-rate、40 个 DIFF-V 菜单、device-mode 工具属于“官方拒绝行为一致”，本计划放在 Cat-A(R)（可执行、可判定），因为它们验证的是官方 parity，不是功能缺失。
4. **Cat-C 的新增缺口**：C-05（隧道模块）、C-06（DHCP option 数据表）、C-07（bridge 复位路径）是 S-10 之后从台账 FAIL/DIFF/FAIL-STAB 行中明确出来的，**不在** S-10 的 60 个 PARTIAL 内，必须保留为独立缺口。
5. **“8 个包”拆分**：见 §4-7；任务书的打包口径与 REA 的逐项结论不同，本计划按 REA 拆分并显式标注。
6. **PON 的 A/B/C/D 归属**：任务书 Cat-B 与 Cat-D 均点名 PON。本计划归 **Cat-D-01/D-02**（无 OLT/光纤是硬件阻断，且“永远 blocked here”），不在 B 中重复计数；其配置级 CLI 探针已由 B4 IT-PON-01 覆盖（H）。CMR 同理拆分：**B-25 = 无 cmr 包的子树**，**D-05 = 无 CMR 控制器硬件/服务**。

---

（完。本文件为计划/验收设计交付；未上板、未改台账、未 git、未写 flash。）
