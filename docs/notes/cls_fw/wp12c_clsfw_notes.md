# WP12c cls_fw C3v2 官方二进制对齐 patch notes

- 日期：2026-11-30
- 状态：**只生成 patch + 临时副本构建验证**。`$W/cls_fw/cls_fw.c` 未改动
  （仍是 C3，sha256 `2571efbb…`）；未上板、未访问串口/relay/.lock，未改
  `$K`、`/srv/tftp`，未做 git commit/push。
- 授权：用户 2026-11-30 常设规则——“如果有冻结模块和 RouterOS 官方二进制
  实现冲突时，以官方二进制实现为准，允许对冻结模块进行修订”。本 patch 属
  R-03 忠实性例外（每 hunk 附 7.26 厂商证据，豁免条目见 §3）。
- 语言：交付物按 S-2 使用中文。
- 路径变量：`$R=/home/free/xg-040g-md/fwdfast_rea`，
  `$W=$R/work/fwdfast_kmod`，
  `$K=$R/ros-kernel/linux-6.18.60-realdev`。

## 0. 产物与哈希

| 项 | 值 |
|---|---|
| 全量 patch（冻结基线 → C3v2） | `$W/realdevice_merge/staging/wp12/cls_fw/cls_fw_c3_v2.patch` |
| 全量 patch sha256 | `7535ddc08b264350ed1d8c49d40fcad9ea5d8e765399e6ef822fe366771dc6ba` |
| 全量 patch 规模 | 424 行，13 个 hunk，仅 `cls_fw/cls_fw.c` |
| 增量 patch（C3 → C3v2） | `$W/realdevice_merge/staging/wp12/cls_fw/cls_fw_c3_to_v2.patch` |
| 增量 patch sha256 | `0bed26b4f43b657e4b8ac71dc76fdb1f352f5f259d2417939230fad672434579` |
| 增量 patch 规模 | 126 行，5 个 hunk，仅 `cls_fw/cls_fw.c` |
| 冻结基线源 | `8218f279577da9fe657238d3ac8b81ba40f21f81f9bea24b534e8fd88190f0a9`，579 行 |
| C3 源（当前 `$W`） | `2571efbb6c4a4d3b00640b37f56e053973d3378a6beb69a8da2b6e9d851b17cc`，708 行 |
| C3v2 源（临时副本） | `9fba2861714b9339a2416e651d4ba0a9b2c03aaebc4bd44ec2d3ffc3d38f3ee1`，746 行 |
| C3v2 临时构建 `.ko` | `/tmp/wp12c_clsfw_test/build/cls_fw.ko`，116904 B，sha256 `8c3c20d4259ef626a71d6ef3a4f860811c4f76f630bf5b2ecb4b88f30f748d18` |
| 厂商对照 `.ko` | `$R/work/rootfs/lib/modules/5.6.3/net/sched/cls_fw.ko`，sha256 `fa2e6ada34cfc2557bdd0da7036b3274ad4d8931db94cb8f8d3f3e823f2c1331` |

C3v2 相对 C3 只含 C3a 偏差 5（`fw_hash`）、6（`handle==0 → classid`）的行为
对齐，以及 `fw_walk`/`fw_dump` 的厂商行为注释（不改行为）。C3 已有四处
（`fw_lockless_classify` 导出/原型、`res[1]=qdisc`、`fw_filter` 布局、
imq 全局头/发布）保持原样。

## 1. 逐 hunk 说明与 7.26 证据

### 1.1 H1：`fw_hash` 改为厂商公式（C3a 偏差 5）

**改动**（`static u32 fw_hash(u32 handle)`）：

```c
return (handle ^ (handle >> 9) ^ (handle >> 18) ^ (handle >> 27)) &
       (HTSIZE - 1);
static_assert(HTSIZE == 512);
```

删除上游 `handle ^= handle >> 16; handle ^= handle >> 8; handle % HTSIZE`。

**证据 `CF726:0x100310`**（Ghidra 语料
`$R/work/pseudocode/lib__modules__5.6.3__net__sched__cls_fw/functions/0x100310.c`；
`KO726` `.text+0x0`，aarch64 指令逐条）：

```
53097c01  lsr  w1, w0, #9
12002002  and  w2, w0, #0x1ff
4a404821  eor  w1, w1, w0, lsr #18
4a406c40  eor  w0, w2, w0, lsr #27
12002021  and  w1, w1, #0x1ff
4a000020  eor  w0, w1, w0
d65f03c0  ret
```

反编译表达为
`((((handle >> 9) & 0x7fffff) ^ (handle >> 18)) & 0x1ff) ^ (handle & 0x1ff) ^ (handle >> 27)`。

**等价性证明**：

- 对 u32，`(handle >> 9)` 只有 23 位，故 `& 0x7fffff` 是恒等；汇编也把它
  优化掉了。
- 只有结果的 bit 0..8 保留。三项分别贡献：
  `(handle >> 9)` 的 bit0..8 = handle 的 bit9..17；
  `(handle >> 18)` 的 bit0..8 = handle 的 bit18..26；
  `handle` 的 bit0..8 = handle 的 bit0..8；
  `(handle >> 27)` 为 5 位（≤0x1f），落在 bit0..4。
- 因此与紧凑 XOR 折叠
  `(handle ^ (handle>>9) ^ (handle>>18) ^ (handle>>27)) & 0x1ff`
  逐位相同。
- 已用主机 C 程序对 **全部 2^32 个 u32 输入穷举验证**（4.9 s）：
  `form_a == form_b for all 4294967296 values`。
- 12 位 RouterOS key（0..0xfff）上，旧 hash 与新 hash 有 **3840/4096** 个
  桶不同，例：`0x100→0x100/0x101`、`0x200→0x001/0x002`、
  `0x201→0x000/0x003`、`0xfff→0x1f8/0x1f0`（左厂商/右旧）。
  `HTSIZE=512` 固定为厂商 `&0x1ff`；`static_assert(HTSIZE == 512)` 防止
  将来桶数变化时静默破坏对齐。

**影响路径**：`fw_change` 安装、`fw_classify`/`fw_lockless_classify`/
`fw_get` 查找、`fw_delete` 摘链全部经由本函数；改动后与官方二进制同桶。

### 1.2 H2：`fw_change` 无 `TCA_OPTIONS` 时返回 `-EINVAL`

**改动**：删除上游 6.18 “old method” 成功分支（`!opt` 且无 handle 时
`return 0`），改为：

```c
if (!opt)
	return -EINVAL;
```

**证据 `CF726:0x100730`**（`KO726` `.text+0x420` 起）：

```
0x420: f94008a2  ldr  x2, [x5, #16]     ; opt = tca[TCA_OPTIONS]
0x438: b5000102  cbnz x2, 0x458
0x43c: 128002b5  mov  w21, #0xffffffea  ; -EINVAL
0x440: ... ret
```

`opt == NULL` 直接 `-EINVAL`；厂商没有 5.6 上游的 `!opt → 0` 分支。官方
`net` 的 RTM_NEWTFILTER 始终携带 `TCA_OPTIONS`（内含 `TCA_FW_CLASSID`，
见 `$R/work/pseudocode_user/nova__bin__net/functions/0x934dc.c`、
`0x978dc.c`），因此该改动只影响“无 classid 的第三方 tc add”这类请求，
使其与 7.26 一样失败。`fw_classify` 的 old-method 分支保留（不影响本
路径，且不属于本次 C3a 偏差 5/6）。

### 1.3 H3：`fw_change` 原样保存 handle，并要求 `TCA_FW_CLASSID`

**改动**：删除

```c
if (!handle) {
	...
	if (!tb[TCA_FW_CLASSID])
		return -EINVAL;
	handle = nla_get_u32(tb[TCA_FW_CLASSID]);
}
```

改为在创建路径要求 CLASSID 存在：

```c
if (!tb[TCA_FW_CLASSID])
	return -EINVAL;
```

`f->id = handle;` 保持不变（原样存 `tcm_handle`）。

**证据 `CF726:0x100730`**（`KO726` `.text+0x420` 起，指令 + 反编译）：

```
0x458: f94000c0  ldr  x0, [x6]        ; *arg
0x460: b5fffee0  cbnz x0, 0x43c       ; *arg != NULL -> -EINVAL（厂商不支持 update）
0x494: f94027e0  ldr  x0, [sp, #72]   ; tb[TCA_FW_CLASSID]
0x498: b4fffd20  cbz  x0, 0x43c       ; 缺失 -> -EINVAL
0x4c0: b9001278  str  w24, [x19, #16] ; f->id = handle（原样，无 handle==0 回退）
0x4c4: b9400400  ldr  w0, [x0, #4]    ; nla_get_u32(TCA_FW_CLASSID)
0x4c8: b9001a60  str  w0, [x19, #24]  ; f->classid = classid
```

Ghidra `0x100730.c` 同样显示 `*(undefined4 *)(plVar3 + 2) = param_5;` 与
`local_28 != 0` 的 CLASSID 必需检查。C3v2 编译后的 `fw_change` 也在创建
路径保留了该检查（`ldr x0,[sp,#120]; cbz → mov w28,#0xffffffea`），且
`f->id` 的写入是 `str w20,[x24,#16]`，无 handle==0 分支。

**边界**：官方 net 下发的 handle 是 12-bit mark 值（≥1，U3 已闭环），本
测试路径不依赖 handle=0；但冻结对齐要求 handle=0 也按官方行为作为合法
键保存。update 路径（`f != NULL`）仍保留 6.18 语义（厂商不支持 update），
列入 §3.4 豁免。

### 1.4 H4：`fw_walk` 增加厂商行为注释（不改行为）

**改动**：函数前增加注释，说明厂商 `fw_walk` 只遍历 512 个桶，绝不为
`f == NULL` 调用 `arg->fn()`；板上看到的 `FILTER handle=0 kind=fw` 来自
`cls_api` 的 tcf_proto 节点，不是本 walk。

**证据 `CF726:0x10044c`**（`KO726` `.text+0x13c`）：

```
0x14c: f9400401  ldr  x1, [x0, #8]    ; head = tp->root
0x178: 91004035  add  x21, x1, #0x10  ; &head->ht[0]
0x17c: d2820200  mov  x0, #0x1010
0x180: 8b000034  add  x20, x1, x0     ; head + 0x1010（512 桶上界）
0x184: f94002a1  ldr  x1, [x21]       ; f = ht[h]
0x188: b50000a1  cbnz x1, 0x19c       ; NULL 桶直接跳过
0x1b8: f9400e63  ldr  x3, [x19, #24]  ; arg->fn
0x1c0: aa1603e0  mov  x0, x22         ; tp
0x1c8: d63f0060  blr  x3              ; fn(tp, f, arg)，f 恒非 NULL
```

函数内没有任何 `fn(tp, NULL, arg)` 调用。6.18 上游
`$K/net/sched/cls_fw.c:359` 的 `fw_walk` 同样只遍历桶、只对真实 filter
调用 `tc_cls_stats_dump()`（本 port C3 的 walk 与此一致）。

### 1.5 H5：`fw_dump` 增加 `fh == NULL` 行为注释（不改行为）

**改动**：在 `if (f == NULL) return skb->len;` 前增加注释。

**证据 `CF726:0x100588`**（`KO726` `.text+0x278`）：

```
0x278: b5000062  cbnz x2, 0x284   ; fh != NULL -> 正常 dump
0x27c: b9407860  ldr  w0, [x3, #120] ; skb->len
0x280: d65f03c0  ret              ; 不写 tcm_handle，不产生 TCA_OPTIONS
```

即厂商 `fw_dump(fh == NULL)` 立即返回 `skb->len`，不会输出 dummy
`handle=0` 节点。C3/C3v2 的早退行为与之一致。

## 2. 板上 `FILTER handle=0 kind=fw` 的来源（结论）

**结论：该行不是 filter，也不是 `fw_walk`/`fw_dump` 产生；它是 `cls_api`
在 dump 每个 `tcf_proto` 时发送的“tp 节点”消息。**

证据链：

1. `$K/net/sched/cls_api.c:2813 tcf_chain_dump()` 在遍历每个 `tcf_proto`
   时，若 `cb->args[1] == 0`，先调用
   `tcf_fill_node(..., fh = NULL, ...)`（`cls_api.c:2841`），然后才调用
   `tp->ops->walk()`。
2. `tcf_fill_node()`（`cls_api.c:2065`）对 `fh == NULL`：
   - `cls_api.c:2092` 放入 `TCA_KIND = tp->ops->kind`（即 `"fw"`）；
   - `cls_api.c:2094` 放入 `TCA_CHAIN`；
   - `cls_api.c:2096-2097` 将 `tcm_handle = 0`；
   - `cls_api.c:2106-2110` 的 `tp->ops->dump()` 只在 `fh != NULL` 的
     `else` 分支调用，`fh == NULL` 时根本不会进入 `fw_dump`。
   因此该消息天然是 `handle=0`、只有 kind/chain、无 `TCA_OPTIONS`。
3. 厂商 `fw_walk`（§1.4）不调用 `fn(tp, NULL)`；厂商 `fw_dump`
   （§1.5）对 `f == NULL` 直接返回，也不会写 handle。故 dummy 节点与
   `cls_fw` 无关。
4. 板上原始 dump 与之一致：
   `staging/wp12/board5_diag/03_netlink/01_trees_dump.txt:1497-1504`：
   每个 qdisc（eth3/imq2/imq3）先有一条
   `FILTER dev=… handle=0 parent=… prio=1 proto=0300 kind=fw`（无
   options），随后才是真实 filter（`handle=0:3`/`0:4` 且带
   `TCA_OPTIONS=… TCA_FW_CLASSID`）。
5. 清理后残留（`04_after_cleanup_dump.txt:1373` 仅 imq2 一条 handle=0）
   与“共享全局 imq 表 + `fw_delete` 的 `*last` 扫描”一致：imq2/imq3 的
   fw filter 都插在同一个 `fw_default_head`，`fw_delete`（厂商
   `CF726:0x1004f0` 同样扫描 head+0x10..+0x1010）在删 imq2 filter 时
   仍能看到 imq3 的 filter，于是 `*last=false`，imq2 的 tcf_proto 以空
   proto 形式保留；删 imq3 的最后一条时表已空，imq3 的 proto 被销毁。
   结果正是“只有 imq2 残留一条 handle=0 节点”。该行为是厂商共享表设计
   的既有语义，不是 C3v2 引入的缺陷（此解释与板上两条 dump 一致，属
   推断，未上板做 kprobe 追踪）。
6. **判别性证据**：如果 handle=0 行是共享 `fw_default_head` 里的一条
   filter，它应当像真实 filter 0:3/0:4 一样**同时**出现在 imq2 和 imq3
   的 dump 中；但清理后它只在 imq2 出现、imq3 没有。这证明它是 imq2
   自己的 **tcf_proto 节点**（每 qdisc 一条、在 walk 之前发送），而不是
   filter 或共享表成员。结合第 2 点（`tcf_fill_node(fh=NULL)` 根本不调用
   `tp->ops->dump`），可排除本 port `fw_dump` 的早退分支参与生成该行。

因此 `fw_walk`/`fw_dump` **不需要**为消除该行做任何行为改动；C3v2 仅
以注释固化厂商证据，防止后续有人误加“root 节点 dump”。

## 3. 豁免条目（S-1 / R-03 忠实性例外格式）

### 3.1 豁免理由

- 用户 2026-11-30 常设规则：冻结模块与 RouterOS 官方 7.26beta7 二进制
  冲突时，以官方二进制为准，允许修订。
- 逐 hunk 证据：
  - H1 `CF726:0x100310`（`fw_hash` 六条 aarch64 指令 + 反编译表达式）；
  - H2/H3 `CF726:0x100730`（`opt==NULL → -EINVAL`、`*arg!=NULL →
    -EINVAL`、`tb[TCA_FW_CLASSID]` 必需、`f->id = handle` 原样）；
  - H4 `CF726:0x10044c`（只遍历 512 桶，无 root 调用）；
  - H5 `CF726:0x100588`（`fh==NULL` 立即返回 skb->len）。
- 对应 CONTRACT 偏差编号：C3a 第 5 项（hash）、第 6 项（handle 回退），
  以及 `wp12c_a1_rea_diagnosis.md` §2.1.1/§2.1.7/§3.3 的整改建议 1、2。

### 3.2 影响面

- **hash 桶分布**：改为厂商公式后，所有 `fw_change` 安装的 filter 与
  `fw_classify`/`fw_lockless_classify`/`fw_get`/`fw_delete` 使用同一新
  hash，模块内自洽；官方 net 安装的 mark filter 与 imq 查询同桶。外部
  若有人按旧 hash 直接读 `fw_default_head->ht[]`（当前无此消费者）会
  看到不同桶；本模块未导出该表。
- **handle 语义**：仅影响 `tcm_handle==0` 的 fw filter 与“未给 handle 的
  第三方 tc add”。官方 net 始终给出 mark handle（12-bit，≥1），不受
  影响；`tc filter add … fw classid X:Y`（不带 handle）现在会以
  `id=0` 安装，和 7.26 一致，而不是用 classid 顶替。
- **无 options 的 change**：`!opt` 从“成功但不安装”改为 `-EINVAL`，
  与官方二进制一致；官方 net 不受影响。普通第三方 tc 的 old-method
  用法会失败（预期）。
- **walk/dump**：注释 only，零行为变化。
- **保留的 6.18 适配**（不在本次修改内）：见 §3.4。ABI 无变化：导出符号
  仍只有 `fw_lockless_classify`，`struct fw_head`/`fw_filter` 为模块私有。
- **回退安全**：两个 patch 均可 `patch -R` 反向应用；整 patch 回退即恢复
  C3（增量）或冻结基线（全量），不涉及内核树。

### 3.3 验证

- **hash 等价性**：主机 C 程序穷举全部 2^32 u32，`form_a == form_b`；
  12-bit key 上旧/新 hash 有 3840/4096 桶不同（与诊断报告一致）。
- **编译验证**：
  - 临时副本 `/tmp/wp12c_clsfw_test/`，用
    `$K` + `aarch64-openwrt-linux-musl-gcc-14.4.0` 构建，`make rc=0`；
  - 编译期 `static_assert` 全过（`fw_head.ht=+0x10`、
    `fw_filter.id/classid/qdisc=+0x10/+0x18/+0x20`、`HTSIZE==512`）；
  - `readelf -sW cls_fw.ko`：`fw_lockless_classify` 为 GLOBAL FUNC
    （92 B）；`readelf -SW`：`__ksymtab` 0xc、`__ksymtab_strings` 0x16；
    `.rela__ksymtab` 三条 `R_AARCH64_PREL32`（函数/名字/空 namespace）；
  - `Module.symvers`：`fw_lockless_classify  cls_fw  EXPORT_SYMBOL`；
  - `modinfo`：`license: GPL`、`alias: net-cls-fw`、
    `vermagic: 6.18.60 SMP mod_unload aarch64`；
  - 构建告警 `no previous prototype for 'fw_lockless_classify'` 与
    `modpost: missing MODULE_DESCRIPTION` 均为既有现象（C3 的
    `$W/cls_fw/cls_fw.ko` 的 modinfo 同样没有 description），非本 patch
    引入。
- **patch 验证**：
  - `cls_fw_c3_v2.patch` 对冻结基线 `patch -p1 --dry-run` + 实打后
    `cmp` 等于 C3v2；`patch -R --dry-run` 通过；
  - `cls_fw_c3_to_v2.patch` 对 C3 同样 dry-run + 实打 + `cmp` + 反向
    dry-run 通过；
  - 链式验证：基线 + 已发布的 `cls_fw_c3.patch` == C3（`2571efbb…`），
    再 + `cls_fw_c3_to_v2.patch` == C3v2（`9fba2861…`）。
- **上板验证（待主 agent 在授权 boot 内执行）**：
  - `tc -s filter show dev imqN`：真实 filter 的 handle 为 12-bit mark、
    classid 正确；每个 tp 仍有一条 handle=0 的 tp 节点（正常，见 §2）；
  - queue tree 打流：imq type0 命中 `fw_default_head`，HTB class 计数
    增长；hash 改动后安装/查询同桶；
  - `tc filter add … fw classid X:Y`（无 handle）安装后 `tcm_handle=0`，
    与 7.26 行为一致；
  - 回归：`TC-QUEUE-TREE`、`TC-QUEUE-SIMPLE`（cls_linear 不受影响）、
    egress fw 过滤、filter 删除/qdisc 销毁无 UAF/Oops。

### 3.4 本次保留的 6.18 偏差（明确豁免，不在 C3v2 内）

| # | 保留行为 | 厂商行为 | 理由/影响 |
|---|---|---|---|
| D3 | `fw_change` 支持 update（`f != NULL`） | `CF726:0x100730` 在 `*arg != NULL` 时 `-EINVAL`（`0x458-0x460`） | 保留 6.18 标准 tc 的 change 能力；官方 net 用 CREATE\|EXCL，不触发；不影响 queue tree |
| D4 | `fw_dump` 追加 indev/mask/actions/stats | 厂商只 dump `TCA_FW_CLASSID`（`0x100588`） | 官方 net 不发 indev/mask/actions，dump 结果仍只有 classid；保留普通 tc 功能 |
| D5 | `fw_classify` 保留 old-method/indev/exts | 厂商无这些路径 | 只影响普通 tc 锁路径；imq lockless 路径不受影响 |
| D6 | policy 接受 `TCA_FW_MASK`/`TCA_FW_INDEV`、注册 `bind_class` | 厂商 policy 只有 CLASSID | 全局头 mask=0xffffffff 放行；官方 net 不发 |
| D7 | shared block 未拒绝，退回私有 head | 厂商 `BUG_ON(block->index != 0)` | RouterOS 不涉 shared block；避免把 6.18 正常用法 BUG 掉 |

以上偏差均为 6.18 兼容性保留，已在 C3 notes 中记录；C3v2 不扩大也不缩小
其范围。

## 4. 应用与回退

```bash
# 场景 A：当前 $W/cls_fw/cls_fw.c 仍是 C3（2571efbb…）
cd $W && patch -p1 < realdevice_merge/staging/wp12/cls_fw/cls_fw_c3_to_v2.patch

# 场景 B：从冻结基线（8218f279…）一次性到 C3v2
cd $W && patch -p1 < realdevice_merge/staging/wp12/cls_fw/cls_fw_c3_v2.patch

# 回退
cd $W && patch -R -p1 < realdevice_merge/staging/wp12/cls_fw/cls_fw_c3_to_v2.patch
# 或整 patch 反向（按实际应用的 patch 选择）
```

应用后重建：

```bash
T=/home/free/xg-040g-md/src/ponwrt/staging_dir/toolchain-aarch64_cortex-a53_gcc-14.4.0_musl
export PATH=$T/bin:$PATH STAGING_DIR=$T
make -C $K M=$W/cls_fw ARCH=arm64 CROSS_COMPILE=aarch64-openwrt-linux-musl- modules
```

**注意**：本任务按要求未覆盖 `$W/cls_fw/cls_fw.c`；全部编辑/构建均在
`/tmp/wp12c_clsfw_test/` 临时副本完成。

## 5. 合规声明

- 未修改 `$W/cls_fw/` 下任何文件（源仍为 C3 `2571efbb…`）；patch 与
  notes 是 `staging/wp12/cls_fw/` 下新增产物。
- 未修改 `$K`、`/srv/tftp`、initrd；未运行 git commit/push。
- 未访问板卡 192.168.50.136、串口、relay、`.lock`；未上板。
- 构建在 `ax3lab` 的 `/tmp` 临时目录进行，未安装到系统路径。
- 证据路径：
  - `$R/work/pseudocode/lib__modules__5.6.3__net__sched__cls_fw/functions/0x100310.c`、
    `0x10044c.c`、`0x100588.c`、`0x100730.c`
  - `$R/work/rootfs/lib/modules/5.6.3/net/sched/cls_fw.ko`
  - `$K/net/sched/cls_api.c:2065/2092/2096/2813/2841`
  - `$K/net/sched/cls_fw.c:359`（上游 walk 对照）
  - `staging/wp12/board5_diag/03_netlink/01_trees_dump.txt:1497-1504`
  - `staging/wp12/board5_diag/03_netlink/04_after_cleanup_dump.txt:1373`
  - `staging/wp12/board5_diag/wp12_board5_diag_report.md:131,200`
