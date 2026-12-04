# harness/ — QEMU 预验证与门禁

服务器路径：`/home/free/xg-ros/qemu-xg/`（实验环境）。本目录是其中 **可运行脚本与门禁源码**
的快照；生成镜像/initrd、串口原始日志、证据目录均不随仓库提供。

## 1. 目录

| 路径 | 内容 |
|---|---|
| `qemu/run.sh` | 通用 QEMU 启动/停止/串口控制 |
| `qemu/wp12ag_run.sh` | wp12ag 阶段启动器 |
| `qemu/wp12c19r_run.sh` | C19/bonding 门禁启动器（含镜像身份校验） |
| `qemu/wp12c40_dbg_run.sh` | Boot #40 调试启动器 |
| `qemu/ros_dbgsh.py` | guest Linux root shell（dbgsh）客户端 |
| `qemu/ros_nl_dump.py` | Netlink 注册/消息转储工具（MARK rev2/rev3 判据） |
| `qemu/serial-hold.py` | 串口 socket 保持/转发 |
| `qemu/bootargs.qemu`、`qemu/insmod.qemu` | 启动参数与预载模块列表 |
| `qemu/m3/` | 里程碑 3 的通用引导/追踪/probe 工具（`glue_init.c`、`init_tracer.c`、`logdumper.c`、`monitor.c`、`mkcpio.py`、`npk726_probe.py`、`run_official.sh`） |
| `gate/` | `wp12merge_gate` 内核门禁模块源码（C1–C5/C19/P4/Q1 等） |
| `fixtures/` | `virt-qemu-2g2c.dtb`（QEMU virt 2G/2C 设备树 fixture） |

## 2. 未随仓库提供的 harness 组件（credscan 后剔除）

以下文件因包含凭据值或凭据读取/派生逻辑，按零容忍纪律 **不进入仓库**：

- `m2/` 里程碑 2 PPPoE harness（`m2lib.py`、`e2_baseline.py`、`e3_phase.py`、
  `planb_*`、`relay.py`、`peer_console.py`、`run_peer.sh` 等）——读取
  `ppp_test_secret.env`；
- `m3b/` CHR 差分 harness——其中一个文件含硬编码 lab CHR 口令值；
- `ros_serial.py`、`validate_milestone1.sh`——包含从实验室私有文件派生口令的逻辑；
- `rosenv.sh`——凭据派生辅助脚本。

这些属于历史里程碑工具，不是 EN7581 最终门禁的必需件。需要 RouterOS CLI 自动化时，
请使用自己的安全凭据注入方式（本仓库不提供任何凭据读取代码）。

## 3. 运行前置（不随仓库提供）

- 内核 `Image.gz`（本仓库预期 sha `14d272659463982a4a84d2da1a46055e3d69b9bcdd88dd1bd61848d057e92e73`）；
- 基线 initrd（由用户自己的官方 RouterOS 7.26beta7 rootfs 转制，见 `build/initrd/`）；
- `qemu-system-aarch64`（`-M virt`，cortex-a53，2G/2C）；
- 凭据（如需要）由用户通过环境变量或自己的工具注入。

## 4. 启动

`wp12c19r_run.sh` 是 C19/bonding 门禁的启动器，内含镜像身份校验：

```bash
export INITRD=<your patched initrd.cpio>
./qemu/wp12c19r_run.sh start
./qemu/wp12c19r_run.sh status
./qemu/wp12c19r_run.sh stop
```

默认端口（host `127.0.0.1`）：SSH 10214、dbgsh 15424、REST 10210、telnet 10213、
WinBox 10211。`MODE=gate` 时 `ros.insmod` 预载：

```
/packet_hook.ko,/xt_misc.ko,/phy_helper.ko,/switch.ko,/wp12merge_gate.ko
```

生产模式使用 `wp12c40_dbg_run.sh`（或按 `ros.insmod` 约定调整成员）。

### 4.1 DTB fixture

`fixtures/virt-qemu-2g2c.dtb` sha256：

```
7c1859f68ea7ea73b70d207f0d8b630ec03554ceec5218d3190d0fdc2e049d14
```

启动脚本会校验该哈希。该 DTB 是 QEMU virt 2G/2C 的测试 fixture；生成它的 `.dts` 源
未保存在实验服务器上（**假设/待证**：如需重建，应使用与 2G/2C 匹配的 virt DTS 重新生成，
并在 `qemu/*.sh` 中更新 `DTB_SHA`）。

## 5. 门禁模块

`gate/` 是 `wp12merge_gate.ko` 的源码快照（含 en7581 后端副本与 `merge_gate_*` 测试）。
`Makefile.lab-original` 是实验服务器原版（绝对路径）；`Makefile` 是仓库适配版：

```bash
make -C <patched kernel> M=<repo>/harness/gate \
     MODROOT=<repo>/modules ARCH=arm64 CROSS_COMPILE=<prefix> modules
```

门禁通过 debugfs/ioctl 验证 C1/C2/C3/C4/C5/C19/P4/Q1 边界；结果解释见
`docs/notes/switch/` 与 `docs/notes/kernel/`。

## 6. 已记录结果（Boot #40 Phase P）

`20_p2_qemu` 判定 **PASS**：

```
C3 pass=12 fail=0
C19 pass=37 fail=0
C1 pass=47 fail=0
C2 pass=11 fail=0
C4 pass=11 fail=0
C5 pass=9  fail=0
P4 pass=23 fail=0
Q1 pass=34 fail=0
RESULT M1=34/0 M3=12/0 M4=47/0 M5=11/0 M6=11/0 M7=9/0
crash reparse: raw=1 remaining=0 -> PASS
```

## 7. 证据纪律

- 串口日志、QEMU 控制台、initrd/ITB 成品、`logs/`/`evidence/` 目录均不随仓库提供。
- 本仓库的 `docs/` 只保留工程报告与设计记录（文本），不含原始串口转储。
- 本仓库不包含任何硬编码凭据、凭据派生脚本或密钥。
