# Wave 13g / Boot #7-#9 最终报告（WP12F 三缺口闭环波）

- 生成：2026-12-01（主 agent 按 R-00 落盘子 agent 交付正文；子 agent 运行环境禁止其直接写报告类 .md）
- 镜像：`/srv/tftp/xg-md/xg-md-fwdfast-p0-wp12f.itb`（126,281,703 B，sha256 `61939a7edb54fe568dcff95730070ba5f6a726114646cbb42178dc205406a043`，kernel `#138`）
- 证据根：`$S/board12_wp12f/`（317 文件，`SHA256SUMS.board12` 全 OK）；台账 Boot #7/#8/#9 三段（`57b0f887…`）

## 1. Boot #7 结果与串口证据

- Boot #7 上电：`D0 01` 断电 31 s（断电窗口 console 0 B）→ `D0 00` → `AN758X>`；PHY10 `mw.l 0x1fb5f01c 0x80a51840` 回读 `00a51840`、PMSR port2=0；`Bytes transferred = 126281703`；`bootm`。
- 串口：`/home/free/real/wp11/wp12f-boot7.log`，63,679 B，sha256 `84ad8923bb6f88c2ba3b2dfa4644684b712ab78da6bffbf71d14da6b8aeef3a7`。
- banner：`Linux version 6.18.60 … #138 SMP Tue Dec  1 16:35:37 CST 2026`；`Starting kernel`×1、`imq: 24 devices`×1、`en7581_fp ready: switch0 id=51 variant=39 ports=3`。
- 模块判定：18/18 PASS（packet_hook、phy_helper、switch、air_en8811h、en7581_fp、xt_misc、cls_linear、cls_fw、ebtables、ebtable_filter、ebtable_nat、portinfo_eth5、ipip、sit、ip6_tunnel、ip6_gre、sch_htb、imq）；0 `Unknown symbol`、0 `ENOEXEC`、0 Oops/BUG/panic；`tc utility, iproute2-7.3.0`；tracefs `kprobe_events` 存在、`register_kprobe` 符号在（D4）。
- WG 模块启动时不在载、首次使用（建 wg 接口）时 5/5 auto-Live（Boot #6 t=1721 s 规律）；G2 已实测确认。mgmt 3/3、TCP 22/2222；ether2/ether3/lan2/lan3/lan4 link-ok；拓扑地址+NAT 后 board↔peer 3/3、peer→ax3lab 3/3。
- 上电次数偏差（如实记录）：本波共 3 次上电——#7 初测；#8 为 B.2 ppp provider 楔死后的恢复；#9 为终态清理。G4–G7 在 Boot #8 执行，G8/G9 终态在 Boot #9；每次均按 R-06 断电 ≥30 s、RAM-only、串口留证。Boot #8/#9 串口：`f7c8ff87…`（63,667 B）/ `f9b4f042…`（63,683 B），均 0 Unknown/ENOEXEC/Oops。

## 2. 门表 G2–G8

| 门 | 判定 | 关键数字 |
|---|---|---|
| G2 WG 路由（B.3） | **FAIL（完全留证）；数据面 PASS** | 数据面：wg-t6→wg9、listen 13231、`wg_ros SET … vrf=`、5 模块 Live、handshake、`ping -I wg9 10.220.0.2` **3/3**。路由：`blackhole 10.220.0.0/24 nhid 196613 dev lo`；`ip route get` **EINVAL**；ROS ping **0/3 STATUS 22**；container→board **0/3**；清理后无残留、export **0/0** |
| G2 / F2 raw | **证据完成（未实现，按简报）** | 单条设备 nexthop：`nh_flags=0x40`、`msglen=48`、attrs=`NHA_ID + attr 0xc(12,len8,4B) + NHA_OIF`，kretprobe **ret=-22**（逐条）；组消息 member=1 时 ret=0、member=真实 id 时 ret=-22。根因：6.18 严格 `nlmsg_parse`（NL_VALIDATE_NESTED）要求 NLA_NESTED 带 `NLA_F_NESTED`，vendor attr 0xc 未带位 → parse 阶段 EINVAL；F1 已在 vmlinux（`tst w25,#0xffffffbb`） |
| G3 PPPoE（B.2） | **FAIL（新楔死）** | T0 scan **PASS**（`XG-LAB-AC`）；peer 创建 Session 1/2/3（10.70.0.100/.101/.102），pppd **同秒 Modem hangup**、PADT 源 MAC 告警；板 `/pckg/ppp/nova/bin/ppp` **R 态自旋**、CLI ppp print/remove 与 `/export /ppp/profile` 超时；有效凭据复测同样楔死（与凭据无关） |
| G4 VRF | **PASS（含 parity nuance）** | `lo` 变体：CLI 静默接受、VRF 创建（kernel vrf1/table 100001），**lo 未被 enslave**（内核官方 loopback 拒绝未在 CLI 呈现，与文档预期 CLI 报错不同）；`lan2` 变体 **SUCCESS**（vrf3/table 100003、eth2 `master vrf3`/`vrf_slave`），删除后脱离、载波恢复；export **0/0** |
| G5 H1 归因 | **PASS（H1/H2 关闭）** | add/del/opts/setopts + `gsw_vlan_update` 全部 **`comm=bridge2`**（pid 1592/1712）；栈 `en7581_gsw_port_* → switch_port_ioctl → switch_port_siocdevprivate → dev_ifsioc → dev_ioctl → sock_ioctl → compat_sock_ioctl → __arm64_compat_sys_ioctl → el0_svc_compat`；vid 0x1/0x64/0xc8/0xfff、flags 0x0/0x4/0x6/0xe |
| G6 B.4 | **关闭** | `rule reset-counters` **接受**；`rule reset-counters-all` 官方报错 `bad command name …`（两种文本留证）；无交互确认 |
| G7 spot | **PASS** | QoS 10M **10.23 Mbps、丢 38,467**；reset-counters-all 即时 **0/0**（1.7 s 后 328 B 为环境流量）、20M 再生 2,645,302/5,020；MARK **rev=3 size=48**；IT-FW-01 NAT 3/3、drop .113 **0/3**、删除恢复 **3/3**；0 Oops/watchdog；export **0/0** |
| G8 卫生 | **PASS（终态 Boot #9）** | write-sect **0/0**；0 Oops/BUG/panic；0 watchdog/restart；0 port-audit；串口显式 grep `Oops/BUG:/panic`=0，`Call trace`=1（已知 `packet_hook dev_add_pack` WARN）；tracefs/debugfs 未挂载；预期诊断：`TODO: implement en7581_gsw_port_set_vlan_opts` 6 行、`wg_ros:` 1 行；新噪声 `packet_hook: inject on nonexisting dev: 41/42` 59 行（VRF 删除后，良性，已登记） |

## 3. H1 归因结论（契约级）

**0x89FE sub 4/5/6 由官方 RouterOS 用户态 `bridge2` 进程发起（32 位 compat 用户态），不是内核 net/bridge2，也不是内核线程。** 证据：所有 en7581_fp VTU writer（含内部 `gsw_vlan_update.isra.0`，vid 0xc8/port 2）的 `comm` 均为 `bridge2`，栈统一为 `switch_port_ioctl → switch_port_siocdevprivate → dev_ifsioc → dev_ioctl → sock_ioctl → compat_sock_ioctl → __arm64_compat_sys_ioctl → el0_svc_compat`。H1/H2 的 xref 盲区由此关闭。

## 4. 清理与最终状态证明（Boot #9）

- 板卡：WG/VRF（仅 main）/pppoe-client/queue/bridge 全空，192.168.70.1/24 已移除；内核无 10.220/blackhole 侧路由、无 wg 残留。
- `/export terse` 对 Boot #9 全新基线（17 行）**0 增 0 删**；`write-sect-since-reboot=0`、`write-sect-total=0`；dmesg 与串口均 0 Oops/BUG/panic；0 watchdog/restart。
- tracefs/debugfs 未挂载；容器 macvlan/sniff 设备、.113、wg8、iperf、qemu/wg 工具清理；peer 测试路由清理（.112/.113 不在路由表）。
- mgmt ping 3/3、TCP 22/2222；**实例保持 Boot #9 / #138 运行**；锁已释放：holder 936058 已终止、`flock -n` 通过（LOCK_FREE），记录 `board12_wp12f/tools/lock_release.txt`（utc 10:49:00Z）。
- 凭据：env 文件（600）唯一来源；PTY 折行碎片已窗口清洗（2 文件、0 残留），后续改为短 set 命令+零原始输出；见 `30_pppoe/SECURITY_SCRUB_NOTE.md`。

## 5. 台账、证据与自检

- 台账已更新：`$S/BOARD_BOOT_LEDGER.md` 追加 Boot #7/#8/#9 三段，265 行，sha256 `57b0f887a3ec67e2a9590cdc7cd8d3222b3d9aeaa55315b5c64cb273c746a5fa`（追加前 `20b8b9be…`）。
- 证据根：`$S/board12_wp12f/`，317 文件；`SHA256SUMS.board12`（317 行，全部 OK）sha256 `7e064550a1322f63d8dff64b4d9c6f0d151328a72c1838fa85ceee52038e92b`。子目录：`00_preflight`、`10_boot_verify`（B7）、`10_boot_verify_b8`、`10_boot_verify_b9`、`20_wg`（含 `trace_D_ret_replay.txt`、`G2_final.json`）、`30_pppoe`（含两份 WEDGE_SUMMARY、SECURITY_SCRUB_NOTE）、`40_vrf`、`50_h1`、`60_b4`、`70_regress`、`90_cleanup`、`tools`。
- 自检：所有数字均来自本波板上串口/CLI/dbgsh/tracefs/kprobe 输出；失败样本（B.3 路由、B.2 楔死、VRF lo 差异、QoS reset 328 B 环境流量、两处脚本检查假阴性）均保留并注明；未改 `$K`/`$W` 源码、未 git、未写 flash、`write-sect=0`。

## 6. 开放问题 / 新噪声

1. **B.3 F2（最高优先）**：实现"宽松解析/显式忽略 vendor attr 0xc"后重跑 G2；拒绝路径已逐条闭证。
2. **B.2 PPP 通道楔死（最高优先）**：ppp 用户态在通道挂接后 hangup 并自旋，需对齐官方 5.6.3 的 `PPPIOCATTCHAN/PPPIOCSMTU`/pppoe 0x8100 shim 契约；诊断时预留恢复上电。
3. 新噪声：`packet_hook: inject on nonexisting dev: 41/42`（VRF 删除后 59 行，周期性、良性）。
4. VRF `lo` 变体：内核官方拒绝 lo enslave，但 RouterOS CLI 静默保留 `interfaces=lo`（CLI 未呈现 EOPNOTSUPP）。
5. p10 解析器假阴性：`air_en8811h` 因 dbgsh prompt 前缀被误报缺失（人工核对在载）；QoS `reset_zero` 首次 328 B 为采样后环境流量（补充复测即 0/0）。

## 7. 战役状态

**B.4 关闭；VRF 通过（物理接口，lo 为官方内核拒绝但 CLI 静默的 parity nuance）；H1/H2 关闭（bridge2 归因）。B.3 路由闭环与 B.2 PPPoE 仍 OPEN，且均已从"现象"推进到可执行的根因/楔死证据（F2 attr-0xc 严格解析拒绝；ppp 通道挂接后 hangup+provider 自旋）。**
