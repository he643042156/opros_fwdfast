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
  `0x3b9aca00000000 / freq`），`skb_bin_request()` 保证共享缓冲够大。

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
