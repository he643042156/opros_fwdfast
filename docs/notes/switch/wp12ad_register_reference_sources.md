# WP12ad — 寄存器权威参考资料登记（MT7531 手册 + MTK 原厂驱动 + 上游 DSA 交叉核对）

- 日期：2026-12-03
- 角色：F5（文档更正 + 证据登记）
- 范围：只读核对 + 新建证据文档；**未上板**、**零构建**、**零 git**。
- 触发原因：`wp12z` 把 `0x6000–0x60ff` 误称为「MT7530/MT7531 Music 引擎命令窗口」，
  该命名已被 MT7531 参考手册 §1.1 与 MTK 原厂驱动 `mt753x_regs.h` 证伪。本文把两份
  权威来源登记进证据链，并给出与上游 DSA 头文件的三方交叉核对。
- 路径约定：`$S` = `/home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod/realdevice_merge/staging/wp12`。

---

## 0. 结论速览

| 项 | 结论 |
|---|---|
| `0x6000–0x61ff` 是什么 | **Port 6 SGMII 寄存器块**（手册 §1.1 顶层内存映射，512 B）。**不是**「Music 引擎」。 |
| 「Music」是什么 | RouterOS 用户态内部代号（`MusicSwitchOps`/`switchmusic.cpp`/`/nova/store/net/music/`）。830 页手册里出现 **0** 次。 |
| MTK 原厂驱动是否定义 `0x6000` | **否**（`mt753x_regs.h` 全文 `grep -c 0x6000` = 0），与手册一致。注意：RouterOS 的 `mtk_eth.ko` 有 `0x6004` 立即数，但那属于 `mediatek,sgmiisys` syscon（另一基址），不是 GSW 窗口，见 §5.5。 |
| MTK 原厂驱动是否定义 ERLCR | **否**（`grep -ic erlcr` = 0；`0x1040`/`0x10e0` 也不出现）。ERLCR 只在手册 §3 与上游 DSA 中定义。 |
| 上游 DSA 是否定义 SGMII Port 6 | **是**（`MT7531_SGMII_REG_BASE(p) = 0x5000 + (p-5)*0x1000`，Port 6 → `0x6000`），与手册 §1.1 一致。 |
| 三源之间发现的实质性不一致 | **2 处**（Port 6 SGMII 无逐寄存器表；MTK `mt7531.c` AN 模式函数端口索引混用）+ **1 处**最小字段差异（`PT_VPM` BIT12）。见 §4。 |

---

## 1. 来源 A — MT7531 Reference Manual for Development Board（BananaPi 版）

### 1.1 文件身份

| 字段 | 值 |
|---|---|
| 标题 | MT7531 Reference Manual for Development Board |
| 版本 | 1.0（Document Revision History: 2019-09-05 Initial Release） |
| 页数 | **830**（PDF 页脚 "Page N of 830"；`pdftotext` 提取得到 831 个 form-feed 分段，末段为空尾） |
| 版权行 | © 2019 MediaTek Inc. — "MediaTek Confidential Release for BananaPi" |
| 本地 Windows 路径 | `E:\project\ipq_router\doc\MT7531_switch_Reference_Manual_for_Development_Board.pdf` |
| 文件大小 | 10,702,407 B |
| **sha256** | **`1bf2feba2cbb09ea88ef1559bee324a6ed77ef83f8bf66f5e2c7612c27604e33`** |
| 哈希计算方式 | Windows 侧 `sha256sum` 与 `certutil -hashfile … SHA256` 两法一致；服务器侧无该文件副本（`find /home/free -iname "*MT7531*"` 为空），故记录的是 Windows 本地件哈希，PDF 本身未上传服务器 |
| 提取方式 | `pdftotext -layout` 与 `pdftotext -raw` 双模式；所有页码引用均为 **PDF 页脚页码**，非打印页码 |

> 同目录另有 `MT7531_Datasheet.pdf`（41 页，sha256
> `042054d7e2ebd25444a6f0f58072b54336d80a2ae2dd6e631a8a66443fe8248a`）。数据手册
> 只到引脚/封装/电气特性级别，**不含寄存器映射**，本文不作为寄存器依据；仅在
> §1.4 作为「Port 5/6 SGMII 是 2 个独立 SerDes」的旁证引用。

### 1.2 §1.1 Top memory map（PDF 第 6 页，逐字）

> 手册原文（`pdftotext -raw`，去水印后）：

```
1 Memory Map
1.1 Top memory map
The top level memory map is shown as table below. For more memory information, please refer the
section "Buffer Management Unit".

Start Address  End Address  Size   Registers
0x0000         0x0fff       4096   ARL registers
0x1000         0x10ff        256   Scheduler registers
0x1100         0x1fff       3840   BMU registers
0x2000         0x20ff        256   Per-port ARL registers
0x3000         0x30ff        256   MAC registers
0x4000         0x47ff       2048   MIB registers
0x5000         0x51ff        512   Port 5 SGMII registers
0x6000         0x61ff        512   Port 6 SGMII registers
0x7000         0x77ff       2048   Switch system control registers
0x7800         0x79ff        512   Top registers
0x7c00         0x7eff        768   I/O registers
```

排版说明：`-layout` 模式下该表因跨栏水印出现列错位（`0x6000 0x61ff` 与
"Port 6 SGMII registers" 被拆到不同行），`-raw` 模式恢复为上面这张完整表。
两种模式在「`0x6000–0x61ff` = Port 6 SGMII registers」这一事实上**一致**。

### 1.3 章节索引（章 → PDF 页码区间）

| 章 | 标题 | 起始页 | 结束页 | 备注 |
|---|---|---|---|---|
| 1 | Memory Map | 6 | 6 | §1.1 Top memory map（上表）；§1.2 GPHY memory map 仅一句话指向第 11 章 |
| 2 | Address Resolution Logic (ARL) | 7 | 175 | §2.6 ACL（19–21）；§2.7.1 ARL Register（22–65，`0x0000–0x0120`）；§2.7.2 ARL Port-Based Register（66–175，`0x2000–0x2658`） |
| 3 | Scheduler (SCH) | 176 | 332 | §3.3.1 SCH Register（177 起，`0x1000–0x1690`）；`ERLCR_P0..P6` 在 199/207 起，`GERLCR` 在 207 |
| 4 | Buffer Management Unit (BMU) | 333 | 405 | §4.3.1 BMU_FC Register（334 起，`0x1800–0x1ffc`，`IRLCR_Px`/`MMDPR_*`/`FPC_*`） |
| 5 | Media Access Controller (MAC) | 406 | 504 | §5.3.1 MAC Register（408 起，`0x3000–0x364c`，`PMCR/PMEEECR/PMSR/PINT_*/Px_DBG_CNT/PFC_*/GMACCR/SMACCR/CKGCR/GPINT_*`） |
| 6 | Management information base (MIB) | 505 | 711 | §6.2.1 Table 6-1 计数器总表（505–506）；§6.3 寄存器（507 起，`0x4000–0x4ff4`） |
| 7 | Serial Gigabit Media Independent Interface (SGMII) | 712 | 730 | §7.3 AN/force 设置步骤（712–713）；§7.4 `sgmii_reg_0`（`+0x5000`，713–729）、`sgmii_reg_phya_0`（`+0x5100`，729–730）。**Port 6 块无逐寄存器表**（见 §4.1） |
| 8 | Switch System Control | 731 | 755 | §8.3.1 EEPROM 格式（731）；§8.4 `SYS`（`+0x7000`，732 起，`SYS_CTRL/SYS_INT_EN/SYS_INT_STS/PMDC_CFG/PHY_POLL/PHY_IAC/PSR_*/PAUSE_CAP/EEPR_*`） |
| 9 | TOP | 756 | 759 | §9.2 `TOP`（`+0x7800`）：`STRAP`(0x7800)、`SWSTRAP`(0x7804)、`LED_SRC`(0x7818)、`CREV`(0x781c) |
| 10 | GPIO Controller (GPIO) | 760 | 804 | §10.3 `GPIO`（`+0x7c00`：`GPIO_DIR1/DOUT1/DIN1/DBG/RSV1`）；`IO_CFG_IOLT1/2`、`IO_CFG_IOLB`（`0x7d00`–`0x7fxx`） |
| 11 | GPHY | 805 | 830 | §11.1 `gephy_all`（base `+0`，Clause-22 寄存器 `Reg00h–Reg1Eh` + dev1Fh 扩展页） |

> 页码均以 PDF 页脚 "Page N of 830" 为准。章节起始页已逐页用 `pdftotext -f N -l N`
> 复核（第 6/7/176/333/406/505/712/731/756/760/805/830 页均命中对应章标题）。

### 1.4 手册里关于 Port 5 / Port 6 SGMII 的全部相关陈述

- §1.1：`0x5000–0x51ff` = "Port 5 SGMII registers"，`0x6000–0x61ff` = "Port 6 SGMII
  registers"，各 512 B（上表）。
- §5.3.1：`0x30B8 SGMII_2P5G_SPD_CTRL`（PDF **424–425 页**）同时含
  `P5_SGMII_2P5G_SPD_STS`(bit4)、`P6_SGMII_2P5G_SPD_STS`(bit5)、
  `FORCE_P5_SGMII_2P5G_SPD`(bit2)、`FORCE_P6_SGMII_2P5G_SPD`(bit3) 等**成对**的
  P5/P6 位，证明 MT7531 有**两个独立的 SGMII 实例**（Port 5 / Port 6）。
- §7.3 的 AN/force 设置步骤只给出 **Port 5 基址**的写法（`0x50E8`/`0x5128`/`0x5020`/`0x5000`），
  没有重复给出 `0x60xx` 版本。
- 数据手册（`MT7531_Datasheet.pdf`）第 23 页特性表：「2-port SGMII@2.5Gbps (7531AE) /
  1-port SGMII@2.5Gbps + 1-port MII/RGMII (7531BE)」，与「两个 SGMII 实例、Port 6
  在 BE 上仍存在」一致。

### 1.5 「Music」出现次数（可复现的否定证据）

在 `pdftotext -layout` 全文（60,627 行）上：

```
grep -ic music          -> 0
grep -ic 0x6020         -> 0
grep -c  0x6000         -> 1     （仅 §1.1 地址表）
grep -c  0x61ff         -> 1     （仅 §1.1 地址表）
grep -ic erlcr          -> 16    （全在 Scheduler 章）
grep -c  VTCR_FUNC      -> 0     （手册不用这个宏名，用 "FUNC" 字段名）
grep -c  PPBV           -> 29
grep -c  STAG           -> 210   （大小写不敏感计数为 237）
```

即：**830 页手册中没有任何一处把 `0x6000` 段或任何寄存器块称为 "Music"**。

---

## 2. 来源 B — MTK 原厂 mt753x 驱动（hyphop/openwrt）

### 2.1 文件清单与哈希

本地目录：`E:\project\ipq_router\tmp\mt753x_src\`（Windows 侧；服务器无副本）。

| 文件 | 字节数 | 行数 | sha256 |
|---|---:|---:|---|
| `mt7530.c` | — | 631 | `a08b7c8b602484956e65cb1edab7c05ad691218d085cef782132afbe4d2d9942` |
| `mt7531.c` | — | 918 | `317d2e42e87a5b326a9fdf8b6758de1e96bf615ba368a82381294ce27096f061` |
| `mt7531.h` | 206 | 13 | `c79db19c65597ecbafbafa2b57e3073d976687ca4d33667e96a00227376326e1` |
| `mt753x.c` | 14 | 0 | `d5558cd419c8d46bdc958064cb97f963d1ea793866414c025906ec15033512ed` |
| `mt753x_common.c` | — | 90 | `7e99678fc936e3f6a8d0fee3c568f78f1930516238396c9a8c8ef833489366b4` |
| `mt753x_nl.c` | — | 380 | `14deac7466a3813e35b36926996458f850437fffdea0a45f4add17f914d8f2e4` |
| `mt753x_nl.h` | 835 | 43 | `f399915be2617250be1b9521c2698bcf2b5ec1b2a470f5ac719d38209d2363f6` |
| `mt753x_regs.h` | 7,776 | 294 | `b85962611d9c24be4c755f903db9f1b94ce0fd99f64e4e7ac07d93fbc0c76ec8` |
| `mt753x_swconfig.c` | — | 510 | `0e2ced49c3106a536e60457a31722f618ec18042dcca31e1bcfd3f3d43844752` |
| `mt753x_swconfig.h` | 592 | 29 | `642c01430c90410b56c0eb72f397eed1fc617912c640de25e2b1c4a6d75112ce` |
| `mt753x_vlan.c` | — | 183 | `b428b025413ba8a0ac0f5ea2dfd26d7c2ee40bc2d1468f344af7a4643f8dceb0` |
| `mt753x_vlan.h` | 876 | 40 | `9a2946586e676ee4f7abcb63bcb817e15f1e742f02f492d99b964ea7962453c9` |

**来源完整性提示（重要）**：

1. `mt753x.c` **不是源码**——内容为 14 字节 ASCII `404: Not Found`（`od -c` 复核）。
   这是下载时的 HTTP 404 占位，说明该文件在 hyphop 仓库里的**路径与其它文件不同名**
   （同名文件在其他目录，或该仓库把 `mt753x.c` 命名为 `mt753x_main.c`）。
   **本文对 `mt753x.c` 不做任何断言**。
2. `mt753x.h` **缺失**——`mt7530.c`/`mt7531.c`/`mt753x_common.c` 都 `#include "mt753x.h"`，
   但本地目录没有该文件。因此本驱动**无法编译**，且 `struct gsw_mt753x` 的字段布局、
   `MT753X_NUM_PHYS`/`MT753X_NUM_PORTS` 等宏值无从核对。
3. 因此本文对来源 B 的断言**只限于 `mt753x_regs.h` 与三个 `.c` 文件中可见的常量/寄存器
   使用**，不外推到结构体或编译产物。
4. 若需补全：从 hyphop/openwrt 的 `target/linux/mediatek/files-*/drivers/net/phy/`
   或 `drivers/net/ethernet/mediatek/` 重新取 `mt753x.c` 与 `mt753x.h`；补全后应
   追加哈希到本表并重算 `SHA256SUMS.wp12ad`。

### 2.2 `mt753x_regs.h` 定义的寄存器集（按块）

| 块 | 偏移 | 头文件里的宏 | 覆盖程度 |
|---|---|---|---|
| VLAN/ACL 表访问 | `0x90`/`0x94`/`0x98` | `VTCR`、`VAWD1`、`VAWD2` + `VTCR_BUSY`/`IDX_INVLD`/`VTCR_FUNC_S/M`/`VTCR_VID_S/M` + **12 个 `VTCR_*` 操作码** + `PORT_STAG`/`IVL_MAC`/`EG_CON`/`VTAG_EN`/`COPY_PRI`/`USER_PRI_*`/`PORT_MEM_*`/`S_TAG1_*`/`FID_*`/`VENTRY_VALID`/`S_TAG2_*`/`PORT_ETAG_*` | **完整**（VLAN 项字段齐全；ACL/trTCM 只给操作码，不给表项字段） |
| 端口控制（每端口） | `0x2000 + p*0x100` | `CKGCR`(0x00)、`PCR`(0x04)、`PIC`(0x08)、`PSC`(0x0c)、`PVC`(0x10)、`PPBV1`(0x14)、`PPBV2`(0x18)、`BSR`(0x1c)、`STAG01`(0x20)、`STAG23`(0x24)、`STAG45`(0x28)、`STAG67`(0x2c) + `PORT_CTRL_REG(p,r)` 宏 + `PPBV(p,g)` | **完整**（12 个寄存器全有，字段见下） |
| 端口 MAC（每端口） | `0x3000 + p*0x100` | `PMCR`(0x00)、`PMEEECR`(0x04)、`PMSR`(0x08)、`PINT_EN`(0x10)、`PINT_STS`(0x14) + 全部字段 | **完整**（5 个寄存器 + 字段） |
| 全局 MAC | `0x30e0` | `GMACCR` + `TXCRC_EN`/`RXCRC_EN`/`PRMBL_LMT_EN`/`MTCC_LMT_*`/`MAX_RX_JUMBO_*`/`MAX_RX_PKT_LEN_*` | **完整** |
| MIB | `0x4000 + p*0x100` | `MIB_COUNTER_REG(p,r)` + **41 个 `STATS_*`**（`STATS_TDPC` … `STATS_RDPC_ARL`） | **完整**（41 个偏移，与手册 Table 6-1 的 41 个具名端口计数器**一一对应**；**无** ARL 事件计数器 `0x4F00–0x4F1C`，**无** `MIBCCR`/`AECCR`/`MIBHF_*`） |
| 系统控制 | `0x7000`/`0x7008`/`0x700c`/`0x701c` | `SYS_CTRL`、`SYS_INT_EN`、`SYS_INT_STS`、`PHY_IAC` + `SW_PHY_RST`/`SW_SYS_RST`/`SW_REG_RST`/`MAC_PC_INT`/`PHY_INT(p)`/`PHY_LC_INT(p)`/`PHY_ACS_ST`/`MDIO_*` | **完整** |
| TOP/strap | `0x7800`/`0x7804` | `HWSTRAP`、`MHWSTRAP`（**只有地址，无字段**） | **仅地址** |
| SGMII | **无** | **无任何 `0x5000`/`0x6000` 宏** | **零覆盖**（`mt7531.c` 自己 `#define SGMII_REG_BASE 0x5000` / `SGMII_REG_PORT_BASE 0x1000` / `SGMII_REG(p,r)`） |

### 2.3 `mt753x_regs.h` **没有**定义的东西（逐项核实）

| 寄存器/能力 | 在 `mt753x_regs.h` 中 | 核实命令结果 |
|---|---|---|
| `ERLCR` / `GERLCR` / `0x1040` / `0x10e0` | **没有** | `grep -ic "erlcr\|0x1040\|0x10e0"` = 0（大小写不敏感、全目录） |
| QoS / 队列调度（Scheduler 块 `0x1000–0x10ff` 除地址外的全部） | **没有** | 全目录无 `MMSCR`/`MIN_RATE`/`MAX_RATE`/`SCH` 宏 |
| 端口 trunking（`0x0100–0x0120`） | **没有** | 全目录无 `PTC`/`PTGC`/`PTGSC`/`SPTC` |
| 镜像（`CFC`/`MFC` 的 mirror 位） | **没有** | 全目录无 `MIRROR`/`MIR_EN` |
| SGMII 块（`0x5000`/`0x6000`） | **没有** | 全目录 `grep -c 0x6000` = 0 |
| TRGMII（`0x7a00` 段） | **没有** | 全目录无 `TRGMII` |
| LED（`0x7d00` 段） | **没有** | 全目录无 `LED_EN`/`LED_IO_MODE` |
| 地址表访问（`ATA1`/`ATA2`/`ATWD`/`ATC`/`TSRA1/2`/`ATRD`，`0x74–0x8c`） | **没有** | 全目录无 `ATA`/`ATC`/`TSRA`/`ATWD`（`0x74`/`0x80` 只在 MIB 注释里作偏移巧合出现） |
| GPIO Mode（`0x7c0c`/`0x7c10`） | **没有** | 全目录无 `GPIO_MODE` 寄存器地址 |
| ACL 表项字段 | **没有**（只有 12 个操作码） | `VTCR_*` 操作码有，`CMP_PAT`/`HIT_PAT`/`PORT_FW`/`RATE` 无 |
| trTCM 表项字段 | **没有**（只有读写操作码 6/7） | 无 `TRTCM` 字段宏 |
| `0x6000` 段任何东西 | **没有** | — |

> 结论：MTK 原厂驱动的 `mt753x_regs.h` 是一份**VLAN/ACL-表访问 + 端口控制 + 端口 MAC +
> MIB + SYS/MDIO** 的寄存器集；**不含** ERLCR/QoS/trunk/mirror/SGMII/LED/TRGMII/ATU。
> 这与「MTK 把限速、QoS、SGMII 放在各芯片 `.c` 里自己 `#define`」的写法一致
> （`mt7531.c` 顶部就有 `SGMII_REG_BASE` 等局部宏），也解释了为什么手册 §3 有 ERLCR
> 而来源 B 没有。

### 2.4 来源 B 中被本文引用的具体常量（可逐条复核）

- `mt7531.c:15-22`：`SGMII_REG_BASE 0x5000`、`SGMII_REG_PORT_BASE 0x1000`、
  `SGMII_REG(p,r) = 0x5000 + p*0x1000 + r`、`PCS_CONTROL_1(p)`(r=0x00)、
  `SGMII_MODE(p)`(r=0x20)、`QPHY_PWR_STATE_CTRL(p)`(r=0xe8)、`PHYA_CTRL_SIGNAL3(p)`(r=0x128)。
- `mt7531.c:224-380`：`mt7531_set_port_sgmii_force_mode()` / `..._an_mode()`，`port_base = port - 5`。
- `mt753x_regs.h:20-56`：`VTCR`/`VAWD1`/`VAWD2` + `VTCR_FUNC_S 12` / `VTCR_FUNC_M 0xf000` +
  `VTCR_READ_VLAN_ENTRY`(0) … `VTCR_WRITE_ACL_RATE_ENTRY`(13)。
- `mt753x_regs.h:83-113`：`PORT_CTRL_BASE 0x2000`、`PORT_CTRL_PORT_OFFSET 0x100`、
  `CKGCR/PCR/PIC/PSC/PVC/PPBV1/PPBV2/BSR/STAG01/STAG23/STAG45/STAG67`。
- `mt753x_regs.h:115-175`：`PCR` / `PVC` / `PPBV` 字段（`PORT_TX_MIR`/`PORT_RX_MIR`/
  `ACL_EN`/`STAG_VPID_*`/`DIS_PVID`/`FORCE_PVID`/`PT_VPM`/`PT_OPTION`/`PVC_EG_TAG_*`/
  `VLAN_ATTR_*`/`PVC_PORT_STAG`/`BC_LKYV_EN`/`MC_LKYV_EN`/`UC_LKYV_EN`/`ACC_FRM_*`）。
- `mt753x_regs.h:216-260`：`MIB_COUNTER_BASE 0x4000`、`MIB_COUNTER_PORT_OFFSET 0x100`、
  41 个 `STATS_*`。

---

## 3. 来源 C — 上游 DSA `mt7530.h`（6.18.60 树内）

| 字段 | 值 |
|---|---|
| 路径（服务器） | `/home/free/xg-040g-md/src/ponwrt/build_dir/target-aarch64_cortex-a53_musl/linux-airoha_an7581/linux-6.18.60/drivers/net/dsa/mt7530.h` |
| 大小 | 32,122 B |
| **sha256** | **`cebfd2d1b7f7a692143c982a29bb33e15988cefe547955e2aadedcd6d1790119`** |
| 相关 .c | `.../drivers/net/dsa/mt7530.c`（ERLCR 编程在 `mt753x_tc_setup_qdisc_tbf()`，约 3308–3324 行） |
| 相关 .c | `.../drivers/net/dsa/mt7530-mdio.c`（`mt7531_create_sgmii()`，约 89–131 行，`MT7531_SGMII_REG_BASE(5+i)`） |

---

## 4. 三源交叉核对表（按寄存器块）

图例：**✓** = 有完整字段；**△** = 只有地址/部分字段；**✗** = 未定义。

| 寄存器块 | 偏移 | 手册 | MTK `mt753x_regs.h` | 上游 DSA `mt7530.h` | 差异/备注 |
|---|---|---|---|---|---|
| ARL 全局（`CFC`/`AGC`/`MFC`/`VTC`/`ISC`/`IMC`/`APC`/`BPC`/`RGAC1-4`/`PMC`/`PBG1-2`） | `0x04–0x40` | ✓ | ✗ | △（`CFC`0x04、`AGC`0x0c、`MFC`0x10、`BPC`0x24、`RGAC1`0x28、`RGAC2`0x2c，字段齐全；`VTC`/`ISC`/`IMC`/`APC`/`PMC`/`PBG`/`RGAC3-4` 缺） | DSA 只覆盖它用到的子集 |
| ARL 表访问（`ATA1/ATA2/ATWD/ATC/TSRA1/TSRA2/ATRD`） | `0x74–0x8c` | ✓ | ✗ | ✓（`MT7530_ATA1/2`、`ATWD`、`ATC`、`TSRA1/2`、`ATRD` + 字段） | 来源 B 完全缺；我方 `en7581_gsw_regs.h` 按 DSA 实现 |
| VLAN/ACL 表控制（`VTCR`/`VAWD1`/`VAWD2`） | `0x90–0x98` | ✓（`FUNC` 12 操作码 + `VAWD1/2` 全字段） | ✓（同手册，且**完整枚举 12 个 `VTCR_*` 操作码**） | △（`VTCR` 只实现 `RD_VID=0`/`WR_VID=1` 两个操作码；`VAWD1` 有 `PORT_STAG`/`IVL_MAC`/`VAWD2` 地址但无字段） | **DSA 缺 ACL/trTCM/Mask/RuleControl/RateControl 共 12–2=10 个操作码**；这是 ACL 卸载的关键缺口 |
| trTCM（`TRTCM`） | `0x9c` | ✓ | ✗（只给操作码 6/7） | ✗ | DSA 无 trTCM |
| 地址老化（`AAC`）+ DHCP/LCP/MHS/CPGC/CPMON/CPSTS | `0xa0–0xc4` | ✓ | ✗ | △（只有 `AAC` 及 `AGE_CNT`/`AGE_UNIT` 字段） | — |
| ACL 扩展写数据（`VAWD3..VAWD8`） | `0xe0–0xf4` | ✓（地址） | ✗ | ✗ | — |
| 端口 trunking（`PTC`/`PTHS`/`PTGC0-2`/`PTGSC0-2`/`SPTC0`） | `0x100–0x120` | ✓ | ✗ | ✗ | **三源中只有手册有** |
| Scheduler（`MMSCR*`、`ERLCR_P0-6`、`GERLCR`） | `0x1000–0x1690` | ✓（`ERLCR` 逐位见 PDF 199–200；`GERLCR` 见 207） | ✗（全无） | △（只有 `ERLCR_P(x)=0x1040+p*0x100`、`GERLCR=0x10e0` + `ERLCR_CIR/EN/EXP/TBF_MODE/MANT` + `EGR_BC_*`，无 `MMSCR`） | MTK 原厂驱动不做限速；DSA 只做 `tc tbf` |
| BMU（`IRLCR_Px`、`MMDPR_*`、`FPC_*`） | `0x1800–0x1ffc` | ✓ | ✗ | ✗ | 三源中只有手册有 |
| 每端口 ARL（`SSC/PCR/PIC/PSC/PVC/PPBV1/PPBV2/BSR/STAG01-67/BSR_EXT1-3/UPW/PEM1-4`） | `0x2000+p*0x100` | ✓（12+ 个寄存器全字段） | ✓（12 个寄存器 + `PCR`/`PVC`/`PPBV` 全字段；`PIC`/`BSR`/`STAG`/`UPW`/`PEM` 只有地址） | △（`SSP`/`PCR`/`PSC`/`PVC`/`PPBV1` 地址 + 部分字段；**缺 `PIC`/`PPBV2`/`BSR`/`STAG01-67`/`BSR_EXT*`/`UPW`/`PEM1-4`**） | DSA 的 `PVC` 缺全部 leaky 位；`PT_VPM`(BIT12) 见下 |
| 端口 MAC（`PMCR/PMEEECR/PMSR/PINT_EN/PINT_STS/Px_DBG_CNT/Px_WOL/Px_PFC_*`） | `0x3000+p*0x100` | ✓（含 `PMEEECR`、`PFC`、`WOL`、`LPDET`、`GMACCR`、`SMACCR`、`CKGCR`、`GPINT_*`） | ✓（`PMCR`/`PMEEECR`/`PMSR`/`PINT_EN`/`PINT_STS`，字段齐全） | △（`PMCR`/`PMEEECR`/`PMSR`/`DBG_CNT`/`GMACCR` 地址 + 字段；无 `PFC`/`WOL`/`LPDET`/`SMACCR`/`CKGCR`/`GPINT`） | — |
| MIB 端口计数器 | `0x4000+p*0x100` | ✓（**41 个具名** + `TMIB_HF_STS`/`RMIB_HF_STS`） | ✓（41 个 `STATS_*`） | ✓（42 个 `MT7530_PORT_MIB_*` 宏，含 `COUNTER` 本身） | 三源**一一对应**；DSA 的 `mt7530_stats[]` 只导出 9 项 |
| MIB 控制（`MIBCCR`/`AECCR`/`AEMIB_HF_STS`/`MIBHF_INT_EN`/`MIBHF_INT_STS`） | `0x4fe0–0x4ff4` | ✓ | ✗ | △（只有 `MT7530_MIB_CCR`(0x4fe0) + `CCR_*` 位） | 来源 B 缺整个控制组 |
| ARL 事件计数器（`AE0CNT..AE7CNT`） | `0x4f00–0x4f1c` | ✓ | ✗ | ✗ | 三源中只有手册有 |
| Port 5 SGMII（`sgmii_reg_0`，`PCS_CONTROL_1`…`QPHY_*`、`PAT_GEN_*`） | `0x5000–0x50f0` | ✓（`sgmii_reg_0`，713–729） | ✗（`mt7531.c` 局部宏，不在 `regs.h`） | △（`MT7531_SGMII_REG_BASE(5)=0x5000` + `MT7531_PHYA_CTRL_SIGNAL3=0x128`；具体寄存器由 `pcs-mtk-lynxi` 驱动） | — |
| **Port 6 SGMII** | **`0x6000–0x61ff`** | **△（仅 §1.1 地址表一行 "Port 6 SGMII registers, 512 B"；§7 无逐寄存器表）** | **✗** | **△（`MT7531_SGMII_REG_BASE(6)=0x6000`，具体寄存器同 Port 5 由 lynxi 驱动）** | **见 §5.1：手册第 7 章只展开 Port 5 块** |
| SYS（`SYS_CTRL`/`SYS_INT_*`/`PMDC_CFG`/`PHY_POLL`/`PHY_IAC`/`PSR_*`/`PAUSE_CAP`/`EEPR_*`） | `0x7000–0x7128` | ✓ | △（`SYS_CTRL`/`SYS_INT_EN`/`SYS_INT_STS`/`PHY_IAC` + 字段；无 `PMDC_CFG`/`PHY_POLL`/`PSR`/`PAUSE_CAP`/`EEPR`） | △（`SYS_CTRL`/`SYS_INT_EN`/`SYS_INT_STS`/`PHY_IAC` + `MT7531_CLKGEN_CTRL`(0x7500) + 字段） | — |
| TOP（`STRAP`/`SWSTRAP`/`LED_SRC`/`CREV`） | `0x7800–0x781c` | ✓（4 个寄存器全字段） | △（只有 `HWSTRAP`/`MHWSTRAP` 地址） | ✓（`MT753X_TRAP`/`MTRAP`/`TOP_SIG_CTRL`/`TOP_SIG_SR`/`IO_DRV_CR`/`CHIP_REV`/`PLLGP_EN`/`P6ECR`/`PLLGP_CR0`/`ANA_PLLGP_CR2/5` + 字段） | **DSA 的 `0x7808`/`0x780c`/`0x7810`/`0x7820`/`0x7830`/`0x78a8`/`0x78b0`/`0x78bc` 在手册中均不存在**（见 §5.3） |
| GPIO（`GPIO_DIR1`/`DOUT1`/`DIN1`/`DBG`/`RSV1`）+ `IO_CFG_IOLT1/2`/`IOLB` | `0x7c00–0x7eff` | ✓（`GPIO` + 三个 `IO_CFG` 模块） | ✗ | △（`MT7531_GPIO_MODE0`(0x7c0c)、`GPIO_MODE1`(0x7c10) + 字段；`MT7530_LED_EN`(0x7d00)/`LED_IO_MODE`(0x7d04)/`LED_GPIO_DIR`(0x7d10)/`OE`(0x7d14)/`DATA`(0x7d18)） | **DSA 的 `0x7c0c`/`0x7c10` 是 GPIO Mode，而手册 `0x7c0c` 属于 `IO_CFG_IOLT1` 段（`TDSEL1_IOLT1`）、`0x7d00` 是 `IES0_IOLT1`**（见 §5.3） |
| GPHY（Clause-22 + dev1Fh 扩展） | PHY 空间 | ✓（`Reg00h–Reg1Eh` + `dev1Fh_reg01Fh`…） | ✗ | ✗（由 phylib/`mt7530-mdio.c` 经 MDIO 访问，不在 `mt7530.h`） | 三源中只有手册有完整表 |

---

## 5. 三源之间发现的不一致（逐条）

### 5.1 【不一致 1】Port 6 SGMII 块在手册第 7 章没有逐寄存器表

- 手册 §1.1 明确写 `0x6000–0x61ff` = "Port 6 SGMII registers"，512 B。
- 但手册 §7.4 只定义了两个模块：`sgmii_reg_0`（base `+0x5000`，PDF 713–729）与
  `sgmii_reg_phya_0`（base `+0x5100`，PDF 729–730）。**没有 `sgmii_reg_1`（`+0x6000`）**。
- 全文搜索 `00006000`/`00006020` 等 8 位地址 = 0 命中（仅 §1.1 的 `0x6000 0x61ff` 一行）。
- **推断**（非手册明证）：Port 6 块与 Port 5 块**同构、偏移相同**（`0x6000` ↔ `0x5000`、
  `0x6020` ↔ `0x5020` = `SGMII_MODE`、`0x6128` ↔ `0x5128` = `PHYA_CTRL_SIGNAL3`）。
  支持该推断的两条独立证据：
  1. MTK `mt7531.c` 的 `SGMII_REG(p,r) = 0x5000 + p*0x1000 + r`（`p = port - 5`），
     对 Port 6 给出 `0x6000 + r`；
  2. 上游 DSA `MT7531_SGMII_REG_BASE(p) = 0x5000 + (p-5)*0x1000`，对 Port 6 给出 `0x6000`。
- **对 wp12z 的影响**：无。H1 只需要「`0x6000` 段是 SGMII 类硬件块、EN7581 不呈现」，
  不需要 Port 6 的逐位定义。

### 5.2 【不一致 2】MTK `mt7531.c` 的 SGMII AN 模式函数端口索引混用

`mt7531_set_port_sgmii_an_mode()`（`mt7531.c:298-361`）内部：

| 步骤 | 用的基准 | Port 5 落点 | Port 6 落点 |
|---|---|---|---|
| Step 1 `PHYA_CTRL_SIGNAL3` | `port_base = port - 5` | `0x5128` | `0x6128` |
| Step 2 `SGMII_MODE` | **`port`**（未减 5） | `0x5020` | `0x6020` |
| Step 5 `PCS_CONTROL_1` | **`port`**（未减 5） | `0x5000` | `0x6000` |
| Step 7 `PCS_CONTROL_1`（轮询） | `port_base = port - 5` | `0x5000` | `0x6000` |

同一函数里 `port` 与 `port_base` 两种基准并存。若 Port 6 与 Port 5 同构（§5.1），
则 Step 2/5 对 Port 5 的计算（`0x5020`/`0x5000`）**恰好正确**、Step 1/7 对 Port 5 也
正确（`0x5128`/`0x5000`）；但对 Port 6，Step 2/5 落到 `0x6020`/`0x6000`（正确），
Step 1 落到 `0x6128`（正确），Step 7 落到 `0x6000`（正确）——**只有当 `p` 语义是
`port-5` 时全对**；若按 `p = port` 理解则 Step 2/5 正确、Step 1/7 错。两种解释都
至少与一处调用不一致，**该函数存在真实缺陷**（原厂 bug 或对 `SGMII_REG` 宏的
`p` 语义存在两套约定）。上游 DSA 统一用 `MT7531_SGMII_REG_BASE(5+i)`，**只采用
`port-5` 一套约定**。
- **对 wp12z 的影响**：无（EN7581 不走 MTK 的 SGMII 设置路径）。
- **登记原因**：它解释了为什么 `0x6020` 在真实 MT7531 上是 `SGMII_MODE`（Port 6），
  而在 EN7581 上该偏移不呈现——同时提醒后续若移植 SGMII 初始化，**不能照抄**
  该函数的 `port`/`port_base` 混用。

### 5.3 【不一致 3】上游 DSA 的部分 TOP/GPIO/LED 地址在手册中不存在

| DSA 宏 | 地址 | 手册中该地址是什么 | 结论 |
|---|---|---|---|
| `MT7530_TOP_SIG_CTRL` | `0x7808` | **手册 TOP 章无此寄存器**（TOP 只有 `0x7800/0x7804/0x7818/0x781c`） | DSA 独有；MT7531 上可能有效但手册未收 |
| `MT7531_TOP_SIG_SR` | `0x780c` | 同上 | 同上 |
| `MT7530_IO_DRV_CR` | `0x7810` | 同上 | 同上 |
| `MT7531_PLLGP_EN` | `0x7820` | 同上 | 同上 |
| `MT7530_P6ECR` | `0x7830` | 同上 | 同上 |
| `MT7531_PLLGP_CR0` | `0x78a8` | 同上 | 同上 |
| `MT7531_ANA_PLLGP_CR2/CR5` | `0x78b0`/`0x78bc` | 同上 | 同上 |
| `MT7531_CLKGEN_CTRL` | `0x7500` | **手册 SYS 章无此寄存器**（SYS 到 `0x7128` 为止） | 同上 |
| `MT7531_GPIO_MODE0/1` | `0x7c0c`/`0x7c10` | **手册未定义这两个地址**：GPIO 章只列 `0x7c00/0x7c04/0x7c08/0x7c1c/0x7c30`，`0x7c0c`/`0x7c10` 全文 0 命中 | DSA 独有（手册缺项，非冲突） |
| `MT7530_LED_EN` | `0x7d00` | `0x7d00` = `IES0_IOLT1`（`IO_CFG_IOLT1` 段，PDF 770 页） | **地址冲突**：DSA 当 LED 使能，手册当 IO 输入使能 |
| `MT7530_LED_IO_MODE` | `0x7d04` | `0x7d04` = `SMT0_IOLT1`（PDF 771 页） | 同上 |
| `MT7530_LED_GPIO_DIR/OE/DATA` | `0x7d10`/`0x7d14`/`0x7d18` | `0x7d10` = `RDSEL0_IOLT1`、`0x7d14` = `PULLEN0_IOLT1`、`0x7d18` = `PULLSEL0_IOLT1`（PDF 771 页） | 同上 |

> **判定**：这组冲突**不影响本报告**（EN7581 不使用 DSA 的 LED/GPIO 路径，我方
> `en7581_fp` 也只在 MT7531 门控下碰 `0x7c0c`/`0x7c10`）。但它说明：
> **「上游 DSA 定义了」不等于「手册有」**——三源核对时必须区分「手册明证」与
> 「驱动惯例」。登记在此供后续移植 LED/GPIO 时核对。可能的解释：MT7531 的
> `0x7c00–0x7eff` I/O 段同时承载 GPIO/IO_CFG/LED，且手册只展开了 GPIO 与 IO_CFG
> 两个模块、未展开 LED 子模块；DSA 的 `0x7d00` 系列可能对应 MT7530（而非 MT7531）
> 的 LED 布局，被 `mt7531` 复用。**未在本波定论**。

### 5.4 【最小差异】`PVC` 的 BIT12：`PT_VPM` vs 手册 REV0

- 手册 PDF 74 页：`P0_PVC` 的 bit12 标为 **REV0（Reserved）**。
- MTK `mt753x_regs.h`：`#define PT_VPM BIT(12)`（无注释说明）。
- 上游 DSA：bit12 未定义。
- 影响：无（该位在手册与 DSA 中都不使用）。

### 5.5 【同数字不同基址】`0x6004` 在 MTK 平台驱动里另有一套 SGMII 语义

- 官方 `mtk_eth.ko`（`f33942d5…2a98`，194,392 B）的 `mtk_sgmii_setup_phya_gen1`
  与 `mtk_sgmii_setup_phya_gen2` 中有 `regmap_update_bits(regmap, 0x6004, 0xffffffff,
  0x18190000)` 之类的访问。
- 该 `regmap` **不是** GSW 窗口：它来自 DTS 的 `mediatek,sgmiisys` syscon
  （上游 `mtk_eth_soc.c` 的 `mtk_sgmii_init()` 用 `of_parse_phandle(…, "mediatek,sgmiisys", i)`
  + `syscon_node_to_regmap()` 取得）。MT7986 的实例是 `sgmiiisys0 = 0x10060000`、
  `sgmiiisys1 = 0x10070000`（各 0x1000），与 EN7581 的 `switch@1fb58000` 无任何关系。
- 另外 `mtk_eth.ko` 里还有两处 `mov w0, #0x60006` / `#0x60000000`，前者是数据常量
  （写到结构体偏移 `+0x178/+0x17c`），后者是 `mtk_eth_warm_reset` 的位掩码，
  **都不是寄存器偏移**。之前用 `grep 0x6000` 做前缀匹配会误报这两处。
- **结论**：**不能**用「`mtk_eth.ko` 出现过 `0x6000`/`0x6004` 立即数」来证明「官方访问
  GSW 的 `0x6000` 段」。正确的判定口径是：**看访问器**——`mtk_switch_r32/w32`
  （`偏移 + 0x10000` 后裸 MMIO）是否用过该偏移。按此口径复查：`switch.ko` 与
  `mtk_eth.ko` 的 `mtk_switch_*` 路径均**未**使用 `0x6000–0x60ff`。H1 不受影响。
- **登记原因**：这是本次三源核对中唯一一处「差点被数字巧合误导」的地方，
  写下来防止后续 agent 重复踩坑。

### 5.6 【计数核对】MIB 具名计数器：三源均为 41 个端口计数器

- 手册 Table 6-1 逐行数（`pdftotext -raw` 后按行首 `TX`/`RX` 前缀统计）：
  **TX 19 行 + RX 22 行 = 41 行**，另有 **8 行** `ARL Event 0..7`。
  口径说明：最后一行 TX 行是 `TX/RX Packet Length 1024 ~ Max bytes`（一行同时覆盖
  TX/RX 的 1024–Max 桶），**按行计数时算 1 行**；它对应两个寄存器
  `TL1024PC`(0x44) 与 `RL1024PC`(0xa4)，所以「行数」与「寄存器数」在此行上重合为 1。
  实际 TX 段的独立寄存器是 `0x00–0x4c` 共 **20** 个（含 `TOCL`/`TOCH` 两个 64-bit
  低/高字）；RX 段 `0x60–0xb8` 共 **23** 个（含 `ROCL`/`ROCH`）。20+23 = **43 个寄存器**，
  其中 `TOCL/TOCH` 与 `ROCL/ROCH` 各算作 1 个 64-bit 计数器后 = **41 个计数器**。
- MTK `mt753x_regs.h`：**41 个 `STATS_*`**（`STATS_TDPC` … `STATS_RDPC_ARL`），
  与手册 41 个具名计数器**逐一对应**。
- 上游 DSA：**41 个 `MT7530_PORT_MIB_*` 偏移宏** + `MT7530_PORT_MIB_COUNTER` 基址宏
  = 42 个宏名，实际偏移 41 个，与手册/MTK 一致；其中 `mt7530_stats[]` 只导出 **9** 个
  （`TxDrop`/`TxCrcErr`/`TxCollision`/`RxDrop`/`RxFiltering`/`RxCrcErr`/`RxCtrlDrop`/
  `RxIngressDrop`/`RxArlDrop`）。
- **结论**：三源**一一对应，均为每端口 41 个具名计数器 + 8 个 ARL 事件计数器**。
  此前草稿写的「40」是漏数了 `TX Drop Packet`（Table 6-1 首行，因跨页被 `-layout`
  模式拆散）；已按 `-raw` 复核更正为 **41**。wp12ac §8.2 同步更正。

---

## 6. 本次新确立的能力事实（可直接引用）

1. **`VTCR.FUNC` 12 个有效操作**（手册 PDF 49 页；MTK `mt753x_regs.h` 完整枚举）：
   `0/1` 读/写 VLAN 项、`2/3` 使 VLAN 项无效/有效、`4/5` 读/写 ACL 项、
   `6/7` 读/写 trTCM Meter 表、`8/9` 读/写 ACL Mask 项、`10/11` 读/写 ACL Rule Control 项、
   `12/13` 读/写 ACL Rate Control 项。索引上限：VLAN `0x1F`、ACL `0xFF`、ACL Mask `0x7F`。
   **上游 DSA 只实现 0/1 两个**——这是 ACL 卸载与 trTCM 卸载的核心缺口。
2. **`PPBV1`/`PPBV2` 位置与字段**（`0x2014`/`0x2018` + `p*0x100`）：
   每个寄存器装 **2 个协议组**（`G0/G1` 在 PPBV1、`G2/G3` 在 PPBV2），
   每组 `PORT_VID`(11:0) + `PORT_PRI`(2:0) + 1 保留位。
   MTK 用 `PPBV(p,g)` 宏统一；DSA 只定义 `PPBV1` 且只有 `G0_PORT_VID`。
3. **`PVC` 的 leaky/tag 位**（手册 PDF 73–75，逐位）：
   `STAG_VPID`(31:16)、`DIS_PVID`(15)、`FORCE_PVID`(14)、`BC_LKYV_EN`(13)、
   `PT_OPTION`(11)、`EG_TAG`(10:8)、`VLAN_ATTR`(7:6)、`PORT_STAG`(5)、
   `IPM_LKYV_EN`(4)、`MC_LKYV_EN`(3)、`UC_LKYV_EN`(2)、`ACC_FRM`(1:0)。
   MTK 与手册逐位一致（除 `PT_VPM` BIT12，见 §5.4）；**DSA 缺全部 leaky 位**。
4. **`ERLCR` 位置与字段**（`0x1040 + p*0x100`，Scheduler 块）：`GERLCR` 在 `0x10e0`。
   17-bit CIR（`CIR_15_0` 31:16 + `CIR_16` 12）、`EN`(15)、`TB_EN`(14)（0=漏桶 1=令牌桶）、
   `EXP/TB_T`(11:8)、`MAN/TB_CBS`(7:0)；`GERLCR` 的 `EGC_MFRM_EX`(9)、`EGC_IPG_OP`(8)、
   `EGC_IPG_BYTE`(7:0)。**MTK 原厂驱动完全不定义 ERLCR**——限速是 MTK 没做的能力。
5. **MIB 41 个具名端口计数器 + 8 个 ARL 事件计数器**（手册 PDF 505–506 + 507 起寄存器表）：
   每端口 `0x4000+p*0x100`，TX `+0x00..+0x4c`、RX `+0x60..+0xb8`、半满 `+0xd0/+0xd4`；
   ARL 事件 `0x4f00–0x4f1c`；控制 `0x4fe0–0x4ff4`。
6. **`0x6000–0x61ff` = Port 6 SGMII**（手册 §1.1；MTK `mt7531.c` 与 DSA
   `MT7531_SGMII_REG_BASE` 双向印证）——**不是** Music、不是任何命令窗口。
7. **`0x2020–0x2030` = `STAG01/STAG23/STAG45/STAG67` + `BSR_EXT1`**（手册 §2.7.2 PDF 66–68
   + 逐位 PDF 77–79）——`net` 的「5 个连续寄存器盲写」实为 8 个 STAG 索引 VID
   + 广播风暴抑制扩展 I。

---

## 7. 与既有文档的关系

| 文档 | 关系 |
|---|---|
| `wp12z_unicast_fdb_hang_rc.md` | 其 §10 更正附录引用本文 §1.2/§2.3/§5.1/§5.2；「Music 引擎窗口」命名按本文 §0/§1.5 更正。H1/H0/H4 判定不变。 |
| `wp12ac_kernel_offload_gap_inventory.md` | 其 §8 证据更新引用本文 §6：ACL 不再「无文档」、MIB 按 41 项计、`0x2020–0x2030` 有完整定义。 |
| `wp12s` §2.1「Music 0x40 → NETLINK-31」 | 「Music」是用户态 ops/菜单代号，与本文无冲突；不得引申为寄存器块。 |
| `wp12w_music_handler_gate_and_mem_mount.md` | 讨论的是用户态 Music **菜单**的挂载门；本文不改变其任何结论。 |
| `wp12y LOCKUP_NOTE` | wp12z §9 已修正为「后端把 0x6020 原样下发」；本文进一步确认 0x6020 是 Port 6 SGMII `SGMII_MODE`。 |
| 我方 `en7581_gsw_regs.h` / `en7581_gsw.c` | 本文**未改任何代码**。`gsw_valid_off()` 的 `0x6000–0x60ff` 拒绝规则继续正确；代码注释里的 "Music engine window" 措辞可在下次触碰时更正（非必要项）。 |

---

## 8. 复核方法（可复现）

```bash
# 来源 A（Windows 侧）
sha256sum "E:/project/ipq_router/doc/MT7531_switch_Reference_Manual_for_Development_Board.pdf"
certutil -hashfile "E:/project/ipq_router/doc/MT7531_switch_Reference_Manual_for_Development_Board.pdf" SHA256
pdftotext -f 6 -l 6 -raw  <pdf> -            # §1.1 顶层内存映射
pdftotext -f 3 -l 5 -raw  <pdf> -            # 目录（章 → 页）
pdftotext -f 49 -l 49 -raw <pdf> -           # VTCR FUNC 12 操作码
pdftotext -f 66 -l 68 -raw <pdf> -           # 每端口 ARL 寄存器表
pdftotext -f 73 -l 79 -raw <pdf> -           # PVC / PPBV / STAG / BSR_EXT1 位定义
pdftotext -f 199 -l 200 -raw <pdf> -         # ERLCR 位定义
pdftotext -f 505 -l 506 -raw <pdf> -         # Table 6-1 MIB 计数器总表
pdftotext -f 712 -l 730 -raw <pdf> -         # SGMII 章（仅 Port 5 块）
grep -ic music <(pdftotext -layout <pdf> -)  # -> 0

# 来源 B（Windows 侧）
cd "E:/project/ipq_router/tmp/mt753x_src" && sha256sum *
grep -c "0x6000\|ERLCR\|erlcr" mt753x_regs.h        # -> 0
grep -n "VTCR_\|PORT_CTRL_REG\|STATS_" mt753x_regs.h

# 来源 C（服务器）
ssh -F C:/Users/hwb/.ssh/config ax3lab \
  'sha256sum /home/free/xg-040g-md/src/ponwrt/build_dir/target-aarch64_cortex-a53_musl/linux-airoha_an7581/linux-6.18.60/drivers/net/dsa/mt7530.h'
```

---

## 9. 本波新增文件

| 文件 | 内容 |
|---|---|
| `wp12ad_register_reference_sources.md` | 本文件 |
| `SHA256SUMS.wp12ad` | 本文件 + 本次修改的 `wp12z_unicast_fdb_hang_rc.md`、`wp12ac_kernel_offload_gap_inventory.md` 的 sha256 |
| `.f5_backup/`（临时） | 修改前原件备份（`cp -a`），用于回滚；**不属于交付物**，可在验收后删除 |

本波**未**新建其他文件；**未**修改 `wp12z`/`wp12ac` 的既有正文（只追加 §10 / §8）；
零构建、零上板、零 git。

---

*报告完。*
