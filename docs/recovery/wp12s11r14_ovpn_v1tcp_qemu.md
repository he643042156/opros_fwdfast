# ovpn V1 + TCP 数据面 QEMU 预验证（P1-#1 / S-5）

- 文档 ID：`OVPN-V1TCP-QEMU-20261207`
- 日期：2026-12-07（服务器 `ax3lab` 本地时间 CST）；波次：ovpn V1+TCP QEMU 预验证
- 边界声明：**零上板、零继电器/串口/TFTP/板锁操作；官方 rootfs/NPK/`/nova/*` 零修改；冻结模块源码零修改；未做任何 git 操作。** 服务器侧官方文件只读；试验资产全部在
  `$S/ovpn_v1tcp/` 与 `/tmp` 暂存，容器网络地址为运行期临时配置并在收尾时删除。
- 路径别名：
  - `$S = /home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod/realdevice_merge/staging/wp12`
  - `$D = $S/ovpn_v1tcp`（本波交付根）
  - `$K = /home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev`
  - `$R = /home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod`（正式模块目录 `$R/ovpn`）
  - REA 语料：`$P = /home/free/xg-040g-md/fwdfast_rea/work/pseudocode/bndl__ppp__lib__modules__5.6.3__misc__ovpn/functions`

---

## 0. 结论摘要

| 行 | 组合 | 判定 | 关键证据 |
|---|---|---|---|
| a | **V1 + CBC / UDP** | **PASS** | `qv1c` 会话；PUSH_REPLY 无 `peer-id`；双向 true-ciphertext（opcode 6 双向 20/12 帧）；双向 ICMP 5/5；隧道 HTTP 200（29 B marker）；0 EBADMSG；CLI/抓包/transcript 齐全 |
| b | **V1 + GCM / UDP** | **PASS** | `qv1g` 会话；普通 AES-256-GCM；opcode 6 双向 29/17 帧；双向 ICMP 5/5；HTTP 200；0 EBADMSG |
| c | **V2 + CBC / TCP** | **FAIL** | 控制面/会话建立、TX 正常（peer 解密出 5 个 ICMP 请求并回 5 个应答）；模块 RX 恒为 0；kprobe：每帧 `read_stream→queue_rx→decrypt_worker→decrypt_one`，但 **0 次 `dev_deliver`**；根因见 D-TCP-1 |
| d | **V2 + GCM / TCP** | **FAIL** | peer 对模块 TX 帧报 `AEAD Decrypt error: cipher final failed`（13 次）、fatal 重启；同配置 stock OpenVPN 2.4.7 客户端对照 **PASS**（ping 5/5）；根因见 D-TCP-2 |
| e | **V1 + CBC / TCP** | **FAIL** | RouterOS 官方 CLI 暴露 `protocol=tcp`；V1 会话建立（PUSH_REPLY 无 `peer-id`）、TX 正常（opcode 6 双向 32/30 帧），但 RX 恒 0、ping 0/5；与 c 同一 RX 根因 D-TCP-1 |
| 对照 | V2 + CBC / UDP（非矩阵行） | PASS | 验证 QEMU/peer/CLI/抓包仪器链可用；opcode 9 双向 41/19 帧 |

三个 FAIL 均为**模块侧真实缺陷**，已按 S-10 规则用 REA 对照官方 `ovpn.ko` 行为定位，本波**不修改冻结源码**，以豁免条目 + 可回滚补丁提案形式交付（§5）。无 BLOCKED 行（全部组合均由官方 CLI 实测）。

---

## 1. 运行环境与制品身份

| 项 | 值 / sha256 |
|---|---|
| QEMU | `qemu-system-aarch64` 8.2.2，`-M virt -cpu cortex-a53 -m 2048 -smp 2` |
| 内核制品 | `$K/arch/arm64/boot/Image.gz` **`1d9d8c86f71ce388c4511e8d8bf58f4e6eda9c73440a627c724d943cc1dc25a5`** / 17,089,243 B（#147，未重建） |
| initrd | `$S/mom_impl/ovpn_dataplane/stage/initrd-boot52-k147-ovpnfix-r13.cpio` **`a1e80016912f03b0e9bb8a080f1d5bf80939a91935428e9589b02ecbf61a0921`** / 109,750,764 B（Boot #52 生产 initrd，1178 成员） |
| DTB | `$D/qemu/virt-qemu-2g2c.dtb` **`7c1859f68ea7ea73b70d207f0d8b630ec03554ceec5218d3190d0fdc2e049d14`** / 7,680 B |
| ovpn.ko（initrd 内双路径） | **`ea47284c0c77d74b0b71c4da5ac93868b5945a5505550b001db3286c5bbcde5f`** / 511,376 B（客户机内实测 `sha256sum` 双路径一致） |
| 客户机 | RouterOS 7.26beta7，`uname` = `6.18.60 #147 SMP aarch64`；`ovpn` Live；兼容层 `/ros/dev/ovpn` 10:251 在位 |
| 启动参数 | Boot #52 生产 19 模块 `ros.insmod` 串 + `ros.nicup=1 ros.novirtiotest=1 ros.norename=1 ros.ueventinject=1 ros.dbgsh=2222`；slirp `10.0.2.0/24`，SSH hostfwd `127.0.0.1:18996`，dbgsh `127.0.0.1:18995` |
| QEMU 侧抓包 | `-object filter-dump,id=dump0,netdev=mgmt,file=$D/captures/qemu-net.pcap`（947,174 B） |
| CLI 验收面 | 仅官方交互式 CLI（SSH 进 VM，`m2lib.cli`，凭据进程内派生、不落盘）；Linux 侧仅只读观测 |

## 2. 对端（peer）构建

- **OpenVPN 2.4.7 源码**：`https://github.com/OpenVPN/openvpn/archive/refs/tags/v2.4.7.tar.gz`，
  tarball sha256 **`b5965dd08044ae20c5ea58f84fd7e32e2fac2eeaa8ac0c9349931ed4d8bf2a1d`**；
  `autoreconf` 后 `./configure --disable-lzo --disable-lz4 --disable-plugin-auth-pam --disable-pkcs11 --disable-systemd --disable-plugins`。
- **OpenSSL 3.0.13 构建修正**：2.4.7 的 `src/openvpn/openssl_compat.h` 在 OpenSSL 3 下与
  `EVP_PKEY_get_id` 冲突；构建时加 `-DHAVE_EVP_PKEY_ID=1`（仅对端工具，不改本项目任何文件）。
- **宿主二进制动链接版**因无 `CAP_NET_ADMIN` 无法建 tun（`TUNSETIFF: Operation not permitted`），
  最终改为手工静态链接：`gcc -static -o openvpn-static *.o -lssl -lcrypto -ldl -lpthread -lm`，
  产物 **`9fd9353f1146ae6beffb2c6ff1140fbe3a0ae753ec04bbda1f1ec9d24c4b17c7`** / 9,827,176 B。
- **运行位置**：既有特权容器 `xgser`（Debian 12，`security.privileged=true`，`/dev/net/tun` 在位），
  运行期临时地址 `10.114.153.100/24`（收尾已删除）。QEMU slirp 从宿主 netns 经 lxdbr0 访问该地址，
  客户机 CLI 配置 `connect-to=10.114.153.100`。不改容器配置、不重启容器。
- **PKI**：openssl 现场生成（CA / server / client，RSA-2048，EKU serverAuth/clientAuth），
  `openssl verify` OK；证书经宿主 HTTP（10.0.2.2:18080）交付给 RouterOS `/certificate import`
  （ca.crt_0 信任、client.crt_0 带私钥）。
- **V1 测试旋钮**（仅对端、可回滚）：在 `push.c` 的 peer-id 推送处加
  `if (optstr && getenv("OVPN_TEST_NO_PEER_ID")) optstr = NULL;`，使 2.4.7 服务端在客户端
  宣告 `IV_PROTO=2` 时**不推送 `peer-id`**；数据面线格式仍为 2.4.7 原生语义。diff 见
  `$D/peer/ovpn247-v1-knob.diff`；未设置该环境变量时行为与 stock 2.4.7 完全一致（对照行使用 stock）。
  依据：RouterOS ppp 仅在 PUSH_REPLY 收到 `peer-id` 时才调用 `CHANGEIVPROTO(2,peer_id)`（REA ppp
  `0x4cfec` 分支 `FUN_00048544`，`0x48544` 固定 `iv_proto=2`）；不推送 peer-id 即保持 P_DATA_V1。
- **对端抓包**：容器内静态 `pcapcap`（AF_PACKET，libpcap 格式）同时抓 `eth0`（密文线）与
  `tun0`（隧道明文）；`httprec` 仅绑定 `192.168.98.1:8088` 记录请求并回 200+marker。
- **服务器侧配置**：`dev tun`、`topology subnet`、`server 192.168.98.0/24`、`auth SHA256`、
  `ncp-disable`、每行固定 `cipher`（AES-256-CBC / AES-256-GCM）；UDP 端口 1194，TCP 端口 1195。

## 3. 测试矩阵逐行记录

> 会话时间基线：客户机启动 ~09:11 CST；以下时间为服务器 CST。所有 CLI transcript 在
> `$D/transcripts/`，全部 peer 抓包在 `$D/captures/`，peer 日志在 `$D/logs/`。

### 3.1 行 a — V1 + AES-256-CBC / UDP：**PASS**

- CLI：`/interface ovpn-client add name=qv1c protocol=udp port=1194 cipher=aes256-cbc ...`
  add 2.6 s 内完成；`monitor`：`status connected`、uptime 1m3s、`encoding AES-256-CBC/SHA256`、
  `local-address 192.168.98.2`（地址由 ppp 动态添加）。
- 对端：同一会话 `PUSH_REPLY` **不含 `peer-id`**；数据通道 `Cipher 'AES-256-CBC'`；
  `Authenticate/Decrypt packet error` = 0。
- 双向真实密文：eth0 抓包按会话端口分离——旧 stock 会话（peer 端口 41784）opcode 9 共 4 帧，
  止于 09:26:01；**V1 会话（peer 端口 59561）opcode 6 共 32 帧，09:26:04–09:26:23**；
  方向统计 client→server 20 帧、server→client 12 帧。见 `logs/row_a_session_split.txt`。
- 数据面验收：RouterOS→peer ping **5/5**（14–28 ms）；peer→RouterOS ping **5/5**；
  隧道内 `/tool fetch http://192.168.98.1:8088/marker.txt` **code 200 / 1KiB**（文件 29 B）；
  tun0 明文抓包 ICMP echo 8/0 各 10、TCP 10 帧，**HTTP/1.1 200 + `OVPN-V1TCP-MARKER-0123456789`**；
  `httprec` 记录 `192.168.98.2:35994 "/marker.txt HTTP/1.1"`。
- 计数与错误：CLI `RX-BYTE 1209 / TX-BYTE 2573，RX-PACKET 19 / TX-PACKET 27，0 drop/error`；
  客户机 dmesg **0 条 `decrypt error`、0 条 `rx skb is not ready`**。
- Transcript：`transcripts/04_v1_udp_cbc.txt`、`transcripts/05_v1_udp_cbc_recheck.txt`。

### 3.2 行 b — V1 + AES-256-GCM / UDP：**PASS**

- CLI：`name=qv1g protocol=udp cipher=aes256-gcm`；`monitor` connected、`encoding AES-256-GCM/SHA256`。
- 对端：`PUSH_REPLY` 无 `peer-id`；`Cipher 'AES-256-GCM'`；0 条 decrypt 错误。
- 线格式：eth0 **opcode 6 双向 29/17 帧**（无 opcode 9）。
- 双向数据：ping 5/5（两个方向）；fetch **200 / 1KiB / 29 B**；tun0 明文 ICMP 20 帧
  （echo request 10 / reply 10）、HTTP 200+marker；CLI 计数 `272/1024 B，5/11 包，0 drop/error`；
  客户机 dmesg 0/0。
- 结论：V1+GCM 的 AAD 构造（厂商 4 B pid-only）与 OpenVPN 2.4.7 端到端一致，
  数据面文档对“待证 1（V1+GCM AAD 5 B）”的修正在真实链路上成立。
- Transcript：`transcripts/06_v1_udp_gcm.txt`。

### 3.3 行 c — V2 + AES-256-CBC / TCP：**FAIL（模块 RX 缺陷 D-TCP-1）**

- CLI：`name=qv2tc protocol=tcp port=1195 cipher=aes256-cbc`；add 成功，`monitor` connected、
  CBC/SHA256、local 192.168.98.2。
- 控制面正常：对端 TLSv1.3、`PUSH_REPLY ... peer-id 0`（V2 协商）、数据通道 CBC 初始化。
- 发送方向正常：peer 收到并成功解密 client→server **26 个 opcode 9 数据帧**；
  tun0 明文抓到 **5 个 ICMP echo request（type 8）与 5 个 reply（type 0）**，
  证明客户机 TX、peer RX/解密、peer 回包生成全部正常。
- 接收方向失败：RouterOS `RX-BYTE/RX-PACKET = 0`；ping **0/5 timeout**；隧道 fetch 失败；
  peer 已发出 **18 个 opcode 9 数据帧**（server→client）。客户机 `/proc/net/tcp` 对应连接
  `10.0.2.15:47054→10.114.153.100:1195` **rx_queue=0**（数据已被模块从 TCP socket 读走）。
- kprobe（客户机 tracefs，只读观测）：对每个到达的 server 数据帧，
  `ovpn_read_stream` → `ovpn_queue_rx` → `ovpn_decrypt_worker` → `ovpn_decrypt_one`
  各命中，但 `ovpn_dev_deliver` **0 次**；ping 5 帧 → `read_stream/queue_rx/decrypt_worker/decrypt_one/deliver`
  = 5/5/5/5/0。证据：`transcripts/11_tcp_rx_kprobe_confirm.txt`。
  （同一现象在更早的 20 发 ping 突发中同样成立：rd/q/dw/d1 = 20/20/20/20、deliver = 0；
  该次 trace 未单独落盘，仅作旁证，不作为判据。）
- 错误计数：客户机 dmesg **0 条 decrypt error / 0 条 not-ready**（因为 drain 从未执行，
  连“rx skb is not ready”也不会打印）；peer 0 条解密错误。
- 根因（REA 对照）见 §5 EX-OVPN-TCP-RX-DRAIN-01。
- Transcript：`transcripts/07_v2_tcp_cbc.txt`、`transcripts/08_v2_tcp_cbc_recheck.txt`、`transcripts/11_tcp_rx_kprobe_confirm.txt`。

### 3.4 行 d — V2 + AES-256-GCM / TCP：**FAIL（模块 TX 缺陷 D-TCP-2）**

- CLI：`name=qv2g protocol=tcp cipher=aes256-gcm`；add 成功，但旋即 `status: terminating... -
  peer disconnected`，TX 仅 2 包（328 B），RX 0；ping 0/5；fetch 超时。
- 对端：TLS/证书/密钥/PUSH_REPLY（含 `peer-id 0`）全部成功，数据通道 GCM 初始化成功；
  随后对客户机首个数据帧报
  **`AEAD Decrypt error: cipher final failed` → Fatal decryption error → SIGUSR1 restarting**；
  日志内共 13 次，客户机反复重连。
- 线格式：client→server opcode 9 共 12 帧（每次重连的首批数据），server→client 数据 0 帧
  （服务端在解密失败后立即终止会话）。
- **对照实验（关键）**：同一 `tcp-gcm` 服务端配置 + 同一 PKI，改用 stock OpenVPN 2.4.7
  客户端（容器内 `tun1`，127.0.0.1 连接）→ `Initialization Sequence Completed`、
  AES-256-GCM、`ping 192.168.98.1 5/5`、服务端 0 AEAD 错误。证明服务端配置/PKI/传输层正常，
  失败仅由模块 TX 帧构造引起。
- 根因（REA 对照）见 §5 EX-OVPN-TCP-GCM-AAD-02。
- Transcript：`transcripts/10_v2_tcp_gcm.txt`；对照证据 `logs/peer-stock-client-gcm.log`、
  `logs/row_d_aead_errors.txt`。

### 3.5 行 e — V1 + AES-256-CBC / TCP：**FAIL（同一 RX 缺陷 D-TCP-1）**

- RouterOS 官方 CLI **暴露 `protocol=tcp`**（对象打印可见），因此该组合不属 BLOCKED。
- 实验方式：对端切到 `tcp-cbc` + V1 旋钮后，已存在的 TCP 客户端自动重连；对端 `PUSH_REPLY`
  **无 `peer-id`**，确认进入 P_DATA_V1；客户机 `monitor` connected、CBC/SHA256。
- 线格式：eth0 **opcode 6 双向 32/30 帧**（client→server 32，server→client 30；无 opcode 9）。
- 结果：TX 正常（peer 收到并解密 client 帧），但 `RX-BYTE/RX-PACKET=0`、ping **0/5**、fetch 超时；
  与行 c 相同：TCP RX 帧被读入并解密，但从不投递（D-TCP-1）。
- Transcript：`transcripts/09_v1_tcp_cbc.txt`。

### 3.6 对照行 — V2 + CBC / UDP（非矩阵行，仅验证仪器链）：PASS

- `qv2c`：connected、CBC/SHA256、双向 ping 5/5、fetch 200、opcode 9 双向 29+12/17 帧、
  dmesg 0/0。用于证明 QEMU/peer/CLI/抓包链在 UDP 下完整可用。

---

## 4. 证据文件清单

| 类别 | 文件 |
|---|---|
| CLI transcripts | `transcripts/00_cert_setup.txt`、`01_udp_cbc_v2_add.txt`、`03_udp_cbc_v2_data.txt`、`04_v1_udp_cbc.txt`、`05_v1_udp_cbc_recheck.txt`、`06_v1_udp_gcm.txt`、`07_v2_tcp_cbc.txt`、`08_v2_tcp_cbc_recheck.txt`、`09_v1_tcp_cbc.txt`、`10_v2_tcp_gcm.txt`、`11_tcp_rx_kprobe_confirm.txt`、`12_final_identity.txt` |
| peer 密文/明文抓包 | `captures/peer-v1udp-cbc-eth0.pcap`、`peer-v1udp-cbc-tun0.pcap`、`peer-v1udp-gcm-eth0.pcap`、`peer-v1udp-gcm-tun0.pcap`、`peer-tcp-cbc-eth0.pcap`、`peer-tcp-cbc-tun0.pcap`、`peer-tcp-gcm-eth0.pcap`、`peer-v1tcp-cbc-eth0.pcap`、`peer-udp-cbc-eth0.pcap`、`peer-udp-cbc-tun0.pcap`、`qemu-net.pcap`（QEMU filter-dump 全程） |
| 抓包分析 | `logs/capture_analysis.txt`（逐行 opcode/方向/明文计数）、`logs/row_a_session_split.txt`（V1 会话与旧会话按端口分离）、`logs/row_d_aead_errors.txt` |
| peer 日志摘要 | `logs/server_excerpts.txt`（四个服务端日志的会话数/peer-id/错误/cipher 计数）、`logs/peer-server-*.log`、`logs/peer-http-*.log`、`logs/peer-stock-client-gcm.log` |
| QEMU 串口 | `logs/console.log`（241,397 B，#147 启动与 CLI/模块行为） |
| 对端构建 | `peer/ovpn247-v1-knob.diff`、`peer/setup_peer.sh`、`peer/run_peer.sh`、`peer/peerctl.sh`、`peer/pcapcap.c`、`peer/httprec.c`、`peer_src/openvpn-2.4.7/`（静态二进制 sha256 见 `logs/peer-openvpn-static.sha256`） |
| 运行器 | `qemu/run.sh`（含内核/initrd/DTB 三重身份校验与 filter-dump） |

---

## 5. 缺陷分析（REA 为唯一二进制依据）与豁免条目

### 5.1 EX-OVPN-TCP-RX-DRAIN-01 — TCP 数据帧入队后从不 drain/投递

**证据**

1. QEMU（行 c/e）：kprobe 命中原函数（客户机 `/proc/kallsyms` 实测符号地址）：
   `ovpn_read_stream`、`ovpn_queue_rx`、`ovpn_decrypt_worker`、`ovpn_decrypt_one` 逐帧命中，
   `ovpn_dev_deliver` **0 次**；`/proc/net/tcp` 的 ovpn 连接 `rx_queue=0`（模块已读走 TCP 数据）；
   ovpn netdev RX 计数恒 0；ping/fetch 全失败。
2. 恢复源码 `$R/ovpn/ovpn_socket.c`：`ovpn_read_stream()` 把数据帧 `ovpn_queue_rx()` 到
   rx_ring + decrypt workqueue，`ovpn_socket_drain_rx()` 只在 **while 循环正常结束后**调用；
   而循环实际上总以 `if (n < 0) return n;`（EAGAIN，无更多数据）退出，直接返回并跳过 drain；
   其余早退路径（`n==0`、`!skb`、body 读失败、坏长度）同样跳过 drain。
3. 官方 `ovpn.ko` REA `0x102e80`（TCP 分支，state==1）：
   在读取状态机内**同步**调用 `FUN_001016ec`（解密）与 `FUN_001014e0`（投递）；
   该函数的 rx 队列 drain 循环（`LAB_00102f30`）位于 **UDP 分支**（`sock->type != SOCK_STREAM`）
   一侧，TCP 分支不依赖延迟队列，因此不存在“早退漏 drain”问题。
   恢复实现把 UDP 的“队列 + 工作队列 + drain”架构复用到 TCP，但未覆盖早退路径。
4. 该缺陷只影响数据帧（控制帧在 `ovpn_read_stream` 内直接 `ovpn_rx()`），
   与观察完全一致：会话/控制面正常、数据 RX 恒 0。

**豁免条目**

- ID：`EX-OVPN-TCP-RX-DRAIN-01`；级别 **P1（阻断 TCP 行 c/d/e）**；
- 对象：冻结模块 `ovpn.ko`（`ea47284c…`）的 `ovpn_socket.c:ovpn_read_stream`；
- 本波处置：**接受为已知缺陷，不修改源码**（按任务书冻结与“不在本波打补丁”要求）；
- 影响面：所有 TCP 传输的 RX 数据（V1/V2、CBC/GCM）；UDP 路径不受影响（UDP 读路径已在早退前 drain，D-6）。
- 待下一波：按下方补丁提案修复 → 重建模块（注意 `Module.symvers b2d2f7c8…` 纪律）→ 重跑本矩阵 → 上板复核。

**可回滚补丁提案（未应用）**

最小、与现有 UDP 架构一致的修法：把 `ovpn_read_stream` 所有早退集中到统一出口，在返回前调用
`ovpn_socket_drain_rx(s)`（对应厂商 TCP 分支的“读即解密/投递”语义的等价实现）：

```c
static int ovpn_read_stream(struct ovpn_socket *s, int budget, int *budgetp)
{
    int ret = 1;
    while (budget > 0 && *budgetp > 0) {
        ...
        if (!test_bit(OVPN_SOCK_F_ACTIVE, &s->flags)) { ret = -1; goto out; }
        n = kernel_recvmsg(...);
        if (n < 0) { ret = n; goto out; }
        if (n == 0) { ovpn_send_event(s); ret = 0; goto out; }
        ...
        if (!skb) { ovpn_send_event(s); ret = 1; goto out; }
        ...
        if (ret < 0) { kfree_skb(skb); goto out; }
        ...
    }
out:
    ovpn_socket_drain_rx(s);   /* deliver frames decrypted asynchronously */
    return ret;
}
```

> 说明：`drain_rx` 对 `BUSY` skb 采用 `schedule_timeout_uninterruptible(1)` 等待 decrypt worker，
> 与现有 UDP 语义一致；也可选择更贴近厂商的“TCP 分支同步 `ovpn_decrypt_one` + 投递”改法，
> 但改动更大。建议下一波先落最小补丁并做 QEMU 回归。

### 5.2 EX-OVPN-TCP-GCM-AAD-02 — GCM/TCP 发送把 2 字节长度前缀算入 AEAD AAD

**证据**

1. QEMU（行 d）：peer 对模块 TX 数据帧报 `AEAD Decrypt error: cipher final failed` →
   fatal decryption error；同服务端 + stock OpenVPN 2.4.7 客户端对照 ping 5/5、0 错误，
   排除 peer/PKI/配置因素。
2. REA `0x102998`（xmit_prep_gcm）：`uVar12 = hop`（V2=4）；`uVar1 = uVar12 + 2` 当
   `sock->type == SOCK_STREAM`（TCP 前缀 2 B）；写长度后，
   **AAD 指针 `lVar11 = skb->data + uVar10`，其中 V2 时 `uVar10 = prefix - hop = tcp`（=2）**；
   SG0 长度 8（V2 头+pid）。即官方实现**明确把 TCP 长度前缀排除在 AAD 之外**。
3. 恢复源码 `$R/ovpn/ovpn_crypto.c:ovpn_xmit_prep_gcm` V2 分支：
   `aad = pkt; aadlen = 8;`（未加 `tcp`），使 AAD 覆盖 `[2B len][V2 头][pid 前 2B]`，
   且 `dst = aad + 8 + tag`、tag/ciphertext 整体前移 2 B；OpenVPN 2.4.7 服务端剥离长度前缀后
   AEAD 校验必然失败。UDP（tcp=0）与 CBC（SG 从 `pkt+prefix+authlen` 起）不受影响，
   与行 b/c/e 的观测一致。

**豁免条目**

- ID：`EX-OVPN-TCP-GCM-AAD-02`；级别 **P1（阻断行 d）**；
- 对象：冻结模块 `ovpn_crypto.c:ovpn_xmit_prep_gcm`；
- 本波处置：接受为已知缺陷、不修改；UDP GCM（行 b）已 PASS，不受影响。
- 待下一波：修复后重跑行 d，并做 UDP GCM 回归（行 b）确认无回退。

**可回滚补丁提案（未应用）**

```c
-	if (s->iv_proto & 2) {
-		aad = pkt;		/* header + pid */
-		aadlen = 8;
+	if (s->iv_proto & 2) {
+		aad = pkt + tcp;	/* TCP length prefix is transport framing */
+		aadlen = 8;
```

### 5.3 待证 — TCP 半包头/半包体处理与厂商状态机不一致（本波未触发）

- 恢复源码：`if (n < 3) { /* 待证 */ continue; }` 会把已从 TCP 流中取出的 1–2 字节**丢弃**并
  重新按 3 字节头读取，导致流错位；body 读取也未处理短读（`ret < len` 时直接 trim 入队）。
- 厂商 REA `0x102e80`：TCP 分支用 `+0x80`（状态）、`+0x88`（当前写指针）、`+0x90`（剩余字节）、
  `+0x94`（3 B 头缓冲）跨多次 `kernel_recvmsg` 保存半包状态，并在 state==1 时校验/补齐。
- QEMU 抓包显示服务端每帧独立 TCP 段且接收时整帧可用，因此本波未触发；**板级 TCP 不保证
  分段边界，可能触发**。列为待证风险，建议与 EX-OVPN-TCP-RX-DRAIN-01 同批修复时一并处理
  （状态化解析器，或 `MSG_WAITALL` 语义 + 短读重试）。
- 本波未将其计入 FAIL 根因（无 QEMU 触发证据），标记 **待证**。

### 5.4 环境观测（非缺陷）

- RouterOS 客户端在 QEMU slirp 下偶发连接后 ~10 s `nothing received for a while` 自重启
  （UDP/TCP、V1/V2 均可见）；有持续数据后会话稳定（最长 3 min+）。控制行与 PASS 行均出现，
  属 QEMU/slirp 环境节奏，不改变数据面判定；板级 Boot #52 未见该现象。
- 客户机 dmesg 有 2–3 条 `ovpn_socket_write: error sending data -111/-32, dropping`
  （会话拆除/重连时对已关闭 socket 的写），与数据面错误计数无关；本轮所有行
  `decrypt error -74` 均为 0。

---

## 6. 上板复核要点（非 BLOCKED；修复波次后的建议）

本波全部矩阵行均可在 QEMU 执行，无 BLOCKED 行；为避免后续重复劳动，附修复后的上板复核要点：

1. 修复 `EX-OVPN-TCP-RX-DRAIN-01` 与 `EX-OVPN-TCP-GCM-AAD-02`，重建 `ovpn.ko`并跑本 QEMU 矩阵
   全绿（至少 a–e + UDP 对照）。
2. 板级 peer 重建按 `$S/mom_impl/macsec_peer` / `ovpn_dataplane` 档案中的 RAM-only PKI + OpenVPN
   2.4.7 服务端配方（UDP 1194 / TCP 1195、`auth SHA256`）；V1 轮需要“无 peer-id”测试旋钮的
   2.4.7 服务端（或等价的不推送 `peer-id` 的对端），并在 CLI transcript 中记录 PUSH_REPLY。
3. CLI 模板（官方交互式）：
   ```
   /tool fetch url="http://<peer>:8080/ca.crt" ... ; /certificate import ...
   /interface ovpn-client add name=qc connect-to=<peer> port=<1194|1195> mode=ip \
       protocol=<udp|tcp> user=... password=... auth=sha256 cipher=<aes256-cbc|aes256-gcm> \
       verify-server-certificate=no certificate=client.crt_0
   /interface ovpn-client monitor [find name=qc] once
   /ping 192.168.98.1 count=5
   /tool fetch url="http://192.168.98.1:8088/marker.txt" dst-path=m.txt
   /interface print stats where name=qc
   ```
4. 判据：`monitor` connected + 期望 encoding；双向 ICMP 5/5；fetch 200 且内容=marker；
   板 dmesg 0 条 `decrypt error -74` / `rx skb is not ready`；peer 0 条 `bad packet ID` /
   `AEAD Decrypt error`；peer 侧 pcap 的 opcode（V1=6 / V2=9）与协商一致。
5. 回退：恢复上一生产 FIT；模块回退到 `ea47284c…`。

---

## 7. 自校验与遗留

- 本波未上板、未触板锁/继电器/串口/TFTP，未修改官方 rootfs/NPK/`/nova/*`，未修改冻结源码，
  未做 git 操作；容器仅运行期临时 IP 与运行资产（`/root/ovpnpeer`、`/root/openvpn`），
  收尾已停全部进程、删除临时 IP 与容器内运行资产（配方/二进制/抓包均保留在 `$D`）；
  项目 QEMU 已停止，AX3 项目 QEMU（PID 1382）未触碰。
- 所有抓包分析均可用 `$D/peer/analyze_captures.py` 重放；`SHA256SUMS` 覆盖本目录交付文件。
- 遗留：D-TCP-1/D-TCP-2 的修复与回归（下一波）；§5.3 半包状态机待证；QEMU slirp 10 s
  重启节奏的板级差异不阻断。

---

## 附：判定口径

- PASS = 会话建立 + 双向真实密文（peer 侧 pcap 证据）+ 隧道 HTTP 200 + 双方错误计数干净 + CLI transcript。
- FAIL = 上述任一项不成立，且已用 REA/对照实验定位到模块侧根因。
- BLOCKED = 官方 CLI 不暴露组合或环境无法提供对端；本波无。
