# wp12s10 — XG040G-PPP-LIFECYCLE-001 根因 REA：P-42 状态、CHR 官方基线、QEMU 复现与用户态 SIGSEGV 环

- 波次：wp12s10 / 2026-12-04（服务器 ax3lab，自有 QEMU/CHR 实例；未上板、未碰 flock/git/ledger 写）
- 目标：`XG040G-PPP-LIFECYCLE-001`（PPPoE server teardown with active session + client/active print 挂起）
- 约束：S-10（先证据后结论；未证实一律 待证）；R-01/R-03（官方语义唯一；内核不得伪造用户态事件）；
  S-5（QEMU 先验）；RAM-only 平台语义不下结论
- 交付目录：`$S/ppp_lifecycle/`（`$S=/home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod/realdevice_merge/staging/wp12`）

---

## 0. 结论速览（verdict）

| 项 | 结论 | 证据 |
|---|---|---|
| **官方 CHR 基线（parity anchor）** | **两次运行均干净**：PPPoE server+client 活会话（10.88.0.100）→ `server remove` 0.11 s rc=0 → client print 0.03 s、`/ppp active` 0.03 s、`/export` 1.39–1.47 s；无挂起 | `evidence/chr_official_server_teardown.json`、`..._repeat.json` |
| **官方用户态同一性** | 7.26beta7 **arm64** NPK 内 `/bndl/ppp/nova/bin/ppp` 为 **ELF32 ARM EABI5**，sha256 `5f88a4c8…`，与本方 initrd/板级/corpus 完全一致 ⇒ CHR arm64 与板级使用同一 32 位用户态二进制（“byte-identical”成立） | 本地 `routeros-7.26beta7-arm64.npk` 解包件；`bndl__ppp__nova__bin__ppp` corpus target |
| **本方 #141 + 交付集复现** | **REPRODUCED**：活会话建立后 **t+1 s** ppp-worker 已连续 SIGSEGV（910 次/s，si_addr=0x8）；**t+10 s** 主 ppp 也加入（907 次/s，si_addr=0xa），`/ppp active print` 已 8 s 超时；随后 server teardown 10 s 超时、全部 CLI 超时 | `evidence/qemu_wedge_timeline.txt` |
| **楔死触发点修正（新）** | teardown **不是**触发点：不执行任何 teardown，会话建立后约 10 s 内 CLI 已经挂起。board Boot #42 的“teardown 时挂起”是同一用户态崩溃环的**可见时刻**，不是原因 | 同上；`evidence/compat_first_fault_watch.txt` |
| **近因（CONFIRMED）** | 官方 `ppp` / `ppp-worker` 在 `SIOCGIFHWADDR(0x89f0)` 路径上把控制流交给小地址 **0x0 / 0x8 / 0xa**：<br>· setup 首次故障：`PC=0`，`ip=0xa556c`（ppp GOT 的 ioctl JUMP_SLOT），`LR=0x6dc88`，r0=1、r1=0x89f0；<br>· session-up/teardown 故障：`PC=FAR=0x8/0xa`，`LR=0x6dc88`（`FUN_0006dc38` 中 `bl ioctl@plt` 的下一条），寄存器呈 `FUN_0006dc38` 尾声 `pop {r4,r5,r6,pc}` 取出坏返回地址之形 | §5；`rea/` 证据 |
| **放大器（CONFIRMED）** | libumsg 的 SIGSEGV handler（ELF vaddr `0x300f8`）直接 `siglongjmp(global_jmp_buf, sig)`；全局 jmp_buf 由 safe-read 包装 `0x30118` 的 `sigsetjmp` 设置。故障发生在 safe-read 之外时，handler 跳到陈旧/已失效上下文，形成 **~900 次/s、与 `rt_sigprocmask` 1:1 的永久信号环** | §5；`rea/libumsg_300f8_decomp.log` |
| **GOT 状态（决定性）** | 运行时 ppp 的 `GOT[2]`（PLT0 解析器指针，`0xa5008`）在**主进程与 worker 中均为 0**；ioctl 槽 `0xa556c` 在首次调用故障时为 0，随后变为 libc `ioctl` 真地址（`f7b16c68 = base+0x1ac68`） | §5.4；`evidence/compat_got_runtime.txt` |
| **T2a / initrd / 模块集** | **均非变量**：pre-T2a `wp12h`、T2a `wp12i`、T2a+wp12n 的 `wp12c42 combined` 三套 initrd 在 #141 上均复现（CLI 10 s 内挂起、ppp 与 ppp-worker 双 R）；board #42 同一 initrd 亦复现 | §4.5 |
| **内核侧触发** | **待证（UNPROVEN）**：尚无证据指出哪一条 5.6.3→6.18 内核可见输入造成 ioctl JUMP_SLOT 未落位/坏返回地址。已知排除：SNPMODE/EOF/poll 语义（wp12m 矩阵逐项 MATCH）、T2a、initrd、交付模块集 | §9、§10 |
| **修复判定** | **不提出内核伪修复**。当前证据不支持任何“改内核让 daemon 恢复”的合法补丁；下一波必须先闭环“首故障根因”（loader/PLT 落位 vs 栈破坏），再按 S-1/R-03 出可回退补丁。任何伪造 DELLINK/cmdDevRemove/替 daemon 调 stop 仍禁止 | §8 |

**一句话**：CHR 官方配对（同一 32 位用户态 + 官方 5.6.3 内核）在同一条 server-teardown-with-active-session 序列上干净；本方 #141+6.18 配对下，官方 ppp 守护进程在 **SIOCGIFHWADDR 路径**上把控制流交给 0x0/0x8/0xa，libumsg 的 siglongjmp 崩溃处理器把一次首故障放大成永久 SIGSEGV 环，ppp 不再服务 CLI；teardown 只是该环变得可见的时刻。内核侧“为什么首故障发生”仍是本波唯一未闭环项（待证）。

---

## 1. 方法与实例身份

| 项 | 值 |
|---|---|
| 服务器 | `ax3lab`；一律 `ssh -F C:/Users/hwb/.ssh/config ax3lab` |
| REA | 服务器端 Ghidra 12.2 headless（REA 同源 provider）；语料 `work/pseudocode_user/{bndl__ppp__nova__bin__ppp,lib__libumsg.so,nova__bin__net}`；objdump 仅作 REA 后指令级交叉核对 |
| 本方 QEMU | kernel **#141** `Image.gz` sha256 `6b8e4630bafb55866d84892e691b968b6c369879eb8eee0c320da38231cae007`；initrd `initrd-qemu-combined-gate.cpio` sha256 `f59331166938875f9a09024ad6a69f5dba0c2e7f2eb9a937d71d996d191549c7`（113,585,728 B）；DTB `7c1859f6…`；QEMU 8.2.2；2 vCPU/2 GiB；ether1/ether2 = 同一 hubid 的内部 L2 线，ether3 = slirp 管理网 |
| 交付模块集 | `en7581_fp 5b900d15…`、`packet_hook b6f4d15f…`（两路径同哈希）、`bonding f684d450…`、`switch 678f0e0d…`（memberproof 与 initrd 成员双向核对） |
| 预载 | `ros.insmod=/packet_hook.ko,/xt_misc.ko`；**无 bonding 预载**（遵守官方 CLI 测试纪律） |
| CHR | stock CHR 7.26beta7 arm64，镜像 sha256 `c814fa30498964f9c8cfa586bd01aea1b0cc0c8b753b2e8956ef923d6a4cb467`，`snapshot=on`；UEFI virt；自有实例端口 SSH 24094；mgmt=ether3、ether1/ether2=hubid 9 内部 L2 线 |
| 用户态注入 | 自编译静态 ARM32 诊断工具（`ptrace_probe/watch/follow`、`memread`）经 host HTTP（10.0.2.2:18088）`/tool fetch` 入 guest；均只读观测/attach-detach，不改内核、不改官方二进制 |
| 清场 | 两个 QEMU 实例均按 pidfile 精确 PID 停止；host HTTP 按精确 PID 停止；端口 24094/25094/25022/18088 全部释放 |

诊断工具源码与 Ghidra 原始日志均已归档到 `rea/`（见 §11）。

---

## 2. 已知状态 consolidation（本波前）

### 2.1 P-42 CONFIRMED（board #22–#25，2026-12-02）

- 官方 CLI remove 已建立 client 后：provider daemon（ppp）R 态；3 s Δstime +281…+578 tick；1 线程；`sys_enter` 1 s 21,216 次、NR 175=`ppoll`、返回值全 0；`kprobe ppp_poll` 2 s **0 命中**；`kprobe ppp_release` 2 s **0 命中**；unit fd 8/11 `/ros/dev/ppp` 全程保留。
- 结论：unit fd 从不进入 poll 集合 → 永不 read/close → `ppp_release` 永不发生；候选 1（用户态 close(AF_PPPOX) 先于 FSM state 9）成立；证伪分支未出现。
- 约束：内核侧不得伪造该次序（R-01/R-03、PON R1/R4）。

### 2.2 wp12g / wp12h / wp12i / wp12m / wp12o（REA 结论）

- wp12g：会话阶段楔死是控制面契约失配（H-user）；排除 xmit/rcv/SMTU 数据面；R 态自旋环地址级解码（ThinRunner::step → poll → 回调只 read 不 removeSocket）。
- wp12h：拆除自旋是守护进程 socket 退役契约未满足；6.18 同步注销 vs 厂商 5.6.3 `queue_delayed_work(100)` + `unregister_netdevice_queue`（H-TD1，当时未闭环）。
- wp12i：状态机 0..9 重建；#17 窗口 destroy 命中 state 6..8（47 B TermReq “administrator request”）；无 DELLINK；窗口内 `ppp_release=0`；判定 **parity boundary**；候选 1（close 先于 state 9）UNPROVEN。
- wp12m：矩阵 A–D 逐项核对，所有可实现内核输入（EOF/HUP/poll/wakeup/PADT/ioctl errno/NP 模式）在 5.6.3 与 #140 上 MATCH 或被 daemon 丢弃；唯一未闭环仍是用户态次序（候选 1）。独立发现：T2a 懒注册 × 6.18 tstats 的 server 角色 NULL panic（wp12n 已修）。
- wp12o：server 角色 **只在 NCP-up 后**发 SNPMODE；#140 无 uprobes；kprobe 符号表（ppp_generic/pppoe 本地 text 符号可挂）。
- wp12n：T2a 懒注册 + stats `reg_state` 守卫已实施并 QEMU/真机验证（`8d580091…`/556,784 B）。

### 2.3 Board Boot #42（2026-12-04，B42-3）

- `xg-md-fwdfast-p0-wp12c42-mem.itb` sha `96ea3aa1…`；kernel #141 `6b8e4630…`；en7581_fp `5b900d15…`、packet_hook `b6f4d15f…`、bonding `f684d450…`、switch `678f0e0d…`；initrd `d33ff97e…`。
- PPPoE 成对测试：server 侧出现动态会话 `<pppoe-b42u>`（uptime ~2m46s），但 `/interface pppoe-client print detail` 与 `/ppp active print detail` 挂起；阶段有界终止 + RAM-only 断电清理。两行 ledger 记 **E**（`results.jsonl` 行 1195/1196；文件 sha `0df2f249…` 本波未改）。

### 2.4 本波对已知状态的修订

1. **P-42 的“unit fd 不进 poll 集合 / ppp_release=0”仍是事实，但它是结果而非全部机制**：QEMU 中 daemon 实际在用户态 SIGSEGV 环里，事件循环根本不运行；board 的 ppoll 忙等签名与 QEMU 的信号环**可能是**同一“不服务事件循环”的两种可观测形态（board 当时未挂 `arm64_force_sig_fault` 探针，未测信号环；待 U3 判定）。
2. **“teardown 触发”被修订为“会话建立即埋下、约 10 s 内可见”**：t+10 s 在未执行任何 teardown 时 CLI 已超时（§4.3）。
3. **T2a 不是楔死修复**（与 wp12i/wp12m 一致）**且也不是触发变量**：pre-T2a wp12h 同样复现（§4.5）。

---

## 3. CHR 官方基线（parity anchor）

### 3.1 拓扑与身份

- CHR stock 7.26beta7 arm64（sha `c814fa30…`），`snapshot=on`；UEFI virt；ether1/ether2 同一 QEMU hubid=9 内部 L2 线；ether3 管理网（10.0.2.15/24、网关 10.0.2.2）。
- server：ether1，service-name=`plc`，profile local 10.88.0.1 / remote 10.88.0.100，secret `plcu`；
- client：ether2，service-name=`plc`，user `plcu`。
- 官方用户态同一性：`routeros-7.26beta7-arm64.npk` 的 `bndl/ppp/nova/bin/ppp` = **ELF32 ARM EABI5**、610,452 B、sha256 `5f88a4c80837629a93c93419a9fe55a99ba966f0825ca6d3ba7839c0e6bc93e5`，与本方 initrd 提取件逐字节一致（`file` class=1, machine=0x28）。

### 3.2 运行结果（首轮 + 重复轮）

| 观测量 | 首轮（10:40:49Z） | 重复轮（11:40:38Z） |
|---|---|---|
| 活会话 | `/ppp active`：`plcu`，caller-id `52:54:00:12:35:02`，address `10.88.0.100`，session-id 0x81000000 | 同 |
| client monitor | `status: connected`，uptime 4s，active-links 1，ac-name CHR，ac-mac `…35:03`，mtu/mru 1492，local-address 10.88.0.100 | 同 |
| server monitor | `status: connected`，user plcu，caller-id `…35:02`，interface ether1，local-address 10.88.0.1 | 同 |
| **server teardown（会话仍活）** | `/interface pppoe-server server remove [find service-name=plc]` **rc=0，0.112 s** | **rc=0，0.11 s** |
| 立即（t+0.2/0.5/1 s）client print | 0.028 s，247 B | 0.03 s |
| 立即 `/ppp active print` | 0.026 s，空表 | 0.03 s，空表 |
| 立即 `/export terse` | 1.426 s，723 B | 1.39 s，613 B |
| 后续 3 个采样点（到 t+8 s） | 全 rc=0，0.03–1.50 s | 全 rc=0 |
| 恢复（client remove） | rc=0 0.06 s；之后的 active/client/resource 全 0.07 s | 同 |

**判定**：CHR 官方配对在“server teardown with active session”上**不挂起、不降级**；两次独立运行签名一致。由 §3.1 的同一性，本结果对“官方 7.26beta7 用户态 × 官方 5.6.3 内核语义”成立，是本波 parity anchor。

> 可观测面边界（沿用 wp12m）：CHR 无 guest shell、无 kprobe、无 fd/进程态，故 CHR 只能证明“CLI 面 + 协议面 + peer 面”无楔死；它不能给出 fd/信号级证据。fd/信号级证据由 §4 的本方 QEMU 提供。

---

## 4. 本方 QEMU 复现与挂起现场

### 4.1 拓扑

- kernel #141 + `initrd-qemu-combined-gate.cpio`（交付集；ppp_generic `8d580091…`、pppoe `8fc1794d…`、pppox `5a899764…`）；ether1=hub 口 A（MAC 35:02，需在配置前把被 ROS 改写的 MAC 恢复），ether2=hub 口 B（35:03），ether3=mgmt。
- 配置同 CHR：server on ether1，client on ether2；会话在 1 s 内建立（`/ppp active` 10.88.0.100）。

### 4.2 挂起现场（server teardown 时）

| 观测 | 值 | 判读 |
|---|---|---|
| `/proc/<ppp>/stat` | State **R**；3 s Δutime/Δstime ≈ **+0/+300 tick**（100% 单核内核态） | 内核态忙循环 |
| `/proc/<ppp>/syscall` | `running`（采样点） | 在用户态/内核态间高频往返 |
| `kprobe invoke_syscall`（pid=ppp，1 s） | **887 次 scno=0xaf（ARM NR 175 = rt_sigprocmask）** | 每次信号投递/返回一次 |
| `kprobe arm64_force_sig_fault`（pid=ppp，1 s） | **857–898 次 sig=0xb（SIGSEGV）code=0x1（SEGV_MAPERR）addr=0xa** | 与上项 1:1 |
| `/proc/<ppp>/status` | `SigBlk` 含 SIGSEGV 位（0x400）；`SigCgt` 含 SIGSEGV | 自装 SIGSEGV 处理器 |
| `/proc/<ppp>/stack` | `[<0>] 0x0`、`[<0>] 0x37b0d6`（unwrap 伪影） | 用户态 PC 不可靠，用 ptrace GETREGS 取代 |
| `/proc/<net>/syscall` | `168 0x... 0x6 0x24e ...`：NR 168 = poll，**nfds=6**，timeout≈590 ms | net 事件循环**健康** |
| `/proc/<net>/task/*/stack` | `poll_schedule_timeout ← do_sys_poll ← __arm64_sys_poll` | net 在正常 poll，不是死锁 |
| ppp fd 表（server teardown 现场） | fd 9 与 fd 12 均 `/ros/dev/ppp`（unit + channel）保留 | 无 close |
| `kprobe ppp_release` / `close_fd`（pid=ppp，1 s） | **0 / 0** | 与 P-42 一致：无 ppp_release、unit fd 未退役 |

> net 的 poll 超时 + 6000 ms provider postMessage（§6.1）解释了 CLI 的 8–12 s 级超时；net 本身不挂死，真正不回复的是 ppp provider。

### 4.3 时间线（关键修订：teardown 之前就已楔死）

Canonical 证据 `evidence/qemu_wedge_timeline.txt`（2026-12-04T11:41:48Z，交付集 #141）：

| 时刻 | 事件 | 观测量 |
|---|---|---|
| setup | server+client 配置，**会话 1 s 内 LIVE**（10.88.0.100） | `/ppp active rc=0 dt=0.36` |
| **t+1 s** | 未做任何 teardown | `kprobe arm64_force_sig_fault` **910 次/s，全部 addr=0x8**；`ppp-worker` R，主 `ppp` S |
| **t+10 s** | 未做任何 teardown | `/ppp active print` **rc=None，8.00 s 超时**；fault **1810 次/s：903@0x8 + 907@0xa**；主 ppp 与 worker **双 R** |
| teardown 尝试 | `/interface pppoe-server server remove …` | **rc=None，10.01 s 超时** |
| 之后 | client print / active / export | 全 rc=None 超时 |
| TD | teardown 后 2 s | fault 1794 次/s：906@0x8 + 888@0xa；双 R |

**结论**：会话建立成功即触发 ppp-worker 的 SIGSEGV 环；约 10 s 内主 ppp 加入；CLI 从此刻起必挂。teardown 命令只是落在已死的 provider 上，故超时。

### 4.4 首次故障捕获（ptrace signal-delivery-stop）

用自编译静态 ARM32 `ptrace_watch/follow` 在**信号投递停止点**（handler 运行之前）读取 `PTRACE_GETREGS` + `PTRACE_GETSIGINFO`，并在首停时 dump 故障栈：

| 场景 | PID/进程 | sig / si_code / si_addr | PC | LR | 其他关键寄存器 | 证据 |
|---|---|---|---|---|---|---|
| **会话建立（首次 ioctl）** | 主 ppp（follow 先挂、后建 client；捕获首停） | 11 / 1 / **0x0** | **0x00000000** | **0x0006dc88** | r0=1, r1=0x89f0, r2=stack(ifreq), **ip=0x000a556c**（ppp GOT ioctl JUMP_SLOT）, r3..r5=0 | `evidence/compat_setup_first_fault_pc0.txt` |
| **session-up（worker）** | ppp-worker | 11 / 1 / 0x8 | **0x00000008** | **0x0006dc88** | r0=0xffffffff, r1=0x0037b0d6, r2=0x88b0, r3=1, r4=0x3f, r5=0x9 | `evidence/compat_worker_first_fault_pc8.txt` |
| **server teardown（主 ppp，前置 attach）** | 主 ppp | 11 / 1 / **0xa** | **0x0000000a** | **0x0006dc88** | r0=0xffffffff, r1=0x0037b0d6, r2=0x88b0, r3=1, r4=0x3f, r5=0xb | `evidence/compat_first_fault_watch.txt` |

**三种形态、同一个 SIOCGIFHWADDR 路径**：
- `0x6dc88` 是 ppp `FUN_0006dc38` 内 `bl ioctl@plt`（`0x6dc84`）的返回地址；`0x89f0 = SIOCGIFHWADDR`。
- setup 形态 `PC=0` 且 `ip=0xa556c`：PLT 桩直接取 GOT 槽并跳转，取到的值是 0 ⇒ `PC=0`、LR 仍为 `0x6dc88`。
- session-up/teardown 形态 `PC=FAR=0x8/0xa`、LR=0x6dc88、寄存器为 errno 路径（r0=0xffffffff）之形：与 `FUN_0006dc38` 尾声 `pop {r4,r5,r6,pc}`（`0x6dcbc`）从栈上取出坏返回地址一致（**强推断，坏值的写入者待证**）。

### 4.5 变量排除（三套 initrd + board）

| initrd | ppp_generic | T2a | 结果 |
|---|---|---|---|
| `initrd-fp-p0-wp12h.cpio`（`7aaec674…`） | `f3d54a6b…`（pre-T2a） | 无 | 会话 LIVE；t+10 s `/ppp active` 8 s 超时；ppp/ppp-worker 双 R |
| `initrd-fp-p0-wp12i.cpio`（`e4a5b7ea…`） | `8b264fff…`（T2a） | 有 | 会话 LIVE；t+10 s 8 s 超时；双 R |
| `initrd-qemu-combined-gate.cpio`（`f5933116…`，交付集） | `8d580091…`（T2a+wp12n） | 有 | §4.3 canonical：双 R + 0x8/0xa 环 |
| board Boot #42 | 板级 `wp12c42-mem` initrd（同成员集） | 有 | 活会话后 CLI 挂起（ledger E） |

⇒ **T2a、wp12n、initrd 组成、交付模块集都不是触发变量**；wedge 与 #141+6.18 内核语义配对相关，且 board 同型。

---

## 5. 用户态机制（地址级）

### 5.1 `FUN_0006dc38`：SIOCGIFHWADDR 助手

REA corpus `bndl__ppp__nova__bin__ppp/functions/0x6dc38.c`；objdump 交叉核对（0x6dc38–0x6dcbf，VA=文件偏移+0x10000）：

```c
memset(sp+4, 0, 0x4c);
strlcpy(sp+4, *param_2 + 4, 0x10);          // ifname 副本（param_2 = object + 0xa4/0x290）
iVar1 = ioctl(*param_1, 0x89f0, sp+4);      // SIOCGIFHWADDR；0x6dc84 bl ioctl@plt
if (iVar1 >= 0) { param_3[0..3] = sp+0x28/30/3c/44; return 1; }
return 0;
```

- 两个调用点：`FUN_00074444`（“PPP authenticated” 记账/登录路径，`param_1+0xa4`）、`FUN_00073cb4`（统计路径，`param_1+0x290`）。
- 三种首故障都落在这一函数的 ioctl 调用/返回上；MAC 查询在会话认证（worker）与会话终结/记账（主 ppp）都会被调用。

### 5.2 libc errno 助手（`0x100dc`）

```
0x100dc: cmn r0,#4096; bxls lr
0x100e4: push {r4,lr}          ; 保存调用者返回地址
0x100f0: bl __errno_location   ; LR=0x100f4
0x100f4: str r4,[r0]
0x100fc: pop {r4,pc}           ; 返回调用者
```
故障现场 `LR=0x...(base)+0x100f4`、`r0=0xffffffff` 与“错误路径 + pop 返回”一致。

### 5.3 libumsg 崩溃处理器与放大器

- SIGSEGV handler（ELF vaddr `0x300f8`，corpus `0x400f8`）：
  ```
  0x300f8: mov r1,r0            ; sig
  0x300fc: ldr r0,[pc,#16]      ; 全局 jmp_buf
  0x30104: add r0,pc,r0; sub...
  0x30110: bl siglongjmp@plt
  ```
- safe-read 包装（ELF `0x30118`，corpus `0x40118`）：`sigsetjmp(global_buf,1)` + 单字节读；fault 时 handler 的 siglongjmp 回到这里并返回 -1。
- backtrace 打印器（ELF `0x3015c`，corpus `0x4015c`）：打印 `"\nstack: 0x%x"`，对 `*(param+0x54)`（疑似保存 SP）做 0x40 次 safe-read；若 SP 已坏为 0x8/0xa，每次读都触发一次 SIGSEGV（每次都被 siglongjmp 接住），这就是 ~900 次/s 环的直接来源。
- **放大条件**：handler 不做“当前是否有活跃 sigsetjmp”判断；当故障发生在 safe-read 之外时，siglongjmp 跳到陈旧的全局 jmp_buf，恢复出的 PC 可以是小整数（0x8/0xa），从而形成永久环。这是 libumsg 侧的设计弱点，但**它只是放大器**；首故障仍是内核配对下 ppp 侧的控制流异常。

### 5.4 PLT/GOT 运行时状态（决定性证据）

ppp 是 ET_EXEC，固定基址 0x10000；`.got` vaddr `0xa5000`，尺寸 `0x6f0`；文件内 JUMP_SLOT 初值一律 `0x00017ba0`（PLT0 解析器桩）：

```
PLT0:
0x17ba0: push {lr}
0x17ba4: ldr lr,[pc,#4]      ; 0x0008d450
0x17ba8: add lr,pc,lr        ; lr = 0xa5000 (.got)
0x17bac: ldr pc,[lr,#8]!     ; pc = GOT[2] = *(0xa5008); lr = 0xa5008
```

运行时 memread 实测（主 ppp 与 ppp-worker 一致）：

```
0xa5000: 000a4efc 00000000 00000000 f7edee60
        GOT[0]   GOT[1]   GOT[2]=0  GOT[3]
0xa556c: <首次故障时=0> ; 随后 = f7b16c68 = libc base(f7afc000)+0x1ac68 = ioctl
```

- **GOT[2]（懒绑定解析器）为 0**：若 JUMP_SLOT 未被预先落位而仍是 0x17ba0，PLT0 会经 GOT[2]=0 跳到 0（但此时 LR 会写成 0xa5008）。
- setup 首故障的 `LR=0x6dc88`（而非 0xa5008）+ `ip=0xa556c` 表明：PLT 桩在 0x18bdc 直接取 `*(0xa556c)=0` 并跳转，即**该槽在首次调用时已是 0，而不是解析器桩**。
- 随后该槽变为 libc `ioctl` 真地址。谁在何时把 0 写入、谁又在稍后写回真地址，是 §9 的判别重点（loader 预落位/跨进程写入 vs 其他写者）。

### 5.5 为什么不是“ppp 协议语义缺失”

- wp12m 矩阵已把 ppp 守护进程可见的内核输入逐项核对：EOF/HUP/poll/wakeup/PADT/ioctl errno 全部 MATCH 或被 daemon 丢弃；无 NP 回读；无 netlink/uevent/procfs 依赖。
- 本波新增：故障发生在 **ioctl(SIOCGIFHWADDR) 调用/返回本身**，不依赖 PPP 帧、NCP 状态或 teardown 消息；因此“缺一个内核 PPP 事件”的旧假设不能解释 0x0/0x8/0xa 的控制流。
- 同理，T2a/T1/T2b/T2c/T2d 都不是本故障的解释（T2a 已在 §4.5 排除为变量；T1 未实施，但故障在 ppp_release 之前发生）。

---

## 6. REA 引用（net provider / ppp / vendor 对照）

### 6.1 net 的 ppp provider（`pseudocode_user/nova__bin__net`）

| 地址 | 函数/结构 | 结论 |
|---|---|---|
| `FUN_00021c3c` | 加载 `/nova/etc/net-remote/*.x3`，创建 provider 对象（vtable `PTR_FUN_001a01a4`），`FUN_0003503c(manager+0x12c, obj)` 按 type 注册 | ppp bundle 的 `net-remote/ppp.x3` 声明 `ppp-in/ppp-out/pppoe-in/pppoe-out/pptp/l2tp/sstp/ovpn` 通道；ppp provider 由 net 以远程 provider 方式接入 |
| vtable `0x1a01a4`（18 槽） | 槽 0/1 析构；槽 4 `0x337b4` 发初始消息；槽 5/6/7/8（`0x3582c/0x35718/0x35638/0x37008`）构造 `nv::message` 并调用 `FUN_0003389c`；槽 10 `0x3994c` 事件/回复 | provider 生命周期是**消息驱动**；vtable 内**没有 fd close** 路径 |
| `FUN_0003389c` | `nv::Handler::postMessage(looper, msg, cb, **6000**)`，回调对象 vtable `PTR_LAB_001a698c` | **net 发出 teardown/查询后最多等 6000 ms**；ppp 不回复 ⇒ net 的 CLI 请求超时（与 8–12 s 观测量级一致） |
| `FUN_00039808` | 处理 `0xfe0002`（provider 回复）/`0xfe0004`；`nv::Handler::replyMessage/replyError` | 回复走消息合并与错误返回 |
| net 运行态 | `poll(pollfd[6], timeout≈590 ms)` 循环；`ksys_read` 正常 | **net 健康**；CLI 挂起不是 net 死锁，而是 provider 丢失 |

> 与 wp12m 的结论一致：net/ppp 之间是 libumsg 消息，不是内核 fd 语义；内核无法通过“补一个 wakeup”修复 provider 不回复。

### 6.2 ppp 侧关键地址

| 地址（VA） | 函数 | 说明 |
|---|---|---|
| `0x6dc38` | `FUN_0006dc38` | SIOCGIFHWADDR 助手；故障点 `0x6dc84 bl ioctl@plt`（LR=0x6dc88） |
| `0x6dc88` | 返回地址 | 三种首故障的 LR |
| `0x74444` | `FUN_00074444` | “PPP authenticated” 记账；调用 `FUN_0006dc38(…, param_1+0xa4, &local_20)` |
| `0x73cb4` | `FUN_00073cb4` | 统计路径；调用 `FUN_0006dc38(…, param_1+0x290, &local_18)` |
| `0x337b4/0x3582c/0x35718/0x35638/0x37008/0x3994c` | net-remote provider 方法 | 见 §6.1 |
| `0x6c034` 等 | 通道方法 | wp12g/o 已地址级解码（SNPMODE/GFLAGS/SMTU 等） |

### 6.3 vendor 5.6.3 对照（沿用 wp12m 矩阵，本波未改）

- `ppp_read/ppp_poll/ppp_disconnect_channel/ppp_unregister_channel`：与 6.18 MATCH。
- `pppoe_device_event` 掩码：厂商 `0x504`（无 CHANGEMTU），我方 #139 起已 `#if 0` 对齐。
- 厂商懒注册（首个 SNPMODE）与延迟注销（release 后 100 tick）仍是我方 T2a 已对齐 / T1 未对齐项；本波证据表明它们**不解释**本故障（T2a 排除；故障在 release 之前）。
- 新增观察：故障路径是 **用户态 PLT/GOT + libc errno + libumsg siglongjmp**，不是 PPP 内核模块的协议路径；所以“继续在 ppp_generic 里找缺失输入”不是本故障的收敛方向。

---

## 7. 根因裁定

### 7.1 已证实（CONFIRMED）

1. **官方 CHR 配对干净**（两次）：同一条 server-teardown-with-active-session 序列，CLI 全 ≤1.5 s。
2. **本方 #141+6.18 配对复现**：会话建立 1 s 内 LIVE；t+1 s ppp-worker SIGSEGV 910/s（si_addr=0x8）；t+10 s 主 ppp 加入（907/s，si_addr=0xa），CLI 8 s 超时；teardown 及后续全超时。
3. **故障是用户态 SIGSEGV 环**：`arm64_force_sig_fault` 与 `invoke_syscall(NR 175=rt_sigprocmask)` 1:1（~900/s），`si_code=1/SEGV_MAPERR`；进程 State R、内核态 100% 单核。
4. **控制流交给小地址**：ptrace 信号投递停止点证明 `PC=FAR=0x0/0x8/0xa`，LR 均为 `0x6dc88`；setup 形态的 `ip=0xa556c` 指认 ppp GOT 的 ioctl JUMP_SLOT。
5. **GOT[2]=0**：主 ppp 与 ppp-worker 的 PLT0 解析器指针均为 0；ioctl 槽首次故障时为 0、稍后为 libc ioctl 真地址。
6. **放大器**：libumsg handler（ELF 0x300f8）无条件 `siglongjmp(global_buf,sig)`；safe-read/backtrace 机制（ELF 0x30118/0x3015c）会把坏 SP/PC 变成 ~900 次/s 的永久环。
7. **net 健康**：poll(nfds=6, timeout≈590 ms)；CLI 等待的是 6000 ms 的 provider postMessage 回复。
8. **非变量**：T2a、wp12n、initrd 组成、交付模块集、bonding 预载均不改变复现。

### 7.2 未证实（待证）

- **内核侧首因**：哪一条 5.6.3→6.18 的差异使 ioctl JUMP_SLOT 在首次调用时为 0（或使 `FUN_0006dc38` 的返回地址变为 0x8/0xa）。候选方向（按证据强度）：
  1. **loader/PLT 落位缺口**：GOT[2]=0 说明本用户态不依赖内核/ld.so 懒绑定；若 RouterOS loader 用跨进程写（ptrace/process_vm_writev）预落位 JUMP_SLOT，6.18 的写时序/返回值差异可能留下个别槽未落位。
  2. **SIOCGIFHWADDR 错误路径**：0x89f0 的返回/errno 在 5.6.3 与 6.18 上不同（netdev 未注册/懒注册窗口），daemon 的失败分支走到坏返回地址。
  3. **栈破坏**：`FUN_0006dc38` 尾声取到 0x8/0xa；需确认是否存在内核 copy_to_user 越界或用户态 buffer 计算差异（本波未观测到越界）。
- **board 与 QEMU 的形态关系**：board P-42 测到 ppoll 21k/s，QEMU 测到 SIGSEGV 环；需在板级补 `arm64_force_sig_fault` kprobe 才能判定是否同一机制。
- **CHR 5.6.3 内核的对应行为**：CHR 无 shell/kprobe，无法直接观测 GOT/信号；只能以 CLI 面判定。

---

## 8. 修复设计（仅针对已证实机制；禁止伪修复）

### 8.1 不作的事（红线）

- 不伪造 DELLINK/cmdDevRemove；不替 daemon 调 stop；不在内核里强改 FSM 状态/强制 close unit fd。
- 不通过修改官方二进制/官方 .mem 规避（PON R1/R4）；不改 T2a/T1 等官方对齐项来“碰运气”本故障。
- 不在根因未闭环前提出任何 ppp_generic/pppoe 行为补丁。

### 8.2 本波可支持的处置

1. **把 XG040G-PPP-LIFECYCLE-001 的机制描述更新为“用户态 SIGSEGV 崩溃环（0x8/0xa）+ libumsg siglongjmp 放大”**，并在 ledger note 中保留 CHR 官方基线（官方不挂）这一 parity 证据；不改变行的 E 状态（本波未写 ledger）。
2. **板级判别实验（下一上板波）**：在 #141 板级楔死窗口挂 `arm64_force_sig_fault`（sig/code/addr）与 `invoke_syscall`（scno，pid=ppp），判定是否同样出现 0x8/0xa 与 NR175 1:1；若同型，QEMU 机制上板成立；若不同型，board 另有 ppoll 变体，需分别登记。
3. **内核侧合法候选（仅有证据后）**：
   - 若 §9 证明 loader 的跨进程 GOT 落位在 6.18 上失败/被截断，则按 R-03/S-1 评估“使该写路径与 5.6.3 语义一致”的最小可回退补丁（不改 PPP 协议语义）。
   - 若证明 `SIOCGIFHWADDR`/netdev 注册窗口的错误返回是首因，则优先对齐官方懒注册/注销时序（T2a 已做；T1 可作为候选，但必须先有“ppp_release/DELLINK 确实发生”的证据）。
   - 若两者均不成立，本故障属于“官方用户态 loader × 6.18 语义”的配对缺陷，维持 documented-divergence，不强行修内核。

### 8.3 判别性下一步（实现波任务书）

1. **完整 GOT 扫描**（新建 `memread2`，单次 read 0x6f0）：在主 ppp / 新 ppp-worker 中各扫 `0xa5000–0xa56f0`，统计仍为 `0x00017ba0` 或 `0` 的槽；与 libc 导出表逐项对照，列出未落位符号集合。
2. **loader REA**：`/nova/bin/loader` corpus + libc 动态链接器路径；确认 JUMP_SLOT 是启动时自落位还是 loader 跨进程落位；定位 ioctl 槽被写 0 的代码点。
3. **跨进程写 kprobe**：在 ppp 启动/会话建立窗口挂 `access_process_vm`、`__arm64_sys_process_vm_writev`、`__arm64_sys_ptrace`，记录调用者 PID、目标地址、写入长度/返回值；与 5.6.3 行为对照（CHR 无 kprobe，可用官方内核 QEMU 配对或静态 REA 代替）。
4. **SIOCGIFHWADDR 差分**：在 ppp 首次调用 `0x89f0` 时记录 fd、ifname、返回值/errno（kprobe/`do_vfs_ioctl` 返回探针），对照 vendor 5.6.3 的 `dev_ifsioc` 行为；重点检查 server 角色懒注册窗口与 `dev->reg_state`。
5. **预落位诊断**（非修复）：用 ptrace 在会话建立前把 `0xa556c` 写成 libc ioctl 真地址，观察 setup 首故障是否消失、teardown 故障是否仍在——用于分离“PLT 落位”与“栈破坏”两条路径。
6. **板级 asff 探针**（见 8.2-2）。

---

## 9. 待证清单（显式）

| ID | 待证项 | 判别方法 | 影响 |
|---|---|---|---|
| U1 | ioctl JUMP_SLOT 为何在首次调用时为 0 | 完整 GOT 扫描 + loader REA + 跨进程写 kprobe | 决定是否存在可修的内核/loader 语义差 |
| U2 | `FUN_0006dc38` 的返回地址为何变为 0x8/0xa | 故障时栈 dump + 对 `0xa556c`/返回槽的写监视（硬件断点/PTRACE_POKE 监视） | 决定是否栈破坏/copy_to_user 问题 |
| U3 | board 是否同型 SIGSEGV 环 | 板级 `arm64_force_sig_fault` kprobe | 决定 QEMU 机制能否上板引用 |
| U4 | CHR 5.6.3 内核的 GOT/信号行为 | 官方内核 QEMU 配对（wp12l 路线）或 CHR 旁路观测 | parity 的机制级证据 |
| U5 | SIOCGIFHWADDR 在 server 角色的 5.6.3 vs 6.18 返回/errno | 内核探针 + vendor REA | U2 的子项 |
| U6 | `siglongjmp` 陈旧上下文的具体恢复值 | libumsg REA + 故障时 jmp_buf 内存 dump | 解释 0x8/0xa 的取值来源（放大器侧） |

---

## 10. 与既有判定的关系

| 旧判定 | 本波关系 |
|---|---|
| wp12i: parity boundary；候选 1（close 先于 state 9）UNPROVEN | **不推翻**；本波给出更上游的首故障（SIOCGIFHWADDR 路径的 0x0/0x8/0xa），候选 1 仍是“后续 stop 链未完成”的解释之一，但不再是唯一/最上游机制 |
| wp12m: 无可实现内核输入能解释楔死 | **不推翻**；本波把方向从“PPP 内核输入”转到“loader/PLT 与用户态崩溃放大器”，并排除 T2a/initrd |
| P-42: unit fd 不进 poll、ppp_release=0 | **保留为事实**；QEMU 中其原因是 daemon 处于信号环、事件循环不运行；board 的 ppoll 签名待 U3 判定 |
| wp12n: server stats panic 已修 | **不受影响**；本波 server 会话（RouterOS 官方 daemon，NCP-up 发 SNPMODE）未触发该 panic |
| Boot #42 行 E | **维持 E**（本波未写 ledger）；note 建议追加“用户态 SIGSEGV 环”机制与 CHR 官方干净基线 |

---

## 11. 证据与自检

### 11.1 证据清单

| 文件 | 内容 |
|---|---|
| `evidence/chr_official_server_teardown.json` | CHR 官方配对首轮完整 CLI 序列、活会话、teardown 与恢复 |
| `evidence/chr_official_server_teardown_repeat.json` | CHR 重复轮 |
| `evidence/qemu_wedge_timeline.txt` | 交付集 #141 canonical 时间线（t+1/t+10/teardown/TD 的 fault 计数与 CLI 超时） |
| `evidence/compat_setup_first_fault_pc0.txt` | setup 首故障 ptrace 信号停止点（PC=0、ip=0xa556c、LR=0x6dc88、r1=0x89f0） |
| `evidence/compat_first_fault_watch.txt` | server teardown 首故障（PC=0xa）与故障栈 dump |
| `evidence/compat_worker_first_fault_pc8.txt` | ppp-worker 首故障（PC=0x8、LR=0x6dc88、si_addr=0x8）逐字摘录 |
| `evidence/compat_got_runtime.txt` | ppp/worker 的 PLT/GOT 运行时读数（GOT[2]=0；ioctl 槽 0 → libc ioctl 真地址） |
| `evidence/compat_server_teardown_samples.json` | 交付集 teardown 12 s 超时 + 后续采样 |
| `evidence/compat_failed_session_wedge_snapshot.txt` | 早期“client 配到 mgmt 口”失败会话的楔死快照（SIGSEGV 0xa、fd、maps） |
| `rea/net_vtable_1a01a4.log` | net provider vtable 与消息方法 Ghidra 原始输出 |
| `rea/libumsg_300f8_decomp.log` | libumsg SIGSEGV handler / PLT0 区域 Ghidra 输出 |
| `rea/libc_100f4_decomp.log` | libc errno 助手区域 Ghidra 输出 + objdump 交叉核对 |
| `rea/ptrace_{probe,watch,follow}.c`、`rea/memread.c` | 诊断工具源码（静态 ARM32） |
| `rig/` | 自有 CHR/compat 启动脚本、`chr_login.py`、`chr_server_teardown.py`、`qemu_wedge_timeline.py`、`dbgq.py` |

### 11.2 自检

- **S-10**：0x8/0xa 的“谁写入”未证实，已列 U1/U2/U6；未把推断写成事实。
- **R-01/R-03**：未提出任何伪造 DELLINK/替 daemon 操作；内核改动建议以“先证据后补丁”为门。
- **R-06/RAM-only**：本波未上板、未碰继电器/flock/git/ledger；QEMU 实例按精确 PID 停止，host HTTP 精确 PID 停止，端口已释放。
- **S-5**：CHR 与 compat 均为自有实例；compat 无 bonding 预载。
- **凭据**：QEMU/CHR 测试口令仅用于本次 RAM-only 实例，未写入交付文本；证据 JSON 已对 `password=`/`user=` 做脱敏。
- **REA 纪律**：所有二进制结论先经 Ghidra/REA（corpus 或 headless 12.2）；objdump 仅作地址级交叉核对（§5.1、§5.2）。
- **已知观测边界**：CHR 无 guest shell/kprobe；board 本波未测 asff；QEMU TCG 时间尺度与真机不同（判定以事件顺序/计数/状态为准）。

### 11.3 SHA256SUMS

见同目录 `SHA256SUMS`（`sha256sum -c` 自校验，含本文件与全部证据/脚本）。
