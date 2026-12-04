# WP12h：pppoefp RX 官方二进制对齐（S-1 例外）实施笔记

> 波次：wp12h（内核 #139 态，**本波不重建内核**）；服务器端执行；**未上板、未 git、未改 initrd/FIT、未写 /srv/tftp**。
>
> 目标：修复“加载 pppoefp 后 PPPoE 会话无法建立”的问题——控制帧（LCP/PAP/CHAP/IPCP/IPv6CP 等）必须原样到达通用 PPP 路径；只有 IPv4/IPv6/MPLS 会话帧允许走快路径。
>
> 权威：厂商 5.6.3 `ppoefp.ko`（sha256 `8fd42be2137fc5be90b479a9687aaa62a23739e0afb2ac0a2ed9a15410f60e58`，9024 B）中 `pppoefp_rx @0x100928-0x100bf7` 的 REA/反汇编；`packet_hook.ko`（sha256 `84ec3b4b4437d97240d80beba73a12ac8793f9b2063f0ae41960963b6ff83111`）的慢路径处理器；板端证据 `$S/board13_wp12g/30_pppoe/`。
>
> 环境：`$W=/home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod`；`$K=/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev`（`.version=139`，`Module.symvers=8d6da9db…`）；`$T=/home/free/xg-040g-md/src/ponwrt/staging_dir/toolchain-aarch64_cortex-a53_gcc-14.4.0_musl`。

## 0. 结论速览

| 项 | 结果 | 摘要 |
|---|---|---|
| A 官方 RX REA | **PASS** | 分类表、直通机制、逐分支簿记全部解出（§3） |
| B S-1 修复 | **PASS** | `pppoefp_rx` 仅 IPv4/IPv6/MPLS（含 PPP_MP 包裹）走快路径；其余 `return 0` 且不动帧；同时修正投递设备与以太头改写 |
| C 构建/验证 | **PASS** | `build_all` 17/17 rc=0；`verify.sh` `overall: PASS`；其余 16 模块与 #139/wp12g 表逐字节一致；`pppoefp.ko` 新 `84416 B / a0c4493a…` |
| D Windows 镜像 | **PASS** | 仅同步 `pppoefp/pppoefp.c`；197/197；manifest `28112d85…`（服务器=Windows） |

**一句话**：按厂商二进制语义把 pppoefp RX 从“吞掉所有 0x8864 帧”改为“只快路径化 IPv4/IPv6/MPLS（含完整 MP 包裹），其余原样直通”，控制帧因此可经 packet_hook 优先级 23 慢处理器回到 `pppoe_rcv → ppp_input`；模块已按 #139 realdev 树重建并验证，其余 16 模块零变化。

## 1. 纪律与范围

- 全程服务器端（`ssh -F C:/Users/hwb/.ssh/config ax3lab`）；未上板、未 git、未改内核、未做 initrd/FIT、未写 `/srv/tftp`。
- 仅修改 `$W/pppoefp/pppoefp.c`；未触碰并行代理的 `$S/ppp/` 及其文件。
- `$W` 下其余 16 个模块源码零改动；构建产物按 R-08 配方排除。
- 原始文件保存于 `/tmp/wp12h_pristine/pppoefp.c`（sha256 `07c9d8c5…`）与 `/tmp/wp12h_pristine/pppoefp.ko.pre`（`85f10b1a…`，72288 B）。

## 2. S-1 例外登记

### 2.1 理由（Rationale）

`pppoefp` 属冻结模块。本波改动由**官方二进制行为**直接驱动，不是自由重构：

- 厂商 `pppoefp_rx` 在 0x100988-0x1009e4 / 0x100acc-0x100b08 处只接受 IPv4（0x0021）、IPv6（0x0057）、MPLS UC（0x0281）、MPLS MC（0x0283），或由 PPP_MP（0x003d）包裹的上述协议；其余 PPP 协议（LCP 0xc021、PAP 0xc023、CHAP 0xc223、IPCP 0x8021、IPv6CP 0x8057 等）一律 `return 0`，不碰描述符。
- 我们修复前的实现（`07c9d8c5…`）在会话查找成功后对**所有** 0x8864 帧执行头改写并 `fast_path_rx_noinvalidate_nostats()` 后返回 -1（消费），控制帧因此离开 `pppoe_rcv` 路径。
- 板端对照：Boot #11（`BOOT11_G3_SUMMARY.json`）加载 pppoefp 后板端 `ppp_input=0`，对端 LCP ConfReq/ConfAck 未到达 PPP 单元；Boot #12（`B2_ESTABLISHMENT_EVIDENCE.json`）在 LCP 期间 pppoefp 未生效，完整 LCP/PAP/IPCP 后取得 `10.70.0.101`，`ppp_input=10`、`pppoe_rcv=10`；Boot #13（`B2_BOOT13_FAILURE.json`）pppoefp 自动加载（refcount 0）后再次无动态地址。

### 2.2 影响面（Impact）

- 只产生新的 `pppoefp.ko`；无新增/删除导出，无结构体或 ABI 变化，内核与其余 16 模块逐字节不变。
- 行为变化有三点（均以官方二进制为准）：
  1. **控制/非 IP 帧直通**：`return 0`，缓冲区不动；由 packet_hook 优先级 23 慢处理器重注入，`pppoe_rcv → pppoe_rcv_core → ppp_input` 可见。
  2. **投递设备修正**：旧实现用 `po->pppoe_dev`（6.18 中这是**以太网设备**，见 `pppoe_connect()`），现在改为官方的 PPP 单元 net_device（6.18 经 `ppp_dev_name()` 解析）。
  3. **以太头改写修正**：旧实现前进 20 字节并把 PPP 协议值留在 ethertype；现按官方前进 8（普通）/14（MP）字节，写 `08 00 / 86 dd / 88 47 / 88 48`。
- 风险：如 PPP 设备名解析失败（netns/名字不符），IP 帧回落到通用路径（安全但变慢），不会丢帧。

### 2.3 验证（Validation）

- 构建门：17/17 rc=0；`verify.sh` overall PASS；16/16 与 #139 表逐字节一致（§5）。
- 补丁门：正向/反向均干净（§8；`$S/evidence/wp12h_apply_reverse.txt`）。
- 行为门（下一上板波次）：见 §6。

## 3. 官方 pppoefp_rx REA（实现级）

### 3.1 二进制与地址映射

| 对象 | 值 |
|---|---|
| 厂商文件 | `work/rootfs/bndl/ppp/lib/modules/5.6.3/misc/pppoefp.ko`，9024 B，sha256 `8fd42be2137fc5be90b479a9687aaa62a23739e0afb2ac0a2ed9a15410f60e58` |
| REA 地址基准 | Ghidra 把 `.text` 放在 `0x100328`；`REA 地址 = 0x100328 + .text 偏移`，与 `nm` 的 `pppoefp_rx=.text+0x600` 一致 |
| `pppoefp_rx` | REA `0x100928-0x100bf7`（`.text+0x600..0x8cf`）；反汇编逐条核对 |
| handler 对象 | `.data+0x00` 重定位到 `pppoefp_rx`；`.data+0x08` 原始字节 `00 00 10 00` ⇒ `idx=0, prio=0x10(16)` |
| 辅助函数 | `FUN_0010034c @0x10034c`（`.text+0x24..0x88`），IPv4 TCP SYN 筛选 |
| 慢路径 | `packet_hook.ko` `fast_path_rx_slow @0x1588`；`.data+0xb0` 重定位到它，`.data+0xb8` 原始字节 `00 00 17 00` ⇒ `prio=0x17(23)` |

### 3.2 帧分类表（`pppoefp_rx` 0x100928-0x1009e4 / 0x100acc-0x100b3c）

前置门（任一不满足即 `return 0`）：`len >= 22`；以太类型 `0x8864`；PPPoE 头第 0 字节 `0x11`（ver=1/type=1）且 code=0；`ntohs(ph->length)+20 <= len`。

| 线缆 PPP 协议 | 二进制比较值（raw LE u16） | 分支 | 额外条件 | 写出的以太类型 | REA |
|---|---|---|---|---|---|
| IPv4 `0x0021` | `0x2100` | 快路径 | `FUN_0010034c(ip, len-0x16)` 必须为 0（IPv4 TCP SYN 例外） | `0x0800` | 0x100b0c |
| IPv6 `0x0057` | `0x5700` | 快路径 | 无 | `0x86dd` | 0x100b04 区间 |
| MPLS UC `0x0281` | `0x8102` | 快路径 | 无 | `0x8847` | 0x100acc 区间 |
| MPLS MC `0x0283` | `0x8302` | 快路径 | 无 | `0x8848` | 0x100acc 区间 |
| PPP_MP `0x003d` | `0x3d00` | 解包后再判定 | `len>=0x1c`；MP 首字节 `0xc0`（B+E 完整分片）；嵌入协议首字节 LSB=0（未压缩）；嵌入协议 ∈ 上表四种 | 同上 | 0x100994-0x1009e4 |
| 其它（LCP 0xc021、PAP 0xc023、CHAP、IPCP 0x8021、IPv6CP 0x8057、CCP 等） | 其它值 | **直通** | `return 0`，缓冲区不变 | — | 0x1009e4 / 0x100b08 |

MP 包裹分支（0x100994-0x1009e4）：帧布局 `[0x16] MP 4 字节头 + [0x1a] 嵌入协议 + [0x1c] 载荷`；普通分支载荷在 `[0x16]`。IPv4 的 SYN 筛选在 MP 分支传入 `len-0x19`（比 IP 偏移 0x1c 多 3 字节，厂商原样），普通分支传入 `len-0x16`。

### 3.3 IPv4 TCP SYN 筛选（`FUN_0010034c @0x10034c`）

返回 1 ⇒ 不快路径化（留给通用路径）；返回 0 ⇒ 允许快路径。判定顺序：

1. `len <= 0x13` → 0；
2. `iph[9] != IPPROTO_TCP(6)` → 0；
3. `ihl = iph[0] & 0xf`；`ihl <= 4` → 0；
4. `(iph[0] & 0xf0) != 0x40` → 0；
5. **`tst(raw_le16(iph+6), 0xff1f) != 0` → 0**。这是厂商的“字节序翻转版 IP_OFFSET 测试”：字节 6（flags+offset[12:8]）必须为 0，且字节 7 低 5 位（offset[4:0]）为 0；offset[7:5] 不检查。**不是**教科书式的 `ntohs(frag_off) & 0x1fff`（后者允许 DF/MF、拒绝所有非零偏移；两者行为不同，必须按二进制逐字节镜像）。
6. `ihl *= 4`；`len < ihl+20` → 0；
7. 返回 TCP 偏移 12 处 raw LE u16 的 bit9（= TCP 字节 13 的 bit1 = SYN 0x02）。

> 实现采用 `get_unaligned_le16(iph + 6) & 0xff1f` 与 `iph[ihl + 13] & 0x02`，与二进制的 raw LE 测试逐位一致（arm64 LE）。

### 3.4 会话校验与成功分支（0x100a10-0x100bf0）

- 查找键：`(sid, 源 MAC, 入接口 ifindex)`。命中后依次检查：`po->chan.ppp`（struct channel）非空；`pch->ppp` 非空；`ppp->closing == 0`；`!(ppp->rstate & (SC_DECOMP_RUN|SC_DC_ERROR))`；`ppp->dev != NULL` 且 `dev->flags & IFF_UP`；`ppp->npmode[np] == NPMODE_PASS`。任一失败 `return 0`（帧不动）。
- 成功时：
  1. 前进 `8`（普通）或 `14`（MP）字节：`fp_buf_set`；
  2. 新以太头：**先**把旧源 MAC 复制到新源位置（`old+6..11 → new+6..11`，避免下一步覆盖），**再**写新目的 MAC = `ppp_dev->dev_addr`，最后写 ethertype；
  3. `this_cpu_ptr(ppp_dev->fp.stats)->fp_rx_packet++`，`->fp_rx_byte += (新长度 - 14)`；
  4. `ppp->last_recv = jiffies`；
  5. `fast_path_rx_noinvalidate_nostats(ppp_dev, fpb)`；`return -1`（消费）。
- 结构体偏移经厂商 5.6.3-mtk 源码 + 同工具链 offsetof 探针确认：`struct ppp_channel.ppp=+0x18`，`struct channel.ppp=+0xa8`，`struct ppp {flags=+0x98, rstate=+0xa0, npmode=+0xa8, last_recv=+0xf0, dev=+0xf8, closing=+0x100}`；`net_device.flags=+0x218`，`net_device.fp=+0x6f8`，`fp_dev.stats=+0x720`，`fp_dev_pcpu_stats {fp_rx_packet=+0x10, fp_rx_byte=+0x18}`。与厂商 `ppp_defs.h`（含 `chan_min_mtu`、`xmit_pending`、`NP_BRIDGE`）一致。

### 3.5 直通机制与调用点顺序（谁先看到帧）

1. 板端 ether3 的入口快路径由驱动直接调用 `fast_path_rx_noinvalidate_nostats(eth, fpb)`（`en7581_fp/en7581_txrx.c:441`；交换机口为 `switch_rx_fast → fast_path_rx_noinvalidate_nostats`），发生在 `netif_receive_skb`/packet_type 分发之前。
2. pppoefp 以 `prio=16` 注册在全局 handler 列表；`pppoefp_rx` 先于优先级 23 的慢处理器执行。
3. 任一前置/分类/校验不通过时返回 0；调度器继续到 `fp_rx_slow_handler(prio=23) → fast_path_rx_slow`：重建 skb、`eth_type_trans`，经 `napi_gro_receive`（重入时回退 `netif_receive_skb`）重新入栈，返回 -1。
4. 重注入后，`pppoe.ko` 通过 `dev_add_pack(ETH_P_PPP_SES=0x8864)` 注册的 `pppoe_rcv` 收到该帧 → `sk_receive_skb → pppoe_rcv_core → ppp_input`。因此控制帧完好到达 PPP 单元。
5. 官方 `ppoefp_rx` 不设置 `per_cpu_port`（与 vlan/bond 处理器不同），本实现同样不设置。

### 3.6 逐分支簿记

| 分支 | fpb | ppp_dev->fp.stats | ppp->last_recv | 返回 |
|---|---|---|---|---|
| 非 0x8864 / 过短 / ver-type-code / 长度越界 | 不动 | 不更新 | 不更新 | 0 |
| PPP 协议不属于四类（含 MP 不完整/压缩/未知） | 不动 | 不更新 | 不更新 | 0 |
| IPv4 TCP SYN（含 MP 包裹） | 不动 | 不更新 | 不更新 | 0 |
| 无会话 / 单元未附着 / closing / 解压器 / 非 PASS / 未 UP | 不动 | 不更新 | 不更新 | 0 |
| 命中并可快路径化 | 前进 8/14 并改写以太头 | `fp_rx_packet++`、`fp_rx_byte += len'-14` | `= jiffies` | -1 |

## 4. 实现（补丁 hunk 与证据）

### 4.1 改动文件

- 源：`$W/pppoefp/pppoefp.c`：`07c9d8c5…` → `5e698995…`。
- 补丁：`$S/pppoefp/wp12h_pppoefp_rx.patch`（由 `/tmp/wp12h_pristine/pppoefp.c` 与最终源 `diff -u` 生成；`cd $W && patch -p1` 应用）。
- 新模块：`$W/pppoefp/pppoefp.ko`：84416 B，sha256 `a0c4493ac583ec4999a1da695a27479f13e41b14bc0c07d180c877e00289a06e`；`depends: packet_hook,ppp_generic,pppoe`，vermagic `6.18.60 SMP mod_unload aarch64`。

### 4.2 Hunk 1：头文件

| 改动 | 证据 |
|---|---|
| `+#include <linux/in.h>` | `IPPROTO_TCP` 用于 SYN 筛选（FUN_0010034c） |
| `+#include <linux/unaligned.h>` | `get_unaligned_le16/be16` 逐位镜像厂商 raw 读写 |

### 4.3 Hunk 2：`pppoefp_rx` 函数体（含新增 3 个静态辅助函数）

| 代码块 | 行为 | 官方证据（REA） |
|---|---|---|
| `pppoefp_ipv4_tcp_syn()` | IPv4/TCP/SYN 筛选（含字节序翻转的 frag 掩码 0xff1f） | `FUN_0010034c @0x10034c`；调用点 0x1009f4（MP）/0x100b0c（普通） |
| `pppoefp_ppp_ethertype()` | PPP→ETH 类型表（四类） | 0x1009b0-0x1009e4、0x100acc-0x100b08 |
| `pppoefp_ppp_device()` | 解析 PPP 单元 net_device（6.18 用 `ppp_dev_name`） | 0x100b1c（`pch->ppp->dev`） |
| 前置门 + 分类 | 0x8864 / ver-type-code / 长度 / 四类协议 / MP 解包 | 0x100928-0x1009e4、0x100acc-0x100b08 |
| 会话查找 | 键 `(sid, remote, ifindex)` | 0x100a10-0x100ac8 |
| 单元校验 | 附着 + `ppp->dev` + IFF_UP | 0x100b1c-0x100b54 |
| 以太头改写 | 前进 8/14；先源后目的；写 ethertype | 0x100b58-0x100ba4 |
| 快路径统计 | `fp_rx_packet++`、`fp_rx_byte += len'-14` | 0x100ba8-0x100bd4 |
| 投递/返回 | `fast_path_rx_noinvalidate_nostats(ppp_dev)`，返回 -1 | 0x100be8-0x100bf0 |

### 4.4 6.18 映射与无法映射项（精确分歧）

**可映射**：

- 官方的“`po->chan.ppp` 非空 ∧ `pch->ppp` 非空 ∧ `ppp->dev` 非空”由 6.18 导出函数 `ppp_dev_name(struct ppp_channel *)` 精确覆盖（其源码仅在 `pch && pch->ppp && ppp->dev` 时返回名字）；随后 `dev_get_by_name_rcu(dev_net(ingress), name)` + `dev_hold()` 取得可安全使用的 net_device。全过程在外层 `rcu_read_lock()` 内完成。
- `ppp->dev->flags & IFF_UP` 直接映射。
- `fp_dev_pcpu_stats` 的 `fp_rx_packet/fp_rx_byte` 在 6.18 支持补丁中与厂商布局一致（`struct fp_dev` 嵌入 `struct net_device`，`dev->fp.stats`）。

**无法映射（本波不伪造，明确记录）**：

| 官方检查 | 6.18 现状 | 影响 | 处置 |
|---|---|---|---|
| `ppp->closing == 0` | `struct ppp` 为 `ppp_generic.c` 私有 | 正在关闭的单元可能短暂通过（名字查找/IFF_UP 已提供近似防护） | 记录；需内核侧 helper |
| `!(ppp->rstate & (SC_DECOMP_RUN\|SC_DC_ERROR))` | 同上 | CCP 接收解压协商中的会话可能被错误快路径化（压缩帧不应直投 netdev） | 记录；需内核侧 helper；当前 RouterOS PPPoE 部署未见 CCP |
| `ppp->npmode[np] == NPMODE_PASS` | 同上；且 6.18 无 `NP_BRIDGE`（P0-2 已记录） | 被 pppd 设为 DROP/QUEUE 的协议仍会被快路径化 | 记录；需内核侧 helper |
| `ppp->last_recv = jiffies` | 同上 | PPPIOCGIDLE 空闲统计不含快路径流量 | 记录；不影响会话建立 |
| 厂商哈希（4096 桶、`(sid ^ src[4:6])`、hlist@+0x318） | 6.18 `pppoe.ko` 为 `CONFIG_PPPOE_HASH_BITS=4`、6 字节异或折叠、`next` 链 | 无（我们使用本内核自身的哈希，匹配元组一致） | 保持现状（板端已验证查找可命中） |

> 以上私有状态若需完全对齐，需在后续**内核重建波次**给 `ppp_generic` 增加导出 helper（例如 `ppp_channel_can_fastpath(chan, np)`）；本波硬约束不重建内核，因此按“可映射即映射、不可映射即记录”处理。

**结构差异（不属本波范围，仅记录）**：官方通过 `pppoe_chan_ops+0x10` 的第三回调在通道附着时惰性注册/注销快路径 handler（`pppoefp_attached @0x1005e8`）；6.18 的 `ppp_channel_ops` 无此回调且 `pppoe_chan_ops` 为 const。我们的实现沿用既有设计（模块 init 全局 `register_fast_path` + netdevice notifier 安装 `ndo_fast_path_xmit`），本波未改。

## 5. 构建与验证（Task C）

### 5.1 命令与环境

```
KDIR=/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev
WORK=/home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod
TOOLCHAIN=/home/free/xg-040g-md/src/ponwrt/staging_dir/toolchain-aarch64_cortex-a53_gcc-14.4.0_musl
KDIR=$K WORK=$W TOOLCHAIN=$T $W/build_all.sh   → BUILD_ALL_RC=0（17/17 rc=0）
KDIR=$K WORK=$W TOOLCHAIN=$T $W/verify.sh      → overall: PASS（17/17 build rc=0）
```

- 日志：`$S/evidence/wp12h_build_all.txt`、`$S/evidence/wp12h_verify.txt`。
- 说明：`$K` 为 `CONFIG_DEBUG_INFO=y`（DWARF 默认），`.ko` 内嵌行号/源文件校验信息，因此**仅改注释也会改变 `.ko` 哈希**；同源重建已验证确定（原地强制重建两次哈希一致）。`pppoefp.ko` 最终哈希以本表 `a0c4493a…` 为准。
- **过程记录**：首次 `build_all` 误用了非 realdev 树（`linux-6.18.60`，`.version=126`），cls_linear/cls_fw/imq 三处 rc=2（缺 `layer7seen`/`ll_classify_result`/`enqueue_classified`），且其余 14 个 `.ko` 被该树重编译覆盖；随即改用正确的 `linux-6.18.60-realdev`（`.version=139`，`Module.symvers=8d6da9db…`）重建，17/17 通过，16 个未改模块全部恢复为 #139 表逐字节值。失败尝试的产物仅存在于该次临时状态，最终态以下表为准。

### 5.2 17 模块逐字节对比（对 `$S/kernel/wp12g_build_notes.md` §5.2 #139 表）

| 模块 | 实际大小 | 实际 SHA-256 | 结论 |
|---|---:|---|---|
| packet_hook | 1293808 | `85c8a815610c847da875242d92a57591f5d8fa63f97e5cd59b75d9ef01b5e804` | 一致 |
| mpls_fp | 78768 | `6d13aeeda6213b2c6d55ca9394b16a87d58444ade197dafa5890fe7845ff7dba` | 一致 |
| cls_linear | 132592 | `e56ba72facc8c026c4adafe8e0e78056b00516b59f0a1697795b5b73e489d3aa` | 一致 |
| cls_fw | 117600 | `1e752ba2859abda7bc7a610b429ca1a0184b353ed64ee94be9629a4fa62e52fd` | 一致 |
| **pppoefp** | **84416** | **`a0c4493ac583ec4999a1da695a27479f13e41b14bc0c07d180c877e00289a06e`** | **本波唯一变化（预期）** |
| xt_misc | 147064 | `1b8bcb5cfd5fae24eeef977f0308fb91e18e725824ec3774eddf30c40984064d` | 一致 |
| l2tp | 376784 | `46302af1598b827f18b7086636b118c0ae8fb4b8a2a75a030fc08d5ef714b8db` | 一致 |
| vxlan2 | 626648 | `b4e4865d02ef2be49f3099f702d51b1e5f0d93119f84a6c9738adf559f5c0751` | 一致 |
| unicl | 553600 | `73c24d98fa9afa44f0621eb8232a80ebd2e9acf421fb41e1162883c578abb4b2` | 一致 |
| phy_helper | 744336 | `7b366130fba6bbc2eab141bce8242bee58f994619d298c753dd7aa47f9e4f524` | 一致 |
| switch | 549176 | `1803b466370e3d70134b4cf26cbedaf5c95a6a6b1bf9483063de8c1c8b028071` | 一致 |
| traffic_gen | 217256 | `27acc32f17c1e8f74e7f175fd05d99fb6fc8a52f753fcf5a09d670f4c9208a51` | 一致 |
| dot1x | 95352 | `aacc2d441055d4d92e05ef7d31c0f49358169820f11686931537863abb471013` | 一致 |
| romon | 73856 | `3e3bac03ac0121550b90d967ed24f82dcaa4671053e61895f7e220f8d2e35dc1` | 一致 |
| alder_eth | 1389360 | `10be9d31abbd95a9850b3ef59529c1d903fddf4a87635c19952bf4f961c1d28f` | 一致 |
| en7581_fp | 1195120 | `09cd90f999d620dabb777f15274d44c10ce13aa3e257216e39923cd346e8050c` | 一致 |
| imq | 104208 | `909cec3b8a5ac47cc35910915a4b99a5e36428baf18c082634212b02dd0d4a0f` | 一致 |

- 机器比对存档：`$S/evidence/wp12h_hash_compare.txt`（`identical=16 mismatch=0`）。
- ppoefp 仅新增未定义符号 `dev_get_by_name_rcu`、`ppp_dev_name`（均为 6.18 内核/ppp_generic 导出），依赖仍为 `packet_hook,ppp_generic,pppoe`。

## 6. 上板预期（下一波验证清单）

加载 pppoefp 的正常会话：

1. 对端 LCP ConfReq 到达板端 `ppp_input`（kprobe `ppp_input` 计数 > 0），对端收到 ConfAck，LCP/PAP/IPCP 完成，出现动态地址（对照 Boot #12 的 `10.70.0.101`）。
2. 控制帧（0xc021/0xc023/0x8021 等）**不**增加 `ppp_dev->fp.stats.fp_rx_packet`（直通路径）；`pppoe_rcv`/`ppp_input` 计数增加。
3. IP 数据帧（PPP 0x0021/0x0057/0x0281/0x0283）走快路径：`pppoe_rcv`/`ppp_input` 不增加，`ppp_dev->fp.stats.fp_rx_packet/fp_rx_byte` 增加；ping 5/5 通。**快路径数据面必须作为下一上板波次的验证项**。
4. 设计性慢路径样例：IPv4 TCP SYN（offset 判定见 §3.3）应经 `ppp_input`；PADT（code != 0）应直通；MP 分片（首字节 != 0xc0）应直通。
5. `rmmod ppoefp` 不影响已建立会话（快路径消失，控制/数据回到通用路径）。

探测注意：Boot #13 的 `b2s` kprobe 未能布设（added=0/11），rx2 对照相位 1 的 `efp_rx=0`；因此“pppoefp 吞帧”此前的直接计数证据不足。**下一波必须先在模块已加载且会话活动时确认 `pppoefp_rx` 探针命中**，再重复上述 1-3 项。

## 7. 回退（Rollback）

```
cd /home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod
patch -p1 -R < .../staging/wp12/pppoefp/wp12h_pppoefp_rx.patch
# 重建 ppoefp（或整体 build_all），恢复 85f10b1a…/72288 B
```

- 已验证反向应用干净（§8）；回退后源码 sha256 恢复 `07c9d8c5…`。
- 本波未改内核/ABI/其他模块，回退仅涉及该模块源码与其 `.ko`。

## 8. 自检

| 对象 | SHA-256 / 结果 |
|---|---|
| 补丁 `$S/pppoefp/wp12h_pppoefp_rx.patch` | `3466c51710eb2e67ef80ecb8eae7edf30f4d8cd697b873f9eb060f4b4113d13d` |
| 改前源码（/tmp 保存） | `07c9d8c5580f22be679cb5085f834eeeb949f0df1d42242407c6fa8d3973dfc1` |
| 改后源码 | `5e6989952e91693d01f8e7705f22d848f0e387410ad60e221b72fcda35ccc0e4` |
| 新 `pppoefp.ko` | `a0c4493ac583ec4999a1da695a27479f13e41b14bc0c07d180c877e00289a06e`（84416 B） |
| `build_all` | rc=0，17/17（`wp12h_build_all.txt`） |
| `verify.sh` | overall PASS，17/17 build rc=0（`wp12h_verify.txt`） |
| 16 模块逐字节 | 16/16 一致，0 不一致（`wp12h_hash_compare.txt`） |
| 正向/反向补丁 | 均 rc=0；正向输出=最终源，反向输出=原始源；对原始源反向 dry-run 被拒绝（rc=1） |
| 服务器 manifest | 197 文件，`28112d85ba5c9535908031a2d80557c7b39d3e1b332b94253832576675ccde97` |
| Windows manifest | 197 文件，同 `28112d85…`，`cmp` 为空 |
| 证据 | `$S/evidence/wp12h_apply_reverse.txt`、`wp12h_source_manifest_{server,windows}.txt` |

## 9. 未决问题 / 偏差

1. **无法映射的私有 PPP 状态**（closing/rstate/npmode/last_recv）：见 §4.4；需后续内核重建波次提供 helper。当前对会话建立无影响；CCP 压缩/npmode DROP 等边缘场景存在行为差异。
2. **每帧 `ppp_dev_name` + 名字查找**：比厂商直接解引用 `pch->ppp->dev` 重；本波以正确性优先，下一上板波次测量开销；如显著可后续加按会话缓存（需 RCU/注销失效设计）。
3. **handler 注册机制差异**（`pppoe_chan_ops+0x10` 回调 vs 我们的全局注册+notifier）：未在本波改动。
4. **板端归因证据不足**：Boot #13/B2S kprobe 未布设；rx2 相位 1 `efp_rx=0`。修复由官方二进制语义与修复前源码的“无条件消费”行为直接证明；下一波须以有效探针复核。
5. **厂商 MP 长度参数 3 字节余量**（`len-0x19` 对 IP 偏移 0x1c）已逐字镜像；所有读取仍在帧缓冲范围内（helper 的长度门与 IP 头读取上界 ≤ 帧尾），但属厂商怪癖，记录备查。
6. **厂商 frag 掩码怪癖**（raw LE `0xff1f`，非 `ntohs` 语义）已逐位镜像；若未来需要“更正确”的行为，必须作为新的 S-1 例外单独论证，不得顺手修改。
