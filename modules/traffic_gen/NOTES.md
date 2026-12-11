# traffic_gen — 恢复说明

源码：`traffic_gen.c`（1851 行），重建自 RouterOS 7.26beta7 arm64
`traffic_gen.ko`（128 个伪代码函数）。`.ko` 225,080 B，`verify.sh` rc=0。

## 已实现

### 控制面（7 个 ioctl，编号从厂商 compare 链恢复）

| ioctl | 解码 | 用途 |
|---|---|---|
| `0x400c7801` | `_IOW('x',1,0x0c)` | 设置全局间隔（microseconds → ns） |
| `0x43d07802` | `_IOW('x',2,0x3d0)` | 设置某端口配置（含 slot index） |
| `0xfd407803` | `_IOWR('x',3,0x3d40)` | 读统计（厂商分配 0x3d40 返回） |
| `0xc0107804` | `_IOWR('x',4,0x10)` | 启/停单个 CPU |
| `0xc0147805` | `_IOWR('x',5,0x14)` | 启/停全部 CPU |
| `0xc0387806` | `_IOWR('x',6,0x38)` | 查询运行状态 |
| `0xc8087807` | `_IOWR('x',7,0x808)` | 读每 CPU 计数 |

### 报文构造器（`traffic_gen_packet_builder_*`）

按厂商 `traffic_gen_packet_builder_init`（0x102cbc）的**字段顺序**与
**偏移**实现 12 个 stage：

```
0x12c != 0  -> set_random_bytes
0x150 != 0  -> set_random_u8s
0x154 != 0  -> set_random_u16s
0x158 != 0  -> set_random_u32s
0x39c & 1   -> set_ip_header0_fields
0x3a4 & 1   -> set_ip_header1_fields
0x3ac & 1   -> set_ipv6_header0_fields
0x3b4 & 1   -> set_ipv6_header1_fields
0x3c8 != 0  -> set_data
0x3cd & 1   -> fill_footer
0x3bc != -1 -> set_udp_len (+ set_udp_checksum 若 0x3c0 & 1)
0x3c4 != -1 -> set_tcp_header_fields
```

每个 stage 重写 L3/L4 对应字段并更新 IP 校验和/UDP 校验和。

### 运行时

- 每 CPU `hrtimer`（`hrtimer_setup`，6.18 取代 `hrtimer_init`+赋值）
  按 `tg_interval_ns` 触发，`queue_work_on(cpu, system_wq, ...)`。
- worker 遍历已配置端口，`tg_build()` 填帧后经
  `fast_path_tx(dev, &fpb)` 发出（走 packet_hook 快路径）。
- `init_module` 读 `cntfrq_el0` 推 `ns_per_cycle`（与厂商同式
  `0x3b9aca00000000 / freq`）。

### 每端口 TX 环（`traffic_gen_tx_task` 0x100b10）

- 每端口两组环，每组 `nr_cpu_ids` 个 `0x3d00` 字节的 CPU 块，
  每块 50 个 `0x138` 字节 slot；slot+0x00/0x04 记待发包数与字节数。
- 环交换用 `try_cmpxchg64(ctx+0x428)`（带 +100 序号）与
  `ctx+0x430` 的 generation：先退休旧环，再在 `tg_ring_lock` 下切换
  active/retired。
- 每 CPU 块尾部 +0x3cf0/+0x3cf4 为丢包计数；`fast_path_tx` 返回值
  >=1 / 0 / <0 分别记账。

### RX 回注（`traffic_gen_rx_fast` 0x1023a8 / `traffic_gen_rx` 0x102440）

按厂商计数顺序（0x102168）记账；当 `dev == attached RX device` 且
`dev->fp.stuff` 非空时经 `fast_path_rx_noinvalidate_nostats()` 回注，
handler 消费后释放 bin 缓冲。

### 快路径 handler

厂商 `set_iface` 语义：`SET_GLOBAL { +0 interval us, +4 key, +8 ifindex }`；
interval 非零时惰性注册 raw 与优先级 4 handler，interval 归零和模块退出时
注销。优先级 4 即 `FP_PRIO_TRAFFIC_GEN`。

### 设备事件

只处理 `NETDEV_UNREGISTER`：打印设备名，在 `tg_dev_lock` 下清除缓存的
dev 引用并 `dev_put`，重新武装 TX；RX 模式仍开启时 handler 保持注册。

## ADAPTED 说明

1. **不调用 `__symbol_get("ip6_route_output_flags")`**：本实现只发 L2 帧，
   不需要 IPv6 路由；且 `__symbol_put()` 在符号不存在时会 `BUG_ON`，
   宁愿不取也不留悬空引用。
2. **端口配置结构按偏移解码**：厂商 0x3d0 结构体只有部分字段含义可考
   （即 builder 链里那些）。已解码 ifindex/frame_len/ethertype/MACs/
   地址/端口/各 flag；未解码部分保留在原始 buffer 中不再使用。

## 已恢复的厂商偏移

`ctx+0x428`/`+0x430`/`+0x434`；`dev_state+0xe140`/`+0xe148`；
0x3d00 CPU 块的丢包计数 `+0x3cf0`/`+0x3cf4`；footer 18 字节、
magic 0x3512、stream 字节 7；`GET_STATS` 的 key/gen 在 0x40/0x44、
slot 表 0x48、总计 0x3d30/0x3d34。

## skb_bin 契约修正（2026-12-10，S-1 豁免）

**根因**：旧移植版在 `tg_init()` 无条件 `skb_bin_request(TG_NAME, 65536)`，
把 packet_hook 全局 skb_bin 从 0x840（2112 B）抬到 0x10180（65920 B，128 KiB
类）；en7581_fp 的 QDMA RX refill 逐槽换新为 128 KiB 缓冲，ring0
（1024 槽）约 +129 MB 不可回收 slab（Boot #77–#79 已实测定量）。

**官方契约（REA）**：

- `traffic_gen init_module 0x1024f8`：**无** `skb_bin_request`；
- `traffic_gen_ioctl 0x101430`（set-stream）：仅当配置帧超过当前
  skb_bin 帧容量/设备 dummy MTU，且设备 MTU 大于已记录值时：
  `rtnl_lock; if (DAT_001034a8) skb_bin_release("traffic_gen");
  DAT_001034a8 = dev->mtu; skb_bin_request("traffic_gen", mtu + 0xe);
  rtnl_unlock`；超过设备 MTU+0xe 则 `-EINVAL`（too big packet）；
- `packet_hook skb_bin_request 0x108028`：32 槽注册表，按设备记录长度，
  取注册最大值；`skb_bin_update_max_len 0x107d00` 只增不减（新值不大于
  当前类时提前返回），增长时关闭/重开其它已注册设备并重建 per-CPU bin；
- `skb_bin_release 0x108140`：清除注册项后重算，但**不缩小**全局类。

**本移植实现**：`tg_bin_prepare()` 复刻 set-stream 的 RTNL release-first
grow/reject；`tg_init` 删除无条件请求；退出仅释放本模块实际建立的请求。
packet_hook `skb_bin.c` 增加 32 槽按名注册表与真实 release（只清项、
不降类）；重复 request 容忍更新、未知 release 告警而不 BUG（安全性偏差，
见波次豁免条目）。未复刻“增长时关闭/重开其它设备 + per-CPU bin 重建”
（本移植无 per-CPU 池；消费者每次从当前全局类分配），列为残余项。

## SET_PORT ABI 修正（2026-12-11，S-1 豁免）

**根因**：移植 SET_PORT 按 `ifindex@+0x00 / frame_len@+0x04` 解析 0x3d0
请求；官方 `traffic_gen_ioctl 0x101430` 的指令级布局是
`mode@+0x00 / ifindex@+0x04 / slot@+0x08 / frame_len@+0x10`（0x1016e0 /
0x1016b0 / 0x1016c0 / 0x101724）。官方 CLI 的 packet-size 请求被移植读成
`frame_len=2`（=ifindex），`tg_bin_prepare` 早退 → skb_bin 永不增长 →
C3 grow-bounce 无法经官方 CLI 触发。

**官方语义（REA 0x101430）**：

- slot >= 0x32、端口不存在（`FUN_0010080c` 按 +4 ifindex 查 dev_state 链）
  → `-EINVAL`（0x1016c4/0x1016cc，w19=0xffffffea）；
- `mode==0`：清除该 slot 的流配置（0x1016f4 → 0x101ac8），不做尺寸检查；
- `mode!=0` 且 slot 已有效（config+0x58 != 0）→ `already valid`，
  `-EINVAL`（0x1016fc）；
- 设备 `dev->l2mtu`（+0x22c）非 0：仅当 `l2mtu + 0xe < frame_len` 拒绝，
  **不增长**（0x101720/0x10172c）；
- `l2mtu == 0`：仅当 `frame_len` 超过当前 skb_bin 容量或 `dev->mtu + 0xe`
  时进入增长；若 `DAT_001034a8`（已记录 dummy mtu）< `dev->mtu`：
  `rtnl_lock; release("trafficgen"); DAT=tg_bin_len=dev->mtu;
  printk("bigger dummy mtu %u"); skb_bin_request("trafficgen", mtu+0xe);
  rtnl_unlock`；随后仍超限 → `too big packet for %s`，`-EINVAL`
  （0x101768–0x1017d0）；
- skb_bin 请求名是官方 rodata 字符串 `"trafficgen"`（0x103280，0x1017a0），
  misc 设备名仍为 `traffic_gen`。

**本移植**：结构前缀按官方偏移解析；新增 mode/slot 语义、l2mtu 短路分支与
already-valid 拒绝；`tg_bin_prepare` 按官方顺序重排（mtu 驱动增长、仍超限
-EINVAL）；skb_bin 请求/释放改用 `TG_BIN_NAME="trafficgen"`。无 dev_state
时的“按帧长自增长”安全扩展保留并标注。

**遗留偏差**：0x3d0 的 L2/头部模板字段映射（官方 `cfg+0x28` 头长、
`cfg+0x2c` 42B 头模板、`cfg+0x3a0/+0x3b0` ethertype）未在本波重解，
`tg_build()` 的 L2 头仍由本移植自组；与本波 grow/bounce 判定无关，
单列后续 builder 偏移审计。
