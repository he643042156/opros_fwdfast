# WP12ac — 内核侧卸载缺口权威清单（official switchsupport vs en7581_fp，寄存器能力级）

- 角色：子代理 E（READ-ONLY inventory wave）
- 日期：2026-12-03（UTC）
- 平台：Nokia XG-040G-MD（Airoha EN7581 / AN7581），官方 RouterOS 7.26beta7 用户态，
  我方 6.18.60 realdev 内核 #140，`switch0 id=51 variant=39`
- 波次约束：**零构建、零上板（板 OFF）、零 git、只新建文件**；服务器一律
  `ssh -F C:/Users/hwb/.ssh/config ax3lab`
- 输入（只读）：
  - 我方后端 `work/fwdfast_kmod/en7581_fp/`：`en7581_gsw.c` 64,723 B、
    `en7581_gsw_regs.h` 23,483 B、`en7581_gsw.h` 10,895 B、
    `en7581_switch_ops.c` 7,905 B、`en7581_main.c` 24,480 B、`en7581_dp.c` 39,176 B
  - 冻结框架 `work/fwdfast_kmod/switch/`：`switch_port.c` 78,500 B、
    `switch_core.c` 35,245 B、`switch_dev.c` 31,981 B、`switch_nl.c` 12,675 B、
    `switch.h` 30,223 B；`switch.ko` sha256 `1803b466…8071`
  - 先验证据：`staging/wp12/switch/wp12v_switch_backend_impl.md`、
    `wp12s_switch_contract_inventory.md`、`wp12z_unicast_fdb_hang_rc.md`、
    `staging/wp12/board17_wp12y/wp12y_board26_report.md`
  - 厂商标 `work/rootfs/lib/modules/5.6.3/drivers/net/switch.ko`
    sha256 `f933371fb3167aefde9a4c4e0c5b2c35e548ac601c44d26b856f6cc0e45e7054`
  - 厂商伪代码 `work/pseudocode/lib__modules__5.6.3__drivers__net__switch/functions/`（359 函数）、
    `.../net__mtk_eth/functions/`、`.../net__alder_eth/functions/`、`.../net__hk_eth/functions/`
  - 官方用户态 `net` `work/rootfs/nova/bin/net`
    sha256 `fc7ab1e5a2ac23ad363a9239bd15ca71440932f12adda264653d894be9029c95`，
    伪代码 `work/pseudocode_user/nova__bin__net/functions/`（7,669 函数）
  - 我方内核内 DSA `ros-kernel/linux-6.18.60-realdev/drivers/net/dsa/mt7530.{c,h}`
  - DT `work/fwdfast_kmod/kernel/dts/en7581-xg-040g-md-fp.dts`
    （`switch@1fb58000`，`reg = <0 0x1fb58000 0 0x8000>`）

> 本文件只做「读 + 判定」，不改任何既有文件；同目录新建
> `wp12ac_gap_table.tsv` 与 `SHA256SUMS.wp12ac`。

---

## 0. 结论速览

| # | 结论 | 证据 |
|---|---|---|
| A | **官方栈在本板上根本不经过 `switch_type` 的 GSW 寄存器 ops**。官方 `mtk_eth.ko` 只引用 `switch.ko` 的 19 个导出符号（`alloc_switchdev`/`switch_ioctl`/`switch_get_ethtool_stats`/`switch_select_queue`/`fast_path_*` 等），**不引用 `register_switch_type`、`switch_init_of`、`switch_start`、`switch_rx_fast`、`switch_tx`**；GSW 寄存器由 `mtk_eth.ko` 自己的 `mtk_switch_w32/r32`（`偏移 + 0x10000` 后裸 MMIO 到 `switch0` 节点）与 `mt7530_mdio_w32/r32`（C45 间接）直接访问。 | `readelf -sW mtk_eth.ko` 的 UND 全集；`pseudocode/.../mtk_eth/functions/0x10a040.c`、`0x10a0e0.c`、`0x10bd68.c`（`of_find_node_by_name(0,"switch0")` + `of_iomap`） |
| B | 因此 **T1 的多数「NULL 槽」在官方行为下不可达**；真正对官方用户态可见行为有影响的槽只有 5 个：`+0x110 fdb_get`（0x89FE sub 11，已实现）、`+0x158`/`+0x160` 镜像（0x89F5，`net` 有 18 处 vtable 槽引用 `0x8ebe4`）、`+0x168/+0x170` read/write（已实现）、`+0x48` set_bandwidth（0x89F2/0x89F3，`net` 在隧道/端口速率路径调用）。 | `wp12s` §2.3 + 本波 `net` 指针表扫描（§5.2） |
| C | **新发现的寄存器窗口（本波增量）**：`net` 的 MediatekSwitchOps 路径使用 6 组我方后端完全不认识的 GSW 窗口：`0x3000-0x309C`（PMCR 扩展 + 队列/ACL/端口映射，含 `0x3080` 命令寄存器）、`0x4030-0x4070`（QoS 队列表）、`0x6040-0x6068`（ACL/策略表）、`0x6100-0x615C`（端口属性/镜像/采样）、`0x2020-0x2030`（每端口 5 寄存器）、`0x6004`。这些与已证挂死的 Music 命令窗口 `0x6020-0x602C` **同属 0x6000 段但不同偏移**。 | `net` 伪代码 `0x61da4.c`、`0x6e4f0.c`、`0x6de90.c`、`0x79034.c`、`0x792e8.c`、`0x7a69c.c`、`0x78430.c`、`0x79cc8.c` |
| D | **`0x6020` 教训的完整边界**：`0x6020-0x602C` 已实测「写读即 AXI 停摆 + 看门狗」。本波发现 `net` 在 **`0x600`（ATU，安全）**、**`0x6020`（Music，挂死）**、**`0x6040`（ACL/策略，未验证）** 三处用了形状相同的「写命令 + 轮询 bit4..0 + 读结果」协议。`0x6040` 与 `0x6020` **逐位同构**（`0x98003fff`/`0x98000fff`/`0x88000000` 命令字、`0x1f` 轮询掩码），判定为**同一风险族**。 | `wp12z` §1.4/§6.1；本波 `0x79034.c`/`0x792e8.c`/`0x7a69c.c` |
| E | 我方后端已实现的寄存器面与上游 DSA `mt7530.h`（454 个 define）**不是包含关系**：我方**缺** `MT753X_ERLCR_P`/`GERLCR`（限速）、`MT753X_PMEEECR_P`（EEE）、`MT7530_LED_*`、`MT7530_TRGMII_*`、`MT7531_SGMII_REG_BASE`、`MT753X_MTRAP`、`MT7530_IO_DRV_CR`/`MT7531_TOP_SIG_CTRL`、`MT7530_P6ECR` 等；**多**的只有 `EN7581_GSW_*` 命名常量与 `MTK_HDR_*`。 | 两文件 define 名集合 diff（§3.1） |
| F | `set_isolation`（+0x58）是**结构性 dead slot**：`switch_core.c:401` 的 `if (type->set_switched)` 先命中并 `return 0`，`+0x58` 永不执行。 | `switch_core.c:401-416`（wp12v §3 已裁决，本波复核一致） |
| G | `+0x1a0/+0x1a8` 是**冻结面 dead slot**：冻结 `switch_nl.c` 的 `sw_handle_msg()` 从不调用；厂商原件 `switch_netlink_rx` 0x4808/0x482c 才调用。接通需 S-1 豁免。 | wp12v §0（本波复核一致） |
| H | 本板 `net` 的 variant 39 → `MediatekSwitchOps`（`FUN_000927ec`，判据 `FUN_00067f7c`: `0x22/0xe/0x2d/0x27`）。该 Ops 类在 `net` 里是 **27 槽 × 3 实例**的 vtable（`0x1af1a0`/`0x1af2e4`/`0x1af428`）。 | 本波直接 `net` 二进制 vtable dump（§5.2） |
| I | **`rb,switch-mt7531ae` 在厂商自己的栈里也没有 backend 模块**：`lib/modules/5.6.3/drivers/net/` 下注册 `switch_type` 的只有 `alder_eth`/`ath8327`/`hk_eth`/`marvell_amethyst`/`prestera_dx_mac`，没有 mt7531。官方对本板的「实现」就是 `net` 直写 + `mtk_eth.ko` 的 `mtk_switch_w32/r32`。 | `readelf -sW` 全模块扫描 + `strings switch.ko` 的 `rb,switch-mt7531ae` |

**一句话结论**：本板「硬件没用满」的主因**不是** `switch_type` 的 NULL 槽，而是
**`net` 的 MediatekSwitchOps 所驱动的那 6 组 GSW 窗口我方一个都没实现**；但这些窗口
与已证挂死的 `0x6020` 同段同构，所以「用满硬件」的第一步必须是**单次写探针 + 分段解锁**，
而不是照着 `net` 伪代码整段实现。

---

## 1. 方法与口径

### 1.1 「ops 槽」口径

`struct switch_type`（`switch.h:308-389`，0x200 字节，`.data+0x22f0` 先例）共
**45 个可填槽**（`+0x48` … `+0x1a8`）+ 4 个标量字段（`fdb_size`/`bond_count`/
`vlan_bitmap_size`/`flags2`）+ `queue_map`/`phy_ops`。本波按 **45 槽**逐一列表（T1，
机器可读版见 `wp12ac_gap_table.tsv`）。

### 1.2 「net 是否真的调用」的判定口径

三级证据，强度递减：

1. **指针表命中**：在 `net` 二进制里搜该处理函数的 32 位地址（ARM/Thumb 均试），
   命中即说明它被 vtable/回调表引用 ⇒ 该路径存在。本波对 15 个关键函数做了此扫描。
2. **伪代码调用图**：`net` 伪代码里出现 `FUN_xxx` 的直接调用。
3. **契约文档**：`wp12s`/`wp12v`/`wp12z` 的既有结论。

> 由于结论 A，本列应读作「**官方用户态行为是否依赖该能力**」，而不是
> 「冻结内核是否会解引用该槽」。

### 1.3 寄存器「已知 / 未知」口径

- 「我方已知」= `en7581_gsw_regs.h` + `en7581_gsw.h` 里有常量或有代码引用。
- 「厂商/官方已知」= 厂商 `switch.ko` 伪代码、`mtk_eth.ko` 伪代码、官方 `net`
  伪代码里出现的常量。
- 只统计能落到 GSW 0x8000 窗口的偏移。

---

## 2. T1 — Ops 槽 × 实现 × 调用者

> 行号为 `work/fwdfast_kmod/switch/` 下冻结文件当前行号。「net 调用」按 §1.2；
> 「填了今天会改变行为吗」按今天（官方 `.mem`、无 Lever B）判定。
> 完整 45 行见 `wp12ac_gap_table.tsv`，下表为摘要。

| 槽 | 成员 | en7581 状态 | 冻结调用者 | 用户可见特性 | net 走吗 | 今天填了会变吗 |
|---|---|---|---|---|---|---|
| +0x48 | set_bandwidth | NULL | `switch_port.c:1118/1901/1906`、`switch_core.c:844` | 端口/隧道限速（0x89F2/0x89F3） | **是**（`net` 0x8e614/0x8f9bc/0xcec88/0x4bd48/0x4bc08 均发） | 否（`net` 自己写 S17 寄存器，内核只是旁路通知） |
| +0x50 | set_switched | 实现 | `switch_core.c:401-408` | 桥成员/PCR 矩阵 | 是 | 已生效 |
| +0x58 | set_isolation | NULL（**dead**） | `switch_core.c:413`（被 401 早返回遮蔽） | 0x89FE sub 10 | sub 10 可达但内核分支不可达 | 否（死代码） |
| +0x60 | set_enabled | 实现 | `switch_port.c:1115/1152`、`switch_core.c:699/866` | 端口 up/down、PMCR | 是 | 已生效 |
| +0x68 | set_mac_address | NULL | `switch_port.c:1248` | 改端口 MAC | 可能 | 否（`eth_hw_addr_set` 已足够） |
| +0x70 | port_xmit | 实现 | `switch_port.c:918` | 慢路径发 | 是 | 已生效 |
| +0x78 | port_xmit_fast | 实现 | `switch_port.c:975/1038/2594` | 快路径 SP_TAG | 是 | 已生效 |
| +0x80 | link_changed | 实现 | `switch_port.c:1433` | PHY 链路 → PMCR | 是 | 已生效 |
| +0x88 | info | 实现 | `switch_port.c:1565` | ethtool drvinfo | 是（弱） | 已生效（写 0） |
| +0x90 | set_stp | 实现 | `switch_core.c:271-298` | 0x89FE sub 1 / bridge STP | 是 | 已生效 |
| +0x98 | set_bridge | NULL | `switch_port.c:2128` | 0x89FE sub 2 | 否 | 否 |
| +0xa0 | set_aging | 实现 | `switch_port.c:2166` | 0x89FE sub 9 | 否 | 已生效 |
| +0xa8 | set_opts | 实现 | `switch_port.c:1865` | 0x89FE sub 8 学习/泛洪 | 是（G5 播种用） | 已生效 |
| +0xb0 | port_flush | 实现 | `switch_port.c:1822/2292-2312` | 0x89FE sub 3 | 否 | 已生效 |
| +0xb8 | port_add_vlan | 实现 | `switch_port.c:1833/2138` | 0x89FE sub 4 | 否 | 已生效 |
| +0xc0 | port_del_vlan | 实现 | `switch_port.c:1843/2147` | 0x89FE sub 5 | 否 | 已生效 |
| +0xc8 | port_set_vlan_opts | 实现（**桩**） | `switch_port.c:1855` | 0x89FE sub 6 | 否 | 否（只打 TODO，与官方 alder 桩一致） |
| +0xd0 | flush_vlan | NULL | `switch_port.c:2159` | 0x89FE sub 7 | 否 | 否（bond_count=0） |
| +0xd8 | mdb_set | NULL | `switch_dev.c:234/291`、`switch_core.c:945` | switchdev 组播 MDB | **是**（bridge2） | **是**（填了才卸载组播，见 §4.4） |
| +0xe0 | mdb_update | NULL | `switch_dev.c:318/326` | MROUTER | 是（弱） | 否（无 mdb_set 时链不启动） |
| +0xe8 | update_mc_flooding | NULL | `switch_dev.c:328/1073/1090/1136` | 组播泛洪 | 是（弱） | 同上 |
| +0xf0 | bond_flush | NULL | `switch_dev.c:897`、`switch_port.c:2314` | bond VLAN 清 | 否（bond_count=0） | 否 |
| +0xf8 | bond_add | NULL | `switch_core.c:322`、`switch_dev.c:895` | bond 成员 | 否 | 否 |
| +0x100 | bond_set_state | NULL | `switch_core.c:338/383`、`switch_dev.c:784/939/970` | bond 活动口 | 否 | 否 |
| +0x108 | fdb_set | 实现 | `switch_dev.c:464/489` | switchdev FDB | **是** | 已生效（只写静态 ATU，见 §4.1） |
| +0x110 | fdb_get | 实现 | `switch_port.c:2175/2180` | 0x89FE sub 11 | 否（`net` 走 0x600 直读） | 已生效（G5 PASS 28/28） |
| +0x158 | set_mirror | NULL | `switch_port.c:2258-2262` | 主设备 0x89F5 镜像 | **是**（18 处 vtable 引用 `0x8ebe4`） | **是**（今天无芯片动作） |
| +0x160 | set_mirror_port | NULL | `switch_port.c:1894` | 端口 0x89F5 | 是 | **是** |
| +0x168 | read | 实现 | `switch_port.c:2233/2248` | 0x89F8 | 是（54 文件） | 已生效 |
| +0x170 | write | 实现 | `switch_port.c:2213/2223` | 0x89F9 | 是（67 文件） | 已生效（含 Music 窗口拦截） |
| +0x178 | update_stats | 实现 | `switch_port.c:474/1284/1613` | ethtool/MIB | 是 | 已生效（33/124 项） |
| +0x180 | dump | NULL | `switch_port.c:2194` | 0x89FB | 否 | 否 |
| +0x188 | dump2 | NULL | `switch_port.c:2198` | 0x89FC | **是**（`net` `0x6dd08` 发 0x89FC） | **是**（今天 `-EOPNOTSUPP`，`net` 忽略返回值⇒静默） |
| +0x190 | self_test | NULL | `switch_port.c:646/701` | ethtool self_test | 否 | 否 |
| +0x198 | ioctl | NULL | `switch_port.c:1807/2112` | 0x89FE sub 0 | 否 | 否（ACL/QoS 唯一通路） |
| +0x1a0 | reserved_1a0 | NULL（**dead**） | 无（冻结 `switch_nl.c` 不调用） | NETLINK-31 通用 | 否 | 否（需 S-1） |
| +0x1a8 | reserved_1a8 | NULL（**dead**） | 无 | NETLINK-31 PORT | 否 | 否（需 S-1） |

（`+0x118`…`+0x150` 生命周期/收发槽全部已实现，见 TSV。）

**T1 统计**：45 槽 — 已实现 **26**（含 `fdb_get`），故意 NULL **17**，其中 **dead 3**
（`+0x58`/`+0x1a0`/`+0x1a8`）；**今天填了会改变用户可见行为的只有 4 个**：
`+0x158`、`+0x160`、`+0x188`、`+0xd8`。

---

## 3. T2 — 寄存器窗口能力表

### 3.1 我方 `en7581_gsw_regs.h` 已知窗口（按能力）

| 能力 | 我方常量 | 偏移 | 代码引用 |
|---|---|---|---|
| 芯片 ID | `MT7530_CREV`(0x7ffc)、`MT7531_CREV`(0x781c) | 0x781c/0x7ffc | `en7581_gsw_identify()` `gsw.c:357` |
| 全局 ARL/转发 | `MT753X_AGC`(0x0c)、`MT753X_MFC`(0x10)、`MT7531_CFC`(0x04) | 0x04-0x10 | `gsw_port_matrix()` `gsw.c:672`、`en7581_gsw_cpu_port_config()` `gsw.c:741` |
| trap/BPDU | `MT753X_BPC`(0x24)、`MT753X_RGAC1`(0x28)、`MT753X_RGAC2`(0x2c)（在 `en7581_gsw.h`） | 0x24-0x2c | `gsw_trap_frames()` `gsw.c:587` |
| ATU/FDB | `ATA1`(0x74)、`ATA2`(0x78)、`ATWD`(0x7c)、`ATC`(0x80)、`TSRA1`(0x84)、`TSRA2`(0x88)、`ATRD`(0x8c) | 0x74-0x8c | `gsw_fdb_cmd/write/read` `gsw.c:451/467/490` |
| VTU/VLAN | `VTCR`(0x90)、`VAWD1`(0x94)、`VAWD2`(0x98)、`AAC`(0xa0) | 0x90-0xa0 | `gsw_vlan_cmd/update` `gsw.c:513/531` |
| 端口 STP | `MT7530_SSP_P(x)` (0x2000+0x100x) | 0x2000.. | `en7581_gsw_set_stp()` `gsw.c:1386` |
| 端口矩阵/镜像位 | `MT7530_PCR_P(x)` (0x2004+)，`PORT_RX_MIR`/`PORT_TX_MIR`/`PCR_MATRIX` | 0x2004.. | `gsw_port_matrix()` `gsw.c:672` |
| 端口安全 | `MT7530_PSC_P(x)` (0x200c+)，`SA_DIS` | 0x200c.. | `gsw_port_pvid_program()` `gsw.c:646` |
| 端口 VLAN | `MT7530_PVC_P(x)` (0x2010+)，`PORT_SPEC_TAG`/`PVC_EG_TAG`/`ACC_FRM` | 0x2010.. | 同上 |
| 硬件 PVID | `MT7530_PPBV1_P(x)` (0x2014+) | 0x2014.. | 同上 |
| 端口 MAC | `MT753X_PMCR_P(x)` (0x3000+)、`MT7530_PMSR_P(x)` (0x3008+)、`MT7531_DBG_CNT(x)` (0x3018+) | 0x3000-0x3018 | `gsw_port_link_program_locked()` `gsw.c:699` |
| 帧长 | `MT7530_GMACCR`(0x30e0) | 0x30e0 | `en7581_gsw_set_l2mtu()` `gsw.c:1818` |
| MIB/RMON | `MT7530_PORT_MIB_COUNTER(x)` (0x4000+)、`MT7530_MIB_CCR`(0x4fe0) | 0x4000-0x4fe0 | `gsw_mib_read()` `gsw.c:440`、`en7581_gsw_mib_reset()` `gsw.c:429` |
| 系统/复位 | `MT7530_SYS_CTRL`(0x7000)、`SYS_INT_EN/STS`(0x7008/0x700c) | 0x7000-0x700c | `en7581_gsw_init()` `gsw.c:1035` |
| MDIO | `MT7531_PHY_IAC`(0x701c) | 0x701c | `gsw_mdio_c22/c45_*` `gsw.c:183-303` |
| PLL/时钟 | `MT7531_CLKGEN_CTRL`(0x7500)、`PLLGP_EN`(0x7820)、`PLLGP_CR0`(0x78a8)、`ANA_PLLGP_CR2/CR5`(0x78b0/0x78bc) | 0x7500-0x78bc | `gsw_mt7531_pll_setup()` `gsw.c:910`（MT7531 门控） |
| TOP/strap | `MT7530_TOP_SIG_CTRL`(0x7808)、`MT7531_TOP_SIG_SR`(0x780c)、`MT753X_TRAP`(0x7800)、`MT753X_MTRAP`(0x7804) | 0x7800-0x780c | 只读 |
| CPU 口 tag | `MT753X_CPORT_SPTAG_CFG`(0x7c10)、`AN7583_GEPHY_CONN_CFG`(0x7c14) | 0x7c10/0x7c14 | `en7581_gsw_cpu_port_config()` `gsw.c:741` |
| GPIO/LED | `MT7531_GPIO_MODE0`(0x7c0c)、`MT7531_GPIO_MODE1`(0x7c10) | 0x7c0c/0x7c10 | 仅 MT7531 门控 |
| **Music 命令窗（拒绝）** | `EN7581_GSW_MUSIC_WIN_START/END` (0x6000-0x60ff) | 0x6000-0x60ff | `gsw_valid_off()` `gsw.c:123`（默认拒绝） |

### 3.2 官方 `net`（MediatekSwitchOps）实际使用的窗口（本波增量）

> 全部来自 `net` 伪代码的 `FUN_000603d4`（0x89F9 写）/ `FUN_00060384`（0x89F8 读）
> 调用点；**全部不在我方 `en7581_gsw_regs.h` 中**。

| 窗口 | 偏移 | 协议形状 | 出处 | 我方认识 |
|---|---|---|---|---|
| PMCR 扩展 / 队列映射 | `0x3000`、`0x3010`、`0x3020`、`0x3024`、`0x3030`、`0x3034`、`0x3040`、`0x3044`、`0x3048`、`0x3060`、`0x3064`、`0x3080`、`0x3088`、`0x308c`、`0x3090`、`0x3094`、`0x3098`、`0x309c` | `0x3080` 命令：`val \| 0x80000000` 启动，bit26=失败，bit16=结果有效，低 10 位=索引；`0x3088-0x309c` 为 6 个参数 | `0x6de58.c`、`0x6de90.c`、`0x6ea3c.c`、`0x6e4f0.c`（队列→端口映射）、`0x71f04.c`（ACL 装载） | **否**（只有 0x3000/0x3008/0x3018） |
| QoS / 队列表 | `0x4030`（命令）、`0x4034`、`0x4038`、`0x403C` | `0x9fff8000` dump、`0x80000000` load、bit26 失败、`(val & 0x1ffffff) >> 0xf` = 索引 | `0x7a69c.c`、`0x7a8cc.c`、`0x7a9c4`、`0x7ab24`、`0x7ad90`、`0x7b960` | **否** |
| ACL / 策略表 | `0x6040`（命令）、`0x6044`、`0x6048`、`0x604C`、`0x6050`、`0x6060`、`0x6064`、`0x6068` | **与 0x6020 同构**：`0x98000fff`/`0x88000000`、`0x1f` 轮询、`0x6044..0x6050` 数据 | `0x79034.c`（dump）、`0x792e8.c`（purge）、`0x79420.c`、`0x7bd10.c` | **否**（且 0x6000 段被我方整段拒绝） |
| 端口属性/镜像/采样 | `0x6100`、`0x6104`、`0x6110`、`0x6140`、`0x6150`、`0x6154`、`0x6158`、`0x615C` | 读改写；`0x6110` bit10-13=端口模式；`0x6150/54/58/5C` 是 4 个镜像/采样目标的 `0xc0000000` 高 2 位 + `FUN_00061b0c` 低位 | `0x61da4.c:158-281` | **否** |
| 每端口 5 寄存器 | `0x2020`、`0x2024`、`0x2028`、`0x202C`、`0x2030` | 直接写 5 个 32 位值 | `0x61da4.c:283-287` | **否**（我方只有 0x2000/04/0c/10/14） |
| 未知单寄存器 | `0x6004` | 读改写，掩码 `0xe2fffff`/`0xf1d00000` | `0x61da4.c:270` | **否** |
| 未知组 | `0x4050`、`0x4054`、`0x4058`、`0x4060`、`0x4064`、`0x4068`、`0x406C` | `0x4054/0x4058` 端口位图取反；`0x4060` 写命令+轮询读表；`0x4050` 只写低 2 位 | `0x61da4.c:251-268`、`0x78430.c`、`0x79cc8.c` | **否** |
| 每端口寄存器组 | `0x54`、`0x58`、`0x50`、`0x44`、`0x40`、`0x610`、`0x614` | v4/5/6/8 与 v7/10/14 家族的 VLAN 寄存器 | `0x6a430.c`（变体门控）、`0x67fa8.c`、`0x68308.c` | 部分（`0x50-0x58` 属 S17 家族，本板不走） |

### 3.3 厂商 `switch.ko` 使用的窗口（同能力对照）

厂商 `switch.ko` 的 359 个函数里**没有**任何 GSW 寄存器常量（`0x2004`/`0x3000`/`0x781c`
的 LE32 出现次数为 0；`0x74`/`0x80` 的出现是结构体偏移巧合）。厂商后端把寄存器访问
**全部下放给芯片驱动模块**（`alder_eth.ko`/`hk_eth.ko`/`ath8327.ko`/
`marvell_amethyst.ko`/`prestera_dx_mac.ko`），`switch.ko` 自己只做框架。

**这直接说明**：`rb,switch-mt7531ae`（id 51 / variant 39）在厂商自己的栈里也**没有**
backend 模块；本板的「官方实现」就是 `net` 直写寄存器 + `mtk_eth.ko` 的
`mtk_switch_w32/r32`。

### 3.4 上游 DSA `mt7530.h` 有、我方缺的可移植能力

| 能力 | 缺失常量 | 出处 | 我方影响 |
|---|---|---|---|
| 端口限速 | `MT753X_ERLCR_P(x)`(0x1040+0x100x)、`MT753X_GERLCR`(0x10e0)、`ERLCR_*` | `mt7530.h:257-268`、`mt7530.c:3300-3330`（`tc tbf` 卸载） | 无硬件限速 |
| EEE | `MT753X_PMEEECR_P(x)`(0x3004+)、`WAKEUP_TIME_*`/`LPI_*` | `mt7530.h:395-403` | 无 EEE |
| LED | `MT7530_LED_EN`(0x7d00)、`LED_IO_MODE`(0x7d04)、`LED_GPIO_DIR/OE/DATA`(0x7d10-0x7d18) | `mt7530.h:697-705` | 无 LED 控制 |
| TRGMII 时延 | `MT7530_TRGMII_RCK_CTRL`(0x7a00) 等 6 个 | `mt7530.h:630-657` | 不用（本板 RGMII 在 GDM 侧） |
| SGMII/PHY | `MT7531_SGMII_REG_BASE(p)`(0x5000+)、`MT7531_PHYA_CTRL_SIGNAL3`(0x128) | `mt7530.h:491-492` | 无 |
| strap | `MT753X_MTRAP`(0x7804) 及 9 个位 | `mt7530.h:578-587` | 只读未用 |
| IO 驱动 | `MT7530_IO_DRV_CR`(0x7810)、`MT7530_TOP_SIG_CTRL`(0x7808) | `mt7530.h:595-604` | 无 |
| P6 接口 | `MT7530_P6ECR`(0x7830) | `mt7530.h:613` | 无 |
| 镜像寄存器选择 | `MT753X_MIRROR_REG/EN/PORT_*` 宏族 | `mt7530.h:69-99` | 常量已有，**无代码使用** |
| 桥 flags | `BR_LEARNING/FLOOD/MCAST_FLOOD/BCAST_FLOOD/ISOLATED` 映射 | `mt7530.c:1540-1583` | `set_opts` 覆盖前四组，缺 `BR_ISOLATED` |

---

## 4. 新增 / 复核的结构性发现

### 4.1 `fdb_set` 只写静态 ATU，删除语义缺失

`en7581_gsw_fdb_set()`（`gsw.c:1663`）把每个 direct-port 事件都写成 `STATIC_ENT`，
**不区分 add/delete**——冻结核心不把事件类型传下来（`switch_dev.c:464-466` 只传
`ev->port`/`ev->flags`/`&ev->key`）。后果：

- bridge2 老化/删除一条 MAC 时，芯片里的静态条目**不会被删**，直到下一次
  `port_flush`/全局 flush；
- 官方 `net` 的 `0x89FE sub 8` 播种（`wp12y` G5 用的那条）写入的是**动态**条目，
  与我们的静态条目并存，可能出现「同一 MAC 两条 ATU」。

**这是今天就能观测到的真实缺陷**（不是假设），但修它需要 **S-1 豁免**：必须让冻结
`switch_dev.c` 把 add/del 传下来（新增参数或复用 `flags` 的 bit1）。

### 4.2 `net` 的 MediatekSwitchOps 是 27 槽 × 3 实例

本波直接 dump `net` 的 vtable（`0x1af1a0` 起）：

```
+0x00 ctor(0x91bd8)  +0x04 0x91bf8   +0x08 0x919c4(dtor)
+0x18 0x65e18        +0x1c 0x66c14(print "resetRules not implemented!")
+0x20 0x66c44        +0x24 0x66c70   +0x30 0x28b04(空 message)
+0x34 0x8ebe4(0x89F5 镜像发送)       +0x3c 0x8dc64
+0x40 0x28a6c        +0x54/0x58 0x1dca4(bx lr 空)
+0x64/0x68 NULL
```

三个实例（`0x1af1a0`/`0x1af2e4`/`0x1af428`）槽位**完全相同**，只是
`+0x18/+0x1c/+0x20/+0x24` 的方法与选项表不同（`0x1aeec0`/`0x1aeed0`/`0x1aeee8`/
`0x1aeefc`/`0x1aef04`/`0x1aef10`）。

关键点：**`+0x34 = 0x8ebe4` 在三个实例里都填了**，即 `net` 对「所有 Mediatek 交换机」
都会发 0x89F5 镜像 ioctl——本板是否**走到**发 0x89F5 的分支取决于 `net` 的 switch-port
对象是否有镜像配置（`0x174f28` 的 `*(iVar9+0xf8) != 0` 门）。官方 `.mem` 下
`/interface ethernet switch` 无 mirror 菜单，默认不触发；CLI 一旦有 mirror 属性
（Lever B 或未来 `.mem`）就会触发。

### 4.3 `net` 的 `0x61da4`（端口 doSet）是「用满硬件」的真正入口

`0x61da4.c` 是 `net` 的 switch-port 属性写入函数，被 `0x62820.c:21`（set 处理器）与
`0x63e60.c:234`（S1 switch-ports 同步）调用。它一次写 **20+ 个寄存器**：
`0x6110`（端口模式）、`0x6150/0x6154/0x6158/0x615C`（4 个镜像/采样目标）、
`0x6100`（端口属性 `0x7f7f7f7f` 字节掩码）、`0x6104`（bit0/bit4）、`0x6140`（低 4 位）、
`0x2020..0x2030`（5 个连续寄存器）、`0x4058`/`0x4054`（端口位图取反）、`0x4050`（低 2 位）、
`0x406C`（低 2 位）、`0x6004`（读改写）。

**这 20 个寄存器我方一个都没实现**。但本板官方 `.mem` 下 S1 的 switch-ports 菜单
**可用**（`wp12y` G1 的 `port print` 正常），说明 `0x61da4` 的**读**路径已经在跑；
只是**写**路径（`set`）在官方 CLI 里没有对应属性可改。

### 4.4 `0x600` / `0x6020` / `0x6040` 的协议同构与风险分层

| 窗口 | 命令字 | 轮询掩码 | 结果位 | 实测 |
|---|---|---|---|---|
| `0x600` ATU | `val & 0x7ffffff0 \| 0x80000006` | 无（读回 `0xffffffff` 即退出） | `0x608` 低 4 位非 0 = 有效 | **安全**（`host print` 已证） |
| `0x6020` Music | `0x98003fff` / `idx \| 0x98000000` | `0x1f` | `0x4000000` | **挂死**（wp12z H1） |
| `0x6040` ACL/策略 | `0x98000fff` / `0x88000000` | `0x1f` | bit26 = 失败 | **未验证（同构 ⇒ 同风险）** |
| `0x4030` QoS | `0x9fff8000` / `0x80000000` | `0x1f` | `0x4000000` | 未验证 |
| `0x3080` PMCR 扩展 | `val \| 0x80000000` | 无（`< 0` 即退出） | bit26=失败，bit16=有效 | 未验证 |

**判定**：`0x6020` 的挂死不是「命令协议」的问题，而是「该地址在 EN7581 上不存在」
（CREV=0xdeadbeef、官方 mtk_eth 从不访问）。`0x6040` 与 `0x6020` **同段、同协议形状**，
在单次写探针之前必须按同风险处理。

### 4.5 我方 `queue_map` 与芯片队列映射无关

`en7581_queue_map[]`（`en7581_main.c:51-57`）是 4 条 `{port=0, queue=0..3}` 记录，
只给冻结核心做**软件**队列选择。`net` 的 `0x6e4f0`（写 `0x3010/0x3020/0x3030/0x3034/
0x3040/0x3044/0x3048`）表明 GSW 有**独立的队列→端口映射表**，与 `queue_map` 无关。

---

## 5. T3 — 「用满硬件」候选清单（按 用户可见价值 × 可行性 排序）

> 规模：S ≤ 1 人日、M ≤ 3 人日、L ≤ 1 周、XL > 1 周（含 REA + QEMU + 板级）。
> 「0x6020 教训」= wp12z 实测：写读不存在的窗口 → AXI 停摆 → `spin_lock_irqsave`
> 内死等 → 串口全静默 → SoC 看门狗复位。

### C8（先行）. 单次写探针 — 价值 极高 / 可行性 极高 — **S**

- **不是功能，是所有 0x6000/0x4000 段工作的前置**。
- **做法**：`en7581_fp` 加 debugfs `probe`：写 `{offset, value, op}`，在 `gsw_lock`
  保护下单次 `readl`/`writel`，**不轮询**、**超时可中断**；每次访问前 `pr_info` 打印。
- **风险**：探针本身也可能挂死（这正是目的——在受控条件下确认）。
- **交付**：探针源码 + 一页判定表（哪些偏移可读/可写/挂死）。

### C1. 镜像（0x89F5 → `+0x158`/`+0x160`）— 价值 高 / 可行性 高 — **M**

- **用户可见**：`/interface ethernet switch` 的 mirror 属性（官方 `.mem` 有 `mirror-*`
  字符串）。今天完全无芯片动作。
- **后端工作**：`en7581_gsw_set_mirror()` 写 `MT7531_CFC`(0x04) 的
  `MT7531_MIRROR_EN`(bit19)/`MT7531_MIRROR_PORT_MASK`(bit18-16)；`set_mirror_port()`
  写 `MT7530_PCR_P(port)` 的 `PORT_RX_MIR`(bit8)/`PORT_TX_MIR`(bit9)。**两个寄存器
  我方 regs.h 已有、PCR 读改写已有**，只需加两个函数（~80 行）。
- **冻结框架**：无需改动（槽已被调用）。
- **REA 证据**：`net` `0x8ebe4`（参数 `{enable, ingress, port}` 已解）；上游
  `mt7530.c:2093-2130` 给出寄存器语义。
- **风险**：**低**（0x04/0x2004 都是已在用窗口）。
- **注意**：`MT7531_CFC` 的 bit19-16 与 `MT7531_CPU_PMAP`(bit7-0) 同寄存器，
  必须读改写，不能覆盖 CPU_PMAP。

### C3. MIB/RMON 补齐 — 价值 中 / 可行性 高 — **S**

- **用户可见**：`/interface ethernet print stats` 的完整计数器（今天只填 33/124 项，
  其中 `RX_FILTERING`(0x64)、`RX_CTRL_DROP`(0xb0)、`RX_INGRESS_DROP`(0xb4)、
  `RX_ARL_DROP`(0xb8) 芯片有寄存器但未填）。
- **后端工作**：`gsw_mib_items[]`（`gsw.c:1921-1955`）加 4 项；`MIB_CCR` flush 已对。
- **冻结框架**：无需改动。
- **风险**：**低**（0x4000 段已在用）。
- **注意**：冻结 `switch_stat_names[]` 是 124 项固定表（`switch_port.c:38-165`），
  索引必须对齐；`tx byte`(29) 被 `switch_port_get_stats64()` 当作 `tx_dropped`，
  不能标 valid。

### C2. 端口限速（`MT753X_ERLCR_P`/`GERLCR`）— 价值 高 / 可行性 中 — **M**

- **用户可见**：`/interface ethernet` 的 `tx-rate`/`rx-rate`（今天落到 0x89F2/0x89F3
  后内核无动作）。
- **后端工作**：`en7581_gsw_set_bandwidth()` 移植上游 `mt753x_tc_setup_qdisc_tbf()`
  （`mt7530.c:3300-3330`）：写 `MT753X_GERLCR`(0x10e0) 的 `EGR_BC_MASK` +
  `MT753X_ERLCR_P(port)`(0x1040+0x100*port) 的 `CIR/EN/EXP/TBF_MODE/MANT`；
  regs.h 补 6 个常量。
- **冻结框架**：无需改动。
- **REA 证据**：`net` `0x8e614`/`0x8f9bc` 已解出「`net` 自己也写 S17 家族的
  `0x100+端口*0x100`」——**与 ERLCR 是两套不同实现**。本板 variant 39 走 Mediatek，
  `0x8f9bc`（S17 路径）**不执行**（`FUN_00067f44` 判据不含 0x27），所以 `net` 只发
  0x89F2/0x89F3，芯片侧完全靠我们。
- **风险**：**中**（0x1040/0x10e0 从未被本板任何模块访问过，需先做单次读探针）。

### C4. 组播 MDB 卸载（`+0xd8`/`+0xe0`/`+0xe8`）— 价值 中 / 可行性 中 — **L**

- **用户可见**：bridge2 的 `/interface bridge mdb` 真正落到 ATU（今天纯软件）。
- **后端工作**：`en7581_gsw_mdb_set()` 把 `{vid, mac, port_mask}` 写成 ATU 条目
  （复用 `gsw_fdb_write()`，`type=STATIC_ENT`）；`mdb_update` 处理 MROUTER；
  `update_mc_flooding` 写 `MT753X_MFC` 的 `UNM_FFP`。
- **冻结框架**：**无需改动**，但 `mac->mdb` 分配条件是三个槽任一非 NULL
  （`switch_type.c:441`）。
- **REA 证据**：上游 `mt7530.c:1740-1800`（`mt7530_port_mdb_add/del`）给出 ATU 序列。
  `net` 的 `0x79034`（0x6040 ACL 表）**不是** MDB，别混。
- **风险**：**低**（ATU 窗口已证可用）。
- **注意**：`switch_dev.c` 的 MDB key 只传 MAC+VID（无 IP），IPv4/IPv6 MDB 在
  6.18 switchdev 里不存在（`switch_dev.c:210-215` 已说明）。

### C5. ACL/策略硬件卸载（`0x6040` 窗口）— 价值 高 / 可行性 低 — **XL**

- **用户可见**：`/interface ethernet switch rule`（官方 `.mem` 有 `switch-acl-entries`，
  但本板 `net` 的 `FUN_00066c14` 打印 `resetRules not implemented!`——**官方自己没做完**）。
- **后端工作**：`0x6040` 命令 + `0x6044..0x6050` 数据；`net` `0x79034`（dump）/
  `0x792e8`（purge）已给出协议；`0x71f04` 的 `0x3080`/`0x3088-0x309c` 是规则装载。
- **冻结框架**：需 `+0x198 ioctl` 或新的 switchdev 对象类型 ⇒ **S-1**。
- **REA 证据**：`net` `0x79034`/`0x792e8`/`0x79420`/`0x7bd10`/`0x71f04`/`0x6de90`
  已解出写序列；但**没有任何厂商模块或上游驱动实现过这个窗口**，表深/key 布局/
  优先级全是黑盒。
- **风险**：**极高**（与已证挂死的 0x6020 同段同构）；`0x71f04` 在 variant 39 上是否
  可达尚未证实（`0x71f04` 指针只在 `0x1aa2c0` 出现一次，需进一步 REA）。
- **建议**：**先做 C8 单次写探针**，再决定是否投入。

### C6. QoS 队列/整形（`0x4030` 窗口）— 价值 中 / 可行性 低 — **XL**

- **用户可见**：`/interface ethernet switch qos-*`（官方 `.mem` 有 `qos-profile`/
  `qos-map`/`txq` 字符串，但本板 `net` 的 QoS 处理器无内核通道——wp12s §2.1 已判）。
- **后端工作**：`0x4030` 命令 + `0x4034/0x4038/0x403C`；`net` `0x7a69c`/`0x7a8cc`
  已给出 load/dump 协议。
- **冻结框架**：需 S-1（QoS 无 switchdev 对象）。
- **REA 证据**：`net` `0x7a69c`/`0x7a8cc`/`0x7a9c4`/`0x7ab24`/`0x7ad90`/`0x7b960`；
  无厂商实现。
- **风险**：**高**（0x4000 段只用过 0x4000/0x4fe0，0x4030 未验证）。
- **备注**：本板 QoS 的真正数据面在 **QDMA 的 TRTCM**（`en7581_qdma.c:372-418`
  已实现）；GSW 的 0x4030 是交换机侧队列整形，两者叠加才是完整 QoS。QDMA 侧已就绪，
  只差 GSW 侧。

### C7. 端口属性完整写入（`0x61da4` 的 20 个寄存器）— 价值 低 / 可行性 低 — **L**

- **用户可见**：`/interface ethernet switch port` 的 `vlan-mode`/`vlan-header`/
  `learning`/`flood` 等（今天部分由 `+0xa8 set_opts` 覆盖）。
- **后端工作**：`0x6100/0x6104/0x6110/0x6140/0x6150-0x615C/0x2020-0x2030/0x6004/0x4050-0x406C`。
- **风险**：**高**（含 `0x6004`，在 0x6000 段）。
- **建议**：延后。官方 CLI 下没有可改属性，收益低。

### 候选排序总表

| 排名 | 候选 | 价值 | 可行性 | 规模 | 风险 | 需 S-1 |
|---|---|---|---|---|---|---|
| 1 | C8 单次写探针 | 极高 | 极高 | S | 中（受控） | 否 |
| 2 | C1 镜像 | 高 | 高 | M | 低 | 否 |
| 3 | C3 MIB 补齐 | 中 | 高 | S | 低 | 否 |
| 4 | C2 端口限速 | 高 | 中 | M | 中 | 否 |
| 5 | C4 组播 MDB | 中 | 中 | L | 低 | 否 |
| 6 | C5 ACL 卸载 | 高 | 低 | XL | 极高 | 是 |
| 7 | C6 QoS 队列 | 中 | 低 | XL | 高 | 是 |
| 8 | C7 端口属性 | 低 | 低 | L | 高 | 是 |

---

## 6. T4 — 约束与红线

### 6.1 不修冻结模块 / 官方二进制就关不掉的缺口

| 缺口 | 为什么关不掉 | 需要什么 |
|---|---|---|
| `+0x1a0`/`+0x1a8`（NETLINK-31） | 冻结 `switch_nl.c:161-241` 的 `sw_handle_msg()` 从不调用 | **S-1 豁免**：补分派（证据 + 可回滚补丁） |
| `fdb_set` 的 add/del 区分 | `switch_dev.c:464-466` 只传 `{port, flags, key}` | **S-1 豁免**：传事件类型（或复用 `flags` bit1） |
| ACL / QoS 对象下发 | 6.18 switchdev 无 ACL/QoS 对象；`+0x198 ioctl` 是唯一通路，但 `net` 不发 sub 0 | **S-1 豁免** + 新用户态通道（不可行） |
| `dump`/`dump2`（0x89FB/0x89FC） | 冻结核心已调用 `+0x180`/`+0x188`，**填即可**；但 `net` 的 `0x6dd08` 期望的返回格式未知 | 只需后端（**不需 S-1**），格式需 REA |
| `set_isolation`（+0x58） | 结构性 dead | 不需 S-1；**正确做法是改 `set_switched`，不是填 +0x58** |
| Music 窗口（0x6020） | 硬件不存在；官方也不访问 | 已由 `gsw_valid_off()` 拒绝，**保持现状** |

### 6.2 红线

1. **不得**在未做单次写探针前，对 `0x6000-0x60ff` 段（除已证的 `0x600-0x60c` ATU）
   做任何整段读写——`0x6020` 已证挂死，`0x6040` 同构同风险。
2. **不得**为「填槽」修改冻结 `switch/` 下任何文件；所有后端工作必须落在 `en7581_fp/`。
3. **不得**修改官方 `switch.ko`/`mtk_eth.ko`/`net` 二进制（红线；MEMORY
   `official-mem-data-edits-allowed` 仅授权 `.mem` 纯数据）。
4. **不得**在 `gsw_lock`（irqsave）内做可能睡眠的操作；新增 0x4000/0x6000 段访问
   必须用 `readl_poll_timeout_atomic`（`gsw_poll` 已是）。
5. `.mem` 纯数据修改（Lever B）仍按 `official-mem-data-edits-allowed` 授权执行，
   每次必须记录结构分析 + 可回滚。

### 6.3 与既有文档的差异（下次修订时订正）

| 文档 | 旧陈述 | 本波结论 |
|---|---|---|
| `wp12s` §0「最紧迫的真实缺口 = fdb_get NULL」 | 已由 wp12v 实现 | **关闭**（G5 PASS） |
| `wp12v` §4「+0x48 set_bandwidth 本轮不做」 | 当时正确 | 本波升级为 C2（价值高、可行性中） |
| `wp12z` §6.1「拒绝 0x6000-0x60ff 整段」 | 正确 | 保持，并**新增** `0x6040` 同风险证据（§4.4） |
| `wp12y` §4「学习默认关闭是官方语义」 | 正确 | 保持 |

---

## 6.4 可达性补正（QoS 0x4030 与 ACL 0x3080 的入口）

复核 `net` 调用图后补正两点，二者都来自 `0x63e60`（`net` 的 S1「handle switch change」
同步函数，处理 `/nova/store/net/switch-*` 变更时运行）：

| 窗口 | 入口 | 可达条件 | 结论 |
|---|---|---|---|
| `0x4030` QoS | `0x63e60.c:393` → `FUN_0007a69c(pSVar17+0xb68, …)` | 存在 QoS/队列子对象时（`FUN_00062aa4` 返回非 0） | **在 variant 39 上，只要 switch 配置里有 QoS 对象就会真的写 0x4030**；官方 `.mem` 未暴露 QoS 菜单，故默认不触发 |
| `0x3080` PMCR 扩展 | `0x71f04.c:54/65` → `FUN_000708d0` → `FUN_0006e4f0`（0x3010/0x3020/0x3030/0x3034/0x3040/0x3044/0x3048） | `0x71f04` 仅在 `0x1aa2c0` 的表中出现一次，未找到直接调用者 | **可达性未证实**；按 C8 探针先行 |
| `0x6040` ACL | `0x63e60.c:347` → `FUN_00079034`（dump）；`0x792e8`（purge） | ACL 子对象存在时 | 与 0x6020 同风险，**未验证** |

> 这修正了 §5-C6 的措辞：QoS 不是「无内核通道」，而是「**有寄存器通道但官方 `.mem`
> 不暴露菜单**」。若后续 Lever B 或新 `.mem` 打开 QoS 菜单，`0x4030` 会立刻被写到——
> 因此 C8 探针必须**先于**任何 QoS 菜单开放。

---

## 7. 附：本波新增文件

| 文件 | 内容 |
|---|---|
| `wp12ac_kernel_offload_gap_inventory.md` | 本文件 |
| `wp12ac_gap_table.tsv` | 45 槽逐行表（T1 机器可读版） |
| `SHA256SUMS.wp12ac` | 上述两文件的 sha256 |

本波**未**新建其他文件；未修改任何既有文件；零构建、零上板、零 git。

---

*报告完。*

---

## 8. 证据更新（F5，2026-12-03）— 三条原有缺口描述已被权威寄存器资料改写

> 本节**追加**，不改动上文任何一字。新证据 = MT7531 Reference Manual for Development
> Board（830 页，BananaPi 版）+ MTK 原厂 `mt753x_regs.h`；来源登记与逐寄存器交叉核对见
> `$S/switch/wp12ad_register_reference_sources.md`。本节只更新「我方认识」，不改变任何
> 代码状态、不改变任何槽的已实现/NULL 事实。

### 8.1 ACL 不再是「没有硬件文档」

- **原文 §5-C5 与 §4.4 的表述**：ACL 是「表深/key 布局/优先级全是黑盒」「没有任何厂商模块
  或上游驱动实现过这个窗口」。
- **更新**：MT7531 手册 §2.6（PDF 19–21 页）**完整定义**了 ACL Rule Table（256 项 ×
  16 B，含 `CMP_PAT`/`BIT_CMP`/`CMP_SEL`/`WORD_OFST`/`SP`/`OFST_TP`/`EN`）、ACL Rule
  Mask 表（128 项 × 16 B 的 `HIT_PAT`）、ACL Rule Control 表（128 项，含 TO_CPU 转发、
  mirror、PRI_USER、PORT_EN/PORT、EG_TAG、LKY_VLAN、PPP_RM、SA/DA swap、VLAN_PORT_EN、
  `CNT_IDX`/`ACL_CNT_EN`、trTCM 的 drop precedence/class selector/color remark/class
  index、ACL Rate Control 的 14-bit `RATE`/`MANG_EN`/`RATE_EN`/`RATE_ACCU`），
  以及 §2.7.1 的 `VTCR`/`VAWD1..2`/`TRTCM`/`AAC`/`VAWD3..8` 寄存器定义
  （`VTCR.FUNC` 的 12 个有效操作码，见 8.4）。
- **含义**：ACL 现在有**逐字段、可编程**的权威文档路径。原「可行性 低 / 风险 极高」
  的评级**可以下调**（建议 M→L，风险 极高→中），但本节不改评级——评级变更属
  wp12ac 正文职责，留给下一次正式修订。仍成立的部分：`0x6040` 段与已证挂死的
  `0x6020` **同段**，单次写探针（C8）仍必须先做。

### 8.2 MIB 应当按「每端口 41 个具名计数器」计

- **原文 §5-C3 的表述**：「今天只填 33/124 项」「`gsw_mib_items[]` 加 4 项」。
- **更新**：手册 §6.2.1 Table 6-1（PDF 505–506 页）给出 **每端口 41 个具名计数器**：
  TX 侧 19 行（`TX Drop`、`TX CRC`、`TX Unicast`、`TX Multicast`、`TX Broadcast`、
  `TX Collision Event`、`TX Single Collision Event`、`TX Multiple Collision Event`、
  `TX Deferred Event`、`TX Late Collision Event`、`TX Excessive Collision Event`、
  `TX Pause`、TX 长度 64/65–127/128–255/256–511/512–1023 共 5 行、
  `TX/RX Packet Length 1024 ~ Max` 1 行（跨 TX/RX 共用）、`TX Octets`(64-bit)）；
  RX 侧 22 行（`RX Drop`、`RX Filtering`、`RX Unicast`、`RX Multicast`、`RX Broadcast`、
  `RX Alignment Error`、`RX CRC`、`RX Undersize`、`RX Fragment Error`、`RX Oversize`、
  `RX Jabber Error`、`RX Pause`、RX 长度 6 行、`RX Octets`(64-bit)、`RX CTRL Drop`、
  `RX Ingress Drop`、`RX ARL Drop`）；另有 ARL 侧 8 个 `ARL Event 0..7`。
  = **41 个具名端口计数器 + 8 个 ARL 事件计数器**。
  （口径见 `wp12ad` §5.6：`-layout` 模式会把首行 `TX Drop Packet` 拆散导致漏数；
  `-raw` 模式复核为 41。三源一致：手册 41 行 / MTK `STATS_*` 41 个 /
  DSA `MT7530_PORT_MIB_*` 41 个偏移。）
- **寄存器布局也已权威化**：每端口 `0x4000 + port*0x100`，TX 段 `+0x00..+0x4c`，
  RX 段 `+0x60..+0xb8`，半满状态 `+0xd0/+0xd4`；ARL 事件计数器在
  `0x4F00–0x4F1C`（`AE0CNT..AE7CNT`）；控制寄存器 `0x4FE0 MIBCCR`、`0x4FE4 AECCR`、
  `0x4FE8 AEMIB_HF_STS`、`0x4FF0 MIBHF_INT_EN`、`0x4FF4 MIBHF_INT_STS`。
  与上游 DSA `mt7530.h` 的 `MT7530_PORT_MIB_*`（41 个偏移宏 + `MT7530_PORT_MIB_COUNTER`
  基址宏）和 MTK `mt753x_regs.h` 的 `STATS_*`（41 个）逐一对应。
- **含义**：C3 的「加 4 项」是**最小**动作；完整补齐应按 41 项设计，并对齐冻结
  `switch_stat_names[]`（124 项固定表）的索引。仍成立：`tx byte`(29) 被
  `switch_port_get_stats64()` 当 `tx_dropped` 用的约束不变。

### 8.3 `0x2020–0x2030` 的「盲写」实为 PPBV1/PPBV2/BSR/STAG01–67

- **原文 §3.2 表行**：「每端口 5 寄存器 \| `0x2020`、`0x2024`、`0x2028`、`0x202C`、
  `0x2030` \| 直接写 5 个 32 位值 \| **否**（我方只有 0x2000/04/0c/10/14）」；
  以及 §4.3 的「`0x2020..0x2030`（5 个连续寄存器）」「这 20 个寄存器我方一个都没实现」。
- **更新**：按手册 §2.7.2（PDF 66–68 页），每端口 ARL 块 `0x2000 + port*0x100` 的
  布局是：`+0x00 SSC`、`+0x04 PCR`、`+0x08 PIC`、`+0x0c PSC`、`+0x10 PVC`、
  `+0x14 PPBV1`、`+0x18 PPBV2`、`+0x1c BSR`、**`+0x20 STAG01`、`+0x24 STAG23`、
  `+0x28 STAG45`、`+0x2c STAG67`**、`+0x30 BSR_EXT1`、`+0x34 BSR_EXT2`、
  `+0x38 BSR_EXT3`、`+0x40 UPW`、`+0x44..+0x50 PEM1..4`。
  因此 `net` 的 `0x61da4` 写的 5 个连续寄存器（`0x2020–0x2030`）是
  **STAG 索引表 + BSR_EXT1**，不是「未知寄存器」。
- **逐位定义**（手册 PDF 77–79 页）：
  - `STAG01/23/45/67`：每个 32-bit 装两个 12-bit VLAN ID（`VID0..VID7`），
    即 8 个 STAG 索引 → VID 的映射；`31:24` 保留。
  - `BSR_EXT1`：`STRM_MODE`(31，0=包/秒 1=速率)、`STRM_BC_INC`(30)、`STRM_MC_INC`(29)、
    `STRM_UC_INC`(28)、`STRM_DROP`(27)、`STRM_PERD`(26，0=1 s 1=125 µs)、
    `STRM_UNIT`(25:24)、`STORM_1G`(23:16)、`STORM_100M`(15:8)、`STORM_10M`(7:0)。
- **PVC 的 leaky/tag 位也已权威化**（手册 PDF 73–75 页）：`STAG_VPID`(31:16)、
  `DIS_PVID`(15)、`FORCE_PVID`(14)、`BC_LKYV_EN`(13)、`PT_OPTION`(11)、
  `EG_TAG`(10:8)、`VLAN_ATTR`(7:6)、`PORT_STAG`(5)、`IPM_LKYV_EN`(4)、
  `MC_LKYV_EN`(3)、`UC_LKYV_EN`(2)、`ACC_FRM`(1:0)。
  与 MTK `mt753x_regs.h` 的 `PVC` 字段**逐位一致**（该头文件还多一个 `PT_VPM`(BIT12)，
  手册该位为 REV0 保留——这是三源之间最小的字段差异，已登记在 wp12ad §4）。
  与上游 DSA 相比：DSA 只定义了 `PORT_SPEC_TAG`/`PVC_EG_TAG`/`VLAN_ATTR`/`ACC_FRM`，
  **缺全部 leaky 位与 `STAG_VPID` 之外的 STAG 字段**。
- **含义**：C7 的「20 个寄存器一个都没实现」仍然成立，但其中 5 个
  （`0x2020–0x2030`）已**不再是黑盒**；若将来实现端口属性完整写入，这 5 个可以直接
  按手册位定义编程。仍成立：`0x6004` 在 `0x6000` 段，风险按 §4.4 处理。

### 8.4 本节新增的可直接引用的能力事实（供 C5/C7 复评用）

1. **`VTCR.FUNC` 12 个有效操作码**（手册 PDF 49 页；MTK `mt753x_regs.h` 完整枚举，
   DSA 只实现前 2 个）：
   `0=读 VLAN 项`、`1=写 VLAN 项`、`2=使 VLAN 项无效`、`3=使 VLAN 项有效`、
   `4=读 ACL 项`、`5=写 ACL 项`、`6=读 trTCM Meter 表`、`7=写 trTCM Meter 表`、
   `8=读 ACL Mask 项`、`9=写 ACL Mask 项`、`10=读 ACL Rule Control 项`、
   `11=写 ACL Rule Control 项`、`12=读 ACL Rate Control 项`、`13=写 ACL Rate Control 项`
   （14/15 保留）。
   索引范围：VLAN ID `0x0–0x1F`（16）、ACL 表 `0x0–0xFF`（256）、ACL mask `0x0–0x7F`（128）。
2. **ERLCR 位置已权威确认**：`0x1040 + port*0x100`（Scheduler 块 `0x1000–0x10ff`），
   `GERLCR = 0x10e0`。手册 PDF 199–200 页给出逐位定义：
   `EGC_RATE_CIR_15_0`(31:16) + `EGC_RATE_CIR_16`(12) 组成 17-bit CIR；
   `EG_RATE_LIMIT_EN`(15)、`EGC_TB_EN`(14)（0=漏桶 1=令牌桶）、
   `EXP/EGC_TB_T`(11:8)、`MAN/EGC_TB_CBS`(7:0)。
   与 DSA `ERLCR_*` 宏一致；MTK `mt753x_regs.h` **不定义 ERLCR**（见 wp12ad §3）。
3. **MIB 41 个具名端口计数器**（见 8.2）。
4. **ACL Rule/Rule Control/Rate 三张表的字段布局**（见 8.1）。

### 8.5 未改变的事项（明确保留）

- `+0x1a0`/`+0x1a8` 仍 dead、仍需 S-1 才能分派（§6.1 原样）。
- `fdb_set` 的 add/del 区分仍缺、仍需 S-1（§4.1 原样）。
- ACL/QoS 仍无 6.18 switchdev 对象类型，`+0x198 ioctl` 仍是唯一通路（§6.1 原样）。
- `0x6020` 的挂死结论与 `gsw_valid_off()` 的拒绝规则**完全不变**
  （命名更正见 `wp12z` §10；本节不重复）。
- 红线 1（未做单次写探针前不得整段读写 `0x6000–0x60ff`）**不变**；本次更正
  只说明 `0x6000–0x61ff` 是 Port 6 SGMII 块，不构成对 EN7581 上该块存在的任何主张。

*（F5 证据更新完）*
