# GAP-FIX R-HLP 报告 — 6.18 恢复 5.6.3 按 tuple 自动 conntrack helper 分配（2026-12-10）

- 波次：R-HLP（W-NF2 报告 §6.3/§9.3 提出的内核侧机制缺口；G15 helper 家族与官方 `service-port` 语义的前置）
- 项目：XG-040G-MD（Airoha EN7581），官方 RouterOS 7.26beta7 用户态 + 我方内核 6.18.60（基线 #149）
- 服务器工作根：`/home/free/xg-040g-md/fwdfast_rea`
- 波次目录（规范）：`work/fwdfast_kmod/realdevice_merge/staging/wp12/pon_campaign/gap_fix_20261210_work/RHLP/`
- 起点：W-NF2 `gapfix_GNF2_20261210.md`（sha256 `8871b7e5…`）§6.3「6.18 helper 附着语义变化」与 §9.3「前置阻塞」
- 约束：服务器端 REA（R-07）；S-1 内核修订程序；S-7 五步；无上板；无 git commit/push；QEMU 自有实例并清理；`build149/Module.symvers` 纪律
- 交付语言：中文（S-2）；Agent 简报英文

---

## 0. 结论摘要

| 项 | 结果 |
|---|---|
| 官方 5.6.3 语义（GPL 源） | 5.6.3 源码**仍含**按 tuple 自动分配：`nf_ct_lookup_helper()`（sysctl `net.netfilter.nf_conntrack_helper` 门控、每 netns 一次告警）、`__nf_ct_try_assign_helper()`、`init_conntrack` 无条件调用（`if (!exp)`）、`nf_conntrack_alter_reply()` NAT 后重查。stock 源模块参数默认 **false**。GPL 供应商 24 MB patch 未改 helper.c/默认值（`nf_ct_auto_assign_helper` 0 次命中）。 |
| 官方 7.26beta7 二进制（REA 裁决） | 官方 vmlinux `Image726.elf`（sha256 `2c79f464…`）**保留了该机制**，且把默认值改成 **true**：pernet init `0x669e64` 为 `strb wzr,[x0,#0xcb1] / ldrb w1,[x1,#0xbfc] / str w1,[x0,#0xccc]`，`0xa0ebfc` 字节 = **0x01**（REA read-bytes）。这与 GPL 7.25.1 源 `= false` 冲突 → 按 R-01 **以官方二进制为准：默认开启**。 |
| 匹配规则（REA） | 以 **reply tuple** 查找：比较 helper 注册 tuple 的 `src.u.all`（精确端口，mask 0xFFFF）、`src.l3num`、`dst.protonum`；u3 地址不参与（mask 全 0）。每个端口一条 helper 项（无区间）。证据：tuple 查找 `FUN_00669664`（0x669664）反编译；`__nf_ct_try_assign_helper`（0x669780）调用点为 `ct+0x58`。 |
| 官方 net 的 service-port 驱动 | 官方 `net` 只登记并 insmod helper 模块（`nf_conntrack_ftp/sip/h323/pptp/irc/rtsp/tftp` 等，W-NF2 语料 `0x2db34`/`0x2ac2c`），**不需要**写 sysctl：`nova/bin/net` 无 `nf_conntrack_helper` 字符串（REA string 搜索，见 `rea/search_net_*`），而官方内核默认=1，模块注册后即自动附着。 |
| 6.18 补丁 | 5 个内核文件、+152/−21；恢复 `nf_ct_lookup_helper`、`__nf_ct_helper_find`、tmpl 可空、`init_conntrack` 调用点、`nf_conntrack_alter_reply` 重查、`nf_conntrack_helper` 模块参数与 sysctl；**按 tuple 自动分配默认值=1（官方一致）**；模板/期望显式附着路径未改。每 netns 状态放在 `struct nf_conntrack_net`（net_generic）**而不是 `netns_ct`**，避免 `struct net` 布局位移破坏 build149 时代的 OOT 模块 ABI。 |
| 构建 | 内核 150pre：`Image.gz` sha256 `96e4ebd4c85d95af2d7a8f9d75cf8ad0133498fc29cdb5ee4f4605edad7e3945`；`Image` `33cf72f2…`；config 与 build149 **逐字节一致**（`160bf0e5…`，0 delta）；`build149/Module.symvers` 前后 `b2d2f7c8…` 0-diff。 |
| QEMU（S-5） | 正例：TCP/21 新连接自动附着 `helper=ftp`；FTP `PORT` 命令产生期望（`/proc/net/nf_conntrack_expect`：`297 l3proto=2 proto=6 src=10.0.2.2 dst=10.0.2.15 sport=0 dport=1025 ftp`）；反例：sysctl=0 → 不附着且打印官方一次性告警；`alter_reply` 重查 → 附着 `ftp`；**真实包路径**：内核 TCP 连接（主机监听 2121）产生已确认 conntrack，模块查得 `helper=ftp-2121`（`/proc` 中该流 TIME_WAIT）。全程 0 oops/WARN，tainted 始终 4096（仅 OOT）。 |
| 诚实 deferred | 官方 `net` 端到端 `service-port` 实流/NAT 上板验证（W-INTEG）；5.6.3 helper `.ko` 不能直接装 6.18，需逐 helper 6.18 重建（本波以 ftp 为探针，机制通用）；IPv6 helper 实流未单独测。 |

---

## 1. 方法与合规

1. **REA-first（R-01/R-07/S-10）**：官方二进制结论全部来自服务器端 REA 6.10.1 + Ghidra 12.2（`JAVA_HOME=tools/jdk25`、`GHIDRA_INSTALL_DIR=tools/ghidra_tmp/ghidra_12.2_PUBLIC`、`PATH` 加 `tools/node/bin:rea/bin:tools/jdk25/bin`）。官方内核镜像为既有的 `work/kernel726/Image726.elf`（sha256 `2c79f464b5857123443de79d5f8914e713441ae3d14deb6a0ffef4dc978baa86`）。
2. **GPL 源优先核对（S-7 ①）**：Windows 侧 `E:\project\ipq_router\fwdfast\gpl-7.25.1-src\mikrotik-gpl-7.25.1\2025-03-19\linux-5.6.3`（5.6.3 全源 + 24 MB `linux-5.6.3.patch`）。服务器 `/home/free/ros-work/linux-5.6.3` 与本 GPL 树对应文件逐字节相同（见 `gpl/server_5.6.3_sources_sha256.txt` 与本地哈希一致）。**行为仍以官方二进制 REA 裁决**；GPL 源用于逐处移植。
3. **S-1 程序**：本波是内核修订（非冻结模块），仍按 S-1 提交：逐处证据（GPL hunk/REA 函数）+ 豁免条目（§7）+ 独立可回退 patch（`src/rhlp_auto_helper_assign.patch`，回滚已实测验）。
4. **无板、无提交**：全程无上板；无 git commit/push。
5. **构建卫生**：在**独立** `work/kernel149/build150pre` + `linux-6.18.60-150pre-src` 构建；`work/kernel149/build149/Module.symvers` 计算 sha 前后均为 `b2d2f7c81da1dc42e8ec57c07081a56504f136dcf1211a874a24f853e3b2754b`，0-diff（`logs/` 记录）。
6. **QEMU 隔离**：自有 socket `/tmp/rhlp-console.sock`、端口 37932/37990/37991/37993/37994、MAC `52:54:00:12:34:7d`；未触碰 AX3/W16 等既有实例；冒烟后已 stop、删除 socket、关闭主机监听。
7. **工具链**：`/home/free/openwrt-ppe-nss/staging_dir/toolchain-aarch64_cortex-a53_gcc-14.4.0_musl`（`toolchain-15f71509c9`，与 build149 相同）。

---

## 2. S-7 ① 官方语义恢复

### 2.1 GPL 5.6.3 源码（port-from-source 依据）

`net/netfilter/nf_conntrack_helper.c`（sha256 `53b301b0…`）：

- L38–41：`static bool nf_ct_auto_assign_helper __read_mostly = false; module_param_named(nf_conntrack_helper, …);` 描述串 “Enable automatic conntrack helper assignment (default 0)”。
- L213–230 `nf_ct_lookup_helper()`：先查 `net->ct.sysctl_auto_assign_helper`；为 0 时若该 netns 未告警且 reply tuple 能匹配到 helper，打印一次
  “nf_conntrack: default automatic helper assignment has been turned off for security reasons and CT-based  firewall rule not found. Use the iptables CT target to attach helpers instead.” 并置 `auto_assign_helper_warned`；为 1 时返回 `__nf_ct_helper_find(&ct->tuplehash[IP_CT_DIR_REPLY].tuple)`。
- L233–290 `__nf_ct_try_assign_helper()`：`IPS_HELPER_BIT` 短路；tmpl 带 helper 时优先并置位；否则 `nf_ct_lookup_helper()`；`nf_ct_helper_ext_add()` 建 `NF_CT_EXT_HELPER`；已有不同 `help` 指针时清空放弃。
- L558–562 `nf_conntrack_helper_pernet_init()`：`auto_assign_helper_warned=false; sysctl_auto_assign_helper = nf_ct_auto_assign_helper;`。

`net/netfilter/nf_conntrack_core.c`（sha256 `aae0cd1a…`）：

- L1638–1639（`init_conntrack`）：`if (!exp) __nf_ct_try_assign_helper(ct, tmpl, GFP_ATOMIC);`（**tmpl 可为 NULL，不要求模板**）。
- L1897–1910 `nf_conntrack_alter_reply()`：写 reply tuple 后，若 `!ct->master` 且无期望，`__nf_ct_try_assign_helper(ct, NULL, GFP_ATOMIC)` 重查（NAT 改写后重新附着）。
- L2670：`nf_conntrack_helper_pernet_init(net)` 由 `nf_conntrack_init_net()` 调用。

`net/netfilter/nf_conntrack_standalone.c`（sha256 `080d361f…`）：L657–666 sysctl 项 `nf_conntrack_helper`（`proc_dointvec_minmax` 0..1，`.data=&init_net.ct.sysctl_auto_assign_helper`）；L1039 每 netns 覆盖 `.data`。

`include/net/netns/conntrack.h`（sha256 `5149ff78…`）：`bool auto_assign_helper_warned; int sysctl_auto_assign_helper;`。

**匹配规则**（`nf_conntrack_tuple.h`, `nf_ct_tuple_src_mask_cmp` + `__nf_ct_helper_find`）：mask 仅 `src.u.all=0xFFFF`，比较 helper 注册 tuple 的 `src.u.all`/`src.l3num`/`dst.protonum` 与 reply tuple；地址 u3 掩码为 0（不比较）。helper 由 `nf_ct_helper_init(l3num, protonum, name, default_port, spec_port, …)` 注册，`spec_port` 即被监听端口；多端口=多个 helper 项，不是区间。

**供应商 patch 核对**：`linux-5.6.3.patch`（sha256 `fb56d073…`）中 `nf_ct_auto_assign_helper`/`nf_ct_lookup_helper`/`auto_assign_helper` 命中数为 **0**，且无 `net/netfilter/nf_conntrack_helper.c` 的 diff 头；`nf_conntrack_core.c` 的全部 hunk 头（11 个）均与 helper 自动分配无关（`gpl/vendor_patch_no_auto_assign_change.txt`）。GPL 7.25.1 源为 **false**，与 7.26beta7 官方二进制 **true** 不一致（beta 与 7.25.1 GPL 发布差异；按 R-01 采二进制）。

### 2.2 官方 7.26beta7 内核 REA（Image726.elf，sha256 `2c79f464…`）

| 语义 | 官方地址/证据 |
|---|---|
| `__nf_ct_try_assign_helper` 存在且支持 tmpl=NULL | 符号 `__nf_ct_try_assign_helper` = **0x669780**；REA 反编译（本次 `rea/decomp_try_assign.json`；既有语料 `work/kernel726/pseudo_core/functions/0x669780.c`）：`IPS_HELPER_BIT` 检查；tmpl 非空才取 tmpl help；否则读 `net+0xccc`（sysctl）与 `net+0xcb1`（warned），调 `FUN_00669664(ct+0x58)`（reply tuple）查找并 `nf_ct_ext_add(ct,0,…)`。 |
| tuple 查找 | `FUN_00669664` = **0x669664**（`rea/decomp_helper_find_tuple.json`；语料 `0x669664.c`）：检查 `nf_ct_helper_count`（0xa0ebf8）→ 哈希 `((l3num<<8|protonum)^src.u.all)%hsize` → 遍历桶，比较 helper 的 `u.all`(+0x10)、`l3num`(+0x4a)、`protonum`(+0x5e) 与 reply tuple。 |
| 每 netns 初始化与默认值 | `nf_conntrack_helper_pernet_init`（无独立符号，Ghidra `FUN_00669e64` = **0x669e64**，`rea/decomp_pernet_init.json`）：反编译为 `*(u8*)(net+0xcb1)=0; *(u32*)(net+0xccc)=(u32)DAT_00a0ebfc;`；指令级（`rea/instr_pernet_store.json`）：`adrp x1,0xa0e000; strb wzr,[x0,#0xcb1]; ldrb w1,[x1,#0xbfc]; str w1,[x0,#0xccc]; ret`。**`0xa0ebfc` 以 1 字节读取**，REA read-bytes = `0x01`（`rea/read_bytes_a0ebfc.json`，bytes `01000000…`，evidence `ev_3c407f72…`，complete=true），inspect 显示为 1-byte data、READ 引用来自 `0x669e6c`（`rea/inspect_a0ebfc.json`）；REA xrefs 对 `0xa0ebfc` 仅返回 `0x669e6c` 一个引用（`rea/xrefs_data_a0ebfc.json`，evidence `ev_e261b2ba…`），即该字节唯一的读取点就是 pernet init。 |
| NAT 后重查 | `nf_conntrack_alter_reply` = **0x662264**（`rea/decomp_alter_reply.json`；语料 `0x662264.c`）：写 reply tuple（5×8B 到 ct+0x58..0x7f）；守卫 `ct->master==0 && (help==NULL || help->expectations 空)` → `__nf_ct_try_assign_helper(ct, 0, GFP_ATOMIC)`。 |
| 新建连接调用点 | `init_conntrack` = `FUN_00665464`（语料 `0x665464.c`）：期望处理分支后**无条件** `__nf_ct_try_assign_helper(ct, tmpl, GFP_ATOMIC)`（tmpl 参数可为 0）。 |
| 模块参数/sysctl 字符串 | REA search（`rea/search_nf_conntrack_helper.json`）：`0x856df8` = `nf_conntrack.nf_conntrack_helper`（内建模块参数命令行名）；`0x904bc8` = `nf_conntrack_helper`；`0x92901d` = `nf_conntrack.parm=nf_conntrack_helper:Enable automatic conntrack helper assignment (default 0)`；`0x92907c` = `…parmtype:bool`。注意：描述串仍写 “default 0”，**但 .data 初值为 1** —— 官方二进制自身的不一致，照抄。 |
| 告警串 | `__nf_ct_try_assign_helper` 反编译中 `printk(&DAT_009051f0)`；REA read-bytes `0x9051f0` 起包含上述官方告警全文（`rea/read_bytes_warnstr.json`，complete=true）。 |

REA evidence id（R-10 溯源）：pernet init `ev_1f09d6df…`；pernet 存储指令 `ev_9ae802ea…`；tuple find `ev_cfd95b64…`；try_assign `ev_0cb247bc…`；alter_reply `ev_a2c084bf…`；xrefs `ev_e261b2ba…`；read-bytes(0xa0ebfc) `ev_3c407f72…`；inspect(0xa0ebfc) `ev_a0ce0a14…`；字符串搜索 `ev_4431f876…`；warnstr `ev_b00edc37…`。

### 2.3 裁决

1. 官方**内核机制** = 5.6.3 上游机制（sysctl 门控、reply-tuple 查找、init/alter_reply 两处调用、每 netns 告警一次）。
2. 官方**默认值** = **true**（REA `.data` 字节 0x01 + pernet init 指令级读取），与 GPL 7.25.1 源 false 冲突；按 R-01 采用 **默认开启**。
3. `net` 侧无需改 sysctl：官方 `nova/bin/net`（sha256 `fc7ab1e5a2ac23ad363a9239bd15ca71440932f12adda264653d894be9029c95`）无 `nf_conntrack_helper` 字样（REA string 搜索 `rea/search_net_nf_conntrack_helper.json`：subject sha `fc7ab1e5…`，**0 命中**，evidence `ev_ee135f58…`；既有 REA 语料交叉核对 0 次命中，而 timeout 控制串存在：`rea/net_corpus_crosscheck.txt`）；官方 service-port 的语义 = 按配置 insmod 对应 helper 模块，内核默认自动附着。W-NF2 已用 REA 语料确认 `FUN_0002ac2c`/`FUN_0002db34` 仅登记（helper 名、nat 名、端口）表项。
4. 官方 rootfs `lib/modules/5.6.3/kernel/net/netfilter/` **无** `nf_conntrack.ko`/`nf_conntrack_helper.ko`（核心内建进 vmlinux），而 helper 家族 .ko 齐全（ftp/sip/h323/pptp/irc/rtsp/tftp + nat 对），见 `rea/official_nf_conntrack_builtin.txt`。

---

## 3. 6.18 恢复设计

### 3.1 6.18 与 5.6.3 差异（本补丁逐项对齐）

| 5.6.3 官方 | 6.18.60 现状 | 本补丁 |
|---|---|---|
| `nf_ct_lookup_helper()` 存在 | 已删除 | 重新实现（语义逐行对齐 5.6.3） |
| `__nf_ct_helper_find(reply tuple)` | 已删除（仅剩按名查找 `__nf_conntrack_helper_find`） | 新增 `__nf_ct_helper_find()`（同 mask/哈希规则） |
| `__nf_ct_try_assign_helper` 允许 tmpl=NULL 并自动查找 | `WARN_ON_ONCE(!tmpl)` 直接返回；无自动查找 | 恢复 5.6.3 逻辑；删除 tmpl 强制 |
| `init_conntrack`：`if (!exp) …` | `if (!exp && tmpl) …` | 去掉 `&& tmpl` |
| `nf_conntrack_alter_reply()` 实体 + 重查 | 退化为 `nf_conntrack.h` 内联“仅赋值 tuple” | 恢复 core.c 实体 + 重查（`EXPORT_SYMBOL_GPL`） |
| `net.netfilter.nf_conntrack_helper` sysctl + pernet init | 无 | 恢复 sysctl 项与每 netns 初始化 |
| 模块参数 `nf_conntrack_helper`（stock 默认 0，官方二进制默认 1） | 无 | 恢复参数，**默认 1（官方二进制）**，保留官方描述串 |
| 每 netns 状态在 `netns_ct` | 无字段 | **改放 `struct nf_conntrack_net`**（见 3.2） |

模板（`tmpl`/nft ct helper/XT CT）与 expect（`exp->assign_helper`）路径**未改**，优先级仍为显式附着 > 自动查找。

### 3.2 放置决策（ABI 理由）

若按 5.6.3 把 `sysctl_auto_assign_helper`/`auto_assign_helper_warned` 放进 `struct netns_ct`，`struct net` 的 `ct` 之后的成员（`netns_nftables`、`netns_ft`、`net->gen`、`bpf`…）全部位移；build149 头文件构建的 OOT 模块若内联访问 `net_generic()`（`net->gen`）或后续字段即失配。W-INTEG 要加载 packet_hook/switch/bridge2/en7581_fp 等既有模块，且后续还会加模块，**不能改 `struct net` 布局**。

因此新字段追加到 `struct nf_conntrack_net`（每 netns conntrack 私有数据，经 `net_generic` 获取）末尾：既有字段偏移不变、`struct net` 不变、`nf_conntrack_net` 仅 nf_conntrack 内部使用。行为与官方（per-netns sysctl、默认值）完全一致。

### 3.3 补丁内容（5 文件，+152/−21）

1. `include/net/netfilter/nf_conntrack.h`：`struct nf_conntrack_net` 末尾加 `bool auto_assign_helper_warned; int sysctl_auto_assign_helper;`；`nf_conntrack_alter_reply()` 内联改声明。
2. `include/net/netfilter/nf_conntrack_helper.h`：声明 `nf_conntrack_helper_pernet_init()`。
3. `net/netfilter/nf_conntrack_helper.c`：模块参数（默认 true/官方串）、`__nf_ct_helper_find()`、`nf_ct_lookup_helper()`（含一次性告警）、`__nf_ct_try_assign_helper()` 恢复、pernet init。
4. `net/netfilter/nf_conntrack_core.c`：`if (!exp)`；恢复 `nf_conntrack_alter_reply()`（WARN_ON confirmed；master/expect 守卫；`rcu_read_lock(); __nf_ct_try_assign_helper(ct,NULL,GFP_ATOMIC);`）。
5. `net/netfilter/nf_conntrack_standalone.c`：sysctl 枚举/表项 `nf_conntrack_helper`（int，0..1）、每 netns `.data=&cnet->sysctl_auto_assign_helper`、`nf_conntrack_pernet_init()` 调用 helper pernet init。

### 3.4 回滚

`RHLP/src/rhlp_auto_helper_assign.patch` 为 `git diff` 格式（a/ b/ 前缀）。已在 pristine 副本与修改副本上双向验证：
- `git apply --check -R` 通过；反向应用后 5 个文件与 `linux-6.18.60-149-src` 逐字节相同（`cmp` 全部 OK）。
- 正向应用 `patch --dry-run -p1` + `patch -p1` 成功；`150pre` 与 `src/patched/` 哈希一致。
- 回滚命令：`cd <kernel-src> && git apply -R .../rhlp_auto_helper_assign.patch`（或 `patch -p1 -R`）。

---

## 4. 构建（kernel 150pre）

- 源码：`work/kernel149/linux-6.18.60-150pre-src`（`cp -a` 自 149-src 后应用补丁；规范树未改）
- 构建目录：`work/kernel149/build150pre`（独立；`.config` 由 build149 复制；`olddefconfig` 后与 build149 **逐字节相同** `160bf0e51b768a5685d9b8e4d2e4ab10296628a143bc6f063294873123ca80e7`，**0 config delta**）
- 工具链：`aarch64-openwrt-linux-musl-gcc`（`toolchain-15f71509c9`），`ARCH=arm64`，`-j12`
- 产物：
  | 产物 | sha256 |
  |---|---|
  | `arch/arm64/boot/Image.gz` | `96e4ebd4c85d95af2d7a8f9d75cf8ad0133498fc29cdb5ee4f4605edad7e3945` |
  | `arch/arm64/boot/Image` | `33cf72f2b29acd423be0f7465be17443a289d2832acd9bfd63cbabd9521be64f` |
  | `vmlinux` | `bb9d6536ea452487671f59ed15218878715186cdb83abe80871b5be088b03e16` |
  | `vmlinux.symvers` | `925bc6f6482d4695a8c3f580dfc1cf33028ee71086635365451cfca39bc70393` |
- `uname -a`（QEMU）：`Linux (none) 6.18.60 #2 SMP … aarch64`；`vmlinux.symvers` 含新导出 `nf_conntrack_alter_reply`（EXPORT_SYMBOL_GPL）。
- `CONFIG_MODVERSIONS` 未开启（CRC=0），既有 OOT 模块无需重编（QEMU 实载 packet_hook/phy_helper/switch/en7581_fp/imq 等正常）。
- build149 `Module.symvers`：前/后 `b2d2f7c8…`，`diff` 0。
- 模块符号（cross-check，readelf）：`nf_conntrack_ftp.ko`/`rhlp_test.ko`/`rhlp_negctl.ko` 的未定义符号 21/20/8 个，全部由 `build150pre/vmlinux.symvers` 解析（0 unresolved），`logs/module_symbols_check.txt`。
- 构建日志：`logs/build150pre.log`（最终）、`logs/build150pre_v1_netnsct.log`（首版设计，被 v2 取代，保留历史）、`logs/modules_prepare.log`、`logs/build_ftp_mod.log`、`logs/build_rhlp_test.log`。

---

## 5. QEMU 验证（S-5；无板）

### 5.1 环境

- 内核：`build150pre/arch/arm64/boot/Image.gz`（`96e4ebd4…`）
- DTB：`/home/free/xg-ros/qemu-xg/virt-qemu-2g2c.dtb`（`7c1859f6…`，与既有波次一致）
- initrd：以 GNF2 的官方 7.26beta7 用户态 initrd（`5d530472…`）为底，加入 `nf_conntrack_ftp.ko`、`rhlp_test.ko`（`addcpio.py`，仅新增两个成员）；最终 `initrd-rhlp.cpio` sha256 `0f7b00666538c01aa6c2b8f4e6c5ccbe5bf490cd68269cd149693046bcb59ef8`
- 启动：`qemu/rhlp_run.sh`（自有 socket/端口；`ros.dbgsh=2222` → hostfwd 37932；为让真实包路径经过 conntrack 钩子，第二/三轮 bootargs 加 `nf_conntrack.enable_hooks=1`，等价于官方 RouterOS 因 iptables/nft 用户启用钩子的运行态；该参数不改变 helper 语义）
- 探针模块：`rhlp_test.ko`（模式 0=正向附着+FTP 期望，1=sysctl 关闭反例，2=alter_reply 重查，3=真实内核 TCP 连接后查已确认 conntrack）；`nf_conntrack_ftp.ko` 由 6.18 树内源构建（vermagic `6.18.60 SMP mod_unload aarch64`）。

### 5.2 结果

| 轮次 | 工件 | 关键证据 |
|---|---|---|
| Run A 冒烟（历史） | 首个探针/initrd（已被后续 supersede）；no enable_hooks | `/proc/sys/net/netfilter/nf_conntrack_helper` = **1**（默认）；`RHLP PASS pos attach helper=ftp proto=6`；FTP `help#1/#2 ret=1`；`RHLP PASS pos ftp expectation created`；`echo 0` 后 `RHLP PASS neg no attach with sysctl=0` 且 dmesg 出现官方告警全文；`RHLP PASS alter helper=ftp after alter_reply`；rmmod rc=0；tainted 4096；无 oops。`qemu/smoke_transcript_rhlp.txt` |
| Run B（首轮 e2e，失败记录） | initrd `96470c7c…` | 探针从 slab 复用 skb 未清 `_nfct`，`nf_conntrack_in` 视为已跟踪而返回 NF_ACCEPT（ct=NULL）。**脚手架问题**，非内核问题；探针加 `skb->_nfct=0` 后修复。`qemu/extra_transcript_rhlp.txt` |
| Run C 最终 e2e | 最终探针 `88b37ed8…`、initrd `0f7b0066…`；enable_hooks=1 | 默认 sysctl=1；mode=0：附着+期望；**`/proc/net/nf_conntrack_expect` 持久可见 `297 l3proto = 2 proto=6 src=10.0.2.2 dst=10.0.2.15 sport=0 dport=1025 ftp`**（rmmod 后消失）；mode=3：**真实内核 TCP 连接**（host 监听 `127.0.0.1:2121`）→ 已确认 conntrack 查得 **`RHLP PASS real helper=ftp-2121 lport=41504`**；`/proc/net/nf_conntrack` 显示该流 `src=10.0.2.15 dst=10.0.2.2 sport=41504 dport=2121 … TIME_WAIT [ASSURED]`；tainted 4096；无 oops/WARN。`qemu/e2e_transcript_rhlp.txt`、`qemu/console-rhlp-e2e.log` |
| Run D 最终冒烟（同一最终工件，完整正/负/alter） | 同上 | mode 0/1/2 全部 PASS（含持久期望、告警、alter_reply）；tainted 4096；无 oops。`qemu/smoke_final_transcript_rhlp.txt`、`qemu/console-rhlp-smoke-final.log` |
| Run E baseline 差分（unpatched #149） | build149 `Image.gz` `5402b2ba…`、negctl initrd `786b7920…`、探针 `rhlp_negctl.ko` `b67755e8…` | 基线内核无 `nf_conntrack_helper` sysctl（文件不存在）；**同一探针在基线（用户态稳定后）：`RHLP_NEGCTL NO_HELPER (baseline 6.18 behavior)`**（conntrack 建成但无 helper）；在补丁内核（同一 initrd/探针）：sysctl=1，`RHLP_NEGCTL HELPER_ATTACHED name=ftp`。补丁前后差分明确。`qemu/negctl/negctl_baseline_retry.txt`、`console-negctl-baseline.log`、`qemu/negctl/negctl_patched_late.txt`、`console-negctl-patched-late.log` |

机器汇总：`logs/qemu_verification_summary.txt`（各 transcript 的 PASS/FAIL 计数与末行；全部 PASS、0 FAIL）。

说明：6.18 的 `/proc/net/nf_conntrack` 不再打印 `helper=` 字段（上游 6.18 代码确实没有该字段），因此真实流的 helper 由探针模块经 ct 的 help 扩展核验；期望文件行尾的 `ftp` 即 `expect->helper->name`。

补充（启动时序）：探针在 RouterOS 用户态尚未完成启动的 ~10–11 s 直接调用 `nf_conntrack_in()` 时会得到 `NOCT ret=1`（ct 未建立）；同一探针在两内核上于 ~40–100 s 重试均正常（基线 `NO_HELPER`、补丁 `HELPER_ATTACHED`）。该现象在两内核上一致，属 QEMU 启动时序/环境（`net` 用户态启动窗口），与本补丁无关；所有验收探针均在用户态稳定后执行。Run E 的最终差分使用延后重试结果。

### 5.3 反例与门控

- 官方默认门开（1）；`/proc/sys/net/netfilter/nf_conntrack_helper` 可写 0/1；0 时不附着且只告警一次（每 netns）。
- 引导参数门：内建 nf_conntrack 的参数名为 `nf_conntrack.nf_conntrack_helper`（REA 字符串 `0x856df8` 证实官方同一路径），可 `nf_conntrack.nf_conntrack_helper=0` 关闭。

---

## 6. 验收对照

| 验收项 | 证据 | 判定 |
|---|---|---|
| 官方 5.6.3 分配语义（含 sysctl 默认与匹配规则）有 REA/GPL 文档 | §2.1 GPL 源 excerpt；§2.2 REA 地址/字节/指令；匹配规则 0x669664/0x669780 | PASS |
| 补丁恢复 attach-on-confirm 且与官方奇偶 | init_conntrack `if (!exp)`（官方 0x665464 同形）；QEMU 正例 | PASS |
| 6.18 门控默认=官方（1） | 0xa0ebfc=0x01 + ldrb 指令；QEMU 默认读 1 | PASS |
| QEMU 正例（附着） | mode 0/3；`helper=ftp`/`ftp-2121`；期望行 | PASS |
| QEMU 反例（门关不附着） | sysctl=0 → no attach + 官方告警 | PASS |
| 补丁前后差分（“patch off”） | 基线 #149：同一探针 `NO_HELPER`；补丁内核：`HELPER_ATTACHED` | PASS |
| Module.symvers 纪律 | build149 symvers 0-diff；独立 build150pre | PASS |
| 无板、无 commit/push | 全程 | PASS |
| 可回滚 | patch 反向应用逐字节回 pristine | PASS |

---

## 7. S-1 豁免条目（内核修订）

- **豁免理由**：6.18.60 上游已删除按 tuple 自动 helper 分配；官方 RouterOS 7.26beta7 内核（REA `Image726.elf`）保留该机制且默认开启（.data 0xa0ebfc=0x01）。官方 `net` 的 `service-port` 依赖“helper 模块注册后自动附着”，不恢复则 G15 helper 家族与经典 service-port 在 6.18 全部失效。属“与官方二进制对齐”的内核修订，走 S-1。
- **影响面**：仅 `nf_conntrack` 内部（helper 查找/附着/两处调用点/sysctl/模块参数）。显式路径（nft ct helper、iptables CT、ctnetlink、expect）不变，仍优先。默认开启=官方；可用 sysctl 或引导参数关闭。每 netns 状态放 `nf_conntrack_net`，**`struct net`/`netns_ct` 布局不变**，build149 OOT 模块 ABI 兼容（QEMU 实载 packet_hook/switch/en7581_fp/imq 验证）。
- **验证**：GPL 源逐处 + REA 地址级；补丁正反向；内核构建 config 0-delta；QEMU 正/负/alter/真实流；无 oops/WARN；回滚可复现。
- **回退**：`git apply -R RHLP/src/rhlp_auto_helper_assign.patch`（逐字节回 pristine 已验证）。

---

## 8. W-INTEG 交接（积分/上板必读）

1. **内核成员**：把 `work/kernel149/build150pre/arch/arm64/boot/Image.gz`（`96e4ebd4…`）作为下一集成内核；或在集成树重新应用 `RHLP/src/rhlp_auto_helper_assign.patch`（基于 149-src）构建。**config 无 delta**（与 build149 相同，`160bf0e5…`）。回滚命令见 §3.4。
2. **sysctl 门 / boot gate**：默认 **1（开启，官方）**。无需任何启动参数。若要关闭：`nf_conntrack.nf_conntrack_helper=0`（内建模块参数，官方路径同名）或运行期 `echo 0 > /proc/sys/net/netfilter/nf_conntrack_helper`。
3. **加载顺序**：nf_conntrack 内建（无 .ko）。helper 模块顺序仍为 conntrack→nat（如 `nf_conntrack_ftp.ko` → `nf_nat_ftp.ko`）。**官方 5.6.3 的 helper .ko 不能装 6.18**（vermagic/API）：W-INTEG 必须在 RAM initrd 的 `lib/modules/5.6.3/kernel/net/netfilter/` 对应位置替换为 **6.18 重建版**（`net` 按模块名/路径加载）。本波已交付 `nf_conntrack_ftp.ko`（6.18，`c49aca74…`）作模板；sip/h323/pptp/irc/tftp 等按需重建（机制通用，无需再改内核）。
4. **期望验证**：6.18 `/proc/net/nf_conntrack` 不打印 `helper=`；不要以该文件缺 `helper=` 判失败。板级建议用 RouterOS CLI `/ip firewall connection print detail`（若其显示 helper）或临时探针/ctnetlink `CTA_HELP` 核验；本波 QEMU 已用探针核验。
5. **板级端到端**（W-INTEG，RAM-only）：`/ip firewall service-port print` 确认目标协议 enabled/端口；真实流（FTP/SIP/H323 等）经本机 forward 或 NAT；检查连接表 helper 与 RELATED 期望；`write-sect=0`、0 oops。官方 service-port 语义**不需要** net 写 sysctl（§2.3），不要额外加用户态补丁。
6. **注意**：官方二进制默认值 1 与 GPL 7.25.1 源 false 的差异已按 R-01 采二进制；若 W-INTEG 后续 REA 发现 7.26beta7 还有别的 service-port 附着通道，以新证据为准并回报。

---

## 9. 诚实 deferred / 未闭环

| 项 | 状态 | 说明 |
|---|---|---|
| 官方 `net` 端到端 service-port（真实 FTP/SIP + NAT，上板） | DEFERRED → W-INTEG | 需 6.18 版全部 helper 模块与板级实流；本波只证机制与 ftp 探针 |
| 其他 helper（sip/h323/pptp/irc/tftp）6.18 构建 | DEFERRED | 机制通用；本波未逐一构建（W-NF2 已证 rtsp 对；ftp 已建） |
| IPv6 helper 真实流 | DEFERRED | 查找按 tuple l3num 匹配，代码支持 AF_INET6；未做 IPv6 实流 QEMU（官方 net 多数 helper 仅注册 AF_INET） |
| 7.25.1 GPL 源 false vs 7.26beta7 二进制 true 的原因 | UNKNOWN | 版本/构建差异；不影响按二进制对齐的实现（已记录） |
| 6.18 `/proc/net/nf_conntrack` 无 helper 字段 | 上游行为 | 观测改用探针/ctnetlink；官方 5.6.3 内建 PROCFS 关闭，同样不依赖该文件 |

---

## 10. 产物与证据索引（RHLP/）

- `src/rhlp_auto_helper_assign.patch`（sha256 `2c4f39167b38d2dfb38ab716e6b4bf9ddd188aba548f4a835bb962466f052b01`）；`src/pristine/`（149 原文件）、`src/patched/`（v2 修改后）、`src/patchgen/`（生成 patch 的临时本地 git 副本；非项目仓库，无项目提交）、`src/rhlp_edit.py`
- `gpl/`：5.6.3 源 excerpt（helper/core/standalone/headers）、`server_5.6.3_sources_sha256.txt`、`linux-5.6.3.patch`（`fb56d073…`）、`vendor_patch_no_auto_assign_change.txt`
- `rea/`：`search_nf_conntrack_helper.json`、`decomp_pernet_init.json`、`instr_pernet_store.json`、`decomp_helper_find_tuple.json`、`decomp_try_assign.json`、`decomp_alter_reply.json`、`xrefs_data_a0ebfc.json`、`read_bytes_a0ebfc.json`、`inspect_a0ebfc.json`、`read_bytes_warnstr.json`、`search_net_nf_conntrack_helper.json`、`search_net_timeout_control.json`；交叉核对/清单：`net_corpus_crosscheck.txt`、`net_strings_crosscheck.txt`、`official_nf_conntrack_builtin.txt`；REA 命令见附录 A
- `tests/`：`nf_conntrack_ftp/`（6.18 树内源 + Makefile，产物 `nf_conntrack_ftp.ko` `c49aca74…`）；`rhlp_test/`（探针源 + 产物 `rhlp_test.ko` `88b37ed8…`）；`rhlp_negctl/`（基线差分探针，产物 `rhlp_negctl.ko` `b67755e8…`）
- `qemu/`：`rhlp_run.sh`、`rhlp_drive.py`、`rhlp_e2e.py`、`initrd-rhlp.cpio`（`0f7b0066…`）、`add_rhlp.map`、`smoke_transcript_rhlp.txt`、`smoke_final_transcript_rhlp.txt`、`e2e_transcript_rhlp.txt`、`extra_transcript_rhlp.txt`（失败记录）、`console-rhlp-e2e.log`、`console-rhlp-smoke-final.log`、`qemu_argv_rhlp.txt`、`qemu_evidence_excerpts.txt`；`qemu/negctl/`（基线差分：`initrd-negctl.cpio` `786b7920…`、`negctl_baseline_retry.txt`、`negctl_patched_late.txt`、`console-negctl-baseline.log`、`console-negctl-patched-late.log`、`console-negctl-patched.log`）
- `logs/`：构建/配置/symvers/模块构建/`config_delta_149_vs_150pre.diff`、`module_symbols_check.txt`、`patched_vmlinux_symbols.txt`、`qemu_verification_summary.txt`、`rea_verification.txt`（REA 证据自动校验，全部 PASS）等
- `kernel/`：产物哈希清单（`kernel150pre_artifacts_sha256.txt`）
- 本报告 + `S1_exemption_entry.md` + `SHA256SUMS`（清单不含 `src/patchgen/.git/` 内部对象）

### 附录 A：REA 命令（环境见 §1）

```
rea search           work/kernel726/Image726.elf nf_conntrack_helper --provider ghidra --json
rea decompile        work/kernel726/Image726.elf 0x669e64 --provider ghidra --json
rea instructions     work/kernel726/Image726.elf 0x669e6c --provider ghidra --json
rea read-bytes       work/kernel726/Image726.elf 0xa0ebfc --length 32 --provider ghidra --json
rea inspect-native-instruction work/kernel726/Image726.elf 0xa0ebfc --provider ghidra --json
rea decompile        work/kernel726/Image726.elf 0x669780 --provider ghidra --json
rea decompile        work/kernel726/Image726.elf 0x669664 --provider ghidra --json
rea decompile        work/kernel726/Image726.elf 0x662264 --provider ghidra --json
rea xrefs            work/kernel726/Image726.elf --address 0xa0ebfc --provider ghidra --json
rea read-bytes       work/kernel726/Image726.elf 0x9051f0 --length 192 --provider ghidra --json
rea search           work/rootfs/nova/bin/net nf_conntrack_helper --provider ghidra --json
rea search           work/rootfs/nova/bin/net nf_conntrack_tcp_timeout_established --provider ghidra --json
```

**报告结束。**
