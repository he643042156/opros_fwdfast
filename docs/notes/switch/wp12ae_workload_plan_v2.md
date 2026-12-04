# 交换机硬件卸载能力补齐 — 工作量评估与实施方案 **v2**

- 生成：2026-12-03 14:10 CST（服务器 06:10 UTC）
- 关系：**取代 v1**（`SWITCH_OFFLOAD_WORKLOAD_PLAN.md`，sha256 `9a7562c3…f803f0`，252 行）。v1 原文件保留不动，本文件为 v2。
- 角色：主 agent 汇总（R-00）；输入为 v1 之后新增的 8 份实现/更正/板级交付（均已签收）。
- 目标（用户原话，不变）：**以 PONWRT 的 switch 硬件卸载能力为基准，补齐内核剩余空挡，将 XG 设备硬件卸载能力完全用起来；可按照 RouterOS 官方扩展新硬件平台的方式加入新内核模块，不动官方公共数据面内核模块，以接口方式注册；用户态也按官方扩展新硬件平台方式扩展，注册行为与官方一致**

## 0. 结论速览

| 问题 | v2 结论 |
|---|---|
| 已实现的能力包 | **5 个**：C8 探针、C1 镜像、C2 端口限速、C3 MIB/RMON、C4 组播 MDB；均为 **IMPLEMENTED + QEMU 门 PASS**，合并上板复核待 P0-V |
| H1（`unicast-fdb print` 硬挂） | **真机闭环**：Boot #34 命令 1.87 s 返回空列表、板子存活；关守卫 76.15 s 确定性复现挂死 → 根因归因成立 |
| 剩余工作包 | **20 个 / 98 人日**（含 1 个上板复核包 P0-V；原 C14 关闭、C15 并入 C23、U3 已完成） |
| 总工作量 | **约 124 人日**（已交付 26 + 剩余 98） |
| 下一步最划算 | **P0-V 上板复核（2）+ C5 FDB 全表 dump（5）**：`+0x188 dump2` 是今天最后一个「填了就改变用户可见行为」的 NULL 槽，且官方 `net` 每 10 个 tick 主动发 `0x89FC` |
| 最大的新风险 | `0x6100–0x615C` 与已证不存在的 `0x6000–0x60FF` **同属 Port 6 SGMII 块（512 B）**，但**不在** H1 守卫内；官方 `net` 的端口 doSet 会读写它 → 见 §1.4 / §6.1 |
| 不可逾越的红线 | 官方 ELF 禁改；冻结模块改动需 S-1；`fdb_set` 无删除语义需 S-1；`+0x1a0/+0x1a8` 仍 dead |

## 0.1 v1→v2 变更摘要（供逐行 diff）

| 类别 | 变更 |
|---|---|
| 状态 | C8/C1/C2/C3/C4 → **IMPLEMENTED**（ko 哈希 + QEMU 门结果见 §5.1）；H1 → **CLOSED（Boot #34）**；U3 Lever B → 已随 Boot #34 上线 |
| 记录更正 | `0x6020–0x602c` 是 **Port 6 SGMII 块**，不是「Music 命令窗口」；MIB 是**每端口 41 个具名计数器**（124 是冻结软件名表长度）；ACL 有**完整寄存器文档**；`0x2020–0x2030` = STAG01–67 + BSR_EXT1；v1 §5.2 的 P1/P4 小计有加法错误（见 §7） |
| 重新定价 | C5 8→5、C11(ACL) 10→7、C13 4→2、C14 2→0（关闭）、C12 5→8（上调，手册零覆盖且疑在不存在的块内） |
| 新增包 | C17 风暴抑制、C18 IGMP/MLD snooping、C19 LAG/trunk、C20 DSCP 映射、C21 leaky VLAN、C22 每队列 max-min 整形、C23 EEE、C24 环路检测、C25 802.1x |
| 新发现 | `0x6100–0x61FF` 守卫缺口；C4 生产补丁仍含 1 条 `EXPORT_SYMBOL`；补丁 diff 前缀不统一（C1/C2/C4 为 `a/en7581_fp/…`，C3/C8 为 `a/…`） |
| 用户指令 | 新增 §8「无 lan4 专门保护」（2026-12-03 指令），C1 补丁已按此修订为 r2 |

---

## 1. 基准与边界

### 1.1 PONWRT 基准的真实构成（不变，AA §1–§3）

- 交换机栈 = **上游 DSA**：`CONFIG_NET_DSA=y`、`CONFIG_NET_DSA_MT7530_MMIO=y`、`DSA_TAG_PROTO_MTK`。
- 构建树 `mt7530.c` 与 pristine 仅差 18 行（`ID_EN7581`/`ID_AN7583` 容错补丁 + 一行 `#include "mt7530-ffsw.c"`）。
- EN7581 窗口：`switch@1fb58000`，32 KiB（`0x8000`），16-bit reg / 32-bit val / stride-4 regmap；CPU 口 = 端口 6（`gdm1`，fixed-link 10G）。
- 板级端口映射：lan2/3/4 = `gsw_port2/3/4`（内部 PHY addr 10/11/12）；**lan1 = `gdm4`（EN8811 2.5G），完全绕过交换机**。
- **ffsw 已确认非厂商代码**，能力面窄于 DSA，仅作参考、不作硬件能力证据。

### 1.2 官方扩展机制的三条硬约束（不变，AB §A/§B/§C）

1. **身份链**：`ioctl(0x89F0)` → `mac->variant` → `net` 用它选 Ops 类；`ioctl(0x89F1)` 回 `mac+0x10`。
2. **绑定链**：`mac->type` 的真正绑定键是 **`id`**（`mac+0x08`）；variant 只决定用户态 Ops 类名与能力位图。
3. **注册链**：`register_switch_type()` 头插链表；DT `of_match` 的 `{id, variant}` 由 `switch_init_of()` 解析。

**「官方注册行为一致」可执行定义**（不变）：同一 compatible、`{id=51, variant=39}` 不变、`register_switch_type()` 先于 `platform_driver_register()`、ops 槽按 vendor 惯例填/NULL、不改 `switch_nl.c` 调度语义、不新造用户态可见协议号。

### 1.3 官方 Ops 家族全集（不变，AB §A.2；本板 variant `0x27` → Mediatek）

### 1.4 【v2 更正】`0x6000–0x61FF` 是 **Port 6 SGMII 寄存器块**，不是「Music 命令窗口」

MT7531 参考手册 §1.1（PDF 第 6 页）顶层内存映射逐字：

| Start | End | Size | Registers |
|---|---|---|---|
| `0x0000` | `0x0fff` | 4096 | ARL registers |
| `0x1000` | `0x10ff` | 256 | Scheduler registers |
| `0x1100` | `0x1fff` | 3840 | BMU registers |
| `0x2000` | `0x20ff` | 256 | Per-port ARL registers |
| `0x3000` | `0x30ff` | 256 | MAC registers |
| `0x4000` | `0x47ff` | 2048 | MIB registers |
| `0x5000` | `0x51ff` | 512 | Port 5 SGMII registers |
| **`0x6000`** | **`0x61ff`** | **512** | **Port 6 SGMII registers** |
| `0x7000` | `0x77ff` | 2048 | Switch system control registers |
| `0x7800` | `0x79ff` | 512 | Top registers |
| `0x7c00` | `0x7eff` | 768 | I/O registers |

要点：

1. `0x6020–0x602c` 因此是 **Port 6 的 `SGMII_MODE` 一类寄存器**（与 Port 5 的 `0x5020 = SGMII_MODE` 同构，由 MTK `mt7531.c` 的 `SGMII_REG(p,r)=0x5000+p*0x1000+r` 与上游 DSA `MT7531_SGMII_REG_BASE(p)=0x5000+(p-5)*0x1000` 双向印证；手册第 7 章只展开 Port 5，Port 6 无逐寄存器表，属**推断**而非明证）。
2. **「Music」是 RouterOS 用户态内部代号**（`MusicSwitchOps`、`switchmusic.cpp`、`/nova/store/net/music/`）。830 页手册中 `music` 出现 **0 次**；`0x6000` 只出现 1 次（§1.1 地址表）。
3. **H1 的修法仍然正确**：`gsw_valid_off()` 拒绝 `0x6000–0x60FF`，拒绝的是「EN7581 上不呈现的 Port 6 SGMII 块」，效果与拒绝「Music 窗口」完全等价。**代码不用改，只是命名错**（`wp12z` §10.4 已列 18 条逐句更正；注释措辞可在下次触碰时顺手改）。
4. **C14（`0x6004` 单 RMW）据此关闭**：`0x6004` = Port 6 的 `PCS_DEVICE_IDENTIFIER`（C45 3.3），块在 EN7581 不呈现，无实现价值（v1 的 2 人日归零）。
5. **【新风险】`0x6100–0x615C` 也在 `0x6000–0x61FF` 内**。官方 `net` 的端口 doSet（`0x61da4`）会读改写 `0x6110`、`0x6140`、`0x6150/54/58/5C`，并写 `0x6100/0x6104`；H1 守卫只覆盖 `0x6000–0x60FF`，**不覆盖 `0x61xx`**。若 EN7581 同样不呈现该块（大概率），一次 `switch port set` 就可能复现 H1 级挂死。处置见 §6.1（P0-V 内置守卫扩展 + 单发探针）。

---

## 2. 能力对照总表（v2）

图例：`P` = PONWRT(DSA) 有；`E` = 我方 en7581_fp 有；`N` = 官方 net 在 variant 39 上会调；`D` = v2 已实现（QEMU 门 PASS）。

| # | 能力 | P | E | N | v2 判定 |
|---|---|---|---|---|---|
| 1 | 桥 VLAN 过滤（硬件） | P | — | — | **REAL-GAP**：桥侧被 `switch_dev.c` `-EOPNOTSUPP` 拒绝（与 vendor 一致）→ C7（需 S-1） |
| 2 | PVID / untagged | P | 部分 | — | 我方 PVID 仅在 `vlan_filtering` 下编程；官方 `set_vlan_opts` 是桩 |
| 3 | FDB add/del（ATU） | P | 部分 | 部分 | **缺陷仍在**：`switch_dev.c:552/562` 只传 direct-port 标志（0/1），不传 add/delete → 全写 `STATIC_ENT`；需 S-1（C6） |
| 4 | FDB 全表 dump | P | — | **N** | **REAL-GAP**：`+0x188 dump2` 为 NULL，`net`（`0x6dd08`）每 10 tick 发 `0x89FC` 并忽略 `-EOPNOTSUPP`；ATU 搜索命令（START/NEXT + SRCH_END/SRCH_HIT/ADDR_INVLD）已在手册 §2.7.1 定义 → **C5，已降价** |
| 5 | MDB / 组播泛洪 | — | **D** | 是 | **已闭合**（C4：`+0xd8/+0xe0/+0xe8`；QEMU 11/11） |
| 6 | STP 状态 | P | **E** | **N** | 已闭合（0x89FE sub 1，板侧 PASS） |
| 7 | 端口矩阵 / 隔离 | P | **E** | 部分 | `+0x58` 为死槽（被 `set_switched` 早返回遮蔽） |
| 8 | 端口镜像 | P | **D** | **N** | **已闭合**（C1：`+0x158/+0x160`；QEMU 46/46；生产 ko 无导出） |
| 9 | 每端口 ingress policing | — | — | 部分 | PONWRT 也无；ACL Rate Control 表可承接（C11 的一部分） |
| 10 | 每端口 egress TBF 整形 | **P** | **D** | **N** | **已闭合**（C2：`+0x48`→ERLCR_P/GERLCR；QEMU 10/10 + 负向对照） |
| 11 | VLAN 翻译 / QinQ | — | — | — | Music 家族专属，variant 39 不可达 |
| 12 | QoS / PCP / DSCP 映射 | — | — | — | **v2 可做**：PIM1–PIM7 全字段（C20）；`0x4030` 表路径仍高风险（C10） |
| 13 | LAG / trunk 聚合 | — | — | — | **v2 可做**：PTC/PTHS/PTGC0-2/PTGSC0-2，3 组 × 2 口（C19） |
| 14 | RMON / MIB 统计 | P | **D** | — | **已闭合**：41/41 具名计数器上送（C3；冻结 124 名表置有效 39 项 + 聚合/宽读） |
| 15 | per-VLAN / per-port fast-age | — | `port_flush(vid)` 可直调 | — | 我方优于 DSA |
| 16 | MTU | P | **E** | — | 已闭合 |
| 17 | CPU-port / DSA tagging | P | **E** | — | 已闭合（`gdm1`/CPU port 6） |
| 18 | EEE / LPI | P | — | — | **v2 可做**：PMEEECR 全字段（C23） |
| 19 | PHY C22/C45、MDIO | P | 经 phy_helper | — | C16 可选补全（R-04 禁 Marvell 不变） |
| 20 | ACL / policy | — | — | `0x6040` 窗口 | **v2 升级为 M/L**：VTCR 12 操作码 + ACL 三表全字段（C11）；仍须 C8 先探 `0x6040` |
| 21 | PMCR 扩展 / 队列→端口映射 | — | — | `0x3000–0x309C` | 高风险未决（C9）；手册中 `0x3080/88–9C` 与 `0x3050–0x30AF` 是 MAC 块内**空洞**，无定义 |
| 22 | 端口属性 / 采样目标 | — | — | `0x6100–0x615C` | **降级为可行性待判**（C12）：手册零覆盖，且疑在 EN7581 不呈现的 Port 6 块内 |
| 23 | 单发 RMW 寄存器 `0x6004` | — | — | — | **关闭**：Port 6 `PCS_DEVICE_IDENTIFIER`，块不存在 |
| 24 | 每端口 5 连续寄存器 `0x2020–0x2030` | — | — | 是 | **不再是黑盒**：STAG01/23/45/67 + BSR_EXT1，逐位定义齐全 → C13 降价 |
| 25 | 广播/组播/未知单播风暴抑制 | — | — | 间接 | **新**：BSR/BSR_EXT1-3 + 每口速率档（C17） |
| 26 | IGMP/MLD snooping 卸载 | — | 部分（C4 承载组播条目） | — | **新**：ISC/IMC/PIC/QRY_FFP（C18） |
| 27 | 每队列 max-min 整形 | — | — | — | **新**：MMSCR0-3（C22） |
| 28 | Leaky VLAN | — | — | — | **新**：PVC BC/MC/UC/IPM_LKYV_EN（C21） |
| 29 | 环路检测 | — | — | — | **新**：LPDET_CTRL/SA/RXSA（C24） |
| 30 | 802.1x 端口/MAC/Guest VLAN | — | — | 可能 | **新**：PSC SA_LOCK/TX/RX_PORT_LOCK + VTC.GUEST_MEM（C25） |

---

## 3. 内核侧空挡现状（v2 更新）

- **45 个 ops 槽**：**已实现 32**（v1 的 26 + C1 的 `+0x158/+0x160` + C2 的 `+0x48` + C4 的 `+0xd8/+0xe0/+0xe8`）、**仍 NULL 13**（其中结构死槽 3：`+0x58`/`+0x1a0`/`+0x1a8`）。32 + 13 = 45。
  - 附注：v1 §3 写的「26 已实现 + 17 故意 NULL + 3 结构死槽」计数不自洽（26+17+3 = 46，且死槽本就属于 NULL）。按 `wp12ac_gap_table.tsv` 逐行重算：改造前 26 实现 / 19 NULL（含 3 死槽），26+19 = 45 才自洽。
- v1 说「只有 4 个 NULL 槽填充后会改变今天的用户可见行为」。**其中 3 个已填**（`+0x158`、`+0x160`、`+0xd8`），**只剩 `+0x188 dump2`** —— 这正是 C5，也是官方 `net` 每 10 tick 主动调用一次的槽。
- 其余 NULL 槽要么官方不调用（`+0x98/+0xd0/+0xe0/+0xe8/+0xf0/+0xf8/+0x100/+0x190/+0x198`），要么结构不可达（`+0x58/+0x1a0/+0x1a8`）。注意 `+0xe0/+0xe8` 已被 C4 填充，从「官方不调用」名单移出。
- **两个必须走 S-1 的冻结面缺陷（不变）**：
  1. `switch_dev.c` 丢弃 FDB add/delete 事件类型 → 无法删除 ATU 条目（C6）；
  2. 接 NETLINK-31 芯片槽（`+0x1a0/+0x1a8`）需改 `switch_nl.c` 分派（判不可达，不建议）。

---

## 4. 用户态扩展方案（基本不变）

### 4.1 可做的事（不改官方 ELF）

| 方案 | 机制 | 合规性 | v2 备注 |
|---|---|---|---|
| U1 保持 variant 39 + Mediatek Ops | 现状 | 完全合规 | 数据面靠内核后端补槽；C1/C2/C4 即此路径 |
| U2 改 `switch_type.variant` 让 net 选别的 Ops 类 | `0x89F0` 回值 | 合规（DT/后端自定） | 只换菜单/能力位图；**仍未做**（2 人日，可选） |
| U3 console `.mem` 挂载 Music 菜单（Lever B） | S-8 数据文件 | 合规但属**超出官方奇偶** | **已完成**：Boot #34 `.mem` `5a566ab8…`，`switch acl print` 可达（无 `bad command name`） |
| U4 新增独立 RAM-only provider | S-9 | 合规 | C20/C22/C24/C25 若无官方通道时的兜底（成本最高） |

### 4.2 不能做的事（不变）

- 给 `net` 增加新的 Ops 类（官方 ELF 禁改）。
- 让 Music 家族在 variant 39 上真正生效而不改用户态：`net` 侧无 Music 发送点。
- 用 `variant` 冒充别的家族获得新通道（绑定键是 `id`）。

### 4.3 官方注册行为一致性检查单（不变，交付时逐项签字）

`of_match` 保持 `rb,switch-mt7531ae`、`{id=51,variant=39}`；`register_switch_type()` 先于 `platform_driver_register()`；ops 槽填/NULL 与 alder 模型一致；不新增协议号；`type->id < 0x34`；`switch_nl.c` 零改动；每槽有 REA/寄存器证据。

---

## 5. 工作包与工作量

> 规模：S ≤ 2 人日、M 3–5、L 6–10、XL >10。人日含 REA+实现+QEMU+文档，不含排队与板上等待。

### 5.1 已实现（DONE）——IMPLEMENTED + QEMU 门 PASS

| 包 | 内容 | 生产 ko sha256（字节） | QEMU 门结果 | 板上状态 |
|---|---|---|---|---|
| **C8** | debugfs 单发探针 `en7581_gsw/probe`（每次恰一次 `readl/writel`；`probe_write_enable` 默认 0；`probe_radius` 未知窗口告警；无条件拒绝 `0x6000–0x60FF`） | `1fe218ff92d16860e06e386dc29761ba28729c183301ff5c5b04dced040e7b65`（1,235,280 B，与 C3 同一次构建） | 14/14 PASS（C8.a–e + C3.a–c，含 `block_music_win=0` 仍拒绝 `0x6020` 的反证） | 待 P0-V |
| **C3** | MIB 补齐：`gsw_mib_items[]` 33→39 项，覆盖 41 个具名计数器中除 TOC/ROC（尾部 64 位宽读）外全部；41/41 上送 | 同上 `1fe218ff…` | 与 C8 同批共 14 项 PASS（C8.a–e + C3.a–c，含 `get_sset_count==126`、`tx byte(29)` 不发布、6 条新映射逐一命中） | 待 P0-V |
| **C1** | 端口镜像 `+0x158/+0x160`（`MT7531_CFC` bit19-16 + `PCR` bit8/9；单监视口；`-EEXIST`；CPU 口结构性拒绝；**lan4 放行**） | `0ab4026ee723b2b65172bc8bd7a8e28118d51d82cb87ebce0f4b5e0ac0ed94ab`（1,236,192 B；补丁 `EXPORT_SYMBOL*=0`） | 46/46 PASS（r2；含 `PCR(6)` 不动、`CPU_PMAP` 保持、fdb_get 回归） | 待 P0-V |
| **C2** | 端口限速 `+0x48`：官方 `net` 单位 = **kbit/s**（反汇编 `0x8e760..0x8e7f0` 证明），编码 `rate_kbps=tx_kbps<<3` → `ERLCR_P`；init 写 `GERLCR.EGR_BC=0x18`；Scheduler 区间守卫 `0x1000–0x16FF` | `31a83c7227f043e4488cc74920151a7806317b6521541da0f859963626d030f2`（1,224,288 B） | 10/10 PASS + 负向对照（槽 NULL 时静默 no-op） | 待 P0-V（`0x1040/0x10E0` 从未被官方模块访问，首次触碰须 C8 单读） |
| — | *注：五个包各自构建在**独立工作副本**上（基线均为 H1 之后的共享树），彼此未叠加，因此 ko 字节数不可横向比较；C8+C3 是同一次构建（同一 ko）。* | — | — | — |
| **C4** | 组播 MDB `+0xd8/+0xe0/+0xe8`：STATIC_EMP 探测 → FDB_READ 回读端口图 → OR/AND → FDB_WRITE；`update_mc_flooding` 重建 `MFC.UNM_FFP`；R-10 范围断言仅 `0x0000–0x0FFF` + `MFC` | `a4f3dd71dd28bbc227f8808aa32d8a0278feae125d66ff644250fbf202ab7bfd`（1,228,456 B；**生产补丁仍含 1 条 `EXPORT_SYMBOL(en7581_gsw_qemu_set_fp)`，见 §7.6**） | 11/11 PASS（G0–G9 + 反证 G8 + fdb 回归 G9） | 待 P0-V |
| **U3** | Lever B `.mem` 交付 | `.mem` `5a566ab8d959db12f317ed55a3b80462d2e18b94ac044a50f45b2b7619200b13` | — | **Boot #34 已上线**（`switch1 MediaTek-MT7531AE`、`acl print` 可达） |
| **H1** | `block_music_win` 守卫（`wp12z2`） | `21435a37f0af8296b45a50d3b1a3ba270e2de464d9621ccef143a0c3b7cae2d0`（1,211,736 B） | QEMU a/b/c/d PASS | **CLOSED（Boot #34）**：`unicast-fdb print` 1.87 s 返回空表、串口 62 ms 内 10 条 reject、板子存活；关守卫后 76.15 s 无 prompt + 双失联 + 看门狗复位 → 证伪对照成立 |

**共同工程事实**（每包自证，入库前需复核）：

- 冻结 `switch/` 零改动（`switch.ko` 恒为 `1803b466370e3d70134b4cf26cbedaf5c95a6a6b1bf9483063de8c1c8b028071`）；
- 内核 `Module.symvers` 构建前后恒为 `8d6da9db5ce4ff59b5532d0db282842a2d023a1846e6c8a7a08d148c90476b7f`（夹具自证）；
- 五份生产补丁：C8 `54dfcf33…`、C3 `c259158a…`、C1 `9917a51d…`、C2 `bce2f742…`、C4 `d3137aa2…`（哈希见各自 `SHA256SUMS.wp12*`）；
- 五包分别构建在五个私有工作副本上，**互未叠加**；合并上板需要一个"五合一"构建（P0-V）。

### 5.2 剩余工作包（含新包）

| 包 | 内容 / 寄存器 | 用户态通道 / 冻结槽 | 需 S-1 | 风险 | 规模 | 人日 |
|---|---|---|---|---|---|---|
| **P0-V** | 「五合一」合并构建 + 上板复核 C8/C1/C2/C3/C4；并把 H1 守卫从 `0x6000–0x60FF` 扩到 `0x6000–0x61FF`（新模块参数或扩展现有参数），先单读 `0x6100` 定性 | 复用 `+0x168/+0x170`；C8 探针 | 否 | 中（探针本身即风控） | S | **2** |
| **C5** | FDB 全表 dump：ATU 搜索 `ATC.AC_CMD=4(START)/5(NEXT)` + `SRCH_END(bit14)/SRCH_HIT(bit13)/ADDR_INVLD(bit12)`；`AC_MAT` 可选"全部 MAC 项/全部静态项"；条目从 `TSRA1/2 + ATRD` 解析 | **`+0x188 dump2`**（NULL；官方 `net` `0x6dd08` 每 10 tick 发 `0x89FC`，当前 `-EOPNOTSUPP` 被忽略） | 否 | 中 | M | **5** |
| **C6** | FDB 删除缺陷修复（`switch_dev.c` 传 add/del） | 冻结 `switch_dev.c` | **是** | 低 | S | **3** |
| **C7** | 桥 VLAN 硬件卸载（`PORT_VLAN` 拒绝 → `port_add_vlan`） | 冻结 `switch_dev.c` | **是** | 高（桥断管理口，串口兜底） | L | **8** |
| **C9** | `0x3000–0x309C` PMCR 扩展/队列映射 REA + 探针。**手册核实：`0x3080/0x3088–0x309C` 是 MAC 块（`0x3000–0x30FF`）内的空洞，无定义** | 官方 `net` 直写；无槽 | 否 | 高 | L | **8** |
| **C10** | `0x4030–0x4070` QoS 表窗口 REA + 探针。**手册核实：`0x4030–0x406C` 落在端口 0 的 MIB 块（`0x4000–0x40FF`）内 —— `0x4030/34/38/3C/40/44` 是 TX 长度桶计数器、`0x4048/4C` 是 TOC、`0x4060–6C` 是 RX 计数器；`0x4050/54/58` 手册 0 命中**。官方 `net` 把 `0x4030` 当 QoS 命令寄存器写 —— 同一地址不可能既是只读计数器又是命令窗 | 官方 `net` 直写；无槽 | 否 | **极高（疑不可行）** | L | **8**（先花 1 天做 `0x4030` 单读判定：若读回是计数器形态则整包关闭） |
| **C11** | **ACL/policy（原 C11，已升级）**：`VTCR(0x90)` 12 个操作码（4/5 读写 ACL 项、8/9 读写 Mask、10/11 读写 Rule Control、12/13 读写 Rate）+ `VAWD1..VAWD8`；ACL Rule 256×16 B、Mask 128×16 B、Rule Control 128 项、Rate 14-bit + `RATE_EN/MANG_EN` | 文档路径 = VTCR 表访问（我方已用于 VLAN，机制已证）；官方 `net` 走 `0x6040` 命令窗（与 `0x6020` 同构）→ 二选一 | 否（若走 `+0x198 ioctl`/自有 provider）；走官方 `net` 则需先解 `0x6040` | **高**（ACL 表在 `0x0000–0x00FF` ARL 块内、`VTCR` 机制已证 → 本体风险中；但 `0x6040` 与已证挂死窗口**同段同构**，官方路径必须 C8 先探） | L | **7** |
| **C12** | `0x6100–0x615C` 端口属性/采样窗口。**手册零覆盖**：830 页中 `0x61xx` 命中 0。整段位于 Port 6 SGMII 块 `0x6000–0x61FF` 内；按 Port 5 同构推断，`0x61xx` 对应 Port 5 的 `0x51xx`，而手册的 `sgmii_reg_phya_0` 模块（基址 `0x5100`）**只列出 `0x5128` 一个寄存器**，`0x5100/0x5110/0x5140/0x5150–0x515C` 全部无定义 —— 即 Port 5 侧同样没有可对照的字段定义 | 官方 `net` `0x61da4` 直写；无槽 | 否 | **高（可能整体不可行）** | L | **8**（其中 1 天做单读判定；若块不存在则余 7 天不花） |
| **C13** | `0x2020–0x2030` 语义：= `STAG01/23/45/67`（8 个 12-bit VID 索引）+ `BSR_EXT1`（风暴抑制扩展 I）。**官方 `net` doSet 直接写这 5 个寄存器** | 官方 `net` 直写；无槽；后端只需保证 `0x170` 放行 | 否 | 低 | S | **2** |
| **C14** | ~~`0x6004` 单 RMW~~ | — | — | — | — | **0（关闭）** |
| **C16** | PHY C45 补全（phy_helper 边界内） | `phy_ops` | 否 | 中 | M | **4** |
| **C17** | **风暴抑制**：`BSR(0x201C+p*0x100)`、`BSR_EXT1/2/3(0x2030/34/38+p*0x100)`（p5/6 另有 EXT4/5）；字段 `STRM_MODE(31)`、`BC_INC(30)/MC_INC(29)/UC_INC(28)`、`STRM_DROP(27)`、`STRM_PERD(26)`、`STRM_UNIT(25:24)`、`STORM_1G/100M/10M(23:16/15:8/7:0)` | 官方 `net` doSet 把 `0x2030` 当第 5 个参数直写（即 BSR_EXT1）；**但 `net` 内含 `storm rate not supported` 校验串**，须先确认本家族是否被拒；被拒则走 S-8/Lever B 或 S-9 provider | 否 | 低–中（与 `net` 共享 `0x2030` 写权） | S | **3** |
| **C18** | **IGMP/MLD snooping 卸载**：`ISC(0x18)`（`MLD_RP_EN/IGMP_RP_EN/ROBUST_VAR/QRY_INTL/DEF_RP`）、`IMC(0x1C)`（IGMP/MLD 报文 TO_CPU/镜像/EG_TAG/LKY/PRI）、`PIC(0x2008+p*0x100)`（join/query enable）、`MFC.QRY_FFP(0x10 bit7:0)` | 复用已实现的 `+0xd8/+0xe8`；**建议只开 query 泛洪口图 + CPU trap，不开硬件 join**（否则与 bridge2 软件 MDB 争真源） | 否 | 中–高（两套 snooping 真源冲突） | M | **5** |
| **C19** | **LAG/trunk**：`PTC(0x100)`（`INFO_SEL` 7 位哈希字段：源端口/MAC SA/DA/SIP/DIP/SPORT/DPORT）、`PTHS(0x104)`、`PTGC0-2(0x108/10C/110)`（每组 2 口 + `SA_LRN_PORT` + `LINK_DWN` + `EN`）、`PTGSC0-2(0x114/118/11C)`、`SPTC0(0x120)` | 冻结 `switch_type.bond_count/bond_add/bond_set_state/bond_flush` 全部存在（现 NULL）；填 `bond_count` 后 `switch_type.c:434` 分配 `mac->bonds`，冻结 bond 路径整体激活。**但 6.18 `bonding.ko` 无 `switch_bond_*` 钩子**；官方 5.6.3 `bonding.ko` 用 `__symbol_get` 取 `switch_bond_add/del/set_state`（已反汇编证实）→ 需给 bonding 打同型补丁 | **是（bonding.ko）** | 中–高 | L | **9** |
| **C20** | **DSCP→优先级映射**：`PIM1–PIM7(0x58–0x70)`，64 个 DSCP × 3-bit 优先级，复位值 `0..63→0..7` | `net` doSet 不写 PIM；Music `0x51 qos-dscp-map` 在 variant 39 不可达 → 静态默认表（后端 init）或 `+0x198 ioctl` + provider | 否 | 低 | S | **3** |
| **C21** | **Leaky VLAN**：`PVC(0x2010+p*0x100)` 的 `BC_LKYV_EN(13)`、`IPM_LKYV_EN(4)`、`MC_LKYV_EN(3)`、`UC_LKYV_EN(2)` | `+0xc8 port_set_vlan_opts` 现为桩（`0x89FE sub 6`，arg 仅 2 bit）→ 可扩展其语义，或走 `+0x198` | 否 | 低 | S | **2** |
| **C22** | **每队列 max-min 整形**：`MMSCR0/1_QxPp`（`0x1000+p*0x100+q*8`）、`MMSCR2/3_QxPp`（`+0x50` 起）、`MMSCR_Pp(0x1090+p*0x100)` 的 `MIN_MAX_TB_EN`；字段 `MIN/MAX_RATE_EN`、`EXP(4b)`、`MAN(8b)`（rate=`MAN*10^EXP*1Kbps`）、SP/RR/WFQ、`MAX_WEIGHT` | 无槽；需 `+0x198` + provider（S-9）或静态策略 | 否 | 中（Scheduler 块，C2 已建 `0x1000–0x16FF` 区间守卫） | L | **8** |
| **C23** | **EEE / LPI**（吸收 v1 的 C15）：`PMEEECR(0x3004+p*0x100)` 的 `WAKEUP_TIME_1000/100(31:24/23:16)`、`LPI_THRESH(15:4)`、`LPI_MODE_EN(0)` | 冻结 `switch_port_ethtool_ops` 无 `get/set_eee`；`net` 不碰 → 静态使能或 `+0x198` | 否 | 低 | S | **2** |
| **C24** | **环路检测**：`LPDET_CTRL(0x30C0)`（每口 `EN0-6`、`PERIOD_EN`、`ALARM_EN`、`PASS`、`PERIOD`、`LED_RATE`、`THRESHOLD(18:16)`；状态 `ST_LOOP(15)/ST_BCST(14)`、`ALARM0-6` W1C）、`LPDET_SA_MSB/LSB(0x30C8/CC)`、`LPDET_RXSA_MSB/LSB(0x30D0/D4)` | 无槽；状态可经 debugfs 或 provider 暴露 | 否 | 中（会主动发检测帧上线；默认广播风暴模式） | M | **4** |
| **C25** | **802.1x**：`PSC(0x200C+p*0x100)` 的 `SA_LOCK(3:2)`、`TX_PORT_LOCK(1)`、`RX_PORT_LOCK(0)`、`MAC_SA_LRN(19:8)`、`SA_CNT_EN(5)`；`VTC(0x14).GUEST_MEM(7:0)` | 官方 `net` 有 `blocked by dot1x` 串，`.mem` 有 `dot1x/eapol/guest-vlan-id` → 须先 REA 确认 `net` 是否已用 `0x89F9` 写 PSC/VTC；已写则后端零改动 | 否 | 中（锁口会断管理；按 §8 **不加 lan4 保护**，串口兜底） | M | **5** |
| **U2** | variant 能力位图点亮实验（可选） | `0x89F0` 回值 | 否 | 低 | S | **2** |

### 5.3 人力汇总（v2）

| 分类 | 工作包 | 人日 |
|---|---|---|
| **P0-done（v1 定义的 P0 前置）** | C8 + C1 + C3 | **11（已完成）** |
| **P1-done** | C2 + C4 | **13（已完成）** |
| **P4-done** | U3 Lever B | **2（已完成）** |
| **已交付合计** | 6 包（含 U3） | **26** |
| P0-V 上板复核（新增） | P0-V | 2 |
| P1 用户可见、无需 S-1 | C5, C13, C17, C20, C21, C23, C24, U2 | **23** |
| P2 需 S-1 豁免 | C6, C7, C19 | **20** |
| P3 高风险 / 新窗口 / 重研究 | C9, C10, C11, C12, C18, C22, C25 | **49** |
| P4 可选 / 低优先 | C16 | **4** |
| **剩余合计** | **20 包** | **98** |
| **总计** | **26 已交付 + 98 剩余** | **约 124 人日** |

> 参考线：只做 **P0-V + P1**（复核 + 全部低风险新能力）＝ **25 人日 / 9 包**，可让 FDB 全表、风暴抑制、DSCP 映射、leaky VLAN、EEE、环路检测等能力落硅。
> 再加 P2（S-1 三件套）＝ **45 人日 / 12 包**，补上 FDB 删除、桥 VLAN 卸载、LAG 真聚合。
> P3 的 49 人日属"探索 + 高风险"：**C10 疑不可行**（官方 QoS 命令窗与手册 MIB 计数器地址冲突，先 1 天单读判定）；**C12 疑不可行**（整段在 EN7581 不呈现的 Port 6 块内，先 1 天单读判定）；C11 的 `0x6040` 路径与已证挂死窗口**同段同构**，必须先有 C8 单发证据（VTCR 路径则安全得多）。三包合计 24 人日中，乐观情形只需 3 天判定即可关闭 16 天。

### 5.4 关键路径（v2）

```
[已完成] H1(2) ─ C8(3) ─ C3(3) ─ C1(5) ─ C2(5) ─ C4(8)
                                     │
P0-V 五合一上板复核 + 0x61xx 守卫扩展 (2)
 ├─ C5 FDB dump (5) ── C6 FDB删 (3, S-1) ── C7 桥VLAN (8, S-1)
 ├─ C13 (2) ─ C17 风暴 (3) ─ C21 leaky (2)
 ├─ C20 DSCP (3) ─ C23 EEE (2) ─ C24 环路 (4)
 ├─ C11 ACL (7) ── C18 snooping (5) ── C22 整形 (8)
 ├─ C19 LAG (9, bonding.ko S-1)
 └─ C12 0x61xx 判定 (1→8) ─ C9/C10 窗口 REA (8+8) ─ C25 802.1x (5)
```

### 5.5 「再投一波能买到什么」

> 一波按 **≈10 人日** 计（一个 agent 冲锋波 + 一次上板窗口）。

| 方案 | 内容 | 人日 | 板上新增事实 | 风险 |
|---|---|---|---|---|
| **A 复核优先（推荐）** | P0-V(2) + C5(5) + C13(2) | **9** | 5 项已实现能力从"QEMU 证明"升级为"真机证明"；FDB 全表 dump 可用（`net` 每 10 tick 主动调用 `0x89FC`，CLI 的 `host print`/FDB 相关页面不再只靠单条查询） | 低 |
| **B 低风险新能力** | C17(3) + C20(3) + C21(2) + C23(2) | **10** | 风暴抑制、DSCP→优先级、leaky VLAN、EEE 四项落硅，全部在已文档化的 ARL/PVC/PMEEECR 块内 | 低 |
| **C 大件** | C19 LAG(9) | **9** | bond 真正聚合：3 组 × 2 口，哈希字段可配（源端口/SA/DA/SIP/DIP/SPORT/DPORT）；需同时打 bonding.ko 补丁 | 中–高 |
| **D 高价值高风险** | C11 ACL(7) + `0x6040` 单发探针（含在 C8 内） | **7** | ACL 规则/掩码/Rule Control/Rate 四表可编程；**前提**是 `0x6040` 或 VTCR ACL 路径被证明安全 | 高 |

> 完成 A 后：剩余 **89 人日 / 17 包**；板上"已证明"能力从今天的 2 类（H1 + 既有 STP/MTU/CPU-tag）增至 8 类。

---

## 6. 每波强制门（S-7 五步 + 既有规则，不变）

1. **REA**：新槽必须有官方 `net` 函数号/伪代码行，或 vendor 寄存器常量/手册页作证据；
2. **源码**：只改 `en7581_fp/`；冻结件改动必须 S-1 三件套（逐处证据 + 豁免条目 + 独立可回退 patch）；
3. **QEMU**：S-5 先行；硬件无关路径必须过；
4. **上板**：RAM-only、单飞锁、Boot 台账、串口证据、`write-sect 0/0`、`export diff 0/0`；
5. **入库**：S-7 授权 commit；推送仍需用户明确要求（R-09）。

### 6.1 寄存器安全协议（v2：以 C8 探针为强制第一步）

**第 0 步（强制）**：任何新窗口的第一次访问，必须用 **已实现的 C8 探针**：

```
# 只读（默认；probe_write_enable=0）
echo 0x6100 > /sys/kernel/debug/en7581_gsw/probe     # 或 "r 0x6100"
# 仅在只读安全、且已取得 3 次单发证据后，才允许单写：
echo 1 > /sys/module/en7581_fp/parameters/probe_write_enable
echo "w 0x6100 0x0" > /sys/kernel/debug/en7581_gsw/probe
```

- 每次写入 debugfs **恰好一次** 32 位访问，无轮询、无批量；
- `0x6000–0x60FF` 由探针**无条件拒绝**（即使 `block_music_win=0`），与 H1 等价；
- `probe_radius=1`（默认）对「未知窗口」记 `pr_warn` 留痕；
- 每次触碰前后各取一次 `switch print` + `host print`。

**v2 新增安全事实（必须遵守）**：

| 事实 | 含义 | 处置 |
|---|---|---|
| `0x6100–0x615C` ⊂ `0x6000–0x61FF`（Port 6 SGMII 块），但**不在**现有守卫 | 官方 `net` 的 `0x61da4` 会读写它；`port set` 可能复现 H1 级挂死 | **P0-V 内置**：单读 `0x6100`（只读）定性；把守卫扩到 `0x6000–0x61FF` 并保留开关 |
| `0x3080/0x3088–0x309C` 是 MAC 块 `0x3000–0x30FF` 内的**空洞**（手册该块只定义 `0x3000–0x304C`、`0x30B0–0x30B8`、`0x30C0–0x30D4`、`0x30E0–0x30F8`；`0x3050–0x30AF` 与 `0x3080–0x309C` 均 0 命中） | 手册无定义，`net` 当命令寄存器用 | C9 立项前必须单发读 + 写后立即读回 |
| `0x4030–0x406C` 落在**端口 0 的 MIB 块** `0x4000–0x40FF` 内：`0x4030/34/38/3C/40/44` 是 TX 长度桶计数器、`0x4048/4C` 是 TOC 高低字、`0x4060–0x406C` 是 RX 计数器；而官方 `net` 把 `0x4030` 当 QoS 命令、`0x4050/54/58/6C` 当端口位图/控制（这四个地址手册 0 命中） | 官方语义与手册语义**直接冲突**：同一地址既是只读计数器又是读写命令寄存器，二者不可能同时成立 → 该"QoS 窗口"很可能是 `net` 对**另一个芯片家族**的代码路径 | C10 风险由「高」升为「**极高/疑不可行**」：立项前必须先证明 `0x4030` 在本板可写且不破坏 MIB |
| `0x2020–0x2030` = STAG01–67 + BSR_EXT1 | 不再是黑盒，但 `net` doSet 与后端可能双写 | C13/C17 写入前先读回，避免与 `net` 竞争 |
| `0x1040/0x10E0`（ERLCR/GERLCR）从未被任何官方模块访问 | C2 只在 QEMU 证明 | **P0-V 第一件事**：单读 `0x1040` 与 `0x10E0` |

---

## 7. 记录更正清单（v1 → v2 逐条）

| # | v1 位置 | v1 原文 | v2 更正 | 依据 |
|---|---|---|---|---|
| 7.1 | §0 表、§2 行 20、§5 C11 | 「`0x6020`/Music 引擎命令窗口」 | `0x6000–0x61FF` = **Port 6 SGMII 寄存器块**（512 B）；「Music」只是用户态代号，手册 830 页出现 0 次 | RM §1.1（PDF 6）；MTK `mt7531.c`；DSA `MT7531_SGMII_REG_BASE` |
| 7.2 | §2 行 14、§5 C3 | 「MIB 33/124 项」 | 硬件是**每端口 41 个具名计数器 + 8 个 ARL 事件计数器**；124 是冻结 `switch_stat_names[]` **软件名表**的长度，不是计数器数 | RM §6.2.1 Table 6-1（PDF 505–506）；MTK `STATS_*` 41 个；DSA 41 个偏移 |
| 7.3 | §2 行 20、§5 C11 | 「ACL/policy 无硬件文档，表深/key 布局全是黑盒，XL」 | ACL **有逐字段文档**：Rule 256×16 B、Mask 128×16 B、Rule Control 128 项、Rate 14-bit；`VTCR.FUNC` **12 个有效操作码**（4/5、8/9、10/11、12/13）；规模 XL→L，风险 极高→高 | RM §2.6（PDF 19–21）、§2.7.1（PDF 49） |
| 7.4 | §2 行 24、§5 C13 | 「`0x2020–0x2030` 盲写 per-port 5 连，语义未知」 | = `STAG01/STAG23/STAG45/STAG67`（8 个 12-bit VID 索引）+ `BSR_EXT1`（风暴抑制扩展 I），逐位定义齐全 | RM §2.7.2（PDF 66–68、77–79）；`net` `0x61da4:270-274` |
| 7.5 | §5.2 汇总表 | P1=30、P4=12，合计 90；表头写「17 个工作包」 | **两处小计各错 2**（P1 各项实为 32、P4 实为 10），两错互相抵消，总数 90 恰好正确；且表内实有 **18 行**，非 17 | v1 §5.1 各行求和 |
| 7.6 | §5 C4 交付（新增事实） | — | C4 的**生产补丁仍含 1 条 `EXPORT_SYMBOL(en7581_gsw_qemu_set_fp)`**（`wp12c4_mdb_offload.patch:341`），与 C1/C8「导出拆到 staging-only 补丁」的先例不一致 → 入库前必须拆分 | `grep -c EXPORT_SYMBOL` 各补丁：C1=0、C2=0、C3=0、C8=0、C4=1 |
| 7.7 | §5 补丁管理（新增事实） | — | 补丁 diff 前缀不统一：C1/C2/C4 为 `a/en7581_fp/…`（从模块父目录 `-p1`），C3/C8 为 `a/…`（从模块目录 `-p1`）；且 C1/C2/C4 均改 `en7581_switch_ops.c` 同一区域，**顺序 apply 会冲突** → 合并波须做 squash 或统一前缀后重排 | 各补丁文件头 + `patch --dry-run` 结果 |
| 7.8 | §5 C14 | `0x6004` 单 RMW，2 人日 | **关闭**：`0x6004` = Port 6 `PCS_DEVICE_IDENTIFIER`（C45 3.3），块在 EN7581 不呈现 | RM §1.1、§7.4（Port 5 `0x5004` 同构） |
| 7.9 | §5 C15 | EEE/LPI 2 人日 | 并入 **C23**（同一能力，避免重复计数） | — |
| 7.10 | §7 合并关系 | 「H1 待上板」 | **CLOSED（Boot #34）**：1.87 s 返回空表；关守卫 76.15 s 复现挂死 | `board18_wp12z2/wp12z2_board34_report.md` |

---

## 8. 无 lan4 专门保护（2026-12-03 用户指令）

### 8.1 指令原文（逐字）

> 「不用专门保护lan4，有问题定位可以走串口」

### 8.2 适用范围与理由

| 项 | 内容 |
|---|---|
| 约束对象 | **全部后端代码**（`en7581_fp/` 及后续所有新包）：不得再出现「管理口/ lan4 不可参与 X」这类**策略性**守卫 |
| 允许的例外 | **CPU 口（GSW id 6）的结构性拒绝**：它是到主机的汇聚通道，DSA 从不把它注册成用户端口，镜像/限速进或出它没有硅片语义。这一条**保留** |
| 诊断方式 | 出错走**串口 + 继电器**，不靠后端预防性拦截 |
| 依据 | R-01（官方二进制行为为准）：官方 alder `ppe_ops_set_mirror()` 只按端口参数编程，**没有**「管理口不可镜像」检查；板级额外保护会造成永久行为偏离 |
| 可恢复性 | 板子只跑 RAM-only 镜像，最坏情况串口 + 继电器恢复；错误的镜像/风暴/锁口配置是可诊断的，不是致命的 |

### 8.3 C1 补丁已按此修订（r2）

| 位置 | r1（已作废） | r2（现行） |
|---|---|---|
| `en7581_gsw.c` 镜像段 | 有 `EN7581_GSW_MGMT_PORT` 定义 + lan4 `-EINVAL` | 定义与分支**删除** |
| `gsw_mirror_port_ok()` | `port < PORTS && port != CPU && port != MGMT` | 只剩 `port < PORTS && port != CPU_PORT` |
| lan4 作为源/监视口 | `-EINVAL` | **放行**（r8/r11/r18 实测 `ret=0`，`PCR(4)`/`CFC` 正确置位） |
| 生产 `en7581_fp.ko` | `891af346…`（旧） | `0ab4026e…`（1,236,192 B） |
| QEMU 门 | 36/36 | **46/46** |

> **对后续包的约束**：C17/C24/C25 尤其容易"顺手保护管理口"——**一律禁止**。C25（802.1x 端口锁）如把 lan4 锁死，按 §8.2 走串口恢复，不加守卫。

---

## 9. 与既有任务的合并关系（v2 更新）

| 既有任务 | v1 状态 | v2 状态 | 与本方案关系 |
|---|---|---|---|
| H1 硬挂修复（wp12z2） | QEMU ACCEPT，待上板 | **CLOSED（Boot #34）** | C8 探针的先例；`block_music_win` 已是生产参数 |
| R-08 镜像 | ACCEPT | ACCEPT | en7581_fp 27 文件 0 差异 |
| S-7 入库（`-be` PASS 集） | 待做 | 待做 | 需合并 C8/C3/C1/C2/C4 五补丁（见 §7.6/§7.7） |
| Lever B 去留 | 用户定"修复 H1，交付后议" | **已上线**（Boot #34 `.mem` `5a566ab8…`） | U3 完成；"去 experimental"的文档清理并入 S-7 波 |
| `XG040G-PPP-LIFECYCLE-001` | 归档分歧 | 归档分歧 | 无关 |

---

## 10. 建议排期（v2，12 轮）

| 轮 | 内容 | 预计 |
|---|---|---|
| W1 | **P0-V**：五合一构建（C8+C3+C1+C2+C4）+ 上板复核 + `0x6100` 单读 + 守卫扩到 `0x61FF` | 2–3 天 |
| W2 | **C5** FDB 全表 dump（`+0x188 dump2`）+ 上板 | 3–4 天 |
| W3 | **C13 + C17 + C21**（ARL/PVC 低风险三件） | 3–4 天 |
| W4 | **C20 + C23 + C24**（DSCP/EEE/环路检测） | 4–5 天 |
| W5 | S-7 入库波（五补丁 squash + C5/C13/C17/C20/C21/C23/C24 增量） | 2 天 |
| W6 | S-1 立项：C6 FDB 删除 + C7 桥 VLAN | 5–6 天 |
| W7 | **C19** LAG/trunk（含 bonding.ko 补丁 + S-1 条目） | 5–7 天 |
| W8 | **C11** ACL（先 `0x6040` 单发判定 → 再 VTCR 路径） | 5–7 天 |
| W9 | **C18 + C22** snooping + 每队列整形 | 6–8 天 |
| W10 | **C12** `0x61xx` 判定（1 天）+ **C9/C10** 窗口 REA（若判定可入） | 3–8 天 |
| W11 | **C25** 802.1x（先 REA 确认 `net` 是否已写 PSC/VTC） | 3–5 天 |
| W12 | U2 variant 实验 + C16 PHY C45 + 收尾 | 3–4 天 |

---

## 11. 未决点（需用户裁决）

1. **P0-V 的守卫扩展**是否同意把 `0x6000–0x60FF` 扩到 `0x6000–0x61FF`（默认拒绝，保留模块参数开关）？这是**预防性**改动，收益是堵住 `port set` 的潜在挂死，代价是把 `0x6100–0x61FF` 一并判死（若将来发现该块存在，需再放开）。
2. **C19 LAG 是否值得动 bonding.ko**：官方 5.6.3 bonding.ko 用 `__symbol_get` 调 `switch_bond_*`，我们 6.18 的 bonding 没有；要复刻就属 S-1 级改动。若不做，PTC/PTGC 只能靠静态配置生效。
3. **C18 的取向**：硬件 snooping（ISC/PIC 硬件 join）与 bridge2 软件 MDB 是两套真源，建议**只开 query 泛洪 + CPU trap，不开硬件 join**；若用户要"完全硬件 snooping"，需接受与 bridge2 的行为分歧（超出官方奇偶）。
4. **C11 ACL 的通路**：走官方 `net` 的 `0x6040`（需解禁/证明安全）还是走 VTCR 文档路径 + 自有 provider（合规但不经过官方 CLI）？前者对齐官方，后者风险低。
5. **C12/C9/C10 三个"无手册覆盖"窗口**是否值得投入：每个先花 1 天单读判定，判定不存在即关闭。
6. **C6/C7 的 S-1 授权**（v1 遗留，不变）。

---

## 附录 A — 三份权威寄存器来源与哈希

| 编号 | 来源 | 版本/范围 | sha256 | 位置 |
|---|---|---|---|---|
| **A** | **MT7531 Reference Manual for Development Board**（BananaPi 版） | 1.0（2019-09-05），**830 页**，含 §1.1 顶层内存映射、§2 ARL/ACL、§3 Scheduler、§5 MAC、§6 MIB、§7 SGMII、§8 SYS、§9 TOP、§10 GPIO、§11 GPHY | `1bf2feba2cbb09ea88ef1559bee324a6ed77ef83f8bf66f5e2c7612c27604e33` | `E:\project\ipq_router\doc\MT7531_switch_Reference_Manual_for_Development_Board.pdf`（Windows 本地；服务器无副本；`sha256sum` 与 `certutil -hashfile … SHA256` 两法一致） |
| **B** | **MTK 原厂 mt753x 驱动**（hyphop/openwrt） | `mt753x_regs.h` 等 14 个文件 | `mt753x_regs.h` = `b85962611d9c24be4c755f903db9f1b94ce0fd99f64e4e7ac07d93fbc0c76ec8`；`mt753x.h` = `fab00746ea7788487bbe2f9ab541ccbb7a095b6264c0a5c1a6cc1dd68cc56c98`；`mt7530.c` = `a08b7c8b602484956e65cb1edab7c05ad691218d085cef782132afbe4d2d9942` | `E:\project\ipq_router\tmp\mt753x_src\`（Windows 本地） |
| **C** | **上游 DSA `mt7530`（Linux 6.18.60 树内）** | `mt7530.h` / `mt7530.c` | `mt7530.h` = `cebfd2d1b7f7a692143c982a29bb33e15988cefe547955e2aadedcd6d1790119`；`mt7530.c` = `0ed41416ff1aee65934c6cf04b9141fb528def119e81a4683509f3226dc6affa` | `/home/free/xg-040g-md/src/ponwrt/build_dir/target-aarch64_cortex-a53_musl/linux-airoha_an7581/linux-6.18.60/drivers/net/dsa/`（服务器） |

**来源 B 的完整性说明（复核后更新）**：

- `mt753x.c` 仍为 14 字节 ASCII `404: Not Found`（下载占位，不是源码），本文对 `mt753x.c` 不做任何断言；
- `mt753x.h` **本波复核时已存在**（`fab00746…`），`wp12ad` §2.1 关于「`mt753x.h` 缺失」的记录已过时一项；
- 对来源 B 的断言仍只限于 `mt753x_regs.h` 与可见 `.c` 文件中的常量/寄存器用法，不外推到结构体或编译产物。

### ⚠️ 数据手册警告（必读）

同目录 `MT7531_Datasheet.pdf`（**41 页**，sha256 `042054d7e2ebd25444a6f0f58072b54336d80a2ae2dd6e631a8a66443fe8248a`）**不含任何寄存器映射**：全文只有 1 处出现 "register"（GPIO 引脚功能的一句话），`0x` 形式的地址命中 **0**。它只能作**能力/封装/电气**声明（如「2-port SGMII@2.5G」），**不得**作为寄存器依据。本方案所有寄存器结论一律引用来源 A/B/C。

---

## 附录 B — 工作包索引与状态

| 包 | 名称 | 状态 | 人日 | 规模 |
|---|---|---|---|---|
| C8 | 单发寄存器探针 | **DONE**（QEMU 14/14，与 C3 同批） | 3 | S |
| C1 | 端口镜像 | **DONE**（QEMU 46/46） | 5 | M |
| C2 | 端口限速 | **DONE**（QEMU 10/10） | 5 | M |
| C3 | MIB/RMON 41 项 | **DONE**（QEMU 14/14，与 C8 同批） | 3 | S |
| C4 | 组播 MDB | **DONE**（QEMU 11/11） | 8 | L |
| U3 | Lever B | **DONE**（Boot #34） | 2 | S |
| P0-V | 五合一上板复核 + `0x61xx` 守卫 | 待做 | 2 | S |
| C5 | FDB 全表 dump | 待做（已降价） | 5 | M |
| C6 | FDB 删除（S-1） | 待做 | 3 | S |
| C7 | 桥 VLAN 卸载（S-1） | 待做 | 8 | L |
| C9 | `0x3000–0x309C` 窗口 | 待做（高风险） | 8 | L |
| C10 | `0x4030–0x4070` 窗口 | 待做（**疑不可行**，先 1 天判定） | 8 | L |
| C11 | ACL | 待做（已升级 M/L） | 7 | L |
| C12 | `0x6100–0x615C` | 待做（可行性待判） | 8 | L |
| C13 | `0x2020–0x2030` | 待做（已降价） | 2 | S |
| C14 | `0x6004` | **CLOSED**（块不存在） | 0 | — |
| C15 | EEE | **并入 C23** | — | — |
| C16 | PHY C45 | 待做（可选） | 4 | M |
| C17 | 风暴抑制 | 待做 | 3 | S |
| C18 | IGMP/MLD snooping | 待做 | 5 | M |
| C19 | LAG/trunk | 待做（S-1 bonding.ko） | 9 | L |
| C20 | DSCP 映射 | 待做 | 3 | S |
| C21 | Leaky VLAN | 待做 | 2 | S |
| C22 | 每队列 max-min 整形 | 待做 | 8 | L |
| C23 | EEE（PMEEECR） | 待做 | 2 | S |
| C24 | 环路检测 | 待做 | 4 | M |
| C25 | 802.1x | 待做 | 5 | M |
| U2 | variant 位图实验 | 待做（可选） | 2 | S |

---

（完）
