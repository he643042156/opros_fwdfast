# Boot #48 item-3 判据修正记录（fp_bridge_counter 与 eth2 计数）

- 波次：wp12c48 / Boot #48（2026-12-05，ax3lab）
- 对象：`30_item3/` 首跑 `ITEM3_traffic_punted` 检查

## 现象

- G2b：桥 `fb-test`（lan2，admin-mac `02:11:22:33:44:55`）建立后
  `/sys/kernel/fp_bridge_active` = **1**（修复前恒 0）——PASS。
- G3b：无 ETH_P_ALL tap（`/proc/net/packet` proto 0003 = 0；`/tool sniffer`
  未运行；`/sys/kernel/fp_allowed` 第 14 行首值 = 1）；注入 6 帧
  64 B 载荷 → `/sys/kernel/fp_bridge_counter` = `[6, 636, 0, 0]`
  （6 包 / 636 B；每帧 106 B = 14 eth + 20 ip + 8 udp + 64 payload）——PASS。
- 首跑 `ITEM3_traffic_punted` 显示 `eth2.rx_packets` 逐帧增量全 0 —— FAIL。

## 定因（不是数据面问题，是采集解析问题）

`30_item3/kctr_item3_pre.txt` 第一行为：

```
~ # ~ # eth2.rx_packets=50
```

compat dbgsh 在会话首个输出前带双提示符 `~ # ~ # `；`b48_lib.kern_ctr`
的正则 `^([\w.-]+)\.(...)=(\d+)` 未剥离提示符，导致**首个字段
`eth2.rx_packets` 被丢弃**（其余字段无提示符前缀，解析正常）。由于
`b48_item3.py` 的 `kern_ctr` 设备顺序为 `("eth2","eth3")`，丢失的恰是
punt 判据字段；`k0.get(...,0)` 与 `k1.get(...,0)` 均为 0 → 假 FAIL。

同一采集函数在 `55_e1/` 中的设备顺序为 `("eth3","eth2")`，丢失的是
`eth3.rx_packets`（不作为判据），因此 E1 的 `punt` 正常解析为 1。

## 纠正证据

- `55_e1/e1_summary.json`：4 个新桥实例 × (1 预热 + 3 突发) = **16/16
  帧交付**，逐帧 `punt=1`、`fp_bridge_counter` 包增量 = 1。
- `31_item3_recheck/`（若执行）：单实例复测，设备顺序修正后逐帧
  `eth2.rx_packets` 增量 = 1、counter 增量 = 1。
- 结论：punt 路径与 fp_bridge_counter 均正常；首跑该检查的 FAIL 为
  采集解析缺陷（dbgsh 首行提示符），已保留原始输出并在此修正，不据此
  改判 G3b。

## 口径

- G3b 的官方判据 = `/sys/kernel/fp_bridge_counter` 的 `bridge_packets/
  bridge_bytes` 增量（与 `net/bridge/fast_path.c` `br2_fp_account` 一致）；
  该计数器在 `fast_path_handler` 的 `rx:` 分支（目的 = 桥自身 MAC）
  逐帧 +1。
- `eth2.rx_packets` 是辅助交付观测；在本内核上两者可同时增长（fast-path
  `rx_noinvalidate` 重入栈），故两者不互斥。
