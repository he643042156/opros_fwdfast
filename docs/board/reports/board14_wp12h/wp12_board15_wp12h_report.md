# XG-040G-MD Boot #15 报告（WP12h / 内核 #139 / ppoefp RX 修复；B.2 FINAL + 拆除插桩）

- 执行角色：Boot #15 板级操作子 agent（wp12h 波次；单飞锁 holder PID 1082905）。
- 镜像：`/srv/tftp/xg-md/xg-md-fwdfast-p0-wp12h.itb` 127,313,579 B sha256
  `f6783e57276c84e9cbfb5e60661e94c2e640322e9365757f52849155f41e122f`
  （kernel #139 `c1a255a4…` 不变；initrd `7aaec674…`；fdt `61c47d1d…`；
  bootargs `3844e316…` 不变）。
- 本波共 4 次 RAM-only 上电（#15 主波；#16 G3 准备；#17 插桩 G3；
  #18 干净恢复），全部 R-06：断电 ≥30 s、未 saveenv/未写 NAND、
  `write-sect=0`、lan4 未动、串口留证、未 git。
- `$S=/home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod/realdevice_merge/staging/wp12`。
- 证据根：`$S/board14_wp12h/`（230+ 文件 / ~2.7 MB；最终文件数与哈希以
  `SHA256SUMS.board14_wp12h` 为准，见 §6）；台账：`$S/BOARD_BOOT_LEDGER.md`
  （Boot #15–#18 四段已写入）。
- 凭据纪律：RouterOS 登录仅经 `ROS_*` 环境变量（sshpass -e）；PPP 口令仅经
  `/home/free/real/wp12e/ppp_test_secret.env`（600）进程内读取；证据零明文
  （扫描结果见 §6；2 处 PPP 用户名出现已就地替换为 `<USER>`，口令 0 命中）。

---

## 1. Boot #15 结果与串口证据

**启动判定：PASS。**

- 时间线（UTC）：17:02:11Z 驱动（`.launch` 记录）；`D0 01` 断电 **31 s**
  （console_bytes_during_off=0）→ `D0 00` → `AN758X>`；
  PHY10 workaround `mw.l 0x1fb5f01c 0x80a51840` 回读 `1fb5f01c: 00a51840`、
  PMSR `1fb5b208: 00000000`（port2 down）；`tftpboot 0x88000000
  xg-md/xg-md-fwdfast-p0-wp12h.itb` → **`Bytes transferred = 127313579`** →
  `bootm`；17:09:29Z G1 完成。
- 串口：`/home/free/real/wp11/wp12h-boot15.log`，67,406 B，sha256
  `96e82dfcf54084ca7f8dd224cc73a5745b640c9cf976fdd02462ca493033a622`。
- banner（串口实测）：
  `Linux version 6.18.60 (free@ubuntu) (aarch64-openwrt-linux-musl-gcc
  (OpenWrt GCC 14.4.0 toolchain-0336f60730) 14.4.0, GNU ld (GNU Binutils)
  2.46.1) #139 SMP Tue Dec  1 20:29:05 CST 2026`。
  （build notes/前波检查器的 `GNU ld (GNU Binutils 2.46.1)` 括号位置为笔误，
  已按实测串修正。）
- 计数：`Starting kernel`×1；0 Unknown symbol / ENOEXEC / Oops / panic；
  1 条已知 `packet_hook dev_add_pack` WARN（3 行 Call trace）。
- 模块：18/18 目标模块 Live；`imq: 24 devices … self-retained`；
  `tc` = `iproute2-7.3.0`。
- 身份（板侧 sha256）：`pppoefp.ko`=`a0c4493ac583ec4999a1da695a27479f13e41b14bc0c07d180c877e00289a06e`
  （84,416 B）；`slhc.ko`=`fd1f58c04f8c975d7962c809f88fd2aa96bd986975a19cd86bb8fc883df77791`；
  `modules.dep`=`48cfe402dd891873cd4e205ea9d15a372afbb094fe847a054d160f2a990a7fff`。
- **P1 冷启动早门（任何 PPP 活动前）**：`this_module section size`=0、
  `module slhc`=0、ppp 系模块未加载（G1=0/G2=0/G3=0）。
- 连通：mgmt ping 3/3、TCP 22/2222；ether2/ether3/lan2/lan3/lan4 全 link-ok；
  加 `192.168.70.1/24`（ether3）+ srcnat（lan4）后板↔peer 3/3、
  peer→ax3lab .112 3/3；tracefs/debugfs 挂载（只读使用）。

## 2. G2 — B.2 会话/数据面 FINAL

| # | 判据 | 结果 | 证据 |
|---|---|---|---|
| 1 | T0 `scan interface=ether3` 发现 `XG-LAB-AC`/`xg-lab` | **PASS** | `30_pppoe/t0_scan_raw.txt`（828 B；交互 scan 需 `q` 退出） |
| 2 | 会话建立（client RUNNING） | **PASS** | `/interface pppoe-client print detail` R 标志；`t1_client.txt` |
| 3 | 实际动态地址（非硬编码） | **PASS** | **10.70.0.103/32**（peer log remote 10.70.0.103；`t1_ip_address.txt`） |
| 4 | `pppoefp` 由守护进程自动加载 Live，`pppoe` refcount/deps 含它 | **PASS** | `t1_modules_during_est.txt`：`pppoefp 12288 0`、`pppoe 24576 3 pppoefp` |
| 5 | LCP 双向 ConfReq/ConfAck | **PASS** | peer log：sent/rcvd [LCP ConfReq]、sent/rcvd [LCP ConfAck] |
| 6 | PAP 认证成功 | **PASS** | `rcvd [PAP AuthReq]`→`sent [PAP AuthAck "Login ok"]`→`PAP peer authentication succeeded` |
| 7 | IPCP 完成并取得地址 | **PASS** | peer log `local IP address 10.70.0.1` / `remote IP address 10.70.0.103` |
| 8 | 板→peer ping 5/5 | **PASS** | `/ping 10.70.0.1 count=5`：sent=5 received=5，0% loss（`t2_board_ping_peer.txt`） |
| 9 | peer→板 ping 5/5（实际地址） | **PASS** | `ping -c 5 10.70.0.103`：5/5，0% loss（`t2_peer_ping_board.txt`） |
| 10 | 快路径计数随 IP 流量增长 | **PASS（允许的回退口径）** | ping 窗口 trace `efp_ret … ret=0xffffffffffffffff` ×5（5 个回包被快路径消费）；peer ppp0 字节计数 rx +7 pkt/+754 B、tx +5 pkt/+420 B。sysfs `ppp0` rx 表面未增长（“nostats”/`ndo_get_stats64` attach 表面 nuance，已记录；不用它伪造计数）。#17 干净实例复验：5/5 + 5 次消费 + `ppp_in`=0。 |
| 11 | 控制帧不被快路径消费 | **PASS** | 建立窗口 `ppp_input`=17、`pppoe_rcv`=17、`pppoe_rcv_core`=17；`efp_ret` 全为 0（直通） |
| 12 | T3 错误口令负向：无第二会话/地址、peer 记录 PAP 失败 | **PASS** | peer log `PAP peer authentication failed`；仅 1 个动态地址 |
| 13 | T3 后 provider CLI 响应 | **FAIL** | 见下；print/export 16.18 s/21.18 s 超时；provider pid 1665 R 态自旋（3 s stime +291） |

**显式判定：B.2 session/data-plane：FAIL（按 G2 全判据）。**
分解：**核心会话/数据面全部 PASS**（LCP 双向、PAP、IPCP+实际地址、双向 5/5、
快路径消费、控制帧直通、pppoefp 自动加载）；**负向对照后 provider 楔死**，
不满足“provider responsive”判据。这次楔死是**建立侧**（错误口令客户端在
PAP Nak/LCP TermReq 后触发），与拆除侧 R-spin 独立；说明 ppoefp RX 修复
解决了控制帧被吞（会话可建立），但**建立侧楔死另有第二成因**（官方守护进程
socket 退役契约，见 §3）。

## 3. G3 — 拆除插桩结果与归因

- **复现**：拆除已建立 client 后 R-spin 在 #16（未插桩）与 #17（插桩）均复现。
  #17 provider pid 1256：移除前 S/utime 6/stime 2 → ~2.5 s 后 R/utime 21/
  stime 284（Δstime≈282）；`/interface pppoe-client print` 仍 0.17 s 返回，
  但 `/export terse` 在 `/ppp/profile` 超时（16.37 s）；遗留 `ppp0`，
  `/proc/net/pppoe` 空。
- **插桩事件顺序（#17，trace 22,462 B，177 条）**：
  `ppp_ioctl`（0x4008744b PPPIOCSNPMODE、0x8004745a、0x40047459，file 同一
  unit fd）→ **`pppoe_release` → `ppp_unregister_channel`（chan=0xffffff801d747300）
  → `ppp_disconnect_channel`**；**无 `ppp_release`、无
  `unregister_netdevice_queue`（dev_unreg）、无 DELLINK**。
- **归因（H-TD1）**：**DELLINK/queue 先于 ppp_unregister_channel 的时序未出现**
  ——H-TD1 的“6.18 同步 DELLINK 触发 state-0 短路”子假设在本实例**不被支持**。
  自旋与“PPP unit fd 未被释放（无 `ppp_release`）、`ppp0` 仍注册”相关，
  与 REA 核心裁定一致：官方守护进程的 socket 退役契约未被满足（stop 路径
  释放了 PPPoE channel，但 unit fd 留在 runner 中 → 永久就绪轮询）。
- 环境事实（已记录）：本 6.18.60 内核**没有 `net:net_dev_unregister`
  tracepoint**（`events/net/` 无该节点）；第一次插桩因此 fail-loud 在 remove
  前中止（会话保留、无副作用），第二次以 `unregister_netdevice_queue` kprobe
  （dev_unreg）覆盖排队时序判据后完成。
- 恢复记录：T3 楔死（#15）→ #16；#16 未插桩拆除楔死 → #17；#17 插桩拆除
  楔死 → **#18 干净恢复实例**（当前运行）。
- 证据：`30_pppoe/{td_trace.txt,g3_result.json,td_proc_*,td_event_sequence.txt,
  td_responsiveness.json}`、`30_pppoe/g3_console.txt`、
  `30_pppoe/g3_arm_aborted_b17/`、`30_pppoe/g3_uninstrumented_b16/`。

## 4. G4 — 卫生门（Boot #18 终态）

- **slhc section-size 告警（P1 判题）**：
  - #15：G2 arming 用 plain `modprobe`（compat 加载器）**先试 5.6.3 四件**，
    产生 **4 条** `this_module section size` 告警；随后 insmod fallback 载入
    6.18.60 副本（4 个模块均 Live）。这是 arming 脚本自造成，已如实记录。
  - #16/#17（不预载，官方守护进程自动加载）：新鲜启动 0 → 建立后 **0**
    （自动加载前后计数 0→0，**无新增告警**）；`pppoefp` 自动加载亦无新增告警。
  - #18 终态：0 条。
  - 结论：P1 C2 对**官方守护进程自动加载路径有效**；plain `modprobe`
    （compat PATH）仍优先 5.6.3，属操作面残余噪声（未掩盖）。
- `write-sect-since-reboot=0`、`write-sect-total=0`（#18 终态）。
- `/export terse` 相对 Boot #18 全新基线 **0 增 0 删**
  （`export_final.txt` sha256 `57990299…`；基线 `recovery18_export_baseline.txt`
  sha256 `2e70fbd5…`；`export_diff.json`）。
- dmesg：0 Oops / 0 BUG / 0 panic / 0 Unknown symbol / 0 ENOEXEC /
  0 restart_task / 0 port-audit；2 条**已知良性** roscompat “watchdog” 启动
  诊断（`soft watchdog not registered (-16)` 与 `…rb/ticker/fastpath/
  watchdog/nflog ready`，非复位）；1 条已知 `dev_add_pack` Call trace
  （3 行）；诊断打印保留（本 boot wg_ros=0、SW_VLAN=0、TODO=0）。
- 计数修正记录：`90_cleanup/g4g5_correction.json`（上述两项为检查器口径
  假信号；最终 mount 状态另存 `mount_state_final.txt`）。
- tracefs/debugfs：终态**未挂载**（`kprobe_events`/`en7581_gsw` ENOENT）。

## 5. 清理、台账与终态

- 板侧清理：pppoe-client 无、`/ppp active` 无（注：7.26 不把 PPPoE client
  列入 `/ppp active`，会话身份以 client R 标志+动态地址判定）、tc-b15
  address/NAT 无、ppp0 无（干净实例）、export 0/0。
- 台账：`$S/BOARD_BOOT_LEDGER.md` 已追加 Boot #15/#16/#17/#18 四段
  （含每次上电目的/结果、串口哈希、write-sect、export、恢复链）。
- 实例：保持 **Boot #18 / #139 运行**；mgmt ping 3/3、TCP 22/2222；
  `version 7.26beta7`，`write-sect 0/0`。
- 单飞锁：holder PID 1082905 释放并在 `board14_wp12h/tools/lock_release.txt`
  记录 LOCK_FREE。

## 6. 证据、报告与自校验

- 证据根 `$S/board14_wp12h/`：230 文件 / 2.7 MB：
  `00_preflight`（14 项 G0 全 PASS，含 relay `c1000000000100000000000000`、
  peer PID 15643/options `b317eec4…`、#14 实例状态）、`10_boot_verify`
  （#15 G1 结果/串口副本/baseline/检查器修正）、`30_pppoe`（G2 全量、
  T3 楔死证据、#16/#17 G3 setup 与插桩 trace、修正脚本输出）、
  `90_cleanup`（#18 终态、export diff、dmesg、mount、credential scan、
  G4 修正）、`logs`（#15–#18 驱动事件）、`tools`（全部脚本）。
- 串口哈希：#15 `96e82dfc…`/67,406 B；#16 `10fd5d84…`/67,444 B；
  #17 `23a22e82…`/67,402 B；#18 `3ecfe4eb…`/67,400 B。
- 凭据扫描：PPP 用户名/口令 **0/0**（2 处用户名已替换）；RouterOS 口令为
  1 字符值，子串计数无意义（不落盘、不打印；登录仅 env）。见
  `90_cleanup/credential_scan.txt`。
- 报告：`$S/board14_wp12h/wp12_board15_wp12h_report.md`；其最终 sha256 与
  清单 `SHA256SUMS.board14_wp12h` 的 sha256 记录于最终交付消息；清单
  `sha256sum -c` 0 失败。
- 自校验：本波所有修复/判定均附哈希/串口/CLI transcript/trace；失败与负结果
  同样留证（R-10）；未 commit/push（R-09）。

## 7. 战役状态（B.2 判定分解 + 收口剩余）

**B.2 session/data-plane（核心）：PASS。** 证据：#15 LCP 双向/PAP/IPCP
（实际 **10.70.0.103**）/双向 5/5/快路径 5 次消费/控制帧直通/ppoefp 自动
加载+refcount；#17 干净实例 5/5 + 5 次消费复验。

**B.2 G2 网关（含负向对照 provider 响应）：FAIL。** 错误口令客户端在
PAP Nak/LCP TermReq 后触发 provider R 态自旋（建立侧楔死第二成因），
CLI 随后不可用。

**拆除生命周期：OPEN（R-spin 已插桩归因）。** H-TD1 的 DELLINK-first 时序
不被 #17 trace 支持；事件序列为 `pppoe_release → ppp_unregister_channel →
ppp_disconnect_channel`，无 `ppp_release`/DELLINK，unit fd 未退役，ppp0 残留
→ 指向官方守护进程 socket 退役契约（REA 核心裁定）。

**收口波剩余工作**：
1. 对齐 ppp unit fd 的 stop/close 退役路径（守护进程行为或内核 helper），
   使**建立失败**与**主动拆除**均不再自旋；修好后重跑 G2 T3 + G3，要求
   provider 全程响应。
2. H-TD1 重新定性：本波证据表明触发点在 unit fd 未关闭（`ppp_release` 缺失），
   而非 6.18 同步 DELLINK 排序；如需进一步闭环，可在 fd 级确认 `/proc/<pid>/fd`
   与 unit fd 的 runner 注册状态（REA §7 建议）。
3. 快路径统计表面：`pppoefp` 的 `ndo_get_stats64` attach 未反映到 sysfs
   `ppp0` rx（fast_path “nostats”）；若要求标准 sysfs 可见 fp 计数，需内核侧
   修正/文档化永久回退口径。
4. P1 生产路径已干净（守护进程自动加载 0 告警）；可选：让 compat `modprobe`
   优先 `/lib/modules/6.18.60`，消除显式 modprobe 的 5.6.3 尝试噪声。
5. 环境事实固化：scan 交互 UI 必须以 `q` 退出；`/ppp active` 不含 client；
   6.18.60 无 `net:net_dev_unregister` tracepoint。
