# WP12D-E4：WireGuard genl 厂商 ABI 对齐（内核 #137）实施与验收笔记

- 执行者：Wave 13c-parallel 实现子代理（服务器侧；本波 `$K` 唯一构建者）
- 日期：2026-12-01（UTC；服务器本地 CST = UTC+8，构建时间戳 `Tue Dec  1 10:39:17 CST 2026`）
- 任务来源：本波任务书；权威设计 `$S/wg/wp12d_wg_genl_rea.md`
  （sha256 `8b524c9b12166be85b5184ff156eeaff8ec9c366453ef70bae97e3dba10cb3ef`，已复核）；
  证据清单 `$S/wg/SHA256SUMS.wp12d_wg`（本波 `sha256sum -c`：14/14 OK）
- 基线：#136（`Image.gz` `ecd69dbd…`、`vmlinux` `3100f541…`、`.config` `b6cf0635…`、
  `Module.symvers` `2eeaac34…`、`wireguard.ko` `615bdfe6…`）

路径缩写：
- `$K=/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev`
- `$S=/home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod/realdevice_merge/staging/wp12`
- `$T=/home/free/xg-040g-md/src/ponwrt/staging_dir/toolchain-aarch64_cortex-a53_gcc-14.4.0_musl`

**纪律声明（本波实际执行）**：未接触板卡（无 SSH 到 192.168.50.136、无串口/继电器、
无上电/断电/重启）；未执行任何 git 操作（R-09）；未触碰 `/srv/tftp`；未做 initrd/FIT
重打包；未读取或修改 `/home/free/real/wp11` 日志与 `$S/board9_wp12d`（并发板卡 agent
证据区）；未修改任何既有 `SHA256SUMS` 文件；未做 Windows 镜像同步（按任务书：
内核树源不入 fwdfast_kmod 镜像，staging 即记录）。构建仅在 `$K` 内进行。

---

## 0. 结论速览

| 项 | 结果 | 关键证据 |
|---|---|---|
| 补丁 | 4 文件、11 处 hunk，均可 `patch -p1` 正向应用、`-R` 反向回退 | `$S/kernel/E4-wireguard-ros-genl.patch`（275 行 / 9,855 B / `5bf20ddc…`）；正向/反向 dry-run rc=0 |
| device attr9（VRF） | policy 扩为 10 项、family `maxattr=9`、按厂商语义解析并落地 `bind_ifindex` | REA §2.1/§2.3/§2.5/§4.2/§7.2；G3 解码 |
| peer FLAGS bit3 | 接受掩码扩为 `0xf`，`(flags>>3)&1` 存入 `peer->routeros_flags` | REA §2.5/§3.4/§4.3/§7.2(b)；G3 解码 |
| UAPI | `include/uapi/linux/wireguard.h` 未改 | sha256 `f4358de6…`（与上游/基线一致） |
| 严格校验 | 未放宽（未用 `GENL_DONT_VALIDATE_STRICT`）；只扩 policy/mask | §7.2、§8 R4；G3 |
| 内核 #137 | 构建 rc=0；`.version`=137；banner `#137 SMP Tue Dec  1 10:39:17 CST 2026` | G1 |
| `Module.symvers` | 与 #136 **逐字节相同**（无新增导出） | G4 |
| `.config` | 与 #136 **逐字节相同** | G5 |
| `wireguard.ko` | 1,040,264 B / `b97e1b90…`（#136 为 1,035,880 B / `615bdfe6…`） | G3/G5 |
| 临时诊断 | 已按任务书编译进 `wireguard.ko`（`wg_ros:`），**板测一次后必须删除** | §2；`strings` 命中 |
| G1–G5 | 全部 **PASS** | §4 |

---

## 1. 补丁与逐 hunk 证据链

### 1.1 补丁文件与可回退性

| 项 | 值 |
|---|---|
| 路径 | `$S/kernel/E4-wireguard-ros-genl.patch` |
| 大小 / 行数 | 9,855 B / 275 行 |
| SHA-256 | `5bf20ddcfb941f82cebcdeadf00954e3043750357da731475367dfee6ed1ab3e` |
| 触及文件 | `drivers/net/wireguard/netlink.c`、`device.h`、`peer.h`、`socket.c`（共 4 个） |
| 正向应用（pristine 副本） | `cd /tmp/wp12d_e4_applytest && patch -p1 --dry-run < …` → 4 文件 `checking file` 全过，rc=0 |
| 反向应用（已打补丁的 `$K`） | `cd $K && patch -p1 -R --dry-run < …` → rc=0 |
| `.orig`/`.rej` | `$K/drivers/net/wireguard/` 下 0 个 |

生成方法：编辑前将 4 个原文件复制到 `/tmp/wp12d_e4_pristine/a/drivers/net/wireguard/`，
编辑后写入 `b/…` 与 `$K`，再 `cd /tmp/wp12d_e4_pristine && diff -ruN a b`；因此补丁
路径为 `a/…`/`b/…`，`patch -p1` 直接可用。编辑脚本对每条替换断言“恰好命中 1 次”，
全部通过（`EDIT_OK`）。

### 1.2 源文件哈希（编辑前 → 编辑后）

| 文件 | 编辑前（pristine #136） | 编辑后（#137 树） |
|---|---|---|
| `drivers/net/wireguard/netlink.c` | `9820ed788f16c2f900571d378d184cd2e284cdd95c37ff2445acf2050ab7856e` | `218c38db333166064c9b59e98ce352b9ad5df914a988d7eb455c7319a6b95c92` |
| `drivers/net/wireguard/device.h` | `c161c36776cd718ea7f9ff23db7648c836665769f0ba5b3ea8b9bf6aacd4e280` | `b01a21a118fc8b7634f8512a363344b4a7315235f741ccc5c9527523a33ff9ae` |
| `drivers/net/wireguard/peer.h` | `27bdbf7cda4116dda09f065655f6763bcb56036526f9d227a82d369d2951047f` | `aba7b14f860561b61b8d275d06d491c1b1d540bef685979a999df02d71656d86` |
| `drivers/net/wireguard/socket.c` | `2613d46210e7c7b9847d44d2503406b0741bcf1bf4bc9903bf6b1d46eeb25fba` | `dea22d72de3c7c4801872acbef3d721e6465f5a06cf68ea27cf354a33a997911` |

> 编辑前 `netlink.c`/`device.h`/`socket.c` 的哈希与 REA 文档 §4 所列上游参考值
> **完全一致**（`9820ed78…`/`c161c367…`/`2613d462…`），证明本波基线就是 REA 勘察
> 时的同一 6.18.60 源。

### 1.3 逐 hunk 说明（每条均注明 REA 依据）

#### H1 `device.h`：`struct wg_device` 增加 `int vrf_ifindex;`

- 位置：`wg->incoming_port` 之后（`device.h` 原第 54 行附近；patch hunk `@@ -54,6 +54,10 @@`）。
- 语义：0 = 不绑定；由 attr9 解析得到，线程化到 `set_port()`/`wg_socket_init()`。
- REA 依据：`$S/wg/wp12d_wg_genl_rea.md`
  - §2.5：vendor `wg_set_device`（`0x108b28`）把 attr9 解析结果存 `wg+0xa2`；
  - §7.3：“`struct wg_device` 增加 `int vrf_ifindex;`（kzalloc 零初始化，默认 0=不绑定）”。
- 设备分配为 `alloc_netdev`（netdev_priv 零初始化），默认值 0 成立。

#### H2 `netlink.c`：`WGDEVICE_A_VRF=9` 私有常量 + `device_policy` 扩为 10 项

- 位置：`device_policy` 定义处（原第 22 行；patch hunk `@@ -19,7 +19,15 @@` 与
  `@@ -27,13 +35,23 @@`）。
- 改动：
  - `#define WGDEVICE_A_VRF 9`（**不写入 UAPI 头**，仅 netlink.c 私有）；
  - `device_policy[WGDEVICE_A_MAX + 1]` → `device_policy[WGDEVICE_A_VRF + 1]`（10 项）；
  - 第 9 项 `{ .type = NLA_NUL_STRING, .len = IFNAMSIZ - 1 }`（即 len=15）。
- REA 依据：
  - §2.3 device policy 表 idx9：**type `0x0a`（NLA_NUL_STRING）、len 15**，厂商私有；
  - §2.1：vendor family `maxattr`（结构体 +0x1c）= **9**；
  - §4.2：6.18 `NL_VALIDATE_STRICT` 对 `type > maxtype` 返回 `-EINVAL`，导致整条设备
    SET 在进入 `wg_set_device` 前被丢弃；
  - §7.2(a)：明确“不新 UAPI、只在 netlink.c 定义私有常量”；
  - 原始字节：`$S/wg/rea_evidence/read_bytes_dev_policy_0x109c68.json`（Ghidra `0x109c68`）。
- 厂商函数：`wg_set_device` `0x108b28`；`lookup_interface` `0x108654`。

#### H3 `netlink.c`：`peer_policy` FLAGS 掩码放行 bit3

- 位置：原第 36 行（patch hunk `@@ -27,13 +35,23 @@`）。
- 改动：`NLA_POLICY_MASK(NLA_U32, __WGPEER_F_ALL)` →
  `NLA_POLICY_MASK(NLA_U32, __WGPEER_F_ALL | WGPEER_F_ROUTEROS)`；
  `#define WGPEER_F_ROUTEROS (1U << 3)`。
- REA 依据：
  - §2.5：vendor `set_peer`（`0x10878c`）把 `(flags >> 3) & 1` 存到 `peer+0xc0`；
  - §3.4：`net` peer SET 构造器 `0xd46e4` 在 `0xd4818–0xd4840` 处：
    `[peer+0x60]==0 → 0x2，否则 → 0xa`（`0xa = REPLACE_ALLOWEDIPS(0x2) | 0x8`）；
  - §4.3：6.18 `__WGPEER_F_ALL=0x7`，`nla_validate_mask()` 对 `value & ~mask`
    返回 `-EINVAL "reserved bit set"`；
  - §7.2(b)；汇编证据：`$S/wg/rea_evidence/rea_net_0xd46e4.json`。
- 未放宽其它校验：掩码只到 `0xf`，bit4 及以上仍被严格拒绝（§8 R4）。

#### H4 `netlink.c`：`set_port()` 扩展为 `(wg, port, vrf_ifindex)` 并按厂商语义处理

- 位置：原第 315–328 行（patch hunk `@@ -312,18 +330,32 @@`）。
- 改动与厂商对照（REA §2.5 第 3 点、§7.2(d)）：
  - 早退条件扩展为“端口 **且** VRF 都相同”；
  - 端口或 VRF 变化 → 清 peer endpoint src（`wg_socket_clear_peer_endpoint_src`）；
  - 设备未 up → 仅保存 `incoming_port` 与 `vrf_ifindex`；
  - 设备已 up 且 **VRF 变化** → 先 `wg_socket_reinit(wg, NULL, NULL)` 关闭旧 socket，
    再 `wg_socket_init(wg, port)`（对齐厂商 `0x108b28` 的
    `wg_socket_reinit(0,0) → wg_socket_init(port)` 顺序）；
  - 仅端口变化（VRF 不变）保持上游 6.18 原路径 `wg_socket_init(wg, port)`
    （其内部本就会 `wg_socket_reinit()` 换新 socket，语义等价，且避免不必要的
    “先关后开”空窗）。该等价性见 §8 偏差 D4。
- 设备 down 时保存的 `incoming_port` 会被 `device.c: wg_open()` 的
  `wg_socket_init(wg, wg->incoming_port)` 使用（已核对 6.18 `wg_open` 第 51 行）。

#### H5 `netlink.c`：`set_peer()` 保存厂商 bit3 到 `peer->routeros_flags`

- 位置：`WGPEER_F_REMOVE_ME` 分支之后、应用其余属性之前（原第 466 行附近；
  patch hunk `@@ -436,6 +468,13 @@`）。
- 改动：`peer->routeros_flags = (flags >> 3) & 1;`（厂商原式）。
- REA 依据：§2.5（`*(byte *)(plVar14 + 0xc0) = (flags >> 3) & 1;`）、§7.2(b)、§8 R2。
- 说明：厂商 433 函数语料中**未发现该字节的消费者**；本波只做“可表示”，不赋予
  数据面语义（任务书与 REA 一致的约束）。

#### H6 `netlink.c`：`wg_set_device()` 解析 attr9 并原子处理 port+VRF

- 位置：原第 537–545 行（patch hunk `@@ -537,9 +633,37 @@`）。
- 改动：
  - 触发条件从“仅有 `WGDEVICE_A_LISTEN_PORT`”扩为“LISTEN_PORT **或** VRF”；
  - 未带 LISTEN_PORT 时 `port = wg->incoming_port`；
  - attr9 存在时：`nla_strscpy()` 拷入 `char ifname[IFNAMSIZ]`；
    - 空串 → `vrf_ifindex = 0`；
    - 非空 → `dev_get_by_name(sock_net(skb->sk), ifname)`；找到取 `ifindex` 并
      `dev_put()`；**找不到也按 0 处理，不返回错误**；
  - 调 `set_port(wg, port, vrf_ifindex)`。
- REA 依据：
  - §2.5：厂商 attr9 语义“空串→0；非空→`dev_get_by_name`；找不到按 0 处理（不报错）”；
  - §7.2(c)：上述伪代码形态；
  - `net` 侧证据：`$S/wg/rea_evidence/rea_net_0xd45a4.json`（attr9 在
    `0xd4684/0xd4690` 处**无条件发送**，无 VRF 时为空串，长度 1）；
  - `sock_net(skb->sk)` 与上游 `lookup_interface()` 的既有用法一致（同一函数第 63/66 行），
    非新 API 假设。
- 安全/语义：空串与“找不到”都不报错，符合“net 无条件携带空 attr9”的常见路径（R3）。

#### H7 `netlink.c`：family `.maxattr = WGDEVICE_A_VRF`（9）

- 位置：`genl_family` 定义（原第 637 行；patch hunk `@@ -634,7 +758,11 @@`）。
- 改动：`.maxattr = WGDEVICE_A_MAX` → `WGDEVICE_A_VRF`；`name/version/resv_start_op/ops`
  全部不变（family 名 `"wireguard"`、version 1、GET/SET cmd 0/1、`resv_start_op=2`、
  `GENL_UNS_ADMIN_PERM`）。
- REA 依据：§2.1（vendor +0x1c=9）、§2.2（ops 2 项不变）、§4.2、§7.2(a)；
  原始字节：`$S/wg/rea_evidence/read_bytes_fam_wireguard_0x10aa08.json`。
- `genl_family_rcv_msg_attrs_parse()` 以 `family->maxattr` + `NL_VALIDATE_STRICT`
  解析（REA §4.2 引 `net/netlink/genetlink.c:923-951`），因此 attr9 现在合法，
  >9 仍被拒。

#### H8 `peer.h`：`struct wg_peer` 增加 `u8 routeros_flags;`

- 位置：`bool is_dead;` 之后（patch hunk `@@ -40,6 +40,12 @@`）。
- REA 依据：§2.5/§7.2(b)；**偏差 D1**：REA §7.3 的标题写作 “`device.h` / `socket.c`”，
  但 `struct wg_peer` 实际定义在 `peer.h`（已核对：`grep "struct wg_peer {"`
  命中 `drivers/net/wireguard/peer.h:37`），故字段加在 `peer.h`，语义不变。
- 结构体布局与厂商 `peer+0xc0` 的绝对偏移不同（内核版本/结构不同），无法也不应
  追求字节级同偏移；厂商消费者未发现（§8 R2）。

#### H9/H10 `socket.c`：两个 `udp_port_cfg` 初始化器增加 `.bind_ifindex`

- 位置：`wg_socket_init()` 的 `port4`（patch hunk `@@ -360,6 +360,11 @@`）与 `port6`
  （`@@ -367,6 +372,11 @@`）。
- 改动：`.bind_ifindex = wg->vrf_ifindex,`。
- 依据：
  - REA §2.5 第 4 点：vendor `wg_socket_init`（`0x1064b0`）把 `wg+0xa2` 写入
    `udp_port_cfg.bind_ifindex`；
  - REA §7.3：6.18 `udp_sock_create4/6` 已支持 `bind_ifindex`
    （`net/ipv4/udp_tunnel_core.c:23-24`、`net/ipv6/ip6_udp_tunnel.c:33-34`）；
  - 本波已核对 `$K/include/net/udp_tunnel.h`：字段名确为 **`int bind_ifindex;`**；
    `$K/net/ipv4/udp_tunnel_core.c` 与 `$K/net/ipv6/ip6_udp_tunnel.c` 均在
    `cfg->bind_ifindex` 非 0 时调用 `sock_bindtoindex(sk, …, true)`。REA 假设成立，
    无需其它改动。

### 1.4 明确未改动（与任务书第 3 条一致）

- family 名 `"wireguard"`、version 1、GET/SET cmd 0/1、ops flags；
- device attr 1–8 与 peer attr 1–10 全部布局与协议语义；
- `.resv_start_op = WG_CMD_SET_DEVICE + 1`（=2）；
- 全局严格校验：未设置 `GENL_DONT_VALIDATE_STRICT`，未放宽 `NL_VALIDATE_STRICT`；
- `include/uapi/linux/wireguard.h`：sha256 仍为
  `f4358de6b3645f6afd8f06011887598b4595254d5c2896630f1c11a8cec9cb0e`（版本内未改）。

---

## 2. 临时诊断（**下一整合波必须在板测一次后删除**）

### 2.1 位置与行为

- 位置：`netlink.c` 的 `wg_set_device()` 函数入口（`int ret;` 之后、
  `wg = lookup_interface(...)` 之前；patch hunk `@@ -502,10 +541,67 @@` 的前半段）。
- 标记注释：`/* TEMPORARY DIAGNOSTIC - remove after one board pass.`，并注明
  “not part of the vendor alignment”。
- 行为：每条 SET_DEVICE（进入 `wg_set_device` 即打印，**无论设备查找是否成功**）
  输出**一行** `wg_ros:` 前缀的 `pr_info`（peer 明细用 `pr_cont` 续行）：
  - `ifname=`（attr2，缺省 `<absent>`）；
  - `listen_port=`（attr6，缺省 `<absent>`）；
  - `vrf=`（attr9 字符串，缺省 `<absent>`；空串显示为空）；
  - 每个 peer 的 `peerN.flags=`（peer attr3；缺省 `<absent>`；最多 16 个，
    多余显示 `peer[more]`）。
- 设计目的（REA §8 Q1）：判定 `net` 的 peer 构造器走的是 **0x2** 还是 **0xa**
  分支，并确认设备级 attr9 实际到达内核。
- 已用 `strings` 确认编译进模块：
  - `6wireguard: wg_ros: SET ifname=%s listen_port=%u vrf=%s`
  - `6wireguard: wg_ros: SET ifname=%s listen_port=<absent> vrf=%s`

### 2.2 删除步骤（供 wp12e 整合者）

1. 板测一次并保存 `dmesg | grep wg_ros` 输出（回答 Q1 后）。
2. 在 `$K/drivers/net/wireguard/netlink.c` 中：
   - 删除从 `/* TEMPORARY DIAGNOSTIC - remove after one board pass.` 起，到
     `pr_cont("\n");` 后的闭合 `}` 为止的整个块；
   - 把函数开头的 `struct wg_device *wg;` 恢复为
     `struct wg_device *wg = lookup_interface(info->attrs, skb);`，
     并删除后面的 `wg = lookup_interface(info->attrs, skb);` 行。
3. 重新生成补丁/重建模块，验收：
   `grep -c "wg_ros\|TEMPORARY DIAGNOSTIC" $K/drivers/net/wireguard/netlink.c`
   必须为 **0**；`strings wireguard.ko | grep wg_ros` 必须为空。
4. 本波交付的 `E4-wireguard-ros-genl.patch` **包含**该诊断；删除动作是在其上叠加的
   后续修订（建议独立小 patch，便于回退追踪）。

---

## 3. 构建 #137 记录

### 3.1 构建命令（任务书指定）

```bash
export PATH=$T/bin:$PATH STAGING_DIR=$T
cd $K && make ARCH=arm64 CROSS_COMPILE=$T/bin/aarch64-openwrt-linux-musl- -j12 Image.gz modules
```

### 3.2 版本号机制说明（本波关键发现）

- `.version` 的递增发生在 `scripts/build-version`（由 `init/Makefile` 的
  `include/generated/utsversion.h` FORCE 规则触发）；而该规则只在
  **最终 vmlinux 链接**时被 `scripts/link-vmlinux.sh`（第 203 行
  `make -f scripts/Makefile.build obj=init init/version-timestamp.o`；第 77 行把
  `init/version-timestamp.o` 加入链接对象）执行。
- 本波只改 `=m` 的 wireguard 源码，**不会**使 vmlinux 的依赖变旧，故直接执行任务书
  命令时 vmlinux 不重链、`.version` 保持 136（attempt 1，仅重建模块）。
- 因此采用“触发现有内建源文件 mtime”的最小强制手段：`touch $K/init/version.c`
  （**内容不变**，前后 sha256 均为
  `94f91b9045f23a8824ae55cd117063521b9a0cf270409654c39ba181f4d2bc52`），
  使 `init/built-in.a → vmlinux.a → vmlinux.o → vmlinux.unstripped` 按正常
  kbuild 依赖链重链，最终由 `link-vmlinux.sh` 重新生成 `utsversion.h`
  （`.version` 136→137）并编译 `version-timestamp.o`。
- 过程留证：
  - attempt 1（仅模块）：`$S/kernel/build_k137_attempt1_modules_only.log`
    （10,116 B，`41b7ba37…`；`PRE=136 POST=136`，证明模块改动不触发 banner 步进）；
  - attempt 2（删除 utsversion 产物后仍 no-op）：`$S/kernel/build_k137_attempt2_noop.log`
    （242 B，`75e63e25…`；进一步证明 `version-timestamp.o` 不在 built-in.a 依赖链上）；
  - attempt 3（成功）：`$S/kernel/build_k137.log`（10,365 B / 152 行，`785ed4a9…`）。

### 3.3 构建结果

| 项 | 值 |
|---|---|
| `BUILD_START_UTC` / `PRE_VERSION` | `2026-12-01T02:39:12Z` / `136` |
| `MAKE_RC` | **0** |
| `BUILD_END_UTC` / `POST_VERSION` | `2026-12-01T02:39:27Z` / **`137`** |
| 日志错误 | `error:` 行 0；121 条 `WARNING:` 全部为既有的 `missing MODULE_DESCRIPTION()`（非本波引入） |
| 重编对象 | wireguard 全部 13 个 `CC [M]` + `LD [M] wireguard.ko`；vmlinux 全链重链（`UPD include/generated/utsversion.h`、`CC init/version-timestamp.o`、`OBJCOPY vmlinux`、`GZIP arch/arm64/boot/Image.gz`） |

### 3.4 启动 banner（决定性证据）

方法与 #136 笔记 §4.2 相同（`strings | grep` 会命中 `init/version.o` 的 weak 兜底串，
不可用）：

```text
linux_banner vaddr=0xffffffc080a390c0 file_off=0xa490c0 len=186
Linux version 6.18.60 (free@ubuntu) (aarch64-openwrt-linux-musl-gcc (OpenWrt GCC 14.4.0 toolchain-0336f60730) 14.4.0, GNU ld (GNU Binutils) 2.46.1) #137 SMP Tue Dec  1 10:39:17 CST 2026
```

`$K/init/version-timestamp.o` 的 `strings` 输出同一 `#137 SMP Tue Dec  1 10:39:17 CST 2026`
行，交叉一致。

---

## 4. 验收门 G1–G5

| 门 | 结论 | 证据摘要 |
|---|---|---|
| G1 banner/build | **PASS** | `.version`=`137`（`od -c` = `1 3 7 \n`）；banner `#137 SMP Tue Dec  1 10:39:17 CST 2026`；`MAKE_RC=0`；见 §3 |
| G2 xt 回归 | **PASS** | `mark_tg_reg` 仍 4 项：IPv4/IPv6 × (rev2 size8 `mark_tg`, rev3 size12 `mark_tg3`)，与 #136 **逐项一致**（含符号地址 `0xffffffc0825f21b0`） |
| G3 WG 策略解码 | **PASS** | `device_policy` 10 项（`0xa0` B），idx9 = `type 10(NUL_STRING) len 15`；`peer_policy` idx3 = `U32/MASK mask=0xf`；`genl_family` `name='wireguard' version=1 maxattr=9 n_ops=2 resv_start_op=2`；`wireguard.ko` 1,040,264 B / `b97e1b90…` |
| G4 Module.symvers | **PASS** | `2eeaac34098ca16e587da6a60f9b91784ede6e0b5da58d3e3df740452c515aac`，与 #136 **逐字节相同**（无新增/删除导出） |
| G5 产物哈希 | **PASS** | `.config` 仍 `b6cf0635…`；udp_tunnel/ip6_udp_tunnel/libcrypto 模块哈希与 #136 相同；Image.gz/vmlinux 因 `#137` 版本串/时间戳变化（System.map 哈希不变）；见 §5 |

### 4.1 G2 原始解码（`wp12d_decode_xt_regs.py`，复用既有脚本）

```text
SYMBOL mark_tg_reg addr=0xffffffc0825f21b0 size=0x200 entries=4
[0] name=MARK         rev=2 family=2(0x2) size=8 fn=0xffffffc080782bc0 <mark_tg>
[1] name=MARK         rev=3 family=2(0x2) size=12 fn=0xffffffc080782be4 <mark_tg3>
[2] name=MARK         rev=2 family=10(0xa) size=8 fn=0xffffffc080782bc0 <mark_tg>
[3] name=MARK         rev=3 family=10(0xa) size=12 fn=0xffffffc080782be4 <mark_tg3>
```

### 4.2 G3 原始解码（`wp12d_e4_decode_wg.py`，本波新增；readelf 符号表 + ELF 区段映射）

```text
MODULE $K/drivers/net/wireguard/wireguard.ko size=1040264 sha256=b97e1b90a9c0ca1a1e83783508910791eb63702fac8ed4b5c38ed9ac279decde
SYMBOL device_policy size=0xa0 (160 B) entries=10 section=.rodata file_off=0xb570
  [0] type=0(UNSPEC      ) validation=0(NONE    ) len=0
  [1] type=3(U32         ) validation=0(NONE    ) len=0
  [2] type=10(NUL_STRING  ) validation=0(NONE    ) len=15
  [3] type=11(BINARY      ) validation=1(RANGE   ) len=0
  [4] type=11(BINARY      ) validation=1(RANGE   ) len=0
  [5] type=3(U32         ) validation=5(MASK    ) len=0 mask=0x1
  [6] type=2(U16         ) validation=0(NONE    ) len=0
  [7] type=3(U32         ) validation=0(NONE    ) len=0
  [8] type=8(NESTED      ) validation=0(NONE    ) len=0
  [9] type=10(NUL_STRING  ) validation=0(NONE    ) len=15
SYMBOL peer_policy size=0xb0 (176 B) entries=11 section=.rodata file_off=0xb460
  [0] type=0(UNSPEC      ) validation=0(NONE    ) len=0
  [1] type=11(BINARY      ) validation=1(RANGE   ) len=0
  [2] type=11(BINARY      ) validation=1(RANGE   ) len=0
  [3] type=3(U32         ) validation=5(MASK    ) len=0 mask=0xf
  [4] type=11(BINARY      ) validation=3(MIN     ) len=0
  [5] type=2(U16         ) validation=0(NONE    ) len=0
  [6] type=11(BINARY      ) validation=1(RANGE   ) len=0
  [7] type=4(U64         ) validation=0(NONE    ) len=0
  [8] type=4(U64         ) validation=0(NONE    ) len=0
  [9] type=8(NESTED      ) validation=0(NONE    ) len=0
  [10] type=3(U32         ) validation=0(NONE    ) len=0
SYMBOL allowedip_policy size=0x50 (80 B) entries=5 section=.rodata file_off=0xb410
  [0] type=0(UNSPEC      ) validation=0(NONE    ) len=0
  [1] type=2(U16         ) validation=0(NONE    ) len=0
  [2] type=11(BINARY      ) validation=3(MIN     ) len=0
  [3] type=1(U8          ) validation=0(NONE    ) len=0
  [4] type=3(U32         ) validation=5(MASK    ) len=0 mask=0x1
SYMBOL genl_family name='wireguard' hdrsize=0 version=1 maxattr=9 n_ops=2 n_mcgrps=0 resv_start_op=2 section=.data..ro_after_init file_off=0x93048
  family raw[0:0x28]=00000000776972656775617264000000000000000100000009000000010200000002000000000000
```

原始字节交叉核对（`od`）：

```text
device_policy[9] @0xb600: 0a 00 0f 00 …   ; type=0x0a NUL_STRING, len=15
peer_policy[3]   @0xb490: 03 05 00 00 … 0f 00 00 00 … ; type=U32, MASK, mask=0xf
genl_family[0:0x28] @0x93048: "wireguard", version=1, maxattr=9, n_ops=2, resv=2
```

`readelf -sW` 符号尺寸（与解码互证）：

```text
199: 00000000000003a0   176 OBJECT  LOCAL  DEFAULT   12 peer_policy
201: 00000000000004b0   160 OBJECT  LOCAL  DEFAULT   12 device_policy
203: 0000000000000040   160 OBJECT  LOCAL  DEFAULT   43 genl_family
```

> 说明：预补丁 `device_policy` 为 `0x90`（9 项）、`peer_policy` mask=0x7、
> `genl_family.maxattr=8`（见 `/tmp/wp12d_e4_wg_decode_pre.txt` 与本波解码脚本
> 预检输出），因此上述 Post 值确由本补丁产生而非既有状态。

---

## 5. 产物哈希表（#136 → #137）

| 产物 | #136 | #137 | 变化说明 |
|---|---|---|---|
| `arch/arm64/boot/Image.gz` | 16,773,566 B / `ecd69dbd…` | 16,773,564 B / `2c0195554b3d6a9388b67aeb2b0204db4c38c4dd6d2a3ce566f2ffa017ce5f4b` | 仅因 `#137` banner/时间戳改变（gzip 流向差异 -2 B） |
| `arch/arm64/boot/Image` | 40,611,848 B / `2013e302…` | 40,611,848 B / `ac8293277d34ab39f6c18409579322173273702f52977bd8fed142095e6cae17` | 同上 |
| `vmlinux` | 110,118,208 B / `3100f541…` | 110,118,208 B / `255ee46d73cd776da722a7ef0c6cbd431ba9760e6a939ee0005f83c0c60ac2ee` | 同上（版本串/时间戳在 `.data`） |
| `System.map` | 2,448,382 B / `959d78e7…` | 2,448,382 B / `959d78e71276c543b7681ec0fd55570f8642a7c24602ae9933051e6b1ff1cc32` | **不变**（符号/地址未变，证明无符号面改动） |
| `.config` | 133,599 B / `b6cf0635c2c0633516a702e26b9508041294434a5521ff9c70a0b9291f737c61` | 同左（逐字节相同） | 本波无 config 变化 |
| `Module.symvers` | 543,731 B / `2eeaac34…` | 543,731 B / `2eeaac34098ca16e587da6a60f9b91784ede6e0b5da58d3e3df740452c515aac` | **逐字节相同**（无新增导出） |
| `drivers/net/wireguard/wireguard.ko` | 1,035,880 B / `615bdfe6f35272af8728cf736f36859e3464f0ccc824ca3528d935a3d5c6d25a` | **1,040,264 B / `b97e1b90a9c0ca1a1e83783508910791eb63702fac8ed4b5c38ed9ac279decde`** | 补丁源码变化；vermagic 仍 `6.18.60 SMP mod_unload aarch64` |
| `net/ipv4/udp_tunnel.ko` | 178,584 B / `7c568b8b…` | 178,584 B / `7c568b8b03e52af6dcdc1d4051786472c84678bb6941febdc6eb1ff22f13fbf7` | **不变**（未重编；wireguard 只消费其导出符号，无新增导出） |
| `net/ipv6/ip6_udp_tunnel.ko` | 83,168 B / `17e5a96b…` | 83,168 B / `17e5a96bea5f1d5b1c0ffd803948dacb833f758a67ea8762ebccb06bd6f2f9a6` | **不变** |
| `lib/crypto/libchacha20poly1305.ko` | 84,112 B / `81d1902d…` | 84,112 B / `81d1902de502324b8d915658fac4c11d2da10834802711b55668a3795bee01a0` | **不变** |
| `lib/crypto/libcurve25519.ko` | 274,216 B / `3dcb3525…` | 274,216 B / `3dcb3525819962c8350604deb9341582a13e46375d26be352ab1378f5d6f105e` | **不变** |

解释：
- `Image.gz`/`Image`/`vmlinux` 的变化完全由内核版本步进（`#137` 与构建时间戳）引起；
  `System.map`、`.config`、`Module.symvers` 哈希不变可证明 **无符号面/配置面改动**。
- `wireguard.ko` 增大 4,384 B：新增 attr9 policy 项、bit3 接纳/存储、VRF 解析与
  socket 绑定逻辑、临时诊断字符串；`vermagic` 不变，可被同一内核加载。
- `udp_tunnel` 两个模块未被重建：wireguard 的 `sock_bindtoindex` 语义在 6.18
  `udp_sock_create4/6` 既有实现中已是公开行为，本波未修改这两个模块或导出符号
  （与 G4 逐字节相同互证）。
- `gzip -t Image.gz` rc=0；解压尺寸 = `Image` 尺寸 40,611,848 B。

---

## 6. 回退说明

### 6.1 源码回退（已验证反向 dry-run rc=0）

```bash
cd $K
patch -p1 -R --dry-run < $S/kernel/E4-wireguard-ros-genl.patch   # 预检
patch -p1 -R        < $S/kernel/E4-wireguard-ros-genl.patch      # 实际回退
sha256sum drivers/net/wireguard/{netlink.c,device.h,peer.h,socket.c}
```

回退后哈希应恢复为 §1.2 “编辑前”列（`9820ed78…`/`c161c367…`/`27bdbf7c…`/`2613d462…`）。

### 6.2 构建回退

- 回退源码后重新执行 `make … Image.gz modules` 即得到内容等价于 #136 的内核；
  但 `.version` 会在下一次最终链接时再自增一次（#138），这是内核版本机制的固有
  行为，属于构建编号问题，不是代码回退失败。若必须回到与 #136 **逐字节一致**的
  镜像，请直接使用 #136 归档产物（`Image.gz` `ecd69dbd…`、`vmlinux` `3100f541…`）。
- 本波的 #137 产物保留在 `$K`，wp12e 如需 #136 镜像做 A/B，可用上述哈希核验归档。

### 6.3 不触碰项

回退不需要、也不得修改 `include/uapi/linux/wireguard.h`（本波从未改它）；
本波未产生 `.orig`/`.rej`；`/tmp/wp12d_e4_pristine/` 保留 pristine 副本供复核。

---

## 7. 自检

- [x] 补丁仅触及 4 个目标文件；`diff -ruN a b` 生成；`patch -p1` 正向/`-R` 反向均 rc=0。
- [x] `$K/drivers/net/wireguard/` 无 `.orig`/`.rej`（计数 0）。
- [x] 每个 hunk 的源码注释均引用 `$S/wg/wp12d_wg_genl_rea.md` 的节号/函数地址
      （§2.1/§2.3/§2.5/§3.4/§4.2/§4.3/§7.2/§7.3/§8；0x108b28/0x10878c/0x1064b0/
      0x109c68/0x109b68/0x10aa08；net 0xd45a4/0xd46e4）。
- [x] UAPI 未改：`include/uapi/linux/wireguard.h` = `f4358de6…`（与基线相同）。
- [x] `.config` 未改：`b6cf0635c2c0633516a702e26b9508041294434a5521ff9c70a0b9291f737c61`。
- [x] `Module.symvers` 未变：`2eeaac34…`（无新增导出）。
- [x] 严格校验未整体放宽（无 `GENL_DONT_VALIDATE_STRICT`；仅 policy/mask 扩展）。
- [x] G1–G5 全 PASS（§4）。
- [x] 未上板、未动串口/继电器、未 git、未写 `/srv/tftp`、未做 initrd/FIT。
- [x] 未读取/修改 `/home/free/real/wp11` 与 `$S/board9_wp12d`。
- [x] 未修改任何既有 `SHA256SUMS`；本波新建 `$S/kernel/SHA256SUMS.wp12d_e4`
      并 `sha256sum -c` 全 OK。
- [x] 未做 Windows 同步（按任务书：内核树源不入 fwdfast_kmod 镜像）。

---

## 8. 偏差与未决问题

| # | 类型 | 内容 | 处理 |
|---|---|---|---|
| D1 | 文档路径偏差 | REA §7.3 把 `struct wg_peer` 的字段写在 “`device.h`/`socket.c`” 标题下，实际结构体在 `peer.h` | 字段加在 `peer.h`（`grep` 已证 `struct wg_peer {` 位于 peer.h:37）；语义与 REA 一致 |
| D2 | 结构偏移 | 厂商 `peer+0xc0` 的绝对偏移无法在 6.18 `struct wg_peer` 上复现（结构体布局不同） | 以具名字段 `routeros_flags` 表示；语料无消费者（§8 R2），不赋予数据面语义 |
| D3 | 构建机制 | 仅 `=m` 改动不会触发 `.version` 步进；banner 版本由最终链接期 `link-vmlinux.sh` 生成 | 以 `touch init/version.c`（内容哈希不变）强制内建链重链；attempt 1/2 日志留证（§3.2） |
| D4 | 端口/VRF 原子性 | 厂商对“端口或 VRF 变化”都走 `reinit(0,0)→init`；本实现只在 VRF 变化时显式先 `reinit(NULL,NULL)`，端口单独变化沿用上游 `wg_socket_init()`（其内部同样换 socket） | 语义等价，且避免端口更新时的不必要空窗；测试门覆盖“改端口”与“改 VRF”两条路径 |
| D5 | 权限检查 | 未给 VRF 增加额外的 `CAP_NET_ADMIN` 检查（vendor 反编译未显示额外检查；ops 本身 `GENL_UNS_ADMIN_PERM`） | 严格按 REA spec，不自行扩展 |
| D6 | 未识别语义 | vendor bit3（peer+0xc0）无已知消费者 | 仅保存，注释与 §2 说明；若后续发现消费者再补 |
| O1 | 未决（板测） | REA §8 Q1：`net` peer 构造器实际走 `0x2` 还是 `0xa`；peer 路径 IFNAME 是否与内核名一致 | 本波诊断行将直接回答；板 agent 下一轮 `dmesg | grep wg_ros` |
| O2 | 未决（板测） | REA §8 Q2：RouterOS VRF 在本移植环境是否存在/命名 `vrf<id>`；空 VRF 路径优先验收 | 本实现空串/找不到均按 0 不报错，空 VRF 场景行为与基线一致 |
| O3 | 范围外 | `wglog` family 缺失（REA §2.6/§8 R6）仅影响日志/日志驱动重同步，不影响 SET 落地 | 本波不做；如后续需要另立小波 |

---

## 9. 给 wp12e 整合者的一句话

**可直接重建模块并对 #137 树打包 `wireguard.ko`（`b97e1b90…`）；首次板测保留
`wg_ros:` 诊断以回答 Q1（peer FLAGS 0x2/0xa 与 attr9 到达性），板测一次后按 §2.2
删除诊断再出最终镜像；`udp_tunnel`/`ip6_udp_tunnel`/`libcrypto` 模块沿用 #136 哈希，
无需重新打包。**

---

## 附录 A：本波 staging 产物（详见 `SHA256SUMS.wp12d_e4`）

| 文件 | 说明 |
|---|---|
| `$S/kernel/E4-wireguard-ros-genl.patch` | 可回退补丁（含临时诊断） |
| `$S/kernel/wp12d_e4_wg_notes.md` | 本文件 |
| `$S/kernel/build_k137.log` | #137 成功构建日志 |
| `$S/kernel/build_k137_attempt1_modules_only.log` | 尝试 1（仅模块，版本不步进） |
| `$S/kernel/build_k137_attempt2_noop.log` | 尝试 2（删除 utsversion 产物仍 no-op） |
| `$S/kernel/wp12d_e4_gates.txt` | G1–G5 完整命令与输出转录 |
| `$S/kernel/wp12d_e4_g1_banner.txt` | banner 解码输出 |
| `$S/kernel/wp12d_e4_g2_xt_regs.txt` | G2 mark_tg_reg 解码 |
| `$S/kernel/wp12d_e4_wg_decode_post.txt` | G3 wireguard.ko 解码 |
| `$S/kernel/wp12d_e4_decode_wg.py` | G3 解码脚本（readelf + ELF 区段映射） |
| `$S/kernel/wp12d_e4_read_banner.py` | banner 解码脚本（nm + PT_LOAD 映射） |

## 附录 B：REA 证据引用索引

- 设计文档：`$S/wg/wp12d_wg_genl_rea.md`（`8b524c9b…`）
  - §2.1 family 注册（`0x10aa08`，+0x18 version、+0x1c maxattr）
  - §2.3 device policy（`0x109c68`，10×16B，idx9 = 0x0a/15）
  - §2.5 `wg_set_device`（`0x108b28`）、`lookup_interface`（`0x108654`）、
    `set_peer`（`0x10878c`）、`wg_socket_init`（`0x1064b0`）
  - §3.3 `net` 设备 SET（`0xd45a4`：attr2/3/6/7/9，attr9 无条件）
  - §3.4 `net` peer SET（`0xd46e4`：flags `0x2`/`0xa` @ `0xd4818–0xd4840`）
  - §4.2/§4.3 严格校验拒绝机制；§7.2/§7.3 实施 spec；§8 R2/R3/R4、Q1/Q2
- 原始 JSON：`$S/wg/rea_evidence/`（13 个；`sha256sum -c` 全 OK）
