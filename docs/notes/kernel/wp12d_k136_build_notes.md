# WP12D：内核 #136 构建笔记（xt_misc 7.26 对齐 + E3 xtables passthrough + DSCP/HL 开启）

- 执行者：Wave 13a 内核集成子代理（本波唯一允许在 `$K` 构建的 agent）
- 日期：2026-12-01（UTC；服务器本地 CST = UTC+8）
- 构建机：ax3lab（ubuntu）
- 基线：统一内核树 `Linux 6.18.60 #135`（`Image.gz` `a357219b…`；`Module.symvers` `2eeaac34…`）
- 规范依据：本波任务书；`$S/xt_misc/wp12d_xtmisc_notes.md` §5（S-1 豁免条目）/§6（E3 证据）；`$S/wp12c_xtables_compat_rea.md` §2.2/§3.1/§4.1/§4.3/§7.2；`$S/wp12c_build_notes.md` §1.4（vmlinux 注册解码方法）
- 路径缩写：
  - `$K=/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev`
  - `$W=/home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod`
  - `$S=$W/realdevice_merge/staging/wp12`
  - `$T=/home/free/xg-040g-md/src/ponwrt/staging_dir/toolchain-aarch64_cortex-a53_gcc-14.4.0_musl`

**纪律声明（本波实际执行）**：未访问板卡（未 ping `192.168.50.136`、未登录 CLI/compat shell、未读串口、未动继电器、未上电/断电/重启）；未做任何 git 操作（R-09）；未触碰 `/srv/tftp`（未创建/覆盖任何 `.itb`）；未构建任何 out-of-tree 模块；未读取或修改 `$W/en7581_fp`；未修改任何既有 `SHA256SUMS` 文件。构建仅在 `$K` 内进行。

---

## 0. 结论速览

| 项 | 状态 | 关键结果 |
|---|---|---|
| Task A：xt_misc 7.26 对齐 | **完成** | `$W/xt_misc/xt_misc.c` 40,475 B / `246340c3…`，与 `$S/xt_misc/xt_misc_726.c` `cmp` 逐字节相同；按任务要求**未构建**模块 |
| Task B：E3 passthrough | **完成** | 9 文件 `patch` rc=0；`.config` 备份 `1e9aacd…`；仅 `DSCP`/`HL` 两行变化；新 `.config` `b6cf0635…` |
| Task C：内核 #136 | **完成** | `BUILD_RC=0`；`.version` 135→136；`linux_banner` = `#136 SMP Tue Dec  1 09:33:43 CST 2026`；`Image.gz` 16,773,566 B / `ecd69dbd…` |
| G1 | **PASS** | `Module.symvers` 与 #135 **逐字节相同**（`2eeaac34…`） |
| G2 | **PASS** | `mark_tg_reg` 4 项：IPv4/IPv6 × (rev2 size8 `mark_tg`, rev3 size12 `mark_tg3`) |
| G3 | **PASS** | CONNMARK rev1/rev2 16/16；TCPMSS 4；DSCP 2；TTL/HL 3/3（全部与 7.26 官方一致） |
| G4 | **PASS** | `libchacha20poly1305.ko` 84,112 B / `81d1902d…`；`libcurve25519.ko` 274,216 B / `3dcb3525…`（与基线一致） |
| G5 | **PASS** | 最终 `.config` `b6cf0635…`；diff 仅目标两行 |

---

## 1. 预状态核对（只读，构建前）

| 对象 | 大小 (B) | SHA-256 | 与任务书给定值 |
|---|---:|---|---|
| `$K/.version` | 4 (`135\n`) | — | 一致（`135`） |
| `$K/arch/arm64/boot/Image.gz` | 16,776,538 | `a357219b490cf49dd704ec00f8358b9916dfe5216664e5e3da191b2e0cf21aed` | 一致 |
| `$K/vmlinux` | 110,101,216 | `abcdcfa4def6e384246a4cec8b05bbd8553d4275f24c32504cb7652ac6d1279d` | 一致 |
| `$K/.config` | 133,621 | `1e9aacd79ca298ef3b4fdb3c3e7cd2265fa140cfb3bbd18441d43d57d834f800` | 一致 |
| `$K/Module.symvers` | 543,731 | `2eeaac34098ca16e587da6a60f9b91784ede6e0b5da58d3e3df740452c515aac` | 一致 |
| `$S/xt_misc/xt_misc_726_align.patch` | 61,761 | `d7141e485b3a888fea8c3f1538345d8b2c19ba73a2d0a71b470132e7914da844` | 一致 |
| `$S/kernel/E3-xtables-passthrough-726.patch` | 6,988 | `a6619b92c6b471a6fb0f1d090474a125308b8773a804ce92add5b6fad4ba4e8b` | 一致 |
| `$S/xt_misc/xt_misc_726.c` | 40,475 | `246340c3e47a7215b75e2f5ac77bccaeab5fd514f7de2c01492d47ce20b7dfa0` | 一致 |

---

## 2. Task A：xt_misc 7.26 对齐补丁（冻结模块 S-1 修订）

### 2.1 补丁与 dry-run

- 补丁：`$S/xt_misc/xt_misc_726_align.patch`（61,761 B，`d7141e48…`）。
- 应用前 `$W/xt_misc/xt_misc.c`：26,119 B，`6dc5bbfa9a32e892a51bde8711e867dd468a1063632bfb9420f9e4c6bcca8e96`。
- `cd $W && patch -p1 --dry-run < $S/xt_misc/xt_misc_726_align.patch` 输出：

```text
checking file xt_misc/xt_misc.c
DRYRUN_RC=0
```

- **补丁触及文件（dry-run 实测）**：仅 `xt_misc/xt_misc.c` 1 个文件。

### 2.2 应用与字节级验证

- `cd $W && patch -p1 < $S/xt_misc/xt_misc_726_align.patch` → `APPLY_RC=0`，无 `.rej`/`.orig`。
- 应用后 `$W/xt_misc/xt_misc.c`：

| 项 | 值 |
|---|---|
| 大小 | **40,475 B**（与任务书一致） |
| SHA-256 | **`246340c3e47a7215b75e2f5ac77bccaeab5fd514f7de2c01492d47ce20b7dfa0`** |
| 与 `$S/xt_misc/xt_misc_726.c` 比较 | `cmp` rc=0（逐字节相同） |

### 2.3 S-1 豁免条目引用

本改动属冻结模块 `xt_misc` 的 S-1 对齐修订，证据与豁免条目见
`$S/xt_misc/wp12d_xtmisc_notes.md`：

- §5「S-1 豁免条目（冻结模块修订记录）」：S1-A `FASTPATHCONN/6` conntrack 状态位、
  S1-B `connrate` 每秒快照、S1-C `devlist/ebt_devlist` 接口位图、S1-D
  `ingress_priority`、S1-E `connlimit` 销毁钩子、S1-F `addrlist` 锁语义（残余风险）、
  S1-G `CONNMARK` family 分组与 rev2 checkentry（E3）。
- ABI 对齐的逐项证据（23/23 target+match 与 7.26 官方 `xt_misc.ko` 100% 一致）见该文档
  §2/§4/§7.2；本波只应用补丁，**未新增未登记的行为**，也未改变上述豁免范围。
- 按任务 A.4，本波**未构建** `xt_misc` 或任何 out-of-tree 模块（下一波统一对 #136 重建）。

---

## 3. Task B：E3 xtables passthrough 补丁与两个 config 符号

### 3.1 dry-run / apply

- 补丁：`$S/kernel/E3-xtables-passthrough-726.patch`（6,988 B，`a6619b92…`，9 文件）。
- `cd $K && patch -p1 --dry-run < $S/kernel/E3-xtables-passthrough-726.patch`：9 文件全部 `checking file` 通过，`DRYRUN_RC=0`。
- 正式应用：同一 9 文件全部 `patching file`，`APPLY_RC=0`；未产生 `.rej`。

触及文件（5 UAPI 头 + 4 源文件）：

```text
include/uapi/linux/netfilter/xt_connmark.h
include/uapi/linux/netfilter/xt_DSCP.h
include/uapi/linux/netfilter/xt_TCPMSS.h
include/uapi/linux/netfilter_ipv4/ipt_TTL.h
include/uapi/linux/netfilter_ipv6/ip6t_HL.h
net/netfilter/xt_connmark.c
net/netfilter/xt_DSCP.c
net/netfilter/xt_HL.c
net/netfilter/xt_TCPMSS.c
```

### 3.2 9 个文件打补丁前/后 SHA-256

| 文件 | 打补丁前 | 打补丁后 |
|---|---|---|
| `include/uapi/linux/netfilter/xt_connmark.h` | `2d66e8146ca04c27d46278df79348b751345dd8cc36499b8b33ba7a9dedbcb78` | `d6389d8c96d235978aebc80a9af609b91b2e9b44ef19f2acf1e8782e18645143` |
| `include/uapi/linux/netfilter/xt_DSCP.h` | `d6fab82c38205addd40f4515d4c1081b51eefbe549c69047da7f38b1dfc6ceb5` | `b072b095b51cc5c06473b4e91772454729efc6855096b5b0988aaa9c2f9c49e1` |
| `include/uapi/linux/netfilter/xt_TCPMSS.h` | `db3bcf49d2a9f71386faee27be40b021cc0d3703c5d435c3e46dce5ec60595c4` | `0424b1b57a85c778fbdf77d749c927b445424019f77811e8b7fed89bfc728f7a` |
| `include/uapi/linux/netfilter_ipv4/ipt_TTL.h` | `e73ff75cc058bca61495d0eb34253c5cdd67908b94b06bedae485c1129d6917a` | `b58309ab1f40a2b6b5ed82f1fcf2179e29bf8a94a6d81e58a3d396e4bbcdb3af` |
| `include/uapi/linux/netfilter_ipv6/ip6t_HL.h` | `6a87f3bd765a1d5e73de80c92897872adde8baad2953d6e9339fe6aa30e72f07` | `8c9e224c815ed1409ab07eafca5687bc21982d5e5cae714bc31739b3a8bc04a1` |
| `net/netfilter/xt_connmark.c` | `2340d5ee92ff7a25fc2b8d9360a64ab5bbf8340fa89f9ec26f3917d3a5d18059` | `bafdf4ed4f41c10d045beba3c870a776bade57f6c52e1bbc73f81c483289fec4` |
| `net/netfilter/xt_DSCP.c` | `31c22756aad63eae78fe768e3cc19408d163d997bca12f25719bc5db06f5b615` | `751b226cef31830e2247e3084a95e32eb2cd13960b88f012bbc61433337d2f0d` |
| `net/netfilter/xt_HL.c` | `eef2f59a27b3ae7b853adcce20f4ba3c83d9757695d5db5e6638db2e863cffc7` | `531a62c9537bedf49d13a800d6edecc0dcce397c0fa81192f6081ee710c31a84` |
| `net/netfilter/xt_TCPMSS.c` | `68a66ab9bce0e3611a3d9c15fb5bdaa727ce56005af7b4b90b8ffc5618cfb33c` | `a7fc7193ddda78195dc691bf426273bed3c1e564476ee7aadc8cc465b8d0e82a` |

### 3.3 `.config` 备份

```text
cp -p $K/.config $S/kernel/dotconfig_wp135_backup
```

| 项 | 值 |
|---|---|
| 路径 | `$S/kernel/dotconfig_wp135_backup` |
| 大小 | 133,621 B |
| SHA-256 | **`1e9aacd79ca298ef3b4fdb3c3e7cd2265fa140cfb3bbd18441d43d57d834f800`**（与任务书/#135 基线一致） |

### 3.4 开启两个符号并重新生成配置

```bash
cd $K && scripts/config --enable NETFILTER_XT_TARGET_DSCP --enable NETFILTER_XT_TARGET_HL
export PATH=$T/bin:$PATH STAGING_DIR=$T
cd $K && make ARCH=arm64 CROSS_COMPILE=$T/bin/aarch64-openwrt-linux-musl- olddefconfig
```

- `scripts/config`：`SCRIPTS_CONFIG_RC=0`；两符号置 `=y`（`.config` 第 1189/1190 行）。
- `olddefconfig`：`OLDDEFCONFIG_RC=0`，输出 `# No change to .config`。

### 3.5 配置 diff（唯一语义变化）

`diff -u $S/kernel/dotconfig_wp135_backup $K/.config`（完整保存于
`$S/kernel/wp12d_k136_config.diff`，712 B，`4f2bf776…`）：

```diff
--- $S/kernel/dotconfig_wp135_backup	2026-11-30 13:40:18.302237690 +0800
+++ $K/.config	2026-12-01 09:33:08.668814520 +0800
@@ -1186,8 +1186,8 @@
 # CONFIG_NETFILTER_XT_TARGET_CLASSIFY is not set
 CONFIG_NETFILTER_XT_TARGET_CONNMARK=y
 CONFIG_NETFILTER_XT_TARGET_CT=y
-# CONFIG_NETFILTER_XT_TARGET_DSCP is not set
-# CONFIG_NETFILTER_XT_TARGET_HL is not set
+CONFIG_NETFILTER_XT_TARGET_DSCP=y
+CONFIG_NETFILTER_XT_TARGET_HL=y
 # CONFIG_NETFILTER_XT_TARGET_HMARK is not set
 # CONFIG_NETFILTER_XT_TARGET_IDLETIMER is not set
 # CONFIG_NETFILTER_XT_TARGET_LED is not set
```

- **语义变化审计：仅 `CONFIG_NETFILTER_XT_TARGET_DSCP` 与 `CONFIG_NETFILTER_XT_TARGET_HL`
  两行由 `# … is not set` 变为 `=y`，没有其他任何变化。**
- 文件大小 133,621 → 133,599 B（-22 B），原因仅是被替换两行的文本长度差；不是语义变化。
- 最终 `.config`：133,599 B，**`b6cf0635c2c0633516a702e26b9508041294434a5521ff9c70a0b9291f737c61`**。

---

## 4. Task C：内核 #136 构建

### 4.1 构建命令与结果

```bash
export PATH=$T/bin:$PATH STAGING_DIR=$T
cd $K && make ARCH=arm64 CROSS_COMPILE=$T/bin/aarch64-openwrt-linux-musl- -j12 Image.gz modules
```

实际执行时完整输出写入 `$S/kernel/build_k136.log`（首尾标记如下）：

```text
BUILD_START_UTC=2026-12-01T01:33:33Z PRE_VERSION=135
...
BUILD_END_UTC=2026-12-01T01:33:53Z BUILD_RC=0 POST_VERSION=136
```

| 项 | 值 |
|---|---|
| 构建返回码 | **`BUILD_RC=0`** |
| `.version` | 135 → **136**（`od -c` = `1 3 6 \n`） |
| 日志 | 155 行 / 10,406 B / `9587d0403c027190db63a7a216785c40c5243560111262e29c0cb182243bfc4e` |
| E3 对象编译 | 日志含 `CC net/netfilter/xt_connmark.o`、`xt_TCPMSS.o`、`xt_DSCP.o`、`xt_HL.o` 四条 |
| 链接/镜像 | 日志尾部含 `LD vmlinux.unstripped`、`OBJCOPY vmlinux`、`OBJCOPY arch/arm64/boot/Image`、`GZIP arch/arm64/boot/Image.gz` |
| 错误 | 无 `error:`；仅本树既有的 `missing MODULE_DESCRIPTION()` modpost 告警（与 #135 同类，非本波引入） |

### 4.2 版本与 banner 验证（含一处必须说明的 `strings` 假象）

- `cat $K/.version` → `136`。
- 任务书建议的 `strings $K/vmlinux | grep -m1 "Linux version"` 实际命中的是
  **`init/version.o` 中 weak 兜底串**：
  `Linux version 6.18.60 (…) # SMP `（无编号）。
  这**不是**启动 banner，也不代表回退到 #135。原因（`$K/init/Makefile` 第 32/41–62 行）：
  `version.o` 先用临时 `UTS_VERSION`（weak 定义）编译；链接前再由
  `version-timestamp.o` 用最终 `include/generated/utsversion.h`（强定义）覆盖。
- **真正的 `linux_banner` 符号内容（决定性证据）**：
  - `nm $K/vmlinux` → `linux_banner = 0xffffffc080a390c0`（`.data`）。
  - 按 ELF PT_LOAD（vaddr `0xffffffc080980000` → file offset `0x990000`）映射：
    file offset `0xa490c0`；读取该地址字节：
    `Linux version 6.18.60 (free@ubuntu) (aarch64-openwrt-linux-musl-gcc (OpenWrt GCC 14.4.0 toolchain-0336f60730) 14.4.0, GNU ld (GNU Binutils) 2.46.1) #136 SMP Tue Dec  1 09:33:43 CST 2026`
  - `strings $K/init/version-timestamp.o | grep "Linux version"` 输出同一 `#136 SMP Tue Dec  1 09:33:43 CST 2026` 行。
- 结论：**启动 banner 为 `#136`**；未做任何强制重生成/手工 hack（不需要）。

---

## 5. Gates G1–G5

### G1 — 产物尺寸/SHA-256 与 Module.symvers 对比 — **PASS**

| 产物 | #135 | #136 | #136 SHA-256 |
|---|---:|---:|---|
| `$K/arch/arm64/boot/Image.gz` | 16,776,538 (`a357219b…`) | **16,773,566** | **`ecd69dbd53c4f29d09bd72e6f8beca8aa434bd5213635174b62b8588225a8c0f`** |
| `$K/vmlinux` | 110,101,216 (`abcdcfa4…`) | **110,118,208** | **`3100f541e9a12821b09f438b46b5ad3f2b267b2d0b2b5d79b73ba6bbeb0d5508`** |
| `$K/.config` | 133,621 (`1e9aacd…`) | **133,599** | **`b6cf0635c2c0633516a702e26b9508041294434a5521ff9c70a0b9291f737c61`** |
| `$K/Module.symvers` | 543,731 (`2eeaac34…`) | **543,731** | **`2eeaac34098ca16e587da6a60f9b91784ede6e0b5da58d3e3df740452c515aac`** |
| `$K/System.map`（附） | — | 2,448,382 | `959d78e71276c543b7681ec0fd55570f8642a7c24602ae9933051e6b1ff1cc32` |
| `$K/arch/arm64/boot/Image`（附） | — | 40,611,848 | `2013e3021c4136f2e12d19e40dc7d82198df292e53116f4bd6a3d14df0b89a44` |

- **`Module.symvers` 与 #135 逐字节相同**（SHA-256 `2eeaac34…` 完全一致，无任何符号行变化）。
  推论：out-of-tree 模块对 #136 重建时应与 #135 产物**逐字节一致**（源码未变的模块）。
- `gzip -t Image.gz` rc=0；解压尺寸 40,611,848 B == `Image` 尺寸（镜像完整）。

### G2 — 回归：`mark_tg_reg` rev3 仍注册 — **PASS**

解码方法沿用 `$S/wp12c_build_notes.md` §1.4（脚本：
`$S/kernel/wp12d_decode_xt_regs.py`，4,298 B，`9d8f0957…`；完整输出：
`$S/kernel/wp12d_xt_regs_decode.txt`，1,841 B，`776a8f20…`）。

```text
SYMBOL mark_tg_reg addr=0xffffffc0825f21b0 size=0x200 entries=4
[0] name=MARK         rev=2 family=2(0x2) size=8 fn=0xffffffc080782bc0 <mark_tg>
[1] name=MARK         rev=3 family=2(0x2) size=12 fn=0xffffffc080782be4 <mark_tg3>
[2] name=MARK         rev=2 family=10(0xa) size=8 fn=0xffffffc080782bc0 <mark_tg>
[3] name=MARK         rev=3 family=10(0xa) size=12 fn=0xffffffc080782be4 <mark_tg3>
```

- 与 #135 解码结果逐项一致：4 项 = IPv4/IPv6 × (rev2 `mark_tg` size8, rev3 `mark_tg3` size12)，
  地址亦相同（符号地址 `0xffffffc0825f21b0`、`mark_tg3 0xffffffc080782be4`）。
- 结论：Queue Tree 依赖的 `MARK rev3 targetsize=12` 未回归。

### G3 — 新增/变化注册解码并与 E3 补丁、审计表交叉核对 — **PASS**

```text
SYMBOL connmark_tg_reg addr=0xffffffc0825f2430 size=0x300 entries=6
[0] name=CONNMARK     rev=1 family=2(0x2) size=16 fn=0xffffffc080783040 <connmark_tg>
[1] name=CONNMARK     rev=2 family=2(0x2) size=16 fn=0xffffffc080782fe8 <connmark_tg_v2>
[2] name=CONNMARK     rev=3 family=2(0x2) size=16 fn=0xffffffc080782fcc <connmark_tg_v3>
[3] name=CONNMARK     rev=1 family=10(0xa) size=16 fn=0xffffffc080783040 <connmark_tg>
[4] name=CONNMARK     rev=2 family=10(0xa) size=16 fn=0xffffffc080782fe8 <connmark_tg_v2>
[5] name=CONNMARK     rev=3 family=10(0xa) size=16 fn=0xffffffc080782fcc <connmark_tg_v3>
SYMBOL tcpmss_tg_reg addr=0xffffffc0825f3230 size=0x100 entries=2
[0] name=TCPMSS       rev=0 family=2(0x2) size=4 fn=0xffffffc080784760 <tcpmss_tg4>
[1] name=TCPMSS       rev=0 family=10(0xa) size=4 fn=0xffffffc080784660 <tcpmss_tg6>
SYMBOL dscp_tg_reg addr=0xffffffc0825f2e30 size=0x200 entries=4
[0] name=DSCP         rev=0 family=2(0x2) size=2 fn=0xffffffc080783c84 <dscp_tg>
[1] name=DSCP         rev=0 family=10(0xa) size=2 fn=0xffffffc080783d84 <dscp_tg6>
[2] name=TOS          rev=1 family=2(0x2) size=2 fn=0xffffffc080783e20 <tos_tg>
[3] name=TOS          rev=1 family=10(0xa) size=2 fn=0xffffffc080783be8 <tos_tg6>
SYMBOL hl_tg_reg addr=0xffffffc0825f3030 size=0x100 entries=2
[0] name=TTL          rev=0 family=2(0x2) size=3 fn=0xffffffc080784020 <ttl_tg>
[1] name=HL           rev=0 family=10(0xa) size=3 fn=0xffffffc080783f60 <hl_tg6>
```

交叉核对（预期来源：E3 补丁 `$S/xt_misc/wp12d_xtmisc_notes.md` §6.2 targetsize 对照；
7.26 官方注册表 `$S/wp12c_xtables_compat_rea.md` §3.1；缺口矩阵 §4.3）：

| 目标 | 7.26 官方（审计表） | E3 预期 | #136 解码 | 结论 |
|---|---|---|---|---|
| `CONNMARK` rev1（IPv4/IPv6） | 16 | 16（不变） | **16 / 16** | 一致 |
| `CONNMARK` rev2（IPv4/IPv6） | 16 | 16（不变） | **16 / 16** | 一致 |
| `CONNMARK` rev3（上游扩展，IPv4/IPv6） | 官方无 rev3 | 16（保持） | 16 / 16 | 保持上游扩展 |
| `TCPMSS` rev0（IPv4/IPv6） | 4 | **4**（原 2） | **4 / 4** | 一致（已生效） |
| `DSCP` rev0（IPv4/IPv6） | 2 | **2**（原未编译） | **2 / 2** | 一致（已内建） |
| `TOS` rev1（IPv4/IPv6） | 2 | 2（不变） | 2 / 2 | 一致 |
| `TTL` rev0（IPv4） | 3 | **3**（原未编译） | **3** | 一致（已内建） |
| `HL` rev0（IPv6） | 3 | **3**（原未编译） | **3** | 一致（已内建） |

- 与 E3 补丁和审计表逐项吻合；`DSCP`/`TTL`/`HL` 现为内建（config `=y`），
  `TCPMSS` targetsize 已由 2 提升为 4，均为 7.26 官方值。

### G4 — Crypto/WireGuard 模块集 — **PASS**

| 模块 | 大小 (B) | SHA-256 | 预期 | 结论 |
|---|---:|---|---|---|
| `$K/lib/crypto/libchacha20poly1305.ko` | 84,112 | `81d1902de502324b8d915658fac4c11d2da10834802711b55668a3795bee01a0` | 84,112 / `81d1902d…` | **一致** |
| `$K/lib/crypto/libcurve25519.ko` | 274,216 | `3dcb3525819962c8350604deb9341582a13e46375d26be352ab1378f5d6f105e` | 274,216 / `3dcb3525…` | **一致** |
| `$K/drivers/net/wireguard/wireguard.ko` | 1,035,880 | `615bdfe6f35272af8728cf736f36859e3464f0ccc824ca3528d935a3d5c6d25a` | — | 记录（供打包） |
| `$K/net/ipv6/ip6_udp_tunnel.ko` | 83,168 | `17e5a96bea5f1d5b1c0ffd803948dacb833f758a67ea8762ebccb06bd6f2f9a6` | — | 记录（供打包） |
| `$K/net/ipv4/udp_tunnel.ko` | 178,584 | `7c568b8b03e52af6dcdc1d4051786472c84678bb6941febdc6eb1ff22f13fbf7` | — | 记录（供打包） |

- 5 个模块 `modinfo -F vermagic` 均为 `6.18.60 SMP mod_unload aarch64`。
- 说明：这些 `.ko` 的 mtime 为 2026-11-30（#135 构建产物），本波 build 因无相关源码/config
  变化未重新链接（`Module.symvers` 逐字节相同，产物确定性一致）；其哈希与 #135 基线、
  WP12c initrd 打包值一致，可直接用于下一波 initrd。

### G5 — 最终 `.config` SHA-256 与完整 config diff — **PASS**

- 最终 `.config`：133,599 B，**`b6cf0635c2c0633516a702e26b9508041294434a5521ff9c70a0b9291f737c61`**。
- 完整 diff 见 §3.5（仅 `CONFIG_NETFILTER_XT_TARGET_DSCP`、`CONFIG_NETFILTER_XT_TARGET_HL`
  两行由 `# not set` → `=y`）；无其他语义变化。

---

## 6. 证据链（逐项来源）

1. **xt_misc S-1 对齐**：`$S/xt_misc/wp12d_xtmisc_notes.md` §5「S-1 豁免条目」（S1-A…S1-G），
   ABI 23/23 证据 §2/§4/§7.2；官方 `xt_misc.ko` `8bfbc86b…` vs /tmp 构建 `09d9b8a5…`。
   本波只应用其交付的完整替换补丁 `xt_misc_726_align.patch`（`d7141e48…`）。
2. **E3 REA 证据**：`$S/wp12c_xtables_compat_rea.md`
   - §2.2 net 目标请求表：`MARK rev3 size=0xc`、`CONNMARK rev1 size=0x10`、
     `TCPMSS size=4`、`DSCP size=2`、`TTL size=3`；
   - §3.1 7.26 官方注册表：`CONNMARK rev1/rev2 f0 size16`、`TCPMSS rev0 f2/f10 size4`、
     `DSCP rev0 f2/f10 size2`、`TTL rev0 f2 size3`、`HL rev0 f10 size3`；
   - §4.3 缺口矩阵（#134 时 `DSCP`/`TTL`/`HL` MISS、`TCPMSS` SEM）；
   - §7.2 passthrough 语义与 targetsize 建议。
   `$S/xt_misc/wp12d_xtmisc_notes.md` §6.1（逐文件厂商 patch hunk）/§6.2（targetsize 前后对照）。
3. **vmlinux 注册解码方法**：`$S/wp12c_build_notes.md` §1.4（`struct xt_target` 0x80 B/项，
   name@0x10、revision@0x2d、target@0x30、targetsize@0x68、family@0x7a）；
   本波以 `$S/kernel/wp12d_decode_xt_regs.py` 原样复用，解码地址与 #135 可对照。

---

## 7. 本波添加到 staging 的文件与哈希

目录：`$S/kernel/`。所有文件均为本波新增；未修改既有文件/既有 `SHA256SUMS`。

| 文件 | 大小 (B) | SHA-256 |
|---|---:|---|
| `dotconfig_wp135_backup` | 133,621 | `1e9aacd79ca298ef3b4fdb3c3e7cd2265fa140cfb3bbd18441d43d57d834f800` |
| `wp12d_k136_config.diff` | 712 | `4f2bf77689d4cf895cdb8a02f4df2d7ce4af038e8095b7149f51b5a7a75dc00f` |
| `build_k136.log` | 10,406 | `9587d0403c027190db63a7a216785c40c5243560111262e29c0cb182243bfc4e` |
| `wp12d_decode_xt_regs.py` | 4,298 | `9d8f09576eb18fe71df77b86d1a16656aa10f1b22f554b997655728efc1ebd0b` |
| `wp12d_xt_regs_decode.txt` | 1,841 | `776a8f208ac6418e30880163e95f6f88563f301fe54bd79f30821402e49fa1d4` |
| `wp12d_k136_build_notes.md` | 本文件 | 见 `SHA256SUMS.wp12d_k136`（自包含不可行，由校验和文件覆盖） |
| `SHA256SUMS.wp12d_k136` | — | 覆盖上表除自身外全部文件；校验方式见 §9 |

---

## 8. 回滚指令

两个补丁均可 `patch -R` 回退；`.config` 有 #135 备份。建议按序执行：

```bash
# 0) 先做回退 dry-run（可选）
cd $K && patch -p1 -R --dry-run < $S/kernel/E3-xtables-passthrough-726.patch
cd $W && patch -p1 -R --dry-run < $S/xt_misc/xt_misc_726_align.patch

# 1) 回退 E3（$K，9 个文件）
cd $K && patch -p1 -R < $S/kernel/E3-xtables-passthrough-726.patch

# 2) 回退 xt_misc 7.26 对齐（$W，1 个文件）
cd $W && patch -p1 -R < $S/xt_misc/xt_misc_726_align.patch

# 3) 恢复 #135 .config（133,621 B / 1e9aacd…）
cp $S/kernel/dotconfig_wp135_backup $K/.config

# 4) （可选）仅当希望下一次构建仍编号 #136 时，恢复 .version
printf '135\n' > $K/.version
```

- 回滚不会自动删除已生成的 `Image.gz`/`vmlinux`/`.ko`；**必须重新构建**才会得到回退后的产物。
- 若不执行第 4 步，下一次构建编号为 `#137`；执行第 4 步则为 `#136`（内容为回退后的源码/配置）。
- 回滚后可对照 #135 基线哈希：`Image.gz a357219b…`、`vmlinux abcdcfa4…`、
  `.config 1e9aacd…`、`Module.symvers 2eeaac34…`（需完整重建并确认构建确定性）。
- 本波已实测两个补丁的 `patch -p1 -R --dry-run`：E3 为 9 文件全部 `checking file`
  （rc=0），xt_misc 为 1 文件（rc=0）；回滚路径有效。

---

## 9. 自校验（本波实际执行）

- 本文件报告的所有 SHA-256 均在服务器以 `sha256sum` 重新计算（2026-12-01 09:33–09:36 CST），
  并与任务书给定基线逐字符比对：两个 patch、`xt_misc_726.c`、`Image.gz`、`vmlinux`、
  `.config`、`Module.symvers`、`libchacha20poly1305.ko`、`libcurve25519.ko` 全部一致。
- 生成 `SHA256SUMS.wp12d_k136` 后，在 `$S/kernel` 执行
  `sha256sum -c SHA256SUMS.wp12d_k136`；最终结果：**全部 OK（6/6）**。
- 说明：本笔记自身无法包含自身哈希，只能由 `SHA256SUMS.wp12d_k136` 覆盖，并由上述
  `sha256sum -c` 验证；`SHA256SUMS.wp12d_k136` 按约定不包含自身。

---

## 10. 后续波次注意事项

1. **17 个 out-of-tree 模块**应以 #136 的 `Module.symvers`（与 #135 逐字节相同）重建；
   除 `xt_misc`（源已变化，预期新 .ko 为 7.26 对齐版）外，其余模块预期与 #135 逐字节一致；
   若出现差异需排查构建环境，不要静默接受。
2. **initrd 打包**：加入 `$K/lib/crypto/libchacha20poly1305.ko`（84,112 / `81d1902d…`）与
   `$K/lib/crypto/libcurve25519.ko`（274,216 / `3dcb3525…`），替换新的 `xt_misc.ko`；
   FIT `fdt load` 建议移至 `0x8fc00000`（`wp12c.itb` 余量仅 473,261 B）。
3. **板上验证**（下一波有板权限的 agent）：`#136` banner、`MARK rev=3 size=48` 回归、
   `xt_misc` 23/23 注册与 `SET_REPLACE` 不再 `-ENOENT`、`CONNMARK/TCPMSS/DSCP/TTL/HL`
   兼容尺寸、WireGuard 5 模块自动 Live、`IT-QOS-01`/`IT-FW-01`/`IT-BR-01/02` 回归。
4. **不要加载** 5.6.3 厂商 `xt_mark.ko`（vermagic 不匹配，会与内建 MARK 重名）。
5. **banner 判据**：以 `linux_banner` 符号内容或 `init/version-timestamp.o` 为准；
   `strings vmlinux | grep -m1 "Linux version"` 会先命中 `init/version.o` 的 weak 兜底串
   （`# SMP`，无编号），不能据此判定版本。
6. 本波未做任何板卡、git、TFTP、out-of-tree 构建动作；`$W/en7581_fp` 未被读取或修改。
