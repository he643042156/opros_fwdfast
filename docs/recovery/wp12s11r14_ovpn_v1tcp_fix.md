# ovpn TCP 两处缺陷修复与 QEMU 全矩阵重验证（Wave 2-C）

- 文档 ID：`OVPN-W2C-FIX-20261207`
- 日期：2026-12-07（`ax3lab` 本地时间 CST）；波次：Wave 2-C（修复 + 回归）
- 前置：`$D/qemu_20261207.md`（`OVPN-V1TCP-QEMU-20261207`，sha256 `8d5ffdd9…`）
- **边界声明：零上板；零继电器/串口/TFTP/板锁操作；官方 rootfs/NPK/`/nova/*` 零修改；未做任何 git 操作。** 仅使用自建 QEMU 实例与自建端口/套接字；其他子代理的 QEMU（AX3 PID 1382、mesh_89f1）全程未触碰。源码修改严格限定于上一波已登记的两条豁免（S-7/S-1 程序：逐 hunk 厂商 REA 证据 + 豁免条目 + 独立可回滚补丁）。
- 路径别名：
  - `$D = /home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod/realdevice_merge/staging/wp12/ovpn_v1tcp`
  - `$R = /home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod`
  - `$K = /home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev`
  - `$P = /home/free/xg-040g-md/fwdfast_rea/work/pseudocode/bndl__ppp__lib__modules__5.6.3__misc__ovpn/functions`
  - `$S = /home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod/realdevice_merge/staging/wp12`

---

## 0. 结论摘要

| 行 | 组合 | 判定 | 关键证据 |
|---|---|---|---|
| c | **V2 + CBC / TCP** | **PASS** | PUSH_REPLY `peer-id 0`；opcode 9 双向 37/24；kprobe `rd=19 q=21 dw=19 d1=21 dl=21`（修复前 dl=0）；双向 ping 5/5；HTTP 200+marker；0 EBADMSG |
| d | **V2 + GCM / TCP** | **PASS** | PUSH_REPLY `peer-id 0`；peer `AEAD Decrypt error` **0**（修复前 13）；opcode 9 双向 28/19；双向 ping 5/5；HTTP 200+marker |
| e | **V1 + CBC / TCP** | **PASS** | PUSH_REPLY **无 peer-id**；opcode 6 双向 27/16；双向 ping 5/5；HTTP 200+marker；0 EBADMSG |
| a | V1 + CBC / UDP（回归） | **PASS** | 无 peer-id；opcode 6 双向 25/17；双向 ping 5/5；HTTP 200 |
| b | V1 + GCM / UDP（回归） | **PASS** | 无 peer-id；opcode 6 双向 26/17；双向 ping 5/5；HTTP 200；0 AEAD |
| v2c | V2 + CBC / UDP（Boot #52 基线） | **PASS** | `peer-id 1`；opcode 9 双向 26/17；双向 ping 5/5；HTTP 200 |
| v2g | V2 + GCM / UDP（Boot #52 基线） | **PASS** | `peer-id 1`；opcode 9 双向 26/19；双向 ping 5/5；HTTP 200；0 AEAD |

**7/7 PASS。** 两条豁免 `EX-OVPN-TCP-RX-DRAIN-01`、`EX-OVPN-TCP-GCM-AAD-02` 均已 APPLIED 并标记；上一波 §5.3 的 TCP 半包头/短读问题本轮未触发，仍为**待证**，按任务书未扩改。

---

## 1. 制品身份与环境

| 项 | 值 / sha256 |
|---|---|
| 内核 | `$K/arch/arm64/boot/Image.gz` `1d9d8c86f71ce388c4511e8d8bf58f4e6eda9c73440a627c724d943cc1dc25a5` / 17,089,243 B（#147，未重建；`.version=147`，`UTS_RELEASE=6.18.60`） |
| initrd（本波） | `$D/qemu/initrd-boot52-k147-ovpnfix-w2c.cpio` `a5b5a13dd9e872a1dc4d51a871ea28592410293a947317b1de5b6156a1ab78d8` / 109,751,100 B / 1178 成员 |
| initrd（只读源） | `$S/mom_impl/ovpn_dataplane/stage/initrd-boot52-k147-ovpnfix-r13.cpio` `a1e80016…`（未修改） |
| initrd 替换证明 | `$D/qemu/initrd_w2c_proof.json` `bfeb5272…`：两个 `lib/modules/6.18.60/misc/ovpn.ko`（含 `/ros` 路径）均替换为 `c7f06dab…`；非目标成员逐字节一致；`/init` sha256 `a61e2478…` 不变；解析至 TRAILER 无残留 |
| DTB | `$D/qemu/virt-qemu-2g2c.dtb` `7c1859f68ea7ea73b70d207f0d8b630ec03554ceec5218d3190d0fdc2e049d14` |
| QEMU | 8.2.2；`-M virt -cpu cortex-a53 -m 2048 -smp 2`；slirp `10.0.2.0/24`；本波端口 18970/18971/18973/18975/18976 |
| 客户机 | RouterOS 7.26beta7；`uname` = `Linux ax3-lab 6.18.60 #147 SMP ... aarch64` |
| 新 ovpn.ko | **`c7f06dab5919f807a593888a4bb995298ea6bf74b7ecac87521dfe631f2a3b0b`** / 511,544 B |
| 旧 ovpn.ko | `ea47284c0c77d74b0b71c4da5ac93868b5945a5505550b001db3286c5bbcde5f` / 511,376 B（`$D/build/ovpn.ko.prefix.ea47284c`） |
| 客户机内双路径 | `/ros/lib/modules/6.18.60/misc/ovpn.ko` 与 `/lib/modules/6.18.60/misc/ovpn.ko` 均为 `c7f06dab…`；`lsmod`：`ovpn 45056 1` |
| 构建日志 | `$D/logs/build_20261207.log` `b9929f00…` |
| QEMU 串口日志 | `$D/logs_w2c/console.log` `e95d6344…` |
| QEMU filter-dump | `$D/captures_w2c/qemu-net.pcap` `d9eb3502…` |

对端：OpenVPN 2.4.7 静态二进制重建后 sha256 **`9fd9353f1146ae6beffb2c6ff1140fbe3a0ae753ec04bbda1f1ec9d24c4b17c7`**（与上一波完全一致，9,827,176 B）；容器 `xgser` 运行期地址 `10.114.153.100/24`（收尾已删除）、PKI/配置/抓包工具复用 `$D/peer/`；`pcapcap`/`httprec` 静态重建于 `$D/peer/bin/`。

---

## 2. 厂商 REA 复核（本轮独立重跑，非引用旧结论）

- 目标：官方 `.../rootfs/bndl/ppp/lib/modules/5.6.3/misc/ovpn.ko`，sha256 `e5d94acc00eec860a66e099e9286069362a35178750976b7778ba70ab8ffa2d2`；与语料 `decompile-index.json` 的 `target_sha256` 一致。
- 工具链：`rea/bin/rea` 6.10.1 + `tools/node` v26.13.1 + JDK25 + Ghidra 12.2；analysis_profile `79602b89…`。
- 落盘：`$D/rea_verify/0x102e80.{c,json}`、`0x102998.{c,json}`（本轮 fresh decompile；JSON 内含 evidence_id 与目标哈希）。

| 函数 | 地址/范围 | Evidence ID | 语料 sha256 | 关键结论 |
|---|---|---|---|---|
| `ovpn_socket_read` | `0x102e80-0x103437` | `ev_b1f8229a5a1353d0c3e5181981d4c6bd3502bc69cbec7d154e465917be1b5125` | `192c069b…` | UDP 分支才有 `LAB_00102f30` drain；TCP 分支为 `+0x80/+0x88/+0x90/+0x94/+0xa0` 状态机，`state==1` 内联 `FUN_001016ec`(0x1016ec 解密)→`FUN_001014e0`(0x1014e0 投递，尾部调用 `netif_rx_ni`) |
| `xmit_prep_gcm` | `0x102998-0x102b8b` | `ev_5b9db686e475ca7dd393ed24e7410dce7ac57a7516ad1febe4ee6eab9188cde3` | `f9be9585…` | `hop=4/1`；仅 TCP 时 `prefix=hop+2`；V2 AAD 指针 `skb->data + (prefix-hop) = skb->data + tcp`，SG0 长 8；布局断言 `prefix+4+authsize+plain==skb->len` |
| `FUN_001016ec` | `0x1016ec-0x101a0b` | — | `124d8733…` | 单包解密（key_id 校验/transform） |
| `FUN_001014e0` | `0x1014e0-0x10166f` | — | `f8137a75…` | 投递：`netif_rx_ni`（0x101628）、ping/disconnect magic 处理 |

**与恢复实现的差异映射（即两处修复的判据）**：
1. 恢复 TCP 路径把帧 `queue_rx` 后未在任何早退前 drain → 与厂商“读写状态机内同步解密/投递”语义背离；
2. 恢复 `ovpn_xmit_prep_gcm` V2 用 `aad=pkt`（含 2 B TCP 长度前缀），厂商为 `aad=pkt+tcp`。

---

## 3. 补丁应用记录（独立可回滚）

| 补丁 | 文件 | sha256 | 触及 |
|---|---|---|---|
| `EX-OVPN-TCP-RX-DRAIN-01` | `$D/patches_applied/ex-ovpn-tcp-rx-drain-01.patch` | `0023f176f57430fefe7d9405ddef9ded7e1961c5137603e98c7cac51852503ea` | `ovpn_socket.c:ovpn_read_stream` 早退统一 `rc/goto out`，`out:` drain |
| `EX-OVPN-TCP-GCM-AAD-02` | `$D/patches_applied/ex-ovpn-tcp-gcm-aad-02.patch` | `b442301ef58a26d3f66e8a0a5efd0afd1bafd79eecb3b599c106f7a5a570469c` | `ovpn_crypto.c:ovpn_xmit_prep_gcm` V2 `aad=pkt+tcp` |

源码 before → after：

| 文件 | before | after |
|---|---|---|
| `$R/ovpn/ovpn_socket.c` | `ba3c8624de0bf038b9f351520add6c540114eab72828a3931bbdeebaaffd37f1`（24,661 B） | `72181154f8367a02854684e9d66d5a0946a3ed88de2ae710ca7b12211f2b4a54`（25,044 B） |
| `$R/ovpn/ovpn_crypto.c` | `289ea7fb91419d62b3f02534ac44afa48c72acb04391aaeb99e0aace45dfaa73`（23,720 B） | `881c1f84bb8e1655fef27f6b71ebbed3d5a7e0ca3ce7aa0fb331a328671d9b3f`（23,972 B） |

- 回滚副本：`$D/patches_applied/pre/`（逐字节等于 before 哈希）。
- 应用/回滚自校验：在临时目录用 `patch -p1` 应用两补丁后，两文件哈希**精确等于**线上 after 哈希；`patch -R -p1 --dry-run` 两条均通过。
- 补丁内容未触碰 `n < 3` 半包头分支、未触碰 UDP 读路径、未扩改任何其他逻辑。

**豁免状态**：两条均已在 `$D/exemptions_20261207_APPLIED.md`（本文档同批复核）标记 **APPLIED**，含 before/after、验证结果与回滚步骤。

---

## 4. 构建记录（#147，symvers 纪律）

- 工具链：`/home/free/openwrt-ppe-nss/staging_dir/toolchain-aarch64_cortex-a53_gcc-14.4.0_musl`（OpenWrt GCC 14.4.0）。
- 命令（绝对路径，先 clean 后构建）：
  ```
  make -C $K ARCH=arm64 CROSS_COMPILE=aarch64-openwrt-linux-musl- M=$R/ovpn clean
  make -C $K ARCH=arm64 CROSS_COMPILE=aarch64-openwrt-linux-musl- M=$R/ovpn modules -j8
  ```
- 构建日志显示 **8 个 `CC [M]`**（6 个模块源文件 + `ovpn.mod.o` + `.module-common.o`）、`LD [M] ovpn.o`、`MODPOST`、`LD [M] ovpn.ko`；`BUILD_RC=0`。警告仅为：内核构建编译器实例差异（上一波已记录）、`STAGING_DIR` 未定义、`ovpn_netdev.c` 既有未用变量 `iph`；无错误。
- **Module.symvers 纪律**：
  - 构建前备份：`$D/build/Module.symvers.k147.prebuild.bak` = `b2d2f7c81da1dc42e8ec57c07081a56504f136dcf1211a874a24f853e3b2754b` / 565,219 B（另存 `/tmp/w2c_Module.symvers.bak.k147`）；
  - 构建后立即恢复：`$K/Module.symvers` 复核 = `b2d2f7c81da1dc42e8ec57c07081a56504f136dcf1211a874a24f853e3b2754b` / 565,219 B（**PRE=POST**）；
  - 证据：`$D/build/build_record_20261207.txt`。
- 产物：`$R/ovpn/ovpn.ko` **`c7f06dab5919f807a593888a4bb995298ea6bf74b7ecac87521dfe631f2a3b0b`** / 511,544 B；`modinfo`：`license=GPL`、`depends=`（空）、`vermagic=6.18.60 SMP mod_unload aarch64`。
- 依赖检查：`nm -u` = **108** 个未定义符号（与上一波一致），其中 `packet_hook/switch/phy_helper/en7581_fp/bridge2/imq` 引用 **0**；交付装载顺序/依赖不变。
- initrd 重打包：复用上一波字节保真 newc 替换脚本（Boot #52 常量适配版 `$D/qemu/mkinitrd_replace_ovpn_w2c.py` `299c1162…`），仅替换两个 ovpn.ko 成员。

---

## 5. QEMU 重验证矩阵（真实密文、官方 CLI）

### 5.1 逐行结果

> 时间基线：2026-12-07 10:02–10:09 CST（客户机时钟固定为 2026-11-18）。每行：先起 peer（容器内 OpenVPN 2.4.7 + pcapcap eth0/tun0 + httprec 192.168.98.1:8088），再经官方 CLI 建 `ovpn-client`，随后 RouterOS→peer ping、隧道 fetch、peer→RouterOS ping。

| 行 | 会话/协商 | 线格式（peer eth0 pcap） | 隧道明文（peer tun0 pcap） | 计数（RX/TX） | peer 错误 | 判定 |
|---|---|---|---|---|---|---|
| c V2/CBC/TCP | connected，`AES-256-CBC/SHA256`，PUSH `peer-id 0` | op9 c2s/s2c **37/24**，control 20 | ICMP req/resp **10/10**，HTTP 200+marker | 1322 B/22 包；2573 B/28 包 | AEAD 0 / bad-ID 0 / Decrypt 0 | **PASS** |
| d V2/GCM/TCP | connected，`AES-256-GCM/SHA256`，PUSH `peer-id 0` | op9 **28/19**，control 20 | ICMP **10/10**，HTTP 200+marker | 657/10；845/12 | AEAD **0**（修复前 13）/ bad-ID 0 | **PASS** |
| e V1/CBC/TCP | connected，`AES-256-CBC/SHA256`，PUSH **无 peer-id** | op6 **27/16**，control 23 | ICMP **10/10**，HTTP 200+marker | 790/12；1317/15 | AEAD 0 / bad-ID 0 | **PASS** |
| a V1/CBC/UDP | connected，CBC，PUSH 无 peer-id | op6 **25/17**，control 20 | ICMP **10/10**，HTTP 200+marker | 709/11；873/12 | AEAD 0 / bad-ID 0 | **PASS** |
| b V1/GCM/UDP | connected，GCM，PUSH 无 peer-id | op6 **26/17**，control 20 | ICMP **10/10**，HTTP 200+marker | 709/11；777/11 | AEAD 0 / bad-ID 0 | **PASS** |
| v2c V2/CBC/UDP | connected，CBC，PUSH `peer-id 1` | op9 **26/17**，control 36 | ICMP **10/10**，HTTP 200+marker | 709/11；1103/13 | AEAD 0 | **PASS** |
| v2g V2/GCM/UDP | connected，GCM，PUSH `peer-id 1` | op9 **26/19**，control 36 | ICMP **10/10**，HTTP 200+marker | 709/11；1295/15 | AEAD 0 / bad-ID 0 | **PASS** |

- 双向 ICMP 口径：RouterOS `/ping 192.168.98.1 count=5` 均 5/5；容器 `ping 192.168.98.2 -c 5` 均 5/5；tun0 抓包 echo request/reply 各 10（两方向合计）。
- 隧道 HTTP：`/tool fetch http://192.168.98.1:8088/marker.txt` 均 `code 200`，tun0 明文含 `OVPN-V1TCP-MARKER-0123456789`，peer `httprec` 日志均记录 `192.168.98.2:<port> "/marker.txt HTTP/1.1"`。
- 全矩阵客户机 dmesg：`decrypt error` **0**、`rx skb is not ready` **0**；QEMU 串口/内核日志无 `WARNING/BUG/Call trace/oops`。仅有会话拆除/重连期 `ovpn_socket_write: error sending data -111`（与上一波相同的非缺陷噪声，不影响数据面）。
- peer 侧快照汇总：`$D/logs_w2c/peer_checks_w2c.txt`（逐行 AEAD/bad-ID/Decrypt 计数、PUSH_REPLY、cipher 初始化次数）。

### 5.2 行 c（RX drain）kprobe 证据

- 安装：`$D/transcripts_w2c/02_row_c_kprobe_install.txt`（`p:rd ovpn_read_stream`、`p:q ovpn_queue_rx`、`p:dw ovpn_decrypt_worker`、`p:d1 ovpn_decrypt_one`、`p:dl ovpn_dev_deliver`；五符号均于 `/proc/kallsyms` 命中）。
- 数据期计数（`$D/transcripts_w2c/04_row_c_kprobe_counts.txt`）：`rd=19 q=21 dw=19 d1=21 dl=21`；修复前同口径 `dl=0`，**证明投递路径已打通**。
- 时序示例：`rd(ovpn-855) → q → dw/d1(kworker) → dl` 逐帧闭环；`dmesg` 0 错误。

### 5.3 回归结论

- V1/CBC、V1/GCM（UDP）与 V2/CBC、V2/GCM（UDP）全部保持 PASS；
- 行 d 的 GCM/TCP 修复只影响 TCP（`tcp=0` 时 `pkt+tcp==pkt`），V2/GCM/UDP 回归 PASS 直接证明无副作用；
- 行 a/b 的 V1 判定不变（PUSH 无 peer-id，opcode 6），与上一波一致。

### 5.4 环境观测（非缺陷）

- TCP/UDP 首次连接偶发 `could not connect` 后自动重试成功（slirp 时序，上一波已记录）；有数据后会话稳定。
- 结束时移除全部测试客户端；容器临时 IP 与运行资产已删除；本波 QEMU 已停止，其他实例未触碰。

---

## 6. R-08 Windows 镜像同步

- 目标：`E:\project\ipq_router\XG-040G-MD\fwdfast\fwdfast_kmod\ovpn\`
- 方式：服务器 `$R/ovpn` 单向 tar 管道 → Windows 镜像（仅源码与 `tools/` 用户态自检工具；**无 `.o/.ko/.cmd/Module.symvers` 等构建产物**）。
- 校验：11 个文件逐文件 sha256 **0-diff**（`Kbuild`、`Makefile`、`ovpn.h`、6 个 `.c`、`tools/ovpn_selftest{,.c}`）；同步后关键源哈希：`ovpn_socket.c=72181154…`、`ovpn_crypto.c=881c1f84…`。
- 同步明细可复现：`sha256sum` 双端比对（见 §8 文件清单与父会话记录）。

---

## 7. 上板复核 Runbook（下一波，RAM-only）

> 前提：板级 peer 按 `$S/mom_impl/ovpn_dataplane` / `macsec_peer` 档案配方重建（OpenVPN 2.4.7，UDP 1194 / TCP 1195，`auth SHA256`，`ncp-disable`）；V1 行需“不推送 peer-id”的 2.4.7 服务端（`OVPN_TEST_NO_PEER_ID=1` 旋钮或等价物）。以下命令均为官方交互式 CLI。

### 7.1 PKI 导入（每板启动一次）
```
/tool fetch url="http://<host>:<http_port>/ca.crt" dst-path=ca.crt
/tool fetch url="http://<host>:<http_port>/client.crt" dst-path=client.crt
/tool fetch url="http://<host>:<http_port>/client.key" dst-path=client.key
/certificate import file-name=ca.crt passphrase=""
/certificate import file-name=client.crt passphrase=""
/certificate import file-name=client.key passphrase=""
/certificate print
```
判据：`ca.crt_0`（T）、`client.crt_0`（KT）各 1；私钥导入 1。

### 7.2 行 c — V2 + CBC / TCP（RX drain）
```
/interface ovpn-client add name=bc_tcp connect-to=<peer> port=1195 protocol=tcp mode=ip \
    user=<u> password=<p> auth=sha256 cipher=aes256-cbc \
    verify-server-certificate=no certificate=client.crt_0
:delay 4s
/interface ovpn-client monitor [find name=bc_tcp] once
/ping 192.168.98.1 count=5
/tool fetch url="http://192.168.98.1:8088/marker.txt" dst-path=m_c_tcp.txt
/interface print stats where name=bc_tcp
/interface ovpn-client remove [find name=bc_tcp]
```
判据：`status connected`、`AES-256-CBC/SHA256`；双向 ping 5/5（含 peer 侧 `ping 192.168.98.2 -c 5`）；fetch 200+marker；RX-PACKET 明显 >0；peer eth0 opcode 9、tun0 ICMP/HTTP；0 EBADMSG。

### 7.3 行 d — V2 + GCM / TCP（AAD）
```
/interface ovpn-client add name=bc_gcm connect-to=<peer> port=1195 protocol=tcp mode=ip \
    user=<u> password=<p> auth=sha256 cipher=aes256-gcm \
    verify-server-certificate=no certificate=client.crt_0
:delay 4s
/interface ovpn-client monitor [find name=bc_gcm] once
/ping 192.168.98.1 count=5
/tool fetch url="http://192.168.98.1:8088/marker.txt" dst-path=m_d_tcp.txt
/interface print stats where name=bc_gcm
/interface ovpn-client remove [find name=bc_gcm]
```
判据：`AES-256-GCM/SHA256`；peer 日志 `AEAD Decrypt error` = **0**（修复前为 13 并 fatal restart）；双向 ping 5/5；fetch 200；opcode 9 双向帧。

### 7.4 行 e — V1 + CBC / TCP
```
/interface ovpn-client add name=v1_tcp connect-to=<peer> port=1195 protocol=tcp mode=ip \
    user=<u> password=<p> auth=sha256 cipher=aes256-cbc \
    verify-server-certificate=no certificate=client.crt_0
:delay 4s
/interface ovpn-client monitor [find name=v1_tcp] once
/ping 192.168.98.1 count=5
/tool fetch url="http://192.168.98.1:8088/marker.txt" dst-path=m_e_tcp.txt
/interface print stats where name=v1_tcp
/interface ovpn-client remove [find name=v1_tcp]
```
判据：peer PUSH_REPLY **不含 `peer-id`**；peer eth0 opcode **6** 双向；双向 ping 5/5；fetch 200；0 EBADMSG。

### 7.5 UDP 点检两行（回归锚点）
```
# V2 + CBC / UDP
/interface ovpn-client add name=udp_cbc connect-to=<peer> port=1194 protocol=udp mode=ip \
    user=<u> password=<p> auth=sha256 cipher=aes256-cbc \
    verify-server-certificate=no certificate=client.crt_0
:delay 4s
/interface ovpn-client monitor [find name=udp_cbc] once
/ping 192.168.98.1 count=5
/tool fetch url="http://192.168.98.1:8088/marker.txt" dst-path=m_udp_cbc.txt
/interface ovpn-client remove [find name=udp_cbc]

# V2 + GCM / UDP
/interface ovpn-client add name=udp_gcm connect-to=<peer> port=1194 protocol=udp mode=ip \
    user=<u> password=<p> auth=sha256 cipher=aes256-gcm \
    verify-server-certificate=no certificate=client.crt_0
:delay 4s
/interface ovpn-client monitor [find name=udp_gcm] once
/ping 192.168.98.1 count=5
/tool fetch url="http://192.168.98.1:8088/marker.txt" dst-path=m_udp_gcm.txt
/interface ovpn-client remove [find name=udp_gcm]
```
判据：PUSH 含 `peer-id`（V2）、opcode 9 双向；双向 ping 5/5；fetch 200；0 EBADMSG。如需 V1/UDP 附加点检，对 peer 加 `OVPN_TEST_NO_PEER_ID=1` 后重复并改 cipher。

### 7.6 行 c 板级 kprobe（可选，判 RX 投递）
```
mount -t debugfs none /sys/kernel/debug 2>/dev/null
cd /sys/kernel/debug/tracing
echo 0 > tracing_on; echo > kprobe_events
echo 'p:rd ovpn_read_stream' >> kprobe_events
echo 'p:q ovpn_queue_rx' >> kprobe_events
echo 'p:dw ovpn_decrypt_worker' >> kprobe_events
echo 'p:d1 ovpn_decrypt_one' >> kprobe_events
echo 'p:dl ovpn_dev_deliver' >> kprobe_events
echo 1 > events/kprobes/enable; echo > trace; echo 1 > tracing_on
# 执行 7.2 的 ping/fetch
echo 0 > tracing_on
for e in rd q dw d1 dl; do echo "$e $(grep -c " $e:" trace)"; done
```
判据：`dl` >0 且与 `d1` 同阶（修复前为 0）。

### 7.7 判据与回退
- 板级通过 = 会话 connected + 期望 encoding + 双向 ICMP 5/5 + fetch 200/marker + 双方 0 错误 + peer pcap opcode 与协商一致 + CLI transcript。
- 回退：恢复上一生产 FIT；模块恢复 `ea47284c…`（511,376 B）；源码回退 `patch -R` 至 `ba3c8624…`/`289ea7fb…` 后按 symvers 纪律重建。

---

## 8. 自校验与遗留

- 本波无上板/继电器/串口/TFTP/板锁；无 git；官方 rootfs/NPK/`/nova/*` 未修改；仅改 `$R/ovpn` 两文件。
- 本波 QEMU（pid 117054）已停止；AX3 QEMU（PID 1382）与他代理 mesh QEMU 未触碰；自建 cert HTTP 服务（18082）已停止；容器临时 IP/运行资产已移除。
- 交付文件哈希总表：`$D/SHA256SUMS_w2c`（覆盖本波新增/修改的交付文件；上一波 `SHA256SUMS` 未改动）。
- **遗留 待证**：TCP 半包头/短读状态机（上一波 §5.3）本轮 QEMU 未触发、未修复；板级若暴露，按 S-10 先 REA 再立新豁免，不在本波扩改。
- 非缺陷噪声：QEMU slirp 首次连接重试、`ovpn_socket_write -111`（会话拆除期），均与数据面判定无关。

---

## 9. 本波交付文件（关键项）

| 文件 | sha256 |
|---|---|
| `$D/fix_20261207.md`（本文） | 见 `SHA256SUMS_w2c` |
| `$D/exemptions_20261207_APPLIED.md` | 见 `SHA256SUMS_w2c` |
| `$D/patches_applied/ex-ovpn-tcp-rx-drain-01.patch` | `0023f176…` |
| `$D/patches_applied/ex-ovpn-tcp-gcm-aad-02.patch` | `b442301e…` |
| `$D/patches_applied/pre/ovpn_socket.c` / `ovpn_crypto.c` | `ba3c8624…` / `289ea7fb…` |
| `$D/qemu/initrd-boot52-k147-ovpnfix-w2c.cpio` | `a5b5a13d…` |
| `$D/qemu/initrd_w2c_proof.json` | `bfeb5272…` |
| `$D/qemu/run_w2c.sh` | 见 `SHA256SUMS_w2c` |
| `$D/build/build_record_20261207.txt` | 见 `SHA256SUMS_w2c` |
| `$D/build/Module.symvers.k147.prebuild.bak` | `b2d2f7c8…` |
| `$D/build/ovpn.ko.prefix.ea47284c` | `ea47284c…` |
| `$R/ovpn/ovpn.ko`（新） | `c7f06dab5919f807a593888a4bb995298ea6bf74b7ecac87521dfe631f2a3b0b` |
| `$D/rea_verify/0x102e80.*` / `0x102998.*` | 见 `SHA256SUMS_w2c` |
| `$D/transcripts_w2c/`（13 份） | 见 `SHA256SUMS_w2c` |
| `$D/captures_w2c/`（7 行 × eth0/tun0 + qemu-net） | 见 `SHA256SUMS_w2c` |
| `$D/logs_w2c/`（console、peer 日志、peer 检查、抓包分析） | 见 `SHA256SUMS_w2c` |
| `$D/peer/bin/`（openvpn-static/pcapcap/httprec） | 见 `SHA256SUMS_w2c` |
| `E:\...\fwdfast_kmod\ovpn\`（R-08 镜像） | 11 文件 0-diff |
