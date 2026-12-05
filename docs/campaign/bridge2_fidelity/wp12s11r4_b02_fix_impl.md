# WP12-S11R4 · B-02 修复实施与验收记录（en7581_fp PVC ACC_FRM + bridge2 16 位哨兵 + 内核 #142 + Boot #47 备料）

- 文档 ID：`WP12S11R4-B02-IMPL-20261205`
- 日期：2026-12-05（服务器 ax3lab 本地时间 CST）
- 范围：**仅服务器侧**（模块/内核构建 + 自有 QEMU）。未接触板卡、未加锁、未 git push、未写 flash；未触碰并发 punt-race 波次文件（其使用 `/tmp/wp12s11r3_punt`、端口 19230/19231、2239x，本波使用 `/tmp/wp12s11r4_b02`、端口 19150/2255x）。
- 授权与规则：S-1（向官方二进制对齐，证据 + 豁免 + 可回退）、S-5（QEMU 先行）、R-01/S-10（官方二进制为准、未知先 REA）、R-06（未上板）、R-09（未 commit/push）。
- 交付路径：`$S/acceptance_726/bridge2_fidelity/`，`$S=/home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod/realdevice_merge/staging/wp12`；本波实现证据在 `wp12s11r4_impl/`，S-1 条目见 `wp12s11r4_S1_EXEMPTION_ENTRY.md`。
- 权威输入：`wp12s11r3_bridge2_frametypes_fix.md`（`d9a78262…`）＋其 `patch_proposal/` 与 `S1_EXEMPTION_ENTRY.md`（均未改动，本波仅引用）。

---

## 0. 结论速览

| 项 | 结果 | 关键身份 |
|---|---|---|
| **模块补丁 A**（en7581_fp `port_set_vlan_opts` → 保存 frame_types + 写入口 PVC `ACC_FRM`） | **已应用、构建 rc=0** | 新 `en7581_fp.ko` = `9b87d899dc4f…` / 1,359,848 B（旧 `5b900d15…` / 1,355,264 B）；源码 `en7581_gsw.c` = `0b19e2cf…` |
| **内核哨兵补丁 B**（bridge2 switch-group 16 位哨兵） | **已应用、内核 #142 构建 rc=0** | `Image.gz` = `44b7a4143a546c7077d7716609a51577f5a9fb7f89d8b3edf6553070e424c74e` / 17,210,099 B；banner `#142 SMP Sat Dec  5 14:53:43 CST 2026`；`Module.symvers` 仍 `8d6da9db…` |
| **QEMU (a) 软件端口 frame-types 矩阵** | **PASS 5/5（#141 与 #142 均 PASS）** | `qemu/matrix_k141.json`、`qemu/matrix_k142.json` |
| **QEMU (b) 哨兵可观测（A/B）** | **#141 复现缺陷 / #142 修复** | `0xffff`：+10（#141，重复 2 次）→ +0（#142）；真实 group=0：+10（两内核，官方让路语义）；`0xffffffff`：+0（两内核） |
| **QEMU (c) IT-BR-02 V 序列** | **PASS（#142）** | 单次 `vlan-filtering=yes` → 桥 RUNNING、地址无 I、connected DAc、peer ping 2/2、guest ping 2/2（`qemu/vseq_k142.txt`） |
| **QEMU (d) merge gate 0 FAIL** | **PASS（#142）** | gate 12/12（C19 42/0…Q1 34/0）、cli1 23/23、cli0 22/22、hub 62/62；详见 §5.7 与 `qemu/mergegate/logs/` |
| **QEMU (e) 模块集加载/vermagic** | **PASS** | #142 上 `packet_hook/xt_misc/phy_helper/switch/en7581_fp` 全部 `insmod rc=0`；全部 vermagic `6.18.60 SMP mod_unload aarch64` |
| **GSW PVC 硬件路径（诚实边界）** | **QEMU 不可触发** | QEMU 无 GSW 实体端口；`ACC_FRM` 入口丢帧只能由 Boot #47 板级 B-02 复跑给出 |
| **Boot #47 FIT** | **已构建并放置 TFTP** | `xg-md-fwdfast-p0-wp12s11r4-b02.itb` = `6a61f872…` / 127,523,887 B；`/srv/tftp/xg-md/`（目录前后对比仅新增 2 文件） |

**一句话**：B-02 的执行点确认在 switch 后端而非 bridge2 软件路径；本波把官方用户态已下发的 frame_types 落到入口 PVC `ACC_FRM`，并按官方二进制把 switch-group 哨兵从 32 位 `-1u` 修正为 16 位 `0xffff`，构建 #142 并在 QEMU 完成矩阵、哨兵 A/B、IT-BR-02 与 merge gate 回归；硬件丢帧与板级 `switch_group` 实值留待 Boot #47。

---

## 1. 范围、规则与并发保护

- 服务器访问一律 `ssh -F C:/Users/hwb/.ssh/config ax3lab`（R-07）。
- 未上板、未接触串口/继电器/管理 CLI；未 git commit/push（R-09）；未写 flash。
- 并发：punt-race 波次占用 `/tmp/wp12s11r3_punt`（relay 19230/19231，SSH 22394，DBG 22322）。本波所有 QEMU 实例使用 `/tmp/wp12s11r4_b02`、WAN 19150、SSH 22554、DBG 22555、HTTP 22552、Telnet 22553、WinBox 22550，互不重叠；未读取/修改其文件。
- 构建树保护：任何单模块构建后从 `wp12s11r4_impl/prestate/Module.symvers.k141` 恢复并复核 `8d6da9db…`；内核构建后实测未变（仍复核）。

---

## 2. 语料与证据复核（REA；objdump 仅作 REA 后交叉核对）

### 2.1 B-02 机制（引自 REA 裁定，本波复核一致）

- 官方用户态 `/ros/nova/bin/bridge2`（ELF32 ARM，`38870f2c…`，REA profile `67e3bc83…`）：
  - `FUN_0002b4a0 @0x2b4a0`：`ABRCTL_SET_VLAN_OPTS`（0x70/112）写入 `frame_types | ingress_filtering<<2 | tag_stacking<<3`。
  - `FUN_0002b5c4 @0x2b5c4`：非硬件态发 `0xffff`，硬件态发实际 group；`FUN_0004a7a0 @0x4a7a0` 组 4 字描述符 `[cmd, ifindex, group, flag]` 经 `SIOCDEVPRIVATE 0x89F0` 下发。
- 官方内核 `bridge2.ko`（ELF64 aarch64，`e492c37e…`，REA profile `79602b89…`）：
  - `br_handle_frame_finish @0x105f40` 以 16 位读取 `p+0x224` 并比较 `-1`，置 `src_port_hw_switched`；
  - `br_allowed_ingress @0x117284` 在该位为真时跳过 frame-types 检查（硬件端口由后端执行）；
  - Boot #46 串口 30 次 `TODO: implement en7581_gsw_port_set_vlan_opts` 证明官方用户态运行期确实走 0x89FE sub-6 到后端入口。
- 结论（复核无变化）：B-02 修复点 = `en7581_fp` 后端 `port_set_vlan_opts`；VTU100 缺失为 F5 后官方 alder/hk 语义（vid==1 早退、非 PVID tagged add 不写 VTU），**不是缺陷**。

### 2.2 哨兵语义（本波 REA 确认 + 反汇编交叉核对）

| 证据 | 内容 |
|---|---|
| 用户态 `0x2b5c4.c` | `if (param_3 == 0) uVar2 = 0xffff;` 经 0x89F0/0x68 下发；描述符 4 字（`0x4a7a0`） |
| 内核 `0x105f40.c` | `*(short *)((long)p + 0x224) != -1` → `skb->cb` bit7 |
| 内核 `0x102f68.c` / `0x107320.c` / `0x107704.c` / `0x10fb48.c` | 对 `p+0x224` 均以 `ushort`/`short`（16 位）读取 |
| 内核初始化 | `br_add_if` 对象 `0x6f90` `mov w0,#0xffffffff` + `0x6f9c strh w0,[x19,#548]`（-1 截断为 0xffff） |
| 内核 ioctl 存储 | ABRCTL 分派（`FUN_0010cf68` case 0x68 → `FUN_0010daf0` → `FUN_0010ecb4 @0xcf74` → `FUN_0010db00`）在对象 `0xc124` `strh w24,[x0,#548]`；`0xc164` 起 `ldrh` + `cmp #0xffff` 触发/解除 offload |
| **objdump 交叉核对**（REA 地址 − 0x101d40 = `.text` 偏移；已在 REA 之后执行） | `0x4250 ldrh w3,[x19,#548]`、`0x4254 cmp w3,#0xffff`、`0x425c cset w3,ne`、`0x4260 bfi w2,w3,#7,#1`；`0xc124 strh w24,[x0,#548]`；`0x6f9c strh w0,[x19,#548]` |
| 我方偏差 | `br_private.h`：`unsigned switch_group`（32 位）；`ctl.h`：`BR_NOSWITCH -1u` → 用户态 `0xffff` ≠ `0xffffffff`，被误读为硬件组 |

**裁定**：官方以 16 位字段 + `0xffff` 哨兵解释 switch_group；最小修复 = 字段 `u16` + `BR_NOSWITCH 0xffff`（详见 §4 与 S-1 条目 B）。

---

## 3. 模块补丁 A：应用、构建、身份

### 3.1 应用（先复核后应用）

- 复核：`gsw_acc_frm()` 映射（1→TAGGED=1、2→UNTAGGED=2、默认 ALL=0）与用户态 frame_types 语义一致；`struct en7581_gsw_port_state.frame_types` 为 `u8`；`CPU_PORT=6`、`PORTS=7`，`gsw_port_is_cpu()` 先于 `port->id & 0x7` 索引；`fp->gsw_lock` 为既有 irqsave 锁。补丁与 REA 契约逐项一致。
- 隔离副本：`$R/en7581_fp_work_b02`（由 `en7581_fp_work_lag` 复制，排除 `.o/.ko/.cmd` 等构建物）；`patch -p1 --dry-run` 与正式应用均通过。
- 应用后 `en7581_gsw.c` = `0b19e2cffa6aad4441da1bc0deb06d062ffd33ff8ac73ff2e2680e6a66ed1705`（与 `module_patch/en7581_gsw.c.applied` 逐字节一致）。

### 3.2 构建

```
make -C $K M=$R/en7581_fp_work_b02 \
  KBUILD_EXTRA_SYMBOLS="$R/switch/Module.symvers $R/phy_helper/Module.symvers $R/packet_hook/Module.symvers" \
  ARCH=arm64 CROSS_COMPILE=aarch64-openwrt-linux-musl- modules
```

- rc=0；`en7581_fp.ko` = `9b87d899dc4f8bf8e383cb7db14ea0dd5f8aa4edf1cc3c73599b973f1eaa6450` / 1,359,848 B；`vermagic: 6.18.60 SMP mod_unload aarch64`；依赖 `switch,packet_hook,phy_helper`。
- 二进制复核（本波自建件，objdump）：`en7581_gsw_port_set_vlan_opts @0xae04` 先检查 fp/CPU 端口（`ldrh id; cmp #6`、`cfg & 0x100`），`strb w1,[st+2]` 保存 `flags & 3`，在 `gsw_lock` 下对 `MT7530_PVC_P(port)`（`0x2010 + port<<8`）执行 `& ~3 | gsw_acc_frm()`（1→1、2→2、否则 0）读改写。
- `Module.symvers` 构建后复核 `8d6da9db…`（恢复一次后再复核）。

### 3.3 S-1 与回退

- S-1：`wp12s11r4_S1_EXEMPTION_ENTRY.md` 条目 A（承接 REA 草案并记录应用/构建）。
- 回退：`patch -p1 -R` 后重建，或回到 `en7581_fp_work_lag` 的 `5b900d15…`；新模块仅替换 FIT/initrd 的 `ros/en7581_fp.ko` 成员。

---

## 4. 内核补丁 B：应用、构建、身份

### 4.1 补丁

`wp12s11r4_impl/kernel_patch/0001-bridge2-switch-group-16bit-sentinel.patch` = `0defc0b7…`：

1. `net/bridge/ctl.h`：`#define BR_NOSWITCH -1u` → `#define BR_NOSWITCH 0xffff`；
2. `net/bridge/br_private.h`：`unsigned switch_group;` → `u16 switch_group;`。

等价性与布局不变性论证见 S-1 条目 B。应用前 `ctl.h 22104d0f…` / `br_private.h c5c22891…`；应用后 `7464812a…` / `2d82e3ff…`；`patch -p1 -R --dry-run` 通过，树内文件与 `*.patched` 逐字节一致。生成方式为“pristine 副本 → 精确替换 → split unified diff”，因此正向/反向均可复现。

### 4.2 构建 #142

- 工具链：OpenWrt GCC 14.4.0（`aarch64-openwrt-linux-musl-`，staging_dir `toolchain-aarch64_cortex-a53_gcc-14.4.0_musl`）。
- 命令：`export PATH=$T/bin:$PATH STAGING_DIR=$T; cd $K && make ARCH=arm64 CROSS_COMPILE=aarch64-openwrt-linux-musl- -j12 Image.gz modules`（单次执行；`.version` 由 141 递增为 142）。
- 结果：rc=0；`Image.gz` = `44b7a414…` / 17,210,099 B；`vmlinux` = `b4c15b32…`；`include/generated/utsversion.h` = `#142 SMP Sat Dec  5 14:53:43 CST 2026`；`Module.symvers` 仍 `8d6da9db…`。
- #141 身份保留：`prestate/Image.gz-k141` = `6b8e4630…`；旧 FIT `13b17800…` 可回退。

### 4.3 模块集兼容性（vermagic）

| 对象 | vermagic |
|---|---|
| 新 `en7581_fp.ko`（9b87d899） | `6.18.60 SMP mod_unload aarch64` |
| `switch.ko`（C6 件） | 同上 |
| `packet_hook.ko` | 同上 |
| initrd 内 `phy_helper.ko` / `xt_misc.ko` / `switch.ko` / `packet_hook.ko` | 同上 |
| #142 内核（QEMU 实测加载） | 上述模块全部 `insmod rc=0`（`qemu/k142/boot_modules_dmesg.txt`） |

`CONFIG_MODVERSIONS` 未启用；`Module.symvers` 逐字节不变，故仅 vermagic 生效。加载顺序 `packet_hook → xt_misc → phy_helper → switch → en7581_fp` 在 #142 上验证通过（dmesg：`switch: RouterOS NETLINK 31 control plane up`、`en7581_fp: loaded (switch_type id 51)`）。

---

## 5. QEMU（S-5）

### 5.1 环境

| 对象 | 值 |
|---|---|
| #141 基线内核 | `qemu/artifacts/Image.gz-k141` = `6b8e4630…`（自 `wp12s11r2_qemu/artifacts` 复制并校验） |
| #142 内核 | `qemu/artifacts/Image.gz-k142` = `44b7a414…` |
| DTB | `qemu/artifacts/virt-qemu-2g2c.dtb` = `7c1859f6…` |
| 基线 initrd | `board26_wp12c43/build/initrd-fp-p0-wp12c43-mem.cpio` = `fc1a9c71…` / 110,283,124 B |
| #142/测试 initrd | `build/initrd-fp-p0-wp12s11r4-b02.cpio` = `64961af3…` / 110,287,708 B（仅 `ros/en7581_fp.ko` 5b900d15→9b87d899；其余成员字节一致，见 §6.1） |
| 启动脚本 | `qemu/run_ros_s11r4.sh`（`bac91312…`；WAN socket 19150；SSH 22554；DBG 22555；`ros.dbgsh=2222`） |
| 注入/对端 | `qemu/tools/b02_peer.py`（`22ea6ad0…`；4 字节大端长度帧、ARP/ICMP 应答/发起、原始 rx 日志）；`qemu/tools/inject_peer.py`（B-02 注入） |
| 官方 ioctl 助手 | `qemu/tools/b02_set_group`（`99b26424…`；静态 aarch64；`SIOCDEVPRIVATE 0x89F0` + `ABRCTL_SET_SWITCH_GROUP=104`，描述符 4×u64；精确复刻 `FUN_0002b5c4` 的非硬件态 `0xffff` 下发） |
| 拓扑（本 QEMU 特有） | RouterOS `ether1`（orig-mac …35:02，WAN socket，注入侧）映射内核 `eth0`；`ether2`（…34:56，slirp 管理）映射内核 `eth1`；RouterOS 桥 `b02`/`s11v` 映射内核 `br0` |
| 计数口径 | 内核 `/sys/class/net/br0/statistics/rx_packets`（QEMU 中与 RouterOS `b02` RX-PACKET 同步；已用 `/interface print stats` 交叉核对） |

### 5.2 #141 基线：软件端口矩阵与哨兵缺陷复现

矩阵（`frame-types` × 注入；bridge b02，VLAN100 tagged=ether1/untagged=b02，VLAN1 untagged=b02，`ingress-filtering=yes`）：

| 步骤 | frame-types | 注入 | RX-PACKET 增量 | 判定 |
|---|---|---|---|---|
| all_tag | admit-all | 10×tagged VID100 | +10 | PASS |
| untag_tag | admit-only-untagged | 10×tagged VID100 | +0 | PASS |
| vlan_tag1 | admit-only-vlan-tagged | 10×tagged VID100 | +10 | PASS |
| vlan_prio0 | admit-only-vlan-tagged | 10×priority VID0 | +0 | PASS |
| all_prio0 | admit-all | 10×priority VID0 | +10 | PASS |

哨兵 A/B（`frame-types=admit-only-untagged`，注入 10×tagged VID100；`b02_set_group br0 eth0 <group>`）：

| switch_group | #141 增量 | 官方语义期望 | 判定 |
|---|---|---|---|
| `0xffff`（官方非硬件哨兵） | **+10** | 丢弃（+0） | **FAIL（缺陷复现）** |
| `0xffff`（重复） | **+10** | 丢弃（+0） | **FAIL（可重复）** |
| `0xffffffff`（我方旧 NOSWITCH） | +0 | 丢弃 | PASS |
| `0`（真实硬件组） | +10 | 让路（软件不检查） | PASS |

> 复现说明：CLI `set frame-types=...` 后存在一段异步 `ABRCTL_SET_VLAN_OPTS` 生效窗口（首轮曾观测到 +10 的时序假象）；上表为等待生效后的受控 ioctl 序列，`0xffff` 两次重复均 +10，`0xffffffff`/`0` 对照成立，结论不受时序影响。证据：`qemu/matrix_k141.json`、`qemu/baseline_k141/`。

### 5.3 #142：同一矩阵与哨兵修复

| 步骤 | 判定 |
|---|---|
| all_tag / untag_tag / vlan_tag1 / vlan_prio0 / all_prio0 | **PASS 5/5**（软件路径无回归） |

| switch_group | #142 增量 | 官方语义期望 | 判定 |
|---|---|---|---|
| `0xffff`（官方哨兵） | **+0** | 丢弃 | **PASS（修复）** |
| `0xffff`（重复） | **+0** | 丢弃 | PASS |
| `0xffffffff`（截断为 0xffff） | +0 | 丢弃 | PASS |
| `0`（真实硬件组） | +10 | 让路 | PASS（官方语义保留） |

证据：`qemu/matrix_k142.json`、`qemu/k142/`。

### 5.4 IT-BR-02 V 序列（#142；compact-notify 修复必须存活）

过程：新建 `s11v`（`protocol-mode=none vlan-filtering=no`）→ 加 `ether1` → 加 `192.168.181.1/24` → **单次** `vlan-filtering=yes` → 等待 12 s。

| 判据 | 结果 |
|---|---|
| V1 桥 `RUNNING` | PASS（`Flags: R - RUNNING`） |
| V2 地址无 `I`（invalid） | PASS（`address=192.168.181.1/24 interface=s11v`，无 I 旗标） |
| V5 connected 路由 `DAc` | PASS（`DAc dst-address=192.168.181.0/24 gateway=s11v`，`local-address=192.168.181.1%s11v`） |
| peer → guest ping | **PASS 2/2**（ARP 学习 `525400123456`；`PING REPLY seq=1/2`；`PING RESULT PASS replies=[1,2]/2`） |
| guest → peer ping | **PASS 2/2**（`sent=2 received=2 packet-loss=0%`；无 corrupted） |
| 仅一次下发 | PASS（set 命令仅 1 次；12 s 后状态自愈） |

证据：`qemu/vseq_k142.txt`、`qemu/vseq_k142_peer.log`、`qemu/vseq_k142_console.log`。

### 5.5 模块补丁的 QEMU 覆盖（诚实登记）

- QEMU（`virt`）无 GSW 实体端口：`switch.ko`/`en7581_fp` 自检为 GSW absent，`port_set_vlan_opts` 不可能被硬件拓扑调用。因此：
  - 已验证：新模块可在 #142 上加载（`insmod rc=0`、无 Oops），其软件路径与既有模块集共存无回归（§5.3 矩阵 5/5）。
  - **未验证且 QEMU 无法验证**：PVC `ACC_FRM` 的入口丢帧。该判据只能由 Boot #47 板级 B-02 复跑给出（§6.3）。
- 该局限不削弱 B-02 机制裁定：板级 Boot #46 的 `H - HW-OFFLOAD` 端口 + 30 次后端入口调用是成因链的直接证据；QEMU 恰好提供“无 GSW → 软件检查生效”的反证。

### 5.6 哨兵修复的可观测性说明

哨兵缺陷的 QEMU 构造使用**官方内核 ABI**（`SIOCDEVPRIVATE 0x89F0` + `ABRCTL_SET_SWITCH_GROUP=104`），参数与官方用户态 `FUN_0002b5c4` 对非硬件端口下发的 `{0xffff, flag=0}` 完全一致；不是私有调试接口。A/B 覆盖 4 个取值（`0xffff`/`0xffffffff`/`0`/`0xffff` 重复），并保持总线/软件路径其余变量不变。

### 5.7 merge gate（#142，0 FAIL）

- 基线：Boot #42 `k1_merge_gate.py`（`$S/ppp_lifecycle/rig2/k1_merge_gate.py`）四流程合并门；本波复制为 `qemu/mergegate/k1_merge_gate_142.py` 并做**仅身份适配**：
  - `run_c19_comb.sh` 副本支持 `KERNEL`/`KERNEL_SHA` 环境覆盖（原脚本硬编码 #141）；
  - `INITRD_GATE`/`INITRD_KEEP` 指向本波打过 `ros/en7581_fp.ko` 的 gate/keep initrd（`ec3334b9…` / `aee8b97d…`，仅该成员 5b900d15→9b87d899）；
  - hub 流程的 `kernel_141` 判据改名为 `kernel_142`（内容判 `#142`）；其余测试命令/判据未改。
- 运行（服务器侧，独立端口 2320x/2329x，未与并发波次重叠）：
  `KERNEL=$E/qemu/artifacts/Image.gz-k142 KERNEL_SHA=44b7a414… python3 k1_merge_gate_142.py {gate,cli1,cli0,hub}`。

| 流程 | 判据 | 结果 |
|---|---|---|
| gate（内核内建自测） | C19 `42/0`、C1 `47/0`、C2 `11/0`、C3 `12/0`、C4 `11/0`、C5 `9/0`、P4 `23/0`、Q1 `34/0`；M1 `34/0` M3 `12/0` M4 `47/0` M5 `11/0` M6 `11/0` M7 `9/0`；`zero_gate_fail`；`no_crash` | **PASS 12/12**（`combined_gate.json` = `b2a96ebc…`） |
| cli1（C19 active-backup 建/删） | 23 项含 `alive_after_remove` | **PASS 23/23**（`combined_cli1.json` = `ab732f26…`） |
| cli0（默认 balance-rr 回归） | 22 项含 `alive_after_remove` | **PASS 22/22**（`combined_cli0.json` = `4d5ea190…`） |
| hub（S-5 合并 hub） | 62 项：`kernel_142`、IT-BR-02 **V1/V2/V5**、V2 5×确定性、DHCP client/lease/标准 udhcpc、IPv6 `DAc` + 双向 ping 3/3、`no_crash` | **PASS 62/62**（`combined_hub.json` = `db8070de…`） |

- 结论：四流程 **0 FAIL**；#142 内核未回归 Boot #42 合并门能力集；日志见 `qemu/mergegate/logs/`（gate 21 行、cli1 51 行、cli0 50 行、hub 428 行）。

---

## 6. Boot #47 备料

### 6.1 FIT 规格与成员证明

- 当前基线 FIT（TFTP `xg-md-fwdfast-p0-wp12c43-mem.itb`，`13b17800…`）成员：
  - kernel = #141 `6b8e4630…` / 17,210,142 B；
  - fdt = `61c47d1d…` / 24,281 B（`/srv/tftp/xg-md/xg-md-fp-p0-wp9dbg.dtb`）；
  - ramdisk = `fc1a9c71…` / 110,283,124 B（board26 initrd）。
- 新 FIT（`fit/xg-md-fwdfast-p0-wp12s11r4-b02.itb`，`6a61f872…` / 127,523,887 B）成员：
  - kernel = #142 `44b7a414…` / 17,210,099 B（`cmp` 与 `Image.gz-k142` 一致）；
  - fdt = `61c47d1d…` / 24,281 B（`cmp` 与当前 FIT 成员 **逐字节相同**）；
  - ramdisk = `64961af3…` / 110,287,708 B（`cmp` 与新 initrd 一致）。
- **ramdisk 成员差分**：以 newc 解析器做逐成员 payload/sha 与 13 个头部字段比对——`added=[] removed=[] metadata_diffs=[]`，仅 `ros/en7581_fp.ko` 变化（`5b900d15…` 1,355,264 B → `9b87d899…` 1,359,848 B），成员数/顺序不变（`build/initrd_member_diff.txt`、`build/initrd_patch_report.json`）。
- 载入布局：kernel `0x82000000..0x83069af3`、fdt `0x8fc00000..0x8fc05ed9`、ramdisk `0x90000000..0x9692db5c`，三区间互不重叠（kernel-end < fdt < ramdisk）。
- ITS：`fit/xg-md-fwdfast-p0-wp12s11r4-b02.its` = `26a485da…`（仅 description/kernel/ramdisk data 路径变化，fdt 路径与 load/entry 不变）。

### 6.2 TFTP 放置

- 复制到 `/srv/tftp/xg-md/`：`.itb`（`6a61f872…`）与 `.its`（`26a485da…`）。
- 目录前后对比（`sha256sum *.itb *.its` 排序 diff）：仅新增本波 2 个文件；既有 412 个文件（含基线 `13b17800…`）零变化。
- 未上板；Boot #47 由主 agent 与 punt-race 波次合并后执行。

### 6.3 板级门禁文本（Boot #47；中文，可直接粘贴台账）

**前置**：FIT = `xg-md-fwdfast-p0-wp12s11r4-b02.itb`（`6a61f872…`）；kernel `#142`；initrd `64961af3…`（仅 `ros/en7581_fp.ko` 5b900d15→9b87d899，其余成员不变）。RAM-only；串口全程留证；`write-sect-since-reboot=0` 且 `write-sect-total=0`；断电 ≥30 s；单飞锁。

1. **G1 基线/加载**：启动后 `uname -v` 含 `#142`；`/system resource print` 正常；加载顺序 `packet_hook → xt_misc → phy_helper → switch → en7581_fp` 全成功；dmesg 无 Oops/panic/watchdog；`/interface ethernet switch print` 仍 `switch1 MediaTek-MT7531AE`。
2. **G2 B-02 复跑（核心，需 lan2/lan3 对端或恢复短接）**：
   - 拓扑：`vlan-filtering=yes`；VLAN100 tagged=lan2 untagged=br-test；VLAN1 untagged=br-test；桥地址就绪；
   - 负向：端口 `frame-types=admit-only-untagged(-and-priority-tagged)`，对端注入 10×tagged VID100 广播 → 期望 `br0` RX **增量 0**（#141 为 +10）；端口 print 仍 `H - HW-OFFLOAD`；
   - 正向：`admit-all` 同注入 → 期望 `br0` RX 增量 >0（数据面保持）；
   - 寄存器佐证（如可读）：debugfs `en7581_gsw` PVC 快照在两种 frame-types 下 `ACC_FRM` 分别为 2（untagged only）/0（admit-all）；
   - **VTU100 缺失按官方语义判 PASS**（F5 后：vid==1 早退、非 PVID tagged add 不写 VTU；Boot #10 的 0x44 是 F5 前旧语义，不作为缺陷）。
3. **G3 哨兵用例（若可构造）**：板内 dbgsh 运行 `b02_set_group <kernel-bridge> <kernel-port> 0xffff`（官方 ABI）后，重复 G2 负向 → 期望仍为 **增量 0**（#142 已把 0xffff 视为 NOSWITCH）；再以 `0` 设置真实 group 应恢复“让路”（增量 >0），随后恢复该端口真实 group/重建桥。若板内无法注入 helper，则登记“哨兵板级实例=待证”，以 QEMU A/B（本波 §5.2/§5.3）为准。
4. **G4 回归（0 FAIL）**：
   - B-01（GSW 端口桥数据面，IT-BR-01 原始形态）——按既有拓扑条件复跑；
   - IF-07（`bridge mdb add` 后 ATU 静态项 `port=2 static=1`，删后消失）；
   - SW-11（MDB 静态项 ATU 交叉，ATU `port=2 static=1 loc=…`，删除即消）；
   - 官方奇偶 **36/36**（Boot #35/#36 同型）；
   - IT-BR-02 V 序列：单次 `vlan-filtering=yes` 后桥 RUNNING、地址无 `I`、connected `DAc`、peer ping 2/2（#142 QEMU 已 PASS，板级复跑）；
   - 0 crash/Oops/panic/watchdog；`write-sect 0/0`；清理断电 ≥32 s。
5. **G5 清理**：删除测试桥/VLAN/地址；恢复端口配置；确认管理链（lan4）与串口可用；断电 ≥32 s；台账记录 FIT/内核/initrd/模块哈希与上述结果。

**回退**：任一 G2/G4 失败 → 记录串口与寄存器快照，回到基线 FIT `13b17800…`（#141 + 旧模块），并保留本波 FIT 供复现。

---

## 7. 待证清单

| # | 项 | 现状 | 所需证据 |
|---|---|---|---|
| 1 | EN7581 GSW PVC `ACC_FRM` 在入口的实际丢帧 | 代码/二进制/契约均已就绪；QEMU 无 GSW | Boot #47 G2（负向增量 0 + 正向 >0） |
| 2 | B-02 时 `p->switch_group` 板级实值 | 仍未直读；预计真实 group | Boot #47 端口/内核调试打印或 G3 |
| 3 | 官方 `p+0x226` 第二 16 位字段（SET_SWITCH_GROUP 描述符第 4 字） | 官方二进制确认存在并写入；我方未建模 | 后续保真度专项 REA（flag 语义） |
| 4 | 0x89FE sub-6 的发送进程 | 后端入口已证（Boot #46 TODO×30）；用户态字面调用点仍未定位 | 未索引 daemon/间接调用 REA |
| 5 | GSW CPU 口 tag 保留行为 | 倾向保留；无帧级抓包 | 板级 tcpdump/镜像 |
| 6 | 哨兵的板级实例（`switch_group=0xffff` 的真实端口） | QEMU 已证缺陷与修复；板级未构造 | Boot #47 G3（若可构造） |

---

## 8. 证据索引与哈希

### 8.1 补丁与源码

| 对象 | 路径 | sha256 |
|---|---|---|
| 模块补丁（REA 草案） | `patch_proposal/0001-en7581-fp-frame-types-pvc-acc-frm.patch`（未改动） | `71673605…` |
| 应用后 `en7581_gsw.c` | `wp12s11r4_impl/module_patch/en7581_gsw.c.applied` | `0b19e2cf…` |
| 新模块 | `$R/en7581_fp_work_b02/en7581_fp.ko` | `9b87d899…` / 1,359,848 B |
| 内核补丁 | `wp12s11r4_impl/kernel_patch/0001-bridge2-switch-group-16bit-sentinel.patch` | `0defc0b7…` |
| 应用后 `ctl.h` / `br_private.h` | `$K/net/bridge/`；副本 `kernel_patch/*.patched` | `7464812a…` / `2d82e3ff…` |
| 应用前原件 | `wp12s11r4_impl/prestate/ctl.h.orig`、`br_private.h.orig` | `22104d0f…` / `c5c22891…` |

### 8.2 构建

| 对象 | 路径 | sha256 / 大小 |
|---|---|---|
| #141 Image.gz（基线） | `prestate/Image.gz-k141` | `6b8e4630…` / 17,210,142 B |
| #142 Image.gz | `$K/arch/arm64/boot/Image.gz`；`qemu/artifacts/Image.gz-k142` | `44b7a414…` / 17,210,099 B |
| #142 vmlinux | `$K/vmlinux` | `b4c15b32…` |
| Module.symvers（#141=#142） | `prestate/Module.symvers.k141`、`$K/Module.symvers` | `8d6da9db…` |
| 模块构建日志 | `wp12s11r4_impl/module_patch/build_en7581_fp_b02.log` | 见 SHA256SUMS |
| 内核构建日志 | `wp12s11r4_impl/kernel_patch/build_k142.log` | 见 SHA256SUMS |

### 8.3 QEMU

| 对象 | 路径 |
|---|---|
| #141 矩阵+哨兵 | `qemu/matrix_k141.json`、`qemu/baseline_k141/` |
| #142 矩阵+哨兵 | `qemu/matrix_k142.json`、`qemu/k142/` |
| IT-BR-02 V 序列 | `qemu/vseq_k142.txt`、`qemu/vseq_k142_peer.log`、`qemu/vseq_k142_console.log` |
| 工具 | `qemu/tools/b02_set_group.c`、`qemu/tools/b02_set_group`、`qemu/tools/b02_peer.py`、`qemu/tools/inject_peer.py`、`qemu/tools/dbgsh.py`、`qemu/tools/roscli.sh` |
| 启动脚本 | `qemu/run_ros_s11r4.sh` |
| merge gate | `qemu/mergegate/`（脚本、日志、JSON） |

### 8.4 Boot #47

| 对象 | 路径 | sha256 / 大小 |
|---|---|---|
| initrd（新成员） | `build/initrd-fp-p0-wp12s11r4-b02.cpio` | `64961af3…` / 110,287,708 B |
| member diff | `build/initrd_member_diff.txt`、`build/initrd_patch_report.json` | — |
| FIT | `fit/xg-md-fwdfast-p0-wp12s11r4-b02.itb`；`/srv/tftp/xg-md/…` | `6a61f872…` / 127,523,887 B |
| ITS | `fit/xg-md-fwdfast-p0-wp12s11r4-b02.its`；`/srv/tftp/xg-md/…` | `26a485da…` |
| 成员证明 | `fit/member_hashes_cur.txt`、`fit/member_hashes_new.txt`、`fit/mkimage.log` | 见 SHA256SUMS |

### 8.5 S-1

| 对象 | 路径 | sha256 |
|---|---|---|
| 本波 S-1 条目（A 模块 + B 内核哨兵） | `wp12s11r4_S1_EXEMPTION_ENTRY.md` | `e7238bbc…` |

---

## 9. 自校验

1. 本文所有哈希均由服务器端 `sha256sum` 在生成时实测；模块/内核构建日志与 QEMU 证据同目录保存。
2. `SHA256SUMS` 覆盖本目录（含 REA 波次既有文件与本波新增文件）；生成后 `sha256sum -c` 全部 OK。
3. 本波未上板、未 git commit/push、未写 flash；QEMU 实例与 helper/peer/HTTP 进程按精确 PID 停止。
4. 模块构建后 `Module.symvers` 复核 `8d6da9db…`；内核构建后复核同值；#141 产物保留可回退。
5. 并发波次保护：独立运行目录与端口，未触碰 punt-race 文件。

（报告结束）
