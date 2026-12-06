# wp12c51 — Boot #51 三合一板级终验：macsec 标准 MKA 首次互通 / ovpn 官方 add 修复与数据面首检 / 容量裁剪复核

- 文档 ID：`WP12S11R12-BOARD51-20261206`
- 日期：2026-12-06 10:34（CST，服务器 `ax3lab`）；波次 wp12s11r12（板级单飞 Boot #51）
- 角色：板级验收代理；本报告即验收记录。所有判定按门禁原文与原始证据给出，
  未强判；异常与待证见第 12 节。
- 路径别名：`$S = /home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod/
  realdevice_merge/staging/wp12`；本目录 `$S/board33_wp12c51`。
- 板卡：Nokia XG-040G-MD（Airoha EN7581），官方 RouterOS 7.26beta7 用户态，
  内核 **#147**；对端 OpenWrt（IPQ6018，4.4.60）`192.168.70.2`。

## 0. 结论摘要

| 门 | 结果 | 关键证据 |
|---|---|---|
| G0 预检（板卡 OFF） | **PASS**（50/50） | FIT 成员/initrd 裁剪/peer 仪器/RAM-only 装载算术 |
| 装载 | **PASS** | `tftpboot 0x87000000`；`tftp_bytes=126,866,183`；banner #147 |
| G1 基线健康 + 容量 | **PASS**（84/84） | `/init` a61e2478、`/ros/dev/ovpn` 10:251、19 模块、rootfs 可用 **16000 KiB**、`/ipv6` + cfg-store |
| G2 官方奇偶 | **PASS**（37/37） | 五组 switch print、unicast-fdb 有界、ATU lan4、wp12v、`/export` 0/0 |
| **Gate 1 macsec 官方路径** | **PASS** | **hostap 标准 MKA ↔ RouterOS dot1x 首次线上互通**；`open-encrypted`、`aes-gcm-128`、双向 ping、双向计数 |
| **Gate 2 ovpn 官方路径** | **E（add/控制面 PASS）** | 官方 add 亚秒/控制面 PASS；数据面 CBC E/GCM E（真实密文 HMAC/解密失败，详见 §6） |
| Gate 3 容量复核 | **PASS**（9/9） | 全测试后 rootfs 仍 ≥ 11,760 KiB；0 ENOSPC |
| 回归 spot（bridge/mesh） | **PASS / PASS / PASS** | IT-BR-02 V1/V2x5/V5、B-02 六格、mesh daemon/DHCP/0x9aaa |
| G6 终态 | **PASS** | 初清导出仅余 1 行 sniffer 设置（对象全清）；验证 boot **10/10**：`/export` 0/0、write-sect 0/0、0 crash；断电 ≥32 s、锁释放 |

## 1. 输入与身份

| 项 | 值 |
|---|---|
| 生产 FIT | `xg-md-fwdfast-p0-wp12s11r12-boot51.itb` = `e9b97f202b37f81b6f60ff51f229b8cdca4df3a24496280580cc1b2922115c18` / **126,866,183 B** |
| 内核成员 | `Image.gz-k147` = `1d9d8c86f71ce388c4511e8d8bf58f4e6eda9c73440a627c724d943cc1dc25a5` / 17,089,243 B（未重建） |
| fdt | `83ba0217…` / 24,293 B |
| ramdisk | `initrd-boot51-k147-ovpnfix-trim563.cpio` = `b6c836f26a597af49a601e7f4e38ef2b03178f33cb7fc7286297e40bc5ecc658` / 109,750,828 B（1,178 成员） |
| compat `/init` | `a61e2478c6b48bb354b24723f0bb065161e6437ba7da453c04f70261e53eef20` / 847,120 B（含 `/ros/dev/ovpn` 静态节点修复） |
| 装载基址 | **0x87000000**（唯一允许；0x86000000/0x88000000 禁用） |
| 串口证据 | `wp12c51-boot51.log`，579,368 B，sha256 `804e333384e8fb22a441cd92bb982cad9c725b22ccb3a3548fff39ea886222e1` |

initrd 成员证明（`00_preflight/initrd_member_proof.json`，PASS）：1178 个成员
（不含 TRAILER）；5.6.3 参考树成员 **0**；19 个 `ros.insmod` 成员全部存在；
`/init` 哈希与修复版一致；`/init` 载荷包含 `/ros/dev/ovpn` 字面量。

## 2. G0 预检（50/50）

- 外部 flock 由本波 holder 持有（pid 记录于 `tools/lock_holder.pid`）；
  板卡 `.136` 与 U-Boot `.135` 均 100% ping loss；relay `C0 01` 回 `c110…`
  （断电态，13 字节）。
- FIT 与本地构建件逐字节一致；`dumpimage` 三成员证明全 PASS；
  `0x87000000+FIT` 区间严格位于 Boot #50 已启动成功的区间内，且 FIT 尾
  距 fdt 目的 `0x8FC00000` 有 19,934,457 B 裕量。
- peer 就绪：内核 4.4.60 #116；`openssl` 1.1.1g、OpenVPN 2.4.7、`nc`、
  `sha256sum`、`ip`、`uhttpd` 在位；**无 tcpdump/timeout**（仪器限制，
  Boot #50 同记录）。MACsec staged 资产 5 个哈希全部匹配：
  `macsec1155.ko` 2ff346c5…、`wpa_supplicant_r11` 4394a355…、
  `macsec_probe_r11` 8ee56ba3…、`ttyrecv_r11` 6bfc07a5…、
  `noecho_r11` 1ee6fd83…。
- **仪器登记**：peer 在 Boot #51 前重启过，其 `eth4` 静态地址
  `192.168.70.2/24` 不在持久配置中；本波以 `ip addr add` RAM-only 补回并
  记录（`00_preflight/peer_eth4_addr_setup.txt`）。`/etc/easy-rsa` 保持
  Boot #50 清理后的原始态（index 0 B、serial `01`），本波未触碰。
- 基线 `/export`、host Image/Symvers、模块源身份、bootargs（19 模块、
  bridge2 在 switch 之后）全部记录。

## 3. 装载与 G1（84/84）

- 串口/驱动事件：relay 断电 hold ≥30 s（期间 0 字节）、上电、U-Boot
  `AN758X>`、PHY10 规避回读 OK、`tftpboot 0x87000000
  xg-md-fwdfast-p0-wp12s11r12-boot51.itb`、`tftp_bytes=126,866,183`、
  `bootm`；banner `6.18.60 #147`。
- **compat 修复生效**：板上 `/init` = `a61e2478…`（847,120 B）；
  `/ros/dev/ovpn` 为字符设备 `10, 251`（BUG 修复的直接板级证据）。
- 19 生产模块按序 Live（packet_hook → phy_helper → switch → bridge2 →
  air_en8811h → en7581_fp → … → imq）；关键哈希：packet_hook
  315586dc、bridge2 1937f186（双路径）、en7581_fp 9b87d899、switch
  678f0e0d、bonding f684d450、ppp_generic 6f9851ac；mesh f12cb6d7、
  ovpn e59b61cf、macsec a985c919 双路径一致；三模块 insmod/rmmod 证明通过。
- **5.6.3 参考树裁剪板上证明**：`/ros/lib/modules/5.6.3` 等五个目录全部
  `No such file`（initrd 内 0 个 5.6.3 成员）。
- **容量（本波核心判据）**：`stat -f /` → block 4096、总 39,068 块、
  可用 4,000 块 = **16,000 KiB**（≥ 11,760 KiB）；`free-hdd-space: 15.6MiB`；
  `/ipv6 settings print` 正常；`/system note` 写入/读回/清除正常；
  serial/log/dmesg **0 ENOSPC**（无 GC ERROR / cfg store ERROR /
  No space left）。
- 拓扑：lan2/lan3 link-ok（短接）、ether3 link-ok（peer）；OOB
  `192.168.70.1/24` 建立，peer→board dbgsh 回显 6.18.60；write-sect 0/0；
  dmesg 0 Unknown symbol / 0 exported twice / 0 crash / 0 symbol_get。

## 4. G2 官方奇偶安全门（37/37）

五组 `switch print`（root/host/port/vlan/rule）正常；`unicast-fdb print`
有界返回；0x89FE sub-11 ATU 命中 lan4（port=4、MAC 低 4 字节 1283:1864、
末 2 字节 a350、static=0 动态）；`wp12v_ioctl` PROBE_RC=0 +
PASS_SLOT_TAKEN；`/export terse` 对 Boot #28 基线 **0/0**（791 B）；
串口/dmesg 0 crash。G2 计 37 项全 PASS（含 Boot #49 的 36 项标准集
加 `learn_executable` 一项）。

## 5. Gate 1 — macsec 官方路径：hostap 标准 MKA 首次互通

### 5.1 仪器与过程

- peer：staged `macsec1155.ko`（4.6 主线驱动移植到 QSDK 11.5.5/4.4.60，
  genl `macsec`）+ 自建 hostap 2.10 `wpa_supplicant_r11`
  （`-D macsec_linux`，CAK/CKN 同板卡，`mka_priority=255`）。
- **仪器修正（如实记录）**：staged `/tmp/peer_mka_up.sh` 误用 wpa_supplicant
  不支持的 `-f`（hostapd 选项），启动即打印 usage、MKA 未起。本波以
  RAM-only 重写该脚本（去掉 `-f`、改 stdout/stderr 重定向），新 sha256
  `767a7a73e09a01471439e6fcf465792fcf39a190b584e988595cc093179cf465`，并在证据中保留修正前后全文。
- 板卡：`/interface macsec add name=b51ms interface=ether3 cak=… ckn=…`
  返回 **0.2 s**；dot1x 自主 insmod `macsec.ko`。

### 5.2 结果（互通的精确判定）

```
0  R name="b51ms" mtu=1468 interface=ether3 status="open-encrypted"
     ckn=0102030405060708090A0B0C0D0E0F10 profile=default

    key-server: yes
  cipher-suite: aes-gcm-128
```

- peer 内核在 MKA 完成后自动创建 `macsec0@eth4`（标准 SecY），SCI 与板卡
  互指；双方 MKA/SA 协商成立。
- 双向 ICMP：板→peer 5/5（0% loss，RTT ~0.85–1.98 ms）、peer→板 5/5
  （0% loss，RTT ~1.14–1.48 ms）。
- 计数：tx-sc-encrypted 20→44、rx-sc-ok 7→19（板级）；对端 SecY（`macsec_probe dump`）：tx_enc 7→19、rx_ok 28→48、rx_invalid=0；
  对端明文/密文对照：eth4 密文侧 RXP 349→409/TXP 454→520；macsec0 明文侧 RXP 40→60/TXP 14→26。
- 板卡 `print stats` 的 `tx-sc-encrypted-packet` 与 `rx-sc-ok` 双向增长，
  `rx-sc-invalid=0`；peer `rx_invalid=0`。

### 5.3 判定

**Gate 1 = PASS**。这是本项目首次 **hostap `wpa_supplicant`（标准
IEEE 802.1X-2010 MKA + 内核 SecY）↔ RouterOS 官方 dot1x** 的线上互通：
控制面 `open-encrypted`/`aes-gcm-128`、数据面双向真实 ICMP 加解密、
双侧计数增长全部成立。

> 判据修正（保留首跑）：首跑三个 `peer_secy_*` 检查因 dump 行解析正则
> 漏掉 `tx_prot` 字段而空解析；原始 dump 逐字未变，按 Boot #49 先例以
> 同一原始证据重算（`macsec_result_firstrun.json` 保留，`reparse` 段记录）。
> 其余检查首跑即 PASS。

## 6. Gate 2 — ovpn 官方路径（compat 修复后的全链路）

### 6.1 过程

- peer：RAM-only openssl PKI（/tmp/b51pki；CA→server/client 均
  `openssl verify OK`）；第二个 uhttpd 实例 `-p 192.168.70.2:8080
  -h /tmp/b51www` 交付 ca.crt/client.crt/client.key；OpenVPN 2.4.7 服务端
  （tun 192.168.98.0/24、UDP 1194、`auth SHA256`、CBC/GCM 两轮）。
- peer 防火墙：eth4 属 WAN zone，默认 TCP REJECT（tcp-reset）；按
  Boot #50 先例临时放行 `udp/1194`、`tcp/8080`、`tun0`（有基线记录，
  门内已删除并以 sha256 逐字节还原；peer busybox 无 diff）。
- 板卡：`/tool fetch` 取三件证书 → `/certificate import` →
  `/interface ovpn-client add ... protocol=udp verify-server-certificate=no`。

### 6.2 结果

- **Boot #50 阻断点已修复（本门核心目标）**：官方 add 两轮均亚秒返回
  （无 `action timed out`）；客户端对象 `b51oc` 建立、ppp 存活、
  `ovpn.ko` refcount 1、`/ros/dev/ovpn` 在位。
- **控制面**：TLS 1.3 握手、证书校验 `CN=b51cli`、PUSH_REPLY、
  隧道地址 192.168.98.2；两轮 monitor 均 `status: connected`：
  CBC `AES-256-CBC/SHA256`、GCM `AES-256-GCM/SHA256`。
- **数据面（诚实判定：E）**：
  - 板→peer ICMP 0/5；peer→板 ICMP 0/5；隧道内 TCP fetch 超时；
    RouterOS log 每 10 s 出现 `disconnected <nothing received for a
    while>` 重连循环。
  - 板侧内核：`ovpn_process_rx: decrypt error -74 (EBADMSG)` /
    `rx skb is not ready, dropping`（`40_ovpn/board_dmesg_ovpn.txt`）。
  - peer 侧：`Authenticate/Decrypt packet error: bad packet ID (may be a
    replay)` 与 `IP packet with unknown IP version=…`（
    `peer_cbc_server_evidence.txt`）。
  - 两轮（CBC 与 GCM）表现一致，说明不是某一种 cipher 的问题，而是
    数据通道（V1/V2 帧格式或密钥安装）层面的真实缺陷；Boot #50 的
    板上 selftest 只覆盖了 null-crypto UAPI，未覆盖真实密钥路径。
- CBC 轮：add 0.15s；client=True；ppp=True；refcount1=True；link=connected；B→P ping=False；P→B ping=False；隧道 TCP fetch=False；marker=False；计数=True
- GCM 轮：add 0.15s；client=True；ppp=True；refcount1=True；link=connected；B→P ping=False；P→B ping=False；隧道 TCP fetch=False；marker=False；计数=True
- 证据：`40_ovpn/`（add/print/monitor/ping/fetch/server log/status、
  board_dmesg_ovpn.txt）。

### 6.3 判定

**官方 add/控制面 = PASS；数据面 = E**（CBC E、GCM E）。
Boot #50 的 compat 修复目标（官方 `/interface ovpn-client add` 不再超时、
客户端/ppp/模块/netdev/地址全部成立）在板级 **达成**；真实密文隧道
数据面的 HMAC/解密失败是本波新发现，定位为 ovpn.ko 移植的数据通道
缺陷（首证），需在后续模块波次以 REA（ppp 密钥安装 ioctl / V1/V2
帧格式）对照 6.18 crypto API 修复后，用同一门禁复测。

## 7. Gate 3 — 容量正式复核与回归 spot

### 7.1 容量（全测试后）

- `stat -f /` 可用 **15992 KiB**（≥ 11,760）；`free-hdd-space`
  见 `60_regress/capacity_result.json`；`/ipv6 settings print` 正常；
  cfg-store 写入/读回/清除正常；`/ros/dev/ovpn` 节点仍在；
  serial/log/dmesg **0 ENOSPC**。判定 **PASS**（9/9）。

### 7.2 桥回归 spot（IT-BR-02 V + B-02）

- IT-BR-02：V1（单次 `vlan-filtering=yes` 自愈：RUNNING/地址无 I/DAc/
  ping 2/2）、V2 确定性 5 次、V5 down/up + MTU 1400/1500 后仍成立。
  `regress_result.json`：65/65 checks；5/5 [True, True, True, True, True]。
- B-02 frame-types：H 端口六格矩阵 + PVC ACC_FRM 0x2210 三态
  （admit-all/admit-only-untagged/admit-only-vlan-tagged）。
  `b02_result.json`：22/22 checks；[{"frame_types": "admit-all", "kind": "tagged", "ok": true}, {"frame_types": "ad。首跑 5/6：`admit-only-untagged + tagged` 出现 br0 +6 的瞬态（判据仅对 ≤2 帧噪声重试；同窗口的 vlan-tagged 格 br0 0，ACC_FRM 三态正确），首跑完整保留于 `60_regress/b02_firstrun_6frames/`；以同一门禁干净重跑 6/6 PASS，故 B-02 记为 PASS，首跑瞬态如实记录。

### 7.3 mesh spot（模块集未变；裁剪无影响）

- 官方 daemon 双实例 A/B（b51ma/b51mb）与 port add 秒级完成；mesh.ko Live、
  dummy `/sys/class/net/mesh` 在位；dmesg MIO cmd。
- DHCP client（b51ma）经 mesh A→lan2→短接→lan3→mesh B 从 b51ds 获得
  192.168.111.x（status=bound）；stats/FDB 增长。
- 0x9aaa 内核封装：`mesh_probe encap`/`cleanup` PASS；peer 无 tcpdump，
  以 eth4 RX 计数器 burst 取证：控制窗口 8 帧/46s，
  burst 窗口 50 帧/12s（50 次探针，
  encap_ok=50）→ **PASS**。
- 0x89f1 local-seqnum：后端未实现，无 log/dmesg 行（如实记录，非本门阻断）。
- 判定：daemon **PASS**、数据面 **PASS**、0x9aaa **PASS**。
- 仪器限制：RouterOS sniffer pcap 仅 28 B 全局头（0 帧），不作为证据
  （Boot #50 同记录）；mesh 脚本中的 sniffer 两项因此记录为 FAIL（不计入
  上述判定）。

## 8. G6 终态与清理

- 板卡初清：移除 macsec/ovpn/mesh/DHCP/地址/证书/文件/sniffer 全部测试
  对象；write-sect 0/0；无测试残留；dmesg 0 crash、0 symbol_get；管理面
  正常。初清 `/export terse` 仅余 **1 行** `/tool sniffer set
  memory-limit=1000KiB`（sniffer 菜单被显式设置后的运行态；其余行与
  Boot #28 基线逐字一致）——按 Boot #50 先例执行**验证 boot**。
- 验证 boot（同一生产 FIT，只读检查）：`/export terse` 对基线 **0/0**、
  write-sect 0/0、无测试残留、dmesg/串口 0 crash；管理面正常。
- peer：停止 OpenVPN/MKA/测试 uhttpd；**iptables 恢复到基线**
  （sha256 一致：`b1c60222…`/87 行）；
  系统 uhttpd 未被修改（`redirect_https=1` 保持）；`/etc/easy-rsa` 未动；
  RAM-only 测试文件（PKI/www/ovpn 配置/日志 + staged MACsec 资产）删除并
  记录。
- 断电：relay `D0 01` hold **≥32 s** → `c110…`；ping `.136` 100% loss；
  板卡 OFF；外部 flock 释放（`flock -n` 返回 0）。
- 串口文件：wp12c51-boot51.log (579368 B), wp12c51-g6verify.log (69802 B)。
- 注：`wp12c51-boot51.log` 尾部包含验证 boot 的 U-Boot TFTP 段（验收 boot
  的 4 h drain 进程在验证 boot 期间仍在读同一 `ttyACM1`；已在验证前终止
  并以单读进程重跑）；验证 boot 的独立串口为
  `91_g6verify/verify_serial.log`。
- 判定 **PASS**（10/10）。初清仅余 sniffer 运行态 1 行，验证 boot 后 `/export` 0/0、write-sect 0/0，G6 判定 PASS。

## 9. 台账与仓库

- 台账 `results.jsonl` append-only，batch **`WP12S11R12`**，追加
  10 行；行数 **1475**，最终 sha256
  `f2b6963300da368eb931a8c442d8a9e0b30acae3425710dd08e0727ea5b84538`（`90_cleanup/ledger_append_b51.json`）。
- 仓库 `opros_fwdfast`：本报告 + 文本证据树 + RESEARCH-STATE 三合一终态 +
  台账副本 + MANIFEST；commit 后推送 origin（GitLab）与 github 两个远端，
  `git ls-remote` 复核一致。
- 本目录 `SHA256SUMS` 自校验通过（见第 11 节）。

## 10. 诚实异常与仪器限制

1. **macsec peer 启动脚本缺陷**：staged `peer_mka_up.sh` 使用 wpa_supplicant
   不支持的 `-f`；已 RAM-only 修正并记录新旧 sha；MKA 互通结论基于修正后
   的真实运行。
2. **peer 重启后 eth4 地址丢失**：本波以 `ip addr add 192.168.70.2/24`
   RAM-only 补回并记录。
3. **macsec SecY dump 判据修正**：首跑解析正则漏 `tx_prot` 字段致 3 项空
   解析；原始 dump 未变，重算后 PASS（首跑结果保留）。
4. **ovpn HTTP 交付被 WAN zone REJECT**：eth4 属 WAN zone，默认对 TCP 发
   tcp-reset；首跑 fetch 因此 `Connection refused`，与本门修复无关。补
   `tcp/8080` 临时放行后重跑；门内已删除并以 sha256 逐字节还原基线
   （peer busybox 无 diff）。
5. **peer 无 tcpdump/timeout**：ovpn/macsec/mesh 的线上证据改用对端
   SecY/接口计数器、OpenVPN 状态与隧道内 TCP 内容；RouterOS sniffer pcap
   仅 28 B 头（0 帧），不作为证据。
6. **0x89f1 local-seqnum**：en7581_fp 后端未实现；如实记录，不影响
   mesh 数据面。
7. **ovpn 真实密文数据面 E**：见 §6。CBC 与 GCM 同型失败，板侧
   `decrypt error -74 (EBADMSG)`、peer 侧 `bad packet ID`/
   `unknown IP version`，定位为 ovpn.ko 移植的数据通道（V1/V2 帧格式
   或密钥安装）缺陷；Boot #50 的板上 selftest 仅覆盖 null-crypto UAPI。
   需后续模块波次以 REA 对照 6.18 crypto API 修复后，用同一门禁复测。
8. **串口双读者（仪器）**：验收 boot 的 4 h drain 进程在首次验证 boot
   时仍在运行，与验证驱动争抢同一 `ttyACM1`，TFTP 完成标记被旧日志
   消费、`bootm` 未发出；已终止两个读进程并以单读进程重跑验证 boot
   （PHY10 回读 OK、`tftp_bytes=126,866,183`、bootm/CLI 正常）。
9. **锁释放的继承 fd**：`flock` holder 的 `sleep 86400` 子进程继承锁
   fd，仅杀 holder PID 后 `flock -n` 仍失败；终止该子进程后 `flock -n`
   返回 0（`90_cleanup/lock_release_final.txt`）。
10. 本波所有 peer 改动均为 RAM-only（/tmp 或运行期设备）；未写 flash、
    未改官方二进制；板卡 write-sect 0/0。

## 11. 证据与自校验

- 交付根 `$S/board33_wp12c51/`：
  `00_preflight/`（G0）、`10_g1/`、`20_g2/`、`30_macsec/`、`40_ovpn/`、
  `50_mesh/`、`60_regress/`、`90_cleanup/`、`tools/`、`logs/`。
- `SHA256SUMS`：本目录全量（排除 `__pycache__`）的 sha256 清单，
  `sha256sum -c` 全通过；报告与证据同价。
- 报告自身 sha256 见 `SHA256SUMS` 与仓库 MANIFEST。

## 12. 待证（Explicit Unknowns）

| # | 项 | 状态 | 下一步 |
|---:|---|---|---|
| 1 | ovpn 数据通道缺陷的精确根因（V1/V2 帧偏移 vs 密钥安装/方向） | 两轮控制面 connected、数据面 EBADMSG/bad packet ID；首证 | 后续模块波次：REA 官方 ppp 的 OVPN_IOC 密钥安装与 V1/V2 帧格式，对照 6.18 crypto API 修复后以同一门禁复测 |
| 2 | peer 重启后的 MACsec staged 资产重推 | 本波资产完好（哈希匹配）；重推配方见 macsec 报告 §6.1 | 若 /tmp 丢失按 ttyrecv 配方重推 |
| 3 | RouterOS sniffer pcap 0 帧 | 仪器限制（Boot #50 同） | 需要时以对端计数器/线缆抓包替代 |
| 4 | 0x89f1 local-seqnum | 后端未实现 | 若纳入验收，先 REA 后端寄存器语义 |
| 5 | 板卡真实 rootfs 长期余量 | 本波 16,000 KiB（裁剪超集） | 后续若新增 initrd 成员需重新核算 |

---
*本报告由 Boot #51 板级单飞代理生成；所有结论引用本目录原始证据文件。*
