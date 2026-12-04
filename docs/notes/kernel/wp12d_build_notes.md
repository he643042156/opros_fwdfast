# WP12D：17 模块 #136 重建 + initrd wp12d + FIT wp12d 集成笔记（Wave 13b）

- 角色：Wave 13b 集成子代理（只做服务器端集成与打包，不访问板卡、不 git）
- 日期：2026-12-01（服务器本地 CST = UTC+8）
- 构建机：ax3lab（ubuntu）
- 基线：统一内核树 `Linux 6.18.60 #136`（`Image.gz` `ecd69dbd…`）；wp12c 部署集
  （initrd `f7987f16…` / ITS `c859616b…` / FIT `35d00cd3…`）
- 上游输入：`$S/kernel/wp12d_k136_build_notes.md`（#136 构建记录）、
  `$S/xt_misc/wp12d_xtmisc_notes.md`（23/23 ABI 与 S-1 豁免）、
  `$S/en7581_fp/wp12d_gsw_matrix_notes.md`（GSW 矩阵修正）
- 路径缩写：
  - `$R=/home/free/xg-040g-md/fwdfast_rea`
  - `$K=$R/ros-kernel/linux-6.18.60-realdev`（#136）
  - `$W=$R/work/fwdfast_kmod`
  - `$S=$W/realdevice_merge/staging/wp12`
  - `$T=/home/free/xg-040g-md/src/ponwrt/staging_dir/toolchain-aarch64_cortex-a53_gcc-14.4.0_musl`
  - `$B=/home/free/xg-ros/build`

**纪律声明（本波实际执行）**：未访问板卡（未 ping/登录 CLI/compat shell/串口/继电器，未上电或重启）；
未做任何 git 操作（R-09）；未写入 `$K`（构建前后 `Image.gz`/`vmlinux`/`.config`/
`Module.symvers`/`.version` 哈希逐字节一致）；`/srv/tftp` 仅新增
`xg-md-fwdfast-p0-wp12d.itb`，未覆盖/删除任何既有镜像（m22/wp11d/wp12b/wp12c
同步前后哈希与 mtime 完全一致）；未修改任何既有 `SHA256SUMS` 文件。

---

## 0. 结论速览

| 项 | 状态 | 关键结果 |
|---|---|---|
| Task A：17 模块 #136 重建 | **PASS** | `build_all.sh` 17/17 `rc=0`；`verify.sh` `overall: PASS`；15 个未变模块与 #135 部署集逐字节一致 |
| Task B：xt_misc 23/23 ABI | **PASS** | 23 项（11 target + 12 match）`(name, revision, family, size)` 与 7.26 官方 100% 一致，`RESULT: PASS` |
| Task C：initrd 重打包 | **PASS** | 1,550 → **1,554** 条目（+2 crypto `.ko` +2 新目录）；仅 3 个模块 payload 变化；其余逐字节保留 |
| Task D：ITS/FIT | **PASS** | ITS 仅 3 行变化；ITB 125,823,951 B / `d7ccdb9f…`；6 组半开区间两两不相交；FIT 源末端→fdt 余量 **4,199,473 B** |
| Task E：staging/镜像 | **PASS** | 本笔记 + `SHA256SUMS.wp12d_build`；Windows 镜像 **197/197** 零漂移，规范化 manifest `1f6560bc…` |
| en7581_fp 编译 | **PASS** | 首编 `rc=0`，**无需任何 trivial 修复**；仅本树全局 `missing MODULE_DESCRIPTION()` 告警 |

---

## 1. 预状态核对（构建前实测）

| 对象 | 大小 (B) | SHA-256 | 与任务书/上游笔记 |
|---|---:|---|---|
| `$K/arch/arm64/boot/Image.gz` (#136) | 16,773,566 | `ecd69dbd53c4f29d09bd72e6f8beca8aa434bd5213635174b62b8588225a8c0f` | 一致 |
| `$K/vmlinux` (#136) | 110,118,208 | `3100f541e9a12821b09f438b46b5ad3f2b267b2d0b2b5d79b73ba6bbeb0d5508` | 一致 |
| `$K/.config` | 133,599 | `b6cf0635c2c0633516a702e26b9508041294434a5521ff9c70a0b9291f737c61` | 一致 |
| `$K/Module.symvers` | 543,731 | `2eeaac34098ca16e587da6a60f9b91784ede6e0b5da58d3e3df740452c515aac` | 与 #135 逐字节相同 |
| `$K/.version` | 4 | — | `136` |
| `$W/xt_misc/xt_misc.c` | 40,475 | `246340c3e47a7215b75e2f5ac77bccaeab5fd514f7de2c01492d47ce20b7dfa0` | 7.26 对齐源，一致 |
| `$W/en7581_fp/en7581_gsw.c` | 57,003 | `da783b9ec68ce1cec557917b78a32d2f7ced8d6ad6b08d5a1897ae52169c7b1d` | GSW 修正后，一致 |
| `$W/en7581_fp/en7581_fp.h` | 15,518 | `2ab8905b489a424749e8a3d6df01f16f7de51875442f192a8e8e5bf4eb95f4f4` | 一致 |
| `$W/en7581_fp/en7581_main.c` | 22,586 | `624fb2014c76e2edcd76204dfbbf735bfcc4fbb00b804f2303ca131914d10f2d` | 一致 |
| `$W/en7581_fp/en7581_gsw.h` | 10,821 | `887202b91427801f36c0b6dd3587be78cce6bae37598eb586612fc6c7b857f96` | 未改动 |
| `$B/initrd-fp-p0-wp12c.cpio` | 108,553,248 | `f7987f160d87862ce5e3079c4cbc103f591924f530b20df6ddc525b6d941436d` | 一致 |
| `$B/xg-md-fwdfast-p0-wp12c.its` | 1,186 | `c859616b48e04c114d44a6d9fe4808cd3d711e381a0f42a4b9c028670b85d10c` | 一致 |
| `/srv/tftp/xg-md/xg-md-fp-p0-wp9dbg.dtb` | 24,281 | `61c47d1d795671114a56c814cfc4c75f46567ffdaf395da9b7b7a4232caa60e2` | 一致 |

---

## 2. Task A：17 个 out-of-tree 模块对 #136 全量重建

### 2.1 命令与结果

```bash
export PATH=$T/bin:$PATH STAGING_DIR=$T
KDIR=$K WORK=$W TOOLCHAIN=$T $W/build_all.sh
KDIR=$K WORK=$W TOOLCHAIN=$T $W/verify.sh /home/free/xg-ros/build/w11_verify_wp12d.txt
```

- `build_all.sh`：**17/17 `rc=0`**；日志 `$S/evidence/wp12d_build_all.log`
  （492 B，`1be22d79613a04153068be9eb7584d3b2d48ad603f83ea55ca4d8f648fbfd109`）。
- `verify.sh`：**`overall: PASS`**，rc=0；完整输出
  `$S/evidence/wp12d_verify.txt`（9,926 B，
  `713f2d653525e8e83cae1c4b8c567d40d2052793d3f7d6b6cfd77bc562c3729d`）。
- 本波未对任何源码做修改；`en7581_fp` 无 `.rej`/`.orig`。

### 2.2 15 个未变模块：与 #135 部署集逐字节一致

`Module.symvers` 与 #135 逐字节相同，15 个未改源码模块全部复现 #135 哈希（预期即验证通过）：

| 模块 | 大小 (B) | SHA-256 | 与 #135 部署集 |
|---|---:|---|---|
| packet_hook | 1,311,000 | `edc61bbab8e466aac326da3ba2e944073bc3d7d3e857b244971ba89d3be09099` | **一致** |
| mpls_fp | 78,256 | `6959693919b7dd950b2142c6edee596a5e91ab1aa58f2f831d4dca192755a858` | **一致** |
| cls_linear | 132,080 | `3e9a0b869f4c2cb08dc2bb604d442a5808360a0cbdf894dc9be938a87517c68b` | **一致** |
| cls_fw | 117,088 | `c6b9e53bd97fdc38f0b1d34b8135472bcc4f372eedb84b2e9a974a2ea2fa9cb9` | **一致** |
| pppoefp | 71,776 | `b1b99cc736133707340937413c69e54d0729bdd3f779788804f255dd45e9f1b0` | **一致** |
| l2tp | 377,008 | `7df17ea3753c1a9e781f67ec9a793fcf61a4aa056ed40289b3e8222392d47ccf` | **一致** |
| vxlan2 | 626,136 | `d2ff893fbd36e954702ac29fab28935519057c3c67003d46d446c4f106a77d93` | **一致** |
| unicl | 553,088 | `62aa35de218cc08a9b34577bd0326fcf755b9efc790b97ee2a1ccc24ca4ce47c` | **一致** |
| phy_helper | 743,824 | `c4aa9dd7c9151ac6b05e94cdb2c48a968163c1a35e808d9d6c8ffa229ba50115` | **一致** |
| switch | 557,792 | `92681cf805fd20a0f7e494df6da6941b7a138dbd3c3e6fb728680cb48109bd9d` | **一致** |
| traffic_gen | 225,232 | `275df9a20d894360daae0739d898c10968e9551e75e0c9a5db16cfd118a5c6e5` | **一致** |
| dot1x | 94,840 | `64b8627c9742bf942091c289f454bfcc390e6a737bfc4cfa193dfd7bb400fd3a` | **一致** |
| romon | 73,344 | `5944e4b8d343c0feb4c213da76231fa20819d729c068afaa6ccfb98603adba54` | **一致** |
| alder_eth（构建不部署） | 1,388,848 | `eb368e09a2957a4a1c3212044b68420fc5ba4bfa982689b3d6136a36c88ef76d` | **一致** |
| imq | 103,696 | `3022f0320856f2798937d21d7c9d48f4660f6fb94899c00f76b9111158732d87` | **一致** |

结论：15/15 逐字节一致，无构建环境漂移。

### 2.3 2 个预期变化模块

| 模块 | 大小 (B) | SHA-256 | 说明 |
|---|---:|---|---|
| xt_misc | **146,552** | **`52775a186031ac6ae126c4d0d9fe302b45b8d8418af9dda29d3348b91cc61d13`** | 7.26 对齐源码；`vermagic 6.18.60 SMP mod_unload aarch64`；`depends: packet_hook`；`license GPL` |
| en7581_fp | **1,208,488** | **`347a615c72944d34ec3172776483795b863996ab0f636a40e1ba13688316ed16`** | GSW 矩阵修正 + debugfs；`vermagic` 同上；`depends: switch,packet_hook,phy_helper`；`license GPL` |

### 2.4 en7581_fp 编译状态与 trivial 修复

- **首编 `rc=0`，未做任何修改**（无 typo/缺分号/缺声明类修复）。
- 日志 `$S/evidence/wp12d_build_en7581_fp.log`（由 `/tmp/build_en7581_fp.log` 存档）：只有本树全局的
  `WARNING: modpost: missing MODULE_DESCRIPTION() in en7581_fp.o`
  （`CONFIG_MODULE_STRIPPED=y` 下的既有现象，17 个模块同样出现），
  无 `error:`、无新告警。
- 因此 GSW 补丁（12 hunks，3 文件）在 #136 树上可直接编译；其开放问题仍按
  `wp12d_gsw_matrix_notes.md` §5 保留（MFC 选项位合成、仅重放 group 1、
  `iso_bitmap` 无锁读取、VTU 全量扫描锁占用、端口越界钳制等）。

### 2.5 xt_misc 尺寸说明

- 本波 canonical 构建（`build_all.sh`，`M=$W/xt_misc`）为 **146,552 B**。
- Wave 13a 在 `/tmp/wp12d_xt_test/xt_misc` 的测试构建为 146,352 B（`09d9b8a5…`），
  两者 `.mod.c` 逐字节相同（`diff` rc=0），差异来自测试 mini-tree 的 include/编译
  路径而非源码；**ABI 门以本波 canonical 构建为准**（23/23 PASS，见 §3）。

---

## 3. Task B：xt_misc 23/23 ABI 验证（强制门）

- 官方 7.26 `.ko`：`$R/work/rootfs/lib/modules/5.6.3/net/netfilter/xt_misc.ko`
  （22,760 B，`8bfbc86b9bd577b22deaccac4670c5b4310bc61f982886c329e3456e6972ac8c`）。
- 本波构建：`$W/xt_misc/xt_misc.ko`（146,552 B，
  `52775a186031ac6ae126c4d0d9fe302b45b8d8418af9dda29d3348b91cc61d13`）。
- 方法：复用 `$S/xt_misc/evidence/tools/compare_xtmisc.py`
  （`6941db5b…`，按 `struct xt_target/xt_match` 0x80 B/项解码
  `.data`/`.data..read_mostly`，比对 `(name, revision, family, targetsize/matchsize)`）。
- 输出：`$S/xt_misc/evidence/abi_after_wp12d_k136.txt`（2,542 B，
  `a0d4cc5365c14c8075ead74d65c8ec5fd490195b2fcfbe71861761818ef1c41b`；
  与 Wave 13a 的 `abi_after_726_align.txt` 逐字节相同，说明 #136 重建未改变注册表）。

### 3.1 23 项注册表（与 7.26 官方逐项一致）

| # | 名称 | 类型 | rev | family | size | 本波函数 | checkentry |
|---:|---|---|---:|---:|---:|---|---|
| 1 | ROUTE | T | 0 | 2 | 8 | `route_target` | – |
| 2 | FASTPATHCONN | T | 0 | 2 | 1 | `fastpathconn_target` | `fastpathconn_checkentry` |
| 3 | FASTPATHCONN6 | T | 0 | 10 | 1 | `fastpathconn_target6` | `fastpathconn_checkentry6` |
| 4 | ipv4options | M | 0 | 2 | 2 | `ipv4options_match` | `ipv4options_checkentry` |
| 5 | IPV4OPTSSTRIP | T | 0 | 2 | 1 | `ipv4optstrip_target` | `ipv4optstrip_checkentry` |
| 6 | PASSTHR | T | 0 | 0 | 4 | `passthrough_target` | – |
| 7 | per_connection_classifier | M | 0 | 0 | 16 | `pcc_match` | `pcc_checkentry` |
| 8 | ingress_priority | M | 0 | 0 | 4 | `priority_ingress_match` | – |
| 9 | priority | M | 0 | 0 | 4 | `priority_match` | – |
| 10 | SETPRIO | T | 0 | 2 | 8 | `priority_target` | – |
| 11 | SETPRIO | T | 0 | 10 | 8 | `priority_target6` | – |
| 12 | ebt_SETPRIO | T | 0 | 7 | 8 | `priority_target` | – |
| 13 | ADDRLIST | T | 0 | 2 | 24 | `addrlist_target4` | `addrlist_target_checkentry` |
| 14 | ADDRLIST | T | 0 | 10 | 24 | `addrlist_target6` | `addrlist_target_checkentry` |
| 15 | addrlist | M | 0 | 2 | 32 | `addrlist_match4` | `addrlist_match_checkentry` |
| 16 | addrlist | M | 0 | 10 | 32 | `addrlist_match6` | `addrlist_match_checkentry` |
| 17 | iprange | M | 0 | 2 | 20 | `iprange_match` | – |
| 18 | CLEARDF | T | 0 | 2 | 1 | `cleardf_target` | – |
| 19 | connrate | M | 0 | 0 | 10 | `connrate_match` | `connrate_check` |
| 20 | limit | M | 0 | 0 | 32 | `limit_match` | `limit_check` |
| 21 | devlist | M | 0 | 0 | 36 | `devlist_match` | `devlist_check` |
| 22 | ebt_devlist | M | 0 | 0 | 36 | `ebt_devlist_match` | `devlist_check` |
| 23 | connlimit | M | 0 | 0 | 32 | `connlimit_match` | `connlimit_check` |

> 注：`addrlist_target4/6`、`addrlist_match4/6` 为内部函数符号命名（官方为
> `addrlist_target/addrlist6_target` 等），不属于 ABI 键；23 项的
> `(name, revision, family, size)` 与官方集合完全相等，`usersize/compatsize` 全为 0/0。

**判定：`official: 23 entries (11 targets, 12 matches)` / `built: 23 entries` /
`RESULT: PASS`（`CMP_RC=0`）。** 打包门通过。

---

## 4. Task C：initrd-fp-p0-wp12d.cpio（newc 逐字节重打包）

### 4.1 工具与输入

- 基准：`$B/initrd-fp-p0-wp12c.cpio`（108,553,248 B，`f7987f16…`，1,550 条目）。
- 工具：`$S/evidence/wp12d_patch_initrd.py`（7dccca4a59d32e3a4f1544fffaec89fe1a9c2c6ede3b0e24dc4434690a462245），
  完全沿用 wp12c 的 newc parse→emit 模式：保留原顺序/模式/uid/gid/mtime/ino，
  仅替换 `.ko` payload 并插入新条目。
- 替换来源与 wp12c 相同：`$W` 17 模块、`$K` 树内 stock/roscompat/air_en8811h/sch_htb、
  `$B/wp12a`（sch_rate/portinfo/PON，未重建但 Module.symvers 相同）。
- 覆盖审计：461 个 `.ko` = 166 个非 5.6.3（全部替换）+ 295 个 5.6.3（跳过）。

### 4.2 结果

| 项 | 值 |
|---|---|
| 输出 | `$B/initrd-fp-p0-wp12d.cpio` |
| 大小 | **109,024,312 B**（wp12c +470,864 B） |
| SHA-256 | **`1f2a9a296319fd69ca8e3bfc51d3ff1883918cfe84cb1104050f7abccaf8a804`** |
| 条目数 | 1,550 → **1,554** |
| 变化 payload | **3**（全部为预期） |
| 新增成员 | **4**（2 个目录 + 2 个 `.ko`） |

**条目数说明**：任务书预估 1,550+2 = 1,552；实际为 **1,554**，因为
`ros/lib/modules/6.18.60/kernel/lib/` 与 `.../kernel/lib/crypto/` 两级目录在
wp12c 中都不存在，需要各插入 1 个目录成员（共 +2），再加 2 个 crypto `.ko`。
工具按实际结构计数并已记录完整 member-diff。

### 4.3 变化的 3 个成员（旧 → 新）

| 成员 | 旧 SHA-256 | 新大小 (B) | 新 SHA-256 |
|---|---|---:|---|
| `ros/xt_misc.ko` | `c67aa37d20222eed8e7ba0f8e0ad0d1e06efd79ef8709b4cc9f9bff19c0464f6` | 146,552 | `52775a186031ac6ae126c4d0d9fe302b45b8d8418af9dda29d3348b91cc61d13` |
| `ros/lib/modules/6.18.60/net/netfilter/xt_misc.ko` | 同上旧值 | 146,552 | 同上新值 |
| `ros/en7581_fp.ko` | `10bdb7e46c691b5d5534a8438978166eeca0bbbefe4093742f3c460a99ba4b14` | 1,208,488 | `347a615c72944d34ec3172776483795b863996ab0f636a40e1ba13688316ed16` |

- `xt_misc.ko` 在 initrd 中共 3 个副本：两个 6.18.60 副本（上表 2 行）**已替换**；
  `ros/lib/modules/5.6.3/net/netfilter/xt_misc.ko` 是官方 7.26 厂商模块
  （22,760 B，`8bfbc86b9bd577b22deaccac4670c5b4310bc61f982886c329e3456e6972ac8c`），
  按 wp12c 既定不变量（295 个官方 5.6.3 模块零改动）**保持原样、未替换**。
  6.18.60 树可加载路径只有上表两个 6.18.60 副本；5.6.3 副本 vermagic 不匹配，
  不应加载，仅作官方参考保留。
- `en7581_fp.ko` 在 initrd 中只有 `ros/en7581_fp.ko` 一个副本，已替换。

### 4.4 新增成员

| 成员 | 大小 (B) | mode | uid/gid | SHA-256 |
|---|---:|---|---|---|
| `ros/lib/modules/6.18.60/kernel/lib`（目录） | 0 | `040775` | 0/0 | `e3b0c442…`（空） |
| `ros/lib/modules/6.18.60/kernel/lib/crypto`（目录） | 0 | `040775` | 0/0 | `e3b0c442…`（空） |
| `.../kernel/lib/crypto/libchacha20poly1305.ko` | 84,112 | `0100644` | 0/0 | `81d1902de502324b8d915658fac4c11d2da10834802711b55668a3795bee01a0` |
| `.../kernel/lib/crypto/libcurve25519.ko` | 274,216 | `0100644` | 0/0 | `3dcb3525819962c8350604deb9341582a13e46375d26be352ab1378f5d6f105e` |

- 两个 crypto 模块与 `$K/lib/crypto/` 构建产物逐字节相同；uid/gid=0/0 与现有
  6.18.60 模块一致；文件 mode 0644。目录 mode 040775 与现有
  `ros/lib/modules/6.18.60/kernel/**` 目录一致；mtime=0。
- 按 HANDOFF §6.A.3，**未改** `ros.insmodlate` 256 B 预算。

### 4.5 成员等价性证明（独立校验脚本）

- 校验器：`$B/wp12d/wp12d_verify_initrd.py`
  （`f4c1d11318afdb713fcc557d2b4fcafd9c013035bc79bb688d669ab90b7ad82b`；
  输出 `$B/wp12d/wp12d_verify_initrd.txt`，
  `9cecdc7c32e30af8792032e7eb35ae35d279bd97e29f27f6b20b77ab008f3f6d`）。
- 结果：**RESULT: PASS**。
  - 条目顺序 = wp12c 原序 + TRAILER 前 4 个插入；
  - 1,549 个公共非 TRAILER 条目（含 `.`）的
    mode/uid/gid/mtime/ino 全部保持，payload 除 3 个预期变化外全部相同；
  - 新增 2 个 crypto `.ko` 与 `$K` 源逐字节一致；2 个目录 mode 正确；
  - 3 个变化成员与 `$W` 构建逐字节一致；
  - wireguard/udp_tunnel/ip6_udp_tunnel 与 `$K` 构建哈希一致（#136 未重链接）；
  - 两个 tc 条目 payload 均为 `5d74b6f24d9c619211c18d61d467aef0f4847d828f279ccc3285671c3d99c266`（1,127,336 B）。

### 4.6 Member manifest diff（机器可复算）

| 文件 | 大小 (B) | SHA-256 |
|---|---:|---|
| `$B/wp12d/wp12c_members.txt` | 185,225 | `c4c507f77fa633687012285aa45b7cb76a1c8d78bef1bef4daee2fdd6ba6a45f` |
| `$B/wp12d/wp12d_members.txt` | 185,769 | `1a12c6ae770d7205cec53607e6edcee236ca4f5b218259a4ece12168bb69d2fa` |
| `$B/wp12d/wp12c_members_norm.txt` | — | `d2c842a6bc68c163ddd6cb40d26859744eafc078247c45ed21f438c15893e2ee` |
| `$B/wp12d/wp12d_members_norm.txt` | — | `3e76b14b2e6ce48e3b8aea740a480a7c3ad16aed3918a2e70b9613c60c7cc2bc` |
| `$B/wp12d/wp12d_member_diff.txt`（按 cpio 序） | — | `f18ad1ebfefff734b816267a61ca6470c0a97baef19de023903db133396420e2` |
| `$B/wp12d/wp12d_member_norm_diff.txt`（按名排序） | — | `614ceb5ab6d104371c67fe679cd710ebcb7973b46d6b5aca9238bdc65307bde8` |

diff 内容恰为：3 组“旧行→新行”（两个 xt_misc + en7581_fp）+ 4 行新增
（`kernel/lib`、`kernel/lib/crypto` 及两个 crypto `.ko`），**无其他任何差异**。
完整 manifest：`$B/wp12d/initrd-wp12d-manifest.json`（441,638 B，
`11a7fa5d7bf3da674a1cd8b8edc2b1601921890d0c96b3052799e51d63ab72fa`）。

---

## 5. Task D：ITS 与 FIT（wp12d）

### 5.1 ITS

- 文件：`$B/xg-md-fwdfast-p0-wp12d.its`，1,186 B，
  SHA-256 **`b030f5cff3b6574967f7b360a1f2761474113da32459d8ecee87ade63886a5a8`**。
- 由 wp12c ITS 仅做 3 处修改（`diff -u` 实测恰为 3 行）：
  1. `description` → `xg-md-fwdfast-p0-wp12d`；
  2. fdt `load = <0x8fc00000>`（原 `0x8f800000`）；
  3. ramdisk `data` → `/home/free/xg-ros/build/initrd-fp-p0-wp12d.cpio`。
- 保持：kernel `data` = `$K/arch/arm64/boot/Image.gz`（现为 #136），
  load/entry `0x82000000`；ramdisk load `0x90000000`；fdt `data` = 同一
  `xg-md-fp-p0-wp9dbg.dtb`（`61c47d1d…`）。

### 5.2 ITB

- 构建：`mkimage -f $B/xg-md-fwdfast-p0-wp12d.its /srv/tftp/xg-md/xg-md-fwdfast-p0-wp12d.itb`
  （mkimage/dumpimage 2025.10），`MKIMAGE_RC=0`。
- 文件：`/srv/tftp/xg-md/xg-md-fwdfast-p0-wp12d.itb`
  - 大小 **125,823,951 B = 0x077FEBCF**
  - SHA-256 **`d7ccdb9fd59b0192d9d954456e8aadf1f027643e3b6dd32ec45065a6205f5fa0`**
- 成员（`fit_member_hashes.py` 从 FIT `data` 属性直接计算，与输入逐一相同；
  `mkimage -l`/`dumpimage -l` 输出存 `$S/evidence/wp12d_mkimage_l.txt` /
  `$S/evidence/wp12d_dumpimage_l.txt`，两文件相同，`90400c83…`）：

| 成员 | 大小 (B) | SHA-256 | load | entry | 类型/压缩 |
|---|---:|---|---|---|---|
| kernel | 16,773,566 | `ecd69dbd53c4f29d09bd72e6f8beca8aa434bd5213635174b62b8588225a8c0f` | 0x82000000 | 0x82000000 | kernel/gzip |
| fdt | 24,281 | `61c47d1d795671114a56c814cfc4c75f46567ffdaf395da9b7b7a4232caa60e2` | 0x8FC00000 | n/a | flat_dt/none |
| ramdisk | 109,024,312 | `1f2a9a296319fd69ca8e3bfc51d3ff1883918cfe84cb1104050f7abccaf8a804` | 0x90000000 | n/a | ramdisk/none |

- 与 wp12c 成员对比（`$S/evidence/wp12d_member_hashes.txt`，`702429c4…`）：
  fdt **MATCH**；kernel **DIFF**（#135→#136，预期）；ramdisk **DIFF**（wp12d，预期）。
  ITS 未新增 hash 节点（与 wp12c 结构相同），成员完整性以上表 payload 哈希为准。

### 5.3 FIT 地址重叠强制核验（半开区间，6 组两两 + 余量）

区间定义（半开 `[start, end)`，DRAM `[0x80000000, 0xA0000000)` 512 MiB）：

| 区域 | start | end(excl) | end-1 | size (B) |
|---|---|---|---|---|
| FIT src（`0x88000000 + itb`） | 0x88000000 | **0x8F7FEBCF** | 0x8F7FEBCE | 125,823,951 |
| kernel dest（`0x82000000 + 未压缩 Image`） | 0x82000000 | 0x846BB008 | 0x846BB007 | 40,611,848 |
| fdt dest | 0x8FC00000 | 0x8FC05ED9 | 0x8FC05ED8 | 24,281 |
| ramdisk dest | 0x90000000 | 0x967F9438 | 0x967F9437 | 109,024,312 |

6 对区间**全部严格不相交**（FIT src/kernel、FIT src/fdt、FIT src/ramdisk、
kernel/fdt、kernel/ramdisk、fdt/ramdisk 均 OK）。

关键余量：

| 边界 | 余量 |
|---|---|
| **FIT 源末端 → fdt load** | **4,199,473 B = 0x00401431（约 4.005 MiB）** |
| fdt 末端 → ramdisk load | 4,170,023 B = 0x003FA127 |
| ramdisk 末端 → DRAM 顶 | 159,411,144 B = 0x09806BC8 |
| kernel 末端 → FIT 源起点 | 60,051,448 B = 0x03944FF8 |
| （补充）gzip kernel 成员末端 `0x82FFF1BE` → FIT 源起点 | 83,889,730 B = 0x05000E42 |

- 结论：**RESULT: PASS**（`$S/evidence/wp12d_layout_check.txt`，`4b7fc7ae…`；
  脚本 `$S/evidence/wp12d_layout_check.py`，`c15d528d…`）。
- 说明：任务书预估“约 4.4 MiB”是估算值；实际 ITB 比 wp12c 大 468,092 B，
  故实际余量为 4,199,473 B（> 4 MiB），仍属宽裕；fdt load 已按要求移至 `0x8FC00000`。

### 5.4 受保护文件（构建前/后一致）

| 文件 | 大小 (B) | SHA-256 | 状态 |
|---|---:|---|---|
| `/srv/tftp/m22.itb` | 105,609,267 | `a7e1c6172689252bac7a760fca24beda87fb88b495367038d2bb0ad8dceea3aa` | 未变 |
| `/srv/tftp/xg-md/xg-md-fwdfast-p0-wp11d.itb` | 121,060,971 | `0e1cf3a411c3ba14b2249429d77b87c803f63f4e057b64615eca719dce36d428` | 未变 |
| `/srv/tftp/xg-md/xg-md-fwdfast-p0-wp12b.itb` | 123,101,547 | `9aa6a8aada7547a53f39c604d8208c80d0d5f508cefb3d7eccf2ba80dc78a66e` | 未变 |
| `/srv/tftp/xg-md/xg-md-fwdfast-p0-wp12c.itb` | 125,355,859 | `35d00cd3f7f9d49664cb40ceb878d46b333df3fb60c4e4c16c0d9c43192685cb` | 未变 |
| `/srv/tftp/xg-md/xg-md-fp-p0-wp9dbg.dtb` | 24,281 | `61c47d1d795671114a56c814cfc4c75f46567ffdaf395da9b7b7a4232caa60e2` | 未变 |

`diff` 前后快照为空；`find /srv/tftp -newer wp12c.itb` 仅命中新 `wp12d.itb`。

---

## 6. wp12d 部署集哈希表（服务器实测）

| 组件 | 路径 | 大小 (B) | SHA-256 |
|---|---|---:|---|
| 内核 Image.gz #136 | `$K/arch/arm64/boot/Image.gz` | 16,773,566 | `ecd69dbd53c4f29d09bd72e6f8beca8aa434bd5213635174b62b8588225a8c0f` |
| 内核 Image（未压缩） | `$K/arch/arm64/boot/Image` | 40,611,848 | `2013e3021c4136f2e12d19e40dc7d82198df292e53116f4bd6a3d14df0b89a44` |
| vmlinux #136 | `$K/vmlinux` | 110,118,208 | `3100f541e9a12821b09f438b46b5ad3f2b267b2d0b2b5d79b73ba6bbeb0d5508` |
| kernel `.config` | `$K/.config` | 133,599 | `b6cf0635c2c0633516a702e26b9508041294434a5521ff9c70a0b9291f737c61` |
| `Module.symvers` | `$K/Module.symvers` | 543,731 | `2eeaac34098ca16e587da6a60f9b91784ede6e0b5da58d3e3df740452c515aac` |
| packet_hook | `$W/packet_hook/packet_hook.ko` | 1,311,000 | `edc61bbab8e466aac326da3ba2e944073bc3d7d3e857b244971ba89d3be09099` |
| mpls_fp | `$W/mpls_fp/mpls_fp.ko` | 78,256 | `6959693919b7dd950b2142c6edee596a5e91ab1aa58f2f831d4dca192755a858` |
| cls_linear | `$W/cls_linear/cls_linear.ko` | 132,080 | `3e9a0b869f4c2cb08dc2bb604d442a5808360a0cbdf894dc9be938a87517c68b` |
| cls_fw | `$W/cls_fw/cls_fw.ko` | 117,088 | `c6b9e53bd97fdc38f0b1d34b8135472bcc4f372eedb84b2e9a974a2ea2fa9cb9` |
| pppoefp | `$W/pppoefp/pppoefp.ko` | 71,776 | `b1b99cc736133707340937413c69e54d0729bdd3f779788804f255dd45e9f1b0` |
| xt_misc（7.26 对齐） | `$W/xt_misc/xt_misc.ko` | 146,552 | `52775a186031ac6ae126c4d0d9fe302b45b8d8418af9dda29d3348b91cc61d13` |
| l2tp | `$W/l2tp/l2tp.ko` | 377,008 | `7df17ea3753c1a9e781f67ec9a793fcf61a4aa056ed40289b3e8222392d47ccf` |
| vxlan2 | `$W/vxlan2/vxlan2.ko` | 626,136 | `d2ff893fbd36e954702ac29fab28935519057c3c67003d46d446c4f106a77d93` |
| unicl | `$W/unicl/unicl.ko` | 553,088 | `62aa35de218cc08a9b34577bd0326fcf755b9efc790b97ee2a1ccc24ca4ce47c` |
| phy_helper | `$W/phy_helper/phy_helper.ko` | 743,824 | `c4aa9dd7c9151ac6b05e94cdb2c48a968163c1a35e808d9d6c8ffa229ba50115` |
| switch | `$W/switch/switch.ko` | 557,792 | `92681cf805fd20a0f7e494df6da6941b7a138dbd3c3e6fb728680cb48109bd9d` |
| traffic_gen | `$W/traffic_gen/traffic_gen.ko` | 225,232 | `275df9a20d894360daae0739d898c10968e9551e75e0c9a5db16cfd118a5c6e5` |
| dot1x | `$W/dot1x/dot1x.ko` | 94,840 | `64b8627c9742bf942091c289f454bfcc390e6a737bfc4cfa193dfd7bb400fd3a` |
| romon | `$W/romon/romon.ko` | 73,344 | `5944e4b8d343c0feb4c213da76231fa20819d729c068afaa6ccfb98603adba54` |
| alder_eth（构建不部署） | `$W/alder_eth/alder_eth.ko` | 1,388,848 | `eb368e09a2957a4a1c3212044b68420fc5ba4bfa982689b3d6136a36c88ef76d` |
| en7581_fp（GSW 修正） | `$W/en7581_fp/en7581_fp.ko` | 1,208,488 | `347a615c72944d34ec3172776483795b863996ab0f636a40e1ba13688316ed16` |
| imq | `$W/imq/imq.ko` | 103,696 | `3022f0320856f2798937d21d7c9d48f4660f6fb94899c00f76b9111158732d87` |
| initrd WP12d | `$B/initrd-fp-p0-wp12d.cpio` | 109,024,312 | `1f2a9a296319fd69ca8e3bfc51d3ff1883918cfe84cb1104050f7abccaf8a804` |
| ITS WP12d | `$B/xg-md-fwdfast-p0-wp12d.its` | 1,186 | `b030f5cff3b6574967f7b360a1f2761474113da32459d8ecee87ade63886a5a8` |
| FIT WP12d（部署） | `/srv/tftp/xg-md/xg-md-fwdfast-p0-wp12d.itb` | 125,823,951 | `d7ccdb9fd59b0192d9d954456e8aadf1f027643e3b6dd32ec45065a6205f5fa0` |
| DTB（不变） | `/srv/tftp/xg-md/xg-md-fp-p0-wp9dbg.dtb` | 24,281 | `61c47d1d795671114a56c814cfc4c75f46567ffdaf395da9b7b7a4232caa60e2` |
| bootargs（不变） | `/home/free/real/wp11/wp12a_bootargs_dbg.txt` | 845 | `3844e316d668ecfc529deea49ec03c57fac96dee17c34415e7a4ba5e85045f8d` |

---

## 7. R-08：Windows 全树镜像同步与校验

- 范围与排除项（与 wp12c 波次相同）：排除 `realdevice_merge/`、`*.ko`、`*.o`、
  `*.cmd`、`*.d`、`*.mod`、`*.mod.c`、`Module.symvers`、`modules.order`、`*.pyc`。
- 规范化 manifest 命令（两端各执行；Windows `sha256sum` 的 `*` 二进制标记已归一）：

```sh
find . -type f -not -path './realdevice_merge/*' \
  ! -name '*.ko' ! -name '*.o' ! -name '*.cmd' ! -name '*.d' \
  ! -name '*.mod' ! -name '*.mod.c' ! -name 'Module.symvers' \
  ! -name 'modules.order' ! -name '*.pyc' \
  | LC_ALL=C sort | xargs sha256sum | LC_ALL=C sort
```

- 结果：
  - 服务器 `$W` **197** 文件；Windows
    `E:\project\ipq_router\XG-040G-MD\fwdfast\fwdfast_kmod` **197** 文件；
  - 规范化 manifest 完全相同（`diff` 为空），两份 sha256 均为
    **`1f6560bc901a16c73205e6de9e3a13c9b350e6f4998dab89a33cafe314c0c622`**；
    服务器 manifest 存档 `$S/evidence/wp12d_source_manifest.txt`（17,798 B，同哈希）。
  - **漂移 = 0，无需额外同步**（Wave 13a 的源码变更已落镜像；本波独立复核）。
- 与上一波快照（`doc/20261201_0107/kmod/`，197 文件）对比：
  - 同上配方得到 `3bd5a2731e19fbcaffdb9be4e8db7aa3571c00c6e6bc44e2fd66d5dddd69a834`
    （与 wp12c_companion_gaps_rea.md §1.4 记录一致，证明配方/格式可复算）；
  - 当前镜像与快照的差异**恰为 4 个源文件**（文件名集合不变，197 不变）：
    `xt_misc/xt_misc.c`（`6dc5bbfa…` → `246340c3…`）与
    `en7581_fp/en7581_gsw.c` / `en7581_fp/en7581_fp.h` / `en7581_fp/en7581_main.c`
    （分别 `2c1d1ce5…`→`da783b9e…`、`5869a885…`→`2ab8905b…`、
    `47b8af5e…`→`624fb201…`）。即“上一波 197 文件集 + Wave 13a 的 3 个
    en7581_fp 文件 + xt_misc.c（任务书本波预状态）”。
  - Windows 镜像构建产物扫描：排除 `realdevice_merge/` 后 **0**；全树 **0**。

---

## 8. 13c 上板预检（供有板权限的下一波执行）

> 纪律：R-06 单飞、行为级身份验证、串口证据优先；RAM-only、`write-sect=0`；
> 不在管理口 `lan4` 做破坏性测试；本波未上板，以下为预期判据。

### 8.1 启动

```bash
# ax3lab 的 xgser 容器内，root
WP10_ITB=xg-md/xg-md-fwdfast-p0-wp12d.itb \
WP10_BOOTARGS=/home/free/real/wp11/wp12a_bootargs_dbg.txt \
WP10_LOG=/home/free/real/wp11/wp12d-boot.log \
perl /home/free/real/wp11/wp11_boot.pl
```

- bootargs 文件不变（`3844e316…`，845 B）。
- **不得只看脚本 rc**：必须看到 `Starting kernel` + 内核 banner + 管理面可达。

### 8.2 U-Boot `lan2↔lan3` 短接环路处理（仍然适用）

若 TFTP 出现 `ARP Retry count exceeded`，在 U-Boot prompt 执行（HANDOFF §2.5 教训 3）：

```text
mw.l 0x1fb5f01c 0x80a51840     # C22 write, phy=10, reg=0, data=0x1840
md.l 0x1fb5f01c 1              # 回读应为 00a51840
md.l 0x1fb5b208 1              # PMSR port2: 0x3b -> 0（link down）
bootm 0x88000000
```

Linux 启动后驱动会自动重新初始化 PHY，lan2/lan3 恢复 link-ok。

### 8.3 串口预期标记（逐项勾选）

1. `Starting kernel ...`；
2. 内核 banner：`Linux version 6.18.60 (free@ubuntu) (… OpenWrt GCC 14.4.0 …) #136 SMP Tue Dec  1 09:33:43 CST 2026`；
3. **18/18 目标模块 Live**（`/proc/modules`，判据与 wp12c 相同）：
   packet_hook、phy_helper、switch、air_en8811h、en7581_fp、xt_misc、cls_linear、
   cls_fw、ebtables、ebtable_filter、ebtable_nat、`portinfo_eth5`、ipip、sit、
   ip6_tunnel、ip6_gre、sch_htb、imq；
4. `imq: 24 devices imq0..imq23, hooks=on, self-retained`；
5. compat shell：`/sbin/tc -V` → `tc utility, iproute2-7.3.0, libbpf 1.8.0`
   （可能伴随 `Couldn't find runtime libbpf version` 既有告警，功能正常）；
6. **WireGuard 1.0.0 loaded + 5 模块 auto-Live**：
   `wireguard`、`ip6_udp_tunnel`、`udp_tunnel`、`libcurve25519`、
   `libchacha20poly1305`（本波新增的两个 crypto `.ko` 用于满足 `finit_module`
   依赖；无需改 `ros.insmodlate`）；
7. xt_misc/xtables 门（官方 CLI 或 net 日志）：
   - `MARK rev=3 size=48` 仍注册（Queue Tree 依赖）；
   - `SET_REPLACE` 对 `ROUTE`/`PASSTHR`/`SETPRIO`/`CLEARDF`/`IPV4OPTSSTRIP`
     不再返回 `-ENOENT`（23/23 注册生效）；
   - `CONNMARK rev1/rev2 target_size=0x30`、`TCPMSS target_size=0x28`、
     `DSCP`/`TTL`/`HL` 的兼容尺寸（E3 已内建）；
8. 功能回归：`IT-QOS-01`（simple/tree 双向、reset-counters）+ `IT-FW-01` +
   `IT-BR-01/02`；`write-sect` 0/0；`/export terse` 对基线 0/0；0 新 Oops/BUG/panic。
9. en7581_fp 新 debugfs（只读）：`/sys/kernel/debug/en7581_gsw/{matrix,vtu,atu}`；
   `matrix` 中 `PCR` 矩阵与 MFC FFP 可用于 B.5/B.6 验证（见
   `wp12d_gsw_matrix_notes.md` §3 T1.1/T1.3）。`vtu` 不出现 bridge VLAN 条目属
   **预期负结果**（`switch.ko` 未接通硬件 VLAN 卸载，PON R6）。

---

## 9. 回滚

- **FIT 回滚**：直接启动未改动的 `/srv/tftp/xg-md/xg-md-fwdfast-p0-wp12c.itb`
  （`35d00cd3…`，mtime/哈希本波前后一致），仍用同一 DTB 与 bootargs。
- **initrd 回滚**：`initrd-fp-p0-wp12c.cpio`（`f7987f16…`）未被修改，可直接重出
  wp12c ITS/FIT。
- **模块源码回滚**（如需回到旧 xt_misc/en7581_fp，须重新构建并重打 initrd）：
  ```bash
  cd $W && patch -p1 -R < $S/xt_misc/xt_misc_726_align.patch
  cd $W && patch -p1 -R < $S/en7581_fp/wp12d_en7581_gsw_matrix.patch
  ```
  回滚后三文件应等于 pristine：`en7581_gsw.c 2c1d1ce5…`、`en7581_fp.h 5869a885…`、
  `en7581_main.c 47b8af5e…`；`xt_misc.c` 回到 `6dc5bbfa…`。
- **内核回滚**：见 `$S/kernel/wp12d_k136_build_notes.md` §8（E3/xt_misc 补丁
  `patch -R` + `.config` 备份 `dotconfig_wp135_backup`；回退需完整重建）。
- `/srv/tftp` 中 `m22.itb`、`wp11d.itb`、`wp12b.itb`、`wp12c.itb` 均原样保留；
  `wp12d.itb` 为新增文件，可按需删除（不影响其他镜像）。

---

## 10. 自校验（本波实际执行）

- 本文件所有 SHA-256 均在服务器以 `sha256sum` 实测（2026-12-01 09:47–10:0x CST）。
- `SHA256SUMS.wp12d_build` 覆盖本波全部产物/证据（含本文件）；生成后在其目录执行
  `sha256sum -c SHA256SUMS.wp12d_build`，结果应为全部 OK。
- 构建前后 `$K` 五个关键对象（`Image.gz`/`Image`/`vmlinux`/`.config`/
  `Module.symvers`）与 `.version`（`136`）哈希逐字节未变 → 本波未写 `$K`。
- `/srv/tftp` 受保护文件快照 `diff` 为空；仅新增 `wp12d.itb`。
- Windows 镜像与服务器 197/197 一致，规范化 manifest `1f6560bc…`；
  `realdevice_merge` 之外 0 构建产物。
- 既有 `SHA256SUMS.wp12`、`SHA256SUMS.wp12d_k136`、`SHA256SUMS.wp12d`、
  `SHA256SUMS.wp12d_gsw` 均未修改（mtime 早于本波）。

---

## 11. 本波新增文件清单（staging / build）

| 文件 | 说明 |
|---|---|
| `$S/kernel/wp12d_build_notes.md` | 本文件 |
| `$S/kernel/SHA256SUMS.wp12d_build` | 本波全部产物/证据校验和 |
| `$S/evidence/wp12d_build_all.log` | 17 模块构建日志 |
| `$S/evidence/wp12d_build_en7581_fp.log` / `wp12d_build_xt_misc.log` | 两个变化模块的单模块构建日志 |
| `$S/evidence/wp12d_verify.txt` | `verify.sh` 完整输出 |
| `$S/evidence/wp12d_patch_initrd.py` | newc 重打包脚本 |
| `$S/evidence/wp12d_layout_check.py` | 6 组重叠检查脚本 |
| `$S/evidence/wp12d_layout_check.txt` | 重叠检查结果 |
| `$S/evidence/wp12d_mkimage_l.txt` / `wp12d_dumpimage_l.txt` | FIT 列表 |
| `$S/evidence/wp12d_member_hashes.txt` | wp12d vs wp12c 成员哈希 |
| `$S/evidence/wp12d_source_manifest.txt` | R-08 服务器 197 文件 manifest |
| `$S/xt_misc/evidence/abi_after_wp12d_k136.txt` | 23/23 ABI 比对输出 |
| `$B/initrd-fp-p0-wp12d.cpio` / `xg-md-fwdfast-p0-wp12d.its` | 新 initrd / ITS |
| `$B/wp12d/initrd-wp12d-manifest.json` 等 9 个成员/manifest/校验文件 | initrd 证据 |
| `/srv/tftp/xg-md/xg-md-fwdfast-p0-wp12d.itb` | 部署镜像（唯一新增 TFTP 文件） |

（记录结束）
