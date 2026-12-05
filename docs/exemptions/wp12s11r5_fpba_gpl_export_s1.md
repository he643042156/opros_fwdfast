# S-1 豁免条目（wp12s11r5 · packet_hook `log_message` → `EXPORT_SYMBOL_GPL`）

- 条目 ID：`S1-WP12S11R5-FPBA-01`
- 日期：2026-12-05（服务器 ax3lab）
- 冻结对象：`packet_hook`（`$W/packet_hook/log.c`）
- 变更：`EXPORT_SYMBOL(log_message);` → `EXPORT_SYMBOL_GPL(log_message);`（连同注释更新；diff 见 `patch/0001-packet_hook-log_message-EXPORT_SYMBOL_GPL.patch`，sha256 `8bb7c7fa2cd48ac9fa132a8e9de13f7490e1b7dfc6cf621e1cf950254ee8b9f8`）
- 对齐目标（用户 S-1/R-01 口径）：**"`symbol_get(log_message)` 如官方二进制一样成功"**。官方 7.26beta7 的 `log_message` 是普通导出；官方 5.6.3 `__symbol_get()` 不做 license 检查，故官方解析成功。6.18 `__symbol_get()` 只接受 GPLONLY 导出，必须将本符号改为 GPL 导出才能维持官方运行期行为；这是对内核 API 漂移的必要适配，不是对厂商语义的改写。

---

## 1. 逐处厂商证据（REA 为准；readelf/objdump 仅作 REA 后交叉核对）

### 1.1 官方 `packet_hook.ko` 的导出 flavor

- 语料：`/home/free/xg-040g-md/pon/re726/root726x/lib/modules/5.6.3/drivers/net/packet_hook.ko`
  - sha256 `84ec3b4b4437d97240d80beba73a12ac8793f9b2063f0ae41960963b6ff83111` / 269,296 B
  - 本地镜像：`E:\project\ipq_router\XG-040G-MD\fwdfast\npk_extract\squashfs-root\lib\modules\5.6.3\drivers\net\packet_hook.ko`（同一 sha256）
- REA `inspect_kernel_module`（evidence `ev_b2a7b8415dbc5b04da6fc5103b03e776634545324fbc8c276167383da36625ce`）：
  - `__ksymtab` = 660 B（= 55 × 12 B 条目），`__ksymtab_gpl` = 12 B（= 1 × 12 B 条目），`__ksymtab_strings` = 1187 B；
  - modinfo：`license=GPL`、`vermagic=5.6.3 SMP mod_unload aarch64`；
  - 解析器不解析 ksymtab 条目布局（limitation），flavor 由下述交叉核对确定。
- REA 后 `readelf -rW` 交叉核对（arm64 PREL32）：
  - `.rela__ksymtab`（非 GPL 段）offset `0x120/0x124/0x128` → `log_message` / `__kstrtab_log_message` / `__kstrtabns_log_message`；
  - `.rela__ksymtab_gpl`（GPL 段）offset `0x0/0x4/0x8` → `vlog_message` / `__kstrtab_vlog_message` / `__kstrtabns_vlog_message`。
  - 结论：**官方 `log_message` = 普通 `EXPORT_SYMBOL`（非 GPL）；官方唯一 GPL 导出是 `vlog_message`**。我方原实现（`log_message` 普通、`vlog_message` GPL）与官方一致。

### 1.2 两代内核 `symbol_get` 语义

| 内核 | 位置 | 语义 |
|---|---|---|
| 官方 5.6.3 | `/home/free/ros-work/linux-5.6.3/kernel/module.c:2198-2211` | `__symbol_get()` 仅 `find_symbol(symbol,&owner,NULL,true,true)` + `strong_try_module_get()`；**无 license 检查**，普通导出可被解析 |
| 我方 6.18.60 | `$K/kernel/module/main.c:1442-1456` | `fsa.gplok=true`；若 `fsa.license != GPL_ONLY` 则 `pr_warn("failing symbol_get of non-GPLONLY symbol %s.")` 并返回 NULL；**只接受 GPLONLY 导出** |

⇒ API 漂移方向：官方"任意导出可 symbol_get" → 6.18"仅 GPLONLY 可 symbol_get"。

### 1.3 消费者：不是 roscompat，而是内建 bridge2

- 我方 `net/bridge/fast_path.c`：
  - `br2_symbols_get()` 118-190：`BR2_SYM_GET(log_message, ph_log_message, got_log_message)` 在 :170；`br2_resolved` 要求 8 个符号全部解析（:181-184）；
  - `br2_fast_path_available()` 返回 `br2_resolved`；
  - `br2_set_fast_path_xmit()` 201-207：仅当可用时安装 `br_netdev_ops.ndo_fast_path_xmit`；
  - `br_fast_path_init()` 596-620：开机创建 `/sys/kernel/fp_bridge_active`、`fp_bridge_counter` 组（即使未解析也创建，show 实时读 `br2_fast_path_available()` / `br2_fp_state`）；
  - `br_if.c:730`：port add 时调用 `br2_register_fast_path(&bridge_fast_path_handle, dev)`。
- 我方 `drivers/misc/roscompat/roscompat_fastpath.c`：
  - 头注释 14-26："shared fp_* owned by packet_hook/bridge"；
  - `rs_attr_owned_here()` 379-385 只认领 `fp_openflow_counter`、`fp_mpls_counter`；
  - `rs_fastpath_init()` 388-420 也只创建这两个文件。
  - ⇒ **`/sys/kernel/fp_bridge_active|counter` 不是 roscompat 提供的**；r3 harness §4.2 #4 的归属判断需更正。失败的是 bridge2 的 `symbol_get(log_message)`。
- 官方 bridge2（GPL 源码 `gpl/bridge2/`）：
  - `fast_path.c` 无 `symbol_get`；`bridge_active_show` = `!bridge_fast_path.suspended`；`bridge_counter_show` 读 `fp_global`；`bridge_fast_path_init` 无条件安装 `ndo_fast_path_xmit`；
  - `br_fdb.c:598`、`br_dhcp_snooping.c:186` 直接调用 `log_message`（模块链接期导入，GPL license）。
  - ⇒ 官方没有"运行时 symbol_get"，不存在本漂移；官方 `fp_bridge_active` 功能正常。

### 1.4 读者：官方 net 只用它做统计显示（函数级 REA）

语料：`/home/free/xg-040g-md/pon/re726/root726x/nova/bin/net`，sha256 `fc7ab1e5a2ac23ad363a9239bd15ca71440932f12adda264653d894be9029c95`（ELF32 ARM，Ghidra 12.2，profile `67e3bc83…`）。证据 JSON 在 `rea/`。

- `FUN_000c5ae4 @0xc5ae4`（周期统计快照，入口 50 jiffies 限速）：
  - `/sys/kernel/fp_bridge_active` 字符串 xref `0xc5c94`（REA `xrefs` → only `0xc5c94`）；经 `FUN_000c55cc` 判存在后把 `+0x144` 缓存到 `+0x145`；
  - `/sys/kernel/fp_bridge_counter` 字符串在 `0xc5cbc` 被引用；`nv::readFile` + `sscanf("%llu %llu %llu %llu")` 写入 `+0x148/+0x150/+0x158/+0x160`；
  - 同函数还读 `fp_ipv4_*`、`fp_ipv6_*`、`fp_openflow_counter` 等。
- `FUN_000c5f04 @0xc5f04`：构造 `nv::message`，将 `0x40→+0x144`、`0x41→+0x145`、`0x42..0x45→+0x148..+0x160` 插入（只读属性），即统计/CLI 消息，**无分支决策**。
- `FUN_000c5ebc @0xc5ebc`：`nv::ThinRunner::addTimer(…,100,…)` 周期调用上述快照函数。
- `FUN_000c8d84 @0xc8d84`、`FUN_000c8e64 @0xc8e64`：只对 IPv4 计数做差分并插入 message（prop `0x2711`），不消费 bridge 字段。
- **裁定：官方 net 对 `fp_bridge_active|counter` 的读取是显示/统计用途，不参与转发或功能判定。**

---

## 2. 影响面

- 仅 `log_message` 的 ksymtab 归属从 `__ksymtab` 移到 `__ksymtab_gpl`；函数代码、CRC（无 MODVERSIONS）、调用约定、`log_message` 的双调用形式解析逻辑均不变。
- 导入方盘点：`packet_hook/xt_misc/phy_helper/switch/en7581_fp` 的 modinfo 均 `license=GPL`；内建 bridge2 为 GPL；readelf 扫描未发现非 GPL 模块导入 `log_message`；官方同栈模块均 GPL。
- 板级 initrd 6.18.60 模块树全量扫描（124 个 `.ko`，`build/module_log_message_scan.txt`）：`UND log_message` = 0；5.6.3 厂商模块保持原样且 vermagic 不匹配，不会在 6.18 加载。
- 运行时效果：
  - `symbol_get(log_message)` 成功 → `br2_resolved=true`；
  - `/sys/kernel/fp_bridge_active` 由 0 变 1（恢复官方"桥快路径可用"显示）；
  - `br2_set_fast_path_xmit(true)` 安装 `ndo_fast_path_xmit`（恢复官方"桥设备快路径 xmit"语义）；
  - `failing symbol_get of non-GPLONLY symbol log_message` 告警消失。
- 与官方二进制的偏差登记：官方为普通导出；本改动是为 6.18 `symbol_get` GPLONLY 限制做的必要适配，行为对齐目标优先（官方解析成功）。属 R-03/S-1 例外。

## 3. 验证（本波）

- 静态：`readelf -sW` 显示 `__ksymtab_log_message` 位于 section 3 = `__ksymtab_gpl`；`Module.symvers` 中 `log_message … EXPORT_SYMBOL_GPL`。
- QEMU #142（S-5）：
  - 旧模块 `b6f4d15f…`：port add 后 `fp_bridge_active=0`，dmesg/console 各 1 条 `failing symbol_get…log_message`；
  - 新模块 `315586dc…`：port add 后 `fp_bridge_active=1`，0 条 `failing symbol_get`；fast-path hand-up 探针后 `fp_bridge_counter = 1 64 0 0`；无 crash。
- merge gate：四流程 0 FAIL（见主报告）。

## 4. 回退

- `patch -p1 -R < patch/0001-…patch` 恢复 `log.c`（原 sha `6e42091c052a337e1e79662e6817b42a4bb0aaf142f962ff13479c298664e221`），重建即回到 `packet_hook.ko = b6f4d15f812e7e6af33368b5f411f5c8224d2a6543be13d41243859763035a76`；
- 或在 FIT/initrd 中把 `ros/packet_hook.ko` 与 `ros/lib/modules/6.18.60/drivers/net/packet_hook.ko` 两个成员换回 `b6f4d15f…`。
