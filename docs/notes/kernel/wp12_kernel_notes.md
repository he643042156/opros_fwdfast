# WP12 内核侧 QoS 引擎移植 — 构建级验收笔记

- 日期:2026-11-30
- 基线:K6 = `$R/ros-kernel/linux-6.18.60-realdev`,6.18.60 #133
- 规范:`ENGINE_PORT_DESIGN.md`(执行规范)、`CONTRACT_ENGINE_726.md`(字段契约)
- 范围:D0 / B-kernel(B1) / C1 / C2 / C2b / C2p / D1–D4 的**内核侧**改动;只到构建级验收,未上板
- 纪律:未修改 `$W` 下任何模块源码、未改共享脚本(`build_all.sh`/`verify.sh`/顶层 Makefile)、未 git commit

## 0. 结论速览

| 条目 | 状态 | diff | 说明 |
|---|---|---|---|
| D0 F-1 estimator 放宽 | 完成 | `D0.patch` | `ewma_log==0` 拒绝改为只保留 `>=31` 上界 |
| B-kernel(B1) skb okfn/layer7seen | 完成 | `B-kernel.patch` | skbuff.h + ros_fastpath.h(NF_IP_PRI_IMQ) |
| C1 Qdisc_ops 槽 + ll_classify_result | 完成 | `C1.patch` | sch_generic.h + ros_fastpath.h(含 cls_fw ABI 归置) |
| C2 dev.c 分类上移/res 映射 | 完成 | `C2.patch` | dev.c + net/sched/Kconfig(CONFIG_ROS_QDISC_CLASSIFY) |
| C2b 停队列再入队 | 完成 | `C2b.patch` | dev.c 无队列块 |
| C2p qdisc_pkt_len=skb->len | 完成 | `C2p.patch` | sch_generic.h + dev.c 两处 `#if 0` |
| D1 htb_classify_more/enqueue_classified | 完成 | `D1.patch` | 按 vendor 分置两处 |
| D2 htb ops 槽 | 完成 | `D2.patch` | `.enqueue_classified` |
| D3 dump_stats_ext 调用 | 完成 | `D3.patch` | 保留 basic/rate_est/queue/app 四件套 |
| D4 统计调试 instrumentation | 完成(默认编译掉) | `D4.patch` | `CONFIG_ROS_QOS_DEBUG=n` |

全部 10 个 diff 已用"原始文件 + 顺序 `patch -p1`"重建,与 K6 当前文件逐字节一致(已核对 7 个被改文件)。

## 1. 逐条目:契约依据 → 改动 → 构建冒烟

### D0 — F-1 gen_new_estimator 放宽
- 契约依据:CONTRACT §2.8.3(F-1);DESIGN §2.0;K6 `net/core/gen_estimator.c:154`;GPLK 5.6.3 `net/core/gen_estimator.c:143–145` 无下界;7.26 `NET:0x93fb8:117–118` 发 `TCA_RATE{interval=2, ewma_log=0}`。
- 改动:条件 `parm->ewma_log == 0 || parm->ewma_log >= 31` → `parm->ewma_log >= 31`;保留 interval `[-2,3]` 与 `nla_len` 校验。EWMA 在 `ewma_log=0`、`interval=-2..3` 时 `10-intvl_log=5..10`,无负移位。
- 冒烟:`make net/core/gen_estimator.o` rc=0,零 warning;全量构建通过。
- 未做:DESIGN 提到的调试 `pr_info`(仅调试镜像,验收镜像不加;板上确认属后续波次)。

### B-kernel(B1)— sk_buff.okfn / layer7seen
- 契约依据:CONTRACT §2.4.4/§2.4.7;DESIGN §2.3 B1;vendor patch L729563/L729572/L729630/L729638;IMQSRC L117–135/362/446–479。
- 改动:
  - `struct sk_buff` 在 `_nfct` 之后、`len` 之前增加 `int (*okfn)(struct net *, struct sock *, struct sk_buff *)`(vendor 同位,位于 `struct_group(headers)` 之外;`__copy_skb_header()` 不复制,`__nf_copy()` 显式复制)。
  - 在 `slow_gro` 后增加 `__u8 layer7seen:1`(位于 headers group 内,clone 继承;`nf_reset_ct()` 清零)。
  - `nf_reset_ct()` 增 `skb->layer7seen = 0;`;`__nf_copy()` 增 `dst->okfn = src->okfn;`。
  - `include/linux/ros_fastpath.h` 增 `NF_IP_PRI_IMQ`/`NF_IP6_PRI_IMQ = 0x7ffffffe`(DESIGN 允许放 ros_fastpath.h;并行 agent 的 imq.c 已按此引用)。
- 偏移核对(DWARF):`okfn` = skb+0x70(112),`len` = 0x78(120),与 5.6 vendor `skb+0x70` 一致;`layer7seen` 为 headers group 内与 `slow_gro` 相邻的 1 bit(data_bit_offset 33)。
- 影响面:sk_buff 布局变化 → 全树与 15 模块重编;`__copy_skb_header` 不复制 okfn,`nf_copy()` 经 `__nf_copy()` 复制;layer7seen 随 headers group 复制。
- 冒烟:`net/core/skbuff.o`、`net/core/dev.o` 编译 rc=0,零 warning。

### C1 — Qdisc_ops 两槽 / ll_classify_result / typedef
- 契约依据:CONTRACT §2.5.1/§2.6;DESIGN §2.1 C1;vendor patch L731349–350、L744055–61;HTB726 `.rela.data..read_mostly` +0x90;K726C `0x606978:82–84`。
- 改动:
  - `include/net/sch_generic.h`:在 `struct Qdisc` 前定义 `struct ll_classify_result { u32 classid; u32 pad; struct Qdisc *qdisc; }`,并 `static_assert(sizeof==16)`、`offsetof(qdisc)==8`;`Qdisc_ops` 在 `dump_stats` 之后插入 `dump_stats_ext`、`enqueue_classified` 两槽(相对顺序与 vendor 一致)。
  - `include/linux/ros_fastpath.h`:前向声明 `struct ll_classify_result`;`dev_lockless_classify_t` 改为 `void (*)(struct sk_buff *, void *, struct ll_classify_result *)`。
  - `net/sched/sch_generic.c` 的 `dev_lockless_classify` 定义与 `EXPORT_SYMBOL_GPL` 保持不变(未改)。
- 偏移核对(临时 out-of-tree 编译期 static_assert,P-20):`dump_stats=0x80`、`dump_stats_ext=0x88`、`enqueue_classified=0x90`、`ingress_block_set=0x98`,与 DESIGN 预计一致;代码只使用字段名。
- **C1/C2 耦合与 cls_fw ABI 归置(重要偏离,见 §5-6)**:新 typedef 与冻结的 `cls_fw.c` 自带 `extern fp_lockless_classify_t dev_lockless_classify`(vendor `u64*` 原型)在同一 TU 冲突(`netdevice.h→ros_fastpath.h` 间接可见),按 R-03 不能改模块源。解决:从 `ros_fastpath.h` 删除该**变量**的 extern(typedef 保留),由 `net/core/dev.c` 本地声明;对象仍由 `sch_generic.c` 定义并导出。该本地声明计入 `C2.patch`。
- 冒烟:`net/sched/sch_generic.o` rc=0;全量构建通过。

### C2 — dev.c 分类上移与 enqueue_classified 映射
- 契约依据:CONTRACT §2.6;DESIGN §2.1 C2;vendor patch L744063–67/85–99/111–133;K726 `0x609860`;K726C `0x606978:82–84`。
- 改动:
  1. 删除 `__dev_xmit_skb()` 内旧半成品(`u64 lc_res[2]` → `skb->priority`)。
  2. `__dev_xmit_skb(skb,q,dev,txq,res)` 增加按值 `struct ll_classify_result`。
  3. 锁定路径 else:`res.classid!=0` 时在 `q->owner` 防重入标记内调用 `q->ops->enqueue_classified()`;返回 1→`NET_XMIT_SUCCESS|__NET_XMIT_BYPASS` 再 `& NET_XMIT_MASK`(0),返回 0→`NET_XMIT_DROP`(1)且 `__qdisc_drop(skb,&to_free)`;槽 NULL 时 `WARN_ON_ONCE` + 回退 `dev_qdisc_enqueue`(K3)。
  4. `__dev_queue_xmit()` 的 `q->enqueue` 分支:`arg && dev_lockless_classify` 时先分类,`classid==0` → `goto xmit` 直发;无 arg 保留 `TCQ_F_CAN_BYPASS` 提前旁路;否则带 res 调 `__dev_xmit_skb`。
  5. `net/sched/Kconfig` 增 `CONFIG_ROS_QDISC_CLASSIFY`(bool, default y);关闭时走普通 `dev_qdisc_enqueue`,槽/结构体仍无条件存在(避免 ABI 分叉)。
- 硬化归属:返回 0 的 egress 释放只在 `__dev_xmit_skb` 做,HTB 函数体不 drop(K4,UAF 规避)。
- 冒烟:`net/core/dev.o` rc=0;`CONFIG_ROS_QDISC_CLASSIFY=y` 全量构建通过。

### C2b — txq 停队列再入队
- 契约依据:CONTRACT §2.6.3;DESIGN §2.1 C2b;vendor patch L744137–159;K6 `netdevice.h:2480`、`ros_fastpath.h:86–98`。
- 改动:`HARD_TX_UNLOCK` 后、原 "Virtual device asks to queue" 逻辑前:`q->enqueue && !is_list && !skb->next` → 以 `res={0}` 调 `__dev_xmit_skb` 重新入队;否则 `dev->fp.stats` 非空时 `this_cpu_ptr(...)->queue_stopped_drop++`,`kfree_skb_list_reason(SKB_DROP_REASON_QDISC_DROP)`,`rc=NET_XMIT_DROP`,不再走 `-ENETDOWN`。列表 skb 绝不重入队。整段 `#ifdef CONFIG_ROS_QDISC_CLASSIFY`,`#else` 保留 6.18 原逻辑。
- 说明:该路径主要服务"分类/旁路决定直发后 txq 恰好停住";普通 noqueue 设备 `q->enqueue==NULL`,仍走原 drop。新 drop 路径不额外 `dev_core_stats_tx_dropped_inc`(vendor 同形),由 `queue_stopped_drop` 记账。
- 冒烟:`net/core/dev.o` rc=0。

### C2p — qdisc_pkt_len = skb->len
- 契约依据:CONTRACT §2.6.2/§3;DESIGN §2.1 C2p;vendor patch L731359–365、L744035–51;HTB726 `0x10270c:59`(`backlog += skb->len`)。
- 改动:`qdisc_pkt_len()` 改为 `return skb->len;`;`qdisc_pkt_len_init()` 的两处 `qdisc_skb_cb()->pkt_len` 赋值用 `#if 0` 停用(函数保留调用,实际空操作);6.18 `qdisc_enqueue()` 已无 pkt_len 赋值,无需第三处。
- 影响面:全局 qdisc bstats/backlog 口径;`grep` 确认 `net/sched` 无直接读 `qdisc_skb_cb()->pkt_len` 的代码,均经 `qdisc_pkt_len()`。
- 冒烟:`dev.o`、`sch_htb.o` rc=0;无 set-but-unused warning(内核 `-Wno-unused-but-set-variable`)。
- 待证:P-16 / K10,板上 lan3 A/B 未做;`C2p.patch` 可独立 revert。

### D1 — htb_classify_more + htb_enqueue_classified
- 契约依据:CONTRACT §2.7.1/§2.7.2/§2.7.3;DESIGN §2.2 D1;vendor patch L753164–187、L753205–229;HTB726 `0x10270c`。
- 改动:新增 `htb_classify_more()`(6.18 用 `tcf_classify_qdisc`,filter_list 用 `rcu_dereference_bh`,失败统一 `HTB_DIRECT`,加 `TC_HTB_MAXDEPTH` hop 防护 K8)与 `htb_enqueue_classified()`(叶子 `qdisc_enqueue` 成功→`htb_activate`+`qdisc_qstats_backlog_inc`+`sch->q.qlen++`,返回 1;叶子失败按 `net_xmit_drop_count` 计数后返回 1;`HTB_DIRECT` 返回 0 且不碰 skb)。
- **放置偏离(见 §4-2)**:vendor 把 `htb_classify_more` 放在 `htb_classify` 后、`htb_enqueue_classified` 放在 `htb_enqueue` 后;DESIGN 示例把两者写成相邻一块,6.18 下会因 `htb_activate` 尚未定义而编译失败。按 vendor 分置。
- 冒烟:`net/sched/sch_htb.o` rc=0,零 warning。

### D2 — htb_qdisc_ops.enqueue_classified
- 契约依据:CONTRACT §2.5.1/§2.7;DESIGN §2.2 D2;vendor patch L753509。
- 改动:`htb_qdisc_ops` 在 `.enqueue` 后加 `.enqueue_classified = htb_enqueue_classified,`。
- 冒烟:D1+D2 一起编译 rc=0(D1 单独编译会因静态函数未引用触发 unused-function,故 D1/D2 同一构建冒烟)。

### D3 — dump_stats_ext
- 契约依据:CONTRACT §2.7.4/§2.8.2;DESIGN §2.2 D3;vendor patch L753350–359;HTB726 `0x101140:53–56`。
- 改动:`htb_dump_class_stats()` 在 `qdisc_qstats_qlen_backlog(cl->leaf.q,...)` 后,若叶子 `ops->dump_stats_ext` 非空则调用,失败返回 -1;保留 `gnet_stats_copy_basic/rate_est/queue/app` 四件套(net 解析器硬性要求)。
- 冒烟:`sch_htb.o` rc=0。

### D4 — 统计调试 instrumentation
- 契约依据:DESIGN §2.2 D4;CONTRACT §2.7.4/§2.8。
- 改动:`net/sched/Kconfig` 增 `CONFIG_ROS_QOS_DEBUG`(bool, default n);`sch_htb.c` 在 classified enqueue(入口/成功)、`htb_dequeue` ok 路径、`htb_dump_class_stats` 加 `#ifdef CONFIG_ROS_QOS_DEBUG` 的 `pr_info_ratelimited`。验收镜像 `.config` 为 `# CONFIG_ROS_QOS_DEBUG is not set`,代码不编译进去。
- 统计不变量核对(源码):叶子 `cl->bstats` 在 `htb_dequeue()` 更新(`:1001`),非叶子在 `htb_charge_class()`(`:808–809`);classified 路径只增根 `sch->qstats.backlog` 与 `sch->q.qlen`,dequeue `ok:` 各减一次;不重复 vendor 额外 backlog_dec。
- 冒烟:`sch_htb.o` rc=0(`CONFIG_ROS_QOS_DEBUG=n`)。

## 2. 构建与产物(R-10)

- 构建入口:`export PATH=$T/bin:$PATH STAGING_DIR=$T`;`make ARCH=arm64 CROSS_COMPILE=$T/bin/aarch64-openwrt-linux-musl- -j12 Image.gz modules`
- 版本:`#133 → #134`。首次全量构建由 `.version=133` 自动递增生成 `#134`;完成 cls_fw ABI 归置后第二次全量构建以 `KBUILD_BUILD_VERSION=134` 固定重链,`.version` 保持 134。`include/generated/utsversion.h` = `#134 SMP Mon Nov 30 05:54:43 UTC 2026`;`linux_banner` 实测字符串为 `... #134 SMP Mon Nov 30 05:54:43 UTC 2026`。
- 最终哈希(SHA-256):
  - `arch/arm64/boot/Image.gz` = `1b500f3ca23f3bfaef07fb54ffc4452b68b89a911905a7d5ced8454dc9ca505b` (16776266 B)
  - `vmlinux` = `7f8a9f9842c09085513699fd76a4ed6f914a11dc729d1561a981de660f1a4b18` (110100944 B)
  - `.config` = `1e9aacd79ca298ef3b4fdb3c3e7cd2265fa140cfb3bbd18441d43d57d834f800` (133621 B)
  - `Module.symvers` = `2eeaac34098ca16e587da6a60f9b91784ede6e0b5da58d3e3df740452c515aac`
  - `System.map` = `454cf5ab845b2fbfee3b671f368b36595a79be63af3bc7b793c875d307a7ca36`
- 基线 #133(本波开始前):`Image.gz 34d944b4…`、`vmlinux 76f0c8e9…`、`.config 948845af…`、`.version=133`。
- 警告检查:全量日志 `/tmp/wp12_build2.log` 零 error;编译 warning 仅两处既存 ppp 驱动(`ppp_generic.c`/`pppoe.c` 的 missing-prototypes,未触及文件),新增/改动文件零 warning;modpost 的 121 条 `missing MODULE_DESCRIPTION` 为既有模块元数据告警。**新增代码未引入 warning**。
- 工具链注记:#133 的 `LINUX_COMPILER` 为 `toolchain-15f71509c9`,本次为 `toolchain-0336f60730`(staging 工具链在两次构建之间被更新),因此与 #133 的哈希差异不能全部归因于本波源码改动。

### 2.1 stock sch/cls 模块重编(Qdisc_ops/sk_buff 布局变化)

CONFIG 中启用的 net/sched 模块全部随树重编(共 14 个;stock in-tree `cls_fw.ko` 因 `CONFIG_NET_CLS_FW is not set` 未重编,保持 Nov 27 旧件,不参与部署):

| 模块 | 旧 sha256 | 新 sha256 |
|---|---|---|
| act_gact | 79252be5… | a3340f9d3384166b2a1c4bcaf004631c64bea89aefb3e0ce940d4b80b76ca457 |
| act_mirred | 7cfb903c… | 900dce847ab4ed28f4d3c11a3ee9970db0e18c324567e79c60273269f45b0ae7 |
| act_skbedit | 44bd508e… | 1d704e4b051847530556b24d94f02d0c973faaa5deae3f6135638fdfabcae868 |
| cls_basic | c29864d8… | d0311ddba337b9d0d8f87204cec7b59be3e58b7fb4fe1a49ef14aab7485ed543 |
| cls_flow | e9e71f76… | 32640107004ae362cef7457f52556f1f7df86ac03a26c129a9c9f7e65b7a1ac0 |
| cls_matchall | aa67b73b… | 127fc0195ea5ce8bcbdb7cca931739e3bc294d51b907f81fdbb5327d6d2b67b6 |
| cls_route | 5e6fb248… | 7782e8202f7d3daf9a045aa8896da19c86897cffb9f72dbd1cc9e0c85ee63674 |
| cls_u32 | 08dbfa9b… | feafeb0d5677b63b885e151323ed5b5c3a508a21f03fc618355d3792c3ec5d06 |
| em_u32 | 0772db97… | 086dab419594248b64843ae7400a43c4cb50ea409abe3449cc39cefb6546080f |
| sch_cake | d076fb15… | e1e176a78f23cb3e21a1214bcb795ba05c235c6a1403da228aa3072d572231d4 |
| sch_hfsc | 3a24cc16… | 01ae44c4435a5f50745d6dc159792ba1b73721d58bed2bbe9b4554aa32b37cd6 |
| sch_htb | b5598275… | 7481c3fe3b8d3c4913ac7673f596d98e8ad538da95c189a8f9b059aac843bf32 |
| sch_ingress | 0e44dd3e… | 1909ca46e4d331d9164087e55ce8da482bdc90229049b7ee26219950aa839ede |
| sch_tbf | 5dc5d70d… | 6b072fa22f997a2228072953f5d8b312a53f7fa926b3d4de481e5fbf33b03cd6 |

内建 qdisc(`sch_fq_codel`, `sch_fifo/pfifo` 等)随 `vmlinux` 重编。
注:两次全量构建产生的这 14 个 .ko 哈希一致,说明结果确定。

## 3. 15 个冻结模块(R-03:源码零改)

- 源码:本波未写 `$W` 下任何模块目录;仅重建 `.ko`。所有 `.ko` 哈希变化均来自 K6 头文件 ABI(sk_buff/Qdisc_ops)重编。
- **冻结脚本结果**:`build_all.sh` rc=1、`verify.sh` overall **FAIL**,唯一失败项为 `switch rc=2`(modpost 未解析 phy_* 符号)。根因不是本波内核改动,而是既存集成缺口:`switch.h`(2026-11-28 13:50 修改)新增 20 个 phy_helper 强 extern,但共享脚本的 switch 分支只传 `packet_hook/Module.symvers`;`INTEGRATION_TODO.md` 第 15/60–61 条已登记 "Add phy_helper + alder_eth to build_all.sh + verify.sh; switch's 20 phy_helper imports"。基线 `verify_en7581_final15_20261128.txt` 生成于 11-28 01:29(早于 switch.h 改动)且用的是 plain 树,故当时未暴露。共享脚本按约束未改。
- **兼容性验证(不改原脚本)**:在 `/tmp` 复制 `build_all.sh`/`verify.sh`,仅给 switch 分支补 `$W/phy_helper/Module.symvers` 并把 phy_helper 排到 switch 之前(等价于 INTEGRATION_TODO 第 15 条的集成改动;原脚本未动,副本 diff 留在 `/tmp/wp12/build_all_phyfix.diff`)。结果:`build_all` 15/15 rc=0,`verify` **overall PASS**(日志 `/tmp/wp12_verify_phyfix.txt`)。证明 15 个模块与 #134 内核 ABI 兼容;主 agent 按 TODO 修共享脚本后应可直接复现 PASS。
- 15 模块最终 sha256(旧 → 新):
  - packet_hook: `5f0a4793…` → `edc61bbab8e466aac326da3ba2e944073bc3d7d3e857b244971ba89d3be09099`
  - mpls_fp: `f9715403…` → `6959693919b7dd950b2142c6edee596a5e91ab1aa58f2f831d4dca192755a858`
  - cls_fw(移植件): `e1766989…` → `c749c5b76756cfb3e7342024322a7783069fb3043622f3cf5f003ab6256854a2`
  - pppoefp: `a2eb1e19…` → `b1b99cc736133707340937413c69e54d0729bdd3f779788804f255dd45e9f1b0`
  - xt_misc: `2c93920e…` → `c67aa37d20222eed8e7ba0f8e0ad0d1e06efd79ef8709b4cc9f9bff19c0464f6`
  - l2tp: `b8587f60…` → `7df17ea3753c1a9e781f67ec9a793fcf61a4aa056ed40289b3e8222392d47ccf`
  - vxlan2: `1097afc1…` → `d2ff893fbd36e954702ac29fab28935519057c3c67003d46d446c4f106a77d93`
  - unicl: `2f36dfb4…` → `62aa35de218cc08a9b34577bd0326fcf759b9efc790b97ee2a1ccc24ca4ce47c`
  - switch: `11327874…` → `92681cf805fd20a0f7e494df6da6941b7a138dbd3c3e6fb728680cb48109bd9d`
  - traffic_gen: `a16c394e…` → `275df9a20d894360daae0739d898c10968e9551e75e0c9a5db16cfd118a5c6e5`
  - dot1x: `f2a5b61e…` → `64b8627c9742bf942091c289f454bfcc390e6a737bfc4cfa193dfd7bb400fd3a`
  - romon: `65a50f91…` → `5944e4b8d343c0feb4c213da76231fa20819d729c068afaa6ccfb98603adba54`
  - phy_helper: `6551c65f…` → `c4aa9dd7c9151ac6b05e94cdb2c48a968163c1a35e808d9d6c8ffa229ba50115`
  - alder_eth: `d9384122…` → `eb368e09a2957a4a1c3212044b68420fc5ba4bfa982689b3d6136a36c88ef76d`
  - en7581_fp: `d8721b92…` → `10bdb7e46c691b5d5534a8438978166eeca0bbbefe4093742f3c460a99ba4b14`

## 4. 契约/证据缺口与设计文档矛盾

1. **DESIGN/CONTRACT 称"`qdisc_enqueue()` 内含 stab 计算"与 6.18 不符**:6.18 `qdisc_enqueue()` 只调用 `sch->enqueue()`(K6 `sch_generic.h:949–953`),`qdisc_calculate_pkt_len()` 仅在 `__dev_xmit_skb()` 对根 qdisc 调用(6.18 `dev.c`)。因此 classified/imq 的叶子 qdisc 不会做叶子 stab。C2p 后 `qdisc_pkt_len()` 返回 `skb->len` 且 `net/sched` 无直接读 `qdisc_skb_cb->pkt_len` 的代码,故当前功能一致;若 C2p 回退,叶子 stab 在 classified/imq 路径缺失,归 WP-E A/B。
2. **DESIGN D1 示例把两个 HTB 函数放在一起**,而 vendor patch 是分置两处;6.18 下合并会导致 `htb_activate` 隐式声明编译失败。已按 vendor 分置,`D1.patch` 两个 hunk。
3. **C1 新 typedef 与冻结 cls_fw 的 vendor extern 冲突**(见 §1-C1 / §5-6):DESIGN 未预见 `netdevice.h→ros_fastpath.h` 会把新原型带进 cls_fw TU。解决不影响运行 ABI(16B 布局一致;cls_fw 写 `res[0]/res[1]` 正好落在 classid/pad/qdisc)。
4. `qdisc_pkt_len` 的 7.26 全局行为仍属 P-16/C2p 待 A/B;本波只实现 DESIGN 指定形状。
5. 未上板:F-1(P-15)、rate 叶子 parent(P-04)、C2p A/B(P-16)、C2b 停队列拥塞(P-22)均未做。

## 5. 待证/偏离清单(实现期)

| # | 类别 | 内容 | 处理 |
|---:|---|---|---|
| 1 | 待证 | F-1 板上确认(类 1:0/1:2/1:3 创建、tc -s class) | 后续 WP-D0 调试 boot |
| 2 | 待证 | C2p A/B(lan3 TCP/UDP;backlog=Σskb->len) | 后续 WP-E;失败可独立 revert C2p.patch |
| 3 | 待证 | rate 叶子 tcm_parent(0xffffffff vs classid) | 后续 WP-D 板上 trace |
| 4 | 待证 | layer7seen 精确字节位置(编译器决定;DWARF data_bit_offset 33,headers group 内) | 语义不受影响(P-12) |
| 5 | 偏离 | D1 函数按 vendor 分置(DESIGN 示例合并会编译失败) | 已记录 §4-2 |
| 6 | 偏离 | ros_fastpath.h 不再声明 `dev_lockless_classify` 变量;dev.c 本地 extern;对象仍 EXPORT_SYMBOL_GPL | 为冻结 cls_fw(R-03)编译;cls_fw 升级到 struct 原型后可把 extern 放回头文件 |
| 7 | 偏离 | K3:enqueue_classified 槽 NULL 时 `WARN_ON_ONCE`+`dev_qdisc_enqueue`(vendor 直接调用) | 防御,正常不可达 |
| 8 | 偏离 | K4:ret==0 的 `__qdisc_drop` 只在 `__dev_xmit_skb`,HTB 内不 drop | 防 imq 重注入 UAF |
| 9 | 偏离 | K8:htb_classify_more hop > TC_HTB_MAXDEPTH 返回 HTB_DIRECT | 安全增强 |
| 10 | 偏离 | C2b 新 drop 路径不调用 `dev_core_stats_tx_dropped_inc`(vendor 同形),仅 `queue_stopped_drop`(fp.stats 非空) | 已记录 |
| 11 | 偏离 | NF_IP_PRI_IMQ/NF_IP6_PRI_IMQ 定义在 ros_fastpath.h(非 uapi/netfilter 头) | DESIGN 允许;imq.c 已引用该头 |
| 12 | 注记 | stock in-tree cls_fw.ko 未重编(CONFIG_NET_CLS_FW 未开),为旧件 | 部署用 out-of-tree cls_fw.ko |
| 13 | 注记 | 工具链 ID 在 #133 与本次之间变化 | 见 §2 工具链注记 |
| 14 | 待集成 | switch 模块缺 phy_helper symvers(共享脚本);副本验证 15/15 PASS | 主 agent 按 INTEGRATION_TODO 15/60–61 修脚本 |

## 6. 产物路径

- 内核 diff:`$W/realdevice_merge/staging/wp12/kernel/{D0,B-kernel,C1,C2,C2b,C2p,D1,D2,D3,D4}.patch`
- 本笔记:`$W/realdevice_merge/staging/wp12/kernel/wp12_kernel_notes.md`
- 全量构建日志:`/tmp/wp12_build2.log`(首次 `/tmp/wp12_build.log`)
- 模块构建/验证日志:`/tmp/wp12_build_all2.txt`(冻结脚本)、`/tmp/wp12_build_all_phyfix.txt`、`/tmp/wp12_verify_phyfix.txt`(副本 PASS)、`/tmp/wp12_verify_frozen.txt`(冻结脚本 FAIL,仅 switch)
- P-20/偏移检查:`/tmp/wp12_off/`(临时 out-of-tree,已通过)
