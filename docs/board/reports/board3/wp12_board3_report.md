# WP12b Boot #3 板上报告（F-1 闭环 + 计数/限速首批证据）

- 日期：2026-11-30（UTC）
- 板卡：Nokia XG-040G-MD（Airoha EN7581），管理口 lan4=192.168.50.136/24
- 镜像：`/srv/tftp/xg-md/xg-md-fwdfast-p0-wp12b.itb`
  - sha256 `9aa6a8aada7547a53f39c604d8208c80d0d5f508cefb3d7eccf2ba80dc78a66e`
  - kernel `1b500f3c…` / fdt `61c47d1d…` @0x8f800000 / ramdisk `b0825acb…`
- bootargs：`/home/free/real/wp11/wp12a_bootargs_dbg.txt`
  - sha256 `3844e316d668ecfc529deea49ec03c57fac96dee17c34415e7a4ba5e85045f8d`
  - 唯一 delta：ros.insmod 中 cls_linear 已插入
- 预算：本次 Boot #3 消耗 1 次 → 账面 **3/12–18**（剩余 9 次）
- 单飞：`.lock` flock 获取成功；console/relay 无他人占用；relay `C0 01` 身份验证返回
  `C1 00 00 00 00 01 00 00 00 00 00 00 00`（全部释放，板卡上电）
- 结论：**Boot #3 PASS**。内核 #134 正常启动，18/18 模块装载，imq0..23 建立，
  官方 CLI 可登录，管理面 3/3。**F-1 内核级闭环**；A3 计数信号成立；
  A4 首批 10M UDP 令牌桶证据成立（后续 WP-E 全档位）。

## 1. A1–A7 判定（本 boot 覆盖项）

判定标准来源：`realdevice_merge/VENDOR_ENGINE_PORT_PLAN.md` §1.2。

| 编号 | 判定项 | 本 boot 结果 | 说明 / 证据 |
|---|---|---|---|
| A1 | 配置路径 | **PARTIAL（SIMPLE PASS）** | `/queue simple add name=tc-qos1 target=lan3 max-limit=10M/10M comment=tc-wp12b3` 首次动作即成功（无需手工 insmod/up），板不重启。TREE/TYPE/INTERFACE/MONITOR 未测。证据 `board3/03_cli_queue_add/`、`board3/queue/` |
| A2 | 规则下发等价 | **PARTIAL** | 内核接受 linear filter（`linear … new cache rule_count:0 hash_size:32`）；classid/parent 与官方一致（10002/10003 parent 10000 = TC 1:2/1:3）。imq 设备号无法用 tc 直接观测（镜像无 tc），按 WP11 trace target=lan3→imq8；NET 消息逐条比对未做。证据 `board3/f1/dmesg_f1.txt` |
| A3 | 重定向生效 | **PASS（早期）** | `imq: netfilter redirect hooks registered (4)`；双向 ping 时 `/queue` bytes/packets 同向增长；100M 过载时 dropped 增长、包进入 HTB 类。证据 `board3/f1/`、`board3/probe/`、`board3/shaped/final_stats.txt` |
| A4 | 真实限速曲线 | **PARTIAL（10M/UDP/下行信号成立）** | 无队列对照 lan3 RX +64,030,682 B/42,242 pkt（≈102M）；有队列同流量下 queue 仅通过 6,451,096 B/4,473 pkt、dropped 37,968 pkt（≈89%），rate 峰值 9.1Mbps，计数斜率 10.0Mbps。仅测 10M 档、UDP、peer→board；1M/100M、TCP、反向上行未测。证据 `board3/control/`、`board3/shaped/` |
| A5 | 计数与复位 | **PARTIAL** | bytes/packets/rate/dropped 随真实流量同向变化；queued 在采样点均为 0；`reset-counters` 清零后重新增长未测（本 boot 未做该配置动作）。证据 `board3/shaped/samples.json`、`final_stats.txt` |
| A6 | 稳定性与回归 | **PASS（本 boot 范围）** | 0 新 Oops/BUG/panic（唯一 Call trace 为既有 packet_hook `dev_add_pack` WARNING，与 WP11d 基线一致）；write-sect-since-reboot=0、write-sect-total=0；`/export terse` 对 WP11d 基线 **0 增 0 删**；IT-BR/IT-FW 邻域 spot 未在本 boot 执行。证据串口日志 + `board3/cleanup/` |
| A7 | 官方对齐 | **PARTIAL** | 模块加载顺序与 bootargs 一致；imq 类型顺序/24 设备、linear filter、HTB class handle/parent 与官方 net 下发形态一致；钩子优先级 `0x7ffffffe` 与统计字段逐项比对未做。证据 `board3/f1/`、`board3/01_boot/boot_verification.txt` |

## 2. Boot 过程与串口证据

- 驱动：prompt=0 → 断电 30 s → 上电 → prompt2=1 → setenv → TFTP
  `Bytes transferred = 123101547 (756616b)` → `bootm 0x88000000` → drain 300 s。
- 时间：2026-11-30 07:39:20 → 07:45:39 UTC（driver marker 时间轴：bootm 于 t=77 s）。
- 串口日志：`/home/free/real/wp11/wp12-boot3.log`（65,103 B，
  sha256 `b19c90f57672c54f5126e332d0b6c58c479c86fe2ea3672da626ba6431c8e5e3`）；
  副本 `board3/01_boot/wp12-boot3.log`，marker 同步保存。
- 关键 token：
  - `Starting kernel ...` ×1
  - `Linux version 6.18.60 … #134 SMP Mon Nov 30 05:54:43 UTC 2026` ×1
  - `imq: 24 devices imq0..imq23, hooks=on, self-retained` ×1
- **`Login:` 在串口日志中缺失（0 次）**。核对 WP11d 基线
  `wp12-rollback1.log` 同样为 0 次，属于该调试镜像/loader 的既有行为；
  管理面 TCP/22 可用且官方 CLI 登录成功（smoke/f1 transcript），
  故以“CLI 登录成功 + 管理 ping 3/3”作为等效判据。此偏差已如实保留。
- insmod：18 个 ros.insmod 模块全部 Live（`/proc/modules` 权威）：
  packet_hook, phy_helper, switch, air_en8811h, en7581_fp, xt_misc,
  cls_linear, cls_fw, ebtables, ebtable_filter, ebtable_nat,
  portinfo（注册名 `portinfo_eth5`）, ipip, sit, ip6_tunnel, ip6_gre,
  sch_htb, imq。串口 loader 行与 printk 交错导致部分 `compat:` 前缀被覆盖，
  但无任何 insmod 失败/Unknown symbol。
- write-sect：开机后与收尾复核均为 `write-sect-since-reboot: 0`、
  `write-sect-total: 0`。

## 3. F-1 闭环判定：CLOSED（内核级）

一次 `/queue simple add name=tc-qos1 target=lan3 max-limit=10M/10M
comment=tc-wp12b3` 成功（串口 guard 全程无重启），dmesg 依次出现：

```
imq: netfilter redirect hooks registered (4)
htb: WP11 init version=3 r2q=10 defcls=0 direct_qlen=50
htb: WP11 class 10000 parent 10000 rate=4294967295 ceil=4294967295 …
htb: WP11 class 10002 parent 10000 rate=32 ceil=1250000 … prio=7
linear 000000007e9b407e: new cache rule_count:0 hash_size:32
htb: WP11 class 10003 parent 10000 rate=32 ceil=1250000 … prio=7
```

- class handle `0x10002`/`0x10003` = **TC 1:2 / 1:3**，parent `0x10000` = 1:0；
  `ceil=1,250,000 B/s` = **10 Mbit/s**，与 max-limit=10M/10M 吻合。
- linear filter 被内核接受并建立 cache。
- 4 个 imq NF 重定向钩子注册；queue 删除后 dmesg 出现
  `imq: netfilter redirect hooks unregistered`（钩子生命周期与 queue 绑定）。
- imq0..23 共 24 设备；queue 存在时全部 flags=0x81（IFF_UP），
  flags 本身不能唯一标识映射设备；按 WP11 trace（ifindex 49=imq8，
  type*n+num，n=8）记 **imq8**。
- **工具缺口**：本 compat 镜像没有 `tc` 二进制（`command -v tc` 为空，
  busybox applet 列表无 tc），因此无法给出 `tc -s qdisc/class/filter`
  文本。F-1 判定以 dmesg 内核 handle + filter cache + 钩子 + queue stats 为准，
  原始证据见 `board3/f1/dmesg_f1.txt`、`board3/f1/tc_probe.txt`、
  `board3/queue/imq_scan.json`（all scan 返回 `tc: not found`）。
- `/queue simple print stats` 证据：queue 对象存在且含
  bytes/packets/rate/queued/dropped 字段。

## 4. 计数探针（A3/A5）

对象：tc-qos1（target=lan3，max-limit=10M/10M），方向定义按 peer 侧：
board→peer 为上传探测，peer→board 为下载探测。

| 探测 | queue bytes 增量 [pair1, pair2] | packets 增量 [pair1, pair2] | 备注 |
|---|---|---|---|
| board→peer ping ×5 | [608, 280] | [6, 5] | 含少量背景流量 |
| peer→board ping ×5 | [2264, 828] | [11, 7] | 对端 5/5 收到 |

结论：**A3 信号成立**，双向均有计数增长；两 pair 的严格上/下方向语义
受背景 ARP/ND 影响，未在本 boot 强判。

## 5. 限速首批证据（A4，10M/UDP）

拓扑（沿用 B0 模式，不自创）：peer OpenWrt eth4=`192.168.70.2/24`
直连板卡 lan3；板卡 lan3 初始无 L3 地址，经官方 CLI 补
`192.168.70.1/24 interface=lan3 comment=tc-wp12b3-test`（收尾已删除），
板→peer ping 3/3。任务书中 peer=`192.168.50.190` 已不适用：实测服务器
ping .190 100% 丢失，peer br-lan=192.168.50.50 为 NO-CARRIER。

peer 的 iperf 为 iperf2，`-b 0` 存在 delay 溢出缺陷（仅发 11 包、
显示 15.4Gbits/s 假值），故按 B0 既有形态改用固定 **`-b 100M -t 5 -u`**；
带宽数值以 **对端发送 datagram 数 + 板卡 lan3 官方计数器 + queue stats**
为准（iperf 自身带宽字段有溢出，不采用）。

| 项目 | 无队列对照（queue 添加前手工 100M + 清理后正式复测，均 100M） | 10M 队列（tc-qos1 生效） |
|---|---|---|
| peer 发送 | 42,735 datagrams @100M | 42,735 datagrams @100M |
| 板卡 lan3 RX | +64,030,682 B / 42,242 pkt（≈102M） | +64,029,294 B / 42,243 pkt（≈102M） |
| queue 通过 | 无 queue | 6,451,096 B / 4,473 pkt（pair1） |
| queue 丢弃 | 无 queue | **37,968 pkt（pair1）** |
| queue rate 字段 | 无 queue | 峰值 **9.1Mbps** / 405.5kbps |
| 计数斜率 | — | ~1.51 MB / 1.21 s ≈ **10.0 Mbps** |

令牌桶判定：offered ≈100M，仅 ~10M 通过、~89% 丢弃
（37,968/(37,968+4,473)=89.5%），吞吐贴合 max-limit=10M；无队列时
同流量 100% 到达板卡。**A4 早期信号成立**。

## 6. P-04 观测（rate 挂载点，只记录不判定）

- 10M 限制落在 **HTB 类 1:2/1:3**（内核 handle 10002/10003，parent 10000）
  的 **ceil=1,250,000 B/s**，不是 TC_H_ROOT 的根 rate。
- 根类 10000 的 rate/ceil=4294967295（不限制），子类 prio=7。
- 因镜像无 tc，无法观测是否存在挂在类下的子 qdisc；本 boot 只能记录
  dmesg 原始参数（`board3/f1/dmesg_f1.txt`）。

## 7. 清理与回归（A6）

- 删除 tc-qos1；`/queue simple print` 为空。
- 删除测试地址 `192.168.70.1/24`；`/ip address print` 仅剩基线无效项
  `10.0.2.15/24`。
- peer 侧临时 `/32` 路由与静态 neigh 已删除；peer 配置恢复。
- `/export terse` 对 WP11d 基线：**added 0 / removed 0**；
  对本 boot 开机基线同样 0/0。
- `write-sect-since-reboot=0`、`write-sect-total=0`。
- 最终管理 ping 3/3；板卡 uptime 36m25s 未重启；console/relay/peer 串口
  均无遗留占用；板卡**保持 WP12b 运行**。

## 8. 遗留与限制

1. **镜像无 tc**：A2/A4 的 `tc -s qdisc/class/filter` 证据形态无法满足，
   需在后续镜像加入 tc（busybox applet 或静态 iproute2）。
2. A4 仅覆盖 10M/UDP/peer→board；1M/100M、TCP、board→peer 上行未测。
3. A5 的 `reset-counters` 清零后复增长未测。
4. peer 的 iperf2 `-b 0` 有整数溢出缺陷；后续固定档位或改用 iperf3。
5. 任务书 peer 地址 `192.168.50.190` 与实际不符；现网 peer eth4=
   `192.168.70.2/24`，板卡 lan3 测试地址按 B0 模式临时补齐。
6. 串口无 `Login:` 与 WP11d 基线相同；以官方 CLI 登录成功为等效判据。
7. A2/A7 的 NET 消息逐条比对、钩子优先级 `0x7ffffffe`、imq 设备号直接
   观测（tc 缺失）仍待 WP-E。

## 9. 下一步建议（A4 有信号 → WP-E）

- **WP-E1（工具）**：下一镜像加 tc；复跑 imq8 的
  `tc -s qdisc/class/filter`，补齐 A2/A4 文本证据，并确认 imq 设备号。
- **WP-E2（全档位曲线）**：1M/10M/100M × TCP/UDP × 上/下行，
  每档同 boot 无队列对照，≥5 采样点，记录对端 RX/TX 与 queue
  bytes/packets/queued/dropped/rate。
- **WP-E3（计数复位）**：`/queue simple reset-counters` 前后快照，
  验证清零后随流量重新增长（A5）。
- **WP-E4（官方对齐）**：钩子优先级 0x7ffffffe、imq 类型顺序、
  NET 消息（TCA_RATE/TCA_STATS）逐项比对（A2/A7）。
- **WP-E5（A1 其余队列类型）**：queue tree/type/interface/monitor
  首次动作成功性。
- 预算余量 9 次（12–18 中已用 3）。

## 10. 证据索引（`board3/`）

| 目录/文件 | 内容 |
|---|---|
| `00_preflight/preflight.txt` | 锁、镜像/bootargs 哈希、串口占用、relay C0 01 |
| `01_boot/` | 串口全量日志 + marker + driver log + boot_verification.txt |
| `smoke/` | 官方 CLI resource/export/interface、dbgsh dmesg/modules/imq |
| `topology/` | peer 实网地址、板卡 lan3 测试地址建立与 ping |
| `control/` | 无队列 100M UDP 对照（lan3 RX 计数） |
| `queue/` | queue add + 串口 guard + tc 缺失负证据 + dmesg_after_queue |
| `f1/` | dmesg 内核 class/filter/hooks、queue detail/stats、tc_probe |
| `probe/` | 5+5 ping 双向 queue 计数增量 |
| `shaped/` | 100M→10M 采样时间序列、final_stats（dropped=37,968） |
| `cleanup/` | queue/地址删除、peer 清理、export diff 0/0、write-sect 0/0 |
| `final_state/` | 最终 ping/锁/串口、uname/dmesg、官方 CLI 终态 |
| `tools/wp12b3_cli.py` | 本次证据采集 runner（无凭据落盘） |
