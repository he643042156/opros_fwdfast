# wp12c42 板级报告 — Boot #42 总攻战役（#141 + C19 + DHCP + IT-BR + 58 行）

- 日期：2026-12-04（服务器 ax3lab，CST）
- 角色：板级单飞波次 agent；本报告即 S-3 验收记录。
- 内核：`6.18.60 #141`（`Image.gz 6b8e4630…`）；官方 RouterOS 7.26beta7 用户态。
- 纪律：RAM-only、`write-sect 0/0`、零 git、官方二进制零改动、REA/证据优先。

## 0. 结论速览

| 项 | 结果 |
|---|---|
| FIT | `xg-md-fwdfast-p0-wp12c42-mem.itb` `96ea3aa1…` / 127,519,283 B；成员证明 A/B 一致 |
| 预板 S-5 合并 QEMU | merge gate `PASS`；teardown mode-1 `PASS`；mode-0 `PASS`；DHCP/IT-BR-02/流量 hub `PASS` |
| CHR 模块平价 | 官方 7.26beta7 NPK 随包提供 5.6.3 mesh/ovpn/macsec → 7 行为**真实 6.18.60 模块恢复缺口**，非 b1 平台改判 |
| G0/G1/G2 | preflight 25 项 0 FAIL；G1 64 项 0 FAIL；G2 36 项 0 FAIL |
| 修复门 | IT-BR-02 V1/V2/V5 PASS；C19 teardown（mode-1×2 + mode-0）PASS；IT-DHCP-01 PASS；IT-IPV6-01 PASS（修正判据） |
| B42 批次 | 见 §5；所有行均有 PASS/E/H/NOT-CLOSED 处置 |
| IT-BR-01 | **H**：E1 拓扑改线不可远程执行；E2/E3/E5 现有拓扑证据已采集 |
| 清理/终态 | `write-sect 0/0`、`/export` 对基线 0/0、板卡 OFF、锁释放 |

## 1. 镜像与成员证明

```
itb_sha=96ea3aa1bc6806151d8e960127020ac203f46e3cff46354cc1f1a3c73e202e3d
itb_size=127519283
initrd_sha=d33ff97e11e386e96fd76e92b4af570bec7a49ae84fa80e2eae93a268da4ab90
initrd_size=110283060
kernel_member=6b8e4630bafb55866d84892e691b968b6c369879eb8eee0c320da38231cae007
fdt_member=61c47d1d795671114a56c814cfc4c75f46567ffdaf395da9b7b7a4232caa60e2
ramdisk_member=d33ff97e11e386e96fd76e92b4af570bec7a49ae84fa80e2eae93a268da4ab90
```

initrd 成员级差异（相对 Boot #41 `4df645fe…`）：

```
members_old=1567 members_new=1567
added=[] removed=[]
CHANGED ros/en7581_fp.ko size 1354936 -> 1355264 sha 2b03144e305af68ebfc10df7450149b02c4987ae3dd0c99296a1f67288d797e7 -> 5b900d15a6c4d38b86903bd75bb66cc7370cf257115282e17c1b758dcb813ce0
CHANGED ros/lib/modules/6.18.60/drivers/net/packet_hook.ko size 1293808 -> 1308744 sha 85c8a815610c847da875242d92a57591f5d8fa63f97e5cd59b75d9ef01b5e804 -> b6f4d15f812e7e6af33368b5f411f5c8224d2a6543be13d41243859763035a76
CHANGED ros/packet_hook.ko size 1293808 -> 1308744 sha 85c8a815610c847da875242d92a57591f5d8fa63f97e5cd59b75d9ef01b5e804 -> b6f4d15f812e7e6af33368b5f411f5c8224d2a6543be13d41243859763035a76
```

FIT sha256 `96ea3aa1bc6806151d8e960127020ac203f46e3cff46354cc1f1a3c73e202e3d`，kernel/fdt/ramdisk 成员 A0=B0=`6b8e4630…`、A1=B1=`61c47d1d…`、A2=B2=`d33ff97e…`；`mkimage -l` 与 `dumpimage -l` 逐字节相同。已放置 `/srv/tftp/xg-md/`。

## 2. 预板 S-5 合并 QEMU（四项变更首次同镜像）

环境：kernel #141 + en7581_fp `5b900d15…` + packet_hook `b6f4d15f…`（两处） + bonding `f684d450…` + switch `678f0e0d…`；gate/keep initrd 由 c19u 夹具单成员替换构建。

| 运行 | 结果 | 检查数 | 关键判据 |
|---|---|---:|---|
| merge gate | PASS | 12 | C19 42/0、C1 47/0、C2 11/0、C3 12/0、C4 11/0、C5 9/0、P4 23/0、Q1 34/0、M* 0 FAIL |
| teardown mode-1 | PASS | 23 | LAG enabled/disabled；释放后 SSP3/4=0xffff、PCR matrix=0x40、flags 0x1003 |
| mode-0 回归 | PASS | 22 | 后端模式门静默；释放后同寄存器/flags |
| DHCP + IT-BR-02 + IPv6 hub | PASS | 62 | lease bound；V1/V2/V5+5×V2 自愈无 E3；DAc+双向 ping6 |

> 合并 gate 运行中发现并修正了三个 QEMU 夹具问题（逐命令 SSH 触发 sshd 限速、桥重建后未轮询、IT-RT-01 网关环境），最终以 ControlMaster 与轮询复跑 PASS。

## 3. CHR 模块平价预检（7 行）

CHR 7.26beta7（`chr-7.26beta7-arm64.img c814fa30…`）实测：MikroTik 7.26beta7、build 2026-11-19 12:13:35、package routeros 13.3MiB；其 NPK 与 XG 官方 arm64 NPK `29d3e0c2…` 同一。NPK squashfs 列表：

- `squashfs-root/lib/modules/5.6.3/misc/mesh.ko`
- `squashfs-root/bndl/ppp/lib/modules/5.6.3/misc/ovpn.ko`
- `squashfs-root/lib/modules/5.6.3/kernel/drivers/net/macsec.ko`
- `squashfs-root/lib/modules/5.6.3/drivers/net/qca_nss_macsec.ko`

| Gate | 判定 | 处置 |
|---|---|---|
| TC-INTERFACE-MACSEC-MONITOR | official-present | genuine module-recovery gap (future wave) |
| TC-INTERFACE-MESH | official-present | genuine module-recovery gap (future wave) |
| TC-INTERFACE-MESH-PORT | official-present | genuine module-recovery gap (future wave) |
| TC-INTERFACE-MESH-TRACEROUTE | official-present | genuine module-recovery gap (future wave) |
| TC-INTERFACE-OVPN-CLIENT | official-present | genuine module-recovery gap (future wave) |
| TC-INTERFACE-OVPN-CLIENT-IMPORT-OVPN-CONFIGURATION | official-present | genuine module-recovery gap (future wave) |
| TC-INTERFACE-OVPN-CLIENT-MONITOR | official-present | genuine module-recovery gap (future wave) |

结论：官方**确实随包提供** mesh/ovpn/macsec 的 5.6.3 模块；7 行是真实的 6.18.60 模块恢复缺口（mesh/ovpn 移植、CONFIG_MACSEC 启用），本战役不恢复，登记后续波次。

## 4. 板级 G0/G1/G2

- G0 preflight：25 项 0 FAIL（锁、断电、relay c1/off、FIT/initrd/模块哈希、合并 QEMU 前置、无并发 boot driver、基线 export）。
- G1：64 项 0 FAIL；banner `#141`；en7581_fp `5b900d15…`/1,355,264；packet_hook `b6f4d15f…`/1,308,744（两处）；bonding `f684d450…`/1,280,216；switch `678f0e0d…`/549,336；8 参数正确；`LAG ready`；`.mem 5a566ab8…`；write-sect 0/0；dmesg 0 crash（既有 packet_hook WARN 除外）。
- G2：36 项 0 FAIL；官方 parity 36 项、ATU/ioctl、`/export` 对 Boot #28 基线 0/0、0 crash。
- 本战役共 **4 次启动**（主轮、recheck、fixup、fixup2），全部使用同一 FIT；每次上电前断电 ≥32 s、G0 前置校验、RAM-only、`write-sect 0/0`。

## 5. 修复门（板级）

### 5.1 IT-BR-02（#141 compact link 通知）

| 变体 | 桥 R | 测试地址有效（无 I） | DAc | ping 2/2 | E3 | 判定 |
|---|---|---|---|---|---|---|
| V1 | True | True | True | True | 无 | PASS |
| V2 | True | True | True | True | 无 | PASS |
| V5 | True | True | True | True | 无 | PASS |

板级 V1/V2/V5 全部自愈（桥 RUNNING、地址无 `I`、connected `DAc`、ping 2/2），全程只下发一次 `set vlan-filtering=yes`（无 E3）；桥值变化重建后 ifindex 变化属预期。

### 5.2 C19 teardown（en7581_fp `5b900d15…`）

| 轮次 | 模式 | 管理掉线 | 无协助恢复 | SSP3/4 FID1 | PCR3/4 matrix | LAG | 判定 |
|---|---|---|---|---|---|---|---|
| mode-0 | balance-rr | 32.1 s | 45.1 s | 0xffff / 0xffff | 0x400000 / 0x400000 | 静默 | PASS |
| mode-1 R1 | active-backup | 32.1 s | 43.0 s | 0xffff / 0xffff | 0x400000 / 0x400000 | enabled/disabled | PASS |
| mode-1 R2 | active-backup | 32.1 s | 43.1 s | 0xffff / 0xffff | 0x400000 / 0x400000 | enabled/disabled | PASS |

mode-1 两轮均在 ~32 s 掉线、~43 s **自行恢复**，无任何 +180 s 重初始化；SSP FID1=3、PCR matrix=0x40、eth3/4 flags=0x1003、内核 IP/路由在；串口 0 crash（`LAG group 0 disabled (member 3 left); remaining member restored`）。Boot #41 的 lan4 不转发缺陷在真硅上闭环。

### 5.3 IT-DHCP-01（packet_hook `b6f4d15f…`）

板内 server（lan2，192.168.99.1/24）+ client（lan3），经 lan2↔lan3 物理短接：client `status=bound address=192.168.99.150/24`；lease `status=bound active-address=192.168.99.150`；`/log` 出现 `assigned …` 与 `got IP address …`；动态地址出现在 lan3。证明硬件 switch/CPU tap 路径下 DHCP 广播可到达 NETLINK 27 group 3。**PASS**。

### 5.4 IT-IPV6-01（修正判据）

板级 ether3 `fd00:91::1/64` + peer eth4 `fd00:91::2/64`：等待 ≥5 s 后 `/ipv6 route` 出现 `DAc fd00:91::/64 gateway=ether3`；peer→板 ping6 3/3、板→peer `/ping` 3/3。按已接受的修正判据（不再要求 `proto kernel`）**PASS**。

## 6. B42 批次结果

### 6.1 B42-1 数据面/路由

- `IT-RT-01`：静态 FIB 到 peer loopback 10.99.0.2/32 `via 192.168.70.2 dev eth1 proto static onlink`，ping 3/3，撤销后 `ROUTE-GONE` → **PASS**（OSPF/BGP 邻居数据面 E，无对端）。
- `IT-MPLS-01`：interface/LDP/local-mapping/forwarding-table 配置接受并清理；LDP neighbor 空（无对端，E）；`dmesg | grep -c fp_mpls_counter` = 0（原始输出 `~ # 0`，夹具前缀导致判据误报）→ **PASS（配置级）**。

### 6.2 B42-2 CLI/系统/路由

- `TC-ROOT-QUIT`：**PASS**
- `TC-ROUTING-BFD-CONFIGURATION`：**PASS**
- `TC-ROUTING-FILTER-TEST-AS-PATH-REGEXP`：**PASS**
- `TC-ROUTING-STATS-PROCESS-KILL`：**PASS**
- `TC-SYSTEM-CHECK-INSTALLATION`：**PASS**
- `TC-SYSTEM-DASHBOARD-SETTINGS`：**PASS**
- `TC-SYSTEM-DASHBOARD-SHOW`：**PASS**
- `TC-SYSTEM-SCRIPT-ENVIRONMENT`：**PASS**
- `TC-SYSTEM-SUP-OUTPUT`：**PASS**
- `TC-TASK-NEXT`：**PASS**
- `TC-ROUTING-BGP-VPN`：**PASS**

> `TC-TASK-NEXT` 主轮判据误报（次级任务提示检测）；fixup 以 run-reset 清空缓冲后双会话复测 PASS（task add/next/terminate + terminated 状态）。

### 6.3 B42-3 监视器 + 绑定 + 桥

| Gate | 判定 |
|---|---|
| TC-INTERFACE-BONDING-MONITOR | PASS |
| TC-INTERFACE-BONDING-MONITOR-SLAVES | PASS |
| TC-INTERFACE-BRIDGE-MONITOR | PASS |
| TC-INTERFACE-BRIDGE-MSTI-MONITOR | PASS |
| TC-INTERFACE-L2TP-CLIENT-MONITOR | PASS |
| TC-INTERFACE-L2TP-SERVER-MONITOR | PASS |
| TC-INTERFACE-PPTP-CLIENT-MONITOR | PASS |
| TC-INTERFACE-PPTP-SERVER-MONITOR | PASS |
| TC-INTERFACE-SSTP-CLIENT-MONITOR | PASS |
| TC-INTERFACE-SSTP-SERVER-MONITOR | PASS |
| TC-INTERFACE-OVPN-SERVER-MONITOR | PASS |

### 6.4 B42-4 证书/SCEP/密钥/系统特殊

| Gate | 判定 |
|---|---|
| TC-CERTIFICATE-CREATE-CERTIFICATE-REQUEST | PASS |
| TC-CERTIFICATE-SIGN-CERTIFICATE-REQUEST | PASS |
| TC-CERTIFICATE-EXPORT-CERTIFICATE | PASS |
| TC-CERTIFICATE-IMPORT | PASS（幂等，reparse） |
| TC-CERTIFICATE-CRL-FLUSH | PASS |
| TC-CERTIFICATE-SCEP-SERVER | PASS |
| TC-CERTIFICATE-SCEP-SERVER-RA | PASS |
| TC-CERTIFICATE-SCEP-SERVER-REQUESTS-GRANT | PASS |
| TC-CERTIFICATE-SCEP-RENEW | PASS |
| TC-CERTIFICATE-SCEP-SERVER-RA-RENEW | NOT-CLOSED |
| TC-INTERFACE-DOT1X-CLIENT | PASS |
| TC-IP-SSH-IMPORT-HOST-KEY | PASS |
| TC-IP-SSH-REGENERATE-HOST-KEY | PASS |
| TC-USER-SSH-KEYS-IMPORT | PASS |
| TC-USER-SSH-KEYS-PRIVATE-IMPORT | PASS |
| TC-INTERFACE-ETHERNET-RESET-MAC-ADDRESS | PASS |
| TC-SYSTEM-SSH | E |
| TC-SYSTEM-SSH-EXEC | E |
| TC-SYSTEM-TELNET | E |
| TC-INTERFACE-OVPN-SERVER-SERVER-EXPORT-CLIENT-CONFIGURATION | E |
| TC-CERTIFICATE-ENABLE-SSL-CERTIFICATE | E |
| TC-TOOL-TRAFFIC-GENERATOR-INJECT-PCAP | PARTIAL-by-design |
| TC-SYSTEM-BACKUP-LOAD | E |

**交付路径修正（fixup）**：板级 `/tool fetch` 到 `192.168.50.112:18081` 被链路/防火墙阻断（ICMP 3/3，但 TCP connect `Host is unreachable`；QEMU 的 10.0.2.2 路径不受影响）。fixup 改由 dbgsh 将 PKCS#8 私钥、SSH 公钥与 pcap 直接写入 RouterOS 文件命名空间 `/ros/flash/rw/pckg`（`/file` 映射；sha256 逐文件核对），再执行 `/ip ssh import-host-key`、`/user ssh-keys [private] import`、`/tool traffic-generator inject-pcap`。主轮首次 host-key import 因文件尚未写入（0 B）失败；fixup2 以新生成的 PKCS#8 文件（1704 B，sha 核对）重试，**host-key import PASS**（指纹变化 + 新登录成功）。OVPN export 的多组语法探测仍返回 `ovpn server name is required`，按 E 记录（P2）。

### 6.5 PPPoE 活会话监视（最后执行）

| Gate | 判定 |
|---|---|
| TC-INTERFACE-PPPOE-CLIENT-MONITOR | E |
| TC-INTERFACE-PPPOE-SERVER-MONITOR | E |

板级 PPPoE 成对测试：server 侧出现动态会话对象 `name="<pppoe-b42u>" user="b42u" remote-address="…" uptime=…`，但 `/interface pppoe-client print detail` 与 `/ppp active print detail` 在 compat PPP lifecycle 家族中挂起（已知缺陷，Boot #19/#22 同型）；阶段有界后终止并由断电清理，两行按 **E** 记录，QEMU PASS 与 KG-05 历史 PASS 作为引用，不强迫 PASS。

### 6.6 IT-BR-01（E1–E5）

- **E1 H**：lan2↔lan3 物理短接在位（用户确认），peer 在 ether3；洁净拓扑需改线/移动 peer，无法远程执行。
- E2：`/sys/kernel/debug/en7581_gsw/atu` dump 可用，基线/本地 ping 后条目均为 0，未出现 br-test MAC（无 peer→br 流量下的预期结果）。
- E3：`fp_allowed` 第 14 行、`fp_bridge_active`、`fp_bridge_counter`、`/proc/net/ptype`（`0800 packet_hook_rx [packet_hook]` 在）等前后快照已采集。
- E5：MemFree/Slab、`/proc/net/dev`、en7581 debugfs 前后快照已采集；peer 侧 busybox `nc` 不支持 `-u -b`（用法仅 `nc IPADDR PORT`），400 帧突发未发出，如实记为部分可执行。

## 7. 异常、判据修正与处置

1. **IT-BR-02 判据误报**：原检查扫描全部地址，命中了 compat 预置的 `lab 10.0.2.15/24`（interface `*2`，桥重建后带 `I`）；测试地址 `192.168.181.1/24` 本身有效。reparse 将判据限定到测试地址后 V1/V2/V5 PASS（原始 JSON 保留）。
2. **C19 寄存器解析误报**：`oob_reg` 的 `dmesg | tail -2` 正则匹配了第一条 `probe read`，造成值错位；原始 dmesg 显示 SSP3/4=`0xffff`（FID1=3）、PCR3/4=`0x00400000`（matrix=0x40）。reparse 按精确 offset 取最后一条后三轮全部 PASS。
3. **C19 管理 IP/路由判据**：192.168.50.136 是 compat 内核 netdev 地址，不是 RouterOS address 对象；RouterOS `/ip address` 看不到它。以 OOB 内核 dump 为准后 `192.168.50.136/24` 与 connected route 均在，且 TCP/ping 恢复。
4. **peer `ip -br` 不支持**：主轮 IPv6 peer 腿因 OpenWrt `ip` 无 `-br` 而失败；recheck 改用 `ip addr show` + `ping6` 后 peer→板 3/3、板→peer 3/3。
5. **batch4 主轮 `connect_confirm` 未 connect**：导致主轮证书/密钥全部空操作（NOT-CLOSED）；修复后 recheck 重跑 batch4。`TC-CERTIFICATE-IMPORT` 的 `"failure" in out` 判据命中`decryption-failures: 0` 子串，属误报（导入幂等、对象 b42cert 已在、无失败）。
6. **`TC-SYSTEM-CHECK-INSTALLATION` 有界 180 s**：主轮最终返回，记录原始输出；`TC-TASK-NEXT` 主轮误报后由 fixup 双会话复测。
7. **cleanup 参数检查**：首轮把 `cat` 发给 RouterOS CLI（非内核 shell）误报；fixup/fixup2 改用 dbgsh 后读到 sysfs bool 的 `N`/`Y` 编码（0/1），判据仍按 0/1 比较而误报。实际值正确：`probe_write_enable=N`、`lag_enable=Y`（G1 的 `probe_write_enable_default_N`/`lag_enable_default_Y` 同证）。
8. **PPPoE 主轮 list/string 误用**：主轮未创建对象；修正后 recheck 以逐命令方式重跑。

以上均为**夹具/判据缺陷**，不是产品缺陷；所有修正均保留原始证据，并在台账 note 中注明。

## 8. 台账与 PARTIAL 终态

- latest-by-id 对象：1136；状态分布：{'H': 249, 'DIFF-V': 95, 'PASS': 467, 'DIFF': 9, 'N': 24, 'FAIL-STAB': 3, 'PARTIAL-by-design': 10, 'E': 115, 'FAIL': 8, 'X': 25, 'D': 3, 'NOT-CLOSED': 1, 'P': 127}
- A 类（58+2）状态分布：{'PASS': 42, 'E': 15, 'NOT-CLOSED': 1, 'PARTIAL-by-design': 1, 'H': 1}
- A 类 PARTIAL 残留：无
- latest-by-id PARTIAL 总数：0（全台账清零；A 类 60 行全部处置）

全部 58 行 + IT-BR-01/02 均有处置；C19-TEARDOWN 作为修复验证行追加。台账 `results.jsonl` append-only，追加前后 sha256 见 `ledger_append.json`。

## 9. 清理与终态

- 板卡清理时在线：True；对象清理/残留检查见 `90_cleanup/`。
- `write-sect 0/0`：True；`/export terse` 对 Boot #28 基线 0/0：True。
- 串口计数（最终 fixup2 轮）：{'oops': 0, 'panic': 0, 'bug': 0, 'unknown_symbol': 0, 'enoexec': 0, 'starting_kernel': 1, 'lag_enabled': 0, 'lag_disabled': 0}；0 Oops/panic/BUG。
- 主轮串口（含 C19 两轮）：`oops=0 panic=0 bug=0`、`lag_enabled=2`、`lag_disabled=2`、`starting_kernel=1`（`90_cleanup/serial_boot42_final_main.log`）。
- 断电：relay `D0 01` → `c1 10`，hold ≥32 s，ping 100% 丢包；板卡 **OFF**。
- 单飞锁：波次结束释放；最终 `flock -n` 探测通过（见收尾记录）。

## 10. 证据索引

- FIT/成员证明：`build/`、`build/memberproof/`；TFTP `96ea3aa1…`。
- 预板 QEMU：`qemu/combined_{gate,cli1,cli0,hub}.json`、`QEMU_COMBINED_ENV.txt`、`chr_survey.*`、`chr_module_parity.json`。
- G0/G1/G2：`00_preflight/`、`10_g1/`、`20_g2/`。
- 修复门：`30_fix/`（含 `fix_gates_reparse.json`、`fix_gates_recheck.json`）。
- B42：`40_b42/batch1..4/`、`40_b42/pppoe/`；IT-BR-01：`50_itbr01/`。
- 清理/台账：`90_cleanup/`（`final_cleanup_result.json`、`final_stats.json`、`ledger_apply.json`）。
- 串口：`90_cleanup/serial_boot42_final_main.log`（主轮）、`serial_boot42_recheck_wedge.log`（recheck，含 PPPoE 楔死窗口）、`serial_boot42_final_fixup.log`、`serial_boot42_final_fixup2.log`。
- 自校验：`SHA256SUMS`（`sha256sum -c`）。

（报告完）
