# wp12aa — PONWRT（OpenWrt airoha/an7581）交换机硬件卸载能力基线

- 日期：2026-12-03
- 角色：Agent C（只读研究波次；不构建、不上板、不做 git 操作）
- 目的：给出 PONWRT 在本 SoC（Airoha EN7581 / AN7581）上提供的交换机硬件卸载能力的权威清单，作为后续 workload 计划的能力基线
- 服务器访问：`ssh -F C:/Users/hwb/.ssh/config ax3lab`（R-07）
- 本文件为**中文交付物**；TSV 见同目录 `wp12aa_capability_list.tsv`

---

## 0. 结论摘要表

| 项 | 结论 |
|---|---|
| 基线内核树路径 | `/home/free/xg-040g-md/src/ponwrt/build_dir/target-aarch64_cortex-a53_musl/linux-airoha_an7581/linux-6.18.60/`（已确认存在，内核 6.18.60） |
| 目标源码树 | `/home/free/xg-040g-md/src/ponwrt/target/linux/airoha/`（`patches-6.18/`、`dts/`、`an7581/config-6.18`） |
| 交换机驱动模型 | 标准 Linux **DSA**（`CONFIG_NET_DSA=y`），芯片驱动 `drivers/net/dsa/mt7530*.c`（MMIO 变体），tagger `DSA_TAG_PROTO_MTK` |
| EN7581 支持方式 | `airoha,en7581-switch` compatible + `ID_EN7581` 芯片表项（`mt753x_table[ID_EN7581]`），`mt7530-mmio.c` 平台驱动 probe |
| 交换机寄存器窗口 | DTS：`switch@1fb58000`，`reg = <0 0x1fb58000 0 0x8000>`（32 KiB MMIO，regmap 16-bit reg / 32-bit val / stride 4） |
| CPU 口 | 交换机 port 6，`ethernet = <&gdm1>`，`phy-mode = "internal"`，fixed-link 10Gbps，MTK 4 字节 special tag（`MT753X_CPORT_SPTAG_CFG` 使能） |
| XG-040G-MD 板级端口 | `gsw_port2/3/4` = lan2/lan3/lan4（internal PHY，PHY 地址 10/11/12），port 1 在本板 DTS 中未启用；lan1 = `gdm4`（EN8811 2.5G PHY，**不经交换机**） |
| 已盘点的能力条目 | **22 项核心能力**（C01–C22，含 6 项显式缺口 C11/C13/C14/C16 + 2 项部分限制 C10/C18）+ **3 项补充能力**（C23 EEE/LPI、C24 PHY/MDIO、C25 GPIO/LED）= TSV 共 **25 行** |
| 头号意外（PONWRT 有、我们后端无） | ① **每端口 egress TBF 整形**（`port_setup_tc` / `TC_SETUP_QDISC_TBF` → `MT753X_ERLCR_P`），我们 `en7581_switch_type` 无对应槽；② **入口 policer**（DSA 核心支持 `port_policer_add`，但 mt7530 未实现 → 见缺口）；③ **FDB dump 到用户态**（`port_fdb_dump` 遍历 2048 条 ATU）我们 `fdb_get` 仅有单条读取 |
| 头号意外（我们有、PONWRT DSA 无） | ① 我们的 `switch_type` ABI 提供 **mirror 槽**（`set_mirror`/`set_mirror_port`，虽当前置 NULL）与 **MDB 容器**（`mdb_set`/`mdb_update`）；DSA mt7530 的 mirror 仅支持单监视口且 MDB 是 FDB 复用；② 我们的 `port_flush(vid)` 是 per-VID 直调，DSA 侧 `port_fast_age`/`port_vlan_fast_age` **未实现**（mt7530 无 `port_fast_age`） |
| 文档路径 | `/home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod/realdevice_merge/staging/wp12/switch/wp12aa_ponwrt_offload_baseline.md` |
| TSV 路径 | `/home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod/realdevice_merge/staging/wp12/switch/wp12aa_capability_list.tsv` |
| SHA256SUMS | 同目录 `SHA256SUMS.wp12aa`（本文件 + TSV + 全部引用源文件） |

---

## 1. 能力清单表

说明：
- “PONWRT 实现”列给出 `文件:行` 与 `dsa_switch_ops` 成员名。行号基于基线树当前构建态（含 PONWRT 本地 patch）。
- **基线树中 `drivers/net/dsa/mt7530.c` 与 pristine `.orig` 的差异只有两处**（`diff -u mt7530.c.orig mt7530.c` 仅 18 行）：① `mt753x_conduit_state_change()` 中补入 `ID_EN7581`/`ID_AN7583`（来自 `patches-6.18/999-mt7530-trap-frames-to-conduit.patch`，作者 Tao Gong，尚未并入上游 mainline，仅由 PONWRT 携带）；② 文件末尾 `#include "mt7530-ffsw.c"`（PONWRT 的 ffsw 替代品，见 §4）。因此除这两点外，下表全部能力均为**上游 Linux DSA mt7530 驱动**能力，PONWRT 未作语义改动。
- 另有两条 **OpenWrt 通用 backport**（`generic/backport-6.18/721-01`/`721-02`，上游排队补丁，非 PONWRT 自研）也已并入 `.orig` 与当前文件：`mt7530_vlan_cmd()`/`mt7530_setup_vlan0()` 重构与 `ds->untag_vlan_aware_bridge_pvid = true`。它们只影响 VLAN 语义细节（VID 0 保护、VLAN 感知 PVID 去标签），不改变能力清单。
- 寄存器常量均定义在 `drivers/net/dsa/mt7530.h`。

| # | 能力 | PONWRT 实现（文件:行 / dsa_switch_ops 成员） | 寄存器窗口 / 关键常量 | EN7581 支持证据 | 置信度 |
|---|---|---|---|---|---|
| 1 | **Bridge VLAN filtering（VLAN 感知）** | `mt7530.c:1880 mt7530_port_vlan_filtering()`（`.port_vlan_filtering`，ops 表 `mt7530.c:3398`）；辅助 `mt7530_port_set_vlan_aware()` `:1696`、`mt7530_port_set_vlan_unaware()` `:1652` | `MT7530_PCR_P(x)`（+0x2004+0x100·x）`PCR_PORT_VLAN_MASK`；`MT7530_PVC_P(x)`（+0x2010+0x100·x）`VLAN_ATTR_MASK`/`PVC_EG_TAG_MASK`/`ACC_FRM_MASK`；`MT7530_PPBV1_P(x)` | DTS `airoha,en7581-switch`；`ID_EN7581` 走 `mt7988_setup→mt7531_setup_common`（`:2618`，含 `untag_vlan_aware_bridge_pvid=true`）；板级 `&switch { status="okay" }` | 源码证实 |
| 2 | **PVID** | `mt7530.c:1984 mt7530_port_vlan_add()`（`.port_vlan_add`，`:3399`）中 `pvid` 分支 `:2007-2030`；`mt7530_port_vlan_del()` `:2038`（`:3400`） | `MT7530_PPBV1_P(x)` + `G0_PORT_VID(vid)`/`G0_PORT_VID_MASK`；`MT7530_PVC_P(x)` `ACC_FRM_MASK` | 同上；`mt7531_setup_common` 对所有用户口写 `G0_PORT_VID_DEF`（`:2660-2663`） | 源码证实 |
| 3 | **Untagged / tagged 成员与出口标记** | `mt7530.c:1901 mt7530_hw_vlan_add()`（`entry->untagged` → `MT7530_VLAN_EGRESS_UNTAG`，CPU 口 → `MT7530_VLAN_EGRESS_STACK`）；`mt7530.c:1936 mt7530_hw_vlan_del()` | `MT7530_VAWD1`（+0x94）`VTAG_EN`/`PORT_MEM(x)`/`FID(x)`/`VLAN_VALID`；`MT7530_VAWD2`（+0x98）`ETAG_CTRL_P(p,x)`；`MT7530_VTCR`（+0x90）`VTCR_BUSY`/`VTCR_FUNC` | 同上 | 源码证实 |
| 4 | **FDB add / del（静态表项）** | `mt7530.c:1756 mt7530_port_fdb_add()`（`.port_fdb_add`，`:3393`）；`:1773 mt7530_port_fdb_del()`（`:3394`）；底层 `mt7530_fdb_write()` `:299`、`mt7530_fdb_cmd()` `:241` | `MT7530_ATA1/2`（+0x74/0x78）、`MT7530_ATWD`（+0x7c）、`MT7530_ATC`（+0x80）`ATC_BUSY`/`ATC_MAT_MACTAB`；`STATIC_ENT=3`/`STATIC_EMP=0` | 同上；`MT7530_NUM_FDB_RECORDS 2048`（`mt7530.h:11`） | 源码证实 |
| 5 | **FDB dump（硬件 ATU 遍历）** | `mt7530.c:1790 mt7530_port_fdb_dump()`（`.port_fdb_dump`，`:3395`）— `MT7530_FDB_START`/`MT7530_FDB_NEXT` 遍历，`ATC_SRCH_HIT` 判定，上限 2048 条 | `MT7530_ATC` `ATC_SRCH_HIT`/`ATC_SRCH_END`；`MT7530_ATRD`（+0x8C）`PORT_MAP`/`AGE_TIMER`/`ENT_STATUS`；`MT7530_TSRA1/2`（+0x84/0x88） | 同上 | 源码证实 |
| 6 | **MDB add / del（组播表项，复用 ATU）** | `mt7530.c:1825 mt7530_port_mdb_add()`（`.port_mdb_add`，`:3396`）；`:1852 mt7530_port_mdb_del()`（`:3397`）；实现方式=读回 `MT7530_ATRD` 的 `PORT_MAP` 再 OR/AND 端口位 | 同 FDB：`MT7530_ATA1/2`、`ATWD`、`ATC`、`ATRD` | 同上 | 源码证实 |
| 7 | **STP 状态（每端口每 FID）** | `mt7530.c:1462 mt7530_stp_state_set()`（`.port_stp_state_set`，`:3388`）；`:1486` 写 `FID_PST(FID_BRIDGED, state)` | `MT7530_SSP_P(x)`（+0x2000+0x100·x）`FID_PST_MASK`；`enum mt7530_stp_state`（`mt7530.h:274-280`） | 同上 | 源码证实 |
| 8 | **Port matrix（端口转发矩阵）** | `mt7530.c:1490 mt7530_update_port_member()`（bridge join/leave 与 `BR_ISOLATED` 时重算）；`:1589 mt7530_port_bridge_join()`（`.port_bridge_join`，`:3391`）；`:1736 mt7530_port_bridge_leave()`（`.port_bridge_leave`，`:3392`） | `MT7530_PCR_P(x)` `PCR_MATRIX(x)`/`PCR_MATRIX_MASK`/`PCR_MATRIX_CLR`；`:1600`/`:1749` 写 `PCR_PORT_VLAN_MASK`（FALLBACK/MATRIX 模式） | 同上 | 源码证实 |
| 9 | **Port isolation（`BR_ISOLATED`）** | `mt7530.c:1552 mt7530_port_bridge_flags()`（`.port_bridge_flags`，`:3390`）中 `BR_ISOLATED` 分支 `:1574-1583` → `mt7530_update_port_member()`；前置校验 `mt7530_port_pre_bridge_flags()` `:1540`（`.port_pre_bridge_flags`，`:3389`） | 逻辑隔离（不写额外寄存器）：通过 `PCR_MATRIX` 中互相剔除隔离端口实现 | 同上 | 源码证实 |
| 10 | **Mirror（端口镜像）** | `mt7530.c:2076 mt753x_port_mirror_add()`（`.port_mirror_add`，`:3401`）；`:2114 mt753x_port_mirror_del()`（`:3402`）。**仅一个 monitor 端口**（`:2090-2094` 检查 `-EEXIST`） | `MT753X_MIRROR_REG(id)`→ EN7581 用 `MT7531_CFC`（+0x4）`MT7531_MIRROR_EN`/`MT7531_MIRROR_PORT_MASK`；每端口 `MT7530_PCR_P(x)` `PORT_RX_MIR`(bit8)/`PORT_TX_MIR`(bit9) | 同上；`mt7531_setup_common` 写 `MT753X_AGC LOCAL_EN`（`:2672`）允许本地口被监视 | 源码证实 |
| 11 | **Ingress policing（入口限速）** | **未实现**：`mt753x_tc_setup_qdisc_tbf()` `mt7530.c:3298` 只做 egress TBF；ops 表无 `.port_policer_add`/`.port_policer_del`（已逐项 grep 确认=0）。DSA 核心在 `net/dsa/user.c:1485` 检测到 NULL 即返回 `-EOPNOTSUPP`（“Policing offload not implemented”） | —（无寄存器被编程） | 不适用 | 源码证实（缺口） |
| 12 | **Egress shaping（出口整形 / TBF）** | `mt7530.c:3298 mt753x_tc_setup_qdisc_tbf()`（经 `.port_setup_tc` `:3407` → `mt753x_setup_tc()` `:3334`，仅 `TC_SETUP_QDISC_TBF`） | `MT753X_ERLCR_P(x)`（+0x1040+0x100·x）`ERLCR_CIR_MASK`/`ERLCR_EN_MASK`/`ERLCR_EXP_MASK`/`ERLCR_TBF_MODE_MASK`/`ERLCR_MANT_MASK`；全局 `MT753X_GERLCR`（+0x10e0）`EGR_BC_MASK` | 同上（芯片表 `ID_EN7581` 与其它 ID 共用同一 ops 表，未见 EN7581 特判） | 源码证实 |
| 13 | **VLAN translation（VLAN 转换）** | **未实现**：`mt7530.h:341` 有 `STAG_VPID` 常量但 `mt7530.c` 中引用次数=0；无 `.port_vlan_protocol`、无 `vlan_msti_set`、无每端口 VLAN 转换寄存器编程 | —（`STAG_VPID` 定义但未使用） | 不适用 | 源码证实（缺口，常量定义≠能力） |
| 14 | **QoS 映射（PCP/DSCP→队列）** | **未实现**：`PORT_PRI(x)` 常量在 `mt7530.c` 引用次数=0；无 `.port_get_default_prio`/`.port_set_default_prio`/`.port_add_dscp_prio`/`.port_set_apptrust` 等 DCB 成员 | —（`mt7530.h:305` `PORT_PRI` 定义但未使用） | 不适用 | 源码证实（缺口） |
| 15 | **Learning / ageing（学习与老化）** | 学习：`mt7530.c:1558-1560` `BR_LEARNING` → `MT7530_PSC_P(x)` `SA_DIS`；老化：`mt7530.c:999 mt7530_set_ageing_time()`（`.set_ageing_time`，`:3383`）写 `MT7530_AAC` `AGE_CNT`/`AGE_UNIT`；`ds->ageing_time_min=2s`、`max=(255+1)*(4095+1)s`（`:2626-2627`） | `MT7530_PSC_P(x)`（+0x200c+0x100·x）`SA_DIS`(bit4)；`MT7530_AAC`（+0xa0）`AGE_CNT_MASK`/`AGE_UNIT_MASK`/`AGE_DIS` | 同上 | 源码证实 |
| 16 | **LAG / trunk（链路聚合）** | **未实现**：ops 表无 `.port_lag_join`/`.port_lag_leave`/`.port_lag_change`/`.crosschip_lag_*`/`.lag_fdb_add`/`.lag_fdb_del`（逐项 grep=0）。DSA 核心 `net/dsa/switch.c:566-575` 回落 `-EOPNOTSUPP`，`net/dsa/user.c:3021-3029` 把 `-EOPNOTSUPP` 软化为 `err=0`（即 LAG 可建但**不卸载**） | —（无寄存器） | 不适用 | 源码证实（缺口） |
| 17 | **RMON / MIB 统计** | `mt7530.c:850 mt7530_get_rmon_stats()`（`.get_rmon_stats`，`:3380`）；`:785 get_eth_mac_stats`；`:986 get_eth_ctrl_stats`；`:966 get_stats64`（`.get_stats64`，`:3382`）；`:761 get_ethtool_stats`；`:777 get_sset_count`；MIB 名表 `mt7530_mib[]` `:37-49`（9 项） | `MT7530_PORT_MIB_COUNTER(x)`（+0x4000+0x100·x）各偏移：`TX_DROP 0x00`…`RX_ARL_DROP 0xb8`；`MT7530_MIB_CCR`（+0x4fe0）`CCR_MIB_ENABLE`/`CCR_MIB_FLUSH` | 同上 | 源码证实 |
| 18 | **MTU** | `mt7530.c:1416 mt7530_port_change_mtu()`（`.port_change_mtu`，`:3386`）— 仅 CPU 口生效（`:1426-1427`，全局 RX 长度寄存器）；`mt7530_port_max_mtu()` `:1456`（`.port_max_mtu`，`:3387`）返回 `MT7530_MAX_MTU`（=15K−头−FCS−MTK tag，`mt7530.h:15`） | `MT7530_GMACCR`（+0x30e0）`MAX_RX_PKT_LEN_MASK`/`MAX_RX_JUMBO(x)`；`mt7530_mii_read/write()` 走 regmap | 同上 | 源码证实 |
| 19 | **CPU 口处理（trap / flooding / special tag）** | `mt7530.c:1323 mt753x_cpu_port_enable()`；`:1283 mt753x_trap_frames()`（BPDU/PAE、01-80-C2 保留 MAC 上送 CPU）；`:3265 mt753x_conduit_state_change()`（`.conduit_state_change`，`:3406`，EN7581 由 patch 999 使能）；`:2674-2676` EN7581/AN7583 写 `MT753X_CPORT_SPTAG_CFG` | `MT7530_PVC_P(cpu)` `PORT_SPEC_TAG`(bit5)；`MT753X_MFC`（+0x10）`BC_FFP`/`UNM_FFP`/`UNU_FFP`/`MT7530_CPU_EN`/`MT7530_CPU_PORT`；`MT7531_CFC` `MT7531_CPU_PMAP`；`MT753X_BPC`（+0x24）/`MT753X_RGAC1`（+0x28）/`MT753X_RGAC2`（+0x2c）；`MT753X_CPORT_SPTAG_CFG`（+0x7c10）`CPORT_SW2FE_STAG_EN`/`CPORT_FE2SW_STAG_EN` | DTS port@6 `ethernet=<&gdm1>`；`airoha_eth.c` 侧 `airoha_metadata_dst_alloc()`（:4421）为每个 GDM 端口预建 `dsa_meta[]`，RX 用 `QDMA_ETH_RXMSG_SPTAG` 取源端口（:1104-1111），TX 用 `airoha_get_dsa_tag()`（:2805）把 MTK tag 移入 DMA 描述符 | 源码证实 |
| 20 | **DSA tagging（MTK 4 字节 special tag）** | `mt7530.c:2137 mtk_get_tag_protocol()`（`.get_tag_protocol`，`:3372`）返回 `DSA_TAG_PROTO_MTK`；tagger 实现 `net/dsa/tag_mtk.c`（`mtk_tag_xmit()`/`mtk_tag_rcv()`）；`.preferred_default_local_cpu_port` → port 6（`:358`，`:3375`） | `MTK_HDR_LEN 4`；`MTK_HDR_XMIT_UNTAGGED/TAGGED_TPID_8100/88A8`；`MTK_HDR_XMIT_DP_BIT_MASK`；`MTK_HDR_XMIT_SA_DIS`；`MTK_HDR_RECV_SOURCE_PORT_MASK` | `CONFIG_NET_DSA_TAG_MTK=y`；`airoha_get_dsa_tag()` 明确校验 `dev->dsa_ptr->tag_ops->proto != DSA_TAG_PROTO_MTK` 即返回 0（`airoha_eth.c.orig:2559-2562`） | 源码证实 |
| 21 | **Port enable / disable** | `mt7530.c:1355 mt7530_port_enable()`（`.port_enable`，`:3384`）；`:1390 mt7530_port_disable()`（`.port_disable`，`:3385`） | `MT7530_PCR_P(x)` `PCR_MATRIX_MASK`；`MT753X_MTRAP`（+0x7804）`MT7530_P5_DIS`/`MT7530_P6_DIS`（仅 MT7530/MT7621 生效，`:1378`） | 同上 | 源码证实 |
| 22 | **桥端口 flags（learning/flood/mcast_flood/bcast_flood/isolated）** | `mt7530.c:1540 mt7530_port_pre_bridge_flags()` + `:1552 mt7530_port_bridge_flags()` | `MT7530_PSC_P(x)` `SA_DIS`；`MT753X_MFC` `UNU_FFP`/`UNM_FFP`/`BC_FFP`；`BR_ISOLATED` → `PCR_MATRIX` | 同上 | 源码证实 |

补充能力 C23–C25（TSV 中单列；不计入核心 22 项）：
- **E EE / LPI**：`.support_eee = dsa_supports_eee`、`.set_mac_eee = mt753x_set_mac_eee`（`mt7530.c:3404-3405`），LPI 能力在 `mt753x_phylink_get_caps()` `:3106` 按 `MAC_100FD|MAC_1000FD` 设置。
- **PHY 访问**：C22/C45 经 `MT7531_PHY_IAC`（+0x701c，`mt7531_ind_c22_phy_read/write` `:632`/`:666`）；MDIO bus 由 `mt7530_setup_mdio()` `:2353` 注册。
- **GPIO / LED**：`mt7530_setup_gpio()` `:2222`（仅 `CONFIG_GPIOLIB`，`MT7530_LED_*` 0x7d00 段）。
- **`assisted_learning_on_cpu_port` / `mtu_enforcement_ingress` / `untag_vlan_aware_bridge_pvid`**：`mt7530.c:2623-2625`（`mt7531_setup_common`）三开关置真，这是 CPU 口辅助学习、入口 MTU 强制、VLAN 感知 PVID 去标签的关键 DSA 语义。

---

## 2. 每个能力的 dsa_switch_ops 回调与 switchdev/bridge 调用链

通用调用链骨架（Linux 6.18.60 本树）：

```
用户态 (bridge vlan / bridge fdb / bridge mdb / ip link / tc)
  └─ net/bridge/br_*.c
       └─ switchdev_port_obj_add()/switchdev_port_attr_set()/call_switchdev_notifiers()
            └─ net/switchdev/switchdev.c  (switchdev_deferred / notifier)
                 └─ DSA 注册的 switchdev notifier:
                      net/dsa/user.c  dsa_user_switchdev_event()/dsa_user_switchdev_blocking_event()
                        ├─ dsa_user_port_obj_add()   (user.c:754)
                        │    ├─ SWITCHDEV_OBJ_ID_PORT_VLAN → dsa_port_vlan_add()  (port.c:1322)
                        │    │     └─ DSA_NOTIFIER_VLAN_ADD → net/dsa/switch.c:699/728 → ds->ops->port_vlan_add()
                        │    ├─ SWITCHDEV_OBJ_ID_PORT_MDB  → dsa_port_mdb_add()   (port.c:1198)
                        │    │     └─ DSA_NOTIFIER_MDB_ADD  → switch.c:169/191 → ds->ops->port_mdb_add()
                        │    └─ SWITCHDEV_OBJ_ID_HOST_MDB → dsa_port_bridge_host_mdb_add() (port.c:1258)
                        ├─ dsa_user_port_attr_set()  (user.c:587)
                        │    ├─ SWITCHDEV_ATTR_ID_PORT_STP_STATE       → dsa_port_set_state() (port.c:131)
                        │    │     └─ ds->ops->port_stp_state_set()
                        │    ├─ SWITCHDEV_ATTR_ID_PORT_BRIDGE_FLAGS    → dsa_port_bridge_flags() (port.c:935)
                        │    │     └─ ds->ops->port_bridge_flags()
                        │    ├─ SWITCHDEV_ATTR_ID_PORT_PRE_BRIDGE_FLAGS→ dsa_port_pre_bridge_flags() (port.c:923)
                        │    │     └─ ds->ops->port_pre_bridge_flags()
                        │    ├─ SWITCHDEV_ATTR_ID_BRIDGE_VLAN_FILTERING → dsa_port_vlan_filtering() (port.c:799)
                        │    │     └─ ds->ops->port_vlan_filtering()
                        │    ├─ SWITCHDEV_ATTR_ID_BRIDGE_AGEING_TIME   → dsa_port_ageing_time() (port.c:894)
                        │    │     └─ DSA_NOTIFIER_AGEING_TIME → switch.c:35-50 → ds->ops->set_ageing_time()
                        │    └─ SWITCHDEV_ATTR_ID_BRIDGE_MC_DISABLED   → ds->ops->port_bridge_mcast_snooping (mt7530 无)
                        └─ SWITCHDEV_FDB_ADD_TO_DEVICE / DEL_TO_DEVICE → net/dsa/user.c:3827 工作队列
                             └─ dsa_port_fdb_add() (port.c:995) → DSA_NOTIFIER_FDB_ADD → switch.c:268/289 → ds->ops->port_fdb_add()
```

逐能力链（压缩写法 `bridge 源 → … → 驱动回调`）：

| # | 能力 | 调用链 |
|---|---|---|
| 1 | VLAN filtering | `br_vlan.c:894/1256` `SWITCHDEV_ATTR_ID_BRIDGE_VLAN_FILTERING` → `br_switchdev.c:117 switchdev_port_attr_set()` → `dsa_user_port_attr_set()`（`user.c:610`）→ `dsa_port_vlan_filtering()`（`port.c:799`，`:823`）→ **`mt7530_port_vlan_filtering()`** |
| 2 | PVID | `br_vlan.c:112/323/738/1325 br_switchdev_port_vlan_add()` → `switchdev_port_obj_add()` → `dsa_user_port_obj_add()`（`user.c:777`）→ `dsa_port_vlan_add()`（`port.c:1322`）→ `switch.c:699/728` → **`mt7530_port_vlan_add()`**（`pvid` 标志分支） |
| 3 | Untagged | 同 #2，`vlan->flags & BRIDGE_VLAN_INFO_UNTAGGED` 在 **`mt7530_hw_vlan_add()`** 内决定 `VAWD2` 的 `ETAG_CTRL_P` |
| 4 | FDB add/del | `br_fdb.c:186/1030 br_switchdev_fdb_notify()`（`br_switchdev.c:201`）→ `SWITCHDEV_FDB_ADD/DEL_TO_DEVICE` → `dsa_user_switchdev_event()`→ 工作队列（`user.c:3827`）→ `dsa_port_fdb_add()`（`port.c:995`）/`dsa_port_fdb_del()`（`:1018`）→ `switch.c:268/289/318/338` → **`mt7530_port_fdb_add()`/`_del()`** |
| 5 | FDB dump | `ndo_fdb_dump`（`user.c:2611`）→ `dsa_user_fdb_dump()`（`user.c:520/574`）→ `dsa_port_fdb_dump()`（`port.c:1187`，`:1195`）→ **`mt7530_port_fdb_dump()`** |
| 6 | MDB add/del | `br_mdb.c:532 br_switchdev_mdb_notify()` → `SWITCHDEV_OBJ_ID_PORT_MDB` → `dsa_user_port_obj_add()`（`user.c:765`）→ `dsa_port_mdb_add()`（`port.c:1198`）→ `switch.c:169/191` → **`mt7530_port_mdb_add()`/`_del()`**。注意：`HOST_MDB` 走 `dsa_port_bridge_host_mdb_add()`（`port.c:1258`）→ 最终仍映射到 CPU 口 FDB |
| 7 | STP | `br_stp.c:29 br_set_state()` → `:33 SWITCHDEV_ATTR_ID_PORT_STP_STATE` → `switchdev_port_attr_set()` → `dsa_user_port_attr_set()`（`user.c:598`）→ `dsa_port_set_state()`（`port.c:131`，`:139`）→ **`mt7530_stp_state_set()`** |
| 8 | Port matrix | `net/bridge/br_if.c` 端口 join/leave → `dsa_port_bridge_join()`（`port.c:487`）→ `DSA_NOTIFIER_BRIDGE_JOIN` → `switch.c:91` → **`mt7530_port_bridge_join()`** → `mt7530_update_port_member()` 重写各口 `PCR_MATRIX`；leave 反向 `port.c:560` → **`mt7530_port_bridge_leave()`** |
| 9 | Port isolation | `br_switchdev.c:81 br_switchdev_set_port_flag()`（`BR_PORT_FLAGS_HW_OFFLOAD` 含 `BR_ISOLATED`，`br_switchdev.c:77`）→ `SWITCHDEV_ATTR_ID_PORT_BRIDGE_FLAGS` → `dsa_user_port_attr_set()`（`user.c:651`）→ `dsa_port_bridge_flags()`（`port.c:935`）→ **`mt7530_port_bridge_flags()`**（`BR_ISOLATED` 分支） |
| 10 | Mirror | `tc ... mirred` → `dsa_user_add_cls_matchall_mirred()`（`user.c:1392`）→ `ds->ops->port_mirror_add`（`user.c:1460`）→ **`mt753x_port_mirror_add()`** |
| 11 | Ingress policing | `tc ... police` → `dsa_user_add_cls_matchall_police()`（`user.c:1471`）→ `user.c:1485` 检查 `ds->ops->port_policer_add` == NULL → **`-EOPNOTSUPP`**（“Policing offload not implemented”） |
| 12 | Egress shaping | `tc qdisc add dev <port> root tbf` → `net/sched/sch_tbf.c:142 tbf_offload_change()` → `:160 ndo_setup_tc(TC_SETUP_QDISC_TBF)` → `dsa_user_setup_tc()`（`user.c:1750`）→ `user.c:1767 ds->ops->port_setup_tc` → **`mt753x_setup_tc()` → `mt753x_tc_setup_qdisc_tbf()`** |
| 13 | VLAN translation | 无实现；`dsa_user_port_attr_set()` 的 `SWITCHDEV_ATTR_ID_BRIDGE_VLAN_PROTOCOL`（`user.c:617`）→ `dsa_port_vlan_protocol()` 需要 `.port_vlan_protocol`（mt7530 无）→ `-EOPNOTSUPP` |
| 14 | QoS 映射 | 无实现；`dsa_user_port_attr_set()` 无 DCB 分支（`user.c:587-668` 全表已核），DCB 需 `port_get_default_prio` 等（mt7530 全 0） |
| 15 | Learning/ageing | 学习：同 #9 的 `BR_LEARNING` → **`mt7530_port_bridge_flags()`**（`:1558`）。老化：`br_stp.c:609 SWITCHDEV_ATTR_ID_BRIDGE_AGEING_TIME` → `dsa_user_port_attr_set()`（`user.c:632`）→ `dsa_port_ageing_time()`（`port.c:894`）→ `DSA_NOTIFIER_AGEING_TIME` → `switch.c:35` → **`mt7530_set_ageing_time()`** |
| 16 | LAG | `ip link add bond0 type bond` + enslave → `dsa_user_changeupper`（`user.c:3021`）→ `dsa_port_lag_join()`（`port.c:657`）→ `DSA_NOTIFIER_LAG_JOIN` → `switch.c:563` 检查 `.port_lag_join`==NULL → `-EOPNOTSUPP` → `user.c:3024-3027` 软化为 `err=0`（**建组成功但数据面不卸载**） |
| 17 | RMON/MIB | 纯 ethtool 路径：`ethtool -S <port>` → `dsa_user_get_ethtool_stats` → `ds->ops->get_ethtool_stats` → **`mt7530_get_ethtool_stats()`**（间接 `mt7530_read_port_stats()` `:746`） |
| 18 | MTU | `ip link set <port> mtu N` → `dsa_user_change_mtu()`（`user.c:2134/2185`）→ `dsa_port_mtu_change()`（`port.c:985`）→ `DSA_NOTIFIER_MTU` → `switch.c:61-73` → **`mt7530_port_change_mtu()`**（仅 CPU 口真正写 `MT7530_GMACCR`） |
| 19 | CPU 口 | `dsa_switch_setup()` → `mt753x_setup()`（`mt7530.c:3207`）→ `priv->info->sw_setup()` = `mt7988_setup()`（`:3345`）→ `mt7531_setup_common()`（`:2618`）→ `mt753x_cpu_port_enable()`（`:1323`）；运行期 conduit 上下线 → `dsa_switch_conduit_state_change()` → **`mt753x_conduit_state_change()`**（`:3265`，EN7581 经 patch 999 才写 `MFC` CPU 位） |
| 20 | DSA tagging | `dsa_switch_setup()` 读 `.get_tag_protocol` → `mtk_get_tag_protocol()`；TX：`dev_queue_xmit` → tagger `mtk_tag_xmit()`（`tag_mtk.c:21`）→ conduit `airoha_dev_xmit()` → `airoha_get_dsa_tag()`（`airoha_eth.c:2805`）；RX：QDMA → `airoha_qdma_rx()` 用 `QDMA_ETH_RXMSG_SPTAG`（`airoha_eth.c:1104-1111`）设 `skb_dst` → tagger `mtk_tag_rcv()`（`tag_mtk.c:76`） |
| 21 | Port enable/disable | `ip link set <port> up/down` → `dsa_user_open/stop` → `dsa_port_enable()`（`port.c:234`，`:220`）/`dsa_port_disable()`（`port.c:260`，`:257`）→ **`mt7530_port_enable()`/`_disable()`** |
| 22 | 桥端口 flags | 同 #9 的 `br_switchdev_set_port_flag()` 两段式（PRE 校验 → 实际 set）→ **`mt7530_port_pre_bridge_flags()`** + **`mt7530_port_bridge_flags()`** |

版本差异提示：`br_switchdev.c:77 BR_PORT_FLAGS_HW_OFFLOAD` 在 6.18.60 已含 `BR_PORT_MAB/BR_PORT_LOCKED/BR_HAIRPIN_MODE/BR_MULTICAST_TO_UNICAST`，而 mt7530 的 `port_pre_bridge_flags()`（`mt7530.c:1544-1546`）只接受 `BR_LEARNING|BR_FLOOD|BR_MCAST_FLOOD|BR_BCAST_FLOOD|BR_ISOLATED`，其余一律 `-EINVAL` —— 即 bridge 侧会把这些 flag 判为“硬件不支持”。

---

## 3. PONWRT 在本 SoC 上**不支持**的能力（基线缺口）

以下均以源码为证（逐项 grep `dsa_switch_ops` 成员为 0 或核心显式拒绝）：

| 缺口 | 证据 | 影响 |
|---|---|---|
| **Ingress policing（入口限速）** | `mt7530.c` 无 `.port_policer_add`/`.port_policer_del`；`net/dsa/user.c:1485-1489` 返回 `-EOPNOTSUPP`（“Policing offload not implemented”） | `tc filter ... action police` 无法卸载；只能纯软件 policer |
| **VLAN translation / VLAN stacking** | `mt7530.h:341 STAG_VPID` 定义但 `mt7530.c` 引用=0；无 `.port_vlan_protocol`；`mt753x_setup_tc` 只认 TBF（`mt7530.c:3334-3342`） | 无 QinQ / VLAN 转换卸载；`bridge vlan add ... tunnel_info` 不会进硬件 |
| **QoS / PCP / DSCP 映射** | `mt7530.h:305 PORT_PRI(x)` 引用=0；无 `.port_get_default_prio`/`.port_set_default_prio`/`.port_add_dscp_prio`/`.port_del_dscp_prio`/`.port_set_apptrust`/`.port_get_apptrust` | 无 DCB / 优先级重映射；802.1p 仅能靠 VLAN tag 原样透传 |
| **LAG / trunk 硬件聚合** | 无 `.port_lag_join`/`.port_lag_leave`/`.port_lag_change`/`.crosschip_lag_*`/`.lag_fdb_add`/`.lag_fdb_del`；`net/dsa/switch.c:566` `-EOPNOTSUPP`，`user.c:3024` 软化为成功 | bond/team 可创建但**流量不聚合**，全部走软件 bonding（单口速率） |
| **HSR / MRP / PTP / 1588** | 无 `.port_hsr_join`/`.port_hsr_leave`/`.port_mrp_*`/`.port_hwtstamp_*`/`.port_txtstamp`/`.port_rxtstamp`/`.get_ts_info` | 无硬件冗余环、无硬件时间戳 |
| **per-VLAN / per-port fast-age** | 无 `.port_fast_age`、无 `.port_vlan_fast_age`（`mt7530.c` 全文 grep=0）；`net/dsa/port.c:59-60` 在 NULL 时直接 return，仅 `dsa_port_notify_bridge_fdb_flush()` 做软件通告 | STP 收敛时硬件 ATU 不会按端口/按 VLAN 快速老化；`vlan_msti_set`/`port_mst_state_set` 缺失 ⇒ **MSTP 不可用**（`port.c:477-485 dsa_port_supports_mst()` 要求 4 个回调齐全，`port.c:498` 直接 `-EOPNOTSUPP`） |
| **端口镜像多目标 / 跨芯片镜像** | `mt7530.c:2090-2094` 仅一个 monitor 口；`net/dsa/user.c:1446` “Cross-chip mirroring not implemented” | 只能 1 对 1 镜像 |
| **MDB dump 到用户态** | DSA 6.18.60 无 `port_mdb_dump` 回调（`include/net/dsa.h` 的 `dsa_switch_ops` 全表已导出核对，无该成员）；`net/dsa/user.c` 无 `obj_dump` 实现 | `bridge mdb show` 只能看到软件表，硬件 MDB 需私有通道（如 ffsw 的 `/proc/net/ffsw` 或我们的 `dump` 槽） |
| **每端口 MTU** | `mt7530.c:1426-1427` 仅 CPU 口写 `MT7530_GMACCR`（芯片只有全局 RX 长度寄存器） | 用户口 MTU 实际由 CPU 口统一决定，`mtu_enforcement_ingress` 在 DSA 层兜底 |
| **`BR_PORT_MAB` / `BR_PORT_LOCKED` / `BR_HAIRPIN_MODE` / `BR_MULTICAST_TO_UNICAST`** | `mt7530.c:1544-1546` 白名单只到 `BR_ISOLATED` | bridge 侧这些 flag 被判硬件不支持（`-EINVAL`） |
| **硬件 L3 / PPE offload（经 DSA 路径）** | DSA 驱动不触碰 PPE；PPE 在 `drivers/net/ethernet/airoha/airoha_ppe.c`，与 DSA 仅通过 `airoha_eth.c` 的 DSA tag/queue 映射间接协作（`airoha_eth.c:2775` 按 `netdev_uses_dsa()` 选 QoS 通道） | DSA 视角无路由/NAT 卸载；PPE 卸载是独立子系统（我们 fwdfast 的战场） |

另注（**非缺口但需注意**）：
- `mt7531_setup_common()` 的 `mt7530_fdb_cmd(MT7530_FDB_FLUSH)`（`:2680`）与 `mt7530_setup_vlan0()`（`:2685`）在 probe 时清空 ATU 并建立 VID 0 兜底表项——任何“复用 ATU”的方案必须与此共存。
- `mt753x_setup()` 会调用 `mt7530_setup_mdio()`（`:3220`）注册 MDIO bus 并 `mt7530_setup_irq()`（`:3216`），XG-040G-MD 板级 DTS 用 `interrupts = <2>/<3>/<4>` 走 PHY 链路变化中断（`an7581-nokia_xg-040g-md-common.dtsi:208-212` 等）。

---

## 4. ffsw（PONWRT 替代品）能力 vs DSA 驱动 —— **非 vendor 代码，仅作参考**

> 明确标记：`drivers/net/ffsw/` 与 `drivers/net/dsa/mt7530-ffsw.c` 是 **PONWRT 本地自研的 switch.ko 替代实现**（`ffsw_core` + `ffsw_mt7530` 后端），**不是** MikroTik/Airoha 官方代码；PONWRT 的 git 仓库中未被 track（`git ls-files | grep ffsw` 为空），仅存在于构建树。Windows 本地镜像 `E:\project\ipq_router\XG-040G-MD\ros-compat\switch\` 与服务器 `drivers/net/ffsw/` 的 `ffsw_mt7530.c`/`ffsw_abi.h`/`ffsw_switchdev.c` 等哈希一致（见 §5）。该实现已从我们的内核删除（2026-11-26，见记忆 `ffsw-removed-use-official-switch`）。

ffsw 相对 DSA 驱动的能力对照：

| 能力 | DSA mt7530 | ffsw（参考） | 差异说明 |
|---|---|---|---|
| VLAN add/del + PVID | `mt7530_port_vlan_add/del` | `mt7530_ffsw_vlan_add/del`（`mt7530-ffsw.c:99/160`）+ `mt7530_ffsw_set_pvid`（`:223`） | ffsw **额外暴露** RouterOS `default-vlan-id` sstore 镜像入口与 per-VID 引用计数；DSA 由 bridge 状态机驱动，无此概念 |
| FDB add/del | `mt7530_port_fdb_add/del` | `mt7530_ffsw_fdb_add/del`（`:449/481`）、`_fdb_add_static`（`:436`）、`_fdb_flush`（`:578`） | ffsw 区分 static/dynamic 且**不覆盖已有动态表项**（`:457-470`）；DSA 的 `port_fdb_add` 一律写 `STATIC_ENT` |
| FDB dump | `port_fdb_dump`（DSA 用户态可见） | `mt7530_ffsw_dump()`（`:610`）→ `/proc/net/ffsw` | ffsw 把整表（VLAN+ATU+寄存器快照）导到 procfs；**DSA 侧无 MDB dump**，FDB dump 有 |
| MDB add/del | `mt7530_port_mdb_add/del` | 同名封装（`:490/504`） | 等价 |
| STP | `mt7530_stp_state_set` | `mt7530_ffsw_stp_set`（`:518`） | 等价 |
| Port matrix | `mt7530_update_port_member` | `mt7530_ffsw_set_port_matrix`（`:545`） | ffsw 由 `ffsw_rebuild_matrices()` 全量重算，支持 RouterOS 的 **horizon**（`ffsw_mt7530.c:618-629`）与 `learn=`（`:421`）、`frame-types`（`:362`）——这些是 DSA 没有的 RouterOS 语义 |
| 桥端口 flags | `mt7530_port_bridge_flags` | `mt7530_ffsw_bridge_flags`（`:556`）+ `attr_set`（`ffsw_mt7530.c:879`） | ffsw 额外处理 `SYNCHRONIZE` 语义与 sstore 权威覆盖 |
| Ageing | `mt7530_set_ageing_time` | `mt7530_ffsw_set_ageing_time`（`:525`，单位 centisec） | 等价（单位换算不同） |
| 端口 enable/link | `port_enable/disable` + phylink | `mt7530_ffsw_port_enable`（`:785`）、`_link_up`（`:801`）、`_link_down`（`:809`） | ffsw 自建 netdev，绕过 DSA user port |
| MTU | `port_change_mtu`（仅 CPU 口） | `mt7530_ffsw_change_mtu`（`:817`） | 等价（同样是全局 `MT7530_GMACCR`） |
| 统计 | ethtool/rmon/stats64 | `mt7530_ffsw_get_stats64`（`:847`）、`_get_ethtool_stats`（`:586`）、`_get_strings`/`_get_sset_count` | 等价，MIB 子集不同 |
| **镜像** | `port_mirror_add/del`（1 监视口） | **无**（`ffsw_switch_ops` 无 mirror 槽；`switch.h:366-369` 的 `set_mirror`/`set_mirror_port` 在 DSA 侧存在，ffsw 未接） | DSA 有、ffsw 无 |
| **入口 policer** | **无** | **无** | 两者都缺 |
| **出口整形 TBF** | `port_setup_tc`（有） | **无** | DSA 有、ffsw 无 |
| **PPE 寄存器影子** | 无 | `ffsw_mt7530_ppe_read/write`（`:1041/1049`，Type-22 PPESwitchOps） | ffsw 为满足 RouterOS `0x89F5/0x89F8/0x89F9` 序列保存 bounded shadow；DSA 完全不管 PPE |

结论：ffsw 是“为 RouterOS 控制面量身定做”的替代实现，能力面**窄于 DSA**（无 mirror/TBF/多 VLAN 语义之外的硬件特性），但**多了 RouterOS 私有语义**（horizon、learn=、frame-types、default-vlan-id、PPE shadow）。它不构成 EN7581 硬件能力上限的证据；硬件能力上限应以 DSA 驱动源码（§1）为准。

---

## 5. 引用文件 SHA-256（自校验）

以下哈希于 2026-12-03 在服务器上以 `sha256sum` 计算；本地镜像（`E:\project\...`）与服务器不一致的文件已标注。

### 5.1 PONWRT 内核构建树（基线）

| 文件（相对 `K=/home/free/xg-040g-md/src/ponwrt/build_dir/target-aarch64_cortex-a53_musl/linux-airoha_an7581/linux-6.18.60`） | SHA-256 |
|---|---|
| `drivers/net/dsa/mt7530.c` | `0ed41416ff1aee65934c6cf04b9141fb528def119e81a4683509f3226dc6affa` |
| `drivers/net/dsa/mt7530.h` | `cebfd2d1b7f7a692143c982a29bb33e15988cefe547955e2aadedcd6d1790119` |
| `drivers/net/dsa/mt7530-mmio.c` | `b186cfbff766adf3a8bfb0e59d9efdf5ecdc5983ba778f8c3d8b2459b17982df` |
| `drivers/net/dsa/mt7530-ffsw.c` | `bfb858709243375a07b040faea1ad7bde67cf06567ddd193d407fa7c319df815` |
| `drivers/net/ffsw/mt7530-ffsw.c` | `bedea4d1707137283210fb3175e04f707a55e5af45b8e6a4f193b3c4bbadaf07` |
| `drivers/net/ffsw/ffsw_core.c` | `3e77bf227df39d25fb9b42ab64c65af6e6adf760291d0b86f9a311e465495ba4` |
| `drivers/net/ffsw/ffsw.h` | `1ca84ddf0f563fdd7bdd058160e0acfcc2b5f81c4b7f651b5663896b31299d45` |
| `drivers/net/ffsw/ffsw_switchdev.c` | `ecf19e98c4ef3453d03a4e1e645866c463d94287208b5242c74a8f40bde40503` |
| `drivers/net/ffsw/ffsw_fastpath.c` | `6e10f790abae95cacb8c6d12f9be8c5afa7556216ed286b35f40b70c11ab0c80` |
| `drivers/net/ffsw/ffsw_abi.h` | `4e047a12ca734bc128bfcf3c71f49e5afa92b9810a630d44015b2ddf23945da1` |
| `drivers/net/ffsw/ffsw_mt7530.c` | `dfa2bdce65427f61ce9588a70740fc7fcd227663e2cd0c977e65bf2b8005bb1b` |
| `drivers/net/ffsw/ffsw_nl_proto.h` | `254d7f66c96ee8f749ed4b77b6e551d97161267594641ea50ff2b2f979ac4d6d` |
| `drivers/net/ffsw/Kconfig` | `e6d0465def98251118e6f644efc9bef512ce8144bbf14018eb013da1ae7d34d7` |
| `drivers/net/ffsw/Makefile` | `332ce3e468c3c5771d79e9938350bca1bad22fe1b0f5b7b19ca5f3d50ea7b13e` |
| `drivers/net/ethernet/airoha/airoha_eth.c` | `7ad67433dbb2cad8d0c7909cba80ce5b48a3c9120281378b2afc247ad4392aee` |
| `net/dsa/switch.c` | `7732eca8383e36ac3923c168aede35563bc4ca22771536623f044922820836fa` |
| `net/dsa/port.c` | `fd75a5621ee1614a8712a1f513940ef50b04a58eb4f78df746e21abdc08e37ab` |
| `net/dsa/user.c` | `ab0e66494300ac9c67680646e61ac43adb691242319eee1074875765d4be172d` |
| `net/dsa/tag_mtk.c` | `56396512598d89bc4c1658c148b6cd91014253e127192668a0410a13b654623d` |
| `net/dsa/tag.c` | `4c6cb987f52aa0c379a420e105cf15b11e51fe04f62f55ed4599013c544f1b9f` |
| `net/bridge/br_switchdev.c` | `ff663d59a31f5d9450560b6181197ca9e343fdf7c6032408c391fb076e6bcd79` |
| `net/bridge/br_vlan.c` | `d66c2af58d0d415746a0e8a697f25b725fb3a5967d7ef7d613efc4eecaf9b814` |
| `net/bridge/br_stp.c` | `1e6424579c68665a7af5012078c2a4357036b92fc7f332b661fe8bdcc1d4a89b` |
| `net/bridge/br_fdb.c` | `4e420b56c13cc78757e80c404a77442fedc58b87508f4f2f5735e1bfa552af2b` |
| `net/bridge/br_mdb.c` | `d8f31c1121487fc1d725cda7da695283463dd2236e315627c082d08e030534cb` |
| `include/net/dsa.h` | `6537bc7d511744d2fbe705ac8be4cf0ebf427a5380875824b925ab56deef4271` |
| `.config` | `8a56a1da6a9ea15be05cbf919e60f6d4d54e66066ac7edc9f07571d69f82cba0` |

### 5.2 PONWRT target 源码树

| 文件 | SHA-256 |
|---|---|
| `target/linux/airoha/dts/an7581.dtsi` | `10a08a30102bd0d9a21523715684f1235eb1dfe834a0a68ae4af16a99615bd2d` |
| `target/linux/airoha/dts/an7581-nokia_xg-040g-md-common.dtsi` | `75101c7e529b6e70656c062a22ebbd203213d5adf68d6d86bac5da9dcbf474fa` |
| `target/linux/airoha/patches-6.18/999-mt7530-trap-frames-to-conduit.patch` | `d70dddd72f49ab2d13e153547a231dae2b3e640e82dec4ef41c43f2ea9d8acd9` |
| `target/linux/airoha/patches-6.18/990-xg-040g-md-fwdfast-kernel-hooks.patch` | `f811bc16c7c2cf142e70e067e6449ae1e49a9f866b97bfb8bcd01b9c35bd1c74` |
| `target/linux/generic/backport-6.18/721-01-v7.1-net-dsa-mt7530-fix-CPU-port-VLAN-not-being-reset.patch` | `e0e44446d828c5dee4a27392c900fbc78c1978f404e4cebd3285677d8726c9c0` |
| `target/linux/generic/backport-6.18/721-02-v7.1-net-dsa-mt7530-untag-VLAN-aware-bridge-PVID.patch` | `6254cd3edc4fb1bb4b6db14e522c56074625884c32320ca16b9b0bda65ecfee9` |

### 5.3 Windows 本地镜像（仅用于 §4 对照，未写入）

| 文件 | SHA-256 | 与服务器一致性 |
|---|---|---|
| `E:\project\ipq_router\XG-040G-MD\ros-compat\switch\mt7530-ffsw.c` | `bfb858709243375a07b040faea1ad7bde67cf06567ddd193d407fa7c319df815` | 与 `K/drivers/net/dsa/mt7530-ffsw.c` **一致** |
| `...\ros-compat\switch\mt7530.h` | `cebfd2d1b7f7a692143c982a29bb33e15988cefe547955e2aadedcd6d1790119` | **一致** |
| `...\ros-compat\switch\ffsw_mt7530.c` | `dfa2bdce65427f61ce9588a70740fc7fcd227663e2cd0c977e65bf2b8005bb1b` | **一致** |
| `...\ros-compat\switch\ffsw_switchdev.c` | `ecf19e98c4ef3453d03a4e1e645866c463d94287208b5242c74a8f40bde40503` | **一致** |
| `...\ros-compat\switch\ffsw_abi.h` | `4e047a12ca734bc128bfcf3c71f49e5afa92b9810a630d44015b2ddf23945da1` | **一致** |
| `...\ros-compat\switch\ffsw_nl_proto.h` | `254d7f66c96ee8f749ed4b77b6e551d97161267594641ea50ff2b2f979ac4d6d` | **一致** |
| `...\ros-compat\switch\ffsw_fastpath.c` | `6e10f790abae95cacb8c6d12f9be8c5afa7556216ed286b35f40b70c11ab0c80` | **一致** |
| `...\ros-compat\switch\Kconfig` | `e6d0465def98251118e6f644efc9bef512ce8144bbf14018eb013da1ae7d34d7` | **一致** |
| `...\ros-compat\switch\Makefile` | `332ce3e468c3c5771d79e9938350bca1bad22fe1b0f5b7b19ca5f3d50ea7b13e` | **一致** |
| `...\ros-compat\switch\ffsw.h` | `c66959d4387b69dbfd51ceeac0fa7adeb79a6ce87a43d0457a5923c4a83e2cfe` | **不一致**（本地 4047B vs 服务器 4194B；仅注释/字段差异，不影响能力判断） |
| `...\ros-compat\switch\ffsw_core.c` | `b55e46b1d6fa5f241f5287f4aa19cc77b6f0f10630d50f9e1fd91d57ef305de8` | **不一致**（本地 14301B vs 服务器 16089B） |
| `...\ros-compat\openwrt\patches-6.18\999-xg-040g-md-ffsw.patch` | `5a896df4cd1a6e320182d2c51a12c3565ee8362440282823209e75d742a945cf` | 本地 patch（服务器已将其拆分为构建树内文件） |

> 注：服务器上 `K/drivers/net/dsa/mt7530-ffsw.c` 与 `K/drivers/net/ffsw/mt7530-ffsw.c` 是两个不同版本（前者 27123B 旧版、后者 19547B 新版），哈希分别为 `bfb85…` 与 `bedea…`；DSA 目录下的版本才被 `mt7530.c` 末尾 `#include` 引用。

---

## 6. EN7581 专属证据汇总

1. **DTS**：`an7581.dtsi:1018-1021` — `switch: switch@1fb58000`，`compatible = "airoha,en7581-switch"`，`reg = <0 0x1fb58000 0 0x8000>`，`resets = <&scuclk EN7581_GSW_RST>`，中断 `GIC_SPI 31`。
2. **端口映射**：`an7581.dtsi:1037-1075` — `gsw_port1..4`（internal PHY，`phy-handle = <&gsw_phyN>`，PHY 地址 9/10/11/12（`ethernet-phy@9..c`）），`port@6`（`ethernet = <&gdm1>`，fixed-link 10000/full-duplex/pause）。
3. **驱动匹配**：`mt7530-mmio.c:13-20` — `of_device_id mt7988_of_match[]` 含 `{ "airoha,en7581-switch", &mt753x_table[ID_EN7581] }` 与 PONWRT 私有的 `{ "airoha,en7581-ffsw", ... }`；`mt7988_probe()` `:31-73` 用 `devm_platform_ioremap_resource()` + `devm_regmap_init_mmio()`，regmap `reg_bits=16/val_bits=32/reg_stride=4/max_register=MT7530_CREV`。
4. **芯片表**：`mt7530.c:3464-3473` — `[ID_EN7581] = { .sw_setup = mt7988_setup, .phy_read_c22 = mt7531_ind_c22_phy_read, ..., .mac_port_get_caps = en7581_mac_port_get_caps }`；`mt7530.c:3345-3369` `mt7988_setup()` 做 `reset_control_assert/deassert` + `MT7530_SYS_CTRL SYS_CTRL_PHY_RST`，再调 `mt7531_setup_common()`。
5. **MAC 能力**：`mt7530.c:2875-2895 en7581_mac_port_get_caps()` — port 0..4 = `PHY_INTERFACE_MODE_INTERNAL` + `MAC_10|MAC_100|MAC_1000FD`；port 6 = `INTERNAL` + `MAC_10000FD`。
6. **STAG 使能**：`mt7530.c:2674-2676` — `if (priv->id == ID_EN7581 || priv->id == ID_AN7583) mt7530_write(priv, MT753X_CPORT_SPTAG_CFG, CPORT_SW2FE_STAG_EN | CPORT_FE2SW_STAG_EN);`（等价 ffsw 路径 `mt7530-ffsw.c:743-745`）。
7. **CPU 口 trap**：`patches-6.18/999-...patch` — EN7581 必须同时在 `MT753X_MFC` 置 `MT7530_CPU_EN`/`MT7530_CPU_PORT` 才能收到 BPDU/LLDP；该 patch 已并入构建树（`mt7530.c:3278-3281`）。
8. **CONFIG**：`.config:1350-1380` `CONFIG_BRIDGE_VLAN_FILTERING=y`、`CONFIG_NET_DSA=y`、`CONFIG_NET_DSA_TAG_MTK=y`；`:2158-2167` `CONFIG_NET_DSA_MT7530=y`、`CONFIG_NET_DSA_MT7530_MMIO=y`（MDIO 变体关闭）；`:1489` `CONFIG_NET_SWITCHDEV=y`；`:2562-2563` `CONFIG_FFSW=y`/`CONFIG_FFSW_MT7530=y`。
9. **板级 DTS**：`an7581-nokia_xg-040g-md-common.dtsi:191-196` `&switch { status="okay"; pinctrl-0=<&mdio_pins>; }`；`:198-224` `&gsw_port2`（lan2）+ `&gsw_phy2 { interrupts=<2>; }`；`:226-248` lan3；`:250-272` lan4；`&gdm4`（`:274-286`）= lan1（EN8811 2.5G，**非交换机**）。
10. **PHY 驱动侧**：`drivers/net/ethernet/airoha/airoha_eth.c` 的 `airoha_get_dsa_tag()`（`:2805`）与 `airoha_metadata_dst_alloc()`（`:4421`）专为 DSA+MTK tag 设计；`netdev_uses_dsa()` 分支在 `:1104-1111`（RX SPTAG→`dsa_meta`）、`:2420-2425`（GDM STAG 使能）、`:2770-2776`（QoS 通道选择）。

---

## 7. 方法论与限制

- 全部结论基于**源码静态阅读**；本次为只读波次，未构建、未上板、未做运行时验证（板子关闭）。
- “置信度”列仅两档：**源码证实**（回调/寄存器/调用链均在源码中直接可见）与 **推断**（本表中未出现推断项；所有 22 项均为源码证实）。
- 行号基于 2026-12-03 的构建树快照；若后续 PONWRT 更新内核或 patch 集，行号可能漂移，应以 §5 的 SHA-256 校验文件版本后再引用。
- `mt7530.c` 的上游 vs PONWRT 差异已用 `.orig` 对比确认（仅 2 处，见 §1 说明），因此本文档描述的能力可视为**上游 Linux 6.18 DSA mt7530 驱动在 EN7581 上的完整能力面**。
- ffsw 部分明确为**非 vendor 参考实现**，其能力不应作为硬件上限依据。
