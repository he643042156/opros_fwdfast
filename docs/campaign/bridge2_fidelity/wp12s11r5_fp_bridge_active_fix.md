# WP12-S11R5 · fp_bridge_active 修复（packet_hook `log_message` GPLONLY 适配）验收记录

- 文档 ID：`WP12S11R5-FPBA-FIX-20261205`
- 波次：wp12s11r5（2026-12-05，服务器 ax3lab 本地时间 CST；**零上板、零 flock、零 git push、零生产 FIT/initrd 改动**）
- 角色：研究/构建/验收子代理。本报告即验收记录（S-3）。
- 路径别名：
  - `$S = /home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod/realdevice_merge/staging/wp12`
  - `$W = /home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod`
  - `$K = /home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev`
  - `$E = $S/acceptance_726/bridge2_fidelity/wp12s11r4_impl`（本波输入基线）
- 强制口径：S-10（先证据后设计）、S-5（QEMU 先行）、R-01/R-07 #4（官方二进制为准、未知先 REA）、R-06/S-4（未上板/RAM-only）、R-09（未 commit/push）。
- 交付目录：`$S/acceptance_726/fp_bridge_active/`（REA 证据 `rea/`、补丁 `patch/`、构建 `build/`、QEMU `qemu/`、探针 `instrument/`、FIT `fit/`、本报告、`SHA256SUMS`）。

---

## 0. 结论速览

| 项 | 结果 |
|---|---|
| **REA 1a：官方 packet_hook.ko 的 `log_message` 导出 flavor** | **普通 `EXPORT_SYMBOL`（非 GPL）**。官方 `.rela__ksymtab` offset `0x120/0x124/0x128` → `log_message`/`__kstrtab_log_message`/`__kstrtabns_log_message`；官方唯一 GPL 导出是 `vlog_message`（`.rela__ksymtab_gpl` `0x0/0x4/0x8`）。我方原实现与官方一致 |
| **REA 1b：symbol_get 语义漂移** | 官方 5.6.3 `__symbol_get()`（`kernel/module.c:2198-2211`）无 license 检查；6.18 `__symbol_get()`（`kernel/module/main.c:1442-1456`）只接受 `GPL_ONLY`，否则 `pr_warn("failing symbol_get of non-GPLONLY symbol …")` 并返回 NULL |
| **REA 1c：读者侧裁定** | 官方 net 的 `FUN_000c5ae4 @0xc5ae4` 周期性读两文件并只做缓存；`FUN_000c5f04 @0xc5f04` 把值插入 `nv::message`（prop `0x40/0x41/0x42..0x45`）作为统计显示；**display-only，无功能分支**。失败 symbol_get 不在 roscompat，而在内建 bridge2 的 `br2_symbols_get()`；`fp_bridge_*` sysfs 也归 bridge2（r3 harness §4.2 #4 归属判断需更正） |
| **REA 1d：官方栈是否可用** | 官方 bridge2.ko 以链接期 UND 导入 `log_message`/`fp_global`/`register_fast_path`（readelf 交叉核对），无 symbol_get；官方 `fp_bridge_active = !bridge_fast_path.suspended`、`fp_bridge_counter` 读 `fp_global`，功能正常。官方不存在本漂移 |
| **修复形态** | **`EXPORT_SYMBOL(log_message)` → `EXPORT_SYMBOL_GPL(log_message)`**（单行 + 注释；S-1 条目 `S1-WP12S11R5-FPBA-01`）。对齐目标 = "`symbol_get` 如官方一样成功"；官方普通导出 + 5.6.3 无检查，6.18 需 GPLONLY，GPL 导出是行为等价的最小适配 |
| **构建** | `packet_hook.ko = 315586dcec081f900657ea30405604c4345f3965ad45fe92e4719858a3899a4e` / 1,308,744 B（旧 `b6f4d15f812e7e6a…`）；`vermagic=6.18.60 SMP mod_unload aarch64`；`readelf` 确认 `__ksymtab_log_message` 位于 `__ksymtab_gpl`；`Module.symvers` 构建后恢复并复核 `8d6da9db5ce4ff59b5532d0db282842a2d023a1846e6c8a7a08d148c90476b7f` |
| **QEMU A/B（内核 #142）** | 旧模块：port add 后 `fp_bridge_active=0`，`failing symbol_get … log_message` 1 条；新模块：`fp_bridge_active=1`，0 条。fast-path hand-up 探针（模拟 en7581 驱动上调）后 `fp_bridge_counter = 1 64 0 0`（新旧模块均可，见 §5.2 的更正） |
| **merge gate（#142，0 FAIL）** | gate 12/12 PASS、cli1 23/23 PASS、cli0 22/22 PASS、hub 62/62 PASS；四流程 **0 FAIL**（唯一一次 hub FAIL 是脚本硬编码旧模块哈希的身份断言，改为新模块完整 sha256 后重跑 PASS，见 §5.5） |
| **板级备料** | 板级 initrd `7b90f779…` / 110,287,708 B（仅两个 6.18 `packet_hook.ko` 成员 b6f4d15f→315586dc，其余字节不变）；FIT `xg-md-fwdfast-p0-wp12s11r5-fpba.itb = 6cd30b70…` / 127,523,887 B 已构建于交付目录（**未上传 TFTP、未上板**）；门禁文本见 §6 |
| **一句话** | 官方 `log_message` 本是普通导出、官方 5.6.3 的 `symbol_get` 不查 license；6.18 的 GPLONLY 限制让内建 bridge2 的运行时解析失败，`fp_bridge_active` 恒 0 且 `ndo_fast_path_xmit` 不安装。本波以 GPL 导出做最小适配，QEMU 证明 active/计数器/无告警全部恢复，merge gate 无回归；板级真实 punt 下的计数器增量与 net 菜单属性名留待 Boot 门禁与后续映射 |

---

## 1. 任务边界与输入

1. 输入缺陷（r3 CPU-punt harness §findings，`$S/acceptance_726/punt_race/wp12s11r3_punt_harness.md` §4.2）：
   - QEMU 与板级串口均出现 `failing symbol_get of non-GPLONLY symbol log_message`；
   - `/sys/kernel/fp_bridge_active=0`；`/sys/kernel/fp_bridge_counter` 恒 `0 0 0 0`；
   - bridge2 `br2_resolved=false`，`ndo_fast_path_xmit` 不安装。
2. 本波按 S-10 先做四项 REA（§2），再决定修复形态（§3），然后实现/构建（§4）、QEMU 验证（§5）、板级备料（§6）。
3. 不做的：不上板、不持锁、不改生产 FIT/initrd/TFTP、不改 bridge2/内核源码（诊断构建见 §5.5，已回退）、不 commit/push。
4. 并发保护：本波 QEMU 使用独立运行目录 `/tmp/wp12s11r5_fpba*` 与端口 2265x/2275x/2285x/2295x（WAN 19160/19170/19180/19190），未与 punt-race（1923x/2239x）或 merge gate（2320x/2329x）重叠；merge gate 的四流程串行执行。

---

## 2. REA 证据（官方二进制为准）

> 所有二进制分析均用 REA（Ghidra 12.2 / REA 6.10.1）；`readelf` 仅作为 REA 之后的交叉核对并已标注。

### 2.1 官方 5.6.3 `packet_hook.ko`：`log_message` 是普通导出（1a）

- 语料：`/home/free/xg-040g-md/pon/re726/root726x/lib/modules/5.6.3/drivers/net/packet_hook.ko`
  - sha256 `84ec3b4b4437d97240d80beba73a12ac8793f9b2063f0ae41960963b6ff83111` / 269,296 B；
  - 官方 7.26beta7 rootfs 与 `work/rootfs` 的同一文件哈希一致；本地 `npk_extract/squashfs-root/lib/modules/5.6.3/drivers/net/packet_hook.ko` 也一致。
- REA `inspect_kernel_module`（evidence `ev_b2a7b8415dbc5b04da6fc5103b03e776634545324fbc8c276167383da36625ce`）：
  - `__ksymtab` = 660 B（55 条 × 12 B），`__ksymtab_gpl` = 12 B（1 条 × 12 B），`__ksymtab_strings` = 1187 B；
  - modinfo：`license=GPL`、`vermagic=5.6.3 SMP mod_unload aarch64`。
  - 该解析器不解码 ksymtab 条目布局（limitation），flavor 由下述交叉核对确定。
- **REA 后** `readelf -rW`（cross-check）：`.rela__ksymtab` 的 `0x120/0x124/0x128` 分别指向 `log_message`/`__kstrtab_log_message`/`__kstrtabns_log_message`；`.rela__ksymtab_gpl` 的 `0x0/0x4/0x8` 指向 `vlog_message`/`__kstrtab_vlog_message`/`__kstrtabns_vlog_message`。
- 结论：**官方 `log_message` 在非 GPL 的 `__ksymtab`；`vlog_message` 是唯一 GPL 导出**。我方修复前的导出 flavor 与官方一致（`packet_hook/log.c:236` 为 `EXPORT_SYMBOL(log_message)`；`log.c:199` 为 `EXPORT_SYMBOL_GPL(vlog_message)`）。

### 2.2 两代内核 `symbol_get` 语义（1b）

| 内核 | 源码 | 行为 |
|---|---|---|
| 官方 5.6.3 | `/home/free/ros-work/linux-5.6.3/kernel/module.c:2198-2211` | `__symbol_get()` = `find_symbol(symbol,&owner,NULL,true,true)` + `strong_try_module_get()`；**无 license 检查**，普通导出可被解析 |
| 我方 6.18.60 | `$K/kernel/module/main.c:1442-1456` | `fsa.gplok=true`；若 `fsa.license != GPL_ONLY` → `pr_warn("failing symbol_get of non-GPLONLY symbol %s.")`，返回 NULL；**仅 GPLONLY 可解析** |

⇒ 漂移方向确认：官方"任意导出可 symbol_get" → 6.18"仅 GPLONLY"。

### 2.3 消费者与 sysfs 归属：不是 roscompat，而是内建 bridge2（1c）

- `$K/net/bridge/fast_path.c`：
  - `br2_symbols_get()`（118-190）：`BR2_SYM_GET(log_message, ph_log_message, got_log_message)` 在 :170；`br2_resolved` 要求 8 个符号全部解析（:181-184）；
  - `br2_fast_path_available()` 返回 `br2_resolved`；
  - `br2_set_fast_path_xmit()`（201-207）仅当可用时把 `ndo_fast_path_xmit` 写入共享 `br_netdev_ops`；
  - `br_fast_path_init()`（596-620）在开机创建 `/sys/kernel/fp_bridge_active`、`fp_bridge_counter` 组；`bridge_active_show` 实时返回 `br2_fast_path_available()`，`bridge_counter_show` 汇总 `br2_fp_state`；
  - `br_if.c:730`：port add 时 `br2_register_fast_path(&bridge_fast_path_handle, dev)`。
- `$K/drivers/misc/roscompat/roscompat_fastpath.c`：
  - 头注释 14-26："shared fp_* owned by packet_hook/bridge"；
  - `rs_attr_owned_here()`（379-385）只认领 `fp_openflow_counter`、`fp_mpls_counter`；`rs_fastpath_init()`（388-420）只创建这两个文件。
  - ⇒ **`/sys/kernel/fp_bridge_active|counter` 由 bridge2 提供，不是 roscompat**；r3 harness §4.2 #4 的归属结论需更正。失败的 `symbol_get` 是 bridge2 的 `br2_symbols_get()`。

### 2.4 官方 bridge2：链接期导入、无 symbol_get、文件功能正常（1d）

- 官方 `bridge2.ko`：`/home/free/xg-040g-md/pon/re726/root726x/lib/modules/5.6.3/net/bridge/bridge2.ko`，sha256 `e492c37ed6e34279f7dc1750fb9a3f84a60d32b770044957425b629106e89ab7`。
  - **REA 后** `readelf -sW` 交叉核对：`register_fast_path`、`fp_global`、`log_message` 均为 `UND`（链接期导入），无 symbol_get。
- 官方 GPL 源 `gpl/bridge2/`：
  - `fast_path.c`：`bridge_active_show` = `!bridge_fast_path.suspended`；`bridge_counter_show` 读 `fp_global` 的 4 个 u64；`bridge_fast_path_init` 无条件安装 `ndo_fast_path_xmit`；**全文无 symbol_get**；
  - `br_fdb.c:598`、`br_dhcp_snooping.c:186` 直接调用 `log_message`（模块 license=GPL）。
- 结论：官方栈里 bridge2 是模块、packet_hook 也是模块，链接期解析普通导出 `log_message`（5.6.3 加载器对 GPL 模块允许普通/GPL 导出）；`fp_bridge_active/counter` 功能正常。本漂移完全来自我方"bridge2 内建 + 运行时 symbol_get"的适配。

### 2.5 官方 net 的读取路径：display-only（1c 的读者侧）

- 语料：`/home/free/xg-040g-md/pon/re726/root726x/nova/bin/net`，sha256 `fc7ab1e5a2ac23ad363a9239bd15ca71440932f12adda264653d894be9029c95`（ELF32 ARM；REA Ghidra 12.2，profile `67e3bc83…`）。证据：`rea/xref_active.json`（op `xrefs`，evidence `ev_392427e722c8cd2a50b97f4bd81d71c5279a679c843c17fb6724857f9462173b`）、`rea/func_c5c94.json`（`analyze_function`，`ev_6d6507c9cf507b4490233e047b5561289f22856269885a1f20c4835f7cf7f780`）、`rea/func_c5f04.json`（`ev_0641d02f60c92360cfa9403f8d276dae7adee08982f1da659e3fe0d9888ed6e7`）、`rea/func_0xc5ebc.json`（`ev_21c0f58807666e203311612f61a6bed503ccfd27200f2c9ef48e8b9e2c5df67a`）、`rea/func_0xc8d84.json`（`ev_c4b6e22d0e508a1e3e685924be6e37e37b1ee1577685dec28772d8b22488bb29`）、`rea/func_0xc8e64.json`（`ev_82ceb808d44e8fcf559c8008649acd476f63f630f70c8d02b97a7494631b0294`）。
- `FUN_000c5ae4 @0xc5ae4`（周期统计快照；入口 `nv::getJiffies` 差值 < 0x32 直接返回，即 50 jiffies 限速）：
  - `/sys/kernel/fp_bridge_active`：字符串 xref 唯一命中 `0xc5c94`；`FUN_000c55cc` 判存在后把对象 `+0x144` 缓存到 `+0x145`（文件不存在则置 0）；
  - `/sys/kernel/fp_bridge_counter`：字符串在 `0xc5cbc` 被引用；`nv::readFile` + `sscanf("%llu %llu %llu %llu")` 写入 `+0x148/+0x150/+0x158/+0x160`；
  - 同函数还读 `nf_conntrack_*`、`fp_ipv4_*`、`fp_ipv6_*`、`fp_openflow_counter` 等。
- `FUN_000c5f04 @0xc5f04`：构造 `nv::message`，把 `0x40→+0x144`、`0x41→+0x145`、`0x42..0x45→+0x148..+0x160` 作为只读属性插入；**无基于这些值的分支/决策**。
- `FUN_000c5ebc @0xc5ebc`：`nv::ThinRunner::addTimer(runner,100,…)` 周期调用上述快照函数（统计刷新）。
- `FUN_000c8d84 @0xc8d84`、`FUN_000c8e64 @0xc8e64`：只对 IPv4 计数做差分并插入 message（prop `0x2711`），不消费 bridge 字段。
- **裁定：官方 net 读取 `/sys/kernel/fp_bridge_active|counter` 属于统计/显示（message 属性），不是快路径功能判定。** 因此本缺陷对 net 的影响是状态显示错误（active 恒 0、计数恒 0），不是转发决策错误；真正被漂移关闭的功能是内建 bridge2 的 `ndo_fast_path_xmit` 安装。

---

## 3. 修复形态决定（S-10）

- 2.1 证明官方 `log_message` **不是** GPL 导出，因此"mirror 官方导出 flavor 为 GPL"这一表述不成立；但按用户 2026-12-05 指令，对齐目标是 **"`symbol_get(log_message)` 如官方二进制一样成功"**。
- 6.18 下要让 symbol_get 成功且保持官方行为（bridge2 通过 packet_hook 的 `log_message` 记录带 topic 的日志），可选形态只有两种：
  1. `EXPORT_SYMBOL_GPL(log_message)`：单行、无逻辑改动；所有导入方均 GPL（见 S-1 §2）；
  2. 改 bridge2 消费侧：不再 symbol_get `log_message`、退回 `pr_warn` 或自建日志。该形态会改变官方日志语义（topic 丢失），且改动面更大。
- **裁定：形态 1。** 官方普通导出 + 5.6.3 无 license 检查；6.18 的 GPLONLY 检查是内核 API 漂移，GPL 导出是保持"运行时解析成功"这一官方行为的唯一最小适配。记录为 S-1 例外 `S1-WP12S11R5-FPBA-01`（`S1_EXEMPTION_ENTRY_fpba.md`）。

---

## 4. 实现与构建

### 4.1 补丁

`patch/0001-packet_hook-log_message-EXPORT_SYMBOL_GPL.patch`（sha256 `8bb7c7fa2cd48ac9fa132a8e9de13f7490e1b7dfc6cf621e1cf950254ee8b9f8`）：

```diff
-/* Vendor exports log_message from the normal (non-GPL) symbol table. */
-EXPORT_SYMBOL(log_message);
+/*
+ * Vendor exports log_message from the normal (non-GPL) symbol table.
+ * S-1 (wp12s11r5): 6.18 __symbol_get() rejects non-GPLONLY exports
+ * (kernel/module/main.c:1442-1456), while the built-in bridge2 fast path
+ * must resolve this symbol at runtime (net/bridge/fast_path.c:170,
+ * BR2_SYM_GET(log_message)).  The official 5.6.3 __symbol_get() performed
+ * no license check, so the vendor plain export resolved there.  Export as
+ * GPL here so symbol_get(log_message) succeeds exactly as on the official
+ * binary; all in-tree importers are GPL modules.
+ */
+EXPORT_SYMBOL_GPL(log_message);
```

- 源文件：`$W/packet_hook/log.c`，修复前 `6e42091c052a337e1e79662e6817b42a4bb0aaf142f962ff13479c298664e221`，修复后 `d846badb8a683542e30498dda5b0fa13c656e49fec0d9cbd4c126a4d0bbe8c0f`。
- 回退：`patch -p1 -R`（或换回 initrd 内两个成员到 `b6f4d15f…`）。

### 4.2 构建

```
T=/home/free/xg-040g-md/src/ponwrt/staging_dir/toolchain-aarch64_cortex-a53_gcc-14.4.0_musl
export PATH=$T/bin:$PATH STAGING_DIR=/home/free/xg-040g-md/src/ponwrt/staging_dir
make -C $K M=$W/packet_hook ARCH=arm64 CROSS_COMPILE=aarch64-openwrt-linux-musl- -j12 modules
```

- rc=0；产物 `$W/packet_hook/packet_hook.ko = 315586dcec081f900657ea30405604c4345f3965ad45fe92e4719858a3899a4e` / 1,308,744 B；`vermagic=6.18.60 SMP mod_unload aarch64`；`MODULE_LICENSE=GPL`。
- 单模块 modpost 会改写 `$K/Module.symvers`：构建后从 `prestate` 恢复并复核为 `8d6da9db5ce4ff59b5532d0db282842a2d023a1846e6c8a7a08d148c90476b7f`（`build/build_record.txt`）。
- 静态核对（build record）：
  - `__ksymtab` = 0x30 B（4 条），`__ksymtab_gpl` = 0x2dc B（61 条）；
  - `__ksymtab_log_message` 位于 section 3 = `__ksymtab_gpl`；
  - `Module.symvers`：`log_message packet_hook EXPORT_SYMBOL_GPL`，`vlog_message … EXPORT_SYMBOL_GPL`；
  - `readelf -sW` 未见其他模块导入 `log_message`（导入方仅内建 bridge2 的运行时 symbol_get）。
  - **导入方尽职扫描**（元数据交叉核对，`build/module_log_message_scan.txt`）：板级 initrd 的 6.18.60 模块树共 **124** 个 `.ko`，`UND log_message` 命中 **0**；5.6.3 厂商模块保持原样且 vermagic 不匹配、不会在 6.18 加载。

### 4.3 initrd 成员替换（两处）

`qemu/patch_initrd_fpba.py` 以 newc 解析/回放（写盘前验证输入逐字节回放一致），只替换：

| 成员 | 旧 | 新 |
|---|---|---|
| `ros/packet_hook.ko` | `b6f4d15f…` / 1,308,744 B | `315586dc…` / 1,308,744 B |
| `ros/lib/modules/6.18.60/drivers/net/packet_hook.ko` | `b6f4d15f…` / 1,308,744 B | `315586dc…` / 1,308,744 B |

- 5.6.3 厂商副本 `ros/lib/modules/5.6.3/…/packet_hook.ko`（`84ec3b4b…`）与其余成员**逐字节保持**；成员数/顺序不变。
- 产物：
  - 板级件 `build/initrd-fp-p0-wp12s11r5-fpba.cpio = 7b90f7794a86d88cecfdfc3d1110cd3deb1f69b0523f7e84965ab25b1d8ec3bb` / 110,287,708 B（源 `$E/build/initrd-fp-p0-wp12s11r4-b02.cpio = 64961af3…`）；
  - QEMU 测试件 `qemu/initrd/initrd-test-k142-fpba-probe.cpio = bbcaaccb…` / 110,340,616 B（额外加入 QEMU-only 探针 `/wp12s11r5_fpprobe.ko = fc760390…`）；
  - merge gate 用 `initrd-gate-k142-fpba.cpio = a278e210…` / 113,590,376 B、`initrd-keep-k142-fpba.cpio = a64404f1…` / 114,870,640 B（源 `ec3334b9…` / `aee8b97d…`，仅两处 packet_hook 成员变化）。

---

## 5. QEMU 验证（S-5）

### 5.1 环境

| 对象 | 值 |
|---|---|
| 内核 | #142 `44b7a4143a546c7077d7716609a51577f5a9fb7f89d8b3edf6553070e424c74e`（生产件；banner `#142 SMP Sat Dec 5 14:53:43 CST 2026`） |
| DTB | `7c1859f68ea7ea73b70d207f0d8b630ec03554ceec5218d3190d0fdc2e049d14` |
| initrd | 测试件 `bbcaaccb…`（含新 packet_hook + 探针）；A/B 旧模块用 `$E/build/initrd-fp-p0-wp12s11r4-b02.cpio = 64961af3…` |
| 拓扑 | QEMU `virt`，2 NIC：`eth0` = WAN socket（peer `b02_peer.py`），`eth1` = slirp 管理；`ros.novirtiotest=1` 保持，两 NIC 同 MAC；RouterOS 侧以 `ether1` 建桥 |
| 桥 | `/interface bridge add name=fb-test protocol-mode=none auto-mac=no admin-mac=02:11:22:33:44:55` + `port add interface=ether1`；内核名 `br0`，端口 `eth0`，`state=3`（FORWARDING） |

### 5.2 A/B：旧模块 vs 新模块（#142）

| 判据 | 旧 `packet_hook.ko = b6f4d15f…` | 新 `packet_hook.ko = 315586dc…` |
|---|---|---|
| port add 后 `cat /sys/kernel/fp_bridge_active` | **0** | **1** |
| dmesg `failing symbol_get`（同一命令点） | **1** 条（`failing symbol_get of non-GPLONLY symbol log_message.` @16.137） | **0** |
| 整段 console `failing symbol_get` 计数 | **1** | **0** |
| 探针后 `cat /sys/kernel/fp_bridge_counter` | `1 64 0 0` | `1 64 0 0` |
| 崩溃/Oops | 无 | 无 |

证据：`qemu/test_run/ab_old.txt`、`ab_old.console.log`、`console_symbol_get_failures_old.txt`（=1）；`test_run2.txt`、`ros2.console.log`、`console_symbol_get_failures2.txt`（=0）。

> **重要更正（S-10）**：`fp_bridge_counter` 在旧模块下也能计数——`br2_register_fast_path()` 只要求 `ph_register_fast_path` 解析成功（GPL），`br2_resolved` 仅影响 `br2_fast_path_available()`/`ndo_fast_path_xmit`/active 显示。r3 harness 观察到的"恒 0"是因为 virtio 入向流量不经过 packet_hook fast-path 上交（以及板上 punt 未成功时同样无帧可达 handler），不是 roscompat 或 log_message 使计数器失效。本波修复直接闭合的是 **active 恒 0、`ndo_fast_path_xmit` 不安装、每次 port add 的 `symbol_get` 告警**；计数器路径本身保持工作。

### 5.3 计数器功能性构造（QEMU-only 探针）

QEMU `virt` 没有 EN7581 GSW/驱动，en7581 驱动对 punt 帧的 `fast_path_rx_noinvalidate_nostats(eth, &fpb)` 调用（`en7581_txrx.c:441`）不会发生。为此本波提供 **QEMU-only** 探针 `wp12s11r5_fpprobe.ko`（`instrument/`，不进入生产模块集）：

1. `handup#1`：用 `skb_bin_alloc_buffer()` 分配 fpb 缓冲，填广播帧（src=02:aa:…）上交；bridge 尚无源表项 → 快速路径 handler 返回 0 → packet_hook 慢路径（prio 23）投递到栈，桥学习源 MAC；
2. `msleep(100)`；
3. `handup#2`：单播到桥 MAC（`02:11:22:33:44:55`）上交；bridge handler 命中源表项并走 `rx` 分支（`br2_fast_path_rx_noinvalidate`），随后 `br2_fp_account(len,false)` 记账。

结果（#142，新模块）：`fp_bridge_counter = 1 64 0 0`（bridge_packets=1、bridge_bytes=64；forward 两个字段为 0，本帧为本地投递不是转发）。

> 这两个文件正是官方 net 读取的 `/sys/kernel/fp_bridge_active` 与 `/sys/kernel/fp_bridge_counter`。§2.5 已用 REA 证明 net 的读取只做缓存并插入统计 message（display-only），因此"net 侧显示功能值"在 QEMU 的可验证等价物就是：**文件本身返回功能值**——本波实测 active=1、counter=`1 64 0 0`。

> 探针设计要点（S-10）：fpb 缓冲必须来自 `skb_bin_alloc_buffer()`，因为 `fp_buf_to_skb()` 统一用 `skb_bin_free_buffer()` 释放源 fpb（按 `skb_bin_state.mask` 向下取整）；普通 `kmalloc` 缓冲会触发 `kfree` BUG（开发期已复现并修正，见 `instrument/` 源码注释）。

### 5.4 无 `symbol_get` 失败

- 新模块 QEMU 全段 console（`ignore_loglevel`，含 dmesg）`grep -c "failing symbol_get"` = **0**（`ros2.console.log`）。
- 修复前同条件 = 1（单次 port add；r3 harness 在反复建/拆桥下累计 51 条，见其 §4.2 #3）。

### 5.5 merge gate 回归（#142，0 FAIL）

- 基线：`$E/qemu/mergegate/k1_merge_gate_142.py`；本波复制到 `qemu/mergegate/`，仅改 `INITRD_GATE`/`INITRD_KEEP` 指向本波 initrd（`a278e210…`/`a64404f1…`）并保留 r4 launcher（`BR4`），测试命令/判据未改。
- 运行（服务器侧，独立端口 2320x/2329x，四流程串行）：
  ```
  KERNEL=$E/qemu/artifacts/Image.gz-k142 \
  KERNEL_SHA=44b7a414… python3 k1_merge_gate_142.py {gate,cli1,cli0,hub}
  ```

| 流程 | 判据 | 结果 | JSON |
|---|---|---|---|
| gate | C19/C1/C2/C3/C4/C5/P4/Q1/M1/M3/M4/M5/M6/M7；`zero_gate_fail`、`no_crash` | **PASS 12/12**（C19 42/0、C1 47/0、C2 11/0、C3 12/0、C4 11/0、C5 9/0、P4 23/0、Q1 34/0；M1 34/0、M3 12/0、M4 47/0、M5 11/0、M6 11/0、M7 9/0） | `combined_gate.json = e9e30e6a…` |
| cli1 | active-backup 建/删 23 项 | **PASS 23/23** | `combined_cli1.json = e399379b…` |
| cli0 | balance-rr 22 项 | **PASS 22/22** | `combined_cli0.json = a216d17b…` |
| hub | 62 项：`kernel_142`、`packet_hook_315586dc`（两处）、`packet_hook_rx_registered`、IT-BR-02 V1/V2/V5、V2 5×确定性、DHCP client/lease/标准 udhcpc、IPv6 `DAc` + 双向 ping、`no_crash` | **PASS 62/62** | `combined_hub.json = bf24cd4ef6463b101d330ca58ee26975e252c89f0511131623f37c02ee764c0e` |

- **身份适配说明（透明记录）**：hub 流程首次运行 62 项中 61 PASS、1 FAIL；唯一失败项是脚本内硬编码的模块身份断言 `packet_hook_b6f4d15f`（本波按设计把两处 `packet_hook.ko` 从 `b6f4d15f…` 换成 `315586dc…`）。仅把该断言的期望字符串改为新模块的**完整 sha256**（检查名改为 `packet_hook_315586dc`，未放宽），重跑 hub；gate/cli1/cli0 的测试命令与判据未改。最终脚本 sha256 `6e9396aea57f503a7603d13ccb7c19eb978dd585c205fdfc92a79f344066d386`。
- 结论：**merge gate 四流程 0 FAIL**；#142 内核 + 新 `packet_hook`（`315586dc…`）未回归 Boot #42 合并门能力集。gate/cli1/cli0 的 JSON 由适配前脚本产出（差异仅在 hub 的身份断言行），hub 由适配后脚本产出；所有测试命令与功能判据未改。

### 5.6 诊断构建与树状态（诚实登记）

- 为定位"探针 dispatch 后 handler 未记账"的原因，曾临时给 `$K/net/bridge/fast_path.c` 加 `BR2DBG` 打印并构建 **诊断内核 #143**（`064b6626…`，仅 QEMU 使用）：定位到原因是探针第一帧时源 MAC 尚未进 FDB（`BR2DBG fdb_src=0`），第二帧（或 100 ms 后）即命中并记账；同时确认 `/sys/kernel/fp_bridge_active` 由 bridge2 实时读取 `br2_fast_path_available()`。
- 该修改**已回退**：`fast_path.c` 恢复 `39ef1a4f60bbbc048c905ccd86f381a3fca27d26bd41600035728774ee3652f6`（与原始一致，`grep BR2DBG` = 0）；随后干净重建得到内核 **#144**（`0d86809e…`，树内 `.version=144`）。**生产身份仍是 #142 `44b7a414…`**（merge gate/FIT 均使用该 artifact）；诊断件只保留在 `qemu/artifacts/Image.gz-k143-br2dbg` 作证据。
- 所有单模块/内核构建后 `$K/Module.symvers` 均复核 `8d6da9db…`。

---

## 6. 板级门禁（Boot 备料；未上板）

### 6.1 FIT / initrd 成员规格

| 成员 | 值 | 说明 |
|---|---|---|
| kernel | `44b7a4143a546c7077d7716609a51577f5a9fb7f89d8b3edf6553070e424c74e` / 17,210,099 B | #142，与 r4 B-02 基线一致 |
| fdt | `61c47d1d795671114a56c814cfc4c75f46567ffdaf395da9b7b7a4232caa60e2` / 24,281 B | `/srv/tftp/xg-md/xg-md-fp-p0-wp9dbg.dtb`，与 r4 逐字节一致 |
| ramdisk | `7b90f7794a86d88cecfdfc3d1110cd3deb1f69b0523f7e84965ab25b1d8ec3bb` / 110,287,708 B | r4 b02 initrd `64961af3…`，仅两处 `packet_hook.ko`：`b6f4d15f…` → `315586dc…` |
| FIT | `xg-md-fwdfast-p0-wp12s11r5-fpba.itb = 6cd30b70f2e40f207a7e7c4e2e6d5aa7f1296cb8712bee99edbca2b5fec85c70` / 127,523,887 B | `fit/`，ITS `86d2fc5f…`；载入布局 kernel `0x82000000..0x83069af3`、fdt `0x8fc00000..0x8fc05ed9`、ramdisk `0x90000000..0x9692db5c`，互不重叠 |
| 两个 initrd 位置 | `ros/packet_hook.ko`、`ros/lib/modules/6.18.60/drivers/net/packet_hook.ko` | 均为 `315586dcec081f900657ea30405604c4345f3965ad45fe92e4719858a3899a4e` / 1,308,744 B；5.6.3 厂商副本不动 |

> 本波**未**把 `.itb` 复制到 `/srv/tftp/xg-md/`，也**未**上板；TFTP 放置与最终组合由主 agent 在合并 punt-race / bridge2 波次后执行。

### 6.2 板级门禁文本（中文，可直接粘贴台账）

**前置**：FIT = `xg-md-fwdfast-p0-wp12s11r5-fpba.itb`（`6cd30b70…`）；kernel `#142`；initrd `7b90f779…`（仅两处 packet_hook `b6f4d15f→315586dc`）。RAM-only；串口全程留证；`write-sect-since-reboot=0` 且 `write-sect-total=0`；断电 ≥30 s；单飞锁。

1. **G1 加载/无告警**：`uname -v` 含 `#142`；加载顺序 `packet_hook → xt_misc → phy_helper → switch → en7581_fp` 全成功；`dmesg | grep -c "failing symbol_get"` = 0（本波修复核心之一）；无 Oops/panic/watchdog。
2. **G2 `fp_bridge_active` 功能**：新建桥（如 `name=fb-test protocol-mode=none auto-mac=no admin-mac=02:11:22:33:44:55`）并加入 lan2（转发态）；`cat /sys/kernel/fp_bridge_active` = **1**（修复前恒 0）；同时确认 `bpdu`/端口 state=forwarding。
3. **G3 `fp_bridge_counter` 功能（需真实 punt 流量）**：
   - 先确认无用户态 `AF_PACKET/ETH_P_ALL` tap（sniffer/torch/tcpdump 关闭）。原因：vendor 语义在一个 ETH_P_ALL tap 存在时会 `fast_path_suspend()` 优先级 7/10/11/12/13/14/15/17/18/19（`$W/packet_hook/fasttrack.c:525-535`、`$K/net/core/dev.c:671/728`），bridge prio 14 会被跳过；
   - 用 Boot #47 punt harness 的注入方式，从 lan3 向 lan2 短接注入**同一源 MAC、目的=桥 MAC** 的 ≥2 帧（首帧用于学习源 MAC，后续帧进入 fast-path `rx` 分支）；
   - 期望：`cat /sys/kernel/fp_bridge_counter` 的 `bridge_packets/bridge_bytes` 增量 ≥ 帧数/字节数（例如 64 B 帧 ×N → 第 1、2 字段各 +N、+64N）；`forward_*` 在单口桥为 0；
   - 若 punt 失败（IT-BR-01 偶发），计数器无帧可达，本项不成立——先按 punt harness 判据确认 `lan2 wire +1 / eth2 netdev rx +1`。
4. **G4 回归**：`WP12S11-B-01`（GSW 端口桥数据面，需恢复 lan2↔lan3 短接或 peer 移入 lan2/lan3）与 `WP12S11-IF-07`（bridge mdb：`mdb add group=239.1.1.1 vid=1 interface=lan2`、print、ATU `port=2 static=1`、remove 即消）；再跑 parity 子集（C19/C1/C2/C5 + IT-BR-02 V1/V2/V5）；dmesg 0 Oops/BUG/panic。
5. **G5 清理**：删除测试桥/地址/端口配置；确认管理链（lan4）与串口可用；断电 ≥32 s；台账记录 FIT/内核/initrd/模块哈希与上述结果。

---

## 7. 交付清单（相对 `$S/acceptance_726/fp_bridge_active/`）

| 路径 | 内容 |
|---|---|
| `wp12s11r5_fp_bridge_active_fix.md` | 本报告 |
| `S1_EXEMPTION_ENTRY_fpba.md` | S-1 豁免条目 `S1-WP12S11R5-FPBA-01` |
| `patch/0001-packet_hook-log_message-EXPORT_SYMBOL_GPL.patch` | 单行修复补丁（可 `patch -R` 回退） |
| `build/packet_hook_wp12s11r5.ko` | 新模块 `315586dc…` |
| `build/initrd-fp-p0-wp12s11r5-fpba.cpio` | 板级 initrd `7b90f779…`（两处 packet_hook 已换） |
| `build/initrd_member_diff.json`、`build/build_record.txt` | 成员替换报告、构建记录 |
| `fit/xg-md-fwdfast-p0-wp12s11r5-fpba.{its,itb}`、`fit/mkimage.log` | 板级 FIT 规格与已构建件（未上传 TFTP） |
| `qemu/initrd/*`、`qemu/patch_initrd_fpba.py` | QEMU/merge gate 用 initrd 与替换工具 |
| `qemu/run_fpba_test2.sh`、`run_ab_old.sh`、`run_dbg_k143.sh` | QEMU 驱动脚本（A/B、正式验收、诊断） |
| `qemu/mergegate/k1_merge_gate_142.py` | 仅身份适配的 merge gate |
| `qemu/test_run/*` | QEMU 证据（console、判据输出、symbol_get 计数） |
| `qemu/artifacts/Image.gz-k143-br2dbg` | 诊断内核 #143（仅证据） |
| `instrument/wp12s11r5_fpprobe.{c,ko}`、`wp12s11r5_fpdiag.{c,ko}` | QEMU-only fast-path 上交探针/诊断（不进入生产集） |
| `rea/*.json` | REA 证据（net 读取函数、xref） |
| `SHA256SUMS` | 本目录自校验（`sha256sum -c SHA256SUMS`） |

## 8. 待证（未闭合/仅板级可证）

1. **板级真实 punt 下的计数器增量**：QEMU 用探针代替 en7581 驱动的 fast-path 上交；板级需 Boot 门禁 G3 在真实 punt 流量下给出 `fp_bridge_counter` 增量（含首帧学习、5 min 老化口径）。
2. **net 统计消息的 CLI/API 属性名映射**：REA 已定位 `FUN_000c5f04` 以 prop `0x40-0x45` 插入 message，但未把 ID 映射到 RouterOS 菜单/属性名（.mem 数据库未解析）；不影响"display-only"裁定。
3. **官方硬件上的显示值**：未在 CHR/官方硬件上观测 `fp_bridge_active=1` 的菜单输出（官方语义由 GPL 源与 REA 判定）。
4. **ETH_P_ALL tap 的板级影响**：vendor 语义会在 tap 存在时 suspend prio 13/14；板级 G3 需显式关闭 sniffer/torch 后测；若产品要求 tap 与快路径共存，需另立 REA 波次。
5. **内核树构建号**：诊断后树内 `.version=144`、`Image.gz=0d86809e…`（源与 #142 等价、无 BR2DBG）；生产身份仍以 #142 artifact `44b7a414…` 为准。后续如需从树重建生产内核，应由主 agent 决定是否重置 `.version`/采用 #144 作为新基线。
