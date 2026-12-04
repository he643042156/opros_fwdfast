# WP12 S-10 · IT-BR-01「bridge RX burst loss」根因复核（REA 证据版）

- 角色：S-10 专项研究子 agent（只读，服务器侧；不接触板卡、不持锁、不改既有记录）
- 日期：2026-12-04
- 服务器：ax3lab（所有 ssh 均带 `-F C:/Users/hwb/.ssh/config`）
- 路径别名：`$S = /home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod/realdevice_merge/staging/wp12`；
  `$K = /home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev`；
  `$W = /home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod`；
  `$R = /home/free/xg-040g-md/fwdfast_rea/work`。
- 强制口径：R-01/R-07 #4（REA first）、S-10（PARTIAL 清零、未知必须 REA 确认、禁止猜测）、R-03/S-1（冻结模块）。
- 本报告不实施任何修复；只给出**已确认机制**的修复设计选项与**判别实验**。

---

## 0. 结论速览

| # | 问题 | 判定 | 关键证据 |
|---:|---|---|---|
| 1 | IT-BR-01 gate（peer 3-ping 0/3）是否「突发容量」问题？ | **否 [确认]** | gate 实际是 `ping -c 3 -W 1`（约 1 s 间隔、3 帧），不是突发；同 boot 内 400 帧未整形突发 100%、10×150 整形 99.5%、1500 帧未整形 61.7% 的反差只能解释「大突发」，不能解释 3 帧/3 s 的 100% 丢包 |
| 2 | IT-BR-01 gate 的根因 | **未闭环 [待证]**；已排除容量类与「rx 分支必丢」 | 两条路径分流已证（见 §2）；「重注入分支必然丢弃」被 board→peer 3/3 反证（同一分支、同一 MAC 对、连续多帧成功）；剩余候选按 §5 排序，E1–E4 判别 |
| 3 | board10「1500 帧未整形 → br0.rx 949/1539（61.7%）」根因 | **有限 CPU 侧接收缓冲（QDMA RX ring）在未整形突发下溢出** [机制类确认/高置信；具体 ring 号待证] | 400 帧未整形 410/410（100%）→ 容量 ≥ ~410；1500 帧未整形 949/1539 → 容量 ≈ 950–1040；10×150 整形 1546/1553（99.5%）→ 批间可排空；`EN7581_RX_DSCP_NUM` 中唯一落在 410..1500 区间的 ring 尺寸是 q0=1024，其余为 128/32（`$W/en7581_fp/en7581_regs.h:1044-1049`） |
| 4 | 一个根因能否同时解释 3-ping 0/3 与 61.7%？ | **否 [确认]** | 广播帧在 `fast_path_handler()` 的 multicast 检查处直接 `return 0`（`$K/net/bridge/fast_path.c:466-467`），永不进入 `rx:` 重注入分支；gate 帧是**单播到 br0 MAC**。两条观测走的是不同分支 |
| 5 | IT-BR-01 gate 读的是哪个 bridge RX 计数？ | **gate 不读计数，读 ICMP 回包 [确认]** | gate 计划为 `PEER(["ping -c 3 -W 1 192.168.70.1"])`（`$R/cli_test_726/tools/plans_b4.py:239-262`，`note=` 明写 warm-up 后 burst 可能失败） |
| 6 | `br0.rx` 能否作为投递证据？ | **仅慢路径可；单播快路径不可 [确认]** | 慢路径在 `br_pass_frame_up()` 调 `dev_sw_netstats_rx_add()`（`$K/net/bridge/br_input.c:45-51`），br0 的 `ndo_get_stats64=dev_get_tstats64`（`$K/net/bridge/br_device.c:513`）；快路径 `rx:` 重注入**绕过** `br_pass_frame_up()`，因此不计入；board10 的广播帧全部走慢路径，故 949 是有效投递数 |
| 7 | traffic_gen 把全局 RX buffer 类抬到 64 KiB 是否事实？ | **是 [确认]** | 板上 dmesg：`skb_bin: max frame length 65920` 紧邻 `traffic_gen: loaded (4 CPUs)`（board10 `10_t1_untagged/dmesg_t1.txt:11-12`；WP10 `wp10-verify.log:1210-1211`）；`skb_bin_request(TG_NAME, 65536)`（`$W/traffic_gen/traffic_gen.c:1797`）；`skb_bin_alloc_buffer()` 用全局 `skb_bin_max_len`（`$W/packet_hook/skb_bin.c:84-101`）。但它与 590 帧丢失的因果关系仍**待证**（§4.6） |
| 8 | 是否存在必须改冻结模块的已确认机制？ | **目前没有** | 已确认的只是「容量/计数器归因」；不改也不能把 gate 判成缺陷。任何冻结层改动仍走 R-03/S-1（证据+豁免+可回退 patch），见 §7 |

---

## 1. 记录与复现基线

### 1.1 台账现状

- 最新 IT-BR-01：[确认] `results.jsonl:1139`（2026-11-29 13:25:30，kernel #132/WP10b）：
  `board->peer 1/1 then 3/3, peer warm-up 1/1, peer 3-ping burst 0/3 (pre-existing bridge RX burst defect)`。
- WP10 的 BR-03 记录同时写：`Rapid peer->board ping bursts still show the pre-existing IT-BR-01 warm-up-then-burst loss, not a crash`（`results.jsonl:1136`）。
- 早期 B4：`peer->board succeeds for a single packet (1/1) then fails a 3-packet burst (0/3) while board->peer is consistently 3/3`（`$R/cli_test_726/B4_REPORT.md:199-202`）。
- 原始输出 `$W/realdevice_merge/staging/wp10/verify-br01.json`：
  - `br01_board_first` = 1/1 成功；`br01_board_3` = 3/3 成功；
  - `br01_peer_warm` = 1/1 成功；`br01_peer_3` = `3 packets transmitted, 0 packets received, 100% packet loss`。

**注意**：记录把它叫 “burst”，但 `ping -c 3 -W 1` 是 1 s 间隔的 3 个包；这是本报告首先纠正的口径。

### 1.2 board10 的 1500 帧数值

`$S/board10_gsw_matrix/wp12_board10_gsw_matrix_report.md`：

- L65：`突发 1500 帧（未整形） | eth2 收 1539 帧，br0.rx 949（61.7%）；线缆 MIB rx/tx drop=0 → CPU/QDMA 侧突发丢`
- L66：`整形 10×150（0.15 s 间隔） | br0.rx 1546/1500（100%）`
- L61：`入向 400×UDP 广播 ... br0.rx +410；eth2.rx_bytes +576,132`
- L63：50 帧四向 MIB `52/52/52/52`，`rx drop=tx drop=0`，并记录 `入向广播被 MFC 反射回入口口`
- L191：`QDMA 突发丢包（1539→949）与整形/未整形差异表征`（列为 P2 待查）

计数原始值：`$S/board10_gsw_matrix/10_t1_untagged/result.json`（`t1_ingress_bulk_udp.delta`：`eth2.tx_packets 1539`、`eth3.rx_packets 1539`、`eth3.tx_packets 3078`、`br0.rx_packets 949`；`t1_ingress_bulk_mbps 4.289`、`seconds 4.03`）；400 帧与 paced 原始值在 `10_t1_untagged/supp/result_supplement.json`（`t1b_ingress_bridge_cpu`：`br0.rx_packets 410`；`t1b_paced_ingress_bridge_delivery`：`br0.rx_packets 1546`，`eth2.rx_bytes 2162101`）。

### 1.3 环境事实（会直接影响判定）

- board10 preflight 时 `free-memory: 94.1MiB / total 512MiB`（`$S/board10_gsw_matrix/00_preflight/resource.txt:4-5`）。
- `traffic_gen.ko` 在两次 boot 中都由 daemon 提前加载，并把 `skb_bin` 全局类抬到 65920 B：
  - board10：`dmesg_t1.txt:11-12`；
  - WP10：`wp10-verify.log:1210-1211`（在 IT-BR-01 相位之前）。
- `skb_bin_max_len` **单调只增**，`skb_bin_release()` 为空实现（`$W/packet_hook/skb_bin.c:118-135`、`:137-139`）；即使 traffic_gen 卸载也不会回到 2 KiB 类，必须重启换 boot。
- RX buffer 分配点：`skb_bin_alloc_buffer(GFP_ATOMIC | __GFP_NOWARN)`（`$W/en7581_fp/en7581_ring.c:197`），失败即 `break`，**无计数器**；这是 WP3 notes 已登记的 open question 8（`$W/en7581_fp/NOTES_EN7581_WP3.md`，§10 第 8 条）。

### 1.4 接线/拓扑史（影响 gate 是否成立）

- `$S/wp12d_bridge_switch_rea.md:70-85`：2026-11-30 用户确认的接线为 `lan2 ↔ lan3` 网线短接；B4 执行期 peer `eth4 -> board lan3`；11-30 后 peer 改到 `ether3`。
- `$S/wp12d_bridge_switch_rea.md:321-329`：该短接 + 同桥 `protocol-mode=none` **必然**形成 L2 环路；`br0` 同时有 eth2/eth3 时软件 bridge 自身就会环。
- board7（11-30）明确记录短接造成的**单播回程异常**：`lan2↔lan3 物理短接线 ... 造成 FDB/单播回程异常（广播请求可达，单播回包被环路端口吸走）`（`$S/board7_wp12c/wp12_board7_wp12c_report.md:49`，另见 L93-94、L224、L246）。
- **但** WP10（11-29）BR-03 相位做过 peer `eth4 down`：随后板端 `lan3` 端口打印 `I (INACTIVE)`（`wp10-verify.log:186-190` 附近）。如果 11-29 已存在 lan2↔lan3 短接，lan3 的 PHY link 不应因 peer eth4 down 而掉。**因此「WP10 时短接是否在位」没有直接证据 [待证]**；这是 E1 必须首先澄清的拓扑前提。

---

## 2. 两条观测的路径分流（决定性事实）

### 2.1 gate：单播到 br0 MAC → 可能进入 `rx:` 重注入

`$K/net/bridge/fast_path.c`：

- `fast_path_handler()` 入口：`src_port = br_port_get_check_rcu(src)`，要求 dev 是 bridge port 且 `state == FORWARDING`（L448-458）。
- 组播/广播：`if (is_multicast_ether_addr(eth->h_dest)) return 0;`（L466-467）。
- 源 FDB：`br_fdb_find_rcu(br, eth->h_source, 0)`；miss → `return 0`（L470-477）→ 走 slow handler → `fast_path_rx_slow()` → `netif_receive_skb()` → `br_handle_frame()`（warm-up 首包即此路径）。
- 目的 = bridge MAC 或目的 FDB 为 `BR_FDB_LOCAL` → `rx:`：置 `per_cpu_port = src`，调 `br2_fast_path_rx_noinvalidate(br->dev, fpb)`，清 `per_cpu_port`，返回 `BR2_FAST_PATH_CONSUMED`（L494-505）。

### 2.2 board10 bulk：以太网广播 → 永不进入 `rx:` 分支

生成命令是 `udp_bcast("192.168.72.1", "192.168.72.255", 1500, 1400)`（`$S/board10_gsw_matrix/tools/p10_t1.py:178-190`；helper 用 `busybox nc -u -b`，`tools/g10lib.py:228-240`），目的 MAC 为 `ff:ff:ff:ff:ff:ff`。该帧在 L466 处直接 `return 0`，随后 fast_forward handler 对 multicast 也返回 0（`fast_path.c:415-425`），最后 prio 23 slow handler 走 `fast_path_rx_slow()` 慢路径。

**结论 [确认]**：两条观测不可能由同一个「rx 重注入分支」缺陷解释；61.7% 发生在慢路径（广播），0/3 发生在单播快路径（或更早的交换机侧）。这与 wp12d §7.2 只分析 `rx:` 分支的描述并不矛盾——它只覆盖了 gate，不覆盖 board10 的广播突发。

---

## 3. 计数器归因（源码 + REA）

### 3.1 我方 `br0.rx`

- 慢路径：`br_pass_frame_up()` → `dev_sw_netstats_rx_add(brdev, skb->len)`（`$K/net/bridge/br_input.c:45-51`）；br0 的 `ndo_get_stats64 = dev_get_tstats64`（`$K/net/bridge/br_device.c:513`），所以 `/sys/class/net/br0/statistics/rx_packets` = 慢路径投递数。
- 快路径 `rx:`：`br2_fast_path_rx_noinvalidate(br->dev, fpb)` → 内层 dispatch → slow handler → `fast_path_rx_slow(br0)` → `netif_receive_skb()`，**不经过** `br_pass_frame_up()`，因此**不增加** br0.rx；只增加 `br2_fp_state.bridge_packets`（module-private；`$K/net/bridge/fast_path.c:307-343` 的 `br2_fp_account`）。
- 我方 `br_pass_frame_up()` 另有 `br2_sp_rx_inc()`（`br_input.c:85`），增加 `dev->fp.stats->sp_rx_packet/byte`；快路径没有增加 `dev->fp.stats->fp_rx_packet/byte`（`fast_path.c:307-343` 用本地计数器替代，代码注释说明为 SIMPLIFIED）。

### 3.2 官方二进制对同一路径的计数（REA）

- 官方 bridge2 `fast_path_handler`（REA `0x10fb48`，范围 `0x10fb48-0x10fce3 / 0x10fcf0-0x1101bf / 0x1101f0-0x110207`）：`rx:` 前对 `br->dev->fp.stats` 增加 `+0x10`（fp_rx_packet）和 `+0x18`（fp_rx_byte），然后才 `fast_path_rx_noinvalidate_nostats(br->dev, fpb)`，返回 -1。证据文件：
  `$R/pseudocode/lib__modules__5.6.3__net__bridge__bridge2/functions/0x10fb48.c`（provider Ghidra 12.2，REA 6.10.1，analysis_profile `79602b89...`）。
- 官方 bridge2 `br_pass_frame_up`（REA `0x105dc0`，`0x105dc0-0x105edb`）：对 `br->dev->fp.stats` 增加 `+0`/`+8`（sp_rx_packet/sp_rx_byte）；不调用 `dev_sw_netstats_rx_add`。证据：`.../0x105dc0.c`。
- 官方 packet_hook `fast_path_rx_noinvalidate_nostats`（REA `0x102848`，`0x102848-0x1028d3`）：无 `!stuff` 空指针保护；handler 返回 -1 立即返回，返回其他非 0 时 `fast_path_tx(ret, fpb)`。证据：`$R/pseudocode/lib__modules__5.6.3__drivers__net__packet_hook/functions/0x102848.c`。
- 官方 packet_hook `fast_path_rx_slow`（REA `0x102368`，`0x102368-0x102477`）：`fp_buf_to_skb` 失败时释放 bin 并返回 -1；成功时用**自有 per-CPU NAPI + `napi_gro_receive()`**，带 per-CPU 重入哨兵（`DAT_001263b8/001263c0`），仅重入时才退回 `netif_receive_skb()`。证据：`.../0x102368.c`。
- 官方 `register_fast_path`（REA `0x104f70`）：`dev!=NULL` 时以 `dev->fp.stuff` 为**同一 netns 共享**的 handler 列表；`dev==NULL` 时插入所有 netns。证据：`.../0x104f70.c`。因此「br0 看不到挂在 eth2/eth3 上的 bridge handler」这一担心不成立（同一 netns）。
- 官方内核 `dev_get_stats`（REA 0x6037a0，`0x6037a0-0x603867`）：只在上游基础上叠加 `dev->rx_dropped/tx_dropped/rx_nohandler`，**不**折叠 `dev->fp` 统计。证据：`$R/kernel726/pseudo_core/functions/0x6037a0.c`。

### 3.3 官方 `net` 对 bridge RX 的控制面行为

- `net` 的**系统网络设置应用函数**在应用配置时写 `/sys/kernel/fp_allowed`，其中对 bridge 只写一行 `"14 <bridge_fwd>"`（优先级 14 = bridge fast-path handler；`bridge_fwd` = RouterOS 配置 `cfg+0x144`）。证据：`$R/REPORT_control_to_data_plane.md:187-220`（该报告基于 `net/functions/0xc1c28.c` 的 REA 伪代码）。
- 也就是说，与本缺陷相关的 bridge fast-path 控制只有**按优先级的开/关闸门**（`fast_path_suspend/resume(14)`）；`net` 还写 bridge-nf-call-iptables、rp_filter 等通用网络参数，但没有按速率/突发/队列水位的专用逻辑。`packet_hook` 的 `fp_allowed_store()` 只解析 `"%u %u"` 并调用 suspend/resume（我方实现：`$W/packet_hook/main.c:73-120`；默认 26 行全 1）。
- 因此「官方 net 在 bridge RX 上做突发专用处理」这一假设 **不成立**；若 gate 期间 `fp_allowed[14]=0`，bridge 快路径整体被关掉，帧全部走慢路径（`br_handle_frame`），这必须由 E1 的 `cat /sys/kernel/fp_allowed` 现场确认。board10/WP10 均未记录该值 [待证]。
- REA 字符串盘点（Ghidra string inventory，REA search）在官方 `net` 中命中：`/sys/class/net/`（0x18979c）、`/sys/kernel/fp_bridge_active`（0x18fded）、`/sys/kernel/fp_bridge_counter`（0x18fe0a）、`/sys/class/net/%s/queues`（0x1905c0）、`packet statistics`（0x197f35）。这说明官方接口统计/桥快路径统计确实经 **sysfs** 读取：接口统计走 `/sys/class/net/<dev>/statistics`，桥快路径另读 `fp_bridge_*`。证据：`$S/partial_closure/_scratch/rea_net_stats_strings.json`（REA search，5 命中）。
- 本 gate 是 ping 判定，不读 net 的接口统计；`net` 中未发现 `rx-byte`/`rx-packet` 字面量，接口计数来自上述 sysfs 路径（§3.4）。这与「net 不参与本 gate 判定」一致，但**RouterOS 的 bridge RX 显示可能 = `/sys/class/net/br0/statistics/rx_packets` + `fp_bridge_counter` 的组合**，未来任何 counter-based 用例必须同时核对两者（待证 #12）。

### 3.4 归因结论 [确认]

1. board10 的 949/1539 是**慢路径真实投递数**（广播全部走慢路径），61.7% 是真实丢失，不是 br0.rx 少计。
2. 对**单播到 br0 MAC**，我方 br0.rx 会少计快路径投递；今后任何 unicast-to-br0 实验不得只看 br0.rx，必须同时读 `fp_bridge_counter`/per-handler 计数或加 per-layer 计数。
3. 官方与我在「快路径是否计入 dev->fp」上存在实现差异（官方计入 `fp_rx_*`，我方计入 module-private），但它只影响统计口径，**不能解释** gate 的 0/3（gate 读 ICMP 回包）。
4. `net`（官方用户态）计数来源（REA）：search-bytes 对 `rx-byte`/`rx-packet` 在 1,847,466 B 已加载区 **0 命中**（`$S/partial_closure/_scratch/rea_net_rxbyte.json`、`rea_net_rxpacket.json`）；字符串 search 命中 `/sys/class/net/`、`/sys/kernel/fp_bridge_active`、`/sys/kernel/fp_bridge_counter`（`rea_net_stats_strings.json`，地址见 §3.3）。即：官方 net 通过 **sysfs** 读接口/桥快路径计数，而不是自带命名字符串计数器；本 gate 仍以 ping 回包判定，不依赖这些计数。

---

## 4. 候选机制逐条判定

### 4.1 (a) QDMA RX ring overflow under burst

**对 board10 bulk：确认为机制类（高置信；具体 ring 号待证）。**

- RX ring 尺寸（源码）：`EN7581_RX_DSCP_NUM(_n)` = q0 **1024**；q2/4/11/15 = **128**；其余 **32**（`$W/en7581_fp/en7581_regs.h:1044-1049`；与 PONWRT 上游 `airoha_eth.h:43` 的 `RX_DSCP_NUM` 完全相同，交叉确认移植一致）。32 个 ring 全部初始化（`$W/en7581_fp/en7581_ring.c:108-160`）。
- 每个 ring 在 `en7581_qdma_rx_refill()` 中填到 `ndesc - 1`（`en7581_ring.c:186`），即 q0 最多 1023 个已投递描述符。
- 突发三元组（同一 boot、同一拓扑、同一生成器）：

  | 形态 | 线缆侧计数（eth3.rx，与 eth2 收四向对称；报告 L63） | br0.rx（慢路径投递） | 比例 |
  |---|---:|---:|---:|
  | 400 帧未整形（单次 `udp_bcast`） | 410 | 410 | **100%** |
  | 1500 帧未整形（单次 `udp_bcast`） | 1539 | 949 | **61.7%** |
  | 10×150，间隔 0.15 s（整形） | 1553 | 1546 | **99.5%** |

  400 帧（< 任何 1024 ring）全部落入；1500 帧（> 1023）部分溢出；10×150 每批 < 1023，批间 NAPI 排空，故 99.5%。三者只与「ring 容量 ≈ 1024」自洽；若 GSW 流量落在 32 槽 ring，400 帧批必然显著丢失；128 槽在 150 帧级连续入队下也可能丢——两者都与 400/410 的 100% 不符，故更支持 ≥1024 的 q0。
- 生成侧的突发上限同样是 1024：`EN7581_TX_DSCP_NUM = 1024`（`en7581_regs.h:1040`）；`dd|nc` 在 noqueue 上可把 TX ring 灌满后再阻塞，因此 1500 帧调用能一次性向 CPU 方向注入接近 1024 帧的背靠背突发。
- 直接证据缺口：**GSW/GDM1 帧具体落到哪个 qid 没有板上直读**。当前推理链是「400/1500/paced 三元组 + ring 尺寸集合唯一 1024 候选」。next step 见 E5（kprobe `en7581_qdma_rx_process` 取 qid，或读 `REG_INT_STATUS` 的 RXn_DONE/NO_CPU_DSCP 位）。

**对 gate：排除。** 3 个 ICMP、约 1 s 间隔，任何 ring/队列都不可能溢出；且 warm-up 1/1 成功说明容量充足。

### 4.2 (b) NAPI budget / backpressure

**对 gate：排除；对 bulk：是容量机制的一部分，不是独立根因。**

- NAPI weight 为 `NAPI_POLL_WEIGHT`（64）；`en7581_qdma_rx_process()` 每轮最多 64 个描述符，poll 循环直到 `done==budget` 或无事可做；`q0` 有 1023 个在途槽（`$W/en7581_fp/en7581_qdma.c:192-232`、`$W/en7581_fp/en7581_txrx.c:304-458`）。
- NAPI 在 dummy netdev 上以 `threaded = true` 运行（`$W/en7581_fp/en7581_qdma.c:530-539`），调度延迟会降低排空速率，放大 ring 溢出的概率；但 10×150 paced 证明 150 帧/批时可排空，因此 budget=64 本身不是 gate 的致丢点。
- 结论：把 (b) 归入 (a) 的「排空速率」因子；单独作为根因不成立。

### 4.3 (c) packet_hook 重注入深度限制

**排除。**

- 无深度限制的递归路径只在**非 FORWARDING** 端口的 `br_handle_frame()` default/STP 分支触发：该分支对 IPv4 调 `br2_custom_packet_hook_rx(skb)`（`$K/net/bridge/br_input.c:520-548`），后者 `skb_to_fp_buf()` 后再分发；`fast_path_rx_slow()` 在 blocked 口上可再次回到同一分支，理论上可递归。
- IT-BR-01 的 br-test 是 `protocol-mode=none`，两端口均 FORWARDING；board10 的 br-test 仅 lan2 且 FORWARDING。两条观测都不在这条分支上。
- 同时，`custom_packet_hook_rx()` 当前只做拷贝、不消费 skb（WP10 BR-03 修复，`$K/net/bridge/br_input.c:542` + `$W/packet_hook/main.c:414-439`）。没有证据表明深度/重入参与 0/3 或 61.7%。
- 维持 wp12d §6.4/§8.1 的「残余风险」定性，但不作为本缺陷根因。

### 4.4 (d) bridge2 flooding amplification（burst × member ports）

**部分确认（拓扑/负载因子），但不解释 gate。**

- 软件 flooding：board10 的 br-test 只有 lan2，`br_flood` 没有第二个成员口，软件放大为 0；canonical IT-BR-01 的 br-test 有 lan2+lan3，若短接在位则形成物理环路（§1.4/§4.7）。
- 硬件 MFC 反射：入向广播被 MFC 反射回入口口，CPU 同时处理 eth3（反射副本）与 eth2（桥副本）；board10 计数 `eth3.rx_packets 1539` = 反射副本数，等于生成帧数（`result.json` `t1_ingress_bulk_udp.delta`；报告 L63 的四向 52/52/52/52 也证明反射）。这是 ~2× CPU 负载，但 paced 测试同样 2× 且 99.5%，所以它是放大因子而非充分原因。

### 4.5 (e) counter attribution

**部分确认，但不是 gate 的原因。**

- 见 §3：`br0.rx` 只含慢路径；快路径本地投递不计入。对广播 bulk，所有帧走慢路径，949 有效；对单播到 br0 MAC，br0.rx 会少计（甚至为 0），因此**不能用 br0.rx 判定 gate 的投递**。
- gate 是 ping 回包判定（§0 #5），不是计数判定；即使 br0.rx 少计，也不影响「peer 收不到回包」这一事实。
- 因此 (e) 不能解释 0/3，也不能解释 949/1539；它只影响我们未来测量单播快路径的方式。

### 4.6 (f1) 64 KiB 全局 RX buffer 类（traffic_gen → skb_bin）

**事实确认；与 590 丢包的因果待证。**

- `traffic_gen.ko` 在 module_init 调 `skb_bin_request(TG_NAME, 65536)`（`$W/traffic_gen/traffic_gen.c:1797`）。`skb_bin_request()` 把请求 clamp 到 0xffff，再 `+0x180` 后 round_up → `skb_bin_max_len = 65920`（`$W/packet_hook/skb_bin.c:118-135`）；dmesg 在两次 boot 均打印 `skb_bin: max frame length 65920`（§1.3）。
- EN7581 RX 的每个描述符都从 `skb_bin_alloc_buffer()` 取 buffer（`$W/en7581_fp/en7581_ring.c:197`），即每次 refill 都是 ~64 KiB 的 `GFP_ATOMIC` kmalloc；`en7581_rx_map_len()` 用 `min(ksize, skb_bin_state.max_len) - 0x40`（`en7581_ring.c:85-101`）。
- **上游参照**：PONWRT `airoha_eth.c` 的非 LRO RX 用 page_pool（`pool_size=256`、`max_len=PAGE_SIZE/2` ≈ 2 KiB，`q->buf_size = max_len/2`），RX 路径不依赖包级 kmalloc（`/home/free/xg-040g-md/src/ponwrt/build_dir/target-aarch64_cortex-a53_musl/linux-airoha_an7581/linux-6.18.60/drivers/net/ethernet/airoha/airoha_eth.c:1197-1222`）；我方 WP2 按设计用 skb_bin 替换 page_pool（`$W/en7581_fp/NOTES_EN7581_WP2.md` 第 3 节），于是 traffic_gen 的全局 64 KiB 类直接落到 EN7581 RX。这是**后端移植引入的耦合**，上游没有同类行为。
- ring q0 满载 1023 × 64 KiB ≈ **65.5 MiB**；加上 128 槽 ring（8 MiB/个）与 32 槽 ring（2 MiB/个），总虚拟占用可达 ~75 MiB 量级，与 board10 preflight `free-memory 94.1 MiB` 同量级（§1.3）。**推断**（非直读）：64 KiB 类已把内存余量压到很低；需要用 E5 的 `MemFree/Slab` 与 refill 失败计数确认。
- refill 失败路径是静默 `break`，**无计数器**（`en7581_ring.c:197-199`）；`en7581_qdma_rx_process()` 的 `rx_drops[]` 只覆盖 unmap 空、DESC_OVERFLOW、CRC、runt、long、MORE、BAD_LEN、UNKNOWN_SPORT、NO_NETDEV 九类（`$W/en7581_fp/en7581_txrx.h:55-65`），**不覆盖 refill/alloc 失败**；硬件 `RXn_NO_CPU_DSCP` 状态位（`en7581_regs.h:548-563`）也没有被 IRQ handler 统计（`en7581_qdma.c:281-320` 只处理 RX_DONE 位）。
- 因而「949 是 ring 槽位上限」与「949 是内存/refill 上限」在现有证据下**不可区分**：两者都落在 ~950–1050。需要 E5 的 refill-failure/NO_CPU_DSCP/MemFree 计数判别。注意 400 帧（~25.6 MiB）在 94 MiB 余量下 100% 成功，与「内存上限」假设也相容。

### 4.7 (f2) 拓扑/环路（canonical gate 的测试有效性）

**风险确认；WP10 时短接是否在位待证。**

- `$S/wp12d_bridge_switch_rea.md:321-329` 已判定：短接 lan2↔lan3 + 同桥 + protocol-mode=none = 必然环路。
- board7 `:49` 记录了同一短接在交换芯片转发下造成「广播请求可达、单播回包被环路端口吸走」的**FDB/单播回程异常**；这与 gate 的 1/1-then-0/3 形态高度相似。
- 但 WP10 BR-03 的 peer `eth4 down` → lan3 `I` 说明 11-29 时 lan3 的 link 跟随 peer，短接可能尚未接入（§1.4）。**若 WP10 无短接，则 gate 不是环路伪影，必须按 §5 的软件/交换机候选继续查。**
- 无论哪种情况，**IT-BR-01 至今没有在「无短接 + peer 可路由到 br0」的洁净拓扑下复测**；board10 的 br-test 只有 lan2，且 peer 在 ether3、与 br0 的 192.168.71.0/24 不同网段，peer ping 直接 `Network unreachable`（`result.json` `peer_ping_br_addr`），没有覆盖 peer→br0。这是 gate 判定链条上最大的证据缺口。
- 后续 board11/board12 的 boot verify 里 `ping -c 3 192.168.70.1` 确有 3/3（`board12_wp12f/10_boot_verify/peer_ping_board_warm.txt`），但该地址绑定在 **ether3**（`board12_wp12f/10_boot_verify/topology_addr.txt:7`：`192.168.70.1/24 interface=ether3`），是 2.5G 直连 L3，不经过 br0，**不能用来关闭 IT-BR-01 gate**。

### 4.8 (f3) 官方 packet_hook 慢路径 vs 我方重建（NAPI/GRO）

**差异确认；是否致丢待证。**

- 官方 `fast_path_rx_slow` 用自有 per-CPU NAPI + `napi_gro_receive()`，并用 `DAT_001263b8/001263c0` 做重入保护；仅在重入时 `netif_receive_skb()`（REA `0x102368.c`）。
- 我方 `fast_path_rx_slow()` 无条件 `netif_receive_skb()`，且 `per_cpu_port` 同 MAC 判断比较的是 `skb->data`（eth_type_trans 之后的 L3 指针）而不是 MAC 头（`$W/packet_hook/fastpath.c:353-370`；注释自认 SIMPLIFIED）。
- **注意**：官方 packet_hook 把 `netif_receive_try_fp_func`（0x1042a8）写入内核导出的 `netif_receive_try_fp` 指针（REA `0x122940.c:30`：`_netif_receive_try_fp = netif_receive_try_fp_func;`）；我方 6.18 内核只有该指针、全树无调用点（`$K/net/core/dev.c:469-470`）。**官方内核是否在 netif_receive 路径调用它，现有 kernel726 语料未找到调用者，记为待证**（#10）；若官方确有调用点，则两边的重入/二次分发语义不同。
- 这些差异是否导致 0/3：现有记录无法判定；E4（QEMU 通用层复现）可直接区分「通用层 vs 板级交换机」。在未判定前不应改冻结层。

### 4.9 (f4) `br0->fp.stuff == NULL` 静默丢包（wp12d H1）

**低置信/基本排除；保留一次性探针。**

- 我方 `fast_path_rx_noinvalidate_nostats()` 在 `!stuff` 时直接 `return`，不投递也不释放（`$W/packet_hook/fastpath.c:380-401`）。这是源码中唯一「rx 链路上静默丢 fpb」的分支。
- 但 br0 在 RouterOS net 创建时走 `NETDEV_REGISTER`：`fp_device_changed()` 调 `fp_dev_create()`，后者设 `stuff = fp_stuff_global`（`$W/packet_hook/main.c:282-297`、`:508-520`）；`register_netdevice_notifier()` 在非 boot phase 会回放已存在设备（`$K/net/core/dev.c:2043-2065`）。packet_hook 由 initrd 早期加载，br0 由 net 后期创建，顺序上必然覆盖。
- 官方 `fast_path_rx_noinvalidate_nostats` 对 `stuff==NULL` 会直接解引用崩溃（REA 0x102848 无判空）；若官方在同一硬件/同一路径上正常（项目前提），则可反证官方 br0 的 stuff 非空。我方同一 notifier 模型没有理由不同。
- 结论：H1 基本排除，但 E3 仍加一条一次性 `br0->fp.stuff` 打印作为闭环。

### 4.10 (f5) peer 侧 ARP/邻居/MAC 状态

**待证；E1 的廉价探针即可关闭或坐实。**

- 若 board 端 br0 的 MAC 在 warm ping 之后发生变化（RouterOS net 延迟 re-apply/admin-mac 重下发），peer 的 neighbor 缓存会继续指向旧 MAC；旧 MAC 的 LOCAL FDB 条目已被 `br_fdb_change_mac_address()` 删除（`$K/net/bridge/br_fdb.c:510-546`），未知单播在 `br_handle_frame_finish()` 中 `local_rcv=false`，不会上送 br0，于是后续 ping 全丢，直到 peer 重新 ARP。该形态与 1/1→0/3 完全一致。
- 反向的「peer 缓存被端口 MAC 覆盖」也可能：若 warm 回包的 L2 源不是 br0 MAC（例如走了错误 egress 路径/端口），peer 会把 192.168.70.1 改成端口 MAC，后续请求发到该 MAC；端口 MAC 在本口 ingress，交换机会按目的=入口口处理。
- 现有记录没有 peer 的 `ip neigh` 或 board 的 `ip link br0` 时间线；E1 必须逐步骤留证。

---

### 4.11 (f6) GPL 源 vs 官方 7.26beta7 bridge2 二进制：fast_path 保真度差异

**差异确认；对本 gate 的致丢作用待证。**

- 我方 `$K/net/bridge/fast_path.c` 是**厂商 GPL 源** `gpl/bridge2/fast_path.c` 的移植：`fast_path_handler()` 只检查 port/state、`BROPT_VLAN_ENABLED`、长度、multicast、源 FDB、目的 LOCAL（GPL 源 `:104-166`；我方 `$K/.../fast_path.c:448-505`）。
- 官方 7.26beta7 的 `bridge2.ko` 二进制（REA `0x10fb48`）在同样路径上**多出**：`dev->rx_handler == br_handle_frame` 显式检查、`br_dhcp_snooping_needs_slow_path()`、`fast_path_vlan_level()`/802.1Q/802.1ad 检查、`br_vlan_find()`、以及 `rx:` 内对 bridge VLAN 设备（`vlan_info`）的查表与 4 字节 tag 重写（`LAB_0010fd44` 段）。这些在 GPL 源中**不存在**。
- 对本次 gate 的**无 VLAN、无 DHCP snooping、非 hw-offload 普通 untagged IPv4**，两边都会走到同一 `rx:` 分支，所以这不是已确认的致丢原因；但它是一个**移植保真度缺口**：在 vlan-filtering、dhcp-snooping、switch_group/hw=yes 等配置下，官方可能提前 `return 0` 走慢路径，而我方会继续走快路径。若未来任何 bridge 用例在这些配置下出现异常，应首先按 S-1 用 0x10fb48 的行为补齐，而不是继续用 GPL 源解释。
- 该差异也提示：**不能仅凭 GPL 源判定「官方也会这样丢」**。E1 若在洁净拓扑 + vlan-filtering=no 下仍失败，需再用 vlan-filtering=no/yes 对照和 `fp_allowed` 状态确认走的是哪条分支。

---

## 5. 排序与判据

### 5.1 gate（peer→board 3-ping 0/3）

| 排序 | 候选 | 置信 | 支持证据 | 反证/缺口 | 判别 |
|---:|---|---|---|---|---|
| 1 | 交换机侧 FDB/回程状态（br0 MAC 的 ATU 归属被 warm 交换改变，或环路导致单播被吸走） | 中 | board7 `:49` 同短接造成「广播可达、单播回程被环路端口吸走」；1/1→0/3 是状态变更签名；wp12d §4 判定短接+同桥=环路 | WP10 时短接可能在位与否未知；canonical 无 ATU dump；board10 ATU dump 中 br0 MAC（A2）根本没出现 | E1/E2：peer `ip neigh` + board `ip link br0` + debugfs ATU（br0 MAC 的 port_mask）逐步 dump |
| 2 | peer 侧 ARP/邻居/MAC 变化 | 中低 | 1/1→0/3 也符合「peer 缓存换了目的 MAC」；旧 MAC 的 LOCAL FDB 被删后未知单播不上送 | 无任何 peer neigh 时间线 | E1：`ip -s neigh show 192.168.70.1` 每步记录 |
| 3 | 软件快路径重注入/内层 dispatch 丢帧（含 `!stuff`、handler 提前 consume、slow handler 未跑到） | 低（被强反证） | `rx:` 分支是唯一处理单播到 br0 的软件路径；wp12d §7 的假设 | **board→peer 3/3**：同一 `rx:` 分支、同一 MAC 对、连续 3 帧成功；说明该分支至少能反复投递。除非 board→peer 的 3 个回包全部走了 slow 路径（无证据） | E3：在 `fast_path_handler` 各返回点/`fast_path_rx_slow`/`fp_buf_to_skb` 加计数或 kprobe |
| 4 | 计数器归因（br0.rx 少计） | 已确认存在，但无关 gate | 快路径绕过 `dev_sw_netstats_rx_add` | gate 读 ping 回包 | 不需要实验（源码已证） |
| 5 | 容量/NAPI/ring/深度 | 排除 | 3 帧/3 s；400 帧/10×150 均成功 | — | 不需要实验 |

**关键逻辑**：任何「rx 重注入必丢」的假设都必须解释为什么 board→peer 的 3 个连续回包（同样是 peer MAC → br0 MAC、同样命中 `rx:`）能 3/3 成功。现有记录无法给出这个解释，因此排序 3 低于 1/2。

### 5.2 board10 bulk（broadcast 1539→949）

| 排序 | 候选 | 置信 | 支持证据 | 缺口 | 判别 |
|---:|---|---|---|---|---|
| 1 | QDMA RX ring（q0=1024）在未整形突发下溢出 | 高（机制类确认） | 400→100%、1500→61.7%、10×150→99.5% 三元组；ring 尺寸集合只有 1024 落在 410..1500；TX ring 同为 1024，可一次性注入接近满环的突发 | 未直读 GSW 帧的 qid；未读 NO_CPU_DSCP/ring 满计数 | E5：qid kprobe + `REG_INT_STATUS` NO_CPU_DSCP + per-ring 计数 |
| 2 | 64 KiB skb_bin 类 + 94 MiB free 导致 refill/alloc 失败，减少可投递槽位 | 中（事实确认、因果待证） | dmesg 65920；ring 满载 ~65.5 MiB；free 94.1 MiB；refill 失败静默无计数；400 帧（25.6 MiB）成功 | 无 refill-failure/MemFree 时间线；free/alloc 基本平衡 | E5：加 refill 失败计数 + 抓 `MemFree/Slab`；重启且不加载 traffic_gen（回到小类）对照 |
| 3 | MFC 反射造成的 2× CPU 负载放大 | 确认存在，非充分原因 | eth3.rx 1539 = 反射副本 | paced 也 2× 且 99.5% | E5 的对照即可 |
| 4 | 计数器少计 | 排除（广播全慢路径） | br0.rx 只含慢路径，广播正好全走慢路径 | — | 源码已证 |
| 5 | 桥软件逻辑/重注入 | 排除（广播不进 rx 分支） | `fast_path.c:466` | — | 源码已证 |

---

## 6. 最小判别实验（供下一 QEMU/板波直接执行）

> 约定：E1–E3 可共用 1 次 boot；E4 在 QEMU（服务器侧，不在板上）；E5 需 1 次 boot。所有上板动作仍受 R-06/S-4（单飞、RAM-only、write-sect=0、lan4 非破坏）约束。

### E1（最高优先，澄清 gate 的拓扑与状态）— 洁净拓扑 IT-BR-01 复测

**目标**：在「无短接 + peer 能路由到 br0」的拓扑下重跑 1/1→3/3 序列，并在每一步抓 peer/board/switch 三侧状态，判决 §5.1 的候选 1/2/3。

**拓扑二选一**（优先 A）：
- A. 移除 lan2↔lan3 短接；peer 接 lan3；`br-test` 含 lan2+lan3（无环）。
- B. 保留短接不动；peer 接 lan2；`br-test` 仅含 lan2（无环，且能覆盖 peer→br0 的单播路径）。

**步骤（每步后都抓下面全部快照）**：
1. 创建 `br-test`（admin-mac=02:11:22:33:44:55，protocol-mode=none），加端口，加地址 192.168.70.1/24；等待 3 s。
2. board→peer：`/ping 192.168.70.2 count=1`、`count=3`（复现 board 侧基线）。
3. peer warm：`ping -c 1 -W 1 192.168.70.1`。
4. peer burst：`ping -c 3 -W 1 192.168.70.1`。
5. 如失败，再 warm 一次 `ping -c 1`，观察是否「永远只有每个新 flow 的第 1 帧成功」。

**每步快照**：
- peer：`ip -s neigh show 192.168.70.1`、`ip link show eth4`、`bridge fdb show 2>/dev/null`。
- board kernel：`ip link show br0`（MAC）、`bridge fdb show br br0`（LOCAL 条目）、`ip neigh show 192.168.70.2`、`cat /sys/class/net/br0/statistics/{rx_packets,rx_bytes}`、`cat /sys/class/net/eth2/statistics/*`、`cat /sys/class/net/eth3/statistics/*`。
- packet_hook/bridge2：`cat /sys/kernel/fp_allowed`（重点 14 行）、`cat /sys/kernel/fp_bridge_active`、`cat /sys/kernel/fp_bridge_counter`。
- switch：debugfs `matrix`、`vtu`、`atu`（重点看 br0 MAC 与 peer MAC 的 port_mask；CPU 口应为 bit6=0x40）。
- dmesg tail（`skb_bin`、packet_hook、switch 诊断）。

**判据**：
- 若只在「带短接」拓扑失败、无短接拓扑通过 → gate 是拓扑/环路伪影，IT-BR-01 应按洁净拓扑改判/重跑（S-10 允许凭证据改判）。
- 若洁净拓扑仍 1/1→0/3：
  - peer neigh 的 MAC 变化 → 候选 2；
  - br0 MAC 的 ATU port_mask 在 warm 后从前端口变为某前端口（非 0x40）→ 候选 1；
  - ATU/neigh 均正常且 fp_bridge_counter 在 3x 期间增长 → 帧被快路径消费但未到 IP → 候选 3，转 E3。

### E2（交换机状态）— ATU/端口矩阵对 br0 MAC 的逐步 dump

- 用 `$W/en7581_fp` 现有 debugfs `atu`（`en7581_gsw.c:3139-3230`）在 E1 每一步后 dump；记录 br0 MAC（02:11:22:33:44:55）与 peer MAC 的 `vid/port_mask/aging/static`。
- 同时 dump `MFC`、PCR2/3/6、PSC2/3（SA_DIS/learning 位）。
- 判据：warm 后 br0 MAC 若出现在 port2/3（非 0x40），即坐实「交换机把发往 bridge 的帧按前端口转发」；若始终 0x40/不存在，则交换机侧排除。

### E3（软件快路径）— 逐 handler/返回点计数 + 一次性 stuff 检查

- 在 debug build（或 kprobe，若 #140 的 kprobe 符号表可用）加只读计数：
  - `fast_path_handler()`：进入次数、`return 0` 各原因（非 port/非 forwarding/VLAN/multicast/源 miss/LOCAL 源/dest miss/should_deliver 失败）、`rx:` 次数；
  - `rx:` 内层 dispatch：每个 handler 的返回码（0/-1/dev）；
  - `fast_path_rx_slow()`：调用次数、`fp_buf_to_skb` 返回 NULL 次数、`netif_receive_skb` 返回；
  - `br_pass_frame_up()`：慢路径投递次数；
  - `br0->fp.stuff` 一次性 `pr_info`（确认非 NULL）。
- 判据：3 个 ping 期间 `rx:` 次数=3 且 slow 投递=0 → 软件丢弃点在内层 dispatch/慢路径；`rx:` 次数=0 → 快路径未命中（转 E2）；`rx:`=3 且投递=3 → 软件层无责（转 peer/交换机侧）。

### E4（QEMU 通用层复现）— veth + bridge + 手工 fpb 注入

- 目的：判定「通用 packet_hook/bridge2 重注入」是否本身会丢 1→3 序列；不依赖 EN7581。
- 做法：在 QEMU #140 客户机内加载一个**只读测试模块**（新目录，不入既有记录），该模块：
  1. 建 `veth`/或使用现有 virtio netdev，按 E1 的 admin-mac 方式建 bridge（确保 bridge MAC ≠ 端口 MAC）；
  2. 用 `skb_bin_alloc_buffer()` + 手写 Ethernet/IP/UDP 帧，构造 `fp_buf`；
  3. 以端口 dev 为 `dev` 调 `fast_path_rx_noinvalidate_nostats(port_dev, &fpb)`，目的 MAC = br0 MAC；连续注入 1 帧 + 3 帧；
  4. 用绑在 br0 IP 上的 UDP socket 验证 1+3 是否都收到。
- 判据：1+3 全收 → 通用层无责，gate 指向板级（交换机/peer/拓扑）；出现 1 收 3 丢 → 通用层复现，按 E3 的计数直接定位 handler。
- 预算：0 板卡 boot（纯服务器 QEMU），但仍受 QEMU 端口/单飞资源约束。

### E5（bulk 容量/refill 判别）— 未整形 vs 整形 + 逐环/逐原因计数

- 在 `en7581_qdma_rx_process()`/`en7581_qdma_rx_refill()` 增加只读计数（新 debugfs 或 stats 扩展；en7581_fp 是后端模块，允许）：
  - 每个 qid 的 processed、ring-full 观测（`!bufs[slot].base` 提前 break）、refill 成功/失败、`en7581_rx_map_len` 失败；
  - 读取 `REG_INT_STATUS` 的 `RXn_NO_CPU_DSCP` 位（en7581_regs.h:548-563）并计数；
  - 从 kprobe/日志确认 GSW 帧的 qid。
- 复跑三条曲线：400 帧未整形、1500 帧未整形、10×150（0.15 s）；每次前后记录 `MemFree`、`Slab`、`br0.rx`、`fp_bridge_counter`。
- 判据：
  - qid=0 且 NO_CPU_DSCP/ring-full 计数 ≈ 丢失数 → **ring 容量**（选项：加大 q0 ring，或把 GSW 流量引导到 1024 ring）。
  - refill 失败计数 > 0 且 MemFree 低 → **64 KiB 类/refill**（选项：把 RX bin 上限与 traffic_gen 的 65536 解耦，或改用按设备/按 MTU 的类）。
  - 两者均 0 而 `!bufs.slot` 提前 break 计数 > 0 → 查 refill 的 `b->base` 为空（posted 不足）。
- 对照（需 1 次 boot）：不加载 traffic_gen（或在其加载前跑 burst），验证 2 KiB/16 KiB 类下 1500 帧是否仍丢；注意 `skb_bin_max_len` 单调，换类需要重启。

---

## 7. 已确认机制的修复设计选项（仅限确认项；S-1/R-03 约束）

> 说明：以下**不是**对 gate 的修复；gate 在 E1–E4 判决前不允许改冻结层。已被确认的只有「bulk 的有限接收缓冲机制类」和「计数器归因差异」。

### 7.1 可观测性（先做，低风险，en7581_fp 属后端模块）

1. 在 `en7581_txrx_stats` 增加：`refill_alloc_fail`、`refill_map_fail`、`refill_dma_fail`、`ring_empty_break`、`no_cpu_dscp[32]`；在 stats/debugfs 暴露。
2. 读并清 `REG_INT_STATUS` 的 `RXn_NO_CPU_DSCP` 位（当前 IRQ handler 不读，`en7581_qdma.c:281-320`），作为硬件「无描述符」的直接证据。
3. debugfs `atu` 已存在（`en7581_gsw.c:3139-3230`）；补 `pcr/mfc/psc` 同行输出即可支持 E2。
   这些是 en7581_fp 本地改动，不涉及 packet_hook/bridge2/switch 冻结层。

### 7.2 若 E5 坐实「QDMA ring 容量」

- 选项 A：把 GSW/GDM1 的接收 ring 调到 1024（若确认它当前不是 q0）；或增大 q0（受硬件 `RX_RING_SIZE_MASK` 与 reserved memory 限制，需按 MT7531/EN7581 文档核对，不能盲改）。
- 选项 B：在 GSW→CPU 方向加流控/反压（若硬件支持 pause/queue 阈值），或把未整形突发的 CPU 侧接收与 TX 侧队列解耦（例如 TX 侧在 ring 高水位时停止调度）。
- 选项 C：验收口径上把「单次未整形 > RX ring 容量」列为已知容量行为，gate 使用整形/有界批（IT-BR-01 本身不是吞吐用例）。这需要用户/验收方确认，不可自行改判。
- 触发条件：E5 的 NO_CPU_DSCP/ring-full 计数与丢失数对齐。

### 7.3 若 E5 坐实「64 KiB skb_bin 类/refill」

- 把 `skb_bin_max_len` 从全局单值改为**按设备/按用途**（RX 用 GDM long-len 上限 16128，或按 dev->l2mtu；traffic_gen 的 64 KiB 帧走独立路径），避免 traffic_gen 把 EN7581 RX 的每个 buffer 抬到 64 KiB。
- 这会触及 `packet_hook/skb_bin.c`（冻结）与 `traffic_gen`（companion），必须 S-1：先有 E5 证据，再写豁免条目（理由/影响面/验证），独立可回退 patch，QEMU→RAM-only 板复核（S-7 五步）。
- 备选：在 EN7581 RX 侧绕过全局类（用自己的 kmalloc 大小 + 自有 free 路径）——仍会改冻结层 ABI/所有权，需同等豁免。

### 7.4 计数器对齐（可选，非 gate 修复）

- 官方快路径对 `br->dev->fp.stats->fp_rx_packet/byte` 计数（REA 0x10fb48），我方用 module-private 计数器；若要让我们能像官方一样从 `dev->fp` 读 bridge rx，需要在 `br2_fp_account()` 中同时增加 `br->dev->fp.stats` 的 fp_rx（bridge2 冻结层，S-1）。在 gate 判决前不做；board10 的广播计数不受影响。

### 7.5 gate 的修复

- **当前不设计任何 gate 修复**。E1–E4 未判决前，任何 `!stuff` 兜底、深度限制、ATU 写、SA_DIS 改动都属于猜测性改动，违反 S-10。E3 若坐实某个 handler 丢弃，再按新 REA 证据走 S-1/S-7。

---

## 8. 待证清单

1. **WP10（11-29）时 lan2↔lan3 短接是否在位**：由 E1 的接线确认 + `lan3` link 行为判定；若在位，gate 可能是环路伪影。
2. **GSW/GDM1 帧落到哪个 QDMA RX qid**：kprobe `en7581_qdma_rx_process` 或读 RXn_DONE 位；决定 (a) 的 ring 号。
3. **949 是 ring 槽位上限还是 refill/内存上限**：E5 的 NO_CPU_DSCP/ring-full vs refill-fail/MemFree 判别。
4. **br0 MAC 的 ATU 归属在 warm ping 前后是否变化**：E2 的 debugfs `atu` 逐步 dump。
5. **peer 的 neighbor 是否在 warm ping 后改 MAC**：E1 的 `ip -s neigh` 时间线。
6. **3x 期间 `rx:` 分支是否执行、内层 handler 返回什么**：E3 计数/kprobe。
7. **`br0->fp.stuff` 是否非空**：E3 一次性打印；源码推断为非空。
8. **官方 `br0` 的 rx 计数到底由谁提供**（rtnl? fp? net 私有路径）：需要 REA `net` 的接口统计路径；本 gate 不需要，但会影响未来 counter-based 用例。
9. **64 KiB 类与 590 丢包的因果关系**：E5 对照（重启不加载 traffic_gen）。
10. **官方 packet_hook 的 per-CPU NAPI/GRO 与 `netif_receive_try_fp` 调用点是否影响 gate**：官方 packet_hook 确实注册了 `netif_receive_try_fp_func`（REA 0x122940.c:30），但官方内核是否在 netif_receive 路径调用它，kernel726 语料未找到调用者（待证）；E4 通用层复现可间接回答，若通用层无责则无需移植。
11. **GPL bridge2 fast_path 与官方 7.26 二进制的差异是否在其它 bridge 配置下改变行为**：需按 0x10fb48 的 VLAN/DHCP/switch-group 检查逐项对照；当前 gate 配置（untagged、无 snooping）不触发，但不能外推到全部验收。
12. **官方 net 的 bridge RX 显示是否 = `/sys/class/net/br0/statistics/rx_packets` + `/sys/kernel/fp_bridge_counter` 的组合；我方 compat 的 `fp_bridge_counter` 是否接到 bridge2 fast-path 计数**：WP11 日志显示 net（pid 924）读取 `/ros/sys/kernel/fp_bridge_active` / `fp_bridge_counter`，返回 `0.` 和 `0 0 0 0`（`$W/realdevice_merge/staging/wp11/wp11-live3-console.log:104-113`），疑为 roscompat 提供的同名文件而非 bridge2 的 group；需在 E1 同时读三个文件确认归属。

---

## 9. 引用索引（可复算）

### 9.1 我方源码

- 桥快路径：`$K/net/bridge/fast_path.c:307-343`（计数）、`:415-445`（fast_forward）、`:448-505`（fast_path_handler，L466 multicast、L475/494 LOCAL、L500-505 rx 重注入）。
- 桥慢路径/计数：`$K/net/bridge/br_input.c:45-101`（br_pass_frame_up、`dev_sw_netstats_rx_add` L51、`br2_sp_rx_inc` L85、per_cpu_port L88-99）；`:520-548`（default/STP 分支与 `custom_packet_hook_rx`）。
- br0 统计：`$K/net/bridge/br_device.c:513`（`ndo_get_stats64=dev_get_tstats64`）；`$K/net/core/dev.c:12019-12068`（`dev_get_stats`）。
- FDB MAC 变更：`$K/net/bridge/br_fdb.c:510-546`。
- fast_forward 条件：`$K/net/bridge/br_if.c:822-870`（端口 MAC 必须等于 bridge MAC 才武装双口 shortcut）。
- packet_hook 慢路径/分发：`$W/packet_hook/fastpath.c:353-370`（fast_path_rx_slow）、`:380-413`（dispatch、`!stuff` L389-390、handler 调用 L404）。
- skb_bin：`$W/packet_hook/skb_bin.c:84`（`skb_bin_max_len`）、`:94-101`（alloc）、`:118-135`（request、round_up、`pr_info`）、`:155-174`（fp_buf_to_skb）。
- traffic_gen：`$W/traffic_gen/traffic_gen.c:1797`（`skb_bin_request(TG_NAME, 65536)`）。
- EN7581 RX ring/refill：`$W/en7581_fp/en7581_regs.h:1040-1049`（TX 1024 / RX_DSCP_NUM）、`:548-563`（RXn_NO_CPU_DSCP）；`$W/en7581_fp/en7581_ring.c:85-101`（map_len）、`:108-160`（ring init/ndesc）、`:186-228`（refill、静默 break）；`$W/en7581_fp/en7581_txrx.c:304-458`（rx_process、budget、`:455` refill）；`$W/en7581_fp/en7581_qdma.c:192-232`（NAPI poll/rearm）、`:530-539`（threaded NAPI）。
- EN7581 L2MTU/bin 上限：`$W/en7581_fp/en7581_fp.h:60-64`（L2MTU_MAX 9198/默认 0x640/headroom 0x52）；`$W/en7581_fp/en7581_main.c:148-149`（master open 的 skb_bin_request）、`:415`（默认 l2mtu）；`$W/en7581_fp/en7581_dp.c:410-419`（GDM change_l2mtu 再 request）。
- 冻结规则：`$S/AGENT_RULES.md:132-162`（R-03）、`:463-476`（S-1）、`:642-652`（S-10）。

### 9.2 官方二进制 REA（Ghidra 12.2 / REA 6.10.1，analysis_profile `79602b89f8253ac84d6848c27fc714a3c3601db30a96e32605d504127feed1a8`）

- packet_hook `fast_path_rx_noinvalidate_nostats` 0x102848：`$R/pseudocode/lib__modules__5.6.3__drivers__net__packet_hook/functions/0x102848.c`（范围 0x102848-0x1028d3）。
- packet_hook `netif_receive_try_fp_func` 0x1042a8 与指针注册 0x122940：同目录 `0x1042a8.c` / `0x122940.c:30`（`_netif_receive_try_fp = netif_receive_try_fp_func`）。
- packet_hook `fast_path_rx_slow` 0x102368：同目录 `0x102368.c`（0x102368-0x102477；per-CPU NAPI/GRO + 重入哨兵）。
- packet_hook `register_fast_path` 0x104f70：同目录 `0x104f70.c`（netns 共享 stuff）。
- bridge2 `fast_path_handler` 0x10fb48：`$R/pseudocode/lib__modules__5.6.3__net__bridge__bridge2/functions/0x10fb48.c`（0x10fb48-0x10fce3 / 0x10fcf0-0x1101bf / 0x1101f0-0x110207；rx 分支 + br->dev->fp fp_rx 计数）。
- bridge2 `br_pass_frame_up` 0x105dc0：同目录 `0x105dc0.c`（0x105dc0-0x105edb；dev->fp sp_rx 计数）。
- 官方内核 `dev_get_stats` 0x6037a0：`$R/kernel726/pseudo_core/functions/0x6037a0.c`（0x6037a0-0x603867）。
- 官方 GPL 源交叉核对：`/home/free/xg-040g-md/fwdfast_rea/gpl/bridge2/fast_path.c:118-166` 与 `$K/net/bridge/fast_path.c:448-505` 的 rx 分支语义一致（vendor 5.6.3 GPL 源）；但官方 7.26beta7 二进制 0x10fb48 比 GPL 源多出 VLAN/DHCP-snooping/switch-group/vlan-device 检查（§4.11），故 GPL 源不能替代官方二进制作为最终行为依据。
- `net` 字符串 REA：`$S/partial_closure/_scratch/rea_net_rxbyte.json`、`rea_net_rxpacket.json`（REA search-bytes；已加载 1,847,466 B；`rx-byte`/`rx-packet` 0 命中）；`rea_net_stats_strings.json`（REA search；命中 `/sys/class/net/`@0x18979c、`/sys/kernel/fp_bridge_active`@0x18fded、`/sys/kernel/fp_bridge_counter`@0x18fe0a、`/sys/class/net/%s/queues`@0x1905c0、`packet statistics`@0x197f35）。

### 9.3 板上/台账证据

- IT-BR-01 台账：`$R/cli_test_726/results.jsonl:1139`（2026-11-29 13:25:30 PARTIAL）、`:1136`（BR-03 PASS 同述 burst loss）。
- gate 定义：`$R/cli_test_726/tools/plans_b4.py:239-262`；`$W/realdevice_merge/staging/wp10/wp10_verify.py:270-300`。
- peer 原始输出：`$W/realdevice_merge/staging/wp10/verify-br01.json`。
- board10：`$S/board10_gsw_matrix/wp12_board10_gsw_matrix_report.md:19,61,63-66,83-84,191`；`10_t1_untagged/result.json`（`t1_ingress_bulk_udp`）；`10_t1_untagged/supp/result_supplement.json`（400 与 paced）；`10_t1_untagged/dmesg_t1.txt:11-12`；`00_preflight/resource.txt:4-5`；`00_preflight/dmesg_baseline.txt`（traffic_gen 事件）；`10_t1_untagged/debugfs_t1_baseline.txt`/`debugfs_t1_after_traffic.txt`（ATU：仅 F6/A3 在 0x04，未见 br0 MAC A2）。
- WP10：`$W/realdevice_merge/staging/wp10/wp10-verify.log:279,353,1210-1211`；`console-wp10b-final-clean-live.log:289`。
- 短接/环路：`$S/wp12d_bridge_switch_rea.md:70-85,321-329,348,379,763`；`$S/board7_wp12c/wp12_board7_wp12c_report.md:49,93-94,224,246`；`$S/board8_wg_lan23/wp12_board8_wg_lan23_report.md:24,140-157`。

---

（报告结束）
