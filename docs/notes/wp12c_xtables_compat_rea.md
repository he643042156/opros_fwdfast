# WP12C：RouterOS 7.26 xtables/ebtables 目标与匹配 ABI 对 6.18.60 内核树的只读 REA 审计

- 子代理：Subagent 3A（Read-Only REA Audit）
- 日期：2026-11-30
- 范围：`nova/bin/net`（7.26beta7，armhf/32 位）→ 7.26 官方 `lib/modules/5.6.3/**/*.ko`（aarch64）与 REA 伪代码 → `$K=linux-6.18.60-realdev`（#134，板上运行中内核）源码/配置/vmlinux
- 硬规则遵守：未访问 192.168.50.136、未使用串口/relay/.lock、未修改任何源码/git/TFTP；本报告所有板上事实均引用 `staging/wp12/board5_diag/` 既有产物。
- 证据等级约定：**已证实**（有文件/地址/字节证据）；**推断**（明确标注，不作定论）。

---

## 0. 结论摘要

1. **`-j MARK` 的唯一硬阻断已再次独立确认**：`nova/bin/net` 的 mangle 动作编译器在 `NET:0xb250c` case `0x1e`/`0x24` 调用 `FUN_000abb0c(msg,"MARK",0xc,3)`，即 **target=MARK、revision=3、targetsize=0xc(12)**；而 #134 vmlinux 的内建 `mark_tg_reg`（`0xffffffc0825f21b0`）只有两个 `MARK rev=2, targetsize=8`（IPv4/IPv6），**不存在 rev3**。`xt_request_find_target(NFPROTO_IPV4,"MARK",3)` 返回 `-ENOENT`，`find_check_entry()` 静默失败（`$K/net/ipv4/netfilter/ip_tables.c:515-556`，无 pr_err），整个 `IPT_SO_SET_REPLACE` 失败。这是 Queue Tree/cls_fw 计数器为 0 的直接原因。
2. **32 位兼容对齐问题不存在 4 字节偏移**：`FUN_000abb0c` 写入的 `target_size = ((size+7)&~7)+0x20`；MARK(0xc) → **0x30（48）**，不是 0x2c。ARM32 EABI 的 `__alignof__(u64)=8`，`XT_ALIGN(12)=16`；arm64 内核 `XT_ALIGN(12)=16`，`COMPAT_XT_ALIGN(12)=16`（`compat_u64` 在 arm64 上是 8 对齐），故 `xt_compat_target_offset()=0`。vmlinux 反汇编（`0xffffffc080781620`）用 `and #0xfffffff8` 证实两边都是 8 字节对齐。
3. **`compat_get_entries` 回复布局与 net 解析逐字节一致**：v4 头部 0x28、目标区偏移 0x60、计数器 16 字节、步长 0x70；v6 头部 0x28、计数器偏移 0x98、步长 0xa8（vmlinux `0xffffffc08081b400` / `0xffffffc0808ab860`）。net 解析（`FUN_000abc88`/`FUN_000abdc8`）使用完全相同的偏移。**因此 mangle BYTES 高 32 位垃圾不是内核 compat 布局问题**（详见 §6）。
4. **除 MARK rev3 外，7.26 用户态还依赖 5 个 passthrough 目标语义**：`CONNMARK rev1`（用户数据第 13 字节）、`TCPMSS rev0`（第 2 字节）、`DSCP rev0`（第 1 字节）、`TTL/HL rev0`（第 2 字节）。6.18.60 里 CONNMARK/TCPMSS 的 revision 存在（对齐后尺寸检查能过），但完全忽略 passthrough，返回 `XT_CONTINUE`；DSCP/TTL/HL **目标根本没有编译进 #134**（`.config` 关闭），属于硬缺失。
5. **现有 6.18.60 构建相对 7.26 用户态还有大批硬缺失**：目标 `NETMAP`、`REDIRECT`、`SNPT/DNPT`、`ULOG`、`SNIF`、`TARPIT`、`SAME`、`PASSTHR`、`SETPRIO`、`ROUTE`、`CLEARDF`、`IPV4OPTSSTRIP`；匹配 `string`、`statistic`、`realm`、`connbytes`、`helper`、`physdev`、`tcpmss`、`connlimit`、`limit`、`devlist`、`appmark`、`tls`、`layer7`、`psd`、`ulog` 等。`work/fwdfast_kmod/xt_misc/xt_misc.c` 的现有移植 **多处名称/尺寸与 7.26 官方 xt_misc.ko 不一致**（如 `passthrough` vs `PASSTHR`、`pcc` vs `per_connection_classifier`、`route` vs `ROUTE`、`IPV4OPTSTRIP` vs `IPV4OPTSSTRIP`，`connrate/limit/devlist/connlimit` 尺寸分别 24/24/8/12 vs 官方 10/32/36/32）。
6. **ebt_mark / ebt_mark_m 无差异**：7.26 与 6.18 均为 `mark` rev0 targetsize16/compatsize8（带 compat_from/to_user）与 `mark_m` rev0 matchsize24/compatsize12（带 compat_from/to_user）；6.18 已构建的 ebtables 模块注册数据与 7.26 官方逐项一致。桥侧缺口仅为厂商 `ebt_snif.ko`（SNIF f7/16）与 `ebt_ulog.ko`（ULOG/ulog f7/64）。

---

## 1. 证据来源与坐标

| 类别 | 路径/地址 |
|---|---|
| 7.26 用户态 | `$R/work/rootfs/nova/bin/net`（ELF 32-bit ARM EABI5，sha256 `fc7ab1e5a2ac23ad363a9239bd15ca71440932f12adda264653d894be9029c95`，见 `work/pseudocode_user/MODULES.tsv`） |
| net 反汇编 | 本次在 ax3lab 生成 `/tmp/netdis/net.dis`（`objdump -d`，18,452,419 字节） |
| net 伪代码 | `$R/work/pseudocode_user/nova__bin__net/functions/*.c`（Ghidra 12.2） |
| 7.26 官方模块（标准） | `$R/work/rootfs/lib/modules/5.6.3/kernel/net/{netfilter,ipv4/netfilter,ipv6/netfilter,bridge/netfilter}/*.ko`（aarch64，多数未 strip） |
| 7.26 官方模块（厂商） | `$R/work/rootfs/lib/modules/5.6.3/net/{netfilter,ipv4/netfilter,bridge}/*.ko` 与 `$R/work/rootfs/lib/modules/5.6.3/misc/appmark.ko` |
| 7.26 模块 REA | `$R/work/pseudocode/lib__modules__5.6.3__{kernel__net__netfilter,net__netfilter,misc}__*/` |
| 6.18.60 树 | `$K=$R/ros-kernel/linux-6.18.60-realdev`（板上 #134，`uname` 见 board5 报告；`$K/vmlinux` 与 wp12b.itb 内核数据块一致） |
| 6.18.60 注册表 | 由 `$K/vmlinux.unstripped` 的 `.data..read_mostly` 内嵌 `xt_target/xt_match` 结构扫描（`/tmp/netdis/vmlinux_scan.py`） |
| 7.25.1 GPL | `/home/free/ros-work/linux-5.6.3.patch`（24,886,104 字节）、`/home/free/ros-work/linux-5.6.3-mtk/`、`$R/gpl/xt_misc/xt_misc.c` |
| 板上证据（引用） | `$R/work/fwdfast_kmod/realdevice_merge/staging/wp12/board5_diag/`（报告、mangle stats、ro_nl_dump 原始 dump） |

---

## 2. `nova/bin/net` 的 xtables 请求全集

### 2.1 目标写入器 `FUN_000abb0c` / `FUN_000abb6c`（已证实）

`FUN_000abb0c(msg, name, size, rev)`（`NET:0xabb0c`）：

```
r4 = (size + 7) & ~7; r4 += 0x20;          // XT_ALIGN(size) + sizeof(struct xt_entry_target=0x20)
strh r4 -> entry+0                          // u.target_size
strncpy(entry+2, name, 29)                  // name[29]
strb rev -> entry+31                        // u.user.revision
data 起始 = entry+0x20
```

`FUN_000abb6c(msg, name, size)`（`NET:0xabb6c`）唯一区别是 revision 固定写 0。

关键点：**`size` 是“内核结构体大小”，写入的 `target_size` 是对齐后的总长**。MARK 的 0xc → 0x10+0x20 = **0x30**。ARM32 上 `__alignof__(u64)=8`（net 自己用 `(x+7)&~7` 证实），所以不是 0x2c。

`FUN_000aca78`（`NET:0xaca78`）另用 `FUN_000abb6c(msg, "", 4)` 生成标准 target（`target_size=0x28`）；verdict 写入 data 偏移 0：0xffffffff=DROP、0xfffffffb=RETURN、0xfffffffe=ACCEPT。

### 2.2 目标请求表（`bl 0xabb0c/0xabb6c` 的全部调用点，按名称/路径展开为 35 条）

字符串地址来自 .rodata 字面量池解析；“大小”为传给 `FUN_000abb0c/6c` 的结构体字节数。

| # | 调用地址 | 名称 | rev | size | 对齐后 target_size | 说明/字面量 |
|---|---|---|---|---|---|---|
| 1 | `0xaca90` | `""`（标准） | 0 | 4 | 0x28 | `DAT_0x192099`；verdict 目标 |
| 2 | `0xacb78` | `ERROR` | 0 | 0x1e | 0x28 | 0x19d163；表尾错误项 |
| 3 | `0xacc48` | `ULOG` | 0 | 0x40 | 0x48 | 0x18deed |
| 4 | `0xaccd8` | `PASSTHR` | 0 | 4 | 0x28 | 0x18e8a1 |
| 5 | `0xaccfc` | `ADDRLIST` | 0 | 0x18 | 0x38 | 0x18e8a9 |
| 6 | `0xacd50` | `ADDRLIST` | 0 | 0x18 | 0x38 | 同上（另一路径） |
| 7 | `0xacda4` | `SNIF` | 0 | 0x10 | 0x30 | 0x18df10 |
| 8 | `0xacdd8` | `SNIF` | 0 | 0x10 | 0x30 | 同上 |
| 9 | `0xace18` | `FASTPATHCONN` | 0 | 1 | 0x28 | 0x18e8b2 |
| 10 | `0xacfe0` | `FASTPATHCONN6` | 0 | 1 | 0x28 | 0x18e8de |
| 11 | `0xad208` | `REJECT` | 0 | 4 | 0x28 | 0x18e8ec |
| 12 | `0xad234` | `TARPIT` | 0 | 0 | 0x20 | 0x18e8f3 |
| 13 | `0xad268` | `REJECT` | 0 | 4 | 0x28 | 另一路径 |
| 14 | `0xb2544` | `MARK` | **3** | 0xc | **0x30** | 0x18edd6；case 0x1e |
| 15 | `0xb2588` | `CONNMARK` | 1 | 0x10 | 0x30 | 0x18edd2；case 0x1f |
| 16 | `0xb25d4` | `TCPMSS` | 0 | 4 | 0x28 | 0x18eddb；case 0x20 |
| 17 | `0xb2600` | `DSCP` | 0 | 2 | 0x28 | 0x18ede2；case 0x21 |
| 18 | `0xb2630` | `IPV4OPTSSTRIP` | 0 | 1 | 0x28 | 0x18ede7；case 0x22 |
| 19 | `0xb2654` | `TTL` | 0 | 3 | 0x28 | 0x18edf5；case 0x23 |
| 20 | `0xb2690` | `MARK` | **3** | 0xc | **0x30** | case 0x24（route-mark） |
| 21 | `0xb26c0` | `SETPRIO` | 0 | 8 | 0x28 | 0x18df08；case 0x25 |
| 22 | `0xb26f8` | `ROUTE` | 0 | 8 | 0x28 | 0x18ee04；case 0x29 |
| 23 | `0xb2724` | `DNPT` | 0 | 0x24 | 0x40 | 0x18ee0a；case 0x2c |
| 24 | `0xb2738` | `SNPT` | 0 | 0x24 | 0x40 | 0x18ee0f；case 0x2b（跳至同一发射点） |
| 25 | `0xb2828` | `SNAT` | 1 | 0x28 | 0x48 | 0x18ee28；IPv6 NAT 编译器 |
| 26 | `0xb2898` | `DNAT` | 1 | 0x28 | 0x48 | 0x18ee2d；IPv6 NAT |
| 27 | `0xb28a4` | `NETMAP` | 0 | 0x28 | 0x48 | 0x18ee32；IPv6 NAT |
| 28 | `0xb28b4` | `MASQUERADE` | 0 | 0x28 | 0x48 | 0x18ee14；IPv6 NAT |
| 29 | `0xb28c0` | `REDIRECT` | 0 | 0x28 | 0x48 | 0x18ee1f；IPv6 NAT |
| 30 | `0xb6420` | `DNAT` | 0 | 0x14 | 0x38 | 0x18ee2d；IPv4 NAT |
| 31 | `0xb64bc` | `SAME` | 0 | 0xb8 | 0xd8 | 0x18ef6b；IPv4 NAT |
| 32 | `0xb6590` | `REDIRECT` | 0 | 0x14 | 0x38 | 0x18ee1f；IPv4 NAT |
| 33 | `0xb65c8` | `MASQUERADE` | 0 | 0x14 | 0x38 | 0x18ee14；IPv4 NAT |
| 34 | `0xbbe1c` | `NOTRACK` | 0 | 0 | 0x20 | 0x18f290；raw 表 |
| 35 | `0xbbe54` | `NOTRACK` | 0 | 0 | 0x20 | 0x18f290；另一 family |

说明：
- case `0x1e` 写入 `mark=(v&0xfff)<<12`、`mask=0x00fff000`、`passthrough=*(u8*)(rule+0x50)`；case `0x24` 写入 `mark=v&0xfff`、`mask=0xfff`。两者都用 rev3，仅 mask/移位不同。
- `0xb250c` 的 case 到 RouterOS action 编号的映射由 switch 表决定；case 0x1e/0x24 是 `mark-packet`/route-mark 类动作（与 WP12C-A1 报告一致）。
- 0xb2804 段（IPv6 NAT）通过 `ldm` 4×u32 处理 128 位地址并对端口做 `rev16`，可确认为 IPv6 编译器；0xb63f8 段使用 20 字节 `nf_nat_ipv4_multi_range_compat`，为 IPv4 编译器。

### 2.3 匹配写入器 `FUN_000a828c` / `FUN_000a87a0`（已证实）

- `FUN_000a828c(msg, name, size, rev)`（`0xa828c`）：与目标同构，`match_size = XT_ALIGN(size)+0x20`，name@2、revision@31。
- `FUN_000a87a0(msg, name, size)`（`0xa87a0`）：revision 固定 0。

### 2.4 匹配请求表（全部 48 个调用点去重）

| 名称 | rev | size | 对齐后 match_size | 发射器 | 调用地址（示例） |
|---|---|---|---|---|---|
| `multiport` | 1 | 0x30 | 0x50 | a828c | 0xa8314/0xa8388/0xa83fc |
| `mark` | 1 | 0xc | 0x30 | a828c | 0xa8470/0xa84c8/0xaa104 |
| `connmark` | 1 | 0xc | 0x30 | a828c | 0xa8548 |
| `appmark` | 1 | 0xc | 0x30 | a828c | 0xa85c0（字面量 0x18e4d5） |
| `tos` | 1 | 3 | 0x28 | a828c | 0xa8634 |
| `conntrack` | 3 | 0xa4 | 0xc8 | a828c | 0xa8690/0xa86ec |
| `addrtype` | 1 | 8 | 0x28 | a828c | 0xa8754 |
| `tcp` | 0 | 0xc | 0x30 | a87a0 | 0xa8838 |
| `dscp` | 0 | 2 | 0x28 | a87a0 | 0xa88c4 |
| `limit` | 0 | 0x20 | 0x40 | a87a0 | 0xa8914 |
| `statistic` | 0 | 0x18 | 0x38 | a87a0 | 0xa8984/0xa89e8 |
| `tcpmss` | 0 | 6 | 0x28 | a87a0 | 0xa8a8c |
| `connbytes` | 0 | 0x18 | 0x38 | a87a0 | 0xa8ae4 |
| `length` | 0 | 6 | 0x28 | a87a0 | 0xa8b3c |
| `ingress_priority` | 0 | 4 | 0x28 | a87a0 | 0xa8b94 |
| `priority` | 0 | 4 | 0x28 | a87a0 | 0xa8be4 |
| `per_connection_classifier` | 0 | 0x10 | 0x30 | a87a0 | 0xa8c34 |
| `connrate` | 0 | 0xa | 0x30 | a87a0 | 0xa8c94 |
| `policy` | 0 | 0x134 | 0x138 | a87a0 | 0xa8cfc |
| `helper` | 0 | 0x24 | 0x48 | a87a0 | 0xa8d90 |
| `addrlist` | 0 | 0x20 | 0x40 | a87a0 | 0xa90c8（另一处 IPv6） |
| `mac` | 0 | 0xc | 0x30 | a87a0 | 0xa9684 |
| `tls` | 0 | 0x100 | 0x120 | a87a0 | 0xa96ec |
| `physdev` | 0 | 0x42 | 0x68 | a87a0 | 0xa9820 |
| `ulog` | 0 | 0x40 | 0x60 | a87a0 | 0xa98ec |
| `string` | 1 | 0xa0 | 0xc0 | a828c | 0xa999c |
| `connlimit` | 0 | 0x20 | 0x40 | a87a0 | 0xa9a28 |
| `hashlimit` | 3 | 0x138 | 0x158 | a828c | 0xa9adc |
| `devlist` | 0 | 0x24 | 0x48 | a87a0 | 0xa9bf0/0xa9c54/0xa9cb8/0xa9d1c |
| `iprange` | 0 | 0x14 | 0x30 | a87a0 | 0xa9e88 |
| `ttl` | 0 | 2 | 0x28 | a87a0 | 0xa9f38 |
| `ipv4options` | 0 | 2 | 0x28 | a87a0 | 0xa9fa4 |
| `icmp` | 0 | 4 | 0x28 | a87a0 | 0xaa038 |
| `realm` | 0 | 0xc | 0x30 | a87a0 | 0xaa0b4 |
| `psd` | 0 | 0xc | 0x30 | a87a0 | 0xaa1c8 |
| `layer7` | 0 | 动态 | 动态 | 专用路径 | 0xaa214（字面量池 0xaa2e8） |
| `hl` | 0 | 2 | 0x28 | a87a0 | 0xaeef0 |
| `ipv6header` | 0 | 3 | 0x28 | a87a0 | 0xaef5c |
| `icmp6` | 0 | 4 | 0x28 | a87a0 | 0xaf008 |

`layer7` 不在简单发射器路径上：`0xaa2f0` 起是独立的 regex/查找构造逻辑，运行时计算长度；7.26 官方 `xt_layer7.ko` 的 matchsize 为 8208（0x2010）。

### 2.5 ebtables 侧（次要但已核对）

ebtables 规则使用独立发射器 `FUN_0009f3a8(msg, name, size, rev)`（`0x9f3a8`）：先 `XT_ALIGN(size)+0x28`，再把 name 放在中间对象 +0（`strcpy`），rev@31、size@32，随后由 `0x9f3fc` 组 ebt 入口。已从调用点解析出：`ebt_devlist`(0x24=36)、`ip`(0x1c=28)、`ip6`(0x4c=76)、`802_3`(6)、`arp`(0x34=52)、`limit` rev0(0x20)/rev1(0x30)、`tls`(0x100)、`ulog`(0x40)；目标名（栈上构造后经 `0x9f3fc`）：`ULOG`、`redirect`、`arpreply`、`ebt_SETPRIO`、`SNIF`、`snat`、`dnat`、`mark`，以及 `standard`。这与 7.26 官方 ebtables 模块集完全对应（见 §3.3）。

---

## 3. 7.26 官方注册表（REA 解码）

解码方法：用 pyelftools 读 `.data/.data..read_mostly`，按 5.6.3 `struct xt_target/xt_match`（aarch64，0x80 字节/项）字段布局解析：`name[29]@0x10, revision@0x2d, target/match fn@0x30, checkentry@0x38, destroy@0x40, compat_from_user@0x48, compat_to_user@0x50, me@0x58, table@0x60, targetsize/matchsize@0x68, usersize@0x6c, compatsize@0x70, hooks@0x74, proto@0x78, family@0x7a`。所有值均可用 `.rela.*` 中的函数/`__this_module` 重定位交叉验证。

### 3.1 标准模块（与 net 请求相关的全部项）

| 模块 | 条目（name rev family size usersize compatsize proto hooks；节内偏移） |
|---|---|
| `xt_mark.ko` | `MARK rev2 f0 size8`（+0x000，fn=mark_tg）；**`MARK rev3 f0 size12`（+0x080，fn=mark_tg3）**；`mark rev1 f0 size12`（+0x100，fn=mark_mt）。全部 compatsize=0、无 compat 函数 |
| `xt_connmark.ko` | `CONNMARK rev1 f0 size16`（+0x000）；`CONNMARK rev2 f0 size16`（+0x080）；`connmark rev1 f0 size12`（+0x100） |
| `xt_DSCP.ko` | `DSCP rev0 f2 size2`（+0x000）；`DSCP rev0 f10 size2`（+0x080）；`TOS rev1 f2 size2`（+0x100）；`TOS rev1 f10 size2`（+0x180） |
| `xt_HL.ko` | `TTL rev0 f2 size3`（+0x000）；`HL rev0 f10 size3`（+0x080） |
| `xt_TCPMSS.ko` | `TCPMSS rev0 f2 size4`（+0x000）；`TCPMSS rev0 f10 size4`（+0x080）；proto=6 |
| `xt_multiport.ko` | `multiport rev1 f2 size48`（+0x000）；`multiport rev1 f10 size48`（+0x080） |
| `xt_conntrack.ko` | `conntrack rev3 f0 size164`（+0x100） |
| `xt_hashlimit.ko` | `hashlimit rev3 f2/f10 size312 usersize304`（+0x108/+0x288） |
| `xt_string.ko` | `string rev1 f0 size160 usersize152`（+0x000） |
| `xt_mac.ko` | `mac rev0 f0 size12 hooks0x7`（+0x000） |
| `xt_physdev.ko` | `physdev rev0 f0 size66`（+0x008） |
| `xt_policy.ko` | `policy rev0 f2/f10 size308`（+0x000/+0x080） |
| `xt_helper.ko` | `helper rev0 f0 size36`（+0x000） |
| `xt_statistic.ko` | `statistic rev0 f0 size24 usersize16`（+0x000） |
| `xt_addrtype.ko` | `addrtype rev1 f0 size8`（+0x080） |
| `xt_realm.ko` | `realm rev0 f0 size12 hooks0x1e`（+0x000） |
| `xt_connbytes.ko` | `connbytes rev0 f0 size24`（+0x000） |
| `xt_length.ko` | `length rev0 f2/f10 size6`（+0x000/+0x080） |
| `xt_dscp.ko` | `dscp rev0 f2/f10 size2`；`tos rev1 f2/f10 size3` |
| `xt_hl.ko` | `ttl rev0 f2 size2`；`hl rev0 f10 size2` |
| `xt_tcpudp.ko` | `tcp rev0 f2/f10 size12`；`udp rev0 size10`；`udplite rev0 size10` |
| `xt_CT.ko` | `NOTRACK rev0 f0 size0`（+0x000）；CT 目标 rev0/1/2 |
| `xt_nat.ko` | `SNAT/DNAT rev1 f0 size40`；`SNAT/DNAT rev0 f2 size20`；`SNAT/DNAT rev2 f0 size44` |
| `xt_NETMAP.ko` | `NETMAP rev0 f10 size40`；`NETMAP rev0 f2 size20` |
| `xt_REDIRECT.ko` | `REDIRECT rev0 f10 size40`；`REDIRECT rev0 f2 size20` |
| `xt_MASQUERADE.ko` | `MASQUERADE rev0 f10 size40`；`MASQUERADE rev0 f2 size20` |
| `ip6t_NPT.ko` | `SNPT rev0 f10 size36 usersize34 hooks0x12`（+0x000）；`DNPT rev0 f10 size36 usersize34 hooks0x9`（+0x080） |
| `ip6t_ipv6header.ko` | `ipv6header rev0 f10 size3` |
| `ip6_tables.ko` | `ERROR rev0 f10 size30`；`icmp6 rev0 f10 size4 proto58` |
| `ipt_REJECT/ip6t_REJECT` | `REJECT rev0 f2/f10 size4` |

### 3.2 厂商模块（7.26 官方，net 请求相关）

`xt_misc.ko`（`$R/work/rootfs/lib/modules/5.6.3/net/netfilter/xt_misc.ko`）：

| 节/偏移 | 名称 | 类型 | rev | family | size | 函数 |
|---|---|---|---|---|---|---|
| .data+0x010 | `ROUTE` | T | 0 | 2 | 8 | route_target |
| .data+0x090 | `FASTPATHCONN` | T | 0 | 2 | 1 | fastpathconn_target |
| .data+0x110 | `FASTPATHCONN6` | T | 0 | 10 | 1 | fastpathconn_target6 |
| .data+0x190 | `ipv4options` | M | 0 | 2 | 2 | ipv4options_match |
| .data+0x210 | `IPV4OPTSSTRIP` | T | 0 | 2 | 1 | ipv4optstrip_target |
| .data+0x290 | `PASSTHR` | T | 0 | 0 | **4** | passthrough_target |
| .data+0x310 | `per_connection_classifier` | M | 0 | 0 | 16 | pcc_match |
| .data+0x390 | `ingress_priority` | M | 0 | 0 | 4 | priority_ingress_match |
| .data+0x410 | `priority` | M | 0 | 0 | 4 | priority_match |
| .data+0x490/0x510/0x590 | `SETPRIO`/`SETPRIO`/`ebt_SETPRIO` | T | 0 | 2/10/7 | **8** | priority_target/priority_target6/priority_target |
| .data+0x610/0x690 | `ADDRLIST` | T | 0 | 2/10 | 24 | addrlist_target/addrlist6_target |
| .data+0x710/0x790 | `addrlist` | M | 0 | 2/10 | 32 | addrlist_match/addrlist6_match |
| .data..read_mostly+0x000 | `iprange` | M | 0 | 2 | 20 | iprange_match |
| .data..read_mostly+0x080 | `CLEARDF` | T | 0 | 2 | 1 | cleardf_target |
| .data..read_mostly+0x100 | `connrate` | M | 0 | 0 | **10** | connrate_match |
| .data..read_mostly+0x180 | `limit` | M | 0 | 0 | **32** | limit_match |
| .data..read_mostly+0x200 | `devlist` | M | 0 | 0 | **36** | devlist_match |
| .data..read_mostly+0x280 | `ebt_devlist` | M | 0 | 0 | **36** | ebt_devlist_match |
| .data..read_mostly+0x300 | `connlimit` | M | 0 | 0 | **32** | connlimit_match |

其它厂商模块：

| 模块 | 条目 |
|---|---|
| `misc/appmark.ko` | `appmark rev1 f0 size12`（`.data..read_mostly+0x008`，fn=appmark_mt） |
| `ipv4/netfilter/ipt_ulog.ko` | `ULOG rev0 f2 size64`；`ULOG rev0 f10 size64`；`ulog rev0 f2 size64`；`ulog rev0 f10 size64` |
| `bridge/ebt_ulog.ko` | `ULOG rev0 f7 size64`；`ulog rev0 f7 size64` |
| `ipv4/netfilter/ipt_snif.ko` | `SNIF rev0 f2 size16`；`SNIF rev0 f10 size16` |
| `bridge/ebt_snif.ko` | `SNIF rev0 f7 size16` |
| `ipv4/netfilter/ipt_TARPIT.ko` | `TARPIT rev0 f2 size0` |
| `ipv4/netfilter/ipt_SAME.ko` | `SAME rev0 f2 size184 hooks0x11` |
| `ipv4/netfilter/ipt_psd.ko` | `psd rev0 f2 size12` |
| `netfilter/xt_tls.ko` | `tls rev0 f0 size256` |
| `netfilter/xt_layer7.ko` | `layer7 rev0 f2 size8208` |

### 3.3 ebtables（7.26 官方，与 6.18 对照）

| 模块 | 条目 | 7.26 | 6.18 已构建模块（wp1） |
|---|---|---|---|
| `ebt_mark.ko` | `mark rev0 f7 targetsize16` | compatsize=8，compat_from=mark_tg_compat_from_user，compat_to=mark_tg_compat_to_user | 相同（size16/compatsize8/同名函数） |
| `ebt_mark_m.ko` | `mark_m rev0 f7 matchsize24` | compatsize=12，compat_from=mark_mt_compat_from_user，compat_to=mark_mt_compat_to_user | 相同（size24/compatsize12/同名函数） |
| `ebtables.ko` | `standard rev0 targetsize sizeof(int)` | — | 6.18 相同 |
| 其余 ebt_802_3/arp/arpreply/dnat/ip/ip6/limit/pkttype/redirect/snat/stp/vlan | 名称/rev/尺寸 | 见 §3 解码 | **逐项与 7.26 相同**（本次已解码 wp1 模块） |

桥侧缺口只有厂商 `ebt_snif.ko`、`ebt_ulog.ko`。

### 3.4 7.25.1 GPL 与 7.26 的差异（MARK 的 rev 升级）

`/home/free/ros-work/linux-5.6.3.patch` 已证实 7.25.1 的厂商改动（行号）：

- `L736183-736198`：`include/uapi/linux/netfilter/xt_connmark.h` 给 `xt_connmark_tginfo1/2` 增加 `__u8 passthrough;`（不升 revision）。
- `L736201-736215`：`xt_DSCP.h` 给 `xt_DSCP_info` 增加 `passthrough`，并新增 `XT_DSCP_FROM_PRIORITY=255`、`XT_DSCP_HIGH_3_BITS_FROM_PRIORITY=254`。
- `L736218-736226`：`xt_mark.h` 给 `xt_mark_tginfo2` 增加 `passthrough`（7.25.1 仍是 rev2）。
- `L736229-736237`：`xt_TCPMSS.h` 给 `xt_tcpmss_info` 增加 `passthrough`。
- `L736300-736330`：`ipt_TTL.h`/`ip6t_HL.h` 增加 `passthrough`；`netfilter_bridge/ebtables.h` 把各柔性数组对齐从 `__alignof__(struct ebt_replace)` 改为 `__alignof__(struct _xt_align)`（见 §5.5）。
- `L750164-750180`：`xt_connmark.c` 返回 `info->passthrough ? XT_CONTINUE : NF_ACCEPT`，并在 `connmark_tg` 中传播 `.passthrough`。
- `L750184-750230`：`xt_DSCP.c` 的 `dscp_tg/dscp_tg6` 增加 passthrough 返回，并增加“从 skb->priority 取 DSCP”的特殊值。
- `L750239-750270`：`xt_HL.c` 的 `ttl_tg/hl_tg6` 增加 passthrough。
- `L750272-750303`：`xt_mark.c` 的 `mark_tg` 增加 passthrough。
- `L750304-750360`：`xt_TCPMSS.c` 的 `tcpmss_tg4/tcpmss_tg6` 增加 passthrough；多端口/`xt_mac.c` 另有非 passthrough 的边界检查修正。

**7.26 相对 7.25.1 的关键变化**（由官方 .ko 字节级解码证明）：`xt_mark.ko` 把 rev2 恢复为 8 字节旧结构（fn=mark_tg，不读第 3 字节），新增 **rev3、targetsize=12、fn=mark_tg3**（读第 3 字节 passthrough）。其它 passthrough 目标不升 revision：CONNMARK rev1/16、DSCP rev0/2、TTL/HL rev0/3、TCPMSS rev0/4。

`mark_tg3` 伪代码（`$R/work/pseudocode/lib__modules__5.6.3__kernel__net__netfilter__xt_mark/functions/0x100340.c`）：

```c
puVar2 = par->targinfo;                       /* uint * */
skb->mark = (skb->mark & ~puVar2[1]) ^ *puVar2;
return (char)puVar2[2] == 0 ? NF_ACCEPT(1) : XT_CONTINUE(0xffffffff);
```

`connmark_tg`（rev1，`xt_connmark.ko .text+0x2c0`）把用户 16 字节 tginfo1 重排到内部 16 字节布局：`mode@12/passthrough@13` 被搬到内部 `mode@14/passthrough@15`；公共逻辑 `0x168` 读 `mode@14`、`shift_dir@12`、`shift_bits@13`、`passthrough@15`，并返回 `passthrough ? XT_CONTINUE : NF_ACCEPT`。

---

## 4. 6.18.60（#134）现状与缺口矩阵

### 4.1 vmlinux 内建注册（已证实，地址为 `$K/vmlinux.unstripped` 虚拟地址）

扫描 `.data..read_mostly` 得到（与 net 请求相关）：

- `mark_tg_reg @ 0xffffffc0825f21b0`：`[0] MARK rev2 fam2 size8 @+0x000`、`[1] MARK rev2 fam10 size8 @+0x080`；**无 rev3**。
- `mark_mt_reg @ 0xffffffc0825f2130`：`mark rev1 fam0 size12`。
- `connmark_tg_reg @ 0xffffffc0825f2330`：CONNMARK rev1/2/3（fam2 与 fam10）均 size16；`connmark_mt_reg @ 0xffffffc0825f22b0` 为 `connmark rev1 size12`。
- `tcpudp_mt_reg @ 0xffffffc0825f1d30`：tcp 12/udp 10/udplite 10/icmp 4/icmp6 4。
- `dscp_mt_reg @ 0xffffffc0825f32b0`：dscp rev0 size2（fam2/fam10）、tos rev1 size3。
- `hl_mt_reg @ 0xffffffc0825f38b8`：ttl rev0 size2（fam2）、hl rev0 size2（fam10）。
- `length_mt_reg @ 0xffffffc0825f39b8`：length rev0 size6。
- `multiport_mt_reg @ 0xffffffc0825f3ab8`：multiport rev1 size48。
- `conntrack_mt_reg @ 0xffffffc0825f3130`：rev3 size164。
- `hashlimit_mt_reg @ 0xffffffc0825f35b0`：rev3 size312 usersize304。
- `policy_mt_reg @ 0xffffffc0825f3bb8`：policy rev0 size308。
- `addrtype_mt_reg @ 0xffffffc0825f2f30`：addrtype rev1 size8（fam2/fam10）。
- `xt_ct_tg_reg @ 0xffffffc0825f2930`：NOTRACK rev0 size0（fam2/fam10）。
- `xt_nat_target_reg @ 0xffffffc0825f2630`：SNAT/DNAT rev1 size40；rev0 size20；rev2 size44。
- `masquerade_tg_reg @ 0xffffffc0825f2d30`：MASQUERADE rev0 fam10 size40、fam2 size20。
- `tcpmss_tg_reg @ 0xffffffc0825f2e30`：TCPMSS rev0 fam2/fam10 **size2**（官方 7.26 为 size4）。
- `ERROR`（fam2 `0xffffffc0825f56e0`、fam10 `0xffffffc0825f6098`，size30）；`REJECT`（`0xffffffc0825f5790` / `0xffffffc0825f6240`，size4）；`eui64`、`ipv6header`（`0xffffffc0825f61c0` size3）。

### 4.2 已编译模块（`$K/.../*.ko`）

`$K/net/netfilter/` 下与 xtables 相关的已编译模块只有 `xt_LOG.ko`、`xt_mac.ko`（其余为 `nft_*`/`nf_*`）；`$K/net/bridge/netfilter/` 下有标准 `ebt_*.ko` 全套。`xt_mac.ko` 注册 `mac rev0 fam2/fam10 size12 hooks0x7`，与 7.26 官方一致。厂商模块中本项目只构建了 `staging/wp3-modules/xt_misc.ko`，其余（appmark/ipt_ulog/ipt_snif/ipt_TARPIT/ipt_SAME/ipt_psd/xt_tls/xt_layer7/ebt_snif/ebt_ulog）尚未移植。

### 4.3 缺口矩阵（相对 net 请求）

状态定义：**OK**=已有且 rev/size 对齐检查可过；**SEM**=rev 存在、对齐检查可过但缺少官方语义；**MISS**=完全缺失/名称或 revision 不匹配；**ABI**=已有同名项但尺寸或布局与官方不符（对齐检查会失败）。

#### 目标

| 名称 | rev | net size | 7.26 官方大小 | 6.18.60 状态 | 备注 |
|---|---|---|---|---|---|
| `""`（标准） | 0 | 4 | — | OK | 内核特殊处理，0x28 |
| `ERROR` | 0 | 0x1e | 30 | OK | 内建 |
| `MARK` | **3** | 0xc | 12 | **MISS** | 只有 rev2/8 |
| `CONNMARK` | 1 | 0x10 | 16 | **SEM** | 忽略 passthrough（用户第 13 字节） |
| `TCPMSS` | 0 | 4 | 4 | **SEM** | 内核 size2，忽略 passthrough（用户第 2 字节） |
| `DSCP` | 0 | 2 | 2 | **MISS** | `CONFIG_NETFILTER_XT_TARGET_DSCP` 未开 |
| `TTL` | 0 | 3 | 3 | **MISS** | `CONFIG_NETFILTER_XT_TARGET_HL` 未开 |
| `HL` | 0 | 3 | 3 | **MISS** | 同上 |
| `NETMAP` | 0 | 0x28(IPv6)/0x14(IPv4) | 40/20 | **MISS** | config 未开 |
| `REDIRECT` | 0 | 0x28/0x14 | 40/20 | **MISS** | config 未开 |
| `SNPT`/`DNPT` | 0 | 0x24 | 36 | **MISS** | `CONFIG_IP6_NF_TARGET_NPT` 未开，且无 .ko |
| `ULOG` | 0 | 0x40 | 64 | **MISS** | 需厂商 ipt_ulog.ko（未移植） |
| `SNIF` | 0 | 0x10 | 16 | **MISS** | 需厂商 ipt_snif.ko |
| `TARPIT` | 0 | 0 | 0 | **MISS** | 需厂商 ipt_TARPIT.ko |
| `SAME` | 0 | 0xb8 | 184 | **MISS** | 需厂商 ipt_SAME.ko |
| `PASSTHR` | 0 | 4 | 4 | **MISS** | 现有 xt_misc 注册的是 `passthrough`/size1 |
| `SETPRIO` | 0 | 8 | 8 | **MISS** | 现有 xt_misc 注册的是 `priority` target/size4 |
| `ROUTE` | 0 | 8 | 8 | **MISS** | 现有 xt_misc 注册的是 `route`（小写） |
| `CLEARDF` | 0 | 1 | 1 | **MISS** | 现有 xt_misc 注册的是 `cleardf`（小写） |
| `IPV4OPTSSTRIP` | 0 | 1 | 1 | **MISS** | 现有 xt_misc 注册的是 `IPV4OPTSTRIP`（少一个 S） |
| `ADDRLIST` | 0 | 0x18 | 24 | OK | 现有 xt_misc size24 f2/f10 |
| `FASTPATHCONN`/`6` | 0 | 1 | 1 | OK | 现有 xt_misc |
| `REJECT` | 0 | 4 | 4 | OK | 内建 |
| `SNAT`/`DNAT` | 1 | 0x28 | 40 | OK | 内建 |
| `DNAT` | 0 | 0x14 | 20 | OK | 内建 |
| `MASQUERADE` | 0 | 0x28/0x14 | 40/20 | OK | 内建 |
| `NOTRACK` | 0 | 0 | 0 | OK | 内建（`CONFIG_XT_TARGET_CT=y` 无条件注册） |

#### 匹配

| 名称 | rev | net size | 7.26 官方大小 | 6.18.60 状态 | 备注 |
|---|---|---|---|---|---|
| `multiport` | 1 | 0x30 | 48 | OK | 内建 |
| `mark` | 1 | 0xc | 12 | OK | 内建 |
| `connmark` | 1 | 0xc | 12 | OK | 内建 |
| `conntrack` | 3 | 0xa4 | 164 | OK | 内建 |
| `addrtype` | 1 | 8 | 8 | OK | 内建 |
| `tos` | 1 | 3 | 3 | OK | 内建 |
| `tcp`/`udp`/`udplite` | 0 | 12/10/10 | 同 | OK | 内建 |
| `dscp` | 0 | 2 | 2 | OK | 内建 |
| `icmp`/`icmp6` | 0 | 4 | 4 | OK | 内建 |
| `length` | 0 | 6 | 6 | OK | 内建 |
| `ttl`/`hl` | 0 | 2 | 2 | OK | 内建 |
| `policy` | 0 | 0x134 | 308 | OK | 内建 |
| `hashlimit` | 3 | 0x138 | 312 | OK | 内建，usersize304 |
| `mac` | 0 | 0xc | 12 | OK | 模块 `xt_mac.ko`（需加载） |
| `ipv6header` | 0 | 3 | 3 | OK | 内建 |
| `addrlist` | 0 | 0x20 | 32 | OK | 现有 xt_misc |
| `ipv4options` | 0 | 2 | 2 | OK | 现有 xt_misc |
| `iprange` | 0 | 0x14 | 20 | OK | 现有 xt_misc size20（必须保持主线的 68 字节 iprange 关闭） |
| `ingress_priority`/`priority` | 0 | 4 | 4 | OK* | 现有 xt_misc 仅 fam2；官方为 fam0（IPv6 规则会 MISS） |
| `appmark` | 1 | 0xc | 12 | **MISS** | 未移植 appmark.ko |
| `limit` | 0 | 0x20 | 32 | **ABI** | 现有 xt_misc size24 |
| `connrate` | 0 | 0xa | 10 | **ABI** | 现有 xt_misc size24 |
| `devlist`/`ebt_devlist` | 0 | 0x24 | 36 | **ABI** | 现有 xt_misc size8 |
| `connlimit` | 0 | 0x20 | 32 | **ABI** | 现有 xt_misc size12；6.18 主线是 rev1/32，rev 不符 |
| `string` | 1 | 0xa0 | 160 | **MISS** | `CONFIG_NETFILTER_XT_MATCH_STRING` 未开 |
| `statistic` | 0 | 0x18 | 24 | **MISS** | config 未开 |
| `realm` | 0 | 0xc | 12 | **MISS** | config 未开 |
| `connbytes` | 0 | 0x18 | 24 | **MISS** | config 未开 |
| `helper` | 0 | 0x24 | 36 | **MISS** | config 未开 |
| `physdev` | 0 | 0x42 | 66 | **MISS** | config 未开 |
| `tcpmss` | 0 | 6 | 6 | **MISS** | `CONFIG_NETFILTER_XT_MATCH_TCPMSS` 未开（与 target 无关，6.18 无该 match 构建） |
| `tls` | 0 | 0x100 | 256 | **MISS** | 需厂商 xt_tls.ko |
| `ulog` | 0 | 0x40 | 64 | **MISS** | 需厂商 ipt_ulog.ko |
| `psd` | 0 | 0xc | 12 | **MISS** | 需厂商 ipt_psd.ko |
| `layer7` | 0 | 动态 | 8208 | **MISS** | 需厂商 xt_layer7.ko |

> 说明：`OK*` 的 family 差异只在 IPv6 表中触发；`xt_misc` 现有 `ingress_priority/priority` 都为 `NFPROTO_IPV4`，而官方为 `NFPROTO_UNSPEC`。

### 4.4 现有 `xt_misc` 移植与 7.26 官方 ABI 的逐项差异

`work/fwdfast_kmod/xt_misc/xt_misc.c`（wp3 已构建 `staging/wp3-modules/xt_misc.ko`）解码结果与官方对照：

| 名称（官方 7.26） | 官方 rev/fam/size | 现有移植 rev/fam/size | 结论 |
|---|---|---|---|
| `PASSTHR` | 0/0/4 | `passthrough` 0/f0/1 | 名称+尺寸不符 |
| `per_connection_classifier` | 0/0/16 | `pcc` 0/f0/16 | 名称不符 |
| `SETPRIO` | 0/2,10,7/8 | `priority` target 0/2,10,7/4 | 名称+尺寸不符 |
| `ROUTE` | 0/2/8 | `route` 0/2/8 | 名称大小写不符 |
| `CLEARDF` | 0/2/1 | `cleardf` 0/2/1 | 名称大小写不符 |
| `IPV4OPTSSTRIP` | 0/2/1 | `IPV4OPTSTRIP` 0/2/1 | 名称拼写不符 |
| `connrate` | 0/0/10 | 0/2/24 | family+尺寸不符 |
| `limit` | 0/0/32 | 0/2/24 | family+尺寸不符 |
| `devlist` | 0/0/36 | 0/2/8 | family+尺寸不符 |
| `ebt_devlist` | 0/0/36 | 0/7/8 | family+尺寸不符 |
| `connlimit` | 0/0/32 | 0/2/12 | family+尺寸不符 |
| `ingress_priority` | 0/0/4 | 0/2/4 | family 不符（IPv6 会缺失） |
| `priority`（match） | 0/0/4 | 0/2/4 | family 不符 |
| `ADDRLIST` | 0/2,10/24 | 0/2,10/24 | OK |
| `addrlist` | 0/2,10/32 | 0/2,10/32 | OK |
| `FASTPATHCONN`/`6` | 0/2,10/1 | 0/2,10/1 | OK |
| `ipv4options` | 0/2/2 | 0/2/2 | OK |
| `iprange` | 0/2/20 | 0/2/20 | OK |

补充：`$R/gpl/xt_misc/xt_misc.c`（7.25.1 官方 GPL 源码）使用的名称已经是 `ROUTE`、`PASSTHR`、`SETPRIO`、`IPV4OPTSSTRIP`、`per_connection_classifier`（见其 38/261/354/457/522 行），并调用 `struct xt_route_info.passthrough`、`struct xt_setprio_target_info.passthrough`；说明现有移植 **比 GPL 源码更旧/更简化**，应优先以 GPL 源码重构，再按 7.26 `.ko` 的尺寸/family 修正。GPL 源码引用的 `ipt_PASSTHR.h`、`addrlist.h`、`xt_misc.h` 等头文件在现有磁盘上不存在，其结构体需按 7.26 `.ko` 反汇编重建（例如 `limit` 布局已可从 `limit_match`/`limit_check` 推出：`{u64 count@0; u32 burst@8; u32 time@12; u32 mode@16; u32 invert@20; void *priv@24}`，size 32）。

### 4.5 厂商项与主线项的重复注册风险

- 官方 7.26 不提供主线 `xt_iprange.ko`/`xt_limit.ko`/`xt_connlimit.ko`，而由 `xt_misc` 提供同名 rev0 条目。
- 6.18.60 的 `.config` 已把这三项关闭（`# CONFIG_NETFILTER_XT_MATCH_IPRANGE/LIMIT/CONNLIMIT is not set`，见 `.config:1234/1237/1221`），恰好避免与厂商模块重复注册；**不要同时打开**，否则后加载者 `xt_register_match` 返回 `-EEXIST`，模块 init 失败。
- 主线 6.18 `connlimit` 为 **rev1**、size32；即便打开也不能满足 net 的 rev0 请求。

---

## 5. 32 位 ARM 用户态 × 64 位 ARM64 内核的 compat 深挖

### 5.1 `target_size` 到底是 0x2c 还是 0x30（已证实）

- 用户态 `FUN_000abb0c` 自己计算 `(size+7)&~7`，即 8 字节对齐；MARK 的 `size=0xc` → `0x10`；`+0x20` → **0x30=48**。反汇编见 `NET:0xabb0c`（`add r2,#7; bic #7; add #0x20; strh`）与 MARK 调用点 `0xb2534-0xb2544`（`mov r2,#12; mov r3,#3`）。
- ARM32 AAPCS/EABI 的 8 字节类型自然对齐为 8；MikroTik 用户态头文件里的 `struct _xt_align { __u8; __u16; __u32; __u64; }` 在 EABI 上 `__alignof__=8`，`XT_ALIGN(12)=16`。这与 net 自己的 `(x+7)&~7` 一致。
- 因此**不存在 0x2c（44）**；若有人按 i386 的 4 字节对齐推导，会得到 0x2c，但这不是本二进制。

### 5.2 内核侧 `xt_compat_target_offset/from_user`（已证实）

`$K/net/netfilter/x_tables.c:1150-1183`：

```c
int xt_compat_target_offset(const struct xt_target *target)
{
    u_int16_t csize = target->compatsize ? : target->targetsize;
    return XT_ALIGN(target->targetsize) - COMPAT_XT_ALIGN(csize);
}
```

#134 vmlinux 反汇编（`0xffffffc080781620`）：

```
ldr w1,[x0,#112]    ; compatsize
ldr w0,[x0,#104]    ; targetsize
csel w1,w1,w0,ne
add w0,w0,#7 ; and w0,w0,#0xfffffff8     ; XT_ALIGN -> 8
add w1,w1,#7 ; and w1,w1,#0xfffffff8     ; COMPAT_XT_ALIGN -> 8
sub w0,w0,w1
```

`COMPAT_XT_ALIGN(s) = __ALIGN_KERNEL(s, __alignof__(struct _compat_xt_align))`（`$K/include/linux/netfilter/x_tables.h:498-503`），其中 `_compat_xt_align` 的 `compat_u64` 在 arm64 上是 **u64（8 对齐）**：

- `$K/include/asm-generic/compat.h:65-70`：仅当 `CONFIG_COMPAT_FOR_U64_ALIGNMENT` 时才 `typedef u64 __attribute__((aligned(4))) compat_u64`；该符号只在 `arch/x86/Kconfig:3167` 定义，arm64 不存在，`$K/.config` 也没有。
- 5.6.3-mtk 树更直接：`arch/arm64/include/asm/compat.h:39` `typedef u64 compat_u64;`、`include/linux/netfilter/x_tables.h:500-507`。

所以对 MARK rev3：`XT_ALIGN(12)=16`，`COMPAT_XT_ALIGN(12)=16`，**offset=0**；`xt_compat_target_from_user()` 把用户 16 字节数据（12+4 padding）原样复制到内核 16 字节数据区，并把 12..15 清零。`xt_check_target()`（`$K/net/netfilter/x_tables.c:1019`）要求 `XT_ALIGN(targetsize=12)=16` 等于数据区 16 → 通过。

> 对照：若在 x86_64 内核上跑 i386 兼容层（`COMPAT_FOR_U64_ALIGNMENT=y`，`COMPAT_XT_ALIGN(12)=12`），offset=4，用户 0x2c→内核 0x30，也自洽。真正会出问题的是“ARM32 用户态 + 对 4 字节 compat 对齐的内核”，本项目不存在该组合。

### 5.3 `xt_check_match/xt_check_target` 的尺寸相等检查

- `$K/net/netfilter/x_tables.c:488`：`if (XT_ALIGN(par->match->matchsize) != size && matchsize != -1) return -EINVAL;`
- `$K/net/netfilter/x_tables.c:1019`：`if (XT_ALIGN(par->target->targetsize) != size) return -EINVAL;`

其中 `size` 是“用户入口数据区长度 = target/match_size - 0x20”（compat 转换后）。由于所有相关结构体 <8 字节的项都对齐到 8，6.18 的 DSCP(1)/TTL(2)/HL(2)/TCPMSS(2) 与 7.26 的 DSCP(2)/TTL(3)/HL(3)/TCPMSS(4) 都能通过相等检查；**真正卡住的是 revision 查找，而不是尺寸**。但若把厂商 limit/devlist/connlimit/connrate 的错误尺寸留在树里，则会因 `XT_ALIGN` 不等而硬失败（24 vs 32、8 vs 40、12 vs 32、24 vs 16）。

### 5.4 `IPT_SO_GET_ENTRIES` 的 32 位 compat 布局（已证实）

`$K/net/ipv4/netfilter/ip_tables.c`：

- `compat_get_entries()` 在 `1576` 起；`1589`：`if (*len != sizeof(struct compat_ipt_get_entries) + get.size) return -EINVAL;`
- `compat_copy_entry_to_user()` 在 `1216` 起；`1229`：`copy_to_user(ce, e, offsetof(struct compat_ipt_entry, counters))`，随后拷贝 16 字节 `counters[i]`；`1233/1234`：`*dstptr += sizeof(struct compat_ipt_entry)`，`*size -= sizeof(struct ipt_entry) - sizeof(struct compat_ipt_entry)`。

#134 vmlinux 反汇编证据：

- IPv4 `compat_get_entries` `0xffffffc08081b400`：
  - `0xffffffc08081b434: cmp w0,#0x27`（len ≥ sizeof）
  - `0xffffffc08081b440-448: mov x2,#0x28; copy_from_user`
  - `0xffffffc08081b458-460: add w0,size,#0x28; cmp len,w0; b.ne EINVAL`
  - `0xffffffc08081b510: add x19,x19,#0x28`（entrytable 偏移）
  - `0xffffffc08081b56c: mov x2,#0x60; copy_to_user`（直接拷贝到 counters 前）
  - `0xffffffc08081b57c-584: ce+0x60, counters 16 字节`
  - `0xffffffc08081b590: add x26,x28,#0x70`；`0xffffffc08081b59c: dst += 0x70`（步长）
- IPv6 `compat_get_entries` `0xffffffc0808ab860`：
  - `0xffffffc0808ab894: cmp w0,#0x27`；`0xffffffc0808ab8b8: add w0,#0x28`
  - `0xffffffc0808ab9cc: mov x2,#0x98; copy_to_user`
  - `0xffffffc0808ab9dc-9e0: ce+0x98, 16 字节`
  - `0xffffffc0808ab9f0/f9fc: 步长 0xa8`

内核结构体尺寸（在 6.18.60 uapi 上以 LP64 编译验证）：

```
struct ipt_ip  sizeof=0x54;  struct ip6t_ip6 sizeof=0x88;
struct compat_ipt_entry:  nfcache@0x54, target_offset@0x58,
                          next_offset@0x5a, comefrom@0x5c,
                          counters@0x60 (16B), elems@0x70, sizeof=0x70
struct compat_ip6t_entry: nfcache@0x88, target_offset@0x8c,
                          next_offset@0x8e, comefrom@0x90,
                          counters@0x98 (16B), elems@0xa8, sizeof=0xa8
struct compat_ipt_get_entries  / compat_ip6t_get_entries: FAM 偏移 0x28
```

net 的解析偏移与此**完全一致**（见 §6.1）。因此 32 位 `net` 在 arm64 上收到的 GET_ENTRIES 回复是布局正确的；不存在因 compat 对齐导致的 4 字节错位。

### 5.5 ebtables 的 compat/对齐

- 7.25.1 GPL 补丁 `L736330` 起把 `include/uapi/linux/netfilter_bridge/ebtables.h` 中 `ebt_entries.data`、`ebt_entry_match.data`、`ebt_entry_watcher.data`、`ebt_entry_target.data`、`ebt_entry.elems` 的对齐从 `__alignof__(struct ebt_replace)` 改为 `__alignof__(struct _xt_align)`。ARM32 EABI 下二者分别为 4（ebt_replace 只含 32 位指针）与 8，因此 **7.26 net 生成的 ebtables 入口是 8 字节对齐的**。
- 6.18.60 的 uapi 仍写 `__alignof__(struct ebt_replace)`（`$K/include/uapi/linux/netfilter_bridge/ebtables.h:90/132/145/158/193`），但在 arm64 内核上 `struct ebt_replace` 含 64 位指针，`__alignof__=8`；compat 侧使用 `COMPAT_XT_ALIGN`（同样 8）。因此 arm64 上一致。若换到 32 位内核或 x86 compat 需要另行核对（非本板场景）。
- `ebt_mark.ko`/`ebt_mark_m.ko` 的 `compatsize`（8/12）与 `compat_from_user/to_user` 在 7.26 和 6.18 完全相同；这两个结构体含 `unsigned long mark`，32/64 位宽度不同，必须走 compat 转换，现有实现已正确。

### 5.6 厂商结构体内的内核指针与 `usersize`（重要补充）

7.26 官方厂商模块的注册项普遍把 `usersize`/`compatsize` 留为 0。对含“内核内部指针”的厂商结构体，这会带来两个兼容性注意点（与 MARK rev3 无关，但移植厂商模块时必须遵守官方行为）：

- `xt_data_to_user()`（`$K/net/netfilter/x_tables.c:292-303`）在 `usersize==0` 时把 `usersize` 回退为 `size`，即 **按用户请求/结构体全长复制**。因此 GET_ENTRIES 会把内核结构体里的指针槽原样复制回用户态（官方 7.26 即如此）。32 位 net 看到的这些字节是 64 位内核指针，不应被用户态解释为有效句柄。
- `xt_compat_match_from_user()`/`xt_compat_target_from_user()` 会把 32 位用户数据 **原样 memcpy** 到 64 位内核结构体；若结构体在指针位置同时承载用户 ID（如 `addrlist` 的 `src_list/dst_list`、`connlimit` 的 `data`、`limit` 的 `priv`、`devlist` 的设备指针），`checkentry` 必须先读取用户 ID、再覆盖写入内核指针，绝不能直接信任/解引用原字节。现有 `work/fwdfast_kmod/xt_misc` 的 addrlist 已按此模式实现；`limit/connlimit/devlist` 重写时也必须如此。
- 官方 7.26 的 `addrlist`(32)/`ADDRLIST`(24)/`connlimit`(32)/`limit`(32)/`devlist`(36) 均有此类指针槽；`PASSTHR/ROUTE/SETPRIO/CLEARDF/FASTPATHCONN/iprange/ipv4options` 等为纯值结构体，无此问题。

### 5.7 本节结论

在 **EN7581（arm64）+ RouterOS 7.26 armhf 用户态** 组合下：

1. MARK rev3 的 `target_size` 是 **0x30**；内核 `targetsize=12` 的 `XT_ALIGN` 也是 16，`xt_compat_target_offset=0`；
2. 无需 `compatsize`/`compat_from_user`（结构体无指针，12 字节字段在两种 ABI 下同布局）；
3. 只要 6.18 树补上 `MARK rev3 targetsize=12` 的注册，SET_REPLACE 的尺寸/revision 门槛即可通过；
4. GET_ENTRIES 的 compat 回复与 net 解析逐字节同构，**mangle stats 的异常不能归因于 compat 对齐**。

---

## 6. `/ip firewall mangle print stats` 的 BYTES 高 32 位垃圾分析

### 6.1 net 的解析代码（已证实）

- IPv4：`FUN_000abc88`（`0xabc88`）
  - 先 `FUN_000a8ef0`（`0xa8ef0`）用 `getsockopt(fd,0,0x40 /*IPT_SO_GET_INFO*/,buf,0x54)` 取表信息；`info.size` 在对象 `+0x50`、`info.num_entries` 在 `+0x4c`（反汇编 `0xabcc0: ldr r6,[sp,#0x64]`；`0xabd70: ldr r1,[sp,#0x60]`，对象基址 `sp+0x14`）。
  - `malloc(size+0x28)`；`strncpy(buf,name,0x20)`；`*(u32*)(buf+0x20)=size`；`getsockopt(fd,0,0x41 /*IPT_SO_GET_ENTRIES*/,buf,&len=size+0x28)`。
  - 成功后 `FUN_000a8060(obj,num_entries)`：`obj+4 = malloc(num_entries<<4)`（**普通 malloc，不清零**），`obj+8 = num_entries`。
  - 解析循环（`0xabd84-0xabda8`）：`entry = buf + off + 0x28`；从 `entry+0x60` 拷贝 16 字节；`off += *(u16*)(entry+0x5a)`。
- IPv6：`FUN_000abdc8`（`0xabdc8`）同构；`entry = buf+off+0x28`，计数器在 `entry+0x98`，`next_offset` 在 `entry+0x8e`（`0xabeb0-0xabee4`）。
- 计数器 16 字节按 4 个 u32 原样搬运：`[pcnt_lo, pcnt_hi, bcnt_lo, bcnt_hi]`（小端）。

### 6.2 内核回复布局一致（已证实）

见 §5.4：v4 的 counters@0x60、头 0x28、步长 0x70；v6 的 counters@0x98、头 0x28、步长 0xa8。net 的偏移与之逐项相同。**故 GET_ENTRIES 回复本身不会把高 32 位写成垃圾。**

### 6.3 板上原生 64 位视图（引用现有证据）

`staging/wp12/board5_diag/tools/ro_nl_dump.c` 是静态 aarch64 工具（原生 64 位），只读调用 `getsockopt(IPT_SO_GET_INFO/GET_ENTRIES)`。其输出（`03_netlink/*_raw_channel.txt`）显示：

- `IPT table=mangle valid_hooks=0x1f num_entries=6 size=936`，**始终 6 条，全部是标准 target（name 为空，size=40），最后一条为 ERROR/size64**；RouterOS 添加 4 条 mangle 规则后仍是这 6 条 —— **说明 SET_REPLACE 没有把 RouterOS 规则装进内核**。
- 计数器为正常小值并随流量增长，例如 baseline：`idx0 pkts=37560 bytes=3567200`、`idx1 pkts=37216 bytes=3542934`、`idx3/4 pkts=13200 bytes=32484764`；traffic 时 `idx0 pkts=40563 bytes=3845605`。没有任何 ~1.1e19 的值。
- 官方 7.26 用户态添加的规则（`04_traffic/02_mangle_before.txt` 等）显示 prerouting `11 140 397 619 948 773 832`（十六进制 `0x9a9aa49c69a761c8`）、input `3 908 420 239 359`（`0x38dffffffff`），高 32 位恒为 `0x9a9aa49c` / `0x38d`，低 32 位随流量增加。

### 6.4 结论与推断

**已证实**：

1. 板上内核的 mangle 表里没有 RouterOS 的 4 条规则（SET_REPLACE 失败，根因 MARK rev3 缺失）；
2. 同一内核、同一 netns 的原生 64 位 dump 能读出正常的 64 位计数器；
3. 32 位 compat GET_ENTRIES 的回复布局与 net 期望一致，内核不会产生“高 32 位垃圾”。

**推断（需板上 A/B 进一步确认，不作为定论）**：

- net 显示的 mangle 计数器并非其配置规则的计数器：它把内核 6 条 policy 条目的统计按某种索引/链映射到自己的规则上；由于规则根本不存在，映射结果无意义。
- 观测到的数值形态（低 32 位随流量递增、高 32 位恒定；input 低字为 `0xffffffff`）更像 **net/CLI 侧把两个 32 位计数器拼接成一个 64 位字段**，或读取了 `FUN_000a8060` 中未清零的 malloc 槽位，而不是内核 64 位计数器本身。具体序列化函数（rule 对象 vtable+0x11c 被调用的那个方法）本次未完全定位，属于遗留问题。
- 因此 **不能用 `/ip firewall mangle print stats` 作为 MARK 是否生效的判据**；应使用内核侧 qdisc/class/filter 计数、或加临时 trace（board5 报告已给出相同建议）。

---

## 7. 对 6.18.60 的修改建议（按优先级）

> 本节是审计建议，不构成本次只读任务的代码修改；所有建议均以 7.26 官方二进制行为为准（R-01）。

### 7.1 P0：补 `MARK rev3`（解决 Queue Tree 阻断）

在 `$K/net/netfilter/xt_mark.c` 中：

```c
struct xt_mark_tginfo3 { __u32 mark, mask; __u8 passthrough; };  /* 12B */

static unsigned int mark_tg3(struct sk_buff *skb, const struct xt_action_param *par)
{
    const struct xt_mark_tginfo3 *info = par->targinfo;
    skb->mark = (skb->mark & ~info->mask) ^ info->mark;
    return info->passthrough ? XT_CONTINUE : NF_ACCEPT;
}
/* 在 mark_tg_reg[] 中为 NFPROTO_IPV4 / NFPROTO_IPV6 各加一项：
   .name="MARK", .revision=3, .target=mark_tg3,
   .targetsize=sizeof(struct xt_mark_tginfo3), */
```

验收：
- `xt_request_find_target(NFPROTO_IPV4/IPV6,"MARK",3)` 成功；
- `xt_check_target()` 的 `XT_ALIGN(12)=16` 与用户数据区 16 相等；
- 板上 `ro_nl_dump` 能看到 RouterOS 的 mangle 规则（不再是 6 条 policy 骨架）；
- `mark-packet` 后接 `packet-mark=X action=accept` 的 A/B 计数增长。

### 7.2 P0：补齐 passthrough 语义（与官方 7.25.1/7.26 一致）

| 目标 | 修改点 | 官方语义 |
|---|---|---|
| `CONNMARK rev1` | `xt_connmark.c` 的 `connmark_tg`（`$K/.../xt_connmark.c:94-106`）把用户数据第 13 字节作为 passthrough；`connmark_tg_shift` 末尾返回 `passthrough ? XT_CONTINUE : NF_ACCEPT`（官方 7.26 是把 tginfo1 搬到内部 offset15） | 0 → NF_ACCEPT |
| `TCPMSS rev0` | `xt_TCPMSS.c:214/246` 两处 `return XT_CONTINUE`；读取 `xt_tcpmss_info.passthrough`（用户第 2 字节） | 0 → NF_ACCEPT |
| `DSCP rev0` | 打开 `CONFIG_NETFILTER_XT_TARGET_DSCP`；`xt_DSCP.c:43/59`；`xt_DSCP_info` 增加 `passthrough`（size 2），并补官方 `XT_DSCP_FROM_PRIORITY/HIGH_3_BITS` 行为 | 0 → NF_ACCEPT |
| `TTL/HL rev0` | 打开 `CONFIG_NETFILTER_XT_TARGET_HL`；`xt_HL.c:62/98`；`ipt_TTL_info`/`ip6t_HL_info` 增加 `passthrough`（size 3） | 0 → NF_ACCEPT |

建议同时把 `targetsize` 更新为官方值（DSCP 2、TTL/HL 3、TCPMSS 4），保持与 7.26 .ko 完全一致；因都 <8，更新前后对齐检查均通过。

### 7.3 P1：打开/构建缺失的标准匹配与目标

按 `.config` 现状，以下符号为 `# ... is not set`，需改为 `=y` 或 `=m` 并确保装入 compat 镜像：

- 匹配：`NETFILTER_XT_MATCH_STRING`、`NETFILTER_XT_MATCH_STATISTIC`、`NETFILTER_XT_MATCH_REALM`、`NETFILTER_XT_MATCH_CONNBYTES`、`NETFILTER_XT_MATCH_HELPER`、`NETFILTER_XT_MATCH_PHYSDEV`、`NETFILTER_XT_MATCH_TCPMSS`；
- 目标：`NETFILTER_XT_TARGET_DSCP`、`NETFILTER_XT_TARGET_HL`、`NETFILTER_XT_TARGET_NETMAP`、`NETFILTER_XT_TARGET_REDIRECT`、`IP6_NF_TARGET_NPT`；
- `xt_mac.ko` 已构建为模块，需在 initrd 中预先 insmod（或保证 `request_module` 可用）。

保持 `NETFILTER_XT_MATCH_IPRANGE/LIMIT/CONNLIMIT` 关闭（厂商 xt_misc 提供 rev0；主线 connlimit 是 rev1/32，不能替代）。

### 7.4 P1：重做 `xt_misc` 移植（以 GPL 源码 + 7.26 .ko 为准）

建议：
1. 以 `$R/gpl/xt_misc/xt_misc.c`（7.25.1 官方 GPL）为基线，恢复 `ROUTE`/`PASSTHR`/`SETPRIO`/`IPV4OPTSSTRIP`/`per_connection_classifier` 等正确名称；
2. 按 §3.2 的官方 `size/family` 重建缺失头文件中的结构体：
   - `xt_route_info { u32 dst; u8 passthrough; }`（8）
   - `xt_setprio_target_info { u32 prio; u8 passthrough; }`（8）
   - `ipt_passthr_info`（4，target 不读数据，直接返回 XT_CONTINUE）
   - `xt_connrate_info { u32 from; u32 to; u8 direction; u8 invert; }`（10）
   - `xt_limit_info { u64 count; u32 burst; u32 time; u32 mode; u32 invert; void *priv; }`（32）
   - `xt_devlist_info`（36，含 in/out 设备名与 flags）
   - `xt_connlimit_info`=主线布局（mask[16], limit@16, flags@20, data@24；32）
   - `xt_priority_info { u16 prio; u8 invert; }`（4，family 改为 UNSPEC）
3. 注册 family 按官方：`SETPRIO` f2/f10/ebt f7、`ADDRLIST/addrlist` f2/f10、**其余厂商 match/target 用 family 0（UNSPEC）**；
4. 确保 `xt_misc.ko` 在 initrd 中被 insmod（当前 cmdline 已包含）。

### 7.5 P2：移植缺失的厂商模块

按 7.26 官方 .ko 的 REA 伪代码目录移植并加入 initrd：
`appmark.ko`、`ipt_ulog.ko`、`ipt_snif.ko`、`ipt_TARPIT.ko`、`ipt_SAME.ko`、`ipt_psd.ko`、`xt_tls.ko`、`xt_layer7.ko`、`ebt_snif.ko`、`ebt_ulog.ko`。
其中 `ipt_ulog`/`ebt_ulog` 同时提供 `ULOG` target 与小写 `ulog` match（7.26 用户态两者都用）。

### 7.6 验收方法（建议下一波执行）

1. ax3lab：重新构建 vmlinux/模块后，用本报告的 vmlinux 扫描脚本确认 `MARK rev3 size12`、`DSCP rev0 size2`、`TTL/HL rev0 size3`、`TCPMSS rev0 size4` 与厂商条目均存在；
2. 板上（由有权限的子代理执行）：添加 `mark-packet` 规则后检查 `/proc/net/ip_tables_names` 与 `ro_nl_dump` 是否出现 MARK rev3 规则；用 `packet-mark=X action=accept` A/B 验证 skb->mark；
3. 用原生 64 位 `ro_nl_dump` 与 32 位 net 的 stats 对同一规则做对照，以最终定位 §6 的显示异常。

---

## 8. 局限性与未决问题

1. 本次未访问板卡；板上事实均来自 `staging/wp12/board5_diag` 既有产物。板上内核确为 #134 的依据是既有 `uname`/dmesg 与 `$K/vmlinux` 数据块比对（WP12C-A1 报告）。
2. `FUN_000abc88/FUN_000abdc8` 只证明了 net 的“取回并装箱”路径；其后的 rule 对象虚方法（vtable+0x11c）如何把 `struct xt_counters` 序列化到 CLI 未完全定位，§6.4 的“32 位拼接/未初始化槽位”为推断。
3. `xt_layer7` 的运行时尺寸计算路径未逐条展开；官方注册值为 8208。
4. 厂商头文件（`ipt_PASSTHR.h`、`addrlist.h`、`xt_misc.h` 等）不在现有磁盘的 GPL 树/补丁中，结构体布局需以 7.26 `.ko` 反汇编为准；本报告给出了已能从函数反推的字段。
5. 7.26 官方 `xt_misc.ko` 的 `ebt_devlist` 为 family 0/size36，但 7.25.1 源码中该条目的 family 语义可能与 bridge 调用路径有关，移植时需按 7.26 字节验证。

---

## 附录 A：关键地址/行号索引

| 项目 | 地址/路径 |
|---|---|
| net `FUN_000abb0c` / `abb6c` | `0xabb0c` / `0xabb6c` |
| net `FUN_000b250c`（mangle action） | `0xb250c`；case 0x1e/0x24 MARK rev3 |
| net `FUN_000aca78`（标准 target） | `0xaca78` |
| net 匹配发射器 | `0xa828c`（带 rev）/ `0xa87a0`（rev0） |
| net ebt 发射器 | `0x9f3a8` |
| net GET_INFO | `0xa8ef0`（optlen 0x54，cmd 0x40） |
| net GET_ENTRIES 解析 v4/v6 | `0xabc88` / `0xabdc8`（循环 `0xabd84-0xabda8` / `0xabeb0-0xabee4`） |
| net 向量分配 | `0xa8060`（`num_entries<<4`，不清零） |
| 7.26 `xt_mark.ko` 条目 | `.data..read_mostly +0x000 rev2/8, +0x080 rev3/12, +0x100 mark rev1/12`；`mark_tg3` `.text+0x20` |
| 7.26 `mark_tg3` 伪代码 | `work/pseudocode/lib__modules__5.6.3__kernel__net__netfilter__xt_mark/functions/0x100340.c` |
| 7.26 `xt_connmark.ko` | rev1/16@0x000，rev2/16@0x080，match rev1/12@0x100；`connmark_tg` `.text+0x2c0`，公共逻辑 `.text+0x168` |
| 6.18 `mark_tg_reg` | `0xffffffc0825f21b0`（rev2/8 fam2 @+0，fam10 @+0x80）；`mark_mt_reg` `0xffffffc0825f2130` |
| 6.18 `xt_compat_target_offset` | `0xffffffc080781620`（`and #0xfffffff8`） |
| 6.18 compat GET_ENTRIES v4/v6 | `0xffffffc08081b400` / `0xffffffc0808ab860` |
| 6.18 config 关键行 | `.config:1189 DSCP target 关、1190 HL target 关、1197 NETMAP 关、1203 REDIRECT 关、1219 CONNBYTES 关、1221 CONNLIMIT 关、1231 HELPER 关、1234 IPRANGE 关、1237 LIMIT 关、1245 PHYSDEV 关、1249 REALM 关、1254 STATISTIC 关、1255 STRING 关、1256 TCPMSS match 关、1332 IP6 NPT 关` |
| GPL 7.25.1 补丁 | `/home/free/ros-work/linux-5.6.3.patch`：L736183-736330（uapi）、L750164-750360（实现） |
| 7.25.1 厂商树 | `/home/free/ros-work/linux-5.6.3-mtk/net/netfilter/{xt_mark,xt_connmark,xt_DSCP,xt_HL,xt_TCPMSS}.c` |
| 项目 xt_misc 源码 | `$R/gpl/xt_misc/xt_misc.c`（官方 7.25.1）；`$R/work/fwdfast_kmod/xt_misc/xt_misc.c`（现有移植） |
| 已构建厂商模块 | `$R/work/fwdfast_kmod/realdevice_merge/staging/wp3-modules/xt_misc.ko` |
| 板上证据 | `$R/work/fwdfast_kmod/realdevice_merge/staging/wp12/board5_diag/{03_netlink,04_traffic}/` |

## 附录 B：复现命令（只读）

```bash
R=/home/free/xg-040g-md/fwdfast_rea
K=$R/ros-kernel/linux-6.18.60-realdev

# 1) net 反汇编与字符串
objdump -d $R/work/rootfs/nova/bin/net > /tmp/net.dis

# 2) 7.26 模块注册解码（本报告脚本）
python3 /tmp/netdis/decode_regs.py \
  $R/work/rootfs/lib/modules/5.6.3/kernel/net/netfilter/*.ko

# 3) 6.18 vmlinux 注册扫描（本报告脚本）
python3 /tmp/netdis/vmlinux_scan.py

# 4) 结构体尺寸（LP64，与 aarch64 同布局）
gcc -I$K/include/uapi -I$K/arch/x86/include/uapi \
    -I$K/include/generated/uapi -I$K/include -o /tmp/sz /tmp/sz.c && /tmp/sz

# 5) compat 关键函数反汇编
objdump -d --start-address=0xffffffc080781620 --stop-address=0xffffffc080781690 $K/vmlinux
objdump -d --start-address=0xffffffc08081b400 --stop-address=0xffffffc08081b620 $K/vmlinux
objdump -d --start-address=0xffffffc0808ab860 --stop-address=0xffffffc0808aba80 $K/vmlinux
```

---

（报告完。本文件为只读审计结论，未对任何源码/内核配置/板上状态做出修改。）
