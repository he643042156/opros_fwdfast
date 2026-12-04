# XG-040G-MD QEMU 预验证 harness（里程碑 1）

在 ax3lab 上以 `qemu-system-aarch64 -M virt` 启动部署基线：
内核 #140（`Image.gz 14d27265…`）+ wp12i initrd（`e4a5b7ea…`）+
官方 RouterOS 7.26beta7 用户态（initrd 内原样）。

## 一键验证

```sh
/home/free/xg-ros/qemu-xg/validate_milestone1.sh
```

- 冷/热启动均可；PASS=0，FAIL=1，未就绪=2。
- 证据：`/home/free/xg-ros/qemu-xg/logs/validate-<TS>/`（含 `SHA256SUMS`）。
- 验证行为：MARK rev3 `ro_nl_dump`（板级 p70_regress 判据 B，同一工具/同一字符串）。

## 常规操作

```sh
./run.sh start|stop|status|console|send <text>
```

通道（host `127.0.0.1`）：SSH 8894（RouterOS CLI）、REST 8890、WinBox 8891、
telnet 8893、dbgsh 12222（guest Linux root shell）、串口日志
`logs/console.log`。

## 实验扩展

```sh
INSMOD=none BOOTARGS_EXTRA="ros.ip=10.0.2.15" \
QEMU_EXTRA="-netdev socket,id=wan,listen=127.0.0.1:19030 \
            -device virtio-net-device,netdev=wan,mac=52:54:00:12:35:01" \
./run.sh start
```

- `DTB`/`DTB_SHA`：默认 `virt-qemu-2g2c.dtb`（QEMU 生成，2G/2C）；
  回退 `ax3-qemu-patch.dtb`（`bb828a5a…`，已实测 PASS）。
- `INSMOD`：默认取 `insmod.qemu`（`/packet_hook.ko,/xt_misc.ko`）；
  `INSMOD=none` 不预载。PPPoE 实验不要预载 ppp 核心模块（Boot #19 操作面发现）。
- `MEM`/`SMP` 必须与 DTB 匹配（默认 2048/2）。

## 辅助工具

```sh
python3 ros_dbgsh.py "uname -a" "cat /sys/kernel/fp_dump"
python3 ros_nl_dump.py all qemu /tmp/nl.txt          # MARK rev2/rev3 注册
python3 ros_serial.py "/system identity print"       # 串口 CLI（补充通道）
```

凭据由 `rosenv.sh`/`ros_serial.py` 进程内派生，不回显、不落盘。
详细说明与里程碑 2 计划见
`$S/qemu/wp12j_qemu_harness_notes.md`
（`$S=/home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod/realdevice_merge/staging/wp12`）。
