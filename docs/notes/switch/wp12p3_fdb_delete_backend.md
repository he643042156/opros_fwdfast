# WP12-P3：FDB 删除后端（`en7581_gsw_fdb_set` 消费 key 第 8 字节）

- 波次：wp12p3（P3）
- 日期：2026-12-03
- 角色：P3（C6 后端半场）
- 工作副本（唯一改动处）：`$W = /home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod/en7581_fp_work_p3`（由 `$M = .../en7581_fp_merge` 复制）
- 冻结模块零改动（`$R/switch`、`$R/switch_work_c6` 未触碰；C6 补丁仅用于 QEMU 门控）；官方二进制零改动；未上板；零 git；零 Windows 同步
- 约定：`$R = .../fwdfast_kmod`、`$S = $R/realdevice_merge/staging/wp12`、`$K = .../ros-kernel/linux-6.18.60-realdev`
- 依据：C6 记录 `$S/switch/wp12c6_fdb_delete.md` 与补丁 `$S/switch/patches/wp12c6_fdb_event_type.patch`；MT7531 参考手册；上游 DSA `mt7530.c`；官方 `ath8327.ko` 反汇编

---

## 0. 结论速览

| 项 | 结论 |
|---|---|
| 删除操作码 | **MT7531 家族没有独立的删除操作码**。手册 §2.4.1/`ATC` 定义 `AC_CMD` = `000` 读 / `001` 写 / `010` 清全表 / `100` 起始搜索 / `101` 下一次搜索，`011`、`110–111` 保留；`001` 条目明写 **"Supports modify, add, and remove"**。删除 = 单条目 **WRITE**，把条目 `STATUS` 清为 `00`（"Entry is empty"）。即 `gsw_fdb_write(..., STATIC_EMP)` + `EN7581_GSW_FDB_WRITE`，与上游 `mt7530_port_fdb_del()`（`mt7530.c:1773`）完全同构 |
| 与厂商 `0x60c=0x80000003` 的关系 | 那是 **AR8327 家族**（`ath8327.ko`）的 `AT_FUNC` 4 位操作码：`0x80000002`=load、`0x80000003`=purge。本板是 **MT7531 家族 EN7581 GSW**（ATC 3 位 `AC_CMD`，寄存器布局 0x74/0x78/0x7c/0x80/0x84/0x88/0x8c），**没有** purge 操作码；把 `0x80000003` 直接搬到本芯片是错的 |
| 代码改动 | `en7581_gsw.c` 的 `en7581_gsw_fdb_set()`：`key->is_add ? STATIC_ENT : STATIC_EMP`（+ 证据注释）；`en7581_gsw.h` 的 key 结构扩为 9 字节（`u8 is_add` @ offset 8） |
| 函数签名 | **不变**，仍是 `(struct switch_mac *mac, u32 port, u8 flags, void *fdb)`（`switch.h:353`），冻结核心只改 key 内容、不改调用约定 |
| QEMU A/B/C | A（旧核+旧后端）删除留存 `pass=5 fail=3`；B（新核+旧后端）**仍留存** `pass=5 fail=3`；C（新核+新后端）**删除生效** `pass=8 fail=0`；三次均 0 Oops/BUG/panic/soft-lockup |
| 全量回归 | 同一 `wp12p3_gate`（合并源码 + P3 后端）：C8 7/7（用户态 rc=0）、C3 12/12、C1 47/47、C2 11/11、C4 11/11；`RESULT M1=2/0 M3=12/0 M4=47/0 M5=11/0 M6=11/0`；0 崩溃 |
| 新 `en7581_fp.ko` | sha256 `3027f9bcfd7e57bdacdbcb9cc0d4b5254663531344cd7722295432b43cf7ec9b`，1,287,904 B（合并基线 `7138491c…e380`，1,287,776 B） |
| 导出符号 | **零增删**：新旧 ko 均无 `__ksymtab` 段（生产产物 export-free），补丁内仅注释提到 `EXPORT_SYMBOL` 一词 |
| `$K/Module.symvers` | 构建前后均 `8d6da9db5ce4ff59b5532d0db282842a2d023a1846e6c8a7a08d148c90476b7f`（构建脚本自证） |
| C4 MDB 交互 | **不受影响**：MDB 对象走 `type->mdb_set()`（+0xd8），FDB 事件走 `type->fdb_set()`（+0x108），两条独立分派；G5/G6 已证明 MDB 增删正常且不被无关 FDB 删除破坏 |

---

## 1. 删除操作码的确定（三项证据）

### 1.1 手册（权威）：MT7531 Reference Manual，§2.4.1 + ATC 寄存器

- 文档：`MT7531_switch_Reference_Manual_for_Development_Board.pdf`，v1.0（2019-09-05），830 页，sha256 `1bf2feba2cbb09ea88ef1559bee324a6ed77ef83f8bf66f5e2c7612c27604e33`（与 wp12af/wp12ah 已登记值一致）
- `ATC`（0x80）位域：`[2:0] AC_CMD`、`[11:8] AC_MAT`、`[12] ADDR_INVLD`、`[13] SRCH_HIT`、`[14] SRCH_END`、`[15] BUSY`（PDF p.45–46）
- `AC_CMD` 原文（PDF p.46）：

```
3'b000: Read command (single entry)
3'b001: Write command (single entry)
        NOTE: Supports modify, add, and remove
3'b010: Clean command (multiple entries)
3'b011: Reserved
3'b100: Start Search command (reset to 1st entry)
3'b101: Next Search command (next entry)
3'b110 to 3'b111: Reserved
```

- `2.4.1 MAC Address Table` 的 `STATUS` 字段（PDF p.12）：

```
3:2 STATUS   Address Entry Live Status
             2'b00: Entry is empty
             2'b01: Entry is dynamic and valid
             2'b10: Reserved
             2'b11: Entry is static and won't be aged out or changed by the hardware
```

> **裁定**：删除单条目没有专用 `AC_CMD`；正确做法是 `AC_CMD=001`（WRITE）+ `STATUS=00`。这正是 `STATIC_EMP=0` 写入后 `FDB_WRITE` 的语义，也是我们 C4 MDB 已在用的擦除路径。

### 1.2 上游 DSA（本硅族实现）：`mt7530.c`

```c
/* mt7530_port_fdb_del(), mt7530.c:1773-1787 */
u8 port_mask = BIT(port);
mt7530_fdb_write(priv, vid, port_mask, addr, -1, STATIC_EMP);
ret = mt7530_fdb_cmd(priv, MT7530_FDB_WRITE, NULL);
```

`mt7530.h` 注释原文："`STATIC_ENT` indicate that entry is static wouldn't be aged out and `STATIC_EMP` specified as erasing an entry"。`mt7530_fdb_cmd()` 的命令集恰为 `READ=0/WRITE=1/FLUSH=2/START=4/NEXT=5`，与手册 `AC_CMD` 逐项对应，**不存在**第 6 个删除命令。
同一文件 `mt7530_port_mdb_del()`（`:1852`）在成员表清空时同样以 `STATIC_EMP` 擦除，即 C4 的现有实现。

### 1.3 厂商二进制（对照，说明为什么不能照搬 `0x60c=0x80000003`）

`ath8327.ko`（5.6.3，sha256 `5814be51…7b21`）是 **AR8327 家族**后端，其 ATU 是 `0x600/0x604/0x608` 数据 + `0x60c` 功能寄存器，功能码是 **4 位 `AT_FUNC`**：

```
ath8327_fdb_set @0x4d58
  4d8c: 39402063  ldrb w3,[x3,#8]    ; key byte 8 = is_add
  4d90: 34000183  cbz  w3,4dc0       ; is_add==0 -> 删除助手
  4db4: bl 4c30 <ath8327_add_arl>    ; 添加 -> 0x60c = 0x80000002 (AT_FUNC=load)

删除助手 @0x1490
  14a8: mov w2,#0x80000003           ; AT_BUSY | AT_FUNC=purge
  14ac: mov w1,#0x60c
  14b0: bl  ath8327_write
```

`marvell_amethyst.ko` 的 `mv88e6xxx_fdb_op`（@0x12d4，`0x131c: ldrb w7,[x3,#8]`）同样读 key 第 8 字节——**"后端消费 key 第 8 字节"这一契约由两处独立厂商后端互证**，我们的 C6 核心修复（写该字节）与本 P3 后端修复（读该字节）都是对齐官方契约。

但 **`0x80000003` 的具体编码只属于 AR8327**：本板 `en7581_gsw.c` 的寄存器常量（`MT7530_ATA1 0x74 / ATA2 0x78 / ATWD 0x7c / ATC 0x80 / TSRA1 0x84 / TSRA2 0x88 / ATRD 0x8c`）与 `ATC_BUSY=BIT(15)`、`ATC_MAT(x)` 完全按 MT7531 手册布局，与 AR8327 的 `0x600` 段无关。强行移植会把未知语义写进 `0x80`，属红线。

> 证据文件：`$S/switch/wp12p3_qemu/evidence/{50_vendor_ath8327_disasm.txt,51_manual_evidence.txt}`

---

## 2. 代码改动

### 2.1 `en7581_gsw.h`：key 结构补第 9 字节

```c
struct en7581_gsw_fdb_key {
	u16	vid;
	u8	addr[ETH_ALEN];
	u8	is_add;		/* vendor +0x28: event == ADD_TO_DEVICE */
} __packed;
static_assert(offsetof(struct en7581_gsw_fdb_key, is_add) == 8);
```

前 8 字节布局不变，故与"未修复核心"（第 8 字节恒 0）二进制兼容；9 字节 key 与修复核心 `struct switch_fdb_key`（C6 补丁）逐字节对齐。

### 2.2 `en7581_gsw.c::en7581_gsw_fdb_set()`：读第 8 字节分流

```c
	/* flags bit0 = direct-port 门控（厂商两处后端同款），与 add/delete 无关 */
	if (!(flags & 1) || port >= EN7581_GSW_PORTS)
		return 0;

	spin_lock_irqsave(&fp->gsw_lock, lflags);
	gsw_fdb_write(fp, key->vid ? key->vid : 1, BIT(port), key->addr, -1,
		      key->is_add ? STATIC_ENT : STATIC_EMP);
	ret = gsw_fdb_cmd(fp, EN7581_GSW_FDB_WRITE, NULL);
	spin_unlock_irqrestore(&fp->gsw_lock, lflags);
```

- `is_add=1` → `STATIC_ENT`（与旧行为一致，add 不受影响）
- `is_add=0` → `STATIC_EMP`（写-miss 型 = 按键擦除）
- 删除不存在的 MAC：ATU 以 `{MAC,VID}` 匹配空槽，空槽永不命中，写入为空操作 → 不挂起、不误伤邻条目（QEMU G3 已证）
- 锁纪律不变（单一 `fp->gsw_lock`，`irqsave`，全程 `readl_poll_timeout_atomic` 无睡眠）
- 只碰 ARL/ATU 窗口 `0x74–0x8c`（函数体未新增任何寄存器）

### 2.2.1 生成代码核对（对新 ko 反汇编）

`en7581_gsw_fdb_set` 内可见：

```
a790: 39402065  ldrb w5,[x3,#8]     ; key byte 8 = is_add
a794: 52800066  mov  w6,#0x3        ; STATIC_ENT（is_add=1 分支）
```

与厂商 `ath8327_fdb_set` 的 `4d8c: 39402063 ldrb w3,[x3,#8]` 指令同构，证明后端确实按契约消费第 8 字节。

### 2.3 签名与 ABI

`switch.h:353` 的 `fdb_set` 原型未改；C6 已核实 `switch_type` 布局不变、`Module.symvers` 逐字节一致。本补丁不触碰 `switch_type`、不改任何导出。

### 2.4 C4 交互

- `switchdev` 的 `PORT_MDB/HOST_MDB` 对象经 `switch_port_obj_add/del()` → `type->mdb_set()`（+0xd8）；只有 FDB notifier（`switch_switchdev_event()`，厂商 0x104290）走 `type->fdb_set()`（+0x108）。**两条路径在冻结核心里就已分开**。
- `en7581_gsw_mdb_set()` 用 `gsw_mdb_atu_probe/commit()`，有自己的"最后成员消失才 STATIC_EMP"规则，**从不读 key 第 8 字节**，因此本补丁无法被 MDB 触达。
- QEMU G5/G6 实测：MDB 增删正常（G5a/G5b PASS），且一条无关 FDB 删除不破坏 MDB 条目（G6 PASS）。

---

## 3. 独立可回退 patch

- 路径：`$S/switch/patches/wp12p3_fdb_delete_backend.patch`（96 行：说明抬头 + `en7581_gsw.h`/`en7581_gsw.c` 两个 diff）
- 相对目录：`en7581_fp/`，`-p1`（`a/en7581_gsw.{h,c}` → `b/…`）
- 基线：`$M`（`en7581_fp_merge`）
- 实测（`/tmp/p3test`，`$M` 的独立拷贝）：
  - `--dry-run` → `checking file en7581_gsw.h` / `checking file en7581_gsw.c`，无 reject
  - 应用后与 `$W` 实树 `cmp` **逐字节一致**（`.c` `d176b372…646f`、`.h` `b2ee8d31…94d6`）
  - `patch -R` 回退后与 `$M` 原文件 `cmp` **逐字节一致**
- 补丁内 **零 `EXPORT_SYMBOL`**（生产 ko 无 `__ksymtab`；QEMU 脚手架一率走 kprobe 解析 text 符号，不需导出）

---

## 4. QEMU 验证（S-5）

### 4.1 环境（三次启动除注明外完全相同）

| 项 | 值 |
|---|---|
| 内核 | `#140` `Image.gz` sha256 `14d27265…e92e73` |
| DTB | `virt-qemu-2g2c.dtb` sha256 `7c1859f6…4d14` |
| 基座 initrd | 由 `wp12c6` A 版 initrd 解包后仅替换 `ros/switch.ko`、`ros/en7581_fp.ko`、新增 `ros/wp12p3_harness.ko` |
| A 版 | `initrd-wp12p3-A.cpio` `66ce62ea…2236`：`switch.ko`=`1803b466…8071`（冻结）、`en7581_fp.ko`=`7138491c…e380`（合并基线） |
| B 版 | `initrd-wp12p3-B.cpio` `ef75c33c…b279`：`switch.ko`=`678f0e0d…f039`（C6 修复）、`en7581_fp.ko`=`7138491c…e380` |
| C 版 | `initrd-wp12p3-C.cpio` `4d9ca0c3…5d96`：`switch.ko`=`678f0e0d…f039`、`en7581_fp.ko`=`3027f9bc…ec9b`（P3） |
| 夹具 | `$S/switch/wp12p3_qemu/wp12p3_harness.ko` `75008e24…5665`（QEMU-only） |
| 启动器 | `/home/free/xg-ros/qemu-xg/wp12p3_run.sh`（端口 10036/15256/10032/10035/10033） |
| 证据 | `$S/switch/wp12p3_qemu/evidence/{10,20,30}_console_*.log`、`{11,21,31}_gates_*.txt` |

### 4.2 夹具设计

沿用 C6/wp12c4/wp12merge 已验证配方：`alloc_switchdev()` + `switch_init_add_overhead()` 建真端口 netdev（`switch_port.c:2640` 的 `IFF_TX_SKB_NO_LINEAR = BIT(31)` 即厂商 switch-port 标记）；`vzalloc(0x8000)` 假窗口经 `en7581_gsw_qemu_set_fp()`（kprobe 解析）发布；内核线程仿真 ATC 握手（`FDB_WRITE` 含 `STATIC_EMP` 按键擦除、`FDB_READ` 返回 TSRA/ATRD）；`switch_pre_start()` 拉起冻结 notifier。随后在 RTNL 下经**真实 switchdev notifier 链**发 FDB/MDB 事件，判定取 ATU 模型（即"硅"）为设备事实。

门项：
- G1 ADD 经 notifier → ATU 有条目且在正确端口
- **G2 DEL 经 notifier → ATU 条目被擦除**（本补丁核心判据）
- G3 删除不存在的 MAC → 干净返回、邻条目不动
- G4 在 p0 加、p1 删同 key → 删除仍生效
- G5 PORT_MDB 增/删 → ATU 插入/擦除（C4 不受影响）
- G6 无关 FDB 删除不破坏 MDB 条目

### 4.3 A/B/C 结果

**A（旧核 + 旧后端）** —— `11_gates_A.txt`：

```
P3-G1 ADD via notifier -> ATU entry present on p1          PASS  backend programmed STATIC_ENT
P3-G2 DEL via notifier -> ATU entry ERASED                 FAIL  entry survived (backend gap)
P3-G3 DEL of absent MAC -> clean, neighbour intact         FAIL  no stray erase
P3-G4a ADD on p0 -> entry on p0                            PASS  add path p0
P3-G4b DEL on p1 -> same key erased                        FAIL  delete path p1
P3-G5a PORT_MDB add -> ATU entry on p0                     PASS  mdb path untouched by the delete fix
P3-G5b PORT_MDB del -> ATU entry erased                    PASS  mdb erase still works
P3-G6 FDB delete does not touch MDB entries                PASS  MDB survives an unrelated FDB delete
RESULT pass=5 fail=3
```

**B（新核 + 旧后端）** —— `21_gates_B.txt`：与 A **完全相同**（`pass=5 fail=3`），证明"只修核心不够"，正是本任务要补的后端缺口。

**C（新核 + 新后端）** —— `31_gates_C.txt`：

```
P3-G1 ADD via notifier -> ATU entry present on p1          PASS  backend programmed STATIC_ENT
P3-G2 DEL via notifier -> ATU entry ERASED                 PASS  entry erased
P3-G3 DEL of absent MAC -> clean, neighbour intact         PASS  no stray erase
P3-G4a ADD on p0 -> entry on p0                            PASS  add path p0
P3-G4b DEL on p1 -> same key erased                        PASS  delete path p1
P3-G5a PORT_MDB add -> ATU entry on p0                     PASS  mdb path untouched by the delete fix
P3-G5b PORT_MDB del -> ATU entry erased                    PASS  mdb erase still works
P3-G6 FDB delete does not touch MDB entries                PASS  MDB survives an unrelated FDB delete
RESULT pass=8 fail=0
```

三次启动崩溃扫描（`Oops|Kernel panic|BUG:|soft lockup`）均为 **0**。

> 注：A/B 版 G3 的 FAIL 需要单独说明。G3 的判据是"删除不存在的 g3 后，邻条目 g4 仍在"。旧后端把 g3 的删除当成 STATIC_ENT **插入**（`gsw_fdb_write(..., STATIC_ENT)`），于是 ATU 里凭空多出一条 `vid=700 mac=…:03` 的条目；`!atu_present(vid, g3)` 因此为假，G3 判 FAIL。这同样是"后端不识别删除"的直接表现（把删除写成了插入），与 G2/G4b 同根因。C 版 `STATIC_EMP` 使 g3 的写入成为空操作，G3 转 PASS。

### 4.4 全量回归（同一 `wp12p3_gate`，合并源码 + P3 后端）

门模块 `$S/switch/wp12p3_qemu/regress/wp12p3_gate.ko` `2a01279f…5bca`（由 `wp12merge_qemu/src` 复制、仅用 P3 的 `en7581_gsw.c/.h` 替换，并把 C4 G9 的直接 `fdb_set` 调用补 `k2.is_add=1`，见 §6）。initrd `initrd-wp12p3-R.cpio` `0ff6c021…7558`。

```
RESULT M1=2/0 M3=12/0 M4=47/0 M5=11/0 M6=11/0
```

- C8（用户态 `/ros/wp12p3_probe`，rc=0）：7/7 PASS（`42_c8_probe.log`）
- C3 12/12、C1 47/47、C2 11/11、C4 11/11（`41_regression_gates.txt`，共 83 条 PASS、0 条 FAIL）
- 崩溃扫描 0

---

## 5. 构建与产物

构建脚本：`$S/switch/tools/build_backend_module.sh -d $W -n en7581_fp -s "$R/switch/Module.symvers:$R/phy_helper/Module.symvers:$R/packet_hook/Module.symvers"`

```
K symvers : 8d6da9db5ce4ff59b5532d0db282842a2d023a1846e6c8a7a08d148c90476b7f (pre)
K symvers : 8d6da9db5ce4ff59b5532d0db282842a2d023a1846e6c8a7a08d148c90476b7f (post)  <- 与参考值一致
ko        : 3027f9bcfd7e57bdacdbcb9cc0d4b5254663531344cd7722295432b43cf7ec9b  1,287,904 B
modpost   : 仅基线同款 "missing MODULE_DESCRIPTION() in en7581_fp.o" 警告
vermagic  : 6.18.60 SMP mod_unload aarch64
depends   : switch,packet_hook,phy_helper
RESULT    : OK
```

---

## 6. 门控脚手架对既有 C4 G9 的一处必要适配（仅 staging）

`wp12merge_qemu/src/merge_gate_c4.c` 的 G9 直接调 `type->fdb_set()` 并 `memset(&k2,0,…)`——第 8 字节为 0。按新契约这是**删除**，会让 G9 的 `fdb_get` 回读落空。回归门因此在该调用点补 `k2.is_add = 1`（注释说明理由）。**这是 QEMU 门的适配，不是产品代码**；冻结源与 C4 生产实现均未改。它也反向证明本补丁的删除路径确实由第 8 字节驱动。

另：`wp12p3_probe.c`（用户态 C8 门）把日志探针串从旧 wp12ag 的 `music-window reg 0x6020` 改为当前合并树的 `probe off 0x6020 refused`（wp12ag 文档 §1.2 已记录该串变更；不改则 C8.b 的 delta 检查会假阴性）。

---

## 7. 回滚

1. 源码：`cd $W && patch -p1 -R < $S/switch/patches/wp12p3_fdb_delete_backend.patch`（实测回到 `$M` 逐字节一致）
2. 或直接 `cp $M/en7581_gsw.{c,h} $W/` 后重编
3. 镜像：板级 initrd 恢复 `ros/en7581_fp.ko` = 合并基线 `7138491c18855ca2731939b5bca763082f9505301a86b9895d7859e18fd2e380`
4. **与 C6 的绑定**：本后端消费 key 第 8 字节；若回退 C6 核心（回到 `1803b466…8071`），add 事件会被当作 delete（第 8 字节恒 0）→ **必须同时回退本补丁**，或至少确认核心已带 C6。

---

## 8. 证据索引

| 证据 | 路径 / 标识 |
|---|---|
| 补丁 | `$S/switch/patches/wp12p3_fdb_delete_backend.patch` |
| 新 ko | `$W/en7581_fp.ko` `3027f9bc…ec9b`；`en7581_gsw.c` `d176b372…646f`；`en7581_gsw.h` `b2ee8d31…94d6` |
| 手册 | `MT7531_switch_Reference_Manual_for_Development_Board.pdf` v1.0 sha256 `1bf2feba…e33`；§2.4.1（p.12 STATUS）、ATC/AC_CMD（p.45–46） |
| 手册摘录 | `$S/switch/wp12p3_qemu/evidence/{mt7531_rm_ATC_ACCMD.txt,mt7531_rm_MAC_table_STATUS.txt,51_manual_evidence.txt}` |
| 厂商反汇编 | `$S/switch/wp12p3_qemu/evidence/50_vendor_ath8327_disasm.txt`（`ath8327_fdb_set` 0x4d58、删除助手 0x1490、`add_arl` 0x4c30；`ath8327.ko` sha256 见文件尾） |
| 上游 DSA | `.../linux-6.18.60/drivers/net/dsa/mt7530.c:1773` `mt7530_port_fdb_del()`；`mt7530.h` `STATIC_EMP` 注释 |
| A/B/C 证据 | `$S/switch/wp12p3_qemu/evidence/{10_console_A_oldcore_oldbackend.log,11_gates_A.txt,20_console_B_newcore_oldbackend.log,21_gates_B.txt,30_console_C_newcore_newbackend.log,31_gates_C.txt}` |
| 回归证据 | `$S/switch/wp12p3_qemu/evidence/{40_console_full_regression.log,41_regression_gates.txt,42_c8_probe.log}` |
| 身份 | `$S/switch/wp12p3_qemu/evidence/00_identities.txt` |
| 夹具 | `$S/switch/wp12p3_qemu/wp12p3_harness.c/.ko`（`75008e24…5665`） |
| 回归门 | `$S/switch/wp12p3_qemu/regress/wp12p3_gate.ko`（`2a01279f…5bca`）、`wp12p3_probe`（`74884e1f…e8a5`） |
| initrd | `$S/switch/wp12p3_qemu/initrds/initrd-wp12p3-{A,B,C,R}.cpio` |
| 启动器 | `/home/free/xg-ros/qemu-xg/wp12p3_run.sh` |
| 清单 | `$S/switch/SHA256SUMS.wp12p3` |

---

## 9. 不声称

- 不声称已上板复核：按约束只做 QEMU（S-5），真机 EN7581 待排期复核删除与老化共存行为。
- 不声称对 `fdb_info` bit1（`is_local`/`offloaded`）做了复刻：C6 §1.4 已明确不在 `fdb_set` 契约内。
- 不声称 AR8327 的 `0x80000003` purge 语义可用在本芯片：见 §1.3，本芯片没有该操作码。
- 不声称 `flags` bit0 之外的语义：bridge-master 事件（`flags bit0=0`）仍按厂商后端惯例忽略 ATU 动作。
- 不声称 `wp12p3_gate` 是产品产物：它是把合并源码 + P3 后端 + 既有门对象编在一起的 QEMU 脚手架，仅用于回归。
