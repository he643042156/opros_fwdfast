# WP12p4 — H1 类挂死风险剩余写守卫（`block_aclq_win` / `block_qos_win` / 0444 Music）

- 日期：2026-12-03
- 角色：P4（H1 类剩余写守卫落地波）
- 工作副本（唯一改动处）：`$W=$R/en7581_fp_work_p4`（从合并树 `$M=$R/en7581_fp_merge` 复制）
- 未触碰：`$M`、`$R/en7581_fp`、`$R/switch`、其他 agent 工作目录；官方二进制零改动；板 OFF/禁碰；零 git；凭据不落盘；无 Windows 同步
- 交付：本文件、`$S/switch/patches/wp12p4_write_guards.patch`、`$S/switch/SHA256SUMS.wp12p4`、`$S/switch/wp12p4_qemu/`
- 约定：`$R=/home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod`、`$S=$R/realdevice_merge/staging/wp12`、`$K=/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev`

---

## 0. 结论速览

| 项 | 结果 |
|---|---|
| 新参数 `block_aclq_win` | **加**（bool，默认 on，`0444`）。**读+写均拒绝** `0x3080–0x309f`（S17 ACL/队列表命令窗） |
| 新参数 `block_qos_win` | **加**（bool，默认 on，`0444`）。**只拒绝写**：`0x4030–0x403f`、`0x4050–0x405f`、`0x406c–0x406f`、`0x4070–0x4077`；**读全部放行**（保 C3 MIB / ethtool -S） |
| `block_music_win` | `0644` → **`0444`**（运行期 sysfs 不可清）；证伪改为**加载期参数** |
| `0x2020–0x2030` | **明确不守卫**（协调者更正；见 §1.2） |
| 警告-only 列表 | `0x400–0x417`、`0x13c2`、`0x3060–0x3067` 加入 `probe_radius` 探针分类（不拒绝） |
| 新 `en7581_fp.ko` | sha256 **`da1b37a9098cc53c401de95293b8e74d29124948065a112088b58033572f2f1b`**，**1,293,064 B**（可复现：两次构建同哈希） |
| 零导出 | 源码 `^EXPORT_SYMBOL` = 0；ko `__ksymtab` = 0 |
| `$K/Module.symvers` | 构建前/后均 `8d6da9db5ce4ff59b5532d0db282842a2d023a1846e6c8a7a08d148c90476b7f` |
| QEMU 膝内 gate（真实 0x89F8/0x89F9） | **P4 23/23 PASS**；合并回归 **C8 2 / C3 12 / C1 47 / C2 11 / C4 11 全 PASS，0 Oops** |
| QEMU 用户态 gate | `wp12p4_probe` **8/8 PASS**（rc=0） |
| 上板 | 无（板 OFF） |

---

## 1. 背景：wp12ak 审计 + 协调者更正

`wp12ak_unguarded_hang_risk_audit.md` 把官方 `net` 会写、当前守卫不覆盖、且无 EN7581 存在性证据的段列为 UNGUARDED & UNVERIFIED。本波只落地其中**风险已确立**的部分，并执行协调者对 `0x2020–0x2030` 的更正。

### 1.1 本波处理的段

| 段 | `net` 写点（伪代码） | 形状 | 处置 |
|---|---|---|---|
| `0x3080–0x309f` | `$P/0x6de58.c:22`、`0x6de90.c:25-33`（`0x80000000` 命令 + bit26 + 1000 次轮询） | H1 同型 | `block_aclq_win`，读+写拒绝 |
| `0x4030–0x403f` | `$P/0x7a9c4.c:23-26`、`0x7a8cc.c:28-31`、`0x7a69c.c:33/73`、`0x7ab24.c:32`、`0x7ad90.c:23`、`0x7b960.c:52` | H1 同型，但与 MT7531 RM p.524 的 **RO 计数器 TL64PC_P0** 地址冲突 | `block_qos_win`，**只拒绝写** |
| `0x4050–0x405f`、`0x406c–0x406f`、`0x4070–0x4077` | `$P/0x61da4.c:240-256`（port doSet 读改写）、`0x78430.c:34`、`0x79cc8.c:32`、`0x7ab24.c:32/60`、`0x7ad90.c:23` | 读改写 / QoS 表 dump-load | `block_qos_win`，**只拒绝写** |

### 1.2 本波**不**守卫的段（按协调者更正 + 审计弱可达性）

| 段 | 理由 |
|---|---|
| **`0x2020–0x2030`** | **协调者更正（覆盖审计）**：这是每端口 ARL 块的 STAG01/STAG23/STAG45/STAG67（MTK `mt753x_regs.h`：`STAG01 = PORT_CTRL_REG(p, 0x20)`），块在 EN7581 **确实存在**（我方 PCR `0x2004` 工作），且主板 **Boot #28 已连续运行 4136 s（69 min）** 且 `net` 的 100 ms 定时器活跃 —— 若写该段命中缺失硅片，板子会在 100 ms 内挂死。**守卫它只会破坏正常硬件访问。** |
| `0x400–0x417` | 审计判弱可达（ARL 表 0 命令窗，variant 39 无写点验证）；**加入探针警告列表** |
| `0x13c2` | 审计判弱可达（scheduler seed，`0x1300` 读安全）；**加入探针警告列表** |
| `0x3060–0x3067` | 审计判弱可达（S17 链，variant 39 不可达）；**加入探针警告列表** |

---

## 2. `block_aclq_win`（`0x3080–0x309f`，读+写拒绝）

### 2.1 为什么读也拒绝（设计裁定）

审计证明**我方代码从不读** `0x3080–0x309f`：整段只有官方 `net` 的 S17 链会读（`FUN_0006de58` 的 1000 次轮询、`FUN_0006ea3c` 的 bit16/索引读），而该链在 variant 39 上由 Ops 工厂 `FUN_000927ec → FUN_00067f7c(0x27) → MediatekSwitchOps` 排除，`0x71f04` 零静态调用者。既然没有我方读取方需要保，**同时拒绝读**是更安全的选择：

- 去掉第二条到达「可能未解码窗口」的路径（读也可能在 `readl` 中停摆，与 H1 的 `0x6020` 同型）；
- 边界测试无歧义（整段一个判据）；
- `0x3000–0x30ff` 其余地址（PMCR/PMSR/DBG_CNT）不受影响。

### 2.2 实现

```c
#define EN7581_GSW_ACLQ_WIN_START	0x3080
#define EN7581_GSW_ACLQ_WIN_END		0x309f

static bool block_aclq_win = true;
module_param(block_aclq_win, bool, 0444);

/* gsw_valid_off() 内，Port 6 规则之后： */
if (block_aclq_win &&
    off >= EN7581_GSW_ACLQ_WIN_START &&
    off <= EN7581_GSW_ACLQ_WIN_END) {
        pr_info_ratelimited(EN7581_FP_NAME
                            ": S17 ACL/queue window reg 0x%x rejected (absent on EN7581)\n",
                            off);
        return false;
}
```

`gsw_probe_access()` 复用同一 `gsw_valid_off()`，因此 C8 探针路径同规则（探针不会成为绕过口）。

---

## 3. `block_qos_win`（写-only 拒绝）

### 3.1 四个子段与证据

| 子段 | MT7531 RM 定义 | 官方 `net` 写点 | 裁定 |
|---|---|---|---|
| `0x4030–0x403f` | **有**：`0x4030 = TL64PC_P0`，`Type = RO`（p.524；`0x4034/38/3c` 同页族） | `$P/0x7a9c4.c:23-26` 等 QoS purge/load | RO 计数器**不可能**同时是读写命令寄存器 → 异族语义；写危险，读必须保（C3 MIB 的 port0「tx 64」） |
| `0x4050–0x405f` | **零命中** | `$P/0x61da4.c:240-256`（port doSet 读改写） | 未定义 → 只拒写 |
| `0x406c–0x406f` | **零命中**（RM 的 `RMPC_P0` 是 `0x406C` 但属 RX 计数表，写侧未证） | `$P/0x78430.c:34`、`0x79cc8.c:32` | 只拒写 |
| `0x4070–0x4077` | **零命中** | `$P/0x7ab24.c:32/60`、`$P/0x7ad90.c:23` | 只拒写 |

### 3.2 为什么只拒绝写

`0x4030` 同时是我方 C3 MIB 的 `MT7530_PORT_MIB_TX_PKT_SZ_64`（offset `0x30`，port0 基址 `0x4000`），`ethtool -S` 读整页。若在 `gsw_valid_off()` 里整段拒绝，会**误伤 C3 MIB 与 `ethtool -S`**。因此守卫只能放在 `en7581_gsw_reg_write()`（读路径 `en7581_gsw_reg_read()` 不经过它）。

### 3.3 实现要点

- 谓词 helper `gsw_qos_win_write(off)` 由 ioctl 写路径与 C8 探针写路径**共用**，保证两处判据一字不差。
- 日志：`QoS write-only window reg 0x%x rejected (read-only on EN7581)`（`pr_info_ratelimited`）；探针侧另有一条 `probe refuses QoS write-only window reg 0x%x`。
- **读路径完全不改**（`en7581_gsw_reg_read()` 无新判据）。

---

## 4. `block_music_win` 0644 → 0444

### 4.1 变更

```c
-module_param(block_music_win, bool, 0644);
+module_param(block_music_win, bool, 0444);
```

### 4.2 后果（对证伪测试）

Boot #34 G4 曾用**运行期 sysfs 写** `block_music_win=0` 证伪 H1（写后读回 `N`、同一命令 76.2 s 无 prompt、看门狗复位）。风险已理解后，**该能力不再需要**：

- `0444` 下运行期 `echo 0 > .../block_music_win` 在 `open()` 即失败（sysfs 根带 `KERNFS_ROOT_EXTRA_OPEN_PERM_CHECK`，`fs/kernfs/file.c:629-637`），返回 `-EACCES`；
- 板上**证伪必须走加载期参数**：`rmmod en7581_fp && insmod /ros/en7581_fp.ko block_music_win=0`（QEMU 已实测该路径有效，见 §6.4）。

QEMU 实测（`30_runtime_sysfs_0444.log`）：三个参数运行期写均 `Permission denied`（rc=1），读回仍 `Y`；加载期 `insmod ... block_music_win=0 block_aclq_win=0 block_qos_win=0` 读回 `N/N/N`。

---

## 5. 完整范围表（我方后端现在特殊对待的**每一段**）

图例：**R+W 拒** = `gsw_valid_off()` 内拒绝（读与写都 `-EINVAL`）；**W 拒** = 仅 `en7581_gsw_reg_write()` 拒绝；**放行** = 正常下发；**警告** = 仅 `probe_radius` 探针分类日志。

| 段 | 块名（证据） | 处置 | 参数 | 依据 |
|---|---|---|---|---|
| `0x6000–0x61ff` | Port 6 SGMII 块（MT7531 RM §1.1 p.6；Boot #34 实测 `0x6020` 挂死） | **R+W 拒** | `block_music_win`（0444） | wp12z H1、wp12z2、wp12ag 扩段；Boot #34 |
| `0x3080–0x309f` | S17 ACL/队列表命令窗（RM `0x3050–0x30af` 空洞；`net` `FUN_0006de58/0x6de90`） | **R+W 拒** | `block_aclq_win`（0444） | 本波 §2；wp12ak §2/§5.4-F |
| `0x4030–0x403f` | port0 MIB `TL64PC_P0` 等（RM p.524，RO） | **W 拒**（读放行） | `block_qos_win`（0444） | 本波 §3；RM p.524；C3 MIB |
| `0x4050–0x405f` | MIB 空洞（RM 零命中） | **W 拒**（读放行） | `block_qos_win` | 本波 §3；`0x61da4` 读改写 |
| `0x406c–0x406f` | MIB 空洞（RM `RMPC_P0=0x406C` 属 RX 计数表） | **W 拒**（读放行） | `block_qos_win` | 本波 §3 |
| `0x4070–0x4077` | MIB 空洞（RM 零命中） | **W 拒**（读放行） | `block_qos_win` | 本波 §3 |
| `0x2020–0x2030` | 每端口 ARL `STAG01/23/45/67`（MTK `mt753x_regs.h`；`PCR(0x2004)` 已证块存在） | **放行**（明确不守卫） | — | 协调者更正；Boot #28 4136 s |
| `0x400–0x417` | ARL 表 0 命令窗（RM 零命中） | **警告**（探针分类） | `probe_radius` | 审计弱可达 |
| `0x13c2` | scheduler seed（RM 零命中；`0x1300` 读安全） | **警告**† | `probe_radius` | 审计弱可达 |
| `0x3060–0x3067` | MAC 块空洞（RM 零命中） | **警告** | `probe_radius` | 审计弱可达（S17 链） |
| `0x3000–0x30ff` 其余 | PMCR/PMSR/DBG_CNT（RM §5.3.1 p.407；我方在用） | **放行** | — | 板上验证 |
| `0x4000–0x4fff` 其余 | 各端口 MIB（RM §6，RO） | **放行**（读为主） | — | C3 MIB / `ethtool -S`；Boot #10 |
| `0x4fe0` | `MIBCCR`（RM p.704） | **放行** | — | `en7581_gsw_mib_reset()` 在用 |
| `0x0000–0x00ff` | ARL 表（RM §2.7.1 p.22） | **放行** | — | VLAN/ATU 在用 |
| `0x0600–0x0614` | S16/S17 ATU 族（RM 零命中，但 Boot #31 `host print` 实测可读可写） | **放行** | — | 板上实证 |
| `0x1000–0x16ff` | Scheduler/ERLCR（RM p.248） | **放行**（C2 自有 `0x1000–0x16ff` 范围检查） | — | C2；Boot #10/#31 |
| `0x17000070`/`0x1c0004xx`/`0x58400–0x58c1c`/`0x90000+`/`0x110000+` | 超 `EN7581_GSW_REG_MAX=0x7ffc` | **自然拒绝** | — | `gsw_valid_off()` 的 `off <= 0x7ffc` |

> † `0x13c2` 地址不是 4 字节对齐，`gsw_valid_off()` 在对齐检查处即拒绝（`probe off 0x13c2 refused: offset rejected by gsw_valid_off`），`gsw_probe_window()` 的警告标签对任何实际探针访问都不可达；保留该标签只为声明「若将来出现对齐访问，探针会记录」。其余两个 warning-only 段（`0x400–0x417`、`0x3060–0x3067`）的警告已实测触发（见 §6.5）。
>
> 说明：`0x6000–0x61ff` 的 `gsw_probe_window()` 分类标签（`acl-policy`/`port-attr/mirror`/`unknown 0x6004`）只是探针文案，实际访问一律先被 `block_music_win` 拒绝（wp12ag §3.3）。

---

## 6. QEMU 验证（S-5）

### 6.0 夹具

| 项 | 值 |
|---|---|
| 内核 | `#140` `Image.gz` sha256 `14d272659463982a4a84d2da1a46055e3d69b9bcdd88dd1bd61848d057e92e73` |
| DTB | `virt-qemu-2g2c.dtb` sha256 `7c1859f68ea7ea73b70d207f0d8b630ec03554ceec5218d3190d0fdc2e049d14` |
| 基座 initrd | `/home/free/xg-ros/build/wp12ag/initrd-fp-p0-wp12ag.cpio` |
| wp12p4 initrd | `/home/free/xg-ros/build/wp12p4/initrd-fp-p0-wp12p4.cpio` sha256 `f1ecb2c1a9e37fca01432998fa42fd70a01d567b59fe7566c3bfb5d37bc72588`（112,876,616 B；替换 `ros/en7581_fp.ko`、`ros/wp12merge_gate.ko`，追加 `ros/wp12p4_probe`） |
| gate 模块 | `merge_gate_p4.c`（本波）+ 合并树 12 个后端对象编成 `wp12merge_gate.ko` sha256 `58daeb5f8058f33db9f6011c5461dcabc91cac80d8c582689eca8e11a1db5a82`（1,650,656 B） |
| 用户态探针 | `wp12p4_probe` sha256 `3ecd1a880f0f0d06edc8e683beafe099855b2c27b0c27b74e3046448b4a651e4`（269,192 B，aarch64 静态） |
| 启动器 | `/home/free/xg-ros/qemu-xg/wp12p4_run.sh`（gate 端口 SSH 10064 / dbgsh 15284 / HTTP 10060 / telnet 10063 / winbox 10061；prod 10074/15294/10070/10073/10071） |
| 证据目录 | `$S/switch/wp12p4_qemu/` |

### 6.1 膝内 gate（真实 0x89F8/0x89F9）—— **23/23 PASS**

`11_gate_kernel_checks.txt`（要点）：

```
PASS P4 P1 aclq write 0x3080 BLOCKED (window kept 0x5a003080, ioctl ret=0)
PASS P4 P1 aclq write 0x3088 BLOCKED (...)
PASS P4 P1 aclq write 0x3090 BLOCKED (...)
PASS P4 P1 aclq write 0x309c BLOCKED (...)
PASS P4 P1 aclq read 0x3080 refused (desc=0xffffffea, want 0xffffffea)
PASS P4 P1 aclq-boundary write 0x30a0 ACCEPTED ret=0 val=0xa5a500a0
PASS P4 P2 qos write 0x4030 BLOCKED (window kept 0x5a004030, ioctl ret=0)
PASS P4 P2 qos write 0x4054 BLOCKED (...)
PASS P4 P2 qos write 0x406c BLOCKED (...)
PASS P4 P2 qos write 0x4074 BLOCKED (...)
PASS P4 P2 qos read 0x4030 ACCEPTED val=0x5a004030 (C3 MIB)
PASS P4 P2 qos read 0x4054 ACCEPTED val=0x5a004054 (C3 MIB)
PASS P4 P2 qos read 0x406c ACCEPTED val=0x5a00406c (C3 MIB)
PASS P4 P2 qos read 0x4074 ACCEPTED val=0x5a004074 (C3 MIB)
PASS P4 P2 C3 MIB port2 tx64 (0x4230) = 0x5a004230 want 0x5a004230
PASS P4 P2 mib-port2-boundary write 0x4230 ACCEPTED ret=0 val=0x5a004230
PASS P4 P3 per-port ARL (deliberately unguarded) write 0x2020 ACCEPTED ret=0 val=0xc0de2020
PASS P4 P3 per-port ARL (deliberately unguarded) write 0x2024 ACCEPTED ret=0 val=0xc0de2024
PASS P4 P3 per-port ARL (deliberately unguarded) write 0x2028 ACCEPTED ret=0 val=0xc0de2028
PASS P4 P3 per-port ARL (deliberately unguarded) write 0x202c ACCEPTED ret=0 val=0xc0de202c
PASS P4 P3 per-port ARL (deliberately unguarded) write 0x2030 ACCEPTED ret=0 val=0xc0de2030
P4 RESULT pass=23 fail=0
RESULT M1=23/0 M3=12/0 M4=47/0 M5=11/0 M6=11/0
```

**关键判读**：
- 冻结核心 `switch_port.c:0x89F9` **忽略** `type->write()` 返回值（厂商行为），故判据是「窗口值未变」而非 ioctl 返回码；`0x89F8` count=0 把 `type->read()` 结果放 `desc[0]`，被拒读回来是 `0xffffffea`（`-EINVAL`）。
- `0x4030` 等**读仍返回值**（`0x5a004030`…），与写被拒同时成立 —— 正是 C3 MIB 依赖的性质；并直接用生产 `get_ethtool_stats()` 证明 port2 的 tx64 仍读到 `0x5a004230`。
- `0x2020–0x2030` 五个 STAG 字**全部写成功**，坐实「不过度守卫」。
- **每次拒绝恰好一条守卫日志**。本文件的膝内 gate 共触发 S17 5 条（`0x3080`×2 —— 写一次 + 读一次；`0x3088/0x3090/0x309c` 各 1）、QoS 4 条（`0x4030/0x4054/0x406c/0x4074` 各 1），见 `12_guard_log_lines.txt`；用户态 probe 的 `probe refuses QoS write-only window` 另行恰好 1 条（`20_userland_p4_guard.log`）。

### 6.2 用户态 gate —— **8/8 PASS**（`20_userland_p4_guard.log`，rc=0）

```
P4a block_music_win is 0444 (runtime write rejected)       PASS  open -EACCES, value stays Y
P4b block_aclq_win is 0444 (runtime write rejected)        PASS  open -EACCES, value stays Y
P4c block_qos_win is 0444 (runtime write rejected)         PASS  open -EACCES, value stays Y
P1 probe write 0x3080 refused with exactly one log         PASS  expect -EINVAL + 1 line
P1 probe read 0x3080 refused with exactly one log          PASS  expect -EINVAL + 1 line
P2 probe_write_enable writable (0644)                      PASS
P2 probe write 0x4030 refused with exactly one log         PASS  expect -EINVAL + 1 line
P2 probe read 0x4030 ACCEPTED (C3 MIB keeps working)       PASS  expect ret=0 + 1 read log
RESULT fails=0
```

### 6.3 合并回归（C8 7 / C3 12 / C1 47 / C2 11 / C4 11，0 Oops）

- 膝内：`C8 2/0`（debugfs 属性存在）、`C3 12/0`、`C1 47/0`、`C2 11/0`、`C4 11/0`；`grep -cE "Internal error|Oops|BUG:|kernel panic|soft lockup"` = **0**（`13_cleanliness.txt`）。
- 用户态 C8：`21_userland_c8_regression.log` = **19 PASS / 1 FAIL**。唯一 FAIL 是 `G2 block_music_win=0 writable  FAIL  cannot open param` —— **这正是 0444 变更的预期后果**（Boot #34 用的运行期清守卫能力被有意移除）。C8.a–e 与 wp12ag G1/G3/G4 共 19 项全 PASS。
- 生产 ko 复核（`MODE=prod`，装载 `$W/en7581_fp.ko`）：`en7581_fp: loaded (switch_type id 51)`、`wp12v_selftest` sub11 两项 PASS、0 Oops。

### 6.4 加载期证伪路径 —— 有效（`31_loadtime_override.log`）

```
BASE:  block_music_win=Y block_aclq_win=Y block_qos_win=Y
sh: can't create .../block_aclq_win: Permission denied   runtime_sysfs_rc=1
loadtime_insmod_rc=0
block_music_win=N block_aclq_win=N block_qos_win=N
```

即：运行期 sysfs 清守卫**被拒**；`rmmod` + `insmod ... block_music_win=0 block_aclq_win=0 block_qos_win=0` **有效**。这是 0444 之后板上证伪的**唯一**入口。

> 注：gate 脚手架（`wp12merge_gate.ko`）的 `rmmod` 会因合成设备未完全拆除而在 `switch_stop_all_ports` 处 panic（QEMU-only 既有脚手架行为，与本波改动无关，生产 ko 的 `rmmod` 无此问题）。故 §6.4 的加载期证据取自**生产 ko** 实例。

### 6.5 警告-only 段实测（探针日志）

`wp12p4_probe` 之外，本波另在 guest 内直接对 debugfs 探针逐地址读取，确认警告标签按预期记录且**不拒绝**（读数成功）：

```
en7581_fp: probe read unknown window arl-table0-cmd 0x400-0x417 (warning only, unguarded) (off 0x400)
en7581_fp: probe read unknown window arl-table0-cmd 0x400-0x417 (warning only, unguarded) (off 0x410)
en7581_fp: probe read unknown window mac-hole 0x3060-0x3067 (warning only, unguarded) (off 0x3060)
en7581_fp: probe read unknown window mac-hole 0x3060-0x3067 (warning only, unguarded) (off 0x3064)
en7581_fp: probe read unknown window per-port-arl-stag 0x2020-0x2030 (writable, proven on board) (off 0x2020)
en7581_fp: probe read unknown window qos-table 0x4030-0x4070 (off 0x4030)
```

`0x13c2` 因非 4 字节对齐，在 `gsw_valid_off()` 的对齐检查处被拒（`probe off 0x13c2 refused: offset rejected by gsw_valid_off`），探针分类标签不可达 —— 见 §5 表注 †。

证据：`wp12p4_qemu/40_probe_warning_ranges.log`。

---

## 7. 构建

```sh
# Module.symvers 夹具（强制恢复并自证）
cp -p $S/evidence/wp12f_Module.symvers_k138 $K/Module.symvers
bash $S/switch/tools/build_backend_module.sh -d $W -n en7581_fp -w $R
```

```
K symvers : 8d6da9db5ce4ff59b5532d0db282842a2d023a1846e6c8a7a08d148c90476b7f (pre)
K symvers : 8d6da9db5ce4ff59b5532d0db282842a2d023a1846e6c8a7a08d148c90476b7f (post)
ko        : da1b37a9098cc53c401de95293b8e74d29124948065a112088b58033572f2f1b  1,293,064 B
RESULT    : OK
```

- **可复现**：两次独立构建同哈希（`da1b37a9…`）。
- **零导出**：源码 `^EXPORT_SYMBOL` = 0，ko `__ksymtab` = 0。
- `modinfo`：`vermagic 6.18.60 SMP mod_unload aarch64`；`depends: switch,packet_hook,phy_helper`；五个 parm：`block_music_win`/`probe_write_enable`/`probe_radius`/`block_aclq_win`/`block_qos_win`。

---

## 8. 补丁（独立、`-p1`、零导出）

`$S/switch/patches/wp12p4_write_guards.patch`（sha256 `3ddae2d4dac22d514cd609c5487beec9cb8c021559771455cb5142f68ac064dc`，8,959 B）：

- 基线：**合并树 `$M`**（`en7581_gsw.c` sha256 `aabd5f66…8390`）。
- 只改一个文件 `en7581_gsw.c`。
- `patch -p1 --dry-run` rc=0；应用后与 `$W/en7581_gsw.c` **逐字节一致**。
- `grep -c "^+EXPORT_SYMBOL"` = **0**。

---

## 9. 回退

### 9.1 整树回退（最快）

```sh
rm -rf $R/en7581_fp_work_p4     # 生产树 $M / 共享 $R/en7581_fp 从未被本波改动
```

### 9.2 单补丁回退

```sh
cd <merged 树副本> && patch -p1 -R < $S/switch/patches/wp12p4_write_guards.patch
```

### 9.3 行为回退（不重建）

加载期传参即可恢复原始放行（**运行期 sysfs 已不可写**）：

```sh
insmod /ros/en7581_fp.ko block_aclq_win=0 block_qos_win=0 block_music_win=0
```

---

## 10. 交付物清单

| 文件 | sha256 |
|---|---|
| `$S/switch/patches/wp12p4_write_guards.patch` | `3ddae2d4dac22d514cd609c5487beec9cb8c021559771455cb5142f68ac064dc` |
| `$W/en7581_gsw.c` | `c0ceb712c506c5ac61359b2b5b763fff6a83abed45ffdee668e05137d14dc5e1` |
| `$W/en7581_fp.ko` | `da1b37a9098cc53c401de95293b8e74d29124948065a112088b58033572f2f1b`（1,293,064 B） |
| `/home/free/xg-ros/build/wp12p4/initrd-fp-p0-wp12p4.cpio` | `f1ecb2c1a9e37fca01432998fa42fd70a01d567b59fe7566c3bfb5d37bc72588` |
| gate 源 `merge_gate_p4.c` | `6ae3eb8d524a883e7874044550903feb6da35dc01d29b72d9c95e1eb395d4489` |
| 用户态源 `wp12p4_probe.c` | `c0303c23b5d244b3a7ca027f1196f13921093613d492e0f9c8723565cff5feaf` |
| 证据 `10_gate_console.log` … `40_probe_warning_ranges.log` | 见 `SHA256SUMS.wp12p4` |

自校验：`cd $S/switch && sha256sum -c SHA256SUMS.wp12p4`
