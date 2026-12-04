# wp12s10 — IT-BR-02 判别实验：官方 stock 行为 vs 我方移植分歧

- 日期：2026-12-04（服务器本地 CST；实验窗口 UTC 03:30–04:30）
- 角色：服务器端判别实验子 agent（S-10）。**仅服务器/QEMU；未接触板卡、未获取单飞锁、未写台账**
- 输入（权威）：`$S/partial_closure/wp12s10_itbr02_vlan_addr_rea.md`（sha256 `e2260eb5…`，502 行）
- 变量：`$S = /home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod/realdevice_merge/staging/wp12`
- 证据根：`$S/partial_closure/wp12s10_disc/`（本报告所有引用均可在该目录复核）
- 红旗遵守：未上板；未改官方二进制；未改冻结层；未构建内核/模块；台账 `results.jsonl` 本波零写入（mtime `2026-12-04 11:30:57 +0800`，早于本波首次实验 11:37 CST）；无凭据落盘（CHR 脚本已改为环境变量注入，原始串口日志不入交付件）

---

## 0. 结论速览

1. **Family-1 判定：官方 stock 不复现该缺口 → 我方移植属于真实分歧（real divergence），不是官方行为（即任务书判定分支 (b)）。**
   在 ax3lab 启动**官方 CHR 7.26beta7 arm64**（官方 5.6.3 内核，QEMU UEFI，`snapshot=on`）并证明其 `net`/`bridge2` 与 XG-040G-MD 官方镜像**逐字节相同**（见 §1.2）后，执行：
   - 板级同序（建桥→端口→`vlan-filtering=yes`→VLAN→地址）；
   - 干净 V1（地址先于切换并保留）、V2（VLAN 先于切换、切换后不再配置、再加地址）、V3（同值重下发）、60 s 等待；
   全部结果均为：**地址无 `I` 标志、桥有 `R - RUNNING`、connected 路由在、本地 ping 通**；同值重下发不改变任何状态。**stock 不需要 E3。**
2. **Family-2 判定：我方 #140/wp12i compat 栈在 V1/V2/V5 序列确定性复现，E3 即愈。**
   `I - INVALID`、桥无 `R`、无 connected 路由、ping 100% 丢；同值 `vlan-filtering=yes` 一次即恢复地址与 inet。内核侧 ftrace 证明：**值变化切换触发 `br_del_bridge → br_add_bridge` 重建**；**E3 不重建**（仅一次 `__dev_change_flags`），是纯用户态重算。
3. **机制精化（本波新增、决定性）**：缺口不是“重建窗口内一次 pre-up update 必然致死”，而是：
   > 值变化重建把 net 的 running 置 0；若在此后、地址判定前**没有任何一次 bridge2 配置 apply 在桥已 UP 且 net 已可见 UP 之后发生**，running 保持 0 → 地址 `I`；任意一次 post-up 的 bridge2 apply（V0 中切换后的 VLAN add，或 E3 的同值 set）都会触发一次设备 update，使 net 重算并恢复 running=1。
   因此 E3 的本质是“一次 post-up 状态重放”，这正是修复应自动化的动作。
4. **净空口路线建议：选项 B（用户态 post-up 状态重放 shim），本波只设计、不实现。**
   - 拒绝把 E3 正式化为“官方兼容步骤”（stock 不需要，属真实分歧；E3 仅保留为板级临时绕过）。
   - 纯内核 netlink 修复**无效**：D5 已答“否”——内核 `ip link down/up` 与 MTU 变化都不会让 net 重算（地址仍 `I`）。
   - 内核 bridge2 S-1 仅作备选；改官方二进制排除。
5. **Family-2 的 V0 与板级 V0 同序结果不一致（QEMU #140 自愈、板级 #136 失败）** 已如实记录为待证项（很可能与 #136/#140 或交换机端口时序有关）；它**不改变**“stock 不复现、我方 V1/V2/V5 复现”的判别结论。

---

## 1. Family 1 — 官方 RouterOS stock 基线（决定性平价问题）

### 1.1 实例、版本与镜像身份

| 项 | 值 |
|---|---|
| 实例目录 | `/home/free/xg-ros/qemu-xg/wp12s10-itbr/chr/`（本波独立；不复用/不影响 m3b 的常驻 CHR 实例） |
| QEMU | `qemu-system-aarch64` 8.2.2（Debian 1:8.2.2+ds-0ubuntu1.18）；`-M virt -cpu cortex-a53 -m 2048 -smp 2`；UEFI `QEMU_EFI.fd` 2024.02 |
| 镜像 | `m3b/artifacts/chr726-unpacked/chr-7.26beta7-arm64.img`，sha256 `c814fa30498964f9c8cfa586bd01aea1b0cc0c8b753b2e8956ef923d6a4cb467`（`snapshot=on`，零持久写） |
| 版本 | RouterOS **7.26beta7**，`architecture-name: arm64`，`board-name: CHR QEMU QEMU Virtual Machine`，build-time 2026-11-19 12:13:35 |
| 内核 | 官方 **5.6.3**（m3b 从镜像 `p1.img` 提取：`Linux version 5.6.3 (gitlab-runner@cicd-a13.mt.lv) … #2 SMP Thu Nov 19 12:30:17 EET 2026`） |
| 控制面 | 串口 bootstrap（首次登录空口令 + Ctrl-C 跳过强制改密 + `admin` 口令设置）；随后 SSH CLI 走**单一 ControlMaster**（避免 CHR sshd 认证限速，m3b 已知坑） |
| 网络面 | `ether2`=管理（slirp，MAC `52:54:00:12:34:56`，地址 `10.0.2.15/24`）；`ether1`=桥端口（slirp，MAC `52:54:00:12:35:02`，已移除 DHCP client） |

### 1.2 用户态二进制同一性证明（关键）

CHR 镜像内的系统 NPK 与 XG-040G-MD 的官方 arm64 NPK **逐字节相同**：

```
29d3e0c2d0b75b9cf733c1e58f6c8af4588259995eff0c0c2def45e1438196b6  .../work/routeros-7.26beta7-arm64.npk
29d3e0c2d0b75b9cf733c1e58f6c8af4588259995eff0c0c2def45e1438196b6  .../m3b/artifacts/chr726-unpacked/chr-npk-image
```

在该 NPK 的 squashfs（offset `0x1000`）中解出并与 REA corpus 比对：

```
fc7ab1e5a2ac23ad363a9239bd15ca71440932f12adda264653d894be9029c95  nova/bin/net
38870f2c054e1b476752a906e939d252795f7443a40af181091a6207a26d08a0  nova/bin/bridge2
```

两者与根因报告 REA corpus 的官方二进制 sha256 完全一致。故：**stock 基线运行的是与本项目完全相同的官方 `net`/`bridge2` 二进制**，唯一实质差异是内核（官方 5.6.3 vs 我方 6.18.60）。

### 1.3 复现判定所依据的“inet 已入内核”代理

CHR 无 guest shell，无法直接 `ip addr`；使用三项相互印证的 RouterOS 侧代理：
1. `/ip address print detail` 的 `I - INVALID` 标志（net 官方地址有效性判定的直接输出）；
2. `/ip route print detail where dst-address=<net>/24` 是否存在 `DAc … gateway=<bridge>`（connected 路由 = 内核地址已安装的结果）；
3. `/ping <bridge-addr> count=2` 本地终结是否 `received=2`（地址未入内核时本地 ping 100% 丢、STATUS 22 Invalid argument）。
三者在本次全部有效序列中同向一致，可作为 inet 存在性的可靠代理（局限见 §4）。

### 1.4 序列与结果

> 时序对标板级 `p20_t2.py`：值变化切换后 1.5 s、VLAN 后 1.0 s、地址后 1.2 s 再读取。全部命令走 `ssh admin@127.0.0.1 "<cmd>"`（ControlMaster 复用）。完整转录见
> `family1_chr/family1_chr_clean_matrix.txt`、`family1_chr/family1_chr_repeat.txt`、`family1_chr/family1_chr_transcript.txt`。

| 编号 | 序列（全部含 `ether1` 端口） | 地址 flags | 桥 R | 路由 | 本地 ping | 结论 |
|---|---|---|---|---|---|---|
| C1（=V1 干净） | 建桥 no→端口→**地址 192.168.181.1/24**→`set vlan-filtering=yes`→（此后无任何配置）读 1.5 s / 5 s | 无 `I` | R | 在 | 2/2 | **不复现** |
| C2（=V2 干净） | 建桥 no→端口→VLAN 100/1（filtering 仍 no）→`set vlan-filtering=yes`→（无后续配置）→加地址 192.168.182.1/24 | 无 `I` | R | 在 | 2/2 | **不复现** |
| C2b | C2 后等待 **60 s** 再读 | 无 `I` | R | 在 | 2/2 | 无异步漂移 |
| C3（E3） | C2 后再下发同值 `vlan-filtering=yes` | 无 `I` | R | 在 | 2/2 | 无状态变化（不需要） |
| C4（=V0 同序） | 建桥 no→端口→`set yes`→1.5 s→VLAN 100/1→1.0 s→加地址 192.168.184.1/24 | 无 `I` | R | 在 | 2/2 | 不复现 |
| 重复 1–5 | C4 同序 ×5（每轮清理并重新挂端口） | 全部无 `I` | R | 在 | 2/2 | 稳定 |
| 重复 6 | 地址先于切换并保留（V1 同序、带端口） | 无 `I` | R | 在 | 2/2 | 稳定 |

首轮 `family1_chr_transcript.*` 的 B/C 两例因清理逻辑未把 `ether1` 从上一桥释放而**未挂上端口**，其结论仅作废（A 例有效）；已由上述“重复 1–6”（端口逐例复核 `port_add_rc=0`）与 clean matrix 取代。

### 1.5 Family-1 判定

- 在**板级同序**与**在 QEMU #140 上确定性失败的干净 V1/V2/V5 同序**下，官方 stock 均保持地址有效、桥 RUNNING、inet 在、本地 ping 通，且同值重下发不产生任何变化。
- 故：**“post-up 状态重放缺口”不是官方 RouterOS 行为**；我方 compat 栈在相同官方二进制下的失败属**真实分歧**。
- 直接观察 CHR 内核 ifindex 不可行（无 guest shell）；但重放前提“值变化必然重建桥”由三者锁定：同一 `bridge2` 二进制（§1.2）+ REA 的配置 diff 重建分支（`FUN_000339b8`，值变化必走 `bridgeDisable/bridgeEnable`）+ 板级 ifindex 47→48 实测。CHR 侧统计器/ FDB 探测经实测**不是有效的重建检测器**（接口统计在已知重建后不归零；MAC 变更日志在重建时静默），故不作为证据（见 §4）。

---

## 2. Family 2 — 我方 compat 栈的 V1–V5 序列矩阵（QEMU）

### 2.1 实例与基线身份

| 项 | 值 |
|---|---|
| 实例目录 | `/home/free/xg-ros/qemu-xg/wp12s10-itbr/compat/`（本波独立；独立端口 20994/20990/20991/20993/20922，独立 socket/pid） |
| 内核 | `Image.gz` sha256 `14d272659463982a4a84d2da1a46055e3d69b9bcdd88dd1bd61848d057e92e73` = **6.18.60 #140** |
| initrd | `initrd-fp-p0-wp12i.cpio` sha256 `e4a5b7ea7f2de47f887ac565b0a9c2303f5a533cda2122c30810d4dc79159bd9`（官方 RouterOS 7.26beta7 用户态原样） |
| DTB | `virt-qemu-2g2c.dtb` sha256 `7c1859f68ea7ea73b70d207f0d8b630ec03554ceec5218d3190d0fdc2e049d14` |
| guest 身份 | `uname`: `6.18.60 #140 SMP … aarch64`；RouterOS `7.26beta7`，`board-name: xg-040g-md`；模块 `packet_hook`/`xt_misc`（QEMU 不加载 switch/phy/EN7581 平台驱动，按既有约定）；**未预载 bonding**（guest 无 `bond0`，符合任务纪律） |
| 端口归一化 | RouterOS `ether1`=Linux `eth0`=QEMU portnet（MAC `52:54:00:12:35:02`）；`ether2`=Linux `eth1`=管理（`10.0.2.15/24`）。删除了 ether1 上 harness 重复地址、恢复端口 MAC，使端口 = 干净无地址（与板级 lan2 语义一致）；此归一化已记录，管理面不受影响 |

### 2.2 观测手段（按根因报告 §6 的最小集）

- **ftrace kprobe**：`br_add_bridge`、`br_del_bridge`、`br_vlan_filter_toggle`、`br_stp_enable_bridge`、`br_stp_disable_bridge`、`br_ifinfo_notify`、`dev_open`、`dev_close`、`__dev_change_flags`、`netdev_state_change`；`trace_clock=global`；每步用 `trace_marker` 打点。
- **rtnetlink 监视器**：自建静态 aarch64 `rtnlmon`（源码 `scripts/rtnlmon.c`，二进制 sha256 `3174c6ea0ea68c020c851daf4fc5469da384b73c8827d4fbc67f996a2df34413`），无缓冲记录 `RTM_NEWLINK/DELLINK/NEWADDR/DELADDR`（ifindex、flags、carrier、name；CLOCK_MONOTONIC，与 ftrace 同基准）。
- **RouterOS 原生日志**：`/log print`（仅作旁证；MAC 变更日志在重建时不出现，不能作为重建检测器）。
- **CLI 传输纪律**：所有兼容栈实验使用**单一 SSH ControlMaster**；首轮曾因每条命令新建认证触发 RouterOS sshd 限速（rc=5），该轮全部作废（证据移入 `family2_qemu/invalidated/`）。CHR 同样使用 ControlMaster。

### 2.3 结果总表（证据：`family2_qemu/matrix2.json`、`matrix2_transcript.txt`、`logs_V*.txt`、`d5_final.txt`）

| 变体 | 序列 | 地址 flags | 桥 R | 路由 | ping | 内核侧证据（ftrace/netlink） |
|---|---|---|---|---|---|---|
| **V0** 板级同序 | 建桥 no→端口→`set yes`→1.5 s→VLAN 100/1→1.0 s→地址 192.168.100.1/24 | **无 `I`** | R | 在 | 2/2 | 切换重建：`br_del` 979.016→`br_add` 979.055，br0 ifindex 9→10；**VLAN add（981.65）仅 `br_ifinfo_notify`、无重建**；随后地址有效 → **post-up apply 自愈** |
| **V1** 地址先于切换并保留 | 建桥 no→端口→地址 192.168.171.1/24→`set yes`→1.5 s（此后无配置） | **`I`** | **无 R** | **无** | **0/2，100% loss** | 切换重建（br_del/br_add）；地址判定前无 post-up apply |
| **V2** VLAN 先于切换、切换后加地址 | 建桥 no→端口→VLAN 100/1（filtering no）→`set yes`→1.5 s→地址 192.168.172.1/24 | **`I`** | **无 R** | **无** | **0/2** | 切换重建；1.5 s 内无任何 bridge2 apply |
| **V6** 地址 disable/enable（板级 E2） | V2 后 disable→enable | disable=`X`；enable 后仍 **`I`** | 无 R | 无 | — | 重算未被触发 |
| **V3** 同值重下发（E3） | V2/V6 后 `set vlan-filtering=yes` | **无 `I`** | **R** | **在** | **2/2** | **仅 `__dev_change_flags`（1012.077），无 `br_del`/`br_add`** → 纯用户态重算，不重建 |
| **V4** 创建即 filtering=yes | `add … vlan-filtering=yes`→端口→VLAN→地址 192.168.174.1/24 | **无 `I`** | R | 在 | 2/2 | 单次 `br_add`，**无重建**（无值变化） |
| **V5** 等待与内核 flap | V2 后 60 s 读；随后内核 `ip link down/up`、MTU 1400→1500 | 初始 **`I`**；60 s 后 **`I`**；flap 后 **`I`**；MTU 后 **`I`** | 无 R | 无 | — | 见下 D5（矩阵内 flap 子测因选错内核桥被 `d5_final` 取代） |
| **D5（修正后）** | 干净 V2 同序（br-d5b；内核 br0 ifindex 25）→`ip link set br0 down/up`→MTU 1400/1500→E3 | 初始 **`I`**；flap 后 **`I`**；MTU 后 **`I`**；E3 后 **无 `I`** | E3 后 R | E3 后在 | E3 后 2/2 | flap：`dev_flags`+`br_stpdis/stpen`；MTU：**零 kprobe**（纯 netlink）；E3：仅 `dev_flags`（1927.594），**不重建** |

补充复现：另以 br-s（有地址、有真实流量：桥地址 `10.0.3.15/24` ping slirp 网关 5/5）执行一次值变化切换，ftrace 记录 `br_del` 1528.421→`br_add` 1528.595，切换后地址同样变 `I`（第三次独立 V1 类复现）。

### 2.4 机制精化与本波对根因报告待证项的更新

- **已确认（新增）**：
  - **C8**：值变化 `vlan-filtering` 切换在我方 #140 上**必然重建桥**（`br_del_bridge`+`br_add_bridge`，ifindex 变化；netlink 同步可见）。
  - **C9**：**同值** `vlan-filtering=yes` 不重建（ftrace 仅 `__dev_change_flags`），其治愈效果是纯用户态重算。
  - **C10**：切换后**任意一次 bridge2 配置 apply**（V0 的 VLAN add，或 E3 的同值 set）都会使地址恢复有效；V0 的 VLAN add 未触发重建（仅 `br_ifinfo_notify`），证明是“post-up 状态重放”本身在起作用。
  - **C11**：**纯内核 netlink 事件不足以触发 net 重算**：`ip link down/up`（含 `br_stpdis/stpen`）与 MTU 变化均不改变 `I` 状态（D5=否）。
- **D1（部分回答）**：E3 的修复发生在**无内核重建**的情况下（仅 dev_flags），确认是 net 侧用户态重算；确切入口（net 对 set 的通用重算 vs bridge2 live-path 的设备 update）仍待证（#140 无 uprobes，无法在 `FUN_0002c458` 下断点）。V0 的 VLAN-add 治愈同样无重建，说明通道在用户态（bridge2 设备 update 和/或 netlink AF_SPEC VLAN 通知）；两者尚不能动态分辨。
- **D2（部分回答）**：值变化 set 走重初始化；同值 set 走 live-path apply（无重建）。`0x3ddb0`(update=0) vs `0x4d4b4`(update=1) 的消息 ID 仍未由动态证据定死。
- **D4（低置信，保留）**：我方 `ndo_open`/`ndo_stop` 调用 `br_stp_enable/disable_bridge`（ftrace 在 dev_open 与 flap 中均可见 `br_stpen`/`br_stpdis`），厂商 5.6.3 GPL 源码中这两行被注释。它是真实的代码差异，但本波已把缺口定位到“post-up 用户态重放缺失”，D4 未被证明为因果；在选项 B 失败前不建议动它。
- **D5（已答：否）**：内核 RTM_NEWLINK（down/up、MTU）不会让 net 重算 `0x400`。因此**纯内核 netlink 方案不可行**；修复必须落在 RouterOS 用户态消息通道（或未证实的 AF_SPEC VLAN 通知路径）。

### 2.5 V0 与板级同序结果的差异（如实记录）

- 板级 board10（内核 **#136**）的 T2 同序（切换后加 VLAN、再加地址）结果为 `I`；本波 QEMU（内核 **#140**）同一序列为**有效**，原因是切换后的 VLAN add 在 #140 上起到了 post-up 重放作用。
- 该差异属**我方内部 #136/#140（或交换机端口时序）差异**，不改变 Family-1 的“stock 不复现”与 Family-2 的“V1/V2/V5 在 #140 复现”结论；但它是修复设计需要覆盖的边界：**shim 必须在桥 UP 且 net 已可见之后强制一次重放，不能依赖“后续 VLAN add 恰好发生”**。
- 列为待证 T-3。

---

## 3. 收口路线建议（本波只设计，不实施）

### 3.1 选项对照

| 选项 | 判定 | 依据 |
|---|---|---|
| **A. 把 E3 正式化为官方兼容步骤** | **拒绝（作为“官方平价”）**；仅保留为板级临时绕过 | Family-1：stock 在板级同序与干净 V1/V2/V5 下均不需要 E3；E3 是分歧的**症状级绕过**，不是官方序列 |
| **B. 用户态 post-up 状态重放 shim** | **推荐（真修方向）** | C10：任意 post-up bridge2 apply 可治愈；C9：无需重建；C11：netlink 不够，必须用户态通道；不触碰官方二进制与冻结层（若纯新增用户态组件） |
| **C. 内核 bridge2 / S-1** | **备选（仅 B 不可行时）** | D5 否定了“纯 netlink 就能重算”；若走内核，须让 running 在 pre-up update 时已可见（或在 UP 后注入 net 可感知的用户态事件），属冻结层改动，需 S-1 豁免、可回滚 patch 与官方行为说明 |
| **D. 改官方 net/bridge2 二进制** | **排除** | 二进制红线 |
| **E. 调整配置顺序（VLAN 先行/地址最后）** | **无效（除 E3 外）** | V1/V2 均已覆盖；唯一有效的用户可见动作是 post-up 的同值/等价 apply |

### 3.2 选项 B 的设计要点（供闭环波实施）

1. **触发点**：监听内核 netlink `RTM_NEWLINK`，识别“RouterOS 桥 netdev 从重建后的 DOWN/无 running 变为 `IFF_UP`（且 net 已处理该事件）”的时刻；或更稳妥地，在桥 UP 后固定延迟（本波 V0 证明 +1.5 s 的 apply 有效；最小延迟待测）执行一次。
2. **动作**：按官方 `bridge2 FUN_00036ee0`/`FUN_00039558` 的消息格式向 `net` 发送一次设备 update：`0x10003` STAT_LINK + `0x10005` 接口名（+ `0x10001=0xc`），触发 `net FUN_0003ab20 → FUN_0002c458` 重算 device `0x400`。
3. **证据基础**：C10（V0 的 post-up VLAN add 自愈）、C9（E3 无重建自愈）、C11（netlink 不够）。
4. **风险/待证**：
   - **D6**：消息总线接入可行性与 sender id/注册约束；`net` 是否接受非 `bridge2` 进程的同格式 update。
   - **最小重放时序**：必须晚于 net 对桥 UP 的 netlink 处理；+1.5 s 已证有效，最小值未测。
   - **板级 #136**：需在真机复核 shim 与官方 net 的兼容性及启动时序（板卡波次）。
   - **命名空间/chroot**：shim 需与 `net` 处于同一 netns/消息域（本波 compat 中 `net` 与 dbgsh 同 netns，可直接观测 br0）。
5. **S-1**：若仅新增用户态组件，不需要；若需在 packet_hook/switch/内核侧增加通知出口，需按冻结层流程评估。

### 3.3 台账建议（交闭环波执行，非本波）

- IT-BR-02 保持 PARTIAL；note 明确记录：
  1. 已由 stock CHR 判别为**我方真实分歧**（非官方行为），E3 只是临时绕过；
  2. 修复方向 = 选项 B（post-up 状态重放 shim），引用本报告与证据；
  3. 板级 #136 的 V0 同序失败与 QEMU #140 自愈差异列为待证；
  4. 完成 shim 后，板级验收应按“无额外 no-op 的官方序列”判 PASS，而不是把 E3 写入官方序列。

---

## 4. 局限与待证（明确不可当结论）

| ID | 待证问题 | 现状 | 下一步 |
|---|---|---|---|
| T-1 / D6 | 选项 B 的消息总线接入：sender id/注册、net 是否接受非 bridge2 发送的同格式 update | 未验 | QEMU 原型（发一条 update，观察地址是否自愈）；REA `nv::Handler` 发送路径 |
| T-2 | post-up 重放的最小/最晚时序（必须晚于 net 处理 RTM_NEWLINK；+1.5 s 已证有效） | 未测最小值 | 受控延迟扫描（0/50/200/500 ms/1.5 s） |
| T-3 | 板级 #136 的 V0 同序失败 vs QEMU #140 的 VLAN-add 自愈 | 已记录差异 | #136 QEMU 镜像或板级复核；REA #136/#140 桥 VLAN netlink 差异 |
| T-4 | CHR 上桥重建的直接 ifindex 观测 | 无 guest shell；统计器/FDB 探测经实测无效 | 逻辑证明（同二进制+REA+板级 ifindex）；如需直接证据，需支持 shell 的官方镜像或 QEMU 内存取证 |
| T-5 | E3 重算的确切用户态入口（net 通用 set 重算 vs bridge2 live-path update vs AF_SPEC netlink 通知） | 部分回答（无重建、纯用户态） | 需要 uprobes 的内核或 REA net/libumsg 的 netlink/VLAN 处理路径 |
| T-6 | 板级 stock（真实 XG-040G-MD 启动官方系统）确认，及板级 V1/V2/V5 复现 | 本波按任务用 CHR 基线；板级属另一波 | Q2 板卡波次（若条件允许） |
| T-7 | 进程/资源清理 | 本波结束时停止自有 QEMU（精确 PID），见 §6 | — |

---

## 5. 证据索引

> 根：`$S/partial_closure/wp12s10_disc/`；`SHA256SUMS` 自校验见 §7。

### 5.1 Family-1（stock CHR）

- `family1_chr/family1_chr_clean_matrix.txt` / `.json`：C1/C2/C2b/C3/C4 完整 CLI 转录与结果。
- `family1_chr/family1_chr_repeat.txt` / `.json`：5 次同序 + 地址先行，共 6 例（端口逐例校验）。
- `family1_chr/family1_chr_transcript.txt` / `.json`：首轮 A/B/C（B/C 因端口未挂上而作废，见 §1.4 注）。
- 实例脚本：`scripts/run_chr_s10.sh`、`scripts/s10_chr_boot.py`、`scripts/s10_chr_family1.py`、`scripts/s10_chr_repeat.py`、`scripts/s10_chr_matrix_clean.py`（CHR 口令已改为 `S10_CHR_PW` 环境变量注入，交付件无明文口令）。

### 5.2 Family-2（compat #140）

- `family2_qemu/matrix2.json` / `matrix2_transcript.txt`：V0/V1/V2/V6/V3/V4/V5 全部步骤、CLI 输出与快照。
- `family2_qemu/logs_V0.txt`、`logs_V1.txt`、`logs_V2_V6_V3.txt`、`logs_V4.txt`、`logs_V5.txt`：对应变体的 rtnetlink 日志 + ftrace 轨迹（含 trace_marker）。
- `family2_qemu/d5_final.json` / `d5_final.txt`：修正后的 D5（干净 V2 同序 → 内核 flap → MTU → E3），本波 D5 权威证据。
- `family2_qemu/setup.json`：端口归一化、kprobe 安装、rtnlmon 上传与自测。
- `family2_qemu/invalidated/`：首轮被 sshd 认证限速作废的矩阵（`matrix.*`）与两次无效 D5（`d5_corrected.*` 起步已自愈、`d5_fresh.*` 认证失败），保留以证过程透明，**不得作为结论依据**。
- 实例脚本：`scripts/run_compat_s10.sh`、`scripts/s10_compat_setup.py`、`scripts/s10_compat_matrix2.py`、`scripts/s10_d5_final.py`、`scripts/rtnlmon.c`。

### 5.3 关键外部引用（不复制，按路径引用）

- 根因报告：`$S/partial_closure/wp12s10_itbr02_vlan_addr_rea.md`（sha256 `e2260eb5…`）。
- 官方二进制（REA corpus）：`…/work/rootfs/nova/bin/net`（`fc7ab1e5…`）、`…/bridge2`（`38870f2c…`）。
- XG 官方 NPK：`…/work/routeros-7.26beta7-arm64.npk`（`29d3e0c2…`）。
- CHR 镜像：`…/qemu-xg/m3b/artifacts/chr726-unpacked/chr-7.26beta7-arm64.img`（`c814fa30…`）。
- 板级证据：`$S/board10_gsw_matrix/20_t2_vlan/supp/workaround_states.json`（e1/e2/e3）。
- 台账：`…/work/cli_test_726/results.jsonl`（本波零写入；mtime `2026-12-04 11:30:57 +0800`）。

---

## 6. 合规与清理

- 仅服务器端（`ssh -F C:/Users/hwb/.ssh/config ax3lab`）；未上板、未动串口/继电器/管理 CLI。
- 本波自有 QEMU：
  - CHR：`wp12s10-itbr/chr/qemu.pid`（最终实例 PID 2944719；首轮 2923189 已在换基线时停止）；
  - compat：`wp12s10-itbr/compat/qemu.pid`（PID 2935191）。
  - 报告完成后按精确 PID 停止并复核无残留（详见 §7 的收尾记录）。
- 未触碰其他波次的 QEMU/目录（m3b 常驻 CHR、wp12v、wp12c19prod 等均未被操作）。
- 台账 append-only：本波**未写** `results.jsonl`；未新增行。
- 凭据：CHR 为本地一次性 QEMU 实例，实验室口令经串口交互设置；交付脚本已改为环境变量注入；原始串口日志（含口令回显）保留在运行目录、不纳入交付件；证据文件扫描无口令明文。

---

## 7. 校验与收尾

- `$S/partial_closure/wp12s10_disc/SHA256SUMS`：对本目录全部证据文件自校验（`sha256sum -c`）。
- `$S/partial_closure/SHA256SUMS.wp12s10`：对本报告 + 证据目录自校验。
- 收尾记录（2026-12-04 12:23:19 CST / 04:23:19Z）：
  - compat QEMU PID **2935191** → 已停止；其 serial-hold 2935199 → 已停止；SSH mux 2942997 → 已退出；
  - CHR QEMU PID **2944719** → 已停止；其 serial-hold 2944736 → 已停止；SSH mux 2945433 → 已退出；
  - 精确 PID 复核：上述 PID 全部 `gone`；`ps -ef | grep wp12s10-itbr` 输出为空（`NO_WP12S10_PROCESS`）；
  - 其他波次 QEMU（m3b CHR、wp12v、wp12c19prod 等）未受影响；宿主侧临时解包目录 `/tmp/s10npk*` 已删除。

（报告正文结束）
