# WP-E 数据面档位矩阵板上报告（同一 Boot #3 实例，未重启）

- 日期：2026-11-30（UTC）
- 板卡：Nokia XG-040G-MD（Airoha EN7581），管理口 lan4=192.168.50.136/24
- 镜像：WP12b `9aa6a8aa…`；内核 `6.18.60 #134`；RouterOS 7.26beta7
- 本波 **未重启**：同一 Boot #3 实例，boot 预算不变（3/12–18）；收尾 uptime 1h22m46s
- 单飞：整波由外部 flock 持有 `$R/work/cli_test_726/.lock`；收尾释放并复核 `LOCK_FREE_AFTER_WAVE`
- 证据根：`board4/`；汇总 `board4/analysis.json`；校验 `board4/SHA256SUMS.board4`

## 0. 结论摘要

- **E2 三档 UDP 下行全部按 max-limit 限速**：1M→**1.047 Mbps**、10M→**10.228 Mbps**、
  100M→**101.963 Mbps**（5 s 通过率），丢弃 **98.96% / 89.89% / 66.40%**；
  无队列对照路径分别实测 **102.45 Mbps**（100M blast）与 **307.56 Mbps**（300M blast），
  100M 档可被清晰区分（>110 Mbps 预检通过）。
- **A5 reset-counters PASS**：`reset-counters-all` 将 6,394,280/292,440 清零到 0/0/0，
  5 包 ping 后回升 1,936/828。
- **C3 queue tree（fw 分类器）负结果**：mangle 已标记 **42,662 包 / 63,305,389 B**，
  imq hooks 已注册（4）、HTB 已建立、imq 24/24 UP，但 tree 的
  bytes/packets/dropped/rate **全为 0**。断点在 **fw-classifier/tree 入队**，
  不在 mark 路径；按要求未在板上迭代修复。
- **TCP@10M = E/pending-env**：peer `iperf -c 192.168.70.1 -t 5` →
  `connect failed: Connection refused`（板侧无 iperf/btest server）。
- **上行 A4 = E/pending-env**：`/tool bandwidth-test` 无 server（`resolve failed`）；
  traffic-generator 菜单存在但需持久 packet-template/stream；低 rate 样本为
  5000×1400B ping（peer RX +7,093,098 B / 50.7 s ≈ **1.12 Mbps**）。
- **回归 PASS**：queue/tree/mangle/address 全清；`/export terse` 对 WP11d 基线与
  本 boot 基线均 **0 增 0 删**；write-sect **0/0**；0 新 Oops/BUG/panic；
  管理 ping 3/3；板卡保持 #134 运行。

## 1. 方法与证据纪律

- **拓扑（沿用 Boot #3 的 B0 形态）**：peer OpenWrt eth4=`192.168.70.2/24` 直连板卡 lan3；
  板卡 lan3 临时加 `192.168.70.1/24 comment=tc-wp12e-topo`（官方 CLI，收尾删除）。
  板→peer 3/3、peer→板 3/3（首次 board→peer ping 首包 status 22 瞬态，重测 3/3；
  负证据保留在 `topology/first_attempt_result.json`）。
- **peer 访问**：经 xgser `/dev/ttyUSB2` 串口下发命令；`/32` 路由+静态 neigh 是早期指向
  192.168.50.136 的残留方案（Boot #3 实测不可达），本波使用已证明的 /24 测试地址，
  收尾按 board3 形态删除 `/32` 路由与 neigh（本来就不存在）。
- **板卡访问**：配置只走官方 CLI（SSH + ros_pty）；compat shell（TCP 2222）只读
  dmesg/proc/sysfs。本镜像 **无 `tc` 二进制**（`NO_TC_BINARY`），无 qdisc/class/filter 文本。
- **计数来源**：板卡 lan3 官方计数器 + `/queue simple print stats` +
  peer 发送 datagram 数。peer iperf2 2.0.5 的带宽字段有 `0.00 (null)s` 显示缺陷，
  不采用其带宽值；以 datagram 数与 lan3 RX 为准。
- **采样**：每档 12 点（约 1.2 s 节奏，复用 board3 sampler）。RouterOS queue 计数器
  更新粒度约 1.5 s，逐步斜率会 aliasing（1M 1.99M、10M 20.13M、100M 200.6M），
  故以 **5 s 通过率** 与 **OLS 斜率** 为准，逐步斜率仅作诊断。
- **方向映射**：target=lan3 时，peer→board 流量落在 queue stats 的 pair0
  （与 Boot #3 一致）；pair1 为反向/背景。三档 `shaped_pair=0`。

## 2. E2 档位矩阵（queue simple target=lan3，peer→board UDP，5 s blast）

| 档位 | 对照 blast | 对照 lan3 RX / 5s 速率 | 有队列通过 | 通过率(5s) / OLS 斜率 | 丢弃 |
|---|---|---|---|---|---|
| 1M | 100M | 64,030,054 B / 42,241 pkt；**102.45 Mbps** | 654,112 B / 439 pkt | **1.047 / 0.952 Mbps** | 41,884 pkt（**98.96%**） |
| 10M | 100M | 64,030,118 B / 42,242 pkt；**102.45 Mbps** | 6,392,312 B / 4,272 pkt | **10.228 / 9.510 Mbps** | 37,970 pkt（**89.89%**） |
| 100M | 300M | 192,226,110 B / 126,804 pkt；**307.56 Mbps** | 63,726,764 B / 42,546 pkt | **101.963 / 97.169 Mbps** | 84,085 pkt（**66.40%**） |

- **对照**：peer `iperf -u -c 192.168.70.1 -p 9999 -t 5 -b <blast>`，无队列；
  datagram 数 42,735（100M）/127,296（300M）。证据
  `control_1M/`、`control_10M/`、`control_100M/` 的 `peer_iperf_control_*.txt` 与 `result.json`。
- **限速**：`/queue simple add name=tc-wp12e-q target=lan3 max-limit=<tier>/<tier>
  comment=tc-wp12e`；同 blast；限速期间采样 12 点，final_stats 落盘。
  证据 `shaped_1M/`、`shaped_10M/`、`shaped_100M/` 的 `samples.json`、
  `final_stats.txt`、`peer_iperf_shaped_*.txt`、`result.json`。
- **HTB class/ceil 对齐**（dmesg，`shaped_*/dmesg_after_add.txt`）：
  - 1M：`40005/40006 parent 40000 rate=32 ceil=125000`（=1 Mbps）
  - 10M：`70008/70009 parent 70000 rate=32 ceil=1250000`（=10 Mbps）
  - 100M：`d000e/d000f parent d0000 rate=32 ceil=12500000`（=100 Mbps）
  - Boot #3 F-1 的 `10002/10003 parent 10000 ceil=1250000` 同 boot 仍在 dmesg 中。
- **包数闭合**：1M 439 通过 + 41,884 丢弃 = 42,323（RX 42,326）；
  10M 4,272 + 37,970 = 42,242（RX 42,243）；
  100M 42,546 + 84,085 = 126,631（RX 126,632）。令牌桶/丢弃计数自洽。
- **100M 档环境预检**：300M blast 对照实际 307.56 Mbps >110 Mbps，满足“可区分 100M 档”
  的前提；未触发环境上限降级。

## 3. TCP@10M（A4 TCP）

- 命令：peer `iperf -c 192.168.70.1 -t 5`（10M 队列生效）。
- 结果：`connect failed: Connection refused`；无 TCP 服务端，未产生 TCP 吞吐。
- 判定：**E/pending-env**。本 compat 板侧无 iperf/btest server；peer 仅 iperf2 客户端，
  无 btest 客户端。原始证据 `tcp/peer_iperf_tcp.txt`、`tcp/result.json`。

## 4. 上行方向（board→peer，A4 upload）

- **官方生成器 survey**：
  - `/tool traffic-generator print` 可接受但为空；`packet-template print` / `stream print`
    均为空；高 rate 生成需要持久 packet-template/stream 对象（`/nova/store/traffic-generator-*`）。
  - `/tool bandwidth-test print` → `failure: resolve failed`（无远端 btest server）。
  - 结论：本 boot 无即可用的高 rate 官方上行生成器。
- **ping as-value 缺陷**：`/ping ... as-value` 在本 compat 镜像返回
  `action timed out - try again, if contact MikroTik support…`；改用等价普通 ping。
- **低 rate 上行样本**（10M 队列）：`/ping 192.168.70.2 count=5000 size=1400
  interval=00:00:00.01`：
  - 最终 summary `sent=5000 received=4551 packet-loss=8%`（RouterOS 每 20 包输出中间 summary，
    取最后一条；完整输出 `upload/ping_full.txt`，383,757 B）。
  - lan3 `tx-packet` +5,024、`driver-tx-byte` +7,071,694；peer eth4 RX +7,093,098 B；
    queue bytes 双向 +7,006,968 / +7,000,816，packets +5,022 / +5,004。
  - 方向性上行速率 = 7,093,098×8 / 50.7 s ≈ **1.12 Mbps**（远低于 10M，不发生限速）。
- 判定：**上传档 A4 = E/pending-env（仅低 rate 样本）**；未伪造高 rate 数字。
  证据 `upload/result.json`、`ping_full.txt`、`as_value_probe.txt`。

## 5. A5 reset-counters（10M 队列）

- 在 10M 限速跑完之后、队列仍存活时执行 `/queue simple reset-counters-all`。
- before：`bytes=6,394,280/292,440`；after：`bytes=0/0 packets=0/0 dropped=0/0`。
- peer→board 5 包 ping 后：`bytes=1,936/828`（计数重新增长）。
- 判定：**PASS**。证据 `reset/before_stats.txt`、`after_reset_stats.txt`、
  `regrown_stats.txt`、`before_detail.txt`、`after_reset_detail.txt`、`result.json`。

## 6. E5 queue tree / C3（关键负结果）

- **对象**（官方 CLI，一次下发，未迭代修复）：
  - `/ip firewall mangle add chain=prerouting action=mark-packet
    new-packet-mark=tc-wp12e-mark src-address=192.168.70.2/32 comment=tc-wp12e`
  - `/queue tree add name=tc-wp12e-tree parent=global packet-mark=tc-wp12e-mark
    max-limit=10M comment=tc-wp12e`
  - chain 选择说明：本波流量 peer→board 为本地投递（LOCAL_IN），campaign 的
    mark-packet 验收先例（TC-IP-FIREWALL-MANGLE）即 chain=prerouting；
    chain=forward 对本地投递不生效，故按任务书“可调整 chain”条款使用 prerouting。
- **下发结果**：mangle 与 tree 均一次成功；tree detail：
  `parent=global packet-mark=tc-wp12e-mark max-limit=10M queue=default-small`。
- **打流**：peer 100M UDP 5 s；板卡 lan3 RX +64,031,634 B / 42,243 pkt。
- **mangle 计数**：**+42,662 pkt / +63,305,389 B**（`tree/mangle_after.txt`；
  followup 总计 63,347,594 B / 43,098 pkt）→ **mark 路径工作**。
- **imq/HTB**：dmesg `imq: netfilter redirect hooks registered (4)`、`htb: WP11 init
  version=3`；tree add 后 imq 24/24 flags=0x81（UP）。→ **钩子/设备/HTB 路径建立**。
- **tree 计数**：`bytes=0 packets=0 dropped=0 rate=0`（8 s 采样全部为 0，
  `tree/tree_final_stats.txt`、`tree_samples.json`）。→ **未入队**。
- **fast-path 排除**：`/ip settings print` 显示 `allow-fast-path: yes` 但
  `ipv4-fast-path-packets: 0`；mangle 已计数，说明本流量未被 fast-path 整体绕过。
- **断点判定**：`fw-classifier/tree` 层——mark 已设置，但 C3 的
  `fw_lockless_classify(skb,NULL,&res)` → 全局 `fw_default_head` 未把该标记包
  命中并入 tree qdisc。源码路径：`id=(skb->mark>>12)&0xfff`，
  `head = arg ? arg : &fw_default_head`（`$W/cls_fw/cls_fw.c:166-188`）。
  候选根因：
  1. C3 已知残留 **P-03/U3**：官方 net 若以 handle=0 下发、被旧兼容路径改写为
     classid，会出现 12-bit mark id 与 filter id 不一致 → lockless 查表零命中；
  2. queue tree 的 fw filter 未发布到全局 `fw_default_head`（qdisc/block 归属问题）；
  3. 本波为 LOCAL_IN 本地投递，queue tree 的 fw 分类可能只在 POST_ROUTING/
     forward 语义下生效（需转发或上行打流才能区分）。
- 按任务书要求：**已捕获证据、报告断点层，未在板上继续迭代修复**。
  第一轮与第二轮同型测试结果一致，原始文件分别保留为 `tree/result.json` 与
  `tree/first_run_result.json`。

## 7. queue type / interface / monitor（A1 spot）

- `/queue type print`：10 个类型（default、ethernet-default、wireless-default、
  synchronous-default、hotspot-default、pcq-upload-default、pcq-download-default、
  only-hardware-queue、multi-queue-ethernet-default、default-small）。
- `/queue interface print`：ether2/ether3/lan2/lan3/lan4/pon1=`only-hardware-queue`；
  lo=`no-queue`。
- **queue-type 用例**：`queue-type=default-small` 被 CLI 拒绝
  （`bad parameter queue-type`）；实际接受形态为 **`queue=default-small/default-small`**；
  添加后 detail 验证、再删除成功。证据 `queue_type/qtype_detail.txt`、`result.json`。
- **monitor**：`/queue monitor once [find ...]` → `expected end of command`；
  `/queue monitor once <name>` → `bad parameter`；本镜像不支持 once 形态（记为负证据）。
  证据 `queue_type/monitor_once_find.txt`、`monitor_once_name.txt`。

## 8. A6 回归与清理

- 删除全部 `tc-wp12e` 对象（simple queue、tree、mangle、测试地址）；peer 侧执行
  board3 同型清理（`/32` 路由/neigh 删除，实际不存在；`ip route/neigh show` 落盘）。
- `/queue simple print` 空；`/queue tree print` 空；`/ip firewall mangle print stats` 空。
- `/ip address print` 与预测试 **逐字一致**（仅 `10.0.2.15/24 comment=lab` 无效项）。
- `/export terse` 对 WP11d 基线 **0/0**，对本 boot 开机基线 **0/0**。
- `write-sect-since-reboot=0`、`write-sect-total=0`；uptime 1h22m46s（未重启）。
- dmesg 0 新 Oops/BUG/panic；唯一 Call trace 为既有 packet_hook `dev_add_pack`
  WARNING（与 Boot #3 基线一致）。
- 管理面 lab→192.168.50.136 ping 3/3。
- 证据 `cleanup/`、`final/`；cleanup result.json 全部 check=true。

## 9. A1–A7 推进表（本波更新）

判定标准来源：`realdevice_merge/VENDOR_ENGINE_PORT_PLAN.md` §1.2。

| 编号 | 判定项 | Boot #3 | WP-E（同 boot） | 说明 / 证据 |
|---|---|---|---|---|
| A1 | 配置路径 | PARTIAL（SIMPLE） | **PARTIAL+** | SIMPLE/TREE/TYPE 三类首次下发均成功；`queue-type` 属性名被拒、pair 形态接受；MONITOR once 不支持。`shaped_*/`、`tree/`、`queue_type/` |
| A2 | 规则下发等价 | PARTIAL | **PARTIAL** | simple queue 的 linear filter/HTB class 与官方形态一致；tree 的 fw filter 无 tc 文本，且数据面零命中（见 C3）。`shaped_*/dmesg_after_add.txt`、`tree/` |
| A3 | 重定向生效 | PASS（早期） | **PASS** | 1M/10M/100M 三档 queue 计数与丢弃随真实流量同向变化；hooks 注册/注销成对出现。`control_*/`、`shaped_*/`、`tree/dmesg_*` |
| A4 | 真实限速曲线 | PARTIAL（10M） | **PARTIAL+** | UDP 下行 1M/10M/100M 全部贴合 max-limit（1.047/10.228/101.963 Mbps，丢弃 98.96/89.89/66.40%）；TCP=E；上行=E（仅低 rate 样本）。`analysis.json` |
| A5 | 计数与复位 | PARTIAL | **PASS** | `reset-counters-all` 清零 0/0/0，5 包 ping 后回升 1,936/828。`reset/` |
| A6 | 稳定性与回归 | PASS | **PASS** | 0 新 Oops/BUG/panic；export 对 WP11d 与 boot 基线均 0/0；write-sect 0/0；未重启；管理 ping 3/3。`cleanup/`、`final/` |
| A7 | 官方对齐 | PARTIAL | **PARTIAL** | HTB class/ceil 1M/10M/100M 与 max-limit 精确对齐（125000/1250000/12500000 B/s）；tree fw 分类器负结果、tc 缺失，NET 逐条比对未做。`shaped_*/dmesg_after_add.txt`、`tree/` |

**总判定**：WP-E 完成 A4 下行全档位 + A5；A4 TCP/上行仍 E；C3 queue tree 为负结果，
是下一 boot 的首要诊断项。

## 10. 环境限制（实测）

1. **无 `tc`**：`command -v tc` 为空；无法给出 `tc -s qdisc/class/filter` 文本，
   imq 设备号仍按 WP11 trace（target=lan3→imq8）推断。
2. **无 TCP server/generator**：板侧无 iperf/btest server；peer 仅 iperf2 客户端；
   TCP 无法产生有效吞吐。
3. **无可用高 rate 上行生成器**：`bandwidth-test` 无 server；traffic-generator
   需持久 template/stream（本波未验证其是否能穿过队列）。
4. **ping as-value 缺陷**：本 compat 镜像返回 `action timed out`。
5. **queue monitor once 不支持**：两种语法均被拒。
6. **queue 计数更新粒度 ~1.5 s**：逐步斜率 aliasing；本报告以 5 s 通过率 + OLS 为准。
7. **tree 测试方向**：peer→board 为 LOCAL_IN；queue tree 的 fw 分类在
   LOCAL_IN/forward/POST_ROUTING 的语义差异尚未区分。

## 11. 遗留与下一 boot 建议

1. **C3 诊断（最高优先）**：下一镜像加 `tc`，对 imq 设备执行
   `tc -s filter show dev imqN`，核对 tcm_handle 与 12-bit mark key
   `(skb->mark>>12)&0xfff`（P-03/U3）；用 kprobe/调试打印确认
   `q->lockless_classify_arg == &fw_default_head`；并用“转发流量（chain=forward，
   目的在板后）”或“上行 mark（output/postrouting）”做对照，区分 LOCAL_IN 语义。
   可加 `allow-fast-path=no` 对照（B4 先例），但本波 `ipv4-fast-path-packets=0`
   已提示 fast-path 不是 mark 路径的原因。
2. **TCP A4**：在板侧加 iperf3 server（或 btest server/client 成对），peer 侧加
   iperf3/btest 客户端；或用板侧 HTTP fetch 从 peer httpd 下载到 `/ram`（TCP 下行，
   需 write-sect guard）。
3. **上行 A4**：用 traffic-generator 的 packet-template+stream 做短时 10M/20M 打流，
   验证 queue 计数与 peer RX；或增加板后第二主机做转发流量。
4. **工具补齐**：`tc`（busybox applet 或静态 iproute2）、可选 iperf3/btest；
   `queue monitor once` 的替代（交互式 `/queue monitor` 经串口）。
5. **采样**：保持 5 s 通过率 + OLS；若需更细斜率，使用 `print stats` 的 `once`
   或缩短 blast 后立即 final 读取，避免计数器更新粒度 aliasing。

## 12. 证据索引（`board4/`）

| 目录/文件 | 内容 |
|---|---|
| `preflight/` | 本 boot 官方 CLI 基线、boot export、peer survey、dmesg/modules/imq、write-sect |
| `00_preflight/` | 早期只读 dbgsh 调查（mounts/df/modules/imq flags/tc probe） |
| `topology/` | 地址建立、双向 ping 3/3、首包瞬态负证据 |
| `control_1M/`、`control_10M/`、`control_100M/` | 三档无队列对照（lan3 RX、datagram 数） |
| `shaped_1M/`、`shaped_10M/`、`shaped_100M/` | 三档限速采样（samples/final_stats/peer iperf/dmesg/HTB） |
| `reset/` | reset-counters-all 前后与 regrow 原始打印 |
| `tcp/` | TCP 连接被拒负证据 |
| `upload/` | 生成器 survey、as-value 负证据、5000×ping 完整输出与 peer RX |
| `tree/` | mangle/tree、mangle 计数、tree 零计数、dmesg hooks/HTB、imq flags、fast-path 设置；first_run_* 保留首轮 |
| `queue_type/` | queue type/interface、pair 形态接受、monitor 不支持 |
| `cleanup/` | 对象删除、peer 清理、export diff 0/0、write-sect 0/0、管理 ping |
| `final/` | 终态 resource/export/dmesg/modules/imq flags |
| `analysis.json` | 由原始文件派生的本报告汇总表 |
| `state.json` | 各 phase 状态与数值 |
| `tools/wp12e_cli.py` | 本波 runner（凭据仅来自环境，不落盘） |
| `SHA256SUMS.board4` | 本波全部证据文件校验和（`sha256sum -c` 通过） |

- 报告自身 sha256 与 SHA256SUMS 见 ledger 的 WP-E 段。
- Boot #3 主 agent 验收记录（含两处引用勘误）已按任务要求追加到
  `BOARD_BOOT_LEDGER.md`。
