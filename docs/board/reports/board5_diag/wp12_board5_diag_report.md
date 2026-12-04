# WP12 Board5 诊断报告 — cls_fw 队列树 / 只读 Netlink 探针 / 流量对照

- 日期：2026-11-30（UTC 10:07–10:35）
- 板卡：Nokia XG-040G-MD（Airoha EN7581），管理口 192.168.50.136
- 运行实例：**Boot #3 WP12b，Linux 6.18.60 #134，RouterOS 7.26beta7**（未重启）
- 单飞锁：`/home/free/xg-040g-md/fwdfast_rea/work/cli_test_726/.lock`，每阶段由 `b5_run.sh`
  以 fd 9 flock 持有，结束自动释放；全程 `LOCK_FREE_AFTER_RUN`
- Boot 预算：**3/12–18 不变**；未触碰串口/relay/U-Boot，未写 flash（write-sect 0/0）
- 凭据：仅从进程环境注入（stdin→环境变量），未落盘、未出现在日志/报告中

## 0. 结论摘要

1. **板卡仍是 Boot #3 的 WP12b `#134` 实例**（起始 uptime 2h31m22s，结束 2h54m36s，
   dmesg 连续，无重启）。19 个模块行全部 Live（含 cls_fw/cls_linear/sch_htb/imq/
   packet_hook），write-sect-since-reboot=0、write-sect-total=0。
2. 通过官方 CLI 成功创建 1 个临时地址、4 条 mangle、3 个 queue tree；内核侧对象完整：
   - `parent=lan3`（tree-lan3）→ **eth3 根 qdisc htb 2:0**，class 2:3，pfifo 3:0，
     `fw` filter（tcm_handle 0:4 → classid 2:3）；
   - `parent=global`（tree-in, mark=tc-diag-mark）→ **imq2 htb 5:0**，class 5:6，
     pfifo 6:0，`fw` filter（handle 0:3 → classid 5:6）；
   - `parent=global`（tree-out, mark=tc-diag-mark-out）→ **imq3 htb 7:0**，class 7:8，
     pfifo 8:0，`fw` filter（handle 0:4 → classid 7:8）。
   imq qdisc 共享同一张全局 fw 表，因此 imq2/imq3 的 filter dump 都能看到 0:3 与 0:4 两条。
3. `allow-fast-path=no` 下双向各 5 个 ping 均 5/5 成功；但 **三个 queue tree 的 RouterOS
   计数与内核 qdisc/class 计数全部保持 0**（ping 前后、50M UDP blast 前后均如此）。
4. **同 boot 对照：`/queue simple target=lan3 max-limit=10M/10M` 正常限速**。
   同一 50M/3s UDP blast 下 simple 通过 3.89MB、丢弃 9,871 包；内核侧 **imq8 htb 19:0**
   （class 19:1a/19:1b，**cls_linear** filter）计数与 RouterOS 完全对上（drops=9,871）。
   这把故障层精确隔离到 **mark→cls_fw 队列树链路**，而不是 imq/HTB/环境。
5. 探针发现两个异常，需后续 RE/修复关注：
   - 本 compat 镜像的 `/ip firewall mangle print stats` 64 位 bytes 计数器**高 32 位为
     垃圾值**（prerouting 观测为 `0x9a9aa49c_69a5833f`，input 为 `0x38d_ffffffff`），
     只有低 32 位在测试窗口内正确增量（+122,505 B）；input/output/postrouting 三条规则
     在方向匹配的 ping 下计数为 0/未变。**mangle 计数不可作为 mark 生效的可靠证据**。
   - fw 分类器匹配键为 `id=(skb->mark>>12)&0xfff`，本次 filter handle=3/4；若 RouterOS
     mangle 未把 3/4 写入 skb->mark 的 [23:12] 位，或 imq redirect 未选中 imq2/imq3，
     即出现“对象齐全但计数为 0”。
6. 清理：所有 `comment=tc-wp12c-diag` 的 tree/simple/mangle/address 已删除；
   `/export terse` 对基线 **0 增 0 删**；write-sect **0/0**；allow-fast-path 恢复 yes；
   dmesg 无新增 Oops/BUG/panic（仅既有 `dev_add_pack` WARNING + Call trace 两行）；
   `/tmp` 探针二进制与中间文件已删除；锁已释放。

## 1. 现场与单飞

| 项目 | 值 |
|---|---|
| 管理面 | ping 3/3（0.27–0.47 ms） |
| uname | `Linux ax3-lab 6.18.60 #134 SMP Mon Nov 30 05:54:43 UTC 2026 aarch64` |
| cmdline | 含 `ros.ip=192.168.50.136`、`ros.dbgsh=2222`、`ros.insmod=...` 18 模块 |
| 起始 uptime | 2h31m22s（`/system resource print`，10:11Z） |
| 结束 uptime | 2h54m36s（10:35Z），同一实例 |
| write-sect | since-reboot 0 / total 0（起始、清理、最终均 0） |
| allow-fast-path | 起始 yes（fast-path packets=0）；测试 no；结束 yes |
| compat shell | TCP 2222 可连；busybox 1.38.0，有 `base64`（applet）、`gunzip`、`sha256sum`、`iperf3`、`nc`、`tcpdump`；**无独立 tc 二进制** |

单飞：先 `flock -n .lock -c 'ping ...'` 确认锁空闲且板卡可达；随后每个远程阶段由
`tools/b5_run.sh` 以 `exec 9>.lock; flock -w 60 9` 持锁运行，进程退出即释放。

## 2. 只读内核探针（Netlink + iptables）

由于 compat 镜像无 `tc`，本波构建了一个静态、严格只读的 aarch64 工具
`ro_nl_dump`（源码 `tools/ro_nl_dump.c`）：

- 仅发 `RTM_GETLINK/RTM_GETQDISC/RTM_GETTCLASS/RTM_GETTFILTER`（NLM_F_REQUEST|DUMP），
  以及 `getsockopt(IPT_SO_GET_INFO/IPT_SO_GET_ENTRIES)`；**从不发 add/change/delete**；
- 通过 TCP 2222 以 `busybox base64` 分 13 块上传到 `/tmp`，gunzip 后校验
  sha256=`d0e83db6d2abacf272a2fc326dcfa0b55701bf414b817d36c82ba3d7d514abb2`，
  运行后把输出留在 `/tmp/ro_nl_dump_<tag>.out`，取回后立即删除；
- 转储内容：ifindex→name/kind、每设备 qdisc（handle/parent/kind/TCA_OPTIONS 十六进制、
  basic/queue 统计）、每设备 class（handle/parent/kind/统计）、每设备/每 qdisc 的
  filter（handle/parent/prio/proto/kind/options，`fw` 额外解码 TCA_FW_CLASSID/MASK）；
- 只读性：工具只调用查询类 Netlink 与 getsockopt，未改任何内核状态；运行前后 RouterOS
  `/export terse` 与 write-sect 均无变化。

## 3. 基线内核状态（00_baseline，配置前）

- eth0–eth5、lo、switch0、gre0 等为 `noqueue`；imq0..23 存在，其中大部分 `noqueue`。
- **历史残留**（前几波测试遗留，RouterOS 删队列后并不销毁 imq 上的 htb qdisc/根 class）：

| 设备 | qdisc | 残留计数（bytes/packets，drops） |
|---|---|---|
| imq0 | htb 1:0 | 0 / 0 |
| imq1 | htb 3:0 | 0 / 0 |
| imq8 | htb 1:0 | 6,755,028 B / 5,046 pkt，drops 37,968 |
| imq9 | htb 4:0 | 905,444 B / 879 pkt，drops 41,884 |
| imq10 | htb 7:0 | 6,689,484 B / 4,804 pkt，drops 37,970 |
| imq11 | htb a:0 | 2,680 B / 11 pkt |
| imq12 | htb d:0 | 64,019,532 B / 43,056 pkt，drops 84,085 |
| imq13 | htb 10:0 | 14,017,496 B / 10,036 pkt |
| imq14 | htb 13:0 | 14,017,496 B / 10,036 pkt |
| imq15 | htb 16:0 | 328 B / 1 pkt |

- 仅根 class 存在，子 class 与 filter 均已被删除；无 fw filter。
- iptables（compat netns）：`mangle` 6 条、`filter` 4 条、`nat` 5 条，全部是内建链骨架
  （target 名为空的标准 policy，无 match）；即 OpenWrt fw3/fw4 空表，不是 RouterOS 防火墙。
- dmesg 基线 2 行 crash 匹配：既有 `dev_add_pack+0x104 WARNING` 与 `Call trace`（非新故障）。

## 4. 配置与内核对象（01_trees）

官方 CLI 命令全部一次成功、板卡全程存活（每次 add 后 `/system identity print` 正常），
无 CLI 报错。新增 dmesg：

```
[9914.830] imq: netfilter redirect hooks registered (4)
[9914.938] htb: WP11 init version=3 r2q=10 defcls=0 direct_qlen=50
[9914.944] htb: WP11 class 50000 parent 50000 rate=4294967295 ceil=4294967295 ...
[9914.960] htb: WP11 class 50006 parent 50000 rate=32 ceil=1250000 buffer=1562500 ...
[9916.351] htb: WP11 init ...
[9916.357] htb: WP11 class 70000 parent 70000 ...
[9916.373] htb: WP11 class 70008 parent 70000 rate=32 ceil=1250000 ...
[9917.788] htb: WP11 init ...
[9917.794] htb: WP11 class 20000 parent 20000 ...
[9917.810] htb: WP11 class 20003 parent 20000 rate=32 ceil=1250000 ...
```

内核对象与 RouterOS 对象对应（01_trees dump）：

| RouterOS 对象 | 内核设备 | qdisc | class | 叶子 | fw filter（handle→classid） |
|---|---|---|---|---|---|
| tree-in，parent=global，mark=tc-diag-mark | imq2 (if19) | htb 5:0 | 5:6 | pfifo 6:0 | 0:3 → 5:6 |
| tree-out，parent=global，mark=tc-diag-mark-out | imq3 (if20) | htb 7:0 | 7:8 | pfifo 8:0 | 0:4 → 7:8 |
| tree-lan3，parent=lan3，mark=tc-diag-mark-out | eth3 (if10) | htb 2:0（替换 noqueue 1:0） | 2:3 | pfifo 3:0 | 0:4 → 2:3 |

- htb qdisc TCA_OPTIONS 解码：`version=196625 (0x30011)`、`rate2quantum=10`、`defcls=0`、
  `debug=0`；`TCA_HTB_DIRECT_QLEN=50`，与 dmesg 一致。class 参数（rate=32, ceil=1,250,000,
  buffer/cbuffer=1,562,500, prio=7）来自 dmesg；本 vendor class dump 不带 options。
- fw filter TCA_OPTIONS 仅为 `08 00 01 00 <classid LE>`（TCA_FW_CLASSID），无 TCA_FW_MASK。
  handle 0:3/0:4 即 vendor `fw_lockless_classify` 使用的 `id`（`id=(skb->mark>>12)&0xfff`）。
- **共享全局表**：imq2 与 imq3 的 filter dump 都列出 0:3→5:6 和 0:4→7:8 两条；eth3 为非 imq，
  私有 head 只列出自己的 0:4→2:3。这与 C3 `fw_default_head` 全局 imq 表设计一致。
- 每个 qdisc 另有一条 `FILTER handle=0 kind=fw`（无 options/classid，等价 miss），成因待查；
  清理后 imq2 上仍残留这一条。

## 5. allow-fast-path=no 流量测试（02_traffic）

- 拓扑：peer OpenWrt eth4=192.168.70.2/24 ↔ 板卡 lan3=192.168.70.1/24（临时地址）。
- `/ip settings set allow-fast-path=no` → `ipv4-fast-path-active: no`、packets=0；测试后恢复 yes。
- peer→board：`ping -c 5 192.168.70.1` → **5/5**，rtt 0.701–1.971 ms；
- board→peer：`/ping 192.168.70.2 count=5` → **5/5**，rtt 658 µs–1.258 ms。
- RouterOS mangle stats（测试窗口前后）：
  - prerouting：`11 140 397 619 948 651 327` → `...948 773 832`（低 32 位 +122,505 B）；
  - input：`3 908 420 239 359` → 不变；
  - output：0 → 0；postrouting：0 → 0。
- **queue tree 计数（RouterOS）**：tree-in/tree-out/tree-lan3 全部 bytes=0 packets=0 dropped=0。
- **内核侧计数（01_trees vs 02_traffic 逐对象 diff）**：eth3 2:0/2:3/3:0、
  imq2 5:0/5:6/6:0、imq3 7:0/7:8/8:0 **全部 0 变化**；
  qdisc/class 对象集合不变（36 qdisc / 16 class），即 10 个 ping 未在任何 tree qdisc/class 上留下计数。
- 说明：board→peer ping 是 RouterOS 本地生成流量，即便未分类也本应落到 eth3 根 htb 的
  root class（defcls=0）并增加 2:0 计数；实测 0，提示该本地生成路径可能根本不经过
  Linux qdisc（或经 RouterOS 自有发送路径），因此“本地 ping 不计数”不能单独证明 mark 不匹配；
  **真正的判决证据是第 6 节 queue simple 对照**。

### mangle 计数器异常（重要）

本镜像的 mangle stats 64 位 bytes 字段高 32 位为垃圾（疑似未初始化内存）：

- prerouting `0x9a9aa49c_69a5833f`（高字 0x9a9aa49c，低字在测试窗内正确 +122,505）；
- input `0x38d_ffffffff`（低字已饱和为 0xFFFFFFFF，高字 909），测试窗内不变；
- output/postrouting 恒 0。

结论：**不能依据该 mangle stats 判断 mark 是否真正写入 skb**；后续应以内核侧
qdisc/class/filter 或新增 trace 为判据，并单独排查询 mangle 计数器结构初始化问题。

## 6. queue simple 对照（03_simple）

在同一 boot、同一拓扑、同一批 queue tree 仍存在的情况下：

- `/queue simple add name=tc-diag-simple target=lan3 max-limit=10M/10M comment=tc-wp12c-diag`
  一次成功（未与 tree 冲突）。
- peer `iperf -u -c 192.168.70.1 -p 9999 -t 3 -b 50M`：发送 12,767 个 1470B 数据报
  （≈18.8 MB offered；端口无 server，回 ICMP refused，属预期）。
- RouterOS simple stats：bytes=**3,892,150/177,816**、packets=**2,603/310**、
  **dropped=9,871/0**。
- 内核对象：**imq8 htb 19:0**（替换旧 1:0），class **19:1a/19:1b**，pfifo 1a:0/1b:0；
  **filter kind=linear**（父 19:0，classid 19:1a/19:1b）。
- 内核统计：qdisc 19:0 通过 4,071,606 B/2,918 pkt，drops=**9,871**；
  class 19:1b 3,893,790 B/2,608 pkt/drops 9,871；class 19:1a 177,816 B/310 pkt。
  与 RouterOS simple 计数逐项吻合（drops 完全一致）。

**同 boot 结论：imq redirect、HTB 限速、class/叶子、LAN3 数据路径、共享 netns 全部正常；
唯一失败的是 mark→cls_fw 的 queue tree 路径。**

## 7. 清理与回归

- 删除：3 个 queue tree、1 个 queue simple、4 条 mangle、1 个临时地址（全部按 comment 精确 find）；
  删除后 tree/simple/mangle 打印为空、地址无 192.168.70.1。
- `/export terse` 对 Step-1 基线：**added 0 / removed 0**。
- `/system resource print`：write-sect-since-reboot=**0**、write-sect-total=**0**。
- `/ip settings print`：allow-fast-path=**yes**、ipv4-fast-path-active=yes。
- dmesg：无新增 Oops/BUG/panic；仅基线已有的 `dev_add_pack` WARNING + Call trace。
- `/tmp/ro_nl_dump`、`.b64`、`*.out`、`/tmp/b5_persist` 已删除；`ls` 确认 No such file。
- 最终：管理 ping 3/3，uname 仍 `#134`，uptime 2h54m36s（未重启）；锁 `LOCK_FREE_AFTER_RUN`。

### 清理后内核残留（04_after_cleanup）

- **eth3 根 qdisc 已恢复 noqueue**（新 handle 4:0）——`parent=lan3` 的物理接口对象被正确撤销。
- **imq2 5:0、imq3 7:0、imq8 19:0 的 htb qdisc 与根 class 仍保留**（子 class/filter 已删；
  imq8 保留 simple 的 4,080,658 B/2,949 pkt、drops 9,871 统计）。这与基线中已存在的
  “imq qdisc 残留”行为一致，是 RouterOS/fwdfast 删除队列后的既有特性，不是配置残留。
- imq2 上残留 1 条 `FILTER handle=0 kind=fw`（无 classid），与 C3 全局 imq 表生命周期设计相关，待后续确认。
- imq redirect hooks 在清理时再次 unregistered（dmesg t=10338），与清理后无队列一致。

## 8. 发现与解释（边界内）

1. **对象创建/挂接正确**：三个 tree 均生成完整 htb qdisc/class/叶子与 fw filter，
   classid 与 RouterOS 队列参数一致（10M = ceil 1,250,000 B/s，prio 7）。
2. **失败层被隔离到 fw 分类器/标记链路**：同 boot 的 queue simple（cls_linear）在
   50M blast 下限速 3.89MB、丢弃 9,871；tree（cls_fw）在同流量下 0 计数，内核侧亦 0。
3. **vendor cls_fw 匹配键**：`id=(skb->mark>>12)&0xfff` 对 filter handle（本次 3/4）。
   因此 tree 生效的必要条件是：skb->mark 在 imq 入队/分类点携带 3 或 4；
   或 imq redirect 选择到正确 imq 且该 qdisc 的 filter 命中。当前实测均未发生。
4. **mangle 证据不可靠**：64 位 bytes 计数器高字为垃圾；除 prerouting 低字有增量外，
   input/output/postrouting 在方向匹配的 ping 下无有效增量。无法据此确认 mark 已写入 skb。
5. **候选根因**（按优先级，供后续 RE/内核修复验证，不在本波板卡上迭代）：
   - P-1：RouterOS mangle 的 mark 值/位布局与 vendor `(mark>>12)&0xfff` 不一致
     （如 mark 写在私有扩展而非 skb->mark，或 mark id 不在 [23:12]）；
   - P-2：imq redirect 对 `parent=global` 的两个 tree 未选中 imq2/imq3（而 simple 走 imq8），
     或 redirect 发生在 mangle mark 写入之前；
   - P-3：全局 fw 表共享导致 filter/classid 与“实际入队的 imq”错配（lockless 结果里的
     captured qdisc 与入队 qdisc 不同）；
   - P-4：mangle stats 计数器本身的结构/初始化 bug，可能连带 mark 字段错位。

**建议下一步**（不消耗本波 boot）：先用 REA 对齐 7.26 二进制中 mark 写入点与 cls_fw 读取点；
下一轮内核构建加只读 trace（imq enqueue/classify 处打印 skb->mark 与 filter id），用
forward 流量（而非 LOCAL_IN/OUT ping）复测；并修正 mangle 计数器高字问题。

## 9. 证据清单与哈希

证据根：`/home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod/realdevice_merge/staging/wp12/board5_diag/`
（134 个文件，4.9 MB；完整清单见同目录 `SHA256SUMS.board5`）

关键文件：

| 文件 | sha256 |
|---|---|
| tools/ro_nl_dump（静态只读探针） | `d0e83db6d2abacf272a2fc326dcfa0b55701bf414b817d36c82ba3d7d514abb2` |
| tools/ro_nl_dump.gz | `64c21ccd9a766f7003cf10e2b7600972c59eb5c91b16d4b0736f6fe86ef509ef` |
| 03_netlink/00_baseline_dump.txt | 见 SHA256SUMS.board5 |
| 03_netlink/01_trees_dump.txt | 见 SHA256SUMS.board5 |
| 03_netlink/02_traffic_dump.txt | 见 SHA256SUMS.board5 |
| 03_netlink/03_simple_dump.txt | 见 SHA256SUMS.board5 |
| 03_netlink/04_after_cleanup_dump.txt | 见 SHA256SUMS.board5 |

板上运行输出原始哈希（工具运行时自算）：

- 00_baseline.out `be26767133a99bb066c3bf640f9b89898c53c17ff08eee78d1a03bc7525c2967`
- 01_trees.out `d253ed6d703a31e17d88ca126f0b07818cd382c8490ce8b99bc49e6a16a97644`
- 02_traffic.out `99f5ed0119eb1b98fe6caec5466f012b36cc67a2179a27eb48d15f222e8e3db3`
- 03_simple.out `747ff61216c6d7262ed37aaca306db2c3ab96f89080945c6f0b8df2290ee98c0`
- 04_after_cleanup.out `27a7780465a9f7df9ec98de87e1d79a2dd7f70ba28aac2de3f8dc4d6f6c03ee5`

关键 JSON 汇总：

- `01_live_state/step1_summary.json`（现场核验）
- `02_config/step2_summary.json`（配置与 dmesg 统计）
- `04_traffic/step3_summary.json`（fast-path-off ping）
- `04_traffic/step4_summary.json`（queue simple + blast）
- `05_cleanup/step5_summary.json`（清理/回归）
- `06_final/final_check.json`（最终健康检查）

## 10. 约束合规声明

- 未重启、未断电、未触碰 `/dev/ttyUSB0`、`/dev/ttyUSB1`、`/dev/ttyACM1`、relay 或 boot 脚本；
  未消耗 boot 预算；板卡保持 Boot #3 `#134` 运行。
- 所有 RouterOS 配置变更均经官方交互式 CLI（SSH 22，ros_pty helper 模式）；
  compat shell 仅做只读 `/proc`/`/sys`/dmesg 观测、把只读探针放入 `/tmp` 运行并删除；
  未在 compat shell 执行 `ip`/`tc`/`ifconfig` 或任何配置写操作。
- 未写 flash/NAND/U-Boot env；write-sect 全程 0/0；`/export terse` 相对基线 0/0。
- 凭据仅进程内环境派生，未写入磁盘、未打印。
