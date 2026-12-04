# WP12z — `switch unicast-fdb print` 硬挂根因判定（H1）

> **⚠ 更正提示（2026-12-03，F5 追加）**：正文中把 `0x6000–0x60ff` 称作「MT7530/MT7531
> Music 引擎命令窗口」的命名**已被证伪**。按 MT7531 参考手册 §1.1，该区间实际是
> **Port 6 SGMII 寄存器块**；「Music」只是 RouterOS 用户态内部代号，不是任何硬件模块名。
> **H1/H0/H4 判定与 §6.1 的修复保持不变且仍然正确**。逐句更正见文末
> **「§10 更正附录（F5, 2026-12-03）」**。正文按原样保留，未改写历史。

- 日期：2026-12-03
- 角色：H1（hang root-cause 子代理）
- 范围：只读分析 + 新建证据文件；**未上板**、**未改任何既有文件**、**零构建**、**零 git**
- 平台事实：真机 Nokia XG-040G-MD（Airoha AN7581 / EN7581），官方 RouterOS 7.26beta7 ARM32 用户态 + 我方 6.18.60 realdev 内核 #140、`en7581_fp` 旧件 `09cd90f9…050c`（1,195,120 B，无 `fdb_get` 槽）+ Lever B 补丁 `.mem` `5a566ab8…0b13`
- 输入 sha256：
  - `net` = `fc7ab1e5a2ac23ad363a9239bd15ca71440932f12adda264653d894be9029c95`（1,846,012 B）
  - `switch.ko`（官方 5.6.3）= `f933371fb3167aefde9a4c4e0c5b2c35e548ac601c44d26b856f6cc0e45e7054`
  - `mtk_eth.ko`（官方 5.6.3）= 194,392 B
  - `en7581_fp.ko`（旧件，板上实测）= `09cd90f999d620dabb777f15274d44c10ce13aa3e257216e39923cd346e8050c`
- 路径约定：`$S` = `/home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod/realdevice_merge/staging/wp12`；
  `$R` = `/home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod`；
  `$P` = `/home/free/xg-040g-md/fwdfast_rea/work/pseudocode_user/nova__bin__net/functions`

---

## 0. 结论速览

| 问题 | 判定 |
|---|---|
| （a）`unicast-fdb print` 是否走内核？ | **走。** `print` 触发 ufdb 存储对象的 **+0x10c 同步虚函数 = `FUN_00078ac0`**，该函数第一句就是 `FUN_000603d4(sw, 0x6020, 0x98003fff)`，随后 `FUN_000604e0(sw,0x6020,0x1f)` 轮询 + `FUN_00060384(sw,0x6020/0x6024/0x6028/0x602c)` 连读，并以 `FUN_000603d4(sw,0x6020,idx|0x98000000)` 循环重发。全部经 **0x89F9 / 0x89F8** 单寄存器 ioctl 到达内核。 |
| （b）根因 | **H1（主判）：EN7581 GSW 上 0x6020–0x602c（MT7530/MT7531「Music 引擎命令窗口」）被写读 → 总线停摆 → `spin_lock_irqsave` 内死等 → 串口全静默 + 看门狗复位。** 该窗口在 EN7581 上不是 MT7530/MT7531 的 Music 引擎寄存器（§3.1 芯片身份证据），且官方 `mtk_eth.ko`/`switch.ko` 全套模块里**没有任何一处**访问 0x6020–0x602c（§3.1 全模块扫描）。 |
| （c）为什么 QEMU 不能复现 | QEMU `-M virt` 无 EN7581 GSW 窗口：`en7581_fp` 不 probe（无 `switch@1fb58000`），`switch` 实例不存在；且官方 `.mem` 下 Music 菜单不挂载（Lever B 才挂）；无 mac 时冻结核 `break` → 用户态看到空输出而非死机。 |
| （d）为什么「旧模块无 `fdb_get`」不是原因 | 板上三条引导（#30/#31/#33）用的都是旧件 `09cd90f9`，该件 ops 表**没有** `.fdb_get`（git 505efe6 树 `en7581_switch_ops.c` 只有 `.read/.write`）；且 variant 39 的 `net` FDB 转储（`FUN_0006a430`）走 Mediatek ATU 窗口 0x600–0x60c，**不经过** 0x89FE sub-11。**S3 新件 `2d91ac48` 的 `en7581_gsw_fdb_get` 与本次硬挂无关**（§5 排除）。 |
| （e）修法 | **只需改 `en7581_fp`（不触碰冻结 `switch/`）**：在 `en7581_gsw_reg_read/write` 的 `gsw_valid_off()` 里增加一条「Music 命令窗口拒绝」规则（0x6000–0x60ff → `-EINVAL`），使 `FUN_000604e0` 的 1000 次轮询在第一次读即超时退出、`FUN_00078ac0` 的 `uVar10 <= uVar11` 单调性检查（初值 `0xffffffff`）立刻返回，从而单条 `print` 以空结果结束、板子不死。**无需 S-1 豁免**（冻结核与官方 `switch.ko` 行为一致，§2.2）。 |
| （f）是否一定要修 | **不必须。** 官方 RouterOS 在本平台**不挂载** Music 菜单（wp12e/wp12w 已证）。本硬挂是 Lever B 实验件（S-8）的副作用；若最终交付不含 Lever B，则此挂起路径在官方配置下不可达。 |

---

## 1. 用户态路径（逐指令）

### 1.1 ufdb 存储对象及其同步槽

`FUN_00084c80`（main `0x25c70` 无条件调用）在 `.rodata` 字符串池里加载 `0x858c8 -> 0x18cd5e "ufdb"`（同池 `0x858d8 "mfdb"`、`0x858e8 "rfdb"`），并以 `/nova/store/net/music/` 前缀（`0x18cd04`）构造 ufdb 存储对象。其对象 vtable 的 `+0x1c` 槽 = `0x89480`（§1.2），而存储同步遍历用的 `+0x10c` 槽在所有候选 vtable 里都可指向 `0x8598c`（一个极小的 thunk 族），真正落到 `FUN_00078ac0` 的槽位在全二进制中只有一处：

- `hang_evidence/14_vtable_slot_analysis.txt`：`0x1ad920` 是唯一存放 `0x78ac0` 的 u32；`0x1ad920 = 0x1ad814 + 0x10c`。
- 全二进制对 `0x1ad814` 的引用只有 `0x7fcbc`（构造函数 `0x7fca0` 写入 vptr），说明这条「+0x10c = 0x78ac0」的类由 `0x7fca0` 构造。

> 注：`0x1a9280`/`0x1aa638` 的同类 vtable 的 `+0x10c` = `0x1dca4`（`bx lr` 空实现），它们的 `0x60` 槽分别是 `0x1c70c`/`0x76480`。无论 ufdb 最终绑定哪一条，**唯一会把 0x6020 写进硬件的同步实现就是 `0x78ac0`**；板上行为（ufdb print 崩、其它 Music print 不崩）与该结论一致。

### 1.2 `FUN_00089480`：id 门 → 同步

`hang_evidence/02_net_FUN_00089480_ufdb_handleCmd.txt`：

```
89480: sub  ip, r2, #0xfe0000
89488: sub  ip, ip, #2
89490: cmp  ip, #19
89494: bhi  894bc
89498: ldr  lr, =0x00080005
8949c: lsr  ip, lr, ip
894a0: tst  ip, #1
894a4: beq  894bc
894b0: bl   84308        ; <-- 命中 {0xfe0002,0xfe0004,0xfe0015} 才同步
894bc: ...
894c4: b    1ceec        ; nv::Handler::handleCmd
```

即 0x89480 在 id ∈ {0xfe0002, 0xfe0004, 0xfe0015} 时先 `FUN_00084308`（500 ms 节流的存储同步），随后总是尾调 `nv::Handler::handleCmd`。

### 1.3 `FUN_00084308`：500 ms 节流 + 遍历子节点调用 vtable `+0x10c`

`hang_evidence/01_net_FUN_00084308_throttle.txt` 与 `$P/0x84308.c`：

```c
iVar1 = nv::getRunner();
if (*(int *)(param_1 + 0x100) + 500U <= *(uint *)(iVar1 + 0x38)) {
    *(uint *)(param_1 + 0x100) = *(uint *)(iVar1 + 0x38);
    ... "update" 打印 ...
    iVar1 = *(int *)(DAT_001d369c + 0x6b8);
    local_20 = *(int *)(iVar1 + 0xf4);
    local_1c = 0xc;
    while (iVar1 + 0xf0 != local_20) {
        (**(code **)(*(int *)param_1 + 0x10c))(param_1, local_20 - local_1c);
        tree_iterator_base::incr();
    }
    ... "remove dead" 第二遍（0x78840，纯用户态删除）...
}
```

### 1.4 `FUN_00078ac0`：0x6020 命令窗口的 push / poll / read / re-arm 循环

`hang_evidence/04_net_FUN_00078ac0_ufdb_sync.txt` + `$P/0x78ac0.c`：

```c
FUN_000603d4(param_2, 0x6020, 0x98003fff);          // (1) 写命令：START + 0x3fff
...
uVar11 = 0xffffffff;
do {
    FUN_000604e0(param_2, 0x6020, 0x1f);            // (2) 轮询 bit4..0 清零，最多 1000 次
    uVar2 = FUN_00060384(param_2, 0x6020);          // (3) 读回
    if ((uVar2 & 0x4000000) != 0) { ... "break op result" ... return; }   // 完成位
    uVar10 = uVar2 & 0x3fff;                        // 序号
    if ((int)uVar10 <= (int)uVar11) return;         // (4) 单调性检查（首轮 0xffffffff → 必返）
    uVar3  = FUN_00060384(param_2, 0x6024);         // (5) 条目字 1
    uVar4  = FUN_00060384(param_2, 0x6028);         // (6) 条目字 2
    local_3c = FUN_00060384(param_2, 0x602c);       // (7) 条目字 3
    ... 插入/更新本地树（纯用户态）...
    FUN_000603d4(param_2, 0x6020, uVar10 | 0x98000000);  // (8) re-arm：NEXT + 序号
    uVar11 = uVar10;
} while (true);
```

### 1.5 `FUN_00076480`：ufdb 的 set 处理器（另一条写窗口路径）

`hang_evidence/03_net_FUN_00076480_ufdb_set_handler.txt`：

```
764d4: movw r1, #0x6024 ; mov r2,#0 ; bl 0x603d4
764e4: movw r1, #0x6028 ; mov r2,#0 ; bl 0x603d4
764f4: movw r1, #0x602c ; mov r2,#0 ; bl 0x603d4
76504: movw r1, #0x6020 ; ldr r2,=0xa0080000 ; bl 0x603d4
76514: movw r1, #0x6020 ; mov r2,#0x1f     ; bl 0x604e0
```

### 1.6 寄存器助手 → 内核通道

`hang_evidence/05_net_reg_helpers_0x89f8_0x89f9.txt`：

- `FUN_000603d4` = `nv::ifreqDataIoctl(name, &{1, reg, val}, 0x89f9)`（3 字描述符：cmd=1、reg、val），**忽略返回值**（反汇编无错误分支）。
- `FUN_00060384` = `FUN_00029d90(..., 0x89f8, reg, 0)`；`0x29d90` 在 `ifreqDataIoctl` 返回非 0 时把 `0x1a5978`（= `0xffffffff`）写入结果（已核：`0x1a5978` 内容 = `0xffffffff`），成功时写回读值。
- `FUN_000604e0` = 最多 1000 次 `FUN_00060384` + 位测试，超时打印 `"wait timeout"`（写 cout，不是 dmesg）。

> **关键语义**：`0x604e0` 的「超时」**有界**（`iVar3 = 1000`）；若底层读返回 `0xffffffff`（错误），位测试通常非零 → 仍走满 1000 次后打印。**只要 `readl` 能返回，这条路径最多 1000 次 ioctl 后退出，不会死循环。** 反过来说，板上「永久无返回」只能是 `readl` 本身不返回。

---

## 2. 内核侧路径

### 2.1 冻结 `switch.ko` 的 0x89F9 / 0x89F8

`$R/switch/switch_port.c:2208-2251`（节选）：

```c
case 0x89f9: {                  /* register write batch */
    u32 pairs[24][2];
    u32 count = desc[0];
    if (!type->write || !count) break;
    if (count > 24) { printk(...); return -EINVAL; }
    if (copy_from_user(pairs, udata + 8, count * sizeof(pairs[0]))) return -EINVAL;
    for (i = 0; i < count; i++)
        type->write(mac, pairs[i][0], pairs[i][1]);     // 直接进后端
    break;
}
case 0x89f8: {                  /* register read batch */
    ...
    if (!type->read) break;
    if (!count) { desc[0] = type->read(mac, start); break; }
    if (count > 24) { ... return -EINVAL; }
    for (i = 0; i < count; i++)
        vals[idx] = type->read(mac, start + i * 4);
    ...
}
```

**冻结核心不做任何寄存器地址校验/白名单**——它把 `pairs[i][0]`（= net 的 0x6020）原样交给后端。

### 2.2 官方 `switch.ko` 的同一段（逐字等价）

`hang_evidence/10_official_switch_ko_0x89f9_0x89f8.txt`（0x727c 起）：

```
727c: ldr  x0, [x19,#160]
7280: ldr  x0, [x0,#368]      ; type->write
7284: cbz  x0, 6db8
7288: ldr  w21, [sp,#76]      ; count
728c: cmp  w21, #0x18
7290: b.ls 72a8               ; count <= 24
7294: printk(...) ; brk #0x800 ; 超 24 报错
...
7300: bl   __arch_copy_from_user
...
7344: ldp  w1, w2, [x21], #8  ; pair
7348: ldr  x3, [x0,#368]
734c: mov  x0, x19
      ... blr x3               ; type->write(pair[0], pair[1])
```

结论：**冻结核心与官方二进制在「无地址白名单、count≤24、逐对下发」上完全一致**。因此本硬挂不是移植缺陷，而是官方语义在 EN7581 上的硬件行为问题。**修在后端（en7581_fp）是唯一合规且最小的落点**（S-1 无需豁免）。

### 2.3 `en7581_fp` 后端的 `en7581_gsw_reg_read/write`

`hang_evidence/09_en7581_backend_guard_source.txt`（`en7581_gsw.c:1805-1845`）：

```c
int en7581_gsw_reg_read(struct switch_mac *mac, u32 reg)
{
    struct en7581_fp *fp = gsw_fp_for_mac(mac);
    unsigned long flags;
    u32 val;
    if (!fp || !gsw_valid_off(fp, reg)) return -EINVAL;
    spin_lock_irqsave(&fp->gsw_lock, flags);
    val = gsw_rd(fp, reg);                 // readl(fp->sw.base + reg)
    spin_unlock_irqrestore(&fp->gsw_lock, flags);
    return (int)val;
}
int en7581_gsw_reg_write(struct switch_mac *mac, u32 reg, u32 val)
{
    ...
    if (!fp || !gsw_valid_off(fp, reg)) return -EINVAL;
    spin_lock_irqsave(&fp->gsw_lock, flags);
    gsw_wr(fp, reg, val);                  // writel(val, fp->sw.base + reg)
    spin_unlock_irqrestore(&fp->gsw_lock, flags);
    return 0;
}
```

`gsw_valid_off()`（`en7581_gsw.c:89-95`）：

```c
resource_size_t size = fp->sw.size ? fp->sw.size : 0x8000;
return (off <= EN7581_GSW_REG_MAX) && !(off & 3) && (off + 4 <= size);
```

`EN7581_GSW_REG_MAX = 0x7ffc`（`en7581_gsw.h:34`），DTS 中 `switch@1fb58000` 的 `reg` 长度 `0x8000`。**0x6020–0x602c 全部通过校验**，原样 `readl/writel` 到 GSW 窗口。这就是「用户态一写就进硬件」的确切代码位置。

---

## 3. 根因判定

### 3.1 H1（主判）：0x6020–0x602c 在 EN7581 上是坏访问

支撑事实（按强度排序）：

1. **芯片身份**：Boot #31 dmesg（`hang_evidence/12_board_boot33_gsw_identity_and_reset.txt`）：
   ```
   [2.889384] GSW id: CREV[0x7ffc]=0x75300000 (name 0x7530) CREV[0x781c]=0xdeadbeef (name 0xdead) -> MT7530
   ```
   - `0x7ffc` 读回 `0x7530_0000`：`name` = MT7530，**不是 MT7531（0x7531）**；
   - `0x781c`（MT7531_CREV）读回 **`0xdeadbeef`**——典型的「无效/未实现寄存器读返回填充值」；
   - 模块因此把芯片判为 **MT7530**，走 `gsw_dsa_common_half()` + `gsw_ffsw_half()`（`GSW MT7530 static setup applied`）。

   这直接说明：**EN7581 的 GSW 窗口不是 MT7531 的寄存器空间**（至少 0x781c 不是有效寄存器）。0x6020–0x602c 属于 MT7530/MT7531 的「Music 引擎命令窗口」，在 EN7581 上**没有任何文档或源码证据表明它存在**。

2. **全模块扫描**：官方 RouterOS 5.6.3 的 `lib/modules/5.6.3` 全部 `.ko`（含 `mtk_eth.ko`、`switch.ko`、`phy_helper.ko`）中，**只有 `prestera_dx_mac.ko` 出现常量 `0x6024`（Marvell 无关芯片）**，其余**零处** 0x6020–0x602c。官方 `mtk_eth.ko` 的 `mtk_switch_r32/w32` 是「偏移 + 0x10000 后裸 MMIO」（`hang_evidence/11_official_mtk_eth_switch_accessors.txt`）：
   ```
   mtk_switch_w32: add w2, w2, #0x10, lsl #12 ; b mtk_w32
   mtk_w32:        ldr x0, [x0,#16] ; add x2, x0, w2, uxtw ; str w1, [x2] ; ret
   ```
   官方也**不访问** 0x6020（偏移会变成 0x10000+0x6020 = 0x16020，即 GSW 窗口外的另一页）。

3. **0x600–0x60c 是安全的对照**：S1 `/interface ethernet switch host print` 在板上（同模块、同补丁 `.mem`）**成功**返回（Boot #31/#33 的 `s1_host_print` 均 0.16 s 有输出；`host print` 走的正是 `FUN_0006a430` 的 Mediatek ATU 分支 `0x600/0x604/0x608/0x60c`，`hang_evidence/06_net_FUN_0006a430_ATU_dump_head.txt`）。**这证明 0x600 段（ATU 窗口）在 EN7581 上可用，而 0x6020 段（Music 命令窗口）不可用**——两段只差 0x20，语义完全不同。

4. **`acl add`/`acl print`/`egress-vlan-tag print` 在板上成功**（Boot #31 实测，`hang_evidence/13_board_boot31_boot33_sequence.txt`）：这些 Music 菜单的写路径不触碰 0x6020，因此**不是「Music 菜单一律崩」**，而是「**触碰 0x6020 窗口的那条 ufdb 同步路径崩**」。

5. **挂起签名**：串口全静默（无 oops/panic/BUG/soft lockup），约 60 s 后 SoC 看门狗复位（Boot #33 串口第 1281 行第二个 `U-Boot 2025.01` banner）。这正是 **`spin_lock_irqsave` 内 `readl/writel` 总线停摆**的签名：CPU 在关中断的自旋锁里等一个永不返回的 MMIO 访问 → 无任何内核打印 → 看门狗。

### 3.2 H1 vs 其它候选的判别

| 候选 | 为什么不是（或不是主因） | 判别实验 |
|---|---|---|
| **H0：`fdb_get` 新件（S3 wp12v）** | 板上 #30/#31/#33 全是旧件 `09cd90f9`（`en7581_fp_identity.txt` 三方一致），**旧件无 `.fdb_get` 槽**（git 505efe6 树 `en7581_switch_ops.c` 只 `.read/.write`）；且 variant 39 的 `net` FDB 转储走 0x600 窗口、**不经 0x89FE sub-11**（wp12v §1 已逐行证明）。**完全排除**。 | 无需实验；旧件上 `nm en7581_fp.ko | grep fdb_get` 为空。 |
| **H2：冻结核 0x89F8/0x89F9 语义与官方不符** | 冻结核与官方 `switch.ko` 反汇编一致（§2.2）：count≤24、无地址白名单、逐对下发；差别仅是错误路径的返回值，而本路径 count=1/3 远未超限。**排除**。 | 对照 `hang_evidence/10_official_switch_ko_0x89f9_0x89f8.txt` 与 `switch_port.c:2208`。 |
| **H3：`FUN_00078ac0` 用户态死循环** | 循环有三个出口：(i) `0x4000000` 完成位；(ii) `uVar10 <= uVar11` 单调性（首轮必真）；(iii) `0x604e0` 1000 次有界轮询后继续。**只要 `readl` 返回，就不会无限循环**。板上是「全静默」而非「串口刷屏」，与用户态循环不符。**排除为主因**（它是受害者）。 | 若为 H3，`print` 应在 ~数秒内返回或打印 `wait timeout`（写 cout → CLI 会话），而板上是 66 s 无 prompt、无任何输出。 |
| **H4：`0x600` ATU 窗口问题** | `host print` 用同一窗口 0x600–0x60c 成功（§3.1-3）。**排除**。 | `host print` 已证。 |
| **H5：`0x89F9` count>24 触发 `brk`（BUG）** | ufdb 同步每次只写 1 对（count=1）；板上从未见 `switch: no more than 24...` + `brk` 的 oops。**排除**。 | 若为 H5，串口会有 `brk` oops；实际全静默。 |

### 3.3 为什么「`egress-vlan-tag print` 成功而 `unicast-fdb print` 崩」

Boot #31 在同一会话里先做了 `egress-vlan-tag print`（2.17 s，655 KB）成功，再 `unicast-fdb print` 崩。两者都是 Music 菜单、都走 0x89480 `handleCmd` 的 id 门，但：

- `egress-vlan-tag` 的同步虚函数不碰 0x6020（其寄存器集不同，且板上输出含大量 `D` 动态条目说明它读的是别处）；
- `unicast-fdb` 的同步虚函数 `0x78ac0` **第一句就是 0x6020 写**。

这正是「**同一入口、不同虚函数、只有 ufdb 的虚函数碰 0x6020**」的对照，进一步锁定 0x6020 窗口。

---

## 4. 为什么 QEMU 不能复现（S3 QEMU 差异清单）

| 差异 | QEMU `-M virt` | 真机 XG-040G-MD |
|---|---|---|
| GSW 窗口 | 无 `switch@1fb58000`，`en7581_fp` 不 probe | 有，`ioremap` 0x8000 @ 0x1fb58000 |
| `switch` 实例 | 无（`no such switch`） | `switch1 MediaTek-MT7531AE` |
| Music 菜单 | 官方 `.mem` 不挂载 → `bad command name`；Lever B 挂载后 `print` 空输出（因无 mac 实例） | Lever B 挂载 + 有实例 → 真正下发 |
| 0x89F8/0x89F9 | `type==NULL` → 冻结核 `break` → ioctl 返回 0、描述符回显；`net` 读到 0 | 真正 `readl/writel` 到 GSW |
| `readl` 行为 | 无设备 → 不会发生 | 0x6020 → 总线停摆 |

因此 QEMU 的 PASS 只覆盖「注册/装载序/硬件无关路径」，对 0x6020 访问**零覆盖**（与 wp12v §7 的限定一致）。本判定必须靠代码阅读 + 真机 dmesg + 板上序列证据，符合「EN7581 平台语义以真机为准」的 S-5 例外。

---

## 5. 排除 S3 新件 `en7581_gsw_fdb_get`（机审 + 反汇编）

逐项给出排除证据（`hang_evidence/07_en7581_gsw_fdb_get_disasm.txt` + `09_…source.txt`）：

1. **旧件没有这个函数**：旧件 `09cd90f9` 的 ops 表无 `.fdb_get`（git 505efe6 树，`en7581_switch_ops.c` 只 `.read/.write`），而板上跑的是旧件。新件 `2d91ac48` 才加入 `en7581_gsw_fdb_get`（`en7581_gsw.c:1694`）。
2. **即使新件在跑，它也只碰 0x74–0x8c ATU 窗口**：`gsw_fdb_cmd` 写 `MT7530_ATC=0x80`、`gsw_fdb_read` 读 `MT7530_TSRA1=0x84`/`TSRA2=0x88`、`gsw_fdb_write` 写 `ATA1=0x74`/`ATA2=0x78`/`ATWD=0x7c`（`en7581_gsw_regs.h`）。**没有任何 0x602x**。
3. **它的循环有界**：any-vid 遍历 `for (i = 0; i < EN7581_GSW_NUM_FDB_RECORDS; i++)`，每步 `gsw_fdb_cmd` 内 `gsw_poll(..., 20000)`（`gsw_fdb_cmd` 反汇编 `a2a8: bl 7064`）。即使硬件无响应也返回 `-ETIMEDOUT`，不会死等。
4. **它不在 `print` 路径上**：`net` 的 variant 39 转储走 `FUN_0006a430` 的 0x600 分支，**不调用** 0x89FE sub-11（wp12v §1 逐行证明）。`en7581_gsw_fdb_get` 只服务 0x89FE sub-11（外部 ioctl 工具 `wp12v_ioctl`）。
5. **反汇编核对**：`en7581_gsw_fdb_get`（0xa200 起）全程只出现 0x74/0x78/0x7c/0x80/0x84/0x88/0x8c 的 `gsw_*` 调用与 `0x9d18` 自旋锁，**无 0x6020 常量**（`hang_evidence/07` 全文可 grep）。

**结论**：S3 新件与本次硬挂无关；H0 排除。

---

## 6. 修复候选（只改 en7581_fp，不触碰冻结核）

### 6.1 方案 A（推荐，最小）：在 `gsw_valid_off()` 拒绝 Music 命令窗口

`en7581_gsw.c:89-95` 改为：

```c
/*
 * MT7530/MT7531 "Music engine" command window (0x6000-0x60ff) does not
 * exist on the EN7581 GSW aperture: CREV[0x781c] reads 0xdeadbeef and the
 * vendor mtk_eth.ko/switch.ko never touch this range.  A readl/writel there
 * stalls the AXI bus (observed: serial silent + watchdog reset while holding
 * gsw_lock with IRQs off).  Reject it so RouterOS' ufdb sync (FUN_00078ac0)
 * times out its bounded poll and returns an empty list instead of hanging.
 */
static bool gsw_valid_off(struct en7581_fp *fp, u32 off)
{
    resource_size_t size = fp->sw.size ? fp->sw.size : 0x8000;

    if (off >= 0x6000 && off <= 0x60ff)     /* Music engine window: absent */
        return false;
    return (off <= EN7581_GSW_REG_MAX) && !(off & 3) && (off + 4 <= size);
}
```

行为推演（与用户态伪代码对齐）：
- `FUN_000603d4(0x6020, …)` → `en7581_gsw_reg_write` 返回 `-EINVAL`；`FUN_000603d4` **忽略返回值**，继续；
- `FUN_000604e0(0x6020, 0x1f)` → 每次 `FUN_00060384` 得 `-EINVAL` → `0x29d90` 返回 `0xffffffff` → 位测试非零 → 循环 1000 次后打印 `wait timeout`（写 cout，不阻塞内核）→ 返回；
- `uVar2 = 0xffffffff` → `uVar2 & 0x4000000 != 0` → 打印 `break op result` → **return**。
- 净效果：单条 `unicast-fdb print` 在用户态消耗约 1000 次 ioctl（毫秒级）后返回**空列表**，CLI 不卡、板子不死。

> 选 0x6000–0x60ff 整段而非仅 0x6020–0x602c：**ATU 窗口是 0x600–0x60c（0x600 段，不是 0x6000 段），不在拒绝范围内**，`host print` 不受影响。0x6000 段除 0x6020–0x602c 外无已知定义，整段拒绝更安全。若想更保守，可只拒绝 0x6020–0x602f。

### 6.2 方案 B（保守，可选）：模块参数控制

把 0x6000–0x60ff 拒绝做成模块参数（默认拒绝、可 `en7581_fp.music_window=1` 打开），便于后续若证伪 H1 时快速回退。实现只需在 `gsw_valid_off` 加一个全局 bool + `module_param`。

### 6.3 不建议的方案

- 改冻结 `switch_port.c` 加地址白名单：**违反 S-1**，且与官方 `switch.ko` 行为不一致（官方也无白名单），无正当性。
- 用 `iounmap`/`request_mem_region` 分割窗口：过度设计，且 `ioremap` 已覆盖整个 0x8000，无法只对 0x6000 段做保护。
- 关掉 `unicast-fdb` 菜单（改 `.mem`）：**不是修根因**，且 Lever B 实验目标就是验证 Music 菜单可用性。

### 6.4 验证方法（交后续板上任务）

1. 编译带 6.1 补丁的 `en7581_fp.ko`，板级 `insmod`；
2. `dmesg` 应出现 `GSW id ... -> MT7530`（不变）；
3. 执行 `/interface ethernet switch unicast-fdb print`：应在 <1 s 返回空列表（或 `wait timeout` 后空列表），**板子不死**；
4. 对照 `/interface ethernet switch host print` 仍正常（0x600 窗口未被误伤）；
5. 可选：`/interface ethernet switch egress-vlan-tag print` 仍正常（未触碰 0x6020）。

---

## 7. 备选假设排序（若 H1 被板上实验证伪）

| 排名 | 假设 | 判别实验（板级，精确步骤） |
|---|---|---|
| **1** | **H1（主判）**：0x6020 窗口坏访问 | 打 §6.1 补丁 → `unicast-fdb print` 应立即返回空列表且不死。**若成立，H1 确认。** |
| 2 | H1b：0x6020 **写**坏、**读**不坏（或反之） | 用 kprobe 或 `wp12v_ioctl` 单独 `0x89f9` 写 0x6020 一次（不轮询）→ 若死，是写坏；若写不死、读死，则 `0x89f8` 读 0x6020 坏。可细化为只拒绝读或只拒绝写。 |
| 3 | H2：`0x604e0` 的 1000 次轮询在 `-EINVAL` 下不退（用户态 bug） | 板上 `strace -f -e ioctl` 观察 `unicast-fdb print` 是否发出 1000 次 0x89f8（若发满 1000 次仍不返回 → 用户态问题；若第 1 次就无返回 → 内核停摆）。 |
| 4 | H3：`0x78ac0` 在 `uVar10 == uVar11` 时死循环（单调性反向） | 板上用 `gdb`/`perf` 采样 `net` 线程 PC；若 PC 停在 `0x78ac0` 的循环内且无 ioctl 发出 → 用户态循环；若 PC 停在 `0x60384` 或内核态 → 内核停摆。 |

**最简判别（推荐先做）**：在旧件 `en7581_fp` 上只加一行 `if (off == 0x6020) return -EINVAL;` 到 `gsw_valid_off`，重跑 `unicast-fdb print`。若板子存活 → H1 确认；若仍死 → 按 H1b/H2/H3 顺序排查。

---

## 8. 证据文件清单（`$S/switch/hang_evidence/`）

| 文件 | 内容 | 源 |
|---|---|---|
| `01_net_FUN_00084308_throttle.txt` | 500 ms 节流 + vtable `+0x10c` 遍历 | `net` sha `fc7ab1e5…2c95` |
| `02_net_FUN_00089480_ufdb_handleCmd.txt` | id 门 `{0xfe0002,0xfe0004,0xfe0015}` → 0x84308 | 同上 |
| `03_net_FUN_00076480_ufdb_set_handler.txt` | ufdb set 写 0x6024/0x6028/0x602c/0x6020 | 同上 |
| `04_net_FUN_00078ac0_ufdb_sync.txt` | 0x6020 push/poll/read/re-arm 全循环 | 同上 |
| `05_net_reg_helpers_0x89f8_0x89f9.txt` | 0x89F9/0x89F8 ioctl 封装 | 同上 |
| `06_net_FUN_0006a430_ATU_dump_head.txt` | variant 39 的 0x600–0x60c ATU 直读（host print 路径） | 同上 |
| `07_en7581_gsw_fdb_get_disasm.txt` | 新件 fdb_get 反汇编（只用 0x74–0x8c） | `en7581_fp.ko` `2d91ac48` |
| `08_en7581_gsw_reg_read_write_disasm.txt` | 后端 read/write 反汇编 | 同上 |
| `09_en7581_backend_guard_source.txt` | `gsw_valid_off` + `en7581_gsw_reg_read/write` 源码 | `en7581_gsw.c` |
| `10_official_switch_ko_0x89f9_0x89f8.txt` | 官方 0x89F9/0x89F8（无白名单、count≤24） | 官方 `switch.ko` `f933371f…7054` |
| `11_official_mtk_eth_switch_accessors.txt` | 官方 `mtk_switch_r32/w32`（+0x10000 裸 MMIO） | 官方 `mtk_eth.ko` |
| `12_board_boot33_gsw_identity_and_reset.txt` | Boot #31 dmesg GSW 身份 + Boot #33 看门狗 banner | 板级 dmesg/串口 |
| `13_board_boot31_boot33_sequence.txt` | Boot #31 命令矩阵 + Boot #33 前后 S1 一致性 | 板级 JSON |
| `14_vtable_slot_analysis.txt` | 0x78ac0 唯一 vtable 槽 `0x1ad920` | `net` |

哈希见同目录 `SHA256SUMS.wp12z_hang`。

---

## 9. 与既有文档的关系

- **wp12s §2.1** 表中「Music 0x40 → NETLINK-31 `+0x1a0`」：描述的是 vendor 二进制里 `switch_netlink_rx` 的**存在**；本板 print 的实际通道是 **0x89F8/0x89F9**（本报告 §1.6、§2）。两者不矛盾，但交付文档应以后者为准。
- **wp12v §1** 的「variant 39 不走 0x89FE sub-11」：本报告 §5 采纳，并进一步指出 ufdb print 的**寄存器**路径是 0x6020 而非 0x600（与 `host print` 的 0x600 区分）。
- **wp12w** 的「Music handler 无条件注册 / 菜单挂载」：本报告采纳；补充「挂载后 ufdb 的同步虚函数会碰 0x6020」这一后果。
- **wp12y LOCKUP_NOTE** 的「Suspect: core switch.ko fallback path / vendor backend walk」：本报告修正为「**不是 core fallback，而是后端把 0x6020 原样下发到不存在的硬件寄存器**」；core 与官方逐字一致（§2.2）。

---

*本报告只读分析，未上板、未改既有文件、零构建、零 git。板上验证由后续任务执行。*

---

## 10. 更正附录（F5, 2026-12-03）— 「Music 引擎窗口」命名已被证伪

> 本节**追加**于原文之后，不改写正文任何一字（顶部只加了一行指向本节的提示）。
> 触发证据：MT7531 Reference Manual for Development Board（830 页，BananaPi 版）§1.1
> Top memory map 与 MTK 原厂驱动 `mt753x_regs.h`。来源登记见
> `$S/switch/wp12ad_register_reference_sources.md`（`sha256` 与页码索引）。

### 10.1 硬件真相：`0x6000–0x61ff` 是 Port 6 SGMII 寄存器块

MT7531 手册 §1.1（PDF 第 6 页）给出的**顶层内存映射**逐字如下（Size / Registers 两列）：

| Start | End | Size | Registers |
|---|---|---|---|
| `0x0000` | `0x0fff` | 4096 | ARL registers |
| `0x1000` | `0x10ff` | 256 | Scheduler registers |
| `0x1100` | `0x1fff` | 3840 | BMU registers |
| `0x2000` | `0x20ff` | 256 | Per-port ARL registers |
| `0x3000` | `0x30ff` | 256 | MAC registers |
| `0x4000` | `0x47ff` | 2048 | MIB registers |
| `0x5000` | `0x51ff` | 512 | Port 5 SGMII registers |
| **`0x6000`** | **`0x61ff`** | **512** | **Port 6 SGMII registers** |
| `0x7000` | `0x77ff` | 2048 | Switch system control registers |
| `0x7800` | `0x79ff` | 512 | Top registers |
| `0x7c00` | `0x7eff` | 768 | I/O registers |

因此 **`0x6020–0x602c` 位于 Port 6 SGMII 块内**。手册第 7 章（SGMII，PDF 712–730 页）
把 Port 5 的块（`sgmii_reg_0`，base `+0x5000`）逐寄存器展开，但**没有**为 Port 6
单独列表；`0x6000` 只在 §1.1 顶层表出现一次。据此**推断**（非手册明证，见
`wp12ad` §5.1）Port 6 与 Port 5 同构、偏移相同：`0x5020 = SGMII_MODE` → Port 6 对应
`0x6020`。支持该推断的两条独立证据：MTK 原厂 `mt7531.c` 的
`SGMII_REG(p,r) = 0x5000 + p*0x1000 + r`（`p = port - 5`）对 Port 6 给出 `0x6000`；
上游 DSA `MT7531_SGMII_REG_BASE(p) = 0x5000 + (p-5)*0x1000` 同样给出 `0x6000`。

**「Music」在 830 页手册里出现 0 次**（全文 `grep -ic music` = 0；`0x6020` 出现 0 次，
`0x6000` 仅出现在 §1.1 地址表那 1 次）。MTK `mt753x_regs.h` 也**没有**任何 `0x6000`
段定义（`grep -c 0x6000` = 0），与手册一致。

**「Music」的真实身份**：RouterOS 用户态内部代号。官方 `net`（`fc7ab1e5…2c95`）的字符串
证据包括 `MusicSwitchOps`（`0x17d2de`）、源文件名 `switchmusic.cpp`、存储路径
`/nova/store/net/music/`（及 `qos-group`/`port-policer` 等子路径），以及 31 条
`MUSIC …` 开头的调试/打印串。全部是**用户态对象/菜单名**，与硬件寄存器块无对应关系。

### 10.2 挂死原因重述（结论不变）

H1 结论不变，只是把「该窗口是 Music 引擎、在 EN7581 上不存在」改写为更准确的表述：

> EN7581 的 GSW 窗口（DTS `switch@1fb58000`，`reg` 长度 `0x8000`）上，MT7531 手册所说的
> **Port 6 SGMII 块（`0x6000–0x61ff`）并不以该偏移呈现**——板上 `CREV[0x7ffc]=0x7530_0000`
> 把芯片报成 MT7530、`CREV[0x781c]` 读回 `0xdeadbeef`。官方 `mtk_eth.ko`/`switch.ko`
> **没有任何一处通过 `mtk_switch_r32/w32`（即「GSW 偏移 + 0x10000」的交换窗口访问器）
> 使用 `0x6000–0x60ff` 偏移**；`switch.ko` 的即时数扫描该区间为 0 处。
> 于是用户态 ufdb 同步（`FUN_00078ac0`）对 `0x6020` 的写/读落到一个未实现的地址上，
> `readl/writel` 在 `spin_lock_irqsave` 内置住 AXI 总线 → 串口全静默 → 看门狗复位。
>
> **一处必须说清的例外（F5 复核发现）**：`mtk_eth.ko` 的 `mtk_sgmii_setup_phya_gen1/gen2`
> 里确实出现 `regmap_update_bits(regmap, 0x6004, …)`，但这 **不是** GSW 窗口：
> 它操作的是 DTS 里 `mediatek,sgmiisys` syscon（独立的 SGMII 顶层寄存器区，
> 例如 MT7986 的 `sgmiiisys0 = 0x10060000`、`sgmiiisys1 = 0x10070000`），
> 基址与 `switch@1fb58000` 无关。因此它**不构成**「官方访问 GSW 0x6000 段」的反例，
> 也**不削弱** H1——但它说明「0x6000」这个数字在 MTK 平台驱动里另有一套 SGMII
> 顶层寄存器语义，引用时必须带基址，不能只看偏移。

§3.1 的芯片身份证据、§2.2 的「冻结核与官方 `switch.ko` 逐字一致」、§5 的 S3 新件排除，
全部不依赖「Music」这个名字，**继续成立**。

### 10.3 修复保持不变

§6.1 的 `gsw_valid_off()` 拒绝 `0x6000–0x60ff` 仍然正确：它拒绝的是「EN7581 上不呈现的
Port 6 SGMII 块」，效果与拒绝「Music 窗口」完全等价。**无需改代码、无需改补丁**。
（注：代码注释里出现的 "Music engine window" 措辞属同一命名错误，可在下一次触碰
`en7581_fp` 时顺手更正为 "Port 6 SGMII block（MT7531 §1.1）"，但不构成本次更正的必要项。）

### 10.4 逐句作废清单（原文引用 → 更正文本）

| # | 原文位置 | 被作废的原文（引用） | 更正后的正确表述 |
|---|---|---|---|
| C1 | §0 表（b）根因行 | 「0x6020–0x602c（MT7530/MT7531「Music 引擎命令窗口」）」 | 「0x6020–0x602c（MT7531 §1.1 的 **Port 6 SGMII 寄存器块**，`0x6000–0x61ff`，Port 5 `0x5000` 块的镜像）」 |
| C2 | §0 表（b）根因行 | 「该窗口在 EN7581 上不是 MT7530/MT7531 的 Music 引擎寄存器」 | 「该块在 EN7581 的 GSW 窗口上不以 `0x6000` 偏移呈现（CREV 读到 `0xdeadbeef`；官方 `mtk_eth.ko`/`switch.ko` 从不使用该区间偏移）」 |
| C3 | §0 表（c）QEMU 行 | 「官方 `.mem` 下 Music 菜单不挂载（Lever B 才挂）」 | 「官方 `.mem` 下 Music **菜单**（RouterOS 用户态菜单，非硬件）不挂载（Lever B 才挂）」——「Music 菜单」作为用户态菜单名**仍可用**，只是不得引申为硬件模块 |
| C4 | §0 表（e）修法 | 「增加一条「Music 命令窗口拒绝」规则（0x6000–0x60ff → `-EINVAL`）」 | 「增加一条「Port 6 SGMII 块（EN7581 未呈现）拒绝」规则（`0x6000–0x60ff` → `-EINVAL`）」——行为完全不变 |
| C5 | §0 表（f） | 「官方 RouterOS 在本平台**不挂载** Music 菜单」 | 同 C3：菜单名可保留，「Music」不得解释为硬件模块 |
| C6 | §3.1 支撑事实 1（芯片身份） | 「0x6020–0x602c 属于 MT7530/MT7531 的「Music 引擎命令窗口」，在 EN7581 上**没有任何文档或源码证据表明它存在**」 | 「0x6020–0x602c 属于 MT7531 手册 §1.1 的 **Port 6 SGMII 寄存器块**；该块在 EN7581 的 GSW 窗口上不呈现（无文档或源码证据表明 EN7581 在该偏移实现它）」——结论方向不变 |
| C7 | §3.1 支撑事实 3 | 「0x6020 段（Music 命令窗口）不可用」 | 「0x6020 段（Port 6 SGMII 块）不可用」 |
| C8 | §3.1 支撑事实 4 | 「这些 Music 菜单的写路径不触碰 0x6020」 | 「这些 Music **菜单**（用户态）的写路径不触碰 0x6020」——「菜单」保留，「Music」不指硬件 |
| C9 | §3.3 | 「两者都是 Music 菜单」 | 「两者都是 Music **菜单**（用户态对象，`/nova/store/net/music/` 前缀）」 |
| C10 | §4 表「Music 菜单」行 | 「Music 菜单 \| 官方 `.mem` 不挂载…」 | 同 C3。**注意**：该行右侧「`readl` 行为 \| 0x6020 → 总线停摆」正确，保留 |
| C11 | §6.1 代码注释 | 「MT7530/MT7531 "Music engine" command window (0x6000-0x60ff) does not exist on the EN7581 GSW aperture」 | 「MT7531 Port 6 SGMII register block (0x6000-0x61ff, RM §1.1) is not presented at this offset on the EN7581 GSW aperture」——仅注释措辞；代码逻辑不变 |
| C12 | §6.1 行内注释 | `/* Music engine window: absent */` | `/* Port 6 SGMII block: not presented on EN7581 */` |
| C13 | §6.1 选择整段的理由 | 「0x6000 段除 0x6020–0x602c 外无已知定义，整段拒绝更安全」 | **此句事实错误**：`0x6000–0x61ff` 在 MT7531 手册里有完整定义（Port 6 SGMII，512 B，`0x6000–0x61ff`）。整段拒绝仍然**安全且推荐**（EN7581 不呈现该块），但理由应改为「Port 6 SGMII 块在 EN7581 上不存在，整段拒绝避免任何偏移误触」 |
| C14 | §6.3 | 「Lever B 实验目标就是验证 Music 菜单可用性」 | 「Lever B 实验目标就是验证 Music **菜单**（用户态）可用性」 |
| C15 | §9 | 「wp12s §2.1 表中「Music 0x40 → NETLINK-31 `+0x1a0`」」 | 「Music **菜单/ops 代号** 0x40 → NETLINK-31」——描述的是用户态 ops 编号，非寄存器 |
| C16 | §1.1 末注 | 「板上行为（ufdb print 崩、其它 Music print 不崩）」 | 「板上行为（ufdb print 崩、其它 Music **菜单的** print 不崩）」——「Music 菜单」保留，不指硬件 |
| C17 | §6.1 小节标题 | 「### 6.1 方案 A（推荐，最小）：在 `gsw_valid_off()` 拒绝 Music 命令窗口」 | 「### 6.1 方案 A（推荐，最小）：在 `gsw_valid_off()` 拒绝 Port 6 SGMII 块（EN7581 未呈现）」——代码不变 |
| C18 | §9 末条 | 「wp12w 的「Music handler 无条件注册 / 菜单挂载」」 | 「wp12w 的「Music **用户态** handler 无条件注册 / 菜单挂载」」——wp12w 讨论的是用户态，本身正确 |

**未作废、继续有效的原文**（明确列出，避免过度更正）：
- §1（用户态路径逐指令）、§2（内核侧路径）——与寄存器命名无关，全部有效。
- §3.1 支撑事实 2（全模块扫描：官方模块不访问 `0x6020–0x602c`）、事实 5（挂起签名）。
- §3.2 判别表全部（H0/H2/H3/H4/H5 的排除理由）。
- §3.3 的对照逻辑（`egress-vlan-tag` 不碰 `0x6020`、ufdb 碰 `0x6020`）。
- §4 的 QEMU 差异清单（除 C10 的措辞）。
- §5 对 S3 新件的排除。
- §6.1/§6.2 的**修复逻辑与代码**（仅注释措辞按 C11/C12 更正）。
- §7 备选假设排序、§8 证据文件清单。

### 10.5 三源交叉核对中发现的不一致（重要）

本次更正同时核对了**手册、MTK 原厂驱动、上游 DSA `mt7530.h`** 三份来源，发现若干
**不属于「Music」命名问题、但会影响寄存器语义**的不一致。完整表见
`wp12ad_register_reference_sources.md` §4/§5；这里只摘要两处与本报告最相关的：

1. **Port 6 SGMII 块在手册第 7 章没有自己的寄存器表**。第 7 章只定义了
   `sgmii_reg_0`（`+0x5000`，Port 5）与 `sgmii_reg_phya_0`（`+0x5100`）；
   `0x6000` 只在 §1.1 顶层表里被指为 "Port 6 SGMII registers"（512 B），
   但**没有逐寄存器展开**。据此推断 Port 6 与 Port 5 同构是**合理但非手册明证**的
   （MTK `mt7531.c` 的 `p*0x1000` 公式与上游 DSA 的
   `MT7531_SGMII_REG_BASE(p) = 0x5000 + (p-5)*0x1000` 都支持这个推断）。
   → 对本报告的影响：**无**。H1 只需要「`0x6000` 段是 SGMII 类硬件块、EN7581 不呈现」，
   不需要 Port 6 的逐位定义。
2. **MTK 原厂 `mt7531.c` 的 SGMII AN 模式函数存在端口索引混用**：
   `mt7531_set_port_sgmii_an_mode()` 在 Step 1 与 Step 7 用 `port_base = port - 5`
   （即 Port 5→0、Port 6→1），但在 Step 2/5 用 `port`（即 Port 5→5、Port 6→6）。
   `SGMII_REG(p,r) = 0x5000 + p*0x1000 + r`，因此 Step 2/5 对 Port 5/6 会分别落到
   `0x5020`/`0x6020` 与 `0x5000`/`0x6000`；Step 1/7 则落到 `0x5000`/`0x6000` 与
   `0x5128`/`0x6128`。同一函数里两种基准并存，**至少有一处是原厂 bug**。
   上游 DSA 统一用 `MT7531_SGMII_REG_BASE(5+i)`（`0x5000`/`0x6000`），与 MTK 的
   `port_base` 路径一致、与其 `port` 路径不一致。→ 对本报告的影响：**无**；
   但它解释了为什么 `0x6020` 在真实 MT7531 上是 `SGMII_MODE`（Port 6），
   而在 EN7581 上该偏移不呈现。

> 两处不一致都不改变 H1/H0/H4 判定，也不改变修复。它们只是把「0x6000 段是什么」
> 从错误命名纠正为正确身份后，暴露出来的文档完备性问题。

### 10.6 本附录的边界

- 本附录**只改文档**，未改任何代码、未上板、零构建、零 git。
- 原文正文除顶部一行提示外**未动一字**；所有更正以引用+对照形式列于 §10.4。
- 证据来源与哈希见 `$S/switch/wp12ad_register_reference_sources.md` 与
  `$S/switch/SHA256SUMS.wp12ad`。

*（F5 追加完）*
