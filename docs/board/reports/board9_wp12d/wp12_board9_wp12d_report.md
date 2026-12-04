# WP12d Boot #5 板上验收报告（Wave 13c）

- 角色：Wave 13c 板卡操作子代理（单飞，R-06）
- 日期：2026-12-01（UTC）
- 板卡：Nokia XG-040G-MD（Airoha EN7581 / AN7581），管理口 lan4 = 192.168.50.136/24
- 服务器：ax3lab（`ssh -F C:/Users/hwb/.ssh/config ax3lab`，全部访问均带 `-F`）
- 镜像：`/srv/tftp/xg-md/xg-md-fwdfast-p0-wp12d.itb`
  - 大小 125,823,951 B（0x77FF5CF），sha256 `d7ccdb9fd59b0192d9d954456e8aadf1f027643e3b6dd32ec45065a6205f5fa0`
  - FIT：kernel #136 Image.gz 16,773,566 B @0x82000000 / fdt 24,281 B @**0x8fc00000**（本轮新地址）/ ramdisk 109,024,312 B @0x90000000
  - `mkimage -l` 逐项核对通过（`00_preflight/fit_list.txt`）
- bootargs：`/home/free/real/wp11/wp12a_bootargs_dbg.txt`（845 B，sha256 `3844e316…`，未变）
- 内核：`Linux version 6.18.60 (free@ubuntu) … #136 SMP Tue Dec  1 09:33:43 CST 2026`
- 串口日志：`/home/free/real/wp11/wp12d-boot5.log`（65,957 B，sha256 `ca38bd46d1ac96749371071e2261dbabb227f017206a09c7638b70696f1feaa4`）
- 单飞锁：`/home/free/xg-040g-md/fwdfast_rea/work/cli_test_726/.lock`，holder PID 716349（02:16:07Z 获取，收尾后释放）
- Boot 编号：**#5**（RAM-only；用户已解除次数上限 S-4，纪律不降）
- 凭据：仅进程内由 `rosenv.sh` 派生 `SSHPASS`（`ROS_*`），零落盘、零转录

## 0. 结论速览

| 门 | 结果 | 关键数字 |
|---|---|---|
| G1 Boot（#136/模块/imq/tc/端口） | **PASS** | #136、18/18 Live、imq0..23、tc 7.3.0；ether3/lan2/lan3/lan4 link-ok；board↔peer 3/3；peer→.112 3/3 |
| G2 MARK rev3 | **PASS** | `IPT_TARGET table=mangle name=MARK rev=3 size=48` |
| G3 xt_misc/E3 | **PASS** | 23/23 构建期 ABI；板载 22/23 proc 可见 + ebt_SETPRIO 行为级；9 个 action 全部无 `failure:`；CONNMARK 0x30、TCPMSS/DSCP/TTL/IPV4OPTSSTRIP/ROUTE/PASSTHR/SETPRIO/CLEARDF 均 0x28 |
| G4 WireGuard | **PASS（记录已知 genl 缺口）** | `WireGuard 1.0.0 loaded`；5 模块自动 Live；wg-test13c/13231 + base64 peer 成功；内核侧 wg9 端口 42777、无 key、peer 可见 |
| G5 IT-QOS-01 | **PASS** | Tree 全局 10.23 Mbps（丢 90.0%）/ether3 下行 9.175(UDP)、10.64(TCP)；Simple 10M 四向 10.23/10.71/10.66/10.78；1M 1.05/1.47；100M 102.03/102.51；reset 14.47M/13.41M→0→2.64M |
| G6 IT-FW-01 | **PASS** | NAT 3/3；filter drop 244/234→阻断→247/237 Mbps；mangle 计数 252 B/3 pkt |
| G7 IT-BR-01/02 | **PASS** | lan2/lan3 link-ok；VLAN100 跨短接 eth2 tx +38 / eth3 rx +19；单口 br-test vlan_filtering 0→1；无 RSTP、无崩溃 |
| G8 gsw-fix 活性 | **PASS** | matrix PCR2 0x40→0x44→0x40，MFC 0x40→0x44→0x40；0 条 port-audit WARN；**新发现 VTU 实际编程（见 §5.1）** |
| G9 卫生 | **PASS** | write-sect 0/0；export 对 Boot#5/Boot#4/WP11d 三基线均 0/0；0 新 Oops/BUG/panic；管理 ping 3/3、TCP 22/2222 |

## 1. Boot #5 过程

### 1.1 上电前状态（只读身份验证）

- 锁：收尾前 `flock -n` 失败（= 本波持有）；holder PID 716349 存活。
- relay `C0 01`（容器 `/dev/ttyUSB0`，9600 8N1）：`c1000000000100000000000000`（13 B，全部释放=上电）。
- console `/dev/ttyACM1`：stty 115200 8N1 可读，上电前残余 0 B；宿主/容器 `fuser` 无进程持有（容器条目仅为 LXD unix-char 内核挂载）。
- 板卡原运行 **#135 WP12c 实例**：ping 192.168.50.136 3/3，TCP/22+TCP/2222 up；`uname -a` = `6.18.60 #135 SMP Mon Nov 30 12:48:04 UTC 2026`；imq 24；RouterOS 7.26beta7；write-sect 0/0；queue/bridge/wireguard 均为空；WireGuard 5 模块未加载。**未为验证重启。**

### 1.2 上电与 U-Boot（wp13d_boot5.pl，sha256 `ea9032ba…`）

- 02:19:44Z 开始；t=1s relay `D0 01` 断电；**保持 31 s**（t=32s，断电窗口 console 0 B）；`D0 00` 上电。
- t=36s 捕获 `AN758X>`；PHY10 环路处理：
  - `mw.l 0x1fb5f01c 0x80a51840` → 回读 `00a51840`（OK）
  - `md.l 0x1fb5b208 1` → `00000000`（port2 link-down，OK）
- setenv（RAM-only，无 saveenv）→ `tftpboot 0x88000000 xg-md/xg-md-fwdfast-p0-wp12d.itb`
  → `Bytes transferred = 125823951`（t=74s，≈5 MiB/s）→ `bootm 0x88000000` → drain 300 s。
- 一次干净上电完成，未再次断电。脚本 rc=0，但验收只以串口证据为准（Hard Lesson #2）。

### 1.3 串口判据（65,957 B）

| Token | 次数/内容 |
|---|---|
| `Starting kernel` | 1 |
| 内核 banner | `#136 SMP Tue Dec  1 09:33:43 CST 2026` |
| `imq: 24 devices imq0..imq23` | 1 |
| `Bytes transferred = 125823951` | 1 |
| `Unknown symbol` / `insmod` 失败 / `kernel panic` / `Oops` / `BUG:` | 0 |
| en7581_fp probe | GSW id 0x75300000；dp ready eth0/eth1/switch0；switch0 port_count=3；eth5 GDM2 PON；QDMA0 32 RX rings；MDIO/EN8811H；`en7581_fp ready: switch0 id=51 variant=39 ports=3 CPU port GSW6` |

## 2. 分门证据

### G1 Boot

- 18/18 目标模块 Live（packet_hook、phy_helper、switch、air_en8811h、en7581_fp、xt_misc、cls_linear、cls_fw、ebtables、ebtable_filter、ebtable_nat、portinfo_eth5、ipip、sit、ip6_tunnel、ip6_gre、sch_htb、imq）。
- `/sbin/tc -V` = `tc utility, iproute2-7.3.0, libbpf 1.8.0`。
- 端口：`/interface ethernet monitor ether3,lan2,lan3,lan4 once` 全部 `link-ok`。
- 连通：board→peer 3/3（0% loss）；peer→board .70.1 3/3；peer→ax3lab .112 3/3（TTL=63，真实两接口 FORWARD，NAT masquerade）。
- 证据：`10_boot_verify/`（banner、boot_tokens、probe_markers、proc_modules、dmesg、export 基线）、`20_topology/`。

### G2 MARK rev3

- mangle 临时 mark-packet 规则安装无 failure；`ro_nl_dump`（IPT_SO_GET_ENTRIES）：
  `IPT_TARGET table=mangle idx=… name=MARK rev=3 size=48`。
- 证据：`15_xt_misc/netlink_g3_xt_dump.txt`、`ro_nl_target_expectations.json`。

### G3 xt_misc / E3

- **构建期 ABI 23/23**（11 target + 12 match）与 7.26 官方逐项一致：`15_xt_misc/xt_misc_abi_23_build_evidence.txt`（sha256 `a0d4cc53…`）。
- 板载 `/proc/net/{ip,ip6}_tables_{targets,matches}`：**22/23** 注册名可见；`ebt_SETPRIO`（bridge family）因内核未暴露 `eb_tables_*` proc 文件而不可见 → 用 `/interface bridge filter action=set-priority` 行为级证明其注册可用（安装无 failure）。
- CLI 用例（mangle，均无 `failure:`）：
  `mark-connection`(CONNMARK)、`change-mss`(TCPMSS，需 `tcp-flags=syn`；RouterOS 校验)、`change-dscp`(DSCP)、`change-ttl`(TTL)、`strip-ipv4-options`(IPV4OPTSSTRIP)、`route`(ROUTE)、`passthrough`(PASSTHR)、`set-priority`(SETPRIO)、`clear-df`(CLEARDF)；另 `/ipv6 firewall mangle action=change-hop-limit`(HL) 亦安装成功。
- `ro_nl_dump` 兼容尺寸（0x20 头 + XT_ALIGN(data)）：

| 目标 | rev | size | 期望 |
|---|---|---|---|
| MARK | 3 | 48 (0x30) | 48 |
| CONNMARK | 1 | 48 (0x30) | 0x30 |
| TCPMSS | 0 | 40 (0x28) | 0x28 |
| DSCP | 0 | 40 (0x28) | 0x28 |
| TTL | 0 | 40 (0x28) | 0x28 |
| IPV4OPTSSTRIP | 0 | 40 (0x28) | 0x28 |
| ROUTE | 0 | 40 (0x28) | 0x28 |
| PASSTHR | 0 | 40 (0x28) | 0x28 |
| SETPRIO | 0 | 40 (0x28) | 0x28 |
| CLEARDF | 0 | 40 (0x28) | 0x28 |

- 计数：小流量样本下 8 类 action 计数增长（各 700 B/10 pkt）；change-mss 因样本无 TCP SYN 保持 0（规则与尺寸已证）。
- #135 上的部分 `-ENOENT` 已不复现。

### G4 WireGuard

- 启动时 5 模块未加载（按需）。CLI `/interface wireguard add name=wg-test13c listen-port=13231` 后：
  - dmesg `WireGuard 1.0.0 loaded`；
  - `wireguard`、`ip6_udp_tunnel`、`udp_tunnel`、`libcurve25519`、`libchacha20poly1305` 全部 Live（initrd 打包自动 finit_module，无人工注入）。
- `/interface wireguard print detail`：`listen-port=13231`、`public-key=""`。
- base64 公钥 `SyMHITPRtyCJInfCaJw9PxJzFk0UZHqaWMKHlGAoSWw=` 被接受，peer 出现在 print detail。
- 官方 `wg` 工具（aarch64 静态，sha256 `85db7abd…`）只读查看内核：
  `wg9 (none) (none) 42777 off`；peer `SyMH… 10.200.0.2/32`。
  → net 的 genl SET_DEVICE 仍未把 private-key/listen-port 送到上游 `wireguard.ko`（**已知缺口，本波不判失败**）。注意本波 peer 已到达内核（与 board8 的“无 peer”观察略有差异）。
- 证据：`18_wg/`。

### G5 IT-QOS-01 回归

**Queue Tree（mangle mark + cls_fw）**

| 用例 | 结果 |
|---|---|
| 全局上传树 parent=global max-limit=10M | 100M UDP 控制 59.9 MB/5 s（101 Mbps）；整形 6,391,966 B/4,267 pkt，丢 38,471（90.0%），5 s 速率 **10.23 Mbps**；TCP iperf **10.0 Mbps**（6.00 MB/5 s）；tc imq0 `htb 1:` Sent 6,391,966 B/4,267 pkt dropped 38,471 |
| 下行树 parent=ether3 max-limit=10M | UDP OLS **9.175 Mbps**；TCP 6,650,558 B/5 s = **10.64 Mbps**，丢 446；tc eth1 `htb 8:` Sent 6,650,624 B/5,440 pkt dropped 446 |
| reset-counters-all | 12,909,602 B → 0/0 → 2 秒 20M 爆破再生 2,642,472 B/1,764 pkt（丢 1,640） |
| MARK/mark_mt | mark-packet 与 packet-mark 计数一致（如 291,487,330 B/194,469 pkt） |

> 注：全局 UDP 的 0.4 s OLS 采样在 100M 软中断下出现停顿（4.337 Mbps），按 Boot #4 先例以 5 s 字节增量、丢弃率与 TCP OLS 交叉判定。100M 控制面 59.9 MB/5 s 与 board7 一致。

**Simple Queue target=ether3 max-limit=10M/10M**

| 方向 | UDP 5 s | TCP 5 s | 队列字节增量对（pair[0]/pair[1]） |
|---|---|---|---|
| up（peer→ax3lab） | **10.23 Mbps** | **10.66 Mbps** | [6,393,934 / 156]、[6,520,260 / 139,224] |
| down（ax3lab→peer） | **10.71 Mbps** | **10.78 Mbps** | [656 / 6,690,068]、[160,258 / 6,577,908] |

- P-02 方向映射：pair[0]=入口/上传，pair[1]=出口/下载（四组增量一致）。
- 1M 点测 1.05/1.47 Mbps；100M 点测 **102.03/102.51 Mbps**。
- P-16（100M）：tc 字节 / ΣN×1498 = **0.9961（上）/ 0.9592（下）**（与 boot4 相同）。
- reset：当前计数 14,469,252/13,409,104 → **0/0** → 再生 2,641,650/568。
- P-17：`total-*` 恒 0（**已知负结果**，与 boot3/4/7 一致）。
- 证据：`30_tree/`、`30_tree_dl_tcp/`、`40_simple/`（含 `tc -s`、netlink dump）。

### G6 IT-FW-01

- NAT masquerade 存在；peer→192.168.50.112 3/3（TTL=63）。
- filter drop（tcp dst 192.168.50.113:5399）：加规则前 iperf **244/234 Mbps**；加规则后无法连接；删规则后 **247/237 Mbps**。
- mangle 临时规则计数增长（252 B/3 pkt）。
- 管理面：ax3lab→board ping 3/3。
- 证据：`50_regress/`（`run1_result.json` 保留首次因 p21 地址清理导致的失败样本）。

### G7 IT-BR-01/02

- lan2/lan3 `link-ok`（短接线在位）。
- VLAN 100 tagged 跨物理短接：`eth2 tx +38 pkt`、`eth3 rx +19 pkt`；vlan 子接口 tx/rx +19/+18（满足 board8 的 ≥12 模式）。
- 单口桥 `br-test`（仅 lan2，`protocol-mode=none`）：
  - 内核 `vlan_filtering 0` → CLI 置 `vlan-filtering=yes` → 内核 **1**；
  - `bridge vlan show`：eth2/br0 的 VLAN 1 PVID Untagged 正常；随后 VLAN 100 tagged=lan2 条目下发成功；
  - 无 RSTP、无环路特征、无崩溃；清理后无 bridge/port/vlan 残留。
- 证据：`21_bridge/`。

### G8 gsw-fix 活性（只读 debugfs）

- 操作前 debugfs 未挂载（initrd 未 mount）；以只读方式挂载后读取 `matrix/vtu/atu`（RAM-only，收尾卸载；见 `21_bridge/debugfs_mount_note.txt`）。
- PCR/MFC 轨迹（**官方 alder 语义**）：

| 阶段 | PCR2 | PCR3/4 | MFC BC/UNM/UNU |
|---|---|---|---|
| 基线（无桥） | 0x40 | 0x40 | 0x40 |
| lan2 加入 br-test | **0x44** | 0x40 | **0x44** |
| vlan-filtering=yes | 0x44 | 0x40 | 0x44 |
| 离桥后 | **0x40** | 0x40 | **0x40** |

- `unexpected switch port id` WARN：0 条。
- ebt_SETPRIO 行为级安装成功（bridge filter action=set-priority）。
- **新发现（13d 必读）**：VTU 实际被编程——lan2 入桥后出现 VID 1（members 0x44，vtag_en 置位）；加 bridge VLAN 100 tagged=lan2 后出现 VID 100（members 0x44）；离桥后两个条目仍在，但成员清为 CPU-only（0x40），未删除。此前的“VLAN 纯软件、VTU 负结果”假设需要重新 REA/验证；本波**不**据此声称硬件 offload（PON R6）。

### G9 卫生

- `write-sect-since-reboot=0`、`write-sect-total=0`。
- `/export terse` 对本 boot 基线、Boot #4 基线、WP11d 基线均 **0 增 0 删**。
- dmesg：0 新 Oops/BUG/panic；仅既有 `packet_hook dev_add_pack` WARNING 与 2 次 `failing symbol_get of non-GPLONLY symbol log_message`（br0 注销，已知良性、无 Call trace）。
- 管理面：ping 3/3；TCP/22、TCP/2222 可达。
- 清理：板卡测试对象全清；debugfs 已卸载；容器 macvlan `sniff` 已删、iperf2 已移除、服务停止；peer 路由/INPUT 规则/iperf 已清；宿主 iperf 已停。

## 3. 偏差与过程处置（全部留证）

1. **p21 清理命令按 comment 误删 p20 的 ether3 地址**（`192.168.70.1/24` 同为 `tc-wp12c` 注释），导致首次 G6 出现 peer→board 不通；恢复拓扑后 G6 重跑全过。首次失败证据保留于 `50_regress/run1_result.json`。属测试脚本缺陷，不是数据面回归。
2. **TCPMSS CLI 首次被 RouterOS 校验拒绝**（`tcp mss change works only on tcp syn packets`）；补 `tcp-flags=syn` 后安装成功。首次输出保留于 `15_xt_misc/run1_*`。
3. **peer `delegate_input` 防火墙拦截 TCP 5211/UDP 5212**；按 Boot #4 先例临时加 INPUT accept，测试后删除。首次 p30 下行 TCP 的 `Connection refused` 由此而来；`p30b` 复测通过。
4. **debugfs 未被 initrd 挂载**；为读取 G8 证据临时 `mount -t debugfs -o ro`，收尾 `umount` 复原。
5. 全局 UDP tc OLS 采样停顿（已知），以 5 s 字节增量 + 丢弃率 + TCP OLS 交叉判定。
6. peer→192.168.50.136 ping 失败为 peer 侧路由（192.168.50.0/24 指向无载波 br-lan），非 DUT 问题；管理面由 ax3lab 侧 3/3 验证。
7. 容器持有检查脚本把 LXD unix-char 的内核挂载误判为“占用”；实际无进程持有。

## 4. 最终状态

- 板卡**仍在运行 Boot #5 的 #136 实例**（未再断电/重启），管理面正常，测试对象与 lab 侧临时配置均已清理。
- `write-sect` 0/0；export 三基线 0/0；0 新 Oops/BUG/panic。
- 单飞锁在本报告与台账写完后释放（见 `BOARD_BOOT_LEDGER.md` Boot #5 备注与 `tools/lock_release.txt`）。
- 台账：`$S/BOARD_BOOT_LEDGER.md`（Boot #5 行 + 备注）。

## 5. 开放问题（交给 13d 矩阵闭合波）

1. **VTU/REA 矛盾（最高优先）**：`en7581_gsw` VTU 实际被 VID 1/100 编程且离桥不删除（CPU-only 残留）。需重新 REA `net` 的 bridge VLAN → switch ioctl 路径（0x89F5/0x89FE 等）与本后端写入点；在拿到真实转发计数/负向对照前不得声称 offload。
2. **WireGuard genl 缺口**：内核 listen-port 42777 ≠ CLI 13231、private/public key 为空；peer 已到内核。B.3 方案（内核对齐 shim 或用户态适配）仍需 13d/后续裁决。
3. **P-17**：`total-*` 字段恒 0（已知负结果，未改变）。
4. **MFC 并集 vs 每端口 BUM 选项位**、**iso>1 组不重放**：本波未构造 opts/多隔离组场景，仍按 gsw 笔记 §5 开放。
5. 测试脚本的 comment 粒度（p21 地址误删）建议在 13d 修正（按 address= 精确匹配）。

## 6. 证据与自检

- 证据根：`/home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod/realdevice_merge/staging/wp12/board9_wp12d/`
  - `00_preflight/`、`10_boot_verify/`、`15_xt_misc/`、`18_wg/`、`20_topology/`、`21_bridge/`、`30_tree/`、`30_tree_dl_tcp/`、`40_simple/`、`50_regress/`、`60_cleanup/`、`logs/`、`tools/`、`SUMMARY.json`
  - 串口原始日志副本：`10_boot_verify/wp12d-boot5.raw.log`（sha256 `ca38bd46…`，65,957 B）
- `SHA256SUMS.board9` 覆盖除自身外全部证据文件；生成后执行 `sha256sum -c` 全 OK。
- 本报告：`wp12_board9_wp12d_report.md`（哈希见 `SHA256SUMS.board9`）。
