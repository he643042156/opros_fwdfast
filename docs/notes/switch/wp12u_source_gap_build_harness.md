# wp12u — switch 源缺口盘点与后端模块构建夹具（S2 交付）

日期：2026-12-02
角色：子代理 S2（switch 源缺口 + 构建夹具准备；S-7 波次第 2 步）
范围：只读盘点 + 构建夹具验证；**未改任何既有源码、未动 git 仓库、未上板、未跑 QEMU**。
主机：仅 ax3lab（linux 服务器）；所有 ssh 均按 R-07 使用 `ssh -F C:/Users/hwb/.ssh/config ax3lab`。

约定路径变量：

| 变量 | 值 |
|---|---|
| `$R` | `/home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod`（工作树，非 git 检出） |
| `$K` | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev`（#140 realdev 树） |
| `$T` | `/home/free/xg-040g-md/src/ponwrt/staging_dir/toolchain-aarch64_cortex-a53_gcc-14.4.0_musl` |
| `$S` | `$R/realdevice_merge/staging/wp12`（本波 staging 根；与 wp12n 笔记一致） |
| 证据 | `$S/switch/source_gap_evidence/` |
| 夹具 | `$S/switch/tools/build_backend_module.sh` |

> symvers 备份实际路径 = `$S/evidence/wp12f_Module.symvers_k138`（本波 `$S` 即
> `staging/wp12`，与 wp12n 笔记口径一致），sha256 `8d6da9db…` 已复核。

---

## 1. 源文件清单（逐文件一句话用途）

### 1.1 `$R/switch/`（冻结模块，9 个源文件 + 构建产物）

| 文件 | 行数 | 用途 | sha256（前 12） |
|---|---|---|---|
| `Makefile` | 21 | 外挂 Kbuild；`obj-m := switch.o`，6 个 .o；自带 `KBUILD_EXTRA_SYMBOLS=../packet_hook/Module.symvers` | `38a4aa1132b6` |
| `NOTES.md` | 59 | 恢复说明：官方分层、源文件分工、导出符号 50/50 覆盖、薄转发与空实现 | `ff47805953d2` |
| `switch.h` | 712 | 冻结 ABI：`struct switch_type`（45 个函数槽，+0x48..+0x1a8 + phy_ops_store +0x1b0）、`struct switch_mac`（0x5380）、`struct switch_port`（0x27c0）、注册表与导出原型、weak PHY/SFP extern | `5a704cfeb77f` |
| `switch_abi_check.c` | 225 | 编译期偏移断言（`switch_type` 全部槽位、`switch_mac` reserved_c0/unknown_c4 等），漂移即编译失败 | `16bd33b37326` |
| `switch_core.c` | 1265 | 设备/mac 生命周期（`alloc_switchdev`、`switch_setup_dev`、`switch_pre_start/post_start/start/stop/cleanup/restart_task`）、队列启停唤醒、hang 检测、`switch_get_mac` | `5feffe8bd8ed` |
| `switch_dev.c` | 1149 | switchdev 事件/属性、端口对象、MDB 翻译（256 桶 + 128 位成员位图）、FDB 事件工作、bond add/del/set_state、MC flooding | `97a6a079a52e` |
| `switch_nl.c` | 439 | NETLINK 协议 31 控制面：`sw_init` 建 socket、`sw_handle_msg` 分发、`switch_netlink_unicast_ex/multicast_ex` | `37e0327478de` |
| `switch_port.c` | 2877 | 端口/主设备 netdev_ops、ethtool_ops、`switch_rx/_fast/tx/select_queue`、`switch_ioctl`（0x89F0–0x89FE 主实现）、`switch_init_of/_add_overhead/_port_create`、SFP 传递、PHY lane 组 | `cc6e43019db5` |
| `switch_type.c` | 649 | switch_type 注册表（循环双链表，id +0x10）、22 项 OF match 表（含 `rb,switch-mt7531ae` = {51,39}）、`switch_find_node/_next`、`switch_init_of`、`switch_init_add_overhead` | `4e852a34672e` |
| `switch.ko` | — | 冻结产物，549,176 B，sha256 `1803b466370e…` | `1803b466370e` |
| `Module.symvers` | 49 行 | switch 导出表（49 符号），sha256 `abe3496c9e93…` | `abe3496c9e93` |

### 1.2 `$R/en7581_fp/`（平台后端，13 个 .c + 7 个 .h + Makefile）

| 文件 | 行数 | 用途 | sha256（前 12） |
|---|---|---|---|
| `Makefile` | 23 | 外挂 Kbuild；`obj-m := en7581_fp.o`，12 个 .o 合成；`-I$(src)/../switch -I$(src)/../include` | `3d1e63878946` |
| `en7581_fp.h` | 462 | 后端私有结构 `struct en7581_fp`、DT 常量（`EN7581_DT_ETH_COMPATIBLE`）、状态位、原型 | `2ab8905b489a` |
| `en7581_main.c` | 794 | 模块 glue：`en7581_fp_init` 先 `register_switch_type(&en7581_switch_type)` 再 `platform_driver_register`；probe 顺序 alloc_switchdev → register_netdevice → dp_init → `switch_init_of` → WP8 `reserved_c0/unknown_c4=0` → `switch_start`；remove 反序 | `3a2c9d66f088` |
| `en7581_dts.c` | 425 | DT 解析（reg/rb,switch phandle/mac-offset/port 节点），数据面 port map | `0f6648f6923b` |
| `en7581_hw.c` | 616 | FE/GDM 硬件初始化、复位、GDM netdev（eth0/eth1） | `cbd0abd4538d` |
| `en7581_abi_check.c` | 247 | 后端侧 ABI 断言（复用 switch.h 偏移 + en7581 私有结构） | `e84b6668b090` |
| `en7581_qdma.c` | 803 | QDMA 引擎（FE 两个 DMA 窗口的队列初始化/门铃/状态） | `850726312547` |
| `en7581_ring.c` | 578 | 描述符环分配/回收、DMA 映射 | `640aec019f37` |
| `en7581_txrx.c` | 722 | 报文搬移器（TX 描述符构建、RX 回收） | `c4ed829131d9` |
| `en7581_stats.c` | 132 | QDMA per-CPU 统计快照（throttled），刷新 packet_hook `dev->fp.xmit` | `c996d2f155cb` |
| `en7581_gsw.c` | 2076 | GSW 交换核寄存器层：identify、MIB、CPU port、FDB/ATU、STP、VLAN、flush、l2mtu、reg read/write、rx/rx_fast、update_stats、debugfs | `f0bef7b19c83` |
| `en7581_switch_ops.c` | 275 | **强 `struct switch_type en7581_switch_type`（id 51 / variant 39 / tx_reserve 1 / flags 1 / queue_map）** + 25 个槽实现 + 20 个故意 NULL | `7474ae7a70aa` |
| `en7581_dp.c` / `.h` | 1318 / 109 | 数据面对象（WP5 GDM netdev、PON netdev WP8-lite） | `7f11c4bc2b77` / `b7453c910113` |
| `en7581_phy.c` | 825 | PHY 初始化（GSW 内部 PHY MDIO、link 轮询、phy_ops 绑定） | `d8c7d357b05a` |
| `en7581_gsw.h` / `en7581_gsw_regs.h` | 270 / 650 | GSW 内部原型 / 寄存器定义 | `887202b91427` / `200a3e8bf7de` |
| `en7581_qdma.h` / `en7581_regs.h` / `en7581_txrx.h` | 306 / 1073 / 109 | QDMA 原型 / FE 寄存器 / TXRX 原型 | `e292e288ae97` / `348ac6700099` / `83dd26672e09` |

完整哈希表：`$S/switch/source_gap_evidence/source_and_artifact_hashes.txt`。

---

## 2. `struct switch_type` 槽位 → CONTRACT 映射与缺口表

### 2.1 CONTRACT 0x89F0–0x89FE 分派 → 槽位（冻结 `switch_port.c`，实测行号）

| ioctl | 主设备 `switch0` 行为 | 槽位 |
|---|---|---|
| `0x89F0` | `desc[0] = mac->variant`（:2265） | 无 |
| `0x89F1` | `desc[0] = mac->switch_index`（:2268） | 无 |
| `0x89F2` / `0x89F3` | 端口级带宽 tx/rx（`switch_port_ioctl_private` :1900/:1905） | `set_bandwidth` +0x48 |
| `0x89F4` | 端口级隔离（:1898 → `switch_port_set_isolation`） | `set_isolation` +0x58 / `set_switched` +0x50 |
| `0x89F5` | 主：`set_mirror`（:2255）；端口：`set_mirror_port`（:1893） | `set_mirror` +0x158、`set_mirror_port` +0x160 |
| `0x89F8` | 寄存器批量读，`count==0` 单读（:2226） | `read` +0x168 |
| `0x89F9` | 寄存器批量写，≤24 对（:2208） | `write` +0x170 |
| `0x89FA` | `desc[0]=stat_group_count`；`desc[1]=reserved_c0 \| unknown_c4<<16`（:2203） | 无（mac 字段） |
| `0x89FB` | `type->dump(mac, udata)`，NULL → `-EOPNOTSUPP`（:2193） | `dump` +0x180 |
| `0x89FC` | `type->dump2(mac, udata)`，NULL → `-EOPNOTSUPP`（:2197） | `dump2` +0x188 |
| `0x89FD` | 无操作成功（:2201） | 无 |
| `0x89FE` sub 0 | `type->ioctl(port, cmd, reg, a4, a5)`（:2112） | `ioctl` +0x198 |
| `0x89FE` sub 2 | `mac->bridge_id = x`；`type->set_bridge` 有则调（:2128） | `set_bridge` +0x98 |
| `0x89FE` sub 4/5 | VLAN 范围加/删（:2132/:2133） | `port_add_vlan` +0xb8 / `port_del_vlan` +0xc0 |
| `0x89FE` sub 7 | bond VLAN flush 范围（:2153） | `flush_vlan` +0xd0 |
| `0x89FE` sub 9 | aging（:2165） | `set_aging` +0xa0 |
| `0x89FE` sub 10 | 固定 `-EINVAL`（:2169） | 无 |
| `0x89FE` sub 11 | FDB 查表（:2171） | `fdb_get` +0x110 |

端口级 `0x89FE` 另有：sub 1 → `switch_port_sync_stp`（`set_stp` +0x90）、sub 3 → `switch_port_flush`（`port_flush` +0xb0 / bond_flush +0xf0）、sub 6 → `port_set_vlan_opts` +0xc8、sub 8 → `set_opts` +0xa8、sub 10 → isolation bitmap → `set_switched`/`set_isolation`。

NETLINK-31（CONTRACT §2）：op 4 (PORT) → **+0x1a8**；GET/SET/ADD/DEL → **+0x1a0**；op 5/6 无 type 槽。**冻结 `switch_nl.c` 的 `sw_handle_msg` 并不调用 +0x1a0/+0x1a8**（:162-260：GET/SET 回显、芯片类对象 `sw_need_backend` 回 `-EOPNOTSUPP`），+0x1a0/+0x1a8 在冻结实现里**永不分派**（CONTRACT §2.1 亦证：alder/hk/ath8327 三个厂商后端这两个槽全为 NULL）。

其余槽位的冻结核心调用点（实测）：`rx` +0x140 / `rx_fast` +0x148（switch_port.c:253/299）、`update_stats` +0x178（:474/:1284/:1613）、`self_test` +0x190（:646/:701，ethtool 路径）、`set_enabled` +0x60（:1115/:1152、switch_core.c:699/:866 **无保护调用**）、`link_changed` +0x80（:1433）、`info` +0x88（:1565）、`set_l2mtu` +0x150（:1227、switch_core.c:770）、`set_mac_address` +0x68（:1248）、`init` +0x118 / `reset` +0x128（switch_type.c:532/537）、`check` +0x130（switch_core.c:764）、`stop` +0x138（:917）、`cleanup` +0x120（:973）、`set_stp` +0x90（switch_core.c:271 有保护）、`set_switched` +0x50 / `set_isolation` +0x58（:401/:413）、`bond_add` +0xf8 / `bond_set_state` +0x100 / `bond_flush` +0xf0（switch_core.c:322/:338、switch_dev.c:784/:895/:897）、`mdb_set` +0xd8 / `mdb_update` +0xe0 / `update_mc_flooding` +0xe8（switch_dev.c:234/:318/:328/:1073）、`fdb_set` +0x108（switch_dev.c:464/:489）。

### 2.2 en7581 后端逐槽状态（45 槽）

**已实现（25）**：`set_switched` +0x50、`set_enabled` +0x60、`port_xmit` +0x70、`port_xmit_fast` +0x78、`link_changed` +0x80、`info` +0x88、`set_stp` +0x90、`set_aging` +0xa0、`set_opts` +0xa8、`port_flush` +0xb0、`port_add_vlan` +0xb8、`port_del_vlan` +0xc0、`port_set_vlan_opts` +0xc8、`fdb_set` +0x108、`init` +0x118、`cleanup` +0x120、`reset` +0x128、`check` +0x130、`stop` +0x138、`rx` +0x140、`rx_fast` +0x148、`set_l2mtu` +0x150、`read` +0x168、`write` +0x170、`update_stats` +0x178。

**其中 2 个是"有意薄实现/厂商同款 TODO"（实现但语义空）**：
- `port_set_vlan_opts` +0xc8：仅 `pr_info("TODO: implement …")` 返回 0（与官方 alder 0x1106d0 一致；VLAN filtering 由 bridge2 软件面承担）。
- `info` +0x88：只写 `out+4 = 0`（铜口、无 SFP 标记；与厂商一致）。

**故意 NULL（20）**，按可达性分三类：

| 类别 | 槽位 | 冻结核心可达？ | 影响 |
|---|---|---|---|
| A. 冻结核心可达、NULL 时安全跳过或降级 | `set_bandwidth` +0x48（有保护）、`set_isolation` +0x58（有保护，`set_switched` 优先已实现）、`set_mac_address` +0x68（有保护）、`set_bridge` +0x98（有保护，phase-1 经 PCR/PVID 应用）、`flush_vlan` +0xd0（有保护）、`mdb_set` +0xd8 / `mdb_update` +0xe0 / `update_mc_flooding` +0xe8（switch_dev.c 均有 `type->…` 判空）、`bond_flush` +0xf0 / `bond_add` +0xf8 / `bond_set_state` +0x100（均有保护；`bond_count=0` 故 bond 路径不激活）、`fdb_get` +0x110（有保护，0x89FE sub 11 返回原 desc）、`dump` +0x180 / `dump2` +0x188（0x89FB/0x89FC 返回 `-EOPNOTSUPP`）、`self_test` +0x190（有保护）、`ioctl` +0x198（0x89FE sub 0 返回 `-EINVAL`）、`set_mirror` +0x158 / `set_mirror_port` +0x160（有保护） | 是 | 与厂商 alder 实例一致：这些 ioctl 返回 `-EOPNOTSUPP`/`-EINVAL` 或静默跳过，RouterOS net 视为 best-effort |
| B. 冻结核心可达但**无保护**（NULL 会崩） | 无（`set_enabled` +0x60 与 `init` 等已实现，恰好避开） | — | 见 §2.3 风险 |
| C. 冻结核心**永不分派** | `reserved_1a0` +0x1a0、`reserved_1a8` +0x1a8（NETLINK-31 槽；`sw_handle_msg` 不调用，CONTRACT §2.1 三后端实例亦全 NULL） | 否 | 接 NETLINK-31 芯片级命令需先改冻结 `switch_nl.c` → S-1 冻结修订 |

**结论**：45 槽中 25 实现（含 2 个厂商同款薄实现）、20 NULL；NULL 的 18 个位于有保护路径（ioctl 返回错误码，与厂商 alder 行为一致），2 个（+0x1a0/+0x1a8）不在冻结分派内，属"接 NETLINK 才需要"。

### 2.3 冻结核心无保护调用点（后端必须实现，否则 panic）

- `type->set_enabled`：`switch_stop_all_ports`（switch_core.c:699）与 `switch_start_all_ports`（:866）**无条件解引用**（源码注释 "ADAPTED: vendor calls … unguarded"）。en7581 已实现（en7581_gsw_port_set_enabled）。
- `type->init/reset`：`switch_init_of`（switch_type.c:532/537）先判空再调，安全。
- `type->id`/`type->overhead`/`type->max_l2mtu`/`type->flags`/`type->vlan_bitmap_size`/`type->queue_map`/`type->phy_ops`：端口构造期直接读，后端必须在注册前填好（en7581 已填）。

---

## 3. 注册机制证据与挂接点结论

### 3.1 新模块可用的导出符号（`$R/switch/Module.symvers`，49 个，全部 `EXPORT_SYMBOL`）

注册/生命周期：`register_switch_type`、`unregister_switch_type`、`switch_find_type`、`switch_find_node`、`switch_find_node_next`、`switch_init_of`、`switch_init_add_overhead`、`switch_macs`、`alloc_switchdev`、`switch_pre_start`、`switch_post_start`、`switch_start`、`switch_stop`、`switch_cleanup`、`switch_restart_task`、`switch_change_l2mtu`、`switch_change_mtu`、`switch_set_mac_address`、`switch_get_mac`、`ioremap_reg`。
数据面：`switch_rx`、`switch_rx_fast`、`switch_tx`、`switch_select_queue`、`switch_tx_timeout`、`switch_stop_all_port_queue(s)`、`switch_wake_all_port_queue(s)`。
switchdev/bond：`switch_bond_add/del/set_state`、`switch_sched_mc_flood_update`。
ethtool 薄转发：`switch_get/set_settings`、`switch_get/set_pauseparam`、`switch_get/set_fecparam`、`switch_get/set_eeprom`、`switch_get_eeprom_len`、`switch_get_ethtool_stats`、`switch_get_sset_count`、`switch_get_strings`、`switch_self_test`。
netlink：`switch_netlink_unicast_ex`、`switch_netlink_multicast_ex`、`switch_ioctl`。

另：`phy_helper` 提供 `phy_default_ops`（R/phy_helper/phy_core.c:461 `EXPORT_SYMBOL`）及 phy_group_alloc/setup/enable/disable/… 一组；`packet_hook` 提供 `fast_path_*`（`EXPORT_SYMBOL_GPL`）与 `register_fast_path`/`fast_path_register_ipproto`。

### 3.2 挂接点（按侵入性排序）

| 序 | 方案 | 机制/符号 | 侵入性 | 需 S-1？ |
|---|---|---|---|---|
| 1（推荐） | **新平台后端模块，完全复刻 en7581_fp 模型**：`module_init` 里 `register_switch_type(&my_type)`（id 用 OF match 表中尚未占用的族，或复用 DTS `rb,switch-mt7531ae` {51,39} 的既有 id 51 —— 该 id 已被 en7581 占用，**新后端应选独立 id**）→ `platform_driver_register`（OF compatible）→ probe 里 `alloc_switchdev` → `register_netdevice` → `switch_init_of` → `switch_start` | `register_switch_type` / `switch_init_of` / `switch_start` / `alloc_switchdev`（均 EXPORT_SYMBOL） | 最低：零改动冻结模块；新文件独立 .ko；加载顺序 packet_hook → phy_helper → switch → 新后端 | 否 |
| 2 | 仅用注册表 + 手工建 mac（不建 platform driver，不起 master netdev） | `register_switch_type` + `alloc_switchdev` + 直接调 `switch_init_add_overhead`/`switch_port_create`（后者未导出） | 中：`switch_port_create` 未导出，需自己重建端口构造 | 否（但工作量大于方案 1） |
| 3 | 复用 NETLINK-31 芯片级槽 +0x1a0/+0x1a8 | 需冻结 `switch_nl.c` 的 `sw_handle_msg` 增加对 `type->reserved_1a0/1a8` 的分派 | 高：改冻结模块 | **是**（冻结模块边界修订） |
| 4 | 新模块自建 proto-31 netlink socket | `netlink_kernel_create(&init_net, 31, …)`：`__netlink_kernel_create` 在已注册时只 `nl_table[unit].registered++`，**只有首个注册者的 cfg（input/bind）生效**；冻结 `sw_nl_sk` 为 static 不可见 | 最高且无效：冻结 switch.ko 已先占 31 号 socket，新模块的 input 回调永远不会被调用 | 是（且不推荐） |

**结论（方案 1 为唯一"零冻结改动"路径）**：与 S-9 授权一致 —— 新增平台后端模块，按 en7581_fp 注册模型（`register_switch_type` 先于 `platform_driver_register`），不改官方 ELF、不改冻结 switch.ko 分派语义。attach point 具体为：新模块 `module_init` 中 `register_switch_type()` + `platform_driver_register()`；probe 中 `alloc_switchdev(0, sizeof(struct switch_mac), queues)` → `register_netdevice()` → `switch_init_of(mac, np, data)` → （如需）设置 `mac->reserved_c0/unknown_c4` → `switch_start(mac)`；`module_exit` 反序。构建上通过 `KBUILD_EXTRA_SYMBOLS=$R/switch/Module.symvers:$R/phy_helper/Module.symvers:$R/packet_hook/Module.symvers` 解析符号，`depends: switch,phy_helper,packet_hook`（en7581_fp.ko 实测即为该依赖集）。

### 3.3 若新后端要接 NETLINK-31 芯片级命令

只有方案 3 可行，且必须 S-1 冻结修订：在 `$R/switch/switch_nl.c` 的 `sw_handle_msg` 中把 GET/SET/ADD/DEL 与 PORT 两类消息转发到 `type->reserved_1a0(mac, nlh)` / `type->reserved_1a8(port, nlh)`（CONTRACT §2 的厂商语义），并保持 `sw_nl_sk` 单 socket 不变。当前冻结实现不转发，新后端即使填了 +0x1a0/+0x1a8 也永不被调用。

### 3.4 附带发现：weak PHY helper 与 6.18 构建现实的偏差

`switch.h` 注释称 phy_*/sfp_* 为"weak、可选"，但 6.18 构建产物中它们是 **UND GLOBAL 强符号**（`readelf -sW switch.ko`：121 个 UND，含 `phy_setup`、`phy_group_alloc/free`、`phy_get_settings`、`phy_dump`、`phy_cleanup`、`phy_set_fecparam`、`phy_write/read_eeprom_from_ethtool` 等；另有 `sfp_of_get` 等），编译器对 `if (!phy_group_alloc)` 类判空发出 29 条 `-Waddress` 警告（"address will always evaluate as 'true'"），`modinfo` 硬依赖为 `depends: phy_helper,packet_hook`。即：**switch.ko 必须加载 phy_helper 与 packet_hook 之后才能 insmod**（与厂商加载顺序 packet_hook → phy_helper → switch → air_en8811h → en7581_fp 一致）。这是 5.6.3→6.18 移植中 `weak` 属性丢失的表现，不影响功能，但新后端/加载脚本必须遵守该顺序。

---

## 4. 构建夹具验证

### 4.1 复现现有 switch.ko（期望 vs 实际）

| 项 | 期望（wp12d/e/f/g/i/i 记录） | 实际（本次） | 结论 |
|---|---|---|---|
| `switch.ko` sha256 | `1803b466370e3d70134b4cf26cbedaf5c95a6a6b1bf9483063de8c1c8b028071` | 同左 | **字节一致** |
| `switch.ko` 大小 | 549,176 B | 549,176 B | 一致 |
| `switch/Module.symvers` sha256 | `abe3496c9e93b3a3a8616bcc733ff518b5055de9134edfae15d1764f0cae6bbe` | 同左（49 行） | 一致 |
| 编译告警 | 29 条 `-Waddress` | 29 条 | 一致 |
| `depends` / vermagic | `phy_helper,packet_hook` / `6.18.60 SMP mod_unload aarch64` | 同左 | 一致 |

构建方式：`rm -f $R/switch/*.o $R/switch/.*.cmd $R/switch/switch.ko …` 后经夹具脚本全量重编（日志 `source_gap_evidence/harness_run_switch_clean.log`、手工对照 `manual_build_switch_clean.log`）。

### 4.2 新外挂模块可在同树构建（骨架验证，全部在仓库树之外）

| 骨架 | 位置 | 内容 | 结果 |
|---|---|---|---|
| `xg_skel` | `/tmp/modprobe_skeleton_xg/` | hello-world init/exit + `module_param(xg_skel_param, int, 0644)` | rc=0，`xg_skel.ko` 39,400 B，sha256 `8bd03481c26b…`，vermagic `6.18.60 SMP mod_unload aarch64`，`parm: xg_skel_param:int` |
| `xg_backend_skel` | `/tmp/modprobe_skeleton_xg2/` | 引用 `register_switch_type`/`unregister_switch_type`/`alloc_switchdev`（即 en7581_fp 的注册面） | rc=0，`KBUILD_EXTRA_SYMBOLS=$R/switch/Module.symvers` 解析成功，`depends: switch`，vermagic 同上 |
| 负对照 | `/tmp/xg_negctl/` | 同上但不给 `KBUILD_EXTRA_SYMBOLS` | rc=2，modpost 明确报 `"register_switch_type" … undefined!` 等 3 条 → 证明额外 symvers 是必要且充分的 |

模板（已复制入证据）：`skeleton_Makefile.txt`、`skeleton_xg_skel_main.c.txt`、`backend_skeleton_Makefile.txt`、`backend_skeleton_xg_backend_skel.c.txt`、`negctl_Makefile.txt`；modinfo：`modinfo_xg_skel.txt`、`modinfo_xg_backend_skel.txt`。

骨架 Makefile 形态（与 build_all.sh 的 M= 机制一致）：

```make
obj-m := xg_backend_skel.o
ccflags-y := -I$(src)/../switch -I$(src)/../include
```

构建命令（夹具封装）：

```
make -C $K M=<moddir> KBUILD_EXTRA_SYMBOLS="<a>:<b>:<c>" \
     ARCH=arm64 CROSS_COMPILE=aarch64-openwrt-linux-musl- modules
```

工具链：`$T/bin/aarch64-openwrt-linux-musl-`（OpenWrt GCC 14.4.0 musl，toolchain-0336f60730）；环境 `PATH=$T/bin:$PATH`、`STAGING_DIR=$T`。注意：`$R/Makefile` 默认 `KDIR` 指向 **非 realdev** 的 `linux-6.18.60`（#126），构建后端/switch 必须显式覆盖为 realdev #140 树（夹具脚本已默认 `$K` 为 realdev）。

### 4.3 `$K/Module.symvers` 保护

- 机制事实：M= 外挂构建的 modpost 输出写到**模块目录**的 `Module.symvers`（`output-symdump := Module.symvers`），`$K/Module.symvers` 只作为 `-i` 输入；因此正常外挂构建**不会**改写 `$K/Module.symvers`。wp12n 记录的"单模块 modpost 重写 `$K/Module.symvers`"是**树内**单模块构建（`make drivers/net/ppp/ppp_generic.ko`）的行为，不适用于 M=。
- 实测：本次全部构建（switch 全量重编 + 两个骨架 + 负对照 + 夹具脚本 4 次运行）前后，`$K/Module.symvers` 始终 = `8d6da9db5ce4ff59b5532d0db282842a2d023a1846e6c8a7a08d148c90476b7f`（567,990 B）。
- 夹具仍内建保护：构建前快照哈希 → 构建后比对 → 若变化则从 `$S/evidence/wp12f_Module.symvers_k138`（哈希已校验 = `8d6da9db…`）恢复并复核；恢复不成功即 `exit 3`。两条路径均已实测：
  - 注入式变异（`PATH` 前置一个会追加垃圾行的 `make` wrapper）：检测到 `8d6da9db…` → `a97d0234…`，自动恢复回 `8d6da9db…`，`RESULT: OK`，退出码 0（日志 `harness_mutation_restore_test.log`）。
  - `-k`（拒绝恢复）模式：检测到变异后 `RESULT: FAIL (Module.symvers protection)`，退出码 3，随后人工恢复并复核为 `8d6da9db…`（日志 `harness_keep_mutation_refusal_test.log`）。

### 4.4 夹具脚本

`$S/switch/tools/build_backend_module.sh`（`chmod +x`，`bash -n` 通过）：

- 参数：`-d <模块目录> -n <模块名>`（必填）；`-s <冒号分隔 symvers 列表>`（默认 `switch:phy_helper:packet_hook` 三个 `Module.symvers`）；`-K/-T/-w` 覆盖内核树/工具链/工作根；`-k` 拒绝自动恢复（用于取证）。
- 行为：校验工具链与备份哈希 → 打印 `$K`/工具链/额外 symvers/`$K/Module.symvers` 前后哈希与内核 release → 清掉旧 `.ko` 后 `make -C $K M=<dir> KBUILD_EXTRA_SYMBOLS=… ARCH=arm64 CROSS_COMPILE=… modules` → 比对/恢复 `$K/Module.symvers` → 打印 `.ko` sha256、大小、模块目录 `Module.symvers` 哈希与行数、`modinfo` 前 12 行 → `RESULT: OK/FAIL`。
- 退出码：0 成功且 symvers 归位；1 用法/环境错误；2 构建失败；3 symvers 被改动且无法证明已恢复。

---

## 5. 结论与移交

1. **缺口结论**：`struct switch_type` 45 槽中 en7581 后端实现 25（2 个为厂商同款薄实现）、故意 NULL 20；18 个 NULL 位于冻结核心的有保护路径（与厂商 alder 实例一致，ioctl 返回 `-EOPNOTSUPP/-EINVAL`），2 个（+0x1a0/+0x1a8）不在冻结 `sw_handle_msg` 分派内，只有接 NETLINK-31 芯片级命令才需要，且必须 S-1 冻结修订。
2. **注册挂接点**：唯一零冻结改动路径 = 新平台后端模块复刻 en7581_fp 模型（`register_switch_type` + `platform_driver_register`，probe 走 `alloc_switchdev → register_netdevice → switch_init_of → switch_start`），符号全部来自 `switch/Module.symvers`（EXPORT_SYMBOL）。
3. **构建夹具**：现有 switch.ko 字节级复现（`1803b466…`/549,176 B/29 警告）；新外挂模块同树构建已验证（骨架 + 负对照）；`$K/Module.symvers` 全程未变（`8d6da9db…`），夹具内建检测-恢复-复核，双路径实测。
4. **遗留/风险**：(a) `switch.h` 的 weak PHY 语义在 6.18 丢失为强 UND 依赖，加载顺序必须 packet_hook → phy_helper → switch → 后端；(b) NETLINK-31 芯片命令需 S-1；(c) 新后端选 id 时须避开已占用的 51（en7581）与 OF match 表既有族，可在 `switch_type.c` 的 22 项表外新增 compatible 或复用未占族。
5. 本波仅完成 S-7 第 2 步准备；未上板、未跑 QEMU、未改冻结源码、未动 git 仓库。

## 6. 交付物

| 路径 | 说明 |
|---|---|
| `$S/switch/wp12u_source_gap_build_harness.md` | 本文件 |
| `$S/switch/tools/build_backend_module.sh` | 构建夹具（参数化模块目录/名字，symvers 保护） |
| `$S/switch/source_gap_evidence/` | 证据目录（见下） |
| `$S/switch/SHA256SUMS.wp12u_source_gap` | 本波交付物自校验清单 |

证据目录内容：

| 文件 | 内容 |
|---|---|
| `prestate.txt` | 构建前状态快照（`$K/Module.symvers`、`.config`、utsrelease、switch.ko、各 Module.symvers） |
| `manual_build_switch_clean.log` | 手工全量重编 switch 日志 |
| `manual_build_skeleton.log` / `manual_build_skeleton2.log` | 两个骨架模块构建日志 |
| `manual_build_negctl.log` | 负对照（缺 symvers）失败日志 |
| `harness_run_switch.log` / `harness_run_switch_clean.log` | 夹具跑 switch（增量/全量） |
| `harness_run_skeleton2.log` | 夹具跑后端骨架 |
| `harness_mutation_restore_test.log` | 变异注入 → 自动恢复实测 |
| `harness_keep_mutation_refusal_test.log` | `-k` 拒绝恢复 → exit 3 实测 |
| `source_and_artifact_hashes.txt` | 全部源文件与产物的 sha256 |
| `switch_ko_undef_symbols.txt` / `switch_ko_undef_symbols_full.txt` | switch.ko 的 UND 符号（含 phy_*/sfp_* 强依赖证据） |
| `modinfo_switch.txt` / `modinfo_xg_skel.txt` / `modinfo_xg_backend_skel.txt` | modinfo 输出 |
| `skeleton_*` / `backend_skeleton_*` / `negctl_Makefile.txt` | 骨架与负对照源码模板 |
