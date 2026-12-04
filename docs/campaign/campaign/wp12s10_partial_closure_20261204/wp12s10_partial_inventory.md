# wp12 S-10 PARTIAL 项全量清点、分类与逐行处置（验收记录）

- 文档 ID：`WP12-S10-PARTIAL-INVENTORY-20261204`
- 生成日期：2026-12-04（服务器 ax3lab 本地时间，CST）
- 角色：S-10 常设指令（用户 2026-12-04：“重跑 PARTIAL 项闭环，任何未知的问题，先用 REA 进行分析确认，不得靠猜”）的**盘点/分类/处置**交付；本文件不执行板上重跑（板卡由另一波次持有），只给出逐行闭环路径与正式改判文本。
- 基线：内核 `6.18.60 #140`；官方用户态 RouterOS `7.26beta7`（build 2026-11-19）；验收台账 `$C/results.jsonl`。
- 只读声明：未修改 `results.jsonl`/`results.csv`/`B*_REPORT.md`/`P_REGISTER`/`KNOWN_GAPS`/任何既有证据；所有新增内容只写入 `$S/partial_closure/`。未上板、未碰 relay/串口/`/srv/tftp`、未 git、未写 flash。
- REA 合规：ARM ELF 分析全部在服务器端 REA（Ghidra 12.2）完成；本文件引用的伪代码来自既有 `decompile_all` 语料（target sha256 `fc7ab1e5…`）与本轮新增的 `rea search` 证据（`$S/partial_closure/rea_wg/`），未使用裸 objdump/readelf 作分析。
- 路径简写：`$C=/home/free/xg-040g-md/fwdfast_rea/work/cli_test_726`；`$C2=$C/campaign_closeout_20261201`；`$S=/home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod/realdevice_merge/staging/wp12`；`$R=/home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod`；`$P=/home/free/xg-040g-md/fwdfast_rea/work/pseudocode_user/nova__bin__net`。

---

## 0. 结论速览

| 项 | 数值 |
|---|---:|
| 台账物理行数 | 1140 |
| 唯一 Gate（latest-by-id 去重后） | 1135 |
| 原始 PARTIAL 行数 | 98 |
| **latest-by-id = PARTIAL（本清单对象）** | **97** |
| A 类 RE-RUN | **60** |
| B 类 RECLASSIFY（b1 官方行为/平台不适用 27；b2 环境受限 4；b3 安全/私钥 3） | **34** |
| C 类 SUPERSEDED | **3** |
| 未分类-待证 | **0** |

**关键判定：**

1. 权威台账的 latest-by-id 口径经 `$C2/reaggregation_20261201.json` 复核：`PASS 421 / PARTIAL 97 / FAIL-STAB 3`；FINAL 报告快照的 `PASS 419 / PARTIAL 96 / FAIL-STAB 6` 是发布时旧账，差额完全由 WP10/WP11 追加的复跑行解释（`IT-BR-03` FAIL-STAB→PASS、`IT-VPN-01` FAIL-STAB→PARTIAL、`TC-QUEUE-SIMPLE` FAIL-STAB→PASS；`IT-BR-01` 为同状态 PARTIAL 复跑，即 96→97 的 +1）。本清单以 **97** 为准。
2. 3 个 C 类行（`IT-QOS-01`、`IT-VPN-01`、`TC-CERTIFICATE-ISSUED-REVOKE`）的底层行为已被后续板级/IT 证据关闭，只是台账未回填；建议按 S-10 补注 PASS/改判，不改写任何原始行。
3. 3 个 WireGuard C-action 行（`WG-EXPORT`、`WG-IMPORT`、`PEERS-SHOW-CLIENT-CONFIG`）经服务器端 REA 函数级复核：官方 `net` 在私钥已配置时**确实把真实私钥写入导出/客户端配置**（见 §3）；因此按 R-10/PON R10 不执行导出是**设计性 PARTIAL**，正式改判文本见 §3.2–§3.4。
4. 无“未分类-待证”行；但 §4 列出 3 项残留下不确定性（不影响本表分类）。

---

## 1. 口径、数据源与分类定义

### 1.1 latest-by-id 复算

对 `$C/results.jsonl` 逐行解析（1-based 物理行号），同一 `id` 取**最后出现的物理行**（与 `reaggregation_20261201.json` 的 `merge_rule` 一致：latest `time` per id；ties resolved to later physical line；本文件中 4 个重复 id 的物理顺序与时间顺序一致）。结果：1140 行 / 1135 唯一 id / 原始 PARTIAL 98 / latest PARTIAL 97。4 个重复 id 的明细与 `reaggregation_20261201.json` 的 `duplicate_ids` 完全一致（`IT-BR-01` 两条均 PARTIAL；`IT-BR-03` FAIL-STAB→PASS；`IT-VPN-01` FAIL-STAB→PARTIAL；`TC-QUEUE-SIMPLE` FAIL-STAB→FAIL-STAB→PASS）。

### 1.2 分类定义（本清单使用）

| 类 | 含义 | 闭环动作 |
|---|---|---|
| **A（RE-RUN）** | 真实缺口/测试覆盖缺口；当前基线或补齐本地前置后重跑可 PASS，或可暴露可修缺陷 | 按 S-7 五步重跑；缺陷走 S-1 豁免格式修复；前置条件写在“处置建议”列 |
| **B（RECLASSIFY）** | PARTIAL 反映官方 RouterOS 行为/平台特性，而非我方缺陷；以 REA 或板级证据正式改判 | b1 官方行为/平台不适用；b2 环境受限（官方同环境同样不可完成）；b3 安全/私钥按设计不执行。改判保留原行，只追加注记 |
| **C（SUPERSEDED）** | 后续波次已关闭底层行为/已由后续 IT 执行并验证，台账行未更新 | 补注后续证据与 PASS/改判，不改写历史行 |

### 1.3 证据层级

| 层级 | 本文件使用 |
|---|---|
| L1 官方二进制 REA | 官方 `net` sha256 `fc7ab1e5…` 的 Ghidra 伪代码与字符串；本轮 `rea search` 证据 `$S/partial_closure/rea_wg/` |
| L1 官方数据文件 | console `.mem`（`77810ccc…`）结构树与 schema；rootfs `bndl/` 包清单 |
| L2 板级执行证据 | `$S/board9…board16/` 报告、`$S/BOARD_BOOT_LEDGER.md`、`$C/evidence/IT-*/`、`$C/evidence/TC-*/` |
| L3 战役登记册 | `$C2/KNOWN_GAPS_REGISTRY_20261201.md`、`P_REGISTER_20261201.md`、`reaggregation_20261201.json`、WP10/WP11 复跑行 |

### 1.4 引用哈希（服务器端重算，2026-12-04）

| 文件 | SHA-256 |
|---|---|
| `$C/results.jsonl` | `48c10eff346430a666402b6f71a776c6df083ddc6c0a7b0929bf4be57beb7c50` |
| `$C2/reaggregation_20261201.json` | `49a60563edd7c7cbf648780638d5f954a97de3457ba07f8b5851cf7b5db49add` |
| `$C2/KNOWN_GAPS_REGISTRY_20261201.md` | `9a4859ebe54f0999dfdb8d3b3e6a42197c4e2efabde1f157f16bf752434987ff` |
| `$S/AGENT_RULES.md`（含 S-10） | `327ed0dc878611d9896dbf9ef9a7432da8e94e9406c6ca62d21afd032d2a69a2` |
| `$S/switch/mem_evidence/08_full_record_tree.txt` | `3212f73216e8e264784ff23d919e79c4e28ebdf84f0a322b3fd4f164d3c85b95` |
| `$S/switch/wp12e_switch_submenus_rea.md` | `ae40ae711ed8deafef23c1f67363c90d8f37aca3619792d4592c63365ad55629` |
| 官方 `net` | `fc7ab1e5a2ac23ad363a9239bd15ca71440932f12adda264653d894be9029c95` |
| 官方 console `.mem` | `77810cccfd0b19d0a9d3e808de12cf4d2096296185898d178613968bd542f7e2` |
| `B1/B2/B3C1/B3C2/B4_REPORT.md` | `287efa03…` / `85aeaed8…` / `51a18cbe…` / `090119e3…` / `02d9a761…`（全文见 §6） |

---

## 2. 全量 PARTIAL 表（97 行）

> 台账行号 = `$C/results.jsonl` 的 1-based 物理行号（latest-by-id 选中的那一行）。记录原因列为台账 `note` 原文（表格内换行以空格替代）。

### 2.1 A 类 — RE-RUN（60 行）

| # | Gate | 路径 / 动作 | 台账行 | 来源战役/批次 · 最后状态时间 | 记录原因（台账原文） | 证据（文件:行/§） | 处置建议 |
|---:|---|---|---:|---|---|---|---|
| 1 | `IT-BR-01` | IT-BR-01 / IT | 1139 | 726 / B4 IT→WP10 · 2026-11-29 13:25:30 | WP10 fresh-boot spot-check on kernel #132 / WP10b: plain br-test lan2/lan3 data path matches the B4 baseline - board->peer 1/1 then 3/3, peer warm-up 1/1, peer 3-ping burst 0/3 (pre-existing bridge RX burst defect); board alive, no oops, cleanup empty. | $C/results.jsonl:1139; $C/B4_REPORT.md §2 #3; S-10=$S/AGENT_RULES.md:646-654; 后续证据 $S/board9_wp12d/wp12_board9_wp12d_report.md:28 (G7 PASS)、$S/board10_gsw_matrix/wp12_board10_gsw_matrix_report.md §3/§4/§9（T1/T2 PASS，E3 no-op 地址绕过） | 按 S-10 首项重跑：当前 #140 上重建 lan2/lan3 双口桥，复核 peer→board 突发 0/3 是否已被 F1/F2 修复；vlan-filtering 场景按 board10 E3（no-op 重下发）取证，并 REA net 地址状态机后决定是否修复。 |
| 2 | `IT-BR-02` | IT-BR-02 / IT | 1119 | 726 / B4 IT · 2026-11-29 11:40:21 | learn=no/yes, horizon, static FDB and port attributes verified with real peer traffic on the plain bridge. frame-types/ingress-filtering accepted but their data path needs vlan-filtering, which is blocked by the compat bridge-address limitation (same as IT-BR-01); register-level PSC/PCR/ATU evidence referenced from Phase 3 D4/D5/E9/E10/C7 | $C/results.jsonl:1119; $C/B4_REPORT.md §2 #4; S-10=$S/AGENT_RULES.md:646-654; 后续证据 $S/board10_gsw_matrix/...report.md §4（T2 带标签 VLAN100 双向 PASS，E3 绕过）、§9 | 按 S-10 重跑 frame-types/ingress-filtering 数据面：先完成 IT-BR-01 的 vlan-filtering 地址闭环，再测 tagged VLAN 入/出向与过滤计数。 |
| 3 | `IT-DHCP-01` | IT-DHCP-01 / IT | 1125 | 726 / B4 IT · 2026-11-29 11:29:32 | DHCP server/pool/network/lease objects + DNS static + NTP client config verified; real OpenWrt udhcpc attempt got no lease (board dhcp daemon does not pick up the CLI config in this compat), recorded as a data-plane limitation; relay config-level, relay end-to-end E | $C/results.jsonl:1125; $C/B4_REPORT.md §2 #10、§5.1(7); $C2/KNOWN_GAPS_REGISTRY_20261201.md §10 第5行; $S/b7_evidence/08_env_limited_cite.txt | 真实缺陷复跑：定位 dhcp daemon 不消费 CLI 配置的交付链（net→daemon），修复后以 OpenWrt udhcpc 重测 lease/续租/relay；修复走 S-7 五步。 |
| 4 | `IT-IPV6-01` | IT-IPV6-01 / IT | 1127 | 726 / B4 IT · 2026-11-29 11:35:38 | IPv6 address/ND/DHCPv6/pool/route/firewall objects accepted; real peer ping6 and remote-prefix FIB attempts recorded 0/3 due to the compat blackhole-only IPv6 route mirroring (no connected prefix route); firewall input rule present. Limitation recorded | $C/results.jsonl:1127; $C/B4_REPORT.md §2 #12、§5.1(3); $C2/KNOWN_GAPS_REGISTRY_20261201.md §10 第4行; $S/b7_evidence/08_env_limited_cite.txt | 真实缺陷复跑：为 compat kroute 增加 IPv6 connected/prefix 路由自愈（对齐官方 route 发布语义），重测 peer ping6 与远程前缀 FIB。 |
| 5 | `IT-MPLS-01` | IT-MPLS-01 / IT | 1129 | 726 / B4 IT · 2026-11-29 11:13:13 | MPLS interface/LDP/local+remote mapping/forwarding-table objects accepted and cleaned; LDP neighbor + label forwarding E (no LDP peer); mpls_fp sysfs WARN watch item | $C/results.jsonl:1129; $C/B4_REPORT.md §2 #14; $C/B3C1_REPORT.md §Stability（mpls_fp sysfs WARN） | 复跑并修缺陷：先消除 mpls_fp `duplicate /kernel/fp_mpls_counter` WARN；再以 LDP 对端（或两实例）验证邻居/标签转发。 |
| 6 | `IT-RT-01` | IT-RT-01 / IT | 1126 | 726 / B4 IT · 2026-11-29 11:37:20 | Static FIB to a real peer loopback: initial 3/3 (batch2 fresh boot), peer-side withdrawal 0/2; recovery/reruns limited by the one-shot ros.kroute route and RouterOS blackhole route mirroring (recorded). OSPF/BGP objects accepted; neighbor/session data plane E (no QEMU/OSPF/BGP peer) | $C/results.jsonl:1126; $C/B4_REPORT.md §2 #11、§5.1(2); 后续机制证据 $S/board13_wp12g/wp12_board13_wp12g_report.md:19-26（F1/F2 后 route publisher 真路由、无 blackhole） | 复跑：当前 #140 已含 F1/F2（接受 RTNH_F_NO_OFFLOAD/NHA_SOME_DST；WG 设备路由已证），需重跑确认静态路由/撤销是否同样受益；仍不通过则定位 route publisher 与 ros.kroute 一次性限制。 |
| 7 | `TC-CERTIFICATE-CREATE-CERTIFICATE-REQUEST` | /certificate/create-certificate-request / C | 819 | 726 / B3C2 · 2026-11-29 08:57:35 | 命令交互式生成 CSR（模板/口令）；自动化不安全，记录 PARTIAL | $C/results.jsonl:819; $C/B3C2_REPORT.md §PARTIAL; 后续前置已具备 $C/evidence/IT-AAA-01/transcript.txt（本地 CA 签发链） | 复跑：以 IT-AAA-01 验证过的本地 CA/模板为前置，按参数生成 CSR（口令/模板用一次性值），校验 CSR 文件后清理。 |
| 8 | `TC-CERTIFICATE-CRL-FLUSH` | /certificate/crl/flush / C | 822 | 726 / B3C2 · 2026-11-29 08:57:48 | flush 为交互式确认（自动化回答 No），无 CRL 条目；记录 PARTIAL | $C/results.jsonl:822; $C/B3C2_REPORT.md §PARTIAL; IT-AAA-01 已产生 revoked 证书（$C/evidence/IT-AAA-01/transcript.txt） | 复跑：在 IT-AAA-01 可复现的 revoked 证书场景执行 crl flush（交互确认按安全策略回答），观察 CRL 状态与幂等性。 |
| 9 | `TC-CERTIFICATE-ENABLE-SSL-CERTIFICATE` | /certificate/enable-ssl-certificate / C | 823 | 726 / B3C2 · 2026-11-29 08:57:52 | 需要已签名证书并会切换 www 证书；记录 PARTIAL | $C/results.jsonl:823; $C/B3C2_REPORT.md §PARTIAL; IT-AAA-01 已具备 signed cert 链 | 复跑：用一次性 signed cert 切换 www 证书，验证后恢复原证书；记录切换前后 www TLS 状态。 |
| 10 | `TC-CERTIFICATE-EXPORT-CERTIFICATE` | /certificate/export-certificate / C | 824 | 726 / B3C2 · 2026-11-29 09:04:21 | template certificates are not exportable ('Templates are not exportable!'); tolerated and recorded PARTIAL; a real export needs a full signing chain \| tolerated: export-certificate tc-ca file=tc-ca-export => failure: Templates are not exportable! | $C/results.jsonl:824; $C/B3C2_REPORT.md §Re-runs（模板不可导出）；IT-AAA-01 已生成 signed cert | 复跑：对 signed（非 template）证书执行 export-certificate，校验导出文件链/指纹后删除；模板负向对照保留。 |
| 11 | `TC-CERTIFICATE-IMPORT` | /certificate/import / C | 825 | 726 / B3C2 · 2026-11-29 08:58:00 | 需要外部证书文件；记录 PARTIAL | $C/results.jsonl:825; $C/B3C2_REPORT.md §PARTIAL; IT-AAA-01 可生成可导出的证书文件 | 复跑：先生成/导出一次性证书文件，再执行 import（文件路径，不把私钥写入命令/证据），校验导入计数后清理。 |
| 12 | `TC-CERTIFICATE-SCEP-RENEW` | /certificate/scep-renew / C | 827 | 726 / B3C2 · 2026-11-29 08:58:08 | 需要 SCEP 服务器/证书；记录 PARTIAL | $C/results.jsonl:827; $C/B3C2_REPORT.md §PARTIAL | 复跑：先按 SCEP-SERVER/RA 链在板内建立本地 SCEP 服务与证书，再执行 renew；若无法本地闭环则按 b2 转 E。 |
| 13 | `TC-CERTIFICATE-SCEP-SERVER` | /certificate/scep-server / A | 828 | 726 / B3C2 · 2026-11-29 08:58:12 | 需要已签名 CA（当前只能创建模板），只读验证 | $C/results.jsonl:828; $C/B3C2_REPORT.md §PARTIAL; IT-AAA-01 signed CA 前置已证 | 复跑：以 IT-AAA-01 的本地 signed CA 为前置执行 scep-server add，校验 CA/服务状态后清理。 |
| 14 | `TC-CERTIFICATE-SCEP-SERVER-RA` | /certificate/scep-server/ra / A | 830 | 726 / B3C2 · 2026-11-29 08:58:19 | 需要已签名 CA/服务器；记录 PARTIAL | $C/results.jsonl:830; $C/B3C2_REPORT.md §PARTIAL | 复跑：在 SCEP-SERVER 建立后添加 RA，校验 RA 证书/状态。 |
| 15 | `TC-CERTIFICATE-SCEP-SERVER-RA-RENEW` | /certificate/scep-server/ra/renew / C | 833 | 726 / B3C2 · 2026-11-29 08:58:31 | 无 RA 实例；记录 PARTIAL | $C/results.jsonl:833; $C/B3C2_REPORT.md §PARTIAL | 复跑：在 RA 实例存在后续期，校验新旧证书序列号/有效期。 |
| 16 | `TC-CERTIFICATE-SCEP-SERVER-REQUESTS-GRANT` | /certificate/scep-server/requests/grant / C | 834 | 726 / B3C2 · 2026-11-29 08:58:35 | 无 SCEP 请求；记录 PARTIAL | $C/results.jsonl:834; $C/B3C2_REPORT.md §PARTIAL | 复跑：构造本地 SCEP 请求后执行 grant，校验请求状态与签发结果。 |
| 17 | `TC-CERTIFICATE-SIGN-CERTIFICATE-REQUEST` | /certificate/sign-certificate-request / C | 837 | 726 / B3C2 · 2026-11-29 08:58:53 | 需要 CSR 文件；记录 PARTIAL | $C/results.jsonl:837; $C/B3C2_REPORT.md §PARTIAL; IT-AAA-01 本地 CA 签发现状 | 复跑：先用 create-certificate-request 生成 CSR 文件，再以本地 CA sign-certificate-request 签发并校验。 |
| 18 | `TC-INTERFACE-BONDING-MONITOR` | /interface/bonding/monitor / R | 96 | 726 / B3C1 · 2026-11-29 07:54:38 | monitor needs a live instance; none can be created safely for this protocol in B3C1; parent table read-only | $C/results.jsonl:96; $C/B3C1_REPORT.md §PARTIAL; WP9C bonding add/remove 已 PASS（$C/B3C2_REPORT.md §New-vs-known） | 复跑：创建一次性 bond 实例后执行 monitor（once），读取 slave/聚合状态后删除。 |
| 19 | `TC-INTERFACE-BONDING-MONITOR-SLAVES` | /interface/bonding/monitor-slaves / C | 97 | 726 / B3C1 · 2026-11-29 07:37:34 | 无 bonding 对象；且 bonding 有重启缺陷，记录 PARTIAL | $C/results.jsonl:97; $C/B3C1_REPORT.md §PARTIAL; WP9C bonding PASS | 复跑：bond 实例 + monitor-slaves 有界运行（Ctrl-C），校验 slave 列表/计数。 |
| 20 | `TC-INTERFACE-BRIDGE-MONITOR` | /interface/bridge/monitor / R | 77 | 726 / B1 · 2026-11-29 05:22:36 | bridge monitor once (2s) | $C/results.jsonl:77; $C/evidence/TC-INTERFACE-BRIDGE-MONITOR/transcript.txt（已输出 state/mac/bridge-id/port-count，命令本身成功）; $C/B1_REPORT.md §PARTIAL | 复跑：transcript 显示命令已成功输出 state/mac/bridge-id/port-count；先核对原 PARTIAL 判定口径（疑为口径问题，待证），重跑 once 并断言桥状态字段。 |
| 21 | `TC-INTERFACE-BRIDGE-MSTI-MONITOR` | /interface/bridge/msti/monitor / - | 87 | 726 / B1 · 2026-11-29 05:30:31 | MSTI monitor once (2s) | $C/results.jsonl:87; $C/evidence/TC-INTERFACE-BRIDGE-MSTI-MONITOR/transcript.txt（已输出 state/identifier/bridge-id）; $C/B1_REPORT.md §PARTIAL | 复跑：修正判定标准并核对 applicability（记录为 N、transcript 为 Y），重跑 MSTI monitor once。 |
| 22 | `TC-INTERFACE-DOT1X-CLIENT` | /interface/dot1x/client / A | 157 | 726 / B3C1 · 2026-11-29 07:42:35 | eap-methods 参数语法与手册不符（进入表单）；记录 PARTIAL | $C/results.jsonl:157; $C/B3C1_REPORT.md §PARTIAL（eap-methods 语法与手册不符，进入表单） | 复跑：按 7.26 手册正确 eap-methods 语法以参数形式 add，或脚本化表单；校验 dot1x client 对象后清理。 |
| 23 | `TC-INTERFACE-ETHERNET-RESET-MAC-ADDRESS` | /interface/ethernet/reset-mac-address / C | 19 | 726 / B3C1 · 2026-11-29 07:37:13 | 会改写端口 MAC；为避免影响实验室拓扑，记录为 PARTIAL | $C/results.jsonl:19; $C/B3C1_REPORT.md §PARTIAL（会改写端口 MAC） | 复跑：选非管理口（lan2）执行 reset-mac-address，先记录原 MAC，测试后恢复；lan4 不参与。 |
| 24 | `TC-INTERFACE-L2TP-CLIENT-MONITOR` | /interface/l2tp-client/monitor / R | 132 | 726 / B3C1 · 2026-11-29 07:55:36 | monitor needs a live instance; none can be created safely for this protocol in B3C1; parent table read-only | $C/results.jsonl:120/122/132/134/137/139/142/144; $C/B3C1_REPORT.md §PARTIAL（13 monitor 行） | 复跑：先创建对应协议的配置实例（add 已在同批 PASS），再执行 monitor once；有界运行并清理。 |
| 25 | `TC-INTERFACE-L2TP-SERVER-MONITOR` | /interface/l2tp-server/monitor / R | 134 | 726 / B3C1 · 2026-11-29 07:55:40 | monitor needs a live instance; none can be created safely for this protocol in B3C1; parent table read-only | $C/results.jsonl:120/122/132/134/137/139/142/144; $C/B3C1_REPORT.md §PARTIAL（13 monitor 行） | 复跑：先创建对应协议的配置实例（add 已在同批 PASS），再执行 monitor once；有界运行并清理。 |
| 26 | `TC-INTERFACE-MACSEC-MONITOR` | /interface/macsec/monitor / R | 181 | 726 / B3C1 · 2026-11-29 07:42:55 | macsec monitor 参数语法不匹配；记录 PARTIAL | $C/results.jsonl:181; $C/B3C1_REPORT.md §PARTIAL（参数语法不匹配；无 running mate 时 ;;; Internal error） | 复跑：先按正确参数语法与一对 macsec 端口建立 running mate，再执行 monitor once；若官方在无 mate 时固定 Internal error，则按 b1 改判并留 transcript。 |
| 27 | `TC-INTERFACE-MESH` | /interface/mesh / A | 146 | 726 / B3C1 · 2026-11-29 07:41:50 | mesh add 进入交互式/挂起；记录 PARTIAL | $C/results.jsonl:146/148/149; $C/B3C1_REPORT.md §PARTIAL（mesh add 进入交互式/挂起；需要 mesh 实例） | 复跑：以完整参数（mesh id/port）脚本化创建 mesh 实例，再测 port/traceroute；若 add 必须交互则用 pty 脚本并保证清理。 |
| 28 | `TC-INTERFACE-MESH-PORT` | /interface/mesh/port / A | 148 | 726 / B3C1 · 2026-11-29 07:41:57 | 需要 mesh 实例（不可稳定创建）；记录 PARTIAL | $C/results.jsonl:146/148/149; $C/B3C1_REPORT.md §PARTIAL（mesh add 进入交互式/挂起；需要 mesh 实例） | 复跑：以完整参数（mesh id/port）脚本化创建 mesh 实例，再测 port/traceroute；若 add 必须交互则用 pty 脚本并保证清理。 |
| 29 | `TC-INTERFACE-MESH-TRACEROUTE` | /interface/mesh/traceroute / C | 149 | 726 / B3C1 · 2026-11-29 07:42:01 | 需要 mesh 实例；记录 PARTIAL | $C/results.jsonl:146/148/149; $C/B3C1_REPORT.md §PARTIAL（mesh add 进入交互式/挂起；需要 mesh 实例） | 复跑：以完整参数（mesh id/port）脚本化创建 mesh 实例，再测 port/traceroute；若 add 必须交互则用 pty 脚本并保证清理。 |
| 30 | `TC-INTERFACE-OVPN-CLIENT` | /interface/ovpn-client / A | 118 | 726 / B3C1 · 2026-11-29 07:39:48 | 7.23.8 add 进入交互式表单；记录 PARTIAL | $C/results.jsonl:118/119/124; $C/B3C1_REPORT.md §PARTIAL（add 进入交互式表单；需 .ovpn 文件/导出上下文） | 复跑：用一次性自签 OVPN 配置与 .ovpn 文件创建 client/server，执行 import/export-client-configuration，校验文件后清理。 |
| 31 | `TC-INTERFACE-OVPN-CLIENT-IMPORT-OVPN-CONFIGURATION` | /interface/ovpn-client/import-ovpn-configuration / C | 119 | 726 / B3C1 · 2026-11-29 07:39:52 | 需要 .ovpn 配置文件；记录 PARTIAL | $C/results.jsonl:118/119/124; $C/B3C1_REPORT.md §PARTIAL（add 进入交互式表单；需 .ovpn 文件/导出上下文） | 复跑：用一次性自签 OVPN 配置与 .ovpn 文件创建 client/server，执行 import/export-client-configuration，校验文件后清理。 |
| 32 | `TC-INTERFACE-OVPN-CLIENT-MONITOR` | /interface/ovpn-client/monitor / R | 120 | 726 / B3C1 · 2026-11-29 07:55:20 | monitor needs a live instance; none can be created safely for this protocol in B3C1; parent table read-only | $C/results.jsonl:120/122/132/134/137/139/142/144; $C/B3C1_REPORT.md §PARTIAL（13 monitor 行） | 复跑：先创建对应协议的配置实例（add 已在同批 PASS），再执行 monitor once；有界运行并清理。 |
| 33 | `TC-INTERFACE-OVPN-SERVER-MONITOR` | /interface/ovpn-server/monitor / R | 122 | 726 / B3C1 · 2026-11-29 07:55:24 | monitor needs a live instance; none can be created safely for this protocol in B3C1; parent table read-only | $C/results.jsonl:120/122/132/134/137/139/142/144; $C/B3C1_REPORT.md §PARTIAL（13 monitor 行） | 复跑：先创建对应协议的配置实例（add 已在同批 PASS），再执行 monitor once；有界运行并清理。 |
| 34 | `TC-INTERFACE-OVPN-SERVER-SERVER-EXPORT-CLIENT-CONFIGURATION` | /interface/ovpn-server/server/export-client-configuration / C | 124 | 726 / B3C1 · 2026-11-29 07:40:12 | 需要客户端配置导出上下文；记录 PARTIAL | $C/results.jsonl:118/119/124; $C/B3C1_REPORT.md §PARTIAL（add 进入交互式表单；需 .ovpn 文件/导出上下文） | 复跑：用一次性自签 OVPN 配置与 .ovpn 文件创建 client/server，执行 import/export-client-configuration，校验文件后清理。 |
| 35 | `TC-INTERFACE-PPPOE-CLIENT-MONITOR` | /interface/pppoe-client/monitor / R | 126 | 726 / B3C1 · 2026-11-29 07:55:28 | monitor needs a live instance; none can be created safely for this protocol in B3C1; parent table read-only | $C/results.jsonl:126/129; $C/B3C1_REPORT.md §PARTIAL; PPPoE 会话/服务器已后续 PASS：$S/board15_wp12i/wp12_board19_wp12i_report.md:104、$S/board16_wp12n/wp12n_board22_report.md:18/49 | 复跑：用 KG-05 已验证的 PPPoE client/server 会话作活实例，执行 monitor once，校验 session/速率计数。 |
| 36 | `TC-INTERFACE-PPPOE-SERVER-MONITOR` | /interface/pppoe-server/monitor / R | 129 | 726 / B3C1 · 2026-11-29 07:55:32 | monitor needs a live instance; none can be created safely for this protocol in B3C1; parent table read-only | $C/results.jsonl:126/129; $C/B3C1_REPORT.md §PARTIAL; PPPoE 会话/服务器已后续 PASS：$S/board15_wp12i/wp12_board19_wp12i_report.md:104、$S/board16_wp12n/wp12n_board22_report.md:18/49 | 复跑：用 KG-05 已验证的 PPPoE client/server 会话作活实例，执行 monitor once，校验 session/速率计数。 |
| 37 | `TC-INTERFACE-PPTP-CLIENT-MONITOR` | /interface/pptp-client/monitor / R | 137 | 726 / B3C1 · 2026-11-29 07:55:44 | monitor needs a live instance; none can be created safely for this protocol in B3C1; parent table read-only | $C/results.jsonl:120/122/132/134/137/139/142/144; $C/B3C1_REPORT.md §PARTIAL（13 monitor 行） | 复跑：先创建对应协议的配置实例（add 已在同批 PASS），再执行 monitor once；有界运行并清理。 |
| 38 | `TC-INTERFACE-PPTP-SERVER-MONITOR` | /interface/pptp-server/monitor / R | 139 | 726 / B3C1 · 2026-11-29 07:55:48 | monitor needs a live instance; none can be created safely for this protocol in B3C1; parent table read-only | $C/results.jsonl:120/122/132/134/137/139/142/144; $C/B3C1_REPORT.md §PARTIAL（13 monitor 行） | 复跑：先创建对应协议的配置实例（add 已在同批 PASS），再执行 monitor once；有界运行并清理。 |
| 39 | `TC-INTERFACE-SSTP-CLIENT-MONITOR` | /interface/sstp-client/monitor / R | 142 | 726 / B3C1 · 2026-11-29 07:55:52 | monitor needs a live instance; none can be created safely for this protocol in B3C1; parent table read-only | $C/results.jsonl:120/122/132/134/137/139/142/144; $C/B3C1_REPORT.md §PARTIAL（13 monitor 行） | 复跑：先创建对应协议的配置实例（add 已在同批 PASS），再执行 monitor once；有界运行并清理。 |
| 40 | `TC-INTERFACE-SSTP-SERVER-MONITOR` | /interface/sstp-server/monitor / R | 144 | 726 / B3C1 · 2026-11-29 07:55:56 | monitor needs a live instance; none can be created safely for this protocol in B3C1; parent table read-only | $C/results.jsonl:120/122/132/134/137/139/142/144; $C/B3C1_REPORT.md §PARTIAL（13 monitor 行） | 复跑：先创建对应协议的配置实例（add 已在同批 PASS），再执行 monitor once；有界运行并清理。 |
| 41 | `TC-IP-SSH-IMPORT-HOST-KEY` | /ip/ssh/import-host-key / C | 451 | 726 / B2 · 2026-11-29 06:44:52 | host-key write not executed (safety); command existence probed via unknown-parameter rejection \| command existence verified; write not executed | $C/results.jsonl:451/453; $C/B2_REPORT.md §PARTIAL（host-key 写入未执行；7.23.8 baseline PASS） | 复跑：RAM-only 下导入一次性 host key / regenerate，验证 SSH 主机密钥变化与登录恢复；测试后重启恢复，不写 flash。 |
| 42 | `TC-IP-SSH-REGENERATE-HOST-KEY` | /ip/ssh/regenerate-host-key / C | 453 | 726 / B2 · 2026-11-29 06:44:57 | host-key write not executed (safety); command existence probed via unknown-parameter rejection \| command existence verified; write not executed | $C/results.jsonl:451/453; $C/B2_REPORT.md §PARTIAL（host-key 写入未执行；7.23.8 baseline PASS） | 复跑：RAM-only 下导入一次性 host key / regenerate，验证 SSH 主机密钥变化与登录恢复；测试后重启恢复，不写 flash。 |
| 43 | `TC-ROOT-QUIT` | /quit / C | 7 | 726 / B3C1 · 2026-11-29 07:36:18 | quit 会关闭当前会话；命令存在性已预检，记录 PARTIAL | $C/results.jsonl:7; $C/B3C1_REPORT.md §PARTIAL（quit 关闭会话） | 复跑：在一次性次级 SSH 会话执行 /quit，验证会话关闭与主会话不受影响。 |
| 44 | `TC-ROUTING-BFD-CONFIGURATION` | /routing/bfd/configuration / A | 522 | 726 / B3C1 · 2026-11-29 07:44:46 | BFD configuration 条目需要 keyring 对象，只读验证 | $C/results.jsonl:522; $C/B3C1_REPORT.md §PARTIAL（配置条目需要 keyring 对象） | 复跑：先创建 keyring 对象，再 add BFD configuration，校验条目后清理。 |
| 45 | `TC-ROUTING-BGP-VPN` | /routing/bgp/vpn / - | 532 | 726 / B1 · 2026-11-29 05:42:27 | VPN config-level; 'main vrf not suitable for export' expected without VRF kernel support | $C/results.jsonl:532; $C/B1_REPORT.md §PARTIAL（main vrf not suitable for export，no NET_VRF）; 后续 VRF 支持：$C2/KNOWN_GAPS_REGISTRY_20261201.md §4.3、$S/board12_wp12f/wp12_board12_wp12f_report.md:23（G4 VRF PASS，#138） | 复跑：当前 #138+ 已开 CONFIG_NET_VRF，重建 VRF 后重测 BGP VPN 导出/导入与路由表可见性；同步复核 applicability（N→Y）。 |
| 46 | `TC-ROUTING-FILTER-TEST-AS-PATH-REGEXP` | /routing/filter/test-as-path-regexp / C | 549 | 726 / B3C1 · 2026-11-29 07:48:10 | 需要 AS-PATH 输入，命令参数为对象；记录 PARTIAL | $C/results.jsonl:549; $C/B3C1_REPORT.md §PARTIAL（需 AS-PATH 输入，参数为对象） | 复跑：创建一次性 routing filter 对象/提供 AS-PATH 输入，执行 test-as-path-regexp 并校验匹配结果。 |
| 47 | `TC-ROUTING-STATS-PROCESS-KILL` | /routing/stats/process/kill / C | 601 | 726 / B3C1 · 2026-11-29 07:52:23 | 需要进程 id；记录 PARTIAL | $C/results.jsonl:601; $C/B3C1_REPORT.md §PARTIAL（需进程 id） | 复跑：启动一次性 routing stats 进程，取其 id 后 kill，校验进程终止与统计清理。 |
| 48 | `TC-SYSTEM-BACKUP-LOAD` | /system/backup/load / C | 668 | 726 / B3C2 · 2026-11-29 08:50:20 | 备份恢复会覆盖当前配置，安全约束下不执行 | $C/results.jsonl:668; $C/B3C2_REPORT.md §PARTIAL（备份恢复会覆盖配置） | 复跑：生成当前空配置备份文件，load 后校验恢复结果与 export diff；RAM-only，测试后恢复基线。 |
| 49 | `TC-SYSTEM-CHECK-INSTALLATION` | /system/check-installation / C | 688 | 726 / B3C2 · 2026-11-29 08:50:57 | 命令长时间无输出/交互，自动化不安全；记录为 PARTIAL | $C/results.jsonl:688; $C/B3C2_REPORT.md §PARTIAL（长时间无输出/交互） | 复跑：以更长超时（如 120 s）有界执行并留存输出/退出码；若确为交互式则记录并转 b1。 |
| 50 | `TC-SYSTEM-DASHBOARD-SETTINGS` | /system/dashboard/settings / R | 689 | 726 / B3C2 · 2026-11-29 08:51:01 | dashboard settings read-only | $C/results.jsonl:689; $C/B3C2_REPORT.md §PARTIAL（read-only） | 复跑：执行 dashboard settings print，校验字段与默认值。 |
| 51 | `TC-SYSTEM-DASHBOARD-SHOW` | /system/dashboard/show / R | 690 | 726 / B3C2 · 2026-11-29 08:51:32 | dashboard show is read-only output \| tolerated: show => timeout waiting for prompt after '/system/dashboard/show'; tail=b'8.9kbps \r\n\r | $C/results.jsonl:690; $C/B3C2_REPORT.md §PARTIAL（show 为连续输出，超时） | 复跑：有界运行 dashboard show（2 s 后 Ctrl-C），校验输出帧与退出行为。 |
| 52 | `TC-SYSTEM-SCRIPT-ENVIRONMENT` | /system/script/environment / A | 632 | 726 / B3C2 · 2026-11-29 08:49:07 | 7.23.8 环境变量由脚本运行时写入；CLI add/set 不可用，只读验证 | $C/results.jsonl:632; $C/B3C2_REPORT.md §PARTIAL（环境变量由脚本运行时写入；CLI add/set 不可用）; 官方 schema：$S/switch/mem_evidence/08_full_record_tree.txt:5370-5384（有 set/remove/edit/get/print，无 add） | 复跑：用脚本写入环境变量后以 set/print/get 验证（原 action=A 改为 set/print）；校验 read-only/add 缺失的官方结构。 |
| 53 | `TC-SYSTEM-SSH` | /system/ssh / C | 685 | 726 / B3C2 · 2026-11-29 08:50:45 | 为 SSH 客户端命令，需目标主机；仅记录命令存在 | $C/results.jsonl:685/714/686; $C/B3C2_REPORT.md §PARTIAL（客户端命令，需目标主机） | 复跑：以 ax3lab 为一次性目标主机（SSH/Telnet 服务），执行 ssh/ssh-exec/telnet 命令并校验返回；不写入凭据。 |
| 54 | `TC-SYSTEM-SSH-EXEC` | /system/ssh-exec / C | 714 | 726 / B3C2 · 2026-11-29 08:52:33 | 远程执行命令，需目标主机；仅记录存在 | $C/results.jsonl:685/714/686; $C/B3C2_REPORT.md §PARTIAL（客户端命令，需目标主机） | 复跑：以 ax3lab 为一次性目标主机（SSH/Telnet 服务），执行 ssh/ssh-exec/telnet 命令并校验返回；不写入凭据。 |
| 55 | `TC-SYSTEM-SUP-OUTPUT` | /system/sup-output / C | 715 | 726 / B3C2 · 2026-11-29 08:52:37 | 连续分页/监控输出，自动化不安全；记录为 PARTIAL | $C/results.jsonl:715; $C/B3C2_REPORT.md §PARTIAL（连续分页输出） | 复跑：有界运行 sup-output（数秒后 Ctrl-C），校验分页/输出行为。 |
| 56 | `TC-SYSTEM-TELNET` | /system/telnet / C | 686 | 726 / B3C2 · 2026-11-29 08:50:49 | 为 Telnet 客户端命令，需目标主机；仅记录命令存在 | $C/results.jsonl:685/714/686; $C/B3C2_REPORT.md §PARTIAL（客户端命令，需目标主机） | 复跑：以 ax3lab 为一次性目标主机（SSH/Telnet 服务），执行 ssh/ssh-exec/telnet 命令并校验返回；不写入凭据。 |
| 57 | `TC-TASK-NEXT` | /task/next / C | 860 | 726 / B3C2 · 2026-11-29 08:59:59 | task next 进入次级任务提示符；自动化不安全，记录 PARTIAL | $C/results.jsonl:860; $C/B3C2_REPORT.md §PARTIAL（进入次级任务提示符） | 复跑：脚本化进入 task next 次级提示符并退出，校验 task 状态；自动化用 pty。 |
| 58 | `TC-TOOL-TRAFFIC-GENERATOR-INJECT-PCAP` | /tool/traffic-generator/inject-pcap / - | 774 | 726 / B1 · 2026-11-29 05:46:23 | no pcap input; inject-pcap not executable in this environment \| tolerated: inject-pcap interface=lan2 pcap-file=tc-none.pcap => input does not match any value of pcap-file | $C/results.jsonl:774; $C/B1_REPORT.md §PARTIAL（无 pcap 输入） | 复跑：生成一次性 pcap 文件后执行 inject-pcap，观察是否 device-mode 拒绝；若拒绝则并入 device-mode b1 组。 |
| 59 | `TC-USER-SSH-KEYS-IMPORT` | /user/ssh-keys/import / C | 809 | 726 / B3C2 · 2026-11-29 08:56:02 | 需要外部密钥文件，且涉及私钥导入；记录为 PARTIAL | $C/results.jsonl:809; $C/B3C2_REPORT.md §PARTIAL（需外部密钥文件） | 复跑：用一次性公钥文件执行 ssh-keys import，校验 key 列表/指纹后删除。 |
| 60 | `TC-USER-SSH-KEYS-PRIVATE-IMPORT` | /user/ssh-keys/private/import / C | 811 | 726 / B3C2 · 2026-11-29 08:56:09 | 需要外部密钥文件，且涉及私钥导入；记录为 PARTIAL | $C/results.jsonl:811; $C/B3C2_REPORT.md §PARTIAL（涉及私钥导入） | 复跑：用板上临时生成的私钥文件（private-key-file 参数，密钥不入命令/证据）执行 private import，校验后删除文件与 key；全程脱敏。 |

### 2.2 B 类 — RECLASSIFY（34 行）

| # | Gate | 路径 / 动作 | 台账行 | 来源战役/批次 · 最后状态时间 | 记录原因（台账原文） | 子类 | 证据（文件:行/§） | 正式处置/建议 |
|---:|---|---|---:|---|---|---|---|---|
| 1 | `IT-SW-01` | IT-SW-01 / IT | 1117 | 726 / B4 IT · 2026-11-29 10:03:24 | Native switch1 (MediaTek-MT7531AE) with lan2/3/4 + switch1-cpu enumerated; advanced vlan/host/stats/FDB/acl/l3hw/isolation submenus absent -> DIFF-V inside the IT (40 DIFF-V class) | b1 官方行为/平台不适用 | $C/results.jsonl:1117; $C2/KNOWN_GAPS_REGISTRY_20261201.md §5.1-§5.3 (KG-04 CLOSED：REAL=0，IA-MUSIC 21 + IA-PROV 17，RETEST 2 已关闭，parity DIFF 2); $S/switch/wp12e_switch_submenus_rea.md §0/§4.4（FUN_0006874c variant 39、FUN_0007b140 variant 9、MediatekSwitchOps 位图 {2,6,0x0e}）; $S/b7_evidence/07_switch_triage_cite.txt | RECLASSIFY：40 项为官方 MediaTek 剖面不挂载的 Music/CRS 菜单并集，非我方缺口；IT-SW-01 由 PARTIAL 正式改判为“官方行为差异/平台不适用”，引用 wp12e REA 与 Boot #8 复测。 |
| 2 | `TC-CERTIFICATE-ACME-RENEW` | /certificate/acme-renew / C | 813 | 726 / B3C2 · 2026-11-29 08:56:38 | ACME renew needs an ACME server; error tolerated \| tolerated: acme-renew => numbers: | b2 环境受限（官方同环境同样不可完成） | $C/results.jsonl:813; $C/B3C2_REPORT.md §PARTIAL; $S/switch/mem_evidence/08_full_record_tree.txt（acme-renew 记录存在） | RECLASSIFY：无 ACME 服务/外网，官方同环境同样无法续期；正式转 E（环境受限），待实验室部署 ACME 后再跑。 |
| 3 | `TC-CMR-CLIENT` | /cmr/client / R | 879 | 726 / B3C2 · 2026-11-29 09:00:36 | CMR client settings read-only (print shows enabled:no); no pairing executed | b1 官方行为/平台不适用 | $C/results.jsonl:875/879/880/881/882; $C/B3C2_REPORT.md §DIFF-V/PARTIAL; $C2/KNOWN_GAPS_REGISTRY_20261201.md §10 第3行（7.26beta7 bundle 无 cmr 包，只暴露 /cmr 与 /cmr/client，不排期）; 官方 rootfs 清点：/home/free/.../rootfs/bndl 仅 advanced-tools/dhcp/hotspot/ipv6/ppp/security/wifi，无 cmr；$S/switch/mem_evidence/08_full_record_tree.txt:126（schema 仅 root/client） | RECLASSIFY：官方 7.26beta7 bundle 不含 cmr 包，配对/忘记/按钮操作无后端可执行；与其余 27 个 CMR 子项一致，正式转 DIFF-V/E（平台不适用），不排期。 |
| 4 | `TC-CMR-CLIENT-FORGET` | /cmr/client/forget / R | 880 | 726 / B3C2 · 2026-11-29 09:00:40 | CMR client command help probe (action R; command not executed) | b1 官方行为/平台不适用 | $C/results.jsonl:875/879/880/881/882; $C/B3C2_REPORT.md §DIFF-V/PARTIAL; $C2/KNOWN_GAPS_REGISTRY_20261201.md §10 第3行（7.26beta7 bundle 无 cmr 包，只暴露 /cmr 与 /cmr/client，不排期）; 官方 rootfs 清点：/home/free/.../rootfs/bndl 仅 advanced-tools/dhcp/hotspot/ipv6/ppp/security/wifi，无 cmr；$S/switch/mem_evidence/08_full_record_tree.txt:126（schema 仅 root/client） | RECLASSIFY：官方 7.26beta7 bundle 不含 cmr 包，配对/忘记/按钮操作无后端可执行；与其余 27 个 CMR 子项一致，正式转 DIFF-V/E（平台不适用），不排期。 |
| 5 | `TC-CMR-CLIENT-PAIR` | /cmr/client/pair / R | 881 | 726 / B3C2 · 2026-11-29 09:00:44 | CMR client command help probe (action R; command not executed) | b1 官方行为/平台不适用 | $C/results.jsonl:875/879/880/881/882; $C/B3C2_REPORT.md §DIFF-V/PARTIAL; $C2/KNOWN_GAPS_REGISTRY_20261201.md §10 第3行（7.26beta7 bundle 无 cmr 包，只暴露 /cmr 与 /cmr/client，不排期）; 官方 rootfs 清点：/home/free/.../rootfs/bndl 仅 advanced-tools/dhcp/hotspot/ipv6/ppp/security/wifi，无 cmr；$S/switch/mem_evidence/08_full_record_tree.txt:126（schema 仅 root/client） | RECLASSIFY：官方 7.26beta7 bundle 不含 cmr 包，配对/忘记/按钮操作无后端可执行；与其余 27 个 CMR 子项一致，正式转 DIFF-V/E（平台不适用），不排期。 |
| 6 | `TC-CMR-CLIENT-PUSH-BUTTON` | /cmr/client/push-button / R | 882 | 726 / B3C2 · 2026-11-29 09:00:48 | CMR client command help probe (action R; command not executed) | b1 官方行为/平台不适用 | $C/results.jsonl:875/879/880/881/882; $C/B3C2_REPORT.md §DIFF-V/PARTIAL; $C2/KNOWN_GAPS_REGISTRY_20261201.md §10 第3行（7.26beta7 bundle 无 cmr 包，只暴露 /cmr 与 /cmr/client，不排期）; 官方 rootfs 清点：/home/free/.../rootfs/bndl 仅 advanced-tools/dhcp/hotspot/ipv6/ppp/security/wifi，无 cmr；$S/switch/mem_evidence/08_full_record_tree.txt:126（schema 仅 root/client） | RECLASSIFY：官方 7.26beta7 bundle 不含 cmr 包，配对/忘记/按钮操作无后端可执行；与其余 27 个 CMR 子项一致，正式转 DIFF-V/E（平台不适用），不排期。 |
| 7 | `TC-INTERFACE-PPP-CLIENT` | /interface/ppp-client / A | 185 | 726 / B3C1 · 2026-11-29 07:43:16 | 无 PPP 调制解调器实例，只读 | b1 官方行为/平台不适用 | $C/results.jsonl:185/186/187/188/189/190/191/192; $C/B3C1_REPORT.md §PARTIAL（无 PPP 调制解调器实例）; $C/B1_REPORT.md §Live interface map（无串口/Modem 设备） | RECLASSIFY：本板无 PPP 串口/调制解调器硬件，官方同硬件同样无法创建实例；正式转 H（硬件缺失），待接入 modem 后再启用 Y。 |
| 8 | `TC-INTERFACE-PPP-CLIENT-AT-CHAT` | /interface/ppp-client/at-chat / C | 186 | 726 / B3C1 · 2026-11-29 07:43:19 | 需要 PPP 客户端实例（无调制解调器）；记录 PARTIAL | b1 官方行为/平台不适用 | $C/results.jsonl:185/186/187/188/189/190/191/192; $C/B3C1_REPORT.md §PARTIAL（无 PPP 调制解调器实例）; $C/B1_REPORT.md §Live interface map（无串口/Modem 设备） | RECLASSIFY：本板无 PPP 串口/调制解调器硬件，官方同硬件同样无法创建实例；正式转 H（硬件缺失），待接入 modem 后再启用 Y。 |
| 9 | `TC-INTERFACE-PPP-CLIENT-FIRMWARE-UPGRADE` | /interface/ppp-client/firmware-upgrade / C | 187 | 726 / B3C1 · 2026-11-29 07:43:23 | 需要 PPP 客户端实例（无调制解调器）；记录 PARTIAL | b1 官方行为/平台不适用 | $C/results.jsonl:185/186/187/188/189/190/191/192; $C/B3C1_REPORT.md §PARTIAL（无 PPP 调制解调器实例）; $C/B1_REPORT.md §Live interface map（无串口/Modem 设备） | RECLASSIFY：本板无 PPP 串口/调制解调器硬件，官方同硬件同样无法创建实例；正式转 H（硬件缺失），待接入 modem 后再启用 Y。 |
| 10 | `TC-INTERFACE-PPP-CLIENT-INFO` | /interface/ppp-client/info / C | 188 | 726 / B3C1 · 2026-11-29 07:43:27 | 需要 PPP 客户端实例（无调制解调器）；记录 PARTIAL | b1 官方行为/平台不适用 | $C/results.jsonl:185/186/187/188/189/190/191/192; $C/B3C1_REPORT.md §PARTIAL（无 PPP 调制解调器实例）; $C/B1_REPORT.md §Live interface map（无串口/Modem 设备） | RECLASSIFY：本板无 PPP 串口/调制解调器硬件，官方同硬件同样无法创建实例；正式转 H（硬件缺失），待接入 modem 后再启用 Y。 |
| 11 | `TC-INTERFACE-PPP-CLIENT-MONITOR` | /interface/ppp-client/monitor / R | 189 | 726 / B3C1 · 2026-11-29 07:56:00 | monitor needs a live instance; none can be created safely for this protocol in B3C1; parent table read-only | b1 官方行为/平台不适用 | $C/results.jsonl:185/186/187/188/189/190/191/192; $C/B3C1_REPORT.md §PARTIAL（无 PPP 调制解调器实例）; $C/B1_REPORT.md §Live interface map（无串口/Modem 设备） | RECLASSIFY：本板无 PPP 串口/调制解调器硬件，官方同硬件同样无法创建实例；正式转 H（硬件缺失），待接入 modem 后再启用 Y。 |
| 12 | `TC-INTERFACE-PPP-CLIENT-SCAN` | /interface/ppp-client/scan / C | 190 | 726 / B3C1 · 2026-11-29 07:43:35 | 需要 PPP 客户端实例（无调制解调器）；记录 PARTIAL | b1 官方行为/平台不适用 | $C/results.jsonl:185/186/187/188/189/190/191/192; $C/B3C1_REPORT.md §PARTIAL（无 PPP 调制解调器实例）; $C/B1_REPORT.md §Live interface map（无串口/Modem 设备） | RECLASSIFY：本板无 PPP 串口/调制解调器硬件，官方同硬件同样无法创建实例；正式转 H（硬件缺失），待接入 modem 后再启用 Y。 |
| 13 | `TC-INTERFACE-PPP-SERVER` | /interface/ppp-server / A | 191 | 726 / B3C1 · 2026-11-29 07:43:39 | 无 PPP 调制解调器实例，只读 | b1 官方行为/平台不适用 | $C/results.jsonl:185/186/187/188/189/190/191/192; $C/B3C1_REPORT.md §PARTIAL（无 PPP 调制解调器实例）; $C/B1_REPORT.md §Live interface map（无串口/Modem 设备） | RECLASSIFY：本板无 PPP 串口/调制解调器硬件，官方同硬件同样无法创建实例；正式转 H（硬件缺失），待接入 modem 后再启用 Y。 |
| 14 | `TC-INTERFACE-PPP-SERVER-MONITOR` | /interface/ppp-server/monitor / R | 192 | 726 / B3C1 · 2026-11-29 07:56:04 | monitor needs a live instance; none can be created safely for this protocol in B3C1; parent table read-only | b1 官方行为/平台不适用 | $C/results.jsonl:185/186/187/188/189/190/191/192; $C/B3C1_REPORT.md §PARTIAL（无 PPP 调制解调器实例）; $C/B1_REPORT.md §Live interface map（无串口/Modem 设备） | RECLASSIFY：本板无 PPP 串口/调制解调器硬件，官方同硬件同样无法创建实例；正式转 H（硬件缺失），待接入 modem 后再启用 Y。 |
| 15 | `TC-INTERFACE-WIREGUARD-PEERS-SHOW-CLIENT-CONFIG` | /interface/wireguard/peers/show-client-config / C | 103 | 726 / B3C1 · 2026-11-29 07:37:59 | 需要客户端配置对象/文件；记录 PARTIAL | b3 安全/私钥按设计不执行 | $C/results.jsonl:103; $C/evidence/TC-INTERFACE-WIREGUARD-PEERS-SHOW-CLIENT-CONFIG/transcript.txt（仅预检）; REA 伪代码 FUN_000df344 @0xdf344 的 param_4==4 分支（peer 客户端配置）：0xdf344.c:44-77；配置生成 FUN_000dd2f0 @0xdd2f0：私钥为空时写固定占位 `PrivateKey = AAAA…AEA=`，私钥已设时写 `PrivateKey = ` + 真实私钥：0xdd2f0.c:440-460；REA 字符串清单 $S/partial_closure/rea_wg/wg_strings_search.json; .mem schema $S/switch/mem_evidence/08_full_record_tree.txt:2315; Boot #6 公钥一致 $S/board11_wp12e/wp12_board11_wp12e_report.md:32/140-144 | RECLASSIFY（PARTIAL-by-design）：REA 证明官方 show-client-config 生成客户端 conf/qr；peer 私钥已配置时按设计输出真实私钥（未配置时才输出固定占位）。执行会把私钥写入证据，按 R-10 不执行；正式改判为“官方行为已证、安全不执行”。 |
| 16 | `TC-INTERFACE-WIREGUARD-WG-EXPORT` | /interface/wireguard/wg-export / C | 101 | 726 / B3C1 · 2026-11-29 07:37:51 | wg-export 输出含私钥；按安全约束不导出，记录 PARTIAL | b3 安全/私钥按设计不执行 | $C/results.jsonl:101; $C/evidence/TC-INTERFACE-WIREGUARD-WG-EXPORT/transcript.txt（仅 __tcprobe__ 预检，未执行）; REA 伪代码 FUN_000df344 @0xdf344（wg-export 分支：0x3f9=file、0xfe0001=interface；ofstream 写 `[Interface]`、`ListenPort =`、`PrivateKey = ` + 接口私钥，随后逐 peer 写 `[Peer]`）：/home/free/xg-040g-md/fwdfast_rea/work/pseudocode_user/nova__bin__net/functions/0xdf344.c:104-145；语料索引 target_sha256=fc7ab1e5…；REA 字符串清单 $S/partial_closure/rea_wg/wg_strings_search.json; genl 私钥路径 $S/wg/wp12d_wg_genl_rea.md §3.3（device SET 构造器 0xd45a4 的 attr3=32B 私钥；family 解析 0xd4398）; Boot #6 公钥一致 $S/board11_wp12e/wp12_board11_wp12e_report.md:32/140-144 | RECLASSIFY（PARTIAL-by-design）：REA 证明官方 wg-export 按设计把接口私钥写入导出文件；R-10/PON R10 禁止私钥材料进入证据/仓库，故不执行导出。正式登记为“官方行为已证、安全不执行”，移出待闭环清单。 |
| 17 | `TC-INTERFACE-WIREGUARD-WG-IMPORT` | /interface/wireguard/wg-import / C | 102 | 726 / B3C1 · 2026-11-29 07:37:55 | 需要外部 wg 配置；记录 PARTIAL | b3 安全/私钥按设计不执行 | $C/results.jsonl:102; $C/evidence/TC-INTERFACE-WIREGUARD-WG-IMPORT/transcript.txt（仅预检）; REA 伪代码 FUN_000deffc @0xdeffc（wg-import：0x3f9 config-file / 0x403 config-string；错误串 "need either config-file or config-string"）：/home/free/xg-040g-md/fwdfast_rea/work/pseudocode_user/nova__bin__net/functions/0xdeffc.c:605-650；解析器 FUN_000d77b4 @0xd77b4 识别 `PrivateKey`/`ListenPort`：0xd77b4.c:342-350；板级 $S/board8_wg_lan23/10_wg_import_try/result.json（创建 wg1、listen-port 13235 生效）; genl 闭合 $C2/KNOWN_GAPS_REGISTRY_20261201.md §7.1; Boot #6 公钥一致 $S/board11_wp12e/wp12_board11_wp12e_report.md:32/140-144 | RECLASSIFY（PARTIAL-by-design）：REA 证明官方 wg-import 解析 config-file/config-string 并应用 PrivateKey/ListenPort；板级已证对象层生效，私钥应用链由 KG-06 genl 闭合与 Boot #6 公钥一致佐证。完整导入会把私钥带入证据，按 R-10 不执行；正式改判为“功能已证、私钥材料豁免”。 |
| 18 | `TC-IP-DHCP-SERVER-SETUP` | /ip/dhcp-server/setup / C | 319 | 726 / B2 · 2026-11-29 06:42:19 | 交互式向导，自动化不可安全执行；记录为 PARTIAL | b1 官方行为/平台不适用 | $C/results.jsonl:319; $C/B2_REPORT.md §PARTIAL（交互式向导，baseline PARTIAL） | RECLASSIFY：官方提供的交互式 setup 向导，非缺陷；正式登记为“官方交互式、自动化豁免”，如需覆盖则另立脚本化向导用例。 |
| 19 | `TC-MPLS-TRAFFIC-ENG-FLOW` | /mpls/traffic-eng/flow / - | 516 | 726 / B1 · 2026-11-29 05:41:03 | TE flow table read-only (RSVP not active in lab) | b1 官方行为/平台不适用 | $C/results.jsonl:516; $C/B1_REPORT.md §PARTIAL（read-only；RSVP not active for VRF） | RECLASSIFY：无 RSVP 会话时官方返回 `RSVP not active for VRF`，该表无数据面可测；正式转 N/E（实验室无 RSVP），保留 transcript。 |
| 20 | `TC-ROOT-CMR` | /cmr / R | 875 | 726 / B3C2 · 2026-11-29 09:00:20 | CMR root read-only (command-group root has no print; error tolerated); no CMR server paired \| tolerated: cmr print => bad command name print (line 1 column 6) | b1 官方行为/平台不适用 | $C/results.jsonl:875/879/880/881/882; $C/B3C2_REPORT.md §DIFF-V/PARTIAL; $C2/KNOWN_GAPS_REGISTRY_20261201.md §10 第3行（7.26beta7 bundle 无 cmr 包，只暴露 /cmr 与 /cmr/client，不排期）; 官方 rootfs 清点：/home/free/.../rootfs/bndl 仅 advanced-tools/dhcp/hotspot/ipv6/ppp/security/wifi，无 cmr；$S/switch/mem_evidence/08_full_record_tree.txt:126（schema 仅 root/client） | RECLASSIFY：官方 7.26beta7 bundle 不含 cmr 包，配对/忘记/按钮操作无后端可执行；与其余 27 个 CMR 子项一致，正式转 DIFF-V/E（平台不适用），不排期。 |
| 21 | `TC-ROOT-TERMINAL` | /root/terminal / A | 864 | 726 / B3C2 · 2026-11-29 09:00:16 | 7.23.8 /terminal 不是可打印菜单；命令存在性已预检，记录 PARTIAL | b1 官方行为/平台不适用 | $C/results.jsonl:864; $C/B3C2_REPORT.md §PARTIAL（7.23.8 不可打印）；官方 console schema：$S/switch/mem_evidence/08_full_record_tree.txt:5491-5504（terminal kids=6，已列 ask/cuu/el/inkey/style 等子命令，无自身 print/add） | RECLASSIFY：官方 /terminal 是命令组菜单而非可 add/print 对象；原 action=A 的判定口径不适用，正式改判（记录命令组存在性即可）。 |
| 22 | `TC-ROUTING-BGP` | /routing/bgp / A | 524 | 726 / B3C1 · 2026-11-29 07:44:54 | 该菜单只含子菜单（instance/template/connection），由各子用例覆盖 | b1 官方行为/平台不适用 | $C/results.jsonl:524; $C/B3C1_REPORT.md §PARTIAL（root 只含 instance/template/connection 子菜单）; 官方 console schema：$S/switch/mem_evidence/08_full_record_tree.txt:3836（bgp kids=10，无自身 add/print） | RECLASSIFY：官方 root 仅子菜单容器，具体行为由子用例覆盖（同批 BGP 子项均 PASS）；正式改判为“结构性子菜单容器”。 |
| 23 | `TC-ROUTING-BGP-SESSION-DUMP-SAVED-ADVERTISEMENTS` | /routing/bgp/session/dump-saved-advertisements / C | 534 | 726 / B3C1 · 2026-11-29 07:46:06 | no BGP session exists; dump command probed, error tolerated as PARTIAL \| tolerated: dump-saved-advertisements save-to=tc-bgp-adv.txt => numbers: | b2 环境受限（官方同环境同样不可完成） | $C/results.jsonl:534; $C/B3C1_REPORT.md §PARTIAL（无 BGP 会话；dump 探测返回空 numbers） | RECLASSIFY：无 BGP 会话/对端时官方同样只能输出空结果；正式转 E（需实验室 BGP 对端），待有会话后重跑。 |
| 24 | `TC-ROUTING-FILTER-FILTER-WIZARD` | /routing/filter/filter-wizard / C | 544 | 726 / B3C1 · 2026-11-29 07:47:49 | 交互式向导，自动化不安全；记录 PARTIAL | b1 官方行为/平台不适用 | $C/results.jsonl:544; $C/B3C1_REPORT.md §PARTIAL（交互式向导） | RECLASSIFY：官方交互式 filter wizard，非缺陷；登记为“官方交互式、自动化豁免”，如需覆盖另立脚本化用例。 |
| 25 | `TC-ROUTING-ISIS-INTERFACE` | /routing/isis/interface / A | 556 | 726 / B3C1 · 2026-11-29 07:49:00 | 7.23.8 ISIS interface 菜单无 add/remove（动态只读），记录 PARTIAL | b1 官方行为/平台不适用 | $C/results.jsonl:556; $C/B3C1_REPORT.md §PARTIAL（7.23.8 无 add/remove，动态只读）; 官方 console schema：$S/switch/mem_evidence/08_full_record_tree.txt:4238-4250（interface 仅 edit/find/get/print/reset/set/unset，无 add/remove） | RECLASSIFY：官方 ISIS interface 为实例派生的动态只读表；原 action=A 不适用，正式改判为“官方动态只读”。 |
| 26 | `TC-ROUTING-RPKI-RPKI-CHECK` | /routing/rpki/rpki-check / C | 591 | 726 / B3C1 · 2026-11-29 07:51:42 | 需要 RPKI 会话/前缀输入；记录 PARTIAL | b2 环境受限（官方同环境同样不可完成） | $C/results.jsonl:591/592; $C/B3C1_REPORT.md §PARTIAL（需 RPKI 会话/前缀输入） | RECLASSIFY：无 RPKI 验证器/会话时官方同样不可查询；正式转 E（需实验室 RPKI 服务），部署后重跑。 |
| 27 | `TC-ROUTING-RPKI-RPKI-QUERY` | /routing/rpki/rpki-query / C | 592 | 726 / B3C1 · 2026-11-29 07:51:46 | 需要 RPKI 会话/前缀输入；记录 PARTIAL | b2 环境受限（官方同环境同样不可完成） | $C/results.jsonl:591/592; $C/B3C1_REPORT.md §PARTIAL（需 RPKI 会话/前缀输入） | RECLASSIFY：无 RPKI 验证器/会话时官方同样不可查询；正式转 E（需实验室 RPKI 服务），部署后重跑。 |
| 28 | `TC-TOOL-FLOOD-PING` | /tool/flood-ping / C | 734 | 726 / B3C2 · 2026-11-29 08:52:53 | bounded 1s run; device-mode may deny it (actual recorded) \| tolerated: flood-ping address=192.0.2.1 duration=1s => failure: not allowed by device-mode | b1 官方行为/平台不适用 | $C/results.jsonl:734/748; $C/B3C2_REPORT.md §PARTIAL（device-mode denies，bounded 1 s）; /system/device-mode PASS（同批） | RECLASSIFY：官方 device-mode 安全限制拒绝该工具；正式登记为“官方安全策略、设计性 PARTIAL”，不启用 device-mode。 |
| 29 | `TC-TOOL-PING-SPEED` | /tool/ping-speed / C | 748 | 726 / B3C2 · 2026-11-29 08:53:47 | bounded 1s run; device-mode may deny it (actual recorded) \| tolerated: ping-speed address=192.168.50.112 duration=1s => failure: not allowed by device-mode | b1 官方行为/平台不适用 | $C/results.jsonl:734/748; $C/B3C2_REPORT.md §PARTIAL（device-mode denies，bounded 1 s）; /system/device-mode PASS（同批） | RECLASSIFY：官方 device-mode 安全限制拒绝该工具；正式登记为“官方安全策略、设计性 PARTIAL”，不启用 device-mode。 |
| 30 | `TC-TOOL-TRAFFIC-GENERATOR-INJECT` | /tool/traffic-generator/inject / - | 773 | 726 / B1 · 2026-11-29 05:43:57 | device-mode denies inject (security restriction) \| device-mode denial expected | b1 官方行为/平台不适用 | $C/results.jsonl:773/777/779; $C/B1_REPORT.md §PARTIAL（device-mode 拒绝 inject/quick/start） | RECLASSIFY：官方 device-mode 拒绝 traffic-generator 注入类操作；正式登记为“官方安全策略、设计性 PARTIAL”。 |
| 31 | `TC-TOOL-TRAFFIC-GENERATOR-PACKET-TEMPLATE` | /tool/traffic-generator/packet-template / - | 775 | 726 / B1 · 2026-11-29 05:44:03 | interactive form; no safe automated add | b1 官方行为/平台不适用 | $C/results.jsonl:775; $C/B1_REPORT.md §PARTIAL（交互式表单，无安全自动化 add） | RECLASSIFY：官方交互式 packet-template 编辑器，非缺陷；登记为“官方交互式、自动化豁免”。 |
| 32 | `TC-TOOL-TRAFFIC-GENERATOR-QUICK` | /tool/traffic-generator/quick / - | 777 | 726 / B1 · 2026-11-29 05:44:12 | quick refused by device-mode | b1 官方行为/平台不适用 | $C/results.jsonl:773/777/779; $C/B1_REPORT.md §PARTIAL（device-mode 拒绝 inject/quick/start） | RECLASSIFY：官方 device-mode 拒绝 traffic-generator 注入类操作；正式登记为“官方安全策略、设计性 PARTIAL”。 |
| 33 | `TC-TOOL-TRAFFIC-GENERATOR-START` | /tool/traffic-generator/start / - | 779 | 726 / B1 · 2026-11-29 05:44:26 | start refused by device-mode \| device-mode denial expected | b1 官方行为/平台不适用 | $C/results.jsonl:773/777/779; $C/B1_REPORT.md §PARTIAL（device-mode 拒绝 inject/quick/start） | RECLASSIFY：官方 device-mode 拒绝 traffic-generator 注入类操作；正式登记为“官方安全策略、设计性 PARTIAL”。 |
| 34 | `TC-TOOL-TRAFFIC-GENERATOR-STATS-LATENCY-DISTRIBUTION` | /tool/traffic-generator/stats/latency-distribution / - | 782 | 726 / B1 · 2026-11-29 05:45:09 | print hangs without samples \| tolerated: latency-distribution print => timeout waiting for prompt after '/tool/traffic-generator/stats/latency-distribu | b1 官方行为/平台不适用 | $C/results.jsonl:782; $C/B1_REPORT.md §PARTIAL（无样本时 print 挂起） | RECLASSIFY：无注入样本时官方 latency-distribution print 持续等待；在 device-mode 关闭注入的前提下不可产生样本，正式登记为设计性 PARTIAL。 |

### 2.3 C 类 — SUPERSEDED（3 行）

| # | Gate | 路径 / 动作 | 台账行 | 来源战役/批次 · 最后状态时间 | 记录原因（台账原文） | 证据（文件:行/§） | 处置建议 |
|---:|---|---|---:|---|---|---|---|
| 1 | `IT-QOS-01` | IT-QOS-01 / IT | 1124 | 726 / B4 IT · 2026-11-29 11:25:01 | queue type lifecycle + interface queue read verified. simple/tree add/remove is the guarded tail run (reboot class); QoS data-plane shaper measurement only after the guard clears | $S/board9_wp12d/wp12_board9_wp12d_report.md:26 (G5 IT-QOS-01 PASS，simple/tree 四向整形); $S/board13_wp12g/wp12_board13_wp12g_report.md:49 (G4 spot PASS); $S/handoff_20261203_0735/HANDOFF.md:105 (PASS，#135/#140 复核) | SUPERSEDED：后续波次已关闭 simple/tree 整形与 reset 行为，台账行未更新；建议补注 PASS 并保留 P-17 total-* 负结果。 |
| 2 | `IT-VPN-01` | IT-VPN-01 / IT | 1137 | 726 / B4 IT→WP10 · 2026-11-29 13:48:00 | WP10 re-run on kernel #132 / WP10b FIT: the XFRM compat warning is gone (CONFIG_XFRM_USER_COMPAT=n; xfrm_alloc_compat absent) and /ip ipsec policy add is accepted; the PPP fatal Oops is fixed (realdev ppp_generic.ko; the real PPPoE session attempt no longer faults/panics, /ppp active returns, board alive). The PPPoE session itself still does not establish (peer ppp0 DOWN, ping 0/3), a separate functional PPPoE/L2 issue. | $C/results.jsonl:1137 (WP10 PPPoE 会话未建立); 后续 $S/board15_wp12i/wp12_board19_wp12i_report.md:104（B.2 session/data-plane PASS，双向 5/5）、$S/board16_wp12n/wp12n_board22_report.md:18/49（client 5/5、server 角色 G4c）；$C2/KNOWN_GAPS_REGISTRY_20261201.md §6.1/§7.1（KG-05、KG-06 CLOSED） | SUPERSEDED：PPPoE 会话/数据面与 WG（crypto/genl/route）均已后续闭合；台账 WP10 行未更新。IPsec IKE responder 仍为 E（无对端），单独保留。 |
| 3 | `TC-CERTIFICATE-ISSUED-REVOKE` | /certificate/issued-revoke / C | 826 | 726 / B3C2 · 2026-11-29 08:58:04 | 需要已签发证书；记录 PARTIAL | $C/results.jsonl:826; $C/evidence/IT-AAA-01/transcript.txt（`/certificate issued-revoke itcert` 执行，R flag/revoked 时间验证） | SUPERSEDED：B4 IT-AAA-01 已执行并验证 issued-revoke；台账行未更新，建议补注 PASS。 |

---

## 3. WireGuard C-action 专项（WG-EXPORT / WG-IMPORT / PEERS-SHOW-CLIENT-CONFIG）

### 3.1 服务器端 REA 复核（函数级）

对象：官方 `/nova/bin/net`，sha256 `fc7ab1e5a2ac23ad363a9239bd15ca71440932f12adda264653d894be9029c95`（ELF 32-bit LSB ARM, stripped）。REA 语料：`$P/decompile-index.json`（target_sha256 = 同上；provider Ghidra 12.2；analysis_profile `67e3bc83…`），函数体：`$P/functions/0x*.c`。本轮补充：`$S/partial_closure/rea_wg/wg_strings_search.json`（`rea search`，正则 `PrivateKey|AllowedIPs|PersistentKeepalive|wg-export|wg-import|client-config|config-string|PublicKey`）与 `net_snapshot`。

| 函数（地址） | 角色 | 关键伪代码事实 | 证据路径 |
|---|---|---|---|
| `FUN_000df344` @ `0xdf344`（0xdf344–0xdfa9f） | `wg-export`（param_4==1）与 `peers/show-client-config`（param_4==4）的命令处理 | `wg-export` 分支读取 `0x3f9`(file) 与 `0xfe0001`(interface)，`ofstream` 写 `[Interface]`、`ListenPort =`、`PrivateKey = ` + 接口私钥（`iVar11+0x34`，经 `FUN_000200ac`），再逐 peer 写 `[Peer]`；`show-client-config` 分支取 peer 后调用 `FUN_000dd2f0`，并把 `0x403`(conf)/`0x3fa`(qr) 返回 | `$P/functions/0xdf344.c:104-145`（导出分支）、`:44-77`（client-config 分支） |
| `FUN_000dd2f0` @ `0xdd2f0` | 客户端配置文本生成（`show-client-config` 调用） | `[Interface]` 后：若 peer 私钥为空（`*(int*)(param_2+0x34)==0`）写固定占位 `PrivateKey = AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAEA=`；否则写 `PrivateKey = ` + **真实私钥**。随后写 `Address/DNS/MTU`、`[Peer] PublicKey/AllowedIPs/Endpoint/PresharedKey/PersistentKeepalive` | `$P/functions/0xdd2f0.c:440-460` |
| `FUN_000deffc` @ `0xdeffc` | `wg-import` 命令处理 | 需要 `0x3f9`(config-file) 或 `0x403`(config-string)，否则 `failure: need either config-file or config-string`；解析后经 `FUN_000d8ffc` 应用 | `$P/functions/0xdeffc.c:605-650`（错误串在 `:616`） |
| `FUN_000d77b4` @ `0xd77b4` | WireGuard 配置解析器 | 识别 `[Interface]`/`[Peer]` 与 `ListenPort`/`PrivateKey`/`FwMark`/`Address`/`MTU`/`DNS`/`Table`/`PreUp`/… 及 peer 键；`PrivateKey` 分支见 `:347-350` | `$P/functions/0xd77b4.c:342-362` |

**本轮 REA xref 交叉核对：** `PrivateKey = ` 字符串（`.rodata` 地址 `0x191a5f`）的代码引用为 `0xdd40c`/`0xdd714`（落在 `FUN_000dd2f0`，0xdd2f0–0xdd6f7）与 `0xdf524`/`0xdfadc`（落在 `FUN_000df344`，0xdf344–0xdfa9f），与 `decompile_all` 伪代码逐点一致；证据 `$S/partial_closure/rea_wg/xref_privatekey_prefix.json`；固定占位串 `0x191a25` 的引用为 `0xdd3ac`/`0xdd708`，均落在 `FUN_000dd2f0`（`$S/partial_closure/rea_wg/xref_privatekey_placeholder.json`），证明占位串只在客户端配置生成路径使用，不在 wg-export 路径（`$S/partial_closure/rea_wg/net_snapshot` 为同一 Ghidra 会话快照）。

**REA 结论（对交接口径的复核与更正）：**

- 官方 `wg-export` 在私钥已配置时**确实把真实接口私钥写入导出文件**（`0xdf344.c:143-145`），不是“官方不导出私钥”。
- 官方 `show-client-config` 在 peer 私钥已配置时**确实把真实客户端私钥写入 conf**（`0xdd2f0.c:452-460`）；固定串 `AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAEA=` 仅在私钥为空时作为占位（`:452-456`）。
- 官方 `wg-import` 解析并应用 `PrivateKey`（`0xdeffc.c` + `0xd77b4.c:347-350`）。
- 因此，交接中“private-key non-export”的正确读法是：**我方不把私钥写进验收证据（R-10/PON R10 安全约束）**，而不是官方不导出；本次 REA 更正该措辞，并作为三行 PARTIAL-by-design 的 L1 证据。

### 3.2 `TC-INTERFACE-WIREGUARD-WG-EXPORT` 正式改判文本

> **改判：** `TC-INTERFACE-WIREGUARD-WG-EXPORT` 由 `PARTIAL（安全未执行）` 正式改判为 **`PARTIAL-by-design（官方行为已证；按 R-10 不执行导出）`**。
>
> **官方行为（L1 REA）：** 官方 `net` 的 `FUN_000df344 @0xdf344` 的 wg-export 分支把接口配置写入 `file`：`[Interface]`、`ListenPort =`、`PrivateKey = ［接口私钥］`，随后逐 peer 写 `[Peer]`（`$P/functions/0xdf344.c:104-145`；target sha256 `fc7ab1e5…`）。genl 私钥路径由 `$S/wg/wp12d_wg_genl_rea.md` §3.3（family 解析 `0xd4398`；device SET 构造器 `0xd45a4` 的 attr3=32B 私钥）证明；Boot #6 G6 证明 CLI 私钥设置后 CLI public-key 与板载 key 完全一致（`$S/board11_wp12e/wp12_board11_wp12e_report.md:32/140-144`）。
>
> **安全边界：** 导出文件包含真实私钥，执行会把私钥材料写入 RAM 文件/证据链；R-10/PON R10 明令禁止私钥进入仓库/文档/脚本/证据。故保持 `ops=0`，不执行导出，不采集文件内容。
>
> **台账处置：** 保留原行状态 `PARTIAL` 与 `ops=0`，追加注记 `PARTIAL-by-design (official export includes private key; not executed per R-10)`；从 S-10 待闭环清单移除。若用户未来授权“私钥材料可进入隔离证据”，可在一次性 RAM 文件上执行并以不解密/不打印方式校验文件存在与结构，再删除。

### 3.3 `TC-INTERFACE-WIREGUARD-WG-IMPORT` 正式改判文本

> **改判：** `TC-INTERFACE-WIREGUARD-WG-IMPORT` 由 `PARTIAL（需要外部 wg 配置）` 正式改判为 **`PARTIAL-by-design（功能已证；私钥材料按 R-10 不进入证据）`**。
>
> **官方行为（L1 REA + 板级）：** 官方 `net` 的 `FUN_000deffc @0xdeffc` 接受 `config-file`/`config-string`（否则 `need either config-file or config-string`），经 `FUN_000d77b4 @0xd77b4` 解析 `PrivateKey`/`ListenPort`/peer 等并应用（`$P/functions/0xdeffc.c:605-650`、`0xd77b4.c:342-362`）。板级 `$S/board8_wg_lan23/10_wg_import_try/result.json` 已执行 `wg-import config-string=［redacted］`：创建 `wg1`、`listen-port=13235` 在 `net` DB 生效。genl 私钥应用链由 KG-06 闭合（`$C2/KNOWN_GAPS_REGISTRY_20261201.md` §7.1）与 Boot #6 公钥一致（`$S/board11_wp12e/wp12_board11_wp12e_report.md:32/140-144`）佐证。
>
> **安全边界：** 完整导入的 config-string/config-file 含私钥；把原始 config 写入证据违反 R-10。板级执行时已用 ［redacted］ 记录命令，仅保留对象层结果。
>
> **台账处置：** 保留 `PARTIAL`，追加注记 `PARTIAL-by-design (official import parses/applies PrivateKey; key material redacted per R-10)`；从 S-10 待闭环清单移除。若需逐字节 import 验收，使用板上临时生成的密钥与临时文件，文件删除后只保留“解析成功/对象创建/公钥指纹”非敏感结果。

### 3.4 `TC-INTERFACE-WIREGUARD-PEERS-SHOW-CLIENT-CONFIG` 正式改判文本

> **改判：** `TC-INTERFACE-WIREGUARD-PEERS-SHOW-CLIENT-CONFIG` 由 `PARTIAL（需要客户端配置对象/文件）` 正式改判为 **`PARTIAL-by-design（官方行为已证；客户端私钥按 R-10 不输出）`**。
>
> **官方行为（L1 REA）：** 官方 `net` 的 `FUN_000df344 @0xdf344` 的 param_4==4 分支取 peer 后调用 `FUN_000dd2f0 @0xdd2f0` 生成客户端配置；`FUN_000dd2f0` 在 `[Interface]` 中：peer 私钥为空时写固定占位 `PrivateKey = AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAEA=`，私钥已配置时写 `PrivateKey = ［真实私钥］`（`$P/functions/0xdf344.c:44-77`、`0xdd2f0.c:440-460`）；`FUN_000df344` 同时返回 `conf` 与 `qr`（0x403/0x3fa）。
>
> **安全边界：** 执行 `show-client-config conf`/`qr` 会把客户端私钥写入 CLI 输出/文件/二维码；R-10/PON R10 禁止。
>
> **台账处置：** 保留 `PARTIAL`，追加注记 `PARTIAL-by-design (official client-config emits client private key when configured; not executed per R-10)`；从 S-10 待闭环清单移除。若未来需要正向证据，可在板上创建一次性 peer（私钥仅存于 RAM），只记录 `qr` 生成成功/`conf` 长度/公钥指纹，不打印私钥，随后删除 peer 与文件。

### 3.5 Boot #6 关键证据摘录

- `$S/board11_wp12e/wp12_board11_wp12e_report.md:32`：G6 `genl 闭环 PASS`；listen-port 13231 已应用；**CLI 私钥设置后公钥与板载 key 一致**；peer 到达内核；Q1 `peer0.flags=0x2`；attr9 到达（空 VRF）；handshake/transfer 非零。
- `$S/board11_wp12e/wp12_board11_wp12e_report.md:140-144`：RouterOS 创建 wg 接口自动生成私钥；CLI `private-key=` 设置后 CLI public-key 与板载 X25519 key 完全一致；私钥文件按安全流程脱敏/删除（`60_wg/SECURITY_SCRUB_NOTE.md`）。
- `$S/wg/wp12d_wg_genl_rea.md` §1：官方 `net` 对 device SET 无条件发送 attr9，device attr2 IFNAME / attr3 32B 私钥 / attr6 listen-port / attr7 fwmark；函数 `0xd4398`（family）、`0xd45a4`（device SET，attr3 私钥）、`0xd46e4`（peer）。

---

## 4. 未分类-待证

**0 行。** 97 行均有记录原因与至少一条证据（台账 transcript/报告/REA/板级证据）。以下为不影响分类的残留不确定性，按 R-10 标为“待证/假设”：

1. **WG-EXPORT 导出文件的真实私钥内容**：REA 已证代码路径写入 `PrivateKey = ` + 接口私钥（`0xdf344.c:143-145`），但本轮未在板上执行导出（设计上不执行）；“文件确实含该私钥”属代码级证明，非板级字节级证明。
2. **`TC-INTERFACE-MACSEC-MONITOR` 的 `;;; Internal error`**：B3C1 记录为无 running mate 时的参数/内部错误；本轮分类为 A（重跑），但该错误是否官方固定行为尚未 REA 定位（若重跑仍复现，按 b1 改判并补 REA）。
3. **`TC-INTERFACE-BRIDGE-MONITOR` / `MSTI-MONITOR` 的 PARTIAL 判定口径**：transcript 已显示有效输出（state/mac/bridge-id 等），原 PARTIAL 更像判定标准问题；重跑时需先固定“哪些字段算 PASS”，否则可能再次误判。

---

## 5. 建议的闭环执行顺序（供板级波次使用）

1. **P0（S-10 首项 + 数据面）**：`IT-BR-01`、`IT-BR-02`（S-10 明示首项；board9/board10 已有 PASS 先例，重点验证当前 #140 + E3 地址绕过）；`IT-DHCP-01`、`IT-IPV6-01`、`IT-RT-01`（compat 数据面真实缺陷）。
2. **P1（已有前置、可快速闭环）**：PPPoE 两个 monitor（KG-05 活会话）、bonding 两个 monitor（WP9C bonding PASS）、bridge 两个 monitor（修正判定口径）、证书链（IT-AAA-01 前置）、host-key/reset-mac/backup-load（RAM-only 安全重跑）。
3. **P2（需搭建本地/外部服务）**：SCEP 链（板内可自建，A）、BGP session dump / RPKI（b2，需外部服务）、OVPN/mesh/L2TP/PPTP/SSTP monitor（需创建实例）。
4. **B 类改判（无需上板）**：按 §2.2 与 §3.2–§3.4 的文本追加注记；C 类补注（§2.3）。
5. **纪律**：每行重跑仍按 R-06（单飞锁、relay 身份、断电 ≥30 s、串口留证、`write-sect=0`）；碰到未知机制先 REA，再设计/修复（S-10 第 2 条）。

---

## 6. 复核命令与完整哈希

```text
# latest-by-id 复算（服务器）
cd $C && python3 - <<EOF ... EOF   # 输出 1140/1135/98/97，见 §1.1
# 关键哈希（服务器重算）
sha256sum $C/results.jsonl $C2/reaggregation_20261201.json $C2/KNOWN_GAPS_REGISTRY_20261201.md \
  $S/AGENT_RULES.md $S/switch/mem_evidence/08_full_record_tree.txt \
  $S/switch/wp12e_switch_submenus_rea.md $P/decompile-index.json
```

| 文件 | SHA-256 |
|---|---|
| `$C/B1_REPORT.md` | `287efa03fe12907c9ec9ea27b0df0751f6be3bef1a1720aebc8d03a4a9e8aa56` |
| `$C/B2_REPORT.md` | `85aeaed8e652844cc011ae7cd50dc71ecaa24cea9b11d01a5a8d3a19e74c94e3` |
| `$C/B3C1_REPORT.md` | `51a18cbe6d656184b201efc3722953d5c9952670911a0c72c5fbdd3c3a3f3cce` |
| `$C/B3C2_REPORT.md` | `090119e3c5872533447011254db4028bd8c37298406ef6ee5d370aebd2e758c8` |
| `$C/B4_REPORT.md` | `02d9a761be2f14283717e188733f376dc8d25580355b7dec0f0b263362c49a03` |
| `$C/evidence/IT-AAA-01/transcript.txt` | `fe9d45930421b618a9e069a374469fd9ebf50320593bfe89d516ca943ee4264e` |
| `$C/evidence/IT-AAA-01/result.json` | `a69f17907940bae9856f8670c286790d024358c65e24454950f6b98e80c1a24d` |
| `$S/board9_wp12d/wp12_board9_wp12d_report.md` | `d49216cc41e5a7a50baa2851e2aae535bf10ae6a73f713376f25dabb7ffecfeb` |
| `$S/board10_gsw_matrix/wp12_board10_gsw_matrix_report.md` | `b30178066cedd42f7c14f588512dcfe1a6581e7e36cc75c9562721c17cc8f617` |
| `$S/board11_wp12e/wp12_board11_wp12e_report.md` | `2a49455d57fc659284114947d0dfa130f3b7796bb45ea2d4e16df6205c6eb20e` |
| `$S/board12_wp12f/wp12_board12_wp12f_report.md` | `b5273892c0aa9b18510235cfd1bcbba1ff252b6fa8ca6bc1c72fcf06114c8ce1` |
| `$S/board13_wp12g/wp12_board13_wp12g_report.md` | `1f024b6b898fef78a11594fbd93508914480cbe5f3352582d4f0314569ba005c` |
| `$S/board15_wp12i/wp12_board19_wp12i_report.md` | `8a6d9c0e9e97c527d8a07251b0c25798417d55d72489b1706e5eb10bcbf4d92e` |
| `$S/board16_wp12n/wp12n_board22_report.md` | `64d06e52efbfd1a1f5796da4258e4284c0740ec79b7d1cd88585b99d40bb4d76` |
| `$S/b7_evidence/07_switch_triage_cite.txt` | `e199b134ed2257629fd49e7c3137dd199cebf33341c81e34e18bd275fe43763c` |
| `$S/b7_evidence/08_env_limited_cite.txt` | `5aef6c18cad3e81dc9d245533964eaea4686f343fdab25f7bb633d09a4336329` |
| `$S/partial_closure/rea_wg/wg_strings_search.json` | `5d9cda4ed1c6194ecdc2a1f1360d16c24ed60f511932f6af6505228212985cc2` |
| `$S/partial_closure/rea_wg/xref_privatekey_prefix.json` | `9b69a6457fb4f319ab2db9a7ae3b6750cb87b5c3ef25d4cbcf0512939d8c0142` |
| `$S/partial_closure/rea_wg/xref_privatekey_placeholder.json` | `0333b764f4555e02d3301a45cb6f998b4586c9d9b1682992cd00c3514f1906fd` |
| `$S/partial_closure/rea_wg/net_snapshot` | `e1f0aa4cda785d44383dc2a524eda85393153cfa26240b9bef56eb5261b734eb` |

---

（完。本文件为 S-10 验收记录；所有既有台账/报告/证据保持只读，未改写。）
