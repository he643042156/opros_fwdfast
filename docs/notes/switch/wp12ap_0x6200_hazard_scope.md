# WP12ap — 0x6200 挂死事件的危险区范围与守卫边界裁定

- 日期：2026-12-03（UTC）
- 角色：R5（只读研究波；无构建、无上板、无 git、零改动既有文件）
- 触发事实（Boot #35 / #36，两次复现）：
  - 对 GSW 偏移 **0x6200** 的单次 32 位读 → AXI 总线停摆 → SoC 看门狗复位回 U-Boot；
  - **0 条 oops/panic/BUG**（与 H1 的 `0x6020` 同型：`readl` 在 `spin_lock_irqsave` 内死等，IRQ 关闭 → 串口静默）；
  - 现有守卫只覆盖 `0x6000–0x61ff`，0x6200 正好在守卫外一个字节，被探针放行后裸 `readl`。
  - 证据：`$S/board19_wp12merge/35_hang_0x6200/serial_full.log`（sha256 `ff0bbc64…`）、
    `$S/board19_wp12merge/wp12merge_boot35_hang_0x6200.md`（sha256 `de122d3e…`）。
- 约定：`$R=/home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod`、`$S=$R/realdevice_merge/staging/wp12`、
  `$M=$R/en7581_fp_merge`（合并树）、`$B=$R/en7581_fp`（共享基线）、`$P=$R/en7581_fp_work_p4`（P4 工作副本）、
  `$N=$S/switch/wp12p3_qemu/work/root/ros/nova/bin/net`（sha256 `fc7ab1e5…`）。

---

## 0. 结论速览

| 项 | 裁定 |
|---|---|
| **危险区实测下界** | **0x6200**（Boot #35/#36 两次复现：单读即挂） |
| **危险区实测上界** | **未知**；0x6200 以上至 0x6fff 整段无任何硅片解码证据，必须按危险处理 |
| **手册是否显式声明 0x6200–0x6fff 是洞** | **否（手册根本没提这一段）**。RM §1.1（p.6）只给出块级映射：`0x6000–0x61ff` = Port 6 SGMII registers（512 B）；下一块是 `0x7000–0x77ff` = Switch system control。**0x6200–0x6fff 在 §1.1 表中完全不存在（表格从 0x61ff 直接跳到 0x7000）**，且 §7 SGMII / §8 SYS / §9 TOP 的逐寄存器表在 0x6200–0x6fff **零定义**（§1、§2）。 |
| **MT7531 家族是否有东西在 0x6200–0x6fff** | 手册、MTK 原版 `mt753x_regs.h`、上游 `mt7530.h/.c`、U-Boot `mt7530.c`、PONWRT EN7581 树：**全部零定义**（§2）。 |
| **官方 `net` 是否访问 0x6200–0x6fff** | **零字面量访问**（0x89F8/0x89F9 全部 480 个调用点的第二实参；§3.1；二进制级复扫亦为零）。**计算族有两条需注意**：(a) `0x6800 + n*0x10`（n=0..0x1d，即 0x6800–0x6fd0，写 0x89F9 + 读 0x89F8）——**落在洞内**，属 secmap（ASecMap/`switch-macs`）load/purge 路径；(b) `FUN_00090ad0` 的 rate-limit 安装循环 `(x+0x140)*8` / `x*8+0xa04`，`x = param_1[6]` **无显式上界**，x 进入 0xB00–0xCBF 时也会落洞。两条路径**在 variant 39 上是否可达均未证明**（§3.2、§6-R2/R3）。`0x6f400` 的 TPID 族经核为 `0xD2C0+`，**在孔径外**，不构成风险。 |
| **我方后端是否访问 0x6200–0x6fff** | 源码常量：仅注释里的代码地址 `0x6e78/0x6f94`；**无任何寄存器常量**。计算访问全部落在 `0x0000–0x30ff` / `0x4000–0x4077` / `0x7000–0x7c14`（§4）。 |
| **EN7581 孔径证据** | PONWRT `an7581.dtsi` 与 `an7583.dtsi` 的 switch 节点均为 `reg = <0 0x1fb58000 0 0x8000>`（32 KiB），与 DTS `0x8000`、`EN7581_GSW_REG_MAX=0x7ffc` 一致；**孔径大小 ≠ 全解码**，0x781c 读回 `0xdeadbeef` 已证部分地址无效（§5）。 |
| **建议守卫范围** | **`0x6200–0x6fff`（读+写均拒绝）**，与既有 `0x6000–0x61ff` 合并成单条规则 `0x6000–0x6fff`；**`0x7000` 及以上绝不并入**（SYS/TOP/GPIO 有定义且我方在用，§6-S3）。 |
| **与 R-01（对齐官方）的关系** | 官方零字面量访问 → 扩守卫对官方路径**无可观察行为差异**；且洞内两个计算族若在 variant 39 可达，守卫恰好把「未定义窗口访问」变成 `-EINVAL`（与官方在**有该硅片的芯片**上读到合法寄存器不同，但本板无该硅片，两者都无法给出正确结果）。见 §6-S2 / §7。 |
---

## 1. 手册内存映射分析（MT7531 Reference Manual for Development Board，830 页）

### 1.1 §1.1 Top memory map（p.6）的块级表

`pdftotext -f 6 -l 6 -layout` 原始输出中表格按地址顺序可无歧义还原（行序被 PDF 文本层打乱，
但地址/大小/块名一一对应）：

| Start | End | Size | 块 |
|---|---|---|---|
| 0x0000 | 0x0fff | 4096 | ARL registers |
| 0x1000 | 0x10ff | 256 | Scheduler registers |
| 0x1100 | 0x1fff | 3840 | BMU registers |
| 0x2000 | 0x20ff | 256 | Per-port ARL registers |
| 0x3000 | 0x30ff | 256 | MAC registers |
| 0x4000 | 0x47ff | 2048 | MIB registers |
| 0x5000 | 0x51ff | 512 | Port 5 SGMII registers |
| **0x6000** | **0x61ff** | **512** | **Port 6 SGMII registers** |
| **0x7000** | **0x77ff** | **2048** | **Switch system control registers** |
| 0x7800 | 0x79ff | 512 | Top registers |
| 0x7c00 | 0x7eff | 768 | I/O registers |

**关键事实：表中 0x61ff 之后直接是 0x7000。0x6200–0x6fff（6 KiB）在 §1.1 中没有任何条目。**
不是「标为 reserved 的洞」，而是**根本没列**——按芯片手册惯例，未列出的地址空间即未实现/未保证。

### 1.2 逐块交叉核对（块级章节是否越界定义到 0x6200–0x6fff）

| 章节 | 页 | 模块名 / 基址 | 该章出现的地址范围 | 是否有 0x6200–0x6fff |
|---|---|---|---|---|
| §7 SGMII | 713–730 | `sgmii_reg_0` **Base +0x00005000**；`sgmii_reg_phya_0` **Base +0x00005100** | 表格仅列 `00005000–000050F0`（含 `000050C4/50C8/50CC/50D0/50E8/50EC/50F0`）与 `00005128` | **无** |
| §8 SYS | 732–755 | `SYS` **Base +0x7000** | `00007000/7008/700C/7014/7018/701C/7020/7024/7028/7120/7124/7128`（另 733 页文本层出现 `00007800/7804/7818`，属 TOP 章内容） | **无** |
| §9 TOP | 756–759 | `TOP` **Base +0x7800** | `00007800/7804/7818/781C` | **无**（不在范围内） |
| §10 GPIO / I/O | 760–804 | `IO_CFG_IOLT1/IOLT2/IOLB` 等 | `00007C00–00007E20` 段 | **无** |
| §2–§6 ARL/SCH/BMU/MAC/MIB | 22–711 | 基址 0x0000/0x1000/0x1100/0x3000/0x4000 | 最高到 0x4FEC 左右 | **无** |

**重要旁证（SGMII 章节形态）**：§7.4 只定义了**一个** SGMII 实例（`sgmii_reg_0`，0x5000 起，
PCS + SGMII 模式/中断/Pattern Gen/I2C 等），外加 `sgmii_reg_phya_0`（0x5100 起）。
**手册没有为 0x6000 再给一张「Port 6 SGMII」寄存器表**（§7 的图 7.4 表名仍是 `sgmii_reg_0`）。
§1.1 里的「Port 6 SGMII registers」只是顶层地址划分的命名，第 7 章并未展开其逐寄存器定义。
这意味着：**0x6000–0x61ff 在手册里也只有块名、没有逐寄存器表**（与 wp12ak §5.3 的记载一致），
而 **0x6200–0x6fff 连块名都没有**。

### 1.3 全册地址字面量普查（确认 0x62xx–0x6fxx 零命中）

方法：`pdftotext -layout` 整册（830 页）后，对全部 4 位十六进制 token 做数值过滤
（`awk strtonum`，范围 `0x6000 ≤ v < 0x8000`），再逐一回看上下文。

- **8 位形态 `00006xxx` 全册仅 1 个命中：`00006512`**，位于 ARL `PTGC2`（Port Trunking Group Control 2）
  的**默认值列**（p.62，ARL 表 `00000110 PTGC2 … 00006512`），**不是地址**。
- 4 位形态 `0x6000` / `0x61ff` 各 1 次（§1.1 表格本身）；`0x77ff` / `0x79ff` / `0x7c00` / `0x7eff` / `0x7fff`
  为块边界或 EEPROM 逃逸地址（§8.3.1「To escape from the auto-loading operation, an address greater than
  **0x7fff** is adopted」，p.731）。
- 其余「疑似」token 全部为**误命中**，逐条已核：
  - `6130`/`6330` = `PORT n MAC Control Register` 行的**页眉右栏排版噪声**（同一行还有 `00056330`，
    实为 `00003000 PMCR_P0` 等被 PDF 拼接）；
  - `632D` = `MMDPR_11_Q1P632Drop Precedence control 10 of Q3 Port 6`（字段名被截断）；
  - `6700` = `P1_STAG670000212C`（名称与地址粘连）；
  - `6DB0` = `7FF86DB0`（默认值 `0x6DB6DB6D` 的片段）；
  - `6543` = 位号序列 `9876543`。
- **结论：全册对 0x62xx–0x6fxx 零定义、零提及。**

### 1.4 本章结论

- 0x6000–0x61ff：手册**有块名**（Port 6 SGMII registers，512 B），**无逐寄存器表**。
- **0x6200–0x6fff：手册既无块名也无任何寄存器定义——是显式的「未列地址空间」**。
- 0x7000–0x77ff：SYS 块，第 8 章逐寄存器定义，**必须保持可访问**。
---

## 2. MT7531 家族访问普查（手册 / MTK 原版 / 上游驱动）

### 2.1 `mt753x_regs.h`（MTK 原版，`E:\project\ipq_router\tmp\mt753x_src\mt753x_regs.h`，294 行）

该头文件全部寄存器宏覆盖：ARL `0x90/0x94/0x98`、Per-port ARL `0x2000+0x100*p+0x00..0x2c`、
MAC `0x3000+0x100*p+0x00..0x14` 与 `GMACCR=0x30e0`、MIB `0x4000+0x100*p+0x00..0xb8`、
SYS `0x7000/0x7008/0x700c/0x701c`、TOP `0x7800/0x7804`。

- **0x6000–0x7fff 内命中：仅 `HWSTRAP=0x7800`、`MHWSTRAP=0x7804`。**
- **0x6200–0x6fff：零宏定义。**

### 2.2 上游 Linux `drivers/net/dsa/mt7530.h`（`linux-6.18.60-realdev`）

grep `0x6[0-9a-f]{3}` 与 `0x7[0-9a-f]{3}` 的结果（节选）：`MT7530_SYS_CTRL 0x7000`、
`SYS_INT_EN 0x7008`、`SYS_INT_STS 0x700c`、`MT7531_PHY_IAC 0x701C`、`MT7531_CLKGEN_CTRL 0x7500`、
`MT753X_TRAP 0x7800`、`MTRAP 0x7804`、`TOP_SIG_CTRL 0x7808`、`TOP_SIG_SR 0x780c`、`IO_DRV_CR 0x7810`、
`MT7531_CHIP_REV 0x781C`、`PLLGP_EN 0x7820`、`P6ECR 0x7830`、`PLLGP_CR0 0x78a8`、`ANA_PLLGP_CR2/5 0x78b0/0x78bc`、
TRGMII `0x7a00–0x7a78`、`P5RGMIIRXCR/TXCR 0x7b00/0x7b04`、GPIO_MODE `0x7c0c/0x7c10`、`AN7583_GEPHY_CONN_CFG 0x7c14`、
LED `0x7d00–0x7d18`、`MT7530_CREV 0x7ffc`。

- **0x6200–0x6fff：零定义。** `0x6000` 段只有 `MT7530_P6ECR = 0x7830`（这是 TOP 区的 P6 控制，**不是** 0x60xx）。
- 注意：上游**没有** `MT7530_BPC=0x6020` 这类宏；`BPC` 在 6.18 是 `MT753X_BPC = 0x24`（ARL 页内）。

### 2.3 U-Boot / PONWRT EN7581 树 `mt7530.h`

三份（`uboot-an758x`、`u-boot-v2026.10`、`u-boot-2026.07`）与 `ros-kernel/linux-6.18.60-realdev` 的
`mt7530.h` 均 **grep `0x6[0-9a-f]{3}` 零命中**。

### 2.4 官方内核模块（RouterOS 5.6.3）

- **`switch.ko`**（`pseudocode/lib__modules__5.6.3__drivers__net__switch`，247 个函数）：
  4–5 位十六进制常量中落在 `0x6000–0x7fff` 的只有 `0x7fa0` / `0x7fff`，均为**算术掩码**（`& 0x7fff` 的
  二次幂取模），不是寄存器偏移。**0x6200–0x6fff 零命中。**
- **`mtk_eth.ko`**（371 个函数）：出现 `0x6004`、`0x6032`、`0x610c`、`0x6204`、`0x6800`、`0x6808`、
  `0x6908/690c/6918/6948`、`0x6a00–0x6ac0`、`0x7700/7704` 等。**逐条回看后确认：这些不是 GSW 窗口偏移**：
  - `0x6004` 出现在 `mtk_sgmii_setup_phya_gen2()`（`mtk_eth` 函数 0x10f960 / 0x10f2d8）里，
    形式是 `regmap_update_bits_base(*(param_1+0x10), 0x6004, …)` —— 走的是 **Ethernet 侧 SGMII/PHY 的
    regmap**（同一函数还在写 `0x9024/0x2020/0x2030/0x50e0/0x506c/0x5070/0x50e8/0x50ec/0x3040/0x30b0 …`，
    是典型的 SGMII/PHY 初始化序列），**与 GSW AXI 窗口（0x1fb58000）是两个不同的地址空间**；
    数值上 0x6004 与 GSW 的 Port 6 块偏移重合纯属编号巧合。
  - `0x6204` / `0x610c` 由 `mtk_r32(param_1, …)` 访问，`param_1` 是 **NIC 的 MAC 上下文**（同函数内还访问
    `0x610c + n*2` / `n*0x10` 的 per-queue 寄存器），不是 GSW switch 句柄。
  - `0x6800 / 0x6808 / 0x6908…` 同样在 ETH/MAC 寄存器族（`0x10a820` 的 `iVar7 = 0x6808` 等）。
  - **本板启动不加载 `mtk_eth.ko`**（`ros.insmod=...packet_hook.ko,phy_helper.ko,switch.ko,
    air_en8811h.ko,en7581_fp.ko,...`，见 `board18_wp12z2`/`board19_wp12merge` 日志），
    因此即使其中有 GSW 偏移也到不了本板。
- **wp12z §3.1-2 的全模块扫描**（历史证据）：官方全部 `.ko` 中 0x6020–0x602c 仅 `prestera_dx_mac.ko`
  （Marvell，无关芯片）出现 `0x6024`；官方 `mtk_eth.ko` 的 `mtk_switch_r32/w32` 是「偏移 +0x10000 后裸 MMIO」，
  即官方即使走 switch 窗口也**只碰 +0x10000 页**，而不是 GSW 的 0x6xxx 页。

### 2.5 本章结论

**MT7531 家族的任何源码/手册/官方二进制中，0x6200–0x6fff 均无定义、无访问。**
唯一的「0x6xxx」家族访问来自官方 `net` 的计算表达式（§3.2），且属 secmap 路径。
---

## 3. 官方 `net` 的访问普查（0x6200–0x6fff 专项）

### 3.1 方法与结果（可复现）

**语料**：`$P=/home/free/xg-040g-md/fwdfast_rea/work/pseudocode_user/nova__bin__net/functions`
（7,669 个 Ghidra 函数文件；`net` sha256 `fc7ab1e5a2ac23ad363a9239bd15ca71440932f12adda264653d894be9029c95`）。

**解析器**：`/tmp/r5/census.py`（本次自写，独立于 wp12ak 的 `/tmp/census3.py`）：
1. 正则定位 `FUN_000603d4(` / `FUN_00060384(` / `FUN_00060418(` / `FUN_0006047c(`；
2. 从 `(` 起做**括号配平**切分实参（屏蔽行内无字符串的简单情形；Ghidra 输出无字符串字面量干扰）；
3. **只取第二实参**作为寄存器（第一实参是 switch 句柄）；
4. 第二实参为纯字面量 → 收集；为表达式 → 单列并人工归类（§3.2）；
5. **额外校验**：单独收集 `FUN_000603d4` 的**第三实参（写入值）**全部字面量，共 19 个
   （`0x249 0x34 0x3c 0x40000 0x800 0x80000000 0x80000002 0x80000003 0x8001 0x8004 0x8005
   0x88000000 0x980000ff 0x98000fff 0x98003fff 0x9fff8000 0xa0080000 0xc 0xf`），
   **无一个落在 0x6000–0x7fff**——这复现了 wp12ak 指出的 wp12af 口径错误（把值当寄存器）并证明本次普查未重犯。

**规模**：480 个调用点；第二实参去重后 **写 173 项 / 读 112 项 / 批量写 5 项 / 批量读 5 项**
（含表达式形态；与 wp12ak 的「87 写 / 63 读 / 116 计算写 / 56 计算读」同量级，差异来自本次把
同一表达式的不同书写形式合并计数）。

**字面量寄存器全集（写 + 读合并，仅列 ≥0x3000 的部分）**：

```
0x3000 0x3004 0x3010 0x3020 0x3024 0x3030 0x3034 0x3040 0x3044 0x3048
0x3060 0x3064 0x3080 0x3088 0x308c 0x3090 0x3094 0x3098 0x309c
0x4030 0x4034 0x4038 0x403c 0x4050 0x4054 0x4058 0x4060 0x4064 0x4068 0x406c 0x4070 0x4074
0x6004 0x6020 0x6024 0x6028 0x602c
0x6040 0x6044 0x6048 0x604c 0x6050 0x6060 0x6064 0x6068
0x6100 0x6104 0x6110 0x6140 0x6150 0x6154 0x6158 0x615c
0x1300(读) 0x13c2(写) 0x17000070 0x1c000404 0x1c000408 0x1c00040c
```

- **0x6200–0x6fff 的字面量寄存器：0 个。最高字面量是 0x615c。**
- 0x17000070/0x1c0004xx 远超 0x7ffc（`gsw_valid_off()` 自然拒绝）。

**二进制级独立复核**（`/tmp/r5/binscan2.py`，按 ELF 节表把 `.text` 的 VA/文件偏移正确换算后，
在 0x1db80–0x185430 的 ARM 指令流上扫 `movw`（`0x03000000` 掩码）与对齐 32 位字面量池）：

- 0x6200–0x6fff 的命中**共 5 条，全部是 `movw` 立即数**，逐条回看反汇编**无一是 GSW 寄存器偏移**：
  - `0x3da6c: movw r3,#0x6367` → 紧随 `cmp r0,r3`，其中 `r0 = FUN_00060384(sw, 0x1300)`
    ——这是 **ATU hash/seed 校验的比较常量**（wp12ak 案 C 已记录 `0x1300` 读回与 `0x6367` 比较），
    **不是写入的寄存器地址**；
  - `0x42f28 / 0x4330c / 0x54a68: movw r1,#0x6fea` → 紧随 `ioctl@plt`（r0 = fd）
    ——这是 **ioctl 命令字 0x6fea**（非 0x89F8/0x89F9 寄存器通道），不是 GSW 偏移；
  - `0xee418: movw r3,#0x68aa` → 一个纯谓词函数里与 `0x25c0000` 一起做参数比较的**常量**，
    不产生任何 MMIO。
- `.text` 内**没有任何 32 位字面量池字**落在 0x6200–0x6fff（扫描为零）。
- **结论：二进制级同样确认 `net` 对 0x6200–0x6fff 零寄存器访问。**

（方法学备注：首次用文件偏移扫描得到的 13 条「命中」全部位于 `.text` 之前的 ELF 动态段/ASCII，
属偏移未换算的假象；本节结论以按节表换算后的复扫为准，两次脚本均在 `/tmp/r5/`。）

### 3.2 计算访问族（表达式第二实参）逐条归类

| # | 表达式（Ghidra 原文） | 落点范围 | 是否入洞 | 所在函数 / 语义 |
|---|---|---|---|---|
| 1 | `uVar14 * 0x10 + 0x6800`，`uVar14 = 0..0x1d`（`do { … } while (uVar14 != 0x1e)`） | **0x6800–0x6fd0** | **是（写 + 读）** | `FUN_00083d1c`（写 `param_1[0x40] | 0x20`）/ `FUN_000840d0`（写 0）——**secmap（ASecMap）对象 load/purge** |
| 2 | `iVar13 * 4`，`iVar13 = iVar5 + (port + 0x696) * 8`，`iVar5 = 0..7`，port 0..6 | **0xD2C0–0xD39C** | 否（>0x7ffc） | `FUN_0006f400`（TPID 写回，`FUN_00060384/0x603d4`） |
| 3 | `iVar7 * 4 + 0xd100` | ≥ **0xD100** | 否（>0x7ffc） | `FUN_00063e60`（secmap 表的读回） |
| 4 | `(param_1[6] + 0x140) * 8` 与 `param_1[6] * 8 + 0xa04` | x=0 → 0xA00/0xA04；x=0xB00..0xCBF 时入洞 | **条件性**（见 §6-R3） | `FUN_00090ad0`（rate-limit 安装循环；`param_1[6]` 为递增下标，**无显式上界**） |
| 5 | `(param_2 + 0x810) * 0x10` | ≥ **0x8100** | 否（>0x7ffc） | `FUN_0007d734`（队列整形） |
| 6 | `(*(p+0x24) + 0x210/0x420/0x460/0x700/0x840/0x880) * 0x10` | 0x2100–0x8A00 | 部分 >0x7ffc 被拒；0x2100–0x7FF0 段在 ARL/BMU/MIB 页 | 否（≤0x61ff） |
| 7 | `(*(p+0x1c) + 0x14020/0x3400/0x3440/0x3480/0x3490/0x34a0) * 0x10` / `*4` | 0x1C0000+ / 0xD000+ | 否 | 高端常量 |
| 8 | `(p + 0x2a000/0xc80/0x11000/0x9000/0x14000/0x14200) * 0x10 或 *4` | 0x2A0000+/0x3200+/… | 否 | 高端 |
| 9 | `uVar1 \| 0x58000/0x58400/0x58804/0x58c0c` 等 | 0x58000–0x58C1C | 否（>0x7ffc） | FDB 批量 |
| 10 | `0x17000074` / `0x1a0b0000` / `0x40000` / `0x74` / `0x300000`（批量助手） | 远超孔径 | 否 | `FUN_00060418/0x6047c` 调用点 |

**唯一真正入洞的计算族是 #1（0x6800–0x6fd0）与条件性的 #4。**

### 3.3 计算族 #1 的芯片族归属（关键裁定材料）

`FUN_00083d1c`（函数体 0x83d1c–0x8406b）与 `FUN_000840d0`（0x840d0–0x8426f）的调用链：

```
FUN_00063e60（"handle switch change"/定时器分发，0x63e60）
   └─ 遍历 pSVar17 + 0x1498 的树，对每个节点：
        uVar6 = FUN_00062aa4(DAT_001d369c+0x6b8, node+0x34)   // 取 secmap 对象，非 0 才继续
        FUN_00084088(pSVar17+0x13a8, node, uVar6)
             └─ FUN_00083d1c(node)        // load：写 0x6800+n*0x10
                 FUN_0005061c(...)
```

- `FUN_00083d1c` 写 `0x6800 + n*0x10`（n=0..0x1d），且紧随其后写 `0x2e000*0x10`（= 0x1C0000，
  超孔径）与 `0x2b000*0x10`（= 0x1AE000，超孔径）——**同一函数里的三个基址只有 0x6800 段在孔径内**。
- 该路径的入口是 `switch-macs` / `switch acl rule` 之类的 **secmap** 存储对象同步，
  与 Boot #31 中成功的 `host print`（0x600–0x60c ATU 分支）**不是同一条路径**。
- **芯片族门控未在本次只读波内闭合**：`FUN_00062aa4` 只判断对象的 `+0x68` 标志，
  真正的 Ops 类选择在 `FUN_000927ec`（`SwitchFactory`），**variant 39 → `FUN_00067f7c(0x27)=true`
  → `MediatekSwitchOps`**（0x927ec 反编译与 0x67f7c 布尔函数均已核对）。
  但该路径的**运行期可达性在只读波内无法闭合**：
  - `FUN_00084088` 在 `.rodata` 有**两处** vtable 槽（0x1acee8 / 0x1ad808，对应两个运行期构造的
    secmap 对象族），但这两个 vtable 的基址在整份二进制里**没有任何指针字面量引用**
    （`/tmp/r5/vt6.py`/`ref.py` 全文件扫描为零），说明对象由构造函数在堆上**动态拼装**，
    静态无法判定其类型门控；
  - `FUN_00083d1c` / `FUN_000840d0` 的直接 BL 调用者只有 `0x840bc`/`0x88328`（同在 `0x83xxx` 族）、
    `0x8d170`/`0x8d15c`（`FUN_0008d0cc` 的 secmap 命令路径）与 `0x88240`；其中 `0x88240`/`0x88328`/
    `0x8d170`/`0x8d15c` 本身**在整份二进制里没有指针或 BL 引用**（`/tmp/r5/bl2.py` + 字面量扫描为零），
    属「运行期由回调/虚表拉起的内部辅助」；
  - 因此**唯一的判定手段是板上控制台观察**：若官方 `net` 执行该路径，`FUN_00083d1c` 会打印
    `alloc num:`、`FUN_000840d0` 会打印 `purge`；不出现即不可达（§6-R2）。

### 3.4 其它 RouterOS 二进制

| 二进制 | `0x89F9` 写 | `0x89F8` 读 | 结论 |
|---|---|---|---|
| `net` | 有（3 个文件） | 有（2 个文件） | 唯一寄存器访问者 |
| `bridge2` | **0** | **0** | 只用 `0x89FA`（stat group 查询） |
| `dot1x` | **0** | **0** | 只用 `0x8946`（私有 ioctl）与 `0x89FA` |
| `detnet` / `mesh` / `ppp` / `discover` | **0** | **0** | 不访问 |

（`grep -rl "0x89f9"/"0x89f8"` 逐目录计数；`bridge2`/`dot1x` 的 `ifreqDataIoctl` 调用点命令字为
`0x89FA`/`0x8946`，非寄存器通道。）

### 3.5 本章结论

- **官方 `net` 对 0x6200–0x6fff 零字面量访问**——这一结论有伪代码层与二进制层双重证据。
- **但 0x6800–0x6fd0 存在一条 secmap load/purge 计算路径**（写 + 读），若在 variant 39 上被调用，
  会直接撞进本次实测的危险区；该路径是否可达**尚未证明**（§6-R2 给出板上最低风险判别法）。
---

## 4. 我方后端访问普查（`$M` 合并树 + `$B` 基线 + `$P` P4 工作副本）

### 4.1 源码常量（全部 .c/.h，数值过滤 0x6200 ≤ v < 0x7000）

| 文件:行 | 值 | 性质 |
|---|---|---|
| `en7581_gsw.c:1780` | `0x6e78`、`0x6f94` | **注释中的 vendor `switch.ko` 反汇编代码地址**（"Wire contract (vendor switch.ko switch_ioctl, disassembly 0x6e78-0x6f94)"），非寄存器 |
| `switch/switch_core.c:31,923` | `0x69c0` | **注释中的 vendor 函数地址**（`switch_cleanup` at vendor 0x69c0），非寄存器 |

- **代码层面（非注释）对 0x6200–0x6fff 的常量：0 个。**
- `EN7581_GSW_REG_MAX = 0x7ffc`（`en7581_gsw.h:34`），DTS `reg = <0 0x1fb58000 0 0x8000>`。
- 同一份源码在 `$B`/`$M`/`$P`/`switch_work_c6` 四个树中逐字一致（`diff -rq` 仅 `.o/.ko/.cmd` 不同）。

### 4.2 我方寄存器基址全集（计算宏展开）

`en7581_gsw_regs.h` + `en7581_gsw.c` 使用的基址族：

| 族 | 地址范围 | 与洞的关系 |
|---|---|---|
| ARL/ATU/VLAN | 0x0000–0x0098 | 否 |
| SCH | 0x1000–0x16FF（`EN7581_GSW_SCHED_START/END`，`en7581_gsw.c:2605` 显式守卫） | 否 |
| Per-port ARL | 0x2000–0x262C（`PORT_CTRL_REG`/`PCR`/`PVC`/`PPBV`/`STAG`；p≤6、r≤0x2C） | 否 |
| MAC | 0x3000–0x30FF（`PMCR/PMSR/PINT/DBG_CNT/GMACCR`） | 否 |
| MIB | 0x4000–0x4FEC（`STATS_*`、`MIB_CCR 0x4fe0`） | 否 |
| Port 6 SGMII | **0x6000–0x61FF**（`EN7581_GSW_MUSIC_WIN_START/END`） | **已守卫** |
| SYS | 0x7000/0x7008/0x700C/0x701C（`MT7530_SYS_CTRL`/`SYS_INT_EN`/`SYS_INT_STS`/`PHY_IAC`） | 在洞上界之外，**在用** |
| TOP | 0x7800/0x7804/0x7808/0x780C/0x7810/0x781C/0x7820/0x7830/0x78A8/0x78B0/0x78BC | 在用（含 `CREV 0x7ffc`） |
| GPIO/IO | 0x7C0C/0x7C10/0x7C14、0x7D00–0x7D18 | 在用（`CPORT_SPTAG_CFG`） |

**没有任何我方寄存器落在 0x6200–0x6fff；也没有任何「base + offset」宏会算进该段**
（`PORT_CTRL_REG(p,r) = 0x2000 + p*0x100 + r`，p≤6、r≤0x2c → 最大 0x262C；
`MT753X_PMCR_P(p)` 同型；`MT753X_ERLCR_P(port)` 在 0x1000 段且被 `EN7581_GSW_SCHED_START/END` 二次守卫）。

### 4.3 守卫路径（`gsw_valid_off()`，`$M/en7581_gsw.c:192–210`）

```c
static inline bool gsw_valid_off(struct en7581_fp *fp, u32 off)
{
        resource_size_t size;

        if (block_music_win &&
            off >= EN7581_GSW_MUSIC_WIN_START &&   /* 0x6000 */
            off <= EN7581_GSW_MUSIC_WIN_END) {     /* 0x61ff */
                pr_info_ratelimited(... "Port 6 SGMII block reg 0x%x rejected ...");
                return false;
        }
        if (!fp)
                return false;
        size = fp->sw.size ? fp->sw.size : 0x8000;
        return (off <= EN7581_GSW_REG_MAX) && !(off & 3) && (off + 4 <= size);
}
```

- **0x6200 通过全部条件**（`0x6200 ≤ 0x7ffc`、4 字节对齐、`0x6204 ≤ 0x8000`）→ 原样 `readl` → 挂。
- `gsw_probe_access()` 对 Port 6 段有**第二道**硬拒绝（`$M/en7581_gsw.c:2928` 附近），
  但它判定的仍是 `0x6000–0x61ff`；0x6200 同样绕过。
- `probe_radius` 警告列表（`gsw_probe_window()`，`$M/en7581_gsw.c:170–180`）只有
  `0x3000–0x30ff`、`0x4030–0x4070`、`0x6040–0x6068`、`0x6100–0x615c`、`0x2020–0x2030`、`0x6004`
  ——**0x6200–0x6fff 既不在拒绝域也不在警告域**。
- P4 工作副本 `$P` 追加了 `block_aclq_win`（0x3080–0x309f，读+写拒绝）与 `block_qos_win`
  （0x4030–0x403f / 0x4050–0x405f / 0x406c–0x406f / 0x4070–0x4077，只拒绝写），
  **仍未覆盖 0x6200–0x6fff**；`block_music_win` 在 `$P` 中已改为 `0444`（运行期不可清）。

### 4.4 本章结论

**我方后端对 0x6200–0x6fff 零访问、零守卫、零警告。** 该段目前对 0x89F8/0x89F9 与
debugfs 探针**完全放行**——这正是 Boot #35 探针能一读即挂的原因。
---

## 5. EN7581 侧证据（DTS / airoha_eth / PONWRT）

### 5.1 DTS：孔径大小

| 来源 | 节点 | `reg` |
|---|---|---|
| `$R/kernel/dts/en7581-xg-040g-md-fp.dts:1620` | `switch@1fb58000` | `<0 0x1fb58000 0 0x8000>`（32 KiB） |
| PONWRT `target/linux/airoha/dts/an7581.dtsi:1018` | `switch@1fb58000`，`compatible="airoha,en7581-switch"` | `<0 0x1fb58000 0 0x8000>` |
| PONWRT `an7583.dtsi:810` | `switch@1fb58000`，`compatible="airoha,an7583-switch"` | `<0 0x1fb58000 0 0x8000>` |

- 三处一致：**GSW 窗口 32 KiB，基址 0x1fb58000，`EN7581_GSW_REG_MAX=0x7ffc` 与 DTS 一致**。
- **DTS 只声明孔径大小，不声明哪些偏移被硅片解码**。`reg` 长度是「地址空间预留」，
  不是「全部有效」——0x781C 读回 `0xdeadbeef`（Boot #31 dmesg：
  `CREV[0x7ffc]=0x75300000 (name 0x7530) CREV[0x781c]=0xdeadbeef (name 0xdead) -> MT7530`）
  就是「孔径内存在无效地址」的直接反例。
- **PONWRT EN7581 树与 AN7583 树共用同一 switch 节点形状**（只有 compatible 与 reset 不同），
  说明 Airoha 侧把 GSW 当作「MT7531 兼容块 + 芯片私有差异」处理；**没有任何 DTS/驱动证据表明
  0x6200–0x6fff 在 EN7581 上被解码**。

### 5.2 `airoha_eth.c` / `airoha_regs.h`

- `grep -nE "0x6[0-9a-f]{3}|GSW"` 在 `drivers/net/ethernet/airoha/airoha_regs.h` 与
  `airoha_eth.c`（PONWRT 6.18.60 EN7581 树）**零命中**。airoha_eth 只负责 ETH/QDMA/PCS，
  GSW 交给 DSA `mt7530.c`。
- `mt7530.c`（同树）使用 `mt7530.h` 的宏，**0x6200–0x6fff 零定义**（§2.3）。

### 5.3 芯片身份（影响「洞」的解读）

- Boot #31/#34/#35 dmesg：`CREV[0x7ffc]=0x75300000` → name field = **0x7530（MT7530 家族）**；
  `CREV[0x781c]=0xdeadbeef` → **MT7531 的 CREV 寄存器在本片上无效**。
- 我方模块据此走 **MT7530 静态初始化**（`GSW MT7530 static setup applied`），
  `switch_type id 51 / variant 39`（Boot #34/#35：`switch0 id=51 variant=39 ports=3 CPU port GSW6`）。
- **含义**：本板 GSW 不是一颗完整 MT7531；MT7531 手册的块级映射只能当「家族参考」，
  **不能据此假定 MT7531 的 0x6000–0x61ff 在 EN7581 上有效**（H1 已证 0x6020 无效）。
  同理，**0x6200–0x6fff 在 MT7531 上「未列」这一事实，在 EN7581 上只会更差，不会更好**。

### 5.4 本章结论

**EN7581 的 GSW 孔径是 32 KiB 的地址预留，不是 32 KiB 的有效寄存器空间。**
现有全部 EN7581 专属材料（DTS、airoha_eth、PONWRT 驱动）都**没有**给 0x6200–0x6fff 任何定义，
也没有给出「孔径内哪些偏移无效」的位图——**唯一可靠的无效性证据只能来自板上探针（Boot #35/#36 已给
0x6200 一个点）**。
---

## 6. 守卫扩段裁定与残余未知

### 6.1 为什么建议 `0x6200–0x6fff`（而不是只扩到 0x6204 或 0x7000）

**(a) 为什么不在 0x6204 停**
Boot #35 只证明了 0x6200 一个点。0x6204 之后是否有解码，**零证据**。若只守 0x6200，
下一次有人读 0x6204（或任何 0x6200+k*4）就会以完全相同的方式挂板。守卫的价值在于
「一次覆盖整段未列地址」，不是逐点打补丁。

**(b) 为什么不在 0x7000 停（即为什么不把 0x7000 也包进来）**
0x7000 起是 SYS 块，第 8 章逐寄存器定义（p.732–755），**我方正在使用**
（`MT7530_SYS_CTRL 0x7000`、`SYS_INT_EN 0x7008`、`SYS_INT_STS 0x700c`、`PHY_IAC 0x701c`；
`en7581_gsw_regs.h:100/105/106/10/608/668`）。把 0x7000 并入守卫会**直接破坏 MDIO/PHY 访问与中断**。
**0x6fff 是手册块表给出的自然边界**（0x61ff 与 0x7000 之间就是未列区），也是「不碰 SYS」的最紧上界。

**(c) 为什么连读也拒绝（与 `block_music_win` 同策略）**
0x6200 的挂死是**读**触发的（Boot #35：`probe read`）。读拒绝是必须的；写拒绝是附带的
（同一窗口、同一未解码风险，且没有合法写入方需要它——见 (d)）。

**(d) 是否有任何合法访问方需要 0x6200–0x6fff**
- 手册：无定义（§1）。
- MTK/上游/U-Boot/EN7581 驱动：无定义（§2、§5）。
- 官方 `net`：零字面量（§3.1、§3.5）。
- 我方后端：零访问（§4）。
- 唯一「可能需要」的是 §3.2-#1 的 secmap 计算族（0x6800–0x6fd0）与 §3.2-#4 的条件性
  计算族——两者都**没有已知的合法语义**（IoT 侧无该硅片），守卫只会把它们变成 `-EINVAL`，
  不会破坏任何**已证明可用**的功能。
→ **结论：扩到 `0x6200–0x6fff` 没有合法访问方被误伤。**

### 6.2 推荐实现（供后续实现波参考，本波不改代码）

最小改动：把 `EN7581_GSW_MUSIC_WIN_END` 从 `0x61ff` 改为 `0x6fff`（保留 START=0x6000），
并同步 `gsw_probe_access()` 的第二道硬拒绝与 `probe_radius` 警告列表（新增
`"unlisted 0x6200-0x6fff"` 一类窗口名）。**不要**新建第二个参数——现有 `block_music_win`
的语义已从「Port 6 SGMII 块」扩展为「Port 6 SGMII + 其后未列区」，参数名可保留（模块 ABI 兼容），
注释需更新。若实现波希望保留 `block_music_win` 只守 0x6000–0x61ff 的旧语义，则应新增
`block_unlisted_win`（默认 on、`0444`），两者串接。**本波只给裁定，不落代码。**

### 6.3 残余未知（需要板级证据，按风险从低到高）

| ID | 未知 | 为什么必须上板 | 最安全的探针（建议顺序） | 安全 / 危险签名 |
|---|---|---|---|---|
| **R1** | 0x6200 之后的**上界**到底在哪（0x7000 之前是否全洞？） | 手册只证「未列」，硅片解码边界只能实测 | **二分探针，从高端往低端**：先 `r 0x6ffc`，再 `0x6ff8`… 每次一个 32 位读，两次探针之间必须**完整断电重启**；每轮只测一个点。**优先测 0x6ffc**（最接近已知有效的 SYS 0x7000），若 0x6ffc 安全，再向下二分（0x6bfc、0x69fc…） | **安全**：串口出现 `probe read 0x… = 0x…`（任何值，含 `0xdeadbeef`）→ 该点可解码；**危险**：`probe read` 行**不出现**（探针在 `gsw_probe_access` 内 `readl` 停摆），随后约 60 s 出现 `AN7581DRAMC`/`U-Boot` banner → 该点不可解码 |
| **R2** | §3.2-#1 的 secmap 路径（0x6800–0x6fd0）在 **variant 39** 上是否被调用 | 只能看官方 `net` 运行期是否真的走这条路径；静态不可判定（对象为运行期构造） | **纯用户态、零寄存器访问**：在板上执行 `switch acl rule print` / `switch mac print`（或对应 secmap 菜单的 `print`），**观察控制台是否出现 `alloc num:` / `purge` / `write tpid` 字样**（这三条是 `FUN_00083d1c`/`FUN_000840d0`/`FUN_0006f400` 的独有打印）。**不要**在未扩守卫的模块上执行 `switch mac add/remove`（那会真正触发 load/purge） | **安全**：无上述字样 → 该路径在 variant 39 不可达（扩守卫纯属防御）；**危险**：出现 `alloc num:`/`purge` 后紧接 `probe`/无输出 → 该路径可达且已撞洞（此时必须已先扩守卫，否则板会挂） |
| **R3** | §3.2-#4 的 rate-limit 循环（`param_1[6]` 无显式上界）是否会把 `(x+0x140)*8` 推入洞 | 需要知道 `param_1[6]` 的实际取值范围（取决于 `FUN_00091484` 的比较分支） | **静态优先**：本次已定位 `FUN_00091484` 的两个调用点（`0x91484.c:15` 与 `:71`），但 `param_1[6]` 的上界来自 `param_2+0x18`（rate 对象的计数）——**建议下一波用 REA 精读 `0x91484` 的 `param_2+0x14/0x18` 赋值链**，不必上板；若必须上板，用 `rate-limit` 菜单的 `print`（只读）观察是否出现 `install rate` 行 | **安全**：`install rate` 行中 `param_1[6]` 始终 < 0xB00；**危险**：`install rate` 行出现且寄存器地址落在 0x6200–0x6fff（当前无日志打印地址，需先加临时打印） |
| **R4** | 0x6000–0x61ff 本身是否**全部**无效（H1 只证 0x6020） | 现有守卫已整段拒绝，**无需再测**；若未来要放宽，才需要逐点探 | **不建议**在守卫外做任何 0x6000–0x61ff 的探针 | — |
| **R5** | 扩守卫后官方 `net` 是否出现**行为差异**（R-01 对齐性） | 需在板上跑完整 `switch` 菜单回归（host/vlan/acl/egress-vlan-tag/port/mirror 的 print 与 set） | **在扩守卫的模块上**跑与 Boot #34 相同的 `switch` 菜单回归（只读 print 优先，再 set） | **安全**：所有 print 有输出、set 成功、`dmesg` 无 `rejected` 行（因为官方零访问洞）；**危险**：出现 `rejected` 行 → 说明官方确实访问了洞（与 §3.1 矛盾，需重新普查） |
---

## 7. 与 R-01 / 既有文档的关系

| 既有结论 | 本波处置 |
|---|---|
| wp12ag：守卫扩到 `0x6000–0x61ff` | **确认正确**，但**不完整**：0x6200 在守卫外，Boot #35 已证其挂死 |
| wp12ak §5.3：0x6000–0x61ff 已守卫 | **确认**；本波补充：0x6200–0x6fff 是**未守卫且未验证**，且手册/源码/官方 `net` 对这一段**零定义** |
| wp12merge_boot35_hang_0x6200.md §2「守卫范围**不需要**扩大」 | **本波不同意这一条**：该结论的理由是「官方 net 零访问 + 扩大守卫会偏离官方奇偶（R-01）」。但官方零访问恰恰意味着**扩大守卫对官方路径无可观察差异**（R-01 的对齐对象是「可观察行为」，不是「守卫代码边界」）；反之，不扩大守卫时，**任何**板级探针或未来用户态工具都能一读挂板。**建议按 §6.1 扩段**，并在板上以 R5 探针复核无 `rejected` 行。 |
| wp12p4：`block_aclq_win` / `block_qos_win` 默认 on、`0444` | **确认**；本波的 `0x6200–0x6fff` 建议采用同一形态（读+写拒绝、`0444`、加载期可证伪） |
| R-10：每个判定附哈希/日志 | 本文件所有引用均带 sha256 或文件路径；证据见 §8 |

**关于 R-01 的准确表述**：R-01 要求「未知行为 → REA → 以官方二进制行为为准」。
本次 REA 的结论是：官方 `net` 对 0x6200–0x6fff **零字面量访问**，但存在两条**计算路径**
（§3.2-#1/#4）。其中 #1 的语义（secmap load/purge）在**有该硅片的芯片**上是有意义的；
在本板（无该硅片）上，官方若执行到它，结果只能是「读到垃圾/挂死」——**没有任何「官方正确行为」
可供对齐**。因此扩守卫不是「偏离官方」，而是「在官方本来就没有定义的地方选择安全侧」。
若未来 R2 证明该路径在 variant 39 上**确实被调用**，则正确做法不是撤销守卫，而是
**按官方在该路径上的意图（若有）实现等价语义**——但那需要先有该硅片的 EN7581 解码证据，
目前为零。

---

## 8. 证据清单（本波产出 / 引用）

| 证据 | 路径 | sha256 |
|---|---|---|
| Boot #35 原始串口 | `$S/board19_wp12merge/35_hang_0x6200/serial_full.log` | `ff0bbc643097c5e8d95cedb8e6ac6c394924cc182272e0e2c74c6b558ab2448e` |
| Boot #35 挂死报告 | `$S/board19_wp12merge/wp12merge_boot35_hang_0x6200.md` | `de122d3eccc76c02ccfeee9fecb60baa192f600b42cc3e0342c4c29ef45a65a1` |
| 官方 `net` 二进制 | `$N`（`$S/switch/wp12p3_qemu/work/root/ros/nova/bin/net`） | `fc7ab1e5a2ac23ad363a9239bd15ca71440932f12adda264653d894be9029c95` |
| 官方 `net` 伪代码语料 | `$R/../pseudocode_user/nova__bin__net/functions`（7,669 文件） | 目录级（见 `decompile-index.json`） |
| 我方后端（合并树） | `$M/en7581_gsw.c`、`$M/en7581_gsw.h`、`$M/en7581_gsw_regs.h` | 见 `$S/SHA256SUMS.wp12ap` |
| 我方后端（基线） | `$B/en7581_gsw.c` 等 | 与 `$M` 源码逐字一致 |
| 0x4fe0（MIB CCR）勘误 | 本次独立普查在 `net` 伪代码中**未复现** `0x4fe0`；wp12ak §5.3 将其记为 `net` 访问点，本波**不改写** wp12ak，仅标注该条属**未复核项**（不影响 0x6200–0x6fff 结论） | — |
| P4 工作副本 | `$P/en7581_gsw.c` | 见 `$S/SHA256SUMS.wp12p4` |
| 本波普查脚本 | `/tmp/r5/census.py`、`/tmp/r5/binscan.py`、`/tmp/r5/vt4.py`、`/tmp/r5/vt6.py` | 本波临时脚本（不落盘到 staging） |

---

## 9. 自检

| 项 | 结果 |
|---|---|
| 是否修改任何既有文件 | **否**（只新增本文件与 `SHA256SUMS.wp12ap`） |
| 是否上板/通电 | **否**（本轮无板级动作） |
| 是否运行构建 / git | **否** |
| 手册引用是否可复现 | 是（`pdftotext -f 6 -l 6 -layout`；全册 `-layout` 后 4 位 hex 数值过滤） |
| `net` 普查是否独立于 wp12ak | 是（本次自写 `/tmp/r5/census.py`，并额外校验第三实参值） |
| 二进制级复核 | 是（`/tmp/r5/binscan.py`，`movw/movt` + 字面量池） |
| 结论是否与 Boot #35 矛盾 | 否；本波把 Boot #35 的「不需扩守卫」改为「建议扩到 0x6200–0x6fff」，理由见 §7 |

（完）
