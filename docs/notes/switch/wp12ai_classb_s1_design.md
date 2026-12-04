# WP12ai — Class B 九包（C17–C25）S-1 豁免与冻结核心扩展设计

- 角色：子代理 N1（DESIGN 波；**零构建、零上板（板 OFF）、零 git、只新建文件、不改 `switch/` 源码**）
- 日期：2026-12-03（UTC）
- 平台：Nokia XG-040G-MD（Airoha EN7581 / AN7581），官方 RouterOS 7.26beta7 用户态，
  我方 6.18.60 realdev 内核 #140；交换机剖面 `rb,switch-mt7531ae`，运行期 `switch0 id=51 variant=39`
- 治理：R-01（未知先 REA，官方二进制为准）、R-10（证据可溯源）、S-1（冻结模块冲突的豁免程序）、
  S-7（五步流水线）、S-9（平台后端模块适配注册）
- 输入（只读）：
  - `$S/switch/wp12af_next_packages_register_facts.md`（sha256 `42ff9df2…4b73`，840 行）
  - `$S/switch/wp12ac_kernel_offload_gap_inventory.md`（sha256 `79dd7f82…b352`）
  - `$R/switch/switch.h`、`switch_core.c`、`switch_port.c`、`switch_dev.c`、`switch_type.c`、
    `switch_nl.c`、`switch_abi_check.c`
  - 厂商标 `switch.ko` 伪代码 `work/pseudocode/lib__modules__5.6.3__drivers__net__switch/functions/`
    （`0x104d10` = `switch_netlink_rx`，`0x107240` = `switch_ioctl`，`0x106800` = `switch_port_ioctl`）
  - 官方 `net` 伪代码 `work/pseudocode_user/nova__bin__net/functions/`；
    官方 `bridge2` 伪代码 `work/pseudocode_user/nova__bin__bridge2/functions/`
  - 厂商 bonding 伪代码 `work/pseudocode/lib__modules__5.6.3__kernel__drivers__net__bonding__bonding/functions/`
  - 6.18.60 树 `/home/free/xg-040g-md/src/ponwrt/build_dir/target-aarch64_cortex-a53_musl/linux-airoha_an7581/linux-6.18.60/`
  - 板级 DTS `$R/kernel/dts/en7581-xg-040g-md-fp.dts`
  - 规则 `$S/AGENT_RULES.md` §S-1（437–449 行）

- 记号：`$R = /home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod`；
  `$S = $R/realdevice_merge/staging/wp12`；`$N = work/pseudocode_user/nova__bin__net/functions`；
  `$B = work/pseudocode_user/nova__bin__bridge2/functions`；
  `$V = work/pseudocode/lib__modules__5.6.3__drivers__net__switch/functions`。

---

## §0 结论速览

### 0.1 九包裁定表

| 包 | 能力 | 选项 | 入口（冻结核心既有调用点） | `switch/` 源码改动 | S-1 类别 |
|---|---|---|---|---|---|
| C17 | 风暴抑制（BSR/BSR_EXT1-3） | **(a1)** | `+0x198 ioctl`，`switch_port.c:1806-1813` / `2107-2118` | **0 行** | 无源码改动（仅授权使用既有槽） |
| C18 | IGMP/MLD 硬件 snooping | **(a1)** | 同上 | **0 行** | 无源码改动 |
| C19 | LAG / trunk（PTC/PTGC/PTGSC） | **(a2)** | `+0xf0/+0xf8/+0x100`，`switch_core.c:322/338`、`switch_dev.c:784/895`、`switch_port.c:2314` | **0 行** | **休眠路径激活**（非源码改动） |
| C20 | DSCP→优先级（PIM/UPW/PEM） | **(a1)** | `+0x198 ioctl` | **0 行** | 无源码改动 |
| C21 | Leaky VLAN（PVC LKYV 位） | **(a1)** | `+0x198 ioctl` | **0 行** | 无源码改动 |
| C22 | 每队列 max-min 整形（MMSCR） | **(a1)** | `+0x198 ioctl`（ERLCR 半已交付） | **0 行** | 无源码改动 |
| C23 | EEE / LPI（PMEEECR） | **(a1)**，**建议缓做** | `+0x198 ioctl` | **0 行** | 无源码改动（但 U-10 未闭环前不实现） |
| C24 | 环路检测（LPDET） | **(a1)** | `+0x198 ioctl` | **0 行** | 无源码改动 |
| C25 | 802.1x 端口锁/Guest VLAN（PSC/VTC） | **(a1)** | `+0x198 ioctl` | **0 行** | 无源码改动 |

### 0.2 四句话结论

1. **九包全部走选项 (a)，且不需要修改 `switch/` 的任何一行源码。** 冻结核心在
   `switch_port.c:1806-1813`（端口）与 `switch_port.c:2107-2118`（主设备）**已经**把
   0x89FE sub 0 分派到 `type->ioctl`（`+0x198`）；该槽在 alder/我方后端均为 NULL、且
   **官方 `net`/`bridge2`/`mesh`/`ppp` 四个二进制从不发 sub 0**（§15.1 普查）。填充它是
   S-9 意义上的"实现既有契约槽"，不是修改冻结调度层。
2. **选项 (b)（`+0x1a0/+0x1a8`）被"官方奇偶性"排除**：厂商 `switch_netlink_rx`（0x104d10）
   对 **op 0..3 的所有对象类**都调 `+0x1a0`（门是 `payload[0] == -1 ||
   payload[0] == mac->switch_index`），而官方 `net` 会发 op 1/2/3 的
   `0x100/0x107/0x108/0x10c/0x10e/0x200/0x202/0x204/0x205/0x206/0x207`
   （§2.2）。要用 (b) 就必须**先证明**这些消息的 `payload[0]` 永不等于 `-1`/`switch_index`
   ——这是一项全新的 REA 义务，目前零证据；若不证明就接通，官方消息可能从今天的
   echo/-EOPNOTSUPP 变成进入我方回调。加一条"仅私有 obj 段"的新门又偏离厂商语义。
   而 (a1) 的 sub 0 在官方四个二进制里**发送者为零**（§15.1），无需任何这类证明。
3. **选项 (c)（在 `struct switch_type` 末尾加新槽）结构上不可行**：`switch_type` 被
   alder_eth.ko 的 `.rela.data` 钉死为 **0x200 字节**，`phy_ops_store` 在 **+0x1b0**，
   `switch_abi_check.c:79-84` 有 `static_assert`。任何"末尾新增"都会移动 `+0x1b0` 或把
   结构撑过 0x200，破坏全部既有奇偶性工作（R-08）。唯一真正的空位就是 `+0x1a0/+0x1a8`
   这 8 字节（已被 (b) 排除）。
4. **C19 的事件源不需要给 `bonding.ko` 打补丁**：6.18 原生 bonding 会发
   `NETDEV_CHANGEUPPER`（`bond_main.c:1682` `netdev_master_upper_dev_link`）与
   `NETDEV_CHANGELOWERSTATE`（`bond_main.c:1793-1800`、`2211`）。在 `en7581_fp` 里注册一个
   `netdevice_notifier`，把事件翻译成冻结核心**已导出**的
   `switch_bond_add/del/set_state()`（`switch_dev.c:960-1042`，`Module.symvers:46-48`）即可。
   这把 C19 从"要给内核树打补丁"降为"后端模块内 80 行"。

### 0.3 单一分派机制

**B0 = "0x89FE sub 0 芯片 ioctl 多路复用器"**：冻结核心既有调用点 → `type->ioctl`
（`+0x198`）→ 后端 `en7581_gsw_classb_cmd()`。九包中八个用它；C19 用厂商 bond 三槽。
**没有任何 `switch/` 源码 diff，因此本修正案请求的不是"改冻结模块"，而是"批准使用
厂商自带的既有契约面"**（S-9 第 2 款）。若主 agent 要求必须走 NETLINK-31，则改用
附录 P2，并升级为源码豁免——本设计**不建议**。

---

## §1 冻结面事实基线

### 1.1 45 个槽、3 个结构性 dead 槽（复核 wp12ac）

`struct switch_type`（`$R/switch/switch.h:295-385`）共 45 个可填槽（`+0x48`…`+0x1a8`）
+ 4 个标量。dead/NULL 的槽中与本文相关的：

| 槽 | 成员 | 冻结调用点 | 现状 |
|---|---|---|---|
| `+0x198` | `ioctl(port, cmd, reg, a4, a5)` | `switch_port.c:1806-1813`（端口）、`switch_port.c:2107-2118`（主设备） | **NULL**，但**分派代码存在** |
| `+0x1a0` | `reserved_1a0` | **无**（`switch_nl.c:162-244` 从不调用） | NULL |
| `+0x1a8` | `reserved_1a8` | **无**（同上） | NULL |
| `+0xf8` | `bond_add(port, idx, active)` | `switch_core.c:322-323`、`switch_dev.c:895-896` | NULL，且 `bond_count=0` 门死 |
| `+0xf0` | `bond_flush(mac, bond, vid)` | `switch_dev.c:897-898`、`switch_port.c:2314-2315` | NULL，同上 |
| `+0x100` | `bond_set_state(port, idx, state, active)` | `switch_core.c:338-339`、`switch_dev.c:784-785/939` | NULL，同上 |

### 1.2 `+0x1a0/+0x1a8` 的厂商真实语义（这是选项 (b) 的全部依据）

厂商 `switch_netlink_rx`（`$V/0x104d10.c`）在长度门与锁之后遍历 `switch_macs`：

- `op == 4`（PORT）：`ports_by_id[payload[1]]` 存在且 `type+0x1a8 != NULL` →
  `type+0x1a8(port, nlh)`（伪代码中的 `*(code **)(ppuVar20[-0x8b] + 0x1a8)`）；
- `op` 为其它（0/1/2/3/7/8…，即非 4/5/6）：`type+0x1a0 != NULL` 且
  （`payload[0] == -1` 或 `payload[0] == mac->switch_index`）→ `type+0x1a0(mac, nlh)`；
- `op == 5`：`dev_get_by_index` + per-CPU 计数块，不回复；
- `op == 6`：`bond_count != 0` 时构造 `nlmsg_type=0x600` 的 bond 事件回复。

即：**厂商原件的 `+0x1a0` 是"所有非 PORT/IFINDEX/EVENT 的 NL-31 消息"的兜底回调**，
不是"Class B 专用通道"。我方冻结 `switch_nl.c` 把它实现成了 echo/-EOPNOTSUPP
（`switch_nl.c:218-244`）。

### 1.3 尺寸锁：为什么选项 (c) 不可行

```
switch_abi_check.c:80  static_assert(offsetof(struct switch_type, reserved_1a0) == 0x1a0);
switch_abi_check.c:81  static_assert(offsetof(struct switch_type, reserved_1a8) == 0x1a8);
switch_abi_check.c:83  static_assert(offsetof(struct switch_type, phy_ops_store) == 0x1b0);
switch_abi_check.c:84  static_assert(sizeof(struct switch_type) == 0x200);
```

`+0x1b0` 的 `phy_ops_store` 是 alder `.data+0x22f0` 实例 `.rela.data` 逐条证明的
（`wp12ab` §B 表：`+0x040 → .data+0x24a0`，即自身 +0x1b0）。在末尾加槽 = 移动
`phy_ops_store` 或撑破 0x200；两者都会让"逐位复刻官方 alder 模板"（R-08）失效。
**结论：结构里没有"末尾"，只有 `+0x1a0/+0x1a8` 这 8 字节。**

### 1.4 今天真正可达芯片的三条通道（复核 wp12s §1）

1. **SIOCDEVPRIVATE 0x89F0–0x89FE**：`switch_port.c:1786-1920`（端口）、
   `switch_port.c:2029-2280`（主设备 `switch_ioctl`）。其中
   `0x89F8` 读 / `0x89F9` 写是官方 `net` 的真实数据面通道。
2. **NETLINK-31**：`switch_nl.c:162-244`，只做 echo / `-EOPNOTSUPP`，不碰芯片。
3. **switchdev**：只接受 `PORT_MROUTER` 属性与 `PORT_MDB`/`HOST_MDB` 对象
   （`switch_dev.c:347-420`）。

---

## §2 三个选项的总体裁定

### 2.1 选项 (a)：可用，且是唯一满足"零源码改动 + 官方不可达"的选项

**(a1) `+0x198`**：冻结分派代码**已经存在**且与厂商 `switch_ioctl`（0x107240）逐字同构：

```c
/* switch_port.c:1806-1813（端口） */
case 0:
        if (!type->ioctl)
                return -EINVAL;
        if (copy_from_user(&payload, (u8 __user *)ifr->ifr_data + 8, sizeof(payload)))
                return -EINVAL;
        return type->ioctl(port, arg >> 24, arg & 0xffff,
                           (u32)payload, (u32)(payload >> 32));

/* switch_port.c:2107-2118（主设备，可寻址任意端口） */
case 0: {       /* per-port chip ioctl */
        struct switch_port *port = mac->ports_by_id[(arg >> 16) & 0xff];
        u32 payload[2];
        if (!port || !type->ioctl)
                return -EINVAL;
        if (copy_from_user(payload, udata + 8, sizeof(payload)))
                return -EINVAL;
        return type->ioctl(port, arg >> 24, arg & 0xffff,
                           payload[0], payload[1]);
}
```

厂商 `switch_ioctl` 的同款分派在 `$V/0x107240.c:148-175`（`type+0x198`）。
**填这个槽不需要改 `switch/` 一行。** 唯一代价：sub 0 路径**不 copy 结果回用户态**
（两处都是 `return type->ioctl(...)`，跳过了函数尾部的 `copy_to_user`），所以
**读回必须走 0x89F8**（官方既有通道）。这不影响功能：配置是写语义，状态是读语义。

**(a2) bond 三槽**：见 §6。同样是"填既有槽"，且事件源用 6.18 原生 notifier。

### 2.2 选项 (b)：被官方奇偶性排除（强制论证）

官方 `net` 的 NL-31 发送面是**编译期常量**（wp12s §3.3，本波复核
`$N/0x60300.c` 的 18 个调用点）。其中 **op 1/2/3** 的消息会落入厂商 `+0x1a0` 的
触发条件（`op != 4/5/6` 且 `payload[0] == -1 || == switch_index`）：

| 发送点 | 类型 `(op<<8)|obj` | 今天冻结核心的回复 | 若 `payload[0]` 命中门，接通 `+0x1a0` 后 |
|---|---|---|---|
| `$N/0x17d18c.c:33` | `0x300`（op 3, obj 0） | `-EOPNOTSUPP` | 进入我方回调 |
| `$N/0x17d620.c:33` | `0x301`（op 3, obj 1） | `-EOPNOTSUPP` | 进入我方回调 |
| `$N/0x181010.c:33` | `0x107`（op 1, obj 7） | `-EOPNOTSUPP` | 进入我方回调 |
| `$N/0x180c18.c:45` | `0x10c`（op 1, obj 0x0c） | `-EOPNOTSUPP` | 进入我方回调 |
| `$N/0x17d18c.c:33` | `0x10e`（op 1, obj 0x0e） | `-EOPNOTSUPP` | 进入我方回调 |
| `$N/0x182df0.c:49` | `0x200`（op 2, obj 0） | `-EOPNOTSUPP` | 进入我方回调 |
| `$N/0x1810b8.c:52` | `0x100`（op 1, obj 0） | **echo**（`switch_nl.c:221-222`） | 进入我方回调 |

**触发条件是 `payload[0]`**（发送点的首个负载字）**等于 `-1` 或等于 `mac->switch_index`**。
从伪代码看 `0x17d18c`/`0x17d620`/`0x181010`/`0x180c18`/`0x182df0` 都把
`*(param_1 + 4)`/`param_1[3]` 作为第二个参数传给 `FUN_00060300`，第 4 个实参正是
写进 `payload[0]` 的值；这些对象常常是"某个 switch 索引"，因此**无法排除**其等于
`mac->switch_index`（本板 `switch_index = 0`，`0x89F1` 回值）。
要用 (b) 就必须先做一项全新的、逐发送点的 REA 证明（证明这些索引永不为 0 或 -1），
目前零证据。**故 (b) 否决，仅保留为附录 P2 的可选未来项。**

### 2.3 选项 (c)：结构不可行（§1.3）

### 2.4 裁定

- C17/C18/C20/C21/C22/C23/C24/C25 → **(a1) `+0x198`**
- C19 → **(a2) bond 三槽 + 回调填 `+0xf0/+0xf8/+0x100` + `bond_count = 4`**
- 九包 `switch/` 源码改动合计 **0 行**。

---

## §3 统一分派机制 B0 规格（冻结核心既有面）

### 3.1 入口与线格式

两个既有入口，语义相同：

- **主设备**（推荐，可寻址任意端口）：`ioctl(switch0, 0x89FE)`，
  `struct { u32 sub; u32 arg; u32 a4; u32 a5; }`，`sub = 0`，
  `arg = (cmd << 24) | (port << 16) | (reg & 0xffff)`。
- **端口设备**（可选）：`ioctl(lanN, 0x89FE)`，`arg = (cmd << 24) | (reg & 0xffff)`，
  端口由 netdev 隐含。

冻结核心调用签名（`switch.h:379-380`，**不改**）：

```c
int (*ioctl)(struct switch_port *port, u32 cmd, u32 reg, u32 a4, u32 a5);
```

后端实现：

```c
static int en7581_ops_ioctl(struct switch_port *port, u32 cmd, u32 reg,
                            u32 a4, u32 a5);
```

### 3.2 cmd 分配（8 位，仅 `0xB1..0xB9`）

| cmd | 包 | reg 低 4 位 | reg 次 4 位 | reg 高 8 位 |
|---|---|---|---|---|
| `0xB1` | C17 | 端口 | 子命令 | 保留（0） |
| `0xB2` | C18 | 端口 | 子命令 | 保留 |
| `0xB4` | C20 | 端口 | 子命令 | 表项索引 |
| `0xB5` | C21 | 端口 | 子命令 | 保留 |
| `0xB6` | C22 | 端口 | 子命令 | 队列号 |
| `0xB7` | C23 | 端口 | 子命令 | 保留 |
| `0xB8` | C24 | 端口（或 0） | 子命令 | 保留 |
| `0xB9` | C25 | 端口 | 子命令 | 保留 |

`0xB3` 保留给 C19（最终未用；C19 走 bond 槽）。

### 3.3 错误码契约（与"今天 NULL 槽"逐字节一致）

- `cmd` 不在 `0xB1..0xB9` → **`-EINVAL`**（今天 `!type->ioctl` 分支返回的正是 `-EINVAL`，
  `switch_port.c:1808/2113`）。这保证任何既有/未知 sub-0 调用者看到的返回值不变。
- 子命令未知、端口越界（非 2/3/4/6）、寄存器落在 `gsw_valid_off()` 之外 → `-EINVAL`。
- 成功 → `0`。
- 明确不支持（例如在 CPU 口上配 EEE）→ `-EOPNOTSUPP`。

### 3.4 读回与事件

- **读回**：走既有 `0x89F8`（`switch_port.c:2227-2258` → `type->read`），
  官方 `net` 也在用（54 个文件），语义不变。
- **事件**（风暴告警、LPDET 状态、802.1x 失败）：后端用**已导出**的
  `switch_netlink_multicast_ex()`（`switch_nl.c:367-390`，`Module.symvers:2`）推送；
  我方 provider 在 NETLINK 31 上绑定对应 group 接收。**不经过 `+0x1a0`**。
- **不启用 `SYS_INT_EN`**（0x7008）任何新位：我方后端不注册 GSW 中断
  （只有 QDMA 侧 `platform_get_irq`），使能中断而无人消费只会留下悬挂状态位。
  告警一律走轮询 `SYS_INT_STS`（0x700C，W1C）。

### 3.5 并发

所有寄存器序列在 `fp->gsw_lock`（irqsave）内完成，与既有 `set_opts`/`set_bandwidth`/
`port_add_vlan` 同一把锁；多寄存器序列（BSR 三档、PIM 七寄存器、MMSCR 四寄存器）
必须在**一次持锁**内完成，禁止逐寄存器放锁。

### 3.6 默认全关不变量（无官方影响的第一道保险）

模块加载后，九包涉及的寄存器**一律保持复位值**，不得在 `en7581_gsw_apply_static()` /
`en7581_ops_init()` 里做任何 Class B 预配置。只有收到 `0xB1..0xB9` 命令才写。
唯一例外是 C19 的 `bond_count` 与三个回调（见 §6，仍以模块参数 `classb_bond=0` 默认关闭）。

---

## §4 C17 — 风暴抑制（broadcast / multicast / unknown-unicast）

### 4.1 寄存器事实（wp12af §2）

`Pp_BSR = 0x201C + 0x100*p`；`Pp_BSR_EXT1/2/3 = 0x2030/0x2034/0x2038 + 0x100*p`。
位：`STRM_MODE(31)`、`BC_INC(30)`、`MC_INC(29)`、`UC_INC(28)`、`STRM_DROP(27)`、
`STRM_PERD(26)`、`STRM_UNIT(25:24)`、`STORM_1G(23:16)`、`STORM_100M(15:8)`、`STORM_10M(7:0)`。
复位全 0。P5/P6 另有 EXT4/5（2.5G 档），本板用户口为 2/3/4，**不需要**。

### 4.2 选项与理由

**(a1) `+0x198`，cmd `0xB1`。** 不选 `+0xa8 set_opts`：冻结 `switch_port.c:1864-1873`
的 sub-8 解码只把 arg 的 5 个位映射进 `port->opts` 的 bit0..4（其余位保留旧值），
**无法承载新配置**；要扩它就得改冻结解码器（源码豁免），而 `+0x198` 零改动。

- 子命令 0 `SET_PORT`：`a4` 位图 = `{bit0 使能, bit1 DROP, bit2 BC_INC, bit3 MC_INC,
  bit4 UC_INC, bit5 速率模式(1=按速率), bit6 125µs 周期, bit7 告警使能(仅记录，不开中断)}`；
  `a5` = 三档阈值打包 `10M | 100M<<8 | 1G<<16`。写入 `Pp_BSR = 0x201C + 0x100*port`。
- 子命令 1 `SET_EXT`：`reg[15:12] = 1..3` 选 EXT1/2/3（与 `reg[3:0]` 端口字段不重叠），
  `a4` 为同构阈值。RM 未说明三者差异（U-2），**默认只写 EXT1**
  （`0x2030 + 0x100*port`）；实测有差异再逐档开放。

### 4.3 签名

`int (*ioctl)(struct switch_port *port, u32 cmd, u32 reg, u32 a4, u32 a5)`（§3.1），
后端 `en7581_gsw_classb_storm(port, sub, a4, a5)`。

### 4.4 调用点

`switch_port.c:1806-1813`（端口）与 `switch_port.c:2107-2118`（主设备）——**既有代码**。

### 4.5 官方不可达证明

1. `net` 伪代码穷举：**0x201C 无写点**（`$N` 全量常量检索为 0；命中文件 `0x201c4.c`/
   `0x20128.c` 是**函数地址**不是寄存器常量）。
2. `net` 对 **0x2030 有一处写**：`$N/0x61da4.c:274`
   （`FUN_000603d4(handle, 0x2030, *(u32*)(param_3+0x164))`，端口 doSet 的第 5 个参数）。
   **必须诚实对待这一处**：`0x2030 = 0x2000 + 0x30`，按 RM §2.7.2 是**端口 0** 的
   `BSR_EXT1`（wp12ad §7 的分解：0x2020-0x2030 = STAG01/23/45/67 + BSR_EXT1），
   而 C17 编程端口 2/3/4 的 `0x2030/0x2130/0x2230/0x2330`——**两者不重叠**。
   但这条不是本包的护身符，真正的护身符是下面三条叠加：
   - ① 该写只在 `FUN_00061da4`（端口 doSet）的 **set 路径**里；官方 `.mem` 下
     switch-port 页**没有可写属性**，doSet 的写分支不运行（wp12ac §4.3 已证读路径在跑、
     写路径无入口）；官方 CLI 若要触发，必须先有 Lever B/扩展页提供可写属性。
   - ② 即便运行，也落在端口 0，与 C17 的 2/3/4 无交集（本板前面板口只有 lan2/3/4，
     `en7581-xg-040g-md-fp.dts:1633-1667`；lan1 走 gdm4 绕过交换机，wp12ae §1.1）。
   - ③ 门 B（§15.2）会在板上记录 `net` 对 0x2030 的每一次写；若实测出现写，
     则 C17 **主动让出** EXT1（只写 BSR 0x201C，不碰 EXT），或改用端口级
     `0x201C+0x100*p` 的 EXT1 别名——这是本包唯一需要"运行时让路"的设计点，
     已写入 §17 风险表。
3. `$N/0x3dc28.c:86-87` 有一段 `0x13c2<-0x249` 之后 `0x1300==0x6367` 门控的
   `0x201b/0x201c` 读写，但地址步长是 `port<<5`（32 字节），**不是** MT7531 的 `0x100`；
   且被芯片 ID 门（0x6367）挡掉。列为 U-1，板级首日以 `0x89F9` 写点 trace 复核。
4. 结论：C17 的写路径**只能由 `0x89FE sub 0` 触发**，而官方二进制**从不发 sub 0**（§15.1）。
   这一点是**无条件**的（与 ② 的让路设计无关）。

### 4.6 S-1 豁免条目

- **豁免理由**：不请求修改 `switch/` 源码。请求批准在 `en7581_fp` 中填充厂商既有契约槽
  `+0x198`（S-9 第 2 款"实现既有 ops/契约"）。厂商证据：`$V/0x107240.c:148-175`
  证明 `switch_ioctl` 0x89FE sub 0 → `type+0x198`；`$V/0x106800.c:121-150` 同构。
  寄存器证据：RM p.76-81、p.158（wp12af §2.1 逐位表）。
- **影响面**：仅端口 2/3/4 的 BSR/EXT1 寄存器；不改任何既有槽、不改 MAC/ATU/VTU；
  默认不写（§3.6）。与官方 `net` 的唯一理论交集是 0x2030（端口 0 EXT1），C17 不触碰。
  与 `set_opts` 共享 `gsw_lock`，不共享寄存器。
- **验证**：QEMU（wp12merge gate 框架，假 GSW 窗口）逐字段编码比对 5 档阈值；
  板级 RAM-only：写 BSR 前后用 `0x89F8` 读回逐位一致；打流验证 BC/MC/UC 门限；
  `0x89F9` 写点 trace 证明官方进程零命中；G1/G5 回归不变（§15）。

### 4.7 回退

后端删除 `0xB1` 分支（或 `classb_storm=0` 模块参数），`+0x198` 保持 NULL 即回到今日行为；
无冻结源码可回退（因为没改）。

---

## §5 C18 — IGMP/MLD 硬件 snooping 卸载

### 5.1 寄存器事实（wp12af §3）

`ISC 0x18`（LRN_RP/MLD_RP_EN/IGMP_RP_EN/ROBUST_VAR/QRY_INTL/DEF_RP）、
`IMC 0x1C`（IGMP/MLD 两组 `*_FR` 转发码、`*_MIR`、`*_EG_TAG`、`*_LKY_VLAN`）、
`MISR 0xD0` / `MISR_EXT1 0xD4`（W1C 命中状态）、
`PIC 0x2008+0x100*p`（`IGMP_MIS(18:16)`、`IGMP_HW_LEAVE(13)`/`MLD_HW_LEAVE(12)`、
`IPM_2244/33/01(10:8)`、`*_JOIN_EN(7:4)`、`*_SQRY_EN(3:2)`、`*_GQRY_EN(1:0)`）、
`MFC.QRY_FFP 0x10[7:0]`、`PCR.MLDv2_EN 0x2004+0x100*p bit30`。

### 5.2 选项与理由

**(a1) `+0x198`，cmd `0xB2`。** 分三档，默认档 0：

- 档 0（默认）：全关，寄存器保持复位值。
- 档 1（安全子集，先交付）：只开 `MFC.QRY_FFP`（Query 泛洪口图）+ `PIC.IGMP_MIS`/
  `MLD` 不匹配上送 CPU + `ISC.IGMP_RP_EN/MLD_RP_EN` router-port 学习；
  **不开** `*_JOIN_EN`/`*_HW_LEAVE`。
- 档 2（完整硬件 join，**默认禁止**）：`*_JOIN_EN`=1、`*_HW_LEAVE` 可选；
  必须与 `+0xd8 mdb_set` 互斥（见 5.5）。

子命令：0 `SET_GLOBAL`（a4=ISC 字段、a5=IMC 字段）；1 `SET_PORT`（a4=PIC 位、reg 端口）；
2 `SET_QRY_FFP`（a4=8 位口图）；3 `SET_MODE`（a4=0/1/2 档位）；4 `CLR_MISR`（a4=W1C 掩码）。

### 5.3 签名

同 §3.1；后端 `en7581_gsw_classb_igmp(port, sub, a4, a5)`。

### 5.4 调用点

`switch_port.c:1806-1813` / `2107-2118`（既有）。

### 5.5 官方不可达证明

1. `net` 对 0x18/0x1C/0xD0/0xD4/0x2008 **零写点**（wp12af §11.2 穷举）。
2. 官方 IGMP snooping 在软件（`/interface/bridge` 的 `igmp-snooping`，由官方
   `bridge2` 维护 MDB），交换机硬件 snooping 从未被官方使用。
3. **互斥不变量（设计强制）**：档 2 只有在 `+0xd8 mdb_set` 为 NULL（或后端
   `classb_igmp_full=1` 且 `mdb_offload=0`）时才允许；否则返回 `-EBUSY`。
   这是防止"硬件 ATU 静态条目"与"bridge2 MDB 条目"双真源冲突的硬门。
4. sub 0 不可达（§15.1）。

### 5.6 S-1 豁免条目

- **豁免理由**：无源码改动；填 `+0x198`（厂商契约）。证据：RM p.27-29/58/71-72、
  wp12af §3.1；`$V/0x107240.c:148-175`。
- **影响面**：档 1 只改 `MFC.QRY_FFP`（一个字节）与 `PIC` 的 MIS 位，IGMP/MLD 报文
  仍由 CPU 处理，转发面不变；档 2 会让硬件自行写 ATU 并可能绕过 CPU fast-leave，
  改变组播转发语义——**这是"C 级"风险，默认禁止，需用户单独授权**。
  与 C4（mdb_set）存在真源竞争，靠 5.5 的互斥门隔断。
- **验证**：QEMU 逐位编码 + 档位互斥（档 2 在 mdb_set 非 NULL 时必返 `-EBUSY`）；
  板级：档 1 下 `bridge vlan mdb show` 与芯片 `MISR` 计数一致、IGMP join/leave 抓包
  仍上送 CPU；G1/G5 回归不变。

### 5.7 回退

`classb_igmp` 默认 0；删 `0xB2` 分支。档 1 下只需把 `MFC.QRY_FFP` 写回 0xFF、
`PIC` 写回复位 `0x00008000`。

---

## §6 C19 — LAG / trunk（3 组 × 2 口）

### 6.1 寄存器事实与**本板可用性修正**

`PTC 0x100`（`INFO_SEL(15:9)`、`BUSY(1)`）、`PTHS 0x104`（SEED）、
`PTGC0/1/2 0x108/0x10C/0x110`（`GRP_PORT1(14:12)`、`GRP_PORT0(10:8)`、`ACL_TNK(6)`、
`SA_LRN_PORT(5:4)`、`LINK_DWN(1,RO)`、`EN(0)`）、
`PTGSC0/1/2 0x114/0x118/0x11C`（`MAX_SA_CNT(15:3)`、`SA_CNT_EN(0)`）、
`SPTC0 0x120`。

**关键修正（本波新增，与 wp12af §4.3 并列）**：复位值 `(0,1)/(3,4)/(5,6)` 中，
本板 GSW 用户口只有 **2/3/4**（`en7581-xg-040g-md-fp.dts:1633-1667`；lan1 走 gdm4/
EN8811 完全绕过交换机，wp12ae §1.1），端口 6 是 CPU 口。因此：

- 复位组 (0,1) 无前面板口；(3,4) = lan3+lan4 **可用**；(5,6) 含 CPU 口 **不可用**。
- 要提供 3 组，必须**显式改写** `PTGC.GRP_PORT0/1`（RM p.61-63 允许），不能依赖复位值。
- 实际可用组合：至多 **1 个 2 口 LAG**（lan2+lan3 / lan2+lan4 / lan3+lan4）+ 至多 1 个
  含未用口的组。**C19 的实际交付价值 = 一条 2 口聚合**，这是排期与验收必须写明的。

### 6.2 选项与理由

**(a2) 复用 bond 三槽。** 冻结 `switch_type` 已有 `bond_count` + `bond_add`/
`bond_flush`/`bond_set_state`，且 `switch_dev.c:960-1042` 的三个入口
`switch_bond_add/del/set_state()` 是 **`EXPORT_SYMBOL`**（`Module.symvers:46-48`）。
但：

- `bond_count = 0` 使 `switch_type.c:433-440` 不分配 `mac->bonds`；
  `switch_dev.c:757/801/871` 的 `count <= 1` 早退。
- 6.18 树内**没有**任何代码调用 `switch_bond_*`（官方靠厂商补丁的 `bonding.ko`
  用 `__symbol_get` 取，`$V/../bonding/0x11343c.c:385-387`）。

**本波解法（不需要给 bonding.ko 打补丁）**：在 `en7581_fp` 内注册
`netdevice_notifier`，消费 6.18 原生事件：

| 6.18 事件 | 出处 | 动作 |
|---|---|---|
| `NETDEV_CHANGEUPPER`（linking=1, master=1, upper=bond） | `bond_main.c:1682` → `netdev_master_upper_dev_link` | `switch_bond_add(bond_dev, port_dev)` |
| `NETDEV_CHANGEUPPER`（linking=0） | `netdev_upper_dev_unlink` | `switch_bond_del(bond_dev, port_dev)` |
| `NETDEV_CHANGELOWERSTATE`（`lower_state_info = netdev_lag_lower_state_info`） | `bond_main.c:1793-1800`、`2211` | `switch_bond_set_state(bond_dev, port_dev, state)` |
| `NETDEV_BONDING_INFO`（可选，`ifslave.state` 0=active/1=backup） | `bond_main.c:1777-1781` | 交叉校验 |

`bond_count` 设为 **4**：冻结代码的槽索引从 **1** 开始（`switch_dev.c:762`
`for (idx = 1; idx < count; idx++)`），usable = count-1 = 3 组。

后端映射：`bond_idx 1..3 → PTGC (idx-1)`；`bond_add(port, idx, active)` 写
`GRP_PORT0/1`、`SA_LRN_PORT=01`、`EN=1`；`bond_flush` 清 `SPTC0` 相关表项。

**极性（U-16，必须先实测再定常量）**：冻结核心把 active 从两层传下来——
`switch_bond_set_state(bond_dev, port_dev, state)` 做 `action = 3 - (state & 0xff)`
（`switch_dev.c:1015-1042`），`switch_bond_event_work` 再把 `action==2` 当作
"activate"（`switch_dev.c:924-948`，`ev->action == 2` 在 `:939`）。而内核 `ifslave.state` 的编码是
`BOND_STATE_ACTIVE=0`/`BOND_STATE_BACKUP=1`
（`include/uapi/linux/if_bonding.h:82-83`）。因此
`NETDEV_CHANGELOWERSTATE` 的 `netdev_lag_lower_state_info.tx_enabled`（1=活动口）
才是**最可靠**的 active 来源，`ifslave.state` 只做交叉校验。
后端必须有一个 `classb_bond_active_polarity` 常量（0 或 1），首板实测后固定；
实现时**不要**在代码里推断，写成显式常量并在 §17 登记。

### 6.3 签名（冻结核心既有，不改）

```c
void (*bond_add)(struct switch_port *port, u16 bond_idx, int active);        /* +0xf8 */
void (*bond_set_state)(struct switch_port *port, u16 bond_idx, u32 state,
                       struct switch_port **active);                        /* +0x100 */
int  (*bond_flush)(struct switch_mac *mac, u32 bond, u16 vid);              /* +0xf0 */
```

### 6.4 调用点（既有）

- `switch_core.c:322-323`（`switch_port_bond_start` → `bond_add`）
- `switch_core.c:338-339`（同上 → `bond_set_state`）
- `switch_dev.c:784-785`（`switch_bond_set_active` → `bond_set_state`）
- `switch_dev.c:895-898`（`switch_bond_work_del` → `bond_add`+`bond_flush`）
- `switch_port.c:2314-2315`（`switch_port_flush` → `bond_flush`）

### 6.5 官方不可达证明

1. 官方 `net`/`bridge2` 对 0x100-0x120 **零写点**（wp12af §11.2）。
2. 本设计的触发源是**内核 bonding 事件**，不是用户态 ioctl；且只有
   `classb_bond=1`（默认 0）时才注册 notifier 并填三个回调。
3. 官方 RouterOS 若用自研 bonding 而非内核 `bonding.ko`，事件根本不会产生；
   若用内核 bonding，则 C19 按用户授权生效（Class B 的本意）。
4. 需在板级确认 RouterOS `/interface/bonding` 是否走内核 bonding（U-15）。

### 6.6 S-1 豁免条目

- **豁免理由**：**不修改 `switch/` 源码**；但本包会**激活冻结核心中休眠的 bond 路径**
  （`switch_core.c:383-399` 的 `if (type->bond_set_state)` 块、`switch_dev.c:757-1042`、
  `switch_type.c:433-440`），按 S-1 的精神仍需登记。厂商证据：`switch.ko` 的
  `switch_bond_add/del/set_state`（`$V/0x104128.c`/`0x104130.c`/`0x104140.c`）与
  `$V/0x104048.c` 的事件队列；6.18 事件源 `bond_main.c:1682/1793-1800/2211`。
- **影响面**：① `bond_count=4` 使 `mac->bonds` 被分配（0xa0 字节）；
  ② `switch_port_set_isolation()`（`switch_core.c:383-399`）在 `bond_set_state != NULL`
  时会额外调用 `switch_port_sync_stp(port,0,0,0)`——这是**官方 `bridge2` 的
  0x89FE sub 10 隔离调用也会走到的路径**；`vlan_bitmap_size=0` 使 per-VLAN 重放不运行，
  `sync_stp(vid=0)` 仅在 `port->flags2 bit0`（STP 激活）时重写同一 SSP 状态，预期幂等，
  但必须在板级用 trace 证明（§15.3）。③ `self_test` 的 bond dump 循环从 0 走到
  `bond_count-1`，会多打印空槽，无副作用。④ 与 `+0x58 set_isolation` 无关
  （后者仍被 `set_switched` 遮蔽）。
- **验证**：QEMU：创建 dummy bond + 两个 switch port netdev，验证
  `switch_bond_add/del/set_state` 经冻结 workqueue 落到 `bond_add/bond_set_state`，
  PTGC 编码逐位正确；板级：`/interface bonding` 建 bond（lan3+lan4），
  `0x89F8` 读回 `PTGC1.EN=1`、`GRP_PORT0/1=3/4`；拔插成员验证 `LINK_DWN`/活动口切换；
  同一启动内先跑 G1/G5 证明隔离/STP 无回归；`0x89F9` 写点 trace 证明官方进程零命中。

### 6.7 回退

`classb_bond=0`（默认）：不注册 notifier、不填三个回调、`bond_count=0` →
与今日逐字节一致。源码回退 = 删后端分支；冻结源码无改动可回退。

---

## §7 C20 — DSCP 优先级映射

### 7.1 寄存器事实（wp12af §5）

`PIM1..PIM7 = 0x58/0x5C/0x60/0x64/0x68/0x6C/0x70`（**RM 权威；用户给的 0x64-0x80 有误**），
每寄存器 10 个 3 位优先级（PIM7 只有 bit11:0 覆盖 DSCP 60-63）；
`PCR.UP2DSCP_EN 0x2004+0x100*p bit12`；`UPW 0x2040+0x100*p` 的 `DSCP_UPW(14:12)`；
`PEM1..4 0x2044-0x2050+0x100*p` 的 `DSCP_PRI_n`。

### 7.2 选项与理由

**(a1) `+0x198`，cmd `0xB4`。** 不选 `+0xc8 port_set_vlan_opts`：该槽语义是 VLAN 选项，
且冻结调用只传 `arg & 3`（`switch_port.c:1859-1862`），塞 DSCP 会扭曲语义且信息量不足。

- 子命令 0 `SET_PIM`：`reg[15:12] = PIM 号 1..7`，`a4` = 打包的 3 位优先级（最多 10 个，
  覆盖 10 个 DSCP），`a5` = 有效掩码。PIM7 只有 4 个槽（DSCP 60-63），用 `a5` 低 4 位限定。
- 子命令 1 `SET_UP2DSCP`：`a4 = bit0 使能`，`a5 = DSCP_UPW`。
- 子命令 2 `SET_PEM`：`reg[15:12] = PEM 号 1..4`，`a4/a5` = 两个 UP 的 16 位字段。

初始化策略：默认**不写** PIM（保持芯片复位映射）；provider 可选择加载
"802.1p 默认表"或自定义表。

### 7.3 签名

同 §3.1；后端 `en7581_gsw_classb_dscp(port, sub, idx, a4, a5)`。

### 7.4 调用点

`switch_port.c:1806-1813` / `2107-2118`（既有）。

### 7.5 官方不可达证明

1. `net` 对 0x58-0x70 零写点（wp12af §11.2；0x58 的命中是代码地址/结构偏移）。
2. Music `0x51 qos-dscp-map` 在 variant 39 **不挂载**（wp12s §0）；S1 `qos/map` 扩展页
   同样不挂载且无 0x89F9 写 PIM 证据。
3. sub 0 不可达（§15.1）。

### 7.6 S-1 豁免条目

- **豁免理由**：无源码改动；填 `+0x198`。证据：RM p.41-44/69-70/81/96-97；wp12af §5.1；
  `$V/0x107240.c:148-175`。
- **影响面**：PIM 是**全局**表，写错会影响所有端口的 802.1p 优先级选择
  （可能改变队列调度与丢弃顺序）。默认不写；只在 provider 显式下发时改变。
  与 `set_opts`/`set_bandwidth` 无寄存器交集。
- **验证**：QEMU 逐位编码（64 个 DSCP → 7 个寄存器）；板级：写自定义表后用
  `0x89F8` 读回逐位一致；用带 DSCP 的流验证队列映射（`tc -s`/MIB per-queue 计数）；
  G1/G5 回归不变。

### 7.7 回退

`classb_dscp=0` / 删 `0xB4` 分支；已写入的 PIM 用 `0x89F9` 恢复复位值
（PIM1=0x09000000、PIM2=0x12489249、PIM3=0x1B6DB492、PIM6=0x3FFF6DB6，其余按 RM p.41-44）。

---

## §8 C21 — Leaky VLAN

### 8.1 寄存器事实（wp12af §6，含三处修正）

`Pp_PVC = 0x2010 + 0x100*p`，复位 `0x810000C0`：
`BC_LKYV_EN = bit13`（**RM 权威；SDK 的 bit4=BC 是 MT7530 遗留**）、
`IPM_LKYV_EN = bit4`、`MC_LKYV_EN = bit3`、`UC_LKYV_EN = bit2`。
`PT_VPM(bit12)` 在 RM 中不存在（`REV0`）→ **不实现**。

### 8.2 选项与理由

**(a1) `+0x198`，cmd `0xB5`。** 为什么不是 wp12af 建议的 `+0xa8 set_opts`：
冻结 sub-8 解码器（`switch_port.c:1864-1873`）只把 arg 的 5 个位写进 `port->opts`
的 bit0..4，不能携带新位；要扩就得改冻结解码器。`+0xc8` 同理（只传 2 位）。

- 子命令 0 `SET_LEAKY`：`a4` 位图 = `{bit0 UC, bit1 MC, bit2 BC, bit3 IPM}`，`a5 = 0`。
- 实现必须 `gsw_rmw(MT7530_PVC_P(id), mask, val)`，与 `port_add_vlan` 的
  `ACC_FRM` 读改写（`en7581_gsw.c:1612-1685`）共享同一寄存器，靠 `gsw_lock` 串行。

### 8.3 签名

同 §3.1；后端 `en7581_gsw_classb_leaky(port, sub, a4, a5)`。

### 8.4 调用点

`switch_port.c:1806-1813` / `2107-2118`（既有）。

### 8.5 官方不可达证明

1. `net` 对 0x2010 零写点（wp12af §11.2）；官方 `port-leakage` 是 Music 0x4f，
   variant 39 不挂载。
2. 我方既有 `port_add_vlan` 只动 `ACC_FRM` bit1:0（`en7581_gsw.c:1720-1721`），
   与 LKYV 位不相交。
3. sub 0 不可达（§15.1）。

### 8.6 S-1 豁免条目

- **豁免理由**：无源码改动；填 `+0x198`。证据：RM p.73-75（`13 BC_LKYV_EN` 原文）、
  wp12af §6.1 的三条修正；`$V/0x107240.c:148-175`。
- **影响面**：leaky VLAN 会把广播/组播/未知单播跨 VLAN 泛洪，**改变隔离边界**；
  默认全 0。与 `port_add_vlan`/`port_del_vlan` 共享 PVC（必须 RMW）；bit13/bit4 的
  最终语义需板级写读确认（U-7）。
- **验证**：QEMU 位编码 + RMW 不破坏 `ACC_FRM`（写前后读回 bit1:0 不变）；
  板级：写 bit13 后广播跨 VLAN 可见、写 bit4 后 IP 组播跨 VLAN 可见（区分两种解释）；
  写 UC/MC 位分别验证；G1/G5 回归不变。

### 8.7 回退

`classb_leaky=0` / 删 `0xB5` 分支；已写位用 `0x89F9` 清 0（只清 bit2/3/4/13）。

---

## §9 C22 — 每队列 max-min 整形（MMSCR）

### 9.1 现状与寄存器事实

- **ERLCR 半已交付**：`wp12c2_port_rate_limit.patch` 实现 `+0x48 set_bandwidth` →
  `MT753X_ERLCR_P`/`GERLCR`（`en7581_gsw.c:2598-2676`），合并后 ops 表已填
  （`en7581_switch_ops.c:298`）。QEMU 11/11 PASS。
- **MMSCR 半未做**：`MMSCR0_QiPj = 0x1000 + 8*i + 0x100*j`、
  `MMSCR1 = +4`、`MMSCR2 = 0x1050+8*i+0x100*j`、`MMSCR3 = +4`、
  `MMSCR_Pj = 0x1090 + 0x100*j`；编码 `Rate = MAN × 10^EXP × 1 Kbps`（漏桶）或
  17 位 CIR（令牌桶，32 Kbps 步进）。

### 9.2 选项与理由

**(a1) `+0x198`，cmd `0xB6`。** 复用 wp12c2 已建立的
`EN7581_GSW_SCHED_START/END = 0x1000/0x16ff` 区间守卫
（`patches/wp12c2_port_rate_limit.patch` 的 `en7581_gsw_bw_program()` 守卫）。

- 子命令 0 `SET_QUEUE`：`reg[15:12] = 队列 0..7`，`a4` = MIN 速率字（kbps），
  `a5` = MAX 速率字。
- 子命令 1 `SET_TB_MODE`：`a4 = bit0 (1=令牌桶)`，写 `MMSCR_Pj.MIN_MAX_TB_EN`。
- 子命令 2 `SET_WEIGHT`：`a4 = {MAX_WEIGHT(27:24), MAX_SP_WFQ(31), MIN_SP_WRR(31)}`。
- 第一期只做**漏桶**（EXP/MAN），令牌桶（MMSCR2/3 的 17 位 CIR）留第二期（wp12af §12 建议）。

### 9.3 签名

同 §3.1；后端 `en7581_gsw_classb_queue_shaper(port, sub, queue, a4, a5)`。

### 9.4 调用点

`switch_port.c:1806-1813` / `2107-2118`（既有）。ERLCR 半继续走
`switch_port.c:1118/1901/1906`（既有 `+0x48`）。

### 9.5 官方不可达证明

1. `net` 对 0x1000-0x1090 零写点（wp12af §11.2；0x1000/0x1090 仅作为无关函数地址出现）。
2. 官方 `qos/txq`、`qos/txman` 是 S1 扩展页，variant 39 不挂载。
3. ERLCR（官方真实在用的 0x89F2/0x89F3）与本包不冲突：C22 只写 MMSCR，
   两者叠加顺序由硬件决定（RM 未写，U-9）。
4. sub 0 不可达（§15.1）。

### 9.6 S-1 豁免条目

- **豁免理由**：无源码改动；填 `+0x198`。证据：RM p.177-210（MMSCR/ERLCR/GERLCR 全位表）、
  wp12af §7；`$V/0x107240.c:148-175`；ERLCR 先例 `wp12c2_port_rate_limit.patch`。
- **影响面**：SCH 块与已交付的 ERLCR 相邻、同锁；误写可能把某队列限到 0（断流）。
  默认不写（`MIN_RATE_EN`/`MAX_RATE_EN` 复位 0 = 不限速），空配置下与今日一致。
  本板数据面只用 4 个 TX 队列（`en7581_queue_map` 4 条），MMSCR 支持 8 个——
  provider 必须只对 0..3 下发，4..7 保留。
- **验证**：QEMU 沿用 wp12c2 的 `vzalloc(0x8000)` 假窗口，逐档编码比对
  （1M/10M/100M/500M）与 `-ERANGE` 守卫（port 7、reg 0x1740 不写）；
  板级：设队列限速后用 per-queue MIB 计数验证；G1/G5/C2 回归不变。

### 9.7 回退

`classb_qshaper=0` / 删 `0xB6` 分支；已写 MMSCR 用 `0x89F9` 清 `MIN_RATE_EN`/
`MAX_RATE_EN` 并写 0。

---

## §10 C23 — EEE / LPI（**建议缓做**）

### 10.1 寄存器事实与**地址冲突**

`PMEEECR_Pp = 0x3004 + 0x100*p`（`WAKEUP_TIME_1000(31:24)`、`WAKEUP_TIME_100(23:16)`、
`LPI_THRESH(15:4)`、`LPI_MODE_EN(0)`）；`PMSR_Pp = 0x3008+0x100*p`（RO）；
`PMCR` 的 `FORCE_MODE_EEE100/1G(26/25)`、`FORCE_EEE1G/100(7/6)`。

**冲突（wp12af §8.2，本波复核）**：官方 `net` 把 `0x3000/0x3004` 当作**队列→端口映射
命令口**使用（`$N/0x6e180.c:88-101`，函数 `FUN_0006e180` 写 `0x3000` 的 bit8-15/24-31 与
`0x3004` 的 bit16-31），且该写有开关 `*(param_2+0x68)`。若该开关在 variant 39 为真，
**0x3004 归官方所有**，内核再写 `LPI_THRESH` 会破坏队列映射。

我方 `en7581_gsw.c:1048-1086` 的 `gsw_mt7531_gpio_pll_eee()` 已把
`MDIO_AN_EEE_ADV=0`（禁 EEE），与 C23 目标相反；上游 DSA 对 EN7528 明确禁 EEE。

### 10.2 选项与理由

**(a1) `+0x198`，cmd `0xB7`**，但**本波不建议实现**：

- 阻塞项 U-10：`0x6e180` 的写开关在 variant 39 是否为真未证。需板级 kprobe/
  `0x89F9` 写点 trace（一次 `port print`/`bridge` 配置会话即可）。
- 阻塞项 U-11：EN7581 是否像 EN7528 一样"开 EEE 掉包"未证。
- 若两项都通过：子命令 0 `SET_EEE`（a4 = 打包 wake/thresh/en）、1 `SET_FORCE`
  （a4 = PMCR force 位），并且必须与 `net` 的队列映射写入做**寄存器租约**：
  后端记录 `0x3004` 的"最后一次写入者"，provider 下发前先读回确认当前值符合
  EEE 语义（而非队列命令字），否则 `-EBUSY`。

### 10.3 签名

同 §3.1；后端 `en7581_gsw_classb_eee(port, sub, a4, a5)`。

### 10.4 调用点

`switch_port.c:1806-1813` / `2107-2118`（既有）。**不**新增
`ethtool_ops.get_eee/set_eee`（那需要改 `switch_port.c:2347-2363`，属源码豁免，
且官方 ethtool 表 15 个回调里本就没有 EEE——保持官方形状更好）。

### 10.5 官方不可达证明

- 反过来的证明：官方 `net` **会**写 0x3004（队列映射）。因此 C23 的"官方不可达"
  不能只靠 sub 0 普查，必须叠加 U-10 的板级 trace 与寄存器租约。**这是本包与其他
  八包的本质区别，也是建议缓做的核心理由。**

### 10.6 S-1 豁免条目

- **豁免理由**：无源码改动；填 `+0x198`。证据：RM p.410-414；wp12af §8。
- **影响面**：与官方 `net` 的队列映射命令口**同地址**；误写会破坏 `net` 的
  queue→port 编程（可能改变队列选择）。另有链路稳定性风险（EN7528 先例）。
- **验证**（若解冻）：先做 U-10/U-11 两项板级前置；QEMU 位编码；板级：
  开关 EEE 后 24 h 打流 0 丢包、`PMSR.EEE1G_STS` 正确、`0x3004` 在 `net` 会话
  前后读回一致；G1/G5 回归不变。
- **本波裁定**：**不实现**，只保留设计。U-10/U-11 闭环后再单独立项。

### 10.7 回退

不实现即无回退需求。若实现：`classb_eee=0` + 恢复 `0x3004` 复位值
`0x111E01E0` 与 `PMCR` 的 EEE 位。

---

## §11 C24 — 环路检测（LPDET）

### 11.1 寄存器事实（wp12af §9，含地址修正）

**用户给的 0x30B0/0x30B4/0x30B8/0x30C0 有误**；RM p.408 的 MAC 寄存器总表：
`0x30B0 = PFC_CTRL`、`0x30B4 = PFC_AUTO_SYNC_DLY_SEL`、`0x30B8 = SGMII_2P5G_SPD_CTRL`。
LPDET 实际为：

| 地址 | 名称 | 说明 |
|---|---|---|
| `0x30C0` | `LPDET_CTRL` | `EN6..EN0(30:24)`、`PERIOD_EN(23)`、`ALARM_EN(22)`、`PASS(21)`、`PERIOD(20)`、`LED_RATE(19)`、`THRESHOLD(18:16)`、`ST_LOOP(15,RO)`、`ST_BCST(14,RO)`、`ALARM6..0(6:0,W1C)` |
| `0x30C8` | `LPDET_SA_MSB` | 检测帧 SA[47:32]，复位 `0x88740180` |
| `0x30CC` | `LPDET_SA_LSB` | SA[31:0]，复位 `0x00000001` |
| `0x30D0` | `LPDET_RXSA_MSB` | `RXPORT(23:20)`、`SRCPORT(19:16)`，RO |

**没有 `LPDET_RXSA_LSB`**（RM 总表无此寄存器）。

### 11.2 选项与理由

**(a1) `+0x198`，cmd `0xB8`。** LPDET 是全局块（不是每端口 0x100 步长）。

- 子命令 0 `SET_CTRL`：`a4` = `EN` 位图（bit24-30 对应 P0-P6，本板只置 bit26/27/28 =
  port 2/3/4）+ `PERIOD_EN/ALARM_EN/PASS/PERIOD/LED_RATE/THRESHOLD`。
  **`ALARM_EN` 默认 0**（不驱动 LED/2 kHz 告警，避免与板级 LED 驱动冲突）。
- 子命令 1 `SET_SA`：`a4 = SA_MSB`，`a5 = SA_LSB`。
- 子命令 2 `CLR_ALARM`：`a4 = 端口掩码`（写 1 清 W1C）。
- 状态读取：`0x89F8` 读 `0x30C0`（ST_LOOP/ST_BCST/ALARM 位）与 `0x30D0`。

### 11.3 签名

同 §3.1；后端 `en7581_gsw_classb_lpdet(sub, a4, a5)`。

### 11.4 调用点

`switch_port.c:1806-1813` / `2107-2118`（既有）。

### 11.5 官方不可达证明

1. `net` 对 0x30B0/0x30C0 零写点（wp12af §11.2）。官方 `loop-protect`/`loop-detect`
   是 RouterOS 软件功能（CDB 有字符串），与硬件 LPDET 无关。
2. 0x30C0 属于 MAC 块（0x3000-0x30FF），该块在 EN7581 存在（我方已用
   0x3000/0x3008/0x3018），**不是** 0x6020 那种"不存在的窗口"。
3. sub 0 不可达（§15.1）。

### 11.6 S-1 豁免条目

- **豁免理由**：无源码改动；填 `+0x198`。证据：RM p.407-408/425-428；wp12af §9.1。
- **影响面**：使能后 MAC 会**主动往线上发检测帧**（默认 SA `88:74:01:80:00:01`），
  在现网注入未知广播/组播；`PASS=0` 时这些帧被阻塞，可能触发对端 storm control
  （与 C17 叠加需注意）。默认全关。检测帧的 EtherType/MAC DA 未在 RM 给出（U-12），
  首次上板必须抓包确认。
- **验证**：QEMU 位编码；板级：只对 lan2 使能，抓包确认帧格式与速率；
  制造环路验证 `ST_LOOP` 置位与 `ALARM2` W1C；确认管理口 lan4 不受影响（按用户指令
  不加 lan4 专门保护，靠串口兜底）；G1/G5 回归不变。

### 11.7 回退

`classb_lpdet=0` / 删 `0xB8` 分支；已使能则写 `LPDET_CTRL = 0x00130000`（复位值）。

---

## §12 C25 — 802.1x 端口/MAC/Guest VLAN

### 12.1 寄存器事实（wp12af §10）

- `VTC 0x14` 的 `GUEST_MEM(7:0)`：未通过 802.1x 的帧使用的 VLAN 成员图。
- `PSC_Pp 0x200C + 0x100*p`：`SA_LRN_CNT(31:20,RO)`、`MAC_SA_LRN(19:8)`、
  `SA_CNT_EN(5)`、`SA_DIS(4)`、`SA_LOCK(3:2)`（00 不校验 / 01 未命中丢 / 10 转
  `PCR.PORT_MATRIX` / 11 转 `VTC.GUEST_MEM`）、`TX_PORT_LOCK(1)`、`RX_PORT_LOCK(0)`。
- `BPC 0x24` 的 PAE/BPDU 位与 `RGAC1/2`：**已由 `gsw_trap_frames()`
  （`en7581_gsw.c:656-689`）全部指向 CPU**，无需再做。
- `SYS_INT_EN/STS` 的 `ARL_SEC_TAG/VLAN/IG1X_INT(30/29/28)`：不使能中断（§3.4）。

### 12.2 选项与理由

**(a1) `+0x198`，cmd `0xB9`。** 分两期：

- 第一期（建议先做）：`SA_LOCK=2'b01`（未命中即丢）+ `TX/RX_PORT_LOCK`。
  不依赖 `VTC.GUEST_MEM`，风险可控。
- 第二期：`SA_LOCK=2'b11` + `GUEST_MEM`。**阻塞项 U-13**：Guest VLAN 的 VID 来源
  未定位（CDB 无 `guest-vlan` 字符串；RM 只说 GUEST_MEM 是成员图，未说配套 VID）。
  在 VID 未定之前写 `GUEST_MEM` 会把未认证帧导到 VID 0。

子命令：0 `SET_PSC`（a4 = `sa_lock<<2 | tx_lock<<1 | rx_lock | sa_cnt_en<<5 |
mac_sa_lrn<<8`，与既有 `SA_DIS` 位不冲突——`SA_DIS` 仍由 `set_opts` 管）；
1 `SET_GUEST_MEM`（a4 = 成员位图，第二期）；2 `SET_SA_LRN`（a4 = 最大 SA 数）。

### 12.3 签名

同 §3.1；后端 `en7581_gsw_classb_dot1x(port, sub, a4, a5)`。

### 12.4 调用点

`switch_port.c:1806-1813` / `2107-2118`（既有）。

### 12.5 官方不可达证明

1. `net` 对 `VTC(0x14)`、`PSC` 锁定位零写点（wp12af §11.2）。
2. 官方 802.1x 数据面在 `misc/dot1x.ko`：只有 rx handler + miscdev ioctl，
   **不碰任何交换机寄存器**（`readelf -sW` 无 `switch_*`/`ioremap`）。
3. `PSC` 的 `SA_DIS` 由 `set_opts`（`en7581_gsw.c:1523-1549`）用
   `gsw_rmw(..., SA_DIS, ...)` 读改写；C25 用 `gsw_rmw` 写 bit3:0/bit5/19:8，
   位域不相交。
4. sub 0 不可达（§15.1）。

### 12.6 S-1 豁免条目

- **豁免理由**：无源码改动；填 `+0x198`。证据：RM p.17/19-21/26/31-32/72-73、
  wp12af §10.1；`misc/dot1x.ko` 符号表（wp12af §10.2）。
- **影响面**：`TX/RX_PORT_LOCK` 会**直接断流**；`SA_LOCK=11` 会把未认证帧整体重定向到
  Guest VLAN，改变现网转发（C 级）。按用户 2026-12-03 指令**不对 lan4 做专门保护**，
  串口兜底。默认全关。
- **验证**：QEMU 位编码 + 与 `SA_DIS` 的位域隔离（写 PSC 前后 `SA_DIS` 不变）；
  板级：先只对 lan2 开 `SA_LOCK=01`，验证未学习源丢包、已学习源放行；
  再验证 `RX_PORT_LOCK` 断流/恢复；第二期在 U-13 闭环后单独上板；
  G1/G5 回归不变。

### 12.7 回退

`classb_dot1x=0` / 删 `0xB9` 分支；已写位用 `0x89F9` 清 `PSC` 的 bit3:0/bit5 并恢复
`MAC_SA_LRN`，`VTC.GUEST_MEM` 写回复位 `0xFF`。

---

## §13 合并 S-1 修正案（可一读批准）

### 13.1 五个决策点

| # | 决策 | 本设计建议 |
|---|---|---|
| D1 | Class B 的唯一入口 = `0x89FE sub 0 → +0x198`（八包）+ 厂商 bond 三槽（C19） | **批准** |
| D2 | 是否修改 `switch/` 源码 | **不修改（0 行）**；本修正案登记的是"使用既有契约面 + 激活休眠路径" |
| D3 | 选项 (b) `+0x1a0/+0x1a8` | **否决**（§2.2 会改变官方 `net` 的回复）；仅留附录 P2 备用 |
| D4 | 选项 (c) 新槽 | **否决**（§1.3 结构不可行） |
| D5 | C23 EEE | **缓做**：U-10/U-11 闭环前不实现（0x3004 与官方队列映射同址） |

### 13.2 九包三字段索引（详见 §4.6–§12.6）

| 包 | S-1 类别 | 豁免理由（一句） | 影响面（一句） | 验证（一句） |
|---|---|---|---|---|
| C17 | 无源码改动 | 填厂商既有 `+0x198`，`net` 无 BSR 写点 | 仅 port2/3/4 的 BSR；port0 EXT1 不触碰 | QEMU 编码 + 板级读回 + 打流 |
| C18 | 无源码改动 | 填 `+0x198`，RM 全位表 | 档 1 不改转发；档 2 需与 mdb_set 互斥 | 档位互斥门 + MDB 一致性 |
| C19 | **休眠路径激活** | 用厂商导出 `switch_bond_*` + 6.18 原生 notifier | `bond_count=4`、隔离路径多一次幂等 sync_stp | QEMU workqueue + 板级 bond + trace |
| C20 | 无源码改动 | 填 `+0x198`，PIM 全位表 | 全局 PIM，写错影响所有端口优先级 | 64 DSCP 编码 + 读回 + 队列计数 |
| C21 | 无源码改动 | 填 `+0x198`，RM bit13 权威 | 跨 VLAN 泛洪边界；与 ACC_FRM 共享 PVC | RMW 隔离 + 跨 VLAN 抓包 |
| C22 | 无源码改动 | 填 `+0x198`，ERLCR 已交付 | SCH 块相邻；误写可断流；默认不限速 | 复用 wp12c2 门 + per-queue MIB |
| C23 | 无源码改动（**缓做**） | 填 `+0x198`，但 0x3004 与官方同址 | 可能破坏官方队列映射 + 链路稳定性 | U-10/U-11 前置 + 租约 + 24h 打流 |
| C24 | 无源码改动 | 填 `+0x198`，RM 地址已修正 | 主动注入检测帧；默认全关 | 抓包确认帧格式 + 环路注入 |
| C25 | 无源码改动 | 填 `+0x198`，dot1x.ko 不碰寄存器 | 断流/Guest VLAN 重定向（C 级） | 位域隔离 + lan2 单口验证 |

### 13.3 可选附录（本波**不请求**）

- **P1（ethtool EEE）**：在 `switch_port.c:2347-2363` 的 `ethtool_ops` 加
  `.get_eee/.set_eee`，并新增 `switch_type` 槽——但结构已满（§1.3），只能复用
  `+0x1a0/+0x1a8`，又回到 (b) 的官方奇偶性问题。**不建议**。
- **P2（NETLINK-31 通用回调）**：按厂商 `switch_netlink_rx`（0x104d10）恢复
  `+0x1a0/+0x1a8` 分派，并加"仅私有 obj 段"的新门。**不建议**（§2.2），
  除非未来官方 `net` 的发送面被证明不会命中该门（需要新证据）。

---

## §14 最小 diff 策略（为什么是"一个机制"而不是九个）

1. **九个功能、一个入口**：八包共用 `+0x198` + `cmd` 区分；C19 用厂商 bond 三槽。
   代码增量集中在后端一个文件（`en7581_gsw_classb.c`，新增），
   冻结核心 **0 行 diff**、`switch.h` **0 行 diff**、ABI 断言 **0 行 diff**。
2. **为什么不是九个 ioctl 命令号/九个新槽**：`struct switch_type` 只有 45 槽且已满
   （§1.3）；`switch.h` 的每个偏移都被 `switch_abi_check.c` 钉死。任何"每包一槽"
   都会破坏 alder 奇偶性。
3. **为什么不是 NETLINK-31**：会改变官方 `net` 的回复（§2.2），且需要冻结源码 patch。
4. **为什么不是 debugfs/sysfs**：S-9 第 2 款要求"官方已定义的内核契约号段优先复用，
   不新造用户态可见协议"。`0x89FE sub 0` 正是官方定义（厂商 `switch.ko` 0x107240
   就分派它），而 debugfs 不是用户态契约。
5. **provider 侧**：nova provider 通过 `ioctl(switch0, 0x89FE)` 下发 `0xB1..0xB9`，
   通过 `ioctl(switch0, 0x89F8)` 读回状态。两条都是既有通道，provider 不需要任何
   内核新符号。

---

## §15 "无官方影响"证明方法（逐包矩阵 + 四道门）

### 15.1 静态普查（已完成，本波证据）

官方二进制的 SIOCDEVPRIVATE 使用面。证据取两级：① 伪代码常量检索；② **原始指令流
反汇编**（`MOVW` 解码，覆盖 ARM 与 Thumb，避免"常量藏在立即数里"的漏检）。

**§15.1.1 指令级常量普查（本波新增，最强证据）**

```
对 /home/free/xg-040g-md/fwdfast_rea/work/rootfs/nova/bin/{net,bridge2,mesh,dot1x}
逐 4 字节(ARM)/2 字节(Thumb) 解码 MOVW 立即数，命中 0x89F0..0x89FE 的计数：

net     0x89f0=2 0x89f1=7 0x89f2=5 0x89f3=5 0x89f5=5 0x89f6=3
        0x89f8=1 0x89f9=3 0x89fa=4 0x89fb=1 0x89fc=1 0x89fe=4
        >>> 0x89f4=0 0x89f7=0 0x89fd=0 <<<
bridge2 0x89f0=2 0x89f4=1 0x89fa=2 0x89fe=11   （其它全 0）
mesh    0x89f1=2 0x89f5=1 0x89f6=1 0x89f7=1      （其它全 0）
dot1x   0x89fa=1                                  （其它全 0）
ppp     /home/.../nova/bin/ppp 不存在（ppp 是 bundle，未在 rootfs/nova/bin 下）
```

**关键**：这只能证明"哪些 ioctl 号被用到"，**不能**证明 sub 号。sub 号必须看伪代码
的第二个实参（下表）。

**§15.1.2 伪代码级 sub 号普查（判定 sub 0 是否存在）**

| 二进制 | 0x89FE 调用点（sub） | 0x89F8 | 0x89F9 | 0x89F5 | **sub 0？** |
|---|---|---|---|---|---|
| `net` | `$N/0x6fd8c.c:40`(1)、`$N/0x67714.c:36`(1)、`$N/0x6a430.c:290`(11)、`$N/0x66430.c:44`(10) | 1 文件 | 3 文件 | 5 处 | **否** |
| `bridge2` | `$B/0x2c1b4.c:38`(10)、`$B/0x29078.c:42`(2)、`$B/0x51388.c:25`(2)、`$B/0x28758.c:16`(3)、`$B/0x28694.c:19`(8) | 0 | 0 | 0 | **否** |
| `mesh` | 0 | 0 | 0 | 1 文件 | **否** |
| `ppp` | 0 | 2 文件 | 0 | 0 | **否** |

**§15.1.3 结论**

`+0x198` 的唯一入口是 **0x89FE sub 0**。上表四个官方二进制合计 4+5 = **9 个 0x89FE
调用点，sub 取值集合 = {1, 2, 3, 8, 10, 11}**，**没有 0**。
因此填充 `+0x198` 不可能改变官方进程的任何一次 ioctl 返回值。

> 备注（R-10）：`0x89F4`（`set_isolation` 直调）只有 `bridge2` 一处（指令级 1 命中，
> 伪代码无对应 `ifreqDataIoctl`，说明它走的是 `switch_port_ioctl` 的 `case 0x89f4`
> 直通路径而非 sub 号）。`0x89F7`/`0x89FD` 在 `net`/`bridge2`/`dot1x` 里**零命中**；
> `0x89F7` 只在 `mesh` 出现 1 次而伪代码无 `ifreqDataIoctl` 调用点——该命中可能是
> 数据常量而非 ioctl 号（未裁定，U-18），不影响本设计。

### 15.2 动态门（板上/QEMU，每包必跑）

**门 A — 入口 trace**：kprobe `en7581_ops_ioctl`，记录 `current->comm` 与
`(cmd,reg,a4,a5)`；跑完整 CLI 脚本（boot → `interface ethernet print` →
`bridge vlan` → `ip route` → `bonding` 配置 → `fdb print`），要求
`net`/`bridge2`/`mesh`/`ppp` 命中数 = **0**。

**门 B — 写点 trace**：kprobe `en7581_gsw_reg_write`（或 `0x89F9` 入口），
记录每次写的寄存器；与"未启用 Class B"基线逐条 diff，要求**序列完全一致**。

**门 C — 寄存器快照**：启用九包但**不下发任何配置**，读全部
`0x00-0x7FFC`（步长 4，跳过 0x6000-0x60FF），与基线快照逐字节 diff = 0。

**门 D — 既有回归套件**：同一镜像跑
`wp12merge_gate`（M1/M3/M4/M5/M6）+ `wp12v_selftest` + 板级 G1/G5，
要求 PASS 行集合与基线**完全相同**（wp12merge_five_patches.md §6.1 的
`RESULT M1=2/0 M3=12/0 M4=47/0 M5=11/0 M6=11/0`；wp12y_board26_report.md 的
G1 34/34、G5 28/28）。

### 15.3 逐包附加证明

| 包 | 附加证明 |
|---|---|
| C17 | 板级 `0x89F9` 写点 trace：`net` 进程对 0x201C/0x2030-0x2038 命中 0；port0 EXT1 未被本包写 |
| C18 | 档 2 互斥门单测：`mdb_set != NULL` 时必返 `-EBUSY` |
| C19 | 同一启动内先跑 G1/G5；kprobe `switch_port_sync_stp` 确认隔离路径调用次数与基线一致（除 bond 口） |
| C20 | PIM 默认不写：快照门 C 覆盖 0x58-0x70 |
| C21 | PVC 写前后 `ACC_FRM(bit1:0)` 不变 |
| C22 | `MMSCR*` 默认 0；`ERLCR` 路径（C2）回归 11/11 |
| C23 | U-10 trace：`net` 的 `0x3004` 写点计数（基线 vs 启用）；未闭环前不实现 |
| C24 | `LPDET_CTRL` 默认 0；未使能时线上无检测帧（抓包 0 帧） |
| C25 | `PSC` 写前后 `SA_DIS(bit4)` 不变；`BPC/RGAC` 无改动 |

---

## §16 实施顺序与依赖

```
B0 统一入口（后端 classb 多路复用器 + provider 骨架 + 门 A/B/C 脚本）   [1-2 天]
 │
 ├─ C8 单发探针（复用既有 debugfs probe；只探 0x30C0-0x30D0）  [0.5 天] ← C24 前置
 │
 ├─ C22 MMSCR（承接已交付 ERLCR；SCH 区间守卫现成）        [2 天]  ← 先做
 ├─ C21 Leaky VLAN（PVC 三位，最低风险）                    [1 天]
 ├─ C17 Storm（BSR 三档 + 单位编码）                        [2 天]
 ├─ C20 DSCP（PIM 七寄存器，全局表）                        [2 天]
 ├─ C24 LPDET（MAC 块；需先抓包定帧格式 U-12）              [3 天]
 ├─ C25 802.1x 一期（SA_LOCK=01 + PORT_LOCK）               [3 天]
 ├─ C18 档 1（QRY_FFP + MIS + RP_EN）                       [3 天]
 ├─ C23 EEE（**阻塞**：U-10/U-11 未闭环 → 本波不做）        [—]
 └─ C19 LAG（**独立轨**：notifier + PTGC + 极性验证）        [4 天]
```

**排序理由**：

1. **B0 必须最先**：九包共用入口，先有机制再谈功能；且门 A/B/C 脚本一次写好复用。
2. **C22 第一**：ERLCR 半已在板上验证（wp12c2），MMSCR 同块同锁同公式，
   边际风险最低，且能复用 `0x1000-0x16ff` 守卫。
3. **C21 第二**：只有 3 个位、复位 0、RMW 现有先例。
4. **C17/C20 次之**：纯新寄存器、无既有路径，但影响面是"配置后生效"，默认无副作用。
5. **C24 之前先做 C8 单发探针**：MAC 块 `0x30C0-0x30D0` 是我方从未访问过的地址，
   按 0x6020 教训必须先单读+单写确认存在（§17）。探针 PASS 才排 C24。
6. **C25 再后**：会断流，需要单口灰度与串口兜底。
7. **C18 档 1**：与 bridge2 软件 snooping 有真源关系，必须先证明互斥门。
8. **C23 缓做**：唯一与官方 `net` 共享寄存器的包，必须先解 U-10/U-11。
9. **C19 独立轨**：不依赖 B0；可与 C18 并行开发（但板时串行）。
   C19 的实际交付是"一条 2 口 LAG"（§6.1），验收口径要按此写。

---

## §17 风险登记册（0x6020 教训：错误访问可能停总线 → 看门狗复位）

> 0x6020 教训：`0x6000-0x60FF` 在 EN7581 上**不存在**，一次 `writel` 即 AXI 停摆，
> 在 `spin_lock_irqsave` 内死等，串口全静默，SoC 看门狗复位（wp12z H1）。
> 本波九包的目标寄存器**全部**落在 RM 已定义的块内
> （ARL 0x00-0xFF、SCH 0x1000-0x16FF、per-port ARL 0x2000-0x20FF、MAC 0x3000-0x30FF），
> **没有**一个落在 0x6000-0x61FF。
>
> **但"RM 有定义"≠"EN7581 呈现"**（R-10）：ARL/SCH/per-port ARL 三块已由我方既有代码
> 实际读写证明存在（`en7581_gsw.c` 的 ATU/VTU 路径、`wp12c2` 的 ERLCR 路径、PCR/PSC/
> PVC 路径）；**MAC 块的 `0x30C0-0x30D0`（C24 LPDET）是唯一"RM 有定义但我方从未访问过"
> 的地址**，必须先用 C8 单发探针（`debugfs/en7581_gsw/probe`，`probe_write_enable=1`）
> 做一次单读+单写，再跑 C24 的批量序列。这是 C24 的硬前置门（§11.2 子命令 0 之前）。
> 逐包风险如下。

| 包 | 目标块 | 最坏后果（写错） | 等级 | 缓解 |
|---|---|---|---|---|
| C17 | per-port ARL 0x201C/0x2030-0x2038 | `STRM_DROP=1` + 阈值 0 → **全广播/组播/未知单播被丢**，管理面可能断 | B | 默认不写；阈值下限守卫（≥1）；先写"仅检测不丢"再开 DROP；串口兜底 |
| C18 | 全局 ARL 0x18/0x1C/0xD0/0xD4 + PIC 0x2008 | `IMC.*_FR=111`（丢弃）→ **IGMP/MLD 报文被硬件吃掉**，组播中断；`JOIN_EN` 与 bridge2 抢 ATU | C | 档 1 只碰 QRY_FFP/MIS；档 2 默认禁止 + 互斥门；先抓包后使能 |
| C19 | 0x100-0x120 | `PTGC.EN=1` 但 `GRP_PORT0/1` 写错 → **把两个不相干端口聚合成一个 LAG**，环路/丢包；`SA_LRN_PORT` 改错 → FDB 学习错口 | B | 分组显式写、不从复位值推断；只允许 2/3/4；`classb_bond=0` 默认；极性 U-16 板级确认 |
| C20 | 全局 ARL 0x58-0x70 | PIM 写错 → **所有端口 802.1p 优先级错乱**，QoS 队列/丢弃顺序改变 | B | 默认不写；写前保存原值；一键恢复复位表 |
| C21 | PVC 0x2010 | 误写 bit4 当 BC → 打开的是 **IP 组播 leaky**（不是广播）；bit13 写错可能改变 VLAN 隔离边界 | B | 严格按 RM bit13=BC；RMW 保护 ACC_FRM；写后读回 |
| C22 | SCH 0x1000-0x1090 | `MIN_RATE_EN=1` + rate 0 → **该队列断流**；`MMSCR_Pj` 误写影响 8 队列模式 | B | 复用 `EN7581_GSW_SCHED_START/END` 守卫；只允许队列 0-3；默认 0 |
| C23 | MAC 0x3004 | **与官方 `net` 队列映射同址**：写 `LPI_THRESH` 破坏 queue→port 表 → 队列选择错乱；开 EEE 可能掉包 | B（高） | **本波不实现**；U-10/U-11 前置；寄存器租约 |
| C24 | MAC 0x30C0-0x30D0 | `EN` 位写错 → 对未用端口发检测帧；`PASS=0` → 检测帧被阻塞，可能触发对端 storm control；`ALARM_EN=1` 驱动 LED 与板级 LED 驱动冲突 | B | `ALARM_EN` 默认 0；只对 2/3/4；先抓包确认帧格式；默认全关 |
| C25 | VTC 0x14 + PSC 0x200C | `TX/RX_PORT_LOCK=1` → **直接断流**；`SA_LOCK=11` + `GUEST_MEM` → 未认证帧全导到 VID 0；`MAC_SA_LRN=0` → 停止学习 | C | 一期只做 `SA_LOCK=01`；二期等 U-13；单口灰度（先 lan2）；串口兜底；**不做 lan4 专门保护**（用户指令） |

**全局最大风险**：C23 的 `0x3004` 与官方 `net` 的队列映射命令口同址——这不是
"写错才出事"，而是"写对也可能与官方互相覆盖"。因此它是唯一建议**缓做**的包。

---

## §18 遗留未知（U 表，更新 wp12af §13）

| 编号 | 未知项 | 影响包 | 裁定方式 | 本波状态 |
|---|---|---|---|---|
| U-1 | `net` 的 `0x3dc28` 分支（`0x1300==0x6367` 门控的 0x201b/0x201c 读写）在 variant 39 是否可达 | C17 | 板级 `0x89F9` 写点 trace（门 B） | 未闭环；地址步长 `<<5` 表明非本板 |
| U-2 | `BSR_EXT1/2/3` 三者用途差异 | C17 | 板级逐寄存器写读 | 未闭环；默认只写 EXT1 |
| U-3 | 硬件 IGMP snooping 与 bridge2 MDB 的职责边界 | C18 | 用户裁定 + 互斥门 | 本波给出互斥设计 |
| U-4 | trunk 分组来源 | C19 | **已闭环**：复位值 (0,1)/(3,4)/(5,6)；但本板只有 2/3/4 可用，**必须显式改写 PTGC** | **本波修正** |
| U-5 | 6.18 `bonding.ko` 缺 `switch_bond_*` 调用 | C19 | **本波给出解法**：不改 bonding，后端注册 `netdevice_notifier` 消费 `NETDEV_CHANGEUPPER`/`CHANGELOWERSTATE` | **设计闭环，待实现** |
| U-6 | PIM 基址 | C20 | **已裁定 0x58-0x70**（RM 权威） | 闭环 |
| U-7 | PVC bit13=BC / bit4=IPM | C21 | 板级写 bit13 验证广播 leaky；写 bit4 验证 IP 组播 leaky | 未闭环 |
| U-8 | `PT_VPM(bit12)` 是否存在 | C21 | 不实现（RM 写 REV0） | 裁定：不实现 |
| U-9 | `MMSCR_Pj` bit31:1 保留；ERLCR 与 MMSCR 叠加顺序 | C22 | 板级写读 | 未闭环 |
| U-10 | `net` 的 `FUN_0006e180` 在 variant 39 是否真写 `0x3004` | C23 | 板级 kprobe/写点 trace | **未闭环 → C23 阻塞** |
| U-11 | EN7581 是否需禁 EEE（EN7528 先例） | C23 | 板级链路稳定性测试 | 未闭环 |
| U-12 | LPDET 检测帧的 EtherType/MAC DA | C24 | 板级抓包 | 未闭环 |
| U-13 | Guest VLAN 的 VID 来源 | C25 | 查 RouterOS 802.1x 配置模型 / CDB | 未闭环 → 二期阻塞 |
| U-14 | `ARL_SEC_IG1X_INT` 的 "1G" 含义 | C25 | RM 无更多说明；按 802.1X 解；不使能中断 | 裁定：不使能 |
| **U-15** | RouterOS `/interface bonding` 是否使用内核 `bonding.ko` | C19 | 板级 `lsmod`/`dmesg` + notifier 触发计数 | **新增，未闭环** |
| **U-16** | `+0x100` 的 active 极性（冻结 `switch_bond_set_state` 用 `3-state`，`BOND_STATE_ACTIVE=0`，两者叠加后语义需实测） | C19 | 板级：建 2 口 bond，观察活动口与 `PTGC`/`LINK_DWN` 是否一致；后端保留一个极性常量 | **新增，未闭环** |
| **U-17** | `0x89FE sub 0` 在官方其它平台后端（ath8327 等）的 cmd 取值 | 全部 | 交叉参考；本设计用 0xB1-0xB9，未知 cmd 一律 `-EINVAL` | 新增，低风险 |
| **U-18** | `mesh` 的 `0x89F7` 命中是 ioctl 号还是数据常量 | 无（不属九包） | 若未来 mesh 需接管交换机，先裁定 | 新增，不阻塞 |

---

## §19 交付清单与自检

- 本文件：`$S/switch/wp12ai_classb_s1_design.md`
- 校验和：`$S/switch/SHA256SUMS.wp12ai`
- 自检：
  - [x] 九包逐包给出：选项 + 理由、冻结核心签名、调用点（file:line）、官方不可达证明、
        S-1 三字段（豁免理由/影响面/验证）、回退
  - [x] 单一分派机制已论证（`+0x198`），并给出 (b)/(c) 的否决理由
  - [x] 无官方影响证明方法：静态普查（§15.1）+ 四道门（§15.2）+ 逐包附加（§15.3）
  - [x] 实施顺序与依赖图（§16），含 C22 半交付与 C19 事件源的处置
  - [x] 风险登记册逐包（§17），标注 0x6020 教训与最坏后果
  - [x] 未修改任何既有文件；未构建；未上板；未 git
  - [x] 所有寄存器地址标注 RM 页码或 wp12af 章节；所有冻结调用点标注 `$R/switch/` 行号
  - [x] 与用户给定值不一致处已显式修正：PIM 基址 0x58-0x70、LPDET 地址 0x30C0 系列、
        PVC BC=bit13、PT_VPM 不存在、trunk 复位分组在本板只有 (3,4) 可用

### 与既有文档的关系

- 本文件的"九包全部不需要改 `switch/` 源码"是**新结论**，与 wp12ae 的"S-1 三件套
  （C6/C7/C19）"口径不同：C19 仍登记为休眠路径激活，C17/C18/C20-C25 降为"填既有槽"。
- C22 的 ERLCR 半与 `wp12c2_rate_limit_impl.md` 一致；本文件只补 MMSCR 设计。
- C25 的 PAE trap 与 `wp12ac` §3.1 一致（`gsw_trap_frames()` 已覆盖），本文件只补
  PSC/VTC 部分。
- wp12af §11 的"官方 net 不写 C17-C25 寄存器"结论本波复核成立，并新增了
  `bridge2`/`mesh`/`ppp` 三个二进制的普查（§15.1）。
