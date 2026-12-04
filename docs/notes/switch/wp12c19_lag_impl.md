# WP12c19 — C19 链路聚合（LAG / port trunking）实现报告

- 日期：2026-12-03（CST）
- 角色：S1（C19 LAG 实现波）
- 范围：在私有工作树 `$W=$R/en7581_fp_work_lag` 内实现 MT7531 trunking 三槽后端 + stock 6.18 bonding 事件接线；构建、QEMU 验证、全量回归；**未上板（板 OFF/禁碰）**；**零 git**；冻结模块与官方二进制零改动
- 结论先行：**实现完成、构建通过、QEMU C19 37/37 PASS、全量回归 0 FAIL**；交付口径 = **一条 2 口硬件 LAG**（不是三条）

路径约定：

| 符号 | 路径 |
|---|---|
| `$R` | `/home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod` |
| `$W` | `$R/en7581_fp_work_lag`（本波私有工作树，源自 `$R/en7581_fp_work_q1` 并集树） |
| `$S` | `$R/realdevice_merge/staging/wp12` |
| `$K` | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev` |
| `$V` | `$R/../rootfs/lib/modules/5.6.3/drivers/net/switch.ko`（官方 7.26beta7 厂商标） |

---

## §0 结论速览

| 项 | 结果 |
|---|---|
| 冻结核心对三槽的期望 | `bond_add(port, idx, active)` / `bond_set_state(port, idx, state, active[])` 为 **void**；`bond_flush(mac, bond, vid)` 返回 **int 但调用方忽略**；三者全部在 **RTNL 持有**下被调用（见 §2） |
| `bond_count` 是否必须改 | **是**。冻结核心在 `switch_type.c:433` 只在 `bond_count != 0` 时分配 `mac->bonds`，且 `switch_dev.c:758/802/872` 用 `count <= 1` 早退；槽索引从 **1** 开始 |
| `bond_count` 的其它影响 | **仅两处**：① `mac->bonds` 分配 0x28×N 字节（`switch_type.c:433`）与释放（`:628`、`switch_core.c:980`）；② `self_test` 的 bond dump 循环（`switch_port.c:674-690`，会多打印空槽，无副作用）。**`switch_nl.c` 对 `bond_count` 零引用**（全文件 0 处 `bond`），因此 **NETLINK-31 op-6 无任何行为变化**——这一点与 wp12ai §1.2 的厂商描述不同，本波以冻结源码为准 |
| 选定的端口对 | **lan3 + lan4 = GSW 3/4**（默认，可配置）。理由见 §3.3：唯一既是前面板又是文档复位组的端口对 |
| 新 ko | **`ed6d7b80a4524a0c9d0f1801161a19215d90187f00c818727881bdad83bcaf63`，1,348,800 B** |
| QEMU C19 | **37 PASS / 0 FAIL** |
| 全量回归 | C3 12/12、C1 47/47、C2 11/11、C4 11/11、C5 9/9、P4 23/23、Q1 34/34、C19 37/37；**0 FAIL、0 Oops/panic/BUG/soft-lockup** |
| 生产模式 | `en7581_fp.ko` 真身 + `wp12v_selftest` PASS，0 崩溃 |
| `$K/Module.symvers` | `8d6da9db5ce4ff59b5532d0db282842a2d023a1846e6c8a7a08d148c90476b7f`（构建前后一致） |
| 零导出 | 源码 `EXPORT_SYMBOL*` **0 条**（唯一命中是一行注释）；ko `__ksymtab` **0 个** |
| 冻结模块改动 | **0 行** |

---

## §1 交付边界（"做什么 / 不做什么"）

### 1.1 做什么

- **一条 2 口硬件 LAG**：把 `{lan2, lan3, lan4}` 中任意两个前面板 GSW 口编程为一个 MT7531 trunking 组（组 0），组内做硬件哈希分流，源 MAC 学习统一到 `GRP_PORT0`。
- **stock 6.18 bonding 事件接线**：`/interface/bonding`（板级 PASS 的官方配置面）产生的标准 `NETDEV_CHANGEUPPER` / `NETDEV_CHANGELOWERSTATE` 经一个 `netdevice_notifier` 翻译成冻结核心已导出的 `switch_bond_add/del/set_state()`，**不给内核树打补丁、不给 bonding.ko 打补丁**。
- **完整拆解**：bond 成员全部离开后，组寄存器回到文档复位值（EN=0），两个成员口按冻结隔离快照重新编程为独立口，并冲刷其 ATU 表项。
- **非法组拒绝**：任何含 CPU 口（6）的组、任何非前面板口（0/1/5）、任何重复口，一律拒绝且**不写任何寄存器**。

### 1.2 不做什么（必须写明的口径）

1. **不是三条 LAG**。MT7531 只有 3 个静态 2 口组，但本板只有端口 2/3/4 是前面板（lan1 走 gdm4/EN8811H 完全绕过交换机），端口 6 是 CPU 口。因此**任何时刻最多一条可用的 2 口 LAG**；第二条 LAG 无组可分配。
2. **不支持"单成员 LAG"**。硬件组没有 per-member enable，也没有 per-member 转发状态位；一个组要么带两个成员使能，要么关闭。后端因此要求**两个配置成员都在 bond 内**才使能组；只有一个成员时组保持关闭并打印说明。
3. **不实现 LACP**。LACP 是 bonding 用户态/内核协议层的事；本后端只做**静态链路聚合的硬件分流**。`/interface/bonding mode=802.3ad` 在软件层仍由 bonding 处理，硬件侧看到的仍是"两个口一个组"。
4. **不写 PTC.INFO_SEL 之外的哈希调优**。`INFO_SEL` 固定在文档复位位图 `0x7f`；`SPTC0` 的 trunking 表（TBL0/TBL1）停留在复位（关闭）。
5. **不实现 `bond_flush` 的 per-VLAN 语义**。硅片没有 per-group 的 ATU 游标，因此冲刷的是成员口的**全 VLAN** 表项（与厂商 Marvell 后端同款做法）。
6. **`bond_set_state` 不写寄存器**。`LINK_DWN` 是只读状态位，没有 per-member 转发位可写；状态变化只记录 debug 日志（见 §4.5）。
7. **未上板**。所有寄存器语义以 MT7531 RM 与 QEMU 门为准；真机需要复核 `LINK_DWN` 的实测值与 `SA_LRN_PORT` 对 FDB 的影响（§8）。

---

## §2 冻结契约分析（三槽到底期望什么）

### 2.1 签名与调用点（`$R/switch/`，本波逐行复核）

```c
/* switch.h:346-351 */
int  (*bond_flush)(struct switch_mac *mac, u32 bond, u16 vid);      /* +0x0f0 */
void (*bond_add)(struct switch_port *port, u16 bond_idx, int active);/* +0x0f8 */
void (*bond_set_state)(struct switch_port *port, u16 bond_idx,
                       u32 state, struct switch_port **active);      /* +0x100 */
```

| 槽 | 冻结调用点 | 上下文 |
|---|---|---|
| `+0x0f8 bond_add` | `switch_core.c:322`（`switch_port_bond_start()`，`active = 1`）<br>`switch_dev.c:895`（`switch_bond_work_del()`，`active = 0`） | 均在 RTNL 内（`switch_port_bond_start()` 由 `switch_bond_work_add()` 在 `switch_rtnl_lock_wait()` 之后调用；del 路径同理） |
| `+0x100 bond_set_state` | `switch_core.c:338`（`switch_port_bond_start()`，`state = 0`）<br>`switch_dev.c:784`（`switch_bond_set_active()`，`state = active & 0xff`） | 同上 |
| `+0x0f0 bond_flush` | `switch_port.c:2314`（`switch_port_flush()`，对 `port->bond != 0` 的每个 VID 调用）<br>`switch_dev.c:897`（`switch_bond_work_del()`，`vid = 0`） | `switch_port_flush()` 由 0x89FE sub 3 触发，**在 RTNL 内**（`switch_ioctl` 由 `dev_ifsioc` 在 `rtnl_net_lock` 下调用）；del 路径在 RTNL 内 |

### 2.2 返回值

- `bond_add` / `bond_set_state` 为 **void**：后端不可能向核心报错，所有失败只能打印并放弃。
- `bond_flush` 为 **int，但两个调用点都不检查返回值**（`switch_port_flush()` 直接丢弃；`switch_bond_work_del()` 也丢弃）。因此返回 0 即可。

### 2.3 锁

三个槽**全部**在 RTNL 持有下被调用（`switch_bond_*` 的 work item 自己用 `switch_rtnl_lock_wait()` 拿 RTNL，见 `switch_dev.c:670-687`；ioctl 路径由 `dev_ifoc` 保证）。这不意味着后端可以省锁：本后端仍加了自己的 `lag_lock`（mutex），因为 notifier 路径与 workqueue 路径可能交错，且 `lag_static_setup()` 来自 probe 上下文。

### 2.4 `bond_count` 的真实作用面（全树复核）

| 位置 | 行为 |
|---|---|
| `switch_type.c:433` | `bond_count != 0` → `mac->bonds = kzalloc(bond_count * 0x28)` |
| `switch_type.c:628`、`switch_core.c:980` | 释放 |
| `switch_dev.c:758/802/872` | `count = type->bond_count; if (count <= 1 \|\| !mac->bonds) return;` → **`bond_count` 必须 ≥ 2 才有一个可用槽**（索引 1） |
| `switch_port.c:674-690` | `self_test` 的 bond dump 循环 `for (g = 0; g < bond_count; g++)`，多打印空槽，无副作用 |
| `switch_nl.c` | **零引用**（`grep -c bond switch/switch_nl.c` = 0）。冻结核心的 `sw_handle_msg()` 没有厂商的 op-6 bond 事件回复分支 |

**结论**：`bond_count = 2` 恰好提供 1 个可用槽，且**不引入任何 NETLINK-31 行为变化**。这修正了 wp12ai §1.2 转述的厂商行为（厂商 `switch_netlink_rx` 在 `bond_count != 0` 时构造 `nlmsg_type=0x600` 的 bond 事件；冻结核心没有实现这条分支，因此 op-6 仍走 `SW_OP_EVENT` 的 echo/`-EOPNOTSUPP`）。

### 2.5 与厂商后端的对照

| 后端 | `bond_add` | `bond_set_state` | `bond_flush` |
|---|---|---|---|
| `ath8327` | `ath8327_port_set_bond` → 空函数（`0x100540.c` 只有 `return`） | `ath8327_port_set_bond_state`（`0x1018b0.c`）写 0x700/0x1c1 组寄存器 | `ath8327_bond_flush`（`0x100b20.c`）按成员位图逐口 flush |
| `marvell_amethyst` | `mv88e6xxx_port_set_bond`（`0x101d58.c`）写 0x1c/7 的 8 个 ATU 组 | `mv88e6xxx_port_set_bond_state`（`0x101c3c.c`） | `mv88e6xxx_bond_flush`（`0x101ea8.c`） |
| `alder_eth` | **`bond_count = 0`，三槽全 NULL**（`alder_switch_ops.c:858`） | 同左 | 同左 |
| **本后端** | 写 PTGC0（见 §3） | 不写寄存器（无对应位） | 按两个成员口全 VLAN 冲刷 |

厂商 `switch.ko` 自身不含 MT7531 后端（`readelf` 只有 `switch_bond_*` 与 `switch_bond_event_work` 三个函数，97 个 FUNC 中无 mt7531 trunk 实现），因此 MT7531 的寄存器编程**没有厂商实现可抄**；本波以 MT7531 RM 2.6.3（p.60-65）为唯一依据。

---

## §3 寄存器编程

### 3.1 寄存器（全部落在 ARL 孔径 0x0000-0x0130）

| 寄存器 | 偏移 | 本后端的写法 |
|---|---|---|
| `PTC` | `0x100` | 保留 `INFO_SEL = 0x7f`（bit0 源端口、bit1 MAC SA、bit2 MAC DA、bit3 SIP、bit4 DIP、bit5 SPORT、bit6 DPORT）；若读回不符则重写。`BUSY`(bit1) 只读 |
| `PTHS` | `0x104` | 写 `0xffff`（复位种子） |
| `PTGC0` | `0x108` | 组 0：`GRP_PORT1(b) \| GRP_PORT0(a) \| SA_LRN_PORT(01) \| EN(1)` |
| `PTGC1` | `0x10c` | **始终写复位值 `0x00004312`（EN=0）** |
| `PTGC2` | `0x110` | **始终写复位值 `0x00006512`（EN=0）**——该组含 CPU 口 6，永不使能 |
| `PTGSC0-2` | `0x114/0x118/0x11c` | 复位值 `0x0000FFF8`（SA 计数关闭） |
| `SPTC0` | `0x120` | 复位值 `0x84F0012C`（两张 trunking 表均关闭） |

### 3.2 范围断言（三层）

1. **编译期**：`en7581_gsw_regs.h` 新增 `static_assert` 覆盖 `PTC==0x100`、`PTGC_P(2)==0x110`、`SPTC0==0x120`、`PTGC_P(2) < 0x130`、`SPTC0 < 0x130`。
2. **运行期（本后端）**：`lag_reg_ok(off)` 要求 `0x100 <= off <= 0x120` 且 4 字节对齐；所有读写都经它。
3. **运行期（冻结层）**：`en7581_gsw_reg_read/write()` 内部调 `gsw_valid_off()`，拒绝 0x6000-0x6fff（Port 6 SGMII + 未解码洞）、0x3080-0x309f（S17 ACL 窗口）、非对齐、超窗。

### 3.3 组对约束：为什么只有 (3,4) 是默认

MT7531 的 3 个组是**静态 2 口组**，`GRP_PORT0/1` 可写但**每组只能 2 个成员**，且没有 per-member enable。本板端口事实（`en7581-xg-040g-md-fp.dts:1633-1667`）：

| GSW 口 | 用途 |
|---|---|
| 0, 1, 5 | 不存在（无前面板、无 PHY） |
| **2, 3, 4** | **lan2 / lan3 / lan4（唯一可用的前面板口）** |
| 6 | **CPU 口（GDM1 导管）** |

因此：

- 复位组 (0,1)、(5,6) **不可用**（前者端口不存在，后者含 CPU 口）；
- 复位组 (3,4) 可用，且 **lan3+lan4 正好就是 (3,4)**，无需改写 `GRP_PORT`；
- 另外两个可用对 (2,3)、(2,4) **必须显式改写** `GRP_PORT0/1`（RM p.61-63 允许）。

**默认选 (3,4)** 的理由：它是唯一"既是前面板口、又是文档复位组"的端口对，使能时连 `GRP_PORT` 都无需偏离复位值；`EN` 是唯一必须显式写的位。用 `en7581_fp.lag_port_a/b` 可改成 (2,3) 或 (2,4)，此时后端会**显式写** `GRP_PORT0/1`，不依赖复位值。

### 3.4 CPU 口保护（三层）

1. `lag_pair_valid()` 显式拒绝 `lag_port_a/b == 6`；
2. `lag_pair_check()` 把 CPU 测试放在**最前**，返回专用 `-EPERM`（不是泛化的 `-ERANGE`）；
3. 组 1/2 从不使能，且 QEMU 门 C19.6 在每次使能后**解码所有已使能组**，一旦发现成员含 6 立即 FAIL。

---

## §4 实现结构

### 4.1 代码位置

| 文件 | 内容 |
|---|---|
| `en7581_gsw_regs.h` | 新增 trunking 寄存器块（`EN7581_GSW_TRUNK_GROUPS`、`MT7531_PTC/PTHS/PTGC_P/PTGSC_P/SPTC0` 及全部位域），并扩展编译期断言 |
| `en7581_gsw.h` | 新增 `EN7581_BOND_COUNT=2` 与五个函数原型 |
| `en7581_gsw.c` | 新增完整 C19 块（约 500 行）：参数、`lag_pair_check()`、`lag_reg_ok()`、组编程、成员门控、三槽入口、notifier、`lag_start/stop` |
| `en7581_switch_ops.c` | 填 `+0xf0/+0xf8/+0x100` 三个槽；`bond_count = EN7581_BOND_COUNT`；`->stop` 调 `en7581_gsw_lag_stop()` |
| `en7581_main.c` | probe 在 `switch_start()` 之后调 `en7581_gsw_lag_start()`；`->remove` 调 `en7581_gsw_lag_stop()`（幂等） |

### 4.2 成员门控（关键正确性）

后端维护 `lag_member[7]` 位图（冻结核心不把成员表暴露给 type）。规则：

- 收到 `active=1`：置位该口；**仅当两个配置成员都在**时才 `lag_program_pair()`；
- 收到 `active=0`：清位、冲刷该口 ATU；**若组已使能且成员不再齐全**，立即 `lag_group_restore()` 关闭组、把留下的成员口 `lag_port_reprogram()` 回独立态。

这直接对应硬件事实：2 口组无法单成员运行，单成员使能会把缺失口黑洞化。

### 4.3 拆解路径（`lag_stop` / 成员离开）

```
lag_group_restore(mac, 0)          -> PTGSC0 = 0xFFF8, PTGC0 = 0x1012 (EN=0)
lag_flush_member(pa/pb)            -> en7581_gsw_port_flush(port, 0)  (全 VLAN)
lag_port_reprogram(pa/pb)          -> PCR matrix (iso 快照) + PPBV1/PVC/PSC + SSP(STP)
```

`lag_port_reprogram()` 复用后端既有原语，全部幂等；`->stop` 在无 RTNL 上下文调用（`switch_stop()` 保证），符合 `unregister_netdevice_notifier()` 的要求。

### 4.4 notifier 设计

```
NETDEV_CHANGEUPPER (linking=1, upper 是 bond master)  -> switch_bond_add(bond, dev)
NETDEV_CHANGEUPPER (linking=0, upper 是 bond master)  -> switch_bond_del(bond, dev)
NETDEV_CHANGELOWERSTATE (tx_enabled)                  -> switch_bond_set_state(bond, dev, tx_enabled)
```

- 端口侧用**遍历 `mac->ports[]` 比对 `port->dev`** 识别，而不是 `priv_flags`——本后端从不给端口 netdev 打 `SWITCH_IFF_PORT` 标记（该标记只在冻结核心的 switchdev 路径使用）。
- `tx_enabled` 是 6.18 唯一可靠的"活动口"来源（`include/net/bonding.h:435` 的 `bond_is_active_slave()` = `!slave->backup`，与 `netdev_lag_lower_state_info.tx_enabled` 一致）。
- notifier **在 `lag_start()` 注册、`lag_stop()` 注销**；`lag_enable=0` 时完全不注册。

### 4.5 `bond_set_state` 为什么不写寄存器

MT7531 的组寄存器里**没有 per-member 转发/活动位**：`GRP_PORT0/1` 是成员号，`SA_LRN_PORT` 是学习口，`ACL_TNK` 是 ACL 行为，`LINK_DWN` 是只读状态。真正的成员 up/down 由 PHY/PMCR 链路状态决定，硅片自己汇总到 `LINK_DWN`。因此状态变化只打印 `pr_debug`，不触碰寄存器。这是**刻意的行为**，不是遗漏。

---

## §5 构建

```sh
bash $S/switch/tools/build_backend_module.sh -d $W -n en7581_fp
```

| 项 | 值 |
|---|---|
| ko | `$W/en7581_fp.ko` |
| **sha256** | **`ed6d7b80a4524a0c9d0f1801161a19215d90187f00c818727881bdad83bcaf63`** |
| 大小 | **1,348,800 B** |
| vermagic | `6.18.60 SMP mod_unload aarch64` |
| depends | `switch,packet_hook,phy_helper` |
| module_param | 8 个：原有 5 个 + `lag_port_a`/`lag_port_b`/`lag_enable` |
| `EXPORT_SYMBOL*`（源码） | **0**（唯一 grep 命中是注释） |
| `__ksymtab`（ko） | **0** |
| `$K/Module.symvers` | 构建前后均为 `8d6da9db…b7f`（脚本自证） |

源文件 sha256：

| 文件 | sha256 |
|---|---|
| `en7581_gsw.c` | `73971b8c8bcba8430b9f3a882e171ea028120a6dcaa8ba24cd22435c6a86f9b3` |
| `en7581_gsw.h` | `17d4d7da13772df2f795bcc039c83df11108fe0482275527c7b84b44ded24013` |
| `en7581_gsw_regs.h` | `04c10427f1a9a809399cef8ff26cd88d33fd4e21ef8378bd530d6239968aea40` |
| `en7581_switch_ops.c` | `93a753bec2487841d0637c0bdd2dba5958107751e22d5f809161b74705254d4c` |
| `en7581_main.c` | `8d2a8d6e2ac1f43d68944c50a15f84cde77903a888fe60a4e939e6b1f2915c0d` |

---

## §6 QEMU 验证（S-5）

- 引导件：kernel #140（`14d27265…`）+ `virt-qemu-2g2c.dtb`（`7c1859f6…`）+ 自制 initrd（在 wp12q1 gate initrd 上**只替换两个成员** `ros/wp12merge_gate.ko` 与 `ros/en7581_fp.ko`，其余 1569 个成员逐字节不变）。
- 启动器：`/home/free/xg-ros/qemu-xg/wp12c19_run.sh`（新文件，端口 10104/15314 与既有波次不冲突）。
- 证据：`$S/switch/wp12c19_qemu/`。

### 6.1 C19 门（37 项，全 PASS）

| 组 | 项数 | 证明内容 |
|---|---|---|
| C19.0 契约 | 6 | `switch_type` 存在；`bond_count=2`；三槽全部非 NULL；`mac->bonds` 已由 `switch_type.c:433` 分配 |
| C19.1 静态编程 | 12 | `lag_start()` 返回 0；PTC.INFO_SEL=0x7f、PTHS.SEED=0xffff、SPTC0=0x84F0012C；PTGC0/1/2 均为文档复位值且 EN=0 |
| C19.2 建链 | 5 | lan3/lan4 netdev 存在；**单成员不使能组**；两成员齐后 PTGC0=0x00004311（EN=1、(3,4)、SA_LRN=01） |
| C19.3 核心记账 | 2 | `port->bond` 非 0 且两成员同槽（=1） |
| C19.4 拆链 | 4 | 第一个成员离开即关组；全部离开后 PTGC0 回 `0x00001012`、EN=0、`port->bond=0` |
| C19.5 非法组 | 8 | (3,6)/(5,6) → `-EPERM`（CPU 口）；(2,2) → `-EDOM`；(0,3)/(0,1) → `-ERANGE`；被拒时 PTGC0 不变；合法 (2,4) → 0 且正确编程 |
| C19.6 CPU 保护 | 1 | 每次使能后解码所有已使能组，成员中无端口 6 |

> 驱动方式：QEMU 门没有 ifenslave/netlink helper，因此用冻结核心**已导出**的 `switch_bond_add/del()` 驱动真实路径（`switch_bond_add()` → 冻结 workqueue → `switch_port_bond_start()` → `type->bond_add()`），与 notifier 的落点完全一致。notifier 本身在 `lag_start()` 中真实注册（这就证明了 `register_netdevice_notifier()` 在无 RTNL 上下文可用）。

### 6.2 全量回归（同一次引导）

| 门 | 结果 |
|---|---|
| C3 MIB | 12/12 |
| C1 端口镜像 | 47/47 |
| C2 端口限速 | 11/11 |
| C4 组播 MDB | 11/11 |
| C5 ATU dump | 9/9 |
| P4 写守卫 | 23/23 |
| Q1 扩展守卫 | 34/34 |
| **C19** | **37/37** |
| **合计 FAIL** | **0** |
| Oops / panic / BUG / soft-lockup | **0** |

> 唯一的 `WARNING:` 是 `packet_hook_init+0x174` → `dev_add_pack+0x104`，在**未加载本模块前**的 packet_hook 初始化阶段出现，wp12q1 日志中同样存在（3 次），与本波无关。

### 6.3 生产模式

`MODE=prod`：`en7581_fp.ko` 真身加载 + `wp12v_selftest.ko`。
结果：`switch_type id 51 registered`、`fdb_set/fdb_get` 槽正确、0x89FA/0x89F0/0x89F1 全部 ret=0、sub11 vendor-parity PASS；**0 崩溃**。
（`init_add_overhead ret=-19` 是 QEMU 无 DTB 节点的预期值，与 wp12q1 一致。）

---

## §7 回退

| 层级 | 方法 |
|---|---|
| 运行期 | `en7581_fp.lag_enable=0` → 不注册 notifier、不填三槽、`bond_count` 仍为 2 但**无任何组被使能**（`lag_start()` 直接返回 0 且不编程）。**注意**：`bond_count` 仍为 2，因此 `mac->bonds` 仍会分配（0x50 字节），无行为影响 |
| 完全回退（推荐） | 不应用 `patches/wp12c19_lag.patch`；从 `$R/en7581_fp_work_q1` 重建即回到 C19 之前的状态（Q1 并集树，ko `0c9553e5…`） |
| 冻结模块 | **无需回退**（0 行改动） |
| 内核树 | **无需回退**（未打补丁） |

---

## §8 未闭环项（上板必须复核）

| 编号 | 内容 | 验证方法 |
|---|---|---|
| U-C19-1 | `LINK_DWN`(bit1) 在真硅上的实际行为（组内全 down 置 1） | 建 bond 后拔一个成员，0x89F8 读 `PTGC0` 的 bit1 |
| U-C19-2 | `SA_LRN_PORT=01` 对 FDB 的影响（两成员学习到 GRP_PORT0） | 两成员各发流量，比对 `fdb_get`/ATU dump 的 port mask |
| U-C19-3 | `INFO_SEL=0x7f` 的哈希分布是否符合预期 | 双成员打流，看两口的 TX 字节计数比 |
| U-C19-4 | RouterOS `/interface/bonding` 是否真的走内核 bonding（而不是自研实现） | 板上 `lsmod` 应见 `bonding`；建 bond 后 `/proc/net/bonding/*` 应出现 |
| U-C19-5 | 单成员 bond（RouterOS 允许 `slaves=lan3`）的预期行为 | 本后端会保持组关闭并打印说明；需确认这是否符合官方语义 |

---

## §9 变更清单

| 文件 | 类型 |
|---|---|
| `en7581_gsw_regs.h` | +~90 行（寄存器块 + 断言） |
| `en7581_gsw.h` | +~25 行（`EN7581_BOND_COUNT` + 5 个原型） |
| `en7581_gsw.c` | +~500 行（C19 块） |
| `en7581_switch_ops.c` | +~25 行（3 个 wrapper + 3 个槽 + `bond_count` + `->stop` 调用） |
| `en7581_main.c` | +~15 行（`lag_start` / `lag_stop`） |
| 冻结 `switch/` | **0 行** |
| 内核树 | **0 行** |
| 官方二进制 | **0 字节** |
