# WP12aq — net 能力位集（capability bitmap）的完整指令级解码

- 角色：子代理 R6（只读研究波；零构建、零上板、零 git；未修改任何既有文件）
- 日期：2026-12-03
- 二进制：`/home/free/xg-040g-md/fwdfast_rea/work/rootfs/nova/bin/net`
  （sha256 `fc7ab1e5a2ac23ad363a9239bd15ca71440932f12adda264653d894be9029c95`，1,846,012 B，ELF32 ARM EABI5，EXEC）
- 语料：`work/pseudocode_user/nova__bin__net/functions/`（7,669 函数，Ghidra 12.2）
- 前作：`wp12an_classb_userspace_reachability.md`（R3 首次发现位集）、`wp12ab_official_platform_extension.md`（族级 vtable）
- **方法约束（2026-12-03 用户指令，本文件已遵守）**：一切二进制结论以 **REA** 为主仪器；
  REA 证据 ID 见 §7；objdump/readelf 仅作交叉复核，逐条标注。

---

## §0 Mediatek（variant 0x0e/0x22/0x27/0x2d）完整位表

**类静态数组 = `{2, 6, 0x0e}`（3 个 dword，地址 0x1aef10）→ 运行时位集字 = `0x4044`**
（bit2 + bit6 + bit14）。以下 0..31 全表。“门”= 该位为 0 时的行为；“置位动作”= 该位为 1 时 net 实际做什么。
凡未追到确定语义者标 **UNKNOWN**，不做猜测。

| bit | 属性 / CLI 语义 | 位=0 时的错误串（.rodata 描述符） | 位=1 时的下游动作 | 消费者（函数@地址） | 证据级别 |
|---|---|---|---|---|---|
| 0 | `vlan-mode`（端口 +0x28） | `vlan mode not supported` (0x1a8704) | 放行；由 0x61da4 的寄存器块编程（该块另受 bit4 总闸） | 0x6c994@0x6c9b0；0x6bdec@0x6bf30（属性 id 6） | REA+指令 |
| 1 | `vlan-header`（端口 +0x34） | `vlan header mode not supported` (0x1a870c) | 同上（放行；属性 id 9） | 0x6c994@0x6c9d8；0x6bdec@0x6bf68 | REA+指令 |
| **2** | **`default-vlan-id`（端口 +0x38）** | `default vlan-id not supported` (0x1a8714) | **放行**；属性 id 10 上报；寄存器编程仍受 bit4 | 0x6c994@0x6c9fc；0x6bdec@0x6bfa0；0x5f4fc（id 2） | REA+指令 |
| 3 | `default-vlan-id=auto` 许可 | `default-vlan-id=auto not supported` (0x1a8764)（当 +0x38==-1 且 bit3=0） | 允许 auto；进入 PFC 分支判断 | 0x6c994@0x6cd44 | REA+指令 |
| **4** | **端口寄存器写入总闸**（20 个 GSW 寄存器） | 无错误串：直接跳过整段寄存器写（0x61f18 → LAB_0x61f24） | 执行 0x6110/0x6150-0x615C/0x4050-0x406C/0x6004/0x6100/0x6104/0x2020-0x2030/0x6140 的读改写（ioctl 0x89f8 读 / 0x89f9 写） | 0x61da4@0x61f18；另 0x62820@0x628bc、0x63e60@0x64950/0x64b14/0x647f8、0x826bc@0x82984 | REA+指令 |
| 5 | CPU 口流控 | 无（bit5=0 且 +0x64≠0 → 不调用） | 调族级 Ops `+0x14` = 0x8dc0c（Mediatek 打印 `setCpuFlowControl not implemented!`）；0x5f4fc 合成属性 id 7/8 | 0x61da4@0x61f38；0x5f4fc@0x5f774/0x5f790；0x63410 守卫 | REA+指令 |
| **6** | **`ingress-rate`/`egress-rate`（端口 +0x48/+0x4c、+0x50/+0x54；+0x98/+0x99 使能）** | `rate limiting not supported` (0x1a871c) | **放行**；校验后按端口 Ops `+0x10`（Mediatek=0x8e01c）逐端口下发；属性 id 0xb-0xe | 0x6c994@0x6ca20 与 @0x6cc9c；0x6bdec@0x6c040/0x6c098；0x3dc78；0x5f4fc | REA+指令 |
| 7 | 每队列限速（端口 +0x99..+0xa1 全零才允许） | `rate limiting not supported on queues` (0x1a8724) | 队列速率由端口 Ops `+0x0c`（Mediatek=0x8e80c→0x8e740，ioctl 0x89f2/0x89f3）下发；属性 id 0x20-0x27/0x28-0x2f | 0x6c994@0x6ca4c；0x6bdec@0x6c098 队列循环 | REA+指令 |
| 8 | `storm-rate`（+0xa8，broadcast/multicast/unknown-unicast） | `storm rate not supported` (0x1a872c) | 放行；属性 id 0x1d/0xf/0x10/0x11/0x12；寄存器编程仍受 bit4 | 0x6c994@0x6caa8；0x6bdec@0x6bfd8 | REA+指令 |
| 9 | 环回保护 / LP 规则 | 无错误串（bit9=0 时 0x60988 不建 LP 规则） | 0x60988 建 `SWITCHES: <sw>: add LP rule` 对象、挂 +0x118、触发 0x210e4；0x6896c 按 +0x58 汇总；0x6bdec 属性 id 10 | 0x60988@0x609c8；0x6896c@0x689d4；0x6bdec@0x6bf30 相邻 | 部分（0x60988 语义由日志串+结构推断） |
| 0x0a | MUSIC 端口 policers（仅 0x66f8c/0x66ff4 路径） | 无 | 调端口 Ops `+0x20` 重载 policers（仅 parent switch +0x168 存在时） | 0x66f8c@0x66fb0；0x66ff4@0x67010 | 指令级（MUSIC 专用） |
| 0x0b | ACL/规则端口集支持 | 无（0x6b9bc 组包时决定字段） | 0x6b9bc 以 +0x2c 的 u32 数组（id 0x1a）构造规则端口集，配合 bit12/13 传入 0x616e4 | 0x6b9bc@0x6babc | 指令级 |
| 0x0c | 端口隔离 / hw 规则 | 无 | 0x63e60 走 ioctl 0x600 分支做隔离表初始化；0x90574/0x90ad0/0x91484（AlleyCat 类 ACL/QoS）；0x6b9bc | 0x63e60@0x647f8；0x6b9bc@0x6ba24/0x6bacc | 指令级 |
| 0x0d | 规则附加标志（与 bit12 成对） | 无 | 0x6b9bc 传 0x616e4 的第 7 参；0x90574 等 | 0x6b9bc@0x6badc | 指令级 |
| **0x0e** | **端口镜像 source/target（交换机 +0x38/+0x3c）** | `port mirroring not supported` (0x1a8468，位=0 且 +0x38/+0x3c 非 0) | **放行**：校验 +0x38/+0x3c 属于本交换机（失败串 0x1a8470/0x1a8478/0x1a8480），并调族级 Ops `+0x34` = 0x8ebe4 → **ioctl 0x89f5**（本类唯一触内核的镜像通道） | 0x61da4@0x61dbc 与 @0x61f6c（该调用在 bit4 总闸之外） | REA+指令 |
| 0x0f | 端口镜像 egress target（+0x40）／`port mirror` 属性 | `port mirror not supported` (0x1a8734)；cpu 口变体 0x1a873c/0x1a8744/0x1a874c/0x1a8754 | 校验 +0x40 并镜像编程；属性 id 0x16/0x17/0x18 | 0x6c994@0x6cacc；0x61da4@0x61ea8；0x6bdec@0x6c12c | REA+指令 |
| 0x10 | rspan | `rspan is not supported` (0x1a8490)；cpu 口 `rspan is not supported on cpu port` (0x1a8498) | 调族级 Ops `+0x4c` = 0x8dc94（Mediatek 打印 `setRspan not implemented!`） | 0x61da4@0x61ec8 | REA+指令 |
| 0x11 | L3HW offloading | `L3HW Offloading not supported` (0x1a84a0) | 调族级 Ops `+0x38` = 0x8dc38（打印 `setL3hw not implemented!`）；0x605b4；属性 id 0x15 | 0x61da4@0x61ef8；0x6bdec@0x6c174；0x6a338（bit 0x16 相邻） | REA+指令 |
| 0x12 | 端口某布尔属性上报 | 无 | 0x65940 输出消息 id 100 / 0x67 与 0x6b | 0x65940@0x65958 | 指令级 |
| 0x13 | PFC / QoS HW offloading（+0xd8、+0x5f） | `PFC not supported on this port` (0x1a876c)；`QoS HW offloading not supported` (0x1a84a8) | 调族级 Ops `+0x3c` = 0x8dc64（打印 `setQoS not implemented!`）；属性 id 0x1b/0x1c/0x1f/0x19/0x1a | 0x6c994@0x6cd58；0x61da4@0x61f10 与 @0x620c8；0x6bdec@0x6c1ac | REA+指令 |
| 0x14 | 端口 VLAN/隔离附加判定 | 无 | 0x485cc（bit20 才继续）、0x17d134（AlleyCat/BobCat 类）、0x486b4 | 0x485cc@0x4867c；0x17d134@0x17d148 | 指令级 |
| 0x15 | 设备回调（+0x58 槽） | 无 | 0xd0c38 命中后调对象 vtable `+0x58` | 0xd0c38@0xd0c9c | 指令级 |
| 0x16 | 硬件 offload 端口标志 | 无（bit22=0 → 0x6a338 传 0） | 0x6a338 调 0x2c724(dev,1) 置 dev flag 0x100000；0x5e954 跳过遍历；0x485cc | 0x6a338@0x6a3a4；0x5e954@0x5e980；0x485cc@0x486a8 | REA+指令 |
| 0x17 | 规则/速率属性 id 0x17 | 无 | 0x70240 取属性 0x17（位集由 switch 字段拷贝构造）；0x17efd0/0x175ef4（AlleyCat 速率） | 0x70240@0x705b8；0x17efd0@0x17f1f0 | 指令级 |
| 0x18-0x1f | **UNKNOWN（无任何类授予）** | — | — | 无消费者被观察到 | REA xref 全表：无 |

**Mediatek 实际效果（位集 {2,6,14} ⇒ 字 0x4044）：**
- 放行：`default-vlan-id`、`ingress-rate`/`egress-rate`、端口镜像 source/target（并发 ioctl 0x89f5）。
- 拒绝：`storm-rate`(8)、每队列限速(7)、`vlan-mode`(0)、`vlan-header`(1)、`default-vlan-id=auto`(3)、`port mirror` 属性(0xf)、rspan(0x10)、L3HW(0x11)、QoS HW(0x13)。
- **整段 20 寄存器写入永不执行**（bit4=0）——即使 bit2/6/14 放行，VLAN 表/PVID/镜像寄存器仍到不了芯片；镜像只能走 0x89f5。
- 预测（可上板复核）：net 启动日志应有 `Switch capabilities:` 后跟单词 **0x4044（十进制 16452）**。

---

## §1 位集的布局、范围与运行期权限

### 1.1 静态数组（0x1aef10）——是“位号数组”，不是位图字

REA 原始字节（REA `read-bytes` 证据 `ev_b0baa493…`，地址 0x1aeea0 长 0x160；与 objdump 侧一致）：

```
0x1aeeb0: 0017dc78 00182614 00181fd0 0018096c
0x1aeec0: 00000005 00000006 0000000d 0000000f   <- Amth61  {5,6,0xd,0xf}
0x1aeed0: 00000000 00000001 00000002 00000005   <- S17     {0,1,2,5,...}
0x1aeee0: 0000000e 00000006 ...                  <- S17 尾 {0xe,6}
0x1aeef0: 00000009 0000000e 0000000c 00000002   <- 跨 Music/...
0x1aef00: 00000004 00000002 0000000e 00000006   <- ICPlus175D 数组起于 0x1aef04 = {2,0xe,6}
0x1aef10: 00000002 00000006 0000000e 00000002   <- Mediatek {2,6,0xe}，随后 0x1aef1c 起 Realtek {2,0xe,6}
```

- **精确范围**：3 个 dword = **12 字节，0x1aef10–0x1aef1b**。上一对象 0x1aef04（ICPlus175D 数组，3 词），
  下一对象 **0x1aef1c（Realtek 数组，3 词）**；它不是 u32 位图，也不是 struct，就是 `const u32[3]` 位号列表。
- 段与权限（REA `inspect` 证据 `ev_0e150829…` + readelf 复核）：`.rodata` 0x186848–0x1c5018，
  位于**第一个 LOAD 段 0x10000–0x1d06e4，权限 `R E`（只读可执行）**；`.data.rel.ro`/`.data` 在第二个 `RW` 段。
- 重定位：`.rel.dyn` 仅 9 条（全部 .data.rel.ro/.data 的 R_ARM_COPY），**0x1aef10 无任何重定位**。
  ⇒ 运行期只读；任何“改位集”都必须改 ELF 文件或其内存映像 = 用户 2026-12-03 明令禁止的红线。
- 字节模式 `02 00 00 00 06 00 00 00 0e 00 00 00` 全镜像仅两处：0x1aef10（Mediatek）与 0x1aef1c（Realtek）——
  即“Mediatek 与 Realtek 能力集完全相同”的字节级证据。

### 1.2 运行期位集（switch 对象 +0x28/+0x2c）

`FUN_00091844(out, array, n)`（REA 反编译 `ev_cb805317…` + 指令 `ev_9bb69900…`）：

```
*out = 0x20;  out[1] = 0;                 // 容量 32 位；字内联在 out+4
if (n != 0) { ... for each e in array: FUN_0002c200(out, e); }
```

`FUN_0002c200`/`FUN_0002c0dc`（REA `ev_f648afd8…` 为位测试；同族 set 逻辑 objdump 复核）：
容量 32 < 0x21 ⇒ 存储内联，字位于 **out+4**。故 `FUN_0002c244`/`FUN_00063290` 把
`{cap=0x20, word}` 拷进 switch 对象：**cap 在 +0x28，32 位字在 +0x2c**。
Mediatek 运行时字 = `1<<2 | 1<<6 | 1<<0x0e` = **0x4044**。

### 1.3 测试原语

`FUN_000481e0(bitset,bit)`（REA `ev_f648afd8…`）：`bit < cap` 才测，取 `word[bit>>5] & (1<<(bit&31))`。
`FUN_00061190(port,bit)`（REA `ev_00b4fd63…`）：`port->+0x104`（父 switch）非空 → `FUN_000481e0(sw+0x28,bit)`；
无父交换机一律返回 0。

---

## §2 全部读取者（谁读 0x1aef10 / 谁读运行时位集）

### 2.1 读 0x1aef10 本体（.rodata 静态数组）

REA `xrefs --address 0x1aef10` → **只有 `0x919d0`、`0x919dc`**（即 FUN_000919c4 的 `ldr` 与 `ldm`）。
全镜像 dword 扫描（objdump 交叉复核）同样只有字面量池 0x919f0 一处。
⇒ **静态数组的唯一读者是 wirer FUN_000919c4**；其他任何代码都读不到它。

### 2.2 读运行时位集（switch+0x28 / port→parent）

按调用点数排序（`bl 0x481e0` 共 74 处、`bl 0x61190` 共 11 处；逐点归属见 §7 指令映射）：

| 读取者 | 位置 | 用的位 |
|---|---|---|
| FUN_0006c994 端口 set 校验器（handler 0x37 vtable +0xec） | @0x6c9b0/0x6c9d8/0x6c9fc/0x6ca20/0x6ca4c/0x6caa8/0x6cacc/0x6cc9c/0x6cd44/0x6cd58 | 0,1,2,6,7,8,0xf,3,0x13 |
| FUN_00061da4 交换机 doSet（寄存器块） | @0x61dbc/0x61ea8/0x61ec8/0x61ef8/0x61f18/0x61f38/0x61f6c/0x61f80/0x61fac/0x61fe0/0x61ffc/0x620c8 | 0xe,0xf,0x10,0x11,4,5,0x13 |
| FUN_0006bdec 端口 get/属性枚举 | @0x6bf30…0x6c6d8 | 0,1,2,8,6,7,0xf,0x11,0x13,0x14,0x16 等 |
| FUN_00063088 端口挂接 | @0x631a0 | 0x11 |
| FUN_00062820 doSet 包装 | @0x628bc/0x628e0 | 4,0x11 |
| FUN_00063e60 交换机变更 | @0x647f8/0x64950/0x64b14 等 | 0xc,4 |
| FUN_0005f4fc / FUN_0006bdec 邻域属性合成 | @0x5f774 等 | 5,0x13 |
| 其余 30+ 点（0x48220,0x485cc,0x486b4,0x5e954,0x605b4,0x6070c,0x60774,0x60988,0x63410,0x65940,0x66f8c,0x66ff4,0x6896c,0x6a338,0x6b9bc,0x70240,0x826bc,0x90574,0x90ad0,0x91484,0xd0c38,0xd72e4,0x16cac0,0x176080,0x17d134,0x17efd0,0x17f21c,0x18029c,0x180c18） | 见 §0 表 | 见 §0 表 |

---

## §3 跨类差分（谁被“政策”拒绝）

各族 wirer 及其静态数组（literal 池地址→数组地址逐条验证；数组内容 REA read-bytes）：

| Ops 类 | variant | wirer | 数组 | 位数 | 位集 |
|---|---|---|---|---|---|
| Mediatek | 0x0e/0x22/0x27/0x2d | 0x919c4 | 0x1aef10 | 3 | **{2,6,14}** |
| Realtek | 0x0f | 0x919f4 | 0x1aef1c | 3 | {2,6,14} |
| ICPlus175D | 3 | 0x91994 | 0x1aef04 | 3 | {2,6,14} |
| ICPlus175C178C | 1,2 | 0x9195c（栈上内联） | — | 1 | {6} |
| Music | 9,0xb,0xc | 0x9192c | 0x1aeefc | 2 | {2,4} |
| S16 | 4,5 | 0x91a24 | 0x1aef28 | 7 | {0,1,2,5,6,9,14} |
| S17 | 6,8 | 0x918cc | 0x1aeed0 | 6 | {0,1,2,5,6,14} |
| S27 | 7,0xa,0xd | 0x91a54 | 0x1aef44 | 8 | {0,1,2,3,5,6,9,14} |
| S27New | 0x2c | 0x918fc | 0x1aeee8 | 5 | {5,6,9,12,14} |
| PPE | 0x16,0x29 | 0x91a88 | 0x1aef64 | 3 | {2,9,14} |
| Amth61 | 0x1e,0x23 | 0x9189c | 0x1aeec0 | 4 | {5,6,13,15} |
| Amth63 | 0x1c,0x21 | 0x177850 | 0x1c4654 | 5 | {5,6,9,13,15} |
| AlleyCat3 | 0x10,0x1a,0x1b,0x1f,0x2e | 0x177820 | 0x1c461c | 14 | {6,7,8,9,10,11,12,13,14,15,16,17,19,23} |
| BobCat2 | 0x11-0x15,0x17,0x19,0x1d,0x20 | 0x177880 | 0x1c4668 | 17 | {6..0x13,0x15,0x16,0x17} |
| Cpss | 0x24,0x25,0x26,0x28,0x2a,0x2b,0x2f,0x30,0x31 | 0x184044 | 0x1c4c84 | 15 | {6,7,8,9,11,12,13,14,15,16,17,19,20,21,22} |
| 通用兜底 | 其它/0x18 | 0x8d5ec | — | 0 | {}（仅 cap=0x20） |

**并集 = bit 0..23**；**bit 24..31 任何类都不授予**（无消费者，属模型外）。
**Mediatek 相对并集缺少 21 位**：`{0,1,3,4,5,7,8,9,10,11,12,13,15,16,17,18,19,20,21,22,23}`。

关键结论：
1. **“Mediatek 被拒”不是对 Mediatek 的单独政策**：它与 Realtek、ICPlus175D **逐位相同**（{2,6,14}），
   是 net 对“低端 5 口交换”这一类的最小能力集。
2. 若把 net 视为策略执行点，**能力由 variant 决定**：variant 经 ioctl **0x89F1** 从内核读入
   （FUN_00063410@0x63608/0x63ae8/0x63b2c…），随后 FUN_000927ec 选 Ops 类、FUN_000919c4 装位集。
   因此“让 net 授予某能力”在**不改 ELF**前提下的唯一官方途径，是让内核上报一个**其类位集包含该位**的 variant
   （例：bit8 风暴抑制只在 AlleyCat3/BobCat2/Cpss 有），代价是 net 随之改用该类的整套 Ops 契约。
3. `port+0xec` 处的**另一个** 32 位位集（cap=32，字在 +0xf0，见 FUN_00063d38@0x63da0）是“每端口特性位”，
   与类能力位集**无关**；FUN_0006bdec 用它枚举 0x5e..0x8d 段属性。不要混淆。

---

## §4 wirer 语义（`mov r3,#3` 到底控制什么）

- `FUN_000919c4`（REA 反编译 `ev_e210696f…` + 指令 `ev_30293aea…`）：
  ```
  0x919cc ldr r3,[0x919f0]   ; = 0x001aef10（字面量，objdump 复核）
  0x919d0 str r3,[sp]
  0x919d4 mov r3,#3          ; <- 数组元素个数 n
  0x919d8 str r3,[sp,#4]
  0x919dc ldmia sp,{r1,r2}   ; r1=array, r2=n
  0x919e0 bl 0x91844         ; 建 32 位位集
  ```
  ⇒ **r3 只是静态数组的元素个数**（不是位图字、不是容量）。容量恒为 0x20，由 FUN_00091844 写死。
- **同一 wirer 只配置这一个向量**：函数体内无第二个数组、无第二个 out 参数、无其他全局写。
  11 个类 wirer 各引用 0x1aeee0–0x1aef6c 区间内的一个数组；另有 4 个**未入 Ghidra 索引**的共享数组构造器
  （objdump 找到：0x177820/0x177880/0x177850/0x184044，分别对应 AlleyCat3/BobCat2/Amth63/Cpss 的
  数组 0x1c461c/0x1c4668/0x1c4654/0x1c4c84）。**没有第二套“属性族”能力向量。**
- **按类还是按实例**：数组按**类**静态编译；位集在 `FUN_00063290`（交换机对象构造/换型）里**按实例**拷贝进
  switch+0x28/+0x2c，此后可被运行期代码读（heap）。同一 variant 不存在第二条件选择不同数组
  （REA xref 每个数组仅一个 literal 站点）。
- 触发链：`FUN_00063410`（ioctl 0x89F0/0x89F1 读到 variant）→ `FUN_00063290` → `FUN_000927ec`（选类）→
  Ops vtable `+0x08`（wirer）→ `FUN_00091844` → 拷入 switch 对象。日志打印由 `FUN_00063290@0x63340` 完成。

---

## §5 仍未确定 / 如何静态确定

| 编号 | 未确定项 | 建议静态手段 |
|---|---|---|
| U-1 | bit 9/0xa/0x12/0x14/0x15/0x17 的**精确属性名**（现仅由消息 id 与相邻字段推断） | 用 .mem 描述符表（`mem_evidence/09,10`）把 net 的 u32 id 与 CLI 属性名对齐；或对 handler 0x37 对象的 `+0x8` 描述符向量逐条 dump |
| U-2 | bit 0x12（0x65940）输出 id 100/0x67 的语义 | 追 0x65940 在 vtable 0x1a83ec 的注册者（0x5e944 thunk），确认其对象类型后对照 .mem |
| U-3 | bit 0x14/0x15 在 0x485cc/0xd0c38 的最终效果 | 对 0x2c724（dev flag setter）与 0x485cc 调用者的对象类型做类型恢复（REA `inspect-native-data-type`） |
| U-4 | 61da4 中 `param_3` 对象身份（本文件判定为 **switch 对象**：+0x28 为 cap=32 的位集、+0x38/+0x3c 为镜像端口、+0x11c/+0x124 为端口表；与 0x130 端口记录区分） | REA `inspect-native-data-type --address` 对 0x6ac 对象做字段类型确认；或对 FUN_00061270（switch ctor，malloc 0x6ac）做 API 边界恢复 |
| U-5 | bit 24..31 是否存在于其他 net 构建（不同型号） | 对其它 RouterOS 型号的 net 做同一 read-bytes 扫描；本镜像内确定为空 |

---

## §6 合规边界（2026-12-03 用户指令：官方 ELF 禁止任何修改，含运行期内存补丁）

- **位集来源在 net 自己的 `.rodata`（只读 LOAD 段，无重定位）**；运行期副本在 net 堆上的 switch 对象里。
  改任一处都属“修改官方 ELF / 运行期内存补丁”，**明令禁止**。
- 因此：**任何被 `bit ∉ {2,6,14}` 拒绝的属性，在现行规则下 INFEASIBLE**——
  改 `.mem`（S-8）只影响菜单可见性，net 侧校验器仍会拒绝；S-9 后端模块也无法让 net 发它本来不发起的 ioctl。
  逐包判定（沿用 wp12an 的 C17–C25 编号）：
  - C17 风暴抑制（bit 8）、C20 DSCP（无对应属性）、C21 leaky VLAN（无）、C22 每队列整形（bit 7）、
    C23 EEE（不存在）、C24 环路检测（net 不碰交换机）、C25 802.1x（net 不碰交换机）：
    **INFEASIBLE under the no-ELF-change rule；若强行支持需改 net 的 .rodata 位集或其在堆上的副本**（=红线）。
  - C19 LAG：**REACHABLE-TODAY**（经 `/interface/bonding`，与位集无关）。
  - `ingress-rate`/`egress-rate`（bit 6）、`default-vlan-id`（bit 2）、镜像 source/target（bit 0xe→ioctl 0x89f5）：
    net 会签发；受 bit4 限制，**寄存器块仍不执行**，故“CLI 接受”≠“芯片生效”，
    需要后端从 0x89f5（镜像）或另行约定的内核通道落地。
- **唯一不碰 ELF 的政策途径**：让内核把 variant 报成其类位集含目标位的型号（如 AlleyCat3/BobCat2/Cpss 含 bit8），
  由 net 主动授权；但这会把 net 切换到该类的整套 Ops 契约（不同 ioctl/寄存器模型），
  属于架构级取舍，须设计代理裁定（不在本波结论内）。

---

## §7 证据与 REA 复现

REA 环境（服务器）：`GHIDRA_INSTALL_DIR=/home/free/xg-040g-md/fwdfast_rea/tools/ghidra_tmp/ghidra_12.2_PUBLIC`，
`JAVA_HOME=.../tools/jdk25`，node 用 `.../tools/node/bin/node`（v26；系统 v18 会因 import assertion 失败）。
快照：`/tmp/r6/net.rea.snapshot.json`。

| 结论 | REA 操作 | 证据 ID | 交叉复核 |
|---|---|---|---|
| 二进制身份、段布局、.rodata 位于 R E 段 | `inspect` | ev_0e150829ddc7fb23a85a228550bc3bd01bb562540f562ed7f394c9a961ae81be | readelf -lW/-SW（标注：复核） |
| 0x1aeea0–0x1affff 原始字节（位号数组逐个可见） | `read-bytes` | ev_b0baa493e66ee7f8a80366313ba0f6ed1d3c2b95c88b94658b201cc025a87e22 | python 直读文件（复核） |
| 0x1aef10 的唯一读者 = 0x919c4 | `xrefs` | 输出 `["0x919d0","0x919dc"]`（首轮后台文件被覆盖，二次重跑同值） | dword 全扫（复核） |
| wirer 反编译 | `decompile --procedure 0x919c4` | ev_e210696f7dabde4f41446192c42de347d55f1a12dacebfdad72cdf1303d07bb5 | — |
| wirer 指令（证明 r3=3 为元素数） | `instructions --procedure 0x919c4` | ev_30293aeae3833146f30a2f69820e2d6c982e4aca4d006e5bbfb44bdcdcc60167 | objdump（复核） |
| 位集构造器 | `decompile --procedure 0x91844` | ev_cb805317720d8a1f6d44785655cb5633b46a736d0957d46895c4a4fb98e69c1e | objdump（复核） |
| 位集构造器指令 | `instructions --procedure 0x91844` | ev_9bb69900bcd400637a90bea848512546474c0a18ce44ff0f7bf613f8fe649205 | — |
| 位测试原语 | `decompile --procedure 0x481e0` | ev_f648afd8a33293c55106ee72d00fd785f6477e3973ca19b3834d9f6ace0b3e00 | objdump（复核） |
| port→switch 转发 | `decompile --procedure 0x61190` | ev_00b4fd634ade3565c7c115bd12acdaa178ff31b95cf533dceea79d271aafa0c7 | objdump（复核） |
| 端口 set 校验器（bit↔属性↔错误串） | `decompile --procedure 0x6c994` | ev_ac4e146a4d2a668e3c78b0f3a05bd438a3ed126278cba7f5ec64fbb1ba14106d | 错误串描述符 python 解码（数据，复核） |
| 交换机 doSet（bit4 总闸、bit0xe 镜像 0x89f5、20 寄存器块） | `decompile --procedure 0x61da4` | ev_f384d3499f13ec085a78b6614a568b5f599e1e68ae767034f0bb12e6883a8918 | objdump 指令（复核） |
| 端口挂接（置 +0x104，读 bit0x11） | `decompile --procedure 0x63088` | ev_ca00c2120dabb769c855a36a616bb8ec2fba1e36a9d4ace47de9b595ba24eb4c | — |
| Mediatek 族级 vtable 的引用点（+0x08 = wirer） | `xrefs --address 0x1af1a0` | ev_fff97b3dbfe5ea9b3059c497e63fc54b2cd40e3da5e34d172f059e774654fd85 | — |
| 校验器槽（0x1a1ef0+0xec）无静态 xref（vtable 动态安装） | `xrefs --address 0x1a1fdc` | ev_e13a278b164bc067ad60a77c1fd9ebf87978ee1e219f6e526c19fcd824001982 | main 0x25be0 指令（复核） |

注：`xrefs` 对数据地址只报**代码引用点**（0x919d0/0x919dc 即 wirer 内两条指令），不报字面量池本身；
这与“literal 池 0x919f0 唯一”一致。REA 的 `read-bytes` 返回的 0x1aeea0 起 352 字节与文件直读逐字节相同。

**REA 未索引函数声明**：`FUN_0005fe5c`（端口/对象拷贝构造器，objdump 发现起点 0x5fe5c，vtable 0x1a1608/0x1a1718 引用）
与 `FUN_00067b94`（0x130 对象拷贝构造器）**不在** `decompile-index.json` 的 7,669 函数内（索引缺失）。
其位集语义（`FUN_0005fe14` 拷贝 +0x28 位集）经 `decompile-index` 内 0x5fe14 的调用点（0x5fec4/0x67cf4）与 objdump
指令确认；**标注为 objdump-only，未 REA 反编译**。
另：`FUN_000919c4`、`FUN_00091844`、`FUN_0006c994`、`FUN_00061da4`、`FUN_00063088`、`FUN_000481e0`、`FUN_00061190`
均同时具备 REA 反编译（`ev_*`）与 REA 指令（`ev_*`），无索引缺失。
