# wp12g — B.2 PPPoE 会话阶段楔死（Boot #7/#8）根因 REA 与修复规格

- 日期：2026-12-01（服务器本地 CST；本波仅服务器端 REA/静态分析）
- 角色：B.2 wedge-REA wave（**未上板、未改源码、未构建、未 git**；只读板级证据与语料）
- 输入证据：`$S/board12_wp12f/30_pppoe/`（WEDGE_SUMMARY ×2、peer logs、SECURITY_SCRUB_NOTE）
- 语料：官方 7.26beta7 `/nova/bndl/ppp/nova/bin/ppp`（sha256 `5f88a4c8…`）、`libumsg.so`（`e8182610…`）、
  厂商 5.6.3 `pppoe.ko`（`cd397544…`）/`ppp_generic.ko`（`970e0d34…`）/`pppox.ko`（`a101e505…`）、
  我方 `#138` 构建 `pppoe.ko`（`ce3d4ff7…`）/`ppp_generic.ko`（`f3d54a6b…`）/`pppox.ko`（`5a899764…`）。
- 地址约定：`/nova/bin/ppp` 的 REA 地址 == ELF vaddr；`libumsg.so` 的 REA/Ghidra 语料地址 = ELF vaddr **+0x10000**
  （Ghidra 把 .text 载入到 0x34e68 而非 0x24e68；因此语料 `0x458cc.c` 对应 readelf 符号 `0x358cc`）。本文两套地址并注。
- 本波交付：本文、`$S/ppp/rea_evidence_wedge/`（12 个证据文件）、`$S/ppp/SHA256SUMS.wp12g_ppp`（自校验）。

---

## 0. 结论速览（verdict）

**裁定一句话：楔死是“会话阶段控制面契约失配”（H-user），不是“TCI=0 的首个 LCP 帧被 xmit shim 破坏”（H-xmit）。
官方 ppp 守护进程在 attach 之后立即从内核读到 0 长度数据（EOF/通道死亡），记录 `terminating... - hungup`、
发出 PADT；随后其事件循环 `nv::ThinRunner::step` 对被遗留在 poll 集合中的、永久就绪的 fd 反复下发 read 回调，
形成 R 态满核自旋（4 核的 ~25%，loadavg 1.0），ppp provider 因此不再响应 RouterOS CLI。**

| 假设 | 证据 | 裁定 |
|---|---|---|
| H-xmit：TCI=0 时 xmit shim 错误插入/漏插 0x8100，首发 LCP 被对端丢弃 | 厂商二进制 `__pppoe_xmit 0x100b2c`：`po->vlan_tci == 0` 走 **不带 0x8100** 的 0x8864 分支（条件插入）；我方 A2 与之逐字段一致（`pppoe.c:1013`） | **排除** |
| H-user：daemon 从未把可用 channel 喂给内核/控制面失败，内核先 EOF，用户态后 PADT+自旋 | peer 同秒 pty hangup、无 LCP 行；板 `/log` 唯一终止原因是零长度读 `hungup`；`FUN_00075a24` len==0 → `hungup`；attach 返回 0 走 `this->vtable+0x28` 失败路径（0x7ab08..0x7ab20） | **成立（控制面）** |
| H-rcv：vendor OTHERHOST/vlan 匹配语义被我方 A2 做错 | 厂商 `pppoe_rcv_core 0x100d08`：OTHERHOST 仅当 vlan_present && VID!=0 && VID==po->vlan_tci 才接受；TCI=0 时 OTHERHOST 丢弃、HOST 放行；A2 完全一致（`pppoe.c:385`） | **排除** |
| H-smtu：PPPIOCSMTU clamp 语义错误导致每次写失败 | 厂商 `ppp_ioctl 0x103650` 的 `0x40047433` 分支：`mtu==0 || val<mtu` 才设置，chan NULL → `-ENOTTY`，返回 0；A3 一致 | **排除** |
| H-notifier：内核仍对 NETDEV_CHANGEMTU flush，RouterOS 改 MTU 时杀会话 | 厂商 `pppoe_device_event 0x1014f8` 事件掩码 `0x504` = DOWN/CHANGEADDR/GOING_DOWN，**无 CHANGEMTU**；我方 `pppoe.c:344` 仍含 CHANGEMTU | **保留（P0 对齐项，待探针归因）** |
| H-npmode：`PPPIOCSNPMODE(PPP_BRIDGE)` 在我方返回 `-EINVAL`，vendor 返回 0；setup 期 ioctl 失败 → teardown | 厂商 patch 给 `proto_to_npindex` 增 `PPP_BRIDGE`、`NUM_NP+1`、`ETH_P_802_3`；我方 6.18 无此映射 | **保留（P0 对齐项，待探针归因）** |

**自旋环（独立于触发原因，已地址级解码）**：`ThinRunner::step`（Ghidra `0x458cc` / readelf `0x358cc`）→
`poll()` → 对每个 `revents != 0` 的 fd 调回调（ppp 包装对象注册的 `FUN_0006cbc8`，经 `addSocket(fd,1,{0x6cbc8,obj})`）；
回调只 `read()` 并转 FSM `vtable+0xc`（`FUN_00075a24`），**不 removeSocket**。若 fd 仍注册而内核文件永久就绪
（unit fd 在 `n_channels==0` 时 `POLLIN|POLLRDNORM` EOF；channel fd 在 `pf->dead` 时 `POLLHUP`；fd 已 close 时
`POLLNVAL`），`poll` 立即返回 → 立即再次 dispatch → read 0/错误 → len==0 → `hungup` → 无限循环。
移除点只有：包装对象 stop `FUN_0006c7e4`（vtable+0x1c，由 close `FUN_0006cb7c` 或状态机 `0x7b050` 调用）与
发现 socket stop `FUN_0002e614`。若终止态（`+0x260 == 9`）已置位，`FUN_00073414 0x73414` 会提前返回、不进入
`0x7b050` 的 stop/removeSocket 路径 —— 这是自旋得以永久化的代码条件。

**根因边界（诚实声明）**：本波以厂商二进制排除了 xmit/rcv/SMTU 三处数据面嫌疑，并证明“内核先 EOF、用户态
后 PADT”。真正触发内核 EOF 的那一条路径，在现有板上证据中**没有 dmesg/串口记录**（内核 pppoe 无日志），
因此以两组**厂商二进制证据充分、且可在 setup 路径内立即致命**的 6.18 偏差作为 P0 修复候选：
(1) `pppoe_device_event` 仍 flush on CHANGEMTU（vendor 明确禁用）；
(2) `ppp_generic` NP-mode 契约缺 `PPP_BRIDGE`（以及 `SC_CHANGE_MSS`/懒注册/npmode 默认值）。
下一板卡窗口按 §5.5 预置 kprobe/kretprobe，一次运行即可归因到具体 cmd/事件；在有归因之前，不应宣称
二者之一已被观测证实。R 态自旋环本身不是候选，而是已证明的后果。

---

## 1. 方法与语料（R-07 / R-01 / R-10）

| 项 | 值 |
|---|---|
| 服务器 | `ax3lab`，访问一律 `ssh -F C:/Users/hwb/.ssh/config ax3lab` |
| REA/Ghidra | 服务器端 Ghidra 12.2 headless（REA 同版本 provider），脚本 `/tmp/wp12g/tools/`：`RefDecomp.java`、`RefList.java`、`ForceDecomp.java`、`InstDump.java`、`Blocks.java`、`scan_vcall.py`、`scan_ptr.py`、`scan_lit.py` |
| 用户态语料 | `$W/pseudocode_user/bndl__ppp__nova__bin__ppp/functions`（2914）；`$W/pseudocode_user/lib__libumsg.so/functions`（3070；地址 +0x10000） |
| 厂商模块语料 | `$W/pseudocode/bndl__ppp__lib__modules__5.6.3__kernel__drivers__net__ppp__{pppoe,ppp_generic,pppox}/functions` |
| 我方源码 | `$K/drivers/net/ppp/pppoe.c`、`ppp_generic.c`、`pppox.c`（A2/A3 已应用；本波只读） |
| 板级证据 | `$S/board12_wp12f/30_pppoe/`（Boot #7/#8；只读） |
| 方法 | 语料优先复用；Ghidra 遗漏的 vtable-only 方法用 headless `createFunction`/`DecompAt` 强制反编译；虚调用点用 ARM32 指令模式静态扫描（`LDR Rd,[Rn,#slot]` + `BLX Rd`，允许 `Rn==Rd`） |

> 语料缺口（R-10 记录）：`/nova/bin/ppp` 的若干 vtable-only 方法（`0x6cb7c/0x6c7e4/0x6c9c4/0x6c1c8` 等）不在
> REA 默认清单，本波用同一 Ghidra 12.2 headless 在指定地址强制建函数并反编译；输出见证据 12。
> `libumsg.so` 的 REA 语料文件名使用 +0x10000 后的地址（`0x458cc`），readelf 符号为 `0x358cc`；两者是同一函数。

---

## 2. Q1 — 官方 ppp 守护进程的会话阶段契约（地址级）

### 2.1 PADS 之后的调用链

1. 发现层（AF_PACKET）收到 PADS 后，PPPoE 会话对象调用 `FUN_00033880`（vtable 0x99584 类，connect 方法；
   函数体 0x33880–0x339a7）。它在 `socket(AF_PPPOX=24, SOCK_STREAM, PX_PROTO_OE=0)` 后构造 **34 字节**
   `sockaddr_pppox`（`memset 0x1e`、sid 在 +6、remote MAC 在 +8、dev 在 +14、TCI 在 +0x1e），
   `connect(fd,&sa,0x22)`（指令 `0x33938: mov r2,#0x22; 0x3393c: bl connect`，证据 03b）。
2. connect 成功后调用会话对象 `(*param_1 + 0x20)(param_1, session_fd, 0)`；对 vptr `0x99584` 的类，
   slot +0x20 = **`FUN_0007aab8`**（证据 11 的指令级反汇编）。
3. `FUN_0007aab8` 的确认逻辑（指令 0x7aab8–0x7ab24）：
   - 若 FSM 状态 `[this+0x268] != 4` → 直接返回 1（不进入 attach）；
   - 状态 == 4（connecting）时：`r0=[this+0x318]`（**transport/wrapper 对象**）→
     `wrapper vtable+8(fd)`（setFd）→ `wrapper vtable+0x14()`（**attach**，即 `FUN_0006c9c4`）；
   - attach 返回 0 → `this vtable+0x28` 失败路径；返回非 0 → 继续 LCP 启动
     （`[this+0x304]` = LCP handler，`vtable+0x10`），然后 `this vtable+0x18`。
   这说明：**attach 的返回值直接决定 setup 成败；失败路径不会进入 LCP。**

### 2.2 GenericChannel 包装对象与 fd 布局

基构造 `FUN_0006dd40`（被 `FUN_0006e7c4` 的各传输子类调用）设置：

| 偏移 | 含义 | 证据 |
|---|---|---|
| +0x00 | vtable（0x9ee68 基表；子类变体 0x98e30/0x9cebc/0x9d4d4/0x9e89c） | `FUN_0006dd40` 首条 `*param_1 = DAT_0006dd70(=0x9ee68)` |
| +0x04 | **AF_PPPOX 会话 socket fd** | `FUN_0006c378` 用 `*(int*)(param_1+4)` 发 PPPIOCGCHAN |
| +0x08 | **/dev/ppp channel fd** | `FUN_0006c9c4` open 后存 +8；ATTCHAN/CONNECT/SMTU 均用它 |
| +0x0c | **/dev/ppp unit fd** | `FUN_0006c6e0` open/NEWUNIT 后存 +0xc；SMRU/GIDLE/SNPMODE 用它 |
| +0x10 | ppp unit 号 | NEWUNIT 写回；CONNECT 传入 |
| +0x14 | MRU/MTU（默认 0x5dc=1500） | 基构造 `param_1[5]=0x5dc`；`FUN_0006c564` 写；读回调用它定 alloca 大小 |
| +0x18 | owner/回调对象指针（NEWUNIT 的 param_3） | `FUN_0006c6e0` 存；stop 函数用它做“已注册”门 |

### 2.3 通道方法（vtable 槽）与 ioctl 映射

基表 `0x9ee68` 的槽位（证据 12：`FUN_0006dd40` 与 vtable dump）：

| 槽 | 函数 | fd | ioctl / 行为 |
|---|---|---|---|
| +0x0c | `FUN_0006c6e0` | unit +0xc | `open("/dev/ppp",O_RDWR|O_NONBLOCK)`；**PPPIOCNEWUNIT (0xc004743e)**；unit 号写 +0x10 |
| +0x14 | `FUN_0006c9c4` | +4/+8/+0xc | GCHAN → open +8 → **PPPIOCATTCHAN (0x40047438)** → **PPPIOCONNECT (0x4004743a)** → addSocket 两个 fd |
| +0x18 | `FUN_0006cb7c` | — | close：先调 slot+0x1c，再 close(unit fd)、close(channel fd) |
| +0x1c | `FUN_0006c7e4` | +0xc/+8 | stop：+0x18==0 直接返回；否则清 +0x18，**removeSocket(unit fd)**、**removeSocket(channel fd)** |
| +0x24/+0x60 | `FUN_0006ccb4` | +8 或 +0xc | 写 PPP 帧：proto ≥ 0xc000（LCP/PAP/CHAP）→ channel fd (+8)；否则（IP/IPCP/IPv6）→ unit fd (+0xc) |
| +0x30 | `FUN_0006c564` | unit +0xc | **PPPIOCSMRU (0x40047452)**，值写 +0x14 |
| +0x34 | `FUN_0006c034` | unit +0xc | **PPPIOCSNPMODE (0x4008744b)**（struct npioctl: protocol+mode） |
| +0x40 | `FUN_0006c474` | unit +0xc | **PPPIOCSMRRU (0x4004743b)** |
| +0x48 | `FUN_0006c3e8` | channel +8 | **PPPIOCONNECT** 单独方法（attach 内已做一次） |
| +0x64 | `FUN_0006c310` | channel +8 | **PPPIOCSMTU (0x40047433)**，值在局部变量 |
| +0x68 | `FUN_0006c378` | socket +4 | **PPPIOCGCHAN (0x80047437)**；失败打印 `ioctl(PPPIOCGCHAN)` |
| 变体槽 | `FUN_0006c0bc`/`FUN_0006c134`/`FUN_0006c1c8`/`FUN_0006c1e8`/`FUN_0006c258` | unit +0xc | **PPPIOCGFLAGS (0x8004745a)** / **PPPIOCSFLAGS (0x40047459)**；read-modify-write 加 0x400、0x800000 等 |
| — | `FUN_0006c4cc` | unit +0xc | **PPPIOCGIDLE32 (0x8008743f)**（8 字节 ppp_idle32；打印 `ioctl(PPPIOCGIDLE)`） |
| — | `FUN_0006c2d8` | unit +0xc | 三参数 ioctl（形如 PPPIOCSCOMPRESS 的 ptr/len/transmit） |

**attach 内部顺序（`FUN_0006c9c4`，精确）**：
1. `param_1[1]`（+4，会话 socket）== -1 → 返回 0；
2. `(*vtable+0x68)(wrapper,&chan_index)` = PPPIOCGCHAN；
3. `open("/dev/ppp",0x802)` → +8；失败 → 关闭/返回 0；
4. `ioctl(+8, PPPIOCATTCHAN, &chan_index)`；
5. 若 unit fd(+0xc) != -1：`ioctl(+8, PPPIOCONNECT, &unit_number)`；失败 → 打印
   `ERROR: couldn't attach to PPP unit <n>: <errno>`，关闭 channel fd，返回 0；
6. 若 +0x18 == 0 → 返回 1（不注册）；
7. `addSocket(runner, unit fd, events=1, func={FUN_0006cbc8, wrapper})`；
   `addSocket(runner, channel fd, events=1, func={FUN_0006cbc8, wrapper})`；返回 1。
> SMTU 由 attach 成功后的后续 FSM 路径调用（`FUN_0006c310`），不在 attach 内部；其失败只打印
> `ERROR: could not change channel MTU: <errno>` 并返回 false。

### 2.4 事件循环与就绪语义

- 注册：`nv::ThinRunner::addSocket(int fd, unsigned events, function<void(int,unsigned)>)`（libumsg
  readelf 0x31640 / REA 0x41640）。它把 fd 放入 `std::map`，复制回调，并追加 `pollfd{fd,events}` 到
  `this+0x20` 数组、回调到 `this+0x28` 数组。
- 主循环：`nv::ThinRunner::step(bool,bool)`（REA 0x458cc / readelf 0x358cc）：
  `poll(fds, nfds, timeout)` → `runTimers` → 对每个 `revents!=0` 的 fd：清 revents，按索引调回调。
  **step 不因回调错误而移除 fd。**
- 读回调：`FUN_0006cbc8`（注册为 `{fn=0x6cbc8, obj=wrapper}`）：
  `mru=[obj+0x14]`，alloca(mru+2)，前置 `0xff 0x03`，`read(fd, buf, mru+2)`；
  - 成功：把 `[0xff,0x03,数据…]` 交给 FSM `vtable+0xc`（`FUN_00075a24`）；
  - 错误：EAGAIN(11)/EINTR(4)/EIO(5) 静默返回；其它 errno 打印 `GenericChannel::read <strerror>` 并以
    **len=0** 调 FSM。
- FSM 分发：`FUN_00075a24`：`param_3 == 0` → `pcVar5=*(*(this+8)+0x64); "hungup"; (*pcVar5)(this+8, 2, &hungup)`，
  即调用 notifier 状态设置 `FUN_00073414(state=2, reason="hungup")`。
- `FUN_00073414`：先日志，然后 `if (this[0x98 /*+0x260*/] == 9) return;`（**终止态提前返回**），
  否则 `(*vtable+0xb4)(this)` = `FUN_00079990 → FUN_0007b050`（接口状态机；内部在 `+0x318` 非空时调
  wrapper vtable+0x1c = stop/removeSocket）。

### 2.5 R 态自旋环（精确条件）

板上现象：`/pckg/ppp/nova/bin/ppp` R 态、~25% of one core、loadavg 1.0；SIGTERM 后 loader 重启仍自旋
（`WEDGE_SUMMARY.json`）。与代码对应的环：

```text
ThinRunner::step (0x458cc / 0x358cc)
  └─ poll(fds)  // 若某个 fd 永久就绪，立即返回 >0
      └─ for fd with revents!=0:
           cb = {FUN_0006cbc8, wrapper}
           FUN_0006cbc8: read(fd, alloca(mru+2))
             ├─ read == 0  (EOF: unit n_channels==0 / channel pf->dead)
             │    └─ FSM vtable+0xc = FUN_00075a24(len=0)
             │         └─ notifier state(2,"hungup") -> FUN_00073414
             │              └─ if state==9: return (不再 stop/removeSocket)
             └─ read <0 且 errno ∉ {EAGAIN,EINTR,EIO}: 同样 len=0
           （回调返回；fd 仍在 runner 中）
  └─ 下一轮 poll 立刻再次就绪 → 无限循环（R 态，占满 1 核）
```

触发永久就绪的内核条件（与厂商二进制语义一致，非 6.18 独有）：
- unit fd：`ppp_poll` 在 `kind==INTERFACE && n_channels==0 && !SC_LOOP_TRAFFIC` 时报告
  `EPOLLIN|EPOLLRDNORM`（`ppp_generic.c:557-580`；vendor 0x100dcc 同）；`ppp_read` 对应返回 0
  （`ppp_generic.c:433-490`；vendor 0x100fc0 同）。
- channel fd：`pf->dead` 时 `EPOLLHUP`，read 返回 0（channel 在 `ppp_unregister_channel` 时置 dead）。
- 已 close 但仍在 runner 的 fd：`POLLNVAL`，read 返回 EBADF（其它错误路径 → len=0）。
移除点：`FUN_0006c7e4`（stop）与 `FUN_0002e614`（发现 socket stop）；二者都只在特定状态机路径被调用。

> 结论：自旋不是“等待 channel 数据”的正常阻塞，而是**对永久 READY 的 fd 的忙轮询**；其永久化取决于
> 终止态提前返回（state==9）或 stop 路径未被触及。这与 CLI ppp 查询超时（provider 不再处理控制消息）
> 和 R 态 ~25% 单核完全一致。

---

## 3. Q2 — 厂商 5.6.3 vs #138（A2/A3）字段级差异

### 3.1 (a) xmit：0x8100 是条件插入（TCI!=0），TCI=0 不发 VLAN 头

厂商 5.6.3 `pppoe.ko`（`cd397544…`）`__pppoe_xmit 0x100b2c` 的反编译（证据 01）：

```c
if (*(int *)(param_1 + 0x3a8) == 0) {          /* po->vlan_tci == 0 */
    puVar10 = lVar8 - 0xe;                      /* 只 push 14B eth */
    *(undefined2 *)(param_1 + 0xb8) = 0x6488;   /* ethertype 0x8864 (LE 0x6488) */
    *(undefined2 *)(lVar8 - 2) = 0x6488;
} else {                                        /* TCI != 0 */
    puVar10 = lVar8 - 0x12;                     /* push 18B */
    *(undefined2 *)(param_1 + 0xb8) = 0x81;     /* 外 eth proto 0x8100 */
    *(undefined2 *)(lVar8 - 6) = 0x81;
    *(ushort *)(lVar8 - 4) = htons(TCI);        /* TCI 插在 0x8100 后 */
    *(undefined2 *)(lVar8 - 2) = 0x6488;        /* 0x8864 */
}
```

我方 A2（`pppoe.c:1013-1030`）与之一致：`if (po->vlan_tci) { push 0x8100+TCI+0x8864 } else { dev_hard_header(ETH_P_PPP_SES) }`。
**结论：TCI=0（本实验 untagged）时首帧就是标准 eth+0x8864+PPPoE 头，不存在“漏插/错插 0x8100”导致的帧损坏。**

### 3.2 (b) rcv：OTHERHOST 仅在 tagged 且 VID 匹配时接受；TCI=0 时 OTHERHOST 丢弃

厂商 `pppoe_rcv_core 0x100d08`（证据 02）：

```c
if ((skb->pkt_type & 7) == PACKET_OTHERHOST) {          /* 3 */
    if (!(skb->vlan_present) || ((skb->vlan_tci & 0xfff) == 0) ||
        ((skb->vlan_tci & 0xfff) != po->vlan_tci))
        goto drop;
    skb->pkt_type = PACKET_HOST;                        /* 清 pkt_type */
    skb->vlan_present = 0;                              /* mask 0xfffefff8 */
}
```

厂商 `pppoe_rcv 0x100dd8` **没有**早期的 `if (pkt_type == OTHERHOST) goto drop;`。
我方 A2（`pppoe.c:385-395`）在 `pppoe_rcv_core` 做同样判定（6.18 用 `skb_vlan_tag_present()`/`skb_vlan_tag_get_id()`，
清 `skb->vlan_all=0`），并从 `pppoe_rcv` 删除早期 OTHERHOST drop（`pppoe.c:430` 起注释）。
**结论：untagged TCI=0 会话中，目的 MAC 匹配的帧是 PACKET_HOST，正常进入 ppp_input；OTHERHOST 按厂商语义丢弃。
A2 与厂商二进制一致。**

### 3.3 (c) channel ops、attach/connect 与事件通知

| 项 | 厂商 5.6.3（二进制 `970e0d34…` / `cd397544…`） | 我方 #138 | 差异评估 |
|---|---|---|---|
| `pppoe_chan_ops` | `.data` 32B：`start_xmit=pppoe_xmit`（ABS64 reloc @0），ioctl=NULL，`lockless=1`（.data+0x10 字节 01；证据 05） | `{start_xmit=pppoe_xmit, fill_forward_path=pppoe_fill_forward_path}`，无 lockless；`po->chan.direct_xmit=true`（`pppoe.c:745`） | 6.18 用 `direct_xmit` 取代 lockless；语义等价（bypass xmit 锁/linearize）。非楔死原因 |
| ppp_input 路由 | `!pch->ppp \|\| proto >= 0xc000 \|\| proto == PPP_CCPFRAG` → 放 `pch->file.rq`（channel fd 可读）；否则 `ppp_do_recv`（unit 层） | `ppp_generic.c:2409-2418` 完全相同 | 一致；LCP(0xc021) 走 channel rq，IPCP(0x8021)/IP 走 unit 路径。daemon 同时注册两个 fd 正是为此 |
| ppp_read/poll EOF 语义 | `ppp_read 0x100fc0`：`pf->dead` 或 INTERFACE `n_channels==0 && !SC_LOOP_TRAFFIC` → 0；O_NONBLOCK → -EAGAIN。`ppp_poll 0x100dcc`：同理给 `EPOLLIN\|EPOLLRDNORM`，dead → `EPOLLHUP` | `ppp_generic.c:433-490 / 557-580` 相同 | 一致；这正是自旋的 ready 来源 |
| ATTACH/CONNECT 返回语义 | vendor `ppp_ioctl 0x103650` 内联：`idr_find(unit)` 失败 -ENXIO；`pch->ppp`/`pch->bridge` 已设 -EINVAL；`n_channels++`；成功 0 | `ppp_generic.c:3571-3625 / 1128-1145` 相同 | 一致 |
| 懒注册 netdev | vendor SNPMODE：`if (ppp->dev->reg_state == NETREG_UNINITIALIZED) register_netdev(ppp->dev); else netif_wake_queue(ppp->dev);`；`npmode[]` 初值 `NPMODE_DROP` | 6.18 在 NEWUNIT 时注册 netdev；`npmode` 初值 `NPMODE_PASS` | **差异（P0 候选）**：接口可见时序/默认协议转发不同 |
| NP_BRIDGE | vendor `proto_to_npindex` 增 `PPP_BRIDGE(0x0031)→NP_BRIDGE`；`NUM_NP+1`；`npindex_to_proto` 增 `PPP_BRIDGE`；`npindex_to_ethertype` 增 `ETH_P_802_3` | 6.18 无 NP_BRIDGE：`PPPIOCSNPMODE(0x0031)` 返回 `-EINVAL` | **差异（P0 候选）**：daemon 若在 setup/teardown 对 bridge 协议设 NP mode，我方失败而 vendor 成功 |
| SC_CHANGE_MSS | vendor `SC_CHANGE_MSS=0x00800000` 纳入 `SC_MASK=0x0fe00fff`；`ppp_start_xmit` 内 `change_mss()` 按 `min(chan_min_mtu,mru)-40` 钳 TCP MSS | 6.18 `SC_MASK=0x0f600fff`，无 change_mss；SFLAGS 的 0x800000 被静默丢弃（不报错） | **差异**：官方 MSS 语义缺失；不直接导致 hangup，但属 S-1 对齐项 |
| PPPIOCDETACH | vendor 重写为 unregister+release；`ppp_release` 用 `ppp_unregister(ppp)` | 6.18 返回 `-EINVAL` 并告警；`ppp_release` 用 `unregister_netdevice` | 用户态二进制无 0x4004743c，非楔死路径；P2 记录 |
| `pppoe_rcv` 调用方式 | vendor 直接 `pppoe_rcv_core`（RCU），无 backlog | 6.18 `sk_receive_skb` backlog；`pppox_ioctl` GCHAN 额外 `synchronize_net()` 并把旧队列 drain 进 `ppp_input` | 内部实现差异；GCHAN drain 是 6.18 的竞态修复，不改变 ABI；P2 记录 |
| sockaddr 长度 | vendor 只接受 **0x22(34)**；30 → `-EINVAL` | A2 接受 **30 或 34**（超集） | 官方 daemon 总发 34，行为等价；保留为兼容扩展并文档化 |

### 3.4 (d) PPPIOCSMTU 的精确厂商语义（与 A3 一致）

厂商 `ppp_generic.ko`（`970e0d34…`）`ppp_ioctl 0x103650` 的 `param_2 == 0x40047433` 分支（证据 03）：

```c
lVar9 = *(long *)(piVar18 + 0x1c);              /* chan = pch->chan */
if (lVar9 == 0) { uVar4 = 0xffffffe7; }         /* -ENOTTY */
else if (*(int *)(lVar9 + 0x10) == 0 || iVar5 < *(int *)(lVar9 + 0x10)) {
    *(int *)(lVar9 + 0x10) = iVar5;             /* chan->mtu = val */
    if (ppp != 0 && iVar5 < ppp->chan_min_mtu)  /* ppp+0x94 */
        ppp->chan_min_mtu = iVar5;
}                                                /* 否则 no-op；最终 err=0 */
```

- arg 经 `get_user`（失败 -EFAULT）；chan NULL → -ENOTTY；成功（含 no-op）→ 0；
- **只在 `mtu==0 || val<mtu` 时设置**；同时下调 `ppp->chan_min_mtu`。
- 我方 A3（`ppp_generic.c:780-805`）逐字一致。

> 备注：本波早期曾尝试用 D5 的 `ccmp w1,w22,#0,ne; b.le` 反推存在 “mtu==0 不设置” 的分歧；后核实
> `CCMP #0` 在条件为假时把 NZCV 置 0（Z=0），故 `b.le` 不跳转、仍会设置 —— 与厂商语料一致。A3 无此分歧。
> 残余差异：A3 只移植了 SMTU 本体与字段，没有移植 vendor 的 `chan_min_mtu` 消费者（`change_mss()`），
> 列入 P1（MSS 数据面），不影响本楔死判定。

### 3.5 Q2 小结

- (a)(b)(d) 三处怀疑均被厂商二进制**排除**；A2/A3 在官方 daemon 的实际路径上等价。
- (c) 中与“会话阶段”相关且 vendor 明确不同的项是：**NETDEV_CHANGEMTU flush 保留**（§3.6）、
  **NP_BRIDGE/NP-mode 契约**、**SC_CHANGE_MSS/懒注册/npmode 默认值**。
- 因此数据面 xmit shim 不是楔死原因；控制面（attach/ioctl/事件）才是。

### 3.6 NETDEV_CHANGEMTU flush（vendor 明确禁用，我方仍启用）

厂商 `pppoe_device_event 0x1014f8` 首指令序列对事件做位图过滤：`if (event > 10 || !((0x504 >> event) & 1)) return 0;`
`0x504 = bit2|bit8|bit10` = `NETDEV_DOWN(2) | NETDEV_CHANGEADDR(8) | NETDEV_GOING_DOWN(10)`，**没有 CHANGEMTU(7)**。
GPL patch 同一处：

```c
case NETDEV_CHANGEADDR:
#if 0
// XXX: pppoe sessions will be reconnected by userspace on mtu changes to lesser value
case NETDEV_CHANGEMTU:
#endif
```

我方 `pppoe.c:336-360` 仍为 `case NETDEV_CHANGEADDR: case NETDEV_CHANGEMTU: case NETDEV_GOING_DOWN: case NETDEV_DOWN:
pppoe_flush_dev(dev);`。这是与官方二进制**逐条可证**的偏差；若 RouterOS 在 setup/link-up 期间对 `po->pppoe_dev`
（ether3）调用 SIOCSIFMTU 并改变数值，内核会立即 flush 会话 → 用户态只看到 EOF → `hungup` + PADT。

> 归因注意：本波只找到 daemon 的 `onNetUp`（`FUN_0007af60`）对**自己的接口名**发 SIOCSIFMTU（`FUN_0006dba0`，
> 0x8922）并设 `IFF_UP|IFF_POINTOPOINT`（`FUN_0006dac0`，0x8913/0x8914），其目标更像 PPP 接口而不是 ether3；
> 且 6.18/vendor 的 ppp netdev 都没有 `ndo_change_mtu`，该 ioctl 本身会失败。因此“CHANGEMTU flush 是 Boot #7
> 的直接 killer”**尚未被观测证实**，但它是与官方二进制冲突、且一旦触发即致命的 P0 对齐项。

---

## 4. Q3 — Peer 侧判别：LCP 是否到达

### 4.1 观测事实

`$S/board12_wp12f/30_pppoe/peer_session_wedge.txt` 与 `retry_T1_peer_log.txt`（证据 06）中，Dec 1 的三次会话
（Session 1/2/3，10:04:23 / 10:15:59 / 10:35:50 UTC）的 pppd 日志只有 notice 级：

```text
pppd[15177]: pppd 2.4.7 started by root, uid 0
pppd[15177]: Using interface ppp0
pppd[15177]: Connect: ppp0 <--> /dev/pts/0
pppd[15177]: Modem hangup
pppd[15177]: Connection terminated.
pppd[15177]: Exit.
```

**没有任何 `sent [LCP ConfReq ...]` / `rcvd [LCP ...]` 行。** 对照 wave-1 证据 20（Nov 29 的 peer 客户端模式
pppd，debug 开启）可见 `sent [LCP ConfReq id=0x1 <mru 1480> <magic ...>]` 连续 9 次的形态。
Dec 1 的 pppd 由 rp-pppoe-server 以 `/tmp/wp12e/pppoe-server-options`（require-pap、lcp-echo）派生，
日志中没有 debug 行，**debug 级别未被证明开启**。

### 4.2 判别结论

- 可观测事实是 **peer 侧“纯安静”**：会话在同一秒被拆除，没有可见的 LCP 交互；板上 `/log` 的唯一终止原因
  是零长度读 `hungup`。peer 的 PADT 源 MAC 告警出现在其自身 Session closed/Sent PADT **之后 1 秒**
  （10:16:00 vs 10:15:59），说明**这一条** board PADT 是迟到包；板侧更早的 PADT 不能由该日志排除，
  且与“板侧 daemon 先 hungup、发 PADT、对端随后关 pty”的链条一致。
- 因此判别指向 **H-user（板侧 daemon 未把可用 channel 喂给内核 / 控制面失败）**，而不是 **H-xmit（板→peer
  首帧被 TCI=0 shim 破坏）**；后者还被 §3.1 的厂商二进制证据独立排除。
- 严谨性保留：由于 server-spawned pppd 的 debug 级别不明，日志本身不能 100% 证明“从未收到过 LCP”。
  下一板卡必须在 peer 的 pppd options 中显式加 `debug`，以 `sent/rcvd [LCP ...]` 作为最终判据。

---

## 5. Q4 — 修复规格（S-1：逐处厂商证据 / 豁免条目 / 独立可回退 patch / REA-first）

> 总原则：**不改官方用户态**（PON R1/R4）；只改内核兼容层。每个改动都必须能指认官方二进制证据；
> 每个 patch 独立、可 `patch -p1 -R` 回退；在波次 notes 写“豁免理由 / 影响面 / 验证”。
> 本波**不落任何源码改动**；以下为 implementer 的规格。

### 5.1 P0-1：`pppoe_device_event` 去掉 NETDEV_CHANGEMTU flush（厂商二进制对齐）

| 项 | 内容 |
|---|---|
| 文件/函数 | `$K/drivers/net/ppp/pppoe.c`，`pppoe_device_event()`（现 `pppoe.c:336-360`） |
| 改动 | 从 flush 的 `switch` 中删除 `case NETDEV_CHANGEMTU:`（或按厂商 patch 用 `#if 0` 包住）。保留 `NETDEV_CHANGEADDR`、`NETDEV_GOING_DOWN`、`NETDEV_DOWN`。 |
| 厂商证据 | 厂商 `pppoe.ko` `cd397544…` 的 `pppoe_device_event 0x1014f8`：事件掩码 `0x504`（DOWN/CHANGEADDR/GOING_DOWN），无 CHANGEMTU；GPL patch 同处 `#if 0` + 注释 “pppoe sessions will be reconnected by userspace on mtu changes to lesser value”。 |
| 理由 | RouterOS 用户态在 MTU 变化时自行重连；内核不得在 MTU 事件上杀会话。这是当前 #138 与官方二进制**唯一逐条可证**的 notifier 偏差。 |
| 回退 | `patch -p1 -R`；不影响 ABI/结构体。 |
| 风险 | 低。MTU 变化后会话继续使用旧 MTU 由用户态处理（与厂商一致）。 |
| 验证 | 探针显示 `pppoe_device_event` 在 ether3 上只收到 2/8/10 才 flush；对 ether3 改 MTU（测试）不再触发 `pppoe_flush_dev`。 |

### 5.2 P0-2：`ppp_generic` 的 NP-mode/SC_CHANGE_MSS/懒注册契约（厂商二进制对齐）

| 子项 | 文件/函数 | 改动 | 厂商证据 |
|---|---|---|---|
| NP_BRIDGE | `ppp_generic.c`：`proto_to_npindex()`、`npindex_to_proto[]`、`npindex_to_ethertype[]`、`NUM_NP`；`include/uapi/linux/if_ppp.h` 增 `PPP_BRIDGE 0x0031`（若未定义） | `NUM_NP 6→7`；`case PPP_BRIDGE: return NP_BRIDGE`；数组增 `PPP_BRIDGE` / `ETH_P_802_3` | 厂商 patch hunk（`linux-5.6.3.patch` ppp_generic 段）；厂商 `ppp_ioctl 0x103650` 对 `0x0031` 的 SNPMODE 返回 0 |
| SC_CHANGE_MSS | `include/uapi/linux/ppp-ioctl.h`、`ppp_generic.c` | 定义 `SC_CHANGE_MSS 0x00800000`；`SC_MASK 0x0f600fff → 0x0fe00fff`；`ppp_start_xmit()` 增 `change_mss()`（按 `min(chan_min_mtu,mru)-40` 钳 TCP MSS，vendor patch 逐行） | 厂商 patch 的 `change_mss()` 全文与 `SC_CHANGE_MSS` hunk |
| SNPMODE 懒注册 | `ppp_generic.c` `case PPPIOCSNPMODE` | `if (ppp->dev->reg_state == NETREG_UNINITIALIZED) register_netdev(ppp->dev); else netif_wake_queue(ppp->dev);` | 厂商 patch hunk |
| npmode 初值 | `ppp_generic.c` `ppp_dev_configure()` | `npmode[indx] = NPMODE_DROP`（vendor） vs 6.18 `PASS` | 厂商 patch hunk（与懒注册配套） |

- **结构体影响（高风险）**：`NUM_NP 6→7` 改变 `struct ppp` 的 `npmode[]` 大小与后续字段偏移；`pppoefp.ko`
  及其他直接读 `struct ppp`/`struct channel` 的模块必须用同一头文件**全量重建**，并审计 pppoefp 的硬编码
  偏移（`ppp_get_stats`/`ppp_net_ioctl`/fast-path attach）。本项必须独立 patch、单独上板验证，不与 P0-1 混在一个
  验收结论里。
- **npmode DROP 初值**：这是 vendor 行为（daemon 随后用 SNPMODE 设 PASS）；若单独合入而 daemon 未按预期设
  mode，会表现为“链路 up 但 IP 不通”。建议作为可独立回退的子 patch，并在验收中检查 `PPPIOCSNPMODE` 的
  协议序列与返回。
- **与楔死的关系**：若探针证明 setup 期 daemon 对 `PPP_BRIDGE(0x0031)` 调 SNPMODE，本项即为直接 killer 修复；
  若探针证明是 CHANGEMTU flush，则 P0-1 为 killer 修复、本项为 S-1 对齐与数据面 parity。两者都应做（官方
  二进制为准），但验收归因要分开。

### 5.3 P0-3：诊断插桩（不改行为）

- 板级 tracefs kprobe/kretprobe（下一板卡、在 `/interface pppoe-client enable` **之前**布好）：
  `ppp_ioctl`（cmd/arg + 返回）、`pppoe_connect`、`pppoe_release`、`pppoe_flush_dev`、`pppoe_device_event`
  （event/dev）、`ppp_connect_channel`、`ppp_disconnect_channel`、`ppp_unregister_channel`、`ppp_input`、
  `__pppoe_xmit`（返回）、`ppp_poll`/`ppp_read`（可选）。命令与快照清单见 §5.5。
- peer 侧 pppd options 显式加 `debug`，抓 `sent/rcvd [LCP ...]`（Q3 的最终判据）。
- 目的：一次运行回答三个问题——(1) attach 的哪个 ioctl 返回了什么；(2) 有没有 ether3 上的 CHANGEMTU/CHANGEADDR
  触发 flush；(3) channel 是何时、被谁 unregister（daemon close / flush / PADT work）。

### 5.4 P1/P2（不阻塞本次归因，但属官方对齐/数据面 parity）

1. **保留 A2/A3**：`pppoe.c` 的 34 字节 sockaddr+TCI、条件 0x8100、OTHERHOST/vlan 匹配；`ppp_generic.c` 的
   PPPIOCSMTU 本体与 `chan_min_mtu` 字段。已逐字段对照厂商二进制，结论：不改。
2. **PPPIOCSMTU 的消费者**：厂商 `change_mss()` 使用 `chan_min_mtu`；若不做 P0-2 的 MSS clamp，`chan_min_mtu`
   只是一个未被消费的字段（数据面差异，非楔死）。
3. **ppp_deflate**：官方 ppp bundle 带 `ppp_deflate.ko`；我方 `.config` `CONFIG_PPP_DEFLATE is not set`，
   initrd 不部署。若 RouterOS profile 启用压缩/CCP，`PPPIOCSCOMPRESS`/CCP 协商会失败。列入 P1 数据面 parity
   （与本次楔死无关，但同一 PPP 契约面）。
4. **PPPIOCDETACH / ppp_release / 直接 pppoe_rcv 路径**：官方二进制与 6.18 的内部差异；用户态不使用
   `0x4004743c`，暂列 P2 记录，不做行为修改。
5. **sockaddr 长度**：A2 接受 30/34（超集）；官方总发 34。保留并在 notes 里作为“兼容扩展”记录，不影响官方路径。

### 5.5 下一板卡：捕获窗口、楔死恢复与验收

**纪律（R-06）**：单飞锁；上电前行为级身份验证（console 有真实板卡输出、relay `C0 01` 预期）；断电 ≥30 s；
RAM-only；`write-sect=0`；不在管理口 lan4 做破坏性测试；逐次 `BOARD_BOOT_LEDGER.md` 台账与串口证据。

**窗口布置（在 enable 之前，全部从 compat shell（Linux 侧只读/调试）执行）**：

```sh
# 1) 预加载 PPP 模块（RAM-only；确保 kprobe 能按符号解析）
modprobe ppp_generic; modprobe pppox; modprobe pppoe
# 若无 modprobe，用 insmod /ros/lib/modules/6.18.60/.../ppp_generic.ko 等按依赖顺序加载

# 2) tracefs
mount -t tracefs nodev /sys/kernel/tracing 2>/dev/null || true
cd /sys/kernel/tracing || exit 1
echo 0 > tracing_on; : > trace; : > kprobe_events
echo 'p:ppp_ioctl ppp_ioctl cmd=%x1 arg=%x2 file=%x0' >> kprobe_events
echo 'r:ppp_ioctl_ret ppp_ioctl ret=$retval' >> kprobe_events
echo 'p:pppoe_ev pppoe_device_event event=%x1 info=%x2' >> kprobe_events
echo 'p:pppoe_con pppoe_connect' >> kprobe_events
echo 'r:pppoe_con_ret pppoe_connect ret=$retval' >> kprobe_events
echo 'p:pppoe_rel pppoe_release' >> kprobe_events
echo 'p:pppoe_flush pppoe_flush_dev dev=%x0' >> kprobe_events
echo 'p:ppp_con ppp_connect_channel unit=%x1' >> kprobe_events
echo 'r:ppp_con_ret ppp_connect_channel ret=$retval' >> kprobe_events
echo 'p:ppp_disc ppp_disconnect_channel' >> kprobe_events
echo 'p:ppp_unreg ppp_unregister_channel chan=%x0' >> kprobe_events
echo 'p:ppp_in ppp_input chan=%x0 skb=%x1' >> kprobe_events
echo 'p:pppoe_xmit __pppoe_xmit sk=%x0' >> kprobe_events
echo 'r:pppoe_xmit_ret __pppoe_xmit ret=$retval' >> kprobe_events
echo 1 > events/kprobes/enable; echo 1 > tracing_on

# 3) 后台捕获（写到 RAM）
cat trace_pipe > /tmp/wp12g_trace.log &
dmesg -w > /tmp/wp12g_dmesg.log &

# 4) 基线快照
cat /proc/net/pppoe > /tmp/wp12g_pre_pppoe.txt 2>&1
cat /sys/class/net/ether3/{mtu,address,flags} > /tmp/wp12g_pre_eth3.txt 2>&1
```

**触发（RouterOS CLI，短命令、避免 PTY 折行；凭据不落盘，见 SECURITY_SCRUB_NOTE）**：

```text
/interface pppoe-client add name=ppp-lab interface=ether3 service-name=xg-lab ac-name=XG-LAB-AC profile=default add-default-route=no use-peer-dns=no keepalive-timeout=30 disabled=yes
/interface pppoe-client set [find name=ppp-lab] user=$PPP_USER
/interface pppoe-client set [find name=ppp-lab] password=$PPP_PASS
/interface pppoe-client enable [find name=ppp-lab]
```

**peer 侧（同一时间窗）**：在 `/tmp/wp12e/pppoe-server-options` 中加 `debug`（或等价的 pppd 选项），重启
rp-pppoe-server，并 `logread -f > /tmp/wp12g_peer.log &`（或串口抓取）。

**楔死发生时（不要用 RouterOS 的 ppp CLI，会阻塞）**，从 compat shell 立即快照：

```sh
ps w | grep -E 'ppp|nova' > /tmp/wp12g_post_ps.txt
for p in $(pidof ppp); do
  cat /proc/$p/stat /proc/$p/status /proc/$p/wchan /proc/$p/syscall >> /tmp/wp12g_post_proc.txt 2>&1
  cat /proc/$p/stack >> /tmp/wp12g_post_stack.txt 2>&1
done
cat /proc/net/pppoe >> /tmp/wp12g_post_pppoe.txt 2>&1
cat /sys/class/net/ppp0/{mtu,flags,operstate,address} >> /tmp/wp12g_post_ppp0.txt 2>&1
cat /sys/class/net/ether3/{mtu,address,flags} >> /tmp/wp12g_post_eth3.txt 2>&1
cp /sys/kernel/tracing/trace /tmp/wp12g_trace_snapshot.log
tail -200 /tmp/wp12g_trace.log > /tmp/wp12g_trace_tail.log
dmesg | tail -200 > /tmp/wp12g_dmesg_tail.log
```

**恢复**：按 R-06 断电 ≥30 s → 重新上电到回滚镜像或同一镜像；台账记录 boot 序号/目的/结果/串口/`write-sect`；
确认 `write-sect-since-reboot=0`、`write-sect-total=0`、无 Oops/BUG/panic；`/export terse` 与基线 0 增 0 删。

**判据（一次运行即可归因）**：
- 若 trace 显示 setup 期 `ppp_ioctl(0x4008744b)`（SNPMODE）返回 `-EINVAL` 且 protocol=0x0031 → H-npmode 成立，
  P0-2 为 killer 修复。
- 若 trace 显示 ether3 上出现 `pppoe_device_event(event=7)` 且紧随 `pppoe_flush_dev`/`ppp_unregister_channel`
  → H-notifier 成立，P0-1 为 killer 修复。
- 若 trace 显示 `ppp_connect_channel` 返回 0、`pppoe_connect` 返回 0、SMTU 返回 0、且无 notifier flush，而
  `ppp_unregister_channel` 由 `pppoe_release`（daemon close）触发 → 触发在用户态 setup 决策；继续看
  `ppp_ioctl` 中第一个非 0 返回的 cmd（这是最直接的失败点）。
- 若 attach 返回 0 且日志出现 `ERROR: couldn't attach to PPP unit` → GCHAN/ATTCHAN/CONNECT 中的具体失败由
  `ppp_ioctl`/`ppp_connect_channel` 返回码定位。

**修复验收（P0-1+P0-2 之后）**：peer debug 看到 `sent/rcvd [LCP ConfReq/ConfAck]`；PAP 成功；IPCP 地址
`10.70.0.x`；`/ppp active print` 出现会话；双向 ping 5/5；板 `/log` 无 `hungup`；进程不 R 态自旋；
ppp provider CLI 正常；`write-sect 0/0`；export diff 0；无新 Oops/BUG/panic。

---

## 6. 风险与开放问题

1. **归因未闭环（最高优先）**：内核 EOF 的触发路径在现有板上证据中没有 dmesg/串口记录；P0-1/P0-2 是
   厂商二进制证据充分且“若触发即致命”的候选，但本波**没有观测到**是哪一条在 Boot #7 触发。必须以 §5.5
   的探针运行归因，不能以代码审阅代替。
2. **P0-2 的结构体风险**：`NUM_NP`/`struct ppp` 变化会改变 `pppoefp.ko` 等模块依赖的内部偏移。必须全量重建
   ppp 相关模块，审计 pppoefp 的 fast-path attach/统计路径；建议把 NP_BRIDGE 与 MSS/npmode 拆成独立 patch。
3. **npmode 默认 DROP**：与 vendor 对齐可能改变数据面默认行为；若 daemon 的 SNPMODE 序列不完整，会出现
   “链路 up 但 IP 不通”。需要单列验证。
4. **自旋的停止路径**：本波证明自旋环是“永久 READY fd + 回调不 remove”，并指出 `FUN_00073414` 的
   state==9 提前返回会跳过 `0x7b050` 的 stop；但“Boot #7 时确实处于 state==9”是代码推断，未 trace。探针
   应同时抓 `ThinRunner::step`/read 的返回（若可）或至少用 `/proc/<pid>/syscall` 观察 poll/read 循环。
5. **peer debug 级别**：Dec 1 的 server-spawned pppd 没有 debug 行，Q3 的“纯安静”结论有日志级别保留；
   下一板必须显式加 `debug`。
6. **A2 的 30/34 兼容**：官方只发 34；保留超集不影响官方行为，但若未来有第三方 30 字节使用者，会走不同
   语义（TCI=0）。已在 specs 中记录。
7. **ppp_deflate/压缩**：若 profile 启用压缩，当前 initrd 缺 `ppp_deflate.ko`，会在 CCP 阶段失败；与本楔死
   无关，但属同一契约面，需在后续数据面验收中覆盖。

---

## 7. 自检（self-check）

### 7.1 规则合规

- [x] **未上板**：无板卡 CLI、串口、继电器、ping/路由经板；板保持 #138 现场未动。
- [x] **未改源码/未构建/未 git**：只读 `$K` 源码、只读板上证据；所有 Ghidra 输出在 `/tmp` 与证据目录。
- [x] **R-07**：所有 ARM/arm64 反汇编在 ax3lab 服务器端；ssh 全部带 `-F`；未用 Windows 侧工具对 ARM ELF 下结论。
- [x] **R-01/R-10**：每条结论给出函数地址/语料文件/哈希；厂商二进制与 GPL 源码冲突处以二进制为准
  （如 34 字节 sockaddr、0x8100 条件插入、CHANGEMTU 掩码）。
- [x] **PON R10**：未读写任何凭据；证据中不含用户名/口令/JWT；SECURITY_SCRUB_NOTE 只做摘要。
- [x] **S-1**：修复规格逐项附厂商二进制证据、影响面与回退；未把“未观测”的候选写成已证实。
- [x] 未触碰 `$S/kernel/wp12g_*`（另一 agent 的 nexthop 文件）与 `$S/wg/`、`$S/switch/`。

### 7.2 结论证据对照（抽样）

| 结论 | 证据 |
|---|---|
| 官方 daemon 的 channel 包装 fd/ioctl 契约 | `FUN_0006dd40/0x6c6e0/0x6c378/0x6c9c4/0x6c310/0x6c564/0x6c474/0x6c4cc/0x6c034` 反编译（证据 12） |
| 34 字节 connect 与 attach 后 LCP 启动 | `FUN_00033880` 0x33938 `mov r2,#0x22`；`FUN_0007aab8` 0x7aae4..0x7ab0c setFd→attach→LCP（证据 11） |
| attach 失败路径 | 0x7ab08 `subs r9,r0,#0; bne 0x7ab30`；失败 `this->vtable+0x28`（0x7ab10） |
| 自旋环 | `libumsg` step 0x458cc/0x358cc `poll()` + 逐 revents 回调；`FUN_0006cbc8` 只读不 remove；stop 在 0x6c7e4 |
| hangup 语义 | `FUN_00075a24` len==0 → `"hungup"` → `FUN_00073414`；state==9 提前返回（0x73414） |
| TCI=0 xmit 不带 0x8100 | 厂商 `__pppoe_xmit 0x100b2c`；A2 `pppoe.c:1013` |
| OTHERHOST/vlan 语义 | 厂商 `pppoe_rcv_core 0x100d08`；A2 `pppoe.c:385` |
| SMTU 语义 | 厂商 `ppp_ioctl 0x103650` 0x40047433 分支；A3 `ppp_generic.c:780` |
| vendor notifier 无 CHANGEMTU | 厂商 `pppoe_device_event 0x1014f8` 掩码 0x504；GPL patch `#if 0` |
| peer 侧无 LCP 行 | `peer_session_wedge.txt` / `retry_T1_peer_log.txt`；对照 `20_wp10_peer_pppd_log.txt` |

### 7.3 未完成/待证（诚实登记）

- 内核 EOF 的具体触发路径（CHANGEMTU vs SNPMODE vs 其它）**未观测**；需 §5.5 探针。
- Boot #7 时 daemon 是否已在 state 9（跳过 stop）**未 trace**；由代码推断。
- peer pppd 的 debug 级别未证实；Q3 的“纯安静”有日志级别保留。
- 本波未做板级/peer 实时操作（遵守任务边界）。

---

## 8. 附录：证据索引与哈希

证据目录：`$S/ppp/rea_evidence_wedge/`（12 个文件）：

| 文件 | 内容 |
|---|---|
| `01_vendor_pppoe_xmit_cond.txt` | 厂商 `__pppoe_xmit 0x100b2c` 条件 0x8100 反编译 |
| `02_vendor_pppoe_rcv_otherhost.txt` | 厂商 `pppoe_rcv_core 0x100d08` / `pppoe_rcv 0x100dd8` |
| `03_vendor_pppg_smtu_and_channel.txt` | 厂商 `ppp_ioctl 0x103650` SMTU 分支 + poll/read/input 语义 |
| `04_vendor_notifier_changemtu.txt` | 厂商 `pppoe_device_event 0x1014f8` 掩码 + GPL hunk |
| `05_vendor_chan_ops.txt` | 厂商 `pppoe_chan_ops` 数据（lockless=1）与我方 ops |
| `06_peer_logs_and_debug_level.txt` | Dec 1 peer 日志 + Nov 29 debug 对照 |
| `07_board_wedge_evidence.txt` | `WEDGE_SUMMARY.json` + `SECURITY_SCRUB_NOTE.md` |
| `08_kernel_source_lines.txt` | #138 `pppoe.c`/`ppp_generic.c` 关键行号摘录 + `.config` |
| `09_addressing_and_corpus.txt` | 语料/哈希/地址约定 + 静态 vcall 扫描结果 |
| `10_raw_libumsg_thinrunner.txt` | libumsg ThinRunner add/remove/step/run 原始 REA |
| `11_raw_session_handler.txt` | 0x7aab8 指令级反汇编 + 合并函数上下文 |
| `12_raw_ppp_channel_contract.txt` | `/nova/bin/ppp` 通道包装方法原始 REA（本波强制建函数） |

校验：`$S/ppp/SHA256SUMS.wp12g_ppp` 覆盖本文与证据目录全部文件（除自身）；生成后在服务器
`cd $S/ppp && sha256sum -c SHA256SUMS.wp12g_ppp` 自校验（结果记录于交付报告）。

---

*本文只描述分析结论与修复规格；未对任何源码、镜像、板卡或 git 仓库做修改。*
