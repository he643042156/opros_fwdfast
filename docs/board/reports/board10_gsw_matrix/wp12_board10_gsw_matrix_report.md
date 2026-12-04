# WP12d B.5/B.6 桥/端口矩阵闭合验收报告（Wave 13d / board10）

- 角色：Wave 13d 板卡操作子 agent（单飞，R-06）
- 日期：2026-12-01（UTC）
- 板卡：Nokia XG-040G-MD（Airoha EN7581 / AN7581），管理口 lan4 = 192.168.50.136/24
- 实例：**Boot #5 / wp12d / kernel #136**（`6.18.60 #136 SMP Tue Dec  1 09:33:43 CST 2026`），Wave 13c 收尾后保持运行；**本波 0 次新 boot**
- 服务器：ax3lab（所有 ssh 均带 `-F C:/Users/hwb/.ssh/config`）
- 单飞锁：`/home/free/xg-040g-md/fwdfast_rea/work/cli_test_726/.lock`，03:25:21Z 获取（holder PID 742162/742156）
- 证据根：`/home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod/realdevice_merge/staging/wp12/board10_gsw_matrix/`
- 权威设计：`$S/wp12d_bridge_switch_rea.md`（§2.3/§3.2–§3.4、§5.5 E1–E5、§6.4、§8.1）
- 实现记录：`$S/en7581_fp/wp12d_gsw_matrix_notes.md`（C1–C7、§5 开放问题）
- 基线参考：`$S/board9_wp12d/`（Boot #5 后清理态，`final_export_after_release.rsc`）

## 0. 结论速览

| 项 | 结果 | 关键数字 / 说明 |
|---|---|---|
| T0 预检 | **PASS** | 锁持有；#136；imq 24（dmesg）；write-sect 0/0；export 对 Boot #5 清理基线 **0 增 0 删**；debugfs 挂载成功 |
| T1 无标签数据面 | **PASS（功能/计数）** | PCR2=0x44、PCR3/4=0x40、MFC BC/UNM/UNU=0x44；入向 br0.rx +410/400；出向 br0.tx +410/400；50 帧线缆 MIB 四向对称 52/52/52/52；线缆无 drop |
| T2 标签 VLAN 100 | **PASS（含地址缺口结论）** | kernel vlan_filtering=1；`bridge vlan show` VLAN100 tagged eth2 / untagged br0；VTU VID100 members=0x44；tagged 入向 br0.rx +140；tagged 出向 br0.tx/eth2 tx/eth3 rx = 132/132/132；CLI 广播 ping 10/10 |
| T2 地址顺序 E1/E2/E3 | **E1/E2 FAIL，E3 PASS** | VLAN 先行后地址仍 INVALID 且未入内核；disable/enable 无效；`vlan-filtering=yes` no-op 重下发后 br0 inet=192.168.100.1 成功 |
| T3 成员循环 | **PASS** | 3 轮 remove/add：离桥全 0x40/MFC 0x40/br0.rx 0/无回环反射；加回 0x44/MFC 0x44/br0.rx +106/反射重现；0 条 port-audit WARN |
| T4 管理 flap | **FAIL / 实例 wedge** | 预 0x44；down 后矩阵变 0x40（未保持，PMCR link 位清零、PSC SA_DIS）；up 后恢复 0x44、链路恢复；随后突发触发 **NETDEV WATCHDOG + switch0 restart_task 循环**，管理面丢失，内核存活、无 Oops/BUG/panic |
| T5 RSTP | **未执行** | 被 T4 wedge 阻断 |
| T6 泛洪 | **未执行（部分被 T1/T3 覆盖）** | BC 反射/非成员控制已在 T1/T3 观测；完整 T6 未跑 |
| T7 VTU 生命周期 | **部分完成** | (a) 已答：`bridge vlan remove` 不删除 VID100，残留 CPU-only 0x40；(b) 多 VID 累积未跑；(c) 最终 teardown 未到达 |
| T8 慢路径回归 | **部分完成** | T0–T4 全程无 Oops/BUG/panic、0 port-audit WARN；最后以 TX 队列 watchdog 循环结束 |
| T9 清理 | **未完成（阻断）** | 板卡不可达，无法清理/卸载 debugfs/导出 diff；**未断电、未重启**；锁已释放 |

> **硬结论**：T1–T3 的矩阵修正（C1/C2/C3-up）在板级按官方 alder 语义工作；但 **T4 管理员 flap 路径暴露了两个新问题**：(1) down 未保持成员矩阵（与 C3 down 预期冲突）；(2) flap 后突发流量触发 en7581_fp/switch0 的 TX 队列 1 watchdog 重启循环，管理面丢失。按 R-06 立即停止，未做任何恢复/断电动作；实例现场保留。

## 1. 约束与方法

- **R-06 单飞**：全程持有外部 `flock`（`cli_test_726/.lock`）；本波结束时释放；无并发 agent。
- **0 次新 boot**：未操作 relay/串口注入/断电；串口仅作只读观测（本波后期 wedge 取证时发送过 2 个 CR 作提示符探测，未做任何配置）。
- **PON R5**：所有配置只走官方 RouterOS CLI（`/interface`、`/ip address`、`/interface bridge ...`、`/interface vlan`）；compat shell（TCP 2222）只做只读观测（`/proc`、`/sys`、`dmesg`、debugfs、`ethtool -S`、`ip addr/link/route get`、`bridge vlan show`）与**测试流量生成**（busybox `nc -u`，不参与配置）。
- **PON R6**：不声称硬件 offload。本波只给寄存器/计数器证据（PCR/MFC/VTU 与线缆 MIB），数据面均在板内 CPU 终结，没有双外部主机直转/CPU-bypass 计数。
- **防环**：`br-test` 全程**只含 lan2**；lan3 始终独立；lan4（管理）从未入桥；未做任何 lan2+lan3 同桥组合。
- **流量方法说明**：本镜像 `/tool traffic-generator` 不可用（`/export terse` 报 `#error exporting "/tool/traffic-generator" (timeout)`，菜单 print 为空），故线缆路径流量用板内 busybox UDP 广播/单播生成器（源地址绑定到目标接口）并在对端端口用 `ethtool -S` 线缆 MIB 与 `br0` 计数交叉验证。由于短接线两端都在同一块板上，无法用 peer iperf 跨越线缆（peer 在 ether3，不在这条线上）；iperf 方案在物理上不适用，报告如实记录。

## 2. T0 预检（PASS）

- 锁：03:25:21Z 获取；`flock -n` 失败（= 持有），holder alive。
- 身份：管理 ping 3/3（ax3lab→.136，0.3 ms）；CLI `/system resource print` = 7.26beta7、ARM64、write-sect-since-reboot=0、write-sect-total=0；compat `uname -a` = `6.18.60 #136`；dmesg `imq: 24 devices imq0..imq23`；`/sbin/tc -V` = iproute2-7.3.0。
- 拓扑：ether3/lan2/lan3/lan4 全 `link-ok`；接口映射 eth2=lan2、eth3=lan3、eth4=lan4（管理）、eth1=ether3（peer 2.5G）。
- 基线：`/export terse` 与本波前基线、Boot #5 清理基线（board9 `final_export_after_release.rsc`）均 **0 增 0 删**。
- debugfs：initrd 未挂载；本波 `mount -t debugfs none /sys/kernel/debug` 成功，文件 `matrix/vtu/atu` 只读。
- 基线矩阵：PCR2/3/4 matrix=0x40，MFC=BC/UNM/UNU=0x40；VTU 已存在 **VID0 members=0xff、VID1 members=0x40、VID100 members=0x40**（13c 离桥后 CPU-only 残留，本波起点即非零）；ATU 空。
- 说明：预检时 board→peer、peer→board ping 失败，原因是清理态下 ether3 无 192.168.70.1 地址（不是故障）；T1 加地址后 3/3 通过。`compat_imq_24` 检查脚本的 grep 误抓了 kernel cmdline，实际 imq 24 由 dmesg 独立确认。

证据：`00_preflight/`（resource、identity、export_terse.rsc、debugfs_matrix/vtu/atu_baseline、compat_identity、link_status、peer_sanity、debugfs_mount）。

## 3. T1 IT-BR-01 无标签数据面（PASS，功能/计数）

配置（全 CLI）：`br-test` protocol-mode=none、vlan-filtering=no，仅 lan2；`vlan-filtering=no` no-op 重下发；地址 `192.168.71.1/24`@br-test、`192.168.72.1/24`@lan3、`192.168.70.1/24`@ether3。

| 观测 | 数值 |
|---|---|
| 加入后矩阵 | PCR2 `0x00440001` matrix=**0x44**；PCR3/4 `0x00400000` matrix=**0x40**；MFC `0x44444400`，BC/UNM/UNU=**0x44** |
| kernel 状态 | br0 RUNNING，`192.168.71.1/24` 入内核；eth3 无 master（lan3 未被桥接） |
| 入向 400×UDP 广播（lan3→线缆→lan2→桥→CPU） | br0.rx **+410**；eth2.rx_bytes **+576,132**；ATU 学到 lan3 MAC `02:dd:57:d4:b6:a3` 于 port_mask **0x04**（lan2） |
| 出向 400×UDP 广播（br0→桥→lan2→线缆→lan3） | br0.tx **+410**；eth2.tx_bytes **+574,492**；eth3.rx_bytes **+576,132** |
| 50 帧线缆 MIB 相控 | 入向：eth3 tx bcast 52 / eth2 rx bcast 52 / eth2 tx bcast 52 / eth3 rx bcast 52（四向对称，**入向广播被 MFC 反射回入口口**）；出向：eth2 tx 52 / eth3 rx 52；`rx drop=tx drop=0` |
| 官方 CLI 广播 ping | 入向 br0.rx +10；出向 br0.tx +10（`/ping ... interface=lan3/br-test`） |
| 突发 1500 帧（未整形） | eth2 收 1539 帧，br0.rx **949**（61.7%）；线缆 MIB rx/tx drop=0 → CPU/QDMA 侧突发丢 |
| 整形 10×150（0.15 s 间隔） | br0.rx **1546/1500（100%）** |

- **判定**：矩阵 0x44/0x40、MFC 并集、双向线缆路径、ATU 学习均 PASS；`paced` 突发的 100% 与未整形突发的 CPU 侧丢包均为真实计数，后者作为 T6/QDMA 待查项记录，不归因于矩阵修正。
- 证据：`10_t1_untagged/`（`debugfs_t1_after_join/traffic`、`result.json`、`supp2/mib_ingress50.json`、`supp2/mib_egress50.json`、`supp/paced_ingress.txt`、`traffic_*`）。

## 4. T2 IT-BR-02 标签 VLAN 100（PASS，含 E1 负结果与 E3 绕过）

配置顺序（严格 E1“过滤/VLAN 先行，再地址”）：先删 br-test 地址 → `vlan-filtering=yes` → `bridge vlan add vlan-ids=100 tagged=lan2 untagged=br-test` + `vlan-ids=1 untagged=br-test` → 再加 `192.168.100.1/24`@br-test → lan3 上建 `v100-l3`（kernel `vlan15`）+`192.168.100.2/24`。

| 观测 | 数值 |
|---|---|
| kernel VLAN | `vlan_filtering=1`；`bridge vlan show`：eth2 VLAN100（tagged）、br0 VLAN100 Egress Untagged；动态 VLAN1 untagged eth2 |
| VTU | VID100 members=**0x44**、vtag_en=1、vawd2=0x2020（13c 预期一致） |
| 矩阵 | PCR2=0x44（PCR=0x00440003）、PCR3/4=0x40、MFC 0x44 |
| **E1 地址顺序** | `192.168.100.1/24` 仍标 **I（INVALID）**，kernel br0 **无 inet** → E1 单独**不成立** |
| **E2 disable/enable 地址** | 仍 INVALID，kernel 无 inet → 无效 |
| **E3 no-op `vlan-filtering=yes` 重下发** | CLI **去掉 I 标志**；kernel br0 `inet 192.168.100.1/24` 出现 → **有效绕过** |
| tagged 入向 150×UDP（vlan15→eth3→线缆→eth2→桥→br0） | br0.rx **+140**；线缆侧 eth2 收 141 包；CLI 广播 ping 10/10（br0.rx +10） |
| tagged 出向（br0→桥 tag→lan2→线缆→eth3） | br0.tx **132**、eth2 tx **132**、eth3 rx **132**（另一次 10 帧 CLI ping 10/10）；`eth2/eth3 rx/tx drop=0` |

- **判定**：VLAN 过滤/桥转发/线缆 tagged 双向 PASS；地址缺口复现，E1/E2 无效、E3 no-op 有效（这是本波对 REA §5.5 E1/E2/E3 的直接板级答案）。
- 偏差：首次出向测试因 vlan15 与 br0 同网段（`192.168.100.0/24`）路由选中 vlan15，实际变成再次入向；后续临时删除 vlan15 地址、用 `ip route get` 确认 `dev br0` 后再测，得到干净出向数据。出向突发计数 132/150 为生成器/时隙效应，线缆 MIB 对称且 drop=0，不是转发丢包。
- 证据：`20_t2_vlan/`（`cli_bridge_vlan_t2.txt`、`kernel_bridge_vlan_t2.txt`、`debugfs_t2_after_config.txt`、`supp/workaround_states.json`、`supp2/mib_tag_egress_br0.json`、`supp2/ros_ping_tag_egress_br0.txt`）。

## 5. T3 成员循环（PASS）

3 轮 `bridge port remove lan2` → `add lan2`（br-test，vlan-filtering=no，仅 lan2），每步取 matrix/vtu/atu + 120 帧入向突发。

| 阶段 | 矩阵 | MFC | 数据面 |
|---|---|---|---|
| 离桥（3/3 轮一致） | PCR2/3/4 全 **0x40**（PCR2=0x00400001） | BC/UNM/UNU **0x40** | br0.rx **0**；线缆 eth2 仍收 120 帧（CPU-only 上送）；**无反射**（eth3 rx bcast ≤1） |
| 加回（3/3 轮一致） | PCR2 **0x44**、PCR3/4 **0x40**（对称） | **0x44** | br0.rx **+106**；反射重现（eth3 rx bcast 106） |

- 该控制实验证明：入向广播反射与 MFC 的 BC 掩码直接相关；离桥后 MFC=0x40 时反射消失，且无桥内接收。
- VTU 观测见 §7；全程 0 port-audit WARN、0 Oops。
- 证据：`30_t3_membership/`（`debugfs_t3_c{1,2,3}_{removed,readded}.txt`、`phase_c*_*.json`、`result.json`；23/23 检查 PASS）。

## 6. T4 管理 flap 与实例 wedge（FAIL / 硬阻断）

### 6.1 flap 矩阵结果

| 阶段 | PCR2 | PMCR2 | PSC2 | MFC | 说明 |
|---|---|---|---|---|---|
| 预（成员） | matrix **0x44** | 0x0005e30b | 0x000fff00 | 0x44 | link-ok |
| `disabled=yes` | matrix **0x40**（PCR=0x00400001） | 0x00058300（link 位清零） | 0x000fff10（SA_DIS 置位） | 0x40 | 桥端口仍存在（I INACTIVE），但**成员矩阵未保持** |
| `disabled=no` | matrix **0x44**（PCR=0x00440001） | 0x0005e30b | 0x000fff00 | 0x44 | 链路恢复，up 重放/重下发成功 |

- **结论**：C3 的 “down 保持矩阵” 在本板级路径**未成立**（0x44→0x40）。dmesg 同期可见 `eth2: set isolation from 1 to 0` 与桥端口 disabled/forwarding 反复切换，提示 down 期间上游 `net`/`switch.ko` 的 isolation-0 路径（0x89F4/0x89FE）可能绕过了 `set_enabled` 的保持分支；需 wp12e 做 REA 确认（不得据此判 C3 通过）。

### 6.2 wedge 过程（现场保留）

- 时间线：T4 脚本 03:58:52–03:59:23Z；`disabled/yes`→检查→`disabled/no`→链路恢复→120 帧入向广播突发（dbgsh 返回 `UDP_RC=0`，但随后的计数器快照为空）。
- 串口（只读）04:01:35Z 起观测到并可重复复现：
  - `eth2/eth3: NETDEV WATCHDOG: CPU: 0: transmit queue 1 timed out 5010/5050 ms`；
  - `switch0: tx timeout @...` → `switch0: restart_task`；
  - `br0: port 1(eth2) entered disabled/blocking/forwarding` 循环；
  - `eth2: set isolation from 1 to 0` / `0 to 1` 循环；
  - `eth4: phy link up (1000/full)` 仍出现，但管理面不可达；
  - 45 s 窗口计数：**NETDEV WATCHDOG 10、restart_task 5、set isolation 11、Oops/BUG/panic/Call trace 0**。
- 管理面：ax3lab→192.168.50.136 ping 3/3 丢（Destination Host Unreachable）；SSH `No route to host`；compat TCP 2222 timeout。
- **内核存活**（持续打印 watchdog/restart 日志），无 Oops/BUG/panic；但数据面/管理面均已 wedge。
- **处置（R-06）**：立即停止全部测试；未操作 relay、未断电、未重启、未做恢复性配置；实例按现场保留。串口取证仅只读，另发过 2 个 CR 探测登录提示符（未进入配置）。
- 触发上下文（事实）：flap 后 re-enable 成功、链路恢复，随后 120 帧入向广播突发与 watchdog 循环在时间上相邻。**根因未定**（队列 1 `stopped:1 in_transmit:0`；可能是 en7581_fp TX 环/队列状态与 switch0 restart/isolation 路径的交互），交 wp12e P0 REA。
- 证据：`40_t4_flap/`（`debugfs_t4_{pre,disabled,reenabled}.txt`、`dmesg_t4_down.txt`、`result.json`、`transcript.txt`）；`95_crash_observation/`（`serial_20s_noinput.txt`、`serial_cr_probe.txt`、`serial_45s_loop.txt`、`wedge_summary.json`）。

## 7. T7 VTU 生命周期问答（部分完成）

| 问题 | 答案 | 原始证据 |
|---|---|---|
| (a) `bridge vlan remove` 是否清理 VID100 VTU？ | **不清理**。删除后 +1 s 快照仍为 VID100 members **0x44**；随后 vf=no/端口循环后该条目变为 **CPU-only 0x40**（vawd2=0x2000），**未删除**。与 13c 结论一致并更精确：VLAN 删除本身不触发 VTU 删除；条目在后续端口/隔离状态变化时被降为 CPU-only。 | `30_t3_membership/debugfs_t3_vtu_before_vlan_remove.txt`、`debugfs_t3_vtu_after_vlan_remove.txt`、`result.json` 的 `vtu_before_remove` / `vtu_after_vlan_remove` / `vtu_final` |
| (b) 反复 add/remove 是否累积 stale VTU？ | **未完成**。本波只反复操作 VID100/成员关系：VID100 原地更新，未新增 VID 条目；起点已有 13c 残留 VID1/VID100（CPU-only）。多 VID（200/300）累积实验因 wedge 未执行，**不得下结论**。 | 同上；`00_preflight/debugfs_vtu_baseline.txt` |
| (c) 最终 teardown 是否零残留？ | **未到达**（T9 被阻断）。中间态（VLAN 已删、vf=no）残留 VID100 CPU-only 0x40 与 VID1；最终 bridge 移除后的 VTU 未取到。 | 同上；`95_crash_observation/` |

- ATU：T1 起学到 lan3 MAC 于 lan2（port_mask 0x04），作为线缆路径的独立佐证；最终 ATU 未取。
- VTU/ATU debugfs 全量扫描在本波多次完成，未触发挂死（wedge 与该扫描无直接时间关联）。

## 8. GSW 笔记 §5 开放问题的板级进展

| # | 开放问题 | 本波结果 | 状态 |
|---|---|---|---|
| 1 | MFC 并集 vs 每端口 BC/UNM/UNU option 位 | 并集写入可见：成员态 MFC BC/UNM/UNU=0x44；离桥控制 MFC=0x40。**新观测**：BC 掩码含入口口时，入向广播会被反射回入口口（50 帧：port3 tx 52 / port2 rx 52 / port2 tx 52 / port3 rx 52）；离桥（MFC=0x40）反射消失。未构造 0x89FE sub8 `set_opts` 组合场景。 | **部分回答，仍开放**（反射是否硬件应排除 ingress 需 REA/wp12e） |
| 2 | 仅重放 group 1（iso>1 组不重放） | 未构造多隔离组场景（本波只验证桥接 group 1）。 | **未回答** |
| 3 | iso_bitmap 无锁读取 | 本波多次矩阵 dump/成员变更未见瞬态混合位图导致的异常；但不能证明无竞态。 | **未回答（无负证据）** |
| 4 | VTU/ATU 全量扫描的 gsw_lock 占用 | 多次只读 vtu/atu 扫描均完成，无挂死；wedge 是 TX 队列 watchdog，与扫描无直接证据关联。 | **部分回答** |
| 5 | port->id 越界钳制 / 启动 WARN | 全程 `unexpected switch port id` **0 条**；启动审计未报 WARN。 | **部分回答（板级未见异常）** |
| 6 | 编译诊断 | 本波不构建（镜像已就绪）。 | N/A |

## 9. IT-BR-01 地址缺口（E1/E2/E3 板级结论）

- **E1（过滤/VLAN 先行，再加地址）**：失败。CLI 地址带 `I` 标志，kernel br0 无 inet。
- **E2（地址 disable/enable）**：失败，仍 INVALID。
- **E3（no-op `vlan-filtering=yes` 重下发）**：**成功**。地址变为有效，kernel `br0 inet 192.168.100.1/24`。
- 与 REA §5.3 H1（net 地址有效性/顺序状态机）方向一致：内核 bridge2 不会删地址，缺口在 RouterOS `net`/compat kroute 的状态重放；E3 相当于强制一次状态重放。建议 wp12e 将 E3 作为标准绕过并 REA `net` 的地址状态机。
- 证据：`20_t2_vlan/supp/workaround_states.json`（e1/e2/e3_noop 的 CLI+kernel 快照）。

## 10. 硬件卸载状态声明（PON R6）

- 本波**没有**声称任何硬件 offload。可复述的证据仅为：
  - 端口矩阵寄存器（PCR/MFC）按官方 alder 语义编程（0x44/0x40、MFC 并集）；
  - VTU 对 VID1/VID100 有真实编程（members=0x44），VLAN 删除/离桥后残留 CPU-only 0x40；
  - 线缆端口 MIB（`ethtool -S`）对称、无 drop。
- 这些都**不是**“硬件直转/CPU bypass”的计数证据；所有数据面均在板内 CPU 终结。IT-DP-01 直转吞吐仍为 **E（拓扑不满足，未测）**，不得写入 PASS。

## 11. 偏差、环境限制与脚本问题

1. `/tool traffic-generator` 在本镜像不可用（菜单 print 空、`/export terse` 报导出超时）；改用 busybox UDP 广播/单播生成器（仅流量，不做配置）。
2. peer iperf2 无法用于短接线路径：短接线两端（lan2/lan3）都在板上，peer 在 ether3；iperf 到板本地地址会在首跳本地交付，不经过线缆。故采用 L2 广播 + 线缆 MIB/br0 计数。
3. `busybox ping` 不支持 `-b`（13c 脚本用过但实际会报 `unrecognized option: b`）；本波改用 `busybox nc -u -b`。
4. `/sys/class/net` 的 TX 包计数存在“CPU 源帧 x2”与个别字段缺失；以 `ethtool -S` 端口 MIB（线缆级、对称、drop=0）为准。
5. 部分脚本断言阈值/解析问题（eth2.rx_packets 缺失键、132 vs 140 阈值）导致假 FAIL；原始计数与后续 supp2 已复核。
6. T2 首次出向测试受 vlan15 同网段路由影响，实际走了 vlan15（入向）；删除 vlan15 地址后重测才得到 br0 出向。
7. T0 的 peer ping 初测失败是清理态无 ether3 地址；T1 加地址后 3/3。
8. T4 的 down 矩阵与 C3 预期冲突；已按实测记录为 FAIL，不按设计文档“预期 PASS”处理。
9. 管理口 eth4 的 `/proc/net/dev` RX drop 由基线 4554 增至 5909（+1355）；未归因（实验室流量/CPU 负载/测试突发均可能），列为开放项。

## 12. 最终状态与后续

- **实例状态**：内核存活但 wedge（TX 队列 watchdog/restart 循环，管理面不可达）；**未断电、未重启、未做恢复配置**，现场保留。按 R-06，恢复（断电 ≥30 s 后上电）需由用户/下一波决策，并在 `BOARD_BOOT_LEDGER.md` 记账。
- **清理未完成**：br-test/端口/lan3 地址/VLAN 等测试对象仍在板上；debugfs 仍挂载；write-sect 最后确认值为 T0 的 0/0（本波未做 NAND/saveenv/升级；wedge 后无法复读）。
- **单飞锁**：取证与台账写完后释放（见 `tools/lock_release.txt` 与台账）。
- **wp12e 就绪性**：**不具备直接继续矩阵闭合的条件**，需先处理本次 wedge 与 down 语义；建议 wp12e 编入以下 gsw 跟进：
  1. **P0**：NETDEV WATCHDOG / eth2/eth3 TX queue 1 stall + switch0 `restart_task` 循环根因（en7581_fp TX 环/队列与 switch0 restart、admin flap、MFC 反射的交互）。串口证据：`95_crash_observation/`。
  2. **P1**：down 保持矩阵被绕过——REA `net`/`switch.ko` 链路 down 的 isolation-0/0x89F4/0x89FE 路径，确认 C3 down 分支实际调用序列。
  3. **P1**：MFC 含入口口导致的广播反射；确认硬件是否应排除 ingress，或需在掩码/选项合成中处理（关联 §5 第 1 项）。
  4. **P1**：VTU 在 `bridge vlan remove`/teardown 的清理与多 VID 累积（本波 (b)/(c) 未完成）。
  5. **P2**：E3 no-op 地址绕过正式化 + `net` 地址状态机 REA；QDMA 突发丢包（1539→949）与整形/未整形差异表征。
- **恢复建议**：若用户批准断电恢复，需先确认 relay 通道与串口身份（R-06），断电 ≥30 s，再上电进入 wp12e 镜像/实例决策；本次 wedge 的串口与 dmesg 是新的崩溃台账证据。

## 13. 证据与自检

- 证据根：`$S/board10_gsw_matrix/`
  - `00_preflight/`、`10_t1_untagged/`（含 `supp/`、`supp2/`）、`20_t2_vlan/`（含 `supp/`、`supp2/`）、`30_t3_membership/`、`40_t4_flap/`、`95_crash_observation/`、`tools/`、`logs/`
  - 本报告：`wp12_board10_gsw_matrix_report.md`
  - 校验：`SHA256SUMS.board10`（覆盖除自身外全部文件；生成后 `sha256sum -c` 全 OK）
- 自检声明：本报告所有 PASS/FAIL 均以 `result.json` 的 checks 与原始 debugfs/CLI/串口文件为准；假 FAIL（解析/阈值）已在 §11 说明；wedge 后的状态未做推测性补全；未断电、未重启、未 git。

（报告结束）
