# wp12h — PPPoE 拆除 R 态自旋根因 REA 与 slhc 归因

- 日期：2026-12-01（服务器本地 CST）
- 角色：teardown-REA wave（**未上板、未改源码、未构建、未 git**；只读板级证据与语料）
- 输入证据：`$S/board13_wp12g/30_pppoe/`、`$S/board12_wp12f/30_pppoe/`、`$S/evidence/initrd-wp12g-manifest.json`
- 语料：官方 `/nova/bndl/ppp/nova/bin/ppp`（sha256 `5f88a4c8…`）、`/lib/libumsg.so`（`e8182610…`）、
  厂商 5.6.3 `ppp_generic.ko`（`970e0d34…`）/`pppoe.ko`（`cd397544…`）/`pppox.ko`（`a101e505…`）、
  我方 `#139` 构建 `ppp_generic.ko`（`f3d54a6b…`）/`pppox.ko`（`5a899764…`）/`pppoe.ko`（`8fc1794d…`）/`slhc.ko`（`fd1f58c0…`）
- 地址约定：`/nova/bin/ppp` 的 REA 地址 == ELF vaddr；`libumsg.so` 的语料地址 = ELF vaddr **+0x10000**；
  厂商 `ppp_generic.ko` 语料地址 = 符号地址 **+0x1003d0**；厂商 `pppoe.ko` 语料地址 = 符号地址 **+0x100348**。
- 本波交付：本文；`$S/ppp/rea_evidence_teardown/`（10 个证据文件）；`$S/ppp/SHA256SUMS.wp12h_teardown`（自校验）。

---

## 0. 结论速览（verdict）

**一句话裁定：拆除自旋不是内核“少发了一个 wakeup”，而是官方守护进程的 socket 退役契约
没有被满足。** 守护进程的 `/dev/ppp` unit/channel fd 只有通过 transport 的 stop/close
（`FUN_0006c7e4` / `FUN_0006cb7c` → `nv::ThinRunner::removeSocket`）才会从事件循环退役；
transport 自身析构只做 `free()`。拆除路径中若对象在 **state==0** 被销毁（`FUN_00076854`
的短路）或在 **state==9** 时收到 hungup（`FUN_00073414` 的早退），stop 就被绕过，两个 fd
留在 runner 中；channel 拆除后它们永久就绪（unit: `n_channels==0 && !SC_LOOP_TRAFFIC` →
`EPOLLIN|EPOLLRDNORM`/EOF；channel: `pf->dead` → `EPOLLHUP`），`step()` 每次 `poll`
立即返回并重入读回调，形成 R 态满核忙轮询，ppp provider 不再服务 RouterOS CLI。

与厂商 5.6.3 对比：**通道死亡、unit EOF、wakeup、poll/read 语义逐字段一致，不存在缺失事件**；
6.18 的差异在 ppp netdev 的生命周期与事件排序——6.18 在 `PPPIOCNEWUNIT` 即注册 netdev，
且在 unit fd close 时**同步** `unregister_netdevice` 发出 DELLINK；厂商在首次
`PPPIOCSNPMODE` 懒注册，并在 release 时把 netdev 注销**入队延迟**（`unregister_netdevice_queue`
+ 100 tick 级 delayed work）。ppp 守护进程的 `IfaceAMap::cmdDevRemove(0x10007)` 会直接调用
`FUN_00076854("PPP destroy")`，因此 DELLINK 的到达时刻决定它在哪个 FSM 状态下销毁会话对象：
我们的同步/提前 DELLINK 打开了 state==0 析构短路与 stop 前/后注册竞态的窗口，厂商的延迟注销关闭了它。

| 问题 | 裁定 | 关键证据 |
|---|---|---|
| 拆除时守护进程做什么 | 配置移除/设备移除都走 `FUN_00076854`；state!=0 → `FUN_00076788`（发送 LCP TermReq "administrator request" 或直接 stop），state==0 → 直接删除析构 | 证据 01/04 |
| fd/ioctl 关闭序列 | close=`FUN_0006cb7c`（先 stop 再 close unit fd+channel fd）；stop=`FUN_0006c7e4`（owner 门 + removeSocket×2，不 close）；会话 socket `+0x330` 由 `FUN_000337c4` close（未注册 runner） | 证据 02 |
| 事件循环退役条件 | 只能显式 `removeSocket(fd)`；`step()` 对任何 revents/EOF/POLLNVAL 都不删除 fd；map 按 fd 精确匹配，未命中返回 0 | 证据 03 |
| 自旋判别（Q3） | 采样为 R 态、单线程、wchan=0、syscall=running、stime≫utime；trace 显示 channel 已 unregister、unit fd 仍被 ioctl 且未关闭；退役未发生是判别核心（unit 与 channel 都在 runner 中，均永久就绪） | 证据 06/07 |
| 内核差异 | 不是 wakeup 缺失；是 netdev 注册时机（NEWUNIT vs SNPMODE）与注销排序（同步 vs 入队延迟） | 证据 05 |
| slhc 告警 | 被拒的是厂商 5.6.3 `slhc.ko`（section 0x300 / vermagic 5.6.3）；6.18.60 副本为 0x4c0/6.18.60；内核 section-size 检查先于 vermagic，故出现该文本；Live 是后来手工 insmod 正确副本的结果 | 证据 08/09 |

**根因边界（诚实声明）**：本波已地址级证明自旋环与退役条件，并证明内核通道 wakeup 与厂商一致；
“DELLINK 在板级拆除窗口的具体到达时刻 / 当时 FSM 状态”**尚未被 trace 直接观测**（P0-3 探针未覆盖
netdev/close 路径）。因此 H-TD1（netdev 注销排序）是本波最强候选，必须在下一板卡用 §5.5 的插桩
闭环后才可宣称“已证实”。在闭环前，不应把 H-TD1 写成板上观测事实。

---

## 1. 方法与语料（R-07 / R-10）

| 项 | 值 |
|---|---|
| 服务器 | `ax3lab`；一律 `ssh -F C:/Users/hwb/.ssh/config ax3lab` |
| 反汇编/REA | 服务器端 objdump/readelf + 既有 REA 语料；vtable-only 函数用服务器端 objdump 指令级复核 |
| 用户态语料 | `$W/pseudocode_user/bndl__ppp__nova__bin__ppp/functions`（2914）；`$W/pseudocode_user/lib__libumsg.so/functions`（3070） |
| 厂商模块语料 | `$W/pseudocode/bndl__ppp__lib__modules__5.6.3__kernel__drivers__net__ppp__{ppp_generic,pppoe,pppox}/functions` |
| 我方源码 | `$K/drivers/net/ppp/{ppp_generic,pppoe,pppox}.c`（#139 状态，只读） |
| 内核源码 | `ros-kernel/linux-6.18.60-realdev`（`kernel/module/main.c` 等） |
| 板级证据 | `$S/board13_wp12g/`、`$S/board12_wp12f/`（只读） |
| 语料缺口 | `0x6c7e4/0x6cb7c/0x6c9c4/0x7aab8` 等 vtable-only 方法不在默认语料；本波用 objdump 指令级复核，与前波证据 12 一致 |

---

## 2. Q1 — 官方 ppp 守护进程的拆除契约

### 2.1 移除触发路径（配置移除与设备移除）

两条独立入口最终都收敛到 `FUN_00076854("PPP destroy")`：

1. **配置对象移除**（CLI `/interface pppoe-client remove` 所在路径）：
   RouterOS 消息/配置框架 → `nv::Handler::cmdRemoveObj` / `nv::ASecMap::cmdRemoveObj`
   （libumsg.so `0x348dc`/`0x52228`；语料 `0x448dc`/`0x62228`）。`ASecMap::cmdRemoveObj`
   在完成校验/钩子后，对 SecObject 依次调用虚函数 `+0x14`（清理）与 `+0x4`（删除析构），
   **同步销毁对象**，不存在异步延迟。
2. **设备移除**（net daemon 转发的 0x10007 消息）：ppp 守护进程 `IfaceAMap::cmdDevRemove`
   （`FUN_0007f648`，字符串 "IfaceAMap::cmdDevRemove"）→ `FUN_000768ac(entry+0x10)` →
   `FUN_00076854(iface)`。

`FUN_00076854` 的精确逻辑（证据 01）：

```c
void FUN_00076854(int *fsm) {           /* 字符串 "PPP destroy" */
  FUN_0007d11c(fsm, "PPP destroy");
  fsm[0x7e] /*+0x1f8*/ = 1;
  if (fsm[0x98] /*+0x260 state*/ == 0) {
      FUN_0002e7b8(fsm + 0x77);         /* 取消延迟/重连定时器 */
      (**(code **)(*fsm + 4))(fsm);     /* FSM deleting-destructor -> 会话析构 */
      return;
  }
  FUN_00076788(fsm);                    /* 终止：administrator request / shutdown */
}
```

### 2.2 fd / ioctl 关闭序列

transport 对象（0x1c 字节，vptr `0x9ee68`，由 `FUN_0006dd40` 构造）字段：
`+0x04` AF_PPPOX 会话 socket、`+0x08` `/dev/ppp` channel fd、`+0x0c` `/dev/ppp` unit fd、
`+0x10` unit 号、`+0x14` MTU、`+0x18` owner（注册门）。

- **close（结束会话时同时回收两个 /dev/ppp fd）**：`FUN_0006cb7c`：
  1) 调 transport vtable `+0x1c` = stop；2) `close(+0xc)`（unit）；3) `close(+0x8)`（channel）；置 -1。
- **stop（只从事件循环摘除，不 close）**：`FUN_0006c7e4`（指令级，证据 02）：
  `owner==0` 直接返回；清 owner；`removeSocket(unit fd +0xc)`；`removeSocket(channel fd +8)`。
- **会话 socket**：AF_PPPOX fd 存于会话对象 `+0x330`（`FUN_00033880` 创建/`connect`）；
  结束时 `FUN_000337c4` 仅 `close(+0x330)`，**没有** `removeSocket`（该 fd 未登记到 runner）。
- **discovery AF_PACKET socket**：`FUN_0002f1f4` 创建并 `addSocket(fd, events=1, cb=FUN_0002ab94)`；
  `FUN_0002e614` 停止时先 `FUN_0001b3c0()`（removeSocket）再引用计数 close。

### 2.3 事件循环的退役条件（精确）

来自 `libumsg.so`（`e8182610…`）反编译（证据 03）：

- `addSocket(fd, events, cb)`：以 **fd 为 map 键**；同 fd 重复登记会打印
  `WARNING: could not add socket fd=… becouse of dup` 并拒绝覆盖。登记成功后追加
  `pollfd{fd, events}` 与回调数组项。
- `removeSocket(fd, out)`：按 fd 在 map 中精确查找；找到才删除 pollfd/回调/map 节点并返回 1；
  未找到返回 0，**不做任何移除**。
- `step()`：`poll(fds)` → 对每个 `revents!=0` 的 fd 清 revents 并调用回调；
  **不检查 `POLLHUP/POLLERR/POLLNVAL`，不因读到 EOF 而删除 fd**。

因此“daemon 如何移除一个已注册 socket”的唯一条件是：**某条代码路径显式调用
`nv::ThinRunner::removeSocket(fd)`，且该 fd 仍在 map 中**。对 PPP transport 而言，
调用点只有 `FUN_0006c7e4`（stop）与 `FUN_0006cb7c`（close，内部先 stop）。

### 2.4 状态门与两条“绕过 stop”的短路

- `FUN_00073414`（hungup notifier，FSM vtable `+0x64`）：记录原因后
  `if (fsm[0x98] == 9) return;`，否则 `vtable+0xb4` → `0x79990`（`sub r0,#8`）→ `FUN_0007b050`。
  **state==9 时 hungup 不会触发 stop。**
- `FUN_0007b050`（stop）：LCP close、五个子设备 finished、**transport vtable+0x1c = stop**、
  清理，然后状态机：1/4/5/6/7/8 → state 9；2 → state 3；9 → 返回。只要它被调用且
  `+0x318` 非空，就会进入 transport stop；stop 内部还有 owner(`+0x18`) 门（§2.2）——
  owner==0 时即使进入 stop 也不会 `removeSocket`（这也是 §2.5 的一个次要触发面）。
- `FUN_00076854`（destroy）：**state==0 时直接走删除析构，不调用 stop/close。**
- `FUN_00076588`（会话析构）末尾对 `+0x318` transport 调用 vtable `+4`；
  `FUN_0006b56c` 只有 `free(param_1)`。**析构不会退役任何 socket。**
- `FUN_000788b8`（100ms 强制定时器）：`state==0` 时进入 `0x7882c` 的重连/重启调度，
  **不调用 stop**；只有 state!=0 才 `vtable+0xb4` → stop。

### 2.5 自旋链（精确条件）

```text
拆除/失败事件
  └─ FUN_00076854 / FUN_000768ac
       ├─ state==0 → 删除析构 → transport free()（fd 仍 open、仍在 runner）
       └─ state!=0 → FUN_00076788
             ├─ state∈6..8 → LCP TermReq("administrator request") + 100ms 定时器
             │      └─ 定时器触发时 state==0 → 重连调度（不 stop）
             └─ 其他 state → FUN_0007b050 → transport stop（owner 门非 0 时 removeSocket×2）

通道被内核拆除（ppp_unregister_channel + ppp_disconnect_channel）
  → unit fd: n_channels==0 且 SC_LOOP_TRAFFIC 清零 → POLLIN|POLLRDNORM（EOF）
  → channel fd: pf->dead=1 → POLLHUP
  → ThinRunner::step 每次 poll 立即返回
  → FUN_0006cbc8 read()==0/EBADF → FSM("hungup") → FUN_00075a24 → FUN_00073414
       ├─ state==9 → return（不再 stop）
       └─ 若 FSM/transport 已被 free，回调仍按旧指针运行（userspace 悬挂）
  → 无限忙轮询（R 态，stime≫utime），provider CLI 不再响应
```

> 结论：拆除契约的关键不是“内核再发一个事件”，而是**在对象被销毁之前，stop 必须被走到**。
> 只要出现“先销毁、后（或永不）stop”，自旋即被永久化。

---

## 3. Q2 — 我方内核拆除链与厂商 5.6.3 字段级差异

### 3.1 6.18 拆除链（源码行号；证据 05）

| 步骤 | 6.18.60 源码 | 行为 |
|---|---|---|
| 会话 socket close | `pppoe.c:597 pppoe_release` | `pppox_unbind_sock` → `ppp_unregister_channel`；`sk_state=PPPOX_DEAD`；删 session 表项；`sock_orphan/sock_put` |
| PADT 异步 unbind | `pppoe.c:488 pppoe_unbind_sock_work` | kworker 中 `pppox_unbind_sock` + `sock_put` |
| channel 解绑 | `pppox.c:53 pppox_unbind_sock` | 若 `BOUND|CONNECTED` → `ppp_unregister_channel(&po->chan)` |
| channel 注销 | `ppp_generic.c:3071 ppp_unregister_channel` | 清 `chan->ppp`/`pch->chan`；disconnect；`pch->file.dead=1`；`wake_up_interruptible(&pch->file.rwait)`；引用计数销毁 |
| 从 unit 断开 | `ppp_generic.c:3627 ppp_disconnect_channel` | 清 `pch->ppp`；`--ppp->n_channels==0` → `wake_up_interruptible(&ppp->file.rwait)`；`synchronize_net()` |
| unit fd close | `ppp_generic.c:405 ppp_release` | `rtnl_lock(); if (file==ppp->owner) unregister_netdevice(ppp->dev); rtnl_unlock();`；引用计数归零销毁 |
| 可读性 | `ppp_generic.c:557 ppp_poll` / `433 ppp_read` | `dead → EPOLLHUP`；INTERFACE 且 `n_channels==0 && !SC_LOOP_TRAFFIC → EPOLLIN|RDNORM`/read 0 |

### 3.2 厂商 5.6.3 拆除链（二进制地址）

| 函数 | 地址（REA） | 行为 |
|---|---|---|
| `pppoe_release` | `0x100fdc` | 与 6.18 同构：`pppox_unbind_sock`、`delete_item`、`sock_orphan/sock_put` |
| `pppoe_unbind_sock_work` | `0x1007dc` | kworker 中 `pppox_unbind_sock` + `sock_put` |
| `ppp_unregister_channel` | `0x101e5c` | 清 `chan->ppp`/`pch->chan`；disconnect；`pch->file.dead=1`；`__wake_up(pch->file.rwait)`；引用计数 |
| `ppp_disconnect_channel` | `0x101ce0` | 清 `pch->ppp`；`n_channels--`；为 0 → `__wake_up(ppp->file.rwait)`；引用计数销毁 |
| `ppp_release` | `0x101c2c` | `file==ppp->owner` → `FUN_00101b24`（`rtnl_lock`；`dev_close`；`unregister_netdevice_queue(dev, lVar1+0x68)`（注销队列）；队列空时 `queue_delayed_work_on(…,lVar1+0x78,100)`）；引用计数销毁 |
| `ppp_poll`/`ppp_read` | `0x100dcc`/`0x100fc0` | 前波逐分支对照：`dead→HUP`、`n_channels==0 && !SC_LOOP_TRAFFIC→EPOLLIN|RDNORM`/EOF，与 6.18 一致 |

### 3.3 字段级 diff 表

| 项 | 6.18.60 | 厂商 5.6.3 | 拆除影响 |
|---|---|---|---|
| channel dead=1 + wake channel rwait | `ppp_generic.c:3095-3097` | `0x101e5c` 同 | **一致** |
| n_channels→0 + wake unit rwait | `ppp_generic.c:3639-3641` | `0x101ce0` 同 | **一致** |
| unit/channel poll/read EOF 条件 | `ppp_generic.c:557/433` | `0x100dcc/0x100fc0` 同 | **一致** |
| ppp netdev 注册时机 | `PPPIOCNEWUNIT` 内 `register_netdevice`（`ppp_generic.c:1256`） | 首次 `PPPIOCSNPMODE` 懒注册（GPL patch hunk；`if reg_state==NETREG_UNINITIALIZED register_netdev`） | **不同**：DELLINK/接口可见时序 |
| unit fd close 时 netdev 注销 | `unregister_netdevice`（同步，`ppp_generic.c:416`） | `dev_close` + `unregister_netdevice_queue` + delayed work 100（`0x101b24`） | **不同**：DELLINK 到达时刻 |
| NP mode | 无 `PPP_BRIDGE`；`PPPIOCSNPMODE(0x31)` → `-EINVAL`（trace 实测 1 次） | `PPP_BRIDGE→NP_BRIDGE`、`NUM_NP+1`、`ETH_P_802_3`、懒注册、`npmode` 初值 DROP | 不同（与官方行为对齐项） |
| `PPPIOCSFLAGS` 掩码 | `SC_MASK=0x0f600fff`（丢弃 `SC_CHANGE_MSS=0x800000`） | `SC_MASK=0x0fe00fff` | 不同（对齐项） |
| `pppoe_device_event` | 仍对 `NETDEV_CHANGEMTU` flush | 位图 `0x504`（DOWN/CHANGEADDR/GOING_DOWN），无 CHANGEMTU（`0x1014f8`；GPL `#if 0`） | 不同（前波 P0-1） |

### 3.4 Q2 小结

- 拆除时内核“该唤醒谁、返回什么”在 6.18 与厂商二进制中**逐字段一致**；不存在“厂商 wakeup、
  6.18 不 wakeup”的缺失事件。
- 差异在**事件排序与 netdev 生命周期**：6.18 的 ppp netdev 更早出现（NEWUNIT），并且在 unit fd
  close 的同一个系统调用内同步发出 DELLINK；厂商把它入队延迟。ppp 守护进程的
  `IfaceAMap::cmdDevRemove(0x10007)` 直接调用 `FUN_00076854("PPP destroy")`（证据 01），
  因此这个时序差会改变“销毁发生在哪个 FSM 状态”，从而决定 stop 是否被绕过（§2.4/§2.5）。
- 结论：**根因方向是“守护进程在错误的时机被通知接口消失”**，而不是“通道 EOF/HUP 没送到”。

---

## 4. Q3 — 自旋判别（板级证据）

### 4.1 进程态与 syscall 状态

`/proc/2017/stat`（证据 07）：

```text
2017 (ppp) R 921 2017 0 0 -1 4194560 160 0 0 0 359 5521 0 0 20 0 1 0 164019 ...
```

- state=R；Threads=1（无 ppp-worker 进程，`ps` 只有 `/pckg/ppp/nova/bin/ppp`）；
- utime=359，**stime=5521**（tick）；内核态时间约为用户态 15 倍 → 时间消耗在 syscall 往返；
- `/proc/2017/wchan` = `0`，`/proc/2017/syscall` = `running`（采样在用户态）；
- `/proc/2017/stack` 为 `el0t_32_sync_handler`/`exit_to_user_mode_loop` 返回路径，不是内核等待栈。

=> 判定：**用户态事件循环忙轮询（poll 立即返回 + 回调 + read）**，不是阻塞等待，也不是
内核态死锁/自旋锁。

### 4.2 拆除窗口的 trace

`trace_snapshot_post_t2.txt`（ppp-1466）与 `wedge_trace_snapshot_tail.txt`（ppp-2017）显示同一形态
（证据 06）：

1. setup：`PPPIOCNEWUNIT` → `PPPIOCSNPMODE ×4`（第 3 个 `-EINVAL`，即 `PPP_BRIDGE(0x31)`）→
   `PPPIOCGFLAGS+SFLAGS` → `pppoe_connect` → `PPPIOCATTCHAN` → `PPPIOCONNECT`；
2. teardown/失败：`kworker` 执行 `ppp_unregister_channel` + `ppp_disconnect_channel`；
3. 同一进程在 **unit fd**（`file=…126c0`）上 `GFLAGS+SFLAGS`；
4. 关闭 AF_PPPOX 会话 fd：`pppoe_release`；
5. 此后无任何 ppp 事件；进程进入 R 态自旋。

### 4.3 哪个 fd

- attach（`FUN_0006c9c4`）在 owner `+0x18 != 0` 时把 **unit fd（+0xc）与 channel fd（+8）**
  都以 `events=1` 登记到 ThinRunner（回调 `FUN_0006cbc8`）。只要 stop/close 没有执行，
  两者都还在 runner 中。
- channel 侧：`ppp_unregister_channel` 已把 `pch->file.dead=1` 并 wake，`ppp_poll` 给
  `EPOLLHUP`，`ppp_read` 返回 0。
- unit 侧：`ppp_disconnect_channel` 已把 `n_channels` 减到 0 并 wake；只要 `SC_LOOP_TRAFFIC`
  已清零，`ppp_poll` 给 `EPOLLIN|EPOLLRDNORM`，`ppp_read` 返回 0。trace 在 channel 死亡后对
  **unit fd** 做了一对 `GFLAGS+SFLAGS`，说明守护进程仍在操作 unit fd；该 fd 的唯一 close 点在
  `FUN_0006cb7c`（transport close），trace 中没有它执行的证据，且进程随后自旋 ⇒ unit fd 未退役。
- 判别：**退役没有发生**是核心；就单 fd 而言，**unit fd 是主自旋源**（永久 EOF 可读，且仍 open），
  **channel fd 同样永久 HUP**，`step()` 会对两者都重入回调。现有快照无法把二者进一步分离
  （没有 `/proc/<pid>/fd` 列表或 fd 级 read 探针）；这一点在 §5.5 的下一板插桩中补足。

> 因此 Q3 的答案是：**unit fd（主）+ channel fd（次），同一 transport 的两个 `/dev/ppp` 登记
> 都未被 `removeSocket` 摘除；syscall 状态为 R/running、stime 主导的 poll/read 忙循环。**
> 真正 pin 住内核侧“缺什么”的不是 fd 号，而是“stop/close 未执行”这一事实，其上游是
> §2.4 的 state==0 析构短路 / state==9 早退，以及 §3.4 的 netdev DELLINK 时序差。

---

## 5. Q4 — 修复规格（仅内核/兼容层；PON R1/R4）

> 总原则：**不改官方用户态二进制**（PON R1/R4）；所有改动可独立回退；每项附厂商/S-1 证据；
> 在 staging notes 写“豁免理由/影响面/验证”。本波不落源码；以下为 implementer 规格。

### 5.1 P0-T3（先做，小改动）：`pppoe_device_event` 去掉 CHANGEMTU flush

| 项 | 内容 |
|---|---|
| 文件/函数 | `$K/drivers/net/ppp/pppoe.c`，`pppoe_device_event()` |
| 改动 | 从 flush switch 删除 `case NETDEV_CHANGEMTU:`（或按厂商 patch 用 `#if 0` 包住），保留 CHANGEADDR/GOING_DOWN/DOWN |
| 厂商证据 | 厂商 `pppoe_device_event 0x1014f8` 事件位图 `0x504`（无 CHANGEMTU）；GPL patch 同处 `#if 0` + 注释 |
| 理由/影响 | 拆除过程中若 RouterOS 调整 MTU，6.18 会 flush 会话，提前制造 EOF；厂商明确禁止。低风险、独立 |
| 回退/验证 | `patch -p1 -R`；kprobe `pppoe_device_event` 在 teardown 窗口不再对 event 7 flush |

### 5.2 P0-T2（先做，中等风险）：NP-mode / 懒注册 / SC_MASK 与厂商对齐

| 子项 | 文件/函数 | 改动 | 厂商证据 |
|---|---|---|---|
| NP_BRIDGE | `ppp_generic.c` `proto_to_npindex`/`npindex_to_proto[]`/`npindex_to_ethertype[]`/`NUM_NP`；`include/uapi/linux/if_ppp.h` | `NUM_NP 6→7`；`PPP_BRIDGE 0x0031 → NP_BRIDGE`；数组加 `PPP_BRIDGE`/`ETH_P_802_3` | GPL patch hunk；`ppp_ioctl 0x103650` 对 0x31 返回 0 |
| 懒注册 | `ppp_generic.c` `PPPIOCSNPMODE` 分支 | `if (ppp->dev->reg_state == NETREG_UNINITIALIZED) register_netdev(ppp->dev); else netif_wake_queue(ppp->dev);` | GPL patch hunk（与 `ppp_create_interface` 的 NEWUNIT 注册二选一） |
| SC_CHANGE_MSS | `include/uapi/linux/ppp-ioctl.h`、`ppp_generic.c` | `SC_CHANGE_MSS 0x00800000`；`SC_MASK 0x0fe00fff`；`change_mss()` | GPL patch hunk；厂商 `change_mss` |
| npmode 初值 | `ppp_generic.c` `ppp_dev_configure` | `npmode[indx]=NPMODE_DROP` | GPL patch hunk |

- **影响面（高）**：`NUM_NP` 改变 `struct ppp` 布局；`pppoefp.ko` 及所有直接读 `struct ppp`/`struct channel`
  的模块必须用同一头文件全量重建并审计偏移。必须拆成独立 patch，不与 T1/T3 混在一个验收结论里。
- **与拆除的关系**：懒注册把 ppp netdev 的出现时机从 NEWUNIT 后移到首次 SNPMODE，与厂商一致，
  直接缩小“netdev 已存在但 FSM 尚未就绪”的窗口；NP_BRIDGE/SC_MASK 同时消除 trace 中唯一的
  setup 异常（`-EINVAL`）。
- **验证**：SNPMODE 序列 4/4 返回 0；`/proc/net/pppoe`、netdev NEWLINK 时序与厂商一致；
  `pppoefp` fast-path 回归；不出现 “link up 但 IP 不通”。

### 5.3 P0-T1（拆除专项，较高风险）：`ppp_release` 的 netdev 注销排序与厂商对齐

| 项 | 内容 |
|---|---|
| 文件/函数 | `$K/drivers/net/ppp/ppp_generic.c`，`ppp_release()`（现 405-431 行） |
| 改动 | 把 `if (file==ppp->owner) unregister_netdevice(ppp->dev);` 改为厂商等价序列：`rtnl_lock()` 下 `dev_close(dev)`，将 dev 加入内核注销队列并 `unregister_netdevice_queue(dev, list)`（decompile 为 `lVar1+0x68` 链表 + `lVar1+0x78` work；容器未在 GPL 源码定位，pernet 上下文为推断）；队列空时调度 delayed work（约 100 tick）在 work 中处理；`rtnl_unlock()`。目的：**DELLINK 不在 unit fd close 的系统调用内同步送达守护进程** |
| 厂商证据 | 厂商 `ppp_release 0x101c2c` → `FUN_00101b24`：`rtnl_lock`；`dev->reg_state` 已注册时 `queue_delayed_work_on(0x80,_system_wq,pernet+0x78,100)`、`dev_close(dev)`、`unregister_netdevice_queue(dev, pernet+0x68)`、`rtnl_unlock`；与 6.18 `ppp_generic.c:405-431` 的同步 `unregister_netdevice` 不同 |
| 理由 | 守护进程的 `IfaceAMap::cmdDevRemove(0x10007)` 直接触发 `FUN_00076854`；DELLINK 早到会把销毁提前到 state==0/stop 前，触发 §2.4 的短路。延迟注销让 FSM 的 EOF/stop 与 100ms 定时器先完成，匹配厂商时序 |
| 影响/风险 | 改变 ppp netdev 删除可见时延（最长约 100 tick）；需要新增 per-net 链表/work 或复用 vendor 结构；可能影响 RouterOS net daemon 对 ppp 接口删除的等待。**必须在 T2 之后单独上板，单独结论** |
| 回退 | 独立 patch 文件，`patch -p1 -R` 即回到 6.18 同步注销 |
| 验证 | teardown 窗口 trace：`ppp_release`/`dev_close`/`unregister_netdevice_queue` 与 `ppp_unregister_channel` 的顺序；DELLINK 不再先于 stop；自旋不出现 |

> 备选（若不愿改 netdev 核心）：把“删除 ppp 接口”的触发从 net daemon 的 RTM_DELLINK 路径改为
> 守护进程 FSM 终止后的延迟触发——但这属于用户态/net 守护进程，违反 PON R1，**不可选**。

### 5.4 P1 — slhc 预加载（详见 §6）

| 项 | 内容 |
|---|---|
| 改动 | 在 bootargs `ros.insmod`（或 init 默认列表）中加入 `slhc.ko`，或把 6.18.60 副本部署到 `/lib/modules/6.18.60/kernel/drivers/net/slip/slhc.ko` 并补 6.18.60 `modules.dep` |
| 证据 | §6；`ros.insmod` 列表与 init 的 "compat: insmod" 机制（证据 09） |
| 约束 | **不改/不删** `ros/lib/modules/5.6.3/` 下的任何 295 厂商文件（295-zero-change） |
| 验证 | 冷启动 dmesg 0 条 slhc section-size 告警；`lsmod` slhc 由 6.18.60 副本加载（可对比 vermagic 或构建哈希）；ppp 自动加载不回落 5.6.3 |

### 5.5 下一板卡：诊断插桩与归因闭环（在修复前后各跑一次）

在 compat shell（Linux 侧只读/调试）布探针，**先布后 enable/remove**：

```sh
mount -t tracefs nodev /sys/kernel/tracing 2>/dev/null || true
cd /sys/kernel/tracing; echo 0 > tracing_on; : > trace; : > kprobe_events
# 内核 ppp 拆除链
echo 'p:ppp_unreg ppp_unregister_channel chan=%x0' >> kprobe_events
echo 'p:ppp_disc ppp_disconnect_channel' >> kprobe_events
echo 'p:ppp_in ppp_input chan=%x0 skb=%x1' >> kprobe_events
echo 'p:ppp_ioctl ppp_ioctl cmd=%x1 arg=%x2 file=%x0' >> kprobe_events
echo 'r:ppp_ioctl_ret ppp_ioctl ret=$retval' >> kprobe_events
# netdev 生命周期（若符号存在；否则用 net tracepoints）
echo 'p:dev_reg register_netdevice dev=%x0' >> kprobe_events
echo 'p:dev_unreg unregister_netdevice_queue dev=%x0 head=%x1' >> kprobe_events
echo 'p:ppp_rel ppp_release' >> kprobe_events
echo 'p:pppoe_rel pppoe_release' >> kprobe_events
# 拆除窗口的关键 net tracepoints
echo 1 > events/net/net_dev_unregister/enable 2>/dev/null || true
echo 1 > events/net/net_dev_xmit/enable 2>/dev/null || true
echo 1 > events/kprobes/enable; echo 1 > tracing_on
# 采样
for p in $(pidof ppp); do cat /proc/$p/stat /proc/$p/wchan /proc/$p/syscall >> /tmp/td_proc.txt; done
```

- 触发 A：建立成功（`10.70.0.x`）→ `/interface pppoe-client remove` → 观察
  `ppp_release`/`unregister_netdevice_queue`/DELLINK 与 `ppp_unreg`/stop 的先后；
- 触发 B：错误口令 client enable → remove（失败客户端）；
- 采集：trace、`/proc/<pid>/stat`（utime/stime）、`/proc/net/pppoe`、`/proc/net/dev`、
  `/sys/class/net/ppp*/`、RouterOS `/log print where topics~"ppp"`、`/export terse`、`write-sect`。
- 归因判据：
  - 若 DELLINK（net_dev_unregister / cmdDevRemove 时机可由 daemon 侧日志间接确认）发生在
    `ppp_unreg` **之前**或 `FUN_00076854` 的 stop 之前 → H-TD1 成立，T1 为 killer 修复；
  - 若 `ppp_release` 的 close 总在 `ppp_unreg` 之后、且 stop 路径有执行 → 检查 state==9 早退
    是否由 100ms 定时器/重连路径先置位（加 `FUN_000788b8` 的等价内核事件不可见，则看
    `/proc/<pid>/stat` 的 stime 增长与 trace 停止点）；
  - 若两条都不成立 → 重新检查 attach 后是否有第二次注册（`addSocket` dup 告警会打印到
    守护进程 stderr；若 loader 日志可捕获，见 "WARNING: could not add socket"）。

### 5.6 验收序列（修复后；R-06 单飞、RAM-only、write-sect=0）

1. 冷启动（含 P1 预加载），确认 dmesg 0 条 slhc 告警；`lsmod` slhc/ppp 模块来自 6.18.60。
2. 建立会话：peer `debug` 看到 LCP/PAP/IPCP 成功；板 `/ppp active print` 有会话；双向 ping 5/5。
3. **移除已建立 client**：`/interface pppoe-client remove [find name=ppp-lab]`；
   - provider CLI 5s 内返回且后续 `/interface pppoe-client print`、`/export terse` 不超时；
   - `/pckg/ppp/nova/bin/ppp` 不处于 R 态（`ps`/`/proc/stat` 的 stime 不持续暴涨）；
   - `/proc/net/pppoe` 无残留会话；`/sys/class/net/ppp*` 无残留 netdev；
   - RouterOS `/log` 有正常终止原因（非持续 hungup 循环）。
4. **移除失败 client**（错误口令）：同上；确认无自旋。
5. `write-sect-since-reboot=0`、`write-sect-total=0`；dmesg 0 Oops/BUG/panic/watchdog；
   `/export terse` 与基线 0 增 0 删；peer 侧会话/ppp0 清理干净。
6. 记录 trace 快照（修复前/后各一份）与哈希；失败负结果同样留证（R-10）。

---

## 6. Q5 — slhc 告警归因与处置

### 6.1 证据（证据 08/09）

- initrd 中 slhc.ko 恰有两份（manifest entries=1554）：
  - `ros/lib/modules/5.6.3/.../slip/slhc.ko`：sha256 `48602d18…`，6536 B，
    `.gnu.linkonce.this_module` = **0x300**，`vermagic=5.6.3 SMP mod_unload aarch64`
  - `ros/lib/modules/6.18.60/.../slip/slhc.ko`：sha256 `fd1f58c0…`，84736 B，
    `.gnu.linkonce.this_module` = **0x4c0**，`vermagic=6.18.60 SMP mod_unload aarch64`
  - 非 ros 的 `/lib/modules/6.18.60` 树没有 slhc.ko；没有第三份/旧 6.18 副本。
- 内核检查顺序（`kernel/module/main.c`）：`elf_validity_cache_index_mod()`（2084）先于
  `check_modinfo()` 的 vermagic 比较（2594/2610）。前者在 `sh_size != sizeof(struct module)`
  时打印 **2111 行同款告警**并返回 `-ENOEXEC`；后者才会打印 `version magic ... should be ...`。
- 运行内核 `sizeof(struct module)` = **0x4c0**（运营性证明：0x4c0 的 6.18.60 副本手工 insmod
  返回 S=0、`lsmod` slhc Live；manifest 哈希与构建树一致）。

### 6.2 归因结论

**告警对应的是厂商 5.6.3 `slhc.ko` 的加载尝试，不是旧 6.18.60 副本。** 理由：
1) 0x300 ≠ 0x4c0，且 section-size 检查先于 vermagic，正好产生该文本；
2) initrd 中不存在 0x300 的 6.18.60 副本，唯一 0x300 文件就是厂商副本；
3) 三次告警（1286.19/25/32s）出现在 3 次 modprobe 失败（M1/M2/M3=255）期间，
   随后手工 `insmod /ros/lib/modules/6.18.60/.../slhc.ko` 成功（S=0），
   `PPP generic driver version 2.4.2` 在其后；
4) “模块仍 Live 且功能正常”是**后来正确副本成功加载**的结果；告警本身的那次加载是
   被 `-ENOEXEC` 拒绝的失败尝试，不能定性为 benign warning。

### 6.3 加载路径（已证实 + 推断）

- 已证实：依赖数据库只有 5.6.3 的 `modules.dep.{system,ppp,...}`；6.18.60 树没有 modules.dep；
  `/lib/modules/6.18.60` 不含 slhc；`ppp_generic.ko`（6.18.60）未定义符号含 `slhc_*`，
  必须先有 slhc。
- 推断（未直接观测调用者）：ppp 模块自动加载时，modprobed/moduler 从 5.6.3 依赖树解析到
  厂商 slhc.ko，产生 3 次失败尝试；正确副本只在测试脚本显式 insmod 时被加载。
- 平台已有预加载机制：bootargs `ros.insmod=<逗号分隔的 .ko 列表>` + `/init` 的
  `compat: insmod`；当前列表不含 slhc。

### 6.4 处置（不破坏 295-zero-change）

| 选项 | 做法 | 评价 |
|---|---|---|
| **C1（推荐，最小）** | 把 `slhc.ko` 加入 `ros.insmod` 预加载列表（或 init 默认列表），确保解析到 6.18.60 副本；必要时同时把 6.18.60 副本放到 `/lib/modules/6.18.60/kernel/drivers/net/slip/slhc.ko` | 只增文件/参数，不动 5.6.3；冷启动即消除告警与自动加载回落风险 |
| C2（结构性） | 在 initrd 补齐 6.18.60 的 `/lib/modules/6.18.60` 模块树 + `modules.dep`（ppp_generic→slhc，pppoe→ppp_generic/pppox；pppoefp 同置） | 让 modprobe 的 uname 搜索命中我们的副本；覆盖面最大，但改动 initrd 布局，需回归 |
| C3（单独不够） | 仅重拷 slhc.ko | 本板不存在旧 0x300 6.18 副本；问题在“先命中厂商副本”的路径，不是拷贝内容 |
| C4（单独不够） | 只写文档说明 benign | 告警对应的是失败加载；无人值守/产线流程不应依赖测试脚本的手工 insmod |

**约束**：`ros/lib/modules/5.6.3/`（295 文件）保持字节级不变；上述 C1/C2 只新增
`/lib/modules/6.18.60` 或 bootargs 项。验证：冷启动 dmesg 0 条 slhc section-size 告警；
`lsmod` slhc 由 6.18.60 副本加载；ppp 三件套/pppoefp 自动加载不回落 5.6.3。

---

## 7. 风险与开放问题

1. **H-TD1 未闭环（最高优先）**：netdev DELLINK 在板级拆除窗口的具体到达时刻/FSM 状态
   未被 trace 直接观测。§5.5 的插桩必须在下一板卡上完成，才能把 T1 从“候选”升级为“killer 修复”。
2. **state==0 析构短路**是代码级已证路径，但“板级拆除时确实走 state==0”是推断；也可能
   是“stop 后 attach/第二次注册”竞态（同属 H-TD1 家族，验证方法相同）。
3. **unit vs channel**：快照无法把两个 fd 分离；两者都注册且都会永久就绪。下一板若要在
   fd 级确认，需要 `/proc/<pid>/fd` 快照与用户态 read 探针（需另建只读采集，不违反 PON 规则）。
4. **T1 的 netdev 延迟注销**改变 ppp 接口删除可见时延，可能影响 RouterOS net daemon 的
   接口删除等待；必须独立 patch、独立上板、独立验收，不与 T2 混。
5. **T2 的结构体风险**：`NUM_NP`/`struct ppp` 变化会改变 `pppoefp.ko` 等模块依赖的内部偏移；
   必须全量重建 ppp 相关模块并审计 fast-path attach/统计路径。
6. **slhc 调用者未直接观测**：三次失败尝试的调用进程/模块名未被记录（无 ftrace/module 日志）；
   归因基于“两份副本 + 检查顺序 + 时序”，证据链充分但调用点仍是推断。
7. **peer 侧会话**：下一板验收需显式 `debug` 并保存 `sent/rcvd [LCP]`，避免日志级别保留。

---

## 8. 自检（self-check）

### 8.1 规则合规

- [x] **未上板**：无板卡 CLI/串口/继电器/网络操作；只读 board13/board12 证据。
- [x] **未改源码/未构建/未 git**：只读 `$K`、`$W`、initrd 镜像；未触碰 `$S/ppoefp/`（另一 agent）
      与 `$S/kernel/wp12g_*`、`$S/wg/`、`$S/switch/`。
- [x] **R-07**：所有 ARM/arm64 反汇编、readelf、objdump 均在 ax3lab 服务器端；ssh 全部带 `-F`。
- [x] **R-01/R-10**：每条结论给出函数地址/源码行号/证据文件/哈希；未观测项明确标注“推断/待证”。
- [x] **PON R1/R4**：修复规格只动内核/initrd/bootargs，官方 `/nova/bin/ppp`、`libumsg.so`、
      5.6.3 的 295 模块零改动。
- [x] **PON R10**：证据不含凭据；未读写任何口令/JWT。
- [x] **S-1**：每个修复项附厂商二进制/ GPL patch 证据、影响面、回退与验证；未把未观测候选
      写成已证实。

### 8.2 结论证据对照（抽样）

| 结论 | 证据 |
|---|---|
| 配置/设备移除都收敛到 FUN_00076854 | 证据 01（ASecMap 0x62228、IfaceAMap 0x7f648、FUN_000768ac/0x76854） |
| close/stop 的 fd 序列 | 证据 02（0x6cb7c/0x6c7e4 指令级、attach 0x6c9c4） |
| 退役只能靠 removeSocket | 证据 03（libumsg add/remove/step 0x31640/0x31800/0x358cc） |
| state==9 早退 / state==0 短路 / 100ms 定时器 | 证据 04（0x73414/0x7b050/0x76854/0x788b8/0x788dc） |
| 内核 EOF/HUP 与厂商一致 | 证据 05（6.18 源码行 + 厂商 0x101e5c/0x101ce0/0x101c2c） |
| 板级拆除窗口 | 证据 06（trace_snapshot_post_t2 / wedge_trace_snapshot_tail） |
| R 态/syscall 判别 | 证据 07（/proc/2017/{stat,wchan,syscall,stack}） |
| slhc 两份副本/检查顺序 | 证据 08（readelf/modinfo/main.c 2084/2110/2290/3357/3360） |
| 加载路径与修复 | 证据 09（modules.dep.*、ros.insmod、/lib/modules/6.18.60） |

### 8.3 未完成/待证（诚实登记）

- 板级 DELLINK 时序与 FSM 状态未直接观测（§5.5 插桩）。
- unit vs channel 的单 fd 判别未完成（缺 `/proc/<pid>/fd`/read 探针）。
- slhc 失败加载的调用进程/模块名未观测（推断为 modprobed/moduler 依赖解析）。
- 本波未做任何板级/交互式操作（遵守任务边界）。

---

## 9. 证据索引与哈希

证据目录：`$S/ppp/rea_evidence_teardown/`（10 个文件）：

| 文件 | 内容 |
|---|---|
| `01_daemon_removal_path.txt` | ASecMap/Handler 移除、IfaceAMap cmdDevRemove、FUN_000768ac/0x76854 |
| `02_daemon_channel_close_contract.txt` | transport 字段/vtable、0x6c7e4 指令级、0x6cb7c、attach、读回调、析构 |
| `03_thinrunner_retirement.txt` | libumsg addSocket/removeSocket/step 的退役条件 |
| `04_daemon_state_machine.txt` | 0x73414/0x7b050/0x76788/0x788b8/0x788dc |
| `05_vendor_vs_618_teardown.txt` | 6.18 源码行与厂商 0x101c2c/0x101e5c/0x101ce0/0x101b24、GPL patch |
| `06_board_teardown_trace.txt` | trace_snapshot_post_t2 / wedge_trace_snapshot_tail 原文摘录 |
| `07_board_spin_snapshot.txt` | /proc/2017 stat/wchan/syscall/stack、ps |
| `08_slhc_attribution.txt` | 两份 slhc 的 readelf/modinfo、main.c 检查顺序、运行尺寸证明 |
| `09_slhc_loadpath_and_fix.txt` | modules.dep.*、ros.insmod、/lib/modules 树、C1–C4 |
| `10_addressing_and_hashes.txt` | 地址约定、语料位置、二进制/模块哈希 |

校验：`$S/ppp/SHA256SUMS.wp12h_teardown` 覆盖本文与证据目录全部文件（除自身）；
生成后在服务器 `cd $S/ppp && sha256sum -c SHA256SUMS.wp12h_teardown` 自校验。

---

*本文只描述分析结论与修复规格；未对任何源码、镜像、板卡或 git 仓库做修改。*
