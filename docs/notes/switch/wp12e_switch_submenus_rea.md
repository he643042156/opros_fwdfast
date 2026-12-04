# WP12e / B.4 批次一 — `/switch` 子菜单缺失 ×40 分察、契约映射与实施方案

- 角色：B.4 批次一侦察（triage / contract mapping / plan）
- 日期：2026-12-01（UTC）
- 平台：Nokia XG-040G-MD（Airoha EN7581 / AN7581），官方 RouterOS 7.26beta7 用户态，
  我方 6.18.60 realdev 内核 + 厂商模块移植；交换机剖面 `rb,switch-mt7531ae`
  （运行期 `switch0 id=51 variant=39`）
- 输入：CLI 验收战役 0305 波 1,135 例数据（`work/cli_test_726/`）、官方 7.26beta7
  NPK 解包 rootfs 的 console `.mem`、官方 `net` 反编译语料、厂商标 `switch.ko`
  恢复源码、`CONTRACT.md`、`en7581_fp` 后端源码
- 约束：本波**零源码改动、零构建、零上板、零 git**；未触碰并行 WireGuard
  子代理的 `$S/wg/` 文件（`$S = .../staging/wp12`）；ARM ELF 分析全部在服务器端完成
- 交付：本文件 + `rea_evidence/01..07` + `SHA256SUMS.wp12e_switch`

---

## 0. 结论速览

| 问题 | 结论 |
|---|---|
| 40 个 DIFF-V `/switch` 子菜单中，本平台真实缺口 | **0 个已证实** |
| 平台不适用（官方 7.26beta7 在本交换机家族剖面下不挂载） | **38 个**（21 Music 家族 + 17 个 S1 扩展页） |
| 需按正确语法复测（命令条目被 `print` 探针误判） | **2 个**（`rule/reset-counters`、`rule/reset-counters-all`） |
| 伴随的 2 个 DIFF（`switch/vlan add`、`switch/rule add`） | **官方有意不支持 / 行为奇偶（parity-error）**，非我方缺口 |
| 厂商 `MediatekSwitchOps` 是否暴露 CRS/Music 菜单 | **否**；`variant 0x27` 由官方 `net` 固定映射到 `MediatekSwitchOps`，40 项属于 Music 家族菜单架构或未挂载的扩展页 |
| 首批实施建议 | **批次 0（零代码）**：复测 2 个命令条目 + 验收口径归档；`vlan/rule` 首批**仅在用户授权“超出官方奇偶”的扩展时**才有意义，且只能做桥 VLAN 硬件卸载，不能使 40 个 CLI 菜单出现 |

一句话：这 40 项不是“switch.ko 没实现”的缺口，而是**把其它交换机家族（Music / CRS）
的菜单并集当成了本板应得功能**。按 R-01“以官方二进制行为为准”，正确处理是
**平台不适用归档 + 行为奇偶保留**，而不是补实现。

---

## 1. 方法与证据源

### 1.1 服务器路径

| 证据 | 路径 / 标识 |
|---|---|
| CLI 战役数据 | `/home/free/xg-040g-md/fwdfast_rea/work/cli_test_726/` |
| 官方 console DB | `work/rootfs/nova/lib/console/1073741824.mem`（base `0x40000000`，sha256 `77810ccc…f7e2`） |
| 官方 NPK | `work/routeros-7.26beta7-arm64.npk`（sha256 `29d3e0c2…96b6`） |
| 官方 `net` | `work/rootfs/nova/bin/net`（sha256 `fc7ab1e5…2c95`） |
| 厂商标 `switch.ko`（5.6.3） | `work/rootfs/lib/modules/5.6.3/drivers/net/switch.ko`（sha256 `f933371f…7054`） |
| 我方 `switch.ko`（6.18.60） | `work/fwdfast_kmod/switch/switch.ko`（sha256 `92681cf8…bd9d`） |
| 我方后端 | `work/fwdfast_kmod/en7581_fp/`（`en7581_fp.ko` sha256 `c833461f…0d75`） |
| 契约 | `work/fwdfast_kmod/realdevice_merge/CONTRACT.md`（sha256 `77a73e71…f640`） |
| `net` 语料 | `work/pseudocode_user/nova__bin__net/`（REA / Ghidra 12.2，7,669 函数） |
| 板级剖面 | `work/fwdfast_kmod/kernel/dts/en7581-xg-040g-md-fp.dts`，`compatible = "rb,switch-mt7531ae"`；板报 `en7581_fp ready: switch0 id=51 variant=39` |

### 1.2 方法

1. 从 `results.jsonl` 精确提取 `status == DIFF-V` 且路径含 `ethernet/switch` 的
   40 条记录（`06_cli_switch_diffv_cases.tsv`，含 6 PASS / 2 DIFF / 40 DIFF-V 的
   同族对照）。
2. 用项目既有 `inspect-console-db.py`（`staging/wp12/board4/tools/`）与自写的
   只读 Python 解析器，按 7.23.8 记录布局（`+0x0c` 名字指针、`+0x10/+0x14`
   子向量、`+0x70` 程序标记）解析官方 `.mem`，定位 `/interface/ethernet` 下
   三个同名 `switch` 菜单架构记录及其子菜单程序标记。
3. 在官方 `net` 语料中定位交换机 Ops 工厂、Music 存储对象、VLAN/ACL 同步与
   命令校验函数；在 `net` 原始 ELF 中核对 `variant → Ops 类` 判定常量与
   `0x89F0..0x89FE` 调用点。
4. 对照 `CONTRACT.md` 的 ioctl 契约、`switch.ko` 源码的 switchdev/0x89FE
   调度、`en7581_fp` 的 ops 表，形成“CLI → net → ioctl → switch.ko →
   en7581_fp”链。
5. 与厂商 5.6.3 `switch.ko` 字符串、`switch_type.c` 的 `rb,switch-*` 表、
   板级 DTS 与运行期打印交叉核对。

### 1.3 证据摘录

| 编号 | 文件 | 内容 |
|---|---|---|
| E1 | `rea_evidence/01_mem_switch_schemas.txt` | 三个 `switch` 架构记录、子菜单程序标记、40 例逐例解析 |
| E2 | `rea_evidence/02_net_switch_factory.txt` | Ops 工厂 `FUN_000927ec`、`FUN_00067f44/67f7c`、`switch_cfg_mt7531ae` |
| E3 | `rea_evidence/03_net_music_ops_stores.txt` | `FUN_00084c80` 的 `music/*` 存储与 0x40–0x54 处理器注册；`net` 主构造 |
| E4 | `rea_evidence/04_net_vlan_rule_paths.txt` | `FUN_0006874c` 的 variant 门、0x89FE 四个调用点、ACL 同步、规则校验 |
| E5 | `rea_evidence/05_switch_kernel_paths.txt` | switchdev 拒绝、0x89FE 子命令 4/5/6、`en7581` ops 表、DTS、板级身份 |
| E6 | `rea_evidence/06_cli_switch_diffv_cases.tsv` | 40 例原始记录（id/路径/状态/适用性/备注） |
| E7 | `rea_evidence/07_source_hashes.txt` | 全部证据源 SHA-256 |

---

## 2. 平台基线判定：为什么是“平台不适用”而不是“我方缺口”

### 2.1 交换机家族由官方数据固定为 MediaTek 新家族

- DTS 唯一匹配 `rb,switch-mt7531ae`；厂商 `switch.ko` 的匹配表数据为
  `switch_cfg_mt7531ae = { 51, 39 }`（id 51 / variant 39）。
- 板上运行期打印 `en7581_fp ready: switch0 id=51 variant=39`，与官方表一致。
- 官方 `net` 的 Ops 工厂 `FUN_000927ec` 用 `variant` 选择用户态 Ops 类：
  - `FUN_00067f7c(0x27) == true` → 打印并实例化 **`MediatekSwitchOps`**；
  - `FUN_00067f44`/工厂分支对 `variant ∈ {9, 0xb, 0xc}` → **`MusicSwitchOps`**。
- 因此官方 7.26beta7 在本板（variant 0x27）上的交换机用户态模型是
  **MediatekSwitchOps**，不是 Music，也不是 CRS 的 Cpss/BobCat2。
  这不是我方可选项，而是官方二进制的固定映射。

### 2.2 console `.mem` 中三套同名 `switch` 架构

官方 `1073741824.mem` 的 `/interface/ethernet` 记录（`@0x40021040`）子向量中
有 **三个同名 `switch` 子记录**，即三套并列的菜单架构（E1）：

| 架构 | 记录地址 | class | flags | 子项特征 |
|---|---|---|---|---|
| S1 | `0x400227b0` | `0x40200cec` | `0xa000c288` | `host`/`l3hw-settings`/`port`/`port-isolation`/`prbs`/`qos`/`rule`/`vlan` |
| S2 | `0x40022840` | `0x40201244` | `0x0040c238` | Music 扩展集：`acl`/`dscp-*`/`egress-vlan-*`/`ingress-*`/`mac-based-vlan`/`one2one-*`/`protocol-based-vlan`/`qos-group`/`reserved-fdb`/`shaper`/`trunk`/`unicast-fdb`/`vlan`… |
| S3 | `0x400228b4` | `0x40200cec` | `0xa000c288` | 与 S2 同族子集（Music 家族的另一版本） |

每个子菜单记录 `+0x70` 是程序标记 `0xffff<handler><program>`；`program = 0x14`
即 `net`。关键映射（E1/E3）：

| 菜单 | 记录 | handler | 归属 |
|---|---|---|---|
| `host` | `0x400232b8` | `0x34` | S1，`/nova/store/net/switch-macs` |
| `vlan` | `0x40023344` | `0x35` | S1，`/nova/store/net/switch-vlans` |
| `rule` | `0x400233d8` | `0x36` | S1，`/nova/store/net/switch-acl-entries` |
| `port`/`port-isolation`/`prbs` | — | `0x37` | S1，`/nova/store/net/switch-ports` |
| `acl` | `0x40024ba8` | `0x50` | S2/S3，Music 家族 |
| `unicast-fdb`/`multicast-fdb`/`reserved-fdb` | — | `0x40/0x41/0x42` | S2/S3，Music 家族 |
| `vlan`（Music） | `0x40023ed8/0x40023f68` | `0x43` | S2/S3，Music 家族 |
| `egress-vlan-tag`/`egress-vlan-translation`/`ingress-vlan-translation`/`mac-based-vlan`/`one2one-vlan-switching`/`protocol-based-vlan` | — | `0x44/0x46/0x45/0x47/0x48/0x49` | S2/S3，Music 家族 |
| `dscp-qos-map`/`dscp-to-dscp`/`qos-group`/`shaper`/`trunk`/`policer-qos-map`/`ingress-port-policer`/`port-leakage` | — | `0x4b/0x4b/0x4c/0x4d/0x51/0x54/0x53/0x4f` | S2/S3，Music 家族 |

官方 `net` 主函数（`FUN_00024cbc`）确实会**无条件**创建 Music 存储对象并注册
`0x40..0x54` 处理器（`FUN_00084c80`），也创建 QoS 对象并注册 `0x72..0x7e`
（`FUN_001769bc`）。因此“处理器未注册”不是菜单缺失的原因；缺失发生在
**console 选表/挂载层**：运行时只挂载了 S1 中与 MediaTek 相配的 7 组
（root/host/port/port-isolation/rule/vlan/reset-counters），S2/S3 的 Music
菜单架构未被选中；S1 内的 `l3hw-settings`、`qos` 等扩展页也未挂载。

### 2.3 板级运行时证据

CLI 战役 B1 在官方 7.26beta7 用户态 + 本板交换机剖面上实测（E6）：

- `/interface/ethernet/switch print` 正常（`switch1 MediaTek-MT7531AE`）；
- 可见子菜单仅 `host`、`port`、`port-isolation`、`rule`、`vlan`、`reset-counters`；
- 40 个子菜单逐一探针返回 `bad command name <name>` 或 `syntax error`；
- 40 个子菜单的 `.mem` 记录全部落在 S2/S3（Music 家族）或 S1 的
  `l3hw-settings`/`qos` 扩展页，无一落在 S1 的 7 组可见菜单之内。

### 2.4 残留不确定性（R-10）

- console 选表谓词位于 `parser` 大函数中，本波**未逐行反编译**；结论依据是
  “官方用户态运行时实测 + 官方 `net` 家族映射 + `.mem` 三套架构”三者一致。
  证据强度判为**高**，但选表谓词本身标为“未完全证明”。
- 未找到官方“同型号整机”参考 transcript（服务器全盘检索无第二来源；
  `ROUTEROS-7.24-CLI-ACCEPTANCE.md` 由 manual.mikrotik.com 7.24 CLI 参考生成，
  是**全设备家族并集**，它的“存在”不等于本板“应存在”）。这正是本报告要用
  `.mem` + `net` 二进制行为替代整机 transcript 的原因。

---

## 3. Q1 — 40 例三分总表

Case ID 前缀统一为 `TC-INTERFACE-ETHERNET-SWITCH-`；表中给出后缀。
判定代码：

- **IA-MUSIC**：平台不适用；S2/S3 Music 家族菜单架构，官方 MediaTek 剖面不挂载。
- **IA-PROV**：平台不适用；S1 扩展页（`l3hw-settings` / `qos`），需对应 provider，
  MT7531AE 剖面无此能力/页面。
- **RETEST**：命令条目（非菜单），`print` 探针语法可能造成假阴性，需按正确语法复测。
- **REAL**：已证实的真实缺口（本表 0 项）。

| # | Case 后缀 | 菜单路径 | `.mem` 记录 / 程序标记 | 判定 | 依据 |
|---:|---|---|---|---|---|
| 1 | `ACL` | `/interface/ethernet/switch/acl` | S2 `acl@0x40024ba8`，handler `0x50` | IA-MUSIC | E1/E3/E6 |
| 2 | `DSCP-QOS-MAP` | `.../dscp-qos-map` | S2，handler `0x4b` | IA-MUSIC | E1/E3/E6 |
| 3 | `DSCP-TO-DSCP` | `.../dscp-to-dscp` | S2，handler `0x4b` | IA-MUSIC | E1/E3/E6 |
| 4 | `EGRESS-VLAN-TAG` | `.../egress-vlan-tag` | S2，handler `0x44` | IA-MUSIC | E1/E3/E6 |
| 5 | `EGRESS-VLAN-TRANSLATION` | `.../egress-vlan-translation` | S2，handler `0x46` | IA-MUSIC | E1/E3/E6 |
| 6 | `INGRESS-PORT-POLICER` | `.../ingress-port-policer` | S2，handler `0x53` | IA-MUSIC | E1/E3/E6 |
| 7 | `INGRESS-VLAN-TRANSLATION` | `.../ingress-vlan-translation` | S2，handler `0x45` | IA-MUSIC | E1/E3/E6 |
| 8 | `L3HW-SETTINGS` | `.../l3hw-settings` | S1 `@0x4002256c`，class `0x40201244`，ext 页 | IA-PROV | E1/E6 |
| 9 | `MAC-BASED-VLAN` | `.../mac-based-vlan` | S2，handler `0x47` | IA-MUSIC | E1/E3/E6 |
| 10 | `MULTICAST-FDB` | `.../multicast-fdb` | S2，handler `0x41` | IA-MUSIC | E1/E3/E6 |
| 11 | `ONE2ONE-VLAN-SWITCHING` | `.../one2one-vlan-switching` | S2，handler `0x48` | IA-MUSIC | E1/E3/E6 |
| 12 | `POLICER-QOS-MAP` | `.../policer-qos-map` | S2，handler `0x54` | IA-MUSIC | E1/E3/E6 |
| 13 | `PORT-LEAKAGE` | `.../port-leakage` | S2，handler `0x4f` | IA-MUSIC | E1/E3/E6 |
| 14 | `PROTOCOL-BASED-VLAN` | `.../protocol-based-vlan` | S2，handler `0x49` | IA-MUSIC | E1/E3/E6 |
| 15 | `QOS` | `.../qos` | S1 `@0x4003eca4`，class `0x4020057c`，ext 页 | IA-PROV | E1/E6 |
| 16 | `QOS-GROUP` | `.../qos-group` | S2，handler `0x4c` | IA-MUSIC | E1/E3/E6 |
| 17 | `RESERVED-FDB` | `.../reserved-fdb` | S2，handler `0x42` | IA-MUSIC | E1/E3/E6 |
| 18 | `SHAPER` | `.../shaper` | S2，handler `0x4d` | IA-MUSIC | E1/E3/E6 |
| 19 | `STATS` | `.../stats` | S2 `@0x4002287c`，class `0x40201244`，ext 页 | IA-MUSIC（ext 页） | E1/E6 |
| 20 | `TRUNK` | `.../trunk` | S2，handler `0x51` | IA-MUSIC | E1/E3/E6 |
| 21 | `UNICAST-FDB` | `.../unicast-fdb` | S2，handler `0x40` | IA-MUSIC | E1/E3/E6 |
| 22 | `ACL-POLICER` | `.../acl/policer` | S2 `acl(0x50) > policer(0x52)` | IA-MUSIC | E1/E3/E6 |
| 23 | `L3HW-SETTINGS-ADVANCED` | `.../l3hw-settings/advanced` | S1 `advanced@0x400225a8`，handler `0x11` | IA-PROV | E1/E6 |
| 24 | `L3HW-SETTINGS-MONITOR` | `.../l3hw-settings/monitor` | S1 `monitor`，mark `0` | IA-PROV | E1/E6 |
| 25 | `QOS-MAP` | `.../qos/map` | S1 `map@0x400234f0`，handler `0x73` | IA-PROV | E1/E6 |
| 26 | `QOS-MONITOR` | `.../qos/monitor` | S1 `monitor`，mark `0` | IA-PROV | E1/E6 |
| 27 | `QOS-PORT` | `.../qos/port` | S1 `port@0x400231a0`，handler `0x37` | IA-PROV | E1/E6 |
| 28 | `QOS-PRIORITY-FLOW-CONTROL` | `.../qos/priority-flow-control` | S1，handler `0x7e` | IA-PROV | E1/E6 |
| 29 | `QOS-PROFILE` | `.../qos/profile` | S1，handler `0x72` | IA-PROV | E1/E6 |
| 30 | `QOS-RESET-COUNTERS` | `.../qos/reset-counters` | S1 `reset-counters@0x4012af68`（命令条目） | IA-PROV | E1/E6 |
| 31 | `QOS-SETTINGS` | `.../qos/settings` | S1 `settings@0x40023838`，ext 页 | IA-PROV | E1/E6 |
| 32 | `QOS-TX-MANAGER` | `.../qos/tx-manager` | S1，handler `0x78` | IA-PROV | E1/E6 |
| 33 | `RULE-RESET-COUNTERS` | `.../rule/reset-counters` | S1 `rule(0x36) > reset-counters`，mark `0x4`（命令） | **RETEST** | E1/E4/E6 |
| 34 | `UNICAST-FDB-FLUSH` | `.../unicast-fdb/flush` | S2 `unicast-fdb(0x40) > flush`（命令） | IA-MUSIC + 探针备注 | E1/E6 |
| 35 | `L3HW-SETTINGS-ADVANCED-MONITOR` | `.../l3hw-settings/advanced/monitor` | S1 `advanced > monitor` | IA-PROV | E1/E6 |
| 36 | `QOS-MAP-IP` | `.../qos/map/ip` | S1 `map > ip`，handler `0x75` | IA-PROV | E1/E6 |
| 37 | `QOS-MAP-VLAN` | `.../qos/map/vlan` | S1 `map > vlan`，handler `0x74` | IA-PROV | E1/E6 |
| 38 | `QOS-PORT-RESET-COUNTERS` | `.../qos/port/reset-counters` | S1 `port > reset-counters` | IA-PROV | E1/E6 |
| 39 | `QOS-TX-MANAGER-QUEUE` | `.../qos/tx-manager/queue` | S1 `tx-manager > queue`，handler `0x79` | IA-PROV | E1/E6 |
| 40 | `RULE-RESET-COUNTERS-ALL` | `.../rule/reset-counters-all` | S1 `rule(0x36) > reset-counters-all`，mark `0x8`（命令） | **RETEST** | E1/E4/E6 |

### 3.1 计数与说明

| 判定 | 数量 | case |
|---|---:|---|
| IA-MUSIC | 21 | #1–7、9–14、16–22、34 |
| IA-PROV（L3HW 4 + QoS 13） | 17 | #8、15、23–33、35–39 |
| RETEST（命令条目探针语法） | 2 | #33、#40 |
| REAL（真实缺口） | **0** | — |

说明：

1. #33/#40 的父菜单 `rule` **存在于板上**（`/interface ethernet switch rule print`
   成功，handler `0x36` 已注册），且官方 `.mem` 的 `rule` 记录确实含
   `reset-counters`、`reset-counters-all` 两个命令子项。战役用
   `<path> print` 探针把命令当菜单解析，得到 `bad command name`；这不构成
   “菜单缺失”的证据。正确调用应为
   `/interface ethernet switch rule reset-counters`（无 `print`）。
   是否存在二次能力门（例如仅在支持 ACL 计数的交换机家族上挂载）需上板复测。
2. #34 的 `flush` 同理是命令，但父菜单 `unicast-fdb` 属 Music 家族且本身未挂载，
   因此无论探针语法如何都是平台不适用。
3. `QOS-PORT` 的 handler 是 `0x37`（`net` 的 switch-ports 处理器，板上已注册），
   但它位于未挂载的 `qos` 扩展页下，父页不出现，子页也不会出现——再次说明
   “处理器已注册”不等于“菜单已挂载”。
4. 战役 inventory 中这些行的 `new_app=Y` 与
   “official switch.ko rebuilt ... 待开发后转 Y”是本项目当时的**假设**，
   不是官方行为证据；本报告以官方 `net`/`.mem` 运行期行为推翻该假设。

---

## 4. Q2 — 契约链映射

### 4.1 链路总览

RouterOS 7.26beta7 的 `/interface/ethernet/switch` 子菜单链为：

```
console .mem 记录（parser 挂载, 程序标记 ffff<handler><program=0x14>）
  → net 处理器（handler 0x33..0x37 / 0x40..0x54 / 0x72..0x7e）
    → net 存储（/nova/store/net/switch-* 或 /nova/store/net/music/*、qos/*）
      → 内核契约（SIOCDEVPRIVATE 0x89F0..0x89FE 或 NETLINK-31）
        → switch.ko 调度（switch_port.c / switch_nl.c / switch_dev.c）
          → switch_type->ops（+0x48..+0x178）
            → en7581_fp（en7581_gsw.c / en7581_switch_ops.c）
```

`CONTRACT.md` §3 已给出 0x89F0–0x89FE 主契约；`net` 实际调用点（E4）只有：

| 调用点 | 命令 | 用途 |
|---|---|---|
| `FUN_0006fd8c` | `0x89FE sub 1, arg 0x83` | STP/端口状态 |
| `FUN_00067714` | `0x89FE sub 1, arg 0x83` | STP/端口状态 |
| `FUN_00066430` | `0x89FE sub 10` | 成员/隔离位图 |
| `FUN_0006a430` | `0x89FE sub 0xb` (11) | FDB/主机表查询 |
| `FUN_00063410` | `0x89F1`、`0x89FA`、`0x89F0` | 交换机对象创建/变体 |
| `FUN_00089f8c` 等 | `0x89FB/0x89FC` | 状态 dump（vendor 后端为 NULL） |

**关键结论**：`net` 从不通过 0x89FE 下发 VLAN add/del/opts，也不通过 0x89FE
下发 rule/QoS。`FUN_0006874c` 的 VLAN 同步使用 NETLINK-31 消息，且开头即
`if (0xd < variant) return;` —— **variant 39（MT7531AE）被直接短路**，
不会产生任何内核请求（E4）。因此：

- CLI `/switch/vlan add` 在官方 `net` 里对 variant 39 无硬件路径；
- 该命令的失败发生在用户态能力判定，**内核侧无法改变其行为**；
- Music 家族的 40 个菜单更是在选表阶段就不挂载，内核无从参与。

### 4.2 家族级覆盖矩阵

| 能力族 | 40 例中的 case | `.mem`/处理器 | `net` → 内核契约 | `switch.ko` 调度 | `en7581_fp` 状态 |
|---|---|---|---|---|---|
| Music 交换机菜单（ACL/FDB/VLAN 翻译/policer/shaper/trunk/port-leakage/qos-group） | 21（#1–7、9–14、16–22、34） | S2/S3，handler `0x40–0x54`；`/nova/store/net/music/*` | 仅 NETLINK-31；vendor 核心 `+0x1a0/+0x1a8` 槽全为 NULL；MEDIATEK variant 39 不进入 | 不调度（`switch_nl.c` 对需芯片访问的类返回 `-EOPNOTSUPP`） | 无对应 ABI/实现 |
| L3HW 卸载页 | 4（#8、23–25、35） | S1 ext 页，class `0x40201244`，mark `0x1770`/`0xffff1114` | 无 0x89FE；L3HW 管理器不适用于 MediaTek | 无 | missing（无 L3HW 引擎） |
| 交换机 QoS 页 | 13（#15、26–33、36–39） | S1，class `0x4020057c`，handler `0x72–0x7e`/`0x37` | 无 0x89FE；NETLINK-31 best-effort | 无 | missing（无 QoS/队列引擎） |
| 规则计数命令 | 2（#33、#40） | S1 `rule`（handler `0x36`）子命令 | 无 0x89FE；ACL 同步走 Ops 虚函数（多为 stub） | 无 ACL 调度 | missing（无 ACL 引擎） |
| 交换机 VLAN（伴随 DIFF） | `TC-...-VLAN` | S1 `vlan`（handler `0x35`），`/nova/store/net/switch-vlans` | NETLINK-31；`FUN_0006874c` 对 variant >0xd 直接返回 | `0x89FE sub 4/5/6` 已实现（冻结源码），但 `net` 不调用；switchdev `PORT_VLAN` 拒绝 | **已实现**（VTU add/del/opts、PVID/ACC_FRM），用户态不可达 |
| 交换机规则（伴随 DIFF） | `TC-...-RULE` | S1 `rule`（handler `0x36`），`/nova/store/net/switch-acl-entries` | 无 0x89FE；ACL 同步 Ops 虚函数 | 无 ACL 调度 | missing（无 ACL 引擎） |
| 主机/端口/隔离（同期 PASS 基线） | 6 PASS + `port/reset-counters` | S1 handler `0x34/0x37` | 0x89FE sub 11（FDB 查询）、sub 1（STP）、sub 10（隔离位图） | 已实现 | 已实现（`fdb_set`/`set_stp`/`set_switched` 等） |

### 4.3 适用 case 的覆盖状态分布

按“官方平台是否暴露”严格口径，**适用 case = 0**，因此不存在适用项的
en7581_fp 状态分布。作为参考，若按“能力族”而非“菜单挂载”统计 40 例：

| en7581_fp 目标能力状态 | 涉及 case 数 | 说明 |
|---|---:|---|
| 后端原语已实现、但官方用户态路径不可达 | 10 | 6 个 Music VLAN 菜单 + 4 个 FDB 菜单（VTU/ATU 原语存在） |
| 后端原语部分实现（fdb_set 有、mdb_set/fdb_get 为 NULL） | 3 | multicast-fdb / reserved-fdb / unicast-fdb-flush |
| 后端完全缺失（ACL/QoS/L3HW/policer/shaper/trunk/port-leakage） | 25 | 其余 |
| 真实可实施缺口 | **0** | — |
| 待复测命令 | 2 | `rule/reset-counters` 两例 |

注意：“后端原语已实现”不等于这些 case 可修：它们属于未挂载的 Music 菜单架构，
要使菜单出现必须扩展官方 console 挂载（独立 provider），超出官方奇偶。

### 4.4 vlan / rule 家族的契约细节（handoff 优先项）

#### 4.4.1 VLAN

- **CLI 层**：`/interface ethernet switch vlan`（S1，handler `0x35`）在板上存在；
  `vlan print` 正常，`vlan add` 返回 `failure: not supported for this switch`。
- **net 层**：`FUN_0006874c`（switch-vlans 变更同步）：
  - `if (0xd < *(uint *)(switch+0x1c)) return;` —— variant 39 直接返回；
  - 仅 variant ∈ {4,5,6,8}（bitmask `0x170`）走 `0x44/0x40` NETLINK-31 消息；
  - 仅 variant ∈ {7,10,14}（bitmask `0x2480`）走 `0x610/0x614` 消息。
- **内核层**：switch.ko 的 `0x89FE sub 4/5/6` 已实现，会调用
  `type->port_add_vlan/port_del_vlan/port_set_vlan_opts`；`en7581_gsw.c`
  已实现 `en7581_gsw_port_add_vlan/del_vlan/set_vlan_opts`（VTU RD/WR、PVID、
  ACC_FRM），但 **net 在 variant 39 上不会发起该 ioctl**。
- **switchdev 层**：bridge2 的 `PORT_VLAN` / `BRIDGE_VLAN_FILTERING` 被
  `switch_dev.c` 以 `-EOPNOTSUPP` 拒绝（与厂商 5.6.3 行为一致，vendor
  返回值 `0xffffffa1`），因此桥 VLAN 硬件卸载未接通。
- **结论**：`TC-...-VLAN` 的 DIFF 是**官方用户态有意不支持**（parity-error），
  不是 `en7581_fp` 后端缺失；补后端不会改变 CLI 结果。若用户要的是
  **桥 VLAN 硬件卸载**（IT-BR-01/02 数据面），那是另一个目标，需要 S-1
  冻结模块扩展，见 §5.3。

#### 4.4.2 Rule

- **CLI 层**：`/interface ethernet switch rule`（S1，handler `0x36`）存在；
  `rule print` 正常，`rule add` 返回 `failure: not supported for this switch`。
- **net 层**：规则校验函数 `FUN_0007b140` 对 `switch variant == 9` 明确返回
  `policy rules are not supported on this switch chip`；对其它 variant 继续校验。
  ACL 存储同步 `FUN_0006896c` 通过 Ops 虚函数（`+0x18/+0x1c/+0x24/+0x28/+0x48`）
  下发；语料中这些槽多为 stub（如 `FUN_00066c14` 打印
  `resetRules not implemented!` 并返回 0）。本板 variant 39 未命中显式 type-9
  拒绝，实际失败点更可能在 Ops/能力判定或后续消息路径；本波未逐行定位到
  确切错误字符串（`net` 中不存在独立的 `not supported for this switch` 字符串，
  只有 `new-vlan-id/rate/new-vlan-priority/multiple destination ports not
  supported for this switch` 等特化串）。
- **内核层**：`net` 无 0x89FE rule 调用点；`switch.ko` 无 ACL 表编程 ABI；
  `en7581_fp` 无 ACL 引擎。
- **结论**：`TC-...-RULE` 的 DIFF 判为 **parity-error（置信度中高）**：官方
  7.26beta7 在本交换机家族上不支持该 CLI 操作。未找到任何可由内核侧修复的
  调用链；若强行实现需改官方 `net`（违反 PON R1）或做独立 provider 扩展。

#### 4.4.3 Rule 计数命令

- `.mem` 的 `rule` 记录含 `reset-counters`（mark `0x4`）与
  `reset-counters-all`（mark `0x8`）命令子项；板上 `rule` 菜单存在。
- 战役探针 `.../rule/reset-counters print` 把命令当菜单，得到
  `bad command name reset-counters`，属**探针语法假阴性候选**。
- 复测命令应为 `/interface ethernet switch rule reset-counters`（如出现交互确认，
  回答 `n`，不重置计数器）。复测前不判定为缺口。

#### 4.4.4 `0x89FE` 子命令载荷编码（来自 `switch_port.c`）

`SIOCDEVPRIVATE 0x89FE` 的 `ifr_data` 指向 `struct { u32 word0, word1; ... }`，
具体子命令与载荷：

| 子命令 | 载荷/语义 | `switch.ko` 调度 | `en7581_fp` |
|---|---|---|---|
| `1` | STP：端口状态（`arg 0x83` 为 net 常用编码） | `switch_port_set_stp` | `en7581_ops_set_stp` 已实现 |
| `3` | 端口 flush：`arg = vid` | `switch_port_flush` | `en7581_ops_port_flush` 已实现 |
| `4` | VLAN add 范围：`start = arg & 0xfff`、`end = (arg >> 12) & 0xfff`、`flags = arg >> 24` | 循环调 `type->port_add_vlan(mac, port, vid, flags)` | `en7581_gsw_port_add_vlan` 已实现 |
| `5` | VLAN del 范围：同 4 的 start/end 编码 | 循环调 `type->port_del_vlan(mac, port, vid)` | `en7581_gsw_port_del_vlan` 已实现 |
| `6` | VLAN opts：`arg & 3` 为 PVID/ACC_FRM 选项位 | 调 `type->port_set_vlan_opts(port, arg & 3)` | `en7581_gsw_port_set_vlan_opts` 已实现 |
| `8` | 端口选项位（`arg` 位拆到 `port->opts`） | 调 `type->set_opts(port)` | `en7581_gsw_port_set_opts` 已实现 |
| `10` | 隔离位图：`arg` 为用户态 16 字节 bitmap 指针 | `switch_port_set_isolation()` | 经 `set_switched` 间接实现 |
| `11` | FDB 查询：`arg` 为用户态 key 指针 | `switch_dev.c` FDB 路径 | `fdb_set` 有、`fdb_get` 为 NULL |

结论：VLAN 族的**内核契约与后端原语是齐备的**，缺的是“官方 `net` 在 variant 39
上发起调用”的用户态路径；因此 `TC-...-VLAN` 不能靠补 `en7581_fp` 修复。

#### 4.4.5 关于 “MediatekSwitchOps 入口” 的澄清

官方 `net` 的 `MediatekSwitchOps` 是工厂产出的**轻量家族对象**
（`malloc(0x10)`，首字为 vtable `0x1af1a0`，仅携带 switch 类型指针）；
vtable 中的方法大多与其它家族共享，规则/计数等多是打印
`... not implemented!` 并返回 0 的 stub。真正的菜单命令由 `net` 的通用
switch / switch-port / switch-vlans / switch-acl-entries 存储处理器执行
（handler `0x33..0x37`）。因此不存在一个“`MediatekSwitchOps` 的 vlan/rule
入口”可以在不改官方用户态的前提下补齐；可改的只有内核侧调度与后端原语，
而它们对 variant 39 的 CLI 路径不可达。

---

## 5. Q3 — 实施方案

### 5.1 决策门（必须先由用户裁决）

R-01 规定“以 RouterOS 官方二进制的实际行为为准”。本报告证据显示官方
7.26beta7 在本交换机家族（variant 39 / MediatekSwitchOps）上**不暴露**这 40 个
菜单，且 `vlan/rule` 的 CLI 操作在官方用户态就被能力门短路。因此默认方案是：

- **D0（默认，推荐）**：按官方奇偶归档，**不实现** 40 项；`vlan/rule` 的 2 个
  DIFF 记为 parity-error；B.4 以“平台不适用 + 行为奇偶”关闭。
- **D1（需用户明确授权，超出官方奇偶）**：只做**桥 VLAN 硬件卸载**（数据面能力），
  不是让 40 个 CLI 菜单出现；需要 S-1 冻结模块修订 + 豁免条目 + 可回退 patch。
- **D2（需用户明确授权，不推荐）**：用独立 RAM-only provider 扩展 CLI 菜单并接
  新内核接口，使 CRS/Music 风格菜单在 MT7531AE 上出现；工作量与风险最大，
  且与“官方行为一致”目标冲突。

### 5.2 批次 0（零代码，立即执行，推荐无条件执行）

| 项 | 内容 |
|---|---|
| B0.1 | 上板按正确语法复测 `rule/reset-counters`、`rule/reset-counters-all`（只读/交互回答 n，不改配置） |
| B0.2 | 将 40 例在验收记录中改判为“平台基线不适用（官方 MediaTek 剖面不挂载）”，从 B.4 缺口清单移出；保留 DIFF-V 作为版本差异记录 |
| B0.3 | 将 `TC-...-VLAN`、`TC-...-RULE` 标注为 parity-error，注明官方 `net` variant 门与用户态能力判定证据 |
| B0.4 | 更新 HANDOFF §6.B.3 与 CLI 验收 known-gap register 的口径 |
| 工作量 | S（一次板窗口，数分钟） |
| 风险 | 低；无寄存器写；lan4 不参与；复测命令会清计数（若执行），故先回答 n 并记录 |

板级验证顺序（B0）：

1. R-06 单飞：确认 `work/cli_test_726/.lock` 无其它持有者；串口 logger 在跑；
   relay `C0 01` 返回预期（行为级身份验证）。
2. 只读身份：`/system resource print`（`write-sect-since-reboot=0`）、
   `/interface ethernet print`（switch1 MT7531AE）、`/interface ethernet switch print`。
3. 执行两条命令（不带 `print`）；如提示确认，回答 `n`；保存 transcript。
4. `/export terse` 与基线 diff（应为 0 增 0 删）；`write-sect=0`；释放单飞锁。
5. 结果写回 40 例台账：若命令存在，则 #33/#40 改判 PASS/记录为命令；
   若仍 `bad command name`，则改判 IA-PROV（官方 MediaTek 剖面不挂载该命令）。

### 5.3 批次 1（仅 D1 授权时）：VLAN 硬件卸载（桥 switchdev 路径）

> 再次强调：本批次**不能**让 `/interface ethernet switch vlan add` 或 40 个
> Music VLAN 菜单工作；它只关闭“桥 VLAN 硬件卸载”这一数据面缺口
> （IT-BR-01/02），与 handoff 的 vlan 优先项在“数据面”层面一致。

| 步骤 | 改动/动作 | 文件 | 验收 |
|---|---|---|---|
| B1.0 | 用户书面授权 + S-1 豁免条目（理由/影响面/验证）+ 独立可回退 patch | `staging/wp12e/switch/` notes | 授权记录 |
| B1.1 | `switch_switchdev_attr_set()` 接受 `BRIDGE_VLAN_FILTERING`，更新 `mac->vlan_filtering` 并调 `type->port_set_vlan_opts()` | `switch/switch_dev.c`（冻结模块，S-1） | 属性 set 返回 0；`bridge vlan` 状态一致 |
| B1.2 | `switch_port_obj_add/del()` 接受 `PORT_VLAN`，解析 `switchdev_obj_port_vlan` 后调 `type->port_add_vlan/del_vlan`；保留 MDB 原路径 | `switch/switch_dev.c`（冻结模块，S-1） | VLAN add/del 返回 0，VTU 项变化 |
| B1.3 | 核对 `en7581_gsw_port_add_vlan/del_vlan/set_vlan_opts` 的 untagged/PVID/ACC_FRM 语义与 `vlan_filtering` 标志；必要时修后端（en7581_fp 可改） | `en7581_fp/en7581_gsw.c` | debugfs `en7581_gsw/vtu` 与预期一致 |
| B1.4 | 板级 T1/T2/T3（见 §5.5） | — | 转发/隔离/负向对照 |
| 工作量 | **L**（冻结模块修订 + 后端核对 + 板级矩阵） |
| 风险 | **高**：VTU/PVID/ACC_FRM 写会影响所有前端口（含管理口 lan4 所在端口的共享寄存器）；需串口兜底与可回退镜像 |

逐 case 目标（D1 授权时）：

| case | 目标链 | 现状 | 本批次动作 | 结论 |
|---|---|---|---|---|
| `TC-...-VLAN`（DIFF） | S1 vlan `0x35` → `FUN_0006874c` → variant 门 | variant 39 短路 | **无内核可改动点**；仅接受 parity | 不作为 B1 验收项 |
| `EGRESS-VLAN-TAG` | S2 `0x44` → `music/vlan-egress-tag` | Music 菜单未挂载 | 不实现（provider 才能挂载） | 不适用 |
| `EGRESS-VLAN-TRANSLATION` | S2 `0x46` → `music/vlan-egress-trans` | 同上 | 不实现 | 不适用 |
| `INGRESS-VLAN-TRANSLATION` | S2 `0x45` → `music/vlan-ingress-trans` | 同上 | 不实现 | 不适用 |
| `MAC-BASED-VLAN` | S2 `0x47` → `music/vlan-mac-based` | 同上 | 不实现 | 不适用 |
| `PROTOCOL-BASED-VLAN` | S2 `0x49` → `music/vlan-proto-based` | 同上 | 不实现 | 不适用 |
| `ONE2ONE-VLAN-SWITCHING` | S2 `0x48` → `music/vlan-one2one` | 同上 | 不实现 | 不适用 |

### 5.4 批次 2（仅 D2 授权时，不推荐）：Rule / ACL

| 步骤 | 内容 | 工作量 | 风险 |
|---|---|---|---|
| B2.1 | 在 `en7581_fp` 新增 MT7531 ACL 表编程（需要厂商寄存器资料；当前 GPL/语料无 MT7531 ACL 引擎实现，需先 REA） | XL | 高 |
| B2.2 | 用独立 RAM-only provider（参考 `ros-add-cli`/`routeros-route-a-extend`）暴露 `rule` 命令并接新内核接口；不改官方 ELF/`.mem` | XL | 高 |
| B2.3 | 板级仅 lan2/lan3 ACL 规则测试，立即回退；lan4 不进规则表 | M | 高 |
| 结论 | 与官方奇偶冲突且无官方父本可循，**不建议启动** | | |

### 5.5 板级验证序列（D1 批次 1）

前置（每次）：

- R-06 单飞锁；串口 logger 运行；relay `C0 01` 行为级验证；断电 ≥30 s 后再上电；
- RAM-only；`write-sect=0`；**lan4 为管理口，不做破坏性测试、不进桥、不进 VLAN 矩阵**；
- 记录 boot 编号/目的/结果到 `BOARD_BOOT_LEDGER.md`；保留串口日志。

| 阶段 | 拓扑/动作 | 判据 | 失败处理 |
|---|---|---|---|
| T1 | `br-v` 只含 lan2；`vlan-filtering=yes`；VID 100 untagged lan2；`bridge vlan add ... untagged=lan2,br-v` | `bridge vlan show` 有 VID 100；debugfs VTU 出现 VID 100；peer↔板 untagged 可达；计数器增长 | 立即删除 VLAN/桥；串口确认无 Oops；回退镜像 |
| T2 | lan2+lan3 入桥（lan4 不入）；VID 100 tagged lan3 / untagged lan2 | tagged/untagged 双向可达；VTU 端口成员位正确；隔离负向（lan3 不应见其它 VID） | 删除 VLAN/桥；必要时断电重上电 |
| T3 | 负向对照：`vlan-filtering=no` 或删除 VLAN | 流量走软件路径；VTU 不残留；export diff 0 | 记录并回退 |
| 收尾 | 清理全部测试对象；`/export terse` diff 0；`write-sect=0`；0 Oops/watchdog | 记账并释放锁 | 不合规即判 FAIL |

串口兜底：管理口一旦失联，通过串口登录只读检查，必要时断电重启并从 TFTP
加载已知良好 FIT；全程不写 flash/NAND、不 saveenv。

### 5.6 工作量/风险分级汇总

| 对象 | 数量 | 工作量 | 风险 | 建议 |
|---|---:|---|---|---|
| 40 个 DIFF-V 本身 | 40 | S（归档/复测） | 低 | B0 执行 |
| `TC-...-VLAN` / `TC-...-RULE` | 2 | — | — | parity-error，不实现 |
| VLAN 桥卸载扩展（D1） | 1 个能力 | L | 高 | 仅在用户授权后 |
| Rule/ACL 扩展（D2） | 1 个能力 | XL | 高 | 不建议 |

---

## 6. 官方有意报错 / 无需实现清单

| 对象 | 官方行为证据 | 处置 |
|---|---|---|
| 40 个 DIFF-V 菜单 | `.mem` S2/S3 Music 架构或 S1 未挂载扩展页；官方 `net` variant 39 → MediatekSwitchOps；板上 `bad command name` | 平台不适用归档；无需实现 |
| `TC-...-VLAN`（DIFF） | `FUN_0006874c` 对 variant >0xd 直接返回；`net` 无 0x89FE VLAN 调用点 | parity-error；无需实现 |
| `TC-...-RULE`（DIFF） | `net` ACL 同步走 Ops stub；无 0x89FE；`en7581_fp` 无 ACL 引擎；官方用户态报错 | parity-error（置信度中高）；无需实现 |
| `rule/reset-counters` ×2（RETEST） | `.mem` 命令存在；探针语法错误可能造成假阴性 | 先复测；若官方不挂载则 parity |
| `switch/stats` | S2 ext 页；官方 MediaTek 剖面不挂载 | 平台不适用 |
| `qos`, `l3hw-settings` 全家 | S1 ext 页，需 provider；MediaTek 剖面不挂载 | 平台不适用 |

---

## 7. 规则合规与残留风险

- **R-01**：结论以官方 7.26beta7 `net`/`.mem`/厂商 `switch.ko` 行为为准，未用
  Linux 上游或“看起来合理”替代。
- **R-05/PON R1**：未修改任何官方 ELF/`.mem`；本报告仅只读解析。
- **R-06**：本波未上板；批次 0/1 的上板要求已写明单飞、身份验证、断电 ≥30 s、
  lan4 保护、`write-sect=0`、串口证据。
- **R-07**：所有 ARM ELF 分析在服务器端；ssh 均带 `-F`。
- **R-10**：每个结论附 `.mem` 记录地址/程序标记、`net` 函数号、语料文件或源码
  哈希；未证明项（parser 选表谓词、rule 精确错误点）明确标注。
- **残留风险**：
  1. console 选表谓词未逐行反编译（结论基于运行期 + 二进制链，强度高）；
  2. `rule` DIFF 的确切用户态失败点未定位到单一函数（无独立错误字符串）；
  3. 若官方存在未公开的“同 MT7531AE 整机”行为差异，需以真机 transcript 复核；
     本项目当前无此设备/通道。

---

## 8. 交付物与自检

| 文件 | 说明 |
|---|---|
| `switch/wp12e_switch_submenus_rea.md` | 本文件 |
| `switch/rea_evidence/01_mem_switch_schemas.txt` | 三套 `switch` 架构 + 40 例逐例解析 |
| `switch/rea_evidence/02_net_switch_factory.txt` | Ops 工厂与 variant 映射 |
| `switch/rea_evidence/03_net_music_ops_stores.txt` | Music 存储/处理器注册 |
| `switch/rea_evidence/04_net_vlan_rule_paths.txt` | VLAN variant 门、0x89FE 调用点、ACL/规则路径 |
| `switch/rea_evidence/05_switch_kernel_paths.txt` | switchdev/0x89FE/en7581 ops/DTS/板级身份 |
| `switch/rea_evidence/06_cli_switch_diffv_cases.tsv` | 40 例原始记录 |
| `switch/rea_evidence/07_source_hashes.txt` | 证据源 SHA-256 |
| `switch/SHA256SUMS.wp12e_switch` | 本目录自校验清单 |

自检（交付时在服务器执行并记录）：

- `find switch -type f ! -name SHA256SUMS.wp12e_switch -print0 | sort -z | xargs -0 sha256sum > SHA256SUMS.wp12e_switch`
- `sha256sum -c SHA256SUMS.wp12e_switch` 全 OK；
- 40 例计数 = 40（`06_cli_switch_diffv_cases.tsv` 末尾 `# count=40`）；
- 本波未改动 `work/` 下任何源码/二进制；未上板；未执行 git；
- 未触碰 `$S/wg/`。

（完）
