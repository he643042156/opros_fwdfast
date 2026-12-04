# WP12c 构建与集成笔记：内核 #135 + cls_fw C3v2 + 全模块重建 + wp12c.itb

- 子代理：Subagent 4A
- 日期：2026-11-30（UTC）
- 构建机：ax3lab（ubuntu）
- 规范依据：`$S/wp12c_xtables_compat_rea.md` §3.1/§3.4/§7.1/§7.2；`$S/wp12c_a1_rea_diagnosis.md`
- 路径缩写：`$R=/home/free/xg-040g-md/fwdfast_rea`，`$K=$R/ros-kernel/linux-6.18.60-realdev`，`$W=$R/work/fwdfast_kmod`，`$S=$W/realdevice_merge/staging/wp12`，`$T=/home/free/xg-040g-md/src/ponwrt/staging_dir/toolchain-aarch64_cortex-a53_gcc-14.4.0_musl`
- 纪律：未接触板卡 192.168.50.136 / 串口 / relay / `.lock`（4B 持有锁）；未 `git commit`/`git push`（R-09）；未覆盖 `/srv/tftp/m22.itb`、`/srv/tftp/xg-md/xg-md-fwdfast-p0-wp11d.itb`、`/srv/tftp/xg-md/xg-md-fwdfast-p0-wp12b.itb`（哈希见 §6）。

---

## 0. 结论速览

| 项 | 状态 | 关键结果 |
|---|---|---|
| E2 内核补丁 | 完成 | `$S/kernel/E2-xt-mark-rev3.patch`，sha256 `3cbf104d…8534621`；仅改 `net/netfilter/xt_mark.c`，新增 rev3 结构/函数与 IPv4/IPv6 注册项 |
| 内核 #135 | 完成 | `Linux version 6.18.60 … #135 SMP Mon Nov 30 12:48:04 UTC 2026`；`mark_tg_reg` 4 项 = IPv4/IPv6 各 rev2(size8,mark_tg) + rev3(size12,mark_tg3) |
| cls_fw C3v2 | 完成 | `cls_fw.c` sha256 **恰好等于** `9fba2861714b9339a2416e651d4ba0a9b2c03aaebc4bd44ec2d3ffc3d38f3ee1`；`cls_fw.ko` = `c6b9e53b…` |
| 17 个模块重建 | 完成 | `build_all.sh` 17/17 `rc=0`；`verify.sh` 17/17 `rc=0`，`overall: PASS` |
| initrd wp12c | 完成 | `initrd-fp-p0-wp12c.cpio`，108,553,248 B，sha256 `f7987f16…941436d`；tc 已注入 `/usr/sbin/tc` 与 `/sbin/tc`（0755） |
| ITS / ITB | 完成 | `xg-md-fwdfast-p0-wp12c.its` sha256 `c859616b…b85d10c`；`/srv/tftp/xg-md/xg-md-fwdfast-p0-wp12c.itb` 125,355,859 B，sha256 `35d00cd3…192685cb` |
| FIT 6 区间重叠核验 | **PASS** | 6 对区间全部严格不相交；最紧余量 = FIT 源末端→fdt load = **473,261 B (0x738AD)** |
| 受保护文件 | 未改动 | m22/wp11d/wp12b 哈希与构建前一致（§6） |

---

## 1. 内核补丁 E2-xt-mark-rev3 与 #135 构建

### 1.1 补丁内容（仅 `net/netfilter/xt_mark.c`，纯增量）

- 保留 `mark_tg`（rev2，`sizeof(struct xt_mark_tginfo2)`=8）与 `mark_mt`（rev1，size 12）**逐字节不动**。
- 新增（7.26 官方 `xt_mark.ko` 证据：`.data+0x080` = `MARK rev3 f0 size12`，`mark_tg3` 位于 `.text+0x340`；REA 伪代码 `0x100340.c`）：

```c
struct xt_mark_tginfo3 {
	__u32 mark, mask;
	__u8 passthrough;
};

static unsigned int
mark_tg3(struct sk_buff *skb, const struct xt_action_param *par)
{
	const struct xt_mark_tginfo3 *info = par->targinfo;

	skb->mark = (skb->mark & ~info->mask) ^ info->mark;
	return info->passthrough ? XT_CONTINUE : NF_ACCEPT;
}
```

- `mark_tg_reg[]` 在 `NFPROTO_IPV4` 与 `NFPROTO_IPV6` 两个 rev2 项之后各追加一个 `.revision = 3, .target = mark_tg3, .targetsize = sizeof(struct xt_mark_tginfo3)` 项（IPv6 项仍位于 `#if IS_ENABLED(CONFIG_IP6_NF_IPTABLES)` 内；`.config` 中该符号 `=y`）。
- 未新增 ARP rev3：`.config` 中 `# CONFIG_IP_NF_ARPTABLES is not set`，原 ARP rev2 项本来就不编译；RouterOS net 的 mangle 只用 IPv4/IPv6。未改动 `xt_connmark.c`/`xt_TCPMSS.c`（保持 E2 只动 `xt_mark.c`，零回归风险）。
- 未改任何 UAPI 头、未改任何既有结构体尺寸、未改其他 target 的 `targetsize`。

### 1.2 补丁文件

| 文件 | sha256 |
|---|---|
| `$S/kernel/E2-xt-mark-rev3.patch` | `3cbf104d77e4d447ce64d0d300f1ca589e9421cea952b5820bb4631458534621` |
| `$K/net/netfilter/xt_mark.c`（打补丁后） | `0e2c9447887ce93d470f9703689f3df18931b34b3c4c34ee8b20df45bbb8d957` |
| 原始 `xt_mark.c`（构建前备份） | `6f17c463f36bc716892671f1143e1a689d24f6086118cac6add4f7a898b53f07` |

补丁已在 `/tmp/wp12c_patchcheck/` 的原始副本上用 `patch -p1` 重建，`cmp` 与工作树一致（PATCH_CHECK_OK）。

### 1.3 构建命令与版本

```bash
export PATH=$T/bin:$PATH STAGING_DIR=$T
cd $K && make ARCH=arm64 CROSS_COMPILE=$T/bin/aarch64-openwrt-linux-musl- -j12 Image.gz modules
```

- 构建日志尾部：`BUILD_RC=0`（完整日志尾部存于 `$S/evidence/wp12c_kernel_build_tail.txt`）。
- `scripts/build-version` 自动把 `$K/.version` 从 `134` 递增为 `135`；构建后再次执行 17 个外部模块构建，`.version` 保持 `135`（模块构建不触发 utsversion 目标）。
- 版本字符串（`strings init/version-timestamp.o`）：
  `Linux version 6.18.60 (free@ubuntu) (aarch64-openwrt-linux-musl-gcc (OpenWrt GCC 14.4.0 toolchain-0336f60730) 14.4.0, GNU ld (GNU Binutils) 2.46.1) #135 SMP Mon Nov 30 12:48:04 UTC 2026`
- `gzip -t` 通过；`Image.gz` 解压尺寸 = `Image` 尺寸 = **40,609,800 B**。

### 1.4 vmlinux 中 `mark_tg_reg` 解码（已证实）

- `nm $K/vmlinux`：`mark_tg_reg = 0xffffffc0825f21b0`（数据，`.data..read_mostly`），`mark_tg3 = 0xffffffc080782be4`（text）。
- 按 ELF PT_LOAD 映射到文件偏移 `0x26021b0`，按 `struct xt_target` 0x80 B/项解析（name@0x10, revision@0x2d, target@0x30, targetsize@0x68, family@0x7a）：

| # | name | rev | family | targetsize | target 指针 | 符号 |
|---|---|---|---|---|---|---|
| 0 | MARK | 2 | 2 (NFPROTO_IPV4) | 8 | `0xffffffc080782bc0` | `mark_tg` |
| 1 | MARK | **3** | 2 (NFPROTO_IPV4) | **12** | `0xffffffc080782be4` | **`mark_tg3`** |
| 2 | MARK | 2 | 10 (NFPROTO_IPV6) | 8 | `0xffffffc080782bc0` | `mark_tg` |
| 3 | MARK | **3** | 10 (NFPROTO_IPV6) | **12** | `0xffffffc080782be4` | **`mark_tg3`** |

即 `xt_request_find_target(NFPROTO_IPV4/IPV6, "MARK", 3)` 均可命中，`XT_ALIGN(12)=16` 与 compat 数据区 16 相等（REA §5.2/§5.3）。

### 1.5 内核构建产物哈希

| 产物 | sha256 | 备注 |
|---|---|---|
| `$K/.config` | `1e9aacd79ca298ef3b4fdb3c3e7cd2265fa140cfb3bbd18441d43d57d834f800` | 未改动（与 wp12 基线一致） |
| `$K/vmlinux` | `abcdcfa4def6e384246a4cec8b05bbd8553d4275f24c32504cb7652ac6d1279d` | 带符号 |
| `$K/arch/arm64/boot/Image.gz` | `a357219b490cf49dd704ec00f8358b9916dfe5216664e5e3da191b2e0cf21aed` | 16,776,538 B |
| `$K/arch/arm64/boot/Image` | `240ef2a54257da01f8cf7ede10815345f07177915b6d447f67d894525f24b6ab` | 40,609,800 B |
| `$K/System.map` | `c888349e78b0bcaccb68a8ca14b8070841b2eaa3a5621fdd4e31a90deb08fba8` | |
| `$K/Module.symvers` | `2eeaac34098ca16e587da6a60f9b91784ede6e0b5da58d3e3df740452c515aac` | **与 #134 逐字节相同**（构建前 = 构建后） |
| `$K/net/netfilter/xt_mark.o` | `fba349424d037713be4124b54e82a8126cab33048b214880e2de9c00bd6aa48e` | 新编译 |

**推论**：`#134 → #135` 仅 `xt_mark.c` 变化，`Module.symvers` 完全不变（无导出符号/CRC 变化），且未改任何头文件/结构体布局；因此 out-of-tree 的 `sch_rate`、`portinfo`、`roscompat`、`air_en8811h`、`sch_htb`、`pon-k6` 全部**无需重建**。其 vermagic 均为 `6.18.60 SMP mod_unload aarch64`（不含 `#135`），已逐一 `modinfo` 核对。

---

## 2. cls_fw C3v2 与 17 模块全量重建

### 2.1 C3v2 补丁

- 应用：`cd $W && patch -p1 < $S/cls_fw/cls_fw_c3_to_v2.patch`（`--dry-run` 先通过）。
- `$W/cls_fw/cls_fw.c` 打补丁前 sha256：`2571efbb6c4a4d3b00640b37f56e053973d3378a6beb69a8da2b6e9d851b17cc`
- `$W/cls_fw/cls_fw.c` 打补丁后 sha256：**`9fba2861714b9339a2416e651d4ba0a9b2c03aaebc4bd44ec2d3ffc3d38f3ee1`（与任务给定值逐字符一致）**
- 补丁要点（与官方 7.26 对齐）：`fw_hash` 改为 `(h ^ h>>9 ^ h>>18 ^ h>>27) & 511`；`fw_change` 删除“无 opt 成功/无 handle 用 classid”的 5.6 兼容分支，改为 `!opt → -EINVAL`、`!tb[TCA_FW_CLASSID] → -EINVAL`、原样保存 `tcm_handle`；`fw_walk` 不再合成 root 节点；`fw_dump` 保持 `fh==NULL` 直接返回。

### 2.2 构建与验证

```bash
KDIR=$K WORK=$W TOOLCHAIN=$T $W/build_all.sh
KDIR=$K WORK=$W TOOLCHAIN=$T $W/verify.sh /tmp/wp12c_verify.txt
```

- `build_all.sh`：17/17 模块 `rc=0`（详见 `$S/evidence/wp12c_build_all.log`，sha256 `9c1ce677cb7ff16aebbc1afbcd803f6ad916742a440e74a994c6e73b7696f630`）。
- `verify.sh`：17/17 `build rc=0`，`overall: PASS`（`$S/evidence/wp12c_verify.txt`，sha256 `ae62767c57db2ad939ae12dac096ee4f3dcec1273aad67d684f261a2a6077670`）。
- 内核 `#135` 的 `Module.symvers` 与 #134 相同，因此本轮模块的符号解析与 wp12a 一致。

### 2.3 17 个模块产物

| 模块 | .ko 大小 (B) | sha256 |
|---|---|---|
| packet_hook | 1,311,000 | `edc61bbab8e466aac326da3ba2e944073bc3d7d3e857b244971ba89d3be09099` |
| mpls_fp | 78,256 | `6959693919b7dd950b2142c6edee596a5e91ab1aa58f2f831d4dca192755a858` |
| cls_linear | 132,080 | `3e9a0b869f4c2cb08dc2bb604d442a5808360a0cbdf894dc9be938a87517c68b` |
| **cls_fw (C3v2)** | **117,088** | **`c6b9e53bd97fdc38f0b1d34b8135472bcc4f372eedb84b2e9a974a2ea2fa9cb9`** |
| pppoefp | 71,776 | `b1b99cc736133707340937413c69e54d0729bdd3f779788804f255dd45e9f1b0` |
| xt_misc | 104,832 | `c67aa37d20222eed8e7ba0f8e0ad0d1e06efd79ef8709b4cc9f9bff19c0464f6` |
| l2tp | 377,008 | `7df17ea3753c1a9e781f67ec9a793fcf61a4aa056ed40289b3e8222392d47ccf` |
| vxlan2 | 626,136 | `d2ff893fbd36e954702ac29fab28935519057c3c67003d46d446c4f106a77d93` |
| unicl | 553,088 | `62aa35de218cc08a9b34577bd0326fcf759b9efc790b97ee2a1ccc24ca4ce47c` |
| phy_helper | 743,824 | `c4aa9dd7c9151ac6b05e94cdb2c48a968163c1a35e808d9d6c8ffa229ba50115` |
| switch | 557,792 | `92681cf805fd20a0f7e494df6da6941b7a138dbd3c3e6fb728680cb48109bd9d` |
| traffic_gen | 225,232 | `275df9a20d894360daae0739d898c10968e9551e75e0c9a5db16cfd118a5c6e5` |
| dot1x | 94,840 | `64b8627c9742bf942091c289f454bfcc390e6a737bfc4cfa193dfd7bb400fd3a` |
| romon | 73,344 | `5944e4b8d343c0feb4c213da76231fa20819d729c068afaa6ccfb98603adba54` |
| alder_eth | 1,388,848 | `eb368e09a2957a4a1c3212044b68420fc5ba4bfa982689b3d6136a36c88ef76d` |
| en7581_fp | 1,179,840 | `10bdb7e46c691b5d5534a8438978166eeca0bbbefe4093742f3c460a99ba4b14` |
| imq | 103,696 | `3022f0320856f2798937d21d7c9d48f4660f6fb94899c00f76b9111158732d87` |

### 2.4 复用/支持模块（未重建，依据 §1.5）

| 模块 | sha256 | vermagic |
|---|---|---|
| sch_rate | `c8914178c2617e08f6ac3cc525d4df464b187e84c10cbf39c609ef09327db698` | 6.18.60 SMP mod_unload aarch64 |
| portinfo_eth5 | `ab272b88de3cedd361e147b7cf2e80b94c66ee0ba6752b79cdf2d03e2e9bcdeb` | 同上 |
| roscompat | `6084135c74d14e3f3ab526272b2f6f11ac145a91b012fceef427c3cf753091d3` | 同上 |
| air_en8811h | `2ea74247bd9f8ca94e9858da70412ad38212b1d1fd51a7b6ad7853d7c6b5d579` | 同上 |
| sch_htb | `7481c3fe3b8d3c4913ac7673f596d98e8ad538da95c189a8f9b059aac843bf32` | 同上 |
| PON/trex 全套 | 见 wp12c manifest；initrd 替换审计显示**全部与 wp12a 逐字节相同**（`unchanged=true`） | 同上 |

`roscompat`/`air_en8811h`/`sch_htb` 由 `make … modules` 树内构建覆盖，但内容哈希与 wp12a 基线一致（roscompat、air 与 `SHA256SUMS.wp12` 值相同）。

---

## 3. initrd-fp-p0-wp12c.cpio

### 3.1 构建方式

- 基准：`/home/free/xg-ros/build/initrd-fp-p0-wp12a.cpio`，sha256 `b0825acb87a3a071ed180bfdcd14fc928baa66e7843a27a37100e2b616d3868d`（脚本内硬校验，不匹配即退出）。
- 脚本：`$S/evidence/wp12c_patch_initrd.py`，sha256 `301711b4a25f7f32babd9a3e93e0293d71c85a0af5815b93da833ce1fc3270b6`（基于 `wp12_patch_initrd.py` 的 newc 逐字节重打包模式，保留原顺序/模式/mtime/uid/gid）。
- 输出：`/home/free/xg-ros/build/initrd-fp-p0-wp12c.cpio`
  - 大小 **108,553,248 B**（基准 106,299,208 B，+2,254,040 B）
  - sha256 **`f7987f160d87862ce5e3079c4cbc103f591924f530b20df6ddc525b6d941436d`**
  - 条目数 1,547 → 1,550（新增 `/sbin` 目录 + 2 个 tc 入口；3 个 cls_linear 路径为替换）
- manifest：`/home/free/xg-ros/build/wp12c/initrd-wp12c-manifest.json`，sha256 `36e397067d9fd916740f57e5c10c9c38673063038aa2970d99c4b4032852a68c`
  - 统计：`.ko` 条目 461；跳过 5.6.3 厂商模块 295；替换 6.18.60 模块 166；新增 5 项（EXTRAS 记录，其中 2 个 tc + 1 个 `sbin/` 目录真正新增）。

### 3.2 替换审计（关键结论）

- 166 个 6.18.60 `.ko` 替换中：**仅 2 个内容发生变化**，即两份 6.18.60 `cls_fw.ko`：
  - `ros/cls_fw.ko`：`c911e262b7d6b9ec… → c6b9e53bd97fdc38…`（117,088 B）
  - `ros/lib/modules/6.18.60/net/sched/cls_fw.ko`：同上
  - 其余 164 个 6.18.60 `.ko` 与 wp12a 逐字节相同（15 个非 cls_fw 的 `$W` 模块重建结果与 wp12a 完全一致；`sch_rate`/`portinfo`/PON/stock 均未变）。
  - `alder_eth` 仅构建（rc=0），按既有约定不装入 initrd（IPQ9574 参考构建，wp12a/wp12b 同）；cpio 中仅保留其 5.6.3 厂商副本且未改动。
- 基准 cpio 中不存在非 `ros/` 前缀的 `lib/modules/6.18.60/net/sched/cls_fw.ko`，也不存在 `ros/lib/modules/6.18.60/kernel/net/sched/cls_fw.ko`；实际存在的 6.18.60 cls_fw 入口就是上述 2 条，均已更新。5.6.3 厂商 `ros/lib/modules/5.6.3/kernel/net/sched/cls_fw.ko` **按设计保持不动**。
- 295 个 `lib/modules/5.6.3/**` 厂商模块全部原样保留（包括厂商 `xt_mark.ko`；6.18.60 树内无 `xt_mark.ko`，因为 `xt_mark.c` 内建进 vmlinux）。
- 非 `.ko` 条目 0 个变化（脚本逐条比较 data+mode）；`parse→emit` 重打包与输出文件逐字节相同（re-emit identical = True）。

### 3.3 tc 注入

- 源：`$S/evidence/tc_aarch64`（ELF 64-bit LSB, ARM aarch64, statically linked, stripped），大小 1,127,336 B，sha256 `5d74b6f24d9c619211c18d61d467aef0f4847d828f279ccc3285671c3d99c266`（脚本内硬校验）。
- 注入位置（均无同名旧条目；`/option/bin` 是 busybox 符号链接场，无 `tc` applet，不冲突）：
  - `/usr/sbin/tc`：mode `0100755`，1127336 B
  - `/sbin/tc`：mode `0100755`，1127336 B（新建 `/sbin` 目录 mode `040755`）
- 两条目的 payload sha256 均等于 `5d74b6f2…99c266`。

---

## 4. ITS 与 FIT 镜像

### 4.1 ITS

- 文件：`/home/free/xg-ros/build/xg-md-fwdfast-p0-wp12c.its`，sha256 `c859616b48e04c114d44a6d9fe4808cd3d711e381a0f42a4b9c028670b85d10c`
- 内容（与 wp12b.its 同构，仅换 description/内核/ramdisk）：
  - kernel：`$K/arch/arm64/boot/Image.gz`（#135），load/entry `0x82000000`，gzip
  - fdt：`/srv/tftp/xg-md/xg-md-fp-p0-wp9dbg.dtb`，load `0x8F800000`
  - ramdisk：`/home/free/xg-ros/build/initrd-fp-p0-wp12c.cpio`，load `0x90000000`
- 构建：`mkimage -f <its> /srv/tftp/xg-md/xg-md-fwdfast-p0-wp12c.itb`（mkimage 2025.10），`MKIMAGE_RC=0`。

### 4.2 ITB

- 文件：`/srv/tftp/xg-md/xg-md-fwdfast-p0-wp12c.itb`
- 大小 **125,355,859 B = 0x778C753**
- sha256 **`35d00cd3f7f9d49664cb40ceb878d46b333df3fb60c4e4c16c0d9c43192685cb`**

### 4.3 FIT 成员（`fit_member_hashes.py` 解码，已与源文件逐一比对一致）

| 成员 | 大小 (B) | sha256 | load | entry | 类型/压缩 |
|---|---|---|---|---|---|
| kernel | 16,776,538 | `a357219b490cf49dd704ec00f8358b9916dfe5216664e5e3da191b2e0cf21aed` | 0x82000000 | 0x82000000 | kernel/gzip |
| fdt | 24,281 | `61c47d1d795671114a56c814cfc4c75f46567ffdaf395da9b7b7a4232caa60e2` | 0x8F800000 | n/a | flat_dt/none |
| ramdisk | 108,553,248 | `f7987f160d87862ce5e3079c4cbc103f591924f530b20df6ddc525b6d941436d` | 0x90000000 | n/a | ramdisk/none |

与 wp12b 成员对比：fdt **MATCH**；kernel **DIFF**（#134→#135，预期）；ramdisk **DIFF**（C3v2 + tc，预期）。证据：`$S/evidence/wp12c_member_hashes.txt`。

---

## 5. FIT 地址重叠强制核验（Hard Lesson #1）

区间定义（半开 `[start, end)`，DRAM `[0x80000000, 0xA0000000)` 512 MiB）：

| 区域 | start | end(excl) | end-1 | size (B) |
|---|---|---|---|---|
| FIT src（`0x88000000 + itb`） | 0x88000000 | **0x8F78C753** | 0x8F78C752 | 125,355,859 |
| kernel dest（`0x82000000 + 未压缩 Image`） | 0x82000000 | 0x846BA808 | 0x846BA807 | 40,609,800 |
| fdt dest | 0x8F800000 | 0x8F805ED9 | 0x8F805ED8 | 24,281 |
| ramdisk dest | 0x90000000 | 0x96786420 | 0x9678641F | 108,553,248 |

6 对区间相交矩阵（全部严格不相交）：

| 对 | 结果 |
|---|---|
| FIT src vs kernel | **OK** |
| FIT src vs fdt | **OK** |
| FIT src vs ramdisk | **OK** |
| kernel vs fdt | **OK** |
| kernel vs ramdisk | **OK** |
| fdt vs ramdisk | **OK** |

关键余量：

| 边界 | 余量 |
|---|---|
| **FIT 源末端 → fdt load** | **473,261 B = 0x000738AD** |
| fdt 末端 → ramdisk load | 8,364,327 B = 0x007FA127 |
| ramdisk 末端 → DRAM 顶 | 159,882,208 B = 0x09879BE0 |
| kernel 末端 → FIT 源起点 | 60,053,496 B = 0x039457F8 |
| （补充）gzip kernel 成员末端 `0x82FFFD5A` → FIT 源起点 | 83,886,758 B = 0x050002A6 |

- **RESULT: PASS**（`$S/evidence/wp12c_layout_check.txt`，sha256 `29b30f11f5fa4486908096d823805505e4c187b817379119c9977178c5807fbd`；脚本 `wp12c_layout_check.py` sha256 `4223df60c29d9f886fbd6f3ab5cbccddad98a1688537ed61de2112a96e5e9718`）。
- 说明：wp12b 的 FIT 源末端→fdt 余量为 2,727,573 B；wp12c 因 initrd 增加 tc（2×1,127,336 B）等增大到 125,355,859 B，余量降为 **473,261 B（约 462 KiB）**，但 6 个区间仍严格不相交。若上板 U-Boot 对 FIT 源区有额外占用/对齐导致异常，备选方案是把 ITS 的 fdt load 改为 `0x8FC00000` 重出 itb（本波按任务规格保留 `0x8F800000`）。

---

## 6. 受保护文件核验（构建前/后一致）

| 文件 | sha256 |
|---|---|
| `/srv/tftp/m22.itb` | `a7e1c6172689252bac7a760fca24beda87fb88b495367038d2bb0ad8dceea3aa` |
| `/srv/tftp/xg-md/xg-md-fwdfast-p0-wp11d.itb` | `0e1cf3a411c3ba14b2249429d77b87c803f63f4e057b64615eca719dce36d428` |
| `/srv/tftp/xg-md/xg-md-fwdfast-p0-wp12b.itb` | `9aa6a8aada7547a53f39c604d8208c80d0d5f508cefb3d7eccf2ba80dc78a66e` |

（wp12b 的哈希与 `wp12b_artifacts.txt` 记录一致，未被覆盖。）

---

## 7. 证据文件清单

| 文件 | sha256 |
|---|---|
| `$S/kernel/E2-xt-mark-rev3.patch` | `3cbf104d77e4d447ce64d0d300f1ca589e9421cea952b5820bb4631458534621` |
| `$S/evidence/wp12c_patch_initrd.py` | `301711b4a25f7f32babd9a3e93e0293d71c85a0af5815b93da833ce1fc3270b6` |
| `$S/evidence/wp12c_layout_check.py` | `4223df60c29d9f886fbd6f3ab5cbccddad98a1688537ed61de2112a96e5e9718` |
| `$S/evidence/wp12c_layout_check.txt` | `29b30f11f5fa4486908096d823805505e4c187b817379119c9977178c5807fbd` |
| `$S/evidence/wp12c_member_hashes.txt` | 见运行输出（fdt/kernel/ramdisk 成员哈希） |
| `$S/evidence/wp12c_verify.txt` | `ae62767c57db2ad939ae12dac096ee4f3dcec1273aad67d684f261a2a6077670` |
| `$S/evidence/wp12c_build_all.log` | `9c1ce677cb7ff16aebbc1afbcd803f6ad916742a440e74a994c6e73b7696f630` |
| `$S/evidence/wp12c_prebuild_hashes.txt` | `4914bf842acb8590abc550d640c07c545667d23a1945215315a60e0ccb6888e4` |
| `$S/evidence/wp12c_kernel_build_tail.txt` | `a82b86f915e409681eff0ecb3491c85174e601abfeb8f52797a03c22db5e0a2b` |
| `/home/free/xg-ros/build/wp12c/initrd-wp12c-manifest.json` | `36e397067d9fd916740f57e5c10c9c38673063038aa2970d99c4b4032852a68c` |

---

## 8. 给 4B / 后续波次的注意事项

1. **本波只补 MARK rev3**（IPv4/IPv6，内建 vmlinux）。REA §7.2 列出的其余 passthrough 语义（`CONNMARK rev1` 第 13 字节、`TCPMSS rev0` 第 2 字节、`DSCP rev0`、`TTL/HL rev0`）**未在本波修改**；`xt_connmark.c`/`xt_TCPMSS.c` 保持原样，`DSCP`/`HL` 目标仍未编译。若后续 CLI 用例依赖它们，需要单独一波。
2. initrd 内仍保留 5.6.3 厂商 `xt_mark.ko`（rev2+rev3）；其 vermagic 与 6.18.60 不匹配，`libumsg.so insmod` 会失败，**不要尝试加载**；rev3 由 #135 内建 target 提供。
3. FIT 源区与 fdt 的余量仅 473,261 B（见 §5）。上板若出现 FDT 读取异常/加载失败，优先怀疑该边界，备选 fdt load `0x8FC00000`。
4. 已确认 `#134 → #135` 的 `Module.symvers` 逐字节相同，out-of-tree 模块复用有据；若后续再改内核导出符号/头文件，必须重出 sch_rate/portinfo/pon-k6。
5. 未做任何板上动作；`wp12c.itb` 等待 4B 按其锁与 R-06 纪律上板验证（重点：`-j MARK` 规则可安装、Queue Tree/cls_fw 计数器增长、tc 可在 compat shell 中直接执行）。
