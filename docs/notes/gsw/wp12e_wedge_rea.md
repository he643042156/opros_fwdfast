# WP12e P0/P1 REA 根因报告：admin-down 矩阵语义与 TX 队列 watchdog 环

- 角色：Wave 13d-parallel REA 子 agent（只读分析；本波**未改源码、未构建、未上板、未 git**）
- 日期：2026-12-01（UTC）
- 范围：board10 矩阵波暴露的两个缺陷
  - **P1**：`/interface set lan2 disabled=yes` 后 PCR 矩阵 0x44 → 0x40，与 wp12d C3「down 保留成员矩阵」的设计预期冲突；
  - **P0**：`disabled=no` 之后 `NETDEV WATCHDOG … transmit queue 1 timed out` → `switch0: restart_task` 不收敛循环 → 管理面丢失。
- 板级证据根：`$S/board10_gsw_matrix/`（`$S=/home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod/realdevice_merge/staging/wp12`）
  - 波次报告 `wp12_board10_gsw_matrix_report.md`，sha256 `b30178066cedd42f7c14f588512dcfe1a6581e7e36cc75c9562721c17cc8f617`（本波复核一致）
  - 串口环证据 `95_crash_observation/serial_45s_loop.txt`，sha256 `43bc8e0ebee0b6faa80ae808fa2629649190bc7acef03ebc7dfee5c0ffd984f9`（本波复核一致）
- 源码基线（本波读取时的 sha256）：
  - `$W/en7581_fp/en7581_gsw.c` = `da783b9ec68ce1cec557917b78a32d2f7ced8d6ad6b08d5a1897ae52169c7b1d`
  - `$W/en7581_fp/en7581_main.c` = `624fb2014c76e2edcd76204dfbbf735bfcc4fbb00b804f2303ca131914d10f2d`
  - `$W/en7581_fp/en7581_phy.c` = `d8c7d357b05aa9d44359f15248fcd9b7f5e366ec94c08a7f17f610648e55079f`
  - `$W/en7581_fp/en7581_txrx.c` = `c4ed829131d9220777f850700578fb43838ad6625037161256c9facb43870b2a`
  - `$W/switch/switch_core.c` = `5feffe8bd8ed20685618d633364e8b6e48bfb2e6f77799ff50e12dfd21c40bc2`
  - `$W/switch/switch_port.c` = `cc6e43019db5e0a948d1912e4395032ae41e4fe80b691bbfa8c9ca8e72cf15fa`
  - `$W/switch/switch_dev.c` = `97a6a079a52e9e753b0f12a5640b03055ace210ffd0817000aa72006c181384e`
  - `$W/switch/switch.h` = `5a704cfeb77ffde26fac2f33d48ecfad647fc1eb5f7abb88a639a5ee91401d87`
  - `$S/en7581_fp/wp12d_en7581_gsw_matrix.patch` = `403b55bdc7d7528eebbc99509ea9550c8697031b38f08c3e5f5e305cf5f816c5`
- REA 语料（服务器端，ARM ELF，REA 12.2/Ghidra）：
  - `$R/lib__modules__5.6.3__drivers__net__switch/functions/`（`$R=/home/free/xg-040g-md/fwdfast_rea/work/pseudocode`）
  - `$R/lib__modules__5.6.3__drivers__net__alder_eth/functions/`
- 导出证据：`$S/gsw/rea_evidence_wedge/`（本报告引用的反编译片段与内核/上游源码摘录，含 sha256 头）

> 证据纪律（R-10）：本报告每个结论都给出寄存器值、源码行号、语料函数地址或板级文件。凡不能由证据闭环的推断，均显式标注「推断/待证」。

---

## 0. 结论速览

| 编号 | 结论 | 证据强度 |
|---|---|---|
| P1 | **admin-down 清矩阵的不是 C3 的 `set_enabled` down 分支，而是官方 RouterOS 用户态 `net` 下发的 `SIOCDEVPRIVATE 0x89F4 sub=0`（isolation 1→0）**：`switch_port_set_isolation()` 计算 `clr = 组位图 − 本口`，经 `type->set_switched()` 走 `en7581_gsw_port_set_switched()` → `gsw_port_matrix()`，把全部用户口 PCR 写成 0x40、MFC 写成 0x40。C3 down 分支确实按设计保留了 PCR（只关 PMCR/PSC），但随后被 isolation-0 覆盖。 | 板级 dmesg + debugfs + 行级代码链；官方 alder 伪代码对照 |
| P1 判定 | **0x40-on-down 是官方一致行为（aligned）**：官方 alder `ppe_ops_set_enabled(0)` 只关 MAC/时钟、不动 switched mask；官方 `ppe_ops_set_switched(clr)` 同样按 clr 整组更新；官方 `net` 的 isolation-0 同样会清组。C3 down 代码**不需要改**，错的是 T4 的验收预期。 | 官方二进制伪代码 + 官方用户态 `net` 行为（板级实测） |
| P1-reflect | **新发现（独立缺陷）**：T1/T3 观测到的「入向广播被反送回入口口」根因是 **PCR 矩阵包含入口口自身 bit**。EN7581 GSW 的 per-port PCR 是字面 egress 集合，硬件不做 ingress 自动排除；上游 `mt7530.c`（显式支持 `ID_EN7581`/`ID_AN7583`）在每个成员口的 PCR 中写 **CPU \| 其他成员（不含自身）**。当前 `gsw_port_matrix()` 写 `members \| CPU`（含自身），与 alder 的 per-port mask 字面语义相同，但**不适用于 EN7581 GSW**。 | 板级 T1/T3 计数 + 上游驱动 + 行级代码 |
| P0 | **NETDEV WATCHDOG 是队列状态假阳性死循环**：`dev_close` → `switch_port_stop()` 的 `netif_tx_stop_all_queues()` 停掉全部 4 个 TX 队列；`dev_open` → 官方 `switch_port_open()` **只启动 queue 0**（vendor `0x1032e8`）；carrier-up 后 `phy_helper` 刷新 trans_start 并 `netif_carrier_on()` → linkwatch `dev_activate()` 武装 5 s watchdog；watchdog 对 stopped 且 `in_transmit:0` 的 queue 1 超时 → `switch_port_tx_timeout()` → 主设备 `switch_tx_timeout()` → `switch_restart_task()` 关闭并重开**全部**端口（含管理口 eth4）→ 重开又只启动 queue 0 → 永久循环。 | 串口 45 s 环 + 队列 dump + vendor 伪代码 + 6.18 内核源码 |
| P0 流量角色 | **流量不是触发器**：re-enable 后 ~5 s（carrier-up + watchdog_timeo）即由队列状态触发；03:59:20 的 120 帧突发晚于首个 watchdog；45 s 串口捕获期间**没有任何测试流量**，循环照常自维持。T1 反射是 1:1、非倍增，且 lan3 非桥成员，不构成 P0 的必要条件；但反射本身是独立风险（双口同桥时会真环）。 | 时间戳换算 + 串口无流量环 + T1/T3 计数 |
| P0 归属 | **P0 先于矩阵修复存在**：wp12d patch 只改 `en7581_gsw.c` 矩阵/debugfs、`en7581_fp.h` 声明、`en7581_main.c` probe 调用与注释；`ndo_tx_timeout`（`en7581_main.c:270`）与全部队列/定时器路径零改动。#135 的旧代码在同一个 admin flap 下会产生完全相同的 close/open 队列序列，同样 wedged。 | patch 逐 hunk + #135 旧行为重构 |

---

## 1. P1：admin-down 到底是谁清了 PCR

### 1.1 板级事实（T4）

| 阶段 | PCR2 | PMCR2 | PSC2 | MFC (BC/UNM/UNU) | 证据文件 |
|---|---|---|---|---|---|
| 预（成员） | `0x00440001` matrix=**0x44** | `0x0005e30b` | `0x000fff00` | **0x44** | `40_t4_flap/debugfs_t4_pre.txt` |
| `disabled=yes` 后 | `0x00400001` matrix=**0x40** | `0x00058300`（link 位清零） | `0x000fff10`（SA_DIS） | **0x40** | `40_t4_flap/debugfs_t4_disabled.txt` |
| `disabled=no` 后 | `0x00440001` matrix=**0x44** | `0x0005e30b` | `0x000fff00` | **0x44** | `40_t4_flap/debugfs_t4_reenabled.txt` |

admin-down 当刻的 dmesg（`40_t4_flap/dmesg_t4_down.txt`，sha256 `ca038805…`）：

```
[ 5882.870471] br0: port 1(eth2) entered disabled state
[ 5882.879145] eth2: set isolation from 1 to 0          <- switch.ko 0x105700 打印
[ 5882.891085] eth2: left allmulticast mode
[ 5882.895164] br0: port 1(eth2) entered disabled state
[ 5883.273181] eth3: phy link down
```

`set isolation from 1 to 0` 只由 `switch_port_set_isolation()`（`switch_core.c:357`，vendor `0x105700`）在 `old != iso` 时打印（`switch_core.c:369-373`），且 `iso=0` 只能由 `0x89F4` ioctl 传入（`switch_port.c:1899`；`0x89FE sub 10` 传的是 `port->iso_prev`，`old==iso` 不打印，`switch_port.c:1875-1883`）。因此该行是**官方用户态 `net` 下发了 isolation-0** 的直接证据。

### 1.2 PCR / PMCR / PSC 写者全集（本板路径）

| # | 写者（文件:行） | 触发上下文 | 写入 | T4-down 是否实际发生 |
|---|---|---|---|---|
| W1 | `en7581_gsw_port_set_enabled()` state==0（`en7581_gsw.c:1111-1120`） | `switch_port_stop()` → `type->set_enabled(…,0)`（`switch_port.c:1152-1153`） | PMCR link settings=0；PSC SA_DIS；**按 C3 不清 PCR** | **是**：PMCR 0x5e30b→0x58300、PSC 加 SA_DIS |
| W2 | `en7581_gsw_port_set_enabled()` state!=0（`en7581_gsw.c:1121-1140`） | `switch_port_open()`（`switch_port.c:1115-1116`）、`switch_post_start()`（`switch_core.c:866`） | 从 `mac->iso_bitmap+0x10` 重放 `gsw_port_matrix()`；PPBV1/PVC/PSC；PMCR link | 是（re-enable 后 0x44 恢复） |
| W3 | `en7581_gsw_port_set_switched()` → `gsw_port_matrix()`（`en7581_gsw.c:1064-1090` → `:621-638`） | `switch_port_set_isolation()` 的 `type->set_switched(port,set,clr)`（`switch_core.c:401-409`） | 全体用户口 PCR matrix + 全局 MFC | **是（决定性写者）**：iso 1→0 时 `clr=0` → PCR 全 0x40、MFC 0x40 |
| W4 | `gsw_port_pvid_program()`（`en7581_gsw.c:600-608`） | W2 up 分支 | PPBV1/PVC/PSC | 是（up） |
| W5 | `gsw_port_link_program_locked()`（`en7581_gsw.c:646-684`） | W2 up / `en7581_gsw_port_link_changed()`（`:1292-1310`） | PMCR link（up）或 0（down） | 是（链路 down/up） |
| W6 | `en7581_gsw_port_set_opts()`（`en7581_gsw.c:1375-1400`） | `0x89FE sub 8` → `type->set_opts` | PSC learning + **per-port MFC 位** | 窗口内未见（且会被 W3 覆盖，见 §4.6） |
| W7 | 初始化/静态下发：`en7581_gsw_cpu_port_config()`（`:688-724`）、`gsw_dsa_common_half()`（`:730-781`）、`gsw_ffsw_half()`（`:788-850`）、`en7581_gsw_apply_static()`（`:966-1024`）、`en7581_gsw_disable_ports()`（`:1027-1036`） | probe / `type->reset` / `type->stop` | CPU 口 PCR/MFC/CFC；用户口 PCR 清 0 或 CPU-only | 否（非 netdev close 路径） |
| W8 | `switch_port_stop()`（`switch_port.c:1143-1168`） | netdev `ndo_stop` | `netif_tx_stop_all_queues` + W1；无 PCR | 是（PMCR/PSC 由 W1 写；队列由 P0 讨论） |
| W9 | `switch_port_set_isolation()`（`switch_core.c:357-416`） | `0x89F4` / `0x89FE sub 10` / bond / `switch_post_start` | 组位图 `mac->iso_bitmap`，并调 W3 | 是（iso 1→0） |
| W10 | bridge2（`$K/net/bridge`，冻结） | 软件转发/泛洪 | **不写任何 switch 寄存器，不发 switch ioctl** | 否 |
| W11 | en7581 QDMA/TX-RX（`en7581_txrx.c`/`en7581_qdma.c`） | 数据面 | 只碰 QDMA 描述符/ring/统计；不写 PCR/PMCR/PSC | 否 |
| W12 | 官方用户态 `net` | `/interface set … disabled=…` | `SIOCDEVPRIVATE 0x89F4 sub=0/1` | **是（P1 的触发器）** |

> 结论：**唯一在 T4-down 时刻把 PCR2 从 0x44 写成 0x40 的写者是 W3**，由 W12 经 W9 触发。W1 确实执行了（PMCR/PSC 证据），但 C3 的 down 分支本身不写 PCR。

### 1.3 行级调用链（T4-down，`disabled=yes`）

1. 用户态 `net` 收到接口 disable，下发 `SIOCDEVPRIVATE 0x89F4`，`sub=0`。
2. `switch_port_ioctl_private()` `case 0x89f4: return switch_port_set_isolation(port, sub);`（`switch_port.c:1899`）。
3. `switch_port_set_isolation(port, 0)`（`switch_core.c:357`）：
   - `memcpy(snap, mac->iso_bitmap + 0x10, 16)`（`:365`）——group 1 快照，单口桥时为 `0x04`（port2 bit）；
   - `printk("%s: set isolation from %d to %d\n", …)`（`:370-373`）→ 板级 dmesg `eth2: set isolation from 1 to 0`；
   - `clear_bit(port->id, mac->iso_bitmap + old*16)`（`:375-377`）；
   - `clr = snap; clear_bit(port->id, clr)`（`:402-407`）→ `clr = 0x00`；
   - `bitmap_or(set, snap, clr, 128)` → `set = 0x04`；
   - `type->set_switched(port, set, clr)`（`:408`）。
4. `en7581_gsw_port_set_switched()`（`en7581_gsw.c:1064`）：
   - `members = (u32)clear[0]`（`:1077-1085`）→ `0`；
   - `gsw_port_matrix(fp, 0)`（`:1087`）。
5. `gsw_port_matrix(fp, 0)`（`:621-638`）：
   - `user = 0`，`ffp = BIT(CPU_PORT) = 0x40`；
   - 对每个用户口 i∈{2,3,4}：`m = (user & BIT(i)) ? ffp : BIT(CPU)` → 全 `0x40`，写 `MT7530_PCR_P(i)`（`:633`）；
   - 写 `MT753X_MFC`：BC/UNM/UNU = `0x40`（`:636-638`）。
6. 结果与 `debugfs_t4_disabled.txt` 完全一致：PCR2=`0x00400001`（matrix 0x40）、MFC=`0x40404000`。

**时序补充**：W1（`set_enabled(0)`）在 `switch_port_stop()` 中先执行，清 PMCR 导致 MAC link down（dmesg `br0: port … disabled` @5882.870），随后 `net` 的 isolation-0 才在 @5882.879 写入——即 **W3 是最后一次 PCR 写**。C3 down 分支在它自己执行的瞬间确实保留了 PCR，但被后续 W3 覆盖。这一点与 wp12d C3 的注释并不矛盾：C3 只承诺「set_enabled 不清 PCR」，没有、也无法阻止用户态 net 的 isolation 组变更。

另外，同一镜像更早的 uptime 1697 段（`dmesg_t4_down.txt` 头部）显示 `net` 的 isolation 状态机是异步的：`1→0` 后 0.28 s 又出现 `0→1`。因此验收必须在事件后**等待 ≥2 s 再采样**，不能以瞬时值判 PASS/FAIL。

### 1.4 官方 alder 对照（REA）

- **`ppe_ops_set_enabled`（`0x1118b8`，语料 `.../alder_eth/functions/0x1118b8.c`）**：`state==0` 时只做 `qca_gcc_uniphy_port_clock_set(uniphy,id,0)`、`port_mac_tx_status_set(id,0)`、`port_mac_rx_status_set(id,0)`、`FUN_001110e4(id)`（queue flush）与 `ppe_apply_port_opts()`；**不写 switched 成员记录**。即官方「端口 down」本身保留成员关系。
- **`ppe_ops_set_switched`（`0x111980`）**：消费第三参数 `clr`（`uVar4 = *param_3`），一次遍历把 `mask` 写入整组 per-port 记录；对不在 mask 且旧记录非 0 的端口调用 `FUN_001110e4(i)` 冲刷。即官方 isolation-0 也会把该口从 switched 组清除。
- **`ppe_apply_port_opts`（`FUN_00111648`）**：每口 mask = `记录 | 1`（bit0=CPU 强制置位），并按该口 4 个 option 字节分别门控 BC/MC/UNU 泛洪类型；非成员口（记录=0）得到 `(1<<port) | 1`。**官方没有全局 BUM 并集寄存器**，泛洪/转发掩码是每口一份。
- **触发者是官方用户态**：本板运行的就是 RouterOS 7.26beta7 官方 `net`（PON R1，未改），它在 admin-down 时下发 0x89F4 sub=0（§1.1 直接证据）。官方硬件上同样的 `net` 会做同样的 isolation-0 → `set_switched(clr)` → 清组。

### 1.5 判定与修复方向

**P1 判定：aligned（官方一致）。** 0x44→0x40 不是 C3 实现错误，而是「官方 net 在端口 down 时把该口移出 isolation group 1」这一官方行为的必然结果。wp12d 的验收判据（down 后 PCR 应保持 0x44）与官方行为冲突，**应以官方行为为准修订判据，而不是改代码去对抗 net**。

**必须保持的语义：**
- C3 的 `set_enabled(0)` 继续只关 PMCR/PSC、不清 PCR（官方 `0x1118b8` 对齐）；
- 不得为 isolation-0 增加「保留成员位」的特判（会重新引入 wp12d 修掉的 stale membership，且与官方 alder 冲突）；
- 不得在 down 分支清 PCR（当前已正确）。

### 1.6 附带发现（独立缺陷，建议 wp12e 一并修）：PCR 含自身 bit → 入向泛洪反射

**现象**（`10_t1_untagged/supp2/mib_ingress50.json`，sha256 `52d84409…`）：50 帧 paced 入向广播（lan3→线缆→lan2→桥→CPU）：

```
eth2 rx broadcast +52   (帧从线缆进入 port2)
eth2 tx broadcast +52   (同一批帧又被从 port2 发回线缆)
eth3 tx broadcast +52   (发送端)
eth3 rx broadcast +52   (反送帧到达 peer)
四向尺寸分布完全一致（43×1024-1518 + 8×512-1023 + 1×65-127），rx/tx drop=0
```

T3 控制实验（`30_t3_membership/debugfs_t3_c1_{removed,readded}.txt`）：离桥（MFC=0x40、PCR2=0x40）时反射消失；加回（MFC=0x44、PCR2=0x44）时反射重现，且计数 1:1（106 帧 → eth3 rx 106），没有倍增。

**软件桥不可能是反射源**：
- `bridge2/br_forward.c:53-61` `should_deliver()`：`skb->dev != p->dev` 才转发（hairpin 除外）。帧在 `switch_rx()`/`switch_rx_fast()` 中以 `port->dev`（eth2）交付（`switch_port.c:243-279`、`:289-319`），所以软件泛洪不会发回 eth2。
- `bridge2/fast_path.c:118-119`：广播/组播在 fast path 直接返回 NULL 走慢路径，不存在绕过 `should_deliver` 的硬件快速泛洪。

**硬件语义证据**：上游 `mt7530.c`（`ID_EN7581`/`ID_AN7583` 分支，`docs` 同源驱动）：
- `mt7530_update_port_member()`（`$K/drivers/net/dsa/mt7530.c:1490-1537`）：每个成员口 `p->pm = PCR_MATRIX(port_bitmap)`，其中 `port_bitmap = BIT(cpu) | 其他成员`，**不包含本口自身**（循环 `if (dp == other_dp) continue`，`p->pm` 从 CPU 位起步）；
- `mt7530_port_enable()/disable()`（`:1364-1404`）：disable 只清本口 PCR，enable 恢复缓存的 pm；
- CPU 口（`:1320-1345`）：`MFC` 置 CPU 口泛洪位，`PCR(CPU)=USER_PMAP`。

即：**MT753x/EN7581 的 per-port PCR 是字面 egress 集合，硬件不会自动排除入口口；正确的成员矩阵是 `CPU | 其他成员`，不含自身。** 当前 `gsw_port_matrix()`（`en7581_gsw.c:621-638`）写 `m = members | CPU`（含自身），与 alder 的 per-port mask 字面语义相同，但 alder 面向的是 PPE 记录语义（其硬件/流表是否隐式排除入口不可从代码判定），不能直接照搬到 EN7581 GSW。板级计数证明 EN7581 会发生自反。

> 说明：wp12d 设计（`wp12d_bridge_switch_rea.md` §3.4、差异表）明确写了「lan2 矩阵=CPU|2」，即设计本身包含了自身 bit；这是本次新发现的根因，**F1 是对设计的修正**，不是对 wp12d 实现的误读。
>
> 归因边界（待证）：板级实验同时改变了 PCR 自身 bit 与 MFC（0x44↔0x40），无法从现有证据 100% 剥离两者。按上游驱动与「MFC 是 CPU 侧泛洪掩码」的模型，PCR 自身 bit 是主因，MFC 不变（CPU|成员）即可；wp12e 需用 §5.2 的受控实验确认（F1 后若反射仍在，再按 H-MFC 分支处理）。

---

## 2. P0：NETDEV WATCHDOG → restart_task → isolation 环

### 2.1 时间线（板级）

- dmesg 捕获 `dmesg_t4_down.txt` 写于 **03:59:06.42Z**，末条时间戳 `5883.273` → 开机时刻 ≈ **02:21:03Z**（推断，基于单调时间戳换算）。
- T4 `disabled=yes` → `disabled=no`：`cli_enable.txt` mtime **03:59:06.59Z**（uptime ≈ 5883.4）。
- `monitor_reenabled.txt` / `debugfs_t4_reenabled.txt` 写于 **03:59:10.08/10.13Z**：lan2/lan3 已 `link-ok`，PCR2=0x44（系统尚正常）。
- 120 帧突发 `post_flap_traffic.json` 写于 **03:59:20.74Z**（uptime ≈ 5897.6）。
- `dmesg_t4.txt` 写于 **03:59:23.74Z**，内容为空（1 B）——compat shell 已不可用。
- 串口首次捕获 `serial_20s_noinput.txt` 从 uptime **6014.56** 开始（≈04:01:17Z），一开始就处于 watchdog 环中。

**推断**：re-enable 后 PHY link up（≈uptime 5885-5886）→ 5 s watchdog（`EN7581_WATCHDOG_TIMEO=500` jiffies @HZ=100，`en7581_fp.h:62`）≈ **5889-5891（03:59:12-14Z）**，早于 03:59:20.74 的突发。即突发不是触发者，而是在环已经形成后执行、随后 shell 失联。

### 2.2 机制链（每一环都有代码/证据）

| 步 | 事件 | 代码/证据 |
|---|---|---|
| 1 | admin-down：`dev_close(eth2)` → `ndo_stop` | 6.18 `__dev_close_many()` → `ops->ndo_stop`（`$K/net/core/dev.c:1811-1855`，`ndo_stop` 调用在 `:1851`） |
| 2 | `switch_port_stop()` 停掉**全部** TX 队列 | `switch_port.c:1148` `netif_tx_stop_all_queues(dev)` → 每个 queue 置 `__QUEUE_STATE_DRV_XOFF`（`$K/include/linux/netdevice.h:3700-3711`） |
| 3 | admin-up：`dev_open(eth2)` → `switch_port_open()` | `switch_port.c:1095`；`dev_open()`（`$K/net/core/dev_api.c:196-206`）→ `netif_open()`（`$K/net/core/dev.c:1793-1809`）→ `__dev_open()`（`:1742-1784`） |
| 4 | open 只启动 **queue 0** | `switch_port.c:1129` `netif_tx_start_queue(netdev_get_tx_queue(dev, 0))`；**vendor 伪代码同一行为**：`0x1032e8` 只对 `dev->_tx[0].state` 原子清 bit0（`FUN_00108c64(...,mask=1)`），见 `rea_evidence_wedge/switch_0x1032e8_port_open.c` |
| 5 | queue 1-3 仍是 `DRV_XOFF`（stopped） | 板级 dump：`queue1..3 stopped:1`（`serial_45s_loop.txt`） |
| 6 | `switch_port_open()` 把全部 queue 的 `trans_start = jiffies+1000` | `switch_port.c:1122-1128`；vendor `0x1032e8` 同 |
| 7 | PHY link up：phy_helper 刷新全部 queue 的 `trans_start=jiffies` 并 `netif_carrier_on()` | `phy_helper/phy_core.c:587-593`（dmesg `eth2: phy link up (1000/full)` 即此函数打印） |
| 8 | carrier-up → linkwatch → `dev_activate()`：`transition_one_qdisc()` 再写 `txq->trans_start=jiffies`，`netdev_watchdog_up()` 武装 5 s 定时器 | `$K/net/core/link_watch.c:166-185`；`$K/net/sched/sch_generic.c:1273-1299`；`transition_one_qdisc()`（`:1256-1271`，写 trans_start 在 `:1268`），`netdev_watchdog_up()` 在 `:1296` |
| 9 | 5 s 后 `dev_watchdog()` 在 queue 1 上触发：`netif_xmit_stopped(txq)` 且 `trans_start+watchdog_timeo` 已过 | `$K/net/sched/sch_generic.c:501-565`（判定 `:520-533`，回调 `:538-545`）；板级 `NETDEV WATCHDOG … queue 1 timed out 5010 ms` |
| 10 | `ndo_tx_timeout` = `switch_port_tx_timeout()`：打印全部队列状态后转主设备 | `switch_port.c:1349-1372` |
| 11 | 主设备 `ndo_tx_timeout` = `switch_tx_timeout()`（`en7581_main.c:270`）：`queue_work(restart_work)` | `switch_core.c:1055-1062` |
| 12 | `switch_restart_task()`：rtnl → `switch_close_all_ports()` → **dev_close 全部端口**（mac->ports 中的 eth2/eth3/**eth4 管理**）→ 对原来 IFF_UP 的端口 `dev_open()` | `switch_core.c:1004-1045`；vendor `0x1055b0` 同（`rea_evidence_wedge/switch_0x1055b0_restart_task.c`） |
| 13 | 每个 `dev_open` 又走步 3-4：只启动 queue 0 → 回到步 5 | 同上 |
| 14 | 每个 close/open 让官方 `net` 重做 isolation 1→0 / 0→1 与 br0 状态翻转；eth4 每 ~8 s 被关一次 → 管理面丢失 | 串口环中每周期都有 `set isolation from 1 to 0` / `0 to 1`、`eth4: phy already enabled`、`eth4: phy link up` |

**为什么是 queue 1，而不是 queue 0？** `dev_watchdog()` 从 i=0 开始找第一个「stopped 且超时」的队列（`:516-533`）。queue 0 已被 `switch_port_open()` 启动，queue 1 是第一个停着的，所以日志报 queue 1；`switch_port_tx_timeout()` 的 dump 同时显示 queue 2/3 也是 `stopped:1 in_transmit:0`。

**为什么不是 `switch_hang_check`？** 该 hang 检测器被 `mac->flags |= 1` 显式关闭（`en7581_main.c:373`；`switch_core.c:1226` `if (mac->flags & 1) continue`），所以本板的 restart 只来自 netdev watchdog，不来自 hang 检测。

**为什么 `in_transmit:0` 证明不是队列预算/拥塞？** `switch_port_check_queue()` 只在 `in_transmit >= mac->max_tx_buffers_per_port` 时 `netif_tx_stop_queue()`（`switch_port.c:869-885`）。本板 `max_tx_buffers_per_port = tx_buffer_count/port_count − tx_reserve = 0x800/7 − 1 ≈ 291`（`switch_type.c:587-588`；`EN7581_TX_BUFFER_COUNT=0x800`）。dump 中 `in_transmit:0`，远低于阈值，说明 stop 不可能来自预算路径，只能来自 `netif_tx_stop_all_queues()`（即 close 路径）。

### 2.3 为什么循环不自收敛

`switch_restart_task()` 的动作是「关闭所有端口 → 重新打开原来 up 的端口」，它不会修复「open 只启动 queue 0」这一根因，反而**重复制造**同一状态。每轮周期 ≈ 5 s（watchdog_timeo）+ ~3 s（link up/隔离恢复）≈ 8 s，与串口证据的 6102→6110→6118→6126→6134 完全吻合。没有任何状态会随轮次累积到收敛条件；即使链路层最终稳定，只要 queue 1-3 仍 stopped，5 s 后必然再次超时。

### 2.4 CPU 广播回环是否贡献（Q4）

**结论：不是 P0 的触发器，也不维持循环；但反射本身是独立缺陷（§1.6），在「lan2+lan3 同桥」拓扑下会变成真实环。**

模型（T4 时刻的实际状态）：
- 成员态：PCR2=0x44（含自身）、PCR3/4=0x40、MFC=0x44；lan2↔lan3 短接线在位。
- 入向广播从 lan3 发出 → port2 入 → 一份到 CPU（br0.rx）→ RouterOS 桥处理；另一份按 §1.6 的归因（PCR2 含自身 bit，H-MFC 待 wp12e 实验最终确认）由 GSW 从 port2 反送 → 线缆 → port3。
- port3 不是桥成员（PCR3=0x40 仅 CPU），反送帧到 CPU 后交给 eth3/lan3 的 IP 栈；**不会再次进入 br0 泛洪**，因此在这条短接线 + 单口桥拓扑下是 1:1 反射，不是无界环。
- 计数证据：50 帧 → 52/52/52/52；T3 加回 106 帧 → eth3 rx 106（1:1）。没有倍增。
- 45 s 串口捕获期间**没有测试流量**，watchdog 环照常重复（`serial_45s_loop.txt` 全程只有 link/隔离/重启日志）。因此 P0 的持续性不依赖反射或任何流量。

若把 lan2、lan3 同时放进同一软件桥（当前明确禁止的拓扑），反射帧会经 port3→CPU→软件桥再泛洪到 port2→线缆→port3……形成真正的无界 CPU/线缆环；这与 P0 是不同的失效，但同样必须靠 F1（以及拓扑纪律）避免。

### 2.5 官方 alder 的泛洪/MFC 设计对照（Q4 对照项）

- 官方 alder **没有全局 BUM 并集寄存器**。`ppe_apply_port_opts()`（`0x111648`）为每个端口写一份 8 字节配置：`mask = 记录 | 1`（bit0 = CPU 强制位），record 为 0 的非成员口得到 `(1<<port)|1`；BC/MC/UNU 由该口 4 个 option 字节分别门控（`*(u32*)(e+0x1c)`/`+0x20`/`+0x24`）；随后 `ppe_flush_flow(0xffffffff,0)`。
- 官方 `set_switched(clr)` 的 `mask` 包含调用口自身（isolation 组位图），官方代码**没有显式排除入口口**；是否自反取决于 PPE 硬件语义（代码不可见）。
- EN7581 GSW 的对应模型：per-port `PCR`（字面 egress 集合，需自排除）+ 全局 `MFC`（CPU 侧 BUM 泛洪掩码，steady state = CPU|成员，等价于上游 `BR_FLOOD/BR_MCAST_FLOOD/BR_BCAST_FLOOD` 全开时的位图）。
- **决策**：wp12e 只修 PCR 自身 bit（F1），**保持 MFC = members|CPU 并集不变**；不得把 MFC 改成「排除入口口」——MFC 是全局寄存器，无法按入口口区分，且 CPU 发起的泛洪需要用户口位；也不在本波引入 per-port flood-opt 门控（见 §4.6 风险）。

### 2.6 P0 是否先于矩阵修复（Q5）

**是，P0 先于 wp12d 矩阵修复存在；#135 在同样的 admin flap 下会同样 wedged。**

论证：
1. **补丁范围**：`wp12d_en7581_gsw_matrix.patch` 的 12 个 hunk 只落在 `en7581_gsw.c`（矩阵/debugfs/端口审计）、`en7581_fp.h`（原型）、`en7581_main.c`（probe 调用 debugfs/validate + 注释）。`ndo_tx_timeout`（`en7581_main.c:270`）、`switch_port_open/stop`、`switch_restart_task`、watchdog/queue 状态与定时器路径**零改动**。
2. **触发路径**：P0 的步 1-14 全部位于冻结 `switch.ko` + 6.18 netdev core + phy_helper，与 PCR/MFC 数值无关。admin flap 的 close/open 序列在 #135 完全相同。
3. **#135 旧代码重构**（从 patch 删除行还原）：
   - 旧 `gsw_port_matrix(fp,id,members)`：只写调用口 `PCR_P(id)=members`，`MFC=members`；
   - 旧 `set_switched()`：`members = CPU | set[0]&USER_PMAP`，忽略 `clear`；
   - 旧 `set_enabled(0)`：`PCR_MATRIX_CLR`；`set_enabled(!=0)`：`PCR=CPU-only`。
   - 在 admin-down：`set_enabled(0)` 清 PCR2；随后 net 的 isolation-0 调旧 `set_switched(set=snap|clr=0x04)` → `members=0x44` → PCR2 又写回 0x44（旧代码用 set 的 stale 语义），MFC=0x44。**矩阵数值与 wp12d 不同，但队列状态序列完全相同**：close 停全部队列 → open 只启 q0 → watchdog → restart → 环。
   - 旧代码同样把自身 bit 写进 PCR（`members` 含 port bit），所以 **T1 反射在 #135 也存在**。
4. **板级旁证**：dmesg 中 uptime 1697 段的 isolation 1→0/0→1 行为在 wp12d 镜像里早已存在（更早波次），不是本补丁引入；P0 首次出现只是本波第一次执行 admin flap。

**结论**：P0 是冻结框架（vendor switch.ko 的 open 只启 q0）与 6.18/phy_helper 的 carrier/watchdog 组合下的既存缺陷；wp12d 矩阵修正既未引入也未加重它。之所以在 T4 才暴露，是因为 T1/T2/T3 都没有做过 admin close/open。

---

## 3. wp12e 修复规格（F1–F4）

> 原则（S-1）：每处改动都要有 REA/板级证据、独立可回退 patch、staging notes 豁免条目（理由/影响面/验证）。以下只给规格，本波不改源码。

### 3.1 F1（P1-reflect，必需）：`gsw_port_matrix()` 对成员口排除自身 bit

- 文件/函数：`$W/en7581_fp/en7581_gsw.c` — `gsw_port_matrix()`（`:621-638`）
- 变更（仅矩阵合成，不改 MFC）：

```c
/* 现状（含自身） */
m = (user & BIT(i)) ? ffp : BIT(EN7581_GSW_CPU_PORT);

/* F1 后（CPU | 其他成员，排除自身） */
m = (user & BIT(i)) ?
    ((user & ~BIT(i)) | BIT(EN7581_GSW_CPU_PORT)) :
    BIT(EN7581_GSW_CPU_PORT);
```

`ffp = user | BIT(CPU)` 与 `MT753X_MFC` 写入保持不变。

- 证据：
  - 板级反射计数：`10_t1_untagged/supp2/mib_ingress50.json`（sha256 `52d84409…`）；T3 控制：`30_t3_membership/debugfs_t3_c1_{removed,readded}.txt`。
  - 上游 `mt7530_update_port_member()`（`$K/drivers/net/dsa/mt7530.c:1490-1537`）：`p->pm = BIT(cpu) | 其他成员`；`mt7530_port_enable/disable()`（`:1364-1404`）；CPU 口（`:1320-1345`）。
  - REA 对照：官方 alder `0x111980`/`0x111648` 是每口 mask（含自身）的 PPE 记录语义，不能按字面移植到 GSW 的 PCR；GSW 的寄存器语义以上游 `ID_EN7581` 驱动为准。
- 预期行为：
  - 单口桥成员：PCR2 = CPU-only（0x40，和 down/非成员相同），MFC = 0x44；**入向广播不再从 port2 反送**；
  - 双成员 {2,3}：PCR2 = CPU|3 = 0x48、PCR3 = CPU|2 = 0x44、PCR4 = 0x40、MFC = 0x4c（不再是对称的 0x4c/0x4c）；
  - 非成员：PCR = CPU-only（不变）。
- 影响面：所有桥/隔离组更新（0x89F4、0x89FE sub10、bond、up 重放）。CPU 口 PCR（USER_PMAP）与非成员口不变；CPU 发起的单播/泛洪走 CPU 口 PCR 或 per-port tag，不经用户口 PCR。
- 回退：独立 patch，`patch -p1 -R`；回退后 `en7581_gsw.c` 必须等于 `da783b9e…`。
- **待证/回退分支 H-MFC**：F1 后在 §5 的 paced 入向广播测试中若仍观测到 eth2 tx ≈ 入向帧数，则说明 GSW 泛洪走 MFC 而非 PCR；届时不得盲目改 MFC 为「排除入口」，而应另立实验：临时把 `MT753X_MFC` 的 BC/UNM/UNU 置为 CPU-only（保留 PCR 成员矩阵），确认反射是否消失；只有实验证明 MFC 是来源时，才设计「CPU 侧泛洪改用 per-port tag/flood tag、MFC 只留 CPU 位」的方案（涉及 `en7581_tx_skb()`/`en7581_tx_fast()` 的 flood tag 语义，需单独 REA/评审）。

### 3.2 F2（P0 根因，必需）：`set_enabled(state != 0)` 启动全部 TX 队列

- 文件/函数：`$W/en7581_fp/en7581_gsw.c` — `en7581_gsw_port_set_enabled()`（`:1092-1151`）
- 变更：在 up 分支 `spin_unlock_irqrestore(&fp->gsw_lock, flags)` 之后、`netif_carrier_on/off` 之前加入

```c
if (state != 0) {
    netif_tx_start_all_queues(port->dev);   /* 补上 vendor open 只启 q0 的缺口 */
    if (link_up)
        netif_carrier_on(port->dev);
    else
        netif_carrier_off(port->dev);
}
```

- 调用上下文：`set_enabled(…,1)` 只在 RTNL 下的 `switch_port_open()`（`:1115-1116`，此时 `in_transmit` 已在 `switch_port.c:1112-1113` 清零）与 `switch_post_start()`（`switch_core.c:866`）发生；`netif_tx_start_all_queues()` 是 `netdevice.h:3660-3672` 的 inline，逐队列清 `__QUEUE_STATE_DRV_XOFF`，可在 RTNL 上下文安全调用；不得在 `gsw_lock` 内调用。
- 证据：
  - vendor `switch_port_open`（`0x1032e8`）确实只启动 q0（`rea_evidence_wedge/switch_0x1032e8_port_open.c`），但其官方框架在 `switch_post_start`（vendor `0x5ae0`，`switch_core.c:851-874`，`set_enabled` 在 `:866`）对 IFF_UP 端口是「清 STACK_XOFF + 逐队列 `netif_tx_wake_queue`」——即 vendor 自身的启动路径要求**全部队列**可用；`switch_port_open` 只启 q0 是 vendor 在 5.6.3 + alder 平台上的潜在缺陷。
  - 6.18 的 `dev_open()`/`dev_activate()` 不会替驱动启动队列（`$K/net/core/dev_api.c:196-206`、`$K/net/core/dev.c:1742-1811`、`$K/net/sched/sch_generic.c:1273-1299`）；`phy_helper` 在 link-up 时只刷 `trans_start` 并 `netif_carrier_on()`（`phy_core.c:587-593`），随后 linkwatch `dev_activate()` 武装 watchdog（`link_watch.c:166-185`、`sch_generic.c:501-565`）。因此本平台必然 5 s 超时。
  - 板级：`serial_45s_loop.txt` 的 `queue1..3 stopped:1 in_transmit:0`。
- 影响面：仅端口 open/up 路径；down 路径不变（`switch_port_stop()` 在调用 `set_enabled(0)` 之前就自行 `netif_tx_stop_all_queues()`，`switch_port.c:1148`）。对 eth2/eth3/eth4 一致生效；`switch_post_start()` 的 state=2 调用也会启动全部队列（与它随后的 wake 语义一致）。
- 回退：独立 patch；回退后 `en7581_gsw.c` 恢复 `da783b9e…`。

### 3.3 F3（P0 防线，建议）：主设备 `ndo_tx_timeout` 假阳性恢复

- 文件/函数：`$W/en7581_fp/en7581_main.c` — `en7581_master_netdev_ops`（`:248-272`），新增 `en7581_master_tx_timeout()`

```c
static void en7581_master_tx_timeout(struct net_device *dev, unsigned int txqueue)
{
    struct switch_mac *mac = netdev_priv(dev);
    bool inflight = false;
    u32 i, q;

    if (!mac) {
        switch_tx_timeout(dev, txqueue);
        return;
    }

    for (i = 0; i < mac->port_count && i < 128; i++) {
        struct switch_port *port = mac->ports[i];
        struct net_device *pdev;

        if (!port || !(pdev = READ_ONCE(port->dev)))
            continue;
        for (q = 0; q < pdev->num_tx_queues && q < 128; q++) {
            struct netdev_queue *txq = netdev_get_tx_queue(pdev, q);

            if (!netif_xmit_stopped(txq))
                continue;
            if (port->tx_queues[q].in_transmit > 0) {
                inflight = true;    /* 真有在途帧：交给 vendor restart */
                continue;
            }
            /* 空队列假阳性：只唤醒并刷新 trans_start，不做芯片级 restart */
            netif_tx_wake_queue(txq);
            WRITE_ONCE(txq->trans_start, jiffies);
        }
    }

    if (inflight)
        switch_tx_timeout(dev, txqueue);
}
```

- 语义依据：`in_transmit` 只在 `switch_port_ring_push()`（`switch_port.c:842-858`）成功入队时 +N，在 `switch_tx()`（`:203-232`） reap 时 −N；`in_transmit>0` 才代表真实在途/硬件未回收。`in_transmit==0` 的 stopped 队列只可能是状态假阳性（close/预算/其他路径遗留），restart 芯片级重置既无必要又破坏管理面（`switch_restart_task` 关闭所有端口，`switch_core.c:1028-1043`）。
- 证据：板级 `queue1..3 stopped:1 in_transmit:0`；`max_tx_buffers_per_port` 阈值 ≈291（`switch_type.c:587-588`）。
- 影响面：只有「stopped 且 0 在途」的队列被就地唤醒；任何真实 hang（存在在途帧）仍走 vendor `switch_tx_timeout()`/`switch_restart_task()`，行为不变。
- 风险：`in_transmit` 读取无锁（快照），只作为判定启发式；`mac->ports[]` 在端口销毁期间可能变化（本板端口生命周期只在 probe/remove，运行期稳定）。实现时需 `READ_ONCE` 与边界检查；若评审认为风险不可接受，可只做 F2，把 F3 降级为可选观察项。
- 回退：独立 patch；`.ndo_tx_timeout` 恢复 `switch_tx_timeout`。

### 3.4 F4（文档/验收/可观测，必需）

1. **修订 T4 判据**（按官方行为）：
   - down：PCR 矩阵 0x40（isolation-0 清组）、MFC BC/UNM/UNU=0x40、PMCR link 位清零、PSC SA_DIS=1；
   - up：MFC=0x44、PCR 按 F1 语义（单口桥 0x40；多成员为 CPU|其他成员）、PMCR link 恢复、PSC learning 恢复；
   - 采样必须在事件后 ≥2 s（net isolation 状态机异步，见 §1.1 的 1697 段）。
2. **修订 T1 判据**：成员关系看 **MFC（CPU|成员）** 与 isolation 组，不再把「本口 PCR 含自身 bit」当作成员标志；反射判据：入向 paced 广播后 eth2 tx broadcast ≈0（F1 后）。
3. **可选 debugfs 扩展（只读）**：在 `debugfs/en7581_gsw/matrix` 增加
   - `iso group` dump：`mac->iso_bitmap + n*16`（n=0..2），用于直接验证 down 后组关系；
   - 每端口每队列 `stopped/in_transmit/trans_start`，用于 F2/F3 后不依赖 watchdog 就能验证队列状态。
   均只读、沿用 `gsw_lock`/`rcu`，不进入数据面。
4. **notes 更正**：`wp12d_gsw_matrix_notes.md` §3 的 T1.3「down 后 PCR2 应保持 0x44」应改为「down 由官方 net isolation-0 清为 0x40，up 恢复」；C3 的 down 语义说明保留。

### 3.5 独立可回退 patch 计划

| patch | 文件 | 内容 | 回退验证哈希 |
|---|---|---|---|
| `wp12e_f1_pcr_self_exclude.patch` | `en7581_fp/en7581_gsw.c` | `gsw_port_matrix()` 自身 bit 排除 | 回退后 `da783b9e…` |
| `wp12e_f2_open_start_all_queues.patch` | `en7581_fp/en7581_gsw.c` | set_enabled up 启动全部队列 | 回退后 `da783b9e…` |
| `wp12e_f3_tx_timeout_guard.patch` | `en7581_fp/en7581_main.c` | 主设备 tx_timeout 假阳性恢复 | 回退后 `624fb201…` |
| `wp12e_f4_debugfs_iso_queue.patch`（可选） | `en7581_fp/en7581_gsw.c` + `en7581_fp.h` | 只读 iso/queue dump | 回退到对应基线 |

要求：每个 patch 单独 `patch -p1 --dry-run` 通过、单独可 `-R`；F1/F2 同文件但不同 hunk，必须分别成文件以便独立回退；staging notes 记录每个 patch 的 REA 证据行号与豁免条目。

### 3.6 MUST NOT change（本波红线）

- **不改冻结 `switch.ko`**：`switch_port_open()`（只启 q0）、`switch_port_stop()`、`switch_restart_task()`、`switch_tx_timeout()`、`switch_port_set_isolation()` 全部保持 vendor 重建行为；F2/F3 在 `en7581_fp` 内消化。
- **不改 `bridge2`/`packet_hook`**：`br_forward.c` 的 `should_deliver`/`br_flood`、`fast_path.c` 的 handler 优先级/交付路径一律不动。
- **不改 MFC 并集语义**：不把 MFC 改成「排除入口口」；不删除 CPU 位；本波不引入 per-port flood-opt 门控（`en7581_gsw_port_set_opts()` 对 MFC 的 per-port 位仍会被 `gsw_port_matrix()` 覆盖——这是既存 P2，不在本波修）。
- **不特判 isolation-0**：不得为保留 PCR 而在 `set_switched()` 里对 `clr` 做「保留旧成员」修补；这与官方 alder 行为冲突。
- **不在 `set_enabled(0)` 清 PCR**：当前 C3 down 分支正确。
- **不碰 VTU/VLAN 主题**：`wp12e_vtu_rea.md` 为另一 REA agent 的交付物，本报告不涉及、不修改。
- **不动官方用户态/不假 offload**（PON R1/R6）：本修复只动 `en7581_fp` 后端。

---

## 4. wp12e 安全验证序列（防楔死）

> 前置（R-06/S-4）：单飞锁；串口在线并持续落盘；relay 身份验证通过；RAM-only、`write-sect=0`；**lan4（管理）不做破坏性测试**；短接的 lan2/lan3 永不同时入桥；每步之间留 ≥2 s 让 net isolation 状态机稳定；boot 记账。

### 4.1 步骤

| 步 | 操作 | 判据 | 失败/中止 |
|---|---|---|---|
| S0 | 上电进入 wp12e；`uname -a`、dmesg 取 `max_tx_buffers_per_port=` / `num_tx_queues:`；mount debugfs；`/export terse` 基线；write-sect 0/0 | 内核版本正确、矩阵基线可读、export 0 增 0 删 | 任何异常停止，不继续 |
| S1 | 单口桥 `br-test` 仅 lan2（vlan-filtering=no，no-op 重下发），地址（若 CLI 显示 INVALID，用 E3 no-op 重下发，board10 §9）；读 matrix；配置后静置 ≥8 s | MFC=0x44；PCR2=0x40（F1 自排除，单口组）；PCR3/4=0x40；串口 0 条 NETDEV WATCHDOG；F4b 实现时 eth2/eth3/eth4 全队列 stopped=0 | 出现 watchdog → 停 |
| S2 | paced 入向广播（10×150 帧、0.15 s 间隔；lan3→线缆→lan2→桥） | `br0.rx` 增加；**eth2 tx broadcast ≈0、eth3 rx broadcast ≈0**（无反射）；线缆 rx/tx drop=0 | 出现 ≥10% 反射 → 记 H-MFC，停（不 flap），按 §3.1 分支处理 |
| S3 | paced 出向广播（br0→lan2→线缆→lan3） | `br0.tx`、eth2 tx、eth3 rx 三向计数一致；drop=0 | 计数异常 → 停 |
| S4 | **单次** admin flap：`disabled=yes`；等 3 s；读 matrix/队列；`disabled=no`；等 15 s；串口 grep | down：MFC=0x40、PCR 0x40、PMCR link 清、PSC SA_DIS；up：MFC=0x44、PMCR link 恢复；**15 s 内 0 条 NETDEV WATCHDOG / 0 条 restart_task**；管理 ping 3/3 | 任一条 watchdog/restart → 立即停（F2/F3 未生效），抓串口 30 s，按 §4.3 处置 |
| S5 | flap ×3（每次间隔 ≥15 s，期间读队列） | 同 S4，3/3 通过 | 同上 |
| S6 | 成员循环 ×2（T3 同款 remove/add lan2），每步 120 帧 paced | MFC 0x40↔0x44；无反射；无 watchdog | 同上 |
| S7 | RSTP 切换（**仅单口桥**）：`protocol-mode=rstp` ↔ `none`，各保持 10 s | br0 状态收敛；矩阵/队列不变；无 watchdog；无 Oops | 同上 |
| S8 | 清理：删 br-test/地址/端口对象；debugfs 卸载；`/export terse` 与基线 diff 0；write-sect 0/0；释放锁；台账 | 0 增 0 删；0/0；串口无异常 | 记录偏差 |

### 4.2 为什么这样能「即使还有残留 bug 也不楔死」

- S1 建立数据面/矩阵基线，并用「静置 ≥8 s 无 watchdog」确认起始队列状态正常（boot 后未 close/open，队列本来就 running；F2 真正被检验是在 S4 的第一次 flap）；
- S2/S3 只做 paced 流量（T1 已验证 100% 可达），不使用未整形突发；
- S4 先做**单次** flap，并在 15 s 窗口（> 2×watchdog_timeo）内检查串口；只有通过才做 ×3；
- 全程不引入双口同桥、不在管理口做破坏性操作；
- 若仍触发 watchdog 环：F3 应使「空队列 stopped」被就地恢复而不重启芯片；若仍观察到 restart_task，说明存在 F3 未覆盖的真实在途/硬件问题，立即停止而不是继续试探。

### 4.3 中止与救援

- **中止条件（任一）**：`NETDEV WATCHDOG`、`switch0: restart_task`、`tx timeout`、Oops/BUG/panic/Call trace、管理 ping 连续 3 次失败、compat shell 无响应、debugfs 读失败、queue `stopped=1 && in_transmit=0` 持续 >1 s。
- **处置**：立即停止 CLI 下发（避免污染现场）；串口继续记录 ≥30 s；不发送恢复性配置；按 R-06 验证 relay 身份后**断电 ≥30 s** 再上电；`BOARD_BOOT_LEDGER.md` 记账（第几次、目的、结果、串口文件、write-sect、export diff）。
- **串口兜底命令**（救援窗口内可用于取证）：`cat /sys/kernel/debug/en7581_gsw/matrix`、`ethtool -S eth2 | head`、`dmesg | tail -100`；只读，不改配置。
- 若管理面已失联：只走串口；不要在 LAN 侧反复插拔/重启管理服务。

---

## 5. 风险与开放问题

| # | 风险/问题 | 说明 | 处理 |
|---|---|---|---|
| 1 | 反射归因 PCR vs MFC（H-MFC） | 板级 T1/T3 同时改变 PCR 自身 bit 与 MFC，未能 100% 剥离 | F1 后 S2 实测；若仍反射，按 §3.1 分支做 MFC-only 受控实验，禁止直接改 MFC |
| 2 | F2 与官方 alder `set_enabled` 的偏差 | 官方 `0x1118b8` 不启动 TX 队列；F2 是 EN7581+6.18/ph_helper 平台适配 | S-1 豁免条目：理由（vendor open 只启 q0 + 6.18 watchdog 语义 + 板级 wedged）、影响面（仅 en7581_fp）、验证（S4/S5）、回退 patch |
| 3 | F3 的并发/边界 | `in_transmit` 无锁快照；`mac->ports[]` 运行期稳定但非只读 | 边界检查 + `READ_ONCE`；若评审不接受可只保留 F2，F3 降为观察项 |
| 4 | 单口桥 PCR 判据变化 | F1 后单口成员 PCR=0x40，与 down/非成员相同，矩阵 dump 不再能单独证明成员关系 | 用 MFC + iso group dump（F4）判定；T4 判据已修订 |
| 5 | net isolation 状态机异步 | uptime 1697 段出现 0.28 s 内 1→0→1 回弹 | 验收采样 ≥2 s；不以瞬时值判 FAIL；如需可在 debugfs 记录组位图变化 |
| 6 | 官方平台是否同样 wedged | vendor `0x1032e8` 只启 q0 是确定的；官方 alder 的 carrier 路径/phy_helper 使用方式未从语料闭环 | 不改变结论：本板确定性 wedged，必须在 en7581_fp 侧修；官方行为仅作对照，不作「不改」的依据 |
| 7 | alder 与 GSW 寄存器语义差异 | alder per-port mask 含自身，是 PPE 记录语义；EN7581 GSW PCR 是字面 egress 集合 | F1 以 EN7581 上游驱动 + 板级实测为准；在 notes 记录该偏差与理由 |
| 8 | per-port flood-opt 被 MFC 并集覆盖（P2） | `en7581_gsw_port_set_opts()` 写的 MFC per-port 位会被 `gsw_port_matrix()` 覆盖；本波测试全 flood=yes，未暴露 | 不在本波修；若后续需要 `broadcast-flood=no` 语义，另立 patch 做「opts ∩ 组并集」合成（需先 REA net 的 set_opts 下发时机） |
| 9 | QDMA 突发丢包（T1 1539→949） | 未整形突发的 CPU 侧丢包，与本 P0/P1 无直接证据关联 | 保持开放，不在本报告归因 |
| 10 | eth4 RX drop +1355（T4） | 基线 4554→5909，未归因 | 保持开放；S8 记录前后值 |

---

## 6. 自检（Self-check）

1. **证据哈希**：本报告引用的板级文件哈希已在本波重新计算并与任务书/波次报告一致（`serial_45s_loop.txt`=`43bc8e0e…`、`wp12_board10_gsw_matrix_report.md`=`b3017806…`）；源码/语料哈希见页首与 `$S/gsw/rea_evidence_wedge/` 各文件头。
2. **行号核对**：所有 `en7581_gsw.c`/`en7581_main.c`/`switch_core.c`/`switch_port.c`/`switch_dev.c`/`switch.h` 行号均在本波用 `grep -n`/`nl` 对当前文件复核；内核/上游行号对 `$K` 当前树复核（`mt7530.c` sha256 `a10e1c68…`、`sch_generic.c` `93e22aa6…`、`link_watch.c` `49b8a4aa…`、`netdevice.h` `8bd22e80…`）。
3. **REA 语料**：`0x1032e8`、`0x1052e0`、`0x1055b0`、`0x105700`（switch.ko）与 `0x1118b8`、`0x111980`、`0x111648`（alder_eth）均从服务器既有语料读取；关键片段导出到 `$S/gsw/rea_evidence_wedge/`，未在 Windows 侧对 ARM ELF 做任何反汇编。
4. **约束遵守**：本波未修改任何源码、未构建、未上板/串口/relay、未 git；仅创建 `$S/gsw/wp12e_wedge_rea.md`、`$S/gsw/rea_evidence_wedge/` 与 `$S/gsw/SHA256SUMS.wp12e_wedge`；未触碰 `$S/gsw/wp12e_vtu_rea.md` 或 VTU 主题。
5. **交付校验**：`$S/gsw/SHA256SUMS.wp12e_wedge` 由本波生成并 `sha256sum -c` 全 OK（见交付报告/校验输出）。

---

## 附录 A：关键地址/行号索引

| 内容 | 位置 |
|---|---|
| vendor switch_port_open（只启 q0） | switch.ko `0x1032e8`；语料 `.../net__switch/functions/0x1032e8.c` |
| vendor switch_port_stop（stop all queues） | `0x1052e0`；`.../0x1052e0.c` |
| vendor restart_task（close all/reopen） | `0x1055b0`；`.../0x1055b0.c`；重建 `switch_core.c:1004-1045` |
| vendor set_isolation（clr/set） | `0x105700`；`.../0x105700.c`；重建 `switch_core.c:357-416` |
| alder set_enabled | `0x1118b8`；`.../alder_eth/functions/0x1118b8.c`；重建 `alder_eth/alder_switch_ops.c:593-621` |
| alder set_switched | `0x111980`；`.../0x111980.c`；重建 `alder_switch_ops.c:630-662` |
| alder apply_port_opts | `0x111648`；`.../0x111648.c`；重建 `alder_switch_ops.c:209-...` |
| 6.18 dev_watchdog | `$K/net/sched/sch_generic.c:501-565` |
| 6.18 dev_activate / transition_one_qdisc | `sch_generic.c:1246-1299` |
| 6.18 linkwatch_do_dev | `$K/net/core/link_watch.c:166-195` |
| 6.18 dev_open → netif_open → __dev_open | `$K/net/core/dev_api.c:196-206`、`$K/net/core/dev.c:1742-1809` |
| 6.18 netif_tx_start/stop/stopped | `$K/include/linux/netdevice.h:3650-3752` |
| 上游 mt7530（ID_EN7581）成员矩阵/flood | `$K/drivers/net/dsa/mt7530.c:1320-1410, 1470-1580` |
| phy_helper carrier-up/trans_start | `$W/phy_helper/phy_core.c:585-593` |
| 当前 gsw_port_matrix | `$W/en7581_fp/en7581_gsw.c:621-638` |
| 当前 set_switched / set_enabled | `en7581_gsw.c:1064-1090 / 1092-1151` |
| 当前 set_opts（MFC per-port 位） | `en7581_gsw.c:1375-1400` |
| 主设备 ops（ndo_tx_timeout） | `en7581_main.c:248-272` |
| 队列预算 | `switch_type.c:587-588`；`en7581_fp.h:59,62,63` |
| 队列 dump 文本 | `switch_port.c:1349-1372`（`queue%u->trans_start=… stopped:… in_transmit:…`） |

（报告结束）
