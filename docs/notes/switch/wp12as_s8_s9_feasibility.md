# WP12AS — C17/C18/C20–C25 的 S-8 / S-9 可行性裁定（只读研究波）

- 角色：子代理 R8（只读；零构建、零上板、零 git、未修改任何既有文件）
- 日期：2026-12-03
- 平台：Nokia XG-040G-MD（Airoha EN7581），官方 RouterOS 7.26beta7 用户态 + 我方 6.18.60 内核
- 输入（只读）：
  - `work/rootfs/nova/bin/net`（1,846,012 B）、`bridge2`、`dot1x`（原始指令流 + Ghidra 伪代码）
  - `work/rootfs/nova/lib/console/1073741824.mem`（sha256 `77810ccc…f7e2`，2,162,712 B，未修改）
  - `$R/switch/switch_port.c`（冻结核心，只读）
  - `$S/switch/wp12t_console_mem_structure.md`、`wp12w_music_handler_gate_and_mem_mount.md`、
    `wp12an_classb_userspace_reachability.md`、`wp12ai_classb_s1_design.md`、`wp12al_sub0_contract_facts.md`
  - `$S/AGENT_RULES.md` §S-8/§S-9、PON R1
- 约束（用户 2026-12-03 追加，优先于本波其它口径）：
  **官方 RouterOS ELF 一律不得修改——磁盘不行，运行期内存补丁也不行。**
  任何 `.mem` 编辑与 S-9 provider 都不得以“改 net 的代码或其 .rodata”为实现手段
  （含运行期翻转 capability 位图）。本报告按此红线重写裁定。

---

## §0 逐包可行性表（唯一必读）

| 包 | 用户目标（真机硬件生效的 CLI 命令） | 裁定 | 机制 | 会破坏什么 | 成本 |
|---|---|---|---|---|---|
| **C17** 风暴抑制 BSR/EXT | `switch/port set storm-rate=` | **(v) 无解（现行规则）** | 无。net 校验器先拒（位 8），且**全库无任何 Ops 类含位 8** | 无需破坏；但也无收益 | 0（不做）；若解禁见 §6 |
| **C18** IGMP/MLD 硬件 snooping | 让 ISC/IMC/PIC 编程 | **(v) 无解（硬件引擎）**；软件 snooping 今天可用 | 无。net 对 ISC/IMC/PIC **零写点**；bridge2 走 netlink 软件表 | 若强做会与 bridge2 真源冲突 | 0；软件路径成本 0（已可用） |
| **C20** DSCP→优先级 PIM | `dscp-qos-map`/`qos/map` | **(v) 无解（native）** | 无。菜单在 S2/S3 未挂载；net 的 PIM 写点仅 variant 4/5/6/8 | — | 0 |
| **C21** Leaky VLAN PVC.LKYV | `port-leakage` | **(v) 无解** | 无。net 对 `0x2010`(PVC) **零写点** | — | 0 |
| **C22** 每队列 max-min 整形 MMSCR | `shaper`/`qos/tx-manager/queue` | **(v) 无解（每队列）**；端口级整形 C2 已交付可达 | 无。位 7 不在任何 Ops 类；MMSCR 零写点 | — | 0 |
| **C23** EEE / LPI PMEEECR | （无属性名） | **(v) 无解，且无着力点** | 无。全 `.mem` 无 eee/lpi 名字；net 的 0x3004 是队列映射且写点不可达 | — | 0 |
| **C24** 环路检测 LPDET | `loop-protect` 的硬件版 | **(v) 无解（硬件引擎）**；软件 loop-protect 今天可用 | 无。net 用 raw socket EtherType 0x0390，不碰 0x30C0–0x30D0 | — | 0 |
| **C25** 802.1x PSC/VTC 硬件锁 | `dot1x` 的硬件锁版 | **(v) 无解（硬件锁）**；dot1x 软件 VLAN 版今天可用 | 无。dot1x 只发 `0x89FA`，不写 PSC/VTC | 强做会与 dot1x 的 bridge VLAN 操作打架 | 0 |

**计数：achievable (i)/(ii)/(iii)/(iv) = 0；INFEASIBLE (v) = 8。**

> **一句话**：八个包被挡在 **net 的“命令级”校验**里——既不是菜单层，也不是 ioctl 层。
> 校验发生在 net 已解析完命令、尚未签发任何 ioctl 之前；而它查的那张位图在 net 的
> `.rodata`，`.mem` 改不到、内核也写不进。唯一“理论上”能绕开 net 的用户态路径是
> 把消息交给**我们自己的守护进程**，但那要求给 libumsg 的 PRinf/HDinf 表打运行期补丁
> ——按 2026-12-03 的红线，这同样属于“运行期改官方 ELF”，一并禁止。故八包全为 (v)。

---

## §1 位图闸口在哪一层：菜单 / 命令 / ioctl？

### 1.1 结论：**命令级（command level）**，且发生在任何 ioctl 之前

不是菜单层（parser 完全不看位图），也不是 ioctl 层（内核根本收不到请求）。
它发生在 **net 处理“set/add”命令的服务端校验器**里，位于“参数已解析、寄存器路径尚未进入”之间。

### 1.2 指令级证据链（C17 为例，其余同构）

**(1) 位图来源 = 按 Ops 类硬编码的 `.rodata` 数组**

```
net 0x919c4  (MediatekSwitchOps vtable +0x08)
  0x919cc  ldr r3,[pc,#28]   -> 0x919f0 -> 0x001aef10   ; 静态数组
  0x919d4  mov r3,#3                                    ; 元素个数 = 3
  0x919e0  bl  0x91844                                  ; 建位集
net 0x91844: *out = 0x20; out[1] = 0; 逐元素置位
```

`.rodata` 原始转储（`0x1aeec0–0x1aef6c`，逐 dword）：

| Ops 类 | variant | 数组 | 位集 | 含位 7？ | 含位 8？ |
|---|---|---|---|---|---|
| S27 | 7/0xa/0xd | `0x1aeec0` | {5,6,13,15} | 否 | 否 |
| ? | — | `0x1aeed0` | {0,1,2,5,14,6} | 否 | 否 |
| ? | — | `0x1aeee8` | {5,6,9,14,12} | 否 | 否 |
| **Music** | 9/0xb/0xc | `0x1aeefc` | **{2,4}** | 否 | 否 |
| Realtek/ICPlus175D | 0xf/3 | `0x1aef04` | {2,14,6} | 否 | 否 |
| **Mediatek** | **0x0e/0x22/0x27/0x2d** | **`0x1aef10`** | **{2,6,14}** | 否 | 否 |
| S27New | 0x2c | `0x1aef1c` | {2,6,14} | 否 | 否 |
| S16 | 4/5 | `0x1aef28` | {0,1,2,5,9,14,6} | 否 | 否 |
| S17 | 6/8 | `0x1aef44` | {0,1,2,3,5,9,14,6} | 否 | 否 |
| PPE | 0x16/0x29 | `0x1aef64` | {2,9,14} | 否 | 否 |

> **关键事实：整个 net 里没有任何 Ops 类的位图包含位 7 或位 8。**
> 因此即便换 variant、换 Ops 类，也永远不会放行“每队列限速”（位 7）与
> “storm-rate”（位 8）。这条把“改内核 variant 借别的类”这条路彻底封死。

**(2) 位测试**

```
net 0x61190  FUN_00061190(port, bit)
  ldr r0,[r0,#0x104]    ; port->switch
  cmp r0,#0 ; bxeq lr   ; 无父交换机 -> 0
  add r0,r0,#0x28
  b   0x481e0           ; 位图 test：cap 比较、and 1<<bit
```

**(3) 校验器在命令路径上，早于 ioctl**

`FUN_0006c994`（`/interface/ethernet/switch/port set` 的服务端校验器）指令流：

```
6c9b0  bl 0x61190 (bit 0)   6c9bc  ldr r3,[r4,#0x28] ...
6c9d8  bl 0x61190 (bit 1)
6c9fc  bl 0x61190 (bit 2)
6ca20  bl 0x61190 (bit 6)
6ca4c  bl 0x61190 (bit 7)
6caa8  bl 0x61190 (bit 8)   <-- storm-rate
6caac  cmp r0,#0
6cab0  bne 6cac4            ; 有位 -> 放行
6cab4  ldr r2,[r6,#0xa8]    ; 新值
6cab8  ldr r3,[r4,#0xa8]    ; 旧值
6cabc  cmp r2,r3
6cac0  bne 6cb10            ; 变了 -> 取错误串
6cb10  ldr r3,[pc] -> "storm rate not supported"
6ca78  bl nv::failedMsg(...)
6ca84  b 6cbf8              ; 直接返回，函数结束
```

`0x6c994` 的**整个函数体里没有一次** `FUN_000603d4`（0x89F9 写）、`FUN_00060384`
（0x89F8 读）或 `nv::ifreqDataIoctl` 调用。即：**位图拒绝发生在任何 ioctl 签发之前。**

**(4) 校验器如何被调到**

handler `0x37` 的对象 vtable = `0x1a1ef0`（`net 0x25be0` 写入 + `FUN_00067e64` 安装），
`0x1a1ef0 + 0xec = 0x1a1fdc -> 0x6c994`。即校验器挂在 handler 对象的 `+0xec` 槽。
（**保留项 N-5**：`+0xec` 由 `nv::Handler` 通用 set 分发调用这一步，仍未逐指令追到分发器；
旁证是板级 `port set default-vlan-id` 成功、`storm-rate` 的位 8 与失败串一致。）

### 1.3 因此三层的实际分工

| 层 | 是否查位图 | 证据 |
|---|---|---|
| 菜单/parser 层（`parser` 二进制） | **不查** | parser 中 0 个对 net `.rodata` 的引用；Lever B 实测 18 个 Music 菜单全部挂载成功 |
| **命令层（net 的 set/add 校验器）** | **查** | `0x6c994` 指令流；失败串 `storm rate not supported` 在 `.rodata` `0x18b80c` |
| ioctl 签发层（`FUN_000603d4`/`0x29d90`） | 不查（但已到不了） | 内核 `switch_port.c:1806` 只在 `type->ioctl` 非 NULL 时进入 |

> **对问题的直接回答**：位图既不在菜单层，也不在 ioctl 层，而在 **net 的命令校验器**
> ——即“命令级”。所以“把菜单挂出来”对八个包**毫无帮助**：菜单能出现，命令仍会在
> net 内部被拒。wp12w 的 Lever B 实测正好印证：菜单出现、`acl add` 返回
> `no such switch`（更下游的失败），而 S1 的 `storm-rate` 会在更早的位图处被拒。

---

## §2 `.mem` 编辑的能力边界

### 2.1 位图改不到——这是硬结论

- 位图是 net `.rodata` 的静态数组（`0x1aeec0–0x1aef6c`），**只读**；`.mem` 是另一个
  地址空间（`0x40000000` 起）的数据文件，二者没有任何指针关联。
- `.mem` 里没有任何字段能“选中 Ops 类”：Ops 类由 `variant` 决定，而 `variant` 来自
  **内核回包** `ioctl(0x89F0)`：
  ```
  net 0x63410: FUN_00029dd4(&local_80, name, 0x89f0); FUN_00063290(obj, local_80)
  ```
  `FUN_00063290` 用该值调 `FUN_000927ec`（Ops 工厂），再用类 vtable `+0x08` 建位图。
  `.mem` 的 `switch-config` 记录**不参与**这条链。
- 对照：`.mem` 能改的是“菜单是否挂载”（父向量顺序 + `flags&0x8000` 容器位 +
  `+0x70` 的 `0xffff<handler><program>` 标记），wp12t §4 已证，wp12w 已实测。

### 2.2 `.mem` 能做到什么、不能做到什么

| 能力 | 能否 | 依据 |
|---|---|---|
| 让 S2/S3 的 Music 菜单出现 | **能** | wp12t Lever A/B；wp12w QEMU 18/18 |
| 让命令被 net 的 handler 处理 | **能**（handler 无条件注册） | `FUN_00084c80` 20 条 addHandler，零分支；main `0x25c70` 唯一调用点 |
| 绕过 net 的 capability 位图 | **不能** | §1；位图在命令校验器里，与菜单无关 |
| 改变 Ops 类 / variant | **不能** | variant 来自内核 `0x89F0` |
| 让消息投递给**非官方**程序 | **不能** | `+0x70` 的 program 号必须在 PRinf 中已注册；注册表在 libumsg 的 `.rodata` |

> 结论：**S-8 单独无法让八个包中任何一个真正驱动硬件。** 它的上限是“菜单出现 +
> 命令被拒”。这与 wp12an 的判定一致，本波用指令级证据把它钉死到“命令级”。

---

## §3 S-9 provider 的能力边界（在“不改官方 ELF”红线之下）

### 3.1 三个必要条件，缺一不可

要让“用户敲一条 CLI 命令 → 硬件生效”，必须同时满足：

1. **菜单**：console 里有这条命令（数据层）；
2. **投递**：这条命令的消息能被送到**执行者**；
3. **执行**：执行者能签发内核已定义、且后端已实现的 ioctl。

按红线，第 2 步是死结：

- 官方 console 的消息路由键是 `0xffff<handler><program>`（`.mem` 记录 `+0x70`）。
  `program` 必须在 loader/mproxy 的 **PRinf 表**里已注册，而 PRinf 在 `libumsg.so`
  的 `.rodata`。**新增一个 program（我们的 provider）= 运行期改 libumsg 的 .rodata
  = 改官方 ELF**，红线明令禁止。
- 于是只剩“投给已注册的官方 program”。而所有已注册 program 的行为都是官方写死的：
  - `net`（program 0x14）：走 §1 的命令校验器；
  - `bridge2`：走 netlink/软件表；
  - `dot1x`：走 miscdev + bridge VLAN；
  - 其余同理。

### 3.2 逐包：阻塞类型是 (a) 还是 (b)？

按协调者定义：(a)=net 根本不签 ioctl；(b)=net 会签、内核返回 -EINVAL。**只有 (b) 可在内核侧修。**

| 包 | 类型 | 依据 |
|---|---|---|
| C17 | **(a)** | 位 8 拒绝早于 ioctl；且 net 的 `0x2030` 写点在 `FUN_00061da4`，被位 4 闸死（Mediatek 位集无 4） |
| C18 | **(a)** | `0x89F9` 全量写点清单无 `0x18/0x1C/0xD0/0xD4/0x2008`；IGMP 卸载走 bridge2 netlink |
| C20 | **(a)** | PIM `0x50/0x54/0x58` 写点被 variant 门控（仅 4/5/6/8）；本板 0x27 不进该支 |
| C21 | **(a)** | `0x89F9` 写点清单无 `0x2010`（PVC） |
| C22 | **(a)** | MMSCR（`0x1000+…`）零写点；位 7 不在任何类 |
| C23 | **(a)** | 无属性名；`0x3004` 写点本身不可达（`0x71f04` 无已知可达调用者） |
| C24 | **(a)** | `0x30B0–0x30D0` 零写点；官方 loop-protect 是 raw socket |
| C25 | **(a)** | dot1x 只发 `0x89FA`；`0x89F9` 清单无 `0x14`(VTC)/PSC |

**结论：八个全部是 (a)。没有一个属于“内核返回 -EINVAL 可以修”的 (b)。**
这正是红线的杀伤点：修 (b) 是合法内核工作，修 (a) 必须改 net 的行为。

### 3.3 那 `+0x198` 后端槽还值不值得做？

**值，但归属必须改写。** `switch_port.c:1806-1813` 的 `0x89FE sub 0 → type->ioctl(+0x198)`
是官方定义的既有契约；填它不违反红线（内核是我们自己的）。但按 §3.2，**没有任何官方
用户态会发 sub 0**（wp12al 已证：14 个可定值站点无 0；唯一运行期计算点 bridge2 `0x28748`
的 `5 - *(u8*)(obj+12)` 值域含 0，但那是 VLAN 相关状态，不是用户可配的命令，且
`a4/a5` 是栈垃圾）。所以 `+0x198` 的**唯一有效调用者只能是我们自己的用户态**，
而它又被 PRinf 红线挡住。**在本规则下，`+0x198` 是死代码。**

---

## §4 第三条机制：绕开 net 的其它入口（本波普查）

### 4.1 bridge2 的计算 sub（既有发现，本波复核）

wp12al 记录：bridge2 `0x28748` 的 sub = `5 - *(u8*)(obj+12)`，值域 0..5，字节为 5 时
sub=0 → 进入 `type->ioctl`。本波复核与补充：

- 该函数经 vtable `0x54780` 槽 0 可虚调用，**不是死代码**；
- 但它绑定的对象是 bridge 端口状态，**用户不能把 sub 直接设成 0**；
- 即使 sub=0，`a4/a5` 取自调用者栈（`push` 保存的 `r4`/`lr`），是**垃圾值**；
- 因此它**不能**作为“用户可控的 Class B 命令通道”。它最多是一个必须被防御的碰撞面
  （后端对未知 cmd 返回 `-EINVAL`，与今日 NULL 槽逐字节一致）。

### 4.2 有没有“读 /nova/store 的守护进程”可供利用？

本波普查结论：**没有可用的第三方消费者。**

- `/nova/store/net/music/*` 的消费者是 **net 自己**（`FUN_00084c80` 建的 20 个 ASecMap），
  触发条件是收到对应 handler 的命令；不是“文件变了就有人执行”。
- `/nova/store/net/switch-config` 的消费者是 net 的 `FUN_00063410`，由 store 变更事件驱动；
  它只影响 switch 对象/variant 的读取，**不产生寄存器写**。
- 官方二进制里没有任何“读 store → 执行外部程序”的通用钩子。net 里唯一的
  `/pckg/...` 外部路径是 PON 的 `omcimain`（VA `0x1891e6`，字面量引用点 `0x42eb4`），
  属 PON 业务，不可用于交换芯片。

### 4.3 Music handler 不查位图——但它也到不了 EN7581 的寄存器

这是本波最重要的**新**结构发现，值得单列：

- 12 个 Music handler 体（`0x8af94/0x8b150/…/0x8d19c`）中，`FUN_00061190`/`FUN_000481e0`
  **调用次数 = 0**。即 **Music 路径完全不做 capability 校验**（与 S1 的 `port set` 相反）。
- 20 个 Music store 的 vtable 槽 `+0x110/+0x114/+0x118` 中，有多个能到达
  `FUN_000603d4`（0x89F9 写）。例如 `vlan-proto-based` 的 `+0x118 = 0x80284` 经
  `0x7c180` 写 `(0xa000 + idx*8) * 0x10`。
- **但这些地址是 Music 家族的寄存器图**（`0xa0000` 以上），不是 EN7581 的
  `0x0000–0x7ffc`。我方内核 `gsw_valid_off()` 会直接 `-EINVAL` 丢弃
  （`EN7581_GSW_REG_MAX = 0x7ffc`，`en7581_gsw.c:208`）。
- 也就是说：**“挂 Music 菜单 + 让 net 执行”这条路，写的是错芯片的地址。** 要让它们
  生效，必须由我方内核“认领”这批 Music 地址并翻译成 EN7581 语义——那是 S-9 内核工作，
  且语义正确性完全没有厂商证据支撑（R-01 不允许凭空发明）。

补充：wp12w 实测 `acl add` 返回 `no such switch`，说明即便菜单挂上，Music handler 的
switch 查找（`FUN_0002b06c(main+0x6b8, msg+0x30)`）仍会失败，除非消息带上匹配的
switch 选择子。这是又一道未解的关卡。

### 4.4 `/system/shell` 克隆（route-a 的 CLI 路线）

- `.mem` 里确有 `/system/shell`（VA `0x4007af0c`，`flags 0x00006228`，`mark 0x4001e350`
  ——**没有** `0xffff` 程序标记，是内部动作而非 handler 路由）。
- 路线 A 的 `/roscli.conf` 克隆依赖 compat_init 在**运行期改写 console DB 结构**，
  并让 shell 执行 `/pckg/option/bin/` 下的 applet。该机制在 7.23.8 上验证过；
  **7.26beta7 未验证**，且 `/system/shell` 在本版 `.mem` 中无 handler 标记，
  克隆后是否能路由到 shell 尚存疑。
- 即便成立，它给出的 CLI 形态是 `/interface <name> <单个字符串命令>`，
  **不是原生属性**；且执行者是**我方 applet**，不违反红线（我们自己的二进制）。
  这是本规则下**唯一**可能让八个包“有 CLI 且能驱动硬件”的形态。

**第三方机制汇总：**

| 机制 | 是否绕开 net | 是否违反红线 | 可否承载八包 | 状态 |
|---|---|---|---|---|
| bridge2 计算 sub 0 | 是 | 否 | **否**（参数不可控、a4/a5 垃圾、语义是 VLAN） | 仅需防御 |
| `/nova/store` 外部守护进程 | — | — | **不存在** | 普查为 0 |
| Music 菜单 + net 执行 | 是（跳过位图） | 否（纯数据） | **否**（写错芯片地址 + switch 查找失败） | 需 S-9 内核翻译，无厂商证据 |
| `/system/shell` 克隆 + 我方 applet | **是** | **否**（我方二进制 + 数据层） | **可能**（八包均可） | 7.26beta7 **未验证** |

---

## §5 成本估算（按机制，不是按包）

| 工作项 | 内容 | 人日 | 风险 |
|---|---|---|---|
| **S-8 纯数据编辑**（Lever B 式） | 已有 memtool + 结构文档；新增 148 B + 改 8 B；逐字段记录/回滚 | **0.5** | 低；但**买不到任何数据面**（§2.2） |
| **S-8 新 `.mem` 包**（不动官方件） | 新 base 地址、新 menu 树、随包 squashfs 安装 | **2–3** | 中；需验证 parser 跨文件合并与父路径 |
| **S-9 内核后端**（`+0x198` + B0 多路复用） | 8 个 cmd 的寄存器语义；QEMU + 板级门 A–D | **12–18**（wp12ai 估算：C22 2d / C21 1d / C17 2d / C20 2d / C24 3d / C25 3d + 公共 2–3d） | 中高；每包都要板级 trace |
| **S-9 用户态 provider**（现状不可用） | 需 PRinf/HDinf 运行期补丁 → **红线禁止** | — | — |
| **机制 3：shell 克隆 + 我方 applet** | 7.26beta7 可行性验证（QEMU）→ applet → ioctl → 内核 | 验证 **1–2**；若成立，八包共用一套 | **高**（未验证；CLI 非原生属性） |
| **每包板级验证** | 写点 trace、寄存器读回、打流、回归 G1/G5 | **1–1.5 / 包** | 中；C23/C25 可能断管理口 |

**风险总账（对官方 console 行为的破坏面）：**

- S-8 纯挂载：wp12w 已实测 **0 mismatch / 0 oops**；但会引入前缀缩写副作用
  （`qos` → `qos-group`），属可见行为变化。
- 新 `.mem` 包：与主 DB 的路径合并规则未验证，最坏情况是菜单重复或不可达，不影响既有菜单。
- 内核后端：对官方零影响的前提是“官方从不发目标 cmd”。`+0x198`（sub 0）成立；
  若扩到别的 sub 需逐条重证。

---

## §6 建议（含“解禁价格”）

### 6.1 对八个包的最终判定

**在 2026-12-03 红线（官方 ELF 磁盘与运行期均不可改）之下，C17、C18、C20、C21、C22、
C23、C24、C25 的“原生 RouterOS 属性命令驱动硬件”目标全部 INFEASIBLE。**
原因不是内核没实现，而是 **net 在命令级用一张 `.rodata` 静态位图先拒绝**，
且这张位图**任何 Ops 类都不含所需位（7/8）**。

**今天已经可用的替代（不是这八个包的硬件语义，但满足同类用户需求）：**

| 需求 | 今天可用的官方路径 |
|---|---|
| 端口级限速 | `/interface ethernet switch port set ingress-rate=/egress-rate=`（C2，已交付） |
| IGMP/MLD snooping | `/interface bridge set igmp-snooping=yes`（bridge2 软件，板级可用） |
| 环路检测 | `/interface ethernet set loop-protect=yes`（软件 raw socket） |
| 802.1x | `/interface dot1x`（软件 VLAN 切换，板级 PASS） |
| 风暴类粗粒度 | `port set limit-broadcasts=/limit-unknown-*=`
  （**未闭环 N-1**：不在 `0x6c994` 位集合内，可能不被位图拒绝，需板级实测确认） |

### 6.2 若用户愿意解禁某一条，价格如下（供决策，不建议自行实施）

| 解禁项 | 可解锁 | 代价 |
|---|---|---|
| **允许运行期改 libumsg 的 PRinf/HDinf（数据表）** | 我方 provider 可注册 program → 全部八包走 `+0x198` | 属“运行期改官方 ELF 的 .rodata”；与现有 PON 路线同级；需用户明示豁免 |
| **允许改 net 的 capability 位图（.rodata）** | 仅解锁“net 自己签发”的路径（C17 等） | 不解决位 7/8 不存在的问题；且是红线正中 |
| **允许改 net 代码** | 全部 | 最高风险，破坏官方奇偶，不建议 |

### 6.3 推荐动作顺序

1. **不做** C17/C20/C21/C22/C23/C24/C25 的内核实现——在现行规则下是死代码（与 wp12an §12.2 一致）。
2. **先做 N-1 板级实测**（`port set limit-broadcasts=yes`）：这是唯一可能“不改任何东西
   就部分覆盖 C17”的缝隙，成本 0.5 人日。
3. **验证机制 3**（`/system/shell` 克隆在 7.26beta7 是否可用）：1–2 人日 QEMU。
   若成立，它是红线之下唯一能让用户“敲 CLI 命令驱动硬件”的形态；若不成立，
   八包在本规则下永久 INFEASIBLE。
4. **C19（LAG）不受本报告影响**，仍是唯一“实现即有用”的包（走 `/interface/bonding`）。

---

## §7 自检

- 本波**零构建、零上板、零 git**；未修改任何既有文件；`.mem` sha256 全程
  `77810ccc…f7e2`（只读 `memtool.py export-json`）。
- 位图数组、`0x91844`/`0x919c4`/`0x481e0`/`0x61190`/`0x6c994` 均为 `objdump` 指令级复核。
- 错误串 `storm rate not supported` 以原始字节定位（VA `0x18b80c`），非仅凭伪代码。
- Music handler 不查位图：12 个函数体 `FUN_00061190`/`FUN_000481e0` 计数为 0（脚本可复核）。
- Music store vtable 槽到 `0x603d4` 的可达性：BFS 于 7,669 函数语料，路径已打印。
- 未决项如实保留：N-1（`limit-*` 校验门）、N-5（`+0xec` 分发未逐指令追）、
  机制 3 在 7.26beta7 未验证。
