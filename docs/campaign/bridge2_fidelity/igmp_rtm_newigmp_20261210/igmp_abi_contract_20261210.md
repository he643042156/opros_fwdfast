# IGMP 0x73 私有 Netlink ABI 双向契约与移植设计（XG-040G-MD / 官方 RouterOS 7.26beta7）

- 日期：2026-12-10
- 波次：用户裁定「IGMP 0x73 缺口立项完成实现」的 S-7 第①步（REA 契约研究）+ 第②步设计半（移植设计）；**本波不写代码、不改内核/模块源码、不上板**。
- 范围：
  - 官方 `bridge2.ko`（内核侧）：`sha256 e492c37ed6e34279f7dc1750fb9a3f84a60d32b770044957425b629106e89ab7`（352,216 B），`/home/free/xg-040g-md/pon/rootfs726/lib/modules/5.6.3/net/bridge/bridge2.ko`，与 `work/rootfs/...` 同一文件。
  - 官方 `/nova/bin/bridge2`（用户态）：`sha256 38870f2c054e1b476752a906e939d252795f7443a40af181091a6207a26d08a0`（305,668 B），`/home/free/xg-040g-md/pon/rootfs726/nova/bin/bridge2`。
  - 我方移植内核 `linux-6.18.60-realdev`（#149，`.config sha256 0e24335f99e5b4e3c76962b1022ff535640b03cfb6aced24eb2f67d60090bc78`）。
  - 我方 `bridge2` 源码：`work/fwdfast_kmod/bridge2/`（= `git/opros_fwdfast/modules/bridge2/`，HEAD `c279030c05eb47788d4030c77d2e0260f7a46100`）。
- 前序报告：`igmp_version_behavior_20261209.md`（`sha256 5ef19665577ec5a7dd8c85fca1be87a215eada56e0682b46f35fbd07f1df1a52`）。
- 约束执行：全程服务器端 REA（REA CLI 6.10.1 + Ghidra 12.2）；未使用裸 objdump 作为主证据（本报告所有指令级引文均来自 REA 的 `instructions`/`decompile` 视图）；未上板、未跑 QEMU、未改官方二进制、未 commit/push。
- 结论口径：行为以官方二进制为准（R-01 / S-1 / S-7）；未知项显式标「假设/待证」，不做猜测结论（R-10 / S-10）。

---

## 0. 结论摘要

### 0.1 双向 ABI 契约（一句话版）

| 方向 | 传输 | nlmsg type | 头部 | 属性 | 组播组 | 官方证据 |
|---|---|---|---|---|---|---|
| 内核 → 用户态（镜像/通知） | NETLINK_ROUTE 广播 | `0x73` (`RTM_NEWIGMP`) | `br_port_msg{family=AF_BRIDGE(7), ifindex=桥设备 ifindex}` | **顶层 nest type=3（`MDBA_IGMP`）**，内层 `1=PCKT`（以调用点 skb 几何为准的完整以太帧：`data-ETH_HLEN` 起 `len+ETH_HLEN` 字节；VLAN 由 attr3 单独携带）、`2=PORT`（端口 ifindex，u32）、`3=VID`（u16） | `34` (`RTNLGRP_BRIGMP`) | 官方 `bridge2.ko` `br_igmp_notify@0x123a80`；`br_mdb_init@0x123ca4`；vendor `gpl/bridge2/br_mdb.c:937-1003` |
| 用户态 → 内核（注入） | NETLINK_ROUTE 单播到内核（pid=0） | `0x73` | `br_port_msg{family=AF_BRIDGE(7), ifindex=桥设备 ifindex（doit 不读）}`；flags=`0x0005`（REQUEST\|ACK） | **平铺属性**：`1=PCKT`（完整以太帧）、`2=PORT`（u32 端口 ifindex，内核只取低 16 位）、`3=VID`（u16，**三个属性都必须存在**） | 不适用（单播） | 官方 `bridge2.ko` `br_igmp_add@0x121f68`；vendor `gpl/bridge2/br_mdb.c:882-934`；官方用户态 `FUN_00042468@0x42468` |

**关键不对称（必须按官方实现，不要“修正”成对称）**：
1. 内核发射用的是 **nest**（顶层 attr type=3，内层 1/2/3）；内核接收解析的是 **平铺** attr 1/2/3。
2. 顶层 nest 的 attr type 与内层 VID 的 attr type **同为 3**（vendor 定义 `MDBA_IGMP=3`、`MDBA_IGMP_VID=3`）。因此“顶层 type=3 即当作 nest 进入”的解析器（官方用户态 `FUN_00032b90`）只适用于内核发射方向；注入方向的内核解析器 `nlmsg_parse_deprecated(..., maxtype=3)` 只认平铺 1/2/3。
3. VID=0 时官方用户态注入器 **省略 attr 3**（`FUN_00042468` 的 `if (vid != 0)` 分支），而官方内核 `br_igmp_add` 要求 attr 3 必须存在 → 该报文会被内核以 `-EOPNOTSUPP` 拒绝。这是官方二进制行为（可能只在 VLAN 场景使用注入），必须原样保留，不得在核心里“放宽为可缺省”。

### 0.2 行为结论

1. **内核侧触发点**：`br_multicast_rcv` 末尾，对**每一个通过 `ip_mc_check_igmp()`/`ipv6_mc_check_mld()` 校验的 IGMP/MLD 报文**（查询、v1/v2/v3 报告、离开）触发一次通知；条件为 `port != NULL && inject == 0`。非 IGMP 的链路本地组播（`-ENOMSG`/`-ENODATA` 早退路径）不通知。无速率限制、无定时器触发；每个报文一次，`GFP_ATOMIC`，失败经 `rtnl_set_sk_err(net, 34, err)` 记录。
2. **用户态行为**：官方 `/nova/bin/bridge2` 使用两套 NETLINK_ROUTE 通道——(1) `0x4d4b4` 创建的同步命令套接字（fd/portid 存 `DAT_0005b66c`，供 `0x40ff8` sendmsg+ACK 与 `0x42468` 注入使用）；(2) 外部 `nv::Netlink` 类对象的异步通知套接字（`FUN_00029dd8@0x29dd8` 经外部构造器创建，fd 在对象 `+0x10`），`0x33194@0x3343c` 对它 `setsockopt(SOL_NETLINK, NETLINK_ADD_MEMBERSHIP, 34)`。收到 `0x73` 后：解析顶层 type=3 nest → 内层 1/2/3 → 用端口 ifindex 查端口对象并校验类型/开关 → 组装内部 nova 消息（字段 1=5、2=端口对象 id、3=VID、4=原始帧）→ 投递给桥的“子对象”（由 `0x33194` 创建、消息处理器 `0x35998`）→ **case 5 把该帧以平铺 `0x73` 重新注入内核**（`FUN_00042468@0x42468` → `sendmsg` `FUN_00040ff8@0x40ff8`）。注入时 `br_multicast_rcv(..., inject=1)` 抑制再次通知，**环路上界为 1 次额外处理**，不会形成通知风暴。官方实现因此对每个被 snoop 的 IGMP 帧做两遍 MDB 处理（rx 一次 + 注入一次），这是官方行为。
3. **交换机规则链**：用户态另有一套 `SwitchRules: addIgmp rule`（`FUN_0003b784`），为 IPv4（EtherType 0x0800）/IPv6（0x86dd）下发 “IGMP snooping (IPv4/IPv6 link-local multicast)” ACL 规则，把 IGMP/MLD 帧送 CPU。该规则链与 `0x73` 通知是同一 snooping 功能的两个面，但 REA 未显示 `0x73` 处理器直接调用规则函数；规则同步由 `0x30b38/0x3dc28` 等路径驱动（详见 §4.3）。
4. **前序报告更正**：前序报告 §7.1(2) 写「`0x2b7fc.c:29`：构造并发送 netlink type 0x73」**不准确**。REA 指令级证据（§4.4）显示 `0x2b7fc` 走的是 `ioctl(nv::kernelSocket(), 0x89f0, ifname)` 私有 “bridge cmd” 路径，`0x73` 只是日志/命令参数；真正的 netlink `0x73` 注入器是 `0x42468`。
5. **其他控制路径**：用户态还有一个独立的 `AF_PACKET` 套接字，协议 `htons(0x88b5)`（`socket(0x11=AF_PACKET, 2=SOCK_DGRAM, 0xb588)`，`0x33194@0x33550`），绑定到某接口并 `PACKET_ADD_MEMBERSHIP`（SOL_PACKET=0x107），回调 `0x4c52c`。该回调经 REA 种子函数分析是一套 PPPoE/DHCP 类的状态机（按 IP 头与 MAC 比较、状态 2–10），**不是 IGMP `0x73` 路径**；本报告将其列为“互操作路径”，不在本次实现范围。

### 0.3 6.18 事实与解复用裁决（详见 §5）

| 事实 | 机器校验值 | 结论 |
|---|---|---|
| `RTM_0x73` 在 6.18 是否空闲 | `RTM_BASE=16`，`RTM_MAX=123`，`RTM_NR_MSGTYPES=108`；`RTM_GETVLAN=114`，`RTM_NEWNEXTHOPBUCKET=116`；**115(0x73) 未被枚举使用**；`msgindex(0x73)=99 < 108` | **空闲且可注册**；`rtnl_register_many` 的 `BUG_ON` 不触发 |
| 组 34 在 6.18 的归属 | `RTNLGRP_MCTP_IFADDR=34`；`RTNLGRP_BRVLAN=33`；`RTNLGRP_MAX=39`；`__RTNLGRP_MAX=40` | 34 号组**存在且可加入/广播**（`ngroups=39`，bit 33） |
| MCTP 冲突是否现实 | `# CONFIG_MCTP is not set`（#149 `.config:1516`） | 本内核**无 MCTP 发射者**，冲突仅为编号语义层面 |
| 官方 vendor 内核如何分配 34 | 5.6.3 时代主流枚举止于 `RTNLGRP_BRVLAN=33`（本地无 5.6.3 头文件；官方 vmlinux 不可解码） | 推断：vendor 在枚举尾部追加 `RTNLGRP_BRIGMP=34` 并扩大 ngroups。**标注为推断**，但被“官方用户态硬编码 34 + 官方模块传 34”双向坐实 |
| 解复用裁决 | 方案(i)：直接使用组 34 + 按 nlmsg type/结构过滤；方案(ii)：vendor 式重编号 | **推荐方案(i)**：不改 6.18 冻结 UAPI、不改 net/core 或 net/mctp；组号与官方二进制完全一致；MCTP 未编译入内核。方案(ii) 需移动 `RTNLGRP_MCTP_IFADDR` 或扩大/改写枚举，改冻结面且对官方用户态无任何收益，拒绝 |

### 0.4 我方缺口与修复规模

我方 `bridge2` 三件套整体缺失（官方有、我们无）：
- `br_igmp_notify()` 为空函数（`br_private.h:1043-1058`），调用点保留（`br_multicast.c:3956-3961`、`4036-4040`），恒不发包。
- 无 `br_igmp_add`、无 `(PF_BRIDGE,0x73)` 注册（`br_mdb.c` 全文无相关符号）。
- `br_multicast_rcv()` 丢失 `inject` 形参（6.18 形态为 `(brmctx**, pmctx**, vlan, skb, vid)`，`br_multicast.c:4046`）。

补丁规模预估：6 个文件、约 150–190 行增量（`br_private.h`、`br_mdb.c`、`br_netlink.c`、`br_multicast.c`、`br_input.c`、`br_device.c`），不改 UAPI、不改 Makefile、不新增编译单元；详见 §6。

---

## 1. 证据基线与哈希

### 1.1 官方二进制

| 对象 | 路径 | sha256 | 说明 |
|---|---|---|---|
| 官方 `bridge2.ko` | `/home/free/xg-040g-md/pon/rootfs726/lib/modules/5.6.3/net/bridge/bridge2.ko`；同文件 `work/rootfs/lib/modules/5.6.3/net/bridge/bridge2.ko` | `e492c37ed6e34279f7dc1750fb9a3f84a60d32b770044957425b629106e89ab7` | 与 2026-12-09 前序报告一致；5.6.3 ABI、ARM32 ELF |
| 官方 `/nova/bin/bridge2` | `/home/free/xg-040g-md/pon/rootfs726/nova/bin/bridge2`；同文件 `work/rootfs/nova/bin/bridge2` | `38870f2c054e1b476752a906e939d252795f7443a40af181091a6207a26d08a0` | 与前序报告一致；ELF32 ARM EABI5 |

### 1.2 既有 REA 语料（本波复用，未重新反编译全文）

| 语料 | 路径 | 关键函数 |
|---|---|---|
| 官方 bridge2.ko 伪代码 | `/home/free/xg-040g-md/fwdfast_rea/work/pseudocode/lib__modules__5.6.3__net__bridge__bridge2/functions/` | `0x123ca4.c`（`br_mdb_init`）、`0x123a80.c`（`br_igmp_notify`）、`0x121f68.c`（`br_igmp_add`）、`0x1132a4.c`（`br_multicast_rcv`） |
| 官方用户态伪代码 | `/home/free/xg-040g-md/fwdfast_rea/work/pseudocode_user/nova__bin__bridge2/functions/` | `0x33194.c`、`0x32b90.c`、`0x35998.c`、`0x42468.c`、`0x40ff8.c`、`0x29564.c`、`0x4a6b4.c`、`0x2b7fc.c`、`0x4a7a0.c`、`0x4a780.c`、`0x4d4b4.c`、`0x29dd8.c`、`0x3b784.c`、`0x2c6e8.c` 等 |

以上函数文件（含 REA 元数据：provider/profile/limitations）已复制到本波证据目录 `evidence_corpus/`，见 §1.4 与 `SHA256SUMS`。

### 1.3 本波新增 REA 证据（服务器端 REA CLI 6.10.1 + Ghidra 12.2）

工作目录：`/home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod/realdevice_merge/staging/wp12/pon_campaign/igmp_abi_contract_20261210_work/`

| 证据文件 | 内容 | 说明 |
|---|---|---|
| `rea_logs/instr_0x33194.json` | 官方用户态 `FUN_00033194` 全量指令（417 条） | 组 34 加入、AF_PACKET 0x88b5、处理函数安装 |
| `rea_logs/instr_0x42468.json` | `FUN_00042468` 全量指令（67 条） | 注入报文头/属性构造 |
| `rea_logs/instr_0x32b90.json` | `FUN_00032b90` 全量指令（139 条） | 内核→用户态报文解析 |
| `rea_logs/instr_0x2b7fc.json` | `FUN_0002b7fc` 全量指令（26 条） | 更正 ioctl 路径 |
| `rea_logs/instr_0x35998.json` | `FUN_00035998` 全量指令（965 条） | case 5 注入调用点 `0x36668` |
| `rea_logs/instr_0x4a6b4.json` | `FUN_0004a6b4` 指令 | 内部消息投递器 |
| `rea_logs/instr_ko_0x123a80.json`、`instr_ko_0x121f68.json` | 官方 bridge2.ko 两个关键函数指令 | 指令级核对属性常量 |
| `rea_logs/xrefs_0x42468.json` | 唯一调用者 `0x36668` | 注入路径唯一入口 |
| `rea_logs/xrefs_0x32b90.json` | 引用点 `0x33450/0x33454/0x3345c` | 组 34 处理函数安装 |
| `rea_logs/xrefs_0x4a6b4.json` | 8 个调用者（含 `0x32dac`、`0x35a90`） | 消息投递器 |
| `rea_logs/decomp_0x4c52c_seeded.json`、`pseudo_0x4c52c_seeded.c` | 种子函数 `0x4c52c` 伪代码 | AF_PACKET 0x88b5 回调（非 IGMP 路径） |
| `rea_logs/instr_0x4c52c_inspect.json` | `0x4c52c` 单指令与数据引用（来源 `0x33754`） | 证明该地址是回调、不在自动分析函数表内 |
| `rea_snap/seeds_bridge2_user.tsv` | `0x4c52c<TAB>function<TAB>br2_nl_sock_callback` | REA 种子文件（R-07(c) 场景） |
| `rea_logs/addr2off_0x4c52c.json` | VA↔文件偏移映射（`0x4c52c` ↔ `0x3c52c`） | 辅助证据 |

REA 证据 ID（`evidence_id`，取自各 JSON）：见 §11.4 汇总。

### 1.4 我方基线

| 对象 | sha256 |
|---|---|
| `bridge2/br_private.h` | `283dbc8fd25e4ab9d283d71402a791d11eeb8f4275bc1522e66417da7a78a9ec` |
| `bridge2/br_multicast.c` | `155b95ff55f8b787e20f3d69032a634c30c43e465b5d235a3be5d30a0604a826` |
| `bridge2/br_mdb.c` | `d8f31c1121487fc1d725cda7da695283463dd2236e315627c082d08e030534cb` |
| `bridge2/br_input.c` | `1ee1d0403fcaf41d0d50f64b68c2acafd1deeefe7afac04ce59077c97f3c881b` |
| `bridge2/br_device.c` | `f6d3080a3142384869bee9a8993c146d8688d940bc09651c50d7b60c8a7da104` |
| `bridge2/br_netlink.c` | `6ddb7ac2455592984bd3a2f7cdf036199de717acb09ead74499a797a964100bd` |
| 内核 `.config`（#149） | `0e24335f99e5b4e3c76962b1022ff535640b03cfb6aced24eb2f67d60090bc78` |
| 我方源码 git HEAD | `c279030c05eb47788d4030c77d2e0260f7a46100` |

> 目录一致性：`work/fwdfast_kmod/bridge2/`、`git/opros_fwdfast/modules/bridge2/`、`work/kernel149/modsrc/bridge2/` 三处 `br_private.h/br_multicast.c/br_mdb.c` 哈希相同（已抽查）。

---

## 2. 内核 → 用户态契约（官方 bridge2.ko 发射）

### 2.1 注册与错误路径

官方 `br_mdb_init@0x123ca4`（语料 `functions/0x123ca4.c`）：

```
rtnl_register_module(&__this_module, PF_BRIDGE=7, 0x56, NULL, br_mdb_dump, 0);
rtnl_register_module(&__this_module, PF_BRIDGE=7, 0x54, br_mdb_add,  NULL, 0);
rtnl_register_module(&__this_module, PF_BRIDGE=7, 0x55, br_mdb_del,  NULL, 0);
rtnl_register_module(&__this_module, PF_BRIDGE=7, 0x73, br_igmp_add, NULL, 0);   // ★
```

- 卸载侧 `br_mdb_uninit@0x123d48` 对应 `rtnl_unregister(PF_BRIDGE, 0x73)`。
- 官方 .ko 的外部符号（`decompile-index.json` 的 EXTERNAL 条目）：`rtnl_register_module@0x12d448`、`rtnl_unregister@0x12d700`、`rtnl_notify@0x12d5f0`、`rtnl_set_sk_err@0x12d240`、`__dev_get_by_index@0x12d298`、`eth_type_trans@0x12d1b0`、`__nla_parse@0x12d6e8`。
- 5.6.3 的 `rtnl_register_module(owner, protocol, msgtype, doit, dumpit, flags)` 在 6.18 对应 `rtnl_register_many(struct rtnl_msg_handler[])`（§5.1）。

### 2.2 发射函数 `br_igmp_notify@0x123a80`

伪代码语料：`functions/0x123a80.c`；指令级核对：`rea_logs/instr_ko_0x123a80.json`。函数签名（vendor 语义）：

```
void br_igmp_notify(struct net_bridge_port *port, struct sk_buff *in_skb, u16 vid);
```

逐字段恢复（地址均在 `0x123a80` 函数体内）：

| 字段 | 官方实现 | 证据 |
|---|---|---|
| 分配 | `nlmsg_new(rtnl_igmp_nlmsg_size(in_skb->len + ETH_HLEN), GFP_ATOMIC)`；伪代码等价 `__alloc_skb(((len + 0x15) & ~3) + 0x28, GFP_ATOMIC, 0, -1)`；失败 `rtnl_set_sk_err(net, 34, -ENOBUFS)` | `0x123a80.c:30-36`；vendor `br_mdb.c:980-1003` |
| nlmsghdr | `nlmsg_put(skb, 0, 0, 0x73, sizeof(br_port_msg)=8, 0)` → `nlmsg_type=0x73`，`nlmsg_len=24+attrs`，seq=pid=0 | `0x123a80.c:38-40`；指令 `__nlmsg_put(...,0x73,8,0)` |
| `br_port_msg` | `family = AF_BRIDGE(7)`；`ifindex = br->dev->ifindex`（**桥设备**的 ifindex，不是端口） | `0x123a80.c:41-45`；vendor `br_mdb.c:944-946` |
| 外层 nest | `nla_nest_start_noflag(skb, MDBA_IGMP=3)` → 顶层 attr type=3 | `0x123a80.c:46`（`nla_put(skb,3,0,0)` 即 nest start 内联） |
| attr 1 PCKT | `nla_put(skb, 1, in_skb->len + ETH_HLEN, in_skb->data - ETH_HLEN)` → 以调用点 skb 几何为准的完整以太帧（14B 以太头 + L3 IGMP/MLD 报文）。**VLAN 注意**：`data-ETH_HLEN` 是调用点当前几何（可能已被 `br_allowed_ingress`/硬件加速处理），VID 由 attr 3 单独携带；不要假设它一定是带 802.1Q 头的原始线缆帧 | `0x123a80.c:50-51`；vendor `br_mdb.c:952` |
| attr 2 PORT | `nla_put_u32(skb, 2, port->dev->ifindex)` → **端口设备 ifindex**，4 字节 | `0x123a80.c:52-53`；vendor `br_mdb.c:955` |
| attr 3 VID | `nla_put_u16(skb, 3, vid)` → 2 字节（调用点解析后的 VLAN id） | `0x123a80.c:54-55`；vendor `br_mdb.c:958` |
| nest 结束 | `nla_nest_end` 回填外层 nla_len | `0x123a80.c:56-60` |
| 广播 | `rtnl_notify(skb, net, 0, RTNLGRP_BRIGMP=0x22(34), NULL, GFP_ATOMIC)` | `0x123a80.c:60`；vendor `br_mdb.c:998` |
| 失败 | `rtnl_set_sk_err(net, 34, -EMSGSIZE)`（`0xffffffa6` = -90） | `0x123a80.c:75-77` |

**线格式（内核发射方向）**：

```
offset 0   nlmsghdr:  len u32 | type=0x0073 u16 | flags=0 u16 | seq=0 u32 | pid=0 u32
offset 16  br_port_msg: family=7 u8 | pad[3] | ifindex=桥 ifindex u32
offset 24  nlattr 外层: nla_len u16 | nla_type=3 u16
offset 28     nlattr PCKT: nla_len=4+(skb->len+14) u16 | nla_type=1 u16 | 以太帧字节…
              nlattr PORT: nla_len=8 u16 | nla_type=2 u16 | port ifindex u32
              nlattr VID : nla_len=6 u16 | nla_type=3 u16 | vid u16
              尾部 nlmsg 4 字节对齐
```

> 说明：`br_port_msg` 是 6.18 UAPI 既有结构（`include/uapi/linux/if_bridge.h:692`，`u8 family; u32 ifindex;`，8 字节）；`nlmsg_put` payload=8 与官方二进制一致（`0x123a80.c` 的 `__nlmsg_put(...,8,0)`）。

### 2.3 触发点、频率、锁与上下文

官方 `br_multicast_rcv@0x1132a4` 的 IPv4/IPv6 两条路径在完成 MDB 处理与统计后统一汇合：

```
joined_r0x00113770:
  if (bVar3 == 0) return uVar20;
LAB_00113464:
  br_igmp_notify(param_2,param_3,param_4);   // port, skb, vid
  return uVar20;
```

其中 `bVar7 = (param_2 != 0)`（`0x1132a4.c:123,311`），`bVar3 = bVar7 & (param_5 ^ 1)`（inject 为 `param_5`，`param_5 ^ 1` 即 `!inject`）。vendor 源码同义：`if (!inject && port) br_igmp_notify(port, skb, vid);`（`gpl/bridge2/br_multicast.c:1645-1647,1732-1734`）。

- **事件范围**：`br_multicast_ipv4_rcv()`/`br_multicast_ipv6_rcv()` 在 `ip_mc_check_igmp()`/`ipv6_mc_check_mld()` 成功后才进入 switch 分派；仅当报文是合法 IGMP/MLD（查询 0x11、v1 报告 0x12、v2 报告 0x16、离开 0x17、v3 报告 0x22；MLD 130/131/132/143）时走到函数尾部。`err == -ENOMSG`（非 IGMP 的本地组播）提前 `return 0`，**不通知**。
- **频率**：每个报文一次；无速率限制、无去重、无定时器；广播失败只影响 `rtnl_set_sk_err` 统计（`RTNLGRP_BRIGMP` 的 sk_err），不重试。
- **上下文/锁**：调用点在桥的 rx 处理路径（`br_handle_frame_finish` → `br_multicast_rcv`，rcu read lock，软中断/网络 RX 上下文）；`nlmsg_new(..., GFP_ATOMIC)` 与 `rtnl_notify(..., GFP_ATOMIC)` 满足不可睡眠约束。`br_multicast_ipv4_rcv` 内部各 MDB 操作自行加/放 `br->multicast_lock`，`br_igmp_notify` 调用点不再持有该锁。
- **skb 几何**：调用时 `skb->data` 指向 L3、`eth_type_trans()` 已建立 `mac_header`，故 `in_skb->data - ETH_HLEN` 即 14 字节以太头起始（含 VLAN 场景下 `br_allowed_ingress` 的 pull 结果，按官方语义原样复制该几何）。

---

## 3. 用户态 → 内核契约（官方 bridge2.ko 接收）

### 3.1 解析与注入 `br_igmp_add@0x121f68`

伪代码语料：`functions/0x121f68.c`；指令级核对：`rea_logs/instr_ko_0x121f68.json`。等价的 vendor 源码为 `gpl/bridge2/br_mdb.c:882-934`。

```
static int br_igmp_add(struct sk_buff *skb, struct nlmsghdr *nlh,
                       struct netlink_ext_ack *extack)
```

逐步语义（地址均在 `0x121f68` 内）：

| 步骤 | 官方行为 | 证据 |
|---|---|---|
| 头长检查 | `nlmsg_len >= 0x18`（NLMSG_HDRLEN 16 + br_port_msg 8） | `0x121f68.c` `*param_2 < 0x18` 分支 |
| 解析 | `nlmsg_parse_deprecated(nlh, sizeof(br_port_msg)=8, tb, MDBA_IGMP_MAX=3, NULL, NULL)` → 属性起点 `nlh+24`，长度 `nlmsg_len-24` | `0x121f68.c` 的 `__nla_parse(tb,3,nlh+24,nlmsg_len-24,...)`；vendor `br_mdb.c:892-894` |
| 必填校验 | `tb[1] && tb[2] && tb[3]` 全非空，否则 `pr_info` 并返回 `-EOPNOTSUPP(-0x5f)` | `0x121f68.c`；vendor `br_mdb.c:898-901` |
| VID | `vid = nla_get_u16(tb[3])` | `0x121f68.c` 读 `*(u16*)(tb3+4)`；vendor `br_mdb.c:903` |
| 端口 | `lidx = nla_get_u32(tb[2])`（vendor 存入 `uint16_t`，官方二进制只读低 16 位）→ `__dev_get_by_index(net, lidx)`；未知设备 `-ENODEV(-0x13)` | `0x121f68.c`；vendor `br_mdb.c:904-910` |
| 桥端口检查 | `netif_is_bridge_port(dev)`，否则 `-EINVAL(-0x16)` | `0x121f68.c` 的 `dev->priv_flags` 位检查；vendor `br_mdb.c:912-915` |
| 重建 skb | `pckt_len = nla_len(tb[1])`；`alloc_skb(pckt_len, GFP_ATOMIC)`；`memcpy(skb_put(...), nla_data(tb[1]), pckt_len)`；`skb->protocol = eth_type_trans(skb, dev)`；`skb_reset_network_header(skb)` | `0x121f68.c`；vendor `br_mdb.c:917-925` |
| 注入 | `p = br_port_get_rcu(skb->dev)`；`br_multicast_rcv(p->br, p, skb, vid, true)` | `0x121f68.c` 尾部；指令级为 `br_multicast_rcv(*puVar7, puVar7, skb, vid, 1)`；vendor `br_mdb.c:927-929` |
| 释放 | `kfree_skb(skb)` | `0x121f68.c` |

**线格式（用户态注入方向）**（官方用户态 `FUN_00042468@0x42468` 指令级确认）：

```
offset 0   nlmsghdr:  len=0x18+attrs u32 | type=0x0073 u16 | flags=0x0005 u16 | seq u32 | pid u32
offset 16  br_port_msg: family=7 u8 | pad[3] | ifindex=桥 ifindex u32   （内核 doit 不读 ifindex）
offset 24  nlattr PCKT: nla_len=4+帧长 u16 | nla_type=1 u16 | 完整以太帧字节…
           nlattr PORT: nla_len=8 u16 | nla_type=2 u16 | port ifindex u32
           nlattr VID : nla_len=6 u16 | nla_type=3 u16 | vid u16   ← 仅当 vid != 0 才存在
```

- nlmsghdr 的 32 位字 `0x00050073`（type=0x73、flags=0x0005）由指令 `mov r1,#0x18; strd r0,r1` 与常量 `0x50073` 确认（`0x42468@0x424a0-0x424bc`）。
- `bpm.family=7` 是 rtnetlink 核心选择 PF_BRIDGE handler 表所需的 family 字节（`rtnetlink_rcv_msg` 从 `nlmsg_data` 首字节取 family）；doit 本体不校验它。
- `bpm.ifindex` 被官方用户态填为**桥设备 ifindex**（`0x42468` 的 `local_101c = param_4`），内核 `br_igmp_add` 不使用该字段。
- 注入的 `attr 2` 是**端口设备 ifindex**（`0x42468` 的 `param_5`；调用点 `0x36668` 的 5th 栈参数 = 匹配端口对象的 `+0x34`）。
- 注入的 `attr 3` 是 `vid`（6th 栈参数，`uxth` 后 2 字节）；vid=0 时省略（§0.1 关键不对称第 3 条）。

---

## 4. 用户态契约与行为（官方 /nova/bin/bridge2）

### 4.1 Netlink 套接字建立（同步命令 + 异步通知两套）

**同步命令套接字**：`FUN_0004d4b4@0x4d4b4`（进程初始化主函数）：

- `socket(0x10, 3, 0)` = `AF_NETLINK(16)`, `SOCK_RAW(3)`, `NETLINK_ROUTE(0)`（`0x4d4b4` 内，指令级确认）。
- `setsockopt(fd, SOL_NETLINK=0x10e, NETLINK_EXT_ACK=10, &1, 4)`、`setsockopt(fd, SOL_NETLINK, NETLINK_CAP_ACK=11, &1, 4)`。
- `bind(fd, sockaddr_nl{family=AF_NETLINK, pid=0, groups=0}, 0xc)`，随后 `getsockname()` 取得内核分配的 portid；fd/portid 存入全局 `DAT_0005b66c`（malloc 的三字段结构：`[0]=fd`、`[2]=portid`）。该套接字由 `FUN_00040ff8`（sendmsg + ACK）与 `FUN_00042468`（注入）使用。

**异步通知套接字**：外部 `nv::Netlink` 类对象（`FUN_00029dd8@0x29dd8` 调外部构造器 `nv::Netlink::Netlink(obj,0,0,cb)` 创建；构造函数为 `<EXTERNAL>` 导入，实现不在本 ELF；fd 位于对象 `+0x10`）。`FUN_00033194@0x33194`（接口/桥控制对象初始化；调用者 `0x1e4d0/0x33868/0x339b8`）在 `0x3343c-0x33444`：

```
mov  r1, #0x22          ; group = 34
ldr  r0, [r8], #0x24
bl   0x29564            ; FUN_00029564(obj, 34)
```

`FUN_00029564@0x29564`：`setsockopt(*(int*)(obj+0x10), 0x10e /*SOL_NETLINK*/, 1 /*NETLINK_ADD_MEMBERSHIP*/, &group, 4)`。**官方用户态以原始组号 34 订阅 `RTNLGRP_BRIGMP`，不依赖任何枚举扩展。** 该类套接字的协议未在本 ELF 内体现；按“加入组 34 + 接收 rtnl_notify 广播”的语义推断为 `NETLINK_ROUTE`（高置信）。

同一函数在 `0x33450/0x33454/0x3345c` 写入接收处理函数（`xrefs_0x32b90.json` 证实）：`DAT_0005b6c0` 管理结构的 `[9]/[10]` 槽位 = `FUN_00032b90`。

### 4.2 接收解析 `FUN_00032b90@0x32b90`

全量指令：`rea_logs/instr_0x32b90.json`（139 条）。语义：

1. 由 `*(*param_1 + 0x14)` 查桥对象并确认状态 `+0x228 == 3`（状态 3 的业务含义未证，暂记为“已就绪”）；`FUN_000296e0(msg, 8)` 定位到 `nlh + 16 + NLMSG_ALIGN(8) = nlh+24` 的**第一个顶层属性**。
2. 遍历顶层属性（`FUN_00029730`）：
   - 仅当 `nla_type & 0x7fff == 3`（**外层 `MDBA_IGMP` nest**）时，`FUN_00029648` 取第一个内层属性，`FUN_0002968c` 迭代内层：
     - type 1 → 把 `attr+4` 起 `nla_len-4` 字节插入 packet 向量（原始以太帧）；
     - type 2 → `r9 = *(u32*)(attr+4)`（端口 ifindex，u32）；
     - type 3 → `r6 = *(u16*)(attr+4)`（VID）。
3. 若 packet 非空且端口非 0：`FUN_0002979c(DAT_0005b5f4, 端口ifindex)` 查端口对象；要求 `obj+0x48 != 0`、`obj+4 == 0x28`（对象类型）、`obj+0x68 != 0`（端口 id）。
4. 在 `r5 = *(*(obj+0x48)+0xa8)+0x13c`（该桥的“子对象”，即 `0x33194` 创建并安装 `0x35998` 处理器的对象）的端口表（`+0x128/+0x12c`，表项 0x20 字节）中，用 `[entry+0] == obj+0x68` 匹配，且 `entry+0x1b` 非 0（端口 snooping 开关）才继续。
5. 组装内部 nova 消息并投递（`FUN_0004a6b4@0x4a6b4`，调用点 `0x32dac`）：
   - 字段 1 = `5`（消息类型/动作）；
   - 字段 2 = 端口对象 id（`obj+0x68`）；
   - 字段 3 = VID（u16 零扩展）；
   - 字段 4 = raw 帧（packet 向量）；
   - 投递目标 = `r5`（桥的子对象）。

指令级细节：字段写序见 `0x32d40`（字段1=5）、`0x32d4c-0x32d68`（字段2=obj+0x68）、`0x32d6c-0x32d84`（raw 字段 4）、`0x32d88-0x32da0`（字段3=vid）、`0x32da4-0x32dac`（`bl 0x4a6b4`）。

> 结论：官方用户态对内核发射格式的解析是**严格按外层 nest type=3 + 内层 1/2/3** 实现的；`0x32b90` 本身不校验 nlmsg_type，而是按结构匹配。这也解释了为何组 34 上即使出现其他消息（如未来的 MCTP）也不会误触发：找不到 type=3 nest 或内层不匹配即忽略（Netlink 分发层是否另行按 type 预过滤未在 `0x32b90` 内体现）。
>
> 说明：内部投递入口 `FUN_0004a6b4@0x4a6b4` 的指令确认其把消息扁平化到对象缓冲、写入 `[obj+0x84]=5`，并以 5 个实参尾调用 `0x1a22c`（`obj+0xa8`, 0, buffer, 5, obj）；既有语料把 `0x1a22c` 反编译成 2 参 Timer 赋值，属 Ghidra 签名/寄存器推断产物。消息字段布局与调用链证据充分，**最后一跳（子对象处理器 `0x35998`）列为高置信推断**，由 QEMU 运行时确认。

### 4.3 注入路径 `FUN_00035998` case 5 → `FUN_00042468`

`FUN_00035998` 是 §4.2 中“桥子对象”的消息处理器（由 `0x33194` 在 `piVar7[0x33]` 安装；`0x35998.c` 首个 switch 为消息类型分派）。case 5（类型 5）：

- 取字段 2（u32，端口 id）、字段 3（u32→u16，VID）、字段 4（raw，帧数据 + 长度）。
- 在桥的对象表中按 `对象类型==0x28 && obj+0x68==字段2` 匹配端口对象。
- 调用 `FUN_00042468`（**全二进制唯一调用点 `0x36668`**，`xrefs_0x42468.json`）：
  - `param_1 = DAT_0005b66c`（NETLINK_ROUTE 控制结构：`[0]=fd`、`[2]=portid`；`FUN_00042468` 内 `*param_1` 取 fd、`param_1[2]` 取 pid）；
  - `param_2/param_3 = raw 帧指针/长度`；
  - `param_4 = [处理器对象+0xe0]+0x34`（桥 ifindex，写入 `br_port_msg.ifindex`）；
  - `param_5 = 匹配端口对象 +0x34`（端口 ifindex，写入 attr 2）；栈参数 `[sp+0]`（`0x36650`）；
  - `param_6 = vid`（`uxth`；栈参数 `[sp+4]`，`0x36640-0x36644`）。

`FUN_00042468@0x42468`（全量指令见 `instr_0x42468.json`）构造 §3.1 的平铺 `0x73` 报文，`FUN_00040ff8@0x40ff8` 执行：

- `sendmsg(fd, msghdr{msg_name=sockaddr_nl{family=AF_NETLINK(0x10), pid=0, groups=0}}, 0)`；
- 随后 `read(fd, buf, 0x2000)` 收 ACK：按 `NLMSG_ERROR(2)` 解析 `nlmsgerr.error` 与 extack 消息（`NETLINK_EXT_ACK` 已开启），失败打印 `tx nl: …` 或 `[ERR] inject igmp: …`。

**环路边界**：内核 `br_igmp_add` 以 `inject=true` 调用 `br_multicast_rcv`；后者在 `!inject && port` 条件处不再调用 `br_igmp_notify`。因此“内核通知 → 用户态注入 → 内核”只多出**一次**报文处理，**无第二次通知**，无正反馈环。

### 4.4 其他控制路径与更正

1. **私有 ioctl 路径（非 netlink）**：`FUN_0002b7fc@0x2b7fc` → `FUN_0004a7a0@0x4a7a0` → `FUN_0004a780@0x4a780`：
   - `0x2b7fc` 指令：`mov r1,#0x73` 后调用 `0x4a7a0`（`0x2b834-0x2b84c`），**不是** netlink；
   - `0x4a7a0` 以接口名与命令参数构造，调用 `FUN_0004a780(ifname, 0x89f0)`；
   - `0x4a780`：`ioctl(nv::kernelSocket(), 0x89f0, ifname)`。
   - 0x89f0 不属于 bridge2.ko（GPL `br_ioctl.c` 无此命令；我方 bridge2 源码也无），属于 RouterOS 私有 “bridge cmd”/平台契约，**不在本缺口范围**。
   - 前序报告将该路径误记为 netlink `0x73` 发送；本报告按指令级证据更正（R-10）。
2. **交换机 ACL 规则链**：`FUN_0003b784` 的 “SwitchRules: addIgmp rule” 分支（`0x3b784.c:659-696`）为 IPv4（EtherType `0x800`）/IPv6（`0x86dd`）添加 “IGMP snooping (IPv4/IPv6 link-local multicast)” 规则（字段 0x51/0x30/0x37/0x38、目的 IPv4 0xe0/掩码 0xffffff 等，动作 = 送 CPU）。`FUN_0002c6e8` 为 “remove IGMP rules”。该链路由规则同步函数（调用者 `0x30b38`、`0x3dc28`）驱动；REA 未观察到 `0x32b90`/`0x35998` 直接调用 `0x3b784`。因此它是 snooping 的**硬件面**，与 `0x73` 控制面并列，而非同一调用链。
3. **AF_PACKET 0x88b5 路径（与 IGMP 无关）**：`0x33194@0x33550` 创建 `AF_PACKET/SOCK_DGRAM/protocol htons(0x88b5)` 套接字，绑定接口并 `PACKET_ADD_MEMBERSHIP`（`0x107=SOL_PACKET, 1`，`0x336b0-0x336e0`），回调 `0x4c52c`。因 `0x4c52c` 不在 Ghidra 自动分析函数表内（R-07(c) 边界），本波用 `REA_GHIDRA_SEED_FILE` 种子函数分析（`decomp_0x4c52c_seeded.json`）：其代码为按 IP 头/MAC 比较的状态机（状态 2–10），属 PPPoE/DHCP 类处理，**不解析 IGMP**。本报告将其记为互操作路径，不纳入本次实现。

### 4.5 官方用户态对我们内核的“可观察要求”

| 要求 | 我们的实现必须满足 | 证据 |
|---|---|---|
| 组 34 上能收到 `nlmsg_type=0x73` | `rtnl_notify(..., 34, ...)` | `0x33194@0x3343c` + `0x29564` |
| 报文必须是“外层 type=3 nest + 内层 1/2/3” | `nla_nest_start_noflag(MDBA_IGMP=3)` + 内层 1/2/3 | `0x32b90` 指令 |
| attr 1 必须是**完整以太帧**（14B 头 + L3） | `in_skb->len + ETH_HLEN`、`data - ETH_HLEN` | `0x32b90` 内层 type1 整段拷入 raw |
| attr 2 是端口 ifindex（u32） | `port->dev->ifindex` | `0x32b90` 用它查端口对象 |
| attr 3 是 VID（u16） | `vid` | `0x32b90` 字段3 |
| 注入必须被内核接受并处理 | `(PF_BRIDGE,0x73)` doit + `br_multicast_rcv(inject=1)` | `0x121f68` |
| 注入不得再次通知 | `inject` 抑制 `br_igmp_notify` | `0x1132a4`、`0x121f68` |

---

## 5. Kernel 6.18.60 事实与解复用裁决

### 5.1 RTM 0x73 在 6.18 的状态（机器校验）

编译并运行基于 `ros-kernel/linux-6.18.60-realdev/include/uapi/linux/rtnetlink.h` 的宿主机小程序（服务器上 `gcc`，非二进制逆向），得到：

```
RTM_BASE=16 RTM_MAX=123 RTM_NR_MSGTYPES=108 RTM_NR_FAMILIES=27
RTM_GETVLAN=114 RTM_NEWNEXTHOPBUCKET=116 RTM_GETNEXTHOPBUCKET=118 __RTM_MAX=123
0x73=115 msgindex(0x73)=99
RTNLGRP_MCTP_IFADDR=34 RTNLGRP_BRVLAN=33 RTNLGRP_MAX=39 __RTNLGRP_MAX=40 RTNL_FAMILY_MAX=129
```

- 115（0x73）位于 `RTM_GETVLAN(114)` 与 `RTM_NEWNEXTHOPBUCKET(116)` 之间，**枚举未使用**。
- `rtnl_register_internal()`（`net/core/rtnetlink.c:388-432`）用 `rtm_msgindex(msgtype)=msgtype-RTM_BASE=99` 索引；`BUG_ON(msgindex < 0 || >= RTM_NR_MSGTYPES=108)` 不触发。
- handler 表按 family 分配 `RTM_NR_MSGTYPES` 项（`net/core/rtnetlink.c:400` `kcalloc(RTM_NR_MSGTYPES,...)`），PF_BRIDGE=7 合法（`RTNL_FAMILY_MAX=129`）。
- 分派：`rtnetlink_rcv_msg()`（`net/core/rtnetlink.c:6980-7080`）从 `nlmsg_data` 首字节取 `family`（我们的 `br_port_msg.family=7`），`type=0x73-16=99`，`rtnl_msgtype_kind(99)=99&3=RTNL_KIND_SET`；非 GET 需要 `CAP_NET_ADMIN`（官方用户态为 root）；flags 无 `RTNL_FLAG_DOIT_UNLOCKED` 时在 `rtnl_lock()` 下调用 `doit`。
- 注册 API：6.18 已无 `rtnl_register_module`，改为 `struct rtnl_msg_handler[] + rtnl_register_many()`（`include/net/rtnetlink.h:36-62`）；`__rtnl_register_many`/`__rtnl_unregister_many` 为 `EXPORT_SYMBOL_GPL`（`Module.symvers:7352-7353`），我方模块 `MODULE_LICENSE("GPL")`（`br.c:529`），可用。
- 所需符号导出（`Module.symvers` 实测）：`rtnl_notify`（EXPORT_SYMBOL，`:7359`）、`rtnl_set_sk_err`（`:7360`）、`__dev_get_by_index`（EXPORT_SYMBOL）、`eth_type_trans`（EXPORT_SYMBOL）。**无需内核补丁添加导出。**

### 5.2 组 34 的分配与 netlink 组容量

- 6.18 `include/uapi/linux/rtnetlink.h` 的 `enum rtnetlink_groups`：`RTNLGRP_BRVLAN=33`、`RTNLGRP_MCTP_IFADDR=34`、`RTNLGRP_TUNNEL=35` … `__RTNLGRP_MAX=40`，`RTNLGRP_MAX=39`。
- `rtnetlink_net_init()`（`net/core/rtnetlink.c:7145-7153`）：`cfg.groups = RTNLGRP_MAX = 39`，`netlink_kernel_create()` 使 `nlk->ngroups=39`（组号 1..39）。
- `NETLINK_ADD_MEMBERSHIP`（`net/netlink/af_netlink.c:1672-1691`）：`if (!val || val - 1 >= nlk->ngroups) return -EINVAL`；val=34 → 33 < 39 → **成功**。
- 广播：`do_one_broadcast()`（`af_netlink.c`）`p->group - 1 >= nlk->ngroups` 对 group=34 为 33<39 通过，并 `test_bit(33, nlk->groups)` 投递。
- 结论：**6.18 无需扩大组数即可承载官方组 34**。vendor 5.6.3 时代枚举止于 `RTNLGRP_BRVLAN=33`，所以 vendor 必须追加 `RTNLGRP_BRIGMP=34` 并扩大 ngroups；6.18 已经把 34 分配给了后来引入的 MCTP（`CONFIG_MCTP` 未编译），组号“名花有主”但数值空间足够。
- 官方 vendor 枚举扩展的**直接证据不可得**（官方 vmlinux 未解码、5.6.3 头文件不在本地）。判定为**推断（高置信）**：官方用户态硬编码 `setsockopt(...,34)`（`0x29564`+`0x33194@0x3343c`）且官方模块 `rtnl_notify(...,0x22)`（`0x123a80`）；若 vendor 内核未支持组 34，官方两端不可能工作。

### 5.3 解复用方案评估

**方案(i)：直接绑定原始组 34 + 按 nlmsg type/结构过滤（推荐）**
- 我方 bridge2 只在组 34 上发 `nlmsg_type=0x73`；官方用户态 `0x32b90` 按外层 type=3 nest 结构解析，非 0x73/非该结构消息自然忽略。
- 6.18 组 34 的 MCTP 归属是**名义冲突**：`# CONFIG_MCTP is not set`（`.config:1516`），内核无 MCTP 发射者；即便未来启用，标准 netlink 消费者会忽略未知 type 0x73，官方用户态也不会误解析。
- 零内核核心改动：不改 `include/uapi/linux/rtnetlink.h`、不改 `net/core/rtnetlink.c`、不改 `net/mctp`；常量放 bridge2 私有头。
- 与官方二进制行为（组号 34）逐位一致。

**方案(ii)：vendor 式枚举重编号（拒绝）**
- 需要在 6.18 里把 `RTNLGRP_BRIGMP` 插为 34 并把 `RTNLGRP_MCTP_IFADDR` 移走/改号，牵动冻结 UAPI 与 `net/mctp` 消费者；对官方用户态没有任何收益（官方硬编码 34，方案(i) 已满足）；引入不必要的 ABI/回归面。
- 仅在“必须消除组号语义共享且 MCTP 必须共存”时才有意义；本板不满足该前提。

**推荐结论**：方案(i)。桥 0x73 常量（`RTM_NEWIGMP=0x73`、`MDBA_IGMP=3`、`MDBA_IGMP_PCKT/PORT/VID=1/2/3`、`RTNLGRP_BRIGMP=34`）定义在 bridge2 私有头 `br_private.h`，并在注释中记录“与 6.18 `RTNLGRP_MCTP_IFADDR` 同号、按 nlmsg type/结构解复用”。

---

## 6. 我方 bridge2 移植设计（S-1 冻结模块修订）

### 6.1 现状与缺口位置

源码根：`/home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod/bridge2/`（= git `modules/bridge2/`，HEAD `c279030c`）。

| 缺口 | 位置（当前） | 现状 |
|---|---|---|
| `br_igmp_notify()` 空实现 | `br_private.h:1043-1058` | `static inline void ... {}`，注释已说明 ABI 缺失 |
| IPv4 调用点（no-op） | `br_multicast.c:3956-3961` | `if (p) br_igmp_notify(p, skb, vid);` |
| IPv6 调用点（no-op） | `br_multicast.c:4036-4040` | 同上 |
| `br_igmp_add` / 0x73 注册 | `br_mdb.c`（全文无） | 无 `rtnl_msg_handler` 表；`br_mdb_init` 在 5.6.3 的注册已被 6.18 ndo 化取代 |
| `inject` 形参 | `br_multicast.c:4046-4052`、`br_private.h:1062-1066/1472-1477` | 6.18 签名无 inject；notify 无抑制 |
| 调用者 | `br_input.c:193`、`br_device.c:105` | 5 参调用，需补 `false` |
| rtnl 注册入口 | `br_netlink.c:1929-1963` `br_netlink_init/fini` | 已有 `br_vlan_rtnl_init` 模式可仿 |

### 6.2 补丁文件布局与逐处改动

**补丁路径（实现波）**：`staging/wp12/pon_campaign/igmp_abi_impl_2026.../bridge2_rtm_newigmp.patch`（独立、可 `git apply -R` 回退；实现波定名）。基线哈希见 §1.4，补丁生成后登记补丁自身 sha256。

改动文件（6 个，不新增编译单元、不改 Makefile）：

1. **`br_private.h`**
   - 在 `/* br_multicast.c (RouterOS additions) */` 区域（`1043` 附近）加入私有 ABI 常量与声明：
     ```c
     /* RouterOS private RTM_NEWIGMP ABI (vendor 5.6.3; official 7.26beta7).
      * RTNLGRP_BRIGMP=34 collides with 6.18 RTNLGRP_MCTP_IFADDR; CONFIG_MCTP
      * is not set and the two are demuxed by nlmsg type / nest structure.
      */
     #define RTM_NEWIGMP       0x73
     #define RTNLGRP_BRIGMP    34
     #define MDBA_IGMP         3   /* outer nest attr type (vendor quirk: same as VID) */
     #define MDBA_IGMP_PCKT    1
     #define MDBA_IGMP_PORT    2
     #define MDBA_IGMP_VID     3
     #define MDBA_IGMP_MAX     MDBA_IGMP_VID
     void br_igmp_notify(struct net_bridge_port *port, struct sk_buff *in_skb, u16 vid);
     int br_igmp_rtnl_init(void);
     void br_igmp_rtnl_uninit(void);
     ```
   - 删除 no-op `static inline br_igmp_notify`（`1055-1058`），更新其上方注释（把“consumer 是 /routing/igmp-proxy”更正为 `/nova/bin/bridge2`，按前序报告 REA 结论）。
   - `br_multicast_rcv` 声明（`1062-1066`）与 `CONFIG_BRIDGE_IGMP_SNOOPING=n` 的桩（`1472-1477`）追加 `bool inject` 形参。
2. **`br_mdb.c`**（vendor 把 `br_igmp_*` 放在此文件；保持一致）
   - `#include <net/rtnetlink.h>`（`struct rtnl_msg_handler`）。
   - 新增 `rtnl_igmp_nlmsg_size()`、`nlmsg_populate_igmp_fill()`、`br_igmp_notify()`、`br_igmp_add()`，逐字段对齐 §2.2/§3.1（vendor 源码 `br_mdb.c:882-1003` 是结构参照，官方二进制 `0x123a80/0x121f68` 是行为基准）。
   - 新增 handler 表与 init/fini：
     ```c
     static const struct rtnl_msg_handler br_igmp_rtnl_msg_handlers[] = {
         {THIS_MODULE, PF_BRIDGE, RTM_NEWIGMP, br_igmp_add, NULL, 0},
     };
     int br_igmp_rtnl_init(void) { return rtnl_register_many(br_igmp_rtnl_msg_handlers); }
     void br_igmp_rtnl_uninit(void) { rtnl_unregister_many(br_igmp_rtnl_msg_handlers); }
     ```
   - `br_igmp_add` 的 6.18 适配点：
     - `sock_net(skb->sk)`；`nlmsg_parse_deprecated(nlh, sizeof(struct br_port_msg), tb, MDBA_IGMP_MAX, NULL, extack)`；
     - `u16 lidx = nla_get_u32(tb[MDBA_IGMP_PORT]);`（保持官方“低 16 位”语义；注意 vendor 源码的 `uint16_t = nla_get_u32` 截断写法就是官方行为）；
     - `__dev_get_by_index(net, lidx)`（导出，rtnl_lock 下）；
     - `netif_is_bridge_port(dev)`；
     - `alloc_skb(pckt_len, GFP_ATOMIC)` + `skb_put` + `memcpy(nla_data)` + `eth_type_trans` + `skb_reset_network_header`；
     - `p = br_port_get_rcu(skb->dev)`；`brmctx = &p->br->multicast_ctx; pmctx = &p->multicast_ctx;`（与 `br_input.c:147-148` 的非 VLAN 路径一致；`vlan=NULL`，故 `br_multicast_rcv` 不会切到 per-VLAN ctx）→ `br_multicast_rcv(&brmctx, &pmctx, NULL, skb, vid, true)`；
     - `kfree_skb`。
   - `br_igmp_notify` 的 6.18 适配点：
     - `struct net *net = dev_net(port->br->dev); int ifindex = port->dev->ifindex;`
     - `nlmsg_new(rtnl_igmp_nlmsg_size(in_skb->len + ETH_HLEN), GFP_ATOMIC)`；
     - `nlmsg_put(skb, 0, 0, RTM_NEWIGMP, sizeof(struct br_port_msg), 0)`；`bpm->family = AF_BRIDGE; bpm->ifindex = port->br->dev->ifindex;`
     - `nla_nest_start_noflag(skb, MDBA_IGMP)`；`nla_put(skb, MDBA_IGMP_PCKT, in_skb->len + ETH_HLEN, in_skb->data - ETH_HLEN)`；`nla_put_u32(PORT, ifindex)`；`nla_put_u16(VID, vid)`；`nla_nest_end`；`nlmsg_end`；
     - `rtnl_notify(skb, net, 0, RTNLGRP_BRIGMP, NULL, GFP_ATOMIC)`；失败 `rtnl_set_sk_err(net, RTNLGRP_BRIGMP, err)`。
3. **`br_netlink.c`**
   - `br_netlink_init()`（`1929` 起）：在 `br_vlan_rtnl_init()` 后 `br_igmp_rtnl_init()`，错误回滚（`out_link/out_af/out_vlan` 链）。
   - `br_netlink_fini()`（`1955` 起）：先 `br_igmp_rtnl_uninit()`，再 `br_vlan_rtnl_uninit()`。
4. **`br_multicast.c`**
   - `br_multicast_ipv4_rcv()`（静态，约 `3895`）与 `br_multicast_ipv6_rcv()`（约 `3980`）签名加 `bool inject`；尾部通知条件改为 `if (!inject && p)`。
   - `br_multicast_rcv()`（`4046`）签名加 `bool inject`，分派时传给两个静态函数。
5. **`br_input.c`**：`193` 调用改为 `br_multicast_rcv(&brmctx, &pmctx, vlan, skb, vid, false)`。
6. **`br_device.c`**：`105` 调用改为 `br_multicast_rcv(&brmctx, &pmctx_null, vlan, skb, vid, false)`。

### 6.3 6.18 API 映射表（vendor 5.6.3 → 6.18）

| vendor（官方 5.6.3） | 6.18（我方 #149） | 说明 |
|---|---|---|
| `rtnl_register_module(THIS_MODULE, PF_BRIDGE, 0x73, br_igmp_add, NULL, 0)` | `rtnl_register_many(br_igmp_rtnl_msg_handlers)` | 6.18 新 API，`EXPORT_SYMBOL_GPL` |
| `rtnl_unregister(PF_BRIDGE, 0x73)` | `rtnl_unregister_many(...)` | 同上 |
| `br_multicast_rcv(br, port, skb, vid, inject)` | `br_multicast_rcv(&brmctx, &pmctx, vlan, skb, vid, inject)` | 6.18 per-VLAN 上下文；注入用 `vlan=NULL` |
| `br_igmp_notify(port, skb, vid)` | 同名同义 | 实现从 no-op 恢复为真实发射 |
| `nlmsg_parse_deprecated` / `__nla_parse` | `nlmsg_parse_deprecated(nlh, 8, tb, 3, NULL, extack)` | 6.18 签名一致（`include/net/netlink.h:825`） |
| `rtnl_notify` / `rtnl_set_sk_err` | 同名 | 均为 `EXPORT_SYMBOL`，无需内核补丁 |
| `__dev_get_by_index` | 同名 | `EXPORT_SYMBOL`，rtnl_lock 下安全 |
| `eth_type_trans` | 同名 | `EXPORT_SYMBOL` |
| `GFP_ATOMIC` 分配 | 同名 | 调用点处于 RX/软中断上下文，保持原子分配 |

### 6.4 S-1 豁免条目草案

```yaml
records:
- id: IGMP-ABI-20261210
  rule: R-03 / S-1（冻结模块 bridge2 向官方二进制对齐）
  user_order: '用户 2026-12-10 裁定（逐字）："IGMP 0x73 缺口立项完成实现"。按 S-7 五步执行。'
  reason: |
    官方 7.26beta7 的 bridge2.ko 与 /nova/bin/bridge2 双向使用私有 RTM_NEWIGMP(0x73) ABI：
    内核 br_igmp_notify@0x123a80 经 RTNLGRP_BRIGMP(34) 广播外层 nest(type=3)+内层 1/2/3；
    内核 br_igmp_add@0x121f68 解析平铺 1/2/3 并 br_multicast_rcv(...,inject=1)（0x123ca4 注册 0x73）。
    用户态 0x33194 加入组 34、0x32b90 解析嵌套报文、0x35998 case 5 经 0x42468 平铺注入；
    0x42468 的唯一调用点为 0x36668；注入 suppress 再次通知（0x1132a4 的 inject 位）。
    我方移植 br_igmp_notify 为 no-op、无 0x73 注册、br_multicast_rcv 丢失 inject → 与官方行为不一致，
    导致官方用户态收不到 snooped IGMP 镜像、注入被内核拒绝（EOPNOTSUPP），交换机 snooping 控制面不完整。
    6.18 事实：0x73 空闲（RTM_GETVLAN=114 与 RTM_NEWNEXTHOPBUCKET=116 之间；msgindex 99<108）；
    组 34 有效（RTNLGRP_MAX=39；CONFIG_MCTP=n）；无需内核核心/UAPI 改动。
  implementation_surfaces:
  - 'bridge2 私有头定义 RTM_NEWIGMP/MDBA_IGMP*/RTNLGRP_BRIGMP，不改 include/uapi。'
  - 'br_mdb.c 恢复 nlmsg_populate_igmp_fill/br_igmp_notify/br_igmp_add 与 rtnl_register_many 注册。'
  - 'br_private.h/br_multicast.c/br_input.c/br_device.c 恢复 br_multicast_rcv 的 inject 形参与抑制语义。'
  - 'br_netlink.c 在 br_netlink_init/fini 中挂接 br_igmp_rtnl_init/uninit。'
  impact: |
    冻结模块 bridge2 的增量仅限上述 6 个文件；不改 UAPI、不改 Makefile、不改其他模块。
    行为影响：组 34 增加 0x73 通知（每 IGMP/MLD 报文一次，GFP_ATOMIC）；新增 (PF_BRIDGE,0x73) doit。
    与官方二进制逐字段对齐；与 6.18 RTNLGRP_MCTP_IFADDR 同号但 CONFIG_MCTP=n，按 nlmsg type/结构解复用。
    不改变 IGMP 版本默认/降级语义，不涉及 net/ipv4/igmp.c。
  validation: |
    QEMU（S-5，k149 内核 + 官方用户态）：0x73 发射布局逐字节；每报文一次；注入→MDB 更新；注入不再通知；
    缺 attr/非桥端口/未知 ifindex 负例；官方 /nova/bin/bridge2 运行无 inject 错误。
    真机（RAM-only）：ITV 组播、MDB、官方用户态日志、无 dmesg WARN、write-sect=0、回退补丁后基线一致。
  rollback: 'git apply -R bridge2_rtm_newigmp.patch；重新构建/替换 bridge2.ko；恢复 no-op 基线（源码哈希见 §1.4）。'
  status: PROPOSED — 本波设计；实现波按 S-7 执行并经用户裁定授权。
```

### 6.5 回退与构建

- 补丁独立文件，`git apply -R` 可完整回退；回退后源码哈希应回到 §1.4 的六项基线。
- 构建：仅 `make -C <kernel tree> M=modules/bridge2`（现有流程），不改 `Makefile`、不改内核 `.config`；产物 `bridge2.ko` 的 sha256 登记。
- 构建注意（项目既有教训）：单模块 modpost 会重写 `Module.symvers`，构建后必须从备份恢复（memory `single-module-modpost-rewrites-symvers`）。

---

## 7. QEMU 验证计划（S-5）

### 7.1 QEMU 可验证项（硬件无关层）

1. **内核发射**：桥 + 两个 tap 端口（复用 `work/kernel149/qemu/k149bridge.c` 的建桥/端口/注入框架），从 tap A 注入合法 IGMPv2 报告帧 → 组 34 订阅端收到 0x73，校验：
   - `nlmsg_type=0x73`、`len` 与对齐、`br_port_msg.family=7`、`ifindex=桥 ifindex`；
   - 外层 attr type=3、内层 1=完整 14+28 字节帧（逐字节等于注入帧）、2=端口 A ifindex、3=vid；
   - 每个报文恰好一条通知；查询/离开/v3 报告同样触发。
2. **注入处理**：发送平铺 0x73（attr 1/2/3）→ 返回 ACK 0；通过 RTM_NEWMDB 通知（组 26）或 RTM_GETMDB dump 验证 MDB 出现该组；`attr2` 指向 tap B 时 MDB 端口应为 B。
3. **无回环**：注入后组 34 上**不得**再出现同一帧的 0x73（inject=1 抑制）。
4. **负例**：缺 attr 3 → `-EOPNOTSUPP`；attr2 非桥端口（如 lo）→ `-EINVAL`；未知 ifindex → `-ENODEV`；family=0 → 无 handler（`-EOPNOTSUPP`）；vid=0 且缺 attr3 → `-EOPNOTSUPP`（官方注入器的真实行为）。
5. **官方用户态联调**：QEMU initrd 已含官方 `/nova/bin/bridge2` 与 `ros.insmod=.../bridge2.ko`；开启桥 igmp-snooping 后确认官方进程无 `[ERR] inject igmp`/`tx nl:` 日志，且 MDB 与软件转发正常。
6. **AF_PACKET 0x88b5 旁路**：确认该路径存在但不处理 IGMP（负向：0x88b5 上注入 IGMP 帧不会触发 0x73），避免误判。

### 7.2 现有 QEMU 基线（可直接复用）

- 启动器：`work/kernel149/qemu/k149_run.sh`（kernel `build149/arch/arm64/boot/Image.gz` sha `5402b2ba…`、initrd `initrd-k149.cpio` sha `06f4bb05…`、DTB sha `7c1859f6…`；`ros.insmod` 已含 `/bridge2.ko`）。
- 建桥/转发测试样例：`k149bridge.c`（`/ros/k149bridge`，日志 `smoke_bridge_test.log` 为 4/4 PASS 基线）。
- 实施波建议：复制启动器到本波目录，使用独立端口/套接字与独立 initrd；把 `bridge2.ko`（补丁后）与新的 IGMP 测试二进制放入 initrd；测完保留串口日志与哈希。**不修改**官方回退基线。

### 7.3 QEMU 不可验证项（必须真机）

- EN7581 交换机 ACL/addIgmp 规则实际下发与命中、0x88b5 交换芯片 trap 通道、ITV 真实组播流、硬件 snooping 计数器/寄存器、性能/软中断压力。

### 7.4 建议的 QEMU 用例表

| 用例 | 步骤 | 通过判据 |
|---|---|---|
| Q-EMIT-1 | 桥 + tapA/tapB，snooping=1；tapA 注入 IGMPv2 report 239.1.2.3 | 组 34 收到 1 条 0x73；字段/字节完全匹配 |
| Q-EMIT-2 | 依次注入 query/leave/v3 report | 每报文 1 条通知；attr1 为完整帧 |
| Q-EMIT-3 | 注入非 IGMP 组播（如 224.0.0.251 mDNS） | 无 0x73 通知 |
| Q-INJ-1 | 平铺 0x73：帧 + tapB + vid=1 | ACK 0；MDB 显示 239.x 于 tapB |
| Q-INJ-2 | 同上但 vid=0 且 attr3 存在 | ACK 0（内核接受 0） |
| Q-INJ-3 | 缺 attr3（模拟官方注入器 vid=0） | ACK -EOPNOTSUPP（与官方一致） |
| Q-INJ-4 | attr2=lo ifindex | ACK -EINVAL |
| Q-INJ-5 | 注入后观察组 34 | 无第二次 0x73 |
| Q-USER-1 | 官方 bridge2 运行 + snooping + 报告 | 无 inject 错误日志；MDB 正常 |
| Q-NEG-1 | family=0 的 0x73 | 无 handler（EOPNOTSUPP） |

---

## 8. 板级门（RAM-only；实现波第④步）

- **B1 加载/静态**：`bridge2.ko` 加载成功；`dmesg` 无 BUG/WARN（尤其 `rtmsgindex` BUG_ON、`WARN_ON(link->owner ...)`）；`/proc/kallsyms` 可见 `br_igmp_*`（若未导出则用 kprobe 地址）。
- **B2 发射**：官方 CLI 建桥 `igmp-snooping=yes`，STB/测试仪发 IGMP 报告；用 kprobe/探针统计 `br_igmp_notify` 调用与组 34 投递；官方 `/nova/bin/bridge2` 日志无 `[ERR] inject igmp`。
- **B3 MDB/转发**：`/interface bridge mdb`（或官方等价 CLI）出现组与端口；ITV 组播可播；离开后组消失。
- **B4 注入受理**：官方用户态注入路径返回 0（无 `tx nl:`/`[ERR] inject igmp`）；kprobe `br_igmp_add` 返回值 0；注入后 MDB 状态与报文一致。
- **B5 无回环/无风暴**：组 34 通知计数 ≈ IGMP 报文数 ×1；注入不再触发通知；CPU/softirq 无异常上升。
- **B6 回归**：VLAN filtering、DHCP snooping、fast-path 转发、桥端口增删不受影响；`write-sect=0`；0 oops。
- **B7 回退**：`git apply -R` + 重建/替换模块后回到 §1.4 基线哈希；行为与修复前一致（no-op）。
- 证据：串口日志、dmesg、CLI transcript、模块/补丁 sha256、write-sect、boot 台账（R-06/S-4）。

---

## 9. 风险与待证

| # | 风险/未知 | 影响 | 处置 |
|---|---|---|---|
| R1 | 官方注入器 vid=0 时省略 attr3 → 内核 `-EOPNOTSUPP` | 官方用户态对未打标帧的注入会失败并打印错误；若该路径依赖注入来同步 MDB，未打标场景可能不完整 | **保持与官方一致**（内核必须要求 attr3）；QEMU 用例 Q-INJ-3 固化；真机观察官方日志确认是否实际发生 |
| R2 | 双重处理（rx + inject） | 同一帧 MDB 处理/计数两次 | 官方行为，照做；不在内核“去重”；QEMU 确认无副作用、无回环 |
| R3 | `in_skb->data - ETH_HLEN` 在 6.18 的 VLAN/分流几何 | attr1 可能包含/漏掉 VLAN 头，导致用户态看到的“以太帧”与官方不完全一致 | 官方语义即 `data-ETH_HLEN`；QEMU 增加带 VLAN 的 IGMP 用例逐字节比对；若 6.18 几何不同，记录偏差并按官方语义选择 |
| R4 | 组 34 与 `RTNLGRP_MCTP_IFADDR` 同号 | 若未来启用 CONFIG_MCTP，双方互相收到对方消息 | 当前 CONFIG_MCTP=n；文档化；不重编号（§5.3）；启用 MCTP 前需重新评估过滤 |
| R5 | 官方用户态按结构解析、不校验 nlmsg_type | 组 34 上任何“外层 type=3 + 内层 1/2/3”的消息都会被当作 IGMP 镜像 | 我们的内核只发 0x73；其他内核子系统不构造该结构；风险可接受 |
| R6 | `rtnl_register_many` 的 `BUG_ON(msgindex...)` | 若 msgtype 超界将 panic | 0x73→99 < 108（机器校验）；实现波加 `BUILD_BUG_ON`/编译期断言 |
| R7 | 注册失败（内存/冲突） | 模块加载失败或半注册 | 按 `br_netlink_init` 现有回滚链处理；`__rtnl_register_many` 对模块自动回滚已注册项 |
| R8 | 通知在软中断上下文分配失败 | 丢镜像（仅控制面） | `rtnl_set_sk_err` 统计；与官方一致，不重试 |
| R9 | 用户态对象链（type 0x28 端口对象、`+0x1b` 开关）的精确语义 | 可能影响注入触发条件 | 已按指令级证明字段/调用链；精确业务条件留待 QEMU 运行时观察 |
| R10 | vendor 内核组 34 的枚举扩展方式 | 仅影响文档结论 | 标为推断（§5.2）；不影响 6.18 实现 |
| R11 | 6.18 per-VLAN snooping 上下文 vs 官方 5.6.3 注入无 VLAN 对象 | 开启 `BROPT_MCAST_VLAN_SNOOPING_ENABLED` 且注入 vid != 0 时，注入帧按端口基础 ctx 处理，可能与 per-VLAN MDB 语义不一致 | 官方 5.6.3 无 per-VLAN ctx，注入契约本身不带 vlan 对象；按官方语义用 `vlan=NULL`。QEMU 增加 VLAN snooping 用例观察；如需按 vid 查 ctx，须先有新 REA 证据（本波不做） |

**明确待证（不写成结论）**：
1. vendor 5.6.3 内核 `rtnetlink.h` 的枚举扩展原文（官方 vmlinux 不可解码、头文件未随 GPL 发布）。
2. 官方用户态 `entry+0x1b` 端口开关的具体业务含义（推测为 snooping/端口使能）。
3. 官方“通知→注入”同帧双处理的业务目的（硬件端口模拟/规则同步顺序），需运行时追踪。
4. 私有 ioctl 0x89f0 的提供者与语义（不在 bridge2.ko；可能为 switch.ko/平台契约），不属本缺口。

---

## 10. 实施波交接要点（可直接开工）

1. 按 §6.2 生成 `bridge2_rtm_newigmp.patch`；逐处 commit message 引用本报告 §2/§3 的 REA 地址。
2. 构建 `bridge2.ko`，记录源码/模块/补丁 sha256；恢复 `Module.symvers` 备份。
3. 按 §7 建 QEMU 用例（扩展 `k149bridge.c` 为 `k149igmp.c` 或独立二进制），先跑 Q-EMIT/Q-INJ/Q-NEG，再联调官方用户态。
4. QEMU 全绿后按 §8 上板（RAM-only），记录 B1–B7 证据。
5. 入库前补 S-1 豁免条目到波次 notes（本报告 §6.4 为草案），并按 S-7 第⑤步提交（推送仍需用户，R-09）。

---

## 11. 引用索引

### 11.1 官方 bridge2.ko（sha256 `e492c37e…`）

- `br_mdb_init@0x123ca4` — `work/pseudocode/lib__modules__5.6.3__net__bridge__bridge2/functions/0x123ca4.c`（注册 0x54/0x55/0x56/0x73）。
- `br_igmp_notify@0x123a80` — `.../functions/0x123a80.c`（type 0x73、nest 3、attrs 1/2/3、group 0x22）。
- `br_igmp_add@0x121f68` — `.../functions/0x121f68.c`（maxtype 3、attrs 1/2/3、`br_multicast_rcv(...,1)`）。
- `br_multicast_rcv@0x1132a4` — `.../functions/0x1132a4.c`（`bVar7=port!=0`、notify 条件 `port && !inject`，行 123/190/205/472）。
- EXTERNAL 符号 — `.../decompile-index.json`：`rtnl_register_module@0x12d448`、`rtnl_unregister@0x12d700`、`rtnl_notify@0x12d5f0`、`rtnl_set_sk_err@0x12d240`、`__dev_get_by_index@0x12d298`、`eth_type_trans@0x12d1b0`、`__nla_parse@0x12d6e8`。
- 指令级核对 — `igmp_abi_contract_20261210_work/rea_logs/instr_ko_0x123a80.json`、`instr_ko_0x121f68.json`。

### 11.2 官方 `/nova/bin/bridge2`（sha256 `38870f2c…`）

- `FUN_0004d4b4@0x4d4b4` — 同步命令套接字（AF_NETLINK/SOCK_RAW/NETLINK_ROUTE；EXT_ACK=10、CAP_ACK=11；bind pid=0/groups=0；fd/portid 供 `0x40ff8`/`0x42468` 使用）。
- `FUN_00033194@0x33194` — 对外部 `nv::Netlink` 对象加入组 34（指令 `0x3343c-0x33444`）、处理函数安装（`0x33450/0x33454/0x3345c`）、AF_PACKET 0x88b5（`0x33550`）。
- `FUN_00029564@0x29564` — `setsockopt(SOL_NETLINK=0x10e, ADD_MEMBERSHIP=1, &34)`。
- `FUN_00032b90@0x32b90` — 接收解析（外层 attr3 nest、内层 1/2/3；内部消息字段 1=5/2=port id/3=vid/4=raw；投递 `0x32dac`）。
- `FUN_00035998@0x35998` — 消息处理器；case 5 注入调用点 `0x36668`（参数：netlink 套接字/帧/长度/桥 ifindex/端口 ifindex/vid）。
- `FUN_00042468@0x42468` — 平铺 0x73 构造；`0x50073`、family=7、attrs 1/2/3、vid=0 省略 attr3。
- `FUN_00040ff8@0x40ff8` — `sendmsg` + ACK/`NLMSG_ERROR` 解析。
- `FUN_0004a6b4@0x4a6b4` — 内部消息投递器；xrefs 含 `0x32dac`、`0x35a90`。
- `FUN_0002b7fc@0x2b7fc` / `FUN_0004a7a0@0x4a7a0` / `FUN_0004a780@0x4a780` — 私有 ioctl 0x89f0 路径（更正前序报告）。
- `FUN_0003b784@0x3b784` — “SwitchRules: addIgmp rule”（IPv4 0x800 / IPv6 0x86dd，行 659-696）；`FUN_0002c6e8@0x2c6e8` — remove IGMP rules。
- `0x4c52c`（种子函数）— AF_PACKET 0x88b5 回调（PPPoE/DHCP 类状态机，非 IGMP）。

### 11.3 6.18 内核

- `include/uapi/linux/rtnetlink.h` — RTM 枚举（GETVLAN 114 / NEWNEXTHOPBUCKET 116 / 0x73 空位）、RTNLGRP 枚举（MCTP_IFADDR=34、MAX=39）。
- `include/uapi/linux/if_bridge.h:692` — `struct br_port_msg`。
- `include/net/rtnetlink.h:22-62` — `rtnl_kinds`、`struct rtnl_msg_handler`、`rtnl_register_many`。
- `net/core/rtnetlink.c:357-432` — handler 表、`rtm_msgindex`、`rtnl_register_internal`；`966-975` — `rtnl_notify`/`rtnl_set_sk_err` 导出；`6980-7080` — 收包分派；`7145-7153` — `cfg.groups=RTNLGRP_MAX`。
- `net/netlink/af_netlink.c:1513-1563`（broadcast）、`1672-1691`（ADD_MEMBERSHIP）、`do_one_broadcast`（group 位测试）。
- `.config:1516` — `# CONFIG_MCTP is not set`。
- 宿主机编译校验值（§5.1）。

### 11.4 本波 REA 证据

工作目录 `igmp_abi_contract_20261210_work/`；`SHA256SUMS` 覆盖全部文件。证据 ID（`evidence_id`）：

| 文件 | evidence_id |
|---|---|
| `rea_logs/instr_0x4c52c_inspect.json` | `ev_0cd9cd4f3369a073d5e2d8abd71d5ab154d090af93e3e7f0704d7d1904c1c867` |
| `rea_logs/addr2off_0x4c52c.json` | `ev_4098c83d42fadc03cfd04cb27b1e0ba248f248c276530abdd653ca8689eac3ff` |
| `rea_logs/xrefs_0x32b90.json` | `ev_69974c5319f7ee9529bf5a50c1067ba0ab772bdef769f43cc953b0e5592d38ee` |
| `rea_logs/xrefs_0x4a6b4.json` | `ev_07993295026147409e852101fe0f681d65df9c82100e8c5cb320a09e03d07047` |
| 其余 `instr_*/xrefs_*/decomp_*` | 见各 JSON 的 `evidence_id` 字段（由 SHA256SUMS 锁定文件内容） |

---

## 12. 变更记录

- 2026-12-10 首版：完成 0x73 双向 ABI 契约、官方用户态行为链、6.18 事实与解复用裁决、我方补丁设计与 QEMU/板级验证计划。无代码/配置/板级改动；新增文件为本报告与证据工作目录。
