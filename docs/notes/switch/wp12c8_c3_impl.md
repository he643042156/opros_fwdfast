# WP12c8 + WP12c3 — 单次寄存器探针（C8）与 MIB/RMON 计数器补齐（C3）

- 角色：子代理 F1（C8+C3 波次）
- 日期：2026-12-03
- 平台：Nokia XG-040G-MD（Airoha EN7581），6.18.60 realdev 内核 #140，官方 RouterOS 7.26beta7 用户态
- 工作副本：`$W = /home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod/en7581_fp_work_c8c3`
  （共享树 `$R/en7581_fp` 全程未改；本波只写 `$W`、`$S/switch/patches`、`$S/switch/wp12c8c3_qemu`）
- 依据：`wp12ac_kernel_offload_gap_inventory.md`（C8/C3 定义）、`wp12z2_h1_fix_qemu.md`（H1 守卫先例）、
  MT7531 Register Manual 第 6 章、MTK `mt753x_swconfig.c` 的 `mt753x_mibs[]`、上游 DSA `mt7530.c` 的
  `mt7530_read_port_stats()`
- 约束遵守：冻结模块零改动（`switch/`、`packet_hook/`、`phy_helper/`、`xt_misc/` 未触碰）；官方二进制零改动；
  未上板（板 OFF）；零 git；凭证零落盘

---

## 0. 结论速览

| 项 | 结果 |
|---|---|
| C8 产物 | `debugfs/en7581_gsw/probe` 单次寄存器探针（读/写各一次，无轮询、无批量）+ 模块参数 `probe_write_enable`、`probe_radius` |
| C3 产物 | `gsw_mib_items[]` 由 33 项扩到 **39 项**，覆盖 MTK 41 个具名端口计数器中除 TOC/ROC（64 位宽读，原有尾部处理）之外的全部 39 个；新增 6 条映射 |
| 补丁 | `wp12c8_probe_tool.patch`（219 行，零 `EXPORT_SYMBOL`）与 `wp12c3_mib_counters.patch`（72 行），互不重叠、可单独 apply/revert；两个都打 = 工作副本逐字节一致；QEMU 门禁额外叠加 staging-only 的 `wp12c8_qemu_export.patch`（54 行，4 条 `EXPORT_SYMBOL`） |
| 生产 `en7581_fp.ko` | **sha256 `1fe218ff92d16860e06e386dc29761ba28729c183301ff5c5b04dced040e7b65`，1,235,280 B**（无导出；板级镜像用它） |
| QEMU 门禁 `en7581_fp.ko` | sha256 `96c58fb00c70d5087025f25c814ec8751ea11d18ff20f18d97b87750d9ab4ad6`，1,239,560 B（仅验证用） |
| `$K/Module.symvers` | 构建前后均 `8d6da9db…6b7f`（夹具脚本自证；三次构建均未被改写） |
| QEMU 门 | C8.a–e、C3.a–c **共 14 项全 PASS**，`dmesg` 零 Oops/BUG/panic（见 §5；2026-12-03 用导出门禁产物重跑，见 §9） |
| 未做 | 板上验证（板 OFF）；`probe_radius` 的板级噪声评估；真实 GSW 窗口下的探针判定表 |

---

## 1. C8 — 单次寄存器探针

### 1.1 设计选择

驱动已有 debugfs 目录 `debugfs/en7581_gsw/{matrix,vtu,atu}`（`en7581_gsw_debugfs_init()`，只读
`seq_file`）。C8 沿用同一目录与同一把 `fp->gsw_lock`，新增**只写**属性 `probe`；不引入 ioctl、
不新增字符设备、不动 `switch_type->read/write`。

关键契约（与 wp12ac C8 一致）：

- 每次写入**恰好一次** 32 位 `readl`/`writel`；无轮询、无重试、无批量形式。
- 偏移必须通过既有 `gsw_valid_off()`（对齐、`<= EN7581_GSW_REG_MAX(0x7ffc)`、在映射窗口内）——
  **复用、不弱化**。
- Music 窗口（`0x6000–0x60ff`）由探针**无条件拒绝**：即使把 `block_music_win` 置 0，
  `gsw_probe_access()` 内仍单独判一次并返回 `-EINVAL`（wp12z H1 已证 0x6020 会挂死 AXI）。
- 写方向额外要求 `probe_write_enable=1`，默认 0。
- 命中 wp12ac C8.2 的「未知窗口」时记一条 `pr_warn`（`probe_radius=1` 默认开）；
  这些窗口我们没实现，读是纯 `readl` 无害，写可能踩到不认识的命令协议，所以日志用于板级留痕。

### 1.2 接口

属性路径：`/sys/kernel/debug/en7581_gsw/probe`（0600，仅当 `fp->sw.base != NULL` 时创建；
QEMU 无 GSW 窗口时不出现）。写格式：

| 输入 | 行为 |
|---|---|
| `0x4000` 或 `16384` | 读一个寄存器 |
| `r 0x4000` | 同上，显式 |
| `w 0x4000 0xdeadbeef` | 写一个寄存器（需 `probe_write_enable=1`） |

内核日志（`pr_info`/`pr_warn`）：

```
en7581_fp: probe read 0x4000 = 0x5a004000
en7581_fp: probe write 0x4000 <- 0xdeadbeef
en7581_fp: probe off 0x4000 refused: write denied (probe_write_enable=0)
en7581_fp: probe refuses music window 0x6020 (no EN7581 backing)
en7581_fp: probe read unknown window pmcr-ext/queue-map 0x3000-0x30ff (off 0x3000)
```

### 1.3 模块参数

| 名称 | 类型/权限 | 默认 | 含义 |
|---|---|---|---|
| `probe_write_enable` | bool 0644 | **0** | 允许探针写；0 时写返回 `-EPERM` |
| `probe_radius` | bool 0644 | **1** | 探针访问「未知窗口」时记 warning；0 时静默（仍可读） |

两者只作用于 debugfs 探针；冻结的 0x89F8/0x89F9 ioctl 路径仍只有 `block_music_win` 一条规则。

### 1.4 `gsw_probe_window()` 未知窗口表（wp12ac C8.2）

| 偏移区间 | 名称 |
|---|---|
| `0x3000–0x30ff` | `pmcr-ext/queue-map`（PMCR 扩展/队列映射，含 0x3080 命令） |
| `0x4030–0x4070` | `qos-table`（QoS 队列表/0x4030 命令） |
| `0x6040–0x6068` | `acl-policy`（ACL/策略表；与 0x6020 同构，同风险） |
| `0x6100–0x615c` | `port-attr/mirror`（端口属性/镜像/采样） |
| `0x2020–0x2030` | `per-port-5`（STAG01..67 + BSR_EXT1） |
| `0x6004` | `unknown 0x6004` |

### 1.5 QEMU-only 符号（`en7581_c8c3_*`）——已移出生产补丁

> **2026-12-03 评审返工**：本节的四个符号及其 `EXPORT_SYMBOL` **不再出现在生产补丁里**。
> 它们整体移入 staging-only 的 `wp12c8_qemu_export.patch`，只在 QEMU 门禁产物上叠加。
> 详见 §9。

板级不使用，仅为 QEMU 假窗口脚手架提供入口（内核无 `CONFIG_KALLSYMS_ALL`，独立 `.ko`
无法按名查模块数据符号）：

| 符号 | 用途 |
|---|---|
| `en7581_c8c3_oracle_fp` / `_type` | 导出指针，脚手架持有 fp/type 引用 |
| `en7581_c8c3_oracle_debugfs_dir` | `debugfs/en7581_gsw` 目录，供脚手架清理 |
| `en7581_c8c3_set_fp(fp)` | 把脚手架实例写进 `en7581_main.c` 的全局 `en7581_fp`（text 符号，kprobe 可见） |

四者全部只服务于 QEMU 脚手架：

- `_oracle_fp` / `_oracle_type` / `_oracle_debugfs_dir` 是纯数据槽，板级代码从不读取；
- `_set_fp()` 只写 `en7581_fp` 全局，板级由 platform probe 自己填，无人调用；
- `en7581_gsw_debugfs_init()/exit()` 里对 `_oracle_debugfs_dir` 的两次赋值同样只为脚手架，
  板级无消费者。

因此生产构建**不含**这些符号（`nm` 下 `__ksymtab_*` 为 0 条），QEMU 门禁构建才含。
C8 探针本身（`gsw_probe_access()` / `gsw_probe_write()` / `gsw_probe_fops` / 两个模块参数 /
`gsw_probe_window()` / `debugfs/en7581_gsw/probe`）与脚手架**无关**，全部留在生产补丁内。

---

## 2. C3 — MIB/RMON 计数器补齐

### 2.1 现状与目标

WP4 原表 `gsw_mib_items[]` 填 33 个具名项 + 2 个聚合和（`rx packet`/`tx packet`）+ 2 个 64 位宽读
（`rx byte`/`tx byte`）。MTK 原厂 `mt753x_mibs[]`、上游 DSA `mt7530_mib[]`、MT7531 RM 第 6 章三源一致：
每端口 **41 个具名计数器**。C3 目标是按冻结 124 名表补齐。

### 2.2 新增映射（6 条，索引全部沿用冻结 `switch_stat_names[]`）

| 冻结索引 | 冻结名字 | MIB 偏移 | RM 名称 | 语义依据 |
|---:|---|---:|---|---|
| 45 | `rx control` | `0xb0` RDPC_CTRL | RX CTRL Drop Packet | RM：RX_CTRL 错误中断导致的丢弃 |
| 47 | `rx length err` | `0x64` RFPC | RX Filtering Packet | RM：ARL 安全/长度/控制帧/端口图为零导致的过滤 |
| 91 | `policy drop packet` | `0xb8` RDPC_ARL | RX ARL Drop Packet | RM：风暴控制/trTCM/ACL 限速 |
| 92 | `custom drop packet` | `0xb4` RDPC_ING | RX Ingress Drop Packet | RM：入口限速器 |
| 95 | `rx unicast` | `0x68` RUPC | RX Unicast Packet | 精确同名 |
| 96 | `tx unicast` | `0x08` TUPC | TX Unicast Packet | 精确同名 |

命名映射的口径：冻结 124 名表来自官方 `switch.ko` 的 `.rodata` 指针表（本波从
`switch.ko` 的 `.rela.rodata` 逐条还原，索引 0–123 与源码 `switch_port.c` 逐字一致）；
MTK 计数器名与之并非一一对应，因此按语义就近落位，并在 `en7581_gsw.c` 的表头注释里
固化为契约（"0..57 原 WP4 映射不变，追加项见下"）。

### 2.3 64 位处理

| 计数器 | 偏移 | 处理 |
|---|---|---|
| TOC（TX Octets） | `0x48`，跨 `0x48/0x4c` | `gsw_mib_read(..., wide=true)`：读 `0x48` 取低 32 位、读 `0x4c` 取高 32 位；写入 `value[29]`，**不置有效位** |
| ROC（RX Octets） | `0xa8`，跨 `0xa8/0xac` | 同上；写入 `value[16]`，置位 `flags[16]` |

两处宽读与上游 DSA `mt7530_read_port_stats(size=2)` 的两次 `mt7530_read()` 序列一致；
`gsw_mib_read()` 是 WP4 既有函数，未改动。

**`tx byte`(29) 的既有约束保持不变**：冻结 `switch_port_get_stats64()` 把 flags bit 29 当
`tx_dropped` 选择位，所以 `value[29]` 只填不置有效位，避免把字节数当丢包数发布。

### 2.4 计数语义与"读即清"

MIB CCR（`0x4fe0`）由 `en7581_gsw_mib_reset()` 在 init 时写 `CCR_MIB_FLUSH|CCR_MIB_ACTIVATE`
（`0xf0` → `0x800000f0`），此后计数器持续累加；`gsw_stats_refresh_port()` 以 90 jiffies 节流
周期读取。厂商 `mtk_eth.ko` 的 `esw_cnt_read`（0x10c820）在 dump 末尾也执行同一 `0x4fe0` 写序列，
说明"刷新/激活"是官方用法，本波未改动该序列。

### 2.5 覆盖率

- 39/41 个 MTK 具名端口计数器进入 `gsw_mib_items[]`（其余 2 个为 TOC/ROC，由尾部宽读处理，
  所以实际 **41/41 全部上送**）。
- 冻结 124 名表中被置为有效的索引数：原 33 + 新增 6 = 39（另加聚合 44/52 与 `rx byte` 16）。
- ARL 侧的 8 个 `ARL Event 0..7`（`0x4f00–0x4f1c`）不在 124 名表内，C3 不涉及。

---

## 3. 字段级改动

全部改动在 `$W/en7581_gsw.c`；`en7581_gsw.h`、`en7581_main.c` 与 pristine 逐字节一致
（sha256 见 §7）。

| 位置 | 改动 |
|---|---|
| 参数区（`gsw_valid_off` 之前） | 新增 `probe_write_enable`、`probe_radius`、`EN7581_GSW_PROBE_ATTR/MAX`、`gsw_probe_window()` |
| `gsw_mib_items[]` 表头注释 | 追加 C3 契约说明（41 计数器、索引映射、TOC/ROC 处理） |
| `gsw_mib_items[]` 表尾 | 追加 6 条 C3 映射 |
| `gsw_stats_refresh_port()` | 仅注释补明 TOC/ROC 的 64 位语义（代码不变） |
| 新增 `/* C8 one-shot probe */` 段 | `gsw_probe_access()`、`gsw_probe_write()`、`gsw_probe_fops`（`en7581_c8c3_*` 导出与 `_set_fp()` 已移至 `wp12c8_qemu_export.patch`，见 §9） |
| `en7581_gsw_debugfs_init()` | 当 `fp->sw.base` 存在时创建 `probe`（记录 oracle 目录指针已移至门禁补丁） |
| `en7581_gsw_debugfs_exit()` | 仅 `debugfs_remove_recursive()`（清空 oracle 指针已移至门禁补丁） |

未改动的部分：`gsw_valid_off()` 本体（C8 只在其之上加判断）、`gsw_rd/gsw_wr/gsw_rmw/gsw_poll*`、
`gsw_mib_read()`、MIB CCR 序列、所有 ATU/VTU/PCR/PMCR 路径、冻结 `switch/` 全部文件。

---

## 4. 构建

```sh
bash $S/switch/tools/build_backend_module.sh \
     -d $W -n en7581_fp -w /home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod
```

- 该夹具脚本用 `$W/../{switch,phy_helper,packet_hook}/Module.symvers` 作 `KBUILD_EXTRA_SYMBOLS`
  （注意：`KBUILD_EXTRA_SYMBOLS` 需**空格分隔**，冒号分隔会被 modpost 当成单个路径——
  本波首选尝试踩到过，已在夹具脚本默认值中是正确的空格形式）。
- 构建前后 `$K/Module.symvers` 均为 `8d6da9db5ce4ff59b5532d0db282842a2d023a1846e6c8a7a08d148c90476b7f`。
- 产物：`$W/en7581_fp.ko`，1,235,280 B，sha256 `1fe218ff92d16860e06e386dc29761ba28729c183301ff5c5b04dced040e7b65`。
  工作副本源码为 `0e78e6283fea1bbb57273bb2022d87de1f02aa58af25bf8638b5ae77a4bf293d`（= pristine + C8 + C3，无导出）。
- QEMU 门禁产物在 `$S/switch/wp12c8c3_qemu/build_with_export/mod/`下构建（兄弟目录 `switch`/`include`
  为指向 `$R` 同名目录的符链）；源码为上述产物再叠加 `wp12c8_qemu_export.patch`
  得到 `7d7eaf3d6c12a28b302af7e5dc645962293c04c9d12cd933ed4f96244310f52f`。
- `modinfo`：`vermagic 6.18.60 SMP mod_unload aarch64`、`depends: switch,packet_hook,phy_helper`、
  `parm: block_music_win:bool`、`parm: probe_write_enable:bool`、`parm: probe_radius:bool`。

---

## 5. QEMU 验证（S-5）

### 5.0 环境

| 项 | 值 |
|---|---|
| 内核 | `#140` `Image.gz` sha256 `14d27265…e92e73` |
| DTB | `virt-qemu-2g2c.dtb` sha256 `7c1859f6…4d14` |
| 基座 initrd | `/home/free/xg-ros/build/wp12z2/src.cpio`（110,077,900 B，含 Lever B `.mem`） |
| 本波 initrd（首次） | `/home/free/xg-ros/build/wp12c8c3/initrd-fp-p0-wp12c8c3.cpio` sha256 `b635e22c…13c1`（单成员 newc，替换 `ros/en7581_fp.ko`，追加 2 个成员） |
| 本波 initrd（评审返工重跑） | `/home/free/xg-ros/build/wp12c8c3/initrd-fp-p0-wp12c8c3-gate.cpio` sha256 `e6703573…f374`，110,614,672 B（内存门禁产物 `96c58fb0…ad6`） |
| 启动器 | `/home/free/xg-ros/qemu-xg/wp12c8c3_run.sh`（端口 SSH 9994 / dbgsh 15234 / HTTP 9990 / telnet 9993 / winbox 9991） |
| 脚手架 | `$S/switch/wp12c8c3_qemu/wp12c8c3_harness.ko` sha256 `e2f5e59e…62de`（QEMU-only，不进板级镜像） |
| 用户态探针 | `$S/switch/wp12c8c3_qemu/wp12c8c3_probe` sha256 `4fe3e1db…890f`（aarch64 静态） |
| 证据（首次） | `$S/switch/wp12c8c3_qemu/evidence/{10_console.log,20_dmesg_gates.log,30_userland_c8.log}` |
| 证据（返工重跑） | `$S/switch/wp12c8c3_qemu/evidence/rework/{10_console.log,20_dmesg_gates.log,30_userland_c8.log,40_block_music_win_off.log,50_module_identity.log}` |

**为什么需要假窗口**：`qemu -M virt` 没有 `switch@1fb58000`，`en7581_fp` 的 platform probe 不运行，
`fp == NULL`，`debugfs/en7581_gsw/probe` 根本不会创建；C3 的 `gsw_stats_refresh_port()` 也要求
`fp->sw.base` 非空。脚手架因此：

1. `alloc_switchdev()` + `register_netdevice()` + `switch_init_add_overhead()`（3 端口 pmap）跑两遍：
   第一遍解析出 `switch_type id 51` 并在真 `type->init()` 处失败（-ENODEV，冻结核保留 `mac->type`，
   错误路径释放已建端口）；清空端口簿记后，用去掉 `init/reset/stop` 的本地副本跑第二遍，
   真正注册 3 个前端 netdev。
2. 分配 0x8000 假窗口，按 `0x5a00_oooo`（o = 偏移）填满，写入 `fp->sw.base/size`，
   并经 `en7581_c8c3_set_fp()` 发布为模块全局 `en7581_fp`。
3. **在核内**用生产 ethtool 路径（`get_sset_count/get_strings/get_ethtool_stats`）跑 C3 判定；
   随后**注销全部端口与 master**——否则 guest 的 IPv6/MLD 会对这些 netdev 发包，而数据面
   （QDMA/GDM）在 QEMU 不存在，本波第一次尝试即因此 panic（`__dev_queue_xmit` → NULL xmit）。
4. 调真 `en7581_gsw_debugfs_init()` 建 `debugfs/en7581_gsw/{matrix,vtu,atu,probe}`，保留给用户态 C8。

### 5.1 C8 门（用户态 `/ros/wp12c8c3_probe`，rc=0）

```
C8.a debugfs read of 0x4000 accepted                 PASS  ret=0 + one read log
C8.e read value is the harness pattern 0x5a004100    PASS  expect 0x5a004100
C8.b 0x6020 refused with -EINVAL                     PASS  expect -EINVAL
C8.b 0x6020 logs exactly one line                    PASS  delta must be 1
C8.c write denied while probe_write_enable=0         PASS  expect -EPERM + one refusal log
C8.c write allowed while probe_write_enable=1        PASS  expect ret=0 + one write log
C8.d unknown-window read logs exactly one warning    PASS  expect 0x3000 warning
```

补充反证（同一次启动，boot 后现场做）：`echo 0 > .../block_music_win` 后写 `0x6020`，内核仍打
`en7581_fp: probe refuses music window 0x6020 (no EN7581 backing)` 并返回 `-EINVAL` —— 探针不因
`block_music_win` 关闭而放宽 Music 窗口。

### 5.2 C3 门（核内脚手架，启动日志）

```
C3.a get_sset_count == 126                          PASS
C3.a tx byte (29) stays unpublished                 PASS  bit 29 是冻结 tx_dropped 选择位
C3.a C3 counters present by name                    PASS  rx control/rx length err/policy/custom/rx unicast/tx unicast/rx byte
C3.b flags bits 45/47/91/92/95/96 set               PASS  port2 flags0=0xe29cb01bc7ef5fff flags1=0x0000000198000001
C3.c rx control (0xb0) read from MIB window         PASS  expect 0x5a00_oot
C3.c rx length err (0x64) read from MIB window      PASS
C3.c policy drop (0xb8) read from MIB window        PASS
C3.c custom drop (0xb4) read from MIB window        PASS
C3.c rx unicast (0x68) read from MIB window         PASS
C3.c tx unicast (0x08) read from MIB window         PASS
C3.c rx byte (ROC 0xa8/0xac, 64-bit)                PASS  high word from 0xac
C3.c tx byte (TOC 0x48/0x4c, 64-bit, invalid bit)   PASS  filled but not published as valid
```

C3.c 的期望值直接来自假窗口的 `0x5a00_oooo` 模式（`oooo` = `0x4000 + port*0x100 + off`），
逐项比对说明：每个新映射确实读到了**正确的寄存器偏移**，且 64 位宽读的高字来自 `+4`。

### 5.3 无 Oops

启动日志（`10_console.log`）与 guest `dmesg`：`Oops`/`BUG:`/`kernel panic` 计数均为 **0**。
2026-12-03 返工重跑（导出门禁产物）同样为 **0**；详见 §9.4。
唯一遗留告警仍是基线同款 `dev_add_pack+0x104`（packet_hook 装载 WARNING，历次波次均有）。

### 5.4 QEMU 的证明边界

- 证明：C8 探针的**全部拒绝/放行/单次访问/日志条数**语义；C3 的**索引映射、有效位、
  64 位宽读序列、`tx byte` 不发布**语义，均在真实内核路径（debugfs write + 生产 ethtool ops）上成立。
- 不证明：真实 EN7581 GSW 窗口下各偏移的**可读/可写/挂死**判定（这正是 C8 工具的板级用途）；
  MIB 计数器在真实流量下的**数值正确性**（QEMU 无 GSW）。
- 假窗口的 39 个 MIB 读都是同一块 `vzalloc` 内存，所以本波证明的是**偏移与打包正确**，
  不是芯片语义。

---

## 6. 回退

### 6.1 源码回退（推荐，逐补丁独立）

```sh
cd $W
patch -p1 -R < $S/switch/patches/wp12c8_probe_tool.patch     # 只退 C8
patch -p1 -R < $S/switch/patches/wp12c3_mib_counters.patch   # 只退 C3
sha256sum en7581_gsw.c   # 期望 fdfeac30…c485（= pristine）
```

**两个生产补丁互不重叠**（C8 只碰探针区/debugfs 段，C3 只碰 MIB 表），已实测：
单独 apply → 与对应中间树逐字节一致；单独 revert → 回 pristine；两个都 apply → 与工作副本一致。
两种 apply 顺序（C8→C3 与 C3→C8）的**结果文件逐字节相同**
（`0e78e628…f293d`），只是 hunk 行号带偏移。

若门禁产物也在树里（非板级），退回时先退导出补丁：

```sh
patch -p1 -R < $S/switch/patches/wp12c8_qemu_export.patch   # staging-only，板级永远不打
```

### 6.2 行为回退（不重建）

```sh
rmmod en7581_fp && insmod /ros/en7581_fp.ko probe_radius=0      # 未知窗口静默
insmod /ros/en7581_fp.ko probe_write_enable=0 probe_radius=0    # 只读 + 静默（默认即此）
```
注意 `probe_write_enable=0` 是默认值；探针的 Music 窗口拒绝**没有**关闭开关（有意为之）。

### 6.3 产物回退

旧件 `en7581_fp.ko`（`21435a37…e2d0`，1,211,736 B，wp12z2 H1 修复件）仍在
`$R/en7581_fp/en7581_fp.ko`（共享树未被本波触碰）与 `/home/free/xg-ros/build/wp12z2/` 的
initrd 中，可直接替换 `/ros/en7581_fp.ko`。

本波产物也有两份归档：生产件 `$S/switch/wp12c8c3_qemu/build_production/en7581_fp.ko`
（`1fe218ff…e7b65`）与门禁件 `$S/switch/wp12c8c3_qemu/build_with_export/mod/en7581_fp.ko`
（`96c58fb0…ad6`）。**板级镜像只能用前者**。

---

## 7. 产物哈希

| 产物 | 大小 | sha256 |
|---|---:|---|
| `$W/en7581_fp.ko`（生产） | 1,235,280 B | `1fe218ff92d16860e06e386dc29761ba28729c183301ff5c5b04dced040e7b65` |
| `$S/switch/wp12c8c3_qemu/build_with_export/mod/en7581_fp.ko`（门禁） | 1,239,560 B | `96c58fb00c70d5087025f25c814ec8751ea11d18ff20f18d97b87750d9ab4ad6` |
| `$W/en7581_gsw.c`（生产） | — | `0e78e6283fea1bbb57273bb2022d87de1f02aa58af25bf8638b5ae77a4bf293d` |
| `$W/c8c3_full_oracle/en7581_gsw.c`（门禁） | — | `7d7eaf3d6c12a28b302af7e5dc645962293c04c9d12cd933ed4f96244310f52f` |
| `$W/en7581_gsw.h`（未改） | — | `cc1eb7dd5be651ed1e137abd472eebd5a02310d938936ad64b71001704d99838` |
| `$W/en7581_main.c`（未改） | — | `3a2c9d66f0880b5c831a7e7699c82ab25c82bf68d17bda7f0907a2f8756caec9` |
| `$S/switch/patches/wp12c8_probe_tool.patch`（生产） | — | `54dfcf33f53aed6baa42632d0c8a663a3b061dd45fab4cc0331812ed630f2a87` |
| `$S/switch/patches/wp12c8_qemu_export.patch`（staging-only） | — | `d491d209da964e9c9fc3c35227d30e8c9c4390429747a3627df108af5574e098` |
| `$S/switch/patches/wp12c3_mib_counters.patch` | — | `c259158a5137d35b20d8acbd8f6a7010af35813d85c9df1da9f05d2a0e2d1d95` |
| `$S/switch/wp12c8c3_qemu/wp12c8c3_harness.c` | — | `737e8e76e1f344a13dde5b1c781270c432ac748a88580f2e2becb0b8913e8eec` |
| `$S/switch/wp12c8c3_qemu/wp12c8c3_harness.ko` | 89,224 B | `e2f5e59e4dcd3b6a0f8822dc7b15e78361bb1bd1cfe59fe03ca47ac0573b62de` |
| `$S/switch/wp12c8c3_qemu/wp12c8c3_probe.c` | — | `ebcdfc96239bd44fd76ee4c36721fb7b1bbcc11004003837ee5c2f2ecee73794` |
| `$S/switch/wp12c8c3_qemu/wp12c8c3_probe` | 402,840 B | `4fe3e1dba295b920c685a395ab6b38020eda225985413ee4d37a7dd05932890f` |
| `$S/switch/wp12c8c3_qemu/Makefile` | — | `ed8981f6e1e0bbd75e1e20b615ecbf2ca41e4379c9428f9bd5c037d9ed12b195` |
| `/home/free/xg-ros/build/wp12c8c3/initrd-fp-p0-wp12c8c3-gate.cpio`（返工重跑） | 110,614,672 B | `e67035735f7cc7da66d7c0d58b7994c57cc07c29284f90651b8b82faef57f374` |
| `/home/free/xg-ros/qemu-xg/wp12c8c3_run.sh` | — | `18f21307cff48464f39bc2959b4f87f4703678fda0a1b2d216b6e86a99f3dd30` |
| `/home/free/xg-ros/build/wp12c8c3/wp12c8c3_patch_initrd.py` | — | `f710cd7d23de5890e65fcaea8b5a0e40a555219838787a5000830af5b3959b54` |
| `/home/free/xg-ros/build/wp12c8c3/initrd-fp-p0-wp12c8c3.cpio` | 110,612,952 B | `b635e22cbc36a28507a6690fe0bbdc75bdbdf83463f031ce4757ec35fecc13c1` |
| 证据 `10_console.log` | — | `da50236637e98a191f536a9473ba8048eea4d03ca3925c69b4bb0864be491079` |
| 证据 `20_dmesg_gates.log` | — | `1f97b67e2d0dba1574f196c4fddd464baf4435e577e635d03068087166d3920f` |
| 证据 `30_userland_c8.log` | — | `738cec29d64bd00085c45db6427151097ace8fb42bc8a8bb0fcebc80176d7ccf` |
| `$K/Module.symvers`（未变） | 567,990 B | `8d6da9db5ce4ff59b5532d0db282842a2d023a1846e6c8a7a08d148c90476b7f` |
| 冻结 `$R/switch/switch.ko`（未变） | 549,176 B | `1803b466370e3d70134b4cf26cbedaf5c95a6a6b1bf9483063de8c1c8b028071` |

自校验：`cd $S/switch && sha256sum -c SHA256SUMS.wp12c8c3`。

---

## 8. 与既有文档的关系

- **wp12ac §5-C8**：本波实现其"受控单次访问 + 判定表前置"的要求；`probe_radius` 的未知窗口
  清单逐条来自其 §3.2/§4.3。
- **wp12ac §5-C3**：本波把"最小 +4 项"扩到"完整 41 项"（39 项入表 + TOC/ROC 宽读），
  并保留 `tx byte`(29) 不作有效的约束。
- **wp12z2**：`block_music_win` 规则原样保留；C8 探针在其之上增加"无条件拒绝 Music 窗口"
  的更强保证（即使 `block_music_win=0`）。
- **S-5**：QEMU 先行完成；板上复核（真实窗口判定表、`probe_radius` 噪声）留给 RAM-only 任务。

---

## 9. 评审返工（2026-12-03）——导出符号移出生产补丁

### 9.1 决定与拆分口径

评审结论：**生产补丁必须零 `EXPORT_SYMBOL*` 行**。原 `wp12c8_probe_tool.patch`
里的四条导出（`en7581_c8c3_oracle_fp` / `_oracle_type` / `_oracle_debugfs_dir` /
`en7581_c8c3_set_fp`）只服务于 QEMU 假窗口脚手架，因此整体移入新的
staging-only 补丁 `wp12c8_qemu_export.patch`。

拆分线定在**“C8 探针功能”与“脚手架入口”之间**：

| 代码 | 去向 | 理由 |
|---|---|---|
| `probe_write_enable` / `probe_radius` 模块参数 | 生产 | 探针本体行为，板级可用 |
| `gsw_probe_window()` 未知窗口表 | 生产 | 探针本体（`probe_radius` 依赖） |
| `gsw_probe_access()` / `gsw_probe_write()` / `gsw_probe_fops` | 生产 | 探针本体 |
| `debugfs_create_file("probe", ...)` 与 `gsw_valid_off()` 复用 | 生产 | 探针本体 |
| `en7581_c8c3_oracle_fp` / `_oracle_type` / `_oracle_debugfs_dir` 三个数据槽 | **门禁** | 纯脚手架；板级零消费者 |
| `en7581_c8c3_set_fp()` | **门禁** | 仅把脚手架 fp 写进全局；板级由 platform probe 填 |
| `debugfs_init/exit()` 里对 `_oracle_debugfs_dir` 的两次赋值 | **门禁** | 仅为脚手架清理服务 |

注意：`en7581_c8c3_oracle_debugfs_dir` 的**赋值点**位于 `en7581_gsw_debugfs_init()/exit()`，
它们本身不属于探针，所以随导出一起移出；C8 探针的 `probe` 属性创建逻辑不受影响，
仍在生产补丁内。

### 9.2 两个产物

| 产物 | 用途 | 大小 | sha256 |
|---|---|---:|---|
| `$W/en7581_fp.ko`（生产） | **板级镜像必须用它** | 1,235,280 B | `1fe218ff92d16860e06e386dc29761ba28729c183301ff5c5b04dced040e7b65` |
| `build_with_export/mod/en7581_fp.ko`（门禁） | 仅 QEMU 验证，不进板级 | 1,239,560 B | `96c58fb00c70d5087025f25c814ec8751ea11d18ff20f18d97b87750d9ab4ad6` |

两者的唯一差异就是那四个导出：门禁件多出 16 个符号（4 个实体 + 4 个 `__kstrtab`
+ 4 个 `__kstrtabns` + 4 个 `__ksymtab`）。已用 `nm` 逐条比对；**生产件 `__ksymtab_*`
计数 = 0**。

两份产物已归档：

```
$S/switch/wp12c8c3_qemu/build_production/en7581_fp.ko
$S/switch/wp12c8c3_qemu/build_with_export/mod/en7581_fp.ko
```

### 9.3 构建复现

```sh
# 生产件：$W 工作副本已是生产源码（无导出）
bash $S/switch/tools/build_backend_module.sh -d $W -n en7581_fp -w /home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod

# 门禁件：在 scratch 副本上叠加导出补丁
cd $S/switch/wp12c8c3_qemu/build_with_export/mod
patch -p1 < $S/switch/patches/wp12c8_qemu_export.patch
bash $S/switch/tools/build_backend_module.sh -d $PWD -n en7581_fp -w /home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod
```

`build_with_export/` 下的 `switch` 与 `include` 是指向 `$R` 同名目录的符链
（模块 Makefile 用 `-I$(src)/../switch -I$(src)/../include`，所以 scratch 副本必须保持
相同的兄弟层级）。两次构建前后 `$K/Module.symvers` 均为
`8d6da9db…6b7f`。

### 9.4 门禁重跑（导出产物，14/14 PASS，0 Oops）

环境：内核 #140（`14d27265…e92e73`）+ `virt-qemu-2g2c.dtb`（`7c1859f6…4d14`），
initrd `e6703573…f374`（内存门禁件 `96c58fb0…ad6`）。
证据在 `$S/switch/wp12c8c3_qemu/evidence/rework/`。

C3（核内脚手架打印）：

```
C3.a get_sset_count == 126                          PASS
C3.a tx byte (29) stays unpublished                 PASS
C3.a C3 counters present by name                    PASS
C3.b flags bits 45/47/91/92/95/96 set               PASS  port2 flags0=0xe29cb01bc7ef5fff flags1=0x0000000198000001
C3.c rx control (0xb0) read from MIB window         PASS
C3.c rx length err (0x64) read from MIB window      PASS
C3.c policy drop (0xb8) read from MIB window        PASS
C3.c custom drop (0xb4) read from MIB window        PASS
C3.c rx unicast (0x68) read from MIB window         PASS
C3.c tx unicast (0x08) read from MIB window         PASS
C3.c rx byte (ROC 0xa8/0xac, 64-bit)                PASS
C3.c tx byte (TOC 0x48/0x4c, 64-bit, invalid bit)   PASS
```

C8（用户态 `/ros/wp12c8c3_probe`，rc=0）：

```
C8.a debugfs read of 0x4000 accepted                 PASS  ret=0 + one read log
C8.e read value is the harness pattern 0x5a004100    PASS  expect 0x5a004100
C8.b 0x6020 refused with -EINVAL                     PASS  expect -EINVAL
C8.b 0x6020 logs exactly one line                    PASS  delta must be 1
C8.c write denied while probe_write_enable=0         PASS  expect -EPERM + one refusal log
C8.c write allowed while probe_write_enable=1        PASS  expect ret=0 + one write log
C8.d unknown-window read logs exactly one warning    PASS  expect 0x3000 warning
```

补充反证（`40_block_music_win_off.log`）：`block_music_win=0` 后写 `0x6020`，内核仍打
`en7581_fp: probe refuses music window 0x6020 (no EN7581 backing)` 并返回 `-EINVAL`。

`dmesg | grep -cE "Oops|BUG:|kernel panic"` = **0**；`10_console.log`（含启动全程）同样 0。

> 计数口径：C3 段 12 行是脚手架打印的 12 个 PASS 行（4 条 C3.a、1 条 C3.b、7 条 C3.c），
> C8 段 7 行是用户态 7 个 PASS 行；合计 19 个 PASS 行，对应门禁定义的 14 个检查项
> （C8.a–e、C3.a–c；部分项由多行共同判定，如 C8.b 的返回值＋日志条数）。

### 9.5 补丁 apply/revert 验证（对 pristine `fdfeac30…c485`）

| 步骤 | 结果 |
|---|---|
| pristine + `wp12c8_probe_tool.patch` | rc=0，零 fuzz，得 `c09f484b…a2fe`（C8-only） |
| 再 + `wp12c3_mib_counters.patch` | rc=0，得 `0e78e628…f293d`（= 工作副本生产源码） |
| 反向：C8 → C3 逐个 `-R` | rc=0，回 `fdfeac30…c485`，`diff` 无差异 |
| C3→C8 顺序 apply | 结果文件与 C8→C3 逐字节相同 |
| 两个生产补丁的 `EXPORT_SYMBOL` 计数 | `wp12c8_probe_tool.patch` = **0**；`wp12c3_mib_counters.patch` = **0** |
| `wp12c8_qemu_export.patch` | 仅能在生产树上叠加（得 `7d7eaf3d…f52f`），`-R` 可退回生产源码 |

### 9.6 工作副本与证据位置

- `$W/en7581_gsw.c` 已改为生产源码（`0e78e628…f293d`），`$W/en7581_fp.ko` 就是生产产物。
- 带导出的完整源码另存于 `$W/c8c3_full_oracle/en7581_gsw.c`（`7d7eaf3d…f52f`），
  供重建门禁件与回溯。
- 未打包的旧补丁/文档快照在 `$S/switch/wp12c8c3_qemu/evidence/rework/orig/`。
- 本轮**未**同步 Windows 镜像；由主 agent 在全部波次合并后统一同步。
