# wp12s11r12 — 生产 FIT 重建：ovpn compat 修复 + 5.6.3 参考树裁剪 + ITS 装载基址 0x87000000

- 文档 ID：`WP12S11R12-FIT-REBUILD-20261206`
- 日期：2026-12-06（CST，服务器 `ax3lab`）
- 波次：wp12s11r12（生产 FIT 重建，三变更合批）；**仅服务器侧**：构建 + QEMU（S-5）；**未上板、未 flock、未改内核/模块**
- 板卡背景：Nokia XG-040G-MD（Airoha EN7581），官方 RouterOS 7.26beta7 用户态，内核 `#147`（`1d9d8c86…`，**本波未重建**）
- 交付根：`$S/mom_impl/fit_rebuild/`，其中
  `$S = /home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod/realdevice_merge/staging/wp12`
- 本报告即验收记录；每个结论给出 REA 依据、运行时证据与可复核哈希；未证实项列入第 7 节「待证」。

---

## 0. 结论摘要

| 项 | 结果 | 关键证据 |
|---|---|---|
| **变更一：ovpn compat 修复** | **CONFIRMED（QEMU 正式修复证明）** | `compat_init.c` 在 l2tp 节点后新增一行 `make_node("/ros/dev/ovpn", S_IFCHR|0600, 10, 251)`；新 init `a61e2478…`/847,120 B；`/interface ovpn-client add` **0.40 s** 返回（修复前 60.3 s 超时），客户端对象建立、ppp 存活、`ovpn.ko` refcount 1、host 与 chroot 双视角节点 `10,251` |
| **变更二：5.6.3 参考树裁剪** | **PASS** | Boot #50 initrd `3383bcd4…`/120,927,380 B/1,578 成员 → 新 initrd `b6c836f2…`/109,750,828 B/1,178 成员（−11,176,552 B）；移除 **400** 个 5.6.3 成员、11,111,437 B 载荷；独立成员证明：保留成员逐字节相同（仅 `/init` 替换）；剩 182 个 `.ko` 全为 vermagic `6.18.60`；19 个生产模块路径齐全 |
| **变更三：ITS 0x87000000** | **PASS** | 新 ITS/FIT：`e9b97f20…`/126,866,183 B（`0x078FD307`）；FIT 源区 `[0x87000000,0x8E8FD307)` 完全落在 Boot #50 已证明可用区间 `[0x87000000,0x8F3A5D6F)` 内；6 区两两不重叠、全部在 512 MiB DRAM 内；loader-shim 整机 boot 后 `0x87000000` 处仍为 FIT 魔数 `d00dfeed` + 内存内总长 `0x078FD307` |
| **QEMU (S-5) 三重验证** | **PASS 30/30** | (a) ovpn add 0.40 s、对象/ppp/refcount/节点；(b) 无 ENOSPC、`/ipv6` 菜单正常、cfg-store 写读回；(c) 19 模块按序、21 Live、mesh 0x9aaa 双 hub 口抓包、macsec 双 `open-encrypted` + `aes-gcm-128`、模块路径解析 |
| **标准回归：merge gate** | **PASS 12/12（0 FAIL）** | C19 42/0、C1 47/0、C2 11/0、C3 12/0、C4 11/0、C5 9/0、P4 23/0、Q1 34/0；M1=34/0 … M7=9/0；0 crash |
| **内存映射 boot 证明** | **PASS** | banner `#147`；cmdline 601 B（19 模块）与运行时 DTB 逐字一致；initrd 从 `0x90000000` 解包（`Freeing initrd memory: 107176K`）；真实 FIT 位于 `0x87000000` 且 boot 后完好 |
| **Boot #51 就绪** | **YES** | 见 `BOOT51_STAGE.md`：FIT `e9b97f20…` 从 `0x87000000` 装载；本镜像内含 ovpn 修复，板级官方 `TC-INTERFACE-OVPN-CLIENT`（CBC/GCM）预期 **PASS** |

> 一句话：Boot #50 暴露的三个问题（ovpn 官方 add 超时、initrd 满载、0x86000000 被 LMB 拒绝）已在**同一生产 FIT** 中全部修复并通过 QEMU 全栈验证；镜像其余成员与 Boot #50 逐字节一致。

---

## 1. 输入与身份

| 输入 | 哈希 / 大小 | 说明 |
|---|---|---|
| 内核成员 `Image.gz-k147` | `1d9d8c86f71ce388c4511e8d8bf58f4e6eda9c73440a627c724d943cc1dc25a5` / 17,089,243 B | **未重建**（本波红线） |
| 解压内核 `Image-k147` | `f7863e2eee8d334144626abd264a06b8b9b99a65b1455a12789c4a987bdb7fea` / 41,879,560 B | loader-shim 证明用 |
| fdt `dtb-k146-br2.dtb` | `83ba0217c931c0115f9da549663cd678ee8fff9b0731c7c9ff303ab7d76f7d08` / 24,293 B | 不变 |
| Boot #50 生产 initrd | `3383bcd4a9a37e88d4ffe4e3fc2a2bc9728ba645d0ee45e2f84e5eb3dc9624b7` / 120,927,380 B / 1,578 成员 | 本波基座 |
| Boot #50 生产 FIT | `c8986d49…` / 138,042,735 B | 回退件 |
| REA 根因报告 | `wp12s11r11_ovpn_add_rea.md` = `ffce6eed1e0f4afd3e99282f71cffbf54e45f1a9a7e972878cc7ac80a14b07a8` | 机制权威（SHA256SUMS `b026f98e…` 语料包内） |
| compat 源码（改前） | `abb8b933df8f6b5ec096be864597767ed1f2fb27711f0f1a7cdba2827890da3a` / 96,487 B / 3,552 行（CRLF） | `ros-compat/tools/compat_init.c` |
| compat 源码（改后） | `99d90545350a1e8fe1e13783b3b1d0f150eb89b12f9f2393c29a57b52bbf24de` / 96,916 B / 3,558 行 | 6 行插入（其中 1 行语句） |
| 交叉编译器 | `aarch64-linux-gnu-gcc 13.3.0`（Ubuntu 24.04） | 构建命令见 §2.2 |

**构建复现性**：用改前源码按同一命令重建，得到与 Boot #50 initrd 内 `/init` **逐字节相同**的 `7ea51b7a0d38220dad8e909f249ec13940f09c6f0678d96a3ae7375e9501347a`（847,224 B）。证明构建命令与源码基线吻合，后续差异只来自本波 6 行改动。

---

## 2. 变更一：compat init 静态创建 `/ros/dev/ovpn`

### 2.1 源码改动（R-03；最小、同型、幂等）

在 `compat_init.c` 的 chroot 设备节点区，`/ros/dev/ppp`（108:0）与 `/ros/dev/l2tp`（10:240）之后插入：

```c
/* S11R12: ovpn.ko is a misc device with fixed minor 251, loaded lazily
 * by the ppp daemon on the first OVPN session.  Its devtmpfs node in the
 * host /dev never reaches the chroot plain /ros/dev; vendor ppp opens
 * /dev/ovpn right after insmod and exits 1 on ENOENT (REA ppp 0x43c60).
 * This static node makes the open resolve once ovpn.ko is registered. */
make_node("/ros/dev/ovpn", S_IFCHR | 0600, 10, 251);
```

- 机制依据（REA）：官方 ppp 首次构造 OVPN 会话时（`FUN_0004ef6c`）惰性 `open("/dev/ovpn", O_RDWR)`；失败即 `exit(1)`（`FUN_00043c60`）。`ovpn.ko` 为 misc 设备固定 minor 251；模块由同一 ppp 先 insmod，host devtmpfs 才出现节点，而 chroot `/ros/dev` 是 compat init 的启动时快照，永不包含该运行期节点。
- `make_node` 对 `EEXIST` 静默；节点先于驱动存在时 `open` 返回 `ENXIO` 而非 `ENOENT`，官方路径为「先 insmod 后 open」，QEMU 实测模块先 Live。
- 未改任何官方二进制、未改内核/模块；属 R-03「以官方行为为准 + 可回退 patch」。
- 源文件同步：服务器 `xg-ros/tools/compat_init.c` 与 `handoff-repo/code/ros-compat/tools/compat_init.c`（同一内容）均已更新；本地 Windows 工作副本 `XG-040G-MD/ros-compat/tools/compat_init.c` 同步，三处 SHA-256 均为 `99d90545…`。行尾保持 CRLF（`git diff` 为 **6 insertions(+)**）。

### 2.2 重建 compat 组件（仅用户态）

```bash
aarch64-linux-gnu-gcc -static -O2 -Wall -I/home/free/ros-fwd/tools \
  -o init /home/free/xg-ros/tools/compat_init.c /home/free/ros-fwd/tools/roscli.c
```

| 项 | 改前 | 改后 |
|---|---|---|
| `/init` SHA-256 | `7ea51b7a0d38220dad8e909f249ec13940f09c6f0678d96a3ae7375e9501347a` | `a61e2478c6b48bb354b24723f0bb065161e6437ba7da453c04f70261e53eef20` |
| 大小 | 847,224 B | 847,120 B（−104 B） |
| 新二进制含节点字符串 | — | `strings` 可见 `/ros/dev/ovpn`（位于 ppp/l2tp 之后） |
| 构建可复现 | 改前源码 → `7ea51b7a…`（= Boot #50） | CRLF/LF 两种行尾构建结果逐字节相同（`a61e2478…`） |

`roscli.c` 身份：`8750bb9cd20c8fd78d9262061a835d1f87a722acc542cf4d6a96defa511d094b` / 12,496 B。

### 2.3 次要节点 `/dev/pptp`、`/dev/sstp`：本波**记录，不添加**

- REA §4.1：ppp 还会打开 `/dev/pptp`（`0x360d4`）与 `/dev/sstp`（`0x62c10`），失败语义均为**非致命**（`can't open tty`/未检查返回值），与 ovpn 的 `exit(1)` 不同。
- 6.18.60 生产树内**没有** `pptp.ko`/`sstp.ko`（本波裁剪审计：`pptp_sstp_ko = []`）；官方 5.6.3 参考树中的同名模块不可加载到 6.18.60。
- 驱动注册的 major/minor 未在本波做 REA 钉死；在未确认前添加节点可能引入错误的设备语义，且对当前功能无增益。故按任务书默认：**记录为待证/功能缺口，不添加**（第 7 节 #2）。

---

## 3. 变更二：initrd 裁剪 5.6.3 参考模块树

### 3.1 裁剪对象（Boot #50 initrd 审计）

| 根 | 成员数 | 载荷字节 |
|---|---:|---:|
| `ros/lib/modules/5.6.3/` | 350 | 10,283,614 |
| `ros/bndl/ppp/lib/modules/5.6.3/` | 20 | 314,150 |
| `ros/bndl/security/lib/modules/5.6.3/` | 20 | 192,050 |
| `ros/bndl/wifi/lib/modules/5.6.3/` | 5 | 267,119 |
| `ros/bndl/hotspot/lib/modules/5.6.3/` | 5 | 54,504 |
| **合计** | **400** | **11,111,437** |

裁剪规则：成员名含 `/lib/modules/5.6.3` 或以 `/lib/modules/5.6.3` 结尾者全部移除；其父目录 `ros/bndl/*/lib/modules` 保留为空目录（与板级 RAM-only 修复的 `rm -rf <tree>` 语义一致）。

### 3.2 新 initrd 身份与成员证明

| 项 | Boot #50（基座） | Boot #51（新） |
|---|---|---|
| 文件 | `initrd-boot50-k147-mesh-ovpn-macsec.cpio` | `initrd-boot51-k147-ovpnfix-trim563.cpio` |
| SHA-256 | `3383bcd4a9a37e88d4ffe4e3fc2a2bc9728ba645d0ee45e2f84e5eb3dc9624b7` | `b6c836f26a597af49a601e7f4e38ef2b03178f33cb7fc7286297e40bc5ecc658` |
| 大小 | 120,927,380 B | **109,750,828 B（Δ −11,176,552 B）** |
| 成员数（不含 TRAILER） | 1,578 | **1,178** |
| `/init` | `7ea51b7a…` / 847,224 B | `a61e2478…` / 847,120 B |

**独立成员证明**（`verify_initrd_boot51.py`，第二实现；`evidence/initrd_member_proof_boot51.json`，VERDICT **PASS**，`errors: []`）：

- 新成员集合 = 基座成员集合 − 400 个 5.6.3 成员；
- 保留的 1,177 个非 `/init` 成员：头、名、填充、载荷**逐字节相同**（含 mtime/mode/uid/gid）；
- `/init` 替换一次，头仅 `c_filesize`/`c_check` 变化；载荷 = `a61e2478…`；
- 移除集合名清单 SHA-256 `08ef7378…`，载荷 SHA-256 `36ca87f9…`；
- 输出解析到 `TRAILER!!!`，无尾随字节。

### 3.3 「无运行期引用」审计（裁剪安全前提）

对裁剪后的 1,178 个成员全量扫描：

| 检查 | 结果 |
|---|---|
| 仍含 `5.6.3` 的成员名 | **0** |
| 指向 5.6.3 的符号链接 | **0** |
| 剩余普通文件内容出现 `5.6.3` | **1**：`probe/probe_ctl.sh`，内容为 API 漂移注释「`__close_fd (5.6.3) -> close_fd (6.18 …)`」，**非路径引用** |
| 非 5.6.3 树内的 `.ko` 数量 | 182 |
| 其 vermagic 分布 | **182/182 = `6.18.60 SMP mod_unload aarch64`**（没有 5.6.3-built 模块残留） |
| 19 个生产 `ros.insmod` 模块路径 | **全部存在**（`production_19_missing = []`） |
| loader 解析路径 | 官方 libumsg `insmod` → `/lib/modules/$(uname -r)/…`，chroot 内即 `ros/lib/modules/6.18.60/…`；QEMU 19/19 实际加载成功（§5.3） |

结论：5.6.3 树在运行系统中**从未被加载**；裁剪不影响任何 6.18.60 生产模块、selftest 工具、`/lib` 与 `/ros` 双路径。

> 保留 `/lib/modules/6.18.60/modules.dep`（365 B）等 6.18.60 元数据；图中未发现任何 5.6.3 路径依赖。

### 3.4 板级 rootfs 容量结论（算术）

- Boot #50 板级实测：rootfs `150,812 KiB` 总/已用（100%），ENOSPC；`mode`/`crossfig` 退出、`/ipv6` 菜单缺失。
- 板级 RAM-only 修复只删除 2 棵树（`ros/lib/modules/5.6.3` + `ros/bndl/ppp/lib/modules/5.6.3`）即释放 **11,760 KiB**，随后 userspace 全功能。
- 本波裁剪是上述修复的**超集**（再移除 security/wifi/hotspot 三棵树，+513,673 B 载荷），且直接固化进 initrd，无需每次上板 `rdinit` 修复。预计板级 rootfs 可用空间 ≥ **11,760 KiB**（按块取整只会更多）；Boot #51 以 `df` 复核（第 7 节 #4）。
- QEMU 侧容量不同（2 GB 内存、store 930.7 MiB），无法复现 147.3 MiB 满载；QEMU 检查项为「无 ENOSPC/错误、`/ipv6` 菜单、cfg-store 正常」（§5.2），板级容量以本节算术 + Boot #51 `df` 为准。

---

## 4. 变更三：ITS 装载基址 0x87000000 与 FIT 内存映射

### 4.1 背景

Boot #50 尝试 1：`tftpboot 0x86000000` 被 U-Boot LMB 拒绝（`trying to overwrite reserved memory`，内核未传输、未启动）；同一 FIT 改从 `0x87000000` 装载成功（`tftp_bytes=138,042,735`，banner #147）。故新 ITS 以 **0x87000000** 为主基址，并把完整内存映射写入 ITS 注释。

### 4.2 新内存映射（实际尺寸）

| 区 | 起（含） | 止（不含） | 大小 |
|---|---|---|---|
| U-Boot 低保留 | `0x80000000` | `0x82000000` | 33,554,432 B |
| 内核运行时（arm64 header image_size） | `0x82000000` | `0x84850000` | 42,270,720 B |
| 内核压缩成员（phase，含于内核区） | `0x82000000` | `0x8304C2DB` | 17,089,243 B |
| **FIT 源区（U-Boot tftpboot/bootm）** | **`0x87000000`** | **`0x8E8FD307`** | **126,866,183 B** |
| fdt 目的 | `0x8FC00000` | `0x8FC05EE5` | 24,293 B |
| ramdisk 目的 | `0x90000000` | `0x968AAA2C` | 109,750,828 B |

**裕量**：内核尾→FIT 基址 `41,615,360 B`；FIT 尾→fdt `19,934,457 B`（Boot #50 同基址时为 8,757,905 B，裁剪后 **+11,176,552 B**）；fdt 尾→ramdisk `4,170,011 B`；ramdisk 尾→DRAM 顶（`0xA0000000`）`158,684,628 B`。

**板级安全性**：新 FIT 源区 `[0x87000000, 0x8E8FD307)` **完全包含在 Boot #50 已实际启动成功的区间** `[0x87000000, 0x8F3A5D6F)` 内（后者 = 0x87000000 + Boot #50 FIT 138,042,735 B）。即：新镜像不会进入任何 Boot #50 未验证过的地址范围，且尾部裕量更大。

`fit_layout_check_boot51.py` 输出（`evidence/fit_layout_check_boot51.txt`）：6 区两两不重叠（kernel-gz ⊂ kernel 为设计内相位重合）、全部位于 512 MiB DRAM、`fit_end < fdt`、`fit_end <= Boot #50 proven end`，**VERDICT PASS**。

### 4.3 FIT 构建与成员证明

- ITS：`build/xg-md-fwdfast-p0-wp12s11r12-boot51.its`（`c46fa74c…`/2,659 B），description `xg-md-fwdfast-p0-wp12s11r12-boot51-ovpnfix-trim563`；成员 load：kernel `0x82000000`、fdt `0x8fc00000`、ramdisk `0x90000000`（与 Boot #50 相同，仅源基址文档化更新）。
- 构建：`mkimage -f <its> <itb>`（日志 `evidence/mkimage-boot51.log`）。
- **FIT**：`xg-md-fwdfast-p0-wp12s11r12-boot51.itb` = `e9b97f202b37f81b6f60ff51f229b8cdca4df3a24496280580cc1b2922115c18` / **126,866,183 B**（`0x078FD307`；mkimage 结构开销 1,819 B）。
- 成员证明（`dumpimage` 提取 + SHA-256，`evidence/fit_members/fit_member_proof.json`，**PASS**）：
  - kernel = `1d9d8c86…`（17,089,243 B）——与冻结内核一致；
  - fdt = `83ba0217…`（24,293 B）；
  - ramdisk = `b6c836f2…`（109,750,828 B）——即新 initrd。

### 4.4 loader-shim 精确地址整机 boot（QEMU 8.2 不解析 FIT）

QEMU 8.2 不能直接 `-kernel <itb>`（Boot #50 已登记限制），故用 QEMU `-device loader` 在**精确地址**装载并用 24 B `bootshim.bin`（`7a8025bc…`）启动：

- `Image-k147` → `0x82000000`；运行时 DTB `dtb-boot51-runtime.dtb`（`f59eba05…`/8,373 B，由 Boot #50 运行时 DTB 经 `fdtput` 更新 `linux,initrd-end = 0x968AAA2C` 与 19 模块 bootargs）→ `0x8FC00000`；
- 新 initrd → `0x90000000`；**真实新 FIT（126,866,183 B）→ `0x87000000`**；`bootshim.bin` → `0x85000000` 并启动 CPU0。
- 结果（`evidence/qemu_fitmap/`）：
  - banner `Linux version 6.18.60 … #147`；
  - `Kernel command line`（601 B）与运行时 DTB 的 `/chosen/bootargs` 逐字一致（含 19 个 `ros.insmod`）；
  - initrd 从 `0x90000000` 识别并解包：`Freeing initrd memory: 107176K`，`Run /init as init process`；
  - 19 个生产模块按序 `compat: insmod`；
  - boot 后经 QEMU monitor 读物理内存：`0x87000000` = `d0 0d fe ed 07 8f d3 07`（FIT 魔数 + 内存内总长 **126,866,183**），`0x8FC00000` = `d0 0d fe ed 00 00 20 b5`（DTB 魔数 + 8,373 B）；即 FIT 与 fdt 在整机运行后完好、未互相覆盖；
  - CLI 可达；`/ipv6 settings print` 正常。

---

## 5. QEMU（S-5）三重验证（生产镜像）

实例：内核 `#147` + **新 initrd** `b6c836f2…` + 19 模块生产 `ros.insmod` 清单；`qemu-system-aarch64 -M virt -cpu cortex-a53 -m 2048 -smp 2`；实例目录 `qemu/run1/`。裁决脚本 `validate_boot51_qemu.py`，结果 `evidence/qemu_run1/validation_result.json`：**VERDICT PASS 30/30**。

### 5.1 (a) ovpn add 正式修复证明

| 检查 | 结果 | 证据 |
|---|---|---|
| 修复前状态：host `/dev/ovpn` 不存在（模块未载） | PASS | `00_pre_ovpn.txt` |
| **修复前状态：chroot `/ros/dev/ovpn` 已存在 `c 10 251`** | **PASS** | `00_pre_ovpn.txt`（compat init 开机静态创建） |
| 修复前无 ovpn 模块 | PASS | `00_pre_ovpn.txt` |
| 官方 `/interface ovpn-client add` 返回 | **0.40 s**，无 `action timed out` | `07_add_transcript.txt` |
| 客户端对象 | `name="qtoc" … auth=sha256 cipher=aes256-cbc` | `09_client_print.txt` |
| ppp 存活 | `853 root … /pckg/ppp/nova/bin/ppp` | `08_after_add.txt` |
| `ovpn.ko` 引用计数 | `ovpn 45056 1 - Live` | `08_after_add.txt` |
| 双视角节点 | host `/dev/ovpn` 与 `/ros/dev/ovpn` 均 `10, 251` | `08_after_add.txt` |
| RouterOS log | `ovpn,info qtoc: initializing... / connecting...` | `10_log_after_add.txt` |

> 与 REA 因果实验对齐：REA 的 `mknod` 手工修复把 60.3 s 超时变为 0.4 s；本波把同一节点固化进 compat init，QEMU 实测 **0.40 s**，机制闭环。删除客户端对象 0.3 s 返回、ppp 存活、refcount 回 0（`20_cleanup.txt`）。

### 5.2 (b) rootfs 容量 / `/ipv6` / cfg-store

| 检查 | 结果 | 证据 |
|---|---|---|
| 无 ENOSPC / `cfg store ERROR` / `No space left` | PASS（clean） | `04_log_after_cfg.txt` |
| dmesg 无 `no space`/`enospc`/`Out of memory` | PASS | `05_dmesg_space.txt` |
| QEMU `free-hdd-space` | **793.7 MiB**（store 930.7 MiB 总） | `02_resource.txt` |
| `/ipv6 settings print` | PASS（菜单存在，无 `bad command name ipv6`） | `01_ipv6_menu.txt` |
| cfg-store 写入+读回 | PASS（`name: xg040g-b51-cfgstore`） | `03_cfg_store.txt` |
| 全 boot 崩溃扫描 | 0（`panic`/`Oops`/`BUG`/`Unknown symbol`/`exported twice`/`disagrees`/`symbol_get`/OOM） | `qemu_run1/console.log` + `qemu_fitmap/console.log` |

> QEMU 的 rootfs 尺寸与板级不同（2 GB 内存），ENOSPC 不能在此复现；板级容量结论见 §3.4（裁剪超集，≥11,760 KiB 释放）与 Boot #51 `df` 复核。

### 5.3 (c) 标准回归：19 模块 / merge gate / mesh / macsec

**19 模块装载顺序**（= 板级 Boot #50 生产清单，逐项）：

```
packet_hook → phy_helper → switch → bridge2 → air_en8811h → en7581_fp →
xt_misc → cls_linear → cls_fw → ebtables → ebtable_filter → ebtable_nat →
portinfo → ipip → sit → ip6_tunnel → ip6_gre → sch_htb → imq
```

- `compat: insmod` 顺序 19/19 精确匹配（`11_proc_modules.txt`；控制台 printk 交错已用「下一 `/NAME.ko`」解析处理）；
- `/proc/modules` **21 个 Live** = 19 insmod + `roscompat` + `ovpn`（add 触发）；
- 19 个模块名全部出现（`portinfo` 实际模块名 `portinfo_eth5`）；
- 生产模块路径解析：`/ros/lib/modules/6.18.60/{mesh, misc/ovpn, kernel/drivers/net/macsec, net/l2tp, kernel/net/sched/sch_htb}.ko` 全部存在（`12_module_paths.txt`）。

**merge gate（独立 QEMU，冻结 gate initrd `a9960bc2…`，kernel #147）**：`k1_merge_gate_boot51.py gate gate` → **12/12 PASS，0 FAIL**：

```
C19 42/0  C1 47/0  C2 11/0  C3 12/0  C4 11/0  C5 9/0  P4 23/0  Q1 34/0
M1=34/0 M3=12/0 M4=47/0 M5=11/0 M6=11/0 M7=9/0；zero_gate_fail=[]；no_crash
```

（`evidence/qemu_gate/combined_gate.json`。该门使用冻结 gate initrd，验证内核/后端/门禁逻辑不回归；生产 initrd 的模块回归由上一节 19 模块 + mesh/macsec 覆盖。）

**mesh 0x9aaa 线缆回归**（生产镜像，host dbg）：

- `insmod /ros/lib/modules/6.18.60/mesh.ko` rc=0；`mesh_probe encap eth0` 全部 ioctl PASS（0 failure）；cleanup / rmmod rc=0（`14_mesh_probe.txt`）；
- hub2/hub3 两份独立 `filter-dump` 均出现线缆帧模式 `ff…ff 02:11:22:33:44:55 9aaa`（`15_mesh_wire.txt`，双口 `true`）。

**macsec 官方路径回归**（生产镜像）：

- 官方 `/interface macsec add`（ether1/ether2，CAK/CKN 测试值）rc=0；两接口 `status="open-encrypted"`；
- `monitor [find name=s11ma] once` → `key-server: yes`、`cipher-suite: aes-gcm-128`；
- `macsec.ko` 由官方 dot1x 自主加载（`macsec 53248 0 - Live`），即 **/ros 模块路径解析由官方客户端实测通过**；
- 清理：对象全部移除（`cleanup_macsec_objects_absent`）。

> 首轮判据说明（诚实记录）：首轮脚本有 4 项误判——`/proc/modules` 计数含 shell prompt 前缀、hub 口匹配未处理 prompt 前缀、macsec monitor 在 3 s 时机过早、清理命令一次性 SSH 偶发空回执。修正判据/时序后从干净启动复跑，得到上述 **30/30 PASS**；均为测试口径问题，非镜像缺陷。

---

## 6. Boot #51 装载输入（已 staging）

详见 `BOOT51_STAGE.md`。要点：

- **FIT**：`xg-md-fwdfast-p0-wp12s11r12-boot51.itb` = `e9b97f20…` / 126,866,183 B；
- **装载**：`tftpboot 0x87000000 <itb>` + `bootm 0x87000000`（**0x86000000 禁用**）；FIT 源区严格位于 Boot #50 已证明区间内；
- **内核**：`#147` `1d9d8c86…`（未变）；fdt `83ba0217…`（未变）；ramdisk `b6c836f2…`；
- 本镜像**内含 ovpn 修复**（compat init `a61e2478…` 已进入 initrd `/init`）：Boot #51 板级官方 `TC-INTERFACE-OVPN-CLIENT`（CBC/GCM 两轮）预期 **PASS**（QEMU 已 0.40 s 成功）；
- 预期板级 rootfs 可用 ≥ 11,760 KiB；Boot #51 记录 `df`；
- 回退：Boot #50 FIT `c8986d49…` + initrd `3383bcd4…`（必要时 RAM-only 5.6.3 修复流程）。

---

## 7. 待证（Explicit Unknowns）

| # | 待证项 | 现状 | 下一步 |
|---:|---|---|---|
| 1 | 板级 ovpn 官方 add（`TC-INTERFACE-OVPN-CLIENT` CBC/GCM） | QEMU 修复后 0.40 s 成功（同一内核 + 同一用户态栈，仅 init 节点差异）；REA 因果实验 0.4 s | **Boot #51 板级执行**；判据：add < 2 s、client 对象、ppp 存活、`ovpn.ko` refcount 1、`/ros/dev/ovpn` 10:251 |
| 2 | `/dev/pptp`、`/dev/sstp` 节点 | ppp 打开失败**非致命**；6.18.60 生产树无对应模块；驱动 major/minor 未 REA 钉死；本波不添加 | 若官方 PPTP/SSTP 纳入验收，先 REA 对应驱动注册方式，再补节点（独立小项） |
| 3 | crypto 组缺失模块（`sha1_generic` 等） | 6.18.60 树无 `echainiv/sha1_generic/blowfish*/crypto_null/sha512_generic`；内核多数 `=y`，仅 SHA1=`m`；QEMU 用例使用 `auth=sha256`（与 REA 一致） | `auth=sha1`/`cipher=blowfish128` 用例；必要时补 `sha1_generic.ko` 或 `CONFIG_CRYPTO_SHA1=y`（重启内核构建） |
| 4 | 板级裁剪后 rootfs 实际可用空间 | 算术 ≥11,760 KiB（Boot #50 RAM-only 修复实测值；本波裁剪为超集） | Boot #51 启动后 `df` 记录；确认无 GC/cfg-store 错误、`/ipv6` 菜单存在 |
| 5 | U-Boot LMB 精确保留区 | 0x86000000 被拒、0x87000000 成功（Boot #50 实测）；新 FIT 源区是其子集 | 无需本波处理；Boot #51 用 0x87000000 装载即复用已验证区间 |
| 6 | parser 60 s 动作超时的精确函数/计时器 | REA 已定位字面量 `0xc139a`、xref `0xc980c`，未反编译到函数；实测 60.3–60.4 s | 不影响本修复；如需逐指令，继续 REA 播种 |
| 7 | macsec `monitor once` 时序 | 单次 3 s 时机曾返回空；6 s 后稳定输出 `aes-gcm-128` | 测试口径；后续门禁统一 ≥6 s 或轮询 |
| 8 | 本波未做板级访问 | 任务书规定仅服务器侧；板卡 Boot #51 由后续波次执行 | Boot #51 全套板级门禁 |

---

## 8. 交付清单与自校验

交付根 `$S/mom_impl/fit_rebuild/`：

```
wp12s11r12_fit_rebuild.md           本报告
BOOT51_STAGE.md                     Boot #51 装载输入与判据
SHA256SUMS                          本目录自校验（sha256sum -c 通过）
fit/initrd-boot51-k147-ovpnfix-trim563.cpio   109,750,828 B  b6c836f2…
fit/xg-md-fwdfast-p0-wp12s11r12-boot51.itb    126,866,183 B  e9b97f20…
build/init-ovpnfix-crlf             新 compat /init（847,120 B  a61e2478…）
build/xg-md-fwdfast-p0-wp12s11r12-boot51.its
build/dtb-boot51-runtime.dtb        运行时 DTB（8,373 B  f59eba05…）
tools/mkinitrd_trim_ovpn.py         initrd 裁剪/替换工具
tools/verify_initrd_boot51.py       独立成员证明
tools/fit_layout_check_boot51.py    6 区布局检查
tools/validate_boot51_qemu.py       QEMU 三重验证
tools/k1_merge_gate_boot51.py       merge gate（输出目录重定向）
tools/initrd_audit.py               initrd 全量审计
evidence/                           布局/成员/裁剪/审计/QEMU/加载器证明
```

### 验收声明

- 本波**未接触板卡、未使用 flock**；所有运行时实验在服务器 QEMU（RAM-only）完成。
- **未重建内核、未构建任何模块**；`Module.symvers` 未触碰（基线 `b2d2f7c8…`/565,219 B 与本波无关）。
- 官方二进制零修改；唯一源码改动为 compat init 的 6 行（1 行语句），已按 R-03 记录并可一行回退。
- 所有二进制行为结论引用 REA（官方 ppp `0x43c60`/`0x4ef6c` 等）；未以 objdump/readelf 作为分析依据。
- 本报告与 `SHA256SUMS` 一并交付，服务器侧 `sha256sum -c` 自校验通过。
- 未证实项已列入第 7 节；不以猜测填充。
