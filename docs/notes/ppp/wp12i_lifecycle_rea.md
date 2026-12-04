# wp12i — B.2 生命周期 REA：官方配对 fd 退役机制、本方楔死归因与修复判定

- 日期：2026-12-02（服务器本地 CST）
- 角色：B.2-lifecycle REA wave（**未上板、未改源码、未构建、未 git**；只读板级证据、语料与 #139 源码树）
- 输入证据：`$S/board14_wp12h/`（Boot #15–#18；`30_pppoe/`、`wedge_after_t3/`）、
  `$S/ppp/wp12e_pppoe_rea.md`（`318c3b15…`）、`$S/ppp/wp12g_ppp_wedge_rea.md`（`f07d2120…`）、
  `$S/ppp/wp12h_teardown_rea.md`（`559dc7ed…`）
- 语料：官方 `/nova/bndl/ppp/nova/bin/ppp`（sha256 `5f88a4c8…`）及 REA 语料
  `$W/pseudocode_user/bndl__ppp__nova__bin__ppp/functions/`（2914 个函数文件 / 索引 3357 项）；
  厂商 5.6.3 `ppp_generic.ko`（`970e0d34…`）/`pppoe.ko`（`cd397544…`）/`pppox.ko`（`a101e505…`）语料
- 我方源码（只读）：`$K = .../ros-kernel/linux-6.18.60-realdev`，`drivers/net/ppp/{ppp_generic,pppoe,pppox}.c`
  （`.version`=139）
- 地址约定：`/nova/bin/ppp` 的 REA 地址 == ELF vaddr；厂商 `ppp_generic.ko` 语料地址 = 符号地址 **+0x1003d0**；
  厂商 `pppoe.ko`/`pppox.ko` 语料地址 = 符号地址 **+0x100348**；`libumsg.so` 语料 = vaddr **+0x10000**
- 本波交付：本文；`$S/ppp/rea_evidence_lifecycle/`（10 个证据文件）；`$S/ppp/SHA256SUMS.wp12i`（自校验）

---

## 0. 结论速览（verdict）

**一句话：官方守护进程的 fd 退役完全由用户态状态机驱动；#17/#15 证据证明本方内核上守护进程的
destroy 路径本身是正确的（state 6..8 → LCP TermReq “administrator request”），楔死发生在其后的
“stop → state 9 → close AF_PPPOX → serialize → transport close → ppp_release”链未完成，而内核能提供的
全部官方语义输入要么被守护进程忽略/从不回读（SNPMODE/GFLAGS 返回值），要么与本窗口无关
（延迟注销需要 ppp_release，而它从未发生；CHANGEMTU flush 已在 #139 由 P0-1 对齐）。唯一剩余的
官方时间差（首次 SNPMODE 懒注册 netdev）在同一 setup 内仅移动 <1 ms，且处于约 126 ms 的发现/attach
窗口之前，未被证明能改变 teardown 顺序。因此本波给出 **parity boundary（known divergence）判定**，
而不是伪修复；T2 官方对齐仍必须做，但不得冒充本楔死的修复；“让 0x31 返回 0”的廉价 hack 已被证明无效。**

### 0.1 已证实（proven）

| # | 结论 | 关键证据 |
|---|---|---|
| P1 | 状态枚举 0..9 与名称表、各状态设置点已地址级重建 | 证据 01/02；名表 `0x9f488`；setter `FUN_000752d4` |
| P2 | 已建立 PPPoE 会话的状态为 8（connected）；若 NCP 位图未清则为 7；两者与 6 同属 destroy 的 6..8 分支 | 证据 02；`FUN_00079f84`；`FUN_00076788` |
| P3 | **#17 的 destroy 走的是 state 6..8 终止分支，不是 state==0 短路**：723.817043 的 eth1 47 B 帧 = 14+6+2+4+21（“administrator request”），只由 `FUN_00076788` 的 6..8 分支发出 | 证据 05；`td_trace.txt`；`FUN_00076788`/`FUN_0007a3c4` |
| P4 | 723.827575 的 `pppoe_release` 是本方守护进程主动 close(AF_PPPOX) 引起（同线程 [000]），随后 `ppp_unregister_channel`/`ppp_disconnect_channel`；窗口内**无 ppp_release、无 unregister_netdevice_queue/DELLINK** | 证据 05；`td_event_sequence.txt` |
| P5 | 若 socket close 时 state==9，`FUN_00074850` 会同步触发 serialize → `FUN_0007a2c0` → `FUN_0006cb7c` → close(unit fd) → ppp_release；窗口内无 ppp_release ⇒ 该链未完成（推断 close 时 state !=9，或后续 stop/serialize 未执行） | 证据 04；`FUN_00074850/0x736d8` |
| P6 | 守护进程在 5 个 SNPMODE 调用函数（共 8 处调用）全部丢弃返回值，且全二进制无 PPPIOCGNPMODE（0xc008744c）回读；GFLAGS 只做读改写 | 证据 07 |
| P7 | 厂商 NP_BRIDGE（0x31→NP 6，NUM_NP=7）与懒注册已由厂商二进制/ GPL patch 证实；#139 仍是 NUM_NP=6、NEWUNIT 注册、同步注销 | 证据 08；厂商 `FUN_001004cc`/`FUN_00103650` |
| P8 | CHANGEMTU notifier flush 已在 #139 对齐（P0-1 patch，`pppoe.c` `#if 0`；厂商事件位图 0x504 无 CHANGEMTU） | 证据 08；`wp12g_p01_pppoe_notifier.patch` |
| P9 | T3 失败建立楔死与 #17 同签名：失败单元 ppp1 残留、其 pppoe session 已消失、无 ppp_release、daemon R 自旋（stime 27259 / utime 1508） | 证据 06；`wedge_summary_corrected.json`、`sys_class_net.txt`、`proc_net_pppoe.txt` |

### 0.2 已排除/证伪（falsified）

| # | 假设 | 结论 |
|---|---|---|
| F1 | H-TD1（6.18 同步 DELLINK 先于 stop）是 #17 的成因 | **不支持**：窗口内无 DELLINK；destroy 在 DELLINK 之前已经以 6..8 分支执行 |
| F2 | #17 的 destroy 命中 state==0 短路 | **证伪**：47 B TermReq “administrator request”证明 state 6..8 |
| F3 | 第 3 个 SNPMODE 的 -EINVAL 直接改变守护进程状态机 | **证伪**：返回值被丢弃、无 NP 模式回读（P6） |
| F4 | T1（ppp_release 延迟注销）可修复本窗口 | **不可能**：窗口内 ppp_release 从未发生 |
| F5 | CHANGEMTU flush 是 #139 的成因 | **已对齐**：P0-1 在 #139 内；厂商同样不 flush |
| F6 | 直接调用内核侧 stop/close 或伪造 DELLINK 可作为修复 | **禁止**：非官方事件，违反 R-01/R-03 与 PON R1/R4 |

### 0.3 修复判定（详 §6）

- **本楔死：parity boundary**。在“只允许官方语义”的约束下，内核无法驱动守护进程走完其自身的
  退役链；任何能强制该链的内核行为都必须伪造守护进程内部事件或非官方 DELLINK。
- **官方对齐工作（R-01/S-1 义务，非本楔死修复）**：T2a 懒注册（+ release reg_state 守卫）→
  T2c SC_CHANGE_MSS → T2d npmode DROP → T2b NP_BRIDGE/NUM_NP；T1 延迟注销留待后续窗口。
- **Boot #19**：以 T2a 为唯一官方时间变量做判别实验；新增 fd 级 kprobe（`ksys_read`/`close_fd`）
  与 `/proc/<pid>/fd` 快照，补上 #15–#18 缺失的用户态可观测证据。通过则升级为修复；不通过则按
  `XG040G-PPP-LIFECYCLE-001` 记录已知偏差并收口。

---

## 1. 方法与语料（R-07 / R-10）

| 项 | 值 |
|---|---|
| 服务器 | `ax3lab`；一律 `ssh -F C:/Users/hwb/.ssh/config ax3lab` |
| 反汇编/REA | 服务器端 objdump/readelf + 既有 REA 语料；vtable-only 方法用指令级反汇编补足 |
| 用户态语料 | `$W/pseudocode_user/bndl__ppp__nova__bin__ppp/`（2914 函数文件；索引 3357 项） |
| 厂商模块语料 | `$W/pseudocode/bndl__ppp__lib__modules__5.6.3__kernel__drivers__net__ppp__{ppp_generic,pppoe,pppox}/functions` |
| 我方源码 | `$K/drivers/net/ppp/*.c`（#139，只读） |
| 板级证据 | `$S/board14_wp12h/30_pppoe/`、`$S/board14_wp12h/30_pppoe/wedge_after_t3/`（只读） |
| 语料缺口 | `0x6c7e4/0x6cb7c/0x6c9c4/0x74850/0x73784/0x7aab8` 等 vtable-only 方法不在默认语料；本波用 objdump 指令级复核 |

本波 ssh 均带 `-F`；所有 ARM32 反汇编/readelf/objdump 均在服务器端执行（R-07）。

关键 ioctl 常量（守护进程传输封装）：

| 常量 | 名称 | 位置/证据 |
|---|---|---|
| 0xc004743e | PPPIOCNEWUNIT | `FUN_0006c6e0`（transport +0x0c） |
| 0x40047438 | PPPIOCATTCHAN | `FUN_0006c9c4`（attach） |
| 0x4004743a | PPPIOCONNECT/ATTACH 辅助 | `FUN_0006c9c4` |
| 0x4008744b | PPPIOCSNPMODE | `FUN_0006c034`（transport +0x34） |
| 0x8004745a / 0x40047459 | PPPIOCGFLAGS / SFLAGS | `FUN_0006c0bc/0x6c134` |
| 0x40047433 | PPPIOCSMTU（厂商扩展） | `FUN_0006c310`（transport +0x64） |

板级证据哈希见 §9 与证据 10。

---

## 2. Q1(a) — 官方守护进程状态机重建

### 2.1 状态枚举（0..9）

状态名表在 `.rodata` `0x9f488`（10 个非空指针 + 0x9f4b0=NULL），`FUN_000733ac` 以 `state < 0xb` 索引：

| state | 名称字符串 | 地址 | 语义/首次设置点 |
|---|---|---|---|
| 0 | `disconnected` | `0x913b8` | 初始（ctor `0x750b8`）；serialize state9 末尾经 `FUN_000752d4` 置 0（`0x78d5c`）；modem 端口复位（`0x23ef4`，非 PPPoE 路径） |
| 1 | `waiting for packets...` | `0x96921` | serialize state2 成功后置 1（`0x789e8` 区段）；`0x752e8` 由 1→4 |
| 2 | `initializing...` | `0x96938` | `start()` `FUN_000786f0` 置 2（setter @`0x787f4`） |
| 3 | `initializing...` | `0x96938` | state 2 被 stop 时置 3（`0x79868` case 2 @`0x79944`）；serialize 3→9 |
| 4 | `connecting...` | `0x96948` | `0x752e8` 置 4（@`0x75328`）后调用 connect |
| 5 | `link established` | `0x96956` | `FUN_00073474` “PPP connected” 4→5（@`0x734a8`）；linkDown 6..8→5 |
| 6 | `authenticating...` | `0x96967` | `FUN_00075498` linkUp 5→6（@`0x754c4`） |
| 7 | `authenticated` | `0x96126` | authUp（`FUN_000854fc`）6→7（@`0x855c0`）；NCP down 8→7 |
| 8 | `connected` | `0x95fa4` | NCP-up 位图空（`FUN_00079f84`，@`0x79fb8`） |
| 9 | `terminating...` | `0x96979` | stop 1/4/5/6/7/8→9（@`0x79964`）；initializeFailed→9；serialize 3→9 |

> 状态 3 与 2 共用 “initializing...” 字符串；`0x79868` 的 stop switch 对 state 3 打
> “ERROR: stop on invalid state 3”并返回（3 由 serialize 的 3→9 分支处理）。
> 证据：`rea_evidence_lifecycle/01_state_enum.txt`、`02_state_transitions.txt`。

### 2.2 转移表与设置点（地址级）

```text
  [ctor 0x750b8] 0
  start() 0x786f0:     0 -> 2        (setter 0x752d4 @0x787f4)
  0x752e8:             1 -> 4        (@0x75328) ; then vtable+0xac (connect-side)
  PPP connected 0x73474: 4 -> 5      (direct store @0x734a8; requires state==4)
  linkUp 0x75498:      5 -> 6        (store @0x754c4; requires state==5)
  authUp 0x854fc:      6 -> 7        (setter @0x855c0)
  NCP up 0x79f84:      7 -> 8        (setter @0x79fb8; when S+0x264 bitmap == 0)
  mask clear 0x77c38:  8 -> 7        (store @0x77c74)
  linkDown 0x75470:  6/7/8 -> 5      (store @0x75488)
  stop 0x79868:    1/4/5/6/7/8 -> 9  (@0x79964, then vtable+0xa4)
  stop 0x79868:        2 -> 3        (@0x79944, no +0xa4)
  serialize 0x788dc:   3 -> 9        (@0x78930, then vtable+0xa4)
  serialize 0x788dc:   9 -> 0        (state9 block tail @0x78d5c via FUN_000752d4; then destroy/restart)
  initializeFailed 0x75418: -> 9     (@0x75450, then vtable+0xa4)
```

`FUN_000752d4(S,new)` 是唯一带日志的 setter：若状态变化且 `S+0x1c0` 非空，用 `FUN_0001af08`
打印 “old -> new” 并调用名称 getter。直接 store 的路径（4→5、5→6、8→7、linkDown）不经过 setter
日志，但语义相同。

### 2.3 NCP 位图与 state 8

`FUN_00079f84(S, bit)`：

```c
S+0x268 &= ~bit;                 // 清除“未完成”位
if (S+0x264 & bit) return;       // 该协议已在“已上”位图中
if (S+0x264 == 0) {              // 所有协议都已上报
    state = 8;                   // connected
    vtable+0x80;                 // 启动 idle/checker 定时器
}
S+0x264 |= bit;
if (bit==1) vtable+0x90; else if (bit==4) vtable+0x94;
```

调用点：IPCP up `FUN_0008a5f8` → `(S,1)`；IPv6CP up `FUN_00089724` → `(S,4)`；
0x31/bridge NCP up `FUN_000892c8` → `(S,2)`。本实验板获得 10.70.0.103 ⇒ IPCP up 已发生 ⇒
**已建立会话处于 state 8（最坏情况 7，若另有未清位）**。6/7/8 三者在 destroy 时走同一分支。

### 2.4 stop 族与 vtable（关键区分）

| 族 | stop 槽 `+0xb4` | 行为 | 数据中的 vtable |
|---|---|---|---|
| A 基类 | `0x79868` | 取消定时器、状态更新、state 1/4..8→9；**不触碰 transport** | `0x9f530`（基 ctor）、服务对象 Iface `0x9bc34` |
| B 传输停止 | thunk `0x79990`（`sub r0,#8; b FUN_0007b050`） | LCP/子协议 finished → transport vtable+0x1c=`FUN_0006c7e4`（`removeSocket` unit+channel）→ tail `0x79868` | 会话/连接 Iface 表 `0x991f0`、`0x99620`；字面量 `0x79990` 出现在 12 张 vtable 像中 |
| C 变体 | thunk `0x1b3b8`（→`FUN_00023808`） | 先 `FUN_0007b050`，再按 state==3 走 vtable+0xb8 | 以 `0x980f0` 为基的族 |

**transport close（唯一产生 ppp_release 的路径）**：Iface vtable+0x44 = thunk `0x73304` →
`FUN_0007a2c0` → transport vtable+0x18 = `FUN_0006cb7c`：先 stop（removeSocket ×2，清 owner），
再 `close(unit fd)`、`close(channel fd)`；unit fd 的 close 触发内核 `ppp_release`。
对会话类 Iface 表 `0x99620`：`+0xa4`=close AF_PPPOX（thunk `0x2d2c8`→`FUN_000337c4`），
`+0xac`=connect（thunk `0x2d780`→`FUN_00033880`），`+0xb4`=传输停止 stop，`+0xc8`=`FUN_00074850`。

证据：`03_vtable_families.txt`、`04_destroy_chain.txt`。

### 2.5 destroy / terminate / serialize 的精确语义

```c
FUN_00076854(S):                      // "PPP destroy"
  S+0x1f8 = 1;                        // destroy 标志
  if (state == 0) { cancel timer; (*(*S+4))(S); return; }   // state-0 短路：析构，无 stop/close
  FUN_00076788(S);

FUN_00076788(S):                      // terminate
  cancel S+0x1dc;
  if (state not in 6..8) { (*(*S+0xb4))(S); return; }       // 直接 stop
  (*S+0x3c)(S, 10, "administrator request");                // -> 0x7a3c4 -> LCP TermReq
  arm 100 ms timer FUN_0007dd88(S, &0x788b8, 0, 100);

FUN_000788b8(S):                      // 100 ms 强制 timer
  S+0x1dc = 0;
  if (state == 0) goto 0x7882c;       // 重连调度，不 stop
  (*(*S+0xb4))(S);                    // 否则 stop（会话类 -> 0x7b050 -> removeSocket）

FUN_00079868(S):                      // stop
  ... timers/status cleanup ...
  switch (state) {
    1,4,5,6,7,8: setter(S,9); (*(*S+0xa4))(S); return;      // +0xa4 = close socket/serialize 入口
    2: setter(S,3); return;
    9: return;
    default(3): log "ERROR: stop on invalid state";
  }

FUN_0007b050(B):                      // 会话族传输停止
  LCP close (if LCP state > 1); 5 children "finished";
  if (B+0x318 != 0) (*(*transport+0x1c))();   // 0x6c7e4: owner!=0 时 removeSocket(unit,channel)
  ... cleanup ...
  FUN_00079868(B+8);                  // tail 到基类 stop（状态 switch）

FUN_000337c4(P):                      // Iface +0xa4
  if (P+0x330 != -1) close(P+0x330);  // AF_PPPOX socket
  (*(*(P+8)+0xc8))(P+8);              // -> FUN_00074850

FUN_00074850(S):
  if (state != 9) { log; return; }    // 不 serialize、不 close transport
  pendingSerialization = 1; FUN_000747e4(); FUN_00073784(queue, S, -1);
  // 0x736d8: 队列未满则同步调用 S vtable+0x34 = FUN_000788dc

FUN_000788dc(S) state==9:
  ... status ...
  (*(*S+0x44))(S, S+0xa4);            // -> 0x7a2c0 -> transport close -> ppp_release
  setter(S, 0);
  if (S+0x1f8 == 1) (*(*S+4))(S);     // destroy 析构
```

> 结论：**ppp_release 只在 stop → state 9 → `FUN_000337c4`/`FUN_00074850` → serialize →
> `FUN_0007a2c0` → `FUN_0006cb7c` 这条同步链上产生**。任何一步未走通（state 在 close 时非 9、
> stop 未被调用、transport 指针/owner 为空、fd 字段已为 -1），unit fd 就不会 close，ppp_release
> 不会发生。

### 2.6 #17 拆除窗口重建（已建立 client，Boot #16/#17）

窗口事件（`td_trace.txt`/`td_event_sequence.txt`，单调秒）：

```text
723.816952 [001] ppp_ioctl PPPIOCSNPMODE(0x4008744b) file=0xffffff8003211840 ret=0
723.817043 [001] net_dev_xmit dev=eth1 len=47 (ppp-1256)      <- LCP TermReq
723.827408 [000] ppp_ioctl PPPIOCGFLAGS(0x8004745a) ret=0
723.827425 [000] ppp_ioctl PPPIOCSFLAGS(0x40047459) ret=0
723.827549 [000] net_dev_xmit dev=eth1 len=20 (ppp-1256)      <- PPPoE PADT
723.827575 [000] pppoe_release
723.827579 [000] ppp_unregister_channel chan=0xffffff801d747300
723.827583 [000] ppp_disconnect_channel
724.47        trace 采样；无 ppp_release / 无 unregister_netdevice_queue(dev_unreg)
```

**47 B 帧的高置信度解释（证明 destroy 分支；未逐字节抓包，见 §7.7）**：
Ethernet 14 + PPPoE 6 + PPP proto 2 + LCP header 4 + reason “administrator request” 21 = **47**。
“administrator request” 恰是 `FUN_00076788` 在 state 6..8 分支传入 `FUN_0007a3c4` 的原因串；
state 非 6..8 时该函数直接走 stop、不发 TermReq；state==0 时 `FUN_00076854` 直接析构、也不发。
因此 **#17 的 destroy 命中 state 6..8，state-0 短路假设被证伪**，且 state 在当时非零。

**20 B 帧**：14+6 = PPPoE PADT，紧接 `pppoe_release` 前 26 µs。无论该 PADT 由守护进程还是会话
层的 notifier 辅助发出，`pppoe_release` 是 file release，只能由用户态 `close(fd)` 触发 ⇒ **AF_PPPOX
socket 是守护进程自己关闭的**，不是内核对 notifier 的被动清理（后者不会产生 pppoe_release）。

**无 ppp_release 的含义**：unit fd（`file=0xffffff8003211840`）从未 close，`FUN_0006cb7c`
未执行。若 723.827575 的 close 是在 state==9 下经由 stop 的 `+0xa4` 进入，则 `FUN_00074850`
应同步 serialize 并在微秒级产生 ppp_release；窗口内（至 +0.65 s）没有。因此可推断：
**close AF_PPPOX 发生于 FSM 尚未到达 state 9 之时**（`FUN_00074850` 走 state != 9 的日志返回），
之后的 stop/serialize 链在窗口内没有补上。守护进程随后 R 态（utime 21 / stime 284）忙轮询。

**100 ms timer**：`FUN_00076788` 在 723.817 武装的 timer 应于 ~723.917 触发；若触发时 state
仍为 6..8，则 `0x788b8` 会调用 stop → removeSocket → state 9 → serialize → ppp_release。
窗口内未见 ppp_release，说明该 timer 路径未走通（未触发/被取消/触发时 state 已变 0 或 9/
transport 指针或 owner 为空/注册 fd 与字段不一致）。**这是本波未能进一步闭环的唯一内部环节**，
见 §7 开放问题与 Boot #19 的 fd 级 kprobe 方案。

### 2.7 Q1(a) 答复

- 状态语义、0/非零的成因见 §2.1–2.3：0 仅来自构造、serialize state9 完成（正常退役末尾）
  与 modem 端口复位；建立中的 transport 依次处于 2→1→4→5→6→7→8。
- 已建立 transport 在移除/设备移除时处于 **state 8（connected）**（或 7），在 destroy 路径上
  与 6 同属 `FUN_00076788` 的 6..8 分支；**不是 state 0**。
- 官方配对与本方在该状态与 destroy 分支上并无差别（同一用户态二进制、同一状态机）。
  #17 的差异不在 destroy 的选择，而在 destroy 之后的 stop/serialize 退役链未完成。
- `cmdDevRemove`（IfaceAMap 0x10007）不是 #17 的触发路径：窗口内无 DELLINK，net daemon
  不可能据此发送设备移除消息；#17 的触发是配置移除/管理终止路径（“administrator request”）。

---

## 3. Q1(b) — 厂商内核差异与守护进程状态/触发顺序

### 3.1 守护进程实际消费的内核输入（决定性负面证据）

| 内核输入 | 守护进程使用方式 | 是否可影响 FSM |
|---|---|---|
| PPPIOCSNPMODE 返回值 | 5 个调用函数、共 8 处调用全部丢弃（`0x7a304` ×4、`0x89724`、`0x8a5f8`、`0x89130`、`0x892c8`） | **否** |
| PPPIOCGNPMODE（回读） | 全二进制 0 次调用（0xc008744c 无匹配） | **否** |
| PPPIOCSFLAGS 返回值 | 丢弃；GFLAGS 仅用于读改写（`FUN_0006c0bc` 只被传输封装 0x6c1c8/0x6c1e8/0x6c258/0x6c968 等调用） | **否** |
| 读侧 fd EOF/HUP/wakeup 语义 | 逐分支与厂商一致（前波字段级对照；本波复核 `ppp_poll/ppp_read` 条件） | 语义一致 |
| netdev 事件（net daemon → ppp daemon 消息） | IfaceAMap `cmdDevAdd(0x10008)/cmdDevSet(0x10009)/cmdNotify(0xfe000b)/cmdDevRemove(0x10007)`；`cmdDevAdd` 成功后调用 `FUN_00078674`“PPP restart”，`cmdDevRemove` 直接 `FUN_00076854`“PPP destroy” | **可能**（仅时序） |

`FUN_0007f1a8`（cmdDevAdd）与 `FUN_0007f648`（cmdDevSet/Remove）的 REA 显示：设备消息确实能触发
PPP restart/destroy，是本方内核唯一还能“改变守护进程触发顺序”的通道；但其触发时刻只由 netdev
注册/注销与 net daemon 调度决定，且 #17 窗口内没有发生 DELLINK。

### 3.2 五个官方差异逐项评估

| 差异 | 厂商 5.6.3 行为 | #139 行为 | 对 #17/#15 窗口 |
|---|---|---|---|
| NP_BRIDGE/NUM_NP | `0x31→NP 6`，NUM_NP=7（`FUN_001004cc`；GPL hunk） | NUM_NP=6，`0x31→-EINVAL`（`ppp_generic.c` 316–335） | **FSM 不可见**（返回丢弃、无回读）；仅官方数据面/网桥语义 |
| 懒 netdev 注册 | SNPMODE 成功且 `reg_state==UNINITIALIZED` 时 `register_netdev`，否则 `netif_wake_queue`（`FUN_00103650`；GPL hunk） | `PPPIOCNEWUNIT` 内 `register_netdevice`（line 1256） | 注册时刻差 ~0.65 ms（#11 实测 NEWUNIT 491.586851 → 首个 SNPMODE 491.5875），而发现/attach 阶段 ~126 ms（ATTCHAN 491.7134）；**未被证明能改变 teardown** |
| 延迟注销 | `ppp_release`→`dev_close`+`queue_delayed_work(100)`+`unregister_netdevice_queue`（`FUN_00101b24`） | 同步 `unregister_netdevice`（line 416） | **不可及**：窗口内 ppp_release 未发生；只影响成功 close 之后的窗口 |
| SC_CHANGE_MSS/SC_MASK | SC_MASK 0x0fe00fff（含 0x800000），`change_mss`（`FUN_00102230`） | SC_MASK 0x0f600fff（静默丢弃） | **FSM 不可见**（只写不读） |
| npmode 初值 | `NPMODE_DROP` | `NPMODE_PASS`（line 1290） | 仅数据面初值 |
| pppoe_device_event | 位图 0x504（无 CHANGEMTU） | #139 已由 P0-1 对齐（`#if 0`） | **已对齐**；#139 不再在 MTU 变化时 flush |

### 3.3 懒注册是否改变了 daemon 侧状态/触发顺序？

- 设备消息（cmdDevAdd 等）来自 net daemon，其触发源是 netdev 注册/注销。懒注册把 ppp0 的出现
  从 NEWUNIT（serialize state 2 的 createIface 内）移动到首个 SNPMODE（state 1 之后、state 4
  connect 之前）。#11 实测两者相隔 **0.65 ms**，两者都发生在 126 ms 的发现/attach 阶段之前。
- 若 net daemon 的消息延迟（毫秒级）大于 0.65 ms，则两种实现的 cmdDevAdd 都会落在同一 FSM 区间
  （发现前的 state 1/4 等待期），差异被吸收；若消息极快，则可能在 state 1 与 state 2 之间分别到达，
  但**没有任何证据**表明这会把 transport 置入不同的非零状态或改变 destroy 分支（#17 已证明 destroy
  发生在 state 6..8）。
- 官方二进制在 SNPMODE 分支里 `register_netdev` 的行为（`FUN_00103650`）是本方唯一尚未实现的
  “官方时序语义”；它仍应实施（R-01/S-1），但 REA 无法证明它是本楔死的修复。

### 3.4 延迟注销是否影响本窗口？

**否。** `ppp_release` 在 #17 与 #15/T3 均未发生（unit fd 未 close；ppp0/ppp1 残留可证）。
延迟注销只在 unit fd close 后生效，属于“退役链走通之后”的排序问题；对本楔死无作用，只可能影响
后续窗口（例如成功 stop 后避免同步 DELLINK → cmdDevRemove 在 teardown 中途重入）。

### 3.5 Q1(b) 答复

官方配对与本方在 **状态机输入层面** 没有可实现的内核语义差异：SNPMODE/GFLAGS 结果被忽略且无回读，
EOF/poll/wakeup 逐字段一致，CHANGEMTU 已对齐，延迟注销不可及。唯一剩余的是 netdev 消息时序
（懒注册，<1 ms 量级），未被证明能改变 FSM 与退役链。因此 **“官方看到了什么而我们没有”在本窗口内
无法归因于任何可实现的内核 delta**；差异位于官方守护进程自身的会话层 close 与 FSM stop 的事件
顺序/对象生命周期，内核只提供（两边相同的）fd 就绪与设备事件。

---

## 4. Q1(c) — T3 失败建立楔死路径

T3（错误口令）在本方 #139 上的过程（`t3_peer_log.txt`）：

1. 完整 PPPoE 建立：PADI/PADO/PADR/PADS → `PPPIOCNEWUNIT` → SNPMODE ×4（第 3 个 0x31 = -EINVAL）
   → GFLAGS/SFLAGS → connect → ATTCHAN/CONNECT → LCP 双向 ConfReq/Ack；
2. 状态推进：connect 成功时 `FUN_0007aab8` 先调 `FUN_00073474`（4→5）再 attach（state==4 判定用
   调用前的快照）；linkUp 5→6；PAP AuthReq 发出；**authUp 6→7 未发生**；
3. 对端 `PAP AuthNak "Login incorrect"`；本方发 `LCP TermReq "failed to authenticate ourselves to
   peer"`，对端 TermAck + PADT，Session 1 closed；
4. 内核可见终态：`ppp1`（失败单元）仍在 `/sys/class/net`，operstate=down、计数 0；
   `/proc/net/pppoe` 只剩好会话 `00000400`（失败会话 socket 已消失）；无 ppp_release；
   daemon R 自旋（pid 1665：utime 1508 / stime 27259，~95% sys）。

T3 与 #17 的内核签名完全同型：**session socket 已释放、unit fd 未 close、daemon 忙轮询**。
失败点在 LCP/auth 终止后的退役链。T3 的终止由 auth 失败路径发起（LCP TermReq 的原因是
“failed to authenticate ourselves to peer”，并非 #17 的 “administrator request”），state 为 6；
无论终止入口是 auth 失败还是配置 destroy，最终都必须经由 stop → state 9 → serialize 才能
close unit fd，而该链同样未完成。第 3 个 SNPMODE 的 -EINVAL 发生在 setup 早期，被守护进程
忽略（§3.1），不构成 T3 的直接成因。

证据：`rea_evidence_lifecycle/06_window_t3.txt`、`05_window17.txt`。

---

## 5. Q2 — 候选修复映射与预测

### 5.1 T2（NP 模式对齐：NP_BRIDGE、NUM_NP+1、懒注册、SC_CHANGE_MSS、npmode DROP）

- **ioctl 结果变化**：设置阶段第 3 个 SNPMODE（0x31）由 -EINVAL → 0；若 daemon 在某处回读 NP
  模式也会看到 NP_BRIDGE。但 REA 证明 5 个调用函数（8 处调用）全部丢弃返回值、且全二进制无 GNPMODE ⇒
  **对 FSM 无直接作用**。
- **netdev 事件时序**：首个 SNPMODE 时懒注册，ppp0 出现时刻从 NEWUNIT 后移到 SNPMODE
  （#11 实测差 0.65 ms；仍在 126 ms 发现窗口之前）。可能改变 net daemon 设备消息到达 FSM 的
  区间，但无证据表明会改变 destroy/stop 的路径。
- **对 #17 窗口的预测**：窗口内只有 1 个 SNPMODE（ret=0，非 0x31）、GFLAGS/SFLAGS、PADT、close；
  无 0x31 SNPMODE、无 netdev 事件。T2b/c/d 改变不了 daemon 读取的任何量；T2a 只改 setup 时序。
  **预测：不会改变 #17 的 teardown 链**。必须用 Boot #19 实测（T2a 是唯一判别变量）。

### 5.2 T1（ppp_release 延迟注销）

窗口内 `ppp_release` 从未运行 ⇒ **T1 对 #17/#15 无作用**；它只可能在“unit fd 成功 close”的
后续窗口改变 DELLINK 的到达时机（避免与 cmdDevRemove 的同步重入）。

### 5.3 廉价替代（让 0x31 返回 0 而不实现 NP_BRIDGE 结构）

**拒绝**：
1. 返回值被丢弃且无回读（P6），daemon 行为完全不变；
2. 非官方语义（厂商不仅有映射，还有 NP_BRIDGE 的 npmode/ethertype/转发行为），违反 R-01/R-03；
3. 不解决任何已知窗口条件。

---

## 6. Q3 — 修复判定

### 6.1 判定：parity boundary（known divergence）

**边界陈述（严格）**：在“只允许 RouterOS 官方内核语义”的约束下，本方 6.18.60 内核无法使官方
7.26beta7 ppp 守护进程在下列两种情形下完成其 fd 退役：
(a) 建立失败（PAP Nak 后的 LCP 终止）；(b) 已建立 client 的配置移除。
守护进程的退役是纯用户态契约（`ThinRunner::removeSocket` 与 `/dev/ppp` fd close 只能由 daemon
自己的 stop/serialize 链触发）。内核提供给 daemon 的所有可实现官方输入均已排除为成因：
SNPMODE/GFLAGS 结果被丢弃、无 NP 回读；EOF/poll/wakeup 与厂商一致；CHANGEMTU flush 已对齐；
延迟注销在没有 ppp_release 时不生效；懒注册的时序位移 <1 ms 且未被证明改变 teardown。
因此，任何“内核修复”若想强制该链，只能伪造 daemon 内部事件（例如在指定 FSM 点制造
DELLINK/cmdDevRemove，或直接替 daemon 调 stop），这属于非官方事件，违反 R-01/R-03 与
PON R1/R4。结论：**记录为已知偏差，不以伪修复收口**。

### 6.2 官方对齐变更集（R-01/S-1 义务；不作为本楔死修复声明）

按风险从低到高（每项独立 patch、独立回退；详见证据 09）：

1. **T2a（低）** 懒注册 + release reg_state 守卫：`ppp_create_interface` 移除 `register_netdevice`；
   `PPPIOCSNPMODE` 成功分支 `reg_state==UNINITIALIZED → register_netdev`（含 `ppp_unit_count`
   与错误传播），否则 `netif_wake_queue`；`ppp_release` 仅在 `NETREG_REGISTERED` 时 unregister。
   厂商证据：`FUN_00103650`/GPL hunk、`FUN_00101b24` 的 reg_state 检查。
2. **T2c（低）** SC_CHANGE_MSS / SC_MASK 0x0fe00fff：`ppp-ioctl.h` + `change_mss`（厂商 `FUN_00102230`）。
3. **T2d（低）** npmode 初值 DROP（line 1290 单行）。
4. **T2b（中高）** NP_BRIDGE=6 / NUM_NP=7 / 0x31 映射 / ETH_P_802_3。改变 `struct ppp` 布局，
   必须全量重建 ppp 相关模块（含 pppoefp）并审计偏移。
5. **T1（中，后续窗口）** `ppp_release` 延迟注销（`dev_close` + `queue_delayed_work` 100 +
   `unregister_netdevice_queue`）；在退役链走通后才可能生效。

**Boot #19 判别实验**（下一板上波次；本波不执行、不上板）：

- 唯一内核变量：T2a（#140）。其余 T2/T1 不变。
- 预置证据（Linux 侧只读）：ppp 系 kprobe（`ppp_unregister_channel`、`ppp_disconnect_channel`、
  `ppp_ioctl(+ret)`、`ppp_release`、`pppoe_release`、`register_netdevice`、
  `unregister_netdevice_queue`）；**新增 fd 级 kprobe**：`ksys_read fd=%x0`、`close_fd fd=%x0`、
  `do_sys_poll nfds=%x1`，以 `common_pid == ppp pid` 过滤（#139 配置无 FTRACE_SYSCALLS/UPROBES，
  不能用 raw_syscalls/uprobes；System.map 中符号存在）；`/proc/<pid>/fd`+readlink 快照
  （remove 前、+0.3 s、+1 s、+3 s）；net_dev_change_mtu（若存在）/`dev_set_mtu`/`pppoe_flush_dev`
  kprobe 证无 MTU flush；对端 pppd debug 日志。
- 用例 A：T3 负向（错误口令）→ PASS 判据：provider 持续响应（print/export 不超时）、daemon 不 R
  自旋、失败单元 netdev 消失、观察到该单元 fd 的 ppp_release。
- 用例 B：已建立 client 移除（10.70.0.x，双向 5/5）→ PASS 判据：CLI/export 正常、无 R 自旋、
  `/proc/net/pppoe` 空、观察到 ppp_release、无残留 ppp netdev。
- 用例 C：fd 退役证据：kprobe 显示 ppp 进程 close(unit fd) 与 close(channel fd)，/proc fd 表移除，
  ppp_release 后 `unregister_netdevice_queue` 发生。
- 判定规则：A/B/C 全 PASS ⇒ T2a 升级为官方对齐修复（S-1 证据 + Boot #19 证据）；仍失败且
  fd 轨迹显示 unit fd 从未 close ⇒ 维持 parity boundary，按 §6.3 记录并收口。

### 6.3 已知偏差条目（若 Boot #19 证实边界）

```text
ID: XG040G-PPP-LIFECYCLE-001
Scope: RouterOS 7.26beta7 /nova/bin/ppp (sha256 5f88a4c8…) + 6.18.60 #139/#140，
       仅官方语义内核改动。
Symptom: 建立失败（PAP Nak）与已建立 client 移除后，daemon R 态忙轮询；unit fd 未 close
       （无 ppp_release）；pppN netdev 残留；provider CLI 楔死。
Proven: destroy 为 state 6..8 TermReq（47 B "administrator request"）；session socket 已释放；
       无 ppp_release；daemon 内核输入只写/不回读；EOF/poll 与厂商一致；P0-1 已对齐；
       T1 在无 ppp_release 时不可能生效。
Open: stop→serialize 链未完成的 daemon 内部原因（需 fd 级 kprobe/诊断配置）。
Constraint: 内核侧强制退役 = 伪造 daemon 内部事件/非官方 DELLINK（R-01/R-03、PON R1/R4 禁止）；
       改 daemon = PON R1/R4 禁止。
Re-eval: T2a Boot #19 结果；daemon 事件循环回调顺序的新 REA；任何改变 close(AF_PPPOX) 与 FSM stop
       先后关系的官方内核行为。
```

---

## 7. 风险与开放问题（诚实登记）

1. **退役链缺失的内部原因未直接观测**：#15–#18 无用户态 tracing；`FUN_00074850` 在 close 时
   state != 9 是从“无 ppp_release + 同步 serialize 设计”推断（P5），非直接 trace。
2. **unit vs channel fd 未分离**：#17 证据无 `/proc/<pid>/fd` 列表；自旋 fd 只能是 /dev/ppp
   unit/channel（AF_PPPOX socket 未发现注册点），但未 fd 级证实。Boot #19 的 kprobe 方案补足。
3. **100 ms timer 的 +100 ms 行为未捕获**：timer 是否触发、触发时 state 是否被未观测路径改为
   0/9、transport 指针/owner 是否为空、fd 字段与实际注册是否一致，均未闭环。
4. **#17 窗口单个 SNPMODE（ret=0）来源未定**：不可能是 `FUN_0007a304` 的 4 连发（数量不符），
   也不可能是 0x31（本内核 -EINVAL）；候选是 NCP 关闭路径或未反编译的 vtable-only 调用者。
5. **T2a 未验证**：懒注册的时序位移仅 0.65 ms，可能被 net daemon 消息延迟吸收；本波预测其不改变
   teardown，但需 Boot #19 实测才能升级/证伪。
6. **T3 的 pid 1665 可能是 loader 重启后的实例**：好会话 daemon 的状态未知；但 ppp1 残留、
   session 消失、无 ppp_release、R 自旋为内核可见事实，不依赖该 pid 细节。
7. **47 B = TermReq 的解释基于长度与原因串长度**（14+6+2+4+21），未逐字节抓包；置信度高但非
   payload 级证据。20 B = PADT 同理。
8. **NCP 位图语义**（S+0x264/0x268）由反汇编重建；state 8 与 7 的区分不影响结论（同属 6..8）。
9. **#139 无 FTRACE_SYSCALLS/UPROBES/PERF_EVENTS**：Boot #19 的 fd 级观测需用 kprobe on
   `ksys_read`/`close_fd`/`do_sys_poll`；若不足，需单独授权的诊断配置（平台改动）。
10. **本波未做任何板级/构建/源码/git 操作**，所有结论来自只读证据与服务器端 REA。

---

## 8. 自检（self-check）

### 8.1 规则合规

- [x] **未上板**：无板卡 CLI/串口/继电器/网络操作；只读 `$S/board14_wp12h/` 证据与 `/proc` 快照。
- [x] **未改源码/未构建/未 git**：只读 `$K`、`$W`、板级证据；未触碰 staging 其他波次目录。
- [x] **R-07**：全部 ARM32 反汇编、readelf、objdump 在 ax3lab 服务器端；ssh 均带 `-F`。
- [x] **R-01/R-10**：每条结论给出函数地址/源码行/证据文件/哈希；未观测项标“推断/待证”。
- [x] **PON R1/R4**：未修改官方 `/nova/bin/ppp`、库、console 数据库、5.6.3 的 295 模块；
      修复规格只动内核/构建，且本波不落任何改动。
- [x] **PON R10**：证据不含凭据；未读写任何口令/私钥。
- [x] **S-1**：官方对齐项均附厂商二进制/GPL patch 证据、影响面、回退与验证；未把未观测候选
      写成已证实。
- [x] **S-2**：交付物中文；无子 agent 派发（本 wave 为执行 agent 自身）。

### 8.2 结论-证据对照（抽样）

| 结论 | 证据 |
|---|---|
| 状态枚举/名称/设置点 | 证据 01/02；`0x9f488` 名表；`FUN_000752d4` |
| stop 族与 transport-stopping stop | 证据 03；vtable `0x9f530/0x991f0/0x99620/0x9bc34/0x980f0/0x9ee68`；thunk `0x79990/0x1b3b8` |
| destroy 6..8 分支 / state-0 短路 | 证据 04/05；47 B TermReq；`FUN_00076854/0x76788` |
| 退役链到 ppp_release | 证据 04；`0x7b050/0x79868/0x74850/0x788dc/0x7a2c0/0x6cb7c` |
| #17 无 ppp_release/DELLINK、R 自旋 | 证据 05；`td_trace.txt`、`g3_result.json`、`td_proc_after.txt` |
| T3 同签名 | 证据 06；`wedge_summary_corrected.json`、`sys_class_net.txt`、`proc_net_pppoe.txt` |
| SNPMODE 返回丢弃/无 NP 回读 | 证据 07 |
| 厂商 NP_BRIDGE/懒注册/延迟注销/0x504 | 证据 08 |
| 修复判定与 Boot #19 | 证据 09 |

### 8.3 未完成/待证

- stop→serialize 未完成的 daemon 内部原因（开放问题 1–3）。
- T2a 的实测效果（Boot #19）。
- unit/channel fd 级分离与 100 ms timer 的 +100 ms 状态（Boot #19 kprobe）。

---

## 9. 证据索引与哈希

证据目录：`$S/ppp/rea_evidence_lifecycle/`（10 个文件）：

| 文件 | 内容 |
|---|---|
| `01_state_enum.txt` | 状态名表、字符串、setter/字段访问点 |
| `02_state_transitions.txt` | 全部转移点指令级、setter/dispatch |
| `03_vtable_families.txt` | 8 张 vtable 像、thunk、stop 族语义 |
| `04_destroy_chain.txt` | destroy→terminate→stop→serialize→transport close 全链 |
| `05_window17.txt` | #17 窗口 trace、47 B/20 B 帧、无 ppp_release、spin 统计 |
| `06_window_t3.txt` | T3 peer log、ppp1 残留、session 表、spin 统计 |
| `07_daemon_inputs.txt` | SNPMODE 调用点/返回丢弃、无 GNPMODE、GFLAGS 只写 |
| `08_vendor_deltas_and_139.txt` | 厂商 proto 映射/懒注册/notifier/延迟注销；#139 源码状态与配置约束 |
| `09_fix_decision_and_validation.txt` | 判定、官方对齐 change set、Boot #19 方案、偏差条目 |
| `10_addressing_and_hashes.txt` | 地址约定、语料路径、二进制/证据/文档 SHA-256 |

哈希与自校验：`$S/ppp/SHA256SUMS.wp12i` 覆盖本文与证据目录全部文件（除自身）；生成后在服务器
`cd $S/ppp && sha256sum -c SHA256SUMS.wp12i` 自校验。

---

*本文只描述分析结论与判定；未对任何源码、镜像、板卡或 git 仓库做修改。*
