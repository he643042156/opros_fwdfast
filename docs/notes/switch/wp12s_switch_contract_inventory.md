# WP12s / S-1 — 交换机内核契约权威清单（REA 侦察，步骤 1）

- 角色：子代理 S1（switch REA inventory），S-7 步骤 1「REA → 伪代码」
- 日期：2026-12-02（UTC）
- 平台：Nokia XG-040G-MD（Airoha EN7581 / AN7581），官方 RouterOS 7.26beta7 用户态，
  我方 6.18.60 realdev 内核；交换机剖面 `rb,switch-mt7531ae`，运行期
  `switch0 id=51 variant=39`
- 输入：
  - 官方 `net`：`work/rootfs/nova/bin/net`，sha256 `fc7ab1e5a2ac23ad363a9239bd15ca71440932f12adda264653d894be9029c95`
  - 厂商标 `switch.ko`（Linux 5.6.3，AArch64）：`work/rootfs/lib/modules/5.6.3/drivers/net/switch.ko`，
    sha256 `f933371fb3167aefde9a4c4e0c5b2c35e548ac601c44d26b856f6cc0e45e7054`
  - 冻结重建：`work/fwdfast_kmod/switch/`（我方的 6.18.60 `switch.ko`，sha256 `1803b466…8071`）
  - 我方后端：`work/fwdfast_kmod/en7581_fp/`（`en7581_fp.ko`，sha256 `09cd90f9…050c`）
  - 契约：`work/fwdfast_kmod/realdevice_merge/CONTRACT.md`
  - `net` 伪代码语料：`work/pseudocode_user/nova__bin__net/functions/`（REA / Ghidra 12.2）
  - 厂商 `switch.ko` 伪代码：`work/pseudocode/lib__modules__5.6.3__drivers__net__switch/functions/`
- 约束：只读语料、只新建文件；全部 ARM ELF 分析在服务器端完成；本波零构建、零上板、
  零 git；不修改任何既有文件
- 交付：本文件 + `switch/rea_evidence_s2/01..08` + `switch/SHA256SUMS.wp12s_switch`

---

## 0. 结论速览

| 问题 | 结论 |
|---|---|
| 本板用户态真正在用的交换机控制通道 | **SIOCDEVPRIVATE ioctl（0x89F0–0x89FE）**；NETLINK-31 仅 best-effort，不可达芯片 |
| Music 家族 0x40–0x54 | **平台不适用**（variant 39 → `MediatekSwitchOps`，不是 `MusicSwitchOps`）；且其数据面经 NETLINK-31 `+0x1a0/+0x1a8`，厂商全部后端为 NULL |
| S1 家族 0x33–0x37 | **已挂载、可用**；内核通道全部走 0x89F8/0x89F9 寄存器读写（variant 39 上） |
| QoS 家族 0x72–0x7e | **无内核通道**：`net` 侧无对应 ioctl，NETLINK-31 目标槽为 NULL；属 Music/S1 扩展页架构，本板不适用 |
| VLAN 翻译（`switch/vlan add`） | **CLOSED-BY-GATE**：`net` 三处同步函数在 variant>0xd 时首行返回；寄存器 0x44/0x40、0x610/0x614 是 **0x89F9 写**，不是 NETLINK-31（**修正 wp12e §4.4.1**） |
| 新后端模块能否在 6.18 注册 | **能，且已有先例**：`register_switch_type()` 为 `EXPORT_SYMBOL`，`en7581_fp.ko` 已按此方式注册 id 51 |
| 新后端能否接管 NETLINK-31 | **不能（干净做法）**：冻结 `switch_nl.c` 的 `sw_handle_msg()` 从不调用 `+0x1a0/+0x1a8`；S-1 合规的扩展面是 **ioctl ops**（`+0x110 fdb_get`、`+0x158 set_mirror`、`+0x198 ioctl`、`+0x168/+0x170 read/write`） |
| 最紧迫的真实缺口 | `net` 会调用 **0x89FE sub 11（FDB 查询）**，而 `en7581` 的 `fdb_get` 为 NULL → 冻结核心 `break` 后回显描述符（静默无结果） |

---

## 1. 方法与证据索引

### 1.1 地址约定

- 厂商 `switch.ko`（Ghidra 基址偏移 +0x1006a0）：Ghidra 地址 = ELF 节 VMA + 0x1006a0，
  例如 `switch_netlink_rx` Ghidra 0x104d10 = 文件 `.text+0x4670`；`switch_ioctl`
  Ghidra 0x107240 = `.text+0x6ba0`。
- `net` 为已 strip 的 ARM32 ELF（EABI5），只能用**函数号 + 语料 file:line** 引用，
  无法用 `readelf -s` 解析静态地址。

### 1.2 证据文件（全部位于 `switch/rea_evidence_s2/`）

| 编号 | 文件 | 内容 | 源 sha256 |
|---|---|---|---|
| 01 | `01_netlink31_dispatch.txt` | `switch_netlink_rx` 0x4670 反汇编：长度门、锁、op4/op5/op6、属性遍历 | `f933371f…7054` |
| 02 | `02_switch_ioctl_contract.txt` | `switch_ioctl` 0x6ba0 反汇编 + 0x89FE 子命令分派 + 冻结等价实现 | `f933371f…7054` |
| 03 | `03_export_table_ksymtab.txt` | `__ksymtab`/`__ksymtab_gpl` 141+9 项、PREL32 重定位、导出名全集 | `f933371f…7054` |
| 04 | `04_net_switch_handlers.txt` | `net` 侧 S1/Music/QoS 处理器注册与 `/nova/store/net/*` 路径 | `fc7ab1e5…2c95` |
| 05 | `05_netlink31_senders_census.txt` | `net` 侧协议 31 构造器与全部 18 个发送点 + 10 个订阅 | `fc7ab1e5…2c95` |
| 06 | `06_net_variant_gates_callsites.txt` | 变体谓词、Ops 工厂、三处 variant>0xd 门、0x89FE 全部 4 个调用点、寄存器助手调用面 | `fc7ab1e5…2c95` |
| 07 | `07_ops_gap_matrix.txt` | `switch_type` 偏移表 vs `en7581` 实现/NULL、逐槽消费者 | 见文件头 |
| 08 | `08_dt_registration.txt` | 厂商 `.rodata` 兼容串/配置、冻结 of_match 表、注册符号、6.18 现状 | 见文件头 |

---

## 2.（a）处理器家族 → 内核通道 → 内核槽位 → 状态

### 2.1 总表

| 家族 | 处理器 ID | `net` 存储路径 | 内核通道 | 内核槽位（`switch_type`） | 本板状态 |
|---|---|---|---|---|---|
| S1 switch-config | 0x33 | `/nova/store/net/switch-config` | ioctl 0x89F1/0x89FA/0x89F0 | 核心 `switch_ioctl`（非 ops） | **可用**（WP8 已修，见 CONTRACT §4） |
| S1 switch-macs | 0x34 | `/nova/store/net/switch-macs` | 同上 + 0x89F8/0x89F9 | `+0x168/+0x170` | **可用** |
| S1 switch-vlans | 0x35 | `/nova/store/net/switch-vlans` | 0x89F9 写寄存器 0x44/0x40 或 0x610/0x614 | `+0x170` | **CLOSED-BY-GATE**（variant 39 首行返回，§2.2） |
| S1 switch-acl-entries | 0x36 | `/nova/store/net/switch-acl-entries` | Ops 虚表 + 寄存器；`net` 侧 `FUN_0006896c` | `+0x170`（经 Ops vtbl） | **部分**：ACL 同步经 Ops 虚函数，`net` 内部 stub（`FUN_00066c14` 打印 `resetRules not implemented!`） |
| S1 switch-ports | 0x37 | `/nova/store/net/switch-ports` | ioctl 0x89F1/0x89FA/0x89F0 + 0x89FE sub 1/10/11 | `+0x90/+0x58/+0x110` | **可用**（`+0x110 fdb_get` 为 NULL → 见 §2.3） |
| Music 0x40 unicast-fdb | 0x40 | `/nova/store/net/music/ufdb` | NETLINK-31（`+0x1a0`）+ 0x89F9 | `+0x1a0`（NULL） | **平台不适用**（variant 39 → MediatekSwitchOps） |
| Music 0x41 multicast-fdb | 0x41 | `music/mfdb` | 同上 | `+0x1a0`/`+0x1a8` | 同上 |
| Music 0x42 reserved-fdb | 0x42 | `music/rfdb` | 同上 | 同上 | 同上 |
| Music 0x43 vlan | 0x43 | `music/vlan` | NETLINK-31 | `+0x1a0` | 同上 |
| Music 0x44 egress-vlan-tag | 0x44 | `music/vlan-egress-tag` | NETLINK-31 | `+0x1a0` | 同上 |
| Music 0x45 ingress-vlan-translation | 0x45 | `music/vlan-ingress-trans` | NETLINK-31 | `+0x1a0` | 同上 |
| Music 0x46 egress-vlan-translation | 0x46 | `music/vlan-egress-trans` | NETLINK-31 | `+0x1a0` | 同上 |
| Music 0x47 mac-based-vlan | 0x47 | `music/vlan-mac-based` | NETLINK-31 | `+0x1a0` | 同上 |
| Music 0x48 one2one-vlan | 0x48 | `music/vlan-one2one` | NETLINK-31 | `+0x1a0` | 同上 |
| Music 0x49 protocol-based-vlan | 0x49 | `music/vlan-proto-based` | NETLINK-31 | `+0x1a0` | 同上 |
| Music 0x4a port-isolation | 0x4a | `music/port-isolation` | 0x89FE sub 10 | `+0x58`（NULL） | **部分可用**（ioctl 可达，但后端 NULL） |
| Music 0x4b port-leakage | 0x4b | `music/port-leakage` | NETLINK-31 | `+0x1a0` | 平台不适用 |
| Music 0x4c policy | 0x4c | `music/policy` | NETLINK-31 | `+0x1a0` | 平台不适用 |
| Music 0x4d shaper | 0x4d | `music/shaper` | NETLINK-31 | `+0x1a0` | 平台不适用 |
| Music 0x4e trunk | 0x4e | `music/trunk` | NETLINK-31 | `+0x1a0` | 平台不适用 |
| Music 0x4f qos-group | 0x4f | `music/qos-group` | NETLINK-31 | `+0x1a0` | 平台不适用 |
| Music 0x50 acl | 0x50 | `music/acl` | Ops vtbl + 寄存器 | `+0x170` | 部分（同 0x36） |
| Music 0x51 qos-dscp-map | 0x51 | `music/qos-dscp-map` | NETLINK-31 | `+0x1a0` | 平台不适用 |
| Music 0x52 port-policer | 0x52 | `music/port-policer` | NETLINK-31 | `+0x1a0` | 平台不适用 |
| Music 0x53 policer-qos-map | 0x53 | `music/policer-qos-map` | NETLINK-31 | `+0x1a0` | 平台不适用 |
| Music 0x54 port | 0x54 | `music/port` | 0x89F9 + NETLINK-31 | `+0x170`/`+0x1a0` | 部分 |
| QoS 0x72 config | 0x72 | `/nova/store/net/qos/config` | 无 | — | **无通道** |
| QoS 0x73 profile | 0x73 | `qos/profile` | 无 | — | 无通道 |
| QoS 0x74 map | 0x74 | `qos/map` | 无 | — | 无通道 |
| QoS 0x75 map-vlan | 0x75 | `qos/map-vlan` | 无 | — | 无通道 |
| QoS 0x78 map-ip | 0x78 | `qos/map-ip` | 无 | — | 无通道 |
| QoS 0x79 txq | 0x79 | `qos/txq` | 无 | — | 无通道 |
| QoS 0x7a txman | 0x7a | `qos/txman` | 无 | — | 无通道 |
| QoS 0x7e pfc | 0x7e | `qos/pfc` | 无 | — | 无通道 |

引用：处理器注册见 `04_net_switch_handlers.txt` §A/§B/§D/§E；`net` 0x24cbc 行 441/465/473/483/501
分别注册 0x33/0x34/0x35/0x36/0x37，随后 `malloc(0x1848)+FUN_00084c80`（Music）与
`malloc(0x9b8)+FUN_001769bc`（QoS），QoS 处理器 0x72/0x73/0x74/0x75/0x78/0x79/0x7e 在行 508–515。

### 2.2 CLOSED-BY-GATE：VLAN 家族（含 wp12e §4.4.1 更正）

三处同步函数在 variant 39 上**首行即返回**：

| 函数 | 门（原始行） | variant 39 结果 |
|---|---|---|
| `FUN_0006874c`（switch-vlans 变更同步） | 行 29：`if (0xd < *(uint *)(iVar5 + 0x1c)) return;` | 返回（不写寄存器） |
| `FUN_00068864`（VLAN 表转储） | 行 28：`if (0xd < uVar3) return;` | 返回 |
| `FUN_00066b44`（VLAN 回放） | 行 31：`if (0xd < *(uint *)(iVar3 + 0x1c)) return;` | 返回 |

门后的两条路径（仅 variant ∈ {4,5,6,8} 的 bitmask `0x170`，或 variant ∈ {7,10,14}
的 bitmask `0x2480`）分别执行：

- `0x170` 路径：`FUN_000603d4(iVar5, 0x44, uVar2 | 0x800)` 与
  `FUN_000603d4(..., 0x40, ... | 10)`（`0x6874c` 行 35–37）
- `0x2480` 路径：`FUN_000603d4(..., 0x610, ... | 0x100000)` 与
  `FUN_000603d4(..., 0x614, ... | 0x80000002)`（`0x6874c` 行 56–59）

而 `FUN_000603d4` 的实现（`06_net_variant_gates_callsites.txt` §I）是：

```
local_18 = 1;                       /* {1, reg, val} 描述符 */
uStack_1c = param_2;  uStack_14 = param_4;
nv::ifreqDataIoctl(&uStack_1c, &local_18, 0x89f9);   /* <-- SIOCDEVPRIVATE 0x89F9 */
```

**因此 wp12e §4.4.1 的「0x44/0x40、0x610/0x614 是 NETLINK-31 消息」是错的**：
它们是 **0x89F9 寄存器写**（`ifreqDataIoctl(cmd=0x89f9)`），走 ioctl 通道而非 NETLINK-31。
其余结论（variant 39 直接返回、CLI `vlan add` 为官方有意不支持）不变。

### 2.3 S1 家族在本板上的实际通道

`net` 全语料中 0x89FE 只有 **4 个调用点**（`06` §K）：

| 调用点 | 子命令 | 语义 | 内核落点 |
|---|---|---|---|
| `FUN_00066430` 行 44 | sub 10 | 16 字节端口隔离位图 | `switch_port_set_isolation` → `+0x58`（en7581 NULL） |
| `FUN_00067714` 行 36 | sub 1 | STP 状态（arg 0x83） | `switch_port_sync_stp` → `+0x90`（en7581 已实现） |
| `FUN_0006fd8c` 行 40 | sub 1 | STP 状态（arg 0x83） | 同上 |
| `FUN_0006a430` 行 290 | 未解码字段（伪代码为 `local_48`，需按寄存器布局复核；语料中同函数无 second-word 常量） | FDB 表遍历/查询 | `type->fdb_get` `+0x110`（en7581 **NULL**）；若 sub 非 11 则落到 `default: break` 静默回显 |

`net` **从不**使用 0x89FE sub 0/2/4/5/6/7/9。寄存器访问则全部经两个助手：

- `FUN_000603d4`（写 → 0x89F9，描述符 `{1, reg, val}`）：**67** 个调用文件
- `FUN_00060384`（读 → 0x89F8）：**54** 个调用文件
- 批量：`FUN_00060418`（4 个调用者）、`FUN_0006047c`（2 个调用者），描述符 `{count, (reg,val)...}`

FDB 转储 `FUN_0006a430` 按 variant 选择寄存器窗口（`06` §M）：v4/5/6/8 → 0x54/0x58/0x50；
v0xf → 0x501/0x500/0x502 + 0x520–0x526；v0x29/0x16 → 0x740+；**其余（含 39）→ 0x600/0x604/0x608/0x60c**。

### 2.4 Ops 工厂：variant 39 → `MediatekSwitchOps`

`FUN_000927ec`（`06` §C）：

- `<9`：1/2 → ICPlus175C178C；3 → ICPlus175D；4/5 → S16；6/8 → S17
- `0x2c` → S27New；`FUN_00067f44` 真（variant ∈ {7,10,14} 或 `0x2c`）→ S27
- `FUN_00067f7c` 真（variant ∈ **{0x22, 0xe, 0x2d, 0x27}**）→ **MediatekSwitchOps**
- `0xf` → Realtek；9/0xb/0xc → Music；0x29/0x16 → PPE

`0x67f7c` 的判据是 `param_1 == 0x22 || param_1 == 0xe || param_1 == 0x2d || param_1 == 0x27`，
variant 39（0x27）命中 → 本板永远是 `MediatekSwitchOps`，**不是** `MusicSwitchOps`。
这从用户态一侧独立证实了「Music 0x40–0x54 在本板平台不适用」。

---

## 3.（b）NETLINK-31 协议规格与新后端可实现的挂点

### 3.1 接收分派（厂商 `switch_netlink_rx` 0x4670）

- 长度门：`nlmsg_len - 0x10 > 0xb`（即 payload ≥ 12 字节），否则丢弃（0x4678–0x4688）
- 锁：op ≤ 5 取框架互斥量 `DAT_00108ef8`（`.data+0x1e8`）；op > 5 取 `rtnl_lock`（0x49f0）
- 遍历 `switch_macs` 链表（`.data` 头，stride 0x4f8）；`mac->type` 在 `mac+0xa0`
  （0x4804 `ldr x1,[x20,#160]`）；`ports_by_id` 在 `mac+0x528`（0x47f8 `ldr x0,[x0,#1320]`）
- **op 4（PORT）**：`payload[1] < 0x80` 且端口存在且槽非 NULL → `type+0x1a8(port, nlh)`
  （0x4808 `ldr x2,[x1,#424]`）
- **op 0/1/2/3（GET/SET/ADD/DEL 通用）**：`payload[0] == -1` 或 `== mac->switch_index`
  （`+0x10`）时 → `type+0x1a0(mac, nlh)`（0x482c `ldr x2,[x0,#416]`）
- **op 5（IFINDEX）**：`dev_get_by_index(&init_net, payload[1])`；`dev->features` bit25
  （`dev+0x21c`）；按属性 type 1 拷 0x20 字节进 `dev+0x4a8` 的 per-CPU 计数块；
  `dev+0x478` 递减；不回复
- **op 6 obj 0（EVENT/BOND）**：`type->bond_count`（`+0x28`）≠ 0 时，每 `switch_mac`
  构造一条 `nlmsg_type=0x600`、`len=0xc` 的回复（builder 0x17c0），
  `netlink_unicast(..., flags 0x40)`；属性：type 1（4 字节，bond 槽号）、type 2（4 字节）、
  type 4（0x10 字节端口位图）

### 3.2 线格式

```
struct nlmsghdr { u32 len; u16 type; u16 flags; u32 seq; u32 pid; }
type = (op << 8) | (obj & 0xff)
payload[0..2] = a, b, c   (12 字节固定前缀)
attrs: struct nlattr { u16 len; u16 type; data[]; } 4 字节对齐
```

`net` 侧构造器 `FUN_00060300`（`05` §A）：len=0x10、flags=1、payload 取
`*(param_4+4)/param_5/param_6`；TLV 助手 `FUN_00176da0`（`05` §B）：`u16 总长(=len+4)`、
`u16 字段号`、数据补齐到 4。

### 3.3 `net` 发送面普查（18 个 `FUN_00060300` 调用点，`05` §D）

| 类型 | 发送点（file:line） | 语义 |
|---|---|---|
| 0x600 | `0x63e60.c:229` | switch 变更（唯一被核心 op-6 回复的类型；本板 `bond_count=0` 故永不回复） |
| 0x800 | `0x176fc4`、`0x1810b8:52`（带 TLV） | Music/端口事件 |
| 0x801 | `0x1822dc` | 事件 |
| 0x802 | `0x176dfc`、`0x176eb0`（带 TLV） | 事件（TLV 体 `FUN_00176da0`） |
| 0x803 | — | 订阅侧类型 |
| 0x100 | `0x1810b8:52`、`0x18163c` | Prestera/Music |
| 0x107 | `0x181010`、`0x1810b8` | 同上 |
| 0x108 | `0x17d620` | 同上 |
| 0x10c | `0x180c18` | 同上 |
| 0x10e | `0x17d18c:33` | 同上 |
| 0x200/0x202/0x204/0x205/0x206/0x207 | `0x182df0`、`0x17d590`、`0x17dee4`、`0x180ad4`、`0x17dd4c`、`0x182bc0` | 事件/查询 |
| 0x300±/0x301/0x501 | `0x17d18c`、`0x17d220`、`0x17d590`、`0x17d620`、`0x180c18`、`0x181010`、`0x18163c` | FDB/VLAN 属性 |

订阅（`FUN_0017d788`，`05` §F）：0x203、0x202、0x205、0x108、0x300、0x206、0x800、0x801、
0x803、0x207 —— **不含 0x600**，故 op-6 bond 回复无人消费。

### 3.4 新后端可实现的挂点（不碰冻结 `switch.ko`）

| 挂点 | 可达性 | 说明 |
|---|---|---|
| `+0x1a0 reserved_1a0` | **不可用**（干净做法） | 厂商核心会调，但冻结 `switch_nl.c` 的 `sw_handle_msg()` 从不调用；改它 = 冻结违例 |
| `+0x1a8 reserved_1a8` | 同上 | 同上 |
| `+0x110 fdb_get` | **可用（当前 NULL）** | `net` 的 0x89FE sub 11 直达；填上即闭合 FDB 查询 |
| `+0x158 set_mirror` | **可用** | 主设备 0x89F5 |
| `+0x198 ioctl` | **可用** | 0x89FE sub 0（端口与主设备两条路径） |
| `+0x168 read` / `+0x170 write` | **已实现** | 0x89F8/0x89F9，`net` 的 67+54 个调用文件全部经此 |
| `+0x58 set_isolation` | 可用（ioctl 可达） | `net` 0x89FE sub 10；当前 NULL |

---

## 4.（c）注册可行性判定（6.18.60）

### 4.1 符号证据

- 厂商 `switch.ko`：`__ksymtab` 141 项 + `__ksymtab_gpl` 9 项，全部 R_AARCH64_PREL32
  （`03_export_table_ksymtab.txt`）。关键导出：`register_switch_type`（0x568）、
  `unregister_switch_type`（0x590）、`switch_find_type`（0x5b0）、
  `switch_netlink_multicast_ex`（0x1b08）、`switch_netlink_unicast_ex`（0x1b60）、
  `switch_ioctl`（0x6ba0，GLOBAL）；GPL：`switch_bond_add/del/set_state`。
  `switch_netlink_rx`（0x4670）是 **LOCAL**，模块不可达。
- 冻结 `switch.ko`（6.18.60）：`Module.symvers` 49 行（sha256 `abe3496c…6bbe`），含
  `register_switch_type`、`switch_ioctl`、`switch_find_type`、`switch_netlink_unicast_ex`、
  `switch_netlink_multicast_ex`、`switch_macs` 等（`08` §C）。
  `readelf` 证实 `__ksymtab_register_switch_type`、`__ksymtab_switch_ioctl` 存在（`08` §D）。
- 6.18.60 基线内核 `Module.symvers`（`/home/free/xg-ros/artifacts-6.18/Module.symvers`，
  9,532 行）中 **没有任何 `switch` 命名空间条目**（`08` §H）——`switch.ko` 是树外模块，
  这恰好证明「新后端 = 另一个树外模块，链接到 `switch.ko` 的导出」这条路是成立的。

### 4.2 设备树匹配

- 厂商 `.rodata+0x1540` = `"rb,switch-mt7531ae"`；配置数据 `.rodata+0x1830` = `{0x33,0x27}`
  = `{51, 39}`（`08` §A）。冻结 `switch_type.c` 的 `switch_cfg_mt7531ae = {51, 39}` 与
  of_match 表（行 140–186）完全一致；`switch_find_node`（厂商 0x101b20）据此解析。
- 我方 `en7581_fp` 的 DT 匹配是 `"rb,eth-en7581-fp"`（`en7581_fp.h:72`），
  `switch_type` id = 51（`en7581_fp.h:68`），与 of_match 的 `{51,39}` 对得上。

### 4.3 结论

**可以注册，且已有完整先例**：`en7581_main.c:767` 在 `platform_driver_register()` **之前**
调用 `register_switch_type(&en7581_switch_type)`，`en7581_probe()` 里
`switch_init_of(fp->mac, fp->sw.np, fp->sw.data)`（`en7581_main.c:509`）解析 id 51；
`en7581_fp.ko` 的 20 个 UND 符号全部由冻结 `switch.ko` 提供（`08` §F）。

**限制**：`switch_ioctl` 只有一个导出，且 `ndo_do_ioctl`/`ndo_siocdevprivate` 两条
netdev 路径都要由后端自己挂（`en7581_main.c:320–321`、`en7581_dp.c:633–634`）。
6.18 的 `net_device` 仍保留 `ndo_do_ioctl`（`include/linux/netdevice.h:1435`），但
SIOCDEVPRIVATE 实际只走 `ndo_siocdevprivate`，所以后端必须两个都挂。

**若需要 NETLINK-31 扩展**：唯一干净路径是新增**独立**的 NETLINK 31 消费者
（`netlink_kernel_create` 同一协议号会冲突），或在 S-1 授权下修改冻结
`switch_nl.c` 的 `sw_handle_msg()` 增加对 `+0x1a0/+0x1a8` 的分派。本波不建议后者。

---

## 5.（d）Ops 表缺口矩阵（`+0x48 .. +0x1a8`）

| 偏移 | 成员 | en7581 | 消费者（冻结核心） | 用户态特性 | 可填 |
|---|---|---|---|---|---|
| +0x48 | set_bandwidth | **NULL** | `switch_port.c:1118/1901/1906` | 0x89F2/0x89F3（Music/S27 Ops 路径） | 是 |
| +0x50 | set_switched | 实现 | `switch_port.c`（open/bringup） | 数据面 xmit | — |
| +0x58 | set_isolation | **NULL** | `switch_port.c`（`switch_port_set_isolation`） | 0x89FE sub 10 | 是 |
| +0x60 | set_enabled | 实现 | `switch_port.c:1115/1152` | 端口 up/down | — |
| +0x68 | set_mac_address | **NULL** | `switch_port.c:1248` | ndo_set_mac_address | 是 |
| +0x70 | port_xmit | 实现 | `switch_port.c:918` | ndo_start_xmit | — |
| +0x78 | port_xmit_fast | 实现 | `switch_port.c:975/1038` | 快速路径 | — |
| +0x80 | link_changed | 实现 | `switch_port.c:1433` | PHY 链路回调 | — |
| +0x88 | info | 实现 | `switch_port.c:1565` | ethtool drvinfo | — |
| +0x90 | set_stp | 实现 | `switch_port.c`（sync_stp） | 0x89FE sub 1 | — |
| +0x98 | set_bridge | **NULL** | `switch_port.c:2128` | 0x89FE sub 2（net 不调用） | 是 |
| +0xa0 | set_aging | 实现 | `switch_port.c:2166` | 0x89FE sub 9（net 不调用） | — |
| +0xa8 | set_opts | 实现 | `switch_port.c:1865` | 0x89FE sub 8（net 不调用） | — |
| +0xb0 | port_flush | 实现 | `switch_port.c:2311` | 0x89FE sub 3 | — |
| +0xb8 | port_add_vlan | 实现 | `switch_port.c:1833/2138` | 0x89FE sub 4（net 不调用） | — |
| +0xc0 | port_del_vlan | 实现 | `switch_port.c:1843/2147` | 0x89FE sub 5（net 不调用） | — |
| +0xc8 | port_set_vlan_opts | 实现 | `switch_port.c:1855` | 0x89FE sub 6（net 不调用） | — |
| +0xd0 | flush_vlan | **NULL** | `switch_port.c:2159` | 0x89FE sub 7（net 不调用） | 是 |
| +0xd8 | mdb_set | **NULL** | `switch_dev.c:234/291` | switchdev MDB | 是 |
| +0xe0 | mdb_update | **NULL** | `switch_dev.c:318/326` | switchdev MDB | 是 |
| +0xe8 | update_mc_flooding | **NULL** | `switch_dev.c:328/1073` | 组播泛洪 | 是 |
| +0xf0 | bond_flush | **NULL** | `switch_dev.c:897` | bond | 是 |
| +0xf8 | bond_add | **NULL** | `switch_core.c:322`、`switch_dev.c:895` | bond | 是 |
| +0x100 | bond_set_state | **NULL** | `switch_dev.c:784/939` | bond | 是（需 `bond_count>0`） |
| +0x108 | fdb_set | 实现 | `switch_dev.c:464/489` | switchdev FDB（bridge2） | — |
| +0x110 | fdb_get | **NULL** | `switch_port.c:2175/2180` | **0x89FE sub 11（net 会调用）** | **是（优先）** |
| +0x118–+0x150 | init..set_l2mtu | 实现 | 生命周期 | — | — |
| +0x158 | set_mirror | **NULL** | `switch_port.c:2258` | 主设备 0x89F5 | 是 |
| +0x160 | set_mirror_port | **NULL** | `switch_port.c:1894` | 端口 0x89F5 | 是 |
| +0x168 | read | 实现 | `switch_port.c:2233/2248` | 0x89F8 | — |
| +0x170 | write | 实现 | `switch_port.c:2213/2223` | 0x89F9 | — |
| +0x178 | update_stats | 实现 | `switch_port.c:474/1284/1613` | ethtool stats | — |
| +0x180 | dump | **NULL** | `switch_port.c:2194` | 主设备 0x89FB | 是 |
| +0x188 | dump2 | **NULL** | `switch_port.c:2198` | 主设备 0x89FC | 是 |
| +0x190 | self_test | **NULL** | `switch_port.c:646/701` | ethtool self_test | 是 |
| +0x198 | ioctl | **NULL** | `switch_port.c:1807/2112` | 0x89FE sub 0 | 是 |
| +0x1a0 | reserved_1a0 | **NULL** | 无（冻结 `switch_nl.c` 不调用） | NETLINK-31 通用 | 否（冻结） |
| +0x1a8 | reserved_1a8 | **NULL** | 无（同上） | NETLINK-31 PORT | 否（冻结） |

`en7581_switch_ops.c` 的 ops 表在行 225–290；「故意留 NULL」清单在行 11–20。
`bond_count = 0`（`en7581_switch_ops.c:232`），因此 `+0xf8/+0x100/+0xf0` 三个 bond 槽
即使填了也不会被调用（`switch_dev.c:757/801/871` 先判 `bond_count`）。

---

## 6.（e）逐家族授权核查（内核工作量与 S/M/L/XL 规模）

| 家族 | 用户态现状 | 内核必须做的事 | 工作量 | 判定 |
|---|---|---|---|---|
| **VLAN 翻译**（Music 0x44–0x49） | `net` 三处同步在 variant 39 首行返回（§2.2） | 要「超出官方奇偶」就必须新写 Music Ops 并让 `net` 发出消息——用户态不可改，**不可行**；若只做桥 VLAN 硬件卸载则与 CLI 无关 | **M**（桥卸载）/ **不可行**（CLI） | 平台不适用归档 |
| **ACL**（0x36/0x50） | `net` 侧 `FUN_0006896c` 经 Ops vtbl `+0x18/+0x1c/+0x24/+0x28/+0x48` 下发；`FUN_00066c14` 是 `resetRules not implemented!` stub | 需实现 `+0x170` 之上的 TCAM 规则编排、规则表寄存器序列；寄存器窗口需从 0x89F9 逐个 REA 恢复 | **L**（寄存器级）/ **XL**（完整 ACL 卸载） | 官方用户态不支持，补后端不改变 CLI |
| **FDB 变体**（0x40/0x41/0x42） | Music FDB 菜单不挂载；**S1 的 0x89FE sub 11 会调用** | 只需填 `+0x110 fdb_get`（0x600/0x604/0x60c 窗口已在 `net` 语料中给出） | **S** | **可做且应做**（真实缺口） |
| **QoS/shaper/trunk/policer**（0x72–0x7e、0x4d–0x53） | 无内核通道；NETLINK-31 目标槽 NULL | 要从零建立队列/整形引擎 + 新 Ops 组 + 冻结模块扩展 | **XL** | 无通道，超出 S-1 |
| **l3hw**（S1 扩展页） | `net` 仅订阅 0x203 结果 | 需 L3 硬件卸载引擎（Prestera 专属） | **不可行** | 平台不适用 |

---

## 7. 交接

1. **立即可做（S 规模）**：为 `en7581` 填 `+0x110 fdb_get`。这是唯一「`net` 真的会调、
   而后端是 NULL」的槽；实现时按 `net` 0x6a430 的 variant-39 窗口（0x600/0x604/0x608/0x60c）
   读表，key 为 9 字节（`udata+8`），输出 0x18 字节（`udata+0x20`），锁用冻结核心的
   `mac->fdb_mutex`（`switch_port.c:2178–2181`）。
2. **中期（M 规模）**：`+0x58 set_isolation`（0x89FE sub 10 已可达）与 `+0x158/+0x160`
   mirror 槽；均属「后端补齐」，不改冻结模块。
3. **不要做**：`+0x1a0/+0x1a8`（需改冻结 `switch_nl.c`）、Music/QoS 家族（用户态不可达）。
4. **文档更正**：wp12e §4.4.1 的 NETLINK-31 归属错误应在其下次修订时按本文 §2.2 订正
   （本波不改既有文件）。
