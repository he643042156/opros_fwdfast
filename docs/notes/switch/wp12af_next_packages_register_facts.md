# WP12af — C17–C25 下一批交换机包的寄存器级事实基（REA 步骤）

- 角色：M3（只读侦察波）。**零构建、零上板（板 OFF）、零 git、零既有文件修改。**
- 日期：2026-12-03（UTC）
- 平台：Nokia XG-040G-MD（Airoha EN7581 / AN7581），官方 RouterOS 7.26beta7 用户态，
  我方 6.18.60 realdev 内核；交换机剖面 `rb,switch-mt7531ae`，运行期 `switch0 id=51 variant=39`。
- 适用治理原则：R-01（未知行为以官方二进制为准：先 REA，后决定）；S-1（冻结 `switch/`
  的契约不得擅自扩展）；R-10（未证实项必须显式标注）。
- 输入与证据源（全部只读）：

| 代号 | 内容 | 路径 / 标识 |
|---|---|---|
| RM | MT7531 Reference Manual（830 页，BananaPi 版） | `E:\project\ipq_router\doc\MT7531_switch_Reference_Manual_for_Development_Board.pdf`；本波用 `pdftotext -layout` 全量 + `-raw -f N -l M` 定向取表 |
| SDK | MTK 原厂驱动 | `E:\project\ipq_router\tmp\mt753x_src\mt753x_regs.h`（及 mt7530.c / mt7531.c / mt753x_swconfig.c） |
| DSA | 上游 DSA 驱动（6.18.60 树内） | `/home/free/xg-040g-md/src/ponwrt/build_dir/target-aarch64_cortex-a53_musl/linux-airoha_an7581/linux-6.18.60/drivers/net/dsa/mt7530.c`、`mt7530.h` |
| BE | 我方后端 | `/home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod/en7581_fp/`（`en7581_gsw_regs.h`、`en7581_gsw.c`、`en7581_switch_ops.c`） |
| FW | 冻结框架 | `/home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod/switch/`（`switch.h`、`switch_core.c`、`switch_port.c`、`switch_dev.c`、`switch_type.c`、`switch_nl.c`） |
| NET | 官方 `net`（ARM32，已 strip；sha256 `fc7ab1e5…2c95`） | `/home/free/xg-040g-md/fwdfast_rea/work/rootfs/nova/bin/net`；伪代码语料 `work/pseudocode_user/nova__bin__net/functions/`（REA / Ghidra 12.2，8,329 函数） |
| CDB | 官方 console DB（sha256 `77810ccc…f7e2`，base `0x40000000`） | `/home/free/xg-040g-md/fwdfast_rea/work/rootfs/nova/lib/console/1073741824.mem` |
| VKO | 厂商标 `switch.ko`（5.6.3，sha256 `f933371f…7054`） | `/home/free/xg-040g-md/fwdfast_rea/work/rootfs/lib/modules/5.6.3/drivers/net/switch.ko`；另参考 `alder_eth.ko`、`ath8327.ko`、`bonding.ko`、`misc/dot1x.ko` |
| STG | 既有 staging 文档 | `$S/switch/wp12aa_capability_list.tsv`、`wp12ac_kernel_offload_gap_inventory.md`、`wp12ac_gap_table.tsv`、`wp12s_switch_contract_inventory.md`、`wp12e_switch_submenus_rea.md`、`wp12c1/c2/c4/c8_c3_impl.md` |

- 路径约定：`$S = /home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod/realdevice_merge/staging/wp12`；
  `$R = .../fwdfast_kmod`；`$V = .../rootfs/lib/modules/5.6.3/drivers/net/switch.ko`；
  `$N = .../work/pseudocode_user/nova__bin__net/functions`。

---

## §0 汇总表（速览）

图例：

- **冻结调用者**：冻结核心（`$R/switch/`）今天是否存在一条路径能调到该能力。
  “无”＝冻结核心没有任何槽/回调可以承载它（必需求 S-1）；“仅借道”＝只能通过通用寄存器
  读写（`+0x168/+0x170`，0x89F8/0x89F9）由用户态直接写硅片。
- **S-1**：是否需要 S-1 豁免 / 新增 `switch_type` 槽。`否`＝有既有槽或既有 ioctl 通道可承载。
- **风险**：A＝纯新寄存器、无既有代码路径、无板级副作用；B＝需要改既有 setup 序列或与既有
  路径共享寄存器；C＝会改变现网转发/学习行为，或与官方 `net` 的直写冲突。

| 包 | 找到的寄存器（基址） | 位定义完整度 | 冻结调用者存在？ | S-1 需要？ | 风险 | 剩余未知 |
|---|---|---|---|---|---|---|
| C17 风暴抑制 | `P0..P6_BSR` = 0x201C+0x100*p；`BSR_EXT1..3` = 0x2030/0x2034/0x2038；P5/P6 另有 `EXT4/5` = 0x2554/0x2558、0x2654/0x2658；告警侧 `SYS_INT_EN` 0x7008 bit27、`SYS_INT_STS` 0x700C bit27（W1C） | 完整（RM p.76–81、p.158）；BSR_EXT1-3 与 BSR 同构；EXT4/5 为 2.5G 档 + `STRM_UNIT_1_*` | **无**（无槽）。只能经 0x89F9 寄存器写；`net` 伪代码中**没有任何** 0x201C/0x2030-0x2038 的 0x89F9 写点 | **是**（若要内核化）；否则维持“用户态直写”现状 | B | ①官方 `net` 何时/是否下发 BSR 未定位（CDB 的 S1 port schema 确有 `limit-broadcasts`/`limit-unknown-multicasts`/`limit-unknown-unicasts`/`storm-rate` 四属性，属性 ID 0x4214/0x4218，见 `CDB` 记录 0x400a19a0 等；但 `net` 语料内无对应 0x89F9 写点）②“alert”在硅片上只有 `SYS_INT_STS.ARL_PKT_BC_INT`，**无 per-port 告警寄存器** |
| C18 IGMP/MLD 卸载 | `ISC` 0x18、`IMC` 0x1C、`MISR` 0xD0、`MISR_EXT1` 0xD4、`MFC.QRY_FFP` 0x10[7:0]、每端口 `PIC` 0x2008+0x100*p、`PCR.MLDv2_EN` bit30 | 完整（RM p.27–29、p.58、p.71–72；MFC p.26） | **无**（无槽；`mdb_set/+0xd8` 是 FDB 成员编程，不是 ISC/IMC 编程） | **是** | C（改 IGMP 前向会与 CPU 侧 snooping 叠加） | ①官方 `net` 从不写 ISC/IMC/MISR（本波穷举 0x89F9 写点：无 0x18/0x1C/0xD0/0xD4）②`net` 也无 0x89F9 写 `PIC`(0x2008) ③硬件 fast-leave 与冻结核心 `mdb_set` 的职责边界未定义 |
| C19 LAG / trunk | `PTC` 0x100、`PTHS` 0x104、`PTGC0-2` 0x108/0x10C/0x110、`PTGSC0-2` 0x114/0x118/0x11C、`SPTC0` 0x120 | 完整（RM p.60–65；功能 p.8“最多 3 组、每组 2 口”） | **没有真正调用者**：`bond_add/+0xf8`、`bond_set_state/+0x100`、`bond_flush/+0xf0` 有代码路径但被 `bond_count=0` 门死（`en7581_switch_ops.c:238`、`switch_type.c:433`、`switch_dev.c:757/801/871`） | **否**（复用 bond 三槽 + 把 `bond_count` 设为 ≥2）；但事件的真正来源需另行接线 | B | ①**分组已证实**：PTGC0/1/2 复位值 `0x1012`/`0x4312`/`0x6512` 逐位解码 = (GRP_PORT0,GRP_PORT1) = (0,1)/(3,4)/(5,6)，与用户给的分组一致，`EN=0` 未启用 ②**事件源缺口**：`switch_bond_add/del/set_state()` 在 6.18 树内无调用者，官方靠厂商补丁过的 `bonding.ko` 用 `__symbol_get` 调（`0x11343c.c:385-387`）③`SPTC0` 哈希表条目格式未给 ④`PTC.INFO_SEL`(7 位) 与 `SPTC0.INFO_SEL`(4 位) 关系未明 |
| C20 DSCP 优先级映射 | `PIM1..PIM7` = 0x58/0x5C/0x60/0x64/0x68/0x6C/0x70；`PCR.UP2DSCP_EN` bit12；每端口 `UPW` 0x2040+0x100*p 的 `DSCP_UPW` bit14:12；`PEM1..4` 的 `DSCP_PRI_n` | 完整（RM p.41–44 PIM；p.69–70 PCR；p.81 UPW、p.96–97 PEM） | **无**（无槽；`port_set_vlan_opts/+0xc8` 是可承载点但当前是官方同款 TODO stub，`en7581_gsw.c:1647`） | **否**（可复用 `+0xc8`，但其语义是 vlan-opts，需裁定是否改语义；更干净是新增槽 → S-1） | B | ①**PIM 基址与用户给的 0x64–0x80 不符**：RM 表（p.22）PIM1..7 = 0x58..0x70，0x74 起已是 `ATA1`；本波以 RM 为准 ②`net` 的 DSCP 家族处理器（Music 0x51 `qos-dscp-map`）在 variant 39 不挂载 ③`net` 的 `qos/map`（S1 扩展页）也无 0x89F9 写 PIM 的证据 |
| C21 Leaky VLAN | `PVC` 0x2010+0x100*p：**`BC_LKYV_EN` bit13**、`IPM_LKYV_EN` bit4、`MC_LKYV_EN` bit3、`UC_LKYV_EN` bit2（RM p.74 原文；SDK `mt753x_regs.h:126` 的 `BC_LKYV_EN BIT(4)` 是 MT7530 旧定义）；**`PT_VPM` 在 RM 中不存在**（bit12 是 `REV0`，bit11 是 `PT_OPTION`） | 完整，但对用户给的位号有重大修正（RM p.73–75） | 半条：`set_opts/+0xa8`（0x89FE sub 8）只写 MFC 泛洪与 PSC learning，**不碰 PVC 的 LKYV 位**；`port_set_vlan_opts/+0xc8` 是 TODO stub | **否**（可扩 `+0xa8` 语义或启用 `+0xc8`） | B | ①**BC 位号**：RM 原文 `13 BC_LKYV_EN` / `4 IPM_LKYV_EN`，SDK 的 bit4=BC 是 MT7530 遗留 → **必须以 RM 为准（BC=bit13）**，否则写 bit4 打开的是 IP 组播 leaky ②`PT_VPM`（bit12）无 RM 依据，疑为 `PT_OPTION` 误记 ③`net` 从不写 `PVC` 的 LKYV 位（无 0x89F9 0x2010 写点）④复位值 `0x810000C0` 无法区分两种解释，需板级实测 |
| C22 每队列 max-min 整形 | `MMSCR0/1_QiPj` = 0x1000+8*i+0x100*j；`MMSCR2/3_QiPj` = 0x1050+8*i+0x100*j；`MMSCR_Pj` = 0x1090+0x100*j；`ERLCR_Pj` = 0x1040+0x100*j；`GERLCR` = 0x10E0 | 完整（RM p.177–210；ERLCR p.199–200；GERLCR p.207–208） | 半条：`set_bandwidth/+0x48` 已实现且只写 `ERLCR`（`wp12c2`，补丁 `wp12c2_port_rate_limit.patch`）；`MMSCR*` 无任何写入者 | **是**（per-queue 整形需新槽） | B | ①每端口 8 队列 × 4 寄存器 = 32 个 MMSCR；②RM 未给 `MMSCR_Pj` 除 `MIN_MAX_TB_EN` 外的端口级全局位；③官方 `net` 未找到写 MMSCR 的 0x89F9 证据；④`qos/txq`、`qos/txman` 是 S1 扩展页且 variant 39 不挂载 |
| C23 EEE / LPI | `PMEEECR_Pp` 0x3004+0x100*p（`WAKEUP_TIME_1000`[31:24]、`WAKEUP_TIME_100`[23:16]、`LPI_THRESH`[15:4]、`LPI_MODE_EN` bit0）；`PMSR_Pp` 0x3008+0x100*p 的 `EEE1G_STS` bit7 / `EEE100_STS` bit6；`PMCR` 的 `FORCE_MODE_EEE100/EEE1G` bit26/25 与 `FORCE_EEE1G/EEE100` bit7/6 | 完整（RM p.413–414；PMCR p.410–411） | **无**（冻结核心的 `ethtool_ops` 没有 `get_eee`/`set_eee`，`switch_port.c:2347-2362`；`switch_phy_ops` 也无 EEE 槽） | **是**（新槽或扩 phy_ops → S-1） | B | ①`net` 写 `0x3004` 仅 1 处（`$N/0x6e180.c:88-101`），且是 **per-port queue→port 映射表**的载体，不是 EEE 语义——即 `0x3000/0x3004` 在本板被 `net` 复用为队列表命令口；②上游 DSA 对 EN7528 明确“EEE 会掉包”，EN7581 需板级实测；③我方 `en7581_gsw.c` 的 `gsw_mt7531_gpio_pll_eee()` 已把 `MDIO_AN_EEE_ADV=0`（禁 EEE），与 C23 目标相反 |
| C24 环路检测 | `LPDET_CTRL` 0x30C0、`LPDET_SA_MSB` 0x30C8、`LPDET_SA_LSB` 0x30CC、`LPDET_RXSA_MSB` 0x30D0 | 完整（RM p.425–428；功能 p.407） | **无** | **是** | B | ①**用户给的 0x30B0/0x30B4/0x30B8/0x30C0 与 RM 不符**：RM 的 MAC 寄存器总表（p.408）里 0x30B0=`PFC_CTRL`、0x30B4=`PFC_AUTO_SYNC_DLY_SEL`、0x30B8=`SGMII_2P5G_SPD_CTRL`，`LPDET_CTRL` 在 **0x30C0**，SA_MSB/LSB 在 **0x30C8/0x30CC**，RXSA_MSB 在 **0x30D0**——本波以 RM 为准；②`LPDET_RXSA_LSB` 在 RM 总表中不存在（只有 RXSA_MSB）；③`net` 无任何 0x30B0/0x30C0 写点 |
| C25 802.1x 端口/MAC/Guest VLAN | `VTC.GUEST_MEM` 0x14[7:0]；`PSC` 0x200C+0x100*p 的 `SA_LOCK` bit3:2、`TX_PORT_LOCK` bit1、`RX_PORT_LOCK` bit0、`SA_DIS` bit4、`SA_CNT_EN` bit5、`MAC_SA_LRN` bit19:8；`BPC` 0x24 的 PAE 位（`PAE_BPDU_FR` bit25、`PAE_PORT_FW` bit18:16 等）；`RGAC1/2` 的 `R01/R02/R03/R0E` PAE 位；`SYS_INT_EN/STS` 的 `ARL_SEC_TAG/VLAN/IG1X_INT` bit30/29/28（W1C）；ACL 由 `VTCR.FUNC=4/5/8/9/10/11/12/13` + `VAWD*` 编程（RM p.49） | 完整（RM §2.5.2 p.17、§2.6 p.19–21、VTC p.26、PSC p.72–73、BPC p.31–32、SYS_INT p.735–740） | 半条：`en7581_gsw` 的 `gsw_trap_frames()` 已把 BPC/RGAC1/RGAC2 的 PAE/BPDU 全部指到 CPU（`en7581_gsw.c:587-620`）；`VTC.GUEST_MEM`、`PSC.SA_LOCK`、`TX/RX_PORT_LOCK` **无写入者** | **是**（Guest VLAN / port lock 需新槽；PAE trap 已有） | C | ①官方 802.1x 数据面在 `misc/dot1x.ko`（只有 rx handler + miscdev ioctl，**不碰交换机寄存器**）②`net` 无 0x89F9 写 VTC/PSC 的证据 ③`SA_LOCK=2'b11` 走 `VTC.GUEST_MEM`，但“Guest VLAN”在 RouterOS CLI/CDB 中的来源未定位（CDB 无 `guest-vlan` 字符串；仅 `isolation-leakage-profile` 等无关项） |

**一句话结论**：C17–C25 九个包里，**没有一个**在冻结核心里有专属调用路径；只有 C22 的
`ERLCR`（端口级 egress 整形）与 C25 的 PAE/BPDU trap 两小块已经在跑。其余要么靠
0x89F9 用户态直写（C17/C20/C21 的现状），要么需要 S-1 新槽（C18/C19/C23/C24，以及
C25 的 Guest VLAN/port-lock 部分）。

---

## §1 冻结契约速查（本波所有“槽位/调用者”判定的共同基准）

`struct switch_type`（`$R/switch/switch.h:295-384`，每个偏移经 `switch_abi_check.c` 断言）：

| 偏移 | 成员 | 我方 `en7581` 现状（基线 `$R/en7581_fp/en7581_switch_ops.c`） |
|---|---|---|
| +0x28 | `bond_count` | 0（`:238`）→ 三个 bond 槽全部不可达 |
| +0x48 | `set_bandwidth` | 共享树为 NULL；`wp12c2` 补丁实现（只写 ERLCR） |
| +0x58 | `set_isolation` | NULL，且被 `set_switched` 分支抢先（`switch_core.c:401-414`） |
| +0x60 | `set_enabled` | 已实现 |
| +0xa8 | `set_opts` | 已实现（PSC `SA_DIS` + MFC 三个 FFP） |
| +0xb8/+0xc0 | `port_add_vlan`/`port_del_vlan` | 已实现（0x89FE sub 4/5；VTU） |
| +0xc8 | `port_set_vlan_opts` | 已实现但为 TODO stub（`en7581_gsw.c:1647`，与官方 alder 0x1106d0 同款） |
| +0xd0 | `flush_vlan` | NULL（`bond_count=0` 门死） |
| +0xd8/+0xe0/+0xe8 | `mdb_set`/`mdb_update`/`update_mc_flooding` | 共享树 NULL；`wp12c4` 补丁实现（ATU + `MFC.UNM_FFP`） |
| +0xf0/+0xf8/+0x100 | `bond_flush`/`bond_add`/`bond_set_state` | NULL × 3，且 `bond_count=0` |
| +0x158/+0x160 | `set_mirror`/`set_mirror_port` | 共享树 NULL；`wp12c1` 补丁实现（CFC + PCR bit8/9） |
| +0x168/+0x170 | `read`/`write` | 已实现（0x89F8/0x89F9；`gsw_valid_off()` 拒 0x6000–0x60FF） |
| +0x198 | `ioctl` | NULL（0x89FE sub 0） |
| +0x1a0/+0x1a8 | `reserved_1a0/1a8` | NULL；冻结 `switch_nl.c` 的 `sw_handle_msg()` **从不调用**（`switch_nl.c:162-245`） |

冻结核心与用户态之间的实际通道（本波用它判断“今天能不能到硅片”）：

1. **SIOCDEVPRIVATE 0x89F0–0x89FE**（`switch_port.c` 端口侧、`switch_ioctl` 主设备侧）。
   其中 **0x89F8/0x89F9 是任意寄存器读/写**（批量上限：写 24 对、读 24 个，`switch_port.c:2210-2250`），
   这就是官方 `net` 在 variant 39 上真正的数据面通道（`wp12s` §0、`wp12ab` §A3）。
2. **NETLINK-31**：`sw_handle_msg()` 只回显/`-EOPNOTSUPP`，且从不调用 `+0x1a0/+0x1a8`。
3. **switchdev**：仅 `PORT_MROUTER` 属性和 `PORT_MDB`/`HOST_MDB` 对象被接受
   （`switch_dev.c:347-420`）。

> **判据说明**：本波“冻结调用者存在？”一律按上述三条通道核对。0x89F9 能写不等于
> “有调用者”——它是**用户态直写**，不属于内核语义实现；表中对这类情况标“仅借道”。

---

## §2 C17 — 风暴抑制（broadcast / multicast / unknown-DA 阈值 + alert）

### 2.1 寄存器与位域（RM p.76–81、p.158；SDK `mt753x_regs.h:80`）

| 寄存器 | 偏移 | 位 | 名称 | 语义 |
|---|---|---|---|---|
| `Pp_BSR` | 0x201C + 0x100*p | 31 | `STRM_MODE` | 0=按包（1 秒周期），1=按速率 |
| | | 30 | `STRM_BC_INC` | 计入广播 |
| | | 29 | `STRM_MC_INC` | 计入未知组播 |
| | | 28 | `STRM_UC_INC` | 计入未知单播 |
| | | 27 | `STRM_DROP` | 0=仅检测，1=检测到即丢包 |
| | | 26 | `STRM_PERD` | 0=1 秒，1=125 µs |
| | | 25:24 | `STRM_UNIT` | 00=64 包/64 Kbps，01=256，10=1 K，11=4 K |
| | | 23:16 | `STORM_1G` | 1000M 档阈值（×`STRM_UNIT`） |
| | | 15:8 | `STORM_100M` | 100M 档 |
| | | 7:0 | `STORM_10M` | 10M 档 |
| `Pp_BSR_EXT1/2/3` | 0x2030/0x2034/0x2038 + 0x100*p | 同上 | 同上 | **与 BSR 完全同构**（RM p.78–81 逐位相同）——RM 未解释三个 EXT 的用途差异 |
| `P5/P6_BSR_EXT4/5` | 0x2554/0x2558、0x2654/0x2658 | 31:24 / 23:16 / 15:8 / 7:0 | `STORM_2P5G_EXT3/2/1`、`STORM_2P5G` | 2.5G 档阈值；**注明“Max. rate limit is 1000 Mbps”** |
| `P5/P6_BSR_EXT5` | 同上 | 3:0 | `STRM_UNIT_1_EXT3..0` | 各档再加 16 K 包/16 Mbps 的“档位翻倍”位 |

复位值：所有 BSR/EXT 均为 `0x00000000`（RM p.76–81）。

### 2.2 告警路径

- **没有 per-port 风暴告警寄存器**。硅片只有两类：
  1. `SYS_INT_EN` 0x7008 bit27 = `ARL_PKT_BC_INT_EN`（广播包丢弃中断使能）；
     `SYS_INT_STS` 0x700C bit27 = `ARL_PKT_BC_INT`（W1C）（RM p.735–740）。
  2. `LPDET_CTRL` 的 `LPDET_ST_BCST` bit14（风暴态，见 C24）——这是环路检测的状态位，
     不是风暴阈值告警。
- `PINT_EN_Pp`/`PINT_STS_Pp`（0x3010/0x3014 + 0x100*p）**只含 TX/RX FIFO 与 page 错误**，
  没有风暴位（RM p.414–416）。
- 我方 `en7581_gsw` 目前**没有注册任何 GSW 中断**（`en7581_fp` 只在 QDMA 侧 `platform_get_irq`，
  `en7581_qdma.c:350-359`）；`gsw_trap_frames()` 也不碰 `SYS_INT_EN`。因此即使配了
  `ARL_PKT_BC_INT_EN`，也没有 handler 消费。

### 2.3 冻结契约映射

- **无对应槽。** 最接近的是 `set_opts/+0xa8`（0x89FE sub 8），但它写的是
  `PSC.SA_DIS` + `MFC.{BC,UNM,UNU}_FFP`（泛洪口图），与 BSR 阈值无关
  （`en7581_gsw.c:1440-1470`）。
- 用户的“`limit-broadcasts`/`limit-unknown-multicasts`/`limit-unknown-unicasts`/`storm-rate`”
  在官方 console DB 里确实存在，且都挂在 **S1 port schema 的 `set` 属性表**（记录
  `0x400a16e8`，属性记录 `0x400a19a0` 等；`storm-rate` 的字段 ID 是 `0x00004218`，
  `limit-*` 的是 `0x00004214`）。但 `net` 语料中**没有**对应的 0x89F9 写点
  （本波穷举 `FUN_000603d4` 全部 301 个调用点，寄存器常量为 0x201C/0x2030–0x2038 的
  出现次数为 0）。**推论（R-10）**：本板 variant 39 的 `MediatekSwitchOps` 很可能
  根本没实现这几条属性的下发（`net` 侧接受 CLI 但不写硅片），需以官方整机 transcript
  或板级实测裁定；若属实则 C17 在“官方行为对齐”口径下**不需要实现**。

### 2.4 风险与未知

- 风险 **B**：纯新寄存器，但若内核化需在 `gsw_ffsw_half()`（`en7581_gsw.c:841-910`）之后
  新增一段 setup，且要与 `set_opts` 的 MFC 写共享同一把 `fp->gsw_lock`。
- 未知：①三个 `BSR_EXT1/2/3` 的用途差异（RM 未写）；②`STRM_PERD=125µs` 与
  `STRM_MODE` 的交互（RM 只说“检测信号周期”）；③P5/P6 的 2.5G 档为何要 5 个寄存器
  （EXT1-5）而 1G 档只要 4 个。

---

## §3 C18 — IGMP/MLD snooping 卸载（ISC 0x18 / IMC 0x1C / MISR / CPU trap / fast leave）

### 3.1 寄存器与位域

**ISC 0x18（IGMP Snooping Control，复位 `0x7F027DFF`）** — RM p.27：

| 位 | 名称 | 语义 |
|---|---|---|
| 31:24 | `LRN_RP` | 已学到的 router port 图（RO） |
| 23:21 | `REV0` | 保留 |
| 20 | `DWN_GRADE_EN` | IGMPv2→v1 自动降级 |
| 19 | `MLD_RP_EN` | MLD router port 自动学习 |
| 18 | `IGMP_RP_EN` | IGMP router port 自动学习 |
| 17:16 | `ROBUST_VAR` | 健壮系数（0 保留、1/2/3） |
| 15:8 | `QRY_INTL` | Query 间隔（秒）；老化 = `QRY_INTL × ROBUST_VAR` |
| 7:0 | `DEF_RP` | 默认 router port（不老化） |

**IMC 0x1C（IGMP/MLD Message Control，复位 `0x08100810`）** — RM p.27–29，两组同构字段：

- MLD 组（bit31–16）：`MDL_RPT_MIR`(31)、`MLD_RPT_FW`(30:28)、`MLD_MANG_FR`(27)、
  `MLD_PAE_FR`(26)、`MLD_BPDU_FR`(25)、`MLD_EG_TAG`(24:22)、`MLD_LKY_VLAN`(21)、
  `MLD_PRI_HIGH`(20)、`MLD_QUE_MIR`(19)、`MLD_QUE_FW`(18:16)
- IGMP 组（bit15–0）：`IGMP_RPT_MIR`(15)、`IGMP_RPT_FW`(14:12)、`IGMP_MANG_FR`(11)、
  `IGMP_PAE_FR`(10)、`IGMP_BPDU_FR`(9)、`IGMP_EG_TAG`(8:6)、`IGMP_LKY_VLAN`(5)、
  `IGMP_PRI_HIGH`(4)、`IGMP_QUE_MIR`(3)、`IGMP_QUE_FW`(2:0)
- `*_FW` 编码：`3'b0xx`=系统默认（关）、`100`=默认且排除 CPU、`101`=默认且含 CPU、
  `110`=仅 CPU、`111`=丢弃。

**MISR 0xD0 / MISR_EXT1 0xD4** — RM p.58：`MLDv2_ISR` 各 32 位，W1C，
条目 0–31 / 32–63 的命中状态。

**每端口 PIC 0x2008 + 0x100*p（Port IGMP Control，复位 `0x00008000`）** — RM p.71–72：

| 位 | 名称 | 语义 |
|---|---|---|
| 19 | `IGMP_MIR` | IGMP 表不匹配时镜像 |
| 18:16 | `IGMP_MIS` | 不匹配时 TO_CPU 转发（3'b0xx 走 `MFC.UNM_FFP`） |
| 13 / 12 | `MLD_HW_LEAVE` / `IGMP_HW_LEAVE` | **硬件 fast leave**（不走 group-specific query 直接摘口） |
| 10 / 9 / 8 | `IPM_2244` / `IPM_33` / `IPM_01` | 三类组播帧是否查 IGMP 表 |
| 7 / 6 / 5 / 4 | `MLD2_JOIN_EN` / `IGMP3_JOIN_EN` / `MLD_JOIN_EN` / `IGMP_JOIN_EN` | 硬件 join 学习（IS_EX/TO_EX） |
| 3 / 2 | `MLD_SQRY_EN` / `IGMP_SQRY_EN` | 识别 specific query |
| 1 / 0 | `MLD_GQRY_EN` / `IGMP_GQRY_EN` | 识别 general query |

**MFC.QRY_FFP 0x10[7:0]** — RM p.26：IGMP/MLD Query 帧的泛洪口图（复位全 1）。

**PCR.MLDv2_EN 0x2004+0x100*p bit30** — RM p.69：IPv6 MLDv2 源地址组播转发使能。

### 3.2 冻结契约映射

- **无槽。** `mdb_set/+0xd8`（`wp12c4` 已实现）做的是“组播成员写 ATU 静态条目”，
  它**不编程** ISC/IMC/PIC/MISR——两者是互补关系：
  - 硬件 snooping（本包）＝交换机自己看 IGMP/MLD 报文并维护 IGMP 表；
  - `mdb_set`＝CPU（bridge2 MDB）算好成员后写 FDB。
  官方 `ath8327`/`mv88e6xxx` 后端同时填 `mdb_set` 与 IGMP 相关槽（`wp12ab` §B.4 对照表），
  说明这两条路在厂商栈里是并存的。
- 若要与官方行为对齐，需要 **S-1 新槽**（例如 `+0x1a0/+0x1a8` 之外的扩展面，或新增
  `set_igmp` 类回调）；冻结核心当前**没有任何**路径能到 ISC/IMC。

### 3.3 风险与未知

- 风险 **C**：一旦打开 `IGMP_JOIN_EN`/`MLD_JOIN_EN`，硬件会自行往 ATU 写组播条目，
  与 `wp12c4` 的 `mdb_set`、以及 bridge2 的 MDB 老化产生三方竞争；`IGMP_HW_LEAVE`
  还会绕过 CPU 直接摘口，破坏 bridge2 的 fast-leave 语义。
- 未知：①官方 `net` 从不写 ISC/IMC/MISR/PIC（本波穷举 0x89F9 与 0x89F8 常量表，
  0x18/0x1C/0xD0/0xD4/0x2008 出现次数均为 0）——**本板官方路径下 IGMP snooping 完全在
  软件**（`/interface/bridge` 的 `igmp-snooping`），交换机硬件 snooping 未被使用；
  ②`MISR`/`MISR_EXT1` 的条目索引与 ATU 索引是否同一空间，RM 未写；③`PIC` 的
  `IGMP_MIS` 与 `MFC.UNM_FFP` 的优先级（RM 只说“系统默认（By MFC.UNM_FFP）”）。

---

## §4 C19 — LAG / 端口汇聚（PTC / PTHS / PTGC0-2 / PTGSC0-2 / SPTC0）

### 4.1 寄存器与位域（RM p.60–65；功能 p.8）

**PTC 0x100（Port Trunking Control，复位 `0x0000FE00`）** — RM p.60：

| 位 | 名称 | 语义 |
|---|---|---|
| 15:9 | `INFO_SEL` | 会话分配所用的字段位图：BIT0=源端口、BIT1=MAC SA、BIT2=MAC DA、BIT3=IPv4/v6 SIP、BIT4=DIP、BIT5=TCP/UDP SPORT、BIT6=DPORT |
| 1 | `BUSY` | RO，1=忙 |
| 0 | （保留） | — |

**PTHS 0x104（Port Trunking Algorithm Seed，复位 `0x0000FFFF`）** — RM p.61：
bit15:0 `SEED`，哈希种子。

**PTGC0/1/2 0x108/0x10C/0x110（Port Trunking Group Control）** — RM p.61–63，
三者同构：

| 位 | 名称 | 语义 |
|---|---|---|
| 14:12 | `GRP_PORT1` | 组内第 2 个成员口 |
| 10:8 | `GRP_PORT0` | 组内第 1 个成员口 |
| 6 | `ACL_TNK` | ACL 强制目的口也走 trunk 哈希 |
| 5:4 | `SA_LRN_PORT` | 源 MAC 学习口：00=入端口、01=GRP_PORT0、10=GRP_PORT1 |
| 1 | `LINK_DWN` | RO，组内全 down 时置 1 |
| 0 | `EN` | 组使能 |

**复位值按位解码**（本波逐位计算，`0x00001012`/`0x00004312`/`0x00006512`）：

| 寄存器 | 复位值 | `GRP_PORT1`(14:12) | `GRP_PORT0`(10:8) | `SA_LRN_PORT`(5:4) | `EN`(0) |
|---|---|---|---|---|---|
| PTGC0 | `0x00001012` | 1 | **0** | 01（=GRP_PORT0） | 0 |
| PTGC1 | `0x00004312` | 4 | **3** | 01 | 0 |
| PTGC2 | `0x00006512` | 6 | **5** | 01 | 0 |

即复位值给出的分组是 **(P0,P1)、(P3,P4)、(P5,P6)**——**与用户给的分组完全一致**。
`LINK_DWN`(bit1) 复位为 1（组内全 down 的初始态），三个组默认 `EN=0`（未使能）。
**本波据此修正 §4.3 的先前判断**：这不是“示例值”，而是硅片出厂即为该分组；
但 `EN=0` 说明“分组已布好、未启用”，使能仍需显式写 `EN=1`。

**PTGSC0/1/2 0x114/0x118/0x11C（Port Trunking Group Security Control，复位 `0x0000FFF8`）**：
bit15:3 `MAX_SA_CNT`（该组允许学习的最大 SA 数）、bit0 `SA_CNT_EN`。

**SPTC0 0x120（Port Trunking Table Control，复位 `0x84F0012C`）** — RM p.64–65：
bit31:30 `TBL1_GRP`、bit28 `TBL1_EN`、bit27:26 `TBL0_GRP`、bit24 `TBL0_EN`、
bit23:20 `INFO_SEL`（**注意：这里只有 4 位，语义是 SIP/DIP/SPORT/DPORT**，与 PTC 的 7 位
`INFO_SEL` 不同）、bit19:0 `AGE_CNT`（trunking table 表项老化秒数）。

### 4.2 冻结契约映射（**本包唯一有现成槽的**）

`struct switch_type` 的三个 bond 槽：

| 槽 | 冻结调用点 | 现状 |
|---|---|---|
| `+0xf8 bond_add` | `switch_core.c:322`（`switch_port_bond_start`）、`switch_dev.c:895`（bond del） | NULL |
| `+0xf0 bond_flush` | `switch_dev.c:897`、`switch_port.c:2314` | NULL |
| `+0x100 bond_set_state` | `switch_core.c:338`、`switch_dev.c:784/939/970` | NULL |

**但三者都被 `bond_count` 门死**：

- `switch_type.c:433`：`if (type->bond_count) mac->bonds = kzalloc(bond_count * 0x28)`
- `switch_dev.c:757/801/871`：`count = type->bond_count; if (count <= 1 || !mac->bonds) return;`
- `switch_dev.c:970/998/1027`：`switch_bond_add/del/set_state()` 的入口判
  `!mac->type->bond_set_state` 直接返回

我方 `en7581_switch_ops.c:238` 写死 `bond_count = 0` → **C19 今天完全不可达**。

**第二个（更严重的）断点**：这三个槽的数据来源是 `switch_bond_add()`/`switch_bond_del()`/
`switch_bond_set_state()`（`switch_dev.c:960-1042`，`EXPORT_SYMBOL`）。**在 6.18 树内没有
任何调用者**——官方是通过厂商改过的 `bonding.ko` 用 `__symbol_get("switch_bond_add")`
调进来的（`$N/../pseudocode/lib__modules__5.6.3__kernel__drivers__net__bonding__bonding/functions/0x11343c.c:385-387`
在 init 里 `__symbol_get` 三个符号；`0x100fec.c:16-18` 是实际调用点，条件是
`*(int *)(bond_dev + 0x21c) < 0`）。我方 6.18 的 `drivers/net/bonding/` **没有这个补丁**
（全树 grep `switch_bond` 只命中 `ffsw_abi.h:205` 的注释）。

### 4.3 “分组 (P0,P1)(P3,P4)(P5,P6)”的裁定（**已证实**）

- **PTGC0/1/2 的复位值逐位解码即 (GRP_PORT0,GRP_PORT1) = (0,1)、(3,4)、(5,6)**，
  与用户给的分组一致（本波 §4.1 表）。
- RM 的文字表述是“最多 3 组、每组 2 口、`GRP_PORT0/1` 可配”（p.8、p.61-63），
  与复位值不矛盾：**硅片出厂把三个组预置成这三对端口，但 `EN=0` 不启用**。
- 官方 `alder_eth.ko` 另有 `trunk_ports`/`dt_trunk_ports` 字符串与
  `"alder_eth:%s:error: trunk port %d is out of range!"`，说明官方后端**还可从 DTS
  的 `trunk_ports` 属性覆盖分组**——那是官方后端的可选行为，不改变“复位值即此分组”
  这一事实。
- 结论：**(P0,P1)(P3,P4)(P5,P6) 已由 RM 复位值证实**；`EN=1` 是唯一需要显式写的位。
  风险从 C 降为 **B**（寄存器行为确定，但 bond 事件源仍缺，见 §4.4）。

### 4.4 风险与未知

- 风险 **B**：①`bond_count>0` 会让 `switch_init` 分配 bond 槽并启用
  `switch_bond_*` 三条 EXPORT 路径，但**没有事件源**（6.18 bonding 未打补丁），
  等于打开了死代码；②`SA_LRN_PORT` 会改变源 MAC 学习口，影响 FDB；
  ③`EN=1` 后若组内只有一个口 up，`LINK_DWN` 语义与 STP 的交互需实测。
- 未知：①`SPTC0` 的 trunking table 条目格式（RM 只给控制寄存器，表本身不可直接寻址）；
  ②`PTC.INFO_SEL`（7 位，含 Source Port/MAC SA/MAC DA/SIP/DIP/SPORT/DPORT）与
  `SPTC0.INFO_SEL`（4 位，只有 SIP/DIP/SPORT/DPORT）的关系——RM 未说明两者是
  “AND 生效”还是“二选一”；③`PTGSC.MAX_SA_CNT` 与 `PSC.MAC_SA_LRN` 的叠加规则；
  ④官方 `net` 无 0x89F9 写 0x100–0x120 的证据（`FUN_0008f9bc` 写的是
  `port*0x100 + 0x10c` 等 **S17 家族**寄存器，不是本板）。

---

## §5 C20 — DSCP 优先级映射（PIM1-7 / UP2DSCP_EN / UPW / PEM）

### 5.1 寄存器与位域

**PIM1..PIM7 = 0x58, 0x5C, 0x60, 0x64, 0x68, 0x6C, 0x70** — RM p.41–44。
**注意：用户给的“0x64–0x80”有误**；RM 的 ARL 总表（p.22）明确 PIM1..7 = 0x58..0x70，
0x74 起是 `ATA1`。每寄存器装 10 个 DSCP 的 3 位优先级（bit31:30 保留）：

| 寄存器 | 覆盖 DSCP | 位域（高→低） |
|---|---|---|
| PIM1 0x58 | 0–9 | 29:27 … 2:0，每 3 位一个 `PRI_DSCP_n` |
| PIM2 0x5C | 10–19 | 同上 |
| PIM3 0x60 | 20–29 | 同上 |
| PIM4 0x64 | 30–39 | 同上 |
| PIM5 0x68 | 40–49 | 同上 |
| PIM6 0x6C | 50–59 | 同上 |
| PIM7 0x70 | 60–63 | **只有 bit11:0**（`PRI_DSCP_63..60`），bit31:12 保留 |

复位值示例：PIM1=`0x09000000`、PIM2=`0x12489249`、PIM3=`0x1B6DB492`、PIM6=`0x3FFF6DB6`
（RM p.41–44）——是典型的 802.1p 默认映射表。

**PCR.UP2DSCP_EN 0x2004+0x100*p bit12** — RM p.70：
“User Priority to DSCP Enable：Replace DSCP according to user priority”。
注意方向是 **UP→DSCP**（不是 DSCP→UP）；反向的 DSCP→UP 由 PIM 表完成。

**UPW（User Priority Weight）0x2040+0x100*p** — RM p.81：

| 位 | 名称 | 语义 |
|---|---|---|
| 22:20 | `ARL_UPW` | ARL 命中（MAC/DIP）优先级权重 |
| 18:16 | `PORT_UPW` | 端口优先级权重 |
| **14:12** | **`DSCP_UPW`** | **DSCP 优先级权重（IPv4）** |
| 10:8 | `TAG_UPW` | Priority Tag 权重 |
| 6:4 | `STAG_UPW` | Special Tag 权重 |
| 2:0 | `ACL_UPW` | ACL 命中权重 |

**PEM1..4 0x2044/0x2048/0x204C/0x2050 + 0x100*p** — RM p.96–97：每寄存器两个 UP，
每个 UP 16 位：`TAG_PRI_n`(bit30:28)、`QUE_PFCR_n`(27:25)、`QUE_PFCT_n`(24:22)、
**`DSCP_PRI_n`(21:16 / 5:0)**——即 UP→DSCP 的反向映射（与 `UP2DSCP_EN` 配套）。

### 5.2 冻结契约映射

- **无专属槽。** 可承载点是 `port_set_vlan_opts/+0xc8`（0x89FE sub 6），但该槽语义是
  “VLAN filtering 选项”，且我方实现是官方同款 TODO stub（`en7581_gsw.c:1647-1662`，
  只 print 后返回 0）。把 DSCP 塞进这个槽会扭曲语义。
- 更干净的做法是新增槽 → **S-1**。但注意：**官方 `net` 在 variant 39 上根本不发 DSCP 映射**
  （Music 0x51 `qos-dscp-map` 不挂载；S1 扩展页 `qos/map` 也不挂载且无 0x89F9 写 PIM 的证据）。
  因此 C20 在“官方行为对齐”口径下**优先级很低**。

### 5.3 风险与未知

- 风险 **B**：纯新寄存器，不与既有路径共享；但若通过 `+0xc8` 实现会污染 vlan-opts 语义。
- 未知：①`UPW` 的“权重”与 `PEM` 的“映射”在硬件里如何合成（RM 未给算法，只说
  “weights range 0x0–0x7”）；②`DSCP_UPW` 只标“IPv4”，IPv6 走哪条路（RM 未写）；③
  `PIM7` 只覆盖 DSCP 60–63，DSCP 64–255 的扩展（IP 头 6 位只有 0–63，故实际无缺口）。

---

## §6 C21 — Leaky VLAN（PVC 的 LKYV 位）

### 6.1 寄存器与位域（RM p.73–75；SDK `mt753x_regs.h:125-128`）

`Pp_PVC` = 0x2010 + 0x100*p，复位 `0x810000C0`：

| 位 | RM 名称 | 语义 | SDK 名称 | 裁定 |
|---|---|---|---|---|
| 31:16 | `STAG_VPID` | Stack Tag VPID | `STAG_VPID` | 一致 |
| 15 | `DIS_PVID` | 禁止向 priority-tagged 帧插 PVID | `DIS_PVID` | 一致 |
| 14 | `FORCE_PVID` | VLAN-tagged 帧强制用 PVID 替换 VID | `FORCE_PVID` | 一致 |
| **13** | **`BC_LKYV_EN`** | **广播 leaky VLAN** | —（SDK 无 bit13 定义） | **以 RM 为准** |
| 12 | `REV0`（保留） | — | `PT_VPM` | **RM 与 SDK 冲突，见下** |
| 11 | `PT_OPTION` | TX special tag 透传 | `PT_OPTION` | 一致 |
| 10:8 | `EG_TAG` | 入端口 egress tag 属性 | `PVC_EG_TAG` | 一致 |
| 7:6 | `VLAN_ATTR` | 端口 VLAN 属性 | `VLAN_ATTR` | 一致 |
| 5 | `PORT_STAG` | Special Tag 使能 | `PVC_PORT_STAG` | 一致 |
| **4** | **`IPM_LKYV_EN`** | **IP 组播 leaky VLAN** | **`BC_LKYV_EN`（bit4）** | **以 RM 为准（见下）** |
| 3 | `MC_LKYV_EN` | 组播 leaky VLAN | `MC_LKYV_EN` | 一致 |
| 2 | `UC_LKYV_EN` | 单播 leaky VLAN | `UC_LKYV_EN` | 一致 |
| 1:0 | `ACC_FRM` | 可接受帧类型 | `ACC_FRM` | 一致 |

**关键修正（三条，本波逐位核对 RM p.74 原文）**：

1. **`BC_LKYV_EN` 在 MT7531 上是 bit13，不是 bit4。** RM p.74 的位表原文为
   `13 BC_LKYV_EN Broadcast Leaky VLAN Enable`，位图同样把 bit13 标 `BC_LKYV_EN`。
   `bit4` 的原文是 `4 IPM_LKYV_EN IP Multicast Leaky VLAN Enable`，并附注
   “If MC_LKYV_EN is set, this field will become don't care”。
   **SDK 的 `BC_LKYV_EN BIT(4)` 是 MT7530 旧版定义，被 MT7531 改成 `IPM_LKYV_EN`。**
   本波以 RM 为准 → **BC=bit13、IPM=bit4、MC=bit3、UC=bit2**。
2. **`PT_VPM` 在 RM 中不存在**；bit12 是 `REV0`（保留）。SDK 的 `PT_VPM BIT(12)` 无
   RM 依据，疑为 MT7530 遗留；本波建议**不实现**。
3. **用户给的“bit 4/3/2 = BC/MC/UC”与 SDK 一致，但与 MT7531 RM 冲突**。
   按 R-01（以官方/硅片为准），**必须改为 BC=bit13**；否则写 bit4 会打开
   IP 组播 leaky，而不是广播 leaky。`0x2010` 复位值 `0x810000C0` 的
   bit4=0、bit13=0，两种解释都自洽，**不能靠复位值区分**——需板级实测
   （写 bit13 观察广播跨 VLAN vs 写 bit4 观察 IP 组播跨 VLAN）。

### 6.2 冻结契约映射

- `set_opts/+0xa8`（0x89FE sub 8）实现了“learning + 三种泛洪”：
  `en7581_gsw_port_set_opts()`（`en7581_gsw.c:1440-1470`）写 `PSC.SA_DIS` 与
  `MFC.{UNU,UNM,BC}_FFP`，**不碰 PVC**。
- `port_set_vlan_opts/+0xc8`（0x89FE sub 6）是 TODO stub，**不碰 PVC**。
- `port_add_vlan/+0xb8` 会写 `PVC.ACC_FRM`（`en7581_gsw.c:1560-1600` 的 PVID 分支），
  但用 `gsw_rmw(...ACC_FRM_MASK...)` 只动 bit1:0。
- 因此 **PVC 的 LKYV 位今天没有任何写入者**。可复用 `+0xa8`（把 `port->opts` 的
  剩余位定义为 LKYV）或启用 `+0xc8`——**不需要 S-1**。
- 官方 `net` 的对应功能是 Music 的 `port-leakage`（0x4f，S2/S3）与 `isolation-leakage-profile`
  属性（CDB 字符串），variant 39 **不挂载**；`net` 也无 0x89F9 写 0x2010 的证据。

### 6.3 风险与未知

- 风险 **B**：改 PVC 会与既有的 `port_add_vlan`/`port_del_vlan` 的 `ACC_FRM` 读改写
  共享寄存器；必须用 `gsw_rmw` 并保持 `fp->gsw_lock`。
- 未知：①bit13（`BC_LKYV_EN`）与 bit4（`IPM_LKYV_EN`）的最终行为需板级实测——
  QEMU 无 GSW 窗口不能验，必须上板后分别写 bit13/bit4 观察广播/IP 组播是否跨 VLAN；
  ②`PT_VPM`（bit12）是否真的存在（RM 写 `REV0`，SDK 写 `PT_VPM`）；③
  `VLAN_ATTR=transparent`（2'b11）与 leaky 位的叠加关系（RM 未写）；④
  `IPM_LKYV_EN` 被 `MC_LKYV_EN` 覆盖的条件（RM 注：“If MC_LKYV_EN is set, this field
  will become don't care”）。

---

## §7 C22 — 每队列 max-min 整形（SCH 块）

### 7.1 地址图（RM p.177–210）

对端口 j（0–6）、队列 i（0–7）：

| 寄存器 | 地址 | 内容 |
|---|---|---|
| `MMSCR0_QiPj` | 0x1000 + 8*i + 0x100*j | 最小整形：`MIN_SP_WRR` bit31、`MIN_RATE_EN` bit15、`MIN_RATE_CTRL_EXP_TB_T` bit11:8、`MIN_RATE_CTRL_MAN_TB_CBS` bit7:0 |
| `MMSCR1_QiPj` | 0x1004 + 8*i + 0x100*j | 最大整形：`MAX_SP_WFQ` bit31、`MAX_WEIGHT` bit27:24、`MAX_RATE_EN` bit15、`MAX_RATE_CTRL_EXP_TB_T` bit11:8、`MAX_RATE_CTRL_MAN_TB_CBS` bit7:0 |
| `MMSCR2_QiPj` | 0x1050 + 8*i + 0x100*j | `MIN_RATE_CIR` bit16:0（token bucket 模式，32 Kbps 步进，最高 2.5 Gbps） |
| `MMSCR3_QiPj` | 0x1054 + 8*i + 0x100*j | `MAX_RATE_CIR` bit16:0（同上） |
| `MMSCR_Pj` | 0x1090 + 0x100*j | `MIN_MAX_TB_EN_Pj` bit0（0=漏桶，1=令牌桶） |
| `ERLCR_Pj` | 0x1040 + 0x100*j | 端口级 egress 限速：`EGC_RATE_CIR_15_0` bit31:16、`EG_RATE_LIMIT_EN` bit15、`EGC_TB_EN` bit14、`EGC_RATE_CIR_16` bit12、`EG_RATE_LIMIT_EXP/TB_T` bit11:8、`EG_RATE_LIMIT_MAN/TB_CBS` bit7:0 |
| `GERLCR` | 0x10E0 | 全局：`EGC_MFRM_EX` bit9、`EGC_IPG_OP` bit8、`EGC_IPG_BYTE` bit7:0（复位 `0x18`=CRC+IPG+Preamble） |

**编码公式**（RM p.187/188，MT7531AE/BE）：
漏桶模式 `Rate = MAN × 10^EXP × 1 Kbps`（MAN 1–255，EXP 0–5）；
令牌桶模式 `TokenBucket = max(CIR × TB_T, TB_CBS × 512)`，CIR 为 17 位、32 Kbps 步进。

**RR 模式**：`MIN_SP_WRR=0` 即 Round-Robin；`MAX_SP_WFQ=0` 即 WFQ。
RM 没有独立的“调度器类型”寄存器——SP/RR/WFQ 全靠这两个 bit 组合。

### 7.2 冻结契约映射

- **`set_bandwidth/+0x48` 已实现**（`wp12c2`，补丁 `wp12c2_port_rate_limit.patch`），
  但它**只写 `ERLCR_Pj` + `GERLCR.EGR_BC`**，不碰 MMSCR。
- `MMSCR*`（每队列）**无任何槽**。`port->tx_bandwidth/rx_bandwidth` 是端口级，
  没有 per-queue 语义；`switch_port_queue`（`switch.h:139-152`）只有 `index`/`in_transmit`，
  没有速率字段。
- 因此 **per-queue 整形需要 S-1 新槽**。
- 官方 `net`：`qos/txq`（0x79）、`qos/txman`（0x7a）是 S1 扩展页，variant 39 不挂载；
  `net` 语料里也没有写 0x1000–0x1090 MMSCR 的 0x89F9 调用。

### 7.3 风险与未知

- 风险 **B**：SCH 块与已实现的 `ERLCR`（同块、同 `gsw_lock`）相邻，误写会改变端口
  限速；`EN7581_GSW_SCHED_START/END = 0x1000/0x16FF` 的区间守卫（`wp12c2` 引入）
  可直接复用。
- 未知：①`MMSCR_Pj` 只有 bit0，其余位是否保留（RM 图里 bit31:1 全空）；②
  `MAX_WEIGHT` 的“weight = q_max_weight+1”在 WFQ 下的实际调度比；③`ERLCR` 与
  `MMSCR3` 的叠加顺序（先队列整形还是先端口整形，RM 未写）；④`GERLCR.EGC_MFRM_EX`
  与 `EGC_IPG_OP` 对管理帧/前导码的取舍需与 `wp12c2` 的 `EGR_BC_CRC_IPG_PREAMBLE=0x18`
  对齐（已一致）。

---

## §8 C23 — EEE / LPI

### 8.1 寄存器与位域

**PMEEECR_Pp = 0x3004 + 0x100*p（复位 `0x111E01E0`）** — RM p.413：

| 位 | 名称 | 语义 |
|---|---|---|
| 31:24 | `WAKEUP_TIME_1000_Pp` | 1000M LPI 唤醒时间（µs） |
| 23:16 | `WAKEUP_TIME_100_Pp` | 100M LPI 唤醒时间（µs） |
| 15:4 | `LPI_THRESH_Pp` | 空闲超过该阈值后自动进 LPI |
| 0 | `LPI_MODE_EN_Pp` | 1=立即进 LPI（不等阈值） |

**PMSR_Pp = 0x3008 + 0x100*p（RO）** — RM p.414：`EEE1G_STS` bit7、`EEE100_STS` bit6、
`RX_FC_STS` bit5、`TX_FC_STS` bit4、`MAC_SPD_STS` bit3:2、`MAC_DPX_STS` bit1、`MAC_LNK_STS` bit0。

**PMCR 的 EEE 位** — RM p.410–411：`FORCE_MODE_EEE100` bit26、`FORCE_MODE_EEE1G` bit25、
`FORCE_EEE1G` bit7、`FORCE_EEE100` bit6。

### 8.2 冻结契约映射

- **无槽。** 冻结核心的 `switch_port_ethtool_ops`（`switch_port.c:2347-2362`）只有
  `get_drvinfo`/`get_link`/`get_eeprom*`/`get_pauseparam`/`set_pauseparam`/`self_test`/
  `get_strings`/`get_ethtool_stats`/`get_sset_count`/`get_link_ksettings`/`set_link_ksettings`/
  `get_fecparam`/`set_fecparam`——**没有 `get_eee`/`set_eee`**。
  `switch_phy_ops`（`switch.h:52-78`）也没有 EEE 槽。
- 因此 **EEE 需要 S-1**（新增 `switch_type` 槽，或扩 `switch_phy_ops`）。
- 官方 `net` 写 `0x3004` 只有 1 处（`$N/0x6e180.c:88-101`），且该函数 `FUN_0006e180`
  是 **per-port queue→port 映射表** 的登记器（参数是 queue/port/weight），
  `0x3000` 的 bit8–15/bit24–31 与 `0x3004` 的 bit16–31 被当作队列表命令字使用。
  **即 `0x3000/0x3004` 在本板被官方复用为队列表命令口，不是 EEE 控制。**
  这是 C23 最重要的冲突发现。

### 8.3 风险与未知

- 风险 **B**：`PMEEECR` 与官方 `net` 的队列表命令口**同地址**（0x3004），
  内核若写 `LPI_THRESH` 会破坏 `net` 的队列映射编程。必须先确认 `net` 何时写
  （`0x6e180` 的调用者是 `0x708d0`，后者被 `0x71f04`（ACL 装载）调用；ACL 装载又只被
  虚表 `0x1aa2c0` 引用——整条链在 variant 39 是否激活需实测）。
- 未知：①`FUN_0006e180` 的 `param_2 + 0x68` 是“是否写硬件”的开关（`cVar1`），
  该开关在 variant 39 上是否为真未验证；②上游 DSA 对 EN7528 明确禁 EEE
  （`mt7530.c:3115-3122`），EN7581 是否同样需禁用；③我方 `en7581_gsw.c` 的
  `gsw_mt7531_gpio_pll_eee()` 已把 `MDIO_AN_EEE_ADV=0`（`en7581_gsw.c:1010-1018`），
  与 C23 目标**相反**，若要实现 EEE 必须先撤销这一句。

---

## §9 C24 — 环路检测（LPDET）

### 9.1 寄存器与位域（RM p.425–428；功能 p.407）

**重要地址修正**：用户给的 `LPDET_CTRL 0x30b0 / SA_MSB 0x30b4 / SA_LSB 0x30b8 / RXSA_MSB 0x30c0`
与 RM 的 MAC 寄存器总表（p.408）**不符**。RM 的实际布局：

| 地址 | 名称 | 说明 |
|---|---|---|
| 0x30B0 | `PFC_CTRL` | PFC 控制（不是 LPDET） |
| 0x30B4 | `PFC_AUTO_SYNC_DLY_SEL` | PFC 自动同步延时 |
| 0x30B8 | `SGMII_2P5G_SPD_CTRL` | SGMII 2.5G 速度状态/强制 |
| **0x30C0** | **`LPDET_CTRL`** | 环路检测控制（复位 `0x00130000`） |
| **0x30C8** | **`LPDET_SA_MSB`** | 检测帧 SA[47:32]（复位 `0x88740180`） |
| **0x30CC** | **`LPDET_SA_LSB`** | 检测帧 SA[31:0]（复位 `0x00000001`） |
| **0x30D0** | **`LPDET_RXSA_MSB`** | 收到帧的 `LPDET_RXPORT` bit23:20 / `LPDET_SRCPORT` bit19:16（RO） |

**LPDET_CTRL 0x30C0 位域**：

| 位 | 名称 | 语义 |
|---|---|---|
| 30:24 | `LPDET_EN6..EN0` | 每用户口使能（bit30=P6 … bit24=P0） |
| 23 | `LPDET_PERIOD_EN` | 0=广播风暴触发，1=周期触发 |
| 22 | `LPDET_ALARM_EN` | 1=检测到环路时输出 2 kHz 告警与 LED |
| 21 | `LPDET_PASS` | 0=检测帧被阻塞，1=放行到 packet memory |
| 20 | `LPDET_PERIOD` | 0=125 µs，1=1000 ms |
| 19 | `LPDET_LED_RATE` | 0=2 Hz，1=4 Hz |
| 18:16 | `LPDET_THRESHOLD` | 2 kHz 告警复位前允许的丢帧数 |
| 15 | `LPDET_ST_LOOP` | RO，1=LOOP 态（发且收到检测帧） |
| 14 | `LPDET_ST_BCST` | RO，1=BCST 态（发但未收到） |
| 6:0 | `LPDET_ALARM6..ALARM0` | 每端口检测到环路的 W1C 状态（写 `ALARM0` 清） |

功能描述（RM p.407）：使能后 MAC 在**广播风暴发生时**向各口广播环路检测帧；
若某口收到自己刚发的检测帧，即判定该口存在环路。

### 9.2 冻结契约映射

- **无槽。** 冻结核心只有 `link_changed/+0x80`、`set_stp/+0x90`、`set_bridge/+0x98`，
  没有任何“环路检测”语义。
- 官方 `net` 无 0x30B0/0x30C0 的 0x89F9 写点（本波穷举常量表，0x30B0/0x30C0 为 0）；
  `net` 的 `loop-protect`/`loop-detect` 是 RouterOS 的软件环路保护
  （CDB 有 `loop-protect`/`loop-protect-status`/`loop-detect` 字符串，但那是
  `/interface/ethernet` 的软件功能，与 MT7531 硬件 LPDET 无关）。
- **需要 S-1。**

### 9.3 风险与未知

- 风险 **B**：LPDET 会往线上**主动发检测帧**（默认 SA 是 `88:74:01:80:00:01`），
  在现网注入未知组播/广播；若 `LPDET_PASS=0` 这些帧会被阻塞，可能触发对端
  storm control。
- 未知：①`LPDET_PASS` 的“packet memory”指哪一侧（ ingress 还是 egress），RM 未写；
  ②`LPDET_RXSA_MSB` 只有 8 位有效（`RXPORT`+`SRCPORT`），**没有 RXSA_LSB 寄存器**——
  即硬件只回报“哪个口收到、原始源口是谁”，不回报完整 SA；③检测帧的 EtherType/
  MAC DA 是什么（RM 只说“loop detection frame”，未给帧格式）；④ `LPDET_EN6` 与
  `LPDET_EN0` 的 bit 排列（RM 写 EN6 在 bit30、EN0 在 bit24）与 port 编号是否
  一一对应需实测。

---

## §10 C25 — 802.1x 端口 / MAC / Guest VLAN（RM §2.5.2、§2.6）

### 10.1 寄存器与位域

**VTC 0x14（VLAN TAG Control，复位 `0x000000FF`）** — RM p.26：
bit7:0 `GUEST_MEM`——**“无法通过 802.1x 认证的帧所使用的 VLAN 成员图”**。
这是 Guest VLAN 的唯一硬件寄存器。

**PSC_Pp 0x200C + 0x100*p（Port Security Control，复位 `0x000FFF00`）** — RM p.72–73：

| 位 | 名称 | 语义 |
|---|---|---|
| 31:20 | `SA_LRN_CNT` | RO，已学 SA 数 |
| 19:8 | `MAC_SA_LRN` | 允许学习的最大 SA 数（0=禁用学习，0xFFF=无限） |
| 5 | `SA_CNT_EN` | SA 计数使能 |
| 4 | `SA_DIS` | 禁止源 MAC 学习 |
| **3:2** | **`SA_LOCK`** | 00=不校验；01=SA 未命中直接丢；10=SA 未命中转发到 `PCR.PORT_MATRIX`；**11=SA 未命中转发到 `VTC.GUEST_MEM`** |
| **1** | **`TX_PORT_LOCK`** | 1=禁止发送（PAE 帧不受影响） |
| **0** | **`RX_PORT_LOCK`** | 1=禁止接收（PAE 帧不受影响） |

**BPC 0x24（BPDU and PAE Control，复位 `0x0C100A10`）** — RM p.31–32：
`PAE_BPDU_FR` bit25、`PAE_EG_TAG` bit24:22、`PAE_LKY_VLAN` bit21、`PAE_PRI_HIGH` bit20、
`PAE_MIR` bit19、`PAE_PORT_FW` bit18:16；BPDU 侧 `BPDU_BPDU_FR` bit9、`BPDU_EG_TAG` bit8:6、
`BPDU_LKY_VLAN` bit5、`BPDU_PRI_HIGH` bit4、`BPDU_MIR` bit3、`BPDU_PORT_FW` bit2:0。

**RGAC1 0x28 / RGAC2 0x2C** — RM p.33–37：`R01`/`R02`（RGAC1）与 `R03`/`R0E`（RGAC2）
的 BPDU/PAE 处理位（`R01_BPDU_FR` bit9、`R01_PORT_FW` bit2:0 等），分别对应
`01:80:C2:00:00:01/02/03/0E` 四个保留 MAC。

**SYS_INT_EN/STS 0x7008/0x700C** — RM p.735–740：`ARL_SEC_TAG_INT` bit30、
`ARL_SEC_VLAN_INT` bit29、`ARL_SEC_IG1X_INT` bit28（W1C）——“ARL Security 1G Interrupt”
即 802.1x 认证失败/安全违规的中断。

**ACL 编程通道**：`VTCR 0x90` 的 `FUNC` 字段（RM p.49）：
4=读 ACL 表、5=写 ACL 表、8=读 ACL Mask、9=写 ACL Mask、10=读 ACL Rule Control、
11=写 ACL Rule Control、12=读 ACL Rate、13=写 ACL Rate；数据经 `VAWD1..VAWD8`
（0x94/0x98/0xE0–0xF4）。ACL Rule Control 的 `PORT_FW`（TO_CPU）、`MIR_EN`、
`PRI_USER`、`PORT_EN`、`EG_TAG`、`LKY_VLAN`、`SA_SWAP`、`DA_SWAP` 等位见 RM p.20–21。

### 10.2 冻结契约映射

- **PAE/BPDU trap 已有**：`gsw_trap_frames()`（`en7581_gsw.c:587-620`）把
  `BPC.PAE_*`、`BPC.BPDU_*`、`RGAC1.R01/R02`、`RGAC2.R03/R0E` 全部设为
  `*_BPDU_FR=1` + `*_PORT_FW=TO_CPU_ONLY` + `*_EG_TAG=DISABLED`。
  这部分**已经对齐官方 DSA 的 `mt753x_trap_frames()`**（`mt7530.c:1283`）。
- **Guest VLAN / port lock / SA_LOCK 无写入者**：
  - `VTC.GUEST_MEM`：`gsw_setup_vlan0()`（`en7581_gsw.c:576-585`）只写 `VAWD1/VAWD2`，
    不写 `VTC`（0x14）。
  - `PSC.SA_LOCK`/`TX_PORT_LOCK`/`RX_PORT_LOCK`：`en7581_gsw_port_set_opts()` 只写
    `SA_DIS`（bit4），其余位不碰。
  - `PSC.MAC_SA_LRN`/`SA_CNT_EN`：无写入者。
- 因此 **C25 的 802.1x 部分需要 S-1**；PAE trap 部分已存在、无需再做。
- 官方 802.1x 数据面在 `misc/dot1x.ko`：只有 `dot1x_rx`/`dot1x_fp_rx`/`dot1x_file_ioctl`
  与 `misc_register`，**不碰任何交换机寄存器**（`readelf -sW` 只有 5 个本地函数，
  无 `switch_*`/`ioremap` 符号）。即官方把 802.1x 完全放在 CPU 侧（EAPOL 上送 +
  软件授权），交换机只提供 PAE trap 与 `PSC` 的锁定位。

### 10.3 风险与未知

- 风险 **C**：`SA_LOCK=2'b11` 会把未认证帧整体重定向到 Guest VLAN，改变现网
  转发；`TX/RX_PORT_LOCK` 会直接断流。
- 未知：①**Guest VLAN 的 VID 从哪来**：`VTC.GUEST_MEM` 只是成员图，RM 未说配套
  VID；②CDB 中**没有** `guest-vlan` 字符串（只有 `isolation-leakage-profile` 等），
  说明 RouterOS 可能不用硬件 Guest VLAN；③`ARL_SEC_IG1X_INT` 的“1G”是指 802.1X
  还是“1 Gbps”未明（RM 只写“ARL Security 1G Interrupt”）；④ACL 表编程在 variant 39
  是否被 `net` 使用——`net` 有 `FUN_00071f04`（ACL 装载）→ `FUN_000708d0` →
  `FUN_0006e180`/`FUN_0006e4f0`，经虚表 `0x1aa2c0` 引用，但该虚表属 S17 家族
  （`net` 字符串有 `S16SwitchOps`/`S17SwitchOps`），**variant 39 是否走它需实测**。

---

## §11 官方 `net`（variant 39 / MediatekSwitchOps）到底写了哪些寄存器（本波穷举结果）

这一节是本波最重要的横向证据：它决定了每个包在“官方行为对齐”口径下是否真的需要做。

### 11.1 方法

- 对 `$N/*.c` 全量抽取 `FUN_000603d4(handle, REG, ...)`（0x89F9 写）与
  `FUN_00060384(handle, REG)`（0x89F8 读）的**第二实参常量**，去重。
- 再对每个关注寄存器做 16/32 位立即数全文检索（`net` 为 ARM32 小端）。
- 结果（写寄存器全集，去重后 92 个常量）：`0x34 0x3c 0x40 0x44 0x50 0x54 0x58 0x80
  0xc 0xf 0x249 0x400 0x404 0x408 0x40c 0x410 0x414 0x500 0x501 0x502 0x600 0x604
  0x608 0x60c 0x610 0x614 0x1300 0x13c2 0x1700 0x1c00 0x2020–0x2030 0x3000 0x3004
  0x3010 0x3020 0x3024 0x3030 0x3034 0x3040 0x3044 0x3048 0x3060 0x3064 0x3080
  0x3088–0x309c 0x4000 0x4030–0x403c 0x4050–0x4074 0x6004 0x6020–0x602c
  0x6040–0x6068 0x6100 0x6104 0x6110 0x6140 0x6150–0x615c 0x8000 0x8001 0x8004
  0x8005 0x8800 0x9800 0x9fff 0xa008`。

### 11.2 与 C17–C25 的交集（**这是关键结论**）

| 包 | 目标寄存器 | `net` 写点 | 结论 |
|---|---|---|---|
| C17 | 0x201C、0x2030–0x2038 | **0** | 官方不下发风暴阈值 |
| C18 | 0x18、0x1C、0xD0、0xD4、0x2008 | **0** | 官方不用硬件 IGMP snooping |
| C19 | 0x100–0x120 | **0** | 官方不用硬件 trunking |
| C20 | 0x58–0x70（PIM） | **0** | 官方不用硬件 DSCP 映射 |
| C21 | 0x2010（PVC） | **0** | 官方不用硬件 leaky VLAN |
| C22 | 0x1000–0x1090（MMSCR） | **0**（0x1000/0x1090 仅作为无关函数地址出现） | 官方不用每队列整形；端口级 ERLCR 由 `net` 自己算但走 **0x89F3 ioctl**（`FUN_0008f9bc` 的 `port*0x100+0x104` 是 S17 家族，不是本板） |
| C23 | 0x3004（PMEEECR） | **2 处**（`0x6e180.c:88,99`） | **不是 EEE**：`FUN_0006e180` 是 queue→port 映射表登记器，0x3004 被当队列表命令字用 |
| C24 | 0x30B0/0x30C0 | **0** | 官方不用硬件环路检测 |
| C25 | 0x14（VTC）、0x200C（PSC） | **0** | 官方不用硬件 Guest VLAN / port lock；PAE trap 由 DSA 初始化路径（`gsw_trap_frames`）完成 |

**推论（R-10，置信度高）**：在本板官方栈里，C17–C25 这九个包**全部不在硬件上实现**——
RouterOS 用软件（`/interface/bridge` 的 `igmp-snooping`、`/interface/ethernet` 的
`loop-protect`、`/interface/bonding`、`/ip/firewall/mangle` 的 DSCP 处理等）完成。
这与 `wp12e` 的结论（40 个 `/switch` 子菜单中 38 个平台不适用）一致：
`net` 的 Music/S1 扩展页才承载这些功能，而 variant 39 不挂载它们。

**因此本波对下一波的建议口径**：
- **对齐官方**：C17/C18/C19/C20/C21/C23/C24/C25 的硬件实现**都不应做**
  （做了反而与官方二进制行为不一致，违反 R-01）。
- **唯一例外**：C22 的端口级 `ERLCR` 已经做了（`wp12c2`），因为 `net` 通过
  0x89F3 下发速率（kbps），这是官方真实在用的通道。
- 若用户明确要求“超出官方奇偶”的扩展，则按 §0 表的 S-1 需求逐项立项。

### 11.3 官方 `net` 真正在用的交换机寄存器（供对照，非本波交付范围）

- **ARL/ATU**：0x40/0x44（VLAN 表读写）、0x50/0x54/0x58（VLAN 表命令 + 数据）、
  0x600/0x604/0x608/0x60c/0x610/0x614（S16/S17 家族 VLAN）——`FUN_00066b44`/`0x6874c`/
  `0x68864`/`0x6a430`，**均被 variant>0xd 门挡掉**（`wp12s` §2.2）。
- **每端口 ARL**：0x2020–0x2030（`FUN_00061da4:270-274`）——每端口 5 个寄存器直写，
  语义未定（RM 里 0x2020–0x2030 是 `STAG01..BSR_EXT1`，但 `net` 的用法（写
  `param_3+0x154..0x164` 五个字段）与 STAG/BSR 不符，疑为 **S17 家族**的端口属性块）。
- **MAC 块**：0x3000/0x3004（queue→port 表）、0x3010/0x3020/0x3024/0x3030/0x3034/
  0x3040/0x3044/0x3048（8 个队列的映射）、0x3060/0x3064/0x3080–0x309c（ACL/表命令）、
  0x6100/0x6104/0x6110/0x6140/0x6150–0x615c（端口属性/镜像/采样）。
- **QoS 表**：0x4030–0x403c、0x4050–0x4074（`FUN_0007a69c`/`0x7d734` 等）。
- **ACL 表**：0x6040–0x6068、0x6020–0x602c（`FUN_00071f04`/`0x708d0`，经 S17 虚表）。
- 这些都不属于 C17–C25，但说明**官方 `net` 确实有大量 0x89F9 直写**，只是写的不是
  本波九个包的目标寄存器。

---

## §12 最高价值三包（按“能落地 + 与官方一致 + 风险可控”排序）

### 第一名：C22 每队列 max-min 整形（**只做 MMSCR 增量，ERLCR 已完成**）

**理由**：
1. **唯一有官方真实通道的包**：`net` 通过 0x89F3/0x89F2 下发端口速率（kbps），
   `wp12c2` 已把 `ERLCR` 打通并 QEMU 验证；MMSCR 是同一 SCH 块的自然延伸，
   寄存器语义在 RM p.177–210 有完整位表，且 `wp12c2` 已建立
   `EN7581_GSW_SCHED_START/END` 区间守卫可直接复用。
2. **不改变现网转发**：MMSCR 只在显式配置队列速率时生效（`MIN_RATE_EN`/`MAX_RATE_EN`
   复位为 0），空配置下与今天行为完全一致——风险可控。
3. **S-1 成本最低**：`switch_type` 的 `+0x48 set_bandwidth` 已有 `tx`/`rx` 两个 u32，
   可把 `rx` 解释为“per-queue 速率向量”的索引，或新增一个 `set_queue_bandwidth` 槽
   （S-1 只需一个槽，不需要改 `switch_core.c` 的既有调用点）。
4. **未知项最少**：RM 给了完整编码公式（漏桶/令牌桶），`wp12c2` 已验证 ERLCR 的
   同一套公式在 QEMU 下可读写。

**落地建议**：先只做 `MMSCR_Pj.MIN_MAX_TB_EN` + `MMSCR0/1_QiPj` 的漏桶模式
（EXP/MAN），令牌桶模式（`MMSCR2/3_QiPj` 的 17 位 CIR）留第二期；
QEMU 门禁沿用 `wp12c2` 的 `vzalloc(0x8000)` GSW 窗口方案。

### 第二名：C25 802.1x（**只做 PSC 的 SA_LOCK / PORT_LOCK，Guest VLAN 缓做**）

**理由**：
1. **PAE trap 已经在跑**（`gsw_trap_frames()`），C25 的“PAE 帧上送 CPU”这一半
   **零成本**——只需在文档里确认它已覆盖 802.1x 的 EAPOL 上送。
2. **PSC 的 `SA_LOCK`/`TX_PORT_LOCK`/`RX_PORT_LOCK` 是纯增量**：`PSC` 已被
   `en7581_gsw_port_set_opts()` 用 `gsw_rmw(...SA_DIS...)` 读改写，加三个位不改变
   既有语义；`SA_LOCK=2'b01`（未命中即丢）不需要 `VTC.GUEST_MEM`，可以先做。
3. **官方 `dot1x.ko` 不碰寄存器**，说明 802.1x 的“授权”在 CPU 侧；交换机只需提供
   port lock 与 PAE trap——这正是 C25 的最小内核面。
4. **风险可控**：`SA_LOCK` 默认 0（不校验），`PORT_LOCK` 默认 0（放行），
   空配置下行为不变。

**落地建议**：`SA_LOCK=2'b01` + `TX/RX_PORT_LOCK` 先做；`SA_LOCK=2'b11`（Guest VLAN）
必须等 `VTC.GUEST_MEM` 的 VID 来源查清（见 §10.3 未知①），否则会把未认证帧导到
VID 0。

### 第三名：C21 Leaky VLAN（**只做 UC/MC/BC 三位，PT_VPM 不做**）

**理由**：
1. **寄存器最简单**：三个位（`PVC` 的 UC=bit2、MC=bit3、BC=**bit13**，按 RM p.74；
   SDK 的 bit4=BC 是 MT7530 遗留），复位全 0，纯增量；`PVC` 已被
   `port_add_vlan` 用 `gsw_rmw` 读改写，加三位不破坏既有 `ACC_FRM`/`EG_TAG`。
2. **与 `set_opts` 语义天然相邻**：`+0xa8` 已经在管“泛洪/学习”，leaky VLAN 是
   “跨 VLAN 泛洪”的开关，放在同一槽的 `opts` 位图里语义自洽（`port->opts` 是 u16，
   目前只用了 bit0/2/3/4，还有空位）。
3. **官方 `net` 不用**，所以做了也不会与官方冲突（属于“超出官方奇偶”的扩展，
   需用户授权）。
4. **风险最低**：只影响带 VLAN 的广播/组播/单播是否跨组，默认关闭。

**落地建议**：`+0xa8 set_opts` 扩三个 opts 位（bit8/9/10），写 `PVC` 的
`UC_LKYV_EN`(bit2)、`MC_LKYV_EN`(bit3)、`BC_LKYV_EN`(**bit13，按 RM**)。
`IPM_LKYV_EN`(bit4) 与 `PT_VPM`(bit12) **先不做**——前者被 `MC_LKYV_EN` 覆盖
（RM 注），后者无 RM 依据。上板后先写 bit13 验证广播 leaky 生效，再决定是否需要 IPM。

**为什么不是 C17/C19**：C17 的寄存器最多（每口 4 个 BSR + EXT），但官方完全不用、
且 `net` 的 `storm-rate` 属性无下发路径——做了是纯扩展；C19 虽然分组已由 PTGC
复位值证实，但 6.18 bonding 没有事件源（`switch_bond_*` 无调用者），落地成本最高、
风险最大（会打开死代码路径）。

---

## §13 遗留未知汇总（R-10 清单，供下一波立项）

| 编号 | 未知项 | 影响包 | 建议裁定方式 |
|---|---|---|---|
| U-1 | `net` 的 `storm-rate`/`limit-*` 属性在 variant 39 是否下发 | C17 | 板级 `0x89F9` 抓包 / 官方整机 transcript |
| U-2 | `BSR_EXT1/2/3` 三者的用途差异 | C17 | 板级逐寄存器写读 |
| U-3 | 硬件 IGMP snooping 与 bridge2 MDB 的职责边界 | C18 | 需用户裁定（官方不用硬件） |
| U-4 | ~~trunk 分组来源~~（**已闭环**：PTGC 复位值即 (0,1)/(3,4)/(5,6)） | C19 | 无需再查；仅需确认 `EN=1` 的时机 |
| U-5 | 6.18 `bonding.ko` 缺 `switch_bond_*` 调用 | C19 | 需给 bonding 打厂商补丁（S-1 级改动） |
| U-6 | `PIM` 基址 0x58–0x70 vs 用户给的 0x64–0x80 | C20 | 已按 RM 裁定为 0x58–0x70 |
| U-7 | `PVC` bit13=`BC_LKYV_EN` / bit4=`IPM_LKYV_EN`（RM 已明确；SDK 的 bit4=BC 是 MT7530 遗留） | C21 | 板级写 bit13 验证广播 leaky；写 bit4 验证 IP 组播 leaky |
| U-8 | `PT_VPM`（bit12）是否存在 | C21 | 板级读 `0x2010` 复位值（已读 `0x810000C0`，bit12=0，无法区分） |
| U-9 | `MMSCR_Pj` bit31:1 是否保留 | C22 | 板级写读 |
| U-10 | `net` 的 `FUN_0006e180` 在 variant 39 是否真写 `0x3004` | C23 | 板级 kprobe / `0x89F9` 抓包 |
| U-11 | EN7581 是否像 EN7528 一样需要禁 EEE | C23 | 板级链路稳定性测试 |
| U-12 | LPDET 检测帧的 EtherType/MAC DA | C24 | 板级抓包 |
| U-13 | Guest VLAN 的 VID 来源 | C25 | 查 RouterOS `/interface/ethernet switch` 的 802.1x 配置模型 |
| U-14 | `ARL_SEC_IG1X_INT` 的“1G”含义 | C25 | RM 无更多说明；按“802.1X”解 |

---

## §14 交付清单与自检

- 本文件：`$S/switch/wp12af_next_packages_register_facts.md`
- 校验和：`$S/switch/SHA256SUMS.wp12af`
- 自检：
  - [x] 所有寄存器地址均标注 RM 页码或源文件行号
  - [x] 所有“冻结调用者”判定均引用 `$R/switch/` 的具体文件:行
  - [x] 所有与用户给定值不一致处均已显式标出并给出 RM/SDK 依据：
        **PIM 基址**（RM 为 0x58–0x70，非 0x64–0x80）、**LPDET 地址**（RM 为
        0x30C0/0x30C8/0x30CC/0x30D0，非 0x30B0/0x30B4/0x30B8/0x30C0）、
        **PVC 的 BC_LKYV_EN**（RM 为 bit13，SDK 的 bit4 是 MT7530 遗留）、
        **PT_VPM**（RM 无此位）；
        而 **trunk 分组 (P0,P1)(P3,P4)(P5,P6) 经 PTGC 复位值逐位解码后
        确认与用户给定值一致**（详见 §4.1/§4.3）
  - [x] 每个包均给出“是否需要 S-1”的明确结论
  - [x] 未修改任何既有文件；未构建；未上板；未 git
- 与既有文档的关系：
  - 本文件的 C22 结论与 `wp12c2_rate_limit_impl.md` 一致（ERLCR 已实现，MMSCR 未做）；
  - 本文件的 C25 PAE trap 结论与 `wp12ac_kernel_offload_gap_inventory.md` §3.1 一致
    （`gsw_trap_frames()` 已覆盖）；
  - 本文件 §11 的“官方 net 不写 C17–C25 寄存器”是**新增证据**，此前 `wp12s`/`wp12e`
    只做了处理器家族层面的判定，未做寄存器级穷举。
