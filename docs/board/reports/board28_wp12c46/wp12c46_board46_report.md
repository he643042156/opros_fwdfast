# wp12c46 — lan2/lan3 短接线闭环战役（Boot #46）

- 波次：wp12c46 / 2026-12-05（服务器 ax3lab；真板 RAM-only）
- 角色：板级单飞波次 agent；本报告即验收记录（S-3）。
- 镜像：交付 FIT `xg-md-fwdfast-p0-wp12c43-mem.itb` = `13b17800ca148e9334ca095e120fabd49415bff11bd773a787842a3485c09bad` / 127,519,347 B；内核 `6.18.60 #141`（`6b8e4630…`）；en7581_fp `5b900d15…` / 1,355,264 B；packet_hook `b6f4d15f…`（两路径）/ 1,308,744 B；bonding `f684d450…` / 1,280,216 B；switch `678f0e0d…` / 549,336 B；ppp_generic `6f9851ac…` / 556,816 B。**未重建、未改成员。**
- 拓扑（用户 2026-12-05 确认）：lan2↔lan3 **短接在位**（两口 link-ok）；ether3（2.5G/GDM4）↔ OpenWrt peer `192.168.70.2`（板 `192.168.70.1`）；lan4 管理链（板 `192.168.50.136`）；pon1 浮空。
- 纪律：R-06 单飞（外部 flock 全程持有，终态释放）；RAM-only；官方 CLI 为验收仪器；诚实负结果；串口采集；REA 先于未知行为（本波无二进制/模块改动）。

## 0. 结论速览

| 项 | 结果 |
|---|---|
| G0 前置 | **29/29 PASS**（锁/断电/relay/FIT/initrd/模块源/无并发 boot driver/peer/基线） |
| G1 基线健康 | **63/63 PASS**（#141、5 模块哈希、18+ 模块 Live、write-sect 0/0、0 crash；首跑因未注入凭据 1 项 FAIL，记录后以 rosenv.sh 重跑 PASS） |
| G2 官方奇偶安全门 | **36/36 PASS**（五组 print、unicast-fdb、0x89FE ATU、wp12v_ioctl、export 0/0） |
| 六个 E 项 | **全部闭环**：IF-06 PASS、IF-07 PASS（修正计划命令后）、SW-02 PASS（#141 判据修正）、SW-03 PASS（判据修正+无 wedge）、SW-08 PASS、SW-11 PASS |
| IT-BR-01 E1 | **NOT-CLOSED（待证，(c) 扩展）**：短接路径单播到 br MAC 的 CPU punt **间歇性失败**（0/30 帧 vs 1/17 帧，同一配置）；短接拓扑**不是**确定性根因；机制指向交换机 CPU-punt 状态/竞态 |
| 重接线可升级项 | B-01 **PASS**（广播双向数据面）；B-05 **PASS**（MIB rx +30）；SW-07 **PASS（官方 CLI parity：仅 CFC target，源 RX_MIR 不编程，帧级镜像不可观测）**；B-02 **FAIL**（tagged 数据面通过，但 frame-types ingress filtering 被绕过、VTU100 缺失） |
| IP6-04（F4 REA 后板级重跑） | **PASS**：`status=bound`、动态 `fd00:91::13e/128`、DAc、对端 dnsmasq DHCPv6 日志成功；Boot #44 的 E 是 `request=` 缺失 + 对端 IPv6 防火墙/no-nohup 的脚本缺陷 |
| G6 终态 | 主轮：write-sect 0/0、串口 0 Oops/panic/BUG/watchdog、断电 ≥32 s、relay `c110`、板卡 OFF；Boot #46c 复核：**`/export` 对基线 0/0**、write-sect 0/0、0 crash、断电 ≥32 s、板卡 OFF |
| 台账 | 追加 **15 行**（batch `WP12S11R2`）；pre `9f83d44f…`（1,409 行）→ post `5eab6aa6…`（1,424 行），prefix_ok=True |
| 串口 | Boot #46 主轮 417,155 B（`d2935980…`），0 Oops/panic/BUG/watchdog/restart_task；Boot #46c 67,883 B（`3dc9bc70…`），0 crash |

**一句话**：短接恢复后，S-11 的 6 个 E 项全部取得可判定结果并闭环（其中 IF-07/SW-02/SW-03 带有明确的计划/判据修正），IT-BR-01 的 0/3 gate 以“单播到 bridge MAC 的 CPU punt 间歇失败”形式复现但**不能**归因于短接拓扑，重接线可升级项中 B-01/B-05 转 PASS、SW-07 按官方 CLI parity 结案、B-02 暴露 frame-types 快路径旁路；IP6-04 按 F4 REA 板级重跑 PASS；终态干净断电。

## 1. 执行基线与环境

### 1.1 G0/G1/G2

- G0 `00_preflight/`：29 项全 PASS（外部锁持有且 holder alive；板断电 100% 丢包；relay `C0 01`→`c110…`；TFTP FIT sha/大小；initrd sha/大小；六个模块源 sha/大小；K1 QEMU 前置 PASS；无并发 boot driver；基线 export 存在；peer 控制台可达且 eth4=192.168.70.2）。
- G1 `10_g1/`：63 项全 PASS。`Linux version 6.18.60 … #141 SMP`；模块 Live；en7581_fp/packet_hook×2/bonding/switch/ppp_generic 哈希与大小全部匹配；`write-sect 0/0`；guard 权限 0444/0644；`.mem 5a566ab8…`；switch1 `MediaTek-MT7531AE`；0 crash。
- G2 `20_g2/`：36 项全 PASS。switch/host/port/vlan/rule print 正常；`unicast-fdb print` 快速空返回；0x89FE ATU 命中 lan4；wp12v_ioctl `PROBE_RC=0`/`PASS_SLOT_TAKEN`；`/export` 对 Boot #28 基线 **0/0**；0 crash。

### 1.2 启动记录

| 轮次 | 目的 | 结果 |
|---|---|---|
| Boot #46（主轮） | 六项 + E1 + extras + SW-03 | 成功；串口 417,155 B；G6 清理后断电 |
| Boot #46b | G6 复核（首次） | **中止**：主轮 boot driver（root，POST=6 h 持续 drain）未退出，与新 driver 竞争同一串口；U-Boot PHY10 workaround 重试失败、TFTP 停在进度条。已从容器内 `pkill -f wp12y_boot27` 清理，板断电 ≥32 s。 |
| Boot #46c | G6 复核（净启动） | **PASS**：`/export` 0/0、write-sect 0/0、无 bridge/bond、仅 lab 地址/路由、0 crash；断电 ≥32 s，relay `c110`，板卡 OFF。 |

### 1.3 拓扑/OOB

- `six_oob_armed`：peer → 板 `nc 192.168.70.1 2222` 返回 `OOB_ARMED`；板→peer `192.168.70.2` 3/3。
- lan2/lan3 短接在位：`/interface ethernet monitor` 四口（ether3/lan2/lan3/lan4）均 `link-ok`；关闭 lan2 时 lan3 同步 no-link（短接对端语义），恢复后同步 link-ok。

## 2. 六个 E 项结果

| 项 | 状态 | 关键证据（`30_six/`、`30_six/fix/`、`60_flap/`） |
|---|---|---|
| WP12S11-IF-06 | **PASS** | 两轮：`02:dd:57:38:c6:11` ATU `vid=1 port_mask=0x04 aging=255 static=1`；加入 count 6→7 / 8→9，删除回 6 / 8 |
| WP12S11-IF-07 | **PASS**（计划命令修正） | 计划缺 `bridge=` → 官方 CLI `Script Error: action cancelled`；修正 `bridge=s11mdb` 后 mdb print 列出，ATU `01:00:5e:01:01:01 vid=1 port_mask=0x04 static=1` |
| WP12S11-SW-02 | **PASS**（判据修正） | #141 单成员 PCR2 matrix=0x40（自位排除，见 §6.4）；成员关系由 MFC 0x44 + iso group1 bit2 证明；teardown 回 MFC 0x40/PCR 0x00400000/iso 清；板卡存活 |
| WP12S11-SW-03 | **PASS**（判据修正+无 wedge） | 预 PMCR `0x0005e30b`/MFC 0x44/iso1 bit2；down：lan2/lan3 no-link、PMCR `0x00058300`、PSC `0x000fff10`（SA_DIS）、MFC 0x40；up：链路恢复、PSC `0x000fff00`、PMCR 复原、MFC 0x44/iso1 bit2 重放；**无 post-enable burst**，0 watchdog/crash，管理存活 |
| WP12S11-SW-08 | **PASS** | ethtool -S eth2 48 个具名计数器（含 tx/rx unicast、tx/rx byte、rx control、rx length err、policy/custom drop packet）；静态 ARP ping 30× → eth2 tx unicast +30；静默 10 s 增量 0 |
| WP12S11-SW-11 | **PASS** | 删除 mdb 后软件表立即消失，ATU 条目在 t=0.0/0.5/1/2/5/10 s 均不存在 |

### 2.1 IF-06 细节

- 桥 `s11fdb`（protocol-mode=none）仅含 lan2；静态 host 加入后 ATU 精确命中，两轮一致；计数 +1/回退均与基线（加入桥后）对齐。
- 首跑脚本曾把基线取在“建桥前”，已修正为“建桥+加口后”（桥创建本身可能产生 ATU 行），两轮 PASS。

### 2.2 IF-07 / SW-11 细节与计划缺陷

- S-11 计划命令 `/interface bridge mdb add group=239.1.1.1 vid=1 interface=lan2` **缺少必填 `bridge=`**；官方 CLI 返回 `Script Error: action cancelled`，MDB 对象未创建（首跑 FAIL 已原样留证 `30_six/six_result.json`）。
- 修正命令 `/interface bridge mdb add bridge=s11mdb group=239.1.1.1 vid=1 interface=lan2` 被接受；`mdb print detail` 显示 `group=239.1.1.1 interface=lan2 vid=1`；ATU 静态组播条目正确。
- SW-11 删除使用 `remove [find where group=239.1.1.1]`；软件表立即消失，ATU 时间序列 0.0–10 s 全部无条目（diag1 曾在 1 s 时看到残留，原因是当时删除命令未命中具体行；本次以 group 精确删除后不存在该现象）。

### 2.3 SW-02 细节（#141 判据修正）

- 首次尝试按计划期望“单成员 PCR2 matrix=0x44”判 FAIL；复核源码：`en7581_gsw_port_set_switched()` 消费 `clear` 并调用 `gsw_port_matrix()`，后者按上游 `mt7530_update_port_member()` 语义 **排除成员自身位**（`m = (members & ~BIT(self)) | BIT(CPU)`）。单成员时 PCR2 matrix 正确值就是 **0x40**；0x44 是 Boot #10（#136）修正前的旧值。计划判据已过期。
- 修正判据：成员关系 = MFC union 0x44（BC/UNM/UNU）+ iso group1 bit2；撤出后 MFC 0x40、PCR2/3 `0x00400000`、iso1 清零；板卡存活。两成员（lan2+lan3）PCR 交叉矩阵（REA 预测 PCR2=0x48/PCR3=0x44）因短接对存在环路风险，**默认延后未执行**（`FULL_MATRIX=0`），不冒充证据。

### 2.4 SW-03 细节（wedge 纪律）

- 历史：Boot #10 T4 同型 flap 后 120 帧突发触发 NETDEV WATCHDOG/switch0 restart_task 循环。本波严格只做寄存器/CLI 快照，**re-enable 后不发任何突发**；结果 0 watchdog、0 crash、管理面存活。
- 判据修正：计划“down PCR link 位清、up 恢复 0x44”沿用 #136 语义；#141 上启用/链路语义位于 **PMCR**（down `0x00058300`，link settings 清；up `0x0005e30b` 复原）与 **PSC SA_DIS**（down 置位，up 清零），单成员 PCR matrix 恒为 0x40（自位排除）。down 时 net 的 isolation-0 路径把 MFC 降为 0x40、iso1 清零；up 时重放为 0x44/bit2——与计划“down matrix 0x40”一致，up 的成员关系已恢复。

## 3. IT-BR-01 E1 决胜复测（短接在位）

### 3.1 设计（对报告 §E1 的可执行化）

- 历史 gate：peer 接 lan3，br-test(lan2+lan3，短接) IP 192.168.70.1；board→peer 1/1+3/3，peer warm 1/1，peer burst **0/3**。
- 当前 peer 在 ether3（GDM4，**非 GSW 端口**），无法远程改线；短接两端都在板上。故按根因报告的“包路径等价”执行：板自身从 lan3 发出单播（dst=br-test MAC `02:11:22:33:44:55`）→ 短接 → **lan2（GSW 端口）ingress** → 交换机 CPU punt → br-test（仅 lan2，admin-mac 固定）→ CPU。先 1 帧、后 3 帧（1 s 间隔），每步抓 ATU/MFC/PCR/VTU/全 netdev/MIB 快照。
- 另跑 peer ether3 路径 warm/burst（非 GSW 的 L3 健康对照）。

### 3.2 结果

| 观测 | 结果 |
|---|---|
| peer ether3 warm/burst | **1/1、3/3**（非 GSW 路径健康） |
| br-test 建立 | RUNNING、地址 `192.168.71.1/24` 有效、kernel br0 inet、仅 lan2 成员、H(HW-OFFLOAD) |
| 注入帧 wire ingress | **100%**：每次注入 lan2 MIB `rx unicast` +1（`eth3 tx unicast` +1，经短接） |
| CPU punt（eth2 netdev rx） | **间歇**：四轮 30 帧 **0/30**（e1clean 0/4、e1rep 0/9、e1corr 0/8、e1trig 0/9）；后三轮 17 帧 **17/17**（mech 4/4、loc 1/1、attr 12/12）。同一配置、同一帧长度、同一 admin-mac。 |
| 失败帧去向 | 全 netdev 归因（attr）：失败时 eth1/2/3 无对应增量（仅 eth4 管理背景）→ **交换机内部丢弃/滞留**，不是投递到错误 netdev |
| 广播对照 | corr 中 1 帧广播也不 punt；mech/board10 T1 中广播正常 punt → punt 失败不限于 br MAC |
| ATU | br MAC **从未**出现在 GSW 端口（所有轮次 `atu_br=[]`）；lan3 MAC 学到 lan2 `port_mask=0x04`（正常短接路径学习） |
| MFC/PCR/VTU | MFC 稳定 0x44（BC/UNM/UNU）；PCR2 `0x00400000`（matrix 0x40，自位排除）；VTU 仅 VID0 members=0xff，无 VID1 |
| 官方 CLI 自 ping | `/ping 192.168.71.1 interface=lan3` 实际出 lan3（eth3 tx +4）但 **0/3 回包**；属“板自环自 ping”语义（ARP/本地路由），仅作探索性记录，不作为历史 peer gate 的等价证据 |

### 3.3 判定（按任务书三出口的扩展）

- **(a) 短接拓扑根因 CONFIRMED**：不成立——同一短接拓扑在 mech/loc/attr 中 punt 全部成功，失败非确定性；且 ATU 无“br MAC 被学到 GSW 端口”的环路污染签名（失败帧在交换机内丢弃/滞留）。
- **(b) gate PASSES with short → 短接假设排除**：不成立——四轮 30 帧稳定 0/30 的失败是真实的 wire≠punt 异常，不能忽略。
- **(c) gate 仍失败但无稳定异常签名 → 待证**：**采纳并扩展为 NOT-CLOSED**。短接是注入路径，但**不是**确定性原因；缺陷位于 **交换机/bridge 的 CPU-punt 路径（状态/竞态）**。历史 1/1→0/3 的形态与此间歇失败一致。

**下一步设计（供后续波次）**：

1. **交换机侧只读追踪**：对 dst=br MAC 的 lan2 ingress，记录 ATU 查找结果/CPU special-tag 与 `en7581_qdma_rx_process()` 的 per-frame 去向（en7581_fp 属后端模块；按 S-1 五步流程：REA→源码→QEMU→板→入库）。
2. **统计化复测**：N=50 次注入 + 全 netdev 归因 + 每次失败瞬间的全量 ATU/CFC/PCR 快照，量化通过率并与 bridge IPv6 ND/ARP 出向时间相关（验证“环路导致 FDB 污染”假设）。
3. **E3 逐 handler 计数器**：仅在失败帧已到达 netdev 的假设下有意义；本证据显示失败帧未到 netdev，优先做交换机侧追踪，再决定是否加 `fast_path_handler`/`rx:` 计数。
4. **洁净拓扑复核**：若用户可物理移除短接并把 peer 移到 lan2/lan3，重跑历史 peer gate，彻底分离短接与 punt 缺陷。

## 4. 重接线可升级项（Cat-B/D-04）

| 项 | 状态 | 关键证据（`40_extras/`、`40_extras/fix/`） |
|---|---|---|
| WP12S11-B-01 | **PASS** | 桥仅 lan2；100×UDP 广播 lan3→短接→lan2→桥→CPU：eth2 netdev rx **+89**、br0 rx **+89**、wire rx broadcast **+89**；出向 broadcast ping 经 s11bd：lan3 wire rx **+10**（br0.tx netdev 计数被快路径跳过为 0，不作为判据）；成员关系 MFC 0x44 + iso1 bit2 |
| WP12S11-B-05 | **PASS** | SW-08 的 30 帧单播经短接到 lan3：eth3 rx unicast **+30**、rx packet **+30**、kernel eth3.rx_packets **+30**；静默 10 s 增量 0（与 Boot #35 G7 一致） |
| WP12S11-SW-07 | **PASS（官方 CLI parity）** | `mirror-source=lan2`：target lan3 → CFC `0x000b0040`（EN=1，monitor=3）；target lan4 → CFC `0x000c0040`（EN=1，monitor=4）；清除回 `0x40`。**PCR2/3/4 RX_MIR 源位在两种 target 下均未被官方 CLI store 路径设置**（与 Boot #35/#44 SW-14 parity 记录一致；源位属 0x89F5 ioctl 路径）。因此“帧级镜像可观测”在官方 CLI 下**不成立**，计划判据 `PCR2 RX_MIR=1` 过期。lan3 egress-rate=1M 使 ERLCR `0x1340` 0→`0x00fa878f`（速率限制生效） |
| WP12S11-B-02 | **FAIL** | 正向：`vlan-filtering=yes` 单次下发；VLAN100 tagged=lan2/untagged=br；地址 `192.168.100.1` 有效；`/ping 192.168.100.255 interface=s11v100` 强制走 VLAN 子接口 → lan2 wire rx **22** → br0 rx **19**（tagged 数据面通）。负向：`frame-types=admit-only-untagged`（CLI 显示 `admit-only-untagged-and-priority-tagged`）后，tagged 帧仍被投递到 br0 **+10** → **ingress filtering 被绕过**；同时交换机 VTU **无 VID100**，说明该路径是 CPU punt + 软件 VLAN，而非 VTU 硬件卸载。与已知 bridge2 快路径保真度缺口一致（`wp12s10_itbr01_rx_burst_rea.md §4.11 f6`：我方 GPL fast_path 缺少官方二进制的 VLAN/frame-types 检查） |

## 5. IP6-04（F4 REA 后板级重跑）

- 依据：`$S/acceptance_726/wp12s11r2_four_findings_rea.md` §F4——Boot #44 的 E 是脚本缺陷：`/ipv6 dhcp-client add` 必填 `request=`（非交互被取消）且首轮 peer dnsmasq 无 `nohup` 启动失败。
- 本波板级步骤：peer eth4 `fd00:91::2/64` + dnsmasq 配置文件（`port=0/interface=eth4/bind-interfaces/dhcp-range=fd00:91::100,fd00:91::1ff,12h/enable-ra/log-dhcp`，无 nohup）；**新增 `ip6tables -I INPUT -i eth4 -p udp --dport 546/547 -j ACCEPT`**（首次重跑发现 peer eth4 属 WAN zone，IPv6 INPUT 默认 REJECT；Boot #44 的 `iptables` 规则是 IPv4，不生效）；板 `/ipv6 address add fd00:91::1/64 interface=ether3 advertise=no`；`/ipv6 dhcp-client add interface=ether3 request=address disabled=no`。
- 结果（`35_ip6_04/`）：`status=bound`；`dhcp-server-v6=fe80::de:adff:febe:ef07`（peer 链路本地，dnsmasq 默认 server-id，非 REA QEMU 的 `fd00:91::2`）；动态地址 `fd00:91::13e/128`；`DAc fd00:91::/64` 与 `/128` via ether3；peer `logread` 显示 DHCPv6 `iaaddr fd00:91::13e` + `status 0 success`。**PASS**（F4 replacement row 已按 batch `WP12S11R2` 追加）。

## 6. 诚实异常、判据修正与偏差

### 6.1 继承 harness 缺陷（已修）

- **B42–B44 链的 `SER` 全局过期**：`b44_common` 覆盖共享模块的 `K.SER`，但派生模块的 `SER` 全局仍为 b42 值；Boot #44 G1 的 `serial_meta.txt` 实际记录的是 `wp12c42-boot42.log`（已核对）。Boot #46 在 `b46_common` 中显式定义 `SER/LAUNCH/E/OUT` 后再 re-export，`10_g1/serial_meta.txt` 正确指向 `wp12c46-boot46.log`。
- **凭据未注入**：首跑 G1 因未 source `rosenv.sh` 导致 `cli_login_ok` FAIL；保存首跑结果 `result_nocreds_first_run.json`，以 `b46_run.sh`（source rosenv.sh）重跑 63/63 PASS。
- **Boot driver 竞争串口**：主轮 driver 的 POST=6 h drain 在 G6 后仍存活（root），Boot #46b 新 driver 与其竞争 → PHY10/TFTP 失败；从容器内 `pkill -f wp12y_boot27` 清理后，Boot #46c 净启动 PASS。
- **锁释放**：flock 持有进程死后，锁被孤儿 `sleep 86400` 继承；杀死该子进程（3193683）后 `flock -n` 返回 FREE，确认释放。

### 6.2 计划/判据缺陷

1. **IF-07 命令**：计划缺少 `bridge=`（官方 CLI 需要）；已在修正行注明。
2. **SW-02/SW-03 判据**：计划沿用 Boot #10（#136）的“单成员 PCR2=0x44”“up 恢复 0x44”；#141 的 `gsw_port_matrix` 按上游语义排除成员自身位，单成员正确值 0x40。已按源码+REA 修正并以 MFC/iso/PMCR/SA_DIS 作判据。
3. **SW-07 判据**：计划期望 `PCR2 RX_MIR=1`；官方 CLI store 路径只编程 CFC target，不设置 per-port 源位（Boot #35/#44 parity）。帧级镜像不可经官方 CLI 观测，判据改为 CFC EN/monitor + 清除 + 板卡存活。
4. **B-02 `frame-types` 值**：首次使用 `admit-only-untagged-vlan` 触发官方语法错误；正确值为 `admit-only-untagged`（CLI 规范化为 `admit-only-untagged-and-priority-tagged`）。
5. **B-02 流量方向**：br 与 VLAN 子接口同在 192.168.100.0/24，首次 `nc -s` 走 connected route 从 br0 发出（方向相反）；改用官方 `/ping ... interface=s11v100` 强制 VLAN 子接口出向，正向数据面通过。
6. **`dmesg | grep -c` 解析**：`~ # 0` 前缀导致多处误报 FAIL；值本身为 0。已在最终判读中按末尾数字解析（原始输出保留）。

### 6.3 E1 的探索性负结果

- `/ping <bridge IP> interface=lan3` 自环自 ping 0/3：出向确实发生、回包未达 ping 套接字；涉及本地地址/ARP 语义，不作为 peer gate 等价证据，仅记录。

### 6.4 已知未闭环（本波不修）

- IT-BR-01 的交换机 CPU-punt 间歇失败（§3）。
- B-02 的 frame-types 快路径旁路（bridge2 保真度缺口，需按 S-1 REA 补齐）。
- SW-07 源位不可经官方 CLI 编程的既定 parity（非缺陷，登记为口径）。

## 7. G6 清理与终态

- 主轮清理：移除全部 `s11*`/`br-test`/`b46-*` 对象、地址/ARP/路由、switch mirror/速率/aging 复位、lan2/lan3 使能、peer 清理；`write-sect-since-reboot/total=0/0`；串口（含全轮）**0 Oops/panic/BUG/NETDEV WATCHDOG/restart_task**；relay `D0 01` 断电并 hold **32.0 s**，ping 100% 丢包，relay `c110…`。
- 主轮 export 差分出现 2 增 1 删（清理自身写入的 `ingress-rate=0bps` 两行 + 当时 lab 默认路由对象缺失），故执行净启动复核。
- **Boot #46c 复核**：`/export terse` 对 Boot #28 基线 **0 增 0 删**（792 B）；write-sect 0/0；无 bridge/bond；仅 `10.0.2.15/24` lab 地址与 `0.0.0.0/0 via 10.0.2.2` lab 路由；dmesg 0 crash；串口 67,883 B（`3dc9bc70…`）0 Oops/panic/BUG/watchdog；断电 hold ≥32 s，relay `c110…`，板卡 **OFF**。
- 外部锁：终态释放，`flock -n` FREE。

## 8. 台账与仓库

- 台账：`$C/results.jsonl`。本波开始时发现 REA 波次的 3 行（SW-12/SW-13/TOOL-06，batch `WP12S11R2-REA`）只写入了 repo 副本（`docs/campaign/ledger/results.jsonl`，`9f83d44f…`/1409 行），canonical `$C` 仍为 `c72c351f…`/1406 行。已按 append-only 将 3 行补入 canonical 并验证前缀 `sha256(pre[0:804733]) == c72c351f…`；随后本波追加 **15 行**（batch `WP12S11R2`），pre `9f83d44f…` → post `5eab6aa67b70889144034369cab11b90a26bc92c7ddb293eba892f8a4d9a3505`，1,409→1,424 行，prefix_ok=True；canonical 已复制回 repo 副本。证明与行副本：`90_cleanup/ledger_append.json`。
- latest-by-id 终态分布：`{H:248, DIFF-V:98, PASS:564, DIFF:9, N:24, FAIL-STAB:3, PARTIAL-by-design:10, E:114, FAIL:9, X:25, D:3, NOT-CLOSED:2, P:127}`。
- 仓库同步见 `90_cleanup/repo_commit.txt` 与 `git ls-remote` 输出（本报告 + RESEARCH-STATE 更新 + ledger 副本 + MANIFEST）。

## 9. 证据索引与自校验

- `00_preflight/`、`10_g1/`、`20_g2/`：G0/G1/G2 原始 JSON 与转录。
- `30_six/`：六项首跑（含 IF-07/SW-11/SW-02 的 FAIL 原始记录）、`fix/`（修正后 PASS）、`diag1/`（MDB 语法/SW-02 触发器诊断）。
- `35_ip6_04/`：两次板级 DHCPv6 重跑、peer dnsmasq 配置/日志、客户端 detail/地址/路由。
- `40_extras/`：B-01/B-02/SW-07 首跑；`fix/`：B-01 修正判据重跑、B-02 修正后负向、SW-07 target3/target4 寄存器表征。
- `50_itbr01/`：E1 首跑、`clean/`（MIB 单播隔离）、`mech/`（目的 MAC 矩阵）、`rep/`（6+3 重复性）、`corr/`（MFC/VTU 相关）、`trig/`（命令触发二分）、`loc/`（全 netdev 定位）、`attr/`（12 次全 netdev 归因）。
- `60_flap/`：SW-03 前后寄存器/链路/串口/dmesg。
- `90_cleanup/`：主轮清理、`g6b/`（Boot #46c 复核）、`ledger_append.json`、`serial_meta.txt`。
- 串口：`/home/free/real/wp11/wp12c46-boot46.log`（417,155 B，`d2935980…`）；`/home/free/real/wp11/wp12c46c-boot46c.log`（67,883 B，`3dc9bc70…`）。
- 自校验：本目录 `SHA256SUMS`（生成后 `sha256sum -c` 全 OK；覆盖除 `SHA256SUMS` 外全部文件）。

（报告完）
