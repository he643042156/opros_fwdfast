# WP12al — 0x89FE sub-0（`+0x198 ioctl`）契约事实核定

**性质**：只读研究波（R1）。无构建、无上板、无 git、未修改任何既有文件。
**服务对象**：Class B 八包（C17/C18/C20/C21/C22/C23/C24/C25）经 `+0x198 ioctl` 复用的设计代理。
**方法**：冻结源码逐行引用 + 官方二进制指令级解码（ARM/Thumb MOVW/MOVT 立即数 + 伪代码交叉验证）。
**基准**：`$R = /home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod`；`$S = $R/realdevice_merge/staging/wp12`。
**日期**：2026-12-03

---

## §0 结论速览表

| # | 问题 | 结论 | 关键证据 |
|---|---|---|---|
| 1 | 0x89FE sub-0 线格式 | 描述符 16 字节 `{u32 sub; u32 arg; u32 a4; u32 a5}`。核心先 `copy_from_user` 前 8 字节得 sub/arg，再 `copy_from_user(&payload, ifr_data+8, 8)` 得 a4/a5，**后端只收到内核值，永远看不到用户指针**。sub-0 **不写回**。 | `switch_port.c:1798-1814`（端口）、`2100-2118`（主设备） |
| 2 | `+0x198` 签名 | `int (*ioctl)(struct switch_port *port, u32 cmd, u32 reg, u32 a4, u32 a5)`；注意**形参名与实参语义不符**（见 §2.3） | `switch.h:379-380`；ABI 断言 `switch_abi_check.c:79`、`en7581_abi_check.c:182` |
| 3 | 谁实现了 `+0x198` | **官方全部后端该槽均为 NULL**：ath8327 / marvell_amethyst(×3 表) / alder_eth / hk_eth / prestera_dx_mac(×3 表) 的 `+0x198` 均为 0（无重定位项）。我方 en7581_fp 亦未填。 | §2.4 逐表 `.data` dump |
| 4 | 官方二进制的 sub 0 | 指令级共 **15 个 `movw #0x89fe` 站点**（net 4 + bridge2 11）。可静态定值的 14 个取值集合为 **{1,2,3,6,7,8,9,10,11}，无常量 0**；但**第 15 个站点（bridge2 `0x28748`）的 sub 是运行期计算值 `5 - *(u8*)(obj+12)`**，其字节若为 5 则 **sub=0**。该函数不在反编译索引，且经 vtable 0x54780 槽 0 调度。**"sub 0 不存在"未被证明；"无常量 0"已证明。** | §3（含反证） |
| 5 | `+0x198` 为 NULL 时 | 端口路径与主设备路径均 `return -EINVAL`（`-22`）。内核 `dev_siocdevprivate()` 原样把 ndo 返回值传回用户态。**这是未知命令必须保持的基线。** | `switch_port.c:1807-1808`、`2112-2113`；`dev_ioctl.c:528-546,650` |
| 7 | 官方调用者的描述符长度 | **只有 8 字节**（`{sub, arg}`）。`a4/a5` 位置是包装函数保存的 `r4`/`lr`（垃圾）。设计必须自建 16 字节描述符；`a4/a5` 无厂商语义 | §3.7 |
| 6 | `switch_netlink_multicast_ex()` | `int (u32 group, u32 obj, u32 seq, u32 flags, u32 a, u32 b, u32 c, switch_netlink_builder_t builder, void *data)`；`netlink_broadcast(sw_nl_sk, skb, 0, group, GFP_KERNEL)`，返回 `min(ret,0)`。唯一现存调用者 `switch_dev.c:735`（bond 通知，group 4）。 | `switch_nl.c:374-390`；`switch.h:708-710` |

**一句话**：sub 0 的**分派代码在冻结核心里已存在且与厂商 `switch_ioctl` 逐字同构**，但 `+0x198` 槽在**所有官方后端里都是 NULL**；官方二进制**不发常量 sub 0**，但 bridge2 有一个**运行期计算 sub** 的方法，其值域含 0 未被排除。设计须以"sub 0 可能由 bridge2 在特定状态下发"为最坏前提，并保证未知 `cmd` 仍返回 `-EINVAL`。

### §0.1 对既有 S1 普查的更正（重要）

`$S/switch/wp12ai_classb_s1_design.md` §15.1.2/§15.1.3 断言"四个官方二进制合计 9 个 0x89FE 调用点，sub 取值集合 = {1,2,3,8,10,11}，没有 0"。本波独立复核结论：

| 项 | S1 旧结论 | 本波（R1）复核 |
|---|---|---|
| 调用点总数 | 9（net 4 + bridge2 5） | **15 个 `movw` 站点**（net 4 + bridge2 11；其中 1 个是 helper 内的比较、10 个是真实调用点） |
| bridge2 调用点 | 5 个（伪代码索引内） | **10 个真实调用点**（伪代码索引只覆盖其中 5 个；漏掉 `0x28628/0x2867c/0x28748/0x28834/0x28874`） |
| sub 常量集合 | {1,2,3,8,10,11} | **{1,2,3,6,7,8,9,10,11}**（多出 6/7/9；且 2 出现两次） |
| "无 sub 0" | 已证明 | **仅证明"无常量 0"**；`0x28748` 的计算 sub 未排除 0 |

> 更正原因：S1 的方法只读 Ghidra 伪代码索引。`0x286f4` 所在的函数体**不在** `nova__bin__bridge2/decompile-index.json` 的函数表中（Ghidra 未把该地址识别为独立函数），因此其内部的 `movw #0x89fe` 被伪代码普查系统性漏掉。本波以**原始指令流 MOVW/MOVT 解码**为准。

---

## §1 0x89FE sub-0 的线格式（冻结核心如何解析）

### 1.1 端口 netdev 路径

`$R/switch/switch_port.c:1776-1782`（文件头注释，已描述格式）：

```c
/*
 * switch_port_ioctl_private - vendor private commands 0x89f0..0x89fe.
 *
 * The 8-byte argument at ifr->ifr_data is {u32 sub, u32 arg}; most commands
 * write the result back into its first word.  Command 0x89fe is the
 * RouterOS sub-command multiplexer, 0x89f0..0x89fd are direct accessors.
 */
```

`$R/switch/switch_port.c:1783-1814`（实际解析）：

```c
static int switch_port_ioctl_private(struct net_device *dev,
				     struct ifreq *ifr, int cmd)
{
	struct switch_port *port = netdev_priv(dev);
	struct switch_mac *mac = port->mac;
	struct switch_type *type;
	u64 desc, payload;
	u32 sub, arg;

	if (!mac || !mac->type)
		return -1;
	type = mac->type;

	if (!ifr->ifr_data)
		return -EINVAL;
	if (copy_from_user(&desc, ifr->ifr_data, sizeof(desc)))
		return -EINVAL;
	sub = (u32)desc;
	arg = (u32)(desc >> 32);

	switch (cmd) {
	case 0x89fe:
		switch (sub) {
		case 0:
			if (!type->ioctl)
				return -EINVAL;
			if (copy_from_user(&payload,
					   (u8 __user *)ifr->ifr_data + 8,
					   sizeof(payload)))
				return -EINVAL;
			return type->ioctl(port, arg >> 24, arg & 0xffff,
					   (u32)payload, (u32)(payload >> 32));
```

**逐项事实**：

| 项 | 值 | 证据 |
|---|---|---|
| 描述符总长 | 16 字节（核心读 2 次，各 8 字节） | `:1798` 读 `[0..7]`；`:1809-1811` 读 `[8..15]` |
| `sub` | `ifr_data[0..3]`（u32，小端） | `:1800` `sub = (u32)desc` |
| `arg` | `ifr_data[4..7]`（u32） | `:1801` `arg = (u32)(desc >> 32)` |
| `a4` | `ifr_data[8..11]`（u32） | `:1814` `(u32)payload` |
| `a5` | `ifr_data[12..15]`（u32） | `:1814` `(u32)(payload >> 32)` |
| `cmd` 形参（后端第 2 参） | `arg >> 24`（`arg` 高 8 位） | `:1813` |
| `reg` 形参（后端第 3 参） | `arg & 0xffff`（低 16 位） | `:1813` |
| `port` 形参 | **netdev_priv(dev)**，即调用 `ioctl(lanN, …)` 的那个端口 | `:1786` |
| 返回值 | `type->ioctl()` 的返回值**直接返回**，不做任何改写 | `:1813` `return type->ioctl(...)` |
| 写回 | **无**（本分支 `return` 早于函数尾 `:1925-1927` 的 `copy_to_user`） | `:1813` vs `:1925-1927` |
| copy_from_user 位置 | **核心做**，后端只看到内核态值 | `:1798`、`:1809` |

> **注意**：`arg` 的位域切分对**端口**路径是 `cmd = arg>>24`、`reg = arg & 0xffff`，`arg[23:16]` 这 8 位**被丢弃**（既不进 cmd 也不进 reg）。主设备路径不同（见 §1.2）。

### 1.2 主设备（switch0）路径

`$R/switch/switch_port.c:2045-2059`（注释）+ `:2100-2118`（实现）：

```c
	if (copy_from_user(desc, udata, sizeof(desc)))
		return -EINVAL;

	if (cmd == 0x89fe) {
		u32 arg = desc[1];

		switch (desc[0]) {
		case 0: {	/* per-port chip ioctl */
			struct switch_port *port =
				mac->ports_by_id[(arg >> 16) & 0xff];
			u32 payload[2];

			if (!port || !type->ioctl)
				return -EINVAL;
			if (copy_from_user(payload, udata + 8,
					   sizeof(payload)))
				return -EINVAL;
			return type->ioctl(port, arg >> 24, arg & 0xffff,
					   payload[0], payload[1]);
		}
```

**与端口路径的差异（设计必须知道）**：

| 项 | 端口路径 | 主设备路径 |
|---|---|---|
| `port` 从哪来 | `netdev_priv(dev)`（隐含） | `mac->ports_by_id[(arg >> 16) & 0xff]`（`arg[23:16]` 选择端口） |
| `arg[23:16]` | **丢弃** | **端口号** |
| `port` 越界/为空 | 不可能（dev 必有 priv） | `if (!port ...) return -EINVAL` |
| `mac->type` 为空 | `:1792-1793` `return -1`（`0xFFFFFFFF`） | `:2097-2098` `return -1` |
| `type` 快照 | `:1794` 取一次 | `:2064` 取一次，`:2112` 用它判断 |

**关键**：主设备路径要求调用者**知道端口号**并把它放进 `arg[23:16]`；端口路径要求调用者**先找到对应 netdev**。两者最终都调到同一 `type->ioctl()`，但**主设备路径可以操作任意端口**（S1 设计的"推荐路径"即此）。

### 1.3 内核如何把 ioctl 送到这里

`dev_ioctl.c:650`（6.18.60 内核，`$R/../ros-kernel/linux-6.18.60/net/core/dev_ioctl.c`）：

```c
	case SIOCDEVPRIVATE ... SIOCDEVPRIVATE + 15:
		return dev_siocdevprivate(dev, ifr, data, cmd);
```

`SIOCDEVPRIVATE = 0x89F0`，故 `0x89F0..0x89FF` 全部走 `ndo_siocdevprivate`。`0x89FE` 在范围内。

`dev_ioctl.c:528-546`：

```c
static int dev_siocdevprivate(struct net_device *dev, struct ifreq *ifr,
			      void __user *data, unsigned int cmd)
{
	const struct net_device_ops *ops = dev->netdev_ops;

	if (ops->ndo_siocdevprivate) {
		int ret = -ENODEV;

		netdev_lock_ops(dev);
		if (netif_device_present(dev))
			ret = ops->ndo_siocdevprivate(dev, ifr, data, cmd);
		netdev_unlock_ops(dev);

		return ret;
	}

	return -EOPNOTSUPP;
}
```

**结论**：ndo 的返回值**原样**成为 `ioctl(2)` 的返回值（成功的 ioctl 返回 0，负值为 `-errno`）。核心在下发前持有 `netdev_lock_ops`。设备不在位时返回 `-ENODEV`（不进入 ndo）。

`$R/switch/switch_port.c:2378-2388`（`SWITCH_PORT_NDO_COMMON`）确认三个 ioctl ndo 都装上了：

```c
#define SWITCH_PORT_NDO_COMMON						\
	.ndo_open		= switch_port_open,			\
	...
	.ndo_do_ioctl		= switch_port_ioctl,			\
	.ndo_eth_ioctl		= switch_port_eth_ioctl,		\
	.ndo_siocdevprivate	= switch_port_siocdevprivate,		\
```

`switch_port_siocdevprivate()`（`:2030-2035`）只是把 `data` 丢掉、转调 `switch_port_ioctl()`；后者在 `:1986-1987` 把 `cmd - 0x89f0 <= 0xe` 的请求转给 `switch_port_ioctl_private()`。

---

## §2 `+0x198 ioctl` 槽签名与全部既有实现

### 2.1 精确原型

`$R/switch/switch.h:377-382`：

```c
	void (*self_test)(struct switch_mac *mac, u32 flags, u32 reserved,
			  u32 len, u32 data_low);		/* +0x190 */
	int  (*ioctl)(struct switch_port *port, u32 cmd, u32 reg,
		      u32 a4, u32 a5);			/* +0x198 */
	void (*reserved_1a0)(void);			/* +0x1a0 */
	void (*reserved_1a8)(void);			/* +0x1a8 */
```

| 属性 | 值 | 证据 |
|---|---|---|
| 偏移 | `0x198` | `switch.h:380`；`static_assert` 于 `switch_abi_check.c:79`、`en7581_abi_check.c:182` |
| 返回 | `int` | `switch.h:379` |
| 参数 1 | `struct switch_port *port`（**可为 NULL**，见 §2.3） | `switch.h:379` |
| 参数 2 | `u32 cmd` ← 核心传 `arg >> 24` | `switch_port.c:1813`、`:2117` |
| 参数 3 | `u32 reg` ← 核心传 `arg & 0xffff` | 同上 |
| 参数 4 | `u32 a4` ← 核心传 `payload` 低 32 位 | 同上 |
| 参数 5 | `u32 a5` ← 核心传 `payload` 高 32 位 | 同上 |
| `struct switch_type` 总长 | `0x200` | `en7581_abi_check.c:126` `static_assert(sizeof(struct switch_type) == 0x200)` |

### 2.2 槽位唯一的分派入口（两处）

| 入口 | 位置 | 文件:行 |
|---|---|---|
| 端口 netdev `0x89FE sub 0` | `switch_port_ioctl_private()` | `switch_port.c:1806-1814` |
| 主设备 `0x89FE sub 0` | `switch_ioctl()` | `switch_port.c:2107-2119` |

厂商原件同构：`$R/../../rootfs/lib/modules/5.6.3/drivers/net/switch.ko` 反汇编 `switch_ioctl+0x4f0`（`0x7090`）与 `switch_port_ioctl+0x684`（`0x67e4`）均为：

```
	ldr	x0, [x0, #408]      ; type->ioctl (+0x198)
	cbz	x0, <default>       ; NULL → 走默认路径
	...
	ldr	x5, [x0, #408]
	blr	x5
```

（`/tmp/r1_scan/switch_vendor.dis:6590-6894` 端口；`:7160-7178`、`:6990-7100` 主设备。）

### 2.3 形参名 vs 实参语义（设计陷阱）

原型写的是 `ioctl(port, cmd, reg, a4, a5)`，但核心实参是：

- `cmd = arg >> 24` —— 这**确实是**一个 8 位命令字。
- `reg = arg & 0xffff` —— 16 位，**不叫"寄存器"也行**；S1 设计把它拆成"端口/子命令/索引"。
- `a4/a5` —— 来自描述符 `[8..15]` 的两个自由 u32。

**但端口路径里 `arg[23:16]` 被丢弃**，而主设备路径里它是端口号。所以：

> **同一段后端代码不能假设 `reg` 的高 8 位有意义**——端口路径下 `arg[23:16]` 从未到达后端。若设计想把"端口号"放进 `reg[15:8]`，在端口路径上会得到 0（因为 `arg & 0xffff` 只保留低 16 位，而 `arg[23:16]` 根本不在 `reg` 里）。**端口号必须走主设备路径的 `arg[23:16]`，或由 `port` 参数直接给出。**

### 2.4 官方后端的实现情况：全部为 NULL

对 `$R/../../rootfs/lib/modules/5.6.3/drivers/net/*.ko` 逐模块定位 `register_switch_type` 的实参（literal → `.data`/`.rodata` 基址），再读该基址 `+0x198`：

| 模块 | 类型表基址 | `+0x198` 值 | 备注意义 |
|---|---|---|---|
| `ath8327.ko` | `.data+0x0`（type 在 `.data+0x1c8`，`init_module` `add x0,x19,#0x1c8`） | **0** | 无重定位 → NULL |
| `marvell_amethyst.ko` | `.data+0x1b0` / `+0x360` / `+0x510`（三张表） | **0 / 0 / 0** | 全 NULL |
| `alder_eth.ko` | `.data+0x22f0`（ppe） | **0** | 全 NULL |
| `hk_eth.ko` | `.data+0x1338`（hk ppe） | **0** | 全 NULL |
| `prestera_dx_mac.ko` | `.data+0x680` / `+0x8d0` / `+0x10e0`（pdx/bc2/pipe） | **0 / 0 / 0** | 全 NULL |
| `en7581_fp.ko`（我方） | `en7581_switch_type` | **未填**（`en7581_switch_ops.c:283-349` 的初始化器无 `.ioctl`） | 全 NULL |

验证方法（可复现）：Python + pyelftools 读 `.rela.*`，对每个 `register_switch_type` 调用点回溯 `ldr xN, <literal>` 得到类型表基址，再查 `base+0x198` 是否有 `R_AARCH64_ABS64` 重定位。**九个官方类型表 + 我方一张，`+0x198` 全部无重定位项 → NULL。**

> **这解释了为什么 S1 说"填这个槽是零源码改动"**：槽是空的，但分派代码在。填它不碰 `switch/` 一行。

### 2.5 哪些模块会注册 switch_type（影响 NULL 基线）

`nm -u` 含 `register_switch_type` 的模块仅有：`alder_eth.ko`、`prestera_dx_mac.ko`、`hk_eth.ko`、`marvell_amethyst.ko`、`ath8327.ko`。这五个的 `+0x198` 全 NULL。**没有任何官方模块填过这个槽。**

---

## §3 调用点普查（独立复核）

### 3.1 方法

三层，逐层加强：

1. **原始指令流 MOVW/MOVT 解码（主证据）**。对 `rootfs` 下**全部 120 个 32 位 ARM 用户 ELF**（101 可执行 + 18 `.so` + 1 其它）逐 4 字节解码 A32 `MOVW`（`(w & 0x0FF00000) == 0x03000000`）与 `MOVT`（`== 0x03400000`），以及 Thumb-2 `MOVW`/`MOVT`（`0xF2400000`/`0xF2C00000` 带掩码），命中 `#0x89FE` 的记为候选。**同时**对整文件做 `0x000089FE` 小端字面量搜索（捕获 literal pool）。这避免"常量藏在立即数里"和"常量挂在字面量池里"两类漏检。
2. **调用点归属**。对每个候选地址回溯其所在指令窗口的最后一次 `ifreqDataIoctl` 调用（直接 `bl` PLT，或经四个内部包装 `0x29d90`/`0x29dd4`/`0x4a870`/`0x2856c`），得到真实 0x89FE 调用点。
3. **伪代码交叉**。用 `work/pseudocode_user/nova__bin_{net,bridge2}/functions/*.c` 复核每个调用点的 sub 常量。

### 3.2 指令级计数（全 rootfs 120 个 32 位用户 ELF）

```
$ python3 thumb.py elf32_user.txt
nova/bin/net      : 4
nova/bin/bridge2  : 11
files=120 with_hits=2 total_imm_sites=15
```

- **只有 `net` 与 `bridge2` 含 `#0x89FE` 立即数**。`dot1x`、`mesh`、`ppp`（bundle 内 `bndl/ppp/nova/bin/ppp`）、`discover`、`synce`、`ptp` **零命中**。
- 所有 18 个 `.so`（含 `libumsg.so`、`libc.so`）**零命中**。64 位 `sbin/kexec`、`sbin/vmcore-dmesg` **零命中**。
- 字面量池搜索：**120 个文件里 0 个 `0x000089FE` 字面量**。

> 这与 S1 §15.1.1 的指令级计数**部分吻合**（net=4、bridge2=11），但 S1 §15.1.2 的"调用点合计 9"**低估了 bridge2**（见 §3.5）。

### 3.3 net 的 4 个 0x89FE 调用点

全部经内部包装 `0x29d90`（`movw r2,#0x89fe; …; bl 29d90`）。`0x29d90` 的实参约定为 `(struct string *out, const string *name, u32 cmd, u32 sub, u32 extra_a4, [sp] extra_a5)`，其中 `r2 = cmd`、`r3 = sub`、`[sp] = a4`、`[sp+4] = a5`（反汇编 `0x29d90-0x29dcc`）。

| 站点 | sub（r3） | 上下文 | 证据 |
|---|---|---|---|
| `net 0x664a0` | **10** | `FUN_00066430`：端口隔离位图（`0x89fe,10,auStack_30`，16 字节 bitmap） | 伪代码 `0x66430.c` 尾 |
| `net 0x677c4` | **1** | `FUN_00067714`：STP 状态同步（`0x89fe,1,0x83`） | 伪代码 `0x67714.c` 尾 |
| `net 0x6fe40` | **1** | `FUN_0006fd8c` 同族：STP 状态同步（`mov r3,#1`；`str r7,[sp]`） | 反汇编 `0x6fe2c-0x6fe40` |
| `net 0x6ad30` | **11** | `FUN_0006a430` 内层（Marvell FDB 查询路径）：`FUN_00029d90(..., 0x89fe, 11, auStack)` | 伪代码 `0x6a430.c`（`local_48 = (code *)0xb;` → 0x89fe, 11） |

**注意 0x6ad30 的例外**：该站点**不经 `0x29d90`**，而是直接 `bl 1bd7c <ifreqDataIoctl@plt>`（`net 0x6ad28-0x6ad30`）。这是 `net` 里唯一一个直接调 `ifreqDataIoctl` 的 0x89FE 站点，且其 sub 为 **11**。

### 3.4 bridge2 的 11 个 0x89FE 立即数站点

其中 **1 个是比较**（`0x4a88c`：`movw r3,#0x89fe; cmp r4,r3`，用于决定是否打印调试串），**10 个是真实调用点**。

| 站点 | sub | 调用方式 | 所属 | 证据 |
|---|---|---|---|---|
| `0x28628` | **1** | `bl 2856c`（`r3 = 1`） | 直接调 `ifreqDataIoctl` 经 `0x2856c` 包装 | 反汇编 §3.5 |
| `0x2867c` | **6** | `bl 2856c`（`r3 = 6`） | 同上 | |
| `0x286dc` | **8** | `bl 2856c`（`r3 = 8`） | `FUN_00028694` 是其中之一 | 伪代码 `0x28694.c:19`（`0x89fe,8`） |
| **`0x28748`** | **`5 - *(u8*)(obj+0)`** | `bl 2856c`（`r3 = rsb r3, r3, #5`） | **计算值，值域 0..5**（见 §3.5） | 反汇编 §3.5 |
| `0x28774` | **3** | `bl 2856c`（`r3 = 3`） | `FUN_00028758` | 伪代码 `0x28758.c:16`（`0x89fe,3`） |
| `0x287ac` | **2** | `bl 4a870`（`r2 = 2`） | `FUN_00051388` | 伪代码 `0x51388.c:25`（`0x89fe,2`） |
| `0x28840` | **9** | `b 4a870`（`r2 = 9`） | 尾调用，打印/调试 | 反汇编 §3.5 |
| `0x28878` | **7** | `b 4a870`（`r2 = 7`） | 尾调用 | 反汇编 §3.5 |
| `0x29120` | **2** | `bl 4a870`（`r2 = 2`） | `FUN_00029078` | 伪代码 `0x29078.c:42`（`0x89fe,2`） |
| `0x2c218` | **10** | `bl 4a870`（`r2 = 10`） | `FUN_0002c1b4` | 伪代码 `0x2c1b4.c:38`（`0x89fe,10`） |

**另一个包装**：`0x4a870` 的实参约定为 `(struct string *name, u32 cmd, u32 sub, u32 a4)`，其中 `r1 = cmd`、`r2 = sub`、`r3 = a4`。反汇编 `0x4a870-0x4a8d3` 显示它 `bl 1bd7c <ifreqDataIoctl@plt>`（`:4a884`），并在 `cmd == 0x89fe` 时打印调试串（`movw r3,#0x89fe; cmp r4,r3` at `:4a88c`）。

### 3.5 `0x28748` 的计算 sub——本波最重要的发现

#### 3.5.1 反汇编（bridge2，A32）

```
   28720:	ldr	r3, [r5, #12]          ; r3 = obj->[12]  (指针)
   28724:	cmp	r0, #0
   28728:	mov	r2, #0                 ; [sp+4] = 0 (a5)
   2872c:	mov	r0, r6                 ; string *
   28730:	ldrb	r3, [r3]               ; r3 = *(u8*)(obj+12)   ← 关键字节
   28734:	movne	r1, #0
   28738:	ldreq	r1, [r5, #8]
   2873c:	rsb	r3, r3, #5             ; r3 = 5 - byte
   28740:	str	r2, [sp, #4]
   28744:	str	r4, [sp]
   28748:	movw	r2, #35326             ; cmd = 0x89fe
   2874c:	bl	2856c                  ; → ifreqDataIoctl(name, 0x89fe, sub, a4)
```

`r3 = 5 - *(u8*)(obj + 12)`。`obj` 来自 `r5 = r0`（函数入口的第一个参数）。字节 `*(u8*)(obj+12)` 的**值域**决定 sub：
- 若 `byte ∈ {1,2,3,4,5}` → sub ∈ {4,3,2,1,0}。
- **若 `byte == 5` → sub == 0，即 0x89FE sub 0，会进入 `type->ioctl`。**

#### 3.5.2 这个字节从哪来

该函数（起于 `0x286f4`）不在 `decompile-index.json` 的函数表中（Ghidra 未识别为独立函数），因此**伪代码普查看不到它**。`0x286f4` 被**字面量池 `0x54780` 的槽 0** 引用（`rodata VA 0x54780` → `0x000286f4`），这是一个 **C++ 虚表**：

```
va 0x54780: 000286f4   ← 槽 0 = 本函数
va 0x54784: 00027dc4
va 0x54788: 00027a64
va 0x5478c: 00028000
...
```

该虚表被构造函数 `0x2c9e4`（`2c948` 之后的 literal）与 `0x27df4`（拷贝构造，`27dc4`）装载：`ldr r3, [pc,#…] @ 2c9e4` → `str r3, [r0]`（把虚表指针写进对象头部）。而 `0x2c13c`（`blx r3` at `0x2c18c`，`ldr r3,[r0]; ldr r3,[r3]`）是虚调用调度器。**所以 `0x286f4` 是可被虚调用触发的真实方法，不是死代码。**

#### 3.5.3 字节 `*(u8*)(obj+12)` 的可能取值

该字节在 `0x2c948`（`0x2c9c8`：`str r3,[r0,#12]` 存的是一个**栈地址**，不是字节值）、`0x2c9a8` 等构造函数里被写成指针；真正的**字节写**来自对象构造之后的初始化路径。全 bridge2 中写 `[rX,#12]` 字节的指令只有 5 处（`0x2627c`、`0x48ccc`、`0x4919c`、`0x497d4`、`0x4d3e0`），其中 `0x2627c` 位于 `set_node_destr` 大函数，是布尔/枚举赋值。**本波无法静态证明该字节永远 ≠ 5。**

#### 3.5.4 结论（本波最重要的一条）

> **"官方二进制从不发 sub 0"这一断言不成立为"已证明"。**
>
> - **已证明**：不存在**常量** sub 0 的调用点（14 个可定值站点全非 0）。
> - **未证明**：`bridge2 0x28748` 的**运行期计算 sub** 取值域含 0（`5 - byte`，`byte == 5` 时 sub == 0），且该函数经 vtable 可达、不在伪代码索引内。
>
> 因此设计**不得**以"sub 0 官方不可达"为前提。最坏情况：某个 bridge2 状态（对象 `+12` 字节 == 5）会调 `ioctl(lanN, 0x89FE)` 且 `sub = 0`，从而进入 `type->ioctl`。

### 3.6 mesh / dot1x / 其它二进制

| 二进制 | `#0x89FE` 立即数 | `ifreqDataIoctl` 调用 | 是否会发 sub 0 |
|---|---|---|---|
| `mesh` | **0** | 0 | 否（不调这个 ioctl 家族） |
| `dot1x` | **0** | 3（cmd 全为 `0x89fa` / `0x8946`） | 否 |
| `ppp`（bndl） | **0** | 0 | 否 |
| `discover` | **0** | 2（`0x89f7`、`0x8993`） | 否 |
| `synce` / `ptp` | **0** | 各 1（均 `0x89fa`） | 否 |
| 18 个 `.so` | **0** | 0 | 否 |

**全 rootfs 的所有 `ifreqDataIoctl` 调用点（41 个）中，cmd 为常量 `0x89FE` 的只有 §3.3/§3.4 那 14 个。** 其余 27 个是 `0x8946`、`0x89F1/2/3/5/6/7/8/9/A/B/C`。

---

### 3.7 官方包装只构造 8 字节描述符（a4/a5 在官方调用里是垃圾）

这是本波第二个重要发现，直接影响"若 sub 0 真的被 bridge2 发出会怎样"。

两个包装 `0x29d90`（net）与 `0x4a870`（bridge2）的栈布局完全同构：

```
29d90:  push {r0, r1, r4, lr}   ; 16 字节
29d9c:  str  r3, [sp]           ; desc[0] = sub
29da0:  mov  r1, sp             ; &desc
29da4:  ldr  r3, [sp, #16]      ; 调用者的第 1 个栈实参 = a4
29da8:  str  r3, [sp, #4]       ; desc[1] = a4
29dac:  bl   ifreqDataIoctl(name, &desc, cmd)
```

`0x4a870` 同构（`strd r2,[sp]` 一次写 `{sub, a4}`）。

**栈上 `desc[2..3]`（即 `ifr_data[8..15]`，sub-0 的 `a4/a5`）是 `push` 保存的 `r4` 与 `lr`**：

| 描述符字节 | 内容 | 是否有意义 |
|---|---|---|
| `[0..3]` `sub` | 实参 | 是 |
| `[4..7]` `arg`（`cmd`/`reg`） | 实参 | 是 |
| `[8..11]` `a4` | **调用者保存的 `r4`**（任意寄存器值） | **否** |
| `[12..15]` `a5` | **调用者的返回地址 `lr`** | **否** |

**推论（对设计的含义）**：

1. **官方 `net`/`bridge2` 从不构造 16 字节描述符**——它们的所有 `ifreqDataIoctl` 调用都只写 8 字节。
2. 因此**若** bridge2 `0x28748` 真的算出 `sub == 0`，核心会在 `switch_port.c:1809-1811` 读 `ifr_data+8` 得到 `{saved_r4, lr}` 作为 `a4/a5`——**是垃圾值，不是设计期望的负载**。这会让 `type->ioctl` 收到不可预测的 `a4/a5`。
3. **设计自己的调用者必须显式构造 16 字节描述符**（`{sub=0, arg, a4, a5}`），不能复用官方包装的 8 字节形态。
4. 反过来，**`a4/a5` 不是"官方已定义的字段"**——没有任何官方调用点给它们赋过有意义的值。设计在 `a4/a5` 上的任何语义都是**全新契约**，没有厂商先例。

**证据**：
- `net` 反汇编 `0x29d90-0x29dac`（`/tmp/r1_scan/net.dis`）。
- `bridge2` 反汇编 `0x4a870-0x4a884`（`/tmp/r1_scan/bridge2.dis`）。
- `libumsg.so` 的 `nv::ifreqDataIoctl`（`0x4e7c4-0x4e80c`）：`memset(ifr,0,32)` → `strncpy(ifr_name, name, 16)` → `str r6,[sp,#24]`（`ifr_data = data`）→ `ioctl(fd, cmd, ifr)`。**它不复制 `data`，只是把指针存进 `ifr_data`**，所以核心读到的就是调用者栈上的原始 16 字节。

## §4 `+0x198` 为 NULL 时，未知命令的返回值基线

### 4.1 端口路径

`$R/switch/switch_port.c:1806-1808`：

```c
		case 0:
			if (!type->ioctl)
				return -EINVAL;
```

- `type->ioctl == NULL` → **`return -EINVAL`**（`-22`）。
- **不 copy_from_user 第二段**（`payload` 根本没读），所以**不会**因为用户只给了 8 字节而报 EFAULT——它直接在 `:1807` 返回。
- 注意 `mac == NULL || mac->type == NULL` 时更早返回 **`-1`**（`0xFFFFFFFF`，即 `-EPERM` 在 32 位截断前的字面值；`switch_port.c:1792-1793`）。**这是与 `-EINVAL` 不同的返回值**，设计不能用同一段错误码处理。

### 4.2 主设备路径

`$R/switch/switch_port.c:2107-2113`：

```c
		case 0: {	/* per-port chip ioctl */
			struct switch_port *port =
				mac->ports_by_id[(arg >> 16) & 0xff];
			u32 payload[2];

			if (!port || !type->ioctl)
				return -EINVAL;
```

- `port == NULL`（`arg[23:16]` 指向不存在的端口）**或** `type->ioctl == NULL` → **`-EINVAL`**。
- 同样是 `return` 早于函数尾的 `copy_to_user`（`switch_port.c:2276-2277`），所以**不写回**。
- `mac->type == NULL` 在更早的 `:2097-2098` 返回 **`-1`**。

### 4.3 内核 → 用户态

`dev_ioctl.c:528-546` 把 ndo 返回值**原样**返回；`dev_ifsioc()` 的 `case SIOCDEVPRIVATE ...+15`（`:650`）直接 `return dev_siocdevprivate(...)`。所以：

```
用户态 ioctl(fd, 0x89FE, &desc)
  → net/core/dev_ioctl.c:650 dev_siocdevprivate()
  → switch_port_siocdevprivate() → switch_port_ioctl_private()
  → return -EINVAL
  → 用户态看到 -1，errno = EINVAL (22)
```

**基线结论**：

| 场景 | 返回 | 用户态 |
|---|---|---|
| `mac` 或 `mac->type` 为 NULL | `-1`（`0xFFFFFFFF`） | `-1`，`errno = EPERM`（内核把 `-1` 当 `-EPERM`……**但实际是 `-1` 直接返回**，见 §4.4） |
| `type->ioctl == NULL`（**今天的常态**） | `-EINVAL` | `-1`，`errno = EINVAL` |
| `arg[23:16]` 端口不存在（主设备） | `-EINVAL` | `-1`，`errno = EINVAL` |
| 描述符 copy_from_user 失败 | `-EINVAL` | `-1`，`errno = EINVAL` |

### 4.4 关于 `-1` 的细节（重要）

`switch_port.c:1792-1793` / `:2097-2098` 的 `return -1` 是**厂商原样保留**（注释明确写 "vendor returns 0xffffffff"）。Linux 的 syscall 返回约定是 `[-4095, -1]` 为 errno 编码，`-1` 恰好是 `-EPERM`。**但 `-1` 与 `-EPERM` 在数值上不可区分**，所以用户态看到 `errno = EPERM`。

> **对设计的含义**：如果后端在 `type->ioctl` 里返回 `-1`，用户态会把 `errno` 解读为 `EPERM`，而不是一个"自定义错误"。后端应统一用标准 errno（`-EINVAL`/`-EOPNOTSUPP`/`-ENODEV`），且**未知 cmd 必须返回 `-EINVAL`**，与今天 NULL 槽的行为逐字节一致。

### 4.5 其它 sub 的基线（设计不得回退）

| sub | 今天的返回值 | 证据 |
|---|---|---|
| 0 | `-EINVAL`（`type->ioctl` 为 NULL 时） | `switch_port.c:1807-1808`、`:2112-2113` |
| 1 | 端口：`0`（`break` 后写入 `sub`）；主设备：`0` | `:1815-1820`、`:2188-2189` |
| 3 | `0` | `:1821-1822` |
| 4/5 | `0` | `:1824-1853` |
| 6 | `0` | `:1854-1863` |
| 8 | `0` | `:1864-1874` |
| **10（端口）** | **`0`**（拷贝 16 字节 bitmap） | `:1875-1885` |
| **10（主设备）** | **`-EINVAL`**（显式 `return -EINVAL`） | `:2169-2170` |
| 11（端口） | **不存在** → `default: return -EINVAL` | `:1886-1887` |
| 11（主设备） | `0`（FDB 查询，需 `type->fdb_get` 非 NULL，否则 `break` → `0`） | `:2171-2187` |
| 其它 | 端口：`-EINVAL`；主设备：`0`（`default: break`） | `:1886-1887`、`:2188-2189` |

> **注意端口/主设备的 sub 10 不对称**：端口路径 `sub 10` 是"设置隔离位图"（`0`），主设备路径 `sub 10` **直接 `-EINVAL`**。设计若用 `sub 10` 做新功能，必须知道两条路径行为完全不同。

---

## §5 `switch_netlink_multicast_ex()` 导出

### 5.1 签名与实现

`$R/switch/switch.h:702-710`：

```c
typedef int (*switch_netlink_builder_t)(struct sk_buff *skb,
					struct nlmsghdr *nlh, void *data);

int switch_netlink_unicast_ex(u32 portid, u32 op, u32 obj, u32 seq, u32 flags,
			      u32 a, u32 b, u32 c,
			      switch_netlink_builder_t builder, void *data);
int switch_netlink_multicast_ex(u32 group, u32 obj, u32 seq, u32 flags,
				u32 a, u32 b, u32 c,
				switch_netlink_builder_t builder, void *data);
```

`$R/switch/switch_nl.c:366-390`：

```c
/*
 * switch_netlink_multicast_ex - vendor 0x1021a8 (exported).
 *
 * As above but broadcasts to the group named by @group.  The vendor uses the
 * same value as the nlmsg type's operation byte (its event op 4 is also
 * group 4) and stores it in NETLINK_CB(skb).dst_group before broadcasting.
 * Kept as a separate argument so callers can pass any group.
 */
int switch_netlink_multicast_ex(u32 group, u32 obj, u32 seq, u32 flags,
				u32 a, u32 b, u32 c,
				switch_netlink_builder_t builder, void *data)
{
	struct sk_buff *skb;
	int ret;

	ret = switch_netlink_build(group, obj, seq, flags, a, b, c, builder,
				   data, &skb);
	if (ret)
		return ret;

	NETLINK_CB(skb).dst_group = group;
	ret = netlink_broadcast(sw_nl_sk, skb, 0, group, GFP_KERNEL);
	return min_t(int, ret, 0);
}
EXPORT_SYMBOL(switch_netlink_multicast_ex);
```

### 5.2 语义

| 项 | 值 | 证据 |
|---|---|---|
| 协议族 | **NETLINK 31**（`SW_NL_PROTO`） | `switch_nl.c:60`、`:395-418` |
| 消息类型 | `(op << 8) \| (obj & 0xff)`，其中 **`op` = `group`**（本函数把 group 同时当 op 用） | `switch_nl.c:316`、`:381` |
| 负载前缀 | 3 个 u32：`payload[0]=a`、`[1]=b`、`[2]=c` | `:323-326` |
| builder | `builder(skb, nlh, data)` 追加 TLV；返回非 0 则丢弃并传播 | `:328-335` |
| 广播 | `netlink_broadcast(sw_nl_sk, skb, 0, group, GFP_KERNEL)` | `:387` |
| `dst_group` | 显式设为 `group` | `:386` |
| 返回值 | `min_t(int, ret, 0)`：成功时 `netlink_broadcast` 返回 0 或 `-ESRCH`（无监听者），**都被压成 `<= 0`**；负错误原样。**没有"成功 = 正数"** | `:388` |
| 组数上限 | 创建 socket 时未指定 `cfg.groups`，6.18 默认 **32 组**（`af_netlink.c:2034-2037`） | — |
| 无 socket 时 | `switch_netlink_build()` 返回 `-ENODEV`（`0xffffffed`），调用者通常忽略 | `:309-310` |

### 5.3 唯一现存调用者（范例）

`$R/switch/switch_dev.c:702-737`：

```c
/*
 * Vendor bond notifications use nlmsg type (4 << 8) | 1, three payload
 * words {switch_index, port_id, 0} and the attributes {slot, ifindex,
 * added}; group 4 is the broadcast group.
 */
static int switch_bond_nl_builder(struct sk_buff *skb, struct nlmsghdr *nlh,
				  void *data)
{
	struct switch_bond_nl *n = data;
	int ret;

	(void)nlh;
	ret = nla_put_u32(skb, 1, n->idx);
	if (ret)
		return ret;
	ret = nla_put_u32(skb, 2, n->ifindex);
	if (ret)
		return ret;
	return nla_put_u32(skb, 3, n->added);
}

static void switch_bond_notify(struct switch_mac *mac, struct switch_port *port,
			       u32 idx, u32 ifindex, u32 added)
{
	struct switch_bond_nl data = {
		.idx = idx,
		.ifindex = ifindex,
		.added = added,
	};

	/* The vendor only sends when its netlink socket exists; the helper
	 * returns -ENODEV otherwise and the error is deliberately ignored.
	 */
	switch_netlink_multicast_ex(4, 1, 0, 0, mac->switch_index, port->id, 0,
				    switch_bond_nl_builder, &data);
}
```

**要点**：`group = 4`，`obj = 1`，`seq = 0`，`flags = 0`，三个 payload 字 `{switch_index, port_id, 0}`，builder 追加 3 个 `nla_u32`（type 1/2/3）。**返回值被丢弃**（"deliberately ignored"）。

### 5.4 交付路径的事实约束

`netlink_broadcast` 遍历 `nl_table[31].mc_list`，对每个 `test_bit(group-1, nlk->groups)` 为真的 socket 克隆一份（`af_netlink.c:1426-1445`）。用户态必须：

```c
int fd = socket(AF_NETLINK, SOCK_RAW, 31);
int grp = 4;
setsockopt(fd, SOL_NETLINK, NETLINK_ADD_MEMBERSHIP, &grp, sizeof(grp));
```

**冻结核心没有为任何组做 `NETLINK_ADD_MEMBERSHIP` 之外的配置**（`switch_nl.c` 无 `nl_groups` 写、无 `netlink_bind` 钩子）。默认 `ngroups = 32`，所以 `group` 必须 **1..32**。

> **险**：`switch_netlink_build()` 用 `alloc_skb(0xec0)`（`:312`），消息体超过约 3.7 KB 会导致 `nlmsg_put` 失败 → `-ENOMEM`。事件负载必须远小于 0xec0。

---

## §6 设计不得假设的事项（"冻结代码不保证"清单）

本节逐条列出**设计代理若照搬会出错**的前提。每条给出"为什么不能假设"的冻结代码/二进制证据。

### A-1 不得假设"官方二进制永不发 sub 0"

- **已证明**：14 个可静态定值的 0x89FE 站点**无常量 0**（取值 {1,2,3,6,7,8,9,10,11}）。
- **未证明**：bridge2 `0x28748` 的 sub 是 **运行期计算** `5 - *(u8*)(obj+12)`，`byte == 5` 时即为 **0**。该函数经 vtable `0x54780` 槽 0 可达，且**不在 Ghidra 伪代码索引内**（伪代码普查系统性漏检）。
- **后果**：若设计以"sub 0 不可达"作为"零官方影响"的唯一论据（S1 §15.1.3 正是如此），该论据**不成立**。必须改为：
  - (a) 在 `en7581_ops_ioctl()` 里**只接受** `cmd ∈ {0xB1..0xB9}`，其余一律 `-EINVAL`；
  - (b) 现场用 kprobe 实测 `current->comm == "bridge2"` 且 `sub == 0` 的命中数（S1 §15.2 门 A 已计划，但要求"= 0"是**未经证明的期望**，不是事实）。
- **证据**：`/tmp/r1_scan/bridge2.dis` `0x286f4-0x28754`；`rodata VA 0x54780` 槽 0。

### A-2 不得假设"端口路径与主设备路径语义相同"

| 差异 | 端口路径 | 主设备路径 | 证据 |
|---|---|---|---|
| `arg[23:16]` | **丢弃** | **端口号** | `switch_port.c:1813` vs `:2109,2117` |
| `port` 来源 | `netdev_priv(dev)` | `mac->ports_by_id[(arg>>16)&0xff]` | `:1786` vs `:2108-2109` |
| `sub 10` | `0`（设置隔离位图） | **`-EINVAL`** | `:1875-1885` vs `:2169-2170` |
| `sub 11` | **`-EINVAL`**（无 case） | `0`（FDB 查询） | `:1886-1887` vs `:2171-2187` |
| 未知 sub | `-EINVAL` | `0`（`default: break`） | `:1886-1887` vs `:2188-2189` |
| `mac`/`type` NULL | `-1` | `-1`（同） | `:1792-1793`、`:2097-2098` |

- **后果**：设计若写"主设备发 `arg = (cmd<<24)|(port<<16)|reg`"，这段编码**在端口路径上会丢掉端口号**（`arg[23:16]` 被 `arg & 0xffff` 截掉，且 `arg>>24` 只取高 8 位）。**同一个 `arg` 值在两条路径上会得到不同的 `(cmd, reg)`。**
- **必须**：明确只走一条路径，或在后端里通过 `port` 参数（而非 `arg`）判断端口。

### A-3 不得假设"未知 cmd 会返回 0 或某个自定义码"

- `type->ioctl == NULL` 时核心返回 **`-EINVAL`**（`:1807-1808`、`:2112-2113`）。
- 一旦 `type->ioctl` 非 NULL，**核心不再做任何 cmd 校验**，所有 cmd 都进后端。**未知 cmd 必须由后端自己返回 `-EINVAL`**，否则官方进程（若其 sub 0 命中）会看到与今天不同的返回值。
- **不得**返回 `-1`：`-1` 在用户态被解读为 `EPERM`，与今天的 `EINVAL` 不同，且厂商的 `-1` 是"`mac->type` 为 NULL"专用。
- **证据**：`switch_port.c:1806-1814`、`:2107-2118`；`dev_ioctl.c:528-546`。

### A-4 不得假设"sub 0 会写回描述符"

- 两条 sub-0 路径都是 **`return type->ioctl(...)`**，**早于**函数尾的 `copy_to_user`（`:1925-1927` 端口、`:2276-2277` 主设备）。
- **后果**：**读操作必须走 `0x89F8`（寄存器批读）或 `0x89FA`（状态）**，不能靠 sub 0 写回。S1 §3.4 已指出这点，但设计若把"读回"塞进 `a4/a5` 会失败。
- **证据**：`switch_port.c:1813`（`return`）、`:1925-1927`（不可达的写回）、`:2117`、`:2276-2277`。

### A-5 不得假设"`a4/a5` 是官方已定义的字段"

- **官方 `net`/`bridge2` 的所有 `ifreqDataIoctl` 调用只构造 8 字节描述符**（`{sub, arg}`）。描述符的 `[8..15]`（sub-0 的 `a4/a5`）是包装函数 `push` 保存的 **`r4` 与 `lr`**，即任意寄存器值与返回地址（§3.7）。
- 所以**没有任何官方调用点给 `a4/a5` 赋过有意义的值**。设计在 `a4/a5` 上的语义是**全新契约**，没有厂商先例。
- **填槽后的行为变化**：今天 `type->ioctl == NULL`，核心在 `:1807` 就返回，**不读第二段**。填槽后，核心会在 `:1809-1811` 读 `ifr_data+8`。对只给了 8 字节的调用者，这块内存**仍然可读**（是调用者自己的栈），所以**不会 EFAULT**，而是把垃圾值当 `a4/a5` 传给后端。**返回值仍是后端的返回值**，所以只要后端对未知 cmd 返回 `-EINVAL`，外部可见行为不变。
- **必须**：设计自己的调用者显式构造 16 字节描述符；后端**不得**假设 `a4/a5` 来自官方调用时有意义。
- **证据**：`switch_port.c:1798-1814`；§3.7 的包装栈布局。

### A-6 不得假设"`switch_netlink_multicast_ex` 的 group 可以任意"

- `netlink_broadcast` 的 `group` 必须 **1..ngroups**（默认 32，`af_netlink.c:2034-2037`）。`group == 0` 时 `p->group - 1` 下溢，`do_one_broadcast` 的 `p->group - 1 >= nlk->ngroups` 为真 → 不投递任何 socket（静默丢弃）。
- 返回值是 `min(ret,0)`，**成功也是 0 或 `-ESRCH`**；设计不能靠"返回 > 0"判断成功。
- builder 的 `nla_put_u32` 受 `alloc_skb(0xec0)` 限制（≈3.7 KB）。
- **证据**：`switch_nl.c:312,386-388`；`af_netlink.c:1426-1445,2034-2037`。

### A-7 不得假设"`+0x198` 槽在官方后端有先例可抄"

- **九个官方类型表 + 我方 en7581 的 `+0x198` 全为 0**（无重定位）。**没有任何官方后端实现过这个槽。**
- 后果：设计的错误码、cmd 分配、`a4/a5` 语义**全部是新建契约**，没有"厂商同构实现"可参照。唯一的同构件是**分派代码本身**（`switch_port.c:1806-1814` / `:2107-2118` 与厂商 `switch.ko` 的 `0x67e4`/`0x7090` 逐字同构）。
- **证据**：§2.4 的逐表 dump。

### A-8 不得假设"`structure switch_type` 可以加字段"

- `sizeof(struct switch_type) == 0x200`，`phy_ops_store` 在 `+0x1b0`，`+0x1a0/+0x1a8` 是唯一 8 字节空位（且已被 S1 排除）。
- **证据**：`en7581_abi_check.c:126,182-186`；`switch_abi_check.c:79`。

### A-9 不得假设"`mac->type` 在 ioctl 期间稳定"

- 端口路径 `:1788` 取 `type = mac->type` 一次，`type->ioctl` 判断用这份快照；但 `sub 4/5` 的循环里每轮 `type = mac->type` 重读（`:1838`、`:1847`），并在 `!type` 时 `break`。
- sub 0 路径**不重读**：`:1794` 之后到 `:1813` 之间 `type` 不变。若后端在 ioctl 里触发 `mac->type` 变化（如 unregister），核心持有 `netdev_lock_ops`（`dev_ioctl.c:539`），但**不持有 `mac->type` 的引用计数**。
- **证据**：`switch_port.c:1788-1794`、`:1838`；`dev_ioctl.c:537-542`。

### A-10 不得假设"`-EINVAL` 是唯一可能的旧返回值"

- `mac == NULL || mac->type == NULL` → **`-1`**（`0xFFFFFFFF`），与 `type->ioctl == NULL` 的 `-EINVAL` **不同**。
- 设计若用"旧返回值 == `-EINVAL`"作为"官方未受影响"的判据，遇到 `mac->type == NULL` 场景会误判。
- **证据**：`switch_port.c:1792-1793`、`:2097-2098`。

### A-11 不得假设"官方 `net` 的 sub-10 与 sub-2 走同一条路径"

- `net 0x664a0` 走 **`sub 10`（端口隔离位图）**，`bridge2 0x2c218` 也走 **`sub 10`**，但 **`net` 的 sub 10 在主设备路径会 `-EINVAL`**（`:2169-2170`），只有端口路径有效。
- **后果**：设计的"读回"若用 sub 10 且在主设备上发起，会得到 `-EINVAL`。
- **证据**：`:1875-1885` vs `:2169-2170`；`net 0x664a0`、`bridge2 0x2c218`。

### A-12 不得把 S1 §15.1.2 的 sub 集合当作完备

- S1 的表漏掉 bridge2 的 `0x28628`(1)、`0x2867c`(6)、`0x28748`(计算)、`0x28834`(9)、`0x28874`(7)，以及 `net 0x6ad30`(11，直接调 `ifreqDataIoctl` 而非包装)。
- 真实常量集合是 **{1,2,3,6,7,8,9,10,11}**，不是 S1 的 **{1,2,3,8,10,11}**。
- **证据**：§3.3/§3.4。

---

### A-13 不得假设"官方调用者会提供 16 字节描述符"

- 官方 `net`/`bridge2` 只写 8 字节（§3.7）。`a4/a5` 位置是 `push {r0,r1,r4,lr}` 保存的 `r4` 与 `lr`。
- **后果**：若 bridge2 `0x28748` 发出 `sub == 0`，核心读到的 `a4/a5` 是**垃圾**，后端会收到不可预测的输入。设计必须让后端在 `a4/a5` 明显非法时**拒绝**（返回 `-EINVAL`），而不是拿它们去写寄存器。
- **证据**：§3.7；`switch_port.c:1809-1811`。

---

## §7 交接给设计代理的最小事实集

1. **槽签名**（不改）：`int (*ioctl)(struct switch_port *port, u32 cmd, u32 reg, u32 a4, u32 a5)`（`switch.h:379-380`）。
2. **入口**：`0x89FE` 经 `ndo_siocdevprivate`（`dev_ioctl.c:650`）；端口走 `netdev_priv`，主设备走 `ports_by_id[arg>>16]`。
3. **描述符**：16 字节 `{sub, arg, a4, a5}`；`sub=0` 时 `cmd = arg>>24`、`reg = arg & 0xffff`。
4. **不写回**：sub 0 路径 `return` 早于 `copy_to_user`；读回走 `0x89F8`。
5. **旧基线**：`type->ioctl == NULL` → `-EINVAL`；`mac->type == NULL` → `-1`。
6. **最坏前提**：sub 0 可能由 bridge2 `0x28748`（`5 - byte`）以 `byte == 5` 触发；后端必须对非 `0xB1..0xB9` 的 cmd 返回 `-EINVAL`。
7. **描述符长度**：官方只发 8 字节；`a4/a5` 在官方调用里是栈垃圾。设计调用者必须显式构造 16 字节描述符。
8. **`a4/a5` 是全新契约**：没有任何厂商实现给它们赋过语义。

---

## §8 证据清单（可复现）

| 文件 | 内容 |
|---|---|
| `/home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod/realdevice_merge/staging/wp12/switch/wp12al_evidence/thumb.py` | ARM+Thumb MOVW/MOVT 立即数普查脚本（120 个 32 位 ELF） |
| `/home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod/realdevice_merge/staging/wp12/switch/wp12al_evidence/subs.py` | 调用点 sub 提取（回溯包装实参） |
| `/home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod/realdevice_merge/staging/wp12/switch/wp12al_evidence/types3.py` | 逐后端 `switch_type` 表解析（`register_switch_type` 实参 → `+0x198`） |
| `/tmp/r1_scan/bridge2.dis` | bridge2 全反汇编 |
| `/tmp/r1_scan/net.dis` | net 全反汇编 |
| `/tmp/r1_scan/switch_vendor.dis` | 厂商 `switch.ko` 全反汇编 |
| `$R/../../rootfs/lib/modules/5.6.3/drivers/net/*.ko` | 九个官方后端 |
| `$R/switch/switch_port.c` | 冻结核心（ioctl 路径） |
| `$R/switch/switch.h` | 冻结 ABI |
| `$R/switch/switch_nl.c` | NETLINK-31 + 导出 |
| `$R/../ros-kernel/linux-6.18.60/net/core/dev_ioctl.c` | 内核 ndo 派发 |
| `$R/../ros-kernel/linux-6.18.60/net/netlink/af_netlink.c` | 广播组语义 |

**本波未做的事**：未构建、未上板、未 git、未修改任何既有文件；所有临时脚本在 `/tmp/r1_scan/`（本波新建）。
