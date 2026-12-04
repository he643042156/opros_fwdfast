# WP12 cls_fw C3a/C3b 厂商对齐 patch notes

- 日期：2026-11-30
- 状态：**只出 patch，不上树、不构建、不上板**。本文件与 patch 放在
  `$W/realdevice_merge/staging/wp12/cls_fw/`；`$W/cls_fw/` 下源码未改动。
- 授权：用户 2026-11-30 常设规则——“后续碰到冻结模块冲突问题，一律按照向
  RouterOS 官方二进制对齐为准处理”。本 patch 属 R-03 忠实性例外，逐处附
  7.26 厂商证据，豁免条目见 §3。
- 路径变量：`$R=/home/free/xg-040g-md/fwdfast_rea`，`$W=$R/work/fwdfast_kmod`，
  `K6=$R/ros-kernel/linux-6.18.60-realdev`。

## 0. 产物与基线哈希

| 项 | 值 |
|---|---|
| patch | `$W/realdevice_merge/staging/wp12/cls_fw/cls_fw_c3.patch` |
| patch sha256 | `4fc8ae625e1f57ecea4bf3229ede368620ba32d04d65f70264ae7ee96d1a7ab5` |
| patch 行数 | 316 行（unified diff，11 个 hunk，仅 `cls_fw/cls_fw.c`） |
| 基线源 | `$W/cls_fw/cls_fw.c`，sha256 `8218f279577da9fe657238d3ac8b81ba40f21f81f9bea24b534e8fd88190f0a9`，579 行 |
| 打后源 | 708 行，sha256 `2571efbb6c4a4d3b00640b37f56e053973d3378a6beb69a8da2b6e9d851b17cc` |
| 生成方式 | `cp` 原文件到临时目录后编辑，`diff -u` 生成；服务器上 `patch -p1` 已对临时副本 dry-run + 实打并 `cmp` 验证 |
| 应用路径 | 在 `$W` 下 `patch -p1 < realdevice_merge/staging/wp12/cls_fw/cls_fw_c3.patch` |

依据文档：`ENGINE_PORT_DESIGN.md` 条目 C3a/C3b；`CONTRACT_ENGINE_726.md`
§2.5.1/§2.5.2/§2.5.2.1/§2.5.2.2 与 §4-a；`wpA_sec2_imq_classifiers.md` §2.2/§2.2.5。

## 1. Patch 分块说明（四处对齐 + 支撑性改动）

### 1.1 ① `fw_lockless_classify` 导出与规范原型

**改动**：去掉 `static`；原型从私有 `u64 *res` 改为
`void fw_lockless_classify(struct sk_buff *, void *arg,
struct ll_classify_result *res)`；函数后加 `EXPORT_SYMBOL(fw_lockless_classify);`；
删除文件内私有 `fp_lockless_classify_t` typedef，改为
`#include <linux/ros_fastpath.h>` + 本文件 `extern dev_lockless_classify_t
dev_lockless_classify;`。

**证据**：

- `CF726:0x1008a0`（init_module）：`dev_lockless_classify = fw_lockless_classify`；
  `CF726:0x1008d0`（cleanup_module）：只 `unregister_tcf_proto_ops`。
- `KO726:cls_fw.ko`（`$R/work/rootfs/lib/modules/5.6.3/net/sched/cls_fw.ko`，
  sha256 `fa2e6ada34cfc2557bdd0da7036b3274ad4d8931db94cb8f8d3f3e823f2c1331`，
  与 CF726 语料 target sha256 一致）：
  - `fw_lockless_classify` 为 **GLOBAL FUNC**，84 字节，`.text+0x88`；
  - `__ksymtab` 仅 0xc 字节一项；`.rela__ksymtab` 三条
    `R_AARCH64_PREL32`：value=`fw_lockless_classify`、name=`__kstrtab_...`（偏移 0）、
    namespace=`__kstrtabns_...`（偏移 0x15）；
  - `__ksymtab_strings` = `fw_lockless_classify\0\0`，namespace 为空；
  - 该符号在 `__ksymtab`（非 `__ksymtab_gpl`）分区 → 对应 `EXPORT_SYMBOL`。
- `KO726:imq.ko` 符号表第 81 项：`UND fw_lockless_classify`；第 68 项：
  `UND linear_lockless_classify`（直接引用，加载顺序 cls_linear → cls_fw → imq）。
- K6 支持：`include/linux/ros_fastpath.h` 定义 `dev_lockless_classify_t`
  （16B `ll_classify_result` 参数）；`include/net/sch_generic.h` 定义
  `struct ll_classify_result`；`net/sched/sch_generic.c` 定义并
  `EXPORT_SYMBOL_GPL(dev_lockless_classify)`；`net/core/dev.c` 的 C2 补丁在
  `__dev_queue_xmit` 中调用该指针。

**6.18 适配**：`<linux/ros_fastpath.h>` 当前由另一 agent 的 C1.patch 改为
**有意不声明 `dev_lockless_classify` 对象**（冻结基线源用 vendor `u64*` 原型
重声明，C 不允许冲突声明）。本 patch 的源码已改用规范原型，因此在 cls_fw.c
内自行声明该对象；这样无论 C1 是“头文件带 extern”的旧版还是“头文件不带
extern”的新版，都能编译。若构建树尚未包含 C1 的 `ll_classify_result`，编译会
报未知类型——这属于前置未满足，不是本 patch 的错误（见 §4.1）。

**独立回退**：删除 `EXPORT_SYMBOL` 并恢复 `static` 即可让 imq.ko 无法解析该
符号；但 ②/③ 的字段改动仍在。实际回退以整 patch 回退为主（见 §4.6）。

### 1.2 ② `res[1]` 返回 qdisc（filter+0x20），不是 `res.class`

**改动**：`fw_lockless_classify` 命中时写
`res->classid = READ_ONCE(f->classid); res->qdisc = rcu_dereference(f->qdisc);`；
不再写 `f->res.class`。`fw_delete`/`fw_destroy` 摘链后按
`classid=0 → smp_wmb() → qdisc=NULL` 顺序清字段。

**证据**：

- `CF726:0x100398`：`plVar3[3]`（filter+0x18）→ `*param_3`（res[0]），
  `plVar3[4]`（filter+0x20）→ `param_3[1]`（res[1]）。遍历只比较
  `f->id`（filter+0x10），不检查 classid。
- `CONTRACT` §2.5.1：`ll_classify_result { u32 classid; u32 pad;
  struct Qdisc *qdisc; }`，res[1]=qdisc 只被 imq 消费；`__dev_xmit_skb`
  只用 classid。
- `CF726:0x1004f0`（fw_delete）：摘链后 `*(u32*)(f+3)=0`（classid）、
  `DataSynchronizationBarrier(3,2,0)`（dsb st）、`f[4]=0`（qdisc）、
  `kfree_call_rcu(f+0x28, 0x28)`；**不撤** `q->lockless_classify_arg`。
- `CF726:0x10066c`（fw_destroy）：对每个 filter 同样先清 classid、屏障、清
  qdisc，再 `kfree_call_rcu`。

**6.18 适配**：本 port 保留 `tcf_exts`/`rcu_work` 生命周期（见 1.4 尾部字段），
所以清字段后仍走 `tcf_exts_get_net()`/`tcf_queue_work()`/`__fw_delete_filter()`；
`tcf_queue_work()` 是 `queue_rcu_work()`，提供与 vendor `kfree_rcu` 等价的
RCU 宽限延迟。`res->pad` 不写：调用方按 `ll_classify_result` 契约整结构清零，
与 vendor 写 8 字节 `f[3]`（classid + filter 的 +0x1c 空洞，恒 0）等价。

### 1.3 ③ filter 布局：+0x18=classid、+0x20=qdisc；`fw_change` 捕获 qdisc

**改动**：

- `struct fw_filter` 改为 7.26 前缀：
  `+0x00 next / +0x08 pprev / +0x10 id / +0x14 hole / +0x18 classid /
  +0x1c hole / +0x20 qdisc`，后接 6.18-only 尾部
  `tcf_result / ifindex / tcf_exts / tp / rcu_work`；两个 `u32 __hole` 固定
  厂商字节偏移，`static_assert` 校验 id/classid/qdisc 偏移。
- `fw_change` 创建与更新路径都写 `f->qdisc = tcf_block_q(tp->chain->block)`
  （更新路径为 `rcu_assign_pointer(fnew->qdisc, ...)`，并复制 `f->classid`）。
- `fw_set_parms` 把 `TCA_FW_CLASSID` 写入 `f->classid`（同时镜像到
  `f->res.classid`，保留普通 tc locked 路径）。
- lockless 只读 `f->classid`/`f->qdisc`；`ifindex` 不再参与 lockless 结果。

**证据**：

- `CF726:0x100730`：`plVar3[2] = param_5`（filter+0x10=handle）、
  `*(u32*)(plVar3[3]) = tb[1]+4`（filter+0x18=classid）、
  `plVar3[4] = *(block+0x40)`（filter+0x20=qdisc）；随后按 hash 插入。
- `CF726:0x100398` 读同一组偏移（见 ②）。
- `CONTRACT` §2.5.2 数据结构表；`wpA_sec2` §2.2.1/§2.2.5 偏差 2/3。
- `KO726:cls_fw.ko` 的 `.rodata`（0x60=6×0x10）：array[0]=0、
  array[1]={type=NLA_U32(3)}、array[2..5]=0，证明 7.26 策略只认
  `TCA_FW_CLASSID`；这也是 §4.4 mask 尾字段的依据。

**6.18 适配**：`fw_filter` 尾部保留 `struct tcf_result res`、`int ifindex`、
`tcf_exts`、`tp`、`rcu_work`，普通 tc 的 mask/indev/actions/bind_class 路径
不变；`pprev` 是 vendor O(1) 摘链槽，本 patch 保留现有链表遍历，因此该槽
仅作布局占位（kzalloc 清零，不读不写）。7.26 的 `rcu_head`（+0x28）位置被
6.18 尾部占用，因为 port 继续用 `rcu_work` 做 exts 清理；这是明确的 6.18
适配，不影响 lockless 读的两个字段。所有访问用字段名，偏移只出现在注释和
`static_assert` 中。

### 1.4 ④ imq 全局头特判与发布/撤回语义

**改动**：

- `fw_change` 在 `tp->root == NULL` 时先取 `q = tcf_block_q(tp->chain->block)`；
  若 `q` 非空且 `strncmp(qdisc_dev(q)->name, "imq", 3) == 0`，`head =
  &fw_default_head`，否则按原逻辑 `kzalloc` 私有 head。
- `fw_default_head` 保持 `static`，7.26 `.bss[0]`/`DAT_001008e0`，注释按
  CONTRACT 命名；`fw_lockless_classify(arg == NULL)` 回落到同一对象。
- `fw_destroy`：`head == &fw_default_head` 时**直接返回**，不 free、不撤 arg；
  只有私有 head 才 `fw_retract_arg()` + 逐桶清理 + `kfree_rcu(head, rcu)`。
- `fw_publish_arg(tp, head)` 从“仅新建 head 时”移到 head 选择之后，**每次
  change 都重发**；`fw_delete` 不撤 arg，撤回只发生在私有 head 的 destroy。
- 支撑改动：`struct fw_head` 调整为 `rcu / ht[512] / mask(6.18 tail)`，
  `static_assert(offsetof(ht) == 0x10)`，使 vendor 前缀 0x1010 与 7.26 `.bss`
  一致；`init_fw()` 把全局 head 的 6.18-only mask 置为 `0xFFFFFFFF`，否则
  `fw_set_parms()` 会拒绝 RouterOS net 下发的 classid-only filter。

**证据**：

- `CF726:0x100730`：`strncmp((char*)**(q+0x58), "imq", 3)`；命中时
  `puVar6 = &DAT_001008e0`，否则 `kmem_cache_alloc`；`*(q+0x100) = puVar6`
  在 head 选择之后无条件执行（每次 change 都发布）。
- `CF726:0x10066c`：`if (root == NULL || root == &DAT_001008e0) return;`；
  非全局 head 才 `q->lockless_classify_arg = NULL` 并逐桶释放。
- `CF726:0x100398`：`head = arg ? arg : &DAT_001008e0`。
- `CONTRACT` §2.5.2.1 与 §4-a；`wpA_sec2` §2.2.4。
- `KO726:cls_fw.ko`：`.bss` = 0x1010（rcu 0x10 + ht 512×8）；Ghidra
  `DAT_001008e0` 即 `.text` 结束后紧随的 `.bss` 首字节。
- DESIGN C3b 验收：“以 imq 开头的 qdisc 上 fw_change 后
  `q->lockless_classify_arg == &fw_default_head`”；本 patch 对 imq qdisc 也
  发布（与 vendor 一致），父任务所述“仅非 imq 设备”按“egress 消费/撤回只
  发生在非 imq 私有 head”落实：发布无条件，撤回仅私有 head。

**6.18 适配**：`qdisc_dev(q)->name` 字段访问；`q == NULL`（shared block，
`tcf_block_q()` WARN 后返回 NULL）时退回私有 head，vendor 在该处是
`BUG_ON(block->index != 0)`；shared block 的正式拒绝属 DESIGN C3a 第 8 项，
不在本次四处内（见 §5）。`fw_default_head` 因 6.18 mask 尾字段 sizeof 为
0x1018，但 vendor 前缀 `rcu+ht` 的 0x1010 字节一致；7.26 用户态不可见。

## 2. 证据索引

| 证据 ID | 位置/路径 | 证明 |
|---|---|---|
| CF726:0x100310 | `$R/work/pseudocode/lib__modules__5.6.3__net__sched__cls_fw/functions/0x100310.c` | fw_hash（本次未改，context） |
| CF726:0x10032c | 同上 `0x10032c.c` | locked classify：id 匹配 + classid 非零；class=0 |
| CF726:0x100398 | 同上 `0x100398.c` | lockless：arg=NULL→全局头；res[0]=filter+0x18，res[1]=filter+0x20 |
| CF726:0x1004f0 | 同上 `0x1004f0.c` | delete：摘链、classid=0、dsb st、qdisc=0、kfree_rcu；不撤 arg |
| CF726:0x10066c | 同上 `0x10066c.c` | destroy：全局头早退；非全局撤 arg 并清 classid/qdisc |
| CF726:0x100730 | 同上 `0x100730.c` | change：filter+0x10/+0x18/+0x20；imq 特判；q+0x100 发布 |
| CF726:0x1008a0/0x1008d0 | 同上 `0x1008a0.c`/`0x1008d0.c` | init 装 dev_lockless_classify；cleanup 只注销 ops |
| KO726 cls_fw.ko | `$R/work/rootfs/lib/modules/5.6.3/net/sched/cls_fw.ko`（sha256 `fa2e6ada…`） | `__ksymtab` 一项、namespace 空、`.bss` 0x1010、`.rodata` 策略 |
| KO726 imq.ko | `$R/work/rootfs/lib/modules/5.6.3/drivers/net/imq.ko` | `UND fw_lockless_classify` / `UND linear_lockless_classify` |
| K6 头/符号 | `$K6/include/linux/ros_fastpath.h`、`include/net/sch_generic.h`、`net/sched/sch_generic.c`、`net/core/dev.c` | `dev_lockless_classify_t`、`ll_classify_result`、`EXPORT_SYMBOL_GPL`、C2 调用点 |
| CONTRACT | `doc/20261130_0336-vendor-engine-port-plan/CONTRACT_ENGINE_726.md` | §2.5.1/§2.5.2/§2.5.2.1/§2.5.2.2、§4-a |
| DESIGN | 同目录 `ENGINE_PORT_DESIGN.md` | C3a/C3b 条目、验收与回退 |
| 规划证据 | 同目录 `wpA_sec2_imq_classifiers.md` | §2.2.1 布局、§2.2.4 全局头、§2.2.5 偏差 1–4 |

## 3. 豁免条目（R-03 忠实性例外格式）

### 3.1 豁免理由

- 用户 2026-11-30 常设规则：冻结模块出现冲突时，一律向 RouterOS 官方
  7.26beta7 二进制对齐。
- 逐处厂商证据：① `KO726 __ksymtab`（非 GPL，namespace 空）+ `imq.ko UND` +
  `CF726:0x1008a0`；② `CF726:0x100398`（res[1]=filter+0x20）+
  `0x1004f0/0x10066c` 清字段顺序；③ `CF726:0x100730`（+0x10 id、+0x18
  classid、+0x20 qdisc）与 `0x100398` 读取偏移；④ `CF726:0x100730`
  （imq strncmp + `DAT_001008e0` + q+0x100）与 `0x10066c`（全局头早退）。
- 冻结模块清单编号：cls_fw 属 R-03 通用架构/协议模块；本 patch 不改
  `$W/cls_fw/` 现源，只以独立 diff 交付，待 15 模块 verify 后再应用。

### 3.2 影响面

- **imq 的 NULL-arg 消费者**：`imq.ko` 在 type0 分类调用
  `fw_lockless_classify(skb, NULL, &res)`；本 patch 后该调用查
  `fw_default_head`，并得到 `res.classid`/`res.qdisc`（此前 res[1] 是
  `res.class`，queue tree 数据面零命中/错 qdisc）。
- **`__dev_queue_xmit` egress 分类路径**：非 imq qdisc 上 fw_change 发布的
  `q->lockless_classify_arg` 仍指向其私有 head；返回 classid 给
  `__dev_xmit_skb`，未命中直接 xmit；发布改为每次 change 重发。
- **net 的 queue tree 下发**：官方 net 通过 RTM_NEWTFILTER 在 imq 的 HTB
  block 上装 fw filter；filter->qdisc 捕获该 HTB，imq 入队使用它。
- **普通 tc 路径**：mask/indev/actions/bind_class 的 6.18 尾部保留；
  locked `fw_classify` 仍返回 `tcf_result`（class 绑定保留），仅新增
  `classid` 字段镜像。共享 block、hash 函数、handle 回退等 7.26 偏差
  不在本次四处内（§5）。
- **ABI**：`struct fw_filter`/`fw_head` 为模块私有；导出符号仅
  `fw_lockless_classify`，原型改为规范 16B 结果类型；`dev_lockless_classify`
  仍由内核导出（GPL），cls_fw 为 GPL 模块，合规。

### 3.3 验证

- 构建后静态检查：
  - `readelf -sW cls_fw.ko | grep fw_lockless_classify` → GLOBAL FUNC；
  - `readelf -SW cls_fw.ko` → 存在 `__ksymtab`（0xc），且该符号不在
    `__ksymtab_gpl`；`readelf -x __ksymtab_strings` 含
    `fw_lockless_classify\0\0`（namespace 空）；`readelf -rW` 的
    `__ksymtab` 三条 PREL32 指向函数/名字/空 namespace；
  - `modinfo cls_fw.ko` license/vermagic 正确；`Module.symvers` 含
    `fw_lockless_classify`；`nm -u imq.ko` 的 UND 在 insmod 时可解析；
  - 编译期 `static_assert` 校验 `fw_head.ht=+0x10`、
    `fw_filter.id/classid/qdisc=+0x10/+0x18/+0x20`。
- 板上冒烟（由主 agent 在 15 模块 verify 后执行）：
  - `tc filter add dev imqN parent 1: protocol all prio 1 fw classid 1:2`
    成功；`tc -s filter show dev imqN` 可见 handle=mark12、classid；
  - `fw_change` 后 `q->lockless_classify_arg == &fw_default_head`（可用
    临时 kprobe/调试打印确认；DESIGN C3b 验收）；
  - `fw_lockless_classify(skb, NULL, res)` 能命中全局表（queue tree 打流）；
  - filter 删除/ qdisc 销毁后全局头仍可用，无 UAF/Oops；
  - 非 imq qdisc 的 egress fw 过滤回归（发布/撤回、未命中直发）；
  - 回归清单：`TC-QUEUE-TREE`、`IT-FW-01`，并跑 `TC-QUEUE-SIMPLE` 确认
    非回归；dmesg 0 Oops/BUG/panic。
- 回退：模块不部署即无影响；整 patch `patch -R` 即恢复原源。

## 4. 应用与验证方案

### 4.1 前置依赖（硬性）

1. 另一 agent 的 15 模块重建/verify **已完成**（其 verify 门要求冻结源零改，
   本 patch 在 verify 之后才可上树）。
2. K6 树已落地 WP-B B1（`skb->okfn`/`layer7seen`）、WP-C C1（`ll_classify_result`、
   `Qdisc_ops.dump_stats_ext/enqueue_classified`）、C2（`__dev_queue_xmit`
   分类路径）；`include/linux/ros_fastpath.h` 提供 `dev_lockless_classify_t`
   （该头是否声明对象均可，本 patch 在 cls_fw.c 内自带 canonical extern）。
   检查：
   ```bash
   grep -n "struct ll_classify_result" $K/include/net/sch_generic.h
   grep -n "typedef void (\*dev_lockless_classify_t)" $K/include/linux/ros_fastpath.h
   grep -n "dev_lockless_classify" $K/net/sched/sch_generic.c $K/net/core/dev.c
   ```
3. 构建树与工具链与 `build_all.sh` 一致；`$W/cls_fw/Makefile` 仍为
   `obj-m := cls_fw.o` + `ccflags-y := -I$(src)/../include`，无需改 Makefile。

### 4.2 应用顺序

1. 等 15 模块 verify 结束、工作树干净；
2. `cd $W && patch -p1 --dry-run < realdevice_merge/staging/wp12/cls_fw/cls_fw_c3.patch`；
3. 实打 `patch -p1 < ...`；`git` 禁用（R-09），改动留工作树供主 agent 审核；
4. 重建 cls_fw；若 imq 也同时重建，先 cls_linear、再 cls_fw、最后 imq，
   或给 imq 传 `KBUILD_EXTRA_SYMBOLS="$W/cls_fw/Module.symvers
   $W/cls_linear/Module.symvers"`；
5. 部署/上板由主 agent 按既有 WP12 流程执行。

### 4.3 standalone 构建命令

```bash
W=/home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod
K=${KDIR:-/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev}
T=${TOOLCHAIN:-/home/free/xg-040g-md/src/ponwrt/staging_dir/toolchain-aarch64_cortex-a53_gcc-14.4.0_musl}
export PATH=$T/bin:$PATH STAGING_DIR=$T

make -C "$K" M=$W/cls_fw ARCH=arm64 \
     CROSS_COMPILE=aarch64-openwrt-linux-musl- modules
```

说明：`build_all.sh` 默认 `KDIR=$R/ros-kernel/linux-6.18.60`（不带
`-realdev`）；集成时沿用 build_all 的同一棵树即可，用 `KDIR=` 覆盖。首次
编译重点看：`static_assert` 全过、modpost 无 `dev_lockless_classify`/
`fw_lockless_classify` 的 undefined、`Module.symvers` 生成成功。

### 4.4 构建后检查

```bash
KO=$W/cls_fw/cls_fw.ko
readelf -sW  $KO | grep -E "fw_lockless_classify"
readelf -SW  $KO | grep -E "__ksymtab"
readelf -rW  $KO | grep -A5 "__ksymtab"
readelf -x   $KO | grep -A3 "ksymtab_strings"
modinfo $KO | grep -E "license|vermagic"
grep fw_lockless_classify $W/cls_fw/Module.symvers
```

期望：`fw_lockless_classify` 为 GLOBAL FUNC；`__ksymtab` 0xc 且无对应
`__ksymtab_gpl` 条目；ksymtab 字符串表含 `fw_lockless_classify\0\0`；
`Module.symvers` 有该符号（供 imq 链接）。

### 4.5 板上验证（摘要）

见 §3.3。补充：确认 `tc filter show` 的 tcm_handle 等于 12-bit mark
（`(skb->mark>>12)&0xfff`），这是 lockless 表查找键；若官方 net 下发
handle=0 且被本 port 的 `handle==0→classid` 旧兼容路径改写，会出现
id/classid 不一致（见 §5 的 P-03/U3 残留项）。

### 4.6 回退

- 整 patch：`cd $W && patch -R -p1 < .../cls_fw_c3.patch`，重建 cls_fw；
- ④ 可单独中和：恢复 `fw_change` 的无条件 `kzalloc` 与 `fw_destroy` 的
  非早退逻辑（回退 ④ 只失去 imq queue tree 数据面，egress 路径仍可用，
  配置面不受影响——DESIGN C3b 回退说明）；
- ②/③ 与 ① 结构耦合（imq 依赖导出符号与 qdisc 结果），不建议只回退
  其中一处；实际以整 patch 为单位回退。

## 5. 待证清单与本次未覆盖的 C3a 偏差

### 5.1 待证（引 CONTRACT P 编号）

| ID | 内容 | 本 patch 处置 | 验证 |
|---|---|---|---|
| P-25 | 板上 fw filter 实际落地状态（`tc -s filter`），以及官方 net 的 filter 是否挂在 imq qdisc、是否走全局头分支 | 代码内 `待证 P-25` 标记（fw_change imq 分支）；静态证据高置信 | 板上 `tc -s filter show dev imqN`；kprobe/调试计数确认全局头命中；queue tree 打流 |
| P-03 / U3 | fw `tcm_handle` 来源（U3 已闭环为 mark12）；本 port 仍保留 `handle==0 → classid` 旧兼容（C3a 偏差 6，未在四处内） | 保留原逻辑；官方 net 正常应下发 mark handle，不触发 | `tc -s filter` 观察 handle；若出现 0 再评估删除/`#ifdef` 隔离 |
| P-05 | queue tree 用 type0 imq 还是目标接口 ifindex | imq 分支按 7.26 证据实现；若 net 实际走别的类型/路径，本分支不会被触发 | 板上 queue tree 打流 + imq 钩子计数 |
| P-06 | 嵌套队列 attr1=0xffffffff 私有 state 可达性 | 与 fw 无关（linear 项）；queue tree 若含嵌套需一并验证 | 仅当验收含嵌套队列；补 REA/打流 |
| P-20 | `Qdisc_ops` ext/enq 绝对偏移（C1 布局） | 本 patch 不直接使用这些槽，但依赖 C1 头已落地 | 首次编译 `pahole/static_assert`（仅验证，不写死偏移） |

### 5.2 本次未覆盖的 C3a 偏差（保留原状，后续如获授权再改）

依据 `CONTRACT` §2.5.2.2 与 `wpA_sec2` §2.2.5：

| # | 偏差 | 现状/影响 | 建议 |
|---:|---|---|---|
| 5 | `fw_hash` 仍是 `x ^ x>>16 ^ x>>8 % 512`，非 vendor `(id^id>>9^id>>18^id>>27)&0x1ff` | 插入与查找一致，功能正确，仅桶分布不同 | 若要求逐位一致，后续单独 patch |
| 6 | `handle==0` 时用 classid 顶替 | 官方 net 正常下发 mark handle 时不触发；若触发会与 lockless 的 mark 查找键不一致 | 关联 P-03/U3；板上观察后决定删除或 `#ifdef` 隔离 |
| 7 | policy 仍接受 mask/indev、仍注册 `bind_class`、locked 路径返回 `tcf_result.class` | 官方 net 只发 classid，不影响 queue tree；但非 imq 普通 tc 仍可用旧功能 | vendor 模式如启用，再按 C3a 第 5/7 项裁剪 |
| 8 | shared block 未拒绝 | `tcf_block_q()` WARN 后返回 NULL，本 patch 退回私有 head；vendor `BUG_ON(block->index!=0)` | 若 RouterOS 不涉 shared block，保持；否则后续加 `-EOPNOTSUPP` |

其他 6.18-only 适配（均已在 patch 注释中说明）：`fw_head` 的 mask 尾字段与
`init_fw` 的 `0xFFFFFFFF` 初始化；`fw_filter` 尾部保留 `tcf_result`/
`ifindex`/`exts`/`tp`/`rcu_work`；`pprev` 仅布局；`fw_change` 保留 6.18
update 路径；`cleanup_module` 清 `dev_lockless_classify`（vendor 不清，
本 port 为防悬空指针保留）；删除用 `rcu_work` 而非 `kfree_rcu(f, rcu)`。
这些不改变 7.26 的 `id/classid/qdisc` 三元组与 lockless 结果。

## 6. 冻结/合规声明

- 未修改 `$W/cls_fw/` 下任何文件；patch 基于临时副本生成，服务器临时副本
  已 `dry-run` + 实打 + `cmp` 验证。
- 未构建、未上板、未访问 `/srv/tftp`、`/home/free/real`，未 ping 板卡。
- 未修改 K6、共享脚本、其它 agent 的 staging 目录（`wp12/kernel/`、
  `wp12/cls_linear/`、`wp12/imq/`）。
- 未做任何 git 操作（R-09）；证据链按 R-10 可溯源。
- 本文件与 patch 是 `wp12/cls_fw/` 下仅有的新增产物。
