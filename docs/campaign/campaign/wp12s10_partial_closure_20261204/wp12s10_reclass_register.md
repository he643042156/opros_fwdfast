# wp12 S-10 PARTIAL 项改判登记册（正式）

- 文档 ID：`WP12-S10-RECLASS-REGISTER-20261204`
- 生成日期：2026-12-04（服务器 ax3lab 本地时间，CST）
- 角色：S-10 常设指令（用户 2026-12-04：“重跑PARTIAL项闭环，任何未知的问题，先用rea进行分析确认，不得靠猜”）的**改判执行记录**。本波次只做服务器侧台账追加与文档登记：零上板、零构建、零源码改动、零 git、零既有台账行改写。
- 基线：内核 `6.18.60 #140`；官方用户态 RouterOS `7.26beta7`（build 2026-11-19）。
- 台账：`/home/free/xg-040g-md/fwdfast_rea/work/cli_test_726/results.jsonl`（append-only，latest-by-id）。
- 输入（权威）：`/home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod/realdevice_merge/staging/wp12/partial_closure/wp12s10_partial_inventory.md`，307 行，SHA-256 `067365e644bd8f0506004f51e6b7ad6c1ac8bfb404964fc263fa87be14b34935`。
- 路径变量：`$C=/home/free/xg-040g-md/fwdfast_rea/work/cli_test_726`；`$C2=$C/campaign_closeout_20261201`；`$S=/home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod/realdevice_merge/staging/wp12`；`$P=/home/free/xg-040g-md/fwdfast_rea/work/pseudocode_user/nova__bin__net`。
- 规则：R-01（REA-first/官方二进制为准）、R-10（证据纪律；失败/负结果/更正结果留档）、S-10（PARTIAL 清零 + 未知问题零猜测）。
- 效力边界：本册登记“改判”只表示该 PARTIAL 行**不再按我方缺陷挂账**，不表示功能已实现或已板级验收；历史 PARTIAL 行原样保留，latest-by-id 以本波追加行为准；`PARTIAL-by-design` 为设计性保留，不是 PASS。

---

## 0. 结论速览

| 项 | 数值 |
|---|---:|
| 台账执行前物理行 / 唯一 Gate | 1140 / 1135 |
| 执行前 latest-by-id PARTIAL | 97 |
| B 类 RECLASSIFY 执行 | **34**（b1 27 / b2 4 / b3 3） |
| C 类 SUPERSEDED 执行 | **3** |
| 台账追加物理行 | **37** |
| 执行后物理行 / 唯一 Gate | 1177 / 1135 |
| 执行后 latest-by-id PARTIAL | **60**（= A 类 RE-RUN 60 行，逐一匹配） |
| 待证 / 未执行 | **0** |
| 新状态增量 | DIFF-V +6；H +8；E +4；N +7；PARTIAL-by-design +9；PASS +3 |

**关键判定：**

1. 37 行全部按 inventory §2.2/§2.3 的正式改判文本执行；台账只追加、不删改，追加行 `batch=WP12S10`、`ops=0`、`failures=[]`。
2. WireGuard 三行采用**更正后的理由**：官方 RouterOS 在私钥已配置时确实导出/输出真实私钥（L1 REA），我方不执行是 R-10/PON R10 证据纪律下的设计性偏离，不是官方 parity（详见 §3.1）。
3. C 类三行按后续板级/IT 证据补注 PASS；IT-VPN-01 的 IPsec IKE responder 仍为 E（无对端），作为独立 E 项保留。
4. 剩余 **60 个 latest-by-id PARTIAL** 恰为 inventory §2.1 A 类 RE-RUN 清单（程序化逐一比对通过），由板级波次按 S-7/S-10 重跑闭环。

---

## 1. b1 类 — 官方行为/平台不适用（27 行）

b1 类共 27 行：官方同平台行为差异或平台能力不适用，不是我方移植缺口。改判依据为 inventory §2.2 的逐行证据；执行时对证据逐项复核（REA 函数地址、console `.mem` schema、B 报告与板级报告行号），复核结论见 §6。新状态采用台账既有词汇（DIFF-V / H / N）与 S-10 复合状态 `PARTIAL-by-design`。

### 1.1 交换机平台剖面（1 行）

`IT-SW-01`：官方 `net` 在本交换机家族剖面下固定映射到 `MediatekSwitchOps`（variant 39；variant∈{9,0xb,0xc} 才是 `MusicSwitchOps`），40 项高级子菜单属于其它家族（Music/CRS）的菜单架构，官方配置不挂载；KG-04 已 CLOSED（38 平台不适用 + 2 复测关闭 + 2 parity-error）。

证据：`$S/switch/wp12e_switch_submenus_rea.md`（SHA-256 `ae40ae711ed8deafef23c1f67363c90d8f37aca3619792d4592c63365ad55629`）、`$S/b7_evidence/07_switch_triage_cite.txt`、`$C2/KNOWN_GAPS_REGISTRY_20261201.md` §5。

| # | Gate | 原状态 → 新分类/状态 | 理由（摘要） | 证据引用 | 日期 |
|---:|---|---|---|---|---|
| 1 | `IT-SW-01` | PARTIAL → DIFF-V（b1） | 40 项高级子菜单为官方 MediaTek 剖面不挂载的 Music/CRS 菜单并集，非我方缺口；KG-04 CLOSED（38 平台不适用 + 2 复测关闭 + 2 parity-error）。 | $C/results.jsonl:1117；$S/switch/wp12e_switch_submenus_rea.md（FUN_0006874c variant 门；variant 39→MediatekSwitchOps；variant 9→MusicSwitchOps；位图 {2,6,0x0e}）；$C2/KNOWN_GAPS_REGISTRY_20261201.md §5；$S/b7_evidence/07_switch_triage_cite.txt。 | 2026-12-04 |

### 1.2 CMR 包缺失（5 行）

`TC-ROOT-CMR` 与 4 个 `TC-CMR-CLIENT-*`：官方 7.26beta7 rootfs 的 `bndl/` 仅含 advanced-tools/dhcp/hotspot/ipv6/ppp/security/wifi，无 cmr 包；官方 console `.mem` 只暴露 `/cmr` 与 `/cmr/client` 空壳（`08_full_record_tree.txt:126`），配对/忘记/按钮操作无后端可执行。B3C2 的 27 个 CMR 子树已以 DIFF-V 关闭（KG §10 第3行）；本波把剩余 5 个 root/client 行对齐为 DIFF-V，与同族一致、不排期。

| # | Gate | 原状态 → 新分类/状态 | 理由（摘要） | 证据引用 | 日期 |
|---:|---|---|---|---|---|
| 1 | `TC-CMR-CLIENT` | PARTIAL → DIFF-V（b1） | 官方 7.26beta7 bundle 不含 cmr 包（官方 rootfs bndl/ 仅 advanced-tools/dhcp/hotspot/ipv6/ppp/security/wifi），/cmr 与 /cmr/client 仅空壳、无后端可执行；与其余 27 个 CMR 子项（DIFF-V）一致，不排期。 | $C/results.jsonl:875/879/880/881/882；$C/B3C2_REPORT.md §3.22/§PARTIAL（27 DIFF-V + 5 PARTIAL）；$C2/KNOWN_GAPS_REGISTRY_20261201.md §10 第3行；$S/switch/mem_evidence/08_full_record_tree.txt:126；官方 rootfs /home/free/xg-040g-md/fwdfast_rea/work/rootfs/bndl/ 清单。 | 2026-12-04 |
| 2 | `TC-CMR-CLIENT-FORGET` | PARTIAL → DIFF-V（b1） | 官方 7.26beta7 bundle 不含 cmr 包（官方 rootfs bndl/ 仅 advanced-tools/dhcp/hotspot/ipv6/ppp/security/wifi），/cmr 与 /cmr/client 仅空壳、无后端可执行；与其余 27 个 CMR 子项（DIFF-V）一致，不排期。 | $C/results.jsonl:875/879/880/881/882；$C/B3C2_REPORT.md §3.22/§PARTIAL（27 DIFF-V + 5 PARTIAL）；$C2/KNOWN_GAPS_REGISTRY_20261201.md §10 第3行；$S/switch/mem_evidence/08_full_record_tree.txt:126；官方 rootfs /home/free/xg-040g-md/fwdfast_rea/work/rootfs/bndl/ 清单。 | 2026-12-04 |
| 3 | `TC-CMR-CLIENT-PAIR` | PARTIAL → DIFF-V（b1） | 官方 7.26beta7 bundle 不含 cmr 包（官方 rootfs bndl/ 仅 advanced-tools/dhcp/hotspot/ipv6/ppp/security/wifi），/cmr 与 /cmr/client 仅空壳、无后端可执行；与其余 27 个 CMR 子项（DIFF-V）一致，不排期。 | $C/results.jsonl:875/879/880/881/882；$C/B3C2_REPORT.md §3.22/§PARTIAL（27 DIFF-V + 5 PARTIAL）；$C2/KNOWN_GAPS_REGISTRY_20261201.md §10 第3行；$S/switch/mem_evidence/08_full_record_tree.txt:126；官方 rootfs /home/free/xg-040g-md/fwdfast_rea/work/rootfs/bndl/ 清单。 | 2026-12-04 |
| 4 | `TC-CMR-CLIENT-PUSH-BUTTON` | PARTIAL → DIFF-V（b1） | 官方 7.26beta7 bundle 不含 cmr 包（官方 rootfs bndl/ 仅 advanced-tools/dhcp/hotspot/ipv6/ppp/security/wifi），/cmr 与 /cmr/client 仅空壳、无后端可执行；与其余 27 个 CMR 子项（DIFF-V）一致，不排期。 | $C/results.jsonl:875/879/880/881/882；$C/B3C2_REPORT.md §3.22/§PARTIAL（27 DIFF-V + 5 PARTIAL）；$C2/KNOWN_GAPS_REGISTRY_20261201.md §10 第3行；$S/switch/mem_evidence/08_full_record_tree.txt:126；官方 rootfs /home/free/xg-040g-md/fwdfast_rea/work/rootfs/bndl/ 清单。 | 2026-12-04 |
| 5 | `TC-ROOT-CMR` | PARTIAL → DIFF-V（b1） | 官方 7.26beta7 bundle 不含 cmr 包（官方 rootfs bndl/ 仅 advanced-tools/dhcp/hotspot/ipv6/ppp/security/wifi），/cmr 与 /cmr/client 仅空壳、无后端可执行；与其余 27 个 CMR 子项（DIFF-V）一致，不排期。 | $C/results.jsonl:875/879/880/881/882；$C/B3C2_REPORT.md §3.22/§PARTIAL（27 DIFF-V + 5 PARTIAL）；$C2/KNOWN_GAPS_REGISTRY_20261201.md §10 第3行；$S/switch/mem_evidence/08_full_record_tree.txt:126；官方 rootfs /home/free/xg-040g-md/fwdfast_rea/work/rootfs/bndl/ 清单。 | 2026-12-04 |

### 1.3 PPP 串口/调制解调器硬件缺失（8 行）

`TC-INTERFACE-PPP-CLIENT*` / `TC-INTERFACE-PPP-SERVER*` 共 8 行：本板（XG-040G-MD / EN7581）无 PPP 串口/调制解调器硬件，B1 Live interface map 无串口/Modem 设备；官方同硬件同样无法创建 PPP 实例。原 `applicability=Y` 改为 `H`，待接入 modem 后再启用 Y。

| # | Gate | 原状态 → 新分类/状态 | 理由（摘要） | 证据引用 | 日期 |
|---:|---|---|---|---|---|
| 1 | `TC-INTERFACE-PPP-CLIENT` | PARTIAL → H（b1） | 本板无 PPP 串口/调制解调器硬件，官方同硬件同样无法创建实例；原 applicability=Y→H，待接入 modem 后再启用 Y。 | $C/results.jsonl:185-192；$C/B3C1_REPORT.md §PARTIAL（无 PPP 调制解调器实例）；$C/B1_REPORT.md §Live interface map（无串口/Modem 设备）。 | 2026-12-04 |
| 2 | `TC-INTERFACE-PPP-CLIENT-AT-CHAT` | PARTIAL → H（b1） | 本板无 PPP 串口/调制解调器硬件，官方同硬件同样无法创建实例；原 applicability=Y→H，待接入 modem 后再启用 Y。 | $C/results.jsonl:185-192；$C/B3C1_REPORT.md §PARTIAL（无 PPP 调制解调器实例）；$C/B1_REPORT.md §Live interface map（无串口/Modem 设备）。 | 2026-12-04 |
| 3 | `TC-INTERFACE-PPP-CLIENT-FIRMWARE-UPGRADE` | PARTIAL → H（b1） | 本板无 PPP 串口/调制解调器硬件，官方同硬件同样无法创建实例；原 applicability=Y→H，待接入 modem 后再启用 Y。 | $C/results.jsonl:185-192；$C/B3C1_REPORT.md §PARTIAL（无 PPP 调制解调器实例）；$C/B1_REPORT.md §Live interface map（无串口/Modem 设备）。 | 2026-12-04 |
| 4 | `TC-INTERFACE-PPP-CLIENT-INFO` | PARTIAL → H（b1） | 本板无 PPP 串口/调制解调器硬件，官方同硬件同样无法创建实例；原 applicability=Y→H，待接入 modem 后再启用 Y。 | $C/results.jsonl:185-192；$C/B3C1_REPORT.md §PARTIAL（无 PPP 调制解调器实例）；$C/B1_REPORT.md §Live interface map（无串口/Modem 设备）。 | 2026-12-04 |
| 5 | `TC-INTERFACE-PPP-CLIENT-MONITOR` | PARTIAL → H（b1） | 本板无 PPP 串口/调制解调器硬件，官方同硬件同样无法创建实例；原 applicability=Y→H，待接入 modem 后再启用 Y。 | $C/results.jsonl:185-192；$C/B3C1_REPORT.md §PARTIAL（无 PPP 调制解调器实例）；$C/B1_REPORT.md §Live interface map（无串口/Modem 设备）。 | 2026-12-04 |
| 6 | `TC-INTERFACE-PPP-CLIENT-SCAN` | PARTIAL → H（b1） | 本板无 PPP 串口/调制解调器硬件，官方同硬件同样无法创建实例；原 applicability=Y→H，待接入 modem 后再启用 Y。 | $C/results.jsonl:185-192；$C/B3C1_REPORT.md §PARTIAL（无 PPP 调制解调器实例）；$C/B1_REPORT.md §Live interface map（无串口/Modem 设备）。 | 2026-12-04 |
| 7 | `TC-INTERFACE-PPP-SERVER` | PARTIAL → H（b1） | 本板无 PPP 串口/调制解调器硬件，官方同硬件同样无法创建实例；原 applicability=Y→H，待接入 modem 后再启用 Y。 | $C/results.jsonl:185-192；$C/B3C1_REPORT.md §PARTIAL（无 PPP 调制解调器实例）；$C/B1_REPORT.md §Live interface map（无串口/Modem 设备）。 | 2026-12-04 |
| 8 | `TC-INTERFACE-PPP-SERVER-MONITOR` | PARTIAL → H（b1） | 本板无 PPP 串口/调制解调器硬件，官方同硬件同样无法创建实例；原 applicability=Y→H，待接入 modem 后再启用 Y。 | $C/results.jsonl:185-192；$C/B3C1_REPORT.md §PARTIAL（无 PPP 调制解调器实例）；$C/B1_REPORT.md §Live interface map（无串口/Modem 设备）。 | 2026-12-04 |

### 1.4 官方交互式、命令组菜单与动态只读（7 行）

这些命令的 CLI 表现为官方设计：交互式向导、命令组菜单、实例派生的动态只读表；自动化验收不适用或无需 add/print 对象，原 `action=A/C` 的判定口径不适用。逐行依据：DHCP setup 交互向导（`$C/B2_REPORT.md:77`）；MPLS TE flow 无 RSVP 时官方返回 `RSVP not active for VRF`；`/terminal` 为 kids=6 命令组（`.mem:5491-5504`）；`/routing/bgp` root 为子菜单容器（`.mem:3836`）；filter wizard 交互式；ISIS interface 动态只读（`.mem:4238-4250`）；packet-template 交互式表单。

| # | Gate | 原状态 → 新分类/状态 | 理由（摘要） | 证据引用 | 日期 |
|---:|---|---|---|---|---|
| 1 | `TC-IP-DHCP-SERVER-SETUP` | PARTIAL → N（b1） | 官方交互式 setup 向导，自动化验收不可安全执行；非缺陷，如需覆盖另立脚本化向导用例。 | $C/results.jsonl:319；$C/B2_REPORT.md:77（interactive wizard; not safely automatable）。 | 2026-12-04 |
| 2 | `TC-MPLS-TRAFFIC-ENG-FLOW` | PARTIAL → N（b1） | TE flow 表只读；无 RSVP 会话时官方返回 RSVP not active for VRF，实验室无 RSVP 对端，该表无数据面可测；保留 transcript。 | $C/results.jsonl:516；$C/B1_REPORT.md §PARTIAL（read-only；RSVP not active for VRF）。 | 2026-12-04 |
| 3 | `TC-ROOT-TERMINAL` | PARTIAL → N（b1） | 官方 /terminal 是命令组菜单（kids=6：ask/cuu/el/inkey/style 等），非可 add/print 对象；原 action=A 判定口径不适用，记录命令组存在性即可。 | $C/results.jsonl:864；$C/B3C2_REPORT.md §PARTIAL（7.23.8 不可打印）；$S/switch/mem_evidence/08_full_record_tree.txt:5491-5504。 | 2026-12-04 |
| 4 | `TC-ROUTING-BGP` | PARTIAL → N（b1） | 官方 root 仅含 instance/template/connection 子菜单（.mem kids=10，无自身 add/print），具体行为由同批 BGP 子用例覆盖。 | $C/results.jsonl:524；$C/B3C1_REPORT.md §PARTIAL（root 只含子菜单）；$S/switch/mem_evidence/08_full_record_tree.txt:3836。 | 2026-12-04 |
| 5 | `TC-ROUTING-FILTER-FILTER-WIZARD` | PARTIAL → N（b1） | 官方交互式 filter wizard，自动化验收不覆盖；非缺陷。 | $C/results.jsonl:544；$C/B3C1_REPORT.md §PARTIAL（交互式向导）。 | 2026-12-04 |
| 6 | `TC-ROUTING-ISIS-INTERFACE` | PARTIAL → N（b1） | 官方 ISIS interface 为实例派生的动态只读表（.mem 仅 edit/find/get/print/reset/set/unset，无 add/remove）；原 action=A 不适用。 | $C/results.jsonl:556；$C/B3C1_REPORT.md §PARTIAL（无 add/remove，动态只读）；$S/switch/mem_evidence/08_full_record_tree.txt:4238-4250。 | 2026-12-04 |
| 7 | `TC-TOOL-TRAFFIC-GENERATOR-PACKET-TEMPLATE` | PARTIAL → N（b1） | 官方交互式 packet-template 编辑器，自动化验收不覆盖；非缺陷。 | $C/results.jsonl:775；$C/B1_REPORT.md §PARTIAL（交互式表单，无安全自动化 add）。 | 2026-12-04 |

### 1.5 官方 device-mode 安全策略（6 行）

官方 device-mode 拒绝 `flood-ping` / `ping-speed` / traffic-generator `inject` / `quick` / `start`；在 device-mode 关闭注入的前提下无样本，`latency-distribution print` 持续等待。该拒绝是官方安全策略，不是我方缺陷；**不启用 device-mode 绕过**。本组保留 `PARTIAL-by-design`（设计性 PARTIAL），`ops=0`。

| # | Gate | 原状态 → 新分类/状态 | 理由（摘要） | 证据引用 | 日期 |
|---:|---|---|---|---|---|
| 1 | `TC-TOOL-FLOOD-PING` | PARTIAL → PARTIAL-by-design（b1） | 官方 device-mode 安全限制拒绝 flood-ping，非我方缺陷；不启用 device-mode 绕过，保留设计性 PARTIAL。 | $C/results.jsonl:734/748；$C/B3C2_REPORT.md §PARTIAL（device-mode denies，bounded 1 s）；/system/device-mode 同批 PASS。 | 2026-12-04 |
| 2 | `TC-TOOL-PING-SPEED` | PARTIAL → PARTIAL-by-design（b1） | 官方 device-mode 安全限制拒绝 ping-speed，非我方缺陷；不启用 device-mode 绕过，保留设计性 PARTIAL。 | $C/results.jsonl:734/748；$C/B3C2_REPORT.md §PARTIAL（device-mode denies，bounded 1 s）；/system/device-mode 同批 PASS。 | 2026-12-04 |
| 3 | `TC-TOOL-TRAFFIC-GENERATOR-INJECT` | PARTIAL → PARTIAL-by-design（b1） | 官方 device-mode 安全限制拒绝 traffic-generator inject，非我方缺陷；不启用 device-mode 绕过，保留设计性 PARTIAL。 | $C/results.jsonl:773/777/779；$C/B1_REPORT.md §PARTIAL（device-mode 拒绝 inject/quick/start）。 | 2026-12-04 |
| 4 | `TC-TOOL-TRAFFIC-GENERATOR-QUICK` | PARTIAL → PARTIAL-by-design（b1） | 官方 device-mode 安全限制拒绝 traffic-generator quick，非我方缺陷；不启用 device-mode 绕过，保留设计性 PARTIAL。 | $C/results.jsonl:773/777/779；$C/B1_REPORT.md §PARTIAL（device-mode 拒绝 inject/quick/start）。 | 2026-12-04 |
| 5 | `TC-TOOL-TRAFFIC-GENERATOR-START` | PARTIAL → PARTIAL-by-design（b1） | 官方 device-mode 安全限制拒绝 traffic-generator start，非我方缺陷；不启用 device-mode 绕过，保留设计性 PARTIAL。 | $C/results.jsonl:773/777/779；$C/B1_REPORT.md §PARTIAL（device-mode 拒绝 inject/quick/start）。 | 2026-12-04 |
| 6 | `TC-TOOL-TRAFFIC-GENERATOR-STATS-LATENCY-DISTRIBUTION` | PARTIAL → PARTIAL-by-design（b1） | 无注入样本时官方 latency-distribution print 持续等待；在 device-mode 关闭注入的前提下不可产生样本，非我方缺陷。 | $C/results.jsonl:782；$C/B1_REPORT.md §PARTIAL（无样本时 print 挂起）。 | 2026-12-04 |

---

## 2. b2 类 — 环境受限（4 行）

ACME 续期需 ACME 服务/外网；BGP dump 需 BGP 会话/对端；RPKI check/query 需 RPKI 验证器/会话。官方在同一实验室环境同样不可完成；转 `E`，待实验室具备服务后重跑（不伪造 PASS）。

| # | Gate | 原状态 → 新分类/状态 | 理由（摘要） | 证据引用 | 日期 |
|---:|---|---|---|---|---|
| 1 | `TC-CERTIFICATE-ACME-RENEW` | PARTIAL → E（b2） | 无 ACME 服务/外网，官方同环境同样无法续期；待实验室部署 ACME 后重跑。 | $C/results.jsonl:813；$C/B3C2_REPORT.md §PARTIAL；官方 .mem 有 acme-renew 记录。 | 2026-12-04 |
| 2 | `TC-ROUTING-BGP-SESSION-DUMP-SAVED-ADVERTISEMENTS` | PARTIAL → E（b2） | 无 BGP 会话/对端时官方同样只能输出空结果；待有 BGP 会话后重跑。 | $C/results.jsonl:534；$C/B3C1_REPORT.md §PARTIAL（无 BGP 会话，dump 返回空 numbers）。 | 2026-12-04 |
| 3 | `TC-ROUTING-RPKI-RPKI-CHECK` | PARTIAL → E（b2） | 无 RPKI 验证器/会话时官方同样不可查询；部署实验室 RPKI 服务后重跑。 | $C/results.jsonl:591/592；$C/B3C1_REPORT.md §PARTIAL（需 RPKI 会话/前缀输入）。 | 2026-12-04 |
| 4 | `TC-ROUTING-RPKI-RPKI-QUERY` | PARTIAL → E（b2） | 无 RPKI 验证器/会话时官方同样不可查询；部署实验室 RPKI 服务后重跑。 | $C/results.jsonl:591/592；$C/B3C1_REPORT.md §PARTIAL（需 RPKI 会话/前缀输入）。 | 2026-12-04 |

---

## 3. b3 类 — 安全/私钥按设计不执行（3 行）

### 3.1 口径更正（重要）

此前交接中的简写“private-key non-export = 官方行为”**不成立，自 2026-12-04 起作废**。官方 RouterOS 的行为恰恰相反（L1 REA，官方 `net` SHA-256 `fc7ab1e5a2ac23ad363a9239bd15ca71440932f12adda264653d894be9029c95`，Ghidra 12.2）：

- `FUN_000df344 @0xdf344` 的 `wg-export` 分支（param_4==1）在私钥已配置时把 `PrivateKey = ` + 接口私钥写入导出文件（实际语料 `$P/functions/0xdf344.c:142`；xref 证据 `$S/partial_closure/rea_wg/xref_privatekey_prefix.json`）。
- `FUN_000dd2f0 @0xdd2f0` 的客户端配置生成：peer 私钥为空时写固定占位 `PrivateKey = AAAA…AEA=`（`$P/functions/0xdd2f0.c:52`），私钥已配置时写真实私钥（`$P/functions/0xdd2f0.c:55`）；`FUN_000df344` 的 param_4==4 分支调用它并返回 conf/qr（`$P/functions/0xdf344.c:44-77`）。
- `FUN_000deffc @0xdeffc` 的 `wg-import` 接受 `config-file`/`config-string`（`$P/functions/0xdeffc.c:47`），`FUN_000d77b4 @0xd77b4` 解析 `PrivateKey`/`ListenPort`（`$P/functions/0xd77b4.c:141/145`）。

因此，三行不执行的正确理由是 **R-10/PON R10 证据纪律**：私钥材料不得进入验收证据/仓库/文档/脚本。这是**有意的证据规则偏离**，不是官方 parity；改判为 `PARTIAL-by-design`，`ops=0`，不采集任何私钥内容。

> **引用行号校正**：inventory 中的函数行号 `0xdd2f0.c:440-460`、`0xdeffc.c:605-650`、`0xd77b4.c:342-350` 与实际语料文件不符；执行时按实际行号 `52/55`、`47`、`141/145` 复核，函数级事实不变。此差异为引用精度问题，不影响分类；按 R-10 记录于此。

### 3.2 逐行登记

| # | Gate | 原状态 → 新分类/状态 | 理由（摘要） | 证据引用 | 日期 |
|---:|---|---|---|---|---|
| 1 | `TC-INTERFACE-WIREGUARD-PEERS-SHOW-CLIENT-CONFIG` | PARTIAL → PARTIAL-by-design（b3） | 按 R-10/PON R10 不输出含私钥的客户端配置。官方 RouterOS 在私钥已配置时确实导出/输出真实私钥；我方不执行是 R-10/PON R10 证据纪律下的有意偏离（凭据不得进入验收证据），不是官方 parity。 REA：FUN_000df344 @0xdf344 的 param_4==4 分支调用 FUN_000dd2f0 @0xdd2f0 生成 conf/qr；后者在 peer 私钥为空时写固定占位 PrivateKey = AAAA…AEA=（$P/functions/0xdd2f0.c:52），私钥已配置时写真实私钥（$P/functions/0xdd2f0.c:55）；xref 证据 $S/partial_closure/rea_wg/xref_privatekey_placeholder.json。 | $C/results.jsonl:103；$C/evidence/TC-INTERFACE-WIREGUARD-PEERS-SHOW-CLIENT-CONFIG/transcript.txt（仅预检）；$P/functions/0xdf344.c:44-77；$P/functions/0xdd2f0.c:52/55；$S/partial_closure/rea_wg/xref_privatekey_placeholder.json；$S/switch/mem_evidence/08_full_record_tree.txt:2315；$S/board11_wp12e/wp12_board11_wp12e_report.md:32/140-144。 | 2026-12-04 |
| 2 | `TC-INTERFACE-WIREGUARD-WG-EXPORT` | PARTIAL → PARTIAL-by-design（b3） | 按 R-10/PON R10 证据纪律不执行私钥导出，属我方证据规则下的设计性偏离。官方 RouterOS 在私钥已配置时确实导出/输出真实私钥；我方不执行是 R-10/PON R10 证据纪律下的有意偏离（凭据不得进入验收证据），不是官方 parity。 REA：FUN_000df344 @0xdf344 的 wg-export 分支在私钥已配置时写 PrivateKey = <接口私钥>（$P/functions/0xdf344.c:142）；xref 证据 $S/partial_closure/rea_wg/xref_privatekey_prefix.json；Boot #6 CLI 私钥设置后公钥与板载一致佐证（$S/board11_wp12e:32/140-144）。保持 ops=0，不采集文件内容。 | $C/results.jsonl:101；$C/evidence/TC-INTERFACE-WIREGUARD-WG-EXPORT/transcript.txt（仅 __tcprobe__ 预检）；$P/functions/0xdf344.c:142；$S/partial_closure/rea_wg/xref_privatekey_prefix.json；$S/board11_wp12e/wp12_board11_wp12e_report.md:32/140-144。 | 2026-12-04 |
| 3 | `TC-INTERFACE-WIREGUARD-WG-IMPORT` | PARTIAL → PARTIAL-by-design（b3） | 按 R-10/PON R10 完整导入会把私钥带入证据，故不执行。官方 RouterOS 在私钥已配置时确实导出/输出真实私钥；我方不执行是 R-10/PON R10 证据纪律下的有意偏离（凭据不得进入验收证据），不是官方 parity。 REA：官方 wg-import 接受 config-file/config-string（FUN_000deffc @0xdeffc；$P/functions/0xdeffc.c:47），FUN_000d77b4 @0xd77b4 解析 PrivateKey/ListenPort（$P/functions/0xd77b4.c:141/145）；板级对象层已证（Board #8：创建 wg1、listen-port=13235 生效），私钥应用链由 KG-06 genl 闭合与 Boot #6 公钥一致佐证。 | $C/results.jsonl:102；$S/board8_wg_lan23/10_wg_import_try/result.json；$P/functions/0xdeffc.c:47；$P/functions/0xd77b4.c:141/145；$C2/KNOWN_GAPS_REGISTRY_20261201.md §7.1（KG-06 CLOSED）；$S/board11_wp12e/wp12_board11_wp12e_report.md:32/140-144。 | 2026-12-04 |

### 3.3 不声称

- 不声称官方不导出私钥（相反，官方在私钥已配置时导出/输出真实私钥）。
- 不声称 WG 导出/导入/客户端配置已板级验收；板级仅证对象层与 genl/公钥一致（Board #8、Boot #6）。
- 不声称已采集导出文件内容；R-10 下不采集。

---

## 4. C 类 — SUPERSEDED（3 行）

三行底层行为已由后续板级/IT 证据关闭，台账未回填；本波补注 PASS，不改写历史行。

- `IT-QOS-01`：board9 G5 PASS（simple/tree 四向整形）、board13 G4 spot PASS、handoff #135/#140 复核 PASS；保留 P-17 total-* 负结果。
- `IT-VPN-01`：WP10 的 PPPoE 会话未建立缺陷已由 board19 B.2 session/data-plane PASS（双向 5/5）与 board22 client/server G4c PASS 闭合；KG-05 session/data-plane PASS、KG-06 CLOSED。**IPsec IKE responder 仍为 E（无对端）**，作为独立 E 项保留，不并入本行 PASS。
- `TC-CERTIFICATE-ISSUED-REVOKE`：IT-AAA-01 transcript 已执行 `/certificate issued-revoke itcert` 并验证 revoked 时间。

| # | Gate | 原状态 → 新分类/状态 | 理由（摘要） | 证据引用 | 日期 |
|---:|---|---|---|---|---|
| 1 | `IT-QOS-01` | PARTIAL → PASS（SUPERSEDED） | 后续波次已关闭 simple/tree 整形与 reset 行为：board9 G5 IT-QOS-01 PASS（simple/tree 四向整形）、board13 G4 spot PASS、handoff #135/#140 复核 PASS；保留 P-17 total-* 负结果。 | $C/results.jsonl:1124；$S/board9_wp12d/wp12_board9_wp12d_report.md:26；$S/board13_wp12g/wp12_board13_wp12g_report.md:49；$S/handoff_20261203_0735/HANDOFF.md:105。 | 2026-12-04 |
| 2 | `IT-VPN-01` | PARTIAL → PASS（SUPERSEDED） | WP10 的 PPPoE 会话未建立缺陷已由后续波次闭合：board19 B.2 session/data-plane PASS（双向 5/5）、board22 client 5/5 与 server 角色 G4c PASS；KG-05 session/data-plane PASS、KG-06 CLOSED。IPsec IKE responder 仍为 E（无对端），作为独立 E 项保留，不并入本行 PASS。 | $C/results.jsonl:1137；$S/board15_wp12i/wp12_board19_wp12i_report.md:104；$S/board16_wp12n/wp12n_board22_report.md:18/49；$C2/KNOWN_GAPS_REGISTRY_20261201.md §6.1/§7.1。 | 2026-12-04 |
| 3 | `TC-CERTIFICATE-ISSUED-REVOKE` | PARTIAL → PASS（SUPERSEDED） | B4 IT-AAA-01 已执行 /certificate issued-revoke itcert 并验证 R flag/revoked 时间（revoked=2026-11-18 12:28:34）；台账行未更新，现补注 PASS。 | $C/results.jsonl:826；$C/evidence/IT-AAA-01/transcript.txt:156/169。 | 2026-12-04 |

---

## 5. 台账追加记录与复算

### 5.1 追加机制（append-only）

- 37 条新行追加到 `/home/free/xg-040g-md/fwdfast_rea/work/cli_test_726/results.jsonl` 末尾；既有 1140 行一个字节未改。追加前 SHA-256 `48c10eff346430a666402b6f71a776c6df083ddc6c0a7b0929bf4be57beb7c50`（大小 629547 B）；追加后 SHA-256 `72c5106678386ab062f99127cf71e2851971093897566f8e12e76e40c9357c8c`（大小 666235 B）；对追加后文件前 629547 字节重算 SHA-256 仍为 `48c10eff346430a666402b6f71a776c6df083ddc6c0a7b0929bf4be57beb7c50`（前缀证明 append-only）。
- 每行均为合法 JSON，核心字段 `id/path/action/applicability/status/note/failures/ops/time` 齐全；新增元数据字段 `campaign=726`、`batch=WP12S10`、`reclassified_from=PARTIAL`、`classification`、`register`、`register_section`。
- 追加行 `ops=0`、`failures=[]`：本波未上板、未执行任何 CLI 操作。

### 5.2 latest-by-id 复算（追加后）

- 物理行 1177；唯一 Gate 1135；latest-by-id PARTIAL **60**（= inventory §2.1 的 60 个 A 类 id，程序化逐一比对通过）。
- 状态分布（latest-by-id）：`{"D": 3, "DIFF": 9, "DIFF-V": 95, "E": 100, "FAIL": 8, "FAIL-STAB": 3, "H": 248, "N": 24, "P": 127, "PARTIAL": 60, "PARTIAL-by-design": 9, "PASS": 424, "X": 25}`。
- 37 个改判 Gate 的 latest 行与状态见下表（含物理行号）。

| # | Gate | 追加后 latest 物理行 | latest status | 分类 |
|---:|---|---:|---|---|
| 1 | `IT-SW-01` | 1141 | DIFF-V | b1 |
| 2 | `TC-CERTIFICATE-ACME-RENEW` | 1142 | E | b2 |
| 3 | `TC-CMR-CLIENT` | 1143 | DIFF-V | b1 |
| 4 | `TC-CMR-CLIENT-FORGET` | 1144 | DIFF-V | b1 |
| 5 | `TC-CMR-CLIENT-PAIR` | 1145 | DIFF-V | b1 |
| 6 | `TC-CMR-CLIENT-PUSH-BUTTON` | 1146 | DIFF-V | b1 |
| 7 | `TC-INTERFACE-PPP-CLIENT` | 1147 | H | b1 |
| 8 | `TC-INTERFACE-PPP-CLIENT-AT-CHAT` | 1148 | H | b1 |
| 9 | `TC-INTERFACE-PPP-CLIENT-FIRMWARE-UPGRADE` | 1149 | H | b1 |
| 10 | `TC-INTERFACE-PPP-CLIENT-INFO` | 1150 | H | b1 |
| 11 | `TC-INTERFACE-PPP-CLIENT-MONITOR` | 1151 | H | b1 |
| 12 | `TC-INTERFACE-PPP-CLIENT-SCAN` | 1152 | H | b1 |
| 13 | `TC-INTERFACE-PPP-SERVER` | 1153 | H | b1 |
| 14 | `TC-INTERFACE-PPP-SERVER-MONITOR` | 1154 | H | b1 |
| 15 | `TC-INTERFACE-WIREGUARD-PEERS-SHOW-CLIENT-CONFIG` | 1155 | PARTIAL-by-design | b3 |
| 16 | `TC-INTERFACE-WIREGUARD-WG-EXPORT` | 1156 | PARTIAL-by-design | b3 |
| 17 | `TC-INTERFACE-WIREGUARD-WG-IMPORT` | 1157 | PARTIAL-by-design | b3 |
| 18 | `TC-IP-DHCP-SERVER-SETUP` | 1158 | N | b1 |
| 19 | `TC-MPLS-TRAFFIC-ENG-FLOW` | 1159 | N | b1 |
| 20 | `TC-ROOT-CMR` | 1160 | DIFF-V | b1 |
| 21 | `TC-ROOT-TERMINAL` | 1161 | N | b1 |
| 22 | `TC-ROUTING-BGP` | 1162 | N | b1 |
| 23 | `TC-ROUTING-BGP-SESSION-DUMP-SAVED-ADVERTISEMENTS` | 1163 | E | b2 |
| 24 | `TC-ROUTING-FILTER-FILTER-WIZARD` | 1164 | N | b1 |
| 25 | `TC-ROUTING-ISIS-INTERFACE` | 1165 | N | b1 |
| 26 | `TC-ROUTING-RPKI-RPKI-CHECK` | 1166 | E | b2 |
| 27 | `TC-ROUTING-RPKI-RPKI-QUERY` | 1167 | E | b2 |
| 28 | `TC-TOOL-FLOOD-PING` | 1168 | PARTIAL-by-design | b1 |
| 29 | `TC-TOOL-PING-SPEED` | 1169 | PARTIAL-by-design | b1 |
| 30 | `TC-TOOL-TRAFFIC-GENERATOR-INJECT` | 1170 | PARTIAL-by-design | b1 |
| 31 | `TC-TOOL-TRAFFIC-GENERATOR-PACKET-TEMPLATE` | 1171 | N | b1 |
| 32 | `TC-TOOL-TRAFFIC-GENERATOR-QUICK` | 1172 | PARTIAL-by-design | b1 |
| 33 | `TC-TOOL-TRAFFIC-GENERATOR-START` | 1173 | PARTIAL-by-design | b1 |
| 34 | `TC-TOOL-TRAFFIC-GENERATOR-STATS-LATENCY-DISTRIBUTION` | 1174 | PARTIAL-by-design | b1 |
| 35 | `IT-QOS-01` | 1175 | PASS | superseded |
| 36 | `IT-VPN-01` | 1176 | PASS | superseded |
| 37 | `TC-CERTIFICATE-ISSUED-REVOKE` | 1177 | PASS | superseded |

### 5.3 剩余 PARTIAL 清单（60 行，A 类 RE-RUN）

与 inventory §2.1 完全一致（程序化比对）：`IT-BR-01`, `IT-BR-02`, `IT-DHCP-01`, `IT-IPV6-01`, `IT-MPLS-01`, `IT-RT-01`, `TC-CERTIFICATE-CREATE-CERTIFICATE-REQUEST`, `TC-CERTIFICATE-CRL-FLUSH`, `TC-CERTIFICATE-ENABLE-SSL-CERTIFICATE`, `TC-CERTIFICATE-EXPORT-CERTIFICATE`, `TC-CERTIFICATE-IMPORT`, `TC-CERTIFICATE-SCEP-RENEW`, `TC-CERTIFICATE-SCEP-SERVER`, `TC-CERTIFICATE-SCEP-SERVER-RA`, `TC-CERTIFICATE-SCEP-SERVER-RA-RENEW`, `TC-CERTIFICATE-SCEP-SERVER-REQUESTS-GRANT`, `TC-CERTIFICATE-SIGN-CERTIFICATE-REQUEST`, `TC-INTERFACE-BONDING-MONITOR`, `TC-INTERFACE-BONDING-MONITOR-SLAVES`, `TC-INTERFACE-BRIDGE-MONITOR`, `TC-INTERFACE-BRIDGE-MSTI-MONITOR`, `TC-INTERFACE-DOT1X-CLIENT`, `TC-INTERFACE-ETHERNET-RESET-MAC-ADDRESS`, `TC-INTERFACE-L2TP-CLIENT-MONITOR`, `TC-INTERFACE-L2TP-SERVER-MONITOR`, `TC-INTERFACE-MACSEC-MONITOR`, `TC-INTERFACE-MESH`, `TC-INTERFACE-MESH-PORT`, `TC-INTERFACE-MESH-TRACEROUTE`, `TC-INTERFACE-OVPN-CLIENT`, `TC-INTERFACE-OVPN-CLIENT-IMPORT-OVPN-CONFIGURATION`, `TC-INTERFACE-OVPN-CLIENT-MONITOR`, `TC-INTERFACE-OVPN-SERVER-MONITOR`, `TC-INTERFACE-OVPN-SERVER-SERVER-EXPORT-CLIENT-CONFIGURATION`, `TC-INTERFACE-PPPOE-CLIENT-MONITOR`, `TC-INTERFACE-PPPOE-SERVER-MONITOR`, `TC-INTERFACE-PPTP-CLIENT-MONITOR`, `TC-INTERFACE-PPTP-SERVER-MONITOR`, `TC-INTERFACE-SSTP-CLIENT-MONITOR`, `TC-INTERFACE-SSTP-SERVER-MONITOR`, `TC-IP-SSH-IMPORT-HOST-KEY`, `TC-IP-SSH-REGENERATE-HOST-KEY`, `TC-ROOT-QUIT`, `TC-ROUTING-BFD-CONFIGURATION`, `TC-ROUTING-BGP-VPN`, `TC-ROUTING-FILTER-TEST-AS-PATH-REGEXP`, `TC-ROUTING-STATS-PROCESS-KILL`, `TC-SYSTEM-BACKUP-LOAD`, `TC-SYSTEM-CHECK-INSTALLATION`, `TC-SYSTEM-DASHBOARD-SETTINGS`, `TC-SYSTEM-DASHBOARD-SHOW`, `TC-SYSTEM-SCRIPT-ENVIRONMENT`, `TC-SYSTEM-SSH`, `TC-SYSTEM-SSH-EXEC`, `TC-SYSTEM-SUP-OUTPUT`, `TC-SYSTEM-TELNET`, `TC-TASK-NEXT`, `TC-TOOL-TRAFFIC-GENERATOR-INJECT-PCAP`, `TC-USER-SSH-KEYS-IMPORT`, `TC-USER-SSH-KEYS-PRIVATE-IMPORT`。

---

## 6. 证据引用与哈希

| 文件 | SHA-256（本波复核） |
|---|---|
| `/home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod/realdevice_merge/staging/wp12/partial_closure/wp12s10_partial_inventory.md` | `067365e644bd8f0506004f51e6b7ad6c1ac8bfb404964fc263fa87be14b34935` |
| `/home/free/xg-040g-md/fwdfast_rea/work/cli_test_726/results.jsonl` | `72c5106678386ab062f99127cf71e2851971093897566f8e12e76e40c9357c8c` |
| `/home/free/xg-040g-md/fwdfast_rea/work/cli_test_726/B1_REPORT.md` | `287efa03fe12907c9ec9ea27b0df0751f6be3bef1a1720aebc8d03a4a9e8aa56` |
| `/home/free/xg-040g-md/fwdfast_rea/work/cli_test_726/B2_REPORT.md` | `85aeaed8e652844cc011ae7cd50dc71ecaa24cea9b11d01a5a8d3a19e74c94e3` |
| `/home/free/xg-040g-md/fwdfast_rea/work/cli_test_726/B3C1_REPORT.md` | `51a18cbe6d656184b201efc3722953d5c9952670911a0c72c5fbdd3c3a3f3cce` |
| `/home/free/xg-040g-md/fwdfast_rea/work/cli_test_726/B3C2_REPORT.md` | `090119e3c5872533447011254db4028bd8c37298406ef6ee5d370aebd2e758c8` |
| `/home/free/xg-040g-md/fwdfast_rea/work/cli_test_726/B4_REPORT.md` | `02d9a761be2f14283717e188733f376dc8d25580355b7dec0f0b263362c49a03` |
| `/home/free/xg-040g-md/fwdfast_rea/work/cli_test_726/evidence/IT-AAA-01/transcript.txt` | `fe9d45930421b618a9e069a374469fd9ebf50320593bfe89d516ca943ee4264e` |
| `/home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod/realdevice_merge/staging/wp12/switch/wp12e_switch_submenus_rea.md` | `ae40ae711ed8deafef23c1f67363c90d8f37aca3619792d4592c63365ad55629` |
| `/home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod/realdevice_merge/staging/wp12/switch/mem_evidence/08_full_record_tree.txt` | `3212f73216e8e264784ff23d919e79c4e28ebdf84f0a322b3fd4f164d3c85b95` |
| `/home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod/realdevice_merge/staging/wp12/b7_evidence/07_switch_triage_cite.txt` | `e199b134ed2257629fd49e7c3137dd199cebf33341c81e34e18bd275fe43763c` |
| `/home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod/realdevice_merge/staging/wp12/partial_closure/rea_wg/wg_strings_search.json` | `5d9cda4ed1c6194ecdc2a1f1360d16c24ed60f511932f6af6505228212985cc2` |
| `/home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod/realdevice_merge/staging/wp12/partial_closure/rea_wg/xref_privatekey_prefix.json` | `9b69a6457fb4f319ab2db9a7ae3b6750cb87b5c3ef25d4cbcf0512939d8c0142` |
| `/home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod/realdevice_merge/staging/wp12/partial_closure/rea_wg/xref_privatekey_placeholder.json` | `0333b764f4555e02d3301a45cb6f998b4586c9d9b1682992cd00c3514f1906fd` |

REA 函数级证据（官方 `net`，SHA-256 `fc7ab1e5a2ac23ad363a9239bd15ca71440932f12adda264653d894be9029c95`，Ghidra 12.2）：

| 函数（地址） | 角色 | 关键事实 | 实际语料行 |
|---|---|---|---|
| `FUN_000df344` @ `0xdf344` | `wg-export` / `show-client-config` 处理 | 导出分支写 `[Interface]`/`ListenPort`/`PrivateKey = `+接口私钥，再逐 peer 写 `[Peer]`；param_4==4 分支调用 `FUN_000dd2f0` 并返回 conf/qr | `0xdf344.c:100-150`、`:44-77` |
| `FUN_000dd2f0` @ `0xdd2f0` | 客户端配置文本生成 | 私钥为空→固定占位 `AAAA…AEA=`；私钥已配置→真实私钥 | `0xdd2f0.c:52/55`（inventory 原引 440-460，执行时校正） |
| `FUN_000deffc` @ `0xdeffc` | `wg-import` 处理 | 需 `config-file` 或 `config-string`，否则 `need either config-file or config-string` | `0xdeffc.c:47`（inventory 原引 605-650，执行时校正） |
| `FUN_000d77b4` @ `0xd77b4` | WireGuard 配置解析器 | 识别 `ListenPort`/`PrivateKey` 等键 | `0xd77b4.c:141/145`（inventory 原引 342-350，执行时校正） |

---

## 7. 不声称与遗留

- 本波**零上板**：只做服务器侧台账追加与文档登记；不声称任何 B 类功能已在板上重新验收。
- 除 C 类三行（基于既有板级/IT 证据补注 PASS）外，不把任何 B 类改判写成 PASS；`PARTIAL-by-design` 是设计性保留，不是修复。
- 剩余 60 个 A 类 PARTIAL 仍为真实缺口/测试覆盖缺口，由板级波次按 S-7 五步与 S-10 重跑闭环；本册不替板级波次背书。
- inventory 中三个函数文件的引用行号与实际语料不符（见 §3.1 校正），函数级事实经复核不变；按 R-10 记录，不修改 inventory 原文。
- 不声称未来版本（7.27+、其它架构/交换机家族）仍适用本册结论。
