# WP12 imq 全行为重写 notes

- 路径变量：`$R=/home/free/xg-040g-md/fwdfast_rea`，`$W=$R/work/fwdfast_kmod`。
- 产物（服务器）：
  - `$W/imq/imq.c`
  - `$W/imq/Makefile`
  - 本文件：`$W/realdevice_merge/staging/wp12/imq/wp12_imq_notes.md`
- 基线：`$W/realdevice_merge/staging/wp11/imq.c`（156 行设备模型版）保持原样，未修改；作为 `enable_hooks=0` 回退语义的参照。
- 证据代号（与 CONTRACT 一致）：
  - `IMQ726` = `$R/work/pseudocode/lib__modules__5.6.3__drivers__net__imq/functions/`（7.26beta7 `drivers/net/imq.ko` REA 伪代码）
  - `IMQSRC` = GPL 7.25.1 `imq/imq.c`（685 行，仅结构参照）
  - `CONTRACT` = `doc/20261130_0336-vendor-engine-port-plan/CONTRACT_ENGINE_726.md`
  - `DESIGN` = `doc/20261130_0336-vendor-engine-port-plan/ENGINE_PORT_DESIGN.md`
  - `PATCH` = GPL 7.25.1 的 `linux-5.6.3.patch`（行号）
  - K6 = `$R/ros-kernel/linux-6.18.60-realdev`（只读参考）

---

## 1. 范围与结论

WP11 只建模了 24 个 imq 网卡并要求 RouterOS 自己驱动数据面；WP12 按 7.26 官方二进制把数据面补齐为：

1. 3 类 × max(8, num_online_cpus()) 个设备（EN7581 4 核 → 24 个），priv 为 `type/num/clstreeid`，自持有防 moduler 卸载；
2. 4 个 netfilter 钩子（PF_INET/PF_INET6 × LOCAL_IN/POST_ROUTING，priority `0x7ffffffe`），首个 `ndo_open` 注册、最后一个 `ndo_stop` 注销；
3. `imq_hook`：修 `skb->dev` → 置 `layer7seen` → 依次尝试 type 0(fw)/1(linear0)/2(linear1)，命中即保存 `okfn`/orphan/cb、`dev_hold`、`imq_enqueue`；
4. `imq_enqueue`：qdisc 锁内调用 `enqueue_classified`（classid!=0，槽缺失不回退）或 `q->enqueue`；转发包（`skb_iif && !depth`）立即出队 ≤4 并直接 `ndo_start_xmit`，否则 `__netif_schedule`；
5. `imq_xmit`：出队后 type 级联，只用 linear 对下一 type 再分类；type2 之后重注入；
6. `imq_reinject`：恢复 cb/destructor，IPv4 POST_ROUTING + layer7seen 时手工续跑 imq 之后的钩子，最后 `skb->okfn(&init_net,NULL,skb)`；
7. 模块参数 `enable_hooks=0` 回退到 WP11“只建模不劫持”。

不移植：`skb_bin`（GPL 只 include 未使用；7.26 `imq.ko` UND 表无 `skb_bin_*`）、GPL DEBUG 统计/sysfs 块、GPL 三字段 skb_cb（6.18 放不下）。

---

## 2. 逐函数设计决策与证据

| 函数/对象 | 决策（源码实现） | 证据 | 备注 |
|---|---|---|---|
| `struct imq_priv` | `{ unsigned type, num, clstreeid; }`，`alloc_netdev_mqs(sizeof=0xc,...)`，经 `netdev_priv` 字段访问 | `IMQ726:init_module 0x100f60` 写 `dev+0x880/+0x884/+0x888`；`IMQSRC` L80-84/L521-549 | type0 不写 clstreeid（alloc 清零），type1=0、type2=1 |
| `imq_setup` | `ARPHRD_VOID`、MTU 16000、`IFF_NOARP`、`tx_queue_len=0`；mask `0x7ffff1869` 写入 4 个 feature 字段；`priv_flags` 清 `IFF_XMIT_DST_RELEASE`/`_PERM`、置 `IFF_NO_QUEUE` | `IMQ726:imq_setup 0x1003a0`（4 个 store、`+0x21c & 0xfffdffdf | 0x80000`）；`IMQSRC` L507-519；CONTRACT §2.4.1、P-10 | 5.6 patched 布局中 4 个字段为 `features(+0xc8)/hw_features(+0xd0)/vlan_features(+0xe0)/hw_enc_features(+0xe8)`（`wanted_features +0xd8` 未写）。6.18 无 `NETIF_F_LLTX`，用等价的符号集；6.18 新增的 `NETIF_F_GSO_ACCECN` 不在 7.26 mask 中，故不置位 |
| `imq_init_dev` | `alloc_netdev_mqs(0xc,"imq%d",NET_NAME_UNKNOWN,imq_setup,1,1)`；写 priv；`netdev_ops`；`needs_free_netdev=true`；`register_netdevice`，失败 `free_netdev` 返回 `-EINVAL` | `IMQ726:0x100f60`（objdump 证实 `w4=w5=1`）；CONTRACT §2.3.4/§2.4.1；D5 | 设备名由内核按 `imq%d` 顺序分配，注册顺序 = type0 全量→type1→type2，故全局编号与 `type*n+num` 一致 |
| `imq_init_module` | `n=num_online_cpus(); if(n>1&&n<8)n=8;`；动态分配 3 个指针数组；先 type0 全量再 type1/type2；失败路径 `rtnl_unlock` 后 `imq_cleanup_devs()`；成功后 `try_module_get(THIS_MODULE)` | `IMQ726:0x100f60`；`IMQSRC` L631-673；CONTRACT §2.3.3；DESIGN B2 | 不加 WP11 的 `min=1/max=64` 夹取（7.26/GPL 无）。自持有为 WP11 既定偏离 D13，moduler 启动清理兼容 |
| `imq_cleanup_devs` | `rtnl_lock`；逐 type 对非 NULL 设备 `unregister_netdevice_queue(dev,NULL)`；`kfree` 数组并置 NULL | `IMQ726:imq_cleanup_devs 0x100400`；`IMQSRC` L551-570；D6 | 7.26 用批量接口而不是 `unregister_netdevice` |
| `imq_open` | `enable_hooks` 时：首个 open `nf_register_net_hooks(&init_net,imq_hooks,4)`，失败 `-EINVAL`；成功 `open_devs++`；随后 `netif_start_queue` | `IMQ726:imq_open 0x1006e0`；`IMQSRC` L481-490；CONTRACT §2.4.2 | 注册在 `netif_start_queue` 之前，与 vendor 一致 |
| `imq_close` | `netif_stop_queue`；`enable_hooks` 时 `--open_devs==0` 调 `nf_unregister_net_hooks(...,4)` | `IMQ726:imq_close 0x100660` + `0x1006bc`；`IMQSRC` L492-499 | `open_devs` 只在启用钩子时计数，避免 `enable_hooks=0` 时注销空注册 |
| `imq_hooks[4]` | 指定初始化器：`PF_INET` LOCAL_IN/POST_ROUTING、`PF_INET6` LOCAL_IN/POST_ROUTING；hook `imq_hook/imq_hook6`；priority `NF_IP_PRI_IMQ`（`<linux/ros_fastpath.h>`，值 0x7ffffffe） | `KO726 imq.ko .data 0xa0` + `.rela.data`；`IMQSRC` L419-444；CONTRACT §2.4.2、D9；WP-B `B-kernel.patch` | 6.18 `nf_hook_ops` 有 `list/rcu/hook_ops_type` 前缀，禁止复制 5.6 `.data`；vendor `netfilter_ros.h` 未随 GPL 发布，WP-B 已把 `NF_IP_PRI_IMQ` 补进 6.18 `ros_fastpath.h`，imq.c 直接 include 使用 |
| `imq_hook` | `skb->dev` 为空时 `skb_dst(skb)->dev`，否则 `st->out`，再空则 printk+`WARN_ON_ONCE`；`layer7seen=(st->hook==NF_INET_POST_ROUTING)`；`local_bh_disable` 中循环 `imq_try_queue(skb,st->okfn,i)`，`ret!=NF_ACCEPT` 立即返回；结束 `NF_ACCEPT` | `IMQ726:imq_hook 0x1009d0`；`IMQSRC` L336-405；CONTRACT §2.4.3 | 7.26 在最终无 dev 时 `BUG()`；本实现沿用 GPL 的 `WARN_ON(1)` 语义并只报一次（WP12 硬化，见 §6） |
| `imq_hook6` | 先 `skb->protocol=htons(ETH_P_IPV6)`，再调 `imq_hook` | `IMQ726:imq_hook6 0x100c88`；`IMQSRC` L407-417 | 修复本地生成 IPv6 包 protocol 置位过晚 |
| `imq_try_queue` | `res={0}`；type0 `fw_lockless_classify(skb,NULL,&res)`；type1/2 `linear_lockless_classify(skb,priv->clstreeid,&res)`；未命中 `NF_ACCEPT`；命中后 `skb_dst_force`→`skb->okfn=okfn`→`skb_orphan`→`imq_save_cb`→`destructor=imq_destructor`→`dev_hold`→`imq_enqueue`；成功 `NF_STOLEN`，失败 `dev_put`+`destructor=NULL`+`imq_restore_cb` 后 `NF_ACCEPT` | `IMQ726:0x1009d0` 命中段（0x100a74 起）；`IMQSRC` L285-333；CONTRACT §2.4.3/§2.4.4 | 分类表全局、不区分 imqN；目标队列是 filter 内保存的 `res.qdisc` |
| `imq_enqueue` | `spin_lock(qdisc_lock(q))`；classid!=0：槽存在则 `enqueue_classified(skb,q,&to_free,classid)`，槽缺失 `ret=false`（**不回退** `q->enqueue`）；classid==0：`q->enqueue` 且忽略返回值；`skb_iif && !*depth` 时 qdisc 锁内 `q->ops->dequeue` 最多 4 个；解锁后 `kfree_skb_list(to_free)`；有出队则 `*depth++`、逐包 `imq->netdev_ops->ndo_start_xmit`、`*depth--`；否则 `__netif_schedule(q)`；返回 `ret` | `IMQ726:0x100770/0x100cf8/0x100934`（锁字 q+0xac、`ops->dequeue` ops+0x30、`enqueue_classified` ops+0x88）；`IMQSRC` L174-236；CONTRACT §2.4.5 | 返回值契约：1=已消费（入队成功或叶子已丢弃）；0=未消费，调用方必须重注入。`skb_iif==0` 的本地生成包永不立即出队（GPL L139-171 的 TCP 死锁回退） |
| `imq_xmit` | `next=priv->type+1`；`next>=3` 直接 `imq_reinject`；否则取 `imq_devs[next][0]`，只用 `linear_lockless_classify` 再分类；未命中或 enqueue 失败均 `imq_reinject`；返回 `NETDEV_TX_OK` | `IMQ726:imq_xmit 0x100948`；`IMQSRC` L238-283；CONTRACT §2.4.6 | 级联下一类型永远不是 type0，故此处不调 fw |
| `imq_save_cb`/`imq_restore_cb` | 两块 24B：`copy=orig; zero orig` / `orig=copy; zero copy` | `IMQ726:0x1009d0`/`imq_reinject 0x100480`（3×8B 拷贝）；CONTRACT §2.4.4；U6 已闭环 | `struct inet6_skb_parm` 6.18 = 24B（K6 `include/linux/ipv6.h`），2×24=48=`sizeof_field(sk_buff,cb)` |
| `imq_destructor` | 只 `dev_put(skb->dev)` | `IMQ726:0x100ca0`（仅 dev 引用计数减）；CONTRACT §2.4.4；D3 | 不恢复 cb、不调用原 destructor：`skb_orphan()` 进入时已消费原 destructor |
| `imq_reinject` | destructor 匹配：`dev_put`+restore cb+`destructor=NULL`；不匹配：默认 `WARN_ON_ONCE`+安全 restore（`CONFIG_ROS_IMQ_STRICT_REINJECT=y` 时还原 vendor 的 net_ratelimit+printk+skb_dump+BUG）；随后 `imq_universal_client_hook`，true 才 `skb->okfn(&init_net,NULL,skb)` | `IMQ726:imq_reinject 0x100480`；`IMQSRC` L117-135；CONTRACT §2.4.7；DESIGN B4/K2 | 7.26 恢复后 destructor 置 NULL，不是 orig_destructor（D2/D3） |
| `imq_universal_client_hook` | 非 IPv4 或 `!layer7seen` → true；IPv4 POST_ROUTING：`rcu_read_lock` 取 `init_net.nf.hooks_ipv4[NF_INET_POST_ROUTING]`，判空，`nf_hook_entries_get_hook_ops(e)`，找到 `&imq_hooks[1]` 后从 i+1 手工执行；`NF_DROP`→`kfree_skb`+false；`NF_ACCEPT`→继续；其他→WARN+drop+false；每个钩子 `nf_hook_state{.in=NULL,.out=skb->dev,.okfn=skb->okfn}` | `IMQ726:0x100480` 尾部；`IMQSRC` L446-479；CONTRACT §2.4.7；P-11/U7 | 6.18 加 `rcu_read_lock` 与 `e!=NULL` 防御（vendor 未做）。手工续跑绕过 `nf_hook_slow` 的 trace/accounting，见 §6 |
| `enable_hooks` | `module_param(bool,0444)`，默认 1；0 时 open/close 不注册/注销，设备模型保持 WP11 行为 | DESIGN §2.3 回退开关 | 只读权限保证 open/close 计数不会因运行时切换而失衡 |
| 模块 init/exit 日志 | init 打印设备数/钩子状态；首个 open 打印钩子注册；exit 保留 vendor `printk("imq: exit module\n")` | vendor init/cleanup 0x100f60/0x101100 | 日志是 WP12 诊断增量，不改变包路径行为 |

---

## 3. 与 GPL 7.25.1 的差异清单（7.26 为准）

| # | 项目 | 7.26 | GPL 7.25.1 | WP12 落地 |
|---:|---|---|---|---|
| D1 | `imq_skb_cb` | `2×inet6_skb_parm`，无 `orig_destructor` | `2×parm + void (*orig_destructor)`、`static_assert` | 按 7.26；`BUILD_BUG_ON(sizeof>48)` |
| D2 | 进入时 orphan | `skb_orphan(skb)`（调用原 destructor、清 sk） | 无 | 按 7.26 |
| D3 | destructor | 只 `dev_put(skb->dev)` | 还恢复 orig destructor/cb | 按 7.26；reinject 恢复 destructor=NULL |
| D4 | reinject 检查 | destructor 不符 → ratelimit+printk+skb_dump+BUG | 无 | 默认 WARN+安全 restore；`CONFIG_ROS_IMQ_STRICT_REINJECT=y` 还原 |
| D5 | 分配 | `alloc_netdev_mqs(0xc,...,1,1)` | `alloc_netdev(12,...)` | 用 `alloc_netdev_mqs` |
| D6 | 清理 | `unregister_netdevice_queue(dev,NULL)` | `unregister_netdevice` | 用批量接口 |
| D7 | features | `0x7ffff1869` 写 4 个字段（含 LLTX、bit16..34 全部 GSO 位） | 只写 `dev->features`，符号子集 | 4 个字段都写；去掉已删除的 LLTX；按 7.26 补齐全部 GSO 位 |
| D8 | `skb_bin` | 未使用（UND 无 `skb_bin_*`） | 只 include | 不移植 |
| D9 | 优先级常量 | `0x7ffffffe`（原始字节） | `NF_IP_PRI_IMQ`（头文件未发布） | 用 WP-B 在 `<linux/ros_fastpath.h>` 新增的 `NF_IP_PRI_IMQ`（==0x7ffffffe） |
| D10 | 自持有 | 无 | 无 | 保留 WP11 的 `try_module_get`（D13，moduler 兼容） |
| D11 | 失败返回值 | `-EINVAL` | `-EINVAL` | 一致 |
| D12 | `inet6_skb_parm` 大小 | 24B（3×8 拷贝） | 注释 16B、构建下 20B | 6.18 为 24B，两字段布局 48B |
| D13 | 设备数夹取 | 无 | 无 | 删除 WP11 的 min/max 夹取，仅保留 7.26 的 `n>1&&n<8→8` |
| D14 | priv/mtu 访问 | `alloc_netdev_mqs(...,1,1)`；`tx_queue_len=0` | `alloc_netdev` | 字段名访问；`tx_queue_len` 用 6.18 字段 |

WP12 相对 vendor 的显式硬化/增量（均在源码注释中标出）：

- `imq_hook` 最终 `skb->dev==NULL`：vendor BUG → `WARN_ON_ONCE` 后继续（沿用 GPL 语义）。
- 手工续跑：增加 `rcu_read_lock()` 与 `e==NULL` 判空；非 `NF_ACCEPT/DROP` 返回 → WARN+`kfree_skb`（vendor BUG，K12）。
- reinject destructor 不符：默认 WARN+安全 restore，不 panic（K2）。
- 日志：init/钩子注册/注销各一条 `pr_info`（不影响数据面）。
- `enable_hooks` 模块参数（7.26 无；DESIGN 要求的回退开关）。

---

## 4. 6.18 适配点

1. `struct nf_hook_ops`（K6 `include/linux/netfilter.h`）新增 `list/rcu/hook_ops_type` 前缀 → 指定初始化器。
2. `qdisc_lock(q)` 在 6.18 为 `&q->q.lock`（K6 `sch_generic.h`），不是 5.6 的裸 q+0xac。
3. `Qdisc` 有 `enqueue`/`dequeue` 函数指针（qdisc_alloc 从 ops 缓存）；`Qdisc_ops` 有 `dequeue`。源码按契约使用 `q->enqueue`、`q->ops->dequeue`。
4. `Qdisc_ops.enqueue_classified` 槽已由 WP-C1 落地（`wp12/kernel/C1.patch`，K6 realdev 已应用）：在 `dump_stats` 后新增 `dump_stats_ext` + `enqueue_classified`，签名 `int (*)(struct sk_buff *, struct Qdisc *, struct sk_buff **, u32)`；imq 源码按该字段访问。
5. `skb->okfn` / `skb->layer7seen` 已由 WP-B 落地（`wp12/kernel/B-kernel.patch`）：`int (*okfn)(struct net *, struct sock *, struct sk_buff *); __u8 layer7seen:1;`；`nf_reset_ct()` 清 layer7seen、`__nf_copy()` 复制 okfn；imq 源码按该字段访问。字段位置/类型已与补丁逐行核对。
6. 分类结果 16B：`{u32 classid; u32 pad; struct Qdisc *qdisc;}` 由 WP-C1 直接定义在 `<net/sch_generic.h>`（带 `static_assert(sizeof==16)` 与 `offsetof(qdisc)==8`）；imq.c 直接使用该 struct（`res={0}` 后传 `&res`），不再保留私有副本。`linux/ros_fastpath.h` 中 `dev_lockless_classify_t` 也已改为该 struct 指针。
7. `skb_orphan`/`skb_dst_force`/`dev_hold`/`dev_put`/`__netif_schedule`/`kfree_skb_list` 均用 6.18 公开 API。
8. `alloc_netdev_mqs` 为 6 参数；`unregister_netdevice_queue(dev,NULL)` 可用。
9. 手工续跑的首参：7.26 传 `ops[i]`（nf_hook_ops 指针）作为 hook priv，而 6.18 `nf_hook_entry_hookfn()` 正常路径传 `reg->priv`（`net/netfilter/core.c` 的 `new->hooks[].priv = reg->priv`）。为保持官方二进制行为，imq.c **仍传 `ops[i]`**；当前 imq 之后只有 IPv4 conntrack confirm（priority INT_MAX，`nf_confirm`），忽略 priv，故安全。此差异登记 P-11 冒烟确认；若后续有依赖 priv 的钩子挂在 0x7ffffffe 之后，需要重新裁决。

---

## 5. 外部符号依赖（编译前置）

imq.ko 的 UND 解析依赖：

| 符号/字段 | 提供方 | 说明 |
|---|---|---|
| `fw_lockless_classify` | `cls_fw.ko`（WP-C C3a） | 7.26 `__ksymtab` 非 GPL 分区；`EXPORT_SYMBOL`。原型：`void fw_lockless_classify(struct sk_buff *, void *arg, struct ll_classify_result *)`；`arg==NULL` 表示全局 `fw_default_head`（C3b） |
| `linear_lockless_classify` | `cls_linear.ko`（WP-C C4a） | `EXPORT_SYMBOL`。原型：`void linear_lockless_classify(struct sk_buff *, u32 clstreeid, struct ll_classify_result *)`；clstreeid 是 0/1 整数，不是指针 |
| `skb->okfn` | K6 WP-B B1 内核补丁 | `struct sk_buff` 新字段，imq 进入时保存 `st->okfn`，重注入时调用 |
| `skb->layer7seen` | K6 WP-B B1 内核补丁 | 1-bit 字段；`imq_hook` 按 `hook==POST_ROUTING` 置位；cls_linear 读取 |
| `Qdisc_ops.enqueue_classified` | K6 WP-C C1 内核补丁 | 槽位存在性决定 imq 的 classified 路径；imq 不回退 `q->enqueue` |
| `nf_hook_entries_get_hook_ops`、`init_net.nf.hooks_ipv4[]` | 6.18 内核原生 | 手工续跑只用公开 API/字段 |

`dev_lockless_classify` 与 `q->lockless_classify_arg` 只用 egress 快路径，imq 不依赖。

**加载顺序**：`cls_linear → cls_fw → imq`（7.26 由 rmmod 逆序反推；imq.ko UND 直接引用两个分类器符号；RouterOS net 不 insmod 这三者，由 initrd 保证）。

**standalone 构建命令**（编译阶段由主 agent 触发；工具链与 build_all.sh 一致）：

```bash
K=/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev   # 必须已带 WP-B/WP-C1 补丁
W=/home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod
T=/home/free/xg-040g-md/src/ponwrt/staging_dir/toolchain-aarch64_cortex-a53_gcc-14.4.0_musl
export PATH=$T/bin:$PATH STAGING_DIR=$T

# 先构建提供导出符号的两个模块（cls_linear 由 WP-C 新建）
make -C "$K" M=$W/cls_linear ARCH=arm64 CROSS_COMPILE=aarch64-openwrt-linux-musl- modules
make -C "$K" M=$W/cls_fw     ARCH=arm64 CROSS_COMPILE=aarch64-openwrt-linux-musl- modules

# imq：把两个 Module.symvers 作为额外符号表
make -C "$K" M=$W/imq ARCH=arm64 CROSS_COMPILE=aarch64-openwrt-linux-musl- \
  KBUILD_EXTRA_SYMBOLS="$W/cls_fw/Module.symvers $W/cls_linear/Module.symvers" modules
```

注意事项：
- 若编译器报告 `struct sk_buff has no member okfn/layer7seen` 或 `Qdisc_ops has no member enqueue_classified`，说明内核树未带 WP-B/WP-C1 补丁，不是 imq 源码错误。
- 若链接阶段 `fw_lockless_classify`/`linear_lockless_classify` 未解析，检查两个 Module.symvers 路径与“先分类器后 imq”的构建顺序。
- `CONFIG_ROS_IMQ_STRICT_REINJECT` 默认不定义；需要逐字节复刻 vendor 异常路径时用 `ccflags-y += -DCONFIG_ROS_IMQ_STRICT_REINJECT` 单独构建调试镜像。

---

## 6. 待证点与风险

| 编号 | 内容 | 当前处置 | 验证建议 |
|---|---|---|---|
| P-10 | `imq_setup` 4 个 feature 字段名/偏移（5.6 `+0xc8/+0xd0/+0xe0/+0xe8`） | 按 5.6 patched 布局推定为 `features/hw_features/vlan_features/hw_enc_features`，6.18 用字段名写入；mask 去 LLTX | `ip -d link show imq0` 对照 vendor 行为；如需逐位对齐可 `pahole` 记录 6.18 布局 |
| P-11 / U7 | 6.18 手工续跑 POST_ROUTING 钩子的可行性（`nf_hook_entries` 布局/trace/accounting 与 5.6 不同；vendor 未加 RCU/判空） | 只用 `e->num_hook_entries`、`nf_hook_entries_get_hook_ops()` 公开 API；加 `rcu_read_lock`+判空；独立辅助函数 `imq_run_later_postrouting_hooks()` | 首个冒烟镜像：IPv4 POST_ROUTING 必须仍执行 imq 之后的 conntrack confirm（`nf_confirm`, priority INT_MAX）；失败则调研 `nf_hook_slow` 等价路径 |
| P-12 / U9 | `layer7seen` 在 6.18 的位域位置 | 作为普通 `__u8:1` 字段使用，不依赖偏移；语义同 7.26 | 构建期 offset/pahole + 板上 cls_linear oif 计算验证 |
| U6（已闭环） | cb 大小 | `inet6_skb_parm`=24B，2×24=48=`sizeof_field(sk_buff,cb)`；`BUILD_BUG_ON` 硬校验 | 编译期即验证 |
| K2 | reinject destructor 不匹配路径 | 默认 `WARN_ON_ONCE`+安全 restore，不 BUG；严格配置可恢复 vendor | 冒烟阶段观察 WARN；异常注入不在一期 |
| K12 | vendor 异常路径的 `skb_dump`/`BUG` 全套 | 仅 strict 配置保留；默认降级 | 同上 |
| D13 | `try_module_get` 自持有 | 保留 WP11 行为，已知偏离 vendor | `/proc/modules` 引用计数；moduler 清理后设备仍在 |
| — | `imq_hook` 最终 `skb->dev==NULL` 时 vendor `BUG()` | 改为 `WARN_ON_ONCE` 后继续（GPL 7.25.1 语义） | 观察 dmesg；af_packet 场景 |
| — | 手工续跑 `nf_hook_state.net` 保持 0（vendor 同） | 后续钩子目前只有 conntrack confirm（用 `nf_ct_net(ct)`，不读 state->net），故安全 | P-11 冒烟同时确认 |
| — | 6.18 新增 `NETIF_F_GSO_ACCECN` | 7.26 mask 无此位，故不置位 | 与官方 feature dump 对照（可选） |

---

## 7. 冻结/合规声明

- 未修改 `$W` 下其它模块目录；未修改 K6；未修改 `build_all.sh`/`verify.sh`。
- 未修改 WP11 基线 `staging/wp11/`。
- 未做任何 git 操作（R-09）。
- 未访问板卡、`/srv/tftp`、`/home/free/real`；未修改既有文档/NOTES。
- 本阶段只写源码，未编译（K6 字段/槽与分类器导出符号由并行 WP 落地）。
