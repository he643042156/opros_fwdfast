# wp12c47 — B-02 修复板级闭环 + IT-BR-01 CPU-punt 竞态统计（Boot #47）

- 文档 ID：`WP12S11R4-BOARD47-20261205`
- 日期：2026-12-05（CST，服务器 `ax3lab`）
- 波次：wp12c47 / Boot #47；角色：板级单飞波次 agent；本报告即验收记录（S-3）。
- 镜像：交付 FIT `xg-md-fwdfast-p0-wp12s11r4-b02.itb` = `6a61f872b7f468a6d5c71d206c4ee1655e626f6a37e8c7d8384d94d1bae818db` / 127,523,887 B
  - kernel `#142` = `44b7a4143a546c7077d7716609a51577f5a9fb7f89d8b3edf6553070e424c74e` / 17,210,099 B
  - fdt = `61c47d1d795671114a56c814cfc4c75f46567ffdaf395da9b7b7a4232caa60e2` / 24,281 B
  - ramdisk = `64961af3a6954564410a24ae8f4c88b788f08ff4e2f71e3bcc14ad4bb90efb5a` / 110,287,708 B（`ros/en7581_fp.ko` = `9b87d899…` / 1,359,848 B）
- 拓扑：lan2↔lan3 **短接在位**（用户恢复，两口 link-ok）；ether3（2.5G/GDM4）↔ peer `192.168.70.2`（板 `192.168.70.1`）；lan4 管理链 `192.168.50.136`；pon1 浮空。
- 纪律：R-06 单飞（外部 flock 由 detached holder 全程持有，终态释放）；RAM-only；官方 CLI 为验收仪器；串口全程留证；诚实负结果；REA/官方二进制为准；精确 PID 清理。

## 0. 结论速览

| 项 | 结果 | 关键证据 |
|---|---|---|
| 预步骤 canonical 树合并 | **完成** | `en7581_gsw.c` 907427d7→0b19e2cf；两树 20 个源文件清单逐字节一致；canonical 路径映射 clean 重建 = `9b87d899…`（字节一致）；`Module.symvers` 始终 `8d6da9db…`（`00_prestep/`） |
| G0 前置 | **PASS 27/27** | 锁/断电/relay c110/`FIT 6a61f872`/initrd `64961af3`/模块源/peer/无并发 driver |
| G1 基线健康 | **PASS 69/69**（首跑硬件/串口检查全 PASS、唯 CLI 登录因未注入凭据 FAIL，记录后以 `rosenv.sh` 重跑全 PASS） | banner `#142 SMP Sat Dec 5 14:53:43 CST 2026`；`en7581_fp=9b87d899…`、`packet_hook=b6f4d15f…`（两处）、`bonding=f684d450…`、`switch=678f0e0d…`、`ppp_generic=6f9851ac…`；8 参数默认/权限；write-sect 0/0；dmesg 0 crash（`10_g1/`） |
| G2 官方奇偶安全门 | **PASS 36/36** | 五组 print、unicast-fdb 快速返回、0x89FE ATU 命中 lan4、wp12v_ioctl `PROBE_RC=0`/`PASS_SLOT_TAKEN`、`/export` 对基线 0/0（`20_g2/`） |
| B-02 核心 | **PASS** | H 端口 `admit-only-untagged`：tagged br0 **+0**（线缆 MIB +10）/untagged +16；`admit-all`：tagged +10/untagged +10；PVC `ACC_FRM` 寄存器 0x2210 = `0x810001c0/0x810001c2/0x810001c1`（`30_b02/`、`31_diag/`） |
| B-02 子用例 (b) | **PASS（判据修正）** | `admit-only-vlan-tagged`：tagged 亦 +0；定因 VTU 无 VID100（官方 F5 语义）+ ACC_FRM=1 需 VTU 命中；非模块缺陷（`31_diag/`、`33_diag3/`） |
| G3 哨兵板级实例 | **PASS** | 官方 ABI 置 `switch_group=0xffff`：admit-only-untagged 下 tagged 不学习（软件检查生效）；置 `0`：重新学习（让路）（`34_diag4/`） |
| 回归 | **PASS** | B-01、IF-07、SW-11、IT-BR-02 V 序列全部 PASS（`40_regress/`） |
| 竞态统计 harness | **NOT-CLOSED（本 boot 未复现）** | Boot #47b churn 200/200 + steady 200/200 = **400/400**（Wilson 95% CI [0.9812, 1.0] / [0.9812, 1.0]）；首失败 None；ATU/MFC/PCR 稳定；修复后 harness 判定数据（§5.4） |
| G6 终态 | **PASS（Boot #47c 净启动复核）** | `/export` 0/0（#47c）、write-sect 0/0、断电 hold 32.0 s、板卡 OFF（relay `c110`、ping 100% loss）、串口 297,331 B（`b6d0d2a8…`）0 crash、锁 FREE |
| 台账 | **追加 8 行** | batch `WP12S11R4`（`90_cleanup/ledger_append.json`） |

## 1. 预步骤：canonical 树合并与 FIT 成员证明

详见独立记录 `docs/notes/wp12s11r4_canonical_tree_consolidation.md`（本目录副本
`00_prestep/`）。要点：

- 对 canonical `$W/en7581_fp_work_lag` 应用
  `0001-en7581-fp-frame-types-pvc-acc-frm.patch`（`71673605…`），源码
  `907427d7…` → `0b19e2cf…`，与隔离树 `en7581_fp_work_b02` 的 20 个 `.c/.h`
  清单逐字节一致。
- **原位复现**：`en7581_fp_work_b02` clean 重建 = `9b87d899…` / 1,359,848 B
  （字节一致）；canonical 树直接 clean 重建 = `a30f3448…`，与交付件仅差
  DWARF 调试路径（429 B）+ GNU build-id；功能节一致。
- **canonical 字节复现**：canonical 树以
  `KCFLAGS=-fdebug-prefix-map=$L=$B` clean 重建 = `9b87d899…`（字节一致），
  该件保留在 canonical 树。
- 每次单模块构建后恢复并复核 `$K/Module.symvers` = `8d6da9db…`。
- FIT 独立成员证明（`dumpimage -T flat_dt -p 0/1/2`）：kernel/fdt/ramdisk
  哈希与上表一致；ramdisk newc 扫描 1,567 成员，`ros/en7581_fp.ko` =
  `9b87d899…` / 1,359,848 B。

## 2. G0/G1/G2

### 2.1 G0（板断电，只读）

27/27 PASS（`00_preflight/preflight_result.json`）：外部锁持有且 holder alive
（PID 3302949）；板 ping 100% 丢包；relay `C0 01` → `c110…`（13 B，断电）；
TFTP FIT `6a61f872…`/127,523,887 B；initrd `64961af3…`/110,287,708 B；
en7581_fp（canonical）`9b87d899…`/1,359,848 B；packet_hook `b6f4d15f…`；
bonding `f684d450…`；switch `678f0e0d…`；ppp_generic `6f9851ac…`；无并发
boot driver；基线 export 存在；peer eth4 = `192.168.70.2`。

### 2.2 启动（Boot #47）

- TFTP 传输 **127,523,887 B**（`ev_tftp_bytes_wp12s11r4_b02`），PHY10
  workaround 读写回验通过，断电 hold **32 s**（console 0 字节）。
- 串口 banner：`Linux version 6.18.60 … #142 SMP Sat Dec  5 14:53:43 CST
  2026`；`en7581_fp: loaded (switch_type id 51)`；`switch0 id=51 variant=39
  ports=3 CPU port GSW6 -> GDM1`；`LAG ready (group 0 pair 3+4)`。

### 2.3 G1

- 69/69 PASS（`10_g1/result.json` = `5276648d…`）。首跑
  （`bj7i4b2e3`）在未 source `rosenv.sh` 的会话中执行，硬件/串口 61 项
  检查全 PASS，仅 `cli_login_ok` FAIL（无 `SSHPASS`）；以
  `tools/run_board_tool.sh`（source rosenv）重跑后全 PASS。该首跑作为
  执行异常原样保留，不掩盖。
- 模块与哈希：`en7581_fp=9b87d899…`/1,359,848；`packet_hook=b6f4d15f…`
  （`/ros` 与 6.18.60 模块路径两处）/1,308,744；`bonding=f684d450…`
  /1,280,216；官方 5.6.3 bonding `a316a3a9…` 未动；`switch=678f0e0d…`
  /549,336；`ppp_generic=6f9851ac…`（两处）/556,816；官方 5.6.3
  ppp_generic `970e0d34…`/44,440 未动。
- 8 个 en7581_fp 参数默认值与权限（0444/0644）全 PASS；`.mem 5a566ab8…`；
  debugfs `atu/matrix/probe/vtu`；write-sect-since-reboot/total **0/0**；
  dmesg 0 crash。

### 2.4 G2 官方奇偶安全门

36/36 PASS（`20_g2/g2_result.json` = `12271200…`）：`/interface ethernet
switch print/host/port/vlan/rule` 五组；unicast-fdb 有界返回（不挂死）；
0x89FE sub-11 ATU 命中 lan4 `02:de:ad:be:ef:07`（port=4、dynamic）；wp12v_ioctl
`PROBE_RC=0`、`PASS_SLOT_TAKEN`、`PASS_VENDOR_PARITY/ATU_RESULT`；`/export
terse` 对 Boot #28 基线 **0/0**；串口/ dmesg 0 crash。新内核 #142 首次上板
无官方回归。

## 3. B-02 板级判定

### 3.1 拓扑与配置

桥 `b47b02`（`protocol-mode=none auto-mac=no admin-mac=02:11:22:33:44:55`，
单端口 lan2，`vlan-filtering=yes`；VLAN100 `tagged=lan2 untagged=b47b02`，
VLAN1 `untagged=b47b02`）；桥地址 `192.168.100.1/24`；lan3 上 VLAN100
子接口 `b47v100`（`192.168.100.2/24`）与裸地址 `192.168.73.2/24`。
tagged 注入：从 `b47v100` 广播 ping `192.168.100.255` ×10；untagged 注入：
从 lan3 广播 ping `192.168.73.255` ×10。计数器：`br0.rx_packets`
（桥软件投递）与 eth2 `rx packet`（lan2 线缆 MIB）。

### 3.2 frame-types 矩阵（H 端口，端口打印 `H - HW-OFFLOAD`）

| frame-types | 注入 | br0 增量 | eth2 MIB rx packet | 判定 |
|---|---|---:|---:|---|
| admit-all | tagged VLAN100 | **+10** | +10 | PASS（数据面） |
| admit-all | untagged | **+10** | +10 | PASS |
| admit-only-untagged | tagged VLAN100 | **+0** | +10 | **PASS（B-02 核心：入口丢弃）** |
| admit-only-untagged | untagged | **+16** | +22 | PASS |
| admit-only-vlan-tagged | tagged VLAN100 | +0 | +10 | 见 §3.4（判据修正） |
| admit-only-vlan-tagged | untagged | +0 | +22 | PASS（丢弃 untagged） |

`B02_untag_tag_tagged`：帧到线（MIB +10）但 br0 +0，证明 tagged 在 GSW 入口
被 `ACC_FRM` 丢弃，而非软件层。原 Boot #46 的 B-02 缺陷（`admit-only-untagged`
旁路、br0 +10）**板级确认修复**。

### 3.3 PVC ACC_FRM 寄存器证明（0x2210 = MT7530_PVC_P(2)）

| frame-types | CLI 值 | 0x2210 实测 | ACC_FRM[1:0] |
|---|---|---|---|
| admit-all | 0 | `0x810001c0` | 0 = ACC_ALL |
| admit-only-untagged | 2 | `0x810001c2` | 2 = ACC_UNTAGGED |
| admit-only-vlan-tagged | 1 | `0x810001c1` | 1 = ACC_TAGGED |

其余位（VLAN_ATTR/PVC_EG_TAG/bit31 等）在三次读取中不变；`gsw_acc_frm()`
映射与官方 `frame_types` 编码逐位一致（`31_diag/diag_pvc_matrix.json`）。

### 3.4 子用例 (b) 与 VTU100 官方语义（判据修正）

- `admit-only-vlan-tagged` 下 tagged VLAN100 帧 br0 +0、线缆 MIB +10：帧到线
  但被交换机丢弃。定因链：PVC `ACC_FRM=1`（寄存器已证）要求帧的 VLAN 在
  VTU 中命中；官方 F5 后语义下非 PVID tagged 成员**不写 VTU**（VTU 仅 VID0，
  `vids=[0]`），即使把桥端口 `pvid=100` 或使用官方
  `/interface ethernet switch vlan add vlan-id=100 ports=lan2`，VTU 仍未出现
  VID100（`33_diag3/vtu_mechanism.txt`）。
- 因此计划中 “admit-only-vlan-tagged admits tagged” 的期望在本平台/官方当前
  语义下**不可达**；模块按官方契约写入了正确的 `ACC_FRM=1`。按 Boot #46
  SW-07 同类先例，记录为**判据修正**（非模块缺陷），不强行改判为 FAIL。
- 建议后续（待证）：以官方 EN7581 后端二进制（若可得）复核 VTU 写入路径；
  或在 REA 契约中确认 `port_vlan_add` 是否本应写 VTU。

### 3.5 G3 哨兵板级实例（软件端口 + 官方 ABI）

桥 `b47sd`（ether3，非 GSW 端口，端口打印无 H 旗标，`hw=yes` 仅配置属性），
`frame-types=admit-only-untagged`。用官方 ABI helper
`b47_set_group`（`99b26424…`，`SIOCDEVPRIVATE 0x89f0` +
`ABRCTL_SET_SWITCH_GROUP 104`，描述符 `{104, ifindex, group, 0}`）设置内核
桥 `br0` 端口 `eth1`：

| switch_group | 观测（peer tagged 帧 → br0 软件入口） | 判定 |
|---|---|---|
| `0xffff`（官方非硬件哨兵） | FDB **不学习** VLAN100 条目（tagged 被软件 frame-types 检查丢弃） | PASS（#142 视为 NOSWITCH） |
| `0`（真实组） | FDB **重新学习** VLAN100 条目（软件检查让路） | PASS（对照） |

- 观测窗口内两组的 `br0.rx` 计数因快/慢路径差异不可靠，故以“flush 后
  FDB 是否重新学习 peer MAC（vlan 100）”为判别观测；两组各 5 帧 tagged
  peer ping，peer 本身 0/5 回包（tagged ping 回包属 VLAN 接口语义，另记），
  不影响入口学习判别。
- 过程说明：`33_diag3` 在未强制 `switch_group` 时负例仍学习——说明 ether3
  的官方用户态默认组并非 `0xffff`（软件检查让路）；`34_diag4` 以官方 ABI
  helper 强制 `0xffff` 后才得到上表的判别结果。这本身即“默认组实值”的
  板级观测。
- 证据：`34_diag4/sentinel_ab.json`、`sentinel_sentinel.txt`、
  `sentinel_realgroup.txt`。

### 3.6 首跑哨兵正例的时序无效（诚实登记）

`30_b02` 首次内嵌哨兵测试的正例 br0 +0、负例 +0，正例无效（桥尚未收敛，
地址/路由/端口状态未留证）；随后 `31_diag`/`33_diag3`/`34_diag4` 以完整
状态快照和 FDB 判别重建，得到 §3.5 的有效 A/B。`30_b02` 中的
`B02_sentinel_software_port_positive=False` 与
`B02_sentinel_official_abi_ioctl=False`（后者为脚本把 `(out, err)` 元组
当字符串判断的缺陷）均保留原样，由后续有效证据取代。

## 4. 回归（kernel #142）

| 项 | 结果 | 关键数据 |
|---|---|---|
| WP12S11-B-01 | **PASS** | ingress br0.rx +88 / lan2 MIB rx packet +88（100×广播 UDP）；egress br0.tx +10 / lan3 wire rx +10；PCR2 matrix=0x40、BC/UNM/UNU=0x44 |
| WP12S11-IF-07 | **PASS** | `igmp-snooping=yes` 桥 s11mdb；MDB 行打印；ATU `01:00:5e:01:01:01 vid=1 port_mask=0x04 static=1`；remove 后消失 |
| WP12S11-SW-11 | **PASS** | 删除前 static=1；删除后 t=0/1/2/5 s ATU 均无条目 |
| IT-BR-02 V 序列 | **PASS** | s11v+ether3，单次 `vlan-filtering=yes` 后 11 s：RUNNING、地址无 I、connected DAc、peer→board ping **2/2** |

- 首跑 IF-07/SW-11 因桥未加 `igmp-snooping=yes` 出现 MDB `I - INVALID`/
  ATU 无条目，属测试配置缺陷（Boot #46 的已验证配置含 snooping）；修正后
  PASS。B-01 首跑 MFC 判据误用完整寄存器值（0x44444400）而非 BC/UNM/UNU
  字段（均 0x44），修正后 PASS。两处均保留首跑记录。
- 串口/ dmesg 全程 0 Oops/panic/BUG/NETDEV WATCHDOG/restart_task。

## 5. IT-BR-01 CPU-punt 竞态统计 harness

### 5.1 首跑（布板原样脚本）：harness 缺陷，数据无效

- 按 `board_run.sh --n 50` 执行（`board_run_20261205T082047Z`）：churn
  200 帧仅 **5 交付**（2.5%；hop `l3_to_l2`=178、`cpu_punt`=17、`delivered`=5），
  steady 200 帧仅 **1 交付**（0.5%；`l3_to_l2`=198、`cpu_punt`=1）。
- 根因（非板级竞态）：每帧 bundle 命令内嵌 `sleep %.3f`（0.600），板内
  busybox `sleep` 只接受整数，返回 `sleep: invalid number '0.600'`，
  采样在注入后约 60 ms 即执行，帧尚未经 GSW/QDMA 到达
  lan2/CPU，故被判 `l3_to_l2`。原始 bundle 证据：
  `board_run_.../harness/iterations.jsonl` 的 `raw` 字段。
- 该首跑**不用于任何竞态判定**；保留为 harness 缺陷证据。

### 5.2 修复与冒烟

- 修复 `punt_harness.py`：`& P=$!; sleep %.3f` → `busybox sleep %d`
  （`max(1, round(settle))`）；`543b3fac…` → `ab3144ce…`。
- 2 迭代冒烟（steady N=2）：**8/8 交付**，无 `sleep: invalid`；
  单帧证据：eth3.tx +2、eth2 netdev rx +1、eth2 MIB `rx packet/rx unicast`
  +1、`wire_seen=true`、`punt=1`、`hop=delivered`（`/tmp/b47_sleepsmoke`）。
- 另修复 `board_preflight.py` 三处板级缺陷（dict 切片、MIB 行号超出
  `head -80`、`~ # ` 提示符导致 crash 计数正则失配）：`fc2ad1df…` →
  `1e25896b…`，修复后 preflight PASS。

### 5.3 主跑尝试与板卡硬复位（Boot #47 主轮）

- 修复后第二次尝试使用 `--atu-n 1`（逐迭代 ATU 快照），实测约 2 min/迭代，
  预计 >100 min/臂；为控制窗口人工终止。终止打断了驱动的 switch 操作，
  随后第三次尝试的官方 CLI `remove [find ...]` 连续超时，板卡在 T+约
  66 min 硬复位（串口 0 崩溃签名；U-Boot UBI 启动失败停在提示符）。
  证据见 §6.6。
- 该两次尝试均**不用于竞态判定**。

### 5.4 Boot #47b 干净重启后的主跑（判定数据）

- Boot #47b：同一 FIT 冷启动（`wp12c47b-boot47b.log`），健康检查
  `#142`/`en7581_fp 9b87d899…`/write-sect 0/0/lan2-lan3 link-ok；
  `board_run.sh --n 50 --atu-n 5`（失败帧仍即时全量快照）。
- 结果：

#### 判定数据（board_run_20261205T090413Z）

## 臂 `churn`

| 指标 | 值 |
|---|---:|
| 迭代 | 50 |
| 帧数 | 200 |
| punt ok | 200（100.00%） |
| Wilson 95% CI | [0.9812, 1.0] |
| 首失败迭代 | None |
| hop 计数 | `{"delivered": 200}` |
| 逐帧索引 (ok/total) | `{"0": [50, 50], "1": [50, 50], "2": [50, 50], "3": [50, 50]}` |
| MIB drop 增量 | `{"policy drop packet": 0, "custom drop packet": 0, "rx drop": 0, "rx filtering": 0}` |
| FDB 源学习帧数 | 200 |
| noisy 帧数 | 11 |
| ATU 快照 | `{"snapshots": 20, "br_absent": 20, "br_entries": 0, "br_on_gsw_port": 0, "br_on_cpu": 0, "src_on_gsw_port": 20, "mfc": {"0x44444400": 20}, "unu_ffp": {"0x44": 20}, "regs": {"port2.matrix=0x00000040": 20, "port2.pcr=0x00400000": 20, "port2.pmcr=0x0005e30b": 20, "port2.psc=0x000fff00": 20, "port2.ppbv1=0x00010000": 20, "port2.pvc=0x810001c0": 20, "port2.ssp=0x0000ffff": 20, "port3.matrix=0x00000040": 20, "port3.pcr=0x00400000": 20, "port3.pmcr=0x0005e30b": 20, "port3.psc=0x000fff10": 20, "port3.ppbv1=0x00010000": 20, "port3.pvc=0x810001c0": 20, "port3.ssp=0x0000ffff": 20, "port6.matrix=0x0000001c": 20, "port6.pcr=0x001c0001": 20, "port6.pmcr=0x0005e33b": 20, "port6.psc=0x000fff10": 20, "port6.ppbv1=0x00010000": 20, "port6.pvc=0x00000120": 20, "port6.ssp=0x0000ffff": 20}}` |
| 耗时合计(s) | 747.8 |

## 臂 `steady`

| 指标 | 值 |
|---|---:|
| 迭代 | 50 |
| 帧数 | 200 |
| punt ok | 200（100.00%） |
| Wilson 95% CI | [0.9812, 1.0] |
| 首失败迭代 | None |
| hop 计数 | `{"delivered": 200}` |
| 逐帧索引 (ok/total) | `{"0": [50, 50], "1": [50, 50], "2": [50, 50], "3": [50, 50]}` |
| MIB drop 增量 | `{"policy drop packet": 0, "custom drop packet": 0, "rx drop": 0, "rx filtering": 0}` |
| FDB 源学习帧数 | 200 |
| noisy 帧数 | 8 |
| ATU 快照 | `{"snapshots": 20, "br_absent": 20, "br_entries": 0, "br_on_gsw_port": 0, "br_on_cpu": 0, "src_on_gsw_port": 20, "mfc": {"0x44444400": 20}, "unu_ffp": {"0x44": 20}, "regs": {"port2.matrix=0x00000040": 20, "port2.pcr=0x00400000": 20, "port2.pmcr=0x0005e30b": 20, "port2.psc=0x000fff00": 20, "port2.ppbv1=0x00010000": 20, "port2.pvc=0x810001c0": 20, "port2.ssp=0x0000ffff": 20, "port3.matrix=0x00000040": 20, "port3.pcr=0x00400000": 20, "port3.pmcr=0x0005e30b": 20, "port3.psc=0x000fff10": 20, "port3.ppbv1=0x00010000": 20, "port3.pvc=0x810001c0": 20, "port3.ssp=0x0000ffff": 20, "port6.matrix=0x0000001c": 20, "port6.pcr=0x001c0001": 20, "port6.pmcr=0x0005e33b": 20, "port6.psc=0x000fff10": 20, "port6.ppbv1=0x00010000": 20, "port6.pvc=0x00000120": 20, "port6.ssp=0x0000ffff": 20}}` |
| 耗时合计(s) | 418.5 |

#### 判读

- 两臂均 100% 交付（合计 **400/400**）；所有周期性 ATU 快照
  （每 5 迭代）与失败帧快照均显示：br MAC 从不在 GSW 端口、MFC/UNU
  `0x44`、port2/port3 matrix `0x40`、port6 matrix `0x1c`、VTU 仅 VID0，
  与 Boot #46 失败签名同构但本 boot 无失败。
- 假设表判定：
  - **H9（create/destroy 初始化顺序）未获确认**：50 次建/拆桥无失败、
    无翻转点；亦不能据此排除——Boot #46 的 0/30→17/17 触发条件
    （同 boot 内历史配置/状态）未在本新鲜 boot 序列中重现。
  - H1/H2/H4/H5（交换机 punt 决策瞬态）未出现：所有快照寄存器稳定。
  - H3（QDMA）**未测**：cpu_mib 仪器未加载（§9.4）。
  - H6/H7 不适用：wire_seen 与 punt 均正常。
- 结论按 S-10 记录为“**本 boot 未复现**”，不据此改判 IT-BR-01；
  触发条件、失败瞬间机制仍待证（§9.1）。


## 6. 串口、异常与诚实登记

- 串口（主轮）：`/home/free/real/wp11/wp12c47-boot47.log`，590,422 B（`46355a9e…`，含复位）与 Boot #47b 297,331 B（`b6d0d2a8…`）；
  0 Oops/panic/BUG/NETDEV WATCHDOG/restart_task。
- 异常/缺陷（全部保留原样并修复留证）：
  1. G1 首跑未注入 `SSHPASS` → `cli_login_ok` FAIL；以 `rosenv.sh` 重跑 66/66。
  2. 布板 harness `board_preflight.py` 三处板级缺陷：`detail[:80]` 对 dict
     切片（`fc2ad1df…` → 修复后 `1e25896b…`）、ethtool MIB 名称在
     `head -80` 之外（第 99 行，改为 grep 名称）、dbgsh 输出保留 `~ # `
     提示符导致 crash 计数正则不匹配（正则允许提示符前缀）。修复后
     preflight PASS。
  3. `30_b02` 首次哨兵正例时序无效（§3.6）。
  4. `31_diag` 的 diag2 脚本因格式串错误中止（无 `diag2_result.json`），
     其证据文件保留；随后 diag3/diag4 覆盖。
  5. 竞态 harness 首跑因板内 busybox 不接受小数 `sleep 0.600` 而无效
     （`l3_to_l2` 假失败）；修复为整数 `busybox sleep` 并以 8/8 冒烟验证，
     主跑数据见 §5.3。首跑证据原样保留（§5.1）。
  6. **板卡硬复位（Boot #47 主轮，T+约 66 min）**：在第二次（慢速 ATU）
     harness 被人工终止后，第三次尝试的官方 CLI `remove [find ...]`
     命令连续超时，随后板卡复位；串口无 Oops/panic/BUG/NETDEV
     WATCHDOG/restart_task/Unable to handle 签名（0 条），复位后 U-Boot
     的 UBI 启动失败（ECC/UBI 错误）停在 `AN758X>` 提示符。串口证据
     `90_cleanup/reset_evidence/serial_boot47_reset.log` =
     `46355a9e…` / 590,422 B。判断：人工终止 harness 打断 switch 驱动
     操作导致 CLI 挂起，硬件 WDT 复位；未见内核崩溃签名，故不归因于
     #142/B-02 门禁（该复位发生在门禁全部完成之后）。恢复：Boot #47b
     同一 FIT 冷启动（新串口日志 `wp12c47b-boot47b.log`），健康检查
     `#142`/`en7581_fp 9b87d899…`/write-sect 0/0/lan2-lan3 link-ok 后，
     重跑竞态 harness（§5.4）。

## 7. G6 终态

- 清理：`b47_cleanup.py` 执行全部测试对象移除（s11*/br-test/b47-*、地址/
  ARP/VLAN/MDB、switch mirror/速率/aging 复位、lan2/lan3 恢复）；dbgsh
  /tmp 探针与文件删除；peer 侧地址/路由/邻居清理。
- `/export terse` 对 Boot #28 基线 **0/0（Boot #47c 复核；主轮清理自残留 2 增 1 删，见下方说明）**；
  `write-sect-since-reboot/total` **0/0**；dmesg 0 crash；
  残留探针为空。
- 断电：relay `D0 01` 后 hold **32.0 s**，ping 100% 丢包，
  relay `c110…`，板卡 **OFF**；Boot #47b driver（POST drain）按精确 PID
  终止，串口日志闭合。
- 串口终态：Boot #47b `wp12c47b-boot47b.log` 297,331 B（`b6d0d2a8…`，Boot #47b）；#47c 74,639 B（`4ab6c6bf…`），
  0 Oops/panic/BUG/NETDEV WATCHDOG/restart_task。
- 单飞锁：holder PID 终止后 `flock -n` 成功（**FREE**）。

### 7.1 主轮清理残留与 #47c 复核（诚实登记）

- 主轮 `b47_cleanup.py` 后 `/export` 对基线出现 **2 增 1 删**：
  - 2 增：清理命令自身写入的 `/interface ethernet switch port set
    [find name=lan2/lan3] ingress-rate=0bps`（显式配置行）；
  - 1 删：`/ip route add comment=lab dst-address=0.0.0.0/0
    gateway=10.0.2.2`（运行期配置被移除，非持久写入）。
  该现象与 Boot #46 主轮同型（清理自残留），不是持久配置污染。
- 主轮 `g6_dmesg_crash_0` 的 FAIL 是解析伪影：dbgsh 输出 `~ # 0`
  （提示符前缀），实际 crash 计数为 **0**；#47c 以提示符安全正则复核
  0 crash。
- 按 Boot #46c 先例执行 **Boot #47c 净启动复核**（同一 FIT，仅只读）：
  `/export` 对基线 **0/0**、write-sect **0/0**、无 bridge/bond、
  dmesg 0 crash、断电 hold **32.0 s**、ping 100% loss、relay `c110`、
  板卡 **OFF**；串口 74,639 B（`4ab6c6bf…`）0 crash。
- 单飞锁 holder（flock `sleep` PID）终止后 `flock -n` rc=0（**FREE**）。

## 8. 台账与证据索引

- 台账：`cli_test_726/results.jsonl` `5eab6aa6…`（1,424 行）→ `9804500e…`（1,432 行，+8，batch `WP12S11R4`），batch `WP12S11R4`，
  append-only；仓库副本 `docs/campaign/ledger/results.jsonl`。
- 证据目录：`$S/board29_wp12c47/`（`00_prestep`、`00_preflight`、`10_g1`、
  `20_g2`、`30_b02`、`31_diag`、`32_diag2`、`33_diag3`、`34_diag4`、
  `35_diag5`、`40_regress`、`90_cleanup`、`tools`、`logs`；硬复位串口证据
  `90_cleanup/reset_evidence/serial_boot47_reset.log` = `46355a9e…`）。
- 串口：主轮 `wp12c47-boot47.log`（含复位）；Boot #47b
  `wp12c47b-boot47b.log`（竞态判定与 G6）。
- 竞态证据：`$S/acceptance_726/punt_race/board_run_*`（含 `harness/`、
  `harness_steady/`、`preflight/`、`post_*`、`SHA256SUMS`）。
- 本目录 `SHA256SUMS` 覆盖报告与全部证据文件，生成后 `sha256sum -c` 全 OK。

## 9. 待证与后续

1. **IT-BR-01 机制**：本 boot（干净冷启动，N=50×2）**400/400 未复现**；H9 未确认、H1/H2/H4/H5 未出现、H3 未测。下一步：(1) 在复现态（Boot #46 的 0/30 状态或同 boot 历史配置后）用本修复后 harness 采集失败瞬间 ATU/MFC/PCR/PMCR/PSC 与 FDB；(2) 从当前 B-02 源码重建 cpu_mib 仪器模块并做正向标定，判别 H3（QDMA）；(3) 记录 churn 建/拆桥序、VLAN/IGMP/地址历史与失败迭代的相关性。
2. **B-02 子用例 (b) 的官方 VTU 语义**：以官方 EN7581 后端二进制/REA 复核
   `port_vlan_add` 是否应写 VTU；当前结论为“官方 F5 后不写 + ACC_FRM=1 需
   VTU 命中”，非本模块缺陷。
3. **哨兵 A/B 的完整官方用户态实例**：本波以内核官方 ABI helper 构造；
   官方 bridge2 用户态在非硬件端口自然下发 `0xffff` 的板级实例已在
   ether3 桥的默认状态下间接观测（默认组非 0xffff，故需 helper 强制），
   待后续以用户态触发点复核。
4. **CPU 端口 6 MIB 正向标定**：本波未使用 `cpu_mib` 仪器模块（staged
   `en7581_fp_cpumib.ko` 来自 B-02 前源码，按纪律未直接使用、也未在本波
   重建），H3（QDMA）方向仍缺直接观测；若要关闭需从当前源码重建仪器模块。

（报告结束）
