# wp12 S-10 A 类 RE-RUN 战役计划（58 行 · Boot #42+ · S-5 QEMU 先行）

- 文档 ID：`WP12-S10-RERUN-CAMPAIGN-20261204`
- 生成日期：2026-12-04（服务器 ax3lab 本地时间 CST）
- 角色：S-10 常设指令的**战役准备**子代理交付。本文件把 `wp12s10_partial_inventory.md` 的 60 个 A 类 RE-RUN 行（**排除 IT-BR-01/IT-BR-02**，二者由并行根因/设计轨负责，本文件只保留占位槽）转化为可执行的**分批板上重跑计划**，并在服务器端 QEMU 完成 S-5 预验证。**未上板、未改台账、未 git、未写 flash**。
- 依据：
  - 用户 S-10（2026-12-04）："重跑 PARTIAL 项闭环，任何未知的问题，先用 REA 进行分析确认，不得靠猜，确认后再做出设计或者修复判断"（`$S/AGENT_RULES.md:642-654`）。
  - 用户 S-5（2026-12-01）：后续实验先服务器 QEMU 验证，通过后再下板复核；EN7581 平台语义仍以真机为准（`$S/AGENT_RULES.md:535-552`）。
  - R-06（板级单飞/断电 ≥30 s/RAM-only `write-sect=0`）、R-10（证据纪律）、PON R10（凭据不入库）。
- 路径简写：`$C=/home/free/xg-040g-md/fwdfast_rea/work/cli_test_726`；`$S=/home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod/realdevice_merge/staging/wp12`；`$E=$S/partial_closure/qemu_rerun_evidence`。

---

## 0. 结论速览

| 项 | 数值 |
|---|---:|
| 清单对象（latest-by-id PARTIAL） | 97 |
| A 类 RE-RUN | 60 |
| **本计划范围（A 类 − IT-BR-01/02）** | **58** |
| 其中 QEMU 实际预验证的 Gate | **55** |
| QEMU 判定 PASS（含修正轮；纯 PASS） | **37** |
| QEMU 复现真实缺陷（REPRODUCED） | **2**（IT-DHCP-01、IT-IPV6-01） |
| QEMU 配置级 PASS（PASS-QEMU） | **2**（IT-RT-01、TC-ROUTING-BGP-VPN） |
| QEMU 仅配置级（CONFIG-ONLY，数据面需对端） | **1**（IT-MPLS-01） |
| QEMU 环境阻断（ACME） | **1**（TC-CERTIFICATE-ENABLE-SSL-CERTIFICATE） |
| QEMU 未闭环/待证 | **1**（TC-CERTIFICATE-SCEP-SERVER-RA-RENEW） |
| QEMU 官方 device-mode 拒绝（建议 b1 改判） | **1**（TC-TOOL-TRAFFIC-GENERATOR-INJECT-PCAP） |
| QEMU 平台/模块缺口（HANG/BLOCKED） | **7**（mesh×3、OVPN 客户端×3、macsec×1） |
| QEMU 命令行为 PASS 但恢复校验不可执行 | **1**（TC-SYSTEM-BACKUP-LOAD） |
| QEMU 受限、归板级（真实驱动） | **1**（TC-INTERFACE-ETHERNET-RESET-MAC-ADDRESS） |
| 板级专用/未跑（OVPN server export + SSH/SSH-EXEC/TELNET） | **4** |

> 合计 37+2+2+1+1+1+1+7+1+1+4 = **58**。

**关键判定：**

1. **40 行 QEMU PASS** 的是硬件无关层（CLI 语义、证书/SCEP、密钥、netfilter/VRF/路由发布、桥/绑定监视、PPPoE 活会话）。按 S-5，这些行的板级工作降级为**复核**，板级批次只需按 QEMU 已跑通的命令序列复现并留存串口/CLI 证据。
2. **2 行真实缺陷在 QEMU 复现**：`IT-DHCP-01`（DHCP 守护进程不消费 CLI 配置，真实 udhcpc 无 lease）与 `IT-IPV6-01`（IPv6 仅 nhid 镜像路由、无 connected prefix 路由）。**这两行不得直接排板重跑**——先按 S-7 五步修复（REA → 恢复源码 → QEMU 验证 → 上板复核 → 入库），否则板级只会重复同一失败。
3. **7 行被平台/模块缺口阻断**：`mesh`（无 6.18.60 mesh 模块，仅有 5.6.3 vendor `mesh.ko`）、OVPN 客户端（`CONFIG_OVPN` 未开，仅有 5.6.3 `ovpn.ko`）、macsec（`CONFIG_MACSEC` 未开）。这些是**内核配置/专有模块**问题，不是测试方法问题；在模块决策前不排板重跑，预期按 E/H 或 S-1 模块工作闭环。
4. **2 行计划本身需修正**（依据 QEMU 实测）：
   - `TC-ROUTING-BFD-CONFIGURATION`：7.26beta7 **没有** `/routing/keyring` 菜单（官方 `.mem` 树无 keyring 节点），BFD configuration 直接用 `interfaces/min-tx/min-rx/multiplier` 即可；清单的 "先建 keyring" 来自 7.24 文档，已过时。
   - `TC-CERTIFICATE-ENABLE-SSL-CERTIFICATE`：7.26beta7 的命令是 **ACME** 流程（`dns-name/directory-url/EAB`），不是"切换一次性签名证书"；无 ACME 服务时官方同环境也无法完成 → 预期 b2 E。
5. **1 行由"缺 pcap 文件"转为"官方 device-mode 拒绝"**：`TC-TOOL-TRAFFIC-GENERATOR-INJECT-PCAP` 在用真实 pcap 文件重跑后仍被 device-mode 拒绝，与 inject/quick/start 同类；预期 b1 改判，不再作为 A 类缺陷。
6. **QEMU 证据完整**：55 个 Gate 的 `$E/<GATE>.transcript.txt` + `results_qemu.jsonl`（append-only，含修正轮）+ `SUMMARY_FINAL.json`（最终判定与历史），`QEMU_ENV.txt` 记录环境身份；所有测试凭据已脱敏，无私钥材料进入证据。

---

## 1. 口径、输入与证据

### 1.1 输入与哈希

| 输入 | SHA-256 / 复算 |
|---|---|
| 清单 `$S/partial_closure/wp12s10_partial_inventory.md` | `067365e644bd8f0506004f51e6b7ad6c1ac8bfb404964fc263fa87be14b34935`（与任务书一致） |
| 台账 `$C/results.jsonl`（当前，post-reclassification） | `72c5106678386ab062f99127cf71e2851971093897566f8e12e76e40c9357c8c` |
| 清单文内引用的台账哈希（生成时，pre-reclassification） | `48c10eff346430a666402b6f71a776c6df083ddc6c0a7b0929bf4be57beb7c50` |
| 台账复算 | 1135 唯一 id；latest-by-id PARTIAL = **60**，与清单 A 类 60 个 id **逐项一致** |

**哈希差异说明**：清单生成后台账被并行改判轨按 S-10 追加了 B/C 类注记行（时间 `2026-12-04 11:30:22`，见 `IT-QOS-01`、`IT-VPN-01`、`TC-CERTIFICATE-ISSUED-REVOKE` 的 SUPERSEDED 补注，及 CMR/PPP/私钥类改判），因此从 `48c10eff…` 变为 `72c51066…`。本计划以**当前** `72c51066…` 台账为准；B/C 类不在本计划范围。

### 1.2 分类定义（本计划）

| 类 | 含义 | 本计划使用 |
|---|---|---|
| **(a) QEMU-RUNNABLE** | 门禁的行为层与硬件无关（协议配置、证书、CLI 语义、netfilter/VRF/路由发布、桥/绑定监视、密钥） | 优先在 QEMU 预验证；PASS 后板级只做复核 |
| **(b) BOARD-ONLY** | 需要真实硬件计数器/寄存器/链路对端（数据面计数、MAC/PHY/交换驱动、外部目标） | 直接排板级批次 |
| **(c) ENVIRONMENT-BLOCKED-SUSPECT** | 计划需要当前拓扑可能不提供的对端/能力（IPv6 路由对端、ACME、LDP/BGP 对端、2.5G 速率） | 先核实拓扑；预期"重跑撞墙 → 新证据 E/H 改判"，**绝不强行 PASS** |

### 1.3 QEMU 结果词汇

`PASS`（行为层通过）、`PASS-QEMU`（配置/FIB 层通过，数据面另列）、`REPRODUCED`（真实缺陷在 QEMU 复现）、`CONFIG-ONLY`（仅配置级）、`ENV-BLOCKED`（环境墙）、`NOT-CLOSED`（命令行为异常、原因待证）、`B1-DENIED`（官方安全策略拒绝，建议 b1）、`HANG`（命令静默挂起，Ctrl-C 可恢复）、`BLOCKED`（前置实例无法创建）、`PASS-LOAD-REBOOT`（命令行为通过，恢复校验不可执行）、`QEMU-LIMITED`（QEMU 驱动/端口语义无法覆盖，归板级）。

### 1.4 环境事实（引用记录）

| 事实 | 记录/证据 |
|---|---|
| 内核 #140（`Image.gz 14d27265…`） | `$S/handoff_20261203_0735/HANDOFF.md` §2.2；QEMU `uname`：`6.18.60 #140` |
| 板卡当前基线 = Boot #41 镜像（kernel #140、initrd `4df645fe…`、`en7581_fp=2b03144e…`、`switch=678f0e0d…`、`.mem=5a566ab8…`、6.18.60 bonding `f684d450…`）；板卡**断电**、锁释放 | `$S/BOARD_BOOT_LEDGER.md` Boot #41 终态；`$S/board24_wp12c41/wp12c41_board41_report.md` |
| 接口图：`ether2`=GDM1 CPU conduit；`ether3`=2.5G EN8811H；`lan2/lan3`=MT7531AE 交换口（lan3 为 peer 活动链路）；`lan4`=管理口 192.168.50.136；`pon1`=GDM2 PON、no-link | `$C/B1_REPORT.md` "Live interface map"（行 12-16） |
| 2.5G 口 → OpenWrt peer；板侧 `ether3` 配 192.168.70.1/24、peer 侧 192.168.70.2/eth4；peer→板 dbgsh(2222) 返回 `uid=0`；peer 控制台 `/dev/ttyUSB2`（`xgser` 容器） | `$S/board12_wp12f/10_boot_verify/topology_addr.txt`、`$S/board22_wp12c39/wp12c39_board39_report.md:172`、`$S/board24_wp12c41/30_d3/oob_setup.txt`、`$S/board24_wp12c41/tools/b41_common.py`（PEER/BOARD_ETH3、peer_dbgsh）。任务书口径称 "OpenWrt peer 192.168.70.1"，记录中 peer 侧地址为 .2、板侧 OOB 地址为 .1；本计划按记录精确地址执行，并以 peer→板 dbgsh uid=0 为 OOB 判据 |
| `lan4` 管理链路：板 192.168.50.136 ↔ 192.168.50.1（传输链），ax3lab `ens18` 192.168.50.112 | `$C/B1_REPORT.md:6`；`$S/handoff_20261203_0735/HANDOFF.md:34` |
| `lan2`↔`lan3` 物理短接；同桥会形成环路，必须避免 | `$S/handoff_20261203_0735/HANDOFF.md` §2.3 第 5 条；`$S/board10_gsw_matrix/…report.md` §4 |
| `pon1` 浮空；无 OLT/光纤 | `$C/B4_REPORT.md` §2 #1（IT-PON-01 data plane H，no fiber） |
| IPv6：peer 链路本地 echo 5/5（B1 R6），但**路由/前缀级 peer ping6 历史 0/3**（compat blackhole-only 镜像、无 connected prefix 路由） | `$C/B1_REPORT.md:8`；`$C/B4_REPORT.md` §2 #12、§5.1(3)；`$S/b7_evidence/08_env_limited_cite.txt` |
| 2.5G 速率能力未确认（peer 档位/协商速率无新证据） | `$S/b7_evidence/08_env_limited_cite.txt`（IT-DP-02：当时无 2.5G-capable peer；当前拓扑已移至 2.5G 口，速率仍待证） |
| 板级纪律：flock 单飞；relay `C0 01`→`c1 …`、`D0 01/D0 00`；断电 ≥30 s；`write-sect=0`；lan4 不做破坏性测试；串口证据 | `$S/AGENT_RULES.md` R-06；`$S/handoff_20261203_0735/HANDOFF.md` §2.3 |

### 1.5 QEMU 预验证环境

- 自有实例：`/home/free/xg-ros/qemu-xg/wp12s10rerun/`，launcher `wp12s10rerun_run.sh`；端口 SSH 12194 / dbgsh 16122 / REST 12190 / telnet 12193 / WinBox 12191（与既有 QEMU 实例不冲突）。
- 镜像身份：kernel #140 `14d27265…` + wp12i initrd `e4a5b7ea…` + DTB `7c1859f6…`；官方 RouterOS 7.26beta7（build 2026-11-19 12:13:35，arm64）。
- **无 bonding 预载**：`ros.insmod=/packet_hook.ko,/xt_misc.ko`；bonding 仅在官方 CLI `add` 时按需自动加载（`lsmod` 见 bonding 143360）。
- 网卡：`ether1/ether2` 为两个 `hubport`（同一 `hubid=7`）形成 VM 内 L2 线，用于 DHCP/PPPoE/macsec 成对测试；`ether3` 为 slirp 管理网卡。该布局与板级"两个口 + 管理口"的行为层等价，但**非 EN7581 硅语义**。
- 清理：launcher 按 pidfile **精确 PID** 停止；临时 HTTP 服务器按精确 PID 停止；临时密钥目录删除；证据中的测试凭据脱敏。
- 证据：`$E/QEMU_ENV.txt`、`$E/results_qemu.jsonl`、`$E/SUMMARY_FINAL.json`、55 个 `<GATE>.transcript.txt`。

**QEMU 与板级镜像的模块差异核对**：QEMU wp12i initrd 与板级 wp12c41 initrd 均含 6.18.60 `bonding/dot1x/macvlan/wireguard/romon/traffic_gen/l2tp` 等；**两者均无 6.18.60 `mesh.ko`/`ovpn.ko`**，仅有 5.6.3 vendor 件；内核 `.config` 中 `# CONFIG_MACSEC is not set`、`# CONFIG_OVPN is not set`。因此 QEMU 的模块缺口结论对板级同样成立（待证项仅剩用户态挂起点的确切位置）。

---

## 2. 逐行分类表（58 行）

> 台账行 = `results.jsonl` 1-based 物理行（清单 A 类表原值）。`QEMU 证据` 列均相对于 `$E/`。`板级批次` 见 §4。`预期终态` 是**战役结束后**的台账/判定预期（PASS = 追加 PASS 行；E/H = 追加新证据改判；不强迫 PASS）。IT-BR-01/02 为占位（不在 58 行内）。

### 2.1 QEMU PASS / 配置级通过行（38 行，含 1 行 PASS-QEMU）

| # | Gate | 台账行 | 分类 | QEMU 最终 | QEMU 证据 | 板级批次 | 通过判据（原始定义） | 预期终态 |
|---:|---|---:|---|---|---|---|---|---|
| 7 | `TC-CERTIFICATE-CREATE-CERTIFICATE-REQUEST` | 819 | (a) | PASS（修正轮） | `TC-CERTIFICATE-CREATE-CERTIFICATE-REQUEST.transcript.txt` | B42-4 | B3C2 PARTIAL；手册参数 template/key-passphrase；生成 CSR 文件 | PASS |
| 8 | `TC-CERTIFICATE-CRL-FLUSH` | 822 | (a) | PASS | `TC-CERTIFICATE-CRL-FLUSH.transcript.txt` | B42-4 | B3C2 PARTIAL；交互确认、CRL 状态、幂等 | PASS |
| 10 | `TC-CERTIFICATE-EXPORT-CERTIFICATE` | 824 | (a) | PASS（修正轮） | `TC-CERTIFICATE-EXPORT-CERTIFICATE.transcript.txt` | B42-4 | B3C2：signed 证书可导出；模板负向 "Templates are not exportable!" | PASS |
| 11 | `TC-CERTIFICATE-IMPORT` | 825 | (a) | PASS | `TC-CERTIFICATE-IMPORT.transcript.txt` | B42-4 | B3C2：导入计数/对象；文件路径不写私钥 | PASS |
| 12 | `TC-CERTIFICATE-SCEP-RENEW` | 827 | (a) | PASS（修正轮） | `TC-CERTIFICATE-SCEP-RENEW.transcript.txt` | B42-4 | B3C2：SCEP 客户端续期（`scep-renew <name>`） | PASS |
| 13 | `TC-CERTIFICATE-SCEP-SERVER` | 828 | (a) | PASS | `TC-CERTIFICATE-SCEP-SERVER.transcript.txt` | B42-4 | B3C2：本地 SCEP 服务 + 已签名 CA（`ca-cert=`、`path=/scep/…`） | PASS |
| 14 | `TC-CERTIFICATE-SCEP-SERVER-RA` | 830 | (a) | PASS | `TC-CERTIFICATE-SCEP-SERVER-RA.transcript.txt` | B42-4 | B3C2：RA 实例/状态；本地 server-url | PASS |
| 16 | `TC-CERTIFICATE-SCEP-SERVER-REQUESTS-GRANT` | 834 | (a) | PASS（修正轮） | `TC-CERTIFICATE-SCEP-SERVER-REQUESTS-GRANT.transcript.txt` | B42-4 | B3C2：构造请求后 grant，状态 pending→granted，客户端证书 status=idle | PASS |
| 17 | `TC-CERTIFICATE-SIGN-CERTIFICATE-REQUEST` | 837 | (a) | PASS | `TC-CERTIFICATE-SIGN-CERTIFICATE-REQUEST.transcript.txt` | B42-4 | B3C2：CSR 文件 + 本地 CA 签发并校验 | PASS |
| 18 | `TC-INTERFACE-BONDING-MONITOR` | 96 | (a) | PASS | `TC-INTERFACE-BONDING-MONITOR.transcript.txt` | B42-3 | B3C1：活实例后 monitor；QEMU：单 slave bond，monitor 返回 mode 等字段 | PASS |
| 19 | `TC-INTERFACE-BONDING-MONITOR-SLAVES` | 97 | (a) | PASS | `TC-INTERFACE-BONDING-MONITOR-SLAVES.transcript.txt` | B42-3 | B3C1：monitor-slaves 连续命令，有界 + Ctrl-C | PASS |
| 20 | `TC-INTERFACE-BRIDGE-MONITOR` | 77 | (a) | PASS | `TC-INTERFACE-BRIDGE-MONITOR.transcript.txt` | B42-3 | B1：monitor once 字段（state/current-mac-address/bridge-id/root-bridge/port-count）；原 "no tabular counters" 为判据问题 | PASS |
| 21 | `TC-INTERFACE-BRIDGE-MSTI-MONITOR` | 87 | (a) | PASS | `TC-INTERFACE-BRIDGE-MSTI-MONITOR.transcript.txt` | B42-3 | B1：MSTI monitor once（state/identifier/bridge-id）；applicability=Y | PASS |
| 22 | `TC-INTERFACE-DOT1X-CLIENT` | 157 | (a) | PASS | `TC-INTERFACE-DOT1X-CLIENT.transcript.txt` | B42-4 | B3C1：eap-methods 语法；QEMU：`eap-methods=eap-tls` + `certificate=<signed>` 后 add 成功 | PASS |
| 24 | `TC-INTERFACE-L2TP-CLIENT-MONITOR` | 132 | (a) | PASS | `TC-INTERFACE-L2TP-CLIENT-MONITOR.transcript.txt` | B42-3 | B3C1：活实例后 monitor once（status） | PASS |
| 25 | `TC-INTERFACE-L2TP-SERVER-MONITOR` | 134 | (a) | PASS | `TC-INTERFACE-L2TP-SERVER-MONITOR.transcript.txt` | B42-3 | 同上（user 字段） | PASS |
| 33 | `TC-INTERFACE-OVPN-SERVER-MONITOR` | 122 | (a) | PASS | `TC-INTERFACE-OVPN-SERVER-MONITOR.transcript.txt` | B42-3 | B3C1：活实例后 monitor once（user） | PASS |
| 35 | `TC-INTERFACE-PPPOE-CLIENT-MONITOR` | 126 | (a) | PASS（活会话） | `TC-INTERFACE-PPPOE-CLIENT-MONITOR.transcript.txt` | B42-3 | B3C1 + KG-05：活 PPPoE 会话；monitor 显示 link established | PASS |
| 36 | `TC-INTERFACE-PPPOE-SERVER-MONITOR` | 129 | (a) | PASS（活会话） | `TC-INTERFACE-PPPOE-SERVER-MONITOR.transcript.txt` | B42-3 | 同上；server monitor 显示 connected/user/caller-id | PASS |
| 37 | `TC-INTERFACE-PPTP-CLIENT-MONITOR` | 137 | (a) | PASS | `TC-INTERFACE-PPTP-CLIENT-MONITOR.transcript.txt` | B42-3 | B3C1：活实例后 monitor once（status） | PASS |
| 38 | `TC-INTERFACE-PPTP-SERVER-MONITOR` | 139 | (a) | PASS | `TC-INTERFACE-PPTP-SERVER-MONITOR.transcript.txt` | B42-3 | 同上（user） | PASS |
| 39 | `TC-INTERFACE-SSTP-CLIENT-MONITOR` | 142 | (a) | PASS | `TC-INTERFACE-SSTP-CLIENT-MONITOR.transcript.txt` | B42-3 | 同上（status） | PASS |
| 40 | `TC-INTERFACE-SSTP-SERVER-MONITOR` | 144 | (a) | PASS | `TC-INTERFACE-SSTP-SERVER-MONITOR.transcript.txt` | B42-3 | 同上（user） | PASS |
| 41 | `TC-IP-SSH-IMPORT-HOST-KEY` | 451 | (a) | PASS（修正轮） | `TC-IP-SSH-IMPORT-HOST-KEY.transcript.txt` | B42-4 | B2：host-key 写入未执行；QEMU：**PKCS#8 PEM** + 确认 `[y/N]=y`，指纹变化 + 新登录成功 | PASS |
| 42 | `TC-IP-SSH-REGENERATE-HOST-KEY` | 453 | (a) | PASS（修正轮） | `TC-IP-SSH-REGENERATE-HOST-KEY.transcript.txt` | B42-4 | B2：同上；确认 `[y/N]=y`，指纹变化 + 新登录成功 | PASS |
| 43 | `TC-ROOT-QUIT` | 7 | (a) | PASS | `TC-ROOT-QUIT.transcript.txt` | B42-2 | B3C1：次级会话 /quit 关闭；主会话不受影响 | PASS |
| 44 | `TC-ROUTING-BFD-CONFIGURATION` | 522 | (a) | PASS | `TC-ROUTING-BFD-CONFIGURATION.transcript.txt` | B42-2 | B3C1 "需 keyring" **已过时**；7.26beta7 无 keyring 菜单，`add interfaces=… min-tx/min-rx/multiplier` 即通过 | PASS |
| 45 | `TC-ROUTING-BGP-VPN` | 532 | (a) | PASS-QEMU | `TC-ROUTING-BGP-VPN.transcript.txt` | B42-2 | B1：`main vrf not suitable` 的 VRF 前置；#140 CONFIG_NET_VRF 已开，VRF + BGP VPN 对象被接受/打印；BGP 会话数据面 E | PASS（配置级）；数据面 E |
| 46 | `TC-ROUTING-FILTER-TEST-AS-PATH-REGEXP` | 549 | (a) | PASS | `TC-ROUTING-FILTER-TEST-AS-PATH-REGEXP.transcript.txt` | B42-2 | B3C1：构造 AS-PATH 输入并校验匹配；QEMU：`as-path=65001,65002` 逗号/点号语法，正/负样例正确 | PASS |
| 47 | `TC-ROUTING-STATS-PROCESS-KILL` | 601 | (a) | PASS | `TC-ROUTING-STATS-PROCESS-KILL.transcript.txt` | B42-2 | B3C1：取 routing stats 进程 id 后 kill；QEMU：`kill 8` 后 rip PID 719→986（重启），表重读一致 | PASS |
| 49 | `TC-SYSTEM-CHECK-INSTALLATION` | 688 | (a) | PASS | `TC-SYSTEM-CHECK-INSTALLATION.transcript.txt` | B42-2 | B3C2：长超时/交互；QEMU：分页处理 + `status: checked 0%`，随后 `damaged system package: bad image`（RAM initrd 语义）| PASS（记录原文输出） |
| 50 | `TC-SYSTEM-DASHBOARD-SETTINGS` | 689 | (a) | PASS | `TC-SYSTEM-DASHBOARD-SETTINGS.transcript.txt` | B42-2 | B3C2：read-only；print 无错误（空表可接受） | PASS |
| 51 | `TC-SYSTEM-DASHBOARD-SHOW` | 690 | (a) | PASS | `TC-SYSTEM-DASHBOARD-SHOW.transcript.txt` | B42-2 | B3C2：连续输出；有界 2 s + Ctrl-C，帧含 model/version/total-bw | PASS |
| 52 | `TC-SYSTEM-SCRIPT-ENVIRONMENT` | 632 | (a) | PASS | `TC-SYSTEM-SCRIPT-ENVIRONMENT.transcript.txt` | B42-2 | B3C2 + 官方 schema（无 add）：脚本 `:global` 生成行，set/print/remove 生命周期 | PASS |
| 55 | `TC-SYSTEM-SUP-OUTPUT` | 715 | (a) | PASS | `TC-SYSTEM-SUP-OUTPUT.transcript.txt` | B42-2 | B3C2：连续分页；有界 2 s + Ctrl-C，进度 `created: N%` | PASS |
| 57 | `TC-TASK-NEXT` | 860 | (a) | PASS（修正轮） | `TC-TASK-NEXT.transcript.txt` | B42-2 | B3C2：进入次级任务提示符；QEMU：`/task add source=…` + `/task next` → `[admin@…][1]` + "in the background"；第二会话 terminate | PASS |
| 59 | `TC-USER-SSH-KEYS-IMPORT` | 809 | (a) | PASS | `TC-USER-SSH-KEYS-IMPORT.transcript.txt` | B42-4 | B3C2：外部公钥文件导入并清理（`/tool fetch` 投递） | PASS |
| 60 | `TC-USER-SSH-KEYS-PRIVATE-IMPORT` | 811 | (a) | PASS（修正轮） | `TC-USER-SSH-KEYS-PRIVATE-IMPORT.transcript.txt` | B42-4 | B3C2：私钥文件导入；QEMU：私钥条目在 `/user ssh-keys private` 子菜单 | PASS |

> 另：`IT-RT-01`（#6）的**静态 FIB 层**与 `TC-ROUTING-BGP-VPN` 的配置层已在 QEMU 通过，但两者都含数据面对端分量，列入 §2.2 处理。

### 2.2 QEMU 复现缺陷 / 仅配置级 / 需修复先行（5 行）

| # | Gate | 台账行 | 分类 | QEMU 最终 | QEMU 证据 | 板级批次 | 通过判据（原始定义） | 预期终态 |
|---:|---|---:|---|---|---|---|---|---|
| 3 | `IT-DHCP-01` | 1125 | (a) + 缺陷 | **REPRODUCED** | `IT-DHCP-01.transcript.txt` | **B42-1（仅修复后）** | B4 §2 #10/§5.1(7)：配置对象有效；真实 udhcpc 获 lease/续租；QEMU 判据：client status=bound + lease 非空 | 先按 S-7 修复；修复前维持 PARTIAL（真实缺陷） |
| 4 | `IT-IPV6-01` | 1127 | (a) + (c) | **REPRODUCED** | `IT-IPV6-01.transcript.txt` | **B42-1（仅修复后）** | B4 §2 #12/§5.1(3)：peer ping6、远程前缀 FIB；QEMU 判据：存在 connected `proto kernel` 前缀路由 | 先按 S-7 修复；板级 peer IPv6 路由可达性另待证；修复前 PARTIAL |
| 5 | `IT-MPLS-01` | 1129 | (a) 配置 / (b) 数据面 | **CONFIG-ONLY** | `IT-MPLS-01.transcript.txt` | B42-1 | B4 §2 #14：MPLS interface/LDP/local-mapping/forwarding-table 接受并清理；LDP 邻居/标签转发需 LDP 对端；mpls_fp WARN 观察项 | 配置级 PASS 注记；数据面 E（无 LDP 对端）；WARN 待证 |
| 6 | `IT-RT-01` | 1126 | (a) 静态 / (b) 对端 | **PASS-QEMU** | `IT-RT-01.transcript.txt` | B42-1 | B4 §2 #11：静态 FIB 到 peer loopback 3/3、peer 撤销；QEMU：静态路由在 kernel 为真实单播（`nhid … via 10.0.2.2 dev eth1 proto static onlink`），非 blackhole；撤销后消失 | 静态/撤销 PASS（板级复核）；OSPF/BGP 邻居会话 E |
| 48 | `TC-SYSTEM-BACKUP-LOAD` | 668 | (a) + RAM-only 限制 | **PASS-LOAD-REBOOT** | `TC-SYSTEM-BACKUP-LOAD.transcript.txt` | B42-4 | B3C2：备份恢复覆盖配置、export diff；QEMU：save 成功、load 接受（backup 密码提示→空密码）并触发官方 restore+reboot（串口 `compat: PID1 SIGINT, rebooting` / `reboot: Restarting system`） | 命令行为 PASS 注记；**post-restore 校验在 RAM-only/TFTP 下不可执行 → b2 E 或设计决策** |

### 2.3 证书/SCEP/特殊闭环（4 行）

| # | Gate | 台账行 | 分类 | QEMU 最终 | QEMU 证据 | 板级批次 | 通过判据（原始定义） | 预期终态 |
|---:|---|---:|---|---|---|---|---|---|
| 9 | `TC-CERTIFICATE-ENABLE-SSL-CERTIFICATE` | 823 | (c) ACME | **ENV-BLOCKED** | `TC-CERTIFICATE-ENABLE-SSL-CERTIFICATE.transcript.txt` | B42-4（或改判） | B3C2：需已签名证书并切换 www；7.26beta7 实为 ACME（`ACME certificates have moved to certificate component`，需 directory-url/DNS/EAB） | b2 E（无 ACME 服务）；若用户提供 ACME 测试服务再重跑 |
| 15 | `TC-CERTIFICATE-SCEP-SERVER-RA-RENEW` | 833 | (a) 原因待证 | **NOT-CLOSED** | `TC-CERTIFICATE-SCEP-SERVER-RA-RENEW.transcript.txt` | B42-4（REA 后） | B3C2：RA 实例存在后续期，校验新旧证书序列号/有效期；QEMU：RA 达到 status=idle，但 `ra renew` 裸命令/交互 `numbers:0`/位置参数均 `no such item (4)` | 先 REA 官方 `net` 续期路径，再判 b1/E；不得强行 PASS |
| 34 | `TC-INTERFACE-OVPN-SERVER-SERVER-EXPORT-CLIENT-CONFIGURATION` | 124 | (a)（未跑） | **NOT-RUN** | `TC-INTERFACE-OVPN-SERVER-SERVER-EXPORT-CLIENT-CONFIGURATION.transcript.txt` | B42-4 | B3C1：客户端配置导出上下文；需 server + CA/client 证书文件 | 板级 P2；预期 PASS 或 E（证书上下文） |
| 58 | `TC-TOOL-TRAFFIC-GENERATOR-INJECT-PCAP` | 774 | (a) 官方安全策略 | **B1-DENIED** | `TC-TOOL-TRAFFIC-GENERATOR-INJECT-PCAP.transcript.txt` | B42-4 | B1：真实 pcap 输入后执行 inject-pcap；QEMU：单帧以太网/IPv4/ICMP pcap 经 `/tool fetch` 投递后，inject 仍被 device-mode 拒绝（与 inject/quick/start 同类） | **b1 改判**（官方 device-mode 设计性限制），不强迫 PASS |

### 2.4 平台/模块缺口（HANG/BLOCKED，7 行）

| # | Gate | 台账行 | 分类 | QEMU 最终 | QEMU 证据 | 板级批次 | 通过判据（原始定义） | 预期终态 |
|---:|---|---:|---|---|---|---|---|---|
| 26 | `TC-INTERFACE-MACSEC-MONITOR` | 181 | (a) 内核配置阻断 | **HANG** | `TC-INTERFACE-MACSEC-MONITOR.transcript.txt` | 不排板（模块决策后） | B3C1：正确参数 + running mate 后 monitor；QEMU：`add` 挂起；`CONFIG_MACSEC is not set`、无 macsec.ko | E/H（内核配置缺口）；S-1 决策后重开 |
| 27 | `TC-INTERFACE-MESH` | 146 | (a) 模块缺口 | **HANG** | `TC-INTERFACE-MESH.transcript.txt` | 不排板（模块决策后） | B3C1：完整参数脚本化创建 mesh 实例；QEMU：`add name=…` 静默挂起，Ctrl-C 恢复 | E/H（无 6.18 mesh.ko，仅 5.6.3 vendor 件） |
| 28 | `TC-INTERFACE-MESH-PORT` | 148 | (a) 前置阻断 | **BLOCKED** | `TC-INTERFACE-MESH-PORT.transcript.txt` | 不排板 | B3C1：mesh 实例 + port；前置 mesh add 挂起 | E/H（同 mesh） |
| 29 | `TC-INTERFACE-MESH-TRACEROUTE` | 149 | (a) 前置阻断 | **BLOCKED** | `TC-INTERFACE-MESH-TRACEROUTE.transcript.txt` | 不排板 | B3C1：mesh 实例 + traceroute；前置挂起 | E/H（同 mesh） |
| 30 | `TC-INTERFACE-OVPN-CLIENT` | 118 | (a) 模块缺口 | **HANG** | `TC-INTERFACE-OVPN-CLIENT.transcript.txt` | 不排板（模块决策后） | B3C1：OVPN 配置/文件创建 client；QEMU：`add` 静默挂起；`CONFIG_OVPN is not set`、仅 5.6.3 ovpn.ko | E/H（内核/专有模块缺口） |
| 31 | `TC-INTERFACE-OVPN-CLIENT-IMPORT-OVPN-CONFIGURATION` | 119 | (a) 前置阻断 | **BLOCKED** | `TC-INTERFACE-OVPN-CLIENT-IMPORT-OVPN-CONFIGURATION.transcript.txt` | 不排板 | B3C1：.ovpn 文件导入；前置 client 栈挂起 | E/H（同 OVPN） |
| 32 | `TC-INTERFACE-OVPN-CLIENT-MONITOR` | 120 | (a) 前置阻断 | **FAIL（add 挂起）** | `TC-INTERFACE-OVPN-CLIENT-MONITOR.transcript.txt` | 不排板 | B3C1：活实例 monitor；前置 add 挂起 | E/H（同 OVPN） |

> 备注：`TC-INTERFACE-OVPN-SERVER-MONITOR`（#33）QEMU PASS，因为 server 侧只需配置对象；客户端数据面同样受 `CONFIG_OVPN` 缺口影响，板级客户端的真实会话仍不可用。

### 2.5 板级专用 / 环境敏感（3+1 行）

| # | Gate | 台账行 | 分类 | QEMU 最终 | QEMU 证据 | 板级批次 | 通过判据（原始定义） | 预期终态 |
|---:|---|---:|---|---|---|---|---|---|
| 23 | `TC-INTERFACE-ETHERNET-RESET-MAC-ADDRESS` | 19 | (b) | QEMU-LIMITED | `TC-INTERFACE-ETHERNET-RESET-MAC-ADDRESS.transcript.txt` | B42-4（lan2，非管理口） | B3C1：会改写端口 MAC；计划：选非管理口 lan2，记录原 MAC，测试后恢复；lan4 不参与 | PASS（板级真实驱动）；QEMU virtio `set mac` 静默无效，不能替代 |
| 53 | `TC-SYSTEM-SSH` | 685 | (b) 外部目标 | NOT-RUN | （未运行，无 transcript；QEMU 无免凭据目标） | B42-4 | B3C2：SSH 客户端命令，需目标主机；计划以 ax3lab 为一次性目标 | PASS/E（取决于目标认证交互；不写凭据） |
| 54 | `TC-SYSTEM-SSH-EXEC` | 714 | (b) | NOT-RUN | （未运行，无 transcript） | B42-4 | 同上，远程执行并校验返回 | PASS/E |
| 56 | `TC-SYSTEM-TELNET` | 686 | (b) | NOT-RUN | （未运行，无 transcript） | B42-4 | B3C2：Telnet 客户端命令，需目标主机 | PASS/E |

### 2.6 占位（不在 58 行内，由并行根因轨负责）

| # | Gate | 台账行 | 状态 |
|---:|---|---:|---|
| 1 | `IT-BR-01` | 1139 | **PLACEHOLDER**：B42-1 预留槽；依赖并行根因轨的洁净拓扑设计（`wp12s10_itbr01_rx_burst_rea.md` 的 E1） |
| 2 | `IT-BR-02` | 1119 | **PLACEHOLDER**：B42-1 预留槽；依赖 IT-BR-01 的 vlan-filtering 地址闭环（E3） |

---

## 3. QEMU 预验证：结果、transcript 与机制发现

### 3.1 运行与证据

- 55 个 Gate、76 条 verdict（含修正轮）；每条 verdict 的原始命令/输出在 `$E/<GATE>.transcript.txt`，append-only 原始判定在 `$E/results_qemu.jsonl`，最终判定与历史在 `$E/SUMMARY_FINAL.json`。
- 本批使用**自有 QEMU 实例**，无 bonding 预载，精确 PID 清理；临时 HTTP 服务器（`/tool fetch` 投递密钥/pcap）在测试后按精确 PID 停止并删除临时目录。
- 修正轮（harness 自身缺陷，均已在 `results_qemu.jsonl` 留痕并在 `SUMMARY_FINAL.json` 覆盖）：
  1. **transcript 累积**：首版把整批记录写进每个 gate；已按 verdict 切片，首轮归档 `$E/pre_fix_20261204/`。
  2. **SCEP grant 定位**：首轮 grant 了 index 0（RA 事务），客户端请求（index 1）仍 pending；修正轮 grant 客户端请求后证书 status=idle，PASS。
  3. **密钥生成/文件可见性**：guest `ssh-keygen` 实为 dropbear（不支持 `-b/-N`）；RouterOS `/file` 与 guest rootfs 不同命名空间；改用 `/tool fetch` 从临时 HTTP 服务器投递密钥。
  4. **私钥子菜单**：私钥条目在 `/user ssh-keys private`，不在 `/user ssh-keys`；修正后 PASS。
  5. **host-key 导入**：需确认 `[y/N]=y`，且只接受 **PKCS#8**（"BEGIN PRIVATE KEY"）；PKCS#1 报 `unable to load key file`；用新密钥修正后 PASS。
  6. **CSR/export**：首轮早期 Ctrl-C 取消了带分页的生成/签名；延长超时后 CSR 文件与 signed 导出均成立。
  7. **task next**：任务视图会话关闭会带走任务；改用双会话（A 进入任务视图，B terminate/print）后 PASS。
  8. **backup load**：命令先问备份密码（空密码→回车），再触发 restore+reboot；已按此复现。

### 3.2 关键机制发现（均有 transcript/schema 证据）

| 发现 | 证据 |
|---|---|
| 7.26beta7 **无 `/routing/keyring`**；BFD configuration 直接接受 `interfaces/min-tx/min-rx/multiplier` | `TC-ROUTING-BFD-CONFIGURATION.transcript.txt`；官方 `.mem` 树 `08_full_record_tree.txt:3807-3830`（无 keyring 节点） |
| `/system/script/environment` 官方结构只有 set/remove/edit/get/print，无 add；脚本 `:global` 生成环境行 | `TC-SYSTEM-SCRIPT-ENVIRONMENT.transcript.txt`；`08_full_record_tree.txt:5370-5384`（清单已引） |
| `/task add source=…` 才是后台任务；`/task next` 进入 `[admin@…][1]` 次级提示符 | `TC-TASK-NEXT.transcript.txt` |
| `scep-renew`/`ra renew` 是**交互选择器**（打印 `numbers:` 后等待编号）；RA idle 后 renew 仍 `no such item (4)` | `TC-CERTIFICATE-SCEP-RENEW.transcript.txt`、`TC-CERTIFICATE-SCEP-SERVER-RA-RENEW.transcript.txt` |
| host-key 导入只接受 PKCS#8 PEM；需确认；regenerate 需确认 | `TC-IP-SSH-IMPORT-HOST-KEY.transcript.txt`、`TC-IP-SSH-REGENERATE-HOST-KEY.transcript.txt` |
| backup load 先问备份密码，随后 restore+reboot（内核 `reboot: Restarting system`，QEMU `-no-reboot` 退出） | `TC-SYSTEM-BACKUP-LOAD.transcript.txt`（含串口片段） |
| bridge/MSTI monitor once 输出完整状态字段；原 PARTIAL 是"是否算 PASS"的判据问题 | `TC-INTERFACE-BRIDGE-MONITOR.transcript.txt`、`TC-INTERFACE-BRIDGE-MSTI-MONITOR.transcript.txt` |
| DHCP 成对测试无 lease（25 s），同一 boot 的 PPPoE 成对会话 link established（证明 L2 路径） | `IT-DHCP-01.transcript.txt`、`TC-INTERFACE-PPPOE-CLIENT-MONITOR.transcript.txt` |
| IPv6 地址 `fd00:91::1/64` 在 kernel 只有 `fd00:91::/64 nhid … proto static`，无 `proto kernel` connected 路由（noprefixroute） | `IT-IPV6-01.transcript.txt` |
| 静态路由在 #140 为真实单播路由（`nhid … via 10.0.2.2 dev eth1 proto static onlink`），非 blackhole；撤销后消失 | `IT-RT-01.transcript.txt` |
| VRF（CONFIG_NET_VRF）与 BGP VPN 对象在 #140 可用 | `TC-ROUTING-BGP-VPN.transcript.txt` |
| PPPoE 活会话：client `link established`、`/ppp active` 10.99.0.100、server `connected`；带会话移除 server 会挂起 CLI（compat PPP lifecycle 家族） | `TC-INTERFACE-PPPOE-CLIENT-MONITOR.transcript.txt`、`TC-INTERFACE-PPPOE-SERVER-MONITOR.transcript.txt` |
| 真实 pcap 投递后 inject-pcap 仍被 device-mode 拒绝（官方安全策略） | `TC-TOOL-TRAFFIC-GENERATOR-INJECT-PCAP.transcript.txt` |
| mesh/OVPN client add 静默挂起；镜像仅有 5.6.3 vendor `mesh.ko`/`ovpn.ko`，无 6.18.60 版本；`CONFIG_OVPN`/`CONFIG_MACSEC` 未开 | 对应 transcripts；QEMU/板级 initrd 成员核对；`linux-6.18.60-realdev/.config` |
| bonding 未预载，官方 add 触发按需加载（lsmod bonding 143360），monitor 字段正常 | `TC-INTERFACE-BONDING-MONITOR.transcript.txt` |

### 3.3 证书/SCEP 本地闭环（QEMU）

已完整跑通：本地 CA（`certificate add/sign`）→ 模板 → `create-certificate-request`（CSR PEM + key PEM）→ `sign-certificate-request` → signed cert → `export-certificate`（.crt）→ `import` → `crl flush`；SCEP：`scep-server add ca-cert=… path=/scep/s10` → `ra add server-url=http://10.0.2.15/scep/s10` → `add-scep` → pending request → `requests grant` → 证书 status=idle → `scep-renew`。唯一未闭环为 RA renew（见 §2.3、§7）。

---

## 4. 板级战役设计（Boot #42+）

### 4.1 总原则与前置

- **单飞**：外部 flock `$C/.lock`；同一时刻仅一个 agent 持板；本计划按 boot 编号串行。
- **每次 boot**：G0 preflight（锁、板卡断电不可达、relay `C0 01`→`c1 …`、断电 ≥30 s、FIT/initrd/工具身份、无并发 boot driver）→ G1（`#140`、模块 Live、参数、`write-sect 0/0`）→ 测试 → G6（对象全清、`write-sect 0/0`、`/export` 对基线 0/0、串口 Oops/panic 扫描、断电 ≥30 s）。
- **拓扑**：管理链 lan4 192.168.50.136 ↔ 192.168.50.1（仅传输，不做破坏性测试）；2.5G 口（ether3）↔ OpenWrt peer（板 192.168.70.1/24、peer 192.168.70.2；peer 控制台 `/dev/ttyUSB2`，peer→板 dbgsh 2222 uid=0 作为 OOB 只读通道）；lan2↔lan3 物理短接——**同桥会环路**，涉及桥/IT-BR 的用例按并行轨的洁净拓扑设计临时改线；pon1 浮空、无 OLT。
- **串口**：relay `/dev/ttyUSB1`、console `/dev/ttyUSB0`（容器 `/dev/ttyACM1`）；每轮日志落 `$S/board42…/logs/` 并登记 `BOARD_BOOT_LEDGER.md`。
- **镜像**：默认 Boot #41 终态镜像（wp12c41，kernel #140）；若 IT-DHCP-01/IT-IPV6-01 的 S-7 修复先落地，则用修复后的新 FIT（必须重新登记身份哈希）。
- **R-10**：每行判定必须带 CLI/串口/计数/REA 证据；负结果保留；**不强迫 PASS**。

### 4.2 批次总表

| 批次 | 目的 | 行（清单 #） | 前置 | 预计时长 | 主要判据 |
|---|---|---|---:|---|---|
| **B42-1** | P0 数据面/路由回归 + IT-BR 占位 | IT-BR-01（占位）、IT-BR-02（占位）、IT-DHCP-01（仅修复后）、IT-IPV6-01（仅修复后）、IT-RT-01、IT-MPLS-01 | 2.5G peer 链路、OOB dbgsh、按 IT-BR 设计改线；IT-DHCP/IPv6 需先有 S-7 修复并通过 QEMU | 60–75 min | B4 原始定义 + QEMU 细化判据（见 4.3） |
| **B42-2** | CLI/系统/路由快速闭环 | 43、44、46、47、49、50、51、52、55、57、45（配置级） | 干净 boot；无特殊拓扑 | 30–40 min | QEMU 已跑通序列 + 原始 B2/B3C1/B3C2 判据 |
| **B42-3** | 监视器 + 绑定 + 桥 | 18、19、20、21、24、25、33、37、38、39、40、35、36 | PPPoE 用 KG-05（board15/16 已验证的 profile/secret/peer 命令）；桥用空桥 + MSTI；binding 用非管理从口 | 35–45 min | B1/B3C1 + 活实例/活会话判据 |
| **B42-4** | 证书/SCEP/密钥/系统特殊 | 7、8、10、11、12、13、14、16、17、22、41、42、59、60、48、23、53、54、56、34、9、15、58 | 本地 CA/模板；SCEP 本地 URL；`/tool fetch` 或一次性密钥文件的板级等价投递（不写凭据）；lan2 非管理口；ax3lab 目标；真实 pcap 文件（`/tool fetch` 从 ax3lab 投递，不写凭据） | 60–75 min | B3C2/B3C1/B2 + QEMU 序列；enable-ssl/RA renew 见 §7；inject-pcap 预期 device-mode 拒绝 |
| **B42-5（可选）** | 模块缺口一次负向确认 | 26、27、28、29、30、31、32 | 仅在用户要板级负向证据时；有界、准备 Ctrl-C/断电 | 20 min | 复现 add hang；不消耗多次 boot |
| **B42-6（可选）** | OVPN server export 证书上下文 | 34 | 本地 CA + client 证书文件；server 对象 | 15 min | B3C1 导出命令 |

### 4.3 每行板级通过判据（细化）

**B42-1（数据面/路由）**

- `IT-BR-01`（占位）：按并行根因轨的 E1 设计（无短接 + peer 可路由到 br0 的洁净拓扑；peer/board/switch 三侧状态；1/1→3/3 序列）。本计划不设计，仅预留 Boot 窗口与依赖。
- `IT-BR-02`（占位）：在 IT-BR-01 的 vlan-filtering 地址闭环之后，测 tagged VLAN100 双向与 frame-types/ingress-filtering 计数；依赖并行轨 E3。
- `IT-DHCP-01`：**仅当 S-7 修复已通过 QEMU** 才排；判据：板内 DHCP server 配置 → peer `udhcpc` 获取 lease、续租、lease 表非空；relay 端到端如有对端则另记。修复前不得用"重跑仍失败"消耗板时。
- `IT-IPV6-01`：**仅当 S-7 修复已通过 QEMU** 才排；判据：配置 fd00:91::1/64 后 kernel 出现 connected `proto kernel` 路由；peer ping6 与远程前缀 FIB；板级 peer 的 IPv6 路由可达性需现场确认（历史路由级 0/3）。
- `IT-RT-01`：静态 FIB 到 peer loopback（初始 3/3）、peer 撤销（0/2 的历史缺陷需复核是否被 F1/F2 修复）、恢复；OSPF/BGP 邻居/会话仍 E（无对端）。
- `IT-MPLS-01`：MPLS interface/LDP interface/local-mapping/forwarding-table 配置与清理；LDP neighbor 需对端（E）；`mpls_fp` sysfs WARN 观察（`dmesg | grep fp_mpls_counter`）。

**B42-2（CLI/系统/路由）**

- 逐字使用 QEMU 已跑通命令；判定：
  - `TC-TASK-NEXT`：`/task add source=":delay 120s"` → `/task print` 显示任务 → `/task next` 进入 `[admin@…][1]` 次级提示符（"Terminal does not support this display mode / Executing … in the background"）；第二会话 `/task terminate 0`。
  - `TC-ROOT-QUIT`：次级 SSH 会话 `/quit` 关闭；主会话仍可 `/system identity print`。
  - `TC-ROUTING-BFD-CONFIGURATION`：`/routing bfd configuration add interfaces=… min-tx=100ms min-rx=100ms multiplier=3` → print → remove → print 空。
  - `TC-ROUTING-FILTER-TEST-AS-PATH-REGEXP`：`regexp="^65001" as-path=65001,65002` → `match`；`^65009` → 不匹配。
  - `TC-ROUTING-STATS-PROCESS-KILL`：进程表取 index（如 rip）→ `kill <index>` → 表重读（进程重启/新 PID 可接受）。
  - `TC-SYSTEM-CHECK-INSTALLATION`：≥120 s 有界 + 分页处理；记录 `status/checked` 与 `damaged system package: bad image`（RAM initrd 语义）。
  - `TC-SYSTEM-DASHBOARD-SETTINGS/SHOW/SUP-OUTPUT`：有界 + Ctrl-C；字段/进度断言同 QEMU。
  - `TC-SYSTEM-SCRIPT-ENVIRONMENT`：脚本 `:global` → environment print/set/remove。
  - `TC-ROUTING-BGP-VPN`：`/ip vrf add interfaces=<非管理口>` → kernel VRF 设备 → BGP instance + vpn 对象 → print → 清理；BGP 会话 E。

**B42-3（监视器）**

- `TC-INTERFACE-BONDING-MONITOR`：官方 CLI `add name=… slaves=<非管理口>`（**不预载 bonding.ko**，按需加载）→ `monitor … once` 返回 mode/slaves 等；remove；从口恢复。
- `TC-INTERFACE-BONDING-MONITOR-SLAVES`：`monitor-slaves` 连续命令，有界 + Ctrl-C；记录 slave 列表/计数。
- `TC-INTERFACE-BRIDGE-MONITOR` / `MSTI-MONITOR`：空桥（protocol-mode=none）→ `monitor once`，断言 state/current-mac-address/bridge-id/root-bridge/port-count；MSTI：mstp 桥 + msti identifier=1 → state/identifier/bridge-id。**判据以字段为准，不再要求 tabular counters。**
- L2TP/PPTP/SSTP/OVPN server monitors：官方 CLI 建实例（connect-to 用文档地址、user/pass 用一次性值）→ `monitor [find] once` 断言 status/user；remove。
- `PPPoE client/server monitors`：用 KG-05 已验证的 PPPoE client/server 会话（board15/16）→ client monitor `link established`、`/ppp active` 地址、server monitor `connected/user/caller-id`。**预期 lifecycle 楔死家族**：会话建立后不要在同一 CLI 里移除 server（会挂起）；按 Boot #19/#22 经验，记录后重启清理。

**B42-4（证书/SCEP/密钥/系统）**

- 证书链：严格按 QEMU 序列（CA `add/sign` → 模板 → CSR → sign-cert-request → signed cert → export → import → crl flush）。判据：对象 flags（K/A/I/T）、文件存在、导入计数、flush 返回。
- SCEP：`scep-server add ca-cert=<CA> path=/scep/s10` → `ra add server-url=http://<板地址>/scep/s10 template=<tpl>` → `add-scep` → 轮询 `requests` pending → `grant <客户端请求 index>` → 证书 status=idle → `scep-renew <name>`。判据：pending→granted、issuer=CA、status=idle、renew 无 failure。
- 密钥：`/user ssh-keys import`（公钥文件）；`/user ssh-keys private import`（**私钥条目在 `/user ssh-keys private`**）；`/ip ssh import-host-key`（**PKCS#8 PEM + 确认 y**）；`/ip ssh regenerate-host-key`（确认 y）；判据：条目出现/清理、host-key 指纹变化 + 新登录成功。
- `TC-SYSTEM-BACKUP-LOAD`：save → 加标记地址 → load（备份密码空回车）→ 记录 restore+reboot；**post-restore 校验在 RAM-only/TFTP 下不可执行**，按 b2 E 或设计决策处理。
- `TC-INTERFACE-ETHERNET-RESET-MAC-ADDRESS`：选 lan2（非管理口）；记录原 MAC → 重写/复位 → 恢复；判据：命令执行、原 MAC 恢复、lan4 不参与。
- `TC-SYSTEM-SSH/SSH-EXEC/TELNET`：以 ax3lab 为一次性目标；命令 argv/stdin 不写凭据；判据：连接/执行返回码与输出；若认证交互不可自动化则 E 并保留 transcript。
- `TC-CERTIFICATE-ENABLE-SSL-CERTIFICATE`：先确认 ACME 服务可用性；无则按 b2 E 记录（不得伪造切换 www 的证据）。
- `TC-CERTIFICATE-SCEP-SERVER-RA-RENEW`：先按 §7 做 REA；板级只执行 REA 确认后的形式，判据为 RA 证书新旧序列号/有效期。
- `TC-TOOL-TRAFFIC-GENERATOR-INJECT-PCAP`：把一次性 pcap 经 `/tool fetch`（或 lab 文件投递）放入 RouterOS file 命名空间 → `inject-pcap interface=<非管理口> pcap-file=…`；若仍为 `not allowed by device-mode`，按 b1 记录（与 inject/quick/start 同类），不消耗额外恢复动作。

**B42-5（可选，模块负向确认）**

- mesh/OVPN/macsec：官方 CLI add 有界执行，观察静默挂起/错误；与 QEMU 对照；记录 `dmesg`/模块清单；不强行 PASS。

### 4.4 时间/资源估算与依赖

- B42-1 60–75 min（IT-BR 改线占大头）；B42-2 30–40；B42-3 35–45；B42-4 60–75；可选项 B42-5/B42-6 各 15–20。合计约 3.5–4.5 h + 恢复/重试余量。
- 依赖顺序：IT-BR-01/02（并行轨）→ IT-BR-02 依赖 IT-BR-01；IT-DHCP-01/IT-IPV6-01 依赖 S-7 修复 + QEMU 复验；SCEP-RA-RENEW 依赖 REA；模块缺口行依赖模块决策；其余可并行分批但受单飞锁串行。
- 每次 boot 独立断电 ≥30 s；不写 flash；不做 saveenv；lan4 仅管理链。

---

## 5. 预期台账终态（战役结束后）

| 组 | 行数 | 预期 | 依据 |
|---|---:|---|---|
| QEMU 纯 PASS 组（§2.1 的 37 行；BGP-VPN/备份另计） | 37 | 板级复核 → **追加 PASS**（带板级 CLI/串口证据） | QEMU 已通过；板级只做复核（S-5） |
| IT-RT-01 | 1 | 静态/撤销 **PASS**；OSPF/BGP 邻居 **E** | QEMU 真实路由；板级对端限制 |
| TC-ROUTING-BGP-VPN | 1 | 配置级 **PASS**；BGP 会话 **E** | QEMU VRF/BGP VPN 对象通过 |
| IT-MPLS-01 | 1 | 配置级 **PASS 注记**；数据面 **E**（无 LDP 对端）；WARN 待证 | B4 定义 |
| IT-DHCP-01 / IT-IPV6-01 | 2 | 修复前 **PARTIAL**（真实缺陷）；S-7 修复 + QEMU 复验 + 板级复核后 **PASS** | QEMU REPRODUCED |
| 模块缺口（mesh×3、OVPN client×3、macsec） | 7 | **E/H**（平台/模块不可用），附 QEMU HANG/BLOCKED 证据；模块决策后重开 | `CONFIG_OVPN`/`CONFIG_MACSEC` 未开、无 6.18 mesh/ovpn |
| TC-CERTIFICATE-ENABLE-SSL-CERTIFICATE | 1 | **E（b2，ACME 环境受限）** | QEMU ENV-BLOCKED |
| TC-CERTIFICATE-SCEP-SERVER-RA-RENEW | 1 | REA 后 **E 或 b1**；不得强行 PASS | QEMU NOT-CLOSED |
| TC-TOOL-TRAFFIC-GENERATOR-INJECT-PCAP | 1 | **b1 改判**（官方 device-mode 策略，设计性 PARTIAL/E） | QEMU B1-DENIED + 真实 pcap |

> 注：该表合计 37+1+1+1+2+7+1+1+1+1+1+3+1 = 58。
| TC-SYSTEM-BACKUP-LOAD | 1 | 命令行为 PASS 注记；**post-restore b2 E**（RAM-only/TFTP） | QEMU PASS-LOAD-REBOOT |
| TC-INTERFACE-ETHERNET-RESET-MAC-ADDRESS | 1 | 板级 **PASS**（lan2，记录/恢复原 MAC） | B3C1 + 板级真实驱动 |
| TC-SYSTEM-SSH / SSH-EXEC / TELNET | 3 | 板级 **PASS**，或认证交互不可自动化时 **E** | B3C2 定义 |
| TC-INTERFACE-OVPN-SERVER-SERVER-EXPORT-CLIENT-CONFIGURATION | 1 | 板级 P2 **PASS/E** | B3C1 定义 |
| IT-BR-01 / IT-BR-02 | 2（范围外） | 由并行根因轨裁定；本计划只保留占位槽 | 并行轨设计 |

**原则**：以上为预期，不是承诺；任何行只有在**板级证据齐全**时才追加 PASS；QEMU 已复现的失败、模块缺口、ACME/备份恢复等环境限制一律以新证据改判（E/H/b1），符合 R-10 "失败/负结果照常保留"。

---

## 6. 证据清单与自校验

- `$E/QEMU_ENV.txt`：QEMU 环境身份（kernel/initrd/DTB/端口/网卡/无 bonding 预载/精确 PID 清理/凭据脱敏声明）。
- `$E/<GATE>.transcript.txt`：55 份逐 gate transcript（命令 + 原始输出）。
- `$E/results_qemu.jsonl`：76 条 append-only verdict（含修正轮）。
- `$E/SUMMARY_FINAL.json`：最终判定 + 历史 + 修正覆盖表。
- `$E/SHA256SUMS.wp12s10_rerun`：本计划 + 上述证据的 SHA-256 清单（自校验 `sha256sum -c`）。
- 凭据纪律：RouterOS 管理口令进程内派生、未落盘；测试口令/挑战口令在证据中 `<REDACTED>`；私钥正文未进入任何证据（仅格式说明文字含 "BEGIN … PRIVATE KEY" 字样）；临时密钥目录已删除。

复核命令（服务器）：

```sh
cd $E && sha256sum -c SHA256SUMS.wp12s10_rerun
python3 - <<'EOF'
import json; d=json.load(open('SUMMARY_FINAL.json'))
print(d['_meta'])
EOF
```

---

## 7. 待证（S-10：无 REA 证据不得下设计/修复结论）

1. **mesh/OVPN 客户端 add 静默挂起的确切卡点**：是 5.6.3 vendor 模块的 ABI 加载失败、用户态等待内核设备、还是其他路径；需 REA 官方 `net` + `/nova/bin/mesh`/OVPN 相关组件确认。已证事实：仅 5.6.3 `mesh.ko`/`ovpn.ko`，无 6.18.60 版本；`CONFIG_OVPN` 未开。
2. **macsec**：`CONFIG_MACSEC` 未开；是否纳入 S-1 内核配置增量、以及 EN7581 是否需要硬件 offload，待用户/设计裁定。
3. **`IT-DHCP-01` 根因**：QEMU 已复现"dhcp daemon 不消费 CLI 配置"（无 lease，lease 表空）；具体交付链（net→daemon）需 REA 官方 net 的 dhcp 配置下发路径。
4. **`IT-IPV6-01` 修复设计**：kroute 需发布 IPv6 connected/prefix 路由；QEMU 证据（`nhid … proto static`、无 `proto kernel`）是修复目标；实现按 S-7 五步。
5. **`TC-CERTIFICATE-SCEP-SERVER-RA-RENEW`**：RA idle 后 `ra renew` 仍 `no such item (4)`；需 REA 官方 `net` 的 renew 选择器/事务路径，判定 b1 官方行为还是缺陷。
6. **`mpls_fp` sysfs WARN**：QEMU 配置级未复现（`dmesg | grep -c fp_mpls_counter` = 0）；route_LDP/mpls_fp 的加载路径与重复 sysfs 创建机制待 REA。
7. **backup-load post-restore**：RAM-only/TFTP 下备份文件不持久，restore 结果不可见；是否接受"命令行为 PASS + b2 E"或引入持久后端，待用户决策。
8. **板级 IPv6 路由对端可达性**：链路本地 5/5 已证，但路由/前缀级历史 0/3；修复后需现场确认 peer 的 IPv6 路由配置。
9. **2.5G 速率**：peer 的 2.5G 能力/协商速率未确认（影响 IT-DP-02 类速率证据，不影响本 58 行的 CLI 判定；OOB 控制链可用性需现场确认）。
10. **OVPN server export 证书上下文**：需 server + CA/client 证书文件；QEMU 未跑，板级 P2 或后续 QEMU 补跑。

---

## 8. 复现命令（摘要）

```sh
# QEMU（服务器；自有实例；无 bonding 预载）
/home/free/xg-ros/qemu-xg/wp12s10rerun_run.sh start
# 证据目录
$E=/home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod/realdevice_merge/staging/wp12/partial_closure/qemu_rerun_evidence
# 逐 gate transcript / 最终判定
ls $E/*.transcript.txt
python3 -c 'import json;d=json.load(open("'$E'/SUMMARY_FINAL.json"));print(d["_meta"])'
# 台账 latest-by-id 复算（只读）
cd $C && python3 - <<'EOF'
import json
rows={}
for i,ln in enumerate(open('results.jsonl'),1):
    d=json.loads(ln); rows[d['id']]=(i,d)
print(len(rows), sum(1 for v in rows.values() if v[1]['status']=='PARTIAL'))
EOF
```

**声明**：本文件为服务器侧战役准备交付；未上板、未改 `results.jsonl`/`results.csv`/`B*_REPORT.md`/`P_REGISTER`/`KNOWN_GAPS`、未 git、未写 flash。QEMU 证据为 S-5 预验证，不替代板级 PON R6 硬件证据。

---

（完）
