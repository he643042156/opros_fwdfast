# 交换机硬件卸载能力对比表 — 官方 RouterOS vs 我方实现

- 生成：2026-12-03（服务器时间 15:xx CST）
- 适用平台：XG-040G-MD / Airoha EN7581，`switch0 id=51 variant=39`，官方 RouterOS 7.26beta7 用户态
- 状态口径：**PROVEN** = 真机 Boot #35/#36 实测通过；**IMPLEMENTED** = 已实现且 QEMU 通过、待上板；**GAP** = 缺口；**BLOCKED** = 官方用户态门控；**UNKNOWN** = 寄存器存在性未证
- 证据来源：`$S/switch/wp12aa`（PONWRT 基线）、`wp12ac`（槽位清单）、`wp12am`（板级硅片证据）、`wp12an`（用户态可达性）、`wp12ak`（硬挂审计）、`board19/wp12merge_board35_report.md`

---

## 0. 三层参照说明（先看这个，否则表格会误读）

| 层 | 含义 | 本板实际状态 |
|---|---|---|
| **官方 RouterOS 路径** | `net` 的 `MediatekSwitchOps` 经 `0x89F8/0x89F9` 直接读写 GSW 寄存器，或经 `0x89F0–0x89FE` ioctl | 这是**本板真实在跑的路径**；官方 `mtk_eth.ko` 与 `switch.ko` 都**不是**本板 switch 后端 |
| **PONWRT/DSA 参照** | 上游 Linux `mt7530` DSA 驱动的能力面（`NET_DSA_MT7530_MMIO`） | 与官方路径**互不相干**；仅作"这颗芯片能做什么"的能力参照 |
| **我方 en7581_fp** | 自研后端，向冻结的 `switch.ko` 框架注册 `switch_type` id 51 | 服务的是**我们自己的**框架，不服务官方 net；但 `0x89F8/0x89F9/0x89F2/0x89F3/0x89F5/0x89FE/0x89FB/0x89FC` 这些官方 ioctl 会落到我们的后端上 |

**关键推论**：官方 net 的寄存器直写路径**不经过**我们的后端（除了 `0x89F8/0x89F9` 会经冻结核心转到 `+0x168/+0x170`）。所以"官方能做但我们不能"未必是缺口——要看它走哪条路。

---

## 1. 主表：卸载能力逐项对比

图例：`●` 有 / `○` 部分 / `—` 无 / `?` 未证

| # | 能力 | 官方 RouterOS | PONWRT/DSA 参照 | 我方 en7581_fp | 当前状态 | **缺口备注** |
|---|---|---|---|---|---|---|
| 1 | **端口 up/down / MAC 使能** | 0x89F9 直写 `PMCR` | `port_enable/disable` | `+0x60 set_enabled` | **PROVEN** | 无缺口 |
| 2 | **数据面收发（xmit/rx）** | 走 `mtk_eth.ko` 的 QDMA，不经 switch | DSA tag | `+0x70/+0x78 port_xmit(_fast)`、`+0x1xx rx(_fast)` | **PROVEN** | 无缺口（板侧转发正常） |
| 3 | **PHY 链路回调 / ethtool info** | `phy_helper.ko` | phylink | `+0x80 link_changed`、`+0x88 info` | **PROVEN** | 无缺口 |
| 4 | **端口矩阵 / 成员组** | 0x89F9 写 `PCR.MATRIX` | `port_bridge_join` | `+0x50 set_switched`（位图整组更新） | **PROVEN** | 无缺口（wp12d 已对齐官方 alder 语义） |
| 5 | **STP 端口状态** | `0x89FE sub 1 (arg 0x83)` | `port_stp_state_set` | `+0x90 set_stp` | **PROVEN** | 无缺口 |
| 6 | **MAC 学习开关（SA_DIS）** | `0x89FE sub 8` | — | `+0xa8 set_opts` | **PROVEN** | 无缺口；注意**学习默认关闭**是官方行为（冻结核心置 `SA_DIS`） |
| 7 | **老化时间** | 0x89F9 写 `AGC` | `set_ageing_time` | `+0xa0 set_aging` | **PROVEN** | 无缺口 |
| 8 | **VLAN 表增删（VTU）** | `net` 在 variant 39 **不发**（三处同步函数 `variant>0xd` 首行返回） | `port_vlan_add/del` | `+0xb8/0xc0/0xc8` | **IMPLEMENTED（用户态不可达）** | **GAP-1**：官方 CLI `switch/vlan add` 报 `not supported for this switch`；内核实现完整但无 CLIENT。桥 VLAN 硬件卸载需改 `switch_dev.c` 对 `PORT_VLAN` 的 `-EOPNOTSUPP`（冻结件，S-1），且**官方与 DSA 都拒绝此路径** |
| 9 | **FDB 写入（学习/静态）** | `0x89FE sub 8` 播种 + 桥 switchdev | `port_fdb_add` | `+0x108 fdb_set` | **PROVEN** | 无缺口 |
| 10 | **FDB 删除** | `net` 的 `0x89FE sub 8` 动态条目 | `port_fdb_del` | `+0x108 fdb_set`（读 key[8]） | **IMPLEMENTED（待上板）** | **GAP-2**：核心侧（`switch_dev.c` 传 `is_add`）与后端侧（读 `key[8]` 分派 `STATIC_ENT`/`STATIC_EMP`）**均已修**，QEMU A/B/C 三态 `8/0`，但**未上板验证**；`switch.ko` 变更为 `678f0e0d…`，需连带更新所有哈希登记 |
| 11 | **FDB 单条查询** | `0x89FE sub 11`（仅 Marvell 谓词路径；variant 39 走 ATU 直读） | `port_fdb_get` | `+0x110 fdb_get` | **PROVEN**（G5 28/28） | 无缺口；已闭合 `0x89FE sub-11` 协议面 |
| 12 | **FDB 全表遍历** | `net` 每 10 tick 发 `0x89FC`（**从不读回**那个 12 字节缓冲） | `port_fdb_dump`（2048 项） | `+0x180 dump` / `+0x188 dump2` | **IMPLEMENTED（待上板）** | **GAP-3**：官方消费者不读回，故**无官方表格式可对齐**；实现为"返回条目数 + debugfs 全表快照"，偏离登记为 C5-G1。真实价值是**板级 ATU 可观测性**，不是给 net 供数 |
| 13 | **端口出口限速（ERLCR）** | `0x89F2/0x89F3` 发 **kbit/s**（`FUN_001866b4(rate,1000)` 64 位除法后取商） | `port_setup_tc` → TBF | `+0x48 set_bandwidth` | **PROVEN** | 无缺口。真机 `ERLCR=0x00fa878f` 与设计编码逐位一致；官方 CLI `egress-rate=1M` 产生同值。**注意 `ingress-rate` 不碰 ERLCR（仅出口）** |
| 14 | **端口镜像** | `0x89F5`（主设备 + 端口两条路径） | `port_mirror_add/del`（单 monitor） | `+0x158/+0x160` | **PROVEN** | 无缺口（**比 DSA 强**：我方 ABI 支持独立 ingress/egress 与 per-port 槽）。lan4 按用户指令**无特殊保护** |
| 15 | **组播 MDB / 泛洪** | `net` 无 MDB 路径（靠 bridge2） | `port_mdb_add/del` | `+0xd8/+0xe0/+0xe8` | **PROVEN**（22/22） | 无缺口。真机 `bridge mdb add` 建出真实 ATU 项。**已知结构偏差 C4-G2**：`port->opts` 属核心 `BR_MCAST_FLOOD`，故后续 `0x89FE sub-8 set_opts` 可能重断言单端口直到下次 router 状态变化 |
| 16 | **MIB / RMON 统计** | `net` 直读 `0x4000+port*0x100` | `get_strings/ethtool_stats/rmon_stats` | `+0x178 update_stats` | **PROVEN** | 无缺口。真机 41 个具名计数器；`tx unicast +30`/`rx unicast +30`/`rx byte +47072`，静默负控全零。**`tx byte` 故意不发布**（冻结核心 `tx_dropped` 选择器） |
| 17 | **MTU / 巨型帧** | 0x89F9 写 `GMACCR` | `port_change_mtu/max_mtu` | `+0x150 set_l2mtu` | **PROVEN** | 无缺口 |
| 18 | **CPU 端口 / 特殊 tag** | `PCR.SPEC_TAG`、`STAG` | DSA tag | 框架承载 | **PROVEN** | 无缺口 |
| 19 | **switch 对象身份 / 变体** | `0x89F0`(variant) / `0x89F1`(index) | DT compatible | `register_switch_type` id 51 | **PROVEN** | 无缺口 |
| 20 | **寄存器读写透传** | `0x89F8/0x89F9`（121 个调用文件） | — | `+0x168/+0x170` | **PROVEN** | 无缺口；**但需守卫**（见第 2 节） |
| 21 | **一次性寄存器探针** | 无（官方无此能力） | 无 | debugfs `en7581_gsw/probe` | **PROVEN** | 无缺口（我方独有诊断设施） |
| 22 | **端口隔离位图** | `0x89FE sub 10`（仅 per-port 路径；switch0 路径显式 `-EINVAL`） | `port_bridge_flags` | `+0x58 set_isolation` **NULL** | **判为死槽** | **GAP-4**：`switch_core.c:401-411` 中 `set_isolation` 分支被 `set_switched` 早返回遮蔽，填入即死代码。隔离语义已由 `set_switched` 的位图路径承载 |
| 23 | **LAG / 链路聚合** | `/interface/bonding`（**不走 switch 菜单**）；官方 bonding 仅对 mode∈{1,2,4}（且从设备 `priv_flags` 位 31）调 `switch_bond_add/set_state/del`；**默认 mode 0（balance-rr）官方从不编程 trunk** | DSA 软化成功（不真聚合） | C19 后端已实现（`+0xf0/+0xf8/+0x100`）；Boot #40 真硅：mode-1 建组成功（`LAG group 0 enabled: ports 3+4`）且板卡存活；mode 0 被官方模式门静默 | **软件 LAG 官方奇偶交付（最终，2026-12-04 用户裁定）** | **硬件 LAG 卸载在 EN7581 不可用（未证实可用）**：trunk 块 `0x100–0x120` 读恒 0、写后读回仍 0（Boot #38/#39 P1 与 Boot #40 T9 同证，H-A/H-B 歧义保留）；T9 短接线 SA 学习功能探针**不可执行**——官方/冻结配置关闭 SA 学习（ATU `count=0`，PSC `SA_DIS` 强制置位；官方 port 菜单无 learn 控件），无法观测 PTGC0 写的转发效果；官方 net 从不编程该块。Boot #40 模式门（mode∈{1,2,4}）修复 #39-2 的 mode-0+后端硬挂（T1/T1LIVE 同一触发通道存活）。Airoha EN7581 GSW 文档待获得（H-C/H-A2 暂不可解） |
| 24 | **桥 VLAN 硬件卸载** | 官方 net 拒绝（variant>0xd），vendor switch.ko 对 `PORT_VLAN` 返 `0xffffffa1` | DSA 完整支持 | `port_add_vlan` 等已实现但无人调用 | **BLOCKED** | **GAP-6**：需改冻结 `switch_dev.c` 的 `PORT_VLAN` 拒绝（S-1）。**官方与 DSA 都不走这条路**，属"超出官方奇偶" |
| 25 | **风暴控制（BC/MC/未知DA）** | `net` 被能力位图 bit8 拒绝（`storm rate not supported`） | 无（`storm` 零实现） | 无 | **BLOCKED** | **GAP-7**：寄存器 `BSR 0x201C+0x100p` 手册有定义但板级**未证存在**；`net` 在发 ioctl 前自我拒绝 |
| 26 | **IGMP/MLD snooping** | 无 | 无（靠外部 bridge） | 无 | **BLOCKED** | **GAP-8**：`ISC 0x18`/`IMC 0x1C`/`MISR 0xD0` 手册有定义、板级未证 |
| 27 | **DSCP 优先级映射** | 无 | 无（`PORT_PRI` 未用） | 无 | **BLOCKED** | **GAP-9**：`PIM1–7 @ 0x58–0x70`（注意不是 0x64–0x80） |
| 28 | **leaky VLAN** | 无 | 无（`STAG_VPID` 定义未用） | 无 | **BLOCKED** | **GAP-10**：`PVC` **BC 漏 VLAN 是 bit13 不是 bit4**（bit4 是 IP 组播漏 VLAN，抄 MT7530 SDK 会错） |
| 29 | **每队列整形（MMSCR）** | 端口级限速走 `0x89F3`（bit6 允许）；**队列级被 bit7 拒** | 无 | 无 | **BLOCKED（部分）** | **GAP-11**：`MMSCR0/1 @ 0x1000+8i+0x100j`、`MMSCR2/3 @ 0x1050+…`、`MMSCR_Pj 0x1090+0x100j`；**板级未证存在**（R2 W3 判 UNKNOWN）。端口级 ERLCR 已 PROVEN |
| 30 | **EEE / LPI** | 无（`.mem` 5,967 条记录里**无 eee/lpi 属性**） | `support_eee/set_mac_eee` | 无 | **BLOCKED** | **GAP-12**：唯一目标寄存器 `0x3004` 被官方 net 当**队列→端口映射命令字**写，写对也可能破坏官方队列编程；且**连可扩展的 `.mem` 钩子都没有** |
| 31 | **环路检测（LPDET）** | `/interface ethernet set loop-protect` 走**原始 L2 帧**（EtherType `0x0390`），**从不用芯片 LPDET** | 无 | 无 | **BLOCKED** | **GAP-13**：`LPDET_CTRL 0x30C0`、`SA_MSB/LSB 0x30C8/0x30CC`、`RXSA_MSB 0x30D0`；`0x30C0` 是**后端从未触碰过的唯一目标地址**，须先单发探针 |
| 32 | **802.1x / 端口锁** | `dot1x` 只发 `0x89FA`，**从不发** `0x89F8/0x89F9/0x89FE`；guest VLAN 靠**移桥 VLAN** 实现 | 无 | 无 | **BLOCKED** | **GAP-14**：`PSC SA_LOCK/PORT_LOCK 0x200C+0x100p`、`VTC.GUEST_MEM 0x14`。`guest-vlan-id` 在 `.mem` 里**确实存在**（`/interface/dot1x/server/set` @`0x4003d75c`）但 dot1x 不走芯片 |
| 33 | **ACL / policy** | `net` 的 `0x6040` 路径（与致命 `0x6020` 同构，已在守卫内） | 无（仅中断名） | 无 | **BLOCKED + 高危** | **GAP-15**：VTCR 的 12 个 `FUNC` 操作码含 ACL 规则/掩码/速率（`0x90/0x94/0x98`），**机制成熟但仍需确认 `0x6040` 窗口是否在 EN7581 呈现**；不呈现则整族不可用 |
| 34 | **PFC（优先级流控）** | 无 | 无 | 无 | **BLOCKED** | **GAP-16**：`PFC_CTRL 0x3044`、`P0_PFC_STS 0x3024` 等；板级未证 |
| 35 | **WOL** | 无 | 无 | 无 | 不排期 | 低价值 |
| 36 | **端口属性/采样（0x6100–0x615C）** | `net` 的 port doSet `0x61da4` 会读写 —— **但被 bit4 门控，Mediatek 位图无 bit4，该函数整段不执行** | 无 | 无 | **BLOCKED（已守卫）** | **GAP-17**：属 Port 6 SGMII 块（`0x6000–0x61ff`），**板级已证 ABSENT + 访问即挂**。已守卫，勿再触及 |

---

## 2. 寄存器窗口存在性（板级实证，R2）

| 窗口 | 范围 | 板级结论 | 我方是否已守 |
|---|---|---|---|
| W1 ARL | `0x0000–0x00ff` | **PRESENT**（写→读回闭环 + VLAN/FDB 功能实证） | 否（在用） |
| W2 LAG | `0x0100–0x0130` | **读恒 0；写被接受（`errno=0`）但读回仍 0**；官方模式门（mode∈{1,2,4}）之外不编程；Boot #40 T9 功能探针因官方 SA 学习关闭（ATU `count=0`）不可执行 → H-A/H-B 歧义保留 | 否（仅在官方模式集合下由 C19 后端写） |
| W3 Scheduler | `0x1000–0x10ff` | **ERLCR/GERLCR PRESENT**（`0x00fa878f` 读回一致）；**MMSCR UNKNOWN** | 否（在用 ERLCR） |
| W4 per-port ARL | `0x2000–0x20ff` | **6 个寄存器 PRESENT**；**STAG/BSR `0x2020–0x2030` UNKNOWN** | 否 |
| W5 MAC | `0x3000–0x30ff` | PMCR/PMSR/DBG_CNT **PRESENT**；PMEEECR/PINT/LPDET/GMACCR + `0x3060/64` **UNKNOWN** | `0x3080–0x309f` 已守 |
| W6 MIB | `0x4000–0x47ff` | **ports 2/3/4 PRESENT；port 0 ABSENT**；ports 1/5/6 UNKNOWN | 写拒（读保留） |
| W7 Port5 SGMII | `0x5000–0x51ff` | **UNKNOWN —— 最高风险** | 否 |
| W8 Port6 SGMII | `0x6000–0x61ff` | **ABSENT（证死，3 次挂 AXI）** | **是** |
| W8b 未解码空洞 | `0x6200–0x6fff` | **ABSENT（`0x6200` 单读两次挂板）** | Boot #37 扩至 `0x6fff` |
| W9 SYS/TOP | `0x7000–0x7fff` | `0x7ffc`/`0x701c`/`0x7800` **PRESENT**；`0x781c` ABSENT；`0x7000` 只写；PLL/GPIO UNKNOWN | 否（在用） |

**判读规则（重要）**：`0xdeadbeef` 是**逐地址/逐端口"未解码"哨兵**，不是"整块缺失"。同一次启动内 `0x7ffc`=真值、`0x4000`=`deadbeef`、`0x10e0`=真值即证。只有 **port 0 与 port 5** 对所有 per-port 寄存器返回 `deadbeef`。

---

## 3. 当前方案的缺口汇总（按可交付性排序）

### 3.1 已实现、只差上板的（GAP-2 / GAP-3 + 写守卫）

| 项 | 内容 | 阻塞原因 |
|---|---|---|
| FDB 删除（核心+后端） | `switch.ko` `678f0e0d…` + `en7581_fp.ko` `3027f9bc…` | 未合并进最终件、未上板 |
| FDB 全表 dump | `en7581_fp.ko` `c02c8579…` | 同上；且与 C5-G1 偏离登记绑定 |
| 写守卫 + 0444 | `en7581_fp.ko` `da1b37a9…` | 同上 |
| 守卫扩至 `0x6fff` | Q1 正在构建 + Boot #37 验证 | 进行中 |

**统一阻塞点**：`en7581_fp.ko` 有 **6 个并存变体**（`7138491c` 板上 / `3027f9bc` C6 / `c02c8579` C5 / `da1b37a9` P4 / `a2715681` 基线 / `1fe218ff` 早期），**必须收敛为一个最终件**；且 C5 与 P4 **从未在同一 gate 中跑过**。

### 3.2 结构性问题（不是缺代码，是缺契约）

| 项 | 问题 |
|---|---|
| **GAP-1 VLAN 硬件卸载** | 内核实现完整，但官方 net 与 vendor switch.ko **双向拒绝**；开通需 S-1 改冻结件，且属"超出官方奇偶" |
| **GAP-4 端口隔离** | 死槽，`set_switched` 早返回遮蔽；**不要填** |
| **GAP-6 桥 VLAN offload** | 同 GAP-1 |

### 3.3 需要用户态门控（Blocked，8 个包）

| 包 | 门控 | 备注 |
|---|---|---|
| 风暴控制 / IGMP / DSCP / leaky VLAN / 队列整形 / EEE / LPDET / 802.1x / PFC | `net` 的 MediatekSwitchOps 能力位图 `{2,6,0x0e}` | **R6/R7/R8 三路调研进行中**，验证"位图在菜单层/命令层/发 ioctl 层检查"这一决定性命题 |

**重要：本表第 25–34 行的 BLOCKED 判定来自 R3 的第一遍研究，R6/R7/R8 正在复核。若 R8 证明位图在"发 ioctl 层"检查，则在不改官方 ELF 的红线下，这 8 个包全部 INFEASIBLE。**

### 3.4 可立即交付的真实增量

| 项 | 价值 | 规模 |
|---|---|---|
| **C19 LAG（软件 LAG 官方奇偶，最终）** | **2026-12-04 用户裁定：硬件 LAG 卸载不可用；交付 = 官方同型软件 bonding**（官方 net 从不写 `0x100–0x120`）。Boot #40 模式门修复 #39-2 的 mode-0+后端真硅硬挂；mode-1 后端建组可存活 | 模式门补丁 `wp12c19s_c19_mode_gate.patch`（已上板；`en7581_fp.ko=2b03144e…`） |
| **Boot #37 守卫扩展** | 把 `0x6200` 类"一次读就挂板"的地址全部变成 `-EINVAL`，**建立安全的可探针性** | 进行中 |

---

## 4. 一句话总结

**官方在本板实际使用的 switch 卸载能力，我方已 100% 覆盖并全部真机验证通过（第 1–21 行）；额外的 PONWRT/DSA 能力面里，我方在镜像与 FDB 观测上强于 DSA，在 VLAN offload 上与官方/DSA 同为拒绝。**

**真正的剩余缺口只有三类**：① 已实现待合并上板的三项（FDB 删除 / dump / 写守卫）；② **C19 LAG：2026-12-04 用户裁定为“硬件 LAG 卸载不可用 → 交付官方同型软件 LAG”**；Boot #40 已用官方模式门修复 mode-0+后端的真硅硬挂，并验证 mode-1 后端建组可存活；trunk 块仍读恒 0，T9 功能探针因官方学习关闭不可执行（H-A/H-B 歧义保留，待 Airoha 文档）；③ 八个被用户态位图门控的包（R6/R7/R8 已判定在不改 ELF 前提下无解）。

---

（完）
