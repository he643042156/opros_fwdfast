# wp12s10 — IT-BR-02 修复设计与实施：官方 compact link 通知对齐（内核 S-1）

- 日期：2026-12-04（服务器 CST；实验窗口约 13:39–14:40 CST）
- 角色：服务端修复子 agent；**未接触板卡、未获取单飞锁、未写台账、未 git**
- 变量：`$R=/home/free/xg-040g-md/fwdfast_rea`；`$S=$R/work/fwdfast_kmod/realdevice_merge/staging/wp12`；`$K=$R/ros-kernel/linux-6.18.60-realdev`
- 权威输入：
  - 判别报告 `$S/partial_closure/wp12s10_itbr02_discriminator.md` sha256 `c02cb454ad2b141f452cfaf88c6fbc67f94ff9397318f903638e5effe92f2fac`
  - 根因报告 `$S/partial_closure/wp12s10_itbr02_vlan_addr_rea.md` sha256 `e2260eb5bea5a35d7ebf36c18803f1e3dd231c49c59f76d5477b0f3ca2f04ea6`
- 官方二进制（REA corpus，逐字节同一）：
  - `net` sha256 `fc7ab1e5a2ac23ad363a9239bd15ca71440932f12adda264653d894be9029c95`
  - `bridge2` sha256 `38870f2c054e1b476752a906e939d252795f7443a40af181091a6207a26d08a0`
  - `libumsg.so` sha256 `e8182610977e056e1328df4811cf35da2a3ad6e4b841c82069103cd919de5394`
- 官方 5.6.3 内核（参考行为 A/B）：
  - **7.26beta7 CHR 精确内核**（主证据）：`/home/free/xg-ros/qemu-xg/wp12s10-fix/chrkernel/BOOTAA64.EFI`（从 `m3b/artifacts/chr726-unpacked/p1.img` 的 `EFI/BOOT/BOOTAA64.EFI` 提取）sha256 `57e5555c7b9065093be64266021d870b73b5a1ab84a65e1daf645a1a26d275c3`，`Linux version 5.6.3 (gitlab-runner@cicd-a13.mt.lv) (gcc version 16.2.0 (GCC)) #2 SMP Thu Nov 19 12:30:17 EET 2026`
  - 7.23.8 arm64 内核（旁证）：`/home/free/ros-work/Image` sha256 `e94ea23a6f5dea91739ffdd75028c149fc74a891089f6eac9a3f3cd52ad07c19`（Linux 5.6.3 #2 SMP Oct 8 2026）
- 证据根：`$S/partial_closure/wp12s10_fix_evidence/`（本报告全部引用可复核；SHA256SUMS 见 §10）

---

## 0. 结论速览

1. **Stock post-up 事件已钉死**：官方 5.6.3 内核对 **RTM_NEWLINK 通知**发送 **156 B 私有 compact 记录**（`IFLA_ADDRESS`(10) + 定长 16 B `IFLA_IFNAME` + `IFLA attr 255`(92，含 88 B 载荷)），**不需要任何 ext-mask**。实测：**7.26beta7 CHR 精确内核**（`BOOTAA64.EFI`，Linux 5.6.3 #2 SMP 2026-11-19）在 QEMU 中 `lo up/down/up` 三次通知均为 `len=156 flags=0 attr1=(10,1)`；7.23.8 内核结果一致（§2.2）。DELLINK 使用同一通知构造函数（`rtmsg_ifinfo_build_skb`），我方 #141 实测 DELLINK 亦为 compact 且被 net 接受；但**5.6.3 的 DELLINK 未单独实测**，列待证 T-7。dump 则维持：无 `IFLA_EXT_MASK=0x80000000` 时标准属性（7.26 CHR 实测 1324 B；7.23.8 为 1356 B，设备集不同），带该 mask 时 compact 156 B。
2. **我方 #140 的真实分歧**：`bridge2` 的 post-up 设备 update **并未缺失**——同一条 916 B reply（`0xff0003=2`、`0xfe0001=4`、`0x10003=0x141`、`0x10005="br0"`）在 #140 上照常发出并被 `net` 收到；但内核发出的 RTM_NEWLINK 通知是**标准属性集**（1508/1876/1912/1920 B，首 attr 为 `IFLA_IFNAME` type 3），被 `net` 的 ifaces 严格解析器 `FUN_0002b62c` 直接丢弃（要求 `nlmsg_len==0x9c`、offset 0x22 type==1、0x2e==3、0x42==0xff）。于是 `Iface+0x2c` 的 link 位在 post-up reply 之前没有更新，`FUN_0002c458` 把 running `0x400` 算成 0，地址判 `"interface down"` → `I - INVALID`。E3 之所以治愈，只是因为其后的一次 compact dump（t≈6475）先把 Iface 更新为 UP，再靠同值 set 触发一次重算；根因不是“缺 post-up 事件”。
3. **D6 判定**：消息通道是**用户态 AF_UNIX `/ram/novasock`**（不是内核内部通道），动态 peer 的 CTRL 握手与消息投递都实测成功；但设备 update 是 **reply**（`isReply` 判 `0xff0003==2`），受 `net` 的 reply 关联与 sender 路径约束，独立 shim 无法稳定构成“合规的 post-up 重放”；且即便投递，重算仍依赖 shim 无法更新的 `Iface` running 位。故 **选项 B（用户态 shim 直接重放）不可行**，判 D6=否（就“可达治愈的合规重放”意义而言）。
4. **路线裁决：选项 B 被证据否定，改走内核 bridge2/rtnetlink 的 S-1 对等修复**。修复点不在 bridge2 的删建路径，而在 `net/core/rtnetlink.c` 的**通知构造**：官方 5.6.3 对通知无条件使用 compact 记录，我方（995 补丁）只覆盖了带 ext-mask 的 dump。最小补丁：`rtmsg_ifinfo_build_skb()` 调 `rtnl_fill_ifinfo()` 时把 `ext_filter_mask` 由 0 改为 `0x80000000u`（1 行 + 注释）。这与判别报告的“选项 B 推荐”相反，理由见 §4；证据优先（S-10）。
5. **QEMU 验证（#141）**：V0/V1/V2/V4/V5 全部自愈（地址无 `I`、桥 `R`、connected 路由、`ping 2/2 0% loss`，全部**未使用 E3**）；V2 连续 5 轮 5/5；合并回归 gate **0 FAIL**（C3 12/0、C19 37/0、C1 47/0、C2 11/0、C4 11/0、C5 9/0、P4 23/0、Q1 34/0）；模块以**同一 vermagic** 加载；无新增 Oops/panic/BUG（`dev_add_pack` WARN 为 #140 既有，非本次引入）；`Module.symvers` 已恢复为 `8d6da9db…`。
6. **已交付**：内核 `.version=141`、`Image.gz` `6b8e4630…`；FIT `xg-md-fwdfast-p0-wp12s10-itbr02-mem.itb` sha256 `64c259ae…`（kernel 成员 A0=B0=`6b8e4630…`，FDT/ramdisk 成员不变），已放置 `/srv/tftp/xg-md/`；Boot #42/#43 板级门文本见 §8。

---

## 1. 输入、基线与合规

| 项 | 值 / 路径 |
|---|---|
| 判别结论 | 官方 CHR 7.26beta7（5.6.3 内核）不复现；我方 #140 在 QEMU 上 V1/V2/V5 确定性失败 → 真实分歧（非官方行为） |
| 根因结论 | bridge2 值变化必重建桥；pre-up update 在 `IFF_UP` 前；post-up 重算是否有效未定（H-A/H-B） |
| 本波环境 | ax3lab；自己的 QEMU 实例：`wp12s10-fix/compat141`（#141）与 `wp12c19fix`（合并 gate），独立端口 21194/21122、10204/15414 |
| 板卡 | **未接触**；Boot #42/#43 归另一波次 |
| 官方二进制 | 未改动；仅新增/修改我方内核源码与新增用户态实验工具 |
| 台账 | `results.jsonl` 本波零写入 |
| git | 未提交 |

---

## 2. 步骤 1：stock post-up 事件钉死（决定性未知）

### 2.1 官方 bridge2 重建路径（REA，静态）

官方 `bridge2` 与 XG 镜像逐字节相同（`38870f2c…`）。值变化 `vlan-filtering` 触发全重建：

- `FUN_000339b8`（配置 apply）：live-path 条件含对象 `+0x68`（vlan-filtering）与配置 `+0x4c` 的比较；不等则 `FUN_0001e4d0(param_1)`（bridgeDisable）→`FUN_0001e858`→**`FUN_0001bc30(param_1,0,1)`**→`FUN_0001e150(param_1)`（bridgeEnable）→`FUN_0001c328`。证据：`$R/work/pseudocode_user/nova__bin__bridge2/functions/0x339b8.c:183-196,374-377`。
- `FUN_0001e4d0`→`FUN_0002b3c4`（`0x2b3c4.c:22-34`）：`kernelSetFlags(flags & ~0x41)` → `ioctl 0x89a1`（SIOCBRDELBR）→ `FUN_00039558`（给 net 发 update）。
- `FUN_0001e150`（bridgeEnable，`0x1e150.c:64,169-171`）：先 `FUN_0002bdb4(param_1+0xc)`，尾部再 `FUN_0001bc30(param_1,0,1)`、`FUN_0001bbf8`、`FUN_0001e0f8`。
- `FUN_0002bdb4`（`0x2bdb4.c:37,87,93,103,112`）：`ioctl 0x89a0` 建桥 → ifindex/MAC → **`FUN_00039558`（pre-up update，桥尚未 UP）** → `ioctl 14`（含 bit4 vlan-filtering）→ `FUN_0002b688`（`kernelSetFlags(flags|0x41)`，置 `IFF_UP|IFF_RUNNING`）。
- `FUN_0001bc30`（`0x1bc30.c:75,192`）：MAC 判定/自动 MAC；在分支中**再次 `FUN_00039558`**（post-up update）。此调用发生在 `FUN_0002bdb4` 返回之后，即**桥已 UP 之后**。
- `FUN_00039558`→`FUN_00036ee0` 组装，`nv::Handler::sendCmd`（`libumsg 0x44aa8`）→ `sendMessage`（`0x443f8`）→ `Looper::sendMessage`（`0x4f2c0`）→ `writeFlush`（`0x492d0`）→ `sendmsg` 到 **AF_UNIX `/ram/novasock`**。
- 实测 916 B 消息顶层属性（#140 抓包，`net_trace_bridge2_12_31.txt`）：`0xff0001=[0x14]`（to）、`0xff0002=[1]`（from，本进程 handler）、`0xff0003=2`、`0xfe0001=4`（net 设备对象 id）、`0x10002=0x18223`、`0x10003=0x141`、`0x10001=0xc`、`0x10005="br0"`、`0x1000a/0x10008` 嵌套消息。

### 2.2 官方 5.6.3 内核的实测行为（决定性）

用最小 initramfs（`nlprobe563.c`，静态 aarch64，PID1）在 QEMU `-M virt` 启动官方 5.6.3 内核，先监听 `RTMGRP_LINK`，再 `SIOCSIFFLAGS` 拉起/放下 `lo`，并对 dump 做三组对照。**主证据 = 7.26beta7 CHR 精确内核**（`BOOTAA64.EFI`，日志 `vendor726_probe.log`）；7.23.8 内核（`vendor563_probe.log`）旁证，结论一致。

| 场景 | 官方 5.6.3 实测 |
|---|---|
| `lo up` 通知 | `len=156 type=0x10 flags=0x0 fam=0 idx=1 ifflags=0x10049 attr1=(10,1)` |
| `lo down` 通知 | `len=156 ... ifflags=0x8 attr1=(10,1)` |
| `lo up` 再次 | `len=156 ... ifflags=0x10049 attr1=(10,1)` |
| RTM_GETLINK dump，无 ext-mask | `len=1324 flags=0x2 idx=1 attr1=(7,3)`（标准属性，IFLA_IFNAME 首；7.23.8 为 1356，设备集不同） |
| RTM_GETLINK dump，`IFLA_EXT_MASK=0x80000000` | `len=156 flags=0x2 idx=1 attr1=(10,1)`（compact） |
| net 的 28 B 请求（原样）打到官方内核 | `len=1324 flags=0x2 attr1=(7,3)`（标准；7.23.8 为 1356） |

结论：**官方 5.6.3 的 RTM_NEWLINK 通知无条件为 compact 156 B**（NEWLINK 为实测；DELLINK 走同一通知构造函数，未单独实测，列 T-7）；dump 仅在 ext-mask bit31 时 compact。这与 ros-fwd 既有结论（`1010-routeros-rtnl-compact-link.patch` 只覆盖 dump）互补，后者的参考运行抓到的正是 dump 侧（`/home/free/ros-fwd/artifacts/dbg_ref_rtnl.txt`）。本波首次把**通知侧**钉死。

### 2.3 我方 #140 的动态观测（差距定位）

证据：`net_trace_bridge2_12_31.txt`（bridge2，armstrace）、`net_trace_net_12_31.txt`（net，nvtrace）、`net_trace_e3_cure.txt`。

- bridge2 在重建后照常发送 916 B post-up reply（t≈2056/2255/2374，含批量 flush），to=`[0x14,0]`、from=`[1]`。
- net 收到标准 RTM_NEWLINK 通知（1508/1876/1912/1920 B，首 attr `IFLA_IFNAME` type 3）；其 ifaces 解析器 `FUN_0002b62c` 门控：
  - `if (*piVar14 != 0x9c) return;`（nlmsg_len 必须 156）
  - `if (*(short *)((int)piVar14 + 0x22) != 1) return;`（首 attr 必须是 `IFLA_ADDRESS`）
  - `*(short *)((int)piVar14 + 0x2e) != 3`、`*(short *)((int)piVar14 + 0x42) != 0xff`（IFNAME/attr255 布局）
  - 通过后：`*(uint *)(iface + 0x2c) = piVar14[6];`（ifi_flags）。
  证据：`$R/work/pseudocode_user/nova__bin__net/functions/0x2b62c.c:110-170`。
- 因此标准通知被全部丢弃。净效果：post-up reply 在 t≈4739 被 net 处理时，Iface 仍是 down；`FUN_0002c458`（`0x2c458.c`）只在 `device bit0 && iface+0x2c bit0` 时置 running `0x400`，于是 running=0；地址判定 `FUN_000510fc` 输出 `"interface down"` → `I`。
- 同一抓包中，net 自己的 compact dump 回复到 t≈6475 才更新 Iface（8 个 156 B 消息），晚于 reply；之后无新 reply，故地址永久 `I`。
- E3（同值 set）治愈路径：bridge2 走 live-path 再发一次 reply；此时净侧已因 dump 更新 Iface → 重算 running=1。E3 抓包中 net **没有** SIOCGIFFLAGS（`net_trace_e3_cure.txt`），证明不是 ioctl 刷新。

### 2.4 delta 表（stock vs 我方，逐事件）

| # | 事件 | stock（官方 5.6.3 内核 + 官方二进制） | 我方 #140（6.18.60 + 同一官方二进制） | 我方 #141（本修复） |
|---|---|---|---|---|
| 1 | 值变化 apply | `FUN_000339b8` 判重建；`FUN_0001e4d0`→`FUN_0001e150` | 同（同一 bridge2） | 同 |
| 2 | 删桥 | `FUN_0002b3c4`：清 UP/RUNNING、`0x89a1`、发 update | 同 | 同 |
| 3 | 建桥 | `FUN_0002bdb4`：`0x89a0`→pre-up update→`ioctl 14`→`IFF_UP|RUNNING` | 同 | 同 |
| 4 | post-up update | `FUN_0001bc30`→`FUN_00039558`（916 B reply） | **同，实测存在** | 同 |
| 5 | 内核 link 通知 | **compact 156 B**（NEWLINK 实测；DELLINK 同构造路径，未单独实测） | 标准 1508–1920 B（IFNAME 首） | **compact 156 B（本补丁）** |
| 6 | net ifaces 解析 | `FUN_0002b62c` 接受，Iface+0x2c=ifi_flags | 拒绝（长度/布局门控） | 接受 |
| 7 | net 设备 reply 重算 | 先有通知更新 → running=1 | 先 reply 后 dump → running=0 → `I` | running=1，地址有效 |
| 8 | E3 | 不需要 | 需要（症状级绕过） | 不需要（V0/V1/V2/V4/V5 均无 E3） |

---

## 3. 步骤 2：D6（用户态注入可行性）

### 3.1 通道 REA（不是内核内部通道）

- `nv::Looper::connectLoader`（`libumsg 0x4d840`）：`socket(1,1,0)`（AF_UNIX/SOCK_STREAM）→ `connect("/ram/novasock")`；或继承 fd3（`getsockname(3)` 判 family 1）。
- `Looper::writeMessage`（`0x4f05c`）/`writeFlush`（`0x492d0`）：帧 = 4 B 长度 + `nv::message::flatten` 载荷；`sendmsg` 到 loader。
- 消息路由：`0xff0001`=to 数组、`0xff0002`=from 数组；`Handler::sendMessage` 以本 handler id 填入 from；loader `FUN_0001cbe0`（`loader/functions/0x1cbe0.c`）按路径哈希查表、附加发送方凭证并前置发送方 id，再投递。
- loader 接受动态 peer（`FUN_00019e80`，无凭证检查），`FUN_0001de9c` case 5 处理 CTRL=5 并回 CTRL_READY（`0xff000d=8`）。

### 3.2 实测（自建 `nvshim`，静态 aarch64）

- 握手：发送 `0xff0001=[1]` + `0xff000d=5`，收到 `0xff000d=8` 的 CTRL_READY（实测 payload 解析；见 §0 第 3 条）。
- 注入：同一连接上发送最小设备 update（to=`[0x14,0]`、from=`[0,1]`、`0xfe0001=4`、`0x10002=0x18223`、`0x10003=0x141`、`0x10001=0xc`、`0x10005="br0"`）。loader 将其改写为 from=`[0x40d/0x40e,0,1]` 并投递；net 的 `recvmsg fd=3` 收到 68 B 帧（`injection_delivery.txt`）。
- 结果：地址不变（仍 `I`），net 的 fd1/fd2 无 “somebody is trying to update device…” 一类报错，shim 无回复。

### 3.3 判定：通道可达，但“合规重放”不可行

- `isReply`（`libumsg 0x45c44`）= `get(0xff0003,1)==2`；官方设备 update 正好 `0xff0003=2` → `Handler::handle`（`0x485cc`）走 **reply 关联**路径，而不是命令分发。
- 该 reply 是 net 对 bridge2 设备数据请求的应答；独立 shim 没有该请求上下文（request id / 待决回调），且 loader 会把 shim 的发送方身份前置到 from 路径。
- 更关键：即使 shim 的字节被 net 处理，重算仍依赖 net 的 `Iface+0x2c` running 位——shim 无法更新它；而根因恰是内核通知格式导致 Iface 未及时更新。
- **D6 结论：物理通道是用户态可达的（AF_UNIX），但以“独立 shim 重放官方 post-up update”达成治愈的路线不成立（否）**。这与判别报告对选项 B 的乐观前提相反，证据优先。

---

## 4. 步骤 3：路线裁决（证据决定）

| 选项 | 裁决 | 决定性事实 |
|---|---|---|
| A. 把 E3 正式化为官方序列 | 拒绝 | stock 不需要 E3（判别报告 Family-1） |
| B. 用户态 post-up 重放 shim | **否决** | D6：reply 关联 + sender 身份 + 依赖 Iface 状态（§3） |
| C. 内核 bridge2 删建路径改动 | 否决（非根因） | post-up reply 在 #140 已存在并被投递；缺的是内核通知格式（§2.3/2.4） |
| **D. 内核 rtnetlink compact 通知对等修复（S-1）** | **采用** | 官方 5.6.3 通知无条件 compact（实测）；我方通知标准被 net 拒绝；1 行补丁即可恢复官方时序 |
| E. 改官方二进制 | 排除 | 二进制红线 |

**与判别报告的差异（如实记录）**：判别报告推荐“选项 B（用户态 post-up 状态重放 shim）”，前提是 D6 可行；本波以 REA+动态实验证明 D6 不可行，且把根因从“post-up 事件缺失/竞争”精化为“内核 RTM_NEWLINK 通知格式与官方 5.6.3 不一致”。因此按 S-10“证据优先”改走内核 S-1 对等修复。这不是对判别结论的否定（stock 不复现、我方真实分歧仍成立），而是对其修复路径的修正。

---

## 5. 步骤 4：实现与 QEMU 验证

### 5.1 补丁（独立、可回退）

文件：`$S/wp12s10_itbr02_fix/build/0001-ros-compact-link-notify.patch`（亦存于证据根），sha256 `603e548e42a5baa91a085892b548e3dde3c7a514daa84dda9935280736a8be38`。

```diff
--- a/net/core/rtnetlink.c
+++ b/net/core/rtnetlink.c
@@ -4513,8 +4513,17 @@ struct sk_buff *rtmsg_ifinfo_build_skb(int type, struct net_device *dev,
 	else
 		portid = 0;
 
+	/*
+	 * RouterOS 5.6.3 emits every RTM_NEWLINK/RTM_DELLINK notification in
+	 * the private compact record (156 bytes: IFLA_ADDRESS + 16-byte
+	 * IFLA_IFNAME + attr 255/88B), unconditionally.  RouterOS net only
+	 * consumes that form; with standard attributes it never updates its
+	 * Iface link state, so an address recalc after a bridge re-creation
+	 * sees the bridge as down (IT-BR-02).  Verified live on the reference
+	 * 5.6.3 kernel: lo up/down notifications are 156-byte compact.
+	 */
 	err = rtnl_fill_ifinfo(skb, dev, dev_net(dev),
-			       type, portid, seq, change, 0, 0, event,
+			       type, portid, seq, change, 0, 0x80000000u, event,
 			       new_nsid, new_ifindex, -1, flags);
 	if (err < 0) {
 		/* -EMSGSIZE implies BUG in if_nlmsg_size() */
```

- 只影响 `rtmsg_ifinfo_build_skb()`（通知路径，`rtmsg_ifinfo_event` 唯一调用方）；dump 路径不变（无 mask 标准、带 mask compact），与官方 5.6.3 的实测门控一致。
- 往返验证：对当前文件反向应用补丁得 pre-patch `42b7617f…`，再正向应用得 `c412c9b8…`，与工作树逐字节相同（`patch_roundtrip.txt`）。当前 `net/core/rtnetlink.c` sha256 `c412c9b8d518bba9b7a78031204ce8e44f8446f0a003696d02e4284bf23d996c`。

### 5.2 构建（#141）

- 工具链：`/home/free/xg-040g-md/src/ponwrt/staging_dir/toolchain-aarch64_cortex-a53_gcc-14.4.0_musl`
- 命令：`make ARCH=arm64 CROSS_COMPILE=$T/bin/aarch64-openwrt-linux-musl- -j12 Image.gz`（只重建 Image，不重建模块）
- `.version`：140 → **141**；`UTS_RELEASE` 保持 `6.18.60`；模块 vermagic 不变（实测 #141 正常加载 `packet_hook`/`xt_misc`）。
- 产物（`kernel_state_k141.txt`）：
  - `Image.gz` `6b8e4630bafb55866d84892e691b968b6c369879eb8eee0c320da38231cae007`（17,210,142 B）
  - `Image` `b84e73683509b07b251a2dafc006f9ecbd3041b51f99deb63fce20ad161711ee`
  - `vmlinux` `a01b0c4e5d0ed92bee0da9dc0bedf16bb7dcaae1bc33552655f14651e013f3f7`
  - `System.map` `a8eefcee509a25fed1d583802ba6e4a2381e533c91bc062c8d471294acb07007`
  - `Module.symvers` **`8d6da9db5ce4ff59b5532d0db282842a2d023a1846e6c8a7a08d148c90476b7f`（构建后已恢复，与 #140 逐字节相同）**
  - 构建日志 `build_k141.log`（RC=0，无 error）
- 保护纪律：旧 `Image.gz` 与 `Module.symvers` 备份在 `Image.gz.k140`（`14d27265…`）与 `Module.symvers.k140`（`8d6da9db…`）。

### 5.3 QEMU 结果（自有实例，S-5）

实例：`wp12s10-fix/compat141`（#141 + wp12i initrd，端口 21194/21122），命令行序列**均无 E3**。机读证据：`qemu141_matrix.json`、`qemu141_v2_determinism.json`。

| 用例 | 序列要点 | 结果 |
|---|---|---|
| V0（板级同序） | 建桥 no→端口→set yes→VLAN→地址 | **PASS**（地址在、无 I、桥 R、DAc 路由、ping 2/2 0%） |
| V1（地址先行） | 建桥 no→端口→地址→set yes | **PASS** |
| V2（IT-BR-02 核心） | 建桥 no→端口→VLAN→set yes→地址 | **PASS** |
| V4（创建即 filtering=yes） | add … vlan-filtering=yes→端口→地址 | **PASS** |
| V5（等待+内核 flap+MTU） | V2 后 60 s；`ip link br0 down/up`；MTU 1400↔1500 | **PASS**（全程无 I） |
| V2 确定性 | 清理后重复 V2 ×5 | **5/5 PASS** |

- **compact 通知实证**：在 #141 上抓 net 的 netlink（`net_trace_141_notifications.txt`、`compact_notif_141_summary.txt`）：共 14 条 `RTM_NEWLINK/RTM_DELLINK len=156 flags=0 attr1type=1`，ifflags 含 `0x1043/0x11043`（UP），ifindex 19→20（重建）。
- **合并回归**：`wp12merge_gate.ko`（C3/C19/C1/C2/C4/C5/P4/Q1）在 #141 上 **0 FAIL**：C3 12/0、C19 37/0、C1 47/0、C2 11/0、C4 11/0、C5 9/0、P4 23/0、Q1 34/0（`qemu141_mergeqemu_console.log`）。
- **负对照**：#140 同序 V2 地址 `I`、无路由（本波 12:31 实测 + 判别报告 matrix2，`qemu140_compat_console.log`）。
- **无新 oops**：`dev_add_pack` WARN 在 #140 门日志中同样存在（既有，非本次引入）；#141 无 Oops/panic/BUG/soft-lockup。
- **工具兼容**：`ip -br link`、`ip -br addr show br0`（内核 inet 在）正常；`rtnlprobe` 的有 mask dump 仍 compact、标准请求 dump 仍标准（dump 路径未变）。

---

## 6. S-1 豁免条目（冻结层冲突向官方二进制对齐）

> 按 AGENT_RULES S-1：逐处证据 / 豁免理由 / 影响面 / 验证 / 独立可回退 patch。

- **条目**：`IT-BR-02-KERNEL-COMPACT-NOTIFY-20261204`
- **豁免理由**：官方 5.6.3 内核对 **RTM_NEWLINK/RTM_DELLINK 通知**无条件发送私有 compact 156 B 记录；我方 6.18.60（995 补丁只覆盖 ext-mask dump）发标准属性，官方 `net` 的 ifaces 解析器只接受 compact 形式，导致 `Iface+0x2c` 不更新、重建后的地址重算 running=0。为对齐官方二进制行为，允许修改冻结的通用 rtnetlink 通知路径。
- **证据**：官方 5.6.3 QEMU 实测（§2.2，`vendor563_probe.log`）；`net FUN_0002b62c` 门控（`0x2b62c.c`）；括号内 `FUN_0002c458`/`FUN_000510fc`；#140/#141 A/B（§5.3）。
- **影响面**：仅 `net/core/rtnetlink.c:rtmsg_ifinfo_build_skb()`；所有 RTM_NEWLINK/DELLINK 通知变为官方 compact 形式；dump 不变。板级生产消费者为 RouterOS 用户态（其预期即 compact）；我方只读工具在通知侧会看到 156 B 记录（与官方 5.6.3 相同）。
- **验证**：V0/V1/V2/V4/V5 PASS；V2 5/5；合并回归 0 FAIL；模块同 vermagic；`Module.symvers` 不变；无新 oops。
- **回退**：反向应用 `0001-ros-compact-link-notify.patch` → 重建 `Image.gz`；FIT 内核成员换回 `Image.gz.k140`（`14d27265…`），FDT/ramdisk 不变。

---

## 7. FIT 暂存与 G1 期望更新

- 构建目录：`$S/wp12s10_itbr02_fix/build/`
  - ITS：`xg-md-fwdfast-p0-wp12s10-itbr02-mem.its` sha256 `7a4306a72a1804e381f21db965ff7e359c9ef526635f0de38c100737fafd4d57`
  - ITB：`xg-md-fwdfast-p0-wp12s10-itbr02-mem.itb` sha256 **`64c259ae19ad69be694063251e153f1a15ae05fd9f206881d2993ba3cbd9a0d6`**（127,489,087 B）
  - 已放置：`/srv/tftp/xg-md/xg-md-fwdfast-p0-wp12s10-itbr02-mem.itb`（同一 sha256）
- 成员证明（`memberproof/sha.txt`）：
  - kernel A0=B0=`6b8e4630bafb55866d84892e691b968b6c369879eb8eee0c320da38231cae007`（新）
  - fdt A1=B1=`61c47d1d795671114a56c814cfc4c75f46567ffdaf395da9b7b7a4232caa60e2`（不变）
  - ramdisk A2=B2=`4df645fe25735e30981654636af96b97f42807a499eac8835eb82c4eb96354f3`（wp12c41 initrd，不变）
  - `mkimage -l` 与 `dumpimage -l` 输出逐字节相同（`fit/mkimage_l.txt` = `fit/dumpimage_l.txt`，sha `102f4bb4…`）
- G1 期望 delta（相对 Boot #41）：
  | 检查 | Boot #41（#140） | Boot #42/#43（#141） |
  |---|---|---|
  | banner | `6.18.60 #140` | **`6.18.60 #141`** |
  | FIT sha | `00663149…`（wp12c41） | **`64c259ae…`** |
  | kernel member | `14d27265…` | **`6b8e4630…`** |
  | fdt/ramdisk 成员 | `61c47d1d…` / `4df645fe…` | 不变 |
  | 18 模块 / `en7581_fp` / `switch` / bonding 成员 | 见 b41_g1 | **不变**（vermagic 与 Module.symvers 不变；QEMU 已实测 packet_hook/xt_misc/phy_helper/switch/wp12merge_gate 加载，其余 13 模块由板级 G1 复核） |
  | `write-sect 0/0`、无 unknown symbol/enoexec/oops/panic/OOM | 同 | 同 |
- 说明：`b41_g1.py` 中 `banner_kernel_140`/`compat_kernel_140` 需改为 `#141`，`b41_common.ITB_SHA` 需改为 `64c259ae…`；其余断言不变。Boot #42/#43 执行波次可按此更新。

---

## 8. 板级门文本（Boot #42/#43，供另一波次执行；本波未上板）

**前置**：TFTP `xg-md-fwdfast-p0-wp12s10-itbr02-mem.itb` sha256 `64c259ae…`；G1 期望按 §7 更新；单飞锁/串口兜底/RAM-only 照旧。

**官方 CLI 序列（无 E3）**：

```routeros
/interface print
/interface bridge add name=br-itbr02 protocol-mode=none vlan-filtering=no
/interface bridge port add bridge=br-itbr02 interface=lan2
/interface bridge vlan add bridge=br-itbr02 vlan-ids=100 tagged=lan2 untagged=br-itbr02
/interface bridge set [find name=br-itbr02] vlan-filtering=yes
/ip address add address=192.168.181.1/24 interface=br-itbr02
:delay 2s
/interface bridge print detail
/ip address print detail
/ip route print where dst-address=192.168.181.0/24
/ping 192.168.181.1 count=2
```

**期望**：桥 `R - RUNNING`；地址无 `I`；`DAc 192.168.181.0/24 gateway=br-itbr02`；ping 2/2、0% loss；**不得**出现任何第二次同值 `set vlan-filtering=yes`（无 E3）；桥 ifindex 因重建变化一次属预期。

**只读探针**：`ip -d link show br0`（UP/LOWER_UP、`vlan_filtering 1`）、`ip -br addr show br0`（inet 在）、`bridge vlan show`（VID 100）、`/log print`（无错误）、dmesg 扫描 `Oops|BUG:|panic|soft lockup`。注意：修复后 RTM_NEWLINK 通知为官方 compact 156 B，只读 netlink 监视器看到该形状属预期（与官方 5.6.3 相同）。

**边界**：lan4 管理口不入桥（按既有约定）；不 saveenv、不写 flash；断电 ≥30 s 与逐次台账照旧。

---

## 9. 待证（明确不可当结论）

| ID | 问题 | 现状 | 下一步 |
|---|---|---|---|
| T-1 | 官方 5.6.3 内核 compact 通知补丁的**源码级**形态 | 未获得官方内核核心源码；本波按实测行为逐字节对齐（156 B 布局/门控） | 若后续获得内核 GPL 源，可做源码级对照 |
| T-2 | 板级 Boot #42/#43 实测 | 未执行（另一波次） | 按 §8 执行并回填 |
| T-3 | 6.18 对 net 的 28 B RTM_GETLINK 畸形请求返回 compact（5.6.3 返回标准） | #140 既有，非本补丁引入；net 可接受 compact，未观察到副作用 | 板级只读观察其他 netlink 消费者；如需完全对齐另立条目 |
| T-4 | `0xff0007`/`0xff0006` 在 916 B reply 中的精确语义 | 未定；不影响修复与验收 | 需要时补 REA |
| T-5 | 板级 #136 的 V0 同序差异（判别报告 T-3） | 未变 | 板级波次 |
| T-6 | 非 RouterOS 用户态（若有）对 compact 通知的解析 | 板级未验证 | 只读探针 |
| T-7 | 官方 5.6.3 的 **DELLINK** 通知是否也为 compact | NEWLINK 已实测；DELLINK 未单独实测（按同一 `rtmsg_ifinfo_build_skb` 构造路径推断；#141 上 compact DELLINK 被 net 接受） | 如需，最小 initramfs 加载可删 link 类型模块后 rmmod 观测 |

---

## 10. 证据索引与 SHA256SUMS 自校验

根：`$S/partial_closure/wp12s10_fix_evidence/`。`SHA256SUMS` 覆盖本目录全部文件（含 `fit/`）与本报告；`sha256sum -c SHA256SUMS` 自校验通过（见收尾记录）。

| 证据 | 文件 |
|---|---|
| 官方 5.6.3 通知/dump 实测 | `vendor726_probe.log`（7.26beta7 CHR 精确内核，sha `bb1dae6e…`；内核 `BOOTAA64.EFI` sha `57e5555c…`）、`vendor563_probe.log`（7.23.8 旁证，sha `76f1a211…`）、`vendor563_probe.c`、`vendor563_mkcpio.py` |
| #140 bridge2/net 抓包 | `net_trace_bridge2_12_31.txt`、`net_trace_net_12_31.txt`、`net_trace_e3_cure.txt`、`qemu140_compat_console.log` |
| #141 compact 通知 | `net_trace_141_notifications.txt`、`compact_notif_141_summary.txt` |
| D6 注入 | `injection_delivery.txt` |
| 补丁/构建 | `0001-ros-compact-link-notify.patch`、`build_k141.log`、`kernel_state_k141.txt`、`patch_roundtrip.txt` |
| 旧产物备份 | `Image.gz.k140`、`Module.symvers.k140` |
| QEMU 矩阵 | `qemu141_matrix.json`、`qemu141_v2_determinism.json`、`qemu141_compat_console.log` |
| 合并回归 | `qemu141_mergeqemu_console.log`（RESULT 行） |
| FIT | `fit/xg-md-fwdfast-p0-wp12s10-itbr02-mem.its`、`fit/memberproof_sha.txt`、`fit/mkimage_l.txt`、`fit/dumpimage_l.txt` |

---

## 11. 合规、清理与收尾记录

- 仅服务器端；**未上板、未动串口/继电器/管理 CLI**；未写 `results.jsonl`；未 git；官方二进制未改。
- 本波自有 QEMU（已按精确 PID 停止并复核）：
  - `compat141`：QEMU PID 2994991、serial-hold 2994996 → `gone`；
  - `wp12c19fix`（合并 gate）：QEMU PID 2997674、serial-hold 2997679 → `gone`；
  - 复核 `ps -ef | grep -E 'wp12s10-fix|wp12c19fix|matrix141|determinism141|nvtrace|armstrace'` 为空；端口 21194/21122/10204/15414 无监听；socket 已删除。
  - 其他波次 QEMU/目录未触碰。
- 内核树状态：补丁已应用；`.version=141`；`Module.symvers` 已恢复（`8d6da9db…`）；旧 `Image.gz` 备份在证据根；FIT 已暂存 TFTP（新名，未覆盖既有镜像）。
- 收尾时间：2026-12-04 14:40 CST。
- 校验：`$S/partial_closure/SHA256SUMS.wp12s10_fix` 覆盖本报告 + `wp12s10_fix_evidence/` 全部证据文件；`sha256sum -c` → **28/28 OK，CHECK_RC=0**（清单内同时给出本报告的最终 sha256）。

（报告正文结束）
