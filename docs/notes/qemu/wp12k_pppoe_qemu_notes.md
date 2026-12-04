# wp12k — XG-040G-MD QEMU PPPoE 生命周期实验（里程碑 2）交付

- 日期：2026-12-02（服务器本地 CST）
- 角色：QEMU 里程碑 2（PPPoE-in-QEMU + `XG040G-PPP-LIFECYCLE-001` 复现），
  用户 S-5 指令（“QEMU 先行，通过后再下板复核”）的第一次应用。
- 范围：**仅服务器端**；未上板、未 git、未写 `/srv/tftp`、未重建内核/模块、
  initrd 未变；全部 guest RAM-only。
- `$S=/home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod/realdevice_merge/staging/wp12`
- 运行目录（权威）：`/home/free/xg-ros/qemu-xg/`；本交付副本：`$S/qemu/m2/`
- 结论：**E1 拓扑 WORKING；E2 基线 PASS（10.70.0.100，双向 5/5）；
  E3 Phase 1 REPRODUCED；E4 Phase 2 REPRODUCED；E6 迭代变体 REPRODUCED。
  即：`XG040G-PPP-LIFECYCLE-001` 在 QEMU 中两阶段均复现，确认归档裁定，
  且排除“EN7581 平台/驱动时序专有”假设。**

---

## 0. 结论速览

| 项 | 结果 | 证据 |
|---|---|---|
| E1 双 guest PPPoE 拓扑 | **WORKING** | `m2/evidence/e2b-20261201-230422/`；relay 日志 PADI/PADO/PADR/PADS |
| Peer 方案 | **独立 OpenWrt guest**（PONWRT 6.18.60 内核 Image #0 + rootfs initramfs，rp-pppoe 3.11 kernel-mode + pppd 2.5.4）；RouterOS-on-RouterOS 方案被实验否决 | §2.3–§2.5；`m2/logs/peer-ros-console.log`（内核 panic） |
| E2 基线会话 | **PASS**；实际动态地址 **10.70.0.100/32**；客户端→peer **5/5**、peer→客户端 **5/5**；`ppoefp` 自动加载，`fp_dump` 行 `16 pppoefp_rx [pppoefp]`（与板级 Boot #20 同字符串） | `m2/evidence/e2b-20261201-230422/result.json`（15/15 PASS） |
| E3 Phase 1（错误口令 → PAP AuthNak） | **REPRODUCED**（6/6 签名） | `m2/evidence/phase1-20261201-230619/` |
| E4 Phase 2（官方 CLI 移除已建立 client） | **REPRODUCED**（5/6 规则项；关键单元 fd 未退役、socket fd 正常退役，与板级同型） | `m2/evidence/phase2-20261201-230916/` |
| E6 迭代能力演示 | **REPRODUCED**：地址首次可见后 1.0 s 即移除；PADS→PADT 11.3 s；仍完整复现 | `m2/evidence/phase2fast-20261201-231215/` |
| 对归档裁定的含义 | **CONFIRM（非 revise）**：差异是官方 RouterOS 守护进程与 #140 内核语义在通用 Linux PPPoE peer 下的配对属性，不是板级平台时序 | §7 |
| `/srv/tftp` | 零写入：504/504 文件 path/size/mtime/sha256 全同；canonical sha `b2ee49d5…` 与 wp12j 快照一致 | `m2/evidence/tftp_wp12k_*.txt`；§9 |
| `$K` 身份 | 字节不变（§9 哈希表）；无内核/模块构建 | §9 |
| 凭据 | 交付件 scrub 后残留 **0/0/0**（user/pass/wrong） | §9；`m2/scripts/scrub_creds.py` |

---

## 1. 目标、约束与验收

里程碑 2 目标：在 ax3lab 上用双 guest + 用户态 L2 中继建立 PPPoE 会话，
复现板级 Boot #19/#20 已定性的两阶段生命周期楔死
`XG040G-PPP-LIFECYCLE-001`，以判断其是否可由板级特有的
EN7581 以太网驱动/GSW/QDMA/真实 MAC 时序解释。

硬约束执行情况：

- R-07：全部访问 `ssh -F C:/Users/hwb/.ssh/config ax3lab`。
- 未上板、未接触板卡串口/继电器/管理 CLI。
- 未 git commit/push。
- 未写 `/srv/tftp`（§9 语义快照证明 504/504 文件全同）。
- 未重建内核/模块；`$K` `.config/Image.gz/Image/vmlinux/System.map/
  Module.symvers/.version` 哈希与 wp12i/wp12j 部署身份一致（§9）。
- initrd 原样复用 `e4a5b7ea…`；官方 RouterOS 用户态 payload 零改动。
  里程碑 2 新增的 peer initramfs 是独立文件，不替换官方 initrd。
- guest RAM-only；无 NAND/flash 写入；`write-sect` 语义未涉及（QEMU 使用 mtdram）。
- 观测快路径时不预载 ppp 核心模块（E2/Phase 1/Phase 2 均依赖守护进程自动加载；
  E6 变体因需在建立前 arm 探针而采用板级 Boot #19 式预载，见 §6）。
- 凭据仅进程内读取（`/home/free/real/wp12e/ppp_test_secret.env` 600）；
  peer 的 `pap-secrets` 由一次性内存 HTTP 下发，不落盘；交付件已全量 scrub。

---

## 2. E1 — 双 guest PPPoE 拓扑

### 2.1 拓扑（文本图）

```
VM-A  client（现有 harness 镜像）                  VM-P  peer（独立 OpenWrt guest）
qemu-system-aarch64 -M virt                        qemu-system-aarch64 -M virt
  mgmt: slirp 10.0.2.15 (ether2)                     mgmt: slirp 10.0.2.15 (eth1)
  wan : -netdev socket,connect=127.0.0.1:19030       wan : -netdev socket,connect=127.0.0.1:19031
        -device virtio-net-device, mac …35:01              -device virtio-net-device, mac …35:02
        (RouterOS ether1)                                  (OpenWrt eth0)
                 │                                                  │
                 └──── m2/relay.py（4B 大端长度 + 以太帧，双向转发，
                        PPPoE 发现标签解码，pcap/逐帧日志，可选延迟/丢弃）────┘
```

- QEMU socket netdev 帧协议：`struct.pack("!I", len(frame)) + frame`。
- 中继为纯用户态、无特权、无内核增量；可观测每一帧；端口 19030/19031。
- `relay.py` 同时解析 PADI/PADO/PADR/PADS/PADT 与 Service-Name/AC-Name/
  Host-Uniq/AC-Cookie，作为协议级证据。

### 2.2 关键接口映射发现（E1 调试）

QEMU virt 的 virtio-mmio 枚举顺序与 `-device` 顺序相反：

- 命令行第 1 个 NIC（mgmt，MAC `52:54:00:12:34:56`）→ Linux `eth1` →
  RouterOS `ether2`；
- 命令行第 2 个 NIC（WAN，MAC `52:54:00:12:35:01/02`）→ Linux `eth0` →
  RouterOS `ether1`。

首次将 PPPoE/L2 测试地址配到 `ether2`，实际落在 slirp 管理网段，
ARP/ICMP 全部失败。修正为在 **ether1** 上做 PPPoE/L2 测试后，双向 ping
3/3、relay 上 ARP 出现，L2 打通。

另一发现：RouterOS 启动时会把所有 ethernet 口 MAC 统一为管理口 MAC
（`ether1`/`ether2` 的 `mac-address` 相同，`orig-mac-address` 保留原值）。
为保持 L2 段两端 MAC 不同（板级 client/peer 为不同设备），通过
`/interface ethernet set ether1 mac-address=…` 恢复每口原 MAC：
client `52:54:00:12:35:01`、peer `52:54:00:12:35:02`。

### 2.3 方案 A：RouterOS-on-RouterOS peer（被否决）

按 harness notes 的“先通”方案，在 Guest B（同一 RouterOS 镜像）配置：

```
/ppp profile add name=xg-lab-ac local-address=10.70.0.1 \
    remote-address=10.70.0.100 use-encryption=no
/ppp secret add name=<USER> password=<PASS> service=pppoe profile=xg-lab-ac
/interface pppoe-server server add service-name=xg-lab interface=ether1 \
    default-profile=xg-lab-ac authentication=pap disabled=no
```

（7.26beta7 的正确路径是 `/interface pppoe-server server`；profile 无
`authentication` 参数，认证方式在 server 上；secret 的 `profile` 有效。）

结果：PADI/PADO/PADR/PADS 正常，AC-Name 为 `XG-LAB-AC`（`/system identity`
生效）；服务端 `/log` 记录 `logged in, 10.70.0.100`，`/ppp active` 有会话；
**但服务端从未把 PAP AuthAck 发上线**。客户端 PAP AuthReq 重发 10 次
（3 s 间隔）后 LCP TermReq/PADT。随后：

- 客户端 ppp daemon（pid 784）：R 态，3 s Δstime **+330**、utime +8；
  CLI `/interface pppoe-client print` 20 s 超时；ppp0 残留；`/proc/net/pppoe` 空。
- 服务端 ppp-worker（pid 777）：R 态，3 s Δstime **+369**、utime +7；
  主 ppp（760）S 态。

即：**官方对官方配对在同一 #140 内核上服务端也会楔死**（服务端在 PAP
成功后停止发送），无法充当对照 peer。与里程碑 1 notes §10.3 的预案一致。
证据：`m2/evidence/e2-20261201-222541/`、`m2/evidence/e2-wedge-observed/`、
`m2/logs/relay-wp12k.log/pcap`。

### 2.4 方案 B：独立 OpenWrt peer（采用）

使用 PONWRT 构建产物（非重建、只读复用）：

- 内核：`…/ponwrt/build_dir/target-aarch64_cortex-a53_musl/linux-airoha_an7581/Image`
  14,524,424 B，sha256 `8dc105f2b17d67a3cfdff92a58d43800969582459e7d4fd19c2d448c141a9472`，
  banner `Linux version 6.18.60 … #0 SMP Mon Nov 16 12:20:54 2026`；
  关键配置 `CONFIG_VIRTIO_MMIO/VIRTIO_NET/PCI_HOST_GENERIC/
  SERIAL_AMBA_PL011/PPP=m/PPPOE=m/PPP_ASYNC=m`。
- 用户态：PONWRT `root-airoha`（29 MB，OpenWrt musl）作 initramfs；
  **注意**该内核 `CONFIG_RD_GZIP` 未开，initramfs 必须为未压缩 cpio
  （否则 `rdinit` 找不到，VFS panic）。最终 initramfs：
  `peer-owrt.cpio` 32,821,248 B，sha256 `e7f98a17b4ec7b767a96c9c8bdb5ca220791bea5a19a1c3211d1f9bc7ff687ab`。
- PPPoE 服务器：PON 厂商 rootfs 的 **rp-pppoe 3.11**（aarch64 glibc，
  `pppoe-server` + 依赖库），以 kernel-mode 运行；pppd 用 OpenWrt 的
  **pppd 2.5.4 + /usr/lib/pppd/2.5.4/pppoe.so**（musl），通过 wrapper 显式
  `plugin` 注入（rp-pppoe-server 的 `-q` 指向 wrapper）。
- 启动参数与板级 peer 完全对齐：
  `-k -I eth0 -C XG-LAB-AC -S xg-lab -L 10.70.0.1 -R 10.70.0.100 -N 4`；
  `/etc/ppp/pppoe-server-options`：`require-pap`、
  `lcp-echo-interval 10`、`lcp-echo-failure 3`（与板级 provision 一致）。
- peer initramfs 中的 `/etc/peer-init` 负责：mount proc/sys/devtmpfs、
  按 MAC 识别 `wan=eth0`/`mgmt=eth1`、配置管理口 10.0.2.15、
  从主机一次性 HTTP（slirp 10.0.2.2:18081）取 `pap-secrets`（内存生成，
  不落盘）、insmod 6.18.60 的 slhc/ppp_generic/pppox/pppoe、
  写 options/wrapper、启动服务器、在串口上保留 shell。
- 产物：`$S/qemu/m2/artifacts/peer-owrt.cpio`、`peer-owrt-Image`、
  `peer_user.tgz`；启动脚本 `m2/scripts/run_peer_owrt.sh`、
  `peer_init_openwrt.sh`；串口命令器 `peer_console.py`。

### 2.5 方案 B 过程中的否决项与新发现

1. **厂商 pppd 2.4.5 无 rp-pppoe kernel-mode plugin**：rp-pppoe-server 传给
   pppd 的 `nic-eth0` 被 pppd 2.4.5 判为 unrecognized option，会话立即被
   PADT。改用 OpenWrt pppd 2.5.4 + `pppoe.so` wrapper 后正常。
2. **rp-pppoe 3.11 的 `-d` 不是“前台调试”**：源码 `if (Debug) { dump session
   array; exit(0); }`，因此带 `-d` 会静默退出；服务器默认守护化（`-F`
   关闭守护化），`-X` 额外写 pidfile。
3. **#140 vendor `ppp_generic` 的 server 角色内核 panic（重要旁发现）**：
   在 RouterOS Guest B 内以内核模式运行 rp-pppoe-server 时，首次会话 PPP
   帧触发：
   ```
   Unable to handle kernel paging request at virtual address ffffffa591d29008
   pc : ppp_receive_nonmp_frame+0x98/0x7ec [ppp_generic]
   Call trace: ppp_receive_nonmp_frame ← ppp_receive_frame ← ppp_input
     ← pppoe_rcv_core ← pppoe_rcv ← __netif_receive_skb_one_core
     ← … softirq …（此时 kworker 正在 call_usermodehelper/dup_fd）
   Kernel panic - not syncing: Oops: Fatal exception in interrupt
   ```
   该 panic 使“在 #140 guest 内跑 Linux 内核模式 peer”方案不可用，也是
   一个独立的内核缺陷线索（client 角色未触发；建议后续单独 REA/复现）。
   证据：`m2/logs/peer-ros-console.log`（含已知 `dev_add_pack` WARN 与
   本次 panic）；`m2/evidence/e2b-failed-wedge/`。

---

## 3. E2 — 基线会话（B.2 happy path）

canonical 证据：`m2/evidence/e2b-20261201-230422/`，`result.json` **15/15 PASS**。

| 判据 | 结果 | 证据 |
|---|---|---|
| 会话建立（client RUNNING） | PASS | `a_client_after_wait.txt` |
| 实际动态地址（读得，非硬编码） | **10.70.0.100/32** | 同左；peer `ppp0` peer 10.70.0.100/32 |
| 客户端→peer ping | **5/5** | `a_ping_peer.txt` |
| peer→客户端 ping（OpenWrt 串口） | **5/5**，0% loss | `b_ping_client.txt` |
| `pppoefp` 自动加载（无预载） | PASS | `a_modules.txt`：`pppoefp … pppoe … ppp_generic …` |
| 快路径 handler | **`16 pppoefp_rx [pppoefp]`**（与板级 Boot #20 同字符串） | `a_fp_dump.txt` |
| `/proc/net/pppoe`（client/peer） | 均有会话 | `a_proc_net_pppoe.txt`、`b_peer_state.txt` |
| peer PAP 成功 | `PAP peer authentication succeeded` | `b_peer_state.txt`（pppd 2.5.4 debug log） |
| relay 发现 | PADI/PADO/PADR/PADS 齐全，`AC-Name='XG-LAB-AC'` | `relay_pppoe_window.txt` |
| 基线 daemon 健康 | pid S 态，3 s Δstime 0，CLI ~0.3 s | `a_baseline_spin.json`、`a_cli_timings.json` |
| 凭据 | 零泄漏（scrub 后） | §9 |

该基线证明 harness 承载了完整 B.2 会话/数据面（LCP/PAP/IPCP/双向数据），
后续相位实验有可靠前提。

---

## 4. E3 — Phase 1（错误口令负向对照）

证据：`m2/evidence/phase1-20261201-230619/`。
触发：保留 good session；新增 `ppp-lab-bad`（service xg-lab、ac-name
XG-LAB-AC、keepalive 30、错误口令 = PASS+`Q7`）并 enable。
peer 侧：`rcvd [PAP AuthReq]` → `sent [PAP AuthNak "Login incorrect"]` →
`PAP peer authentication failed` → `sent [LCP TermReq "Authentication failed"]`
→ PADT。

客户端观测（与板级 Boot #19 对照）：

| 观测量 | QEMU（本波） | 板级 Boot #19 |
|---|---|---|
| provider 状态 | pid 737 **R**；3 s Δstime **+2106**、utime +101 | pid 32197 R；+1530、+85 |
| CLI same/fresh print | **8.01 s 超时**（测量上限 8 s） | 5.64 s / 14.17 s 超时 |
| `/ppp active print` | **8.01 s 超时**（上限 8 s） | 14.17 s 超时 |
| `/export terse` | **15.0 s 超时**（496 B 部分输出） | 18.31 s 超时 |
| `pppoe_release` / `ppp_unregister_channel` / `ppp_disconnect_channel` | **1 / 1 / 1** | 1 / 1 / 1 |
| `ppp_release` | **0** | 0 |
| `close_fd` | **0** | 0 |
| `unregister_netdevice_queue` | **0** | 0 |
| `dev_set_mtu` | **0**（无 MTU flush） | 0 |
| `ppp_ioctl` / return | 13 / 13 | （窗口内多次） |
| `register_netdevice` / `register_netdev` | 1 / 1（失败单元懒注册） | 有（T2a） |
| `ppp_input` / `pppoe_rcv` / `pppoe_rcv_core` | 8 / 8 / 8 | 控制帧直通路径 |
| fd 退役 | **无**：good unit fds 8/11 `/ros/dev/ppp` 保留；失败单元 fds 4/14 `/ros/dev/ppp` 亦保留 | 无：7/11 保留；失败单元 12/14 保留 |
| pppN 残留 | **ppp0 + ppp1** | ppp0 + ppp1 |
| `/proc/net/pppoe` | 仅 good session 条目 `00000100 52:54:00:12:35:02 eth0`；失败会话 socket 消失 | 仅 good session `00000100 02:de:ad:be:ef:07 eth1`；失败会话消失 |

判定：**REPRODUCED**。签名 6/6：CLI 楔死、R 自旋、`ppp_release=0`、
单元 fd 未退役、pppN 残留、失败会话 socket 消失（good session 条目保留，
与板级同一状态）。退役链停在 `stop → state 9 → close unit fd → ppp_release`
之前，与归档 REA 一致。

注意：`phase1_result.json` 中 `PROBES_ARMED_ALL` 的 detail 出现的
`ADD_FAIL …` 字符串来自 dbgsh 对 arm 脚本的回显（脚本文本含
`|| echo ADD_FAIL …`），**不是实际失败**；权威判据是
`phase1_kprobe_events.txt` 的 17/17 探针清单与 trace 中实际产生的事件
（`ppp_ioctl=13`、`pppoe_release=1` 等）。同理，`PROC_NET_PPPOE_EMPTY`
是历史检查名，实际语义是“失败会话 socket 消失”；Phase 1 的原始文件显示
good session 条目保留（与板级 Boot #19 相同）。

---

## 5. E4 — Phase 2（官方 CLI 移除已建立 client）

证据：`m2/evidence/phase2-20261201-230916/`。新 boot 先跑 E2 基线
（`e2b-20261201-230855` 15/15 PASS），再执行
`/interface pppoe-client remove [find name=ppp-lab]`。
peer 侧：`rcvd [LCP TermReq id=0x4 "administrator request"]` →
`LCP terminated by peer` → `Connect time 0.5 minutes` → PADT。

| 观测量 | QEMU（本波） | 板级 Boot #20 |
|---|---|---|
| provider 状态 | pid 738 **R**；3 s Δstime **+1984**、utime +116 | pid 1277 R；+578、+39 |
| CLI print | **0.28 s**（快） | 0.16 s |
| `/ppp active print` | **8.0 s 超时**（上限 8 s） | 14.17 s 超时 |
| `/export terse` | **15.0 s 超时**（210 B 部分输出） | 18.18 s 超时 |
| 退役链事件 | `pppoe_release=1`、`ppp_unregister_channel=1`、`ppp_disconnect_channel=1`；`ppp_release=0`、`close_fd=0`、`unregister_netdevice_queue=0`、`dev_set_mtu=0` | 同 |
| fd 退役 | **socket fd 10 `socket:[492]` 消失**；**unit fds 8/11 `/ros/dev/ppp` 保留** | 仅 1 个 socket fd(10) 消失；8/11 保留 |
| pppN 残留 | **ppp0** | ppp0 |
| `/proc/net/pppoe` | **空** | 空 |
| pppoe-client 残留 | 无 | 无 |

判定：**REPRODUCED**。规则项 `unit_fd_not_retired` 为“任一 fd 未退役”的
粗判据，在 Phase 2 因“socket fd 正常退役 + 单元 fd 未退役”而为 false；
按关键 fd 语义（板级报告已作同类修正）实际与板级完全同型：**单元 fd
不退役、无 `ppp_release`、守护进程 R 自旋**。

---

## 6. E5/E6 — 判定、对照与迭代能力

### 6.1 总判定

- Phase 1：**REPRODUCED**（6/6 签名）。
- Phase 2：**REPRODUCED**（关键签名全部成立；见 §5 的规则项说明）。
- 两阶段的事件顺序、退役链计数、fd 状态、残留状态与板级 Boot #19/#20
  **逐项同型**；差异仅在时间尺度与测量上限（§6.2）。

### 6.2 与板级差异（delta）

1. **时间尺度**：QEMU TCG 下 daemon Δstime 与板级不同（+2106/+1984 vs
   +1530/+578 per 3 s），CLI 超时被本波测量上限截断（8 s/15 s vs
   14.17/18.31 s）。判定以事件顺序/计数/状态/fd 为准，与 notes §9.7 一致。
2. **trace 窗口规模**：板级 117/1030 条事件为更长窗口/更全 probe 集；
   本波退役链计数（1/1/1/0/0/0）与板级相同。
3. **peer 环境**：板级 peer 为 OpenWrt rp-pppoe `-k`（另一台设备/内核）；
   本波 peer 为独立 OpenWrt guest（PONWRT 6.18.60 Image #0 + rootfs），
   用户态参数（-k/-C XG-LAB-AC/-S xg-lab/L/R/N、require-pap、echo 10/3）
   与板级一致，但内核构建不同。
4. **client 环境**：内核仍为部署 #140（与板同），但网卡为 virtio-net
   （RouterOS ether1），无 EN7581 eth/GSW/QDMA/PHY。
5. `/proc/net/pppoe`：Phase 1 保留 good session 条目、失败会话消失；
   板级同样保留 good session 条目（`02:de:ad:be:ef:07 eth1`），并非“全空”。
   板级报告中“`/proc/net/pppoe` 空”应理解为失败会话 socket 消失。

### 6.3 E6 迭代能力演示（无内核改动）

变体 `phase2fast`（证据 `m2/evidence/phase2fast-20261201-231215/`）：

- **变化**：不做 E2 全套检查/长驻留；在 CLI 首次看到动态地址后 **1.0 s**
  立即执行官方 `remove`。为能在建立前 arm 模块探针，采用板级 Boot #19
  式 ppp 核心预载（不预载 `ppoefp`）。
- **实际时序**：地址首次可见时动态地址仍带 `INVALID` 标志（provider 尚未
  完成）；relay 上 PADS→PADT **11.3 s**；peer pppd `Connect time 0.2 minutes`。
  板级 Boot #20 的移除发生在完整 G2 套件之后（本波标准 Phase 2 为
  `Connect time 0.5 minutes`），该时序板级难以承受。
- **结果**：REPRODUCED。pid 756 R，3 s Δstime **+2010**、utime +98；
  `/export` 15 s 超时；`pppoe_release=1`、`ppp_unregister_channel=1`、
  `ppp_disconnect_channel=1`；`ppp_release=0`、`close_fd=0`；socket fd 10
  退役、unit fds 8/11 保留；ppp0 残留；`/proc/net/pppoe` 空。
- **意义**：证明 harness 可在无内核改动下执行板级无法承受的时序/序列
  变体；表明 G2 长驻留不是楔死必要条件（在地址可见/INVALID 阶段移除也触发），
  迭代循环（变体 → 观测 → 判定）可用。

---

## 7. 对 XG040G-PPP-LIFECYCLE-001 的含义

- **CONFIRM，非 revise**：归档 REA 的结论（官方 daemon 的 stop 链
  `stop → state 9 → close unit fd → ppp_release` 未被任何官方内核语义输入
  触发；内核侧伪造事件禁止）在 QEMU 中以事件级等价复现。
- 因 client 内核仍为部署 #140、peer 为通用 Linux PPPoE 服务器（无 EN7581
  平台驱动），**“板级 EN7581 驱动/硬件时序专有”假设被排除**；该差异是
  官方 RouterOS 用户态与 #140 内核语义的配对属性。
- harness 成为后续候选迭代平台：任何按归档 REA 方向的候选（用户态停止链/
  事件回调对齐；T2b/T2c/T2d/T1 等官方对齐项）可先在 QEMU 跑 Phase 1/2 与
  fast 变体，再按 R-06 单飞锁上板复核。**内核侧伪造/强制 DELLINK 仍禁止。**
- 收口 handoff 无需修订；若主 agent 认为需要，可在其置信度处追加本波
  QEMU 确认证据（本波不编辑 handoff）。

---

## 8. 风险与未决问题

1. **#140 vendor `ppp_generic` server 角色 panic**（§2.5-3）：独立内核缺陷
   线索；client 角色未触发，不影响本波判定；建议单独 REA/最小复现。
2. **官方对官方（RouterOS peer）不可用**：服务端在同一内核上也会楔死
   （PAP 后停发、R 自旋），不能作为对照；板级 peer 为独立 Linux，故方案 B。
3. **无 ppp_async（#140 部署模块树）**：不能在同一 guest 用 user-mode
   rp-pppoe；方案 B 使用独立 OpenWrt guest 的 kernel-mode。
4. **时间尺度**：TCG 与板级 µs 级时序不可移植；本波结论以事件/计数/状态
   为准；CLI 超时为测量上限，不代表真实完成时间。
5. **relay 日志按 boot 重建**：Phase 1 的 relay pcap 被后续重启覆盖；
   Phase 1 证据以客户端 trace/peer pppd log/fd 表为准（均已留证）。
6. **OpenWrt 内核 `CONFIG_RD_GZIP` 关闭**：peer initramfs 必须未压缩
   （32.8 MB）；变更 peer 内核/rootfs 时需重新确认。
7. **pppd chap-secrets 所有者告警**（rootfs 文件 uid 1000）：
   `require-pap` 下无害；pap-secrets 运行期由 root 创建。
8. **凭据**：交付件已 scrub（user/pass/wrong 残留 0）；pcap 中 PAP 载荷
   以同长度字节替换；`pap-secrets` 仅内存生成/一次 HTTP 下发。
   如实登记：调试期间 peer pppd 日志曾在工作终端显示 PPP 用户名（口令始终
   为 `<hidden>`）；该用户名在全部交付件中已替换为 `<USER>`，最终扫描 0 残留。
9. **平台语义**：本波不涉及 GSW/QDMA/PHY/PON/NAND/LED；QEMU 结论不外推到
   平台驱动行为。

---

## 9. 身份、`/srv/tftp` 与自检

### 9.1 `$K` 与 initrd（波前=波后）

| 对象 | 大小 (B) | SHA-256 |
|---|---:|---|
| `Image.gz` | 17,210,138 | `14d272659463982a4a84d2da1a46055e3d69b9bcdd88dd1bd61848d057e92e73` |
| `Image` | 42,084,360 | `5bd13870c8b90f6f2b860fb2956c71569012276f7c9a2d1ef55a6daa5c19218b` |
| `vmlinux` | 116,453,032 | `d4b0e0e366d1562c1862ec8125cbb0ae91b1ec950db862480546774a3260eba5` |
| `System.map` | 3,015,590 | `6f48382a81b9666242f14174585a8ca608c80bbc496d2123aa48dcefb9ccca3d` |
| `Module.symvers` | 567,990 | `8d6da9db5ce4ff59b5532d0db282842a2d023a1846e6c8a7a08d148c90476b7f` |
| `.config` | 135,052 | `7c5050306fa792d1ba1e61dc566f210c104f33a8ad6feae6d527977f2613da98` |
| `.version` | 4 | `140` |
| initrd | 110,077,900 | `e4a5b7ea7f2de47f887ac565b0a9c2303f5a533cda2122c30810d4dc79159bd9` |
| DTB（默认） | 7,680 | `7c1859f68ea7ea73b70d207f0d8b630ec03554ceec5218d3190d0fdc2e049d14` |

本波未执行任何 `make`/模块构建；`$K` 只读。peer 内核 Image 与 rootfs 为
PONWRT 既有构建产物（只读复用），未重建。

### 9.2 `/srv/tftp` 零写入

- 本波结束快照：`m2/evidence/tftp_wp12k_raw.txt`（1,008 行/504 文件）。
- 与 wp12j 快照逐文件语义一致：path 集合相同、504/504 的 size/mtime/
  sha256 全部相同，changed=0。
- 原始快照哈希因行序不同而不同（wp12j `9182d376…` vs 本波 `4dc5c14f…`）；
  将记录按 path 排序后的 canonical 哈希两者相同：
  **`b2ee49d5345a63cbe0260dd12770df4310842ff81b8d2abf9998de6f5489d700`**
  （504 条）。故 `/srv/tftp` 零写入、零删除、零 mtime 变化。

### 9.3 凭据 scrub

- `m2/scripts/scrub_creds.py`：文本替换 + pcap 同长度字节替换；
  扫描范围：`$S/qemu/m2` 与本波运行目录的 evidence/logs/peer 控制台日志。
- 结果：修改 10 文件；替换 pass 24 次、user 80 次、wrong 0 次；
  **再次扫描剩余 user/pass/wrong = 0/0/0**。
- RouterOS 管理口令仍仅经 `rosenv.sh`/`sshpass -e` 进程内使用，不入证据。

### 9.4 自检

- [x] 仅服务器端；未上板、未接触板卡串口/继电器/管理 CLI。
- [x] 未 git commit/push。
- [x] 未写 `/srv/tftp`（§9.2，canonical 哈希一致）。
- [x] `$K` 字节不变；未重建内核/模块；initrd 与官方用户态未改（§9.1）。
- [x] 双 guest RAM-only；peer initramfs 为独立文件，未替换官方 initrd。
- [x] E2 基线 15/15 PASS；实际地址 10.70.0.100；双向 5/5。
- [x] Phase 1/Phase 2 均 REPRODUCED，事件链/计数/fd 与板级同型。
- [x] E6 fast 变体 REPRODUCED；迭代循环可用。
- [x] 凭据零残留（§9.3）。
- [x] 证据清单 `SHA256SUMS.wp12k` 自校验通过（最终交付消息给哈希）。

---

## 10. 交付文件与复现入口

### 10.1 运行目录（权威）

- `/home/free/xg-ros/qemu-xg/`：里程碑 1 harness（未改）。
- `/home/free/xg-ros/qemu-xg/m2/`：本波全部脚本、证据、日志、peer 产物。

一键/分步：

```sh
Q=/home/free/xg-ros/qemu-xg
# 1) secret 一次性服务 + relay + client + OpenWrt peer
cd $Q/m2 && nohup python3 -I secret_http.py >logs/secret-http.log 2>&1 &
cd $Q/m2 && nohup python3 relay.py --a 19030 --b 19031 \
  --log logs/relay-owrt.log --pcap logs/relay-owrt.pcap &
cd $Q && QEMU_EXTRA="-netdev socket,id=wan,connect=127.0.0.1:19030 \
  -device virtio-net-device,netdev=wan,mac=52:54:00:12:35:01" ./run.sh start
$Q/m2/run_peer_owrt.sh start
# 2) E2 基线
cd $Q/m2 && python3 -I planb_client_up.py
# 3) Phase 1 / Phase 2 / fast 变体
cd $Q/m2 && python3 -I e3_phase.py phase1
cd $Q/m2 && python3 -I e3_phase.py phase2
cd $Q/m2 && python3 -I e3_phase.py phase2fast
```

peer 构建配方（本波已固化）：`run_peer_owrt.sh` 校验
`peer-owrt-Image`/`peer-owrt.cpio` 哈希；`peer_init_openwrt.sh` 为
initramfs 的 `/etc/peer-init`；`peer_user.tgz` 为 rp-pppoe 3.11 glibc 载荷。

### 10.2 交付副本 `$S/qemu/m2/`

| 子目录 | 内容 |
|---|---|
| `scripts/` | relay.py、m2lib.py、m2dbg.py、peer_console.py、secret_http.py、run_peer.sh、run_peer_owrt.sh、peer_init_openwrt.sh、planb_peer_up.py、planb_client_up.py、e2_baseline.py、e3_phase.py、scrub_creds.py |
| `evidence/` | e2 基线（canonical 230422、Phase 2 基线 230855、pre-fix 230119）、phase1/phase2/phase2fast、失败/否决证据（e2-wedge-observed、e2b-failed-wedge、planb-peer-*、e2-*）、tftp 快照 |
| `logs/` | relay-owrt/planB/planB2/wp12k 的 log+pcap、secret-http.log、peer-owrt 串口日志、RouterOS peer 串口日志（含 panic）、client 串口日志 |
| `artifacts/` | peer-owrt.cpio（32,821,248 B，sha `e7f98a17…`）、peer-owrt-Image（14,524,424 B，sha `8dc105f2…`）、peer_user.tgz（sha `f2d62853…`）及 .sha256 |
| 本文 | `$S/qemu/wp12k_pppoe_qemu_notes.md` |

### 10.3 板级参照

- Phase 1：`$S/board15_wp12i/`（Boot #19；provider pid 32197，Δstime +1530，
  CLI 5.64/14.17/18.31 s，退役链 1/1/1，fd 未退役，ppp0+ppp1）。
- Phase 2：`$S/board15_wp12i/` Boot #20（pid 1277，Δstime +578，print 0.16 s，
  active/export 超时，socket fd 10 消失、unit fds 8/11 保留，ppp0 残留）。
- 归档 REA：`$S/ppp/wp12i_lifecycle_rea.md`。
- harness 计划：`$S/qemu/wp12j_qemu_harness_notes.md` §9。

---

## 附录 A — 关键日志摘录

Phase 1 peer（PAP AuthNak）：

```
rcvd [PAP AuthReq id=0x1 user=<USER> password=<hidden>]
sent [PAP AuthNak id=0x1 "Login incorrect"]
PAP peer authentication failed for <USER>
sent [LCP TermReq id=0x2 "Authentication failed"]
```

Phase 2 peer（official CLI removal）：

```
rcvd [LCP TermReq id=0x4 "administrator request"]
LCP terminated by peer (administrator request)
Connect time 0.5 minutes.
Sent PADT
```

Peer 内核 panic（否决路径）：

```
pc : ppp_receive_nonmp_frame+0x98/0x7ec [ppp_generic]
Kernel panic - not syncing: Oops: Fatal exception in interrupt
```
