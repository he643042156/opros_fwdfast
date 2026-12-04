# XG-040G-MD Boot #10 报告（WP12g / 内核 #139 / F2+P0-1；B.3 闭环 + B.2 深度归因）

- 执行角色：Boot #10 板上操作子 agent（单飞锁持有者 PID 1003833，13:04:06Z–14:57:10Z）
- 镜像：`/srv/tftp/xg-md/xg-md-fwdfast-p0-wp12g.itb` 126,281,431 B sha256 `0c21bcd5242eca3041618d6ba9bc8ceb9e7eef09c8c32c33b946b6a9db657f58`（kernel #139 `c1a255a483db11cccaefc6bfd278f271016e0e97fdcc23e1e88a1cd6dbe5a751`，initrd `a0b1b2110c7219a2dffb60b334671eb9c81f0aca998c923e82e998b175edcf09`，fdt `61c47d1d…`，bootargs `3844e316…` 未变）
- 本波共 5 次 RAM-only 上电（#10→#14），全部 R-06：断电 31 s、console 断电窗口 0 B、write-sect 0/0、未 saveenv/未写 NAND、未 git
- 证据根：`$S/board13_wp12g/`（409 文件 / 3.4 MB；`SHA256SUMS.board13` 41,071 B sha256 `a20801a5b289f42b0ac2b0f547c576b5d03305f329571a49670f6801d9ed4d45`，`sha256sum -c` 0 失败）
- 台账：`$S/BOARD_BOOT_LEDGER.md` 383 行 / 42,895 B sha256 `2c7e5bb9da7ef4b913f2deb250659b04e547109148013ac979feb75b4f68e904`（Boot #10–#14 五段已写入）
- 本文件由主 agent 按 R-00 落盘子 agent 交付正文（其运行环境禁止直接写报告类 .md）

## 1. Boot #10 结果与串口证据

- **PASS**。串口 `/home/free/real/wp11/wp12g-boot10.log`，67,330 B，sha256 `ba52d488344884fa009a8df755d8449dbb1c595752cadc82dbe428b2c9e2cd44`。
- banner（串口实测精确串）：`Linux version 6.18.60 (free@ubuntu) (aarch64-openwrt-linux-musl-gcc (OpenWrt GCC 14.4.0 toolchain-0336f60730) 14.4.0, GNU ld (GNU Binutils 2.46.1) #139 SMP Tue Dec  1 20:29:05 CST 2026`。说明：构建笔记正文中的 banner 少了一个右括号（写成 `GNU ld (GNU Binutils 2.46.1)`），#138 历史串口同样是实测格式，属笔记抄写误差，已在证据中机器核对并记录。
- `D0 01` 断电 31 s（console 0 B）→ `D0 00` → `AN758X>` → PHY10 `mw.l 0x1fb5f01c 0x80a51840` 回读 `1fb5f01c: 00a51840`、`1fb5b208: 00000000` → `Bytes transferred = 126281431` → `bootm`；`Starting kernel`×1；0 Unknown symbol / 0 ENOEXEC / 0 Oops / 0 panic；1 条已知 `packet_hook dev_add_pack` WARN。
- 18/18 目标模块 Live（含 air_en8811h）；`imq: 24 devices imq0..imq23, hooks=on, self-retained`；`tc utility, iproute2-7.3.0, libbpf 1.8.0`；板侧 `pppoe.ko=8fc1794d11d2923e89cd1ef7c2f477eec1fec0c84ed6743a625ba99601a1a01b`（= #139 负载）。
- tracefs/debugfs 挂载（只读使用；en7581_gsw atu/matrix/vtu 与 rtm_new_nexthop 均在）；write-sect **0/0**；全新基线 `/export terse` 17 行（内容 sha `e6980094…`）。
- 连通：mgmt ping 3/3、TCP 22/2222；ether2/ether3/lan2/lan3/lan4 全 link-ok；加 `.70.1/24`+srcnat 后 board↔peer 3/3、peer→ax3lab .112 3/3。

## 2. G2 路由闭环（B.3）判定：**PASS — B.3 CLOSED**

- **F2 消息级验收（kretprobe 重新布设并捕获 ret=0）**：`p:nh_req`+`r:nh_ret` 于 `rtm_new_nexthop`。route_NETLINK 设备型 nexthop 消息 `nlfam=2 nhflags=0x40 msglen=48`，属性 `[NHA_ID(1), attr 0xc(12), NHA_OIF(5)]`，**ret=0x0**（#138 时同一消息为 `0xffffffea`）。
- 内核视图：`ROUTE dst=10.220.0.0/24 table=254 proto=4 scope=253 type=1 flags=0x0 oif=43(wg11) nhid=196613`；`NEXTHOP id=65541 family=2 oif=43(wg11) blackhole=0`；组 `NEXTHOP id=196613 group=[65541]`；**无 blackhole**、无 `dev lo`。
- `ip route get 10.220.0.2` → `10.220.0.2 dev wg11 src 10.220.0.1`（无 EINVAL，RG_RC=0）；容器→板 ping **3/3**；ROS `/ping 10.220.0.2 count=3` **STATUS 0，received=3，0% loss**；内核 `ping -I wg11` **3/3**。
- `/ip route print detail`：`DAc dst-address=10.220.0.0/24 routing-table=main gateway=wg-t6`；`wg_ros:` 诊断行保留（`SET … listen_port=13231 vrf=… peer0.flags=0x2`，attr9 流程再次确认）。
- 生命周期：删 peer → 删 wg 接口 → 删地址后 rtnl dump 无 10.220 路由/nexthop；export 相对创建后快照 **0 增 3 删**（恰为 WG interface/peer/address 三个对象，即清理完整，非残留）。
- 判定数字汇总：真实 nexthop 有、无 blackhole、`ip route get` 正常、容器 3/3、ROS STATUS 0/3、内核 3/3、无 stale —— 全过。

## 3. G3 PPPoE 闭环（B.2）判定：**FAIL（OPEN，但已完成根因归因）**

B.2 不是简单的板侧楔死，而是被两层问题先后阻挡；本波把第一层完全查清，第二层定位到冻结模块 ppoefp 的 RX 语义。

**(a) 第一层（Boot #10，文档 peer 命令）：peer 侧实验室缺陷，已完全留证并修复**
- 文档中的 peer 命令（无 `-k`）为 userland 模式，pppd 以 pty relay `/usr/sbin/pppoe -n -I eth4 -e 1:MAC -S xg-lab` 启动；**该二进制在 peer 上不存在**（rp-pppoe-server 3.11 只装 pppoe-server；rp-pppoe-relay 装的是 pppoe-relay）。pppd 日志 `Script /usr/sbin/pppoe … finished (status = 0x7f)`（exit 127）→ `Modem hangup` → peer 立即 PADT → 板内核 `pppoe_unbind_sock_work` → `ppp_unregister_channel`+`ppp_disconnect_channel` → 官方 ppp 守护进程 R 态自旋。
- 板侧 trace（buffer，29 事件）：NEWUNIT(0xc004743e) → `PPPIOCSNPMODE(0x4008744b)`×4（第 3 个 **-EINVAL**）→ GFLAGS/SFLAGS → `pppoe_connect` ret=0 → ATTCHAN/GUNIT ret=0 → kworker unreg/disconnect（PADT 路径）→ `pppoe_release`；**无 NETDEV_CHANGEMTU(7)**（P0-1 目标未触发）、无 ppp_input/xmit（对端在 LCP 前即失败）。
- 处置：peer 以 `-k`（kernel-mode PPPoE，`rp-pppoe.so`+kmod-pppoe）重启，PID 15643，options sha256 `b317eec4…`，记录在案；这是必要的实验室修正。

**(b) 第二层（Boot #11–#13，kernel-mode peer）：pppoefp 的 RX 时间窗决定 B.2 成败**
- Boot #11：T0 修正后 PASS（kit 的 `scan … service-name=` 在 7.26 是非法参数，改为 `scan interface=ether3`）；peer debug 首次出现完整 LCP 交换，板侧 TX 正常（`__pppoe_xmit` ×14 ret=0），但内核 **`ppp_input=0`**：对端 LCP 帧未到达 PPP 单元；无 `/ppp active`、无 10.70.0.x；T4 移除客户端后 provider R 态自旋（export/resource 超时）。
- Boot #12 G3b：**会话完整建立**——peer 日志 LCP ConfReq/ConfAck、PAP AuthReq/AuthAck（PAP succeeded）、IPCP local 10.70.0.1 / **remote 10.70.0.101**；板 `/ip address` 动态 **10.70.0.101/32**；内核 trace 建立窗口 `pppoe_rcv=10`、`__get_item` ret 非 0（po 指针）、`ppp_input=10`、`__pppoe_xmit=15`。随后 CLI 移除已建立客户端触发 teardown R-spin（peer 收 LCP TermReq/发 PADT），后续收口脚本 T0 因 provider 已自旋而挂起。
  - 数据面 5/5 ping 未采集：G3b 检查误用固定 10.70.0.100（本次池分配 .101），T2 被跳过——检查器缺陷，非设备失败。
- Boot #13：守护进程在会话建立前加载 **pppoefp**（`pppoefp` Live、`pppoe` refcount 3 ppoefp）；peer 发送 LCP ConfReq 32 次，只收到板方 ConfReq 并回 ConfAck，**始终未收到板方 ConfAck**；无动态地址；provider pid 1289 R 态自旋；peer LCP timeout。复现 Boot #11，与 Boot #12 G3b 形成对照。
- 归因（REA 对照）：官方 `pppoefp_rx`（REA `0x100928`）只对 IPv4/IPv6/MPLS 会话帧走 fast path，控制帧（LCP 等）应回落通用路径；我方重构的 `pppoefp_rx` 对所有匹配会话的 0x8864 帧一律消费并投递 fast path，LCP 因此丢失。**守护进程先加载 ppoefp 时 B.2 必失败；未加载/后加载时可建立**。此外 `pppoe_flush_dev`、`ppp_connect_channel` 在 6.18 已被内联（kallsyms 无符号，kit 探针无法布设，已记录）。
- teardown R-spin：已建立会话被 CLI 移除后稳定复现（Boot #11 T4、#12 G3b/#12 b2、#13），与建立期失败相互独立，属待对齐的通道关闭契约问题。
- 恢复记录：Boot #10 楔死 → #11；#11 T4 楔死 → #12；#13 楔死 → #14。所有断电均 ≥30 s、串口留证、台账逐次记录。
- **B.2 结论：FAIL/OPEN**。已证明建立与数据通道（#12 G3b）可用，但未取得双向 5/5 ping；根因已收窄到 ppoefp RX 语义与 teardown R-spin。不得据此声称 B.2 已闭环。

## 4. G4 spot 与 G5 卫生

- **G4（Boot #12，#139，全部 PASS）**：IT-QOS-01 spot：simple queue 10M，**10.23 Mbps、丢 38,467**；`reset-counters-all` 即时 **0/0**；20M 再生 **2,649,262/5,184**。MARK：`IPT_TARGET table=mangle idx=0 name=MARK rev=3 size=48`。IT-FW-01：NAT baseline 3/3、filter drop .113 **0/3**、删除恢复 **3/3**。export diff 0/0；0 Oops/watchdog。
- **G5（Boot #14 终态）**：write-sect **0/0**；`/export terse` 对 Boot #14 全新基线 **0 增 0 删**；dmesg：0 Oops / 0 BUG / 0 panic / 0 watchdog / 0 restart_task / 0 port-audit / 0 unknown_symbol / 0 ENOEXEC；1 条已知 `dev_add_pack` Call trace（WARN，计数 3）；本 boot 无 wg_ros/SW_VLAN/TODO；串口同类计数一致；tracefs/debugfs 已卸载。
- 已知噪声/新诊断：Boot #10/#11 加载 6.18 ppp 模块时出现 3 行 `module slhc: .gnu.linkonce.this_module section size must match …`（模块仍 Live、哈希与 #139 一致，疑为不兼容副本加载尝试，建议下波核查）；pppoefp 由 ppp 守护进程自动加载；`packet_hook: inject on nonexisting dev` 本波未出现（无 VRF 对象）。

## 5. 清理与终态证明

- 板侧：pppoe-client/ppp active/wireguard 均空；export **0/0**；write-sect **0/0**；tracefs/debugfs 未挂载；板内临时工具清理。
- 容器：`.113` 与 macvlan 设备 `sniff` 已删除，iperf 停止。
- peer：192.168.50.112/113 测试路由已删；**kernel-mode pppoe-server（PID 15643，options sha256 `b317eec4…`）保持运行**（记录在案）；原 `MyRouter` eth2 历史实例未触碰。
- 实例保持 **Boot #14 / #139 运行**；mgmt ping 3/3、TCP 22/2222 可达；单飞锁已释放（holder 1003833 → **LOCK_FREE**，`board13_wp12g/tools/lock_release.txt`，14:57:10Z）。
- 假信号更正（均留证）：① 首轮 `pppoe_provider_wedged=True` 是启动后首次 8 s 查询超时，20 s 复查正常；② peer 路由检查匹配到回显命令文本，实际路由表干净；③ tracefs 已由首轮崩溃前执行的命令卸载；④ g3d 探针未布上是因为冷启动未预加载 ppp 模块（脚本缺陷）；⑤ G3b 固定 .100 检查缺陷。

## 6. 证据、报告与自检

- 证据目录 `$S/board13_wp12g/`：`00_preflight`、`10_boot_verify`（Boot #10/#12/#13/#14 G1 与基线）、`20_wg`（`run1_partial/`、`run2_partial/`、F2/result/rtnl dump）、`30_pppoe`（T0–T4、P0-3 trace、wedge 快照、`WEDGE_ATTRIBUTION.json`、`B2_ESTABLISHMENT_EVIDENCE.json`、`B2_BOOT13_FAILURE.json`）、`40_regress`、`70_regress`（ro_nl_dump）、`90_cleanup`（`b14_final_result.json`、`FINAL_INTERPRETATION.json`、dmesg/serial counts）、`logs`、`tools`；409 文件，`SHA256SUMS.board13` sha256 `a20801a5…`，校验 0 失败。
- 串口哈希：`wp12g-boot10.log` `ba52d488…`（67,330 B）；`boot11` `1b53ded3…`（67,338 B）；`boot12` `e7e9008e…`（67,326 B）；`boot13` `60a81c02…`（67,332 B）；`boot14` `23bed7c5…`（67,326 B）。
- 凭据自检：证据目录对 username/password/wrong 三串的扫描命中 **0/0/0**（仅计数，未打印值）；报告不含任何凭据。

## 7. 战役状态

**B.3（WG 路由闭环）CLOSED**——F2 在内核 #139 中按官方语义接受 `RTNH_F_NO_OFFLOAD(0x40)`，设备型 nexthop 消息 ret=0、真实 `dev wg11` 路由、双向数据面与清理全部通过。

**B.2（PPPoE 闭环）仍 OPEN**，剩余工作在收口波：
1. 按 S-1 对齐冻结模块 `pppoefp` 的 RX 语义（REA `pppoefp_rx 0x100928`：仅 IPv4/IPv6/MPLS 会话帧走 fast path，LCP 等控制帧透传；修正投递目标/路径），重建 17 模块/initrd/FIT 后重跑 B.2 T0–T4，必须取得双向 **5/5 ping** 后才可判 PASS；
2. 对齐 ppp 通道 teardown 契约，消除客户端移除后官方 ppp 守护进程 R 态自旋；
3. 实验室固定配置：peer 必须以 `-k` 运行（userland relay `/usr/sbin/pppoe` 缺失），已记录 PID/哈希；
4. 核查 6.18 ppp 模块加载时的 `this_module section size` 告警噪声（不影响本次功能，但需归因）；
5. 回归：G2/G4 spot 在 ppoefp 修复后复测。
