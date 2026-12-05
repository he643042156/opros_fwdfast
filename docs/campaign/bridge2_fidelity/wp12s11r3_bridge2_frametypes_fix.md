# WP12-S11R3 · B-02 frame-types / VTU 保真度复核（REA 裁定版）

- 文档 ID：`WP12S11R3-BRIDGE2-20261205`
- 日期：2026-12-05（服务器 ax3lab 本地时间 CST）
- 范围：**仅服务器侧**（REA + 自有 QEMU）；未接触板卡、未加锁、未 git push、未改 flash；QEMU 实例使用独立端口（WAN 19140），已按精确 PID 清理。
- 授权与规则：用户 S-10（未知行为先 REA）、S-5（QEMU 先行）、S-1（冻结模块向官方二进制对齐，需证据 + 豁免 + 可回退补丁）；R-01（官方二进制为准）。
- 交付路径：`$S/acceptance_726/bridge2_fidelity/`，其中 `$S=/home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod/realdevice_merge/staging/wp12`。
- 本文件即验收记录；文件哈希见同目录 `SHA256SUMS`（已 `sha256sum -c` 自校验）。

---

## 0. 结论速览

| 项 | 本波裁定 | 依据 |
|---|---|---|
| **官方 bridge2 内核行为（frame-types）** | `br_allowed_ingress`（0x117284）按 `vlan_ingress` bits[1:0] 执行 admitted 帧型检查；**但 `src_port_hw_switched=1` 时整体跳过**。该位由 `br_handle_frame_finish`（0x105f40）按 `switch_group != -1`（16 位）置位。即：**硬件转发端口的 frame-types 由交换机后端/硬件执行，软件路径有意让路**。 | REA 0x105f40/0x117284；§3 |
| **官方 fast path 的 VLAN/frame-types 检查** | 0x10fb48 的 VLAN 分支确实比 GPL 源多；但它对“帧型不符”的处置是 **`return 0` 回落慢路径**，不是直接丢帧；且 B-02 的**广播帧在函数最前面的多播位检查就 `return 0`**，根本到不了 VLAN 分支。故 B-02 **不是**该快路径缺口造成的。 | REA 0x10fb48；§3.3 |
| **用户态 → 内核契约（frame-types）** | 官方 `/ros/nova/bin/bridge2` 的 `FUN_0002b4a0` 以 `ABRCTL_SET_VLAN_OPTS`（`0x70`=112）把 `frame_types \| ingress_filtering<<2 \| tag_stacking<<3` 写入内核 `p->vlan_ingress`；`FUN_0002b5c4` 以 `ABRCTL_SET_SWITCH_GROUP`（`0x68`=104）设置 `switch_group`（非硬件态发 `0xffff`，硬件态发实际 group）。 | REA 0x2b4a0/0x2b5c4；§4 |
| **B-02 真正根因（修正）** | **`en7581_fp` 的 `port_set_vlan_opts` 在 wp12e F5 VTU 对齐后变成 TODO 桩**：不保存 `frame_types`，不写 PVC `ACC_FRM`。用户态确实在每次桥/端口/VLAN 配置时下发 0x89FE sub-6（Boot #46 串口 `TODO: implement en7581_gsw_port_set_vlan_opts` 共 **30 次**），但被丢弃；`st->frame_types` 全生命周期无写入者，PVC 恒为 admit-all。于是：软件路径因 `switch_group` 让路，硬件路径没编程 → tagged 帧进入 br0。 | §5、§7；F5 patch 与 #141 源码 |
| **VTU100 缺失** | **不是缺陷，是 F5 后的官方 alder/hk 语义**：`vid==1` 早退、非 PVID 的 tagged add 不写 VTU；官方 `port_set_vlan_opts` 在 alder/hk 参考实现里本身就是 TODO 桩。Boot #10 T2（#136，**F5 前**）的 `VID100 members=0x44` 是旧后端扩展语义，与官方不一致。B-02（#141，F5 后）无 VID100 属预期。 | `$S/gsw/wp12e_vtu_rea.md`；F5 patch；§6 |
| **是否按原计划给 `$K/net/bridge/` 打补丁并构建 #142** | **否（STOP）**。按任务硬规则：REA 证明 B-02 的执行点不在 kernel bridge2（软件路径按官方二进制有意跳过），而在 switch 后端 `port_set_vlan_opts`。本波**未修改 `$K/net/bridge/`、未构建 #142、未改变 #141 产物、未 stage Boot #47**。 | §9 |
| **下一步（建议重新立项）** | 对 `en7581_fp` 做最小模块补丁：在 `en7581_gsw_port_set_vlan_opts()` 保存 `frame_types` 并立即写入口端口 PVC `ACC_FRM`；模块级构建 + QEMU GSW 模型/真机 A/B。补丁草案与本波 S-1 豁免草稿见同目录。 | §9.2、patch 文件 |
| **QEMU（S-5）** | 软件/非硬件端口矩阵 **全 PASS**：`admit-all` tagged/priority 均入；`admit-only-untagged` tagged 不入；`admit-only-vlan-tagged` tagged 入、priority 不入。QEMU 无 GSW 实体端口（port 无 `H` 旗标），**无法复现板级 switch_group 让路**，该结论列为待证并在报告中显式标注。 | §8 |

**一句话**：B-02 的 tagged 帧绕过来自“软件路径按官方逻辑为硬件端口让路 + F5 把硬件帧型编程改成 TODO 桩”的组合；bridge2 快路径缺 VLAN 检查是真实保真度差异，但只影响性能/计数/本地 tag 重写路径，不改变本缺陷的准入结果，不是致因。故不在 bridge2 层打补丁，改由 `en7581_fp` 后端执行官方用户态已经下发的帧型配置。

---

## 1. 语料同一性修正（重要）

任务书把“官方 7.26beta7 arm64 `bridge2` = `38870f2c…`”作为内核 bridge2 语料。本波先做同一性复核，结果如下（以 `file`/`sha256sum` 与既有 REA 日志为准）：

| 对象 | 路径 | 类型 | SHA-256 | 说明 |
|---|---|---|---|---|
| `bridge2`（用户态守护进程） | `/ros/nova/bin/bridge2` | **ELF 32-bit LSB ARM EABI5, stripped** | `38870f2c054e1b476752a906e939d252795f7443a40af181091a6207a26d08a0` | 任务书哈希对应此件；不是 arm64，也不是内核模块。REA 语料：`$R/pseudocode_user/nova__bin__bridge2/`（profile `67e3bc83…`） |
| `bridge2.ko`（内核模块） | `/ros/lib/modules/5.6.3/net/bridge/bridge2.ko` | **ELF 64-bit LSB relocatable, ARM aarch64, not stripped** | `e492c37ed6e34279f7dc1750fb9a3f84a60d32b770044957425b629106e89ab7` | 本报告 §3 的官方内核行为全部出自此件；REA 语料：`$R/pseudocode/lib__modules__5.6.3__net__bridge__bridge2/`（profile `79602b89…`，Ghidra 12.2） |
| 官方 `switch.ko` | `/ros/lib/modules/5.6.3/drivers/net/switch.ko` | ELF arm64 | `f933371fb3167aefde9a4c4e0c5b2c35e548ac601c44d26b856f6cc0e45e7054` | 仅框架；本波用于 sub-6 契约交叉核对 |
| `en7581_fp.ko`（#141 交付） | `$W/en7581_fp_work_lag/en7581_fp.ko` | ELF arm64 模块 | `5b900d15a6c4…`（Boot #46 G1 记录，1,355,264 B） | 本波 B-02 根因所在后端 |

> 结论：后续引用必须区分 `38870f2c`（用户态 daemon）与 `e492c37e`（内核 `bridge2.ko`）。任务书中“官方 bridge2 二进制”的检查项横跨两层，本报告分别给出证据。

---

## 2. REA 方法与证据索引

- 工具/环境：Ghidra 12.2 + REA 6.10.1（`$R/tools/...`），内核模块 profile `79602b89f8253ac84d6848c27fc714a3c3601db30a96e32605d504127feed1a8`；用户态 profile `67e3bc83b458364f47c21914d4f0910455aae88f169cf3764eab6198aa637fe5`。
- 反编译产物为 REA `decompile-all` 逐函数文件（每个文件头含 `// name:`、`// address:`、`// range:`、provider 与 limitations）。本报告引用的地址均可在对应 `functions/<addr>.c` 复算。
- 关键函数的伪代码哈希（sha256）见 §13；全部由服务器实测。
- 方法边界：REA 伪代码不是原始源码；结构体偏移按官方 5.6.3 `br_private.h`（GPL 源）与二进制访问宽度交叉解释。凡未能由二进制证实者标 `待证`。

---

## 3. 官方内核 `bridge2.ko`（`e492c37e…`）行为

### 3.1 `br_handle_frame_finish`（0x105f40）— `src_port_hw_switched` 的来源

伪代码关键行（`$P/0x105f40.c`）：

```
*(ushort *)(param_3 + 0x33) =
     *(ushort *)(param_3 + 0x33) & 0xff00 |
     *(ushort *)(param_3 + 0x33) & 0x7f |
     (ushort)(*(short *)((long)plVar11 + 0x224) != -1) << 7;
...
uVar5 = br_allowed_ingress(*plVar11, plVar11[5], (int)plVar11[0x45], param_3, ...);
```

- `plVar11` = `struct net_bridge_port *p`；`p+0x224` 按 **16 位**读取并与 `-1` 比较；`p+0x228`（`plVar11[0x45]`）即 `p->vlan_ingress`（见 §4 用户态打包）。
- 结果写入 `skb->cb` 的 bit7（`skb+0x33`），即 `BR_INPUT_SKB_CB(skb)->src_port_hw_switched`。
- **语义**：`switch_group != (u16)-1`（即 != `0xffff`）的端口被视为“硬件交换端口”，软件 VLAN 帧型检查让路。对照 GPL 源 `br_input.c:88` 的同名赋值，语义一致，但官方二进制的比较是 16 位（见 §7.4 哨兵差异）。

### 3.2 `br_allowed_ingress`（0x117284）— frame-types 的软件检查与让路

伪代码关键结构（`$P/0x117284.c`）：

```
if ((*(ulong *)(param_1 + 0x28) & 1) == 0) {        // BROPT_VLAN_ENABLED=bit0 未置位
    cb->vlan_filtered = 0;
    return 1;                                        // 不做任何帧型检查
}
cb->vlan_filtered = 1;
...
if (!tagged) {
    ...
    if ((param_3 & 3) == 1) goto drop;               // ADMIT_TAGGED + untagged → 丢
    ...
} else {
    ...
    if ((param_3 & 3) == 2) goto drop;               // ADMIT_UNTAGGED + tagged → 丢
    ...
}
```

但这两处 `goto drop` 都在 `if (*(char *)(skb + 0x33) < 0)`（即 `src_port_hw_switched`）**为假**的分支里；当该位为真时，函数走 PVID 分支并直接放行（`LAB_001173d8`/`LAB_001173ac`），不检查 `param_3 & 3`。

**裁定**：官方软件 frame-types 检查只在非硬件交换端口上生效；硬件交换端口由后端/硬件负责。

### 3.3 `fast_path_handler`（0x10fb48）— VLAN 检查的真实作用

伪代码结构（`$P/0x10fb48.c`）：

1. 最前面：`puVar18` = 以太头；`uVar19 = *puVar18 & 1; if ((*puVar18 & 1) != 0) return 0;` —— **目的 MAC 多播位为 1（含广播 `ff:ff:…`）立即 `return 0`（回落慢路径）**。
2. 之后才是 `br_handle_frame` 指针、端口 state、VLAN 使能、DHCP snooping、`br_vlan_find()`、`fast_path_vlan_level()` 等检查。
3. VLAN 使能且 tagged 时：`if ((uVar7 & 3) == 2) return 0;`（ADMIT_UNTAGGED 遇 tagged → 回落慢路径）；untagged 时：`if ((uVar7 & 3) == 1) return 0;`（ADMIT_TAGGED 遇 untagged → 回落慢路径）。
4. `rx:` 分支对“目的为 bridge 自身 MAC”的帧做 4 字节 tag 重写后直接 `fast_path_rx_noinvalidate_nostats(br->dev, fpb)` 注入；其余返回目的 netdev。

**关键裁定**：
- 官方快路径的 frame-types 检查是 **“不接管、交回慢路径”**，不是丢帧；真正丢帧仍在 `br_allowed_ingress`（且受 `src_port_hw_switched` 让路）。
- **B-02 的测试流量是广播**（`192.168.100.255`，目的 `ff:ff:ff:ff:ff:ff`），在快路径第 1 步就 `return 0`，**根本不会执行 VLAN/frame-types 分支**。
- 因此“GPL fast_path 缺 VLAN 检查”确实是保真度差异（性能/计数/本地 tag 重写路径），但**不是 B-02 的致因**。

### 3.4 `br_switchdev_port_vlan_add`（0x124120）与 VTU

官方 `br_switchdev_port_vlan_add` 无条件调用 `switchdev_port_obj_add(dev, &obj, extack)`（obj id=1，携带 vid/flags）。对照我方部署 `switch.ko`：

- `switch_port_obj_add()` 仅接受 `SWITCHDEV_OBJ_ID_PORT_MDB`/`HOST_MDB`，其余返回 `-EOPNOTSUPP`（`modules/switch_work_c6/switch_dev.c:393-396`）。
- 因此 `nbp_vlan_add → __vlan_vid_add → br_switchdev_port_vlan_add` 返回 `-EOPNOTSUPP`，bridge 回退 `vlan_vid_add()` 软件路径；**VTU 不会经 switchdev 写入**。这与 `$S/gsw/wp12e_vtu_rea.md` §5 的部署二进制复核一致。

---

## 4. 官方用户态契约（`/ros/nova/bin/bridge2`，`38870f2c…`）

### 4.1 `ABRCTL_SET_VLAN_OPTS`（112）— frame-types 进入内核

`$U/0x2b4a0.c`（`FUN_0002b4a0`）：

```
if (*(char *)(*(int *)(param_1 + 4) + 0x68) != '\0') {
    ...
    FUN_0004a7a0(auStack_14, 0x70 /* 112 */, port_ifindex,
                 (uint)*(byte *)(param_3 + 0x10) << 2 |
                 (uint)*(byte *)(param_3 + 0x12) << 3 |
                 *(uint *)(param_3 + 4), 0);
}
```

- `0x70` = `ABRCTL_SET_VLAN_OPTS`（`$K/net/bridge/ctl.h:74`）。
- 参数正是 `vlan_ingress`：bits[1:0]=frame_types（`param_3+4`）、bit2=ingress_filtering（`+0x10`）、bit3=tag_stacking（`+0x12`）。
- 内核侧 `br_ioctl.c:531` 把该字写入 `p->vlan_ingress`（或 `br->vlan_ingress`）。
- **本条回答了“property 是否经 bridge2 契约到达内核”：是，经 `SIOCDEVPRIVATE 0x89F0` + args[0]=112 到达 kernel bridge2。**

### 4.2 `ABRCTL_SET_SWITCH_GROUP`（104）— hw 端口让路的来源

`$U/0x2b5c4.c`（`FUN_0002b5c4`）：

```
if (param_3 == 0) { uVar2 = 0xffff; }         // 非硬件态：NOSWITCH 哨兵 0xffff
else { uVar2 = **(undefined4 **)(param_2 + 0x7c); }  // 硬件态：实际 group id
FUN_0004a7a0(&iStack_14, 0x68 /* 104 */, port_ifindex, uVar2, unaff_r5);
```

- 调用者 `FUN_0002b860` 是桥端口 add/remove 主路径：`SIOCBRADDIF` 成功后，若 switch 对象校验成功（`FUN_00018784`/`FUN_0001819c`），调用 `FUN_0002b5c4(param_1,param_2,1)`（`param_3=1`，硬件态）。
- 内核侧 `br_ioctl.c:429` 把 args[2] 写入 `p->switch_group`，并触发 FDB/组播 offload notifier。
- 板级佐证：`$S/board21_wp12c38/wp12c38_board38_report.md:133` 记录“桥端口 `hw=yes`（switch_group 已置位，FDB notifier 路径已武装）”；B-02 的 port print 带 `H - HW-OFFLOAD`。
- **待证**：B-02 时 `**(u32**)(p+0x7c)` 的实际数值（预期为 0 或小整数，而非 0xffff）；无法在不改内核/模块的情况下从现有板级证据读出。

### 4.3 0x89FE sub-6（switch VLAN opts）的调用者

- `switch.ko` 的私有 ioctl 契约（我方移植 `switch_port.c:1855-1862`）：
  ```
  case 6:
      if (!type->port_set_vlan_opts) break;
      port->opts = ... | (u16)((arg & 3) << 5) |
                   (u16)(((arg >> 2) & 1) << 7) |
                   (u16)(((arg >> 3) & 1) << 8);
      type->port_set_vlan_opts(port, arg & 3);
  ```
  即 sub-6 的 `arg & 3` 就是 frame_types，bit2=ingress_filtering，bit3=tag_stacking。
- Boot #46 串口运行期证据：`serial_boot46_main.log` 中 `TODO: implement en7581_gsw_port_set_vlan_opts` 共 **30 次**（首次 t=336.136 s，之后随桥端口/VLAN 配置反复出现），说明**官方用户态确实在运行期调用该 op**。
- **待证**：发送 sub-6 的具体进程。已索引的 `nova/bin/net`（4 处 0x89fe：sub 10/1/11）与 `nova/bin/bridge2`（6 处：sub 2/3/8/10）均无字面 sub-6 调用点；`portman` 反编译亦无 0x89fe（本波新增语料：`$R/pseudocode_user/nova__bin__portman/`，Ghidra 12.2）。候选为未索引 daemon 或经函数指针/共享库的间接调用。**不影响“请求已到达后端但被桩丢弃”的结论**——串口 TODO 即后端入口被调用。

---

## 5. B-02 机制重构（板级 + 代码链）

### 5.1 板级事实（Boot #46，`#141`）

| 证据 | 内容 | 路径/哈希 |
|---|---|---|
| B-02 正向 | `vlan-filtering=yes`；VLAN100 tagged=lan2 / untagged=s11vlan；tagged 广播注入后 `br0` rx **+19** | `$S/board28_wp12c46/40_extras/fix/b02n.json`（`096201dd…`）：`positive.br0=19` |
| B-02 负向 | 端口 `frame-types=admit-only-untagged`（CLI 规范化为 `admit-only-untagged-and-priority-tagged`）后，tagged 广播仍投递 `br0` **+10** | 同上 `negative.br0=10`；port print `b02n_port_print.txt`（`f78d17fd…`） |
| 端口硬件态 | `Flags: H - HW-OFFLOAD`，`0 H`；`hw=yes` | 同上 |
| VTU | 仅 `VID 0 members=0xff`；无 VID100 | `debugfs_b02n_final.txt`（`f9e63ad1…`）；`b02n.json.vtu100=[]` |
| 后端桩运行期 | 30 次 `TODO: implement en7581_gsw_port_set_vlan_opts` | `$S/board28_wp12c46/90_cleanup/serial_boot46_main.log:1582,1626,1729,…` |
| Boot #10 对照 | #136（F5 前）T2：`VTU VID100 members=0x44` | `$S/board10_gsw_matrix/wp12_board10_gsw_matrix_report.md`（`b3017806…`）§4 |

### 5.2 完整链路（带标记）

1. 用户态配置 `frame-types=admit-only-untagged`：
   - 经 `ABRCTL_SET_VLAN_OPTS`（112）写入 `p->vlan_ingress`（§4.1）；
   - 并经 0x89FE sub-6 请求 switch 后端编程硬件（运行期 TODO，§4.3）。
2. tagged 广播从 lan2（eth2）CPU punt 到内核；`br_handle_frame_finish` 因 `switch_group`（H 端口，真实 group）把 `src_port_hw_switched` 置 1。
3. bridge2 慢路径 `br_allowed_ingress`：VLAN100 查找通过，**frame-types 检查被 `src_port_hw_switched` 跳过** → 帧投递到 br0（`br0.rx +10`）。
4. 硬件本应在入口丢弃该 tagged 帧，但 `en7581_gsw_port_set_vlan_opts` 是 TODO 桩，PVC `ACC_FRM` 恒为 0（admit-all）。
5. VTU 无 VID100 属 F5 后预期（§6），不影响本链路（软件 VLAN 仍是主路径）。

### 5.3 为什么“补 bridge2 快路径 VLAN 检查”不能修 B-02

- B-02 是广播 → 官方快路径在 `*puVar18 & 1` 即返回 0；
- 即使不广播，官方快路径对帧型不符也只是返回 0 → 仍进慢路径 → 仍被 `src_port_hw_switched` 跳过；
- 因此快路径检查的作用是“让慢路径做决定”，而在 hw 端口上慢路径按官方设计不做 frame-types 决定。

---

## 6. VTU100 缺失的再裁定

| 事实 | #136（Boot #10 T2） | #141（Boot #46 B-02） | 解释 |
|---|---|---|---|
| 后端版本 | F5 **前** | F5 **后**（wp12e/#137 起） | F5 = `wp12e_f5_vtu_align.patch`（`87597ff3…`） |
| `port_add_vlan(vid=100, tagged)` | 写 VTU（members 0x44） | 直接返回（非 PVID） | 官方 alder `ppe_ops_port_add_vlan`（0x110a3c）：vid==1 早退、非 PVID 早退 |
| `vlan-filtering=yes` / set_vlan_opts | 旧实现置 `st->vlan_filtering`、写 PCR/PVC/PPBV1 | TODO 桩，不改 PCR/PVID/ACCEPT | 官方 alder/hk `port_set_vlan_opts`（0x1106d0）为 TODO 桩 |
| VTU100 | 0x44 | 无 | **F5 后预期**；T2 的 0x44 是旧扩展语义，和官方不一致 |

- `$S/gsw/wp12e_vtu_rea.md` §4.1/§4.2 给出官方 alder/hk 三函数语义与“官方用户态无 0x89FE sub 4/5/6 调用点”的旧结论；本波补充：**运行期确有 sub-6 调用到达后端**（串口 TODO），但该旧结论针对的是 0x89FE sub 4/5/6 的字面直接调用，二者不矛盾（sub-6 可能来自未索引进程/间接调用）。
- 结论：B-02 的“VTU 无 VID100”**不是**需要修复的项；把它当作缺陷会误导修复方向。

---

## 7. 官方 vs 我方源码：差异表

| # | 位置 | 官方二进制行为 | 我方源码 | 判定 |
|---|---|---|---|---|
| 7.1 | `fast_path_handler` RX 路径 | VLAN 使能时执行 `br_vlan_find()`/tag level/tag 重写/DHCP snooping 检查；帧型不符 `return 0` | `$K/net/bridge/fast_path.c:461` 直接 `if (br_opt_get(br,BROPT_VLAN_ENABLED) \|\| br->dhcp_snooping) return 0;` | **保真度差异**（性能/计数/本地 tag 改写路径）；**非 B-02 致因**（广播更早返回、且官方仅回落慢路径） |
| 7.2 | `br_allowed_ingress` frame-types | 按 `vlan_ingress & 3` 丢帧；`src_port_hw_switched=1` 时跳过 | `$K/net/bridge/br_vlan.c:558-565` 同逻辑；`:620-621` 同让路 | **一致**（逐语义对照） |
| 7.3 | `br_handle_frame_finish` 让路位 | 由 `switch_group != -1`（16 位）置位 | `$K/net/bridge/br_input.c:142/532`：`p->switch_group != BR_NOSWITCH`（`BR_NOSWITCH=-1u`，32 位） | **差异（哨兵）**：用户态发 `0xffff` 时，官方视作 NOSWITCH，我方视作“硬件组” → 我方会错误让路。B-02 的 H 端口预计是真实 group，故非本缺陷主因；列为独立缺陷（§9.3） |
| 7.4 | `en7581_gsw_port_set_vlan_opts` | 官方 alder/hk 参考件为 TODO 桩；MT7531 硬件契约要求 PVC `ACC_FRM` | F5 后 TODO 桩；`st->frame_types` **无任何写入者**；`gsw_acc_frm()` 恒取 0 | **B-02 根因**：用户态已下发 frame_types，后端未编程硬件 |
| 7.5 | bridge VLAN → switchdev | `br_switchdev_port_vlan_add` 无条件 `switchdev_port_obj_add` | 我方 bridge 同；但部署 `switch.ko` 对 VLAN obj 返回 `-EOPNOTSUPP` | **官方链路未接通**（与 wp12e 结论一致）；VTU 不写是预期 |
| 7.6 | 用户态 frame-types 打包 | `frame_types \| ingress_filtering<<2 \| tag_stacking<<3` | `ctl.h:52-60` 常量一致；`br_ioctl.c:531` 一致 | **一致** |

**GPL 5.6.3 源交叉核对**：`/home/free/xg-040g-md/fwdfast_rea/gpl/bridge2/fast_path.c:118-166` 的早退条件（`br_opt_get(br, BROPT_VLAN_ENABLED) || br->dhcp_snooping → return NULL`）与我方 `$K/net/bridge/fast_path.c:461` 逐语义一致；官方二进制 0x10fb48 多出的 VLAN 分支**不在 GPL 源中** → 7.1 是“GPL 源 vs 官方二进制”的差异（与 PPP stats 同类），不能以 GPL 源判定官方行为。`gpl/bridge2/br_vlan.c:489-494`（`br_allowed_frame_type`）与 `gpl/bridge2/br_input.c:88`（`src_port_hw_switched = p->switch_group != BR_NOSWITCH`）与官方二进制 0x117284/0x105f40 语义一致 → 7.2/7.3 是“GPL 源 = 官方二进制、我方移植需按 16 位哨兵对齐”的问题。7.4 的 TODO 桩来自官方 alder/hk REA（`wp12e_vtu_rea.md`），不是 GPL 源。

---

## 8. QEMU（S-5）结果

### 8.1 环境

| 对象 | 值 |
|---|---|
| 内核 | `Image.gz-k141` = `6b8e4630bafb55866d84892e691b968b6c369879eb8eee0c320da38231cae007`（Linux 6.18.60 #141） |
| initrd | `board26_wp12c43/build/initrd-fp-p0-wp12c43-mem.cpio` = `fc1a9c71…` |
| DTB | `virt-qemu-2g2c.dtb` = `7c1859f6…` |
| 启动 | `run_ros.sh`（WAN socket 19140；独立于并发波次）；CLI 经 hostfwd 22294 SSH（admin，lab 凭据） |
| 注入器 | `/tmp/qemu_inject_peer.py`（QEMU socket netdev 4 B 大端长度帧；构造 802.1Q VID100 或 priority VID0 广播） |
| 拓扑 | 桥 `b02` 仅 `ether1`（socket NIC，注入器侧）；`vlan-filtering=yes`；VLAN100 tagged=ether1 untagged=b02；VLAN1 untagged=b02；br 地址 `192.168.100.1/24` |

### 8.2 frame-types 矩阵（`/interface print stats` b02 RX-PACKET）

| 步骤 | frame-types | 注入 | RX-PACKET | 判定 |
|---|---|---|---|---|
| 1 | admit-all | 10 × tagged VID100 | 30 → 40（+10） | 入 |
| 2 | admit-only-untagged | 10 × tagged VID100 | 40 → 40（+0） | **丢** |
| 3 | admit-only-vlan-tagged | 10 × tagged VID100 | 40 → 50（+10） | 入 |
| 4 | admit-only-vlan-tagged | 10 × priority VID0 | 50 → 50（+0） | **丢** |
| 5 | admit-all | 10 × priority VID0 | 50 → 60（+10） | 入 |

- 与官方 `br_allowed_frame_type` 语义逐项一致；与 `admit-only-untagged-and-priority-tagged` 的 CLI 规范化一致。
- 证据：本目录 `qemu/frametypes_matrix.txt`、`qemu/inject_peer.log`、`qemu/ros_port_final.txt`。

### 8.3 QEMU 局限（显式）

- QEMU 无 GSW 实体端口：port print 无 `H - HW-OFFLOAD`（`0  ;;;` 无 H 旗标），`switch.ko`/`en7581_fp` 自检为 “GSW absent”。因此 `switch_group` 不会被设为硬件组，**QEMU 只能验证软件让路前的 frame-types 主体逻辑，不能复现 B-02 的硬件端口让路**。
- 该局限不削弱 §5 的结论：板级 port print 有 `H` 旗标；QEMU 恰好提供了“无 hw → 软件检查生效”的反证（步骤 2/4 正确丢帧）。
- 顺带的反证：若用户态在 QEMU 以 `0xffff` 调用过 `ABRCTL_SET_SWITCH_GROUP`，按我方 32 位 `BR_NOSWITCH` 比较会把该端口误判为硬件组而让路，步骤 2/4 应观测到 +10；实测 +0，说明该场景未发生 `0xffff` 调用（或值仍为初始 `-1u`）。这支持 §9.3 的哨兵差异是独立、未被本场景触发的缺陷。

### 8.4 任务书 QEMU 门逐项状态

| 门 | 状态 | 说明 |
|---|---|---|
| (a) B-02：`admit-only-untagged` 丢 tagged + 其它两值语义 | **PASS（软件端口）/ 硬件端口不可复现** | §8.2 矩阵；QEMU 无 GSW 实体端口、无 H 旗标，`switch_group` 不置位 |
| (b) VTU100 在官方 setup order 下存在 | **NOT-RUN（不适用）** | 本波无修复/无构建；且 F5 后“非 PVID tagged add 不写 VTU”才是官方语义（§6） |
| (c) IT-BR-02 V 序列回归 | **NOT-RUN** | 无内核/模块改动，无新内核可回归 |
| (d) merge gate 0 FAIL | **NOT-RUN** | 无构建 |
| (e) 官方 parity 子集（bridge lifecycle） | **NOT-RUN** | 无构建；建议随 §9.2 的模块波执行 |

---

## 9. 裁定与下一步（STOP 说明）

### 9.1 本波不执行原计划的 bridge2 补丁与 #142

- 任务硬规则：若 REA 证明执行点不在 bridge2，则 STOP 并报告修正机制，而不是打错层。
- 证据链（§3/§4/§5）：kernel bridge2 的 frame-types 软件检查按官方二进制**有意跳过** hardware-switched 端口；官方用户态通过 sub-6 把 frame-types 交给 switch 后端；我方后端是 TODO 桩。
- 因此本波：
  - **未修改 `$K/net/bridge/` 任何文件**；
  - **未构建 #142**，#141 内核与模块集保持不变；
  - **未 stage Boot #47**；
  - 未对板卡做任何操作。

### 9.2 建议的最小 S-1 修正（下一波授权后执行）

补丁草案：`patch_proposal/0001-en7581-fp-frame-types-pvc-acc-frm.patch`（仅修改 `modules/en7581_fp_work_lag/en7581_gsw.c`）。

```
int en7581_gsw_port_set_vlan_opts(struct switch_port *port, u32 flags)
{
        struct en7581_fp *fp = gsw_fp_for_mac(port->mac);
        struct en7581_gsw_port_state *st;
        unsigned long lflags;

        if (!fp || gsw_port_is_cpu(port))
                return 0;

        st = &gsw_ports[port->id & 0x7];
        st->frame_types = flags & 0x3;          /* ADMIT_ALL/TAGGED/UNTAGGED */

        spin_lock_irqsave(&fp->gsw_lock, lflags);
        gsw_rmw(fp, MT7530_PVC_P(port->id & 0x7), ACC_FRM_MASK,
                gsw_acc_frm(st->frame_types));
        spin_unlock_irqrestore(&fp->gsw_lock, lflags);

        return 0;
}
```

- 只做“保存 + 立即写入口端口 PVC ACC_FRM”，不恢复 F5 删掉的 PCR/PVID/VLAN_ATTR 编程，避免把已裁定的官方差异重新引入。
- 预期效果：`admit-only-untagged` 时入口端口 PVC ACC_FRM=2（untagged only），MT7531 兼容 GSW 在入口丢弃 tagged 帧；B-02 的 br0 计数不再增长。
- 验证要求：模块级构建 + QEMU（需 GSW 模型/真实端口）或真机 A/B；`frame-types` 三值 + `hw=yes/no` 对照；IT-BR-02 V 序列回归。
- S-1 豁免草稿：同目录 `S1_EXEMPTION_ENTRY.md`。

### 9.3 独立缺陷（建议另立项，不在本波修改）

**`BR_NOSWITCH` 哨兵不一致**：

- 官方用户态 `FUN_0002b5c4` 对“非硬件态”发 `0xffff`（16 位哨兵）。
- 官方内核 `br_handle_frame_finish` 以 16 位 `!= -1` 解释，即 `0xffff` = NOSWITCH。
- 我方 `br_private.h` `BR_NOSWITCH=-1u`（32 位），`br_input.c:142/532`、`br_ioctl.c:429`、`br_if.c:466` 均按 32 位比较/初始化；用户态发 `0xffff` 时被我方视为真实 switch group → **错误让路**。
- 影响面：曾进入硬件、后转 `hw=no` 但仍在桥内的端口；或 `switch_group=0xffff` 的任何端口。B-02 的 H 端口预计为真实 group（非 0xffff），故非本缺陷主因；但建议下一波在 `br_ioctl` 入口把 `args[2]==0xffff` 归一到 `BR_NOSWITCH`，或把比较改成 16 位语义。
- 证据：REA 0x2b5c4/0x105f40；我方源码行如上。

### 9.4 建议的重新立项口径

| 项 | 内容 |
|---|---|
| 目标 | `en7581_fp` 模块最小补丁（§9.2）+ 模块构建 + FIT（替换 `ros/en7581_fp.ko`，非内核 Image） |
| 验收 | 板级 B-02 负向 `br0` 增量 0；正向 tagged 数据面保持；`hw=no` 软件路径仍正确；IT-BR-02 V 序列回归；0 crash |
| 构建纪律 | 单模块构建后从备份恢复 `Module.symvers` 并复核 `8d6da9db…`；记录新模块哈希与 FIT 哈希 |
| 冻结边界 | `switch.ko`/`bridge2` 零改动；`en7581_fp` 属后端模块，按 S-1 证据 + 豁免 + 可回退补丁执行 |
| 待补证据 | B-02 时 `switch_group` 实际值；GSW CPU 口 tag 保留行为；sub-6 发送进程；PVC ACC_FRM 在 EN7581 GSW 的位语义（RM 对照） |

---

## 10. 构建记录

- **本波未构建**。`#141` 内核与既有模块集保持原状，回收站/构建树未写入。
- 参考哈希（未变化）：
  - 内核 Image `6b8e4630…`（#141）；
  - `Module.symvers` 基线 `8d6da9db5ce4ff59b5532d0db282842a2d023a1846e6c8a7a08d148c90476b7f`；
  - `en7581_fp.ko` 交付 `5b900d15…`；
  - `switch.ko` `678f0e0d…`；`packet_hook.ko` `b6f4d15f…`。
- 未构建原因见 §9.1：原计划（bridge2 内置 → 内核 Image #142）与 REA 结论冲突。

---

## 11. Boot #47 输入（未 stage）

- 本波未生成新内核/新 FIT，故无 Boot #47 输入。
- 若下一波按 §9.2 执行，则输入应为：新 `en7581_fp.ko` + 新 FIT（仅替换该模块）+ 板级门（B-02 负向 + B-01/IF-07/SW-11 回归 + IT-BR-02 V 序列）。
- 现有 `13b17800…` FIT 与 #141 内核保持可回退。

---

## 12. 待证清单

| # | 项 | 现状 | 需要的证据 |
|---|---|---|---|
| 1 | B-02 时 `p->switch_group` 实际值 | 板级 H 旗标 → 预计真实 group（0/小整数）；未能直读 | 下一波模块/内核调试打印，或 `/sys`/debugfs 暴露 |
| 2 | 0x89FE sub-6 的发送进程 | 后端入口已被调用（串口 TODO ×30）；已索引 userspace 无字面调用点 | 未索引 daemon 的反编译，或运行期 `current->comm` 打印 |
| 3 | GSW CPU 口是否保留 802.1Q tag | CPU PVC EG_TAG=1（consistent）、PORT_SPEC_TAG=1，倾向保留；未做帧级抓包 | 板级 tcpdump/镜像或 CPU 口寄存器实验 |
| 4 | EN7581 GSW PVC `ACC_FRM` 位语义 | 沿用 MT7531 兼容编码 0=all/1=tagged/2=untagged（`gsw_acc_frm`） | MT7531 RM 对照 + 板级 A/B |
| 5 | `BR_NOSWITCH` 哨兵影响的板级实例 | 代码差异已证；是否有端口实际收到 `0xffff` 未证 | 下一波 ioctl 参数打印/审计 |
| 6 | 官方 fast path VLAN/tag 重写路径的性能价值 | 差异已证；未量化 | 后续 fidelity 专项（非 B-02） |

---

## 13. 证据索引与哈希

### 13.1 REA 伪代码（官方 bridge2.ko，`e492c37e…`，profile `79602b89…`）

| 函数 | 地址 | 伪代码路径 | sha256 |
|---|---|---|---|
| `fast_path_handler` | 0x10fb48 | `$R/pseudocode/lib__modules__5.6.3__net__bridge__bridge2/functions/0x10fb48.c` | `d3bb126e…` |
| `br_handle_frame_finish` | 0x105f40 | 同上 `0x105f40.c` | `e434e5d4…` |
| `br_allowed_ingress` | 0x117284 | 同上 `0x117284.c` | `8dde0b96…` |
| `br_handle_frame` | 0x106520 | 同上 `0x106520.c` | `7a6270f4…` |
| `br_vlan_find` | 0x117820 | 同上 `0x117820.c` | `4510fdb7…` |
| `nbp_vlan_add` | 0x118e10 | 同上 `0x118e10.c` | `8ebebd4c…` |
| `br_switchdev_port_vlan_add` | 0x124120 | 同上 `0x124120.c` | `0960217d…` |
| `br_dhcp_snooping_needs_slow_path` | 0x11d680 | 同上 `0x11d680.c` | `3dd8bbd5…` |
| `fast_path_vlan_level` | 0x11fa88 | 同上 `0x11fa88.c` | `106b52da…` |

### 13.2 REA 伪代码（官方用户态 `bridge2`，`38870f2c…`，profile `67e3bc83…`）

| 函数 | 地址 | 路径 | sha256 |
|---|---|---|---|
| SET_VLAN_OPTS builder | 0x2b4a0 | `$R/pseudocode_user/nova__bin__bridge2/functions/0x2b4a0.c` | `ef37fa4a…` |
| SET_SWITCH_GROUP builder | 0x2b5c4 | 同上 `0x2b5c4.c` | `add1023e…` |
| SET_PORT_OPTS builder | 0x2b518 | 同上 `0x2b518.c` | `72a189e7…` |
| bridge ioctl wrapper | 0x4a7a0 | 同上 `0x4a7a0.c` | `5cbe01f2…` |
| HW port enable/`vlan-dev` | 0x38d00 | 同上 `0x38d00.c` | `fafeb15b…` |

> 全量哈希（含两个语料的 analysis profile digest）见本目录 `rea_hashes.txt`（已纳入 `SHA256SUMS`）。

### 13.3 我方源码

| 文件:行 | 内容 |
|---|---|
| `$K/net/bridge/fast_path.c:461` | `if (br_opt_get(br, BROPT_VLAN_ENABLED) || br->dhcp_snooping) return 0;` |
| `$K/net/bridge/br_vlan.c:558-565` | `br_allowed_frame_type()` |
| `$K/net/bridge/br_vlan.c:620-621` | `if (!src_port_hw_switched && !br_allowed_frame_type(...)) goto drop;` |
| `$K/net/bridge/br_input.c:142,532` | `src_port_hw_switched = p->switch_group != BR_NOSWITCH;` |
| `$K/net/bridge/br_ioctl.c:429,531` | SET_SWITCH_GROUP / SET_VLAN_OPTS 处理 |
| `$K/net/bridge/ctl.h:52-60,66,74` | `BR_IN_*` 与命令号 |
| `$W/switch_work_c6/switch_port.c:1855-1862` | 0x89FE sub-6 契约 |
| `$W/switch_work_c6/switch_dev.c:393-396` | VLAN switchdev 返回 `-EOPNOTSUPP` |
| `$W/en7581_fp_work_lag/en7581_gsw.c:831-840` | `gsw_acc_frm()` |
| `$W/en7581_fp_work_lag/en7581_gsw.c:854,1783,1814` | `st->frame_types` 仅被读取 |
| `$W/en7581_fp_work_lag/en7581_gsw.c:1863-1885` | `port_set_vlan_opts` TODO 桩（F5 后） |

### 13.4 板级/文档

| 对象 | 路径 | sha256 |
|---|---|---|
| B-02 负向结果 | `$S/board28_wp12c46/40_extras/fix/b02n.json` | `096201dd…` |
| B-02 正向结果 | `$S/board28_wp12c46/40_extras/fix/b02f.json` | `597553e9…` |
| B-02 端口 print | `$S/board28_wp12c46/40_extras/fix/b02n_port_print.txt` | `f78d17fd…` |
| B-02 VTU 快照 | `$S/board28_wp12c46/40_extras/fix/debugfs_b02n_final.txt` | `f9e63ad1…` |
| Boot #46 串口 | `$S/board28_wp12c46/90_cleanup/serial_boot46_main.log` | 见板级 SHA256SUMS.board46 |
| Boot #10 报告 | `$S/board10_gsw_matrix/wp12_board10_gsw_matrix_report.md` | `b3017806…` |
| Board38 switch_group 记录 | `$S/board21_wp12c38/wp12c38_board38_report.md` | `e1951717…` |
| F5 VTU 对齐补丁 | `$S/en7581_fp/wp12e_f5_vtu_align.patch` | `87597ff3…` |
| VTU REA | `$S/gsw/wp12e_vtu_rea.md` | `74378a3f…` |

### 13.5 QEMU（本波新增）

| 对象 | 路径 | 备注 |
|---|---|---|
| frame-types 矩阵 | `$E/qemu/frametypes_matrix.txt` | §8.2 |
| 注入器日志 | `$E/qemu/inject_peer.log` | 含 `inject n=10 vid=…` 与接收帧摘要 |
| QEMU 身份 | `$E/qemu/qemu_identity.txt` | 内核/initrd/DTB/脚本哈希 |
| 端口终态 | `$E/qemu/ros_port_final.txt` | 无 H 旗标（软件端口） |
| 资源 | `$E/qemu/ros_resource.txt` | 7.26beta7 / #141 |

---

## 14. 自校验

1. 本文件所有引用行号均由服务器 `grep -n` 实测；所有 sha256 均由 `sha256sum` 实测。
2. 同目录 `SHA256SUMS` 覆盖本文件、patch 草案、豁免草稿与 `qemu/` 证据；生成后 `sha256sum -c` 全部 OK。
3. 本波未写 `$K`、未写 `$W`、未构建、未上板、未 git push；QEMU 实例与注入器按精确 PID 停止。
4. 并发波次保护：本波使用独立 WAN 端口 19140 与 `/tmp/wp12s11r2`；未触碰 `punt_race`/`wp12v`/`m2`/`m3b` 等既有实例。

（报告结束）
