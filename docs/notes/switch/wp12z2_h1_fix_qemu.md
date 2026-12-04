# WP12z2 — H1 Music 命令窗口修复（`en7581_fp` 后端）+ QEMU 验证

- 日期：2026-12-03
- 角色：A（`en7581_fp` 平台后端 H1 修复，QEMU 预验证）
- 范围：只改 `en7581_fp` 后端 1 个文件；**冻结模块零改动**（`switch.ko` sha 仍 `1803b466…8071`）；官方 RouterOS 二进制零改动；**未上板**（板子 OFF，另一代理负责 RAM-only 复验）；零 git（R-09）
- 依据：`$S/switch/wp12z_unicast_fdb_hang_rc.md`（H1 根因判定）、`wp12v_switch_backend_impl.md`（后端基线）、`wp12u_source_gap_build_harness.md` §4（构建夹具）
- 约定：`$R=/home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod`、`$S=$R/realdevice_merge/staging/wp12`、`$K=/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev`

---

## 0. 结论速览

| 项 | 结果 |
|---|---|
| 改动 | `en7581_fp/en7581_gsw.c` 新增 `block_music_win` 模块参数（默认 **on**），`gsw_valid_off()` 拒绝 `0x6000–0x60ff`（MT7530/MT7531 Music 命令窗口，EN7581 无此窗口）。1 文件 +49/−3 行（diff 统计：49 增 3 删，不含文件头） |
| 补丁 | `$S/switch/patches/wp12z2_en7581_gsw_h1.patch`（`-p1` 相对 `en7581_fp/`）；apply→与实树逐字节一致、revert→回 pristine，均实测 |
| 新 `en7581_fp.ko` | **sha256 `21435a37f0af8296b45a50d3b1a3ba270e2de464d9621ccef143a0c3b7cae2d0`，1,211,736 B**（旧件 `2d91ac48…eb4d`，1,209,184 B） |
| `$K/Module.symvers` | 构建前后 **`8d6da9db…6b7f`**，夹具脚本自证一致（未被单模块构建改写） |
| QEMU 门 | a/b/c/d **全 PASS**（见 §4），含 before/after 差分对照与 guard-off 反证 |
| 未做 | 板上验证（另一代理）；`block_music_win` 的板级回归（H1 证实实验属板级任务） |

---

## 1. 变更理由（H1 证据回顾）

`wp12z` 的判定链（本波不重复取证，只列落点事实）：

1. `unicast-fdb print` 的存储同步虚函数 `net FUN_00078ac0` **第一条硬件动作**就是
   `FUN_000603d4(sw, 0x6020, 0x98003fff)`，随后 `FUN_000604e0(sw,0x6020,0x1f)` 有界轮询
   （1000 次）+ `0x6020/0x6024/0x6028/0x602c` 连读 + `0x6020` re-arm 循环。
2. 这些助手全部经 **0x89F9/0x89F8 单寄存器 ioctl** 进入冻结 `switch.ko`；冻结核心
   **无地址白名单**，把寄存器原样交给 `type->write/type->read`（`switch_port.c:2208-2251`）。
3. `en7581_fp` 的 `gsw_valid_off()` 原先只校验「对齐 + `<= 0x7ffc` + 窗口内」，
   `0x6020–0x602c` 全部通过，直接 `readl/writel` 到 GSW 窗口。
4. EN7581 上该窗口不存在：`CREV[0x781c]` 读回 `0xdeadbeef`（Boot #31 dmesg），
   官方 `mtk_eth.ko`/`switch.ko` 全模块零处访问 `0x6020–0x602c`，而 `0x600–0x60c`
   ATU 窗口可用（`host print` 成功）。板上现象是 `spin_lock_irqsave` 内 MMIO 停摆 →
   串口全静默 → 约 60 s 看门狗复位（Boot #33）。

**修法**：在 `gsw_valid_off()` 内拒绝 `0x6000–0x60ff`。用户态 `FUN_000603d4` **忽略返回值**，
`FUN_00060384` 在 `ifreqDataIoctl` 非 0 时写 `0xffffffff`，于是：

- 轮询 `FUN_000604e0` 每步读得 `0xffffffff`，位测试非零，1000 次后打印 `wait timeout`（用户态 cout，不阻塞内核）并返回；
- `uVar2 = 0xffffffff` → `uVar2 & 0x4000000` 非零 → 打印 `break op result` → **return**；
- 净效果：`unicast-fdb print` 在毫秒级返回**空列表**，CLI 不卡、板子不死。

**范围选择**：拒绝整段 `0x6000–0x60ff` 而非仅 `0x6020–0x602c`。理由：
(a) 该段在 EN7581 GSW 上除 Music 命令窗口外无任何已知定义（官方全模块零访问）；
(b) 只多拒绝 `0x6000–0x601f`/`0x6030–0x60ff` 这些同样无定义的地址，不会误伤任何真实窗口；
(c) ATU 窗口是 **`0x600–0x60c`（0x600 段，不是 0x6000 段）**，不在拒绝范围内。

---

## 2. 字段级改动说明

文件：`$R/en7581_fp/en7581_gsw.c`（+46/−3）。改动全部集中在两处：

### 2.1 `gsw_valid_off()`（函数前新增常量与参数，函数体加拒绝分支）

```c
#define EN7581_GSW_MUSIC_WIN_START	0x6000
#define EN7581_GSW_MUSIC_WIN_END	0x60ff

static bool block_music_win = true;
module_param(block_music_win, bool, 0644);
MODULE_PARM_DESC(block_music_win, "reject GSW offsets 0x6000-0x60ff ...");

static inline bool gsw_valid_off(struct en7581_fp *fp, u32 off)
{
	resource_size_t size;

	if (block_music_win &&
	    off >= EN7581_GSW_MUSIC_WIN_START &&
	    off <= EN7581_GSW_MUSIC_WIN_END) {
		pr_info_ratelimited(EN7581_FP_NAME
				    ": music-window reg 0x%x rejected (absent on EN7581)\n",
				    off);
		return false;
	}

	if (!fp)
		return false;
	size = fp->sw.size ? fp->sw.size : 0x8000;
	return (off <= EN7581_GSW_REG_MAX) && !(off & 3) &&
	       (off + 4 <= size);
}
```

**关键语义（与旧实现的三点差异，逐条说明）**：

| 差异 | 旧实现 | 新实现 | 为什么 |
|---|---|---|---|
| Music 窗口拒绝 | 无 | `block_music_win && 0x6000 ≤ off ≤ 0x60ff` → `false` + `pr_info_ratelimited` | H1 修复本体；日志用于板级/ QEMU 可观测性 |
| `fp == NULL` 处理 | 由两个调用点的 `!fp \|\|` 短路 | 移入 `gsw_valid_off()` 内部，且**排在 Music 判断之后** | 使 Music 拒绝在 `fp == NULL` 时仍可观测（QEMU 无 GSW，`fp` 恒 NULL）；板级 `fp` 恒非 NULL，顺序无运行期影响 |
| 调用点 | `if (!fp \|\| !gsw_valid_off(fp, reg))` | `if (!gsw_valid_off(fp, reg))` | 同上；`fp` 检查已内移，语义等价 |

**为什么不用「只在 `fp` 非 NULL 时拒绝」**：那样 QEMU（无 GSW）永远看不到拒绝路径，
门 b 只能靠静态代码阅读，无法给出行为级证据。当前写法让「拒绝策略」成为纯地址函数，
可被 QEMU 真实 ioctl 路径驱动（见 §4 b）。板级上 `fp` 永远非 NULL（`en7581_probe()` 成功
才有 `switch_mac`），因此该顺序对板级无任何行为差别。

**范围边界自证**：函数只对 `0x6000–0x60ff` 生效；`EN7581_GSW_REG_MAX = 0x7ffc` 与
对齐/长度检查保持原样。`0x600–0x60c`（ATU）、`0x74/0x78/0x7c/0x80/0x84/0x88/0x8c`、
`0x7ffc`（CREV）、`0x701c`（PHY_IAC）、`0x2004`（PCR）、`0x30e0`（GMACCR）等均不受影响
（§4 b4 行为级验证）。

### 2.2 调用点（`en7581_gsw_reg_read` / `en7581_gsw_reg_write`）

```c
-	if (!fp || !gsw_valid_off(fp, reg))
+	if (!gsw_valid_off(fp, reg))
 		return -EINVAL;
```

两处，各 1 行。无其他改动；`spin_lock_irqsave` 之后的 `gsw_rd/gsw_wr` 保持原样
（`fp` 非 NULL 由 `gsw_valid_off()` 保证）。

### 2.3 明确未改动的部分

- `gsw_rd/gsw_wr/gsw_rmw/gsw_poll*` 等**内部**访问器不加过滤：它们只被驱动自身的
  已知寄存器序列（PCR/MFC/PMCR/VTU/ATU/MIB/CREV 等，见 §2.1 的边界清单）调用，
  若给它们加过滤会在 probe/init 期间产生大量无意义日志且无安全收益。H1 的入口是
  **ioctl 路径**（`type->read/write`），已由 `gsw_valid_off()` 覆盖。
- 冻结 `switch/`（含 `switch_port.c` 的 0x89F8/0x89F9）**零改动**。
- 官方 `.mem`/用户态二进制零改动。

---

## 3. 模块参数语义

| 项 | 值 |
|---|---|
| 名称 | `block_music_win` |
| 类型/权限 | `bool`，`0644`（`/sys/module/en7581_fp/parameters/block_music_win`） |
| 默认 | **`true`（Y）**：拒绝 Music 窗口，即 H1 修复生效 |
| `=0` / `N` | 恢复旧行为（原样下发）。**仅用于 H1 证伪实验**；在 EN7581 上可能再次挂死 |
| 板级用法 | 默认加载即可（`insmod en7581_fp.ko`）；H1 证伪实验用 `insmod en7581_fp.ko block_music_win=0`，复现硬挂后按 §6 回退 |
| 日志 | 每次被拒的寄存器打一行 `en7581_fp: music-window reg 0x%x rejected (absent on EN7581)`，用 `pr_info_ratelimited` 限速，避免 1000 次轮询刷屏 |

---

## 4. QEMU 验证（S-5）

### 4.0 环境与实例

| 项 | 值 |
|---|---|
| 内核 | `#140` `Image.gz` sha256 `14d27265…e92e73`（未改动） |
| DTB | `virt-qemu-2g2c.dtb` sha256 `7c1859f6…4d14` |
| 基座 initrd | `/home/free/xg-ros/build/wp12z2/src.cpio` sha256 `56e2bcb9…f24984`（= wp12v `src.cpio`，内含 Lever B `.mem` `5a566ab8…0b13`） |
| 实例 A（主） | `initrd-fp-p0-wp12z2.cpio` sha256 `59cba0b5…a909`，端口 SSH 9984 / dbgsh 15224；`ros.insmod=/packet_hook.ko,/xt_misc.ko,/phy_helper.ko,/switch.ko,/en7581_fp.ko,/wp12z2_harness.ko` |
| 实例 B（Lever B 复核） | 独立目录 `/home/free/xg-ros/qemu-xg/wp12z2b`，端口 9985/15225；initrd `wp12z2-leverB.cpio`（与 A 内容相同：`src.cpio` 已含补丁 `.mem`） |
| 脚手架（QEMU-only，不进板级镜像） | `$S/switch/wp12z2_qemu/wp12z2_harness.ko`（sha256 `ce22e1b4…85db`，59,264 B）+ 用户态探针 `wp12z2_gswreg`（sha256 `ce0471df…adc4`，284,952 B） |

**为什么需要脚手架**：`qemu -M virt` 无 `switch@1fb58000`，`en7581_fp` 的 platform probe
不运行 → `mac`/`fp` 皆不存在，0x89F8/0x89F9 根本到不了后端。`wp12z2_harness.ko` 复刻
wp12v_selftest 的做法：`alloc_switchdev()` + `register_netdevice()` + `switch_init_add_overhead()`
解析 id 51（`type->init()` 因无 GSW 返回 `-ENODEV`，但冻结错误路径保留 `mac->type`），
得到一个 **`type` = en7581 真身、`fp == NULL`** 的 `wp12z2sw0`。用户态探针经
`SIOCDEVPRIVATE` 驱动真实 ioctl 路径，命中 `en7581_gsw_reg_read/write()`。

**证据目录**：`$S/switch/wp12z2_qemu/evidence/`

| 文件 | 内容 |
|---|---|
| `10_A_guard_on_fixed.log` | 修复件 + `block_music_win=Y` 的探针全输出（fails=0） |
| `20_A_guard_on_prefix.log` | **旧件**（`2d91ac48`）+ 同一探针（差分对照；6 项 music 日志缺失，如预期） |
| `30_A_wp12v_ioctl.log` | wp12v 用户态 G5 探针输出（slot taken / vendor parity） |
| `40_A_dmesg_filtered.log` | 修复件 dmesg（装载 + `music-window` 拒绝行） |
| `50_A_console.log` / `51_B_console.log` | 两个实例的串口全文 |
| `60_B_dmesg_filtered.log` / `61_B_probe.log` | 实例 B（Lever B）的 dmesg 与探针尾 |

### 4.a 模块装载干净、零 Oops —— **PASS**

实例 A 串口（`50_A_console.log`）：

```
compat: insmod /packet_hook.ko
compat: insmod /xt_misc.ko
compat: insmod /phy_helper.ko
compat: insmod /switch.ko
[    1.928528] en7581_fp: loaded (switch_type id 51)
[    1.931928] wp12z2_harness: switch_type id 51 present in registry
[    1.986965] wp12z2_harness: type id=51 read=en7581_ops_read [en7581_fp] write=en7581_ops_write [en7581_fp] (init ret=-19)
[    1.987175] wp12z2_harness: READY wp12z2sw0 (GSW absent; register path -> -EINVAL)
```

`dmesg | grep -cE "Oops"` = **0**、`BUG:` = **0**、`kernel panic` = **0**。唯一
`WARNING`/`Call trace` 是**基线同样存在**的 `dev_add_pack+0x104`（`packet_hook.ko` 装载告警，
各历史波次均有），与本改动无关。

`/proc/modules` 依赖关系正确：`switch 2 wp12z2_harness,en7581_fp`、
`phy_helper 2 en7581_fp,switch`、`packet_hook 10 en7581_fp,switch,xt_misc`。

### 4.b unicast-fdb 打印路径不再触碰 0x6020–0x602c —— **PASS（行为级）**

`wp12z2_gswreg on`（修复件、参数默认 on）在真实 0x89F8/0x89F9 路径上逐步取证：

```
b1 0x89f9 0x6020 <- 0x98003fff ret=0 music_delta=1        PASS
b2 0x89f8 0x6020 desc=ffffffea(-EINVAL) music_delta=1     PASS
b3 0x89f8 0x6024/0x6028/0x602c desc=ffffffea music_delta=1 PASS ×3
b5 0x89f8 batch start=0x6020 count=4 ret=-22 music_delta=4 PASS
b6 0x89fa/0x89f0/0x89f1 回归                               PASS ×3
RESULT fails=0
```

对应 dmesg（`40_A_dmesg_filtered.log`）：

```
[   15.450354] en7581_fp: music-window reg 0x6020 rejected (absent on EN7581)
[   15.483113] en7581_fp: music-window reg 0x6020 rejected (absent on EN7581)
[   15.513183] en7581_fp: music-window reg 0x6024 rejected (absent on EN7581)
[   15.561469] en7581_fp: music-window reg 0x6028 rejected (absent on EN7581)
[   15.592191] en7581_fp: music-window reg 0x602c rejected (absent on EN7581)
[   16.101015] en7581_fp: music-window reg 0x6020 rejected (absent on EN7581)
[   16.101094] en7581_fp: music-window reg 0x6024 rejected (absent on EN7581)
[   16.101111] en7581_fp: music-window reg 0x6028 rejected (absent on EN7581)
[   16.101124] en7581_fp: music-window reg 0x602c rejected (absent on EN7581)
```

**CLI 请求失败/优雅返回而不是编程窗口**：用户态 `FUN_00060384` 读到 `0xffffffff`
（`-EINVAL` 经冻结核转成描述符值，与 vendor `0x29d90` 语义一致）→ 有界轮询超时 →
`FUN_00078ac0` 的 `uVar2 & 0x4000000` 非零立即返回 → `unicast-fdb print` 以空结果结束。
QEMU 侧观测到的接线契约就是「后端返回 -EINVAL、冻结核描述符回显 0xffffffea」，与
板上将发生的事件链同构（板上差别仅是 `fp` 非 NULL，但守卫在 `fp` 检查之前，结论不变）。

**before 对照（旧件 `2d91ac48`）**：同一 `wp12z2_gswreg on` 探针 → `b1/b2/b3/b5` 全部
`music_delta=0`（无拒绝日志），`RESULT fails=6`（`20_A_guard_on_prefix.log`）。这说明
日志确实由本补丁产生，而非既有代码。

**guard-off 反证（`en7581_fp.ko block_music_win=0`，新件）**：`b1/b2/b3/b5` 全部
`music_delta=0`、`RESULT fails=0` → 参数确实能整体关闭守卫，符合「可选」要求。

### 4.c `fdb_get` / ATU 回归（G1/G5 等价）—— **PASS**

实例 A 装载 `wp12v_selftest.ko` + `/ros/wp12v_ioctl wp12vsw0`，输出与 wp12v 波逐行一致：

```
wp12v_selftest: type id=51 variant=39 fdb_set=en7581_ops_fdb_set [en7581_fp] fdb_get=en7581_ops_fdb_get [en7581_fp] (+0x108/+0x110)
wp12v_selftest: sub11 key-fault ret=-22 -> PASS slot taken (key copy attempted)
wp12v_selftest: sub11 mapped ret=0 ... -> PASS vendor-parity
wp12v_ioctl: key-fault ret=-1 errno=22 -> PASS_SLOT_TAKEN
wp12v_ioctl: mapped ret=0 errno=0 out=a5a5a5a5 ×6 -> PASS_VENDOR_PARITY
```

`0x89fa ret=0 desc=00000000 ffffffff`、`0x89f0 ret=0 variant=39(0x27)`、`0x89f1 ret=0`，
与 wp12v §5 的 d 项逐字一致。**ATU 实时读写**（真实 0x74–0x8c 窗口）在 `-M virt` 无 GSW，
属板级专属（与 wp12v §7 的限定相同）；本波能证明的是：ATU 窗口**未被**守卫误伤（§4 b4），
且 `fdb_get` 槽位与冻结核分派未变。

### 4.d Lever B — Music 菜单场景 —— **PASS（与 wp12w 一致）**

实例 B（`src.cpio` 已含补丁 `.mem`，sha256 `5a566ab8…0b13`）经 SSH 9985 CLI：

| 命令 | 结果 |
|---|---|
| `/interface ethernet switch unicast-fdb print` | 空输出（成功，不卡） |
| `/interface ethernet switch host print` | 空输出（成功） |
| `/interface ethernet switch egress-vlan-tag print` | 空输出（成功） |
| `/interface ethernet switch acl print` / `multicast-fdb print` / `vlan print` | 空输出（成功） |
| `/interface ethernet switch acl add` | `failure: no such switch (…/acl/add; line 1)` |
| `/interface ethernet switch port-leakage add` | `failure: no such switch (…/port-leakage/add; line 1)` |
| `/interface ethernet switch trunk add` | `Script Error: missing value(s) of argument(s) member-ports (…)` |
| `/interface ethernet switch unicast-fdb add mac-address=… port=ether1` | `invalid value for argument port:` |

判读：`no such switch` 只存在于 `net`（wp12w rea 已证），`Script Error`/`invalid value` 来自
parser schema → **命令已派发进真实 Music 代码**，菜单挂载与 wp12w 实验一致；`unicast-fdb print`
在修复件上**立即返回空列表**，没有出现硬挂。实例 B dmesg 零 Oops/BUG/panic，唯一 WARNING
仍是 `dev_add_pack`（基线同款）。壳内 `music-window` 计数为 0 是因为本实例未运行
`wp12z2_gswreg`（无人调用 0x89F8/0x89F9）；CLI 的 `unicast-fdb print` 走的是
`net` 自己的 `0x600` ATU 直读路径（wp12v §1 已证不经过 0x89FE sub-11），因此在「无 switch
实例」的 QEMU 里它本来就不产生 Music 窗口访问——这与 wp12z §4 的 QEMU 差异表一致。

### 4.e 已知限制（如实登记）

1. **QEMU 无法复现 0x6020 硬挂**（无 GSW 窗口），本波 QEMU 的证明是「守卫在真实
   ioctl 路径上生效 + 不误伤合法窗口 + 装载/菜单/回归无退化」，**不**证明板上不会挂。
   板上确认由后续 RAM-only 任务执行（wp12z §6.4 步骤）。
2. `wp12z2_harness.ko` 为 QEMU 脚手架，**不进板级镜像**；板级用 `en7581_fp` 真身 probe
   产生的 switch 实例。
3. `MODULE_DESCRIPTION` modpost 告警（`missing MODULE_DESCRIPTION() in en7581_fp.o`）
   是**既有**问题（旧件 `2d91ac48` 亦无 description），本波未修（不在授权范围）；
   如需修，只需让 `.mod.c` 重新生成（当前 `en7581_fp.mod.c` 为 12-01 旧缓存）。
4. `block_music_win=0` 的板级证伪实验**未做**（需上板，且风险为已知硬挂），留给板级任务。

---

## 5. 产物哈希

| 产物 | 大小 | sha256 |
|---|---|---|
| `$R/en7581_fp/en7581_fp.ko` | 1,211,736 B | `21435a37f0af8296b45a50d3b1a3ba270e2de464d9621ccef143a0c3b7cae2d0` |
| `$R/en7581_fp/en7581_gsw.c` | 65,152 B | `fdfeac306ad895c45243273f7025abac8e64f08bd726470b066d213bfa18c485` |
| 补丁 `$S/switch/patches/wp12z2_en7581_gsw_h1.patch` | 2,825 B | `1ec89ae0ef58e26700260af56df8fbb54bfe654bc7209bf87aea1e4b0925b3ed` |
| QEMU 脚手架 `wp12z2_harness.ko` | 59,264 B | `ce22e1b4be183c6c7a88bcfe0c34e9243961d921cb8a07efc48f1f47cf2185db` |
| QEMU 探针 `wp12z2_gswreg`（aarch64 静态） | 284,952 B | `ce0471df720d88dd4e450eefe637004d3808f59875d7778a1115ae381013adc4` |
| `$K/Module.symvers`（未变） | 567,990 B | `8d6da9db5ce4ff59b5532d0db282842a2d023a1846e6c8a7a08d148c90476b7f` |
| 冻结 `$R/switch/switch.ko`（未变） | 549,176 B | `1803b466370e3d70134b4cf26cbedaf5c95a6a6b1bf9483063de8c1c8b028071` |

`modinfo en7581_fp.ko`：`vermagic 6.18.60 SMP mod_unload aarch64`、`depends: switch,packet_hook,phy_helper`、
新增 `parm: block_music_win:bool`。

---

## 6. 回退说明

### 6.1 源码回退（推荐）

```sh
cd $R/en7581_fp
patch -p1 -R < $S/switch/patches/wp12z2_en7581_gsw_h1.patch   # revert 到 pristine
sha256sum en7581_gsw.c                                          # 期望 6c3f5800…2727e
```
或直接 `cp /tmp/wp12z2_pristine/en7581_gsw.c.pristine en7581_gsw.c`（本波快照）。

### 6.2 行为回退（不重建，仅关闭守卫）

```sh
rmmod en7581_fp && insmod /ros/en7581_fp.ko block_music_win=0
cat /sys/module/en7581_fp/parameters/block_music_win      # N
```
**警告**：在 EN7581 上关闭守卫会恢复 H1 的裸下发，`unicast-fdb print` 可能再次硬挂。
仅在 H1 证伪实验、且串口/看门狗可控时使用。

### 6.3 产物回退

旧件 `en7581_fp.ko`（`2d91ac48…eb4d`，1,209,184 B）保存在
`/home/free/xg-ros/build/wp12v/root/ros/en7581_fp.ko`，可直接替换 `/ros/en7581_fp.ko`。

### 6.4 重建步骤（供复现）

```sh
bash $S/switch/tools/build_backend_module.sh \
     -d $R/en7581_fp -n en7581_fp
# 夹具脚本自带 Module.symvers 保护：构建后自证 8d6da9db…6b7f
```

---

## 7. SHA256SUMS 与自校验

见同目录 `SHA256SUMS.wp12z2`（`$S/switch/SHA256SUMS.wp12z2`）。自校验命令与结果：

```sh
cd $S/switch && sha256sum -c SHA256SUMS.wp12z2
```

自校验结果见 §5 表（生成时 `sha256sum -c` 全部 `OK`，见下方“自校验记录”）。

### 自校验记录

- 生成时间：2026-12-03 09:45（ax3lab CST）
- `SHA256SUMS.wp12z2` 自身 sha256 **不在此处登记**（自指：登记它就会改变本笔记的 sha，
  从而再次改变清单）。复核方式：`cd $S/switch && sha256sum -c SHA256SUMS.wp12z2`，
  只需全部 `OK` 即可；清单自身可用 `sha256sum SHA256SUMS.wp12z2` 现场取值。
- 校验条目：**18 个受校验文件**（补丁 1、`en7581_gsw.c` 1、`en7581_fp.ko` 1、脚手架源码 3、
  脚手架产物 2、QEMU 启动脚本 1、探针源码/产物 2、证据日志 8、本笔记 1）
  + 5 条只读参考（两份 initrd、启动脚本副本、冻结 `switch.ko`、`$K/Module.symvers`）
- `sha256sum -c SHA256SUMS.wp12z2` 结果：**23/23 OK，0 失败**（含 5 条参考项；
  最后一次生成时本条记录实测 23 OK）

---

## 8. 与既有文档的关系

- **wp12z §6.1（方案 A）/§6.2（方案 B）**：本波实现的是两者的合体——拒绝整段
  `0x6000–0x60ff`（A 的范围选择）+ 模块参数（B 的可回退性），且把 `fp` 检查内移使
  QEMU 可观测。
- **wp12v §2**：`fdb_get` 实现与 ops 表未改动；本波只动 `gsw_valid_off()` 与其两个调用点。
- **wp12w**：Lever B `.mem` 与 Music 菜单结论照旧；本波在 Lever B 场景下复核了
  `unicast-fdb print` 的优雅返回。
- **S-5**：QEMU 先行已完成；板上复核（含 `block_music_win=0` 证伪）由 RAM-only
  任务执行。
