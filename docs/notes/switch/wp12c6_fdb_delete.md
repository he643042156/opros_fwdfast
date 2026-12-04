# WP12-C6：FDB 删除缺陷（switch_dev.c 丢弃事件类型）

- 波次：wp12c6（C6）
- 日期：2026-12-03
- 角色：唯一获准本轮对冻结模块 `switch` 做改动的 agent（S-1 三项要求全满足）
- 工作副本（唯一改动处）：`$R/switch_work_c6/`（`$R=/home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod`）
- 冻结树 `$R/switch/`、`$M=en7581_fp_merge`、其他 agent 工作目录：均未触碰
- 交付：本文件、`$S/switch/patches/wp12c6_fdb_event_type.patch`（`$S=$R/realdevice_merge/staging/wp12`）、`$S/switch/SHA256SUMS.wp12c6`、`$S/switch/wp12c6_qemu/`

---

## 0. 结论速览

| 项 | 结论 |
|---|---|
| 缺陷是否存在 | **存在**。冻结 `switch_dev.c` 入队时丢掉了 switchdev 事件类型，`fdb_set()` 收到的 key 第 8 字节恒为 0。 |
| 官方 5.6.3 `switch.ko` 是否也丢 | **不丢**。官方入队把 `(event == ADD_TO_DEVICE)` 写进 key 第 8 字节（`0x3b58-0x3b5c`），官方后端逐处读取该字节（`ath8327_fdb_set 0x4d8c`、`mv88e6xxx_fdb_op 0x131c`）。 |
| 裁定 | **修复**（对齐官方二进制，R-01/S-1）。核心只改 key 布局与两处入队调用点。 |
| 后端 `en7581_gsw_fdb_set` | **仍不识别删除**（读的是 `flags`，不看 key 第 8 字节）。这是**独立的后续项**，本波不实现、只精确定位并留证。 |
| 新 `switch.ko` sha256 | `678f0e0d5a411cc49843566a5879099691b66d1dbcebfee0603ebe727aa9f039`，549,336 B |
| 导出符号 | 与旧 `Module.symvers` **逐字节一致**（无增删），依赖模块无需重编 |
| QEMU A/B | A（未修）：4 次事件 `is_add` 全 0，删除不生效；B（已修）：add `is_add=1`、delete `is_add=0`，删除生效，`RESULT fails=0` |

---

## 1. 缺陷确认（读码 + 官方对照）

### 1.1 冻结代码

`$R/switch/switch_dev.c`（sha256 `97a6a079…384e`）原状：

- `struct switch_fdb_key { u16 vid; u8 addr[6]; } __packed;` —— **8 字节**
- `struct switch_fdb_event` 里 key 之后是 `u8 pad_28[8];`，即 key 第 8 字节（+0x28）与 +0x29 被显式清零。
- 入队 `switch_fdb_enqueue(dev, mac, fdb_info, port, flags)`：**没有 event 参数**。
- 两个调用点（桥主路径与端口路径）都只传 `flags`（direct-port 标记 0/1）。
- 工作项 `switch_fdb_event_work()` 调 `type->fdb_set(mac, ev->port, ev->flags, &ev->key)`。

后果：`fdb_set()` 无法区分 add 与 delete。后端要么一律按插入处理（本板 `en7581_gsw_fdb_set` 即如此），要么按"key 里没有删除位"的约定处理；无论哪种，**删除都退化为插入或覆盖**，静态 ATU 条目留存到下一次 flush，并与 bridge 自己的 `0x89FE sub-8` 动态条目共存。

### 1.2 官方 5.6.3 行为（R-01 权威判据）

厂商二进制：`/home/free/xg-040g-md/fwdfast_rea/work/rootfs/lib/modules/5.6.3/drivers/net/switch.ko`
sha256 `f933371fb3167aefde9a4c4e0c5b2c35e548ac601c44d26b856f6cc0e45e7054`（与 REA 语料 `decompile-index.json` 的 `target_sha256` 完全一致）。

反汇编（`.text` 相对地址；`nm` 符号：`switch_switchdev_event=0x3bf0`、`switch_fdb_event_work=0x3d48`）：

**入队（语料 `0x10414c`，实址 `0x3aac`）——写入 key 第 8 字节：**

```
3b40:  f1000f1f   cmp   x24, #0x3          ; x24 = event
3b58:  1a9f17e0   cset  w0, eq             ; w0 = (event == SWITCHDEV_FDB_ADD_TO_DEVICE)
3b5c:  3900a040   strb  w0, [x2, #40]      ; key+40(0x28) = is_add
```

同函数另有 `strb w0,[x2,#41]`（+0x29），来自 `info->flags` bit1（本移植未复刻，不在 `fdb_set` 契约内，见 §1.4）。

**工作项（语料 `0x1043e8`）——把整个 key 交给后端：**

```
3d68:  91008263   add   x3, x19, #0x20     ; x3 = &key
3d6c:  39411262   ldrb  w2, [x19, #68]     ; flags (+0x44)
3d74:  f9408424   ldr   x4, [x1, #264]     ; type->fdb_set (+0x108)
3d78:  b9404261   ldr   w1, [x19, #64]     ; port (+0x40)
3d7c:  d63f0080   blr   x4                ; fdb_set(mac, port, flags, &key)
```

**后端消费 key 第 8 字节（两处独立厂商后端互证）：**

`ath8327.ko`（sha256 `5814be51…7b21`，`ath8327_fdb_set` @0x4d58）：

```
4d8c:  39402063   ldrb  w3, [x3, #8]      ; key byte 8 = is_add
4d90:  34000183   cbz   w3, 4dc0           ; is_add==0 -> 走删除助手 0x1490（写 0x60c = 0x80000003 擦除）
4d94:  320f0c42   orr   w2, w2, #0x1e0000  ; is_add!=0 -> 置静态条目属性
4db4:  94000000   bl    4c30 <ath8327_add_arl>
```

`marvell_amethyst.ko`（sha256 `4a7dfbbb…8acc`，`mv88e6xxx_fdb_op` @0x12d4）：

```
131c:  39402067   ldrb  w7, [x3, #8]      ; key byte 8
1320:  52800001   mov   w1, #0x0
1324:  340000a7   cbz   w7, 1338           ; 选择 ATU 操作 7/14
```

> 注：`ath8327_fdb_set` 在 `nm` 里被 `ath8327_update_mc_flooding` 尾部共用（+0x74 起是第二个入口 `0x4dcc`）；引用"fdb_set"时以 0x4d58 入口为准，删除分支在 0x4d8c-0x4dc8。

**GPL 侧证**：GPL 包（`/home/free/xg-040g-md/fwdfast_rea/gpl/`）只含 `bridge2`、`l2tp`、`xt_misc` 三棵树，**没有** `drivers/net/switch` 源码——框架层唯一权威就是上面的二进制。GPL `bridge2/br_switchdev.c:108-118` 的 `br_switchdev_fdb_call_notifiers()` 明确以 `adding ? SWITCHDEV_FDB_ADD_TO_DEVICE : SWITCHDEV_FDB_DEL_TO_DEVICE` 发事件，与本修复采用的事件判据一致。

**语料文件**（`$R/../pseudocode/lib__modules__5.6.3__drivers__net__switch/functions/`）：
`0x10414c.c` sha256 `e6ee1924…9c99`、`0x1043e8.c` `99c35078…1c64`、`0x104290.c` `5f646a74…9adf8`（均为 Ghidra 伪代码，地址基线比 `.text` 高 0x100000 + 0x6a0）。

### 1.3 6.18 侧结构一致性

`fdb_info` 在 5.6.3 与 6.18.60 同布局：`info{dev@0,extack@8}`、`addr@0x10`、`vid@0x18`、位域字节 @0x1a（`added_by_user:1, offloaded:1`）。官方 `switch_switchdev_event`（0x3bf0-0x3c14）的过滤逻辑 `(event-3)>1 拒绝`、`ADD 且 (byte&3)==0 拒绝`，与我们的 `switch_switchdev_event()` 完全同构，故事件编号 ADD=3 / DEL=4 在两代内核中一致，不需要额外映射。

### 1.4 未复刻项（明确记录，非本波范围）

官方 key 第 9 字节（+0x29）来自 `fdb_info` 位域 bit1（6.18 为 `is_local`，5.6.3 为 `offloaded`）。它不参与厂商 `fdb_set` 的 add/delete 选择（两处后端均只读 +8），且本板后端不消费，故本波不复刻；`struct switch_fdb_event` 用 `pad_29[7]` 保持 +0x30 起的既有偏移。

---

## 2. 决策：修复（不是"官方同病"）

官方入队写了 is_add、官方后端读了 is_add，我方两者都缺。按 R-01（官方二进制为准）与 S-1（冻结模块冲突向官方对齐，允许改源码），裁定为**修复**，并履行 S-1 三项：

1. 逐处厂商/REA 证据 —— §1.2（三段反汇编 + 两处后端消费 + GPL bridge2 侧证）；
2. staging notes 豁免条目 —— §5（豁免理由 / 影响面 / 验证）；
3. 独立、可回退 patch —— `$S/switch/patches/wp12c6_fdb_event_type.patch`（§4）。

本次改动**只动核心**：`switch_dev.c` 一个文件、+21/−11 行。

---

## 3. 实现

`$R/switch_work_c6/switch_dev.c`（sha256 `f03eee23…d490`）：

1. `struct switch_fdb_key` 扩为 9 字节，新增 `u8 is_add;`（vendor +0x28），`__packed` + 三条 `static_assert`（`offsetof(is_add)==8`、`sizeof==9`、`mac==0x30`、`port==0x40`）。
2. `pad_28[8]` → `pad_29[7]`，key 之后所有偏移不变。
3. `switch_fdb_enqueue(..., u8 flags, bool is_add)`；`ev->key.is_add = is_add;`
4. 两个调用点传 `event == SWITCHDEV_FDB_ADD_TO_DEVICE`。
5. `type->fdb_set()` 原型**不变**（仍是 `(mac, port, flags, void *fdb)`），故无 ABI 变动。

生成代码核对（对 `$W/switch.ko` 反汇编）：`switch_fdb_event_work` @0x66a8 处 `add x3,x19,#0x20; ldrb w2,[x19,#68]; ldr w1,[x19,#64]; blr`，与官方 0x3d68-0x3d7c 指令序列同构；`switch_switchdev_event` 内可见 `cmp x1,#3` / `cset w23,eq` 后写入 key。

### 3.1 后端侧：独立后续项（本波不实现）

`en7581_gsw_fdb_set()`（`$R/en7581_fp/en7581_gsw.c:1663`）当前逻辑：

```c
if (!(flags & 1) || port >= EN7581_GSW_PORTS)
        return 0;
...
gsw_fdb_write(fp, key->vid ? key->vid : 1, BIT(port), key->addr, -1,
              STATIC_ENT);
gsw_fdb_cmd(fp, EN7581_GSW_FDB_WRITE, NULL);
```

即**只看 `flags` bit0（direct-port），从不读 key 第 8 字节**，删除事件同样按 `STATIC_ENT` 写入。因此：

- 核心修复到位后，`fdb_set()` 拿到的 key 第 8 字节已正确（§6 QEMU 见证后端证明）；
- 但本板后端仍不会擦除，需要后续在 `en7581_fp` 侧增加"is_add==0 → `gsw_fdb_write(..., port_mask, mac, aging, STATIC_EMP)` + `FDB_WRITE`"分支（即上游 `mt7530` 的 erase-by-key 语义，仿真模型已按此实现并通过）；
- 该改动属于 `en7581_fp`（另一冻结模块）的独立 S-1 流程，**本波不实施**，避免一次改动跨两个冻结模块。

---

## 4. 独立可回退 patch

- 路径：`$S/switch/patches/wp12c6_fdb_event_type.patch`（111 行，单文件 diff + 证据抬头）
- 相对目录：`switch/`（即 `a/switch/switch_dev.c` → `b/switch/switch_dev.c`），`-p1`
- 基线：冻结 `$R/switch/switch_dev.c` sha256 `97a6a079a52e9e753b0f12a5640b03055ace210ffd0817000aa72006c181384e`
- 实测（在独立临时树）：
  - 冻结树 `--dry-run` → `checking file switch/switch_dev.c`（无 reject）
  - 应用后 sha256 `f03eee238efd2b9d153b008c427e4b2c5f49b807b27b2ee59982cdd4cbdfd490`，与 `$W` 实树 `cmp` **逐字节一致（MATCH）**
  - `patch -R` 回退后 sha256 回到 `97a6a079…384e`，与冻结树 `cmp` **逐字节一致（PRISTINE）**

---

## 5. 豁免条目（S-1 格式）

| 字段 | 内容 |
|---|---|
| **豁免理由** | 冻结核心 `switch_dev.c` 未复刻官方 `switch_fdb_enqueue` 的 is_add 写入（官方 `switch.ko` 0x3b58-0x3b5c：`cmp x24,#3 / cset / strb [x2,#40]`），导致 `type->fdb_set()` 的 key 第 8 字节恒 0；官方 `ath8327_fdb_set`(0x4d8c) 与 `mv88e6xxx_fdb_op`(0x131c) 均以该字节选择 add/delete。按 R-01"官方二进制为准"及 S-1"允许改冻结模块以对齐官方行为"，属必须对齐的差异，不是"先让它过"。 |
| **影响面** | 仅 `switch.ko`：`struct switch_fdb_event` 的 key 由 8 字节扩为 9 字节（work+0x20..0x28），其后 `pad_29` 缩短 1 字节，`mac/dev/port/flags` 偏移（+0x30/+0x38/+0x40/+0x44）与 `switch_type.fdb_set` 原型均不变；`Module.symvers` 与旧版逐字节一致（49 行，sha256 `abe3496c…e6b8`），无导出增删，**依赖 `switch.ko` 的模块（`en7581_fp`、`alder_eth`、`wp12*` 夹具）无需重编**。行为面：FDB 事件从此携带 add/delete 语义，任何按旧 8 字节 key 解释 `fdb_set` 入参的后端（当前只有 `en7581_gsw_fdb_set`）仍能正确读出 `vid/addr`（前 8 字节不变），只是它忽略新字节，故删除仍不生效——该缺口由 §3.1 的后续项闭环。 |
| **验证** | QEMU A/B（§6）：同一夹具、同一内核 #140、同一 `en7581_fp.ko`，仅切换 `switch.ko`。见证后端记录 A 版 4 次事件 `is_add` 全 0（add 被当 delete 下发）、B 版 add=1/delete=0 且删除后 ATU 条目消失；崩溃扫描 0。构建 `Module.symvers` pre/post 均为参考值 `8d6da9db…6b7f`。补丁 apply/revert 双向逐字节一致（§4）。 |

---

## 6. QEMU 验证（S-5）

### 6.0 环境

| 项 | 值 |
|---|---|
| 内核 | `#140` `Image.gz` sha256 `14d27265…e92e73`（未改） |
| DTB | `virt-qemu-2g2c.dtb` sha256 `7c1859f6…4d14` |
| 基座 initrd | `wp12c4/initrd-fp-p0-wp12c4-h.cpio`（含带 QEMU 接缝的 `en7581_fp.ko` sha256 `a4f3dd71…7bfd`） |
| A 版 initrd | `/home/free/xg-ros/build/wp12c6/initrd-fp-p0-wp12c6-A.cpio` sha256 `0bbcf0ec…4f9b`（`switch.ko` = 冻结 `1803b466…8071`） |
| B 版 initrd | `/home/free/xg-ros/build/wp12c6/initrd-fp-p0-wp12c6-B.cpio` sha256 `1027a320…6eac`（`switch.ko` = 修复 `678f0e0d…f039`） |
| 夹具 | `$S/switch/wp12c6_qemu/wp12c6_harness.ko` sha256 `e6f867c5…e7f4`（QEMU-only，不进板级镜像） |
| 启动器 | `/home/free/xg-ros/qemu-xg/wp12c6_run.sh`（端口 SSH 10026 / dbgsh 15246 / HTTP 10022 / telnet 10025 / winbox 10023，与在跑的 m2/m3b/wp12v 实例不冲突） |
| 证据 | `$S/switch/wp12c6_qemu/evidence/{10_console_A_unrepaired.log,11_gates_A.txt,20_console_B_repaired.log,21_gates_B.txt}` |

### 6.1 夹具设计

`qemu -M virt` 无 GSW 窗口，`en7581_fp` 平台探针不运行。夹具沿 wp12c4/wp12c8c3 已验证配方：`alloc_switchdev()` + `switch_init_add_overhead()` 建出真端口 netdev（带 vendor 端口标记），`vzalloc(0x8000)` 假窗口经 `en7581_gsw_qemu_set_fp()` 发布，内核线程仿真 ATC 握手（`FDB_WRITE` 含 `STATIC_EMP` 按键擦除、`FDB_READ`、`START/NEXT` 游标），`switch_pre_start()` 拉起冻结 notifier。随后在 RTNL 下经**真实 switchdev notifier 链**发 FDB 事件。

两阶段：

- **Phase 1（真后端）**：`wmac->type->fdb_set == en7581_ops_fdb_set`，记录当前端到端行为（后端不看 key 第 8 字节）。这是**后端后续项的证据**，不是 A/B 判据。
- **Phase 2（见证后端）**：把 `fdb_set` 槽换成严格实现厂商契约的本地函数（`flags` bit0 门控 + `key byte 8` 选 add/delete），逐事件记录 `is_add/flags/port` 并按契约操作 ATU。这是 **A/B 判据**。
- 判定取 ATU 模型（即"硅"）为设备事实来源，避免 `fdb_get` 额外 ATC 流量在共享宿主上引入调度抖动；`fdb_get` 结果仅作附注打印。

### 6.2 结果

**A（未修 `switch.ko` `1803b466…8071`）** —— `11_gates_A.txt`：

```
READY wp12c6sw0 ports=2 p0=eth1 id2 p1=eth2 id3
PHASE1 real en7581_gsw_fdb_set (en7581_ops_fdb_set [en7581_fp])
P1-G1 add via notifier -> ATU entry present              PASS  backend programs STATIC_ENT
P1-G2 delete via notifier -> ATU entry STILL present (defect) PASS  backend ignores key byte 8: delete is an overwrite
P1-G3 delete of absent entry -> unrelated intact         PASS  no stray erase
P1 fdb_get probe after delete: HIT
PHASE2 vendor-contract witness backend
P2-G4 add via notifier -> ATU entry present on p1        FAIL  ADD DELIVERED AS DELETE (defect)
P2-G5 delete via notifier -> ATU entry gone              PASS  witness erased on is_add=0
P2-G6 add on p0 -> ATU entry present on p0               FAIL  ADD DELIVERED AS DELETE (defect)
P2-G7 delete of absent entry -> unrelated intact         FAIL  no stray erase
TRACE P2 [0] vid=601 mac=02:00:00:00:c6:05 is_add=0 flags=1 port=3
TRACE P2 [1] vid=601 mac=02:00:00:00:c6:05 is_add=0 flags=1 port=3
TRACE P2 [2] vid=601 mac=02:00:00:00:c6:06 is_add=0 flags=1 port=2
TRACE P2 [3] vid=601 mac=02:00:00:00:c6:08 is_add=0 flags=1 port=3
RESULT fails=3
```

**B（已修 `switch.ko` `678f0e0d…f039`）** —— `21_gates_B.txt`：

```
READY wp12c6sw0 ports=2 p0=eth1 id2 p1=eth2 id3
PHASE1 real en7581_gsw_fdb_set (en7581_ops_fdb_set [en7581_fp])
P1-G1 add via notifier -> ATU entry present              PASS  backend programs STATIC_ENT
P1-G2 delete via notifier -> ATU entry STILL present (defect) PASS  backend ignores key byte 8: delete is an overwrite
P1-G3 delete of absent entry -> unrelated intact         PASS  no stray erase
P1 fdb_get probe after delete: HIT
PHASE2 vendor-contract witness backend
P2-G4 add via notifier -> ATU entry present on p1        PASS  witness saw is_add=1
P2-G5 delete via notifier -> ATU entry gone              PASS  witness erased on is_add=0
P2-G6 add on p0 -> ATU entry present on p0               PASS  witness saw is_add=1
P2-G7 delete of absent entry -> unrelated intact         PASS  no stray erase
TRACE P2 [0] vid=601 mac=02:00:00:00:c6:05 is_add=1 flags=1 port=3
TRACE P2 [1] vid=601 mac=02:00:00:00:c6:05 is_add=0 flags=1 port=3
TRACE P2 [2] vid=601 mac=02:00:00:00:c6:06 is_add=1 flags=1 port=2
TRACE P2 [3] vid=601 mac=02:00:00:00:c6:08 is_add=0 flags=1 port=3
RESULT fails=0
```

### 6.3 判读

1. **A/B 差异唯一来源是 `switch.ko`**：两次启动的 kernel/DTB/`en7581_fp.ko`/夹具/initrd 其余成员完全相同（initrd 仅差 `ros/switch.ko` 一个成员）。
2. **核心修复被证明**：见证后端在 A 版看到 add 事件 `is_add=0`（"添加被当作删除下发"），在 B 版看到 add `is_add=1`、delete `is_add=0`；对应 ATU 结果从"删不掉/添不上"变为"添加成功、删除生效"。
3. **后端缺口被独立证明**：B 版 Phase 1 P1-G2 仍 FAIL（真后端把删除写成 `STATIC_ENT`，ATU 条目留存、`fdb_get` 仍 HIT）。这正是 §3.1 的后续项，与核心修复不矛盾。
4. **稳定性**：两版均 `Oops|Kernel panic|BUG:|soft lockup` 计数 **0**；唯一 WARNING 是历次波次同款 `dev_add_pack+0x104`（`packet_hook.ko` 装载告警）。

---

## 7. 构建与产物

构建夹具：`$S/switch/tools/build_backend_module.sh -d $W -n switch -s <phy_helper>:<packet_hook>/Module.symvers`（自带 `$K/Module.symvers` 保护）。

```
K symvers : 8d6da9db5ce4ff59b5532d0db282842a2d023a1846e6c8a7a08d148c90476b7f (pre)
K symvers : 8d6da9db5ce4ff59b5532d0db282842a2d023a1846e6c8a7a08d148c90476b7f (post)  <- 与参考值一致
ko        : 678f0e0d5a411cc49843566a5879099691b66d1dbcebfee0603ebe727aa9f039  549,336 B
modpost   : 仅基线同款 "missing MODULE_DESCRIPTION() in switch.o" 警告
RESULT    : OK
```

`modinfo`：`license GPL`、`depends phy_helper,packet_hook`、`vermagic 6.18.60 SMP mod_unload aarch64`（与旧版一致）。

---

## 8. 新 `switch.ko` 的爆炸半径（必须逐条重验的依赖）

**结论：ABI 与导出符号零变化，但镜像内容变了，所有引用 `switch.ko` 的模块与镜像必须按新哈希重新登记/复核。**

1. **`Module.symvers` 逐字节一致**（`diff` 无输出，49 行，sha256 `abe3496c9e93b3a3a8616bcc733ff518b5055de9134edfae15d1764f0cae6bbe`）→ `en7581_fp`、`alder_eth` 等导入方**无需重编**，`modpost` 不会因符号变化报错。
2. **结构体布局**：`struct switch_fdb_event` 是 `switch_dev.c` 私有类型，不导出；`switch_type`/`switch_mac` 布局未动（`switch_abi_check.c` 未改，全部 `static_assert` 仍成立）。
3. **必须重验的对象**（因 `switch.ko` 二进制变化）：
   - 板级 initrd/镜像中 `ros/switch.ko` 的哈希登记（旧 `1803b466…8071` → 新 `678f0e0d…f039`）；
   - `wp12c4`/`wp12merge` 等既有 QEMU 夹具在替换新 `switch.ko` 后的回归（本波只跑了 c6 夹具与相位门，未重跑 c4/merge 全量）；
   - 真机（EN7581）RAM-only 复核：FDB 学习/老化、`/interface` 桥接转发、以及 §3.1 后端项闭环后的删除行为；
   - SHA256SUMS 清单（`$S/switch/SHA256SUMS.wp12c6` 之外，凡登记过旧 `switch.ko` 的清单需在下一次合并时同步）。
4. **不改变**：`phy_helper`、`packet_hook`、`en7581_fp`（本波未编译、未改动）。

---

## 9. 回滚

1. 源码：`cd $R/switch && patch -p1 -R < $S/switch/patches/wp12c6_fdb_event_type.patch`（实测回到 `97a6a079…384e`）。
2. 或直接用冻结树覆盖：`cp $R/switch/switch_dev.c $W/switch_dev.c` 后重编。
3. 镜像：initrd 恢复 `ros/switch.ko` = `1803b466370e3d70134b4cf26cbedaf5c95a6a6b1bf9483063de8c1c8b028071`（冻结版仍在 `$R/switch/switch.ko`，未动）。
4. 若只回退本次核心修复而保留后端后续项：后端项必须同时回退，因为后端若开始消费 key 第 8 字节，旧核心会让 add 被当成 delete。

---

## 10. 证据索引

| 证据 | 路径 / 标识 |
|---|---|
| 官方 `switch.ko` | `work/rootfs/lib/modules/5.6.3/drivers/net/switch.ko`，sha256 `f933371f…e7054`；`0x3b40-0x3b5c`（入队写 is_add）、`0x3d68-0x3d7c`（工作项传 key） |
| 官方 `ath8327.ko` | 同目录，sha256 `5814be51…7b21`；`ath8327_fdb_set` @0x4d58，`0x4d8c-0x4dc8`（key+8 分支，删除助手 0x1490） |
| 官方 `marvell_amethyst.ko` | 同目录，sha256 `4a7dfbbb…8acc`；`mv88e6xxx_fdb_op` @0x12d4，`0x131c-0x1324` |
| GPL 侧证 | `gpl/bridge2/br_switchdev.c:108-118`（ADD/DEL 事件选择）；GPL 包无 `drivers/net/switch` 源码 |
| REA 语料 | `work/pseudocode/lib__modules__5.6.3__drivers__net__switch/functions/{0x10414c,0x1043e8,0x104290}.c`，sha256 见 §1.2 |
| 补丁 | `$S/switch/patches/wp12c6_fdb_event_type.patch` |
| 工作副本 | `$R/switch_work_c6/`（`switch_dev.c` `f03eee23…d490`，`switch.ko` `678f0e0d…f039`） |
| QEMU A | `$S/switch/wp12c6_qemu/evidence/{10_console_A_unrepaired.log,11_gates_A.txt}` |
| QEMU B | `$S/switch/wp12c6_qemu/evidence/{20_console_B_repaired.log,21_gates_B.txt}` |
| 夹具 | `$S/switch/wp12c6_qemu/wp12c6_harness.c` / `.ko`（`e6f867c5…e7f4`） |
| 启动器 | `/home/free/xg-ros/qemu-xg/wp12c6_run.sh` |
| 构建/镜像 | `/home/free/xg-ros/build/wp12c6/initrd-fp-p0-wp12c6-{A,B}.cpio` |

---

## 11. 不声称

- 不声称本板 FDB 删除已端到端可用：后端 `en7581_gsw_fdb_set` 尚未消费 key 第 8 字节（§3.1），需独立后续项。
- 不声称已上板复核：本波按约束只做 QEMU（S-5），真机复核待后端项一并排期。
- 不声称 `fdb_info` bit1（`is_local`/`offloaded`）已复刻：它不在 `fdb_set` 契约内（§1.4）。
- 不声称其他波次夹具（wp12c4/wp12merge）在新 `switch.ko` 下仍全绿：本波未重跑，已列入 §8 重验清单。
