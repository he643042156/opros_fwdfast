# fwdfast_kmod — RouterOS 数据面转发框架源码恢复

本目录按 RouterOS 7.26beta7 arm64 的伪代码恢复数据面转发框架及通用协议模块。
目标内核是 PONWRT 的 Linux 6.18.60（Airoha AN7581），但**不使用**此前的
`fwdfast` 实现；`fwdfast` 相关补丁已从内核工作树中全部移除。

## 1. 内核工作树

原内核树保持只读，所有修改都在副本上进行：

```
/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60
```

构建步骤：

```bash
cd /home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60
export PATH=/home/free/xg-040g-md/src/ponwrt/staging_dir/toolchain-aarch64_cortex-a53_gcc-14.4.0_musl/bin:$PATH
export STAGING_DIR=/home/free/xg-040g-md/src/ponwrt/staging_dir/toolchain-aarch64_cortex-a53_gcc-14.4.0_musl
make ARCH=arm64 CROSS_COMPILE=aarch64-openwrt-linux-musl- -j$(nproc) Image.gz
```

已移除的 fwdfast 补丁（PONWRT `target/linux/airoha/patches-6.18/`）：

| 补丁 | 内容 |
|---|---|
| 990 | fwdfast kernel hooks（`include/linux/fwdfast_hooks.h`、dev.c/core.c 钩子） |
| 991 | `drivers/net/fwdfast/` 驱动 |
| 992 | `net/netfilter/xt_fastpath.c` |
| 996 | `include/linux/percpu.h` 预留 |
| 997 | `include/net/mpls_fp.h` + `af_mpls.c` fastpath |

`drivers/net/ffsw` 保留，仅把对 `fwdfast_switch.h` 的依赖换成
`drivers/net/ffsw/ffsw_switch_hw_ops.h` 中的本地 ABI 结构体。

## 2. 内核支持补丁

`kernel/apply_kernel_support.py` 把 RouterOS 需要的私有接口加回副本内核
（代码依据 RouterOS 伪代码/GPL 补丁自行重写，不是 fwdfast 实现）：

- `include/linux/ros_fastpath.h`：`fp_buf`、`fp_dev`、`fp_dev_pcpu_stats`、
  `rx_handler_hook`/`tx_handler_hook`/`netif_receive_try_fp`、
  `fp_ptype_all_changed`/`fp_nf_changed`/`fp_xfrm_changed`、
  `rx_handler_jump`/`tx_handler_jump`、`per_cpu_netif_receive_depth`、
  `dev_lockless_classify`。
- `struct net_device`：恢复 `dev->fp`（0x450 字节 `struct fp_dev`）、
  `l2mtu`/`mplsmtu`，`net_device_ops` 增加 `ndo_fast_path_xmit`/
  `ndo_xmit_commit`。
- `net/core/dev.c`：RX/TX 钩子调用点、`dev_add_pack`/`dev_remove_pack`
  的 `fp_ptype_all_changed` 通知。
- `net/netfilter/core.c`：`fp_nf_changed` 通知。
- `net/sched/sch_generic.c`：`dev_lockless_classify` 定义与导出。
- `net/mpls/af_mpls.c`：`mpls_dev_mtu()` 使用 `l2mtu`/`mplsmtu`。
- PPP/PPPoE：导出 `ppp_start_xmit`、`ppp_get_stats`、`pppoe_xmit`、
  `pppoe_chan_ops`、`pppoe_net_id`（供 pppoefp 恢复使用）。

补丁脚本是幂等的，重复执行不会重复插入。

## 3. 模块状态

| 模块 | 伪代码函数 | 状态 |
|---|---:|---|
| `packet_hook` | 629 | 框架核心 + addrlist + GRE + FastTrack 回调已恢复并编译通过（335 KB `.ko`）；tunnel/trafflow/sniffer/vrrp/ptp/rps/util/vlan/bond/IPv4/IPv6 子系统待补 |
| `mpls_fp` | 33 | 已恢复并编译通过（73 KB `.ko`） |
| `cls_fw` | 21 | 已按 RouterOS 语义改造并编译通过（112 KB `.ko`）：512 桶、`mark>>12`、lockless classify |
| `pppoefp` | 32 | 已恢复并编译通过（71 KB `.ko`）；依赖内核补丁导出的 PPP/PPPoE 符号 |
| `xt_misc` | 110 | 已恢复并编译通过（105 KB `.ko`）：addrlist/fastpathconn/priority 等 23 个 netfilter 对象 |
| `l2tp` | 222 | 恢复中 |
| `vxlan2` | 257 | 恢复中 |
| `unicl` | 203 | 恢复中 |
| `bridge2` | 1374 | 恢复中（439 个已定义函数） |
| `switch` | 247 | 恢复中（97 个具名函数，交换机驱动/switchdev/ethtool） |
| `traffic_gen` | 128 | 恢复中（报文构造器 + 每 CPU 定时器 + 注入 ioctl） |
| `dot1x` | 34 | 已恢复并编译通过（95 KB `.ko`）：misc 设备 + EAPOL 快速过滤 |
| `romon` | 33 | 已恢复并编译通过（71 KB `.ko`）：genl ROMON 控制面 + EtherType 0x88bf 快速过滤（prio 6） |
| `phy_helper` | 204 | 已恢复并编译通过（743 KB `.ko`）：77/77 导出 ABI（60 函数 + 17 数据）；P1 核心 + P2 SFP/i2c + P3 Airoha/QCA；8 个 Marvell ops 表按用户指示保留占位；P1 链路跟踪 get_settings bug 已修 |
| `alder_eth` | 435 | **参考后端（非本板驱动）**：IPQ9574（alder）参考实现，来自厂商镜像恢复；已恢复并编译通过（1388 KB `.ko`）：WP1–WP7 共 18 个目标文件 / 16787 行 C，435 个伪代码函数（部分折叠/内联）；全模块零未解析符号，单一导出 `qca81xx_soc_modify`；依赖 packet_hook,switch,phy_helper。本板 SoC 为 Airoha EN7581，板级驱动是 `en7581_fp` |
| `en7581_fp` | — | **本板后端（board backend），已完成**：EN7581 fast-path 后端 WP0–WP5 共 12 个目标文件 / 约 1.1 万行 C+头文件（~12k LOC 规模）；编译通过（1164 KB `.ko`），零编译器告警、零未解析符号、无导出（叶子模块）；依赖 packet_hook,switch,phy_helper；加载顺序 packet_hook → switch → phy_helper → air_en8811h → en7581_fp |

## 4. 公共 ABI

`include/fwdfast.h` 是模块侧 ABI，`kernel/ros_fastpath.h` 是内核侧 ABI。

- `struct fp_buf`：64 位描述符，`[47:0]` 地址、`[63:48]` 长度。
- `struct fp_handler`：16 字节注册对象，`+0x00` 回调、`+0x08` 索引、
  `+0x0a` 优先级；回调返回 `0`（未处理）、`-1`（丢弃/已消费）或
  `net_device *`（转发目标）。
- `struct fp_dev`：`dev->fp`，字段顺序与 RouterOS 补丁一致。
- `struct fp_handler` 优先级：`<24` 走 A 表，`>=24` 走 B 表。

## 5. 构建模块

```bash
K=/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60
W=/home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod
export PATH=.../toolchain.../bin:$PATH
export STAGING_DIR=.../toolchain...

make -C $K M=$W/packet_hook ARCH=arm64 CROSS_COMPILE=aarch64-openwrt-linux-musl- modules
make -C $K M=$W/mpls_fp KBUILD_EXTRA_SYMBOLS=$W/packet_hook/Module.symvers \
     ARCH=arm64 CROSS_COMPILE=aarch64-openwrt-linux-musl- modules
```

顶层 `Makefile` 按依赖顺序构建所有模块。

## 6. 已知差异

- `skb_bin` 的零拷贝 DMA 语义改为普通 kmalloc/kfree 拷贝；ABI 不变。
- mpls_fp 的 `rt_pw`/`nh_limit` 私有扩展尚未加入内核 MPLS 栈，相关分支
  在恢复代码中保留结构说明。
- `fw_xfrm_changed` 已导出，但 xfrm 调用点尚未接入。
- `per_cpu_port`/`per_cpu_xmit_switched`（bridge2 需要）尚未导出，待批量补入内核补丁。
- 服务器为 x86_64，只能验证交叉编译与 modpost；目标板 ARM64 的上板运行需另做。
