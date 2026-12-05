# WP12S11R3 · IT-BR-01 CPU-punt 竞态统计/tracing harness（服务器侧交付）

- 文档 ID：`WP12S11R3-PUNT-HARNESS-20261205`
- 波次：wp12s11r3（2026-12-05，服务器 ax3lab；**零上板、零 flock、零 git push、零生产模块改动**）
- 角色：研究/构建子代理交付。本报告即验收记录（S-3）。
- 路径别名：
  - `$S = /home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod/realdevice_merge/staging/wp12`
  - `$W = /home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod`
  - `$K = /home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev`
  - `$R = /home/free/xg-040g-md/fwdfast_rea/work`
- 强制口径：S-10（先证据后设计）、S-5（QEMU 先行）、R-01/R-07 #4（未知行为先 REA）、R-06/S-4（板级单飞/RAM-only）。
- 交付目录：`$S/acceptance_726/punt_race/`（脚本 `scripts/`、QEMU 证据 `qemu_validation/`、可选模块 `instrument/`、本报告、`SHA256SUMS`）。

---

## 0. 结论速览

| 项 | 结果 |
|---|---|
| harness 状态 | **QEMU 全栈端到端可用**：N=50×2 臂、逐帧逐跳采集、自动统计、正/负例投递证明全部跑通 |
| QEMU 基线 | **400/400 帧 punt（100%）**；churn/steady 两臂均无 `inject_tx`/`l3_to_l2`/`cpu_punt` 丢失（硬件竞态不可复现，符合预期）；负控 4/4 报 `l3_to_l2`，证明丢失检测有效 |
| 逐跳仪器 | 已有：eth2 GSW MIB（wire）、eth2 netdev rx（punt）、ATU、MFC/PCR/PMCR/PSC/VTU、软件 FDB、br0 rx；**新增（可选、已构建）**：en7581_fp debugfs `cpu_mib`（CPU 端口 6 MIB，直接区分“交换机 punt”与“QDMA 投递”） |
| 关键仪器发现 | 板级与 QEMU 同签名：6.18 `symbol_get()` 只接受 GPLONLY 符号，packet_hook 的 `log_message` 是 `EXPORT_SYMBOL` → `br2_resolved=false`、`fp_bridge_active=0`；`/sys/kernel/fp_bridge_counter` 由 roscompat 提供且恒 `0 0 0 0`，**不能**当 bridge2 快路径计数 |
| 板级窗口 | 未执行（本波服务器侧）。Boot #47 程序已 staged：预检约 3 min、churn 臂约 22–30 min、steady 臂约 14–22 min、清理约 3 min，合计约 **42–58 min**（含 20% 余量约 50–70 min；可用 `--arms churn`/`--n 30`/`--atu-n 5`/`--no-atu` 压缩） |
| 判定 | harness 可用；IT-BR-01 机制仍 **NOT-CLOSED/待证**，但本波把“交换机 punt vs QDMA vs bridge 软件”三段的判别观测固定下来；下一步 Boot #47 按 §8 执行 |

---

## 1. 任务边界与输入

本波只做服务器侧：

1. 把 Boot #46 的间歇性 CPU-punt 失败（`$S/board28_wp12c46/wp12c46_board46_report.md` §3）转成**可重复、可统计、逐跳可归因**的 N=50×2 臂 harness；
2. 在 QEMU 全栈（官方 RouterOS 7.26beta7 用户态 + 内核 #141 + 生产 initrd）验证 harness 机制，修正脚本缺陷；
3. 从既有证据给出**判别性假说表**（每条假设必须命名确认/反驳观测）；
4. 把 Boot #47 板级窗口的脚本、步骤、时间与采集集 staged；
5. 只在 `en7581_fp`（非冻结后端）侧增加**可选只读 debugfs**；冻结模块零改动。

不做的：不碰板卡、不持板级锁、不改生产 FIT/initrd、不改 packet_hook/bridge2/switch.ko、不执行任何修复。

---

## 2. 证据基线（Boot #46 IT-BR-01 E1）

### 2.1 已确认事实

| # | 事实 | 证据 |
|---:|---|---|
| 1 | 注入侧 100% 上线：每次注入 `eth3 tx unicast +1`，lan2 线缆 MIB `rx unicast/packet +1` | `$S/board28_wp12c46/wp12c46_board46_report.md` §3.2；`50_itbr01/attr/attr_result.json` `E1a_wire_on_all=[1×12]`；`50_itbr01/rep/series1.json`、`series2.json` |
| 2 | punt 间歇：先四轮 **0/30**（e1clean 0/4、e1rep 0/9、e1corr 0/8、e1trig 0/9），后三轮 **17/17**（mech 4/4、loc 1/1、attr 12/12），同镜像、同配置、同 64 B 帧、同 admin-mac | 同上 §3.2；`50_itbr01/{clean,rep,corr,trig,mech,loc,attr}/*_result.json` |
| 3 | 失败帧去向：全 netdev 归因无对应增量（只有 eth4 管理背景）→ 帧在交换机内部丢弃/滞留，不是投递到错误 netdev | `50_itbr01/attr/attr_result.json` `E1a_failures_show_no_other_netdev`；`50_itbr01/loc/loc_result.json` |
| 4 | ATU：br MAC **从未**出现在 GSW 端口（所有轮次 `atu_br=[]`）；lan3 MAC 正常学到 lan2 `port_mask=0x04` | `50_itbr01/clean/e1clean_result.json` `E1c_br_mac_not_on_gsw_port=[]`、`E1c_lan3_mac_learned_on_lan2=[mask=4]` |
| 5 | MFC/PCR/VTU 粗粒度稳定：失败期间 MFC `BC/UNM/UNU=0x44`，PCR2 `matrix=0x40`，PMCR `0x5e30b`，PSC `0xfff00`，VTU 仅 VID0 `members=0xff`，每次前后一致 | `50_itbr01/corr/corr.json`、`corr_result.json` `E1x_mfc_stable_44` |
| 6 | 广播对照：corr 中 1 帧广播也不 punt；mech/board10 T1 中广播正常 punt → punt 失败不限于 br MAC | `50_itbr01/corr/corr_result.json` `E1x_broadcast_punt=false`；`50_itbr01/mech/case_broadcast.json`（eth2.rx +1、br0.rx +1） |
| 7 | 失败→成功切换发生在 **trig 之后、mech 之前**：trig 的 9 个触发器（bridge host print、switch host print、probe upload、reg 0x04/0x2204/0x2604 读）全部仍 0/9；mech 重新 clean+create 后 4/4 成功 | `50_itbr01/trig/trig_sequence.json`（9×punt 0）；`50_itbr01/mech/mech.json`（br_mac eth2.rx +1） |
| 8 | 官方 CLI `bridge host print detail` 里存在 `02:DD:57:D4:B6:A3 interface=lan2`（lan3 MAC 在 lan2 的软件 FDB 外挂条目），说明至少有一帧曾到达 CPU；该条目可保留 5 min | `50_itbr01/trig/transcript.txt`（host print 段） |
| 9 | 历史 gate（peer 3-ping 0/3）与本次 0/30 不是同一个现象；本波只研究“单播到 br MAC 的 CPU punt” | `$S/partial_closure/wp12s10_itbr01_rx_burst_rea.md` §0 #1/#2/#4/#5 |

### 2.2 由既有证据排除/降级的候选

- **rx 快路径必丢**：被 board→peer 3/3 与 mech/loc/attr 17/17 反证；且失败帧根本没到 netdev（`loc`）。
- **容量/NAPI/ring**：3 帧/秒级不成立（`wp12s10_itbr01_rx_burst_rea.md` §4.1/§4.2）。
- **QEMU 无 GSW 竞态**：本波 QEMU 只验证 harness 与通用层；QEMU 100% punt 不代表板级机制已复现。
- **ATU 中 br MAC 被学到 GSW 端口**：粗粒度 ATU 从未显示；但亚秒级瞬态仍未被否定（见 §7 H1）。
- **MFC/PCR 稳定**：粗粒度快照稳定；但失败瞬间（帧后立即）仍可能不同（见 §7 H2/H5）。

---

## 3. 逐跳链路与可观测性

### 3.1 链路

```
[板内注入 UDP/静态 ARP] 
   eth3 tx (lan3) ──线缆短接──> lan2 wire ingress (GSW port 2)
        │                               │
        │  (1) 发送侧                    │  (2) GSW 入向 MIB + ATU 查表
        ▼                               ▼
   eth3 tx_packets                 eth2 MIB "rx unicast/packet/drop"
   (K1)                            ATU: dst=br MAC? 命中→某口 / miss→UNU flood
                                        │
                                        │  (3) CPU-tag/punt 决策（MFC UNU_FFP、PCR/PMCR、
                                        │      CPU port 6 special tag）——没有现成计数
                                        ▼
                                   CPU port 6 (switch1-cpu)
                                        │  (4) QDMA RX ring → NAPI
                                        ▼
                                   eth2 netdev rx_packets（punt 的软件边界）
                                        │  (5) packet_hook → bridge2
                                        ▼
                                   br_handle_frame / fast_path_handler
                                        │  (6) 本地投递
                                        ▼
                                   br0 / IP 栈（慢路径 br0.rx；快路径不计 br0.rx）
```

### 3.2 每跳的现成观测（板级）

| 跳 | 机制 | 现成观测 | 命令/路径 | 语义与注意 |
|---|---|---|---|---|
| 1 | 注入发送 | `eth3.tx_packets`（kernel） | `/sys/class/net/eth3/statistics/tx_packets` | 只能证明“本机发了”，不能证明线上；b46 同时用 `ethtool -S eth3` 的 `tx unicast` |
| 2 | lan2 线缆入向 | GSW port2 MIB | `ethtool -S eth2`：`rx unicast`、`rx packet`、`rx drop`、`policy drop packet`（MIB 91 ARL drop）、`custom drop packet`（MIB 92 ingress drop） | 板级 b46 用 `rx unicast/packet` 作 wire 真值；QEMU 无此 MIB |
| 2 | ATU/FDB 查表 | debugfs `atu` | `cat /sys/kernel/debug/en7581_gsw/atu` | C5 有界快照；只给当前表，不给亚秒瞬态 |
| 2 | 洪泛/矩阵 | debugfs `matrix` | `cat /sys/kernel/debug/en7581_gsw/matrix` | 输出 MFC/BC/UNM/UNU、每口 PCR/PMCR/PSC；ATU 快照同源 |
| 2 | VLAN | debugfs `vtu` | `cat .../vtu` | b46 仅 VID0 members=0xff |
| 3 | CPU punt 决策 | **无现成计数**；间接：CPU port 6 MIB | 可选新 debugfs `cpu_mib`（本波已构建） | 见 §4.3；未加载时该字段为空 |
| 4 | QDMA 投递 | `eth2.rx_packets`（kernel netdev） | `/sys/class/net/eth2/statistics/rx_packets` | b46 的 punt 主判据；注意与背景流量叠加（见 §5.4） |
| 4 | QDMA 失败原因 | `en7581_txrx_stats.rx_drops[]`、refill 静默 break、`RXn_NO_CPU_DSCP` | `$W/en7581_fp/en7581_txrx.h:55-65`、`en7581_ring.c:186-228`、`en7581_qdma.c:281-320`、`en7581_regs.h:548-563` | 现有 debugfs 未暴露 refill 失败/NO_CPU_DSCP 计数；E5 建议项 |
| 5 | bridge 软件接收 | 软件 FDB 学习；`br0.rx_packets`（仅慢路径） | `bridge fdb show br br0`；`/sys/class/net/br0/statistics/rx_packets` | 快路径投递**不**增 br0.rx（`$K/net/bridge/br_input.c:45-51`、`fast_path.c:494-505`）；软件 FDB 学习是更稳的“到过 bridge”信号 |
| 5 | packet_hook/bridge2 计数 | `/sys/kernel/fp_bridge_active`、`/sys/kernel/fp_bridge_counter` | 同名 sysfs | **不可用**：`fp_bridge_active=0`；`fp_bridge_counter` 恒 `0 0 0 0`（roscompat 提供，非 bridge2）——见 §4.2 |
| 6 | 本地投递 | br0.rx（慢路径）/ UDP 监听 | QEMU 用 raw frame + UDP listener 证明；板级可选 raw injector | b46 的 `ping` gate 读 ICMP 回包；harness 用 FDB/UDP 观测 |

### 3.3 结论：已有计数够不够？

- **够用来判“punt 是否发生”**：`lan2 wire MIB` vs `eth2 netdev rx` 的配对是 b46 已经验证过的决定性边界（wire +1、punt 0 = 帧未到 CPU）。
- **不够用来分“交换机 punt 还是 QDMA 丢弃”**：两者都表现为 wire +1、netdev 0。需要 CPU 端口 6 MIB（交换机侧 punt 计数）或 QDMA refill/NO_CPU_DSCP 计数（CPU 侧丢弃）。
- **不够用来判“bridge 软件是否收到”**：`br0.rx` 只覆盖慢路径；`fp_bridge_counter` 不可用。软件 FDB 学习探针（删除源 MAC 后看是否重新学习）是现成、逐帧、内容相关的替代观测。
- 因此本波新增的唯一硬件侧仪器是 **en7581_fp `cpu_mib`**（§4.3）；QDMA 侧仍建议按 E5 增加 refill/NO_CPU_DSCP 计数（§4.4）。

---

## 4. 仪器设计

### 4.1 板级采集分层

**每帧（轻量，紧窗口）**：
- kernel netdev：inject/port/mgmt/br 的 `rx_packets/tx_packets/rx_bytes/tx_bytes/rx_dropped/tx_dropped`；
- port MIB：`ethtool -S eth2` 全部命名计数（至少 `rx unicast`、`rx packet`、`rx drop`、`policy drop packet`、`custom drop packet`）；
- 软件 FDB：`bridge fdb show br br0`（源 MAC 是否在 port 上）；
- `fp_bridge_counter`/`fp_bridge_active`/`fp_allowed` 第 14 行；
- 可选 `cpu_mib`（若加载了 §4.3 模块）。

**每迭代（重量）**：在首帧前、末帧后各一次 `atu` + `matrix`（含 MFC/PCR/PMCR/PSC/VTU）；失败帧后立即追加一次（不等到迭代末）。

### 4.2 已发现的计数陷阱（板级与 QEMU 同签名）

1. **`symbol_get()` 的 GPLONLY 限制**：`$K/kernel/module/main.c:1442-1456` 在 `fsa.license != GPL_ONLY` 时直接返回 NULL 并打印
   `failing symbol_get of non-GPLONLY symbol %s`。packet_hook 的 `log_message` 是
   `EXPORT_SYMBOL`（`$W/packet_hook/log.c:236`），不是 GPL。
2. bridge2 的 `br2_symbols_get()` 把 `log_message` 纳入 `br2_resolved` 的必要条件
   （`$K/net/bridge/fast_path.c:118-184`，`BR2_SYM_GET(log_message,...)` 在 :170；`br2_fast_path_available()` 在 :181 只看 `br2_resolved`）。
   因此 `br2_resolved=false`，`fp_bridge_active=0`，xmit 快路径 op 不安装。
3. **板级串口实证**：Boot #46 串口 `wp12c46-boot46.log` 第 1564/1611/1645/1720/1893/1973/… 行反复出现
   `failing symbol_get of non-GPLONLY symbol log_message.`（同文件内 `90_cleanup/serial_boot46_main.log` 对应行）。
   QEMU 在创建 bridge 后同签名（本波 QEMU 主运行 console 有 51 条
   `failing symbol_get of non-GPLONLY symbol log_message.`，0 crash；
   证据 `qemu_validation/run_20261205T062709Z/post_crash_scan.txt`、`console.log`）。
4. `/sys/kernel/fp_bridge_counter` 在本镜像由 **roscompat.ko** 提供（dmesg：`roscompat: openflow/mpls fp counters + arpn/proc ready; shared fp_* owned by packet_hook/bridge`），
   实测恒 `0 0 0 0`；bridge2 自己的 `bridge_counter_show`（`fast_path.c:543-558`）因同名 group 创建失败/被占用而不可见。
   **结论**：该文件不得作为 bridge2 快路径计数或 punt 判据。
5. `br0.rx_packets` 只统计慢路径（`br_pass_frame_up → dev_sw_netstats_rx_add`），快路径 rx 重注入绕过；
   b46 的“单播到 br MAC 不看 br0.rx”口径仍然成立。

> 影响：本 harness 的 punt 主判据只用 `port netdev rx`（板级 eth2 / QEMU eth0）与 wire 真值的配对；
> `fp_*` 只作为“环境签名”记录，不参与成功/失败判定。

### 4.3 新增可选仪器：en7581_fp `cpu_mib`（已构建，未上板）

**目的**：直接读 MT7531 CPU 端口（GSW port 6，官方 CLI 名 `switch1-cpu`）的 MIB，得到“交换机实际交给 CPU 的帧数”。
它把 b46 无法区分的两段拆开：

- CPU 端口 `rx_packet` +1 而 `eth2 netdev rx` +0 → **QDMA/软件侧丢**（H3 方向）；
- CPU 端口 `rx_packet` +0 而 lan2 wire +1 → **交换机 punt 决策/矩阵/ATU 丢**（H1/H2/H5 方向）。

**实现**（`instrument/wp12s11r3_cpu_mib_debugfs.patch`，只改 `en7581_gsw.c`）：
- 新增只读 debugfs 文件 `/sys/kernel/debug/en7581_gsw/cpu_mib`；
- 读取 `gsw_mib_read(fp, EN7581_GSW_CPU_PORT, ...)` 的 RX_UNICAST/RX_MULTICAST/RX_BROADCAST/RX_DROP/TX_UNICAST/TX_DROP/RX_BYTES/TX_BYTES；
- 输出 `cpu_port`、`cpu_rx_packet`、`cpu_rx_unicast`、`cpu_rx_multicast`、`cpu_rx_broadcast`、`cpu_rx_drop`、`cpu_tx_unicast`、`cpu_tx_drop`、`cpu_rx_byte`、`cpu_tx_byte`；
- 无寄存器写、无导出符号变化、无 ABI 变化；`vermagic=6.18.60 SMP mod_unload aarch64` 与生产模块一致；
- 构建基线：`$W/en7581_fp_work_lag`（生产 `en7581_fp.ko=5b900d15…` 的源树）；构建时用
  `KBUILD_EXTRA_SYMBOLS="$W/switch/Module.symvers $W/phy_helper/Module.symvers $W/packet_hook/Module.symvers"`；
- 构建产物：`instrument/en7581_fp_cpumib.ko = c4e76bd39cfeb2885daa818f4a1fbcb02cab6f2c6c228585c6904fc6bd483e09` / 1,368,208 B；
- 构建后已恢复并核验 `$K/Module.symvers = 8d6da9db…`（单模块 modpost 会改写 symvers）。

**是否需要 S-1**：不需要。`en7581_fp` 是后端模块（非冻结层）；本改动只加只读 debugfs。
**上板方式（可选）**：Boot #47 若已有新 initrd/FIT，可把 initrd 内 `ros/en7581_fp.ko` 换成该件（保留生产件回滚）；
若 bridge2-fix 波次不重建 initrd，则跳过本模块，harness 自动把 `cpu_mib` 字段置空，不影响主判据。
**不建议运行时 `rmmod en7581_fp`/`insmod` 替换**：switch.ko 依赖它，热替换可能触发 switch 状态重置/WEDGE，且会把“竞态状态”清掉；只做 initrd 成员替换。

**待证**：CPU 端口 MIB 的 RX 计数是否确实包含“trap 到 CPU 的帧”而不只包含 CPU 口主动发出的帧；需 Boot #47 用成功帧做一次正向标定（成功注入后 `cpu_rx_packet` 应 +1）。若正向标定不成立，该仪器降级为参考，不作为判据。

### 4.4 QDMA 侧建议（E5，未实现）

若 `cpu_mib` 正向标定成立且失败时 `cpu_rx_packet +1 / netdev 0`，则需 QDMA 侧计数：
- `en7581_ring.c` refill 分配/映射失败（当前静默 `break`，`en7581_ring.c:186-228`）；
- `en7581_qdma.c` IRQ 读 `RXn_NO_CPU_DSCP`（当前只处理 RX_DONE，`en7581_qdma.c:281-320`）；
- 每 ring processed/empty。
这些都在 `en7581_fp`（非冻结），但本波不实现，避免在竞态未定向时扩大改动面。若后续涉及 `packet_hook/skb_bin.c` 的 64 KiB 类解耦，仍需 S-1。

---

## 5. 统计 harness

### 5.1 脚本与职责

| 文件 | 职责 |
|---|---|
| `scripts/punt_harness.py` | 主 harness：发现接口、建/拆桥、逐帧注入与采集、两臂、分类、统计、`summary.{json,md}` |
| `scripts/punt_cli.py` | 官方 CLI（sshpass/ssh pty，端口可配）与 dbgsh（TCP 2222，D_BEGIN/D_END） |
| `scripts/punt_relay.py` | QEMU 专用 L2 relay：A（lan3 侧）→B（lan2 侧），按 dst MAC 过滤，精确计数，pcap，UNIX 控制口（raw 注入） |
| `scripts/punt_delivery.py` | QEMU 专用端到端投递证明：raw 帧（dst=br MAC、dst IP=br IP、UDP）→ 桥内 UDP 监听；正/负例 |
| `scripts/qemu_stack.sh` | 私有 QEMU 全栈（#141 + 生产 initrd + 3 个 virtio NIC + relay），exact-PID start/stop |
| `scripts/run_qemu_validation.sh` | QEMU 验证驱动：环境证据 → N=50×2 → FDB 探针 → 投递证明 → 崩溃扫描 → 归档 |
| `scripts/run_negative_control.sh` | QEMU 负控：relay drop-match，验证 harness 能报 `l3_to_l2` 丢失 |
| `scripts/qemu_summarize.py` | QEMU 运行目录的中文 markdown 汇总 + 运行目录 `SHA256SUMS` |
| `scripts/board_preflight.py` | Boot #47 只读预检（链路/短接/无残留/fp_allowed/GSW debugfs/MIB/模块/崩溃） |
| `scripts/board_run.sh` | Boot #47 板级运行器（校验外部锁已持有；不取/不放锁；两臂 + 事后证据 + 清理） |
| `scripts/punt_probe.py` / `punt_smoke.py` | 环境探针与 N 小样本冒烟（保留作复现） |

### 5.2 两臂

- **churn（A 臂）**：50 × [clean → 建桥（**逐字复刻 Boot #46**：`name=br-test protocol-mode=none auto-mac=no admin-mac=02:11:22:33:44:55`）→ `bridge port add bridge=br-test interface=lan2` → `ip address add 192.168.71.1/24 interface=br-test` → `ip address add 192.168.72.1/24 interface=lan3` → `ip arp add 192.168.72.9 mac-address=02:11:22:33:44:55 interface=lan3` → wait 3 s → 1 帧预热 + 3 帧突发（1 s 间隔）→ 拆桥/地址/ARP]。
  该臂对应“0/30 → 17/17 的创建顺序敏感性”。
- **steady（B 臂）**：建桥一次，50 ×（1+3 帧），不拆桥。该臂对应“同桥运行期的时间/状态漂移”。

### 5.3 每帧序列（时间关键）

1. （板级，可选）删除源 MAC 的软件 FDB 条目：`bridge fdb del <src> dev <port_kdev> master`；
2. 取一次 “bundle”：/sys 计数 + FDB + fp + 可选 `cpu_mib`，随后 `ethtool -S <port>`；
3. 在同一条 dbgsh 命令里：后台启动 `busybox dd | busybox nc -u -w 2 -s 192.168.72.1 192.168.72.9 5233` → `sleep 0.4` → 再取 bundle → kill nc；
4. 板级每迭代首帧前/末帧后各一次 `atu`+`matrix`；失败帧后立即追加一次 `atu`+`matrix` + `dmesg tail`。

**为什么放在同一条 dbgsh 命令**：把 nc 的 2–4 s 收尾与采集解耦，把 pre/post 窗口压到约 0.4–0.8 s，降低背景流量（Boot #46 的 attr 轮里每第 3 帧出现 `eth2.rx +9`，其中 8 帧是背景，正是窗口太宽导致）。

### 5.4 分类与噪声

- `wire_left`：inject netdev tx ≥1（QEMU 还要求 relay `A_match` ≥1）；
- `wire_seen`：port MIB `rx unicast/packet` ≥1（QEMU 用 relay `B_injected` ≥1）；
- `punt`：port netdev `rx_packets` ≥1；
- `hop`：`inject_tx`（没发出去）→ `l3_to_l2`（线上没到 lan2）→ `cpu_punt`（到线但没 punt）→ `delivered`（punt 成功）；
- `noisy`：`punt > max(1, wire_seen_n)`，提示背景叠加；统计分析同时给原始与“期望 1 帧”口径；
- `fdb_src_present`：删除后重新学到 = bridge 软件收到过该源 MAC 的帧（内容相关、不受广播背景影响）；
- `cpu_mib_delta`：若仪器存在，记录 `cpu_rx_packet` 等逐帧 delta。

### 5.5 自动统计输出

- `frames.jsonl`：逐帧全记录（含 raw probe 输出、MIB 全量、ATU 快照引用）；
- `iterations.jsonl`：逐迭代 setup/teardown/4 帧/耗时；
- `summary.json` / `summary.md`：每臂 n_iters、n_frames、punt ok/rate、Wilson 95% CI、首失败迭代、hop 计数、逐帧索引成功率、MIB drop 增量、FDB 命中帧数、ATU 统计（br MAC 是否在 GSW 口/CPU、源 MAC、MFC/UNU、PCR/PMCR/PSC 直方图）、可选 cpu_mib 合计、noisy 帧数；
- `transcript.log`：全部 CLI/dbgsh 命令与输出。

---

## 6. QEMU 机制验证（S-5）

### 6.1 环境

- 私有 QEMU `-M virt -cpu cortex-a53 -m 2048 -smp 2`，内核 `#141`（`Image.gz-k141 = 6b8e4630…`），DTB `7c1859f6…`，生产 initrd `fc1a9c71…` / 110,283,124 B（官方 RouterOS 7.26beta7 用户态 + LeverB `.mem`）；
- 三个 virtio NIC：`ether1`（注入，orig-MAC `52:54:00:12:35:11`，当前 MAC 被官方 net 改写为管理 MAC `52:54:00:12:34:56`）、`ether2`（桥端口，`52:54:00:12:35:12`）、`ether3`（管理）；
- host relay：guest `ether1` → TCP A → relay → TCP B → guest `ether2`，按 dst=`02:11:22:33:44:55` 过滤；relay 同时记录 A 接收、B 注入、B 反向背景与 pcap；
- 启动参数去掉了 `ros.novirtiotest=1`（该参数会把全部 virtio NIC 改成管理 MAC，三 NIC 拓扑无法区分；已在 `qemu_stack.sh` 中默认剥离）。
- 本波**未加载** C4 的 RAM-GSW scaffold；QEMU 的 GSW 语义不参与判据，`atu/matrix/cpu_mib` 在 QEMU 一律 N/A。

### 6.2 结果（N=50×2）

| 臂 | 迭代 | 帧数 | punt ok | Wilson 95% CI | 首失败迭代 | hop 计数 |
|---|---:|---:|---:|---|---:|---|
| churn（50×建/拆桥） | 50 | 200 | **200（100%）** | `[0.9812, 1.0]` | 无 | `{"delivered": 200}` |
| steady（单桥 50×1+3） | 50 | 200 | **200（100%）** | `[0.9812, 1.0]` | 无 | `{"delivered": 200}` |
| FDB 学习探针（附加） | 3 | 12 | 12（100%） | — | 无 | `{"delivered": 12}`；FDB 学习 12/12 |
| 负控（relay drop-match） | 1 | 4 | 0（0%） | — | 1 | `{"l3_to_l2": 4}`；FDB 学习 0/4 |

- 两臂 `by_frame_index` 全为 `[50,50]`（预热帧与 3 突发帧均 100%）；`noisy_frames=0`；`fdb_present_frames=200/200`（每臂）。
- harness 总耗时 **26 min 25 s**（churn 900.9 s + steady 667.0 s，含发现）；driver 含 FDB 探针/投递/归档约 28 min。
- `cpu_mib_available=false`（QEMU 无 GSW）；`cpu_mib_rx_packet_sum=0` 为 N/A，不是“未 punt”。
- 证据：`qemu_validation/run_20261205T062709Z/harness/{summary.json,summary.md,frames.jsonl}`。

### 6.3 端到端本地投递证明

- 正例：raw 帧（dst MAC=`02:11:22:33:44:55`，dst IP=`192.168.71.1`，UDP 5555，payload `PUNTDELIVERY-S11R3`）经 relay 控制口注入 guest `ether2`；guest 内 `br0` 的 UDP 监听收到该 payload；`eth0.rx +1`、`br0.rx +1`。
- 负例：同帧但 dst MAC=`02:00:00:00:99:99`（未知单播）；`eth0.rx +1`、`br0.rx +0`，监听未收到。
- 结论：QEMU 通用层（virtio → bridge 慢路径 → IP 栈）投递成立；正例/负例由 `$S/acceptance_726/punt_race/qemu_validation/run_*/delivery/delivery_result.json` 留证。

### 6.4 FDB 学习探针

- 删除 `52:54:00:12:34:56 dev eth0 master` 后注入：N=1 验证 4/4、N=3 运行 12/12 帧重新学到 → 探针可用。
- 注意：iproute2 删除动态 FDB 条目必须带 `master`；不带时返回 ENOENT 且条目保留（本波修正，已写入脚本）。

### 6.5 QEMU 侧的通用层发现

1. **`fp_bridge_active=0` / `fp_bridge_counter=0 0 0 0`**：与板级同签名（§4.2）。QEMU 的 `eth0.rx`/`br0.rx` 证明帧走慢路径，快路径未参与；这本身是移植保真度问题，不是本波修复对象。
2. **ATU/MFC/PCR/VTU 全部 N/A**：QEMU 无 EN7581 GSW；harness 显式记录 `gsw_debugfs=false`，不伪造。
3. **官方 net 的 MAC 改写**：`ether1` 的当前 MAC 被改成管理 MAC，`orig-mac-address` 保留 `52:54:00:12:35:11`；harness 用 orig-mac 发现注入口，用当前 MAC 作为源 MAC。
4. **relay 计数语义**：`B.frames` 是“从 guest lan2 侧收到”，不是“注入到 guest”；本波修正为独立的 `B.injected`，避免把 bridge 出向背景当 wire_seen（已在 QEMU N=2 的异常中实证）。relay 日志原先把两个方向都打成 `A>B`，本波修正为按接收端标注（`A>B`/`B>A`）；统计值不受影响。**主运行归档的 relay.log 仍是旧标签**，以 `relay.stats.json` 的 `A.match`/`B.injected` 为准；负控运行使用修正后的标签。
5. **`fp_allowed` 格式**：本镜像为 `14: 1 0`，不是 `14 1`；harness 用 `s/^14: //p` 解析。
6. **QEMU 无法制造 `wire_seen=1, punt=0`**：virtio 一旦收到帧就计入 port netdev rx，所以 `cpu_punt` 分类分支**只能在板级验证**；QEMU 的负控（relay drop-match）只覆盖 `l3_to_l2`（见 §6.7）。

### 6.6 时间

- N=2 冒烟：churn ~18 s/iter、steady ~11 s/iter；N=50×2 实测 **26 min 25 s**（churn 900.9 s + steady 667.0 s，含发现；driver 含 FDB/投递/归档约 28 min）。
- 板级预计更慢（ATU/matrix 与 CLI 开销），见 §8.3。

### 6.7 负控（loss detection）

- 方法：第二套私有 QEMU（端口 19240/19241、22494/22422），relay 置 `--drop-match`：匹配 A 帧只计数、不写入 guest `lan2`；harness 跑 steady 1 迭代（1+3 帧）。
- 结果：`frames_ok=0`、`hops={"l3_to_l2":4}`、`first_failure_iter=1`、`fdb_present_frames=0`（4/4 未学习）→ **丢失检测与 FDB 探针负向路径均成立**。
- 覆盖边界：QEMU 只能制造 `wire_left=1, wire_seen=0`（`l3_to_l2`）；`wire_seen=1, punt=0`（`cpu_punt`）需要真实 GSW，只能板级验证。
- 证据：`$S/acceptance_726/punt_race/qemu_validation/negative_control_20261205T065553Z/`（`harness/summary.json`、`negative_result.json`、`SHA256SUMS`）。

---

## 7. 判别性假设表（按证据排序）

> 每条假设都必须给出“确认观测”和“反驳观测”；没有观测的假设不进入板级判据。失败帧的“失败瞬间”
> 指 `cpu_punt` 分类帧的 `full_fail` 快照（帧后立即的 ATU/MFC/PCR/PMSC/CPU MIB）。

| # | 假设 | 支持证据 | 确认观测（板级） | 反驳观测 | 优先级 |
|---:|---|---|---|---|---|
| H1 | ATU 瞬态：br MAC（或其 FID/VID 变体）在失败窗口被学到某个 GSW 端口，帧按已知单播转发而非上送 CPU | b46 的失败→成功切换发生在 clean+create 之后（trig 0/9 → mech 4/4）；board7 有“单播回程被环路端口吸走”先例 | 失败瞬间 `atu` 出现 `02:11:22:33:44:55` 且 `port_mask ∈ {0x04,0x08}`；同时 CPU MIB 0、wire +1 | 50 次失败/成功快照中 br MAC 始终不在 GSW 口；成功帧与失败帧的 ATU 完全一致 | 中高 |
| H2 | CPU 端口/矩阵瞬态：lan2 PCR matrix 或 CPU port 6 PCR/PMCR/特殊 tag 在失败窗口丢失 CPU 位 | 失败帧从未到 netdev；MFC/PCR 粗粒度稳定但亚秒瞬态未测；create/destroy 是最可疑的重编程时机 | 失败瞬间 `port2.matrix` 不含 0x40，或 `port6.pcr/pmcr/psc` 与成功基线不同；CPU MIB 0 | 失败瞬间 `port2.matrix=0x40`、`port6.*` 与成功基线逐位一致 | 高 |
| H3 | QDMA 侧：交换机已 punt，但 RX ring 无描述符/refill 失败，帧在 QDMA 丢弃 | Boot #46 大突发 61.7% 的 ring/refill 机制已确认（wp12s10 §4.1/§4.6）；churn 下 ring/NAPI 状态可能未恢复 | CPU MIB `cpu_rx_packet +1` 而 `eth2 netdev rx +0`；E5 计数 refill_fail/NO_CPU_DSCP >0；MemFree 低 | 失败瞬间 CPU MIB `cpu_rx_packet +0`（交换机根本没 punt） | 中（需 cpu_mib） |
| H4 | SA 学习抑制/SA_DIS：失败窗口 PSC SA_DIS 置位或源 MAC 未学，未知单播处理改变 | b46 的 PSC 粗粒度 `0xfff00` 稳定；SW-03 记录 down 时 PSC `0xfff10`（SA_DIS） | 失败瞬间 `port2.psc` 的 SA_DIS 位=1，或源 MAC 在 ATU 缺失而成功帧存在；失败与 bridge create 顺序相关 | PSC 稳定 `0xfff00`，源 MAC 学习在失败帧同样存在 | 中低 |
| H5 | MFC/UNU flood 位瞬态：UNU_FFP 短暂缺 CPU 位（0x04/0x00），未知单播不再送 CPU | 失败帧的 br MAC 不在 ATU，理论上应走 UNU flood；MFC 粗粒度 0x44 稳定 | 失败瞬间 `UNU_FFP != 0x44`（典型 0x04/0x40）；CPU MIB 0 | 失败瞬间 MFC/UNU 恒 0x44；成功/失败无差异 | 高 |
| H9 | 交换机 punt 状态的初始化/顺序：bridge create/destroy 把 CPU punt 编程留在错误/未完成状态；某个后续 create 收敛 | b46 首轮 0/30、后轮 17/17；trig 0/9 → mech 4/4（中间有一次 clean+create） | churn 前 k 迭代失败、之后全成功；翻转迭代的 ATU/MFC/PCR/PMVC 快照出现寄存器变化；steady 臂不再失败 | 失败在 50 次 create 中随机分布、无翻转点；或 steady 臂同样失败 | 高 |
| H6 | 注入侧/栈：静态 ARP 失效、源 IP/路由变化、接口 MAC 变化，帧未按 dst=br MAC 出 lan3 | b46 wire 100%，基本排除；但 churn 多次改地址/ARP 可能引入 | `eth3 tx` 0，或 lan2 wire 0；QEMU relay `A_match` 0 | `eth3 tx +1` 且 lan2 wire +1（= b46 已证） | 低（已被 b46 强反证） |
| H7 | bridge 软件/packet_hook：帧已 punt，但在 `fast_path_handler`/内层 dispatch/slow 路径丢掉；br0.rx/FDB 不增长 | `loc` 已证失败帧没到任何 netdev；fast path 计数不可用 | CPU MIB +1 且 `eth2 netdev rx +1`，但软件 FDB 不学、br0.rx +0；E3 per-handler 计数为 0 | 失败帧 `eth2 netdev rx 0`（根本没到软件层）；成功帧 FDB 学习正常 | 低（对 0/30 已被 loc 排除；对“punt 成功但未投递”子类保留） |
| H8 | 历史 peer/neighbor 状态（1/1→0/3） | 老 gate 的候选；与本次 0/30 不是一个现象 | peer neigh MAC 变化、board br0 MAC 变化 | 本波拓扑为板内自注入，不涉及 peer；历史记录保留 | 仅历史，不进入本次判据 |

**排序逻辑**：H9（初始化/顺序）直接解释 b46 的“先坏后好”切换，优先级最高；H2/H5 是“交换机 punt 决策”的最短机制解释；H1 需要亚秒 ATU 瞬态（b46 粗粒度从未见到）；
H3 是“已 punt 但 QDMA 丢”，必须由 `cpu_mib` 的 CPU 端口 +1 与 netdev 0 的组合确认；
H4 的 PSC 粗粒度稳定；H6/H7 对 0/30 已被 wire/netdev 证据排除；H8 不属于本现象。

**harness 如何区分**：
- 失败帧 `wire_seen=1, punt=0` + `cpu_mib.cpu_rx_packet=0` → H1/H2/H4/H5（交换机 punt 前）；
- 失败帧 `wire_seen=1, punt=0` + `cpu_mib.cpu_rx_packet=1` → H3（QDMA/软件）；
- 失败帧 `wire_seen=1, punt=1, fdb_src_present=false, br_rx=0` → H7（bridge 软件/快路径）；
- `first_failure_iter` 在 churn 臂集中在 create 后的前几帧 vs steady 臂随机出现 → 创建顺序/状态复位 vs 运行期漂移；
- 若 churn 臂 0 失败而 steady 臂出现失败 → 不是 create 竞态，而是桥运行期状态；
- 若 churn 臂在某个迭代后“翻好”并保持（类似 b46 trig→mech）→ 记录该迭代的完整 ATU/MFC/PCR 快照，作为状态翻转签名，支持 **H9（初始化/顺序）**；
- 若失败在 churn/steady 两臂随机分布、无翻转点 → 运行期竞态，按 `cpu_mib`/ATU/MFC 组合落到 H1/H2/H5/H3。

---

## 8. Boot #47 板级窗口

### 8.1 前置（必须全部满足）

1. Boot #47 单飞锁已由 boot driver 持有；`board_run.sh` 只校验不取锁（`flock -n <lock> -c true` 成功 = FREE → 拒绝运行）。
2. bridge2-fix 门已完成；镜像/模块哈希记录（若与 #141/生产集不同，写入 `run_meta`）。
3. 拓扑：lan2↔lan3 短接在位，`/interface ethernet monitor` 四口 link-ok；ether3 peer `192.168.70.2` 健康；lan4 管理链。
4. 无残留 bridge/bond/`s11r3` 对象；`/export terse` 与基线一致（或记录差异）。
5. `fp_allowed` 第 14 行 = 1；`/sys/kernel/debug/en7581_gsw/{atu,matrix}` 存在；`ethtool -S eth2` 有 `rx unicast`/`rx packet`。
6. 串口采集正在写（例如 `/home/free/real/wp11/wp12c47-boot47.log`）。
7. 若使用可选 `cpu_mib`：initrd 内 `ros/en7581_fp.ko` 已替换为 `instrument/en7581_fp_cpumib.ko`（`c4e76bd3…`），且预检显示 `ls /sys/kernel/debug/en7581_gsw` 含 `cpu_mib`；否则跳过。
8. **洁净拓扑 peer-on-lan2 重测不在本窗口**：它需要物理移除 lan2↔lan3 短接并把 peer 改接 lan2/lan3，无法由服务器远程完成；若用户现场改线，需要另写 peer 注入变体（本波未实现），不能复用板内自注入脚本冒充。

### 8.2 执行

```bash
# 服务器侧；先确保 rosenv.sh 可 source（凭据只入环境）
$S/acceptance_726/punt_race/scripts/board_run.sh \
  --n 50 \
  --serial /home/free/real/wp11/wp12c47-boot47.log \
  --out $S/acceptance_726/punt_race/board_run_$(date -u +%Y%m%dT%H%M%SZ)
# 时间不足时：--arms churn、--n 30、或 --no-atu；
# 可选附加 FDB 学习臂（每帧删除源 FDB 再观察学习）：--fdb-probe-arm 10
```

脚本顺序：
1. 锁校验 → 预检（只读，~3 min）；
2. churn 臂 N=50（预计 20–25 min）；
3. steady 臂 N=50（预计 12–18 min）；
4. 事后 dmesg/串口崩溃扫描、残留检查、best-effort 清理、`SHA256SUMS`。

### 8.3 时间预算（板级，按 b46 命令开销估算）

| 阶段 | 估计 |
|---|---:|
| 预检/环境快照 | 3 min |
| churn 臂 50 迭代（建/拆桥 5+4 命令 + 3 s wait + 4 帧 × ~2.5 s + 2 次 ATU/matrix） | 22–30 min |
| steady 臂 50 迭代（4 帧 × ~2.5 s + 每迭代 2 次 ATU/matrix） | 14–22 min |
| 事后证据/清理 | 3 min |
| **合计** | **42–58 min（+20% 余量 50–70 min）** |

若窗口不足：
- 只跑 churn 臂（`board_run.sh --arms churn --n 50`）：约 25–33 min；
- 或 `--n 30`（churn+steady 约 30–42 min）；Churn 30 全成功时 Wilson 95% 下限约 0.886；
- 或降低 ATU 采样密度 `--atu-n 5`（每 5 迭代一次全量快照，失败帧仍即时抓取）：约 30–42 min；
- 或 steady 臂用 `--no-atu`：约 12–16 min，但失去 steady 的交换机状态快照，失败帧仍会即时抓取。

### 8.4 每迭代采集集

- 轻量（每帧）：inject/port/mgmt/br 的 6 个 /sys 计数；`ethtool -S eth2` 全量；软件 FDB；fp 三件；可选 cpu_mib。
- 重量（迭代首/末 + 失败瞬间）：`atu`（br MAC、lan3 MAC、port_mask/aging/static）、`matrix`（MFC/BC/UNM/UNU、PCR2/3/6、PMCR/PSC）、`vtu`。
- 失败瞬间额外：`dmesg | tail -20`。
- 原始输出全部落盘（`harness/transcript.log`、`harness/frames.jsonl`、`harness/iterations.jsonl`），失败帧的 `full_fail` 在 frames 记录内。

### 8.5 停止条件

1. 串口/dmesg 出现 Oops/BUG/panic/NETDEV WATCHDOG/restart_task → 立即停止注入，保留串口，交给 boot session 处理；
2. 官方 CLI 或 dbgsh 连续 5 次不可达 → 停止；
3. 连续 5 次 setup 失败（bridge/port/addr 命令被拒）→ 停止并检查残留；
4. 出现 `eth2` 计数异常（例如 `punt` 持续 >100/帧）→ 记录为背景/噪声，不当作成功证据，继续但标注；
5. 板卡管理面失联 → 串口/继电器流程（由 boot session 执行，harness 不碰继电器）。

### 8.6 判读

- `summary.md` 直接给出两臂 punt 率、Wilson CI、首失败迭代、hop 计数、逐帧索引成功率；
- 失败帧按 §7 的 `wire/punt/cpu_mib/fdb/br_rx` 组合归入 H1–H9；
- 若两臂均 100% 成功（与 b46 的 17/17 同态）：记录为“本 boot 未复现”，不得据此改判 IT-BR-01；
  b46 已证同一 boot 内可翻转，需在报告中保留“未复现”并按 S-10 继续待证；
- 若 churn 臂复现 0/N 而 steady 臂成功/失败混合：支持创建顺序/状态复位类假设；
- 若失败瞬间 `cpu_mib.cpu_rx_packet=1`：H3 升级；若 `=0`：H1/H2/H4/H5 保留，按 ATU/MFC/PCR 快照继续分辨。

---

## 9. 产物、复现与自校验

### 9.1 交付目录

```
$S/acceptance_726/punt_race/
├── wp12s11r3_punt_harness.md          # 本报告
├── SHA256SUMS                         # 本目录自校验（排除自身）
├── scripts/                           # 全部 harness/预检/板级脚本
├── qemu_validation/run_<UTC>/         # QEMU N=50×2 运行证据
│   ├── harness/{frames.jsonl,iterations.jsonl,summary.json,summary.md,transcript.log}
│   ├── fdbprobe/、delivery/、environment.txt、console.log、relay.pcap
│   ├── qemu_baseline_report.md、SHA256SUMS
├── instrument/
│   ├── wp12s11r3_cpu_mib_debugfs.patch
│   ├── build_cpu_mib.sh
│   ├── en7581_fp_cpumib.ko
│   └── BUILD.txt
└── board_run_<UTC>/                   # Boot #47 运行后产生（本波未执行）
```

### 9.2 复现

QEMU：
```bash
ssh -F C:/Users/hwb/.ssh/config ax3lab
D=$S/acceptance_726/punt_race
bash $D/scripts/run_qemu_validation.sh        # 自带 start/stop、exact-PID 清理
```
- 只重跑 harness（QEMU 已在跑时）：
```bash
source .../rosenv.sh
python3 $D/scripts/punt_harness.py --backend qemu --arm both --n 50 \
  --out /tmp/punt_run --relay-stats /tmp/wp12s11r3_punt/relay.stats.json
```
板级：见 §8.2。

### 9.3 自校验

- 本目录 `SHA256SUMS` 由 `sha256sum` 生成后 `sha256sum -c` 全 OK；
- QEMU 运行目录有独立 `SHA256SUMS`（由 `qemu_summarize.py` 生成）；
- 报告内引用的关键哈希：`Image.gz-k141=6b8e4630…`、DTB `7c1859f6…`、initrd `fc1a9c71…`、
  `en7581_fp_cpumib.ko=c4e76bd3…`、`Module.symvers=8d6da9db…`。

---

## 10. 待证清单

1. **CPU 端口 6 MIB 的正向标定**：成功 punt 后 `cpu_rx_packet` 是否 +1；不成立则 §4.3 仪器降级。
2. **失败瞬间的 ATU 瞬态**：N=50 的 `full_fail` 是否出现 br MAC 在 GSW 端口（H1）。
3. **失败瞬间的 PCR/PMCR/PSC 瞬态**：port2 matrix / port6 寄存器是否与成功基线不同（H2/H4）。
4. **失败瞬间的 MFC/UNU**：是否仍 0x44（H5 反驳）或短暂缺 CPU 位（H5 确认）。
5. **QDMA vs 交换机**：`cpu_mib` +1/netdev 0 是否出现（H3）；未加载仪器时无法判定。
6. **bridge 软件收帧**：失败帧若 punt=1，软件 FDB 是否重新学习、br0.rx 是否增长（H7）。
7. **churn/steady 差异**：首失败迭代分布与“翻好”迭代；是否与 bridge create/destroy 次数相关。
8. **历史 1/1→0/3**：仍需洁净拓扑 + peer-on-GSW-port 才能关闭（本波拓扑为板内自注入，不覆盖 peer 侧）。
9. **`fp_bridge_active=0` 的修复需求**：是否需要在 `packet_hook/log_message` 改 `EXPORT_SYMBOL_GPL`（S-1）以恢复 bridge2 快路径计数；本波不修，仅登记。
10. **官方 net 的 `switch1-cpu` 计数路径**：官方 CLI 是否有可用的 CPU 口统计（本波未找到；`switch stats` 在 7.24 为 bad command，`port monitor` 只像链路状态）。REA 语料 `$R/pseudocode_user/nova__bin__net`（REA 6.10.1 / Ghidra 12.2，7,669 函数）未检索到可判定的 switch stats/monitor 路径；Windows 侧 REA 无法打开该 ARM ELF（provider format 限制），故本波不对该路径下结论，记为待证。

---

## 11. 引用索引

### 11.1 板级/证据

- `$S/board28_wp12c46/wp12c46_board46_report.md` = `1b83dc4a…`；§0/§3/§6（IT-BR-01 E1 事实与下一步设计）。
- `$S/partial_closure/wp12s10_itbr01_rx_burst_rea.md` = `8f840355…`；§0/§2/§4/§5/§6/§7/§8。
- 关键 JSON：`50_itbr01/attr/attr_result.json` = `00f0716c…`；`trig/trig_sequence.json` = `82323ada…`；`mech/mech.json` = `1eaa110d…`。
- `$S/board28_wp12c46/50_itbr01/`：
  - `clean/e1clean_result.json`（0/4；wire 1；br MAC 不在 ATU；lan3 MAC 学到 port_mask 4）；
  - `rep/series1.json`、`series2.json`、`rep_result.json`（6+3=9 全 0/9）；
  - `corr/corr.json`、`corr_result.json`（0/7 单播 + 广播也 0；MFC/BC/UNM/UNU=0x44、PCR2 matrix=0x40、VTU VID0 members=0xff 前后一致）；
  - `trig/trig_sequence.json`（9 个触发器全 0/9，`trigger=None`）；
  - `mech/mech.json`、`case_*.json`（br_mac 4/4；随机/端口 MAC 也 punt 但 br0 不投递；广播 br0+1）；
  - `loc/loc_result.json`（失败帧无其他 netdev）；
  - `attr/attr.json`、`attr_result.json`（12× wire=1；punt 原始序列 `[1,1,9,…]` 的 9 为背景，wire_unicast 恒 1）。
- Boot #46 串口：`/home/free/real/wp11/wp12c46-boot46.log` 第 1564/1611/1645/1720/1893/1973/2127/2189/2358/2574 行
  `failing symbol_get of non-GPLONLY symbol log_message.`（副本 `$S/board28_wp12c46/90_cleanup/serial_boot46_main.log`）。
- `$S/partial_closure/wp12s10_itbr01_rx_burst_rea.md` §0（#1/#2/#5/#6）、§2（路径分流）、§4.1–4.11、§5、§6 E1–E5、§7.1、§8。
- `$S/wp12d_bridge_switch_rea.md:70-85,321-329`（短接+同桥环路）。
- `$S/board7_wp12c/wp12_board7_wp12c_report.md:49,93-94,224,246`（短接单播回程异常先例）。

### 11.2 源码

- GSW/CPU 端口与 MIB：
  - `$W/en7581_fp_work_lag/en7581_gsw.c:631` `en7581_gsw_mib_reset`；`:642` `gsw_mib_read`；
  - `:943` `en7581_gsw_cpu_port_config`；`:952-955` MFC/CPU 口特殊 tag；`:3217-3226` MIB 表（RX_DROP/ARL_DROP/INGRESS_DROP/RX_UNICAST）；
  - `:3230` `gsw_stats_refresh_port`；`:3477` matrix 输出 `MFC=... UNU_FFP=...`；
  - `$W/en7581_fp_work_lag/en7581_gsw_regs.h:65` `EN7581_GSW_CPU_PORT=6`；`:463-484` MIB 偏移。
- QDMA：
  - `$W/en7581_fp/en7581_ring.c:186-228`（refill 静默 break）；`$W/en7581_fp/en7581_txrx.h:55-65`（rx_drops 九类）；
  - `$W/en7581_fp/en7581_qdma.c:281-320`（IRQ 只处理 RX_DONE）；`en7581_regs.h:548-563`（RXn_NO_CPU_DSCP）。
- bridge/packet_hook：
  - `$K/net/bridge/fast_path.c:118-184`（`br2_symbols_get`，`:170` log_message；`:181` available）；
  - `:448-530` `fast_path_handler`；`:543-558` `bridge_counter_show`/`fp_bridge_counter`；
  - `$K/net/bridge/br_input.c:45-51,85`（慢路径 dev_sw_netstats）；`$K/net/bridge/br_device.c:513`；
  - `$W/packet_hook/log.c:236` `EXPORT_SYMBOL(log_message)`；`$W/packet_hook/main.c:375` `EXPORT_SYMBOL_GPL(packet_hook_send)`；
  - `$K/kernel/module/main.c:1442-1456`（symbol_get GPLONLY 检查）。
- 统计/ethool 映射：`$W/en7581_fp_work_lag/en7581_gsw.c:3217-3226`（policy/custom drop packet 名称注释见 :3190 附近）。

### 11.3 本波产物

- `$S/acceptance_726/punt_race/scripts/*`（哈希见目录 `SHA256SUMS`）。
- `$S/acceptance_726/punt_race/instrument/{wp12s11r3_cpu_mib_debugfs.patch,build_cpu_mib.sh,en7581_fp_cpumib.ko,BUILD.txt}`。
- `$S/acceptance_726/punt_race/qemu_validation/run_<UTC>/`（QEMU 证据、`qemu_baseline_report.md`、独立 `SHA256SUMS`）。

---

（报告结束）
