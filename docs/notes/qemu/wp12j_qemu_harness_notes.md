# wp12j — XG-040G-MD QEMU 预验证 harness（里程碑 1）交付

- 日期：2026-12-02（服务器本地 CST）
- 角色：QEMU 预验证 harness 构建（里程碑 1）。对应用户新指令：
  “后续要做的实验也可以服务器起 qemu 验证，验证通过再下板复核”。
- 范围：**仅服务器端**；未上板、未 git、未写 `/srv/tftp`；未改动 `$K` 规范内核树。
- 基线：内核 #140（`Image.gz` `14d27265…`）+ wp12i initrd（`e4a5b7ea…`）+ 官方 RouterOS
  7.26beta7 用户态（initrd 内原样）。
- 结论：**WORKING**。一条命令冷启动 + 验证 **PASS（13/13 检查，约 30 s）**。

---

## 0. 结论速览

| 项 | 结果 | 证据 |
|---|---|---|
| Harness 状态 | **WORKING** | `$Q/logs/validate-20261202-055922/result.txt` |
| 启动到 RouterOS 用户态 | PASS；串口 `ax3-lab Login:`、`MikroTik 7.26beta7` | `$Q/logs/validate-20261202-055922/console.log` |
| CLI 通道 | **SSH `127.0.0.1:8894`（admin）+ REST `127.0.0.1:8890`**；串口 CLI 为补充通道 | `ssh_resource.txt`、`rest_resource.json` |
| 网络模式 | slirp `10.0.2.0/24`，guest `10.0.2.15`，hostfwd 5 端口 | 本文 §5 |
| 配置增量 | **无**（未重建内核/未改 initrd/未动 `$K`） | 本文 §8；`$K` 哈希表 |
| 里程碑 1 验证行为 | MARK rev3 经 `ro_nl_dump`：`IPT_TARGET table=mangle … name=MARK rev=3 size=48` | `ro_nl_dump_qemu.txt`；板级参照同字符串 |
| 一键复现 | `$Q/validate_milestone1.sh` | 本文 §7 |
| `/srv/tftp` | 零写入（快照与 wp12i 波后逐文件一致，504 文件） | `$Q/logs/…`；快照 sha `9182d376…` |

---

## 1. 目标、约束与验收

里程碑 1 目标：在 ax3lab 上用 `qemu-system-aarch64` 启动项目内核 #140 + wp12i initrd，
到达 RouterOS 管理面（CLI），并用一个**板级已验收行为**做 harness 自验证；不要求本轮完成
PPPoE-in-QEMU 或生命周期楔死复现（属里程碑 2）。

硬约束执行情况：

- R-07：全部访问 `ssh -F C:/Users/hwb/.ssh/config ax3lab`。
- R-09：未 git commit/push。
- 未上板、未接触板卡串口/继电器/管理 CLI。
- `/srv/tftp` 零写入：本波结束后快照与 wp12i 波后快照**逐文件一致**（§8.2）。
- `$K=/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev`：
  本波只读；`.config`/`Image.gz`/`Image`/`vmlinux`/`System.map`/`Module.symvers`/`.version`
  与 wp12i 交付身份一致（§8.2）。
- initrd 原样复用，未做 QEMU 变体；官方 RouterOS 用户态 payload 零改动。

---

## 2. E1 调研：服务器与既有 QEMU 资产

### 2.1 服务器

| 项 | 值 |
|---|---|
| 主机 | ax3lab / `ubuntu`，`free@192.168.50.112` |
| 宿主内核 | `Linux ubuntu 6.8.0-151-generic #151-Ubuntu SMP … x86_64` |
| QEMU | `qemu-system-aarch64` 8.2.2（Debian 1:8.2.2+ds-0ubuntu1.18），`/usr/bin/qemu-system-aarch64`，sha256 `b511b60cc31479b71dfdd589e6c981ae37b20ef0e75adc5a57bb0d6737e9b30c` |
| 资源 | 12 vCPU / 15 GiB RAM；`/home/free` 可用约 478 GB |
| 相关能力 | `/dev/net/tun`（666）、`unshare -Urn` 用户+网络命名空间可用（veth 已实测可建）、宿主 `pppoe-server`（amd64）、docker 客户端有但 **daemon 未运行**、`free` 在 sudo 组但 `sudo -n` 需要密码 |

### 2.2 既有 QEMU 资产与复用

| 资产 | 路径 | 本波用途 |
|---|---|---|
| AX3 CHR QEMU 启动器 | `/home/free/ros-work/ros-qemu.sh` | 参考 `-M virt -cpu cortex-a53`、virtio-net、hostfwd 模式 |
| AX3 NPK 内核 + CHR initramfs | `/home/free/ros-work/npk-qemu.sh` | 参考 `-kernel/-initrd/-append console=ttyAMA0` |
| XG compat QEMU 启动器（直系祖先） | `/home/free/handoff-repo/code/ros-compat/scripts/run-xg-compat.sh`（同源 `/home/free/xg-ros/scripts/run-xg-compat.sh`） | `-M virt` + `ax3_qemu_patch.dtb` + `ros.elf=/nova/bin/loader` 启动参数 + `serial-hold.py` |
| AX3 用 QEMU virt DTB（带 AX3 root compatible 补丁） | `/home/free/ros-fwd/artifacts/ax3_qemu_patch.dtb`（sha `bb828a5a…`，7,896 B） | 首轮验证；保留为回退 DTB |
| compat init 源码 | `/home/free/xg-ros/scripts/compat_init.c`、`/home/free/xg-ros/tools/compat_init.c` | 分析 `ros.*` 参数语义（最终以 wp12i initrd 内 `/init` 实测行为为准） |
| 板级回归脚本 | `$S/board12_wp12f/tools/p70_regress.py`、`p7_nl.py` | 里程碑 1 验证判据来源 |
| `ro_nl_dump` 工具 | `$S/board5_diag/tools/ro_nl_dump.gz`（sha `64c21ccd…`；解压件 sha `d0e83db6…`） | QEMU 内运行同一工具做 netlink dump |

结论：AX3/XG 既有经验可直接复用为 `-M virt -cpu cortex-a53` + virtio-net + PL011 串口 +
slirp hostfwd；本项目只需把“被启动的三件套”换成部署基线（#140 + wp12i + QEMU DTB）。

### 2.3 关键判断

- QEMU 不模拟 EN7581：平台驱动（switch/phy_helper/air_en8811h/en7581_fp）不加载，
  用户态不受影响（§4.4）。
- 兼容层 `compat init` 自带 QEMU 缺省：按 MAC `52:54:00:12:34:56` 选管理网口、
  缺省地址 `10.0.2.15/24 gw 10.0.2.2`、`ros.nicup=1` 拉起额外网口。
  这使 wp12i initrd 无需任何修改即可在 QEMU 起网（§4.1）。

---

## 3. E2 机器模型与内核

### 3.1 启动命令（harness 固化）

```sh
qemu-system-aarch64 \
  -M virt -cpu cortex-a53 -m 2048 -smp 2 \
  -dtb $Q/virt-qemu-2g2c.dtb \
  -kernel $K/arch/arm64/boot/Image.gz \
  -initrd /home/free/xg-ros/build/initrd-fp-p0-wp12i.cpio \
  -append "$(cat $Q/bootargs.qemu)" \
  -chardev socket,id=ser0,path=$Q/console.sock,server=on,wait=off,logfile=$Q/logs/console.log \
  -serial chardev:ser0 -monitor unix:$Q/monitor.sock,server=on,wait=off \
  -netdev user,id=mgmt,net=10.0.2.0/24,host=10.0.2.2,dhcpstart=10.0.2.15,<hostfwd…> \
  -device virtio-net-device,netdev=mgmt,mac=52:54:00:12:34:56 \
  -display none -no-reboot -daemonize -pidfile $Q/qemu.pid
```

启动参数文件 `$Q/bootargs.qemu`（单行）：

```
console=ttyAMA0,115200 ignore_loglevel rdinit=/init mtdram.total_size=8192
mtdparts=mtdram0:64k(boot),64k(p1),-(p2) ros.elf=/nova/bin/loader ros.keepinit=1
ros.bg=/nova/bin/sstore,/nova/bin/mode,/nova/bin/crossfig ros.boardname=xg-040g-md
ros.nicup=1 ros.novirtiotest=1 ros.norename=1 ros.ueventinject=1 ros.dbgsh=2222
panic=0 panic_on_warn=0
```

其中 `ros.insmod=/packet_hook.ko,/xt_misc.ko` 由 `$Q/insmod.qemu` 在启动时追加
（可用 `INSMOD=none` 关闭，见 §7.3）。

### 3.2 DTB

- **默认 DTB：`$Q/virt-qemu-2g2c.dtb`**，7,680 B，sha256
  `7c1859f68ea7ea73b70d207f0d8b630ec03554ceec5218d3190d0fdc2e049d14`。
  由本机 QEMU 8.2.2 自身生成（可审计、无外部依赖）：

  ```sh
  qemu-system-aarch64 -M virt,dumpdtb=/tmp/virt.dtb -cpu cortex-a53 -m 2048 -smp 2 -display none
  dtc -I dtb -O dtb -o $Q/virt-qemu-2g2c.dtb /tmp/virt.dtb
  ```

  内容核对：2 个 `cortex-a53` CPU、2 GiB memory@0x40000000、GICv2
  （`arm,cortex-a15-gic`）、PL011@0x09000000、32 个 `virtio_mmio@…` 槽位、
  `/chosen` 含 `stdout-path` 与 kaslr/rng seed。
- **回退 DTB：`$Q/ax3-qemu-patch.dtb`**，7,896 B，sha256
  `bb828a5a5897fb84ce09cec346c7ae15557716e13567abd3f01e45ed083692f9`
  （AX3 项目的 QEMU virt DTB，仅 root compatible 带 AX3 字符串；本总线同样 PASS）。
  可用 `DTB=$Q/ax3-qemu-patch.dtb DTB_SHA=bb828a5a… ./run.sh start` 切换。
- 兼容 init 与官方用户态均不读取 `/proc/device-tree/compatible`（源码与 `/init`
  字符串核对无命中），故默认使用纯 QEMU DTB；板卡自身的 EN7581 DTB
  (`xg-md-fp-p0-wp9dbg.dtb`) 在 QEMU 下不可用（非 QEMU virt 内存图），本 harness 不使用。

### 3.3 内核 #140 配置核对（全部已满足，无需增量）

```
CONFIG_ARM64=y            CONFIG_COMPAT=y          CONFIG_COMPAT_32BIT_TIME=y
CONFIG_SERIAL_AMBA_PL011=y  CONFIG_SERIAL_AMBA_PL011_CONSOLE=y
CONFIG_VIRTIO=y           CONFIG_VIRTIO_MMIO=y     CONFIG_VIRTIO_NET=y
CONFIG_PCI=y              CONFIG_PCI_HOST_GENERIC=y
CONFIG_BLK_DEV_INITRD=y   CONFIG_DEVTMPFS=y        CONFIG_MTD_MTDRAM=y
CONFIG_MODULES=y          CONFIG_NET_NS=y          CONFIG_USER_NS=y
CONFIG_NETFILTER=y        CONFIG_NETFILTER_XTABLES=y CONFIG_NETFILTER_XTABLES_COMPAT=y
CONFIG_IP_NF_IPTABLES=y   CONFIG_IP_NF_FILTER=y    CONFIG_IP_NF_MANGLE=y
CONFIG_IP_NF_NAT=y        CONFIG_IP6_NF_IPTABLES=y CONFIG_NF_CONNTRACK=y
CONFIG_BRIDGE=y           CONFIG_BRIDGE_NETFILTER=y CONFIG_NET_SCH_HTB=m
CONFIG_PPP=m              CONFIG_PPPOE=m           CONFIG_SLHC=m
CONFIG_WIREGUARD=m        CONFIG_KPROBES=y         CONFIG_KPROBE_EVENTS=y
CONFIG_DEBUG_FS=y         CONFIG_TRACING=y         CONFIG_FTRACE=y
```

注意：`CONFIG_VETH` **未设置**，且 initrd 的 6.18.60 模块树无 `tun.ko`
（仅 5.6.3 ARM32 副本）；这对里程碑 2 拓扑有决定性影响（§5.5、§9.2）。
`CONFIG_MACVLAN=m` 且 initrd 有 `6.18.60/…/macvlan.ko`。

### 3.4 内核/模块身份

- `Image.gz` 17,210,138 B `14d272659463982a4a84d2da1a46055e3d69b9bcdd88dd1bd61848d057e92e73`
- 解压 `Image` 42,084,360 B `5bd13870c8b90f6f2b860fb2956c71569012276f7c9a2d1ef55a6daa5c19218b`
- `vmlinux` 116,453,032 B `d4b0e0e366d1562c1862ec8125cbb0ae91b1ec950db862480546774a3260eba5`
- `System.map` 3,015,590 B `6f48382a81b9666242f14174585a8ca608c80bbc496d2123aa48dcefb9ccca3d`
- `Module.symvers` 567,990 B `8d6da9db5ce4ff59b5532d0db282842a2d023a1846e6c8a7a08d148c90476b7f`
- `.config` 135,052 B `7c5050306fa792d1ba1e61dc566f210c104f33a8ad6feae6d527977f2613da98`
- `.version` 内容 `140`

QEMU 直接加载 `Image.gz`（QEMU 内部解压），串口实测 banner 与部署一致：
`Linux version 6.18.60 … #140 SMP Wed Dec  2 03:41:53 CST 2026`（dbgsh `uname -a` 亦同）。

### 3.5 配置增量结论

**无。** 本波未编译任何内核/模块，未生成 O= 构建，未修改 `.config`。详见 §8。

---

## 4. E3 用户态 bring-up

### 4.1 initrd 复用与 compat init

- initrd **原样复用**：`/home/free/xg-ros/build/initrd-fp-p0-wp12i.cpio`，
  110,077,900 B，sha256 `e4a5b7ea7f2de47f887ac565b0a9c2303f5a533cda2122c30810d4dc79159bd9`，
  1,565 entries。
- `/init` 为静态 aarch64 ELF：847,224 B，sha256
  `7ea51b7a0d38220dad8e909f249ec13940f09c6f0678d96a3ae7375e9501347a`
  （与 `/home/free/xg-ros/build/fp-p0-initrd/root/init` 同哈希）。
- compat init 实测行为（串口日志）：
  - 按 MAC `52:54:00:12:34:56` 选中管理网口：`compat: management NIC eth0 (mac …)`；
  - `ros.norename=1` → 保留内核名 eth0；
  - 无 `ros.ip` 时使用内建 QEMU 缺省：`10.0.2.15/24 gw 10.0.2.2`，默认路由成功；
  - `/ros` 从 initramfs 提供（无 `/dev/vda`，`compat: using /ros from the initramfs`）；
  - `roscompat.ko`、`rpscompat` misc 节点、mtdram/mtdblock2、flashseed 绑定、
    `/pckg/option` 均就绪；
  - `ros.insmod` 子集加载：`packet_hook.ko`（WARN 后继续，`fast path framework loaded`）、
    `xt_misc.ko`（依赖 packet_hook，Live）。
- RouterOS loader（ARM32 EABI5，`magic=7f454c46 class=1 machine=40`）正常启动；
  `sermgr` 加载 `[serial-login]`/`[sermgr]` 配置并给出串口登录提示。

### 4.2 QEMU 启动参数与板级差异（仅 bootargs，非构建产物）

| 参数 | 板级（`/home/free/real/wp11/wp12a_bootargs_dbg.txt`） | QEMU harness | 原因 |
|---|---|---|---|
| console | `ttyS0,115200` | `ttyAMA0,115200` | QEMU virt 使用 PL011 |
| `ros.netif` | `eth4` | 省略 | compat init 按 MAC 自选 eth0 |
| `ros.ip/netmask/gw` | `192.168.50.136/24 gw .1` | 省略 | 用内建 `10.0.2.15/24 gw 10.0.2.2` 匹配 slirp |
| `ros.insmod` | 18 个模块（含 EN7581 平台驱动） | `packet_hook,xt_misc` | QEMU 无 EN7581 MMIO；平台语义留板级 |
| `ros.dbgsh` | `2222` | `2222`（hostfwd 12222） | Linux 侧调试 shell |
| 其余 `ros.*` | `ros.keepinit/bg/boardname/norename/nicup/novirtiotest/ueventinject` | 同 | 用户态 bring-up 所需 |

### 4.3 启动日志证据（canonical run，`console.log` 行号）

```
2:   Linux version 6.18.60 … #140 SMP Wed Dec  2 03:41:53 CST 2026
28:  Kernel command line: console=ttyAMA0,115200 … ros.insmod=/packet_hook.ko,/xt_misc.ko
144: compat: management NIC eth0 (mac 52:54:00:12:34:56)
148: compat: netdev eth0 10.0.2.15 netmask 255.255.255.0 gw 10.0.2.2
151: compat: using /ros from the initramfs
156: compat: roscompat.ko loaded
164: compat: insmod /packet_hook.ko
201: packet_hook: tunnel fast path loaded
202: packet_hook: IPv4 FastTrack engine initialised
204: compat: insmod /xt_misc.ko
205: packet_hook: fast path framework loaded
223: compat: /flash/rw seeded from the official flash
234: compat: netfilter extensions preloaded
553: ax3-lab Login: … （MikroTik 7.26beta7 串口登录提示）
```

- 串口 banner 与板级一致（#140），无 Oops/panic；`packet_hook_init` 的
  `dev_add_pack` WARN 为板级已知项（Boot #19 报告同样记录 1 条）。
- `write-sect-since-reboot=0`、`write-sect-total=0`（RAM-only）。

### 4.4 平台驱动缺失的影响

QEMU 不加载 `switch/phy_helper/air_en8811h/en7581_fp/portinfo/…`。效果：

- 无任何 EN7581 MMIO 探测，避免 QEMU 下的异常路径；
- RouterOS 用户态、netfilter/xtables、ppp/pppoe、bridge、VRF、路由、WireGuard
  等**硬件无关层**不受影响；
- 平台语义（GSW/QDMA/PHY/PON/NAND/LED）按用户指令继续只在板级验证。

### 4.5 管理面通道（CLI）

| 通道 | 地址 | 说明 |
|---|---|---|
| **SSH（主）** | `127.0.0.1:8894` → guest `10.0.2.15:22` | RouterOS SSH；`ssh admin@… "<命令>"` 直接执行 CLI，输出干净 |
| **REST（主）** | `127.0.0.1:8890` → guest `:80` | `/rest/system/resource` 等 JSON，适合自动断言 |
| Telnet | `127.0.0.1:8893` → guest `:23` | 可连接（IAC 协商），未作为主通道 |
| WinBox | `127.0.0.1:8891` → guest `:8291` | 预留 GUI 通道 |
| **dbgsh（Linux 侧）** | `127.0.0.1:12222` → guest `:2222` | compat init 的 root shell；模块、`/proc`、tracefs、`/sys/kernel/fp_dump`、`ro_nl_dump` |
| 串口 CLI（补充） | QEMU chardev socket + FIFO | `MikroTik 7.26beta7 / ax3-lab Login:`；`ros_serial.py` 自动登录。输出含 ANSI 重绘，仅作回退/交互 |

凭据：与板级相同的实验室 RouterOS 凭据，由 `rosenv.sh`/harness **进程内派生**，
不回显、不落盘；证据中无明文口令（§7.5）。

### 4.6 串口 CLI 证据

首次纯串口 boot 的日志（`$Q/logs/boot1-serialonly-console.log`，41,899 B，
sha256 `595f6d6b62da12f8ad56c692fb74815c88d62e0e12e8ee2c0fa1ba295727b62e`）中：

```
597: MikroTik 7.26beta7
598: ax3-lab Login: admin
602: Password:
672: [admin@ax3-lab] >
673: /system resource print …
687: board-name: xg-040g-md
693: 0 R ether1 ether 1500 65535 52:54:00:12:34:56
699: 0 10.0.2.15/24 10.0.2.0 ether1 main
```

说明：板级 debug 镜像无串口 Login，而 QEMU 下 flashseed 的 `serial-login` 配置生效，
串口 CLI 可用；但自动断言优先 SSH/REST。

---

## 5. E4 网络模式

### 5.1 slirp 设计

- `-netdev user,id=mgmt,net=10.0.2.0/24,host=10.0.2.2,dhcpstart=10.0.2.15,hostfwd=…`
- guest RouterOS 将 virtio-net 识别为 `ether1`，地址 `10.0.2.15/24`（comment `lab`，
  与 compat init 缺省一致），默认路由 `via 10.0.2.2`。
- 选择 slirp 的理由：里程碑 1 无需主机特权、无 L2 需求；管理面只用到 TCP 端口转发。
- 后续 epochs：slirp 不适合 PPPoE（IP 级），里程碑 2 需 L2（见 §5.5、§9.2）。

### 5.2 端口表（默认）

| host `127.0.0.1` | guest | 服务 |
|---|---|---|
| 8890 | 10.0.2.15:80 | RouterOS REST/HTTP |
| 8891 | 10.0.2.15:8291 | WinBox |
| 8893 | 10.0.2.15:23 | telnet |
| 8894 | 10.0.2.15:22 | SSH（CLI） |
| 12222 | 10.0.2.15:2222 | compat dbgsh（Linux root shell） |

### 5.3 客户机网络状态（canonical run）

- RouterOS：`/interface print` → `ether1`（MAC `52:54:00:12:34:56`，running）、`lo`；
  `/ip address print` → `10.0.2.15/24 ether1 main`。
- Linux（dbgsh）：`eth0 UP 10.0.2.15/24`、`lo`、`gre0/gretap0/erspan0`、`fp_rps`（fwdfast）。
- REST `/rest/interface` 中 `ether1` 带 `fp-rx-packet/fp-tx-packet/…` 计数
  （fwdfast 集成生效的直接证据）。

### 5.4 dbgsh

`ros.dbgsh=2222` 启动 compat init 的 `/dbgsh`（root Linux shell）。harness 的
`ros_dbgsh.py` 用 `echo D_BEGIN … echo D_END` 包裹命令。已用于：

- `uname -a`（内核 #140 身份）；
- `/proc/modules`（packet_hook/xt_misc/roscompat Live）；
- `ip -br addr` / 路由；
- `cat /sys/kernel/fp_dump`（15 个快路径 handler：packet_hook IPv4×12、IPv6、slow）；
- `ro_nl_dump` 上传与运行（§6）。

### 5.5 面向里程碑 2 的 L2 约束（实测结论）

- 客户机内核 #140 **无 `CONFIG_VETH`**；`ip link add … type veth` 实测
  `RTNETLINK answers: Not supported`；initrd 无 6.18.60 `tun.ko`。
  → 不能在 guest 内部用 veth/tap 造 L2 对端，除非做内核配置增量（本波禁止）。
- 宿主侧：`unshare -Urn` 可建 veth（无特权）；但宿主 `/dev/ppp` 为 `root:root 0600`
  且 docker daemon 未运行、`sudo -n` 需密码 → 以 `free` 身份在宿主运行 `pppoe-server`
  **当前不可行**，除非提供特权通道。
- 因此里程碑 2 主方案采用**双 QEMU + 用户态 L2 中继**（QEMU socket netdev，4 字节
  大端长度 + 以太帧；项目已有实现参考
  `/home/free/handoff-repo/code/ros-compat/scripts/ros-dp-test.py`），
  完全无特权、无内核增量、复用同一部署基线（§9.2）。

---

## 6. E5 里程碑 1 验证：MARK rev3（板级回归判据 B）

### 6.1 板级参照

- 脚本：`$S/board12_wp12f/tools/p70_regress.py`（判据 B）：
  ```
  C("mark_rev3_size48",
    "IPT_TARGET table=mangle" in dump and "name=MARK rev=3 size=48" in dump, …)
  ```
  其中 `dump` 由 `p7_nl.py` 上传/运行 `ro_nl_dump` 得到。
- 板级实测行：`$S/board12_wp12f/70_regress/netlink_mark.txt`
  `IPT_TARGET table=mangle idx=0 name=MARK rev=3 size=48`
  （`$S/board13_wp12g` 同）。
- 本验证只要求同一 target 注册（name/rev/size），idx 取决于当次 rule 顺序。

### 6.2 QEMU 执行（`validate_milestone1.sh` 自动完成）

1. SSH 添加 mangle 规则：
   `/ip firewall mangle add chain=output protocol=icmp action=mark-packet
    new-packet-mark=wp12j-qemu comment=wp12j-qemu passthrough=no`
2. `/ping 10.0.2.2 count=3` → `sent=3 received=3`。
3. `/ip firewall mangle print stats` → `output mark-packet 168 3`（3 包）。
4. `ros_nl_dump.py` 经 dbgsh 上传（busybox base64/gunzip/sha256sum 校验
   `d0e83db6…`）并运行，过滤输出：
   `IPT_TARGET table=mangle idx=3 name=MARK rev=3 size=48`。
5. 清理规则 `remove [find comment=wp12j-qemu]`。

### 6.3 结果

canonical 证据目录 `$Q/logs/validate-20261202-055922/`：

| 检查 | 结果 |
|---|---|
| REST board-name `xg-040g-md` | PASS |
| REST version `7.26beta7` | PASS |
| REST architecture `arm64` | PASS |
| REST `write-sect-since-reboot=0` | PASS |
| SSH CLI board-name | PASS |
| guest `uname` #140 | PASS |
| `xt_misc` Live | PASS |
| `packet_hook` Live | PASS |
| ping 3/3 | PASS |
| mangle MARK 规则 3 包计数 | PASS |
| `ro_nl_dump` `name=MARK rev=3 size=48` | PASS |
| mangle add rc=0 | PASS |
| `ro_nl_dump` rc=0 | PASS |

**verdict=PASS（13/13）**；canonical 证据 `start.txt` 05:59:23.6 → `result.txt`
05:59:52.3，冷启动到全部完成 **28.7 s**（另一次等价验证计时 30.1 s）。
QEMU 行与板级参照的 target 三元组完全一致（name/rev/size），仅 idx 不同。

### 6.4 计数差异说明

板级 Boot #21 记录“3 pkts/252 B”；QEMU 本轮同一 ping（payload 56）为“3 pkts/168 B”
（=3×56，该 hook 上按 ICMP 载荷计数）。板级 p70_regress 判据 B **不检查字节数**，
只检查 target 注册字符串；本验证按判据 B 对齐。若后续实验需要字节计数语义，
应使用与板级完全相同的规则链/报文尺寸重新建立基线（登记为未决项 §10）。

### 6.5 证据与哈希（canonical 目录内 `SHA256SUMS`）

| 文件 | sha256 | 说明 |
|---|---|---|
| `result.txt` | `9697704f4c9174a8b7e4cb7303f56fd5ce0fbcd86cb3e3fffc95bc3c91b71458` | verdict + 13 项 |
| `console.log` | `b5a3c7ed695f9d2adb629d4d2b4cdece43b007d26ad9981a307b977f2953e4e9` | 38,779 B 串口启动日志 |
| `rest_resource.json` | `9f41ad1bc8fe7b9f1da17f38e366e0e796ad48b1c46d2905df0e4aa05170647d` | REST 身份 |
| `ssh_resource.txt` | `926b0d6318089a3b90f8e5871a617464e934c9f1331871fd0d4d5310d3ac671e` | SSH CLI 身份 |
| `dbgsh_probe.txt` | `78676e3c369b07a06294fcfd311c6344f48a306e540e4ad9e1081202edad9389` | uname/modules/addr |
| `mangle_stats.txt` | `b7a1b9d28d10a0110d12c5332300b1c9ec01efc324d3c902193b77b5e8b14c19` | 3 包计数 |
| `ro_nl_dump_qemu.txt` | `d21963cec68cdced12ec9b4b328684cf9c376aa0b3e7aab6c1cb752ae804bb16` | MARK 行 |
| `ping.txt` | `3f06a8259914499b1784607af2ded74e4452d99db184839f9fdc27bda7e6745d` | 3/3 |
| 目录 `SHA256SUMS` | `9e5296cb1f589933e47de7f1c78503de06b63d1d2e3a9a5703a0ea0c8324b774` | 自校验清单 |

---

## 7. Harness 使用文档

### 7.1 目录与一键命令

- **运行目录（权威）**：`/home/free/xg-ros/qemu-xg/`
- 交付副本（本目录）：`$S/qemu/`（脚本、DTB、bootargs、证据副本；两者同哈希）
- 一键验证（冷/热启动均可）：

  ```sh
  /home/free/xg-ros/qemu-xg/validate_milestone1.sh
  ```

  退出码：0=PASS，1=FAIL，2=未就绪/环境错误。证据写入
  `$Q/logs/validate-<TS>/` 并生成 `SHA256SUMS`。

### 7.2 单步命令

```sh
$Q/run.sh start       # 身份校验（kernel/initrd/DTB 哈希）→ 启动 → 挂 serial-hold
$Q/run.sh status      # 进程、监听端口、日志尾部
$Q/run.sh console     # tail -f 串口日志
$Q/run.sh send "admin"        # 向串口 FIFO 写一行（串口控制台输入）
$Q/run.sh stop
```

### 7.3 环境变量（为后续实验保留的扩展点）

| 变量 | 默认 | 用途 |
|---|---|---|
| `INSMOD` | 取 `insmod.qemu`（`/packet_hook.ko,/xt_misc.ko`） | 覆盖 `ros.insmod`；`none` 表示不预载 |
| `BOOTARGS_EXTRA` | 空 | 追加启动参数（如 `ros.ip=… ros.netif=…`） |
| `QEMU_EXTRA` | 空 | 追加 QEMU 参数（如第二个 virtio-net + socket netdev，见 §9.2） |
| `MEM`/`SMP` | 2048/2 | 内存/CPU（需与 DTB 匹配；默认 DTB 为 2G/2C） |
| `DTB`/`DTB_SHA` | `virt-qemu-2g2c.dtb` / `7c1859f6…` | 切换/回退 DTB |
| `NET`/`NET_HOST`/`GUEST`/`DHCPSTART` | `10.0.2.0/24`/`10.0.2.2`/`10.0.2.15`/`10.0.2.15` | slirp 网络 |
| `WIN_PORT`/`SSH_PORT`/`TELNET_PORT`/`HTTP_PORT`/`DBG_PORT` | 8891/8894/8893/8890/12222 | hostfwd 端口 |

示例（未来的数据面实验）：

```sh
INSMOD=none BOOTARGS_EXTRA="ros.ip=10.0.2.15 ros.netmask=255.255.255.0" \
  QEMU_EXTRA="-netdev socket,id=wan,listen=127.0.0.1:19030 \
              -device virtio-net-device,netdev=wan,mac=52:54:00:12:35:01" \
  $Q/run.sh start
```

### 7.4 常用实验操作

```sh
# RouterOS CLI（干净输出）
. $S/board12_wp12f/tools/rosenv.sh
sshpass -e ssh -q -o StrictHostKeyChecking=no -o UserKnownHostsFile=/dev/null \
  -o PreferredAuthentications=password -p 8894 admin@127.0.0.1 "/system resource print"

# REST
curl -s -u "admin:$SSHPASS" http://127.0.0.1:8890/rest/system/resource

# Linux 侧（dbgsh）
python3 $Q/ros_dbgsh.py "uname -a" "cat /sys/kernel/fp_dump"

# netlink dump（MARK rev2/rev3 注册）
python3 $Q/ros_nl_dump.py all qemu /tmp/nl.txt

# 串口 CLI（补充；自动登录、应答终端查询）
python3 $Q/ros_serial.py "/system identity print"
```

### 7.5 凭据纪律

- 凭据由 `rosenv.sh`/`ros_serial.py` 从实验室管理文件**进程内派生**，不写入日志、
  不写入证据、不在命令行明文出现（SSH 使用 `sshpass -e` 环境变量）。
- 证据审查：canonical 证据中不含口令字符串。

---

## 8. 配置增量文档

### 8.1 结论

**本里程碑不需要任何内核配置增量、不需要 initrd 变体、不需要 O= 构建。**

- QEMU 所需能力（COMPAT/PL011/virtio-net/virtio-mmio/initrd/devtmpfs/mtdram/
  netfilter/kprobes 等）在 #140 `.config` 中全部已开（§3.3）。
- initrd 中 6.18.60 模块与内核版本一致；`/init` 自带 QEMU 缺省；官方用户态未改。
- 唯一“差异”是 **QEMU 专用 bootargs**（§4.2），属于启动配置而非构建产物。

### 8.2 身份表（本波前后一致）

| 对象 | 路径 | 大小 (B) | SHA-256 | 对照 |
|---|---|---:|---|---|
| kernel `Image.gz` | `$K/arch/arm64/boot/Image.gz` | 17,210,138 | `14d27265…` | 与 wp12i §8 相同 |
| kernel `Image` | `$K/arch/arm64/boot/Image` | 42,084,360 | `5bd13870…` | 与 wp12i §8 相同 |
| `vmlinux` | `$K/vmlinux` | 116,453,032 | `d4b0e0e3…` | 只读 |
| `System.map` | `$K/System.map` | 3,015,590 | `6f48382a…` | 与 wp12i §8 相同 |
| `Module.symvers` | `$K/Module.symvers` | 567,990 | `8d6da9db…` | 与 wp12i §8 相同 |
| `.config` | `$K/.config` | 135,052 | `7c505030…` | 与 wp12i §8 相同 |
| `.version` | `$K/.version` | 4 | 内容 `140` | 未变 |
| initrd | `/home/free/xg-ros/build/initrd-fp-p0-wp12i.cpio` | 110,077,900 | `e4a5b7ea…` | 与 wp12i §8 相同 |
| initrd `/init` | 同上 archive 内 | 847,224 | `7ea51b7a…` | 未变 |
| DTB（默认） | `$Q/virt-qemu-2g2c.dtb` | 7,680 | `7c1859f6…` | 本机 QEMU 生成 |
| DTB（回退） | `$Q/ax3-qemu-patch.dtb` | 7,896 | `bb828a5a…` | AX3 项目件 |
| QEMU 二进制 | `/usr/bin/qemu-system-aarch64` | — | `b511b60c…` | 8.2.2 |
| `/srv/tftp` 快照（波后终态） | `$S/qemu/evidence/wp12j_tftp_final_raw.txt` | 1,008 行/504 文件 | `9182d376…` | 与 wp12i 波后快照 `9182d376…` **逐字节相同** |

`/srv/tftp` 证明：快照（path|size|mtime + sha256）与
`$S/evidence/wp12i_tftp_after_raw.txt` 完全一致 → 本波零写入、零删除、零 mtime 变化。

### 8.3 若未来实验需要配置增量

按用户约束：优先 `make O=<out-of-tree>` 或复制树构建；不得改动 `$K` 的 `.config/
Image.gz/Module.symvers`。若无法 out-of-tree 实现，停止并报告选项。本波未触发此路径。

### 8.4 “被验证层字节不变”论证

harness 启动的三件套：

1. 内核 `Image.gz`：哈希与 wp12i 部署件一致（§8.2）；
2. initrd：哈希一致，1565 entries；官方 `/nova/bin/*`、bundle、5.6.3 模块副本未动；
3. 用户态运行在 QEMU 中，除 bootargs 外无注入、无替换。

因此里程碑 1 验证的是**真实部署配对**，不是 QEMU 专用重建件。

---

## 9. 里程碑 2 计划（PPPoE-in-QEMU + 生命周期楔死复现）

### 9.1 目标

在 QEMU 中建立与板级等价的 PPPoE client 会话，复现
`XG040G-PPP-LIFECYCLE-001`（Boot #19/#20/#21 已定性的生命周期楔死），
用快速 RAM 迭代验证 T2b/T2c/T2d/T1 修复方向，**验证通过后再下板复核**。

### 9.2 拓扑：双 QEMU + 用户态 L2 中继（无特权，推荐）

```
VM-C（client，现有 harness）            VM-S（peer）
qemu-system-aarch64 -M virt             qemu-system-aarch64 -M virt
  mgmt: slirp 10.0.2.15                   （不需要 mgmt，或 slirp 调试口）
  wan : -netdev socket,id=wan,listen=127.0.0.1:19030
        -device virtio-net-device,netdev=wan,mac=52:54:00:12:35:01
                                          wan : -netdev socket,id=wan,connect=127.0.0.1:19030
                                                -device virtio-net-device,netdev=wan,…
        └──────────── Python L2 中继（4B 大端长度 + 以太帧）────────────┘
```

- QEMU socket netdev 帧协议：`struct.pack("!I", len(frame)) + frame`
  （参考 `/home/free/handoff-repo/code/ros-compat/scripts/ros-dp-test.py` 的
  `recv_frame/send_frame`）。
- 为什么不用 guest 内 veth/tap：内核 #140 无 `CONFIG_VETH`、initrd 无 6.18.60
  `tun.ko`（§5.5 实测）。
- 为什么不用宿主 pppoe-server：`/dev/ppp` 0600 root、docker daemon 未运行、
  `sudo -n` 需密码；若后续提供特权通道，可作为单 VM + 宿主 Linux peer 的备选。

### 9.3 PPPoE 服务器两种实现

1. **先通：VM-S 用同一 wp12i 镜像的 RouterOS pppoe-server**
   - `/interface pppoe-server print` 菜单存在（空）；`/ppp profile` 默认 profile 可用；
   - 在 VM-S 配置 `pppoe-server` + `ppp secret`，与 VM-C 的 `pppoe-client` 对接；
   - 优点：零构建、官方用户态双端；用于先验证 L2 中继、PPPoE 封装、认证与数据面。
2. **保真：VM-S 用 Linux rp-pppoe-server**
   - 源码已存在：`/home/free/xg-040g-md/src/ponwrt/feeds/packages/net/rp-pppoe`；
   - 用 PONWRT OpenWrt 工具链（aarch64 musl）构建 `pppoe-server`，放入一个最小
     initramfs（或现有 OpenWrt rootfs）启动 VM-S；
   - 运行参数对齐板级 peer：
     `pppoe-server -k -I eth0 -C XG-LAB-AC -S xg-lab -L 10.70.0.1 -R 10.70.0.100 -N 4`；
   - 这是与板级 Boot #19/#20 peer 最接近的配置，建议作为生命周期实验的最终 peer。

### 9.4 客户端配置与验收（M2a）

- VM-C 第二个 virtio NIC 由 `QEMU_EXTRA` 注入，RouterOS 识别为 `ether2`。
- 凭据：`/home/free/real/wp12e/ppp_test_secret.env`（600，2 行）在实验脚本内读取，
  不落日志。
- `/interface pppoe-client add interface=ether2 service-name=xg-lab user=… password=… \
    add-default-route=yes use-peer-dns=no disabled=no`
- 验收（对齐 Boot #19 G2）：
  - `/interface pppoe-client monitor` 会话 up；
  - LCP ConfReq/ConfAck 双向、PAP 成功、IPCP 获址 10.70.0.x/32；
  - 双向 ping 5/5；
  - `/sys/kernel/fp_dump` 出现 `16 pppoefp_rx [ppoefp]`，`ppoefp_rx` 命中且
    `consumes>0`（Boot #20 对照）；
  - `write-sect 0/0`。
- 注意（Boot #19 操作面发现）：**不要预载 ppp 核心模块**
  （ppp_generic/pppoe/pppox/slhc），否则会抑制 ppoefp 快路径 handler 注册；
  本 harness 默认只预载 packet_hook/xt_misc，符合要求。

### 9.5 生命周期楔死复现（M2b）

按 `$S/ppp/wp12i_lifecycle_rea.md` §6.2 与 Boot #19 报告 §3 的两阶段：

- **Phase 1 负向对照**：错误口令 → PAP AuthNak → 本方 LCP TermReq；
- **Phase 2 已建立 client 移除**：正确口令建立 10.70.0.x → 官方 CLI 移除客户端。

观测（dbgsh + RouterOS CLI + SSH）：

1. `kprobe_events`（#140 已开 `KPROBES/KPROBE_EVENTS`；System.map 符号已核对）：
   `ppp_ioctl`、`pppoe_release`、`ppp_unregister_channel`、`ppp_disconnect_channel`、
   `ppp_release`、`register_netdevice`、`unregister_netdevice_queue`、
   `ksys_read`、`close_fd`、`do_sys_poll`、`dev_set_mtu`、`pppoe_flush_dev`；
   探针 FAIL-LOUD：任一 arm 失败即停止。
2. `/proc/<ppp pid>/fd` 快照（unit/channel fd 是否退役）；
3. `/proc/net/pppoe`、`/sys/class/net` 的 pppN 残留；
4. daemon utime/stime（R 自旋判据；板级参照 3 s Δstime +1530/+578）；
5. 官方 provider CLI 响应（`print`、`/ppp active print`、`/export terse` 超时判据）。

判定：与板级 Boot #19/#20 相同的“两阶段均楔死”即复现
`XG040G-PPP-LIFECYCLE-001`；若 QEMU 中不楔死，登记环境差异并比较事件序列
（QEMU TCG 的 µs 级时序不同，但事件顺序/返回值应一致）。

### 9.6 QEMU 快速迭代纪律

- RAM-only：无 NAND/无 flash 写入；`write-sect 0/0`；重启即恢复 flashseed 基线。
- 每次实验前后记录身份（kernel/initrd/模块哈希）与 `ros.insmod` 清单。
- QEMU 侧修复验证 PASS 后，再按 R-06 单飞锁/断电 ≥30 s 上板复核；
  平台语义实验仍只在板级。

### 9.7 资源与时序

- 双 VM：2×2 GiB 内存、2×2 vCPU；ax3lab 15 GiB/12 vCPU 可同时运行。
- 冷启动到 REST ready 约 15–30 s（本波实测）；整套 M2a 预计 <5 min。
- TCG 下 µs 级 kprobe Δ 不能与板级直接比较；以事件顺序、fd 退役、R 自旋、
  CLI 超时为判据。

---

## 10. 风险与未决问题

1. **mangle 字节计数语义**：QEMU 168 B vs 板级 Boot #21 252 B（同 3 包）。
   板级判据 B 只查 target 注册，不受影响；若后续要用字节计数做回归，需在
   QEMU/板级用同一规则链与报文尺寸重建基线。
2. **QEMU vs 板级时序**：TCG 模拟的调度/时钟与 EN7581 不同，kprobe 事件的
   µs 级时间差不可移植；以顺序/计数/状态为准。
3. **PPPoE peer 保真度**：首选 Linux rp-pppoe-server（源码在 PONWRT feeds）；
   若先用 RouterOS server 打通，需在结论中标注 peer 差异。
4. **特权通道缺失**：宿主 `/dev/ppp` 0600 root、docker daemon 未运行、
   `sudo -n` 需密码；因此宿主 peer/tap 方案暂不可用。双 QEMU 中继不依赖特权。
5. **串口 ANSI 重绘**：串口 CLI 输出含光标定位序列，自动断言优先 SSH/REST；
   `ros_serial.py` 已能登录并执行命令，但 transcript 需过滤。
6. **flashseed 服务使能**：REST/SSH/serial-login 来自 flashseed；若未来 initrd
   flashseed 变化，需重新确认管理通道（§7.1 一键验证会直接暴露）。
7. **DTB 兼容字符串**：默认纯 QEMU DTB 已验证；AX3-patched DTB 为回退。
   compat init/用户态均不依赖 root compatible（源码/字符串核对）。
8. **KASLR**：DTB 自带固定 kaslr-seed，地址可复现；不影响行为验证。
9. **no-reboot**：内核 panic 时 QEMU 退出（`-no-reboot`），证据保留在 console.log；
   一键验证以 REST ready 失败 + 日志尾部作为失败信号。

---

## 11. 自检（self-check）

- [x] 仅服务器端；未上板、未接触板卡串口/继电器/管理 CLI。
- [x] 未 git commit/push（R-09）。
- [x] 未写 `/srv/tftp`：本波快照与 wp12i 波后快照逐字节一致（504 文件，
      sha256 `9182d376…`）。
- [x] `$K` 规范内核树零修改：`.config/Image.gz/Image/vmlinux/System.map/
      Module.symvers/.version` 哈希与 wp12i 部署身份一致；未做任何构建。
- [x] initrd 原样复用（`e4a5b7ea…`），官方 RouterOS 用户态 payload 零改动；
      未制作 QEMU 变体。
- [x] 一键验证 PASS（13/13，冷启动 30.1 s）；证据目录自校验 `SHA256SUMS`。
- [x] 里程碑 1 验证行为与板级判据 B 同字符串（MARK rev3 size 48）。
- [x] 所有访问均 `ssh -F C:/Users/hwb/.ssh/config ax3lab`（R-07）。
- [x] 凭据零落盘/零回显。
- [x] 已知差异如实登记：mangle 字节计数语义、串口 ANSI、peer 保真度、
      特权通道缺失（§10）。
- [x] 未把平台语义（GSW/QDMA/PHY/PON/NAND/LED）纳入 QEMU 结论。

---

## 附录 A：交付文件

| 文件 | 说明 |
|---|---|
| `run.sh` | 启动/停止/状态/串口；身份校验；实验扩展变量 |
| `validate_milestone1.sh` | 一键里程碑 1 验证（REST/SSH/dbgsh/ro_nl_dump + 断言） |
| `ros_serial.py` | 串口 CLI 客户端（登录、终端查询应答、命令执行） |
| `ros_dbgsh.py` | dbgsh（TCP 2222）命令执行器 |
| `ros_nl_dump.py` | ro_nl_dump 上传/运行/提取（MARK rev3） |
| `serial-hold.py` | 保持串口连接 + FIFO 输入中继（sermgr 依赖） |
| `bootargs.qemu` | QEMU 启动参数（板级差异见 §4.2） |
| `insmod.qemu` | 默认预载模块子集（packet_hook,xt_misc） |
| `virt-qemu-2g2c.dtb` | 默认 DTB（QEMU 生成） |
| `ax3-qemu-patch.dtb` | 回退 DTB（AX3 项目，已实测 PASS） |
| `README.md` | 快速使用说明 |
| `evidence/validate-20261202-055922/` | canonical 验证证据（含 SHA256SUMS） |
| `evidence/boot1-serialonly-console.log` | 串口 CLI 登录/命令证据 |
| `evidence/wp12j_tftp_final_raw.txt` | `/srv/tftp` 波后终态快照（与 wp12i 波后相同） |
| `SHA256SUMS.wp12j` | 本目录自校验清单 |

## 附录 B：canonical 一键验证输出（摘录）

```
== milestone-1 validation, evidence: /home/free/xg-ros/qemu-xg/logs/validate-20261202-055922
== starting VM
id ok: kernel 17210138 B 14d272659463982a4a84d2da1a46055e3d69b9bcdd88dd1bd61848d057e92e73
id ok: initrd 110077900 B e4a5b7ea7f2de47f887ac565b0a9c2303f5a533cda2122c30810d4dc79159bd9
id ok: dtb 7680 B 7c1859f68ea7ea73b70d207f0d8b630ec03554ceec5218d3190d0fdc2e049d14
started qemu pid=1163298 log=/home/free/xg-ros/qemu-xg/logs/console.log
  slirp net=10.0.2.0/24 host=10.0.2.2 guest=10.0.2.15
  ros.insmod=/packet_hook.ko,/xt_misc.ko
  WinBox 127.0.0.1:8891  SSH :8894  telnet :8893  REST :8890  dbgsh :12222
PASS REST board-name xg-040g-md (1>=1)
PASS REST version 7.26beta7 (1>=1)
PASS REST architecture arm64 (1>=1)
PASS REST write-sect-since-reboot 0 (1>=1)
PASS SSH CLI board-name (1>=1)
PASS guest uname #140 (1>=1)
PASS xt_misc Live (1>=1)
PASS packet_hook Live (1>=1)
PASS ping 3/3 (1>=1)
PASS mangle MARK rule counted 3 packets (1>=1)
PASS ro_nl_dump MARK rev=3 size=48 (1>=1)
PASS mangle add rc=0 (1>=1)
PASS ro_nl_dump rc=0 (1>=1)
MARK line: IPT_TARGET table=mangle idx=3 name=MARK rev=3 size=48
Board ref: IPT_TARGET table=mangle idx=0 name=MARK rev=3 size=48
== verdict: PASS
```
