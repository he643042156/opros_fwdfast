# wp12c49 — bridge2 模块化上板验收（Boot #49，kernel #146）

- 文档 ID：`WP12S11R7-BOARD49-20261205`
- 日期：2026-12-05（CST，服务器 `ax3lab`）
- 波次：wp12c49 / Boot #49；角色：板级单飞波次 agent；本报告即验收记录（S-3）。
- 生产镜像：`xg-md-fwdfast-p0-wp12s11r7-br2.itb` =
  `b4729890bdc0ff38ec7029bddcf9b5723e493248b47fb1af6eba762438c554f2`
  / 133,886,483 B（已上传 `/srv/tftp/xg-md/` 并复核）
  - kernel `#146` = `b73a1054b89991d22531066a2ed8c62d068a704830e765525d7b52f78ea2c8b3`
    / 17,088,750 B
  - fdt = `83ba0217c931c0115f9da549663cd678ee8fff9b0731c7c9ff303ab7d76f7d08`
    / 24,293 B
  - ramdisk = `c3d878e301293eb7469bf39cae320330a3be84a384ecf63e6cad42e2f00d6968`
    / 116,771,640 B；`bridge2.ko` =
    `1937f1866a72da31bea012890a0eedaaafa2270d958717803a369b11ec5b6027`
    / 3,241,824 B（`/ros/bridge2.ko` 与
    `/ros/lib/modules/6.18.60/net/bridge/bridge2.ko` 两处）
- 拓扑：lan2↔lan3 **短接在位**（两口 link-ok）；ether3（2.5G/GDM4）↔
  peer `192.168.70.2`（板 `192.168.70.1`）；lan4 管理链
  `192.168.50.136`；pon1 浮空。
- 纪律：R-06 单飞（外部 flock 全程持有，终态释放）；RAM-only；官方 CLI
  为仪器；串口全程留证；诚实负结果；REA/官方二进制为准；精确 PID 清理；
  不重建内核/模块（仅 boot-time 装载地址参数）；不手工终止慢速 switch 操作。

## 0. 结论速览

| 项 | 结果 | 关键证据 |
|---|---|---|
| G0 预检 | **PASS 34/34** | 锁、断电、relay `c110…`、FIT/initrd/kernel/symvers、bridge2 等模块源、ramdisk 成员证明、peer、无并发 driver、基线 export |
| 启动（同一 FIT） | **成功（含 boot-time 装载地址修正）** | 首次 `tftpboot 0x88000000` 报 `Error: fdt overwritten`（FIT 尾部 0x8FFAF212 越过 fdt 0x8fc00000）；以同一 FIT 改从 `0x87000000` 装载，`tftp_bytes=133886483` |
| G1 基线 + 模块装载证明 | **PASS 83/83**（verdict 自计 82/82） | banner `#146`；`bridge2` 两处哈希一致且位于 `switch` 之后；`/proc/modules` LIFO 复核；dmesg 0 `Unknown symbol`/`exported twice`/`disagrees`/`failing symbol_get`；宿主 `Module.symvers` `00124fcf…`；write-sect 0/0 |
| G2 官方奇偶安全门 | **PASS 36/36** | 五组 switch print、unicast-fdb 有界（0.16 s）、0x89FE ATU 命中 lan4、wp12v_ioctl PROBE_RC=0/PASS_SLOT_TAKEN、/export 0/0、0 crash |
| B-02 frame-types 矩阵 | **PASS（22/22 checks）** | H 端口三态入口行为 + PVC `ACC_FRM` 0x2210=`0x810001c0/c2/c1`；tagged 在 `admit-only-untagged` 下 br0 +0/线缆 +10 |
| B-02 哨兵 A/B | **PASS（8/8）** | 官方 ABI `ABRCTL_SET_SWITCH_GROUP`：0xffff 不学习 VLAN100 FDB；0 让路并学习 |
| B-01/IF-07/SW-11/IT-BR-02 V | **PASS（65/65 checks + 4 rows）** | B-01 ingress br0=90/线缆广播=90、egress br0.tx=10/eth3.rx=17、MFC=0x44444400；IF-07 ATU static port2；SW-11 删除后 t=0/1/2/5 s 无条目；V1 PASS、V2 5/5、V5 PASS（单次 enable、no E3） |
| Parity C1/C2/C5 | **PASS 13/13** | C1 CFC target3=`0x000b0040`(EN,mon3)、target4=`0x000c0040`(EN,mon4)、clear=`0x40`；C2 ERLCR 0→`0x00fa878f`→0；C5 三次 43–44 ms、table=2048、truncated=0 |
| fp_bridge_active/counter | **PASS 13/13** | 桥 `fb49-test` 后 active=1；6 帧 64 B → counter `[6,636,0,0]`（106 B/帧）；逐帧包 delta 1..6 |
| PPP/monitor 抽查 | **PASS 10/10** | `/ppp active print`、client print 0.17 s；dialing 客户端 monitor `status: disconnected`；无 wedge |
| C19 LAG 生命周期 | **PASS（有界；见 §10）** | mode-0 后端静默；mode-1×2 后端 `LAG group 0 enabled/disabled`；管理 lan4 窗口内掉线并自愈；flags 0x1003 |
| G6 终态 | **PASS（验证 boot 14/14；见 §11）** | `/export` 对 Boot #28 基线 0/0、write-sect 0/0、无残留、0 crash、0 symbol_get；断电 ≥32 s、板卡 OFF、锁 FREE |
| 台账 | 追加 **11 行**（Boot #49） | batch `WP12S11R7`；`4c6cb174…`（1,441 行）→ `8880507b…`（1,452 行） |

## 1. 输入与身份

### 1.1 FIT 成员与模块集

- `dumpimage -T flat_dt -p 0/1/2` 独立提取：
  - kernel `b73a1054…` / 17,088,750 B（与模块化报告一致；banner `#146`）；
  - fdt `83ba0217…` / 24,293 B；
  - ramdisk `c3d878e3…` / 116,771,640 B（newc 1,569 成员）。
- ramdisk 成员（`00_preflight/fit_member_proof.json`）：
  - `bridge2.ko` `1937f186…` / 3,241,824 B 两处；
  - `en7581_fp.ko` `9b87d899…` / 1,359,848 B；
  - `packet_hook.ko` `315586dc…` / 1,308,744 B（两处）；
  - `switch.ko`（生产）`678f0e0d…` / 549,336 B；
  - `bonding.ko`（6.18 补丁）`f684d450…` / 1,280,216 B；官方 5.6.3
    `a316a3a9…` / 164,416 B 未动；
  - `ppp_generic.ko`（6.18 K1）`6f9851ac…` / 556,816 B；官方 5.6.3
    `970e0d34…` / 44,440 B 未动；
  - ebtables 三件套 `c4c9044e…`/`a50ca017…`/`b38defba…`（6.18 路径）。
- 身份口径：Boot #48 家族 initrd 基础上仅新增两处 `bridge2.ko`；其余成员
  逐字节不变（模块化报告 §6.1 / §7.1）。

### 1.2 G0 预检（板断电）

**34/34 PASS**（`00_preflight/preflight_result.json`）：外部锁持有且 holder
活着（PID 3511170）；板 ping 100% loss；relay `C0 01` → `c110…`（13 B，
断电）；FIT `b4729890…`/133,886,483；initrd `c3d878e3…`/116,771,640；
宿主 `Image.gz` `b73a1054…`/#146；**新 `Module.symvers` 基线
`00124fcf…`/565,007 B**；bridge2/en7581_fp/packet_hook/bonding/switch/
官方 ppp 源身份；ramdisk 成员证明；无并发 boot driver；基线 export 存在；
peer eth4 `192.168.70.2` 可达。

- 诚实记录：宿主树 `ppp_generic.ko` 被 #146 的 `make modules` 刷新为
  `171d10c5…`（同 556,816 B）；交付 ramdisk 成员仍为 `6f9851ac…`，
  以 **ramdisk 成员为准**（G1 板侧复核 `6f9851ac…`）。`host_ppp_drift.txt`。

## 2. 启动与 FIT 装载地址（异常与处置）

- **首次尝试（`00_preflight` 后的生产启动）**：U-Boot `tftpboot 0x88000000`
  后 `bootm` 报：

  ```
  ## Loading fdt from FIT Image at 88000000 ...
     Load Address: 0x8fc00000
  Error: fdt overwritten
  Could not find a valid device tree
  AN758X>
  ```

  定因：FIT 体积随 bridge2 双份成员增至 133,886,483 B，装载于
  `0x88000000` 时尾部到 **0x8FFAF212**，越过 fdt 装载地址
  `0x8fc00000`；U-Boot LMB 判定 fdt 目的区与 FIT 源区重叠并拒绝。
  首次尝试串口：`logs/serial_boot49_attempt1_fdt_overlap.log`
  （板卡停留在 U-Boot 提示符，无 Linux 启动）。
- **处置（不重建任何产物）**：同一 FIT 改从 **0x87000000** 装载
  （`wp12y_boot49.pl` 的 boot-time 参数 `WP12I_LOADADDR`；
  `tftpboot 0x87000000` / `bootm 0x87000000`）。约束核算：
  FIT 尾部 = `0x87000000 + 0x07FB0D13 = 0x8EFB0D13 < 0x8fc00000`
  （余量约 12.9 MB）；内核解压终点约 `0x84800000`（Image 41,879,560 B）
  `< 0x87000000`；ramdisk 目的 `0x90000000+116,771,640` 不与 FIT 重叠。
- 第二次启动：`tftp_bytes=133886483`、PHY10 workaround 读写回验
  `bmcr_ok=1 pmsr_link_down_ok=1`、banner `#146`。
- **待办建议**：后续 FIT 的 ITS/装载脚本应固定 `0x87000000`（或把 fdt
  load 上调并留 ≥ FIT 体积余量），否则同类体积增长会再次触发该错误。
  本波未修改 ITS/镜像，只改 U-Boot 侧装载地址。

## 3. G1 基线健康与模块装载证明（83/83）

- banner：`Linux version 6.18.60 … #146 SMP Sat Dec 5 22:06:57 CST 2026`。
- 有效内核命令行（U-Boot bootargs，`wp12a_bootargs_b49.txt`）：

  ```
  ros.insmod=/packet_hook.ko,/phy_helper.ko,/switch.ko,/bridge2.ko,
  /air_en8811h.ko,/en7581_fp.ko,/xt_misc.ko,/cls_linear.ko,/cls_fw.ko,
  /ebtables.ko,/ebtable_filter.ko,/ebtable_nat.ko,/portinfo.ko,/ipip.ko,
  /sit.ko,/ip6_tunnel.ko,/ip6_gre.ko,/sch_htb.ko,/imq.ko
  ```

  （`kcmdline_insmod_bridge2_after_switch`、`kcmdline_bridge2_once` 均 PASS；
  串口可见 `compat: insmod /bridge2.ko`。）
- `/proc/modules`：20 个 Live 模块（19 个 insmod + `roscompat`）；新→旧
  索引 `packet_hook=18 phy_helper=17 switch=16 bridge2=15 air=14 fp=13`，
  即装载顺序 **packet_hook → phy_helper → switch → bridge2 → air_en8811h
  → en7581_fp → …**；`bridge2` 的 `refcount=0`（叶子消费者），
  `switch` refcount=1（en7581_fp），`packet_hook` refcount=18。
- 模块身份（板侧 sha256）：
  - `bridge2.ko` `1937f186…` 两处、3,241,824 B 两处；
  - `en7581_fp.ko` `9b87d899…`/1,359,848；`switch.ko` `678f0e0d…`/549,336；
  - `packet_hook.ko` `315586dc…`/1,308,744（两处）；
  - `bonding.ko` `f684d450…`/1,280,216；官方 5.6.3 `a316a3a9…` 未动；
  - `ppp_generic.ko` `6f9851ac…`/556,816（两处）；官方 5.6.3 `970e0d34…`
    未动；ebtables/ebtable_filter/ebtable_nat 三件套 Live。
- 宿主 `Module.symvers` = `00124fcfb2ab4d3896b38c84c1b10723ad74e3ba3fd2828a9a6f2a677a4b6c2a`
  /565,007 B（G1 内独立复核；波次要求的旧 `8d6da9db…` 检查已更新）。
- dmesg：`Unknown symbol`=0、`exported twice`/`disagrees`=0、
  `failing symbol_get`=0、`symbol_get` 行=0、Oops/panic/BUG/OOM=0；
  串口同型计数全 0。
- sysfs/guard：`/sys/kernel/fp_bridge_active`、`fp_bridge_counter` 存在
  （boot 时读取 `1`、`0 0 0 0`）；`fp_allowed` 第 14 行首值=1；
  console `.mem` `5a566ab8…`/2,162,712 B；en7581_fp 8 个参数默认值/权限
  全 PASS；debugfs `en7581_gsw/{matrix,vtu,atu,probe}` 在位。
- CLI：7.26beta7；`real_switch1` MediaTek；`/interface ethernet switch
  port print` 正常；write-sect **0/0**；boot 时无桥/无 bond。
- **首跑（保留）**：74 checks、4 FAIL（`cli_login_ok` 因非登录 shell 无
  `SSHPASS/ROS_PASSWORD`；`ev_power_off_hold/tftp_bytes/phy10` 因证据目录
  里的 driver 日志尚未同步）。补齐 `rosenv.sh` 与完整 EV 日志后
  **83/83 PASS**；`result_firstrun.json` 保留。

## 4. G2 官方奇偶安全门（36/36）

- `/interface ethernet switch print/host/port/vlan/rule` 五组正常；
  `unicast-fdb print` 0.16 s 有界返回（空表，不挂死）；
  0x89FE sub-11 ATU 命中 lan4（port=4、dynamic）；
  `wp12v_ioctl` `PROBE_RC=0`、`PASS_SLOT_TAKEN`、`PASS_VENDOR_PARITY`；
  `/export terse` 对 Boot #28 基线 **0/0**；串口/dmesg 0 crash。
- 结论：kernel #146 + bridge2 模块化在官方 CLI 面无回归。

## 5. B-02 frame-types 矩阵 + PVC ACC_FRM + 哨兵

### 5.1 H 端口矩阵（桥 `b49b02`，lan2 = `0 H ;;;` HW-OFFLOAD）

| frame-types | 注入 | br0 增量 | eth2 MIB rx packet | 判定 |
|---|---|---:|---:|---|
| admit-all | tagged VLAN100 | **+10** | +10 | PASS |
| admit-all | untagged | **+19** | +22 | PASS |
| admit-only-untagged | tagged VLAN100 | **+0** | +10 | **PASS（入口丢弃）** |
| admit-only-untagged | untagged | **+16** | +22 | PASS |
| admit-only-vlan-tagged | tagged VLAN100 | +0 | +10 | PASS（官方 F5 判据修正，见下） |
| admit-only-vlan-tagged | untagged | +0 | +10 | PASS（丢弃 untagged） |

- `admit-only-untagged` 下 tagged 帧到线（MIB +10）但 br0 +0：B-02 核心
  入口丢弃在 #146 + `bridge2.ko` 上保持。
- `admit-only-vlan-tagged` + tagged：PVC 已正确写 1，但官方 F5 语义下
  非 PVID tagged 成员不写 VTU（`vids=[0]`），帧被交换机丢弃；按 Boot
  #47 先例记录为**判据修正**，不是模块缺陷。

### 5.2 PVC ACC_FRM 寄存器证明（0x2210 = MT7530_PVC_P(2)）

| frame-types | 0x2210 实测 | ACC_FRM[1:0] |
|---|---|---|
| admit-all | `0x810001c0` | 0 = ACC_ALL |
| admit-only-untagged | `0x810001c2` | 2 = ACC_UNTAGGED |
| admit-only-vlan-tagged | `0x810001c1` | 1 = ACC_TAGGED |

六次读取序列 `0x810001c0,c0,c2,c2,c1,c1`；其余位不变。与 Boot #47
板级证明逐值一致（`30_b02/acc_frm_*.json`）。

### 5.3 switch-group 哨兵 A/B（官方 ABI）

桥 `b49sd`（ether3，非 H 端口，`frame-types=admit-only-untagged`）；
`ABRCTL_SET_SWITCH_GROUP`（104，描述符 `{104,ifindex,group,0}`）：

| switch_group | FDB（peer MAC，vlan 100）重学习 | 判定 |
|---|---|---|
| `0xffff`（非硬件哨兵） | **False**（软件 frame-types 丢弃） | PASS |
| `0`（真实组） | **True**（软件检查让路） | PASS |

ioctl 两次 `ASG_RC=0`（`BR=br0 PORT=eth1`）；哨兵 8/8 checks PASS。

## 6. 桥行为回归（B-01/IF-07/SW-11/IT-BR-02 V）

- **B-01**：lan3→短接→lan2→桥→CPU，100×UDP 广播：
  ingress `br0.rx +90`、lan2 MIB `rx broadcast +90`；egress
  `br0.tx +10`、lan3 `eth3.rx +17`；MFC `0x44444400`
  （BC/UNM/UNU=0x44）——PASS。
- **IF-07**：`igmp-snooping=yes` 桥 `s49mdb`；`mdb add` 后
  ATU `01:00:5e:01:01:01 vid=1 port_mask=0x04 static=1`；remove 后消失。
- **SW-11**：重新 add 后删除，ATU 在 t=0/1/2/5 s 均无条目。
- **IT-BR-02 V 序列**（桥 `s49v` + lan2；每次仅一条
  `vlan-filtering=yes`，未执行 E3）：
  - V1（先地址后单次 enable）：RUNNING、地址无 `I`、connected `DAc`、
    `/ping 192.168.181.1` 2/2；
  - V2（VLAN100 tagged/untagged + 后置地址）×5：**5/5 确定性 PASS**；
  - V5（真实桥 netdev `br0` down/up + MTU 1400/1500 flap 后）：
    RUNNING/地址/DAc/ping 仍成立。
  - 判定：compact-notify 自愈路径在 #146 + 模块化桥下存活。
- 回归合计 **65/65 checks PASS + 4 rows**。
- **首跑（保留）**：37 checks、9 FAIL。定因：① 本链 `RosSession` 无
  `run_confirm` 方法，`vlan-filtering=yes` 从未执行（transcript 中的
  `AttributeError`；桥打印 `vlan-filtering=no`）；② `bridge_running`
  解析器要求 R 与桥名同一行，而 RouterOS detail 的 `0 R ;;;` 与
  `name="s49v"` 分行。修正为普通 CLI 命令 + 入口行 R 解析后重跑
  **65/65**；`regress_result_firstrun.json`/`transcript_firstrun.txt` 保留。

## 7. C1/C2/C5 有界 parity

- **C1 镜像**：官方 CLI `mirror-source=lan2 mirror-target=lan3` →
  CFC `0x04` = `0x000b0040`（EN=1、monitor=3）；target lan4 →
  `0x000c0040`（EN=1、monitor=4）；清除 → `0x40`。与 Boot #46/#47/#48
  官方 CLI parity 口径一致；per-port RX_MIR 源位不由该 store 路径设置
  （既有记录）。
- **C2 egress-rate**：lan3 `egress-rate=1M` → ERLCR `0x1340`
  0 → `0x00fa878f`（16,418,703）；清除 → 0。
- **C5 ATU 全表**：debugfs `en7581_gsw/atu` 连续 3 次读：每次 43–44 ms、
  `count=3 table=2048 truncated=0 seq=32/33/34`（单调）。
- 13/13 checks PASS。

## 8. fp_bridge_active / fp_bridge_counter（bridge2 模块）

- 无 ETH_P_ALL tap（`/proc/net/packet` proto 0003=0；sniffer 未运行）。
- 桥 `fb49-test`（lan2，admin-mac `02:11:22:33:44:55`）后
  `/sys/kernel/fp_bridge_active` = **1**（boot 时亦为 1）。
- 64 B 载荷 6 帧（lan3→短接→lan2，静态 ARP）：
  counter 前 `[0,0,0,0]` → 后 **`[6,636,0,0]`**（106 B/帧）；
  逐帧包 delta = 1..6，active 全程 1；eth2.rx 增量 1/2/3/12/13/14
  （后三帧含后台噪声）。
- 13/13 checks PASS。
- **首跑（保留）**：13 checks、2 FAIL（`port_forwarding` 判据假设
  protocol-mode=none 有 `state=forwarding`；`traffic_punted` 再次命中
  Boot #48 已登记的 dbgsh 双提示符吃掉 `eth2.rx_packets` 首字段）。
  修正判据（H 入口行 + 以官方 counter 为准）并加入提示符剥离解析后重跑
  **13/13**；首跑 JSON/transcript 保留。

## 9. PPP / monitor 抽查

- `/ppp active print` 0.17 s（空表）；`/interface pppoe-client print
  detail` 0.17 s（无客户端）。
- 在 lan3 上创建 dialing 客户端 `b49ppp`（无 PPPoE 服务器）：
  `monitor … once` 0.16 s 返回 `status: disconnected`（预期）；
  `print detail` 显示客户端对象；`/ppp active` 仍 0.16 s 响应。
- 客户端 **disable 不 remove**（PPP 生命周期 wedge 纪律），RAM-only
  状态由终态断电清除；dmesg 大小写敏感扫描 0 crash（首跑的 `debug:`
  大小写不敏感假阳性已按 Boot #48 记录修正）。
- 10/10 checks PASS。

## 10. C19 LAG 生命周期（有界，no assist）

- 官方 CLI bond `b49-c19`（lan3+lan4，10 s 窗口后删除），三轮：
  - **mode-0**（默认 balance-rr）：后端 **静默**（串口窗口无
    `LAG group 0 enabled/disabled`）——官方 parity；
  - **mode-1**（active-backup）×2：后端
    `LAG group 0 enabled: ports 3+4 (bond 1)` → `disabled (member 3
    left); remaining member restored`。
- 管理 lan4 在每轮窗口内掉线并自愈：三轮 drop/back 均为
  **31.1 s / 44.1 s**（timeline 见各 `c19_*_timeline.json`）；
  bond 删除后 eth3/eth4 flags=`0x1003`；内核视图
  `eth4 UP 192.168.50.136/24` + `192.168.50.0/24 dev eth4` 每轮恢复。
- 寄存器（probe 回读）：SSP3/SSP4=`0xffff`（FID1 bits `0xC`=3）、
  PCR3/PCR4=`0x00400000`（matrix `0x40`，CPU-only），三轮一致；
  `Releasing backup interface`/`is being deleted` 均出现。
- 未使用任何人工 port disable/enable 辅助（安全调度器仅在 +180 s
  上游不可达时兜底，本波未触发）。
- **首跑/判据修正（诚实登记）**：首跑 12 FAIL 全部来自两个判据缺陷：
  ① `oob_reg` 的 dmesg `tail -2` 里包含了上一条 probe 记录，正则取到
  **上一条**（0x2300/0x2400）而非本次 offset，导致 ssp3/pcr3/ssp4/pcr4
  读成 `0xffff/0xffff/0x400000/0xffff`；② `lan4_ip_route_present` 用
  RouterOS `/ip address` 判据，而管理地址由 bootargs `ros.ip` 施加在
  **内核 netdev 层**，不在 RouterOS 地址库。修正为“按请求 offset 匹配
  最后一条 probe 记录”与“内核视图（`ip -br addr` + `ip route`）判据”后，
  以同一批原始证据做**无上板复算**（`c19_reparse_summary.json`）：
  m0/m1r1/m1r2 三轮 **verdict=true、fails=[]**，总体
  **VERDICT_ALL=true**。首跑 `c19_result_firstrun.json` 原样保留。
- 判定：**PASS（有界）**。

## 11. G6 终态与验证 boot

- **初清**：移除 b49/s49/fb49 测试桥、VLAN、地址、ARP、交换机镜像/
  限速、scheduler/script、客户端与 bond；write-sect 0/0；无测试残留。
  初清 `/export` 为 **2 增 1 删**（cleanup 自身 `egress-rate=0` 引起的
  两行 `ingress-rate=0bps`，以及 lab 默认路由 `0.0.0.0/0 via 10.0.2.2`
  在清理窗口缺失）——与 Boot #46/#48 同型；`g6_dmesg_crash_0` 的
  FAIL 是 `~ # 0` 提示符解析缺陷（实际 crash 计数 0）。按流程执行
  **验证 boot** 作为最终判据。
- **验证 boot**（同一生产 FIT，read-only）：G6VERIFY **14/14 PASS**：
  `/export` 对 Boot #28 基线 **0/0**、write-sect **0/0**、无测试残留、
  dmesg/串口 0 crash、0 `symbol_get`；`tftp_bytes=133886483`
  （同一 FIT，装载地址 0x87000000）。
- **终态**：relay `D0 01` 断电 hold 32.0 s → `c110…`；ping `.135/.136`
  100% loss；板卡 **OFF**；外部锁 holder 终止、`flock -n` rc=0
  （**FREE**）；无 boot driver 残留。
- 串口：生产（主 boot）365,599 B / `6c74cfac…`（0 crash、0
  `symbol_get`、0 `Unknown symbol`/ENOEXEC/OOM；1 次 Starting kernel）；
  验证 boot 79,642 B / `26b55c5c…`（0 crash、0 `symbol_get`）。

## 12. 台账

- 追加 **11 行**（Boot #49），batch `WP12S11R7`，append-only：
  `4c6cb1746da6da7721dc9ff8bf39dfd201e6bfd6b093de16794c860d34d930aa`
  （1,441 行）→
  `8880507b9e40b266a65478afb34e43c98a59d95cd4fff0c9feefdf5d3547e067`
  （**1,452 行**，+11；`90_cleanup/ledger_append_b49.json`）。
- 行 ID：`WP12S11R7-BR2-MODULE`、`-G1`、`-G2`、`-B-02`、
  `-B-02-SENTINEL`、`-G4`、`-C1C2C5`、`-FPBA`、`-PPP`、`-C19`、`-G6`
  （boot 装载地址异常记录于 G1/本报告）。

## 13. 仓库同步

- 新增 `modules/bridge2/`（41 源文件 + Makefile + `bridge2-vs-intree.patch`；
  与 canonical 树逐字节一致）；
- `kernel/patches/0004-kconfig-bridge2-module-deps.patch`、
  `kernel/config/wp12s11r7_bridge_n.diff`、
  `kernel/config/xg-040g-md-realdev-bridge2-module.config`；
- `docs/campaign/bridge2_fidelity/wp12s11r7_bridge2_moduleization.md` +
  `wp12s11r7_evidence/`（QEMU/REA/prestate/build 文本，47 文件）；
- `docs/board/reports/board31_wp12c49/`（本报告 + 全量文本证据 +
  `SHA256SUMS.board49`）；
- `docs/RESEARCH-STATE.md` §12、`docs/board/BOARD_BOOT_LEDGER.md`、
  `MANIFEST.md`、`README.md`、`modules/README.md`、`kernel/PATCHES.md`、
  `docs/README.md`；台账副本；`SHA256SUMS` 与
  `modules/SHA256SUMS.modules` 重生成；
- 提交并推送 **origin（GitLab）+ github** 两远端，`git ls-remote` 复核。

## 14. 诚实异常、判据修正与待证

1. **FIT 装载地址重叠**（§2）：首次启动失败于 U-Boot `fdt overwritten`；
   同一 FIT 以 boot-time `0x87000000` 装载成功。未重建内核/FIT/模块。
   建议后续把装载地址固化到 ITS/驱动并加体积校验。
2. **G1 首跑 4 FAIL**：`ROS_*` 凭据未加载 + driver EV 日志未同步；
   修正后 83/83，首跑保留。
3. **IT-BR-02 首跑 9 FAIL**：`RosSession.run_confirm` 不存在导致
   `vlan-filtering=yes` 未执行；RUNNING 解析跨行缺陷。修正后 65/65，
   首跑 transcript 保留。
4. **item-3 首跑 2 FAIL**：protocol-mode=none 无 STP state 字段；
   dbgsh 双提示符吃首字段（Boot #48 同型）。修正后 13/13，首跑保留。
5. **PPP 首跑 1 FAIL**：大小写不敏感 `BUG:` 命中
   `printk: debug: ignoring loglevel`（Boot #48 已登记假阳性）。
   修正后 10/10。
6. **宿主 ppp_generic 漂移**：`#146` 构建刷新宿主树 `.ko`
   （`171d10c5…`）；交付 ramdisk/板侧仍 `6f9851ac…`，以前者为准。
7. **C19 首跑 12 FAIL（判据缺陷，非行为缺陷）**：① `oob_reg` 取到
   dmesg 中的上一条 probe 记录（`tail -2` 含旧行）→ 按请求 offset 取
   最后一条后 SSP/PCR 全部正确；② `/ip address` 判据不适用于
   bootargs `ros.ip` 的内核层管理地址 → 改用 `ip -br addr`/`ip route`
   内核视图。无上板复算三轮全 PASS，首跑保留。
8. **C19 窗口内 PTGC 快照仍不可得**（历史仪器限制）；每轮恢复后的
   SSP/PCR 回读有效，窗口内不把未观测写成 PASS。
9. **待证/遗留**：① 后续 FIT 的装载地址固化；② `switch_sched_mc_flood_update`
   在 6.18 桥源码中仍为 TODO（S-1-06，官方 bridge2 调用它）；③ 官方独立
   `bridge2_netfilter.ko` 未移植（S-1-05）；④ `br_fdb_add_or_refresh_by_netdev`
   精确 ABI（无消费者）；⑤ ebtables 三件套仍为 #142 期预编译件（#146
   可装载，长期应外部模块化）；⑥ IT-BR-01 维持 NOT-CLOSED（不在本波
   范围，未复现证据不变）。

## 15. 证据索引与自校验

- 交付目录 `$S/board31_wp12c49/`：
  - `00_preflight/`（G0 34/34、FIT/initrd/模块/symvers 身份、
    `fit_member_proof.json`、首次启动失败串口）；
  - `10_g1/`（result 83/83、proc_modules、dmesg、身份、参数、首跑）；
  - `20_g2/`（36/36）；
  - `30_b02/`（矩阵 + ACC_FRM）、`32_sentinel/`（A/B）；
  - `40_regress/`（B-01/IF-07/SW-11/IT-BR-02 V，65/65；首跑）；
  - `35_parity/`（C1/C2/C5 13/13）；
  - `45_item3/`（13/13；首跑）、`50_ppp/`（10/10；首跑）；
  - `36_c19/`（三轮有界；首跑/寄存器/串口窗口）；
  - `90_cleanup/`（G6、台账 append、终态）、`91_g6verify/`；
  - `logs/`（boot driver EV、gate 运行日志）、`tools/`（复现脚本）。
- 串口：`/home/free/real/wp11/wp12c49-boot49.log`（主 boot，
  365,599 B/`6c74cfac…`）、`wp12c49-verify.log`（验证 boot，
  79,642 B/`26b55c5c…`）、
  `board31_wp12c49/logs/serial_boot49_attempt1_fdt_overlap.log`
  （首次失败，未进入 Linux）；均 0 crash、0 `symbol_get`。
- 自校验：交付目录 `SHA256SUMS`（排除自身）由脚本生成并
  `sha256sum -c` 复核；仓库报告目录 `SHA256SUMS.board49` 同法。
