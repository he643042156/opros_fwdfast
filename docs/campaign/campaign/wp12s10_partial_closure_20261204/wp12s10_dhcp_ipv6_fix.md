# wp12s10 S-10 修复波：IT-DHCP-01 / IT-IPV6-01 根因与 QEMU 复验报告

- 文档 ID：`WP12S10-DHCP-IPV6-FIX-20261204`
- 日期：2026-12-04（服务器 ax3lab 本地时间 CST）
- 范围：仅服务器侧 QEMU（自有实例，未上板、未改台账、未 git、未写 flash）。交付物位于
  `$S/partial_closure/`，其中 `$S=/home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod/realdevice_merge/staging/wp12`。
- 依据：用户 S-10（2026-12-04，未知行为先 REA 确认、不得靠猜）、S-5（QEMU 先行）、S-7（数据面五步）、
  R-01/R-10、S-1（冻结模块向官方二进制对齐）。凭据未落盘/未打印；QEMU 按 pidfile 精确 PID 清理。

---

## 0. 结论速览

| 项 | 结论 | QEMU 判据证据 |
|---|---|---|
| **IT-DHCP-01** | **真实缺陷，已修复**。根因在 `packet_hook.ko` 的移植缺口：官方 DHCP 守护进程经 NETLINK 27 group 3 收包，而我们的移植 (a) 包类型注册为 `ETH_P_ALL` 被 6.18 `ptype_head()` 拒绝、(b) 缺厂商 RX UDP tap、(c) `packet_hook_send_raw` 发 L3 且头部 id 字节序错误。三处均按 5.6.3 官方二进制 REA 恢复。 | `status=bound`、lease 表非空、`/log` 出现 assigned/got IP；标准 busybox `udhcpc` 亦获租约；pcap 完整 DISCOVER→OFFER→REQUEST→ACK。见 `wp12s10_evidence/qemu_fixed_gate_transcript.txt`、`qemu_fixed_gate_cleanaddr.txt`。 |
| **IT-IPV6-01** | **非我栈缺陷（环境/判据问题）**。官方语义是 RouterOS 自己的 `DAc` connected 路由（地址以 `IFA_F_NOPREFIXROUTE` 方式下发，内核不会产生 `proto kernel` 前缀路由）；我方栈在 ~1 s 内即出现同一 `DAc` 路由，且 IPv6 数据面 ping6 双向 3/3。原判据"无 connected proto kernel 路由"来自**立即采样竞态**与**对官方语义的误解**；预验证记录的 "nhid 无 dev" 是 grep 过滤掉缩进 nexthop 行的假象。 | CHR：`DAc fd00:91::/64 gateway=ether2`（同会话立即出现）；我方：5 s 采样同一 `DAc`，内核 `fd00:91::/64 nhid … nexthop dev eth0 weight 1`，Linux peer ↔ RouterOS ping6 各 3/3。见 `chr_ipv6_baseline.json` 与 gate transcript。 |
| 回归 | **PASS**。IT-RT-01 静态路由在 #140 仍为真实单播（`nhid … via 10.0.2.2 dev eth1 proto static onlink`），删除后消失；内核无 Oops/BUG/WARNING；packet_hook 正常加载、`/proc/net/ptype` 可见 `0800 packet_hook_rx`。 | `qemu_fixed_gate_transcript.txt` §IT-RT-01/§health。 |
| 新产物 | `packet_hook.ko` = `b6f4d15f…`（1,308,744 B）；修复版 QEMU initrd = `baa01e5f…`；独立回退 patch = `wp12s10_packet_hook_rx_tap.patch`（182 行）。 | §5。 |
| 环境事件 | 共享内核树 `linux-6.18.60-realdev` 的 `Image.gz` 于 **14:14:01** 被并行轨重建为 **#141**（`6b8e4630…`），与受保护 #140（`14d27265…`）不一致。本波从 `board24_wp12c41` FIT 提取 #140 并逐字节校验（`14d27265…`），**全部 QEMU 验证均使用该 #140**；`Module.symvers` 每次构建后恢复并复核为 `8d6da9db…`。建议主 agent 协调共享树状态（详见 §1.3）。 | `hash_manifest.txt`。 |

---

## 1. 环境与身份

### 1.1 QEMU 环境（自有实例）

| 项 | 值 |
|---|---|
| 服务器 | ax3lab，QEMU 8.2.2，`-M virt -cpu cortex-a53 -m 1536 -smp 2` |
| 内核 | `Image.gz` = `14d27265…`（protect #140，`Linux ax3-lab 6.18.60 #140`；本波从 board24 FIT 提取，见 §1.3） |
| initrd（基线） | `/home/free/xg-ros/build/initrd-fp-p0-wp12i.cpio` = `e4a5b7ea…`（官方 7.26beta7 用户态） |
| initrd（修复） | `/home/free/xg-ros/build/initrd-fp-p0-wp12i-dhcpfix4.cpio` = `baa01e5f…`（仅替换 `/ros/packet_hook.ko`，成员清单 1564 项逐项不变） |
| DTB | `/home/free/xg-ros/qemu-xg/virt-qemu-2g2c.dtb` = `7c1859f6…` |
| 网卡 | mgmt=slirp（ether3）+ hp2/hp3 两个 hubport 同一 `hubid=7`（VM 内 L2 线）；ether1/ether2=hub 口，ether3=管理口 |
| 端口 | SSH 22094 / dbgsh 22022 / HTTP 22090 / telnet 22093 / WinBox 22091（与其它实例不冲突） |
| 预载 | `ros.insmod=/packet_hook.ko,/xt_misc.ko`（无 bonding 预载） |
| 清理 | launcher `wp12s10d6/compat/run_compat.sh` 按 pidfile 精确 PID 停止；serial-hold 按 PID 停止 |

### 1.2 CHR 官方基线环境（自有实例）

- 镜像 `/home/free/xg-ros/qemu-xg/m3b/artifacts/chr726-unpacked/chr-7.26beta7-arm64.img` = `c814fa30…`，
  UEFI 启动，`-M virt -cpu cortex-a53 -m 1024 -smp 2`；mgmt=slirp（ether3）+ hp2/hp3 hubport（`hubid=8`）。
- 端口 SSH 22194 / HTTP 22190；串口控制台经 `serial-hold.py`。
- 镜像内内核身份（从 p1 FAT 的 `EFI/BOOT/BOOTAA64.EFI` 字符串读出）：
  `Linux version 5.6.3 (gitlab-runner@cicd-a13.mt.lv) (gcc 16.2.0) #2 SMP Thu Nov 19 12:30:17 EET 2026`
  （`wp12s10_evidence/chr_kernel_identity.txt`）。用户态与 wp12i 同源（7.26beta7，build 2026-11-19 12:13:35）。

### 1.3 内核树身份事件（重要，非本波改动）

- 本波开始时可确认：13:12 启动的并行 `wp12s10-fix` 实例仍按 `KERNEL_SHA=14d27265…` 通过身份检查。
- 14:14:01，`$K/arch/arm64/boot/Image.gz` 变为 `6b8e4630…`；`vmlinux` 为 `#141 SMP Fri Dec 4 14:13:49 CST 2026`
  （另一并行轨的构建，非本波；本波的唯一构建是 14:49 之后的三次 `M=packet_hook modules`，不生成 Image.gz）。
- 受保护 #140 已不在任何 `Image.gz` 文件中。本波从 `board24_wp12c41/build/xg-md-fwdfast-p0-wp12c41-mem.itb`
  （FIT kernel 子镜像 17,210,138 B）用 `dumpimage -T flat_dt -p 0` 提取，SHA-256 =
  `14d272659463982a4a84d2da1a46055e3d69b9bcdd88dd1bd61848d057e92e73`，与受保护值一致；
  存于 `wp12s10_evidence/Image.gz.k140`，本波全部 QEMU 运行均显式指定该文件。
- 本波每次模块构建前备份、构建后恢复 `$K/Module.symvers`，复核均为 `8d6da9db…`（未受 #141 构建影响）。
- **建议**：主 agent 与并行轨核对共享树的 #141 是否为其预期产物；若需恢复 #140，使用上述 FIT 提取件可逐字节还原。

---

## 2. IT-DHCP-01：根因与修复

### 2.1 官方基线（CHR，parity anchor）

拓扑与 prep 波一致：两个 hubport 由 QEMU 内部 hub 形成 L2 线；CHR 上 ether1/ether2 为 hub 口，ether3 为管理口。

1. **官方 DHCP server + client 成对**（server 在 ether2、client 在 ether1，同一 L2 线）：
   - client `status=bound address=192.168.99.150/24 gateway=192.168.99.1 dhcp-server=192.168.99.1`；
   - `/ip dhcp-server lease print detail`：`address=192.168.99.150 mac-address=52:54:00:12:35:03 … status=bound`；
   - `/log`：`dhcp,info s10dhcp assigned 192.168.99.150 …` / `client1 on ether1 got IP address 192.168.99.150`。
2. **官方 client 对 QEMU slirp 外部 server**（ether3）：`client2 status=bound address=10.0.2.15/24 gateway=10.0.2.2`。
3. 证据：`wp12s10_evidence/chr_dhcp_baseline.json`（`/home/free/xg-ros/qemu-xg/wp12s10d6/chr/dhcp.json` 的副本）。

结论：在完全相同拓扑与 QEMU 环境下，官方栈 client/server 均正常；故障被隔离到**我方内核/模块层**，而非用户态或测试方法。

### 2.2 我方缺陷复现（修复前，#140 + wp12i）

- prep 波证据（`partial_closure/qemu_rerun_evidence/IT-DHCP-01.transcript.txt`）：client `status=searching...`、
  lease 表空；同一 boot 的 PPPoE 成对会话 `link established`，证明 L2 通路正常。
- 本波复现并补采内核侧证据（旧 `packet_hook.ko` = `85c8a815…`）：
  - 线上可见 client（MAC `52:54:00:12:35:03`）持续广播 `0.0.0.0.68 > 255.255.255.255.67 BOOTP/DHCP Request`；
    **全程无 OFFER/ACK**（hp2/hp3 pcap）；
  - DHCP server/client 守护进程均存在（`/pckg/dhcp/nova/bin/dhcp`、`dhcpclient`）；
  - server 守护进程 socket：unix 控制 fd、**NETLINK 27 `Groups=0x4`**（fd 6）、**`AF_INET/SOCK_RAW/proto 255`**（fd 7，仅发送）；
  - 客户端发送期间 server 的 netlink socket `Rmem=0`、drops=0、voluntary ctxt switches 基本不变 → **内核从未向 group 3 投递**；
  - `dmesg` 无 Oops/WARN；`/proc/net/ptype` **没有** packet_hook 的包类型处理器。
- 排除项：内核 mainline `raw_v4_match()` 只匹配 `inet_num == iph->protocol`（`net/ipv4/raw.c:119-139`），
  proto 255 的 raw socket **收不到** UDP/67，因此 raw-255 不是收包路径；官方二进制里它只用于发送。

### 2.3 REA 根因链（官方 7.26beta7 / 5.6.3 模块二进制）

**(1) 谁负责 DHCP，收包 API 是什么**

- DHCP 用户态是独立包 `/pckg/dhcp/nova/bin/dhcp`（`dhcpclient` 为其 argv0 别名；32-bit ARM，build 与 wp12i 同源）。
  REA 语境：`work/pseudocode_user/nova__bndl__dhcp/`（target sha256 `72632f72…`）与
  `work/pseudocode_user/ros__lib__libumsg/`（target sha256 `3e177cfd…`）。
- `dhcp` 函数 `0x478bc`（"creating phook"/"creating udp socket"）：
  - `nv::createPacketHookListener(cb, 4)` —— 注册 NETLINK 27 监听（第 2 参数为 **nl_groups 位图 0x4**）；
  - `socket(2, 3, 0xff)` —— AF_INET/SOCK_RAW/IPPROTO_RAW，仅用于**发送** DHCP 应答（IP_HDRINCL 风格）。
- libumsg `nv::PacketHookListener::PacketHookListener`（REA `0x5f0fc`）：
  - `socket(0x10, 3, 0x1b)` = `AF_NETLINK, SOCK_RAW, NETLINK 27`；
  - `bind(sockaddr_nl{.nl_groups = 4, .nl_pid = 0})`；
  - 把 fd 注册进 looper 读回调。
- 内核 netlink 的组号按 `group-1` 位判定（`net/netlink/af_netlink.c:1377-1378`；
  5.6.3 `__netlink_kernel_create` 对 `cfg->groups < 32` 默认 32 组），因此 **`nl_groups=0x4` = group 3**。
- `nv::PacketHookListener::onNetlink`（REA `0x5b66c`）：`recvmsg()` 收到的报文长度减 8，回调事件指针指向
  `{u32 len; u8 data[]}`；数据布局为 **8 字节 {id,0} 前缀 + 帧**。
- dhcp 回调 `0x4b84c`：以事件 `+4` 处的 u32（**原生字节序**的 `id` = ifindex）在 map 中查每接口对象；
  命中后调用 `0x46d5c`，传入 `event+12`（= 帧起始）与帧长。
- `0x46d5c` 的解析（决定性证据）：`ipv4 头 = frame + 0xe`（先有 14 字节 Ethernet 头）、
  `udp dport` 在 `frame+0xe+ihl+2`、校验 IP/UDP checksum、源 MAC 取 `frame+6..0xb`、源/目的 IP 取
  `frame+0x1a/0x1e`。**守护进程期望完整 L2 以太帧**，不是 L3 包。

**(2) 内核侧谁向 group 3 投递**

- 厂商 `packet_hook.ko`（5.6.3；initrd 内 `ros/lib/modules/5.6.3/drivers/net/packet_hook.ko`，sha `84ec3b4b…`；
  REA `work/pseudocode/lib__modules__5.6.3__drivers__net__packet_hook/`）：
  - `init_module 0x122700`：`dev_add_pack` 的 packet_type `.type = 8`（小端 u16，即 `htons(ETH_P_IP)`），
    `.func = packet_hook_rx (0x101488)`；并创建 NETLINK 27。
  - 调用链：`packet_hook_rx 0x101488` → `custom_packet_hook_rx 0x101148` → `thunk 0x101550` →
    `FUN_00101480 0x101480` → **`FUN_0010117c 0x10117c`（UDP tap 本体）**。
  - `0x10117c` 规则（按 UDP 目的端口，小端读）：`0x4300`=67、`0x4400`=68 → `packet_hook_send(3, ifindex, skb)`；
    `0x2e16`=5678(MNDP) → group 2；`0x5150`=20561(RoMON)、payload[1]∈{0,4,5} 且 MAC 头长 0xe → group 1；
    dport 67 且 `skb+0x87 bit1` 时额外 group 5（带 id 高位；语义待证，DHCP 守护进程未订阅 group 5）。
  - `packet_hook_send_raw 0x100de0`（反汇编确认）：当 `skb->mac_header` 有效且
    `network_header - mac_header == 0xe`、且 `dev->features & 0x10`（5.6.3/6.18 均为 `NETIF_F_IPV6_CSUM`）为 0 时，
    **广播起点取 MAC 头（完整 L2 帧）**；否则取网络头（L3）。头部 id 用 **原生存储**
    （`str w22,[x2],#8`，无 byteswap）。
  - 这解释了守护进程的 L2 期望与 group 3 订阅；厂商设计是自洽的。

**(3) 我们移植中的三处缺口（逐项被实验证实）**

| # | 缺口 | 证据 |
|---|---|---|
| 1 | packet_type 注册为 `htons(ETH_P_ALL)`；6.18 `ptype_head()` 对“无 dev、无 af_packet_net 的 ETH_P_ALL”返回 NULL（`net/core/dev.c:630-645`），`dev_add_pack()` 告警并丢弃 → 处理器不存在。 | `/proc/net/ptype` 无 packet_hook 条目；改为 `ETH_P_IP` 后出现 `0800 packet_hook_rx [packet_hook]`。 |
| 2 | RX UDP tap 缺失：`packet_hook_rx` 是空实现，`custom_packet_hook_rx` 只走 fast-path，没有任何 `packet_hook_send(3,…)`。 | kprobe：修复前 DHCP DISCOVER 期间 `packet_hook_rx`/tap 无调用；补上 tap 后 `phrx=12, phtap=12, packet_hook_send_raw grp=0x3=5`。 |
| 3 | `packet_hook_send_raw` 从 `skb->data`（L3）复制且 id 用 `cpu_to_be32`。守护进程按 L2 解析并在 `0x4b84c` 用**原生** id 查表，故全部丢弃。 | 临时监听程序：修复前收到 `n=336`（8+328，L3 负载）；修复 L2 后 `n=350`（8+342，`p12/p13=ff ff` 广播 MAC），守护进程被唤醒但不回包（id 字节序）；修复原生 id 后 `status=bound`。 |

此外，实验还证明：补上 tap 后，自建 NETLINK 27 group-3 监听程序能收到帧，且守护进程的
voluntary context switch 随 DISCOVER 增加（server 195→201，client 113→118），说明“内核→守护进程”的通路
在缺口 2/3 修复前后都能走通；最终故障点收敛到**负载内容与头部字节序**。

### 2.4 修复（S-1 豁免项）

**补丁**：`wp12s10_evidence/wp12s10_packet_hook_rx_tap.patch`（182 行，单文件 `packet_hook/main.c`；原始文件
`main.c.wp12s10.orig` 一并留档，可 `patch -R` 回退）。改动三点：

1. `ph_packet_type.type = htons(ETH_P_IP)`（对齐 `init_module 0x122700` 的 `.data 0x11a888 = 8`）。
2. 新增 `fp_packet_hook_udp_tap()`（对齐 `FUN_0010117c 0x10117c`）：
   - IPv4 + IPPROTO_UDP；解析 UDP 目的端口；
   - dport 67/68 → `packet_hook_send(3, dev->ifindex, skb)`；
   - dport 5678 → group 2；dport 20561 → group 1（payload[1]∈{0,4,5} 且存在 14 字节 MAC 头）；
   - 在 `packet_hook_rx`（ETH_P_IP 接收路径）与 `custom_packet_hook_rx`（bridge2 慢路径）中调用。
3. `packet_hook_send_raw()` 对齐 `0x100de0`：
   - 当 `mac_header` 有效、`network_header - mac_header == ETH_HLEN` 且 `!(dev->features & NETIF_F_IPV6_CSUM)`
     时从 MAC 头开始复制（完整 L2 帧），否则从网络头；
   - 8 字节前缀的 id 改为**原生字节序**（`hdr[0] = group==5 ? id|0x80000000 : id`）。

**S-1 豁免条目**

- **豁免理由**：`packet_hook.ko` 属“冻结的通用层”模块；本次冲突为官方二进制行为（NETLINK 27 group 3 的 DHCP
  tap、L2 负载、原生 id）在我方移植中缺失。逐处证据为 REA `0x10117c`（tap 规则）、`0x100de0`（send_raw 起点/字节序，
  并用 `objdump --disassemble=packet_hook_send_raw` 交叉核对 `str w22,[x2],#8`）、`0x122700`（ETH_P_IP 注册），
  以及 dhcp `0x478bc`/`0x46d5c`、libumsg `0x5f0fc`/`0x5b66c`。
- **影响面**：仅 `packet_hook.ko`。RX 路径新增 IPv4/UDP 端口分发（DHCP→group 3、MNDP→group 2、RoMON→group 1）；
  `send_raw` 的 L2 起点/原生 id 对所有调用者统一生效（bridge2 ARP、addrlist、log、ptp 等），与厂商二进制一致。
  未改 `Image.gz`、bridge2、switch、en7581_fp 或任何其它模块。
- **验证**：QEMU IT-DHCP-01 PASS（RouterOS client 与标准 udhcpc 均获租约）；IT-IPV6-01/IT-RT-01 回归 PASS；
  无 Oops/BUG/WARNING；`Module.symvers` 恢复为 `8d6da9db…`。
- **回退**：`main.c.wp12s10.orig` + 反向 patch；`packet_hook.ko` 旧哈希 `85c8a815…`；initrd 旧哈希 `e4a5b7ea…`。

**构建与打包纪律**

- 构建：`make -C $K M=$W/packet_hook ARCH=arm64 CROSS_COMPILE=aarch64-openwrt-linux-musl- modules`，
  `$K=linux-6.18.60-realdev`，OpenWrt GCC 14.4.0 musl aarch64；vermagic = `6.18.60 SMP mod_unload aarch64`；
  `# CONFIG_MODVERSIONS is not set`。
- `$K/Module.symvers` 构建前备份、构建后恢复，三次构建后复核均为 `8d6da9db…`。
- 新 `.ko`：**`b6f4d15f812e7e6af33368b5f411f5c8224d2a6543be13d41243859763035a76`**（1,308,744 B）。
- initrd：保留 cpio 格式逐项重打包，仅替换 `ros/packet_hook.ko`；`cpio -it` 成员 1564 项与原镜像逐行一致；
  新 initrd = **`baa01e5f29744b0285351d9e52e27880dc709ec3fe03fa8fd075c0723cff2f9d`**（110,092,836 B）。

### 2.5 QEMU 复验结果（修复后）

**A. RouterOS server + RouterOS client 成对（gate 主判据）**

- 配置：pool `192.168.99.100-150`，server 在 ether1，network `192.168.99.0/24` gateway `.1`，
  ether1 地址 `192.168.99.1/24`，client 在 ether2。
- 8 s 后：client `status=bound address=192.168.99.150/24 gateway=192.168.99.1 dhcp-server=192.168.99.1
  primary-dns=192.168.99.1 expires-after=29m53s`；lease `status=bound`，`active-address=192.168.99.150`；
  `/log`：`s10dhcp assigned 192.168.99.150 for 52:54:00:12:35:03 ax3-lab` /
  `client1 on ether2 got IP address 192.168.99.150`。
- pcap（host 侧 hp2）：`0.0.0.0.68 > 255.255.255.255.67 Request` →
  `192.168.99.1.67 > 255.255.255.255.68 Reply` → Request → Reply（完整四步）。
- 证据：`qemu_fixed_gate_transcript.txt`（§IT-DHCP-01，lab 地址仍在 ether1 的首轮，server-id 显示为 10.0.2.15 的
  测试拓扑副产物）与 `qemu_fixed_gate_cleanaddr.txt`（从 ether1 移除 lab 地址后的 parity 运行，server-id 与 CHR 基线
  完全一致为 192.168.99.1）。

**B. 标准 DHCP 客户端（server 侧独立证明）**

- busybox `udhcpc -i eth0`：`broadcasting select for 192.168.99.150, server …`、
  `lease of 192.168.99.150 obtained …, lease time 1800`；lease 表出现 `class-id="udhcp 1.38.0"`。
  （此次运行仍在 lab 地址存在时，server-id 为 10.0.2.15；clean-address 运行已证明 server-id 可正确为 192.168.99.1。）

**C. 修复链的分步证据（写入 transcript 的 kprobe/监听结果摘要）**

| 阶段 | 现象 |
|---|---|
| 旧移植 | `/proc/net/ptype` 无处理器；DISCOVER 无回包；group-3 socket Rmem=0 |
| +ETH_P_IP 注册 | `0800 packet_hook_rx` 出现；kprobe `phrx=12, phtap=12, phsend(grp=3)=5` |
| +RX tap | 自建监听收到 `n=336`（8+328，L3），守护进程被唤醒但不回包 |
| +send_raw L2 | 监听收到 `n=350`（L2，`p12/p13=ff ff`），仍不回包（id 字节序） |
| +原生 id | `status=bound`、lease 安装、日志 assigned/got IP；标准 udhcpc 亦成功 |

### 2.6 板级门禁文本（Boot #42）

前置：使用含修复 `packet_hook.ko`（`b6f4d15f…`）的新 initrd/FIT（内核 #140 不变）；RAM-only、`write-sect=0`；
管理链仅作传输；测试接口保持**单一 IPv4 地址**以避免 server-id 取首地址的副产物。

```
# 1) 对象与地址
/ip pool add name=dhcpfix ranges=192.168.99.100-192.168.99.150
/ip dhcp-server add name=dhcpfix interface=<LAN口/桥> address-pool=dhcpfix disabled=no
/ip dhcp-server network add address=192.168.99.0/24 gateway=192.168.99.1 dns-server=192.168.99.1
/ip address add address=192.168.99.1/24 interface=<LAN口/桥>
/ip dhcp-client add interface=<对端口> disabled=no
# 2) 等待 ≥10 s 后判定
/ip dhcp-client print detail        # PASS: status=bound 且 address 属于 pool
/ip dhcp-server lease print detail  # PASS: 出现对应 MAC 的 status=bound 租约
/log print where topics~"dhcp"      # PASS: "assigned …" 与 "got IP address …"
/ip address print detail            # PASS: 动态地址出现在客户端接口
```

备注：
- 若 LAN 口有多个 IPv4 地址，DHCP `server-id` 取接口首地址（RouterOS 语义），判定以 `status=bound`/lease 为准；
  为与 CHR 基线逐字段对齐，板级测试口只保留 `192.168.99.1/24`。
- 必须确认 `lsmod`/模块清单中的 `packet_hook` 为 `b6f4d15f…` 版本；旧 `.ko` 会复现无租约。
- 桥/VLAN/硬件 offload 路径可能改变包到达内核 tap 的方式，见 §2.7 待证；建议分别测“物理口直连”和“桥接后”两种拓扑。

**板级 initrd 重打包（Boot #42 前置）**：板级 initrd 以 wp12c41 基线（`4df645fe…`，110,252,860 B）为准，
按同一 cpio 逐项替换方式把 `ros/packet_hook.ko` 与 `ros/lib/modules/6.18.60/drivers/net/packet_hook.ko`
两处都替换为 `b6f4d15f…`（QEMU 验证仅用了 wp12i 的根路径副本，其余成员不动）；重打包后登记新的
board initrd/FIT 哈希，再做 G0 身份检查。QEMU 用 wp12i 基线的副本见 §5.1；两者仅打包基不同，模块相同。

### 2.7 待证（IT-DHCP-01）

1. **group 5 tap 语义**：厂商 `0x10117c` 在 dport 67 且 `skb+0x87 bit1` 时额外 `packet_hook_send(5, id|0x80000000)`；
   该位对应的 5.6.3 `sk_buff` 字段未定位（我们已识别 `skb+0x87` 位置但字段语义待证）。DHCP 守护进程
   `nl_groups=0x4` 不订阅 group 5，故不影响本门禁；需要时可再 REA/实验定位。
2. **板级 EN7581 硬件 offload/桥路径**：QEMU 仅验证了 virtio 普通以太口与 bridge2 慢路径调用点；
   真实 switch.ko/en7581_fp 的硬件转发是否仍把 DHCP 广播送入内核 tap，必须 Boot #42 实测（物理口 + 桥接两种拓扑）。
3. **MNDP/RoMON group 2/1 tap 的板级回归**：本次仅实现厂商规则，未做 MNDP/RoMON 功能门禁；预期无回归，
   但应在后续波次抽查 `discover`/RoMON 行为。
4. **多地址接口的 DHCP server-id**：属 RouterOS 配置语义（取首地址），不是缺陷；板级测试用单地址口规避。
5. **udhcpc 运行的 server-id=10.0.2.15**：同上，为 lab 地址在 ether1 时的首地址选择；clean-address 运行已验证正确值。

---

## 3. IT-IPV6-01：根因判定（非栈缺陷）

### 3.1 官方基线（CHR）

- `/ipv6 address add address=fd00:91::1/64 interface=ether2 advertise=no` 后，**同一 CLI 会话**立即打印：
  `DAc dst-address=fd00:91::/64 routing-table=main gateway=ether2 immediate-gw=ether2 distance=0 scope=10 target-scope=5`；
  `/ipv6 address print detail`：`G address=fd00:91::1/64 …`；自动 link-local 的 `DAc fe80::/64` 各口均有。
- 证据：`wp12s10_evidence/chr_ipv6_baseline.json`。
- 限制：CHR 无 shell，无法直接读取 CHR 内核 FIB；RouterOS 自己的路由表是可用 parity anchor。

### 3.2 我方复验（#140，修复后 packet_hook 不影响该路径）

- 相同命令；**立即打印存在竞态**：一次运行立即打印为空、5 s 后出现 `DAc fd00:91::/64 gateway=ether2`；
  另一次运行同会话立即打印已出现（时序相关）。地址/路由在 CLI 返回后约 **0.5–1 s** 内完成下发
  （地址先 `tentative` 约 0.5 s，路由与地址同批出现，不等待 DAD 完成）。
- 内核侧：
  - `inet6 fd00:91::1/64 scope global noprefixroute`（无 `proto kernel` 前缀路由——官方 net 以
    `IFA_F_NOPREFIXROUTE` 下发地址，IPv4 同样如此：`10.0.2.15 peer 10.0.2.0/24 … noprefixroute`）；
  - `fd00:91::/64 nhid 196614 proto static metric 1 pref medium` + 缩进行 `nexthop dev eth0 weight 1`；
    `ip -6 nexthop show` 显示 `id 65543 dev eth0 scope link proto static`。
  - prep 记录中的 “nhid without dev” 是 `grep fd00` 把缩进的 nexthop 行过滤掉造成的**呈现假象**，不是不可用路由。
- 数据面：Linux peer 在另一端 hub 口加 `fd00:91::2/64`：
  - Linux → RouterOS：`ping -6 -c 3 fd00:91::1` = **3/3**；
  - RouterOS → Linux：`/ping fd00:91::2 count=3` = **sent=3 received=3**。
- 证据：`qemu_fixed_gate_transcript.txt` §IT-IPV6-01。

### 3.3 根因判定

1. **采样竞态**：prep 门禁在 `address add` 后约 0.1 s 内读取 `/ipv6 route print`，而我们的用户态路由下发是异步的
   （约 0.5–1 s）；官方 CHR 在本环境更快（<0.1 s），但两者都是同一套路由语义。
2. **判据错误**：门禁期待“kernel connected `proto kernel` 前缀路由”。官方 RouterOS 的地址添加使用
   `IFA_F_NOPREFIXROUTE`（`net` 二进制与 CHR 逐字节相同；我方内核观测到的地址标志即其行为），内核不会自动生成
   `proto kernel` 前缀路由；connected 路由由 RouterOS 自己创建（`DAc`），并以 `nhid + dev` 的
   `proto static` 形式镜像到内核 FIB。官方 CHR 的 RouterOS 路由表同样是 `DAc`，与我们的表一致。
3. **结论**：QEMU 层面 IT-IPV6-01 **不是栈缺陷**，不需要代码修复。原 B4 “peer ping6 0/3”更可能是对端 IPv6 配置/
   拓扑问题（prep 计划 §7 已列为待证），需上板确认对端地址与路由。

### 3.4 判据修订建议（供主 agent/台账）

- QEMU/板级判据改为：
  - `address add` 后 **等待 ≥5 s**；
  - `/ipv6 route print detail where dst-address~"fd00"` 出现 `DAc fd00:91::/64 gateway=<if>`；
  - 如可读内核 FIB，接受 `fd00:91::/64 nhid <n> pref medium` + `nexthop dev <if> weight 1`（或等价 `dev <if> proto static`）；
  - **不再要求** `proto kernel` 前缀路由；不再用“nhid 无 dev”判失败。
- 数据面判据：对端配置同前缀地址后 ping6 双向 3/3。

### 3.5 板级门禁文本（Boot #43）

```
/ipv6 address add address=fd00:91::1/64 interface=<测试口> advertise=no
# 等待 ≥5 s（不要立即读）
/ipv6 route print detail where dst-address~"fd00"
# PASS: DAc dst-address=fd00:91::/64 gateway=<测试口>
/ipv6 address print detail where address~"fd00"
# PASS: G address=fd00:91::1/64，valid=forever
# 对端（peer）在同一 L2：ip -6 addr add fd00:91::2/64 dev <peer口>
/ping fd00:91::2 count=3        # PASS: sent=3 received=3
# 对端 → 板：ping6 fd00:91::1   # PASS: 3/3
```

备注：板级 peer 的 IPv6 地址/路由必须现场确认；历史 0/3 在没有对端配置证据前不得归因于本栈。

### 3.6 待证（IT-IPV6-01）

1. CHR 内核侧 FIB 无法直接观测（无 shell）；本报告以 RouterOS 路由表 + 同源 `net` 的 `NOPREFIXROUTE` 行为为证。
2. 板级 peer 的 IPv6 配置与路由（需现场确认）。
3. 桥接/硬件 offload 下的 IPv6 数据面（与 DHCP 的板级待证同类）。

---

## 4. 回归与健康检查

- **IT-RT-01**：`/ip route add dst-address=10.99.0.0/24 gateway=10.0.2.2` 后内核
  `10.99.0.0/24 nhid 196608 via 10.0.2.2 dev eth1 proto static metric 1 onlink`（真实单播，非 blackhole）；
  `remove` 后 `ROUTE-GONE`。
- **packet_hook 健康**：`/proc/net/ptype` = `0800 packet_hook_rx [packet_hook]` 与 `0800 ip_rcv` 并存；
  `lsmod`：packet_hook 106,496 B、xt_misc、roscompat；`dmesg` 无 Oops/BUG/WARNING。
- **DHCP**：成对 + 标准 udhcpc 均 PASS（§2.5）。
- **IPv6**：`DAc` 路由 + 双向 ping6 3/3（§3.2）。
- 未跑：prep 波的 55 门禁全量回归（超出本波范围）；建议 Boot #42/43 时按 prep 计划 §4.2 的合并子集复核。

---

## 5. 产物、哈希与自校验

### 5.1 产物清单（`$S/partial_closure/`）

| 文件 | 说明 |
|---|---|
| `wp12s10_dhcp_ipv6_fix.md` | 本报告 |
| `wp12s10_evidence/packet_hook.ko.wp12s10-fix` | 修复后模块（`b6f4d15f…`） |
| `wp12s10_evidence/wp12s10_packet_hook_rx_tap.patch` | 独立可回退 patch（182 行） |
| `wp12s10_evidence/main.c.wp12s10.orig` / `.fixed` | 回退基线/修复后源码 |
| `wp12s10_evidence/Image.gz.k140` | 从 board24 wp12c41 FIT 提取的受保护 #140（`14d27265…`） |
| `wp12s10_evidence/Module.symvers.k140.bak` | `8d6da9db…`（构建前备份、构建后恢复并复核） |
| `wp12s10_evidence/qemu_fixed_gate_transcript.txt` | 修复后全新 boot 的 IT-DHCP-01/IT-IPV6-01/IT-RT-01/健康检查完整 transcript |
| `wp12s10_evidence/qemu_fixed_gate_cleanaddr.txt` | 单地址 parity 运行（server-id=192.168.99.1）+ pcap |
| `wp12s10_evidence/qemu_fixed_hp2.pcap` / `hp3.pcap` | QEMU host 侧 hub 口抓包（DHCP 四步） |
| `wp12s10_evidence/chr_survey.json` / `chr_dhcp_baseline.json` / `chr_ipv6_baseline.json` | CHR 官方基线 |
| `wp12s10_evidence/chr_kernel_identity.txt` | CHR 内核 5.6.3 身份字符串 |
| `wp12s10_evidence/rea_citations/*` | 关键 REA 伪代码（packet_hook 0x10117c/0x100de0/0x122700；dhcp 0x478bc/0x46d5c；libumsg 0x5f0fc/0x5b66c） |
| `wp12s10_evidence/hash_manifest.txt` | 身份哈希清单 |
| `wp12s10_evidence/SHA256SUMS` | 本目录自校验清单 |

### 5.2 关键哈希

```
b6f4d15f812e7e6af33368b5f411f5c8224d2a6543be13d41243859763035a76  packet_hook.ko.wp12s10-fix
baa01e5f29744b0285351d9e52e27880dc709ec3fe03fa8fd075c0723cff2f9d  initrd-fp-p0-wp12i-dhcpfix4.cpio (QEMU)
14d272659463982a4a84d2da1a46055e3d69b9bcdd88dd1bd61848d057e92e73  Image.gz (#140, 从 FIT 提取)
7c1859f68ea7ea73b70d207f0d8b630ec03554ceec5218d3190d0fdc2e049d14  virt-qemu-2g2c.dtb
8d6da9db5ce4ff59b5532d0db282842a2d023a1846e6c8a7a08d148c90476b7f  Module.symvers (#140)
e4a5b7ea7f2de47f887ac565b0a9c2303f5a533cda2122c30810d4dc79159bd9  initrd-fp-p0-wp12i.cpio（基线，未修改）
85c8a815610c847da875242d92a57591f5d8fa63f97e5cd59b75d9ef01b5e804  旧 packet_hook.ko（修复前）
```

### 5.3 自校验

```sh
cd $S/partial_closure/wp12s10_evidence && sha256sum -c SHA256SUMS
```

（生成后在本波内执行并通过；详见交付时的命令输出。）

---

## 6. 待证（汇总）

1. group 5 tap 的 `skb+0x87 bit1` 字段语义（不影响 DHCP）。
2. 板级 EN7581 switch.ko/en7581_fp 硬件 offload 与 bridge2 慢路径下 DHCP 广播是否到达内核 tap（物理口/桥接两种拓扑）。
3. 板级 peer 的 IPv6 地址/路由配置（历史 0/3 的环境归因）。
4. 共享内核树 #141（`6b8e4630…`）与受保护 #140 的协调/恢复策略（本波已用 FIT 提取件完成 #140 验证）。
5. MNDP/RoMON group 2/1 tap 的板级功能抽查（本次仅按厂商规则实现，未做功能门禁）。
6. 多地址接口的 DHCP server-id 首地址选择语义（板级门禁用单地址口规避）。

---

## 7. 附件索引（REA 引用）

| 对象 | 函数/地址 | 用途 | 文件（服务器） |
|---|---|---|---|
| packet_hook.ko 5.6.3 | `FUN_0010117c` 0x10117c | DHCP/MNDP/RoMON UDP tap 规则 | `work/pseudocode/lib__modules__5.6.3__drivers__net__packet_hook/functions/0x10117c.c` |
| packet_hook.ko 5.6.3 | `packet_hook_send_raw` 0x100de0 | L2 起点 + 原生 id | `…/0x100de0.c` + `objdump --disassemble=packet_hook_send_raw`（`str w22,[x2],#8`） |
| packet_hook.ko 5.6.3 | `init_module` 0x122700 | `ETH_P_IP` packet_type / NETLINK 27 | `…/0x122700.c` |
| dhcp 7.26beta7 | 0x478bc | createPacketHookListener(cb,4) + raw 发送 socket | `work/pseudocode_user/nova__bndl__dhcp/functions/0x478bc.c` |
| dhcp 7.26beta7 | 0x46d5c | 事件按 L2 帧解析（iph@+0xe） | `…/0x46d5c.c` |
| libumsg | 0x5f0fc | NETLINK 27 + `nl_groups=4` bind | `work/pseudocode_user/ros__lib__libumsg/functions/0x5f0fc.c` |
| libumsg | 0x5b66c | netlink 事件布局（8 字节前缀） | `…/0x5b66c.c` |
| 内核 | `net/core/dev.c:630-645` | 6.18 `ptype_head()` 拒绝无 dev 的 ETH_P_ALL | `$K`（#140 树） |
| 内核 | `net/netlink/af_netlink.c:1377-1378` | netlink group 按 `group-1` 位判定 | `$K` |
| 内核 | `net/ipv4/raw.c:119-139` | raw-255 只匹配协议 255（非收 DHCP） | `$K` |

---

（完）
