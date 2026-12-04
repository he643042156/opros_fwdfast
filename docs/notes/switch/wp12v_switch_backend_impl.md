# wp12v 交换机后端实现报告（S-7 第 2–3 步）

- 日期：2026-12-03
- 角色：S3（交换机后端实现）
- 范围：`en7581_fp` 交换后端 +0x110 `fdb_get` 实现、构建、QEMU 验证；Step 0 冲突裁决；+0x58 `set_isolation` 证据裁决
- 结论先行：**+0x110 `fdb_get` 已实现、构建稳定、QEMU 四项全 PASS**；**`set_isolation` 判决为「dead slot，不实现」**（证据见 §4）；**ACL/QoS/shaper/trunk/policer/l3hw 判决为「Infeasible-本轮」**（§5）；**+0x1a0/+0x1a8 判定为「冻结核永不调度，新后端填了也不可达」**（§0）

路径约定：

| 符号 | 路径 |
|---|---|
| `$S` | `/home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod/realdevice_merge/staging/wp12` |
| `R` | `/home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod` |
| `$K` | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev` |
| `$V` | `$R/../rootfs/lib/modules/5.6.3/drivers/net/switch.ko`（官方 RouterOS 7.26beta7 vendor 二进制） |

---

## §0 Step 0（强制）：S1 vs S2 关于 +0x1a0/+0x1a8 的冲突裁决

### 0.1 事实（file:line）

**（a）冻结树中这两个槽只有声明与 ABI 断言，没有任何调用点：**

- `$R/switch/switch.h:381-382`：
  ```c
  void (*reserved_1a0)(void);			/* +0x1a0 */
  void (*reserved_1a8)(void);			/* +0x1a8 */
  ```
- `$R/switch/switch_abi_check.c:80-81`：
  ```c
  static_assert(offsetof(struct switch_type, reserved_1a0) == 0x1a0);
  static_assert(offsetof(struct switch_type, reserved_1a8) == 0x1a8);
  ```
- `$R/switch/switch_nl.c:161-241`（`sw_handle_msg()` 完整函数体）**零处** `type->` 解引用，更无 `reserved_1a0/reserved_1a8` 调用。函数内仅两条路径：`SW_OBJ_SWITCH/SW_OBJ_PORT` 的 GET/SET 走 `sw_reply_echo()` 原样回显；其余全部对象类（含 FDB）走 `sw_need_backend()`，而该函数（`switch_nl.c:153-156`）是无条件 `return -EOPNOTSUPP;`。
- 全树 grep：`switch_nl.c` 内不存在 `1a0/1a8/416/424` 任一符号。

**（b）官方 vendor `switch.ko`（`$V`）的 `switch_netlink_rx` 0x4670 确实调用这两个槽：**

- op 4（PORT）分支：`0x4808: f940d422 ldr x2, [x1, #424]`（= +0x1a8）→ `0x480c cbz` NULL 检查 → `0x4814 blr x2`。
- 通用 op 分支：`0x482c: f940d002 ldr x2, [x0, #416]`（= +0x1a0）→ `0x4830 cbz` → `0x4844 blr x2`。
- 上述反汇编与 S2 证据 `$S/switch/rea_evidence_s2/01_netlink31_dispatch.txt` §C/§D（行 116-143）逐字一致。

### 0.2 判定

**一个「新增后端」即使把 +0x1a0/+0x1a8 两槽都填上，在不改 S-1 冻结面的前提下也永远不会被调度到。** 理由：

1. 调度方是 `switch_nl.c` 的 `sw_handle_msg()`；它对 FDB 等需触硅的类直接 `-EOPNOTSUPP`，从不解引用 `mac->type` 的这两个槽。
2. vendor 的调用点存在于 vendor 自己的 `switch_netlink_rx`，而该函数在移植版中被改写为上述 `sw_handle_msg()`（冻结件）；二者不是同一实现。
3. 因此填充 +0x1a0/+0x1a8 = 死代码。若要接通，唯一合规路径是 S-1 豁免：在 `switch_nl.c` 补 +0x1a0/+0x1a8 分派。**本轮不做**（不在 S3 授权范围，且 §5 已证明 Music 家族在 variant 39 上从用户态就不可达）。

### 0.3 与 S1/S2 陈述的对齐

| 来源 | 陈述 | 本报告裁决 |
|---|---|---|
| S1（`$S/switch/wp12s_switch_contract_inventory.md:230-231, 324-325`） | 「厂商核心会调，但冻结 `switch_nl.c` 的 `sw_handle_msg()` 从不调用；改它 = 冻结违例」 | **正确，采纳**。本报告 §0.1(a) 给出 file:line 实证。 |
| S2（`rea_evidence_s2/01_netlink31_dispatch.txt` §C/§D） | 列出 vendor `+0x1a8`@0x4808 / `+0x1a0`@0x482c 调度 | **正确，采纳**，但需明确：这是 **vendor 二进制** 的事实，不是移植后冻结件的事实。 |
| 冲突点 | 「S1 说冻结核不调 / S2 给出调用点」表面矛盾 | **不矛盾**：S2 描述 vendor 原件，S1 描述移植冻结件。两者同时成立，结论即 §0.2。 |

---

## §1 S1 前提修正：0x89FE sub-11 在 variant 39 上并非「net 必经之路」

S1 文档（`wp12s_switch_contract_inventory.md:34, 232`）称「`net` 会调用 0x89FE sub 11（FDB 查询）」并据此把 +0x110 列为「最紧迫真实缺口」。**该前提对本板（variant 39）不成立于「必经」语义**，实现时已按修正后的事实设计：

1. **sub-11 的唯一 net 调用点带 Marvell 谓词门。** `net` 的 FDB 转储函数 `FUN_0006a430`（`/home/free/xg-040g-md/fwdfast_rea/work/pseudocode_user/nova__bin__net/functions/0x6a430.c`）里，0x89FE 调用（行 290）位于**嵌套分支内层**：
   - 行 76 `if ((iVar9 - 4U < 2) || ((iVar9 - 6U & 0xfffffffd) == 0))` → 真：走**寄存器直读**窗口（0x54/0x58/0x50 等），**无** 0x89FE 调用；
   - 否则 → 行 110 `FUN_00067f44(iVar9)`（S27 谓词，variant ∈ {7,10,14,0x2c}）→ 真：S27 寄存器路径，**无** 0x89FE；
   - 再否则 → 行 155 `iVar9 == 0xf`（Realtek）→ 真：Realtek 寄存器路径，**无** 0x89FE；
   - 再否则 → 行 206 `iVar9 == 0x29 || iVar9 == 0x16`（PPE）→ 真：PPE 寄存器路径，**无** 0x89FE；
   - 再否则 → 行 266 `FUN_000682dc(iVar9)`（**Marvell 谓词**，`0x682dc.c`：`param_1 == 0x1e || 0x23 || 0x21 || 0x1c`）→ **只有此处为真才进入含 0x89FE 的内层块**（行 267 `if (iVar9 != 0)`）；
   - 最后的 `else`（行 333-）是 Mediatek/ATU 分支：`0x60c` 轮询 + `0x600/0x604/0x608` 直读，**同样无** 0x89FE。
2. **variant 39（0x27）不在 Marvell 谓词集合内**，因此本板 net 的 FDB 转储走的是 Mediatek ATU 寄存器直读路径（0x600-0x60c），**不经过** 0x89FE sub 11。
3. 其余三个 0x89FE 调用点是 sub 10 / sub 1 / sub 1（S1 §2.3 表，已复核），与 sub 11 无关。

**修正后的结论：** +0x110 `fdb_get` 在官方 net 于本板上**不是必经路径**，但它是 0x89FE sub-11 协议面的完整闭合，且是唯一能在板级用普通 ioctl 观测 ATU 的入口（net 自用的 ATU 直读路径不可被外部借用）。实现成本低、不触碰冻结件，故仍按原优先级 (1) 实施；文档口径从「补必经缺口」改为「闭合 0x89FE sub-11 协议面 + 提供板级 ATU 观测入口」。

---

## §2 实现内容

### 2.1 改动清单（全部在 `en7581_fp`，冻结 `switch/` 零改动）

| 文件 | 改动 | 说明 |
|---|---|---|
| `R/en7581_fp/en7581_gsw.c` | 新增 `en7581_gsw_fdb_get()`（行 1649-1775，含 45 行契约注释） | 复用现有 GSW 寄存器助手 `gsw_fdb_cmd/gsw_fdb_write/gsw_fdb_read/gsw_fp_for_mac`，全程持 `fp->gsw_lock`（`spin_lock_irqsave`），只用 0x74-0x8c ATU 窗口 |
| `R/en7581_fp/en7581_gsw.h` | 新增原型（行 260） | `int en7581_gsw_fdb_get(struct switch_mac *mac, const u8 *key, void *out);` |
| `R/en7581_fp/en7581_switch_ops.c` | 新增 `en7581_ops_fdb_get()` 包装（行 109-113）；ops 表 `.fdb_get = en7581_ops_fdb_get`（行 259）；更新文件头注释 | slot 现填 24 个（原 23 + fdb_get） |

补丁文件：`$S/switch/patches/wp12v_en7581_gsw.c.patch`、`wp12v_en7581_gsw.h.patch`、`wp12v_en7581_switch_ops.c.patch`（`-p1` 相对 `en7581_fp/` 目录；与 pristine 对比生成；apply→与实树逐字节一致、revert→回到 pristine，均已实测，见 §6）。

### 2.2 线协议（vendor 校验）

vendor `switch_ioctl`（`$V` 0x6ba0，冻结等价实现 `$R/switch/switch_port.c:2061-2280`）sub-11 段（`switch_port.c:2171-2187`，逐字）：

```c
case 11: {	/* FDB lookup */
	u8 key[9];
	u32 out[6];

	if (!type->fdb_get)
		break;
	if (copy_from_user(key, udata + 8, sizeof(key)))
		return -EINVAL;
	mutex_lock(&mac->fdb_mutex);
	ret = type->fdb_get(mac, key, out);
	mutex_unlock(&mac->fdb_mutex);
	if (ret)
		break;
	if (copy_to_user(udata + 0x20, out, sizeof(out)))
		return -EINVAL;
	break;
}
```

- **输入**：`ifr.ifr_data` 指向 8 字节描述符 `{u32 sub=11, u32 arg}`；9 字节 key 在 `udata+8`。
- **key 布局**（vendor `mv88e6xxx_fdb_get` 0x103584 校验）：`key[0]` 标志（0 = vid+MAC 精确匹配；非 0 = 仅 MAC、任意 vid）；`key[1..2]` vid 小端；`key[3..8]` MAC。
- **输出**：`udata+0x20` 处 0x18 字节 = 6 个 u16 字（见 2.3）。
- **关键语义**：`fdb_get` 返回非 0 时冻结核 `break` → **描述符原样回显、`switch_ioctl` 返回 0**。即「返回 0」不能区分「查到」与「后端报错/槽为 NULL」；必须看 `udata+0x20` 是否被写。这与 vendor 行为一致（vendor 亦忽略 fdb_get 返回值）。

### 2.3 输出 6 字布局（`en7581_gsw_fdb_get` 填充）

| 字 | 内容 | 来源 |
|---|---|---|
| `[0]` | 端口号 = ATU port_mask 的最低位；port_mask 为 0 时 0xff | `__ffs(fdb.port_mask)` |
| `[1]` | vid（网络序） | `htons(fdb.vid)` |
| `[2..3]` | MAC 前 4 字节（网络序两字） | `fdb.mac[0..3]` |
| `res32[2]`（即字 4..5） | 静态/动态：静态 ATU 条目 = 1，动态 = 0 | `fdb.noarp ? 1 : 0`（作为 u32 一次写） |
| `[6]` | 条目有效标志字 0x100 | vendor 约定常量 |
| `[7]` | ATU 位置：精确 vid 探测 = ATC 哈希桶号 `(atc>>16)&0xfff`；any-vid 命中 = ATU 遍历序号 | 见注释「vendor 此处放芯片扫描索引，ATU 探测无该游标」 |
| `[8..9]` | vid+MAC 字回显（`memcpy(&res[8], &res[1], 4)`） | vendor 逐字对应 `*(u32 *)(param_3 + 8) = *(u32 *)(param_3 + 1);` |
| `[10]` | MAC 高 2 字节回显 | `fdb.mac[4..5]` |

### 2.4 两条查询路径

- **精确 vid+MAC**（`key[0]==0`）：按 MT7530 规范做 ATU key 探测——`gsw_fdb_write(fp, vid, 0, key+3, 0, STATIC_EMP)`（写未命中类型，与 ffsw 行为一致：探测不会破坏既有动态条目）→ `gsw_fdb_cmd(FDB_READ)` → `gsw_fdb_read()`。`vid==0` 时按 `fdb_set()` 的桥接默认改 1。`gsw_fdb_cmd()` 把 `ATC_INVALID` 转 `-EINVAL`。
- **任意 vid**（`key[0]!=0`）：`FDB_START` → 循环 `FDB_NEXT` 遍历 ATU（与 `en7581_gsw_port_flush` 同游标惯用法），逐条 `memcmp(cand.mac, key+3, 6)`，命中即取，`ATC_SRCH_END` 终止；无命中返回 `-ENOENT`。

### 2.5 QEMU 环境下 `-EINVAL` 的来源与意义

`qemu -M virt` 无 EN7581 GSW 窗口 → `gsw_fp_for_mac()` 返回 NULL → 函数首行 `if (!fp || !key || !out) return -EINVAL;`。该 `-EINVAL` 被冻结核 `break` 吞掉，最终 ioctl 返回 0、描述符回显、输出区不动 —— 这正是 §2.2 所述 vendor-parity 行为，也是 QEMU 侧「槽已被接管」的确定性证据（若槽为 NULL，冻结核在 `copy_from_user(key,…)` **之前**就 `break`，key 拷贝根本不会发生）。

---

## §3 +0x58 `set_isolation`：证据裁决 = 不实现（dead slot）

### 3.1 冻结核的门控事实

`$R/switch/switch_core.c:401-411`（`switch_port_set_isolation()`，逐字）：

```c
	if (type->set_switched) {
		memcpy(clr, snap, sizeof(clr));
		if (iso)
			set_bit(port->id, clr);
		else
			clear_bit(port->id, clr);
		bitmap_or(set, snap, clr, 128);
		type->set_switched(port, set, clr);
		port->isolation = iso;
		return 0;
	}

	if (type->set_isolation)
		type->set_isolation(port, old, iso);
```

而 en7581 ops 表**已实现** `.set_switched = en7581_ops_set_switched`（`en7581_switch_ops.c:245`，实现 `en7581_gsw.c:1071-1103`，按官方 alder `ppe_ops_set_switched` 0x111980 语义消费 `clear` 位图、重写全端口 PCR 矩阵）。

**⇒ 对 en7581，`type->set_isolation` 分支在 `if (type->set_switched)` 之后，永远不可达。** 填入 +0x58 是死代码，与 +0x1a0/+0x1a8 同理。

### 3.2 用户态侧也确认不需要

- 主设备 0x89FE **sub 10 直接 `return -EINVAL;`**（`switch_port.c:2169-2170`），master 路径根本不给 sub 10 机会。
- 端口设备侧 sub 10 走 `switch_port.c:1875-1885`：先 `copy_from_user(bitmap,…,16)` 到 `port->iso_bitmap`，再 `switch_port_set_isolation(port, port->iso_prev)` —— 同样命中 `set_switched` 早返回，隔离语义已由 `set_switched` 的位图路径完整承载。
- net 侧唯一 sub 10 调用点 `FUN_00066430`（`rea_evidence_s2/06_…txt` L 段）走的是端口设备路径，非 master。

### 3.3 判定

**`+0x58 set_isolation` = 「dead slot，本轮不实现」**，记为 §5 的 Infeasible 清单首项（属「结构上不可达」类，非证据不足类）。若未来官方 net 行为变化要求独立 isolation 语义，正确做法是改 `set_switched` 实现而非填 +0x58。

---

## §4 本轮 Infeasible 清单（逐项 + 证据指针）

| 功能 | 槽/通道 | 判定 | 证据指针 |
|---|---|---|---|
| ACL / QoS 家族（Music 0x40-0x54） | NETLINK-31 +0x1a0/+0x1a8 | **Infeasible-本轮** | ① 冻结 `sw_handle_msg()` 不调度（§0.1(a)）；② variant 39 的 Ops 工厂选 `MediatekSwitchOps` 而非 Music（`wp12s_…md:160-169`，`FUN_000927ec` 判据 `0x67f7c` 含 0x27）；③ net 侧到 Music 菜单的 handler 0x40-0x54 在本板不激活（`wp12e_switch_submenus_rea.md:275`） |
| shaper / trunk / policer / qos-group / port-leakage / vlan-translation | 同上 Music 家族 | **Infeasible-本轮** | 同上一行；`rea_evidence_s2/07_ops_gap_matrix.txt` §F 映射表全部标「platform not applicable for variant 39」 |
| l3hw（L3 硬件卸载） | 无对应槽 | **Infeasible-本轮** | `switch.h` 45 槽 ABI 无 L3 槽位；`wp12s_…md:353` 明列「不要做」 |
| `+0x58 set_isolation` | 0x89FE sub 10 | **Infeasible-本轮（结构不可达）** | §3 全节；`switch_core.c:401-411` |
| `+0x48 set_bandwidth` | 0x89F2/0x89F3 | **本轮不做（非必经）** | net 仅在 Music/S27 Ops vtbl 路径调用（`07_ops_gap_matrix.txt:375`），variant 39 不经过；填了也只是被 ioctl 直接调到（端口路径 `switch_port.c:1901-1908`），不属本轮优先级 |
| `+0x100 mdb_*` / `+0x0d8..0x0f0 bond_*` / `+0x150 dump/dump2` | switchdev/bond/0x89FB | **本轮不做** | 需 bridge2/bond notifier 全链路（S4/S5 域），非 S3 步 2-3 范围 |
| `+0x1a0/+0x1a8` | NETLINK-31 | **Infeasible-本轮（冻结面）** | §0 全节 |

---

## §5 QEMU 验证（PASS/FAIL 表）

环境：`qemu -M virt`（2G2C），内核 `6.18.60 #140`（Image.gz sha `14d27265…e92e73`），官方 RouterOS 7.26beta7 用户态；initrd `initrd-fp-p0-wp12v.cpio` sha `97c168b9…8717f`（基座 `src.cpio` sha `56e2bcb9…f24984`）。**注意**：`-M virt` 无 EN7581 GSW，故 PASS 范围限定为「注册/装载序/零 oops/硬件无关路径无回归」；ATU 实际读写为板级专属（§7）。

| # | 项目 | 结果 | 证据（console.log.hold 行号/摘录） |
|---|---|---|---|
| a | 装载顺序 packet_hook→xt_misc→phy_helper→switch→en7581_fp | **PASS** | L7089/7126/7131/7132/7134：`compat: insmod /packet_hook.ko`→`/xt_misc.ko`→`/phy_helper.ko`→`/switch.ko`→`/en7581_fp.ko`；L7135 `switch: RouterOS NETLINK 31 control plane up`；L7136 `en7581_fp: loaded (switch_type id 51)`；lsmod：`packet_hook 10 (en7581_fp,switch,xt_misc)`、`phy_helper 2`、`switch 2 (wp12v_selftest,en7581_fp)` |
| b | 0 oops / 0 panic | **PASS** | 本次启动唯一告警为**已知既有** `WARNING … dev_add_pack+0x104`（packet_hook 装载时，L7092-7127，与本波改动无关，历史各波均存在）；`dmesg | grep -c "Internal error\|kernel panic"` = **0**；`grep -ci Oops` = **0**；taint = 4608（仅 W\|O） |
| c | 用户态/内核探针命中 0x89FE sub 11 | **PASS** | 内核侧 L7586-7593：`init_add_overhead ret=-19 type=resolved`；`type id=51 variant=39 fdb_set=en7581_ops_fdb_set [en7581_fp] fdb_get=en7581_ops_fdb_get [en7581_fp] (+0x108/+0x110)`；`sub11 key-fault ret=-22 -> PASS slot taken (key copy attempted)`；`sub11 mapped ret=0 desc=0000000b 00000000 out=a5a5a5a5… PASS vendor-parity`。用户态：`key-fault ret=-1 errno=22 → PASS_SLOT_TAKEN`；`mapped ret=0 … PASS_VENDOR_PARITY`；`PROBE_RC=0` |
| d | port/STP/VLAN-ioctl 基础无回归 | **PASS**（硬件无关面） | `0x89fa ret=0 desc=00000000 ffffffff`（stat_group_count=0，reserved_c0\|c4=0xffffffff）；`0x89f0 ret=0 desc=00000027`（variant 39）；`0x89f1 ret=0 desc=ffffffff`（switch_index=-1）；`0x89fe sub9 arg=0x12c ret=0 desc=00000009 0000012c`（aging 透传）；`0x89fe sub4 arg=0x64 ret=0 desc=00000004 00000064`（VLAN add，port=NULL 路径安全早返回） |

### 5.1 探针方法论（sub-11 槽位占用的确定性判据）

因 §2.2 「返回 0 无法区分 NULL 槽与后端报错」，采用**守卫页判据**：

1. 用户页最后一 8 字节放描述符 `{11,0}`，紧随其后的一页 `MAP_FIXED|PROT_NONE`（内核侧用 `vm_mmap(…PROT_NONE|MAP_FIXED)`，因为 `vm_mprotect` 未导出）。
2. **槽为 NULL** → 冻结核在 `copy_from_user(key, udata+8, 9)` 之前 `break` → 返回 0（key 从未被读）。
3. **槽已填** → 内核必读 `udata+8`（key 跨入守卫页）→ `copy_from_user` 失败 → `-EINVAL`。
4. 同一描述符下 0 与 -EINVAL 的差异即槽占用证明。**实测 -EINVAL（内核 selftest 与用户态各一次）**，kprobe `p:wp12v en7581_gsw_fdb_get` 记录到 2 次命中（`insmod-73x`、`wp12v_ioctl-76x`）。

> 踩坑记录（供后续复用）：单页 `vm_mmap` 的 VMA 会与相邻匿名 VMA 合并，导致「守卫页」被静默零填而误判 FAIL；必须 2 页映射 + 第二页 `MAP_FIXED PROT_NONE` 独立 VMA。另：`register_netdevice()` 在 6.18 无 NULL 检查地解引用 `ndo_init`，`alloc_etherdev_mqs` 不自带 ops，故 selftest 需要最小 dummy ndo 表。

### 5.2 已知遗留观察（非阻塞）

- **late-insmod 自动探针未执行**：init 会对 `ros.insmodlate` 条目前缀 `/ros/`，且 `load_module_list()` 追加 `.ko` → `/ros/wp12v_probe.sh` 被拼成 `/ros/ros/wp12v_probe.sh.ko`，console 报 `open module … failed`（L566 等）。结论：QEMU 探针走 **dbgsh 手动执行**（`DBG_PORT=15222`，`ros_dbgsh.py`）为有效路径；late-insmod 通道留作开放观察项，不影响本波 PASS 判定。
- 内核 selftest 模块 `wp12v_selftest.ko` 是 **QEMU 脚手架，不进板级镜像**；其存在只为在无 GSW 的 virt 环境证明槽接管与冻结核分派。

---

## §6 构建与产物哈希

### 6.1 构建稳定性

- 构建器：`$S/switch/tools/build_backend_module.sh`（外部模块 Kbuild，flags `-K $K -T $T`）。
- `$K/Module.symvers` 构建前后 sha256 恒为 **`8d6da9db5ce4ff59b5532d0db282842a2d023a1846e6c8a7a08d148c90476b7f`**（每轮复验，未被单模块 modpost 改写）。
- slot 重定位实证：`readelf -r en7581_fp.ko` 的 `.rela.data` 偏移 0x1d8/0x1e0 分别指向 `en7581_ops_fdb_set` / `en7581_ops_fdb_get`；运行期 `%ps` 亦独立证实（§5 c）。

### 6.2 哈希清单

| 产物 | 大小 | sha256 |
|---|---|---|
| `R/en7581_fp/en7581_fp.ko` | 1,209,184 B | `2d91ac488649c5f2eb02cc875a6d9497f5b0c41ef2d8c40039f3e59a216beb4d` |
| `R/switch/switch.ko`（冻结，未改） | — | `1803b466370e3d70134b4cf26cbedaf5c95a6a6b1bf9483063de8c1c8b028071` |
| `R/packet_hook/packet_hook.ko` | — | `85c8a815610c847da875242d92a57591f5d8fa63f97e5cd59b75d9ef01b5e804` |
| `R/phy_helper/phy_helper.ko` | — | `7b366130fba6bbc2eab141bce8242bee58f994619d298c753dd7aa47f9e4f524` |
| `$S/switch/wp12v_qemu/selftest/wp12v_selftest.ko`（QEMU 脚手架） | 86,472 B | `6fe13aa12e279a5df8d5d7430e05dffa467375a0e45b48038f292c3eeb1a3a94` |
| `wp12v_selftest.c`（源） | — | `a291621a87de92f8daf030a9cd42d34bc3c825a4ee1adbcc6257ac2f5dff2d3e` |
| `wp12v_ioctl`（aarch64 musl 静态） | — | `eb233942e861c79a07febefd5c7e37efd5daedc3b83ff07115db8f9e1a88e65b` |
| `wp12v_ioctl.c`（源） | — | `8b62fef64b506ea4d0e2493f1ac21d33fc7e56530233457bce1c1e0c6a8f69da` |
| `initrd-fp-p0-wp12v.cpio` | 110,463,112 B | `97c168b905f4aa14c33f8455c00414ba18eb15b96887ce5cf3af200ea978717f` |
| `src.cpio`（基座） | 110,077,900 B | `56e2bcb96016f15d0ecdb765613d424237ed6ce7c1f0ae06edf6d57e19724984` |

### 6.3 补丁 apply/revert 实测

在 `/tmp/wp12v_applytest/en7581_fp/`（pristine 副本）上：

- `patch -p1 --dry-run` 三件全部 OK；
- apply 后与 `R/en7581_fp/` **逐字节一致**（`cmp` 全部 identical）；
- `patch -p1 -R` 后与 `/tmp/wp12v_pristine/` **逐字节一致**（全部 reverted-to-pristine）。

---

## §7 板级待办（Boot #22+ 第 4 步交接）

QEMU 无法证明 ATU 实读，以下项**仅板级可验**，交第 4 步：

1. `insmod` 序列同上后，确认 `en7581_fp: loaded (switch_type id 51)` 且 `switch0`/端口 netdev 出现（QEMU 无 GSW，probe 因 `-ENODEV` 不建 master，故 §5 表 d 仅覆盖硬件无关面）。
2. 先 `bridge2` 学习若干条目（或手工 `fdb_set`），再跑 `/ros/wp12v_ioctl switch0`：
   - `key-fault` 应仍为 `errno=22`；
   - `mapped` 应返回 `ret=0` 且 `out[]` **不再是 0xa5a5a5a5**，`out[0]` = 命中端口、`out[1]` = vid 网络序、`out[6]` = 0x100；
   - 未命中条目应仍为 `ret=0` + 输出区全 0xa5（冻结核吞 `-ENOENT`，vendor-parity）。
3. `any-vid` 变体（key[0]!=0）需在板级构造，验证 START/NEXT 遍历不越界、`ATC_SRCH_END` 正常终止。
4. `0x89FE sub 9/4` 在板级的副作用（aging 实写、VLAN 实加）属既有实现，按原回归清单复核。

---

## §8 交付物索引

| 交付物 | 路径 |
|---|---|
| 本报告 | `$S/switch/wp12v_switch_backend_impl.md` |
| 后端补丁 ×3 | `$S/switch/patches/wp12v_en7581_gsw.c.patch`、`wp12v_en7581_gsw.h.patch`、`wp12v_en7581_switch_ops.c.patch` |
| QEMU 脚手架源码 | `$S/switch/wp12v_qemu/selftest/{Makefile,wp12v_selftest.c,wp12v_selftest.ko}` |
| 用户态探针源码/二进制 | 服务器 `/tmp/wp12v_stage/wp12v_ioctl{,.c}`；镜像内 `/ros/wp12v_ioctl` |
| initrd | `/home/free/xg-ros/build/wp12v/initrd-fp-p0-wp12v.cpio`（sha 见 §6.2） |
| 校验清单 | `$S/switch/SHA256SUMS.wp12v_switch`（`sha256sum -c` 通过） |
| 证据原始件 | `$S/switch/rea_evidence_s2/`（S2 既有）；本波 console：`/home/free/xg-ros/qemu-xg/wp12v/console.log.hold` |
