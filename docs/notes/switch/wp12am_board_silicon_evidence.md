# WP12am — EN7581 GSW 九个 Class B 寄存器窗口的**既有板级证据**盘点（只读分析波）

- 日期：2026-12-03
- 角色：R2（ANALYSIS 波；**只读**：未构建、未上板、未触碰板卡/CLI/电源、未改任何既有文件、零 git）
- 平台事实：真机 Nokia XG-040G-MD（Airoha AN7581 / EN7581），官方 RouterOS 7.26beta7 用户态，
  我方内核 `6.18.60 #140 SMP Wed Dec  2 03:41:53 CST 2026`
- GSW 孔径：`switch@1fb58000`，`reg = <0 0x1fb58000 0 0x8000>`（DTS
  `arch/arm64/boot/dts/airoha/en7581-xg-040g-md-fp.dts:1621-1623`），即偏移 `0x0000–0x7fff`
- 路径约定：`$R=/home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod`；
  `$S=$R/realdevice_merge/staging/wp12`；`$M=$R/en7581_fp_merge`（生产合并树）

---

## 0. 结论速览（九窗口裁定表）

> **读取口径（严格遵守用户指令）**：
> - **"读过"** = 该窗口内**至少有一个偏移**在硅上被真实 `readl`/`md.l` 执行过，且**返回了值**（或返回 `0xdeadbeef` 这一确定哨兵）。
> - **"写过"** = 该窗口内**至少有一个偏移**被真实 `writel`/`mw.l` 执行过。
> - **不把"驱动没崩"当作存在证据**；凡是只有"没崩"的，一律标 UNKNOWN/弱证，并在正文写明。
> - `0xdeadbeef` 是 **EN7581 GSW 对"该地址未解码 / 该端口不存在"的统一填充值**（本波核心发现，见 §1）。读到 `0xdeadbeef` = **该点名不存在**，不是"没读到"。

| 窗口 | 范围内是否真读过？ | 范围内是否真写过？ | 裁定 | 关键证据（path:line） |
|---|---|---|---|---|
| **W1** `0x0000-0x00ff`（ARL: CFC/AGC/MFC/VTCR/VAWD/ATA/ATC/TSRA/ATRD） | **是**（CFC 0x04、MFC 0x10、ATA1 0x74…ATRD 0x8c、VTCR 0x90/VAWD1 0x94/VAWD2 0x98 全部读过真值） | **是**（MFC/AGC/ATA1/ATWD/ATC/VTCR/VAWD1/VAWD2） | **PRESENT（读写双向实证）** | `board19_wp12merge/50_g5/g5_result.json`（cfc=0x00000040→0x000c0040）；`board10_gsw_matrix/00_preflight/debugfs_matrix_baseline.txt:1`（MFC=0x40404000）；`board10_gsw_matrix/10_t1_untagged/debugfs_t1_after_join.txt:10-18`（VTU/ATU 真表） |
| **W2** `0x0100-0x0130`（PTC/PTHS/PTGC/PTGSC/SPTC — LAG） | **否**（**零**板级访问，全证据树无任何 `0x1xx` 寄存器读） | **否** | **UNKNOWN**（手册有定义、硅上从未点名） | 反证：`grep -rInE "0x0?1[0-3][0-9a-f]\b" $S/board*/` 零命中；官方 `net` 零访问（`wp12ag:25`） |
| **W3** `0x1000-0x10ff`（Scheduler: MMSCR/ERLCR/GERLCR） | **是，但仅 ERLCR/GERLCR**：`GERLCR 0x10e0=0x00000118`（3 次独立 boot）；`ERLCR_P2 0x1240=0x00000000`、`ERLCR_P3 0x1340=0x00000000`；`ERLCR_P0 0x1040=0xdeadbeef` | **是**（GERLCR 由驱动写；ERLCR_P2 由 ioctl+CLI 写 → 读回逐位一致 `0x00fa878f`） | **PRESENT（ERLCR/GERLCR 双向实证）；MMSCR（0x1000-0x1030/0x1050-0x1080/0x1090）UNKNOWN** | `board19_wp12merge/30_g3/read_gerlcr_10e0.txt`；`board19_wp12merge/40_g4/g4_result.json`（`g4b_erlcr_encoding_00fa878f` / `g4d_cli_egress-rate_erlcr_recorded`）；`board19_wp12merge/30_g3/read_erlcr_1040.txt`（=0xdeadbeef） |
| **W4** `0x2000-0x20ff`（per-port ARL: CKGCR/PCR/PIC/PSC/PVC/PPBV/BSR/STAG） | **是，但仅 PCR/PSC/PVC/PPBV/SSP**（0x2004/0x200c/0x2010/0x2014/0x2000，p0–p6 逐端口真值；0x2204/0x2304/0x2404 = `0x00400000`） | **是**（同上，驱动常态读写） | **PRESENT（核心六寄存器）；STAG/BSR `0x2020-0x2030` = UNKNOWN（从未点名）** | `board10_gsw_matrix/00_preflight/debugfs_matrix_baseline.txt:1-8`；`board10_gsw_matrix/10_t1_untagged/debugfs_t1_after_join.txt:2-8`（PCR2 0x00400001→0x00440001）；`board19_wp12merge/50_g5/g5_result.json`（pcr2/3/4=0x00400000） |
| **W5** `0x3000-0x30ff`（MAC: PMCR/PMEEECR/PMSR/PINT/LPDET/GMACCR） | **是，但仅 PMCR/PMSR**：PMCR p1–p6 真值；**PMSR_P2 `0x3208` 由 U-Boot `md.l` 读 31 次 = `0x00000000`** | **是，但仅 PMCR**（`gsw_rmw` 常态）；GMACCR 从未读写 | **部分 PRESENT（PMCR/PMSR）；PMEEECR 0x3004 / PINT 0x3010/0x3014 / LPDET 0x30c0 / GMACCR 0x30e0 = UNKNOWN；0x3060/0x3064 空洞 UNKNOWN；0x3080-0x309f 已守卫** | `board10_gsw_matrix/00_preflight/debugfs_matrix_baseline.txt:3-8`；`/home/free/real/wp11/wp12y-boot34-h1.log:134-138`（`1fb5f01c`/`1fb5b208`） |
| **W6** `0x4000-0x47ff`（MIB） | **是，但按端口分裂**：`0x4000`（**port 0**）= `0xdeadbeef`（两次独立 boot）；`0x42xx/0x43xx/0x44xx`（port 2/3/4）= **活计数器** | **否**（窗口内无写；`0x4fe0` MIB_CCR 在窗口外） | **PRESENT（port 2/3/4 子块实证）；port 0 子块 ABSENT（0xdeadbeef）；port 1/5/6 子块 UNKNOWN** | `board19_wp12merge/30_g3/read_mib_4000.txt`（=0xdeadbeef）；`board19_wp12merge/70_g7/delta_traffic.json:48-49`（lan2 `tx unicast +30`、lan3 `rx unicast +30`、`rx byte +47072`）；`board10_gsw_matrix/20_t2_vlan/mib_tag_ingress.json`（delta eth2 rx 1024-1518=110、rx byte=187570） |
| **W7** `0x5000-0x51ff`（Port 5 SGMII） | **否**（零访问） | **否** | **UNKNOWN（高度可疑：同构的 Port 6 块与 0x6200 均已证挂死）** | 反证：`grep -rInE "0x5[01][0-9a-f]{2}\b" $S/board*/` 零命中；驱动零引用；官方 `net` 零访问（`wp12ag:25`） |
| **W8** `0x6000-0x61ff`（Port 6 SGMII，**现已守卫**） | **否**（守卫前只有 0x6020 的**写**触发了挂死；0x6040/0x6100/0x6110 全被守卫在 MMIO 之前拒绝） | **是（守卫前）**：`0x6020 <- 0x98003fff` 真实下发并挂死 AXI（Boot #31/#33/#34-G4 三次） | **ABSENT（证死）** | `board17_wp12y/wp12y_board26_report.md` §5.2（#31/#33 硬挂）；`board18_wp12z2/40_boot34_g4/serial_window_g4.log`（关守卫→76 s 无 prompt→看门狗复位）；`board18_wp12z2/20_boot34_g2/serial_window_g2.log`（守卫开→10 条 reject，板存活） |
| **W9** `0x7000-0x7fff`（SYS/TOP: SYS_CTRL/PHY_IAC/CREV） | **是**：`CREV 0x7ffc=0x75300000`（每 boot）；`PHY_IAC 0x701c` 由 U-Boot `md.l` 读 31 次 = `0x00a51840`；`TRAP 0x7800` 被驱动轮询且**从未超时**；`CREV 0x781c=0xdeadbeef`（每 boot） | **是**：`0x701c <- 0x80a51840`（U-Boot `mw.l`，31 次）；`SYS_CTRL 0x7000` 由驱动 `SYS_CTRL_PHY_RST` 写（无回读） | **PRESENT（0x7ffc/0x701c/0x7800 实证）；0x781c = ABSENT（返回 0xdeadbeef）；0x7000 = 写过但无回读；0x7804/0x7818/0x7820/0x78a8/0x7c0c = UNKNOWN** | `board19_wp12merge/10_g1/dmesg_boot_full.txt:229`；`board19_wp12merge/30_g3/read_crev_7ffc.txt`；`/home/free/real/wp11/wp12y-boot34-h1.log:134-138`；`board1/rollback1/wp12-rollback1.log:475`（0x781c=deadbeef 最早记录） |

**一句话**：九个窗口里，**W1/W3(部分)/W4(部分)/W5(部分)/W6(部分)/W9(部分) 有真实硅级读写实证**；
**W2、W7 从未被点名（纯 UNKNOWN）**；**W8 已证死（ABSENT）**；
**所有 `0xdeadbeef` 读数都不是"块不存在"，而是"该端口/该寄存器未解码"** —— 这一点推翻了此前
"0x781c=deadbeef ⇒ 整个 0x78xx 段不可信"的过度推广（`wp12ak:183`），也解释了
"0x4000=deadbeef 与 ethtool 计数器为真"的表面矛盾。

---

## 1. 本波核心发现：`0xdeadbeef` 的语义（推翻一条既有推论）

### 1.1 现象

同一次 boot（Boot #36）内，同一驱动、同一把 `gsw_lock` 下的三次相邻单读：

```
[   52.881761] en7581_fp: probe read 0x7ffc = 0x75300000     <-- 真值
[   52.924961] en7581_fp: probe read 0x4000 = 0xdeadbeef     <-- 哨兵
[   52.968541] en7581_fp: probe read 0x1040 = 0xdeadbeef     <-- 哨兵
[   53.011740] en7581_fp: probe read 0x10e0 = 0x00000118     <-- 真值
```

（`board19_wp12merge/30_g3/dmesg_after.txt:29-32`；同一组值在 Boot #35 也出现，
`board19_wp12merge/35_hang_0x6200/serial_full.log:1444-1447`）

如果 `0xdeadbeef` 表示"该 4 KB 段整体不存在"，则 `0x1040`（Scheduler 段）与 `0x10e0`（同段）
不可能一个死一个活。**故 `0xdeadbeef` 必为"逐地址/逐端口"的未解码填充。**

### 1.2 交叉验证：debugfs 矩阵 dump 的端口图案

`board10_gsw_matrix/00_preflight/debugfs_matrix_baseline.txt:1-8`：

```
port 0: PCR=0xdeadbeef ... PMCR=0xdeadbeef PSC=0xdeadbeef PPBV1=0xdeadbeef PVC=0xdeadbeef SSP=0xdeadbeef
port 1: PCR=0x00000000 ... PMCR=0x00058300 PSC=0x000fff10 ...
port 2: PCR=0x00400001 ... PMCR=0x0005e30b ...
port 3: PCR=0x00400000 ...
port 4: PCR=0x00400000 ...
port 5: PCR=0xdeadbeef ... PMCR=0xdeadbeef PSC=0xdeadbeef ...
port 6: PCR=0x001c0001 ... PMCR=0x0005e33b ...
```

**只有 port 0 与 port 5 的整组每端口寄存器是 `0xdeadbeef`**；port 1/2/3/4/6 全部返回真值。
同一图案在 `board11_wp12e/20_s1_s3/debugfs_s1_after_join.txt:2,7` 与
`board19_wp12merge` 的 G5/G6 dump 中重复出现。

结合 `$R/en7581_fp/en7581_gsw_regs.h:61-66`：

```c
#define EN7581_GSW_NUM_PORTS  7
#define EN7581_GSW_CPU_PORT   6
#define EN7581_GSW_USER_PMAP  (BIT(2) | BIT(3) | BIT(4))
```

→ 本板只用 **port 2/3/4（用户口）+ port 6（CPU）**；**port 0 与 port 5 在硅上不存在**（未布线/未例化），
读其每端口寄存器返回 `0xdeadbeef`。

### 1.3 推论

1. `0x1040 = ERLCR_P0`（`MT753X_ERLCR_P(x) = 0x1040 + x*0x100`，`en7581_gsw_regs.h`）= port 0 的 ERLCR
   → `0xdeadbeef` 是**端口缺席**，不是 Scheduler 段缺席。**Scheduler 段本身是活的**
   （`0x10e0` 真值 + `0x1240/0x1340` 真值 + ERLCR_P2 可写可回读）。
2. `0x4000 = MIB port 0`（`MT7530_PORT_MIB_COUNTER(x)=0x4000+x*0x100`，`en7581_gsw_regs.h:443`）
   → `0xdeadbeef` 是**port 0 的 MIB 子块缺席**，不是整个 MIB 块缺席。
3. `0x781c = MT7531_CREV` 是**全局单寄存器**（非每端口），它返回 `0xdeadbeef` 说明
   **该具体寄存器在 EN7581 上未解码**；不能外推为"整个 0x78xx 段不可信"。
   （`wp12ak:183` 的"`CREV[0x781c]=0xdeadbeef` 已证 0x78xx 段不可信"属**过度推广**，
   本波纠正：`0x7ffc`、`0x7800`、`0x701c` 均在同段内返回真值。）

### 1.4 对 W6 表面矛盾的解释（重要）

"`0x4000` 读到 `0xdeadbeef`" 与 "`ethtool -S` 返回合理非零计数器" 并不矛盾：

- 驱动的 MIB 刷新 `gsw_stats_refresh_port()`（`$R/en7581_fp/en7581_gsw.c:2811-2828`）用
  `u8 id = port->id & 0x7;`，而 `mac->port_count = 3`（`ports=3`，`dmesg_boot_full.txt:244`）
  → 实际只读 **port 2/3/4** 的 MIB（`0x4200/0x4300/0x4400`），**从不读 port 0 的 `0x4000`**。
- 因此 `ethtool -S` 的名字表里那些 C3 新增计数器（`rx unicast` idx 95 / `tx unicast` idx 96，
  `en7581_gsw.c:2807-2808`）**只可能来自 GSW MMIO**，且它们给出了自洽的增量。

**结论**：MIB 块在 port 2/3/4 子块上**是活的硬件计数器**；`0x4000` 的死值仅因 port 0 缺席。

---

## 2. 逐窗口详述

### W1 `0x0000-0x00ff` — ARL 主力块（CFC/AGC/MFC/VTCR/VAWD/ATA/ATC/TSRA/ATRD）

**读过：是（多个偏移，真值）。写过：是。**

| 偏移 | 寄存器 | 读证据 | 写证据 |
|---|---|---|---|
| `0x04` | `MT7531_CFC` (`en7581_gsw_regs.h:91`) | **是**：Boot #36 G5 单读 `cfc value=0x00000040`；做镜像后 `0x000c0040`（`board19_wp12merge/50_g5/g5_result.json` meas 块） | 是：`gsw_rmw(fp, MT7531_CFC, ...)`（`en7581_gsw.c:823/877/935`） |
| `0x0c` | `MT753X_AGC` (`:69`) | 否（未单独探针） | 是：`gsw_rmw(..., MT753X_AGC, LOCAL_EN, LOCAL_EN)`（`:840/895/966`） |
| `0x10` | `MT753X_MFC` (`:73`) | **是**：debugfs 矩阵 `MFC=0x40404000`（`board10_gsw_matrix/00_preflight/debugfs_matrix_baseline.txt:1`）；探针 `off=0x10 value=0x40404000`（`board19_wp12merge/60_g6/mfc_after_add.txt`） | 是：`:758/818/859/873/931` |
| `0x74/0x78/0x7c/0x80/0x84/0x88/0x8c` | ATA1/ATA2/ATWD/ATC/TSRA1/TSRA2/ATRD（`:506-545`） | **是**：真实 ATU 命中两次——Boot #28 `port=4, mac=12:83:18:64:a3:50, loc=2`（`board17_wp12y/11_attrib_b28/g5v3/run_seed_anyvid.txt:10-11`）；Boot #36 `port=2, mac=01:00:5e:01:01:01, static=1`（`board19_wp12merge/60_g6/atu_after_add.txt`） | 是：`gsw_fdb_write()`（`:554-556`）、`gsw_fdb_cmd()`（`:524`） |
| `0x90/0x94/0x98` | VTCR/VAWD1/VAWD2（`:557-584`） | **是**：debugfs VTU 真表 `VID1 VAWD1=0x50440003 members=0x44`（`board10_gsw_matrix/10_t1_untagged/debugfs_t1_after_join.txt:10-13`） | 是：VTU 写路径 |

**裁定：PRESENT。** 这是全片证据最扎实的窗口：既有真值读，又有可回读的写，还有功能性证据
（VLAN/FDB 真的生效）。

---

### W2 `0x0100-0x0130` — LAG（PTC/PTHS/PTGC/PTGSC/SPTC）

**读过：否。写过：否。零板级访问。**

- 全证据树扫描：`grep -rInE "0x0?1[0-3][0-9a-f]\b" $S/board*/` → 仅命中 `dev_add_pack+0x104`
  这类**内核符号偏移**，无任何 GSW 寄存器访问。
- 驱动源码零引用：`$R/en7581_fp/en7581_gsw.c` / `en7581_gsw_regs.h` 无 `PTC`/`PTGC`/`SPTC`/`0x0100` 宏。
- 官方 `net` 零访问（`wp12ag_guard_extension_and_patch_cleanup.md:25`："官方 `net` 对
  `0x5000–0x51ff`、`0x7800–0x79ff` 零寄存器访问"；同文 §3 穷举 0x89F9 写点，无 `0x1xx`）。
- 唯一"证据"是 MT7531 RM p.60–65 的定义与复位值解码（`wp12af_next_packages_register_facts.md:44`
  与 §4：`PTGC0/1/2` 复位值 `0x1012/0x4312/0x6512` = 分组 (0,1)/(3,4)/(5,6)）——
  **这是手册数据，不是本板数据**。

**裁定：UNKNOWN。** 没有任何板级证据表明这 0x30 字节在 EN7581 上被解码。
**注意**：该段位于 `0x0000-0x0fff` ARL 页内，而该页在 `0x04/0x10/0x74-0x98` 上**确实响应**
（见 §1.2 与 §2/W1），所以"整页不存在"的可能性低；但 `0x100-0x130` 这具体 0x30 字节
从未被点名，不能据此判 PRESENT。

---

### W3 `0x1000-0x10ff` — Scheduler（MMSCR/ERLCR/GERLCR）

**读过：是（ERLCR/GERLCR）。写过：是（GERLCR 由驱动、ERLCR 由 ioctl/CLI）。**

| 偏移 | 寄存器 | 读证据 | 写证据 |
|---|---|---|---|
| `0x1040` | `ERLCR_P0` | **是**：`=0xdeadbeef`（`board19_wp12merge/30_g3/read_erlcr_1040.txt`）→ **port 0 缺席**（§1.3） | 否 |
| `0x10e0` | `GERLCR` | **是**：`=0x00000118`，Boot #35 与 #36 各一次（`read_gerlcr_10e0.txt`；`g4_result.json` `gerlcr_pre.value=280`） | **是**：驱动 `gsw_rmw(fp, MT753X_GERLCR, EGR_BC_MASK, EGR_BC_CRC_IPG_PREAMBLE)`（`en7581_gsw.c:1108`，`EGR_BC_CRC_IPG_PREAMBLE=0x18`，`en7581_gsw_regs.h`）→ 回读 `0x118` 与写入位一致（原有 `0x100` 保留） |
| `0x1240` | `ERLCR_P2` | **是**：`=0x00000000` 基线（`board19_wp12merge/40_g4/a_read_1240_pre.txt`） | **是**：ioctl `0x89F2 a=1000` → `0x00fa878f`（`g4_result.json` `g4b_erlcr_encoding_00fa878f`）；官方 CLI `egress-rate=1M` → **同一值** `0x00fa878f`（`g4d_cli_egress-rate_erlcr_recorded`）；清零 → `0`（`g4d_cli_egress-rate_clear_erlcr_zero`） |
| `0x1340` | `ERLCR_P3` | **是**：`=0x00000000`（`a_read_1340_pre.txt`） | 否 |
| `0x1000-0x1030`、`0x1050-0x1080`、`0x1090` | MMSCR 组 | **否** | **否** |

**裁定：PRESENT（ERLCR/GERLCR 双向实证，含官方 CLI 路径逐位一致）；MMSCR 子块 UNKNOWN。**
本窗口是全片**第二个最扎实**的：`0x1240` 的"写入值 = 回读值"是教科书级的寄存器存在性证明。

---

### W4 `0x2000-0x20ff` — per-port ARL（CKGCR/PCR/PIC/PSC/PVC/PPBV/BSR/STAG）

**读过：是（PCR/PSC/PVC/PPBV/SSP）。写过：是（同上）。STAG/BSR 从未点名。**

| 偏移 | 寄存器 | 读证据 | 写证据 |
|---|---|---|---|
| `0x2000` | `SSP_P(x)` | **是**：`SSP=0x0000ffff`（`debugfs_matrix_baseline.txt:3-8`） | 是：`gsw_rmw(fp, MT7530_SSP_P(...))`（`en7581_gsw.c:1480`） |
| `0x2004` | `PCR_P(x)` | **是**：p1=`0x00000000`、p2=`0x00400001`、p3/p4=`0x00400000`、p6=`0x001c0001`（`debugfs_matrix_baseline.txt:3-8`）；Boot #36 G5 探针 `0x2204/0x2304/0x2404 = 0x00400000`（`g5_result.json` meas 块） | 是：`gsw_rmw(fp, MT7530_PCR_P(i), PCR_MATRIX_MASK, ...)`（`:758/873/931` 等） |
| `0x200c` | `PSC_P(x)` | **是**：`PSC=0x000fff10`（真实位型）；桥接后 p2 变 `0x000fff00`（`debugfs_t1_after_join.txt:4`） | 是：`:722/867/925/1170` |
| `0x2010` | `PVC_P(x)` | **是**：`PVC=0x810001c0` / p6 `0x00000120` | 是：`:721/817/872/891` |
| `0x2014` | `PPBV1_P(x)` | **是**：`PPBV1=0x00010000`（= `G0_PORT_VID_DEF=0` 之外的硬件 PVID 编码，`wp12y_board26_report.md` §4） | 是：`:719/887/953` |
| `0x2020-0x2030` | STAG01/23/45/67 + BSR_EXT1 | **否**（驱动零访问：`en7581_gsw.c` 只在 `gsw_probe_window()` 里把它当字符串 `"per-port-5 0x2020-0x2030"`，`:176-177`；board 上从未读） | **否** |

**裁定：PRESENT（PCR/PSC/PVC/PPBV/SSP 双向实证）；`0x2020-0x2030` UNKNOWN。**
⚠️ 注意：`wp12p4_write_guards.md` §1.2 以"Boot #28 运行 4136 s 且 `net` 100 ms 定时器活跃"
为据判定该段"确实存在"——**这是"没崩"推断**，按用户口径**不算存在证据**。本波如实标 UNKNOWN。

---

### W5 `0x3000-0x30ff` — MAC（PMCR/PMEEECR/PMSR/PINT/LPDET/GMACCR）

**读过：是（PMCR、PMSR_P2）。写过：是（PMCR）。其余子寄存器从未点名。**

| 偏移 | 寄存器 | 读证据 | 写证据 |
|---|---|---|---|
| `0x3000+p*0x100` | `PMCR_P(x)` (`:342` 类似) | **是**：p1=`0x00058300`、p2=`0x0005e30b`、p6=`0x0005e33b`（`debugfs_matrix_baseline.txt:3-8`） | 是：`:777/804/829/862/920/943/1149/1168/1249` |
| `0x3008+p*0x100` | `PMSR_P(x)`（只读状态） | **是（U-Boot 直读）**：`md.l 0x1fb5b208 1` → `1fb5b208: 00000000`，**31 次**出现在全部 boot 日志；`0x1fb5b208 - 0x1fb58000 = 0x3208 = PMSR_P2`（`/home/free/real/wp11/wp12y-boot34-h1.log:137-138`） | —（RO） |
| `0x3004` | `PMEEECR` | **否** | **否** |
| `0x3010/0x3014` | `PINT_EN/PINT_STS` | **否** | **否** |
| `0x3018+p*0x100` | `DBG_CNT` | 否 | 是：`gsw_rmw(fp, MT7531_DBG_CNT(i), ...)`（`:868/926`） |
| `0x3060/0x3064` | MAC 块空洞 | **否** | **否**（仅 QEMU 探针出现过 warning，`wp12p4_qemu/40_probe_warning_ranges.log`） |
| `0x3080-0x309f` | S17 ACL/队列表命令窗 | **否** | **否**（**现已守卫**，`block_aclq_win` 读+写拒绝，`wp12p4_write_guards.md:20`） |
| `0x30c0` | `LPDET_CTRL` | **否** | **否** |
| `0x30e0` | `GMACCR` | **否** | **否**（`en7581_gsw_set_l2mtu()` 会写，但仅当 l2mtu 变；全证据树无 l2mtu 变更记录，板面 `l2mtu=1500/1600` 恒定） |

**裁定：部分 PRESENT（PMCR/PMSR/DBG_CNT）；`PMEEECR/PINT/LPDET/GMACCR` = UNKNOWN；
`0x3060/0x3064` 空洞 UNKNOWN；`0x3080-0x309f` 已守卫，硅上从未点名。**

---

### W6 `0x4000-0x47ff` — MIB 计数器

**读过：是（但按端口分裂）。写过：否（窗口内）。**

| 偏移 | 归属 | 读证据 |
|---|---|---|
| `0x4000` | **port 0** MIB | **是 → `0xdeadbeef`**：Boot #35 与 #36 各一次（`board19_wp12merge/30_g3/read_mib_4000.txt`；`35_hang_0x6200/serial_full.log:1445`）→ **port 0 子块 ABSENT**（§1.3） |
| `0x4200-0x42ff` | **port 2** (lan2) | **是（活计数器）**：Boot #36 G7 `tx unicast +30`、`tx byte`（设计不发布）；Boot #10 `rx 1024-1518=110`、`rx byte=187570`（`board10_gsw_matrix/20_t2_vlan/mib_tag_ingress.json` delta.eth2） |
| `0x4300-0x43ff` | **port 3** (lan3) | **是（活计数器）**：Boot #36 G7 `rx unicast +30`、`rx byte +47072`（`board19_wp12merge/70_g7/delta_traffic.json:48-49`；30 帧 × ~1568 B 自洽）；Boot #11 `rx broadcast 2/tx broadcast 2/rx packet 7`（`board11_wp12e/20_s1_s3/s3_egress_traffic.json`） |
| `0x4400-0x44ff` | **port 4** (lan4) | 间接：`mac->port_count=3` 时会刷新；未单独取证 |
| `0x4100/0x4500/0x4600` | port 1/5/6 | **否**（UNKNOWN） |
| `0x4030-0x403c` | port 0 的 TX 长度桶（RM p.524–526 `RO`） | **否**（`block_qos_win` 默认**只拒写、读放行**，`wp12p4_write_guards.md:21`，但板上从未读） |
| `0x4fe0` | `MIB_CCR`（**在窗口 0x4000-0x47ff 之外**） | 否 | 写：是，`en7581_gsw_mib_reset()` 每次 init 写 `CCR_MIB_FLUSH|CCR_MIB_ACTIVATE`（`en7581_gsw.c:503-504`，调用点 `:857/915` 与 `en7581_switch_ops.c:182`） |

**裁定：PRESENT（port 2/3/4 子块实证为活硬件计数器）；port 0 子块 ABSENT（0xdeadbeef）；
port 1/5/6 子块、`0x4030-0x403c` 读 = UNKNOWN。**

**回答用户问题 2 的直接证据**（见 §4）。

---

### W7 `0x5000-0x51ff` — Port 5 SGMII

**读过：否。写过：否。零板级访问。**

- 全证据树：`grep -rInE "0x5[01][0-9a-f]{2}\b" $S/board*/` → **零命中**。
- 驱动零引用（`en7581_gsw.c` 的 `0x50xx` 命中全是 `0x5000` 以外的字符串/注释；
  `SGMII` 只出现在 Port 6 守卫注释与 GDM4 的 `SGMII1` 宏，与 GSW 孔径无关）。
- 官方 `net` 零访问（`wp12ag:25`、`:85` 明确"Port 5 SGMII `0x5000–0x51ff` = 放行（见 §3 裁定）"，
  因为"官方零访问"）。
- 手册事实：MT7531 RM §1.1 定义 `0x5000-0x51ff` = "Port 5 SGMII registers"（512 B），
  §7.4 只逐寄存器展开 `sgmii_reg_0`（`+0x5000`，p.713–729）与 `sgmii_reg_phya_0`（`+0x5100`，p.729–730）；
  §5.3.1 的 `0x30B8 SGMII_2P5G_SPD_CTRL` 含**成对**的 P5/P6 位，证明 MT7531 有两个 SGMII 实例
  （`wp12ad_register_reference_sources.md:96-104`）。

**裁定：UNKNOWN，且属于最高风险未知。** 理由：
1. 同构的 Port 6 块（`0x6000-0x61ff`）**已证挂死**（W8），且相邻的 `0x6200` **单读即挂死**
   （Boot #35/#36 两次复现，`board19_wp12merge/80_g8/g8_result.json`）。
2. Port 5 与 Port 6 在 MT7531 上是**同构的两个 SGMII 实例**（`SGMII_REG_BASE(p)=0x5000+(p-5)*0x1000`）。
   若 EN7581 只例化了一个（或零个）SGMII 实例，`0x5000` 很可能与 `0x6000`/`0x6200` 同样不可解码。
3. **但**：本板 `switch1 MediaTek-MT7531AE` 的 strap 是 `PAD_DUAL_SGMII_EN` 相关路径
   （`en7581_gsw.c:1054-1062` 只在 `gsw_chip_is_mt7531` 时走，本板不走），
   所以无法从驱动分支推断 Port 5 是否存在。

**结论：`0x5000-0x51ff` 是我们后端**唯一可能主动访问、且完全没有任何存在性证据的窗口**。
若后端需要它，必须上板单读验证，且必须按"整轮最后一次访问 + 看门狗 + 串口全程"的协议执行。**

---

### W8 `0x6000-0x61ff` — Port 6 SGMII（**现已守卫**）

**读过：否（守卫后）；写过：是（守卫前，且正是写导致挂死）。**

#### W8.1 `0x6020`：真实写过，且挂死（三次独立复现）

| Boot | 镜像 / 守卫 | 事件 | 证据 |
|---|---|---|---|
| **#31** | 旧模块 `09cd90f9`，**无守卫** | `unicast-fdb print` → 21 s 无 prompt → 板失联，串口全静默 → 看门狗复位 | `board17_wp12y/wp12y_board26_report.md` §5.2 |
| **#33** | 同上（归因专用，串口全程 900 s） | uptime 57 s 触发 → 66 s 无 prompt → 串口全静默 → `AN7581DRAMC` + 第二个 `U-Boot 2025.01` | 同上；`board17_wp12y/16_boot33_hangattr/serial_boot33_copy.log` |
| **#34 G4** | 新模块 `21435a37`，**运行期 `block_music_win=0`** | 同命令 → **76.15 s 无 prompt**、TCP22+ping 双失联、串口窗口 **0 条** reject、看门狗复位回 U-Boot | `board18_wp12z2/40_boot34_g4/serial_window_g4.log`；`wp12z2_board34_report.md` §5 |

用户态首条硬件动作是 `FUN_000603d4(sw, 0x6020, 0x98003fff)`（`wp12z2_h1_fix_qemu.md` §1），
即 **`writel(0x6020, 0x98003fff)` 是真实下发的**。挂死发生在 `spin_lock_irqsave` 内的 MMIO
（写或随后的读，二者之一不返回），表现为串口全静默 + SoC 看门狗。

#### W8.2 守卫开启后的行为（Boot #34 G2 / #35 G2 / #36 G2）

`board18_wp12z2/20_boot34_g2/serial_window_g2.log`（40.324704–40.386743 s，**10 条**）：

```
[   40.324704] en7581_fp: music-window reg 0x6020 rejected (absent on EN7581)
... ×10 ...
```

Boot #35/#36 换成新日志串，且覆盖面更广（`board19_wp12merge/20_g2/dmesg_after.txt:24-33, 41-50`）：

```
[   39.911911] en7581_fp: Port 6 SGMII block reg 0x6020 rejected (absent on EN7581)   ×10
[   52.313332] gsw_valid_off: 992 callbacks suppressed
[   52.313348] en7581_fp: Port 6 SGMII block reg 0x6040 rejected (absent on EN7581)   ×10
```

**判读**：`0x6020`（`unicast-fdb print`，39.9 s）与 `0x6040`（52.3 s，触发者未在 G2 脚本中显式命名；
G2 时间线在两者之间只有 ATU 播种 / learn / ping，**归因未证实**，疑为 `net` 的 ACL/QoS 定时器或
`host print` 的旁路）都在守卫处被 `-EINVAL` 拦下，**从未到达 MMIO**。
（`g2_result.json` 的 `g2_port6_rejected_in_serial` 只断言"串口出现 Port 6 拒绝"，不对触发者定性。）
`unicast-fdb print` 0.15 s 返回空列表（`board19_wp12merge/20_g2/unicast_fdb_print.txt` 为空）。

#### W8.3 `0x6100/0x6110`：探针显式 -EINVAL

```
B19P mode=r off=0x6100 ret=-22 errno=22 new_probe_read=0 new_port6=1
B19P mode=r off=0x6110 ret=-22 errno=22 new_probe_read=0 new_port6=1
```

（`board19_wp12merge/30_g3/read_port6_6100.txt`、`read_port6_6110.txt`；Boot #36 G3 判 PASS）

**裁定：W8 = ABSENT（证死）。** 这不是"推断"，是三次独立挂死 + 一次成功的守卫拦截。
`0x6004`（Port 6 `PCS_DEVICE_IDENTIFIER`）从未被点名，但同在死块内。

#### W8.4 相邻边界：`0x6200` 单读即挂死（重要负结果）

`board19_wp12merge/80_g8/g8_result.json`：

```json
"g8_6200_read_accepted": {"ok": false, "detail": "0x6200 read did not return within 25 s (matches Boot #35 hang)"},
"g8_board_alive_after":  {"ok": false},
"serial_has_uboot_restart": true,
"verdict": "READ_DID_NOT_RETURN"
```

Boot #35 首次（`35_hang_0x6200/serial_full.log:1449` 后无任何输出 → `AN7581DRAMC`），
Boot #36 第二次复现。**`0x6200` 在守卫域之外**（守卫是 `0x6000-0x61ff`），所以该次读被真实下发。

→ **`0x6200-0x6fff` 是未验证空洞，禁止板级触碰**（`wp12merge_boot35_hang_0x6200.md` §4 已定此约束）。

---

### W9 `0x7000-0x7fff` — SYS/TOP（SYS_CTRL/PHY_IAC/CREV）

**读过：是（0x7ffc、0x701c、0x7800、0x781c）。写过：是（0x701c、0x7000）。**

| 偏移 | 寄存器 | 读证据 | 写证据 |
|---|---|---|---|
| `0x7000` | `SYS_CTRL` (`:100`) | **否**（无回读） | **是（弱证）**：`gsw_wr(fp, MT7530_SYS_CTRL, SYS_CTRL_PHY_RST)`（`en7581_gsw.c:1156`，`is_mt7530` 分支每 boot 执行）。**按用户口径不算存在证据**（只有"没崩"） |
| `0x701c` | `MT7531_PHY_IAC` (`:608`) | **是（U-Boot 直读）**：`md.l 0x1fb5f01c 1` → `1fb5f01c: 00a51840`，**31 次**（`/home/free/real/wp11/wp12y-boot34-h1.log:135-136`） | **是（U-Boot 直写）**：`mw.l 0x1fb5f01c 0x80a51840`（同文件 `:134`），31 次 |
| `0x7800` | `MT753X_TRAP` (`:244`) | **是（驱动轮询）**：`gsw_poll_nonzero(fp, MT753X_TRAP, 100000)`（`en7581_gsw.c:1134`），超时会 `dev_warn("GSW TRAP poll timed out")`；**全部 boot 日志中该 warning 出现 0 次** → 轮询成功返回非零 | — |
| `0x780c` | `MT7531_TOP_SIG_SR` (`:126`) | **否**（只在 `gsw_chip_is_mt7531` 分支读，本板不走） | — |
| `0x781c` | `MT7531_CREV` (`:113`) | **是 → `0xdeadbeef`**：每 boot 的 identify 行（`board19_wp12merge/10_g1/dmesg_boot_full.txt:229`；最早 `board1/rollback1/wp12-rollback1.log:475`） | — |
| `0x7820/0x78a8` | `PLLGP_EN/PLLGP_CR0` | **否**（只在 `gsw_chip_is_mt7531` 分支；本板 `is_mt7530`） | **否** |
| `0x7c0c/0x7c10` | `GPIO_MODE0/1` | **否**（同分支门） | **否** |
| `0x7ffc` | `MT7530_CREV` (`:109`) | **是 → `0x75300000`**：Boot #35/#36 探针（`read_crev_7ffc.txt`）+ 每 boot identify 行 | — |

**裁定：部分 PRESENT（`0x7ffc`/`0x701c`/`0x7800` 实证读写）；`0x781c` = ABSENT（返回哨兵）；
`0x7000` = 写过但无回读（弱证）；`0x7804/0x7818/0x7820/0x78a8/0x7c0c/0x7c10` = UNKNOWN。**

**关键纠正**：`0x781c=0xdeadbeef` **不能**外推为"0x78xx 段不可信"。同段内 `0x7ffc` 与 `0x7800`
均返回真值。`wp12ak:183` 的表述应改为"`0x781c`（MT7531 CREV）这一具体寄存器未解码"。

---

## 3. 四个专项问题的直接回答

### Q1. 本板成功读到的**最高** GSW 偏移是多少？

**`0x7ffc` = `EN7581_GSW_REG_MAX`，读回 `0x75300000`。**

```
B19P mode=r off=0x7ffc ret=8 errno=0 new_probe_read=1 new_port6=0
B19P value=0x75300000
```

（`board19_wp12merge/30_g3/read_crev_7ffc.txt`；Boot #36，2026-12-03T09:24Z。
同一值在 Boot #35 `35_hang_0x6200/serial_full.log:1444` 与每 boot 的 identify 行
`board19_wp12merge/10_g1/dmesg_boot_full.txt:229` 重复出现。）

这是孔径（`0x8000`）内可访问的最后一个 4 字节对齐字，即**理论最高可读偏移**。
换句话说：**"最高可读"这一维度已被打满**，`0x7ffc` 之上的 `0x8000+` 在 DTS 映射之外。

补充：**实际的最高"读成功的非 0x7ffc 偏移"是 `0x701c`（PHY_IAC）**（U-Boot `md.l` 直读，
31 次）与 `0x781c`（返回哨兵）。再往上是 `0x7ffc`。

### Q2. 有没有板级证据证明 MIB 块 `0x4000-0x47ff` 有响应（ethtool -S 返回合理非零计数器）？

**有，而且不止一次。**

**证据 A（Boot #36，2026-12-03，最新）** —— `board19_wp12merge/70_g7/delta_traffic.json:48-49`：

```json
"rx unicast": 0,
"tx unicast": 30
```

G7 gate 判定（`board19_wp12merge/logs/g7_20261203_172144.log`）：

```
g7_tx_unicast_increased                                  PASS
g7_eth3_rx_unicast_nonzero                               PASS
g7_eth3_rx_byte_nonzero                                  PASS
g7_any_counter_increased                                 PASS
g7_negctl_counters_quiet                                 PASS
```

对应 `board19_wp12merge/70_g7/g7_result.json` 的判据：lan2 `tx unicast +30`、lan3 `rx unicast +30`、
`rx byte +47072`；静默负向对照全 0。**自洽性**：30 帧 × ~1568 B ≈ 47040，与 `rx byte +47072` 吻合。

**为什么这条证据是决定性的**：`rx unicast`（idx 95）与 `tx unicast`（idx 96）是 C3 新增的
名字表项（`$R/en7581_fp/en7581_gsw.c:2807-2808`），它们的值**只能**由
`gsw_mib_read()`（`:509-516`）从 GSW MMIO `0x4000 + port*0x100 + off` 读出。
软件 fast-path 计数器走的是另外的 4 个名字（`driver rx packet` 等，`switch_port.c:100-103`）。
因此这两个字段的非零增量 = **MIB 块在 port 2/3 子块上确实是活硬件计数器**。

**证据 B（Boot #10，2026-12-01）** —— `board10_gsw_matrix/20_t2_vlan/mib_tag_ingress.json`
（delta，4 s / 180 KB UDP 广播）：

```
"rx broadcast": 133, "rx multicast": 8, "rx 64": 0, "rx 65-127": 3,
"rx 128-255": 6, "rx 512-1023": 22, "rx 1024-1518": 110, "rx byte": 187570,
"tx broadcast": 133, "tx multicast": 7, "tx 512-1023": 22, "tx 1024-1518": 110,
"rx packet": 141, "tx packet": 140, "rx drop": 0, "tx drop": 0
```

原始 `mib0`/`mib1` 文本块（同文件 `:120-160`）显示 `NIC statistics:` 表头与真实累加值，
且 `mib1 - mib0` 的 delta 与 4 s 的广播流量吻合。报告结论
`board10_gsw_matrix/wp12_board10_gsw_matrix_report.md:19`：
"50 帧线缆 MIB 四向对称 52/52/52/52"。

**证据 C（Boot #11）** —— `board11_wp12e/20_s1_s3/s3_egress_traffic.json`：
`eth2 {rx broadcast 2, tx broadcast 2, rx packet 8, tx packet 7}`、
`eth3 {rx broadcast 2, tx broadcast 2, rx packet 7, tx packet 8}` —— 双向对称，符合 paced 流。

**必须同时登记的负结果**：`0x4000`（**port 0** 的 MIB 基址）单读 = `0xdeadbeef`
（`board19_wp12merge/30_g3/read_mib_4000.txt`）。这与证据 A/B/C 不矛盾，因为
`mac->port_count=3` 只刷新 port 2/3/4（§1.4）。

### Q3. 有没有证据说明 EN7581 是否呈现 Port 5 SGMII（`0x5000-0x51ff`）？

**没有。零证据——既无"存在"证据，也无"不存在"证据。**

- 全证据树 `grep -rInE "0x5[01][0-9a-f]{2}\b" $S/board*/` → **零命中**。
- 驱动源码零引用（§2/W7）。
- 官方 `net` 零访问（`wp12ag:25`）。
- 审计文档的表述是"**net 从不碰它**"（`wp12ag:85` "Port 5 SGMII `0x5000–0x51ff` … 放行（见 §3 裁定）"），
  这**只是说官方不访问**，**不是**说它存在或不存在。

**我们后端会不会碰它？** 当前**不会**：`$R/en7581_fp/en7581_gsw.c` 无任何 `0x50xx` 偏移。
但若将来实现 C19（LAG）或需要 SGMII PCS 编程，则会。

**风险提示**：Port 5 与 Port 6 在 MT7531 上同构（`SGMII_REG_BASE(p)=0x5000+(p-5)*0x1000`），
而 Port 6 块**已证挂死**、`0x6200` **单读即挂死**。若 EN7581 未例化 Port 5 的 SGMII 实例，
`0x5000` 的行为可能同样致命。**这是九个窗口里风险最高的未知。**

### Q4. 在 dmesg 里出现过错误码（-EINVAL/-ENODEV）的寄存器地址清单

| 地址 | 错误码 | 来源 | 语义 | 证据 |
|---|---|---|---|---|
| `0x6100` | `-EINVAL (-22)` | `gsw_valid_off()`（Port 6 守卫） | **守卫拒绝，从未到达 MMIO**。不能据此判"硅上不存在" | `board19_wp12merge/30_g3/read_port6_6100.txt`；Boot #34/#35/#36 均有 |
| `0x6110` | `-EINVAL (-22)` | 同上 | 同上 | `read_port6_6110.txt` |
| `0x6020` | （无错误码；写被守卫拒绝，日志 `rejected`） | 同上 | 守卫前**真实写过并挂死** → **证死** | `board18_wp12z2/20_boot34_g2/serial_window_g2.log`；`board19_wp12merge/20_g2/dmesg_after.txt:24-33` |
| `0x6040` | （同上，`rejected`） | 同上 | 守卫拒绝，从未到达 MMIO | `board19_wp12merge/20_g2/dmesg_after.txt:41-50` |
| `0x13c2` | `-EINVAL` | `gsw_valid_off()`（**未对齐**：`0x13c2 & 3 != 0`） | **不是存在性判定**，是地址对齐拒绝 | `wp12p4_qemu/40_probe_warning_ranges.log`（**QEMU**，非板） |
| `0x1040`（写） | `-EPERM (-1)` | `gsw_probe_access()`（`probe_write_enable=0`） | **权限拒绝，不是存在性** | `board19_wp12merge/30_g3/write_denied_1040.txt` |

**重要**：**没有任何 GSW 寄存器返回过 `-ENODEV`**。全证据树中唯一的 `-ENODEV` 是
QEMU 脚手架里 `type->init()` 因无 GSW 实例返回的（`wp12z2_h1_fix_qemu.md` §4.0），
那**不是寄存器访问**。

**同样重要**：**`0x6200` 既没有返回值也没有错误码——它挂死**（§2/W8.4）。
"无错误码"在 `0x6200` 这一例上恰恰是**最坏的证据**。

---

## 4. 九窗口证据强度排序（供设计 agent 直接引用）

| 强度 | 窗口 | 理由 |
|---|---|---|
| **A（读写双向 + 功能实证）** | W1（ARL 主力）、W3（ERLCR/GERLCR）、W4（PCR/PSC/PVC/PPBV/SSP） | 有"写入 = 回读"闭环或功能性生效 |
| **B（读实证 + 自洽增量）** | W6（port 2/3/4 子块）、W5（PMCR/PMSR）、W9（0x7ffc/0x701c/0x7800） | 有真值读，但缺回写或只有间接功能证据 |
| **C（证死）** | W8（0x6000-0x61ff）、W6 的 port 0 子块（0x4000）、W9 的 0x781c | 返回哨兵 / 挂死 |
| **D（子块未知，但父块已证活）** | W3-MMSCR、W4-STAG(0x2020-0x2030)、W5-PMEEECR/PINT/LPDET/GMACCR、W5-空洞 0x3060/0x3064、W9-0x7820/0x78a8/0x7c0c | 同页内有实证，但该具体偏移从未点名 |
| **E（纯未知，父块也无证据）** | **W2（0x0100-0x0130）**、**W7（0x5000-0x51ff）** | 零访问、零手册外证据；W7 还有同构块已证死的高风险 |

---

## 5. 仍需上板的工作（按**风险从低到高**排序）

> 通用安全协议（每一轮都必须遵守）：
> 1. 单飞锁 + RAM-only（无 saveenv/NAND 写）；`write-sect` 前后必须 0/0。
> 2. 串口全程采集（含 `AN7581DRAMC`/`U-Boot` 重启 banner）；`0x6200` 之后视为危险区。
> 3. 每次**只读一个偏移**（`b19_probe r <off>`），一次一行，绝不批量。
> 4. 若该轮出现挂死：立即断电保持 ≥32 s，记录串口，**不得在同一 boot 内重试**。
> 5. 写探针只在"读已返回非 `0xdeadbeef` 真值"之后才允许，且先 `probe_write_enable=1`、
>    写完立刻 `probe_write_enable=0`，并在同一轮内回读验证/恢复。

| 序 | 探针 | 偏移 | 为什么这个顺序 | 预期风险 | 判定用途 |
|---|---|---|---|---|---|
| **P1** | **`0x4030` 单读** | `0x4030` | **当前守卫 `block_qos_win` 只拒写、读放行**（`wp12p4_write_guards.md:21`），所以这是**唯一不需要改参数就能做的"未点名偏移"读**；且它在**已证活的 MIB 页**内 | **最低** | 若读回 `0xdeadbeef` → 证实它是 port 0 MIB（B 案裁定成立）；若读回非哨兵 → 说明 `0x4030` 是真实可读寄存器，B 案的"RO 计数器"裁定需重审 |
| **P2** | W3-MMSCR 读 | `0x1000`、`0x1050`、`0x1090` | 同在**已证活的 Scheduler 页**（`0x10e0` 真值、`0x1240` 可写可回读）；这三个是 MMSCR 组的代表偏移 | 低 | 确认 MMSCR（C22 每队列整形）是否存在 |
| **P3** | W4-STAG 读 | `0x2020`、`0x2024`、`0x2028`、`0x202c`、`0x2030` | 同在**已证活的 0x2000 页**（PCR/PSC/PVC/PPBV 全真值）；`wp12p4` 已明确不守卫 | 低 | 确认 STAG01/23/45/67 + BSR_EXT1 是否存在（C17 风暴抑制） |
| **P4** | W5 残余读 | `0x3004`(PMEEECR)、`0x3010`(PINT_EN)、`0x3014`(PINT_STS)、`0x30c0`(LPDET)、`0x30e0`(GMACCR) | 同在**已证活的 MAC 页**（PMCR/PMSR/DBG_CNT 全真值） | 低 | C23（EEE）、C24（环路检测）、MTU 能力 |
| **P5** | W2-LAG 读 | `0x100`、`0x104`、`0x108`、`0x10c`、`0x110`、`0x114`、`0x118`、`0x11c`、`0x120` | 在**已证活的 ARL 页**（`0x04/0x10/0x74-0x98` 真值），但 `0x100-0x130` 这具体 0x30 字节从未点名 | 低-中（页活，但偏移未测） | C19（LAG/trunk） |
| **P6** | W5 空洞读 | `0x3060`、`0x3064` | 在已证活的 MAC 页内，但 `wp12ak:157` 判为"MAC 块空洞"（RM 零命中） | **中**（若真是空洞可能像 0x6200 一样挂死） | 确认空洞（C9 的 `0x3080` 前哨） |
| **P7** | W9 残余读 | `0x7000`（SYS_CTRL 回读）、`0x7804`、`0x7818`、`0x7820`、`0x78a8` | 在已证活的 SYS/TOP 页（`0x701c`/`0x7ffc`/`0x7800` 真值） | 中（页活，但 PLL 寄存器写有副作用；**只读不写**） | MT7531 PLL/GPIO 路径是否需要 |
| **P8** | W9-GPIO 读 | `0x7c0c`、`0x7c10` | 同在 SYS/TOP 页尾；`wp12ag:86` 明确"放行" | 中 | MT7531 GPIO mux 路径 |
| **P9** | **W7-Port5 SGMII 单读** | `0x5000`（必要时再 `0x5020`、`0x5128`） | **最后一个做**。整块零证据，且同构的 Port 6（`0x6000`）与相邻 `0x6200` 均已证挂死。**必须安排在整轮最后一次访问**，前提取完所有其它数据、write-sect、export | **最高（预期可能挂死）** | 决定 W7 是 PRESENT 还是 ABSENT；直接决定后端能否实现 Port 5 相关能力 |

**明确禁止（不得探测）**：

- `0x6200 – 0x6fff`：`0x6200` 已两次单读挂死（Boot #35/#36）；
  `0x61ff` 之后无任何官方访问证据（`wp12merge_boot35_hang_0x6200.md` §4）。
- `0x6000 – 0x61ff`：已守卫，**不得为探测而关 `block_music_win`**
  （Boot #34 G4 已证关守卫即复现硬挂）。若确需 `0x6004`，只能走
  `gsw_probe_access()` 的"永不放宽"分支（它也无条件拒绝，见 `en7581_gsw.c:2922-2934`）。
- 任何**写**探针，除非该偏移的**读**已先返回非哨兵真值（§5 通则 5）。

**P1 的特别说明**：如果只允许做**一个**探针，做 **P1（`0x4030`）**——它是唯一"守卫已放行读"
且"位于已证活页内"的未点名偏移，信息增益最高、风险最低，且直接裁定 wp12ak §3 的 B 案
（`0x4030` 是 RO 计数器还是 QoS 命令窗）。

---

## 6. 自检与证据边界

- [x] 每个"读过/写过"结论都有 `path:line` 或明确的"零命中"反证命令。
- [x] **未**用"驱动没崩"当存在证据：W4-STAG、W5-GMACCR、W9-SYS_CTRL 均如实标 UNKNOWN/弱证。
- [x] 未修改任何既有文件；本文件与 `SHA256SUMS.wp12am` 为新建。
- [x] 未构建、未上板、未触碰板卡/CLI/relay；零 git。
- [x] 纠正了两条既有文档的过度推广：
  1. `wp12ak:183`"`CREV[0x781c]=0xdeadbeef` 已证 0x78xx 段不可信" → 应为"0x781c 这一寄存器未解码"（§1.3、§2/W9）。
  2. `wp12p4_write_guards.md` §1.2 以"运行 4136 s 没崩"判 `0x2020-0x2030` 存在 → 按用户口径**不算存在证据**，本波标 UNKNOWN（§2/W4）。

### 6.1 证据文件清单（本波引用）

| 文件 | 内容 |
|---|---|
| `board19_wp12merge/30_g3/read_crev_7ffc.txt` | `0x7ffc = 0x75300000`（最高可读偏移） |
| `board19_wp12merge/30_g3/read_mib_4000.txt` | `0x4000 = 0xdeadbeef`（port 0 MIB 缺席） |
| `board19_wp12merge/30_g3/read_erlcr_1040.txt` | `0x1040 = 0xdeadbeef`（port 0 ERLCR 缺席） |
| `board19_wp12merge/30_g3/read_gerlcr_10e0.txt` | `0x10e0 = 0x00000118`（GERLCR 真值） |
| `board19_wp12merge/30_g3/read_port6_6100.txt` / `read_port6_6110.txt` | `-EINVAL`（守卫） |
| `board19_wp12merge/30_g3/dmesg_after.txt:29-32` | 三真值一哨兵同批 |
| `board19_wp12merge/40_g4/g4_result.json` + `a_read_1240_pre.txt` 等 | ERLCR 写读闭环 `0x00fa878f` |
| `board19_wp12merge/50_g5/g5_result.json` | CFC/PCR 镜像读写真值 |
| `board19_wp12merge/60_g6/atu_after_add.txt`、`mfc_after_add.txt` | ATU 命中 + `MFC=0x40404000` |
| `board19_wp12merge/70_g7/delta_traffic.json:48-49` | MIB `tx/rx unicast` 增量 |
| `board19_wp12merge/80_g8/g8_result.json` | `0x6200` 单读挂死（第二次） |
| `board19_wp12merge/35_hang_0x6200/serial_full.log:1444-1449` | `0x6200` 挂死（第一次）+ 三真值一哨兵 |
| `board19_wp12merge/10_g1/dmesg_boot_full.txt:229` | identify 行（0x7ffc 真值 / 0x781c 哨兵） |
| `board18_wp12z2/20_boot34_g2/serial_window_g2.log` | 10 条 `0x6020 rejected`（守卫生效） |
| `board18_wp12z2/40_boot34_g4/serial_window_g4.log` | 关守卫 → 挂死（证伪） |
| `board18_wp12z2/wp12z2_board34_report.md` §3/§5 | G2/G4 判读 |
| `board17_wp12y/wp12y_board26_report.md` §5.2 | #31/#33 硬挂原始记录 |
| `board17_wp12y/11_attrib_b28/g5v3/run_seed_anyvid.txt:10-11` | ATU 真实命中（`port=4`） |
| `board11_wp12e/20_s1_s3/s3_egress_traffic.json` | MIB 双向对称小增量 |
| `board11_wp12e/20_s1_s3/debugfs_s1_after_join.txt:2,7` | port 0/5 = `0xdeadbeef`，其余真值 |
| `board10_gsw_matrix/00_preflight/debugfs_matrix_baseline.txt:1-8` | 端口图案（核心证据） |
| `board10_gsw_matrix/10_t1_untagged/debugfs_t1_after_join.txt:2-18` | PCR 变化 + VTU/ATU 真表 |
| `board10_gsw_matrix/20_t2_vlan/mib_tag_ingress.json` | ethtool -S 原始块 + delta |
| `board10_gsw_matrix/wp12_board10_gsw_matrix_report.md:19` | "线缆 MIB 四向对称 52/52/52/52" |
| `board9_wp12d/10_boot_verify/dmesg_boot.txt:229` | 最早 identify 行 |
| `board1/rollback1/wp12-rollback1.log:475` | 0x781c=deadbeef 最早记录 |
| `/home/free/real/wp11/wp12y-boot34-h1.log:134-138` | U-Boot `mw.l`/`md.l` 0x701c + 0x3208 实测 |
| `$R/en7581_fp/en7581_gsw.c:436-437,462,503-516,1134,1156,2811-2828,2922-2934` | 驱动读写点 |
| `$R/en7581_fp/en7581_gsw_regs.h:61-66,69,73,91,100,109,113,126,244,285,443,486,506-584,608` | 寄存器定义 |
| `$S/switch/wp12ak_unguarded_hang_risk_audit.md` | 风险普查（§3.3/§5.4） |
| `$S/switch/wp12ag_guard_extension_and_patch_cleanup.md:25,79,85-92` | 守卫范围与 Port 5 裁定 |
| `$S/switch/wp12ad_register_reference_sources.md:64-104,249-287` | RM 页号与 Port5/6 同构推断 |
| `$S/switch/wp12af_next_packages_register_facts.md:44,224-320` | LAG/MMSCR 手册事实 |
| `$S/switch/wp12p4_write_guards.md:20-22,§1.2` | `block_qos_win` 只拒写、STAG 裁定 |
| `$S/BOARD_BOOT_LEDGER.md` #35/#36 条目 | 两轮上板的门判定 |

（完）
