# kernel/ — 内核树补丁（PONWRT build_dir 内核 → 6.18.60 realdev #140）

## 1. 文件清单

| 文件 | 说明 |
|---|---|
| `patches/0001-xg040g-md-realdev-vs-ponwrt.patch` | 主补丁：PONWRT 侧内核源码 → `$K` 的完整源码 delta（116 个文件） |
| `patches/0001-files.txt` | 主补丁逐文件清单（A/M/D） |
| `patches/0001-dryrun-ponwrt-builddir.log` | 对 PONWRT 侧参考树的 `patch --dry-run` 记录（rc=0） |
| `patches/rsync-raw-delta-list.txt` | 生成前的 rsync 校验和差异原始清单（含构建产物行，供审计） |
| `patches/wp12c19r_bond_enslave_align.patch` | **build-time** 补丁：`bond_enslave` IFF_UP 行为对齐官方 5.6.3；**不在内核树内**，仅在构建 patched `bonding.ko` 时应用 |
| `config/xg-040g-md-realdev.config` | `$K` 的有效 `.config`（`sha256 7c5050306fa792d1ba1e61dc566f210c104f33a8ad6feae6d527977f2613da98`） |
| `dts/en7581-xg-040g-md-fp.dts` | 板级 DTS（主补丁新增） |
| `dts/en7581.dtsi` / `dts/Makefile.airoha` | airoha DTS 公共文件与 Makefile 快照 |
| `bridge2-source/` | bridge2 源码参考树（用于对照 `net/bridge/` 集成；构建以内核补丁为准） |

## 2. 主补丁

### 2.1 生成方法（真实 diff，非手工拼装）

对两棵树做校验和级对比（排除构建产物）：

```
rsync -rcn --delete --out-format="%i %n" \
  --exclude-from=<artifact-excludes> \
  <PONWRT-build_dir-kernel>/ <K>/
```

对每个差异文件用 `diff -u`（新增/删除用 `/dev/null`）生成统一 diff，路径前缀规范为
`a/<path>` / `b/<path>`，可直接 `patch -p1`。原始差异清单见 `patches/rsync-raw-delta-list.txt`。

### 2.2 统计

- 总文件数：**116**
  - 新增（A）：**5**
  - 删除（D）：**51**
  - 修改（M）：**60**
- 补丁大小：约 836 KB / 29,649 行。

新增的核心文件：

```
arch/arm64/boot/dts/airoha/en7581-xg-040g-md-fp.dts
include/linux/ros_fastpath.h
net/bridge/fast_path.c
net/bridge/ctl.h
net/bridge/br_dhcp_snooping.c
```

删除的主要内容（相对 PONWRT build_dir 内核）：

```
drivers/net/fwdfast/*        （PONWRT 内置 fwdfast 驱动，realdev 改为 out-of-tree packet_hook 方案）
drivers/net/ffsw/*           （中间态 ffsw 方案，已被官方 switch 模型取代）
drivers/net/dsa/mt7530-ffsw.c
net/netfilter/xt_fastpath.c
include/linux/fwdfast_hooks.h
include/net/mpls_fp.h
```

修改的主要内容：

- `net/bridge/*` — bridge2 集成（Makefile、br.c、br_device.c、br_fdb.c、br_forward.c、
  br_if.c、br_input.c、br_ioctl.c、br_mrp.c、br_multicast.c、br_netlink.c、br_private.h、
  br_stp_if.c、br_vlan.c、nft_reject_bridge.c）；
- `net/core/dev.c`、`net/core/gen_estimator.c`、`net/sched/*`、`net/netfilter/*`、
  `net/ipv4/*`、`net/ipv6/addrconf.c`、`net/mpls/af_mpls.c` — RouterOS 兼容/快速路径钩子；
- `drivers/net/ethernet/airoha/airoha_eth.c`、`drivers/net/dsa/mt7530*` — 平台/交换驱动对齐；
- `drivers/net/ppp/ppp_generic.c`、`drivers/net/ppp/pppoe.c`、`drivers/net/wireguard/*` — 协议栈兼容；
- `drivers/net/bonding/bond_main.c` — 增加 `devname` 模块参数（官方 bonding 命名语义）；
- `drivers/misc/roscompat/*` — RouterOS 兼容杂项。

### 2.3 排除项（构建产物，不是源码）

`*.o`、`*.ko`、`*.a`、`*.mod`、`*.mod.c`、`*.cmd`、`.*.cmd`、`*.d`、`.tmp_versions/`、
`modules.order`、`Module.symvers`、`vmlinux*`、`Image*`、`*.gz`、`*.dtb`、`.config`（单独提供）、
`.version`、`include/config/`、`include/generated/`、`.tmp_*` 等。

rsync 对两棵树中的构建期符号链接（如 `scripts/dtc/include-prefixes/*`）报
`skipping non-regular file`，这些链接为构建系统生成且不承载源码差异，未纳入补丁；
列入“排除并说明”而非“已证相同”。**假设/待证**：若在非 PONWRT 环境下重建，需先按 PONWRT
构建流程生成同样的链接布局。

## 3. 主补丁验证（dry-run 证明）

对 PONWRT 侧参考树做**只读** dry-run：

```
patch -p1 --dry-run --batch --forward \
  -d /home/free/xg-040g-md/src/ponwrt/build_dir/target-aarch64_cortex-a53_musl/linux-airoha_an7581/linux-6.18.60 \
  < kernel/patches/0001-xg040g-md-realdev-vs-ponwrt.patch
```

结果：**rc=0**，`checking file` 共 **116** 行，`FAILED` / `Hunk FAILED` / `can not find file` 均为 **0**。
完整输出见 `patches/0001-dryrun-ponwrt-builddir.log`。

## 4. 应用顺序与命令

```bash
# 1) 主补丁（在 PONWRT build_dir 内核树上）
cd <PONWRT>/build_dir/target-aarch64_cortex-a53_musl/linux-airoha_an7581/linux-6.18.60
patch -p1 -E < <repo>/kernel/patches/0001-xg040g-md-realdev-vs-ponwrt.patch

# 2) 有效配置
cp <repo>/kernel/config/xg-040g-md-realdev.config .config

# 3) 构建（工具链来自 PONWRT staging_dir）
make ARCH=arm64 CROSS_COMPILE=aarch64-openwrt-linux-musl- -j$(nproc) Image.gz
```

`-E` 让 GNU patch 删除被补丁清空的文件（主补丁含 51 个删除项）。默认行为下 GNU patch
也会删除空文件；显式 `-E` 更稳妥。

### 4.1 构建基线事实（实验服务器）

| 项 | 值 |
|---|---|
| 内核版本 | 6.18.60 |
| 构建计数器 | `.version = 140`（即 uname 的 `#140`；是本机构建计数，不是语义版本） |
| `Image.gz` | 17,210,138 B |
| `Image.gz sha256` | `14d272659463982a4a84d2da1a46055e3d69b9bcdd88dd1bd61848d057e92e73` |
| `.config sha256` | `7c5050306fa792d1ba1e61dc566f210c104f33a8ad6feae6d527977f2613da98` |

> 哈希按“同工具链、同配置、同源码”复现；不同 GCC/binutils 版本或不同构建路径不保证逐字节一致。
> 本仓库给出的哈希是实验服务器基线的验收值。

## 5. bonding 对齐补丁（build-time，非树内）

`patches/wp12c19r_bond_enslave_align.patch` 把 stock 6.18 的

```c
if (slave_dev->flags & IFF_UP)
        return -EPERM;
```

对齐为官方 RouterOS 5.6.3 `bonding.ko`（`bond_enslave @0x1033fc`）的行为：

```c
if (slave_dev->flags & IFF_UP)
        dev_close(slave_dev);
```

原因：RouterOS 用户态在写 `.../bonding/slaves` 前不会先 down 端口；stock 语义使
`/interface bonding add` 在 enslave 阶段失败。

**该补丁不进入内核树**（`$K` 保持 clean）。仅在构建 patched `bonding.ko` 时应用：

```bash
cp $K/Module.symvers /tmp/Module.symvers.bak      # 保护基线 sha 8d6da9db...
cd $K && patch -p1 < <repo>/kernel/patches/wp12c19r_bond_enslave_align.patch
make -C $K M=$K/drivers/net/bonding ARCH=arm64 \
     CROSS_COMPILE=aarch64-openwrt-linux-musl- modules
# 产物 drivers/net/bonding/bonding.ko
# sha256 6b806fa7a9f7042e00a60587d8cf0fb05a8ac4a449c9f4bca2c403019e14c59d
patch -R -p1 < <repo>/kernel/patches/wp12c19r_bond_enslave_align.patch   # 还原树
cp /tmp/Module.symvers.bak $K/Module.symvers                            # 还原 symvers
```

dry-run 证明（对 `$K`，只读）：

```
patch -p1 --dry-run --batch -d $K < wp12c19r_bond_enslave_align.patch
checking file drivers/net/bonding/bond_main.c
rc=0
```

> 单模块 / in-tree modpost 可能改写内核树 `Module.symvers`；构建后必须核对
> `sha256 = 8d6da9db5ce4ff59b5532d0db282842a2d023a1846e6c8a7a08d148c90476b7f`，
> 不符则从备份恢复。

### 5.1 D-3 release 恢复（`patches/wp12c19t_bond_release_reopen_align.patch`）

`patches/wp12c19t_bond_release_reopen_align.patch`（sha256 `3d7718bcfe79bc615069aa1e29bf823916af0968797e0732c32b30a22c20afd6`）
在 `__bond_release_one()` 入口快照从设备 `IFF_UP`，并在 `dev_close()` / `kobject_put()`
之后按快照 `dev_open()`。官方 RouterOS 5.6.3 `__bond_release_one @0x104dd8`
（语料 sha `8f7d06d2…`，行 26/116/123–125）即此语义，且恢复不受 `all/unregister`
门控（`bond_uninit @0x10537c` 同样命中）；stock 6.18 释放后成员滞留 DOWN，
导致 RouterOS 删除 bond 时管理口掉线（Boot #40 T1，`0x1002`）。

**交付 `bonding.ko` 必须同时包含 C19R（enslave）与 D-3（release）两个补丁**（按此顺序）：

```bash
cd $K
patch -p1 < <repo>/kernel/patches/wp12c19r_bond_enslave_align.patch
patch -p1 < <repo>/kernel/patches/wp12c19t_bond_release_reopen_align.patch
make -C $K M=$K/drivers/net/bonding ARCH=arm64 \
     CROSS_COMPILE=aarch64-openwrt-linux-musl- modules
# 并集产物 sha256 f684d450bb3f2853adb200fbb96e25c0836951f2f418972beafa527fbd372dac
# 1,280,216 B
patch -R -p1 < <repo>/kernel/patches/wp12c19t_bond_release_reopen_align.patch
patch -R -p1 < <repo>/kernel/patches/wp12c19r_bond_enslave_align.patch
```

## 6. 板级 DTS

`dts/en7581-xg-040g-md-fp.dts` 已包含在主补丁中（新增文件）；这里再显式保存一份便于审阅。
`dts/Makefile.airoha` 是 `arch/arm64/boot/dts/airoha/Makefile` 的补丁后内容。
