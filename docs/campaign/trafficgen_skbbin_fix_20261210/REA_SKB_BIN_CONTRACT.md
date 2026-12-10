# skb_bin 契约 — 官方 packet_hook.ko REA（7.26beta7 arm64，5.6.3）

- 目标：`work/rootfs/lib/modules/5.6.3/drivers/net/packet_hook.ko`
- REA：Ghidra 12.2（rea 6.10.1），语料 `work/module/packet_hook/decompile-index.json`
- 本次活动 REA evidence id：
  - `0x108028` skb_bin_request：`ev_f74aacf7fa55d3325245da5c37f9492ceb5e0c79be8cc0915e494e95f33d82a2`
  - `0x108140` skb_bin_release：`ev_64c568bd66a3af44f14ab30f40397f9f7f3a9c4450a510a0cf4f31f8a8dca802`
  - `0x107d00` skb_bin_update_max_len：`ev_28f96c3aaa4522fa73bfc3d51a82d5ed34054abc21966ab0743decce9d2210a9`
  - `0x1082a0` skb_bin_update_max_len_cpu：`ev_7c9ca1cb7825e61276be839cb8f012e7e9cc0928643ef05fc3a232ba45b73a00`
- 语料副本：`rea/packet_hook_0x107d00.corpus.c`、`rea/packet_hook_0x108028.corpus.c`、`rea/packet_hook_0x108140.corpus.c`、`rea/packet_hook_0x1082a0.corpus.c`、`rea/packet_hook_0x1081f0.corpus.c`、`rea/packet_hook_0x108448.corpus.c`

## 1. 数据结构

官方 `skb_bin_state`（.bss，528 B）：32 个槽 + 全局 max_len/mask。

- 槽 `i`：`{struct net_device *dev; u32 len; u32 pad}`（0x10 B）
- `+0x200`：全局帧容量 `max_len`（u32）
- `+0x208`：分配地址掩码 `mask`（u64，= ksize-1）
- 伴随 per-CPU 结构 `per_cpu_skb_bin`（0x2040 B）：`+0x00` sk_buff_head、`+0x30` 缓冲数组、`+0x2030` count、`+0x2034` 当前 per-CPU 帧容量 max_len。

## 2. skb_bin_request 0x108028（语义）

1. 入参 `(struct net_device *dev, int len)`。
2. 在 32 槽表中查找 dev 指针：
   - 已存在且 len 相同：若 resize 进行中（`DAT_0011c7b8 != 0`）静默返回；否则
     `printk("skb_bin_request: already requested %s %u->%u")` 后 `BUG_ON(0x800)`。
   - 已存在且 len 不同：`printk("... already requested with different size ...")` 后
     `BUG_ON(0x800)`。
   - 不存在：取槽写入 `{dev, len}`，调用 `skb_bin_update_max_len(dev)`；表满时
     不会越界写入。
3. 注意：`%s` 打印的是 dev（5.6.3 `struct net_device` 的 name 在偏移 0），
   set-stream 的 dummy 调用传入的是字符串常量 "traffic_gen"（`0x103280`），
   该槽在自身 grow 时被 update_max_len 跳过（`param_1`），因此不会 dev_close
   字符串；但若有别的设备以更大长度请求，官方会把该字符串当 netdev 处理
   （厂商隐患，traffic_gen 的 65920 已是 16 位上限故实际不触发）。

## 3. skb_bin_update_max_len 0x107d00（只增不减）

1. `DAT_0011c7b8++`（resize 进行中计数）。
2. 取所有槽 len 的最大值（下限 0x5ee），探测
   `kmalloc(round_up(max,64) + 0x40 + 0x140)`，`ksize()` 得到类大小，
   `max_len = ksize - 0x180`，立即 kfree 探测块。
3. **若 `max_len <= 当前 DAT_0011c9c0`：计数-- 并返回（不缩小、不重建）**。
4. 否则：打印 `%u->%u`；对每个已注册且 `dev != param_1` 的设备
   `printk("close %s") + dev_close(dev)`；设置新 max_len 与 mask
   （校验 ksize 为 2 的幂，否则 BUG）；对每个在线 CPU
   `queue_work_on(skb_bin_update_max_len_cpu)` 并 `flush_work`。
5. 尾部 `FUN_00107f90`：释放 pending 缓冲、`printk("open %s") + dev_open(dev)`
   重新打开被关闭的设备，计数--。
6. per-CPU worker `skb_bin_update_max_len_cpu 0x1082a0`：
   `skb_bin_purge_cpu()`（清空 sk_buff 队列与缓冲数组）→
   `per_cpu_skb_bin+0x2034 = 全局 max_len`。

## 4. skb_bin_release 0x108140（语义）

1. resize 进行中直接返回。
2. 按 dev 指针扫描 32 槽；命中则清槽（`dev=0,len=0`）并调用
   `skb_bin_update_max_len(0)`——由于第 3 步“只增不减”，**release 永不缩小
   全局类、也不 drain/重建任何 bin**。
3. 未命中：`printk("skb_bin_release: %s iface not found")` 后 `BUG_ON(0x800)`。

## 5. 分配/释放（配套）

- `skb_bin_alloc_buffer 0x108448`：`param==0xa20` 时走特殊 skb 复用路径；
  否则 `kmalloc(per_cpu_max_len + 0x180, gfp)`，非一致 IO 时 invalidate
  前 `max_len+0x40` 字节。
- `skb_bin_free_buffer 0x1082e8`：`local_irq_save + FUN_00108410`（按 mask
  回退到分配基址后释放/回收）。

## 6. 官方 traffic_gen 的调用点

- `init_module 0x1024f8`：**无 skb_bin_request**（仅 cntfrq、随机数、
  `__symbol_get("ip6_route_output_flags")`、netdevice notifier、misc_register）。
- `traffic_gen_ioctl 0x101430`（SET_PORT/set-stream 路径）：
  - 当配置帧长超过当前 per-CPU 帧容量（`per_cpu_skb_bin+0x2034`）或设备
    dummy MTU+0xe，且 `DAT_001034a8 < dev->mtu` 时：
    `rtnl_lock(); if (DAT_001034a8) skb_bin_release("traffic_gen");
     DAT_001034a8 = dev->mtu; printk("bigger dummy mtu %u");
     skb_bin_request("traffic_gen", DAT_001034a8 + 0xe); rtnl_unlock();`
  - 之后若帧仍超过 per-CPU 容量或 `dev->mtu + 0xe`：
    `printk("too big packet for %s")`，返回 `-0x16` (-EINVAL)。
- `cleanup_module 0x1025a0`：**不调用 skb_bin_release**（厂商缺陷：留下指向
  模块 rodata 的槽；本移植按安全性在退出时释放自身请求）。

## 7. 对本移植的裁决

- **必须做 (a)**：删除 tg_init 的无条件 request；在 SET_PORT 复刻
  release-first + request(dev->mtu+0xe) + 超限 -EINVAL。
- **(b) 可以做且低风险**：官方 release 的真实语义仅是“清槽 + 重算（不降类）”，
  不涉及异步 drain（drain 属于 update_max_len 的增长路径）。本移植实现
  按名注册表 + 真实 release；增长路径不关闭/重开其它设备、不重建 per-CPU
  池（本移植无池），登记为残余项。
- 安全性偏差（有证据、可回退）：重复 request 容忍更新、未知 release 告警
  不 BUG、rxdev==NULL 时按 frame_len 自增长、exit 仅释放自身请求。
