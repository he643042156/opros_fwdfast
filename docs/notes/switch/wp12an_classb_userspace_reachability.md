# WP12an — Class B 九包（C17–C25）用户态可达性判定

- 角色：子代理 R3（只读研究波；零构建、零上板、零 git、未修改任何既有文件）
- 日期：2026-12-03
- 对象：`/home/free/xg-040g-md/fwdfast_rea/work/rootfs/nova/lib/console/1073741824.mem`
  （sha256 `77810cccfd0b19d0a9d3e808de12cf4d2096296185898d178613968bd542f7e2`，2,162,712 B）
- 二进制：`work/rootfs/nova/bin/net`（1,846,012 B）、`bridge2`、`dot1x`、厂商 `bonding.ko`（5.6.3）
- 语料：`work/pseudocode_user/nova__bin__net/functions/`（7,669 函数，Ghidra 12.2）
- 约束：全程只读；不触碰并行进行中的上板会话

---

## §0 结论速览（设计代理的唯一必读表）

| 包 | CLI 路径（是否存在） | `.mem` 记录 / handler | MediatekSwitchOps（variant 0x27）是否有对应方法 | **裁定** |
|---|---|---|---|---|
| **C17** 风暴抑制 | `/interface/ethernet/switch/port set storm-rate=` **属性存在且菜单已挂载** | `port/set` `0x4003e2cc`，父 `port` `0x4002308c` mark `ffff3714` → **handler 0x37** | 无（`0x89FE sub 0` 槽是 NULL；且 net 侧先自拒） | **UNREACHABLE-FROM-USERSPACE** |
| **C18** IGMP/MLD 硬件 snooping | `/interface/bridge set igmp-snooping=`（走 bridge2 软件，不碰交换机） | `bridge/set` `0x40030564`，父 `bridge` `0x40020f0c` mark `ffff0014` → handler 0x00 | 无 | **UNREACHABLE-FROM-USERSPACE**（就硬件 snooping 而言） |
| **C19** LAG / trunk | `/interface/bonding`（**独立机制，板级 PASS**）；`/interface/ethernet/switch/trunk` 未挂载 | `bonding` `0x40020e74` mark `ffff0014`；`trunk` 只在 S2/S3，mark `ffff5114` → handler 0x51 | 无 `trunk` 方法；但后端 bond 三槽 + 6.18 原生 bonding 事件可接 | **REACHABLE-TODAY**（经 `/interface/bonding`，非 switch 菜单） |
| **C20** DSCP 映射 | 无（`dscp-qos-map`/`dscp-to-dscp` 仅 S2/S3；`qos/map` 在未挂载的 `qos` 扩展页下） | `dscp-*` mark `ffff4b14` → handler 0x4b | 无 | **UNREACHABLE-FROM-USERSPACE** |
| **C21** Leaky VLAN | 无（`port-leakage` 仅 S2/S3） | `port-leakage` mark `ffff4f14` → handler 0x4f | 无 | **UNREACHABLE-FROM-USERSPACE** |
| **C22** 每队列整形 | 无（`shaper` 仅 S2/S3；`qos/tx-manager/queue` 在未挂载页下） | `shaper` mark `ffff4d14` → handler 0x4d | 无（端口级 ERLCR 已有，但那不是每队列） | **UNREACHABLE-FROM-USERSPACE** |
| **C23** EEE / LPI | **不存在**（全 `.mem` 无 `eee`/`lpi` 菜单或属性） | 无 | 无 | **UNREACHABLE-FROM-USERSPACE** |
| **C24** 环路检测 | `/interface/ethernet/set loop-protect=` 存在，但 net 用 **raw L2 socket** 发帧，不碰交换机寄存器 | `ethernet/set` `0x40030e88` mark `40203950` | 无 | **UNREACHABLE-FROM-USERSPACE**（就交换机 LPDET 而言） |
| **C25** 802.1x | `/interface/dot1x` **板级 PASS**，`guest-vlan-id` 属性存在；但 dot1x 不碰交换机寄存器 | `dot1x` `0x4003d6c4`；`server/set` `0x4003d75c` | 无 | **UNREACHABLE-FROM-USERSPACE**（就 PSC/VTC 硬件锁而言） |

**计数：REACHABLE-TODAY 1（C19）/ REACHABLE-ONLY-WITH-MEM-EXTENSION 0 / UNREACHABLE-FROM-USERSPACE 8。**

> **"REACHABLE-ONLY-WITH-MEM-EXTENSION" 为什么是 0**：本轮发现 net 的能力位集是
> **按 Ops 类硬编码在 net 内的静态表**，`.mem` 只决定"菜单显不显示"，**不决定 net
> 收不收这个属性**。对 8 个不可达包而言，改 `.mem` 让菜单出现也依然会被 net 自己的
> 校验器拒绝（C17 已逐指令证明）；唯一出路是 **S-9 独立 provider 自行发 ioctl**，
> 那不是 `.mem` 扩展，是新增用户态二进制。

---

## §1 方法与本轮的关键新发现

### 1.1 三级证据

1. **`.mem` 记录级**：用项目内 `board2x_tools/memtool.py`（只读）导出全树 5,967 条记录
   （`export-json`），按 `/root/...` 路径、`+0x04 flags`、`+0x70 mark`、`+0x18/+0x1c`
   参数向量逐条判定。
2. **net 伪代码级**：在 7,669 个 `FUN_*` 上做常量检索与调用图追踪。
3. **指令级**：对每个关键判定用 `objdump -D -b binary -m arm --adjust-vma=0x10000`
   复核（避免 Ghidra 伪代码的跳表/内联失真）。

### 1.2 关键新发现：net 的 **per-Ops-class 能力位集（capability bitmap）**

这是本轮最重要的结构事实，**此前各波文档均未把它与"用户态可达性"联系起来**。

**构建链（指令级已核）**：

```
FUN_00063290 (0x63290)  switch 对象初始化
  └─ FUN_000927ec (0x927ec)  Ops 工厂：variant=0x27 -> "MediatekSwitchOps"（0x927ec.c:154-172）
       └─ MediatekSwitchOps vtable +0x08 = FUN_000919c4 (0x919c4)
            ├─ 0x919cc  ldr r3,[pc,#28]   ; 0x919f0 -> 0x001aef10  = 静态数组
            ├─ 0x919d4  mov r3,#3         ; 元素个数 = 3
            └─ 0x919e0  bl 0x91844        ; FUN_00091844(out, array, n) 建位集
  └─ FUN_0002c244(switch_obj+0x28) 把位集复制到 switch 对象 +0x28
```

`FUN_00091844`（0x91844，指令级已核）：`*out = 0x20`（容量 32 位）、`out[1] = 0`，
再对数组每元素 `FUN_0002c200(out, bit)` 置位。

**各族静态数组（.rodata 原始 dword 转储，0x1aeeb0–0x1aef70）**：

| Ops 类 | variant | 数组地址 | 位数 | **位集** |
|---|---|---|---|---|
| **Mediatek** | **0x0e/0x22/0x27/0x2d** | **`0x1aef10`** | **3** | **`{2, 6, 0x0e}`** |
| Music | 9/0xb/0xc | `0x1aeefc` | 2 | `{2, 4}`（与 wp12ab 所记 `{2,0xe}` 有差异，见 §12.5 N-2） |
| S16 | 4/5 | `0x1aef28` | 7 | `{0,1,2,5,9,0xe,6}` |
| S17 | 6/8 | `0x1aef44` | 8 | `{0,1,2,3,5,9,0xe,6}` |
| S27New | 0x2c | `0x1aef1c` | 3 | `{2,6,0xe}` |
| S27 | 7/0xa/0xd | `0x1aeec0` | 4 | `{5,6,0xd,0xf}` |
| Realtek | 0xf | `0x1aef04` | 3 | `{2,0xe,6}` |
| PPE | 0x29/0x16 | `0x1aef64` | 3 | `{2,9,0xe}` |

**查询链（端口 → 交换机）**：

```
FUN_00061190(port_obj, bit)   (0x61190，指令级已核)
  ldr r0,[r0,#0x104]     ; port+0x104 -> 所属 switch 对象
  cmp r0,#0 ; bxeq lr     ; 无父交换机 -> 返回 0
  add r0,r0,#0x28
  b   0x481e0            ; FUN_000481e0(sw+0x28, bit)
```

`FUN_000481e0`（0x481e0，指令级已核）= 位图测试：
`ldr r3,[r0]`（容量）→ `cmp bit,r3; bcs → 0` → `and bit,31` → `ands r3, word, 1<<bit` → 返回 0/1。

**结论：在本板 variant = 0x27 上，net 认为该交换机只具备能力位 {2, 6, 14}。**
其余 29 位恒为 0，**与内核实现了什么无关**——位集来自 net 自己的 `.rodata`，
内核无法写入（`0x89F0/0x89F1` 只影响 `id`/`variant`，不传位集）。

### 1.3 位 → 属性的对应（在 `FUN_0006c994` 内逐条读出）

`FUN_0006c994`（0x6c994）是 `/interface/ethernet/switch/port set` 的**服务端校验器**。
**其可达链已在指令级闭环**：

```
net main 0x25ba0  malloc(0x110)                    ; handler 0x37 的 set 对象
          0x25be0  add r3, r7, #0x8b0  -> 0x1a1ef0 ; r7 = 0x1a1640（字面量 @0x25d98）
          0x25be8  str r3, [r9]                    ; obj->vptr = 0x1a1ef0
          0x25c54  mov r1, #0x37 ; 0x25c60 bl 0x1c274  ; addHandler(0x37, obj)
0x1a1ef0 + 0xec = 0x1a1fdc -> 0x0006c994          ; 校验器槽
```

且该 vtable 由构造函数 `FUN_00067e64`（0x67e64）在 `0x67e88` 的字面量 `0x001a1ef0`
安装（`str r3,[r0],#256`），与 main 的写入互相印证。

| 能力位 | 伪代码行 | 被比较字段 | 不支持时的错误串（`.rodata`） |
|---|---|---|---|
| 0 | `0x6c994.c:35` | `+0x28` | `0x1a8704` = "vlan mode not supported" |
| 1 | `:40` | `+0x34` | `0x1a870c` = "vlan header mode not supported" |
| **2** | `:45` | `+0x38` | `0x1a8714` = "default vlan-id not supported" |
| 6 | `:50` | `+0x98`/`+0x99` | `0x1a871c` = "rate limiting not supported" |
| 7 | `:56` | `+0x99..+0xa1` | `0x1a8724` = "rate limiting not supported on queues" |
| **8** | **`:67`** | **`+0xa8`** | **`0x1a872c` = "storm rate not supported"** |
| 0x0f | `:72` | `+0xf4/+0xf5/+0xf8` | `0x1a8734` = "port mirror not supported" |
| 3 | `:183` | — | （PFC 分支入口） |
| 0x13 | `:185` | `+0xd8` | `0x1a8764` = "PFC not supported on this port" |

**位的实际取值决定行为**：`iVar1 = FUN_00061190(port, bit); if (iVar1 == 0 && value_changed) -> failedMsg(...)`。
即"能力位为 0 **且** 值发生变化"才拒绝；值不变则放行。

**已用板级 transcript 反向验证位 2**：
`work/cli_test_726/evidence/TC-INTERFACE-ETHERNET-SWITCH-PORT/transcript.txt:25`
`/interface/ethernet/switch/port set [find name=lan2] default-vlan-id=1` → **成功**（RESULT PASS）。
这正是因为位 2 ∈ {2,6,0xe}。反过来，**`storm-rate` 因位 8 ∉ {2,6,0xe} 必被拒**。

> **强度声明（N-5）**：`0x6c994` 挂在 handler 0x37 对象的 `+0xec` 槽，这一点是
> 指令级闭环的（`0x1a1ef0+0xec = 0x1a1fdc`，vtable 由 `0x67e64` 安装、main `0x25be0`
> 再次写入）。但"`+0xec` 被 `nv::Handler` 的通用 set 分发实际调用"这一步**未逐指令
> 追到分发器**（`ldr #0xec` 全镜像 181 处，未逐点归类）。**旁证**是板上
> `port set default-vlan-id` 成功（与位 2 一致）、`port set ingress-rate` 亦成功
> （与位 6 一致）。若设计代理要求 100% 确证，代价最小的一步是板上执行
> `port set storm-rate=1M`：**若返回 `storm rate not supported`，则本报告的位门模型
> 完全成立**；若返回成功，则 C17 的裁定需要重开（但寄存器仍到不了芯片，因为
> `0x61da4` 的 bit-4 总闸是另一道独立的、指令级已证的闸）。

### 1.4 第二道门：`FUN_00061da4`（端口 doSet）的 bit-4 总闸

`FUN_00061da4`（0x61da4）是真正写 GSW 20 个寄存器（`0x6110/0x6150-0x615C/0x4050-0x406C/
0x6004/0x6100/0x6104/0x2020-0x2030/0x6140`）的函数。

- `0x61da4.c:111`：`iVar2 = FUN_000481e0(param_3+0x28, 4); if (iVar2 == 0) goto LAB_00061f24;`
  → **位 4 为 0 时整段寄存器写入被跳过**。
- Mediatek 位集 `{2,6,0xe}` **不含 4** ⇒ 本板上 `0x61da4` 的寄存器块**永不执行**。
- 因此 `0x2030`（= 端口 0 的 `BSR_EXT1`，按 RM §2.7.2）虽然在此函数里有一处写
  （`0x61da4.c:274`），在本板上**不可达**——这顺带解决了 wp12ai §4.5 中"必须诚实对待
  的那一处 0x2030 写点"（U-1 的一半）。

### 1.5 handler 注册事实（复核，非新发现）

- `/interface/ethernet/switch` 家族（S1）由 net 主函数注册：
  `0x25a00` `mov r1,#0x33`；`0x25ab4` `#0x34`；`0x25b10` `#0x35`；`0x25b90` `#0x36`；
  `0x25c54` `#0x37`（每条后接 `bl 0x1c274` = `nv::Looper::addHandler`）。
- Music 家族 `0x40..0x54`：`0x25c70 bl 0x84c80`，`FUN_00084c80` 体内 20 条 addHandler
  （`0x84c80.c:289-309`），**零条件分支**——与 wp12w 一致，**无条件注册**。
- 因此"handler 未注册"从来不是障碍；障碍在 **菜单挂载**（S1 vs S2/S3）与
  **net 能力位校验**。

---

## §2 C17 — 风暴抑制（broadcast / multicast / unknown-unicast）

### 2.1 CLI 路径：存在，且菜单**已挂载**

`.mem` 实测（memtool 导出 + 原始字节复核）：

```
/interface/ethernet/switch            VA 0x400227b0  flags a000c288  mark ffff3314  kids 19   <- S1，唯一挂载
  port                                VA 0x4002308c  flags a0008288  mark ffff3714  kids 10
    set                               VA 0x4003e2cc  flags 00001a2c  mark 40203950
```

`port/set` 的参数向量（`+0x18` -> `0x400a16e8`，`+0x1c` = 0x48 = 18 个描述符）实测含：

```
default-vlan-id, egress-rate x2, ingress-rate x2, l3-hw-offloading,
limit-broadcasts, limit-unknown-multicasts, limit-unknown-unicasts,
mirror-egress x2, mirror-ingress x2, mirror-ingress-target,
numbers, storm-rate, vlan-header, vlan-mode
```

关键描述符地址：`storm-rate` @ `0x400a19a0`，`limit-unknown-unicasts` @ `0x400a19c8`，
`limit-unknown-multicasts` @ `0x400a19e0`，`limit-broadcasts` @ `0x400a19f8`
（名字串分别 @ `0x40129c14` / `0x4001017f` / `0x4000e9dc` / `0x4001764c`）。

**handler id = 0x37**（父 `port` 记录 `+0x70 = 0xffff3714`，`(mark>>8)&0xff = 0x37`）。
0x37 由 `0x25c54` 注册，**无条件**。

### 2.2 net 会签发这个属性吗？—— **会，但先被 net 自己拒绝**

`FUN_0006c994`（`0x6c994`）第 67-70 行（伪代码）：

```c
iVar1 = FUN_00061190(param_4,8);           /* 能力位 8 */
if ((iVar1 == 0) && (*(int *)(param_3 + 0xa8) != *(int *)(param_4 + 0xa8))) {
    puVar6 = &DAT_001a872c;                /* "storm rate not supported" */
    goto LAB_0006ca78;                     /* -> nv::failedMsg，直接返回 */
}
```

- 位 8 ∉ Mediatek 位集 `{2,6,0xe}` ⇒ `FUN_00061190` 返回 0 ⇒ 只要 `storm-rate` 值变化，
  就返回 `failedMsg("storm rate not supported")`。
- **这是纯 net 侧校验，发生在任何 ioctl 之前**。内核实现得再对也收不到请求。
- 错误串 `0x1a872c` 在 net 的 `.rodata` 中确凿存在（原始字节扫描命中，
  字面量引用点 `0x1a872c` 被 `0x6cea4` 的跳表使用）。

### 2.3 MediatekSwitchOps 方法

`+0x198 ioctl` 槽是 NULL（wp12ac T1 表，冻结核心 `switch_port.c:1807/2112`）。
但即便填了，也**没有官方调用者发 `0x89FE sub 0`**（wp12ai §15.1：9 个官方 0x89FE
调用点的 sub 集合 = {1,2,3,8,10,11}，无 0）。

### 2.4 附带核查：`limit-broadcasts` / `limit-unknown-*`

三个 bool 属性在**同一菜单**里，但 `FUN_0006c994` 的能力位检查**未覆盖**它们
（`:35..:185` 的位集合 = {0,1,2,6,7,8,0xf,3,0x13}，与这三个名字对不上）。
最可能由 `FUN_00061da4` 的 MFC 泛洪位承担，而该函数被 **bit-4 总闸**挡住（§1.4）。
→ **未闭环**：需板上实测 `set limit-broadcasts=yes` 观察是报错还是静默成功 +
`0x89F9` 写点 trace。列入 §12.5 的待办，不影响 C17 主裁定。

### 2.5 裁定

**UNREACHABLE-FROM-USERSPACE。** 实现 C17 的内核代码在官方 `net` 下是**死代码**：
用户即使看到 `storm-rate` 属性并赋值，得到的也是 `storm rate not supported`。

---

## §3 C18 — IGMP/MLD 硬件 snooping 卸载

### 3.1 CLI 路径

| 路径 | 记录 | handler | 它干什么 |
|---|---|---|---|
| `/interface/bridge set igmp-snooping=yes` | `bridge/set` VA `0x40030564` | 父 `bridge` `0x40020f0c` mark `ffff0014` -> 0x00 | **bridge2 软件 snooping**（维护 `/nova/store/bridge-mdb`） |
| `/interface/bridge mdb` | `mdb` VA `0x40022b74` mark `ffff0910` | 0x09 | 软件 MDB 表 |
| `/interface/ethernet/switch/multicast-fdb` | 仅 S2/S3，mark `ffff4114` | 0x41 | **未挂载** |

`bridge/set` 的参数向量实测含 `igmp-snooping`、`igmp-version`、`mld-version`、
`multicast-querier`、`multicast-router`、`query-interval`、`membership-interval` 等
（memtool 导出，`/root/interface/bridge/set`）。

**关键**：这些属性全部由 **bridge2** 消费，不是交换机。bridge2 的字符串证据：
`IGMP snooping (IPv4 link-local multicast)`、`/nova/store/bridge-mdb`、
`[ERR] install mdb:`、`SwitchRules: addIgmp rule`（`strings bridge2`）。

`bridge2/FUN_0003b784`（0x3b784，`SwitchRules: addIgmp rule` 所在）构造的是
**netlink 消息**（`nv::message::insert<...>`，见同族 `FUN_0002c340` 0x2c340 的 ARP 版），
不是 `0x89F9` 寄存器写。

### 3.2 net 会签发吗？

**不会。** net 对 `ISC(0x18)`、`IMC(0x1C)`、`MISR(0xD0/0xD4)`、`PIC(0x2008+p*0x100)`
**零写点**（wp12af §11.2 的穷举 + 本轮 `FUN_000603d4` 全量字面量清单复核：
见 §11.2 的寄存器清单，无 0x18/0x1C/0xD0/0xD4/0x2008）。

### 3.3 MediatekSwitchOps 方法

无。硬件 snooping 若做，只能落在 `+0x198 ioctl`（NULL）或 `+0xd8 mdb_set`
（已有的软件 MDB 卸载槽，wp12ac §4.4）。

### 3.4 裁定

**UNREACHABLE-FROM-USERSPACE**（就"硬件 snooping 引擎"而言）。
CLI 上确实有 `igmp-snooping=`，但它驱动的是 bridge2 的软件实现；
把 ISC/IMC/PIC 编程进去不但没有用户路径，还会与 bridge2 的真源冲突（wp12ai §5.5 已设计互斥门）。

> 若目标改为"让 `/interface/bridge mdb` 的条目下沉到 ATU"，那是既有 C4（`+0xd8` mdb_set，
> wp12c4 已交付），**不属于 C18**，且**今天可达**。

---

## §4 C19 — LAG / trunk（**唯一 REACHABLE-TODAY**）

### 4.1 RouterOS 到底怎么配 bonding？—— 两条互不相干的路径

| 路径 | `.mem` 记录 | 状态（板级实测） | 机制 |
|---|---|---|---|
| **`/interface/bonding`** | VA `0x40020e74`，flags `20249a88`，mark `ffff0014`，kids 16 | **PASS**（`cli_test_726/results.jsonl`：`PASS /interface/bonding`；`monitor`/`monitor-slaves` = PARTIAL） | **内核 bonding.ko + RouterOS 原生 netlink 配置**，与交换机菜单无关 |
| `/interface/ethernet/switch/trunk` | 仅 S2 `0x40023a98` / S3 `0x40023b20`，mark `ffff5114` | **DIFF-V**（未挂载；探针 `bad command name`） | Music 家族（handler 0x51），本平台不适用 |

`/interface/bonding/set` 的参数（实测）：`mode`、`slaves`、`lacp-mode`、`lacp-rate`、
`lacp-user-key`、`lacp-system-id`、`lacp-system-priority`、`lacp-strict`、`mlag-id`、
`link-monitoring`、`arp-interval`、`arp-ip-targets`、`min-links`、`primary`、
`transmit-hash-policy`、`mtu`、`forced-mac-address`、`up-delay`、`down-delay`、
`mii-interval`、`arp`、`arp-timeout`、`disabled`、`comment`、`name`、`numbers`。

注意 `mlag-id` 也在其中——net 侧确有 MLAG 校验（字符串
`bond with MLAG ID %u already exists`，`FUN_0005264c` 0x5264c）。

### 4.2 net 侧的 bonding 校验（0x5264c）

```
0x5264c.c:84   if ((*(uint *)(slave_netdev + 0x14) & 0x2000) == 0)   /* IFF_SLAVE */
0x5264c.c:85       FUN_0001ffd8(&local_30, slave_netdev + 0x24, " does not support bonding");
```

即：某个 netdev 若要成为 bond slave，内核必须给它打上 `IFF_SLAVE`（0x2000）。
这是**标准内核语义**，6.18 原生 bonding 会做。**与交换机无关**。

### 4.3 厂商 bonding.ko 与 6.18 的差异（决定 C19 怎么接）

厂商 5.6.3 `bonding.ko` 的符号表（`readelf -sW`）：

```
234: switch_bond_add_sym        OBJECT GLOBAL  (由 __symbol_get 填充)
293: __symbol_get               UND
334: switch_bond_set_state_sym  OBJECT GLOBAL
342: switch_bond_del_sym        OBJECT GLOBAL
```

字符串含 `switch_bond_add` / `switch_bond_del` / `switch_bond_set_state`。
即**厂商改了 bonding.ko**：运行时 `__symbol_get("switch_bond_add")` 取到
`switch.ko` 的导出符号再调用。

我方冻结 `switch/switch_dev.c` **已经导出**这三个符号：

```
switch_dev.c:985   EXPORT_SYMBOL(switch_bond_add);
switch_dev.c:1013  EXPORT_SYMBOL(switch_bond_del);
switch_dev.c:1042  EXPORT_SYMBOL(switch_bond_set_state);
```

但 6.18 原生 bonding **不调用**它们（这是 wp12ai §6 / U-5 的缺口）。
wp12ai 的解法是后端注册 `netdevice_notifier` 消费 `NETDEV_CHANGEUPPER` /
`NETDEV_CHANGELOWERSTATE`，**不改内核树**。本轮确认该解法在用户态侧完全成立：
`/interface/bonding` 的每一次成员变更都会走标准 rtnetlink，`NETDEV_CHANGEUPPER` 必发。

### 4.4 MediatekSwitchOps 方法

`bond_add(+0xf8)` / `bond_set_state(+0x100)` / `bond_flush(+0xf0)` 三个槽
（冻结核心 `switch_core.c:322/338`、`switch_dev.c:784/895`），当前 NULL 且
`bond_count = 0` 把它们门死（`en7581_switch_ops.c:238`、`switch_dev.c:757/801/871`）。
填它们 + `bond_count = 4` 即可，属 wp12ai 的 (a2) 方案。

### 4.5 裁定

**REACHABLE-TODAY。** 理由：

1. `/interface/bonding` 是官方支持的、板级 PASS 的配置面，**今天就在**；
2. 它产生标准 `NETDEV_CHANGEUPPER` 事件，**不需要任何 `.mem` 改动**；
3. 后端只要接住该事件并写 `PTGC/PTGSC`，用户就能真正用上硬件 LAG。

**这是九个包里唯一"实现即有用"的包。** 注意交付口径：本板可用端口只有 lan2/3/4，
PTGC 复位分组是 (0,1)/(3,4)/(5,6)，必须显式改写——实际交付价值 = **一条 2 口 LAG**
（wp12ai §6.1 已写明）。

---

## §5 C20 — DSCP 优先级映射

### 5.1 CLI 路径：**不存在**

| 菜单 | 记录 | handler | 挂载? |
|---|---|---|---|
| `/interface/ethernet/switch/dscp-qos-map` | S2 `0x400246e0` / S3 `0x400247f0`，mark `ffff4b14` | 0x4b | **否**（DIFF-V） |
| `/interface/ethernet/switch/dscp-to-dscp` | S2 `0x40024658` / S3 `0x40024768`，mark `ffff4b14` | 0x4b | **否**（DIFF-V） |
| `/interface/ethernet/switch/qos/map` | S1 `0x400234f0`，mark `ffff7314` | 0x73 | **否**——父 `qos`（VA `0x4003eca4`）mark `0`、无 handler，整页未挂载 |
| `/interface/ethernet/switch/qos/map/ip` | `0x40023608`，mark `ffff7514` | 0x75 | 否（同上） |

handler 0x4b 属 Music 家族，虽**无条件注册**（`0x84c80.c` 的 20 条），但菜单在 S2/S3，
S1 是唯一挂载的 schema（wp12t §4.1 首匹配定律），所以用户看不到。

**唯一沾边的可达属性**：`/interface/ethernet/switch/rule set dscp=`——`rule` 菜单**已挂载**
（VA `0x400233d8`，mark `ffff3614` -> handler 0x36），`rule/set` 参数含 `dscp`、`traffic-class`、
`new-qos-profile`、`new-vlan-priority`。但这是 **ACL 规则**语义（按 DSCP 匹配后改优先级），
不是 PIM 映射表，且 ACL 走 `0x6040` 窗口（wp12ac §4.4：与 0x6020 同构、**同挂死风险**、
未验证）。

### 5.2 net 会签发 PIM 吗？

`FUN_00067fa8`（0x67fa8）与 `FUN_00068308`（0x68308）确有写 `0x50/0x54/0x58`
的分支，但**被 variant 门控**：

```c
iVar7 = *(int*)(switch_obj + 0x1c);            /* variant */
if ((iVar7 - 4U < 2) || ((iVar7 - 6U & 0xfffffffd) == 0)) {   /* 4,5,6,8 = S16/S17 */
    FUN_000603d4(sw, 0x54, ...); FUN_000603d4(sw, 0x58, 0); FUN_000603d4(sw, 0x50, ...);
    return;
}
/* 否则按 S27 / Mediatek / Realtek 各自分支 */
```

`0x50–0x70` 是 **S16/S17 家族的 VLAN 寄存器**（wp12ac §3.2 的 "0x54/0x58/0x50/0x44/0x40
是 v4/5/6/8 与 v7/10/14 家族的 VLAN 寄存器"），不是本板语义。**variant 0x27 不走这一支**。

### 5.3 MediatekSwitchOps 方法

无。wp12af §C20 结论一致："`net` 的 DSCP 家族处理器（Music 0x51 `qos-dscp-map`）在 variant 39
不挂载；`net` 的 `qos/map`（S1 扩展页）也无 0x89F9 写 PIM 的证据"。

### 5.4 裁定

**UNREACHABLE-FROM-USERSPACE。**

---

## §6 C21 — Leaky VLAN

### 6.1 CLI 路径：**不存在**

| 菜单 | 记录 | handler | 挂载? |
|---|---|---|---|
| `/interface/ethernet/switch/port-leakage` | S2 `0x40024a98` / S3 `0x40024b20`，mark `ffff4f14` | 0x4f | **否**（DIFF-V） |

`port-leakage` 的 15 个子项（add/set/print/…）全部只在 S2/S3。板上实测
`/interface/ethernet/switch/port-leakage` = **DIFF-V**（`results.jsonl`）。

注意：`.mem` 里另有一串 `isolation-leakage-profile`（`0x4000df0a`，描述串），
属 SwitchOS/CRS 的参数描述，**不在本板挂载的任何菜单下**。

### 6.2 net 会签发 PVC 的 LKYV 位吗？

**不会。** net 的 `0x89F9` 全量写点清单（§11.2）含 `0x2020–0x2030`（在 `0x61da4` 内，
被 bit-4 闸死）但**不含 `0x2010`（PVC）**。wp12af §C21 亦证："`net` 从不写 `PVC` 的 LKYV 位"。

### 6.3 MediatekSwitchOps 方法

无。可承载点是 `set_opts(+0xa8)`（0x89FE sub 8，只写 MFC 泛洪与 PSC learning，不碰 PVC）
或 `port_set_vlan_opts(+0xc8)`（官方同款 TODO stub）。

### 6.4 裁定

**UNREACHABLE-FROM-USERSPACE。**

---

## §7 C22 — 每队列 max-min 整形（MMSCR）

### 7.1 CLI 路径：**不存在**（但端口级整形存在——那是 C2，不是 C22）

| 菜单 | 记录 | handler | 挂载? |
|---|---|---|---|
| `/interface/ethernet/switch/shaper` | S2 `0x40024878` / S3 `0x40024900`，mark `ffff4d14` | 0x4d | **否**（DIFF-V） |
| `/interface/ethernet/switch/qos/tx-manager` | S1 `0x40023720`，mark `ffff7814` | 0x78 | **否**（父 `qos` 未挂载） |
| `/interface/ethernet/switch/qos/tx-manager/queue` | S1 `0x400237ac`，mark `ffff7914` | 0x79 | 否（同上） |
| `/interface/ethernet/switch/qos/port` | S1 `0x400231a0`，mark `ffff3714` | 0x37 | 否（同上） |

**已挂载且可达的是**：`/interface/ethernet/switch/port set ingress-rate=/egress-rate=`
（§2.1 的参数向量实测含 `ingress-rate` x2、`egress-rate` x2）。这两个是
**端口级** ERLCR（`set_bandwidth +0x48`，wp12c2 已交付），**不是**每队列 MMSCR。

### 7.2 net 会签发 MMSCR 吗？

`FUN_0006c994` 的能力位 6/7 分支（`:50/:56`）对应 `rate limiting not supported` /
`rate limiting not supported on queues`——**位 6 在 Mediatek 位集里（放行端口级）**，
**位 7 不在（队列级被拒）**。这与"端口级可达、每队列不可达"完全吻合。

MMSCR（`0x1000+8i+0x100j` 等）在 net 的 `0x89F9` 全量写点清单中**零命中**。

### 7.3 MediatekSwitchOps 方法

无。wp12af §C22："`MMSCR*` 无任何写入者"。

### 7.4 裁定

**UNREACHABLE-FROM-USERSPACE**（每队列）。端口级整形走 C2，已交付且可达。

---

## §8 C23 — EEE / LPI（**最干净的一个"无路径"**）

### 8.1 CLI 路径：**完全不存在**

- 全 `.mem` 5,967 条记录按名字检索：**无** `eee`、`lpi`、`energy`、`802.3az` 菜单或属性。
  （唯一 `eee` 子串命中是 `0x401dd922` 的 `eeec`，位于 `/root/system/telnet/address/ipv6-address`
  记录体内，是无关二进制片段，不是名字串。）
- `/interface/ethernet/set` 的参数（实测 46 个）**不含** `eee` 或任何节能项。
- `/interface/ethernet/monitor`、`cable-test` 亦无。

### 8.2 net 会签发吗？

net 只在 `FUN_0006e180`（0x6e180）与 `FUN_0006e4f0`（0x6e4f0）写 `0x3000/0x3004`，
且语义是 **per-port queue->port 映射表**（wp12af §C23 ①），不是 EEE。
而这两个函数的生产调用者 `FUN_000708d0`（0x708d0）只被 `FUN_00071f04`（0x71f04）调用，
`0x71f04` 仅出现在 `0x1aa2c0` 的一张表里，**未找到可达调用者**（wp12ac §6.4 已判"可达性未证实"）。

**结论：本板上 `0x3004` 的官方写入路径本身就不成立**，C23 连"与官方抢寄存器"的风险
都可以降级——但同时也意味着没有任何用户路径。

### 8.3 MediatekSwitchOps 方法

无。冻结核心 `ethtool_ops` 无 `get_eee`/`set_eee`（`switch_port.c:2347-2362`），
`switch_phy_ops` 无 EEE 槽。

### 8.4 裁定

**UNREACHABLE-FROM-USERSPACE。** 且不存在 `.mem` 扩展的着力点
（没有任何属性名可挂）——要让它可达必须**新增属性名 + 新增 provider**，远超 S-8。

---

## §9 C24 — 环路检测（LPDET）

### 9.1 CLI 路径：**存在，但走的是 raw socket，不是交换机**

`/interface/ethernet/set` 的参数（实测）含：

```
loop-protect, loop-protect-disable-time, loop-protect-send-interval
```

记录：`/interface/ethernet/set` VA `0x40030e88`，flags `0x00001a2c`，mark `0x40203950`。
名字串：`0x4000d8e8`（send-interval）、`0x4000df72`（disable-time）、`0x40014974`（status）。

`net` 的实现（`FUN_00036b04`，0x36b04，指令级可核）：**构造 0x48 字节以太帧，
用 `send(*param_1, &local_60, 0x48, 0)` 从 raw L2 socket 发出去**：

```c
/* 0x36b04.c:38-52 */
local_58 = 0xffffffff; local_54 = 0xffff;
local_52 = *(u32*)(param_2 + 0x2e);   /* 目的/源 MAC */
local_4e = *(u16*)(param_2 + 0x32);
local_4c = 0x390;                      /* EtherType 0x0390 —— MikroTik Loop Protect */
...
sVar2 = send(*param_1, &local_60, 0x48, 0);
if (sVar2 < 0) { "LoopProtect: send: " ... }
```

接收侧：`FUN_0003c0ac`（0x3c0ac）打印
`"%s: received loop protect packet originated from %s (%s)"`。
即 **Loop Protect 是纯软件 L2 协议**（EtherType 0x0390），CPU 发包/收包，
**不编程任何 GSW 寄存器**。

### 9.2 GSW 的 LPDET 硬件引擎

`LPDET_CTRL 0x30C0` / `LPDET_SA_MSB 0x30C8` / `LPDET_SA_LSB 0x30CC` / `LPDET_RXSA_MSB 0x30D0`
（RM p.425-428；wp12af §C24 已修正地址，此前记的 0x30B0/0x30B4/0x30B8 是 PFC/SGMII）。

`net` 对 `0x30B0–0x30D0` **零写点**（§11.2 全量清单无命中）。官方 Loop Protect 与
硬件 LPDET 是**两套完全不同的东西**——RouterOS 从来没有用过芯片的 LPDET 引擎。

### 9.3 MediatekSwitchOps 方法

无。

### 9.4 裁定

**UNREACHABLE-FROM-USERSPACE**（就"交换机 LPDET 引擎"而言）。

> 若把 C24 的目标改写成"实现一个自己的环路检测"，则可复用 `loop-protect` 的 CLI 语义
> ——但那要求**接管 net 已占用的 raw socket 行为**，属 S-9 provider 范畴，且会与官方
> Loop Protect 抢 EtherType 0x0390。不建议。

---

## §10 C25 — 802.1x 端口锁 / Guest VLAN

### 10.1 CLI 路径：**完整存在，且板级 PASS**

```
/interface/dot1x                       VA 0x4003d6c4  flags 00008200  mark 4002c51e  kids 4
  server                               VA 0x40022e6c  flags 20008200  mark ffff0282  kids 9
    add / set                          VA 0x4003d728 / 0x4003d75c
    state                              VA 0x40022ef4  mark ffff0182
    active                             VA 0x40022f7c  mark ffff0382
  client                               VA 0x40023004  flags 20008200  mark ffff0482
```

`server/set` 参数（实测 17 个）：

```
accounting, auth-timeout, auth-types, comment, disabled,
guest-vlan-id, interface, interim-update, mac-auth-mode,
radius-mac-format, reauth-period, reauth-timeout,
reject-vlan-id, retrans-timeout, server-fail-vlan-id
```

板级实测（`results.jsonl`）：`/interface/dot1x` = **PASS**，`server` = PASS，
`server/active` = PASS，`server/state` = PASS；`client` = PARTIAL。

**`guest-vlan-id` 是确凿存在的官方属性**——这一点修正了 wp12af §C25 ③ 的
"CDB 无 `guest-vlan` 字符串"（当时只查了 CDB，没解析 `.mem` 参数向量）。

### 10.2 但 dot1x 的数据面**不碰交换机**

`dot1x` 二进制（207,140 B）的 switch ioctl 扫描（`movw` 指令级）：

```
0x1e71c: movw r2, #35322  @ 0x89fa   <- 唯一一个 switch ioctl
```

**没有 `0x89F8`/`0x89F9`**，也没有 `0x89FE`。`.dynsym` 有 `ioctl`、`ifreqDataIoctl`、
`ifreqIoctl`，但只用于 `0x89FA`（读端口描述符）与 `/dev/dot1x` miscdev。

字符串证据（`strings dot1x`）：

```
/dev/dot1x
misc/dot1x.ko
ERR: couldn't load dot1x driver
DOT1X_IOC_SET_PAC add failed:
 add to vlan
 err adding port to vlan
(guest vlan) / (reject vlan) / (server fail vlan)
guest vlan not supported with mac-auth
 no eapol response, apply guest vlan:
```

即官方 802.1x 的落地方式是：**`dot1x.ko`（miscdev）做 EAPOL 收发，用户态 dot1x
进程通过把端口加入/移出 bridge VLAN 来实现 guest/reject/server-fail VLAN**，
再由 bridge2 的 VLAN 成员变更去改交换机。**它从不写 PSC 的 SA_LOCK / TX_PORT_LOCK /
RX_PORT_LOCK，也不写 VTC 的 GUEST_MEM。**

这与 wp12af §C25 ① 完全一致："官方 802.1x 数据面在 `misc/dot1x.ko`：只有 rx handler +
miscdev ioctl，不碰任何交换机寄存器"。

### 10.3 MediatekSwitchOps 方法

无。C25 若做，需 `+0x198 ioctl`（NULL）。

### 10.4 裁定

**UNREACHABLE-FROM-USERSPACE**（就"PSC 硬件端口锁 / VTC.GUEST_MEM"而言）。

> **重要区分**：`/interface/dot1x` 的**业务功能**是可达的（今天就能用，走软件 VLAN 切换）。
> 不可达的是 **C25 所指的"用交换机 PSC/VTC 硬件实现"**。若我方实现 PSC 锁，
> 官方 dot1x 不会去用它，而我们自己的 provider 又要重复 bridge2 已有的 VLAN 成员逻辑
> ——**收益为负**（会与 dot1x 的 bridge VLAN 操作打架）。

---

## §11 证据附录

### 11.1 `.mem` 记录地址索引（本波实测）

| 用途 | VA | flags | mark | handler |
|---|---|---|---|---|
| `/interface/ethernet` | `0x40021040` | `a0248a88` | `ffff0014` | 0x00 |
| `/interface/ethernet/switch` **S1（唯一挂载）** | `0x400227b0` | `a000c288` | `ffff3314` | 0x33 |
| 同上 S2（不可达） | `0x40022840` | `0040c238` | `00001770` | — |
| 同上 S3（不可达） | `0x400228b4` | `a000c288` | `ffff3314` | — |
| `switch/port` | `0x4002308c` | `a0008288` | `ffff3714` | 0x37 |
| `switch/port/set` | `0x4003e2cc` | `00001a2c` | `40203950` | — |
| `switch/port-isolation` | `0x40023118` | `20008200` | `ffff3714` | 0x37 |
| `switch/host` | `0x400232b8` | `2000c288` | `ffff3414` | 0x34 |
| `switch/rule` | `0x400233d8` | `a0008288` | `ffff3614` | 0x36 |
| `switch/vlan` | `0x40023344` | `2010c288` | `ffff3514` | 0x35 |
| `switch/trunk`（仅 S2/S3） | `0x40023a98`/`0x40023b20` | `20008200` | `ffff5114` | 0x51 |
| `switch/shaper`（仅 S2/S3） | `0x40024878`/`0x40024900` | `20008200` | `ffff4d14` | 0x4d |
| `switch/port-leakage`（仅 S2/S3） | `0x40024a98`/`0x40024b20` | `20008200` | `ffff4f14` | 0x4f |
| `switch/dscp-qos-map`（仅 S2/S3） | `0x400246e0`/`0x400247f0` | `20008200` | `ffff4b14` | 0x4b |
| `switch/multicast-fdb`（仅 S2/S3） | `0x40023cb8`/`0x40023d40` | `20008200` | `ffff4114` | 0x41 |
| `switch/qos`（未挂载） | `0x4003eca4` | `0000c220` | `00000000` | — |
| `interface/bridge` | `0x40020f0c` | `202c9e88` | `ffff0014` | 0x00 |
| `interface/bridge/set` | `0x40030564` | `00001a2c` | `4010bb04` | — |
| `interface/bonding` | `0x40020e74` | `20249a88` | `ffff0014` | 0x00 |
| `interface/bonding/set` | `0x40030140` | `00001a2c` | `4010bb04` | — |
| `interface/dot1x` | `0x4003d6c4` | `00008200` | `4002c51e` | — |
| `interface/dot1x/server` | `0x40022e6c` | `20008200` | `ffff0282` | — |
| `interface/ethernet/set` | `0x40030e88` | `00001a2c` | `40203950` | — |
| `switch/port/set` 参数 `storm-rate` | `0x400a19a0` | — | — | — |
| 同上 `limit-unknown-unicasts` | `0x400a19c8` | — | — | — |
| 同上 `limit-unknown-multicasts` | `0x400a19e0` | — | — | — |
| 同上 `limit-broadcasts` | `0x400a19f8` | — | — | — |

### 11.2 net 的 `0x89F9` 全量写寄存器清单（`FUN_000603d4` 字面量穷举，7,669 函数）

```
0x40,0x44,0x50,0x54,0x58,0x80,0x84,0x88,0x8c,0x400..0x414,0x500..0x501,
0x600..0x614,0x13c2,0x2020..0x2030,0x3000,0x3004,0x3010,0x3020..0x3048,
0x3060,0x3064,0x3080..0x309c,0x4030..0x403c,0x4050..0x4074,0x6004,
0x6020..0x602c,0x6040..0x6068,0x6100,0x6104,0x6110,0x6140,0x6150..0x615c
```

**注意其中没有**：`0x18/0x1C/0xD0/0xD4/0x2008`（C18）、`0x2010`（C21）、
`0x1000-0x10FF`（C22 MMSCR）、`0x30B0-0x30D0`（C24 LPDET）、`0x14`（C25 VTC）。
这正是八个包"官方不可达"的寄存器级根据。

`0x2020–0x2030` 虽然出现在清单里，但全部位于 `FUN_00061da4`，被 bit-4 总闸挡住（§1.4）。

### 11.3 关键伪代码地址

| 函数 | 地址 | 作用 |
|---|---|---|
| `FUN_000927ec` | 0x927ec | Ops 工厂（variant -> 类） |
| `FUN_00091844` | 0x91844 | 位集构造器 |
| `FUN_000919c4` | 0x919c4 | Mediatek 位集 `{2,6,0xe}` 接线 |
| `FUN_0009189c` | 0x9189c | S27 位集 `{5,6,0xd,0xf}` |
| `FUN_0002c200` | 0x2c200 | 位集置位 |
| `FUN_000481e0` | 0x481e0 | 位集测试 |
| `FUN_00061190` | 0x61190 | port -> switch 位集测试（`+0x104`） |
| `FUN_00063290` | 0x63290 | switch 对象初始化 + 打印 "Switch capabilities:" |
| `FUN_0006c994` | 0x6c994 | `switch/port set` 校验器（能力位 0,1,2,6,7,8,0xf,3,0x13）；槽 `0x1a1ef0+0xec` |
| `FUN_00067e64` | 0x67e64 | handler 0x37 对象构造函数（安装 vtable `0x1a1ef0`） |
| `FUN_00062820` | 0x62820 | 另一条 `switch/port set` 实现（表 `0x1a16c0+0x74`）；**该表在镜像内无字面量引用，其接线未闭环，不计入判定** |
| `FUN_00061da4` | 0x61da4 | 端口 doSet（20 寄存器，bit-4 总闸） |
| `FUN_00062820` | 0x62820 | `switch/port set` 服务端（调用 0x61da4） |
| `FUN_00063e60` | 0x63e60 | switch 变更同步（`FUN_00063088` 位集装配） |
| `FUN_00036b04` | 0x36b04 | Loop Protect 发帧（raw socket） |
| `FUN_0003c0ac` | 0x3c0ac | Loop Protect 收帧 |
| `FUN_00067fa8` / `0x68308` | | VLAN 写（variant 门控；0x50-0x58 仅 v4/5/6/8） |
| `FUN_0008e1d0` | 0x8e1d0 | Mediatek 端口速率（"rate limiting not supported on cpu port"） |
| `FUN_0005264c` | 0x5264c | bonding 校验（IFF_SLAVE 0x2000） |

### 11.4 二进制与 `.mem` 哈希（本轮只读复核）

```
1073741824.mem  77810cccfd0b19d0a9d3e808de12cf4d2096296185898d178613968bd542f7e2  2162712 B
nova/bin/net    （未改动；本轮全部为读取与反汇编）
```

---

## §12 这对设计意味着什么（**给设计代理的直白结论**）

### 12.1 九包的用户价值排序

| 包 | 实现后的用户价值 | 说明 |
|---|---|---|
| **C19 LAG** | **高（唯一真收益）** | `/interface/bonding` 今天就在；后端接 `NETDEV_CHANGEUPPER` 即生效。实际交付 = 一条 2 口 LAG（lan2/3/4 中选二）。 |
| C17 / C18 / C20 / C21 / C22 / C23 / C24 / C25 | **零（在当前官方用户态下）** | 内核能力做出来，没有任何 RouterOS 命令能触发；唯一例外见 §12.2。 |

### 12.2 死代码清单（**不改用户态就是纯死代码**）

**C17、C18、C20、C21、C22、C23、C24、C25 —— 八个。**

理由分三类：

1. **菜单未挂载**（C18 硬件版、C20、C21、C22、C25 硬件版）：属性只存在于 S2/S3
   Music schema 或未挂载的 `qos` 扩展页。**改 `.mem` 可以让菜单出现**（Lever B，wp12w 已证），
   但——
2. **net 能力位自拒**（C17 已逐指令证明，`0x6c994:67` + 位 8）、以及 S2/S3 菜单挂载后
   仍会走 Music handler -> `no such switch`（wp12w 实测）。所以**改 `.mem` 也不够**。
3. **根本没有属性名**（C23 EEE）：连 `.mem` 扩展的着力点都没有，必须新增属性名 +
   新增 provider，超出 S-8。

### 12.3 那 IX（`+0x198` class B 机制）还要不要做？

**要，但定位必须改。** 它不是"让用户用上 C17–C25"的通道，而是：

- **S-9 独立 provider 的内核后端**：我方自己的用户态（`pon-provider` 或新的
  `switch-provider`）通过 `ioctl(switch0, 0x89FE)` 下发 `0xB1..0xB9`。
  这条路**完全可行**——官方二进制从不发 sub 0（wp12ai §15.1.3，9 个调用点无 0），
  所以填 `+0x198` 对官方零影响。
- **前提是承认**：走这条路的用户**不是**在敲 RouterOS 命令，而是在用我方新增的
  CLI 页面/命令。这需要一个 provider 二进制 + 一套 `.mem` 页面，是 **S-9 工作量**，
  不是"内核实现完就有人用"。

### 12.4 建议的重新排序

1. **C19 先做，单独验收**——唯一"实现即有用户"的包，且不依赖 `+0x198`。
2. **`+0x198` + B0 多路复用器照做，但降级为"provider 后端"**，排在 C19 之后；
   它的验收口径是"我方 provider 能下发"，**不是**"RouterOS 命令能用"。
3. **C20/C21/C22 优先于 C17/C18/C24/C25**——它们寄存器风险低、默认全关无副作用，
   且一旦将来有 provider，语义最直观。
4. **C23 EEE 建议彻底不做**——没有属性名、没有 net 写点、DSA 对 EN7528 明确"EEE 会掉包"，
   投入产出比最差。
5. **C17/C24 需要先补板上实测**（§12.5），否则连"官方不可达"的论证都还有缺口。

### 12.5 本轮新增的未闭环项（供下一波）

| 编号 | 内容 | 影响包 | 验证方式 |
|---|---|---|---|
| N-1 | `limit-broadcasts` / `limit-unknown-unicasts` / `limit-unknown-multicasts` 三个 bool 的校验门未定位（不在 `0x6c994` 的位集合里，疑在 `0x61da4` 的 bit-4 块内） | C17 | 板上 `set limit-broadcasts=yes` 看是否报错 + `0x89F9` 写点 trace |
| N-2 | Music 位集数组的精确起址：`0x1aeefc` 与相邻数组 `0x1aef04` 仅差 8 字节；wp12ab 记 Music = `{2,0xe}`，本轮原始 dword 转储按 `FUN_00091844(out,&DAT_001aeefc,2)` 得 `{2,4}` | 无（Music 不在本板） | 若将来要用 Music 类，先按 `FUN_00091844` 的 `n` 参数逐条复核 |
| N-3 | `0x6040` ACL 窗口在本板是否真的被 `net` 写过（`/interface/ethernet/switch/rule` 菜单已挂载，handler 0x36 在跑；rule 的 add/set 会不会触发 0x6040） | C20/C21 的 ACL 旁路 | 必须**先做 C8 单写探针**（wp12ac §5-C8），0x6020 同段同风险 |
| N-4 | `rule` 菜单（handler 0x36）在官方下是 DIFF 而非 DIFF-V，需确认 `add`/`set` 是否真的写硬件 | 同上 | 板级 `0x89F9` 写点 trace |
| N-5 | 校验器 `0x6c994` 挂在 handler 0x37 对象的 `+0xec`；`+0xec` 是否被 `nv::Handler` 的 set 分发实际调用，**未逐指令追到通用分发器**（`ldr #0xec` 全镜像 181 处，未逐点归类）。旁证是板级 `port set default-vlan-id` 成功且与位 2 一致 | C17 及全部 S1 属性类 | 板级：对 lan2 设 `storm-rate=1M` 应报 `storm rate not supported`；同一条命令设 `default-vlan-id` 应成功 |

### 12.6 一句话

> **九个 Class B 包里，八个在官方 RouterOS 用户态下没有用户路径——不是"菜单藏起来了"，
> 而是 net 在代码里用一张按 Ops 类硬编码的能力位图把它们拒掉了（本板只放行位 2/6/14）。
> 唯一值得按"用户价值"实现的是 C19，它走 `/interface/bonding`，与交换机菜单和 `+0x198`
> 都无关。其余八个要做，就必须同时交付一个 S-9 provider，否则就是死代码。**

---

## §13 自检

- 本波**零构建、零上板、零 git**；未修改任何既有文件；未触碰并行上板会话。
- 所有 `.mem` 读取经 `memtool.py`（只读子命令）与原始字节解析双路复核；
  `1073741824.mem` 的 sha256 全程为 `77810ccc…f7e2`。
- 所有 net 关键判定均给出「伪代码函数地址 + 行号」或「指令地址」；
  位集、bit-4 总闸、storm-rate 位 8 三处均做到**指令级**复核。
- 板级事实引用 `work/cli_test_726/results.jsonl` 与
  `evidence/TC-INTERFACE-ETHERNET-SWITCH-PORT/transcript.txt`（既有战役数据，非本波产生）。
- 与既有文档的差异已在正文标注（C25 的 `guest-vlan-id` 存在性、§1.4 的 0x2030 可达性、
  Music 位集的 N-2）。
