# WP12d / Subagent 6C — Boot #4（#135）WireGuard 实机验证 + lan2↔lan3 无损链路/VLAN 探针报告

- 子代理：Subagent 6C（单飞会话）
- 日期：2026-12-01（UTC）
- 板卡：Nokia XG-040G-MD（Airoha EN7581），管理口 lan4=192.168.50.136/24
- 运行态：`Linux 6.18.60 #135`，`wp12c.itb`（Boot #4），未重启、未断电、未触碰 relay/U-Boot
- 单飞锁：`$R/work/cli_test_726/.lock`（holder PID 642996），收尾释放并确认 `LOCK_FREE`
- 纪律：0 boot 预算；未改 `$K`/`$W` 源码；凭据仅在进程内派生；lan4 未做任何配置/ enslave；所有 RouterOS 配置均经官方 CLI（SSH/22）

路径缩写：`$S=/home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod/realdevice_merge/staging/wp12`，证据根 `$S/board8_wg_lan23/`。

---

## 0. 结论速览

| 项 | 结论 | 关键证据 |
|---|---|---|
| §6-B.3 模块打包修复 | **PASS**：`libchacha20poly1305.ko`、`libcurve25519.ko` 注入 `/ros/lib/modules/6.18.60/kernel/lib/crypto/`（及 `/lib` 同名路径）后，`wireguard`、`ip6_udp_tunnel`、`udp_tunnel`、`libcurve25519`、`libchacha20poly1305` 全部 Live，dmesg `WireGuard 1.0.0 loaded`，无 Unknown symbol | `10_wg_stage/`、`10_wg_live/` |
| TC-INTERFACE-WIREGUARD | **PASS**：`wireguard add name=wg-test1 listen-port=13231`、`print detail`、`/ip address add 10.200.0.1/24` 均成功；`public-key=""` 与既有官方参考 transcript 一致 | `10_wg_live/` |
| TC-INTERFACE-WIREGUARD-PEERS | **PASS（base64）**：任务给的 64 hex 串被 RouterOS 判 `failure: invalid public key`；同 32 字节的 base64 形式 `SyMHITPRtyCJInfCaJw9PxJzFk0UZHqaWMKHlGAoSWw=` 被接受，peer 字段（allowed-address/rx=0/tx=0）与参考一致 | `10_wg_live/`、`10_wg_handshake/` |
| 官方 `net` → 内核 WG 配置 | **FAIL（新发现缺口）**：`wg show` 显示 RouterOS 建的 wg9/wg10/wg12 监听**随机端口** 52889/54490/38220、无 public key、无 peer；CLI/print 里的 listen-port/private-key/peer 只存在于 `net` 内部 DB，未到达 6.18 上游 `wireguard.ko` | `10_wg_kernel_state/`、`10_wg_keyprobe/`、`10_wg_import_try/` |
| 6.18 WireGuard 内核数据面 | **PASS**：官方 wireguard-tools v1.0.20260223（aarch64 静态）在板上建 wgtA/wgtB，loopback endpoint 完成真实握手（latest handshake 8–12 s）、持续 keepalive 加解密（transfer 212→244 B rx / 304→336 B tx，双向） | `10_wg_kernel_handshake/` |
| 真实外部对端 handshake+ping | **PASS**：xgser 容器 wg8 ↔ 板卡内核 wgtC（14101），容器→板 5/5、板→容器 3/3，0% loss，RTT≈0.7–0.9 ms；transfer 1.12 KiB rx / 1.30 KiB sent | `10_wg_external/`、`10_wg_external_evidence/` |
| lan2↔lan3 VLAN 跨物理线 | **PASS**：VLAN 100 在 eth2/eth3 建 vlan13/vlan14；RouterOS 广播 ping 期间 `vlan13 tx +12 pkt/892 B`、`vlan14 rx +12 pkt/724 B`、eth2 tx +35、eth3 rx +23；带标签帧确实经短接线到达对端口 | `20_lan23_vlan/` |
| lan2/lan3 同机 L3 | **本机交付**：10.101.0.1/32（lan2）、10.101.0.2/32（lan3）互 ping 5/5，RTT 0.129–0.137 ms；线上仅 4 个背景包/713 B，ICMP 未走线 | `20_lan23_vlan/` |
| 单口 br-test + vlan-filtering | **PASS**：br-test（内核名 br0，protocol-mode=none，仅 lan2，HW-OFFLOAD）`vlan_filtering 0 → 1` 内核态直接可见；`bridge vlan show` 显示 VLAN1 PVID 与新增 VLAN100 tagged eth2；lan2 保持 forwarding，无环路、无 RSTP、无崩溃 | `20_lan23_bridge/` |
| 清理/回归 | **PASS**：`write-sect-since-reboot=0`、`write-sect-total=0`；`/export terse` 对本次开机基线、Boot #4 基线、WP11 基线均 **0 增 0 删**；无新 Oops/BUG/panic；`allow-fast-path=yes`；全部 `tc-wp12d` 对象清零；18 个 WG 测试模块已 rmmod；容器/主机临时资源还原 | `90_final/`、`10_wg_cleanup/`、`SUMMARY.json` |

---

## 1. 任务 1：§6-B.3 WireGuard 实机验证

### 1.1 模块路径判定（关键前提）

- 官方 `nova/bin/net`（PID 1，`/proc/1/root -> /ros`）眼里的 `/lib/modules/<release>/...` 等于 **`/ros/lib/modules/6.18.60/...`**；compat shell 的 `/lib/modules/6.18.60` 是 initramfs 根的另一个树。
- 板上实测：
  - `/ros/lib/modules/6.18.60/kernel/drivers/net/wireguard/wireguard.ko` 存在（1,035,880 B，vermagic 6.18.60）；
  - `/ros/lib/modules/6.18.60/kernel/lib/crypto/` **不存在**（与 5B 报告一致）；
  - initramfs 根 `/lib/modules/6.18.60/` 顶部已有 81 个 **6.18.60** 模块（含 `libchacha20poly1305.ko`、`libcurve25519.ko`、`wireguard.ko`），但不在 `net` 期望的 `kernel/lib/crypto/` 路径。
- `/ros` 为 initramfs `rootfs`（RAM，rw，157,528 KB，测试前 16,968 KB 可用），非块设备挂载；写该区域不触碰 flash。

### 1.2 RAM 注入（0 flash）

把 `$K/lib/crypto/` 的两个构建产物经 TCP/2222 compat shell base64 上传，并复制到两条路径：

| 文件 | 源 SHA-256 | 大小 | 目标（均校验） |
|---|---|---|---|
| `libchacha20poly1305.ko` | `81d1902de502324b8d915658fac4c11d2da10834802711b55668a3795bee01a0` | 84,112 B | `/ros/lib/modules/6.18.60/kernel/lib/crypto/`；`/lib/modules/6.18.60/kernel/lib/crypto/` |
| `libcurve25519.ko` | `3dcb3525819962c8350604deb9341582a13e46375d26be352ab1378f5d6f105e` | 274,216 B | 同上 |

- 上传后板上 `sha256sum` 与源完全一致；`df` 仅 RAM 用量变化（+~704 KB），无任何 mtd/block 写入。
- 证据：`10_wg_stage/transcript.txt`、`10_wg_stage/result.json`。

### 1.3 官方 CLI 验收

模块就位后，`/interface wireguard add` 触发 `net` 按序 `finit_module`，内核侧观测到：

```
wireguard 69632 0 - Live
ip6_udp_tunnel 12288 1 wireguard, Live
udp_tunnel 20480 1 wireguard, Live
libcurve25519 32768 1 wireguard, Live
libchacha20poly1305 12288 1 wireguard, Live
dmesg: wireguard: WireGuard 1.0.0 loaded.
```

CLI 用例：

1. `TC-INTERFACE-WIREGUARD`
   - `/interface wireguard add name=wg-test1 listen-port=13231 comment=tc-wp12d` → 成功；
   - `print detail`：`name="wg-test1" mtu=1420 listen-port=13231 public-key=""`；
   - 与 `cli_test_726/evidence/TC-INTERFACE-WIREGUARD/transcript.txt`（`name="tc-wg" mtu=1420 listen-port=0 public-key=""`）字段形态一致；
   - `/ip address add address=10.200.0.1/24 interface=wg-test1` → 成功；
   - 内核出现 `wg9`（`ip -d link` kind wireguard，UP/NOARP，MTU 1420）。
2. `TC-INTERFACE-WIREGUARD-PEERS`（重要发现：键格式）
   - 任务给的 `4b230721…496c`（64 hex）被拒：`failure: invalid public key`；
   - 同一 32 字节的 base64 `SyMHITPRtyCJInfCaJw9PxJzFk0UZHqaWMKHlGAoSWw=` 被接受，生成 `name="peer3"`，`allowed-address=10.200.0.2/32`、`rx=0 tx=0`，与参考 transcript（base64 `kB5Li…ywI=`）一致；
   - 结论：RouterOS WG CLI 的 public-key 必须是 **base64（44 字符）**，不是 hex；后续验收用例应修正。
3. `wg-import`（附带验证）
   - `config-string` 导入创建 `wg1`，`listen-port=13235` 在 `net` DB 中生效，但 `public-key=""`（见 1.4）。

### 1.4 新发现：`net` 的 WG genl 配置未到达 6.18 内核

用官方 wireguard-tools v1.0.20260223（aarch64 静态，`85db7abd…`）只读查看内核真实状态：

```
interface: wg9    listening port: 52889
interface: wg10   listening port: 54490
interface: wg12   listening port: 38220
（无 public key、无 peer）
```

对照 `net`/CLI 状态：`wg-test1 listen-port=13231`、`wg-test2=13232`、`wg1=13235`，peer 显示正常。进一步探针：

- add 时带 `private-key=`、`set private-key=`、`disable/enable` 三种方式，`public-key` 恒为空，CLI 无报错；
- `wg-import` 同样解析成功但 key 不生效；
- 内核 `wg show` 的监听端口为随机值（说明 `WGDEVICE_A_LISTEN_PORT` 也未设置），且无 peer。

**判定**：接口创建走 rtnetlink `kind="wireguard"`，成功；但 `net` 的 genl `SET_DEVICE`（private-key/listen-port/peers）与 6.18 上游 `wireguard.ko` 不兼容，且 `net` 未把内核错误上抛。此前 REA 认为“标准 WG UAPI 即可满足”的假设在实机上不成立；这是模块打包之外的**第二个 §6-B.3 缺口**，需要按厂商 5.6.3 `wireguard.ko` 的 genl ops 与 `net`（`0xd4398`/`0xdc5d4`）做字节级对齐后再决定内核 shim 或用户态适配。

### 1.5 6.18 内核数据面（绕过 `net`）验证

为隔离“内核模块是否可用”与“`net` 配置是否可达”，用官方 `wg` 工具直接在内核创建两个测试接口：

- `ip link add wgtA/wgtB type wireguard`；密钥用 `wg genkey` **只在板上 /ros/ram 生成**，配置由板上 shell 读密钥文件生成（私钥不进入任何命令字符串/证据/日志）；
- wgtA: `10.210.0.0/24` peer，Endpoint 127.0.0.1:13502，PersistentKeepalive 5s；wgtB 对称（13501）；
- 结果：
  - `latest handshake: 8 s ago` → 12 s ago（两端）；
  - transfer 逐次增长：wgtA `212→244 B received, 304→336 B sent`；wgtB `156→188 B received, 212→244 B sent`；
  - `/proc/net/udp` 出现 `0x34BD/0x34BE`（13501/13502）内核 socket。
- 证明 6.18.60 `wireguard.ko` + `libcurve25519` + `libchacha20poly1305` + 内建 BLAKE2s 的握手与传输加解密在板上完全正常。

### 1.6 真实外部对端 handshake + ping

- 对端：ax3lab 主机内核的 `xgser` 容器（临时 macvlan `192.168.50.113/24`，测试后删除）；
- 板卡：内核 wgtC（wg 工具配置，listen 14101，地址 10.220.0.1/32，peer=容器公钥，allowed 10.220.0.2/32）；
- 容器：wg8（10.220.0.2/32，Endpoint 192.168.50.136:14101，keepalive 5s）；
- 结果：
  - 容器→板：`5 packets transmitted, 5 received, 0% packet loss`，RTT 0.664–0.858 ms；
  - 板→容器：`3 packets transmitted, 3 received, 0% packet loss`，RTT 0.759–0.867 ms；
  - 容器 `wg show`：`latest handshake`，`transfer: 1.12 KiB received, 1.30 KiB sent`；
  - 板 `wg show`：握手与 transfer 同步增长。
- 说明：先用宿主 lxdbr0 + 用户态 UDP 中继的方案，因宿主防火墙丢弃容器→宿主高端口 UDP 而未成功（`10_wg_external/container_final.txt` 之前的中继日志为空）；改用既有实验室 macvlan 方法后一次成功。容器 eth0 的临时 IP/默认路由、macvlan、wg8、/tmp 文件均已还原。

---

## 2. 任务 2：lan2 ↔ lan3 非破坏性链路/VLAN 探针

### 2.1 接口映射与安全前置

| RouterOS 名 | 内核名 | MAC |
|---|---|---|
| ether2（default ether1） | eth0 | 02:dd:57:d4:b6:f6 |
| ether3（default ether2） | eth1 | 02:dd:57:d4:b6:f8 |
| lan2 | eth2 | 02:dd:57:d4:b6:a2 |
| lan3 | eth3 | 02:dd:57:d4:b6:a3 |
| lan4（管理） | eth4 | 02:dd:57:d4:b6:a4 |
| pon1 | eth5 | 02:dd:57:d4:b6:f7 |

- 测试前 `/ip settings set allow-fast-path=no` 并确认；**未创建任何同时包含 lan2+lan3 的桥**；lan4 全程未配置；无 RSTP。
- 证据：`20_lan23_vlan/transcript.txt`、`00_preflight/`。

### 2.2 VLAN 100 跨物理短接线

- `/interface vlan add name=vlan100-lan2 interface=lan2 vlan-id=100`、`…lan3…`；
- 内核：`vlan13@eth2`、`vlan14@eth3`，`vlan protocol 802.1Q id 100 <REORDER_HDR>`；`/proc/net/vlan/config` 对应 `vlan13|100|eth2`、`vlan14|100|eth3`；
- 仅 vlan100-lan2 配 `10.100.0.1/24`；busybox ping 无 `-b`，改用 RouterOS `/ping 10.100.0.255 count=10 interface=vlan100-lan2`（10 发 0 收，符合“对端不应答广播”预期）；
- 计数器增量（同一时间窗）：

| 计数 | 增量 |
|---|---|
| vlan13 tx_packets / tx_bytes | **+12 / +892 B** |
| vlan14 rx_packets / rx_bytes | **+12 / +724 B** |
| eth2 tx_packets / tx_bytes | +35 / +940 B |
| eth3 rx_packets / rx_bytes | +23 / +2,886 B |

- **判定**：12 个带 VLAN 100 标签的帧从 lan2 发出、经短接线到达 lan3，并被对端 VLAN 接口 vlan14 接收（12 发 12 收一一对应）；无桥、无环路、无崩溃。eth2/eth3 的额外增量来自 ARP/IPv6 背景流量。

### 2.3 同机 L3（负结果，说明“本机短路”）

- `10.101.0.1/32`（lan2）+ `10.101.0.2/32`（lan3）；`busybox ping 10.101.0.2`：5/5，RTT 0.129–0.137 ms（本机 local 表直接交付）。
- 同窗口 eth2 tx +4、eth3 rx +4、713 B（背景 IPv6/ARP），没有 5 请求+5 应答共 10 个 ICMP 包的线上增量。
- **判定**：同一网络栈内两个地址互 ping 不会走物理线；要验证线缆必须用 VLAN/广播或外部对端（2.2 已给出正证据）。

### 2.4 单口 br-test 与 `vlan-filtering=yes` 切换（§6-B.6）

- `/interface bridge add name=br-test protocol-mode=none vlan-filtering=no`；仅加 `interface=lan2`（端口 flags `H - HW-OFFLOAD`）；`/ip address add 192.168.88.1/24 interface=br-test`。
- 内核名为 `br0`（`ro_nl_dump`：`LINK index=52 name=br0 kind=bridge`），`stp_state 0`（protocol-mode=none），`vlan_default_pvid 1`。
- 切换前 `ip -d link show br0`：**`vlan_filtering 0`**；`bridge vlan show`：`eth2 1 PVID Egress Untagged`、`br0 1 PVID Egress Untagged`。
- 执行 `/interface bridge set br-test vlan-filtering=yes` 后：**`vlan_filtering 1`**（同一 br0，无需重建）；lan2 `master br0 state forwarding`，无异常。
- 再执行 `/interface bridge vlan add bridge=br-test vlan-ids=100 tagged=lan2`：`bridge vlan show` 变为 `eth2 1 PVID Egress Untagged` + `100`，`br0 1 PVID Egress Untagged`；RouterOS 侧对应条目 `vlan-ids=100 tagged=lan2 current-tagged=lan2`。
- **判定**：`nova/bin/net` 对单口桥的 `vlan-filtering` 切换在 6.18 内核上完全生效；因桥内只有 lan2，未出现 BR-03 的双端口 RSTP 环路/崩溃条件。

### 2.5 dmesg 观察（新增良性告警）

- 桥创建/删除期间出现正常的 `br0: port 1(eth2) entered forwarding/blocking/disabled state`、`eth2: set isolation …`、`traffic_gen: unregister device: br0`；
- 新增一行 `failing symbol_get of non-GPLONLY symbol log_message.`（br0 注销时出现 2 次，来自厂商 `traffic_gen` 的 netdevice notifier），**不是 Oops/BUG/panic，也无 Call trace**；board7 Boot #4 证据中未见该行，属本次桥测试暴露的厂商模块良性告警，建议登记为已知噪声。

---

## 3. 清理、回归与安全

| 检查 | 结果 |
|---|---|
| `/system resource print` | `write-sect-since-reboot: 0`、`write-sect-total: 0` |
| `/export terse` vs 本次开机基线（`46a80b01…`） | 0 增 0 删 |
| `/export terse` vs Boot #4 基线（board7 `59f98ff2…`） | 0 增 0 删 |
| `/export terse` vs WP11 基线（`851acf8c…`） | 0 增 0 删 |
| `comment=tc-wp12d` 对象（bridge/port/vlan/vlan-if/wireguard/peer/address/route/mangle/queue） | 全部为 0 |
| `/ip settings print` | `allow-fast-path: yes`（已还原） |
| WG 模块 | `rmmod` 5 个模块全部返回 0；`/proc/modules` 无 wireguard/curve25519/chacha20/udp_tunnel；`/ros/lib/modules/.../kernel/lib` 与上传文件已删除 |
| 内核 netdev | 无 wg*/br*/vlan*；lan2=eth2、lan3=eth3 均 UP |
| Oops/BUG/panic | 0（仅上述 `symbol_get` 良性告警） |
| 容器/宿主 | xgser 仅剩 lo+eth0（无 IPv4）、无 eth1/wg8；macvlan 设备已删除；中继进程/端口 14100 已关闭；/tmp 构建物已清理 |
| 锁 | holder 642996 持有至收尾；释放后 `flock -n` 通过（LOCK_FREE） |

**Errata（早期脚本解析伪差）**：
- `10_wg/result.json` 的 `write_sect_zero=false` 是早期 `key: value` 未解析（把冒号格式当 `k=v`）导致；`90_final` 用正确解析复查为 0/0。
- `10_wg_live` 的 `wg_interface_running=false` 是因参考输出本身不含 `running=yes` 字段（官方参考同样如此）；内核 `wg9` 实际存在且 UP。
- `20_lan23_vlan` 的 `l3_ping_did_not_use_wire=false` 是阈值把 4 个背景 ARP/IPv6 包计入；ICMP 本机 RTT 0.13 ms 且无 10 包增量，结论不变。

---

## 4. 关键产物与 SHA-256

| 文件 | SHA-256 |
|---|---|
| `libchacha20poly1305.ko`（6.18.60 构建产物） | `81d1902de502324b8d915658fac4c11d2da10834802711b55668a3795bee01a0` |
| `libcurve25519.ko`（6.18.60 构建产物） | `3dcb3525819962c8350604deb9341582a13e46375d26be352ab1378f5d6f105e` |
| `tools/wg-aarch64`（官方 wireguard-tools v1.0.20260223，静态） | `85db7abdbf47a3caaf1cef811dff975b270bb0be1fb218fef0121a51b751ec38` |
| x86_64 `wg`（容器临时用，已清理） | `e9fbf327b51be01c23b40eae7b814bc3ed84a9864f3a4f02c2f0854ab739150a` |
| wireguard-tools 源码 tar.xz | `af459827b80bfd31b83b08077f4b5843acb7d18ad9a33a2ef532d3090f291fbf` |
| `ro_nl_dump`（只读 netlink 诊断） | `d0e83db6d2abacf272a2fc326dcfa0b55701bf414b817d36c82ba3d7d514abb2` |
| `10_wg/boot_baseline.rsc`（本波开机基线） | `46a80b01dfae4dbd99a4c58c6e83d90c8411faa6ea7710d74464b3b384d9f340` |
| `90_final/final_export.rsc`（收尾） | `f018c62b777bc7cd80e4e43f70373cc48cdb6095e92740574260bbf145d7a347` |
| Boot #4 基线（board7） | `59f98ff2ccc0e1f2571e8b1b92c86002d1d0c8df93d789f1fdbd899fdf50c6b1` |
| WP11 基线 | `851acf8cf03740b78e6c0f32ca102c2fc3bf7712831573ab6ceafc183ad3fe44` |

- 证据根：`$S/board8_wg_lan23/`（`SUMMARY.json` + 各阶段 `transcript.txt`/`result.json` + 导出的 `final_export.rsc`/基线 + `tools/`）。
- 全量校验：`$S/board8_wg_lan23/SHA256SUMS.board8`（`sha256sum -c` 全 OK）。

---

## 5. 结论与下一步建议

1. **§6-B.3 模块打包修复已被实机证实**：把 `libchacha20poly1305.ko`、`libcurve25519.ko` 放入 `/ros/lib/modules/6.18.60/kernel/lib/crypto/` 即可让 `net` 的 insmod 链成功，无需重编内核、无需改 256 B `ros.insmodlate` 预算；下一版 initrd 应正式打入该目录。
2. **新缺口：`net` 的 WG genl 配置与 6.18 上游模块不兼容**。CLI 验收在“对象/字段”层面通过，但内核真实状态（随机端口、无 key、无 peer）表明数据面尚未配置。建议按 `HANDOFF` 的 REA 纪律，对厂商 5.6.3 `wireguard.ko` 的 genl ops 与 `net` 的 `0xd4398/0xdc5d4` 做字节级对比，决定：
   - 内核侧加一个小型 genl 兼容 shim（把厂商属性翻译成上游 UAPI），或
   - 用户态 `net` 适配/回退，或
   - 若验收允许，仅登记为配置级 PASS、数据面 E（外部对端）并保留内核级 `wg` 证据。
3. **B.5/B.6 可安全推进**：单口桥 + `vlan-filtering=yes` 切换在 6.18 上稳定；物理 lan2↔lan3 可用于 VLAN/前面板测试；仍应避免“两端口同桥 + RSTP 切换”的 BR-03 组合。
4. **6.18 内核 WG 数据面本身无问题**：内核级握手、keepalive 加解密、真实外部对端 ping 全部通过；后续若实现 genl 兼容，可直接复用本次的 `wg-aarch64` 与测试脚本。
5. 建议把任务里 PEERS 用例的 public-key 从 hex 改为 base64（或明确要求转换），否则官方 CLI 会稳定返回 `invalid public key`。

*报告完。未修改 `$K`/`$W` 源码；所有测试对象已清理；板卡保持 Boot #4 `#135` 运行，管理面正常。*
