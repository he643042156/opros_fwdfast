# wp12s10 — XG040G-PPP-LIFECYCLE-001 内核侧触发器定位：SIOCGPPPSTATS 76 B 覆写 44 B 数据区（GOT/PLT 假说证伪）

- 波次：wp12s10-got / 2026-12-04（服务器 ax3lab；自有 QEMU 实例；未上板、未碰 flock/git/ledger 写）
- 目标：定位 P-42 / `XG040G-PPP-LIFECYCLE-001` 的内核侧触发器；S-10（先证据、未证实一律 待证）
- 权威输入：`$S/ppp_lifecycle/wp12s10_ppp_lifecycle_wedge_rea.md`
  （sha256 `77bc67abb82ce6a50c6365adbc1e9abd975b868f24840565ce725991d9b17f4b`）+ 其 `evidence/`、`rea/`、`rig/`
- 交付目录：`$S/ppp_lifecycle/`（`$S=/home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod/realdevice_merge/staging/wp12`）
- 本波约束：S-10；R-01/R-03（官方二进制语义唯一）；S-5（QEMU 先验）；不实施修复（仅设计）；未证实一律 待证

---

## 0. 结论速览

| 项 | 结论 | 证据 |
|---|---|---|
| **内核侧触发器** | **CONFIRMED**：`SIOCGPPPSTATS`（0x89f0，`SIOCDEVPRIVATE+0`）在 6.18 侧把 **76 B** 的 `struct ppp_stats` 拷入官方 ppp 守护进程 `FUN_0006dc38` 的 **44 B** `ifr_data` 数据区，越过数据区写穿到该函数栈帧保存的 `r4/r5/r6/LR`；这些字节是 `vjstat` 字段（静默链路上全 0），于是 `0x6dcbc pop {r4,r5,r6,pc}` 把 **PC=0** 弹出，触发 SIGSEGV | §5、§7；`evidence2/module_compare/`、`evidence2/runtime/canary_rerun_raw.txt`、`evidence2/runtime/frame_run1_verbatim.txt` |
| **官方 5.6.3 对照** | 官方 7.26beta7 arm64 NPK 的 `ppp_generic.ko`（sha256 `970e0d34…`）对 `SIOCGPPPSTATS` 只拷 **44 B**（`0x2ff8 mov x2,#0x2c`），`ppp_get_stats` 也只 memset 44 B；与守护进程 44 B 数据区**精确匹配**，故 CHR 官方基线干净 | `evidence2/module_compare/official_disasm.txt` |
| **我方 6.18 模块** | 交付模块 `ppp_generic.ko`（sha256 `8d580091…`，与 wp12s10 交付集同哈希）拷 **76 B**（`0x37ec mov x2,#0x4c`），`ppp_get_stats` memset 76 B；源自 GPL 5.6.3 源树的 `struct ppp_stats`（76 B）语义 | `evidence2/module_compare/ours_disasm.txt`；`$S/board25_wp12c42/build/initrd-qemu-combined-gate.cpio` |
| **确定性复现（内核契约）** | 自建 ppp unit + `PPPIOCSNPMODE` 懒注册 netdev 后，用与守护进程相同的 76 B 帧调 `SIOCGPPPSTATS`：返回 0，数据区后 32 B（canary `0xAA`）被改写为 0，写止于 `+0x6b`（= 76 B）；`SIOCGPPPCSTATS` 仍为 80 B | §5.4；`evidence2/runtime/canary_rerun_raw.txt` |
| **确定性复现（守护进程）** | ptrace 在 `0x6dc84`（`bl ioctl@plt`）与 `0x6dcbc`（`pop {r4,r5,r6,pc}`）断点：`r0=8`、`r1=0x89f0`；ioctl 成功（`r0=1`）；GOT 槽 `0xa556c` 为**有效 libc ioctl 地址**（`f7cdcc68`），不是 0；单步 pop 后 **PC=0**、`r4=r5=0`；首 SIGSEGV `PC=0 LR=0x6dc88 r4=r5=0`；随后 libumsg `siglongjmp` 放大为 `PC=8 LR=f7cd20f4 r4=0x3f r5=9` 环 | §5.5、§7；`evidence2/runtime/frame_run1_verbatim.txt` |
| **GOT[2] 时间线（中心问题）** | **从 exec 起就是 0，且从不使用**：ppp 的 `PT_INTERP=/lib/libc.so` 是 **musl**；musl 全量 eager 重定位，不建立 PLT0 解析器槽。exec 时刻（ppp entry `0x19060`）实测 `GOT[0..3]=0xa4efc,0,0,f7e09e60`，441 个 `R_ARM_JUMP_SLOT` 无一保留 `0x17ba0`（`plt0=0`）；ioctl 槽已是真地址。运行期崩溃 worker 扫描同型（zero=4：GOT[1]、GOT[2]、两个弱未定义符号） | §2、§3；`evidence2/runtime/exec_got_raw.txt`、`evidence2/runtime/got_worker803_raw.txt` |
| **loader 侧** | `/lib/libc.so` = musl（sha256 `602fce64…`，247,428 B），与官方 NPK 的 `/lib/libc.so` 逐字节一致；`_dlstart 0x34b24 → __dynlink 0x11e14 → reloc_all(FUN_20ee8) → do_relocs(FUN_20cf8)`；代码从不写 GOT[1]/GOT[2]（ppp 也无任何重定位指向 `0xa5004/0xa5008`）⇒ 旧“loader/PLT 落位缺口/跨进程预落位”候选 **ELIMINATED** | §3；`evidence2/rea/`、`rea2/loader_all/` |
| **故障 PLT 槽** | `0xa556c` = `R_ARM_JUMP_SLOT ioctl`（`.rel.plt` 第 344 项）；运行期在调用点/尾声均为有效值；**故障不是 PLT 跳 0** | §4；`evidence2/rea/ppp_plt0_objdump.txt` |
| **请求号更正** | `0x89f0` = `SIOCGPPPSTATS`（`SIOCDEVPRIVATE+0`），**不是** `SIOCGIFHWADDR`（0x8927）；旧报告的名称错误 | §5.1；`include/uapi/linux/ppp-ioctl.h:119` |
| **放大器** | libumsg SIGSEGV handler（ELF `0x300f8`）无条件 `siglongjmp` 到陈旧全局 jmp_buf；首故障不在 safe-read 内 ⇒ 恢复出 PC=8/0xa 的永久环（~900 次/s） | 既有 `rea/libumsg_300f8_decomp.log`；本波运行期环证据 |
| **修复判定** | 唯一必要且最小的修复是**内核侧对齐官方二进制**：`SIOCGPPPSTATS` 只拷 `sizeof(struct pppstat)`=44 B。不改官方用户态/二进制，不伪造事件；可回退 | §9 |

**一句话**：不是 PLT/GOT，也不是 SIOCGIFHWADDR。官方 ppp 守护进程用 44 B `ifr_data` 收 `t_stat`，而我们的 6.18 `ppp_generic.ko`（沿用 GPL 源树的 `struct ppp_stats` 语义）拷了 76 B，把守护进程栈帧里保存的 `r4/r5/r6/LR` 覆盖成 VJ 统计的 0；`pop {r4,r5,r6,pc}` 跳到 0 后由 libumsg 的 `siglongjmp` 放大成常驻崩溃环。官方 5.6.3 模块只拷 44 B，故 CHR 干净。

---

## 1. 方法与实例身份

| 项 | 值 |
|---|---|
| 服务器 | ax3lab；一律 `ssh -F C:/Users/hwb/.ssh/config ax3lab` |
| REA | 服务器端 Ghidra 12.2（`rea` 6.10.1 CLI，`--provider ghidra`）；loader 反编译语料 `$S/ppp_lifecycle/rea2/loader_all/`（1163 函数）；objdump 仅作 REA 后的指令级交叉核对并明确标注 |
| 本方 QEMU | kernel #141 `Image.gz` sha256 `6b8e4630…`；initrd `initrd-qemu-combined-gate.cpio` sha256 `f5933116…`（113,585,728 B）；DTB `7c1859f6…`；QEMU 8.2.2；2 vCPU/2 GiB；ether1/ether2 同一 `hubid=8` 内部 L2 线；ether3 slirp 管理网 |
| 实例 | 自有 QEMU（gdbstub 端口 24223；SSH 24294、dbgsh 24222、HTTP 24290、TELNET 24293、WIN 24291）；按 `qemu.pid` 精确 PID 停止；脚本 `rig2/start_got_qemu.sh` |
| 预载 | `ros.insmod=/packet_hook.ko,/xt_misc.ko`；**无 bonding 预载** |
| 用户态注入 | 自编译静态 ARM32 工具：`memread2`（GOT 扫描）、`ppp_frame_probe`（全线程 ptrace + `BKPT` 断点 + 单步）、`ppp_exec_got`（chroot `/ros` 下 fork/exec 官方 ppp，entry `0x19060` 捕获 GOT）、`ppp_stats_canary`（内核契约 canary）；经 host HTTP（10.0.2.2:18091）入 guest；均只读/观测，不改官方二进制 |
| 清场 | QEMU 按精确 PID 停止；host HTTP 按 PID 停止；端口 24223/24294/24222/24290/24291/24293/18091 全部释放（见 §11） |

诊断工具源码：`rig2/*.c`；运行日志：`evidence2/runtime/`。

---

## 2. 实验 1：GOT[2] 时间线（中心问题）

### 2.1 exec 时刻（官方 ppp + 官方 musl loader，6.18 内核）

方法（`rig2/ppp_exec_got.c`）：fork → child `PTRACE_TRACEME` → `chroot("/ros")` → `execve("/bndl/ppp/nova/bin/ppp","ppp")`；父进程在 exec-stop 后于 `0x19060`（ppp entry）写 `BKPT 0xe1200070`，continue；命中后恢复原指令，用 `/proc/pid/mem` dump GOT。

实测（`evidence2/runtime/exec_got_raw.txt`，2026-12-04 21:29Z 左右，实例 pid 3097827）：

```
EXEC_STOP pc=f7eb1b24 sp=ffbe2030 lr=00000000 (interpreter entry)
BP_ENTRY=00019060 orig=e3a0b000
STOP sig=5 pc=00019060 lr=f7e8aefc sp=ffbe2030
GOT 000a4efc 00000000 00000000 f7e09e60 (GOT[0..3])
GOT_IOCTL 0xa556c=f7e97c68
GOTSCAN len=1776 words=444 zero=4 plt0=0
DONE hit=1
```

解读：

- `GOT[0]=0xa4efc`（`&_DYNAMIC`，文件初值）；`GOT[1]=0`、`GOT[2]=0`；`GOT[3]=f7e09e60`（首个 `.rel.plt` 槽已落位）。
- `GOT_IOCTL 0xa556c=f7e97c68`；libc base = `f7e7d000`，`+0x1ac68` 正是 musl 的 `ioctl`（见 §3.4/§4）。
- `GOTSCAN`：444 字（GOT[0..2] + 441 `JUMP_SLOT`），`plt0=0`（**没有任何槽保留文件初值 `0x17ba0`**），`zero=4`；运行期同型扫描确认这 4 个 0 槽是 GOT[1]、GOT[2] 与两个弱未定义符号（见 2.2）。
- 结论：**GOT[2] 在 loader 刚结束时就是 0，不是运行期被清零**；同时所有懒绑定槽已经被**预先**写好——本用户态根本不走 PLT0/`GOT[2]` 解析路径。

### 2.2 运行期（真实守护进程，崩溃环中）

`memread2 <ppp-worker pid> 0xa5000 1776`（`evidence2/runtime/got_worker803_raw.txt`）：

```
MEM 000a5000 000a4efc 00000000 00000000 f7bc0e60
ZERO 000a5004
ZERO 000a5008
ZERO 000a5464
ZERO 000a5484
SUMMARY base=000a5000 len=1776 words=444 zero=4 plt0=0
MEM 000a5560 f7b19ba0 f7b1b0ac f7b16dcc f7c4ec68
```

- `0xa5004/0xa5008` = GOT[1]/GOT[2]=0；`0xa5464/0xa5484` = `__deregister_frame_info/__register_frame_info`（ppp 中的弱未定义符号，**合法解析为 0**）。
- `0xa556c`（ioctl 槽）= `f7c4ec68`（libc base `f7c34000`+`0x1ac68`），与 exec 时刻同型。
- 运行期与 exec 时刻的 zero 集合/计数完全一致 ⇒ **没有运行期写者把 GOT[2] 或任何槽清零**。

### 2.3 谁写 GOT[1]/GOT[2]？

- ppp 的全部 453 条重定位中，没有任何一条的 `r_offset` 指向 `0xa5004/0xa5008`；`.rel.plt` 的首个槽是 `0xa500c`（readelf 交叉核对）。
- musl 的 `do_relocs`（REA `FUN_00020cf8`）只在重定位表给出的 `r_offset` 上写；`reloc_all`（REA `FUN_00020ee8`）不设置解析器槽（§3）。
- 结论：GOT[2]=0 是 **musl 设计**（无 lazy binding），从未被写、也从未被使用。任务书的候选 (a) “loader 从未填 PLT 解析器槽”为真，而且这不是缺陷。

### 2.4 对旧证据的修订

旧报告 §5.4 的“setup 首故障时 ioctl 槽 `0xa556c` 为 0，随后变为真地址”在本波不可复现：运行期探针在 `0x6dc84`（调用前）与 `0x6dcbc`（返回后）读到的 `0xa556c` **都是有效 libc ioctl 地址**（运行期 worker 为 `f7cdcc68`，libc base `f7cc2000`；可由随后的环 `LR=f7cd20f4=base+0x100f4` 交叉验证）。旧读数很可能是 attach 读到别的上下文/重定位完成前的瞬时值，或对 `ip` 寄存器的误读。按 S-10 以本波证据为准：**故障不在 GOT 槽**。

---

## 3. 实验 2：loader REA（R-07）

### 3.1 身份与 PT_INTERP

- ppp：ELF32 ARM EABI5，ET_EXEC，base `0x10000`，entry `0x19060`；`PT_INTERP = /lib/libc.so`（readelf 交叉核对）。
- 镜像内 `/ros/lib/libc.so`：ELF32 ARM ET_DYN，247,428 B，sha256 `602fce64b23fb92598f98855159fae31369a55dd05498d2f7b664e0362e76f55`；**与官方 7.26beta7 arm64 NPK 的 `/lib/libc.so` 逐字节一致**（同一 sha256）。
- 该 libc 是 **musl**：字符串 `"musl libc\nVersion %s\nDynamic Program Loader"`；符号表含 `_dlstart 0x34b24`、`__dynlink 0x11e14`（REA/objdump）。
- 结论：CHR 与本方使用**同一个 32 位 musl loader**；“loader 二进制不同”不成立。

### 3.2 启动路径（REA）

- `_dlstart`（`0x34b24`，符号表 + objdump 交叉核对）：`ldr r0,[sp]`（argc）、`add r1,sp,#4`（argv）、`bl __dynlink`、取回 entry 后 `bx`/`moveq pc,r1` 跳转；本波运行期 exec-stop 的 `pc=f7eb1b24`（libc base+`0x34b24`）与 ppp entry stop 的 `pc=0x19060` 完整复现该转移。
- `__dynlink`（`0x11e14`，REA 伪代码 `evidence2/rea/loader_dynlink_0x11e14.json`）：解析 env/auxv（`LD_LIBRARY_PATH/LD_PRELOAD`），建立主 dso 与依赖，调用 `reloc_all`，TLS 初始化，返回 `local_9c`（主程序 entry）。
- `reloc_all`（`FUN_00020ee8`，REA `evidence2/rea/loader_reloc_all_0x20ee8.c`）：对每个未重定位 dso，解析 `DT_REL/DT_RELA` 与 `DT_JMPREL`，分别调用 `do_relocs`，最后 `mprotect` RELRO。
- `do_relocs`（`FUN_00020cf8`，REA `evidence2/rea/loader_do_relocs_0x20cf8.c`）：符号查找 `FUN_000204bc`；对 ARM `R_ARM_JUMP_SLOT` 走通用写回 `*(int *)(base + r_offset) = value`；强未定义符号查找失败时打印 `Error relocating %s: %s: symbol not found` 并**跳过写**（保留文件初值 `0x17ba0`）；弱未定义符号写 0。musl 没有 PLT0 解析器初始化代码。

### 3.3 为什么本用户态不需要 GOT[1]/GOT[2]

musl 对 `DT_JMPREL` 做**全量 eager 重定位**，进程 entry 之前所有 `JUMP_SLOT` 都已写好；PLT0/`GOT[2]` 只是链接器留下的 ABI 壳，永不被执行。因此 `GOT[2]=0` 是正常状态。

### 3.4 交叉验证

- `libc.so` 的 `ioctl` 在 `0x1ac68`（REA `evidence2/rea/libc_ioctl_0x1ac68.json`；objdump 显示直接 `svc #0x36` 系统调用，无间接跳转）。
- 运行期各进程的 `0xa556c` 值减去 libc base 均为 `0x1ac68`（exec：`f7e97c68-f7e7d000`；worker：`f7c4ec68-f7c34000`；案 1：`f7cdcc68-f7cc2000`）。

**判定**：loader 侧无缺陷；旧候选“loader/PLT 落位缺口、跨进程写预落位”**排除**。

---

## 4. 实验 3：故障 PLT 槽 `0xa556c` 的解析

- `readelf -r`（标注为交叉核对）：`000a556c 00009316 R_ARM_JUMP_SLOT ioctl`（`.rel.plt` 偏移 `0xa556c-0xa500c` = 0x560，第 344 项/0 基）。
- ioctl PLT 桩（objdump，`evidence2/rea/ppp_plt0_objdump.txt`）：
  ```
  18bd4 <ioctl@plt>:
    add ip, pc, #0, 12
    add ip, ip, #0x8c000
    ldr pc, [ip, #0x990]!    ; ip = 0xa556c; pc = *(0xa556c)
  ```
  只有 `*(0xa556c)==0` 时才会出现 `PC=0`、`LR=0x6dc88`、`ip=0xa556c`。
- 但运行期探针在 `0x6dc84` 调用前与 `0x6dcbc` 返回后读 `0xa556c` 均为 `f7cdcc68`（有效 libc ioctl）；且 `GOTSCAN plt0=0`。
- 因此**旧“槽=0”解读被推翻**；`PC=0` 是函数尾声从被覆写的栈槽弹出的返回地址（§5、§7），不是 PLT 槽。

---

## 5. 实验 4：`SIOCGPPPSTATS` 契约差分（本波核心）

### 5.1 请求号更正：0x89f0 是 `SIOCGPPPSTATS`

- `include/uapi/linux/ppp-ioctl.h:119`：`#define SIOCGPPPSTATS (SIOCDEVPRIVATE + 0)`；`SIOCDEVPRIVATE=0x89F0`（`sockios.h:167`）。`SIOCGIFHWADDR` 是 `0x8927`。
- 运行期：`CALL ... r0=00000008 r1=000089f0`（fd=8，`SIOCGPPPSTATS`）；fd 由 `FUN_0006da28` 的 `socket(2,2,0)`（AF_INET/SOCK_DGRAM）提供；`FUN_0006dc38` 把 `ifname` 拷入 `ifr_name` 后发该 ioctl。
- 内核路径（两版同构）：`sock_ioctl`/`compat_sock_ioctl_trans → dev_ioctl → dev_ifsioc → ppp_net_siocdevprivate (6.18) / ppp_net_ioctl (5.6.3)`。6.18 的 compat 入口 `get_user_ifreq()` 正确取出 32 位 `ifr_data`；运行期 canary 与守护进程均证明该路径可达。

### 5.2 守护进程侧栈帧（REA + objdump）

`FUN_0006dc38`（REA `bndl__ppp__nova__bin__ppp/functions/0x6dc38.c`；objdump `evidence2/rea/ppp_fun6dc38_objdump.txt`，0x6dc38–0x6dcbf）：

```
0x6dc38 push {r4,r5,r6,lr}          ; S1 = S-16, 保存 r4@S1,r5@S1+4,r6@S1+8,lr@S1+12
0x6dc44 sub  sp, sp, #0x50          ; S2 = S-96
0x6dc54 memset(sp+4, 0, 0x4c)       ; 76 B 局部区 B=S2+4 .. B+0x4b
0x6dc70 str  r3,[sp,#0x14]          ; ifr_data = S2+0x24 = B+0x20
0x6dc80 movw r1, #0x89f0            ; SIOCGPPPSTATS
0x6dc84 bl   ioctl@plt              ; LR=0x6dc88
0x6dc88 cmp  r0,#0 ; 成功则读取 B+0x24/+0x2c/+0x38/+0x40
0x6dcb8 add  sp, sp, #0x50
0x6dcbc pop  {r4,r5,r6,pc}
```

- 守护进程的数据区只有 `B+0x20 .. B+0x4b` = **44 B**；它读取的四个 32 位字段位于 `B+0x24/+0x2c/+0x38/+0x40`，对应 vendor `struct pppstat` 的 `ibytes@4, ipackets@12, obytes@24, opackets@32`。
- 保存寄存器区：`r4@B+0x4c`、`r5@B+0x50`、`r6@B+0x54`、`LR@B+0x58`。若内核从 `B+0x20` 拷 76 B（到 `B+0x6b`），则：
  - `r4` = 拷贝偏移 44 = `vj.vjs_packets`
  - `r5` = 48 = `vjs_compressed`
  - `r6` = 52 = `vjs_searches`
  - **`LR` = 56 = `vjs_misses`**（静默链路上为 0）

### 5.3 官方模块 vs 我方模块（决定性的二进制差分）

官方 7.26beta7 arm64 NPK `ppp_generic.ko`（sha256 `970e0d3458c031ec76b51b666649e9f87cf9656fc8a57201cedcbdd910d0e77c`，`evidence2/module_compare/official_disasm.txt`）：

```
ppp_net_ioctl 0x2fb4 ...
 0x2ff0 add x0, x19, #0x880        ; ppp
 0x2ff4 bl  ppp_get_stats
 0x2ff8 mov x2, #0x2c              ; 44 B
 0x2ffc add x1, sp, #0x20
 0x3000 mov x0, x20                ; ifr_data
 0x3004 bl  copy_to_user
ppp_get_stats 0x65c:
 0x660 mov x2, #0x2c               ; memset 44 B
 0x664 ...
 0x684 str w0,[x3,#12] ; 0x690 str w0,[x3,#16] ; 0x698 str w0,[x3,#4]
 0x6a0 str w0,[x3,#32]; 0x6ac str w0,[x3,#36]; 0x6b4 str w0,[x3,#24]
```

我方交付模块 `ppp_generic.ko`（sha256 `8d580091571923bb89cbd9ab0d2e336f3a6b9e060a80cb44c72fdd3ebdbbfaa5`，`evidence2/module_compare/ours_disasm.txt`）：

```
ppp_net_siocdevprivate 0x3740 ...
 0x378c bl  ppp_get_stats
 0x37ec mov x2, #0x4c              ; 76 B  <-- 关键差异
 0x37f4 bl  __arch_copy_to_user
ppp_get_stats 0x1e0:
 0x1e4 mov x2, #0x4c               ; memset 76 B
```

- 源码出处：GPL 5.6.3 源树 `/home/free/ros-work/linux-5.6.3/drivers/net/ppp/ppp_generic.c:1345` 的 `ppp_net_ioctl` 使用 `struct ppp_stats stats; copy_to_user(addr,&stats,sizeof(stats))`（76 B）；我方 6.18 移植沿用同一语义。**官方运行模块与 GPL 源树在此函数上不一致**（官方二进制是 44 B 的 `struct pppstat` 语义）。这是本波找到的唯一触发差分。
- 值得注意：交付 initrd 内同时存在**官方 5.6.3 模块原件** `ros/bndl/ppp/lib/modules/5.6.3/kernel/drivers/net/ppp/ppp_generic.ko`（sha256 亦为 `970e0d34…`，与 NPK 一致），但运行 rootfs 实际加载的是 `ros/lib/modules/6.18.60/.../ppp_generic.ko`（`8d580091…`）。即“官方 44 B 二进制就在镜像里、但未被使用”。
- 结构体尺寸（UAPI，两树一致）：`struct pppstat=44`，`struct vjstat=32`，`struct ppp_stats=76`；`struct ppp_comp_stats=80`（`SIOCGPPPCSTATS` 两版都是 80 B）。

### 5.4 确定性内核契约实验（canary）

`rig2/ppp_stats_canary.c`：`/dev/ppp` + `PPPIOCNEWUNIT` → `PPPIOCSNPMODE`（T2a 懒注册，netdev 名为 `ppp<unit>`）→ 以与守护进程相同的 76 B 帧（`ifr_data=frame+0x20`，前 44 B 清零，其后 0xAA canary）调 `SIOCGPPPSTATS`。实测（`evidence2/runtime/canary_rerun_raw.txt`）：

```
NEWUNIT unit=2
SNPMODE ok ifname=ppp2
BEFORE data[0x20..0x80):
  ... 00*48 ... aa aa ...
SIOCGPPPSTATS ret=0 errno=0 Success
AFTER  data[0x20..0x80):
  00 00 ... (到 0x6b 全 0) ... aa aa aa aa   <-- 0x6c..0x7f 仍是 canary
```

- 写范围 = `[0x20,0x6b]` = **76 B**；44 B 数据区之后的 32 B 被内核写 0。
- `SIOCGPPPCSTATS` 控制组仍为 80 B（未越界）。
- 结论：**在 6.18 + 我方模块上，`SIOCGPPPSTATS` 的 76 B 覆盖是确定性的，与守护进程的线程/时序无关**。

### 5.5 守护进程运行期复现（首故障逐寄存器）

`ppp_frame_probe`（静态 ARM32，`PTRACE_ATTACH` 目标全部线程，`BKPT` 于 `0x6dc84/0x6dcbc`，单步跨过断点）在会话建立时捕获 ppp-worker（pid 5764）（`evidence2/runtime/frame_run1_verbatim.txt`）：

```
CALL ... r0=00000008 r1=000089f0 r2=... ; GOT_IOCTL 0xa556c=f7cdcc68
CALL STEP_STOP sig=5 pc=00018bd4 lr=0006dc88 r0=00000008   ; 进入 ioctl@plt
EPI  ... pc=0006dcbc lr=0006dc88 r0=00000001 ...            ; ioctl 成功，r0=1
EPI GOT_IOCTL 0xa556c=f7cdcc68                              ; 槽仍有效
EPI STEP_STOP sig=5 pc=00000000 lr=0006dc88 r0=00000001     ; 单步 pop 后 PC=0
SIGSEGV pc=00000000 lr=0006dc88 r4=00000000 r5=00000000 si_code=1 si_addr=00000000
SIGSEGV pc=f7ceebb8 lr=00000004 ...                         ; siglongjmp 内部
SIGSEGV pc=00000008 lr=f7cd20f4 r4=0000003f r5=00000009 si_addr=00000008   ; 永久环
```

- ioctl 是**成功**的（r0=1），不是错误返回驱动的新代码路径；故障由**内核写内存的副作用**（76 B 覆盖）造成。
- 单步 `pop {r4,r5,r6,pc}` 后 PC=0、r4=0、r5=0，与“保存的 `vjs_packets=0, vjs_compressed=0, ..., vjs_misses=0`”完全一致（§5.2 偏移）。
- 首 SIGSEGV 的 `PC=0 / LR=0x6dc88 / r4=r5=0` 与旧报告 `compat_setup_first_fault_pc0.txt` 的形态**逐字段一致**；随后的 `PC=8 / LR=f7cd20f4 / r4=0x3f / r5=9` 与旧报告 worker 首停形态一致（同一放大器）。
- 直接栈字 dump 在本轮因停止点 `/proc/pid/mem` 读取失败未取得（`STACK_READ_FAIL`）；已加入 `PTRACE_PEEKDATA` 回退（本波第二次运行因 watch 窗口错过首故障，未再取得）。但单步 pop 的结果（PC=0、r4=r5=0）已是保存槽值的直接行为证据。

### 5.6 CHR 官方基线为何干净

CHR 官方 5.6.3 模块对同一 44 B 数据区只拷 44 B（§5.3），恰好填满守护进程的数据区，不触碰保存寄存器，故会话建立、teardown、CLI 全部正常。**这是 CHR-vs-本方差异的完整内核侧解释**。

---

## 6. 实验 5：跨进程写检查

- 旧候选“RouterOS loader 用跨进程写（ptrace/process_vm_writev）预落位 GOT，6.18 时序差异留下未落位槽”：
  - ppp 的 `JUMP_SLOT` 全部由 musl 在进程内 eager 重定位完成（§2/§3）；
  - 无任何重定位指向 GOT[1]/GOT[2]；loader 无写这两槽的代码；
  - exec 时刻 GOT 已全量落位、`GOT[2]=0` 是设计值；运行期 GOT 扫描同型。
- 真正的写者是**内核 `copy_to_user`**，写向**当前进程自己的栈**（`ifr_data` 指向调用线程栈帧），不需要、也没有跨进程写。
- 判定：跨进程写候选 **ELIMINATED**。QEMU gdbstub 的 watchpoint 实验因此不再是必要判据（工具链已就绪，见 §11 备注）。

---

## 7. 首故障机制链（CONFIRMED）

1. PPPoE 会话建立 → ppp/ppp-worker 执行 `FUN_00074444`（“PPP authenticated”）→ `FUN_0006dc38`。
2. `FUN_0006dc38` 在 76 B 栈缓冲区构造 `ifreq`：`ifr_name=PPP接口名`，`ifr_data=B+0x20`；发 `ioctl(fd, SIOCGPPPSTATS=0x89f0, B)`。
3. 6.18 内核 `ppp_net_siocdevprivate` 调 `ppp_get_stats`（76 B `struct ppp_stats`）后 `copy_to_user(ifr_data, &stats, 0x4c)`；官方 5.6.3 只 `0x2c`。
4. 76 B 写入 `B+0x20..B+0x6b`，覆盖 `B+0x4c..B+0x5f` 的保存 `r4/r5/r6/LR`，值为 `vjstat` 字段（静默链路全 0）。
5. ioctl 返回 0；函数走成功路径，`r0=1`。
6. `0x6dcbc pop {r4,r5,r6,pc}` 弹出 `PC=0`（`LR` 槽 = `vjs_misses=0`）→ 在 0 取指 → SIGSEGV `si_addr=0`、`PC=0`、`LR=0x6dc88`。
7. libumsg 的 SIGSEGV handler（`0x300f8`）在非 safe-read 上下文无条件 `siglongjmp` 到陈旧全局 jmp_buf；恢复出 `PC=8/0xa` 的上下文 → 再次取指故障 → 永久 ~900 次/s 环（`r4=0x3f, r5=9/0xb`）。
8. ppp 事件循环不再服务；net 本身 poll 健康，CLI 等待 provider 的 6000 ms 回复而超时。teardown 只是该环可见的时刻，不是触发器。

---

## 8. 与既有结论的修订

| 旧结论 | 本波修订 | 依据 |
|---|---|---|
| 首故障是 `bl ioctl@plt` 的 PLT 跳转到 0（GOT 槽 0） | **否定**：调用时槽有效；首故障是函数尾声 `pop {r4,r5,r6,pc}` 从被覆写的栈槽弹出 PC=0 | §2.2/§4/§5.5 |
| `GOT[2]=0` 是异常/损坏迹象，提示 loader 落位缺口 | **否定**：musl 无 lazy binding，GOT[2] 从 exec 起即 0 且从不使用；所有 JUMP_SLOT eager 落位 | §2/§3 |
| `0x89f0` 是 `SIOCGIFHWADDR` | **更正**：是 `SIOCGPPPSTATS`（`SIOCDEVPRIVATE+0`） | §5.1 |
| 可能是 loader 跨进程预落位差异 | **排除**：无跨进程写；无 GOT[1]/[2] 重定位 | §6 |
| 近因是“SIOCGIFHWADDR 路径控制流异常” | **修订为**“SIOCGPPPSTATS 76 B 内核写穿守护进程 44 B 栈数据区” | §5/§7 |
| T2a/initrd/交付模块集不是变量 | 不变（本波不重复）；另：T2a 懒注册反而使 canary 能确定性复现 | 既有 §4.5；§5.4 |
| CHR 官方基线干净 | 不变，且现在有**机制级解释**（官方模块 44 B） | §5.6 |
| P-42（unit fd 不进 poll、ppp_release=0） | 不变（结果层事实）；本波给出更上游原因 | 既有 P-42 |
| board 是否同型 SIGSEGV 环（U3） | 仍 待证；本波仅服务器侧 | §10 |

---

## 9. 修复形态选项（仅设计，本波未实施）

### 9.1 推荐：K1 — 内核 `ppp_generic` 对齐官方二进制的 44 B 响应

- 位置：`drivers/net/ppp/ppp_generic.c`，6.18 的 `ppp_net_siocdevprivate()` 中 `SIOCGPPPSTATS` 分支。
- 最小改动（保留 76 B 局部 `struct ppp_stats stats` 是**安全**的，因为 `ppp_get_stats` 仍写满 76 B）：
  ```c
  case SIOCGPPPSTATS:
      ppp_get_stats(ppp, &stats);
      if (copy_to_user(addr, &stats, sizeof(struct pppstat)))  /* 44 B，与官方一致 */
          break;
      err = 0;
      break;
  ```
- 可选第二步（仅为字节级一致）：把 `ppp_get_stats` 的 `memset(st, 0, sizeof(*st))` 改为 `sizeof(struct pppstat)`；由于拷贝只取前 44 B，非必需。
- **禁止**把局部变量改成 44 B 的 `struct pppstat` 而继续让 `ppp_get_stats` 写 76 B（会造成内核栈越界）。
- 语义：只改 `SIOCGPPPSTATS` 的响应长度，不动 PPP 协议/FSM/poll/通道语义；可回退；符合 R-03/S-1 的“官方二进制行为唯一”。
- 预期效果：守护进程的 44 B 数据区不再被越界写，`pop` 取出合法 LR；会话建立后 ppp/ppp-worker 保持 S，CLI 正常；CHR 行为不变。

### 9.2 备选：K2 — 以 `struct pppstat` 重构 handler/`ppp_get_stats`

- 将 `ppp_get_stats` 的签名/实现改为只填 `struct pppstat`（44 B），handler 局部也用 `struct pppstat`；与官方二进制的内部实现更接近，但改动面较大、需同步 `ppp_get_stats64` 等调用点。
- 仅在 K1 被证明不够（例如还需要统计值语义一致）时采用。

### 9.3 不推荐的路径

- **U1 用户态 shim/interposer**：官方二进制不可改（R-01/R-04），且内核 `copy_to_user` 的越界由内核侧长度决定，用户态无法阻止；否决。
- **H1 内核 copy_to_user 加固**：ioctl ABI 不携带用户缓冲区长度，内核无法推断；否决。
- **D1 维持 documented divergence**：楔死仍在，CLI/teardown 不可用；否决。

### 9.4 实施波验证计划（S-5：QEMU 先验，再 RAM-only 上板）

1. 用交付集 + K1 补丁重建 `ppp_generic.ko`，QEMU 启动；配置 PPPoE server+client。
2. 判据：`/ppp active print` ≤1 s 返回；`arm64_force_sig_fault` 计数 0；ppp/ppp-worker 均 S；`/ppp active` 显示会话。
3. canary 复测：`SIOCGPPPSTATS` 后 `0x4c` 之外 canary 保持 `0xAA`（44 B 拷贝）；`SIOCGPPPCSTATS` 仍 80 B。
4. 回归：server teardown with active session（CHR 基线序列）；client print/export 正常；`ppp_release` 行为不变（不做任何伪造 teardown）。
5. 板级 RAM-only 复核 K1（实现波执行）。

---

## 10. 待证清单（显式）

| ID | 待证项 | 判别方法 | 影响 |
|---|---|---|---|
| G1 | 板级官方 5.6.3 EN7581 模块与 7.26beta7 arm64 NPK `ppp_generic.ko`（`970e0d34…`）是否同一二进制/同一 44 B 语义 | 实现波在板级 initrd/固件中提取同路径 `.ko` 并比对 sha/反汇编 `ppp_net_ioctl` 的 copy 常量 | 仅影响“官方二进制唯一性”的引用面；不影响我方修复 |
| G2 | 统计**数值**语义是否与官方一致（我方 `ppp_get_stats` 走 `dev->tstats`，官方走 vendor 内部计数） | 41 号/后续波对照官方统计输出与 pppd 计数器 | 本楔死修复不依赖；作为 stats parity 后续项 |
| G3 | 板级是否同型 SIGSEGV 环（旧 U3） | 板级 `arm64_force_sig_fault` kprobe | 决定 QEMU 机制上板引用；本波服务器侧 |
| G4 | 官方模块与 GPL 5.6.3 源树在该函数上的差异来源（源树滞后/二进制补丁） | 获取同版本 GPL 完整 tarball 或官方构建元数据 | 文档/合规问题，不影响修复 |
| G5 | 运行期首故障点的直接栈字 dump（本轮 `/proc/pid/mem` 读失败） | 下一轮用 `PTRACE_PEEKDATA` 回退在 EPI 断点读 `[sp..sp+0x20]` | 仅增强证据；单步 pop 结果已足够 |

---

## 11. 证据与自检

### 11.1 证据清单

| 路径 | 内容 |
|---|---|
| `evidence2/runtime/exec_got_raw.txt` | exec 时刻（ppp entry 0x19060）GOT[0..3]、ioctl 槽、GOTSCAN（zero=4, plt0=0） |
| `evidence2/runtime/got_worker803_raw.txt` | 崩溃 ppp-worker 的运行期 GOT 扫描（GOT[2]=0；ioctl 槽有效；弱符号 0 槽） |
| `evidence2/runtime/canary_rerun_raw.txt` | 确定性内核契约：76 B 写入 44 B 数据区，0x6c 后 canary 存活 |
| `evidence2/runtime/frame_run1_verbatim.txt` | 守护进程首故障：CALL/EPI/单步/SIGSEGV/0x8 环（逐寄存器） |
| `evidence2/runtime/frame_main_run1_verbatim.txt` | 主 ppp 的同一 `SIOCGPPPSTATS` 调用点（fd=0xa；该轮 ioctl 未在窗口内返回） |
| `evidence2/runtime/got_and_worker_run2_raw.txt` | 第二次运行（watcher 晚于首故障 attach）：环证据与 watch 时序 |
| `evidence2/module_compare/official_5.6.3_arm64_ppp_generic.ko` | 官方 7.26beta7 arm64 NPK 模块，sha256 `970e0d34…` |
| `evidence2/module_compare/ours_6.18_ppp_generic.ko` | 我方交付模块，sha256 `8d580091…` |
| `evidence2/module_compare/official_disasm.txt` | 官方 `ppp_net_ioctl`+`ppp_get_stats`（0x2c/0x2c） |
| `evidence2/module_compare/ours_disasm.txt` | 我方 `ppp_net_siocdevprivate`+`ppp_get_stats`（0x4c/0x4c） |
| `evidence2/rea/loader_dynlink_0x11e14.json` | `__dynlink` REA 伪代码 |
| `evidence2/rea/loader_reloc_all_0x20ee8.c`、`loader_do_relocs_0x20cf8.c` | musl `reloc_all`/`do_relocs` REA 伪代码 |
| `evidence2/rea/loader_dlstart_objdump.txt` | `_dlstart 0x34b24`（符号表 + objdump 交叉核对） |
| `evidence2/rea/ppp_fun6dc38_objdump.txt`、`ppp_plt0_objdump.txt` | 守护进程助手与 PLT 桩指令级核对 |
| `evidence2/rea/libc_ioctl_0x1ac68.json` | musl `ioctl`（`svc`，无间接跳转） |
| `evidence2/rea/ppp.arm32`、`libc_loader.arm32` | 分析对象（sha256 见 `SHA256SUMS`） |
| `evidence2/inird_extract/` | initrd 提取件（ppp、libc、loader、busybox） |
| `rea2/loader_all/` | loader 全量 Ghidra 反编译语料（1163 函数） |
| `rig2/*.c`、`rig2/*.py`、`rig2/*.sh`、`rig2/*.cmd` | 本波全部诊断工具与实例脚本源码 |

### 11.2 自检

- **S-10**：触发器链每一环都有 REA 或运行期实测；唯一的直接栈字 dump 缺失（G5）已显式标注，且不影响结论（单步 pop 的 PC/r4/r5 已证明）。
- **R-01/R-03**：未修改官方二进制/官方 .mem；修复设计以“官方二进制 44 B 行为”为唯一依据；未提出任何伪造 DELLINK/替 daemon 操作。
- **R-06/RAM-only**：未上板；未碰继电器/flock/git/ledger；QEMU 按 `qemu.pid` 精确 PID 停止；host HTTP 按 PID 停止；端口已释放。
- **S-5**：canary 与守护进程复现均在自有 QEMU 完成；未预载 bonding。
- **REA 纪律**：所有二进制结论先经 Ghidra 12.2（`rea` 6.10.1）/REA 语料；objdump 仅作指令级交叉核对并已在文中标注。
- **证据边界**：CHR 无 guest shell/kprobe，官方模块结论来自其 NPK 二进制反汇编（非运行期观测）；我方运行期观测在 QEMU #141。
- **清理记录**：QEMU 实例 pid 3091954/3096467/3097827 已按 pidfile 停止；最后一个实例（3097827）在本波结束时停止；host HTTP 18091 按 PID 停止；dbgsh/gdbstub 端口释放。

### 11.3 SHA256SUMS

见同目录 `SHA256SUMS`（对本文件、`evidence2/` 全部证据、`rea2/` 关键 REA 产物与 `rig2/` 脚本计算；`sha256sum -c` 自校验）。
