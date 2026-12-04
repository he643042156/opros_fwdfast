# WP12E：VTU 对齐修复 + 17 模块重建 + initrd wp12e + FIT wp12e 集成笔记（Wave 13e）

- 角色：wp12e 集成子代理（服务器端；**未上板、未 git、未重建内核、未改 $K**）
- 日期：2026-12-01（服务器本地 CST = UTC+8）
- 目标板：Nokia XG-040G-MD（Airoha EN7581 / AN7581 GSW）
- 构建机：ax3lab（ubuntu 6.8.0-151-generic）
- 内核基线：`Linux 6.18.60 #137`（`Image.gz` `2c019555…`；本波只读取/链接，未重建）
- 权威输入：
  - `$S/gsw/wp12e_vtu_rea.md`（sha256 `74378a3f1a34c67be0f062ba65f3d14bb27c0390914fc17432de6c25f9af4d8c`）
  - `$S/en7581_fp/wp12e_f123_notes.md`（F1-F4 已实施；§5 修订版验收判据）
  - `$S/kernel/wp12d_build_notes.md`（initrd/FIT 生产流程）
  - `$S/gsw/wp12e_wedge_rea.md`（楔死背景与 S0-S8；其 F1-F4 已实现，本波未重做）
- 路径缩写：
  - `$R=/home/free/xg-040g-md/fwdfast_rea`
  - `$K=$R/ros-kernel/linux-6.18.60-realdev`（#137）
  - `$W=$R/work/fwdfast_kmod`
  - `$S=$W/realdevice_merge/staging/wp12`
  - `$T=/home/free/xg-040g-md/src/ponwrt/staging_dir/toolchain-aarch64_cortex-a53_gcc-14.4.0_musl`
  - `$B=/home/free/xg-ros/build`

**纪律声明（本波实际执行）**：未访问板卡（未 ping/登录 CLI/compat/串口/继电器，未上电或重启）；未做任何 git 操作（R-09）；
未重建内核，构建前后 `$K` 的 `Image.gz`/`Image`/`vmlinux`/`.config`/`Module.symvers`/`.version` 哈希逐字节一致；
`/srv/tftp` 仅新增 `xg-md/xg-md-fwdfast-p0-wp12e.itb`，未覆盖/删除任何既有镜像（m22/wp11d/wp12b/wp12c/wp12d/DTB 哈希与 mtime 前后一致）；
未修改任何既有 `SHA256SUMS` 文件；`realdevice_merge/` 之外无构建产物进入 Windows 镜像。

---

## 0. 结论速览

| 项 | 状态 | 关键结果 |
|---|---|---|
| Task A：VTU 对齐（F5） | **PASS** | 三函数按 `wp12e_vtu_rea.md` §6.2 实现；独立 patch 5 hunks；clean apply→`f0bef7b1…`，reverse→`7236686c…`；首编 `rc=0`，无 trivial 修复 |
| Task B：17 模块重建/验证 | **PASS** | `build_all.sh` 17/17 `rc=0`；`verify.sh` `overall: PASS`；16 个未触及模块逐字节不变；`en7581_fp.ko` 新值 `1,203,496 B / c833461f…` |
| Task C：initrd wp12e | **PASS** | `109,023,704 B / 517ccef8…`；1,554 条目不变；**恰 2 个 payload 变化**；newc parse→emit 对源逐字节 round-trip 证明 |
| Task D：ITS/FIT | **PASS** | ITS `1,186 B / a81860e7…`（仅 2 行变化）；ITB `125,823,339 B / 9181f559…`；6 组半开区间全部不相交；FIT 源末端→fdt 余量 **4,200,085 B**；成员哈希与输入逐一匹配 |
| Task E：staging/镜像 | **PASS** | 本笔记 + `SHA256SUMS.wp12e_build`（`sha256sum -c` 全 OK）；Windows 镜像 **197/197**，规范化 manifest `09b86a3f…`（服务器=Windows） |
| `$K` 完整性 | **PASS** | #137 六个关键对象构建前后一致；未写 `$K` |
| `/srv/tftp` 保护 | **PASS** | 6 个受保护文件哈希+mtime 快照 diff 为空；仅新增 wp12e.itb |
| 意外 | 记录 | F1-F4 波遗留的 `en7581_fp/en7581_gsw.c.orig`（中间态备份）已隔离到 `/tmp/wp12e_f5_quarantine/`，见 §7.4 |

---

## 1. 预状态核对（构建前实测）

| 对象 | 大小 (B) | SHA-256 | 与任务书 |
|---|---:|---|---|
| `$K/arch/arm64/boot/Image.gz` (#137) | 16,773,564 | `2c0195554b3d6a9388b67aeb2b0204db4c38c4dd6d2a3ce566f2ffa017ce5f4b` | 一致 |
| `$K/arch/arm64/boot/Image` (未压缩) | 40,611,848 | `ac8293277d34ab39f6c18409579322173273702f52977bd8fed142095e6cae17` | — |
| `$K/vmlinux` | 110,118,208 | `255ee46d73cd776da722a7ef0c6cbd431ba9760e6a939ee0005f83c0c60ac2ee` | 一致 |
| `$K/.config` | 133,599 | `b6cf0635c2c0633516a702e26b9508041294434a5521ff9c70a0b9291f737c61` | 一致 |
| `$K/Module.symvers` | 543,731 | `2eeaac34098ca16e587da6a60f9b91784ede6e0b5da58d3e3df740452c515aac` | 一致 |
| `$K/.version` | 4 | 内容 `137` | 一致 |
| `$K/drivers/net/wireguard/wireguard.ko` (#137) | 1,040,264 | `b97e1b90a9c0ca1a1e83783508910791eb63702fac8ed4b5c38ed9ac279decde` | 一致 |
| `$K/net/ipv4/udp_tunnel.ko` | 178,584 | `7c568b8b03e52af6dcdc1d4051786472c84678bb6941febdc6eb1ff22f13fbf7` | 一致 |
| `$K/net/ipv6/ip6_udp_tunnel.ko` | 83,168 | `17e5a96bea5f1d5b1c0ffd803948dacb833f758a67ea8762ebccb06bd6f2f9a6` | 一致 |
| `$K/lib/crypto/libchacha20poly1305.ko` | 84,112 | `81d1902de502324b8d915658fac4c11d2da10834802711b55668a3795bee01a0` | 一致 |
| `$K/lib/crypto/libcurve25519.ko` | 274,216 | `3dcb3525819962c8350604deb9341582a13e46375d26be352ab1378f5d6f105e` | 一致 |
| `$W/en7581_fp/en7581_gsw.c`（F1-F4 后，F5 前） | 59,233 | `7236686cbf64cffc60dff0563247a2002489c9db2b75ab504f0164517fa365dd` | 一致 |
| `$W/en7581_fp/en7581_main.c`（F3 后） | 24,480 | `3a2c9d66f0880b5c831a7e7699c82ab25c82bf68d17bda7f0907a2f8756caec9` | 一致 |
| `$W/en7581_fp/en7581_fp.h` | 15,518 | `2ab8905b489a424749e8a3d6df01f16f7de51875442f192a8e8e5bf4eb95f4f4` | 一致 |
| `$W/en7581_fp/en7581_gsw.h` | 10,821 | `887202b91427801f36c0b6dd3587be78cce6bae37598eb586612fc6c7b857f96` | 一致 |
| `$B/initrd-fp-p0-wp12d.cpio` | 109,024,312 | `1f2a9a296319fd69ca8e3bfc51d3ff1883918cfe84cb1104050f7abccaf8a804` | 一致 |
| `$B/xg-md-fwdfast-p0-wp12d.its` | 1,186 | `b030f5cff3b6574967f7b360a1f2761474113da32459d8ecee87ade63886a5a8` | 一致 |
| `/srv/tftp/xg-md/xg-md-fp-p0-wp9dbg.dtb` | 24,281 | `61c47d1d795671114a56c814cfc4c75f46567ffdaf395da9b7b7a4232caa60e2` | 一致 |
| `/home/free/real/wp11/wp12a_bootargs_dbg.txt` | 845 | `3844e316d668ecfc529deea49ec03c57fac96dee17c34415e7a4ba5e85045f8d` | 一致（不变） |

17 模块全部与任务书「Current 17-module set」逐项一致（含 `xt_misc 146,552 B / 52775a18…`、`en7581_fp 1,216,664 B / 21912ef2…`）；此处不重复列表，见 §6 部署集表。

---

## 2. Task A：VTU 对齐修复（F5，en7581_fp 后端）

### 2.1 REA 裁决与修复规格

`$S/gsw/wp12e_vtu_rea.md` §4.2 判定 Boot #5 的 VTU 行为相对官方 alder/hk **DIVERGENT**（三点不一致）：
1. 端口加入桥（PVID=1）：官方 `vid==1 → return 0`，不写 VTU；Boot #5 写了 VID 1（members 0x44）。
2. `bridge vlan add 100 tagged`：官方非 PVID **不编程**；Boot #5 写了 VID 100。
3. `vlan-filtering=yes`：官方 `port_set_vlan_opts` 是 TODO 桩；Boot #5 改了 PCR security mode 与 PPBV1。
4. 端口离桥：官方清成员位并**无效化条目**；Boot #5 留下 CPU-only（members 0x40）残留。

按 R-01/S-1「以官方二进制为准」，实现 §6.2 修复规格（仅 `$W/en7581_fp/en7581_gsw.c` 三个函数）：

| # | 函数 | 实现要点 | 官方证据 |
|---|---|---|---|
| F5-1 | `en7581_gsw_port_add_vlan()` | `vid==1` 早退；仅 `EN7581_GSW_VLAN_PVID` 时编程；`UNTAGGED/FORCE` 只打印；非 PVID add 直接返回；**不再自动加入 CPU 成员** | alder `ppe_ops_port_add_vlan`（源码注 **0x110a3c**，`$W/alder_eth/alder_switch_ops.c:307-353`）；hk_eth 0x1098a0 同构（REA §4.1） |
| F5-2 | `en7581_gsw_port_del_vlan()` | 清端口成员位；当条目无其他成员时由 `gsw_vlan_update()` 写 `VAWD1=VAWD2=0`（条目无效化），不保留 CPU-only 残留；`vid==0` 仍保留 | alder `ppe_ops_port_del_vlan`（源码注 **0x110b88**，`:355-386`：清位后 `d[0] &= ~1` valid=0）；hk_eth 0x1099f8 |
| F5-3 | `en7581_gsw_port_set_vlan_opts()` | 退化为官方 TODO 桩：只打印 `TODO: implement %s` 并返回 0；不改 PCR/PVID/ACCEPT；ops 表项保留 | alder `ppe_ops_port_set_vlan_opts`（源码注 **0x1106d0**，`:474-480`）；hk_eth 0x109380；REA §6.2.3 |

> 说明（F5-2）：`gsw_vlan_update()`（`en7581_gsw.c:485-527`）的 del 分支在 `members == 0` 时已写 `v1=0; v2=0` 并执行 `VTCR WR_VID`；此前因 add 自动加入 CPU 位，`members` 永远不会归零，所以 Boot #5 留下 0x40 残留。F5-1 去掉 CPU 自动成员后，F5-2 的无效化路径自然生效。按任务约束，本波**未修改** `gsw_vlan_update()`（三函数之外）。

### 2.2 修改后的代码语义（行号为 F5 后）

- `en7581_gsw_port_add_vlan()`：`:1483-1556`；`vid==1` 早退 `:1498-1503`；flags 门控与打印 `:1527-1539`；仅 PVID 时 `gsw_vlan_update(fp, vid, id, egress, true)` 且无 CPU 成员 `:1545-1553`。
- `en7581_gsw_port_del_vlan()`：`:1558-1599`；无效化由 `gsw_vlan_update()` 完成，注释引用 0x110b88 `:1579-1586`。
- `en7581_gsw_port_set_vlan_opts()`：`:1601-1615`；纯桩 `(void)port; (void)flags; pr_info("TODO: implement %s\n", __func__); return 0;`。
- ops 表项未动：`en7581_switch_ops.c` 保持 `7474ae7a…`（`.port_add_vlan/.port_del_vlan/.port_set_vlan_opts` 在 `:249-251`），0x89FE sub 4/5/6 ioctl 路径不变。

### 2.3 变更与独立补丁

| 项 | 值 |
|---|---|
| 修改前 `en7581_gsw.c` | 59,233 B / `7236686cbf64cffc60dff0563247a2002489c9db2b75ab504f0164517fa365dd` |
| 修改后 `en7581_gsw.c` | 59,154 B / `f0bef7b19c837ed154752b5124d67cdfc485d90a4fe118034c72af3255178c88` |
| pristine 备份 | `/tmp/wp12e_f5_vtu_align_pristine/`（gsw.c/main.c/fp.h/gsw.h/switch_ops.c，哈希见 §2.4） |
| patch | `$S/en7581_fp/wp12e_f5_vtu_align.patch`，4,410 B / `87597ff32736904f3a97109204cade52a8989abb404240532de32ac185ed4a0a` |
| 结构 | 5 hunks（`@@ -1486,7 +1486,7 @@`、`@@ -1495,6 +1495,13 @@`、`@@ -1517,27 +1524,32 @@`、`@@ -1564,6 +1576,11 @@`、`@@ -1583,43 +1600,16 @@`） |
| clean apply | `cd /tmp/wp12e_f5_patchtest && patch -p1 < patch` → `en7581_gsw.c = f0bef7b1…`，与工作树 `cmp` 相同 |
| 单独 reverse | `patch -p1 -R < patch` → `en7581_gsw.c = 7236686c…`，与 pristine `cmp` 相同 |
| 编译 | 首编 `rc=0`，**无需 trivial 修复**；`/tmp/build_en7581_fp.log` 无 `error:` |

> 本波仅 `en7581_gsw.c` 一个源文件变化（相对 F1-F4 状态：`diff -rq` 仅该文件 differ）；`en7581_main.c`、`en7581_fp.h`、`en7581_gsw.h`、`en7581_switch_ops.c` 逐字节未变；F1（`(user & ~BIT(i)) | BIT(CPU)`）、F2（`netif_tx_start_all_queues`）、F4（`gsw_debugfs_matrix_show`）标记均在，F3 在 `en7581_main.c` 未动。

### 2.4 变更前后源文件哈希

| 文件 | 修改前 | 修改后 |
|---|---|---|
| `en7581_gsw.c` | `7236686c…`（59,233 B） | `f0bef7b1…`（59,154 B） |
| `en7581_main.c` | `3a2c9d66…`（24,480 B） | 同左（未改） |
| `en7581_fp.h` | `2ab8905b…`（15,518 B） | 同左（未改） |
| `en7581_gsw.h` | `887202b9…`（10,821 B） | 同左（未改） |
| `en7581_switch_ops.c` | `7474ae7a…`（7,540 B） | 同左（未改） |

### 2.5 S-1 豁免条目（VTU 对齐）

```yaml
id: S-1 / wp12e-f5-vtu-align
scope: en7581_fp 芯片后端（非冻结通用模块；R-03 允许修改芯片后端）
reason: |
  wp12e_vtu_rea.md §4.2 裁决 DIVERGENT：Boot #5 的 VID-1 编程、非 PVID tagged 编程、
  vlan-filtering 改 PCR/PPBV1、离桥 CPU-only 残留，四点均与官方 alder/hk 语义不一致。
  按 R-01/S-1「与 RouterOS 官方二进制冲突时以官方为准」，后端 VLAN ops 向官方对齐；
  这是相对此前 EN7581 扩展语义的行为收缩（去除官方没有的硬件 VLAN 扩展）。
impact: |
  仅 en7581_fp.ko 的 port_add_vlan/port_del_vlan/port_set_vlan_opts 三个 ops
  （唯一可达链为背端口 netdev 的 SIOCDEVPRIVATE 0x89FE sub 4/5/6；官方用户态无调用点）。
  switch.ko/bridge2/packet_hook 零改动；F1-F4 零改动；官方用户态零改动；
  bridge2 软件转发/过滤路径不变（PON R6：不得声称硬件 vlan offload 已接通）。
verification: |
  构建门 G1-G4；Boot #6 的 VTU 后修预期（§9.5）；S0-S8 安全序列（wedge REA §4.1）
  与修订版验收判据（wp12e_f123_notes.md §5）。
rollback: |
  独立 patch wp12e_f5_vtu_align.patch；`patch -p1 -R` 后源码回 7236686c…，
  重建 en7581_fp.ko 预期回到 F1-F4 记录值 21912ef2…（1,216,664 B）。
```

---

## 3. Task B：17 模块重建与验证

### 3.1 命令与结果

```bash
KDIR=$K WORK=$W TOOLCHAIN=$T $W/build_all.sh
# 17/17 rc=0（每模块日志 /tmp/build_<module>.log）

KDIR=$K WORK=$W TOOLCHAIN=$T $W/verify.sh /tmp/wp12e_verify.txt
# overall: PASS；rc=0
```

- `verify.sh` 完整输出：`$S/evidence/wp12e_verify.txt`（`37234e50…`），`overall: PASS`，17 个 `build rc=0`。
- `en7581_fp` 单模块日志：`$S/evidence/wp12e_build_en7581_fp.log`（`5dce90df…`），无 `error:`。
- 未产生 `.rej`/`.orig`（F1-F4 波遗留的 `en7581_gsw.c.orig` 已按 §7.4 隔离）。

### 3.2 16 个未触及模块：逐字节不变（与任务书表一致）

| 模块 | 大小 (B) | SHA-256 | 与预状态 |
|---|---:|---|---|
| packet_hook | 1,311,000 | `edc61bbab8e466aac326da3ba2e944073bc3d7d3e857b244971ba89d3be09099` | 一致 |
| mpls_fp | 78,256 | `6959693919b7dd950b2142c6edee596a5e91ab1aa58f2f831d4dca192755a858` | 一致 |
| cls_linear | 132,080 | `3e9a0b869f4c2cb08dc2bb604d442a5808360a0cbdf894dc9be938a87517c68b` | 一致 |
| cls_fw | 117,088 | `c6b9e53bd97fdc38f0b1d34b8135472bcc4f372eedb84b2e9a974a2ea2fa9cb9` | 一致 |
| pppoefp | 71,776 | `b1b99cc736133707340937413c69e54d0729bdd3f779788804f255dd45e9f1b0` | 一致 |
| xt_misc | 146,552 | `52775a186031ac6ae126c4d0d9fe302b45b8d8418af9dda29d3348b91cc61d13` | 一致（全值不变） |
| l2tp | 377,008 | `7df17ea3753c1a9e781f67ec9a793fcf61a4aa056ed40289b3e8222392d47ccf` | 一致 |
| vxlan2 | 626,136 | `d2ff893fbd36e954702ac29fab28935519057c3c67003d46d446c4f106a77d93` | 一致 |
| unicl | 553,088 | `62aa35de218cc08a9b34577bd0326fcf759b9efc790b97ee2a1ccc24ca4ce47c` | 一致 |
| phy_helper | 743,824 | `c4aa9dd7c9151ac6b05e94cdb2c48a968163c1a35e808d9d6c8ffa229ba50115` | 一致 |
| switch | 557,792 | `92681cf805fd20a0f7e494df6da6941b7a138dbd3c3e6fb728680cb48109bd9d` | 一致（switch.ko 零改动） |
| traffic_gen | 225,232 | `275df9a20d894360daae0739d898c10968e9551e75e0c9a5db16cfd118a5c6e5` | 一致 |
| dot1x | 94,840 | `64b8627c9742bf942091c289f454bfcc390e6a737bfc4cfa193dfd7bb400fd3a` | 一致 |
| romon | 73,344 | `5944e4b8d343c0feb4c213da76231fa20819d729c068afaa6ccfb98603adba54` | 一致 |
| alder_eth（构建不部署） | 1,388,848 | `eb368e09a2957a4a1c3212044b68420fc5ba4bfa982689b3d6136a36c88ef76d` | 一致 |
| imq | 103,696 | `3022f0320856f2798937d21d7c9d48f4660f6fb94899c00f76b9111158732d87` | 一致 |

### 3.3 `en7581_fp.ko`：本波唯一变化模块

| 项 | 值 |
|---|---|
| 旧（F1-F4，被替换） | 1,216,664 B / `21912ef260e71fdf52259837061116e62f62b0ca0b7811ecd8c56eb18b2894fc` |
| 新（F5） | **1,203,496 B** / **`c833461fe5eff71e1010d201c24e4284c19a2742b133636b698f8f089ad60d75`** |
| 大小差 | **−13,168 B**（预期：opts 函数体的 PCR/PVC/PPBV1 写入与 CPU 成员二次 `gsw_vlan_update` 被删除） |
| vermagic | `6.18.60 SMP mod_unload aarch64` |
| depends | `switch,packet_hook,phy_helper` |
| license | GPL |
| 符号抽查 | `T en7581_gsw_port_add_vlan`、`T en7581_gsw_port_del_vlan`、`T en7581_gsw_port_set_vlan_opts`、`t gsw_vlan_update.isra.0`、`t gsw_port_pvid_program`、`t gsw_port_matrix`（F1）、`t gsw_debugfs_matrix_show`（F4）、`t en7581_master_tx_timeout`（F3）；`U netif_tx_wake_queue`/`U switch_tx_timeout` 保留 |

**漂移结论**：除上述源级可归因的 F5 变化外，无其它模块或构建环境漂移；16/16 未触及模块哈希与预状态逐字节相同。

### 3.4 `$K` #137 未被本波改动（构建前后一致）

| 对象 | 构建前 | 构建后 |
|---|---|---|
| `arch/arm64/boot/Image.gz` | `2c019555…`（16,773,564） | 同左 |
| `arch/arm64/boot/Image` | `ac829327…`（40,611,848） | 同左 |
| `vmlinux` | `255ee46d…`（110,118,208） | 同左 |
| `.config` | `b6cf0635…`（133,599） | 同左 |
| `Module.symvers` | `2eeaac34…`（543,731） | 同左 |
| `.version` | `137` | 同左 |

---

## 4. Task C：initrd-fp-p0-wp12e.cpio（newc 逐字节重打包）

### 4.1 工具与不变式

- 工具：`$S/evidence/wp12e_patch_initrd.py`（`3c540956…`），沿用 wp12c/wp12d 的 newc parse→emit 模式，保留原顺序/mode/uid/gid/nlink/mtime/ino/name，仅替换 payload；check 字段写 0。
- 源：`$B/initrd-fp-p0-wp12d.cpio`（`1f2a9a29…`，109,024,312 B，1,554 条目）。
- **round-trip 证明**：对未修改源执行 parse→emit，输出与源**逐字节相同**（工具内断言）；仅在此之后才替换 payload。
- 替换目标（名称精确匹配）：
  1. `ros/en7581_fp.ko`：`347a615c…` → `c833461f…`（1,208,488 → 1,203,496 B）
  2. `ros/lib/modules/6.18.60/kernel/drivers/net/wireguard/wireguard.ko`：`615bdfe6…`（1,035,880 B）→ `b97e1b90…`（1,040,264 B，#137）
- **不变式**：`ros/lib/modules/5.6.3/kernel/drivers/net/wireguard/wireguard.ko`（官方 5.6.3 厂商模块，90,272 B / `af5c9536…`）零改动；tc 两个条目 `5d74b6f2…`；crypto 两库 `81d1902d…`/`3dcb3525…` 不变。

### 4.2 结果

| 项 | 值 |
|---|---|
| 输出 | `$B/initrd-fp-p0-wp12e.cpio` |
| 大小 | **109,023,704 B**（wp12d −608 B：en7581_fp −4,992 + wireguard +4,384） |
| SHA-256 | **`517ccef8c789c0951d4db14d867c1afce14e93b54614ff159ce4b67f604eb2fb`** |
| 条目数 | **1,554**（含 TRAILER，与 wp12d 相同） |
| payload 变化 | **恰 2 个** |

### 4.3 Member-manifest diff（机器可复算）

- `$B/wp12e/wp12d_members.txt`（185,769 B / `1a12c6ae…`，与 wp12d 签名值一致）与 `$B/wp12e/wp12e_members.txt`（185,769 B / `a36ad4dc…`）逐行比较，`diff` 只有 2 组「旧行→新行」：

```diff
733c733
< 347a615c72944d34ec3172776483795b863996ab0f636a40e1ba13688316ed16  100664 0 0 1 0 1208488  ros/en7581_fp.ko
---
> c833461fe5eff71e1010d201c24e4284c19a2742b133636b698f8f089ad60d75  100664 0 0 1 0 1203496  ros/en7581_fp.ko
1198c1198
< 615bdfe6f35272af8728cf736f36859e3464f0ccc824ca3528d935a3d5c6d25a  100664 0 0 1 0 1035880  ros/lib/modules/6.18.60/kernel/drivers/net/wireguard/wireguard.ko
---
> b97e1b90a9c0ca1a1e83783508910791eb63702fac8ed4b5c38ed9ac279decde  100664 0 0 1 0 1040264  ros/lib/modules/6.18.60/kernel/drivers/net/wireguard/wireguard.ko
```

- 行内字段 `mode/uid/gid/nlink/mtime` 完全相同（100664/0/0/1/0）；只有 sha 与 size 变化。其余 1,552 个条目 payload+元数据全部保持。
- 独立校验器 `$B/wp12e/wp12e_verify_initrd.py`（`ec1ef183…`）输出 `RESULT: PASS`（`$S/evidence/wp12e_verify_initrd.txt`，`1f0132bd…`）：条目顺序/名称一致、公共条目元数据不变、变化集合恰为上述两项、两新 payload 与构建逐字节一致、5.6.3 wireguard/tc/udp_tunnel/crypto 全部保持。
- diff 文件：`$B/wp12e/wp12e_member_diff.txt`（560 B / `b0a01fbac94a900750b1e4db2d40983f228aa098d15db22f8cc3e3c37ac46d44`）。
- 完整成员 manifest：`$B/wp12e/initrd-wp12e-manifest.json`（377,788 B / `60445da2…`）。

### 4.4 “every wireguard.ko member”的口径（重要）

initrd 内共 2 个 `wireguard.ko` 成员：
- `ros/lib/modules/5.6.3/kernel/drivers/net/wireguard/wireguard.ko`：官方 5.6.3 厂商模块（vermagic 不匹配，不可在 6.18.60 加载），属 wp12c/wp12d「295 个 5.6.3 官方模块零改动」不变式；
- `ros/lib/modules/6.18.60/kernel/drivers/net/wireguard/wireguard.ko`：6.18.60 可加载件，本波替换为 #137 构建。

本波按任务「恰 2 个 payload 变化」与既有 5.6.3 不变式，只替换 6.18.60 副本；未触碰官方 5.6.3 副本（`af5c9536…` 保持）。若未来需要替换 5.6.3 副本，必须先由用户授权修订该不变式。

---

## 5. Task D：ITS 与 FIT（wp12e）

### 5.1 ITS

- 文件：`$B/xg-md-fwdfast-p0-wp12e.its`，1,186 B，SHA-256 **`a81860e7c6dec5277978a4300e6aee7ec77421916eff84453ef98ab6d78f2b1f`**。
- 由 wp12d ITS 仅做 **2 处**修改（`diff -u` 实测恰 2 行）：
  1. `description` → `xg-md-fwdfast-p0-wp12e`；
  2. ramdisk `data` → `/home/free/xg-ros/build/initrd-fp-p0-wp12e.cpio`。
- 保持：kernel `data` = `$K/arch/arm64/boot/Image.gz`（现为 #137）；kernel load/entry `0x82000000`；fdt `data` = 同一 DTB；fdt load `0x8FC00000`；ramdisk load `0x90000000`。

### 5.2 ITB

- 构建：`mkimage -f $B/xg-md-fwdfast-p0-wp12e.its /srv/tftp/xg-md/xg-md-fwdfast-p0-wp12e.itb`（mkimage 2025.10），`MKIMAGE_RC=0`。
- 文件：`/srv/tftp/xg-md/xg-md-fwdfast-p0-wp12e.itb`
  - 大小 **125,823,339 B = 0x077FE96B**（wp12d 125,823,951 B，−612 B；与任务书「几乎同尺寸」一致）
  - SHA-256 **`9181f559b408355ec7c63178e4acac1b11cd7ae8d2b7079022ef522a936a24b4`**
- `mkimage -l` 与 `dumpimage -l` 输出逐字节相同（`$S/evidence/wp12e_mkimage_l.txt` / `wp12e_dumpimage_l.txt`，均为 `4d32ac93…`）。

| 成员 | 大小 (B) | SHA-256 | load | entry | 类型/压缩 |
|---|---:|---|---|---|---|
| kernel | 16,773,564 | `2c0195554b3d6a9388b67aeb2b0204db4c38c4dd6d2a3ce566f2ffa017ce5f4b` | 0x82000000 | 0x82000000 | kernel/gzip |
| fdt | 24,281 | `61c47d1d795671114a56c814cfc4c75f46567ffdaf395da9b7b7a4232caa60e2` | 0x8FC00000 | n/a | flat_dt/none |
| ramdisk | 109,023,704 | `517ccef8c789c0951d4db14d867c1afce14e93b54614ff159ce4b67f604eb2fb` | 0x90000000 | n/a | ramdisk/none |

- 成员输入匹配（独立检查）：kernel == `$K/arch/arm64/boot/Image.gz` #137；fdt == DTB；ramdisk == wp12e cpio — **INPUT MATCH RESULT: PASS**。
- 与 wp12d 成员对比（`$S/evidence/wp12e_member_hashes.txt`，`9f51f68d…`）：fdt **MATCH**；kernel **DIFF**（#136→#137，预期）；ramdisk **DIFF**（wp12e，预期）。工具末尾的 `RESULT: MEMBER HASH MISMATCH` 是「wp12e vs wp12d 双 FIT 对比」判据（内核/ramdisk 预期不同），不是输入不匹配。

### 5.3 FIT 地址重叠强制核验（6 组半开区间 + 余量）

半开区间 `[start, end)`，DRAM `[0x80000000, 0xA0000000)` 512 MiB：

| 区域 | start | end(excl) | end-1 | size (B) |
|---|---|---|---|---|
| FIT src（`0x88000000 + itb`） | 0x88000000 | 0x8F7FE96B | 0x8F7FE96A | 125,823,339 |
| kernel dest（`0x82000000 + 未压缩 Image`） | 0x82000000 | 0x846BB008 | 0x846BB007 | 40,611,848 |
| fdt dest | 0x8FC00000 | 0x8FC05ED9 | 0x8FC05ED8 | 24,281 |
| ramdisk dest | 0x90000000 | 0x967F91D8 | 0x967F91D7 | 109,023,704 |

6 对区间**全部严格不相交**（FIT/kernel、FIT/fdt、FIT/ramdisk、kernel/fdt、kernel/ramdisk、fdt/ramdisk 均 OK）。

| 边界 | 余量 |
|---|---|
| **FIT 源末端 → fdt load** | **4,200,085 B = 0x00401695（约 4.006 MiB）** |
| fdt 末端 → ramdisk load | 4,170,023 B = 0x003FA127 |
| ramdisk 末端 → DRAM 顶 | 159,411,752 B = 0x09806E28 |
| kernel 末端 → FIT 源起点 | 60,051,448 B = 0x03944FF8 |
| 补充：gzip 成员末端 `0x82FFF1BC` → FIT 源起点 | 83,889,732 B = 0x05000E44 |

- 结论：**RESULT: PASS**（脚本 `$S/evidence/wp12e_layout_check.py` / 输出 `wp12e_layout_check.txt`，`9e2ac38d…`）。

### 5.4 受保护文件（构建前/后一致）

| 文件 | 大小 (B) | SHA-256 | 状态 |
|---|---:|---|---|
| `/srv/tftp/m22.itb` | 105,609,267 | `a7e1c6172689252bac7a760fca24beda87fb88b495367038d2bb0ad8dceea3aa` | 未变（mtime `2026-11-25 10:47:34`） |
| `/srv/tftp/xg-md/xg-md-fwdfast-p0-wp11d.itb` | 121,060,971 | `0e1cf3a411c3ba14b2249429d77b87c803f63f4e057b64615eca719dce36d428` | 未变 |
| `/srv/tftp/xg-md/xg-md-fwdfast-p0-wp12b.itb` | 123,101,547 | `9aa6a8aada7547a53f39c604d8208c80d0d5f508cefb3d7eccf2ba80dc78a66e` | 未变 |
| `/srv/tftp/xg-md/xg-md-fwdfast-p0-wp12c.itb` | 125,355,859 | `35d00cd3f7f9d49664cb40ceb878d46b333df3fb60c4e4c16c0d9c43192685cb` | 未变 |
| `/srv/tftp/xg-md/xg-md-fwdfast-p0-wp12d.itb` | 125,823,951 | `d7ccdb9fd59b0192d9d954456e8aadf1f027643e3b6dd32ec45065a6205f5fa0` | 未变 |
| `/srv/tftp/xg-md/xg-md-fp-p0-wp9dbg.dtb` | 24,281 | `61c47d1d795671114a56c814cfc4c75f46567ffdaf395da9b7b7a4232caa60e2` | 未变 |

`/tmp/wp12e_tftp_before.txt` vs `after.txt` 的「路径|大小|mtime|sha256」diff 为空；`find /srv/tftp -newer wp12d.itb` 仅命中新 `wp12e.itb`。

---

## 6. wp12e 部署集哈希表（服务器实测）

| 组件 | 路径 | 大小 (B) | SHA-256 |
|---|---|---:|---|
| 内核 Image.gz #137 | `$K/arch/arm64/boot/Image.gz` | 16,773,564 | `2c0195554b3d6a9388b67aeb2b0204db4c38c4dd6d2a3ce566f2ffa017ce5f4b` |
| 内核 Image（未压缩） | `$K/arch/arm64/boot/Image` | 40,611,848 | `ac8293277d34ab39f6c18409579322173273702f52977bd8fed142095e6cae17` |
| vmlinux #137 | `$K/vmlinux` | 110,118,208 | `255ee46d73cd776da722a7ef0c6cbd431ba9760e6a939ee0005f83c0c60ac2ee` |
| kernel `.config` | `$K/.config` | 133,599 | `b6cf0635c2c0633516a702e26b9508041294434a5521ff9c70a0b9291f737c61` |
| `Module.symvers` | `$K/Module.symvers` | 543,731 | `2eeaac34098ca16e587da6a60f9b91784ede6e0b5da58d3e3df740452c515aac` |
| `.version` | `$K/.version` | 4 | 内容 `137` |
| `wireguard.ko` #137 | `$K/drivers/net/wireguard/wireguard.ko` | 1,040,264 | `b97e1b90a9c0ca1a1e83783508910791eb63702fac8ed4b5c38ed9ac279decde` |
| `udp_tunnel.ko` | `$K/net/ipv4/udp_tunnel.ko` | 178,584 | `7c568b8b03e52af6dcdc1d4051786472c84678bb6941febdc6eb1ff22f13fbf7` |
| `ip6_udp_tunnel.ko` | `$K/net/ipv6/ip6_udp_tunnel.ko` | 83,168 | `17e5a96bea5f1d5b1c0ffd803948dacb833f758a67ea8762ebccb06bd6f2f9a6` |
| `libchacha20poly1305.ko` | `$K/lib/crypto/libchacha20poly1305.ko` | 84,112 | `81d1902de502324b8d915658fac4c11d2da10834802711b55668a3795bee01a0` |
| `libcurve25519.ko` | `$K/lib/crypto/libcurve25519.ko` | 274,216 | `3dcb3525819962c8350604deb9341582a13e46375d26be352ab1378f5d6f105e` |
| packet_hook | `$W/packet_hook/packet_hook.ko` | 1,311,000 | `edc61bbab8e466aac326da3ba2e944073bc3d7d3e857b244971ba89d3be09099` |
| mpls_fp | `$W/mpls_fp/mpls_fp.ko` | 78,256 | `6959693919b7dd950b2142c6edee596a5e91ab1aa58f2f831d4dca192755a858` |
| cls_linear | `$W/cls_linear/cls_linear.ko` | 132,080 | `3e9a0b869f4c2cb08dc2bb604d442a5808360a0cbdf894dc9be938a87517c68b` |
| cls_fw | `$W/cls_fw/cls_fw.ko` | 117,088 | `c6b9e53bd97fdc38f0b1d34b8135472bcc4f372eedb84b2e9a974a2ea2fa9cb9` |
| pppoefp | `$W/pppoefp/pppoefp.ko` | 71,776 | `b1b99cc736133707340937413c69e54d0729bdd3f779788804f255dd45e9f1b0` |
| xt_misc | `$W/xt_misc/xt_misc.ko` | 146,552 | `52775a186031ac6ae126c4d0d9fe302b45b8d8418af9dda29d3348b91cc61d13` |
| l2tp | `$W/l2tp/l2tp.ko` | 377,008 | `7df17ea3753c1a9e781f67ec9a793fcf61a4aa056ed40289b3e8222392d47ccf` |
| vxlan2 | `$W/vxlan2/vxlan2.ko` | 626,136 | `d2ff893fbd36e954702ac29fab28935519057c3c67003d46d446c4f106a77d93` |
| unicl | `$W/unicl/unicl.ko` | 553,088 | `62aa35de218cc08a9b34577bd0326fcf759b9efc790b97ee2a1ccc24ca4ce47c` |
| phy_helper | `$W/phy_helper/phy_helper.ko` | 743,824 | `c4aa9dd7c9151ac6b05e94cdb2c48a968163c1a35e808d9d6c8ffa229ba50115` |
| switch | `$W/switch/switch.ko` | 557,792 | `92681cf805fd20a0f7e494df6da6941b7a138dbd3c3e6fb728680cb48109bd9d` |
| traffic_gen | `$W/traffic_gen/traffic_gen.ko` | 225,232 | `275df9a20d894360daae0739d898c10968e9551e75e0c9a5db16cfd118a5c6e5` |
| dot1x | `$W/dot1x/dot1x.ko` | 94,840 | `64b8627c9742bf942091c289f454bfcc390e6a737bfc4cfa193dfd7bb400fd3a` |
| romon | `$W/romon/romon.ko` | 73,344 | `5944e4b8d343c0feb4c213da76231fa20819d729c068afaa6ccfb98603adba54` |
| alder_eth（构建不部署） | `$W/alder_eth/alder_eth.ko` | 1,388,848 | `eb368e09a2957a4a1c3212044b68420fc5ba4bfa982689b3d6136a36c88ef76d` |
| **en7581_fp（F5）** | `$W/en7581_fp/en7581_fp.ko` | **1,203,496** | **`c833461fe5eff71e1010d201c24e4284c19a2742b133636b698f8f089ad60d75`** |
| imq | `$W/imq/imq.ko` | 103,696 | `3022f0320856f2798937d21d7c9d48f4660f6fb94899c00f76b9111158732d87` |
| initrd WP12e | `$B/initrd-fp-p0-wp12e.cpio` | 109,023,704 | `517ccef8c789c0951d4db14d867c1afce14e93b54614ff159ce4b67f604eb2fb` |
| ITS WP12e | `$B/xg-md-fwdfast-p0-wp12e.its` | 1,186 | `a81860e7c6dec5277978a4300e6aee7ec77421916eff84453ef98ab6d78f2b1f` |
| **FIT WP12e（部署）** | `/srv/tftp/xg-md/xg-md-fwdfast-p0-wp12e.itb` | **125,823,339** | **`9181f559b408355ec7c63178e4acac1b11cd7ae8d2b7079022ef522a936a24b4`** |
| DTB（不变） | `/srv/tftp/xg-md/xg-md-fp-p0-wp9dbg.dtb` | 24,281 | `61c47d1d795671114a56c814cfc4c75f46567ffdaf395da9b7b7a4232caa60e2` |
| bootargs（不变） | `/home/free/real/wp11/wp12a_bootargs_dbg.txt` | 845 | `3844e316d668ecfc529deea49ec03c57fac96dee17c34415e7a4ba5e85045f8d` |
| F5 patch | `$S/en7581_fp/wp12e_f5_vtu_align.patch` | 4,410 | `87597ff32736904f3a97109204cade52a8989abb404240532de32ac185ed4a0a` |

---

## 7. R-08：Windows 全树镜像同步与校验

### 7.1 配方

```sh
# 服务器 -> Windows（tar 管道；排除 realdevice_merge 与构建产物）
ssh -F C:/Users/hwb/.ssh/config ax3lab \
  'cd /home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod && tar czf - \
   --exclude="realdevice_merge" --exclude="*.o" --exclude="*.ko" \
   --exclude="*.cmd" --exclude="*.d" --exclude="*.mod" --exclude="*.mod.c" \
   --exclude="Module.symvers" --exclude="modules.order" --exclude="*.pyc" \
   --exclude="*.tar.gz" --exclude=".tmp_versions" .' \
  | tar xzf - -C "E:/project/ipq_router/XG-040G-MD/fwdfast/fwdfast_kmod"
```

规范化 manifest（两端同配方；Windows `sha256sum` 的 `*` 二进制标记归一为两个空格）：

```sh
find . -type f -not -path './realdevice_merge/*' \
  ! -name '*.ko' ! -name '*.o' ! -name '*.cmd' ! -name '*.d' \
  ! -name '*.mod' ! -name '*.mod.c' ! -name 'Module.symvers' \
  ! -name 'modules.order' ! -name '*.pyc' \
  | LC_ALL=C sort | xargs sha256sum | LC_ALL=C sort
```

### 7.2 结果

- 服务器 `$W` **197** 文件；Windows 镜像 **197** 文件。
- 两端规范化 manifest **完全相同**（`diff` 为空），sha256 均为
  **`09b86a3f80d9c59ce8d25b8d0b0267f9a70128dff218a43af87e39e6ae9770f6`**。
- 服务器 manifest 存档：`$S/evidence/wp12e_source_manifest.txt`（同哈希）；
  Windows manifest 存档：`$S/evidence/wp12e_windows_source_manifest.txt`（同哈希）。
- Windows 树（排除 `realdevice_merge/`）构建产物扫描：`.ko/.o/.cmd/.d/.mod/.mod.c/Module.symvers/modules.order/.pyc/.orig/.rej` **0 个**。

### 7.3 与上一波（wp12d 签名 manifest `1f6560bc…`）的差异解释

- 文件名集合不变（197/197），差异**恰为 2 个源文件**：
  1. `./en7581_fp/en7581_gsw.c`：`da783b9e…` → `f0bef7b1…`
     （F1 自身 bit 排除 + F2 TX 队列启动 + F4 debugfs iso/queue + **本波 F5 VTU 对齐**）
  2. `./en7581_fp/en7581_main.c`：`624fb201…` → `3a2c9d66…`
     （F3 主设备 `ndo_tx_timeout` 假阳性恢复）
- 即上一波 197 文件集 + F1-F4 的两处 en7581_fp 变更 + 本波 F5 对 `en7581_gsw.c` 的再次变更。
- 本波同步前的 Windows 镜像已处于 F1-F4 状态（`en7581_gsw.c=7236686c…`、`en7581_main.c=3a2c9d66…`，manifest `6111496e…`）；本波同步仅再改变 `en7581_gsw.c`（`7236686c…` → `f0bef7b1…`）。最终 manifest `09b86a3f…` 与服务器一致。

### 7.4 遗留 `.orig` 隔离（清理偏差，R-10）

- F1-F4 波在 `$W/en7581_fp/` 遗留 `en7581_gsw.c.orig`（57,963 B / `4908d0a2…`，12:56）；
  经 diff 确认它是 **F1-F3 已应用、F4 未应用** 的中间态备份（与 F1-F4 最终态仅差 F4 debugfs hunk），
  未被 kbuild 引用、未被任何 staging 文档引用。
- 为保持 R-08「197 文件集」与 wp12d 签名 manifest 的名称集合完全一致，本波将其
  **移动**（非删除）到 `/tmp/wp12e_f5_quarantine/en7581_gsw.c.orig`，原哈希保留可查。
  服务器 `$W` 名称集合因此与 wp12d 签名 manifest 完全相同（197/197）。

---

## 8. 回滚

- **VTU 修复回滚**：
  ```bash
  cd $W
  patch -p1 -R < $S/en7581_fp/wp12e_f5_vtu_align.patch
  sha256sum en7581_fp/en7581_gsw.c     # 期望 7236686c…（F1-F4 状态）
  KDIR=$K WORK=$W TOOLCHAIN=$T $W/build_all.sh   # 重建
  ```
  预期 `en7581_fp.ko` 回到 `21912ef2…`（1,216,664 B，F1-F4 记录值；本波未重跑该回退构建）。
- **initrd 回滚**：`$B/initrd-fp-p0-wp12d.cpio`（`1f2a9a29…`）与 wp12d ITS（`b030f5cf…`）均未被修改，可直接重出 wp12d FIT。
- **FIT 回滚**：直接启动未改动的 `/srv/tftp/xg-md/xg-md-fwdfast-p0-wp12d.itb`（`d7ccdb9f…`），仍用同一 DTB 与 bootargs。
- **内核回滚**：不适用（本波未重建内核，`$K` 保持 #137）。
- `/srv/tftp` 中 m22/wp11d/wp12b/wp12c/wp12d/DTB 均原样保留；`wp12e.itb` 为新增文件，可按需删除。

---

## 9. Boot #6 上板预检（供有板权限的下一波执行）

> 纪律：R-06 单飞、行为级身份验证、串口持续落盘；RAM-only、`write-sect=0`；不在管理口 `lan4` 做破坏性测试；
> 短接的 lan2/lan3 永不同时入桥；每步间隔 ≥2 s；逐次台账。**本波未上板**，以下均为预期判据。

### 9.1 启动

```bash
# ax3lab 的 xgser 容器内（具体包装以 HANDOFF 为准）
WP10_ITB=xg-md/xg-md-fwdfast-p0-wp12e.itb \
WP10_BOOTARGS=/home/free/real/wp11/wp12a_bootargs_dbg.txt \
WP10_LOG=/home/free/real/wp11/wp12e-boot.log \
perl /home/free/real/wp11/wp11_boot.pl
```

- bootargs 文件不变（`3844e316…`，845 B）。
- **不得只看脚本 rc**：必须看到 `Starting kernel` + 内核 banner + 管理面可达。

### 9.2 串口预期标记（逐项勾选）

1. `Starting kernel ...`；
2. 内核 banner（#137 精确串）：
   `Linux version 6.18.60 (free@ubuntu) (aarch64-openwrt-linux-musl-gcc (OpenWrt GCC 14.4.0 toolchain-0336f60730) 14.4.0, GNU ld (GNU Binutils) 2.46.1) #137 SMP Tue Dec  1 10:39:17 CST 2026`；
3. `uname -a` 显示 `6.18.60 #137 SMP ...`；
4. **18/18 目标模块 Live**（`/proc/modules`，与 wp12d 同一清单）：
   packet_hook、phy_helper、switch、air_en8811h、en7581_fp、xt_misc、cls_linear、cls_fw、
   ebtables、ebtable_filter、ebtable_nat、`portinfo_eth5`、ipip、sit、ip6_tunnel、ip6_gre、sch_htb、imq；
5. `imq: 24 devices imq0..imq23, hooks=on, self-retained`；
6. compat shell：`/sbin/tc -V` → `tc utility, iproute2-7.3.0, libbpf 1.8.0`
   （可能伴随 `Couldn't find runtime libbpf version` 既有告警，功能正常）；
7. **WireGuard 1.0.0 loaded + 5 模块 auto-Live**：
   `wireguard: WireGuard 1.0.0 loaded. See www.wireguard.com for information.`；
   `wireguard`、`ip6_udp_tunnel`、`udp_tunnel`、`libcurve25519`、`libchacha20poly1305`；
8. xt_misc/xtables 门（官方 CLI 或 net 日志）：
   - `MARK rev=3 size=48` 仍注册（Queue Tree 依赖）；
   - `SET_REPLACE` 对 `ROUTE`/`PASSTHR`/`SETPRIO`/`CLEARDF`/`IPV4OPTSSTRIP` 不再返回 `-ENOENT`；
   - `CONNMARK rev1/rev2 target_size=0x30`、`TCPMSS target_size=0x28`、`DSCP`/`TTL`/`HL` 兼容尺寸（E3 内建）；
9. en7581_fp debugfs（只读）：`/sys/kernel/debug/en7581_gsw/{matrix,vtu,atu}` 可读；
10. 功能回归：`IT-QOS-01`（simple/tree 双向、reset-counters）+ `IT-FW-01` + `IT-BR-01/02`；
    `write-sect` 0/0；`/export terse` 对基线 0/0；0 新 Oops/BUG/panic/Call trace。

### 9.3 安全验证序列与验收判据（指针）

- **S0-S8 安全验证序列**：`$S/gsw/wp12e_wedge_rea.md` §4.1（S0 基线、S1 单口桥静置 ≥8 s、
  S2 paced 入向广播、S3 paced 出向、S4 单次 admin flap + 15 s 窗口、S5 flap ×3、S6 成员循环 ×2、
  S7 单口桥 RSTP 切换、S8 清理）；中止/救援条件见 §4.3。
- **修订版验收判据**：`$S/en7581_fp/wp12e_f123_notes.md` §5：
  - §5.1 down：MFC=0x40、PCR=0x40、PMCR link 清、PSC SA_DIS=1（**事件后 ≥2 s 采样**）；
  - §5.2 up：MFC=0x44；F1 后单口桥成员 PCR=0x40（CPU-only）、双成员 PCR2=0x48/PCR3=0x44/PCR4=0x40、MFC=0x4c；
    成员关系用 **MFC + iso group** 判定；
  - §5.3 反射：paced 入向后 `eth2 tx broadcast ≈0`、`eth3 rx broadcast ≈0`、drop=0；
  - §5.4 队列/watchdog：S1 全队列 `stopped:0`；S4 15 s 内 0 条 `NETDEV WATCHDOG`/0 条 `switch0: restart_task`；
  - §5.5 S0-S8 与中止条件。

### 9.4 H1 触发者判定：kprobe/tracefs 可用性（先验证）与回退

**可用性验证（板上只读，先做）**：

```sh
ls -ld /sys/kernel/tracing /sys/kernel/debug/tracing 2>&1
mount | grep -E 'tracefs|debugfs'
grep -E ' (register_kprobe|kprobe_event)' /proc/kallsyms | head
zcat /proc/config.gz 2>/dev/null | grep -E 'CONFIG_(KPROBES|KPROBE_EVENTS|FTRACE|TRACEFS)=' || true
```

**#137 配置级结论（本波已核对 `$K/.config`）**：

- `# CONFIG_KPROBES is not set`；`# CONFIG_FTRACE is not set`；`# CONFIG_PERF_EVENTS is not set`；
  `CONFIG_TRACING_SUPPORT=y` 仅表示编译支持，不提供 tracefs/kprobe_events。
- **预期板上不存在 `/sys/kernel/tracing` 的 kprobe_events，也无 ftrace/perf**。
  硬约束禁止本波重建内核；因此 H1 的 kprobe 实验在 #137 上**不可执行**。

**若未来内核启用 kprobes/tracefs，按以下序列挂接（本波不执行）**：

```sh
mount -t tracefs tracefs /sys/kernel/tracing 2>/dev/null || true
cd /sys/kernel/tracing
grep -E ' en7581_gsw_port_(add_vlan|del_vlan|set_vlan_opts)$' /proc/kallsyms   # 期望 T/t
# 事件名 vtu_h1；模块已加载后符号在 kallsyms 中，可直接用裸符号；
# 若需模块限定式，使用 en7581_fp:en7581_gsw_port_add_vlan 并先验证解析成功。
echo 'p:vtu_h1 en7581_gsw_port_add_vlan vid=%x2 flags=%x3' >> kprobe_events
echo 'p:vtu_h1d en7581_gsw_port_del_vlan vid=%x2' >> kprobe_events
echo 'p:vtu_h1o en7581_gsw_port_set_vlan_opts flags=%x1' >> kprobe_events
echo 1 > events/kprobes/enable
echo 1 > options/stacktrace        # 或 echo stacktrace > events/kprobes/vtu_h1/trigger
# 在挂接就绪后，重跑 p21 同一 CLI 序列：
#   bridge add / port add / set vlan-filtering / bridge vlan add / port remove
cat trace | tail -200              # 关注 common_comm/common_pid/栈
```
- 判读：`common_comm/common_pid` 直接给出触发进程（若来自用户态，栈应含
  `do_vfs_ioctl → switch_port_ioctl_private`）；若来自 net/bridge2 的 tid 且静态语料无调用点，则支持 H2（函数发现盲区）。

**#137 回退证据方案（本波板上使用）**：

1. **内置打印**（F5 代码，官方语义对齐的一部分）：
   - `TODO: implement en7581_gsw_port_set_vlan_opts` —— 任何 sub-6 opts 调用都会打印；
     若 `vlan-filtering=yes/no` 时出现，即证明官方控制链（或旁路）确实到达后端 opts；
   - `SW_VLAN_PVID, WHAT TO DO?` / `SW_VLAN_UNTAGGED, WHAT TO DO?` / `SW_VLAN_FORCE, WHAT TO DO?` ——
     仅在 vid∉{0,1} 且带 PVID/UNTAGGED/FORCE 的 add 时打印；
   - vid==1 add 与非 PVID tagged add 按官方语义**静默返回**（无打印）。
2. **debugfs VTU 快照**：每一步后 `cat /sys/kernel/debug/en7581_gsw/vtu`（只读），
   记录 VID 0/1/100 条目与 VAWD1/VAWD2；与 §9.5 预期对照。
3. **归因边界**：若整套 CLI 序列既无打印、也无 VTU 变化，则 H1/H2 仍未判定；
   **不得**把 Boot #5 现象解释为官方 vlan offload；按 PON R6 记录为「触发者未判定」。

### 9.5 VTU 后修预期（对齐官方 alder 语义）

| 步骤 | 事件（0x89FE） | 期望 VTU（sub 4/5/6 若被触发） | 期望 dmesg | 期望 PCR/MFC/PPBV1 |
|---|---|---|---|---|
| baseline | boot（仅 `gsw_setup_vlan0`） | 仅 VID 0，`VAWD1≈0x60FF0003`（ALL_MEMBERS） | — | PCR2=0x40、MFC=0x40、PPBV1=0x00010000 |
| lan2 入桥（PVID=1） | add vid=1 flags=PVID\|UNTAGGED | **无 VID 1 条目**（vid==1 早退，不编程） | 无（vid==1 在打印前返回） | F1：PCR2=0x40（CPU-only）、MFC=0x44；PPBV1 不变 |
| `vlan-filtering=yes` | sub 6 opts | **无 VTU 变化** | `TODO: implement en7581_gsw_port_set_vlan_opts` | PCR security mode 不变；PPBV1 不变；PVC 不变 |
| `bridge vlan add vlan-ids=100 tagged=lan2` | add vid=100 flags 无 PVID | **无 VID 100 条目**（非 PVID 直接返回） | 无 | 不变 |
| port remove | del vid=100 / vid=1 | 条目不存在 → 写 `VAWD1=VAWD2=0`（保持无效）；**无 0x40 CPU-only 残留** | 无 | isolation-0：PCR=0x40、MFC=0x40 |
| 再读 vtu | debugfs | **仅 VID 0** | — | — |

> 关键负向判据（PON R6）：若仍观测到 VID 1 / VID 100 有效条目、或离桥后 CPU-only 0x40 成员残留，
> 即 F5 未生效或触发路径与预期不同；立即停板取证，不要继续 flap。
> 本波**不声称**官方 `vlan-filtering` 控制链已接通硬件 offload；bridge2 软件过滤仍是主路径。

### 9.6 `wg_ros:` 诊断捕获（回答 REA Q1）

- #137 `wireguard.ko` 保留临时诊断（`$K/drivers/net/wireguard/netlink.c:540-604`，`WGDEVICE_A_VRF = 9`）。
- 每次 RouterOS WireGuard `set`/peer 操作后，在 compat shell 只读执行：
  ```sh
  dmesg | grep 'wg_ros:' | tail -n 50 | tee -a /tmp/wg_ros_capture.txt
  ```
- 行格式（`pr_info`/`pr_cont` 拼成一行）：
  `wg_ros: SET ifname=<if> listen_port=<port|absent> vrf=<vrf|absent> peer0.flags=<hex|absent> peer1.flags=...`
- 判读：
  - **Q1 peer flags**：`peerN.flags` 为 `0x2` 还是 `0xa`（REA `$S/wg/wp12d_wg_genl_rea.md` §8 Q1）；
  - **attr9 到达**：`vrf=<名称>` 表示 attr9（WGDEVICE_A_VRF=9）到达；`vrf=<absent>` 表示未到达。
- 该诊断为临时件，**不参与** vendor 对齐；上板取证完成后由下一波决定移除（本波保留）。

---

## 10. 自校验（本波实际执行）

1. 本文件所有 SHA-256 均在服务器以 `sha256sum` 实测（2026-12-01 13:0x–13:2x CST）。
2. `$S/kernel/SHA256SUMS.wp12e_build` 覆盖本波部署集/补丁/证据/本文件；生成后
   `sha256sum -c SHA256SUMS.wp12e_build` 全部 OK（见生成输出）。
3. 构建前后 `$K` 六个关键对象哈希逐字节未变（§3.4）→ 本波未写 `$K`。
4. `/srv/tftp` 受保护文件快照 diff 为空；仅新增 `wp12e.itb`。
5. initrd：round-trip 逐字节证明 + 独立校验器 `RESULT: PASS`；member diff 恰 2 组。
6. FIT：6 组半开区间两两不相交；成员 payload 与输入逐一匹配。
7. Windows 镜像：197/197；服务器与 Windows manifest 均 `09b86a3f…`，diff 为空；0 构建产物。
8. 既有 `SHA256SUMS.wp12`、`SHA256SUMS.wp12d_k136`、`SHA256SUMS.wp12d`、`SHA256SUMS.wp12d_gsw`、
   `SHA256SUMS.wp12e_f123`、`SHA256SUMS.wp12e_vtu`、`SHA256SUMS.wp12e_wedge` 均未修改。

---

## 11. 开放问题 / 偏差

| # | 项 | 说明 | 处理 |
|---|---|---|---|
| 1 | kprobe H1 不可执行 | #137 配置 `# CONFIG_KPROBES is not set`、`# CONFIG_FTRACE is not set`、`# CONFIG_PERF_EVENTS is not set`；硬约束禁止重建内核 | §9.4 给出可用性验证命令、预期结论与内置打印+debugfs 回退；H1/H2 在 Boot #6 可能仍无法归因，需如实记录 |
| 2 | “every wireguard.ko member”口径 | initrd 有 5.6.3 官方副本与 6.18.60 可加载副本两个 `wireguard.ko`；替换 5.6.3 会违反 295 官方模块零改动不变式与「恰 2 个变化」验收 | 只替换 6.18.60 副本；5.6.3 `af5c9536…` 保持；见 §4.4 |
| 3 | F5-2 无效化依赖既有 helper | 按“三函数之外不改”的约束，未改 `gsw_vlan_update()`；其 del-else 已实现 `VAWD1=VAWD2=0`，去掉 CPU 自动成员后生效 | 已由源码行号与 Boot #5 残留机理证明；§2.1 说明 |
| 4 | 遗留 `.orig` | F1-F4 波遗留中间态备份 `en7581_gsw.c.orig`（`4908d0a2…`） | 隔离到 `/tmp/wp12e_f5_quarantine/`，保持 197 名称集合；§7.4 |
| 5 | F5 后 `st->vlan_filtering` 恒 false | opts 桩不再置位该状态；add/del 中受该状态保护的 PPBV1 写入成为死分支（保留结构） | 与官方“opts 不动 PCR/PVID”一致；学习状态仍由 `en7581_gsw_port_set_opts()`（sub 8）维护 |
| 6 | `pr_info` 打印无模块前缀 | `en7581_gsw.c` 未定义 `pr_fmt`，打印为原始字符串；官方 alder 用 `alder_pr_info` | 语义一致；如需前缀属装饰性改动，不在本波范围 |
| 7 | 回退重建 21912ef2 未实测 | 回退构建需临时恢复 F1-F4 源码并重建；本波只证明 patch reverse 回到 `7236686c…` | 如需实测，按 §8 流程执行；预期值来自 F1-F4 记录 |
| 8 | PON R6 表述 | 本波只证明后端 VLAN ops 已按官方语义对齐；官方 net/bridge2 控制链未接通硬件 offload（REA §6.3） | 对外状态见 §9.5 注 |

---

## 12. 本波新增文件清单

| 文件 | 说明 |
|---|---|
| `$S/kernel/wp12e_build_notes.md` | 本文件 |
| `$S/kernel/SHA256SUMS.wp12e_build` | 本波全部产物/证据校验和（绝对路径，自校验） |
| `$S/en7581_fp/wp12e_f5_vtu_align.patch` | F5 VTU 对齐独立补丁（4,410 B） |
| `$S/evidence/wp12e_*`（见 §10/§7） | verify/build log/patch 工具/initrd manifest/member diff/layout/mkimage/member hashes/manifest/Windows manifest 等 |
| `$B/initrd-fp-p0-wp12e.cpio` / `$B/xg-md-fwdfast-p0-wp12e.its` | 新 initrd / ITS |
| `$B/wp12e/`（8 个成员/校验/清单文件） | initrd 证据 |
| `/srv/tftp/xg-md/xg-md-fwdfast-p0-wp12e.itb` | 部署镜像（唯一新增 TFTP 文件） |

（记录结束）
