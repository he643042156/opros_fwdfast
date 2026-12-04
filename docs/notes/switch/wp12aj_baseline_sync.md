# WP12aj — 共享基线 `en7581_fp` 漂移修复 + 重建（交付）

- 日期：2026-12-03
- 角色：P1（完整性修复）
- 范围：**只改 `$R/en7581_fp`（共享基线）的源码与产物**；`$M=en7581_fp_merge` 全程**只读**
  （它是板级产物）；冻结模块 `switch/` 与其它工作目录零改动；官方 RouterOS 二进制零改动；
  **未上板**（板 OFF/禁碰）；零 git；无 Windows 同步
- 约定：`$R=/home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod`、
  `$S=$R/realdevice_merge/staging/wp12`、
  `$K=/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev`

---

## 0. 结论速览

| 项 | 结果 |
|---|---|
| 漂移 | **确认**：共享 `$R/en7581_fp` 停在「pristine + H1」，缺五补丁与守卫扩展 |
| 守卫宏 | 共享 `0x60ff` → **`0x61ff`**（与 `$M` 一致）；日志串亦为 `Port 6 SGMII block reg 0x%x rejected` |
| 同步方法 | 共享基线原样副本 → 顺序应用 `$S/switch/patches/merged/` 五补丁 → 与 `$M` **逐字节比对** → 才替换共享树源码 |
| 比对结果 | 21 个源文件（`*.c`/`*.h`/`Makefile`/`Kconfig`，排除 `*.mod.c`）**全部逐字节一致**；`diff -rq`（排除构建产物）**零差异** |
| 变更文件 | 恰好 5 个：`en7581_gsw.c`、`en7581_gsw.h`、`en7581_gsw_regs.h`、`en7581_fp.h`、`en7581_switch_ops.c` |
| 重建 | `make clean` + `build_backend_module.sh`，**两次构建逐字节相同（可复现）** |
| 新 ko | **sha256 `a2715681c28a05ac27f137934ce5eef5519b161e1bd198c8ef0933d901d6bfaf`，1,287,632 B** |
| 与 `7138491c…` 的关系 | **不相等（预期之内）**，差异**只在调试信息与构建路径**；见 §3.3 的完整证明 |
| `$K/Module.symvers` | 构建前后均 **`8d6da9db5ce4ff59b5532d0db282842a2d023a1846e6c8a7a08d148c90476b7f`**（夹具自证 + 手工复核） |
| 零导出 | 共享树源码 `^EXPORT_SYMBOL` = **0**；新 ko `__ksymtab` 符号 = **0** |
| 上板 | 无（板 OFF）；本波无硬件动作 |

---

## 1. 漂移事实（本波复核）

### 1.1 宏与日志串

| 位置 | 共享基线（修复前） | 合并树 `$M`（生产） |
|---|---|---|
| `EN7581_GSW_MUSIC_WIN_START` | `0x6000`（`en7581_gsw.c:100`） | `0x6000`（`en7581_gsw.c:108`） |
| `EN7581_GSW_MUSIC_WIN_END` | **`0x60ff`**（`:101`） | **`0x61ff`**（`:109`） |
| 拒绝日志 | `music-window reg 0x%x rejected` | `Port 6 SGMII block reg 0x%x rejected (absent on EN7581)` |
| C8 探针拒绝日志 | 同上（旧串） | `probe refuses Port 6 SGMII block reg 0x%x (no EN7581 backing)` |

守卫判据出现两处：`gsw_valid_off()`（`:197`）与 C8 `gsw_probe_access()`（`:2928`），两处共用同一对宏。

### 1.2 受影响的源文件（修复前 → 修复后）

| 文件 | 修复前 sha256 | 修复后 sha256 |
|---|---|---|
| `en7581_gsw.c` | `fdfeac306ad895c45243273f7025abac8e64f08bd726470b066d213bfa18c485` | `aabd5f6612cc0d84460567588b1549473f1eb4721eccd296946840842d478390` |
| `en7581_gsw.h` | `cc1eb7dd5be651ed1e137abd472eebd5a02310d938936ad64b71001704d99838` | `28adcec20c95db12335a3ee8aa76e2d34a2357c00d712458468be96cef810bbf` |
| `en7581_gsw_regs.h` | `200a3e8bf7de7db93a6f476f96cf8251fadb5012373db7128e05e873acf32827` | `d0b3ad720707b386b66e95b7676fe1dd9ac58d4b51d5a19f69a6dcd9a801d7cc` |
| `en7581_fp.h` | `2ab8905b489a424749e8a3d6df01f16f7de51875442f192a8e8e5bf4eb95f4f4` | `8d45b176f251a07ca0fb4133e940d91d96aed219b1255d0f688c88678a4b274b` |
| `en7581_switch_ops.c` | `ed3cce249f71ce2755474f1ceec67ae8a497241f1fc58d08f6f67dcca453e888` | `476284c85ab7e3e1a88342c597797cf80ff6d183155bf9f2a76c2d478eb9ffc7` |

其余 16 个源文件（`en7581_abi_check.c`、`en7581_dp.c/.h`、`en7581_dts.c`、`en7581_hw.c`、
`en7581_main.c`、`en7581_phy.c`、`en7581_qdma.c/.h`、`en7581_regs.h`、`en7581_ring.c`、
`en7581_stats.c`、`en7581_txrx.c/.h`、`Makefile`、`Kconfig`）**两树同源、未变**。

### 1.3 为什么它误导了人

共享基线是**文档代理的默认读取对象**（路径最短、名字最像「基线」）。它停在五补丁之前，
但 `$M` 才是生产树。于是「共享基线的 `0x60ff`」被当成「守卫扩展没有落地」的证据——
**事实相反**：`wp12ag` 已把守卫扩到 `0x61ff` 并随五补丁进了 `$M`，只是共享基线没跟。
本波之前共享基线的 `en7581_fp.ko`（`21435a37f0af8296b45a50d3b1a3ba270e2de464d9621ccef143a0c3b7cae2d0`）
是 2026-12-03 09:25 用**旧源码**构建的，同样过期。

---

## 2. 同步方法与验证

### 2.1 方法（不是整树 `cp`）

```sh
# 1) 原样副本（含旧产物，仅作基线）
rm -rf /tmp/wp12aj/verify && mkdir -p /tmp/wp12aj/verify
cp -a $R/en7581_fp /tmp/wp12aj/verify/tree
# 2) 顺序应用 merged 补丁栈（-p1，顺序固定）
cd /tmp/wp12aj/verify/tree
for p in wp12c8_probe_tool wp12c3_mib_counters wp12c1_port_mirror \
         wp12c2_port_rate_limit wp12c4_mdb_offload; do
    patch -p1 --forward --no-backup-if-mismatch < $S/switch/patches/merged/$p.patch
done
# 3) 与生产树逐字节比对（排除构建产物）
diff -rq --exclude='*.o' --exclude='.*.cmd' --exclude='*.ko' --exclude='*.mod' \
         --exclude='*.mod.c' --exclude='modules.order' --exclude='Module.symvers' \
         --exclude='*.cmd' /tmp/wp12aj/verify/tree $R/en7581_fp_merge
# 4) 比对零差异 → 才替换共享树源码
```

五补丁全部干净应用（**零 fuzz、零 offset、零 `.rej`/`.orig`**）。这与 `wp12merge` 波记录的
「4 处 hunk 失败」不同，原因正确：那 4 处是**补丁之间**的叠加冲突，而 `patches/merged/`
是 `wp12ag` **重建状态链后重新生成**的规范化补丁，已内含冲突解决结果。

### 2.2 逐字节比对结果

- `diff -rq`（上述排除集）：**无输出**（零差异）。
- 逐文件 `cmp`：21 个源文件 **全部相同**。
- 反向核对：`$M` 的 5 个变更文件哈希与上表「修复后」一致（`4b91122f…`/`28adcec2…`/
  `d0b3ad72…`/`8d45b176…`/`476284c8…`），即合并树自 `wp12ag` 后**未被本波之外改动**。

### 2.3 替换

只替换上述 5 个变更文件（`cp -p` 保时间戳），其余文件保持原样；`make clean` 清掉
旧产物（含旧 `en7581_fp.ko`、`en7581_fp.mod.c`、`*.o`、`.*.cmd`）。

---

## 3. 重建

### 3.1 构建

```sh
make -C $K M=$R/en7581_fp ARCH=arm64 CROSS_COMPILE=aarch64-openwrt-linux-musl- clean
bash $S/switch/tools/build_backend_module.sh -d $R/en7581_fp -n en7581_fp -w $R
```

- 工具链：OpenWrt GCC 14.4.0（`toolchain-0336f60730`），与 `$M` 同一条
- 产物：`en7581_fp.ko`，**1,287,632 B**，sha256 **`a2715681c28a05ac27f137934ce5eef5519b161e1bd198c8ef0933d901d6bfaf`**
- `modinfo` 与 `$M` 的生产 ko **逐行一致**（除 `filename:` 行）：`vermagic 6.18.60 SMP mod_unload aarch64`、
  `depends: switch,packet_hook,phy_helper`、`parm: block_music_win/probe_write_enable/probe_radius`
- 零导出：源码 `^EXPORT_SYMBOL` = 0；ko `__ksymtab` 符号 = 0
- 可复现：`make clean` 后原样再构建一次，两次 ko **逐字节相同**

### 3.2 `$K/Module.symvers`

构建前 `8d6da9db…76b7f`；构建后同值（harness 自证 + 手工 `sha256sum` 复核）。
夹具 `$S/evidence/wp12f_Module.symvers_k138` 亦为该值。

### 3.3 为什么新 ko ≠ `7138491c18855ca2731939b5bca763082f9505301a86b9895d7859e18fd2e380`

任务书预期「同源同编译器 → 同 ko」。实测**不相等**，且**原因已完全定位、可证明与源码无关**：

1. **尺寸差恰好 144 B**：新 ko 1,287,632 B，`$M` ko 1,287,776 B。
2. **`.debug_line_str` 是唯一尺寸不同的节**：新 `0x54fb` vs `$M` `0x558b`，差 `0x90` = **144 B**。
   其余所有节尺寸相同。
3. **原因**：内核 `.en7581_*.o.cmd` 的编译命令带
   `-fmacro-prefix-map=$K/=`，但**没有** `-fdebug-prefix-map`/`-ffile-prefix-map` 覆盖
   模块目录。因此每个编译单元的 `DW_AT_comp_dir` = **构建目录绝对路径**：
   `/…/fwdfast_kmod/en7581_fp`（28 字符）vs `/…/fwdfast_kmod/en7581_fp_merge`（34 字符），
   每处差 6 字符，**24 个编译单元 ⇒ 24 × 6 = 144 B**。
4. **等价性证明**：
   - 12 个 `.o` 全部 `objcopy --strip-debug` 后 **逐字节相同**（`SAME` × 12）。
   - 16 个**可装载节**（`A` 标志）逐一 `objcopy -O binary --only-section` 比对：
     **15 个逐字节相同**，唯一不同的是 `.note.gnu.build-id`——它是链接时对**未剥离镜像**
     的哈希，输入含上述路径，故必然不同；它不参与运行语义（仅用于 core 关联）。
   - 也就是说：**代码、数据、重定位、modinfo、符号表全部一致**，差异仅在调试信息与
     build-id。
5. **结论**：`7138491c…` 是**在 `en7581_fp_merge` 目录里构建**才得到的哈希；同一份源码
   在 `en7581_fp` 目录构建**不可能**得到它。要「哈希相等」只能把源码放进
   `en7581_fp_merge` 构建——那等于要求共享基线冒充生产树路径，**已按任务书要求停止，
   不强行凑哈希**。

> 运行等价性判据（供后续代理使用）：比较两个 ko 是否同源，**不要比整 ko sha256**；
> 用「`objcopy --strip-debug` 后逐节比对」或「`objcopy --remove-section=.note.gnu.build-id`
> 后比对」。整 ko 哈希会把构建路径算进去。

---

## 4. 新哈希清单

| 对象 | sha256 | 大小 |
|---|---|---|
| `$R/en7581_fp/en7581_fp.ko` | `a2715681c28a05ac27f137934ce5eef5519b161e1bd198c8ef0933d901d6bfaf` | 1,287,632 B |
| `$R/en7581_fp/en7581_gsw.c` | `aabd5f6612cc0d84460567588b1549473f1eb4721eccd296946840842d478390` | 102,957 B |
| `$R/en7581_fp/en7581_gsw.h` | `28adcec20c95db12335a3ee8aa76e2d34a2357c00d712458468be96cef810bbf` | 11,612 B |
| `$R/en7581_fp/en7581_gsw_regs.h` | `d0b3ad720707b386b66e95b7676fe1dd9ac58d4b51d5a19f69a6dcd9a801d7cc` | 25,100 B |
| `$R/en7581_fp/en7581_fp.h` | `8d45b176f251a07ca0fb4133e940d91d96aed219b1255d0f688c88678a4b274b` | 15,999 B |
| `$R/en7581_fp/en7581_switch_ops.c` | `476284c85ab7e3e1a88342c597797cf80ff6d183155bf9f2a76c2d478eb9ffc7` | 9,615 B |
| `$K/Module.symvers` | `8d6da9db5ce4ff59b5532d0db282842a2d023a1846e6c8a7a08d148c90476b7f` | — |

回滚件：旧共享基线 ko `21435a37f0af8296b45a50d3b1a3ba270e2de464d9621ccef143a0c3b7cae2d0`
（旧源码）与 `$M` 生产 ko `7138491c…e380` 均保持原样，未覆盖。

---

## 5. 规则（自本波起生效）

> **任何合并波（merge wave）在把补丁并入生产树 `$M` 的同一波次内，必须同步更新共享基线
> `$R/en7581_fp` 的源码并重建其 ko。** 共享基线不是「历史快照」，而是「当前生产源码状态的
> 只读镜像」；它落后 = 缺陷，因为它是最容易被后续代理当作事实来源的路径。

配套细则：

1. 同步必须走**补丁栈 + 逐字节比对**，不得整树 `cp`（避免把 `$M` 的构建产物、板级临时文件
   带进共享树）。
2. 同步后在 `$S/switch/` 落一份 `wp12XX_baseline_sync.md`，记录：漂移事实、变更文件
   pre/post 哈希、新 ko 哈希、`Module.symvers` 值。
3. **ko 哈希不可跨目录比较**（§3.3）。跨树同源判定用「去调试节后逐节比对」。
4. `$M` 仍是板级产物，**不得**为了「哈希好看」去改共享树的构建路径或反向覆盖 `$M`。

---

## 6. 证据与清理

- 临时目录：`/tmp/wp12aj/`（`pre_sync/` 旧源码快照 + `verify/tree` 补丁重建副本 +
  `strip/` 去调试比对件）。保留至本波验收；需要清理时 `rm -rf /tmp/wp12aj` 即可。
- 自检清单：`$S/switch/SHA256SUMS.wp12aj`，`sha256sum -c` 全 OK。
