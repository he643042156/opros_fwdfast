# WP12 cls_linear 移植笔记（源码阶段，不编译）

- 日期：2026-11-30
- 目标：把 RouterOS 7.26beta7 的 `net/sched/cls_linear.ko`（sha256
  `a6efb87274f081d12b3d0406b43fbb51c41338b07b10e437e4b796d99168a2cd`）
  按 `CONTRACT_ENGINE_726.md` §2.5.3 的字段级契约移植成 Linux 6.18.60 模块源码。
- 本阶段只写源码：未编译、未上板、未改 K6、未改共享脚本、未做 git 操作。
- 行为真值：CL726 语料（7.26 `cls_linear.ko` REA）> GPL 7.25.1 结构源；
  与契约冲突处按 CONTRACT §4 的裁决。

## 1. 产出文件

| 文件 | 说明 |
|---|---|
| `$W/cls_linear/cls_linear.c` | 完整模块源码（tcf_proto_ops 全回调 + 2 个全局 state + lockless 查找 + cache/timer/RCU） |
| `$W/cls_linear/Makefile` | 按 `$W/cls_fw/Makefile` 样板，`obj-m := cls_linear.o` |
| 本文件 | 设计决策/证据/待证/编译预备 |

`$W=/home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod`；
`CL726=$R/work/pseudocode/lib__modules__5.6.3__net__sched__cls_linear/functions/`；
`$R=/home/free/xg-040g-md/fwdfast_rea`。

## 2. 结构体与尺寸（static_assert 已写入源码）

| 结构体 | 尺寸 | 关键偏移 | 证据 |
|---|---:|---|---|
| `linear_key` | 0x50 | +0x00 iif、+0x04 oif、+0x08/09 required 标志、+0x0a proto、+0x0c/+0x1c src/srcmask、+0x2c/+0x3c dst/dstmask、+0x4c mark12 | CONTRACT §2.5.3.2；sec1 §3.3；CL726:0x1005c0 的扫描条件；attr4 线上 0x50（CONTRACT §4-c，`OBJ:0x931cc`@0x93358） |
| `linear_filter` | 0xb0 | +0x00 rcu、+0x10 rb_node、+0x28 list、+0x38 dead、+0x48 handle、+0x4c key、+0x9c vendor 空洞、+0xa0 classid、+0xa8 qdisc | CL726:0x100f58 / 0x100e20 / 0x100a74；CONTRACT §2.5.3.1 |
| `linear_cache` | 0x28 | +0x10 generation、+0x14 seed、+0x18 hash_size、+0x20 hash | CL726:0x100ce8 / 0x100458；CONTRACT §2.5.3.1 |
| `linear_cache_entry` | 0x40 | +0x00 lock、+0x04 generation、+0x08 key[11]、+0x38 filter | CL726:0x1005c0；CONTRACT §2.5.3.1 |
| `linear_state` | 0x90 | +0x00 is_global、+0x08 rcu、+0x18 rb_root、+0x20 filters、+0x30 dead、+0x40 lock、+0x44 rule_count、+0x48/4c/50 约束计数、+0x58 cache、+0x60 last_invalidate、+0x68 timer | CONTRACT §2.5.3.1；`KO726 .bss=0x120`=2×0x90 |

说明：`linear_filter` 的 +0x9c..+0x9f 是 vendor 在 0x50 键与 classid 之间的 4 字节空洞；
源码用显式 `u32 pad` 固定该偏移，static_assert 会阻止布局漂移。

## 3. 关键实现决策与证据

1. **只有 2 个全局 state**（CONTRACT §4-b）：
   `static struct linear_state linear_states[2]`；`is_global=1`，init 时初始化
   filters/dead 链表、spinlock、`timer_setup`。TREE 类型由 cls_fw 处理，不占 linear state。
   证据：`KO726 .bss 0x120`；`CL726:0x101504` 循环 2 次；`0x101618` 清理两个 state。
2. **attr1 语义**（CL726:0x100f58）：
   - `0`/`1` → `linear_states[id]`；
   - `0xffffffff` → `kzalloc(0x90)` 私有 state，`is_global=0`，挂 `tp->root`；
   - 其他（含 vendor 显式拒绝的 `2`）→ `-EINVAL`。vendor 对其余值无上界（OOB），
     6.18 硬化拒绝（设计 §5.1-6，K6 偏离）。
   - `tp->root` 已存在时忽略 attr1（vendor 行为）。
3. **attr2/attr3/attr4**：
   - attr2 classid → `f->classid`；
   - attr4 精确 0x50 → `memcpy(f->key, nla_data, 0x50)`（vendor NLA_BINARY 只查上限，
     短键会越界读；6.18 用 `NLA_POLICY_EXACT_LEN(0x50)` + 手动 `nla_len` 校验）；
   - attr3 nextid：`0` → `list_add_tail` 到 `state->filters` 尾部；非 0 → rb-tree
     按 handle 找锚点，`list_add_tail(&f->list, &anchor->list)` 即插到锚点**之前**；
     找不到 → `kfree(f)` + `pr_err("linear %p: change no nextid:%x")` + `-EINVAL`
     （CONTRACT §4-g1 裁决；生产者源字段仍为 P-03）。
4. **handle 与 rb-tree**：`f->handle = tcm_handle`，要求非 0；rb-tree 以 handle 为键，
   重复 handle 走右子树（vendor 行为，不额外拒绝）；`linear_get` 按 handle 查。
5. **rule_count/约束计数**：插入前若 `rule_count >= 0x10000` 返回 `-ENOSPC`
   （vendor 条件 `0xffff < count`）；插入时 `rule_count++`，任一 `srcmask!=0` 则
   `src_constrained++`，dst/mark 同理；delete/destroy 对称递减/清零。
   证据：CL726:0x100f58 / 0x100e20 / 0x1013d4。
6. **qdisc 捕获**：`f->qdisc = tcf_block_q(tp->chain->block)`；shared block 在 vendor
   是 `BUG_ON(block->index!=0)`，6.18 改为 `-EOPNOTSUPP` + extack（K6 偏离，设计 C3a 同旨）。
7. **0x50 键匹配**（CL726:0x1005c0 主路径）：
   - `k[0]=(u16)skb->protocol`；若 `state->mark_constrained` 则
     `k[0] |= ((skb->mark>>12)&0xfff)<<16`；
   - `k[1]=skb->skb_iif`；`k[2]=oif`（仅 `skb->layer7seen` 且 `skb_dst` 的
     `dev` 存在且 `dst_xfrm()==NULL` 时取 `dst->dev->ifindex`）；
   - IPv4 只填 `k[3]`/`k[7]`（源/宿），IPv6 填 `k[3..6]`/`k[7..10]`；
   - `src_constrained==0` 清 `k[3..6]`，`dst_constrained==0` 清 `k[7..10]`；
   - `jhash2(k,11,cache->hash_seed)`，`idx=hash&(hash_size-1)`；
   - 命中条件：`ce->generation==cache->generation` 且 0x2c 字节 memcmp 相等；
     否则写 cache key/generation，顺序扫描 `state->filters`，第一个全通过者为结果；
   - 过滤顺序按 vendor 条件树：required 标志 → iif/oif 标量 → proto（0x0300 通配，
     否则等于 `(u16)skb->protocol`）→ src/dst 四组掩码 → mark12（0xffffffff 通配）。
   证据：CL726:0x1005c0；jhash2 常量 `seed+0xdeadbf1b` 已核对。
8. **cache 增长**（CL726:0x100ce8）：
   `want=roundup_pow_of_two(max(rule_count,2)*num_online_cpus()*4)`，上限 `0x100000`；
   已有 cache 足够则不增长；新 cache `generation=1`、`get_random_bytes(seed,4)`、
   `vzalloc(want*0x40)`；旧 cache `call_rcu` 后 `vfree(hash)+kfree(cache)`。
   filter/state/cache 用 `kzalloc(GFP_KERNEL)`（vendor 用 kmem_cache，见设计 C4a 的等价说明）。
9. **失效定时器**（CL726:0x1003e4/0x101390/0x1012d8）：
   change/delete 后 arm；未挂起 → 记 `last_invalidate=jiffies`；已挂起且
   `last+1000 < jiffies` → 不重挂；否则 `mod_timer(jiffies+100)`。回调
   `cache->generation++`（跳 0）→ `smp_wmb()` → 持 state 锁清空 dead 链表
   （每个 filter `kfree_rcu(f, rcu)`）。
   注意：源码保持 vendor 的字面 tick 数 100/1000；K6/厂商配置 HZ=100，
   实际约 1 s/10 s。CONTRACT 的“~100 ms/1 s”是按 HZ=1000 的命名，未改 tick 语义。
10. **删除/销毁/RCU**：
    - `linear_delete`：摘 filters 链表、`rb_erase`、计数递减、arm timer、cache grow、
      `classid=0` → `smp_wmb()` → `qdisc=NULL` → `smp_wmb()`，然后持 state 锁把 filter
      挂到 `state->dead`，`*last=(rule_count==0)`；证据 CL726:0x100e20。
    - 私有 state destroy：清空全部 filter（classid/qdisc 清零 + 入 dead）→
      `call_rcu(&st->rcu, linear_state_rcu_free)`；全局 state 直接返回。
      证据 CL726:0x10148c/0x1013d4。
    - `linear_state_rcu_cleanup`：释放 cache、`del_timer_sync`、清 dead；free 版再
      `kfree(st)`。证据 CL726:0x101348/0x101378。
    - filters 链表的并发前向扫描：vendor 删除时只 poison `prev`、保留 `next`；
      源码用 `list_add_tail_rcu`/`list_del_rcu` 保持同样语义（并发扫描者可以走完
      next），不改变链表顺序/匹配结果。
11. **lockless 入口**：`linear_lockless_classify(skb, u32 clstreeid, res)`，
    `clstreeid>=2` 直接返回（6.18 防御，vendor 未查）；`rule_count==0` 返回；
    命中写 `res->classid=READ_ONCE(f->classid)`、`res->pad=0`、`res->qdisc=READ_ONCE(f->qdisc)`。
    `EXPORT_SYMBOL(linear_lockless_classify)`（vendor `__ksymtab` 非 GPL 分区，
    imq.ko UND 直接引用）。证据 CL726:0x100a74；CONTRACT §2.5.3.4/§4.4。
12. **locked classify**：`tp->root` 空 → -1；查 filter；`classid==0` → -1；
    否则 `res->class=0; res->classid=classid`；返回 0。证据 CL726:0x100ab8。
13. **walk/dump/get**：
    - walk 用 6.18 `tc_cls_stats_dump()`（与 vendor 的 count/skip/stop 语义一致），
      root 空时 `arg->stop=1`；
    - dump 只写 `tcm_handle`、TCA_OPTIONS 内 attr2=classid、attr4=key（不 dump
      attr1/attr3）；classid==0 时只写 handle；证据 CL726:0x10047c；
    - get 按 handle 查 rb-tree；put 不实现（vendor ops 无 put 重定位）。
14. **模块 init/exit**：初始化两个全局 state 后 `register_tcf_proto_ops("linear")`；
    exit 先 unregister，再清两个 state 并 `call_rcu` 清理、`rcu_barrier()`。
    vendor 的 `linear_print_rules` sysfs 组为调试设施，未移植（P-14）。

## 4. 与 vendor 二进制/契约的已知偏离（均写入源码注释）

| # | 偏离 | 理由 |
|---|---|---|
| D1 | attr1 不在 {0,1,0xffffffff} 时一律 -EINVAL（含 >2 的 OOB 值） | vendor OOB；6.18 硬化（K6，设计 §5.1-6、C4b） |
| D2 | attr4 必须精确 0x50 字节 | vendor 只查上限；6.18 硬化（K6，CONTRACT §4-c） |
| D3 | shared block 返回 -EOPNOTSUPP + WARN/extack，而非 `BUG_ON(block->index!=0)` | 安全（设计 C3a 同类处理） |
| D4 | 全局 state 首次 cache 分配失败时返回 -ENOMEM，不 `kfree()` 静态 state | vendor 此处会 kfree 全局地址（bug） |
| D5 | `linear_lockless_classify` 对 clstreeid 做 <2 防御 | 安全（设计 C4c） |
| D6 | 私有 state kzalloc/kfree；cache/filter 用 kzalloc；未创建 vendor 的 kmem_cache | 行为等价，结构尺寸由 static_assert 锁定（设计 C4a 允许的 6.18 适配） |
| D7 | 非线/截断 skb 用 `skb_header_pointer()` 取 IPv4/IPv6 地址；失败按未命中 | vendor 直读 head；6.18 安全硬化（P-13） |
| D8 | 未移植 sysfs `linear_print_rules` | P-14，非数据面必需 |
| D9 | filters 链表用 `list_add_tail_rcu`/`list_del_rcu` | 保持 vendor“删除保留 next”的可并发前向扫描语义，顺序不变 |
| D10 | RCU 清理回调先 `del_timer_sync` 再释放 cache（vendor 先释放 cache 再停 timer） | 消除 timer 回调解引用已释放 cache 的 UAF 窗口（安全硬化；不影响分类结果） |

## 5. 待证清单（只列与本模块相关项）

| ID | 内容 | 本模块处置 |
|---|---|---|
| P-01 | 键 +0x00/+0x04 与 skb 侧 iif/oif 的语义名 | 按契约实现为 iif/oif；只影响命名 |
| P-03 | attr3 nextid 的生产者源字段（NET 0x999a0 的 `iVar5<<16`） | 消费者语义已实现；源码注释标明 P-03 |
| P-06 | attr1=0xffffffff 私有 state 从 imq 路径的可达性 | imq 只查 `linear_states[0/1]`；私有 state 仅 `tp->root` 可达 |
| P-13 | vendor 特殊 skb 形状：`active_extensions` bit0/bit1 门控、`_nfct` 分支、`skb+0x68>=8` 的地址取法 | 只实现主路径；未复刻 extension 门控（6.18 skb_ext_id 编号与 5.6 不同） |
| P-14 | sysfs 组/属性名与格式 | 未移植，非数据面 |

## 6. 编译预备说明

### 6.1 前置依赖（硬性）

1. **K6 C1.patch**（`realdevice_merge/staging/wp12/kernel/C1.patch`）：
   `include/net/sch_generic.h` 中的 `struct ll_classify_result { u32 classid; u32 pad;
   struct Qdisc *qdisc; }` 必须已落地；本源码直接 `#include <net/sch_generic.h>`
   并按该结构存在来写。`static_assert` 在头文件内已由 C1 保证 16B。
2. **K6 B-kernel.patch（WP-B B1）**：`include/linux/skbuff.h` 必须已有
   `__u8 layer7seen:1;`（vendor patch L729572）。本模块的 oif 计算必须读
   `skb->layer7seen`；没有该字段则编译失败。**不要用“恒 0”回退**——官方 net 对
   接口类目标会置 `oif_required=1`，恒 0 会让这些 filter 永不命中。
3. **K6 配置**：`CONFIG_NET_SCHED=y`、`CONFIG_XFRM=y`（`dst_xfrm()`）、
   `CONFIG_NET_CLS`/`CONFIG_NET_SCHED` 提供 `register_tcf_proto_ops`；
   `CONFIG_LOCKDEP`/`CONFIG_DEBUG_SPINLOCK` 未开启（否则 `sizeof(linear_state)`/
   `sizeof(linear_cache_entry)` 的 static_assert 会暴露配置漂移）。
4. `dev_lockless_classify` **不是**本模块依赖：7.26 的 `cls_linear.ko` 不安装该指针
   （只有 cls_fw 安装，`CL726:init_module 0x101504` 无该重定位）。imq 直接调用
   导出的 `linear_lockless_classify`。C1 对 `dev_lockless_classify_t` 的 typedef
   修改影响 cls_fw，与本模块无关。

### 6.2 头文件/符号依赖清单

- 头文件：`net/sch_generic.h`（`ll_classify_result`、`tcf_proto_ops`、`Qdisc`）、
  `net/pkt_cls.h`（`tcf_block_q`/`tcf_block_shared`/`tc_cls_stats_dump`/
  `MODULE_ALIAS_NET_CLS`）、`net/netlink.h`（nla_*）、`linux/skbuff.h`
  （`skb->layer7seen`、`skb_header_pointer`、`skb_dst`）、`net/dst.h`
  （`dst_xfrm`）、`linux/jhash.h`、`linux/rculist.h`、`linux/log2.h`、
  `linux/random.h`、`linux/timer.h`、`linux/vmalloc.h`、`linux/cpumask.h`。
- 导入符号（由内核提供）：`register_tcf_proto_ops`、`unregister_tcf_proto_ops`、
  `kmem_cache_alloc`→实际用 `kzalloc/kfree`、`vzalloc/vfree`、`get_random_bytes`、
  `jhash2`（inline）、`mod_timer`/`del_timer_sync`、`call_rcu`/`kfree_rcu`、
  `__local_bh_enable_ip`/spinlock 内联、`nla_put`/`nla_put_u32`。
- 导出符号：`linear_lockless_classify`（**EXPORT_SYMBOL，非 GPL 分区**）。

### 6.3 standalone 构建命令（按 build_all.sh 的 KDIR/工具链方式；本阶段不执行）

```bash
W=/home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod
K=${KDIR:-/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev}
T=${TOOLCHAIN:-/home/free/xg-040g-md/src/ponwrt/staging_dir/toolchain-aarch64_cortex-a53_gcc-14.4.0_musl}
export PATH=$T/bin:$PATH STAGING_DIR=$T
make -C "$K" M=$W/cls_linear ARCH=arm64 \
     CROSS_COMPILE=aarch64-openwrt-linux-musl- modules
```

注：`build_all.sh` 的默认 KDIR 是 `$R/ros-kernel/linux-6.18.60`（不带 `-realdev`）；
集成时沿用同一棵内核树即可，用 `KDIR=` 覆盖。首次编译应检查：
- static_assert 全部通过（0x50/0xb0/0x28/0x40/0x90）；
- `modpost` 无 `linear_lockless_classify` 的 undefined；
- 加载顺序 `cls_linear → cls_fw → imq`（CONTRACT §2.3.1）。

### 6.4 imq/net 消费契约（一句话）

imq 在 type1/type2 及 `imq_xmit` 级联中以 `clstreeid=0/1` 直接调用
`linear_lockless_classify(skb, clstreeid, &res)`，命中后把 `res.classid`/`res.qdisc`
交给 `imq_enqueue()`→HTB `enqueue_classified`；官方 net 只通过 RTM_NEWTFILTER 下发
attr1..4，不直接消费本模块的任何符号。

## 7. 验收建议（下一阶段）

1. `tc filter add dev <imqN> parent 1: protocol all prio 1 linear ...`：attr1=0/1、
   attr2 classid、attr3 0/非 0、attr4 0x50 的增/删/`tc -s filter` 顺序。
2. IPv4/IPv6、通配/掩码、iif/oif required、mark12 通配与非通配的匹配矩阵。
3. 删除后继续打流：确认 cache generation 失效、dead 链表清空、无 stale filter/UAF；
   `rmmod cls_linear` 前需先卸载 imq（符号引用）。
4. 私有 state（attr1=0xffffffff）只验证 tc 路径可用；imq 可达性按 P-06 另行判定。
