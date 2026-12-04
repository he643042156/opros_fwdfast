# WP12 C5 — FDB 全表 dump（`+0x180 dump` / `+0x188 dump2`）+ QEMU 验证

- 日期：2026-12-03
- 角色：N3（C5 FDB 全表 dump）
- 范围：只改私有工作副本 `$W = .../fwdfast_kmod/en7581_fp_work_c5`（3 个文件）；**冻结模块零改动**（`switch/` 未改）；官方二进制零改动；**未上板**（板子 OFF）；零 git（R-09）
- 依据：`$S/switch/wp12af_next_packages_register_facts.md`、`$S/switch/wp12c4_mdb_impl.md`、`$S/switch/wp12s_switch_contract_inventory.md` §3.4、`$R/switch/switch_port.c:2193-2200`、MT7531 RM §2.4.1、上游 `mt7530.c` `mt7530_port_fdb_dump`/`mt7530_fdb_read`/`mt7530_fdb_cmd`、官方 `net` / `switch.ko` / 五个厂商后端（REA 反汇编）
- 约定：`$R = .../fwdfast_kmod`、`$S = $R/realdevice_merge/staging/wp12`、`$K = .../ros-kernel/linux-6.18.60-realdev`

---

## 0. 结论速览

| 项 | 结果 |
|---|---|
| 槽位/ioctl | **`+0x188 dump2` ← 主设备 `0x89FC` 是 net 唯一实际发出的路径**；`+0x180 dump` ← `0x89FB` 在本版 net 中**不可达**（详见 §1）。两槽都实现（冻结核心两处都有判空与分派） |
| 算法 | 上游 `mt7530_port_fdb_dump()` 原样：`ATC.AC_CMD=4`(START, AC_MAT=0) → 逐条 `ATC=5`(NEXT)，按 `SRCH_HIT(bit13)`/`SRCH_END(bit14)` 终止，条目从 `TSRA1/TSRA2/ATRD` 解析；复用既有 `gsw_fdb_cmd`/`gsw_fdb_read`，单一 `fp->gsw_lock` 贯穿 |
| 迭代上界 | 硬上限 `EN7581_GSW_NUM_FDB_RECORDS + 8 = 2056` 次 ATC 命令；`SRCH_END` 不到达 → `-ETIMEDOUT`；**绝不无限自旋** |
| 写用户缓冲 | **不写**。net 的 0x89FC 缓冲只有 12 字节且 net 忽略返回值/不回读（§1.2）；槽位返回条目数。表数据经模块内快照 + debugfs `en7581_gsw/atu` 暴露 |
| 性能 | 全表 2048 条 ≈ 2048 次原子 ATC 轮询；`dump2`（10 tick 一次）**限流为 1 秒刷新一次**，其间返回缓存计数；`dump` 不限流。权衡见 §3 |
| 补丁 | `$S/switch/patches/wp12c5_fdb_dump.patch`（`-p1` 相对 `en7581_fp/`），对 `$M=en7581_fp_merge` apply→逐字节一致、revert→pristine，均实测（§5） |
| 新 `en7581_fp.ko` | sha256 `c02c85793c81ec4f0ba1e26e269f87e8368d4bf16c977366c215fecbaa4fa378`，1,306,920 B |
| `$K/Module.symvers` | 构建后 `8d6da9db…6b7f`（= 参考值，夹具自证） |
| QEMU 门 | C5.1–C5.9 共 **9 项全 PASS**（`C5 RESULT pass=9 fail=0`），全套 `M1=2/0 M3=12/0 M4=47/0 M5=11/0 M6=11/0 M7=9/0`，`dmesg` 零 Oops/BUG/panic/soft-lockup |
| 回归 | prod 模式 `wp12v_selftest` + `/ros/wp12v_ioctl` 全 PASS（§6.3） |
| EXPORT_SYMBOL | **0 新增**（三个改动文件与补丁 `^+EXPORT_SYMBOL` 计数均为 0） |
| 未做 | 真实 EN7581 硅上的 ATU 搜索时序（QEMU 用 RAM 模型替代硅）；net 侧对 0x89FC 返回值的消费（它不看） |

---

## 1. 槽位/ioctl 判定（读冻结代码 + 官方二进制，不猜）

### 1.1 冻结核心：两槽都可分派

`$R/switch/switch_port.c`（我方 6.18.60 重建的 `switch.ko`）：

```c
2193		case 0x89fb:	/* chip state dump */
2194			if (!type->dump)
2196			return type->dump(mac, udata);
2198			if (!type->dump2)
2200			return type->dump2(mac, udata);
```

- 入口只在**主设备** `switch_ioctl()`（`switch_port.c:2052` 注释段起）；端口设备的 `switch_port_ioctl_private()` 走 `0x89f0..0x89fe` + 默认分支（`switch_port.c:1921`：`0x89fb..0x89fd echo the descriptor`），**不触 dump**。
- 两槽签名 `int (*dump)(struct switch_mac *mac, void __user *ubuf)`（`switch/switch.h:375-376`，偏移 `+0x180`/`+0x188`），`ubuf` 即 `ifr->ifr_data` 用户指针。

### 1.2 官方 `net`：只发 0x89FC，且忽略结果

`net`（sha256 `fc7ab1e5…`，32 位 ARM）反汇编：

| 证据 | 内容 |
|---|---|
| `net 0x6dd08`（`FUN_0006dd08`）`0x6dd18` | `ldr r3,[r4],#88` → 对象 `+0x58` 即传给 ioctl 的缓冲 |
| `0x6dd2c` | `movw r2,#35324 @ 0x89fc`；`0x6dd34 bl nv::ifreqDataIoctl` |
| `0x6dd40-44` | 返回后**只** `strb r3,[r5,#1420]`（清自己的"已排程"字节），**不读缓冲、不看返回值** |
| `net 0x6f084` | `addTimer(looper, 10, FUN_0006dd08, obj)`（`0x6f0ac mov r1,#10`），即每 10 tick 一次 |
| 对象分配 `net 0x614e4` | `malloc(0x6ac)`，缓冲是对象内 `+0x58` 的 12 字节（`+0x58/+0x5c/+0x60`） |
| `0x89FB` 唯一发出点 `net 0x6dd50` | `movw r2,#35323 @ 0x89fb`，但该函数**不可达**：全文件无 BL 指向 `0x6dd50`、无字面量指针、唯一引用它的 `.rodata` 字（`0x1a8b7c`）所在 vtable 基址 `0x1a8b60` 在文件中**无任何引用** |

### 1.3 官方后端：两槽全 NULL（无格式可抄）

| 模块 | `+0x180`/`+0x188` |
|---|---|
| `switch.ko`（7.26，编译进 `{id 0x33, variant 0x27}` = 51/39） | `register_switch_type` 已导出但**从未调用**；config 只是 `CREV` 表数据（`.rodata+0x1830`），无 type 实例 |
| `alder_eth.ko`（type 41/39） | `.rela.data` 在 `+0x150..+0x1b0` 无任何重定位 → 两槽 NULL |
| `hk_eth` / `ath8327` / `marvell_amethyst` / `prestera_dx_mac` | 六实例同为 NULL（`wp12ab` §B.4 已核，本波复核 `.rela.data`） |

**判定**：`+0x188 dump2` ← `0x89FC`。`+0x180 dump` ← `0x89FB` 在本版 net 中无发送者；两槽都填（冻结核心两处都能分派），实现同一份代码。

> 由于官方没有任何 dump 格式（两槽 NULL、net 缓冲 12 字节且不回读），**任何向 net 缓冲写表的行为都是对着未知长度对象做猜测**。本实现因此选择：槽位只做"刷新快照 + 返回条目数"，绝不写 `ubuf`；表数据用模块自有格式经 debugfs 暴露。这是与官方"填 NULL"行为偏离最小、且唯一可证安全的做法（偏离登记见 §7 C5-G1）。

---

## 2. 走表算法

### 2.1 寄存器语义（MT7531 RM §2.4.1）

| 位/字段 | 含义 |
|---|---|
| `ATC.BUSY(15)` | 命令进行中；写 1 启动，轮询到 0 完成 |
| `ATC.SRCH_END(14)` | 线性搜索已到达表尾 |
| `ATC.SRCH_HIT(13)` | 线性搜索命中（命中时 `TSRA1/2`、`ATRD` 有效） |
| `ATC.ADDR_INVLD(12)` | 单条读/写目标无效（搜索命令不使用） |
| `ATC.AC_MAT(11:8)` | 多目标选择；`0` = 全部 MAC 条目 |
| `ATC.AC_CMD(2:0)` | `0`=单条读、`1`=单条写、`2`=清、`4`=START、`5`=NEXT |
| `TSRA1(0x84)` / `TSRA2(0x88)` | MAC[47:0]；TSRA2 低 12 位 = CVID |
| `ATRD(0x8c)` | Port map(7:4) / Ent status(3:2) / Age(31:24) |

### 2.2 实现（`en7581_gsw.c` 新增段）

```
1) gsw_fdb_cmd(FDB_START=4, &rsp)          # AC_MAT=0：从 0 号条目全表扫
2) for i in 0 .. EN7581_GSW_DUMP_ITER_MAX-1:
     if rsp & SRCH_HIT:  gsw_fdb_read() → 记录（MAC/VID/port_mask/aging/static）
     if rsp & SRCH_END:  done
     gsw_fdb_cmd(FDB_NEXT=5, &rsp)         # 失败 → -ETIMEDOUT
3) 超过上界仍未 SRCH_END → -ETIMEDOUT
```

- 复用既有助手 `gsw_fdb_cmd()`（`en7581_gsw.c:520`）、`gsw_fdb_read()`（`:559`），不新增锁：单一 `fp->gsw_lock`（`spin_lock_irqsave`）贯穿 START 到最后一个 NEXT；全段无睡眠（`gsw_poll` 为 `readl_poll_timeout_atomic`）。
- 与 `en7581_gsw_port_flush()`（`:1569`）、`en7581_gsw_fdb_get()`（`:1843`）同一游标惯用法。
- **R-10 范围断言**：`gsw_dump_assert_reg()` 对 `MT7530_ATC(0x80)`/`TSRA1(0x84)`/`ATRD(0x8c)` 运行期 WARN_ON_ONCE，限定在 ARL/ATU 窗口 `0x0000-0x0fff`（复用 C4 的 `EN7581_GSW_ARL_START/END` 与编译期 `static_assert`）。

### 2.3 迭代上界（board-killer 防护）

```c
#define EN7581_GSW_DUMP_ITER_MAX  (EN7581_GSW_NUM_FDB_RECORDS + 8)  /* 2056 */
```

- 硬件表 2048 条（MT7531 MTU，`en7581_gsw_regs.h:63`）。即使每条都有命中，最多 2048 次 NEXT + 1 次 START。
- `SRCH_END` 永不置位（命令引擎卡死）→ 2056 次后返回 `-ETIMEDOUT`，**不会在 `gsw_lock` 内无限循环**。QEMU C5.7 实证：模型抑制 SRCH_END 时返回 `-110` 且只发 1 次 START。

### 2.4 两槽主体

| 槽 | 函数 | 行为 |
|---|---|---|
| `+0x180 dump` | `en7581_gsw_dump()` | **强制**走表，返回条目数 |
| `+0x188 dump2` | `en7581_gsw_dump2()` | 走表 + **限流**（`EN7581_GSW_DUMP_MIN_INTERVAL = HZ`）；1 秒内重复调用返回缓存计数、不发 START |
| 快照读取 | `en7581_gsw_dump_snapshot_get()` | 拷贝 `{hdr, entry[]}`（32 B/条，最多 256 条），任何上下文安全 |
| debugfs | `en7581_gsw/atu`（既有文件改走此路径） | `count=… table=… truncated=… seq=…` + 逐条 `MAC VID port_mask aging static`；seq_printf 在锁外 |

### 2.5 改动文件（3 个，全部在 `$W`）

| 文件 | 改动 |
|---|---|
| `en7581_gsw.c` | 新增「ATU full-table dump」段（约 +244 行）：`gsw_dump_walk`、`gsw_dump_refresh_locked`、`en7581_gsw_dump/dump2/dump_refresh/snapshot_get`；`gsw_debugfs_atu_show` 改走有界走表（打印在锁外） |
| `en7581_gsw.h` | `struct en7581_gsw_dump_entry`（0x20，packed 语义）、`struct en7581_gsw_dump_hdr`（0x20）、`EN7581_GSW_DUMP_MAX=256`、四个原型 |
| `en7581_switch_ops.c` | `en7581_ops_dump/dump2` 包装 + ops 表 `.dump/.dump2`；文件头 NULL 清单移除 dump/dump2 并加 C5 说明 |

槽位重定位实证（`readelf -rW en7581_fp.ko`）：`en7581_switch_type`（`.data`，`+0x180` 起）内 `.rela.data` 偏移 `0x300→en7581_ops_dump`、`0x308→en7581_ops_dump2`；`0x300-0x180=0x180`、`0x308-0x180=0x188`，恰为 `+0x180/+0x188`。

---

## 3. 性能说明（`net` 每 10 tick 轮询 0x89FC）

- 一次全表走表 ≈ 表内条目数次 NEXT（最多 2048），每次一条原子 `readl_poll_timeout_atomic`（20 µs 步进、20 ms 超时）。空表 1 次 START 即 `SRCH_END`。
- `net` 每 10 tick 调一次 `0x89FC`。若每次都全表扫，2048 条时约每秒数十次全扫，长时间占用 `gsw_lock` 会拖慢同锁上的 `port_xmit` 等路径。
- 因此 `dump2` **限流为 1 秒刷新一次**（`time_before(jiffies, gsw_dump_stamp + HZ)` 时直接返回缓存计数）；`dump`（0x89FB，无定时器）不限流。
- **权衡**：`net` 的 10 tick 轮询拿到的是"最多 1 秒旧"的计数（它本就不看返回值），换来有界的锁占用。表数据本身由 debugfs 读取时强制刷新，不存在陈旧问题。若板级实测认为 1 秒过频/过疏，改 `EN7581_GSW_DUMP_MIN_INTERVAL` 一处即可。

---

## 4. 构建

夹具：`$S/switch/tools/build_backend_module.sh -d $W -n en7581_fp`（自带 `$K/Module.symvers` 保护）。

```
K symvers : 8d6da9db…6b7f (pre) == (post) == reference   PASS
ko        : en7581_fp.ko  1,306,920 B
ko sha256 : c02c85793c81ec4f0ba1e26e269f87e8368d4bf16c977366c215fecbaa4fa378
modpost   : 仅基线同款 "missing MODULE_DESCRIPTION() in en7581_fp.o" 警告
EXPORT    : 0（gsw.c/gsw.h/switch_ops.c 与补丁 ^+EXPORT_SYMBOL 均为 0）
RESULT    : OK
```

`$K/Module.symvers` 实测 `8d6da9db5ce4ff59b5532d0db282842a2d023a1846e6c8a7a08d148c90476b7f`（= 要求值）。

---

## 5. 补丁（独立、可回退、`-p1`）

- 路径：`$S/switch/patches/wp12c5_fdb_dump.patch`（sha256 `79f9334f16b60bd8fb81f0a64c6d0055800143d351889dd09222f79dd4316ae5`）
- 相对目录：`en7581_fp/`（`a/en7581_gsw.c` → `b/en7581_gsw.c`；与 C1/C2/C4 同约定，`-p1` 落在 `en7581_fp/` 内）
- 基线：`$M = $R/en7581_fp_merge` 的 `en7581_gsw.c`/`en7581_gsw.h`/`en7581_switch_ops.c`
- 实测（§5.1）：
  - `patch -p1 --dry-run` 三文件全 `checking file`（无 reject）
  - 应用后与 `$W` 实树**逐字节一致**（3/3 `MATCH`）
  - 回退后与 `$M` **逐字节一致**（3/3 `PRISTINE`）

---

## 6. QEMU 验证（S-5）

### 6.0 环境

| 项 | 值 |
|---|---|
| 内核 | `#140` `Image.gz` sha256 `14d27265…e92e73`（未改） |
| DTB | `virt-qemu-2g2c.dtb` sha256 `7c1859f6…4d14` |
| 基座 initrd | `wp12merge/initrd-fp-p0-wp12merge.cpio`（1569 成员） |
| 本波 gate initrd | `initrd-fp-p0-wp12c5-gate.cpio` sha256 `ae481ca0…5d9e`，112,609,200 B（替换 `ros/en7581_fp.ko` + `ros/wp12merge_gate.ko`） |
| 本波 prod initrd | `initrd-fp-p0-wp12c5-prod.cpio` sha256 `afadfa46…1cfa`（替换 `ros/en7581_fp.ko`，带 `wp12v_selftest.ko`） |
| 启动器 | `/home/free/xg-ros/qemu-xg/wp12c5_run.sh`（端口 SSH 10034 / dbgsh 15254 / HTTP 10040 / telnet 10043 / winbox 10041，与他代理实例不冲突） |
| 门模块 | `$R/wp12c5_qemu/wp12merge_gate.ko` sha256 `ef6f6010…8286`（QEMU-only，不进板级镜像） |
| 证据 | `$S/switch/wp12c5_qemu/evidence/{10_console.log,11_prod_console.log,20_gates.log,40_regression_wp12v.log}` |

### 6.1 门构造

在 merged 门（`wp12merge_qemu`）基础上加 `merge_gate_c5.c`，并把 ATU 模型从"仅 READ/WRITE/FLUSH、64 条"扩为"含 START/NEXT 线性搜索、2048 条"（`merge_gate_core.c` 新增 `atu_search()`/`mg_atu_seed/flush/count/set_search_mode/search_starts`）。门的 C5 部分**直接调 `wmac->type->dump/dump2`**（即冻结核心在 `switch_port.c:2196/2200` 处的同一调用），条目经模型 ATU 播种、后端走真实的 `gsw_fdb_cmd()`/`gsw_fdb_read()` 打包与轮询。

### 6.2 门结果（`20_gates.log`，最终运行）

```
C5.1 empty table -> count 0 (ret=0 n=0 status=0)                      PASS
C5.2 seeded dump -> 3 entries (ret=3 n=3 trunc=0 status=0 model=3)    PASS
C5.3 entry fields (MAC/VID/port_mask/static) all match (0x7)          PASS
C5.4 dump2 (+0x188) returns 3 entries (ret=3 n=3)                     PASS
C5.5 rate-limited dump2: cached count, no new START (ret=3 new=0)     PASS
C5.6 dump forces exactly one new START (ret=3 new=1)                  PASS
C5.7 no SRCH_END -> -ETIMEDOUT, single START (ret=-110 new=1)         PASS
C5.8 port path has no dump slot (master-only, en7581_ops_dump2)       PASS
C5.9 truncation: model=300 ret=256 n=256 trunc=1 status=0             PASS
C5 RESULT pass=9 fail=0
RESULT M1=2/0 M3=12/0 M4=47/0 M5=11/0 M6=11/0 M7=9/0
```

- **装载干净**：`Oops|Kernel panic|BUG:|soft lockup` 计数 **0**；`FAIL` 计数 **0**；唯一 `WARNING` 是基线同款 `dev_add_pack+0x104`（`packet_hook.ko` 装载告警，历次波次均有）。
- **终止性**（C5.1/C5.7）：空表 1 次 START 干净返回 0；模型抑制 `SRCH_END` 时后端在上界内返回 `-ETIMEDOUT`，只发 1 次 START、无自旋、无 soft-lockup。
- **反证**（C5.8）：端口设备的 ioctl 私有分发（`switch_port.c:1921`）对 `0x89fb..0x89fd` 只回显描述符，`type->dump2` 仅在主设备路径可达；门同时打印 `%ps` 证实槽位指向 `en7581_ops_dump2`。
- **C5.9 截断**：300 条有效条目、快照容量 256 → 返回 256、`truncated=1`、`status=0`，与设计一致（首次跑因断言写成 `ret==300` 而 FAIL，修正断言后 PASS；实现本身未改）。

### 6.3 wp12v `fdb_set/fdb_get` 自测回归（`40_regression_wp12v.log`）

prod 模式（`/en7581_fp.ko` 为本波产物 + `wp12v_selftest.ko`）：

```
wp12v_selftest: type id=51 variant=39 fdb_set=en7581_ops_fdb_set fdb_get=en7581_ops_fdb_get (+0x108/+0x110)
wp12v_selftest: sub11 key-fault ret=-22 -> PASS slot taken (key copy attempted)
wp12v_selftest: sub11 mapped ret=0 … -> PASS vendor-parity
用户态 /ros/wp12v_ioctl wp12vsw0:
  0x89fa/0x89f0/0x89f1/sub9/sub4 全 ret=0
  key-fault ret=-1 errno=22 -> PASS_SLOT_TAKEN
  mapped ret=0 -> PASS_VENDOR_PARITY
```

→ 既有 FDB 槽位、ioctl 面与冻结分派**无回归**。

### 6.4 QEMU 的证明边界

- 证明：两槽已填并指向后端真身；`START/NEXT + SRCH_HIT/SRCH_END` 走表在真实 `gsw_fdb_cmd()` 打包/轮询下正确终止；命中字段正确解析；空表/无 `SRCH_END` 两种边界都干净退出；限流语义；截断语义；wp12v 回归。
- 不证明：真实 EN7581 GSW 窗口下 ATC 线性搜索的实际时序与 `SRCH_END` 到达条件（QEMU 用 RAM 模型替代硅）；net 对返回值的消费（它不看）。属板级任务（§7）。

---

## 7. 明确遗留与标记

| 编号 | 类型 | 内容 |
|---|---|---|
| C5-G1 | 行为偏离（已登记） | 官方六个后端两槽全 NULL、net 的 0x89FC 缓冲仅 12 字节且不回读，故无官方 dump 格式。本实现让两槽"刷新快照 + 返回条目数、不写用户缓冲"，表数据经 debugfs。这是把 NULL→有实现的**最小可证安全偏离**；若后续取得官方 dump 格式证据，按 S-1 重新对齐 |
| C5-G2 | 板级待验 | 真实 ATU 的 `SRCH_END` 时序、2048 次 NEXT 的最坏锁占用仅板级可证；QEMU 为 RAM 模型 |
| C5-G3 | 性能取舍 | `dump2` 1 秒限流 → net 轮询拿到最多 1 秒旧计数（net 本就不看）；可用 `EN7581_GSW_DUMP_MIN_INTERVAL` 单点调整 |
| C5-G4 | 快照容量 | 模块快照上限 256 条（`EN7581_GSW_DUMP_MAX`）；超过时返回 256 并置 `truncated=1`。debugfs 文本视图同受此限。全 2048 条如需完整导出，后续可加大 `EN7581_GSW_DUMP_MAX`（快照为静态数组，按 32 B/条增长） |

---

## 8. 回退

```sh
# 1) 回退源码（在 $M 上，或 $W 上）
cd <en7581_fp 父目录>
patch -p1 -R < $S/switch/patches/wp12c5_fdb_dump.patch
# 2) 重建
$S/switch/tools/build_backend_module.sh -d <en7581_fp> -n en7581_fp
# 3) 期望回到合并基线 en7581_fp.ko（wp12merge 产物 sha256 7138491c…e380）
```

回退后两槽回 NULL，`switch_port.c:2193/2197` 的 `!type->dump/dump2` 分支恢复为 `-EOPNOTSUPP`，net 的 0x89FC 轮询回到"静默忽略"的原状。

---

## 9. 自检

| 检查 | 结果 |
|---|---|
| 冻结模块零改动 | `switch/` 全部文件未触碰（仅阅读） |
| 不碰 `$M`/共享 `$R/en7581_fp`/他代理目录 | 只写 `$W` 三文件 + `$S` 交付物 + `$R/wp12c5_qemu`（私有）+ `/home/free/xg-ros/build/wp12c5` + 私有启动器 |
| `$K/Module.symvers` | `8d6da9db…6b7f`（构建后实测 = 参考值） |
| EXPORT_SYMBOL | 0 新增 |
| R-10 寄存器范围 | 运行期 `WARN_ON_ONCE` 限定 ARL/ATU `0x0000-0x0fff` |
| 不重复加锁 | 复用 `fp->gsw_lock`；快照用独立 `gsw_dump_lock`（仅保护模块内拷贝，不跨寄存器访问） |
| 迭代上界 | 2056 次 ATC 命令硬上限，`SRCH_END` 缺失 → `-ETIMEDOUT`（QEMU C5.7 实证） |
| QEMU 零 Oops | 计数 0（含 soft lockup） |
| 反证有效 | C5.8 端口路径无 dump 槽 + `%ps` 指向后端真身 |
| 回归 | 全套门 M1..M7 全 PASS + prod wp12v 内核/用户态 PASS |
| 补丁可逆 | apply→逐字节一致、revert→pristine，实测 |
| 未同步 Windows | 是（仅服务器） |
| 零 git | 是 |
