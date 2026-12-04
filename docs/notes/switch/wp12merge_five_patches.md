# wp12merge — 五补丁合并（C8/C3/C1/C2/C4）+ 生产构建 + 统一 QEMU 回归

- 日期：2026-12-03
- 角色：M1（integration merge）
- 范围：把五个独立开发的后端补丁合并成一棵树，构建生产产物，跑统一 QEMU 回归；**未上板**（板 OFF/禁碰）；**零 git**；冻结模块与官方二进制零改动
- 约定：`$R=/home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod`、`$S=$R/realdevice_merge/staging/wp12`、`$K=/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev`、`$M=$R/en7581_fp_merge`（新工作树）

---

## 0. 结论速览

| 项 | 结果 |
|---|---|
| 合并树 | `$M=$R/en7581_fp_merge`（从共享 `$R/en7581_fp` 整树复制；共享树全程未改） |
| 基线 | `en7581_gsw.c` = `fdfeac306ad895c45243273f7025abac8e64f08bd726470b066d213bfa18c485` = pristine+H1（与 `wp12z2_h1_fix_qemu.md` §6.1 的 `6c3f580073881044c92b943450134b924a91754be9db4d922ba110682b02727e` pristine 加 H1 后一致） |
| 补丁顺序 | c8 → c3 → c1 → c2 → c4（`patch --forward`，`-p1`/`-p2` 按各补丁前缀） |
| 冲突 | **4 处 hunk 失败**（全部可预期）：`en7581_gsw.h` ×2（C2、C4 原型块）、`en7581_switch_ops.c` ×2（C4 文件头 NULL 清单 + ops 表 slots）；全部手工解决 |
| 零导出 | 合并树 `EXPORT_SYMBOL*` 指令 **0 条**；生产 ko `__ksymtab` 符号 **0 个**；staging-only 导出补丁 **未应用** |
| C4 补丁的唯一偏离 | 其生产补丁自带 `EXPORT_SYMBOL(en7581_gsw_qemu_set_fp)`；合并时剥离（脚手架经 kprobe 解析该 text 符号），见 §3.5 |
| 生产 ko | **sha256 `f1c49db560343b30a8ad4564040f23c5332d6024b898af3ce843bb1861672e89`，1,287,888 B**；`vermagic 6.18.60 SMP mod_unload aarch64`；`depends: switch,packet_hook,phy_helper`；`parm: block_music_win/probe_write_enable/probe_radius` |
| `$K/Module.symvers` | 构建前后 **`8d6da9db5ce4ff59b5532d0db282842a2d023a1846e6c8a7a08d148c90476b7f`**（夹具自证，未被改写） |
| 统一 QEMU 回归 | C8 7/7、C3 12/12、C1 47/47、C2 11/11、C4 11/11、wp12v selftest PASS；**0 Oops/BUG/panic/soft-lockup**（见 §5） |
| 生产模式复核 | `en7581_fp.ko` 真身启动 + wp12v selftest PASS；日志 `Internal error|Oops|BUG:|kernel panic|soft lockup` 计数 **0** |
| Windows 同步 | 27 个源文件 + 6 个补丁，逐文件 SHA-256 **0 diff**，无构建产物（见 §6） |

---

## 1. 输入与基线核对

| 补丁 | 大小/哈希（生产） | 前缀 |
|---|---|---|
| `patches/wp12c8_probe_tool.patch` | sha256 `54dfcf33f53aed6baa42632d0c8a663a3b061dd45fab4cc0331812ed630f2a87`（`SHA256SUMS.wp12c8c3`） | `a/en7581_gsw.c`（`-p1`） |
| `patches/wp12c3_mib_counters.patch` | sha256 `c259158a5137d35b20d8acbd8f6a7010af35813d85c9df1da9f05d2a0e2d1d95` | `a/en7581_gsw.c`（`-p1`） |
| `patches/wp12c1_port_mirror.patch` | sha256 `9917a51daff25c225f782b120402675379c14d13ef08ab1d9073ab0e84cc00e2` | `a/en7581_fp/…`（`-p2`） |
| `patches/wp12c2_port_rate_limit.patch` | sha256 `bce2f74261d20113a9e5ec493d174f5c352629496a6c3511a152fa1de81e77eb` | `a/en7581_fp/…`（`-p2`） |
| `patches/wp12c4_mdb_offload.patch` | sha256 `d3137aa242da3128513372a6723e10c22afc3fd281d499b158113fee428c59f2` | `a/en7581_fp/…`（`-p2`） |

基线自证：`sha256sum $R/en7581_fp/en7581_gsw.c` = `fdfeac306ad895c45243273f7025abac8e64f08bd726470b066d213bfa18c485`；把 `wp12z2_en7581_gsw_h1.patch` 反向应用得 `6c3f580073881044c92b943450134b924a91754be9db4d922ba110682b02727e`（与 `wp12z2_h1_fix_qemu.md` §6.1 记载的 pristine 一致）。五个补丁在同一副本上分别 `--dry-run` 全部通过，确认同源基线。

```sh
cp -a $R/en7581_fp $M
cd $M
patch -p1 --forward --no-backup-if-mismatch < $S/switch/patches/wp12c8_probe_tool.patch
patch -p1 --forward --no-backup-if-mismatch < $S/switch/patches/wp12c3_mib_counters.patch
patch -p2 --forward --no-backup-if-mismatch < $S/switch/patches/wp12c1_port_mirror.patch
patch -p2 --forward --no-backup-if-mismatch < $S/switch/patches/wp12c2_port_rate_limit.patch
patch -p2 --forward --no-backup-if-mismatch < $S/switch/patches/wp12c4_mdb_offload.patch
```

> 说明：C1/C2/C4 的补丁头是 `a/en7581_fp/<file>`，在 `$M` 内以 `-p2` 落地；C8/C3 头是 `a/<file>`，`-p1`。任务书所称「全部 `-p1` 相对 `en7581_fp/`」指补丁作者的目录约定，非文件系统层级。

---

## 2. 应用顺序与 fuzz/offset 记录

| 步骤 | 补丁 | 结果 | offset / fuzz |
|---|---|---|---|
| 1 | C8 | 全成功 | 无 |
| 2 | C3 | 全成功 | 4 个 hunk 均 offset **+54**（C8 先把行号推后）；应用后 `en7581_gsw.c` = `0e78e6283fea1bbb57273bb2022d87de1f02aa58af25bf8638b5ae77a4bf293d`，与 C8+C3 波工作副本**逐字节一致** |
| 3 | C1 | 全成功 | `gsw.c` 两 hunk offset **+54**；`gsw.h`/`fp.h`/`switch_ops.c` 干净 |
| 4 | C2 | **`gsw.h` hunk FAILED**；其余成功 | `gsw.c` hunk#1 **fuzz 2**（offset +59）、hunk#2 offset +338；`switch_ops.c` hunk#1 fuzz 1、#3 fuzz 1 |
| 5 | C4 | **`gsw.h` hunk FAILED**、**`switch_ops.c` hunk#1/#3 FAILED** | `gsw.c` hunk#1 fuzz 1（offset +347）、hunk#2 offset +670；`fp.h` offset +10；`switch_ops.c` hunk#2 fuzz 1 |

失败 hunk 全部为「同一原型块/同一 ops 表」的叠加冲突，均按预期；无 `.rej` 残留（解决后删除）。

---

## 3. 冲突逐条与解决

### 3.1 `en7581_gsw.h` — C2 原型（第 1 处失败）

C2 要在 `en7581_gsw_fdb_get` 后插入 `en7581_gsw_set_bandwidth` 原型；C1 已把 `set_mirror*` 原型插在同一锚点。解决：按槽位分组重排原型块（C2 → C1 → C4），保留每条的 `[Cx]` 注释：

```c
int en7581_gsw_fdb_get(...);
/* [C2] 0x89F2/0x89F3 rate limit: +0x48 set_bandwidth slot. */
int en7581_gsw_set_bandwidth(struct switch_port *port, u32 tx, u32 rx);
/* [C1] 0x89F5 mirroring: +0x158 master slot and +0x160 port slot. */
int en7581_gsw_set_mirror(...);
int en7581_gsw_set_mirror_port(...);
/* [C4] multicast MDB offload: +0xd8 / +0xe0 / +0xe8. */
int en7581_gsw_mdb_set(...);
void en7581_gsw_mdb_update(...);
void en7581_gsw_update_mc_flooding(...);
```

### 3.2 `en7581_gsw.h` — C4 原型（第 2 处失败）

同上锚点冲突；按 3.1 的最终顺序落位。

### 3.3 `en7581_switch_ops.c` — 文件头「Deliberate NULL slots」清单（C4 hunk#1 失败）

C1 已先把 `set_mirror, set_mirror_port` 从清单移除并追加 C1 说明段；C2 又把 `set_bandwidth` 移除；C4 的 hunk 基于更早的清单文本，故失败。解决：重写为**当前真实状态**——删除已实现的 6 个槽，保留仍为 NULL 的槽，并加「Filled after the design baseline」段逐槽标注来源：

```
 * Deliberate NULL slots (design section 7.2):
 *   set_isolation, set_mac_address, set_bridge (phase 1: ...), flush_vlan,
 *   bond_flush, bond_add, bond_set_state, dump, dump2, self_test, ioctl,
 *   reserved_1a0, reserved_1a8.
 *
 * Filled after the design baseline (each slot keeps its frozen offset):
 *   +0x048 set_bandwidth        C2, 0x89F2/0x89F3 -> ERLCR
 *   +0x158 set_mirror           C1, 0x89F5 (master)
 *   +0x160 set_mirror_port      C1, 0x89F5 (port netdev)
 *   +0x0d8 mdb_set              C4, switchdev PORT/HOST_MDB -> ATU
 *   +0x0e0 mdb_update           C4, MROUTER state -> flood rebuild
 *   +0x0e8 update_mc_flooding   C4, MFC.UNM_FFP rebuild
```

### 3.4 `en7581_switch_ops.c` — ops 表 slots（C4 hunk#3 失败）

C1 已在 `.fdb_get` 后插入 `.set_mirror/.set_mirror_port`，C2 在 `.port_set_vlan_opts` 后插入 `.set_bandwidth`；C4 的 `.mdb_*` 插入点被挤开。解决：最终表按下列顺序（节选），C4 三槽在 `.fdb_get` 之后、`.set_mirror` 之前：

```c
	.port_set_vlan_opts	= en7581_ops_port_set_vlan_opts,
	.set_bandwidth		= en7581_ops_set_bandwidth,	/* C2 */
	.fdb_set		= en7581_ops_fdb_set,
	.fdb_get		= en7581_ops_fdb_get,
	.mdb_set		= en7581_ops_mdb_set,		/* C4 */
	.mdb_update		= en7581_ops_mdb_update,	/* C4 */
	.update_mc_flooding	= en7581_ops_update_mc_flooding,/* C4 */
	.set_mirror		= en7581_ops_set_mirror,	/* C1 */
	.set_mirror_port	= en7581_ops_set_mirror_port,	/* C1 */
	.init			= en7581_ops_init,
```

同时把表尾「Deliberate NULL slots」注释块补一句：C1/C2/C4 的 6 个槽**不再是 NULL**，不得再列入该块。

### 3.5 C4 补丁内嵌的 QEMU 导出（约束冲突，主动偏离）

C4 的**生产补丁**内含 `EXPORT_SYMBOL(en7581_gsw_qemu_set_fp)`（`wp12c4_mdb_offload.patch` 第 341 行）。这与「生产产物零导出、staging-only 导出单独成补丁」的纪律冲突，且其 C4 脚手架实际用 `sym_addr()`（kprobe 解析 text 符号）取该地址，**不需要导出**。解决：合并时删除该行，改留一段注释说明偏离与理由（`en7581_gsw.c` 尾部）。这是本次合并对单个补丁的**唯一内容偏离**。

### 3.6 C2 的 `gsw.c` fuzz 2（hunk#1）

C2 在 `en7581_gsw_apply_static()` 末尾插入 GERLCR 初始化；C1 先在同函数插入了 mirror 状态清零。fuzz 2 命中位置正确（两段并存，顺序为 C1 清零 → C2 GERLCR），已人工复核。

---

## 4. 最终 ops 表槽位清单（填充 vs NULL）

`struct switch_type en7581_switch_type` 共 **44** 个初始化项；逐槽状态：

| 槽（偏移） | 状态 | 说明 |
|---|---|---|
| `id/tx_reserve/overhead/flags/max_l2mtu/fdb_size/bond_count/vlan_bitmap_size/flags2/queue_map/phy_ops` | 值 | 既有标量/指针 |
| `+0x048 set_bandwidth` | **C2 填充** | → `en7581_gsw_set_bandwidth`（ERLCR/GERLCR） |
| `+0x0d8 mdb_set` | **C4 填充** | → `en7581_gsw_mdb_set`（ATU） |
| `+0x0e0 mdb_update` | **C4 填充** | → `en7581_gsw_mdb_update`（flood 重建） |
| `+0x0e8 update_mc_flooding` | **C4 填充** | → `en7581_gsw_update_mc_flooding`（MFC.UNM_FFP） |
| `+0x108 fdb_set` | 既有 | `en7581_ops_fdb_set` |
| `+0x110 fdb_get` | 既有 | `en7581_ops_fdb_get`（S3） |
| `+0x158 set_mirror` | **C1 填充** | → `en7581_gsw_set_mirror`（CFC） |
| `+0x160 set_mirror_port` | **C1 填充** | → `en7581_gsw_set_mirror_port`（PCR） |
| `init/cleanup/reset/check/stop/rx/rx_fast/set_l2mtu/read/write/update_stats` | 既有 | 见源文件 |
| `set_switched/set_enabled/port_xmit/port_xmit_fast/link_changed/info` | 既有 | 见源文件 |
| `set_stp/set_aging/set_opts/port_flush/port_add_vlan/port_del_vlan/port_set_vlan_opts` | 既有 | 见源文件 |
| `set_isolation` | **NULL**（有意） | 设计 7.2；无调用方需求 |
| `set_mac_address` | **NULL**（有意） | 设计 7.2 |
| `set_bridge` | **NULL**（有意） | phase 1：桥成员经 PCR/PVID 路径下发 |
| `flush_vlan` | **NULL**（有意） | 设计 7.2 |
| `bond_flush/bond_add/bond_set_state` | **NULL**（有意） | `bond_count=0`；`vlan_bitmap_size=0` 使 per-VLAN 重放不运行 |
| `dump/dump2/self_test/ioctl` | **NULL**（有意） | 设计 7.2 |
| `reserved_1a0/reserved_1a8` | **NULL**（有意） | 分派冲突裁定（另案） |

**C8 探针钩子**不在 ops 表：它是 `debugfs/en7581_gsw/probe`（仅当 `fp->sw.base` 非空时创建）+ 两个模块参数（`probe_write_enable`、`probe_radius`），已随 C8 补丁落位。

结论：**最终 ops 表与期望槽位清单一致**——6 个目标槽全部填充，NULL 清单与注释块准确（已删除 C1/C2/C4 填充项，保留其余）。

---

## 5. 生产构建

```sh
bash $S/switch/tools/build_backend_module.sh -d $M -n en7581_fp -w $R
```

| 项 | 值 |
|---|---|
| 编译 | 12 个对象全部 CC，`LD [M] en7581_fp.ko`；仅既有 `MODULE_DESCRIPTION` 告警 |
| 产物 | `$M/en7581_fp.ko`，**1,287,888 B**，sha256 **`f1c49db560343b30a8ad4564040f23c5332d6024b898af3ce843bb1861672e89`** |
| `$K/Module.symvers` | 构建前/后均 `8d6da9db5ce4ff59b5532d0db282842a2d023a1846e6c8a7a08d148c90476b7f`（夹具自证） |
| 导出 | `nm | grep -c __ksymtab` = **0**；`EXPORT_SYMBOL` 指令 0 条 |
| modinfo | `vermagic 6.18.60 SMP mod_unload aarch64`；`depends: switch,packet_hook,phy_helper`；三个 parm |
| staging-only 补丁 | `wp12c1_qemu_export.patch`、`wp12c8_qemu_export.patch` **均未应用** |

---

## 6. 统一 QEMU 回归（S-5）

### 6.0 夹具

| 项 | 值 |
|---|---|
| 内核 | `#140` `Image.gz` sha256 `14d272659463982a4a84d2da1a46055e3d69b9bcdd88dd1bd61848d057e92e73`；DTB `7c1859f68ea7ea73b70d207f0d8b630ec03554ceec5218d3190d0fdc2e049d14` |
| 基座 initrd | `/home/free/xg-ros/build/wp12z2/src.cpio`（110,077,900 B，sha256 `56e2bcb96016f15d0ecdb765613d424237ed6ce7c1f0ae06edf6d57e19724984`；含 Lever B `.mem`） |
| gate initrd | `/home/free/xg-ros/build/wp12merge/initrd-fp-p0-wp12merge.cpio` sha256 `c10b0bd3f1a2c0f19468c10e2466b6baff3a63a12009424d5981ca765002eeb0` (112,536,536 B)（替换 `ros/en7581_fp.ko`，追加 gate/probe/selftest/ioctl） |
| 统一 gate 模块 | `$S/switch/wp12merge_qemu/wp12merge_gate.ko` sha256 `c2a42078c6390bab7e25cb66619b386ddae1a8135784ae7e9cf4877f0b3b4bb3`（1,591,616 B）——把合并后 12 个后端对象 + 5 个 gate 对象编成一个模块；`en7581_main.c` 的 `module_init/exit` 改名为 `en7581_fp_init_orig/_exit_orig`，由 gate 显式调用，保证 switch_type id 51 与 platform driver 注册路径与真身一致 |
| 用户态 C8 探针 | `$S/switch/wp12merge_qemu/wp12merge_probe` sha256 `c3bf0faf46e74281f3715795a3de80925ca4b6953f9bd846abe446ee8c77434e`（由 wp12c8c3_probe.c 改 `PARAM_PATH` 指向 `wp12merge_gate` 后静态编译） |
| 启动器 | `/home/free/xg-ros/qemu-xg/wp12merge_run.sh`（`MODE=gate|prod`；端口 SSH 10024 / dbgsh 15244 / HTTP 10020 / telnet 10023 / winbox 10021） |
| 证据 | `$S/switch/wp12merge_qemu/evidence/{10_console_gate.log,11_console_hold.log,20_gates.log,30_identities.txt,40_userland_c8.log,41_wp12v_regression.log,42_cleanliness.log}` |
| 生产模式 initrd | `/home/free/xg-ros/build/wp12merge/initrd-fp-p0-wp12merge-prod.cpio` sha256 `43147a391910d0f1bd541c72b71fcc3ed14fb1d165345822492666bf3136e208` (110,944,788 B)；`MODE=prod`，端口 10034/15254 |

**gate 与真身的关系**：gate 模块用**合并后的真实后端源码**（同一 `en7581_gsw.c/.h`、`en7581_switch_ops.c`、`en7581_fp.h`、`en7581_gsw_regs.h`）编成，只额外拼入 QEMU 脚手架；`type->init/reset/stop/set_l2mtu` 在 gate 的本地 ops 副本上置 NULL（原因：init/reset 需要真实 GSW 窗口语义，`set_l2mtu` 会触 QDMA GDM——`qemu -M virt` 无此硬件）。C1/C2/C4 的中断路径仍走冻结核心的 real dispatch（`switch_ioctl`/`switch_port_ioctl`/switchdev notifier）。

### 6.1 分组结果

| 组 | 结果 | 证据要点 |
|---|---|---|
| **C8 探针（用户态）** | **7/7 PASS** | `/ros/wp12merge_probe` rc=0：C8.a 读 0x4000 接受（一条读日志）；C8.e 读回 `0x5a004100`=假窗口模式；C8.b `0x6020` 拒绝 `-EINVAL` 且恰好一条日志；C8.c `probe_write_enable=0` 写被拒 `-EPERM`；=1 时写成功；C8.d 未知窗口（0x3000）恰好一条 warning。另有内核侧 2/2：`debugfs/en7581_gsw` 与 `.../probe` 存在 |
| **C3 MIB（核内 ethtool）** | **12/12 PASS** | `get_sset_count==126`；`tx byte(29)` 不发布；C3 六计数器按名存在；flags 45/47/91/92/95/96 置位；6 个新偏移逐一读回假窗口模式（rx control 0xb0、rx length 0x64、policy 0xb8、custom 0xb4、rx unicast 0x68、tx unicast 0x08）；rx byte(ROC 0xa8/0xac) 与 tx byte(TOC 0x48/0x4c) 64 位宽读正确 |
| **C1 端口镜像** | **47/47 PASS** | m0 双槽非空；d1–d4 经 `switch_ioctl 0x89F5` 真分派（CFC/PCR 生效、返回值被冻结核心屏蔽=厂商一致）；r0–r19 返回码矩阵：lan4(4) 允许（r8/r11/r18）、CPU6 结构性拒绝 `-EINVAL`（r4/r7/r19）、重复 `-EEXIST`（r2/r3/r5/r10）、删除语义（r12 RX 清/TX 留、r13 清后自动关 MIRROR_EN）、`r16` CPU PCR 无镜像位、`r17` CFC.CPU_PMAP 保持 `0x40` |
| **C2 端口限速** | **11/11 PASS** | `set_bandwidth` 槽= `en7581_ops_set_bandwidth`；1M/10M/100M/disable/500M 五档 ERLCR 编码逐字节比对（`0x00fa878f / 0x09c4828f / 0x61a8828f / 0x00000000 / 0xe848828f`）；GERLCR 低 8 位 `0x18`；`-ERANGE` 守卫（port7，0x1740 未被写）；端口 5 边界 `0x1540` 正确；CPU6 `-EOPNOTSUPP`（0x1640 未动） |
| **C4 组播 MDB** | **11/11 PASS** | G0 `mac->mdb` 已分配；G1/G2/G3/G4 PORT_MDB 增删与读回并集/残留/擦除；G5 HOST_MDB → CPU 位 `0x40`；G6/G7 MROUTER → UNM_FFP 随 querier 变化（`0x44`→`0x40`）；G7b 无 querier 时 PORT_MCAST_FLOOD 生效（`0x48`）；G8 非 switch netdev `-EOPNOTSUPP` 且无 ATU 写；G9 `fdb_set/fdb_get` 往返（vid 200 → port id） |
| **wp12v 交叉回归** | **PASS** | `fdb_set=en7581_ops_fdb_set [wp12merge_gate] fdb_get=en7581_ops_fdb_get [wp12merge_gate] (+0x108/+0x110)`；`sub11 key-fault ret=-22 -> PASS slot taken`；`sub11 mapped -> PASS vendor-parity (ret 0, no ATU result: GSW absent)`；用户态 `/ros/wp12v_ioctl` `PASS_SLOT_TAKEN` + `PASS_VENDOR_PARITY` |
| **Oops/BUG/panic/soft-lockup** | **0** | gate 运行日志与生产模式日志分别 `grep -cE "Internal error|Oops|BUG:|kernel panic|soft lockup"` = 0 |

汇总行（gate 模块 init 末尾自报）：`RESULT M1=2/0 M3=12/0 M4=47/0 M5=11/0 M6=11/0`。

### 6.2 生产模式复核（真身 ko）

`MODE=prod` 启动 `$B/en7581_fp.ko`（生产产物）+ `wp12v_selftest.ko`：`en7581_fp: loaded (switch_type id 51)`；selftest 全 PASS；日志 0 Oops/BUG/panic。

### 6.3 无法运行的分组

无。五个功能组与 wp12v 交叉回归全部在合并构建上跑通。

---

## 7. Windows 同步（R-08）

| 项 | 值 |
|---|---|
| 目标 | `E:\project\ipq_router\XG-040G-MD\fwdfast\fwdfast_kmod\en7581_fp\` |
| 方式 | 服务器端 `tar`（源文件白名单，排除 `*.o *.ko *.cmd *.mod *.mod.c Module.symvers modules.order .tmp_versions ..module-common.o`）→ Windows 解包 → 逐文件覆盖 |
| 源文件 | **27 个**（19 `.c` + 4 `.h` + `Makefile` + `Kconfig` + 6 个 `NOTES_*.md`；`en7581_fp.mod.c` 已被白名单排除） |
| 补丁 | `patches/` 下 6 个：5 个生产补丁 + `wp12merge_all.patch` |
| 校验 | 逐文件 SHA-256：源文件 **27/27 一致（0 diff）**；补丁 **6/6 一致（0 diff）** |
| 产物泄漏检查 | `ls | grep -E "\.(o|ko|cmd|mod|mod\.c)$|modules\.order|Module\.symvers"` → NO_ARTIFACTS |

镜像为自描述：`patches/` 内即本轮五个权威补丁 + 合并总补丁。

---

## 8. 回退说明

### 8.1 整树回退（最快）

```sh
rm -rf $R/en7581_fp_merge            # 共享 $R/en7581_fp 从未被改动，仍在基线
```

### 8.2 单补丁丢弃（推荐方式：从基线重建，跳过该补丁）

合并后的 `en7581_gsw.c/.h`、`en7581_switch_ops.c` 已含多补丁交叠改写，**不能**在合并树上单独 `patch -R`（C1/C2/C4 会因上下文改写而失败，实测见 §8.4）。正确做法：

```sh
rm -rf /tmp/rebuild && cp -a $R/en7581_fp /tmp/rebuild && cd /tmp/rebuild
# 按需跳过某个补丁，其余四个照常应用
patch -p1 --forward < $S/switch/patches/wp12c8_probe_tool.patch     # 不要 C8 就跳过本行
patch -p1 --forward < $S/switch/patches/wp12c3_mib_counters.patch   # 不要 C3 就跳过本行
patch -p2 --forward < $S/switch/patches/wp12c1_port_mirror.patch    # 不要 C1 就跳过本行
patch -p2 --forward < $S/switch/patches/wp12c2_port_rate_limit.patch# 不要 C2 就跳过本行
patch -p2 --forward < $S/switch/patches/wp12c4_mdb_offload.patch    # 不要 C4 就跳过本行
```

丢弃单补丁后需**手工删除**对应的 ops 表槽与文件头清单条目（若丢弃 C1/C2/C4），并（若丢弃 C4）确认 `en7581_gsw_qemu_set_fp()` 的调用方只剩 QEMU 脚手架。

### 8.3 行为回退（不重建，仅关守卫/参数）

```sh
insmod /ros/en7581_fp.ko block_music_win=0        # 关闭 H1 Music 窗口守卫（危险，仅证伪实验）
insmod /ros/en7581_fp.ko probe_write_enable=0 probe_radius=0   # C8 探针只读+静默（默认即此）
```

C1/C2/C4 的槽无运行时开关；要关闭只能走 §8.2 重建。

### 8.4 实测：合并树上单补丁 `-R` 的结果

| 补丁 | `patch -R --dry-run` | 原因 |
|---|---|---|
| C8 | rc=0（可逆） | 其区段未被其他补丁改写 |
| C3 | rc=0（可逆） | 同上 |
| C1 | rc=1（2/2 hunk 失败 + 1 文件整体失败） | `gsw.c` 镜像段被 C2 的 apply_static 插入挤开；`switch_ops.c` 表区被 C2/C4 改写 |
| C2 | rc=1（1 hunk 失败） | `gsw.h` 原型块已被 C4 重排 |
| C4 | rc=1（3 处失败） | `gsw.h`/`switch_ops.c` 的锚点均被后续手工合并改写 |

因此单补丁回退以 §8.2 的「从基线重建」为准。

### 8.5 产物回退

合并前生产件 `$R/en7581_fp/en7581_fp.ko`（H1 修复件 `21435a37f0af8296b45a50d3b1a3ba270e2de464d9621ccef143a0c3b7cae2d0`，1,211,736 B）仍在原位；如需回到旧件直接替换 `/ros/en7581_fp.ko`。

### 8.6 统一 gate 的回退

gate 与 probe 仅存在于 `$S/switch/wp12merge_qemu/` 与 `/home/free/xg-ros/build/wp12merge/`，板级镜像不用；删除这两个目录即可。

---

## 9. 交付物与 SHA256SUMS 自校验

| 文件 | sha256 |
|---|---|
| `$S/switch/patches/wp12merge_all.patch` | `3b9acea1dd337bf56bacdff90aa83ff4bca953eb4bd0aecfcc63b00d1eeecdb6` |
| `$S/switch/wp12merge_qemu/wp12merge_gate.ko` | `c2a42078c6390bab7e25cb66619b386ddae1a8135784ae7e9cf4877f0b3b4bb3` |
| `$S/switch/wp12merge_qemu/wp12merge_probe` | `c3bf0faf46e74281f3715795a3de80925ca4b6953f9bd846abe446ee8c77434e` |
| `$S/switch/wp12merge_qemu/evidence/10_console_gate.log` | 见 `SHA256SUMS.wp12merge` |
| `/home/free/xg-ros/build/wp12merge/initrd-fp-p0-wp12merge.cpio` | `c10b0bd3f1a2c0f19468c10e2466b6baff3a63a12009424d5981ca765002eeb0` |
| `/home/free/xg-ros/build/wp12merge/initrd-fp-p0-wp12merge-prod.cpio` | `43147a391910d0f1bd541c72b71fcc3ed14fb1d165345822492666bf3136e208` |
| `$M/en7581_fp.ko`（生产） | `f1c49db560343b30a8ad4564040f23c5332d6024b898af3ce843bb1861672e89` |
| `$M/en7581_gsw.c` | `4b91122f642d6f4f30792d31eec368805c9154aa7a268728422e60317710ca18` |
| `$M/en7581_gsw.h` | `28adcec20c95db12335a3ee8aa76e2d34a2357c00d712458468be96cef810bbf` |
| `$M/en7581_switch_ops.c` | `476284c85ab7e3e1a88342c597797cf80ff6d183155bf9f2a76c2d478eb9ffc7` |
| `$M/en7581_fp.h` | `8d45b176f251a07ca0fb4133e940d91d96aed219b1255d0f688c88678a4b274b` |
| `$M/en7581_gsw_regs.h` | `d0b3ad720707b386b66e95b7676fe1dd9ac58d4b51d5a19f69a6dcd9a801d7cc` |
| `$M/en7581_main.c` | `3a2c9d66f0880b5c831a7e7699c82ab25c82bf68d17bda7f0907a2f8756caec9`（=基线，未变） |

自校验：

```sh
cd $S/switch && sha256sum -c SHA256SUMS.wp12merge
```

---

## 10. 冻结模块与官方二进制

| 项 | 值 |
|---|---|
| `$R/switch/switch.ko` | `1803b466370e3d70134b4cf26cbedaf5c95a6a6b1bf9483063de8c1c8b028071`（未改） |
| 冻结模块源码 | `switch/`、`packet_hook/`、`phy_helper/`、`xt_misc/` 零改动（本轮只读引用） |
| 官方 RouterOS 二进制 | 零改动（仅 QEMU 中运行；无任何写入） |
| 共享基线 `$R/en7581_fp` | **未修改**（`sha256sum` 与 §1 一致，全轮未写） |
| 板卡 | OFF/未接触；无串口/电源操作 |
| 凭证 | 未落盘 |

---

## 11. 与既有文档的关系

- `wp12c8_c3_impl.md`：C8/C3 的生产补丁与门禁结论照旧；本波把它们与 C1/C2/C4 合到同一构建复核。
- `wp12c1_mirror_impl.md`：46 检查矩阵照旧；本波在合并构建上跑到 **47/47**（多出的一项为 `r0 static setup` 基线断言，因 gate 的 `type->reset` 被置 NULL 而显式补上）。
- `wp12c2_rate_limit_impl.md`：10 检查编码矩阵照旧；本波在合并构建上 **11/11**（多出 `set_bandwidth` 槽断言）。
- `wp12c4_mdb_impl.md`：11 检查矩阵照旧；本波把其 QEMU 脚手架逻辑并入统一 gate（G0–G9 全部保留）。
- `wp12z2_h1_fix_qemu.md`：`block_music_win` 规则与基线哈希链照旧；本波基线即 H1 修复后的共享树。
- `wp12v_switch_backend_impl.md`：`fdb_get` 槽与厂商一致性回归照旧，本波作为交叉回归复核通过。

---

## 12. 遗留 / 未做

1. **板上验证**：全部五组能力的硅片行为（尤其 C2 的 `0x1040/0x10e0`、C1 的 CFC/PCR、C4 的 ATU/MFC）仍以真机为准；QEMU 只证编码与调用链。
2. **C4 补丁的导出偏离**：已在本轮合并中剥离，但 C4 的原始补丁文件仍含该行；若后续重新单独应用 C4 生产补丁，需重复本轮的剥离动作（或请 C4 作者出新版补丁）。
3. **C8 的 `probe_radius` 板级噪声**：未评估（需上板）。
4. **`block_music_win=0` 证伪实验**：未做（需上板，且风险为已知硬挂）。
5. **合并树上单补丁 `-R`**：C1/C2/C4 不可逆（§8.4 已记录），回退走「从基线重建」。
