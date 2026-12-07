# bridge2 扩展与 bridge2_netfilter 源码恢复报告（W2-D2）

- 日期：2026-12-07
- 波次：W2-D2（源码恢复 + #149 编译证明；无 QEMU、无上板、无 git）
- 性质：实施波（上一波 `recon_20261207.md` 为 RESEARCH ONLY）
- 判定：**SOURCES-READY**（两模块源码完整、逐函数 REA 核对、#149 scratch 编译通过、41 个未定义符号全部可解析、21 导出零差异、镜像 0-diff）
- 官方二进制：零改动（只读 REA）

---

## 0. 结论速览

| 项 | 结果 | 证据 |
|---|---|---|
| bridge2 扩展 | Makefile 单点补丁：`CONFIG_BRIDGE_NETFILTER` 打开时链入 `br_nf_core.o`；源码本身已含 6.18 上游宏内实现（fake_rtable / nf_call_*），无需改 .c | 补丁 `patches/0001-…`；REA 0x10f64c/0x12c800/0x10f690/0x1252a0… |
| 21 导出 | **零差异**；重建后的 `Module.symvers` sha256 与扩展前基线**逐字节相同** | `2362c43febd211de2d1219e773a50b9f1a756b1334e5f329d7ff52deab7a29b6` |
| bridge2_netfilter 源码 | 6.18 树内 netfilter/br_netfilter 为底座 + D-A/D-B/D-C + D-2；30 个函数/内联点逐一对表 | 第 5 节 |
| 截断函数 br_nf_pre_routing_ipv6 | 用 REA seed 反汇编补全 0x101ffc–0x102047：IPv6 PRE_ROUTING 钩子确实执行，伪代码截断 | REA `ev_2f9edb73…` |
| 编译（#149 scratch） | bridge2 rc=0；bridge2_netfilter rc=0；vermagic `6.18.60 SMP mod_unload aarch64`；`depends: bridge2` | 第 9 节 |
| 未定义符号 | 官方 37 项全部覆盖（4 项 6.18 API 换名）；另有 4 项 6.18 新增 helper；41/41 由 #149 symvers + bridge2 symvers 解析 | 第 9.3 节 |
| 镜像同步 | bridge2/ + bridge2_netfilter/ 共 45 个源文件，逐文件 sha256 0-diff，无构建产物 | 第 10 节 |

---

## 1. 交付物与哈希

模块树 `$R = /home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod`
暂存 `$S = $R/realdevice_merge/staging/wp12/bridge2_netfilter`

| 文件 | sha256 |
|---|---|
| `$R/bridge2/Makefile`（扩展后） | `4d49966b3276e3c7f06fafd8eb1c96484b5e2205ba8abcb1668d3405fa25d9ed` |
| `$S/patches/0001-bridge2-link-br_nf_core-when-CONFIG_BRIDGE_NETFILTER.patch` | `497ff4c0bd4458009cddf764f92ee39e6a4766f6df97b8f9734f89f3c8ab6d20` |
| `$R/bridge2_netfilter/Makefile` | `bea5748373eba1f5479f31157f357230849d292e85ca757d2716342355a4354b` |
| `$R/bridge2_netfilter/br_netfilter_hooks.c` | `826e3e2be671832dc20194d961c40fa6c68b4c176529aac4477ada1969f7bfca` |
| `$R/bridge2_netfilter/br_netfilter_ipv6.c` | `b751975b0ba3c3b9732840f7689196a220fc6f9dc61aaab5565548ebc6d386ba` |
| `$R/bridge2/bridge2.ko`（扩展后，3,282,016 B） | `20becd8496c4c13b365369cb25a8625e7c59e9a402d33cbdc198912d352b43bd` |
| `$R/bridge2_netfilter/bridge2_netfilter.ko`（250,688 B） | `04b8a444c03ffe46d201a05f85336ec4bff7b0679b7feb2783bef22879fcc756` |
| `$R/bridge2/Module.symvers`（21 导出） | `2362c43febd211de2d1219e773a50b9f1a756b1334e5f329d7ff52deab7a29b6`（= 扩展前基线） |
| `$S/compile_logs/w2d2_prepare.log` | `ee7bb4ad94515972ecf1744baa25cd84fd92981612eaad34902fcb8b0c8fc5fd` |
| `$S/compile_logs/w2d2_build_bridge2.log` | `401aee7d1554883eb9b7698c1463139f104045f508955416a7aa589f6c758881` |
| `$S/compile_logs/w2d2_build_bnf.log` | `8586b15b8522d8f174e31947517bffbde33743575ef14a21d41757685371f461` |
| `$S/rea_evidence/bnf_gap2.json`（seed 反汇编，`ev_2f9edb73…`） | `e2ca5b893ee25243c2c820014be72423967b42ced5b98f2699bcbb2a246f78c4` |
| `$S/rea_evidence/bnf_rodata.json`（hook 表字节，`ev_98909a93…`） | `f48168d27d929f69ba51d0d3396288efc0934bd79f47d3efd64b6e9149f36243` |
| `$S/rea_evidence/bnf_sysctl_insn.json`（D-B 指令级，`ev_40234d1e…`） | `c6acf53bc6dbd273509e307ccfeb670deefc9b09ea28dcf475a0684b90b586ae` |
| `$S/rea_evidence/bnf_seed.txt` | `b19c1710b72d4ca30b4388ba4807d157d26d2129f1fd65149215bc686628c522` |

另：`$S/patches/kernel149-kconfig-bridge-netfilter-relax.patch`（sha256 `2ac07b9b…d164485`）为内核波（W2-D1）产出的 Kconfig 依赖放宽补丁，非本波交付物，本波只引用不改动。

---

## 2. 权威基线与 REA 证据

| 对象 | 值 |
|---|---|
| 官方 bridge2_netfilter.ko | `work/rootfs/lib/modules/5.6.3/net/bridge/bridge2_netfilter.ko`，sha256 `2f7a0c44e177b5e4233caadfb18655f22de9ca8f2faf376e1eddd9a0ab39aa84`，21,384 B |
| 官方 bridge2.ko | 同目录 `bridge2.ko`，sha256 `e492c37ed6e34279f7dc1750fb9a3f84a60d32b770044957425b629106e89ab7`，352,216 B |
| bridge2_netfilter 语料 | `work/pseudocode/lib__modules__5.6.3__net__bridge__bridge2_netfilter/`（104 项；target sha = `2f7a0c44…`；evidence `ev_5394b69764bf86163e82a3e12424e4990beb342fb2e611c475feffba73850ed3`） |
| bridge2 语料 | `work/pseudocode/lib__modules__5.6.3__net__bridge__bridge2/`（1593 项；target sha = `e492c37e…`） |
| #149 scratch 源树 | `work/kernel149/linux-6.18.60-149-src`（只读） |
| #149 scratch 构建 | `work/kernel149/build149`（W2-D1 所有；本波只读 `.config`/`Module.symvers`） |
| #149 Image.gz | sha256 `5402b2baef0a377be21e0d56fc92d52a3ca6ef359882dc9f3978b6ee91f651ea` |
| #149 Module.symvers | sha256 `b2d2f7c81da1dc42e8ec57c07081a56504f136dcf1211a874a24f853e3b2754b` |
| #149 .config | sha256 `0e24335f99e5b4e3c76962b1022ff535640b03cfb6aced24eb2f67d60090bc78`（`CONFIG_BRIDGE_NETFILTER=y`、`CONFIG_NETFILTER_XT_MATCH_PHYSDEV=m`、`# CONFIG_BRIDGE is not set`） |
| #149 xt_physdev.ko | `build149/net/netfilter/xt_physdev.ko`，52,128 B，sha256 `ca0ae9f88773e99d072ecea037aa8a2906c67cc0b9f59740dfa146d1d8f02573` |

方法纪律（R-07）：二进制行为一律以 REA 为主证据（decompile-all 语料 + read-bytes + 指令视图 + seed 反汇编）；`readelf`/`nm`/`objdump` 只用于我方构建产物或 REA 之后的交叉核对，不用于官方件的一手结论。

---

## 3. 桥接 hook 注册契约（REA 硬证据）

REA `read-bytes 0x102050 --length 248`（`ev_98909a93accc2e5274eb483c7758b7d23b91674ccae02bad4952021664166cfc`）按 5.6.3 `struct nf_hook_ops`（stride 0x28）解码，官方共 **6 项**：

| # | 回调 | 地址 | pf | hooknum | priority | 我方源码 |
|---|---|---|---|---|---|---|
| 0 | br_nf_pre_routing | 0x1016a8 | 7 (BRIDGE) | 0 PRE_ROUTING | 0 (NF_BR_PRI_BRNF) | 同 |
| 1 | br_nf_forward_ip | 0x1010a0 | 7 | 2 FORWARD | -1 (NF_BR_PRI_BRNF-1) | 同（独立 hook，自带 pf 判定） |
| 2 | br_nf_forward_arp | 0x100f90 | 7 | 2 FORWARD | 0 (NF_BR_PRI_BRNF) | 同 |
| 3 | br_nf_post_routing | 0x100e3c | 7 | 4 POST_ROUTING | 0x7fffffff (NF_BR_PRI_LAST) | 同 |
| 4 | ip_sabotage_in | 0x100a50 | 2 (IPV4) | 0 | 0x80000000 (NF_IP_PRI_FIRST) | 同 |
| 5 | ip_sabotage_in | 0x100a50 | 10 (IPV6) | 0 | 0x80000000 (NF_IP6_PRI_FIRST) | 同 |

要点：官方把 IP 与 ARP 拆成两个 FORWARD hook（-1 / 0），而 6.18 树内只有一个 `br_nf_forward()` 包装（prio 0）。这是 hook 注册表层面的差异，不是三处 vendor delta 之一，但属于必须对齐的官方二进制行为，故恢复源按官方拆分布局实现，并删除 6.18 的包装函数。D-2 同时删除 6.18 的 `br_nf_local_in`（官方无第 7 项）。

---

## 4. 三处 vendor delta 与 D-2 的应用（前/后代码）

### 4.1 D-A：brnf_device_event 跳过 init_net

官方 REA 0x1005b0：`net=dev_net(dev)` 后仅当 `net != &init_net && !brnet->enabled` 才 `nf_register_net_hooks()`；init_net 直接返回 NOTIFY_OK。

前（6.18）：
```c
	net = dev_net(dev);
	brnet = net_generic(net, brnf_net_id);
	if (brnet->enabled)
		return NOTIFY_OK;
	ret = nf_register_net_hooks(net, br_nf_ops, ARRAY_SIZE(br_nf_ops));
```
后：
```c
	net = dev_net(dev);
	brnet = net_generic(net, brnf_net_id);

	if (net_eq(net, &init_net))
		return NOTIFY_OK;

	if (brnet->enabled)
		return NOTIFY_OK;
	ret = nf_register_net_hooks(net, br_nf_ops, ARRAY_SIZE(br_nf_ops));
```

### 4.2 D-B：bridge-nf-call-iptables 写入/读取时的 init_net 懒注册

官方 REA 0x100928 + 指令视图（`ev_40234d1e…`）。指令级确认：
- `0x100944 cbz w1, 0x10095c`：write==0（读）时跳过“非零钳位”，但**直接落到 0x10095c**；
- `0x10095c` 起比较 `ctl == &brnf_table[1]`，`0x10097c` 读 `brnet->enabled`，`0x100984` 读 `call_iptables`，随后 printk/rtnl/注册或注销。
即该懒注册块**不受 write 标志门控**（读也会触发），必须按二进制实现。

前（6.18）：
```c
	ret = proc_dointvec(ctl, write, buffer, lenp, ppos);
	if (write && *(int *)(ctl->data))
		*(int *)(ctl->data) = 1;
	return ret;
```
后（要点，完整实现见源文件）：
```c
	ret = proc_dointvec(...);
	if (write && *(int *)(ctl->data))
		*(int *)(ctl->data) = 1;

	if (ctl != &brnf_table[1])
		return ret;

	brnet = net_generic(&init_net, brnf_net_id);
	if (!brnet->enabled) {
		if (!brnet->call_iptables)
			return ret;
		printk("admin_enable br_netfilter\n");
		rtnl_lock();
		if (!nf_register_net_hooks(&init_net, br_nf_ops, ARRAY_SIZE(br_nf_ops)))
			brnet->enabled = true;
		rtnl_unlock();
		if (!brnet->enabled)
			return ret;
	}
	if (!brnet->call_iptables) {
		printk("admin_disable br_netfilter\n");
		rtnl_lock();
		nf_unregister_net_hooks(&init_net, br_nf_ops, ARRAY_SIZE(br_nf_ops));
		brnet->enabled = false;
		rtnl_unlock();
	}
	return ret;
```
sysctl 表项顺序/默认值与官方一致：arptables/iptables/ip6tables/filter-vlan/filter-pppoe/pass-vlan，默认 1/1/1/0/0/0，mode 0644（REA 0x100834 的 6 个 data 赋值与三组默认值初始化）。

### 4.3 D-C（IPv4）：pre-routing finish 永远走 fake rtable

官方 REA 0x101ad8：无 `ip_hdr`/daddr 比较、无 `ip_route_input`；直接 `bridge_parent_rtable(physindev)` → `skb_dst_set_noref` → 恢复 dev → 续桥。官方 UND 表无 `ip_route_input*`/`ip_route_output`/`__in_dev_get_rcu`/`ip_rt_put`，`.symtab` 无 `br_nf_pre_routing_finish_bridge`。

前（6.18，节选）：
```c
	if (br_nf_ipv4_daddr_was_changed(skb, nf_bridge)) {
		reason = ip_route_input(...);
		...
	} else {
		rt = bridge_parent_rtable(br_indev);
		...
	}
```
后：
```c
	rt = bridge_parent_rtable(br_indev);
	if (!rt) { kfree_skb(skb); return 0; }
	skb_dst_drop(skb);
	skb_dst_set_noref(skb, &rt->dst);

	skb->dev = br_indev;
	nf_bridge_update_protocol(skb);
	nf_bridge_push_encap_header(skb);
	br_nf_hook_thresh(NF_BR_PRE_ROUTING, net, sk, skb, skb->dev, NULL,
			  br_handle_frame_finish);
```
同时删除 `br_nf_pre_routing_finish_bridge()` 与 `br_nf_ipv4_daddr_was_changed()`（官方件不存在；保留会引入官方符号面之外的全职符号）。

### 4.4 D-C（IPv6）：同上

官方 REA 0x101bb8：无 `br_nf_ipv6_daddr_was_changed`、无 `v6ops->route_input`；fake rtable 后 `br_nf_hook_thresh(..., br_handle_frame_finish)`。恢复源按此删除 daddr 比较与 `nf_get_ipv6_ops()->route_input` 分支（`nf_ipv6_ops` 仍由 dev_queue_xmit 的 IPv6 分片路径使用，故导入保留）。

### 4.5 D-2：不编译 br_nf_local_in

官方 6 项 hook 无 BR LOCAL_IN。删除 6.18 的 `#if IS_ENABLED(CONFIG_NF_CONNTRACK)` 块（函数体 + ops 表项）以及 nf_conntrack_core.h 包含；这同时消除了官方 UND 表中不存在的 `nf_ct_hook`/`nf_conntrack_put` 依赖。`br_nf_hook_thresh()` 采用主裁定 #9 的 6.18 指针精确跳过版本。

### 4.6 FORWARD hook 拆分（与第 3 节配套）

前（6.18）：单个 `br_nf_forward(void*, skb, state)`，内部按协议调用 `br_nf_forward_ip(skb,state,pf)` / `br_nf_forward_arp(skb,state)`，ops 表仅 1 项（prio 0）。

后：`br_nf_forward_ip(void *priv, skb, state)` 内部自行判定 pf（先判族、再 pull encap、再 otherhost、再 validate），`br_nf_forward_arp(void *priv, skb, state)`；ops 表两项（-1/0）；删除包装函数。官方反编译 0x1010a0 的顺序即为“父口检查 → pf 判定 → pull → otherhost → validate”。

---

## 5. 逐函数 REA 验证表 — bridge2_netfilter

语料前缀 `P = work/pseudocode/lib__modules__5.6.3__net__bridge__bridge2_netfilter/functions/`。结论=恢复源与官方 REA 行为一致；“API 漂移”指 6.18 上游机制替换，不改变可观察语义（D-1）。

| # | 恢复函数/内联点 | 官方地址 | 语料 | 官方行为要点 | 结论 |
|---|---|---|---|---|---|
| 1 | `init_module` | 0x1024e0 | `P/0x1024e0.c` | pernet 注册 → netdevice notifier → `nf_br_ops=&br_ops` → printk("Bridge firewalling registered") | 一致 |
| 2 | `cleanup_module` | 0x102560 | `P/0x102560.c` | nf_br_ops=NULL → 注销 notifier → 注销 pernet | 一致 |
| 3 | `brnf_init_net` | 0x100834 | `P/0x100834.c` | 非 init netns kmemdup 表；6 个 data 指针；默认 1/1/1/0/0/0；register_net_sysctl("net/bridge") | 一致（6.18 用 `_sz`） |
| 4 | `brnf_exit_net` | 0x100ac4 | `P/0x100ac4.c` | enabled 则注销 6 hook；注销 sysctl；非 init netns kfree 表 | 一致 |
| 5 | `brnf_device_event` | 0x1005b0 | `P/0x1005b0.c` | REGISTER + IFF_EBRIDGE + ASSERT_RTNL；**D-A**；注册 6 hook；失败 NOTIFY_BAD | 一致（D-A） |
| 6 | `brnf_sysctl_call_tables` | 0x100928 | `P/0x100928.c` + `ev_40234d1e…` 指令 | proc_dointvec；钳位；`ctl==table[1]` 时 init_net 懒注册/注销；**不受 write 门控** | 一致（D-B） |
| 7 | `br_nf_pre_routing` | 0x1016a8 | `P/0x1016a8.c` | encap pull；port 检查；IPv6：call_ip6tables‖BROPT、ipv6_mod_enabled；IPv4：call_iptables‖BROPT、协议判定、validate、alloc、setup、ipv4_daddr、NF_HOOK(v4)、NF_STOLEN | 一致 |
| 8 | `br_nf_pre_routing_finish` | 0x101ad8 | `P/0x101ad8.c` | frag_max；otherhost；in_prerouting=0；fake rtable；noref dst；续桥 | 一致（D-C） |
| 9 | `br_nf_pre_routing_ipv6` | 0x101f48 + 0x101ffc–0x102047 | `P/0x101f48.c` + `ev_2f9edb73…` | validate/alloc/setup/ipv6_daddr；NF_HOOK(v6)；NF_STOLEN；结尾 static-key 分支确实调用 nf_hook_slow | 一致（截断已补全，见 5.1） |
| 10 | `br_nf_pre_routing_finish_ipv6` | 0x101bb8 | `P/0x101bb8.c` | IP6CB frag_max；otherhost；fake rtable；续桥 | 一致（D-C） |
| 11 | `br_validate_ipv6` | 0x101cd8 | `P/0x101cd8.c` | 40B pull；version=6；payload_len；HBH 校验；截断/trim/统计；memset IP6CB | 一致（6.18 `ipv6_payload_len()` 上游漂移，见 11） |
| 12 | `br_validate_ipv4`（内联） | 0x1006e4 | `P/0x1006e4.c` | 20B pull；ihl/version；csum；tot_len；trim；统计；memset IPCB | 一致 |
| 13 | `setup_pre_routing` | 0x1015f0 | `P/0x1015f0.c` | otherhost→HOST+标志；in_prerouting=1；physinif=ifindex；逻辑口；8021Q/PPPoE orig_proto；skb_orphan | 一致（6.18 physinif API） |
| 14 | `brnf_get_logical_dev` | 0x100538 | `P/0x100538.c` | pass_vlan_indev && tag → `__vlan_find_dev_deep_rcu` | 一致 |
| 15 | `nf_bridge_info_get`（内联） | 0x100a30 | `P/0x100a30.c` | active_extensions bit0 + ext offset[0] | 一致（6.18 skb_ext_find） |
| 16 | `nf_bridge_update_protocol` | 0x101258 | `P/0x101258.c` | orig_proto 1→8021Q，2→PPPoE | 一致 |
| 17 | `nf_bridge_encap_header_len` | 0x100dac | `P/0x100dac.c` | 8021Q=4，PPPoE=8 | 一致 |
| 18 | `nf_bridge_push_encap_header`（内联） | 0x100dd4 | `P/0x100dd4.c` | skb_push + network_header 调整 | 一致 |
| 19 | `nf_bridge_pull_encap_header(_rcsum)`（内联） | 0x100e08 | `P/0x100e08.c` | skb_pull(_rcsum) + network_header 调整 | 一致 |
| 20 | `nf_bridge_info_free`（内联） | 0x100ab0 | `P/0x100ab0.c` | 有扩展则 `__skb_ext_del(skb, 0)` | 一致 |
| 21 | `br_nf_forward_finish` | 0x1019d4 | `P/0x1019d4.c` | ARP 分支用 cb 存 in；IP 取 physindev；frag_max；push encap；hook_thresh(br_forward_finish) | 一致 |
| 22 | `br_nf_forward_ip` | 0x1010a0 | `P/0x1010a0.c` | get/unshare/parent；pf 判定；pull；otherhost；validate；frag_max；physoutdev；NF_HOOK(FORWARD)；NF_STOLEN | 一致（独立 hook -1） |
| 23 | `br_nf_forward_arp` | 0x100f90 | `P/0x100f90.c` | out 端口；call_arptables‖BROPT；VLAN pull；arphdr 拉取；ar_pln==4；cb=state->in；NF_HOOK(ARP FORWARD)；NF_STOLEN | 一致（独立 hook 0） |
| 24 | `br_nf_push_frag_xmit` | 0x100bf4 | `P/0x100bf4.c` | skb_cow_head；VLAN tag；拷 MAC；push encap；ext del；`br_dev_queue_push_xmit` | 一致 |
| 25 | `br_nf_dev_queue_xmit`（含内联 `br_nf_ip_fragment`/`nf_bridge_mtu_reduction`） | 0x101294 | `P/0x101294.c` | mtu/frag_max；GSO 或 len+reserved≤mtu 快路；v4/v6 validate+分片；-EMSGSIZE | 一致（6.18 `skb_valid_dst` 加固保留，见 11） |
| 26 | `br_nf_post_routing` | 0x100e3c | `P/0x100e3c.c` | nf_bridge+physoutdev；realoutdev；pf；pull；NF_HOOK(POST_ROUTING)；NF_STOLEN | 一致 |
| 27 | `ip_sabotage_in` | 0x100a50 | `P/0x100a50.c` | sabotage_in_done；L3 master/slave；in_prerouting；置位后 okfn；NF_STOLEN | 一致 |
| 28 | `br_nf_dev_xmit`（含内联 slow path） | 0x100d20 | `P/0x100d20.c` | nf_bridge && bridged_dnat；pull L2；恢复 neigh_header；br_handle_frame_finish；返回 1 | 一致（D-C 后为死路径，按官方保留） |
| 29 | `br_nf_hook_thresh` | 0x101900 | `P/0x101900.c` | 取 hooks[hook]；跳过已调用项；nf_hook_slow；ret==1 回 okfn | 一致（主裁定 #9：6.18 指针跳过版） |
| 30 | `br_validate_ipv6` 的 HBH 分支 / `is_vlan_ip`(0x100360)/`is_vlan_ipv6`(0x1003b8)/`is_vlan_arp`(0x100410)/`is_pppoe_ip`(0x100468)/`is_pppoe_ipv6`(0x1004d0)/`vlan_proto`(0x10032c)/`pskb_may_pull`(0x100698)/`NF_HOOK`(0x100b48) | — | 对应 `P/0x100360.c` 等 | 协议谓词、brnf_net 开关、pull 语义、按 pf 取 hooks 数组并 nf_hook_slow | 一致（nf_ip6_check_hbh_len 6.18 为外部导出，见 9.4） |

官方件**不存在、故我方删除**的 6.18 函数：`br_nf_local_in`、`br_nf_forward`（包装）、`br_nf_pre_routing_finish_bridge`、`br_nf_ipv4_daddr_was_changed`、`br_nf_ipv6_daddr_was_changed`。

### 5.1 反编译截断案例（br_nf_pre_routing_ipv6）

- 语料 body 为两段：`0x101f48–0x101ffb` 与 `0x102040–0x102047`，中间 `0x101ffc–0x10203f` 未被 Ghidra 归入函数。
- 处理：按 REA 报错建议，写 seed 文件 `0x101ffc<TAB>function`，以 `REA_GHIDRA_SEED_FILE` 新开 REA 进程，`rea instructions <ko> 0x101ffc`（evidence `ev_2f9edb730d20bf26440ddc25217939fe811751b3ddd77901ed04f9ad3219f3e9`）。
- 解码：`ldr x2,[x20,#0xaf0]` 读 `net->nf.hooks_ipv6[NF_INET_PRE_ROUTING]`；非空则构造 nf_hook_state（pf=0xa）并 `bl nf_hook_slow`；`cmp w0,#1; b.eq 0x101fe8` 回落 okfn；否则 `mov w0,#2`（NF_STOLEN）。
- 结论：**IPv6 PRE_ROUTING 钩子确实执行**；6.18 源里的 `NF_HOOK(NFPROTO_IPV6, NF_INET_PRE_ROUTING, …, br_nf_pre_routing_finish_ipv6); return NF_STOLEN;` 原样保留，不得据截断伪代码删除。

---

## 6. 逐函数 REA 验证表 — bridge2 扩展

语料前缀 `Q = work/pseudocode/lib__modules__5.6.3__net__bridge__bridge2/functions/`（target sha `e492c37e…`）。

| # | 恢复内容 | 官方地址 | 语料 | 官方行为要点 | 我方源 | 结论 |
|---|---|---|---|---|---|---|
| 1 | `br_netfilter_rtable_init` | 0x10f64c | `Q/0x10f64c.c` | refcnt=1；dst.dev=br->dev；`dst_init_metrics(br_dst_default_metrics, read_only=1)`（0x128551 低位置 1）；flags=`DST_NOXFRM|DST_FAKE_RTABLE`(0x12)；ops=&fake_dst_ops | `$R/bridge2/br_nf_core.c`（6.18：rcuref_init、dst_init_metrics(br->metrics,false)、dst_metric_set MTU、同 flags/ops） | 功能一致；metrics 来源为 6.18 上游演进（见 11） |
| 2 | `br_nf_core_init` | 0x12c800 | `Q/0x12c800.c` | dst_entries_init（内联为 percpu 分配） | 6.18 `br_nf_core.c` 调 `dst_entries_init()`（6.18 为 include/net/dst_ops.h 内联） | 一致 |
| 3 | `br_nf_core_fini` | 0x10f690 | `Q/0x10f690.c` | dst_entries_destroy（内联 percpu 释放） | 同 | 一致 |
| 4 | `nf_call_iptables_show` | 0x125300 | `Q/0x125300.c` | `sprintf("%u\n", br_opt_get(BROPT_NF_CALL_IPTABLES))`（options bit2） | 6.18 `br_sysfs_br.c` 同名实现 | 一致 |
| 5 | `nf_call_ip6tables_show` | 0x1252d0 | `Q/0x1252d0.c` | bit3 | 同 | 一致 |
| 6 | `nf_call_arptables_show` | 0x1252a0 | `Q/0x1252a0.c` | bit4 | 同 | 一致 |
| 7 | `nf_call_iptables_store` | 0x1261e0 | `Q/0x1261e0.c` | ns_capable；解析；rtnl_trylock；br_opt_toggle(bit2)；netdev_state_change；unlock | 6.18 `set_nf_call_iptables` + `store_bridge_parm` | 一致（`kstrtoul` vs `simple_strtoul` 上游漂移，见 11） |
| 8 | `nf_call_ip6tables_store` | 0x1260f0 | `Q/0x1260f0.c` | 同上，bit3 | 同 | 一致（同上） |
| 9 | `nf_call_arptables_store` | 0x126008 | `Q/0x126008.c` | 同上，bit4 | 同 | 一致（同上） |
| 10 | `br_opt_toggle` | 0x10f3a8 | `Q/0x10f3a8.c` | options 位读写 + 变更通知 | 6.18 上游同源 | 一致 |
| 11 | `br_changelink` 的 IFLA_BR_NF_CALL_* | 0x11b1c4 | `Q/0x11b1c4.c` | 数组项 +0x120/+0x128/+0x130（=attr 0x24/0x25/0x26）分别 `br_opt_toggle(bits 2/3/4, !!val)` | 6.18 `br_netlink.c` 三处 `#if IS_ENABLED(CONFIG_BRIDGE_NETFILTER)` | 一致 |
| 12 | `br_fill_info` 的 IFLA_BR_NF_CALL_* | 0x11a808 | `Q/0x11a808.c` | 依次 `nla_put(0x24/0x25/0x26, 1B)`，值取 options bit2/3/4 | 6.18 `br_netlink.c` `br_fill_info()` 同 | 一致 |

---

## 7. S-1 冻结豁免条目（bridge2）

| 项 | 内容 |
|---|---|
| 豁免对象 | 冻结模块 `$R/bridge2` |
| 变更 | 仅 `Makefile`：新增 `bridge2-$(subst m,y,$(CONFIG_BRIDGE_NETFILTER)) += br_nf_core.o`；更新注释。无 .c 改动。 |
| 理由 | 官方 bridge2 二进制含 `br_netfilter_rtable_init`@0x10f64c、`br_nf_core_init`@0x12c800、`br_nf_core_fini`@0x10f690 与 nf_call_* sysfs/netlink ABI；bridge2_netfilter 的 D-C 路径会解引用 `br->fake_rtable`，不链接 br_nf_core 则该模块对无可用 fake rtable，属功能缺失/指针风险。 |
| 范围 | 仅在构建内核打开 `CONFIG_BRIDGE_NETFILTER`（#149 已为 y）时生效；宏关闭时与原冻结件完全等价。6.18 源中相关代码均为上游宏内实现，非新写行为。 |
| 证据 | 第 6 节 REA 表（12 项）；官方 hook/结构证据见 recon §2。 |
| 验证 | 21 导出集合不变且 `Module.symvers` 与扩展前基线 sha256 **逐字节相同**（`2362c43f…29b6`）；bridge2.ko 现含 `br_netfilter_rtable_init`/`br_nf_core_init`/`br_nf_core_fini`/`fake_dst_ops` 与 `nf_call_iptables|ip6tables|arptables` sysfs 串；#149 编译 rc=0。 |
| 回滚 | `$S/patches/0001-…patch`，反向 dry-run 已验证（`patch -R -p1 --dry-run` rc=0）。回滚 Makefile 后以宏关闭配置重编即回到原冻结面。 |
| 风险 | 宏打开会改变 `struct net_bridge` 布局（fake_rtable/metrics 与 nf_call 选项位）；本波只重编了 bridge2 与 bridge2_netfilter，**集成波必须全量重编 19 模块**（recon 已审计：仅 bridge2 条件编译 TC_SKB_EXT，cls_linear 仅注释，ebt_* 不用 skb_ext）。 |

---

## 8. 21 导出零差异证明

扩展前基线（recon §4.1，`Module.symvers` sha256 `2362c43f…29b6`）与扩展后 `$R/bridge2/Module.symvers` **文件哈希完全相同**，21 项逐名一致：

```
nf_br_ops  br_fdb_find_port  br_fdb_find_port_hold
br_fdb_add_or_refresh_by_netdev  br_fdb_clear_offload
br_dev_queue_push_xmit  br_forward_finish  br_forward
br_port_flag_is_set  br_handle_frame_finish
br_multicast_enabled  br_multicast_router  br_multicast_list_adjacent
br_multicast_has_querier_anywhere  br_multicast_has_querier_adjacent
br_vlan_enabled  br_vlan_get_proto  br_vlan_get_pvid
br_vlan_get_pvid_rcu  br_vlan_get_info  br_fdb_find_vid_by_mac
```

- 数量：21/21，集合 diff 为空。
- 类型：`br_forward` 为 `EXPORT_SYMBOL`（冻结件既有 vendor 变更，本波未动），其余 `EXPORT_SYMBOL_GPL`。
- br_nf_core.o 三个全局函数均**未** EXPORT_SYMBOL，不进入导出面。
- 结论：扩展对 21 导出的名称、数量、导出类型零影响。

---

## 9. 编译证据（#149 scratch）

### 9.1 独立 objtree 与命令

不写入 W2-D1 的 `build149`。在 `work/kernel149/w2d2-obj` 建自有 O= 目录：

```
cp build149/.config w2d2-obj/.config        # sha256 与 build149/.config 相同：0e24335f…bc78
make -C linux-6.18.60-149-src O=w2d2-obj ARCH=arm64 \
     CROSS_COMPILE=aarch64-openwrt-linux-musl- olddefconfig modules_prepare
make -C linux-6.18.60-149-src O=w2d2-obj M=$R/bridge2 ARCH=arm64 \
     CROSS_COMPILE=aarch64-openwrt-linux-musl- modules
make -C linux-6.18.60-149-src O=w2d2-obj M=$R/bridge2_netfilter ARCH=arm64 \
     CROSS_COMPILE=aarch64-openwrt-linux-musl- modules
```
（`w2d2-obj/Module.symvers` 从 `build149/Module.symvers` 复制，sha256 同为 `b2d2f7c8…754b`。）

| 步骤 | rc | 日志 |
|---|---|---|
| modules_prepare | 0 | `$S/compile_logs/w2d2_prepare.log` |
| bridge2（扩展后） | 0（`br_nf_core.o` 已编入） | `$S/compile_logs/w2d2_build_bridge2.log` |
| bridge2_netfilter | 0 | `$S/compile_logs/w2d2_build_bnf.log` |

共享件完整性：编译前后 `build149/Module.symvers` 与 `w2d2-obj/Module.symvers` 均保持 `b2d2f7c8…754b` 不变；未修改 #149 源树与构建目录。

### 9.2 产物与 modinfo

```
bridge2.ko              3,282,016 B  20becd84…b43bd
bridge2_netfilter.ko      250,688 B  04b8a444…cc756
name=bridge2            vermagic=6.18.60 SMP mod_unload aarch64   depends=
name=bridge2_netfilter  vermagic=6.18.60 SMP mod_unload aarch64   depends=bridge2
```
`depends: bridge2` 由 modpost 通过 `KBUILD_EXTRA_SYMBOLS=$R/bridge2/Module.symvers` 生成，正确表达四个 bridge2 导入：`br_handle_frame_finish`、`br_forward_finish`、`br_dev_queue_push_xmit`、`nf_br_ops`。官方件 `depends=` 为空系其厂商构建方式所致；我方依赖行是 depmod 装载顺序所需，属构建系统差异（行为上仍必须先加载 bridge2）。

构建日志中 `missing MODULE_DESCRIPTION()` 警告系 #149 `CONFIG_MODULE_STRIPPED=y`（6.18 `MODULE_INFO_STRIP`）主动剥离 author/description 所致（bridge2 同样表现，为既有构型）；源码内 `MODULE_DESCRIPTION` 完整存在，非缺失，与官方件的 modinfo 文本差异仅由内核构建配置造成、功能无关。

### 9.3 未定义符号对照（官方 37 → 我方 41）

官方 37（33 函数 + 4 数据）**全部覆盖**；其中 4 项因 6.18 上游换名：

| 官方 | 我方（6.18） | 说明 |
|---|---|---|
| `register_net_sysctl` | `register_net_sysctl_sz` | 6.18 宏展开 |
| `printk` | `_printk` | 6.18 printk 宏 |
| `kmemdup` | `kmemdup_noprof` | 6.18 分配器命名 |
| `kfree_skb` | `sk_skb_reason_drop` | 6.18 带 reason 的丢弃路径 |

6.18 新增 helper（官方件无、D-1 基线所致，4 项）：
`dev_get_by_index_rcu`（physinif→dev helper）、`dst_release`（noref 前 `skb_dst_drop` 上游加固）、`nf_ip6_check_hbh_len`（6.18 HBH 检查改为外部函数）、`jiffies`（`br_nf_dev_queue_xmit` 内联 dst 过期/MTU 检查）。

验证：对 `$R/bridge2_netfilter/bridge2_netfilter.ko` 的 41 个 UND 逐个在 `w2d2-obj/Module.symvers` 或 `$R/bridge2/Module.symvers` 中命中（脚本输出 `ALL_CHECKED`，无 MISSING）；modpost rc=0 为最终证明。

### 9.4 bridge2 侧新导入

`br_nf_core.o` 编入后新增（均由 #149 vmlinux 解析）：`__percpu_counter_init_many`、`percpu_counter_destroy_many`、`free_percpu`、`system_percpu_wq`（6.18 `dst_entries_init/destroy` 内联实现）。官方 5.6.3 对应 `dst_entries_init/destroy` 外部符号；语义等价。

---

## 10. 镜像同步（R-08）

- 方向：服务器 → Windows `E:\project\ipq_router\XG-040G-MD\fwdfast\fwdfast_kmod\`
- 范围：`bridge2/`（41 个源文件，含更新后的 Makefile）+ `bridge2_netfilter/`（3 个文件），排除 `*.mod.c` 等生成物。
- 结果：45/45 文件逐文件 sha256 **0-diff**（`MIRROR_0DIFF_45FILES`）。
- 构建产物检查：镜像内 `*.o/*.ko/*.cmd/*.mod/*.mod.c/Module.symvers/*.order` 计数为 **0**。

---

## 11. 遗留项与待证（不阻塞 SOURCES-READY）

1. **br_validate_ipv6 的 6.18 `ipv6_payload_len()`**：官方 5.6.3 直接 `ntohs(payload_len)`；6.18 在 `skb->protocol != ETH_P_IPV6` 时改用 `skb->len - network_offset - 40`。VLAN/PPPoE 进入 validate 时 protocol 尚未改写，语义可能不同——按 D-1 保留 6.18 实现，待 QEMU Q-5/Q-6 验证（**待证**）。
2. **`skb_valid_dst()` 加固**：6.18 在 dev_queue_xmit 分片前增加 metadata/template dst 拒绝；官方 5.6.3 无。按 D-1 保留（更安全），非三处 vendor delta（**待证**有无可观察差异）。
3. **sysfs store 解析**：官方 `simple_strtoul`（容忍尾随字符），6.18 `store_bridge_parm` 用 `kstrtoul`（拒绝）。属上游漂移；names/values/权限/开关语义一致，边界输入差异**待证**可接受。
4. **D-B 读触发**：官方二进制读 `bridge-nf-call-iptables` 也会触发懒注册（本报告已按二进制实现）；QEMU Q-2/Q-7 原矩阵只覆盖写，建议补一条“读触发”观察（**待证**）。
5. **metrics 来源**：官方 5.6.3 fake rtable 用固定默认 metrics（1500/read_only）；6.18 用 `br->metrics` 并随 MTU 更新。属上游演进，**待证**在 DNAT/分片场景无差异。
6. **bridge2 的 `IS_MODULE(CONFIG_BRIDGE_NETFILTER)` 提示串**：官方为 =m 时打印 “filtering via arp/ip/ip6tables…”，#149 为 =y 故不打印；仅启动日志差异（**待证**是否要求逐字节日志 parity）。
7. 6.18 `br_nf_local_in` 缺失带来的多播 conntrack 竞争（上游修复）按 D-2 放弃；若 QEMU Q-5 暴露问题，再按 S-1 证据豁免加回。

---

## 12. 交接清单（集成波）

1. **编译（顺序固定）**
   1. 扩展后 `bridge2`（本波产物已可复现；使用 #149 配置的 objtree）；
   2. `bridge2_netfilter`（`KBUILD_EXTRA_SYMBOLS` 指向 bridge2 的 `Module.symvers`）；
   3. `xt_physdev.ko` 直接取 `build149/net/netfilter/xt_physdev.ko`（sha256 `ca0ae9f8…2573`，52,128 B）。
2. **写入 initrd/rootfs**：`bridge2.ko`（`20becd84…`）、`bridge2_netfilter.ko`（`04b8a444…`）、`xt_physdev.ko`（`ca0ae9f8…`）；模块哈希入 FIT/initrd 身份登记。
3. **装载序**：`… switch → bridge2 → bridge2_netfilter → air_en8811h … ebtables ×3 →（按需）xt_physdev`。`bridge2_netfilter` 的 `depends: bridge2` 要求 bridge2 先入；`xt_physdev` 的 `request_module("br_netfilter")` 名称不匹配 `bridge2_netfilter`，须预载。
4. **QEMU 矩阵**：按 recon §5.3 的 Q-1～Q-10 执行；本波源码对应关系：
   - Q-1 默认 sysctl/加载无 admin_enable；Q-2 写 1/0 触发 admin_enable/admin_disable（另加读触发观察）；
   - Q-3 官方 CLI use-ip-firewall；Q-4 physdev；Q-5 ebtables；Q-6 IPv6；Q-7 ARP（注意懒注册只由 iptables 开关触发）；Q-8 非 init netns；Q-9 卸载/重载；Q-10 bridge2 21 导出与桥表回归。
5. **内核侧**：Kconfig 放宽补丁已在 `$S/patches/kernel149-kconfig-bridge-netfilter-relax.patch`（W2-D1），#149 配置已含 `CONFIG_BRIDGE_NETFILTER=y` 与 `CONFIG_NETFILTER_XT_MATCH_PHYSDEV=m`；集成波不要重复改内核，只需全量重编 19 模块以吸收 `SKB_EXT_*` id 位移与 `struct net_bridge` 布局变化。
6. **入库**：源码见 `$R/bridge2_netfilter/` 与 `$R/bridge2/Makefile`；补丁见 `$S/patches/0001-…`；本报告与证据见 `$S/`。

---

（完）
