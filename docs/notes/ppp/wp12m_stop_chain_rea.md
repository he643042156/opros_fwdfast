# wp12m — XG040G-PPP-LIFECYCLE-001 停止链内核→守护进程输入分析

- 波次：wp12m（纯分析，不上板、不构建、不改 $K、不 git）
- 对象：RouterOS 7.26beta7 `/nova/bin/ppp`（sha256 `5f88a4c80837629a93c93419a9fe55a99ba966f0825ca6d3ba7839c0e6bc93e5`）
  + 官方 5.6.3 PPP 内核模块（ppp_generic `970e0d34…`、pppoe `cd397544…`、pppox `a101e505…`）
  + 我们的 6.18.60 #140（`K=/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev`）
- 证据目录：`$S/ppp/wp12m_rea_evidence/`（01–08）
- 前序：`wp12i_lifecycle_rea.md`（状态机与窗口重建）、`wp12g_ppp_wedge_rea.md`（会话契约）、
  `wp12h_teardown_rea.md`（拆除契约）、`wp12k_pppoe_qemu_notes.md`（QEMU 复现与 server panic）

> 地址约定更正（R-10）：早期笔记的 “0x7xxxx 地址” 是 VMA；Ghidra/语料文件按**文件偏移**命名
> （VMA = 文件偏移 + 0x10000）。本笔记写作 `FO:0x…`（文件偏移），VA 另注。详见证据 01。

---

## 0. 一句话结论

逐项核对后，**没有任何“官方内核会发出、而我们 6.18.60 #140 不会发出”的可实现内核输入**
能解释该楔死：所有守护进程依赖的 provider 语义（unit fd 的 EOF/HUP/poll 唤醒、channel 断开
唤醒、PADT 解绑、pppoe errno）在 6.18 与厂商 5.6.3 上**逐条 MATCH**（证据 05）；而守护进程
对 ioctl 返回值全部丢弃、无 NP 回读，使 NP_BRIDGE/SC_CHANGE_MSS/延迟注销等差异**在 FSM 上不可见**
（证据 03/05）。剩余唯一未闭环的是**用户态次序**（close(AF_PPPOX) 先于 state 9），需要 fd 级
kprobe 才能证实（候选 6，UNPROVEN）。另有独立发现：QEMU 的 server 角色 panic 是 **我们 T2a
懒注册 + 6.18 tstats 模型**的组合缺陷，官方 5.6.3 无此路径，与 stop 链无因果关系（证据 06）。

---

## 1. 矩阵 A — 守护进程 FSM 转移 → 所需内核输入 → 官方 provider → #140 状态 → 判定

状态枚举与转移表沿用 wp12i §2.1/§2.2（本波按 VA 复核 8 个状态名，见证据 04 末段）。
下表只列**与停止/退役相关**的转移；“所需内核输入”指该转移发生前守护进程必须先从内核读到的东西。

| # | FSM 转移（FO 地址） | 所需内核输入（谁产生） | 官方 5.6.3 provider 证据 | 我们 #140 状态 | 判定 |
|---|---|---|---|---|---|
| M1 | `0 → 2` start（`0x786f0`） | 无（纯用户态配置事件） | — | — | 不适用 |
| M2 | `2 → 1` createIface 成功（`0x788dc` state2 分支） | `PPPIOCNEWUNIT` 成功 + netdev 出现（cmdDevAdd） | FUN_001017b0 分配 unit/percpu；T2a：首个 SNPMODE 才 register | T2a 已实现（`ppp_generic.c:977-981`） | MATCH（时序差 <1 ms；wp12i §3.3） |
| M3 | `1 → 4`（`0x752e8`）然后 connect | 无内核输入；配置驱动 | — | — | 不适用 |
| M4 | `4 → 5` PPP connected（`0x73474`，快照 state==4） | `connect(AF_PPPOX)` 返回 0 | 厂商 pppoe_connect 要求 34 字节 sockaddr（0x22） | 已接受 30/34 字节（`pppoe.c` vendor ABI 注释，wp12e §3.1） | MATCH |
| M5 | `5 → 6` linkUp（`0x75498`） | unit fd 读到 LCP 帧（read()>0） | ppp_read 语义（证据 05-A） | 同 | MATCH |
| M6 | `6 → 7` authUp（`0x854fc`） | 同上（PAP 帧） | 同上 | 同 | MATCH |
| M7 | `7 → 8` NCP up（`0x79f84`） | 同上（IPCP 帧） | 同上 | 同 | MATCH |
| M8 | `8 → 7` mask clear（`0x77c38`） | 同上 | 同上 | 同 | MATCH |
| M9 | `6/7/8 → 5` linkDown（`0x75470`） | LCP 层事件（读回调内判定） | 同上 | 同 | MATCH |
| **M10** | **`1/4/5/6/7/8 → 9` stop（`0x79868` @`0x79964`）** | **触发源之一：unit fd EOF（read()==0）或 EPOLLHUP** | `ppp_unregister_channel` 置 `pch->file.dead` 并 `__wake_up`；`ppp_disconnect_channel` 在 `n_channels==0` 时 `__wake_up(unit rwait)`；`ppp_read`/`ppp_poll` 返回 EOF/EPOLLHUP | `ppp_generic.c` 同逻辑（证据 05-A/B/C） | **MATCH（非缺失）** |
| M11 | `2 → 3` stop on initializing（`0x79944`） | 无 | — | — | 不适用 |
| M12 | `3 → 9` serialize（`0x78930`） | 无 | — | — | 不适用 |
| **M13** | **`9 → 0` serialize 完成（`0x78d5c`）→ `FUN_0007a2c0` → `FUN_0006cb7c` close(unit fd)** | **无内核输入；纯用户态序列化** | — | — | **UNPROVEN（候选 6）** |
| M14 | 任意 → `9` initializeFailed（`0x75418` @`0x75450`） | connect/ioctl 失败（但 ioctl 返回值被丢弃） | — | — | 实际由 connect 失败驱动 |
| **M15** | **destroy `0x76854` → terminate `0x76788`（state 6..8：LCP TermReq + 100 ms timer）** | 无内核输入（CLI/配置事件） | — | — | 不适用 |
| **M16** | **100 ms timer `0x788b8` → stop** | 无 | — | — | 不适用 |
| M17 | hungup `FUN_00075a24` → `FUN_00073414` → stop | **unit/channel fd 读回调 len==0**（EOF/错误映射） | 见 M10 | 同 | **MATCH（非缺失）** |

**矩阵 A 结论**：停止链的**触发输入**（M10/M17）在 6.18 与厂商 5.6.3 上语义一致；停止链的
**完成条件**（M13：serialize 要求 state==9，`FUN_00074850` 指令级证据 04）是纯用户态契约，
内核不提供任何“推进 state 9”的输入。

---

## 2. 矩阵 B — 每个转移依赖的 syscall/ioctl/read/poll/netlink/uevent/procfs

| 输入面 | 守护进程使用点 | 官方 provider 行为 | 我们 #140 | 判定 |
|---|---|---|---|---|
| `/dev/ppp` `read()` unit/channel fd | `FUN_0006cbc8` 回调 | `ppp_read`：dead→0；`n_channels==0 && !SC_LOOP`→0；O_NONBLOCK→-EAGAIN；signal→-ERESTARTSYS | 同（`ppp_generic.c` ppp_read） | MATCH |
| `/dev/ppp` `poll()` | ThinRunner::step（libumsg `0x458cc`） | `ppp_poll`：0x104/0x145；dead→\|0x10 | EPOLLOUT\|WRNORM / +EPOLLIN\|RDNORM；dead→EPOLLHUP | MATCH |
| `PPPIOCNEWUNIT` | `FUN_0006c6e0` | 厂商：仅分配 id/name（懒注册） | T2a 同 | MATCH（副作用见 §5） |
| `PPPIOCATTCHAN`/`PPPIOCCONNECT` | attach | 标准 | 标准 | MATCH |
| `PPPIOCSNPMODE` 返回值 | `FUN_0006c034`（8 处调用） | 厂商 0x31→0 | 我们 0x31→-EINVAL | **DIFFERENT 但被丢弃** |
| `PPPIOCGNPMODE` | 无（0 次调用） | — | — | 不适用 |
| `PPPIOCGFLAGS`/`SFLAGS` | 读改写 | 标准 | 标准 | MATCH |
| `PPPIOCSMTU`（0x40047433） | `FUN_0006c310` | 厂商 case 存在 | 我们 `ppp_generic.c:788` case 存在 | MATCH（失败只打印） |
| `connect(AF_PPPOX)` 34 字节 | `FUN_00033880` | 厂商要求 0x22 | 接受 30/34 | MATCH |
| AF_PACKET + PACKET_AUXDATA TCI | `FUN_0002777c` | 厂商同（TCI 条件 xmit） | 已实现（wp12e） | MATCH |
| netlink 27/29/30/31 | **守护进程无 AF_NETLINK socket** | — | — | 不适用 |
| uevent | 未使用（无 netlink） | — | — | 不适用 |
| procfs | 未使用 | — | — | 不适用 |
| netdev 消息（net daemon 转发） | IfaceAMap cmdDevAdd/Set/Remove | 注册/注销驱动 | T2a 改变注册时刻 | **UNPROVEN（候选 3）** |

**矩阵 B 结论**：唯一“内核告诉守护进程”且会被消费的通道是 **fd 就绪/EOF** 与 **netdev 消息**；
前者 MATCH，后者只影响触发时序且 #17 窗口内无 DELLINK。

---

## 3. 矩阵 C — 官方 5.6.3 provider 对每个输入的具体发射点

| 输入 | 厂商函数（VMA） | 发射条件 | 厂商特有扩展 |
|---|---|---|---|
| unit fd EOF（dead） | `ppp_unregister_channel` `0x101e5c` | `pch->file.dead=1; __wake_up(pch+0x38)` | 无 |
| unit fd EOF（n_channels==0） | `FUN_00101ce0`（disconnect 内联） | `n_channels--` 后 `==0` → `__wake_up(ppp+0x38)` | 无 |
| channel fd EOF | 同上 `0x101e5c` | 同上 | 无 |
| PADT → 解绑 | `pppoe_disc_rcv` `0x100f00` → `schedule_work(padt_work)` → `pppoe_unbind_sock_work` `0x1007dc` | 收到 PADT 且 sid/mac 匹配 | `delete_item`+`call_rcu`（GPL hunk） |
| poll 事件 | `ppp_poll` `0x100dcc` | 0x104/0x145/dead\|0x10 | 无 |
| SNPMODE | `FUN_00103650`（ppp_ioctl） | `reg_state==UNINITIALIZED → register_netdev` | **懒注册（厂商扩展）** |
| 延迟注销 | `FUN_00101b24`（ppp_release） | `dev_close + queue_delayed_work(100) + unregister_netdevice_queue` | **厂商扩展** |
| 每 CPU 统计 | `FUN_00100454`/`thunk_FUN_001003d8` | `__per_cpu_offset[cpu] + ppp->…` | 5.6.3 模型（无 tstats） |
| 非 mp 接收 | `FUN_00102bc8` | 有 `dev+0x490`（reg_state）检查后才 wake tx | 厂商在此处有 reg_state 门 |

> 注意最后一行：厂商 `ppp_receive_nonmp_frame` 在“交给内核”路径上先检查 `dev->reg_state`
> （`dev+0x490 != 0`）再 `netif_tx_wake_queue`，否则 `kfree_skb`。这是厂商对“未注册 netdev
> 收到帧”的防御；我们 6.18 的对应路径缺少等价门，见 §5（server panic）。

---

## 4. 矩阵 D — 我们 #140 逐项状态与证据

| 项 | 我们的实现位置 | 与官方关系 | 证据 |
|---|---|---|---|
| `ppp_read` EOF 条件 | `ppp_generic.c` ppp_read | MATCH | 05-A |
| `ppp_poll` 掩码 | `ppp_generic.c` ppp_poll | MATCH | 05-B |
| `ppp_disconnect_channel` 唤醒 | `ppp_generic.c`（`--n_channels==0`） | MATCH | 05-C |
| `ppp_unregister_channel` dead 唤醒 | `ppp_generic.c:3090` 区段 | MATCH | 05-C |
| `pppoe_recvmsg` EIO 分支 | `pppoe.c` | MATCH | 05-D |
| `pppoe_device_event` 掩码 | `pppoe.c:336-367`（`#if 0` CHANGEMTU） | MATCH（已对齐） | 05-E |
| T2a 懒注册 | `ppp_generic.c:977-981`；release 守卫 `:423` | MATCH 语义；**副作用** tstats NULL | 05-F/06 |
| NP_BRIDGE / NUM_NP | `ppp_generic.c:315-336`（NUM_NP=6，0x31→-EINVAL） | DIFFERENT；FSM 不可见 | 05-G |
| SC_CHANGE_MSS / SC_MASK | `include/uapi/linux/ppp-ioctl.h:43`（0x0f600fff） | DIFFERENT；只写不读 | 05-G |
| npmode 初值 | `ppp_generic.c:1310`（PASS） | DIFFERENT；仅数据面 | 05-G |
| T1 延迟注销 | 未实现（`:423-424` 同步） | DIFFERENT；不可及 | 05-H |
| 统计模型 | `ppp_setup:1700` TSTATS；`2579`/`1877`/`3416` | 平台差异；server panic 根因 | 06 |

---

## 5. 独立发现 — PPPoE server 角色 panic（QEMU wp12k §2.5-3）

**根因（CONFIRMED）**：`ppp_receive_nonmp_frame+0x98` 正是内联 `dev_sw_netstats_rx_add`
的 `u64_stats_add(&tstats->rx_bytes)`（`ppp_generic.o` 0x3a48 `ldr x0,[x0,#160]` 取
`dev->tstats`，0x3a58 `ldxr` 解引用）。我们 `ppp_setup` 设
`pcpu_stat_type = NETDEV_PCPU_STAT_TSTATS`，而 `tstats` 只在 `register_netdevice()` 内分配
（`net/core/dev.c:11536`）。#140 的 T2a 把注册推迟到首个 `PPPIOCSNPMODE`，于是一个尚未
SNPMODE 的 ppp netdev 收到首个 IP 帧即空指针 panic。**client 角色不触发**（官方 daemon
setup 阶段必发 SNPMODE）；**server 角色必触发**（rp-pppoe-server 的 pppd 不发 SNPMODE）。

**官方对比（CONFIRMED）**：厂商 5.6.3 用 `__alloc_percpu(4)`（`FUN_001017b0`，ppp+0x908）
+ `__per_cpu_offset` 偏移算术（`FUN_00100454`），没有 `dev->tstats` 指针，**不可能**产生此 panic。
另注：厂商 `FUN_00102bc8` 尾部对“入内核路径”有 `dev+0x490`（reg_state）非零门——
为零则 `kfree_skb`，非零才 `netif_tx_wake_queue`/清 tx 队列；这是厂商对“未注册 netdev 收帧”的
额外防御。我们 6.18 对应位置（`ppp_generic.c:2622-2632`）只判 `IFF_UP` 与 `npmode`，无 reg_state 门，
因此即使修好 tstats 统计，未注册 netdev 仍会 `netif_rx()` 一个尚无注册态的设备；建议在
server-panic patch 中一并评估（独立于本楔死）。

**性质**：这是“我们 T2a 对齐补丁 × 6.18 stats 模型”的组合缺陷，**不是官方 5.6.3 与上游 6.18
的代码路径差异**，与 XG040G-PPP-LIFECYCLE-001 无因果关系。修复规格（未实施）见证据 06 §4：
首选在统计调用前判 `dev->reg_state == NETREG_REGISTERED`（rx/tx/get_stats 三处），独立 patch +
S-1 豁免条目，QEMU 复测 server 角色。

---

## 6. 排序候选（缺失输入）

| 排名 | 候选 | 标签 | 依据 | 最小可回退变更（规格，未实施） |
|---|---|---|---|---|
| 1 | **用户态次序：close(AF_PPPOX) 先于 FSM 到 state 9，导致 `FUN_00074850` 走 state!=9 返回，serialize 永不入队** | **UNPROVEN（最可能）** | 证据 04（`0x74850` 指令级 state==9 门；`0x337c4` close 后立即调 `vtable+0xc8`）；#17 窗口 socket fd 已退役、unit fd 未退役、daemon R 自旋；libumsg step 不移除出错 fd | **内核侧无可做**：这是守护进程内部次序。内核若“修”，只能伪造 DELLINK/cmdDevRemove 或替 daemon 调 stop ⇒ **禁止**（R-01/R-03、PON R1/R4）。正确动作是 Boot #19 fd 级 kprobe 证实/证伪 |
| 2 | netdev 消息时序（T2a 懒注册位移；T1 未实现） | UNPROVEN | 证据 05-F/H；wp12i §3.3/§3.4 | 无（T1 不可及；T2a 已对齐）。**不得**为触发 cmdDevRemove 而伪造注销 |
| 3 | unit fd EOF/HUP 输入 | CONFIRMED 非成因 | 证据 05-A/B/C | 无 |
| 4 | ioctl errno（SNPMODE/SFLAGS/SMTU） | CONFIRMED 非成因 | 证据 03-3（8 处丢弃、0 次 GNPMODE 回读） | 无 |
| 5 | PADT 解绑路径 | CONFIRMED 非成因 | 证据 05-D；#17 的 PADT 是 daemon 自发 | 无 |
| 6 | NP_BRIDGE/SC_CHANGE_MSS/npmode | CONFIRMED 非成因 | 证据 05-G | 无（T2b/c/d 仍应按 S-1 补齐，但不作为本楔死修复） |
| 7 | server 角色 tstats NULL panic（独立） | **CONFIRMED** | 证据 06 | 统计前判 `reg_state`（rx/tx/get_stats 三处）；独立 patch + 豁免 |

**禁止事项（明确）**：候选 1 的内核侧“修复”只能是伪造 daemon 内部事件（假 DELLINK/
cmdDevRemove、直接替 daemon 调 stop、或在 close 时强制 state=9）。这些**全部禁止**：
R-01/R-03（官方语义唯一）、PON R1/R4（不得改/伪造官方守护进程行为）。本波不提出、不实施任何
此类变更。

---

## 7. 建议 lead 下一波派发

1. **Boot #19 判别实验（上板，需 lead 授权）**：fd 级 kprobe（`ksys_read`/`close_fd`/`do_sys_poll`，
   `common_pid == ppp pid` 过滤）+ `/proc/<pid>/fd` 快照（remove 前、+0.3 s、+1 s、+3 s）+
   ppp 系 kprobe（`ppp_release`、`ppp_unregister_channel`、`ppp_disconnect_channel`、
   `register_netdevice`、`unregister_netdevice_queue`）。判据沿用 wp12i §6.2：
   A（T3 负向）/B（已建立 client 移除）/C（fd 退役证据）全 PASS ⇒ T2a 升级；仍失败且 unit fd
   从未 close ⇒ 维持 parity boundary 并收口为 known divergence。
2. **server panic 独立修复（QEMU 可先行）**：按证据 06 §4 选项 A 出独立 patch（不并入 T2a），
   在 QEMU 用 rp-pppoe-server 复测；同时在板级用官方 pppoe-server 回归 client 角色不受影响。
3. **不建议**再投入内核侧“找缺失输入”：矩阵 A–D 已把可实现的内核输入穷举并逐条 MATCH/非成因；
   继续投入只会滑向伪造事件（禁止）。
4. 若 lead 决定收口：把 wp12i §6.3 的 known-divergence 条目按本波证据补上
   “候选 1 为唯一未闭环项 + Boot #19 判据”，并注明 server panic 为独立缺陷单独跟踪。

---

## 8. 证据索引

| 文件 | 内容 |
|---|---|
| `wp12m_rea_evidence/01_addressing_correction.txt` | VMA/文件偏移约定纠错（R-10） |
| `wp12m_rea_evidence/02_daemon_ioctl_surface.txt` | 守护进程内核可见面（ioctl/socket/netdev 消息） |
| `wp12m_rea_evidence/03_error_branches.txt` | 错误/EOF/ioctl 返回值分支；libumsg 事件循环 |
| `wp12m_rea_evidence/04_stop_chain_instruction_level.txt` | stop→serialize→transport close 指令级复核 |
| `wp12m_rea_evidence/05_vendor_vs_618_kernel_inputs.txt` | 厂商 5.6.3 vs 6.18 #140 逐项对照 A–I |
| `wp12m_rea_evidence/06_server_mode_panic.txt` | server 角色 tstats NULL panic 根因与修复规格 |
| `wp12m_rea_evidence/07_candidate_matrix.txt` | 候选矩阵原始数据（标签/依据） |
| `wp12m_rea_evidence/08_transcripts.txt` | REA/objdump 命令转录（可复现） |

## 9. 自检与边界

- 本波**未**改动 `$K`（只读）；`.config` / `Module.symvers` 哈希波前波后一致；`Image.gz`
  在树中不存在（基线即如此）。
- 本波**未**上板、未碰 QEMU harness 目录、未 git、未写 `/srv/tftp`。
- 未直接观测用户态执行；候选 1 为推断（wp12i §7.1 同源），需 Boot #19 闭环。
- 语料缺口：`0x74850`/`0x6cb7c`/`0x6c7e4`/`0x6c9c4` 等 vtable-only 方法无 Ghidra 函数，
  本波以 objdump 指令级复核（证据 08-A）。
- 服务器可达性：本波中 ax3lab 曾短暂不可达（约 10 分钟，网关报 host unreachable），
  已重试恢复；所有结论均在恢复后的会话中取得，未使用任何缓存/猜测结果。
