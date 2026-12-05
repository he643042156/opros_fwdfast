# wp12c48 — IT-BR-01 CPU-punt 竞态追猎 + fp_bridge_active 板级门 + B-02(b) 台账（Boot #48）

- 文档 ID：`WP12S11R5-BOARD48-20261205`
- 日期：2026-12-05（CST，服务器 `ax3lab`）
- 波次：wp12c48 / Boot #48；角色：板级单飞波次 agent；本报告即验收记录（S-3）。
- 生产镜像：`xg-md-fwdfast-p0-wp12s11r5-fpba.itb` =
  `6cd30b70f2e40f207a7e7c4e2e6d5aa7f1296cb8712bee99edbca2b5fec85c70`
  / 127,523,887 B（已上传 `/srv/tftp/xg-md/` 并复核）
  - kernel `#142` = `44b7a4143a546c7077d7716609a51577f5a9fb7f89d8b3edf6553070e424c74e`
    / 17,210,099 B（与 Boot #47 FIT 逐字节一致；**未重建内核**；树内
    `.version=144` 为诊断后状态，生产身份仍为 #142 artifact）
  - fdt = `61c47d1d795671114a56c814cfc4c75f46567ffdaf395da9b7b7a4232caa60e2`
    / 24,281 B（逐字节一致）
  - ramdisk = `7b90f7794a86d88cecfdfc3d1110cd3deb1f69b0523f7e84965ab25b1d8ec3bb`
    / 110,287,708 B；成员 diff 仅两处 `packet_hook.ko`：
    `b6f4d15f812e7e6a…` → `315586dcec081f900657ea30405604c4345f3965ad45fe92e4719858a3899a4e`
    / 1,308,744 B；其余 1,565 成员逐字节不变（newc 扫描 1,567 成员）
- 诊断镜像（仅 phase 2，clearly labeled diagnostic-only）：
  `xg-md-fwdfast-p0-wp12s11r5-fpba-cpumib-diag.itb` =
  `216acc09b77bdcbbd4637e7dcdef4ecb15b56af64a782ecd1be46b82c481a2ab`
  / 127,537,011 B；kernel/fdt 同生产；ramdisk =
  `34558619494782b85899b9d47dc3638cfaf78e026cb04afdb4262e23ba69d6ea`
  / 110,300,820 B；`ros/en7581_fp.ko` 换为本次从**当前 canonical 源码**
  （`en7581_gsw.c=0b19e2cf…` + cpu_mib 仪器补丁）重建的
  `eee3c881b4c9ba4b2a211a2f5596303424f826a4d58978d21b87894063b26c21`
  / 1,372,960 B；两处 `packet_hook.ko` 仍为 `315586dc…`
- 拓扑：lan2↔lan3 **短接在位**（两口 link-ok）；ether3（2.5G/GDM4）↔
  peer `192.168.70.2`（板 `192.168.70.1`）；lan4 管理链
  `192.168.50.136`；pon1 浮空。
- 纪律：R-06 单飞（外部 flock 由 detached holder 全程持有，终态释放）；
  RAM-only；官方 CLI 为仪器；串口全程留证；诚实负结果；REA/官方二进制
  为准；精确 PID 清理；不重建内核；不手工终止慢速 switch 操作。

## 0. 结论速览

| 项 | 结果 | 关键证据 |
|---|---|---|
| 预步骤 FIT/成员/模块证明 | **PASS** | 生产 FIT `6cd30b70…`（kernel/fdt 与 Boot #47 相同；仅两处 packet_hook `b6f4d15f→315586dc`）；诊断 FIT `216acc09…`；cpu_mib 模块由 canonical 源重建 `eee3c881…`，`Module.symvers` 恢复 `8d6da9db…` |
| G0 前置 | **PASS 32/32** | 锁、断电、relay `c110…`、双 FIT/双 initrd/模块源、peer、无并发 driver、基线 export |
| G1 基线健康（G1b） | **PASS 74/74**（含 verdict；verdict 自计 73/73；首跑 71/74，两项解析/驱动瞬态，保留首跑） | banner `#142`；`packet_hook=315586dc…`（两处）、`en7581_fp=9b87d899…`、`switch=678f0e0d…`、`bonding=f684d450…`、`ppp_generic=6f9851ac…`；**dmesg 0 条 `failing symbol_get`**；`fp_bridge_active|counter` sysfs；write-sect 0/0；0 crash |
| G2 官方奇偶安全门 | **PASS 36/36（+verdict）** | 五组 switch print、unicast-fdb 有界、0x89FE ATU 命中 lan4、wp12v_ioctl `PROBE_RC=0`/`PASS_SLOT_TAKEN`、`/export` 0/0；0 crash |
| **Item-3 G2b** | **PASS** | 桥 `fb-test`（lan2，admin-mac `02:11:22:33:44:55`）后 `/sys/kernel/fp_bridge_active` = **1**（修复前恒 0） |
| **Item-3 G3b** | **PASS** | 无 ETH_P_ALL tap（`/proc/net/packet` proto 0003=0；sniffer 未运行）；64 B 载荷 6 帧 → `fp_bridge_counter` `[6, 636, 0, 0]`（每帧 106 B） |
| 回归 B-01/IF-07/SW-11/IT-BR-02 V | **PASS 20/20 checks + 4 rows** | B-01 ingress br0=88/wire=88、egress br0.tx=10/lan3.rx=10、MFC=0x44444400；IF-07 mdb+ATU static port2；SW-11 删除后 t=0/1/2/5s 无条目；IT-BR-02 V RUNNING/地址/DAc/peer 2/2 |
| Parity 子集 C1/C2/C5 | **PASS 13/13** | C1 CFC target3=`0x000b0040`(EN,mon3)、target4=`0x000c0040`(EN,mon4)、clear=`0x40`；C2 ERLCR 0x1340 0→`0x00fa878f`→0；C5 三次读 43 ms、truncated=0、table=2048、seq 57/58/59 |
| C19 有界回归 | **PASS（有界；PTGC 窗口仪器不可得）** | bond lan3+lan4 10 s：管理 lan4 t=32.1 s 掉、t=43.2 s 自恢复；后端 dmesg `LAG member 3 present`→`LAG group 0 enabled: ports 3+4`→`disabled (member 3 left); remaining member restored`；bond 删除、eth3/4 flags=0x1003、0 crash |
| **Item-2 phase 1**：前奏重建 + E1 式 4 新桥实例 | **未复现** | six 首跑复现 Boot #46 已登记的 5 项配置/判据缺陷 → 修正 pass 0 fail；SW-03 #141/#142 语义正确；随后 4 新桥 ×（1 预热+3 突发）= **16/16 交付**（逐帧 counter+1/punt+1/wire+1） |
| **Item-2 phase 1**：plain churn N=50 | **未复现** | **200/200 交付**（Wilson 95% CI [0.9812,1.0]；首失败 None；hop `delivered`=200；FDB 200/200；noisy=0；MIB drop 0；ATU 20 快照稳定；748.9 s） |
| **Item-2 phase 2**（cpu_mib 仪器） | **未复现** | 诊断 G1 21/21；正向标定 valid（30 帧，背景 2.75 pps，est_injected=32.5）；前奏+E1 16/16；板内清洁窗口探针 **50/50 交付**（45 帧 cpu/e2rx/fp 各 +1，5 帧背景突发 +16/+9，fp 全 +1；5 s 背景仅 1 包）；仪器版 churn/steady 见 §5.4 |
| Item-4 B-02(b) 台账 | **完成** | `WP12S11R5-B-02-B-VTU` 追加；`9804500e…`（1,432 行）→ `51b0f4f4…`（1,433 行），+1 行 |
| G6 终态 | **PASS（验证 boot 复核）** | 初清 /export 2 增 1 删（cleanup 自身速率行 + lab 默认路由缺失，Boot #46 同型）→ 验证 boot 14/14：/export 0/0、write-sect 0/0、无残留、0 crash、0 symbol_get；断电 32 s、relay `c110…`、ping 100% loss、板卡 OFF、锁 FREE；串口三份 0 crash |
| 台账 | 追加 8 行（Boot #48）+ 1 行（item-4 B-02(b)）= 9 行；1,432 → 1,441 行；`9804500e…` → `4c6cb174…` | batch `WP12S11R5` |

## 1. 预步骤与镜像证明

### 1.1 生产 FIT 上传与成员证明

- 上传到 `/srv/tftp/xg-md/xg-md-fwdfast-p0-wp12s11r5-fpba.itb` 后
  sha256 = `6cd30b70…`、size = 127,523,887 B
  （`00_preflight/itb_prod_identity.txt`）。
- `dumpimage -T flat_dt -p 0/1/2` 独立提取：
  - kernel `44b7a414…` / 17,210,099 B（与 Boot #47 FIT **逐字节一致**）；
  - fdt `61c47d1d…` / 24,281 B（逐字节一致）；
  - ramdisk `7b90f779…` / 110,287,708 B（差异仅两处 packet_hook）。
- newc 成员扫描（`00_preflight/initrd_member_diff_b48.json`）：1,567 成员，
  **changed = 2**（`ros/packet_hook.ko`、`ros/lib/modules/6.18.60/drivers/net/packet_hook.ko`，
  均 `b6f4d15f→315586dc`），**added=0 / removed=0 / order_identical=true**，
  其余 1,565 成员字节不变。
- 结论：FIT 只携带 packet_hook 修复；kernel #142 与 fdt 未改；无内核重建。

### 1.2 诊断 FIT 与 cpu_mib 仪器模块

- 仪器模块从**当前 canonical 源**重建（不是 Boot #47 前的旧树）：
  - `$W/en7581_fp_work_lag/en7581_gsw.c` = `0b19e2cf…`（post-B-02），
    `en7581_fp.ko` = `9b87d899…`；
  - 应用 `wp12s11r3_cpu_mib_debugfs.patch`（4 hunks，offset 4，全部成功），
    补丁后 `en7581_gsw.c` = `6f40ed6d…`；canonical 源在构建前后保持
    `0b19e2cf…` 不变；
  - 构建（`KBUILD_EXTRA_SYMBOLS=switch/phy_helper/packet_hook`，OpenWrt
    GCC 14.4.0 aarch64）产物 `eee3c881…` / 1,372,960 B；
    `vermagic=6.18.60 SMP mod_unload aarch64`；`strings` 含
    `gsw_debugfs_cpu_mib_show/open/fops` 与 `cpu_mib`；
  - `$K/Module.symvers` 构建后恢复并复核 `8d6da9db…`。
- 诊断 initrd：以生产 initrd 为底，仅替换 `ros/en7581_fp.ko` →
  `eee3c881…`（`34558619…` / 110,300,820 B；newc round-trip 字节校验通过；
  两处 packet_hook 仍 `315586dc…`）。
- 诊断 FIT `216acc09…` / 127,537,011 B；成员 kernel/fdt 同生产，
  ramdisk `34558619…`；已上传 TFTP 并 dumpimage 复核。
- **身份纪律**：生产验收始终使用 `6cd30b70…`；诊断 FIT 仅用于 phase 2
  的 cpu_mib 观测，报告与台账明确标注 diagnostic-only。

### 1.3 G0 前置（板断电）

32/32 PASS（`00_preflight/preflight_result.json`）：外部锁持有且 holder
活着（PID 3417051）；板 ping 100% loss；relay `C0 01` → `c110…`（13 B，
断电）；生产 FIT `6cd30b70…`/127,523,887；诊断 FIT `216acc09…`/127,537,011；
生产 initrd `7b90f779…`；诊断 initrd `34558619…`；canonical
`en7581_fp=9b87d899…`、`packet_hook=315586dc…`、仪器模块 `eee3c881…`、
`bonding=f684d450…`、`switch=678f0e0d…`、`ppp_generic=6f9851ac…`、
官方 5.6.3 ppp `970e0d34…`；无并发 boot driver；基线 export 存在；
peer eth4 `192.168.70.2` 可达。

## 2. G0/G1/G2

### 2.1 启动（生产 FIT）

- 串口 `/home/free/real/wp11/wp12c48-boot48.log`；driver 记录：
  `power_off_hold=32s console_bytes_during_off=0`；PHY10 workaround 读写
  回验 `bmcr_ok=1 pmsr_link_down_ok=1`；`tftp_bytes=127523887`；
  `bootm 0x88000000`。
- 串口 banner `Linux version 6.18.60 … #142 SMP …`；
  `en7581_fp: loaded (switch_type id 51)`、`switch0 id=51 variant=39
  ports=3 CPU port GSW6 -> GDM1`、`LAG ready (group 0 pair 3+4)`。
- 串口全程 0 Oops/panic/BUG/NETDEV WATCHDOG/restart_task；0
  `failing symbol_get`（G1b 核心）。

### 2.2 G1 基线健康

- 首跑 71/74（verdict 自计 71/73）：`ev_relay_C001_pre`（driver 启动时 relay 预查询空回包；
  G0 已独立证明 `c110…`）与 `fp_allowed14_is_1`（该行内容为 `1 0`，
  首版解析器只接受单个数字）。首跑 `result_firstrun.json` 原样保留。
- 以证据修正解析后重跑 **74/74 PASS**（含 verdict；verdict 自计 73/73；`10_g1/result.json`）：
  - `packet_hook=315586dc…`/1,308,744（`/ros` 与 6.18.60 模块路径两处）；
  - `en7581_fp=9b87d899…`/1,359,848；`switch=678f0e0d…`/549,336；
    `bonding=f684d450…`/1,280,216；官方 5.6.3 bonding `a316a3a9…` 未动；
    `ppp_generic=6f9851ac…`（两处）；官方 5.6.3 ppp `970e0d34…` 未动；
  - 8 个 en7581_fp 参数默认值与权限（0444/0644）全 PASS；
  - **G1b**：`dmesg | grep -c 'failing symbol_get'` = **0**；
    `dmesg` 无任何 `symbol_get` 行；`/sys/kernel/fp_bridge_active` 与
    `/sys/kernel/fp_bridge_counter` 均存在；`fp_allowed` 第 14 行首值 = 1；
  - 加载顺序 packet_hook → phy_helper → switch → en7581_fp（及
    xt_misc/cls/ebtables/portinfo/隧道/htb/imq）；write-sect 0/0；
    console `.mem` `5a566ab8…`；dmesg 0 crash；CLI 登录成功。
- 注：`fp_bridge_active` 在**建桥/加口前为 0**（bridge2 内建的
  `br2_symbols_get()` 在 packet_hook 加载前噪声失败并按设计负缓存，
  首次 `br2_register_fast_path()` 时重试成功）——这是设计行为，不是缺陷；
  item-3 在加口后验证 = 1。

### 2.3 G2 官方奇偶安全门

- **37/37 PASS**（36 项 parity + verdict；`20_g2/g2_result.json`）：
  `/interface ethernet switch print/host/port/vlan/rule` 五组正常；
  `unicast-fdb print` 有界返回（不挂死）；0x89FE sub-11 ATU 命中 lan4
  `02:de:ad:be:ef:07`（port=4、dynamic）；wp12v_ioctl `PROBE_RC=0`、
  `PASS_SLOT_TAKEN`、`PASS_VENDOR_PARITY/ATU_RESULT`；`/export terse`
  对 Boot #28 基线 **0/0**；串口/ dmesg 0 crash；probe 文件清理。
- 结论：新 packet_hook（GPL 导出修复）在硬件上无官方回归。

## 3. Item-3：fp_bridge_active / counter 板级门（WP12S11R5 修复）

- 依据：`acceptance_726/fp_bridge_active/wp12s11r5_fp_bridge_active_fix.md`
  §6；S-1 条目 `S1-WP12S11R5-FPBA-01`；packet_hook 补丁
  `8bb7c7fa…`。
- **Tap 前置**：`/proc/net/packet` 无 proto 0003（ETH_P_ALL）行；
  `/tool sniffer print` 未运行；`/sys/kernel/fp_allowed` 第 14 行首值 = 1。
- **G2b（active）**：桥 `fb-test`（protocol-mode=none、auto-mac=no、
  admin-mac=`02:11:22:33:44:55`）加入 lan2、桥 RUNNING；
  `/sys/kernel/fp_bridge_active` = **1**（修复前恒 0）。
- **G3b（counter，真实 punt）**：桥地址 `192.168.71.1/24`、lan3
  `192.168.72.1/24`、静态 ARP `192.168.72.9→02:11:22:33:44:55`；
  从 lan3 注入 6 帧 64 B 载荷（经短接到 lan2 ingress）：
  - `fp_bridge_counter` 前 `[0,0,0,0]` → 后 `[6,636,0,0]`；
  - 每帧计数 106 B = 14 eth + 20 ip + 8 udp + 64 payload；
  - `fp_bridge_active` 在流量期间保持 1；单口桥 `forward_*` 为 0。
- **判据修正（诚实登记）**：首跑 `ITEM3_traffic_punted` 用
  `eth2.rx_packets` 逐帧增量判定，显示全 0。定因：compat dbgsh 在会话
  首行输出前带 `~ # ~ # ` 双提示符，`kern_ctr` 正则未剥离提示符，导致
  **设备列表的第一个字段**（恰为 eth2.rx_packets）被丢弃；并非 punt 失败。
  证据与说明见 `30_item3/CRITERION_CORRECTION.md`；E1 复测（设备顺序
  eth3→eth2）逐帧 `punt=1`、`fp=1`；板内清洁窗口探针亦为 cpu/e2rx/fp
  +1（§5.3）。G3b 以官方 `fp_bridge_counter` 为准。
- **G4b 回归**：B-01/IF-07/SW-11/IT-BR-02 V 20/20 checks + 4 rows PASS
  （详见 §3.1）；parity C1/C2/C5 PASS；C19 有界 PASS。
- **G5 清理**：测试桥/地址/ARP/交换机镜像与限速均在批次结束时清除；
  管理链与串口存活。

### 3.1 G4b 回归与 parity 子集

- **B-01**：100×UDP 广播 lan3→短接→lan2→桥→CPU：
  ingress `br0.rx +88` 与 lan2 MIB `rx packet +88` 对齐；egress
  `br0.tx +10`、lan3 wire `rx unicast +10`；MFC `0x44444400`
  （BC/UNM/UNU=0x44）——PASS。
- **IF-07**：`igmp-snooping=yes` 桥 `s11mdb`；`mdb add bridge=s11mdb
  group=239.1.1.1 vid=1 interface=lan2` 后 `mdb print` 列出；
  ATU `01:00:5e:01:01:01 vid=1 port_mask=0x04 static=1`；remove 后
  软件表消失——PASS。
- **SW-11**：删除后 ATU 在 t=0/1/2/5 s 均无条目——PASS。
- **IT-BR-02 V**：`s11v`+ether3，单次 `vlan-filtering=yes` 后：
  RUNNING、地址无 `I`、connected `DAc`、peer→board ping 2/2——PASS。
- **C1（镜像）**：官方 CLI `mirror-source=lan2 mirror-target=lan3` →
  CFC `0x04` = `0x000b0040`（EN=1、monitor=3）；target lan4 →
  `0x000c0040`（EN=1、monitor=4）；clear → `0x40`——PASS（与
  Boot #46 SW-07 的官方 CLI parity 口径一致；PCR 源位不由该路径设置）。
- **C2（egress-rate）**：lan3 `egress-rate=1M` → ERLCR `0x1340` 0 →
  `0x00fa878f`（16,418,703）；清除 → 0——PASS。
- **C5（ATU 全表 dump）**：debugfs `en7581_gsw/atu` 连续 3 次读：
  每次 43 ms、`count=3 table=2048 truncated=0 seq=57/58/59`
  （seq 单调递增）——PASS。
- **C19（有界）**：官方 CLI `add name=b48-c19 mode=active-backup
  slaves=lan3,lan4; :delay 10s; remove`；管理 lan4 在 t=32.1 s 掉、
  t=43.2 s 自恢复；后端 dmesg
  `LAG member 3 present, waiting for the other member of pair 3/4`
  →`LAG group 0 enabled: ports 3+4 (bond 1)`
  →`LAG group 0 disabled (member 3 left); remaining member restored`；
  bond 删除；eth3/eth4 flags=`0x1003`；0 crash——**PASS（有界）**。
  诚实限定：PTGC 寄存器窗口快照未取得——RouterOS `/system script`
  不支持 shell 重定向（探针是 Linux ELF，只能经 dbgsh 运行），且该硅
  PTGC 回读在 Boot #38/#39 已记录为不可观测；以后端 dmesg 为准，
  不把未观测写成 PASS 证据。

## 4. Item-2 phase 1：Boot #46 前奏重建 + E1 式复测（生产 FIT）

### 4.1 前奏重建（按 Boot #46 记录）

Boot #46 的失败发生在“六项 E 项战役之后的前四个新桥实例”。本波按
记录重建同一顺序（`30_six/`、`30_six/fix/`、`60_flap/`）：

1. **six 首跑**（`b48_six.py`，Boot #46 首版脚本原样）：checks_fail=5、
   rows=6。复现了 Boot #46 §6.2 已登记的缺陷：IF-07 桥缺
   `igmp-snooping=yes`（mdb 未列出/ATU 无条目）、SW-02 旧 PCR2=0x44
   判据、dmesg `~ # 0` 解析。属执行保真，不是新缺陷；原始记录保留。
2. **修正 pass**（`b48_fix_six.py`）：IF-07/SW-11/SW-02 全 PASS：
   - IF-07：`bridge=s11mdb` 修正语法；mdb 列出，ATU
     `01:00:5e:01:01:01 vid=1 port_mask=0x04 static=1`；
   - SW-11：删除后 t=0/0.5/1/2/5/10 s 均无软件/ATU 条目；
   - SW-02：单成员桥 MFC union 0x44、iso group1 bit2、PCR2 self-excluded
     0x40；撤出后 MFC/PCR 回 0x40、iso 清；0 fail。
3. **SW-03 端口 down/up**（`b48_flap.py`）：pre PMCR `0x0005e30b`、
   MFC 0x44/iso1 bit2；down PMCR `0x00058300`、PSC `0x000fff10`
   （SA_DIS）、MFC 0x40；up PMCR/ PSC/ MFC/ iso 全部复原；
   无 watchdog/restart_task、0 crash、管理存活；**re-enable 后未发
   任何突发**（wedge 纪律）。脚本 row 的 3 个 FAIL 是 Boot #46 已登记的
   过期 #136 “PCR enable bit” 判据；实际 #141/#142 语义在 PMCR/PSC/MFC，
   数据与 Boot #46 §2.4 完全一致。

前奏结束后**立即**执行 E1 式注入（无插入延迟）。

### 4.2 E1 式 4 新桥实例（3 帧突发）

- 每实例：新桥 `br-test`（protocol-mode=none、auto-mac=no、
  admin-mac=`02:11:22:33:44:55`）→ lan2 → 桥地址 `192.168.71.1/24`
  → lan3 `192.168.72.1/24` → 静态 ARP `192.168.72.9→br MAC` →
  等待 3 s → 1 预热帧 + 3 突发帧（1 s 间隔）→ 拆桥。
- 结果：**4/4 实例建立成功，`fp_bridge_active`=1；16/16 帧交付**
  （12/12 突发帧交付）。逐帧 `wire +1`、`punt +1`、`fp_bridge_counter`
  包 delta = 1；无 `cpu_punt` 失败帧；无 Oops/watchdog。
- 结论：Boot #46 的 “0/30 首四实例” 形态在本 boot **未复现**。

### 4.3 plain churn N=50（对照基线）

- 接受 harness（`punt_harness.py` sha `ab3144ce…`，整数 sleep 板级版）
  `--arm churn --n 50 --atu-every-n 5`：**200/200 交付**
  （frame_rate=1.0；Wilson 95% CI [0.9812,1.0]；首失败 None；
  `hops={"delivered":200}`；逐帧索引 0/1/2/3 各 50/50；FDB 源学习
  200/200；noisy=0；MIB drop 全 0；elapsed 748.9 s）。
- 20 个 ATU 快照（每 5 迭代）：br MAC 从不在 GSW 口、MFC `0x44444400`
  （BC/UNM/UNU=0x44）、port2/3 matrix `0x40`、port6 matrix `0x1c`、
  VTU 仅 VID0——与 Boot #47b 同构。
- 独立复核：200 帧的 `fp_bridge_counter` 包 delta 全为 1（200/200）。

## 5. Item-2 phase 2：cpu_mib 仪器版（诊断 FIT `216acc09…`）

### 5.1 诊断启动与 G1

- 停止生产 boot driver 的 console drain（精确 `pkill -f wp12y_boot27[.]pl`，
  0 残留），由 diag driver 执行断电 32 s→上电→PHY10 workaround→
  `tftpboot 0x88000000 xg-md/…-cpumib-diag.itb`（`tftp_bytes=127537011`）
  →`bootm`。
- 串口 `wp12c48-diag-boot48.log`：banner `#142`、0 Oops/panic/BUG/
  watchdog/restart_task、0 `symbol_get`；`packet_hook 315586dc…` 两处、
  `switch 678f0e0d…`、`en7581_fp=eee3c881…`/1,372,960（仪器件）、
  write-sect 0/0。
- **G1 首跑 18/21**：`debugfs_cpu_mib_present/readable` 与 verdict FAIL。
  定因：debugfs 开机未挂载（生产 G1 显式 mount，本脚本首版漏了 mount）；
  仪器模块本身已加载（sha 正确、`strings` 含 cpu_mib 符号）。首跑
  `result_firstrun.json` 保留。
- mount debugfs 后重跑 **21/21 PASS**：`en7581_gsw/{atu,cpu_mib,matrix,
  probe,vtu}` 均在；`cpu_mib` 可读（`cpu_port 6`、`cpu_rx_packet` 等 10 字段）；
  `fp_allowed14`=1；CLI/写保护/版本全 PASS。

### 5.2 正向标定（cal2）

- 背景：CPU 端口 MIB 会计入**所有**经 GSW 口上送 CPU 的帧，包括 lan4
  管理链的 SSH/CLI 流量；因此“静默窗口=0”不成立，必须测背景并扣除。
- v1（单次 `nc` 100 datagrams）被 busybox nc 合并（仅 10 帧上线）——无效，
  保留为 `cal_firstrun`/`cal2_firstrun`。
- v2（30 次单帧调用，每次一帧）：
  - 背景 5 s：cpu delta=14（2.75 pps）；
  - 30 帧突发：window ~127 s，`cpu_delta=383`；背景期望 350.6；
    **扣除后 est_injected=32.5 ≈ 30**；eth2 rx delta=62（含背景）；
  - `CAL2_*` 全 PASS，`instrument_valid=true`。
- 结论：cpu_mib 对“交换机实际交给 CPU 的帧数”有正向响应；可作为
  聚合/清洁窗口的判据，但 SSH 驱动的逐帧窗口会被管理流量污染。

### 5.3 前奏 + E1（仪器在位）

- 在同一诊断 boot 上重跑 §4.1 的 six 首跑→修正 pass→SW-03 flap，
  结果与 phase 1 **逐项同构**（six checks_fail=5、fix 0 fail、
  flap 3 个过期判据 FAIL + PMCR/PSC/MFC 语义一致）。
- 随后 E1 4 实例：**16/16 交付**（12/12 突发）；逐帧 punt=1、fp=1；
  仪器记录 cpu delta 约 39–56/帧——这是 dbgsh/CLI 采样本身经 lan4
  GSW 口上送 CPU 造成的**观测者污染**（1 s 背景采样仅 7），
  故 SSH 驱动窗口的 cpu_mib 不能用于 H3/交换机 punt 的逐帧判别。

### 5.4 板内清洁窗口探针（本波新增，解决观测者污染）

- 设计：把注入与采样全部放进板内 `/tmp/b48_local_probe.sh`（busybox
  dd/nc），CLI 关闭后以单条 dbgsh 前台运行；测量期间管理链空闲，
  每帧只记录 `cpu_mib`、`eth2.rx_packets`、`eth3.tx_packets`、
  `fp_bridge_counter`。首次运行因脚本未用 busybox 前缀导致 nc 解析失败
  （原始输出保留 `localprobe_raw_firstrun.txt`，诚实登记）。
- 修正后 N=50：**50/50 交付**；逐帧分布：
  - 45 帧：cpu +1、eth2.rx +1、eth3.tx +2、fp +1；
  - 5 帧：cpu +16、eth2.rx +9、eth3.tx +14、fp +1（周期性后台突发，
    非注入失败；fp 仍 +1）；
  - 5 s 背景窗口 cpu delta = 1（约 0.2 pps）。
- 结论：在真正的清洁窗口下，每一注入帧都被交换机 punt 到 CPU
  （cpu +1）并被 bridge2 快路径记账（fp +1）；本 boot 未出现
  `cpu_punt`/`switch_punt_loss`/`qdma_loss` 帧。该探针为后续复现态
  的 hop 判别提供了可用的仪器路径。

### 5.5 仪器版 plain arms（churn/steady）

- **churn N=30**：120/120 交付（100.00%；Wilson 95% CI [0.969,1.0]；
  首失败 None；hop `delivered`=120；逐帧索引各 30/30；cpu_mib 可用
  （逐帧 cpu delta 合计 5768，均值约 48/帧——SSH/dbgsh 采样经 lan4
  GSW 口上送 CPU 的观测者污染，不作为 hop 判据）；noisy=6；
  elapsed 448.2 s。
- **steady N=20**：80/80 交付（100.00%；Wilson 95% CI [0.9542,1.0]；
  首失败 None；hop `delivered`=80；逐帧索引各 20/20；cpu_mib 合计
  3821（约 48/帧，同污染）；noisy=3；elapsed 166.2 s。
- 两臂合计 **200/200** 帧；无 `cpu_punt`/`switch_punt_loss`/`qdma_loss`。
- 注：仪器版 churn/steady 的 cpu_mib 逐帧值被管理流量主导，仅作聚合
  参考；真正可判 hop 的清洁窗口数据见 §5.4 板内探针。

### 5.6 判读

- 诊断相总帧数：前奏+E1 16、板内清洁探针 50、churn 120、steady 80，
  共 **266 帧全部交付**（fp_bridge_counter 逐帧 +1；板内探针逐帧
  cpu/e2rx +1）。没有 `cpu_punt` 帧，故不存在“H3 vs H1/H2/H5”的待判
  hop——是“未发生丢失”，不是“无法区分”。
- 仪器有效性：正向标定 est_injected=32.5≈30 PASS；SSH 驱动窗口存在
  ~48 包/帧的管理污染，不能用于逐帧 H3 判别；板内清洁窗口探针
  （5 s 背景仅 1 包）已验证可用，复现态下可直接取 hop。
- 判定：本 boot 前后两相（生产 FIT + 仪器诊断 FIT）均**未复现**
  Boot #46 的 0/30 首四实例丢失；按 S-10 记录为 narrowing evidence，
  **IT-BR-01 维持 NOT-CLOSED**；触发条件与失败瞬间机制仍待证。
- 历史对比注意：Boot #46 的 0/30 在旧 packet_hook `b6f4d15f`（br2 快
  路径未解析）上发生；本 boot 使用修复后 `315586dc`（br2 快路径已
  安装，`fp_bridge_counter` 逐帧 +1），数据面路径已变化，“未复现”
  不能直接归因于时间/环境；旧模块的同序列在 Boot #47 亦为 400/400
  未复现。

## 6. Item-4：B-02(b) 台账行追加

- 按 `acceptance_726/vtu_recheck/wp12s11r5_vtu_semantics_recheck.md`
  §6 的 JSON 文本**逐字提取**（脚本解析 fenced block，避免手抄漂移），
  追加行 `WP12S11R5-B-02-B-VTU`：
  - `status=PASS`、`batch=WP12S11R5`、`failures=[]`、`ops=0`；
  - note 覆盖：官方 bridge2 `FUN_000286f4` 的 `0x89FE sub=4/5`
    `arg=vid|vid2<<12|flags<<24`；B-02(b) 运行期 `vid=0x64 flags=0`
    （Boot #12 kprobe）；vendor switch.ko `switch_port_ioctl 0x106800`
    → `port_add_vlan`；官方可得后端 alder/hk 对非 PVID tagged add
    **不写 VLAN 表**；我方 F5 `en7581_gsw_port_add_vlan` 条件逐格一致；
    限定 `set_vlan_opts` 官方仅打印、我方 r4 写 PVC ACC_FRM 为 S-1
    超官方扩展；pvid=100 负结果与 `switch vlan add` 不支持。
- 台账 sha：`9804500ea743…`（1,432 行）→
  `51b0f4f4e21fe02fa7e73d8fdf1a0eb63ba6f3ad6b61171f60ff67dc082b9300`
  （1,433 行，+1 行，append-only）。
- 证据：`90_cleanup/ledger_append_vtu.json`。

## 7. G6 终态与仓库同步

- **初清**（诊断 boot，`90_cleanup/g6_result.json`）：全部
  s11/fb-/lp-/cal-/b48 对象、地址/ARP、交换机镜像/限速清除；
  write-sect 0/0；残留检查 PASS（无测试对象/192.168.7x）；串口 0 crash；
  断电 hold 32.0 s、relay `c110…`、ping 100% loss；
  lock released=true（`/tmp/wp12c48_lock_sh.pid`）。
  `/export` 初清为 **2 增 1 删**：cleanup 自身 `egress-rate=0` 引起两行
  `ingress-rate=0bps`，以及 lab 默认路由 `0.0.0.0/0 via 10.0.2.2`
  在清理窗口缺失（与 Boot #46 同型）——故按任务书执行**验证 boot**。
- **验证 boot**（生产 FIT `6cd30b70…`，`wp12c48-verify.log`）：
  `91_g6verify/g6verify_result.json` **14/14 PASS**：`/export` 对
  Boot #28 基线 **0/0**；write-sect 0/0；无测试残留；dmesg/串口
  0 crash、0 `symbol_get`；CLI/版本/管理存活；`tftp_bytes=127523887`。
- **终态**：relay `D0 01` 断电 hold 32 s → `c110…`；ping `.135/.136`
  100% loss；板卡 **OFF**；外部锁 holder 终止、`flock -n` rc=0
  （**FREE**）；无 boot driver 残留；串口三份（生产 399,372 B/
  `3f937b4c…`、诊断 311,069 B/`18a674ce…`、验证 76,448 B/
  `76380150…`）均 0 crash、0 `symbol_get`。
- **仓库同步**：生产包/诊断包身份、三份文档、packet_hook 补丁 +
  `modules/packet_hook/log.c` 更新、S-1 条目、本报告 + 证据清单、
  RESEARCH-STATE §11、BOARD_BOOT_LEDGER、MANIFEST、台账副本；
  credscan 见 MANIFEST §4；commit 后 push **origin（GitLab）+ github**
  两远端并以 `git ls-remote` 复核。

## 8. 诚实异常、判据修正与待证

1. **G1 首跑 2 项解析/瞬态**：driver relay 预查询空回包（G0 `c110…`
   已证）；`fp_allowed` 第 14 行 `1 0` 首版解析过严。修正后 73/73，
   首跑保留。
2. **item-3 `ITEM3_traffic_punted` 首跑 FAIL**：dbgsh 首行双提示符
   吃掉 `kern_ctr` 首字段（eth2.rx_packets）——采集解析缺陷；E1 与
   板内探针均证明 punt 正常；G3b 以官方 counter 为准
   （`30_item3/CRITERION_CORRECTION.md`）。
3. **six 首跑 5 项 FAIL 与 SW-03 3 项 FAIL**：均为 Boot #46 已登记的
   首版脚本判据/配置缺陷（igmp-snooping、旧 PCR 判据、dmesg 提示符）；
   修正 pass 与会话语义证明实际行为正确；原始输出保留。
4. **诊断 G1 首跑 18/21**：debugfs 未挂载（脚本首版漏 mount）；mount 后
   21/21。仪器模块 sha/符号证明其本身正常。
5. **cpu_mib 观测者污染**：SSH/dbgsh 采样经 lan4（GSW 口）上送 CPU，
   逐帧 cpu delta ~40；不能用 SSH 驱动窗口做 H3/交换机 punt 判别。
   板内清洁窗口探针给出可用的 hop 证据（§5.4）；清洁窗口仍有周期性
   +9/+16 后台突发（非注入帧），需按 fp/punt 交叉判读。
6. **C19 PTGC 窗口快照不可得**：RouterOS `/system script` 不支持 shell
   重定向；硅上 PTGC 回读历史不可观测（Boot #38/#39）。以后端 dmesg
   的 `LAG member 3 present`/`LAG group 0 enabled: ports 3+4`/
   `disabled (member 3 left)` 为准；不把未观测写成寄存器 PASS。
7. **IT-BR-01 未复现**：phase 1 前奏重建+E1 16/16、churn 200/200；
   phase 2 诊断前奏+E1 16/16、板内探针 50/50、仪器版 arms 见 §5.5。
   按 S-10 记录为 narrowing evidence，**不据此改判**；触发条件与失败
   瞬间机制仍待证。历史对比注意：Boot #46 的 0/30 发生在旧
   packet_hook `b6f4d15f`（br2 fast path 未解析）上；Boot #48 使用修复后
   `315586dc`（br2 快路径已安装），数据面路径已变化，不能把“未复现”
   直接归因于时间/环境。
8. **树状态口径**：`$K/.version=144`（诊断后状态），生产身份仍为
   #142 artifact `44b7a414…`（本波未重建内核）。
9. **待证**：(a) Boot #46 触发条件（同 boot 历史配置/时序）的精确定位；
   (b) 复现态下的逐帧 hop（板内探针已备好）；(c) C19 PTGC 寄存器语义
   的硅上可观测性；(d) B-02(b) 官方硬件是否同样丢帧（无官方 EN7581
   后端可测，既有待证）。

## 9. 证据索引与自校验

- 交付目录 `$S/board30_wp12c48/`：
  - `00_preflight/`（G0 32/32、FIT/initrd/模块成员证明、fit_member_proof.json）；
  - `10_g1/`、`20_g2/`（G1 73/73 含首跑、G2 37/37）；
  - `30_item3/`（G2b/G3b、traffic_frames.json、CRITERION_CORRECTION.md）；
  - `35_parity/`（C1/C2/C5 13/13）；
  - `36_c19/`（有界 C19：drop/back、dmesg_full、recheck 9/9）；
  - `40_regress/`（B-01/IF-07/SW-11/IT-BR-02 V 20/20）；
  - `40_item2_phase1/harness_churn/`（churn 200/200 + reclass）；
  - `55_e1/`（phase1 E1 16/16）；
  - `phase2/10_g1_diag/`、`phase2/50_item2_phase2/{cal,cal2,localprobe}`、
    `phase2/30_six/`、`phase2/60_flap/`、`phase2/55_e1/`、
    `phase2/harness_churn|steady/`（诊断相）；
  - `50_item2_phase2/build/`（仪器模块、诊断 initrd/FIT 构建件）；
  - `90_cleanup/`（G6、台账 append、锁释放）。
- 串口：生产 `wp12c48-boot48.log`（sha `3f937b4c…`（399,372 B），0 crash、0 symbol_get）；
  诊断 `wp12c48-diag-boot48.log`（sha `18a674ce…`（311,069 B），0 crash、0 symbol_get）。
- 自校验：交付目录 `SHA256SUMS`（本目录，排除自身）与仓库报告目录
  `SHA256SUMS.board48` 均由脚本生成并 `sha256sum -c` 复核。
- 台账：`results.jsonl` `4c6cb1746da6da7721dc9ff8bf39dfd201e6bfd6b093de16794c860d34d930aa`（1,441 行）；仓库副本
  `docs/campaign/ledger/results.jsonl` 同步。
