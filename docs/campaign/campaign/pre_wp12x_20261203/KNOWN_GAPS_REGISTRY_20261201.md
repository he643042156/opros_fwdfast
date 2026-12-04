# CLI 战役已知缺口与重分类登记册（2026-12-01 收口）

- 文档 ID：`CLI-KG-20261201`
- 角色：CLI 战役收口——把 2026-12-01 各波（wp12d…wp12i）的关闭/重分类/新建偏差登记进战役已知缺口册
- 日期：2026-12-01（UTC）
- 平台：Nokia XG-040G-MD（Airoha EN7581 / AN7581），官方 RouterOS **7.26beta7** arm64 用户态；我方 6.18.60 realdev 内核（#136 → #140）
- 路径变量：
  - `$C=/home/free/xg-040g-md/fwdfast_rea/work/cli_test_726`
  - `$S=/home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod/realdevice_merge/staging/wp12`
  - `$K=/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev`
- 输入：CLI 战役 1,135 例（`$C/results.jsonl`）、FINAL 报告、B.7 登记册（`$S/wp12e_baseline_exemptions.md`，sha256 `b4fafcc4…3414`）、wp12d–wp12i 各波 REA 文档与板报
- 规则：R-01（REA-first / 官方二进制为准）、R-03/S-1（冻结冲突向官方对齐）、R-10（证据纪律）、PON R1/R4（官方用户态零改动）、PON R6（不谎报 offload）

> **效力边界**：登记“豁免/归档/重分类”表示**不把该差异判为我方移植缺陷**，并不表示功能已实现、不把 FAIL/DIFF 改写为 PASS、不豁免未来版本的同名差异。任何超出官方二进制行为的扩展，必须由用户单独授权，另立扩展项。本册不修改 `results.jsonl`、FINAL 报告或 `results.csv`；账面原值保留，重分类只在本册与收口文档中登记。

> **2026-12-02 追加指针**：wp12m 波次新增 **§14**（KG-11 server 角色 stats panic；对 KG-05/T2b/T2c/T2d/T1 的因果性注记；候选 1 P-42；操作纪律 P-44）。§0–§13 原值未改。详见 `$S/campaign/wp12m_delta_20261202.md`。

---

## 0. 结论速览

| 编号 | 条目 | 案例/记录数 | 战役原状态 | 本册登记 | 动作/状态 |
|---|---|---|---:|---|---|
| KG-01 | B.1 隧道创建 `0x89f1` | 7 | DIFF ×7 | **正式豁免**（继承 B.7-1） | 不实现 compat shim |
| KG-02 | DHCP-option ×7 | 7 | FAIL ×7 | **正式豁免**（继承 B.7-2） | 不实现 serializer；未来实现则重开 |
| KG-03 | `/ip vrf` ×1 | 1 | FAIL ×1 | **FAIL→PASS（带 parity nuance）** | #138 `CONFIG_NET_VRF=y`；物理口 PASS；`interfaces=lo` 为官方同源限制 |
| KG-04 | B.4 `/switch` 子菜单 ×40 + 2 DIFF | 40 + 2 | DIFF-V ×40；DIFF ×2 | **CLOSED**：38 平台不适用 + 2 复测关闭 + 2 parity-error | 默认不实现；超出官方奇偶的扩展需用户授权 |
| KG-05 | B.2 PPPoE | 会话/数据面 + 生命周期 | FAIL（战役） | **session/data-plane PASS + lifecycle documented-divergence** | `XG040G-PPP-LIFECYCLE-001`；T2a 已实施但非修复；T2b/c/d/T1 延后 |
| KG-06 | B.3 WireGuard | genl + 路由 + 打包 | OPEN（WP12d 时） | **CLOSED** | E4 genl shim + F1/F2 route + crypto 打包 |
| KG-07 | B.5/B.6 桥/GSW | 矩阵 + wedge + VTU | OPEN（WP12d 时） | **CLOSED** | en7581_fp F1–F5；S0–S8；H1/H2 归因 bridge2 |
| KG-08 | slhc P1 加载告警 | 1 类 | OPEN（WP12g/h） | **CLOSED（C2 结构性路线）** | 标准树副本 + modules.dep；plain-modprobe 噪声保留登记 |
| KG-09 | 环境受限 E/H 项 | 8 项 | E/H/PARTIAL | **诚实记录（继承 B.7-4）** | 不作为缺陷豁免，不得伪造 PASS |
| KG-10 | CLI 总账对账 | 1,135 例账面 | 两套数字并存 | **记录完整性登记** | 当前权威 421/97/3；报告快照 419/96/6；见 `RECONCILIATION_20261201.md` |

**关键改判（本会话）**：

1. **VRF**：B.7 时点的“FAIL 待 #138 修复”已完成；#138 打开 `CONFIG_NET_VRF=y` 后物理接口 VRF 创建/删除 PASS，`interfaces=lo` 的 CLI 静默接受是官方内核 loopback 拒绝的 parity nuance（不是回归）。
2. **B.4**：B.7 的 2 个 RETEST 已在 Boot #8 执行：`rule reset-counters` 被接受（原 DIFF-V 属探针语法假阴性）；`rule reset-counters-all` 官方返回 `bad command name`（官方奇偶，非缺陷）。
3. **B.2**：从“会话建立 FAIL”分解为 **session/data-plane PASS** 与 **lifecycle documented-divergence**；`XG040G-PPP-LIFECYCLE-001` 为新登记的已知偏差，T2a 已验证不是该偏差的修复。
4. **B.3/B.5/B.6/B.7/slhc**：全部按官方二进制对齐或诚实记录收口；无新增“我方移植缺陷”待办（除生命周期偏差与延后对齐项）。

---

## 1. 登记口径与判定原则（继承 B.7）

### 1.1 什么算“基线豁免/平台归档”

一个差异同时满足以下三条，才可登记为基线豁免或平台归档：

1. **官方同平台行为对照**：官方 7.26beta7（或任务指定的 7.23.8 基线记录）在同一用户态/内核组合下表现相同或等价；
2. **证据可溯源**：官方二进制 REA（函数/地址/字符串/符号）、官方 rootfs 模块清单，或战役基线记录，三者至少其一，且能给出路径与哈希；
3. **不掩盖我方缺陷**：豁免理由不能是“先让它过”；若差异根因在我方内核/兼容层，必须转为修复项。

### 1.2 证据层级

| 层级 | 证据类型 | 本册用法 |
|---|---|---|
| L1 | 官方内核/根文件系统二进制（字符串、符号、反汇编、REA 伪代码） | VRF、隧道、switch 家族、WG genl/route、PPP 状态机的决定性证据 |
| L2 | 官方 `net`/`libumsg`/`ppp`/`route` 用户态二进制与 console `.mem` | 用户态预期、消息构造、FSM 与退役链判定 |
| L3 | 战役 `results.jsonl` / `evidence/<case>/` / `plan726/inventory.csv` | 案例状态、基线状态、回归对照 |
| L4 | 战役报告与各波 REA/板报（B2/B4/FINAL/wp12d–wp12i） | 索引与交叉引用，不单独作为能力结论 |

### 1.3 全局“不声称”事项

- 不声称任何被豁免/归档功能已经可用；
- 不声称被豁免案例在官方真实硬件上有过 transcript（本语料库没有官方 7.26 硬件 CLI transcript；官方能力判据来自官方二进制与验收套件定义）；
- 不声称 `FAIL`/`DIFF`/`DIFF-V` 已被改写为 `PASS`；登记册只解释“为什么不计为我方回归”；
- 不声称未来版本（7.27+、其他架构、其他交换机家族）仍适用本册；
- 不授权修改官方 `/nova/bin`、`/nova/lib`、console `.mem`（PON R1）；
- 不授权在管理口 `lan4` 做破坏性测试，不授权写 flash/NAND（R-05/R-06）。

---

## 2. KG-01 — B.1 隧道创建 `0x89f1` ×7（正式豁免，继承 B.7-1）

### 2.1 案例

| # | Case ID | 路径 | 战役状态 | 板上 failure |
|---:|---|---|---|---|
| 1 | `TC-INTERFACE-GRE` | `/interface/gre` | DIFF | `adding tunnel failed` |
| 2 | `TC-INTERFACE-GRE6` | `/interface/gre6` | DIFF | `adding tunnel failed` |
| 3 | `TC-INTERFACE-IPIP` | `/interface/ipip` | DIFF | `adding tunnel failed` |
| 4 | `TC-INTERFACE-IPIPV6` | `/interface/ipipv6` | DIFF | `adding tunnel failed` |
| 5 | `TC-INTERFACE-6TO4` | `/interface/6to4` | DIFF | `adding tunnel failed` |
| 6 | `TC-INTERFACE-EOIP` | `/interface/eoip` | DIFF | `failed to add tunnel` |
| 7 | `TC-INTERFACE-EOIPV6` | `/interface/eoipv6` | DIFF | `failed to add tunnel` |

证据：`$C/results.jsonl`（7 条 `DIFF`）、`$C/evidence/TC-INTERFACE-*/transcript.txt`、`$S/wp12c_companion_gaps_rea.md` §2.1。

### 2.2 豁免理由（官方同平台同样失败）

1. 官方 `net` 的 tunnel add 走 `ifreqDataIoctl(..., 0x89f1)`，`ifr_name` 取用户新建接口名，payload 为 **88 B 私有结构**（name@+4、laddr/raddr@+0x18/+0x28），不是 Linux `struct ip_tunnel_parm`（52 B、name@0）。
2. 官方 7.26beta7 vmlinux 的 `dev_ifsioc`（`FUN_0062c2d0`）先 `__dev_get_by_name()`；设备不存在直接 `-ENODEV`，官方没有“按名字创建 tunnel”的私有工厂。
3. 7.26beta7 rootfs 共 **268** 个 `.ko`、7.25.2 rootfs 共 **260** 个 `.ko`，均无 `ip_gre/gre/ipip/sit/ip6_tunnel/ip6_gre` 驱动；官方 vmlinux 无 tunnel 类 `rtnl_link_ops`。
4. 我方 6.18.60 compat 链路完整；即使装入隧道模块，名字不匹配 + payload 不兼容 + `0x89f2/0x89f3` 语义相反仍然失败。

### 2.3 证据指针

| 证据 | 路径 / 标识 |
|---|---|
| 分察文档 | `$S/wp12c_companion_gaps_rea.md` §2（sha256 `9a4696e9…3bf7`） |
| 官方 vmlinux | `work/kernel726/Image726.elf`（sha256 `2c79f464…baa86`），`dev_ifsioc=FUN_0062c2d0` |
| 官方 rootfs | `/home/free/rosroot-726b7/lib/modules/5.6.3`（268 `.ko`）、`/home/free/rosroot-7252/lib/modules/5.6.3`（260 `.ko`） |
| 本册证据摘录 | `$S/b7_evidence/06_tunnel_baseline_cite.txt` |

### 2.4 不声称 / 决定

- 不声称 GRE/IPIP/SIT/EoIP 隧道可用；
- 不实现 `0x89f1` compat shim；若用户要求“超出官方奇偶”的隧道扩展，另立显式扩展项，不混入本豁免。

---

## 3. KG-02 — DHCP-option ×7（正式豁免，继承 B.7-2）

### 3.1 案例

| # | Case ID | 路径 | 战役状态 | 失败串 |
|---:|---|---|---|---|
| 1 | `TC-IP-DHCP-CLIENT-OPTION` | `/ip/dhcp-client/option` | FAIL | `failure: Unknown data type!` |
| 2 | `TC-IP-DHCP-SERVER-OPTION` | `/ip/dhcp-server/option` | FAIL | `failure: Unknown data type!` |
| 3 | `TC-IP-DHCP-SERVER-OPTION-SETS` | `/ip/dhcp-server/option/sets` | FAIL | 依赖 option add；`Unknown data type!` |
| 4 | `TC-IPV6-DHCP-CLIENT-OPTION` | `/ipv6/dhcp-client/option` | FAIL | `failure: Unknown data type!` |
| 5 | `TC-IPV6-DHCP-RELAY-OPTION` | `/ipv6/dhcp-relay/option` | FAIL | `failure: Unknown data type!` |
| 6 | `TC-IPV6-DHCP-SERVER-OPTION` | `/ipv6/dhcp-server/option` | FAIL | `failure: Unknown data type!` |
| 7 | `TC-IPV6-DHCP-SERVER-OPTION-SETS` | `/ipv6/dhcp-server/option/sets` | FAIL | 依赖 IPv6 option add；`Unknown data type!` |

### 3.2 豁免理由（7.23.8 基线已知，7.26 未变）

1. 战役计划 `$C/plan726/inventory.csv` 的 7 行均带 `old_status=FAIL`、`old_reason="7.23.8 Unknown data type; watch"`。
2. `$C/B2_REPORT.md` 的 “Baseline comparison vs 7.23.8” 明确：8 个 DHCP-option/VRF FAIL 在 7.23.8 → 7.26 保持不变；定性为 CLI/data-type 层问题，不是内核/fwdfast 回归。
3. `CLI_ACCEPTANCE_FINAL_REPORT.md` §7 将 7 个 DHCP-option 列为 known baseline FAILs；§9 要求“解决或正式豁免”。
4. `OPTION-SETS` 两例是 option add 的依赖链，不是独立缺陷。

### 3.3 证据指针

| 证据 | 路径 / 标识 |
|---|---|
| 战役结果 | `$C/results.jsonl`（sha256 `48c10eff…7c50`），7 行 `baseline_status=FAIL` |
| 基线计划 | `$C/plan726/inventory.csv`（sha256 `66b716fb…829b8`） |
| B2 报告 | `$C/B2_REPORT.md`（sha256 `85aeaed8…c94e3`）§Failure list + §Baseline comparison |
| 本册证据摘录 | `$S/b7_evidence/05_dhcp_baseline_records.txt` |

### 3.4 不声称 / 决定

- 不声称 7.26beta7 官方真实硬件也必然复现 `Unknown data type!`；豁免依据是 7.23.8 基线记录 + 7.26 未变的行为对照；
- 不声称该缺陷“不是缺陷”；它只是不计为我方移植回归；
- 不实现 option serializer；若未来实现 serializer，必须重开这 7 例并重新验收。

---

## 4. KG-03 — `/ip vrf` ×1（FAIL→PASS，带 parity nuance）

### 4.1 战役原状态与改判

- 战役案例：`TC-IP-VRF`，路径 `/ip/vrf`，action `A`，参数 `name*`、`interfaces*`；`results.jsonl` 原状态 **FAIL**（`failure: failed to create device`）。
- B.7 时点已撤销“基线豁免”，改判为 #138 官方对齐修复项；本会话 #138 已打开 `CONFIG_NET_VRF=y` 并完成板上重测。
- **本册登记：FAIL→PASS（带 parity nuance）**。原 1,135 例账面仍保留 `FAIL`（不重写 `results.jsonl`）；本册与收口文档记录 post-#138 重测结论。

### 4.2 官方能力证据（L1）

| 证据 | 观测 |
|---|---|
| 内核身份 | `Image726.elf`，ELF64 aarch64，`Linux version 5.6.3 … #2 SMP Thu Nov 19 12:30:17 EET 2026`；sha256 `2c79f464…baa86` |
| `vrf.c` 错误串 | `0x83f40a "Can not enslave an L3 master device to a VRF"`；`0x83f437 "Can not enslave loopback device to a VRF"`；`0x83f878 "VRF table id is missing"`；`0x83f890 "Invalid VRF table id"` |
| rtnl kind 字面量 | `0x8eb586 "vrf"` |
| 内建 modinfo | `0x925982 vrf.version=1.0`；`0x925992 vrf.alias=rtnl-link-vrf`；`0x9259ba vrf.file=drivers/net/vrf` |
| 活代码 xref | `0x574e00 adrp x1,0x8eb000` + `0x574e04 add x1,x1,#0x586` → `"vrf"`；`0x574e08 bl strlcpy` |
| 模块清单 | 7.26beta7 rootfs 268 `.ko`、7.25.2 rootfs 260 `.ko` 均无 `vrf.ko` → 内建（`=y`） |

### 4.3 #138 修复与板上重测

- #138 配置：`CONFIG_NET_VRF=y`（`$S/kernel/dotconfig_wp12f` / `wp12f_config.diff`）；Kconfig 依赖（`IP_MULTIPLE_TABLES`、`NET_L3_MASTER_DEV`、`IPV6_MULTIPLE_TABLES`、`NET_NS`）全部已满足。
- Boot #8（`#138`，`$S/board12_wp12f/40_vrf/`）：
  - **变体 1 `interfaces=lo`**：CLI 静默接受并创建 VRF（kernel `vrf1` table 100001），`lo` 未被 enslave；内核官方 `vrf_add_slave()` 拒绝 loopback，但 CLI 未呈现该错误 → **官方同源限制的 parity nuance**，不是回归。
  - **变体 2 `interfaces=lan2`**：**PASS**——kernel `vrf3` table 100003，`eth2 master vrf3` / `vrf_slave table 100003`；删除后 `eth2` 脱离、载波恢复；export diff 0/0。
- 证据：`$S/board12_wp12f/wp12_board12_wp12f_report.md` §2 G4；`$S/board12_wp12f/40_vrf/`；B.7 证据 `$S/b7_evidence/01..04`。

### 4.4 不声称

- 不声称 VRF 数据面/路由泄漏/多表转发已验收（本轮只验证 netdev 创建/可见/删除）；
- 不声称 `interfaces=lo` 的 enslave 会成功（官方内核明确拒绝）；
- 不声称官方真实硬件 transcript 存在。

---

## 5. KG-04 — B.4 `/switch` 子菜单 ×40 + 2 DIFF（CLOSED）

### 5.1 分察结论（wp12e 批次一）

来源：`$S/switch/wp12e_switch_submenus_rea.md`（sha256 `ae40ae71…5629`），证据 `$S/switch/rea_evidence/01..07`，案例 TSV `06_cli_switch_diffv_cases.tsv`。

| 问题 | 结论 |
|---|---|
| 40 个 `/switch` DIFF-V 中本平台真实缺口 | **0 个已证实** |
| 平台不适用（IA-MUSIC 21 + IA-PROV 17） | **38 个** |
| 需按正确语法复测（RETEST） | **2 个**：`rule/reset-counters`、`rule/reset-counters-all` |
| 伴随 2 个 DIFF（`switch/vlan add`、`switch/rule add`） | **官方有意不支持 / parity-error**，非我方缺口 |
| 厂商 `MediatekSwitchOps` 是否暴露 Music/CRS 菜单 | **否**；官方 `net` 将 `variant 0x27` 固定映射到 `MediatekSwitchOps` |

### 5.2 Boot #8 复测结果（2 个 RETEST 关闭）

| Case | 复测命令 | 结果 | 登记 |
|---|---|---|---|
| `TC-INTERFACE-ETHERNET-SWITCH-RULE-RESET-COUNTERS` | `/interface ethernet switch rule reset-counters` | **接受**（无 `failure:`） | 原 DIFF-V 为探针语法假阴性；关闭 |
| `TC-INTERFACE-ETHERNET-SWITCH-RULE-RESET-COUNTERS-ALL` | `/interface ethernet switch rule reset-counters-all` | 官方报错 `bad command name …`（两种错误文本留证） | 官方奇偶；关闭（不作为我方缺口） |

证据：`$S/board12_wp12f/wp12_board12_wp12f_report.md` §2 G6；`$S/board12_wp12f/60_b4/`；台账 Boot #8 备注。

### 5.3 40 例分类明细

前缀统一为 `TC-INTERFACE-ETHERNET-SWITCH-`；依据编号 E1–E7 沿用 `wp12e_switch_submenus_rea.md` §1.3。

| # | 后缀 | 判定 | 依据 |
|---:|---|---|---|
| 1 | `ACL` | IA-MUSIC | E1/E3/E6 |
| 2 | `DSCP-QOS-MAP` | IA-MUSIC | E1/E3/E6 |
| 3 | `DSCP-TO-DSCP` | IA-MUSIC | E1/E3/E6 |
| 4 | `EGRESS-VLAN-TAG` | IA-MUSIC | E1/E3/E6 |
| 5 | `EGRESS-VLAN-TRANSLATION` | IA-MUSIC | E1/E3/E6 |
| 6 | `INGRESS-PORT-POLICER` | IA-MUSIC | E1/E3/E6 |
| 7 | `INGRESS-VLAN-TRANSLATION` | IA-MUSIC | E1/E3/E6 |
| 8 | `L3HW-SETTINGS` | IA-PROV | E1/E6 |
| 9 | `MAC-BASED-VLAN` | IA-MUSIC | E1/E3/E6 |
| 10 | `MULTICAST-FDB` | IA-MUSIC | E1/E3/E6 |
| 11 | `ONE2ONE-VLAN-SWITCHING` | IA-MUSIC | E1/E3/E6 |
| 12 | `POLICER-QOS-MAP` | IA-MUSIC | E1/E3/E6 |
| 13 | `PORT-LEAKAGE` | IA-MUSIC | E1/E3/E6 |
| 14 | `PROTOCOL-BASED-VLAN` | IA-MUSIC | E1/E3/E6 |
| 15 | `QOS` | IA-PROV | E1/E6 |
| 16 | `QOS-GROUP` | IA-MUSIC | E1/E3/E6 |
| 17 | `RESERVED-FDB` | IA-MUSIC | E1/E3/E6 |
| 18 | `SHAPER` | IA-MUSIC | E1/E3/E6 |
| 19 | `STATS` | IA-MUSIC（ext 页） | E1/E6 |
| 20 | `TRUNK` | IA-MUSIC | E1/E3/E6 |
| 21 | `UNICAST-FDB` | IA-MUSIC | E1/E3/E6 |
| 22 | `ACL-POLICER` | IA-MUSIC | E1/E3/E6 |
| 23 | `L3HW-SETTINGS-ADVANCED` | IA-PROV | E1/E6 |
| 24 | `L3HW-SETTINGS-MONITOR` | IA-PROV | E1/E6 |
| 25 | `QOS-MAP` | IA-PROV | E1/E6 |
| 26 | `QOS-MONITOR` | IA-PROV | E1/E6 |
| 27 | `QOS-PORT` | IA-PROV | E1/E6 |
| 28 | `QOS-PRIORITY-FLOW-CONTROL` | IA-PROV | E1/E6 |
| 29 | `QOS-PROFILE` | IA-PROV | E1/E6 |
| 30 | `QOS-RESET-COUNTERS` | IA-PROV | E1/E6 |
| 31 | `QOS-SETTINGS` | IA-PROV | E1/E6 |
| 32 | `QOS-TX-MANAGER` | IA-PROV | E1/E6 |
| 33 | `RULE-RESET-COUNTERS` | **RETEST→CLOSED（接受）** | E1/E4/E6 + Boot #8 |
| 34 | `UNICAST-FDB-FLUSH` | IA-MUSIC + 探针备注 | E1/E6 |
| 35 | `L3HW-SETTINGS-ADVANCED-MONITOR` | IA-PROV | E1/E6 |
| 36 | `QOS-MAP-IP` | IA-PROV | E1/E6 |
| 37 | `QOS-MAP-VLAN` | IA-PROV | E1/E6 |
| 38 | `QOS-PORT-RESET-COUNTERS` | IA-PROV | E1/E6 |
| 39 | `QOS-TX-MANAGER-QUEUE` | IA-PROV | E1/E6 |
| 40 | `RULE-RESET-COUNTERS-ALL` | **RETEST→CLOSED（官方 bad command）** | E1/E4/E6 + Boot #8 |

计数核对：IA-MUSIC 21 + IA-PROV 17 = 38；RETEST 2（均已关闭）；合计 40。另有 2 个 DIFF（`...-VLAN`、`...-RULE`）为 parity-error。

### 5.4 不声称 / 决定

- 不声称 `switch.ko` 已实现 Music/CRS 扩展页；
- 不声称 VLAN/ACL `add` 可用；
- 默认采用 **D0：按官方奇偶归档，不实现 40 项**；如用户授权 **D1（超出官方奇偶的桥 VLAN 硬件卸载扩展）**，另立扩展项，且不会让 40 个 CLI 菜单出现。

---

## 6. KG-05 — B.2 PPPoE（session/data-plane PASS + lifecycle documented-divergence）

### 6.1 判定分解

| 子项 | 判定 | 关键证据 |
|---|---|---|
| 会话建立与数据面（核心） | **PASS** | T0 scan 发现 `XG-LAB-AC`；LCP 双向 ConfReq/ConfAck；PAP AuthAck；IPCP 实际动态地址（10.70.0.100/.103 等，非硬编码）；双向 5/5、0% loss；字节计数；错误口令负向对照不产生第二会话/地址 |
| ppoefp RX 修复 | **PASS** | 官方分类：仅 IPv4/IPv6/MPLS(+MP) 会话帧走 fast path，控制帧透传；修复后控制帧 `ppp_input`/`pppoe_rcv` 直通、数据帧快路径消费 5/5 |
| 快速路径（官方自动加载路径） | **PASS** | Boot #20：`fp_dump` 含 `16 ppoefp_rx [pppoefp]`；ping 窗口 consumes 5/5、`ppp_input`=0；**not** affected by T2a |
| 生命周期（失败建立 + 已建立 client 移除） | **documented-divergence `XG040G-PPP-LIFECYCLE-001`** | 两阶段均复现 provider R-spin、unit fd 不退役、无 `ppp_release`、pppN 残留、`/export` 超时 |
| T2a 懒注册 | **已实施并实测生效，但不是生命周期修复** | 首个 SNPMODE → `register_netdev` Δ=4.0 µs；release reg_state 守卫；Boot #19/#20 两阶段仍楔死 |
| T2b/T2c/T2d/T1 | **延后（官方对齐项）** | 见 §6.5；均不改变 daemon FSM 可见输入 |

### 6.2 `XG040G-PPP-LIFECYCLE-001` 登记（新）

```text
ID: XG040G-PPP-LIFECYCLE-001
Scope: RouterOS 7.26beta7 /nova/bin/ppp (sha256 5f88a4c8…) + 6.18.60 #139/#140，
       仅官方语义内核改动。
Symptom: 建立失败（PAP Nak）与已建立 client 移除后，daemon R 态忙轮询；unit fd 未 close
         （无 ppp_release）；pppN netdev 残留；provider CLI 楔死。
Proven: destroy 为 state 6..8 TermReq（47 B "administrator request"）；session socket 已释放；
        无 ppp_release；daemon 内核输入只写/不回读；EOF/poll 与厂商一致；P0-1 已对齐；
        T1 在无 ppp_release 时不可能生效；T2a Δ=4.0 µs 实测仍不改变退役链。
Open: stop→serialize 链未完成的 daemon 内部原因（需 fd 级 kprobe/诊断配置）。
Constraint: 内核侧强制退役 = 伪造 daemon 内部事件/非官方 DELLINK（R-01/R-03、PON R1/R4 禁止）；
        改 daemon = PON R1/R4 禁止。
Re-eval: daemon 事件循环回调顺序的新 REA；任何改变 close(AF_PPPOX) 与 FSM stop
         先后关系的官方内核行为。
```

### 6.3 两阶段板级证据

| 阶段 | 实例/证据 | 关键观测 |
|---|---|---|
| Phase 1（T3 错误口令，好会话保留） | Boot #19；`$S/board15_wp12i/30_pppoe/`（Phase 1 `9bcb59bf…`） | peer `PAP authentication failed`/AuthNak；provider pid 32197 R 态，Δstime +1530/3 s；`pppoe_release`/`ppp_unregister_channel`/`ppp_disconnect_channel`=1/1/1；`close_fd`=0、`ppp_release`=0、`unregister_netdevice_queue`=0；fds 7/11+12/14 `/ros/dev/ppp` 未退役；残留 ppp0+ppp1；same print 5.64 s、active/fresh print/export 14.17/14.17/18.31 s 超时 |
| Phase 2（已建立 client 移除） | Boot #20；`$S/board15_wp12i/30_pppoe/`（Phase 2 `32322925…`） | provider pid 1277 R 态，Δstime +578/3 s；`pppoe_release`/unregister/disconnect=1/1/1；`close_fd`=0、`ppp_release`=0、`unregister_netdevice_queue`=0；单元 fd 8/11 保留；残留 ppp0；`/proc/net/pppoe` 空；same/fresh print 0.16 s，但 active 14.17 s、`/export terse` 18.18 s 超时（`/ppp/profile`） |
| 归因 REA | `$S/ppp/wp12i_lifecycle_rea.md`（sha256 `c955bd0f…bc9f`） | 官方退役链纯用户态；SNPMODE/GFLAGS 返回值被丢弃、无 GNPMODE 回读；EOF/poll 一致；CHANGEMTU 已对齐；懒注册时序 <1 ms 未被证明能改变 teardown；唯一能强制退役的内核行为必须伪造事件 → 禁止 |

### 6.4 修复边界（REA 结论）

- 在“只允许官方语义”的约束下，6.18.60 内核**无法**使官方守护进程完成其 fd 退役；内核提供的所有可实现官方输入均已排除为成因。
- 因此本项按 **parity boundary / known divergence** 记录，而不是伪修复；T2a 仍保留为官方对齐项（S-1 证据：`FUN_00103650`/`FUN_00101b24`/`FUN_001017b0`）。
- 任何“让 0x31 返回 0”的廉价替代已被 REA 证明无效（返回值丢弃、无回读）；任何强制 DELLINK/stop 均违反 R-01/R-03 与 PON R1/R4。

### 6.5 延后对齐项（T2b/T2c/T2d/T1）

| 项 | 内容 | 官方证据 | FSM 可见性 | 状态 |
|---|---|---|---|---|
| T2b | NP_BRIDGE=6 / NUM_NP=7 / 0x31 映射 / ETH_P_802_3；改变 `struct ppp` 布局 → 全量重建 ppp 相关模块（含 ppoefp） | 厂商 `FUN_001004cc`；GPL hunk | 返回丢弃、无 GNPMODE 回读 → **不可见** | 延后 |
| T2c | SC_CHANGE_MSS / SC_MASK `0x0fe00fff`；`ppp-ioctl.h` + `change_mss` | 厂商 `FUN_00102230`；SC_MASK 0x0f600fff 差异 | 只写不读 → **不可见** | 延后 |
| T2d | npmode 初值 `NPMODE_DROP`（6.18 为 PASS） | GPL 5.6.3 | 仅数据面初值 | 延后 |
| T1 | `ppp_release` 延迟注销（`dev_close` + `queue_delayed_work` 100 + `unregister_netdevice_queue`） | 厂商 `FUN_00101b24` | 需 `ppp_release` 先发生；本窗口不可及 | 延后 |

### 6.6 不声称 / 操作面 finding

- 不声称 B.2 生命周期已修复；不声称 T2b/T2c/T2d/T1 已完成；不声称官方守护进程可修改。
- **操作面 finding（已登记）**：早期 `insmod` 预载 ppp 四件（slhc→ppp_generic→pppox→pppoe）会抑制 `ppoefp` fast-path handler 注册；官方守护进程自动加载路径正常（Boot #20 5/5 消费）。需要观察快路径时**不要预载** ppp 核心模块。
- 实验室固定要求：peer 必须以 **kernel-mode `-k`** 运行（userland relay `/usr/sbin/pppoe` 缺失）；PID/options 哈希见 `$S/board15_wp12i/00_preflight/`。

---

## 7. KG-06 — B.3 WireGuard（CLOSED）

### 7.1 三项组成

| 子项 | 结论 | 证据 |
|---|---|---|
| 模块打包（crypto 依赖） | **PASS**：`libchacha20poly1305.ko` + `libcurve25519.ko` 永久打入 initrd；5 模块 auto-Live，无人工 RAM 注入；`WireGuard 1.0.0 loaded` | Boot #5 G4 `$S/board9_wp12d/18_wg/`；wp12d build notes |
| genl ABI（E4） | **PASS**：device attr9 VRF 字符串 + peer FLAGS bit3 放行；CLI listen-port 13231 已应用；CLI 公钥与板载 key 一致；peer 到达内核；**Q1 peer0.flags=0x2** | Boot #6 G6 `$S/board11_wp12e/60_wg/`、`60b_wg_closure/`；`$S/wg/wp12d_wg_genl_rea.md`（`8b524c9b…`）；`$K/E4-wireguard-ros-genl.patch`（`5bf20ddc…`） |
| 路由安装（F1/F2） | **PASS/CLOSED**：F1 接受 `RTNH_F_NO_OFFLOAD(0x40)` 并清位存储；F2 接受 `NHA_SOME_DST` attr-12（NLA_NESTED 无 `NLA_F_NESTED`）；设备型 nexthop ret=0、真实 `dev wg11` 路由、ROS ping STATUS 0、容器 3/3 | Boot #10 G2 `$S/board13_wp12g/20_wg/`；`$S/wg/wp12e_wg_route_rea.md`（`b8e68d55…`）；`$K/wp12f_f1_nexthop_vendor_flag.patch`（`45976628…`）、`wp12g_f2_nexthop_attr12.patch`（`fdc22dff…`） |

### 7.2 关键 REA 结论

- 厂商 5.6.3 `wireguard.ko` genl family `"wireguard"` version 1、maxattr 9；device attr 1–8 与上游逐项相同，另有私有 attr9 VRF；peer FLAGS bit3 超出上游 `__WGPEER_F_ALL=0x7`。
- `net` 无条件发送 device attr9；6.18 严格 netlink 校验对 type>maxtype 返回 `-EINVAL`，整条设备 SET 被丢弃；peer bit3 同样被 `nla_parse_nested()` STRICT 拒绝。
- 官方 `route` 的 FIB publisher（`FUN_0004be24`）对设备型 nexthop 置 `RTNH_F_NO_OFFLOAD(0x40)`；6.18 只接受 `RTNH_F_ONLINK`，nexthop 被 `-EINVAL`；组发布器在成员为空时回退保留 blackhole，产生观测到的 `blackhole … dev lo`。
- 修复均为内核侧单点、可回退 patch，未改官方 `net`/`route`。

### 7.3 不声称

- 不声称 WG 在所有拓扑/所有路由形态下闭环；本轮只验证 lab 拓扑（容器对端 + wgN 前缀 + ROS ping）；
- 不声称官方真实硬件 transcript 存在；
- 不声称厂商 WG 私有 attr9 的 VRF 语义已实现完整数据面绑定（本轮只验证空 VRF 字符串到达/应用路径）。

---

## 8. KG-07 — B.5/B.6 桥/GSW（CLOSED）

### 8.1 修复集（en7581_fp）

| 编号 | 内容 | Patch / 证据 |
|---|---|---|
| F1 | 每端口 PCR 自 bit 排除（EN7581 literal egress 集合；对齐上游 `mt7530.c`）：成员口 = CPU + 其他成员，不含自身；消除入向广播反射 | `$S/en7581_fp/wp12e_f1_pcr_selfbit.patch`（`98dab64e…`） |
| F2 | `set_enabled(up)` 启动**全部** TX 队列（P0 wedge 根因：`dev_close` 停 4 队列、`dev_open` 只启 q0 → q1 watchdog → restart_task 环） | `$S/en7581_fp/wp12e_f2_txq_start.patch`（`8fb68d30…`） |
| F3 | master `ndo_tx_timeout` 防御（避免单口超时触发整 switch restart） | `$S/en7581_fp/wp12e_f3_master_tx_timeout.patch`（`f4c85c80…`） |
| F4 | debugfs iso/queue 只读视图（matrix/vtu/atu + 队列 stopped/in_transmit） | `$S/en7581_fp/wp12e_f4_debugfs_iso_queue.patch`（`7c6381d4…`） |
| F5 | VTU 对齐官方 alder：`vid==1` early-return、仅 PVID 写 EG-VLAN、`del` 清最后一个成员并失效化、`set_vlan_opts` TODO 桩；无残留、无累积 | `$S/en7581_fp/wp12e_f5_vtu_align.patch`（`87597ff3…`）；REA `$S/gsw/wp12e_vtu_rea.md`（`74378a3f…`） |
| 矩阵基线 | 官方 alder `ppe_ops_set_switched` 消费 `clr`、整组更新 PCR/MFC；我方 `en7581_gsw_port_set_switched` 对齐 | `$S/en7581_fp/wp12d_en7581_gsw_matrix.patch`（`403b55bd…`）；REA `$S/wp12d_bridge_switch_rea.md`（`f1faf675…`） |

### 8.2 板级验证（Boot #6，S0–S8）

- S1：单口桥、MFC 0x44、PCR2=0x40（F1 自排除）、iso group1=0x4、全队列 stopped=0、0 watchdog。
- S2：paced 入向 1320 帧，`br0.rx +1320`、**eth2 tx broadcast +0**（对照 Boot #5/board10 的 +1556 反射，已消除）。
- S3：出向 1320/1320/1320。
- S4/S5：单 flap + ×3 共 **4/4 干净**；down MFC 0x40、PMCR 0x58300、PSC SA_DIS；up MFC 0x44；每窗口 0 watchdog / 0 restart / 0 Oops、mgmt 3/3、队列无 stopped。
- S6：成员循环 ×2 干净（MFC 0x44↔0x40、iso 设/清、106 帧桥内投递、无反射）。
- S7：RSTP → 内核 STP 回退（`/sbin/bridge-stp` 缺失，`stp_state=1`，listening→learning），回 none 后 forwarding，0 Oops。
- S8/VTU：`vlan-filtering=yes` 打印 `TODO: implement en7581_gsw_port_set_vlan_opts`，VTU/PCR/PPBV1 不变；add 100/200 静默、不编程 VTU；remove 无残留；×2 无累积；终态仅 VID 0。
- 证据：`$S/board11_wp12e/wp12_board11_wp12e_report.md`（`2a49455d…`）；`$S/board11_wp12e/20_s1_s3/`、`20b_s2_s3/`、`30_s4_s5/`、`40_s6_s7/`、`50_vtu/`。

### 8.3 H1/H2 归因（Boot #8）

- `0x89FE` sub 4/5/6 的调用者是官方用户态 **`bridge2`** 进程（不是内核 net/bridge2、不是内核线程）。
- 证据：`add/del/opts/setopts` + `gsw_vlan_update.isra.0` 全部 `comm=bridge2`（pid 1592/1712）；栈 `en7581_gsw_port_* → switch_port_ioctl → switch_port_siocdevprivate → dev_ifsioc → dev_ioctl → sock_ioctl → compat_sock_ioctl → __arm64_compat_sys_ioctl → el0_svc_compat`；vid 0x1/0x64/0xc8/0xfff、flags 0x0/0x4/0x6/0xe。
- 证据：`$S/board12_wp12f/50_h1/`；board12 报告 §3。

### 8.4 不声称

- 不声称 VLAN 过滤已硬件卸载：当前 `vlan-filtering=yes` 仍由软件 bridge2 完成；`switch.ko` 对 switchdev `PORT_VLAN`/`BRIDGE_VLAN_FILTERING` 返回 `-EOPNOTSUPP`。
- 不声称 `IT-DP-01` 直转吞吐 PASS（拓扑不满足，仍为 E）。
- 不声称多隔离组/0x89FE sub8 组合场景已覆盖（仍开放）。

---

## 9. KG-08 — slhc P1 加载告警（CLOSED，C2 结构性路线）

- 现象：加载 6.18 ppp 模块时出现 `module slhc: .gnu.linkonce.this_module section size must match the kernel's built struct module size at run time`；被拒的是厂商 5.6.3 `slhc.ko`（section 0x300 / vermagic 5.6.3），6.18.60 副本为 `0x4c0`/`6.18.60`；内核 section-size 检查先于 vermagic。
- 解决（C2 路线）：在 initrd 标准树 `/lib/modules/6.18.60` 部署 5 个 `.ko`（slhc/ppp_generic/pppox/pppoe + 依赖）与 `modules.dep`；官方守护进程自动加载路径 **0 新增告警**（Boot #16/#17 P1 0→0；Boot #19 P1 冷启动 0）。
- 残余噪声：显式 `plain modprobe`（compat PATH）仍会先试 5.6.3，产生 4 条告警后 fallback 到 6.18 副本；属操作面噪声，已登记，可选清理（让 compat modprobe 优先 `/lib/modules/6.18.60`）。
- 证据：`$S/kernel/wp12h_build_notes.md`（`eb2d1a86…`）§3；`$S/board14_wp12h/wp12_board15_wp12h_report.md` §4（`81288980…`）；`$S/board15_wp12i/wp12_board19_wp12i_report.md` §1（`8a6d9c0e…`）。
- 不声称：未消除 plain-modprobe 噪声；未修改厂商 5.6.3 模块。

---

## 10. KG-09 — 环境受限 E/H 项 ×8（诚实记录，继承 B.7-4）

本组**不是缺陷豁免**；必须保持原始状态码与注释，禁止为提高通过率而改判 PASS。

| # | 项 | 案例/记录 | 状态 | 记录要点 | 证据指针 |
|---:|---|---|---|---|---|
| 1 | 2.5G 对端能力未确认 | `IT-DP-02` | **E** | ether3 为 2.5G 口且 link-ok，但 peer 2.5G 能力未确认；历史 591.2/549.4 Mbps 仅参考 | `$C/evidence/IT-DP-02/result.json`；B4 §5.1(5) |
| 2 | PON 无光纤/OLT | `IT-PON-01` | **PASS（CLI 语义）/ 数据面 H** | pon1 普通以太口语义、无自定义 `/interface pon`；carrier off | `$C/evidence/IT-PON-01/result.json` |
| 3 | CMR 子树 ×27 | `TC-CMR-*` ×27 | **DIFF-V** | 7.26beta7 bundle 无 cmr 包；只暴露 `/cmr` 与 `/cmr/client`；不排期 | `results.jsonl` 27 条 DIFF-V；FINAL §3.7/§6 |
| 4 | IPv6 connected-route 自愈缺口 | `IT-IPV6-01` | **PARTIAL** | router 地址镜像为 `blackhole fd00:91::/64`，无 connected prefix route；peer ping6 0/3；`ros.kroute` 仅 IPv4 一次性 | `$C/evidence/IT-IPV6-01/result.json`；B4 §5.1(3) |
| 5 | DHCP 守护进程 lease 消费 | `IT-DHCP-01` | **PARTIAL** | 配置对象有效，但 dhcp daemon 不消费 CLI 配置；udhcpc 无 lease | `$C/evidence/IT-DHCP-01/result.json`；B4 §5.1(7) |
| 6 | filter/NAT 计数归因不精确 | B4 观测项（`IT-FW-01` 行为判 PASS） | 记录为限制 | 计数数量级/规则映射不可信；验收改用规则存在性 + 数据面命中 | B4 §5.1(8) |
| 7 | P-17 `total-*` 字段 | WP12e QoS 负结果 | **负结果（已记录）** | 本 compat 镜像不实现累计字段，恒 0；`reset-counters-all` 只清当前计数后再生 | `$S/board7_wp12c/wp12_board7_wp12c_report.md` §4.5（`335a1fd9…`） |
| 8 | queue monitor 能力边界 | `TC-QUEUE-MONITOR` / `/queue simple monitor` | 战役 PASS；WP12e 记录 **E** | `/queue/monitor` 2 s 后 Ctrl-C PASS；`/queue simple monitor <name> once` → `bad command name monitor`（board4/6/7 一致） | `$C/evidence/TC-QUEUE-MONITOR/result.json`；board7 report §A1/§4.6/§7 |

**不声称**：以上任何一项已具备数据面能力；任何 E/H/PARTIAL 都不得在汇总中计为 PASS。

---

## 11. KG-10 — CLI 总账对账（记录完整性登记）

- 两套数字并存：FINAL 报告 §2 / `B5_STATS.json` = **PASS 419 / PARTIAL 96 / FAIL-STAB 6**；当前 `results.jsonl` latest-by-id = **PASS 421 / PARTIAL 97 / FAIL-STAB 3**。
- 差额来源：WP10/WP11 追加 5 条复跑行（4 个 id）；3 个状态变化：`IT-BR-03` FAIL-STAB→PASS、`IT-VPN-01` FAIL-STAB→PARTIAL、`TC-QUEUE-SIMPLE` FAIL-STAB→PASS；`IT-BR-01` 为同状态 PARTIAL 复跑。
- `FAIL 8 / DIFF 9 / DIFF-V 89` 两套完全一致；本册所有豁免/归档判定不受差额影响。
- 当前权威口径：**421/97/3（`results.jsonl` sha256 `48c10eff…7c50`，latest-by-id）**；报告 419/96/6 保留为发布时点快照。
- 详细机器对账见 `$C/campaign_closeout_20261201/RECONCILIATION_20261201.md` 与 `reaggregation_20261201.json`（`49a60563…`）。
- 不修改 `results.jsonl` / `results.csv` / `B5_STATS.json` / FINAL 报告；不把任何 FAIL/DIFF 改写成 PASS。

---

## 12. 计数与总账和解

### 12.1 本册覆盖的案例计数

| 类别 | 数量 | 账面 | 处理 |
|---|---:|---|---|
| 隧道基线豁免 | 7 | DIFF | 关闭为官方基线限制 |
| DHCP-option 基线豁免 | 7 | FAIL | 关闭为 7.23.8 基线豁免 |
| VRF 重测 | 1 | FAIL（原） | **FAIL→PASS（parity nuance）**；原行保留 |
| switch IA 归档 | 38 | DIFF-V | 平台不适用，非缺陷 |
| switch parity 归档 | 2 | DIFF | 官方有意不支持 |
| switch RETEST | 2 | DIFF-V | 均已关闭（1 接受、1 官方 bad command） |
| 环境受限记录 | 8 项 | E/H/PARTIAL | 保持原始状态 |
| PPP 生命周期偏差 | 1 | 新增 | `XG040G-PPP-LIFECYCLE-001` |
| 延后官方对齐项 | 4 | 新增 | T2b/T2c/T2d/T1 |
| 记录完整性 | 1 | 新增 | CLI 总账对账 |

### 12.2 与 1,135 例总账的和解

- **账面原值**（当前 `results.jsonl` latest-by-id）：PASS 421 / PARTIAL 97 / DIFF-V 89 / DIFF 9 / FAIL 8 / FAIL-STAB 3 / E 96 / H 240 / P 127 / N 17 / X 25 / D 3。
- **FAIL 8** = 7 DHCP-option（豁免）+ 1 VRF（#138 重测 PASS，原行保留）。
- **DIFF 9** = 7 隧道（豁免）+ 2 switch parity（归档）。
- **DIFF-V 89** = 40 switch（38 IA + 2 RETEST 关闭）+ 27 CMR + 22 其他。
- **FAIL-STAB 3** = 3 条 B1 bridge reset 类（`TC-INTERFACE-BRIDGE-PORT-MONITOR`、`...-MST-OVERRIDE`、`...-MST-OVERRIDE-MONITOR`），本轮未重测；不得伪造 PASS。
- **E 96** 包含 `IT-DP-01/02` 等；`IT-PON-01` 状态 PASS，但数据面 H 注记保留。
- 本册**不新增 PASS**；VRF 的 post-#138 PASS 是独立重测结论，不改变 1,135 例账面。

### 12.3 验收口径

1. **不得**把本册的“豁免/归档/重分类”写成新增 PASS；
2. **不得**在汇总中把 VRF 继续标为“基线已知”；应标为“#138 已修复重测 PASS（`interfaces=lo` parity nuance）”；
3. **不得**把 B.2 生命周期说成“已修复”；应标为 `XG040G-PPP-LIFECYCLE-001` documented divergence；
4. **不得**把 B.5/B.6 说成“VLAN 硬件卸载已接通”；当前是软件 bridge2 过滤；
5. 任何后续超出官方奇偶的实现（隧道、switch Music/CRS、桥 VLAN 硬件卸载等）必须用户授权并另立扩展条目，重开对应案例。

---

## 13. 残留不确定性与不声称（R-10）

1. 官方 7.26 内核未嵌入 IKCONFIG；VRF“内建”由“代码在核 + rootfs 无 `vrf.ko`”推断，非配置行直证。
2. 官方真实硬件 CLI transcript 不在语料库；官方预期由套件定义 + 官方二进制证据构成。
3. 7.23.8 基线状态来自 `inventory.csv` 记录，未在 `$C` 树内找到独立 7.23.8 transcript。
4. VRF `interfaces=lo` 触发官方同源 loopback 限制；PASS 判据按物理接口（`lan2`）验收，`lo` 变体只记录 parity nuance。
5. B.2 生命周期退役链缺失的 daemon 内部原因未直接观测（无用户态 tracing）；`FUN_00074850` 在 close 时 state != 9 是从“无 ppp_release + 同步 serialize 设计”推断。
6. B.2 T3 的 47 B = TermReq 解释基于长度与原因串长度（14+6+2+4+21），未逐字节抓包；置信度高但非 payload 级证据。
7. B.5/B.6 的 MFC 并集 vs 每端口 BUM option 位、iso>1 组重放、iso_bitmap 无锁读取仍开放（未构造多隔离组场景）。
8. B.3 只验证 lab 拓扑与空 VRF attr9；WG 私有 attr9 的 VRF 数据面绑定未展开。
9. switch 2 个 RETEST 的结果是命令接受/官方报错，未对 reset 后的计数语义做独立负向验证；按“命令条目”案例口径关闭。
10. 本册未上板、未构建、未 git；所有结论来自既有板级证据与服务器端 REA/文档。

---

## 14. wp12m 追加（2026-12-02）：KG-11 与既有条目注记

> **口径**：§14 是**追加**，不改写 §0–§13 任何原值、计数与判定；`XG040G-PPP-LIFECYCLE-001`
> 仍为 documented-divergence（CONFIRM）。全文细节与哈希见
> `$S/campaign/wp12m_delta_20261202.md`。

### 14.1 新登记：KG-11 — server 角色 `dev->tstats` NULL panic（CONFIRMED，独立缺陷）

```text
ID: KG-11 (P-43)
Scope: 我方 6.18.60 #140 ppp_generic（T2a 懒注册）× 6.18 netdev pcpu-stats 模型；
       与 XG040G-PPP-LIFECYCLE-001 无因果关系。
Symptom: 以内核模式 rp-pppoe-server 作 peer（server 角色）时，首个 PPP IP 帧触发
       ppp_receive_nonmp_frame+0x98 空指针 panic（NULL dev->tstats），softirq 上下文。
Proven: 0x3a48 ldr x0,[x0,#160] 取 dev->tstats；0x3a58 ldxr 解引用（内联
       dev_sw_netstats_rx_add）；ppp_setup 设 NETDEV_PCPU_STAT_TSTATS；tstats 仅在
       register_netdevice() 分配；T2a 把注册推迟到首个 PPPIOCSNPMODE，而 server 角色
       pppd 从不发 SNPMODE。厂商 5.6.3 用 __alloc_percpu(4)（FUN_001017b0）+
       __percpu_offset 算术，无 dev->tstats 指针。
Open: 修复实施（wp12n，另一 agent）——规格为统计前三处判 reg_state，独立 patch +
       S-1 豁免；截至 2026-12-02 18:20 CST 未见产物，未验收。
Re-eval: wp12n 交付后按“patch 哈希 + QEMU server 角色复测 + 板级 client 回归”另立条目。
```

证据：`$S/ppp/wp12m_rea_evidence/06_server_mode_panic.txt`（sha256 `34b7db3f…21c03`）；
现象原始记录 `$S/qemu/wp12k_pppoe_qemu_notes.md` §2.5-3（sha256 `209104b2…323a`）。

### 14.2 既有条目注记（不改原值）

| 条目 | 原登记 | 2026-12-02 注记 |
|---|---|---|
| KG-05 `XG040G-PPP-LIFECYCLE-001` | documented-divergence（CONFIRM） | **维持 CONFIRM，不 revise**：CHR 官方配对（官方 5.6.3 内核 + 官方用户态）两相位均 HEALTHY、楔死签名不可复现；与 m2/#140 REPRODUCED 合并支持“配对属性”。边界：CHR 无 fd/kprobe/进程态，HEALTHY 仅覆盖 CLI/协议/peer 面（delta §1.5） |
| KG-05 §6.5 T2b（P-38） | 延后（官方对齐项），FSM 不可见 | 追加 **CONFIRMED 非成因（FSM 不可见）**：`0x31→-EINVAL`、返回值 8 处丢弃、0 次 GNPMODE 回读（证据 03/05-G）；**延后实施状态不变** |
| KG-05 §6.5 T2c（P-39） | 延后（官方对齐项），只写不读 | 追加 **CONFIRMED 非成因（FSM 不可见）**（证据 03/05-G）；延后状态不变 |
| KG-05 §6.5 T2d（P-40） | 延后（官方对齐项），仅数据面初值 | 追加 **CONFIRMED 非成因（FSM 不可见）**（证据 05-G）；延后状态不变 |
| KG-05 §6.5 T1（P-41） | 延后（后续窗口），需 ppp_release 先发生 | 追加 **楔死窗口内不可达**：窗口内 `ppp_release=0`、`unregister_netdevice_queue=0`（证据 05-H；Boot #19/#20 计数）；延后状态不变 |
| KG-05 §6.3 归因 REA | 唯一未闭环=守护进程内部原因 | 追认候选 1（P-42，**UNPROVEN**）：`close(AF_PPPOX)` 先于 state 9 ⇒ serialize 永不入队（证据 04/07）；需 fd 级 kprobe 闭环，**禁止**伪造 DELLINK/stop |

### 14.3 新增操作纪律（与 KG 册同源）

- **P-44**：CLI 驱动禁止“每命令新建 TCP+认证”；`rc=5/len=0` = SSH 认证失败（CHR sshd
  速率锁定），永不判 FAST/HEALTHY；空输出须同 exec 存活锚证明为 `empty_expected`。
  与 KG-05 §6.6 的“快路径观测禁预载 ppp 四件”（P-26）同类：测试装置会自伤。

### 14.4 §12 计数影响（只追加，不改原表）

§12.1 表新增两行（概念计数，不改 CLI 案例总账 421/97/3）：

| 类别 | 数量 | 账面 | 处理 |
|---|---:|---|---|
| server 角色 stats panic | 1 | 新增（非 CLI 案例） | `KG-11`（CONFIRMED，修复 in progress） |
| PPP 生命周期未闭环候选 | 1 | 新增（非 CLI 案例） | 候选 1（P-42，UNPROVEN） |

---

## 附录 A — 证据文件索引

| 文件 | 内容 |
|---|---|
| `$S/campaign/wp12m_delta_20261202.md` | **2026-12-02 增量**：CHR 官方配对差分、rc=5 假阳性纪律、停止链 REA 矩阵、server panic（KG-11/P-43）、候选 1（P-42） |
| `$C/campaign_closeout_20261201/RECONCILIATION_20261201.md` | CLI 总账对账（419/96/6 vs 421/97/3 的机制与裁决） |
| `$C/campaign_closeout_20261201/reaggregation_20261201.json` | 机器归并输出（`all_checks_pass=true`） |
| `$S/wp12e_baseline_exemptions.md` | B.7 正式登记册（隧道/DHCP/VRF/B.4/环境项） |
| `$S/wp12c_companion_gaps_rea.md` | B.1 隧道 REA |
| `$S/switch/wp12e_switch_submenus_rea.md` | B.4 40 例子菜单分察 |
| `$S/ppp/wp12i_lifecycle_rea.md` | B.2 生命周期 REA 与 `XG040G-PPP-LIFECYCLE-001` 模板 |
| `$S/wg/wp12d_wg_genl_rea.md` | B.3 genl ABI REA |
| `$S/wg/wp12e_wg_route_rea.md` | B.3 路由 blackhole 根因与 F1/F2 规格 |
| `$S/gsw/wp12e_vtu_rea.md` | F5 VTU 对齐 REA |
| `$S/gsw/wp12e_wedge_rea.md` | P0/P1 GSW wedge REA |
| `$S/wp12d_bridge_switch_rea.md` | B.5/B.6 矩阵/VLAN REA |
| `$S/board9_wp12d/`…`$S/board15_wp12i/` | 各 Boot 板级证据树（含 `SHA256SUMS.board*`） |

## 附录 B — 引用文档与哈希

| 文档 | 路径 | SHA-256 |
|---|---|---|
| B.7 登记册 | `$S/wp12e_baseline_exemptions.md` | `b4fafcc4519bc35e822588efdb056505940eb135ace895744d683dd118f03414` |
| FINAL 报告 | `$C/CLI_ACCEPTANCE_FINAL_REPORT.md` | `cd48f5b857a6d0ec5f053f37db6f0692f082f9ee07c2bec96e778322d7d85ec6` |
| 当前 `results.jsonl` | `$C/results.jsonl` | `48c10eff346430a666402b6f71a776c6df083ddc6c0a7b0929bf4be57beb7c50` |
| `B5_STATS.json` | `$C/B5_STATS.json` | `fbc1e80e160443b24d9d480efdda250b7b6e0b4c67a3f0a7e7654e990d96af12` |
| B.2 生命周期 REA | `$S/ppp/wp12i_lifecycle_rea.md` | `c955bd0fcb0b47e42b4da77ea0f7b419308481c80193d6c99da60f3f1cd4bc9f` |
| B.3 genl REA | `$S/wg/wp12d_wg_genl_rea.md` | `8b524c9b12166be85b5184ff156eeaff8ec9c366453ef70bae97e3dba10cb3ef` |
| B.3 route REA | `$S/wg/wp12e_wg_route_rea.md` | `b8e68d55e55222046d4745027cf4359ffd24ec5dff227c3c1a0b7af91f48265b` |
| B.4 switch REA | `$S/switch/wp12e_switch_submenus_rea.md` | `ae40ae711ed8deafef23c1f67363c90d8f37aca3619792d4592c63365ad55629` |
| B.5/B.6 桥 REA | `$S/wp12d_bridge_switch_rea.md` | `f1faf675328a4f6a8ecd0bf7d8251827054f39f5d8db0b76c3a5e8b478d36304` |
| F5 VTU REA | `$S/gsw/wp12e_vtu_rea.md` | `74378a3f1a34c67be0f062ba65f3d14bb27c0390914fc17432de6c25f9af4d8c` |
| GSW wedge REA | `$S/gsw/wp12e_wedge_rea.md` | `bad38c01fa7bb7e1f14f1b991d0de4bffae24184b6008eea8f1cf5a4e38e3e1f` |

---

*本登记册由战役收口 agent 生成并自校验；所有结论以服务器规范化源与官方二进制证据为准。*
