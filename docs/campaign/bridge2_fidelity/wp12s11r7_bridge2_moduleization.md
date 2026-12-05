# WP12-S11R7 · bridge2 模块化（对齐官方 RouterOS 5.6.3 结构）验收记录

- 文档 ID：`WP12S11R7-BRIDGE2-MODULE-20261205`
- 波次：wp12s11r7（2026-12-05，服务器 ax3lab 本地时间 CST；**纯服务器侧：零上板、零 flock、零 git push、未触碰 Boot #48 交付目录**）
- 角色：实现/构建/验收子代理；本报告即验收记录（S-3 口径）。
- 路径别名：
  - `$S = /home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod/realdevice_merge/staging/wp12`
  - `$W = /home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod`
  - `$K = /home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev`
  - `$R = $W/bridge2`（本波建立的 bridge2 唯一规范模块树）
  - `$T = /home/free/xg-040g-md/src/ponwrt/staging_dir/toolchain-aarch64_cortex-a53_gcc-14.4.0_musl`
  - `$D = $S/bridge2_ko`（本波交付目录）
- 交付目录：`$D/`（`rea/`、`prestate/`、`kernel_patch/`、`build/`、`qemu/`、`fit/`、`tools/`、本报告、`SHA256SUMS`）。
- 强制口径：R-01（官方二进制为准）、S-10（先证据后设计）、S-5（QEMU 先行）、R-06/S-4（未上板/RAM-only）、R-09（未 commit/push）、S-1（偏差需证据+豁免+可回退）。

---

## 0. 结论速览

| 项 | 结果 |
|---|---|
| **官方 bridge2.ko 身份（REA）** | `e492c37ed6e34279f7dc1750fb9a3f84a60d32b770044957425b629106e89ab7` / 352,216 B；`__ksymtab`=12 B（1 条）、`__ksymtab_gpl`=240 B（20 条）、`__ksymtab_strings`=466 B；modinfo：`alias=rtnl-link-bridge`、`version=2.3`、`license=GPL`、`depends=`、`intree=Y`、`vermagic=5.6.3 SMP mod_unload aarch64`（REA `inspect_kernel_module` `ev_5155d880…`） |
| **官方导出面** | **21 个 = 1 普通 + 20 GPL**；普通导出仅 `br_forward`；GPL 含 3 个 MikroTik 私有 helper（`br_fdb_add_or_refresh_by_netdev`、`br_fdb_find_port_hold`、`br_fdb_find_vid_by_mac`） |
| **官方加载顺序证据** | 官方 bridge2.ko 链接期导入 packet_hook 的 13 个符号，并导入 switch.ko 的 `switch_sched_mc_flood_update`、`per_cpu_xmit_switched`（官方 switch.ko 定义/导出）→ **官方位置在 switch 之后**；本波 Boot #49 顺序定为 `packet_hook → phy_helper → switch → bridge2 → air_en8811h → en7581_fp`（xt_misc 独立） |
| **配置变更** | `CONFIG_BRIDGE=n` + 3 处 Kconfig 可见化（LLC/STP/NETFILTER_FAMILY_BRIDGE）；config diff 34 行；`NET_DSA=y` 经 `if_bridge.h` 静态桩继续编译（无链接阻断） |
| **Module.symvers 新基线** | **`00124fcfb2ab4d3896b38c84c1b10723ad74e3ba3fd2828a9a6f2a677a4b6c2a`** / 565,007 B（旧 `8d6da9db…` 567,990 B；delta = **47 删除 / 0 新增**，无 CRC 漂移） |
| **内核** | **#146**：`Image.gz = b73a1054b89991d22531066a2ed8c62d068a704830e765525d7b52f78ea2c8b3` / 17,088,750 B；banner `#146 SMP Sat Dec 5 22:06:57 CST 2026`；`.version=146` |
| **bridge2.ko** | **`1937f1866a72da31bea012890a0eedaaafa2270d958717803a369b11ec5b6027` / 3,241,824 B**；`__ksymtab`=12/`__ksymtab_gpl`=240/`__ksymtab_strings`=466；导出面与官方 **21/21 同名同 flavor（diff=0）**；modinfo `name=bridge2`、`alias=rtnl-link-bridge`、`license=GPL`、`vermagic=6.18.60 SMP mod_unload aarch64` |
| **模块集重建** | build_all 的 17 个既有模块对 #146 重建后**逐字节不变**（17/17）；bridge2 为新增；生产特例 switch=`678f0e0d…`、en7581_fp=`9b87d899…` 保持生产件（导入 CRC 未变，未替换） |
| **QEMU（S-5）** | merge gate：gate **12/12**、cli1 **23/23**、cli0 **22/22**、hub **66/66**，**0 FAIL**；B-02 frame-types 矩阵 **5/5** + 哨兵 **4/4**；生产顺序启动 12 模块全装载、`fp_bridge_active=1`、0 装载错误；PPP/monitor 抽查通过（无会话语义见 §6.5） |
| **Boot #49 备料** | FIT `b4729890…` / 133,886,483 B（kernel #146 + fdt `83ba0217…` + ramdisk `c3d878e3…`）；initrd `c3d878e3…` / 116,771,640 B；门禁文本见 §7（**未上传 TFTP、未上板**） |
| **一句话** | 标准桥以 `CONFIG_BRIDGE=n` 退出内建，bridge2 以独立 `bridge2.ko` 装载；导出面 21/21 对齐官方（1 普通 + 20 GPL），官方派生的装载位置在 switch 之后；QEMU 全套桥行为/门禁零失败，内核与模块新基线已登记 |

---

## 1. 边界与输入

1. 用户 2026-12-05 指令：修改 6.18 内建配置使标准桥不再阻塞，按官方 `bridge2.ko`（`e492c37e…`）结构把 bridge2 做成独立模块，源码落 GENERIC 模块树（`$R/bridge2`）。
2. 本波**不上板**：Boot #48 波次拥有板卡，本波仅服务器构建 + QEMU；未读写 `board30_wp12c48/` 交付目录，未持单飞锁，未 git commit/push。
3. 输入基线：
   - 内核树 `$K` 诊断后状态 `.version=144`、`Image.gz=0d86809e…`（源与生产 #142 等价）；生产身份 #142 = `44b7a414…` / 17,210,099 B。
   - 旧 `Module.symvers = 8d6da9db5ce4ff59b5532d0db282842a2d023a1846e6c8a7a08d148c90476b7f` / 567,990 B。
   - 生产 initrd（Boot #48 家族）`initrd-fp-p0-wp12s11r5-fpba.cpio = 7b90f779…` / 110,287,708 B；merge-gate/keep initrd 来自 `acceptance_726/fp_bridge_active/qemu/initrd/`。
4. 并发保护：本波 QEMU 使用独立端口段 2420x/2421x（merge gate）、2455x（B-02）、2460x/2470x（生产顺序），与既有常驻 QEMU 及其端口不重叠；结束逐一停止并复核无残留进程。

---

## 2. REA 证据（官方二进制为准）

> 二进制分析全部用 REA（Ghidra 12.2 / REA 6.10.1）；`readelf`/`nm` 仅作 REA 之后的交叉核对并已标注。

### 2.1 官方 bridge2.ko 结构与 modinfo

- 语料：`/home/free/xg-040g-md/fwdfast_rea/work/rootfs/lib/modules/5.6.3/net/bridge/bridge2.ko`
  - sha256 `e492c37ed6e34279f7dc1750fb9a3f84a60d32b770044957425b629106e89ab7` / 352,216 B。
- REA `inspect_kernel_module`（本地副本，哈希一致）：evidence `ev_5155d8800f99cf3edeaf16a468f2b4f5166f2b3ceb05b33395a2818289b3b462`
  - `__ksymtab` 12 B、`__ksymtab_gpl` 240 B、`__ksymtab_strings` 466 B（arm64 PREL32，每条 12 B ⇒ **1 + 20 = 21 条导出**）；
  - `.modinfo` 116 B；条目：`alias=rtnl-link-bridge`、`version=2.3`、`license=GPL`、`depends=`（空）、`intree=Y`、`name=bridge2`、`vermagic=5.6.3 SMP mod_unload aarch64`。
  - 限制（工具明示）：REA 解析器不解码 ksymtab 条目布局；flavor/名字由下述交叉核对确定。

### 2.2 官方导出面（21 个，地址与 flavor）

REA 后 `readelf -rW` 交叉核对 `.rela__ksymtab`/`.rela__ksymtab_gpl`（值符号 = 导出函数/数据，名称符号 = `__kstrtab_*`）：

| # | flavor | 值地址 | 导出符号 |
|---|---|---|---|
| 1 | **普通** | 0x0055e0 | `br_forward` |
| 2 | GPL | 0x004de0 | `br_dev_queue_push_xmit` |
| 3 | GPL | 0x002aa0 | `br_fdb_add_or_refresh_by_netdev` |
| 4 | GPL | 0x000a40 | `br_fdb_clear_offload` |
| 5 | GPL | 0x000ba8 | `br_fdb_find_port` |
| 6 | GPL | 0x000c60 | `br_fdb_find_port_hold` |
| 7 | GPL | 0x014900 | `br_fdb_find_vid_by_mac` |
| 8 | GPL | 0x005060 | `br_forward_finish` |
| 9 | GPL | 0x004200 | `br_handle_frame_finish` |
| 10 | GPL | 0x00e4e0 | `br_multicast_enabled` |
| 11 | GPL | 0x00e4ec | `br_multicast_has_querier_adjacent` |
| 12 | GPL | 0x00ebd0 | `br_multicast_has_querier_anywhere` |
| 13 | GPL | 0x00e550 | `br_multicast_list_adjacent` |
| 14 | GPL | 0x00f5cc | `br_multicast_router` |
| 15 | GPL | 0x005dc0 | `br_port_flag_is_set` |
| 16 | GPL | 0x013e00 | `br_vlan_enabled` |
| 17 | GPL | 0x01422c | `br_vlan_get_info` |
| 18 | GPL | 0x013ec0 | `br_vlan_get_proto` |
| 19 | GPL | 0x013ee0 | `br_vlan_get_pvid` |
| 20 | GPL | 0x013e0c | `br_vlan_get_pvid_rcu` |
| 21 | GPL | 0x000008 | `nf_br_ops` |

证据文件：`$D/rea/official_export_table.txt`、`$D/rea/export_sections.txt`。

### 2.3 函数语料与地址换算

REA `decompile_all` 语料：`/home/free/xg-040g-md/fwdfast_rea/work/pseudocode/lib__modules__5.6.3__net__bridge__bridge2.json` 与 `…/functions/`（1,374 个函数落盘；target_sha256 与官方 .ko 一致）。Ghidra 装载地址 = `.ko` 符号值 + **0x101d40**（.text 段基址），已用多个导出反推一致：

| 官方导出（值地址） | 语料函数地址 | 语料路径 |
|---|---|---|
| `br_handle_frame_finish` (0x4200) | **0x105f40** | `functions/0x105f40.c` |
| `br_forward` (0x55e0) | 0x107320 | `functions/0x107320.c` |
| `br_fdb_find_port_hold` (0xc60) | **0x1029a0** | `functions/0x1029a0.c` |
| `br_fdb_add_or_refresh_by_netdev` (0x2aa0) | **0x1047e0** | `functions/0x1047e0.c` |
| `br_fdb_find_vid_by_mac` (0x14900) | **0x116640** | `functions/0x116640.c` |
| `br_fdb_find_port` (0xba8) | 0x1028e8 | `functions/0x1028e8.c` |

`br_fdb_find_port_hold` 伪代码与 `br_fdb_find_port` 同型（`netif_is_bridge_master` 检查 + FDB 查找），差别仅在返回前对端口 `dev_hold()`；`br_fdb_find_vid_by_mac` 遍历 `br->fdb_list`、按 MAC 匹配、写出 `vid` 并 `dev_hold()`；`br_fdb_add_or_refresh_by_netdev` 对非桥端口打印并返回 `-EINVAL`，否则进入 FDB add/refresh 路径（非连续体，REA 标注 terminal-call 限制）。

### 2.4 官方导入面（链接期依赖）与无 tracepoint

REA 后 `nm -u`（交叉核对，`$D/rea/official_imports.txt`），官方 bridge2.ko 共 241 个 UND，其中：

- **packet_hook 家族 13 个**：`custom_packet_hook_rx`、`fast_path_get_stats64`、`fast_path_rx_noinvalidate_nostats`、`fast_path_tx`、`fast_path_tx_slow`、`fp_global`、`log_message`、`packet_hook_send`、`packet_hook_send_raw`、`per_cpu_fp_state`、`register_fast_path`、`skb_bin_state`、`unregister_fast_path`；
- **switch.ko 符号 2 个**：`switch_sched_mc_flood_update`、`per_cpu_xmit_switched`（官方 `/lib/modules/5.6.3/drivers/net/switch.ko` 中定义并导出，交叉核对）；
- `per_cpu_port`（官方 vmlinux 导出）、`llc_mac_hdr_init`、`stp_proto_register`/`stp_proto_unregister`；
- **bridge tracepoint 引用 0 条**（`__tracepoint_*`/`__traceiter_*` 计数 0）。

### 2.5 官方装载顺序证据与裁定

- 官方 `modules.dep.system`（rootfs `/lib/modules/5.6.3/modules.dep.system`）含 `bridge2`（无模块内依赖行）、`switch: packet_hook phy_helper`、`phy_helper: flash`、`packet_hook` 等条目；官方 rootfs 中 `bridge2` 与 `switch`/`packet_hook` 同属启动模块集。
- **链接期依赖是硬证据**：官方 bridge2.ko 导入 `switch_sched_mc_flood_update`/`per_cpu_xmit_switched`（switch.ko）和 13 个 packet_hook 符号，因此官方内核加载器必须先解析 packet_hook、phy_helper、switch，**bridge2 的官方位置在 switch 之后**。
- 裁定：Boot #49 装载序列 = `packet_hook → phy_helper → switch → bridge2 → air_en8811h → en7581_fp → xt_misc → cls_fw → ebtables → ebtable_filter → ebtable_nat → portinfo`（xt_misc 与其余独立项按既有序列；DTB bootargs 已按此重写）。
- 说明：官方 initrd 的 insmod 清单本身未在语料中恢复（待证），上述顺序由**官方二进制链接依赖**推出，并以本波 QEMU 生产顺序启动实测（§6.4）。

---

## 3. 依赖扫描与配置变更

### 3.1 构建级依赖（内核源码/Kconfig）

- `CONFIG_BRIDGE`（tristate）当前 `=y`；其 select：`LLC`、`STP`；依赖它的可见项：`BRIDGE_IGMP_SNOOPING`（y）、`BRIDGE_VLAN_FILTERING`（y）、`BRIDGE_MRP`/`BRIDGE_CFM`（n）、`BRIDGE_NETFILTER`（y）、`NF_TABLES_BRIDGE`/`NFT_BRIDGE_*`（m）、`BRIDGE_NF_EBTABLES*`/`BRIDGE_EBT_*`（m，共 21 项）。
- `NET_DSA=y`：`depends on BRIDGE || BRIDGE=n`；`net/dsa/port.c` 调用的 `br_get_ageing_time/br_mst_*/br_port_flag_is_set/br_port_get_stp_state/br_vlan_*` 在 `CONFIG_BRIDGE=n` 时由 `include/linux/if_bridge.h` 的静态桩替代（`#if IS_ENABLED(CONFIG_BRIDGE)`），**无链接阻断**；代价是 DSA 的 bridge offload 路径退化为桩（本板不使用 DSA，登记为 §8 待证）。
- 内核外引用扫描：除 `net/bridge` 自身与 `include/linux/if_bridge.h` 桩外，`=y` 消费者只有 DSA（桩化）；batman-adv/mlxsw/mscc 等均未启用。
- `CONFIG_BRIDGE=m` 被排除：会把 `NET_DSA` 降级为 m 并生成标准 `bridge.ko`，与“官方不构建标准桥”不符。

### 3.2 模块集 UND 扫描（交付 initrd）

对生产 initrd 全量 468 个 `.ko` 做 UND 扫描（6.18 路径 153 个、唯一哈希 111 个；5.6.3 路径 295 个；另对 18 个 live 模块逐一核对）：

- **官方 21 导出的消费者只有 1 个**：`ros/lib/modules/5.6.3/net/bridge/bridge2_netfilter.ko`（导入 `br_dev_queue_push_xmit`、`br_forward_finish`、`br_handle_frame_finish`、`nf_br_ops` 共 4 个）；
- **6.18 模块集合（含 18 个 live 模块）对 21 个导出与标准桥 26 个导出均为 0 导入**；
- 3 个 MikroTik 私有 helper 在交付模块集中**无消费者**（导出面按 R-01 保留，ABI 语义见 S-1）。

### 3.3 配置变更清单（34 行 diff）

`$D/prestate/dotconfig_bridge_n_changes.txt`：核心 `+# CONFIG_BRIDGE is not set`；级联关闭 `CONFIG_BRIDGE_NETFILTER`、`CONFIG_BRIDGE_IGMP_SNOOPING`、`CONFIG_BRIDGE_VLAN_FILTERING`、`NF_TABLES_BRIDGE/NFT_BRIDGE_*`、`BRIDGE_NF_EBTABLES*`、`BRIDGE_EBT_*` 等；`CONFIG_LLC=y`、`CONFIG_STP=y`、`CONFIG_NETFILTER_FAMILY_BRIDGE=y` 经 Kconfig 可见化后**保持为 y**（§4.2 S-1）。

### 3.4 Module.symvers 变化（新基线）

旧 `8d6da9db…` → 新 `00124fcf…`（565,007 B）：**47 删除 / 0 新增**：

- 26 个 net/bridge 导出（25 个 `br_*` + `nf_br_ops`）；
- 15 个 bridge tracepoint 相关导出（`__tracepoint_*`/`__traceiter_*`/`__SCK__tp_func_*`）；
- 6 个 ebtables 模块导出（`ebt_do_table`、`ebt_register_table`、...）——`ebtables.ko` 本身不再由内核构建。

**无任何保留符号的 CRC 变化**（导出值均不变），这是 17 个既有模块对 #146 重建仍逐字节一致的前提。

---

## 4. 实现

### 4.1 模块树（`$R/bridge2`，唯一规范件）

- 由 `$K/net/bridge/`（6.18 + RouterOS vendor 修改）抽取 40 个 `.c/.h`，新增 `bridge_trace.c`，共 41 源文件 + `Makefile`；`br_netfilter_hooks.c`/`br_netfilter_ipv6.c` 不纳入（官方为独立 `bridge2_netfilter.ko`）。
- `Makefile` 关键：
  - `obj-m := bridge2.o`，对象表 = br/br_device/br_fdb/br_forward/br_if/br_input/br_ioctl/br_stp*/br_netlink*/br_arp_nd_proxy/fast_path/br_dhcp_snooping/br_sysfs_*/br_multicast*/br_mdb/br_vlan*/br_mst/br_switchdev/br_nf_utils/bridge_trace；
  - `ccflags-y += -DCONFIG_BRIDGE=1 -DCONFIG_BRIDGE_IGMP_SNOOPING=1 -DCONFIG_BRIDGE_VLAN_FILTERING=1`（`br_private.h` 包含 `<linux/if_bridge.h>`，`CONFIG_BRIDGE=n` 时该头退化为静态桩会与自身定义冲突；子选项保持 vendor 的 VLAN/multicast 行为）；
  - 不定义 `CONFIG_BRIDGE_NETFILTER`（避免 `sk_buff`/skb_ext 视图与内核不一致；官方 netfilter 分离）。
- 源码与内核树的必要差异：
  1. `br_fdb.c`/`br_multicast.c`：把 `#include "br_private.h"` 前置到 `<trace/events/bridge.h>` 之前——后者以 `../../../net/bridge/br_private.h` 相对路径引入内核树副本，会因同名 include guard 抢先屏蔽本模块头（曾导致 `-Wmissing-prototypes` 告警与“模块实际编译于内核树副本”的隐患）；修正后模块严格编译于自身规范树。
  2. `bridge_trace.c`：`#define CREATE_TRACE_POINTS` + `<trace/events/bridge.h>`，在模块内实例化 bridge tracepoints（S-1）。
  3. 导出面对齐：新增 3 个 helper + `EXPORT_SYMBOL_GPL`；`br_forward` 由 GPL 改为**普通** `EXPORT_SYMBOL`；移除官方没有的 8 个导出（`br_get_ageing_time`、`br_mst_enabled/get_info/get_state`、`br_multicast_has_router_adjacent`、`br_port_get_stp_state`、`br_switchdev_fdb_find_port`、`br_vlan_get_info_rcu`）。

### 4.2 导出面奇偶校验（ours vs official）

- 条目数：两者均 1（`__ksymtab`）+ 20（`__ksymtab_gpl`）；`__ksymtab_strings` 均 466 B。
- 名称+flavor 集合 diff **0 行**（`$D/rea/export_parity.diff`）；条目顺序亦一致。
- 模块级 REA `inspect_kernel_module`（ours）：evidence `ev_2f3f4fc1e41f56fe346a1f4d4f748807d434b3d9493c3270992049a867515457`。
- modinfo 差异（S-1）：ours 无 `version=2.3` 与 `intree=Y`（`CONFIG_MODULE_STRIPPED=y` 使 `MODULE_VERSION` 被 `MODULE_INFO_STRIP`；外部模块构建不产生 `intree=Y`），另有 6.18 必需的 `import_ns=NETDEV_INTERNAL`；`name/alias/license/depends/vermagic` 齐备。

### 4.3 S-1 偏差登记

| 编号 | 偏差 | 证据/理由 | 回退 |
|---|---|---|---|
| `S1-WP12S11R7-BR2-01` | `net/llc/Kconfig`、`net/802/Kconfig`、`net/netfilter/Kconfig` 各加 1 行 prompt，使 `LLC`、`STP`、`NETFILTER_FAMILY_BRIDGE` 在 `CONFIG_BRIDGE=n` 后仍可选并设 `=y` | bridge2.ko 链接期需要 `llc_mac_hdr_init`、`stp_proto_register/unregister`；`NFPROTO_BRIDGE` hook family 是 ebtables/桥防火墙的前提（官方内核必然具备）。隐藏符号失去 selector，无法在 .config 直接设置 | 反向 patch + 删除三项 config；`$D/kernel_patch/0001-kconfig-bridge2-module-deps.patch`（`80ac502a…`） |
| `S1-WP12S11R7-BR2-02` | bridge tracepoints 在模块内实例化（`bridge_trace.c`） | 上游在 `net/core/net-traces.c` 以 `IS_ENABLED(CONFIG_BRIDGE)` 实例化；`CONFIG_BRIDGE=n` 后 15 个 tracepoint 导出消失，6.18 bridge 源码的 `trace_br_*()` 会 UND。官方 5.6.3 bridge2.ko 无 tracepoint 引用（REA 后 `nm` 交叉核对 = 0）；本偏差只保留 6.18 源码的 tracing 能力，不是功能路径 | 删除 `bridge_trace.c` 并将 trace 调用降为 no-op |
| `S1-WP12S11R7-BR2-03` | 3 个 MikroTik 私有 helper 的实现 | `br_fdb_find_vid_by_mac`：逐字移植 PONWRT 6.12 补丁 `0606-1-qca-nss-ecm-bridge-…` 的实现（遍历 `br->fdb_list`、MAC 匹配、写 vid、`dev_hold`），与官方伪代码一致；`br_fdb_find_port_hold`：按官方伪代码（`netif_is_bridge_master` + FDB 查找 + `dev_hold`）实现；`br_fdb_add_or_refresh_by_netdev`：官方伪代码只显示“非桥端口→-EINVAL；否则进入 FDB update 路径”，6.18 以 `br_port_get_check_rcu()`+`br_fdb_update()` 实现，第 4/5 参数按官方 5 参伪代码推定为 `u16 flags`/`extack`；交付模块集无消费者（UND 扫描 0），精确 ABI 语义**待证** | 删除 3 个导出/函数；不影响本波交付行为 |
| `S1-WP12S11R7-BR2-04` | modinfo 缺 `version=2.3`/`intree=Y` | `CONFIG_MODULE_STRIPPED=y` 与外部模块构建的既有配置结果；不影响导出面/行为 | 关闭 `CONFIG_MODULE_STRIPPED`（全局影响）或改用 `__MODULE_INFO(version,…)`（不建议） |
| `S1-WP12S11R7-BR2-05` | bridge2.ko 不含 `br_netfilter_hooks`；`CONFIG_BRIDGE_NETFILTER` 随 `BRIDGE=n` 关闭 | 官方把桥 iptables 钩子分离为 `bridge2_netfilter.ko`（官方 rootfs 存在该 .ko）；本波只做 bridge2。桥 iptables 过滤在 #146 上暂缺，ebtables 核心仍可用（§6.4） | 后续波把 `br_netfilter_hooks.c` 作为独立模块移植（官方结构） |
| `S1-WP12S11R7-BR2-06` | 6.18 源码 `br_multicast.c` 的 `switch_sched_mc_flood_update()` 调用仍是 TODO | 官方 bridge2 链接期导入该符号并调用（官方 GPL 源 6 处调用）；本移植在 6.18 树内无该 API 时被注释。现 switch.ko 已导出该符号，可后续恢复；本波不扩大范围，Boot #49 仍按官方顺序（switch 先于 bridge2）装载 | 恢复调用 + `KBUILD_EXTRA_SYMBOLS=switch/Module.symvers` + 重跑门禁 |

---

## 5. 构建记录

### 5.1 内核 #146

- 配置：`CONFIG_BRIDGE=n` + §4.3 S-1-01 三处 Kconfig；`make ARCH=arm64 CROSS_COMPILE=aarch64-openwrt-linux-musl- olddefconfig`（OpenWrt GCC 14.4.0）后 config diff 34 行（`$D/prestate/dotconfig_bridge_n.diff`）。
- 构建配方：`make -C $K ARCH=arm64 CROSS_COMPILE=$T/bin/aarch64-openwrt-linux-musl- -j12 Image.gz modules`；`BUILD_RC=0`。
- 身份：
  - `.version = 146`；banner `Linux version 6.18.60 … #146 SMP Sat Dec 5 22:06:57 CST 2026`；
  - `Image.gz = b73a1054b89991d22531066a2ed8c62d068a704830e765525d7b52f78ea2c8b3` / 17,088,750 B；
  - `System.map = 605cb5c1a9dc63a19cd529a57ca7bc52103a3ff53050ddc0338a5e0b2c76c48b` / 2,969,272 B；
  - `.config = 25e57caaf42b189a7eaac81e9c45098f4776e482ff2111cb663386707eab0964`；
  - System.map 无 `br_handle_frame/br_add_bridge/br_forward` 符号；`Module.symvers` 仅存 `br_ip6_fragment`（IPv6，与桥无关）。
- 备注：首次误用宿主编译器 `olddefconfig` 造成工具链符号漂移，已用备份 `.config` 复原并以 OpenWrt 工具链重跑；最终 diff 仅桥相关 34 行。

### 5.2 Module.symvers 新基线登记

- `$D/SYMVERS_BASELINE.k146.txt` + `$D/Module.symvers.k146.baseline`：
  - **`00124fcfb2ab4d3896b38c84c1b10723ad74e3ba3fd2828a9a6f2a677a4b6c2a` / 565,007 B**；
  - 旧基线 `8d6da9db…`；delta 47 删除 / 0 新增（§3.4）；
  - 构建全程（含外部模块 modpost）复核该哈希不变；后续单模块构建应备份/恢复并以此为准。
- **Boot #49/后续波需同步**：板级 G1 脚本中的旧保护值 `8d6da9db…` 必须替换为本基线（本波未改 Boot #48 目录）。

### 5.3 bridge2.ko

- 构建：`make -C $K M=$R ARCH=arm64 CROSS_COMPILE=aarch64-openwrt-linux-musl- modules`；`rc=0`，无告警/无 UND（modpost 通过）；两次 clean 重建哈希一致（确定性）。
- 身份：`1937f1866a72da31bea012890a0eedaaafa2270d958717803a369b11ec5b6027` / 3,241,824 B；modinfo 见 §4.2；`__ksymtab` 12 / `__ksymtab_gpl` 240 / `__ksymtab_strings` 466。
- 说明：体积 3.24 MB 来自 6.18 全量 bridge 源码 + `CONFIG_DEBUG_INFO`（未 strip）；不影响装载。

### 5.4 全模块集重建（#146 基线）

- `build_all.sh` 已更新：`KDIR` 默认改为 `linux-6.18.60-realdev`；构建清单加入 `bridge2`（packet_hook 之后）；装载顺序注释改为官方派生顺序（packet_hook → phy_helper → switch → bridge2 → …）。
- 结果：17 个既有模块**逐字节不变**（17/17，含 packet_hook `315586dc…`、xt_misc `1b8bcb5c…`、phy_helper `7b366130…`、cls_fw、cls_linear、imq、pppoefp、l2tp、vxlan2、unicl、mpls_fp、traffic_gen、dot1x、romon、alder_eth 及 `$R` 版 switch/en7581_fp）；bridge2 新增。
- 生产特例（**不在 `$R` 常规树**）：
  - switch 生产件 = `$W/switch_work_c6/switch.ko` = `678f0e0d…` / 549,336 B（与 Boot #48 板级一致）；
  - en7581_fp 生产件 = `$W/en7581_fp_work_lag/en7581_fp.ko` = `9b87d899…` / 1,359,848 B；
  - 二者本次未替换；其导入的内核符号 CRC 在 #146 未变（symvers delta 0 新增/0 CRC 漂移），保持可装载。**审计发现**：`$R/switch`（`1803b466…`）与 `$R/en7581_fp`（`a2715681…`）不是板级生产树，后续构建须用上述 work 树。
- 完整哈希表：`$D/build/module_set_table.txt`；构建脚本哈希：`$D/build/build_script_hashes.txt`。

---

## 6. QEMU 验证（S-5）

环境：`qemu-system-aarch64 -M virt -cpu cortex-a53 -m 2048 -smp 2`；DTB `virt-qemu-2g2c.dtb`（`7c1859f6…`）；内核 #146 `b73a1054…`；initrd 见各节；`ros.insmod` 经 `/ros` 解析（`ROS_INSMOD_RESOLUTION.txt`）。

### 6.1 模块装载证明（生产顺序，官方位置）

- 生产 initrd `c3d878e3…`（= Boot #48 家族 initrd + `/ros/bridge2.ko` 与 `/ros/lib/modules/6.18.60/net/bridge/bridge2.ko`，其余成员逐字节不变）。
- 启动序列（console 原文，`$D/qemu/prod_order_module_proof.txt`）：
  `packet_hook → phy_helper → switch → bridge2 → air_en8811h → en7581_fp → xt_misc → cls_fw → ebtables → ebtable_filter → ebtable_nat → portinfo`，12 个模块全部装载；`/proc/modules`（新→旧）中 `bridge2` 位于 `switch` 之前，符合 LIFO，即 **bridge2 在 switch 之后装载**；
- `/sys/kernel/fp_bridge_active = 1`（bridge2 的 packet_hook `symbol_get` 全部成功）；`/ros/bridge2.ko` sha256 = `1937f186…`；
- `Unknown symbol` / `invalid module` / `exported twice` / `disagrees` 计数 **0**；无 Oops/panic/BUG。
- 结论：**bridge2.ko 在官方派生位置装载，无重复导出冲突，dmesg 干净**。

### 6.2 merge gate 四流程（0 FAIL）

| 流程 | 结果 | 证据 |
|---|---|---|
| gate（C19/C1/C2/C3/C4/C5/P4/Q1 + M*） | **12/12 PASS**；C19 42/0、C1 47/0、C2 11/0、C3 12/0、C4 11/0、C5 9/0、P4 23/0、Q1 34/0；M1 34/0 M3 12/0 M4 47/0 M5 11/0 M6 11/0 M7 9/0 | `qemu/gate_k146.log`、`qemu/qemu/combined_gate.json` |
| cli1（active-backup） | **23/23 PASS** | `qemu/cli1_k146.log`、`combined_cli1.json` |
| cli0（balance-rr） | **22/22 PASS** | `qemu/cli0_k146.log`、`combined_cli0.json` |
| hub（桥/VLAN/DHCP/IPv6/IT-BR-02） | **66/66 PASS** | `qemu/hub_k146_run2.log`、`combined_hub.json` |

- 装载清单（gate/cli）：`/packet_hook.ko,/bridge2.ko,/xt_misc.ko,/phy_helper.ko,/switch.ko,/wp12merge_gate.ko`；hub：`/packet_hook.ko,/bridge2.ko,/xt_misc.ko`。
- hub 的模块证明检查：`kernel_146`、`bridge2_loaded`、`bridge2_sha`、`bridge2_after_packet_hook`、`no_duplicate_export` 全 PASS（`qemu/qemu/module_proof.txt`）。
- 说明：merge gate 采用“最早安全位置”（packet_hook 后即 bridge2），因本移植 bridge2 不链接 switch 符号；官方位置证明由 §6.1 生产顺序启动单独给出。

### 6.3 IT-BR-02 V 序列（hub 内）

- V1：单次 `vlan-filtering=yes` → 桥 RUNNING、地址无 `I`、connected `DAc`、guest ping 2/2：**PASS**；
- V2（VLAN100 tagged/untagged + 后置地址）及 **5 次确定性重复**：**全部 PASS**；
- V5（bridge down/up + MTU 1400/1500 flap 后）：**PASS**；
- 判定：compact-notify 自愈路径在模块化后存活。

### 6.4 B-02 frame-types 矩阵 + 哨兵（PVC 软件路径）

- 环境：initrd `15002bc2…`（keep + 非可执行 `/ros/lib/b02_set_group`，启动后 `chmod 755`）；`ros.insmod=/packet_hook.ko,/bridge2.ko,/xt_misc.ko`；桥 `b02`（VLAN100 tagged=ether1/untagged=b02、VLAN1 untagged=b02、ingress-filtering=yes）。
- 矩阵（`$D/qemu/matrix_k146.json`）：all_tag +10 PASS；untag_tag +0 PASS；vlan_tag1 +10 PASS；vlan_prio0 +0 PASS；all_prio0 +10 PASS（**5/5**）。
- 哨兵（官方 `ABRCTL_SET_SWITCH_GROUP`，`b02_set_group`）：`0xffff`→+0 PASS、`0xffffffff`→+0 PASS、`0`→+10 PASS、`0xffff` 重复→+0 PASS（**4/4**）。
- 边界：QEMU `virt` 无 GSW 实体端口，PVC `ACC_FRM` 入口丢帧与真实 switch_group 只能板级验证（Boot #49 G3，§8）。

### 6.5 其它回归

- **ebtables 三件套**：`ebtables.ko`/`ebtable_filter.ko`/`ebtable_nat.ko`（未重建的 #142 期 6.18 构建）在 #146 上**装载成功**（生产顺序启动证据）；`NETFILTER_FAMILY_BRIDGE=y` 保证 `NFPROTO_BRIDGE` hook family 可用。
- **PPP/monitor 抽查**（B-02 实例）：`/ppp active print` 0.98 s（空表）；`/interface pppoe-client print detail` 0.29 s（无客户端）；创建 dialing 客户端后 `monitor … once` 30 s 返回 `status=disconnected`、`print detail` 30 s（无 PPPoE 服务器的会话超时语义，非内核回归）；guest 存活、dmesg 干净、PPP generic/PF_PPPOX 正常注册。
- **crash/告警扫描**：gate/hub/B-02 三份 console 仅命中 `printk: debug: ignoring loglevel`（"debug:" 被 `BUG:` 大小写不敏感匹配的假阳性），**0 Oops/panic/BUG/soft lockup**。
- **G2 36/36（官方奇偶）**：该门含 ATU/switch 寄存器/`wp12v_ioctl` 等 GSW 硬件语义，QEMU 无 GSW 实体，**不可在 QEMU 复现**；QEMU 以 hub 66/66（桥/VLAN/DHCP/IPv6 CLI 奇偶）作为桥面等价回归，G2 留 Boot #49（§7）。

---

## 7. Boot #49 备料（未上传 TFTP、未上板）

### 7.1 身份

| 对象 | sha256 | 大小 |
|---|---|---|
| kernel #146 `Image.gz` | `b73a1054b89991d22531066a2ed8c62d068a704830e765525d7b52f78ea2c8b3` | 17,088,750 |
| fdt（生产 DTB + bootargs 插入 `/bridge2.ko`） | `83ba0217c931c0115f9da549663cd678ee8fff9b0731c7c9ff303ab7d76f7d08` | 24,293 |
| ramdisk（生产 initrd + `/ros/bridge2.ko` ×2 路径） | `c3d878e301293eb7469bf39cae320330a3be84a384ecf63e6cad42e2f00d6968` | 116,771,640 |
| **FIT** `xg-md-fwdfast-p0-wp12s11r7-br2.itb` | **`b4729890bdc0ff38ec7029bddcf9b5723e493248b47fb1af6eba762438c554f2`** | 133,886,483 |
| bridge2.ko | `1937f1866a72da31bea012890a0eedaaafa2270d958717803a369b11ec5b6027` | 3,241,824 |
| Module.symvers 基线 | `00124fcfb2ab4d3896b38c84c1b10723ad74e3ba3fd2828a9a6f2a677a4b6c2a` | 565,007 |

- FIT 成员独立提取核对：member0=kernel `b73a1054…`、member1=fdt `83ba0217…`、member2=ramdisk `c3d878e3…`（`dumpimage -T flat_dt -p N`）。
- ITS：`$D/fit/xg-md-fwdfast-p0-wp12s11r7-br2.its`（`af07a432b8436ceceafe12e2b8b44bc6a583677f6d099eabea64716a48c978a9`），起点为 fpba FIT `6cd30b70…` 家族（同 load/entry `0x82000000`、fdt `0x8fc00000`、ramdisk `0x90000000`）。
- bootargs 关键项：`ros.insmod=/packet_hook.ko,/phy_helper.ko,/switch.ko,/bridge2.ko,/air_en8811h.ko,/en7581_fp.ko,/xt_misc.ko,/cls_fw.ko,/ebtables.ko,/ebtable_filter.ko,/ebtable_nat.ko,/portinfo.ko`（674 B < insb[256] 的 insmod 字段限制检查：`ros.insmod=` 值 155→167 B）。

### 7.2 板级门禁文本（中文，可直接粘贴台账）

- **G0 预检（PASS 条件）**：FIT `b4729890…`、kernel `b73a1054…`、initrd `c3d878e3…`、bridge2.ko `1937f186…` 身份一致；板卡断电可及；单飞锁；无并发 boot driver。
- **G1 模块装载（PASS 条件）**：串口/`/proc/modules` 顺序 `packet_hook → phy_helper → switch → bridge2 → air_en8811h → en7581_fp → xt_misc → cls_fw → ebtables → ebtable_filter → ebtable_nat → portinfo`；`bridge2` 在 `switch` 之后；`/sys/kernel/fp_bridge_active=1`；`dmesg` 中 `Unknown symbol|invalid module|exported twice|disagrees` = 0；`Module.symvers` 主机侧 = `00124fcf…`；`write-sect 0/0`。
- **G2 桥行为（PASS 条件）**：官方 CLI 建桥/加端口/`vlan-filtering=yes` 一次切换后桥 RUNNING、地址无 `I`、connected `DAc`、双向 ping；IT-BR-02 V 序列（V1/V2/V5 + 5 次 V2）；B-02 frame-types 矩阵 5/5 + 哨兵 4/4；ebtables 三件套 Live；`/ppp active print`、`/interface pppoe-client monitor … once` 秒级/预期语义；`/export` 对基线 0/0；0 crash。
- **G3 GSW 硬件（板级专属，QEMU 不可替代）**：PVC `ACC_FRM` 入口在 `frame-types=admit-only-untagged` 下对 tagged 帧丢帧（负向 +0）；`switch_group=0xffff` 哨兵仍丢弃；真实 group=0 让路；ATU/寄存器（G2 36/36 同型）与 C19/LAG 既有门禁。
- **终态**：断电 ≥32 s、ping 100% 丢包、单飞锁释放、power OFF。

---

## 8. 待证 / 遗留

1. **GSW 硬件路径**：PVC `ACC_FRM`、ATU、switch 寄存器、真实 `switch_group` —— QEMU 无 GSW，只能 Boot #49 G3 板级验证。
2. **`br_fdb_add_or_refresh_by_netdev` ABI 精确性**：官方 5 参伪代码的 param4/param5 语义按推断实现；交付模块集无消费者（UND 扫描 0）；如未来官方风格驱动导入，需 REA 调用点复核。
3. **bridge2_netfilter**：官方独立 `bridge2_netfilter.ko`；本波未移植，桥 iptables（非 ebtables）过滤在 #146 暂缺（S-1-05）。
4. **ebtables 独立模块化**：内核不再构建 `ebtables.ko` 家族；#142 期预编译件在 #146 验证可装载（§6.5），但长期应作为外部模块重建或恢复 Kconfig 依赖策略。
5. **DSA bridge offload**：`CONFIG_BRIDGE=n` 使 `NET_DSA=y` 走 `if_bridge.h` 静态桩；本板不使用 DSA，登记为配置代价。
6. **官方相对装载位置的完备性**：bridge2 在 switch 之后由官方链接依赖硬证；官方 initrd 的完整 insmod 清单未恢复，官方在 `phy_helper`/`packet_hook` 间的细分顺序仍待证（不影响本波顺序）。
7. **`switch_sched_mc_flood_update` 恢复**：官方 bridge2 调用该 switch.ko 导出（多播 flooding 编程）；本移植 TODO 未恢复（S-1-06），属既有功能缺口，非本波引入。
8. **Module.symvers 基线传播**：Boot #49 G1 与后续单模块构建脚本须把保护值从 `8d6da9db…` 更新为 `00124fcf…`（本波未改他人目录）。

---

## 9. 证据清单（相对 `$D/`）

| 路径 | 内容 |
|---|---|
| `prestate/` | 变更前 `.config/.version/Module.symvers.k144`、`net_bridge_manifest.txt`、`fast_path.c.k144`、`build_all.sh.before`、`dotconfig_bridge_n.diff/.changes` |
| `kernel_patch/0001-kconfig-bridge2-module-deps.patch` | LLC/STP/NETFILTER_FAMILY_BRIDGE 可见化（3 处 1 行） |
| `rea/` | 官方/我方 modinfo、ksymtab 段大小、21 导出表、导出 parity diff（0 行）、官方 UND 导入（含 packet_hook/switch 家族） |
| `build/` | `kernel_hashes.txt`、`Image.gz-k146`、`module_set_table.txt`、`module_set_hashes.txt`、`build_script_hashes.txt`、`artifact_hashes.txt`、`switch_rebuild_attempt.*` |
| `SYMVERS_BASELINE.k146.txt`、`Module.symvers.k146.baseline` | 新保护哈希与理由 |
| `qemu/` | `initrd-*.cpio`、`gate|cli1|cli0|hub_k146*.log`、`qemu/qemu/combined_*.json`、`qemu/qemu/module_proof.txt`、`matrix_k146.json`、`b02_*`、`prod_order_module_proof.txt`、`summary.txt`、脚本 `k1_merge_gate_k146.py`/`b02_matrix_k146.py`/`run_b02_k146.sh` |
| `fit/` | ITS、`dtb-k146-br2.dtb`（`83ba0217…`）、`xg-md-fwdfast-p0-wp12s11r7-br2.itb`（`b4729890…`）、`mkimage.log` |
| `tools/` | `mkinitrd_add.py`（newc 插入器，含 S_IFREG 修正说明） |
| `SHA256SUMS` | 本目录自校验（生成后 `sha256sum -c` 全 PASS） |

---

## 10. 哈希自校验

见 `$D/SHA256SUMS`。生成方式：`cd $D && find . -type f ! -name SHA256SUMS -print0 | sort -z | xargs -0 sha256sum > SHA256SUMS && sha256sum -c SHA256SUMS`（全 OK）。

（记录结束）
