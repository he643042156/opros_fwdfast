# WP12aj — C6（FDB 删除路径）**官方奇偶**定性附注

- 日期：2026-12-03（v2，**结论已反转**；v1 的「偏离」定性作废，见 §4）
- 角色：P1（完整性修复）
- **文件名说明**：沿用 v1 的 `wp12aj_c6_divergence_note.md` 以免既有引用失效；
  **v2 起本文件的结论是「官方奇偶」，不是「偏离」**。仅凭文件名判断定性 = 误读。
- 性质：**附注（addendum）**。`$S/switch/wp12c6_fdb_delete.md` 由 C6 属主在
  `$R/switch_work_c6` 私有树产出；本文件**不替代、不修改**它，只补齐「定性」与「豁免措辞」。
- 事实状态：截至本文件 v2 写入时，`$S/switch/wp12c6_fdb_delete.md` **尚不存在**。
  属主产出后请把 §3 的条目**逐字**并入其对应章节。

- 约定：`$R=/home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod`、
  `$S=$R/realdevice_merge/staging/wp12`、
  `$K=/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev`

---

## 0. 一句话结论（v2）

> **C6 是「恢复官方行为」，属 Class A 官方奇偶工作，不是超出奇偶的增强。**
> 厂商 5.6.3 的 `fdb_set` **确实**拿到 add/delete 语义：`switch_fdb_enqueue` 把
> `is_add` 写进 **key 结构第 8 字节**（work+0x28），`switch_fdb_event_work` 把**整个 key**
> 传给后端；两个官方后端（`ath8327`、`mv88e6xxx`）都读该字节分流 add/erase。
> 我方 `struct switch_fdb_key` 只有 8 字节、**没有这一字节**，`en7581_gsw_fdb_set()`
> 因此只能「只加不删」——这是我方**移植缺口**，补齐它 = 对齐官方。

---

## 1. 完整证据链（本波独立复核，逐条指令级）

> 复核对象：`/home/free/xg-040g-md/pon/rootfs/lib/modules/5.6.3/drivers/net/switch.ko`
> 与同目录 `ath8327.ko`、`marvell_amethyst.ko`（AArch64 REL，sha256
> `3fddf411ba49c91322b6eaf6a6cabeadebf54517738f5d333460128adfff5447`，与 `rootfs_mod` 副本同值）。

### 1.1 生产者：`switch_fdb_enqueue`（代码区 `0x3a0c–0x3b38`，内部无独立符号，落在 `switch_bond_set_state` 符号区间内）

```asm
3a9c: f1000f1f  cmp  x24, #0x3          ; x24 = event
3aa0: a9410281  ldp  x1, x0, [x20, #16] ; x1 = &fdb_info->addr, x0 = fdb_info 位域
3aa4: b9400023  ldr  w3, [x1]           ; MAC 前 4 字节
3aa8: d3514400  ubfx x0, x0, #17, #1    ; offloaded 位
3aac: 79400821  ldrh w1, [x1, #4]       ; MAC 后 2 字节
3ab0: b8022043  stur w3, [x2, #34]      ; ev+0x22 = MAC[0..3]
3ab4: 79004c41  strh w1, [x2, #38]      ; ev+0x26 = MAC[4..5]
3ab8: 1a9f17e1  cset w1, eq             ; w1 = (event == SWITCHDEV_FDB_ADD_TO_DEVICE)
3abc: 3900a041  strb w1, [x2, #40]      ; ★ ev+0x28 = is_add  → key 第 8 字节
3ac0: 3900a440  strb w0, [x2, #41]      ; ev+0x29 = offloaded
3ac4: a9035453  stp  x19, x21, [x2, #48]; ev+0x30 = mac, ev+0x38 = dev
3ac8: b9004057  str  w23, [x2, #64]     ; ev+0x40 = port
3acc: 39011056  strb w22, [x2, #68]     ; ev+0x44 = flags（直连端口）
3b14: bl     queue_work_on              ; 入队
```

**与伪代码 `FUN_0010414c` 的对应**：伪代码里 `*(bool *)(puVar8 + 5) = param_4 == 3;`
的 `puVar8 + 5` 是**以 8 字节为单位**——`puVar8+5` = `+0x28`；同段 `puVar8[6] = param_2`
= `+0x30` 是 mac，与反汇编 `stp x19,x21,[x2,#48]` 一致（`param_2`=mac 落在 `+0x30`）。
反汇编更精确：字节写是 `strb w1,[x2,#40]`（`+0x28`）、`strb w0,[x2,#41]`（`+0x29`）。

### 1.2 消费者：`switch_fdb_event_work` @ `0x3ca0`（范围 `0x3ca0–0x3d14`）

```asm
3cc0: 91008263  add  x3, x19, #0x20      ; x3 = &key  ← 整个 key 结构
3cc4: 39411262  ldrb w2, [x19, #68]      ; w2 = flags (+0x44)
3ccc: f9408424  ldr  x4, [x1, #264]      ; fdb_set = type+0x108
3cd0: b9404261  ldr  w1, [x19, #64]      ; w1 = port (+0x40)
3cd4: d63f0080  blr  x4                  ; fdb_set(mac, port, flags, &key)
```

**`x3 = x19 + 0x20` 指向 key 起点，因此 `key[8]`（= `x19+0x28`）随指针一起交给后端。**
消费者本身不直接读该字节——它**不需要**读，因为后端会读。

### 1.3 后端一：`ath8327_fdb_set` @ `0x4d38`（`ath8327.ko`）

```asm
4d38: ath8327_fdb_set:
4d6c: 39402063  ldrb w3, [x3, #8]        ; ★ key[8] = is_add
4d70: 34000183  cbz  w3, 4da0            ; is_add==0 → 走 erase 分支
4d74: 320f0c42  orr  w2, w2, #0x1e0000   ; add：置 ARL 有效位等
4d94: bl   ath8327_add_arl
4da0: (erase 分支) bl 0x1488
```

erase 分支 `0x1488` 实测：

```asm
14a0: 32010be2  mov w2, #0x80000003      ; ★ ATU 命令 = 0x80000003
14a4: 5280c181  mov w1, #0x60c           ; ★ 写 0x60c（ATC 命令寄存器）
14a8: bl   ath8327_write
14b0: ... 轮询 0x60c 直到 bit31 清零
```

### 1.4 后端二：`mv88e6xxx_fdb_op` @ `0x12ac`（`marvell_amethyst.ko`）

```asm
12ac: 39402465  ldrb w5, [x3, #9]        ; key[9] = offloaded
12f4: 39402067  ldrb w7, [x3, #8]        ; ★ key[8] = is_add
12fc: 340000a7  cbz  w7, 1310            ; is_add==0 → op 保持 0
1300: 710000bf  cmp  w5, #0x0
1304: 528000e1  mov  w1, #0x7            ; add & !offloaded → ATU op 7
1308: 528001c5  mov  w5, #0xe            ; add & offloaded → ATU op 14
130c: 1a850021  csel w1, w1, w5, eq
```

即官方 Marvell 后端同样按 `key[8]` 在「add（ATU op 7/14）」与「其余（删除）」之间分流。

### 1.5 GPL 佐证：`gpl/bridge2/br_switchdev.c`

```
106: br_switchdev_fdb_call_notifiers(bool adding, ...)
116:     notifier_type = adding ? SWITCHDEV_FDB_ADD_TO_DEVICE : SWITCHDEV_FDB_DEL_TO_DEVICE;
121: br_switchdev_fdb_notify(...)
128:     br_switchdev_fdb_call_notifiers(false, ...)   /* RTM_DELNEIGH */
137:     br_switchdev_fdb_call_notifiers(true,  ...)   /* add */
```

厂商 GPL 源码里网桥确实把 ADD/DEL 作为**两个不同事件号**下发；`switch.ko` 用
`event == 3`（`SWITCHDEV_FDB_ADD_TO_DEVICE`）判 add，与 6.18 的枚举值
（`$K/include/net/switchdev.h:213-216`，ADD_TO_DEVICE=3、DEL_TO_DEVICE=4）完全一致。

### 1.6 结论

四条独立证据（生产者写 key[8]、消费者传整个 key、两个官方后端读 key[8]、GPL 网桥分流）
互相闭合。**厂商确实把 add/delete 传给了后端。**

---

## 2. 我方现状：这是**移植缺口**，不是「与官方同形」

`$R/switch/switch_dev.c`：

```c
struct switch_fdb_key {
        u16     vid;
        u8      addr[ETH_ALEN];
} __packed;                             /* ★ 只有 8 字节，没有 is_add 字节 */

struct switch_fdb_event {
        struct work_struct      work;   /* +0x00 */
        struct switch_fdb_key   key;    /* +0x20 */
        u8                      pad_28[8];  /* ★ 官方此处是 key[8]=is_add、key[9]=offloaded */
        struct switch_mac       *mac;   /* +0x30 */
        ...
};
```

`en7581_gsw_fdb_set()`（`$R/en7581_fp/en7581_gsw.c:1746`）的注释已自认：

> The frozen core does not pass the add/delete event type through, so a direct event is
> programmed as a static ATU entry; port_flush()/the global flush remove it later.

**这才是真实缺陷**：官方后端能区分 add/delete，我方后端拿不到该信息，只能「只加不删」。
桥老化/删除 MAC 时芯片静态 ATU 条目残留，直到 flush——**这是移植时丢了 key[8] 造成的，
不是官方行为**。

### 2.1 修复方案（属主在私有树实现）

按官方布局把 key 恢复为 **10 字节**（`vid`、`addr[6]`、`is_add`、`offloaded`），
`switch_fdb_event_work` 继续传 `&ev->key`（**签名 `fdb_set(mac, port, flags, void *fdb)`
不变**），后端读 `((struct en7581_gsw_fdb_key *)fdb)->is_add` 分流：

- `is_add != 0` → 现状：写 `STATIC_ENT`（`gsw_fdb_write(..., STATIC_ENT)` + `FDB_WRITE`）；
- `is_add == 0` → 新增 erase 分支（ATU 删除命令，或写 `STATIC_EMP`）。

**关键**：`switch.h` 的 `fdb_set` 原型**无需改动**，`struct switch_fdb_key` 是
`switch_dev.c` 的**文件内私有结构**（不在 `switch.h` 里）。因此本修复**不扩展冻结契约**，
不需要 S-1 新槽——只需在 `switch_dev.c` 内部把丢掉的 2 个字节补回去。

---

## 3. C6 笔记应采用的条目（中文；**v1 的「豁免」框已作废**）

> 把下面整块并入 `wp12c6_fdb_delete.md`。与 v1 的差别：**不再**写「S-1 豁免」，
> 因为本修复不触碰 `switch.h` 契约；但仍需按 R-10 记录证据、按 S-5 做 QEMU 验证。

```markdown
#### C6 — FDB 删除路径：官方奇偶补齐（Class A，非豁免项）

- **定性**：本项**恢复官方行为**，属 Class A 官方奇偶工作，不是超出奇偶的增强，
  也**不需要** S-1 豁免——`switch.h` 的 `fdb_set` 原型不变，`struct switch_fdb_key`
  是 `switch_dev.c` 文件内私有结构。

- **官方证据（R-10）**：
  1. 生产者 `switch_fdb_enqueue`（5.6.3 `switch.ko` 代码区 `0x3a0c–0x3b38`）：
     `0x3ab8 cset w1,eq` / `0x3abc strb w1,[x2,#40]` —— `is_add = (event==3)` 写入 key 第 8 字节。
  2. 消费者 `switch_fdb_event_work`（`0x3ca0`）：`0x3cc0 add x3,x19,#0x20` ——
     把整个 key（含第 8 字节）交给 `type->fdb_set`。
  3. 官方后端 `ath8327_fdb_set`（`ath8327.ko` `0x4d38`）：`0x4d6c ldrb w3,[x3,#8]`，
     `cbz` 走 erase，erase 分支 `0x14a0 mov w2,#0x80000003` / `0x14a4 mov w1,#0x60c`。
  4. 官方后端 `mv88e6xxx_fdb_op`（`marvell_amethyst.ko` `0x12ac`）：
     `0x12f4 ldrb w7,[x3,#8]`，据其在 ATU op 7/14（add）与删除之间分流。
  5. GPL 佐证：`gpl/bridge2/br_switchdev.c:106-137`，网桥以 ADD/DEL 两个事件号下发。

- **我方缺口**：`switch_dev.c` 的 `struct switch_fdb_key` 只有 8 字节（缺 `is_add`、
  `offloaded`），`en7581_gsw_fdb_set()` 因此只能「只加不删」。补齐 key 布局即对齐官方。

- **影响面**：
  1. `switch/switch_dev.c`：`struct switch_fdb_key` 扩为 10 字节（`__packed`，字段顺序
     与官方一致：`vid`、`addr[6]`、`is_add`、`offloaded`）；`switch_fdb_enqueue` 写入这两字节；
     `switch_fdb_event_work` 签名与调用**不变**。
  2. `$R/en7581_fp/en7581_gsw.c`：`en7581_gsw_fdb_set()` 增加 delete 分支；
     `en7581_gsw_fdb_key` 结构同步扩为 10 字节。
  3. ABI：`fdb_set` 槽（`+0x108`）签名不变；`switch.h` **零改动**；官方 `net` 用户态不经过该槽。
  4. 风险：delete 分支真机首次执行 ATU 命令；命令编码错误可能误删同 MAC 其它 VID 条目。
     缓解：`mac->fdb_mutex` 串行化、QEMU 全量回归、上板前 C8 单读探针、RAM-only 首跑。
  5. 不改动：官方 RouterOS 二进制（红线）、冻结模块的其它槽位、`+0x1a0/+0x1a8` 死槽。

- **验证（S-5 先行）**：
  1. QEMU：bridge 增删 MAC → ATU 条目数按预期 +1/−1；**负向对照**（key[8] 不写入时条目残留）
     同时复现，证明修复确由本改动带来。
  2. 板级（RAM-only，待板）：`bridge fdb del` 后 C5 dump 中对应条目消失；老化 300 s 后无残留；
     同 MAC 其它 VID 条目不受影响。
  3. 回归：wp12v selftest PASS；C8/C3/C1/C2/C4 五包回归全 PASS；
     `Internal error|Oops|BUG:|kernel panic|soft lockup` 计数为 0。
  4. 证据：QEMU 日志、板级串口日志、ATU dump 前后快照，入 `SHA256SUMS.wp12c6`。
```

---

## 4. 误读复盘：为什么 v1 得出了「厂商丢弃该标志」的**错误**结论

v1 的推理是：

1. 消费者 `0x3ca0` 只读 `+0x20`（key 指针）、`+0x30`（mac）、`+0x40`（port）、`+0x44`（flags）；
2. 全文搜 `[x19,#40]`（即 `+0x28`）**零命中**；
3. 于是断定「生产者算了 `+0x28`，消费者从不读 → 丢弃」。

**错在第 2 步到第 3 步的跳跃。** 三个具体错误：

### 4.1 把「work 结构偏移 0x28」与「key 结构字节 8」当成两个不同地址

它们**是同一个地址** `ev+0x28`，只是两套解释：

- 按 **work 结构**看：`+0x28` 是 `pad_28[0]`，一个独立字段；
- 按 **key 结构**看：key 从 `+0x20` 开始，`+0x28` = `key[8]`。

消费者 `add x3, x19, #0x20` 传的是**指针**，`+0x28` 落在指针所指对象**内部**。
所以「消费者不直接读 `+0x28`」完全正常——它把读的责任交给了后端。**不直接读 ≠ 没传。**

### 4.2 只看消费者，没看后端

v1 的结论建立在「消费者不读」上，但 ABI 的语义要看**最终消费者**。`fdb_set` 的 `fdb`
参数是 `void *`，官方后端按自己的结构解释它。只看 `switch.ko` 的核心层，
会把「核心不解释 key[8]」误读成「没人解释 key[8]」。**证据必须覆盖到后端模块**
（`ath8327.ko`、`marvell_amethyst.ko`），它们不在 `switch.ko` 里。

### 4.3 把「我方结构里有 `pad_28`」当成「官方也把它当填充」

我方 `struct switch_fdb_key` 只有 8 字节，于是 `+0x28` 在我方布局里**自然**成了
`mac` 之前的填充。这个「我方视角」被反向投射到官方布局上，掩盖了「官方 key 是 10 字节」
这一事实。**用我方结构去解释官方偏移，是本轮最根本的方法错误。**

### 4.4 防复发规则（建议写入 C6 笔记或 AGENTS 规则）

> 判定「官方是否传递某字段」时：
> 1. **追到最终消费者**——`void *` 参数要追进后端模块，不能止步于核心层；
> 2. **不要用我方结构解释官方偏移**——先按官方证据重建结构布局，再比对；
> 3. **「没读到」≠「没传」**——指针传递会把读取责任下移，必须检查被指对象的所有使用者；
> 4. 同一地址在不同结构解释下有不同语义时，**以传递路径上的结构为准**。

### 4.5 v1 中仍然正确的部分

- 「消费者 `0x3ca0` 不直接读 `[x19,#40]`」——**指令事实正确**，只是推论错误。
- 「我方 `en7581_gsw_fdb_set()` 只加不删」——**现状正确**，但原因不是「官方也这样」，
  而是「我方移植时丢了 key[8]」。
- v1 的 §1.1 反汇编列表本身无误；错误在于**没有继续追到后端**。

---

## 5. 与 `switch_work_c6` 私有树的关系

- 本附注**只读**参考 `$R/switch_work_c6`，**未改动其中任何文件**。
- C6 属主完成后，把 §3 的条目并入 `wp12c6_fdb_delete.md`，再投递到 `$S/switch/`。
- 若属主已按 v1 的「S-1 豁免」框写了草稿，**请改为 §3 的 Class A 口径**：
  本修复不动 `switch.h`，不需要 S-1 新槽，写成「豁免」反而会误导审查。

---

## 6. 本波证据

| 证据 | 位置 / 值 |
|---|---|
| 厂商核心 ko | `/home/free/xg-040g-md/pon/rootfs/lib/modules/5.6.3/drivers/net/switch.ko`（`3fddf411…5447`） |
| 厂商后端 ko | 同目录 `ath8327.ko`、`marvell_amethyst.ko` |
| 生产者 | `switch_fdb_enqueue`，代码区 `0x3a0c–0x3b38`（`0x3ab8`/`0x3abc` 写 key[8]） |
| 消费者 | `switch_fdb_event_work` `0x3ca0`（`0x3cc0` 传 `&key`） |
| 后端读 key[8] | `ath8327_fdb_set` `0x4d6c`；`mv88e6xxx_fdb_op` `0x12f4` |
| erase 命令 | `ath8327` `0x14a0 mov w2,#0x80000003`；`0x14a4 mov w1,#0x60c` |
| GPL 佐证 | `gpl/bridge2/br_switchdev.c:106-137` |
| 事件号 | `$K/include/net/switchdev.h:213-216`（ADD_TO_DEVICE=3，DEL_TO_DEVICE=4） |
| 我方缺口 | `$R/switch/switch_dev.c`：`struct switch_fdb_key`（8 字节）；`$R/en7581_fp/en7581_gsw.c:1746` |
| 本文件自检 | 见 `$S/switch/SHA256SUMS.wp12aj` |
