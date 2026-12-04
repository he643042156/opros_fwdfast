# wp12e — B.2 PPPoE 会话契约 REA 与实验室可行性评估

- 日期：2026-12-01（服务器时间 CST）
- 角色：B.2 wave-1（仅服务器/peer/REA；**未触碰 DUT 板卡**，未改任何源码，未构建，未做 git 操作）
- 任务书：项目交接 `HANDOFF.md` §6.B.4（B.2 PPPoE 会话建立）与本 wave 简报
- 结论一句话：**RouterOS 的 PPPoE 客户端发现/FSM 全在用户态 `/nova/bin/ppp`；内核交接走标准 AF_PPPOX + ppp_generic 通道，但官方 5.6.3 内核使用 34 字节扩展 `sockaddr_pppox`（末尾 4 字节为 802.1Q TCI），我们 6.18.60 的 stock `pppoe.ko` 只接受 30 字节并要求精确相等 —— `connect()` 必然 `-EINVAL`，真实会话在现镜像上不可能建立。这是与 WireGuard genl 缺口同级的 ABI 分歧，且是致命级。**
- 第二次分歧：官方 `ppp_generic.ko` 增加私有 ioctl `PPPIOCSMTU (0x40047433)`，我们的 6.18 `ppp_generic.ko` 未实现（返回 `-ENOTTY`）。是否致命待会话网关通过后实测；建议与上述补丁同波移植。

---

## 1. 方法与语料（R-07 / R-01 / R-10）

| 项 | 值 |
|---|---|
| 服务器 | `ax3lab` = `free@192.168.50.112`，访问一律 `ssh -F C:/Users/hwb/.ssh/config ax3lab` |
| REA | 服务器端 REA 6.10.1 + Ghidra 12.2（`tools/jdk25`、`tools/ghidra_tmp/ghidra_12.2_PUBLIC`） |
| 用户态语料 | `${W}/pseudocode_user/nova__bin__net/`（7,669 函数）与 `${W}/pseudocode_user/bndl__ppp__nova__bin__ppp/`（3,357 函数，2,914 已出伪代码；本 wave 新反编译） |
| 厂商模块语料 | `${W}/pseudocode/bndl__ppp__lib__modules__5.6.3__kernel__drivers__net__ppp__pppoe/`（既有） |
| 6.18 模块语料 | `/tmp/wp12e/pppoe618/`（本 wave 反编译 `ros-kernel/linux-6.18.60-realdev/drivers/net/ppp/pppoe.ko`） |
| 厂商补丁源 | `/home/free/ros-work/linux-5.6.3.patch`（MikroTik GPL patch）与 `/home/free/ros-work/linux-5.6.3-mtk/` |
| 6.18 源树 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev` |
| 厂商二进制 | `/home/free/xg-040g-md/fwdfast_rea/work/rootfs/`（7.26beta7 rootfs） |

其中 `${W}` = `/home/free/xg-040g-md/fwdfast_rea/work`。

关键目标哈希：

| 对象 | SHA-256 |
|---|---|
| `/nova/bin/net`（ARM32） | `fc7ab1e5a2ac23ad363a9239bd15ca71440932f12adda264653d894be9029c95` |
| `/nova/bndl/ppp/nova/bin/ppp`（ARM32，`ppp-worker` 同一文件） | `5f88a4c80837629a93c93419a9fe55a99ba966f0825ca6d3ba7839c0e6bc93e5` |
| 厂商 5.6.3 `pppoe.ko` | `cd397544d58c82356207aa425200bcdf6d8b316da8caf540305daefc144ed31b` |
| 厂商 5.6.3 `ppp_generic.ko` | `970e0d3458c031ec76b51b666649e9f87cf9656fc8a57201cedcbdd910d0e77c` |
| 厂商 5.6.3 `pppox.ko` | `a101e505a15cc4825b08fe2b91531c1cab685a5abd3686ac27365a38f1b4b462` |
| 我方 realdev 6.18.60 `pppoe.ko` | `171c46d4ab4add0bbe0d3a9899d1cc4030b39c9f1aa95512f8e6a0d0abc3b7ba` |
| 我方 realdev 6.18.60 `ppp_generic.ko` | `9ad8b8d446e7e4fad5675067eb4b98609504817defa37968215dc7660d07cecc` |
| 我方 realdev 6.18.60 `pppox.ko` | `130751ab52874cf63014d08c4e872ed27b551e6294b5faf2d44bac97e2467859` |
| 我方 `pppoefp.ko`（realdev 重建） | `b1b99cc736133707340937413c69e54d0729bdd3f779788804f255dd45e9f1b0` |
| 当前部署 `#135` initrd `initrd-fp-p0-wp12c.cpio` | `f7987f160d87862ce5e3079c4cbc103f591924f530b20df6ddc525b6d941436d` |
| 当前部署 FIT `xg-md-fwdfast-p0-wp12c.itb` | `35d00cd3f7f9d49664cb40ceb878d46b333df3fb60c4e4c16c0d9c43192685cb` |
| 新构建 `initrd-fp-p0-wp12e.cpio`（另一波，PPP 条目不变） | `517ccef8c789c0951d4db14d867c1afce14e93b54614ff159ce4b67f604eb2fb` |

> Ghidra 遗漏说明：`/nova/bin/ppp` 中若干只被 vtable 引用的方法（`0x6c378/0x6c9c4/0x6c310` 等）未被 REA 默认分析识别为函数。本 wave 用**同一服务器端 Ghidra 12.2 headless**（REA 的 provider 同一版本）按地址强制建函数后反编译；这是 REA 清单缺口，不是新工具链，证据见 `rea_evidence/06/07` 及自检 §10.3。

---

## 2. Q1 — `/interface pppoe-client add` 到内核会话的完整路径

### 2.1 net 不实现 PPPoE

- `net` 二进制中 PPPoE 相关字符串只有 `bridge-nf-filter-pppoe-tagged`（sysctl 下发），**没有任何 PADI/PADO/PADR/PADS 或 `/dev/ppp` 字符串**（`rea_evidence/01_net_vs_ppp_role.txt`）。
- PPPoE/PPP 的全部行为在 PPP 包二进制 `/nova/bndl/ppp/nova/bin/ppp`（`ppp-worker` 为其符号链接，同一 ELF）。该二进制包含：
  - 发现：`PPPoEDiscovery::initSock: PACKET_AUXDATA failed`、PADI/PADO/PADR/PADS 全码、`failed to generate host-uniq for PADI`、`PADI already in progress` 等；
  - 内核模块路径：`kernel/drivers/net/ppp/ppp_generic.ko`、`kernel/drivers/net/ppp/pppoe.ko`、`misc/pppoefp.ko`；
  - 设备：`/dev/ppp`；ioctl 错误串：`ioctl(PPPIOCGCHAN)`、`PPPIOCSMRU`、`PPPIOCSFLAGS`、`PPPIOCGIDLE`、`PPPIOCSNPMODE`、`PPPIOCSCOMPRESS`、`could not change channel MTU`、`couldn't attach to PPP unit`、`couldn't attach to channel`；
  - PPP 协议状态机：RFC1661 状态名表与 `%s received ConfAck/ConfRej ...`、`%s timeout sending ConfReq`、`IPCP`/`IPV6CP`/`LCP` 等（见 Q3）。
- `net` 仅通过 `bndl/ppp/nova/etc/net-remote/ppp.x3` 提供接口类型模型（`pppoe-in/pppoe-out/ppp-in/ppp-out/l2tp/pptp/sstp/ovpn`），即“配置面在 net、会话面在 ppp 守护进程”。

### 2.2 用户态发现（PADI/PADO/PADR/PADS）

- PADI 构造：`FUN_0002fa70`（`rea_evidence/02_padi_builder_0x2fa70.c`）。证据要点：
  - `FUN_0002a988(buf, 9, 0)` —— code 9 = PADI、session 0；
  - 追加 tag `0x103`（host-uniq，由本地生成）、`0x101`（service-name）、可选 `0x120`；
  - 失败路径打印 `failed to generate host-uniq for PADI`。
- 收发/调试打印：`FUN_0002e964` 按 code 0x09/0x07/0x19/0x65/0xa7 打印 PADI/PADO/PADR/PADS/PADT、session-id、`service-name/ac-name/host-uniq/ac-cookie/vendor-specific/relay-session-id`。
- 服务端方向（本 wave 只做契约，不展开）：`FUN_00030040` 处理 PADR 并回 PADS（code 0x65），`FUN_00031ad8` 处理 PADI/PADO 服务端逻辑。
- 发现 socket 为 AF_PACKET（`PPPoEDiscovery::initSock` 使用 `PACKET_AUXDATA`），**完全用户态**；未使用内核发现模式（无 `PPPOEIOCSFIND`/`PPPOEIOCSFWD` 调用）。

### 2.3 内核交接（field-level）

会话数据结构（从 `FUN_00033880` 的 ARM 指令级证据，`rea_evidence/03b_connect_client_disasm_0x33880.txt`）：

```text
socket(AF_PPPOX=24, SOCK_STREAM=1, PX_PROTO_OE=0)
memset(sa, 0, 30);  /* 30=sizeof(stock sockaddr_pppox) */
sa.sa_family   = AF_PPPOX (offset 0, 16-bit)
sa.sa_protocol = PX_PROTO_OE=0 (offset 2, 32-bit)
sa.sid         = htons(server-assigned session-id) (offset 6, 16-bit)
sa.remote[6]   = server MAC (offset 8)
sa.dev[16]     = interface name, "ether3" 等 (offset 14)
sa[+30 .. +33] = 4 字节扩展字段（官方内核用作 802.1Q TCI；见 Q2）
connect(fd, &sa, 0x22 /* 34 */)   ← 关键：34 字节
```

之后（全部标准 PPP ABI，地址为 `/nova/bin/ppp` 反编译地址）：

| 步骤 | 函数 | 证据 |
|---|---|---|
| 创建 ppp 单元 | `FUN_0006c6e0` | `open("/dev/ppp", O_RDWR|O_NONBLOCK=0x802)`；`ioctl(fd, 0xc004743e /*PPPIOCNEWUNIT*/, &unit)`；`snprintf("ppp%u")`；fd 存对象 `+0xc`，unit 存 `+0x10` |
| 取通道号 | `FUN_0006c378` | `ioctl(*(int*)(obj+4) /*PPPoX socket*/, 0x80047437 /*PPPIOCGCHAN*/, &chan)`；失败打印 `ioctl(PPPIOCGCHAN)` |
| 绑定通道 fd | `FUN_0006c9c4` | 先经 vtable `+0x68` 调上一步取 chan；`open("/dev/ppp")` 得通道 fd 存 `+8`；`ioctl(fd+8, 0x40047438 /*PPPIOCATTCHAN*/, &chan)`；若 unit fd `+0xc` 存在则 `ioctl(fd+8, 0x4004743a /*PPPIOCONNECT*/, &unit)`；随后把 `+8`/`+0xc` 注册进 `nv::ThinRunner::addSocket` 事件循环（数据面读/写） |
| 连接单元（独立方法） | `FUN_0006c3e8` | `ioctl(fd+8, 0x4004743a, &unit)`；失败打印 `couldn't attach to PPP unit %d` |
| 通道 MTU | `FUN_0006c310` | `ioctl(fd+8, 0x40047433 /*PPPIOCSMTU，厂商私有*/, &mtu)`；失败打印 `could not change channel MTU` |
| 单元/通道参数 | `0x6c564` 等 | `PPPIOCSMRU (0x40047452)`、`PPPIOCSFLAGS (0x40047459)`、`PPPIOCGIDLE (0x8004745a)`、`PPPIOCSNPMODE (0x4008744b)`、`PPPIOCSCOMPRESS (0x400c744d)` 等标准 ioctl |

对象布局（由删除函数 `FUN_0006cb7c` 关闭 `+8`/`+0xc` 两个 fd 佐证）：

```text
+0x04  AF_PPPOX 会话 socket fd（connect() 得到）
+0x08  /dev/ppp 通道 fd（PPPIOCATTCHAN 后为 CHANNEL 类型）
+0x0c  /dev/ppp 单元 fd（PPPIOCNEWUNIT 后为 INTERFACE 类型）
+0x10  ppp unit 号
+0x18  名称/前缀（用于错误日志）
```

### 2.4 Q1 结论

- 发现与 PADT 等控制报文：**用户态 ppp 守护进程自己实现**。
- 内核会话：**标准 AF_PPPOX + ppp_generic/pppoe 通道**；没有 vendor 私有的“内核发现 + attach”ioctl（除 MTU 外）。
- 但官方内核的 `sockaddr_pppox` 是 **34 字节扩展版**（stock 为 30 字节），这是本 wave 发现的致命分歧（Q2）。

---

## 3. Q2 — 内核侧契约与厂商/上游 ABI 裁决

### 3.1 致命分歧（BLOCKER）：`sockaddr_pppox` 长度 34 vs 30

| 侧 | 编译期检查（反编译原文） | 证据文件 |
|---|---|---|
| 用户态 `/nova/bin/ppp` | `connect(fd, &sa, 0x22)`（34），`sa[+0x1e]` 显式赋值 | `rea_evidence/03b_connect_client_disasm_0x33880.txt`；`04_connect_second_0x2dd50.c` |
| 厂商 5.6.3 `pppoe.ko` | `if ((param_3 != 0x22) \|\| (*(int *)(param_2 + 2) != 0)) { iVar4 = -0x16; ... }`，且读取 `*(undefined4 *)(param_2 + 0x1e)` 存入 socket `+0x3a8` | `rea_evidence/10_vendor_pppoe_connect_0x1010bc.c` |
| 我方 6.18.60 `pppoe.ko`（realdev #135） | `if ((sockaddr_len != 0x1e) \|\| (*(int *)(uservaddr + 2) != 0)) { iVar11 = -0x16; ... }` | `rea_evidence/11_realdev618_pppoe_connect_0x1017cc.c` |

- `-0x16` = `-EINVAL`。即：**官方用户态每次都传 34，我方 stock 6.18 `pppoe_connect()` 一定拒绝**；`pppoe` 会话 socket 无法进入 `PPPOX_CONNECTED`，内核不会注册 ppp 通道，后续 `PPPIOCGCHAN/ATTCHAN/CONNECT` 全部无对象。PPPoE 发现（用户态）可以完成 PADI→PADO→PADR→PADS，但**数据面永远不成立**。
- 这正好解释 WP10 的现场：peer 侧 pppd 收到 PADS 后连发 9 次 LCP ConfReq（13:47:38–13:48:02）**始终无回应**，26 s 后 `Modem hangup`/PADT（`rea_evidence/20_wp10_peer_pppd_log.txt`）。板侧 ppp 守护进程无法从内核通道收到任何 LCP 帧，因为内核会话根本没建起来。
- 厂商扩展字段的含义（`rea_evidence/12_vendor_pppoe_xmit_vlan_0x100b2c.c`）：`po+0x3a8` 非 0 时，发送路径在 14 字节以太头之外再插入 `0x8100` + TCI + `0x8864`；接收路径用 `skb->vlan_tci & 0xfff` 与该字段比较。即 **4 字节 802.1Q VLAN TCI（0 = untagged）**，官方 ppp 在 `sockaddr` 尾部携带，用于 PPPoE over VLAN 的内核贴标/匹配。
- 注意：GPL 包里的 `linux-5.6.3-mtk/include/uapi/linux/if_pppox.h` 仍是 stock 30 字节结构，**与部署二进制不一致**。按 R-01“以官方二进制为准”，此处分歧以 .ko 反编译为准；GPL 源码只能作旁证。

**裁决：DIVERGENT（致命）。** 与 B.3 WireGuard genl 缺口同级，但更前置：不是属性丢字段，而是会话根本无法创建。

### 3.2 第二分歧（非立即致命，待证）：`PPPIOCSMTU`

- 厂商 patch 在 `ppp_generic.c` 的 CHANNEL 分支新增 `case PPPIOCSMTU`（`_IOW('t',51,int) = 0x40047433`）：设置 `pch->chan->mtu`，并下调 `ppp->chan_min_mtu`（`rea_evidence/13_vendor_ppp_generic_patch.txt`）。
- 官方 ppp 在通道绑定后调用它（`FUN_0006c310`）。我方 6.18 realdev 源树**没有该 ioctl**（`grep PPPIOCSMTU` 为空），调用会得到 `-ENOTTY`，守护进程打印 `ERROR: could not change channel MTU: ...` 但函数仅返回 false。
- 致命性未定：调用点返回值是否导致拆除会话尚未在反编译中定位到（vtable 调用点归属存在多类歧义）。**建议与 3.1 同波移植厂商 hunk**，既对齐官方行为又消除未知；若先只修 3.1，则首测用 `max-mtu=auto`，并抓取该错误串判断影响。

### 3.3 其余厂商/上游差异（内核内部，非用户态 ABI）

| 差异 | 厂商 5.6.3 | 我方 6.18 realdev | 影响 |
|---|---|---|---|
| `pppoe_chan_ops.lockless` | 有（并导出 ops/net_id/xmit） | 无 lockless；ops/net_id/xmit 已按厂商需要导出（GPL） | `pppoefp.ko` 依赖导出符号；realdev 已适配，可加载 |
| PPPoE hash 表 | hlist + RCU、`jhash`/`nf_bridge_info_free` | stock 链表 + rwlock | 内部实现，无 ABI |
| `NETDEV_CHANGEMTU` | 忽略（#if 0，用户态重连） | 仍断开 PPPoE 会话 | 行为差异；本测试不改 MTU |
| `PPPIOCDETACH` | 重写为注销+释放 | 上游返回 `-EINVAL` 并告警 | 用户态未使用（二进制无 0x4004743c） |
| `PPPIOCSMAXCID`（VJ） | 删除 | 保留 | 用户态未使用 |
| 惰性 `register_netdev`（SNPMODE） | 有 | 平台初始化即注册 | 生命周期差异 |
| pppoe 发送 | 自建 eth 头 + l2mtu 检查 + VLAN TCI | `dev_hard_header` | 与 3.1 的 VLAN 扩展配套 |
| pppoefp | `pppoe_net_id/pppoe_chan_ops/pppoe_xmit` 导出 | realdev `pppoe.c` 已 `EXPORT_SYMBOL_GPL` 三者 | 我们的 `pppoefp.ko` UND 可解析 |

### 3.4 pppox 交接语义

`PPPIOCGCHAN` 在厂商与 6.18 都是：返回 `ppp_channel_index()` 并置 `PPPOX_BOUND`；6.18 额外 `synchronize_net()` 并排空已排队 skb 到 `ppp_input()`（`rea_evidence` 未单列，源树 `drivers/net/ppp/pppox.c` 对照）。这是上游对竞态的修复，不破坏 ABI，无需回退。

### 3.5 结论

- 用户态 → 内核的接口 99% 是标准 PPP/PPPoX ABI；仅 `PPPIOCSMTU` 一件私有 ioctl。
- **但 `sockaddr_pppox` 的 34 字节扩展使标准 ABI 检查失效**：我方 6.18 `pppoe.ko` 必须按官方 5.6.3 二进制补丁（接受 34 字节 + 尾部 VLAN TCI 语义），否则 B.2 无法闭环。

---

## 4. Q3 — “会话建立”在官方 RouterOS 上的形态

### 4.1 谁跑 LCP/IPCP

- **用户态 ppp 守护进程**跑完整 RFC1661 FSM（LCP/IPCP/IPV6CP），不是内核。
- 证据（`rea_evidence/15_lcp_ipcp_userspace_fsm.txt`）：
  - `0x9f9ec` 处 10 项状态名表：`initial, starting, closed, stopped, closing, stopping, req sent, ack received, ack sent, opened`（RFC1661 状态）；
  - `FUN_00082a1c`（超时事件）打印 `"%s timeout sending ConfReq"`、`"%s timeout event in %s state"`，`%s` 为协议名；
  - 字符串：`%s received ConfAck/ConfRej ...`、`%s received dup ConfReq`、`LCP received ProtRej ...`、`IPCP`/`IPV6CP`、`Initial-Received-LCP-CONFREQ` 等；
  - 内核侧只提供 `/dev/ppp` 单元/通道（`ppp_generic` 无 LCP/IPCP 实现），数据由守护进程 `read()/write()` 单元 fd 完成。
- 因此 IPCP 地址分配流程：官方 ppp 在 FSM Opened 后发 IPCP ConfReq（请求 0.0.0.0），服务端（本实验为 OpenWrt pppd）回 Nak 并给出 pool 地址（如 10.70.0.100），客户端再 ConfReq/ConfAck；RouterOS 侧把结果写入接口地址与 `/ppp active` 状态。

### 4.2 `/ppp active` 状态字段（官方二进制证据）

- 状态消息构造 `FUN_000790b0`（`rea_evidence/16_active_status_0x790b0.c`）插入字段：
  - `user`、`local-address`、`remote-address`、`caller-id`、`called-id`、`interface`。
- 官方 console 菜单库 `1090519040.mem` 的字段词表（`rea_evidence/17_cli_schema_and_transcripts.txt`）：`address, caller-id, caller-id-type, encoding, service, session-id, uptime, radius, local-address, remote-address, active`。
- 现网 7.26beta7 CLI 实测（B3C1，`TC-PPP-ACTIVE`）在无会话时 `/ppp active print detail` 为空；有会话时的**期望形态**（推导，非既测）为每个会话一行/一段 detail，包含：
  - `name`（客户端接口名，如 `ppp-lab`）、`service`（如 `xg-lab`）、`caller-id`（客户端 MAC，本实验为 `02:DE:AD:BE:EF:07`）、`address`（服务端分配的 `10.70.0.100`）、`uptime`、`encoding`（如 `xmit-...`）、`session-id`。
  - 以实际 transcript 为准；本文不把推导值当作已观测值（硬规则：配置下发 ≠ 会话建立）。

### 4.3 接口层期望

- `/interface pppoe-client print detail`（官方字段，B3C1 实测）：`name, max-mtu=auto, max-mru=auto, mrru=disabled, interface, user, profile, keepalive-timeout=10, service-name, ac-name, add-default-route, dial-on-demand, use-peer-dns, allow=pap,chap,mschap1,mschap2`。
- `/interface pppoe-client/scan interface=<if>` 是官方交互式扫描（发 PADI 列 AC），可作为**不建会话的 L2 预检**（本测试计划采用）。

---

## 5. Q4 — WP10 结论并入

- WP10 修复的是**模块 ABI 崩溃**：WP9D initrd 里 PON 树旧 `ppp_generic.ko` 的 `task_struct` 偏移不匹配，`ppp_compat_ioctl → ppp_unattached_ioctl+0x2c` 读 `net->user_ns` 崩溃；用 realdev 6.18 模块替换后，真实会话尝试不再 Oops，`/ppp active` 可返回（`rea_evidence/21_wp10_notes_ppp.txt`）。WP10 记录的 `ppp_generic.ko` 哈希是当时的 `87575cc1...`；`#135` 重建后为 `9ad8b8d4...`，属正常重建变化。
- WP10 同时记录“会话未建立（peer ppp0 DOWN，ping 0/3）”。本 wave 在协约层给出**根因**：`connect()` 34 字节 → 6.18 模块 `-EINVAL`，内核无会话；peer 的 LCP 帧无对象可匹配。WP10 的 pppd 日志（`rea_evidence/20`）与 PADS 后 9 次无回应 ConfReq 完全吻合。
- 结论：WP10 的“崩溃类 PASS”仍然成立；但“功能 PARTIAL”不是 L2/发现问题，而是**内核 PPPoE 会话 UAPI 版本分歧**。B.2 的修复面在 6.18 内核支持层（`pppoe.c`，必要时 `ppp_generic.c`），不在用户态、不在 `pppoefp.ko`。

---

## 6. 实验室可行性（Task 2）

### 6.1 现场事实（只读探测 + 允许的 peer 配置）

| 项 | 值 |
|---|---|
| peer | OpenWrt Chaos Calmer 15.05.1，kernel 4.4.60 armv7l（ipq60xx），`uname`/`/etc/openwrt_release` 已录 |
| peer 端口 | **只有 eth4 有 carrier**（`state=up carrier=1`，MAC `02:de:ad:be:ef:07`，`192.168.70.2/24`）；eth0/1/2/3 全部 down（eth2 上有一个历史遗留 `pppoe-server -C MyRouter -I eth2` PID 2345，无载波、无害，保持不动） |
| peer 软件 | **已预装**：`rp-pppoe-server 3.11-1`、`ppp 2.4.7.git-2019-05-25-3`、`ppp-mod-pppoe`、`kmod-pppoe`；`/usr/sbin/pppoe-server`（`2f839973...`）、`/usr/sbin/pppd`（`dc07f8de...`）、`/usr/lib/pppd/2.4.7/rp-pppoe.so`（`c44a382b...`）；**无需联网、无需安装** |
| peer 资源 | overlay 余量 ~4.8 MB，/tmp tmpfs 442 MB；RAM ~907 MB，其中 ~685 MB free |
| ax3lab | 仅 `ens18`（192.168.50.112/24）+ `lxdbr0`；无 192.168.70.0/24 地址/路由；`free` 无 `CAP_NET_ADMIN`（`ip route add` 返回 EPERM）；无 sudo 口令 |
| peer 控制台 | LXD `xgser` 配置把宿主 `/dev/ttyUSB2` 直通为容器 `/dev/ttyUSB2`（**并非只在宿主**：宿主设备 root:dialout，`free` 不在 dialout 组，但 privileged 容器 root 可打开；本 wave 即经 `lxc exec xgser -- perl ...` 使用 115200 8N1） |
| DUT | **本 wave 未触碰 192.168.50.136，未发任何板卡 CLI/串口/继电器操作** |

### 6.2 已执行的 peer 侧配置（可逆、离线、逐项哈希）

1. **凭据**：在 ax3lab 生成随机 PAP 测试凭据，存 `/home/free/real/wp12e/ppp_test_secret.env`（mode 600，**不入库、不入文档**；R10）。用户名与口令不在此文档出现。
2. **peer `/etc/ppp/pap-secrets`**（新建；原文件不存在）：
   - 内容：一行 `"<PPP_USER>" * "<PPP_PASS>" *`；
   - mode 600，48 B，`sha256=d033d0d8bc2703f17428a496a4506a7066c51b051316f968b37019ba25c42cc2`（在 peer 上实测与宿主机期望值一致）。
3. **peer `/tmp/wp12e/pppoe-server-options`**（tmpfs，不入 flash）：
   ```text
   require-pap
   lcp-echo-interval 10
   lcp-echo-failure 3
   ```
   `sha256=744b72172c9fec7afdffd6fe212e9db6ddeeb3fe00d465acf3acef4b3ed75877`（peer 实测）。
4. **启动 PPPoE 服务器**（eth4，即对板 `ether3` 的同一 L2 段）：
   ```text
   /usr/sbin/pppoe-server -I eth4 -C XG-LAB-AC -S xg-lab \
       -L 10.70.0.1 -R 10.70.0.100 -N 4 \
       -O /tmp/wp12e/pppoe-server-options \
       -X /tmp/wp12e/pppoe-server.pid
   ```
   - 运行态：PID `15026`，pidfile `/tmp/wp12e/pppoe-server.pid`；
   - `/proc/net/packet` 显示 AF_PACKET `Proto=8863` 绑定 `Iface=7`（eth4）inode 2565679；
   - eth4 标志仍为 `BROADCAST,MULTICAST,UP,LOWER_UP`（**未新增 PROMISC**），IP 192.168.70.2/24 不受影响；
   - 截屏/状态证据：`rea_evidence/19_peer_lab_inventory.txt`。
5. **回滚步骤（全部可逆）**：
   ```text
   kill $(cat /tmp/wp12e/pppoe-server.pid)      # 停服
   rm -f /etc/ppp/pap-secrets                    # 删除新建文件（原不存在）
   rm -rf /tmp/wp12e                             # 清 tmpfs 配置/pid
   # /etc/ppp/pppoe-server-options、/etc/ppp/options、/etc/ppp/chap-secrets 未改动
   ```
   原文件哈希：`/etc/ppp/pppoe-server-options=4f58fef1...`、`/etc/ppp/chap-secrets=6981fa17...`（未改）。

### 6.3 方案对比

| 方案 | 描述 | 可行性 | 成本/风险 | 可逆性 |
|---|---|---|---|---|
| **A（推荐）peer-hosted** | OpenWrt peer 已在板卡 `ether3` 同一 L2 段（eth4），软件已装（rp-pppoe-server 3.11） | **可行，已就绪** | 低：只在 peer 写 1 个 48 B secrets + tmpfs 配置；不碰 DUT；服务器被动响应 PADI | 高：kill + rm 两步 |
| B ax3lab-hosted | ax3lab 起 pppoe-server，经 macvlan/bridge 接入板卡段 | **不可行**：ax3lab 无物理 L2 进入 192.168.70.0/24；无 CAP_NET_ADMIN；macvlan/bridge 不能凭空产生物理段 | — | — |
| C 改线/加网卡 | ax3lab 加 USB 网卡并改接到 peer/板卡段，或重接 peer 端口 | 需物理改线（本 wave 禁止）；且段内广播会引入第三方 | 高 | 低 |

**推荐 A**。补充说明：不采用“peer 本机同口客户端回环”验证 PADO——同一 eth4 上客户端与服务器共用同一 MAC/ifindex，内核 PPPoE 会话键（sid+MAC+ifindex）会冲突，结果不可信；PADI/PADO 的有效验证留给 DUT 波（板卡 `/interface pppoe-client/scan` 与真实会话）。

---

## 7. DUT 侧会话建立测试计划（下一板卡波）

> 硬规则：只有“真实会话 + 数据面”才算 PASS；配置下发、PADI/PADO 扫描成功都不算。

### 7.0 前置门（必须满足，否则本轮只能做“负结果确认”）

- **G0 内核契约门（当前不满足）**：部署镜像的 `pppoe.ko` 必须接受官方 34 字节 `sockaddr_pppox`。`#135` 的 `pppoe.ko`（`171c46d4...`）检查 `0x1e`，实测将 `-EINVAL`。建议在授权的内核兼容波（不属于本 wave）完成：
  1. `realdev/drivers/net/ppp/pppoe.c`：接受 `sockaddr_len == 34`（或同时 30），读取 offset 30 的 `__u32 vlan` 并保存；按 `rea_evidence/12` 移植厂商 xmit/rcv 的 0x8100 TCI 贴标/匹配（官方一致性）；
  2. （建议同波）`realdev/drivers/net/ppp/ppp_generic.c` + `include/uapi/linux/ppp-ioctl.h`：按 `rea_evidence/13` 移植 `PPPIOCSMTU (0x40047433)` 与 `chan_min_mtu`；
  3. 逐条 S-1 豁免条目（理由/影响面/验证）+ 独立可回退 patch；重建 `pppoe.ko`/`ppp_generic.ko`/initrd/FIT，记录新哈希；`pppoe.ko` 必须仍导出 `pppoe_xmit/pppoe_chan_ops/pppoe_net_id` 供 `pppoefp.ko`。
- **G1 实验室门**：peer `pppoe-server` 运行（PID 15026）；`pap-secrets`/options 哈希与 §6.2 一致；板 `ether3` link-ok（peer eth4 carrier=1）；在 ax3lab 上 `. /home/free/real/wp12e/ppp_test_secret.env` 可取到 `PPP_USER/PPP_PASS`（值不写入文档/仓库；归档 transcript 时口令字段替换为 `<REDACTED>`，原始串口日志按 PON R10 由实验室保管）。
- **G2 板级纪律**：R-06 单飞锁、行为级身份验证、断电 ≥30 s、RAM-only、`write-sect=0`、管理口 lan4 不做破坏性测试；CLI 只走官方交互式（PON R5）。

### 7.1 用例与步骤（CLI 逐条留存 transcript）

**T0（L2/发现预检，不需要内核会话；G0 未满足时也应做）**

```text
/interface pppoe-client/scan interface=ether3 service-name=xg-lab
```
- 期望：扫描窗口内出现 AC `XG-LAB-AC`、service `xg-lab`（对应 peer 服务器的 `-C/-S`）。
- 判据：能列出 AC = 发现链路通；**不构成会话 PASS**。
- 若 G0 未满足，可继续做 T0b 以确认预测：

**T0b（负结果确认，可选；用于验证 34/30 分歧）**

```text
/interface pppoe-client add name=ppp-lab interface=ether3 user=$PPP_USER password=$PPP_PASS \
    service-name=xg-lab ac-name=XG-LAB-AC profile=default \
    add-default-route=no use-peer-dns=no keepalive-timeout=30
```
- 期望（当前 `#135`）：peer `logread` 可见 PADS 成功、随后 LCP ConfReq 无回应；板 `/ppp active` 为空；板不崩（WP10 崩溃修复保持）。
- 该结果用于证明“发现正常、内核会话未建”，**不是验收 PASS**；完成后立即 remove。

**T1（正式会话，G0 通过后的新镜像）**

1. 配置（同一命令；`service-name`/`ac-name` 显式匹配 lab 服务器）：
   ```text
   /interface pppoe-client add name=ppp-lab interface=ether3 user=$PPP_USER password=$PPP_PASS \
       service-name=xg-lab ac-name=XG-LAB-AC profile=default \
       add-default-route=no use-peer-dns=no keepalive-timeout=30
   /interface pppoe-client print detail where name=ppp-lab
   ```
2. 等待 10–30 s（LCP+PAP+IPCP），采集：
   ```text
   /interface pppoe-client print detail where name=ppp-lab
   /ppp active print detail
   /ip address print detail
   /log print where topics~"ppp"
   ```
3. 期望：
   - `/ppp active print detail` 出现会话，字段含 `name="ppp-lab"`、`service="xg-lab"`、`caller-id="02:DE:AD:BE:EF:07"`（peer MAC）、`address=10.70.0.100`、`uptime` 增长、`encoding`/`session-id` 有值（字段集合见 §4.2；具体文本以 transcript 为准）；
   - `/ip address print detail` 出现 `10.70.0.100/32`（或 /32 peer 10.70.0.1）动态地址；
   - peer 侧 `logread`：`PAP authentication succeeded`、`local IP address 10.70.0.1`、`remote IP address 10.70.0.100`；
   - 板 `dmesg`/串口无 Oops/BUG/panic，`/sys/kernel/fp_*` 无异常。

**T2（数据面双向）**

```text
/ping 10.70.0.1 count=5
/interface print stats where name=ppp-lab
```
peer 侧（串口）：
```text
ping -c 5 10.70.0.100
ifconfig ppp0
```
- 判据：双向 5/5 通、0% loss；板 `rx-byte/tx-byte` 与 peer `ppp0 RX/TX bytes` 均有真实增量；不得以“配置存在”代替。

**T3（负向对照：错误口令）**

1. 先清理再以错误口令重建（错误口令取同一实验室秘密的故意变体，不写入文档）：
   ```text
   /interface pppoe-client remove [find name=ppp-lab]
   /interface pppoe-client add name=ppp-lab-bad interface=ether3 user=$PPP_USER password=<WRONG> \
       service-name=xg-lab ac-name=XG-LAB-AC profile=default add-default-route=no use-peer-dns=no
   ```
2. 期望：**无会话**——`/ppp active` 为空、无 `10.70.0.100` 地址、peer `logread` 出现 `PAP authentication failed`（或 CHAP 失败，服务器 `require-pap` 时客户端会走 PAP）；
3. 允许出现“发现成功但认证失败”；这不影响负向判据。

**T4（清理与基线）**

```text
/interface pppoe-client remove [find name=ppp-lab]
/interface pppoe-client remove [find name=ppp-lab-bad]
/ppp active print
/export terse
```
- 判据：测试对象全部清除；`export` 相对本 boot 基线 **0 增 0 删**；`/system routerboard print` 的 `write-sect-since-reboot=0`；0 新 Oops；单飞锁释放；串口日志归档。

### 7.2 证据清单（每项均落盘）

- DUT：串口全量日志、各步 CLI transcript（官方交互式）、`/log print`、`dmesg`、`/export terse` 前后 diff、`write-sect`、模块哈希（板侧 `sha256sum /ros/lib/modules/6.18.60/.../pppoe.ko` 必须等于镜像构建值）。
- peer：`logread` 会话窗口、`ps`/`/proc/net/packet`、`ppp0` 统计。
- 实验拓扑快照：peer eth4 MAC/link、板 ether3 link、服务器 AC/service 配置。

### 7.3 预期失败点与升级路径

| 现象 | 判定 | 下一步 |
|---|---|---|
| T0 看不到 AC | 发现/L2 问题 | 查 peer 服务器进程/eth4 载波/板 ether3 link；查板 ppp 守护进程日志 |
| T0b：PADS 成功、LCP 无回应 | 与 34/30 分歧一致 | 执行 G0 内核补丁波 |
| G0 补丁后仍 LCP 无回应 | 通道绑定/数据面问题 | 抓板 `dmesg`、`/log`；检查 `PPPIOCATTCHAN/CONNECT` 与 `pppoefp` 加载；必要时对 `ppp_generic` 的 CHANNEL 分支做 static-key/调试 |
| 会话 up 但 ping 不通 | IPCP/路由问题 | 查 `/ip address`、`/ip route`、peer `ppp0`；确认 `add-default-route=no` 下用直连地址 |
| `could not change channel MTU` 出现且会话仍失败 | SMTU 致命 | 移植 `PPPIOCSMTU`（§3.2） |

---

## 8. 风险与开放问题

1. **R1（阻塞）**：34 字节 `sockaddr_pppox` 与 6.18 stock `pppoe.ko` 不兼容。未打补丁的任何会话测试都会失败；这是契约级，不是 L2。
2. **R2（高）**：`PPPIOCSMTU` 私有 ioctl 的致命性未证；建议同波移植。
3. **R3（中）**：`pppoefp.ko` 与我方 realdev `pppoe.ko`/`ppp_generic.ko` 的符号/字段耦合（`pppoe_chan_ops`、`ppp_start_xmit`、`ppp_get_stats`）虽已构建通过，但会话数据面首跑需观察是否 oops/告警；不得以“模块加载成功”代替数据面。
4. **R4（中）**：`sockaddr` 尾部 VLAN TCI 的官方语义来自 .ko 反编译（GPL 头文件未同步）。首测 untagged（TCI=0）；VLAN 场景另立验收，不在本计划 PASS 范围。
5. **R5（低）**：peer 重启会清空 `/tmp/wp12e`（服务器进程与 options），`pap-secrets` 持久；重启后按 §6.2 第 4 步重启服务器即可（凭据仍有效）。
6. **R6（低）**：WP10 的 `ppp_compat_ioctl` 修复（blocker 字段偏移）必须保持；本轮内核补丁不得改变 `task_struct` ABI 或 compat ioctl 路径。
7. **开放**：`/ppp active` 的 exact detail 文本、`encoding`/`session-id` 取值来源与显示；以实测 transcript 固化，不预先写死。
8. **开放**：官方 ppp 是否在 `max-mtu=auto` 下仍调用 `PPPIOCSMTU`（调用点归属未定位）；由 T1 的 `/log` 与 `-ENOTTY` 错误串判定。

---

## 9. 交付物

| 项 | 路径 |
|---|---|
| 本文档 | `$S/ppp/wp12e_pppoe_rea.md` |
| 证据目录 | `$S/ppp/rea_evidence/`（23 个文件，含 `README.md` 索引） |
| 校验和 | `$S/ppp/SHA256SUMS.wp12e_ppp`（排除自身；`sha256sum -c` 自校验） |

其中 `$S=/home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod/realdevice_merge/staging/wp12`。

---

## 10. 自检（self-check）

### 10.1 规则合规

- [x] **未触碰 DUT**（192.168.50.136）：无板卡 CLI、无串口/继电器、无 ping/路由经板；板保持 `#135` 状态未动。
- [x] **未改源码 / 未构建 / 未 git**：仅服务器端反编译、只读语料分析、peer（实验设备）配置。
- [x] **R-07**：所有 ARM/arm64 反汇编/伪代码均在 ax3lab 服务器端，ssh 全部带 `-F`；未用 Windows 侧 objdump 对 ARM ELF 下结论。
- [x] **R-01/R-10**：每条结论给出函数地址/语料文件/哈希；官方二进制（.ko）与 GPL 源码冲突处按二进制记录。
- [x] **PON R10**：PPPoE 测试口令未写入本文件、未入库；仅存实验室 `/home/free/real/wp12e/ppp_test_secret.env`（600）。
- [x] **PON R5**：DUT 验收只走官方交互式 CLI transcript（计划 §7）。
- [x] **R-06**：本 wave 未持板、不耗 boot 预算。
- [x] 未触碰 `$S/wg/`、`$S/switch/`。

### 10.2 结论证据对照（抽样）

| 结论 | 证据 |
|---|---|
| net 不做 PPPoE 发现 | net 字符串无 PADI 等；ppp 二进制有全套（`01`） |
| 发现是用户态 AF_PACKET | `PPPoEDiscovery::initSock: PACKET_AUXDATA failed`；`FUN_0002fa70` 构造 PADI（`02`） |
| 内核交接标准 ABI | `0x6c378` GCHAN、`0x6c9c4` ATTCHAN+CONNECT、`0x6c6e0` NEWUNIT（`05/06/07/08`） |
| 官方 sockaddr 34 字节 | 用户态 `connect(...,0x22)` + 厂商 `param_3 != 0x22` + 尾部 `+0x1e` 字段（`03b/10`） |
| 我方 6.18 只收 30 字节 | realdev `pppoe.ko` `sockaddr_len != 0x1e`（`11`） |
| 尾部字段为 VLAN TCI | 厂商 xmit `0x8100` + TCI 贴标、rcv `vlan_tci & 0xfff` 匹配（`12`） |
| LCP/IPCP 用户态 | RFC1661 状态表 + FSM 字符串（`15`） |
| WP10 现场解释 | peer pppd 日志：PADS 后 9×ConfReq 无回应（`20`） |
| peer 可行且已就绪 | 已装 rp-pppoe-server/ppp；eth4 carrier；服务器 PID/套接字/哈希（`19`） |

### 10.3 工具链偏差说明

- REA 默认分析遗漏了 `/nova/bin/ppp` 中仅由 vtable 引用的 8 个方法（含 `0x6c378/0x6c9c4`）。本 wave 用**同一服务器端 Ghidra 12.2**（REA 的 provider 同版本）的 `analyzeHeadless` 在指定地址强制建函数并反编译，脚本 `DecompAt.java` 与输出原文留存于服务器 `/tmp/wp12e/ghidra_at2.out`，摘录见 `rea_evidence/06/07`。该偏差已按 R-10 记录；不影响“以官方二进制为准”的结论（指令与常量均来自同一 ELF）。
- 反编译语料生成：REA 6.10.1 `decompile-all`，`target_sha256` 与 §1 哈希一致。

### 10.4 未完成/待证（诚实登记）

- `PPPIOCSMTU` 调用点是否致命：**未证**（§3.2 / R2）。
- `sockaddr` 尾部字段的**用户态来源**（会话对象 `+0x334` 的上游字段名/语义）：**部分未证**；其在内核侧的 VLAN TCI 语义已由 xmit/rcv 反编译证实。
- 官方 `/ppp active` 的真实 detail 文本：**未观测**（无会话）；以 §4.2 字段集合为契约，实测固化。
- peer 重启后的服务器持久化：不持久（/tmp），已在 R5 登记。

### 10.5 哈希自校验

- `SHA256SUMS.wp12e_ppp` 覆盖 `$S/ppp/` 下除自身外的全部文件；生成后在服务器 `cd $S/ppp && sha256sum -c SHA256SUMS.wp12e_ppp`，结果记录于交付报告（0 失败）。
