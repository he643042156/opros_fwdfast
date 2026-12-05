# kernel/ — 内核树补丁（PONWRT build_dir 内核 → 6.18.60 realdev #140 → #141）

## 1. 文件清单

| 文件 | 说明 |
|---|---|
| `patches/0001-xg040g-md-realdev-vs-ponwrt.patch` | 主补丁：PONWRT 侧内核源码 → `$K` 的完整源码 delta（116 个文件） |
| `patches/0001-files.txt` | 主补丁逐文件清单（A/M/D） |
| `patches/0001-dryrun-ponwrt-builddir.log` | 对 PONWRT 侧参考树的 `patch --dry-run` 记录（rc=0） |
| `patches/rsync-raw-delta-list.txt` | 生成前的 rsync 校验和差异原始清单（含构建产物行，供审计） |
| `patches/wp12c19r_bond_enslave_align.patch` | **build-time** 补丁：`bond_enslave` IFF_UP 行为对齐官方 5.6.3；**不在内核树内**，仅在构建 patched `bonding.ko` 时应用 |
| `patches/0004-kconfig-bridge2-module-deps.patch` | **Boot #49 配置补丁**：`net/llc`、`net/802`、`net/netfilter` 各加 1 行 prompt，使 `CONFIG_BRIDGE=n` 后 `LLC`/`STP`/`NETFILTER_FAMILY_BRIDGE` 仍可设 `=y`（bridge2.ko 链接与 NFPROTO_BRIDGE 所需）；`80ac502a…` |
| `config/wp12s11r7_bridge_n.diff` | `CONFIG_BRIDGE=n` 的 34 行 config diff（级联关闭桥子项；`LLC`/`STP`/`NETFILTER_FAMILY_BRIDGE` 保持 y） |
| `config/xg-040g-md-realdev-bridge2-module.config` | Boot #49 `#146` 有效 `.config`（`25e57caa…`） |
| `patches/0001-ros-compact-link-notify.patch` | **内核树内**补丁（`#141`）：`rtmsg_ifinfo_build_skb()` 通知路径使用官方 5.6.3 的 compact link 记录；IT-BR-02 S-1 对齐（见 §7） |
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

# 1.5) IT-BR-02 S-1 对齐（#140 → #141）：compact link 通知
patch -p1 < <repo>/kernel/patches/0001-ros-compact-link-notify.patch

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
| 构建计数器 | `.version = 141`（即 uname 的 `#141`；是本机构建计数，不是语义版本） |
| `Image.gz` | 17,210,142 B |
| `Image.gz sha256` | `6b8e4630bafb55866d84892e691b968b6c369879eb8eee0c320da38231cae007` |
| `.config sha256` | `7c5050306fa792d1ba1e61dc566f210c104f33a8ad6feae6d527977f2613da98` |
| 上一基线 `#140` | 17,210,138 B；`14d272659463982a4a84d2da1a46055e3d69b9bcdd88dd1bd61848d057e92e73`（未含 §7 补丁；从 Boot #41 FIT 提取保存，可回退） |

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

## 7. IT-BR-02 内核 compact link 通知补丁（`patches/0001-ros-compact-link-notify.patch`，#141）

- patch sha256：`603e548e42a5baa91a085892b548e3dde3c7a514daa84dda9935280736a8be38`
- 变更：`net/core/rtnetlink.c:rtmsg_ifinfo_build_skb()` 调用
  `rtnl_fill_ifinfo()` 时把 `ext_filter_mask` 由 `0` 改为 `0x80000000u`
  （1 行逻辑 + 注释）。只影响 **RTM_NEWLINK / RTM_DELLINK 通知**路径
  （`rtmsg_ifinfo_event()` 唯一调用方）；dump 路径不变（无 mask 标准、带 mask compact）。
- 官方证据（S-1）：官方 5.6.3 CHR 精确内核（`BOOTAA64.EFI`
  `57e5555c7b9065093be64266021d870b73b5a1ab84a65e1daf645a1a26d275c3`，Linux 5.6.3 #2 SMP
  2026-11-19）实测 `RTM_NEWLINK` 通知**无条件**为 156 B 私有 compact 记录
  （`IFLA_ADDRESS`(10) + 定长 16 B `IFLA_IFNAME` + attr 255/92）；官方 `net` 的
  ifaces 严格解析器 `FUN_0002b62c` 要求 `nlmsg_len==0x9c`、offset 0x22 type==1、
  0x2e==3、0x42==0xff，标准属性通知被直接丢弃。
- 我方 `#140` 分歧：995 补丁只覆盖带 ext-mask 的 dump，通知为标准属性集
  （1508/1876/1912/1920 B，首 attr 为 `IFLA_IFNAME` type 3），导致桥重建后
  `Iface+0x2c` link 位不更新、地址被判 `"interface down"`（`I - INVALID`，IT-BR-02）。
- 验证：
  - QEMU `#141`：V0/V1/V2/V4/V5 自愈（地址无 `I`、桥 `R`、connected `DAc`、
    ping 2/2 0% loss，均未使用 E3）；V2 连续 5 轮 5/5；合并回归 gate 0 FAIL；
    模块以同一 vermagic 加载；无新增 Oops/panic/BUG（`dev_add_pack` WARN 为 #140 既有）。
  - 真板 Boot #42：V1/V2/V5 PASS；全程只下发一次 `set vlan-filtering=yes`（无 E3）。
- S-1 豁免理由：官方 5.6.3 内核对通知无条件发 compact 记录，而我方通知为标准属性，
  官方 `net` 只接受 compact 形式；为对齐官方二进制行为，允许修改通用 rtnetlink
  通知路径。影响面仅 `rtmsg_ifinfo_build_skb()`；板级生产消费者为 RouterOS 用户态
  （其预期即 compact）。
- 回退：反向应用本补丁 → 重建 `Image.gz`；FIT 内核成员换回 `Image.gz.k140`
  （`14d27265…`），FDT/ramdisk 不变。
- 待证：官方 5.6.3 的 DELLINK 通知是否也为 compact（NEWLINK 已实测；DELLINK 走同一
  构造函数，未单独实测，#141 上 compact DELLINK 被 `net` 接受），登记为 T-7。

## 8. PPP `SIOCGPPPSTATS` 44 B 对齐补丁（`patches/0002-ros-ppp-siocgpppstats-44b.patch`，Boot #43）

- patch sha256：`422700654356c0bc25c5c376f1a7eae51019f1db308c537254232ae11054b153`
- 变更：`drivers/net/ppp/ppp_generic.c` 的 `ppp_net_siocdevprivate()`
  `SIOCGPPPSTATS` 分支把 `copy_to_user` 长度由 `sizeof(struct ppp_stats)`
  （76 B）改为 `sizeof(struct pppstat)`（44 B）；局部仍为 76 B
  `struct ppp_stats`，`ppp_get_stats()` 仍写满 76 B（无内核栈越界）。
- 官方证据（S-1）：官方 7.26beta7 arm64 NPK `ppp_generic.ko`
  `970e0d3458c031ec76b51b666649e9f87cf9656fc8a57201cedcbdd910d0e77c`
  （44,440 B）在 `ppp_net_ioctl` 的 `0x2ff8` 执行 `mov x2,#0x2c`；
  `ppp_get_stats` 亦只 memset 44 B。GPL 5.6.3 源树为 76 B 语义
  （官方二进制 vs 源树分歧 G4 待证）。
- 根因链：官方守护进程 `FUN_0006dc38` 的 44 B `ifr_data` 后紧邻保存的
  `r4/r5/r6/LR`；76 B 写穿把 LR 覆盖为 `vjstat` 的 0 → `pop {r4,r5,r6,pc}`
  PC=0 → SIGSEGV；libumsg `siglongjmp` 放大为 ~900 次/s 环。
- 验证：QEMU strict canary 44 B、`SIOCGPPPCSTATS` 80 B、T1/T10/TA asff=0
  （阳性对照 segv=1）、`server remove` 0.87 s、merge gate fail=0；
  Boot #43 板级 `server remove` 0.17 s、asff=0、G2 36/36、G6
  `write-sect 0/0`、`/export` 0/0。
- 回退：`patch -R` → 重建 `ppp_generic.ko` → 替换 initrd 两处 6.18.60
  成员（官方 5.6.3 成员不动）。

## 9. bridge2 `switch_group` 16 位哨兵对齐补丁（`patches/0003-ros-bridge2-switch-group-16bit-sentinel.patch`，Boot #47）

- patch sha256：`0defc0b72fa92a29dcd9d9e1eb301130c611a57ce4e969e810f07d60d72be338`。
- 变更：`net/bridge/ctl.h` `#define BR_NOSWITCH -1u` → `0xffff`；
  `net/bridge/br_private.h` `unsigned switch_group;` → `u16 switch_group;`。
- 官方证据（S-1 条目 B）：官方 `bridge2.ko`（`e492c37e…`）在
  `br_handle_frame_finish`/`br_allowed_ingress`/`br_add_if`/ABRCTL 存储
  路径全部以 16 位访问 `p+0x224`（`-1` 截断为 `0xffff`）；官方用户态
  `FUN_0002b5c4` 对非硬件端口下发 `0xffff`。我方 32 位 `unsigned` +
  `BR_NOSWITCH=-1u` 把 `0xffff` 误读为真实硬件组，跳过软件 frame-types
  检查。
- 等价性：`switch_group` 位于结构体尾部对齐位，`u16` 化不改变相邻字段
  偏移；不导出新符号、无 ABI 变化。
- 验证：QEMU #141 复现（`0xffff`→+10）/#142 修复（`0xffff`→+0）；
  Boot #47 板级 ether3 软件端口 A/B（官方 ABI `0xffff` → tagged 不学习；
  `0` → 学习）PASS。
- 回退：反向应用本补丁 → 重建 `Image.gz`；#141 内核成员 `6b8e4630…`
  可回退（FDT/ramdisk 不变）。

## 8. bridge2 模块化（Boot #49，`#146`）

- 变更：`CONFIG_BRIDGE=n`；标准桥不再由内核构建/导出。`net/llc/Kconfig`、`net/802/Kconfig`、`net/netfilter/Kconfig` 各加 1 行 prompt，使 `LLC=y`、`STP=y`、`NETFILTER_FAMILY_BRIDGE=y` 在桥不可见后仍可选。
- 模块：`modules/bridge2/`（41 源文件 + Makefile）以 `obj-m := bridge2.o` 构建；`bridge2.ko` = `1937f1866a72da31bea012890a0eedaaafa2270d958717803a369b11ec5b6027`/3,241,824 B；导出面 21/21 对齐官方 5.6.3 `bridge2.ko`（`e492c37e…`）。
- 内核身份：`.version=146`，banner `#146 SMP`；`Image.gz` = `b73a1054b89991d22531066a2ed8c62d068a704830e765525d7b52f78ea2c8b3`/17,088,750 B；`Module.symvers` = `00124fcfb2ab4d3896b38c84c1b10723ad74e3ba3fd2828a9a6f2a677a4b6c2a`/565,007 B（旧 `8d6da9db…`；47 删除/0 新增，无保留符号 CRC 漂移）。
- 装载顺序：`packet_hook → phy_helper → switch → bridge2 → air_en8811h → en7581_fp → …`（官方链接依赖派生；Boot #49 板级 /proc/modules 复核）。
- 回退：反向应用 0004 补丁 + 恢复 `CONFIG_BRIDGE=y` + 重建内核；模块树可独立删除。
