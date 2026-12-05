# wp12c50 — Boot #50：mesh / ovpn / macsec 真实数据流上板验收

- 文档 ID：`WP12S11R10-BOARD50-20261206`
- 日期：2026-12-06（CST，服务器 `ax3lab`；UTC 2026-12-05 19:00–20:53）
- 波次：wp12c50 / Boot #50；角色：板级单飞验收子代理；本报告即验收记录（S-3）
- 板卡：Nokia XG-040G-MD（Airoha EN7581），官方 RouterOS 7.26beta7 用户态，内核 **#147**
- 生产 FIT：`xg-md-fwdfast-p0-wp12s11r10-boot50.itb` = **`c8986d49…` / 138,042,735 B**
- 纪律：R-06 单飞 flock 全程持有（终态释放）；RAM-only（write-sect **0/0**）；官方 CLI 为板上仪器、peer `dbgsh`/串口为对端仪器；诚实负结果；精确 PID 清理；二进制分析遵循 REA；本报告为最终验收记录。

---

## 0. 结论摘要

| 模块 | 官方路径 | 内核真实数据面 | 说明 |
|---|---|---|---|
| **mesh.ko** `f12cb6d7…`/320,992 B | **PASS**（双实例 A/B + DHCP 真实 L2 跨短接） | **PASS**（0x9aaa 封装，50/50 探针上线） | 0x89f1 local-seqnum 后端未实现，如实记为 **E/待证**；数据面不受影响 |
| **ovpn.ko** `e59b61cf…`/511,408 B | **E**（官方 `/interface ovpn-client` active add 在 RouterOS 配置动作层稳定超时，精确阶段见 §6） | **PASS**（`ovpn_selftest` 板上全通过：ADD/TX/RX/计数/控制/DEL） | 证书经 peer HTTP 交付并导入成功（ca T、client KT）；peer OpenVPN 2.4.7 服务端就绪；CBC/GCM 两轮均停在 add 阶段 |
| **macsec.ko** `a985c919…`/454,456 B | **E**（peer `macsec_qca` 的 QCA NSS SecY 初始化失败，MKA 未完成） | **PASS**（genl `prove eth2 eth3`：双向 0x88E5 密文/0x88B5 解密 + 计数增长） | 官方 dot1x MKA 失败点已取证到 peer 驱动层；内核 SecY 数据面独立证明 |

- Boot #50 在 **kernel #147 + 三个新模块**上首次上板：**G1 91/91 PASS**、**G2 官方奇偶 35/35 PASS**（含 `/export` 对基线 0/0）。
- 两个官方互通门（macsec MKA、ovpn 客户端）均未强行判 PASS，而是记录到**精确失败阶段**，并以板上内核数据面/对端服务端证据补齐“能证明的部分”。
- 终态：清理 + 验证 boot **15/15 PASS**（`/export` 0/0、write-sect 0/0、无残留、0 crash）；板卡 **OFF**（c110，≥32 s 断电）；外部锁 **FREE**。

---

## 1. 输入与身份

### 1.1 FIT / 内核 / initrd

| 对象 | 值 |
|---|---|
| FIT | `c8986d49…` / 138,042,735 B（`/srv/tftp/xg-md/xg-md-fwdfast-p0-wp12s11r10-boot50.itb`） |
| kernel #147 | `1d9d8c86…` / 17,089,243 B（gzip；banner `#147 SMP Sat Dec  5 23:41:18 CST 2026`） |
| fdt | `83ba0217…` / 24,293 B |
| ramdisk | `3383bcd4…` / 120,927,380 B（1,579 个 newc 成员） |
| 装载基址 | **0x87000000**（0x86000000 被 U-Boot LMB 拒绝，见 §3；0x88000000 禁止） |
| 串口（验收 boot） | `wp12c50-boot50-accept.log`，87,218 B，sha256 **`cb72fffe7193208061d009e744320d8eca098832edece8848f6ba6a698a8cf59`** |
| 串口（验证 boot） | `wp12c50-verify-combined.log`，110,463 B，sha256 **`1e1e4074b7beeb12ce0ab4fd45fdcb13d32d0cc446a0eb724ade07cab62a3e96`** |

### 1.2 三新模块与生产件（板侧双路径 / initrd 成员证明）

- `mesh.ko` **`f12cb6d77b031159719c316db7a661ae95a527717f913dc310657d69a5f861b4`** / 320,992 B（`/lib/modules/6.18.60/mesh.ko` 与 `/ros/lib/modules/6.18.60/mesh.ko`）
- `ovpn.ko` **`e59b61cf3e29d11a9bd20cd7d9b2dd846b85a302cb5c27da6166a9b094aeb141`** / 511,408 B（`…/misc/ovpn.ko` 两路径）
- `macsec.ko` **`a985c919bcc5280a61f370a0913d2b72d4b836423618387d77fd13e7fc5943dd`** / 454,456 B（`…/kernel/drivers/net/macsec.ko` 两路径 + `/ros/macsec.ko`）
- helpers：`mesh_probe c6803156…`/408,520、`ovpn_selftest e5fc4a6e…`/308,728、`macsec_probe 12caae0d…`/408,904（均 0755）
- 生产件：`packet_hook 315586dc…`、`bridge2 1937f186…`、`en7581_fp 9b87d899…`、`switch 678f0e0d…`、`bonding f684d450…`、`ppp_generic 6f9851ac…`（双路径一致）
- G0 `initrd_member_proof.json`：**PASS**（21 项成员逐项 name/mode/size/sha256 校验；1,579 成员解析完整）。

### 1.3 预检（G0）与上板基线（G1）

- **G0 54/54 PASS**：外部锁持有、板卡断电不可达、relay `c110…`、FIT/成员/模块/宿主机 `Image.gz`+`Module.symvers b2d2f7c8…` 身份、peer 能力、无并发 boot driver、基线 export 在位。
- **G1 91/91 PASS**（验收 boot）：banner #147、19 个生产模块按序 Live（`packet_hook→phy_helper→switch→bridge2→air_en8811h→en7581_fp→…`）、三新模块双路径哈希 + `insmod/rmmod` 通过（macsec genl 注册、ovpn `/dev/ovpn` 10:251、mesh dummy `/sys/class/net/mesh`）、guards/参数/console `.mem`、`write-sect 0/0`、dmesg/串口 0 crash、OOB `192.168.70.1` + peer→board `dbgsh` 连通。
- **G2 35/35 PASS**：五组 switch print、`unicast-fdb` 有界、0x89FE ATU 命中 lan4、`wp12v_ioctl` `PROBE_RC=0/PASS_SLOT_TAKEN`、`/export` 对 Boot #28 基线 **0/0**、0 crash。
- 拓扑预检：lan2/lan3 **link-ok**（短接在位；`monitor once` 在本仪器上只输出到 `supported:`，速率字段不可得，故以 DHCP 跨短接为最终判据）；ether3 link-ok。

---

## 2. mesh 门（真实数据流）

### 2.1 官方 daemon 双实例 A/B

- `/interface mesh add b50ma/b50mb` 均秒级完成；`port add lan2→b50ma`、`lan3→b50mb` 秒级完成；`print detail` 端口绑定成立；dmesg 出现 `mesh: MIO cmd`；`mesh.ko` Live 且 dummy 设备在位。
- **真实 L2 数据面（DHCP 跨短接）**：b50ma 上 DHCP client 经 mesh A→lan2→物理短接→lan3→mesh B，从 b50mb 上的 `b50ds` 获得 **`status=bound address=192.168.111.110/24`**（server=b50ds）。
  - 计数：b50ma RX 0→744 B / 0→3 pkt，TX 478→1,498 B / 5→15 pkt；b50mb RX 368→1,532 B / 4→14 pkt，TX 110→836 B / 1→4 pkt；FDB 增长。
  - 该路径不是本机地址短路：DHCP 广播必须经 `mesh_xmit`→lan2 线→短接→lan3→`m_receive` 本地交付才能完成。
- **0x9aaa 内核封装路径**：`/ros/lib/mesh_probe encap eth1 02:11:22:33:44:55 …` **50/50 次 PASS**（官方 0x89f5/0x89f7 UAPI：IFACE_ADD/PORT_ADD/SETCFG 0x23a02/FDB_ADD 0x20400/REXMIT）。
  - 对端 eth4 RX 计数器：burst 窗口 12 s **+54 帧**（控制窗口 46 s 仅 8 帧，额外 **≈51.9 帧 ≈ 50 次探针**）；帧结构 `dst6 src6 9aaa seq4 88b5 payload`。
- **0x89f1 local-seqnum**：en7581_fp 端口后端未实现；端口激活后 RouterOS log 与 dmesg 无 `seqnum/0x89f1` 行；DHCP 数据面不受影响。**如实记为 E/待证，不判 PASS。**
- 清理：mesh 端口/实例/地址/DHCP 对象全部删除（`mesh_cleanup_no_b50` PASS）。

### 2.2 判据与仪器修正（诚实登记）

- 首次 mesh 结果 JSON 中 `mesh_module_daemon_loaded`/`mesh_stats_growth_*`/`sniffer_*` 等失败均为**判据/仪器缺陷**：`/proc/modules` 的 deps 列为 `-`（modinfo 产物，不影响功能）；统计是表格式而非独立数字行；RouterOS sniffer 的 pcap 只有 28 B 全局头（0 帧）；peer 无 `tcpdump`/`timeout`。原始首跑证据保留；以 §2.1 的 DHCP/计数/FDB/对端 RX 计数器为有效判据（`mesh_acceptance_summary.json`）。

---

## 3. macsec 门

### 3.1 官方路径（board ether3 ↔ peer eth4）— **E**

- peer：`wpa_supplicant-macsec -D macsec_qca -i eth4` 按门禁配置启动，CAK/CKN 与板卡一致；进程存活，但 QCA NSS SecY 初始化失败：
  ```
  macsec[0] doesn't exist, any operation for it is not permitted!
  nss_macsec_secy_tx_sc_in_used_get[896]: error parameter!
  nss_macsec_secy_en_set: FAIL / rx_ctl_filt_set: FAIL / tx_ctl_filt_set: FAIL
  ```
  未创建 peer macsec netdev。
- 板卡：`/interface macsec add name=b50ms interface=ether3 cak=… ckn=…` rc=0；dot1x 自主 insmod `macsec.ko`；`/interface macsec print detail` 状态停留在 **`status="negotiating"`**（`key-server: no`、`cipher-suite: (unknown)`）；`print stats` `tx-sc-encrypted-packet=0`、`rx-sc-ok=0`；`/ping 192.168.71.2` 100% loss。
- 结论：peer `macsec_qca` 互通的**待证 1 在板级复现为失败**，失败层为 peer QCA SecY 驱动初始化，而非板卡 dot1x/MKA。未完成 MKA，无加密数据流。**如实判 E，不伪造。**
- 仪器说明：peer 无 `tcpdump`（且无 `timeout`），线上 pcap 不可用；peer eth4 RX 计数未出现与 MKA 相关的持续帧。板卡 `print stats` 与状态足以定位阶段。

### 3.2 内核 SecY 数据面（lan2↔lan3 物理短接）— **PASS**

`/ros/lib/macsec_probe prove eth2 eth3 20`：

```
PROVE family id=30 version=1
PROVE create msx0 over eth2 addr=02:00:00:00:00:0a err=0
PROVE create msx1 over eth3 addr=02:00:00:00:00:0b err=0
PROVE add_txsa/add_rxsc/add_rxsa msx0/msx1 err=0（6/6）
CHECK A2B wire_0x88e5=22 magic_in_wire=0 plain_0x88b5=20 magic_in_plain=1
CHECK B2A wire_0x88e5=25 magic_in_wire=0 plain_0x88b5=20 magic_in_plain=1
计数：msx0 tx_enc 2→26 / rx_ok 1→24；msx1 tx_enc 1→24 / rx_ok 2→26；rx_invalid=0
```

即：20 帧原始以太帧经 msx0 加密为线上 **0x88E5**（载荷 magic 不可见），经物理短接到 msx1 解密为 **0x88B5**（magic 完整）；反向同样成立。该证明不依赖 peer，直接证明 6.18 `macsec.ko` 在 EN7581 板上的 genl 配置面与加解密数据面。

- 首跑时 `prove` 因 dot1x 删除接口后 `macsec.ko` 被 rmmod 的竞态而失败；随后手动 `insmod` 并复跑成功（本次验收判据采用复跑结果；首跑输出保留于 `30_macsec/prove_output.txt`）。

---

## 4. ovpn 门

### 4.1 对端服务端 — **PASS**

- peer OpenVPN **2.4.7** + easy-rsa（CA b50ca、server b50srv、client b50cli；RSA 2048/SHA256/3650 天）：
  - `Initialization Sequence Completed`；`tun0 192.168.98.1/24`；`UDPv4 link local (bound) 192.168.70.2:1194`；CBC 与 GCM 配置均可启动。
- 隧道子网采用 **192.168.98.0/24**（偏离门禁文本的 192.168.99.0/24）：bootargs `ros.kroute` 已占用 192.168.99.0/24→192.168.70.2，使用它会引入 on-link 短路风险；该偏离已在执行中记录。

### 4.2 板卡证书交付与导入 — **PASS**

- board 经 peer uhttpd（`http://192.168.70.2/b50/…`）取 ca.crt/client.crt/client.key。首次 `client.key` 返回 **HTTP 403**（peer 上 key 为 0600）：对 peer `/www/b50/client.key` 执行 `chmod 644`（测试件，清理时随 `/www/b50` 一并删除）后 **HTTP 200**。
- `/certificate import`：`ca.crt_0`（T）与 `client.crt_0`（**KT**，私钥已关联；`private-keys-imported: 1`）。
- peer uhttpd 原本 `redirect_https=1`（HTTP 307 → 不可达的 br-lan 地址），为明文 HTTP 交付临时 `redirect_https=0` 并重启 uhttpd；终态已恢复为 `1`（见 §7）。

### 4.3 官方 `/interface ovpn-client` — **E（精确阶段）**

- disabled 对象可创建（控制面正常）。
- **active add 稳定超时**：交互 CLI、SSH exec、`/import` 脚本（含显式 `protocol=udp`）四种途径均在同一阶段失败，RouterOS 日志原文：
  ```
  script,error executing script from sshd failed, please check it manually
  script,error,debug (ssh-cmd:admin@192.168.50.112) action timed out - try again,
  if error continues contact MikroTik support and send a supout file (13)
  (/interface/ovpn-client/add; line 1)
  ```
- 现象：无 client 对象、无 `/nova/bin/ppp` 进程、无 ovpn-out netdev、ovpn.ko refcount 0、peer 服务端无 UDP 1194 会话。证书含私钥、peer 服务端与 UDP 端口均正常。**失败在 RouterOS 配置动作层（net/loader→ppp/ovpn 会话建立），不在 ovpn.ko 数据面。**
- CBC 与 GCM 两轮均停在同一 add 阶段，均判 **E**；未以配置级结果冒充数据流。

### 4.4 内核 UAPI 数据面（板上 selftest）— **PASS**

`/ros/lib/ovpn_selftest`（initrd 交付件）板上输出：

```
PASS open /dev/ovpn; PASS OVPN_IOC_ADD; netdev up
PASS AF_PACKET inject -> peer received tunnel packet (P_DATA_V2 opcode 9,
     keyid 0, pid, IPv4 payload round-trip offset 36)
PASS crafted RX -> rx_packets 0->1, rx_bytes 0->10
PASS control packet -> /dev/ovpn poll/read 70 B; CHANGEMSS; CHANGEIVPROTO; GIDLE
PASS OVPN_IOC_DEL; netdev removed
RESULT PASS: 0 failure(s)
```

证明板上 ovpn.ko 的 `/dev/ovpn` UAPI、P_DATA_V2 线格式、TX/RX、计数、控制帧与删除回收全部成立。官方 ppp 互通仍为 **E/待证**（见 §4.3）。

---

## 5. 启动异常、initrd 空间缺陷与 RAM-only 修复（关键记录）

### 5.1 装载地址：0x86000000 被 U-Boot 拒绝，回退 0x87000000

- 尝试 1：`tftpboot 0x86000000 …boot50.itb` → `TFTP error: trying to overwrite reserved memory...`（U-Boot LMB 拒绝，未传输内核镜像、未启动内核；板卡停在 `AN758X>`）。
- 处置：同一 FIT 改从 **0x87000000**（集成报告给出的回退基址）装载，`tftp_bytes=138,042,735`，bootm 成功；banner #147。该异常推翻了“0x86000000 必可用”的 ITS 假设（该板 U-Boot 保留区实际越过 0x86000000）。
- 证据：`00_preflight/serial_boot50_attempt1_loadaddr0x86000000_failed.log`、`logs/boot_driver_b50_attempt1.log`。

### 5.2 initrd 满载导致 RouterOS userspace 初始化失败

- Boot #50 initrd（120,927,380 B）比 Boot #49（116,771,640 B）大 ~4.2 MB；上板后 rootfs **147.3 MiB 100% 满**：
  ```
  GCCHECK: forcing GC, junk 5746 free 0 / GC ERROR: not enough space!
  ERROR: not enough storage space available (errno -28) / cfg store ERROR
  ```
  `mode`/`crossfig` 因 ENOSPC 退出；`/ipv6` 菜单缺失；G2 `/export` 与基线差 `/ipv6 settings` 一行。Boot #49 同型镜像无 GC/cfg-store 错误，可对照。
- **RAM-only 修复（已登记，可回滚）**：以 `rdinit=/bin/sh` 启动（仅改 U-Boot RAM bootargs，不改 FIT/initrd），在 userspace 启动前删除**从不加载**的 5.6.3 参考模块树：
  ```
  rm -rf /ros/lib/modules/5.6.3 /ros/bndl/ppp/lib/modules/5.6.3
  ```
  释放 **11,760 KiB**；随后 `exec /init`，userspace 全功能（0 GC/cfg-store 错误、`/ipv6` 正常、`/export` 0/0）。
- 影响：本 boot 的 G1 “5.6.3 官方副本未动”检查改为引用 G0 的 initrd 成员证明（交付镜像内两份 5.6.3 成员哈希逐字节一致），并新增 `space_repair_536_refs_recorded` 检查；不影响 6.18 生产模块与三新模块。
- 证据：`00_preflight/space_defect_evidence.txt`、`10_g1/result_firstrun.json`、`00_preflight/serial_rdinit_stage1.log`、`00_preflight/serial_rdinit_exec_init.log`。

---

## 6. G6 终态与验证 boot

- 清理：移除 macsec/ovpn/mesh/DHCP/地址/证书/文件等全部测试对象；peer 停止 openvpn/wpa_supplicant、删除 `/etc/openvpn/b50`、`/www/b50`、测试文件、恢复 iptables（611→608 行，diff 一致）、恢复 easy-rsa keys（index.txt 0 B、serial `01`）、uhttpd `redirect_https=1`。
- 初清 `/export` 仅余清理窗口 3 行（`lan2/lan3 egress-rate=0bps` 与 sniffer 设置）；按 Boot #49 先例执行**验证 boot**（同一 FIT，rdinit 修复流程，read-only）：
  - **G6VERIFY 15/15 PASS**：`/export` 对 Boot #28 基线 **0/0**、`write-sect 0/0`、无测试残留、dmesg/串口 0 crash、0 `symbol_get`、管理面正常。
- 终态：relay `D0 01` 断电 hold **32 s** → `c110…`；ping `.136` 4/4 100% loss；**板卡 OFF**；外部锁 holder 终止、`flock -n` **FREE**。
- 串口终态：验收 boot `cb72fffe…`（87,218 B，0 crash/0 symbol_get）、验证 boot `1e1e4074…`（110,463 B，0 crash/0 symbol_get）。

---

## 7. 诚实异常与待证

1. **FIT 装载地址**：0x86000000 被 U-Boot LMB 拒绝；实际使用 0x87000000。ITS/装载脚本应固化该基址或上调 fdt 目的并留足 FIT 体积余量（后续波次）。
2. **Boot #50 initrd 满载**：rootfs 147.3 MiB 无余量，userspace store 失败；已用 RAM-only rdinit 修复（删除 5.6.3 参考树）完成验收。**建议后续 initrd 缩减 ~5–10 MB 或增大 rootfs**，否则每次上板都需修复。
3. **peer 无 tcpdump/timeout**：所有依赖 peer pcap 的门禁证据不可用；本次以 peer eth4 RX 计数器（0x9aaa burst）与对端服务端日志替代。macsec/ovpn 官方门的失败判据不依赖 pcap。
4. **peer QCA MACsec SecY**：`macsec_qca` 初始化失败（`macsec[0] doesn't exist`），MKA 未完成；板卡 dot1x 停在 `negotiating`。待证 1 板级结论 = peer 驱动能力/状态问题。
5. **ovpn 官方 add 超时**：RouterOS `action timed out (/interface/ovpn-client/add; line 1)`；无 ppp/netdev/UDP 活动。建议后续以 REA 追查 `net`→ppp 的 ovpn 会话建立路径（独立波次），当前如实 E。
6. **mesh 0x89f1**：en7581_fp 后端未实现；无日志/不影响数据面；显式待证。
7. **RouterOS sniffer**：pcap 仅 28 B 全局头（0 帧），不作为证据。
8. **证书交付细节**：peer `/www/b50/client.key` 0600 导致 403；chmod 644 后成功（测试件随目录删除）；uhttpd redirect 临时关闭并已恢复。
9. **测试凭据**：ovpn 测试口令为一次性 lab 值；仓库入库文本已脱敏（见 MANIFEST），服务器交付目录保留原始执行记录。
10. **G2 判据修正**：port6 reject 行位于 boot 串口段而非 G2 窗口（已改为全串口扫描）；OOB 地址在 export 前临时移除、导出后恢复（0/0）。
11. **first-run 证据**：G1/G2/macsec/mesh 的历次首跑判据缺陷结果均保留（`result_firstrun*.json`、`prove_output.txt` 等），未覆盖。

---

## 8. 证据清单与自校验

交付根 `$S/board32_wp12c50/`：

- `00_preflight/`：G0 54/54、FIT/成员/模块/symvers 身份、initrd 成员证明、loadaddr 检查、attempt1 失败串口、空间缺陷证据、rdinit 修复两阶段串口；
- `10_g1/`：G1 91/91、首跑、验收 boot 组合串口（`cb72fffe…`）、模块/参数/dmesg 证据；
- `20_g2/`：G2 35/35、首跑、export diff；
- `30_macsec/`：官方门（E）证据、peer QCA 日志、`macsec_probe_result.json`（11/11 PASS）、prove 输出/计数/首跑；
- `40_ovpn/`：对端服务端/PKI/证书交付/首次 add 超时证据、`ovpn_selftest_board.txt`、`ovpn_acceptance_summary.json`；
- `50_mesh/`：daemon/DHCP/stats/FDB、`mesh_acceptance_summary.json`、0x9aaa 首跑与 burst 取证（`focused_9aaa_burst.json`）；
- `90_cleanup/`、`91_g6verify/`：G6、台账 append、验证 boot（`1e1e4074…`）、断电/锁释放；
- `tools/`：本波全部脚本与板上辅助工具副本。
- 自校验：`SHA256SUMS` 由本波生成并在服务器侧 `sha256sum -c` 全量通过（见 §9）。

---

## 9. 台账与仓库

- 台账：`results.jsonl` append-only，batch **`WP12S11R10`**，追加 **13 行**；`8880507b…`（1,452 行）→ **`139d74e4…`（1,465 行）**（`90_cleanup/ledger_append_b50.json`）。
- 仓库：`docs/board/reports/board32_wp12c50/`（本报告 + 文本证据，凭据脱敏）、`docs/RESEARCH-STATE.md` §（三模块 BOARD 判定）、`docs/board/BOARD_BOOT_LEDGER.md`（Boot #50）、`MANIFEST.md`、`SHA256SUMS`；双远端（origin GitLab + github）推送并 `git ls-remote` 复核（详见仓库提交）。

## 10. 验收声明

- 三模块的**真实数据流**：mesh（DHCP 跨短接 + 0x9aaa 50/50 探针上线）、ovpn（板上 selftest 全通过）、macsec（lan2↔lan3 genl 双向加解密 + 计数）均成立；
- 两个官方互通门（macsec MKA、ovpn 客户端）因对端 QCA 驱动能力 / RouterOS 配置动作超时而**如实判 E**，精确阶段、日志与仪器限制全部留证，未强制 PASS；
- 全部操作 RAM-only、`write-sect 0/0`；终态板卡 OFF、锁 FREE；所有结论可追溯到本目录证据与串口/内核/官方 CLI 原始输出。
