# WP12ak — 官方 `net` 未守卫寄存器窗口的挂死风险审计（A/B/C 三案 + 全量普查）

- 日期：2026-12-03
- 角色：P2（H1 级挂死风险审计；只读分析波）
- 范围：**只读**。未构建、未上板（并行板级任务不触碰）、未改任何既有文件、零 git
- 平台事实：真机 Nokia XG-040G-MD（Airoha AN7581 / EN7581），官方 RouterOS 7.26beta7 ARM32 用户态；我方 6.18.60 realdev 内核
- 输入哈希：
  - `net` = `fc7ab1e5a2ac23ad363a9239bd15ca71440932f12adda264653d894be9029c95`（1,846,012 B；`/home/free/xg-040g-md/pon/rootfs726/nova/bin/net`）
  - 反汇编全文 `/tmp/net.dis`（`arm-linux-gnueabihf-objdump -d`，372,802 行）
  - MT7531 Reference Manual 文本：`E:\project\ipq_router\tmp\mt7531_ds\mt7531_rm.txt`（830 页，2019-09-05，for BananaPi）
  - MT7530 DSA 头：`E:\project\ipq_router\tmp\mt753x_src\mt753x_regs.h`；内核树 `linux-6.18.60-realdev/drivers/net/dsa/mt7530.h`
- 路径约定：`$R=/home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod`；`$S=$R/realdevice_merge/staging/wp12`；`$P=/home/free/xg-040g-md/fwdfast_rea/work/pseudocode_user/nova__bin__net/functions`；`$M=$R/en7581_fp_merge`

---

## 0. 结论速览

| 案 | 地址 | 形状是否同 H1（写命令 + 轮询 + 读回） | 轮询是否有界 | 我方现状 | 风险判定 |
|---|---|---|---|---|---|
| **A** | `0x3080` + `0x3088–0x309c` | **是**（`0x80000000` 启动命令 + bit26 失败 + bit16 有效 + 低 10 位索引 + 单调性） | **有界 1000**（`FUN_0006de58`/`0x6de90` 的 `iVar4 != 1000`；`0x6ea3c` 自身无轮询） | **不读不写、不守卫** | **同类（H1-class）**：一旦可达即重演 AXI 停摆；当前**可达性未证实**（`0x71f04` 在变体 39 无静态调用者，S17 vtable 不构造） |
| **B** | `0x4030`（+`0x4034/38/3c`） | **是**（`0x88000000`/`0x80000000` 命令 + `0x1f` 轮询 + bit26 失败 + 索引单调） | **有界 1000**（`FUN_000604e0`） | **只读**（C3 MIB：`0x4030` 是 port0 的 TL64PC 计数器），**不守卫**，**从不写** | **地址语义冲突已判定**：MT7531 上 `0x4030` **是只读计数器**（RM p.524 `Type=RO`）；`net` 的 QoS 命令窗是**别的芯片家族**。写入型风险 = 同类，但可达性未证实且写点全在 QoS 对象路径（官方 `.mem` 不挂载） |
| **C** | `0x6040`（+`0x6044/48/4c/50`） | **是，逐位同构**（`0x98000fff` dump / `0x88000000` load / `0x1f` 轮询 / `0x98000000` re-arm） | **有界 1000**（`FUN_000604e0`）；外层 `while(true)` 退出依赖读回值 | **整段 0x6000–0x61ff 已拒绝**（wp12ag 扩段后的 `block_music_win`） | **同类，但已被现有守卫覆盖**（写/读都返回 `-EINVAL`，轮询读到 `0xffffffff` → bit26 置位 → 立即 break） |

**核心增量结论**：

1. wp12af §11 的 92 常量普查**不完整且口径有误**（把 `FUN_000603d4` 的**第三实参=值**当成了寄存器；漏了 `0x2020–0x2030`、`0x4050/54/58/6c`、`0x6004`、`0x6100–0x615c`、`0x500/501/502`、`0x1300/13c2`）。本波用**括号配平解析器**重做，得到 **87 个写常量 + 63 个读常量 + 116 个计算写 + 56 个计算读**（§5.1）。
2. **A 案的可达性比 wp12ac §6.4 记录的更弱**：`0x71f04` 在 `net` 全二进制**零静态调用者**（`grep -cE "bl\s+71f04" /tmp/net.dis` → 0），只以 `S17SwitchOps` vtable `0x1aa2c0+0x000` 的函数指针形式存在；而 variant 39（0x27）的 Ops 工厂 `FUN_000927ec` 命中 `FUN_00067f7c(0x27)` → `MediatekSwitchOps`（`$P/0x927ec.c:151-166`），**永不构造 S17 对象**。
3. **B 案的语义冲突已可裁定**：MT7531 RM §6.3 明写 `0x4030 = TL64PC_P0`、`Type = RO`（p.524）。同一地址不可能既是只读计数器又是读写命令寄存器 → `net` 的 `0x4030` QoS 命令窗**不是 MT7531 语义**，是异族（S17/S27）代码。EN7581 沿 MT7530 兼容核，最可能同样呈现为只读计数器。
4. **UNGUARDED AND UNVERIFIED 的实际清单是 9 段**（§5.4），其中 **可达性最高的是 D 案 `0x2020–0x2030`**（`/interface ethernet switch port set` → `0x61da4` 的五个**无条件直写**，`:270-274`）。

---

## 1. 方法

### 1.1 伪代码语料与二进制双向核对

1. `$P/*.c`（7,669 个 Ghidra 12.2 反编译文件）先用正则粗扫，再用**括号配平解析器**（`/tmp/census3.py`）提取
   `FUN_000603d4`（写 → 0x89F9）、`FUN_00060384`（读 → 0x89F8）、`FUN_00060418`/`0x6047c`（批量写）的**第二实参**。
2. 对每个结论函数用 `arm-linux-gnueabihf-objdump -d` 在 `net` 上**逐指令复核**，防止 Ghidra 的 `if (-1 < (int)uVar1)` 之类的符号化误读。
3. 用 `.rodata`/`.data` 指针扫描（`/tmp/vt.py`、`/tmp/dump.py`）恢复 vtable 与对象表，判定可达性。

### 1.2 寄存器助手语义（复核，与 wp12z §1.6 一致）

| 助手 | 实现 | 文件:行 |
|---|---|---|
| `FUN_000603d4(handle, reg, val)` | `nv::ifreqDataIoctl(&{1,reg,val}, 0x89f9)`，**忽略返回值** | `$P/0x603d4.c:13-22`；反汇编 `hang_evidence/05` |
| `FUN_00060384(handle, reg)` | `FUN_00029d90(...,0x89f8,reg,0)`；ioctl 失败时写 `0xffffffff` | `$P/0x60384.c:13-17`、`$P/0x29d90.c:13-25` |
| `FUN_000604e0(handle, reg, mask)` | **1000 次** `FUN_00060384` + 位测试；超时打印 `"wait timeout"`（cout） | `$P/0x604e0.c:13-29`；反汇编 `0x604f4: mov r4,#1000 @ 0x3e8` |
| `FUN_00060418` / `0x6047c` | 批量写 `{count,(reg,val)…}`，同样 `0x89f9` | `$P/0x60418.c:13-36`、`$P/0x6047c.c:13-36` |

**关键**：`0x604e0` 的轮询**有界（1000）**。因此「用户态死循环」不会发生；板上「全静默 + 看门狗」只能来自 `readl/writel` 本身不返回（wp12z §3.1-5）。这一点对 A/B/C 三案同样成立。

### 1.3 守卫现状（`$M/en7581_gsw.c`，与生产树 `$R/en7581_fp` 逐字一致）

```c
108:#define EN7581_GSW_MUSIC_WIN_START	0x6000
109:#define EN7581_GSW_MUSIC_WIN_END	0x61ff
124:static bool block_music_win = true;
125:module_param(block_music_win, bool, 0644);
192:static inline bool gsw_valid_off(struct en7581_fp *fp, u32 off)
196:	if (block_music_win && off >= EN7581_GSW_MUSIC_WIN_START &&
197:	    off <= EN7581_GSW_MUSIC_WIN_END) { pr_info_ratelimited(...); return false; }
207:	size = fp->sw.size ? fp->sw.size : 0x8000;
208:	return (off <= EN7581_GSW_REG_MAX) && !(off & 3) && (off + 4 <= size);
```

即：**只有 `0x6000–0x61ff` 一段被拒绝**；其余 `0x0000–0x5fff`、`0x6200–0x7ffc` 全部原样下发 `readl/writel`（`$M/en7581_gsw.c:2684/2699` 的 `en7581_gsw_reg_read/write`）。`EN7581_GSW_REG_MAX = 0x7ffc`（`$M/en7581_gsw.h:34`）。

---

## 2. 案 A — `0x3080`（ACL/队列表装载命令窗）

### 2.1 精确伪代码（写/轮询/读序列）

**`FUN_0006de58`（单条命令 + 有界轮询）** — `$P/0x6de58.c:22-37`：

```c
FUN_000603d4(param_2, 0x3080,
             param_5 | param_3 << 0x1b | param_4 << 0x14 | 0x80000000);   /* 22: 启动命令 */
iVar4 = 0;
do {
    uVar1 = FUN_00060384(param_2, 0x3080);                                  /* 26: 轮询读 */
    if (-1 < (int)uVar1) {                     /* bit31==0 表示"已完成/已失败" */
        if ((uVar1 & 0x4000000) == 0) return 1;                            /* 28: bit26=0 → 成功 */
        ... "op failed" ...
    }
    iVar4 = iVar4 + 1;
} while (iVar4 != 1000);                                                      /* 37: 有界 1000 */
... "op timeout" ...
```

反汇编复核（`0x6dda8`，`FUN_0006de58` 尾跳到共享轮询体）：

```
6ddb8: mov r0,r6 ; mov r1,#0x3080 ; bl 0x60384
6ddc4: cmp r0,#0
6ddc8: bge 6de00                      ; bit31==0 → 退出轮询
6ddcc: add r5,r5,#1
6ddd0: cmp r5,#1000                   ; 0x3e8
6ddd4: bne 6ddb8
```

`0x6de90`（6 参数命令）同构：先写 `0x3088/8c/90/94/98/9c` 六个数据字（`$P/0x6de90.c:25-30`），再写 `0x3080`（`:31-33`），再进**同一** 1000 次轮询（`:35-47`）。

**`FUN_0006ea3c`（dump：写 → 读 `0x3080` → 索引单调 → 再下发）** — `$P/0x6ea3c.c:32-42,80`：

```c
uVar7 = 0x1ff;                       /* 起始索引 */
uVar8 = 0xffffffff;                  /* 上界哨兵 */
while (true) {
    iVar3 = FUN_0006de58(param_1, iVar1, 3, 0, uVar7);   /* 40: 内部已含 0x3080 写+1000 轮询 */
    if (((iVar3 == 0) || (uVar4 = FUN_00060384(iVar1,0x3080), (uVar4 & 0x10000) == 0)) ||
        (uVar7 = uVar4 & 0x3ff, (int)uVar7 <= (int)uVar8)) break;   /* 41-42: bit16 有效 + 10 位索引单调 */
    ...
    uVar8 = uVar7;                                                  /* 80 */
}
```

反汇编复核（`0x6eabc-0x6eadc`）：

```
6eabc: mov r0,r4 ; mov r1,#0x3080 ; bl 0x60384
6eacc: tst r0,#0x10000        ; bit16
6ead0: beq 6ec98             ; 无效 → 退出
6ead4: ubfx r6,r0,#0,#10      ; 低 10 位索引
6ead8: cmp r8,r6
6eadc: bge 6ec98             ; uVar7 <= uVar8 → 退出
```

**形状裁定**：与 wp12z §1.4 的 `0x6020` 完全同型 —— **命令字（bit31=start）+ 状态位（bit26=失败 / bit16=有效）+ 索引单调上界终止**。**唯一差别**是 `0x6020` 的 re-arm 用 `0x98000000`，`0x3080` 用 `0x80000000`；且 `0x3080` 的**首个轮询有 1000 次上界**，因此**不会**像 `0x6020` 那样在用户态无限重发（`0x6020` 的 `uVar10 <= uVar11` 首轮即返，也是靠读回值；两者退出机制等价）。

### 2.2 轮询有界性

**有界。** `FUN_0006de58:37` 与 `0x6de90:47` 都是 `while (iVar4 != 1000)`；`FUN_000604e0` 也是 `iVar3 = 1000`（`$P/0x604e0.c:20`，反汇编 `0x604f4: mov r4,#1000`）。`0x6ea3c` 自身**没有额外轮询**，它只在 `0x6de58` 返回非 0 后**单次**读 `0x3080`。

> 结论：A 案的危险性**不来自用户态循环**，而来自「`readl/writel` 在 `0x3080` 上不返回」——与 H1 完全一致。

### 2.3 MT7531 手册对该地址的说法

**MT7531 RM §1.1 Top memory map（p.5–6）**：`0x3000–0x30ff` = **256 B "MAC registers"**。逐寄存器表在 **§5.3.1 MAC Register（p.407 起）**：

| 地址 | RM 名称 | 页 |
|---|---|---|
| `0x3000` | `PMCR_P0` | p.407 |
| `0x3004` | `PMEEECR_P0` | p.407 |
| `0x3008` | `PMSR_P0` | p.407 |
| `0x3010` | `PINT_EN_P0` | p.407 |
| `0x3014` | `PINT_STS_P0` | p.407 |
| `0x3018` | `P0_DBG_CNT` | p.407 |
| `0x3020` | `P0_WOL` | p.407 |
| `0x3024` | `P0_PFC_STS` | p.407 |
| `0x3030–0x3048` | `P0_PFC_*` 计数器组 | p.407 |
| `0x30B0/0x30B4/0x30B8` | `PFC_CTRL` / `PFC_AUTO_SYNC_DLY_SEL` / `SGMII_2P5G_SPD_CTRL` | p.407 |
| `0x30C0` | `LPDET_CTRL` | p.407 |
| `0x30E0` | `GMACCR` | p.407 |

**`0x3050–0x30AF` 与 `0x3080–0x309C` 在 RM 中零命中**（`grep -a -c "00003080" mt7531_rm.txt` → 0；`00003060`/`00003064` 亦 0）。即 **A 案整段是 MT7531 MAC 块内的「空洞」** —— 厂商手册没有定义，`net` 却把它当命令寄存器用。

**我方现状**：`$M/en7581_gsw_regs.h` 只定义 `MT753X_PMCR_P(x)=0x3000+x*0x100`（`:342`）、`MT7530_PMSR_P(x)=0x3008+x*0x100`（`:405`）、`MT7531_DBG_CNT(x)=0x3018+x*0x100`（`:418`）。**`0x3080` 与 `0x3088–0x309c` 既不读也不写、也不守卫**；只有 `gsw_probe_window()` 在调试探针里把它标为 `"pmcr-ext/queue-map 0x3000-0x30ff"`（`$M/en7581_gsw.c:168-169`）—— **纯日志，不拒绝**。

### 2.4 哪个 CLI 会触发

`0x3080` 写点只有三个文件：`0x6de58.c`（被 `0x6ea3c`、`0x71f04` 调用）、`0x6de90.c`（被 `0x708d0`、`0x71f04` 调用）、`0x71f04.c`。

`0x71f04` **全二进制零静态调用者**：`grep -cE "bl\s+71f04" /tmp/net.dis` → **0**；`.rodata` 中只在 `0x1aa2c0` 的 **S17 vtable +0x000** 出现一次（`/tmp/vt.py` 输出 `0x71f04 [('.rodata', 1745600)]`，`1745600 = 0x1aa2c0`）。

调用链（经由 S17 vtable）：

```
S17SwitchOps vtable[0] = FUN_00071f04   (0x1aa2c0+0x00)
    → FUN_000708d0(rule)  → FUN_0006de90 (0x3088–0x309c + 0x3080 写 + 1000 轮询)
    → FUN_0006ea3c(dump)  → FUN_0006de58 (0x3080 写 + 1000 轮询 + 0x3080 读 + 索引)
```

**但本板 variant = 39（0x27）**：Ops 工厂 `FUN_000927ec` 命中 `FUN_00067f7c(0x27)` → **`MediatekSwitchOps`**（`$P/0x927ec.c:151-166`），永不构造 `S17SwitchOps`（`0x1aa2c0` 的构造器 `0x7576c`/`0x757b8` 仅被 `0x7fcb8`/`0x7fdcc` 一族引用，而这一族是 S17 对象的构造链）。**因此 `0x71f04` 在 variant 39 上不可达。**

**对应的用户可见命令**（若 S17 路径存在）：`/interface ethernet switch rule add/set`（ACL 规则下发）。

**在 variant 39 上的实际 CLI**：`/interface ethernet switch rule print` 走的是 `0x63e60`→`0x61da4`（port doSet）与 `0x6a430`（ATU）；**不会**触到 `0x3080`。Boot #31 板上 `s1_rule_print` 0.16 s 成功（`board17_wp12y/14_boot31_g6adds/g6_adds_result.json`），与「不触 0x3080」一致。

### 2.5 风险判定：**同类（H1-class），但当前不可达**

- **同类**：形状逐位同构（§2.1），且 `0x3080–0x309C` 在 MT7531 手册是空洞、在 EN7581 上更无任何存在证据（`CREV[0x781c]=0xdeadbeef` 已证 0x78xx 段不可信，`0x30xx` 段无独立证据）。一旦有代码执行到 `FUN_0006de58`/`0x6de90`，第一次 `readl(0x3080)` 就可能停摆。
- **不可达的证据**：`0x71f04` 零静态调用者；`0x1aa2c0`（S17 vtable）在本板 variant 39 不被构造；`0x6de58`/`0x6de90` 的静态调用者只有 `0x6ea3c`/`0x708d0`/`0x71f04`，全部在 S17 链上。
- **不确定性（如实登记）**：`0x63e60` 的 `+0x368` 子对象循环调用了 `0x7bcc0`（`$P/0x63e60.c:337`），`0x7bcc0` 又调用 `0x7bac8`（写 `0x6024`，Music 窗口，已守卫）。本波已核：`0x7bac8` 的调用者只有 `0x7bcc0/0x800e0/0x80128/0x8cd74`，**均不在 `0x3080` 路径上**。

### 2.6 需要的守卫

**建议**：把 `0x3080–0x309f`（覆盖 `0x3080` 命令 + `0x3088–0x309c` 六参数）加入 `gsw_valid_off()` 的拒绝域，**挂在新参数 `block_aclq_win` 上（默认 on）**；或直接并入现有 `block_music_win` 语义（改名 `block_absent_win`，保持模块 ABI 不变）。

最小实现（字段级）：

```c
#define EN7581_GSW_ACLQ_WIN_START	0x3080
#define EN7581_GSW_ACLQ_WIN_END		0x309f
...
static bool block_aclq_win = true;
module_param(block_aclq_win, bool, 0444);
...
if (block_aclq_win && off >= EN7581_GSW_ACLQ_WIN_START && off <= EN7581_GSW_ACLQ_WIN_END)
        return false;
```

**为什么是 `0x3080–0x309f` 而不是 `0x3000–0x30ff`**：`0x3000/0x3004/0x3008/0x3010/0x3018` 是我方**自己在用**的 PMCR/PMEEECR/PMSR/PINT/DBG_CNT（`$M/en7581_gsw_regs.h:342/395/405/418`、`$M/en7581_gsw.c:768-848`），不能误伤。

---

## 3. 案 B — `0x4030`（QoS 队列表命令窗 vs port0 MIB 计数器）

### 3.1 精确伪代码

**`FUN_0007a9c4`（purge：写数据 → 写命令 → 轮询 → 读回 bit26）** — `$P/0x7a9c4.c:23-31`：

```c
FUN_000603d4(*(int *)(param_1 + 0x18), 0x4034, *(undefined4 *)(param_1 + 0x40), param_4, param_1); /* 23 */
FUN_000603d4(*(undefined4 *)(param_1 + 0x18), 0x4038, *(undefined4 *)(param_1 + 0x44));            /* 24 */
FUN_000603d4(*(undefined4 *)(param_1 + 0x18), 0x403c, *(undefined4 *)(param_1 + 0x48));            /* 25 */
FUN_000603d4(*(undefined4 *)(param_1 + 0x18), 0x4030, 0x88000000);                                  /* 26: 命令 */
FUN_000604e0(*(undefined4 *)(param_1 + 0x18), 0x4030, 0x1f);                                        /* 27: 1000 次轮询 */
uVar2 = FUN_00060384(*(undefined4 *)(param_1 + 0x18), 0x4030);                                      /* 28 */
if ((uVar2 & 0x4000000) == 0) { *(undefined1 *)(param_1 + 0x1d) = 0; }                              /* 29: bit26=失败 */
```

**`FUN_0007a69c`（dump：`0x9fff8000` 起始 + 外层 `while(true)` + 索引单调）** — `$P/0x7a69c.c:33-73`：

```c
FUN_000603d4(param_2, 0x4030, 0x9fff8000);           /* 33: dump 起始命令 */
uVar5 = 0xffffffff;
while (true) {
    FUN_000604e0(param_2, 0x4030, 0x1f);             /* 41: 1000 次轮询 */
    uVar2 = FUN_00060384(param_2, 0x4030);           /* 42 */
    uVar3 = uVar2 & 0x4000000;                       /* 43: bit26 = 失败 */
    if (uVar3 != 0) break;                           /* 44 */
    uVar4 = (uVar2 & 0x1ffffff) >> 0xf;              /* 47: 索引 = bit15..24 */
    ...
    if ((int)uVar4 <= (int)uVar5) goto LAB_0007a758; /* 52: 单调上界 → 退出 */
    local_2c = FUN_00060384(param_2, 0x4034);        /* 63 */
    local_28 = FUN_00060384(param_2, 0x4038);        /* 64 */
    local_24 = FUN_00060384(param_2, 0x403c);        /* 65 */
    ...
    FUN_000603d4(param_2, 0x4030, uVar2 & 0x1ff8000 | 0x98000000);  /* 73: re-arm */
    uVar5 = uVar4;
}
```

**`FUN_0007a8cc`（load：`0x80000000` + 轮询 + bit26）** — `$P/0x7a8cc.c:28-33`，与 `0x7a9c4` 同构，仅命令字为 `0x80000000`、索引取 `(uVar2 & 0x1ffffff) >> 0xf`（`:36`）。

**`FUN_0007b960`（load，`0x4074` 数据 + `0x80000000` + 轮询 + bit26）** — `$P/0x7b960.c:52-56`；`0x7ad90`（`0x4074`）、`0x7ab24`（`0x4070` dump）同族。

### 3.2 轮询有界性

**有界。** 全部经 `FUN_000604e0`（1000 次，`$P/0x604e0.c:20`、反汇编 `0x604f4`）。外层 `while(true)`（`0x7a69c:40`、`0x79034:45`、`0x79cc8`、`0x7ab24`、`0x79420`）的退出依赖读回值：

- `bit26` 置位（失败/完成）→ break；
- 索引 `<=` 上界 → break；
- `0x604e0` 返回（1000 次后）→ 继续下一轮。

**若 `readl` 返回 `0xffffffff`**（守卫拒绝时 `FUN_00029d90` 的行为）：`bit26` 置位 → 第一轮即 break → 用户态打印 `"break op result"` 后返回。**因此现有守卫对 B 也有效**（见 §3.6）。

### 3.3 MT7531 手册说什么

**RM §6.3 Register Definition, Module name: MIB, Base address: (+0x4000)（p.506–507 表；逐位 p.524–528）**：

| 地址 | RM 名称 | 类型 | 页 |
|---|---|---|---|
| `0x4000` | `TDPC_P0` TX Drop Packet Counter | RO | p.506 |
| `0x4004` | `TCRC_P0` | RO | p.506 |
| `0x4008` | `TUPC_P0` | RO | p.506 |
| `0x400C` | `TMPC_P0` | RO | p.506 |
| `0x4010` | `TBPC_P0` | RO | p.506 |
| `0x4014–0x402C` | `TCEC/TSCEC/TMCEC/TDEC/TLCEC/TXCEC/TPPC` | RO | p.506 |
| **`0x4030`** | **`TL64PC_P0`**（TX packet Length in 64-byte slot Packet Counter of Port 0） | **RO** | **p.524（表 p.507）** |
| `0x4034` | `TL65PC_P0` | RO | p.525 |
| `0x4038` | `TL128PC_P0` | RO | p.525 |
| `0x403C` | `TL256PC_P0` | RO | p.526 |
| `0x4040` | `TL512PC_P0` | RO | p.526 |
| `0x4044` | `TL1024PC_P0` | RO | p.527 |
| `0x4048/0x404C` | `TOCL_P0` / `TOCH_P0`（TX Octet Counter Low/High） | RO | p.527 / p.528 |
| `0x4060–0x406C` | `RDPC/RFPC/RUPC/RMPC` RX 计数器 | RO | p.507 表 |
| `0x4050/0x4054/0x4058` | **RM 零命中** | — | — |

**关键裁定**：`0x4030` 在 MT7531 上**是只读计数器**（RM p.524 逐位表：`Type = RO`，`Reset 0`，位域 `31:0 TX_PKT_64_CNT`，描述「It indicates the total number of packets, including bad packets transmitted equal to 64 octets in length」）。**同一地址不可能既是只读计数器又是读写命令寄存器。** 因此 `net` 的 `0x4030` QoS 命令窗**不是 MT7531 的语义** —— 它是 **`net` 对另一个芯片家族（S17/S27 族）的代码路径**，只是在 variant 39 上被 `0x67f7c` 门挡在 `MediatekSwitchOps` 之外。

**EN7581 GSW 最可能呈现什么**：EN7581 的 GSW 是 MT7530 兼容核（Boot #31 dmesg：`CREV[0x7ffc]=0x75300000` → name `MT7530`；`CREV[0x781c]=0xdeadbeef`）。`0x4000` 段是 MT7530/MT7531 共有的 MIB 块，**最可能同样呈现为只读计数器**（或其子集）。**没有 EN7581 数据手册可查**；唯一板上证据是 S1 `host/port print` 与 `ethtool -S` 走 MIB 计数成功（Boot #10 T1：`ethtool -S` 线缆 MIB 四向对称 52/52/52/52，`board10_gsw_matrix/wp12_board10_gsw_matrix_report.md:19`）。

**我方现状**：C3 MIB 代码把 `0x4030` 当 **port0 的 `MT7530_PORT_MIB_TX_PKT_SZ_64`（offset `0x30`）** 只读（`$M/en7581_gsw_regs.h:456`、`$M/en7581_gsw.c:2774` 的 `gsw_mib_items[]` 第 21 项 `{ 21, MT7530_PORT_MIB_TX_PKT_SZ_64, false }`）。**从不写 `0x4030/0x4034/0x4038/0x403c`**。

### 3.4 哪个 CLI 会触发

写点：`$P/0x7a9c4.c`（purge）、`0x7a8cc.c`（load）、`0x7a69c.c`（dump）、`0x7ab24.c`、`0x7ad90.c`、`0x7b960.c`。

入口（唯一）：`$P/0x63e60.c:393` → `FUN_0007a69c(pSVar17 + 0xb68, iVar19)`；`:404` → `FUN_0007ab24(pSVar17 + 0xc88, iVar19)`。

`0x63e60` = `net` 的 S1 **"handle switch change"** 定时器回调（`0x5ea54` 用 `nv::ThinRunner::addTimer(...,100,...)` 挂 100 ms 周期，`$P/0x5ea54.c:20-25`）。

**用户可见命令**：`/interface ethernet switch` 下 **QoS/shaper/policer 族**（`$S/switch/wp12w_music_handler_gate_and_mem_mount.md:237-239` 的 Lever B 实测表：`shaper add`、`ingress-port-policer add`、`policer-qos-map`）。

**官方 `.mem` 不挂载这些菜单**（wp12e 40 例表 #18 `SHAPER` / #6 `INGRESS-PORT-POLICER` / #12 `POLICER-QOS-MAP` 全判 IA-MUSIC；Boot #32 基线 `acl print` = `bad command name acl`）。

**但**：`0x63e60` 是**周期定时器**，即使没有 CLI 命令，只要 `/nova/store/net/switch-*` 下存在 QoS 对象（`FUN_00062aa4` 返回非 0），`FUN_0007a69c` 就会**自动**执行。Boot #31/#33/#34 均**未**出现 `0x4030` 拒绝日志（因为守卫不覆盖 `0x4030`，且对象不存在）。

### 3.5 风险判定：**同类（H1-class）但地址语义冲突，且当前不可达**

- **形状同类**：`0x88000000`/`0x80000000` 命令 + `0x1f` 轮询 + bit26 + 索引单调 —— 与 `0x6020` 同构（wp12z §1.4、wp12ac §4.4）。
- **语义冲突的裁定**：MT7531 上 `0x4030` **是 RO 计数器**（RM p.524）。若 EN7581 同构，则 `writel(0x4030, …)` 要么被忽略（**安全**），要么触发总线错误/停摆（**危险**）。**无法在不上板的情况下区分**。
- **可达性**：写点全部经 `0x63e60` 的 QoS 子对象循环；**variant 39 的 `MediatekSwitchOps` 不挂 QoS 菜单**（wp12e），但 `0x63e60` 是**定时器无条件运行** —— 只要 store 里有对象就会执行。**这是一条「配置驱动」而非「CLI 驱动」的路径**，比 A 案更接近可达。
- **降级理由**：`0x4030` 若真是 RO 计数器，`net` 的 `0x88000000` 写入会被硬件忽略，随后 `FUN_000604e0` 轮询 `bit4..0`（掩码 `0x1f`）—— 计数器低 5 位**几乎必然非零**（有流量时），于是 1000 次后超时 → 打印 `wait timeout` → `FUN_00060384` 读回的是计数器值，`bit26` 可能是 0 或 1，取决于计数值。**最坏情况是 1000 次读 + 1 次写全部落到 MIB 计数器窗口** —— 若该窗口在 EN7581 上可读（`ethtool -S` 已证），则**不会停摆**，只是行为错误（QoS 配置被静默丢弃）。

### 3.6 需要的守卫

**建议**：**不要**盲目拒绝 `0x4030–0x403c`（会误伤我方 C3 的 port0 MIB 读取）。正确做法是**分离读/写权限**：

```c
/* 0x4000-0x40ff 是 port0 的 MIB 只读块（RM p.506-528）。net 的
 * QoS 命令窗（0x4030/0x88000000）与 MT7531 的 RO 计数器地址冲突，
 * 判定为异族代码路径（wp12ah §4.1、wp12ak §3.3）。允许读（我方 C3
 * MIB 需要），拒绝写。 */
if (write && off >= 0x4030 && off <= 0x403f)
        return false;
```

即**只拒绝写**（`en7581_gsw_reg_write` 侧），读放行。这样：

- C3 的 `gsw_mib_read(port 0, 0x30)`（= `0x4030`）**不受影响**；
- `net` 的 QoS 写入被 `-EINVAL` 拒绝 → `FUN_000604e0` 轮询读到 `0xffffffff` → `bit26` 置位 → 立即 break（与 `0x6020` 守卫同效）；
- 若将来证明 `0x4030` 在 EN7581 上确实是命令窗，只需把该规则改成「整段拒绝」。

**挂哪个参数**：新增 `block_qos_cmd_win`（默认 on，`0444`），或复用 `block_music_win` 的语义扩展。**不要**用 `probe_radius`（那是只警告不拒绝的探针参数，`$M/en7581_gsw.c:154-157`）。

---

## 4. 案 C — `0x6040`（ACL/策略表命令窗）

### 4.1 精确伪代码

**`FUN_00079034`（dump）** — `$P/0x79034.c:38-52,92`：

```c
FUN_000603d4(param_2, 0x6040, 0x98000fff);            /* 38: dump 起始 */
while (true) {
    FUN_000604e0(param_2, 0x6040, 0x1f);              /* 46: 1000 次轮询 */
    uVar2 = FUN_00060384(param_2, 0x6040);            /* 47 */
    uVar3 = uVar2 & 0x4000000;                        /* 48: bit26 */
    if (uVar3 != 0) break;                            /* 49 */
    uVar2 = uVar2 & 0xfff;                            /* 50: 12 位索引 */
    if ((int)uVar2 <= (int)uVar4) goto LAB_000790e8;  /* 51: 单调上界 */
    ...
    local_28 = FUN_00060384(param_2, 0x6044);         /* 71 */
    local_24 = FUN_00060384(param_2, 0x6048);         /* 72 */
    local_20 = FUN_00060384(param_2, 0x604c);         /* 73 */
    local_1c = FUN_00060384(param_2, 0x6050);         /* 74 */
    ...
    FUN_000603d4(param_2, 0x6040, uVar2 | 0x98000000);/* 92: re-arm */
    uVar4 = uVar2;
}
```

**`FUN_000792e8`（purge：写 4 数据 → `0x88000000` → 轮询）** — `$P/0x792e8.c:23-29`，与 `0x7a9c4` **逐字同构**（只换基址）。

**`FUN_00079420`（同步：`0x98000fff` → `while` 轮询 → 读 4 数据 → 插树）** — `$P/0x79420.c:41-56`，与 `0x79034` 同构但无 re-arm。

**`FUN_0007bd10`（load：`0x80000000` → 轮询 → 读 bit24-26）** — `$P/0x7bd10.c:49-52`。

**形状裁定**：**与 `0x6020` 逐位同构**。wp12ac §4.4 已给出对照表（`0x98000fff`/`0x88000000`、`0x1f`、bit26），本波**逐指令复核确认**（`0x79034` 反汇编：`movw r1,#0x6040`、`bl 0x603d4`、`bl 0x604e0`、`bl 0x60384`、`tst r0,#0x4000000`）。

### 4.2 轮询有界性

**有界。** 内层 `FUN_000604e0` 1000 次；外层 `while(true)`（`:45`）的三个出口：

1. `bit26` 置位 → break（`:49`）；
2. 索引 `<=` 上界 → `goto LAB_000790e8`（`:51`）；
3. `FUN_000604e0` 超时返回后继续（读回 `0xffffffff` 时 `bit26` 置位 → break）。

**结论**：与 A/B 相同 —— 危险仅在 `readl` 不返回。

### 4.3 MT7531 手册说什么

**`0x6000–0x61ff` = "Port 6 SGMII registers"（RM §1.1 Top memory map, p.6）**，512 B。

**§7 只逐寄存器展开 Port 5（`0x5000–0x51ff`, p.712 起）；第 6 章对 Port 6 无逐寄存器表**（wp12ad §1.2/§1.4/§4.1 已登记）。

**`0x6040–0x6068` 在 RM 中零命中**（`grep -a -c "00006040" mt7531_rm.txt` → 0）。即 **C 案整段落在 Port 6 SGMII 块内，但 MT7531 手册没有定义这些偏移**。

**我方现状**：**已守卫**。`EN7581_GSW_MUSIC_WIN_START/END = 0x6000/0x61ff`（`$M/en7581_gsw.c:108-109`），`gsw_valid_off()` 在 `:196-201` 拒绝整段；`gsw_probe_access()` 在 `:2928-2932` 双重拒绝（即使 `block_music_win=0`）。

**Boot #34 已实测**：`unicast-fdb print` 触发 10 条 `music-window reg 0x6020 rejected`（`board18_wp12z2/20_boot34_g2/serial_window_g2.log`，时间戳 40.324704–40.386743 s），板子存活。**`0x6040` 走同一拒绝分支**（同一段）。

### 4.4 哪个 CLI 会触发

写点：`$P/0x79034.c`（dump）、`0x792e8.c`（purge）、`0x79420.c`、`0x7bd10.c`；读点：同上 + `0x798e4.c`（`0x6060` dump）、`0x79ac8.c`、`0x79ee0.c`、`0x78430.c`。

入口：

- `$P/0x63e60.c:347` → `FUN_00079034(pSVar17 + 0x488, iVar19)`（ACL 对象 dump）
- `$P/0x8c9ac.c`（set 处理器）→ `FUN_000792e8`（purge）+ `FUN_0007bd10`（load）
- `$P/0x801b4.c` → `FUN_000792e8` + `FUN_0007bd10`

**用户可见命令**：`/interface ethernet switch acl add/set/print`（Music 0x50 菜单；wp12e #1、#22 `ACL-POLICER`）。

**Boot #31 实测**：`acl add` 成功（0.16 s）、`acl print` 返回条目（`board17_wp12y/14_boot31_g6adds/music_print_acl.txt`：`0 table=ingress invert-match=no … action=forward`）。

**关键观察**：`acl print` **没有**打印 `dump`/`idx:`/`dump done` 字样（这些是 `0x79034` 的 cout 输出，`$P/0x79034.c:41/60/104`）—— 说明 **ACL 的 `print` 走的是 `0x63e60`→`0x61da4` 的 port doSet 路径，不是 `0x79034` 的 ACL 表 dump**。这与 wp12ac §6.4「`0x6040` 可达性未证实」一致。

**Boot #31 硬挂的是 `unicast-fdb print`（`0x6020`），不是 `acl print`** —— `acl print` 在硬挂前 0.16 s 成功返回，证明 `0x6040` **未被执行**（否则 `0x6040` 在 `0x6000` 段内，会与 `0x6020` 同样停摆）。

### 4.5 风险判定：**同类（H1-class），但已被现有守卫覆盖**

- **形状**：与 `0x6020` 逐位同构（§4.1）。
- **可达性**：`0x79034`/`0x792e8` 由 ACL 对象触发；官方 `.mem` 不挂 ACL 菜单（wp12e #1 IA-MUSIC），Lever B 挂载后 `acl add`/`print` 成功但**未走 `0x79034`**（§4.4）。
- **守卫覆盖**：`0x6040–0x6068` 全在 `0x6000–0x61ff` 内，`gsw_valid_off()` 已拒绝。Boot #34 已证该守卫能让 `0x6020` 路径秒返；同一分支对 `0x6040` 同样生效。
- **残余风险**：**零**（在 `block_music_win` 默认 on 的前提下）。唯一风险是 `block_music_win=0`（Boot #34 G4 已证这会恢复裸下发 → 看门狗复位）。**这正是 Boot #34 遗留项①「`block_music_win` 为 0644 可写，误写 0 会恢复裸下发」** —— 本波建议改为 `0444` 或 init 锁定。

### 4.6 需要的守卫

**已存在**（`0x6000–0x61ff`）。**无需新增**。

**建议加固**：把 `block_music_win` 的权限从 `0644` 改为 `0444`（`$M/en7581_gsw.c:125`），并在 `en7581_gsw_init()` 里对 `block_music_win=0` 打印 `pr_warn` 记录（当前只在 `gsw_probe_access` 里警告，ioctl 路径无警告，`$M/en7581_gsw.c:2923-2932` 只覆盖探针）。

---

## 5. 全量寄存器普查（官方 `net` 到底碰哪些地址）

### 5.1 方法与结果（可复现）

用括号配平解析器 `/tmp/census3.py` 扫描 `$P/*.c`（7,669 文件），提取：

- `FUN_000603d4(handle, REG, …)` → **写**（0x89F9）
- `FUN_00060384(handle, REG)` → **读**（0x89F8）
- `FUN_00060418` / `0x6047c` → **批量写**（0x89F9）
- 第二实参为字面量 → 直接收集；为表达式 → 归入「计算访问」并人工解析基址。

**结果**：**87 个写常量、63 个读常量、116 个计算写、56 个计算读**。

写常量全集（去重，`0x` 十六进制）：

```
0x40 0x44 0x50 0x54 0x58 0x80 0x84 0x88 0x8c
0x400 0x404 0x408 0x40c 0x410 0x414
0x500 0x501
0x600 0x604 0x608 0x60c 0x610 0x614
0x13c2
0x2020 0x2024 0x2028 0x202c 0x2030
0x3000 0x3004 0x3010 0x3020 0x3024 0x3030 0x3034 0x3040 0x3044 0x3048
0x3060 0x3064
0x3080 0x3088 0x308c 0x3090 0x3094 0x3098 0x309c
0x4030 0x4034 0x4038 0x403c
0x4050 0x4054 0x4058 0x4060 0x4064 0x4068 0x406c 0x4070 0x4074
0x6004 0x6020 0x6024 0x6028 0x602c
0x6040 0x6044 0x6048 0x604c 0x6050 0x6060 0x6064 0x6068
0x6100 0x6104 0x6110 0x6140 0x6150 0x6154 0x6158 0x615c
0x17000070 0x17000074
0x1c000404 0x1c000408 0x1c00040c
```

读常量全集：

```
0x40 0x44 0x50 0x54 0x58 0x80 0x84 0x88 0x8c
0x400 0x502
0x600 0x604 0x608 0x60c 0x610 0x614
0x1300
0x3000 0x3004 0x3010 0x3020 0x3024 0x3030 0x3034 0x3040 0x3044 0x3048
0x3080
0x4030 0x4034 0x4038 0x403c
0x4050 0x4054 0x4058 0x4060 0x4064 0x4068 0x406c 0x4070 0x4074
0x6004 0x6020 0x6024 0x6028 0x602c
0x6040 0x6044 0x6048 0x604c 0x6050 0x6060 0x6064 0x6068
0x6100 0x6104 0x6110 0x6140 0x6150 0x6154 0x6158 0x615c
```

**与 wp12af §11 的差异（wp12af 的普查不完整且口径有误）**：

| 项 | wp12af §11.1 | 本波 | 差异原因 |
|---|---|---|---|
| 写常量数 | 92 | 87 | wp12af 把 `FUN_000603d4` 的**第三实参（值）** 也当成了寄存器（`0x8000/0x8001/0x8004/0x8005/0x8800/0x9800/0x9fff/0xa008` 等出现在其列表里，但这些是**命令字值**不是寄存器地址）；本波只取**第二实参** |
| 漏项 | 无 `0x2020–0x2030`、`0x4050/54/58/6c`、`0x6004`、`0x6100–0x615c`、`0x500/501/502`、`0x1300/13c2` | 全部收录 | wp12af 只扫了「C17–C25 相关」子集 |
| 分级 | 无 | 有（§5.3） | 本波按「是否在已守卫段 / 是否 RM 有定义 / 是否我方在用」三分 |

### 5.2 计算访问（表达式第二实参）的基址归类

`/tmp/census3.py` 的 116 个计算写与 56 个计算读中，按基址归类：

| 基址族 | 代表表达式 | 落点 | 文件 |
|---|---|---|---|
| `0x1c0004xx` | `iVar6 + 0x200000` | 超 `0x7ffc` | `0x17bf88.c:32-46` |
| `0x17000070` | `0x17000074` / `0x17000070` | 超 `0x7ffc` | `0x1746b8.c:16-17` |
| `(p + 0x210..0x880) * 0x10` | `(*(int *)(param_1 + 0x24) + 0x210) * 0x10` = `0x2100..0x8800` | 部分落 `0x6000` 段（已守卫） | `0x6f400.c:131-264` |
| `(p + 0x2a000) * 0x10` | `0x2a0000+` | 超 `0x7ffc` | `0x708d0.c:637`、`0x6ea3c.c:52` |
| `(p + 0xc80) * 4` | `0xc800+` | 超 `0x7ffc` | `0x708d0.c:737`、`0x6ea3c.c:48` |
| `(p + 0x11000) * 0x10` | `0x110000+` | 超 `0x7ffc` | `0x7a1cc.c:27`、`0x7a25c.c:21` |
| `(p + 0x9000) * 0x10` | `0x90000+` | 超 `0x7ffc` | `0x80f68.c:22` |
| `(p + 0x3400..0x34a0) * 4` | `0xd000..0xd280` | 超 `0x7ffc` | `0x81064.c:22-23`、`0x810dc.c:28-30` |
| `(p + 0x14000/0x14200) * 0x10` | `0x140000+` | 超 `0x7ffc` | `0x6f400.c:241-258`、`0x82d48.c:22` |
| `uVar14 * 0x10 + 0x6800` | `0x6800..` | 部分落 `0x6000` 段（已守卫） | `0x83d1c.c:80`、`0x840d0.c:41` |
| `iVar4 * 0x10 + 0x90000` | `0x90000+` | 超 `0x7ffc` | `0x84598.c:42` |
| `iVar2 * 0x10 + 0x110000` | `0x110000+` | 超 `0x7ffc` | `0x7a088.c:43`、`0x7867c.c:35` |
| `(param_3 + 0x9000) * 0x10` | `0x90000+` | 超 `0x7ffc` | `0x80f68.c:22` |
| `(p + 0x810) * 0x10` | `0x8100..0x8160` | **落在 `0x6000` 段外、`0x7ffc` 内**（`0x8160 > 0x7ffc`，实际超出） | `0x7d734.c:20-41` |
| `uVar1 \| 0x58400..0x58c0c`、`iVar8 << 5 \| 0x5881c` | `0x58400–0x58c1c` | 在 `0x0000–0x5fff` 内 | `0x903f8.c:38-47`、`0x9474c.c:63-330` |

**结论**：绝大多数计算访问的基址**超出 `EN7581_GSW_REG_MAX = 0x7ffc`**，被 `gsw_valid_off()` 的 `off <= 0x7ffc` **自然拒绝**（`$M/en7581_gsw.c:208`）。**唯一真正落在可访问窗口内的计算族是 `0x58400–0x58c1c` 与 `0x6800–0x8800` 段** —— 前者在 `0x0000–0x5fff`（**未守卫**），后者部分在 `0x6000` 段（已守卫）。

### 5.3 分级表（写 + 读合并，按段）

**图例**：🟥 = 已守卫（`0x6000–0x61ff`）；🟩 = 安全（RM 有定义 / 我方已在用且板上验证 / 超 `0x7ffc` 自然拒绝）；🟨 = **不守卫且未验证（本波 actionable 清单）**。

| 段 | 地址 | RM 定义 | 我方 | 分级 |
|---|---|---|---|---|
| ARL | `0x40 0x44 0x50 0x54 0x58 0x80 0x84 0x88 0x8c 0x90 0x94 0x98` | ✔ §2.7.1 p.22 | ✔ VLAN/ATU 已在用 | 🟩 |
| ARL | `0x400 0x404 0x408 0x40c 0x410 0x414` | ✘ 零命中 | ✘ | 🟨 **（§5.4-A）** |
| ARL | `0x500 0x501 0x502` | ✘ 零命中（`00000501` 只在 p.712 的 QPHY 值出现） | ✘ | 🟨 **（§5.4-B）** |
| ATU/VLAN（S16 族） | `0x600 0x604 0x608 0x60c 0x610 0x614` | ✘ **RM 零命中**（MT7531 的 ATU 寄存器是 `0x74/0x78/0x7c/0x80/0x84/0x88/0x8c`，见 `mt753x_regs.h` `ATA1/ATA2/ATWD/ATC/TSRA1/TSRA2/ATRD`；`0x600–0x614` 属 **S16/S17 家族**，MT7531 手册不收录） | ✘ 我方不用；**但 Boot #31 `host print` 实测走 `0x600–0x60c` 成功** | 🟩 **（板上实证：可读可写、不挂）** |
| Scheduler | `0x1300`（读）/`0x13c2`（写） | `0x1300` = `MMSCR0_Q0P3`（RM p.180 表 / p.248 逐位，`Max-Min Scheduler Control Register 0 of Queue 0/Port 3`）；`0x13c2` **RM 零命中** | ✘ | 🟨 **（§5.4-C）** |
| 每端口 ARL | `0x2020 0x2024 0x2028 0x202c 0x2030` | ✔ `P0_STAG01/STAG23/STAG45/STAG67/BSR_EXT1`（RM p.65 表；注：手册此表的地址列与名称列有错位，按顺序对齐为 `0x2020/24/28/2c/30`） | ✘（我方只有 `0x2000/04/0c/10/14`） | 🟨 **（§5.4-D）** |
| MAC | `0x3000 0x3004 0x3010 0x3020 0x3024 0x3030 0x3034 0x3040 0x3044 0x3048` | ✔ §5.3.1 p.407（`PMCR/PMEEECR/PINT_EN/P0_WOL/P0_PFC_*`） | ✔ PMCR/PMSR/DBG_CNT 在用 | 🟩（`0x3020–0x3048` 我方不用但 RM 有定义） |
| MAC | `0x3060 0x3064` | ✘ 零命中（MAC 块 `0x3050–0x30AF` 空洞） | ✘ | 🟨 **（§5.4-E）** |
| MAC | `0x3080 0x3088 0x308c 0x3090 0x3094 0x3098 0x309c` | ✘ 零命中（空洞） | ✘ | 🟨 **（A 案，§5.4-F）** |
| MIB | `0x4000` | ✔ `TDPC_P0` RO p.506 | ✔ C3 读 | 🟩 |
| MIB | `0x4030 0x4034 0x4038 0x403c` | ✔ RO 计数器 p.524–526 | ✔ C3 读（`0x4030` = port0 TL64PC） | 🟨 **仅写危险**（B 案，§5.4-G） |
| MIB | `0x4050 0x4054 0x4058 0x406c` | ✘ 零命中 | ✘ | 🟨 **（§5.4-H）** |
| MIB | `0x4060 0x4064 0x4068` | ✔ `RDPC/RFPC/RUPC` RO p.507 | ✔ C3 读（`0x60/0x64/0x68` = `0x4060/64/68`） | 🟩（读）/ 🟨（写，`0x4060` 是 `net` 的命令窗） |
| MIB | `0x4070 0x4074` | ✘ 零命中（RM p.507 的 `RMPC_P0` 是 `0x406C`） | ✘ | 🟨 **（§5.4-I）** |
| MIB | `0x4fe0` | ✔ `MIBCCR` p.704 | ✔ `en7581_gsw_mib_reset()` 写 | 🟩 |
| Port 6 SGMII | `0x6004 0x6020 0x6024 0x6028 0x602c 0x6040 0x6044 0x6048 0x604c 0x6050 0x6060 0x6064 0x6068 0x6100 0x6104 0x6110 0x6140 0x6150 0x6154 0x6158 0x615c` | RM 只给「Port 6 SGMII」块名（p.6），无逐寄存器表 | ✘ | 🟥 **已守卫** |
| 高端 | `0x58400–0x58c1c`（计算） | 超出 `0x7ffc` | ✘ | 🟩 **被 `off <= 0x7ffc` 自然拒绝** |
| 高端 | `0x17000070 0x17000074 0x1c000404 0x1c000408 0x1c00040c` | 超出 `0x7ffc` | ✘ | 🟩 **自然拒绝** |

### 5.4 UNGUARDED AND UNVERIFIED 清单（actionable）

以下是**官方 `net` 会写、当前守卫不覆盖、且没有任何 EN7581 存在性证据**的段。每一段都是「一条 CLI 命令 / 一个定时器回调就可能挂板」的候选。

| # | 段 | `net` 写点（file:line） | 触发面 | 建议守卫 |
|---|---|---|---|---|
| **A** | `0x400–0x414`（ARL 块内的「表 0」命令窗） | `$P/0x8efb0.c:19-25`（`0x404/408/40c/410/414` 数据 + `0x400` 命令 `0x80000000` + 1000 次轮询 `:26-31`）；调用者 `$P/0x90574.c:55-56` → `0x90690/0x90868/0x909ac/0x90ad0` | `/interface ethernet switch` 的 **MAC 表 / 静态 FDB / 保留地址**（`0x90574` 是 MAC 表写入口） | **整段拒绝写**（`0x400–0x417`） |
| **B** | `0x500/0x501/0x502` | `$P/0x67fa8.c:77-79`（`0x500` 命令 `0xc` + `0x502` 读）、`$P/0x6a430.c:160-167`（`0x501` + `0x500=0x34` + `0x502` 读） | **FDB 转储 variant 0xf/0x29/0x16 专属**（`0x6a430` 的 variant 门）；variant 39 走 `0x600` 段 | **不守卫**（variant 39 不可达；`0x67fa8` 的 variant 门是 4/5/6/8，不含 39） |
| **C** | `0x1300`（读）/`0x13c2`（写） | `$P/0x3dc28.c:86-87`（`0x13c2=0x249` + 读 `0x1300` 比较 `0x6367`） | `/interface ethernet switch` 的 **MAC 表 hash/seed** 校验（`0x3dc28` 是 `0x4dd0xx` 状态机的一支） | **拒绝 `0x13c2` 写**（`0x1300` 是 `MMSCR0_Q0P3` RM p.248，读安全；`0x13c2` 无 RM 定义） |
| **D** | `0x2020–0x2030` | `$P/0x61da4.c:270-274`（5 个**直接写**，无读改写） | **`/interface ethernet switch port set`**（port doSet）。`0x63e60:229` **每 100 ms 无条件调用** `0x61da4`；但内部写寄存器块由 **能力位 4**（`FUN_000481e0(param_3+0x28,4)`，`$P/0x61da4.c:111-112`）开关：位=0 时直接跳 `LAB_00061f24` 不碰寄存器。本板 `switch1 MediaTek-MT7531AE` 已实例化，该位极可能为 1 | **整段拒绝写**（`0x2020–0x2033`） |
| **E** | `0x3060/0x3064` | `$P/0x71f04.c:44-45`（`0x3064=0xf` + `0x3060=0x3c`） | ACL 装载（S17 链，variant 39 不可达） | **整段拒绝写**（`0x3060–0x3067`），或与 A 合并成 `0x3060–0x309f` |
| **F** | `0x3080–0x309c` | `$P/0x6de58.c:22`、`$P/0x6de90.c:25-33` | ACL/队列表装载（S17 链） | **A 案**：拒绝 `0x3080–0x309f` |
| **G** | `0x4030–0x403c`（**仅写**） | `$P/0x7a9c4.c:23-26`、`$P/0x7a8cc.c:28-31`、`$P/0x7a69c.c:33/73`、`$P/0x7ab24.c:32`、`$P/0x7ad90.c:23`、`$P/0x7b960.c:52` | QoS/shaper/policer 对象（`0x63e60:393/404` 定时器） | **B 案**：只拒绝写 `0x4030–0x403f`，读放行（保 C3 MIB） |
| **H** | `0x4050/0x4054/0x4058/0x406c` | `$P/0x61da4.c:240-256`（读改写）、`$P/0x78430.c:34`（`0x4060` 命令）、`$P/0x79cc8.c:32`（`0x4060` dump） | **`/interface ethernet switch port set`**（port doSet，同 D 案的能力位 4 门） | **拒绝写 `0x4050–0x405f`、`0x406c–0x406f`**；`0x4060–0x4068` 只拒绝写 |
| **I** | `0x4070/0x4074` | `$P/0x7ab24.c:32/60`、`$P/0x7ad90.c:23` | QoS 表（`0x63e60:404` 定时器） | **拒绝写 `0x4070–0x4077`** |

### 5.5 不在清单内的（已确认安全或不可达）

- **`0x6000–0x61ff`**：已守卫（Boot #34 实测）。
- **`0x40–0x98` ARL 表**：RM 有定义，我方已在用（VLAN/ATU），Boot #10/#31 实测。
- **`0x3000–0x3048`**：RM 有定义，我方 PMCR/PMSR/DBG_CNT 在用；`0x3020–0x3048`（WOL/PFC）我方不用但 RM 有定义（读安全、写语义明确）。
- **`0x600–0x614`**：RM 零命中（S16/S17 族），但 **Boot #31 `host print` 实测走 `0x600–0x60c` 成功**——属「未定义但实测不挂」，不列入 UNGUARDED（仅留记）。
- **`0x4fe0`**：MIB CCR，我方在用。
- **`0x17000070`/`0x1c0004xx`/`0x58400–0x58c1c`/`0x90000+`/`0x110000+`**：超出 `0x7ffc`，被 `gsw_valid_off` 自然拒绝（`$M/en7581_gsw.c:208`）。

---

## 6. 总表：官方 `net` 写过的全部段 × 守卫状态

| 段 | 代表地址 | 守卫 | 验证 | 状态 |
|---|---|---|---|---|
| ARL 表 | `0x40–0x98` | 无（放行） | RM ✔ + 板上 ✔ | **SAFE** |
| ARL 表 0 命令窗 | `0x400–0x414` | **无** | **无** | **UNGUARDED & UNVERIFIED** |
| ARL 表 variant 族 | `0x500/501/502` | 无 | variant 39 不可达 | **N/A（variant 门）** |
| ATU/VLAN（S16 族，RM 无定义） | `0x600–0x614` | 无 | **板上 ✔**（Boot #31 `host print`） | **SAFE（实测）** |
| Scheduler | `0x1300/13c2` | 无 | 无 | **UNGUARDED & UNVERIFIED** |
| 每端口 ARL | `0x2020–0x2030` | **无** | **无** | **UNGUARDED & UNVERIFIED** |
| MAC 端口 | `0x3000–0x3048` | 无 | RM ✔ + 板上 ✔ | **SAFE** |
| MAC 空洞 | `0x3060/0x3064` | **无** | **无** | **UNGUARDED & UNVERIFIED** |
| MAC 空洞 | `0x3080–0x309c` | **无** | **无** | **UNGUARDED & UNVERIFIED（A 案）** |
| MIB port0 | `0x4000` | 无 | RM ✔ + 板上 ✔ | **SAFE** |
| MIB port0 | `0x4030–0x403c` | **无（写）** | RM ✔（RO 计数器）+ 我方读 | **UNGUARDED（仅写危险，B 案）** |
| MIB 空洞 | `0x4050–0x4058` | **无** | **无** | **UNGUARDED & UNVERIFIED** |
| MIB RX | `0x4060–0x4068` | **无（写）** | RM ✔ + 我方读 | **UNGUARDED（仅写危险）** |
| MIB 空洞 | `0x406c/0x4070/0x4074` | **无** | **无** | **UNGUARDED & UNVERIFIED** |
| MIB CCR | `0x4fe0` | 无 | 板上 ✔ | **SAFE** |
| Port 6 SGMII | `0x6004/0x6020–0x6068/0x6100–0x615c` | **✔ 0x6000–0x61ff** | Boot #34 ✔ | **GUARDED** |
| 高端 | `0x17000070/0x1c0004xx/0x58400–0x58c1c` | ✔（`<=0x7ffc`） | 自然拒绝 | **SAFE** |

---

## 7. 建议的最小守卫集（按优先级）

**P0（立刻，下一次上板前）**：

1. **A 案**：`0x3080–0x309f` 拒绝（新参数 `block_aclq_win`，默认 on，`0444`）。
2. **D 案**：`0x2020–0x2033` 拒绝写。`0x61da4` 由 `0x63e60:229` **每 100 ms 无条件调用**，内部写寄存器块仅由能力位 4 开关（`$P/0x61da4.c:111-112`）；本板 `switch1 MediaTek-MT7531AE` 已实例化，该位极可能为 1——**在所有 UNGUARDED 段中可达性最高**。
3. **`block_music_win` 改 `0444`**（Boot #34 遗留①）。

**P1（下一波）**：

4. **B 案**：`0x4030–0x403f` **只拒绝写**（保 C3 MIB 读）。
5. **H 案**：`0x4050–0x405f`、`0x406c–0x406f` 拒绝写；`0x4060–0x4068` 只拒绝写（保 C3 MIB 读）。
6. **I 案**：`0x4070–0x4077` 拒绝写。

**P2（观察）**：

7. **A' 案扩展**：`0x400–0x417`（ARL 表 0 命令窗）拒绝写。
8. **C/E 案**：`0x13c2`、`0x3060–0x3067` 拒绝写（S17 链，当前不可达，但成本极低）。

**不推荐**：整段拒绝 `0x4000–0x40ff`（会误伤 C3 的 41 个 MIB 计数器 + `ethtool -S`）。

---

## 8. 与既有文档的关系

- **wp12z §1.4**：`0x6020` 的 push/poll/read/re-arm 形状 —— 本波逐指令复核，A/B/C 三案同构。
- **wp12ac §4.4**：`0x600`/`0x6020`/`0x6040` 的协议同构 —— 本波**确认**，并补上 A 案（`0x3080`）。
- **wp12ac §6.4**：`0x4030`/`0x3080`/`0x6040` 的可达性补正 —— 本波**修正**：`0x3080` 的 `0x71f04` 在 variant 39 有**零静态调用者**（`grep -cE "bl\s+71f04" /tmp/net.dis` → 0），比 wp12ac 的「可达性未证实」更强：**S17 链在 variant 39 不构造**。
- **wp12af §11**：92 常量普查 —— 本波**修正**为 87 写 + 63 读，并指出 wp12af 把「值」当「寄存器」、漏了 `0x2020–0x2030` / `0x4050–0x4074` / `0x6004` / `0x6100–0x615c` / `0x500/501/502`。
- **wp12ag**：`0x6000–0x61ff` 扩段 —— 本波**确认**该扩段覆盖 C 案全部地址；**Boot #34 实测**证据在 `board18_wp12z2/20_boot34_g2/serial_window_g2.log`。
- **wp12ah §4.1/§4.2**：C10（`0x4030`）与 C9（`0x3080`）的探针计划 —— 本波**升级**：C10 的「疑不可行」判定**成立**（RM p.524 明写 `0x4030` 是 RO 计数器）；C9 的「第二风险」**降级**为「同类但 variant 39 不可达」。
- **wp12aj**：生产树基线 —— 本波读的是 `$M=en7581_fp_merge`，与 `$R/en7581_fp`（生产树）的守卫代码逐字一致（`grep -n "MUSIC_WIN\|block_music_win" $R/en7581_fp/en7581_gsw.c` 输出 108/109/124/125/196-198 与 `$M` 同）。
- **wp12w §2.4**：Music handler 无条件注册 / Lever B 18/18 菜单 —— 本波引用其 `shaper add`/`ingress-port-policer add` 结果作为 B 案的 CLI 触发面。

---

## 9. 自检

- [x] 每个结论都有 `file:line` 或 RM 页码。
- [x] 未修改任何既有文件（本文件为新建）。
- [x] 未构建、未上板、零 git。
- [x] A/B/C 三案均给出：伪代码摘录、轮询有界性、RM 页码、触发 CLI、风险判定、守卫建议。
- [x] 全量普查给出可复现方法（`/tmp/census3.py`）与分级表。
- [x] UNGUARDED AND UNVERIFIED 清单（§5.4）是本波 actionable 输出。

---

## 10. 证据文件清单

| 文件 | 内容 |
|---|---|
| `$P/0x6de58.c` | A 案单条命令 + 1000 轮询 |
| `$P/0x6de90.c` | A 案 6 参数命令 |
| `$P/0x6ea3c.c` | A 案 dump（`0x3080` 读 + 索引单调） |
| `$P/0x71f04.c` | A 案 ACL 装载（S17 vtable[0]） |
| `$P/0x7a9c4.c` / `0x7a8cc.c` / `0x7a69c.c` | B 案 purge/load/dump |
| `$P/0x79034.c` / `0x792e8.c` / `0x79420.c` / `0x7bd10.c` | C 案 dump/purge/sync/load |
| `$P/0x61da4.c` | D/H 案 port doSet（`0x2020–0x2030`、`0x4050–0x406c`、`0x6004`、`0x6100–0x615c`） |
| `$P/0x8efb0.c` / `0x90574.c` | A'（`0x400–0x414`）MAC 表命令窗 |
| `$P/0x927ec.c` | Ops 工厂（`0x67f7c(0x27)` → `MediatekSwitchOps`） |
| `/tmp/net.dis` | `net` 全量反汇编（372,802 行） |
| `/tmp/census3.py` | 寄存器普查脚本（括号配平） |
| `$S/board18_wp12z2/20_boot34_g2/serial_window_g2.log` | Boot #34 `0x6020` 拒绝日志（10 条） |
| `$S/board17_wp12y/14_boot31_g6adds/music_print_acl.txt` | Boot #31 `acl print` 成功（未走 `0x79034`） |
| `$S/board10_gsw_matrix/wp12_board10_gsw_matrix_report.md` | MIB 线缆计数成功（`ethtool -S` 四向对称） |
| `mt7531_rm.txt` p.5/22/65/407/506-528/704/712 | RM 页码 |

哈希见同目录 `SHA256SUMS.wp12ak`。
