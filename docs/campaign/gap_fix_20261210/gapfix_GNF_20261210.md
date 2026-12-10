# GAP-FIX W-NF 报告 — netfilter 家族缺口 G06–G09 / G11–G15（2026-12-10）

- 波次：W-NF（批次 2，G06–G09 / G11–G15）
- 项目：XG-040G-MD（Airoha EN7581），官方 RouterOS 7.26beta7 用户态 + 我方内核 6.18.60 #149
- 证据基线：`userspace_contract_gap_audit_20261210.md`（sha256 `aab07f09e6a61f1914cdbfc96bc4a4aa32eed61a8ccf47e72f698cd2ac951d96`）、`gap_fix_campaign_20261210.md`
- 工作目录（服务器）：`work/fwdfast_kmod/realdevice_merge/staging/wp12/pon_campaign/gap_fix_20261210_work/GNF/`
- 约束：全程服务器端 REA（rea 6.10.1 + Ghidra 12.2）；无上板、无 QEMU 以外运行、无 git commit/push；QEMU 使用自有 socket/端口并已清理；R-07/R-10 证据纪律；R-02 只恢复缺口所需。

---

## 0. 结论摘要

| 类别 | 缺口 | 结果 |
|---|---|---|
| mainline 配置项 | G06 xt_REDIRECT、G07 xt_NETMAP、G12 xt_connbytes、G13 xt_statistic、G14 xt_string | 6.18.60 树内源码/Kconfig 均在；给出精确 CONFIG 增量（§2） |
| mainline 配置项 | G15 conntrack helper 6/7（ftp/irc/sip/tftp/pptp/h323 + NAT 对应） | 全部 mainline 可用；给出精确 CONFIG 增量（§2）；rtsp 例外见下 |
| vendor 恢复（本波完成） | G08 ipt_SAME、G09 ipt_TARPIT、G11 xt_tls | 官方 .ko 定位+哈希确认 → REA 全文/指令级恢复 → 源码 → k149 构建（0 未定义符号）→ QEMU 冒烟 PASS（22/22 检查项） |
| vendor 恢复（诚实 PARTIAL） | G15 nf_conntrack_rtsp + nf_nat_rtsp | 6.18 无 mainline；官方模块为经典 POM v0.7；net 明确注册 rtsp 服务（端口 554）。核心解析器不在 Ghidra 函数索引内且体量大（约 5KB 代码 + 期望/NAT 改写），本波只完成 REA 证据归档与接口/注册契约恢复，解析器移植列为后续波次（§5.1） |

**G11 重要反转**：审计报告“net 侧未检索到 tls 字面”属于 Ghidra 字符串定义覆盖不足导致的漏检。本波 REA 证明 net 确实使用 `tls` match：字符串池 `tls\0`@`0x18dee4`、match 构造函数 `FUN_000a96c0`@`0xa96c0`（match 名 "tls"、尺寸 0x100、data[0]=invert、data[1..255]=glob）、模块加载路径 `net/netfilter/xt_tls.ko`@`0x18797a`。**xt_tls 不是死代码，必须恢复。**

### 0.1 ① 逐缺口分类表

| ID | 缺口 | 6.18.60 树内可用性（证据） | 分类 | 本波处置 |
|---|---|---|---|---|
| G06 | xt_REDIRECT（nat action=redirect） | `net/netfilter/xt_REDIRECT.c` 在树；`config NETFILTER_XT_TARGET_REDIRECT`（net/netfilter/Kconfig:1060）；官方 .ko `b66fd568…`；net 路径 `kernel/net/netfilter/xt_REDIRECT.ko` | **mainline 配置项** | config 增量 §2.1 |
| G07 | xt_NETMAP（action=netmap） | `net/netfilter/xt_NETMAP.c`；Kconfig:1002；官方 .ko `bd0c7132…`；net 路径 `kernel/net/netfilter/xt_NETMAP.ko` | **mainline 配置项** | config 增量 §2.1 |
| G08 | ipt_SAME（action=same） | 6.18 树无 `ipt_SAME.c`/Kconfig；官方 .ko `4aa9bbce…`；net 字符串 `SAME`@`0x18ef6b`（xref `0xb64b0/0xb6794`）、路径指针表 | **vendor 恢复** | 已恢复+构建+QEMU PASS（§3.1） |
| G09 | xt_tarpit（action=tarpit） | 6.18 树无 tarpit；官方 .ko `e56f5a65…`；net 字符串 `TARPIT`@`0x18e8f3`（xref `0xad228`）、路径 `net/ipv4/netfilter/ipt_TARPIT.ko` | **vendor 恢复** | 已恢复+构建+QEMU PASS（§3.2） |
| G11 | xt_tls（tls-host） | 6.18 树无 xt_tls；官方 .ko `12387cff…`；net 使用证据见 §4（`0x18dee4`/`0xa96c0`/`0x18797a`） | **vendor 恢复（非死代码）** | 已恢复+构建+QEMU PASS（§3.3） |
| G12 | xt_connbytes（connection-bytes） | `net/netfilter/xt_connbytes.c`；Kconfig:1235；官方 .ko `030b4571…`；net match "connbytes" | **mainline 配置项** | config 增量 §2.1 |
| G13 | xt_statistic（random） | `net/netfilter/xt_statistic.c`；Kconfig:1623；官方 .ko `7fffc25a…`；net path `kernel/net/netfilter/xt_statistic.ko` | **mainline 配置项** | config 增量 §2.1 |
| G14 | xt_string（content） | `net/netfilter/xt_string.c`；Kconfig:1632；官方 .ko `9bf64eba…`；net path `kernel/net/netfilter/xt_string.ko` | **mainline 配置项** | config 增量 §2.1（含 textsearch select） |
| G15 | conntrack helpers（ftp/sip/h323/rtsp/irc/pptp/tftp） | ftp/irc/sip/tftp/pptp/h323 源码+CONFIG 均在树；**rtsp 不在树**（无 `nf_conntrack_rtsp.c`/`nf_nat_rtsp.c`，Kconfig 无 RTSP） | **6/7 mainline 配置项 + rtsp vendor 恢复** | 6/7 → config 增量；rtsp → PARTIAL/后续 W-NF2（§5.1） |

---

## 1. 方法与合规

1. **REA-first**：所有二进制结论先经服务器端 REA（复用 `work/module/` 既有官方 5.6.3 .ko 反编译语料；新增 net 定向搜索/xref/read-bytes/instructions）。裸 `readelf`/`file`/字节串扫描仅作打包级或 REA 之后的 cross-check，文中已标注。
2. **官方行为为准**：每个恢复模块的 name/revision/matchsize/targetsize/hooks/table/family 与线缆行为均从官方 .ko 的注册结构与函数恢复；与 6.18 API 的强制偏差逐条记录（§4）。
3. **5.6.3 官方结构证据**：使用 GPL 侧 `/home/free/ros-work/linux-5.6.3`（官方 5.6.3 内核源）核对 `struct xt_match/xt_target/nf_conn` 布局与 Kconfig；这是官方模块的编译期结构权威。
4. **无板、无提交**：QEMU 冒烟使用自有实例（console socket `/tmp/gnf-wgnf-console.sock`、端口 21922/21984/21980/21983/21981），未触碰 AX3 QEMU（pid 162848）与其他波次实例；冒烟后已 stop 并清理 socket。
5. **构建卫生**：单模块构建前后 `build149/Module.symvers` 备份/恢复，sha256 `b2d2f7c81da1dc42e8ec57c07081a56504f136dcf1211a874a24f853e3b2754b`，0-diff（`logs/symvers_before.txt` / `logs/symvers_after.txt`）。

---

## 2. ② W-INTEG 配置增量（精确清单）

### 2.1 用户可见 CONFIG（全部 =m；当前均 not set）

| CONFIG | 依赖/说明 | 当前值 |
|---|---|---|
| `NETFILTER_XT_TARGET_REDIRECT` | depends NF_NAT(=y)；select NF_NAT_REDIRECT(=y 已具备) | not set |
| `NETFILTER_XT_TARGET_NETMAP` | depends NF_NAT(=y) | not set |
| `NETFILTER_XT_MATCH_CONNBYTES` | depends NF_CONNTRACK(=y)、NETFILTER_ADVANCED(=y) | not set |
| `NETFILTER_XT_MATCH_STATISTIC` | depends NETFILTER_ADVANCED(=y) | not set |
| `NETFILTER_XT_MATCH_STRING` | depends NETFILTER_ADVANCED(=y)；select TEXTSEARCH/KMP/BM/FSM | not set |
| `NF_CONNTRACK_FTP` | — | not set |
| `NF_CONNTRACK_IRC` | — | not set |
| `NF_CONNTRACK_SIP` | — | not set |
| `NF_CONNTRACK_TFTP` | depends NETFILTER_ADVANCED(=y) | not set |
| `NF_CONNTRACK_PPTP` | depends NETFILTER_ADVANCED(=y)；select NF_CT_PROTO_GRE | not set |
| `NF_CONNTRACK_H323` | depends NETFILTER_ADVANCED(=y) | not set |

### 2.2 Kconfig 自动随之产生的隐含符号（W-INTEG 不必手写，但必须确认最终 .config 与模块产物）

| 隐含 CONFIG | 来源 | 产物 |
|---|---|---|
| `NF_NAT_FTP=m` / `NF_NAT_IRC=m` / `NF_NAT_SIP=m` / `NF_NAT_TFTP=m` | 非可见 `default NF_NAT && NF_CONNTRACK_x` | `net/netfilter/nf_nat_{ftp,irc,sip,tftp}.ko` |
| `NF_NAT_PPTP=m` | `net/ipv4/netfilter/Kconfig` 非可见 default | `net/ipv4/netfilter/nf_nat_pptp.ko` |
| `NF_NAT_H323=m` | 同上 | `net/ipv4/netfilter/nf_nat_h323.ko` |
| `NF_CT_PROTO_GRE=y` | `NF_CONNTRACK_PPTP` select；6.18 中为 **bool** | 内建进 `nf_conntrack.o`，**无独立 .ko** |
| `TEXTSEARCH_KMP=m` / `TEXTSEARCH_BM=m` / `TEXTSEARCH_FSM=m` | `NETFILTER_XT_MATCH_STRING` select（`TEXTSEARCH=y` 已具备） | `lib/ts_kmp.ko` / `lib/ts_bm.ko` / `lib/ts_fsm.ko` |

**增量已用 scratch olddefconfig 实测**（`GNF/config/`）：以 build149/.config 为基线仅写入 §2.1 的 11 行，`make O=/tmp/gnf_kconfig ARCH=arm64 olddefconfig` rc=0；结果确认上表全部隐含项（`NF_CT_PROTO_GRE=y`、`NF_NAT_*` 全 =m、`TEXTSEARCH_{KMP,BM,FSM}=m`）。`config_delta.diff` 中 `CC_VERSION/GCC_VERSION/AS_VERSION/……` 等差异只是 scratch 使用宿主 gcc 而非 OpenWrt 工具链导致的探测项噪声，不属增量；W-INTEG 用 OpenWrt 工具链正式 bump 时只会出现 §2.1/2.2 的 netfilter/textsearch 变化。

### 2.3 不属配置、随 initrd 交付的 vendor 模块

| 模块 | net 使用的加载路径（官方二进制字符串） | 本波产物 sha256 |
|---|---|---|
| ipt_SAME.ko | `net/ipv4/netfilter/ipt_SAME.ko` | `da73d03bf7fe793dd7a42ac8b0483658eae5789c141342f572088af38d1f501d` |
| ipt_TARPIT.ko | `net/ipv4/netfilter/ipt_TARPIT.ko` | `d95b75e0e2bcabdc9af0e887ab5ba735503c2236a2f25917b6c24d4cc8d7b3d3` |
| xt_tls.ko | `net/netfilter/xt_tls.ko` | `51a7bc9d6d47aa7f06344ac1d305544255c0032025109c1d22e308e0c2e4c1af` |
| nf_conntrack_rtsp.ko + nf_nat_rtsp.ko | net helper 表使用裸名 `nf_conntrack_rtsp` / `nf_nat_rtsp` | **未交付（PARTIAL，§5.1）** |

### 2.4 R-02 范围声明

以上增量全部由 G06–G15 的用户态证据直接驱动（net 的 target/match 名与模块路径字符串、`/ip firewall service-port` helper 表）；未加入任何无调用方的配置项。除 `NF_CT_PROTO_GRE` 与 textsearch 三项为 Kconfig select 的必然结果外，无其他配置变化。

---

## 3. ③ 恢复模块详情

### 3.1 ipt_SAME（G08）

**官方对象**：`work/rootfs/lib/modules/5.6.3/net/ipv4/netfilter/ipt_SAME.ko`
sha256 `4aa9bbce5e1d526cebbeab7b0cf3d93ed2c74dcd05af790f1daf8c58c6081c75`。

**REA 证据**（`work/module/ipt_SAME/`，Ghidra 12.2）：
- `same_destroy@0x10030c`、`same_check@0x100318`、`same_target@0x10042c`、`init_module@0x1004f8`、`cleanup_module@0x100508`；
- 指令级复核：`GNF/rea/ipt_SAME_check_insns.json`、`GNF/rea/ipt_SAME_target_insns.json`；
- 注册结构 @`0x100520`（REA read-bytes `ipt_SAME_regbytes.json` + `.rela.data..read_mostly` cross-check）：
  - name `"SAME"`、revision 0、family `AF_INET(2)`、table `"nat"`（指针→`.rodata.str1.1` 内容 `"nat"`）、hooks `0x11`=PRE_ROUTING|POST_ROUTING、targetsize `0xb8`=184、me=`__this_module`；
  - 目标/检查/销毁函数指针分别在 +0x30/+0x38/+0x40。

**数据布局（由 check/target 反汇编确定，targetsize=184 完全吻合）**：
```
struct ipt_same_info {          // sizeof == 0xb8
  u8  flags;    // +0x00  bit0: 置位时哈希不加源地址
  u8  pad[3];
  u32 num_ranges; // +0x04  1..10
  u32 count;      // +0x08  内核计算
  u32 pad2;       // +0x0c
  u64 iparray;    // +0x10  内核私有（host-order 数组）
  struct ipt_same_ip ip[10]; // +0x18, 16B each
};
struct ipt_same_ip { u32 flags; u32 min; u32 max; u16 min_port; u16 max_port; };
```
- check：num_ranges∈[1,10]；min≤max（ntohl）；每个 range `flags & 1` 必须置位；计数字段溢出检查；`kmalloc(count*4)` 后把每个区间逐 IP 展开为 host-order 数组（`0xffffffff` 环绕保护）；失败返回 `-EINVAL`。
- target：仅允许 PRE_ROUTING/POST_ROUTING（官方越界即 `brk 0x800`）；哈希 = `ntohl(orig_tuple.src.u3.ip)`，若 info->flags bit0 为 0 再加 `ntohl(orig_tuple.dst.u3.ip)`；`index = hash % count`；把 `ntohl(iparray[index])`（即网络序）写入 `nf_nat_range2.min_addr/max_addr`，range.flags 与 min/max_port 取 `ip[0]`；maniptype = POST_ROUTING→SRC，其余→DST；调用 `nf_nat_setup_info`。
- 元组字段证据：官方 5.6.3 `struct nf_conn` = `nf_conntrack(4B use)+spinlock(4)+timeout(4)`，随后 `tuplehash[]` 按 8 字节对齐（`NF_CONNTRACK_ZONES=y` 时 zone 的 4B 恰填满该空隙；官方 5.6.3 配置为 n 时由 padding 填满）→ `tuplehash[0]`@0x10 → `tuple`@0x20 → `src.u3.ip`@0x20、`dst.u3.ip`@0x34，与官方代码读 `[ct+0x20]`/`[ct+0x34]` 精确对应（原始方向 src 为主、dst 条件加入）。

**源码**：`work/fwdfast_kmod/ipt_same/ipt_same.c` sha256 `c608bfa3728337289f70153d03f2518bbd1433ebd8f35082fb66065c1533fe67`，`Makefile` sha256 `7dc7b52e2cc344b76baa7cf134f4b7a4044e57d2e7ec087398d030dd9a66e9e4`。

**6.18 偏差（记录在源码头注释）**：
1. 官方 target 对非法 hook `brk`；我方用 `WARN_ON_ONCE + NF_DROP`（注册 hooks=0x11 已使该路径不可达，安全化处理）。
2. 官方 target 未判空 `ct` 即解引用；我方加 `if (!ct) return NF_DROP`（nat 表下不可达，防御性）。
3. 官方 check 内部展开循环越界路径直接 return 且不释放；我方先 `kfree` 再返回（不可达，避免泄漏）。

**构建**：`make -C linux-6.18.60-149-src O=build149 M=.../ipt_same ARCH=arm64 CROSS_COMPILE=aarch64-openwrt-linux-musl- modules`，rc=0；`ipt_same.ko` 55,816 B sha256 `da73d03b…`；modpost 0 个 undefined（仅 `CONFIG_MODULE_STRIPPED=y` 导致的 missing MODULE_DESCRIPTION 提示）；`modinfo` alias `ipt_SAME`、license GPL。

### 3.2 xt_tarpit（G09）

**官方对象**：`work/rootfs/lib/modules/5.6.3/net/ipv4/netfilter/ipt_TARPIT.ko`
sha256 `e56f5a653070ef05c31ba527baa69eb0dbaac9e7e7b9387ce1d0a5a733c7664b`。

**REA 证据**（`work/module/ipt_TARPIT/` + 指令级 `GNF/rea/ipt_TARPIT_tarpit_insns.json`）：
- `check@0x100330`、`tarpit@0x100390`（非连续区间 0x100390–0x10054b / 0x10055c–0x10097f / 0x100988–0x100a2b / 0x100a60–0x100a7b）、`init_module@0x100b50`；
- 注册结构 @`0x100a80`（`ipt_TARPIT_regbytes.json`）：name `"TARPIT"`、revision 0、family `AF_INET`、table NULL、hooks 0、targetsize 0、me=`__this_module`；destroy=NULL。
- 官方符号导入还确认了实现路径：`inet_getpeer`/`inet_peer_xrlim_allow`/`ip_route_output_flow`/`__neigh_create`/`dev_queue_xmit`/`secure_tcp_seq`/`nf_conntrack_destroy` 等。

**恢复的线缆行为（逐指令）**：
1. 仅 `iph->ihl==5`、首片（`frag_off & IP_OFFSET == 0`）、TCP 校验和有效、非 FIN/RST；
2. 纯 SYN → 回 **SYN|ACK**：`seq=htonl(secure_tcp_seq(交换后 saddr/daddr, 交换后端口))`、`ack_seq=orig_seq+1`、窗口字段线缆值 0x0005（官方 `mov w2,#0x500; strh` 在 LE 上落盘字节 `00 05`，即 wire 0x0005；我方 `htons(0x0005)` 复现同一字节）；
3. 纯 ACK（无 SYN）→ 回 ACK（每 peer 限速，官方 `inet_peer_xrlim_allow(peer,100)` 令牌桶）；`seq=orig_ack_seq`、`ack_seq=orig_seq`、窗口 0；
4. SYN|ACK 输入 → 回 **RST**（seq=orig_ack_seq, ack_seq=0）；
5. 统一：doff=5（剥 TCP 选项）、truncate 到 IP 头+20、交换地址/端口、DF 置位、id=0、重算 IP 与伪首部 TCP 校验和；按原源地址重新路由并直接二层发送（不重入 netfilter）。

**源码**：`work/fwdfast_kmod/xt_tarpit/xt_tarpit.c` sha256 `6247e0666672a0c0d5d42977ff224850df90962053a223027bec3a0303f7260d`，Makefile sha256 `96b5aae797a497884b198f5c20bef4682f3e53294e41c2e4ffee4d1e272b7b2f`。

**6.18 偏差（源码头注释逐条）**：
1. `inet_getpeer`/`inet_peer_xrlim_allow` 在 6.18 由 `EXPORT_IPV6_MOD` 导出，而本内核 `CONFIG_IPV6=y` → 对模块不可见；以模块内 256 槽 per-peer 令牌桶复刻（token += jiffies delta，cap 6*timeout，timeout=100 jiffies），仅影响纯 ACK 回包的限速，SYN 处理不受影响。
2. TCP 校验使用 `skb_checksum()`（正确覆盖非线性 skb；官方只读线性区）。
3. TTL 使用 `ip4_dst_hoplimit(&rt->dst)`（官方读 `init_net.ipv4` 的默认 TTL sysctl；本平台默认 64，等效）。
4. 发送路径以 `ip_route_output_flow + dst_neigh_lookup + neigh_output` 复刻官方 `ip_direct_send`（含同文案的 “no header cache and no neighbor” 限速日志）。

**构建**：rc=0；`xt_tarpit.ko` 102,376 B sha256 `d95b75e0…`；0 undefined；alias `ipt_TARPIT`、GPL。

**实现复核修正**：发送路径在 `pskb_expand_head()` 可能重分配 skb 头之后，重新从 nskb 推导 IP/TCP 头指针（避免陈旧指针）；修正后重编并重跑 QEMU 冒烟，22/22 PASS。

### 3.3 xt_tls（G11）

**官方对象**：`work/rootfs/lib/modules/5.6.3/net/netfilter/xt_tls.ko`
sha256 `12387cff8346350d2d1032f8ee77d6952424123a7b331fea711c86748c620198`。

**REA 证据**（`work/module/xt_tls/`）：
- glob/check `FUN_00100304@0x100304`、`tls_mt@0x10044c`、`init_module@0x100708`、`cleanup_module@0x100720`；
- 注册结构 @`0x100738`（`xt_tls_regbytes.json`）：name `"tls"`、revision 0、family `NFPROTO_UNSPEC`、matchsize `0x100`=256、usersize 0、hooks 0、table NULL、me=`__this_module`。

**net 侧使用契约（REA，详见 §4）**：match 名 `"tls"`、matchsize 0x100、data[0]=invert、data[1..255]=glob 模式；`tls host matcher ... only for tcp`。

**恢复的解析链**（TLS ClientHello SNI）：TCP 头（`par->thoff`）→ doff→TLS 记录 → `0x16` handshake / ClientHello `0x01` → session id → cipher suites → compression（含官方“用 compression 长度字节做偏移累加”的算法，我们逐指令复刻：`idx3 = idx2 + 2 + tls[idx2+3]`，`extlen_i = idx3 + 2`；这是本波在构造载荷自测中修正的一处 off-by-2 理解偏差）→ extensions 线性扫描 type 0 → server_name list → 名称长度钳制到报文尾 → `kmalloc+nul` → glob 匹配（`*`/`?`/`[abc]`/`[a-z]`，深度上限 0x65；返回 true=匹配，invert 取反）。非线性 skb 走 `skb_copy + skb_linearize` 副本路径（官方 `skb_copy + __pskb_pull_tail` 语义）。

**源码**：`work/fwdfast_kmod/xt_tls/xt_tls.c` sha256 `bd89e9aa7a294561e1308cd44d210040c9c3d716c7741a824300cef0a2554018`，Makefile sha256 `294fa22e1579362e9ffd3edbe22a4a0efacfe45e98b81412e9e00648d357adf2`。

**6.18 偏差**：
1. 官方 match 内 `kmalloc(...,GFP_KERNEL)`（在软中断上下文有告警风险）；我方用 `GFP_ATOMIC`，行为等价且安全。
2. 官方非线性分支 `__pskb_pull_tail` 的参数在反编译中丢失；我方用 `skb_linearize` 副本，语义等价（不改原 skb）。
3. 官方 glob 的 `'?'` 对空串有越界读（vendor bug）；我方在 `s==0` 时返回不匹配，避免 UB，正常报文行为不变。

**构建**：rc=0；`xt_tls.ko` 68,416 B sha256 `51a7bc9d…`；0 undefined；alias `ipt_tls`、GPL。

### 3.4 QEMU 冒烟（S-5；自有实例）

- 内核：k149 `build149/arch/arm64/boot/Image.gz` sha256 `5402b2baef0a377be21e0d56fc92d52a3ca6ef359882dc9f3978b6ee91f651ea`（6.18.60 #149）；
- DTB：`/home/free/xg-ros/qemu-xg/virt-qemu-2g2c.dtb` sha256 `7c1859f6…`；
- initrd：基线 `work/kernel149/qemu/initrd-k149.cpio` sha256 `06f4bb05…` + 8 个新成员（三个模块 + smoke 测试模块，根目录与 `/ros/` 双份）→ `GNF/smoke/initrd-gnf.cpio` sha256 `87fdc907b5cbdfb28ad9d464a7810a17bb1d13b121b49928d314a79e00026737`；
- bootargs 沿用 k149 基线（ros.dbgsh=2222），**不**预加载本波模块，由调试 shell 手动 insmod 以捕获 rc 与未知符号；
- 自有端口 21922/21984/21980/21983/21981、自有 console socket；冒烟后已 stop（socket 已清理）。

结果（`GNF/smoke/smoke_transcript.txt` sha256 `85f940b586b15077b48c50457f913c5982e869b486944bfec7d1ad3feb11397a`；内核侧 `console-gnf.log` sha256 `600535a8b2c815994b9189a30671ffb4ed8fa470304da7dc607247bfe153bccd`）：

| 项 | 证据 | 结果 |
|---|---|---|
| 0 unknown symbol | `insmod /ipt_same.ko` rc=0、`/xt_tarpit.ko` rc=0、`/xt_tls.ko` rc=0；dmesg 无 unknown symbol | PASS |
| /proc/modules | `ipt_same 12288 0 - Live … (O)`、`xt_tarpit 16384 …`、`xt_tls 12288 …` | PASS |
| iptables targets 注册 | `/proc/net/ip_tables_targets` 含 `TARPIT`、`SAME` | PASS |
| iptables matches 注册 | `/proc/net/ip_tables_matches` 含 `tls` | PASS |
| checkentry/尺寸/表/hook 契约 | 测试模块 `gnf_xt_test.ko`（sha256 `6aee5f9b…`）：SAME size=184/nat/POST_ROUTING 通过，filter 表/错误尺寸/LOCAL_IN 拒绝；TARPIT targetsize=0、filter/FORWARD/TCP 通过，LOCAL_IN/UDP 拒绝 | PASS |
| SAME 区间展开 + destroy | `count=10, iparray=0xffffff800355a0c0`；destroy 正常释放 | PASS |
| tls 解析 + glob | 构造 ClientHello(www.example.com)：`*.example.com` 匹配、`www.ex?mple.com` 匹配、`[a-w]ww.example.com` 匹配、`*.bad.com` 不匹配、invert 取反 | PASS |
| 汇总 | `GNF_TEST RESULT pass=22 fail=0` | PASS |

> 说明：QEMU 只验证注册/检查契约与 tls 解析器；SAME/TARPIT 的数据面（NAT 映射、SYN-ACK 线缆）需 W-INTEG 板级用例（§7）。

---

## 4. ④ G11 net 使用判定（带地址）

**结论：net 明确使用 xt_tls，`tls-host` 不是死代码/待证项。**

| 证据 | 地址 | REA 来源 |
|---|---|---|
| 匹配名 `"tls"`（字符串池 `tls\0ulog\0ULOG\0redirect\0arpreply\0`） | `0x18dee4` | `rea read-bytes`（`GNF/rea/net_read_tlsname.json`，返回 `b'tls\x00ulog\x00ULOG\x00redirect\x00arpreply\x00'`） |
| match 构造函数，引用 `0x18dee4`；以 size `0x100` 建 match；`*(data+0x20)=invert`（match 数据 +0）、`strncpy(data+0x21, pattern, 0xff)`（match 数据 +1） | `FUN_000a96c0@0xa96c0` | `work/pseudocode_user/nova__bin__net/functions/0xa96c0.c`（Ghidra 12.2 反编译语料） |
| 模块加载路径字符串 `net/netfilter/xt_tls.ko` | `0x18797a` | `rea search`（`GNF/rea/net_search_tls.json`） |
| 该路径字符串的引用（数据表指针） | `0x1d2e64` | `rea xrefs`（`GNF/rea/net_xrefs_tlsmod.json`） |
| 校验错误文案 `tls host matcher is valid only for tcp` / `tls host matcher valid only for tcp` | `0x18dff7` / `0x18e90e` | `rea search`（`GNF/rea/net_search_tlshost.json`） |

旁证：`SAME`@`0x18ef6b`、`TARPIT`@`0x18e8f3` 亦在该字符串池（`rea read-bytes`，`net_read_samename.json`/`net_read_tarpitname.json`），且被 net 代码直接引用：`TARPIT`←`0xad228`，`SAME`←`0xb64b0`/`0xb6794`（`rea xrefs`，`net_xrefs_tarpit.json`/`net_xrefs_same.json`）。这三处引用点不在 Ghidra 函数索引内（与 R-07(c) 记录的 `bridge2 0x286f4` 同类边界），按 R-07(c) 以 REA xref 指令级证据记录，不用裸 objdump。指令级复核（`GNF/rea/net_inspect_tarpit_ref.json`）：`0xad228: ldr r1,[0xad240]`，该指令对 `0x18e8f3`="TARPIT\0…" 产生 PARAM 引用，`procedure=null`（Ghidra 未恢复该函数）；即 net 代码把 TARPIT 名指针作为参数载入。

模块表旁证：`xt_tls.ko` 路径指针位于 net 数据段模块表（REA xref 指向 `0x1d2e64`；`rea read-bytes` 的 `net_read_modtable.json` 显示 0x1d2e30 起为 32-bit 路径指针数组，+0x34 项即 `0x18797a`=`net/netfilter/xt_tls.ko`）。同一数据区还存在 `ipt_SAME.ko`/`ipt_TARPIT.ko`/`xt_REDIRECT.ko`/`xt_NETMAP.ko` 的路径指针（`0x1d1db0`/`0x1d1d84`/`0x1d1da8`/`0x1d1dac`；REA 之后的 ELF 数据段字节 cross-check），说明这些模块由 net 的模块表按路径装载。

**对审计报告的修正**：审计 §8.2 “G11 net 侧未检索到 match 名，按假设/待证”作废；新的 REA 证据表明其检索受 Ghidra 字符串定义覆盖限制（裸 `tls` 未作为独立 string data 定义）。G11 由“待证/低”升格为“vendor 恢复（已完成）”。

---

## 5. ⑤ 诚实遗留 / 待证

### 5.1 G15 RTSP helper（vendor 恢复 PARTIAL，后续波次）

**证据（已归档）**：
- 官方模块：`kernel/net/netfilter/nf_conntrack_rtsp.ko` sha256 `b6acf56557949f100d891927dee6b006a48c236d54fe3c514a4c45de6aecd667`；`kernel/net/netfilter/nf_nat_rtsp.ko` sha256 `309c3061b1022023c84a71b8f214bffc069101120cef7398e227c03f92620177`（均在官方 rootfs `lib/modules/5.6.3/kernel/net/netfilter/`）。
- net 使用：`FUN_0002db34@0x2db34`（REA 语料）注册 `rtsp` 服务项：`"rtsp"` + `"nf_conntrack_rtsp"` + `"nf_nat_rtsp"`，默认端口 `0x22a`=554；与 ftp/tftp/irc/h323/sip/pptp 同表。
- 6.18 tree 明确无 RTSP helper：`ls net/netfilter/nf_conntrack_*.c` 无 `nf_conntrack_rtsp.c`；`nf_nat_rtsp.c` 无；全树 grep `RTSP` 无 Kconfig/Makefile 条目 → **非 mainline，必须 vendor 恢复**。
- 官方实现身份：REA 反编译 init 函数打印 `nf_conntrack_rtsp v0.7 loading`（@0x1014a8）与 `nf_nat_rtsp v0.7 loading`（@0x101094）→ 经典 netfilter patch-o-matic-ng v0.7；conntrack 侧默认注册 554 及最多 8 个 helper（`max_outstanding`、`rtp_ports` 模块参数），NAT 侧有 `rtsp_nat` 模块参数与 `auto/strip/none` 模式。
- 语料完整性：`work/module/nf_conntrack_rtsp`（47 函数）与 `nf_nat_rtsp`（29 函数）已归档；但 conntrack 主解析器区间 `0x100574–0x100c9f`（约 0x72c 字节）未被 Ghidra 收为函数（反编译索引缺口），nat 侧主改写函数 `FUN_001004a8@0x1004a8`（0x874 字节）与 `nf_nat_rtsp@0x100d20` 已在语料。

**为何本波不交付**：RTSP 两模块是“解析 RTSP 头 + 创建 UDP 期望 + 改写 SDP/Transport + 调整 TCP 序号/长度”的有状态组件（约 5KB 代码），核心解析器还需指令级重建后再移植到 6.18 helper/expectation API；按 S-10“未知问题零猜测”，不在缺少完整伪代码的情况下拼一个近似实现（错误实现可能造成期望泄漏或报文篡改）。本波交付 REA 证据、加载/注册契约与恢复计划，模块本体列为下一波 W-NF2。

**后续工作清单（已具体到地址）**：
1. REA `instructions` 重建 `nf_conntrack_rtsp 0x100574–0x100c9f`（含 `rtsp_help` 主循环、SDP/Transport 解析）；
2. 以现有 `0x1004a8`/`0x100d20`/`0x100320` 语料移植 nat 侧；
3. 6.18 API 映射：`nf_conntrack_helper_register` + `expect_policy`、`nf_ct_expect_alloc/init/related_report`、`__nf_nat_mangle_tcp_packet`、`nf_nat_setup_info`；
4. QEMU 流量冒烟（RTSP SETUP/PLAY + RTP 期望）→ 板级 CLI `/ip firewall service-port` + 实流。

### 5.2 其他待证/限制

1. **TARPIT 数据面**：QEMU 只验证注册/check 契约；SYN→SYN-ACK 线缆、限速、邻居发送路径需 W-INTEG 板级（或 QEMU 注入+抓包）复核。
2. **SAME 数据面**：已验证 check/展开/destroy；`nf_nat_setup_info` 实际映射需板级 `action=same` 用例。
3. **模块加载路径**：net 的 xt 模块路径字符串为 `net/ipv4/netfilter/ipt_SAME.ko` 等（官方 5.6.3 树布局）；W-INTEG 在 6.18 initrd 中的实际搜索根需板级确认（QEMU 冒烟用根路径手动 insmod，不代表 net 的解析后缀）。
4. **helper 模块路径**：net 的 service-port 表只含裸名（`nf_conntrack_ftp` 等），实际 insmod 前缀（推测 `kernel/net/netfilter/`）需板级串口确认；W-INTEG 按“标准 `/lib/modules/6.18.60/kernel/net/netfilter/` + 顶层层级”双布局最稳妥。
5. **xt_string**：`NETFILTER_XT_MATCH_STRING=m` 会 select 出 `ts_kmp/ts_bm/ts_fsm` 三个模块，initrd 必须同时携带，否则 match 装载失败。

---

## 6. W-INTEG 集成说明

1. **内核 config bump（一次完成，预计 #150）**：按 §2.1/2.2 追加；`NETFILTER_ADVANCED/NF_NAT/NF_NAT_REDIRECT/TEXTSEARCH` 已具备，无其他改动。重建后核对 `Module.symvers` 与既有模块 ABI（本波三个 vendor 模块用旧 symvers 构建；config 变更若导致 CRC/符号变化需重编全部 .ko，按 W-INTEG 既有流程）。
2. **内核补丁**：本波模块不需要任何内核钩子/补丁（全部走标准导出 API：`xt_register_target/matches`、`nf_nat_setup_info`、`ip_route_output_flow`、`secure_tcp_seq_and_ts_off` 等）。
3. **initrd 成员**：
   - 本波 vendor：`net/ipv4/netfilter/ipt_SAME.ko`、`net/ipv4/netfilter/ipt_TARPIT.ko`、`net/netfilter/xt_tls.ko`（同时放置平铺/根路径作为冗余，板级确认 net 实际解析路径后收敛）；
   - mainline：`kernel/net/netfilter/xt_REDIRECT.ko`、`xt_NETMAP.ko`、`xt_connbytes.ko`、`xt_statistic.ko`、`xt_string.ko`、`nf_conntrack_{ftp,irc,sip,tftp,pptp,h323}.ko`、`nf_nat_{ftp,irc,sip,tftp}.ko`、`kernel/net/ipv4/netfilter/nf_nat_{pptp,h323}.ko`、`lib/ts_kmp.ko`、`lib/ts_bm.ko`、`lib/ts_fsm.ko`（`NF_CT_PROTO_GRE=y` 内建，无 .ko）；
   - RTSP：待 W-NF2 交付后加入。
4. **板级验证门（Boot #71+，RAM-only，R-06 单飞）**：
   - 每个模块 `insmod` 无 unknown symbol；`/proc/modules` 可见；
   - `/proc/net/ip_tables_targets` 含 SAME/TARPIT/REDIRECT/NETMAP；`/proc/net/ip_tables_matches` 含 tls/connbytes/statistic/string；
   - CLI：`/ip firewall nat add action=redirect/netmap/same`、`/ip firewall filter add action=tarpit ...`、`connection-bytes/random/content/tls-host` 规则可下发且流量行为符合预期；
   - `/ip firewall service-port` ftp/sip/h323/irc/pptp/tftp 可启用且 helper 模块装载；
   - RTSP 项留待 W-NF2。
5. **提交**：按 S-7 ⑤ 与主任务指令，本波不 commit/push；W-INTEG 统一入库。

---

## 7. 证据与哈希索引

- 本报告：`staging/wp12/pon_campaign/gapfix_GNF_20261210.md`（随目录 `gapfix_GNF_20261210.sha256`）。
- 工作目录 `gap_fix_20261210_work/GNF/` 布局：
  - `rea/`：官方模块注册结构字节（`*_regbytes.json`）、反汇编（`*_insns.json`）、net 搜索/xref/read-bytes（`net_*.json`）、脚本与状态；
  - `logs/`：三个模块与测试模块构建日志、`symvers_before/after.txt`；
  - `smoke/`：`initrd-gnf.cpio`、`gnf_run.sh`、`gnf_drive.py`、`smoke_transcript.txt`、`console-gnf.log`、`testmod/`（测试模块源码+Makefile+.ko）；
  - 完整 `SHA256SUMS`：`GNF/SHA256SUMS`（覆盖本报告、源码、.ko、日志、REA 证据、QEMU 证据；排除 `.o/.cmd/.mod/Module.symvers` 构建中间件）。
- 关键哈希（摘要）：
  - 官方 .ko：ipt_SAME `4aa9bbce…`、ipt_TARPIT `e56f5a65…`、xt_tls `12387cff…`、xt_REDIRECT `b66fd568…`、xt_NETMAP `bd0c7132…`、xt_connbytes `030b4571…`、xt_statistic `7fffc25a…`、xt_string `9bf64eba…`、nf_conntrack_rtsp `b6acf565…`、nf_nat_rtsp `309c3061…`；
  - 恢复产物：ipt_same.ko `da73d03b…`、xt_tarpit.ko `d95b75e0…`、xt_tls.ko `51a7bc9d…`；
  - 源码：ipt_same.c `c608bfa3…`、xt_tarpit.c `6247e066…`、xt_tls.c `bd89e9aa…`；
  - QEMU：initrd-gnf `87fdc907…`、transcript `85f940b5…`、console `600535a8…`、testmod.ko `6aee5f9b…`。
- R-08 镜像：服务器 `work/fwdfast_kmod/{ipt_same,xt_tarpit,xt_tls}/` ↔ Windows `E:\project\ipq_router\XG-040G-MD\fwdfast\fwdfast_kmod\{ipt_same,xt_tarpit,xt_tls}\`，逐文件 SHA-256 0-diff，无 `.ko/.o/.cmd/.mod` 构建产物。
