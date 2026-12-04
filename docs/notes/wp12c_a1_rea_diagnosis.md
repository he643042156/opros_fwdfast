# WP12c A.1 — Queue Tree（cls_fw C3）负结果 REA 诊断报告（只读）

- 日期：2026-11-30 UTC
- 范围：WP12b（Boot #3/#4，#134 + wp12b.itb）中 `/queue tree parent=global packet-mark=...` 计数器全 0 的根因取证；Task 2 A.2 工具调查
- 方法：R-01（官方 7.26beta7 二进制为准）、R-10（地址/文件/偏移可复核）；仅读取 ax3lab 上的语料、源码、内核树与 board3/board4 证据，未接触板卡
- 语料根：`$R=/home/free/xg-040g-md/fwdfast_rea`；`$W=$R/work/fwdfast_kmod`；`$K=$R/ros-kernel/linux-6.18.60-realdev`
- 用户态 net 语料：`$R/work/pseudocode_user/nova__bin__net/functions/`（decompile-index target sha256 `fc7ab1e5a2ac23ad363a9239bd15ca71440932f12adda264653d894be9029c95`，与板上 `/ros/nova/bin/net` 同一文件）
- 内核模块语料：`$R/work/pseudocode/lib__modules__5.6.3__net__sched__cls_fw/functions/`、`...__drivers__net__imq/functions/`、`...__net__netfilter__xt_mark/functions/`、`...__net__netfilter__xt_misc/functions/`

---

## 0. 结论速览（先读这里）

### 0.1 已证实（有地址/字节/文件证据）

1. **官方 net 的 fw 过滤器报文是“qdisc 根块 + 12 位 handle + TCA_FW_CLASSID”**：
   `RTM_NEWTFILTER(0x2c)`，`flags=0x0601`，`tcm_family=0`，`tcm_info=0x00010300`（prio 1、protocol htons(ETH_P_ALL)），`tcm_parent=device+0x48`（HTB qdisc handle，WP12e 实测为 `0x00030000`），`tcm_handle=packet-mark 对象的数值(+4)`，kind `"fw"`，`TCA_OPTIONS={TCA_FW_CLASSID=节点 classID}`（WP12e 实测 `0x00030004`）。
   证据：`NET:0x934dc`、`NET:0x978dc`、`NET:0x99774`、`NET:0x9a6d8`；见 §2.2。

2. **包标记（packet mark）是 12 位命名空间，放在 `skb->mark` 的 bit23:12**：
   官方 net 编译 `action=mark-packet` 时下发 `target=MARK, revision=3, targetsize=12`，数据 `{mark=(v & 0xfff) << 12, mask=0x00fff000, invert}`；内核 target 语义为 `skb->mark = (skb->mark & ~mask) ^ mark`。`cls_fw` 读取 `id=(skb->mark>>12)&0xfff` 与之配套。
   证据：`NET:0xb250c` case 0x1e（反汇编 `0xb2534-0xb2574`，含 `andne r3,r2,r3,lsl #12`，mask 字面量 `0x00fff000` 位于 `0xb2754`）；ebtables 编译器 `0xa4bcc-0xa4bf4` 同编码；见 §2.4。

3. **mark 值域与 0 保留**：net 启动时建三张 mark 名表：`+0x5c0` 范围 `0..0xfff`（packet mark）、`+0x5c4` 范围 `0..0xffff`、`+0x5c8` 范围 `0..0x7ffe`，并预置 `"no-mark"=0`；新名字由 `ASecMap::add` 从 Allocator 分配 id，因此用户包标记首个值 ≥1，且 ≤0xfff。
   证据：`NET:0x24cbc`（`FUN_0001f174(pvVar10,0,0xfff)`、`"no-mark"`、`FUN_0002043c(...,0)`）、`libumsg.so:0x515c8 ASecMap::add`（`obj+4==0xffffffff` 时 `Allocator::allocate()` 并回写 `obj+4`）；见 §2.4。

4. **`parent=global` 确实落在 imq type-0 设备上，安装位置不是物理口**：
   队列节点父值 `0xfffff4` 是 “global” 哨兵；`NET:0x9bf78` 从队列管理器 `DAT_001d369c+0x760` 的第一组向量取一个接口键（`entry+0x10`），`NET:0x9afc8` 证明这些 entry 带 `+0x74=imq 编号`；随后 `FUN_0009a538` 在接口树中取/建接口对象，`FUN_00097090` 得到内核 ifindex。板上 dmesg 在同一秒出现 “imq: netfilter redirect hooks registered (4)” 与 “htb: WP11 init … class 30000/30004”，与 net 在 imq 上建 HTB qdisc/class 的行为一致。
   证据：`NET:0x9bf78`、`NET:0x9afc8`、`NET:0x9a538`、`NET:0x9a6b0`、`NET:0x99774`、`NET:0x94240`、`NET:0x93fb8`；board4：`staging/wp12/board4/tree/dmesg_after_tree_add.txt`；见 §2.5。

5. **HTB 的 `block->q` 在根/类块都是 HTB Qdisc 本身**：
   `htb_init()` `tcf_block_get(&q->block,&q->filter_list,sch,…)`；`htb_change_class()` `tcf_block_get(&cl->block,&cl->filter_list,sch,…)`；`tcf_block_create()` 在非 shared 时 `block->q=q`；`tcf_block_q()` 返回 `block->q`。因此 `fw_change()` 里 `f->qdisc = tcf_block_q(tp->chain->block)` 拿到的是 HTB qdisc，imq 以 `{classid,qdisc}` 调 `htb_enqueue_classified()` 正确。
   证据：`$K/net/sched/sch_htb.c:1219/2022/2270/739/313`，`$K/net/sched/cls_api.c:1028/1270/1479/1548`，`$K/include/net/pkt_cls.h:86`；见 §2.7。

6. **imq type-0 路径与厂商一致，没有 `skb->dev/skb_iif/layer7seen` 额外门控**：
   厂商 `IMQ726:0x1009d0` 的循环固定先跑 type0：`fw_lockless_classify(skb,0,&res)`，`classid==0` 才进入 type1/2；命中后 `skb_dst_force`、保存 okfn、orphan、保存 cb、装 destructor、dev_hold、`FUN_00100770(skb,imq_dev,qdisc,classid)` 入队；`IMQ726:0x100934` 中 `classid!=0` 时仅走 `q->ops->enqueue_classified`（`q->ops+0x88`），缺失则该包不算被消费。`$W/imq/imq.c` 逐点对应。
   证据：`$R/work/pseudocode/lib__modules__5.6.3__drivers__net__imq/functions/0x1009d0.c`、`0x100934.c`；见 §2.6。

### 0.2 关键新发现（超出原任务范围，但直接决定负结果）

**出厂 6.18.60 内核没有官方 net 需要的 `MARK` revision 3 target。**

- net 请求：`FUN_000abb0c(param_2,"MARK",0xc,3)`（`NET:0xb250c` case 0x1e）；`FUN_000abb0c` 把 revision 写进扩展 `+31` 字节（标准 `xt_entry_target` 布局：size@0、name@2..30、revision@31、data@32；见 `0xabb0c` 反汇编与核内 `struct xt_entry_target`）。
- 板载内核（wp12b.itb 内 kernel 与树内 `vmlinux` 的该数据块逐字节一致）的 `mark_tg_reg` 仅两个 entry：`name="MARK", rev=2, targetsize=8, family=IPv4/IPv6`（`vmlinux` 地址 `ffffffc0825f21b0`，0x80 字节/entry；`rev@+0x2d=2`，`targetsize@+0x68=8`，`family@+0x7a=2/10`）。`xt_register_targets(...,2)` 在 `mark_mt_init`（`ffffffc080c4c038`）可见。
- `.config`：`# CONFIG_NETFILTER_XT_TARGET_MARK is not set`，但 `CONFIG_NETFILTER_XT_MARK=y`/`CONFIG_NETFILTER_XT_MATCH_MARK=y` 使 `xt_mark.c` 仍注册其 target 表（该源文件无条件 `xt_register_targets()`）。**只有 rev2，没有 rev3**。
- initrd 内只有 `ros/lib/modules/5.6.3/kernel/net/netfilter/xt_mark.ko`（厂商 5.6.3，rev2+rev3 都有），**没有 6.18.60 的 xt_mark.ko**；`CONFIG_MODULE_FORCE_LOAD` 未开，`libumsg.so` 的 `insmod` 以 `finit_module(fd,param,0)` 调用（`libumsg.so:0x42d78`，flags=0），vermagic 不匹配会 `pr_err`；dmesg 无 “version magic”，测试结束后的 `/proc/modules` 也无 `xt_mark`。
- 结论：按静态证据，net 的 `-t mangle … -j MARK --set-xmark …/0xfff000` 规则应因 `xt_request_find_target(NFPROTO_IPV4,"MARK",3)` 返回 `-ENOENT` 而整表 `IPT_SO_SET_REPLACE` 失败，**MARK target 不会执行，`skb->mark` 保持 0**。
- **但** board4 证据显示 mangle 规则最终不再是 INVALID 且计数增长（+42,662 pkt / +63,305,389 B）。这与上述静态结论矛盾，必须用板上实验裁决（见 §5）。两种解释：
  - (i) 标记实际未写入；mangle 计数器来自另一条内核规则/映射错位（规则初次显示 “I - INVALID” 支持“安装失败过”）；
  - (ii) 存在未发现的 rev3 提供者（当前证据不支持：initrd 全模块扫描无 `MARK` target、`/proc/modules` 无 xt_mark、无 force-load）。

### 0.3 根因判定（按证据强度排序）

| 级别 | 根因 | 证据强度 | 说明 |
|---|---|---|---|
| **R1** | `action=mark-packet` 的 MARK rev3 target 未生效，`skb->mark` 未被写入，`fw_classify` 得到 id=0，无法命中 handle=v(≥1) 的过滤器 → HTB `enqueue_classified` 从未执行 → tree 计数全 0 | 强（内核静态 + 配置 + 模块清单）；但被 mangle 计数器矛盾 | 若板上 A/B 证明 mark 未写，则单独即可解释负结果 |
| **R2** | `$W/cls_fw/cls_fw.c` 的 `handle==0 → classid` 兼容分支与厂商不一致（P-03/U3）；厂商原样存 `tcm_handle` | 代码已证实有差异；本测试**未触发**（mark 0 保留给 no-mark，用户标记 ≥1） | 必须删除，恢复冻结对齐；否则将来 handle=0 的过滤器会被错误改写 |
| **R3** | 端口 `fw_hash` 与厂商 `FUN_00100310` 不同（12 位键 3840/4096 不同） | 已证实有差异；本拓扑**自洽**（安装/查询都用端口 hash） | 不是本次根因，但违反“对齐官方二进制”；若将来有官方 hash 消费方或需要与厂商对象互操作则致命 |
| **R4** | P-05 “parent=global 装错接口” | **不成立**：已证实装到 imq type0，端口 `qdisc_dev(q)->name` 以 "imq" 开头的判断能命中全局头 | — |
| **R5** | (f) `tcf_block_q(block)` 为 NULL/取到类叶子 qdisc | **不成立**：根/类 block 的 `block->q` 都是 HTB qdisc；net 的 parent 是 `3:0`（minor=0），走 `q->block` | — |
| **R6** | imq type0 有 dev/iif/layer7seen 门控导致跳过 | **不成立**：厂商与端口实现均无此门控 | — |

---

## 1. 证据基线与可复核哈希

| 对象 | 路径 | SHA-256 |
|---|---|---|
| 端口 cls_fw 源 | `$W/cls_fw/cls_fw.c`（708 行） | `2571efbb6c4a4d3b00640b37f56e053973d3378a6beb69a8da2b6e9d851b17cc` |
| 端口 cls_fw.ko | `$W/cls_fw/cls_fw.ko` | `c911e262b7d6b9ec451b9c2bc9e0c9b0c5dc61b803dcb4462da210da9cb32cac` |
| 端口 imq 源 | `$W/imq/imq.c` | `b645657685a61c4ec11352da9e5aee3947c509cfe41de178530022ae7cbb891d` |
| 端口 imq.ko | `$W/imq/imq.ko` | `3022f0320856f2798937d21d7c9d48f4660f6fb94899c00f76b9111158732d87` |
| 厂商 cls_fw.ko（5.6.3） | `$R/work/rootfs/lib/modules/5.6.3/net/sched/cls_fw.ko` | `fa2e6ada34cfc2557bdd0da7036b3274ad4d8931db94cb8f8d3f3e823f2c1331` |
| 厂商 imq.ko（5.6.3） | `$R/work/rootfs/lib/modules/5.6.3/drivers/net/imq.ko` | `3954dc25d291d3cdc45ee807a819b02e4203489074883b568d615addc4d4508e` |
| 厂商 xt_mark.ko（5.6.3） | `$R/work/rootfs/lib/modules/5.6.3/kernel/net/netfilter/xt_mark.ko` | `01b45b053091838f19df2db229754784dbc826fa6e18a4ea6fcc22a5fd2a77d7` |
| 官方 net（7.26beta7） | `$R/work/rootfs/nova/bin/net` | `fc7ab1e5a2ac23ad363a9239bd15ca71440932f12adda264653d894be9029c95` |
| 板载 wp12b.itb | `/srv/tftp/xg-md/xg-md-fwdfast-p0-wp12b.itb` | `9aa6a8aada7547a53f39c604d8208c80d0d5f508cefb3d7eccf2ba80dc78a66e` |
| compat initrd（wp12a） | `/home/free/xg-ros/build/initrd-fp-p0-wp12a.cpio` | `b0825acb87a3a071ed180bfdcd14fc928baa66e7843a27a37100e2b616d3868d` |

板上原始证据（只读引用）：

- `staging/wp12/board4/tree/first_run_transcript.txt`、`transcript.txt`、`mangle_before.txt`、`mangle_after.txt`、`followup_mangle_*.txt`、`dmesg_after_tree_add.txt`、`dmesg_after_tree_traffic.txt`
- `staging/wp12/board4/final/modules_final.txt`、`dmesg_final_state.txt`
- `staging/wp12/board4/00_preflight/mounts.txt`、`df.txt`、`tc_probe.txt`
- `staging/wp12/board3/probe/transcript.txt`（`tc: not found`）
- 预算台账：`staging/wp12/BOARD_BOOT_LEDGER.md`

板上关键观测（board4/tree）：

- mangle 规则添加后首帧：`Flags: I - INVALID`、0/0，`n_rules=0`；
- 队列树添加后：mangle 规则不再带 I；100M UDP 后 `bytes=63,305,389 packets=42,662`；
- 同窗口 lan3：`rx-bytes +64,031,634`、`rx-packet +42,243`；
- queue tree：`bytes=0 packets=0 dropped=0 rate=0`；
- dmesg（同一秒）：`imq: netfilter redirect hooks registered (4)`、`htb: WP11 init … class 30000 parent 30000`、`class 30004 parent 30000 … level=0`。

---

## 2. Task 1 — cls_fw / NET / MARK / IMQ / HTB 深挖

### 2.1 厂商 `cls_fw` 函数与 `$W/cls_fw/cls_fw.c` 逐一对位

厂商语料：`$R/work/pseudocode/lib__modules__5.6.3__net__sched__cls_fw/functions/`。厂商模块未 strip，符号可对照（`.text` 偏移：`fw_classify=0x1c`、`fw_get=0xe8`、`fw_delete=0x1e0`、`fw_destroy=0x35c`、`fw_change=0x420`；Ghidra 地址 = `0x100310 + .text 偏移`）。

| 厂商函数 | 地址 | 语料文件 | 端口实现 | 对齐结论 |
|---|---|---|---|---|
| hash | `0x100310` | `0x100310.c` | `fw_hash()` | **不一致**（见下） |
| `fw_classify` | `0x10032c` | `0x10032c.c` | `fw_classify()` | 语义大体一致；端口保留 6.18 old-method/indev/exts |
| `fw_lockless_classify` | `0x100398` | `0x100398.c` | `fw_lockless_classify()` | 一致（id/哈希/`f+0x18`/`f+0x20`） |
| `fw_get` | `0x1003f8` | `0x1003f8.c` | `fw_get()` | 一致（哈希除外） |
| `fw_delete` | `0x1004f0` | `0x1004f0.c` | `fw_delete()` | 语义一致；内存回收路径 6.18 化 |
| `fw_destroy` | `0x10066c` | `0x10066c.c` | `fw_destroy()` | 一致（全局头不释放、不回收；仅私有头释放） |
| `fw_change` | `0x100730` | `0x100730.c` | `fw_change()` | 关键差异见 §2.1.7 |

#### 2.1.1 厂商 hash `FUN_00100310`（`0x100310.c`）

```
uVar1 = (uint)x;
return ((((x >> 9) & 0x7fffff) ^ (x >> 0x12)) & 0x1ff)
       ^ (x & 0x1ff) ^ (x >> 0x1b);
```

对 12 位键（x<0x1000）退化为 `((x>>9) & 0x1ff) ^ (x & 0x1ff)`。

端口 `fw_hash()`：

```
handle ^= (handle >> 16);
handle ^= (handle >> 8);
return handle % 512;    /* HTSIZE=512 */
```

对 12 位键为 `(x ^ (x>>8)) & 0x1ff`。两者在 0..0xfff 中有 **3840/4096 个值不同**。例：`x=0x100` 厂商 0x100、端口 0x101；`x=0x200` 厂商 0x001、端口 0x002；`x=0x201` 厂商 0x000、端口 0x003；`x=0xfff` 厂商 0x1f8、端口 0x1f0。

**影响**：本测试中 filter 安装（`fw_change`）和 imq 查询（`fw_lockless_classify`）都走端口 `fw_hash`，因此**自洽**，不单独导致 miss；但这违反“官方二进制行为一致”的冻结对齐，且一旦有按厂商 hash 建表/查表的消费者（或未来对象互操作），就会全表错位。

#### 2.1.2 厂商 `fw_classify`（`0x10032c.c`）

```
root = tp->root;                       // param_2+8
if (!root) return -1;
id = (skb->mark >> 12) & 0xfff;        // skb+0xac
h  = FUN_00100310(id);
for (f = root->ht[h]; f; f = f->next)
    if (f->id == id && (classid = f->classid /*+0x18*/) != 0) {
        res->class = 0; res->classid = classid; return 0;
    }
return -1;
```

厂商 RouterOS 版**不做** `tcf_match_indev`、不执行 actions、没有 old-method（`root==NULL` 直接 -1）。端口版本保留上游 6.18 的 old-method/indev/exts，并复制 `f->res`（其中 `res.class` 可能被 `tcf_bind_filter` 绑定）。该差异只影响普通 tc 锁路径，**不影响 imq 的 lockless 路径**。

#### 2.1.3 厂商 `fw_lockless_classify`（`0x100398.c`）

```
head = arg ? arg : &DAT_001008e0;
id = (skb->mark >> 12) & 0xfff;
h = FUN_00100310(id);
for (f = head->ht[h]; f; f = f->next)
    if (f->id == id) { res[0] = f[3]; res[1] = f[4]; return; }   // classid, qdisc
```

`f[3]` = filter+0x18 classid，`f[4]` = filter+0x20 qdisc；不检查 classid 是否为 0（由 imq 侧判断）。端口实现与之一致，仅 hash 不同。

#### 2.1.4 厂商 `fw_get`（`0x1003f8.c`）

按 `FUN_00100310(param_2)` 取桶，遍历 `f->id == param_2`；`tp->root==NULL` 返回 0。端口结构相同，hash 不同。

#### 2.1.5 厂商 `fw_delete`（`0x1004f0.c`）

- O(1) 摘链：`next=*f; pprev=f[1]; *pprev=next; if (next) next->pprev=pprev;`
- `f->classid=0; DataSynchronizationBarrier; f->qdisc=0; kfree_call_rcu(f+5);`
- `*last` 初始 0，扫描 `head+0x10..head+0x1010` 任一非空则保持 0，否则置 1。

端口用列表遍历替代 `pprev`（`pprev` 仅布局保留），同样先清 classid、`smp_wmb()`、清 qdisc，再走 `tcf_unbind_filter`/`tcf_exts_get_net`/RCU work；扫描 512 桶得 `last`。语义一致，内存管理 6.18 化。

#### 2.1.6 厂商 `fw_destroy`（`0x10066c.c`）

- `head=tp->root; if (!head || head==&DAT_001008e0) return;`（全局头永不释放）
- 取 `tp->chain->block` 并做 5.6 的 `BUG_ON(block->q == NULL)` 类检查；`q+0x100 = 0`（撤销 lockless arg）
- 每桶用 pprev 摘链：`classid=0; dsb; qdisc=0; kfree_call_rcu(f+5)`
- 最后 `kfree_call_rcu(head,0)`

端口对应：全局头直接 return；私有头先 `fw_retract_arg()`，逐桶清 classid/dsb/qdisc，`tcf_unbind_filter` + `tcf_queue_work`，`kfree_rcu(head, rcu)`。一致。

#### 2.1.7 厂商 `fw_change`（`0x100730.c`）——本任务重点

厂商签名（5.6 7 参数）：`(net, in_skb, tp, base, handle /*param_5*/, tca /*param_6*/, arg /*param_7*/)`。

流程（反编译逐句）：

1. `opt = tca[TCA_OPTIONS]`（`tca+0x10`）；仅当 `opt && *arg==0` 才继续，否则返回 `-EINVAL`。→ **厂商只处理新建，不处理更新**。
2. `__nla_parse(&tb, 5, nla_data(opt), nla_len(opt)-4, &DAT_00101928, 0, 0)`；`MAX=5`。
3. 要求 `tb[TCA_FW_CLASSID]` 非空（`local_28 != 0`），否则 `-EINVAL`。
4. `fw_filter = kmem_cache_alloc(...)`；`f->id = handle`（filter+0x10）；`f->classid = nla_get_u32(tb[CLASSID])`（filter+0x18）。
5. `q = tcf_block_q(tp->chain->block)`（5.6 内联，含 BUG 检查）；`f->qdisc = q`（filter+0x20）。
6. `if (!tp->root)`：`if (!strncmp(qdisc_dev(q)->name, "imq", 3)) tp->root = &DAT_001008e0;` 否则新分配私有 head。
7. **每次 change 都** `*(q + 0x100) = head`（发布 lockless arg）。
8. 用 `FUN_00100310(handle)` 找桶；`f->next = *bucket; f->pprev = &bucket; *bucket = f; if (f->next) f->next->pprev = &f->next;`
9. `*arg = f; return 0`。

厂商**没有**：`tcf_exts_init/validate`、`tcf_bind_filter`、`res.classid`、`ifindex/INDEV` 处理、更新路径、hash 之外的 6.18 兼容代码。

端口差异（按影响排序）：

| # | 端口行为 | 厂商行为 | 影响/处置 |
|---|---|---|---|
| D1 | `if (!handle) handle = nla_get_u32(tb[CLASSID]);` | 原样 `f->id = handle` | **P-03/U3 偏差**；本测试 handle=mark 值≥1，不触发；应删除 |
| D2 | `fw_hash()` | `FUN_00100310` | 自洽但不对齐；应替换为厂商公式 |
| D3 | 支持 update（`f != NULL`） | 只允许 create | net 用 CREATE|EXCL，不触发；保留但需文档豁免 |
| D4 | `res.classid = f->classid; tcf_bind_filter(tp,&f->res,base)` | 只写 filter+0x18 | 对 imq 无影响；对普通 tc 锁路径是 6.18 需要；与契约 2.5.2 的“只对齐 +0x10/+0x18/+0x20”并不冲突，但属额外行为 |
| D5 | `nla_parse_nested_deprecated` | `__nla_parse` | 等价 |
| D6 | 需要时校验 `TCA_FW_MASK` 与 head->mask | 厂商 policy 只接受 CLASSID | net 不发 MASK；全局头 mask=0xffffffff 放行 |
| D7 | `fw_publish_arg` 仅在 `ROS_FASTPATH_QDISC_ARG` 下 | 厂商始终写 `q+0x100` | 本内核定义了该宏，等价 |

**本测试的报文**（见 §2.2）满足厂商与端口的全部 create 条件：opt 存在、CLASSID 存在、handle 非 0、qdisc 为 imq 上的 HTB qdisc → 端口会选 `&fw_default_head` 并插入。因此“filter 未安装”在代码层没有直接证据；真正可疑的是 mark 是否写入（§2.8）。

### 2.2 (a) net 下发的 `RTM_NEWTFILTER` 精确字段

函数：`NET:0x934dc`（`FUN_000934dc`，范围 `0x934dc-0x93593`），调用者 `NET:0x978dc`。

反汇编 `0x934dc` + 伪代码给出：

| 偏移/字段 | 值 | 来源 |
|---|---|---|
| `nlmsg_len` | 初始 `0x24`（36=16 nlmsghdr+20 tcmsg），发送前按 4 字节对齐更新 | `0x93514/0x93564-0x93580` |
| `nlmsg_type` | `0x002c` = `RTM_NEWTFILTER` | 字面量 `0x0601002c` @ `0x93594` |
| `nlmsg_flags` | `0x0601` = REQUEST|EXCL|CREATE | 同上 |
| `tcm_family` | `0` | `[sp+0x20]=0` |
| `tcm_ifindex` | `param_2` | `[sp+0x24]=sl`（入口 r1） |
| `tcm_handle` | `param_4` | `[sp+0x28]=r9`（入口 r3） |
| `tcm_parent` | `param_3` | `[sp+0x2c]=r8`（入口 r2） |
| `tcm_info` | `0x00010300` | 字面量 `0x00010300` @ `0x93598`；高 16 位 prio=1，低 16 位 `0x0300=htons(ETH_P_ALL)` |
| `TCA_KIND` | `"fw"`，attr type 1，长度 2 | `FUN_0002c298(msg, DAT_0018d9bb)`；`DAT_0018d9bb` 指向 `"cls_fw"` 里的 `"fw"` |
| `TCA_OPTIONS` | attr type 2，data=NULL（嵌套起点），返回头指针 `r7`，末尾回填长度 | `insert(msg,2,NULL,0)` @ `0x9353c` |
| 嵌套 `TCA_FW_CLASSID` | attr type 1，长度 4（`FUN_0002bc60` 内 `mov r3,#4`） | `0x93560` + `0x2bc60` |
| 回填 TCA_OPTIONS 长度 | `*(u16*)r7 = msg_end - r7` | `0x93580` |

调用者 `0x978dc`（`FUN_000978dc`，范围 `0x978dc-0x9795f`）对节点 `param_1` 的 mark 列表 `+0x58` 逐项下发：

```
for each markobj in node->+0x58:
    FUN_000934dc(sock, ifindex(dev), dev+0x48, markobj+4, node+0x78);
```

因此实测语义为：

- `tcm_ifindex = FUN_00097090(device)`（device 的缓存 ifindex）；
- `tcm_parent = *(u32*)(device+0x48)` = HTB qdisc handle（WP12e `0x00030000`）；
- `tcm_handle = *(u32*)(markobj+4)` = packet-mark 数值（1..0xfff）；
- `TCA_FW_CLASSID = *(u32*)(node+0x78)` = 队列节点 classID（WP12e `0x00030004`）。

列表来源：`NET:0x9bf78`（节点配置）把 `+0x44` 的 mark 名字列表逐项经 `FUN_0002e66c(DAT_001d369c+0x5c0, name)` 解析为 mark 对象后放入 `+0x58`（`FUN_000975f8` 压入）。`FUN_0002e66c` 的失败消息表条目 `DAT_001b0540 = {"too many packet marks in system", 31}`（`0x1b0540`→`0x18dac1`），证明 `+0x5c0` 就是 packet-mark 注册表。

### 2.3 (b) 端口 `fw_change` 的解析/拒绝点

对 net 的实际报文逐项核对（`$W/cls_fw/cls_fw.c`）：

1. `opt = tca[TCA_OPTIONS]` 非空；`handle=H` 非 0 → 跳过 old-method。
2. `nla_parse_nested_deprecated(tb, TCA_FW_MAX, opt, fw_policy, NULL)`：6.18 `TCA_FW_MAX=5`，枚举 `UNSPEC=0, CLASSID=1, POLICE=2, INDEV=3, ACT=4, MASK=5`；net 的嵌套 type=1 即 CLASSID。无障碍。
3. `fw_set_parms()`：
   - `tcf_exts_validate()`：无 actions/rate，通过；
   - `TCA_FW_INDEV` 未下发；
   - `TCA_FW_MASK` 未下发，且 `head->mask` 在 `init_fw()` 初始化为 `0xFFFFFFFF`（全局头），通过；
   - `TCA_FW_CLASSID` 存在 → `f->classid=0x30004`、`f->res.classid`、`tcf_bind_filter()`（void，不会返回错误）。
4. 新头选择：`q = tcf_block_q(tp->chain->block)`；`qdisc_dev(q)->name` 以 `"imq"` 开头 → `head=&fw_default_head`；`rcu_assign_pointer(tp->root, head)`。
5. `f->id=H`；`f->qdisc=q`；插入 `head->ht[fw_hash(H)]`。

**结论**：端口不会因解析/掩码/绑定拒绝该报文；“handle 被 classid 覆盖”分支只在 `H==0` 时触发，而 packet-mark 0 被 `"no-mark"` 占用（§2.4），用户标记 H≥1，故本测试未触发。

### 2.4 (c) P-03/U3：MARK 写入的位与 `>>12` 的原因

#### 2.4.1 IP mangle 动作编译器 `NET:0xb250c`

`FUN_000b250c(rule, msg, action)`，case `0x1e`（= mark-packet；校验函数 `0x1d390/0x1f3b0` 对 action `0x1e` 检查 new-packet-mark 字段）：

```
FUN_000abb0c(msg, "MARK", 0xc, 3);        // target MARK, size 12, revision 3
p = FUN_000aba20(msg);                     // p = 扩展数据区（扩展头 +0x20）
mark_obj = *(u32*)(rule + 4);              // rule->new_packet_mark
v = 0;
if (mark_obj) v = (*(u32*)(mark_obj + 4) & 0xfff) << 12;
*(u32*)(p + 0x20) = v;                     // mark
*(u32*)(p + 0x24) = 0xfff000;              // mask
*(u8 *)(p + 0x28) = *(u8*)(rule + 0x50);   // invert
```

反汇编 `0xb2534-0xb2574`：

```
b2534: mov r3,#3
b2538: mov r2,#12
b253c: ldr r1,=0x18edd6 ("MARK")
b2544: bl 0xabb0c
...
b2550: ldr r3,[r5,#4]          ; mark object
b2554: ldr r2,=0x00fff000      ; mask
b255c: ldrne r3,[r3,#4]        ; mark value
b2560: andne r3,r2,r3,lsl #12  ; (value << 12) & 0xfff000
b2564: str r3,[r0,#0x20]
b256c: str r2,[r0,#0x24]
b2570: strb r3,[r0,#0x28]      ; invert
```

`FUN_000abb0c`（`0xabb0c`）证明扩展布局：`strh size@0`、`strncpy(name,29)@2`、`strb revision@31`、data@32；`FUN_0002bc60` 只是 `mov r3,#4; b insert`（嵌套 CLASSID 长度 4）。

case `0x24`（另一类 mark，使用 rule+0xc 与 mask `0xfff`）：

```
FUN_000abb0c(msg,"MARK",0xc,3);
v = (*(u32*)(rule+0xc) & 0xfff) 或默认 0xfff;
data = {mark=v, mask=0xfff, invert}
```

说明 RouterOS 用同一个 MARK rev3 target，但**不同的 mask/移位**区分“包标记（bit23:12）”与“路由标记（bit11:0）”。

#### 2.4.2 内核 target 语义（厂商 xt_mark.ko rev3）

厂商 `xt_mark.ko`（5.6.3）注册 2 个 target + 1 个 match：`MARK rev2 size8`（`mark_tg`，.text+0）、`MARK rev3 size12`（`mark_tg3`，.text+0x20）、`mark rev1 size12`（`mark_mt`，.text+0x4c）。伪代码 `0x100340.c`（mark_tg3）：

```
skb->mark = (skb->mark & ~mask) ^ mark;
return invert ? -1 : XT_CONTINUE;
```

代入 `mark=(v&0xfff)<<12, mask=0x00fff000`：低 12 位与高 8 位保留，bit23:12 被替换为 v。于是 `fw_classify` 的 `(skb->mark>>12)&0xfff == v`。

#### 2.4.3 ebtables 侧交叉印证

ebtables 规则编译器 `NET:0xa4bcc-0xa4bf4`（在 `0xa4…` 大函数内，扩展名 `"mark_m"`，size 12）：

```
p[+0] = mark = 0xfff000 & (value << 12);
p[+4] = mask = 0xfff000;
p[+8..] = invert/flags
```

与 IP 侧完全相同的 12 位/bit12 约定，排除“只有某个模块碰巧这么写”的可能。

#### 2.4.4 mark 注册表与值域

`NET:0x24cbc`（net 初始化，`DAT_001d369c` 的构造函数）在 `this+0x5c0/+0x5c4/+0x5c8` 建三张表：

```
FUN_0001f174(pv, 0, 0xfff);   // +0x5c0 packet marks 0..0xfff
... "no-mark" value 0 ...
FUN_0001f174(pv, 0, 0xffff);  // +0x5c4 0..0xffff
... "no-mark" 0 ...
FUN_0001f174(pv, 0, 0x7ffe);  // +0x5c8 0..0x7ffe
... "no-mark" 0 ...
```

错误表（`0x1b0538..0x1b0578`，vaddr→字符串）：

- `0x1b0538 "cannot have duplicate flows"`
- `0x1b0540 "too many packet marks in system"`
- `0x1b0560 "cannot have more than 128 targets"`
- `0x1b0568 "cannot have more than 128 packet marks"`

`FUN_0002043c(obj,name,value)` 把 `value` 存到 `obj+4`；新建 mark 时调用者传 `0xffffffff`，`nv::ASecMap::add`（`libumsg.so:0x515c8`）检测到 `obj+4==-1` 后调用 `Allocator::allocate()`（范围 0..0xfff）并回写 `obj+4`；`"no-mark"` 以显式 0 占位。因此：**包标记值 1..0xfff；0 保留**。这同时解释了：
- 为何 net 不“把用户 mark 再移位”：MARK target 已把 12 位值放到 bit23:12；
- 为何 `fw_classify` 用 `>>12 & 0xfff`；
- 为何 `tcm_handle`（完整值）与 mark 位段一致（值域 ≤0xfff）。

### 2.5 (d) P-05：`parent=global` 的 ifindex / parent / classid

#### 2.5.1 global 哨兵与接口选择

`NET:0x9bf78`（队列节点配置/加入）开头：

```
if (*(int*)(param_2 + 0x3c) == 0xfffff4) {          // parent == "global"
    pi3 = **(u32**)(*(u32*)(DAT_001d369c + 0x760) + 0x20);
    begin = *pi3; end = pi3[1];
    idx = *(int*)(param_1 + 0x134);                  // round-robin
    *(u32*)(param_2 + 0x40) = *(u32*)(*(int*)(begin + idx*4) + 0x10);  // iface key
    *(u32*)(param_1 + 0x134) = (idx+1) % ((end-begin)>>2);
} else {
    *(u32*)(param_2 + 0x40) = *(int*)(param_2 + 0x3c);
}
```

`NET:0x9afc8`（imq 清理）对同一管理器 `+0x760` 的 `+0x20` 向量逐层遍历，构造 `"imq%u", *(u32*)(entry+0x74)`，证明这些 entry 是 **imq 设备对象**（+0x74=imq 编号）。`NET:0x9a6b0` 从节点沿 `+0x54` 走到根，取根节点 `+0x40` 作为 key，`FUN_0009a538(iface_tree, key)` 查/建接口对象；`FUN_00097090(iface)` 返回其缓存 ifindex（`ifindex==-1u` 时断言 `queuemanager.cpp:600 getIfindex`）。

outer 向量第 0 组对应 type0（与 imq 初始化先建 type0、`imq_devs[0]` 一致；`0x9afc8` 的全量遍历顺序也以第一组开头）。即便索引语义有偏移，**每一组都是 imq 对象**，因此 qdisc 必然落在某个 imq netdev（名字 `imqN`）上，端口 `strncmp(qdisc_dev(q)->name,"imq",3)` 必然命中。

#### 2.5.2 qdisc/class/filter 的实际安装值

`NET:0x99774`（`addHTBNode`，`queuemanager.cpp`，断言 `"!node->classID"`）：

- 若 `parent == -1` 且 device+0x48 未初始化：
  - `FUN_00094240(sock, ifindex, dev+0x44, dev+0x48)` → `RTM_NEWQDISC(0x24)`, `tcm_parent=dev+0x44`（root 时 0xffffffff）, `tcm_handle=dev+0x48`, kind `"htb"`（`DAT_0018d3b0`）;
  - `qdisc_handle = getter()`（虚函数 `*param_1+0xc`），存 `dev+0x48`；
- `classid = dev+0x48 | (getter() >> 16)`，写 `node+0x78`；
- `FUN_00093fb8(sock, ifindex, dev+0x48, classid, opts)` → `RTM_NEWTCLASS(0x28)`, `tcm_parent=dev+0x48`, `tcm_handle=classid`；
- 失败/classid=0 时 `0x9a6d8` 不会调用 `0x978dc`（不装 filter）；成功时 `0x978dc(node,dev)` 装 fw filter。

WP12e 实测（board4 dmesg）：

```
htb: WP11 init version=3 r2q=10 ...
htb: WP11 class 30000 parent 30000 ...
htb: WP11 class 30004 parent 30000 ... level=0
```

即 qdisc handle `0x00030000`、根 class `0x00030000`、子 class `0x00030004`；filter 的 `tcm_parent=0x00030000`（minor=0 → qdisc 根块），`TCA_FW_CLASSID=0x00030004`。

**P-05 结论**：`parent=global` → 某个 imq type-0 netdev（imq0..imq7）→ HTB qdisc/class/filter 都装在该 imq 上；不是物理 lan3。端口实现能正确识别并落到 `fw_default_head`。

### 2.6 (e) IMQ726 `imq_hook` 与 type0

厂商 `IMQ726:0x1009d0`（`$R/work/pseudocode/.../imq/functions/0x1009d0.c`）逐段：

1. `if (!skb->dev)`：`dst = skb_dst(skb)`，取 `dst->dev`；否则用 `st->out`；仍为空则 `printk("imq: eventually this will crash in af_packet")` + BUG（端口降级为 WARN）。
2. `skb->layer7seen` 位段（`skb+0x8a` bit13）= `(st->hook == 4)`，即仅 POST_ROUTING 置位；LOCAL_IN 为 0。
3. `local_bh_disable()`；`for (type=0; type<3; type++)`：
   - `dev = imq_devs[type]`（`DAT_00100dd8/0x100de0/...`）；
   - type 0：`fw_lockless_classify(skb, 0, &res)`；`res.classid == 0` → 直接进入 type1（`lVar6=1`，重新取 `imq_devs[1]`、okfn）；
   - type 1/2：`linear_lockless_classify(skb, *(u32*)(dev+0x888), &res)`；miss 同理下一个 type。
4. 命中后（`LAB_00100a74`）：`skb_dst_force`（refdst 处理/`FUN_00100d14`）、`skb->okfn=st->okfn`、如有 destructor 先调用并清空、保存 `cb` 到 `skb+0x28..0x50`、装 `imq_destructor`、`dev_hold(skb->dev)`、`FUN_00100770(skb, imq_dev, res.qdisc, res.classid)`。
5. 返回：`enqueue` 成功（低 bit=1）→ `return 2`（NF_STOLEN）；失败 → 撤销 destructor/cb/dev ref，继续下一个 type；全 miss → `return 1`（NF_ACCEPT）。

`IMQ726:0x100934`（enqueue 主体）：

- `classid != 0`：仅当 `q->ops->enqueue_classified`（`q->ops+0x88`）存在时调用，返回值 `!=0` 即“已消费”；否则 `false`（**不回退 `q->enqueue`**）。
- `classid == 0`：调用 `q->enqueue`（vtable 首槽），返回值忽略。
- 立即 dequeue 条件：`skb_iif != 0 && per_cpu_depth == 0`，最多 4 个，`q->ops->dequeue(q)`，随后经 `imq->netdev_ops->ndo_start_xmit` 发送。
- **没有**对 `skb->dev`/`skb_iif`/`layer7seen`/`imq_devs[0][0]` 的 type0 跳过条件。

`$W/imq/imq.c` 的 `imq_hook()`/`imq_try_queue()`/`imq_enqueue()` 与上述逐点一致（含 type0 先跑、`fw_lockless_classify(skb,NULL,&res)`、`res.classid==0` 跳过、`q->ops->enqueue_classified` 缺失即回落 reinject）。**结论：imq 侧无门控导致 tree 全 0。**

### 2.7 (f) HTB 的 block / `block->q` / `f->qdisc`

6.18.60 源码事实：

- `htb_init()`（`sch_htb.c:1219`）：`tcf_block_get(&q->block, &q->filter_list, sch, extack)`。
- `htb_change_class()`（`sch_htb.c:2022`）：`tcf_block_get(&cl->block, &cl->filter_list, sch, extack)`。
- `tcf_block_get_ext()`（`cls_api.c:1479`）→ `tcf_block_create(net, q, ...)`（`:1028`）；非 shared 时 `block->q = q`（`:1052-`）。
- `tcf_block_q()`（`include/net/pkt_cls.h:86`）：`WARN_ON(tcf_block_shared(block)); return block->q;`。
- `htb_tcf_block()`（`sch_htb.c:2270`）：`return cl ? cl->block : q->block;`（即 6.18 的 `htb_find_tcf` 等价物）。
- `__tcf_qdisc_cl_find()`（`cls_api.c:1270`）：`if (TC_H_MIN(parent)) cl = cops->find(q,parent);`；net 的 `parent=0x00030000`，`TC_H_MIN=0` → `cl=0` → `block=q->block`。
- `htb_enqueue_classified()`（`sch_htb.c:739`）→ `htb_classify_more(skb,sch,classid)`（`:313`）：`cl=htb_find(classid,sch)`；`cl->level==0` 直接返回；然后 `qdisc_enqueue(skb, cl->leaf.q)`，`htb_activate()`，计数。
- `htb_find()` 用 `qdisc_class_hash` 按完整 classid 查找；WP12e 的 `0x00030004` 在 dmesg 中已创建为 level=0 叶子。

因此：

- **根 qdisc 块和类块里 `block->q` 都是 HTB Qdisc（`sch`），不是类叶子 qdisc**；
- `fw_change` 里 `q = tcf_block_q(tp->chain->block)` 得到 HTB qdisc，`f->qdisc=q` 正确；
- imq 用 `{classid=0x30004, qdisc=HTB qdisc}` 调 `htb_enqueue_classified`，后者按 classid 找到类并入 `cl->leaf.q`——设计闭环成立；
- 端口与厂商（`fw_change 0x100730` 的 `tcf_block_q` 取 qdisc、`fw_lockless 0x100398` 取 `f+0x20`）在这一层一致。

**结论：(f) 不是根因。**

### 2.8 关键新发现：内核缺少 `MARK` rev3 target

#### 2.8.1 net 的请求

见 §2.4.1：`target="MARK", targetsize=12, revision=3`。`FUN_000abb0c` 把 revision 写到扩展 `+31`；`TCA_KIND/TCA_OPTIONS` 的序列化见 §2.2。该 target 与标准 iptables `MARK` rev2（8 字节 `{mark,mask}`）**不兼容**：rev3 多一个 invert 字节，且 revision 号不同。

#### 2.8.2 板载内核实际注册的 target

`$K/vmlinux`（#134，与 wp12b.itb 内 kernel 的 `mark_tg_reg` 数据块逐字节比对一致；ITB 内偏移 `0x25f21b0`）：

- `mark_tg_reg` @ `ffffffc0825f21b0`，两个 entry，每 0x80 字节：
  - entry0：`name="MARK"`（+0x10），`revision=2`（+0x2d），`target=mark_tg`（+0x30），`targetsize=8`（+0x68），`family=2`（IPv4，+0x7a）；
  - entry1：同上，`family=10`（IPv6）。
- `mark_mt_reg`：match `"mark"` rev1 size12。
- `mark_mt_init`（`ffffffc080c4c038`）先 `xt_register_targets(mark_tg_reg,2)` 再 `xt_register_match(&mark_mt_reg)`。
- 全局扫描 ITB kernel 与 vmlinux 中所有 `"MARK\0"` 的 target 结构：只找到上述 2 个 rev2/size8；**没有 rev3/size12**。

#### 2.8.3 配置与模块层

- `$K/.config`：
  - `CONFIG_NETFILTER_XT_MARK=y`
  - `CONFIG_NETFILTER_XT_MATCH_MARK=y`
  - `# CONFIG_NETFILTER_XT_TARGET_MARK is not set`
  - `CONFIG_IP_NF_IPTABLES=y`、`CONFIG_IP_NF_MANGLE=y`、`CONFIG_NETFILTER_XTABLES_COMPAT=y`
  - `# CONFIG_MODULE_FORCE_LOAD is not set`、`# CONFIG_MODVERSIONS is not set`
  - `# CONFIG_NET_CLS_FW is not set`
- initrd（`initrd-fp-p0-wp12a.cpio` / wp12b.itb 的 ramdisk，大小同为 106,299,208）：
  - 只有 `ros/lib/modules/5.6.3/kernel/net/netfilter/xt_mark.ko`（厂商 5.6.3，rev2+rev3）；
  - `ros/lib/modules/6.18.60/**` 共 148 个文件，无 `xt_mark.ko`；全部 6.18 模块逐个扫描 `"MARK\0"`+target 结构，**无 rev3 提供者**；
  - `roscompat.ko`（initrd 根，6.18.60 vermagic）只含 flash/jiffies/logring/nflog/fastpath/watchdog 等，无 xt target 注册。
- 加载路径：RouterOS `libumsg.so` 的 `insmod` 在 `0x42c40`，`uname()` 拼 `/lib/modules/<release>/...`，`finit_module(fd,param,0)`（`0x42d78`，flags=0）。`check_modinfo()` 对 vermagic 不匹配会 `pr_err("%s: version magic ... should be ...")` 并 `-ENOEXEC`；`CONFIG_MODULE_FORCE_LOAD=n` 时 `MODULE_INIT_IGNORE_VERMAGIC` 也不能放行（`try_to_force_load()` 直接 `-ENOEXEC`）。
- 板上 dmesg（board4 tree/final）无 version magic/xt_mark 行；board4 测试后 `final/modules_final.txt` 无 xt_mark（注意：该文件是清理后快照，单凭它不能证明测试期间未加载，但 vermagic 内核日志缺失 + initrd 无 6.18 模块已足够）。

#### 2.8.4 预期后果

`xt_request_find_target(NFPROTO_IPV4,"MARK",3)`（`$K/net/netfilter/x_tables.c:249-292` 精确匹配 revision）→ `-ENOENT`；`find_check_entry()`（`$K/net/ipv4/netfilter/ip_tables.c:545-555`）失败 → 整个 `IPT_SO_SET_REPLACE` 失败（`NET:0xa916c` 的 `setsockopt(fd,0,0x40,...)` 返回 <0 时仅 `nv::ioctlErrorStr(..., "IPT_SO_SET_REPLACE")` 打到 net 的 stdout，无回退）。于是 `-j MARK` 规则不会存在，`skb->mark` 不会被写。

#### 2.8.5 与板上 mangle 计数的矛盾

板上 board4 证据显示：

- 规则初次：`Flags: I - INVALID`、0/0、`n_rules=0`；
- 队列树添加 + 流量后：规则有效、`packets=42,662`、`bytes=63,305,389`。

这与 2.8.4 的静态结论矛盾。两种可能：

1. **标记未写，计数器来自别处**（例如内核中另一条规则/计数器映射错位，或 RouterOS 对无法安装的规则仍按其它来源显示计数）。若成立，则 R1 单独解释 tree 全 0。
2. **存在未发现的 rev3 提供者**。当前静态证据全部否定：内核无 rev3、initrd 无 6.18 xt_mark、无 force-load、dmesg 无 vermagic 失败。需要在板上做裁决实验（§5）。

在裁决前，**不应再把“mangle 计数增长”当作“mark 已生效”的证明**；mangle 规则初次的 INVALID 标志是一个强反证信号。

---

## 3. 根因判定（详细推理）

### 3.1 设计预期链路（假设所有组件按官方行为工作）

以 WP12e 实测值为例（mark 值记为 H，1≤H≤0xfff）：

1. mangle `action=mark-packet new-packet-mark=tc-wp12e-mark` 编译为 iptables `-t mangle -A PREROUTING ... -j MARK --set-xmark (H<<12)/0xfff000`（§2.4）。
2. 包进入 PREROUTING，xt_mark rev3 执行 `skb->mark = (skb->mark & 0xff000fff) ^ (H<<12)`；bit23:12=H。
3. 包到 LOCAL_IN，imq type0 `fw_lockless_classify(skb,NULL,&res)`：`id=(mark>>12)&0xfff=H`；在 `fw_default_head->ht[hash(H)]` 找到 `f->id==H`，`res={classid=0x30004, qdisc=HTB qdisc}`。
4. `imq_enqueue` → `htb_enqueue_classified(skb, HTB_qdisc, 0x30004)` → `htb_find(0x30004)` → leaf class 3:4 → `qdisc_enqueue(cl->leaf.q)` → `htb_activate` → HTB/queue 计数增长。
5. imq 立即 dequeue ≤4 个包，经 imq0 `ndo_start_xmit` 进入 type1/2 linear 分类；miss → `imq_reinject` → okfn 继续本地投递。

### 3.2 断点定位

- 第 2 步依赖内核 `MARK` rev3 target。**板载内核没有该 target**（§2.8）→ 若规则因此未能安装，`skb->mark` 保持 0。
- 第 3 步 `id=0`；filter handle=H≥1（§2.4.4）→ 永不命中；`res.classid==0` → imq 直接跳过 type0。
- 第 4/5 步不会发生 → tree 计数全 0。**与观测完全吻合**。

若第 2 步实际成功（存在未知 rev3 提供者），则第 3 步的端口实现按代码应命中（hash 自洽、global head 正确、filter 正确安装）。因此，在当前证据下，**R1（mark 未写入）是唯一能自洽解释负结果的根因**；R2/R3 是必须整改的偏差但本测试未触发；R4/R5/R6 已被证据否定。

### 3.3 对 `$W/cls_fw/cls_fw.c` 的整改建议（恢复冻结对齐）

1. **删除** `if (!handle) handle = nla_get_u32(tb[TCA_FW_CLASSID]);`（P-03/U3）。厂商 `0x100730` 原样保存 `param_5`；handle=0 是合法键（虽然用户包标记不会用 0，但冻结对齐要求一致）。
2. **替换 hash** 为厂商 `FUN_00100310` 公式（`0x100310`），不要用上游 `handle ^= handle>>16; handle ^= handle>>8; %512`。
3. 可选：把 `fw_classify` 的 old-method/indev/exts 与厂商差异列入豁免条目；当前 `imq` 不依赖该路径。
4. `fw_lockless_classify` 的 classid/qdisc 拷贝、`+0x10/+0x18/+0x20` 布局、全局头 `DAT_001008e0` 行为已与厂商一致，保留。
5. 若后续要支持 `TCA_FW_MASK`，注意厂商 policy 只接受 CLASSID；net 7.26 不发 MASK，保持现状即可。

### 3.4 对 `xt_mark` 的整改建议（A.2/后续 wave）

- **必须**为 6.18 提供 RouterOS 版 `xt_mark` target rev3（size12，`{mark,mask,invert}`，函数逻辑照 `xt_mark.ko 0x100340` / 伪代码 `0x100340.c`），同时保留 rev2（size8）以兼容标准 iptables。
- 仅打开 `CONFIG_NETFILTER_XT_TARGET_MARK` 不够：6.18 内置实现只有 rev2，net 硬编码 rev3/size12，会因 `xt_check_target` 的 `XT_ALIGN(targetsize) != size` 或 revision 精确匹配失败。
- 端口模块可参考厂商 5.6.3 `xt_mark.ko` 的 `.data..read_mostly`（entry0 rev2 size8 -> mark_tg；entry1 rev3 size12 -> mark_tg3；match rev1 size12 -> mark_mt）及其 init（`xt_register_targets(...,2)` + `xt_register_match`）。
- 加载后验证：`/proc/modules` 出现 xt_mark；`dmesg` 无 version magic；mangle 规则不再 INVALID；A/B mark 测试通过。

---

## 4. Task 2 — A.2 工具调查（ax3lab，只读）

### 4.1 板上 `tc`

- board3 probe：`sh: tc: not found`（`staging/wp12/board3/probe/transcript.txt:42`）。
- board4 preflight：`tc_probe.txt` = `NO_TC_BINARY`（`staging/wp12/board4/00_preflight/tc_probe.txt`）。
- board5_diag busybox applet 列表（209 项）无 `tc`。
- 结论：当前 compat 镜像**没有** `tc`，无法在板上直接 `tc -s filter show`。

### 4.2 ax3lab 上现成的 aarch64 `tc`

- PONWRT：`/home/free/xg-040g-md/src/ponwrt/build_dir/target-aarch64_cortex-a53_musl/linux-airoha_an7581/iproute2-ipfull/iproute2-7.3.0/` 有完整 **源码**（`tc/` 目录、`man/man8/tc.8`），但**未找到构建出的 aarch64 `tc` 可执行文件**（`find ... -name tc` 仅命中 `bash-completion/tc`、`testsuite/tests/tc` 与源码目录）。
- `staging_dir/target-aarch64_cortex-a53_musl/root-airoha/` 与 `build_dir/.../root-airoha/` 仅有 `usr/bin/iperf3`，无 `sbin/tc`。
- BusyBox 1.38 源码含 `networking/tc.c`，但 PONWRT 的 `.config` 为 `# CONFIG_TC is not set`；`include/config/feature/tc/` 仅 `ingress.h`。busybox 二进制字符串无 `tc` applet。
- 结论：需要自行构建。两条路：
  1. 用现有 aarch64 musl 工具链编译 iproute2 7.3.0 的 `tc`（推荐；完整支持 `tc filter show`/`-s`/fw 解码）；
  2. 重编 BusyBox 打开 `CONFIG_TC=y`（体积小，但 BusyBox tc 只做通用 qdisc/class/filter 解析，fw 选项/统计字段不如 iproute2 完整，足以看 handle/parent/classid/kind）。

### 4.3 `iperf` / `iperf3`

- **aarch64 iperf3 已存在且可用**：
  - 板载 compat initrd：`usr/bin/iperf3`（ELF64 aarch64，musl 动态，`interpreter /lib/ld-musl-aarch64.so.1`；NEEDED：`libiperf.so.0`、`libatomic.so.1`、`libgcc_s.so.1`、`libc.so`；initrd 同时提供 `usr/lib/libiperf.so.0.0.0`、`lib/libatomic.so.1.2.0`、`lib/libgcc_s.so.1`、`lib/ld-musl-aarch64.so.1`）。
  - PONWRT：`build_dir/.../target-dir-e949ae81/usr/bin/iperf3`、`staging_dir/.../root-airoha/usr/bin/iperf3`、`compat-rootfs*/usr/bin/iperf3` 等多份。
  - board5_diag 的 `/usr/bin/iperf3` 也在。
- 只有 iperf 3.22（`iperf-nossl`）源码/二进制，**未找到 iperf2**。
- WP12b 的 “板侧无 iperf/btest server” 是**未在板侧启动服务**，不是二进制缺失；A.2 可直接用 `/usr/bin/iperf3 -s` 起服务（需确认 ros 环境 PATH/动态库，必要时 `LD_LIBRARY_PATH=/usr/lib:/lib`）。

### 4.4 compat initrd 内网络/调试工具清单（wp12a）

- `option/bin/busybox`（static-pie，applet 含 `ip`、`nc`、`netstat`、`httpd`、`wget` 等；无 `tc`）
- `option/bin/ip`、`option/bin/nc`（busybox 符号链接）
- `usr/bin/iperf3`（+ 依赖库，见 4.3）
- `ros/nova/bin/net`、`ros/nova/bin/loader`、`ros/nova/bin/shell`（RouterOS 本体）
- **无** `tcpdump`/`nft`/`conntrack`/`ethtool`/`bridge`/`tc`
- board5_diag（另一诊断镜像）的 `/usr/bin`、`/usr/sbin` 有 `iperf3`、`tcpdump`、`nft`、`conntrack`、`bridge`、`ethtool`、`nc` 等，可作为更深诊断的镜像基础，但同样无 `tc`。

### 4.4.1 其它 aarch64 工具与 netlink dump 脚本

- `/home/free/real/iptables_fastpath`：**aarch64 静态可执行**（BuildID `866a19d6…`，源码名 `iptables_fastpath.c`），但它是项目自用的 fastpath 测试小程序，**不是通用 iptables**，不能用来 `iptables-save/-L` 导出 mangle 规则。
- `/home/free/real/nftbin/nft`、`/home/free/real/iperf2/bin/iperf`、`/home/free/real/iperf29-src/.../iperf`：`file` 均为 **x86-64 宿主工具**，不是板卡 aarch64 二进制。
- aarch64 **iperf2 未找到**；只有 iperf3（3.22）。
- 未发现现成的 `RTM_GETTFILTER`/`RTM_GETQDISC`/pyroute2 netlink dump 脚本；`$R/work/cli_test_726/tools/` 是 RouterOS CLI/pty 自动化（`ros_pty`、baseline/aggregate 等），不是 netlink 工具。若需要内核 tc 对象 dump，仍需构建 iproute2 tc 或自写 C 辅助程序。

### 4.5 A.2 建议

- **tc**：用 PONWRT 的 iproute2-7.3.0 源码 + aarch64 musl 工具链构建 `tc`，放入 initrd 或 `/tmp`（RAM），用于 `tc -s qdisc/class/filter show dev imqN`；或重编 busybox 开 TC。
- **流量**：compat 镜像自带 iperf3（板侧 `-s`，peer `-c`）；无需 iperf2。
- **netlink dump**：若不想引入 tc，可写一个 aarch64 小程序发 `RTM_GETTFILTER`（`tcmsg.tcm_ifindex=imqN`、`tcm_parent=0x30000`、`tcm_info` 任意）解析 `TCA_KIND/TCA_OPTIONS/TCA_STATS`，但工作量大于直接用 iproute2 tc。
- **必须的板上裁决实验**（供持板 agent，R-06 RAM-only 许可范围内）：
  1. A/B mark 测试：`/ip firewall mangle add chain=prerouting action=mark-packet new-packet-mark=X ...` 后，再加 `/ip firewall mangle add chain=prerouting packet-mark=X action=accept ...`；打流后看第二条规则的 `packets/bytes` 是否增长。增长 ⇒ mark 已写入；为 0 ⇒ mark 未写入（R1 成立）。这利用内核内置 `mark` match（`CONFIG_NETFILTER_XT_MATCH_MARK=y`，存在），不依赖缺失的 MARK target。
  2. 在 mangle 规则存在期间抓 `/proc/modules | grep xt_mark`、`dmesg | grep -iE "version magic|xt_mark"`、`cat /proc/net/ip_tables_matches`。
  3. 修好 xt_mark rev3 后重跑 WP12e：`tc -s filter show dev imqN` 应显示 `handle H parent 3:0 / classid 3:4`；`tc -s class show dev imqN` 的 3:4 计数应增长；queue tree 计数应增长。
  4. 若 A/B 证明 mark 写入正常但仍 queue tree 为 0，再用 tc/kprobe 检查 `fw_default_head` 是否挂上了 filter（P-25）以及 `imq_hook` type0 的命中。

---

## 5. 引用清单（地址/文件）

### 5.1 net 用户态（`$R/work/pseudocode_user/nova__bin__net/functions/`）

- `0x934dc.c` — RTM_NEWTFILTER 构造；反汇编 `0x934dc-0x93593`
- `0x978dc.c` — 逐 mark 下发 fw filter（parent=dev+0x48、handle=markobj+4、classid=node+0x78）
- `0x9a6d8.c` — 应用节点：`FUN_00099774` 后 `FUN_000978dc`
- `0x99774.c` — addHTBNode；断言 `queuemanager.cpp:0x28d`
- `0x94240.c` — RTM_NEWQDISC（kind `htb`, `DAT_0018d3b0`）；`0x93fb8.c` — RTM_NEWTCLASS
- `0x9bf78.c` — 队列节点配置；`parent==0xfffff4` global 分支；`DAT_001d369c+0x760`
- `0x9afc8.c` — imq 管理器向量与 `"imq%u"`（entry+0x74）
- `0x9a538.c` / `0x9a6b0.c` / `0x97090.c` — 接口树查找/ifindex
- `0x24cbc.c` — 三张 mark 表（`+0x5c0` 0..0xfff、`+0x5c4` 0..0xffff、`+0x5c8` 0..0x7ffe），`"no-mark"=0`
- `0x2e66c.c` — mark 名解析（NameHandlerGeneric）；`0x975f8.c` — 向量压入
- `0x2b028.c` / `0x2043c.c` — SecObject/mark 对象构造（值写 `obj+4`）
- `0xb250c.c` — mangle 动作编译器；case 0x1e/0x24 MARK rev3；mask 0xfff000/0xfff
- `0xabb0c.c` — 扩展构造（size@0, name@2, rev@31）；`0xabb6c.c` — rev=0 变体
- `0x2bc60.c` — 嵌套属性 4 字节（`mov r3,#4`）
- `0xa4bc8-0xa4bf4`（大函数内）— ebtables mark_m 同编码
- `0xa916c.c` / `0xa925c.c` — `setsockopt(fd,0,0x40,...)` IPT_SO_SET_REPLACE 错误路径（仅日志）
- `0xabd04/0xabe3c` — `getsockopt(...,0x41)` IPT_SO_GET_ENTRIES（计数字段来源）
- 错误串表 `0x1b0538..0x1b0578`；`"too many packet marks in system"` @ `0x18dac1`

### 5.2 厂商内核模块（`$R/work/pseudocode/lib__modules__5.6.3__.../functions/`）

- cls_fw：`0x100310.c`（hash）、`0x10032c.c`（fw_classify）、`0x100398.c`（fw_lockless_classify）、`0x1003f8.c`（fw_get）、`0x1004f0.c`（fw_delete）、`0x10066c.c`（fw_destroy）、`0x100730.c`（fw_change）
- imq：`0x1009d0.c`（imq_hook）、`0x100934.c`（enqueue 主体）、`0x100480.c`（reinject）
- xt_mark：`0x100320.c`（mark_tg）、`0x100340.c`（mark_tg3）、`0x10036c.c`（mark_mt）、`0x100394.c`（init，`xt_register_targets(...,2)`）
- 厂商 xt_mark.ko `.data..read_mostly`：entry0 `MARK rev2 size8`（target reloc `+0x30`）、entry1 `MARK rev3 size12`（target reloc `+0xb0`）、match `mark rev1 size12`（match reloc `+0x130`）

### 5.3 6.18.60 内核

- `$K/net/sched/sch_htb.c`：`htb_init:1219`、`htb_change_class:2022`、`htb_tcf_block:2270`、`htb_enqueue_classified:739`、`htb_classify_more:313`
- `$K/net/sched/cls_api.c`：`tcf_block_create:1028`、`__tcf_qdisc_cl_find:1270`、`tcf_block_get_ext:1479`、`tcf_block_get:1548`
- `$K/include/net/pkt_cls.h:86` — `tcf_block_q`
- `$K/net/netfilter/x_tables.c:249-292` — `xt_find_target`/`xt_request_find_target`（revision 精确匹配）
- `$K/net/ipv4/netfilter/ip_tables.c:497-555` — `check_target`/`find_check_entry`
- `$K/net/netfilter/xt_mark.c` — 6.18 内置 target 表（rev2 size8；IPv4/IPv6）；vmlinux `mark_tg_reg @ ffffffc0825f21b0`、`mark_mt_init @ ffffffc080c4c038`
- `$K/net/netfilter/xt_mark.c` 与 vmlinux 差异：树内源文件当前版本无条件注册 target，但 #134 构建的二进制只有 rev2（见 2.8.2 的字节级 dump）
- `$K/kernel/module/main.c:2594` — `check_modinfo`；`$K/kernel/module/version.c:97` — `same_magic`
- `$K/.config` — `NETFILTER_XT_TARGET_MARK`/`NETFILTER_XT_MATCH_MARK`/`NETFILTER_XT_MARK`/`MODULE_FORCE_LOAD`/`MODVERSIONS`/`NET_CLS_FW`

### 5.4 板上证据

- `staging/wp12/board4/tree/transcript.txt`（规则初始 I → 最终有效 + 42662 包）
- `staging/wp12/board4/tree/dmesg_after_tree_add.txt`（imq hooks + htb class 30000/30004）
- `staging/wp12/board4/final/modules_final.txt`（无 xt_mark）
- `staging/wp12/board4/00_preflight/tc_probe.txt`（NO_TC_BINARY）
- `staging/wp12/board3/probe/transcript.txt`（`tc: not found`）
- `staging/wp12/board5_diag/01_live_state/dbg_tools.txt`（busybox applet 全表，无 tc；`/usr/bin/iperf3` 等）
- `staging/wp12/BOARD_BOOT_LEDGER.md`（Boot #3/#4 基线与预算）

---

## 6. 待证事项（R-10 明示）

| ID | 事项 | 裁决方法 |
|---|---|---|
| P-26 | MARK rev2/rev3 缺口是否导致 mark 实际未写入 | 板上 A/B：mark-packet 规则 + 第二条 `packet-mark=X action=accept` 计数（§4.5-1） |
| P-27 | 板上 mangle 计数增长的真正来源（规则是否真在 `IPT_SO_GET_ENTRIES` 中） | 规则存在期间 `/proc/modules`、`dmesg`、`iptables` 条目数（RouterOS 内部统计），必要时 kprobe `mark_tg3`/`ip_tables` |
| P-25 | 端口 cls_fw 是否确实把 filter 挂到 `fw_default_head` 且 `q->lockless_classify_arg` 指向它 | 引入 tc 后 `tc -s filter show dev imqN`；或用 kprobe/crash 读 `fw_default_head` |
| P-28 | 端口 hash 与厂商不一致是否影响任何现存路径 | 代码审计（已确认本拓扑自洽）+ 修复后回归 |

---

## 7. 附：A.2 一句话结论

**板上无 tc；ax3lab 无现成 aarch64 tc 二进制（有 iproute2-7.3.0 源码与 aarch64 musl 工具链，可构建）；aarch64 iperf3 已在 compat initrd/PONWRT 中存在且依赖齐全（libiperf.so.0、libatomic、libgcc_s、musl loader）；compat initrd 网络工具为 busybox（ip/nc/netstat）+ iperf3，无 tcpdump/nft/conntrack/tc。**
