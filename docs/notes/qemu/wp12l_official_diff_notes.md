# wp12l — QEMU 里程碑 3：官方配对（官方 5.6.3 内核 + 官方 7.26beta7 用户态）可行性、引导记录与差分阻断

- 日期：2026-12-02（服务器本地 CST）
- 角色：QEMU 里程碑 3（官方配对 + 缺失停止链触发器经验搜寻），用户 S-5 指令的第二次应用。
- 范围：**仅服务器端**；未上板、未 git、未写 `/srv/tftp`、未重建内核/模块（`$K` 字节不变），
  官方产物只读（运行/解包/比对均不修改原件）。
- 权威运行目录：`/home/free/xg-ros/qemu-xg/m3/`；本交付副本：`$S/qemu/m3/`
  （`$S=/home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod/realdevice_merge/staging/wp12`）。
- **一句话结论**：官方 5.6.3 内核在 QEMU 中**可行**（E1 = YES）；官方内核 + 官方 7.26beta7 用户态
  在两条自建引导路径上均到达 RouterOS 登录提示；但 **E2 两相位差分未能执行**——官方用户态的
  交互控制面（串口 CLI 命令通道 / SSH / 客户机 IPv4）在本环境两条路径上均未打通。
  因此“官方配对是否楔死”仍**未测得**，归档 `XG040G-PPP-LIFECYCLE-001` 的 CONFIRMED 结论
  **维持不动**；本波未发现触发器，故无修复规格（E3 = 不适用）。

---

## 0. 结论速览

| 项 | 结果 | 证据 |
|---|---|---|
| E1(a) 官方内核能力扫描 | **可行**：内建 `virtio_mmio`、PL011、EFI stub、ACPI、virtio_blk/console、squashfs；`virtio_net` 为官方模块（vermagic `5.6.3 SMP mod_unload aarch64`） | §2.1；`evidence/npk726_probe.txt` |
| 官方内核身份 | `Image726` 与 NPK 引导桩 `initrd` 节 xz(BCJ-ARM64) 解压结果**逐字节相同**，sha256 `fc16f87b…` | §2.2；`npk726_probe.txt` |
| E1(b) 官方配对引导（路径 A：自建 glue） | **到达 CLI 登录提示**：`MikroTik 7.26beta7 / CHR Login:`；loader/net/user/www/sermgr 等服务启动 | §2.3；`evidence/b24`、`b28`、`mon3.log` |
| 官方配对引导（路径 B：里程碑 1/2 compat 环境 + preloader） | **到达 CLI 登录提示**：`MikroTik 7.26beta7 / ax3-lab Login:`；串口 `admin`+口令认证通过（parser 启动）；keyman/user/sshd RUNNING | §2.4；`evidence/b50-726-preload.log` |
| 官方首级 init | 7.26 NPK **不携带**；7.23.8 CHR init 在 7.26 内核上 SIGSEGV（自 re-root 后 `execve("/init")` 返回 `-ENOTDIR`），同一二进制在 7.23.8 内核正常 | §2.5；`b0`、`b1a`、`b20`、`b21` |
| E2 两相位差分 | **未执行（BLOCKED）**：交互控制面不可用（见 §3） | §3 |
| 触发器 | **未获得**；未做任何未经验证的因果断言 | §4 |
| 修复规格（E3） | **不适用**（未找到触发器）；给出里程碑 3b/4 恢复计划 | §5 |
| 归档结论 | **CONFIRM 维持**；差分“未测得”≠“未楔死”，不得据此改判 | §3.4 |
| `$K` / `/srv/tftp` / 凭据 | 字节不变 / 504 文件记录逐条相同 / 交付件零残留 | §7 |

---

## 1. 目标、约束与执行

里程碑 3 目标：在同一 QEMU harness 中运行**官方配对**（官方 7.26beta7 内核 + 官方 7.26beta7
用户态），若官方配对不楔死则做差分并定位缺失的内核输入，产出官方对齐修复规格；候选验证留给后续波次（S-5）。

硬约束执行情况：

- R-07：全部访问 `ssh -F C:/Users/hwb/.ssh/config ax3lab`（含 `scp -F`）。
- 未上板、未接触板卡串口/继电器/管理 CLI；未 git commit/push。
- 未写 `/srv/tftp`：504/504 文件 path/size/mtime 与本波前 wp12k 快照**逐条 diff = 0**（§7.2）。
- 未重建内核/模块；`$K` 的 `.config/Image.gz/vmlinux/System.map/Module.symvers/.version`
  哈希与 wp12k 完全一致（§7.1）；`$K` 只读。
- 官方产物只读：NPK/Image/CHR 磁盘/官方 rootfs 均只读使用；所有派生文件落在 `m3/artifacts/` 并留哈希。
- 客户机 RAM-only 语义：QEMU `snapshot=on`，磁盘写入进入临时覆盖，不改动基线镜像。
- 凭据仅进程内读取（`/home/free/real/ros_ffsw_50.py` 派生管理员口令、`ppp_test_secret.env` 未用），
  不回显、不落盘；串口 Password 输入不回显。
- R-10：每条断言附证据文件；不可用仪表如实记录（§3.1）。

---

## 2. E1 — 官方内核 QEMU 可行性（结论：YES）

### 2.1 能力扫描（先做便宜检查）

对象：`/home/free/xg-040g-md/fwdfast_rea/work/kernel726/Image726`
（12,430,312 B，sha256 `fc16f87b40589c153c4b47282efcf4a5b8f11b8c1ade1f693be7a6b6ae8a4afa`；
`file`：Linux kernel ARM64 boot executable Image；banner
`Linux version 5.6.3 (gitlab-runner@cicd-a13.mt.lv) (gcc 16.2.0) #2 SMP Thu Nov 19 12:30:17 EET 2026`）。

扫描结果（`strings`/`readelf`，证据 `evidence/npk726_probe.txt` 与本波命令记录）：

| 能力 | 证据 | 结论 |
|---|---|---|
| EFI stub | 符号 `efi_stub_entry`；`EFI stub: Booting Linux Kernel...` | 有（UEFI 引导可用） |
| ACPI | `ACPI: Core revision %08x`、GICv2m/ACPI 字符串 | 有（ACPI 模式可用） |
| PL011 串口 | `Serial: AMBA PL011 UART driver`、`amba_pl011.*` | 内建（ttyAMA0 可用） |
| serial8250 | `serial8250_register_8250_port` 等符号 | 内建 |
| virtio-mmio | `virtio_mmio.description=Platform bus driver for memory mapped virtio devices` | 内建 |
| virtio_blk / virtio_console | `virtio_blk.description/…`、`virtio_console.description/…` | 内建（vda、vport 可用） |
| virtio_net | **无内建字符串**；官方 rootfs 携带模块 `lib/modules/5.6.3/kernel/drivers/net/virtio_net.ko`（46,176 B，sha256 `147ccec4…`，vermagic `5.6.3 SMP mod_unload aarch64`） | 以模块提供，可 `finit_module` 加载（实测 `-> 0`） |
| squashfs | `squashfs: version 4.0` | 内建 |
| initramfs | `Trying to unpack rootfs image as initramfs...`；内建 cpio 仅 237 B（空） | 支持；内置 initramfs 为空 |
| IKCONFIG | 无 `IKCFG_ST`/gzip 配置流 | 无 `/proc/config.gz`，能力只能由符号/字符串推断 |
| kprobes/tracefs | 仅 lockdown 原因字符串（`use of kprobes`、`use of tracefs`），无驱动/事件路径 | **不可用**（仪表缺口，§3.1） |

判定：官方内核具备 QEMU `virt` 可驱动的完整设备集（PL011、virtio-mmio、virtio-blk、virtio-net 模块、
EFI/ACPI），**可以在 QEMU 中启动并运行官方用户态**。无需 QEMU EN7581 机器模型。

### 2.2 官方内核身份验证（独立复取 NPK 内核）

用只读脚本 `$S/qemu/m3/scripts/npk726_probe.py` 解析官方 NPK
（`routeros-7.26beta7-arm64.npk`，13,968,370 B，sha256 `29d3e0c2…`）：

- SquashFS 位于 `0x1000`，`bytes_used=10,224,674`（block 512 KiB）。
- 尾部 zlib 流位于文件 `0x9c200d`，解压 3,735,823 B，内含文件归档：
  `bin/bash`（25,448 B）、`boot/`（目录）、`boot/kernel`（3,710,192 B ARM64 引导桩）、`UPGRADED`。
- 引导桩 ELF 节 `initrd`（off `0x132c0`，size 3,628,140）为 xz(BCJ-ARM64)；
  解压得 12,430,312 B，sha256 与 `Image726` **完全一致**（`MATCH`）。
- 引导桩 `kernparm` = `root=/dev/ram0\n`；内核内置 cpio 仅空归档（237 B）。
- 结论：`Image726` 是官方 NPK 的真实内核，不是重打包/近似件。

### 2.3 官方配对引导路径 A（自建 glue init，官方 NPK 用户态）

设计（`$S/qemu/m3/scripts/glue_init.c`，AArch64 静态）：

1. 挂载 devtmpfs/proc/sysfs/tmpfs；以 `finit_module` 加载官方 5.6.3 `virtio_net.ko`（initramfs 内）；
2. 等待 `/dev/vda`，建 `/dev/root-disk -> /dev/vda`（官方 loader 的 UEFI flash 路径）；
3. 挂 `/dev/vda2`（官方 CHR ext4）于 `/flash`，`vda1` vfat 于 `/flash/boot`；
4. 读 `/flash/var/pdb/system/image`，在 `0x1000` 找 `hsqs`，loop 只读挂载官方 7.26 NPK SquashFS 于 `/system`；
5. 将 `/sys,/proc,/dev,/ram,/flash` bind 到 `/system/*`，建 devpts/ptmx；`chroot /system`，exec `/sbin/sysinit start`；
6. PID1 仍为 glue（sysinit 为子进程），负责 SIGINT→reboot / SIGWINCH→poweroff。

配置：QEMU `virt`、cortex-a53、2 GiB/2 SMP、`-bios QEMU_EFI.fd`（UEFI/ACPI）、
磁盘 = 官方 `chr-7.23.8-arm64.img`（sha256 `90b27134…`）的 MBR/ESP 分区 + 新建 ext4 分区，
其中 `/var/pdb/system/image` = 官方 7.26 NPK（盘内回读 sha256 与 NPK 相同）。

**引导结果**（证据 `evidence/b24-726-official-rootdisk.log`）：

```
GLUE: finit_module /system/lib/modules/5.6.3/.../virtio_net.ko -> -1 (File exists)   # 已在 initramfs 载入
GLUE: /dev/root-disk -> /dev/vda ok
GLUE: mount /dev/loop0 -> /system (squashfs) ok
GLUE: layout ready (root=/system), starting sysinit
Starting services...
MikroTik 7.26beta7
CHR Login:
```

进程观测（`evidence/mon3.log`，virtio-serial monitor）：loader、sys2、sermgr、log、keyman、user、net、
www、route_*、bridge2、mactel、discover、diskd 等均启动；`/flash/rw` 出现 rosmode.msg/store/startcount。
即：**官方 5.6.3 内核 + 官方 7.26beta7 用户态在 QEMU 中完整启动到 RouterOS 登录提示。**

关键解锁证据（无 `/dev/root-disk` 时）：loader 读取 `/dev/mtdblock2` 失败并退出 1，
sysinit 将该退出码映射为“Demo license expired!”（`evidence/b18-726-official-chroot.log`；
`b22/b23` 揭示 loader 的 `readMBR: could not open /dev/mtdblock2`）。补 `/dev/root-disk` 后同一内核/用户态
直接进入服务层——证明“demo license expired”实为 MBR/flash 路径缺失的**误标**。

### 2.4 官方配对引导路径 B（里程碑 1/2 compat 环境 + preloader）

目的：复用里程碑 1/2 已证明可用的 CLI/SSH 启动链（compat init 直接拉起官方 loader），把内核换成官方 5.6.3。

做法（不改官方产物）：

- 基础：`initrd-fp-p0-wp12i.cpio`（110,077,900 B，sha256 `e4a5b7ea…`），其 `/ros` 即官方 7.26beta7 rootfs；
- 在 fakeroot 下解包、加入自建 `/init` preloader（`$S/qemu/m3/scripts/preload_offl.c`，AArch64 静态）：
  挂 devtmpfs → 加载 `/ros/lib/modules/5.6.3/kernel/drivers/net/virtio_net.ko`（官方 5.6.3 模块，
  `finit_module -> 0`）→ 建 `/dev/root-disk -> /dev/vda` → exec 未修改的 `/init.compat`（原 compat init）；
- 重新打包为 `preload-initrd.cpio`（111,349,760 B，sha256 `38af8eaa…`），fakeroot 保持归档内属主；
- QEMU：`Image726` + 该 initrd + 官方 CHR 磁盘 + UEFI；cmdline 为既有 `bootargs.qemu`。

**引导结果**（证据 `evidence/b50-726-preload.log`）：

```
PRELOAD: finit_module virtio_net -> 0 (ok)
PRELOAD: /dev/root-disk -> /dev/vda ok
compat: management NIC eth0 (mac 52:54:00:12:34:56)
compat: netdev eth0 10.0.2.15 netmask 255.255.255.0 gw 10.0.2.2
compat: /flash/rw seeded from the official flash
compat: exec /nova/bin/loader
MikroTik 7.26beta7
ax3-lab Login:
```

随后串口输入 `admin` + 管理员口令（进程内派生）：认证通过，`parser` 启动（`static(parser …) entering RUNNING`、
`NEWID is!!`）；keyman/user/sshd 均 RUNNING。说明 loader 在官方内核上**读取 MBR 成功**并进入正常启动链。

### 2.5 官方首级 init 缺失与 7.23.8 init 的内核不兼容（为何必须自建引导层）

- 7.26 NPK 归档仅含 `bin/bash`、`boot/`、`boot/kernel`、`UPGRADED`；内核内置 initramfs 为空（237 B）。
  即**官方 7.26 首级 init 不在 NPK 内**（它随官方 CHR/产品引导介质分发）。
- 现成 7.23.8 CHR init（官方 `chr_initramfs.cpio`，sha256 `23cdc872…`，169,984 B）：
  - 在 7.23.8 内核上正常：`evidence/b0-7238kernel-uefi.log` 达 `CHR Login`；
  - 在 7.26 内核上 SIGSEGV（`b1a` UEFI、`b1b` DT 同型）：
    ```
    Run /init as init process
    Kernel panic - not syncing: Attempted to kill init! exitcode=0x0000000b
    ```
  - 用自建 ARM32 ptrace tracer 定位（`b20/b21`）：7.26 上自 re-root 后
    `execve("/init")` 返回 `-ENOTDIR (-20)`，随后
    `FATAL sig=11 pc=0x3035c lr=0x19ff8 sp=… r7=11 addr=0x0`；
    7.23.8 上同一序列产生 `exec-event`（execve 成功）。两内核同为 5.6.3 但补丁集/挂载语义不同，
    该 init 的 `mount("/newroot","/",MS_MOVE)`/`chroot(".")` 自 re-root 在 7.26 上落到错误根。
- 结论：官方配对必须替换首级 init。本波用 §2.3 的自建 glue 与 §2.4 的 preloader 两条完全不同的路径
  各达成一次官方内核+官方用户态引导，互为交叉验证。

---

## 3. E2 — 差分实验状态：未执行（BLOCKED）

### 3.1 仪表与缺口（如实记录）

- 官方内核**无 kprobes/tracefs 驱动**（§2.1），无法做内核事件级探针；
- 替代仪表：
  - 客户机内 monitor（`$S/qemu/m3/scripts/monitor.c`）：经 virtio-serial 输出
    `/proc` 进程表（pid/comm/state/utime/stime/rss/fd 数）、关键进程 fd 目标、
    `/proc/net/pppoe`、`/proc/net/dev`、`/proc/net/route`、`/proc/net/fib_trie` 地址、关键目录清单；
  - logring dumper（`logdumper.c`）：读官方 `logring` 字符设备的原始日志流；
  - 主机侧：relay pcap/逐帧日志（里程碑 2 既有）。
- 仪表缺口/缺陷：多 virtio 设备时 virtio-serial 端口索引随设备枚举变化，monitor 的固定扫描
  （`/dev/vport0p1..7p1`）在 3-NIC 配置下未命中而回退到 `/dev/console`；已改为 `/dev` 目录扫描，
  但仍观察到 monitor 进程早期退出/无输出的问题（`mon19/20/21/22` 时序）。该工具需在下一波完成稳定化。
  官方内核无 kprobes/tracefs 这一事实**无法在本波补足**。

### 3.2 控制面阻断证据（两条路径）

路径 A（glue，官方 NPK 用户态）：

1. 串口登录：fresh 配置下 `admin` + 空口令**认证通过**（无 `Login failed`；login+parser 常驻，`b33`、`mon8.log`）；
   但 parser 无 tty（fd0=`/dev/null`、fd1/2=`/dev/log48`、fd4=`/ram/history.console`），
   登录进程持有 `ttyAMA0`；登录后发送命令不被消费、无 CLI 提示（`b33`）。
   ptmx→pts/ptmx 修正与 overlayfs 可写根均未改变该行为（`b37`；overlay 还引起内核不稳定，`b40`）。
2. 网络：客户机始终无 IPv4（`fib_trie` 仅 `127.0.0.1`），在 1 NIC 与 3 NIC 配置、fresh 与 seeded 配置下均如此
   （`mon9/mon10/mon21/mon22`）；SSH/REST hostfwd 连接在 banner 交换阶段超时（`b32/b45`）。
   seeded cfg 引用 ether1/ether2/ether3 与 bridgeports，而 QEMU 提供 1/3 个 virtio NIC 均未获得地址；
   CHR defconf 的 192.168.88.1 亦未生效。
3. 结论：路径 A 的 CLI 命令通道不可用，无法下官方 CLI 配置/移除 pppoe-client。

路径 B（compat + preloader，官方 /ros 用户态）：

1. loader 正常启动并读 MBR；串口出现 `MikroTik 7.26beta7 / ax3-lab Login:`；
   `admin` + 口令认证通过、parser 进入 RUNNING（`b50`）。
2. 但 loader 与服务的 umsg 对端建立反复超时：
   `static(sshd pid=168)… peer(8,ffffffff,,BADID) SETUP timeout to:1000/to:0`（`b50`）；
   登录后的串口命令不被 echo/执行；SSH 在 host-key 交换后挂起（无命令输出）。
3. 观察到的旁证：`panics.ko`/`al_ecc.ko` 因 flash 驱动符号缺失而 insmod 失败
   （`Unknown symbol copy_from_flash / has_flash_driver / …`），说明 loader 的 flash 驱动（flash/flash-uefi）
   在该环境未就绪；compat 自带的 `roscompat.ko` 为 6.18 构建，在 5.6.3 上按预期被 vermagic 拒绝
   （`should be '5.6.3 SMP mod_unload aarch64'`）——官方内核本应原生提供 ABI，但 loader 的控制面
   在本环境未完成初始化（原因未证实，见 §4）。
4. 结论：路径 B 同样未获得可用的 CLI/SSH 控制面。

### 3.3 官方配对 vs #140（里程碑 2）对照现状

| 观测项 | 官方配对（本波） | #140（wp12k 里程碑 2） | 备注 |
|---|---|---|---|
| 内核 | 官方 5.6.3 #2（Image726，已验证） | 6.18.60 #140 | — |
| 用户态 | 官方 7.26beta7（NPK SquashFS / initrd `/ros`） | 官方 7.26beta7（同 rootfs） | 同源 |
| 引导到 CLI 登录提示 | **是**（A：`CHR Login`；B：`ax3-lab Login`） | 是 | — |
| 串口口令认证 | **是**（A 空口令 / B 口令牌，parser 启动） | 是 | — |
| CLI 命令通道 | **不可用**（见 §3.2） | 可用（SSH + 串口补充） | **阻断点** |
| 客户机 IPv4 / SSH | 无 IPv4；SSH banner 超时/挂起 | 10.0.2.15 可用；SSH/REST 可用 | **阻断点** |
| 内核探针 | 无 kprobes/tracefs；仅 monitor | kprobes/tracefs + dbgsh | 仪表缺口 |
| Phase 1（错误口令→AuthNak） | **未执行** | REPRODUCED（6/6） | — |
| Phase 2（CLI remove） | **未执行** | REPRODUCED（同型） | — |
| pppN 残留 / `/proc/net/pppoe` | **未产生 PPP 会话** | 已观测 | — |
| 对归档结论 | 未测得，维持 CONFIRM | CONFIRM | — |

### 3.4 对 `XG040G-PPP-LIFECYCLE-001` 的含义

- 本波**没有**得到“官方配对被楔死/不楔死”的观测；不能据此修订或否定归档结论。
- 已排除的只是“官方内核不能 QEMU 引导/不能被官方用户态驱动”这一类前置假设（E1=YES）；
- 归档 CONFIRMED 结论**继续有效**，触发条件仍指向官方 daemon 的 stop 链；差分实验留待控制面打通后执行（§5）。

---

## 4. 触发假设（本波未获得）

本波**未获得**可用于修复规格的触发器。以下为待验证候选，均**未证实**，不得当作结论：

1. loader 的 flash 驱动缺失（flash/flash-uefi 未加载 → `panics/al_ecc` 缺 `*_flash` 符号）；
   UEFI 与 MTD 路径选择可能受 board 身份/配置影响（seeded 板配置 vs QEMU DMI）。
2. loader 的 umsg 对端建立超时（`SETUP timeout`、`BADID`）导致 CLI/sshd 控制面停摆；
   可能与该环境缺少某个内核侧输入或初始化顺序有关（未证实）。
3. glue 路径的 console 会话结构差异：parser 无 tty、login 持有 ttyAMA0；可能缺少
   sermgr/pty 会话或终端协商（未证实）。
4. sysinit 的 insmod 走旧 `init_module` 时的 `EPERM`（`b7/b10/b13`）；
   已观察到 `finit_module` 成功而 `init_module` 失败，根因（IMA/LoadPin/自定义策略）未最终定位。
5. 配置/接口失配：seeded cfg 期望 ether1-3 + bridge；QEMU 1/3 NIC 均未获地址（未证实根因）。

只有在官方配对真正跑出 Phase 1/2 观测后，才可对比 #140 的 trace 并给出触发器与修复规格。

---

## 5. 修复规格（E3）与里程碑 4 验证计划

**E3：不适用**（未找到触发器，不能编写“官方对齐的最小内核 delta”）。

里程碑 3b/4 恢复计划（按优先级）：

1. **首选：取得与 7.26 内核版本匹配的官方首级 init**
   （官方 7.26beta7 CHR arm64 镜像/EFI 内核中的 embedded initramfs；或 MikroTik 7.26 CHR 包）。
   用它 + 官方内核 + 官方 NPK/rootfs，避免自建 glue 的环境偏差。
2. 若无法取得：在路径 B 上继续定位 loader 控制面
   - 使 flash 驱动路径成立（在官方 5.6.3 下加载官方 `flash-uefi.ko` 或等效机制）；
   - 复现 board 的启动条件（板身份的 rosmode、DMI、UEFI 变量），消除 `SETUP timeout`；
   - 对照官方 board 的内核 cmdline/DTB 期望（从官方 vmlinux + 产品 DTB 推导）。
3. 仪表稳定化（无论走哪条路径）：
   - monitor 的 virtio 端口按 `/dev` 扫描并等待设备稳定；与 logring dumper 合并且各自独占端口；
   - 保证 `snapshot=on` 下所有观测可重复。
4. 控制面打通后，按里程碑 2 的同一脚本/拓扑跑 **E2 基线 + Phase 1 + Phase 2**：
   OpenWrt peer guest + relay（19030/19031）、错误口令与 CLI remove、相同观测项
   （CLI 计时、daemon pid/stime、fd 表、pppN、`/proc/net/pppoe`、relay pcap）。
5. 差分判定：官方配对若**不楔死** → 对比 #140 trace 定位缺失输入 → 产出官方对齐修复规格（S-1 证据链）
   → 里程碑 4 实施 → QEMU PASS → 按 R-06 单飞上板复核（S-5）。

---

## 6. 风险与未决问题

1. **控制面阻断**：两条官方配对路径均未获得可用 CLI/SSH；E2 的核心观测缺失（本波最大风险）。
2. 官方 7.26 首级 init 不在 NPK 内；自建 glue/preloader 是分析用引导层，与产品 boot 不完全同构，
   解释差分时必须显式标注（本波所有结论均以此为边界）。
3. 7.23.8→7.26 的 `MS_MOVE`/chroot 语义差异已由 tracer 记录，但根因（内核补丁差异）未做 REA 级分析。
4. 官方内核无 kprobes/tracefs；daemon 级观测只能依赖 `/proc` monitor（且工具尚未稳定）。
5. `init_module` 的 EPERM（IMA/LoadPin/策略）根因未最终定位；`finit_module` 可用，但官方 sysinit 的
   insmod 路径在官方内核上的行为仍需解释。
6. seeded board 配置与 QEMU 网络接口数量/命名失配；defconf（192.168.88.1）未应用的原因未证实。
7. 时间尺度：TCG 下服务初始化与 umsg 超时更慢；本波“超时”可能包含性能因素，不能直接外推为板级行为。
8. 未进行任何 PPPoE 会话；不得把“官方配对未楔死”当作结论（未测得）。

---

## 7. 身份、`/srv/tftp`、凭据与自检

### 7.1 `$K` 与既有交付身份（波前=波后）

| 对象 | SHA-256 |
|---|---|
| `Image.gz` | `14d272659463982a4a84d2da1a46055e3d69b9bcdd88dd1bd61848d057e92e73` |
| `vmlinux` | `d4b0e0e366d1562c1862ec8125cbb0ae91b1ec950db862480546774a3260eba5` |
| `System.map` | `6f48382a81b9666242f14174585a8ca608c80bbc496d2123aa48dcefb9ccca3d` |
| `Module.symvers` | `8d6da9db5ce4ff59b5532d0db282842a2d023a1846e6c8a7a08d148c90476b7f` |
| `.config` | `7c5050306fa792d1ba1e61dc566f210c104f33a8ad6feae6d527977f2613da98` |
| `.version` | `140` |
| wp12i initrd | `e4a5b7ea7f2de47f887ac565b0a9c2303f5a533cda2122c30810d4dc79159bd9`（未改） |

官方产物（只读）：

| 对象 | 大小 (B) | SHA-256 |
|---|---:|---|
| `routeros-7.26beta7-arm64.npk` | 13,968,370 | `29d3e0c2d0b75b9cf733c1e58f6c8af4588259995eff0c0c2def45e1438196b6` |
| `Image726` | 12,430,312 | `fc16f87b40589c153c4b47282efcf4a5b8f11b8c1ade1f693be7a6b6ae8a4afa` |
| `chr_initramfs.cpio`（7.23.8 CHR） | 169,984 | `23cdc872baa31439258c01f20681de7e1f464429df49c74ee1797597860e1929` |
| `chr-7.23.8-arm64.img`（基线磁盘） | 134,217,728 | `90b27134f4937b9d3e1c3dde644dc1970e501c31fc1eb23138441453321ccd54` |
| 官方 `virtio_net_726.ko` | 46,176 | `147ccec441dbe9eb8562d392abbaee642051544358915990183c194581b10102` |
| 官方 `sbin/sysinit`（REA） | 71,744 | `430b17a8b092aeabd3a19f3e1add4319debfdeaa46776aa2ff9dfffa230133a6` |
| 官方 `nova/bin/loader`（REA） | 84,016 | `50089c18cb8b32bf9ba8dcf43bf0cdfa319197e2a886321ad2a2a56944b81660` |

派生引导件（本波构建）：

| 对象 | SHA-256 |
|---|---|
| `glue_init`（AArch64） | `a9e943b5ef19ff7ca1457a2e2f8c17c6664185b9fd2dd6075e6ad25cd25289d0` |
| `monitor`（AArch64） | `089e8e367babf4787baac3ca8ecc589249b1499a578f685f5f4fea5651470639` |
| `preload_offl`（AArch64） | `64760e59e9458f4f2ec485924e8a6b1eec8cde2dd9833005bbfc5f2b010b6f48` |
| `preload-initrd.cpio` | `38af8eaac9fcd6ab484a35057f80357dd2ed7e56ad6f69f8c96a3bf9cd6395a7` |

### 7.2 `/srv/tftp` 零写入

- 本波结束快照：`find /srv/tftp -type f -exec stat -c "%n|%s|%y" {} + | sort`，
  与本波前 wp12k 快照（`m2/evidence/tftp_wp12k_raw.txt` 的记录行）**逐条 diff = 0 行**（504/504 文件）；
  记录集规范哈希 `d42a6a9f9a74c0480cb1e8d95aa79ed8ee81c15446218ce49612c66972508910`（504 条）。
  注：wp12k notes 中的 `b2ee49d5…` 系另一种规范化的哈希，本波以“与 wp12k 原始快照逐条 diff=0”为准。

### 7.3 凭据

- 管理员口令仅由 `/home/free/real/ros_ffsw_50.py` 在进程内派生并经串口输入（不回显、不写日志）；
- `ppp_test_secret.env` 本波未使用；
- 交付脚本/文档不含任何口令；日志中 `Password:` 行无输入回显；扫描交付件未见凭据明文。

### 7.4 自检

- [x] 仅服务器端；未上板、未接触板卡串口/继电器/管理 CLI。
- [x] 未 git commit/push。
- [x] 未写 `/srv/tftp`（§7.2，逐条 diff=0）。
- [x] `$K` 字节不变；未重建内核/模块（§7.1）。
- [x] 官方产物只读；派生文件全部落 `m3/` 并留哈希（§7.1）。
- [x] E1：官方内核能力扫描 + 身份验证 + 官方配对两路径引导到登录提示（§2）。
- [x] E2：如实记录为 **未执行（BLOCKED）**，附阻断证据与仪表缺口（§3、§4）。
- [x] 未将“未测得”表述为“不楔死”；归档 CONFIRM 维持（§3.4）。
- [x] 证据清单 `SHA256SUMS.wp12l` 自校验通过。

---

## 8. 交付文件

运行目录（权威）：`/home/free/xg-ros/qemu-xg/m3/`
（`artifacts/`、`logs/`、`scripts/`、`rea/`；`artifacts/` 含 643 MB 磁盘/镜像，不入交付副本）。

交付副本 `$S/qemu/m3/`：

| 子目录 | 内容 |
|---|---|
| `scripts/` | `run_official.sh`、`glue_init.c`、`preload_offl.c`、`monitor.c`、`logdumper.c`、`init_tracer.c`、`mkcpio.py`、`npk726_probe.py` |
| `evidence/` | `npk726_probe.txt`；引导日志 `b0/b1a/b1b/b18/b20/b21/b22/b23/b24/b28/b33/b37/b45/b49/b50`；monitor 日志 `mon3/mon8/mon9/mon10/mon21/mon22` |

本文：`$S/qemu/wp12l_official_diff_notes.md`；哈希清单：`$S/qemu/SHA256SUMS.wp12l`。

关键复现入口（服务器）：

```sh
M=/home/free/xg-ros/qemu-xg/m3
# 路径 A：官方内核 + 官方 NPK 用户态 + glue
cd $M && K=$M/artifacts/Image726 I=$M/artifacts/glue.cpio \
  D=$M/artifacts/chr726fresh.img MODE=uefi \
  APPEND="console=ttyAMA0,115200 ignore_loglevel" \
  LOG=$M/logs/repro-A.log ./scripts/run_official.sh start
# 路径 B：官方内核 + wp12i compat initrd + preloader
cd $M && K=$M/artifacts/Image726 I=$M/artifacts/preload-initrd.cpio \
  D=$M/artifacts/chr726fresh.img MODE=uefi \
  APPEND="$(cat /home/free/xg-ros/qemu-xg/bootargs.qemu)" \
  LOG=$M/logs/repro-B.log ./scripts/run_official.sh start
```

（路径 A 的 `glue.cpio` 由 `mkcpio.py` 以 `glue_init` + 官方 `virtio_net_726.ko` 构建；
路径 B 的 `preload-initrd.cpio` 构建方法见 §2.4 与 `scripts/preload_offl.c`。）
