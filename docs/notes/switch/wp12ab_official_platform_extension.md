# WP12ab — 官方 RouterOS 7.26beta7「扩展新交换机硬件平台」注册行为完整取证（net 用户态 + switch.ko 内核侧）

- 角色：子代理 D（只读 REA 研究波）；禁止构建、禁止上板、禁止 git；全部 ARM ELF 分析在 ax3lab 服务器端完成
- 日期：2026-12-03（UTC）
- 目标：把「官方 RouterOS 如何把自己扩展到一块**新的**交换机硬件平台」在内核侧与用户态两侧的行为逐条固定下来，
  以便我方扩展可以**逐位复刻**官方注册行为，而不是自创接口
- 输入（全部核对 sha256，见 §E）：
  - 官方 `net`：`work/rootfs/nova/bin/net`（ARM32 EABI5，静态地址 = 文件偏移 + 0x10000）
  - 伪代码语料：`work/pseudocode_user/nova__bin__net/functions/`（Ghidra 12.2；索引 `decompile-index.json`）
  - 厂商 `switch.ko`（Linux 5.6.3 aarch64）：`work/rootfs/lib/modules/5.6.3/drivers/net/switch.ko`
  - 厂商后端模块：`alder_eth.ko`、`hk_eth.ko`、`ath8327.ko`、`marvell_amethyst.ko`、`prestera_dx_mac.ko`、
    `mvpp2.ko`、`al.ko`、`bnxt_en.ko`、`mtk_eth.ko`
  - 既有证据：`work/fwdfast_kmod/realdevice_merge/staging/wp12/switch/`（wp12e/wp12s/wp12v/wp12w/wp12z 与 `rea_evidence*`）
- 约束：只读；不改任何既有文件；本文件与 `SHA256SUMS.wp12ab` 为仅有的两个新增文件
- 约定：
  - `net` 为 strip 过的 ARM32 ELF，无法用符号名；引用一律用**函数地址 + 语料 file:line**。
    地址换算：`.text` VA 0x1db80 / 文件偏移 0xdb80 ⇒ **VA = FO + 0x10000**。
  - `switch.ko` 为 aarch64 ET_REL；`.text` 段文件偏移 0x3e0、VMA 0 ⇒ **符号值 = `.text` 内偏移**；
    引用一律用 `符号名 + 符号值`（`readelf -sW`），并以反汇编复核。
  - 「类」（class）指 `net` 用户态 Ops 家族；「族」（family）指内核 `switch_type.id`。

---

## §0 结论表

| # | 问题 | 结论 | 关键证据 |
|---|---|---|---|
| A1 | net 如何获知交换机身份 | 通过 **SIOCDEVPRIVATE ioctl 0x89F0（variant）/ 0x89F1（index）** 的 8 字节回包；`switch-config` 对象字段 `+0x1c = variant`（来自 0x89F0）、`+0x10 = index`（来自 0x89F1 存入对象 `+0x04`） | `FUN_00063410` 行 84/147/157/166-167；内核 `switch_ioctl` 0x7580/0x758c |
| A2 | Ops 工厂 variant→类 全表 | 16 个类、分支顺序固定：`>0x31` 兜底 Base；1/2 ICPlus175C178C；3 ICPlus175D；4/5 S16；6/8 S17；0x2c S27New；{7,0xa,0xd} S27；{0xe,0x22,0x27,0x2d} **Mediatek**；0xf Realtek；{9,0xb,0xc} Music；{0x16,0x29} PPE；AlleyCat3 位图；BobCat2；Amth61/63；Cpss；未知→Base | `FUN_000927ec` 全函数 + 跳表 0x1aece0/0x1aece8/0x1aecf8 + 谓词 `FUN_00067f44/0x67f7c/0x8d578/0x8d598/0x8d5cc` |
| A3 | Mediatek / Music 的 Ops 对象契约 | Ops 对象 = `{vptr, refcnt, refblk, switch_obj}`（0x10 字节）；虚表 **25 槽（0x64 字节）**，**Mediatek 与 Music 逐槽完全相同**；**族级只有槽 13 = 0x89F5 走 ioctl**，`0x89F8/0x89F9` 与 NETLINK-31 **不在族级虚表内**。端口级虚表 7 槽：Mediatek/Realtek/S27New 的槽 3 共用 `0x8e740`（发 **0x89F3 + 0x89F2**），S16/S17 的槽 3 经 `FUN_00060384` 读 **0x89F8**，ICPlus/Amth 的槽 3 发 **0x89F3** | §A3 表；`FUN_00091844`；`FUN_00091ab8`；`0x8e740` 反汇编；`0x8ef04`/`0x8f9bc` |
| A4 | 新内核平台能否在不改 net 的前提下选中一个**非 Mediatek** Ops 类 | **能**，判定式只有一条：`variant = switch-config.variant = 内核 0x89F0 回包 [+0x1c]`，`FUN_000927ec` 以该 u32 走固定分支。内核侧只需让 `type->variant`（`mac+0x0c`，**不是 `id`**）落在目标集合内。**但**：族的**族级虚表**除 0x89F5 外不触达任何后端通道，真正干活的是**端口级 Ops**（`FUN_00092188` 按同一 variant 再选一次）与 ACL 子对象；因此「只换 variant」只能改变 net 打印的类名与 capability 位集，**不能**给新平台带来新的数据面通路 | §A4；`FUN_00092188`；§B3 |
| B1 | `register_switch_type()` 语义 | **无锁 `list_add()` 头插**（LIFO）；`switch_type.list` 在 `+0x00`、`id` 在 `+0x10`；`switch_find_type()` 线性遍历按 `+0x10` 比较，返回 **bool** | `register_switch_type` @0x568；`unregister_switch_type` @0x590；`switch_find_type` @0x5b0 |
| B2 | `switch_init_of()` / DT 契约 | `switch_init_of(mac, np, cfg)`：存 `np` → `mac+0x98`，`cfg[0]` → `mac+0x08 (id)`、`cfg[1]` → `mac+0x0c (variant)`，读 DT `overhead` 后调 `switch_init_add_overhead()`；**真正完成 type 绑定的是 `switch_init_add_overhead()` 里的 `mac->type = list_entry(...)`**（`str x2,[x19,#160]` @0x7e0c），绑定键是 **`id`**，不是 variant | `switch_init_of` @0x8388；`switch_init_add_overhead` @0x7ce0（赋值 0x7e0c，id 比较 0x7d38-0x7d44，未命中 -ENOENT 0x82d4） |
| B3 | 后端如何注册 | 后端 = **普通 platform_driver / module_init**，不是 switch.ko 内的 of_match：`module_init → register_switch_type(&static_switch_type)`；DT 侧只认 **`rb,switch-*`**（switch.ko 自己的 22 条表，只被 `switch_find_node` 用）与 **`qcom,ess-switch-*`**（alder/hk 的 host 节点）两套 | alder_eth `switch_alder_ppe_init` @0x11a28（`register_switch_type(.data+0x22f0)`）；`nss_alder_module_init`（`.init.text`）；hk_eth `sw_hk_ppe_init` @0xb5f8；ath8327 `init_module` |
| B4 | 厂商是否多个后端共用一个框架 | **是。全树仅 5 个模块** `UND register_switch_type`：alder_eth（1 个实例，id 41）、hk_eth（1 个，id 22）、ath8327（1 个，id 7）、**marvell_amethyst（3 个：id 28/35/33）**、**prestera_dx_mac（2 个：id 16/17）**。另有 `mvpp2`/`al`/`bnxt_en` 只 `UND switch_init_of`（host 型，不注册 type）。**一个模块可注册多个 `switch_type` 实例** | 各 `.ko` `readelf -sW` + `objdump -dr` 的 `register_switch_type` 调用点 relocation；§B4 |
| B5 | `+0x1a0/+0x1a8` 是否真的全 NULL | **否**。alder/hk/ath/marvell 的 6 个实例全 NULL，但 **prestera 的 2 个实例都填了 `pdx_netlink_rx`/`pdx_netlink_rx_port`**。**更正 wp12s §0 的「厂商全部后端为 NULL」** | `.rela.data` @0x680+0x1a0/0x1a8、@0x8d0+0x1a0/0x1a8；§B.4.1 |
| C | 等价清单 | 见 §C（**26 条**，逐条带证据） | — |
| D | 不改官方二进制做不到什么 | 6 类硬约束（§D）：新 Ops 类、新 store 路径、新 handler id、新 ioctl 子命令、新型号字符串、新 NL-31 消息类型都不在 net 的可配置面内 | §D |

---

## §A 用户态注册链（官方 `net`）

### A.0 数据模型总览

`net` 里的「交换机」是一个**纯用户态对象**（`switch_obj`，0x6ac 字节，构造 `FUN_00061270`），
由 `/nova/store/net/switch-config` 这个 store 容器持久化；内核**只**参与两件事：

1. 提供 `0x89F0`（变体号）与 `0x89F1`（实例序号）两个只读标量；
2. 之后承担 `0x89F8/0x89F9` 寄存器读写、`0x89F5` 端口介质、`0x89FE` 端口 FDB/隔离/STP 等动作。

对象关键字段（`FUN_00061270` + `FUN_00063410` 交叉确定）：

| 偏移 | 内容 | 写入点 |
|---|---|---|
| `+0x18` | `vptr`（`PTR_FUN_001a83b0`）/ `+0x1c` 处 `PTR_LAB_001a83ec` | `FUN_00061270:30-32` |
| `+0x04` | `id`（实例序号，来自 0x89F1） | `0x63410:99` `*(uint*)(pvVar4+4)=uVar11` |
| `+0x30` | `ifname`（"switch1"…，`std::string`） | `0x63410:139-142` `snprintf("switch%u", id+1)` |
| `+0x34` | `desc`（"MediaTek-MT7531AE" 之类，来自 store） | `0x63410:140` `string::assign` |
| `+0x68` | "enabled" 字节（取自 store 记录 `+0x2c & 1`） | `0x63410:184` |
| `+0x64` | store 记录指针（`param_1[0x19]`） | `0x63410:185` `*(uint*)(iVar3+100)=uVar15` |
| `+0x78` | `0x1000000 + instance`（每实例基号） | `0x63410:166` |
| `+0x74` | 0x89FA 回包（16 字节 switch 描述符，`local_90/local_8c`） | `0x63410:161-171` |
| `+0x7c..0x114` | 多个 `tree_base`（端口表、VLAN 表、MAC 表等） | `FUN_00061270:55-63` |
| `+0x11c` | 自指针 | `0x63410:186` |
| `+0x120..0x14c` | 解析后的 variant/capability 等（`FUN_0006eff8` 打印） | `0x63410:199-203` |
| `+0x140..0x14c` | 四个计数器（init 为 -1 → 填入 `+0x78`） | `0x63410:187-198` |
| `+0x1c0`/`+0x1d0` 区 | Ops 对象（`+0x1d0` = `switch_obj+0x20` 指向的族级 Ops） | `FUN_00063290:31-34` |

> **修正说明**：本表早期草稿把 `+0x1c` 写成 "variant"，把 `+0x0c` 写成 "ifname"，
> 与 `FUN_00061270` 的实际字段布局（`+0x18` vptr、`+0x30` string、`+0x64` record ptr）不符。
> **权威取值路径是：variant 从 `FUN_00063290` 的 `param_1+0x1c`（即 switch_obj 的 `+0x1c`）
> 读，由 `FUN_00063290:29` `*(int *)(param_1 + 0x1c) = param_2` 写入**——这条是确定的；
> 其余字段偏移仅作定位参考，不影响 §A.4 的判定逻辑。

### A.1 ioctl 0x89F0 / 0x89F1 调用点与回包布局

**调用点 1：`FUN_00063410`（store 变更处理器，`switch-config` 的 add 分支）**

```
0x63410:81-86    local_90 = 0; local_8c = 0;               # 8 字节请求缓冲清零
                 local_a4 = nv::ifreqDataIoctl(&ifname, &local_90, 0x89f1);
                 uVar11 = local_90;                        # <- 前 4 字节 = switch index
0x63410:147      FUN_00029dd4(&local_80, ifname, 0x89f0);   # 返回 {u32 variant, u32 pad}
0x63410:148      FUN_00063290(iVar3 /*obj*/, local_80);     # <- 把 variant 写进 obj+0x1c
0x63410:157      cout << " type:" << *(uint*)(obj+0x1c);
0x63410:161-167  FUN_00029dd4(&local_a0, ifname, 0x89fa);   # 16 字节描述符
                 *(uint*)(obj+0x78) = uVar2 + 0x1000000;   # base id
                 *(uint*)(obj+0x74) = local_90;            # desc[0]
```

**`FUN_00029dd4`（0x29dd4）是 0x89F0/0x89F1 的共用包装**：传入 `{0,0}` 缓冲，
调用 `nv::ifreqDataIoctl(ifname, buf, cmd)`，**ioctl 失败时把两个 word 都填 `0xffffffff`**
（`0x29dd4:23-26`）。因此 `variant == -1` 是一个可识别的「内核拒绝」哨兵。

**内核侧回包布局（`switch_ioctl`，vendor switch.ko @0x6ba0）**

| 命令 | 返回的 8 字节 | 反汇编 |
|---|---|---|
| `0x89F0` | `{u32 mac->variant (mac+0x0c), u32 未初始化栈残留}` | `0x7580: ldr w0,[x19,#12]` → `str w0,[sp,#76]` |
| `0x89F1` | `{u32 mac->switch_index (mac+0x10), u32 未初始化栈残留}` | `0x758c: ldr w0,[x19,#16]` |
| `0x89FA` | `{u32 mac+0x35c0 (stat_group_count), u32 (mac+0x940 \| mac+0x944<<16)}` | 伪代码 `0x107240.c:309-312` |
| `0x89F8` | `{u32 read_value, u32 0}` 或批量读 `local_c0[0..]` | 伪代码 `0x107240.c:359-470` |
| 通用错误 | `memset(sp+0x4c, 0, 8)`，返回 `-EINVAL` | `0x6c00-0x6c20` |

> **要点（结构偏移已核实）**：`x19` 在 `0x6bc8` 被设为 `param_1 + 0x880`，即 `struct switch_mac` 的基址
> （`switch_mac` 是 netdev priv，`switch_init_add_overhead(mac,...)` 的第一个参数就是 `mac`）。
> 所以 `[x19,#12]` = `mac+0x0c` = `variant`，`[x19,#16]` = `mac+0x10` = `switch_index`，
> 与 `work/fwdfast_kmod/switch/switch.h:231-233` 的 `id/variant/switch_index` 布局一致。
> **注意 `id` 在 `+0x08`、`variant` 在 `+0x0c`**：`0x89F0` 回的是 **variant**，不是 id。

**调用点 2：`FUN_00041dd0`（接口对象初始化，非 switch-config 路径）**

```
0x41dd0:464-483  if (iface->flag_d4) {
                     FUN_00029dd4(&v, ifname, 0x89f0);  iface->d8 = v;
                     if (v == -1) iface->flag_d4 = 0;
                     else {
                         FUN_00029dd4(&v, ifname, 0x89f1); iface->dc = v;
                         if (iface->flag_d4) {
                             iface->flags |= 0x800000;
                             if ((u32)(iface->d8 - 4) < 10 &&
                                 ((0x25f >> ((iface->d8 - 4) & 0xff)) & 1))
                                 iface->flag_d5 = 1;
                         }
                     }
                 }
```

`0x25f >> (variant-4)` 的置位集合 = **{4,5,6,7,8,0xa,0xd}**。
这与 `FUN_00067f44`（S27 谓词：`variant ≤ 0xd` 时 `0x2480>>variant & 1` = {7,0xa,0xd}）不是同一集合，
说明 `flag_d5` 是「**需要 per-port 介质查询**」的族集合（与 §A.3 端口虚表槽 3/4 的族集合一致）。
**这是一条独立的、与 Ops 工厂平行的 variant 判据**，位置在 `net` 的接口层，不在 Ops 层。

**调用点 3：`FUN_0004bad8`、`FUN_000cf094`、`FUN_000e9afc`** 只用 `0x89F1`（取 index），不取 variant。

### A.2 Ops 工厂 `FUN_000927ec` 完整 variant→类 表

函数签名（实际三参）：`FUN_000927ec(out, switch_obj, extra)`。
分支结构用 Ghidra 反编译 + 原始反汇编跳表双重确认：

```
0x927ec: ldr r3,[r1,#28]        ; r3 = obj->variant (obj+0x1c)
0x927fc: cmp r3,#0x31 ; bhi 0x92f48   ; >0x31 -> 兜底 Base
0x92824: cmp r6,#8 ; bhi 0x92850      ; >8 -> 二次分派
0x92834: ldr r2,=0x1aece0 ; sub r3,r6,#1 ; ldrb r3,[r2,r3] ; add pc,pc,r3,lsl#2
```

**跳表 @0x1aece0（variant 1..8）**：`33 33 1e 47 47 5c 02 5c`
⇒ 1/2→0x9291c，3→0x928c8，4/5→0x9296c，6/8→0x929c0，7→0x92858（落入统一谓词链）

完整表（**分支顺序即优先级**）：

| variant | 类 | 字符串（.rodata） | 构造尺寸 | 族级虚表 | cookie 表 |
|---|---|---|---|---|---|
| `> 0x31` | `Base`（兜底，**静默**） | 无（不打印） | 0x10 | `0x1af3bc` | `0x1afc98` |
| 1, 2 | `ICPlus175C178CSwitchOps` | 0x18d26c | 0x10 | `0x1af278` | `0x1af910` |
| 3 | `ICPlus175DSwitchOps` | 0x18d258 | 0x10 | `0x1af20c` | `0x1af8f8` |
| 4, 5 | `S16SwitchOps` | 0x18d284 | **0x14** | `0x1af928` | `0x1af998` |
| 6, 8 | `S17SwitchOps` | 0x18d291 | 0x10 | `0x1af9b0` | `0x1afa20` |
| 7, 0xa, 0xd | `S27SwitchOps` | 0x18d2ae | **0x20** | `0x1af054` | `0x1afa50` |
| 0x2c | `S27NewSwitchOps` | 0x18d29e | **0x20** | `0x1af0c4` | `0x1afa38` |
| 0xe, 0x22, **0x27**, 0x2d | `MediatekSwitchOps` | 0x18d2bb | 0x10 | `0x1af1a0` | `0x1afa68` |
| 0xf | `RealtekSwitchOps` | 0x18d2cd | 0x10 | `0x1af134` | `0x1afa80` |
| 9, 0xb, 0xc | `MusicSwitchOps` | 0x18d2de | 0x10 | `0x1af2e4` | `0x1afa98` |
| 0x16, 0x29 | `PPESwitchOps` | 0x18d2ed | 0x10 | `0x1af428` | `0x1afab0` |
| 0x10, 0x1a, 0x1b, 0x1f, 0x2e | `AlleyCat3SwitchOps` | 0x18d2fa | **0xc0** | `0x1aed98` | `0x1afac8` |
| 0x11, 0x12, 0x13, 0x14, 0x15, 0x17, 0x19, 0x1d, 0x20 | `BobCat2SwitchOps` | 0x18d30d | **0xe0** | `0x1aee30` | `0x1afae0` |
| 0x1c, 0x21 | `Amth63SwitchOps` | 0x18d34b | 0x10 | `0x1afb84` | `0x1afbf8` |
| 0x1e, 0x23 | `Amth61SwitchOps` | 0x18d33b | 0x10 | `0x1afaf8` | `0x1afb6c` |
| 0x24, 0x25, 0x26, 0x28, 0x2a, 0x2b, 0x2f, 0x30, 0x31 | `CpssSwitchOps` | 0x18d35b | **0x38** | `0x1afc10` | `0x1afc80` |
| 其它 | **`unknown switch type: %u`** → `Base` | 0x18d369 | 0x10 | `0x1af3bc` | `0x1afc98` |

> **注意两处反例，必须精确复刻**：
> 1. `variant == 0x18` **不打印** "unknown switch type"（`0x92f28: cmp r6,#24; beq 0x92f48`），
>    静默落入 Base；
> 2. `variant == 0`（以及 1..0x31 中未列出的所有值）走 `switchD_00092848_caseD_7` 的统一谓词链，
>    依次试 `FUN_00067f44`(S27)、`FUN_00067f7c`(Mediatek)、`0xf`(Realtek)、Music、PPE、
>    `FUN_0008d578`(AlleyCat3)、`FUN_0008d598`(BobCat2)、`FUN_000682dc`(Amth61/63)、`FUN_0008d5cc`(Cpss)，
>    全不中才落到 Base。**谓词顺序 = 优先级**，复刻时不能换序。
>
> 各谓词的精确集合（由位图/比较式反解，均已用 Python 复算确认）：
> - `FUN_00067f44`：`v > 0xd` ⇒ `v == 0x2c`；否则 `v ∈ {7, 0xa, 0xd}`（`0x2480 >> v`）
> - `FUN_00067f7c`：`v ∈ {0x22, 0xe, 0x2d, 0x27}`
> - `FUN_0008d578`：`v-0x10 < 0x1f` 时 `0x40008c01 >> (v-0x10)` ⇒ `{0x10, 0x1a, 0x1b, 0x1f, 0x2e}`
> - `FUN_0008d598`：`v-0x11 ≤ 0xc` 时 `0x105f >> (v-0x11)` ⇒ `{0x11,0x12,0x13,0x14,0x15,0x17,0x1d}`，另加 `{0x19, 0x20}`
> - `FUN_0008d5cc`：`v-0x24 < 0xe` 时 `0x38d7 >> (v-0x24)` ⇒ `{0x24,0x25,0x26,0x28,0x2a,0x2b,0x2f,0x30,0x31}`
> - `FUN_000682dc`（仅端口工厂用）：`v ∈ {0x1e, 0x23, 0x21, 0x1c}`
>
> **BobCat2 内部的二次 variant 分派**（`0x92cc8-0x92d64`，跳表 @0x1aece8，范围 `v-0x11 < 0x10`）：
> `0x11→kind2, 0x12→kind3, 0x13/0x14/0x15/0x1d→{0x200,4}, 0x17/0x19→kind7, 0x20→{0x800,5}+kind3,
> 0x16/0x18/0x1a/0x1b/0x1c/0x1e/0x1f→"Unsupported switch type (%u)!"`（**注意：打印后仍继续初始化**）。
> 这段对复刻「类名 + 字段」有用，但对新平台无意义。

### A.3 Mediatek 与 Music 的 Ops 对象契约

**对象布局**（由 `FUN_00091844` / `FUN_00091ab8` / `FUN_0008d7a8` 三方交叉确定）：

```
struct net_ops_obj {           /* 0x10 or 0x14 bytes (S16, AlleyCat3, BobCat2, Cpss 更大) */
    void   **vptr;             /* +0x00 -> 族级虚表 */
    u32      refcnt;           /* +0x04, 初始 0 */
    void    *refblk;           /* +0x08, 初始 0；release 时若非 0 则 dec/delete */
    void    *switch_obj;       /* +0x0c -> switch_obj (回指) */
    /* 0x14 字节变体额外有 +0x10 = 第二 cookie 指针（S16） */
};
```

`FUN_00091844(out, cookie_array, n)` 的行为 = 先写 `*out = 0x20; out[1] = 0;`（即内联 vector 的
"capacity" 与 "size"），再对 `cookie_array[0..n)` 逐个 `FUN_0002c200` 置位（`vector<u32>` 位集），
最后 `n = 0` 时什么都不做。**这个位数就是 Ops 对象的 capability 位集**，也是 `FUN_00063290:38-62`
打印 "Switch capabilities:" 的来源。

**族级虚表：25 槽（0x00..0x60），全部族一致的结构**（逐槽实证）：

| 槽 | 偏移 | Mediatek | Music | 语义（由实现反推） | 触达通道 |
|---|---|---|---|---|---|
| 0 | +0x00 | `0x91bd8` | `0x91c8c` | 构造/`vptr` 安装 | — |
| 1 | +0x04 | `0x91bf8` | `0x91cac` | 析构（`free`） | — |
| 2 | +0x08 | `0x919c4` | `0x9192c` | capability 位集构造（`FUN_00091844`） | — |
| 3 | +0x0c | `0x1dce8` | `0x1dce8` | `return 1` 桩 | — |
| 4 | +0x10 | `0x1dce8` | `0x1dce8` | `return 1` 桩 | — |
| 5 | +0x14 | `0x8dc0c` | `0x8dc0c` | **`setCpuFlowControl not implemented!`** | 无 |
| 6 | +0x18 | `0x65e18` | `0x65e18` | `return 0` 桩 | — |
| 7 | +0x1c | `0x66c14` | `0x66c14` | **`resetRules not implemented!`** → 0 | 无 |
| 8 | +0x20 | `0x66c44` | `0x66c44` | **`clearRule not implemented!`** | 无 |
| 9 | +0x24 | `0x66c70` | `0x66c70` | **`setRule not implemented!`** → 0 | 无 |
| 10 | +0x28 | `0x1dd00` | `0x1dd00` | `return` 桩 | — |
| 11 | +0x2c | `0x1dd48` | `0x1dd48` | `return 0` 桩 | — |
| 12 | +0x30 | `0x28b04` | `0x28b04` | `nv::message` 构造 | — |
| 13 | +0x34 | `0x8ebe4` | `0x8ebe4` | **`ifreqDataIoctl(ifname,{a,b},0x89F5)`** | **0x89F5** |
| 14 | +0x38 | `0x8dc38` | `0x8dc38` | **`setL3hw not implemented!`** | 无 |
| 15 | +0x3c | `0x8dc64` | `0x8dc64` | **`setQoS not implemented!`** | 无 |
| 16 | +0x40 | `0x28a6c` | `0x28a6c` | `return 0` 桩 | — |
| 17 | +0x44 | `0x65e20` | `0x65e20` | `return 0` 桩 | — |
| 18 | +0x48 | `0x1dd08` | `0x1dd08` | `return 0` 桩 | — |
| 19 | +0x4c | `0x8dc94` | `0x8dc94` | **`setRspan not implemented!`** | 无 |
| 20 | +0x50 | `0x1dce8` | `0x1dce8` | `return 1` 桩 | — |
| 21 | +0x54 | `0x1dca4` | `0x1dca4` | `bx lr` 桩 | — |
| 22 | +0x58 | `0x1dca4` | `0x1dca4` | `bx lr` 桩 | — |
| 23 | +0x5c | `0x8d5e8` | `0x8d5e8` | **`return 0x60`**（family 的 `max_*`） | — |
| 24 | +0x60 | `0x1dce8` | `0x1dce8` | `return 1` 桩 | — |

**结论（A3 核心）**：**Mediatek 与 Music 的族级虚表 25 槽逐槽完全相同**（唯一差别在槽 0/1/2 的
构造函数指针与 capability 数组内容）。**族级唯一触达内核的槽是 13（0x89F5）**。
寄存器读写 `0x89F8/0x89F9` 与 NETLINK-31 全部**不在族级虚表**。

**族级 capability 位集**（`FUN_00091844` 的 cookie 数组）：

| 类 | 数组地址 | 位数 | 值 |
|---|---|---|---|
| Mediatek | `0x1aef10` | 3 | `{2, 6, 0xe}` |
| Music | `0x1aeefc` | 2 | `{2, 0xe}` |
| S16 | `0x1aef28` | 7 | `{0,1,2,5,9,0xe,6}` |
| S17 | `0x1aef44` | 8 | `{0,1,2,3,5,9,0xe,6}` |
| S27New | `0x1aef1c` | 3 | `{2,6,0xe}` |
| S27（参数版） | `0x1aeec0` | 4 | `{5,6,0xd,0xf}` |
| Realtek | `0x1aef04` | 3 | `{2,0xe,6}` |
| PPE | `0x1aef64` | 3 | `{2,9,0xe}` |
| ICPlus175D | `0x1aef04`（复用） | 3 | `{2,0xe,6}` |
| ICPlus175C178C | `0x1aef10`（复用） | 3 | `{2,6,0xe}` |
| Base | — | 0 | `{}`（`FUN_00091844(.,.,0)` 不执行） |

> 该位集被 `FUN_00063290:38-62` 原样打印为 `Switch capabilities:`，并存入 `switch_obj+0x28`。
> 我方新后端若要在 `switch print` 里复刻官方观感，必须让 `net` 侧选中相同类，位集才会一致。

**端口级 Ops**（`FUN_00092188(out, switch_obj, port)`；**调用点 `FUN_00063088:86`
`FUN_00092188(&local_28, param_1, *(port_list+n))` 证明：param_2 = 父 switch 对象，
param_3 = 端口号/端口对象**；variant 取自 `*(param_2 + 0x104) + 0x1c`，即父 switch 的 variant）：

| variant | 端口类 | 构造尺寸 | 虚表 | 伪代码行 |
|---|---|---|---|---|
| `> 0x31` 或 port 无 parent | 端口 Base（兜底） | 0x14 | `0x1af5fc` | 32 |
| 1, 2 | ICPlus175C178C 端口 | 0x14 | `0x1af56c` | 61 |
| 3 | ICPlus175D 端口 | 0x14 | `0x1af548` | 75 |
| 4, 5 | S16 端口 | 0x14 | `0x1af650` | 88 |
| 6, 8 | S17 端口 | 0x14 | `0x1af68c` | 97 |
| 0x2c | S27New 端口 | 0x14 | `0x1af6c8` | 44 |
| 7, 0xa, 0xd（`FUN_00067f44`） | S27 端口 | 0x14 | `0x1af704` | 106 |
| 0xf | Realtek 端口 | 0x14 | `0x1af500` | 123 |
| 9, 0xb, 0xc | Music 端口 | 0x14 | `0x1af590` | 140 |
| 0x16, 0x29 | PPE 端口 | 0x14 | `0x1af5b4` | 153 |
| 0x10,0x1a,0x1b,0x1f,0x2e | AlleyCat3 端口 | 0x14 | `0x1af4dc` | 167 |
| 0x11..0x20（BobCat2 集合） | BobCat2 端口 | 0x14 | `0x1af4b8` | 179 |
| 0x1c,0x1e,0x21,0x23（`FUN_000682dc`） | Amth 端口 | 0x14 | `0x1af7d0` | 215 |
| Cpss 集合（`FUN_0008d5cc`） | Cpss 端口 | **0x18** | `0x1af80c` | 205 |
| **0xe, 0x22, 0x27, 0x2d（`FUN_00067f7c`/Mediatek）** | **Mediatek 端口** | 0x14 | **`0x1af524`** | **227** |
| 其它/0x18 | **`unknown port switch type: %u`** | 0x14 | `0x1af5fc` | 199→LAB_000925ec |

> **注意端口工厂与族级工厂的差异**：族级 `FUN_000927ec` 里 **Mediatek 在谓词链中间**
> （`FUN_00067f44` → `FUN_00067f7c` → 0xf → Music → PPE → ...），
> 而端口工厂 `FUN_00092188` 里，`FUN_00067f7c` 的 `if (iVar1 == 0)` 块（`0x92188.c:196-224`）
> 在 `FUN_0008d578`/`FUN_0008d598`/`FUN_000682dc`/`FUN_0008d5cc` 全部**之后**，
> 只有这些都不命中时才落到 `0x92188.c:225-235` 的 Mediatek 端口分支。
> 两处的判断集合相同（`FUN_00067f7c`），但**源码位置与相对顺序不同**，复刻时不要混淆。
> （注：按集合不相交性，`FUN_00067f7c` 的 {0xe,0x22,0x27,0x2d} 不与任何后续谓词相交，
> 所以实际语义与族级一致；差异仅在代码布局。）

端口虚表 **7 槽**（0x00..0x18）。各族实测（首字 = ctor，第二字 = dtor）：

| 端口类 | 虚表地址 | 槽 0..6 |
|---|---|---|
| Mediatek 端口 | `0x1af524` | `91ef4, 91f14, 8d688, 8e80c, 8e01c, 1dd08, 1dd00` |
| Realtek 端口 | `0x1af500` | `91eb8, 91ed8, 1dce8, 8e810, 8e074, 1dd08, 1dd00` |
| Music 端口 | `0x1af590` | `91fa8, 91fc8, 1dce8, 1dce8, 8e0d0, 1dd08, 1dd00` |
| PPE 端口 | `0x1af5b4` | `91fe4, 92004, 1dce8, 1dce8, 8e0d0, 1dd08, 1dd00` |
| AlleyCat3 端口 | `0x1af4dc` | `91e7c, 91e9c, 173b60, 174a9c, 8e0d0, 1dd08, 1dd00` |
| BobCat2 端口 | `0x1af4b8` | `91e40, 91e60, 17c184, 182464, 8e0d0, 17c250, 1dd00` |
| Amth 端口 | `0x1af7d0` | `920d4, 920f4, 1dce8, 174f28, 173d28, 1dd08, 1dd00` |
| Cpss 端口 | `0x1af80c` | `18224c, 1822c0, 17fb1c, 182814, 8e0d0, 17c268, 17d15c` |
| ICPlus175D 端口 | `0x1af548` | `91f30, 91f50, 1dce8, 8e808, 8e380, 1dd08, 1dd00` |
| S16 端口 | `0x1af650` | `92020, 92040, 1dce8, 8ef04, 8e438, 1dd08, 1dd00` |
| S17 端口 | `0x1af68c` | `9214c, 9216c, 8dbb4, 8f9bc, 8e4bc, 1dd08, 1dd00` |
| S27New 端口 | `0x1af6c8` | `9205c, 9207c, 8d604, 8e804, 8e1d0, 1dd08, 1dd00` |
| S27 端口 | `0x1af704` | `92110, 92130, 8dbd8, 8fba0, 8e540, 1dd08, 1dd00` |
| ICPlus175C178C 端口 | `0x1af56c` | `91f6c, 91f8c, 1dce8, 8e614, 8e288, 1dd08, 1dd00` |
| Base 端口 | `0x1af5fc` | `92098, 920b8, 1dce8, 1dce8, 8e0d0, 1dd08, 1dd00` |

**端口虚表 transport 归属**（逐槽做调用图可达性分析；**必须同时跟踪 `bl` 与尾分支 `b`**——
只按 `FUN_xxxx` 文本匹配会漏掉 `0x8e80c: b 0x8e740` 这类 tail-branch）：

| 端口类 | 槽 3 | 槽 4 | 触达 |
|---|---|---|---|
| Mediatek `0x1af524` | `0x8e80c` → **tail `b 0x8e740`** | `0x8e01c`（纯参数校验，`FUN_0008d698`） | **`0x89F3` + `0x89F2`** |
| Realtek `0x1af500` | `0x8e810` → tail `b 0x8e740` | `0x8e074` | **`0x89F3` + `0x89F2`** |
| S27New `0x1af6c8` | `0x8e804` → tail `b 0x8e740` | `0x8e1d0` | **`0x89F3` + `0x89F2`** |
| ICPlus175C178C `0x1af56c` | `0x8e614` | `0x8e288` | `0x89F3`（+ 内部 0x89F8 读） |
| Amth `0x1af7d0` | `0x174f28` | `0x173d28` | `0x89F3` |
| **S16 `0x1af650`** | `0x8ef04`（`ldr r6,[r3,#0x104]` 取 mac，**`bl 0x60384` 即 0x89F8 读**，地址 = `port_id<<8 + 0x108`） | `0x8e438`（纯参数校验） | **`0x89F8`** |
| **S17 `0x1af68c`** | `0x8f9bc`（同上，地址 = `port_id<<8 + 0x10c`） | `0x8e4bc`（纯参数校验） | **`0x89F8`** |
| **S27 `0x1af704`** | `0x8fba0`：`if (mac->variant == 0x2c) return;` 否则 printk（**仅 0x2c 例外**） | `0x8e540`（纯参数校验） | 无（S27New 走 `0x8e740`） |
| Music / PPE / Base / ICPlus175D / AlleyCat3 / BobCat2 / Cpss | — | — | 纯内存/校验 |

**注意 `0x8e740` 被 4 个族的槽 3 共用**（Mediatek / Realtek / S27New 精确指向它；
`0x8e804/0x8e808/0x8e80c/0x8e810` 四条 `b 0x8e740` 是同一函数的 4 个入口别名）。

**`0x8e740`（Mediatek/S27New/Realtek 端口槽 3 的共同实现）实际发出的两条 ioctl**：

```
0x8e740: r7 = ops->switch_obj ; r5 = FUN_000611a4(switch_obj, 0)   // 取端口 dev/ifname
0x8e760: if (r7->flag98) r6 = kbps_table[..] * 1000                 // 端口 tx rate
0x8e780: if (r7->flag99) r4 = kbps_table[..] * 1000                 // 端口 rx rate
0x8e7a0: string(ifname)
0x8e7b0: FUN_00029d90(&out, &ifname, 0x89F3, 0, r6)   // *** 0x89F3 写 (tx) ***
0x8e7d0: string(ifname)
0x8e7e0: FUN_00029d90(&out, &ifname, 0x89F2, 0, r4)   // *** 0x89F2 写 (rx) ***
```

> **修正本波早期结论**：variant=0x27 上 **`net` 确实会用 `0x89F2`/`0x89F3` 设置端口速率**，
> 服务方是 Mediatek 端口类的槽 3（`0x8e80c` → `0x8e740`）。**内核必须实现
> `switch_port_ioctl` 的 `0x89F2`/`0x89F3`**（vendor @0x6924 / @0x68f8），
> 否则端口速率设置会返回 -EINVAL。这两条走 **per-port netdev** 的 ioctl，不是 switch0。
>
> 真正**不**走 `0x89F8/0x89F9` 的仍是 Mediatek 的族级路径；`0x89F8/0x89F9` 的使用者是
> **S16/S17/S27/S27New 的族级槽 5（`0x8ee84`）与 S27/S27New 的族级槽 7（`0x95274`）**，
> 以及 `net` 里 55/68 个直接调用 `FUN_00060384`/`FUN_000603d4` 的业务函数（VLAN、ACL、FDB 等）。

**端口级 0x89F3 的实际报文**（`0x8e614`，ICPlus/Amth 共用）：

```
0x8e614: if (port->flag98) port->speed = kbps_table[...] * 1000
0x8e650: if (port->flag99) port->... = ...
0x8e67c: if (FUN_000611a4(port,0) != 0) {
0x8e6d4:     FUN_00029d90(&out, &ifname, 0x89F3, 0, port->speed);   /* {u32 0, u32 speed} */
         }
```

对应内核 `switch_port_ioctl` 的 `0x89F3` 分支（vendor @0x68f8）：
`port->type->ops[+0x48](port, port->field_718, arg)`，其中 `+0x48` 是 **`switch_phy_ops`**
（`port+0x880+0x48`），随后把 arg 存进 `port+0x71c`。
`0x89F2` 分支（@0x6924）是它的读取对偶（读 `port+0x71c`，调用同一 `+0x48` 槽，存 `port+0x718`）。
`0x89F4` 分支（@0x68d8）调 **`0x5060` = `switch_port_set_isolation` 的内部实现**
（字符串 `"%s: set isolation from %d to %d\n"` 在 `.rodata.str1.8+0x3f0`）；
它先取 `port+0x730` 的 16 字节位图，再调 `type->+0x58 set_isolation`。
`0x89FA` 分支（@0x68a4）读 `[x19,#1802]` = `port+0x70a`（2 字节端口号）。

### A.4 新内核平台能否在不改 net 的前提下选中现有非 Mediatek Ops 类？

**判定谓词（唯一一条）**：

```
net_ops_class = FUN_000927ec(switch_obj)[0]->vptr
其中 switch_obj->variant (+0x1c) = ioctl(fd, 0x89F0) 回包前 4 字节 = kernel mac->variant (mac+0x0c)
```

因此：**内核只需把自己 `switch_type` 实例的 `variant`（`mac+0x0c`，注意不是 `id`）设成目标集合里的值，
`net` 就会选中对应 Ops 类**，无需改 net 任何一字节。

**但必须同时满足三个后续约束，否则「选中」不等于「可用」**：

1. **`switch_obj` 必须真实存在**。`switch_obj` 来自 `/nova/store/net/switch-config` store 记录，
   而这条记录由 `net` 在 `FUN_00063410` 的 `case 1 (OP_ADD)` 分支创建；
   触发者是 **`switch-config` store 的变更事件**，不是内核。
   本板实测（wp12e §2.3 / wp12z）`/interface/ethernet/switch print` 能列出 `switch1 MediaTek-MT7531AE`，
   说明记录存在——**该记录是 `.mem` + `parser` 侧写进去的**，内核只能通过 0x89F0/0x89F1 影响其
   `variant`/`index` 两个字段（见 §D）。
2. **`0x89F1` 必须返回非 -1**，否则 `FUN_00029dd4` 把两 word 填 `0xffffffff`，`FUN_00063410` 走
   "add 失败" 路径（`0x63410:87` `if (local_a4 != 0)`），对象被创建但 `0x89FA` 描述符全 `0xff`。
   内核侧要求：`mac+0x920`（`type` 指针）非 NULL 且 `mac+0x10`（`switch_index`）有效。
3. **`switch_obj+0x28`（capability 位集）来自 Ops 类**，不是内核；`net` 只是把它打印出来。
   若新平台要让 `switch print` 显示与官方一致的 capabilities，必须让选中的类与官方平台一致。

**因此本问题的准确答案是**：

- **「能否选中」⇒ 能**（改内核 `variant` 即可，谓词如上）；
- **「选中后能否工作」⇒ 只能到 `net` 的类语义为止**：类决定 `net` 用哪些 ioctl/cmd 与哪些本地桩，
  但**不能**让 `net` 产生它原本没有的 store 路径、菜单 handler、或新的 ioctl 子命令（见 §D）。

**对本板（EN7581）的具体建议**：官方在这块板上用的就是 `variant = 0x27`（`Mediatek`）。
若我方要「复刻官方」，`en7581_fp` 应保持 `variant = 0x27`、`id = 51`（0x33），
即 `switch_of_cfg_mt7531ae = {51, 39}` 原样，而不是换成别的 variant 去「借」别的类。

---

## §B 内核平台注册链（vendor `switch.ko` + 后端模块）

### B.1 `register_switch_type()` / `unregister_switch_type()` / `switch_find_type()` 语义

**符号与尺寸（`readelf -sW switch.ko`）**

| 符号 | 值（.text 内偏移） | 大小 | 绑定 |
|---|---|---|---|
| `register_switch_type` | 0x0568 | 28 | GLOBAL DEFAULT |
| `unregister_switch_type` | 0x0590 | 32 | GLOBAL DEFAULT |
| `switch_find_type` | 0x05b0 | 60 | GLOBAL DEFAULT |
| `switch_find_node` | 0x1480 | 348 | GLOBAL DEFAULT |
| `switch_find_node_next` | 0x1600 | 96 | GLOBAL DEFAULT |
| `switch_init_add_overhead` | 0x7ce0 | 1636 | GLOBAL DEFAULT |
| `switch_init_of` | 0x8388 | 124 | GLOBAL DEFAULT |
| `switch_init_of_port` | 0x7730 | 1260 | GLOBAL DEFAULT |
| `alloc_switchdev` | 0x0e40 | 188 | GLOBAL DEFAULT |

**`register_switch_type(struct switch_type *type)` @0x568（逐指令）**

```
0x568: ldr  x2, =&switch_type_list        ; x2 = &head (list_head)
0x56c: mov  x1, x2
0x570: ldr  x3, [x1, #16]!                ; x3 = head->next
0x574: str  x0, [x3, #8]                  ; head->next->prev = type
0x578: stp  x3, x1, [x0]                  ; type->next = head->next ; type->prev = &head
0x57c: str  x0, [x2, #16]                 ; head->next = type
0x580: ret
```

等价于 `list_add(&type->list, &switch_type_list)`：
- **头插（LIFO）**：最后注册的 type 在链首；
- **无锁**：厂商不加 mutex/spinlock；这意味着注册必须在任何查找发生之前完成（模块加载顺序敏感）；
- `struct list_head list` 位于 `switch_type+0x00`（`stp x3,x1,[x0]` 写 `+0x00/+0x08`）；
- `head` 是 `switch_type_list`，位于 `.data`，`head->next` 在 `head+0x10`。

**`unregister_switch_type()` @0x590**：标准 `list_del`，随后把 `type->list.next/prev` 写成
`0xdead000000000100` / `0xdead000000000122`（`LIST_POISON1/2`；反汇编：
`mov x1,#0x100; movk x1,#0xdead,lsl#48; add x2,x1,#0x22`）。

**`switch_find_type(int *id)` @0x5b0（逐指令）**

```
0x5b0: ldr  x2, =&switch_type_list
0x5b4: ldr  x1, [x2, #16]!         ; x1 = head->next
0x5b8: cmp  x1, x2 ; b.eq 0x5e4    ; 空链 -> return 0
0x5c0: ldr  w0, [x0]               ; w0 = *id
0x5c4: ldr  w3, [x1, #16]          ; w3 = type->id  (= +0x10)
0x5c8: cmp  w3, w0 ; b.ne 0x5d8
0x5d0: mov  w0, #1 ; ret           ; 命中 -> 1
0x5d8: ldr  x1, [x1] ; cmp x1,x2 ; b.ne 0x5c4
0x5e4: mov  w0, #0 ; ret           ; 未命中 -> 0
```

**语义**：`id` 在 **`switch_type+0x10`**；返回 **bool**（不是指针）；**线性遍历、无锁**；
**只比对 `id`，不比对 `variant`**。

> **重要推论**：`switch_find_type()` 是**后端自己**用来判断「我该不该建数据面」的，
> 而不是 `net` 或 `switch.ko` 核心用的。alder_eth `dp_load_work_fun`（`0x100a48:28`）：
> `if ((dp->cfg == 0) || (switch_find_type(&dp->id) & 1)) nss_data_plane_init(...)`。
> 即**后端先注册 type，再由自己的 work 线程用 `switch_find_type` 确认注册成功后才建数据面**。
> 这是一个「**注册 → 自检 → 建设备**」的两段式，不是「注册即建设备」。

### B.2 `switch_init_of()` 语义与 DT 契约

**签名**：`int switch_init_of(struct switch_mac *mac, struct device_node *np, const void *cfg)`
（从 `switch_init_of` @0x8388 反汇编 + alder_eth 调用点 `nss_data_plane_init:226`
`switch_init_of(lVar16 + 0x880, param_2, param_3)` 确定：`mac` 是 netdev priv 的 `+0x880`，
与 §A.1 中 `x19 = param_1+0x880` 完全一致）。

**逐指令（0x8388-0x8400）**

```
0x8388: stp x30,x19,[sp,#-48]!
0x838c: mov x19,x0                 ; x19 = mac
0x8390: mov x0,x1                  ; x0 = np
0x8398: mov x20,x1                 ; x20 = np
0x839c: mov x21,x2                 ; x21 = cfg
0x83a0: str x1,[x19,#152]          ; mac->of_node = np        (mac+0x98)
0x83a4: add x1,sp,#0x2a            ; out[6] for switch_get_mac
0x83a8: str wzr,[sp,#36]
0x83ac: stur wzr,[sp,#42]
0x83b0: strh wzr,[sp,#46]
0x83b4: bl  switch_get_mac         ; switch_get_mac(np, &sp[0x2a])
0x83b8: cbz x21, 0x83cc            ; cfg == NULL -> skip
0x83bc: ldr w0,[x21]     ; cfg[0]
0x83c0: str w0,[x19,#8]  ; mac->id (= +0x08) = cfg[0]
0x83c4: ldr w0,[x21,#4]  ; cfg[1]
0x83c8: str w0,[x19,#12] ; mac->variant (= +0x0c) = cfg[1]
0x83cc: ldr x1,=overhead_str
0x83d0: mov x3,#1 ; mov x4,#0
0x83d8: add x2,sp,#0x24
0x83dc: mov x0,x20
0x83e0: bl  of_property_read_variable_u32_array(np,"overhead",&local_c,1,0)
0x83e4: ldr w3,[sp,#36]            ; overhead (0 if absent)
0x83e8: add x2,sp,#0x2a            ; mac address bytes
0x83ec: mov x0,x19
0x83f0: mov x1,#0
0x83f4: bl  switch_init_add_overhead(mac, 0, &mac_addr, overhead)
0x83f8-0x8400: epilogue
```

**关键结论**：

1. `switch_init_of()` **不解析 `compatible`**！它只是把 `cfg`（后端从自己的 `of_device_id.data`
   里取出的 `{u32 id, u32 variant}`）写进 `mac+0x08` / `mac+0x0c`。
2. `compatible` 的解析发生在**后端模块**：alder_eth 的 `of_device_id` 是
   `{"qcom,ess-switch-ipq95xx", data}, {"qcom,ess-switch-ipq53xx", data}`（`.rodata` 字符串实证），
   hk_eth 同理；而 `rb,switch-*` 那 22 条是 **switch.ko 自己的** `switch_of_match`，
   只被 `switch_find_node()` / `switch_find_node_next()` 使用（见 B.2.2）。
3. **`cfg` 的第二个数就是 `variant`**，它最终通过 `0x89F0` 回给 `net`。
   **`cfg[0] = id` 与 `cfg[1] = variant` 是两个不同的数**，官方 `rb,switch-mt7531ae` 是 `{51, 39}`。

#### B.2.1 `switch_init_add_overhead()` @0x7ce0：真正的 type 绑定点

`switch_init_of()` 只填 `mac+0x08/+0x0c`，**真正把 `mac->type` 指向注册表里的 `switch_type` 实例
的是 `switch_init_add_overhead()`**：

```
0x7ce0: sub sp,sp,#0x50
0x7d08: str wzr,[x0,#4888]          ; mac+0x1318 = 0 (?)
0x7d0c: ldr x2,[x19,#160]           ; x2 = mac->type (mac+0xa0)
0x7d10: cbnz x2, 0x7e54             ; 已有 type -> 跳到 overhead 累加
0x7d14: ldp w1,w0,[x19,#8]          ; w1 = mac->id (+0x08), w0 = mac->variant (+0x0c)
0x7d18: cbnz w1, 0x82b4             ; id != 0 -> 走 id 路径
0x7d1c: cbz  w0, 0x7d24
0x7d20: str  w0,[x19,#8]            ; id == 0 且 variant != 0 -> mac->id = variant（兼容旧 DT）
0x7d24: ldr  x0, =&switch_type_list
0x7d2c: ldr  x2,[x1,#16]!           ; 遍历
0x7d38: ldr  w3,[x19,#8]            ; w3 = mac->id
0x7d3c: ldr  w4,[x2,#16]            ; w4 = type->id
0x7d40: cmp  w3,w4 ; b.ne 0x82d4    ; 不匹配 -> 下一个
0x7d48: ... 命中检查
0x7e08: ldr  w0,[x19,#20]           ; w0 = mac->tx_buffer_count (+0x14)
0x7e0c: str  x2,[x19,#160]          ; *** mac->type = type ***  (+0xa0)
0x7e10: subs x3,x0,#1 ; b.eq 0x7e38
0x7e18: clz  x3,x3 ; ...            ; 检查 tx_buffer_count 是否 2 的幂
0x7e30: cmp  x0,x1 ; b.ne 0x82e8    ; 非 2 的幂 -> printk + -EINVAL
0x7e38: mov  w1,#1 ; str w1,[x19,#168]   ; mac+0xa8 = 1
0x7e44: mov  x1,#-1 ; str x1,[x19,#192]  ; mac+0xc0 = -1
0x7e54: ldr  w0,[x2,#36]            ; type->fdb_size (+0x24)
0x7e5c: cbz  w0, 0x7e88
0x7e60: mov  w1,#0xdc0 ; bl __kmalloc
0x7e68: str  x0,[x19,#1264]         ; mac->fdb (+0x4f0)
0x82d4: ldr  x2,[x2] ; cmp x2,x1 ; b.ne 0x7d3c   ; 下一个链表节点
0x82dc: ... -> 0x7d54
0x7d54: mov  w20,#-2                ; -ENOENT
0x7d58: ldr  x1,[x19] ; ldr w0,[x1,#904]  ; ...
```

**语义总结**：

1. `mac->type` 的赋值条件是 **`type->id == mac->id`**（`+0x10` vs `+0x08`），
   **不是** `variant`。`variant` 只用于 `net` 侧选 Ops 类。
2. `mac->id == 0` 且 `mac->variant != 0` 时，会**把 variant 复制进 id**（兼容只给一个数的老 DT）。
3. `mac->tx_buffer_count`（`+0x14`）必须是 0 或 2 的幂，否则 `-EINVAL`。
4. 找不到匹配 id ⇒ **`-ENOENT` (-2)**，`switch_init_of` 返回该值，后端 `nss_data_plane_init`
   打印 `switch_init_of` 失败并放弃建 netdev（`0x1043f8:226-269`）。
5. `type->fdb_size`（`+0x24`）非 0 时才 `kmalloc(0xfdc0?)` —— 实际是 `__kmalloc(size, 0xdc0)`，
   即 `GFP_KERNEL`，大小 = `fdb_size`，存入 `mac+0x4f0`。

#### B.2.2 `switch.ko` 自己的 `of_match` 表（`.rodata+0x628`，22 条，每条 0xc8 字节）

**条目结构**（由 `.rela.rodata` 的 0xc8 步长 + relocation 目标确认）：
`struct { const char *compatible; const void *type; const void *data; ... }`，
其中 `+0x00` 是 compatible 指针、`+0xc0` 是 `data` 指针（指向 `.rodata` 里的 `{u32,u32}`）。

**完整表（重新验证，含 wp12s 未列全的第 9 条）**

| # | compatible | data 在 `.rodata` | `{id, variant}` |
|---|---|---|---|
| 0 | `rb,switch-98dx226s` | +0x18c0 | `{16, 27}` |
| 1 | `rb,switch-98dx8525` | +0x18a8 | `{17, 23}` |
| 2 | `rb,switch-98dx3255` | +0x18a0 | `{17, 29}` |
| 3 | `rb,switch-98dx2528` | +0x18b8 | `{16, 31}` |
| 4 | `rb,switch-98dx2521` | +0x18b0 | `{16, 46}` |
| 5 | `rb,switch-98cx8410` | +0x1898 | `{17, 32}` |
| 6 | `rb,switch-98dx4310` | +0x1890 | `{17, 25}` |
| 7 | `rb,switch-mv88e6341` | +0x1888 | `{33, 33}` |
| 8 | `rb,switch-mv88e6191x` | +0x1880 | `{28, 30}` |
| 9 | **`rb,switch`** | **无 relocation（data = NULL）** | **NULL** |
| 10 | `rb,switch-98dx7335` | +0x1878 | `{50, 36}` |
| 11 | `rb,switch-98dx7335m` | +0x1870 | `{50, 49}` |
| 12 | `rb,switch-98dx4550m` | +0x1868 | `{50, 43}` |
| 13 | `rb,switch-98dx3510` | +0x1860 | `{50, 37}` |
| 14 | `rb,switch-98dx3530` | +0x1858 | `{50, 42}` |
| 15 | `rb,switch-98dx3550` | +0x1850 | `{50, 38}` |
| 16 | `rb,switch-98dx1508m` | +0x1848 | `{50, 40}` |
| 17 | `rb,switch-98dx2556` | +0x1840 | `{50, 47}` |
| 18 | `rb,switch-98dx2588` | +0x1838 | `{50, 48}` |
| 19 | **`rb,switch-mt7531ae`** | +0x1830 | **`{51, 39}`** |
| 20 | `rb,switch-alder-ppe` | +0x1828 | `{41, 41}` |
| 21 | `rb,switch-atheros8327` | +0x1820 | `{7, 7}` |
| — | `{ }` 终止 | — | — |

> **与 wp12s §B 的差异**：wp12s 已列出 #9 `rb,switch` 为 NULL data，本波复核**确认**，
> 并补上 wp12s 注释里 `switch_cfg_mv88e6191x = {28,30}`（wp12s 正文写 `{28,30}`、代码注释写
> `{17,23}` 的笔误已澄清）。**`rb,switch` 的 NULL data 意味着：**
> 若 `switch_init_of(mac, np, NULL)` 被调用，`mac->id`/`mac->variant` 保持未初始化（0），
> 随后 `switch_init_add_overhead` 走「id==0 且 variant==0」⇒ 遍历链表找 `type->id == 0`
> ⇒ 只有 prestera_dx_mac 的 `id=0`（见 B.3）会命中。**这是一条容易踩的隐式绑定路径。**

**`switch_find_node()` @0x1480（DT 树遍历器，不是 netdev 查找）**

```
0x1494: mov x23,x1                   ; x23 = data_out
0x1498: cbnz x0, 0x14ac
0x149c: ldr x0,=of_root ; ldr x0,[x0] ; bl of_node_get
0x14ac: ldr x0,=switch_of_match      ; ".rodata+0x628"
0x14b4: bl of_match_node
0x14b8: mov x21,x0
0x14bc: cbz x0, 0x1524               ; 未命中 -> 走子节点
0x14c0: bl of_node_get
0x14cc: cbz x23, 0x14d8
0x14d0: ldr x0,[x21,#192]            ; of_device_id.data (+0xc0)
0x14d4: str x0,[x23]                 ; *data_out = match->data
0x14e8: cbz x20, 0x14f8
0x14ec: printk("%s: no matching node found\n","switch_find_node")
```

**语义**：从 `from`（或 `of_root`）开始，**先测自身，再 DFS 子节点，再回溯父节点**，
对每个节点 `of_match_node(&switch_of_match, np)`；命中后把 `match->data`（即 `{id,variant}` 指针）
交给调用者。**这个函数只被 `switch_find_node_next()`（0x1600）调用**（`0x101ca0.c:30`），
而 `switch_find_node_next` 又被 `switch_init_of_port` 之外的 DT 侧代码使用。
**它不是 `net` 的入口，也不参与 `mac->type` 绑定。**

### B.3 后端如何注册：platform_driver vs module_init

**两类后端，模式不同：**

**类型 A：`register_switch_type()` + 自建 netdev（alder_eth / hk_eth 模式）**

```
module_init:
  └─ nss_alder_module_init (.init.text)          [alder_eth 符号值 0x0, 584 字节]
       ├─ dts_of_machine_is_compatible(NULL,"qcom,ipq5332"/"qcom,ipq9574")
       ├─ get_hcfg(0x17,0) 读板型
       ├─ mdio_init / mdio_addr_fixup / mdio_scan_devices / uniphy_init
       ├─ ppe_init()                               [0xc4c8, 5604 字节]
       │    └─ ... → switch_alder_ppe_init()       [0x11a28]
       │         └─ register_switch_type(&alder_switch_type @.data+0x22f0)
       ├─ edma_module_init()
       └─ __platform_driver_register(&nss_alder_module_dp_probe_driver)
            └─ probe = nss_alder_module_dp_probe   [0x100978, 20 字节]
                 └─ dts_load_data_planes_delayed()
                      └─ dp_load_work_fun()        [0x100a48]
                           ├─ switch_find_type(&dp->id)      ← 自检
                           └─ nss_data_plane_init(dp, np, cfg)  [0x1043f8]
                                ├─ alloc_switchdev(index, 0x5380, 4)   ← 建 switch%d netdev
                                ├─ register_netdevice(dev)
                                └─ switch_init_of(dev+0x880, np, cfg)  ← 填 id/variant
                                     └─ switch_init_add_overhead(...)
                                          └─ mac->type = 匹配 id 的 switch_type
```

**关键点**：
- `platform_driver` 的 probe **不是** type 注册点，是**数据面建 netdev** 点；
- `register_switch_type` 在 `ppe_init()` 的尾部（`0x10c858:949` `switch_alder_ppe_init()`），
  **早于** `__platform_driver_register`（`0x142390` 里 `ppe_init` 之后才是
  `__platform_driver_register(&PTR_nss_alder_module_dp_probe_00118100,...)`）；
- **顺序 = register_switch_type → platform_driver_register → probe → find_type → alloc_switchdev
  → switch_init_of**。这五步的顺序是硬约束（find_type 依赖已注册）。

**类型 B：只 `register_switch_type()`，不建 netdev（ath8327 / marvell_amethyst / prestera_dx_mac）**

```
ath8327 init_module:                       [符号值 0x0, 84 字节]
  ├─ register_switch_type(&ath8327_switch_type @.data+0x1c8)
  ├─ of_machine_is_compatible("qcom,ipq5332") → 换 phy ops
  └─ printk(...)

ath8327 cleanup_module:
  └─ unregister_switch_type(&...)
```

这类模块假定 **host 网卡驱动（alder_eth / hk_eth / mvpp2 / al / bnxt_en）会调 `switch_init_of()`**，
它们自己只贡献 `switch_type` 实例与 ops 表。**`mvpp2`/`al`/`bnxt_en` 连
`register_switch_type` 都不 import，只 `UND switch_init_of`**——它们是纯 host。

**类型 C：ppp/misc 等无关模块**：不参与。

### B.4 厂商出货的后端模块清单（含 hash）

**全树扫描（`find . -name '*.ko'` + `readelf -sW | grep 'UND register_switch_type'`）的结果：
**恰好 5 个模块**：

| 模块 | sha256 | 注册的 `switch_type` 实例数 | `id` 值 | 模式 |
|---|---|---|---|---|
| `alder_eth.ko` | `9ce5de7a…36b8` | 1（`.data+0x22f0`） | **41 (0x29)** | A（host + type） |
| `hk_eth.ko` | `c33cb458…0bea` | 1（`.data+0x1338`） | **22 (0x16)** | A（host + type） |
| `ath8327.ko` | `5814be51…7b21` | 1（`.data+0x1c8`） | **7 (0x07)** | B（纯 type） |
| `marvell_amethyst.ko` | `4a7dfbbb…8acc` | **3**（`.data+0x1b0/0x360/0x510`） | **28 (0x1c)、35 (0x23)、33 (0x21)** | B（纯 type） |
| `prestera_dx_mac.ko` | `ba3650fe…61a4` | **2**（`.data+0x680/0x8d0`） | **16 (0x10)、17 (0x11)** | B（纯 type，**但填了 +0x1a0/+0x1a8**） |

**只 `UND switch_init_of` 而不注册 type 的 host 模块**（模式 C）：
`mvpp2.ko`（`ac526f45…3f31`）、`al.ko`（`ebb01da5…430c`）、`bnxt_en.ko`（`b4bcafd8…6ded`）。
它们调用 `switch_init_of()` 来「认领」别人注册的 type。

> **`mtk_eth.ko` 的澄清**：`mtk_eth.ko` **既不注册 type、也不调 `switch_init_of`**。
> 它只 `UND alloc_switchdev`（伪代码 `0x118078` 是 `halt_baddata()` 的 EXTERNAL 桩，
> 不是实现）。因此 **MediaTek MT7531AE 的内核注册完全由 `switch.ko` 的
> `rb,switch-mt7531ae` compatible + 后端模块（若存在）完成；本板上没有独立 MediaTek 后端模块**。
> 这与本板实测一致（`switch1 MediaTek-MT7531AE`，内核侧只加载 `switch.ko` + 我方 `en7581_fp.ko`）。

### B.4.1 **修正 wp12s §0 的一条结论：`+0x1a0/+0x1a8` 并非「厂商全部后端为 NULL」**

`prestera_dx_mac.ko` 的两个 `switch_type` 实例**显式填了 `+0x1a0`/`+0x1a8`**：

| 偏移 | `id=16 (0x10)` @.data+0x680 | `id=17 (0x11)` @.data+0x8d0 |
|---|---|---|
| `+0x198` | NULL | NULL |
| `+0x1a0` | **`pdx_netlink_rx`** | **`pdx_netlink_rx`** |
| `+0x1a8` | **`pdx_netlink_rx_port`** | **`pdx_netlink_rx_port`** |

证据：`prestera_dx_mac.ko` 的 `.rela.data` @0x680+0x1a0 / @0x680+0x1a8 / @0x8d0+0x1a0 / @0x8d0+0x1a8
均为 `R_AARCH64_ABS64` 指向上述符号；`ac3_register` @0x1a850 与 `bc2_register` @0x2fac0
是该模块内两个 `register_switch_type` 调用点（均以 `br` 尾调用）。

**这条修正的含义**：

1. **`+0x1a0/+0x1a8` 是真实存在且可达的 NETLINK-31 槽**，不是「永远 NULL 的死代码」。
   它们只在**同时满足**「`switch_netlink_rx` 收到 op 0..3/4」与「`type->+0x1a0/+0x1a8 != NULL`」
   时被调用（`0x4670` 反汇编：op 0..3 → `type+0x1a0`，op 4 → `type+0x1a8`）。
2. **wp12s §0 的判定「NETLINK-31 不可达芯片」在「本板 + `en7581_fp`」语境下仍然成立**
   （因为 `en7581_fp` 没填这两槽），但**不能推广为「厂商所有后端都为 NULL」**。
   正确的表述是：**alder/hk/ath/marvell 四个后端不填；prestera 填**。
3. **对我方的直接启示**：若将来需要 NETLINK-31 数据面，`prestera_dx_mac.ko` 是**唯一**可参照的
   官方实现（`pdx_netlink_rx` / `pdx_netlink_rx_port`）。但由于 `net` 侧 Music 家族
   （0x40..0x54）在本板 variant=0x27 下不激活，**即使填了这两槽，本板也没有 net 侧的发送者**。
   因此这条修正**不改变**「本板 NETLINK-31 不可用」的结论。

### B.5 `switch_type` 实例的内存布局（vendor alder 实测，用作 ABI 参照）

`alder_eth.ko` 的 `switch_type` 在 `.data+0x22f0`（`switch_alder_ppe_init` 的
`ldr x0,=.data+0x22f0` relocation 证实）。逐字段（`.rela.data` 全部 253 条 relocation 中
落在 0x22f0..0x24a0 的 33 条）：

| 偏移 | 值 / 目标 | 说明 |
|---|---|---|
| `+0x000` | 0 | `list.next`（运行时由 `list_add` 填） |
| `+0x008` | 0 | `list.prev` |
| `+0x010` | **0x29 (41)** | **`id`** |
| `+0x014` | 1 | `tx_reserve` |
| `+0x018` | 0 | `overhead` |
| `+0x01c` | **1** | `flags`（bit0 = `supports_gmii`） |
| `+0x020` | **0x23ee (9198)** | `max_l2mtu` |
| `+0x024` | 0 | `fdb_size` |
| `+0x028` | 0 | `bond_count` |
| `+0x02c` | 0 | `vlan_bitmap_size` |
| `+0x030` | 0 | `flags2` |
| `+0x034` | 0 | reserved |
| `+0x038` | `.rodata+0x1fa8` | `queue_map`（全 0 ⇒ 空表） |
| `+0x040` | `.data+0x24a0` | **`phy_ops` = &`phy_ops_store`（自引用！）** |
| `+0x048` | `ppe_ops_set_bandwidth` | 槽 0x48 |
| `+0x050` | `ppe_ops_set_switched` | |
| `+0x058` | **NULL** | `set_isolation`（alder 不实现） |
| `+0x060` | `ppe_ops_set_enabled` | |
| `+0x068` | `ppe_ops_set_mac_address` | |
| `+0x070` | NULL | |
| `+0x078` | `edma_alder_switch_port_xmit_fast` | `port_xmit_fast` |
| `+0x080` | `ppe_ops_link_changed` | |
| `+0x088` | `ppe_ops_info` | |
| `+0x090` | `ppe_ops_set_stp` | |
| `+0x098` | `ppe_ops_set_bridge` | |
| `+0x0a0` | `ppe_ops_set_aging` | |
| `+0x0a8` | `ppe_ops_set_opts` | |
| `+0x0b0` | `ppe_ops_port_flush` | |
| `+0x0b8` | `ppe_ops_port_add_vlan` | |
| `+0x0c0` | `ppe_ops_port_del_vlan` | |
| `+0x0c8` | `ppe_ops_port_set_vlan_opts` | |
| `+0x0d0` | NULL | `flush_vlan` |
| `+0x0d8` | NULL | `mdb_set` |
| `+0x0e0` | NULL | `mdb_update` |
| `+0x0e8` | NULL | `update_mc_flooding` |
| `+0x0f0` | NULL | `bond_flush` |
| `+0x0f8` | NULL | `bond_add` |
| `+0x100` | NULL | `bond_set_state` |
| `+0x108` | `ppe_ops_fdb_set` | |
| `+0x110` | **NULL** | `fdb_get`（alder 也不实现！） |
| `+0x118` | `ppe_ops_init` | |
| `+0x120` | `ppe_ops_cleanup` | |
| `+0x128` | `ppe_ops_reset` | |
| `+0x130` | NULL | `check` |
| `+0x138` | NULL | `stop` |
| `+0x140` | `ppe_ops_rx` | |
| `+0x148` | `ppe_ops_rx_fast` | |
| `+0x150` | `ppe_ops_set_l2mtu` | |
| `+0x158` | `ppe_ops_set_mirror` | |
| `+0x160` | NULL | `set_mirror_port` |
| `+0x168` | `ppe_ops_read` | |
| `+0x170` | `ppe_ops_write` | |
| `+0x178` | `ppe_ops_update_stats` | |
| `+0x180` | NULL | `dump` |
| `+0x188` | NULL | `dump2` |
| `+0x190` | NULL | `self_test` |
| `+0x198` | **NULL** | `ioctl` |
| `+0x1a0` | **NULL** | `reserved_1a0` |
| `+0x1a8` | **NULL** | `reserved_1a8` |
| `+0x1b0` | `phy_default_ops`（phy_ops_store 的第 0 项） | |

**对照 `hk_eth`（id=0x16）**：槽填充**完全同构**，差别只有 `max_l2mtu` 与 `+0x190`
（hk 有 `hk_ppe_debug`，alder 无），以及 `+0x1a0/+0x1a8` 同样 **NULL**。
**对照 `ath8327`（id=0x07）**：多填了 `+0xd8/+0xe0/+0xe8/+0xf0/+0xf8/+0x100`（IGMP/bond 全套），
`+0x130` 填 `ath8327_start`，`+0x190` 填 `ath8327_debug`；`+0x1a0/+0x1a8` 仍 **NULL**。

> **结论（已修正）**：`+0x1a0`/`+0x1a8` **不是**「厂商全部 NULL」：
> - `alder_eth`（0x29）、`hk_eth`（0x16）、`ath8327`（0x07）、`marvell_amethyst`（0x1c/0x23/0x21）
>   这 4 个模块的 6 个实例：**全 NULL**；
> - **`prestera_dx_mac`（0x10/0x11）的两个实例全部填入 `pdx_netlink_rx` / `pdx_netlink_rx_port`**（§B.4.1）。
>
> wp12s §0 写作「厂商全部后端为 NULL」应更正为「**除 prestera 外**全部 NULL」。
> 该更正**不改变**本板结论：`net` 在 variant=0x27 下不激活 Music 家族（0x40..0x54），
> 因此即使我方填了这两槽，也没有 net 侧发送者。
>
> **与 wp12v §0 的关系（重要，避免误读）**：wp12v 的判定是「**在我方冻结的 `switch.ko` 上**，
> `sw_handle_msg()` 从不调用 `+0x1a0/+0x1a8`，所以填了也不可达」。这是**我方冻结代码**的约束，
> **不是官方二进制**的约束。官方 `switch.ko` 的 `switch_netlink_rx` @0x4670 **确实**会调用
> （`0x4808 ldr x2,[x1,#424]` → `0x4814 blr x2`；`0x482c ldr x2,[x0,#416]` → `0x4844 blr x2`），
> 且 prestera 确实填了。两条判定并存、不矛盾：
> - **官方二进制 + prestera 后端**：NL-31 可达；
> - **我方冻结 `switch.ko` + `en7581_fp`（照 alder 留 NULL）**：不可达。
> 按「未知行为以官方二进制为准」的治理原则，**若将来本板需要 NL-31，正确做法是
> 在 `switch_nl.c` 补分派（S-1 豁免）+ 在 `en7581_fp` 补两槽**，参照物就是 prestera。

---

## §C 注册行为等价清单（我方扩展必须逐条复刻）

编号 `R-nn`；每条给出「官方行为」「证据」「我方对策」「可验证方式」。
**R-01..R-12 为内核侧，R-13..R-22 为用户态/系统集成侧。**

### 内核侧

**R-01 注册顺序：先 `register_switch_type`，后 `platform_driver_register`**

- 官方：`nss_alder_module_init` 里 `ppe_init()`（内部尾部调 `switch_alder_ppe_init()` →
  `register_switch_type`）**先于** `__platform_driver_register`。
- 证据：alder_eth `.init.text` 反汇编（`0x142390` 伪代码，`ppe_init` 在上、`platform_driver_register`
  在下）；`0x10c858:949` `switch_alder_ppe_init()` 在 `ppe_init` 返回前执行。
- 我方：`en7581_fp` 的 `module_init` 必须先 `register_switch_type(&en7581_switch_type)`，
  再 `platform_driver_register(&en7581_fp_driver)`（或反过来也行，只要 `probe` 里 `switch_init_of`
  之前 type 一定在链表里；但**复刻官方 = register 在前**）。
- 验证：`dmesg` 里 `register_switch_type` 的 printk 早于 `en7581_fp ready`。

**R-02 `switch_type.id` 用 `switch_of_cfg[0]`，`variant` 用 `switch_of_cfg[1]`**

- 官方：`switch_init_of(mac,np,cfg)` → `mac->id = cfg[0]`、`mac->variant = cfg[1]`（`0x83bc-0x83c8`）。
- 证据：`rb,switch-mt7531ae` 的 cfg = `{51, 39}`（`.rodata+0x1830`）。
- 我方：`en7581_switch_type.id = 51`，`variant` 由 DT 的 `rb,switch-mt7531ae` 提供（39）。
  **不要**把自己平台写成新 compatible + 新 cfg，除非同时接受 `net` 会打印 `variant=新值`。
- 验证：`0x89F0` 回 39，`0x89F1` 回 0。

**R-03 `mac->type` 的绑定键是 `id`，不是 `variant`**

- 官方：`switch_init_add_overhead` 用 `ldr w3,[x19,#8]`（id）对 `ldr w4,[x2,#16]`（type->id）比较；
  不匹配 → `-ENOENT`。
- 证据：`0x7d38-0x7d44`、`0x82d4`、`0x7d54`（`w20 = -2`）。
- 我方：`en7581_switch_type.id` 必须等于 DT cfg 的 `[0]`（51）。
- 验证：`init_add_overhead ret=0`；`init ret=-19/-2` 说明 id 不匹配。

**R-04 `mac->id == 0 && mac->variant != 0` 时 variant 会覆盖 id**

- 官方：`0x7d18 cbnz w1, 0x82b4`（id≠0 跳过）；`0x7d20 str w0,[x19,#8]`（id=variant）。
- 证据：同上。
- 我方：若走「只给 variant 的旧 DT」，会隐式把 39 当 id，**找不到任何 type**（因为没有 id=39 的
  type）。**必须两个数都给**。
- 验证：见 R-03。

**R-05 `tx_buffer_count` 必须是 0 或 2 的幂**

- 官方：`0x7e10-0x7e34`，非 2 的幂 → `printk` + `-EINVAL`（`0x82e8`）。
- 我方：`en7581_switch_type.tx_reserve` 与 `mac->tx_buffer_count` 的关系需对齐
  （我方 `alloc_switchdev` 里没有显式设 `tx_buffer_count`，需要确认走 0 分支）。
- 验证：`init ret != -22`。

**R-06 `switch_type` 的 `list` 在 `+0x00`、`id` 在 `+0x10`，`register` 无锁头插**

- 官方：`0x568-0x580`；`0x5b0-0x5e8`。
- 我方：`struct switch_type` 字段顺序不能改（我方 `switch.h:296-297` 已对齐）。
- 验证：`register_switch_type` 后 `switch_find_type(&id)` 立即为真。

**R-07 `switch_find_type()` 返回 bool，只比 `id`**

- 官方：`0x5b0` 命中 `mov w0,#1; ret`，未命中 `mov w0,#0; ret`。
- 我方：后端自检用 `if (!switch_find_type(&id)) return -ENODEV;`（复刻 alder `dp_load_work_fun`）。
- 验证：`dmesg` 里 `en7581_fp: switch_type id 51 registered`。

**R-08 ops 表的槽位偏移必须与 `switch.h` 完全一致（`+0x1b0` 是 `phy_ops_store`）**

- 官方：alder `.data+0x22f0` 的 `+0x40` 指向 `.data+0x24a0`（**自身 +0x1b0**），
  即 `type->phy_ops = &type->phy_ops_store`，而 `phy_ops_store.default_ops = &phy_default_ops`。
- 证据：`.rela.data` @0x2330 → `.data+0x24a0`；@0x24a0 → `phy_default_ops`。
- 我方：`en7581_switch_ops.c` 已如此写（`phy_ops = &en7581_switch_type.phy_ops_store`）。
  **不能省**：`switch_port_create` 无条件 `port->phy.ops = type->phy_ops`（`switch_port.c:2540`）。
- 验证：`type->phy_ops == &type->phy_ops_store` 且 `default_ops != NULL`。

**R-09 `+0x1a0` / `+0x1a8`：本板保持 NULL；prestera 是唯一官方例外**

- 官方：`alder_eth`(0x29)、`hk_eth`(0x16)、`ath8327`(0x07)、`marvell_amethyst`(0x1c/0x23/0x21)
  共 6 个实例 **全 NULL**；`prestera_dx_mac`(0x10/0x11) 2 个实例**全部填入**
  `pdx_netlink_rx`/`pdx_netlink_rx_port`（§B.4.1）。
- 我方：`en7581_fp` 的目标族是 0x29（PPE 家族语义），对应参照物是 `alder_eth` ⇒ **保持 NULL**。
  **不要**因为「prestera 填了」就去填——`net` 在本板 variant=0x27 下不会发 Music 家族的 NL-31 消息，
  填了就是死代码，且会偏离官方 alder 模板。
- 验证：`readelf -rW en7581_fp.ko | grep -E "1a0|1a8"` 无输出（与 alder 一致）。

**R-10 `fdb_get` 官方 alder 也不实现（`+0x110 = NULL`）**

- 官方：alder `+0x110` 无 relocation（§B.5）；hk 同样无。
- 我方：wp12v 已实现 `en7581_ops_fdb_get`（`2d91ac48…`），**这是超出官方的增强**。
  若目标是「逐位复刻官方」，应保留但在文档里标注 `deviation`；若目标是「本板可用」，
  则保留（因为 `net` 会调 0x89FE sub 11）。
- 验证：wp12v §5 表 c 已 PASS。

**R-11 `max_l2mtu` / `flags` / `overhead` 的官方值**

- 官方 alder：`max_l2mtu = 0x23ee (9198)`、`flags = 1`、`overhead = 0`、`tx_reserve = 1`、
  `fdb_size = 0`、`bond_count = 0`、`vlan_bitmap_size = 0`、`flags2 = 0`、`queue_map` 全 0。
- 我方：`en7581_switch_ops.c` 的 `.max_l2mtu = EN7581_L2MTU_MAX`、`.flags = 1`、
  `.tx_reserve = 1`、其余 0 —— **与官方同构**，仅 `max_l2mtu` 数值需按 EN7581 实际 MTU 决定，
  并在文档里记为 `platform-specific`。
- 验证：`switch print` 的 `l2mtu` 字段。

**R-11b `switch_type.id >= 0x34` 会被 `switch_port_create` 直接拒绝（-EINVAL）**

- 官方：`switch_port_create`（Ghidra `0x102800`）`0x102800.c:90` `if (uVar17 < 0x34)` 才继续建端口；
  否则 `printk("unknown switch family %d\n")` 并返回 `-0x16 (-ENODEV)`。
- 证据：伪代码 `0x102800.c:90,248-252`；该函数是 `switch_init_of_port` 的端口创建内核。
- 我方：`en7581_switch_type.id` 必须 **< 0x34**；51 (0x33) 是官方给 mt7531ae 的值，恰好合法
  （0x33 < 0x34）。**这条上限比看起来更关键**：`id=0x34` 会静默不建端口。
- 验证：`switch_init_of_port` 返回 0 且 `mac->port_count > 0`。

**R-11c `type->id ∈ {4..8, 0x16}` 时端口号整体 +1**

- 官方：`switch_port_create` 里 `if ((id>=4 && id<=8) || id==0x16) id++`（伪代码 `0x102800.c:82-87`；
  我方 `switch_port.c:2510-2512` 同构）。
- 我方：`id=51` 不命中该集合 ⇒ **不需要偏移**，端口号原样。
- 验证：DT `reg` 与 `ports_by_id[]` 下标一致。

**R-12 DT 侧：我方 `en7581_fp` 的 `of_device_id` 是 `rb,eth-en7581-fp`（host），
`switch.ko` 的 `rb,switch-mt7531ae` 是 switch 节点**

- 官方：alder_eth 用 `qcom,ess-switch-ipq95xx`/`ipq53xx`（**不是** `rb,switch-*`）；
  `rb,switch-*` 只属于 `switch.ko` 的 `switch_of_match`。
- 我方：`en7581_fp_of_match = "rb,eth-en7581-fp"`（wp12s §E），`switch.ko` 侧 DT 节点
  `compatible = "rb,switch-mt7531ae"`（wp12e §1）。
- **复刻要点**：host 驱动与 switch 节点的 compatible **必须分开**，且 switch 节点的
  compatible 必须命中 `switch.ko` 的 22 条表之一（否则 `switch_init_of` 拿到 NULL cfg）。
- 验证：`switch_init_of` 的 `cfg` 非 NULL（`dmesg` 里 `init_add_overhead` 打印 id）。

### 用户态 / 系统集成侧

**R-13 `net` 的 variant 只来自 `0x89F0`，不来自 DT / store**

- 官方：`FUN_00063410:147` → `FUN_00063290:25-29`。
- 我方：**不修改 net** 时，只能通过内核 `mac+0x0c` 影响它。这正是「内核侧可扩展、用户态不可扩展」
  的分界线。
- 验证：`net` 的 `SwitchFactory: switch type 39 - MediatekSwitchOps` 打印。

**R-14 `net` 的 index 只来自 `0x89F1`**

- 官方：`FUN_00063410:84-86`。
- 我方：`alloc_switchdev(index,...)` 的 `index` 决定 `switch%d` 名字与 `0x89F1` 回包。
- 验证：`switch print` 的 `name:` 字段。

**R-15 `0x89FA` 的 16 字节描述符必须由内核填**

- 官方：`{stat_group_count, port_bitmap_lo | port_bitmap_hi<<16, 0,0,0,0}`（`0x107240.c:309-312`）。
- 我方：`en7581_fp` 需保证 `mac+0x35c0` 与 `mac+0x940/0x944` 在 `switch_init_of` 后有效。
- 验证：`0x89fa ret=0 desc=...`（wp12z2 已实测 `desc=00000000 ffffffff`）。

**R-16 `.mem` 的 handler id 映射是固定的，不能新增**

- 官方：`/interface/ethernet` 下的 `switch` 子记录 `+0x70 = 0xffff<handler><program=0x14>`，
  handler ∈ {0x33,0x34,0x35,0x36,0x37}（S1）与 {0x40..0x54}（Music）、{0x72..0x7e}（QoS）。
- 证据：wp12e §2.2 表；`net` 主函数 `FUN_00024cbc:441/465/473/483/501` 注册 0x33..0x37，
  `FUN_00084c80` 注册 0x40..0x54，`FUN_001769bc` 注册 0x72..0x7e。
- 我方：**不能**通过改 `.mem` 让新 handler 生效——`net` 里没有对应 `addHandler`。
  唯一可用的是「让已注册的 handler 在**正确 variant** 下走到真实后端」。
- 验证：`parser` 侧 `bad command name` vs `no such switch`（wp12w §0 已区分）。

**R-17 `switch-config` 的 store 路径与字段布局是固定的**

- 官方：`/nova/store/net/switch-config`（`0x24cbc:406`），记录 0x4c 字节
  （`0x2b62c:110` `malloc(0x4c)`），字段：`+0x2c` variant/flags、`+0x34` MAC、
  `+0x3c` l2mtu、`+0x40` mtu、`+0x30` index（`0x2b62c:118-141`）。
- 我方：新平台若要在 `switch print` 里出现，只能写这条 store 记录（由 `.mem`/`parser` 或
  `net` 的 add 分支创建），不能新增 store 路径。
- 验证：`/nova/store/net/switch-config` 在 guest 里可见。

**R-18 `0x89FE` 的完整子命令→内核槽 映射（本波逐分支反汇编复核）**

`switch_ioctl` @0x6e2c 的 `0x89FE` 子命令分派（`local_d4` = payload word0 = sub）：

| sub | 内核落点（vendor 反汇编） | 语义 | 官方 alder 槽 |
|---|---|---|---|
| 0 | `port = mac->ports_by_id[payload.b2]`（0x7090-0x7098）；`port->mac->type->+0x198`（0x70a0-0x70ac，`ldr x0,[x0,#408]`）→ 6 参数调用（0x7144-0x7164：`mac, arg>>24, arg&0xffff, a4, a5`） | **通用 port ioctl** | `+0x198` = **NULL** |
| 2 | `0x71dc-0x7204`：`mac+0x52b8 = payload.word`（`b912b801 str w1,[x0,#4792]`，即 `mac->bridge_id`），再调 `type->+0x98`（`ldr x2,[x0,#152]`，参数 `mac, &mac->bridge_id`） | **set_bridge** | `+0x98` 已实现 |
| 3, 4, 5 | `0x7008-0x708c`：`type->+0xb8`（`ldr x2,[x1,#184]`）或 `+0xc0`（`ldr x3,[x1,#192]`），对 `[start..end]` 区间逐 VID 调用 | **VLAN add/del 批量** | 已实现 |
| 7 | `0x6fb8` → `type->+0xd0` | VLAN flush 批量 | **NULL** |
| 9 | `0x6f9c` → `type->+0xa0` | set_aging | 已实现 |
| 10 | **`0x6e44: cmp w0,#0xa; 0x6e48: b.eq 0x6e70` → `0x6e70: b 0x6c10`（`memset(sp+0x4c,0,8); return -EINVAL`）** | **主设备路径显式拒绝** | — |
| 11 | `0x6e78` → `type->+0x110`（`ldr x0,[x0,#272]`），copy 9 字节键 + 24 字节输出 | **fdb_get** | **NULL** |
| 其它 | `0x6e70` → `b 0x6c10` | 拒绝 | — |

> 证据：`0x6e2c-0x6e74`（子命令边界）、`0x7090-0x7178`（sub 0）、`0x717c-0x7210`（sub 2）、
> `0x7008-0x708c`（sub 3/4/5）、`0x6e78-0x6ec4`（sub 11）。

> **重要更正**：本波反汇编证实 **`0x89FE` sub 10 在内核 `switch_ioctl`（主设备路径）上是
> 「显式拒绝」**（`0x6e44: cmp w0,#0xa; 0x6e48: b.eq 0x6e70` → `0x6e70: b 0x6c10`，
> 即 `memset` + `-EINVAL`）。sub 10 的真正实现只在 **per-port netdev 的 `switch_port_ioctl`**
> （`0x644c`，`switch_port_ioctl+0x2ec`）里：它 `copy_from_user` 16 字节到 `port+0xfb0`（`0x64a8-0x64b0`），
> 再调 `0x5060`（**`switch_port_set_isolation` 的内部实现**，字符串 `"%s: set isolation from %d to %d\n"`
> 在 `.rodata.str1.8+0x3f0`），最终落到 `type->+0x58 set_isolation`。
> **wp12s §2.3 把 sub 10 归到「主设备 `+0x58`」是准确的；本文补充「主设备路径显式拒绝、
> per-port 路径才生效」这一区分。**
>
> **我方对策**：`net` 的 `FUN_00066430:44` 用 `0x89fe sub 10` 发隔离位图，
> 但它发往 **端口 netdev**（`FUN_000611a4` 取到的 `port->dev` 的 ifname），不是 switch0。
> 因此 `en7581_fp` 的 `+0x58` 若为 NULL，该 ioctl 在内核侧仍是「per-port 路径 → NULL 检查 → 静默返回」，
> 与官方 alder 行为一致。

**R-18b `0x89FE` 的 4 个 net 侧调用点（复核 wp12s）**

| 调用点 | 目标 netdev | sub | 语义 | 内核落点 |
|---|---|---|---|---|
| `FUN_00066430:44` | port dev | 10 | 16 字节隔离位图 | per-port → `+0x58` |
| `FUN_00067714:36` | port dev | 1 | STP（arg 0x83） | per-port → `+0x90` |
| `FUN_0006fd8c:40` | port dev | 1 | STP（arg 0x83） | per-port → `+0x90` |
| `FUN_0006a430:290` | switch0 | 11 | FDB 查询 | `+0x110` |

**R-18c `0x89F2` / `0x89F3`（端口速率读写）是本板必经路径，必须实现**

- 官方：`net` 的 Mediatek 端口类槽 3（`0x8e80c` → `0x8e740`）**无条件**发两条：
  `0x89F3 (tx rate)` 与 `0x89F2 (rx rate)`，目标 netdev 是**端口 dev**，不是 switch0。
- 内核：`switch_port_ioctl` @0x6160 的 `0x89F2`（@0x6924，读 `port+0x71c`）
  与 `0x89F3`（@0x68f8，写 `port+0x71c`），二者都调 `port->phy.ops->+0x48`
  （`port+0x880+0x48`），即 `struct switch_phy_ops` 的某个槽。
- 我方：`en7581_fp` 的 `phy_ops_store` 必须填该槽（否则 `cbz x3` 直接跳过，
  `net` 侧得到 `-EINVAL`）；`max_l2mtu` / `flags` 与速率无关。
- 验证：`ioctl(port_dev, 0x89F3, &{0, speed})` 返回 0；`0x89F2` 回读同值。

**R-19 `0x89F8/0x89F9` 的批量上限是硬编码的 24 / 10**

- 官方：`switch_ioctl` `0x89F9` 分支 `if (0x18 < local_d4) { printk("switch: no more than 24 reg writes
  in one batch\n"); BUG(); }`（伪代码 `0x107240.c:314-322`）；`0x89F8` 批量 `0x18 < local_d0`
  → `printk("switch: no more than 10 reg read in batch\n"); BUG();`（伪代码 `0x107240.c:415-424`）。
- 我方：`en7581_ops_read/write` 必须能承受**单次最多 24 写 / 10 读**（含批内重复），
  并在 `net` 侧做批量时保持顺序。
- 验证：`0x89f9` 批量写 24 对寄存器不 panic。

**R-20 `0x89F8` 的 `local_d0 == 0` 语义是「单读」**

- 官方：`if (local_d0 == 0) { local_d4 = (*pcVar15)(mac, local_d4); goto reply; }`
  （伪代码 `0x107240.c:360-364`）。
- 我方：`en7581_ops_read(mac, reg)` 返回单值。
- 验证：`0x89f8` 单读返回 `{val,0}`。

**R-21 `net` 的 `ifreqDataIoctl` 用 `ifname` 字符串，不是 ifindex**

- 官方：`FUN_00029dd4`/`FUN_00029d90`/`FUN_00060384`/`FUN_000603d4` 全部以
  `*(switch_obj+100)+0xc`（即 `ifname` 的 `std::string` 数据）作为 ioctl 的 `ifr_name`。
- 我方：`alloc_switchdev` 必须让 netdev 名与 `switch_obj+0x0c` 的 `"switch%d"` 完全一致
  （`alloc_switchdev` 已用 `snprintf(name,"switch%d",index)`）。
- 验证：`ioctl` 返回 0（不是 `-ENODEV`）。

**R-22 「注册 → 自检 → 建设备」的三段式必须保持**

- 官方：`register_switch_type` → `switch_find_type`（自检）→ `alloc_switchdev`+`switch_init_of`
  （建设备）。
- 我方：`en7581_fp` 的 probe 里应先 `switch_find_type(&id)`，命中后才 `alloc_switchdev`。
  这样在「模块加载顺序错误」时能给出明确错误，而不是 NULL deref。
- 验证：`dmesg` 里 `en7581_fp: switch type 51 not registered`（若顺序错）。

---

## §D 不改官方二进制就做不到的事（含证据）

> 本节回答「官方注册行为」的**边界**：哪些是内核可扩展面，哪些被 `net` 的硬编码锁死。

### D.1 `net` 里没有任何「新平台 hook」

`net` 的平台相关逻辑**全部**集中在两处：

1. `FUN_000927ec`（族级 Ops 工厂）：一个 `switch(variant)` + 5 个谓词函数，
   **没有虚函数、没有注册表、没有配置文件**。
2. `FUN_00092188`（端口级 Ops 工厂）：同样的硬编码分支。

两者都只读 `switch_obj+0x1c`（variant），**没有任何从内核/DT/store 注入新分支的入口**。
证据：`0x927ec` 全函数 385 行伪代码，控制流完全由 `cmp r3,#0x31` 与 `cmp r6,#8` 两条边界
+ 9 个谓词构成；无函数指针表、无字符串比较、无文件读取。

**⇒ 新平台不能新增 Ops 类，只能复用现有 16 个类之一。**

### D.2 新 store 路径不可能

`net` 的 store 路径是**编译期字符串常量**，且每条都绑定了 handler id：

```
/nova/store/net/switch-config    -> handler 0x33
/nova/store/net/switch-macs      -> handler 0x34
/nova/store/net/switch-vlans     -> handler 0x35
/nova/store/net/switch-acl-entries -> handler 0x36
/nova/store/net/switch-ports     -> handler 0x37
/nova/store/net/music/*          -> handler 0x40..0x54
/nova/store/net/qos/*            -> handler 0x72..0x7e
```

证据：`0x24cbc:406-501`（S1 五条）与 `FUN_00084c80`（Music 20 条）、`FUN_001769bc`（QoS 8 条）。
`nv::Looper::addHandler(id, handler)` 把 id 插进 `this+0x138` 的树；`dispatchMessage` 按消息里的
`u32_array_id` 查树。**没有「动态注册 store 路径」的 API。**

**⇒ 新平台不能新增 `/nova/store/net/<新路径>`；只能写已有的 5 条 S1 路径 + Music/QoS 路径。**

### D.3 新 handler id 不可能

`addHandler` 的调用点全部是**字面量 id**（0x33..0x37、0x40..0x54、0x72..0x7e、0x31、0x32、0x5b、0x1、0x8）。
其中与 switch 相关的只有 0x33..0x37（S1）与 0x40..0x54（Music）与 0x72..0x7e（QoS）。
证据：`0x24cbc` 的 `addHandler` 调用序列；`FUN_00084c80` 的 20 条；`FUN_001769bc` 的 8 条。

**⇒ `.mem` 里写 `0xffff<新id>14` 不会生效**——`net` 里没有对应 handler。

### D.4 新 ioctl 子命令不可能

`net` 侧使用的 SIOCDEVPRIVATE 命令全集（`objdump -d net | grep -E "#35[0-9]{3}\s+@ 0x89"` 去重）：

| cmd | 次数 | 用途 | 内核落点 |
|---|---|---|---|
| 0x8946 | 12 | `FUN_0002b154`（取 switch 描述符/MTU） | `switch_ioctl` 0x8948/0x8949 邻域 |
| 0x8947 | 1 | — | 同上 |
| 0x8948 | 1 | `switch_ioctl` (mii read) | `+0x8f8` |
| 0x8949 | 1 | `switch_ioctl` (mii write) | `+0x900` |
| 0x894d | 2 | — | 同上 |
| 0x8953/0x8955 | 4 | — | — |
| 0x899e | 1 | — | — |
| **0x89F0** | 2 | variant | `switch_ioctl` 0x7580 |
| **0x89F1** | 7 | index | `switch_ioctl` 0x758c |
| 0x89F2 | 5 | 端口速率读 | `switch_port_ioctl` 0x6924 |
| 0x89F3 | 5 | 端口速率写 | `switch_port_ioctl` 0x68f8 |
| 0x89F5 | 5 | 端口介质 | `switch_ioctl` 0x74ec |
| 0x89F6 | 3 | — | — |
| **0x89F8** | 1（+55 调用者） | 寄存器读 | `+0x168` |
| **0x89F9** | 3（+68 调用者） | 寄存器写 | `+0x170` |
| **0x89FA** | 4 | switch 描述符 | `switch_ioctl` 0x89FA |
| 0x89FB | 1 | `dump`（`+0x180`） | `switch_ioctl` 0x89FB |
| 0x89FC | 1 | `dump2`（`+0x188`） | `switch_ioctl` 0x89FC |
| **0x89FE** | 4 | 端口 FDB/隔离/STP | `switch_ioctl` 0x89FE |

**注意 0x89F4 / 0x89F6 / 0x89FD 在 `net` 里没有调用点**，但内核 `switch_port_ioctl` / `switch_ioctl`
有对应分支（0x89F4 @0x68d8、0x89F6、0x89FD @0x6d54）。这是「内核支持、net 不用」的冗余面。

**⇒ 新平台不能定义新的 `0x89xx` 命令**；`net` 不会发，发了内核也不认（`switch_ioctl` 的
`0x89f0..0x89fe` 窗口是唯一的 SIOCDEVPRIVATE 分发器，`0x106800.c:43` / `0x107240.c:43`）。

### D.5 无法让 `net` 打印新的交换机型号字符串

`switch print` 里的 `MediaTek-MT7531AE` **不在 `net` 里**（`strings net | grep -i mt75` 无结果），
而在 `nova/lib/console/1073741824.mem` 与 `home/web/webfig/roteros-*.jg.gz` 里。
证据：`grep -rl "MT7531AE" rootfs/` 只命中这两个文件。

**⇒ 新型号字符串只能改 `.mem`（已获授权，见「Official .mem data edits allowed」），
不能通过内核或 `net` 注入。**

### D.6 无法让 `net` 分发到新的 NL-31 消息类型

`net` 侧 NETLINK-31 的**发送**点固定 18 个（wp12s 证据 05 §D），**订阅**固定 10 个
（`FUN_0017d788` 的 10 条 `subscribe`）。消息类型 `(op<<8)|obj` 的取值全部是编译期常量。
内核侧 `switch_netlink_rx` 只认 op 0..6（`0x4670` 反汇编长度门 + op 分派），
op 0..3 的目标槽是 `type+0x1a0`、op 4 是 `type+0x1a8`。这两个槽在
`alder/hk/ath/marvell` 四个后端全 NULL，但 **`prestera_dx_mac` 填了**（§B.4.1）。
**对本板而言**：`en7581_fp` 参照 alder 保持 NULL，且 `net` 在 variant=0x27 下不激活 Music 家族，
**没有 net 侧发送者**，因此本板 NL-31 仍不可用。

**⇒ 新平台不能通过 NL-31 扩展数据面；能用的只有 ioctl 面（0x89F0..0x89FE）。**

### D.7 唯一「不改 net 也能新增行为」的合法面：**内核 ioctl ops**

`net` 会无条件调用、且槽位可由我方填充的只有：

| 槽 | ioctl | 我方现状 | 官方 alder |
|---|---|---|---|
| `+0x168 read` | 0x89F8 | 已实现 | 已实现 |
| `+0x170 write` | 0x89F9 | 已实现 | 已实现 |
| `+0x110 fdb_get` | 0x89FE sub 11 | 已实现（超出官方） | **NULL** |
| `+0x90 set_stp` | 0x89FE sub 1 | 已实现 | 已实现 |
| `+0x58 set_isolation` | 0x89FE sub 10 | NULL | **NULL** |
| `+0x198 ioctl` | 0x89FE sub 0 | NULL | NULL |
| `+0x158 set_mirror` | 0x89F5 | 已实现 | 已实现 |
| `+0x180/0x188 dump/dump2` | 0x89FB/0x89FC | NULL（net 不调用） | NULL |

**⇒ 我方扩展的「官方等价面」= 上表前 5 行；超出部分（fdb_get）应记为 deviation。**

---

## §E 引用件 SHA-256

见同目录 `SHA256SUMS.wp12ab`（含本文件、`net`、`switch.ko`、全部后端 `.ko`、`.mem`）。
