# WP13d GSW VTU 实写勘察与 0x89FE 契约修订（Wave 13d REA）

- 角色：Wave 13d REA 勘察子代理（只读：无源码改动、无构建、无上板、无 git）
- 日期：2026-12-01（UTC）
- 板级证据来源：`$S/board9_wp12d/`（Boot #5、kernel #136、Wave 13c，STABLE）；本文未读取 `board10_gsw_matrix/`
- 服务器/工具：ax3lab；ARM ELF 一律服务器端 REA CLI（R-07），Ghidra 12.2 / REA 6.10.1
- 路径别名：`$S=/home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod/realdevice_merge/staging/wp12`，
  `$W=/home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod`，
  `$K=/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev`，
  `$R=/home/free/xg-040g-md/fwdfast_rea/work`（语料根）
- 规则：R-01（先 REA 后实现/判断）、R-03/S-1（冻结模块以官方二进制为准）、R-07、R-10（证据纪律）；PON R6（不谎报 offload）

---

## 0. 结论速览

| 问题 | 结论 |
|---|---|
| Q1 谁在写 VTU | **写入器是我们的后端 `en7581_gsw_vlan_update()`**，只可能由 frozen switch.ko 的 **port netdev `SIOCDEVPRIVATE 0x89FE` 子命令 4/5/6**（`switch_port_ioctl_private()` → `type->port_add_vlan/port_del_vlan/port_set_vlan_opts`）驱动；**官方 7.26beta7 用户态（net/bridge2/dot1x/discover/ptp）没有任何 sub 4/5/6 调用点**（REA xref 全量枚举，见 §2.4）。Boot #5 上是谁发起了这组私有 ioctl，静态证据无法归因——见 §2.5 的假设与下一波判定实验。 |
| Q2 net 的真实 VLAN 面 | 旧结论“net 的 0x89FE 只有子命令 1/10”是**基于反编译文本 grep 的漏读**。REA xref 全量枚举出 net 有 **31 个 `nv::ifreqDataIoctl` 调用点/20 个函数**，私有命令面为 `0x8946、0x89F0–0x89F6、0x89F8–0x89FC、0x89FE(sub 1/10/11)`；**net 的 VLAN add 走 NETLINK 31 type 0x202**（`FUN_0017d590`→`FUN_00060300`→`SwitchNetlink::send`），不是 SIOCDEVPRIVATE。**net 仍无 0x89FE sub 4/5/6。** |
| Q3 官方 alder 语义 | 官方 `ppe_ops_port_add_vlan`（alder 0x110a3c）**对 vid==1 直接返回、对非 PVID 的 add 直接返回**，只对 PVID 写 EG-VLAN 表；`ppe_ops_port_del_vlan`（0x110b88）清端口成员位并把条目 **valid 位清零（删除/无效化）**；`ppe_ops_port_set_vlan_opts` 是 TODO 桩。第二个官方后端 hk_eth.ko（add 0x1098a0 / del 0x1099f8 / opts 0x109380）语义完全相同。**Boot #5 的观测（VID 1 被编程、tagged 非 PVID 的 VID 100 被编程、离桥后 CPU-only 残留）与官方语义三点全部不一致 → DIVERGENT。** |
| Q4 switchdev 状态 | 旧结论“switch.ko 对 switchdev `PORT_VLAN` 返回 -EOPNOTSUPP”**正确且经部署二进制复核**（`switch_port_obj_add` 仅接受 obj id 2/3）；6.18 helper 的 `handled=false` 语义使 bridge 回退 `vlan_vid_add()` 软件路径。**但“因此后端没有 VLAN 能力”是错误推论**：后端的 VLAN ops 真实实现，只是只经私有 ioctl 可达。NETLINK 31 的 VLAN 对象在部署 `sw_nl_input` 中也返回 -EOPNOTSUPP。 |
| Q5 裁决 | 相对官方 alder/hk 语义：**DIVERGENT**。修正契约见 §6.1；修复规格见 §6.2。PON R6 只能声称“寄存器级可见 VTU 条目 + 后端具备 VLAN ops”，**不能**声称官方 `vlan-filtering` 控制链已接通硬件 offload，也不能声称数据面已卸载（无真实计数/负向对照）。 |

---

## 1. 证据、路径与哈希

### 1.1 部署二进制同一性（本次亲自复核）

Boot #5 的 FIT `/srv/tftp/xg-md/xg-md-fwdfast-p0-wp12d.itb`（125,823,951 B，sha256
`d7ccdb9fd59b0192d9d954456e8aadf1f027643e3b6dd32ec45065a6205f5fa0`）解出的 ramdisk
（cpio，109,024,312 B）中：

| 成员 | sha256 | 与构建树比对 |
|---|---|---|
| `ros/switch.ko` | `92681cf805fd20a0f7e494df6da6941b7a138dbd3c3e6fb728680cb48109bd9d` | 与 `$W/switch/switch.ko` **一致** |
| `ros/en7581_fp.ko` | `347a615c72944d34ec3172776483795b863996ab0f636a40e1ba13688316ed16` | 与 `$W/en7581_fp/en7581_fp.ko` **一致** |
| `ros/nova/bin/net` | `fc7ab1e5a2ac23ad363a9239bd15ca71440932f12adda264653d894be9029c95` | 与 `$R/rootfs/nova/bin/net` **一致** |
| `ros/nova/bin/bridge2` | `38870f2c054e1b476752a906e939d252795f7443a40af181091a6207a26d08a0` | 与 `$R/rootfs/nova/bin/bridge2` **一致** |

证据：`$S/gsw/rea_evidence/deployed_module_hashes.txt`（含提取/比对命令出处）。
**结论：本次对部署代码的源码与二进制分析对 Boot #5 全部成立。**

### 1.2 语料与 REA 方法

- 用户态语料：`$R/pseudocode_user/nova__bin__net`（8329 函数 = 7669 written + 660 external，
  **无内部未写函数**）、`nova__bin__bridge2`（1977 = 1667 + 310，同样无内部未写函数）、
  `nova__bin__dot1x/discover/ptp`。
- 厂商模块语料：`$R/pseudocode/lib__modules__5.6.3__drivers__net__{switch,alder_eth,hk_eth}/functions/`。
- 本次新增 REA 操作（服务器端 CLI，`--provider ghidra`）：
  - `rea xrefs <net> 0x1bd7c`：对 `nv::ifreqDataIoctl` 的 PLT thunk 做**全量调用点**枚举（31 处）；
    另 xref `0x1d5280`（第二个 thunk，仅 2 处内部跳转）。这弥补了“按伪代码文本 grep 常量”的固有漏读。
  - `rea xrefs <bridge2> 0x15e4c / 0x5c3e4 / 0x4a870 / 0x2856c / 0x4a780`：桥侧私有 ioctl 全量调用点。
  - `rea decompile ... --procedure`：对**部署** `switch.ko` 的 `switch_port_obj_add`、`sw_nl_input`、
    `switch_port_set_isolation`，以及**部署** `en7581_fp.ko` 的 `en7581_gsw_port_add_vlan`、
    `en7581_gsw_port_set_switched` 做二进制级复核（防“源码与部署不一致”）。
  - `rea search-bytes <net/bridge2> "fe 89 00 00"`：两二进制均无 0x89FE 的**数据字面量**
    （说明 cmd 只以指令立即数出现，且只出现在已知调用点）。
- 无法使用 Rizin 指令级扫描：ax3lab 未安装 rizin（`execute-rizin-command` 返回
  `capability_unavailable`），见 §7 的下一波替代方案。

### 1.3 板级证据（只读引用）

`$S/board9_wp12d/21_bridge/`：
`debugfs_baseline.txt`、`debugfs_pre_bridge.txt`、`debugfs_after_port_add.txt`、
`debugfs_after_vlan_filtering.txt`、`debugfs_after_bridge_vlan.txt`、`debugfs_after_leave.txt`、
`result.json`（`vtu_has_vid100=true`；`g8_vtu_no_hw_vlan_offload` 的 ok=false）。
关键状态（逐字见 `$S/gsw/rea_evidence/board9_vtu_states.txt`）：

| 阶段 | VTU | PCR2 | PPBV1(port2) | MFC BC |
|---|---|---|---|---|
| baseline / pre_bridge | 仅 VID 0（`VAWD1=0x60ff0003`） | 0x00400000 | 0x00010000 | 0x40 |
| after_port_add（lan2 入桥，vlan-filtering=no） | **VID 1** `VAWD1=0x50440003 VAWD2=0x00000000 members=0x44 fid=1 ivl_mac=1 vtag_en=1` | 0x00440001 | 0x00010000 | 0x44 |
| after_vlan_filtering（`vlan-filtering=yes`） | VID 1 同上 | **0x00440003** | **0x00010001** | 0x44 |
| after_bridge_vlan（`bridge vlan add vlan-ids=100 tagged=lan2`） | **VID 100** `VAWD1=0x50440003 VAWD2=0x00002020 members=0x44` | 0x00440003 | 0x00010001 | 0x44 |
| after_leave（port remove 后） | VID 1 `0x50400003/0x0`；VID 100 `0x50400003/0x00002000`，members 均 **0x40（CPU-only）** | 0x00400001 | 0x00010000 | 0x40 |

---

## 2. Q1：谁在写 VTU

### 2.1 观测值的语义解码：唯一匹配的写入器

把观测 VAWD 值对回后端代码：

- `en7581_gsw_vlan_update()`（`$W/en7581_fp/en7581_gsw.c:485-527`，add 分支）写入
  `v1 = IVL_MAC | VTAG_EN | PORT_MEM(members) | FID(EN7581_GSW_FID_BRIDGED=1) | VLAN_VALID`；
  members = `BIT(port)|BIT(CPU6)`（`add_cpu = id != CPU_PORT`，`en7581_gsw_port_add_vlan()`
  `$W/en7581_fp/en7581_gsw.c:1464-1525`），CPU 口 egress 与端口同属性（tagged/untagged）。
  - VID 1（PVID|UNTAGGED add）：`0x40000000|0x10000000|0x44<<16|0x2|0x1 = 0x50440003`，
    `VAWD2 = 0`（port2 与 CPU 均 untagged）——**与观测逐位一致**。
  - VID 100（tagged add，flags 无 PVID/UNTAGGED）：`VAWD1=0x50440003`，
    `VAWD2 = ETAG_CTRL_P(2,2)|ETAG_CTRL_P(6,2) = 0x20|0x2000 = 0x00002020`——**一致**。
- del 分支（`en7581_gsw_port_del_vlan()` `:1527-1562`）只清端口位与其 egress 字段，
  **保留 CPU 位**：离桥后 `0x50400003 / 0x00002000` 与 `0x50400003 / 0`——**一致**。
- `st->pvid` 仅在 `port_add_vlan()` 的 PVID 分支被赋值（`:1510-1522`）。after_port_add 时
  PPBV1 仍为 0x00010000（vlan_filtering=0，未写 PVID），`vlan-filtering=yes` 后
  `en7581_gsw_port_set_vlan_opts()`（`:1565-1601`）经 `gsw_port_pvid_program()`
  （`:600-610`）把 **PPBV1 写成 0x00010001**——这**独立证明** sub-4 的 PVID add 确实执行过
  （否则 cached pvid=0，PPBV1 会写 0）。
- 判别性：in-tree DSA `mt7530_hw_vlan_add()` 对 CPU 口用 `MT7530_VLAN_EGRESS_STACK(3)`，
  会产生 `VAWD2` bit12-13=11b（0x3000），而观测是 `0x2000`（TAG=2）；故**不是** DSA 驱动语义。
  `VAWD1` 低 2 位 0x3（FID=1+VALID）也与本后端硬编码 FID_BRIDGED 一致。

**唯一能产生该组寄存器值的代码就是本后端的 `gsw_vlan_update()` / `gsw_port_pvid_program()`。**

### 2.2 可达链（代码级）

部署 `switch.ko` 符号 `switch_port_obj_add`/`sw_nl_input` 等已用 REA 从**部署二进制**复核
（`$S/gsw/rea_evidence/deployed_*.c`）。VTU 写入相关的唯一可达链：

```
userspace ioctl(fd=eth2, cmd=0x89FE, ifr_data={u32 sub,u32 arg})
  -> switch_port_ioctl()                         [$W/switch/switch_port.c:1977-2027]
  -> switch_port_ioctl_private()                 [$W/switch/switch_port.c:1783-1928]
       sub=4: arg={start[11:0],end[23:12],flags[31:24]} -> type->port_add_vlan(mac, port, vid, flags)
                                                                 $W/switch/switch_port.c:1830-1840
       sub=5: 同上 range                        -> type->port_del_vlan(mac, port, vid)
                                                                 $W/switch/switch_port.c:1842-1850
       sub=6:                                    -> type->port_set_vlan_opts(port, arg&3)
                                                                 $W/switch/switch_port.c:1852-1863
  -> en7581_switch_type.port_add_vlan/del_vlan/port_set_vlan_opts
                                                                 $W/en7581_fp/en7581_switch_ops.c:85-101,233-260
  -> en7581_gsw_port_add_vlan/del_vlan/set_vlan_opts            $W/en7581_fp/en7581_gsw.c:1464-1601
  -> gsw_vlan_update()/gsw_vlan_cmd() -> VTCR(0x90)/VAWD1(0x94)/VAWD2(0x98)
                                                                 $W/en7581_fp/en7581_gsw.c:467-527
```

master 侧（`switch0`）的 0x89FE sub 4/5 也实现，但**显式传 NULL port**：
`$W/switch/switch_port.c:2138-2152`（`type->port_add_vlan(mac, NULL, ...)`）；部署
`en7581_gsw_port_add_vlan` 的 REA 反编译确认 `port == NULL` 时直接返回（
`$S/gsw/rea_evidence/deployed_en7581_port_add_vlan.c`），因此 master 路径**不会**写 VTU。
子命令 4/5/6 只在**端口 netdev**（eth2/eth3/eth4）上有效。

REA 复核结果（部署二进制，非仅源码）：
- `deployed_en7581_set_switched.c`：只调用 `gsw_port_matrix()`，**不写 VTU**。
- `deployed_switch_set_isolation.c`：只调用 `type+0x50`（set_switched）/`type+0x58` 与
  `switch_port_sync_stp()`，**不调用 port_add_vlan**。
- `deployed_switch_port_obj_add.c`：obj id 非 2/3 一律 `-EOPNOTSUPP`（0xffffffa1=-95）。
- `deployed_sw_nl_input.c`：只有 `op<2 && obj<2` 的 GET/SET 回显，其余 `-EOPNOTSUPP`。

### 2.3 被排除的其它内核路径

| 候选 | 判定 | 证据 |
|---|---|---|
| (c) en7581_fp 内部 notifier / set_switched 副作用 | **排除** | 后端无 netdevice notifier 注册；`en7581_gsw_port_set_switched()` 部署反编译只调 `gsw_port_matrix()`；`grep -rn notifier $W/en7581_fp/*.c` 仅 switchdev 全局，无 VLAN 回调 |
| (d-a) 内核 bridge2 switchdev `PORT_VLAN` | **排除** | `switch_port_obj_add()` 部署反编译：`(obj->id-2)>1` → -EOPNOTSUPP；6.18 `switchdev.c:710-800` 中 `handled=false` 使 `switchdev_port_obj_notify()` 最终仍返回 -EOPNOTSUPP，bridge 走 `vlan_vid_add()` 软件路径（`br_vlan.c:123-135`） |
| (d-b) 内核 bridge2 直接 MMIO/导出符号 | **排除** | `$K/net/bridge/` 无 ioremap/readl/writel、无自定义 `register_netdevice_notifier`、无对 switch 导出的调用（grep `switch_` 只命中 `switchdev`/`switch_group`） |
| NETLINK 31 VLAN 对象 | **排除** | 部署 `sw_nl_input` 对 op≥2 返回 -EOPNOTSUPP；vendor 处理器的 +0x1a0/+0x1a8 槽在所有可得官方后端（alder/hk）均为 NULL（`$W/alder_eth/alder_switch_ops.c` 未设置 reserved_1a0/1a8） |
| in-tree DSA mt7530 | **排除** | `CONFIG_NET_DSA_MT7530=y/MMIO=y`，但 DT 节点 compatible 只有 `rb,switch-mt7531ae`（`$W/kernel/dts/en7581-xg-040g-md-fp.dts:1620-1622`），mt7530-mmio 匹配 `airoha,en7581-switch` 等（`$K/drivers/net/dsa/mt7530-mmio.c:13-17`），**不绑定**；Boot #5 dmesg 无 mt7530/DSA probe 行 |
| PONWRT ffsw | **排除** | `$K` 全树无 `ffsw` 源/配置；`$K/.config` 无 `CONFIG_FFSW` |
| 0x89F6 等其它私有命令 | **排除** | 部署/vendor `switch_port_ioctl` 对 0x89F6..0x89F9、0x89FB..0x89FD 仅回读一个字段/回显（`$R/pseudocode/lib__modules__5.6.3__drivers__net__switch/functions/0x106800.c` 末段），不触 VLAN ops |

### 2.4 官方用户态调用者的全量枚举（REA xref，非文本 grep）

**(a) net（sha256 `fc7ab1e5…`，即部署件）**：`rea xrefs <net> 0x1bd7c` = **31 个调用点 / 20 个函数**，
逐个函数的命令常量为：
`0x8946`（MII/PHY，多处）、`0x89F0`（变体/设备信息）、`0x89F1`（switch_index）、`0x89F2/0x89F3`
（tx/rx 带宽）、`0x89F5`（镜像）、`0x89F6`（modem “setup vnd” 端口设置）、`0x89F8/0x89F9`
（寄存器批读/批写）、`0x89FA`（端口/CPU 位图）、`0x89FC`（dump2）、
`0x89FE sub 1`（`FUN_00067714`/`FUN_0006fd8c`，arg=0x83 STP）、`sub 10`
（`FUN_00066430`，成员位图）、`sub 11`（`FUN_0006a430`，FDB lookup）。
明细见 `$S/gsw/rea_evidence/net_ifreqDataIoctl_xrefs.txt`。
**没有任何 0x89FE sub 4/5/6。**

**(b) bridge2（sha256 `38870f2c…`）**：`nv::ifreqDataIoctl` thunk 0x15e4c 仅 3 处直接调用
（`FUN_00025f7c` 的 0x89FA 两处 + 包装器 `FUN_0004a870`）；`FUN_0004a870` 的 8 处调用与
`FUN_0002856c` 的 6 处调用覆盖全部私有 ioctl：
- `0x89FE sub 10`（隔离位图）`FUN_0002c1b4`；
- `0x89FE sub 2`（bridge id）`FUN_00029078`/`FUN_00051388`；
- `0x89FE sub 3`（VLAN 范围 flush）`FUN_00028758`；
- `0x89FE sub 8`（set_opts）`FUN_00028694`；
- `0x89F0`（variant）`FUN_00025f7c`；`0x89FA`（端口 id）；`0x89F4`（set isolation）`FUN_0002b628`。
明细见 `$S/gsw/rea_evidence/bridge2_ifreqDataIoctl_xrefs.txt`。
**没有任何 0x89FE sub 4/5/6。**

**(c) 其它导入 `nv::ifreqDataIoctl` 的官方进程**：dot1x 仅 `0x89FA`/`0x8946`；discover/ptp 文本语料
无 0x89FE；synce 未反编译但其角色与交换机 VLAN 无关（PTP 同步）。全 rootfs 扫描仅有
`net/bridge2/dot1x/discover/ptp/synce/libumsg.so` 六个导入者。

**(d) 兼容层 initramfs**：`/init` 的 `ros.pvidsync`/`/pvidsync` 特性**未启用**——bootargs 无
`ros.pvidsync`，Boot #5 串口也无 `compat: pvid sstore sync started`；WP2 记录明确说明该特性
驱动 Project A 的 `/proc/net/ffsw_pvid` 镜像，在 frozen switch.ko 下**无对应实现**并被移出
keep-list（`$W/realdevice_merge/NOTES_WP2_REALDEV.md:76-79,216,241`）。initrd 内无 netifd/swconfig/ubus。

### 2.5 结论与“谁触发”的未决性（假设，必须标注）

- **已证（PON R6 意义上的寄存器级事实）**：Boot #5 的 VTU 条目与 PPBV1/PCR 变化，与
  `en7581_gsw_port_add_vlan(PVID=1)` → `en7581_gsw_port_add_vlan(VID=100,tagged)` →
  `en7581_gsw_port_set_vlan_opts()` → `en7581_gsw_port_del_vlan()` 的执行结果逐位一致；
  部署后端二进制（sha256 `347a615c…`）中该代码只经端口 `0x89FE sub 4/5/6` 可达。
- **已证（REA xref 全量）**：所部署的官方 7.26beta7 用户态**不存在** sub 4/5/6 调用点；
  bridge2 的 VLAN 配置路径走 netlink（`FUN_000412cc` 构造 NetlinkMessage + `FUN_00040ff8`
  sendmsg，见 §3.3）而非私有 ioctl。
- **假设 H1（当前最可能，待证）**：该组 ioctl 来自**官方控制链之外的一次旁路 ioctl**
  （诊断/兼容层/人工）。依据：只有旁路调用者能解释“官方用户态零调用点”与“硬件确已编程”的矛盾。
- **假设 H2（低概率，待证）**：Ghidra 函数发现遗漏了某个含 sub 4/5/6 的用户态函数
  （xref 完整性受函数发现限制）。关闭方法见 §7。
- **假设 H3（已排除）**：compat initramfs 的 pvidsync/netifd 类组件——未启用/不存在（见 §2.4d）。

> 在触发者未判定之前，**不得**把 Boot #5 的 VTU 现象解释为“`vlan-filtering=yes` 已走官方硬件卸载链”。

---

## 3. Q2：net 的真实 VLAN ioctl 面（0x89FE 契约修订）

### 3.1 旧结论与本次修订

旧报告（`$S/wp12d_bridge_switch_rea.md` §5.4 第 3 条）称：在 7669 个已反编译 net 函数中 grep，
`0x89FE` 调用点只有子命令 1 和 10，并据此推断“net 无 VLAN add/del/opts”。
本次用 **REA xref（对 PLT thunk 的调用图）** 复核，结论修正为：

1. net 的私有 ioctl 面**远大于**旧 grep 所见：31 个 `ifreqDataIoctl` 调用点、20 个函数，
   覆盖 `0x8946 / 0x89F0 / 0x89F1 / 0x89F2 / 0x89F3 / 0x89F5 / 0x89F6 / 0x89F8 / 0x89F9 /
   0x89FA / 0x89FC / 0x89FE(sub 1/10/11)`。
2. **net 的 VLAN add 不走 SIOCDEVPRIVATE**，而是走 **NETLINK 31**：
   - `FUN_0017d590`（`$R/pseudocode_user/nova__bin__net/functions/0x17d590.c`）：
     `FUN_00060300(&msg, 0x202, 0x301, ifindex, 0xffffffff, 0)` → `FUN_0006035c()`。
   - `FUN_00060300`（`functions/0x60300.c`）把 `nlmsghdr.nlmsg_type` 置为 0x202；按
     `switch_nl.c` 的线格式 `(op<<8)|obj`，即 **op=ADD、obj=VLAN**。
   - `FUN_0006035c`（`functions/0x6035c.c`）调用 `nv::SwitchNetlink::send()`；注意
     libumsg 的 `SwitchNetlink::send`（`$R/pseudocode_user/lib__libumsg.so/functions/0x5d958.c`）
     **只返回 send 的序号、不等待内核错误回复**，所以 net 侧“不认为失败”。
3. 这些 0x202 消息在部署内核中被 `sw_nl_input()` 直接拒绝（op≥2 → -EOPNOTSUPP，部署二进制
   REA 反编译确认）；vendor 处理器把这些 op 交给 `type->+0x1a0`，而 alder/hk 后端该槽为 NULL。
   **因此 net 的 VLAN 卸载尝试在官方与本移植上都到不了后端。**

### 3.2 函数地址清单（net，语料路径 `$R/pseudocode_user/nova__bin__net/functions/`）

| 地址 | 作用 | 命令/子命令 |
|---|---|---|
| `FUN_00029d90` 0x29d90 | {sub,arg} 描述符包装器 | 调用者传 cmd |
| `FUN_00029dd4` 0x29dd4 | 零填充描述符包装器 | 调用者传 cmd |
| `FUN_00066430` 0x66430 | 桥成员位图 | 0x89FE sub 10 |
| `FUN_00067714` 0x67714 / `FUN_0006fd8c` 0x6fd8c | STP 状态 | 0x89FE sub 1, arg 0x83 |
| `FUN_0006a430` 0x6a430 | 交换机 FDB/状态轮询 | 0x89FE sub 11；0x89F8 |
| `FUN_0017d590` 0x17d590 | netlink VLAN add（switch 对象方法） | NETLINK 31 type 0x202 |
| `FUN_00060300` 0x60300 | nlmsghdr 构造（type=param2） | — |
| `FUN_0006035c` 0x6035c | SwitchNetlink::send + 返回值判据 | — |
| `FUN_000603d4` 0x603d4 | 单寄存器写 | 0x89F9 |
| `FUN_00060418` 0x60418 / `FUN_0006047c` 0x6047c | 寄存器批写 | 0x89F9 |
| `FUN_00060384` 0x60384 | 寄存器读 | 0x89F8 |
| `FUN_00063410` 0x63410 | 交换机对象建立/CPU 位图读 | 0x89FA/0x89F0 |
| `FUN_0006dd08` 0x6dd08 | dump2 | 0x89FC |

### 3.3 bridge2 的 VLAN 配置路径（NETLINK/rtnetlink，而非私有 ioctl）

- `FUN_000412cc`（`functions/0x412cc.c`）构造 `nv::NetlinkMessage`（attr type 0x8001，子 attr
  1=flags、2=vid range、4=list），经 `FUN_00040ff8` 用 `AF_NETLINK` `sendmsg` + `read` 发送；
  这是 bridge2 的 VLAN add/delete 提交路径，**不是** SIOCDEVPRIVATE 0x89FE sub 4/5。
- bridge2 的私有 ioctl 面（§2.4b）没有任何 VLAN add/del/opts 子命令。
- 其 netlink socket 的具体 protocol（route 还是 31）未在语料内静态确定（`nv::Netlink` 构造参数
  被反编译器丢失）；不影响本结论：它不是 `0x89FE sub 4/5/6`。

---

## 4. Q3：官方 alder/hk 后端的 VLAN 语义与偏差裁决

### 4.1 官方实现（REA）

**alder_eth.ko（`$W/alder_eth/alder_switch_ops.c`，语料
`$R/pseudocode/lib__modules__5.6.3__drivers__net__alder_eth/functions/`）**

- `ppe_ops_port_add_vlan`（源码注 0x110a3c，`:307-353`）：
  ```c
  if (vid == 1) return 0;                 /* VLAN 1 完全不编程 */
  if (flags & 4) pr_info("SW_VLAN_UNTAGGED, WHAT TO DO?");
  if (flags & 8) pr_info("SW_VLAN_FORCE, WHAT TO DO?");
  if (!(flags & 2)) return 0;             /* 只处理 PVID；tagged 非 PVID 不编程 */
  pr_info("SW_VLAN_PVID, WHAT TO DO?");
  idx = ppe_vlan_entry_find(vid, 1);
  ... ppe_write_regs(off, d, 0xc);        /* EG-VLAN 表：vid<<17|0x8000 */
  ... q[0] = (m<<1) | 0x380000e0001 ...;  /* 端口成员掩码（不含 CPU 特殊位） */
  ```
- `ppe_ops_port_del_vlan`（0x110b88，`:355-386`）：
  清端口成员位（`v & 0xfffffff9`），随后 `ppe_vlan_entry_find(vid,0)` 并把条目
  `d[0] &= ~1`（**valid=0，条目无效化/删除**）。
- `ppe_ops_port_set_vlan_opts`（`:474-480`）：TODO 桩，只打印，返回 0。

**hk_eth.ko（同一语义的第二个官方后端；符号 0x9550/0x96a8/0x9380）**
语料 `$R/pseudocode/lib__modules__5.6.3__drivers__net__hk_eth/functions/0x1098a0.c`（add）、
`0x1099f8.c`（del）、`0x109380.c`（opts）：`vid==1` 直接返回、非 PVID 返回、untagged/force 只打印
“WHAT TO DO?”；del 清位 + `valid` 清零；opts 只打印。与 alder 逐行同构。

**后端身份**：alder 的 `switch_type.id = 0x29`（`$W/switch/switch.h` 注释）；hk_eth 的
`switch_type`（`.data` @0x10dbf8，REA read-bytes）`id=0x16`；本板 EN7581 为 `id=51 variant=39`
（boot log `en7581_fp ready: switch0 id=51 variant=39`）。官方 7.26beta7 rootfs 中**没有**
EN7581 后端——alder/hk 是本工程可得的官方框架语义参照。

### 4.2 观测 vs 官方：逐点对照

| 事件 | 官方 alder/hk | Boot #5 观测（我们的后端） | 判定 |
|---|---|---|---|
| 端口加入桥（PVID=1） | `vid==1 → return 0`，**不写任何 VTU** | **写 VID 1**（members 0x44，FID=1，CPU egress untagged） | **不一致** |
| `bridge vlan add 100 tagged` | flags 无 PVID → **return 0，不编程** | **写 VID 100**（members 0x44，port2/CPU 均 tagged 0x2020） | **不一致** |
| `vlan-filtering=yes` | `port_set_vlan_opts` 为 TODO 桩，不改 PCR/PVID | **PCR2 0x1→0x3（security mode）、PPBV1 0→1（PVID 1）** | **不一致** |
| 端口离开桥 | 清端口成员位并**无效化条目**（valid=0） | **条目保留、CPU-only（members 0x40）** | **不一致** |

**裁决：DIVERGENT。** Boot #5 观测到的 VTU/PCR/PPBV1 行为不是官方 alder/hk 语义，而是本后端
`en7581_gsw_port_add_vlan/del_vlan/set_vlan_opts` 的扩展语义（即便触发者尚未归因）。

---

## 5. Q4：switchdev 状态复核

- **旧结论成立的部分**：部署 `switch.ko` 的 `switch_port_obj_add()` 对
  `SWITCHDEV_OBJ_ID_PORT_VLAN` 返回 **-EOPNOTSUPP**（REA 反编译部署二进制：
  `(obj->id - 2) > 1 → -0x5f`；obj id 2/3 = PORT_MDB/HOST_MDB 才处理）。vendor 5.6.3 的同一函数
  （`$R/pseudocode/lib__modules__5.6.3__drivers__net__switch/functions/0x1027a0.c`）逐行相同。
- 6.18 `switchdev_handle_port_obj_add()` 内部把 -EOPNOTSUPP 吞成 0，但 `handled` 保持 false；
  `switchdev_port_obj_notify()`（`$K/net/switchdev/switchdev.c:223-250`）据此最终返回
  -EOPNOTSUPP，于是 `__vlan_vid_add()`（`$K/net/bridge/br_vlan.c:123-135`）回退
  `vlan_vid_add()`。端口 features 掩码 `0x18000151013` 不含 `NETIF_F_HW_VLAN_CTAG_FILTER`
  （bit 9，`$W/switch/switch_port.c:2631-2636`），所以回退路径也不会调 `ndo_vlan_rx_add_vid`。
- **旧结论错误的推论**：不能由“switchdev PORT_VLAN = -EOPNOTSUPP”推出“后端没有 VLAN 实现”。
  实际上 `port_add_vlan/port_del_vlan/port_set_vlan_opts` 三个槽**已实现且经端口私有 ioctl 可达**
  （§2.2）。net 的 NETLINK 31 VLAN 对象同样被部署 `sw_nl_input` 拒绝。
- 因此“net 用什么机制做 VLAN”：**控制面 VLAN 表由 bridge2 经 netlink/软件 bridge2 完成；
  net 的交换机对象尝试走 NETLINK 31 0x202，但被内核拒绝；官方用户态不使用 sub 4/5/6。**

---

## 6. Q5：修正后的契约、裁决与 PON R6

### 6.1 修正后的 VLAN 契约（net/bridge2 → 内核）

| 层（证据） | 入口/函数 | 命令 | switch.ko 处理（部署件） | 到后端? | VTU? |
|---|---|---|---|---|---|
| net 交换机对象 | `FUN_0017d590`/`FUN_00060300` | **NETLINK 31 type 0x202**（ADD|VLAN） | `sw_nl_input`：op≥2 → **-EOPNOTSUPP** | 否 | 否 |
| net 私有 ioctl | `FUN_00029d90`/`FUN_00029dd4`/直接调用 | `0x89FE sub 1/10/11`；`0x89F0–F6`；`0x89F8–FC` | STP/隔离/FDB/寄存器 | 部分（非 VLAN） | 否 |
| bridge2 VLAN 提交 | `FUN_000412cc` → `FUN_00040ff8` | netlink（attr 0x8001/1/2/4） | 软件 bridge2/rtnetlink | 否（VLAN） | 否 |
| bridge2 私有 ioctl | `FUN_0004a870`/`FUN_0002856c` | `0x89FE sub 2/3/8/10`；`0x89F0/0x89F4/0x89FA` | bridge id/flush/set_opts/isolation | 否（VLAN） | 否 |
| 内核 bridge2 | `br_switchdev_port_vlan_add()` | switchdev `PORT_VLAN` | `switch_port_obj_add` → **-EOPNOTSUPP**；软件回退 | 否 | 否 |
| **端口私有 ioctl**（官方用户态无调用者） | `switch_port_ioctl_private()` | **`0x89FE sub 4/5/6`** | `type->port_add_vlan/del_vlan/port_set_vlan_opts` | **是** | **是** |
| master 私有 ioctl | `switch_ioctl()` sub 4/5 | `0x89FE sub 4/5` | 传 `port=NULL` → 后端提前返回 | 否 | 否 |

- 修订点 1：旧“net 的 0x89FE 只有子命令 1 和 10”**作废**；正确表述见上表第 2 行与 §3.1。
- 修订点 2：旧“VLAN 硬件卸载未接通”**在官方控制链意义上仍成立**；但它不能表述为
  “switch.ko/后端没有 VLAN ops”——三个 ops 已实现，经 `0x89FE sub 4/5/6` 可达。
- 修订点 3：Boot #5 的 VTU 实写**不是**官方 `vlan-filtering` 链路的证据；触发者未归因（§2.5）。

### 6.2 裁决与修复规格（对标官方二进制，R-01/S-1）

**裁决：DIVERGENT**（§4.2）。若按“与官方二进制一致”为最高准则，后端 VLAN ops 应改为：

1. `$W/en7581_fp/en7581_gsw.c : en7581_gsw_port_add_vlan()`
   - 增加 `if (vid == 1) return 0;`（官方 alder/hk 对 VID 1 不编程）；
   - 仅在 `flags & EN7581_GSW_VLAN_PVID` 时编程；`UNTAGGED/FORCE` 只打印“未实现”，
     非 PVID add 直接返回 0；
   - 若对齐官方，则不自动加入 CPU 成员（官方 add 的成员掩码只有 `pid`）。
2. `en7581_gsw_port_del_vlan()`
   - 清端口成员位后：当条目无其他成员时**无效化条目**（`VAWD1=0,VAWD2=0`），
     不得保留 CPU-only 残留；`vid==0` 仍保留。
3. `en7581_gsw_port_set_vlan_opts()`
   - 对齐官方 TODO 桩：只打印并不改 PCR/PVID/ACCEPT（即 `vlan-filtering` 完全由 bridge2 软件完成）。
4. 如果项目**有意**为 EN7581 提供硬件 VLAN（超出官方行为的显式扩展），则必须：
   - 用户书面授权；独立可回退补丁；在 staging notes 记录豁免理由/影响面/验证；
   - 按 PON R6 提供真实数据面计数与负向对照后，才可对外声称 offload。
5. 无论选择哪条路径，都必须先完成 §7 的触发者判定实验；否则无法回答“bridge 事件是否真的会
   驱动这些 ops”。

### 6.3 PON R6：能与不能声称的内容

- **能声称（寄存器级证据）**：Boot #5 时 GSW VTU 中存在 VID 1 与 VID 100 条目，VAWD1/VAWD2/
  members/PCR/PPBV1 的取值与上述后端函数执行结果逐位一致（`debugfs_*.txt` + 本文 §2.1）。
- **不能声称**：
  1. 不能声称 `vlan-filtering=yes` 已通过官方 net/bridge2 控制链接通硬件 offload；
  2. 不能声称数据面 VLAN 转发由交换芯片完成（无真实计数器/负向对照；ATU 中 VID 1 条目仅为
     正常学习结果，不能作为转发卸载计数）；
  3. 不能声称我们的 VID-1/tagged/CPU-only 语义与官方一致（§4.2 判定 DIVERGENT）；
  4. 不能把 master 路径（`switch0` sub 4/5，传 NULL）计入“已接通”——它对 EN7581 后端是空操作。
- 对外状态应写作：**“bridge2 软件过滤生效；后端 VTU 编程能力存在但官方控制链未接通；
  Boot #5 观测到的 VTU 写入触发者未判定（假设 H1/H2）。”**

---

## 7. 假设与下一波判定实验（假设，明确标注）

- **H1（旁路 ioctl，最可能）**：官方控制链外的一次性/兼容层 ioctl。判定：在 RAM-only 调试
  boot 中用 kprobe（tracefs，不参与验收、不改源码）挂接：
  - `p:rosvlan_add en7581_gsw_port_add_vlan vid=%x2 flags=%x3`（module 符号；
    `/proc/kallsyms` 可查）；
  - `p:rosvlan_opts en7581_gsw_port_set_vlan_opts flags=%x1`；
  - 同时开 `stacktrace` 与 `common_pid`/`common_comm`，重跑 p21 的同一 CLI 序列
    （`bridge add/port add/set vlan-filtering/bridge vlan add/port remove`）；
  - trace 的 `common_comm`/`common_pid` 直接给出触发进程；栈上应出现
    `do_vfs_ioctl → switch_port_ioctl_private`（若来自用户态）。
- **H2（Ghidra 函数发现盲区）**：若 kprobe 显示调用来自 net/bridge2 的 tid，且静态语料无调用点，
  则用服务器端 REA 的 Ghidra 脚本/（安装 Rizin 后）`/ad` 对全 `.text` 扫描 `movw #0x89fe`
  立即数与 sub 4/5 描述符构造序列；本次因 ax3lab 无 rizin，未能完成该扫描（`execute-rizin-command`
  报 `capability_unavailable`）。
- **H3（compat initramfs）**：已排除（pvidsync 未启用、无 netifd/swconfig；§2.4d）。
- 在上述实验前，任何“官方 VLAN offload 已接通/已对齐”的表述都不满足 R-01/R-10/PON R6。

---

## 8. 证据索引

- 本文证据目录：`$S/gsw/rea_evidence/`
  - `board9_vtu_states.txt`（六个 debugfs 快照逐字 + result.json 字段）
  - `net_ifreqDataIoctl_xrefs.txt`（31 调用点/命令映射）
  - `bridge2_ifreqDataIoctl_xrefs.txt`（3/8/6 组 xref）
  - `net_vlan_netlink_path.txt`（0x17d590/0x60300/0x6035c/0x60384/0x603d4 反编译）
  - `deployed_switch_port_obj_add.c`、`deployed_sw_nl_input.c`、
    `deployed_en7581_port_add_vlan.c`、`deployed_en7581_set_switched.c`、
    `deployed_switch_set_isolation.c`（部署二进制 REA 反编译）
  - `contract_source_excerpts.txt`（switch.ko/en7581_fp/6.18 switchdev 源码行级摘录）
  - `alder_vlan_ops_excerpt.txt`、`hk_eth_vlan_ops_excerpt.txt`（官方后端语义）
  - `corpus_inventory.txt`、`deployed_module_hashes.txt`
- 板级原始证据（只读引用，未改动）：`$S/board9_wp12d/21_bridge/debugfs_*.txt`、`result.json`、
  `wp12_board9_wp12d_report.md`（Boot #5 报告）。
- 既有 REA（被本文修订）：`$S/wp12d_bridge_switch_rea.md` §3.1/§5.4/§8.1/§10。

## 9. 自检

- 全部结论均有：部署二进制 sha256（initrd 提取 vs 构建树一致）、REA 操作与地址、
  语料路径、源码行号或 board9 证据文件；未使用 Windows 反汇编器（R-07）。
- 无源码改动、无构建、无上板、无 git 操作；未读取 `board10_gsw_matrix/`。
- 证据/文档哈希见 `$S/gsw/SHA256SUMS.wp12e_vtu`，生成后 `sha256sum -c` 全 OK。
