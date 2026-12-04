# WP12ag — Port 6 SGMII 守卫扩展 + 五补丁规范化（交付）

- 日期：2026-12-03
- 角色：M4（安全/完整性两项，硬件无关联部分先 QEMU 预验证）
- 范围：只改 `$M=en7581_fp_merge`（生产工作树）与 `$S/switch/patches/merged/`（新增）；
  冻结模块零改动（`switch.ko` sha 仍 `1803b466…8071`）；官方 RouterOS 二进制零改动；
  **未上板**（板 OFF/禁碰）；零 git；**未做 Windows 同步**（由 lead agent 统一执行）
- 约定：`$R=/home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod`、
  `$S=$R/realdevice_merge/staging/wp12`、
  `$K=/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev`

---

## 0. 结论速览

| 项 | 结果 |
|---|---|
| **ITEM 1 守卫范围** | `0x6000–0x60ff` → **`0x6000–0x61ff`**（MT7531 RM §1.1 的完整 Port 6 SGMII 512 B 块） |
| 参数名 | `block_music_win` **保持不变**（兼容 wp12z2 板级记录与模块 ABI），默认 **on**；注释/文档说明其语义已是「Port 6 SGMII block」 |
| 日志 | `en7581_fp: Port 6 SGMII block reg 0x%x rejected (absent on EN7581)`（`pr_info_ratelimited`） |
| **新生产 ko** | **sha256 `7138491c18855ca2731939b5bca763082f9505301a86b9895d7859e18fd2e380`，1,287,776 B** |
| 旧 ko（回退件） | `f1c49db560343b30a8ad4564040f23c5332d6024b898af3ce843bb1861672e89`，1,287,888 B（存 `/tmp/wp12ag/rollback/`） |
| `$K/Module.symvers` | 构建前后均 **`8d6da9db5ce4ff59b5532d0db282842a2d023a1846e6c8a7a08d148c90476b7f`**（夹具自证 + 手工复核） |
| 零导出 | 生产 ko `__ksymtab` = **0**；源码 `^EXPORT_SYMBOL` = **0** |
| **Port 5 / TOP 裁定** | **均不纳入守卫**：官方 `net` 对 `0x5000–0x51ff`、`0x7800–0x79ff` **零寄存器访问**（见 §3），且守卫会破坏本后端自身的 TOP 寄存器访问 |
| **ITEM 2 C4 补丁** | 已按方案 **(ii) 直接去掉导出** 重新生成：`^+EXPORT_SYMBOL` = **0**，且与合并树逐字节一致 |
| 补丁规范化 | 新增 `$S/switch/patches/merged/`（5 个功能补丁 + 1 个总补丁），统一 `a/<file>` 前缀、`-p1`；顺序固定为 C8→C3→C1→C2→C4 |
| 补丁验证 | 顺序应用 → 5 文件与合并树**逐字节一致**；每补丁零导出；各自基线 dry-run 通过 |
| QEMU 回归 | 核内 gate **M1=2/0 M3=12/0 M4=47/0 M5=11/0 M6=11/0**；用户态 C8 **7/7**；wp12ag 守卫 **22/22**；wp12v 交叉回归 **PASS**；Oops/BUG/panic **0** |
| 生产模式 | `en7581_fp: loaded (switch_type id 51)`，`parm block_music_win` 默认 `Y`，wp12v selftest PASS，0 Oops |

---

## 1. ITEM 1 — 守卫过窄的事实与修法

### 1.1 事实链

1. **MT7531 Reference Manual §1.1** 明确：`0x6000–0x61ff`（512 B）= "Port 6 SGMII registers"；
   Port 5 为 `0x5000–0x51ff`（同 512 B）。手册第 7 章只逐寄存器展开 Port 5，第 6 章对
   Port 6 无逐寄存器表（见 `wp12ad_register_reference_sources.md` §1.2/§1.4/§4.1）。
2. **官方 `net` 的 port doSet（net VA `0x61da4`）** 经 `FUN_00060384/000603d4`
   （0x89F8/0x89F9 单寄存器 ioctl 桥）访问 **`0x6100`/`0x6104`/`0x6110`/`0x6140`/
   `0x6150`/`0x6154`/`0x6158`/`0x615c`**。伪代码见
   `/home/free/xg-040g-md/fwdfast_rea/work/pseudocode_user/nova__bin__net/functions/0x61da4.c`
   （`uVar6 = FUN_00060384(...,0x6110)`、`0x6150/0x6154/0x6158/0x615c` 的
   read-compare-write 段、`0x6100/0x6104` 段、以及 `0x6004`/`0x2020–0x2030`/`0x4050–0x406c`）。
3. **原守卫只拒绝 `0x6000–0x60ff`**，`0x6100–0x61ff` 全部放行 → 一次
   `switch port set` 即可重现 H1 的 MMIO 停摆链（readl/writel → AXI stall →
   `spin_lock_irqsave` 内死等 → 看门狗复位）。

### 1.2 修法（字段级）

文件：`$M/en7581_gsw.c`（唯一改动文件，+ 注释措辞）

```c
#define EN7581_GSW_MUSIC_WIN_START	0x6000
#define EN7581_GSW_MUSIC_WIN_END	0x61ff      /* was 0x60ff */
```

- 判据保持在 `gsw_valid_off()` 内、**`block_music_win` 之后、`fp` 判空之前**
  （wp12z2 的顺序语义不变：QEMU 无 GSW 实例时守卫仍可观测）。
- C8 探针的「永不放宽」分支（`gsw_probe_access()`）复用同一对宏，因此
  `block_music_win=0` 时探针仍拒绝整块（§4 G2 行为级验证）。
- 参数名 `block_music_win` **不改**：模块 ABI、wp12z2 板级记录、现场 H1 证伪实验
  命令（`insmod en7581_fp.ko block_music_win=0`）全部保持有效。注释与
  `MODULE_PARM_DESC` 改为说明「Port 6 SGMII block（历史上称 Music 命令窗口）」，
  并指向本文档。
- 日志字符串由 `music-window reg 0x%x rejected` 改为
  `Port 6 SGMII block reg 0x%x rejected`（限速不变）。**已知影响**：
  `wp12merge_probe.c` 的 C8.b 日志探针已同步改为新串（见 §4）。

### 1.3 合法窗口自证（拒绝域 vs 放行域）

`gsw_valid_off()` 其余判据不变：`off <= EN7581_GSW_REG_MAX(0x7ffc)`、4 字节对齐、
`off + 4 <= fp->sw.size`（默认 0x8000）。

| 窗口 | 范围 | 本后端用途 | 守卫后 |
|---|---|---|---|
| **Port 6 SGMII（Music 别名）** | `0x6000–0x61ff` | **无**（EN7581 无此块；CREV[0x781c]=0xdeadbeef） | **拒绝** |
| ARL / ATU | `0x0000–0x0fff`（ATA1 0x74、ATA2 0x78、ATWD 0x7c、ATC 0x80、TSRA1 0x84、TSRA2 0x88、ATRD 0x8c、MFC 0x10、VTCR 0x90、VAWD1/2、AAC） | FDB/MDB/VLAN/镜像 CFC(0x04) | 放行 |
| Scheduler | `0x1000–0x16ff`（ERLCR p0 `0x1040` … p6 `0x1640`、GERLCR `0x10e0`） | C2 限速 | 放行 |
| Per-port ARL | `0x2004–0x2604`（PCR p0..p6，步长 0x100） | PCR 矩阵/VLAN/镜像位 | 放行 |
| MAC | `0x3000–0x30ff`（PMCR、GMACCR `0x30e0`、DBG_CNT `0x3018+`） | 端口使能/帧长 | 放行 |
| MIB | `0x4000–0x47ff` | C3 计数器 | 放行 |
| **Port 5 SGMII** | `0x5000–0x51ff` | **无** | 放行（见 §3 裁定） |
| SYS | `0x7000–0x77ff`（PHY_IAC `0x701c`、SYS_CTRL 等） | MDIO / 系统控制 | 放行 |
| **TOP** | `0x7800–0x79ff`（TRAP `0x7800`、TOP_SIG_SR `0x780c`、CREV `0x781c`、PLLGP_EN `0x7820`、PLLGP_CR0 `0x78a8`、ANA_PLLGP_CR2/CR5 `0x78b0/0x78bc`） | **本后端自身使用**（identify + MT7531 PLL bring-up） | 放行（见 §3 裁定） |
| I/O / GPIO | `0x7c00–0x7eff`（GPIO_MODE0/1 `0x7c0c/0x7c10`） | MT7531 GPIO mux | 放行 |
| CREV(MT7530) | `0x7ffc` | chip identify | 放行 |

行为级复核（§4 G3/G4）：`0x600/0x604/0x608/0x60c`、`0x1040`、`0x4000`、`0x2004`、
`0x701c`、`0x7ffc` 全部 `ret=0`（各恰好一条 read 日志）；`0x61fc` 拒绝、`0x6200` 放行
（块边界精确）。

---

## 2. ITEM 2 — C4 补丁的 QEMU-only 导出

### 2.1 事实

原 `$S/switch/patches/wp12c4_mdb_offload.patch` 第 341 行含
`+EXPORT_SYMBOL(en7581_gsw_qemu_set_fp);`。合并树在 wp12merge 波已删除该行（改为
「No EXPORT_SYMBOL」注释），但**补丁文件从未重生成**，导致交付补丁与实际合并树不一致，
违反零导出纪律。

### 2.2 处置（采用方案 ii：直接去掉导出）

C4 的 QEMU 脚手架 `wp12c4_harness.c` 用 `sym_addr("en7581_gsw_qemu_set_fp")`
（`register_kprobe` 解析 text 符号）取地址（`wp12c4_harness.c:503/541`），
**从不依赖 `EXPORT_SYMBOL`**；合并树的生产 ko 亦为 0 导出。因此导出本就是多余的，
直接删除是正确且最小的处置（不需要再拆 staging-only 补丁）。

重生成的 `patches/merged/wp12c4_mdb_offload.patch`：
- `^+EXPORT_SYMBOL` = **0**；
- QEMU seam 函数体保留（板级路径无调用者），紧随其后是合并树里的
  `No EXPORT_SYMBOL: … kprobe …` 注释（即合并时的既定偏离）；
- 与合并树逐字节一致（§5）。

### 2.3 前缀规范化

原五补丁两种前缀（C1/C2/C4 = `a/en7581_fp/…` + `-p2`；C3/C8 = `a/…` + `-p1`）。
新目录 `$S/switch/patches/merged/` 统一为 **`a/<file>` / `b/<file>`、`-p1`**，
`git diff --no-index` 生成（无时间戳），顺序固定：

```
C8 (wp12c8_probe_tool) → C3 (wp12c3_mib_counters) → C1 (wp12c1_port_mirror)
→ C2 (wp12c2_port_rate_limit) → C4 (wp12c4_mdb_offload)
```

原 `patches/` 五件**保持原样**（provenance 不动）。

### 2.4 重生成方法与「单补丁独立性」的如实登记

重生成不是对原补丁做 `-R`（实测在合并树上会因交叠改写失败），而是**重建状态链再求差**：

| 状态 | 内容 | 构造方式 |
|---|---|---|
| `pristine` | 共享基线 `$R/en7581_fp`（gsw.c = `fdfeac30…`） | 直接复制 |
| `s1` | + C8（含 wp12ag 范围扩展） | pristine + 原 C8 补丁，再套用 6 处范围/措辞编辑 |
| `chain/S2` | + C3 | S4 逐段剥离 C2 文本得到 S3，再剥离 C1 文本得到 S2（C3 是 S2 中唯一剩余增量） |
| `chain/S3` | + C1 | 从合并树剥离 C4 文本 → S4；S4 剥离 C1 文本 → S3 |
| `chain/S4` | + C2 | 合并树 − C4 增量 |
| `merged` | + C4 | `$M` 本体 |

每对相邻状态用 `git diff --no-index` 求差并改写为裸 `a/<file>` 前缀。

**重要限制（必须向下游说明）**：
- 五个补丁**按上表顺序**应用可逐字节复现合并树（§5，实测）。
- C8、C3 可**单独**应用于 pristine；C1/C2/C4 **不能**单独应用于 pristine，因为
  `en7581_switch_ops.c` 的文件头「Deliberate NULL slots / Filled after the design
  baseline」注释块与原型块被三个补丁**共同改写**，其最终形态依赖前序补丁。
  S-7 入库请按顺序整组应用，或直接用 `wp12merge_all.patch`（pristine → 合并树，
  单文件，`-p1` 一次到位，实测可单独应用成功）。

---

## 3. Port 5 SGMII 与 TOP 的裁定（附证据）

### 3.1 官方 `net` 对 `0x5000–0x51ff` 的访问：**零**

对 `pseudocode_user/nova__bin__net/functions/` 全量（`FUN_00060384`/`FUN_000603d4`
的实参字面量）做穷举统计：

| 检查 | 结果 |
|---|---|
| 2nd-arg 字面量全集（去重） | `0x34 0x3c 0x40 0x44 0x50 0x54 0x58 0x80 0x84 0x88 0x8c 0x400 0x404 0x408 0x40c 0x410 0x414 0x500 0x501 0x502 0x600 0x604 0x608 0x60c 0x610 0x614 0x1300 0x13c2 0x2020 0x2024 0x2028 0x202c 0x2030 0x3000 0x3004 0x3010 0x3020 0x3024 0x3030 0x3034 0x3040 0x3044 0x3048 0x3060 0x3064 0x3080 0x3088 0x308c 0x3090 0x3094 0x3098 0x309c 0x4030 0x4034 0x4038 0x403c 0x4050 0x4054 0x4058 0x4060 0x4064 0x4068 0x406c 0x4070 0x4074 0x6004 0x6020 0x6024 0x6028 0x602c 0x6040 0x6044 0x6048 0x604c 0x6050 0x6060 0x6064 0x6068 0x6100 0x6104 0x6110 0x6140 0x6150 0x6154 0x6158 0x615c` |
| 其中落在 `0x5000–0x51ff` | **0 个** |
| 其中落在 `0x7800–0x79ff` | **0 个** |
| 计算型 2nd 实参 | `(port+0x140)*8`、`port*8+0xa04`（Port5 限速，= `0xa04–0xa44`，非 SGMII）、`*4+0xd100`、`*0x10+0x110000`、`*8+0x10080004`、`<<5|0x5881c`、`0x2a000`、`0x9000`、`0xc80`、`0x2010000` 等，均不在 0x50xx/0x78xx |
| 伪代码全集中 `0x50xx/0x51xx` 字面量 | 仅 2 处，且均为**业务数值**（`0x172714.c:70/74` 的 `0x5000` 是数值比较/参数，不是寄存器偏移） |
| `0x78xx/0x79xx` 字面量 | 仅出现在 Ghidra 的**函数地址/范围注释**（如 `0x7867c.c`），无任何寄存器访问 |

唯一使用 0x89F8/0x89F9 的两个二进制是 `net` 与 `ppp`；`ppp` 的
`FUN_00060384/FUN_000603d4` 调用数 = **0**（2914 个函数文件全查），故 ppp 不构成
第二入口。

**结论**：官方 `net`（以及 `ppp`）都**不访问** Port 5 SGMII 块，Port 5 与 Port 6
不属同一风险等级；按 R-01（官方行为为准）不扩展。

### 3.2 官方 `net` 对 `0x7800–0x79ff`（TOP）：**零**

同上表，无任何 `0x78xx` 寄存器访问。

**且守卫 TOP 会伤及本后端自身**：`en7581_gsw.c` 的
`en7581_gsw_identify()`（`MT7530_CREV 0x7ffc`、`MT7531_CREV 0x781c`）与
`gsw_mt7531_pll_setup()`（`MT7531_TOP_SIG_SR 0x780c`、`MT753X_TRAP 0x7800`、
`MT7531_PLLGP_EN 0x7820`、`MT7531_PLLGP_CR0 0x78a8`、`MT7531_ANA_PLLGP_CR2/CR5
0x78b0/0x78bc`）在板级 probe 路径上必读必写这些地址。把 `0x7800–0x79ff` 放进
`gsw_valid_off()` 会同时切断 **0x89F8/0x89F9 ioctl 路径**对 TOP 的合法访问
（例如后续板级 CREV/PLL 诊断），收益为零、风险为正。

**结论**：TOP **不纳入**守卫。若未来需要防「用户态误写 TOP」，正确做法是
在 `en7581_gsw_reg_write()`（仅写路径）加白名单，而不是扩大 `gsw_valid_off()`
（后者同时服务读路径与内部合法序列）。本次不做。

### 3.3 Port 6 块内既有语义的保留

`gsw_probe_window()` 仍把 `0x6040–0x6068` 标为 `acl-policy`、`0x6100–0x615c` 标为
`port-attr/mirror`，并保留 `0x6004` 的 `unknown` 标记——这些只是**探针的分类标签**，
实际访问一律先被 0x6000–0x61ff 守卫拒绝（日志顺序：先 `Port 6 SGMII block … rejected`，
探针分支不再打印分类标签）。行为级证据见 §4 G1/G2。

---

## 4. QEMU 验证（S-5）

### 4.0 夹具

| 项 | 值 |
|---|---|
| 内核 | `#140` `Image.gz` sha256 `14d272659463982a4a84d2da1a46055e3d69b9bcdd88dd1bd61848d057e92e73`（未变） |
| DTB | `virt-qemu-2g2c.dtb` sha256 `7c1859f68ea7ea73b70d207f0d8b630ec03554ceec5218d3190d0fdc2e049d14` |
| 基座 initrd | `/home/free/xg-ros/build/wp12merge/initrd-fp-p0-wp12merge.cpio`（112,536,536 B） |
| wp12ag initrd | `/home/free/xg-ros/build/wp12ag/initrd-fp-p0-wp12ag.cpio`，112,540,656 B，sha256 `75f6a86e8aac713d6c957e6869b1f78628d7a777aca94f0e5e02f3cfb5d0e869`（替换 `ros/en7581_fp.ko`、`ros/wp12merge_gate.ko`、`ros/wp12merge_probe`） |
| 统一 gate 模块 | `$S/switch/wp12merge_qemu/wp12merge_gate.ko` sha256 `55fa6cf6bdefeb2448e4665a82c033ca5f25b8ec12b622553c9dcc24de704cd0`（1,591,520 B；`src/en7581_gsw.c` 已同步为 wp12ag 版，其余 11 个后端对象不变） |
| 用户态探针 | `/tmp/wp12ag/work/wp12ag_probe` sha256 `c37a91af592c0736e13588c59a31c0712e732f74101fabb7027e2a675e4f44f9`（407,168 B，aarch64 静态；= wp12merge_probe + wp12ag 守卫门） |
| 启动器 | `/home/free/xg-ros/qemu-xg/wp12ag_run.sh`（gate 端口 10044/15264/10040/10043/10041；prod 用 `P=…-prod MODE=prod` 端口 10054/15274/10050/10053/10051） |
| 证据目录 | `$S/switch/wp12merge_qemu/gauntlet/` |

> 说明：gate 模块的 `src/en7581_main.c` 与生产件不同（`module_init/exit` 改名为
> `en7581_fp_init_orig/_exit_orig` 供 gate 调用），这是既有脚手架差异，与本次改动无关。

### 4.1 核内统一 gate（merged 回归）—— **PASS**

`10_gate_console.log` / `13_gate_kernel_checks.txt`：

```
[    2.096638] wp12merge_gate: READY mergeqemu0 ports=5 first=eth1
[    2.097544] wp12merge_gate: PASS C8 debugfs/en7581_gsw present
[    2.097580] wp12merge_gate: PASS C8 debugfs/en7581_gsw/probe present
...
[    2.200709] wp12merge_gate: RESULT M1=2/0 M3=12/0 M4=47/0 M5=11/0 M6=11/0
```

- C8: 2/2、C3: 12/12、C1: 47/47、C2: 11/11、C4: 11/11 —— **全部 PASS，0 FAIL**。
- `grep -cE "Internal error|Oops|BUG:|kernel panic|soft lockup"` = **0**。

### 4.2 用户态 C8 + wp12ag 守卫门 —— **PASS**

`20_userland_c8_guard.log`（`/ros/wp12merge_probe`，rc=0）：

```
wp12c8c3_probe: C8.a debugfs read of 0x4000 accepted                 PASS
wp12c8c3_probe: C8.e read value is the harness pattern 0x5a004100    PASS
wp12c8c3_probe: C8.b 0x6020 refused with -EINVAL                     PASS
wp12c8c3_probe: C8.b 0x6020 logs exactly one line                    PASS
wp12c8c3_probe: C8.c write denied while probe_write_enable=0         PASS
wp12c8c3_probe: C8.c write allowed while probe_write_enable=1        PASS
wp12c8c3_probe: C8.d unknown-window read logs exactly one warning    PASS
wp12ag_guard: G1 Port6 0x6100 refused (-EINVAL)                        PASS  ret=-22 log_delta=1
wp12ag_guard: G1 Port6 0x6110 refused (-EINVAL)                        PASS  ret=-22 log_delta=1
wp12ag_guard: G1 Port6 0x6140 refused (-EINVAL)                        PASS  ret=-22 log_delta=1
wp12ag_guard: G1 Port6 0x6150 refused (-EINVAL)                        PASS  ret=-22 log_delta=1
wp12ag_guard: G1 Port6 0x6104/0x6154/0x6158/0x615c refused             PASS  ret=-22 log_delta=1 ×4
wp12ag_guard: G3 boundary 0x61fc refused (-EINVAL)                     PASS  ret=-22 log_delta=1
wp12ag_guard: G3 boundary 0x6200 accepted                              PASS  ret=0 read_logs=1
wp12ag_guard: G4 ATU 0x600/0x604/0x608/0x60c accepted                  PASS  ×4
wp12ag_guard: G4 ERLCR 0x1040 accepted                                 PASS
wp12ag_guard: G4 MIB 0x4000 accepted                                   PASS
wp12ag_guard: G4 PCR 0x2004 accepted                                   PASS
wp12ag_guard: G4 SYS 0x701c accepted                                   PASS
wp12ag_guard: G4 CREV 0x7ffc accepted                                  PASS
wp12ag_guard: G2 block_music_win=0 writable                            PASS
wp12ag_guard: G2 probe-strict 0x6100/0x6150 refused (-EINVAL)          PASS  ×2
wp12ag_guard: RESULT pass=22 fail=0
```

判读：
- **G1** 直接证明官方 net doSet 的 8 个 Port 6 偏移（`0x6100/0x6104/0x6110/0x6140/
  0x6150/0x6154/0x6158/0x615c`）在真实 0x89F8/0x89F9 路径上被拒（`-EINVAL`），
  且每次恰好一条 `Port 6 SGMII block` 日志。
- **G2** 证明即使 `block_music_win=0`，C8 探针仍拒绝整块（「永不放宽」语义保留）。
- **G3** 证明块边界精确到 `0x61ff`：`0x61fc` 拒、`0x6200` 放。
- **G4** 证明合法窗口（ATU/ERLCR/MIB/PCR/SYS/CREV）零误伤。

dmesg 对应行（`10_gate_console.log`，共 12 条 `Port 6 SGMII block reg`）：

```
[    5.335338] en7581_fp: probe refuses Port 6 SGMII block reg 0x6100 (no EN7581 backing)
[    5.335385] en7581_fp: probe off 0x6100 refused: Port 6 SGMII block refused by the probe (always)
[    5.401474] en7581_fp: probe refuses Port 6 SGMII block reg 0x6150 (no EN7581 backing)
[    5.401505] en7581_fp: probe off 0x6150 refused: Port 6 SGMII block refused by the probe (always)
```

### 4.3 wp12v 交叉回归 —— **PASS**

`21_wp12v_regression.log`：

```
wp12v_selftest: type id=51 variant=39 fdb_set=en7581_ops_fdb_set [wp12merge_gate] fdb_get=en7581_ops_fdb_get [wp12merge_gate] (+0x108/+0x110)
wp12v_selftest: sub11 key-fault ret=-22 -> PASS slot taken (key copy attempted)
wp12v_selftest: sub11 mapped -> PASS vendor-parity (ret 0, no ATU result: GSW absent)
wp12v_ioctl: PASS_SLOT_TAKEN (key copy enforced, -EINVAL)
wp12v_ioctl: PASS_VENDOR_PARITY (ret 0, no ATU result: GSW absent)
0
```

### 4.4 生产模式复核（真身 ko）—— **PASS**

`11_prod_console.log` / `12_prod_dmesg.txt`（`MODE=prod`，装载 `$M/en7581_fp.ko`）：

```
[    2.141726] en7581_fp: loaded (switch_type id 51)
[    2.200723] wp12v_selftest: type id=51 variant=39 fdb_set=en7581_ops_fdb_set [en7581_fp] fdb_get=en7581_ops_fdb_get [en7581_fp] (+0x108/+0x110)
[    2.203760] wp12v_selftest: sub11 mapped -> PASS vendor-parity (ret 0, no ATU result: GSW absent)
```

- `/sys/module/en7581_fp/parameters/block_music_win` = **Y**（默认开启）。
- `modinfo`：`vermagic 6.18.60 SMP mod_unload aarch64`、`depends: switch,packet_hook,phy_helper`、
  `parm: block_music_win/probe_write_enable/probe_radius`。
- `grep -cE "Internal error|Oops|BUG:|kernel panic|soft lockup"` = **0**。
- 生产实例未运行用户态探针，故无 `Port 6 SGMII block` 日志（符合预期：无人调 0x89F8/0x89F9）。

### 4.5 已知限制（如实登记）

1. QEMU `-M virt` 无 GSW 窗口，**无法**复现 0x6100 的板上 MMIO 停摆；本波证明的是
   「守卫在真实 ioctl 路径上拒绝该范围 + 不误伤合法窗口 + 回归无退化」，**不**证明
   板上不挂。板上复核由后续 RAM-only 波次执行（默认参数即可，无需改任何开关）。
2. `wp12ag_probe` 是 QEMU 脚手架，**不进板级镜像**。
3. 构建期间一次误操作以 `-d .` 调用了构建脚本，导致 `M=.` 对 `$K` 做了一次 in-tree
   `make modules`（已即时 kill）。事后复核：`$K/Module.symvers` 仍为
   `8d6da9db…6b7f`、`arch/arm64/boot/Image.gz` 仍为 `14d27265…e92e73`、
   `vmlinux/System.map` 时间戳未变、树内无新 `.ko`；**仅目录 mtime 变化**，内容零影响。

---

## 5. 构建与补丁验证

### 5.1 生产构建

```sh
bash $S/switch/tools/build_backend_module.sh -d $M -n en7581_fp -w $R
```

| 项 | 值 |
|---|---|
| 编译 | 仅 `CC en7581_gsw.o`（其余 11 对象复用），`LD [M] en7581_fp.ko`；仅既有 `MODULE_DESCRIPTION` 告警 |
| 产物 | `$M/en7581_fp.ko`，**1,287,776 B**，sha256 **`7138491c18855ca2731939b5bca763082f9505301a86b9895d7859e18fd2e380`** |
| 导出 | `nm en7581_fp.ko | grep -c __ksymtab` = **0** |
| `$K/Module.symvers` | 前/后均 `8d6da9db5ce4ff59b5532d0db282842a2d023a1846e6c8a7a08d148c90476b7f`（夹具输出 + 手工 `sha256sum` 双复核） |

### 5.2 补丁集验证（`$S/switch/patches/merged/`）

| 检查 | 结果 |
|---|---|
| 顺序 `-p1` 应用到 pristine（`patch --forward`） | 5/5 **APPLY OK** |
| 应用结果 vs 合并树（5 文件 `cmp`） | **5/5 IDENTICAL** |
| 每补丁 `^+EXPORT_SYMBOL` | **0/0/0/0/0**；`wp12merge_all.patch` 亦 **0** |
| 应用结果 `^EXPORT_SYMBOL` | **0**（仅 C4 注释里的说明文字） |
| 各自基线 dry-run | C8@pristine、C3@s1、C1@S2、C2@S3、C4@S4 全部 **OK** |
| 单独应用 | C8/C3/`wp12merge_all` 可单独应用到 pristine；C1/C2/C4 不可（§2.4，switch_ops 注释块交叠） |

补丁哈希：

| 文件 | 大小 | sha256 |
|---|---|---|
| `merged/wp12c8_probe_tool.patch` | 11,426 B | `8c19a181c4eb76d82e17872251bb1109906398ccffa054cd6461c90a79571a3c` |
| `merged/wp12c3_mib_counters.patch` | 5,011 B | `c4ffe71858d72e261aca35d14d90ecb52f266a4d2444f83e21aa2a6fe5a581b4` |
| `merged/wp12c1_port_mirror.patch` | 11,329 B | `d66c604d0c5d6ff7148520d10b47ea546be946408a367ce7c2a056ae1663cc27` |
| `merged/wp12c2_port_rate_limit.patch` | 14,059 B | `6d0030a3ac58f403685df5bcfc7b9a583713dc9cb16863c2fbad226671264d16` |
| `merged/wp12c4_mdb_offload.patch` | 16,700 B | `83957c14776bdf2c6e3befaf6c998f4390697f58849db618d7d672cdbdfd97e7` |
| `merged/wp12merge_all.patch` | 53,559 B | `6a6fa2829efe94a7eb8e00d4eadb2c85f42a90ee57037b2c82f3ad666138a7ad` |

### 5.3 产物哈希

| 产物 | 大小 | sha256 |
|---|---|---|
| `$M/en7581_fp.ko`（新） | 1,287,776 B | `7138491c18855ca2731939b5bca763082f9505301a86b9895d7859e18fd2e380` |
| `$M/en7581_gsw.c` | 102,957 B | `aabd5f6612cc0d84460567588b1549473f1eb4721eccd296946840842d478390` |
| 旧 `en7581_fp.ko`（回退件） | 1,287,888 B | `f1c49db560343b30a8ad4564040f23c5332d6024b898af3ce843bb1861672e89` |
| gate `wp12merge_gate.ko` | 1,591,520 B | `55fa6cf6bdefeb2448e4665a82c033ca5f25b8ec12b622553c9dcc24de704cd0` |
| 探针 `wp12ag_probe` | 407,168 B | `c37a91af592c0736e13588c59a31c0712e732f74101fabb7027e2a675e4f44f9` |
| initrd `initrd-fp-p0-wp12ag.cpio` | 112,540,656 B | `75f6a86e8aac713d6c957e6869b1f78628d7a777aca94f0e5e02f3cfb5d0e869` |
| `$K/Module.symvers`（未变） | 567,990 B | `8d6da9db5ce4ff59b5532d0db282842a2d023a1846e6c8a7a08d148c90476b7f` |
| 冻结 `$R/switch/switch.ko`（未变） | 549,176 B | `1803b466370e3d70134b4cf26cbedaf5c95a6a6b1bf9483063de8c1c8b028071` |
| 共享基线 `$R/en7581_fp/en7581_gsw.c`（未改动） | — | `fdfeac306ad895c45243273f7025abac8e64f08bd726470b066d213bfa18c485` |

---

## 6. 回退

### 6.1 行为回退（不重建）

```sh
rmmod en7581_fp && insmod /ros/en7581_fp.ko block_music_win=0
```

**警告**：在 EN7581 上关闭守卫会恢复 `0x6000–0x61ff` 的裸下发，
`unicast-fdb print` / `switch port set` 可能再次硬挂；仅在 H1 证伪实验、串口与看门狗
可控时使用。

### 6.2 产物回退

```sh
cp /tmp/wp12ag/rollback/en7581_fp.ko $M/en7581_fp.ko     # f1c49db5…，1,287,888 B
```

### 6.3 源码回退（回到 wp12merge 的守卫宽度）

把 `$M/en7581_gsw.c` 中
`#define EN7581_GSW_MUSIC_WIN_END 0x61ff` 改回 `0x60ff` 并重建；
或从 `$R/en7581_fp`（共享基线 `fdfeac30…`）按 `patches/merged/` 的**旧**五件重放。

### 6.4 补丁回退

`$S/switch/patches/merged/` 是新增目录，删除即回到原五件（原 `patches/*.patch` 未被改动）。

### 6.5 QEMU 夹具回退

删除 `/home/free/xg-ros/build/wp12ag/`、`/home/free/xg-ros/qemu-xg/wp12ag*/` 即可；
板级镜像不使用这些目录。

---

## 7. 交付物

- 本文件 `$S/switch/wp12ag_guard_extension_and_patch_cleanup.md`
- `$M/en7581_gsw.c`（守卫扩展）、`$M/en7581_fp.ko`（新生产件）
- `$S/switch/patches/merged/`（C4 修正 + 五件规范化 + 总补丁）
- `$S/switch/wp12merge_qemu/gauntlet/`（QEMU 证据）
- `$S/switch/SHA256SUMS.wp12ag`（自校验，`sha256sum -c` 全 OK）
