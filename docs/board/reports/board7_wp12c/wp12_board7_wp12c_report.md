# WP12c Boot #4 板上报告：内核 #135 / MARK rev3 / 新拓扑 / Queue Tree + Simple Queue 全矩阵

- 子代理：Subagent 5A（Single-Flight Board Boot #4）
- 日期：2026-11-30（UTC）
- 板卡：Nokia XG-040G-MD（Airoha EN7581），管理口 lan4 = 192.168.50.136/24
- 镜像：`/srv/tftp/xg-md/xg-md-fwdfast-p0-wp12c.itb`
  - 大小 125,355,859 B（0x778C753），sha256 `35d00cd3f7f9d49664cb40ceb878d46b333df3fb60c4e4c16c0d9c43192685cb`
  - kernel #135 `Linux version 6.18.60 … #135 SMP Mon Nov 30 12:48:04 UTC 2026`
  - fdt `xg-md-fp-p0-wp9dbg.dtb` @0x8F800000；ramdisk `initrd-fp-p0-wp12c.cpio` @0x90000000
- bootargs：`/home/free/real/wp11/wp12a_bootargs_dbg.txt`
  - sha256 `3844e316d668ecfc529deea49ec03c57fac96dee17c34415e7a4ba5e85045f8d`
- 预算：本波消耗 1 次 RAM-only 上电（Boot #4）→ 账面 **4/12–18**
- 单飞：外部 flock 全程持有 `cli_test_726/.lock`；收尾释放后 `flock -n` 返回 0（**LOCK_FREE**）
- 凭据：仅进程内从实验室脚本派生 `SSHPASS`，零落盘、零转录、零截图

## 0. 结论速览

| 项 | 结果 | 关键数字 / 说明 |
|---|---|---|
| Boot #4 / #135 | **PASS** | `Starting kernel`、#135、18/18 模块 Live、imq0..23、tc 7.3.0；串口最终 96,098 B，sha256 `90589a1a…` |
| 新拓扑 | **PASS** | ether3/lan2/lan3/lan4 全部 link-ok；board↔peer 3/3；peer→ax3lab(.112) 3/3；peer→.112:22 SSH banner |
| A2/A7 MARK rev3 | **PASS** | `IPT_TARGET table=mangle … name=MARK rev=3 size=48`；fw 过滤器 handle/classid 与 mark 一一对应 |
| Queue Tree 全局 10M（上传） | **PASS** | 100M UDP 控制 59.9 MB/5 s；整形 6,423,140 B/4,650 pkt，丢弃 38,482（90.0%），通过率 **10.28 Mbps**；TCP OLS **9.931 Mbps** |
| Queue Tree parent=ether3 10M（下载） | **PASS** | UDP OLS **10.008 Mbps**；TCP OLS **10.001 Mbps**；丢弃 40,459 / 41,037 |
| Simple Queue target=ether3 | **PASS** | 10M：UDP 上/下 10.23/10.71、TCP 上/下 10.66/10.78 Mbps；1M 点测 1.05/1.47；100M 点测 102.03/102.50 Mbps |
| P-16（qdisc_pkt_len=skb->len） | **PASS** | 100M UDP 点测 tc 字节 / ΣN×1498 = **0.9961（上）/0.9592（下）**，无异常 |
| P-17（total-* 字段） | **负结果（已记录）** | 所有快照 `total-bytes/total-packets/total-rate/total-queued-* = 0`；reset-counters-all 清零当前计数 [0,0] 后可再生 |
| TC-QUEUE-MONITOR | **不支持（E）** | 兼容 CLI 返回 `bad command name monitor`（与 board4/board6 一致） |
| 回归 IT-FW-01 / IT-BR-01/02 | **PASS** | filter drop 生效/移除恢复；NAT+PING；mangle 计数；lan2/lan3 link-ok；未留 bridge 配置 |
| 清理 | **PASS** | `/export terse` 对 Boot #4 基线、WP11d 基线均 **0 增 0 删**；write-sect **0/0**；0 新 Oops/BUG/panic；管理 ping 3/3 |
| 证据 | 212 个文件 / 3.9 MB | `SHA256SUMS.board7` 全量校验；关键文件哈希见 §9 |

## 1. Boot #4 过程与关键事件

### 1.1 时间线（UTC）

- 14:01:06 驱动启动；14:01:23 断电；14:01:53 上电；14:01:58 U-Boot prompt。
- 14:01:58 首次 `tftpboot` → `ARP Retry count exceeded`；14:12:04 `wp11_boot.pl` 以 `tftp_fit_failed`（rc=3）退出。
- 14:2x 手动续 boot：`tftpboot` 成功（**5.2 MiB/s**，125,355,859 B）→ `bootm 0x88000000` → 260 s 串口采集。
- 14:34:15 串口日志定稿（96,098 B）。
- 15:41 清理与回归完成；15:44 释放锁并确认 LOCK_FREE。

### 1.2 `wp11_boot.pl` rc=3 假阴性（Hard Lesson #2 再次确认）

驱动退出码为 3，**内核并未启动**；不能仅凭 rc 判定。实际原因是 U-Boot 阶段 TFTP 的 ARP 失败：

- 服务端 192.168.50.112 的邻居表能学到 U-Boot 随机 MAC（aa:f0:7b:c5:a2:d1），说明请求到达服务端；
- 但服务端回包（单播）未到达 U-Boot；U-Boot `ping 192.168.50.112` 亦 `host not alive`。
- 根因：**lan2↔lan3 物理短接线**在 U-Boot 的交换芯片转发下造成 FDB/单播回程异常（广播请求可达，单播回包被环路端口吸走）。

### 1.3 未增加上电次数的修复（仍属 Boot #4）

在 U-Boot prompt 下用 GSW MDIO 间接访问寄存器（`0x1fb58000 + 0x701c = 0x1fb5f01c`）把 lan2 的内部 PHY10（BMCR 寄存器 0）置 power-down：

```
mw.l 0x1fb5f01c 0x80a51840     # C22 write, phy=10, reg=0, data=0x1840 (BMCR autoneg|1000M|PD)
md.l 0x1fb5f01c 1              # 回读 00a51840
md.l 0x1fb5b208 1              # PMSR port2: 0x0000003b → 0x00000000（link down）
```

随后 `tftpboot` 一次成功（5.2 MiB/s），再手工 `bootm`。**未再断电**，因此 Boot 预算仍为 1 次（4/12–18）。内核 switch.ko 初始化后 lan2/lan3 链路恢复为 link-ok（见 §2）。

手动续 boot 脚本：`/home/free/real/wp11/wp12c_uboot_boot.pl`，sha256 `a0e77e42f745e8f4076bf70eac8e3b8231318e569a55fa74c43d8456320df96b`。

### 1.4 串口判据（最终日志 `/home/free/real/wp11/wp12-boot4.log`）

| Token | 次数 |
|---|---|
| `Starting kernel` | 2（bootcmd echo + 实际启动） |
| `Linux version 6.18.60` | 1（#135 SMP Mon Nov 30 12:48:04 UTC 2026） |
| `#135 SMP` | 1 |
| `imq: 24 devices imq0..imq23` | 1 |
| `Bytes transferred = 125355859` | 1 |
| `Unknown symbol` / `insmod` 失败 / `kernel panic` / `Oops` / `BUG:` | 0 |

- 串口最终大小 **96,098 B**，sha256 `90589a1aafeec48f53f537df12b7b3935f93ec19bc485b20c91646d52549a290`。
- p10 快照（94,406 B）副本：`10_boot_verify/wp12-boot4.log`，sha256 `e3cf705a52eb400ead0d99d0a46a84f8e67154062cf96d5f7bd5abf510e9cc87`。

### 1.5 启动后自检

- `/proc/modules`：18/18 目标模块 Live（portinfo 注册名 `portinfo_eth5`；另有 traffic_gen、roscompat 既有模块）。
- imq0..imq23 共 24 设备；`/sbin/tc -V` = `tc utility, iproute2-7.3.0, libbpf 1.8.0`（有 `Couldn't find runtime libbpf version` 警告，功能正常）。
- `/system resource print`：7.26beta7，ARM64，4 CPU，write-sect-since-reboot=0、write-sect-total=0。
- `/export terse` 对 WP11d 基线 `staging/wp11/final-export.rsc`：**0 增 0 删**；队列/树为空。
- dmesg 无新 Oops/BUG/panic（既有 packet_hook dev_add_pack WARNING 与基线一致）。

## 2. 新物理拓扑与转发路径

| 板卡口 | MAC | 对端 | 链路 |
|---|---|---|---|
| ether3（2.5G/GDM4） | 02:DD:57:D4:B6:F8 | OpenWrt peer eth4 = 192.168.70.2/24 | link-ok |
| lan4（1G，管理） | 02:DD:57:D4:B6:A4 | ax3lab 192.168.50.112/24 | link-ok |
| lan2 | 02:DD:57:D4:B6:A2 | 与 lan3 直连短接 | link-ok |
| lan3 | 02:DD:57:D4:B6:A3 | 与 lan2 直连短接 | link-ok |

- `/interface ethernet monitor ether3,lan2,lan3,lan4 once`：四口全部 `link-ok`。
- 板卡临时地址：`/ip address add address=192.168.70.1/24 interface=ether3 comment=tc-wp12c`。
- NAT：`/ip firewall nat add chain=srcnat out-interface=lan4 src-address=192.168.70.0/24 action=masquerade comment=tc-wp12c`（命中计数 41,094 B/242 pkt）。
- 连通性：
  - board `/ping 192.168.70.2 count=3`：3/3，0% loss；
  - peer `ping 192.168.70.1`：3/3；
  - peer `ping 192.168.50.112`（跨 ether3→FORWARD→lan4，经 masquerade）：**3/3**，TTL=63；
  - peer `nc 192.168.50.112 22`：收到 `SSH-2.0-OpenSSH_9.6p1 Ubuntu-3ubuntu13.20`，证明真实 TCP 转发；
  - peer `ping 192.168.50.113`（ax3lab 侧 macvlan 端点，见 §7.8）：3/3。
- 说明：ax3lab 主机 .112 的防火墙只放行 22 等端口（8000/8098/5201/5211 均被 ICMP host-unreachable 拒绝），因此吞吐端点改用同一块 ax3lab 网卡上的 macvlan 192.168.50.113（容器 xgser 内），转发路径仍为 **ether3 ↔ lan4 的真实两接口 FORWARD**。

## 3. Phase 2：Queue Tree / cls_fw / MARK rev3（A2/A3/A4/A7）

### 3.1 配置（全部经官方 CLI）

- `/ip settings set allow-fast-path=no`（已确认 `ipv4-fast-path-packets=0`）。
- mangle：
  - `chain=prerouting action=mark-packet new-packet-mark=tc-wp12c-markC passthrough=yes src-address=192.168.70.2/32`；
  - `chain=prerouting packet-mark=tc-wp12c-markC action=accept`（mark→match A/B 证明）；
  - `chain=forward action=mark-packet … src-address=192.168.70.2/32`；
  - `chain=forward action=mark-packet … dst-address=192.168.70.2/32 new-packet-mark=tc-wp12c-markD`。
- 队列树：
  - 全局上传：`/queue tree add name=tc-wp12c-treeC parent=global packet-mark=tc-wp12c-markC max-limit=10M`；
  - 下载：`/queue tree add name=tc-wp12c-treeD parent=ether3 packet-mark=tc-wp12c-markD max-limit=10M`。

### 3.2 MARK rev3 / mark_tg3 / mark_mt 证据

- mangle 规则计数（控制段）：mark-packet `236,428,938 B / 179,376 pkt`；紧随其后的 `packet-mark` accept 规则 `236,426,330 B / 179,343 pkt`——**99.999% 的 mark 包被 mark_mt 按 bit23:12 命中**。
- `ro_nl_dump` 读取 `IPT_SO_GET_ENTRIES`：
  - `IPT_TARGET table=mangle idx=0 name=MARK rev=3 size=48`（另有 idx=2/4/5 多次出现）；
  - `IPT_MATCH table=mangle idx=1 name=mark rev=1 size=48`；
  - `IPT_ENTRY` 计数与 CLI 侧一致。
  - 证据：`30_tree/netlink_tree_probe_dump.txt`（含 `name=MARK rev=3 size=48`）。
- 该结果与构建注记（E2 补丁 targetsize=12，XT_ALIGN=16；compat 表项 size=48）一致。

### 3.3 全局 Queue Tree：控制 vs 整形（上传方向，peer→ax3lab）

| 项目 | 控制（无树） | 整形（global, max-limit=10M） |
|---|---|---|
| UDP 100M 5 s（peer 发送） | 59.9 MB / 101 Mbps | 59.9 MB / 100 Mbps（peer 侧仍 100M） |
| DUT 通过 | 全部通过 | 6,423,140 B / 4,650 pkt |
| 丢弃 | 0 | **38,482 pkt（90.0%）** |
| 通过率 | 101 Mbps | **10.28 Mbps**（6.42 MB × 8 / 5 s） |
| TCP 5 s（peer 发送） | 158 MB / 262 Mbps | 客户端 5.88 MB / 9.70 Mbps；树增量 6.57 MB/5 s = 10.5 Mbps |
| tc 内核 OLS | — | TCP **9.931 Mbps**（tc class 根字节） |
| tc 实例 | — | imq3 `htb 7:0`，类 `7:8`，`fw` 过滤器 `handle 0:5 classid 7:8` |

- 全局 UDP OLS 说明：100M UDP 软中断压力下，兼容 shell 的 tc 采样在 2.77 s→8.89 s 出现一次 6 s 停顿，OLS 采样窗被破坏；以 **5 s 字节增量**为准（6,423,140 B/5 s = 10.28 Mbps），丢包率与 TCP OLS 交叉验证一致。
- 计数器复位：`/queue tree reset-counters-all` 使树计数 13,002,340 → **0**；随后 2 s 20M UDP 爆破再生至 2,660,415 B / 1,934 pkt，丢弃 1,649（≈10.6 Mbps）。
- 备注：同一 boot 内反复“删除树再新建”时，旧 qdisc 会滞留在原 imq（imq0→imq1→imq2→imq3），mark 值也会重新分配；**必须使用全新 mark/树名并重新识别 tc 设备**。本报告采用的全局树为全新 treeC/ markC（imq3），数据干净。

### 3.4 parent=ether3 Queue Tree：下载方向（ax3lab→peer）

- tc 实例：**eth1（ether3 的 GDM4 netdev）** `htb 5:0`，类 `5:6`，`fw` 过滤器 `handle 0:6 classid 5:6`；`fw_classid=5:6`。
- UDP 下载（容器→peer，100M 报盘）：tc 根字节 OLS = **10.008 Mbps**；树累计 8,216,466 B / 5,654 pkt，丢弃 **40,459**；rate 字段采样到 10,000,368 bps。
- TCP 下载：tc 根字节 OLS = **10.001 Mbps**；树累计 15,004,966 B / 11,198 pkt，丢弃 **41,037**。
- 结论：**parent=ether3 的 egress 树与 cls_fw v2 完全闭环**，方向与 `dst-address=192.168.70.2` 的 forward mark 一一对应。

### 3.5 前向 mangle 规则 `I` 标志说明

`/ip firewall mangle print stats` 中 forward 链规则在部分时刻显示 `I`（INVALID）标志，但功能有效：treeD 的 fw 过滤器 `handle 0:6 classid 5:6` 与 6.69 MB/40,459 丢弃计数证明 forward mark 已被 cls_fw 命中。判定为兼容 CLI 的显示/规则状态瑕疵，不影响数据面。

## 4. Phase 3：Simple Queue 全矩阵（A3/A4/P-02/P-04/P-09/P-16/P-17/P-25）

### 4.1 实例与 netlink 形态

- `/queue simple add name=tc-wp12c-q target=ether3 max-limit=10M/10M comment=tc-wp12c`。
- 首次映射：**imq8**（与任务预期一致）。tc：`htb 1:` 根类，`1:2`（上传/入口）与 `1:3`（下载/出口），叶子 pfifo limit 10p；`linear` 过滤器 `fh 00020000 / 00030000`。
- dmesg（内核接受参数）：`htb: WP11 class 10002 parent 10000 rate=32 ceil=1250000`、`10003 … ceil=1250000`、`linear … new cache rule_count:0 hash_size:32`。
- 1M/100M 点测时改 max-limit 会重建队列并分配新 imq：1M→imq9（class 40005/40006, ceil=125,000），100M→imq10（70008/70009, ceil=12,500,000）；重设回 10M→imq11（a000b/a000c, ceil=1,250,000）。
- 全新 10M 实例 imq11 的 netlink：`QDISC a:0 kind=htb`、`CLASS a:b/a:c kind=htb`、`FILTER kind=linear options=…classid…`；证据 `30_tree/netlink_simple_10M_fresh_dump.txt`。
- 依据 `CONTRACT_ENGINE_726.md` §2.2/§2.5：htb 根/类、classid/parent、rate/ceil、linear 过滤器形态与官方 net 下发一致（**A2/A7/P-04/P-09/P-25 闭环**）。

### 4.2 10M 四方向矩阵（tc 根字节增量 / 5 s）

| 方向 | 协议 | 通过率 | 队列字节对增量（上/下） | OLS 备注 |
|---|---|---|---|---|
| peer→ax3lab（上传，ingress ether3） | UDP 100M | **10.23 Mbps** | [6,394,188 / 664] | 采样粒度 aliasing |
| ax3lab→peer（下载，egress ether3） | UDP 100M | **10.71 Mbps** | [984 / 6,690,068] | 8.25 Mbps（含启动沿） |
| peer→ax3lab | TCP | **10.66 Mbps** | [6,520,466 / 141,424] | — |
| ax3lab→peer | TCP | **10.78 Mbps** | [160,576 / 6,577,792] | — |

**P-02 方向映射**：`target=ether3` 的 max-limit 对 `pair[0]` 作用于 **ether3 入口（上传，peer→ax3lab）**，`pair[1]` 作用于 **ether3 出口（下载，ax3lab→peer）**；四组 q_delta_pair 与方向一致。

### 4.3 1M / 100M 点测（UDP）

| 档位 | 上传 | 下载 | 配置证据 |
|---|---|---|---|
| 1M | 1.05 Mbps | 1.47 Mbps | imq9；ceil=125,000 B/s；下行 1.47M 系 bucket 初始突发（buffer=1,562,500 B）在 5 s 内的均值抬升 |
| 100M | 102.03 Mbps | 102.50 Mbps | imq10；ceil=12,500,000 B/s |

### 4.4 P-16：qdisc_pkt_len = skb->len

- 100M UDP 点测（基本无丢弃）：tc 根字节 / Σ(发送 datagram 数 × 1498 B L3) =
  - 上传 **0.9961**；下载 **0.9592**（下行含少量 UDP 丢包/不完整末包）。
- 10M 整形时该比值约 0.10（=90% 包被整形丢弃，符合令牌桶）；
- TCP 比值 = 1.110（上传）/1.123（下载）：iperf 的 MBytes 为 MiB（×1.0486），叠加 IP/TCP 头（≈2.7%）与少量重传，落在合理范围。
- 结论：tc/队列字节计数与 `skb->len`（L3，含 IP/UDP 头）一致，无吞吐异常（**P-16 PASS**）。

### 4.5 P-17：total-* 字段行为（负结果）

- 所有快照（10M/1M/100M 各方向、reset 前后）：
  - `total-bytes=0`、`total-packets=0`、`total-rate=0bps`、`total-packet-rate=0`、`total-queued-bytes=0`、`total-queued-packets=0`、`total-pcq-queues` 缺省；
  - 当前计数正常（如 `bytes=7,788,332/1,232`、`packets=5,212/8`、`dropped=39,247/0`）。
- `/queue simple reset-counters-all`：当前字节/包 `[14,470,358/13,410,516] → [0,0]`；速率字段在下一个估算周期才更新；随后短爆破再生长 `[2,644,974/568]`。
- 结论：本兼容镜像**不实现 total-* 累计字段**（恒 0）；reset 只清当前计数。已按 P-17 记录为负结果，未伪造。

### 4.6 TC-QUEUE-* 字段记录

- **TC-QUEUE-SIMPLE**：`bytes`、`packets`、`dropped`、`rate`、`packet-rate`、`queued-bytes/packets`、`pcq-queues`、`total-*`（恒 0）、`reset-counters-all` 均已按方向成对记录（`40_simple/*.json`）。
- **TC-QUEUE-TREE**：`bytes`、`packets`、`dropped`、`rate`、`packet-rate`、`queued-bytes/packets`、`pcq-queues`（未下发）、`reset-counters-all`（§3.3）。
- **TC-QUEUE-TYPE**：`/queue type print detail` 共 10 类（default、ethernet-default、wireless-default、synchronous-default、hotspot-default、pcq-upload-default、pcq-download-default、only-hardware-queue、multi-queue-ethernet-default、default-small）。
- **TC-QUEUE-INTERFACE**：ether2/ether3/lan2/lan3/lan4/pon1 均 `queue=only-hardware-queue`，lo 为 `no-queue`。
- **TC-QUEUE-MONITOR**：`/queue simple monitor <name> once` → `bad command name monitor`（兼容 CLI 不支持，记为 E）。

## 5. 邻域回归

### 5.1 IT-FW-01（filter / nat / mangle）

- NAT masquerade 命中（41,094 B/242 pkt）；peer→192.168.50.112 ping 3/3（TTL=63）。
- 临时 forward drop 规则（tcp dst 192.168.50.113:5399）：
  - 加规则前：peer iperf 连接成功，236 Mbps；
  - 加规则后：无法连接（无 `connected with` 输出）；
  - 删除规则后：恢复 238–240 Mbps。
- mangle 临时 mark-packet 规则计数随 ping 增长（15,233 B/164 pkt）。

### 5.2 IT-BR-01/02（lan2 ↔ lan3）

- 两口均 `link-ok`（短接线在位）。
- `/interface bridge print`、`/interface bridge filter print`、`/interface bridge nat print` 均为空；未创建任何 bridge 配置。
- 管理面：ax3lab→192.168.50.136 ping 3/3；TCP/22 官方 CLI、TCP/2222 兼容 shell 可达。
- 注：peer 自身到 192.168.50.136 的 ping 因 peer 路由表把 192.168.50.0/24 指向 br-lan（无载波）而失败，属 peer 侧路由，不是 DUT 问题；DUT 管理面由 ax3lab 侧验证 3/3。

## 6. 清理与最终状态

- 删除全部 `comment=tc-wp12c` 对象：queue simple、queue tree、ip firewall mangle/nat/filter、ip address（192.168.70.1/24）。
- 恢复 `/ip settings set allow-fast-path=yes`（`ipv4-fast-path-active: yes`）。
- `/export terse`：
  - 对 Boot #4 基线 `10_boot_verify/boot_baseline.rsc`：**0 增 0 删**；
  - 对 WP11d 基线 `staging/wp11/final-export.rsc`：**0 增 0 删**。
- `/system resource print`：`write-sect-since-reboot=0`、`write-sect-total=0`。
- dmesg：0 新 Oops/BUG/panic。
- 管理面：ping 3/3；TCP/22、TCP/2222 正常。
- peer：删除 192.168.50.112/32、192.168.50.113/32 路由；删除两条 INPUT accept（5211 tcp/5212 udp）；killall iperf；路由表恢复为 4 条既有直连路由，INPUT 仅剩既有 `--dport 5204` 规则。
- 容器/主机：停止 iperf；删除容器内 `/usr/local/bin/iperf2` 与 /tmp 工具；删除 LXD 临时 macvlan 设备 `xgser:sniff`；停止主机 iperf 服务并清理 /tmp。
- 板卡 /tmp：删除 ro_nl_dump 及其输出（内存文件系统）。
- 锁：holder 的 setsid 子进程 PID 608035（`sleep 43200`）为实际持锁者；终止后 `flock -n` 返回 0，**LOCK_FREE**（`tools/lock_release.txt`）。

## 7. 发现、异常与限制（如实记录）

1. **U-Boot 阶段 lan2↔lan3 短接线导致 TFTP 单播回包丢失**；通过在 U-Boot 下 GSW IAC 关断 lan2 PHY10 解决（§1.3），未增加上电次数。内核接管后链路自动恢复。
2. **`wp11_boot.pl` rc=3 假阴性**：驱动以 TFTP 失败退出，但板卡仍在 U-Boot prompt；手动续 boot 成功。再次印证 Hard Lesson #2。
3. **P-17 total-* 恒 0**：本兼容镜像未实现累计字段（负结果，未伪造）。
4. **TC-QUEUE-MONITOR 不支持**：`bad command name monitor`。
5. **队列重建会分配新 imq 并遗留旧 qdisc**：同一 boot 内删除/重建 queue/tree 会留下 imq0..imqN 的 htb qdisc，且 mark 值重新分配；必须使用全新 mark/树名并通过 tc delta 重新识别设备。该残留仅在内核内存，配置与 export 已清零，下次重启清空。
6. **全局 UDP tc OLS 采样停顿**：100M 软中断下兼容 shell 采样出现 6 s 停顿；以 5 s 字节增量 10.28 Mbps 为准（TCP OLS 9.931 / ether3 UDP 10.008 / ether3 TCP 10.001 均为细粒度 tc 采样）。
7. **forward mangle 规则的 `I` 标志**为兼容 CLI 显示/状态瑕疵，数据面有效（fw filter handle/classid 与计数为证）。
8. **ax3lab .112 主机防火墙仅放行 22 等端口**：吞吐端点使用同网卡 macvlan 192.168.50.113（容器 xgser）；.112 的跨 DUT 转发由 ping 3/3 与 SSH banner 证明。临时 macvlan 设备已在收尾删除。
9. **1M 点测下行 1.47 Mbps**：HTB bucket/buffer（1,562,500 B）初始突发在 5 s 窗口内的均值抬升；配置 ceil=125,000 B/s 已由 dmesg 证实。
10. **凭据零落盘**：仅 `rosenv.sh` 在进程内从实验室脚本派生 `SSHPASS`；证据目录不含任何凭据（grep 校验仅命中变量名）。

## 8. A1–A7 里程碑判定

| 编号 | 判定 | 依据 |
|---|---|---|
| A1 配置路径 | **PASS（SIMPLE/TREE/TYPE/INTERFACE）** | simple 与 tree 一次 CLI 动作成功、板不重启；TYPE/INTERFACE 正常；MONITOR 不支持（E） |
| A2 规则下发等价 | **PASS** | imq8 htb 1:/1:2/1:3 + linear；imq3 7:/7:8 + fw handle 0:5；eth1 5:/5:6 + fw handle 0:6；classid/parent/rate/ceil 与官方一致 |
| A3 重定向生效 | **PASS** | imq hooks(4) 注册；simple/tree 双向字节、包、丢弃随真实流量增长 |
| A4 真实限速曲线 | **PASS** | 10M UDP/TCP 双向 10.23/10.71/10.66/10.78 Mbps；tree 上传 10.28、下载 10.008/10.001；1M/100M 点测 1.05/1.47、102.0/102.5 |
| A5 计数与复位 | **PASS** | reset-counters-all 清零后再生；queued=0；速率字段下一周期更新 |
| A6 稳定性与回归 | **PASS** | write-sect 0/0；export 0/0（双基线）；0 新 Oops/BUG/panic；IT-FW/IT-BR；管理 3/3 |
| A7 官方对齐 | **PASS** | `MARK rev=3 size=48`（IPT_SO_GET_ENTRIES）；htb_glob/rate2quantum、class parent/rate/ceil（dmesg）、fw/linear 过滤器、handle/classid 均与官方 net 形态一致 |

## 9. 关键证据与 SHA-256

证据根：`/home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod/realdevice_merge/staging/wp12/board7_wp12c/`
（全量 212 文件 + 本报告；`SHA256SUMS.board7` 覆盖除自身外全部文件）

| 文件 | sha256 |
|---|---|
| `10_boot_verify/result.json` | `81d29e610850f7fd63787c6f4d5937310fc295ddc88785398330ad2abf0fcf36` |
| `10_boot_verify/boot_baseline.rsc` | `59f98ff2ccc0e1f2571e8b1b92c86002d1d0c8df93d789f1fdbd899fdf50c6b1` |
| `20_topology/result.json` | `7f0490e545103b673ca2fd90e4c3fab404e7535b0e49d1f0b583147adcea61a3` |
| `20_topology/link_status.json` | `038e45537c0300bfbe9e7fe236398bbe20debbbc7855812583f7d106abc3ed11` |
| `20_topology/peer_topology.txt` | `83080df90d8631f6e942ed6d4fa51fed53ce16c5aa16b57e74c34a5097003ec0` |
| `30_tree_b/result.json` | `721682966841ce6e18d4fc056a55a09f27af63ebef2d985689ba5f7eed3db894` |
| `30_tree_c/result.json` | `aa0c39a09eed253ab67799a7c617bbd17910a8c823eedb42f2a22ad6b1a0fb8d` |
| `40_simple/result.json` | `518de7457ab1c17b063f26f09f26de8f20d5568871cacf2553e5e99a30968586` |
| `40_simple_b/result.json` | `fdead55f85feb8aadd78274d998f20aee8903ba575020bf9852f2221af14b117` |
| `50_regress/result.json` | `9c87b729fe38fad3b417f89ac37989f413f82d360fe427e0ffd8422b321dc8aa` |
| `60_cleanup/result.json` | `2cb8a23125711ec5631e49f1456664216d55c3ee4a6263715fac36e119179936` |
| `60_cleanup/final_export.rsc` | `91f6b7157f30326e40069c2d452b4b9ebb2ba11c62afc1ef621b245af9e6fc49` |
| `60_cleanup/diff_vs_boot.json` | `4168cb87588172a8dc57cc47b3bdbbb2ad188cac97f566b1dd775a63fd6d2c05` |
| `60_cleanup/diff_vs_wp11d.json` | `4168cb87588172a8dc57cc47b3bdbbb2ad188cac97f566b1dd775a63fd6d2c05` |
| `30_tree/netlink_tree_probe_dump.txt`（MARK rev3 size=48） | `b25e6eb4ba3087644fcf949632ab7be2f27a2ce784fe8307a05692bc21d37a49` |
| `30_tree/netlink_tree_global_clean_dump.txt`（imq3 7:/7:8 fw） | `5b47f2ba76ed6965d6252449b6538149ee6317596f4db43518656c0ee7249560` |
| `30_tree/netlink_tree_ether3_clean_dump.txt`（eth1 5:/5:6 fw） | `b11a42dd24e6da7bab764ae28cbda466d89f0550ce616810931248b38d5d89bf` |
| `30_tree/netlink_simple_10M_fresh_dump.txt`（imq11 a:/a:b/a:c linear） | `12e83568de5fbf2b2d1b0943999438fcf71d355b70fcc61961903ce190da9f86` |
| `40_simple/tc_simple_10M_detail.txt` | `401608e0bcf545c7305a0e7caf36d9bee0e5ad95cbcaaa32911c9eac64034a05` |
| `40_simple_b/tc_detail_fresh.txt` | `dd7763cf22898f4b7c8547e74df6d31811d0f34ecdaa7b79bed843afd7e68b19` |
| `40_simple_b/dmesg_htb_linear.txt` | `bd8e0efd6f8cba24ac3eb7554ee06a9033c71a3796dc948e6eec80e6767c8e9a` |
| 串口最终日志 `/home/free/real/wp11/wp12-boot4.log` | `90589a1aafeec48f53f537df12b7b3935f93ec19bc485b20c91646d52549a290`（96,098 B） |
| 手动续 boot 脚本 `/home/free/real/wp11/wp12c_uboot_boot.pl` | `a0e77e42f745e8f4076bf70eac8e3b8231318e569a55fa74c43d8456320df96b` |

## 10. 预算与单飞

- Boot #4：1 次上电（14:01:23 断电 → 14:01:53 上电）；U-Boot 环路修复与手工 bootm **未再断电**。
- 账面：**4/12–18**（剩余 8–14 次）。
- 单飞：整波持有 flock；收尾后 `flock -n` 通过（LOCK_FREE）；无遗留 holder 进程。
