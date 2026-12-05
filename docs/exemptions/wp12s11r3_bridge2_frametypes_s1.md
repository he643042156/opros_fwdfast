# S-1 豁免条目（草稿，未应用）：en7581_fp `port_set_vlan_opts` 恢复入口 PVC `ACC_FRM` 编程

- 波次：WP12-S11R3（2026-12-05，服务器侧 REA/QEMU）；**本条目为草案，补丁未应用到构建树、未构建、未上板**
- 目标：`modules/en7581_fp_work_lag/en7581_gsw.c` 的 `en7581_gsw_port_set_vlan_opts()`
- 补丁：同目录 `patch_proposal/0001-en7581-fp-frame-types-pvc-acc-frm.patch`（单文件、`patch -R` 可回退）
- 结论：**待用户/主 agent 授权后执行**。依据 = 官方用户态契约 + 官方内核让路逻辑 + 板级运行期证据 + QEMU 软件路径反证。

## 1. 豁免理由

- 用户 2026-11-30 常设规则（S-1）：冻结/恢复模块出现冲突时向官方 RouterOS 7.26beta7 二进制及其硬件契约对齐（R-01/R-03）。
- 逐项证据：
  1. **官方用户态确实下发 frame-types 到 switch 后端**：`/ros/nova/bin/bridge2`（`38870f2c…`）的 `FUN_0002b4a0`（REA 地址 0x2b4a0）以 `ABRCTL_SET_VLAN_OPTS`（112）写内核 `p->vlan_ingress`；Boot #46 串口 30 次 `TODO: implement en7581_gsw_port_set_vlan_opts` 证明 0x89FE sub-6（`type->port_set_vlan_opts`）在运行期被调用。证据：`$R/pseudocode_user/nova__bin__bridge2/functions/0x2b4a0.c`、`$S/board28_wp12c46/90_cleanup/serial_boot46_main.log:1582,1626,…`。
  2. **官方内核在硬件端口上让路**：`bridge2.ko`（`e492c37e…`）`br_handle_frame_finish`（0x105f40）按 `switch_group != -1` 置 `src_port_hw_switched`；`br_allowed_ingress`（0x117284）在该位为真时跳过 frame-types 检查。即：官方设计把硬件端口的帧型执行交给 switch 后端。证据：`$R/pseudocode/lib__modules__5.6.3__net__bridge__bridge2/functions/0x105f40.c`、`0x117284.c`。
  3. **F5 后后端丢掉了执行**：`wp12e_f5_vtu_align.patch`（`87597ff3…`）把 `port_set_vlan_opts` 改为 TODO 桩，并删除 `st->frame_types = flags & 3`；#141 源码中 `st->frame_types` 无任何写入者，`gsw_acc_frm()` 恒取 0（admit-all）。证据：`$S/en7581_fp/wp12e_f5_vtu_align.patch`、`$W/en7581_fp_work_lag/en7581_gsw.c:831-840,854,1783,1814,1863-1885`。
  4. **QEMU 反证**：在无 GSW 实体端口的 QEMU（port 无 `H` 旗标、`switch_group` 不置位）中，软件路径按官方语义正确丢弃 tagged（`admit-only-untagged`：40→40）并区分三值；说明软件层无缺陷，板级差异只能来自硬件端口让路后的后端执行。证据：`$E/qemu/frametypes_matrix.txt`。
  5. **官方 alder/hk 参考件为 TODO 桩**（`$S/gsw/wp12e_vtu_rea.md` §4.1/§6.2.3），但 EN7581 GSW 按 MT7531 兼容寄存器模型实现；PVC `ACC_FRM` 是入口帧型准入字段，且 `gsw_acc_frm()` 已在 `port_add_vlan`/`pvid_program` 中使用。恢复该字段属于“把官方用户态已下发的配置落到本平台硬件”，不是新增功能。
- 冻结模块编号：`en7581_fp` 为后端模块（非 15 模块用户态 verify 清单）；本补丁为独立 diff，不夹带其他改动。

## 2. 影响面

- **仅** `en7581_gsw_port_set_vlan_opts()`：保存 2-bit frame_types 到 `struct en7581_gsw_port_state`，并在持 `gsw_lock` 下写入口端口 `MT7530_PVC_P(port)` 的 `ACC_FRM_MASK`。
- 不恢复 F5 删除的 PCR security mode / PPBV1 / PVC VLAN_ATTR 编程（那些是 F5 已裁定的官方差异）。
- frame_types=0（admit-all，默认/未配置）时寄存器值与现状一致，空配置零行为变化。
- CPU 端口与无效端口跳过；无新符号、无 ABI 变化、无 `switch.ko`/`bridge2` 改动。

## 3. 验证要求（下一波）

- 构建：模块级构建（`make -C $K M=modules/en7581_fp_work_lag modules` 或既有单模块流程）；构建后从备份恢复 `Module.symvers` 并复验 `8d6da9db…`；记录新模块哈希与 FIT 哈希。
- QEMU：需 GSW 模型或真实 GSW 端口（当前 `virt-qemu` 无 GSW，见 WP12S11R3 §8.3）；至少验证 frame-types 三值 + `hw=yes/no` 的入口丢帧行为。
- 板级（RAM-only）：B-02 负向 `br0` 增量 0；正向 tagged 数据面保持；`hw=no` 软件路径仍正确；IT-BR-02 V 序列回归；0 Oops/panic/watchdog。
- 回退：`patch -p1 -R < 0001-en7581-fp-frame-types-pvc-acc-frm.patch`，重建/重打 FIT。

## 4. 证据索引

- `$R/pseudocode/lib__modules__5.6.3__net__bridge__bridge2/functions/0x105f40.c`（`e434e5d4…`）
- `$R/pseudocode/lib__modules__5.6.3__net__bridge__bridge2/functions/0x117284.c`（`8dde0b96…`）
- `$R/pseudocode_user/nova__bin__bridge2/functions/0x2b4a0.c`（`ef37fa4a…`）
- `$S/en7581_fp/wp12e_f5_vtu_align.patch`（`87597ff3…`）
- `$S/board28_wp12c46/90_cleanup/serial_boot46_main.log`（TODO ×30）
- `$E/qemu/frametypes_matrix.txt`、`$E/qemu/inject_peer.log`
- 本波报告 `wp12s11r3_bridge2_frametypes_fix.md` §3/§4/§5/§8/§9
