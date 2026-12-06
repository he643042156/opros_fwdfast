# RESEARCH-STATE — 交付后终态（S-11 + 短接线 + B-02/竞态统计 + bridge2 模块化 + mesh/ovpn/macsec + 三合一终验，Boot #44–#51，2026-12-06）

本文件是仓库的“当前状态快照”，优先级高于各历史报告中的旧结论。历史文档保留原样，
以保留审计链；冲突时以本文件 + 最新 Boot 记录（`docs/board/BOARD_BOOT_LEDGER.md`）
为准。

- **Boot #51 三合一板级终验快照点（2026-12-06，板级单飞；最新）**：生产 FIT `e9b97f20…`/126,866,183 B（kernel **#147** `1d9d8c86…`、fdt `83ba0217…`、initrd `b6c836f2…`/109,750,828 B/1,178 成员、`/init` `a61e2478…`）；装载 **0x87000000**（`tftp_bytes=126,866,183`）。**容量**：rootfs 可用 **15992 KiB**（stat -f /；≥11,760；free-hdd 15.6MiB）、`/ipv6` 与 cfg-store 正常、0 ENOSPC——Boot #50 满载缺陷永久修复。**G1 84/84、G2 37/37**（export 0/0）。**macsec 官方路径：hostap 标准 MKA ↔ RouterOS dot1x 首次线上互通 PASS**（`open-encrypted`、`aes-gcm-128`、key-server yes；双向 ping 5/5；板 tx-sc-encrypted 20→44/rx-sc-ok 7→19；peer SecY tx_enc 7→19/rx_ok 28→48、rx_invalid 0；peer eth4 349→409）。**ovpn 官方路径：compat 修复板级达成**（CBC/GCM 两轮 add 均 ~0.2 s、client/ppp/refcount 1/`/ros/dev/ovpn`；TLS 1.3、PUSH_REPLY、192.168.98.2、monitor connected），**真实密文数据面 E**（板 `ovpn_process_rx: decrypt error -74 (EBADMSG)`；peer `Authenticate/Decrypt packet error: bad packet ID`/`unknown IP version`；双向 ping 0/5、隧道 fetch 超时；CBC/GCM 同型）→ 定位为 ovpn.ko 数据通道（V1/V2 帧格式或密钥安装）真实缺陷，后续模块波次 REA 修复后复测。**mesh spot PASS**（daemon/DHCP 真实 L2 192.168.111.110/stats/FDB；0x9aaa 50/50 + peer eth4 burst 额外 47.9 帧）；0x89f1 E。桥回归 IT-BR-02 V/B-01/IF-07/SW-11 65/65 + B-02 22/22 PASS。G6：初清仅余 sniffer 运行态 1 行，验证 boot 后 `/export` 0/0、write-sect 0/0、板卡 OFF、锁 FREE；台账 +10 → `f2b6963300da`。详见 `docs/board/reports/board33_wp12c51/`。
- **Boot #50 上板验收快照点（2026-12-06，板级单飞）**：生产 FIT `c8986d49…`/138,042,735 B（kernel **#147** `1d9d8c86…` + mesh/ovpn/macsec 组合 initrd `3383bcd4…`/120,927,380 B）。装载：0x86000000 被 U-Boot LMB 拒绝（trying to overwrite reserved memory）→ 同一 FIT 从 **0x87000000** 装载成功。Boot #50 initrd 使 147.3 MiB rootfs 满载（GC/cfg-store 错误、mode/crossfig 退出、/ipv6 菜单缺失；#49 无此问题）：以 RAM-only `rdinit=/bin/sh` 在 userspace 前删除未使用 5.6.3 参考模块树（+11.7 MiB）后 `exec /init`，userspace 全功能（export 0/0）。板级判定：**mesh** daemon A/B + DHCP 跨 lan2↔lan3 真实 L2 **PASS**（lease 192.168.111.110；stats/FDB 增长）、0x9aaa 内核封装 50/50 探针 + 对端 eth4 RX +≈50 帧 **PASS**、0x89f1 **E**（后端未实现）；**macsec** 内核 SecY `prove lan2/lan3` **PASS**（0x88E5 密文/0x88B5 解密、双向计数 +24/+24）、官方 dot1x↔peer `macsec_qca` MKA **E**（peer QCA SecY 初始化失败，status=negotiating）；**ovpn** 内核 UAPI selftest 板上 **PASS**（ADD/TX/RX/计数/控制/DEL）、官方 `/interface ovpn-client` add **E**（RouterOS 配置动作超时，无 ppp/netdev/UDP 活动）；peer OpenVPN 2.4.7 服务端与证书交付/导入 **PASS**。G1 **91/91**、G2 **35/35**、G6 验证 boot **15/15**（export 0/0、write-sect 0/0）；板卡 OFF、锁 FREE；台账 +13 → `139d74e4…`。详见 `docs/board/reports/board32_wp12c50/`。
- **Boot #49 快照点（2026-12-05，bridge2 模块化上板）**：生产 FIT `b4729890…`/133,886,483 B（kernel `#146` `b73a1054…` + 独立 `bridge2.ko` `1937f186…`/3,241,824 B）；**bridge2 以模块装载在 switch 之后**（有效 `ros.insmod=` 顺序 packet_hook→phy_helper→switch→bridge2→air_en8811h→en7581_fp；`/proc/modules` LIFO 复核），导出面 21/21 对齐官方；宿主 `Module.symvers` 新基线 `00124fcf…`/565,007 B（旧 `8d6da9db…`）；G0 34/34、G1 **83/83**（含 verdict；banner `#146`；bridge2 `1937f186…` 两处且位于 switch 之后；dmesg 0 `Unknown symbol`/`exported twice`/`failing symbol_get`；宿主 `Module.symvers` `00124fcf…`）、G2 官方奇偶 **36/36**；B-02 frame-types 矩阵 **22/22**（PVC ACC_FRM 0x2210 三态）、回归 B-01/IF-07/SW-11/IT-BR-02 V **65/65**；C1/C2/C5、fp_bridge_active=1（counter [12, 1272, 0, 0]）、PPP/monitor、C19（mode-0 silent + mode-1×2）PASS；G6 验证 boot 14/14：`/export` 0/0、write-sect 0/0、板卡 OFF、锁 FREE；台账 +11 行 → `8880507b9e40…`。详见 §12 与 `docs/board/reports/board31_wp12c49/`。
- **Boot #48 快照点（2026-12-05）**：生产 FIT `6cd30b70…`/127,523,887 B
  （kernel `#142` `44b7a414…` + packet_hook `315586dc…`（两处，GPL 导出
  修复）+ `en7581_fp 9b87d899…`）；**fp_bridge_active 修复上板 PASS**：
  桥 up 后 `/sys/kernel/fp_bridge_active`=1、实 punt 6 帧 →
  `fp_bridge_counter [6,636,0,0]`、dmesg 0 `failing symbol_get`；
  G0 32/32、G1 74/74、G2 36/36；回归 B-01/IF-07/SW-11/IT-BR-02 V +
  C1/C2/C5 + C19（有界）PASS；**IT-BR-01 两相（生产 + cpu_mib 诊断）
  前奏重建+E1 32/32、churn 320/320、steady 80/80、板内清洁探针 50/50，
  均未复现，维持 NOT-CLOSED**；B-02(b) 台账行追加
  （`9804500e…`→`4c6cb174…`，1,441 行）；G6 验证 boot `/export` 0/0、
  write-sect 0/0、板卡 OFF、锁 FREE；详细见 §11 与
  `docs/board/reports/board30_wp12c48/`。
- **Boot #47 快照点（2026-12-05）**：内核 `#142` + `en7581_fp` `9b87d899…`（B-02 修复）；B-02 板级 **PASS**（H 端口 tagged 入口丢弃 + PVC 寄存器证明 + 哨兵 A/B）；回归 B-01/IF-07/SW-11/IT-BR-02 全 PASS；IT-BR-01 修复后 N=50×2 harness churn 200/200 + steady 200/200 = 400/400（本 boot 未复现）；G6 /export 0/0（Boot #47c 复核）、write-sect 0/0、断电 hold 32.0s、板卡 OFF、串口 297,331 B（`b6d0d2a8…`）/#47c 74,639 B（`4ab6c6bf…`）0 crash、锁 FREE；台账 `5eab6aa67b70…`（1424 行）→ `9804500ea743…`（1432 行），+8 行，batch `WP12S11R4`。详细见 §10 与 `docs/board/reports/board29_wp12c47/`。
- **S-11 快照点（2026-12-05）**：官方 CLI 全面验收 Boot #44 完成（Cat-A 96：**82 PASS / 8 E / 3 DIFF-V / 3 NOT-CLOSED / 0 FAIL**）；Boot #45 G6 复核 `/export` 0/0、write-sect 0/0、板卡 OFF、锁 FREE；台账 `7bdb95de…` → `c72c351f…`（+164 行，append-only）。详细见 §8 与 `docs/board/reports/board27_wp12c44/`。
- **短接线闭环快照点（2026-12-05）**：Boot #46 在 lan2↔lan3 短接在位下完成 S-11 六个 E 项与 IT-BR-01 E1 决胜复测：IF-06/IF-07/SW-02/SW-03/SW-08/SW-11 **全部关闭**；IT-BR-01 = **NOT-CLOSED（(c) 扩展：交换机 CPU-punt 间歇失败，短接非确定性根因）**；B-01/B-05 PASS、SW-07 按官方 CLI parity 结案、B-02 FAIL（frame-types 快路径旁路）；IP6-04 按 F4 REA 板级重跑 **PASS**；G6 `/export` 0/0、write-sect 0/0、板卡 OFF；台账 `9f83d44f…`（1,409 行）→ `5eab6aa6…`（1,424 行，+15 行，batch `WP12S11R2`）。详细见 §9 与 `docs/board/reports/board28_wp12c46/`。

## 1. 平台与基线

| 项 | 值 |
|---|---|
| 板卡 | Nokia XG-040G-MD（Airoha EN7581 / AN7581） |
| 官方用户态 | RouterOS 7.26beta7 arm64（build 2026-11-19） |
| 内核 | Linux 6.18.60 realdev，**`#146`**（`.version=146`；`CONFIG_BRIDGE=n` + bridge2 模块化） |
| 内核 `Image.gz` | `b73a1054b89991d22531066a2ed8c62d068a704830e765525d7b52f78ea2c8b3`（17,088,750 B；Boot #49） |
| 上一内核（`#140`，回退用） | `14d272659463982a4a84d2da1a46055e3d69b9bcdd88dd1bd61848d057e92e73`（17,210,138 B；从 Boot #41 FIT 提取，存 `wp12s10_evidence/Image.gz.k140`） |
| PONWRT 基线 | `f6977f2947eb355b106470354feae3d14868fbdd` |
| 最终后端 | `en7581_fp_work_lag`；源码 `en7581_gsw.c` = `907427d75272376ac4a85704616392b0c41952ed51b94a4d774819e9be896bed` |
| 最终后端 `.ko` | `en7581_fp.ko` = `5b900d15a6c4d38b86903bd75bb66cc7370cf257115282e17c1b758dcb813ce0`（1,355,264 B；C19 teardown 修复） |
| 最终 packet_hook | 源码 `main.c` = `23aa51b2e518ededa0cc0dd908038ac5f20e142da554d961fe80155f9e6c3547`；`packet_hook.ko` = `b6f4d15f812e7e6af33368b5f411f5c8224d2a6543be13d41243859763035a76`（1,308,744 B；DHCP RX tap 修复） |
| 最终 switch | `switch_work_c6/switch.ko` = `678f0e0d5a411cc49843566a5879099691b66d1dbcebfee0603ebe727aa9f039`（549,336 B） |
| patched bonding | `bonding.ko` = `f684d450bb3f2853adb200fbb96e25c0836951f2f418972beafa527fbd372dac`（1,280,216 B；C19R enslave + D-3 release 并集） |
| Boot #42 FIT | `xg-md-fwdfast-p0-wp12c42-mem.itb` = `96ea3aa1bc6806151d8e960127020ac203f46e3cff46354cc1f1a3c73e202e3d`（127,519,283 B） |
| Boot #42 initrd | `d33ff97e11e386e96fd76e92b4af570bec7a49ae84fa80e2eae93a268da4ab90`（110,283,060 B） |
| Boot #42 fdt / kernel 成员 | fdt `61c47d1d795671114a56c814cfc4c75f46567ffdaf395da9b7b7a4232caa60e2`；kernel `6b8e4630…`（成员证明 A/B 一致） |
| Boot #43 FIT | `xg-md-fwdfast-p0-wp12c43-mem.itb` = `13b17800ca148e9334ca095e120fabd49415bff11bd773a787842a3485c09bad`（127,519,347 B；唯一变化为两处 6.18.60 ppp_generic 成员） |
| Boot #43 initrd | `fc1a9c7118dc45fb103152c77bb6ebd10657ad8802f715e627b16e6f90deba8e`（110,283,124 B；member diff changed=2 / unchanged=1564） |
| K1 ppp_generic | `ppp_generic.ko` = `6f9851ace2f1bc3a6c1c304cbcb1c8f1e8c4cd65a20e991859981829695420cb`（556,816 B；`SIOCGPPPSTATS` 44 B，对齐官方 `970e0d34…`/44,440 B；补丁 `42270065…`） |
| 上一镜像（Boot #41） | FIT `00663149…`/127,489,079 B；initrd `4df645fe…`/110,252,860 B；kernel `#140` `14d27265…` |
| 验收台账 | `cli_test_726/results.jsonl` = `7bdb95de95c126492119f8b9cb35dd80390769cd769457162454b9152475bffc`（705,746 B；BOOT43 +4 行全 PASS；append-only；仓库快照 `docs/campaign/ledger/results.jsonl`） |
| S-11 验收（Boot #44/#45） | 报告 `docs/board/reports/board27_wp12c44/`；Cat-A 96 = 82 PASS / 8 E / 3 DIFF-V / 3 NOT-CLOSED / 0 FAIL；台账 `c72c351f22fccdbcd8452b471e24928f430ca92148ffbb5f55f7c329542ebdbe`（804,733 B；+164 行）；Boot #45 G6 export 0/0 |
| 短接线闭环（Boot #46） | 报告 `docs/board/reports/board28_wp12c46/`；六 E 项关闭、IT-BR-01 NOT-CLOSED（(c) 扩展）、B-01/B-05 PASS、SW-07 parity PASS、B-02 FAIL；IP6-04 PASS；台账 `9f83d44f458…` → `5eab6aa67b708891…`（1,409→1,424 行；+15，batch `WP12S11R2`）；Boot #46c G6 export 0/0、write-sect 0/0、板卡 OFF |
| Boot #47 | 内核 `#142`（`44b7a414…`/17,210,099 B；`kernel/patches/0003-ros-bridge2-switch-group-16bit-sentinel.patch`）；`en7581_fp` `9b87d899…`/1,359,848 B（PVC ACC_FRM）；FIT `6a61f872…`/127,523,887 B；initrd `64961af3…`/110,287,708 B；`Module.symvers` 仍 `8d6da9db…`；报告 `docs/board/reports/board29_wp12c47/` |
| Boot #51（2026-12-06，三合一终验） | FIT `e9b97f20…`/126,866,183 B（kernel `#147` `1d9d8c86…`、fdt `83ba0217…`、initrd `b6c836f2…`/109,750,828 B/1,178 成员、`/init` `a61e2478…`）；装载 0x87000000；G1 84/84、G2 37/37；rootfs 可用 15992 KiB；macsec 官方 MKA 互通 PASS；ovpn add/控制面 PASS、数据面 E（EBADMSG，待修）；mesh/桥回归 PASS；G6 0/0；报告 `docs/board/reports/board33_wp12c51/` |
| Boot #50（2026-12-06，上板验收） | 内核 `#147`（`1d9d8c86…`/17,089,243 B）；`mesh.ko` `f12cb6d7…`/320,992 B；`ovpn.ko` `e59b61cf…`/511,408 B；`macsec.ko` `a985c919…`/454,456 B；`Module.symvers` `b2d2f7c8…`/565,219 B；FIT `c8986d49…`/138,042,735 B（实际装载 **0x87000000**；0x86000000 被 U-Boot LMB 拒绝）；G1 91/91、G2 35/35；mesh 真实 L2/0x9aaa **PASS**、0x89f1 E；macsec/ovpn 内核数据面 **PASS**、两个官方互通门 **E**（精确阶段留证）；G6 验证 boot 15/15；报告 `docs/board/reports/board32_wp12c50/` |
| Boot #51 备料（2026-12-06，服务器侧） | 内核 `#147`（`1d9d8c86…`/17,089,243 B，未重建）；fdt `83ba0217…`/24,293 B；initrd `b6c836f2…`/109,750,828 B（1,178 成员，裁剪 5.6.3 ×400）；`/init` `a61e2478…`/847,120 B；FIT `e9b97f20…`/126,866,183 B（装载基址 **0x87000000**；6 区映射 PASS）；QEMU 三重验证 30/30、merge gate 12/12 0 FAIL、loader-shim PASS；未上板 |
| Boot #49 | 内核 `#146`（`b73a1054…`/17,088,750 B；`CONFIG_BRIDGE=n` + `bridge2.ko` 模块化）；`bridge2.ko` `1937f186…`/3,241,824 B；`Module.symvers` `00124fcf…`/565,007 B；FIT `b4729890…`/133,886,483 B；initrd `c3d878e3…`/116,771,640 B；报告 `docs/board/reports/board31_wp12c49/` |
| Boot #48 | 内核 `#142`（`44b7a414…`/17,210,099 B，未重建）；`packet_hook` `315586dc…`/1,308,744 B（GPL 导出修复，两处）；`en7581_fp` `9b87d899…`/1,359,848 B；FIT `6cd30b70…`/127,523,887 B；initrd `7b90f779…`/110,287,708 B；诊断 FIT `216acc09…` + cpu_mib `eee3c881…`（仅 phase 2）；`Module.symvers` `8d6da9db…`；报告 `docs/board/reports/board30_wp12c48/` |

### 1.1 内核基线 `#140` → `#141` 的由来

Boot #42 起基线内核为 **`#141`**，唯一增量是 IT-BR-02 的 S-1 对齐补丁
`kernel/patches/0001-ros-compact-link-notify.patch`（`603e548e42a5baa91a085892b548e3dde3c7a514daa84dda9935280736a8be38`）：
官方 5.6.3 内核的 `RTM_NEWLINK/RTM_DELLINK` 通知**无条件**使用 156 B 私有 compact
记录（`IFLA_ADDRESS` + 定长 16 B `IFLA_IFNAME` + attr 255），我方 6.18.60 在 995 补丁
中只覆盖了带 ext-mask 的 dump，通知仍为标准属性集，被官方 `net` 的 ifaces 严格解析器
（`FUN_0002b62c`）丢弃，导致桥重建后地址被判 `"interface down"`（`I - INVALID`）。
补丁把 `rtmsg_ifinfo_build_skb()` 的 `ext_filter_mask` 由 0 改为 `0x80000000u`，仅影响
通知路径（dump 不变），与官方 5.6.3 实测一致。`#140` 的 `Image.gz` 已从 Boot #41 FIT
逐字节提取保存，可随时回退（反向应用补丁并换回内核成员）。

### 1.2 initrd 5.6.3 参考树裁剪约定（2026-12-06 起，强制）

生产 initrd 构建必须排除 `*/lib/modules/5.6.3` 参考模块树（Boot #50 initrd 中 400 成员 /
11,111,437 B；板级 147.3 MiB rootfs ENOSPC 的根因处置）。官方 libumsg `insmod` 只解析
`/lib/modules/6.18.60/…`，182 个生产 `.ko` 的 vermagic 全为 6.18.60，5.6.3 树从不加载；
剩余成员中无 5.6.3 路径引用（唯一字面量为 `probe/probe_ctl.sh` 的 API 漂移注释）。
工具 `build/initrd/mkinitrd_trim_ovpn.py` + 约定 `build/initrd/TRIM_563_CONVENTION.md`；
Boot #51 initrd `b6c836f2…` 已按此约定构建（1,178 成员，Δ −11,176,552 B）。

## 2. S-10 PARTIAL 闭环战役 — 终态

### 2.1 清点与分类（服务器侧，2026-12-04）

| 项 | 数值 |
|---|---:|
| 台账物理行数 / 唯一 Gate（latest-by-id） | 1140 / 1135（清点时） |
| 原始 PARTIAL 行 / latest-by-id PARTIAL（对象） | 98 / **97** |
| A 类 RE-RUN | **60**（其中 IT-BR-01/02 由并行根因/设计轨负责） |
| B 类 RECLASSIFY | **34**（b1 官方行为/平台不适用 27；b2 环境受限 4；b3 安全/私钥 3） |
| C 类 SUPERSEDED | **3**（`IT-QOS-01`、`IT-VPN-01`、`TC-CERTIFICATE-ISSUED-REVOKE`；底层行为已被后续证据关闭，只补注不回写原始行） |
| 未分类-待证 | **0** |

- 清点/分类/逐行处置：`docs/campaign/campaign/wp12s10_partial_closure_20261204/wp12s10_partial_inventory.md`
  （`067365e6…`）。
- 正式改判登记：同目录 `wp12s10_reclass_register.md`（`703c08c1…`）。
- 来源台账（只读基线）：`$C=/home/free/xg-040g-md/fwdfast_rea/work/cli_test_726`；
  清点时 `results.jsonl` = `72c51066…`（B/C 类注记追加后）。

### 2.2 QEMU 预验证（S-5，55 个 Gate）

| 判定 | 数量 | 说明 |
|---|---:|---|
| PASS（含修正轮） | 37 | 硬件无关层（CLI 语义、证书/SCEP、密钥、netfilter/VRF/路由发布、桥/绑定监视、PPPoE 活会话） |
| REPRODUCED（真实缺陷） | 2 | `IT-DHCP-01`、`IT-IPV6-01`（后者最终判为环境/判据问题，见 §3.4） |
| PASS-QEMU（配置/FIB 层） | 2 | `IT-RT-01`、`TC-ROUTING-BGP-VPN` |
| CONFIG-ONLY | 1 | `IT-MPLS-01`（数据面需对端） |
| ENV-BLOCKED | 1 | `TC-CERTIFICATE-ENABLE-SSL-CERTIFICATE`（ACME 环境） |
| NOT-CLOSED | 1 | `TC-CERTIFICATE-SCEP-SERVER-RA-RENEW` |
| B1-DENIED（官方 device-mode） | 1 | `TC-TOOL-TRAFFIC-GENERATOR-INJECT-PCAP` |
| 平台/模块缺口（HANG/BLOCKED） | 7 | mesh×3、OVPN client×3、macsec×1（见 §5） |
| PASS-LOAD-REBOOT | 1 | `TC-SYSTEM-BACKUP-LOAD`（命令行为通过，恢复校验不可执行） |
| QEMU-LIMITED（归板级） | 1 | `TC-INTERFACE-ETHERNET-RESET-MAC-ADDRESS` |
| 板级专用/未跑 | 4 | OVPN server export + SSH/SSH-EXEC/TELNET |

证据：`$S/partial_closure/qemu_rerun_evidence/`（transcripts + `results_qemu.jsonl` +
`SUMMARY_FINAL.json`；证据树留在服务器，仓库只收录文本报告）。

### 2.3 Boot #42 真机终态（2026-12-04，同一 FIT 共 4 次启动）

- G0 preflight **25/25**、G1 **64/64**、G2 **36/36**，0 FAIL；每次 RAM-only、
  `write-sect 0/0`、断电 ≥32 s。
- 台账追加 **61 行**：**PASS 43 / E 15 / NOT-CLOSED 1 / PARTIAL-by-design 1 / H 1**。
  - A 类 60 行本体：PASS 42 / E 15 / NOT-CLOSED 1 / PARTIAL-by-design 1 / H 1；
  - 另 1 行 PASS 为 C19-TEARDOWN 修复验证行（追加进台账）；
  - 叠加本战役之前的 **34 行 B 类改判 + 3 行 C 类 SUPERSEDED**。
- **latest-by-id PARTIAL = 0**（全台账清零，1136 个对象）；`results.jsonl`
  `72c51066…` → `0df2f249…`；`BOARD_BOOT_LEDGER.md` 最终 `d5807fba…`。
- 终态：板卡 **OFF**（relay `D0 01`→`c1 10`，hold ≥32 s，ping 100% 丢包）；单飞锁释放；
  `Module.symvers=8d6da9db…`；官方二进制零改动；零 git（板级波次）。
- 报告：`docs/board/reports/board25_wp12c42/wp12c42_board42_report.md`（`c2ef0663…`）。

> 口径：`PARTIAL-by-design` 不是 PASS；`E`/`H`/`NOT-CLOSED` 均按原义保留，
> 不以“PARTIAL 清零”掩盖负结果。

## 3. 四个修复门（Boot #42 硬件 PROVEN）

### 3.1 IT-BR-02 — 内核 compact link 通知对齐（`#141`）

- 补丁 `0001-ros-compact-link-notify.patch`（`603e548e…`，1 行逻辑 + 注释）；
  内核 `#141`、`Image.gz=6b8e4630…`。
- 板级 V1/V2/V5 全部 PASS：桥 `R`（RUNNING）、测试地址无 `I`、connected `DAc`、
  `ping 2/2`；全程只下发一次 `set vlan-filtering=yes`（无 E3）；桥重建后 ifindex
  变化属预期。
- 判据修正：原检查扫描全部地址命中 compat 预置的 `lab 10.0.2.15/24`（interface `*2`，
  重建后带 `I`）；reparse 将判据限定到测试地址 `192.168.181.1/24` 后 PASS（原文保留）。
- 设计/证据：`docs/campaign/campaign/wp12s10_partial_closure_20261204/wp12s10_itbr02_fix_design.md`
  （`f5115906…`）；判别实验 `wp12s10_itbr02_discriminator.md`（`c02cb454…`）；
  根因 `wp12s10_itbr02_vlan_addr_rea.md`（`e2260eb5…`）。

### 3.2 C19 teardown — 后端最后成员端口重放（`en7581_fp=5b900d15…`）

- 补丁 `modules/en7581_fp_work_lag/patches/wp12c19u_bond_del_reprogram.patch`
  （`ccbd0cf3…`，3 hunk / 65 行）：`lag_port_reprogram()` 按冻结核心
  `switch_port_sync_stp()` 同一规则翻译 SSP（stp_state 0 → forwarding 3；仍处于
  bond 且非 active 且有 isolation 组时 → 1）；`bond_add(active=0)` 对每个离开成员
  无条件 `lag_port_reprogram(port)`（含最后成员/组已空），幂等。
- 源码 `en7581_gsw.c=907427d7…` → `en7581_fp.ko=5b900d15…`/1,355,264 B。
- 板级 mode-0 + mode-1 R1/R2 全 PASS：管理掉线 32.1 s 后 **43.0–45.1 s 自行恢复**
  （无任何 +180 s 重初始化）；SSP3/4 `0xffff`（FID1=3）、PCR3/4 `0x00400000`
  （matrix=0x40）、eth3/4 flags `0x1003`、内核 IP/路由在；串口
  `LAG group 0 disabled (member 3 left); remaining member restored`；0 crash。
  Boot #41 的 lan4 不转发缺陷在真硅上闭环。
- 说明：QEMU 夹具的 gate 内嵌后端源码；生产 `.ko` 与 gate 同一源文件构建，未做
  “生产 ko 精确二进制”QEMU 重放（沿用 C19T 方法学，登记为 U-3）。
- 报告/证据：`docs/notes/wp12c19u_bond_del_reprogram_notes.md`（`f146404a…`）。

### 3.3 IT-DHCP-01 — packet_hook RX UDP tap 恢复（`packet_hook=b6f4d15f…`）

- 补丁 `modules/packet_hook/patches/wp12s10_packet_hook_rx_tap.patch`
  （`65e2a256…`，182 行；独立可回退）。修复版源码 `main.c=23aa51b2…` →
  `packet_hook.ko=b6f4d15f…`/1,308,744 B（两处路径同哈希）。
- 根因三处（均为 5.6.3 官方二进制 REA 恢复）：
  1. 包类型注册为 `ETH_P_ALL` 被 6.18 `ptype_head()` 拒绝（官方注册 `ETH_P_IP`）；
  2. 缺厂商 RX UDP tap（NETLINK 27 group 3 投递，DHCP 68/67、MNDP、RoMON 规则）；
  3. `packet_hook_send_raw` 发 L3 且头部 id 字节序错误（官方为 L2 起点 + 原生 id）。
- 板级：server（lan2，192.168.99.1/24）+ client（lan3，物理短接），client
  `status=bound address=192.168.99.150/24`；lease `status=bound`；`/log` 出现
  `assigned …` 与 `got IP address …`；动态地址出现在 lan3 → **PASS**。
  QEMU 侧另有完整 DISCOVER→OFFER→REQUEST→ACK pcap。
- 报告：`docs/campaign/campaign/wp12s10_partial_closure_20261204/wp12s10_dhcp_ipv6_fix.md`
  （`432d17cb…`）。

### 3.4 IT-IPV6-01 — 判据修正（非我栈缺陷）

- 官方语义：RouterOS 自管 connected 路由以 `DAc` 出现（地址以
  `IFA_F_NOPREFIXROUTE` 方式下发，内核不产生 `proto kernel` 前缀路由）。
- 板级 ether3 `fd00:91::1/64` + peer eth4 `fd00:91::2/64`：等待 ≥5 s 后
  `/ipv6 route` 出现 `DAc fd00:91::/64 gateway=ether3`；peer→板 ping6 3/3、
  板→peer `/ping` 3/3。按已接受的修正判据（不再要求 `proto kernel`）**PASS**。
- 原判据来自立即采样竞态与对官方语义的误解；QEMU CHR 基线同证（同会话立即出现
  `DAc fd00:91::/64`）。负结果与更正过程按 R-10 留档。

## 4. 已闭环项（摘要，详见历史报告）

| 项 | 终态 | 证据入口 |
|---|---|---|
| C5 ATU 全表 dump / C6 FDB 删除 | Boot #38 真硅 PASS（C5 26/26；C6 34/34） | `docs/board/reports/board21_wp12c38/` |
| C19 LAG（软件 LAG 官方奇偶） | 用户裁定硬件 LAG 卸载不可用；模式门 + C19R/D-3/C19U 已交付；Boot #40/#41/#42 真硅 | `docs/board/reports/board24_wp12c41/`、`board25_wp12c42/` |
| D-3 `bond_release` 恢复 UP | Boot #41 真硅 CLOSED（mode-0/mode-1 flags `0x1003`） | `docs/notes/wp12c19t_bond_release_align_notes.md` |
| IT-QOS-01 | 前役 CLOSED（Boot #5–#21 战役） | `docs/notes/imq/`、`docs/board/` |
| WireGuard genl（E4）+ WG 路由（F1 nha flag / F2 NHA_SOME_DST） | 已闭环 | `docs/notes/kernel/` |
| xt_misc 23/23 + E3；bridge2 进程归因；VRF 官方对齐；B.4/B.5/B.6/B.7 | 已闭环/登记 | `docs/exemptions/wp12e_baseline_exemptions.md` |
| IT-BR-01（bridge RX burst） | E1 拓扑受限（H）；E2/E3/E5 已采集（见 §6） | `wp12s10_itbr01_rx_burst_rea.md`（`8f840355…`） |

## 5. 7 个真实模块恢复缺口（未来工作项，用户决策待定）

CHR 7.26beta7（`chr-7.26beta7-arm64.img`，内核 5.6.3 #2 SMP 2026-11-19）与 XG 官方
arm64 NPK 同一（`29d3e0c2…`）实测：官方 NPK 确实随包提供
`squashfs-root/lib/modules/5.6.3/misc/mesh.ko`、
`squashfs-root/bndl/ppp/lib/modules/5.6.3/misc/ovpn.ko`、
`squashfs-root/lib/modules/5.6.3/kernel/drivers/net/macsec.ko`、
`squashfs-root/lib/modules/5.6.3/drivers/net/qca_nss_macsec.ko`。
我方 6.18.60 initrd 仅有 5.6.3 vendor 件，无 6.18.60 `mesh.ko`/`ovpn.ko`；
`.config` 中 `# CONFIG_MACSEC is not set`、`# CONFIG_OVPN is not set`。

| Gate | 行为 | 处置 |
|---|---|---|
| `TC-INTERFACE-MACSEC-MONITOR` | `add` 挂起 | genuine module-recovery gap |
| `TC-INTERFACE-MESH` | `add name=…` 静默挂起 | 同上 |
| `TC-INTERFACE-MESH-PORT` | 前置 mesh 阻断 | 同上 |
| `TC-INTERFACE-MESH-TRACEROUTE` | 前置 mesh 阻断 | 同上 |
| `TC-INTERFACE-OVPN-CLIENT` | `add` 静默挂起 | 同上 |
| `TC-INTERFACE-OVPN-CLIENT-IMPORT-OVPN-CONFIGURATION` | 前置 client 阻断 | 同上 |
| `TC-INTERFACE-OVPN-CLIENT-MONITOR` | 前置 client 阻断 | 同上 |

结论：这是**真实的 6.18.60 模块恢复缺口**（mesh/ovpn 移植、`CONFIG_MACSEC` 启用），
不是平台改判；本战役不恢复，登记后续波次。是否投入由用户决定；在模块决策前不排板
重跑。证据：`board25_wp12c42/` 的 `chr_survey.*`、`chr_module_parity.json`。


### 5.1 K1 PPP 生命周期修复（Boot #43，2026-12-04）

- **根因（CONFIRMED）**：官方 ppp 守护进程 `FUN_0006dc38` 的 `ifr_data` 数据区只有
  44 B（`B+0x20..B+0x4b`），其后是保存的 `r4/r5/r6/LR`。我方 6.18.60
  `ppp_generic`（GPL 5.6.3 源树语义）对 `SIOCGPPPSTATS` 复制 76 B
  `struct ppp_stats`，LR 槽被 `vjstat` 的 0 覆盖 → `pop {r4,r5,r6,pc}`
  弹出 PC=0 → SIGSEGV；libumsg 的 `siglongjmp` 放大为 ~900 次/s 常驻环。
  官方 7.26beta7 arm64 NPK `ppp_generic.ko`（`970e0d34…`/44,440 B）在
  `ppp_net_ioctl` 只复制 `0x2c`，CHR 因此干净。
- **修复（S-1）**：`ppp_net_siocdevprivate()` 的 `SIOCGPPPSTATS` 分支
  `copy_to_user(..., sizeof(struct pppstat))`（44 B）；保留 76 B 局部与
  `ppp_get_stats()` 的 76 B 语义（无内核栈越界）。补丁
  `kernel/patches/0002-ros-ppp-siocgpppstats-44b.patch`（`42270065…`），
  豁免条目 `docs/exemptions/wp12c43_ppp_generic_k1_exemption.md`。
- **验证**：QEMU strict canary 恰写 44 B（`SIOCGPPPCSTATS` 仍 80 B）、
  T1/T10/TA `arm64_force_sig_fault`=0（阳性对照 segv=1）、活会话下
  `server remove` 0.87 s、merge gate fail=0；Boot #43 板级 `server remove`
  0.17 s、asff=0、`ppp`/`ppp-worker` S/0 tick、G2 36/36、G6
  `write-sect 0/0` 与 `/export` 0/0。
- **制品**：FIT `13b17800…`/127,519,347 B（kernel/fdt 与 Boot #42 逐字节相同，
  ramdisk 仅两处 ppp 成员变化）；板级 initrd `fc1a9c71…`/110,283,124 B。
- **开放/待证**：G4 官方模块与 GPL 5.6.3 源树在该函数上的差异来源；统计数值
  语义 parity（我方 `dev->tstats` vs 官方 vendor 内部计数）。

### 5.2 mesh / ovpn / macsec 恢复与 Boot #50 板级判定（2026-12-06）

三个模块已按 S-7 流水线恢复/启用并在 Boot #50 完成板级验收：

- **mesh.ko**（`f12cb6d77b031159719c316db7a661ae95a527717f913dc310657d69a5f861b4`/320,992 B，depends packet_hook）：官方 daemon 双实例 A/B 跨 lan2↔lan3 短接真实 L2 数据面 **PASS**（DHCP client b50ma 经 mesh A→短接→mesh B 从 b50ds 获得 192.168.111.110/24；stats/FDB 增长）；0x9aaa 内核封装 50/50 探针 **PASS**（对端 eth4 RX +54 帧/12 s vs 控制 8 帧/46 s）；0x89f1 local-seqnum 后端未实现 → **E/待证**（无日志、不影响数据面）。
- **ovpn.ko**（`e59b61cf3e29d11a9bd20cd7d9b2dd846b85a302cb5c27da6166a9b094aeb141`/511,408 B）：板上 selftest `RESULT PASS`（/dev/ovpn ADD、P_DATA_V2 TX、构造 RX 计数、控制帧、DEL）；官方 `/interface ovpn-client` active add 在 RouterOS 配置动作层稳定超时（`action timed out (/interface/ovpn-client/add; line 1)`），无 ppp/netdev/UDP 活动 → **E**；peer OpenVPN 2.4.7 服务端与证书交付/导入（ca T、client KT）**PASS**。
- **macsec.ko**（`a985c919bcc5280a61f370a0913d2b72d4b836423618387d77fd13e7fc5943dd`/454,456 B）：内核 SecY genl `prove` **PASS**（A2B 0x88E5×22/明文 magic 0、0x88B5×20；B2A 25/0/20/1；计数双向 +24/+24）；官方 dot1x↔peer `macsec_qca` MKA **E**（peer QCA SecY `macsec[0] doesn't exist`，板卡 status=negotiating）。

门禁与证据：`docs/board/reports/board32_wp12c50/`；台账 batch `WP12S11R10`（+13 行 → `139d74e4…`）。

### 5.3 Boot #51 三合一板级终验（2026-12-06）

生产 FIT `e9b97f20…`/126,866,183 B（kernel `#147`、initrd `b6c836f2…`/109,750,828 B、`/init` `a61e2478…`）从 0x87000000 装载成功（banner #147）。G1 **84/84**、G2 **37/37**；rootfs 可用 **15992 KiB**、0 ENOSPC、`/ipv6`/cfg-store 正常。

- **macsec（PASS）**：hostap 标准 MKA ↔ RouterOS dot1x 首次线上互通——`open-encrypted`、`aes-gcm-128`、key-server yes，双向 ping 5/5，板计数 tx-sc-encrypted 20→44/rx-sc-ok 7→19，peer SecY tx_enc 7→19/rx_ok 28→48、rx_invalid=0。仪器修正：staged `peer_mka_up.sh` 的 wpa_supplicant `-f` 缺陷（新 sha `767a7a73…`）。
- **ovpn（官方 add/控制面 PASS，数据面 E）**：Boot #50 的 compat 修复板级达成（CBC/GCM add ~0.2 s、client/ppp/refcount/node、TLS 1.3/PUSH connected、192.168.98.2）；真实密文数据面双向失败（板 `decrypt error -74 (EBADMSG)`；peer `bad packet ID`/`unknown IP version`；双向 ping 0/5、隧道 fetch 超时；CBC/GCM 同型）→ ovpn.ko 数据通道真实缺陷，待模块波次 REA 修复。
- **mesh/回归（PASS）**：mesh daemon A/B、DHCP 真实 L2 （192.168.111.110 bound）、stats/FDB 增长、0x9aaa 50/50 + peer eth4 burst 额外 47.9 帧；桥回归 IT-BR-02 V/B-01/IF-07/SW-11 **65/65**、B-02 **22/22**。

门禁与证据：`docs/board/reports/board33_wp12c51/`；台账 batch `WP12S11R12`（+10 行，1475 行，`f2b6963300da…`）。

## 6. 未闭环 / 开放项（2026-12-04 终态）

| 项 | 状态 | 说明 |
|---|---|---|
| PPPoE 生命周期家族（`XG040G-PPP-LIFECYCLE-001`） | **CLOSED（K1，Boot #43）** | 根因 CONFIRMED：6.18.60 `ppp_generic` 对 `SIOCGPPPSTATS` 复制 76 B `struct ppp_stats`，写穿官方 ppp 守护进程 44 B `ifr_data`（覆盖保存的 r4/r5/r6/LR → `pop` PC=0）；官方 5.6.3 只复制 44 B。K1 改为 `sizeof(struct pppstat)`；QEMU T1/T10/TA asff=0、canary 44 B、server remove 0.87 s；Boot #43 板级 server remove 0.17 s、asff=0、client/server monitor 与 active print 全响应；台账 4 行 BOOT43 全 PASS。证据 `docs/notes/ppp/wp12s10_ppp_got_trigger.md`、`wp12s10_ppp_lifecycle_wedge_rea.md`、`docs/board/reports/board26_wp12c43/` |
| SCEP RA renew（`TC-CERTIFICATE-SCEP-SERVER-RA-RENEW`） | **NOT-CLOSED** | 命令行为异常，原因待证；其余 SCEP 子项 PASS |
| OVPN server export（`TC-INTERFACE-OVPN-SERVER-SERVER-EXPORT-CLIENT-CONFIGURATION`） | **E** | 多组语法探测返回 `ovpn server name is required`；未获得可执行路径 |
| IT-BR-01（bridge RX burst） | **NOT-CLOSED（(c) 扩展，Boot #46）** | 短接在位下 E1 以 GSW 包路径执行（板从 lan3 注入单播到 br MAC → lan2 ingress → CPU punt，1 + 3 帧）：wire ingress 100%，CPU punt **间歇**（四轮 0/30 帧；后三轮 17/17 帧），失败帧无其他 netdev 承接（交换机内丢弃/滞留），ATU 无 br MAC 于 GSW 端口，MFC 0x44、PCR2 0x40、VTU 无 VID1。短接拓扑**不是**确定性根因；缺陷指向交换机/bridge CPU-punt 状态/竞态。下一步：交换机侧只读追踪、N=50 统计复测、洁净拓扑 peer-on-lan2 复核（详见 `docs/board/reports/board28_wp12c46/` §3） |
| SSH/TELNET 凭据交互（`TC-SYSTEM-SSH`/`SSH-EXEC`/`TELNET`） | **E** | 涉及凭据交互，按 PON R10 不把凭据写入证据/仓库；板级环境无法闭环 |
| ACME / 备份恢复（`TC-CERTIFICATE-ENABLE-SSL-CERTIFICATE`、`TC-SYSTEM-BACKUP-LOAD`） | **E** | 无 ACME 服务；备份恢复校验不可执行（命令行为本身 PASS-LOAD-REBOOT） |
| 模块缺口 7 行（mesh/ovpn/macsec） | **已恢复；Boot #51 三合一终验** | mesh 真实 L2/0x9aaa PASS、0x89f1 E；macsec 官方 MKA 互通 **PASS**（hostap↔dot1x 首次）；ovpn 官方 add/控制面 **PASS**、真实密文数据面 **E**（EBADMSG，待修）。见 §5.3 与 `docs/board/reports/board33_wp12c51/` |
| 后端硬挂确切机制（唯一正例 Boot #39-2） | **CLOSED（待证）** | 用户 2026-12-04 决定关闭调查；SysRq 双通道已证 |
| T9 trunk 块功能探针（H-A/H-B） | **不可执行** | 官方/冻结配置关闭 SA 学习，无 write-effective 证据 |
| T8 调试内核（NMI/lockdep） | **推迟** | `PERF_EVENTS` 配置增量 ABI 不兼容；需重建 roscompat + 18 模块；`-dbg` FIT DO-NOT-BOOT |
| Airoha EN7581 厂商文档 | **待获取** | 未公开寄存器/trunking 结论只能标假设/待证 |
| 构建逐字节可复现 | **有条件** | 同工具链/配置/路径；哈希为实验基线 |
| QEMU DTB fixture 源 | **假设/待证** | `.dts` 源未保存 |
| 旧 `XG040G-PPP-LIFECYCLE-001` 内核杠杆 | **已由 K1 取代** | 机制不是 stop 链，而是 `SIOCGPPPSTATS` 76 B 栈覆写；K1 以官方二进制 44 B 语义修复（见 §5.1）。P-42 的 fd/close 结果面事实保留，不再作为开放根因 |

## 7. 状态口径

- **PROVEN**：真机实测通过；
- **IMPLEMENTED**：已实现且 QEMU 通过、待真机；
- **CLOSED / 裁定**：用户已裁定交付口径（C19 = 软件 LAG 官方奇偶）；
- **GAP/BLOCKED**：缺口/官方用户态门控/模块缺口；
- **E / H / NOT-CLOSED / PARTIAL-by-design**：按台账原义保留，不得表述为 PASS；
- **假设/待证**：证据不足，不得对外表述为已验证。

最终能力矩阵见 `docs/SWITCH_OFFLOAD_CAPABILITY_MATRIX.md`（2026-12-04 最终，
`a58abb4e…`）。本文件与 `docs/board/BOARD_BOOT_LEDGER.md`（`d5807fba…`）冲突时，
以本文件 + 最新 Boot 记录为准；历史报告保留原样以维持审计链。

## 8. S-11 官方 CLI 全面验收（Boot #44/#45，2026-12-05）

- **范围与判据**：按 `docs/notes/acceptance/wp12s11_acceptance_plan.md`
  （sha256 `9371d9ab…`，499 行）执行 Cat-A 96 项 + PRE-01/02/03；官方 CLI
  为验收仪器，Linux/debugfs 仅观察；RAM-only；负结果原样保留。
- **结果**：PASS 82、E 8、DIFF-V 3、NOT-CLOSED 3、FAIL 0。
  - E（8）：IF-06/IF-07/SW-02/SW-03/SW-08/SW-11（lan2/lan3 无电缆，D-04）、
    IP6-04（DHCPv6 客户端未 bound，配置级 PASS）、TOOL-03（`/tool profile`
    could not start）。**Boot #46 短接闭环后：前六项已全部关闭；IP6-04 已按
    F4 REA 板级重跑 PASS（见 §9）**。
  - DIFF-V（3）：SW-05（无 aging-time 属性）、RT-04（`/routing filter`
    无对象表）、TOOL-07（无 bandwidth-test server 模式）。
  - NOT-CLOSED（3）：SW-12（storm-rate 为 `bad parameter`，与位图模型
    `storm rate not supported` 不符）、SW-13（40 个 DiFF-V 探针实为
    20 absent / 17 empty / 3 accessible）、TOOL-06（inject-pcap 先提示
    interface/file，未进入 device-mode 判定）。
- **现场确认**：`/ip vrf` 成功 → **C-09 关闭**；RSTP 首次板级验收
  （inactive↔disabled）；mirror CFC EN/monitor 正确、PCR RX_MIR 仅 0x89F5
  路径（Boot #35 parity）；C19 软件 LAG 串口 enabled ports 3+4 → released、
  管理自愈 45.1 s；DHCP client/server、IPv6、firewall、VLAN、fetch、PPPoE、
  队列整形均在 ether3↔OpenWrt 实测通过。
- **稳定性观察**：Boot #44 最终清理的快速连续 CLI 命令触发官方 console
  进程一次崩溃/重连（用户态，内核 0 crash），Boot #45 干净复核 0/0。
- **台账/仓库**：`results.jsonl` `7bdb95de…` → `c72c351f…`（+164 行）；
  仓库报告 `docs/board/reports/board27_wp12c44/`；计划
  `docs/notes/acceptance/`；Boot #44/#45 已入
  `docs/board/BOARD_BOOT_LEDGER.md`。

## 9. 短接线闭环战役（Boot #46，2026-12-05）

- **拓扑**：用户 2026-12-05 恢复 lan2↔lan3 短接（两口 link-ok）；ether3(2.5G/GDM4)↔OpenWrt peer `192.168.70.2`；lan4 管理；OOB 经 peer→板 2222 `OOB_ARMED`；pon1 浮空。镜像与 Boot #43/#44 相同（`13b17800…`/#141）。
- **六个 E 项（全部关闭）**：
  - IF-06 **PASS**：`02:dd:57:38:c6:11` → ATU `vid=1 port_mask=0x04 aging=255 static=1`，两轮 count +1/回退一致。
  - IF-07 **PASS（计划命令修正）**：S-11 计划缺 `bridge=`（官方 CLI `Script Error: action cancelled`）；修正 `bridge=s11mdb` 后 mdb print 列出、ATU `01:00:5e:01:01:01 vid=1 port_mask=0x04 static=1`。
  - SW-02 **PASS（判据修正）**：#141 `gsw_port_matrix` 排除成员自身位（上游 `mt7530_update_port_member`），单成员 PCR2 matrix 正确值 0x40（计划 0x44 为 #136 旧值）；成员关系由 MFC 0x44 + iso group1 bit2 证明，teardown 回 MFC/PCR 0x40、iso 清。
  - SW-03 **PASS（判据修正 + 无 wedge）**：down → PMCR link settings 清（`0x0005e30b`→`0x00058300`）、PSC SA_DIS=1、matrix 0x40；up → 链路/PMCR 恢复、SA_DIS 清、MFC 0x44/iso bit2 重放；**无 post-enable burst**，0 watchdog/crash。
  - SW-08 **PASS**：48 个具名 MIB 计数器、tx unicast +30、静默 10 s 增量 0。
  - SW-11 **PASS**：删除 mdb 后软件表即消、ATU 条目 0–10 s 全部不存在。
- **IT-BR-01 E1（NOT-CLOSED，(c) 扩展）**：短接 GSW 路径注入（板 lan3→短接→lan2 ingress→CPU punt，1+3 帧）。wire ingress 100%；CPU punt 间歇（四轮 0/30 帧；后三轮 17/17 帧）；失败帧无其他 netdev 承接（交换机内丢弃/滞留）；ATU 无 br MAC 于 GSW 端口；MFC 0x44、PCR2 0x40、VTU 无 VID1。短接非确定性根因，缺陷指向交换机/bridge CPU-punt 状态/竞态。下一步：交换机侧只读追踪（ATU/CPU tag/QDMA）、N=50 统计复测、洁净拓扑 peer-on-lan2 复核。
- **重接线可升级项**：B-01 **PASS**（广播双向：ingress br0/eth2 +89，egress lan3 wire +10）；B-05 **PASS**（MIB rx +30、静默 0）；SW-07 **PASS（官方 CLI parity）**：CFC target 编程正确（target lan3 mon=3 / lan4 mon=4，清除回 0x40），但 per-port RX_MIR 源位不被官方 CLI store 路径设置（Boot #35/#44 parity），**帧级镜像不可经官方 CLI 观测**；B-02 **FAIL**：tagged 数据面通过（lan2 wire 22→br0 19），但 `frame-types=admit-only-untagged` 未拦截 tagged 帧（br0 +10）、VTU100 缺失——bridge2 快路径保真度缺口（`wp12s10_itbr01_rx_burst_rea.md §4.11 f6`）。
- **IP6-04（F4 REA 后板级重跑）PASS**：`request=address` + peer dnsmasq DHCPv6（配置文件/no-nohup）+ **ip6tables 546/547**（peer eth4 属 WAN zone，Boot #44 的 `iptables` 规则是 IPv4 不生效）→ `status=bound`、动态 `fd00:91::13e/128`、DAc、peer 日志 `iaaddr … status success`。Boot #44 的 E 确认为脚本/对端防火墙缺陷。
- **终态**：Boot #46 主轮 write-sect 0/0、串口 417,155 B（`d2935980…`）0 Oops/panic/BUG/watchdog、断电 ≥32 s；Boot #46c 净启动复核 `/export` 对基线 **0/0**、write-sect 0/0、串口 67,883 B（`3dc9bc70…`）0 crash、板卡 **OFF**、relay `c110`、锁 FREE。
- **台账/仓库**：canonical `results.jsonl` `9f83d44f45d1e61d…`（1,409 行）→ `5eab6aa67b70889144034369cab11b90a26bc92c7ddb293eba892f8a4d9a3505`（1,424 行；+15 行，batch `WP12S11R2`；含 IF-07/SW-11/SW-02 首跑 FAIL 与修正 PASS 的完整 append-only 记录）；REA 波次 3 行（`WP12S11R2-REA`）已从 repo 副本补入 canonical 并验证前缀 `c72c351f…`。报告 `docs/board/reports/board28_wp12c46/`；`SHA256SUMS.board46` 583 文件自校验 0 fail。

## 10. B-02 修复板级闭环 + IT-BR-01 竞态统计（Boot #47，2026-12-05）

- **基线（当前）**：FIT `xg-md-fwdfast-p0-wp12s11r4-b02.itb` =
  `6a61f872b7f468a6d5c71d206c4ee1655e626f6a37e8c7d8384d94d1bae818db`
  / 127,523,887 B；kernel `#142` = `44b7a414…`/17,210,099 B（唯一增量 =
  bridge2 16 位哨兵补丁 `kernel/patches/0003-…`）；fdt `61c47d1d…`；
  ramdisk `64961af3…`/110,287,708 B（`ros/en7581_fp.ko` `9b87d899…`/
  1,359,848 B）；`Module.symvers` 不变 `8d6da9db…`。
- **预步骤**：canonical `en7581_fp_work_lag` 合并 B-02 补丁（`en7581_gsw.c`
  907427d7→0b19e2cf）；两树 20 个源文件清单一致；原位/路径映射 clean
  重建均复现 `9b87d899…`（`docs/notes/wp12s11r4_canonical_tree_
  consolidation.md`）。
- **门禁**：G0 27/27、G1 69/69（首跑未注入凭据 1 FAIL，`rosenv.sh` 重跑
  PASS）、G2 官方奇偶 36/36；回归 B-01/IF-07/SW-11/IT-BR-02 V 序列全 PASS。
- **B-02（PASS）**：H 端口 `admit-only-untagged` tagged br0 **+0**（线缆
  MIB +10）/untagged +16；`admit-all` tagged/untagged +10；PVC `ACC_FRM`
  0x2210 = `0x810001c0/0x810001c2/0x810001c1`；VTU100 缺失为官方 F5
  语义（子用例 (b) 判据修正，非缺陷）；G3 哨兵板级 A/B（`0xffff` 软件
  生效 / `0` 让路）PASS。
- **IT-BR-01**：staged harness 的板内小数 `sleep` 缺陷已修复（`543b3fac…`
  → `ab3144ce…`）；Boot #47 主轮在 harness 终止后发生板卡硬复位（无崩溃
  签名，U-Boot UBI 启动失败；串口证据 `46355a9e…`）；Boot #47b 冷启动后
  重跑 `--n 50 --atu-n 5`：churn 200/200 + steady 200/200 = 400/400（本 boot 未复现）。按 S-10 未复现即记录为证据，IT-BR-01 仍
  **NOT-CLOSED**（触发条件/失败瞬间机制待证）。
- **G6**：/export 0/0（Boot #47c 复核）、write-sect 0/0、断电 hold 32.0s、板卡 OFF、串口 297,331 B（`b6d0d2a8…`）/#47c 74,639 B（`4ab6c6bf…`）0 crash、锁 FREE。
- **台账**：`5eab6aa67b70…`（1424 行）→ `9804500ea743…`（1432 行），+8 行，batch `WP12S11R4`；append-only；仓库副本
  `docs/campaign/ledger/results.jsonl`。
- **报告/证据**：`docs/board/reports/board29_wp12c47/`；
  `docs/campaign/bridge2_fidelity/`、`docs/campaign/punt_race/`；
  `docs/exemptions/wp12s11r3_bridge2_frametypes_s1.md`、
  `docs/exemptions/wp12s11r4_b02_module_sentinel_s1.md`。

## 11. items-2/3/4 终局闭环（Boot #48，2026-12-05）

- **基线（当前）**：生产 FIT `xg-md-fwdfast-p0-wp12s11r5-fpba.itb` =
  `6cd30b70f2e40f207a7e7c4e2e6d5aa7f1296cb8712bee99edbca2b5fec85c70`
  / 127,523,887 B；kernel `#142` `44b7a414…`/17,210,099 B（与 Boot #47
  逐字节一致，未重建）；fdt `61c47d1d…`；ramdisk `7b90f779…`
  /110,287,708 B（唯一差异 = 两处 packet_hook `b6f4d15f…`→
  `315586dcec…`/1,308,744 B）；`en7581_fp` `9b87d899…`/1,359,848 B；
  `switch` `678f0e0d…`；`bonding` `f684d450…`；`ppp_generic`
  `6f9851ac…`；`Module.symvers` `8d6da9db…`。树内 `.version=144`
  为诊断后状态，生产身份仍为 #142 artifact（本波未重建内核）。
- **Item-3（fp_bridge_active 修复上板）**：S-1 条目
  `S1-WP12S11R5-FPBA-01`（`EXPORT_SYMBOL_GPL(log_message)`，补丁
  `8bb7c7fa…`）。G1b `dmesg` **0** 条 `failing symbol_get`；桥 `fb-test`
  （lan2）后 `fp_bridge_active`=**1**；无 ETH_P_ALL tap 下 64 B×6 帧 →
  `fp_bridge_counter [6,636,0,0]`（每帧 106 B）；G2 官方奇偶 36/36；
  回归 B-01/IF-07/SW-11/IT-BR-02 V 20/20 + parity C1/C2/C5 13/13 +
  C19 有界（管理 lan4 drop 32.1 s/back 43.2 s；后端
  `LAG group 0 enabled: ports 3+4`/`disabled (member 3 left)`）。
- **Item-2（IT-BR-01 CPU-punt 竞态追猎）**：
  - phase 1（生产 FIT）：按 Boot #46 记录重建前奏（six 首跑复现 5 项
    已登记配置/判据缺陷 → 修正 pass 0 fail；SW-03 #141/#142 语义；
    无 wedge），随后 E1 式 4 新桥×(1 预热+3 突发)=**16/16 交付**；
    plain churn N=50=**200/200**（Wilson [0.9812,1.0]；首失败 None；
    noisy=0；ATU 稳定）。
  - phase 2（诊断 FIT `216acc09…`，cpu_mib `eee3c881…` 由当前
    canonical 源重建）：诊断 G1 21/21；正向标定 valid
    （背景 2.75 pps，30 帧 est_injected=32.5）；前奏+E1 **16/16**；
    板内清洁窗口探针 **50/50**（45 帧 cpu/e2rx/fp 各 +1，5 帧背景
    突发 +16/+9；5 s 背景仅 1 包）；仪器版 churn N=30=**120/120**
    （Wilson [0.969,1.0]）、steady N=20=**80/80**（Wilson [0.9542,1.0]）。
  - 判定：两相合计 **482 帧**（E1 32 + churn 320 + steady 80 +
    板内探针 50）全部交付，**未复现** Boot #46 的 0/30；按 S-10 记录为
    narrowing evidence，**IT-BR-01 维持 NOT-CLOSED**。历史对比注意：
    Boot #46 的失败发生在旧 packet_hook
    `b6f4d15f`（br2 快路径未解析）上，本 boot 的修复后 `315586dc`
    使 `fp_bridge_counter` 逐帧 +1，数据面路径已变化。
  - 仪器限制（诚实登记）：CPU 端口 MIB 计入 lan4 管理链上送 CPU 的
    流量，SSH/dbgsh 驱动的逐帧窗口约 48 包/帧，不能用于 H3/交换机
    punt 判别；板内清洁窗口探针已验证可用，复现态下可直接取 hop。
- **Item-4**：`WP12S11R5-B-02-B-VTU`（PASS，官方 parity 判据修正）
  逐字取自 `wp12s11r5_vtu_semantics_recheck.md` §6；台账
  `9804500e…`（1,432 行）→ `4c6cb174…`（1,441 行，+9 行，batch
  `WP12S11R5`，append-only）。
- **G6**：初清 `/export` 2 增 1 删（cleanup 自身速率行 + lab 默认路由
  缺失，Boot #46 同型）→ 生产 FIT **验证 boot 14/14**：`/export` 0/0、
  write-sect 0/0、无残留、dmesg/串口 0 crash、0 `symbol_get`；断电
  hold 32 s、relay `c110…`、ping 100% loss、板卡 OFF、锁 FREE；串口
  生产 399,372 B/`3f937b4c…`、诊断 311,069 B/`18a674ce…`、验证
  76,448 B/`76380150…`（均 0 crash）。
- **报告/证据**：`docs/board/reports/board30_wp12c48/`；
  `docs/campaign/bridge2_fidelity/wp12s11r5_fp_bridge_active_fix.md`、
  `wp12s11r5_vtu_semantics_recheck.md`；
  `docs/exemptions/wp12s11r5_fpba_gpl_export_s1.md`；
  `modules/packet_hook/wp12s11r5_log_message_gpl_export.patch` +
  `modules/packet_hook/log.c`（`d846badb…`）；台账副本
  `docs/campaign/ledger/results.jsonl`。

## 12. bridge2 模块化上板（Boot #49，2026-12-05）

- **目标**：把标准桥从 6.18 内建（`CONFIG_BRIDGE=n`）退出，按官方 RouterOS 5.6.3 结构以独立 `bridge2.ko` 装载，并在真机上完成桥行为回归。
- **生产镜像**：FIT `b4729890bdc0ff38ec7029bddcf9b5723e493248b47fb1af6eba762438c554f2`/133,886,483 B（kernel `#146` `b73a1054b89991d2`/17,088,750 B；fdt `83ba0217…`/24,293 B；ramdisk `c3d878e301293eb7`/116,771,640 B）；ramdisk 内 `bridge2.ko` `1937f1866a72da31bea012890a0eedaaafa2270d958717803a369b11ec5b6027`/3,241,824 B 位于 `/ros/bridge2.ko` 与 `/ros/lib/modules/6.18.60/net/bridge/bridge2.ko`。
- **装载证明**：有效内核命令行 `ros.insmod=` 为 packet_hook→phy_helper→switch→**bridge2**→air_en8811h→en7581_fp→…；`/proc/modules`（新→旧）`en7581_fp`→`air_en8811h`→`bridge2`→`switch`→`packet_hook`；`compat: insmod /bridge2.ko` 串口可见；dmesg 0 `Unknown symbol`/`exported twice`/`disagrees`/`failing symbol_get`；`fp_bridge_active` 在建桥后 = 1。
- **门禁**：G1 **83/83**（含 verdict；banner `#146`；bridge2 `1937f186…` 两处且位于 switch 之后；dmesg 0 `Unknown symbol`/`exported twice`/`failing symbol_get`；宿主 `Module.symvers` `00124fcf…`）；G2 官方奇偶 **36/36**；B-02 frame-types 矩阵 **22/22**（PVC ACC_FRM 0x2210 三态）；哨兵 A/B **8/8**；回归 B-01/IF-07/SW-11/IT-BR-02 V **65/65**；C1/C2/C5 有界 parity；fp_bridge_counter=[12, 1272, 0, 0]；PPP/monitor 秒级响应；C19 有界 mode-0 silent + mode-1×2 PASS。
- **G6**：验证 boot 14/14，`/export` 对 Boot #28 基线 0/0、write-sect 0/0、无测试残留、dmesg/串口 0 crash；断电 hold 32 s、relay `c110…`、板卡 OFF、锁 FREE；串口生产 365599 B/`6c74cfac…`、验证 79642 B/`26b55c5c…`。
- **台账**：+11 行，batch `WP12S11R7`，`4c6cb1746da6…`（1441 行）→ `8880507b9e40…`（1452 行），append-only。
- **异常（诚实登记）**：① staged FIT 在 Boot #48 的 `tftpboot 0x88000000` 下因 FIT 尾部（0x8FFAF212）越过 fdt 装载地址 0x8fc00000 报 `Error: fdt overwritten`（首次尝试串口已保留）；以**同一 FIT** 改从 0x87000000 装载（`wp12y_boot49.pl` boot-time 参数，未重建任何产物）后正常启动，`tftp_bytes=133886483`。后续 FIT 应在 ITS/驱动中固定此装载地址。② G1 首跑因非登录 shell 未加载 `ROS_*` 凭据且驱动事件日志未同步，4 项FAIL（cli_login_ok/ev_*）；补齐环境与日志后 83/83（首跑保留）。③ 宿主树 `ppp_generic.ko` 被 #146 构建刷新为 `171d10c5…`，交付 ramdisk 成员仍为 `6f9851ac…`（以 ramdisk 成员为准）。
- **报告/证据**：`docs/board/reports/board31_wp12c49/`；`docs/campaign/bridge2_fidelity/wp12s11r7_bridge2_moduleization.md` + `wp12s11r7_evidence/`；模块源码 `modules/bridge2/`；配置补丁 `kernel/patches/0004-kconfig-bridge2-module-deps.patch`。
