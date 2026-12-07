# bridge2 fake-rtable metrics 裁定 + 晋级封装验证（Wave 4-B2 / #149）

- 日期：2026-12-07
- 波次：W4-B2（REA 裁定 + 封装 + 自有 QEMU 验证；**无上板、无 git、未改台账**）
- 生产 #147：未动（`Image.gz 1d9d8c86…`、`Module.symvers b2d2f7c8…`、`.config 3751ad06…`、`.version=147`）
- #149 scratch：`Image.gz 5402b2ba…`；本波未重建内核
- 判定：**PACKAGING-READY**

一句话结论：REA 证明官方 5.6.3 的 fake-rtable **metrics 存储**确为固定 1500/read-only，但官方**有效分片 MTU** 来自 `fake_mtu() = dst->dev->mtu`（即桥设备 MTU），因此「把 6.18 改成固定 1500」会引入新的可观测漂移；按任务 STOP 条款**不应用对齐补丁**，仅记录证据与反事实。封装侧把官方相对路径、双根视图、扁平层与依赖文件补齐后，xt_physdev/xt_misc/ebtables 三件的「空闲卸载→按需重载→数据面」闭环与 nf_tables 前置均在 QEMU 通过，晋级封装配方判定 PACKAGING-READY。

---

## 1. 结论速览

| 项 | 结果 | 关键证据 |
|---|---|---|
| 官方 fake-rtable metrics 事实 | **固定 1500 / read-only** | REA `bridge2.ko e492c37e…`：`br_netfilter_rtable_init@0x10f64c`、metrics 数组 `0x128550`、`[RTAX_MTU-1]=0x5dc`、指针 `0x128551` |
| 官方有效分片 MTU | **随桥设备 MTU**（非固定 1500） | `fake_dst_ops.mtu=0x10f640`：`ldr x0,[x0]; ldr w0,[x0,#0x228]; ret`；官方内核 `ip_do_fragment@0x67e4e0` 使用 `dst->dev->mtu`/`ops->mtu` |
| 是否应用 S-1 对齐补丁 | **否（STOP，documented-not-needed）** | 现网 1196/452 = 官方有效行为；反事实 1500/148 = 新漂移 |
| bridge2 源码 | **未改** | `$R/bridge2/br_nf_core.c 08c29884…`；21 导出 `Module.symvers 2362c43f…` |
| 保留/自动加载 parity | **PASS** | 卸载→重加规则→模块自动重载→physdev match→3/3 丢 |
| nf_tables 前置 | **PASS** | 用户态前装载；首条防火墙规则达内核（entries 5） |
| 封装 recipe | **已交付** | `promotion_packaging_20261207.md` + 机器表 + 启动参数 |
| 镜像/生产/纪律 | **合规** | 无上板/git/台账；#147 四项哈希未变；Windows 镜像 42 源文件 0-diff |

---

## 2. Metrics：REA 证据与裁定

### 2.1 官方对象

- 文件：`/home/free/xg-040g-md/fwdfast_rea/work/rootfs/lib/modules/5.6.3/net/bridge/bridge2.ko`
- sha256：`e492c37ed6e34279f7dc1750fb9a3f84a60d32b770044957425b629106e89ab7`
- 语料：`work/pseudocode/lib__modules__5.6.3__net__bridge__bridge2/`（REA/Ghidra 12.2 全量反编译）

### 2.2 函数级证据（REA）

| 证据 | 地址/值 | 语料/文件 |
|---|---|---|
| `br_netfilter_rtable_init` | 0x10f64c–0x10f67b | `functions/0x10f64c.c` sha256 `14b4ff4b7b3deb28e07f1527f371ccc2b0782449fe8187eed84c6755fd874b24` |
| refcnt 初始化 | `str w1,[x0,#0x108]`，w1=1 | REA instructions `instructions_10f64c.json` |
| `dst.dev = br->dev` | `ldr x2,[x0,#0x18]; str x2,[x0,#0xc8]` | 同上 |
| flags | `mov w2,#0x12; strh w2,[x1,#0x38]` = DST_NOXFRM\|DST_FAKE_RTABLE | 同上 |
| metrics 指针 | `ldr x0,0x10f680`（字面量=0x128550）→ `orr x0,x0,#1` → `stp x2,x0,[x1,#8]`，x2=0x129a40（fake_dst_ops），存储值 **0x128551** | `readbytes_10f680.json`；字面量池 0x10f680=`50 85 12 00`、0x10f688=`40 9a 12 00` |
| metrics 数组 | 基址 0x128550；`[0]=0`（RTAX_LOCK 槽）、`[1]=0x000005dc=1500`（`RTAX_MTU-1`）、其余 0 | `readbytes_128530.json`（sha256 `5d9407a7…`） |
| fake_dst_ops | 0x129a40：family=2；`mtu` 指针位于 +0x20 = 0x10f640 | `readbytes_129a40.json`（sha256 `e6435481…`） |
| `fake_mtu` | 0x10f640：`ldr x0,[x0]; ldr w0,[x0,#0x228]; ret` → `return dst->dev->mtu` | `functions/0x10f640.c` sha256 `3f44b5b63c3c17e285b8013af9b65596ddf7175cfb51c55a61ea1abab802c231` |
| 官方内核 `ip_do_fragment` | 0x67e4e0，Image726.elf sha256 `7d6c4071254dc57412d608873dd037d8188bfda438f7668a8fc2b307e5ec6b3e`；MTU 取 `dst->dev->mtu`（偏移 0x228）或 `(**(code**)(dst->ops+0x20))()`，**不读取 RTAX_MTU metrics** | `work/kernel726/pseudo_core/functions/0x67e4e0.c` sha256 `4cc10e0d3e03b4c29c19230929440d7b21f7de5138b0804d790d9ff4ffa967cd` |
| 官方 GPL 源 | `gpl/bridge2/br_nf_core.c`：`static const u32 br_dst_default_metrics[RTAX_MAX] = { [RTAX_MTU - 1] = 1500 };`；`dst_init_metrics(..., true)`；`fake_mtu` 返回 `dst->dev->mtu` | 官方随包源码 |

上游 v5.6.3 交叉核对（`git.kernel.org` stable v5.6.3，已存 `rea_evidence/metrics_563/`）：

- `include/net/ip.h` `ip_dst_mtu_maybe_forward()`：`!forwarding` 时 `return dst_mtu(dst)`；转发时 `return min(dst->dev->mtu, IP_MAX_MTU)`。
- `include/net/dst.h`：`dst_mtu(dst)` = `dst->ops->mtu(dst)`；`dst_init_metrics(..., read_only)` 只把低位置 1。
- `net/bridge/br_nf_core.c`：固定数组 + read-only；`fake_mtu` 返回 `dst->dev->mtu`。

### 2.3 我方 6.18 现状与漂移机理

- `$R/bridge2/br_nf_core.c` sha256 `08c298848ad2e983315d4eece8c2fdeb875f98d86651d29503d0a1b61e0b062e`：
  `dst_init_metrics(&rt->dst, br->metrics, false); dst_metric_set(&rt->dst, RTAX_MTU, br->dev->mtu);`
- 6.18 `include/net/ip.h` 的 `ip_dst_mtu_maybe_forward()` 在 `rt_pmtu` 后**无条件先读** `dst_metric_raw(dst, RTAX_MTU)`，命中即返回，不再与 `dev->mtu` 取 min。
- 我方 fake rtable 的 metric 等于 `br->metrics`，并由 `br_change_mtu()` 同步为桥 MTU；因此 6.18 有效分片 MTU = 桥 MTU，恰与官方 `fake_mtu` 有效行为一致。
- 若按「官方存储值」把 metric 固定为 1500/read-only，则 6.18 的 metric-first 路径会返回 1500，产生与官方 5.6.3 **不同**的可观测分片。

### 2.4 QEMU 实测（自有实例）

场景：`br0 MTU 1200`、端口 `ether1/ether3 MTU 1500`、`bridge-nf-call-iptables=1`；注入 1628 B IPv4（ICMP payload 1600 B，ident 0x1234）。

| 变体 | 片段（IP total / frag_off / MF） | 判定 |
|---|---|---|
| canonical bridge2 `adfb1157…`（当前冻结件） | 1196 / 0 / 1；452 / 1176 / 0 | 与官方有效行为一致（`fake_mtu=br->dev->mtu=1200`） |
| 反事实：固定 1500/read-only metrics（scratch `2e7c0d74…`） | 1500 / 0 / 1；148 / 1480 / 0 | 6.18 metric-first 生效，产生新漂移 |

证据：`work/kernel149/w4b2/evidence/row_metrics_final2.txt`、`row_metrics_counterfactual1500.txt`。

### 2.5 裁定

按任务条款「若 REA 表明官方行为是有条件的，则 STOP 并记录证据而不是打补丁」：

- **不打补丁**；`$R/bridge2` 源码与冻结身份保持 `08c29884…` / 21 导出 `2362c43f…` 不变。
- 不需要 S-1 豁免条目（未发生变更）；拟议 diff 仅作为记录，见 §2.6，**未应用**。
- 反事实 scratch 件 `metrics_scratch/bridge2/bridge2.ko` = `2e7c0d749577710a50c0fd5ae69ad4d0a7b69dc78a49d3c6cac4d70e56a5e015`（3,282,744 B），其 `Module.symvers` 仍为 `2362c43f…`、21 导出逐名一致；仅用于本报告证据，**不进入晋级**。

### 2.6 拟议 diff（NOT APPLIED）

```diff
+static const u32 br_dst_default_metrics[RTAX_MAX] = {
+	[RTAX_MTU - 1] = 1500,
+};
+
 void br_netfilter_rtable_init(struct net_bridge *br)
 {
 	struct rtable *rt = &br->fake_rtable;
 
 	rcuref_init(&rt->dst.__rcuref, 1);
 	rt->dst.dev = br->dev;
-	dst_init_metrics(&rt->dst, br->metrics, false);
-	dst_metric_set(&rt->dst, RTAX_MTU, br->dev->mtu);
+	dst_init_metrics(&rt->dst, br_dst_default_metrics, true);
 	rt->dst.flags	= DST_NOXFRM | DST_FAKE_RTABLE;
 	rt->dst.ops = &fake_dst_ops;
 }
```

---

## 3. 保留/自动加载 parity：官方行为与封装实现

### 3.1 官方证据（REA / 官方源码）

- 官方 `nova/bin/net`（sha256 `fc7ab1e5a2ac23ad363a9239bd15ca71440932f12adda264653d894be9029c95`）的 rodata 模块路径表（REA read-bytes 0x186f00/0x187700）含：
  `kernel/net/netfilter/xt_physdev.ko`（REA 地址 0x187839）、`kernel/net/bridge/netfilter/{ebtables,ebtable_filter,ebtable_nat}.ko`、`kernel/net/sched/sch_htb.ko`、`net/sched/cls_fw.ko`、`drivers/net/imq.ko` 等。
- 装载助手 `FUN_0002a134`（0x2a134）：先 `kernel/net/ipv4/netfilter/<name>.ko`，再 `kernel/net/netfilter/<name>.ko`；`FUN_0002a0f0` 拼 `kernel/net/netfilter/`；`FUN_000293ec`（0x293ec）打印 `load module` 并调用 libumsg `insmod`。
- `lib/libumsg.so`：`insmod()`（0x52c40）拼 `/lib/modules/<uname.release>/` + 相对路径，`finit_module(fd, opts, 0)`；`rmmod()`（0x51cec）对模块名去路径/去 `.ko`、`-`→`_` 后 `delete_module(name, 0x880)`。
- 卸载：net 的 `FUN_000e75fc`（unloadAll）按 `FUN_000e11b8` 构造模块路径并 `rmmod`；moduler 的 `FUN_0002707c` 对 EBUSY 重试 10 次 × 100 ms。
- 因此官方模型是：**规则删除→引用归零→用户态 rmmod；规则重加→按官方相对路径 insmod**，而非把模块钉住常驻。

### 3.2 我方封装与归因

- W2-D3 失败根因：initrd 在 `ros/lib/modules/6.18.60/kernel/net/netfilter/` 下追加文件但**缺父目录条目**，newc 解包静默跳过；`net/netfilter/` 副本不是 net 期望的 `kernel/` 路径。
- 本波修复：各目标路径**先加目录条目再加文件条目**；同时补齐 `/ros/lib/modules/6.18.60/<官方相对路径>`、`/lib/modules/6.18.60/<官方相对路径>`、两处扁平层、`modules.dep.system` 与 `modules.dep`。
- 归因实验（QEMU）：
  1. 正常：删除 physdev 规则→`/proc/modules` 无 xt_physdev；重加规则→模块自动加载且 `iptdump` 显示 `match physdev in=eth2`。
  2. 负例：移走 `/ros/lib/modules/6.18.60/kernel/net/netfilter/xt_physdev.ko`→重加规则失败（无模块、无 match）；恢复文件→成功。
  结论：重载由官方 net 的 chroot 相对路径 `finit_module` 完成，路径与父目录是根因，不是「无法 modprobe」。
- 扁平层：compat 侧 OpenWrt kmodloader（ubox 源 `kmodloader.c`）只 glob `<folder>*.ko`；`get_module_path(name)` 在非文件参数时用 `<folder>/<name>.ko`。故在 `/lib/modules/6.18.60/<name>.ko` 与 `/ros/lib/modules/6.18.60/<name>.ko` 放扁平副本，覆盖内核 request_module/`/sbin/modprobe` 路径；实测 `rmmod→/sbin/modprobe` 对 xt_misc 与 ebtables 三件成功（未扁平化时 rc=255）。

### 3.3 QEMU 行

| 行 | 动作 | 结果 |
|---|---|---|
| R2 | 删除 `in-bridge-port` 规则 | `xt_physdev`/`xt_misc` 立即消失（net rmmod） |
| R3 | 重加规则 | 模块重载；`match physdev in=eth2` 安装；规则计数器随后命中 |
| R4 | IPv4 帧 3 发 | 3/3 丢（peer2 无收帧）；负例（无规则）3/3 转发 |
| R5 | xt_misc `rmmod`→`/sbin/modprobe` | 扁平层重载成功 |
| R6 | ebtables 三件 `rmmod`→`/sbin/modprobe` | 按 `ebtables→ebtable_filter/nat` 依赖重载成功 |
| R7 | 归因负例/恢复 | 失败→恢复，闭环 |

证据：`w4b2/evidence/final_physdev_*.txt`、`physdev_*.txt`、`flat_reload_final.txt`、`reload_xtmisc_ebt.txt`、`physdev_negpath.txt`、`physdev_pospath.txt`。

---

## 4. nf_tables 前置

- 6.18 `nf_tables` 为模块；官方 5.6.3 无 `nf_tables.ko`（内建）。
- 配方将 `/nf_tables.ko` 放在 `ros.insmod` base 段（用户态启动前），位于 bridge2_netfilter 之后。
- QEMU：启动后首条 `/ip/firewall/filter add chain=forward action=drop` 后，`iptdump` 显示 IPv4 filter 表 5 条目（4 默认 + 1 新规则）；`nf_tables` 在 `/proc/modules`。证据：`nft_preload2.txt`、`nft_preload_iptdump.txt`。

---

## 5. 晋级封装配方（摘要）

完整配方见 `promotion_packaging_20261207.md`；机器可读件：

- `promotion_module_list_20261207.txt` sha256 `82b30f358445f8b54fee94bb46d61a7be8fb46470f0c63af9b1548973ecf6249`
- `promotion_bootargs_20261207.txt` sha256 `934ec793c0b83306fe718e2fac51e856e975d6b7b4e68efe82f9579a7fb3d359`
- 推荐启动参数：
  - `ros.insmod` = 216 B（15 个 canonical 模块；base）
  - `ros.insmodlate` = 80 B（7 个模块；`ros.insmoddelay=1`）
  - 每值 <255 B；全部 canonical 文件名；`bridge2` 在 `switch` 后、`bridge2_netfilter` 在 `bridge2` 后、`nf_tables` 在用户态前。
- 模块树：`/ros/<name>.ko`、`/ros/lib/modules/6.18.60/<官方相对路径>`、`/lib/modules/6.18.60/<官方相对路径>`、双根扁平层、`modules.dep.system`、`modules.dep`。
- 本波产物：`initrd-w4b2-promo.cpio` sha256 `4403234e4bec05192838555c7d5bdc2655ca1d71449f4b97e567b02afcae3221`（193,670,744 B，1,341 成员；由 `w4b2_pack.py 580345f3…` 生成）。

---

## 6. 验证矩阵汇总

| # | 行 | 结果 | 证据 |
|---|---|---|---|
| R1 | 启动健康（22 交付模块 + roscompat；0 Oops/WARN） | PASS | `evidence/modules_boot.txt`、`boot_flat_check.txt` |
| R2 | nf_tables 首配达内核 | PASS | `nft_preload2.txt` |
| R3 | physdev 卸载 | PASS | `final_physdev_remove.txt`、`physdev_after_remove.txt` |
| R4 | physdev 自动重载 + match | PASS | `final_physdev_add1.txt`、`final_physdev_add2.txt` |
| R5 | physdev 数据面（丢/转发/计数） | PASS | `physdev_drop_ip.txt`、`physdev_forward_frames.txt`、`physdev_iptdump_after_drop.txt` |
| R6 | xt_misc 扁平层重载 | PASS | `flat_reload_final.txt` |
| R7 | ebtables 三件扁平层重载 | PASS | `flat_reload_final.txt`、`flat_modprobe_test.txt` |
| R8 | 路径归因（负例/恢复） | PASS | `physdev_negpath.txt`、`physdev_pospath.txt` |
| R9 | canonical metrics（1196/452） | PASS（官方有效 parity） | `row_metrics_final2.txt`、`row_metrics_w4b2.txt` |
| R10 | 反事实固定 1500（1500/148） | INFO（证明补丁会漂移） | `row_metrics_counterfactual1500.txt` |
| R11 | 封装件哈希/目录/依赖文件 | PASS | `promotion_module_list_20261207.txt`、`metrics_packaging_20261207_hashes.txt` |
| R12 | 生产 #147 未动 / 镜像 0-diff / 纪律 | PASS | `metrics_packaging_20261207_hashes.txt`；Windows 镜像 42 源文件逐哈希一致 |

---

## 7. 关键路径与哈希索引

- REA 证据目录：`$S/rea_evidence/metrics_563/`
  - `readbytes_128530.json 5d9407a7…`、`readbytes_10f680.json eb5b0583…`、`readbytes_129a40.json e6435481…`
  - `instructions_10f64c.json 2bcc24d6…`、`instructions_10f640.json b8ef038f…`
  - 上游 v5.6.3 源：`upstream_v5.6.3_include_net_ip.h 08c59fea…`、`upstream_v5.6.3_include_net_dst.h 4b564992…`、`upstream_v5.6.3_include_net_dst_ops.h 6da80abc…`、`upstream_v5.6.3_net_bridge_br_netfilter_hooks.c a0b02f32…`、`upstream_v5.6.3_net_bridge_br_nf_core.c 00f94d93…`
- 官方语料：`work/pseudocode/lib__modules__5.6.3__net__bridge__bridge2/functions/{0x10f64c,0x10f640}.c`；`work/kernel726/pseudo_core/functions/0x67e4e0.c`
- 本波证据：`work/kernel149/w4b2/evidence/`（40+ 文件，逐文件哈希见 `$S/metrics_packaging_20261207_hashes.txt`）
- 封装件：`work/kernel149/w4b2/initrd/initrd-w4b2-promo.cpio 4403234e…`；`initrd-w4b2-metrics1500.cpio 09987f6c…`（仅证据）
- 生产 #147 收尾：`Image.gz 1d9d8c86…`、`Module.symvers b2d2f7c8…`、`.config 3751ad06…`、`.version` 内容 147（`5c862790…`）

---

## 8. 待证 / 交接

1. **真机上板**：真实 lan 口/真实 switch 下复跑 R1–R9；本波仅 QEMU。
2. **ebtables 数据面**：属 W4-B1 交付集；本波不宣称 ebtables 规则下发通过，只证明三件可装载/重载。
3. **扁平层正式形态**：是否用 5 份副本、或 bind/symlink；需真机 init 与 kmodloader 复核。
4. **moduler 按需装载路径**：本波提供 `modules.dep.system` 并静态核对；未触发 moduler 实际装载请求。
5. **模块签名/安全启动**：如后续开启需签名链。
6. **metrics 若主 agent 仍要求存储级对齐**：必须同时修改 6.18 的 metric-first 取值（或在 fake rtable 上让 dst_mtu 优先），否则 1500/148 漂移；本波不建议。

---

## 9. 纪律复核

- 真板、relay、串口容器、TFTP、板锁：**零操作**；仅自有 QEMU 实例（端口 239xx，socket 在 w4b2/qemu），未触碰 W4-B1 与永久 AX3 QEMU（PID 1382）。
- git：**零操作**；台账未改。
- 官方文件：只读；未修改。
- 生产内核树 `$K`：只读；收尾四项哈希与 §开头一致。
- `$R/bridge2`：**未改源码**；`br_nf_core.c 08c29884…`、`Makefile 4d49966b…`；Windows 镜像 42 源文件 0-diff，无构建产物。
- ebtables 三件：构建源在 13:11 被第三方重编为 `1592813b…`，本波已按 W2-D3/manifest 固定值 `332834e5/719b5f83/1da822e6` 注入 initrd，避免混入并发波次产物。

---

（完）
