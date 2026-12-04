# WP12e Boot #6 板上验收报告（Wave 13f）

- 角色：Wave 13f 板卡操作子代理（单飞，R-06）
- 日期：2026-12-01（UTC）
- 板卡：Nokia XG-040G-MD（Airoha EN7581 / AN7581），管理口 lan4 = 192.168.50.136/24
- 服务器：ax3lab（全部访问均带 `ssh -F C:/Users/hwb/.ssh/config ax3lab`）
- 镜像：`/srv/tftp/xg-md/xg-md-fwdfast-p0-wp12e.itb`，125,823,339 B，
  sha256 `9181f559b408355ec7c63178e4acac1b11cd7ae8d2b7079022ef522a936a24b4`
  （kernel #137 `2c019555…`、initrd `517ccef8…`、DTB `61c47d1d…`）
- bootargs：`/home/free/real/wp11/wp12a_bootargs_dbg.txt`，845 B，sha256 `3844e316…`（未变）
- 内核：`Linux 6.18.60 #137 SMP Tue Dec  1 10:39:17 CST 2026`
- 串口：`/home/free/real/wp11/wp12e-boot6.log`，63,682 B，sha256
  `87e5209d272d6247cec62b06b2d7875dc75704bb0d0a3ecbdbb04f19ea45ea49`
  （live：`wp12e-boot6-live.log`，238,822 B，sha256 `00e15f57…`）
- 单飞锁：`$R/work/cli_test_726/.lock`，holder PID 809161（2026-12-01T05:29:17Z 获取）
- Boot 编号：**#6**（RAM-only；S-4 修订后次数不设上限，纪律不降）
- 凭据：仅进程内由 `rosenv.sh` 派生 `SSHPASS`（`ROS_*`），零落盘、零转录

路径缩写：`$S=/home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod/realdevice_merge/staging/wp12`，
证据根 `$S/board11_wp12e/`。

## 0. 结论速览

| 门 | 结果 | 关键数字 |
|---|---|---|
| G0 预检 + 断电恢复 | **PASS** | relay `C0 01`=`c100…`（上电）；25 s 楔死快照 6,501 B：watchdog×6 / restart×3 / isolation×6 / tx_timeout×12 / **0 Oops**；mgmt 5/5 丢包 |
| G1 Boot #6 | **PASS** | 断电 31 s；PHY10 回读 `00a51840`、PMSR=0；TFTP **125,823,339 B**；`Starting kernel`、#137 banner、18/18 模块、imq0..23、tc 7.3.0、WG 模块懒加载；四口 link-ok、mgmt 3/3、board↔peer 3/3（ARP 预热后 5/5）、peer→.112 3/3 |
| G2 S1–S3 单口桥 + 无反射 | **PASS** | S1：MFC 0x44、PCR2=0x40（F1 自排除）、iso group1=0x4、全队列 stopped=0、0 watchdog；S2：paced 1320 帧，br0.rx +1320、**eth2 tx broadcast +0**、eth3 rx broadcast +0、drop 0；S3：br0.tx/eth2.tx/eth3.rx = 1320/1320/1320 |
| G3 S4–S5 flap 安全 | **PASS** | 单 flap + ×3 共 4/4 干净；down MFC 0x40、PMCR 0x58300（mask 0x60FF 全清）、PSC SA_DIS=0x10；up MFC 0x44；每窗口 0 watchdog / 0 restart / 0 Oops、mgmt 3/3、队列无 stopped |
| G4 S6–S7 成员循环 + RSTP | **PASS** | ×2 循环：MFC 0x44↔0x40、iso 位设/清、106 帧桥内投递、无反射；RSTP：CLI rstp → 内核 `stp_state=1`（`/sbin/bridge-stp` 缺失回退 kernel STP），listening→learning；回 none → `stp_state=0`、forwarding；0 Oops/watchdog |
| G5 VTU 后修探针 | **PASS** | 基线仅 VID 0（`VAWD1=0x60ff0003`）；`vlan-filtering=yes` 打印 `TODO: implement en7581_gsw_port_set_vlan_opts`，VTU/PCR/PPBV1 不变；add 100/200 静默且**不编程 VTU**；remove 无残留；×2 无累积；终态仅 VID 0 |
| G6 WireGuard | **genl 闭环 PASS；内核数据面 PASS；路由 ping FAIL** | listen-port 13231 已应用；CLI 私钥设置后公钥与板载 key 一致；peer 到达内核；**Q1 peer0.flags=0x2**；attr9 到达（空 VRF）；handshake 非零、transfer 124→188 / 180→564 B、`ping -I wgN` **3/3 0% loss**；**路由 ping 失败**：net 将 WG 对端路由安装为内核 blackhole（容器→板 0/3、ROS ping status 22） |
| G7 回归 spot | **PASS** | queue simple target=ether3 10M/10M：UDP 100M 下 **10.23 Mbps、丢 38,472**；reset 立即 **0/0**、再生 2,644,974/568 B；`MARK rev=3 size=48`；filter drop 阻断 peer→.113、删除后恢复 3/3 |
| G8 卫生 | **PASS** | write-sect **0/0**；`/export terse` 对 Boot #6 与 WP11d 基线均 **0 增 0 删**；0 新 Oops/BUG/panic、0 watchdog/restart、0 port-audit；F5 打印 19 行（预期诊断）；debugfs 已卸载；mgmt 3/3、TCP 22/2222 |
| G9 清理 + 台账 | **PASS** | 测试对象全清（含孤儿 probe peers 二次清理）；容器 macvlan/临时地址/resolv.conf/peer 路由还原；串口 logger 停止并落盘；台账 Boot #6 行 + 备注；锁释放后 `LOCK_FREE`；实例保持运行 |

## 1. Boot #6 与楔死恢复

### 1.1 上电前现场（G0，只读）

- Boot #5（wp12d/#136）实例处于 board10 记录的楔死环：25.2 s 串口快照 6,501 B，
  `NETDEV WATCHDOG`×6、`switch0: restart_task`×3、`set isolation`×6、`tx timeout`×12、
  `phy link up`×11、**0 Oops/BUG/panic/Call trace**；内核存活。
- 管理面：首轮 3 ping 中曾见 1 次响应（flap 环瞬态，如实记录），复核 5/5 丢包、TCP 22/2222 超时。
- 通道身份：LXD `xgser` 映射 `console /dev/ttyACM1 ← host /dev/ttyUSB0`、
  `relay /dev/ttyUSB0 ← host /dev/ttyUSB1`、`peer /dev/ttyUSB2`；relay `C0 01` 13 B
  `c1000000000100000000000000`（全部释放=上电）。行为级验证：断电窗口 console 静默、
  上电后出现 U-Boot/Linux 输出。

### 1.2 上电与 U-Boot

- 驱动：`wp13d_boot5.pl`（sha256 `ea9032ba…`）以环境变量切至 wp12e；05:34:30Z 开始。
  t=1s `D0 01` 断电并保持 **31 s**；t=32s `D0 00` 上电；t=37s `AN758X>`。
- PHY10 环路处理：`mw.l 0x1fb5f01c 0x80a51840` → 回读 `00a51840`；`md.l 0x1fb5b208 1`
  → `00000000`（port2 link-down）。RAM-only setenv（无 saveenv），TFTP t=66s
  `Bytes transferred = 125823339`，`bootm 0x88000000`，drain 300 s 至 05:40:36Z。
  一次干净上电完成，未再次断电。
- 串口判据：`Starting kernel`×1；banner
  `Linux version 6.18.60 (free@ubuntu) … #137 SMP Tue Dec  1 10:39:17 CST 2026`；
  `imq: 24 devices imq0..imq23`；`en7581_fp ready: switch0 id=51 variant=39 ports=3
  CPU port GSW6 -> GDM1`；GSW id `CREV[0x7ffc]=0x75300000`；0 Unknown symbol/insmod 失败/
  panic/Oops/BUG。18/18 模块 Live；`tc utility, iproute2-7.3.0, libbpf 1.8.0`；
  WireGuard 模块懒加载（首次 CLI 使用时加载）。
- 管理面：ping 3/3，TCP 22/2222 up；四口 ether3/lan2/lan3/lan4 link-ok；
  board↔peer 首包 ARP 预热后 3/3 与 5/5（0% loss）；peer→ax3lab .112 3/3（TTL=63）。
- debugfs：`mount -t debugfs -o ro debugfs /sys/kernel/debug`，`en7581_gsw/{matrix,vtu,atu}`
  只读可读；收尾已卸载。kprobe/tracefs：**#137 不可用**（记录于
  `10_boot_verify/kprobe_availability.txt`，配置级 `CONFIG_KPROBES/FTRACE/PERF_EVENTS` 未置）。

## 2. 分门证据

### 2.1 G2 / S1–S3（F1 反射修复的直接验收）

- S1：br-test 仅 lan2、`protocol-mode=none`、`vlan-filtering=no`；静置 8 s：
  MFC BC/UNM/UNU=0x44；PCR2=0x00400000（matrix 0x40，F1 自排除，单成员=CPU-only）；
  PCR3/4=0x40；iso group1=0x4（lan2 位）；PSC port2=0x000fff00（加入桥后 SA_DIS 清）；
  全队列 `stopped:0`；0 watchdog/restart（dmesg+串口）。
- S2：paced 入向 10×150 帧（0.15 s/批，文件喂入 nc、杀进程定时）：
  br0.rx +1320；eth2 rx broadcast +1320；**eth2 tx broadcast +0**；eth3 rx broadcast +0；
  drop 0。对照 Boot #5/board10 的 +1556 反射，F1 已消除入向泛洪回灌。
- S3：paced 出向 10×150：br0.tx=eth2.tx=eth3.rx=1320，drop 0，矩阵稳定。
- 证据：`20_s1_s3/`（S1）、`20b_s2_s3/`（S2/S3；首个 p20 运行的 paced 生成器因
  非交互 shell 后台 stdin=/dev/null 未发帧，失败样本保留在 `20_s1_s3/`）。

### 2.2 G3 / S4–S5（P0 楔死回归）

- 单 flap 与 ×3（间隔 ≥15 s）共 4/4 通过，每次判据一致：

| 状态 | MFC BC | PCR2 matrix | PMCR | PSC | 链路 | 15 s 窗口 |
|---|---|---|---|---|---|---|
| down（≥2 s） | 0x40 | 0x40 | 0x00058300（mask 0x60FF 全清） | 0x000fff10（SA_DIS=1） | lan2/lan3 no-link | 0 watchdog / 0 restart / 0 Oops |
| up（≥2 s） | 0x44 | 0x40（F1） | 0x0005e30b | 0x000fff00 | lan2/lan3 link-ok | mgmt 3/3、队列无 stopped |

- 串口窗口均为 `NETDEV_WATCHDOG=0、restart_task=0、tx_timeout=0、oops=0`，仅正常
  `set isolation` 2–4 次。F2（TX 队列启动）+F3（ndo_tx_timeout）奏效，未再出现
  `restart_task` 环。
- 证据：`30_s4_s5/`（59/59 检查通过）。

### 2.3 G4 / S6–S7（成员循环 + RSTP 安全切换）

- S6 ×2：离桥 → MFC 0x40、PCR2 0x40、iso group1 清 0；120 帧入向无桥内投递
  （br0.rx +0）、无反射（eth2 tx +0）、线缆 rx +106；加回 → MFC 0x44、iso=0x4、
  br0.rx +106、无反射。无 watchdog/Oops。
- S7：单口桥（仅 lan2）`protocol-mode=rstp`：CLI 生效，内核 `stp_state=1`——这是
  上游 `br_stp_start()` 尝试 `/sbin/bridge-stp`（`BR_STP_PROG`）失败后的
  `BR_KERNEL_STP` 回退（`net/bridge/br_stp_if.c`），端口 3–15 s listening、
  20–30 s learning；回 `protocol-mode=none` → `stp_state=0`、5 s 内 forwarding。
  全程 0 Oops/watchdog，矩阵/队列不变。主线上 `stp_state=2` 表示用户态 RSTP，
  本环境无该 helper，回退语义正常且更保守（不转发=无环路风险）。
- 证据：`40_s6_s7/`、`40b_s7_interpret/`（buggy 解析首跑保留于
  `40b_s7_interpret_run1_parsebug/`）。

### 2.4 G5 / VTU 后修（F5 对齐官方 alder 语义）

| 动作 | VTU（VID 列表） | dmesg 新打印 |
|---|---|---|
| baseline（lan2 已入桥，vlan-filtering=no） | [0]，`VAWD1=0x60ff0003`、members 0xff | — |
| `vlan-filtering=yes` | [0]（不变），PCR/PPBV1 不变 | `TODO: implement en7581_gsw_port_set_vlan_opts` @1490.286652 |
| add 100 tagged / add 200 tagged | [0]（无 VID100/200） | 无（静默返回） |
| remove 200/100 | [0]，无残留 | — |
| add/remove ×2 | 每步均 [0]，无累积 | — |
| `vlan-filtering=no` | [0] | 同 TODO ×2 @1500.101677/1500.334091 |
| 终态 teardown | [0]，仅 VID0 完整 | — |

- 结论：非 PVID 的 `bridge vlan add` 不再写 VTU，`bridge vlan remove` 不再留 CPU-only
  0x40 残留；**board10 T7 的 (b) 残留与 (c) 累积问题在 F5 语义下均已关闭**。
  `vlan-filtering` 控制链的 opts 到达后端并打印 F5 桩，但官方语义下不改 PCR/PVID/ACCEPT。
- H1 部分归因：打印与 CLI 动作按内核时间戳一一对应——只出现在 `vlan-filtering`
  切换窗口（opts），非 PVID add/remove 无任何打印；与官方 alder 源码语义一致。
  **进程/pid 级归因不可用**（#137 未开 KPROBES/FTRACE/PERF_EVENTS），如实记录，
  留待下次内核重建。
- 证据：`50_vtu/`（全部检查通过；H1 关联表见 `result.json`）。

### 2.5 G6 / WireGuard（B.3）

**genl 闭环（PASS）**

- `/interface wireguard add name=wg-t6 listen-port=13231` → `wg_ros: SET ifname=wg10
  listen_port=13231 vrf=`——**attr9 到达**（空 VRF 字符串，符合 REA §3.3 无条件发送）。
- RouterOS 在 wg 接口创建时**自动生成私钥**并使 CLI `public-key` 非空；#137 shim 将其
  应用到内核（Board #8 时 `public-key=""` 是 shim 前的 genl 缺口，现已闭合）。
- 板载 RAM 生成 X25519 私钥并经 CLI `private-key=` 设置：CLI 公钥与板载 key **完全一致**
  （`60b_wg_closure` 中 `cli_public_key_matches_board_pub=True`）；重跑采用零原始输出
  处理（`private_key_set_result.txt` 仅记录 pass/fail）。
- peer：base64 公钥 + `allowed-address=10.220.0.2/32` + `endpoint-address=192.168.50.113
  endpoint-port=51820` + `persistent-keepalive=5s` 到达内核；`wg show` 可见 peer。
- **Q1 答案：`peer0.flags=0x2`**（厂商 net 未置 bit3；REA §8 R1 的 0x2/0xa 问题关闭）。
  peer SET 的 attr9 为 `<absent>`，与 REA §3.4（peer 消息仅 IFNAME+PEERS）一致。

**内核数据面（PASS）**

- 容器 wg8 ↔ 板卡 wg10：`latest handshake` 非零；transfer 124→188 B(rx) / 180→564 B(tx)；
  板卡 `busybox ping -I wg10 10.220.0.2` 3/3、0% loss（0.6–1.3 ms）。

**路由 ping（FAIL，如实记录）**

- RouterOS net 把 WG 接口对端前缀 `10.220.0.0/24` 与显式 peer 路由均安装为内核
  **blackhole**：`blackhole 10.220.0.0/24 dev lo proto static metric 1`、
  `blackhole 10.220.0.2 dev lo proto static metric 1`；`ip route get` 返回 EINVAL。
- 结果：容器→板 `ping 10.220.0.1` 0/3；RouterOS `/ping 10.220.0.2` 0/3（STATUS 22 Invalid）。
  handshake 完成后重试、`gateway=接口`/`gateway=对端IP` 两种形式结果相同；
  接口 CLI flags 为 RUNNING。
- 判定：net 的 WG 路由到内核安装存在兼容性缺口（与 E1/E3 地址/路由应用缺口同族），
  需下一波 REA `net` 的路由安装路径并决定内核 route shim；**不声称 WG 路由闭环**。
- 安全处置：G6 首跑 PTY 折行回显使精确脱敏失效，一个随后即被删除的临时测试私钥片段
  落入两个证据文件；已按片段 REDACTED 并留 `60_wg/SECURITY_SCRUB_NOTE.md`，重跑零原始
  输出。密钥仅用于当次接口，接口/peer/地址/RAM keydir 已删除。
- 证据：`60_wg/`、`60b_wg_closure/`、`60_wg/p60c_routed_route_blackhole.log`、
  `60_wg/G6_summary.json`。

### 2.6 G7 / 回归 spot

- IT-QOS-01 spot：`queue simple name=tc-wp13f-q target=ether3 max-limit=10M/10M`；
  peer→ax3lab UDP 100M 5 s：队列通过速率 **10.23 Mbps**、丢弃 **38,472**（对照 Boot #5 10.23 Mbps/90% 丢）；
  `reset-counters-all`：立即 **0/0**、1 s 后 0/0；20M 2 s 后再生 2,644,974 B/568 pkt。
- MARK rev3：mangle mark-packet + `ro_nl_dump` → `IPT_TARGET table=mangle idx=0
  name=MARK rev=3 size=48`。
- IT-FW-01 spot：NAT 基线 peer→.112 3/3；filter drop icmp dst .113 → peer→.113 0/3；
  删除规则 → 3/3 恢复。
- 证据：`70_regress/`、`70b_regress_supp/`（reset 立即快照与 ping 字符串诊断）。

### 2.7 G8 / 卫生

- `write-sect-since-reboot=0`、`write-sect-total=0`。
- `/export terse` 对 Boot #6 基线、WP11d 基线均 **0 增 0 删**（二次清理孤儿 probe peers 后）。
- dmesg：0 新 Oops/BUG/panic/Call trace；0 watchdog/restart；0 port-audit WARN；
  1 条既有 packet_hook `dev_add_pack` WARNING（已知良性）。
- F5 `TODO`/`SW_VLAN` 打印共 **19 行**，均为预期诊断输出，计入文档、不判缺陷。
- debugfs 已卸载；mgmt ping 3/3、TCP 22/2222 可达。

## 3. 清理、最终状态与台账

- 全部测试对象删除：bridge/vlan/port/address/route/NAT/filter/mangle/queue/
  wireguard peers+interfaces；孤儿 probe5 peers 见 `90b_cleanup_fix/`。
- 容器：macvlan `sniff` 删除；eth0 临时 `10.114.153.10/24` 与默认路由删除；
  `/etc/resolv.conf` 还原；iperf2 服务停止；`/home/free/real/wgx86` 与 `/tmp/wgx86` 移除。
- peer（OpenWrt）：iperf 停止，`192.168.50.112/32` 与 `192.168.50.0/24` 测试路由删除。
- 板卡 RAM：`/ros/ram/wg`、`/ros/ram/wg13f`、`/tmp/burst.bin`、`ro_nl_dump` 清洁。
- 串口 live logger 停止，日志落盘 `90_cleanup/wp12e-boot6-live.log`（sha256 `00e15f57…`）。
- 台账：`BOARD_BOOT_LEDGER.md` 已加 Boot #6 行与备注（sha256 `20b8b9be…`）。
- **板卡保持 Boot #6 / #137 实例运行**（未再断电/重启）；管理 ping 3/3、TCP 22/2222；
  锁在本报告与台账写完后释放，释放后 `LOCK_FREE`。

## 4. 证据与自检

- 证据根：`$S/board11_wp12e/`（299 文件，1.64 MB）：
  `00_preflight/`（relay/楔死快照/哈希）、`10_boot_verify/`（串口/tokens/基线/kprobe/
  debugfs/topology）、`20_s1_s3/`、`20b_s2_s3/`、`30_s4_s5/`、`40_s6_s7/`、
  `40b_s7_interpret/`、`50_vtu/`、`60_wg/`、`60b_wg_closure/`、`70_regress/`、
  `70b_regress_supp/`、`90_cleanup/`、`90b_cleanup_fix/`、`tools/`、`logs/`。
- `SHA256SUMS.board11` 覆盖除自身外全部文件；生成后 `sha256sum -c` 全 OK。
- 本报告哈希见 `SHA256SUMS.board11`。
- 自检：所有数字均来自本波板上证据（串口/CLI transcript/debugfs/ro_nl_dump/wg 工具输出），
  失败样本（S2 首跑无流量、S7 解析首跑、G6 首跑脱敏事件、导出孤儿 peers）均保留并注明；
  未修改 `$K`/`$W` 源码；未 git；未写 flash；`write-sect=0`。

## 5. 开放问题 / 新噪声

1. **WG 路由数据面（新，最高优先）**：net 将 WG 对端路由安装为内核 blackhole，
   handshake/加密数据面正常但路由 ping 失败。需 REA `net` 路由安装路径（R-01）、
   决定内核 route shim 或 net 侧修复；验收前不得声称 B.3 路由闭环。
2. **WG genl 闭环已达成**：listen-port/私钥/公钥/peer 与 Q1=0x2 全部落实；peer SET 无
   attr9 属官方语义（device SET 携带）。
3. **RouterOS wg 接口创建自动生成私钥**（新正向发现）：Board #8 的 `public-key=""`
   系 shim 前缺口；#137 起 CLI 公钥可直接用于对端配置。
4. **S7 stp_state=1 语义**：`/sbin/bridge-stp` 缺失导致 kernel-STP 回退；主线上 2=RSTP。
   非缺陷，已在报告中记录代码证据。
5. **G6 首跑脱敏事件**：已清洗 + 流程修正（零原始输出）；密钥仅用于当次测试且已删除。
6. **清理脚本 comment 粒度教训**：p60b 按共享 comment 删除了拓扑地址/NAT；已恢复并在
   后续 gate 复核（下一波建议按对象类型+精确 address/name 匹配）。
7. **F5 TODO 打印 19 行**：预期诊断输出，不是缺陷；kprobe 归因留待下次内核重建。

## 6. 战役状态（一行）

wedge（F1–F5）已修复并通过 S0–S8、VTU 已对齐、WG genl 已闭环（路由缺口为新开放项）；
B 系列剩余：**B.4 switch 子菜单 ×40**、**B.2 PPPoE 会话**、**B.7 基线豁免收尾（含 B.1 隧道 7 例）**，
加上本波新增的 **WG 路由安装 REA/shim**。

（报告结束）
