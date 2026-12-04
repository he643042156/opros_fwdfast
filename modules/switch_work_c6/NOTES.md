# switch — 恢复说明

源码：6 个文件，重建自 RouterOS 7.26beta7 arm64 `switch.ko`（247 个伪代码
函数）。`.ko` **552,448 B**，verify.sh rc=0，导出 **50/50** 与厂商一致
（49 个在模块内，`per_cpu_xmit_switched` 由内核补丁导出）。

## 官方分层（从厂商镜像确认）

```
switch.ko          框架：switch_type 注册表 / switchdev / NETLINK 31 / ioctl
   ↑ register_switch_type()
alder_eth.ko       芯片后端：283 个定义符号，含 PPE、EDMA、
                   phy_airoha_ops / phy_en8811_ops / phy_mv_88x3540_ops
   ↑ phy_setup()/phy_group_alloc()/...
phy_helper.ko      PHY 抽象层：phy_group_alloc/setup/enable/disable/mmd_rd/mmd_wr/
                   get_settings/set_settings/get_fecparam/set_fecparam/
                   read_eeprom_from_ethtool/sfp_of_get ...
```

`switch.ko` 本身不含 PHY 与寄存器代码：芯片相关操作全部经
`struct switch_type` 的 ops（偏移与 alder_eth.ko 的 .data 重定位表一致）
转发给后端。

## 源文件分工

| 文件 | 内容 |
|---|---|
| `switch_type.c` | `switch_type` 注册表（循环双链表，id 在 +0x10）、DT 节点遍历器 `switch_find_node`/`_next`、`switch_*` 分派 |
| `switch_core.c` | `alloc_switchdev`/`switch_setup_dev` 设备生命周期、`switch_pre_start`/`post_start`/`start`/`stop`/`cleanup`/`restart_task`、队列启停与唤醒、hang 检测、`switch_get_mac` |
| `switch_port.c` | 端口/主设备的 net_device_ops（按 `queues>1`、fastpath、features_check 组合出 8 套）、15 项 ethtool_ops、124 个统计名（厂商 .rodata 0x10abb8 的原顺序）、`switch_rx`/`switch_rx_fast`/`switch_tx`/`switch_select_queue`、`switch_ioctl`/`switch_port_ioctl`、`switch_init_of`/`switch_init_of_port`/`switch_init_add_overhead`/`switch_port_create`、SFP 传递、PHY lane-group 绑定 |
| `switch_dev.c` | switchdev event/attr_set/blocking 事件、port obj add/del、MDB 翻译（256 桶哈希 + 128 位成员位图）、FDB 事件工作、`switch_bond_add/del/set_state`、`switch_bond_event_work`、`switch_update_mc_flooding`、`switch_sched_mc_flood_update` |
| `switch_nl.c` | NETLINK 协议 31 控制面（handler 0x42a0），含 `switch_netlink_unicast_ex`/`multicast_ex` |
| `switch_abi_check.c` | 编译期 ABI 断言：`switch_type`/`switch_phy_ops`/`switch_mac`/`switch_port` 等结构偏移漂移即编译失败 |

## 导出符号覆盖

厂商 `switch.ko` 的 `__ksymtab_strings` 共 50 个符号，本模块 49 个一一
对应（`comm` 双向 diff 无缺无多），第 50 个 `per_cpu_xmit_switched` 由
`kernel/apply_kernel_support.py` 打进 `net/core/dev.c`
（`EXPORT_PER_CPU_SYMBOL_GPL`），bridge2（内建）与 switch.ko 共用。

`alder_eth.ko` 导入的 27 个 `switch_*` 全部提供，签名按厂商 ABI。

## 有意保留的转发/空实现

- eeprom/settings/pauseparam/fecparam 八个导出是**薄转发**：转给
  `&mac->master_phy` 上的 weak PHY 模块，PHY 不存在时返回
  `-EOPNOTSUPP`（与厂商无 PHY 时的返回一致）。
- `switch_rx`/`switch_rx_fast`/`self_test`/`ioctl` 按厂商设计分派到
  `type->` ops；后端未注册相应 ops 时返回错误。
- 厂商的 `macsec_empty_ops` 写入未复现（本内核 `CONFIG_MACSEC` 未开）。

## 注意

- 厂商 52 个 `switch_*` 导出在 6.18 内核里一个都没有，所以 `switch`
  可以保持为模块，不会撞重复导出检查（对比 bridge2 必须内建）。
- `switch.ko` 现在直接调用 packet_hook 的 `fast_path_*` 导出，模块依赖
  为 `packet_hook`；Makefile 已自带 `KBUILD_EXTRA_SYMBOLS`。
- 真正让端口跑起来还需要 `alder_eth.ko`（芯片后端）与 `phy_helper.ko`。
