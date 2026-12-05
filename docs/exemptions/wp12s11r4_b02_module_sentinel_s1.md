# WP12-S11R4 S-1 豁免条目（已应用）：en7581_fp 帧型编程 + bridge2 16 位 switch-group 哨兵

- 波次：WP12-S11R4（2026-12-05，服务器 ax3lab）；范围：**仅服务器侧**（构建 + 自有 QEMU），未接触板卡、未加锁、未 git push、未写 flash。
- 授权：S-1（冻结/恢复模块向官方 RouterOS 7.26beta7 二进制及其硬件契约对齐；证据 + 豁免 + 可回退补丁）；S-5（QEMU 先行）；S-10/R-01（未知行为先 REA，官方二进制为准）。
- 交付路径：`$S/acceptance_726/bridge2_fidelity/`，其中 `$S=/home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod/realdevice_merge/staging/wp12`；本波实现证据在 `wp12s11r4_impl/`。
- 关联：REA 裁定 `wp12s11r3_bridge2_frametypes_fix.md`（`d9a78262…`，同目录 SHA256SUMS）与本波报告 `wp12s11r4_b02_fix_impl.md`。

## 0. 总览

| 条目 | 对象 | 补丁 | 状态 | 构建产物 |
|---|---|---|---|---|
| A | `en7581_fp` 后端 `en7581_gsw_port_set_vlan_opts()` | `patch_proposal/0001-en7581-fp-frame-types-pvc-acc-frm.patch`（`71673605…`，承接 REA 草案） | **已应用**（隔离副本 `$R/en7581_fp_work_b02`） | `en7581_fp.ko` `9b87d899…` / 1,359,848 B |
| B | 内核 `net/bridge/` switch-group 哨兵 | `wp12s11r4_impl/kernel_patch/0001-bridge2-switch-group-16bit-sentinel.patch`（`0defc0b7…`） | **已应用**（`$K`） | 内核 #142 `Image.gz` `44b7a414…` / 17,210,099 B |

两条补丁均单文件/双文件可 `patch -p1 -R` 回退并重建；无 `switch.ko`/`packet_hook.ko`/`bridge2` 用户态改动。

---

## A. `en7581_fp`：恢复入口端口 PVC `ACC_FRM` 编程（承接 WP12-S11R3 草案，现已应用）

### A.1 豁免理由（证据链）

1. **官方用户态下发 frame-types**：`/ros/nova/bin/bridge2`（`38870f2c…`）`FUN_0002b4a0 @0x2b4a0` 以 `ABRCTL_SET_VLAN_OPTS`（112/0x70）把 `frame_types | ingress_filtering<<2 | tag_stacking<<3` 写入内核 `p->vlan_ingress`；REA 语料 `$R/pseudocode_user/nova__bin__bridge2/functions/0x2b4a0.c`。
2. **官方用户态把 frame-types 交给 switch 后端**：Boot #46 串口运行期 `TODO: implement en7581_gsw_port_set_vlan_opts` 共 30 次（`$S/board28_wp12c46/90_cleanup/serial_boot46_main.log:1582,1626,…`），证明 0x89FE sub-6 到达后端入口。
3. **官方内核在硬件端口让路**：官方 `bridge2.ko`（`e492c37e…`）`br_handle_frame_finish @0x105f40` 按 `switch_group != 0xffff` 置 `src_port_hw_switched`；`br_allowed_ingress @0x117284` 在该位为真时跳过软件帧型检查。即硬件端口的帧型执行由后端/硬件负责。
4. **F5 后后端丢掉执行**：`wp12e_f5_vtu_align.patch`（`87597ff3…`）把 `port_set_vlan_opts` 改为 TODO 桩并删除 `st->frame_types` 写入；#141 源码中 `st->frame_types` 无写入者，`gsw_acc_frm()` 恒为 0（admit-all）。
5. **QEMU 反证**：无 GSW 的 QEMU 中软件路径按官方语义区分三值（`wp12s11r4_impl/qemu/matrix_k141.json`、`matrix_k142.json` 的前 5 步全 PASS），板级差异只能来自硬件端口让路后的后端执行。

### A.2 应用与构建（本波实测）

- 补丁：`patch_proposal/0001-en7581-fp-frame-types-pvc-acc-frm.patch`，sha256 `71673605cde11113e9a0968f5295effd60217d6b402f0f29a4e8add9ca91569d`。
- 隔离构建树：`$R/en7581_fp_work_b02`（由 `en7581_fp_work_lag` 复制，源 `en7581_gsw.c` 波前 `907427d7…`）；应用后 `en7581_gsw.c` = `0b19e2cf…`（`wp12s11r4_impl/module_patch/en7581_gsw.c.applied` 逐字节一致）。
- 构建命令（与既有单模块流程一致，绝对路径）：
  `make -C $K M=$R/en7581_fp_work_b02 KBUILD_EXTRA_SYMBOLS="$R/switch/Module.symvers $R/phy_helper/Module.symvers $R/packet_hook/Module.symvers" ARCH=arm64 CROSS_COMPILE=aarch64-openwrt-linux-musl- modules`
- 结果：rc=0；`en7581_fp.ko` sha256 `9b87d899dc4f8bf8e383cb7db14ea0dd5f8aa4edf1cc3c73599b973f1eaa6450`，1,359,848 B；`vermagic: 6.18.60 SMP mod_unload aarch64`；依赖 `switch,packet_hook,phy_helper`。
- 构建纪律：构建后 `$K/Module.symvers` 复核仍为 `8d6da9db5ce4ff59b5532d0db282842a2d023a1846e6c8a7a08d148c90476b7f`（并从 `wp12s11r4_impl/prestate/Module.symvers.k141` 恢复一次后复核）。
- 行为：`frame_types` 三值 0/1/2 → PVC `ACC_FRM` = ALL/TAGGED/UNTAGGED；持 `fp->gsw_lock`（irqsave）写 `MT7530_PVC_P(port->id & 0x7)`；CPU 端口/无效端口跳过；未恢复 F5 已裁定的 PCR/PVID/PPBV1 编程。
- 回退：`cd $R/en7581_fp_work_b02 && patch -p1 -R < …/0001-en7581-fp-frame-types-pvc-acc-frm.patch`，重建；或直接回到 `en7581_fp_work_lag` 的 `5b900d15…`。

### A.3 验证边界（诚实登记）

- QEMU 无 GSW 实体端口，**PVC `ACC_FRM` 硬件路径不可在 QEMU 触发**；QEMU 只证明新模块可加载（#142 + 新 initrd，`insmod rc=0`，dmesg `en7581_fp: loaded (switch_type id 51)`）且软件路径无回归。
- `ACC_FRM` 的入口丢帧证明只能由 Boot #47 板级 B-02 复跑给出（见报告 §6 门禁文本）。

---

## B. 内核 `bridge2`：switch-group 16 位哨兵（本波新增豁免）

### B.1 缺陷与证据（REA 为主，objdump 仅作 REA 后交叉核对）

官方两侧契约一致：**switch-group 哨兵是 16 位 `0xffff`**。

1. **用户态打包**（REA 语料 `0x2b5c4.c`，`/ros/nova/bin/bridge2` `38870f2c…`，profile `67e3bc83…`）：
   ```
   if (param_3 == 0) uVar2 = 0xffff;                 // 非硬件态
   else uVar2 = **(undefined4 **)(param_2 + 0x7c);    // 硬件态：真实 group
   FUN_0004a7a0(&desc, 0x68, port_ifindex, uVar2, flag);
   ```
   `FUN_0004a7a0 @0x4a7a0` 把 4 字描述符 `[0x68, ifindex, group, flag]` 经 `SIOCDEVPRIVATE 0x89F0` 写入内核。
2. **官方内核比较**（REA 语料 `0x105f40.c`，官方 `bridge2.ko` `e492c37e…`，profile `79602b89…`）：
   `br_handle_frame_finish @0x105f40` 以 16 位读取 `p+0x224` 并和 `-1` 比较：
   `*(short *)((long)p + 0x224) != -1` → 写 `skb->cb` bit7（`src_port_hw_switched`）。
   objdump 交叉核对（`.text` 偏移 = REA 地址 − 0x101d40）：`0x4250 ldrh w3,[x19,#548]`、`0x4254 cmp w3,#0xffff`、`0x425c cset w3,ne`、`0x4260 bfi w2,w3,#7,#1`。
3. **官方字段宽度为 16 位**：`br_add_if` 初始化 `0x6f90 mov w0,#0xffffffff` + `0x6f9c strh w0,[x19,#548]`（-1 截断为 0xffff）；`fdb_notify @0x102f68`、`br_forward @0x107320`、`br_multicast_flood @0x107704`、`fast_path_handler @0x10fb48` 等对 `p+0x224` 全部 `ldrh`/`ushort` 读取。
4. **官方 ioctl 存储为 16 位**：ABRCTL 分派（REA `FUN_0010cf68` case `0x68` → `FUN_0010daf0` → `FUN_0010ecb4 @0xcf74` → `FUN_0010db00`）在对象 `0xc124` 执行 `strh w24,[x0,#548]`，即 `p->switch_group = (u16)args[2]`；`0xc164` 起以 `ldrh` + `cmp #0xffff` 判断是否进入/离开硬件态并触发 multicast/FDB offload。
5. **我方偏差**：`$K/net/bridge/br_private.h` 字段为 32 位 `unsigned switch_group;`，`ctl.h` 定义 `BR_NOSWITCH -1u`；用户态发来的 `0xffff`（65535）≠ `0xffffffff` → 被误判为“硬件交换端口”，`br_allowed_ingress` 跳过软件帧型检查。B-02 的 H 端口预计为真实 group（非本缺陷主因），但任何 `switch_group=0xffff` 的非硬件端口都会错误让路；且 32 位 `BIT(p->switch_group)` 在该值下为未定义行为。

### B.2 补丁（最小、可回退）

文件：`wp12s11r4_impl/kernel_patch/0001-bridge2-switch-group-16bit-sentinel.patch`
sha256 `0defc0b72fa92a29dcd9d9e1eb301130c611a57ce4e969e810f07d60d72be338`。

1. `net/bridge/ctl.h`：`#define BR_NOSWITCH -1u` → `#define BR_NOSWITCH 0xffff`（附 REA 证据注释）。
2. `net/bridge/br_private.h`：`unsigned switch_group;` → `u16 switch_group;`（附 REA 证据注释）。

**等价性论证**：
- 字段改 `u16` 后，`0xffff`、`0xffffffff` 等用户态值均按官方式截断存储；所有 `p->switch_group != BR_NOSWITCH` 比较在整型提升后等价于官方的 16 位 `!= 0xffff`。
- 结构体布局不变：`switch_group` 原为 4 字节对齐的 `unsigned`，改 `u16` 后腾出 2 字节填充，后续 `unsigned vlan_ingress` 仍保持 4 字节对齐、偏移不变；`sizeof` 不变。`BIT(p->switch_group)` 仍只在哨兵检查之后的小整数分支可达。
- 初始值：`br_if.c` 的 `p->switch_group = BR_NOSWITCH` 存 0xffff，与官方 `br_add_if` 的 `strh -1` 等价。
- 未改动任何函数原型/导出符号；`Module.symvers` 不变。

应用前：`ctl.h 22104d0f…`、`br_private.h c5c22891…`（`wp12s11r4_impl/prestate/` 原件）。
应用后：`ctl.h 7464812a…`、`br_private.h 2d82e3ff…`。
正向/反向：`patch -p1 -R --dry-run` 通过；树内文件与 `*.patched` 逐字节一致（本波报告 §4）。

### B.3 构建（内核 #142）

- 工具链：OpenWrt GCC 14.4.0 `aarch64-openwrt-linux-musl-`（`/home/free/xg-040g-md/src/ponwrt/staging_dir/toolchain-aarch64_cortex-a53_gcc-14.4.0_musl`）。
- 命令：`export PATH=$T/bin:$PATH STAGING_DIR=$T; cd $K && make ARCH=arm64 CROSS_COMPILE=aarch64-openwrt-linux-musl- -j12 Image.gz modules`。
- 结果：rc=0；`.version` 142；`include/generated/utsversion.h` = `#142 SMP Sat Dec  5 14:53:43 CST 2026`；`Image.gz` `44b7a4143a546c7077d7716609a51577f5a9fb7f89d8b3edf6553070e424c74e` / 17,210,099 B；`vmlinux` `b4c15b32…`。
- `Module.symvers` 构建后实测仍为 `8d6da9db…`（与 #141 逐字节相同）。
- 可回退：恢复 #141 `Image.gz`（`wp12s11r4_impl/prestate/Image.gz-k141`，`6b8e4630…`）并 `patch -p1 -R` 后重建；#141 产物与 FIT `13b17800…` 均保持可复现。

### B.4 验证（QEMU，S-5）

详见报告 §5。摘要：
- #141：`switch_group=0xffff` + `frame-types=admit-only-untagged` 的 tagged 广播被错误放行（RX +10，可重复 2 次）；`0xffffffff`（旧 NOSWITCH）正确丢弃；真实 group=0 按官方语义让路（+10）。
- #142：同一序列 `0xffff` 正确丢弃（+0），真实 group=0 仍让路（+10），`0xffffffff` 截断为哨兵后正确丢弃（+0）。
- 软件端口 frame-types 五步矩阵在 #141/#142 均 PASS；IT-BR-02 V 序列（单次 `vlan-filtering=yes`）在 #142 PASS（peer ping 2/2、guest ping 2/2、桥 RUNNING、地址无 I、connected DAc）。

### B.5 残余与待证

- 官方在 `+0x226` 另有一个 16 位字段，SET_SWITCH_GROUP 会把描述符第 4 字（`flag`）写入（对象 `0xc128 strh w26,[x0,#550]`）；本补丁**未建模**该字段（我方结构无对应成员）。该 flag 的来源为 `FUN_0002b5c4` 内 `(byte & 0x1f) >> 4`（0/1），语义待证；不影响哨兵修复与本波判据，登记为保真度待办。
- `switch_group` 的板级实际值（B-02 H 端口）仍未直读；Boot #47 若可构造则补证。
- GSW PVC `ACC_FRM` 硬件路径只能由板级 B-02 复跑证明（QEMU 无 GSW）。

---

## C. 自校验

- 本文件与两条补丁、构建日志、QEMU 证据均纳入 `$S/acceptance_726/bridge2_fidelity/SHA256SUMS`（生成后 `sha256sum -c` 自校验）。
- 所有哈希由服务器端在生成时实测；补丁回退路径已 `--dry-run` 验证。
