# WP12ar — Class B 八包（C17/C18/C20/C21/C22/C23/C24/C25）用户态可达性**第二遍**

- 角色：子代理 R7（只读研究波；零构建、零上板、零 git、未修改任何既有文件）
- 日期：2026-12-03
- 前作：`switch/wp12an_classb_userspace_reachability.md`（下称 **an**）
- **约束更新（本轮生效）**：官方 RouterOS ELF **不得修改**——不改磁盘、不改运行期内存/`.rodata`。
  允许机制仅限：S-8（改官方 `.mem` **数据**文件）、S-9（新平台后端模块，经官方机制注册）、内核侧。
  因此本轮把"需要改 net 行为才能成立"的路径一律写成 **INFEASIBLE under the no-ELF-change rule**。
- 二进制：`work/rootfs/nova/bin/net`（sha256 `fc7ab1e5a2ac23ad363a9239bd15ca71440932f12adda264653d894be9029c95`）、
  `bridge2`、`dot1x`、`ptp`、`synce`、`parser`；`work/rootfs/lib/*.so`（16 个）；
  `work/rootfs/lib/modules/5.6.3/**`（厂商 5.6.3 内核模块）
- `.mem`：`work/rootfs/nova/lib/console/1073741824.mem` sha256 `77810ccc…f7e2`，5,967 条记录
- 方法：对 **317 个 rootfs ELF** 全量 `objdump -d` 后做 MOVW/MOVT + 字面量池的**指令级普查**；
  对 `.mem` 做 **原始字节串扫描 + 参数描述符名索引**（an 只扫了记录路径名，这是本轮主要增量之一）

---

## §0 裁定表（设计代理唯一必读）

| 包 | 裁定 | 入口点（今天的真实名称） | 闸门 | 若要可达需要什么 |
|---|---|---|---|---|
| **C17** 风暴抑制 | **(b)** 命令存在，被 net 能力位闸拒绝 | `/interface/ethernet/switch/port set storm-rate=`（S1 已挂载，handler 0x37） | `FUN_0006c994:67` 能力位 **8** ∉ `{2,6,0xe}` → `failedMsg("storm rate not supported")`；第二道 `FUN_00061da4` 位 **4** 总闸 | 不改 ELF 则**不可达**。能力位是 net 内静态 `.rodata`，`.mem` 与内核都改不了。仅 S-9 自建 provider 可绕开（但那就不是 RouterOS 命令） |
| **C18** IGMP/MLD 硬件 snooping | **(a) 软件 snooping 可达 / (d) 硬件引擎死** | `/interface/bridge set igmp-snooping=`（**bridge2 软件实现**，板级 PASS） | 硬件侧：net 对 `ISC 0x18`/`IMC 0x1C`/`MISR 0xD0/0xD4`/`PIC 0x2008` **零写点**；`MediatekSwitchOps +0x198` = NULL | 硬件 snooping 无任何 net 写点；S-9 provider 可做（`mdb_set +0xd8` 是既有 C4 且**今天可达**） |
| **C20** DSCP 映射 | **(c)** handler 已注册、菜单在 S1 树内但父记录未挂载；**S-8 可解** | `/interface/ethernet/switch/qos/map`（handler 0x73）已躺在 **S1 的 kids 向量内**（`0x4003eca4` 的 kids 有 10 项） | 父 `qos` 记录 `flags=0x0000c220`、**mark=0**（无 handler 绑定）。**容器位 0x8000 实际是置位的**（an/wp12t 在该点上把"容器位=1"与"mark=0"混在一起表述） | **S-8 可做**：给 `qos` 记录补 `mark=0xffff3314` 即可挂载；数据面仍需 S-9（无 PIM 写点） |
| **C21** Leaky VLAN | **(c)→(d)** | `/interface/ethernet/switch/port-leakage`（handler 0x4f）**仅在 S2/S3** | S2/S3 记录不在 S1 向量；且 net 对 `PVC 0x2010` 的 LKYV 位零写点 | S-8 可挂进 S1（Lever B 同类），但 net 无写点 → 实质 (d) |
| **C22** 每队列整形 | **(b)+(d)** 端口级可达、每队列死 | `/interface/ethernet/switch/port set ingress-rate=/egress-rate=`（端口级 ERLCR，C2 已交付） | 能力位 **6** ∈ `{2,6,0xe}` 放行端口级；位 **7** ∉ 集合拒绝队列级（`0x6c994:56`）；MMSCR `0x1000-0x10FF` 在 net 全量写点中**零命中** | 每队列在官方 net 下无写点，且位 7 闸在 net `.rodata` 内 → **不可达** |
| **C23** EEE / LPI | **(d)** 真正死 | 无 | 全 `.mem` 5,967 记录 + **2,133 个参数描述符名**：**无 `eee`/`lpi`/`energy`/`802.3az`**；net 无 EEE 写点；`ethtool_ops` 无 `get_eee/set_eee` | 需新增属性名 + 新增 provider + 内核 EEE 槽，三项全缺 |
| **C24** Loop Protect | **(a) 软件功能可达 / (d) 交换机 LPDET 引擎死** | `/interface/ethernet/set loop-protect=`（**raw L2 socket，EtherType 0x0390**，板级 PASS） | LPDET `0x30C0-0x30D0` 在 net 全量写点中零命中；**无硬件 offload 开关**（§6） | 硬件 LPDET 无任何用户路径；软件 Loop Protect **今天就能用** |
| **C25** 802.1x | **(a) 业务功能可达 / (d) PSC/VTC 硬件锁死** | `/interface/dot1x`（板级 PASS）+ `dot1x.ko` miscdev | `dot1x` 二进制唯一 switch ioctl 是 `0x89FA`（读端口描述符），**无 0x89F8/0x89F9/0x89FE**；无 PSC/SA_LOCK/VTC.GUEST_MEM 写点；**无硬件 offload 开关**（§7） | 硬件锁无用户路径；软件 VLAN 切换方案**今天就能用** |

**计数：a=2（C24 软件、C25 软件）/ b=3（C17、C22 端口级、C18 软件侧）/ c=1（C20，可被 S-8 降级为"菜单可见"）/ d=4（C21、C23、C24 硬件、C25 硬件）**

> **与 an 的最大差异**：an 把 C20/C21/C22 一律判为"菜单未挂载 → 不可达"。本轮发现
> **C20 的 handler 子树（0x72–0x7e）实际上已经躺在 S1 的子向量里**（`0x4003eca4` 的 kids），
> 缺的只是父记录 `qos` 的 `mark`。这是纯 `.mem` 数据，**S-8 可以补**。见 §2。

---

## §1 方法与本轮相对 an 的增量

### 1.1 三条新扫描（an 都没有做）

1. **全 rootfs ELF 的 ioctl 普查**：317 个 ELF 全量反汇编，按
   `movw rX, #35320..35327`（= `0x89F8..0x89FF`）与 `#35312..35315`（= `0x89F0..0x89F3`）
   逐条抓取，再对每个站点做**上下文指令级解码**（谁传 sub、谁传 arg、返回值去哪）。
2. **`.mem` 原始字节扫描**（不是记录路径扫描）：对 2,162,712 字节全文找
   `storm/broadcast/multicast/dscp/leakage/eee/lpi/loop-protect/dot1x/guest-vlan/snoop/
   igmp/mld/per-queue/shaper/priority-flow/tx-manager/pfc/isolation/mirror` 等 30 个关键词，
   再回溯上下文判定它属于哪条记录的哪个字段。
3. **参数描述符名全索引**：把 5,967 条记录里每条的 `+0x18` 参数向量逐项解引用到
   `{name_ptr, desc_ptr}` 描述符，抽出 **2,133 个不同的参数名**，建 `名 -> 记录` 反查表。
   **an 与 wp12w 都只按记录路径找，因此漏掉了"属性挂在别的记录上"这种情况**（§4）。

### 1.2 相对 an 的两处事实更正

| 项 | an 的说法 | 本轮实测 | 影响 |
|---|---|---|---|
| `qos` 记录的容器位 | wp12t §4.2 表：`qos` flags `0000c220` → 容器位 **1**，但 `mark=0` → 无 handler → 不可用 | **一致**：`0x4003eca4 flags=0x0000c220`，`0x8000` 位**是置位的**，`mark=0` | an §5.1 说"整页未挂载"是**对的**，但原因**不是**容器位，而是 **mark=0**。这决定修复手段只能是 S-8 补 mark（1 个 u32），不是补 flags |
| C20 的 handler 子树位置 | an §5.1：`qos/map` 在"未挂载的 `qos` 扩展页下" | **正确但含义被低估**：`qos` 的 kids 向量（`0x400a3bbc`，10 项）**已在 S1 树内可达**，且 6 个有 `mark=0xffff7x14` 的真 handler | `qos` 一旦挂载，其 6 个 Music 子菜单**立即全部可见**——这是 S-8 的着力点 |

---

## §2 C20 — DSCP 映射（**本轮唯一被降级的包**）

### 2.1 事实链（逐条指令级）

```
S1 记录 0x400227b0 (/interface/ethernet/switch)  kids 向量 0x4003a158，76 字节 = 19 项
  └─ 第 12 项 = 0x4003eca4  name="qos"  flags=0x0000c220  mark=0x00000000
       kids 向量 0x400a3bbc，40 字节 = 10 项：
         0x40019a60 export
         0x400234f0 map                   flags=0x2100c288 mark=0xffff7314  handler 0x73
         0x4012af1c monitor               flags=0x00000a48 mark=0          (无 handler)
         0x400231a0 port                  flags=0xa0008288 mark=0xffff3714  handler 0x37
         0x40023694 priority-flow-control flags=0x2100c288 mark=0xffff7e14  handler 0x7e
         0x40023464 profile               flags=0x2100c288 mark=0xffff7214  handler 0x72
         0x40019a8c recursive-print
         0x4012af68 reset-counters        flags=0x00000200 mark=0x40203ae4  (命令)
         0x40023838 settings              flags=0x00408200 mark=0x400419e0  (无 handler)
         0x40023720 tx-manager            flags=0x2100c288 mark=0xffff7814  handler 0x78
```

- 6 个带 `0xffff7x14` 的子项对应 handler **0x72/0x73/0x74/0x75/0x78/0x79/0x7e**，
  这些 handler 在 net main 的 **`0x25c90..0x25efc` 无条件注册**（本轮逐条复核：
  `mov r1,#0x7a/0x72/0x73/0x74/0x75/0x78/0x79/0x7e`，每条后接 `bl 1c274`；无门控）。
- 它们的**对象**在 `FUN_001769bc`（QoS AHolder 构造）里建好，vtable 为
  `0x1c2d7c+0xd30 / +0xe00+4 / +0xf50 / +0x18c / +0x890+0xc / +0x420+4`（本轮从
  `0x176c04..0x176c50` 字面量池读出），**构造无分支**。

### 2.2 闸门精确定位

`qos` 记录是**父容器**，它自己 `mark=0`。an/wp12t 的挂载判据是
`(flags & 0x8000) && ((mark>>16)==0xffff)`；`qos` 的 `0x8000` 位**已置位**，
**只有 `mark==0` 这一条不满足**。

⇒ **S-8 只需把 `0x4003eca4+0x70` 从 `0x00000000` 改成任一已注册 handler id 的标记
（如 `0xffff3314`，与 `/interface/ethernet/switch` 同款），`qos` 页及其 10 个子项即可挂载。**
这是一个 **4 字节纯数据**编辑，符合 S-8 授权，且与 Lever B（wp12w）已在 QEMU 证明的
"补 S1 向量 + 改 flags/mark"同类。

### 2.3 挂载之后能不能真的干活？—— 这是 C20 的真实边界

挂载只让**菜单可见**。命令真正下发后走的是 Music handler 对象，其数据面路径为：

```
handler 0x73 (qos/map) 对象 = QoS AHolder 0x400234f0
  → 服务端校验 → 存 /nova/store/net/music/qos-dscp-map（FUN_00084c80 已建该 store）
  → apply 时经 FUN_000603d4 / FUN_00060384 直写 0x89F9
```

本轮对 net 的 `0x89F9` 全量写点做了**寄存器立即数归并**（64 个不同寄存器，见 §9.2），
其中**没有** PIM 类寄存器（`0x50/0x54/0x58` 是 S16/S17 家族 VLAN 寄存器，variant 0x27 不走，
an §5.2 已证）。因此：

- **菜单可见性**：S-8 可达（本轮新增结论，an 判错）。
- **真正下发到 GSW 的 DSCP 表**：`MediatekSwitchOps` 没有 PIM 方法，`+0x198` = NULL，
  官方 net 也没有 PIM 写点 ⇒ 即便菜单挂出来，语义仍是"存进 RouterOS 配置但不进芯片"。
- 要进芯片只能 S-9 provider 自建 ioctl（`+0x198` sub 0 / B 系列），那不是 RouterOS 命令。

> **裁定修正**：C20 从 an 的 "UNREACHABLE"（暗含"连菜单都没有"）改为
> **(c) handler 存在但无消息可达 + S-8 可解挂载**。数据面仍是 (d)。

### 2.4 与 C22 的关系

`qos/port`（`0x400231a0`，handler **0x37**，与 `/interface/ethernet/switch/port` 同一个
validator `FUN_0006c994`）的参数向量实测含 **`egress-rate-queue0..7`、`pfc`、`tx-manager`、
`trust-l2`、`trust-l3`、`cut-through`、`map`、`profile`**（`0x400a3cbc`，64 项）。
即：**每队列速率属性的描述符本身是存在的**，只是被 `0x6c994:56` 的位 7 拒绝
（`"rate limiting not supported on queues"`）。这解释了 C22 的"端口级通、队列级拒"。

---

## §3 C21 — Leaky VLAN / 端口隔离泄漏

### 3.1 记录位置

```
/interface/ethernet/switch/port-leakage  仅 S2 0x40024a98 / S3 0x40024b20
   flags=0x20008200  mark=0xffff4f14  handler 0x4f（已注册）
```
**不在 S1 向量内**（S1 的 19 项已逐条列出，无 port-leakage）。

### 3.2 数据面

- net 的 `0x89F9` 全量写点（§9.2）**不含 `0x2010`（PVC）**。
- `.mem` 里的 `isolation-leakage-profile-override` / `isolation-leakage-profile` 两个名字
  （`0x400a9fa4` / `0x4000df14`）**只挂在 Music `port` 记录（`0x400419ac`/`0x40042200`）的参数表**
  与 **`/interface/ethernet/switch/acl`** 上，**不在任何 S1 可达的 switch 端口属性里**。
- 板级口径：`/interface/ethernet/switch/port-leakage` = **DIFF-V**（`results.jsonl`）。

### 3.3 裁定

**(c)→(d)**：即使 S-8 把它挂进 S1（Lever B 同类操作），net 也没有写 PVC LKYV 位的代码，
且 `0x400a9fa4` 那串只在 Music port 的 schema 里被引用。**实质是 (d)：无用户态代码写这条硬件路径。**

---

## §4 `.mem` 全记录扫描结果（任务 4 的答案）

### 4.1 原始字节扫描（30 关键词 × 2,162,712 B）

| 关键词 | 命中 | 归属（记录/菜单） |
|---|---|---|
| `storm` | **1** | 仅 `0x40129c14 "storm-rate"`，挂在 `/interface/ethernet/switch/port/set`（S1 可达），**无第二处** |
| `broadcast` | 8 | `broadcast-addresses`（ntp）、`broadcast-flood`（**/interface/bridge/port**）、`limit-broadcasts`（switch port/set）、`rx-broadcast`/`tx-broadcast`（ethernet monitor 计数器） |
| `unknown-unicast` | 3 | `limit-unknown-unicasts`（switch port/set）、`unknown-unicast-flood`（**/interface/bridge/port**）、`unknown-unicast`（switch port 计数器） |
| `unknown-multicast` | 2 | `limit-unknown-multicasts`（switch port/set）、`unknown-multicast-flood`（**/interface/bridge/port**） |
| `unknown-dst` | **0** | — |
| `dscp` | 27 | switch port/set（`dscp-based-qos-dscp-to-dscp-mapping` 等 5 个）、acl、policer-qos-map、qos/map/ip、eoip、traffic-generator |
| `vlan-translat` | 4 | `egress-vlan-translation` / `ingress-vlan-translation`（均 S2/S3） |
| `leaky` | **0** | — |
| `leakage` | 3 | `isolation-leakage-profile-override`（Music port schema + acl）、`isolation-leakage-profile`（描述串）、`port-leakage`（S2/S3） |
| `eee` | **1**（假阳性） | `0x401dd922 "eeec"`，在 `/root/system/telnet/address/ipv6-address` 记录体内，是无关二进制片段 |
| `lpi` | **0** | — |
| `loop-protect` | 4 | `/interface/ethernet/{set,print,reset}` 与 `/interface/eoip/{set,...}` 的**同一组属性**（`loop-protect`、`-send-interval`、`-disable-time`、`-status`） |
| `dot1x` | **1** | 仅 `0x400a064c "dot1x"`（`/root/import` 的参数名），**不是菜单名** |
| `guest-vlan` | **1** | `guest-vlan-id` @ `0x401290d0`，**只在 `/interface/dot1x/server/{add,set,get,print,reset}`** |
| `snoop` | 5 | `dhcp-snooping*`（bridge，4 个）+ `igmp-snooping`（bridge） |
| `igmp` | 7 | `igmp-snooping`/`igmp-version`（bridge）、`/routing/igmp-proxy` 全树 |
| `mld` | 3 | `mld-version` 等（bridge） |
| `per-queue` | **1** | `0x40011d9c "per-queue-scheduling"`，**只挂在 Music port schema（0x400419ac/0x40042200）** |
| `shaper` | **1** | `0x40048338`，仅 S2/S3 的 `shaper` 记录 |
| `mmsscr` | **0** | — |
| `priority-flow` | **1** | `0x400111e8`，仅 `qos/priority-flow-control`（S1 树内但父 qos 未挂载） |
| `tx-manager` | 2 | `0x400411e4`（S1 树内 qos/tx-manager）+ 描述串 |
| `pfc` | 29 | 绝大多数是 `pfc` 参数名，挂在 `qos/port`（`0x400a3ef8`）与 acl/policer |
| `isolation` | 6 | `port-isolation`（S1 可达！）+ acl 的 `isolation-filter-bypass`/`mac-isolation-profile` |
| `mirror` | 39 | switch port/set、switch root set、rule、host、qos/settings，多数 S1 可达或 S2/S3 |

### 4.2 参数描述符名索引（2,133 个不同的名字）—— 关键增量

an 的 `.mem` 普查按**记录路径**搜，本轮按**参数描述符名**搜。结果是：
**C17/C20/C21/C22 的属性名绝大多数确实只挂在 Music（S2/S3）schema 上**，但有三处例外：

| 名字 | 挂在 | 是否 S1 可达 |
|---|---|---|
| `limit-broadcasts` / `limit-unknown-multicasts` / `limit-unknown-unicasts` / `storm-rate` | `/interface/ethernet/switch/port/set`（`0x4003e2cc`，S1） | **是**（但被能力位闸） |
| `per-queue-scheduling` / `priority-to-queue` / `pcp-based-qos-*` / `dscp-based-qos-*` | Music `port`（`0x400419ac`，S2/S3）；S1 的 `switch/port/set` 不含 | 否 |
| `egress-rate-queue0..7` | **`qos/port`（`0x400231a0`，S1 树内）+ Music port** | **结构上可达，但被位 7 闸** |

### 4.3 结论（任务 4）

**没有任何 .mem 记录在 `/interface/ethernet/switch` 之外携带 C17/C20/C21/C22/C23 的属性。**
`/interface/bridge/port` 的 `broadcast-flood`/`unknown-unicast-flood`/`unknown-multicast-flood`
是 **bridge2 软件泛洪开关**，与交换机 MFC 泛洪位无关（bridge2 用 netlink 消息，不是 0x89F9）。

---

## §5 全二进制 switch ioctl 普查（任务 1 的答案）

### 5.1 `0x89F8` / `0x89F9` / `0x89FA` / `0x89FB` / `0x89FC` / `0x89FE` 全站点表

对 317 个 rootfs ELF 做 MOVW 立即数普查，**只有 5 个用户态二进制**含这些常量：

| 二进制 | `0x89F8` | `0x89F9` | `0x89FA` | `0x89FB` | `0x89FC` | `0x89FE` |
|---|---|---|---|---|---|---|
| **net** | 1 | 3 | 4 | 1（`0x6dd70`，dump 读） | 1（`0x6dd2c`，清零） | 4 |
| **bridge2** | 0 | 0 | 2（`0x263a0`/`0x26448`） | 0 | 0 | **11**（10 调用 + 1 比较） |
| **dot1x** | 0 | 0 | 1（`0x1e71c`） | 0 | 0 | 0 |
| **ptp** | 0 | 0 | 1（`0x23234`） | 0 | 0 | 0 |
| **synce** | 0 | 0 | 1（`0x19478`） | 0 | 0 | 0 |
| parser / .so / 其余 | 0 | 0 | 0 | 0 | 0 | 0 |

> **更正 an §11.2 的一处**：an 把 `0x89fb` 与 `0x89fc` 混列在"`0x89F9` 写点清单"里。
> 本轮全量扫描：net 的 `0x89FB` 站点 1 处、`0x89FC` 站点 1 处，都是**独立 cmd**
> （`FUN_0006dd08` 的 dump 清零），**不属于 `0x89F9` 寄存器批写**。这不影响任何裁定。

### 5.2 每个站点的功能归属（指令级）

**net（4 × 0x89FE）**：
| 地址 | sub | 功能 |
|---|---|---|
| `0x6649c` | **10** | port isolation bitmap（`FUN_00066430`，16 字节 bitmap） |
| `0x677bc` | **1** | STP 状态（`FUN_00067714`，`0x83` = state=3） |
| `0x6ad28` | **11** | FDB lookup（`FUN_0006a430` 的 `0x89fe`） |
| `0x6fe3c` | **1** | STP 状态（`FUN_0006fd8c`） |

**bridge2（11 × 0x89FE MOVW 站点 = 10 个真实调用 + 1 个比较）**——an 只列了 8 个，本轮补全：

| 地址 | sub | 功能（由包装 `FUN_0002856c`/`0x4a870` 的 `r3/r2` 实参定值） |
|---|---|---|
| `0x28628` | **1** | `FUN_00028608`：`r3 = r3 \| r2<<2`，sub=1（STP） |
| `0x2867c` | **6** | `FUN_00028640`：port_set_vlan_opts（arg = `b[16]<<2 \| b[18]<<3 \| u32[4]`） |
| `0x286dc` | **8** | `FUN_00028694`→`FUN_0002856c(...,8)`：set_opts（bit0..bit6 打包） |
| `0x28748` | **计算值 `5 - *(u8*)(obj+12)`** | `FUN_000286f4`：值域 **0..5**；**sub=0 时进 `type->ioctl`**（wp12al 结论仍成立） |
| `0x28774` | **3** | `FUN_00028758`：port flush（`arg \| arg3<<12`） |
| `0x287a8` | **2** | `FUN_0002878c`：bridge-id（写一个 u32 到栈上，`r3 = sp+4`） |
| `0x28834` | **9** | `FUN_00028814` 系：aging（`r2 = obj+0x44`） |
| `0x28874` | **7** | `FUN_00028854` 系：bond VLAN flush 范围（`arg = r1 \| table<<24`） |
| `0x29100` | **2** | `FUN_00029078`：bridge-id（6 字节打包：`b68<<2 \| b32<<3 \| b84<<4 \| ...`） |
| `0x2c200` | **10** | `FUN_0002c1b4`：port isolation bitmap（16 字节） |
| `0x4a88c` | — | `FUN_0004a870` 内的**比较**（`cmp r4,#0x89fe`，用于出错打印），不是调用点 |

> **关键**：`0x28748` 的 sub 是 `5 - byte@obj+12`。若该字节为 5 则 **sub=0 → `type->ioctl`**。
> 本轮复核：`0x286f4` 的 vtable `0x54780` 槽 0 由 ctor `0x2c948`（literal `0x2c9e4`）装载，
> 且 `0x2c13c`（`0x2c18c: blx r3`）是调度器——**该函数是活代码，不是死代码**。
> 这与 wp12al §3.5 一致。

### 5.3 这批站点**没有一个是** C17–C25 的驱动

逐个比对：sub ∈ {1,2,3,4,5,6,7,8,9,10,11} 分别对应 STP / bridge-id / flush / VLAN add/del /
vlan_opts / bond-flush / set_opts / aging / isolation-bitmap / FDB。**没有 sub 对应
storm / dscp / leaky / eee / lpdet / dot1x-PSC。**

⇒ **任务 1 的答案：所有 .so 与 bridge2/dot1x/ptp/synce 的 switch ioctl 站点已全部归因，
无一驱动八个 Class B 特性。**

---

## §6 C24 — Loop Protect 精确行为（任务 6 之一）

### 6.1 它到底做什么

`/interface/ethernet/set` 的 46 个参数含 `loop-protect` / `loop-protect-send-interval` /
`loop-protect-disable-time`（名字串 `0x4000d8e8` / `0x4000df72`）。实现在 `FUN_00036b04`：

```c
local_58 = 0xffffffff; local_54 = 0xffff;
local_52 = *(u32*)(param_2 + 0x2e);   /* 目的/源 MAC */
local_4c = 0x390;                      /* EtherType 0x0390 = MikroTik Loop Protect */
sVar2 = send(*param_1, &local_60, 0x48, 0);   /* raw L2 socket */
```

接收侧 `FUN_0003c0ac` 打印 `"%s: received loop protect packet originated from %s (%s)"`。

**结论：纯软件 L2 协议（EtherType 0x0390），CPU 收发帧，一个 GSW 寄存器都不写。**
本板 `loop-protect` 板级 **PASS**——它是"今天就能用"的软件功能。

### 6.2 有没有"硬件 offload"开关让它改用交换机寄存器？

**没有。** 本轮对 `.mem` 全量扫描：`loop-protect` 只有 4 处，全部是
`/interface/ethernet` 与 `/interface/eoip` 的同一组三个参数 + 一个 `loop-protect-status`
读数；**参数描述符里没有任何 `hw`/`offload`/`hw-offload` 变体**。
`net` 对 LPDET（`0x30C0/0x30C8/0x30CC/0x30D0`）**零写点**。
⇒ **C24 硬件引擎 (d) 真死；软件功能 (a) 今天可用。**

---

## §7 C25 — 802.1x 精确行为（任务 6 之二）

### 7.1 它到底做什么

`dot1x`（207,140 B）的 switch ioctl 普查：**唯一站点 `0x1e71c movw r2,#35322 = 0x89FA`**
（读端口描述符），**无 0x89F8/0x89F9/0x89FE**。

数据面在 `dot1x.ko`（miscdev `/dev/dot1x`），用户态经 `DOT1X_IOC_SET_PAC` 等 ioctl 配置；
VLAN 落地靠 **把端口加入/移出 bridge VLAN**（strings：`add to vlan`、`err adding port to vlan`、
`(guest vlan) / (reject vlan) / (server fail vlan)`、`guest vlan not supported with mac-auth`），
再由 bridge2 的 VLAN 成员变更去改交换机。

### 7.2 有没有硬件 offload 开关？

**没有。** `dot1x/server/set` 的 17 个参数（实测）为：
`accounting, auth-timeout, auth-types, comment, disabled, guest-vlan-id, interface,
interim-update, mac-auth-mode, radius-mac-format, reauth-period, reauth-timeout,
reject-vlan-id, retrans-timeout, server-fail-vlan-id`——**全部是协议/VLAN 语义，
没有任何 `hw`/`offload`/`port-lock` 参数**。`.mem` 里 `dot1x` 只出现 1 次（`/root/import` 的参数名），
`guest-vlan` 只出现 1 次（`guest-vlan-id`，dot1x/server）。

⇒ **C25 硬件锁 (d) 真死；软件 VLAN 方案 (a) 今天可用（板级 PASS）。**

---

## §8 其余各包证据补充

### 8.1 C17 — 能力位闸的完整链（复核 an，无误）

```
FUN_0006c994:67   iVar1 = FUN_00061190(param_4, 8);
                  if (iVar1==0 && *(int*)(param_3+0xa8) != *(int*)(param_4+0xa8))
                      failedMsg("storm rate not supported")   /* 0x1a872c */
FUN_00061190(port,bit) → ldr r0,[r0,#0x104] → FUN_000481e0(sw+0x28, bit)
FUN_000919c4 (MediatekSwitchOps 工厂) → FUN_00091844(out, 0x1aef10, 3)
0x1aef10 = {0x00000002, 0x00000006, 0x0000000e}   /* 本轮 .rodata 原始 dword 复核 */
```

第二道闸 `FUN_00061da4:111`：`FUN_000481e0(param_3+0x28, 4)` 为 0 则跳过全部 20 个寄存器写。
位 4 ∉ `{2,6,0xe}` ⇒ 永不执行。

**C17 的 `limit-broadcasts` / `limit-unknown-*` 三个 bool**：本轮在 `0x6c994` 的位集合
（`{0,1,2,6,7,8,0xf,3,0x13}`）里**仍然对不上**；但 `FUN_00061da4` 的 MFC 泛洪位块在
`0x61da4.c:274` 处写 `0x2030`，仍被 bit-4 闸挡住。⇒ **an 的 N-1 仍未闭环，但不影响 C17 主裁定**。

### 8.2 C18 — bridge2 的 IGMP 路径与硬件 snooping 的区别

bridge2 strings：`IGMP snooping (IPv4 link-local multicast)`、`SwitchRules: addIgmp rule`、
`[ERR] install mdb:`、`/nova/store/bridge-mdb`。`FUN_0003b784`（`SwitchRules: addIgmp`）
构造的是 **nv::message**（netlink），不是 `0x89F9`。板级 `/interface/bridge/mdb` PASS。

⇒ **软件 snooping 可达（a），硬件 snooping 引擎 (d)**。an 判"UNREACHABLE 就硬件而言"正确。

### 8.3 C22 — `qos/port` 的每队列属性（新证据）

`qos/port` 记录 `0x400231a0`（handler 0x37）参数向量 `0x400a3cbc`（64 项）含：
`cut-through, egress-rate-queue0..7, map, pfc, profile, trust-l2, trust-l3, tx-manager`。
`FUN_0006c994:56` 的位 7 闸（`"rate limiting not supported on queues"`）拒绝 `egress-rate-queueN`
——且位 7 ∉ `{2,6,0xe}`。

⇒ **C22 每队列 (b)：命令语义存在、属性名存在、被位 7 拒**。端口级（位 6）放行，C2 已交付。

### 8.4 C23 — EEE 的死法（复核 an，无误）

`.mem` 全量：`eee` 命中 1 次（假阳性 `eeec`），`lpi` 0 次，`energy` 0 次，`802.3az` 0 次。
2,133 个参数描述符名里**没有任何 EEE 相关项**。net 无 EEE 写点。
⇒ **(d) 真死，且无 S-8 着力点。**

---

## §9 第一遍漏掉的路径（任务 5 的答案）

### 9.1 明确列表

| # | 第一遍（an）的结论 | 本轮发现 | 影响 |
|---|---|---|---|
| **1** | C20 "菜单未挂载 → 不可达" | **`qos` 的 10 个子记录已在 S1 的 kids 向量内**（`0x400a3bbc`），6 个带真 handler（0x72/73/74/75/78/79/7e）。缺的只是父记录 `mark`（1 个 u32）。**S-8 可补** | C20 从 (d) 升级为 **(c)**，且菜单可见性可解 |
| **2** | an §11.2 "net 的 `0x89FB` 有写点"（把 `0x89fb` 混入 `0x89F9` 清单） | 本轮全量：net 的 `0x89FB` 站点 1 处（`0x6dd70`），`0x89FC` 1 处（`0x6dd2c`）；二者都是**独立 cmd**，不是 `0x89F9` 批写 | 无裁定影响，证据修正 |
| **3** | an §11.2 bridge2 0x89FE 站点列了 8 个 | 本轮补全为 **11 个 MOVW 站点 = 10 个真实调用 + 1 个比较**（+`0x28628`/`0x2867c`/`0x28748`/`0x287a8`/`0x28834`/`0x28874`/`0x29100`/`0x2c200`；`0x4a88c` 是比较不是调用） | 与 wp12al 一致；无裁定影响 |
| **4** | an 只按记录路径搜 `.mem` | 本轮建了 **2,133 个参数描述符名**的反查表，确认 `guest-vlan-id` 只在 `/interface/dot1x/server/*`（5 条记录）、`per-queue-scheduling` 只在 Music port、`egress-rate-queue0..7` 在 `qos/port`（S1 树内） | C22/C25 语义更清楚 |
| **5** | an/wp12t 说 `qos` "容器位=1" 所以"整页未挂载" | 容器位确实是 1；**真正的唯一障碍是 `mark=0`**。区分这两点决定了 S-8 的修复动作是"改 1 个 u32"而不是"补 flags" | S-8 方案更精确 |
| **6** | an §5.1 把 `qos/map` 的 handler 0x73 描述为"在未挂载页下" | **handler 0x73 的注册是无条件的**（`0x25cb0 mov r1,#115` + `bl 1c274`），对象构造也无分支；**唯一障碍是父记录 mark** | 与 #1 同源 |
| **7** | an §11.2 说 net 的 `0x89F9` 写点含 `0x2020-0x2030`（在 `0x61da4` 内，被 bit-4 闸死） | **复核一致**；本轮额外确认 `0x2030` 的写点确实是 `FUN_00061da4:274`，且 bit-4 闸在 `:111` | 无变化 |

### 9.2 net 的 `0x89F9` 写寄存器全量清单（本轮独立复核，64 个）

```
0x0404,0x0408,0x040c,0x0414,0x0501,0x0604,0x0608,0x060c,0x0614,0x13c2,
0x2020,0x2024,0x2028,0x202c,0x2030,
0x3004,0x3010,0x3020,0x3024,0x3030,0x3034,0x3044,0x3048,0x3060,0x3064,
0x3088,0x308c,0x3090,0x3094,0x3098,0x309c,
0x4030,0x4034,0x4038,0x403c,0x4050,0x4054,0x4058,0x4060,0x4064,0x4068,0x406c,0x4070,0x4074,
0x6004,0x6020,0x6024,0x6028,0x602c,0x6040,0x6044,0x6048,0x604c,0x6050,0x6060,0x6064,0x6068,
0x6104,0x6110,0x6140,0x6150,0x6154,0x6158,0x615c
```

**没有**：`0x18/0x1C/0xD0/0xD4/0x2008`（C18）、`0x2010`（C21）、`0x1000-0x10FF`（C22 MMSCR）、
`0x30B0-0x30D0`（C24 LPDET）、`0x14`（C25 VTC）。

> 方法注记：本轮按 `movw r1, #imm` 立即数归并（64 个）；an 按 `FUN_000603d4` 字面量上下文列举
> （含 `0x40/0x44/0x50/0x54/0x58/0x80-0x8c/0x400-0x414/0x500-0x501/0x600-0x614`）。
> 两者是同一集合的不同切法，**结论一致**：八个 Class B 寄存器块全部不在其中。

---

## §10 真正死掉的（"genuinely dead"）

按"在任何允许机制（S-8 / S-9 / 内核）下都无法让官方用户态命令生效"定义：

| 项 | 死因 | 是否值得做 |
|---|---|---|
| **C23 EEE/LPI** | 无属性名、无 net 写点、无 ethtool 槽、无 `.mem` 着力点 | **不做**（an §12.4 结论仍成立） |
| **C24 硬件 LPDET** | net 对 `0x30C0-0x30D0` 零写点；无 offload 开关 | 不做（软件 Loop Protect 已可用） |
| **C25 硬件 PSC/VTC 锁** | dot1x 不碰 PSC/VTC；无 offload 开关 | 不做（软件 VLAN 方案已可用） |
| **C21 Leaky VLAN（硬件 LKYV）** | net 对 `0x2010` 零写点；名字只在 Music schema | 不做（S-8 挂载也无写点） |
| **C22 每队列 MMSCR** | 位 7 闸在 net `.rodata`；MMSCR 零写点 | 不做（端口级 C2 已交付） |
| **C18 硬件 snooping 引擎** | net 对 ISC/IMC/MISR/PIC 零写点 | 不做（软件 snooping + C4 mdb_set 已够） |

**唯一"实现即有用户"的仍是 C19 LAG**（an §4 结论不变，本轮无新证据推翻）。

---

## §11 对 S-8 的具体建议（新增，因 C20 降级而来）

C20 的 `qos` 父记录 `mark=0` 是本轮唯一发现的、**用纯 `.mem` 数据就能改变可达性**的点。
建议按 S-8 流程做一次**可回滚的 4 字节实验**：

1. 目标：`0x4003eca4 + 0x70`（文件偏移 `0x3ed14`）由 `0x00000000` 改为 `0xffff3314`
   （借用 `/interface/ethernet/switch` 的 handler 0x33；或任一已注册 id）。
2. 预期：`/interface/ethernet/switch/qos` 及其 10 个子项出现在 console 补全中。
3. 风险：Music handler 会真的执行参数校验并写 `/nova/store/net/music/*`；
   **不会**写 GSW（因为没有 PIM 写点），但会改变 store 内容。
4. 回滚：把该 u32 改回 0 即可（memtool 往返定理已证无损）。
5. **必须在 QEMU 先验**（S-5 常设指令），且不得与并行上板会话冲突。

> 若该实验成功，C20/C22 的"菜单可见性"问题即解决；数据面仍需 S-9 provider。

---

## §12 自检

- 本波**零构建、零上板、零 git**；未修改任何既有文件；未触碰并行会话。
- `1073741824.mem` 全程 sha256 `77810ccc…f7e2`；`net` sha256 `fc7ab1e5…2c95`。
- 所有指令级结论给出地址；所有 `.mem` 结论给出记录 VA + 文件偏移。
- 与 an 的差异已在 §9 逐条列出（7 条）。
- 约束更新（no-ELF-change）已贯穿全文：所有"需要改 net 行为"的方案均标注 INFEASIBLE。
- **本文件是新增文件；未修改任何既有文件。**
