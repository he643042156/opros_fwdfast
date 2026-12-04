# WP12W — Music handler 门控 REA 判定 + `.mem` 挂载 QEMU 实验

- 角色：子代理 M2（Part A REA 判定 / Part B QEMU 挂载实验）
- 日期：2026-12-02/03（UTC），全部工作在 ax3lab Linux 服务器完成，未接触板子
- 平台：官方 RouterOS 7.26beta7 ARM32 用户态（`net`/`parser`/`loader`/`libumsg.so`）
  + 我方 6.18.60 realdev 内核 `#140`，QEMU `-M virt`（cortex-a53，2G/2C）
- 输入：
  - `work/rootfs/nova/bin/net`（sha256 `fc7ab1e5…2c95`，1,846,012 B）
  - `work/rootfs/lib/libumsg.so`（sha256 `e8182610…5394`，579,248 B）
  - `work/rootfs/nova/bin/parser`（sha256 `7d5843e0…f9bd`，798,384 B）
  - `work/rootfs/nova/lib/console/1073741824.mem`（sha256 `77810ccc…f7e2`，2,162,712 B，mtime 2026-11-19 18:19:20，**未修改**）
  - Lever B 补丁件 `switch/mem_experiment/1073741824.mem`（sha256 `5a566ab8…0b13`）
  - 基线 initrd `/home/free/xg-ros/build/initrd-fp-p0-wp12i.cpio`（sha256 `e4a5b7ea…95bd9`）
- 授权：S-8（Lever B 挂载实验）；S-5（先 QEMU 后上板）。本波**未上板**。

---

## 0. 结论速览

| 问题 | 结论 |
|---|---|
| **A. variant 39 上 Music handler（0x40–0x54）是否注册？** | **会注册，且是无条件的**。唯一调用点 `0x25c70 bl 0x84c80` 位于 `net` 主函数 `FUN_00024cbc` 的直线路径上；全二进制内 `bl 84c80` 仅 1 次、地址字面量 0 次；块前后无任何可跳过/进入该块的分支；`FUN_00084c80` 体内 20 个 `addHandler` 调用（0x4a、0x40–0x49、0x4b–0x54）**零条件分支**。 |
| **A. 分发机制** | libumsg 通用按 key 分发：`nv::Looper::addHandler` 把 (id, handler*) 插入 `this+0x138` 的树；`dispatchMessage` 按消息里的 `u32_array_id` 查树，命中即调 handler，未命中走 vtable+0x10 未处理路径。handler 指针**不在** `.mem` 记录里，`.mem` 的 `+0x70` 只是 `0xffff<handler><program>` 声明。 |
| **A. 对 variant 39 的经验后果** | handler 已注册 ⇒ 只要 `.mem` 把 Music 菜单挂出来，命令就会真正派发进 `net` 的 Music 代码；失败发生在 Ops 层（`no such switch`）或参数校验，不会是 parser 的 `bad command name`。Part B 实测完全印证。 |
| **B. Music 菜单是否出现？** | **出现**。TAB 补全从基线的 13 项可见条目变为 31 项可见（13 项 S1 可见项 + 18 项 Music；底层 S1 子向量为 37 项 = 19 原始 + 18 追加）；机器核验 **18/18 Music、13/13 S1 PASS**。 |
| **B. 各 Music 路径行为** | `print` 一族全部成功（空输出，与无交换机实例一致）；`add/set` 一族给出**真实 schema/Ops 错误**（`Script Error: missing value(s) of argument(s) …`、`failure: no such switch`、`invalid value for argument port:`、`bad parameter chain`），基线同一路径全部 `bad command name`。 |
| **B. S1 原有菜单是否完好？** | **完好**。7 条可比命令（root/host/port/port-isolation/rule/vlan/reset-counters）逐字节相同，机器核验 0 mismatch。 |
| **B. 内核健康** | 0 Oops / 0 BUG / 0 panic；唯一 WARNING 是基线同样存在的 `packet_hook` `dev_add_pack+0x104`。 |
| **显著副发现** | `qos` 在补丁 guest 上"可用"是**前缀缩写命中新挂载的 `qos-group`**（两者输出逐字节相同），**不是** S1 的 `qos` 记录被挂载。详见 §2.5。 |

---

## 1. Part A — Handler 门控 REA 判定

### 1.1 判定：无条件注册

**调用点。** `net` 的入口胶水在 `0x1db80`，`__libc_start_main` 的 main 参数来自
`0x1dbb8` 处的字面量 `0x00024cbc`（`readelf`：`.text` VA `0x1db80`，文件偏移 `0xdb80`，
VA = 文件偏移 + `0x10000`）。主函数 `FUN_00024cbc` 内的注册块：

```
25c64: movw r0, #6216        ; malloc(0x1848)
25c68: bl   malloc
25c6c: mov  r9, r0
25c70: bl   84c80            ; <-- 构造 Music store/ops 对象并注册 0x40..0x54
25c74: str  r9, [r4, #1748]
25c78: movw r0, #2488        ; malloc(0x9b8)
25c7c: bl   malloc
25c80: mov  r9, r0
25c84: bl   1769bc           ; <-- 构造 QoS (AHolder) 对象
25c88: mov  r2, r9
25c8c: str  r9, [r4, #1752]
25c90: mov  r1, #122         ; 0x7a
25c98: bl   nv::Looper::addHandler
25ca0: mov  r1, #114         ; 0x72
25ca8: bl   nv::Looper::addHandler
25cb0: mov  r1, #115         ; 0x73
25cb8: bl   nv::Looper::addHandler
        …（0x72..0x7e 其余）
```

**无门控证据（三重）：**

1. **全局唯一性**：对整个 `net` 反汇编做 `bl 84c80` 扫描，**仅 1 处**（`0x25c70`）；
   对 `0x84c80`/`0x1769bc` 做全文件 u32 字面量扫描（按 VA 修正），**0 处**指针引用。
   即不存在"另一个调用者/函数指针表"在任何 variant 下另行注册。
2. **块前无出口**：`0x24cbc..0x25c64` 区间内**没有任何 return**（`bx lr` / `pop {…,pc}` /
   `ldm …pc` 计数为 0），因此从 main 入口出发不可能在到达该块前返回。
3. **块上无旁路**：全函数（`0x24cbc..0x28600`）仅 2 条条件分支向后越过块——`0x251d4 bne 0x28334`
   与 `0x2562c beq 0x2833c`；两者目标分别是 `add r5,r5,#1; b 0x251c8`（循环回边）与
   `str …; b 0x25820`（hasPackage 假分支汇合点）。两者都**回落到块之前**（`0x25820 < 0x25c64`），
   因此都会继续直线落入注册块。全二进制内**没有任何分支/调用从外部跳入** `0x25c64..0x25ca0`。

**`FUN_00084c80` 结构（门控不存在的最强证据）：** 函数体 `0x84c80..0x8589c` 共
20 处 `bl nv::Looper::addHandler`，handler id 依次为
`0x4a, 0x40, 0x41, 0x42, 0x43, 0x44, 0x45, 0x46, 0x47, 0x48, 0x49, 0x4b, 0x4c, 0x4d,
0x4e, 0x4f, 0x50, 0x51, 0x52, 0x53, 0x54`（0x4a + 0x40–0x49 + 0x4b–0x54，共 20 个）。
函数体内**唯一的控制转移**是 `0x85898 b 0x1c274`（第 20 个 `addHandler` 的尾调用），
**零条件分支、零提前返回**。Ghidra 语料（wp12e E3）同样记录这 20 条调用与
`/nova/store/net/music/*` 的 store 路径（qos-group、qos-dscp-map、ufdb、mfdb、rfdb、
vlan、vlan-egress-tag、vlan-ingress-trans、vlan-egress-trans、vlan-mac-based、
vlan-one2one、vlan-proto-based、shaper、port-isolation、port-leakage、policy、trunk、policer、
port-policer、policer-qos-map），可交叉印证。

**QoS 0x72..0x7e 的归属勘误：** `FUN_0001769bc` 的体是 `0x1769bc..0x176c00`
（`pop {r4,r5,r6,r7,pc}` 在 `0x176c00`），体内 **0 个 addHandler、0 个分支**——它只构造
QoS 的 `AHolder` 派生对象（逐个成员构造 string/vtable）。`0x72..0x7e` 的注册发生在
**main 内** `0x25c90` 之后。wp12e §2.2 的"`FUN_001769bc` 注册 0x72..0x7e"在**归属上略偏**
（应为"main 构造 QoS 对象后注册"），但"无条件注册"的方向正确。

### 1.2 分发机制（libumsg）

- `nv::Looper::addHandler(unsigned, Handler*)` @ `0x3911c`（libumsg，`readelf` 符号
  `_ZN2nv6Looper10addHandlerEjPNS_7HandlerE`，size `0x130`）：以 `this+0x138` 为树头、
  `this+0x148` 为 key 偏移，做 `tree_base::insert_unique`；把 id 写入 `handler+0xa4`，
  并在 `this+0x154` 的第二棵树里登记。
- `nv::Looper::dispatchMessage(nv::message&)` @ `0x3e038`（size `0x27c`）：读取消息的
  `u32_array_id`（`message::size<u32_array_id>` / `operator[]`），在 `this+0x138` 树中按 key
  查找；**命中** → `popHandlerTo(message)` 后经 handler vtable `+0x10` 调用
  (`ldr r2,[r3]; … ldr r2,[r2,#16]; blx r2`)；**未命中** → 走对象 vtable `+0x10`
  （`ldr r3,[r6]; ldr r3,[r3,#16]; blx r3`，即未处理消息路径）。
- `.mem` 记录 `+0x70` 的 `0xffff<handler><program>` 只是**声明**该菜单绑定到哪个 handler，
  记录里**没有**可执行指针；真正的 handler 指针只存在于 net 运行时通过 addHandler 建立的树里。

### 1.3 variant→Ops 映射不在此路径上

`variant 0x27/0x22/0x2e/0x2d → MediatekSwitchOps` 的工厂判定发生在
`FUN_000927ec`（调用点 `0x613d4`、`0x632d0`）与 `FUN_00067f44/0x67f7c`
（调用点 `0x67fe0/0x67ff0`、`0x68340/0x68350`、`0x68bb8`、`0x6a4d4/0x6a4e4`、`0x6b428/0x6b438`、
`0x9237c` 等），与 `0x25c70` 的 Music store 构造/注册**互不支配**。即：variant 选择的是
**Ops 后端**，不影响 Music handler 的注册。

### 1.4 对 variant 39 的经验后果

1. handler `0x40..0x54` 在 variant 39 上**确实存在于 Looper 树中**，`hasHandler(0x40..0x54)`
   为真。
2. 因此 Music 菜单一旦被 console 挂载，parser 解析通过后消息会**真正派发**到 net 的
   Music handler；可观察到的失败只可能来自：
   - parser 侧参数 schema 校验（`Script Error: missing value(s) of argument(s) …`）；
   - net 侧 Ops 层（本平台是 Mediatek 后端，Music Ops 不存在 → `failure: no such switch`）。
3. **不会**出现"菜单存在但无 handler 导致 `bad command name`"——`bad command name` 是
   parser 在**菜单解析阶段**发出的（该字符串只存在于 `parser`，`net` 中 0 次，见
   `rea/error_string_provenance.txt`），与 handler 是否注册无关。

### 1.5 与既有文档的对照

| 文档 | 原表述 | 本波判定 |
|---|---|---|
| wp12e §2.2 | "`FUN_00024cbc` 确实会**无条件**创建 Music 存储对象并通过 `FUN_00084c80` 注册 0x40..0x54" | **正确**（以反汇编逐指令复核） |
| wp12e §2.2 | "通过 `FUN_001769bc` 注册 QoS 0x72..0x7e" | 归属略偏：`FUN_001769bc` 只构造 QoS 对象；注册在 main `0x25c90` 起（结论方向不变） |
| wp12t §6 风险 1 | "那些 handler 只在 `FUN_00084c80` 里注册，而该函数**只在 MusicSwitchOps 下被调用**。variant 39 是 Mediatek 后端，所以这些 handler **不会注册**" | **前提错误**。`bl 84c80` 全二进制仅 1 处，在 main 直线路径上、无任何门控；与 Ops 选择无关。故"未注册"推论不成立。 |
| wp12t §7.3 未完成 3 | "Music handler 未注册时菜单究竟是空还是不存在，未实测" | 本波实测回答：**菜单会出现**（37 项补全），且命令派发到真实 handler（见 §2.4）。 |

---

## 2. Part B — QEMU `.mem` 挂载实验（Lever B）

### 2.1 补丁件与字节清单

补丁件 `switch/mem_experiment/1073741824.mem`（sha256 `5a566ab8…0b13`，
2,162,712 B，与原件同尺寸；manifest 39 条字段编辑）。对原件做逐字节比对，
**全文件仅 4 段、151 字节不同**，全部落在两处：

| 区段（文件偏移） | 长度 | 内容 |
|---|---|---|
| `0x0227c0..0x0227c2` + `0x0227c4` | 4 B | S1 记录 `0x400227b0` 的 `+0x10`：`0x4003a158 → 0x401f9000`；`+0x14`：`0x0000004c → 0x00000094` |
| `0x1f9000..0x1f9087` + `0x1f9089..0x1f9093` | 147 B | 新子向量 37×u32（S1 原 19 + S3 的 18 个 Music 记录），首项 `0x40093dd4`（debug），末项 `0x40023a10`（unicast-fdb） |

- 原文件 `0x1f9000..0x1f9093` 为**全零空闲区**（该段 148 字节内非零字节 0 个），
  且原文件中**没有任何 u32 字面量**指向 `0x401f9000..0x401f9094`（0 处）——写入不覆盖任何既有数据。
- 对齐 u32 差异字：`0x227c0, 0x227c4, 0x1f9000..0x1f9090`（39 个），与"只做追加 + 改两个字段"完全一致。
- **18 个 Music 记录全部满足挂载谓词**：`flags=0x20008200`（含容器位 `0x8000`）且
  `mark>>16 == 0xffff`（`0xffff4x14`）。逐项（名称 @VA flags mark）：
  `acl@0x40024c30 ffff5014`、`dscp-qos-map@0x400247f0 ffff4b14`、`dscp-to-dscp@0x40024768 ffff4b14`、
  `egress-vlan-tag@0x40024080 ffff4414`、`egress-vlan-translation@0x400242a0 ffff4614`、
  `ingress-port-policer@0x40024e58 ffff5314`、`ingress-vlan-translation@0x40024190 ffff4514`、
  `mac-based-vlan@0x400243b0 ffff4714`、`multicast-fdb@0x40023d40 ffff4114`、
  `one2one-vlan-switching@0x400244c0 ffff4814`、`policer-qos-map@0x40024f68 ffff5414`、
  `port-leakage@0x40024b20 ffff4f14`、`protocol-based-vlan@0x400245d0 ffff4914`、
  `qos-group@0x40023c30 ffff4c14`、`reserved-fdb@0x40023e50 ffff4214`、
  `shaper@0x40024900 ffff4d14`、`trunk@0x40023b20 ffff5114`、`unicast-fdb@0x40023a10 ffff4014`。

### 2.2 initrd 构建（newc 字节级替换）

- 工具：`tools/wp12w_patch_initrd.py`（新写的 newc 解析/重写器：解析全部条目、
  只替换目标成员 payload 并重写其 `filesize` 字段，断言条目数不变、其余条目逐字节相同）。
- 命令：`wp12w_patch_initrd.py initrd-fp-p0-wp12i.cpio <patched.mem> <dst.cpio> ros/nova/lib/console/1073741824.mem`
- 输出：`entries=1565 target=ros/nova/lib/console/1073741824.mem old_size=2162712 new_size=2162712 wrote … changed_entries=1`
- 产物：`/home/free/xg-ros/build/wp12w/initrd-fp-p0-wp12w.cpio`
  （sha256 `56e2bcb9…49984`，110,077,900 B，与 wp12i 同尺寸）。
- **与 wp12i 的 diff = 4 段 / 151 字节**，位置 `0x5994470..0x5994473`、`0x5b6acb0..0x5b6ad43`；
  该 initrd 内该成员 payload 起始 `0x5971cb0`，故差值恰好等于 `.mem` 内的
  `0x227c0` 与 `0x1f9000` 两组偏移——**除这 151 字节外 wp12w initrd 与 wp12i 逐字节相同**。
- 未触碰 `/srv/tftp`；未触碰 Boot #22 wp12n initrd（`initrd-fp-p0-wp12n-boot22.cpio` mtime 保持 12-02 22:05）。

### 2.3 启动配置

- 内核 `#140`：`arch/arm64/boot/Image.gz` sha256 `14d27265…2e73`
- DTB：`virt-qemu-2g2c.dtb` sha256 `7c1859f6…4d14`
- bootargs 来自 `bootargs.qemu`（`ros.elf=/nova/bin/loader ros.keepinit=1
  ros.insmod=/packet_hook.ko,/xt_misc.ko ros.boardname=xg-040g-md …`）
- 启动器：新文件 `qemu-xg/wp12w_run.sh`（不修改 `run.sh`），带内核/DTB/initrd 三重
  sha256 身份校验。端口与 m3b（8890/8891/8894）、wp12n（9890/9891/9893/9894/13222）错开：
  **补丁实例** SSH 9884 / REST 9880 / telnet 9883 / WinBox 9881 / dbgsh 14222；
  **基线实例**（未修补 wp12i）SSH 9874 / dbgsh 14224。
- 两实例内核/DTB/bootargs/insmod 完全相同，**唯一变量是 initrd 里的 `.mem`**。
- guest 内 `sha256sum /ros/nova/lib/console/1073741824.mem` 经 dbgsh 复核：
  补丁实例 `5a566ab8…0b13`，基线 `77810ccc…f7e2`——**补丁确实生效**。
- 完整启动记录见 `qemu/wp12w_launch_record.txt`。

### 2.4 测试矩阵结果

采集方式：交互式 SSH pty，单会话逐条命令 + `:put "__B<i>__"/"__E<i>__"` 哨兵归属；
每条命令独立发送，失败不会中断后续命令。证据 JSON 见 `cli/`。

#### (1) 菜单是否出现 —— **出现**

`/interface ethernet switch` 后按 Tab 的补全列表：

- **补丁实例 31 项可见**：`acl, dscp-qos-map, dscp-to-dscp, egress-vlan-tag,
  egress-vlan-translation, host, ingress-port-policer, ingress-vlan-translation,
  mac-based-vlan, multicast-fdb, one2one-vlan-switching, policer-qos-map, port,
  port-isolation, port-leakage, protocol-based-vlan, qos-group, reserved-fdb, rule,
  shaper, trunk, unicast-fdb, vlan, edit, export, find, print, reset, reset-counters,
  set, unset`（终端换行折叠已按去空白复原；底层 S1 子向量 37 项，其中
  `debug/get/qos/l3hw-settings/prbs/recursive-print` 等仍按基线规则不出现在补全中）
- **基线实例 13 项可见**：`host, port, port-isolation, rule, vlan, edit, export, find,
  print, reset, reset-counters, set, unset`
- 机器核验（`tools/wp12w_verify_completion_sets.py`）：补丁 **18/18 Music + 13/13 S1**，
  基线 **0/18 Music + 13/13 S1**，`RESULT: PASS`（`cli/wp12w_completion_sets_check.txt`）。
- 注：S1 记录里的 `qos`、`l3hw-settings`、`prbs` **不在**补全列表——它们不满足
  容器位+mark 谓词（`qos` flags `0x0000c220`、`l3hw-settings` `0x0040c238`、
  `prbs` `0x20004288`，均无 `0x8000` 容器位），与基线行为一致。

#### (2) 各 Music 路径行为

| 命令 | 补丁实例 | 基线实例 |
|---|---|---|
| `acl print` | 空输出（成功） | `bad command name acl (line 1 column 28)` |
| `unicast-fdb print` | 空输出（成功） | `bad command name unicast-fdb …` |
| `egress-vlan-tag print` | 空输出（成功） | `bad command name egress-vlan-tag …` |
| `vlan print`（S1 vlan 先匹配） | 空输出 | 空输出（相同） |
| `acl add` | **`failure: no such switch (/interface/ethernet/switch/acl/add; line 1)`** | `bad command name acl …` |
| `acl add chain=forward` | **`bad parameter chain (line 1 column 49)`** | `bad command name acl …` |
| `unicast-fdb add` | `Script Error: missing value(s) of argument(s) mac-address port (…/unicast-fdb/add; line 1)` | `bad command name unicast-fdb …` |
| `unicast-fdb add mac-address=00:11:22:33:44:55 port=ether1` | **`invalid value for argument port:`** | `bad command name unicast-fdb …` |
| `egress-vlan-tag add` | `Script Error: missing value(s) of argument(s) vlan-id (…; line 1)` | `bad command name egress-vlan-tag …` |
| `egress-vlan-tag add vlan-id=10` | **`failure: no such switch (…/egress-vlan-tag/add; line 1)`** | `bad command name egress-vlan-tag …` |
| `acl set numbers=0` | `no such item (…/acl/set; line 1)` | `bad command name acl …` |
| `multicast-fdb add` | `Script Error: missing value(s) of argument(s) address ports …` | `bad command name multicast-fdb …` |
| `reserved-fdb add` | `… argument(s) mac-address …` | `bad command name reserved-fdb …` |
| `egress-vlan-translation add` | `… argument(s) ports …` | `bad command name …` |
| `ingress-vlan-translation add` | `… argument(s) ports …` | `bad command name …` |
| `mac-based-vlan add` | `… argument(s) src-mac-address …` | `bad command name …` |
| `protocol-based-vlan add` | `… argument(s) ports …` | `bad command name …` |
| `one2one-vlan-switching add` | `… argument(s) dst-port …` | `bad command name …` |
| `shaper add` | `… argument(s) port …` | `bad command name shaper …` |
| `trunk add` | `… argument(s) member-ports …` | `bad command name trunk …` |
| `ingress-port-policer add` | `… argument(s) port rate …` | `bad command name …` |
| `port-leakage add` | **`failure: no such switch (…/port-leakage/add; line 1)`** | `bad command name port-leakage …` |

**归因（关键）**：`no such switch`、`missing value(s) of argument(s)`、`bad parameter`、
`no such item` 等字符串的来源已逐一二进制核验（`rea/error_string_provenance.txt`）：

- `bad command name` **只存在于 `parser`**（1 次，文件偏移 `0xb3a4b`；`net` 中 0 次）；
- `no such switch` **只存在于 `net`**（1 次，文件偏移 `0x17b6c5`；`parser`/`loader` 中 0 次）；
- `no such item`、`missing value(s) of argument(s)` 只在 `parser`。

因此：补丁实例上的 `failure: no such switch` 是 **net 内 Music handler 真正执行后**
在 Ops 层发出的；`Script Error: missing value(s)…` 是 parser 依据 handler 注册的
参数 schema 做的校验。两者都证明**命令已派发进真实 Music 代码**，与 Part A 判定一致；
基线在 parser 阶段即失败，未到达 net。

#### (3) 原 S1 菜单回归 —— **完好**

| 命令 | 补丁实例 | 基线 | 判定 |
|---|---|---|---|
| `switch print` | 空 | 空 | 相同 |
| `host print` | 空 | 空 | 相同 |
| `port print` | 空 | 空 | 相同 |
| `port-isolation print` | 空 | 空 | 相同 |
| `rule print` | 空 | 空 | 相同 |
| `vlan print` | 空 | 空 | 相同 |
| `reset-counters numbers=0` | `no such item (…/reset-counters; line 1)` | 同左 | 相同 |

机器核验：7 条可比命令 **0 mismatch**（`cli/wp12w_s1_identity_check.txt`）。
另：`l3hw-settings print`、`prbs print` 在**两个实例上都是** `bad command name`——
这是基线既有行为（两项不满足挂载谓词），与补丁无关。

#### (4) 内核健康 —— **干净**

| 项 | 补丁实例 | 基线实例 |
|---|---|---|
| Oops | 0 | 0 |
| `BUG:` | 0 | 0 |
| Kernel panic | 0 | 0 |
| WARNING | 1（`dev_add_pack+0x104/0x148`，packet_hook.ko，基线同样存在） | 1（相同） |
| `console db not patched (open failed)` | 1（compat_init 既有回退，基线相同） | 1（相同） |

串口日志：`serial/wp12w_patched_console_final.log`（337,354 B）、
`serial/wp12w_base_console_final.log`（147,997 B）；启动横幅 `MikroTik RouterOS 7.26beta7`，
CLI 正常。**补丁未引入任何新警告或 oops。**

### 2.5 副发现：`qos` 是 `qos-group` 的前缀缩写

补丁实例上 `qos print` 输出：

```
Flags: I - INVALID
Columns: NAME, PRIORITY, DROP-PRECEDENCE
#   NAME    PRIORITY  DROP-PRECEDENCE
;;; no switch
0 I group1         0  green
```

**这不是 S1 `qos` 记录（`0x4003eca4`，flags `0x0000c220`，`+0x24=0x402028a0`，非容器）被挂载**，
而是 console 的**前缀缩写匹配**命中了新挂载的 `qos-group`：

- `qos print` 与 `qos-group print` 输出**逐字节相同**（`cli/wp12w_qos_vs_qosgroup.json`，`identical: True`）；
- `qos map print`/`qos settings print`/`qos tx-manager print` 均报 `bad command name map/settings/tx-manager`——
  说明解析到的是 `qos-group`（其子项只有 add/disable/edit/enable/export/find/get/print/
  recursive-print/remove/reset/set/unset，无 map/settings/tx-manager）；
- 前缀匹配在其他菜单上同样成立：`vla print`→vlan、`ho print`→host、`pri print` →
  `bad parameter print`（`pri` 命中 `print`）。
- 基线实例上 `qos print` 仍为 `bad command name qos`（无 `qos-group` 可缩写）。

**结论**：`qos` 行为变化是挂载的 console 侧副作用，与 S1 的 qos 记录及数据面无关，
不应作为"S1 qos 扩展页被激活"的证据。

---

## 3. 阻塞项、限制与如实声明

1. **SSH 认证速率限制（已规避）**：对 guest 快速重复建立 SSH 连接会返回
   `sshpass` rc=5 / `Permission denied`（即使口令正确）。本波改为**单会话多命令 +
   哨兵归属 + 重试**采集，所有矩阵数据均来自 rc=0 的会话；早期 `matrix1/matrix2`
   中含 rc=5/len=0 的空洞（`cli/wp12w_matrix{1,2}_raw.json`），已由
   `wp12w_s1_matrix_*.json`、`wp12w_task_*.json`、`wp12w_patched_attr3.json` 等
   重采数据取代；报告只采用重采数据。
2. **`compat_init` console-db patch 打不上**（`console db not patched (open failed)`）：
   其 `DB_MAGIC=0x6ac7676e` 与实际文件头（原件 `0x6afecd21`）不符，属**基线既有问题**，
   与本次实验无关；用户态回退到 `/ros/nova/lib/console/` 下的真实 bundle `.mem`，
   因此本次"替换 `.mem`"路线不受影响（已用 dbgsh 的 sha256 复核生效）。
3. **未上板**（S-5：QEMU 先行）。本波结论只覆盖 console 挂载与命令派发；
   **Music 数据面不工作**（Ops 层 `no such switch` 即证据），这属于预期——
   variant 39 是 Mediatek 后端，改 net 的 variant→Ops 映射超出 S-8 授权。
4. 证据 07（wp12t）"QEMU 探针未驱动到命令"的限制已被本波解除：补丁 guest 的 CLI
   可通过 SSH 9884 完整驱动（见 §2.4）。
5. 前缀缩写是 RouterOS console 的通用行为，本波只在 `/interface ethernet switch`
   家族内做了样例验证（`vla/ho/pri/qos`），未做全树普查。

---

## 4. 交付物与哈希

- 本文件：`switch/wp12w_music_handler_gate_and_mem_mount.md`
- 证据目录：`switch/mem_mount_evidence/`
  - `rea/`：net 主函数注册块、`FUN_00084c80` 全反汇编、循环/hasPackage 分支目标、
    libumsg addHandler/dispatchMessage 反汇编、错误字符串来源、两个二进制的 sha256
  - `cli/`：补全列表（补丁/基线）、S1 回归矩阵 JSON、任务矩阵 JSON、qos 前缀证据、
    机器核验脚本输出、`raw_batches/` 原始批采集
  - `qemu/`：启动记录（含完整 cmdline 与身份哈希）、initrd diff、`.mem` diff、
    启动健康检查、manifest
  - `serial/`：两个实例的最终串口日志
  - `tools/`：`wp12w_patch_initrd.py`、`wp12w_cli_session.py`、`wp12w_clipty.py`、
    `wp12w_cli_exec.py`、`wp12w_verify_completion_sets.py`、`wp12w_run.sh`
- 哈希清单：`switch/SHA256SUMS.wp12w_mem_mount`

关键身份哈希：

| 对象 | sha256 |
|---|---|
| 官方 `net` | `fc7ab1e5a2ac23ad363a9239bd15ca71440932f12adda264653d894be9029c95` |
| 官方 `libumsg.so` | `e8182610977e056e1328df4811cf35da2a3ad6e4b841c82069103cd919de5394` |
| 官方 `parser` | `7d5843e05fd384c5847a5d16e69bc2ba6a136a5f46f206bd193a0a4fd05df9bd` |
| 原始 `.mem`（未修改） | `77810cccfd0b19d0a9d3e808de12cf4d2096296185898d178613968bd542f7e2` |
| Lever B 补丁 `.mem` | `5a566ab8d959db12f317ed55a3b80462d2e18b94ac044a50f45b2f7619200b13` |
| 基线 initrd（wp12i） | `e4a5b7ea7f2de47f887ac565b0a9c2303f5a533cda2122c30810d4dc79159bd9` |
| 实验 initrd（wp12w） | `56e2bcb96016f15d0ecdb765613d424237ed6ce7c1f0ae06edf6d57e19724984` |
| 内核 `#140` Image.gz | `14d272659463982a4a84d2da1a46055e3d69b9bcdd88dd1bd61848d057e92e73` |
| DTB | `7c1859f68ea7ea73b70d207f0d8b630ec03554ceec5218d3190d0fdc2e049d14` |

---

## 5. 对既有结论的影响与建议

1. **wp12t §6 风险 1 应撤回**：其"Music handler 只在 MusicSwitchOps 下注册、variant 39
   不注册"的前提与反汇编不符；"未绑定 handler 表现为空/不存在"的未实测问题已由
   §2.4 回答（菜单出现、命令派发到真实 handler、Ops 层拒绝）。
2. **wp12e §2.2 维持**（方向正确），仅需把 QoS 注册的归属从 `FUN_001769bc` 修正为
   "main `0x25c90` 起（在 `FUN_001769bc` 构造 QoS 对象之后）"。
3. **挂载层结论**：Music 菜单缺失的根因是 **console 数据层的选表/挂载**，不是 handler
   未注册。Lever B（把 18 项追加进 S1 子向量）可在 QEMU 中稳定复现"菜单出现 + 命令派发"。
4. **后续若追求数据面**：需改 net 的 variant→Ops 映射（把 Mediatek 映射到含 Music Ops
   的后端），超出 S-8；且必须重新评估对 S1 现有 6 菜单的回归风险。本波**不建议**直接上板
   做 Lever B（S-5/S-8：当前只授权到 QEMU 验证）。
5. `.mem` 的 `0x1f9000` 空闲区只够本方案用一次；若后续编辑复用它，会与本补丁静默重叠
   （wp12t 已记录该限制，本波再次确认原文件该段为全零、无引用）。
