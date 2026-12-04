# 内核支持补丁说明

本目录把 RouterOS 7.x（Linux 5.6.3）数据面所需的私有内核接口加回一份
**可写的 6.18.60 内核副本**。原 PONWRT build_dir 树保持只读。

## 内核副本

```
/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60
```

由原树 `cp -a` 得到，然后反向应用并删除以下 fwdfast 补丁：

| 补丁 | 内容 | 处理 |
|---|---|---|
| `990-xg-040g-md-fwdfast-kernel-hooks.patch` | `include/linux/fwdfast_hooks.h`、`net/core/dev.c`、`net/netfilter/core.c` 钩子 | 反向应用 |
| `991-xg-040g-md-fwdfast-driver.patch` | `drivers/net/fwdfast/*`、`drivers/net/{Kconfig,Makefile}` | 反向应用 + 删除残留 |
| `992-xg-040g-md-xt-fastpath.patch` | `net/netfilter/xt_fastpath.c` 及 Kconfig/Makefile | 反向应用 |
| `996-xg-040g-md-fwdfast-percpu-reserve.patch` | `include/linux/percpu.h` | 反向应用 |
| `997-xg-040g-md-mpls-fastpath.patch` | `include/net/mpls_fp.h`、`net/mpls/af_mpls.c` | 反向应用 |

`drivers/net/ffsw` 保留，其对 `fwdfast_switch.h` 的依赖换成
`drivers/net/ffsw/ffsw_switch_hw_ops.h` 的本地 ABI 结构体。

## 应用脚本

```bash
python3 apply_kernel_support.py /home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60
```

脚本幂等。它新增/修改：

1. `include/linux/ros_fastpath.h`
   - `struct fp_buf`、`struct fp_dev`、`struct fp_dev_pcpu_stats`
   - `rx_handler_hook`、`tx_handler_hook`、`netif_receive_try_fp`
   - `fp_ptype_all_changed`、`fp_nf_changed`、`fp_xfrm_changed`
   - `rx_handler_jump`、`tx_handler_jump`
   - `per_cpu_netif_receive_depth`、`per_cpu_port`、`per_cpu_xmit_switched`
   - `arm_noncoherent_io`、`dev_lockless_classify`
2. `struct net_device`
   - `l2mtu`、`mplsmtu`
   - `struct fp_dev fp`（旧 5.6 偏移 0x6f8 的等价物）
3. `struct net_device_ops`
   - `ndo_fast_path_xmit`、`ndo_xmit_commit`
4. `net/core/dev.c`
   - 钩子定义与 `EXPORT_SYMBOL_GPL`
   - `dev_add_pack`/`dev_remove_pack` 的 `fp_ptype_all_changed` 通知
   - `__netif_receive_skb_core` 的 `rx_handler_hook` 调用
   - `__dev_queue_xmit` 的 `tx_handler_hook` 调用
5. `net/netfilter/core.c`
   - `nf_register/unregister_net_hook` 的 `fp_nf_changed` 通知
6. `net/sched/sch_generic.c`
   - `dev_lockless_classify` 定义与导出
7. `net/mpls/af_mpls.c`
   - `mpls_dev_mtu()` 使用 `l2mtu`/`mplsmtu`
8. `drivers/net/ppp/{ppp_generic.c,pppoe.c}`
   - 导出 `ppp_start_xmit`、`ppp_get_stats`、`pppoe_xmit`、
     `pppoe_chan_ops`、`pppoe_net_id`

## 重新构建

```bash
cd /home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60
export PATH=/home/free/xg-040g-md/src/ponwrt/staging_dir/toolchain-aarch64_cortex-a53_gcc-14.4.0_musl/bin:$PATH
export STAGING_DIR=/home/free/xg-040g-md/src/ponwrt/staging_dir/toolchain-aarch64_cortex-a53_gcc-14.4.0_musl
make ARCH=arm64 CROSS_COMPILE=aarch64-openwrt-linux-musl- -j$(nproc) Image.gz modules
```

`make modules` 会刷新 `Module.symvers`，外部模块构建依赖它。

## 注意

- 该副本只用于本项目；不要指回 OpenWrt 构建系统，否则会与只读原树冲突。
- 修改 `netdevice.h`/`percpu.h` 会触发大范围重建（约 15–30 分钟）。
- `per_cpu_port`、`per_cpu_xmit_switched`、`arm_noncoherent_io` 的导出需要
  在最终一次内核重建后才会出现在 `Module.symvers`。
