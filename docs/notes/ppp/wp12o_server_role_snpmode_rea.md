# wp12o: 官方 RouterOS ppp 守护进程 server 角色 SNPMODE REA（Q1）+ uprobe 可行性（Q3）+ 内核符号表（Q4）

- 目标二进制：`/nova/bin/ppp`（RouterOS 7.26beta7），sha256 `5f88a4c80837629a93c93419a9fe55a99ba966f0825ca6d3ba7839c0e6bc93e5`
- 架构：ELF32 ARM EABI5（Ghidra/objdump on ax3lab）；VA = 文件偏移 + 0x10000，.text 0x19060-0x8d158
- 证据：`wp12o_rea_evidence/00..08`（编号同 wp12m 惯例）
- 前提事实（沿用 wp12m）：`FUN_0006c034` 是 `PPPIOCSNPMODE (0x4008744b)` 的唯一封装，通过 proto 对象 vtable 槽 13（偏移 0x34）分发；返回值在所有调用点被丢弃

---

## Q1：官方守护进程在 PPPoE server 角色下是否发送 SNPMODE？

### 结论

**条件性发送（CONDITIONAL — YES at NCP-up, NO at session setup）。**

- 会话建立（PADI 接受 → `FUN_0003426c`）、server linkUp（`FUN_00033e58` / 0x33e58）**不发** SNPMODE；
- server 角色的 SNPMODE 只会在会话的 **NCP 进入 up 状态之后** 由 NCP 回调路径发出：
  - **IPCP up `FUN_0008a5f8`：一旦到达即无条件发 `(0x21, PASS)`** —— 0x8a600-0x8a618 是函数入口后的前 8 条指令，SNPMODE 前无任何比较/分支；
  - IPv6CP up `FUN_00089724`：仅当 `FUN_0007e738(+0x3c,1)` 与 `FUN_0007e738(+0x48,1)` 均非零才发 `(0x57, PASS)`（0x8973c/0x89754 两处 `cmp/beq`）；
  - BCP up `FUN_000892c8`：打日志后发 `(0x31, PASS)`（0x892f8-0x89304），到达前提是 BCP FSM 打开。
- 另一条独立路径：**Iface vtable 槽 7 = `FUN_0007b368`（iface-up）**，在 client/server/slave/modem 四类 Iface vtable 中同一指针；其中 `(0x21, PASS)` 在 0x7b3dc 无条件（相对该函数），`(0x57, PASS)` 在 0x7b52c 受 .bss 全局开关 `DAT_000a64ad && DAT_000a64ac` 控制（0x7b498-0x7b4b4），`(0x281, PASS)` 在 0x7b620 受每协议选项字 `[proto+0xac]` 控制（0x7b4c8-0x7b4cc）。
- 拆除路径：Iface vtable 槽 20 = `FUN_0007a304`（all-drop），依次发 `(0x21,0) (0x57,0) (0x31,0) (0x281,0)`，然后走槽 0x3c。同样存在于 server/slave vtable。

**为什么 server 角色“迟发”**：server 会话对象（vtable 0x99a00 家族，非 Iface 类；PADI 接受 thunk 0x31848 → `FUN_0003426c`，AF_PPPOX connect thunk 0x2d780 → 0x33880，close thunk 0x2d2c8 → 0x337c4）只负责会话存在；一旦 linkUp（`FUN_00033e58`）创建 **server per-iface（type 0x12, PTR_FUN_00099720）** 与 **slave iface（type 0x12, PTR_FUN_0009914c）**，它们的 vtable 槽 7/13/16/20 与 client（type 0x13, PTR_FUN_00097b54）完全同构（见证据 05）。因此 SNPMODE 时机由 NCP 打开决定，与角色无关 —— 角色只决定“有没有会话走到 NCP-up”。

### 与 wp12m “8 个调用点” 的对账

本报告用完整扫描得到 **25 个槽-13 分发点**（证据 06 表）。其中：
- 8 个是 NCP up/wrapper 组（wp12m 当时统计的那一组；地址为 `ldr r3,[r3,#52]` 位置，`blx r3` 紧随其后）：`0x8a614 (0x21,1)`、`0x89774 (0x57,1)`、`0x89300 (0x31,1)`、`0x890d0 (0x281,1)`、`0x89114 (0x21,0)`、`0x89160 (0x31,1)`、`0x89184 (0x281,0)`、`0x8929c (0x57,0)`；
- 4 个在 `FUN_0007a304`（all-drop）；
- 3 个在 `FUN_0007b368`（iface-up）；
- 其余 10 个是 C++ 辅助/析构/OVPN/PPP-manager 相关函数（0x1ee90、0x24780/0x24794（经 0x98ca0 帧的包装桩）、0x48be4、0x7371c、0x73888、0x741fc、0x7b140、0x80a38、0x8155c），它们不是 ppp 传输层 Iface 的 SNPMODE 入口（obj 来源为 r5/r6/r9 等容器/管理器对象）。

### 置信度与反证条件

- 置信度：**高**（结构证据：vtable 指针逐字节比对 + 指令窗口；无一处依赖符号名）。
- 反证条件 1：若能在 server 角色下观测到 `PPPIOCSNPMODE` 发生在 PADI/PADS 完成之前（即 `FUN_0003426c`/`FUN_00033e58` 内或之前），则本结论被推翻；静态上这两个函数体内无槽-13 分发，直接 `bl 6c034` 亦不存在（证据 05 F 节）。
- 反证条件 2：若 server 会话在 NCP 未 up 时仍能发出 SNPMODE，则说明存在本报告未覆盖的第三种分发路径。
- **运行期一致性**：board12/13 的 official-to-official server wedge（PAP AuthAck 未发，见 wp12k §2.5）意味着会话**从未到达 IPCP-up**，因此 server 侧从未注册 netdev / 从未发 SNPMODE；这与 QEMU 中“外部 peer 在协商早期发数据帧 → dev->tstats 为空 → ppp_receive_nonmp_frame panic”的机制完全吻合（T2a 惰性 register_netdev 的窗口期正是 NCP-up 之前）。

---

## Q2：server 模式、任何 SNPMODE 之前的 RX，官方用户态是否依赖 vendor 5.6.3 `ppp_rcv` 的 reg_state 门？

**结论：不依赖，纯内核侧行为（daemon 侧不可见、不依赖该门）。**

- vendor 5.6.3 `ppp_generic.c` `FUN_00102bc8`（ppp_rcv）末尾：
  `if (*(char *)(*(long *)(param_1 + 0xf8) + 0x490) != 0) { …wake… }`，否则 `LAB_00102c00: kfree_skb(param_2)`（证据 04）。dev+0x490 即 netdev `reg_state`。
- 守护进程侧没有任何读取该状态的路径：SNPMODE 的返回值（ioctl 成败）在全部 25 个分发点被丢弃（wrapper 0x6c034 返回 bool，调用点 `blx` 后无 `cmp r0`），也没有任何 ioctl/getsockopt 读回注册状态。daemon 只发 SNPMODE，不感知内核是否已 register_netdev。
- 官方 daemon 侧不存在任何可见的依赖面：它既不能观测该门，也无法在该门关闭时改变行为。若 #140 T2a 惰性注册在 NCP-up 前放开数据面，守护进程行为不变；**该门的取舍完全留给 S-1 的内核语义决定，本报告不提出任何内核修改**。

---

## Q3：P-42 的 uprobe 可行性（FUN_00074850 状态==9 门 / thunk 0x2d2c8 的 close(AF_PPPOX)）

**结论：NO —— #140 内核没有 uprobe 设施，无法放置任何用户态 uprobe。**

证据链（证据 07）：

1. `# CONFIG_PERF_EVENTS is not set`（.config:262）→ `CONFIG_UPROBE_EVENTS` 依赖 `PERF_EVENTS`（kernel/trace/Kconfig:778-782）无法成立；
2. `CONFIG_UPROBES` 是 `def_bool n`（arch/Kconfig:182-184），仅 `select` 型开启，本构建无任何 select 者；
3. `kernel/trace/Makefile:104` `obj-$(CONFIG_UPROBE_EVENTS) += trace_uprobe.o` → `trace_uprobe.o` 不存在；
4. `System.map` 中唯一 uprobe 符号是 `ffffffc080074360 W __arm64_sys_uprobe`（sys_ni 桩）；
5. tracefs 的 `uprobe_events` 文件由 `trace_uprobe.c:1720` 的 fs_initcall 创建，未编译即不存在（trace.c:5515 的帮助文本也在 `#ifdef CONFIG_UPROBE_EVENTS` 内）。

因此 **不能** 在 `FUN_00074850`（FO 0x74850）或 thunk 0x2d2c8 上放置 uprobe；P-42 的“close(AF_PPPOX) 先于 state==9”排序观察必须走内核侧 kprobe（`ppp_release` / `ppp_disconnect_channel` / `close_fd`，见 Q4 表），或改用 fd 级 kprobe 方案。

（备查事实，尽管结论为 NO：`uprobe_events` 语法 `p[:[grp/]ev] /abs/path:offset [args]`，**没有 `pid=` 字段**；用户进程过滤用事件过滤字段 `common_pid` 或 `/sys/kernel/tracing/set_event_pid`。`/nova/bin/ppp` 运行于 initramfs tmpfs，但 tmpfs inode 生命周期不是障碍——设施缺失才是。）

---

## Q4：#140 内核符号表（板端探针套件权威表）

### vmlinux（System.map）

| 符号 | 地址 | 类型 | kprobe 可挂 | 说明 |
|---|---|---|---|---|
| close_fd | ffffffc0802a9570 | T | 是 | 非内联 |
| __close_fd | — | — | — | 不存在（已并入 close_fd） |
| ksys_read | ffffffc08028086c | T | 是 | |
| __arm64_sys_read | ffffffc080280948 | T | 是 | |
| do_sys_poll | ffffffc08029c528 | t (local) | 是 | 本地 text 符号在 kallsyms 中仍可见 |
| do_epoll_wait | ffffffc0802e6e60 | t (local) | 是 | |
| __arm64_sys_epoll_wait | ffffffc0802e87e0 | T | 是 | |
| ep_poll | — | — | — | 已内联进 do_epoll_wait |
| put_unused_fd | ffffffc0802a8568 | T | 是 | |
| fdget | ffffffc0802a8624 | T | 是 | |

### ppp_generic.ko（556784 B，Dec 2 22:08）

| 符号 | 模块内偏移 | 绑定 | kprobe 可挂 |
|---|---|---|---|
| ppp_release | 0x1b50 | LOCAL | 是（`p:ppp_rel ppp_generic:ppp_release`） |
| ppp_disconnect_channel | 0x1c44 | LOCAL | 是 |
| ppp_unregister_channel | 0x236c | GLOBAL | 是 |
| ppp_input | 0x4b00 | GLOBAL（EXPORT） | 是（pppoe.ko 引用） |
| ppp_input_error | 0x4e08 | GLOBAL | 是 |
| ppp_release_channel_free | 0x1a0 | LOCAL | 是（辅助） |

### pppoe.ko（227952 B，Dec 1 20:29）

| 符号 | 模块内偏移 | 绑定 | kprobe 可挂 |
|---|---|---|---|
| pppoe_rcv_core | 0x1050 | LOCAL | 是 |
| pppoe_rcv | 0xeac | LOCAL | 是 |

### 附注

- `CONFIG_KALLSYMS_ALL` 未开（.config:253）：/proc/kallsyms 只有 text 符号，但**本地 FUNC text 符号仍在其内**；模块符号用 `MOD:SYM` 形式。
- `CONFIG_KPROBES=y`、`CONFIG_KPROBE_EVENTS=y`、tracefs 可用（`kprobe_events`）；`register_kprobe ffffffc080123864`、`trace_probe_create ffffffc08015c4f0`、`kprobe_events_ops ffffffc080a25d10`。

---

## 交付物

- `wp12o_server_role_snpmode_rea.md`（本文件）
- `wp12o_rea_evidence/00_index.txt`
- `wp12o_rea_evidence/01_snpmode_dispatch_sites.txt`
- `wp12o_rea_evidence/02_handler_disassembly.txt`
- `wp12o_rea_evidence/03_server_role_control_flow.txt`
- `wp12o_rea_evidence/04_vendor_ppp_rcv_regstate_gate.txt`
- `wp12o_rea_evidence/05_iface_role_matrix.txt`
- `wp12o_rea_evidence/06_ncp_up_handlers.txt`
- `wp12o_rea_evidence/07_kernel_uprobe_config.txt`
- `wp12o_rea_evidence/08_kernel_symbol_table.txt`

### 交付物 sha256（2026-12-02 计算）

```
b26f424a8cc9d8b342b8f9190e6a7444840a4cb2d47b05deb29fc41ed10db079  wp12o_server_role_snpmode_rea.md  (自指哈希：插入本段前的文件哈希；最终以 SHA256SUMS.wp12o 为准)
0f8e96f9c29db70e834f9b3456ab8c3b0166696ed0417673ec193ae1aa62a8e0  wp12o_rea_evidence/00_index.txt
d289d4d3feaf558633a433cf1a13d0a0c0ee90a1ac7ceb02b8322077502f5734  wp12o_rea_evidence/01_snpmode_dispatch_sites.txt
2277003123c150d3329a4c8ef13df7c195de0003f9616d1150d330190524cbde  wp12o_rea_evidence/02_handler_disassembly.txt
ffef805f9cbb83cea7d44fffc954c2cceede6be14690cee1103a5ccdb7cb268b  wp12o_rea_evidence/03_server_role_control_flow.txt
643c7be84ded0deef25e4060500a194495b179accb4cb99f813529bd9050f37c  wp12o_rea_evidence/04_vendor_ppp_rcv_regstate_gate.txt
f1f68efb4a15e8d15cd252f1f23e7f53e97941b6b3441c0f3375d7a7e3c2d279  wp12o_rea_evidence/05_iface_role_matrix.txt
b550cf6b66b67a470d5a3cff9df16474e1945a81a0fde2d18579e8547eb7464a  wp12o_rea_evidence/06_ncp_up_handlers.txt
3b811c76a2c9c42485554b937e7c532480d2ca6c73ab7b811042fb03d9aa34d9  wp12o_rea_evidence/07_kernel_uprobe_config.txt
5f1413666fe731303ac33133a8b907ec12400dd8bf83f77c50c74a30d4c2c491  wp12o_rea_evidence/08_kernel_symbol_table.txt
```

注：本 md 在写入上表后哈希会改变；以 `SHA256SUMS.wp12o` 为准（同目录，最终哈希）。
