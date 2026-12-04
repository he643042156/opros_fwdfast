# WP12h：initrd 重打包（pppoefp RX 修复 + slhc P1）+ FIT 重切 + Boot #15 预检

> 波次：wp12h（内核 #139 态；**本波不重建内核**）；服务器端执行；**未上板、未 git、未改 /srv/tftp（仅新增 wp12h ITB）**。
> 权威输入：`$S/pppoefp/wp12h_pppoefp_rx_notes.md`（pppoefp 新件 `a0c4493a…`）、`$S/ppp/wp12h_teardown_rea.md` §P1/§5.4/§6（slhc 处置）、`$S/kernel/wp12g_build_notes.md`（部署表与打包流程）。
> 环境：`K=/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev`；`W=/home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod`；`S=$W/realdevice_merge/staging/wp12`；`B=/home/free/xg-ros/build`；`E=$S/evidence`。

## 0. 结论速览

| 项 | 状态 | 摘要 |
|---|---|---|
| Task A initrd 重打包 | **PASS** | `109,045,208 B a0b1b211…` → `110,077,356 B 7aaec67485de07ae13954d43bfd5a8f18913037ef6001b23abc8fb7335390bfd`；条目 `1,554 → 1,565` |
| ppoefp 替换 | **PASS** | 唯一可替换 6.18.60 副本 `ros/lib/modules/6.18.60/misc/pppoefp.ko`：`85f10b1a…/72,288` → `a0c4493a…/84,416`；metadata 全保持 |
| slhc P1 | **PASS（C2 结构性路线）** | 新增 `/lib/modules/6.18.60` 标准树 5 个 `.ko` + `modules.dep`（ppp_generic→slhc 等）+ 5 个目录；`ros/lib/modules/5.6.3` 295 文件零改动 |
| 其它成员 | **PASS** | 原始 1,553 条目名称/顺序/ino/mode/uid/gid/nlink/mtime 全保持；非目标 payload 逐字节相同；295 厂商 5.6.3 与两份 `tc`（`5d74b6f2…`）不变 |
| Task B ITS/FIT | **PASS** | ITS `3803f27a…/1,186 B`（相对 wp12g 恰 2 行变化）；ITB `/srv/tftp/xg-md/xg-md-fwdfast-p0-wp12h.itb` `127,313,579 B f6783e57…`；kernel `c1a255a4…` 与 fdt `61c47d1d…` 逐字节不变 |
| Layout | **PASS** | 4 区间 6 组两两不相交；FIT 末端→fdt load 余量 `2,709,845 B`；ramdisk 末端→DRAM top `158,358,100 B` |
| /srv/tftp 保护 | **PASS** | 仅新增 wp12h.itb；396 个既有文件 sha/size/mtime 全不变；m22/wp11d/wp12b/wp12c/wp12d/wp12e/wp12f/wp12g/DTB 哈希全部核对 |
| 内核不变性 | **PASS** | 作业前后 `Image.gz c1a255a4…/17,210,151`、`Module.symvers 8d6da9db…`、mtime 完全一致（pre/post diff 为空） |
| 镜像（R-08） | **PASS（无需同步）** | `$W` 规范源 197 文件，manifest `28112d85…`；服务器与 Windows 镜像逐文件 0 missing / 0 mismatch |
| Boot #15 预检 | **已写入 §6** | B.2 会话/数据面 + 拆除插桩 + 卫生门，含探针 FAIL-LOUD 与“真实动态地址”修正 |

**一句话**：把 wp12h ppoefp RX 修复件换入 initrd（1 个替换），并按 REA §P1 以 C2 结构性方式在标准 `/lib/modules/6.18.60` 部署 slhc/ppp 依赖树与 modules.dep（6 文件 + 5 目录），用 #139 内核（不变）+ 新 initrd 重切 FIT；布局与 tftp 保护全过，Boot #15 执行单已就绪。

## 1. 纪律声明

- 全程服务器端；ssh 均带 `-F C:/Users/hwb/.ssh/config`（R-07）。
- 未上板、未接触串口/继电器/管理 CLI；未 git commit/push（R-09）；未重建内核（`$K` 只读）。
- `/srv/tftp` 唯一写入为新增 `xg-md/xg-md-fwdfast-p0-wp12h.itb`；其余文件前后快照逐文件核对（§4.4）。
- 冻结模块 `pppoefp` 的修订属 S-1 例外：官方二进制证据见 `$S/pppoefp/wp12h_pppoefp_rx_notes.md` §2–§4（`pppoefp_rx @0x100928` 分类表）；独立可回退 patch `$S/pppoefp/wp12h_pppoefp_rx.patch`（`3466c517…`）；本波仅部署其按 #139 重建的 `a0c4493a…` 件。
- R-10：本文件所有哈希均由脚本在生成时重新计算；存档见 `$E/`（清单见 §7）。

## 2. 预状态与内核不变性（#139）

| 对象 | 大小 (B) | SHA-256 | 作业后 |
|---|---:|---|---|
| `$K/.version` | — | `139` | 不变 |
| `$K/arch/arm64/boot/Image.gz` | 17,210,151 | `c1a255a483db11cccaefc6bfd278f271016e0e97fdcc23e1e88a1cd6dbe5a751` | 不变（diff 空） |
| `$K/Module.symvers` | 567,990 | `8d6da9db5ce4ff59b5532d0db282842a2d023a1846e6c8a7a08d148c90476b7f` | 不变（diff 空） |
| DTB `/srv/tftp/xg-md/xg-md-fp-p0-wp9dbg.dtb` | 24,281 | `61c47d1d795671114a56c814cfc4c75f46567ffdaf395da9b7b7a4232caa60e2` | 不变 |
| 源 initrd `initrd-fp-p0-wp12g.cpio` | 109,045,208 | `a0b1b2110c7219a2dffb60b334671eb9c81f0aca998c923e82e998b175edcf09` | 只读源 |
| 源 ITS `xg-md-fwdfast-p0-wp12g.its` | 1,186 | `d63c93476360b5564da812b1802fa6940ba2e47d6eba23065d2798b42e5ee560` | 只读源 |

- 证据：`$E/wp12h_prestate.txt`、`$E/wp12h_poststate.txt`；两者去除时间戳行后 `diff` 为空（`IDENTITY_DIFF_EMPTY`），证明 `$K` 在作业前后逐字节、mtime 均未被触碰。

## 3. Task A：initrd wp12h 重打包

### 3.1 结果

| 对象 | 大小 (B) | SHA-256 |
|---|---:|---|
| 源 `initrd-fp-p0-wp12g.cpio` | 109,045,208 | `a0b1b2110c7219a2dffb60b334671eb9c81f0aca998c923e82e998b175edcf09` |
| 新 `initrd-fp-p0-wp12h.cpio` | 110,077,356 | `7aaec67485de07ae13954d43bfd5a8f18913037ef6001b23abc8fb7335390bfd` |

- 条目 `1,554 → 1,565`（`+11` = 1 个替换 payload + 6 个新增文件 + 5 个新增目录）。
- 归档增量 `+1,032,148 B` = 目标 payload 增量 `+12,128`（84,416−72,288）+ 新增条目编码开销 `+1,020,020`（新增 payload 合计 1,018,317 + newc 头/对齐 1,703）。
- 编辑器：`$E/wp12h_patch_initrd.py`（`3d95151e…`）；独立校验器：`$E/wp12h_verify_initrd.py`；manifest：`$E/initrd-wp12h-manifest.json`；逐条 diff 证明：`$E/wp12h_member_diff.txt`。校验器输出 `RESULT: PASS`（`$E/wp12h_verify_initrd.txt`）。

### 3.2 member-manifest diff 证明（逐行）

**替换（1 条）**

```text
CHANGED ros/lib/modules/6.18.60/misc/pppoefp.ko
        old=85f10b1a9e75f8dd5d528f677f2a95cf2742e1d3d9e5044d69d2179e99b86afb/72,288
        new=a0c4493ac583ec4999a1da695a27479f13e41b14bc0c07d180c877e00289a06e/84,416
```

- 该名称在源中恰 1 份可替换 6.18.60 副本；source 另有 1 份厂商 `ros/bndl/ppp/lib/modules/5.6.3/misc/pppoefp.ko`（`8fd42be2…/9,024`）属 295 零改动范围，**未触碰**。校验器另行断言：结果中全部 6.18.60 名称含 `pppoefp.ko` 的成员（2 份：ros 树 + 标准树）均为新件 `a0c4493a…`。

**新增（11 条，6 文件 + 5 目录）**

| 类型 | initrd 路径 | SHA-256 | 大小 (B) | 来源 |
|---|---|---|---:|---|
| DIR | `lib/modules/6.18.60/kernel/drivers` | `e3b0c442…`（空） | 0 | 新建 0755 |
| DIR | `lib/modules/6.18.60/kernel/drivers/net` | `e3b0c442…` | 0 | 新建 0755 |
| DIR | `lib/modules/6.18.60/kernel/drivers/net/ppp` | `e3b0c442…` | 0 | 新建 0755 |
| FILE | `lib/modules/6.18.60/kernel/drivers/net/ppp/ppp_generic.ko` | `f3d54a6b3fdff65a0e78ac0f387fa8129de47c360863ab4841a254aa31a90207` | 555,888 | `$K/drivers/net/ppp/ppp_generic.ko` |
| FILE | `lib/modules/6.18.60/kernel/drivers/net/ppp/pppoe.ko` | `8fc1794d11d2923e89cd1ef7c2f477eec1fec0c84ed6743a625ba99601a1a01b` | 227,952 | `$K/drivers/net/ppp/pppoe.ko` |
| FILE | `lib/modules/6.18.60/kernel/drivers/net/ppp/pppox.ko` | `5a89976487376dbf03f44c24f39b395a515859aa6aa47dba89d9f182ca5e5748` | 64,960 | `$K/drivers/net/ppp/pppox.ko` |
| DIR | `lib/modules/6.18.60/kernel/drivers/net/slip` | `e3b0c442…` | 0 | 新建 0755 |
| FILE | `lib/modules/6.18.60/kernel/drivers/net/slip/slhc.ko` | `fd1f58c04f8c975d7962c809f88fd2aa96bd986975a19cd86bb8fc883df77791` | 84,736 | `$K/drivers/net/slip/slhc.ko` |
| DIR | `lib/modules/6.18.60/misc` | `e3b0c442…` | 0 | 新建 0755 |
| FILE | `lib/modules/6.18.60/misc/pppoefp.ko` | `a0c4493ac583ec4999a1da695a27479f13e41b14bc0c07d180c877e00289a06e` | 84,416 | `$W/pppoefp/pppoefp.ko` |
| FILE | `lib/modules/6.18.60/modules.dep` | `48cfe402dd891873cd4e205ea9d15a372afbb094fe847a054d160f2a990a7fff` | 365 | P1 生成（见 §3.3） |

**保持不变（证明要点）**

- 原始 1,553 条（除 TRAILER 外）名称、顺序、`ino/mode/uid/gid/nlink/mtime` 全部保持；除目标外 payload 逐字节相同；TRAILER 与尾随字节相同。
- 295 个厂商 5.6.3 `.ko`（含 `slhc.ko 48602d18…/6,536`、`pppoefp.ko 8fd42be2…/9,024`、ppp 三件套）逐字节且 metadata 不变。
- `sbin/tc`、`usr/sbin/tc` 均为 `5d74b6f2…/1,127,336`，不变。
- 归档增量逐项核对成立（见 §3.1）；提取测试：`cpio -idmu` 成功，6 个新文件/目录的可读性与哈希与表一致（`$E/wp12h_verify_initrd.txt` 与该次提取命令）。
- 说明：源归档本身存在重复 `ino` 值（RouterOS newc 的历史产物，`ino` 仅信息性）；校验器要求“新增条目的 ino 唯一且大于源最大值”，已满足。

### 3.3 slhc P1 实施记录（REA 引用）

**问题（REA `wp12h_teardown_rea.md` §6.1–§6.3；证据 08/09）**

- initrd 中恰有两份 `slhc.ko`：厂商 `ros/lib/modules/5.6.3/kernel/drivers/net/slip/slhc.ko`（`48602d18…/6,536`，`.gnu.linkonce.this_module`=**0x300**，vermagic 5.6.3）与 6.18.60 `ros/lib/modules/6.18.60/kernel/drivers/net/slip/slhc.ko`（`fd1f58c0…/84,736`，section=**0x4c0**，vermagic 6.18.60）。
- 内核 `module/main.c` 的 `elf_validity_cache_index_mod()`（2084 行）先于 `check_modinfo()` 的 vermagic 比较（2594/2610）；section 尺寸不符时打印 2111 行同款 `module slhc: .gnu.linkonce.this_module section size must match …` 并 `-ENOEXEC`。运行内核 `sizeof(struct module)`=0x4c0。
- 依赖数据库只有 5.6.3 的 `modules.dep.{system,ppp,…}`；6.18.60 树没有 `modules.dep`，且 `/lib/modules/6.18.60` 不含 slhc；`ppp_generic.ko`（6.18.60）未定义符号含 `slhc_*`，必须先有 slhc。Boot #10/#11 的 3 次失败尝试即解析到了厂商 5.6.3 副本。
- 平台预加载机制为 bootargs `ros.insmod=<逗号分隔列表>` + `/init` 的 `compat: insmod`（`/init` 为官方 aarch64 ELF；`strings` 可见 `ros.insmod`、`compat: insmod`、`/ros%s`）；当前 bootargs 列表不含 slhc。

**处置选择（REA §5.4 P1 表 + §6.4 C1–C4）**

- C1（REA 推荐最小）要求修改 bootargs `ros.insmod`（或 `/init` 默认列表）。本波不可行：bootargs 位于 DTB `/chosen/bootargs`（本波 DTB 必须保持 `61c47d1d…` 不变，Task B 硬约束），U-Boot env 不可写（PON R2）；`/init` 为官方 ELF，禁止改二进制（PON R1/R4）。
- 因此按 §5.4 的“或”分支与 §6.4 **C2（结构性）** 实施：在 initrd 补齐 6.18.60 的 `/lib/modules/6.18.60` 模块树 + `modules.dep`（ppp_generic→slhc，pppoe→ppp_generic/pppox，pppox→ppp_generic，pppoefp→ppp_generic/pppoe），使 uname 搜索（busybox `modprobe`，`/option/bin/modprobe → /pckg/option/bin/busybox`）命中我们的副本；`ppp` 三件套与 `pppoefp` 一并部署，避免任何 ppp 模块回落 5.6.3 依赖库。
- 约束满足：未改/未删 `ros/lib/modules/5.6.3/` 下任何文件（295-zero-change）；只新增 `/lib/modules/6.18.60` 条目。

**`/lib/modules/6.18.60/modules.dep`（精确内容，`48cfe402…`/365 B）**

```text
kernel/drivers/net/ppp/ppp_generic.ko: kernel/drivers/net/slip/slhc.ko
kernel/drivers/net/ppp/pppoe.ko: kernel/drivers/net/ppp/ppp_generic.ko kernel/drivers/net/ppp/pppox.ko
kernel/drivers/net/ppp/pppox.ko: kernel/drivers/net/ppp/ppp_generic.ko
kernel/drivers/net/slip/slhc.ko:
misc/pppoefp.ko: kernel/drivers/net/ppp/ppp_generic.ko kernel/drivers/net/ppp/pppoe.ko
```

- 采用 depmod 标准相对路径语法（与 busybox depmod/modprobe 的 `/lib/modules/$(uname -r)/modules.dep` 约定一致）。依赖项均为同树内可解析路径（校验器逐项断言）。
- `pppoefp.ko` 的 modinfo `depends=packet_hook,ppp_generic,pppoe`；厂商 `modules.dep.ppp` 原行还含 `packet_hook`。本树 dep 行只列 `ppp_generic pppoe`：`packet_hook` 由启动预加载列表（`ros.insmod=/packet_hook.ko,…`）先行载入且不在 6.18.60 `/lib/modules` 树内，避免引用不存在的树内文件；运行时行为不变（pppoefp 依赖在 modprobe 时已 Live）。
- 预期效果：ppp 守护进程触发 ppp 模块加载时，slhc 由 6.18.60 副本解析（或已由 `modprobe slhc` 先行加载），不再尝试厂商 0x300 副本 → 冷启动 dmesg 0 条 section-size 告警；`lsmod` 中 `slhc` 的 `Used by` 为 `ppp_generic`。
- 残余不确定（R-10 标注）：moduler/modprobed 内部是否读取无后缀 `modules.dep` 未能上次观测证实（其字符串含 `/lib/modules/`、`modules.dep.`）；本波按任务规格与 REA C2 采用标准 `modules.dep` + 标准树。Boot #15 以“0 告警 + slhc 由 6.18.60 载入 + ppp 不回退”作为判据；若仍未命中，回滚方案为删除本组新增条目（不改 5.6.3），再按新一轮 REA 决定（C1 预加载需板级 bootargs 改动，须用户授权）。

## 4. Task B：ITS / FIT / tftp

### 4.1 ITS

| 对象 | 大小 (B) | SHA-256 |
|---|---:|---|
| `$B/xg-md-fwdfast-p0-wp12h.its` | 1,186 | `3803f27a34a829c220a6acb71bc3a32592170cbba1189c260a82a131105e0d67` |

- 相对 wp12g ITS **恰 2 行变化**（`$E/wp12h_its.diff`）：

```diff
-    description = "xg-md-fwdfast-p0-wp12g";
+    description = "xg-md-fwdfast-p0-wp12h";
-            data = /incbin/("/home/free/xg-ros/build/initrd-fp-p0-wp12g.cpio");
+            data = /incbin/("/home/free/xg-ros/build/initrd-fp-p0-wp12h.cpio");
```

- kernel `data` 路径不变（`$K/arch/arm64/boot/Image.gz`，`load=entry=0x82000000`）；fdt 仍为 `/srv/tftp/xg-md/xg-md-fp-p0-wp9dbg.dtb`，`load=0x8FC00000`；ramdisk `load=0x90000000`。

### 4.2 ITB 与成员

| 对象 | 大小 (B) | SHA-256 |
|---|---:|---|
| `/srv/tftp/xg-md/xg-md-fwdfast-p0-wp12h.itb` | 127,313,579 | `f6783e57276c84e9cbfb5e60661e94c2e640322e9365757f52849155f41e122f` |

- `mkimage -l` 与 `dumpimage -l` 输出一致（`$E/wp12h_mkimage_l.txt` / `$E/wp12h_dumpimage_l.txt`）。
- FIT 成员（`$E/wp12h_fit_member_hashes.txt`；与 wp12g 对比 `$E/wp12h_fit_compare_wp12g.txt`）：

| 成员 | 大小 (B) | SHA-256 | 与 wp12g | load / entry |
|---|---:|---|---|---|
| kernel | 17,210,151 | `c1a255a483db11cccaefc6bfd278f271016e0e97fdcc23e1e88a1cd6dbe5a751` | **MATCH**（#139 不变） | 0x82000000 / 0x82000000，gzip |
| fdt | 24,281 | `61c47d1d795671114a56c814cfc4c75f46567ffdaf395da9b7b7a4232caa60e2` | **MATCH**（DTB 不变） | 0x8FC00000 |
| ramdisk | 110,077,356 | `7aaec67485de07ae13954d43bfd5a8f18913037ef6001b23abc8fb7335390bfd` | DIFF（预期 = 新 initrd） | 0x90000000 |

### 4.3 Layout（6 组区间）与余量

完整输出：`$E/wp12h_layout_check.txt`（`RESULT: PASS`；脚本 `$E/wp12h_layout_check.py`，对 Image/Image.gz/DTB/initrd 实际尺寸先断言后计算）。

```text
DRAM: [0x80000000, 0xA0000000) 512 MiB
region         start      end(excl)  size
FIT src   0x88000000 0x8F96A6AB 127,313,579
kernel    0x82000000 0x84822808  42,084,360
fdt       0x8FC00000 0x8FC05ED9      24,281
ramdisk   0x90000000 0x968FA5AC 110,077,356
6 组两两检查：全部 OK（不相交）
FIT 源末端 -> fdt load      : 2,709,845 B (0x00295955)
fdt 末端   -> ramdisk load  : 4,170,023 B (0x003FA127)
ramdisk 末端 -> DRAM top    : 158,358,100 B (0x09705A54)
kernel 末端 -> FIT 源起点   : 58,578,936 B (0x037DD7F8)
补充：gzip 内核成员落点 0x83069B27 < FIT base 0x88000000（余量 0x04F964D9）
```

- 相比 wp12g：ITB `+1,032,148 B`（126,281,431→127,313,579），FIT 末端→fdt 余量由 3,741,993 降至 2,709,845（仍 > 2.5 MiB）；其余区间余量不变或按 initrd 增量同步变化。

### 4.4 `/srv/tftp` 保护

前后快照：`$E/wp12h_tftp_before_raw.txt` / `$E/wp12h_tftp_after_raw.txt`；比较器 `$E/wp12h_tftp_protect_check.py`，输出 `$E/wp12h_tftp_protection.txt`（`RESULT: PASS`）：

- 唯一新增：`/srv/tftp/xg-md/xg-md-fwdfast-p0-wp12h.itb`（`f6783e57…`）；无删除；396 个既有文件 sha/size/mtime 全部不变。
- 受保护件核对：

| 文件 | SHA-256 |
|---|---|
| `/srv/tftp/m22.itb` | `a7e1c6172689252bac7a760fca24beda87fb88b495367038d2bb0ad8dceea3aa` |
| `xg-md/xg-md-fwdfast-p0-wp11d.itb` | `0e1cf3a411c3ba14b2249429d77b87c803f63f4e057b64615eca719dce36d428` |
| `xg-md/xg-md-fwdfast-p0-wp12b.itb` | `9aa6a8aada7547a53f39c604d8208c80d0d5f508cefb3d7eccf2ba80dc78a66e` |
| `xg-md/xg-md-fwdfast-p0-wp12c.itb` | `35d00cd3f7f9d49664cb40ceb878d46b333df3fb60c4e4c16c0d9c43192685cb` |
| `xg-md/xg-md-fwdfast-p0-wp12d.itb` | `d7ccdb9fd59b0192d9d954456e8aadf1f027643e3b6dd32ec45065a6205f5fa0` |
| `xg-md/xg-md-fwdfast-p0-wp12e.itb` | `9181f559b408355ec7c63178e4acac1b11cd7ae8d2b7079022ef522a936a24b4` |
| `xg-md/xg-md-fwdfast-p0-wp12f.itb` | `61939a7edb54fe568dcff95730070ba5f6a726114646cbb42178dc205406a043` |
| `xg-md/xg-md-fwdfast-p0-wp12g.itb` | `0c21bcd5242eca3041618d6ba9bc8ceb9e7eef09c8c32c33b946b6a9db657f58` |
| `xg-md/xg-md-fp-p0-wp9dbg.dtb` | `61c47d1d795671114a56c814cfc4c75f46567ffdaf395da9b7b7a4232caa60e2` |

## 5. wp12h 部署身份表

### 5.1 波次身份

| 项 | 值 | 相对 wp12g |
|---|---|---|
| 内核 | #139 `Image.gz c1a255a4…/17,210,151`；`Module.symvers 8d6da9db…` | **不变** |
| initrd | `7aaec674…/110,077,356`（1,565 条目） | 新件 |
| ITS | `3803f27a…/1,186` | 新件（2 行） |
| ITB | `f6783e57…/127,313,579` | 新件 |
| DTB | `61c47d1d…/24,281` | 不变 |
| bootargs | `3844e316…`（Boot #10 报告记录，DTB 未变故不变） | 不变 |

### 5.2 payload 部署表（166 → 171，全部 6.18.60 件）

- wp12g §8 的 166 行中：**第 70 行变化**；其余 165 行不变（本波 verifier 证明原始 1,553 条逐字节相同，其中所有 6.18.60 payload 均未变）。
- 第 70 行：

| # | 组 | initrd 内路径 | wp12g SHA-256 | wp12h SHA-256 | wp12g 大小 | wp12h 大小 | 构建源 |
|---|---|---|---|---:|---:|---|
| 70 | W | `ros/lib/modules/6.18.60/misc/pppoefp.ko` | `85f10b1a…` | `a0c4493ac583ec4999a1da695a27479f13e41b14bc0c07d180c877e00289a06e` | 72,288 | 84,416 | `$W/pppoefp/pppoefp.ko` |

- 新增 payload（5 行，编号续为 167–171）：

| # | 组 | initrd 内路径 | SHA-256 | 大小 | 构建源 |
|---|---|---|---|---:|---|
| 167 | K | `lib/modules/6.18.60/kernel/drivers/net/ppp/ppp_generic.ko` | `f3d54a6b…` | 555,888 | 同路径 `$K` |
| 168 | K | `lib/modules/6.18.60/kernel/drivers/net/ppp/pppoe.ko` | `8fc1794d…` | 227,952 | 同路径 `$K` |
| 169 | K | `lib/modules/6.18.60/kernel/drivers/net/ppp/pppox.ko` | `5a899764…` | 64,960 | 同路径 `$K` |
| 170 | K | `lib/modules/6.18.60/kernel/drivers/net/slip/slhc.ko` | `fd1f58c0…` | 84,736 | 同路径 `$K` |
| 171 | W | `lib/modules/6.18.60/misc/pppoefp.ko` | `a0c4493a…` | 84,416 | `$W/pppoefp/pppoefp.ko` |

- 非 `.ko` 新增：`lib/modules/6.18.60/modules.dep`（`48cfe402…`/365 B，P1 依赖库）；另 5 个新目录（`kernel/drivers{,/net{,/ppp,/slip}}`、`misc`）。目录与文件的 `mode` 采用既有 `/lib/modules/6.18.60` 树惯例：目录 0755、文件 0644、uid/gid 0、mtime 0。
- 判据：deployment payload 行数 `166 → 171`；新增树中两份 `pppoefp.ko`（ros 树 + 标准树）与两份 `pppoe/ppp_generic/pppox/slhc`（ros 树 + 标准树）全部为目标构建；厂商 5.6.3 家族（`pppoefp 8fd42be2`、`slhc 48602d18`、ppp 三件套）不变。

## 6. Boot #15 上板预检（板级波次执行单；本波未上板）

> R-06/S-4：单飞锁、行为级身份验证（console 真实输出/relay C0 01/通道映射）、断电 ≥30 s、RAM-only `write-sect=0`、不在管理口 `lan4` 做破坏性测试、逐次台账（`BOARD_BOOT_LEDGER.md`）与串口证据。boot 次数不设上限。
> 凭据纪律（PON R10）：peer 侧口令只来自 `/home/free/real/wp12e/ppp_test_secret.env`（600），板侧只经环境变量注入；任何 transcript/日志不得出现用户名/口令明文（交接前做 0/0/0 计数扫描）。

### 6.0 启动判据与 P1 早期门

- 串口 banner 精确串（Boot #10 串口实测，注意 `2.46.1)` 右括号）：`Linux version 6.18.60 (free@ubuntu) (aarch64-openwrt-linux-musl-gcc (OpenWrt GCC 14.4.0 toolchain-0336f60730) 14.4.0, GNU ld (GNU Binutils 2.46.1) #139 SMP Tue Dec  1 20:29:05 CST 2026`。
- `uname -r`=`6.18.60`；18/18 目标模块 Live（`/proc/modules`）；`imq: 24 devices …`；`tc -V`=`iproute2-7.3.0`；`write-sect-since-reboot=0`、`write-sect-total=0`；0 Oops/BUG/panic。
- 镜像身份：板侧 `sha256sum` 对比——
  - `ros/lib/modules/6.18.60/misc/pppoefp.ko` = `a0c4493ac583ec4999a1da695a27479f13e41b14bc0c07d180c877e00289a06e`；
  - `lib/modules/6.18.60/kernel/drivers/net/slip/slhc.ko` = `fd1f58c04f8c975d7962c809f88fd2aa96bd986975a19cd86bb8fc883df77791`；
  - `lib/modules/6.18.60/modules.dep` = `48cfe402dd891873cd4e205ea9d15a372afbb094fe847a054d160f2a990a7fff`。
- **P1 早期门（冷启动后、任何 PPP 活动前）**：`dmesg | grep -c "this_module section size"` 必须为 **0**；`dmesg | grep -c "module slhc"` 必须为 **0**。Boot #10/#11 的 3 条告警必须在本次消失。

### 6.1 (a) B.2 会话/数据面验收（本波主目标）

**peer 侧准备（kernel-mode）**

- 必须使用 `-k`（kernel-mode PPPoE；userland relay `/usr/sbin/pppoe` 在 peer 上不存在——Boot #10 实验室缺陷）。当前实例 PID **15643**，options sha256 `b317eec4dd83e4e77a2dc3243e99911f6a47e6ad2afad93bf272c582192a2060`；若需重启，按文档化流程（`$S/board13_wp12g/30_pppoe/peer_kernel_mode_restart.txt`）：
  1. `sha256sum /tmp/wp12e/pppoe-server-options`（记录旧哈希）；
  2. `kill $(cat /tmp/wp12e/pppoe-server.pid)`；
  3. 确认 `ps w | grep 'pppoe-server'` 中旧 `-k -I eth4` 实例消失（历史 `MyRouter -I eth2` 实例不要动）；
  4. `/usr/sbin/pppoe-server -k -I eth4 -C XG-LAB-AC -S xg-lab -L 10.70.0.1 -R 10.70.0.100 -N 4 -O /tmp/wp12e/pppoe-server-options -X /tmp/wp12e/pppoe-server.pid`；
  5. 记录 `NEWPID`、`ps w`、options 新哈希、`cat /proc/net/packet | grep 8863`、`logread | tail -3`。
- options 必须含 `debug`（当前 `b317eec4…` 已含；旧值 `744b7217…` 仅历史）。peer 抓取：`logread -f > /tmp/wp12h_peer.log &`。
- 凭据：仅从 env 文件读取；CLI 里用 `$PPP_USER/$PPP_PASS` 变量，**不得**在命令回显/日志中出现明文；结束做一次 username/password 子串计数为 0。

**探针预布（FAIL-LOUD；Boot #13 教训）**

> Boot #13 的 B2S 探针 `added=0/11` 是因为冷启动未预加载 ppp 模块（符号不可解析）；rx2 相位 1 的 `pppoefp_rx` 两条探针失败是因为 ppoefp 未成功载入。本波规则：**每个必需探针 RC≠0 即中止并保留证据，不得静默继续**。

```sh
mount -t tracefs nodev /sys/kernel/tracing 2>/dev/null || mount -t tracefs tracefs /sys/kernel/tracing 2>/dev/null || true
cd /sys/kernel/tracing || exit 1
echo 0 > tracing_on; : > trace; : > kprobe_events

# 1) P1 自测 + ppp 依赖链预加载（同时验证 modules.dep）
modprobe slhc 2>/dev/null || insmod /lib/modules/6.18.60/kernel/drivers/net/slip/slhc.ko
modprobe ppp_generic 2>/dev/null || insmod /lib/modules/6.18.60/kernel/drivers/net/ppp/ppp_generic.ko
modprobe pppox 2>/dev/null || insmod /lib/modules/6.18.60/kernel/drivers/net/ppp/pppox.ko
modprobe pppoe 2>/dev/null || insmod /lib/modules/6.18.60/kernel/drivers/net/ppp/pppoe.ko
lsmod | grep -E '^(slhc|ppp_generic|pppox|pppoe) ' || { echo PRELOAD_FAIL; exit 1; }
# slhc 必须是 6.18.60 副本（lsmod 行存在、无 section-size 告警）
dmesg | grep -c "this_module section size"   # 必须 0

# 2) 符号门（缺失即记录；pppoe_flush_dev/ppp_connect_channel 为已知内联，不在必需集）
for s in ppp_input pppoe_rcv pppoe_rcv_core ppp_unregister_channel ppp_disconnect_channel \
         ppp_ioctl ppp_release pppoe_release register_netdevice unregister_netdevice_queue; do
  awk '{print $3}' /proc/kallsyms | grep -qx "$s" || echo "SYMBOL_MISSING $s"
done

# 3) 布探针（会话/LCP 路径），逐条记录 RC
add() { echo "$1" >> kprobe_events; rc=$?; echo "ADD_RC=$rc $1"; [ $rc -eq 0 ] || echo "PROBE_ARM_FAILURE $1"; }
add 'p:ppp_in ppp_input chan=%x0 skb=%x1'
add 'r:ppp_in_ret ppp_input ret=$retval'
add 'p:prcv pppoe_rcv'
add 'r:prcv_ret pppoe_rcv ret=$retval'
add 'p:prcc pppoe_rcv_core'
add 'p:pxit __pppoe_xmit.isra.0 sk=%x0'
add 'r:pxit_ret __pppoe_xmit.isra.0 ret=$retval'
# 4) pppoefp 探针：守护进程自动加载后立刻补布（watchdog；不得手工 insmod ppoefp 以免破坏自动加载验证）
( t0=$(date +%s)
  while ! grep -q '^pppoefp ' /proc/modules; do
    [ $(( $(date +%s) - t0 )) -ge 30 ] && { echo PPPOEFP_NOT_AUTOLOADED; break; }
  done
  grep -q '^pppoefp ' /proc/modules && {
    add 'p:efp_rx pppoefp_rx dev=%x0 fpb=%x1'
    add 'r:efp_ret pppoefp_rx ret=$retval'
    echo EFP_ARMED
  } ) &
# 5) 使能并校验
echo 1 > events/kprobes/enable; echo "EN=$?"
echo 1 > tracing_on
grep -c '^[pr]:' kprobe_events
```

- **中止条件**：任一必需探针（`ppp_input`、`pppoe_rcv`、`pppoe_rcv_core`、`__pppoe_xmit.isra.0`、`pppoefp_rx`）RC≠0，或 `grep -c '^[pr]:'` 少于已成功条数，或 `EN≠0` → 立即停止 T1，保存 `kprobe_events`/dmesg/trace，报告失败；不得带病继续。
- 若 30 s 内未出现 `pppoefp`（守护进程未自动加载）→ 记录 `PPPOEFP_NOT_AUTOLOADED`，用 `lsmod`/`/proc/modules` 与 `/log print where topics~"ppp"` 留证，再按本节末尾的“确定性探针复核”跑第二遍。
- **确定性探针复核（仅当自动加载补布竞态导致 `efp_rx` 命中为 0，或 watchdog 未及时布上时）**：保持/预置 `pppoefp` Live（若已 Live 可直接用；若 refcount 0 也可 `rmmod` 后再 `insmod /lib/modules/6.18.60/misc/pppoefp.ko`），确认 `efp_rx`/`efp_ret` 两条探针 RC=0 且已 enable；`/interface pppoe-client remove` 后重新 enable 一次会话，取得确定性的 `pppoefp_rx` 命中/返回证据。两次尝试（自动加载遍 + 确定性遍）均须留档，并在报告中注明哪一遍提供了主证据。

**T0 发现**

```text
/interface pppoe-client scan interface=ether3
```

- 7.26 的 scan 不接受 `service-name=`（kit 旧语法非法）；正确语法为 `scan interface=ether3`。判据：输出列出 AC `XG-LAB-AC`（仅证明发现链路，不算会话 PASS）。

**T1 建立与会话身份**

```text
/interface pppoe-client add name=ppp-lab interface=ether3 service-name=xg-lab ac-name=XG-LAB-AC \
    profile=default add-default-route=no use-peer-dns=no keepalive-timeout=30 disabled=yes
/interface pppoe-client set [find name=ppp-lab] user=$PPP_USER
/interface pppoe-client set [find name=ppp-lab] password=$PPP_PASS
/interface pppoe-client enable [find name=ppp-lab]
```

- 10–30 s 内采集：`/interface pppoe-client print detail`、`/ppp active print detail`、`/ip address print detail`、`/log print where topics~"ppp"`。
- **pppoefp 装载验证**：`lsmod | grep -E 'pppoefp|pppoe'` 必须显示 `pppoefp` Live，且 `pppoe` 的 `Used by` 列含 `pppoefp`（refcount 含它）；记录 `pppoefp` 的模块内存尺寸与 `pppoe` refcount。**不得**在本步手工 `insmod ppoefp`。
- **LCP 路径证据**：peer debug 必须出现双向 `sent [LCP ConfReq …]` / `rcvd [LCP ConfAck …]` 与反向 ConfReq/ConfAck；板侧 trace 中：
  - 控制帧（LCP/PAP/IPCP）：`pppoefp_rx` 命中且 `ret=0`（直通、不消费），紧随 `pppoe_rcv`/`ppp_input` 命中；
  - `pppoefp_rx` 的 `ret=-1` 只应出现在 IP 数据帧（T2 的 ping 窗口）。
- PAP+IPCP 完成：peer 日志 `PAP succeeded` / `IPCP … remote <地址>`；板 `/ppp active` 行出现（name/service/caller-id/session-id/uptime）。

**T2 双向数据面（使用真实动态地址）**

- **地址来源**：以 `/ip address print detail` 中 ppp 动态地址或 peer IPCP 日志的 `remote <addr>` 为准；**禁止硬编码 10.70.0.100**（Boot #12 检查器把动态 .101 当 .100 导致 T2 误跳过——本波必须用实际值）。把实际地址记入变量 `PPP_ADDR`。
- 板侧：`/ping <peer-gw> count=5`（peer-gw 为 IPCP 的 peer 地址，通常 10.70.0.1）；`/interface print stats where name=<dynamic-ppp-iface>`。
- peer 侧：`ping -c 5 $PPP_ADDR`（5/5，0% loss）；`ifconfig ppp0` / `/sys/class/net/ppp0/statistics/*` 双向字节计数。
- 板侧快路径计数（只读；PON R5 允许 `/sys` 只读）：`pppoefp_attach` 把 ppp netdev 的 `ndo_get_stats64` 指到 `pppoefp_get_stats64 → fast_path_get_stats64`（`$W/pppoefp/pppoefp.c:419-449`；`$W/packet_hook/fastpath.c:133-145`），因此标准 sysfs 统计即含 `fp_rx_packet/fp_rx_byte`：
  ```sh
  PPPIF=$(ls /sys/class/net | grep -m1 '^ppp')
  cat /sys/class/net/$PPPIF/statistics/rx_packets
  cat /sys/class/net/$PPPIF/statistics/rx_bytes
  # 或 /proc/net/dev 对应行、ip -s link show $PPPIF
  ```
  ping 前后差值：`rx_packets` 增量 ≥ 5（ICMP 走快路径，ptype 记为 fp），`rx_bytes` 有实际增量；同时 trace 中 ping 窗口 `pppoefp_rx ret=-1` 增长、`ppp_input`/`pppoe_rcv` 无相应增长（控制帧除外）。若该表面不可读，则退回“probe 计数 + peer 字节计数”组合并如实记录（不得伪造 fp 计数）。
- 判据：双向 5/5、0% loss；双方字节计数真实增长；快路径证据（fp 统计或 probe 等价证据）成立。

**T3 负向对照（错误口令）**

- 以错误口令创建 `ppp-lab-bad`（口令来自 env，不得回显）→ enable；判据：无 `/ppp active` 行、无动态地址、peer 日志 `PAP authentication failed`；负向客户端 remove 后 provider CLI 仍响应（`/interface pppoe-client print`、`/export terse` 5 s 内返回）。

**B.2 验收（全部满足）**：peer debug 双向 LCP ConfReq/ConfAck；PAP+IPCP 完成；`/ppp active` 有会话行；真实动态地址双向 ping 5/5；快路径计数增长；provider CLI 全程响应；`pppoefp` Live 且 `pppoe` refcount 含它。

### 6.2 (b) 拆除插桩（第二目标；成功会话之后）

> 在**成功建立会话**并完成 T2 后执行；若 T1/T2 失败，仍可在失败态记录，但“移除已建立 client”的 H-TD1 证据以成功会话为准。

**探针（REA §5.5；先布后 remove）**

```sh
cd /sys/kernel/tracing
: > kprobe_events; echo 0 > tracing_on; : > trace
add() { echo "$1" >> kprobe_events; rc=$?; echo "ADD_RC=$rc $1"; [ $rc -eq 0 ] || echo "PROBE_ARM_FAILURE $1"; }
add 'p:ppp_unreg ppp_unregister_channel chan=%x0'
add 'p:ppp_disc ppp_disconnect_channel'
add 'p:ppp_ioctl ppp_ioctl cmd=%x1 arg=%x2 file=%x0'
add 'r:ppp_ioctl_ret ppp_ioctl ret=$retval'
add 'p:ppp_rel ppp_release'
add 'p:pppoe_rel pppoe_release'
add 'p:dev_reg register_netdevice dev=%x0'
add 'p:dev_unreg unregister_netdevice_queue dev=%x0 head=%x1'
# net 生命周期 tracepoint
echo 1 > events/net/net_dev_unregister/enable 2>/dev/null || echo NET_TP_UNAVAILABLE
echo 1 > events/net/net_dev_xmit/enable 2>/dev/null || true
echo 1 > events/kprobes/enable; echo EN=$?
echo 1 > tracing_on
```

- 必需集：`ppp_unregister_channel`、`ppp_disconnect_channel`、`ppp_ioctl(+ret)`、`ppp_release`、`pppoe_release`、`register_netdevice`、`unregister_netdevice_queue` + `net:net_dev_unregister` tracepoint。任一必需探针 RC≠0 → 中止并报告（FAIL-LOUD）。
- 已知 6.18 内联、不属于必需集：`pppoe_flush_dev`、`ppp_connect_channel`（kallsyms 无符号，探针必 EINVAL；Boot #12/#13 已记录）。若尝试，按“预期失败”留证，不得据此判失败。

**触发与采集**

```text
/interface pppoe-client remove [find name=ppp-lab]
```

- trace 采集（`$E`/板内 tmpfs）：完整 trace、`/proc/net/pppoe`、`/proc/net/dev`、`/sys/class/net/ppp*/`、RouterOS `/log print where topics~"ppp"`、`/export terse`、`write-sect`。
- **自旋瞬间快照（compat shell，只读）**：
  ```sh
  ps w | grep -E 'ppp|nova' > /tmp/td_ps.txt
  for p in $(pidof ppp); do
    cat /proc/$p/stat /proc/$p/status /proc/$p/wchan /proc/$p/syscall >> /tmp/td_proc.txt 2>&1
    cat /proc/$p/stack >> /tmp/td_stack.txt 2>&1
  done
  cat /proc/net/pppoe >> /tmp/td_pppoe.txt 2>&1
  ```
- 归因判据（REA §5.5）：若 `net_dev_unregister`/`unregister_netdevice_queue` 早于 `ppp_unregister_channel`（或早于守护进程 stop）→ H-TD1 成立；若 `ppp_release` 的 close 总在 `ppp_unreg` 之后 → 检查 state==9 早退/100ms 定时器；两条都不成立 → 查 attach 后二次注册（`WARNING: could not add socket`）。
- **provider 响应性**：remove 后 5 s 内 `/interface pppoe-client print`、`/export terse` 必须返回；`ps` 中 `ppp` 不处于 R 态、`/proc/<pid>/stat` 的 `stime` 不持续暴涨；`/proc/net/pppoe` 无残留会话、`/sys/class/net/ppp*` 无残留 netdev。
- **若不自旋**（ppoefp 修复可能改变时序）：同样完整留证（trace 顺序、provider 响应、无残留），作为 H-TD1 的“反证/时序变化”证据；不得因“没复现”而省略采集。
- 恢复：若自旋/CLI 失效 → 立即停止 CLI，compat shell 完成快照；断电 **≥30 s** 后复电（R-06），台帐记录第几次、目的、结果、串口日志、`write-sect`、export diff。

### 6.3 (c) 卫生门

- `write-sect-since-reboot=0`、`write-sect-total=0`（RouterOS `/system resource print`）。
- 清理后 `/export terse` 相对本 boot 的全新基线 **0 增 0 删**（pppoe-client/ppp active/临时地址全部删除；peer 侧会话与 ppp0 清理干净）。
- 0 新 Oops/BUG/panic/watchdog/restart_task/port-audit/unknown_symbol/ENOEXEC。
- **已知良性清单**（Boot #10–#14 口径）：1 条 `packet_hook dev_add_pack` WARN（Call trace，计数 3）——属已知噪声，不是新 Oops。
- **slhc 告警必须消失（显式验证）**：`dmesg | grep -c "this_module section size"` = **0**，且 ppp 模块加载后再次确认为 0；`lsmod` 中 `slhc` Live、`Used by: ppp_generic`。这是 P1 的核心验收。
- 诊断保留：`dmesg | grep 'wg_ros:'`、`SW_VLAN_*`、`TODO: implement …` 均保留，本波未移除任何诊断打印。

## 7. 自校验与归档

- `$S/kernel/SHA256SUMS.wp12h_build` 覆盖：本笔记、4 个脚本、全部 wp12h 证据件、initrd/ITS/ITB、wp12h 模块件、内核身份件；在 `$S/kernel` 下 `sha256sum -c SHA256SUMS.wp12h_build` 全 OK（生成时自检输出见 `$E/wp12h_sums_check.txt`）。
- 关键产物：
  - initrd `$B/initrd-fp-p0-wp12h.cpio` `7aaec674…/110,077,356`
  - ITS `$B/xg-md-fwdfast-p0-wp12h.its` `3803f27a…/1,186`
  - ITB `/srv/tftp/xg-md/xg-md-fwdfast-p0-wp12h.itb` `f6783e57…/127,313,579`
  - 新 ppoefp `$W/pppoefp/pppoefp.ko` `a0c4493a…/84,416`
- 证据件（`$E/`）：`wp12h_prestate.txt`、`wp12h_poststate.txt`、`wp12h_patch_initrd.py`、`wp12h_verify_initrd.py`、`wp12h_verify_initrd.txt`、`wp12h_member_diff.txt`、`initrd-wp12h-manifest.json`、`wp12h_its.diff`、`wp12h_mkimage_l.txt`、`wp12h_dumpimage_l.txt`、`wp12h_fit_member_hashes.txt`、`wp12h_fit_compare_wp12g.txt`、`wp12h_layout_check.py`、`wp12h_layout_check.txt`、`wp12h_tftp_before_raw.txt`、`wp12h_tftp_after_raw.txt`、`wp12h_tftp_protect_check.py`、`wp12h_tftp_protection.txt`、`wp12h_source_manifest_{server,windows}.txt`。

## 8. Windows 镜像（R-08）

- `$W` 规范源 manifest：197 文件，`28112d85ba5c9535908031a2d80557c7b39d3e1b332b94253832576675ccde97`（服务器端逐文件重算：0 missing / 0 mismatch）。
- Windows 镜像（`E:\project\ipq_router\XG-040G-MD\fwdfast\fwdfast_kmod`）按同一 manifest 逐文件校验：197/197、0 missing / 0 mismatch，manifest 哈希相同。
- 本波 `$W` 源代码零改动（只消费 ppoefp 波次已同步的 `pppoefp.c/pppoefp.ko`），**无需同步**。

## 9. 未决问题 / 偏差

1. **P1 消费者格式**：moduler/modprobed 的 `modules.dep.` 后缀语义未在板上直接观测；本波按任务规格与 REA C2 采用标准 `/lib/modules/6.18.60/modules.dep`。Boot #15 的“0 告警 + slhc 由 6.18.60 载入”是最终判据；若未命中，回滚新增条目并按新 REA 决策（C1 需 bootargs 改动，须用户授权）。
2. **pppoefp dep 行省略 `packet_hook`**：厂商 `modules.dep.ppp` 原行含它；`packet_hook` 由启动预加载先行 Live 且不在本树，省略以避免引用不存在的树内文件；运行时依赖不受影响（已记录）。
3. **initrd 增量包含 11 个新条目**（非仅 1 个替换）：这是 P1 C2 结构性路线的完整实现（REA §6.4 明确“ppp 三件套与 pppoefp 也一并部署”）；成员 diff 已逐行列明。
4. **源归档存在重复 ino**（RouterOS newc 历史产物）：仅信息字段；新增条目 ino 唯一且大于源最大值。
5. **已知内联符号**：`pppoe_flush_dev`/`ppp_connect_channel` 在 6.18.60 无 kallsyms 符号（Boot #12/#13 证据），拆除必需集已改用可布设符号 + net tracepoint。
6. **B.2 探针竞态**：`pppoefp` 由守护进程在 enable 时自动加载，`pppoefp_rx` 探针只能在模块 Live 后补布；预检已给出 watchdog 方案与“确定性第二遍”回退（预载 ppoefp 后布齐再建会话），两者证据均须留档。
7. **bootargs 哈希 `3844e316…`** 引用自 Boot #10 报告（DTB 未变故未重算）；Board #15 串口可再核对。
