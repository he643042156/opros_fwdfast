# WP12ao — 集成债清点（Integration Debt Inventory）

- 日期：2026-12-03（CST）
- 角色：R4（只读清点波）。**零构建、零上板、零 git、零改动既有文件。**
- 范围：`$R=/home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod`、`$S=$R/realdevice_merge/staging/wp12`、Windows 镜像 `E:\project\ipq_router\XG-040G-MD\fwdfast\fwdfast_kmod\`
- 方法：`find`/`sha256sum`/`nm`/`strings`/`modinfo`/`patch --dry-run`/`cpio` 提取、逐文件比对、反向补丁重建原始基线
- 快照时刻：服务器 2026-12-03 17:40 CST（UTC 09:40）。**期间有并行 agent 在写 `$S/switch/`（wp12p4/wp12c5 仍在落盘），本报告以 17:40 快照为准；晚于此时间的改动不在册。**

---

## §0 结论：唯一最完整源码树是 X，它需要 Y 才完整

### 0.1 一句话

**最完整的"单一变体"源码树是 `$R/en7581_fp_work_p4`（= A 基线 + `wp12p4_write_guards.patch`，A+C），它缺 B（`wp12p3_fdb_delete_backend.patch` 的 `is_add` 删除语义）与 D（`wp12c5_fdb_dump.patch` 的 ATU dump）；没有任何现有树包含全部 A+B+C+D。**
**最完整的"权威基线"是 `$R/en7581_fp`（A，与生产板级件 `$R/en7581_fp_merge` 的 21 个源文件逐字节相同），它缺 B+C+D 三项。**
真正的"并集"（A+p3+p4+c5）在本波验证中可干净重建（`en7581_gsw.c` = `cbfffd323b2f5993c62b01ccb044687846fb3309c57c63eb32c4b8706ed68460`、`en7581_gsw.h` = `ae010de9fcde918dad98d33cac6bece4b9c5336d59a30489039ce827eb3152c6`、`en7581_switch_ops.c` = `a6e04aad8df7e0d135a43c0a6680d380f6d851ce9b69c6079022eaad5e70d9fd`），但**只存在于 `/tmp`（本波临时目录），尚未落到任何持久目录**。

### 0.2 三件必须合并的"主干"

截至 17:40，全部 P/C 波产物构成一个有向无环的补丁叠加，主干只有 3 个可叠加的增量（其余都是历史波、已被 `en7581_fp` 基线吸收）：

| 增量 | 补丁 | 当前承载树 | 该树缺什么 |
|---|---|---|---|
| A：五特性合并基线（C1/C2/C3/C4/C8 + 守卫扩到 0x61ff） | `patches/merged/*`（5 个）或单个 `merged/wp12merge_all.patch` | **`$R/en7581_fp` 与 `$R/en7581_fp_merge`（两树逐字节相同）** | p3、p4、c5 三项 |
| B：FDB 删除语义（key byte 8 `is_add`） | `patches/wp12p3_fdb_delete_backend.patch` | `$R/en7581_fp_work_p3`（仅 A+B） | p4、c5 |
| C：H1 类写守卫（`block_aclq_win`/`block_qos_win`/music 0444） | `patches/wp12p4_write_guards.patch` | `$R/en7581_fp_work_p4`（仅 A+C） | p3、c5 |
| D：ATU 全表 dump（`dump`/`dump2`） | `patches/wp12c5_fdb_dump.patch` | `$R/en7581_fp_work_c5`（仅 A+D） | p3、p4 |

**结论：`en7581_fp_work_p4` 是"单棵树特性最全"的一个（A+C，且是唯一含 0444 运行期守卫的树），但它不是并集。合并的最小充分集是 `en7581_fp` + p3 + p4 + c5 三个补丁（顺序无关，已验证三种顺序收敛到同一哈希）。**

### 0.3 关键判定

1. **`$R/en7581_fp` 与 `$R/en7581_fp_merge` 的 21 个源文件逐字节相同**（`diff -rq` 零差异），二者只是构建产物时间戳不同。`en7581_fp_merge` 是生产"板级件"（`7138491c…`），`en7581_fp` 是共享基线（`a2715681…`，同一源码、不同构建路径/调试信息）。**板级件 `7138491c` 已在 Boot #35/#36 上板验证：Boot #36 全门通过（G1–G9），Boot #35 在 G3 的已知 `0x6200` 边界单读处挂死（安全门，非回归）；board19 报告判定五特性真硅成立。它是当前唯一"真硅证明"件。**
2. **`$R/switch`（冻结核心）需要 `wp12c6_fdb_event_type.patch`**，当前 `switch_work_c6/switch.ko`（`678f0e0d…`）就是 `switch/` + 该补丁的产物；补丁可精确重建（`switch_dev.c` → `f03eee238efd2b9d…`），且导出符号集 `__ksymtab` 数量不变（49），只有 `switch_switchdev_blk_event` 地址偏移 0x20。
3. **没有任何目录同时含 `is_add` + `block_aclq_win` + `dump`**（已对 `$R` 下全部 15 个 `en7581_gsw.c` 副本做特征普查确认）。

### 0.4 合并后"完整"的判据（coordinator 可直接用）

并集树 `en7581_fp` + p3 + p4 + c5 应满足：

| 文件 | 期望 sha256（本波实测，全长） |
|---|---|
| `en7581_gsw.c` | `cbfffd323b2f5993c62b01ccb044687846fb3309c57c63eb32c4b8706ed68460` |
| `en7581_gsw.h` | `ae010de9fcde918dad98d33cac6bece4b9c5336d59a30489039ce827eb3152c6` |
| `en7581_switch_ops.c` | `a6e04aad8df7e0d135a43c0a6680d380f6d851ce9b69c6079022eaad5e70d9fd`（= c5 树的 ops） |
| `en7581_fp.h` | `8d45b176f251a07ca0fb4133e940d91d96aed219b1255d0f688c88678a4b274b`（= 基线，未变） |
| `en7581_gsw_regs.h` | `d0b3ad720707b386b66e95b7676fe1dd9ac58d4b51d5a19f69a6dcd9a801d7cc`（= 基线，未变） |
| `module_param` 计数 | 5（`block_music_win` 0444 / `probe_write_enable` 0644 / `probe_radius` 0644 / `block_aclq_win` 0444 / `block_qos_win` 0444） |

`switch` 侧：`switch/` + `wp12c6_fdb_event_type.patch` → `switch_dev.c` = `f03eee238efd2b9d…`。

---

## §1 制品矩阵（artifact × feature）

### 1.1 en7581_fp.ko 全量（`$R` 下所有 .ko）

| # | 路径 | sha256（前 16） | 大小 | mtime | 来源树/补丁 |
|---|---|---|---|---|---|
| 1 | `$R/en7581_fp/en7581_fp.ko` | `a2715681c28a05ac` | 1,287,632 | 12-03 15:50 | A（`en7581_fp` 共享基线） |
| 2 | `$R/en7581_fp_merge/en7581_fp.ko` | `7138491c18855ca2` | 1,287,776 | 12-03 14:39 | A（生产板级件，Boot #35/#36 上板件） |
| 3 | `$R/en7581_fp_work_c1/en7581_fp.ko` | `0ab4026ee723b2b6` | 1,236,192 | 12-03 12:57 | 旧 B0 + C1（**旧守卫 0x60ff/music 串**） |
| 4 | `$R/en7581_fp_work_c2/en7581_fp.ko` | `31a83c7227f043e4` | 1,224,288 | 12-03 11:34 | 旧 B0 + C2（旧守卫） |
| 5 | `$R/en7581_fp_work_c4/en7581_fp.ko` | `a4f3dd71dd28bbc2` | 1,228,456 | 12-03 13:09 | 旧 B0 + C4（旧守卫） |
| 6 | `$R/en7581_fp_work_c5/en7581_fp.ko` | `c02c85793c81ec4f` | 1,306,920 | 12-03 17:11 | A + C5（新守卫 0x61ff） |
| 7 | `$R/en7581_fp_work_c8c3/en7581_fp.ko` | `1fe218ff92d16860` | 1,235,280 | 12-03 12:42 | 旧 B0 + C8 + C3（旧守卫） |
| 8 | `$R/en7581_fp_work_p3/en7581_fp.ko` | `3027f9bcfd7e57bd` | 1,287,904 | 12-03 16:40 | A + P3（新守卫） |
| 9 | `$R/en7581_fp_work_p4/en7581_fp.ko` | `da1b37a9098cc53c` | 1,293,064 | 12-03 17:12 | A + P4（新守卫 + 0444） |
| 10 | `$S/switch/wp12c8c3_qemu/build_production/en7581_fp.ko` | `1fe218ff92d16860` | 1,235,280 | 12-03 12:42 | =#7（硬链接/同副本） |
| 11 | `$S/switch/wp12c8c3_qemu/build_with_export/mod/en7581_fp.ko` | `96c58fb00c70d508` | 1,239,560 | 12-03 12:43 | =#7 + QEMU export（仅测试用） |
| 12 | `$S/switch/wp12p3_qemu/work/root/ros/en7581_fp.ko` | `3027f9bcfd7e57bd` | 1,287,904 | 12-03 16:40 | =#8 |
| 13 | `$S/switch/wp12_pre_c8c3_en7581_fp.ko`（存档） | `21435a37f0af8296` | 1,211,736 | 12-03 10:39 | 旧 B0（music 旧串，Boot #34 件） |
| 14 | `$R/en7581_fp_work_c2/gate/wp12c2_gate.ko`（harness） | `5ead7e009c91d01d` | 1,259,136 | 12-03 11:36 | QEMU gate 模块（非生产） |

历史件（不在 `$R` 下但在升级链上，供追溯）：
- `09cd90f999d620da…` / 1,195,120 B：`$R` 之前的旧后端（`/home/free/xg-ros/qemu-xg/m3/ird/ros/en7581_fp.ko`、Boot #22–#34 基座件），**无 fdb_get、无任何守卫参数**。
- `2d91ac488649c5f2…` / 1,209,184 B：`wp12y`（H1 修复件），**仅有 fdb_get，无 music 参数**。
- `21435a37f0af8296…` / 1,211,736 B：`wp12z2`（H1 + music 参数，旧 0x60ff）。
- `d70295373ffe…` / 1,236,632 B：wp12c1 QEMU gate 件（仅 C1）。
- `f1c49db560343b30…` / 1,287,888 B：wp12merge QEMU gate 件（A 的 gate 构建，`switch` 为 1803b466）。

### 1.2 特征矩阵

图例：`MUSIC`=`block_music_win` 参数存在；`0444`=music 是否只读；`PWE`=`probe_write_enable`；`PRAD`=`probe_radius`；`ACLQ`/`QOS`=`block_aclq_win`/`block_qos_win`；`MIR`=`.set_mirror`；`MPORT`=`.set_mirror_port`；`BW`=`.set_bandwidth`；`MDB`=`.mdb_set`；`MDBU`=`.mdb_update`；`FDB`=`.fdb_set`；`FGET`=`.fdb_get`；`DUMP`=`.dump`/`.dump2`；`ISADD`=`en7581_gsw_fdb_set` 读 key byte 8；`GUARD`=守卫窗口。

| # | 制品 | MUSIC | 0444 | PWE | PRAD | ACLQ | QOS | MIR | MPORT | BW | MDB | MDBU | FDB | FGET | DUMP | ISADD | GUARD |
|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|
| 1 | `en7581_fp` a2715681 | ✔ | – | ✔ | ✔ | – | – | ✔ | ✔ | ✔ | ✔ | ✔ | ✔ | ✔ | – | – | 0x61ff |
| 2 | `en7581_fp_merge` 7138491c | ✔ | – | ✔ | ✔ | – | – | ✔ | ✔ | ✔ | ✔ | ✔ | ✔ | ✔ | – | – | 0x61ff |
| 3 | c1 0ab4026e | ✔ | – | – | – | – | – | ✔ | ✔ | – | – | – | ✔ | ✔ | – | – | 0x60ff |
| 4 | c2 31a83c72 | ✔ | – | – | – | – | – | – | – | ✔ | – | – | ✔ | ✔ | – | – | 0x60ff |
| 5 | c4 a4f3dd71 | ✔ | – | – | – | – | – | – | – | – | ✔ | ✔ | ✔ | ✔ | – | – | 0x60ff |
| 6 | c5 c02c8579 | ✔ | – | ✔ | ✔ | – | – | ✔ | ✔ | ✔ | ✔ | ✔ | ✔ | ✔ | ✔ | – | 0x61ff |
| 7 | c8c3 1fe218ff | ✔ | – | ✔ | ✔ | – | – | – | – | – | – | – | ✔ | ✔ | – | – | 0x60ff |
| 8 | p3 3027f9bc | ✔ | – | ✔ | ✔ | – | – | ✔ | ✔ | ✔ | ✔ | ✔ | ✔ | ✔ | – | **✔** | 0x61ff |
| 9 | **p4 da1b37a9** | ✔ | **✔** | ✔ | ✔ | **✔** | **✔** | ✔ | ✔ | ✔ | ✔ | ✔ | ✔ | ✔ | – | – | 0x61ff+写守卫 |
| 13 | pre_c8c3 21435a37 | ✔ | – | – | – | – | – | – | – | – | – | – | ✔ | ✔ | – | – | 0x60ff |
| 历史 | 2d91ac48（wp12y） | – | – | – | – | – | – | – | – | – | – | – | ✔ | ✔ | – | – | **无** |
| 历史 | 09cd90f9（旧） | – | – | – | – | – | – | – | – | – | – | – | ✔ | – | – | – | **无** |
| 目标 | 并集（A+p3+p4+c5） | ✔ | ✔ | ✔ | ✔ | ✔ | ✔ | ✔ | ✔ | ✔ | ✔ | ✔ | ✔ | ✔ | ✔ | ✔ | 0x61ff+写守卫 |

> 注：`MDB`/`FDB`/`FGET` 在 `en7581_fp` 基线即已存在（`wp12v` 波引入 fdb_get，`en7581_fp` 已含）；表中 `–` 表示该项在该产物中缺失或被裁剪（c 波均从"旧 B0"派生，故无后续增量）。

### 1.3 switch.ko 全量

| # | 路径 | sha256（前 16） | 大小 | mtime | 说明 |
|---|---|---|---|---|---|
| 1 | `$R/switch/switch.ko` | `1803b466370e3d70` | 549,176 | 12-02 22:48 | **冻结核心基线**（板级 Gate 全部用此件） |
| 2 | `$R/switch_work_c6/switch.ko` | `678f0e0d5a411cc4` | 549,336 | 12-03 15:54 | **C6 修复件**（`switch_dev.c` + `is_add` 传递） |
| 3 | `$R/realdevice_merge/staging/wp3-modules/switch.ko` | `360c0511aac089c1` | 560,088 | 11-28 15:33 | 历史 wp3 件（早期冻结核心，已废弃） |
| 4 | `$R/realdevice_merge/staging/wp12/switch/wp12p3_qemu/work/root/ros/switch.ko` | `678f0e0d5a411cc4` | 549,336 | 12-03 15:54 | =#2 |
| 5 | `$R/realdevice_merge/staging/wp12/switch/wp12p3_qemu/work/root/ros/lib/modules/6.18.60/drivers/net/switch.ko` | `1803b466370e3d70` | 549,176 | 12-03 15:57 | =#1（qemu 镜像副本） |
| 6 | 同上 `5.6.3/drivers/net/switch.ko` | `f933371fb3167aef` | 102,320 | 12-03 15:57 | **官方 RouterOS 原厂 5.6.3 件**（非我方构建） |

**switch.ko C6 特征**：`#1` 与 `#2` 的唯一源码差是 `switch_dev.c` 的 83 行 diff（key 从 8 字节扩到 9 字节、`is_add` 字段、两个 enqueue 调用点传 `event == SWITCHDEV_FDB_ADD_TO_DEVICE`）；导出符号集完全一致（106 个定义符号、49 个 `__ksymtab` 项），仅 `switch_switchdev_blk_event` 地址偏移 0x20。→ **C6 对其它模块 ABI 兼容，无需重编依赖方。**

### 1.4 并集（未见树）的实测哈希

用 `en7581_fp` 基线 + 三补丁（顺序 p3→p4→c5、p4→p3→c5、c5→p3→p4 三种皆可，收敛同值）：

```
cbfffd323b2f5993…  en7581_gsw.c
ae010de9fcde918d…  en7581_gsw.h
a6e04aad8df7e0d1…  en7581_switch_ops.c   (= c5 树 ops，p3/p4 不改 ops)
8d45b176f251a07c…  en7581_fp.h           (= 基线)
d0b3ad720707b386…  en7581_gsw_regs.h     (= 基线)
```

---

## §2 补丁清单与正确应用顺序

### 2.1 `$S/switch/patches/`（工作补丁，16 个现存 + 期间新增 2 个）

| 补丁 | sha256（前 16） | 大小 | 触及文件 | 目标根 | 对原始基线 B0 | 对 `en7581_fp` 基线 A | 说明 |
|---|---|---|---|---|---|---|---|
| `wp12z2_en7581_gsw_h1.patch` | `1ec89ae0ef58e267` | 2,825 | `en7581_fp/en7581_gsw.c` | `$R`（-p2） | CLEAN | ALREADY | H1 音乐窗守卫（0x6000–0x60ff），**已被 A 吸收** |
| `wp12v_en7581_gsw.c.patch` | `dd0c4081f6eeaa20` | 4,431 | `en7581_fp/en7581_gsw.c` | `$R`（-p2） | CLEAN | ALREADY | `fdb_get` 实现（+0x110），**已被 A 吸收** |
| `wp12v_en7581_gsw.h.patch` | `1cd6d6cc3a2bd54e` | 547 | `en7581_fp/en7581_gsw.h` | `$R`（-p2） | CLEAN | ALREADY | 同上（声明） |
| `wp12v_en7581_switch_ops.c.patch` | `a87bae6db112b3ac` | 1,759 | `en7581_fp/en7581_switch_ops.c` | `$R`（-p2） | CLEAN | ALREADY | 同上（ops 槽） |
| `wp12c8_probe_tool.patch` | `54dfcf33f53aed6b` | 7,312 | `en7581_gsw.c` | 模块目录（-p1） | CLEAN | CONFLICT（已含） | C8 一次性探针守卫 |
| `wp12c3_mib_counters.patch` | `c259158a5137d35b` | 3,275 | `en7581_gsw.c` | 模块目录（-p1） | CLEAN | ALREADY | C3 MIB 41 计数器 |
| `wp12c1_port_mirror.patch` | `9917a51daff25c22` | 13,932 | `en7581_fp/{gsw.c,gsw.h,fp.h,switch_ops.c}` | `$R`（-p2） | CLEAN | ALREADY | C1 端口镜像 |
| `wp12c1_qemu_export.patch` | `861e04e42287ef31` | 487 | `en7581_fp/en7581_main.c` | `$R`（-p2） | CLEAN | CLEAN | **QEMU-only**，勿进生产 |
| `wp12c2_port_rate_limit.patch` | `bce2f74261d20113` | 10,299 | `en7581_fp/{gsw.c,gsw.h,gsw_regs.h,switch_ops.c}` | `$R`（-p2） | CLEAN | ALREADY | C2 端口限速（含 regs 宏） |
| `wp12c4_mdb_offload.patch` | `d3137aa242da3128` | 16,488 | `en7581_fp/{gsw.c,gsw.h,fp.h,switch_ops.c}` | `$R`（-p2） | CLEAN | ALREADY | C4 组播 MDB |
| `wp12c8_qemu_export.patch` | `d491d209da964e9c` | 1,911 | `en7581_gsw.c` | 模块目录（-p1） | CONFLICT | CONFLICT | **QEMU-only**，依赖 C8 的特定文本；只在特定 gate 树上可用 |
| `wp12c6_fdb_event_type.patch` | `796a39acbbbcce1c` | 4,704 | `switch/switch_dev.c` | `$R`（-p1） | CLEAN | CLEAN | **核心 C6 修复**（非 en7581_fp） |
| `wp12merge_all.patch`（工作） | `3b9acea1dd337bf5` | 48,414 | `en7581_gsw.c/h`、`fp.h`、`gsw_regs.h`、`switch_ops.c` | 模块目录（-p1） | CLEAN | ALREADY | **A 的"一体化"版**，但守卫仍是 0x60ff（见 §2.4 警示） |
| `wp12p3_fdb_delete_backend.patch` | `30f88f5e0a7b696f` | 4,579 | `en7581_gsw.{c,h}` | 模块目录（-p1） | CLEAN | CLEAN | **B（FDB 删除语义）** |
| `wp12c5_fdb_dump.patch` | `79f9334f16b60bd8` | 15,455 | `en7581_gsw.{c,h}`、`switch_ops.c` | 模块目录（-p1） | CONFLICT（需先有 A） | CLEAN | **D（ATU dump）**，17:19 落盘 |
| `wp12p4_write_guards.patch` | `3ddae2d4dac22d51` | 8,959 | `en7581_gsw.c` | 模块目录（-p1） | CONFLICT | CLEAN | **C（写守卫 + 0444）**，17:24 落盘 |

### 2.2 `$S/switch/patches/merged/`（6 个，规范化堆栈）

| 补丁 | sha256（前 16） | 大小 | 触及文件 | 对原始基线 B0 | 对 `en7581_fp` A |
|---|---|---|---|---|---|
| `wp12c8_probe_tool.patch` | `8c19a181c4eb76d8` | 11,426 | `en7581_gsw.c` | CLEAN | CONFLICT |
| `wp12c3_mib_counters.patch` | `c4ffe71858d72e26` | 5,011 | `en7581_gsw.c`、`switch_ops.c` | CLEAN | ALREADY |
| `wp12c1_port_mirror.patch` | `d66c604d0c5d6ff7` | 11,329 | 5 文件 | CLEAN | ALREADY |
| `wp12c2_port_rate_limit.patch` | `6d0030a3ac58f403` | 14,059 | 4 文件 | CLEAN | ALREADY |
| `wp12c4_mdb_offload.patch` | `83957c14776bdf2c` | 16,700 | 4 文件 | CLEAN | ALREADY |
| `wp12merge_all.patch` | `6a6fa2829efe94a7` | 53,559 | 5 文件 | **CLEAN** | ALREADY |

**关键实测（本波）：**
- `merged/` 五补丁按 `c8 → c3 → c1 → c2 → c4` 顺序应用到 **B0（`6c3f5800…` 真正原始）**，结果 = `aabd5f6612cc0d84…`（=`en7581_fp` 的 `en7581_gsw.c`）**逐字节一致**，5 个文件全对。
- `merged/wp12merge_all.patch` **单独**应用到 B0，同样得到 `aabd5f6612cc0d84…`，5 个文件全对（即 merged/wp12merge_all 是 merged 五补丁的等价一体化）。
- **`merged/wp12merge_all.patch` 已内含 0x61ff 守卫扩展**（7 处 `0x61ff` 引用），与 `en7581_fp` 一致。
- **工作版 `wp12merge_all.patch`（`3b9acea1…`）是旧版**：守卫仍是 `0x60ff`，产出 `4b91122f642d6f4f…`（= Windows 镜像里的 4b91122f，见 §5）。**不可用于重建当前基线。**

### 2.3 正确应用顺序（全量重建）

已实测：真正的原始基线 B0（=`en7581_fp` 反向应用 merged/ 五补丁后）`en7581_gsw.c` = `f0bef7b19c837ed1…`、`en7581_switch_ops.c` = `7474ae7a70aa85d6…`、**无任何 module_param、无 fdb_get**。

从 B0 到当前基线的两条等价路径（**均实测通过**）：

**路径 I（历史链，逐步）：**
```
 1. patch -p2 < patches/wp12v_en7581_gsw.c.patch          # fdb_get（cwd=$R）
 2. patch -p2 < patches/wp12v_en7581_gsw.h.patch
 3. patch -p2 < patches/wp12v_en7581_switch_ops.c.patch   → gsw.c = 6c3f58007388…
 4. patch -p2 < patches/wp12z2_en7581_gsw_h1.patch        → gsw.c = fdfeac306ad895c4…
```
**路径 II（规范化 merged 五补丁，直接一步到 A）：**
```
 1. patch -p1 < patches/merged/wp12c8_probe_tool.patch
 2. patch -p1 < patches/merged/wp12c3_mib_counters.patch
 3. patch -p1 < patches/merged/wp12c1_port_mirror.patch
 4. patch -p1 < patches/merged/wp12c2_port_rate_limit.patch
 5. patch -p1 < patches/merged/wp12c4_mdb_offload.patch   → gsw.c = aabd5f6612cc0d84…
```
> **注意**：merged 五补丁只对 B0（`f0bef7b1`）干净；对"B0+H1"（`fdfeac30`）也能打（wp12aj 实测），但对 `fdfeac30` 的 `-p1` 直打会因路径差失败（用 `-p2`+`$R` cwd）。最稳妥：**直接 `cp -a $R/en7581_fp` 得到 A**，无需从 B0 重放（§6.2）。

**从 A 到并集（三步，实测三种顺序皆收敛）：**
```
 6. patch -p1 < patches/wp12p3_fdb_delete_backend.patch   # B
 7. patch -p1 < patches/wp12p4_write_guards.patch         # C
 8. patch -p1 < patches/wp12c5_fdb_dump.patch             # D
    → 并集 gsw.c = cbfffd323b2f5993… / gsw.h = ae010de9fcde918d… / ops = a6e04aad8df7e0d1…
```

**核心侧（独立、可与上并行）：**
```
cp -a $R/switch $R/switch_work_c6
9. patch -p1 < patches/wp12c6_fdb_event_type.patch                    # 在 $R/ 根，目标 switch/switch_dev.c
    → switch_dev.c = f03eee238efd2b9d…（= switch_work_c6）
```

> 若要"从零复现"，其实不必走 1–4：直接 `cp -a en7581_fp` 即已含 A，然后 6–8。步骤 1–4 仅供验证历史链。

### 2.4 警示（coordinator 必读）

1. **应用根不统一**：`wp12c1/c2/c4` 与 `wp12v_*`、`wp12z2` 的 diff 头是 `a/en7581_fp/...`，需 **-p2 且 cwd 在 `$R`**；而 `wp12c3/c5/c8/p3/p4/merge_all` 的 diff 头是 `a/en7581_gsw.c`，需 **-p1 且 cwd 在模块目录**。混用会得到 "can't find file to patch"。这是本波最易踩的坑。
2. **`wp12c8_qemu_export.patch` 在任何现存树上都打不上**（对 B0/A/p3/p4/c5 一律 CONFLICT）——它依赖 `wp12c8_probe_tool` 的**特定中间文本**（build_with_export 树），只能用于历史 gate 复现，**不应进入合并序列**。
3. **`wp12merge_all.patch` 有两个不同版本**：`patches/`（旧，0x60ff，`3b9acea1…`）与 `patches/merged/`（新，0x61ff，`6a6fa282…`）。清点时务必按目录区分。
4. **并行 agent 仍在写**：`wp12c5_fdb_dump.patch`（17:19）、`wp12p4_write_guards.patch`（17:24）、`SHA256SUMS.wp12p4`（17:29）、`wp12p4_qemu/*`（17:20–17:28）均为本波进行中落盘；合并不应基于早于 17:40 的 p4/c5 副本。

---

## §3 过期哈希登记（stale hash registrations）

### 3.1 统计口径

对 `$S` 下**全部** `SHA256SUMS*` 与 **任何** 记录 `en7581_fp*.ko`/`switch.ko` 哈希的文本文件（`.md/.txt/.json/.py/.sh/.tsv`）做"登记值 vs 目标文件当前实际值"比对，去重后：

- **登记总条数（ko 相关）**：67 条（去重后）
- **MATCH**：30
- **STALE（目标存在但值不符）**：**18 条**
- **UNRESOLVED（登记的是镜像内路径 `/ros/...` 或 `initrd:` 前缀，无法在文件系统直接核对；属"历史证据登记"，非"当前件登记"）**：19 条

> 说明：UNRESOLVED 的 19 条全部位于 `board17/18/19` 的 `*_identity.txt`/`result.json`/报告里，记录的是**当次上板镜像内**的哈希（如 `/ros/en7581_fp.ko`），本就不应随工作树变化——它们是"历史事实快照"，**不算过期**，但 coordinator 须知道它们**不可用于当前件校验**。

### 3.2 STALE 明细（18 条，逐条）

| # | 登记文件（`$S` 下相对路径） | 登记哈希（前 12） | 登记目标 | 目标当前值（前 12） | 性质 |
|---|---|---|---|---|---|
| 1 | `SHA256SUMS.wp12` | `10bdb7e46c69` | `$R/en7581_fp/en7581_fp.ko` | `a2715681c28a` | 旧基线件的顶层总账 |
| 2 | `SHA256SUMS.wp12` | `92681cf805fd` | `$R/switch/switch.ko` | `1803b466370e` | 旧 switch.ko 总账 |
| 3 | `board17_wp12y/00_preflight/wp12y_prestate.txt` | `2d91ac488649` | `$R/en7581_fp/en7581_fp.ko` | `a2715681c28a` | wp12y 时代快照 |
| 4 | `evidence/SHA256SUMS.wp12.pre_wp12b` | `10bdb7e46c69` | `$R/en7581_fp/en7581_fp.ko` | `a2715681c28a` | 历史总账 |
| 5 | `evidence/SHA256SUMS.wp12.pre_wp12b` | `92681cf805fd` | `$R/switch/switch.ko` | `1803b466370e` | 历史总账 |
| 6 | `evidence/wp12g_modules_after.txt` | `09cd90f999d6` | `$R/en7581_fp/en7581_fp.ko` | `a2715681c28a` | wp12g 上板后清单 |
| 7 | `gsw/rea_evidence/deployed_module_hashes.txt` | `347a615c7294` | `$W/en7581_fp/en7581_fp.ko`（→`$R/en7581_fp`） | `a2715681c28a` | wp12d 部署件 |
| 8 | `gsw/rea_evidence/deployed_module_hashes.txt` | `92681cf805fd` | `$W/switch/switch.ko`（→`$R/switch`） | `1803b466370e` | wp12d 部署件 |
| 9 | `kernel/SHA256SUMS.wp12d_build` | `347a615c7294` | `$R/en7581_fp/en7581_fp.ko` | `a2715681c28a` | wp12d 构建账 |
| 10 | `kernel/SHA256SUMS.wp12d_build` | `92681cf805fd` | `$R/switch/switch.ko` | `1803b466370e` | wp12d 构建账 |
| 11 | `kernel/SHA256SUMS.wp12e_build` | `92681cf805fd` | `$R/switch/switch.ko` | `1803b466370e` | wp12e 构建账 |
| 12 | `kernel/SHA256SUMS.wp12e_build` | `c833461fe5ef` | `$R/en7581_fp/en7581_fp.ko` | `a2715681c28a` | wp12e 构建账 |
| 13 | `switch/SHA256SUMS.wp12merge` | `f1c49db56034` | `$R/en7581_fp_merge/en7581_fp.ko` | `7138491c1885` | **merge 件被 wp12aj 重编后未更新** |
| 14 | `switch/SHA256SUMS.wp12v_switch` | `2d91ac488649` | `$R/en7581_fp/en7581_fp.ko` | `a2715681c28a` | wp12v 时代 |
| 15 | `switch/SHA256SUMS.wp12z2` | `21435a37f0af` | `$R/en7581_fp/en7581_fp.ko` | `a2715681c28a` | wp12z2 时代 |
| 16 | `switch/rea_evidence/07_source_hashes.txt` | `92681cf805fd` | `$R/switch/switch.ko` | `1803b466370e` | REA 首版（switch.ko 旧） |
| 17 | `switch/rea_evidence/07_source_hashes.txt` | `c833461fe5ef` | `$R/en7581_fp/en7581_fp.ko` | `a2715681c28a` | REA 首版（fp.ko 旧） |
| 18 | `switch/wp12c8c3_qemu/evidence/rework/orig/SHA256SUMS.wp12c8c3` | `4ac8e4cfe243` | `$R/en7581_fp_work_c8c3/en7581_fp.ko` | `1fe218ff92d1` | c8c3 返工前存档（`evidence/rework/orig` 是"原始件"区，**语义上应保留旧值**） |

> #18 是"返工前原始件备份"目录，其登记的是 **返工前** c8c3 ko（`4ac8e4cf`，已不存在于工作树），**属设计内的历史存档**，不应"修正"。同理 #1–#17 多数是历史波次的总账，**语义上是"当时快照"而非"当前件登记"**。

### 3.3 真正需要修正的"活"登记（board gate 会验的）

只在**当前/下一波会用到的上板工具**里找（这些才是会因合并不匹配而 fail gate 的）：

| 工具 | 常量 | 值 | 现状 |
|---|---|---|---|
| `board19_wp12merge/tools/b19_common.py:19` | `FP_SHA` | `7138491c…` | **与当前 `en7581_fp_merge` 一致（MATCH）**；合并后若不重建 merge 件则保持有效 |
| `board18_wp12z2/tools/b18_common.py:12` | `FP_SHA` | `21435a37…` | 仅适用于 Boot #34 历史复现；对当前件 STALE（属工具自身历史锁定，**非缺陷**） |
| `board17_wp12y/tools/g1_boot_verify_b26.py:27` | `FP_SHA`（env 可覆盖） | `2d91ac48…` | 仅 Boot #26 历史；同上 |
| `board17_wp12y/tools/{g6_mem_b29,wp12y_b33_attr,wp12y_g6_fast,wp12y_g6_lite}.py` | `FP_SHA`/`FP_OLD` | `09cd90f9…` | 仅 wp12y 历史；同上 |

**结论：活跃 gate 常量只有 `b19_common.FP_SHA = 7138491c…`，当前 MATCH；其余 board17/18 常量是历史锁定，不应改。真正会"因合并而失效"的是 §3.2 的 16 条工作树总账（#1–#17），它们指向 `$R/en7581_fp`/`$R/switch`，一旦合并重建就全部变 STALE。**

### 3.4 Windows 镜像侧登记

Windows 镜像中 `board17_wp12y/`、`realdevice_merge/staging/wp12/board17_wp12y/` 等同步副本含同样的 19 条 UNRESOLVED 历史登记（镜像路径 `/ros/...`），**与服务器同源同值**；Windows 侧无额外的"当前件"登记（`en7581_fp/` 无 SHA256SUMS 文件）。→ **Windows 侧无独立 stale 问题，但 §5 的源文件漂移会使 Windows 的任何重建都得到错的件。**

---

## §4 需重建的 QEMU 夹具

### 4.1 夹具清单与"构建时所用件"

| 夹具目录（`$S/switch/`） | 夹具类型 | 编译依赖的 en7581_fp 头文件树 | 运行时 initrd 内的 fp.ko | 运行时 switch.ko | 该夹具是否仍"有效"（对并集） |
|---|---|---|---|---|---|
| `wp12v_qemu/selftest` | selftest.ko | 无（仅 switch.h） | `/home/free/xg-ros/build/wp12v/...` → **2d91ac48** | 1803b466 | **需重建**（fp 太旧，无 C1/C2/C3/C4/C8） |
| `wp12z2_qemu` | harness.ko + run.sh | `-I.../switch` | **21435a37**（wp12z2） | 1803b466 | **需重建**（无 A/B/C/D） |
| `wp12c1_qemu` | mirror.ko + run.sh | `-I.../en7581_fp_work_c1` | **d7029537**（gate 构建，仅 C1） | 1803b466 | **需重建**（仅 C1） |
| `wp12c4_qemu` | harness.ko | `-I.../en7581_fp_work_c4` | **a4f3dd71**（c4） | 1803b466 | **需重建**（仅 C4） |
| `wp12c8c3_qemu` | harness.ko + probe | `-I.../en7581_fp_work_c8c3` | **96c58fb0**（gate）/ **4ac8e4cf**（base） | 1803b466 | **需重建**（仅 C8+C3） |
| `wp12c6_qemu` | harness.ko | `-I.../switch`、`-I.../en7581_fp` | **a4f3dd71**（c4!） | A:1803b466 / B:678f0e0d | **B 侧有效**（C6 专用）；A 侧是"未修复对照" |
| `wp12p3_qemu` | harness.ko + `regress/` gate.ko | `-I.../en7581_fp`（p3 work 树） | A:7138491c / B:7138491c / C:3027f9bc | A:1803b466 / B,C:678f0e0d | **C 组有效**（p3 树），但对并集**需重建**（无 p4/c5） |
| `wp12merge_qemu` | gate.ko + probe | 自带 `src/`（= `en7581_fp` 副本 aabd5f66） | **f1c49db5**（gate 件） | 1803b466 | **需重建**（A 的 gate 版；无 B/C/D） |
| `wp12c5_qemu`（`$S/switch/` 版） | **仅 evidence/**（无 Makefile/src/ko） | — | **c02c8579**（c5 件） | 1803b466 | 证据有效；**无源码，无法重建** |
| `wp12c5_qemu`（**`$R/` 顶层** 17:18 新建） | gate.ko + `src/`（= c5 树 f0e083b5） | 自带 `src/` | — | — | **当前有效的 c5 gate 构建源**（gate.ko `ef6f6010`） |
| `wp12p4_qemu`（**仅 evidence/**） | **无源码**（`merge_gate_p4.c`/`wp12p4_probe.c` 在 evidence 根，17:27 落盘） | — | **da1b37a9**（p4 件） | 1803b466 | 证据有效；gate 源在 `wp12p4_qemu/merge_gate_p4.c`，但**无 Makefile**，重建需从 `$R/wp12c5_qemu` 模板派生 |

**运行时 initrd 与成员的实测（全部 `cpio` 提取核对）：**

| initrd | fp.ko | switch.ko |
|---|---|---|
| `build/wp12v/initrd-fp-p0-wp12v.cpio` | 2d91ac488649 | 1803b466 |
| `build/wp12z2/initrd-fp-p0-wp12z2.cpio` | 21435a37f0af | 1803b466 |
| `build/wp12c1/initrd-fp-p0-wp12c1.cpio` | d70295373ffe | 1803b466 |
| `build/wp12c4/initrd-fp-p0-wp12c4{,-h}.cpio` | a4f3dd71dd28 | 1803b466 |
| `build/wp12c6/initrd-fp-p0-wp12c6-A.cpio` | a4f3dd71dd28 | 1803b466 |
| `build/wp12c6/initrd-fp-p0-wp12c6-B.cpio` | a4f3dd71dd28 | **678f0e0d** |
| `build/wp12c8c3/initrd-fp-p0-wp12c8c3.cpio` | 4ac8e4cfe243 | 1803b466 |
| `build/wp12c8c3/initrd-fp-p0-wp12c8c3-gate.cpio` | 96c58fb00c70 | 1803b466 |
| `build/wp12merge/initrd-fp-p0-wp12merge{,-prod}.cpio` | f1c49db56034 | 1803b466 |
| `$S/switch/wp12p3_qemu/initrds/initrd-wp12p3-{A,B}.cpio` | 7138491c1885 | A:1803b466 / B:678f0e0d |
| `$S/switch/wp12p3_qemu/initrds/initrd-wp12p3-{C,R}.cpio` | 3027f9bcfd7e | 678f0e0d |
| `build/wp12p4/initrd-fp-p0-wp12p4.cpio` | da1b37a9098c | 1803b466 |
| `build/wp12ag/initrd-fp-p0-wp12ag.cpio` | 7138491c1885 | 1803b466 |
| `build/wp12c5/initrd-fp-p0-wp12c5-{gate,prod}.cpio` | c02c85793c81 | 1803b466 |

### 4.2 需重建的夹具数

**判定标准**：合并后的并集 fp.ko（`cbfffd32…` 源码构建件）+ C6 switch.ko（`678f0e0d`）必须能重新跑通该夹具的 gate。

| # | 夹具 | 是否需重建 | 原因 |
|---|---|---|---|
| 1 | `wp12v_qemu/selftest` | **是**（仅需重跑，无需改源：selftest 只依赖 `fdb_get` 槽位） | fp 件 2d91ac48 无 C1/C2/C3/C4/C8 |
| 2 | `wp12z2_qemu` | **是** | 同上 |
| 3 | `wp12c1_qemu` | **是** | initrd 是 d7029537（仅 C1）；harness 含 `-I en7581_fp_work_c1`，合并后 c1 树被并集取代 |
| 4 | `wp12c4_qemu` | **是** | harness 含 `-I en7581_fp_work_c4`；initrd 是 a4f3dd71（仅 C4） |
| 5 | `wp12c8c3_qemu` | **是** | harness 含 `-I en7581_fp_work_c8c3`；initrd 是 96c58fb0/4ac8e4cf |
| 6 | `wp12c6_qemu` | **部分**：B 组（`678f0e0d` switch）有效；A 组是"未修复对照"，**保留**；但 fp 件是 a4f3dd71（c4 树），**合并后需换并集件重跑 B 组** | |
| 7 | `wp12p3_qemu` | **是**（C 组） | C 组 fp=3027f9bc（p3 树），合并后需换并集件重跑 8 项 P3 gate + 全量回归 |
| 8 | `wp12merge_qemu` | **是** | gate 源 `src/` 是 `en7581_fp` 副本（aabd5f66），无 B/C/D；gate.ko `c2a42078` 需重编 |
| 9 | `wp12c5_qemu`（`$S/switch/`） | **是** | 仅 evidence，无源码；须用 `$R/wp12c5_qemu`（17:18，src=c5 树）为模板，换成并集件重编 |
| 10 | `wp12p4_qemu` | **是** | 仅 evidence；gate 源 `merge_gate_p4.c`（`6ae3eb8d`）+ `wp12p4_probe.c`（`c0303c23`）在 evidence 根，无 Makefile，须补 Makefile 后重编 |

**需重建的夹具总数：10 个全部需要（其中 `wp12c6_qemu` 的 A 组"未修复对照"与 `wp12p3_qemu` 的 p3 8 项 gate 属"保留用途"，但也需以并集件重跑确认回归）。**

**附带需重建的二进制/构建物（非夹具但同源）：**
- `$R/wp12c5_qemu/wp12merge_gate.ko`（`ef6f6010`，17:18，src=c5 树）→ 重编
- `build/wp12p4/initrd-fp-p0-wp12p4.cpio`（`f1ecb2c1…`，doc 记录值，实测 MATCH）→ 重打（换并集 fp.ko + 新 gate.ko）
- `$S/switch/wp12p4_qemu/` 的 `10_gate_console.log`（gate 跑了 C1/C2/C3/C4 + P4，**未跑 C5**，见 §4.3）→ 重跑

### 4.3 重要发现：p4 gate 未覆盖 C5

`$S/switch/wp12p4_qemu/10_gate_console.log` 的 `RESULT M1=23/0 M3=12/0 M4=47/0 M5=11/0 M6=11/0`（M7 缺失），且 `grep -c "PASS C5"` = 0。→ **p4 构建所用 gate 是 `merge_gate_p4.c` 的裁剪版（只跑 C1/C2/C3/C4 + P4），不含 C5 dump gate。** 合并后重跑时须用含全部 6 组（C1/C2/C3/C4/C5 + P4）的 gate，否则 C5 在 p4 树上无回归证据。

同理 `wp12c5_qemu` 的 `20_gates.log` 有 `C5 RESULT pass=9` 与 `M7=9/0`，但**无 P4 组**。→ **C5 与 P4 从未在同一 gate 构建中同跑过。** 并集合并后必须一次跑齐 C1–C5 + P4 六组。

---

## §5 Windows 镜像漂移

### 5.1 镜像事实

- 镜像根：`E:\project\ipq_router\XG-040G-MD\fwdfast\fwdfast_kmod\`
- 最近一次全量同步：**R-08，2026-12-03 00:54–00:57（Windows 本地）**，即服务器 08:54–08:55 CST。记录见 `_sync/R08_SYNC_20261203.md`。
- R-08 明确**排除了 `en7581_fp/` 整目录**（"另一 agent 正在并发编辑"），Windows 侧保留的是**更早的旧副本**。
- R-08 之后（08:55 → 17:40 CST）服务器新增/修改的 `switch/`、`board17/18/19`、`wp12*_qemu`、`patches/` 等**均未同步**。

### 5.2 `en7581_fp/` 逐文件比对（镜像 vs 服务器 `$R/en7581_fp`）

| 文件 | 镜像 sha（前 16） | 服务器 sha（前 16） | 状态 |
|---|---|---|---|
| `en7581_gsw.c` | `4b91122f642d6f4f` | `aabd5f6612cc0d84` | **STALE**（差 5 补丁 + 0x61ff 守卫扩展） |
| 其余 20 个源文件（`*.c/*.h/Makefile/Kconfig`） | 逐一比对 | 逐一比对 | **全部 MATCH** |
| `NOTES_EN7581_*.md` ×6 | 有 | 有 | 仅镜像有（服务器 `$R/en7581_fp` 也有，均同） |
| `patches/`（镜像内子目录） | 6 个补丁：`wp12c1/c2/c3/c4/c8 + wp12merge_all`（`9917a51d/bce2f742/c259158a/d3137aa2/54dfcf33/3b9acea1`） | 服务器 `$R/en7581_fp` 无 `patches/` 子目录 | **镜像独有**；且其中的 `wp12merge_all` 是**旧版 `3b9acea1`（0x60ff）** |

**镜像 `en7581_fp/en7581_gsw.c = 4b91122f…` 恰好等于 `$R/en7581_fp_merge` 的旧构建快照（合并树在 wp12ag 重建前的 gsw.c 哈希，见 `wp12aj_baseline_sync.md §1.2` 的"修复前"记录）。即：镜像是"wp12merge 波刚合并、wp12ag 守卫扩展尚未落地"的中间态。**

### 5.3 镜像其它目录的漂移（R-08 之后）

| 镜像目录 | 状态 | 说明 |
|---|---|---|
| `switch/`（顶层） | **旧**（仅 9 个源文件 + `Makefile/NOTES/switch.h`，mtime 12-02 14:48） | 服务器 `$R/switch` 的 `switch_dev.c` 已是 `97a6a079…`（未含 C6，因为 C6 在 `switch_work_c6`）；镜像的 `switch/` 同为 `97a6a079`，**但缺 `switch_work_c6/`**（C6 修复件与源码） |
| `realdevice_merge/staging/wp12/` | **旧**：5482 文件（服务器同期 7259） | 缺 `switch/wp12c1..p4_qemu`、`wp12p4_write_guards.*`、`wp12c5_fdb_dump.*`、`board18/19` 部分、`SHA256SUMS.wp12aa..ak`、`wp12ak_audit` 等 |
| `realdevice_merge/staging/wp12/switch/patches/` | **只有 3 个**：`wp12v_en7581_gsw.{c,h}.patch` + `wp12v_en7581_switch_ops.c.patch` | 缺全部 `wp12c*/wp12p*/merged/` |
| `realdevice_merge/staging/wp12/switch/` 其余 | 缺 `wp12c5_qemu`、`wp12c6_qemu`、`wp12p3_qemu`、`wp12p4_qemu`、`wp12merge_qemu`、`wp12c8c3_qemu`、`wp12c1_qemu`、`wp12c4_qemu`、`wp12z2_qemu`（**全缺**） | 仅 `wp12v_qemu` 在 |
| 顶层 `board19_wp12merge_tools/` | 镜像**有**（服务器无同名顶层目录） | 旧布局副本 |
| 顶层 `campaign/`、`ppp/`、`qemu/`、`wg/` | 镜像有 | R-08 同步自 `wp12/campaign`、`wp12/ppp`、`wp12/qemu` 等（旧布局别名） |
| `en7581_fp_merge/`、`en7581_fp_work_*`、`switch_work_c6/`、`wp12c5_qemu/`（`$R` 顶层） | **镜像全缺** | 镜像只有 `en7581_fp/` 一个后端树 |

### 5.4 镜像漂移结论

1. **`en7581_fp/en7581_gsw.c` 是唯一"内容级"漂移的源文件（4b91122f → aabd5f66）**，其余 20 个源文件同步且一致。
2. **镜像缺"并集"所需的全部新增源/补丁**：`wp12c5_fdb_dump.patch`、`wp12p4_write_guards.patch`、`wp12p3_fdb_delete_backend.patch`、`wp12c6_fdb_event_type.patch`、全部 `*_qemu` 夹具源码、`switch_work_c6/`。
3. **镜像中的 `wp12merge_all.patch` 是旧版**（`3b9acea1`，0x60ff），若在 Windows 侧据其重建，将得到 `4b91122f`（旧守卫）而非 `aabd5f66`（当前基线）。→ **Windows 侧任何重建都会得到错的件。**
4. 镜像的 `switch/switch_dev.c` 是 `97a6a079`（无 C6），**与服务器 `$R/switch` 一致**；但镜像缺 `switch_work_c6/switch_dev.c`（`f03eee23`）。

---

## §6 建议的合并顺序（一次到位）

### 6.1 合并目标（唯一权威源）

```
TARGET = $R/en7581_fp          （A 基线，与 $R/en7581_fp_merge 逐字节同源）
CORE   = $R/switch             （冻结核心）
```

合并后新树建议命名 `en7581_fp_merge2`（或 `en7581_fp_union`），避免覆盖 `en7581_fp_merge`（板级件，`7138491c`，board19 工具锁定）。

### 6.2 步骤（建议）

```
# 0. 冻结输入（并行 agent 仍在写；先取快照哈希）
S=$R/realdevice_merge/staging/wp12
sha256sum $S/switch/patches/{wp12p3_fdb_delete_backend,wp12p4_write_guards,wp12c5_fdb_dump}.patch
#   p3 30f88f5e… / p4 3ddae2d4… / c5 79f9334f…（17:24 后若变，以新值为准）

# 1. 建并集树
cp -a $R/en7581_fp /tmp/union && (cd /tmp/union && make clean 或手工删 *.o *.ko *.mod* .*.cmd)
cd /tmp/union
patch -p1 --fuzz=0 < $S/switch/patches/wp12p3_fdb_delete_backend.patch
patch -p1 --fuzz=0 < $S/switch/patches/wp12p4_write_guards.patch
patch -p1 --fuzz=0 < $S/switch/patches/wp12c5_fdb_dump.patch
# 断言：
sha256sum en7581_gsw.c        # cbfffd323b2f5993…
sha256sum en7581_gsw.h        # ae010de9fcde918d…
sha256sum en7581_switch_ops.c # a6e04aad8df7e0d1…
sha256sum en7581_fp.h         # 8d45b176f251a07c…
sha256sum en7581_gsw_regs.h   # d0b3ad720707b386…
grep -c module_param en7581_gsw.c   # 5

# 2. 建核心 C6 树
cp -a $R/switch /tmp/switch_c6
cd /tmp/switch_c6 && patch -p1 --fuzz=0 < $S/switch/patches/wp12c6_fdb_event_type.patch
# 断言 switch_dev.c = f03eee238efd2b9d…

# 3. 构建（纪律：Module.symvers 保护）
bash $S/switch/tools/build_backend_module.sh -d /tmp/union -n en7581_fp -w $R
#   （-w 需指向含 switch/、phy_helper/、packet_hook/ 的 Module.symvers 的根）
make -C $K M=/tmp/switch_c6 ... modules   # 或同样走 build_backend_module.sh
#   参考 symvers 8d6da9db…（#140）

# 4. 落库（新目录，不动既有树）
mv /tmp/union $R/en7581_fp_union
mv /tmp/switch_c6 $R/switch_union

# 5. 全量 QEMU gate（一次跑齐 C1–C5 + P4 六组）
#    以 $R/wp12c5_qemu（17:18，src=c5 树）为模板，替换 src/ 为并集源码，
#    合并 merge_gate_c5.c 与 merge_gate_p4.c 到同一 gate 构建（当前从未同跑）
#    产出 10 个夹具全部重编重跑（§4.2）

# 6. 上板（RAM-only；按既有授权）
#    以 board19 流程为模板，FP_SHA 改为并集 ko 的实测 sha256；
#    保留 7138491c 作为回滚件。

# 7. 登记更新
#    新建 $S/switch/SHA256SUMS.wp12ao（本波已产出，含全部件与哈希）；
#    更新 board19/b20 工具的 FP_SHA 常量（新常量只在合并完成后写入）。
```

### 6.3 合并时的"不要做"

1. **不要**用工作版 `patches/wp12merge_all.patch`（`3b9acea1`，旧 0x60ff）重建——用 `patches/merged/wp12merge_all.patch`（`6a6fa282`）或直接 `cp -a en7581_fp`。
2. **不要**把 `wp12c8_qemu_export.patch` 放进合并序列（对任何现存树都 CONFLICT，QEMU-only）。
3. **不要**假设 `en7581_fp_work_c5` 已含 p3/p4（它只有 C5）；同理 p3/p4 树无 C5。
4. **不要**覆盖 `en7581_fp_merge`（`7138491c`，board19 gate 锁定件）。
5. **不要**在 Windows 侧重建（镜像 `en7581_gsw.c` 是 `4b91122f` 旧态，缺全部新补丁）。

### 6.4 合并后必须验证的"债"

| 债项 | 判据 |
|---|---|
| 并集源哈希 | §6.2 步骤 1 的 5 个断言全过 |
| 并集 ko 特性 | `modinfo` 含 5 个 parm；`nm` 含 `en7581_gsw_{fdb_set,fdb_get,mdb_set,mdb_update,set_mirror,set_mirror_port,set_bandwidth,dump,dump_refresh}`；`.set_mirror`/`.set_bandwidth`/`.mdb_set`/`.fdb_get`/`.dump`/`.dump2` 槽位非 NULL |
| C6 兼容 | 并集 ko `depends: switch,packet_hook,phy_helper`；`modprobe` 无 unknown symbol；switch.ko `__ksymtab` 49 项不变 |
| QEMU 六组 | C1/C2/C3/C4/C5 + P4 一次跑齐；`M1..M7` 全 pass、fail=0；0 Oops |
| 上板 | G1/G2/G4/G5/G6/G7 复跑；`0x6200` 边界仍 **HANG**（已知安全门，勿触）；write-sect 0/0 |
| 登记 | 新建 `SHA256SUMS.wp12ao`；board20 工具 FP_SHA = 新并集 ko |

---

## 附 A：本波未裁决/未覆盖

1. **`wp12c5_qemu` 在 `$S/switch/` 下只有 evidence**（Makefile/src/ko 在 `$R/` 顶层）——属"目录分裂"，合并时应统一到 `$S/switch/wp12c5_qemu/`。
2. **`wp12p4_qemu` 无 Makefile、无 src 目录**（gate 源在 evidence 根）——重建需补 Makefile。
3. **C5 与 P4 从未同 gate 构建**（§4.3）——合并后必须补一次同跑。
4. **`wp12c8_qemu_export.patch` 无任何可应用树**——建议标记为"历史专用，不参与合并"。
5. **`board17/18` 的 gate 常量（`2d91ac48`/`09cd90f9`/`21435a37`）是历史锁定**，不应改；只有新建的 board20 才写新常量。
6. **C6 修复只在 `switch_work_c6`**，`$R/switch`（冻结核心树）本身未打 C6——合并时须明确"核心树 = `switch` + C6"。

## 附 B：本波生成物

- 本文件：`$S/switch/wp12ao_integration_debt_inventory.md`
- 校验清单：`$S/switch/SHA256SUMS.wp12ao`（含制品、补丁、源、夹具、登记文件的哈希）
