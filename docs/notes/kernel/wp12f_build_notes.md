# WP12F：内核 #138（VRF/kprobes/FTRACE + F1/PPPoE/PPPIOCSMTU）构建笔记与阻塞报告

- 日期：2026-12-01（服务器本地 CST = UTC+8；构建窗口 16:31–16:35 CST）
- 角色：wp12f 集成子代理（服务器端；**未上板、未 git、未写 `/srv/tftp`**）
- 内核基线：`#137`（`Image.gz 2c019555…`）；本波产出 `#138`（`Image.gz d35d23db…`）
- 目标板：Nokia XG-040G-MD（Airoha EN7581 / AN7581 GSW）
- 免责：本文件中的哈希均为服务器实测；token 无占位符。
- 路径缩写：
  - `$R=/home/free/xg-040g-md/fwdfast_rea`
  - `$K=$R/ros-kernel/linux-6.18.60-realdev`
  - `$W=$R/work/fwdfast_kmod`
  - `$S=$W/realdevice_merge/staging/wp12`
  - `$T=/home/free/xg-040g-md/src/ponwrt/staging_dir/toolchain-aarch64_cortex-a53_gcc-14.4.0_musl`
  - `$B=/home/free/xg-ros/build`

---

## 0. 结论速览（STOP：打包前硬阻塞）

| 任务 | 状态 | 关键结果 |
|---|---|---|
| A 内核源码补丁 | **PASS** | 3 个独立可回退 patch；dry-run/apply/reverse 全部逐字节匹配；已应用 $K |
| B 内核配置 | **PASS** | 备份 `dotconfig_wp137_backup`（`b6cf0635…`）；四个特性启用；完整 diff 137 行，逐行可归因 |
| C 内核 #138 构建 | **PASS** | `BUILD_RC=0`；`.version=138`；banner `#138 SMP Tue Dec  1 16:35:37 CST 2026` |
| D1 banner | **PASS** | `linux_banner` 符号内容 = `#138` |
| D2 MARK rev3 回归 | **PASS** | `mark_tg_reg` 4 项：IPv4/IPv6 × (rev2 size8, rev3 size12) |
| D3 VRF 内建 | **PASS** | `CONFIG_NET_VRF=y`；vmlinux 含 `vrf_get_drvinfo`/`vrf_link_ops` 等活代码 |
| D4 kprobe 基建 | **PASS** | `CONFIG_KPROBES/FTRACE/KPROBE_EVENTS/TRACING=y`；`register_kprobe`/`trace_kprobe_create`/`tracefs_init` 在核 |
| D5 二进制解码 | **PASS** | pppoe.ko 接受 30/34 字节 + TCI@0x1e；xmit 0x8100 shim + l2mtu；ppp_generic 含 PPPIOCSMTU 分支体 |
| D6 Module.symvers | **PASS** | 新增 379 行、删除 0、变更 0（全部 `__SCK__tp_func_*` 等 TRACING 导出） |
| D7 WG/crypto/udp 逐字节 | **FAIL（设计性）** | 全部漂移；根因：`struct module` 0x2C0→0x4C0（TRACEPOINTS/TRACING/EVENT_TRACING/KPROBES + MODULES_TREE_LOOKUP），加 tracepoint 内联代码变化；内核加载器强制 size 相等，旧模块将被 `-ENOEXEC` 拒绝 |
| E 17 模块重建 | **构建 PASS / 验收 FAIL（设计性）** | clean 重建 17/17 `rc=0`、verify `overall: PASS`，但 **不可能逐字节相同**（全部 this_module 0x4C0）；未 clean 时 build_all 复用 #137 旧对象（0x2C0），是假字节一致 |
| F initrd wp12f | **未执行（阻塞）** | “恰 2 个 payload”方案不可行：initrd 内全部 6.18.60 模块为 #137 配置构建，在 #138 内核上会被逐模块拒绝 |
| G ITS/FIT/tftp | **未执行（阻塞）** | 未生成 `xg-md-fwdfast-p0-wp12f.itb`；`/srv/tftp` 零写入 |
| H staging | **完成（本文件）** | 证据、哈希、回滚、Boot #7 预检（延后）全部记录 |

**一句话**：A/B/C 与 D1–D6 全过；D7 暴露内核配置变更导致 `struct module` ABI 变化这一硬事实，使“仅替换 2 个 PPP payload、17 模块逐字节不变”的原计划无法产出可启动/可加载的 #138 镜像。按简报硬约束“gate 失败即停、保留可恢复、带证据报告”，本波在打包前停止；未生成 initrd/ITS/FIT，未写 tftp。

---

## 1. 纪律声明（本波实际执行）

- 未访问板卡：无 CLI/串口/继电器/上电/重启；`192.168.50.136` 未触碰。
- 未做任何 git 操作（R-09）。
- `$S/ppp/`、`$S/wg/` 权威 REA 文档只读；未修改其任何文件。
- `/srv/tftp`：零写入（含新文件）；受保护文件哈希前后一致（§9）。
- 内核构建仅本会话执行；未并发 `make`；构建前后关键对象哈希见 §3/§6。
- 模块源文件零改动：服务器 `$W` 与 Windows 镜像规范化 manifest 均为 197 文件、`09b86a3f…`（§8）。
- 诊断保留：`wg_ros:`、`SW_VLAN_*`、`TODO` 打印均未移除。

---

## 2. 预状态（构建前实测，只读）

| 对象 | 大小 (B) | SHA-256 |
|---|---:|---|
| `$K/arch/arm64/boot/Image.gz` (#137) | 16,773,564 | `2c0195554b3d6a9388b67aeb2b0204db4c38c4dd6d2a3ce566f2ffa017ce5f4b` |
| `$K/arch/arm64/boot/Image` | 40,611,848 | `ac8293277d34ab39f6c18409579322173273702f52977bd8fed142095e6cae17` |
| `$K/vmlinux` | 110,118,208 | `255ee46d73cd776da722a7ef0c6cbd431ba9760e6a939ee0005f83c0c60ac2ee` |
| `$K/.config` | 133,599 | `b6cf0635c2c0633516a702e26b9508041294434a5521ff9c70a0b9291f737c61` |
| `$K/Module.symvers` | 543,731 | `2eeaac34098ca16e587da6a60f9b91784ede6e0b5da58d3e3df740452c515aac` |
| `$K/.version` | 4 | 内容 `137` |
| `$K/drivers/net/wireguard/wireguard.ko` | 1,040,264 | `b97e1b90a9c0ca1a1e83783508910791eb63702fac8ed4b5c38ed9ac279decde` |
| `$K/net/ipv4/udp_tunnel.ko` | 178,584 | `7c568b8b03e52af6dcdc1d4051786472c84678bb6941febdc6eb1ff22f13fbf7` |
| `$K/net/ipv6/ip6_udp_tunnel.ko` | 83,168 | `17e5a96bea5f1d5b1c0ffd803948dacb833f758a67ea8762ebccb06bd6f2f9a6` |
| `$K/lib/crypto/libchacha20poly1305.ko` | 84,112 | `81d1902de502324b8d915658fac4c11d2da10834802711b55668a3795bee01a0` |
| `$K/lib/crypto/libcurve25519.ko` | 274,216 | `3dcb3525819962c8350604deb9341582a13e46375d26be352ab1378f5d6f105e` |
| 服务器/Windows `$W` 源 manifest（197 文件） | — | `09b86a3f80d9c59ce8d25b8d0b0267f9a70128dff218a43af87e39e6ae9770f6` |
| 权威文档 `wp12e_wg_route_rea.md` | 26,174 | `b8e68d55e55222046d4745027cf4359ffd24ec5dff227c3c1a0b7af91f48265b` |
| 权威文档 `wp12e_pppoe_rea.md` | 34,140 | `318c3b15433f99b12b4b106325d1a9484f756e9263f00bbcba4fcba942d2ff75` |
| 权威文档 `wp12e_baseline_exemptions.md` | 35,504 | `b4fafcc4519bc35e822588efdb056505940eb135ace895744d683dd118f03414` |

---

## 3. Task A：三个独立可回退源码补丁

### 3.1 补丁清单

| # | 补丁 | 大小 (B) | SHA-256 | 触及文件 |
|---|---|---:|---|---|
| A1/F1 | `$S/kernel/wp12f_f1_nexthop_vendor_flag.patch` | 2,562 | `45976628f4d5b6fdb7282cd581f82a7419b9619d96d43687a6ab65d3bdd4ebe2` | `net/ipv4/nexthop.c` |
| A2 | `$S/kernel/wp12f_pppoe_sockaddr.patch` | 6,724 | `203679a614c24044976b133223997af9c746551c8536309bcaca8dab51046861` | `drivers/net/ppp/pppoe.c`, `include/linux/if_pppox.h` |
| A3 | `$S/kernel/wp12f_pppgeneric_smtu.patch` | 3,097 | `6816923bcf3b01bd7c9ae201adda75ee7cfde8901a12d0d957b2087e7fbda7eb` | `drivers/net/ppp/ppp_generic.c`, `include/uapi/linux/ppp-ioctl.h` |

### 3.2 A1/F1 — 接受并剥离厂商 `RTNH_F_NO_OFFLOAD (0x40)`

- 权威：`$S/wg/wp12e_wg_route_rea.md` §5.1（sha `b8e68d55…`）。
- 证据链：vendor route `0x5551c:145-146` 置 0x40；官方 7.26 内核 `rtm_to_nh_config 0x6ca72c:120`（掩码 `0xffffffbb = ~0x44`）；GPL 7.25.1 patch `731319/736607`；6.18 `include/net/nexthop.h:20` 仅允许 `RTNH_F_ONLINK`，且 bit 64 被复用为内部 `RTNH_F_TRAP`（`rtnetlink.h:437`）。
- 实现（两处 hunk，含 REA 注释块 + `#define RTNH_F_NO_OFFLOAD 64`）：
  - 校验：`nhm->nh_flags & ~(NEXTHOP_VALID_USER_FLAGS | RTNH_F_NO_OFFLOAD)`；
  - 落库：`cfg->nh_flags = nhm->nh_flags & ~RTNH_F_NO_OFFLOAD;`
- 文件哈希：改前 `9ddc8b69…` → 改后 `90825530db81f6f2cbdcaba9542228e4f38dd53ba8ee76a7439bdca803135c82`。
- dry-run/apply/reverse：见 §3.5。

### 3.3 A2 — 34 字节 `sockaddr_pppox` + 802.1Q TCI 语义

- 权威：`$S/ppp/wp12e_pppoe_rea.md` §3.1/G0（sha `318c3b15…`）；部署 7.26beta7 厂商 `pppoe.ko` 为最终依据（GPL 5.6.3 头仍是 30 字节）：
  - `pppoe_connect 0x1010bc`：`sockaddr_len == 0x22`、`sa_protocol @ +2`、TCI 读自 `sockaddr+0x1e`；
  - `__pppoe_xmit 0x100b2c`：TCI 非 0 时插入 `0x8100+TCI+0x8864`，并做 l2mtu 检查；
  - `pppoe_rcv_core 0x100d08`：`PACKET_OTHERHOST` 仅在 `skb->vlan_tci & 0xfff` 非 0 且等于会话 TCI 时接受，随后清 `pkt_type`/`vlan_present`；
  - `pppoe_rcv 0x100dd8`：无早期 OTHERHOST 丢弃（6.18 上游有，需移除才能让上述语义可达）。
- 实现：
  - 连接长度：同时接受 `sizeof(struct sockaddr_pppox)`（30）与 `+4`（34）；仅 34 时用 `memcpy` 从 `uservaddr+30` 读 4 字节 TCI；
  - 结构：在 `struct pppox_sock` **末尾追加** `u32 vlan_tci`（不移动任何既有字段偏移，保护 `pppox.ko`/`pppoefp.ko`）；
  - 发送：`skb_cow_head` 增加 4 字节余量；TCI 非 0 时 `__skb_push(4)` 写 `[TCI][0x8864]`，`skb->protocol = cpu_to_be16(ETH_P_8021Q)`，`dev_hard_header(..., ETH_P_8021Q, ...)`；随后按厂商阈值 `dev->l2mtu + ETH_HLEN (+4)` 守卫；
  - 接收：`pppoe_rcv_core` 顶部实现厂商 OTHERHOST/VLAN 匹配后清 `vlan_all`（6.18 presence 即 `vlan_all != 0`，属强制偏差、已在注释记录）；
  - `pppoe_rcv` 移除早期 OTHERHOST 丢弃（部署二进制 `0x100dd8` 无此检查）。
- 文件哈希：`pppoe.c` 改前 `04e0c00c…` → 改后 `d6318ee19f0ee1c30e203a3ad957533e5f035155cc3746b0392a58e36a742f0f`；`if_pppox.h` 改前 `6736c3e8…` → 改后 `c9ca516c9a44807dcfb2e588c243a15d96b5e44371f13918ddd7943a07496fdb`。

### 3.4 A3 — 移植 `PPPIOCSMTU (0x40047433)`

- 权威：`$S/ppp/wp12e_pppoe_rea.md` §3.2 + `rea_evidence/13_vendor_ppp_generic_patch.txt`。
- 实现：`include/uapi/linux/ppp-ioctl.h` 增 `#define PPPIOCSMTU _IOW('t', 51, int)`；`struct ppp` 增 `int chan_min_mtu`；`ppp_dev_configure()` 初始化为 `PPP_MRU`；`ppp_ioctl()` CHANNEL 分支新增 case（`down_read(chan_sem)` → `chan->mtu` 条件更新 → `pch->ppp` 存在时 `ppp_lock` 下调 `chan_min_mtu`）。
- 文件哈希：`ppp_generic.c` 改前 `ec0d066b…` → 改后 `3fa02fb99ca4f9d2f89ef8897598934720b02ae29c2c648d7b6e119b849e457f`；`ppp-ioctl.h` 改前 `92983e66…` → 改后 `097c6aed3240b6d98d146d26e2ebc7b0b85fbb9fee76df097752a5a85933c787`。

### 3.5 dry-run / apply / reverse 证明（独立、逐字节）

每个补丁在 `/tmp/wp12f_patchtest`（pristine 副本）上独立执行：

```text
-- dry-run wp12f_f1_nexthop_vendor_flag.patch
checking file net/ipv4/nexthop.c
APPLY-MATCH net/ipv4/nexthop.c
REVERSE-MATCH net/ipv4/nexthop.c
-- dry-run wp12f_pppoe_sockaddr.patch
checking file drivers/net/ppp/pppoe.c
checking file include/linux/if_pppox.h
APPLY-MATCH drivers/net/ppp/pppoe.c
APPLY-MATCH include/linux/if_pppox.h
REVERSE-MATCH drivers/net/ppp/pppoe.c
REVERSE-MATCH include/linux/if_pppox.h
-- dry-run wp12f_pppgeneric_smtu.patch
checking file drivers/net/ppp/ppp_generic.c
checking file include/uapi/linux/ppp-ioctl.h
APPLY-MATCH drivers/net/ppp/ppp_generic.c
APPLY-MATCH include/uapi/linux/ppp-ioctl.h
REVERSE-MATCH drivers/net/ppp/ppp_generic.c
REVERSE-MATCH include/uapi/linux/ppp-ioctl.h
```

应用后 `$K` 文件哈希与 `/tmp/wp12f_mod` 完全一致（`90825530…`/`d6318ee1…`/`3fa02fb9…`/`c9ca516c…`/`097c6aed…`）。在 `$K` 中 `patch -p1 -R --dry-run` 三个补丁亦全部通过（§10 回滚）。

---

## 4. Task B：内核配置（`CONFIG_NET_VRF/KPROBES/FTRACE/KPROBE_EVENTS`）

- 备份：`$S/kernel/dotconfig_wp137_backup`，133,599 B，`b6cf0635c2c0633516a702e26b9508041294434a5521ff9c70a0b9291f737c61`（= #137 实测值）。
- 新配置：`$S/kernel/dotconfig_wp12f`，135,052 B，`7c5050306fa792d1ba1e61dc566f210c104f33a8ad6feae6d527977f2613da98`。
- 完整 diff：`$S/kernel/wp12f_config.diff`，4,171 B / 137 行，`0b9c387a2365868ce82ee21f2cbfb96f7b104a68982e91d467d8d5eb622755b6`。
- 命令：`scripts/config --enable NET_VRF --enable KPROBES --enable FTRACE --enable KPROBE_EVENTS` + `make … olddefconfig`（整树重编前 `SYNC include/config/auto.conf.cmd` 正常）。
- **diff 全量归因**（无意外项）：
  1. 直接目标：`CONFIG_KPROBES=y`、`CONFIG_NET_VRF=y`、`CONFIG_FTRACE=y`、`CONFIG_KPROBE_EVENTS=y`。
  2. `KPROBE_EVENTS` 依赖/选择：`CONFIG_TRACING=y`、`CONFIG_EVENT_TRACING=y`、`CONFIG_TRACEPOINTS=y`、`CONFIG_RING_BUFFER=y`、`CONFIG_NOP_TRACER=y`、`CONFIG_BINARY_PRINTF=y`、`CONFIG_TRACE_CLOCK=y`、`CONFIG_CONTEXT_SWITCH_TRACER=y`、`CONFIG_STACKTRACE=y`、`CONFIG_PROBE_EVENTS=y`、`CONFIG_DYNAMIC_EVENTS=y`、`CONFIG_NEED_TASKS_RCU=y`、`CONFIG_KRETPROBES=y`（KPROBES 默认）、`CONFIG_EPROBE_EVENTS=y`（TRACING 下默认 y）。
  3. `MODULES_TREE_LOOKUP`：`def_bool y depends on PERF_EVENTS || TRACING || CFI`，因 `TRACING=y` 而变 y（**这是 struct module 增大的主因之一**）。
  4. FTRACE 菜单默认：`CONFIG_TRACEFS_AUTOMOUNT_DEPRECATED=y`、`CONFIG_BRANCH_PROFILE_NONE=y`。
  5. 新可见但保持关闭的默认项（不改变能力）：`NET_DROP_MONITOR`（依赖 `INET && TRACEPOINTS`）、`TRACE_MMIO_ACCESS`、`DEBUG_PAGE_REF`、`DEBUG_CGROUP_REF`、`FUNCTION_ERROR_INJECTION`，以及 FTRACE 子菜单 `BOOTTIME_TRACING/FUNCTION_TRACER/STACK_TRACER/IRQSOFF_TRACER/SCHED_TRACER/HWLAT_TRACER/OSNOISE_TRACER/TIMERLAT_TRACER/ENABLE_DEFAULT_TRACERS/FTRACE_SYSCALLS/TRACER_SNAPSHOT/PROFILE_ANNOTATED_BRANCHES/BLK_DEV_IO_TRACE/SYNTH_EVENTS/USER_EVENTS/HIST_TRIGGERS/TRACE_EVENT_INJECT/TRACEPOINT_BENCHMARK/RING_BUFFER_BENCHMARK/TRACE_EVAL_MAP_FILE/RING_BUFFER_STARTUP_TEST/RING_BUFFER_VALIDATE_TIME_DELTAS/PREEMPTIRQ_DELAY_TEST/KPROBE_EVENT_GEN_TEST/RV`。
- **关键保持关闭**：`# CONFIG_FUNCTION_TRACER is not set`（避免 `-pg` 全树/模块插桩）、`# CONFIG_PERF_EVENTS is not set`（H1 走 tracefs kprobe_events，不需要 perf）。

---

## 5. Task C：内核 #138 构建记录

- 命令：`export PATH=$T/bin:$PATH STAGING_DIR=$T; make ARCH=arm64 CROSS_COMPILE=$T/bin/aarch64-openwrt-linux-musl- -j12 Image.gz modules`
- 起止：`2026-12-01T08:31:09Z` → `2026-12-01T08:35:51Z`（CST 16:31:09–16:35:51），`BUILD_RC=0`。
- 日志：`$S/evidence/wp12f_build_k138.log`，94,317 B，`0eb0f74256aea96792f37b5b4aad35fb73d595f649219165ba7a86e466b7c68d`；`error:` 计数 0。
- 编译告警：仅既有的 `no previous prototype for 'ppp_start_xmit'/'pppoe_xmit'`（与 #137 同类，非本波引入）及既有 modpost `missing MODULE_DESCRIPTION` 类。

### 5.1 #138 产物与哈希

| 对象 | 大小 (B) | SHA-256 |
|---|---:|---|
| `$K/arch/arm64/boot/Image.gz` | **17,210,413** | **`d35d23db68f8af8a8cffe4fb5cebb52effd9ff51e5086dce31e69008738d4781`** |
| `$K/arch/arm64/boot/Image` | 42,084,360 | `2537db55b15053dd6ba9d640d4d5618bc198cf84e9bb2ec12dca04e8c9553a74` |
| `$K/vmlinux` | 116,451,888 | `5b81aa2f7e129d07d22c3f5961c2d0a423930f5853598e51053acf1bf0c41058` |
| `$K/.config` | 135,052 | `7c5050306fa792d1ba1e61dc566f210c104f33a8ad6feae6d527977f2613da98` |
| `$K/Module.symvers` | 567,990 | `8d6da9db5ce4ff59b5532d0db282842a2d023a1846e6c8a7a08d148c90476b7f` |
| `$K/System.map` | 3,015,549 | `4aa03c1dee5b6264fedf68c823e27568480097089e3a8827909cf12395c7a1e8` |
| `$K/.version` | — | 内容 `138` |

### 5.2 banner（D1，以 `linux_banner` 符号为准）

`$S/evidence/wp12f_banner.txt`（`8e5677409d00a785a15097a9fb972e923cdcb85bff0fcc18567818fdd8901aa5`）：

```text
linux_banner vaddr=0xffffffc080ad6830 file_off=0xae6830 len=186
Linux version 6.18.60 (free@ubuntu) (aarch64-openwrt-linux-musl-gcc (OpenWrt GCC 14.4.0 toolchain-0336f60730) 14.4.0, GNU ld (GNU Binutils) 2.46.1) #138 SMP Tue Dec  1 16:35:37 CST 2026
```

（`strings vmlinux | grep -m1 "Linux version"` 仍先命中 `init/version.o` weak 兜底串，属已知假象，见 wp12d_k136_build_notes §4.2。）

---

## 6. Task D：内核门

### D1 banner — **PASS**（见 §5.2）

### D2 `mark_tg_reg` 回归 — **PASS**

`$S/evidence/wp12f_xt_regs_decode.txt`（`913e8460c9f2c57847f3a802a96009c99bb6a1b580ce3ab30469033c5892d97c`）：

```text
SYMBOL mark_tg_reg addr=0xffffffc0826e2370 size=0x200 entries=4
[0] name=MARK rev=2 family=2(0x2)  size=8  fn=0xffffffc08080aba0 <mark_tg>
[1] name=MARK rev=3 family=2(0x2)  size=12 fn=0xffffffc08080abc4 <mark_tg3>
[2] name=MARK rev=2 family=10(0xa) size=8  fn=0xffffffc08080aba0 <mark_tg>
[3] name=MARK rev=3 family=10(0xa) size=12 fn=0xffffffc08080abc4 <mark_tg3>
```

4 项 = IPv4/IPv6 × (rev2 size8, rev3 size12)，与 #135/#136/#137 解码结构逐项一致（地址因重编偏移，属预期）。

### D3 VRF 内建 — **PASS**

- `CONFIG_NET_VRF=y`、`CONFIG_NET_L3_MASTER_DEV=y`。
- `$S/evidence/wp12f_vrf_symbols.txt`（`cc0012227f602d7bafee520acf9725d03232ec39ec2f88a6982b9630592ed305`）含活代码：`vrf_get_drvinfo`、`vrf_add_slave`、`vrf_del_slave`、`vrf_dev_init`、`vrf_link_ops`、`vrf_ethtool_ops`、`vrf_fib_rule`、`vrf_l3_rcv`、`vrf_xmit` 系列等。

### D4 kprobe 基建 — **PASS**

- `CONFIG_KPROBES=y`、`CONFIG_FTRACE=y`、`CONFIG_KPROBE_EVENTS=y`、`CONFIG_TRACING=y`、`CONFIG_DYNAMIC_EVENTS=y`、`CONFIG_PROBE_EVENTS=y`；`CONFIG_PERF_EVENTS` 未开。
- `$S/evidence/wp12f_kprobe_symbols.txt`（`82d018635cf016863af0f873159b221e894d30568572a16d45b13cf05710a138`）：`register_kprobe`、`register_kretprobe`、`unregister_kprobe`、`kprobe_fault_handler`、`trace_kprobe_create`、`tracefs_init`。
- tracefs 由 `CONFIG_TRACING` 构建（`fs/Makefile:119 obj-$(CONFIG_TRACING) += tracefs/`；本树无独立 TRACEFS 配置项）。
- **板上 Boot #7（或后续镜像）应验证**：`mount -t tracefs tracefs /sys/kernel/tracing` 后存在 `/sys/kernel/tracing/kprobe_events`，且 `grep register_kprobe /proc/kallsyms` 有符号。

### D5 二进制解码 — **PASS**

`$S/evidence/wp12f_d5_decode_final.txt`（`b4487a4d22a2c21dbb74cc0bef4cc800b5721cec43827198b92f979829256a18`）+ 三份反汇编摘录：

| 文件 | SHA-256 |
|---|---|
| `wp12f_d5_pppoe_connect.txt` | `87d9bab9a700488468a84d1ee64a33519238fcb35fabfed1a73c6cdea4d121c0` |
| `wp12f_d5_pppoe_xmit.txt` | `802fdb9a9e242dccd14bafe3faab35934065237ddb67df4971eeef2b383cca2f` |
| `wp12f_d5_pppg_smtu.txt` | `c994cabc3a8be7353a906ba5e328bbd153c9810228bf84ab3ca48383dc565d97` |

- `pppoe.ko`（227,960 B / `ce3d4ff705beab88fd8070d6180abd7a83dd7eaaa112b5584a40bfd140732ce4`）：
  - `pppoe_connect`：`17d8 sub w0,w20,#0x1e; 17dc tst w0,#0xfffffffb; b.ne reject` ⇒ 仅接受 `len∈{0x1e,0x22}`（编译器把 34 折叠为 bit2，非字面 `#0x22`）；
  - `1834 cmp w20,#0x1e; 1838 b.eq; 183c ldur w24,[x21,#30]; 1844 str w24,[x19,#924]` ⇒ 34 字节时从 `sockaddr+0x1e` 读 TCI 存入 `po->vlan_tci`（本布局偏移 0x39c）；
  - `__pppoe_xmit.isra.0`：`a70 ldr w0,[x21,#924]; cbz`；`a7c mov w4,#0x81; a88 strh w4,[x19,#184]`（`skb->protocol=htons(0x8100)`）；`a9c sturh 0x6488`、`aa0 rev16; aa4 sturh`（TCI）；`acc mov w2,#0xffff8100`（`dev_hard_header(...,ETH_P_8021Q,...)`）；`ad4 ldr w0,[x20,#60]`（`dev->l2mtu`）+`0xe`(+4 if tagged) 比较后丢弃。
- `ppp_generic.ko`（555,888 B / `f3d54a6b3fdff65a0e78ac0f387fa8129de47c360863ab4841a254aa31a90207`）：
  - CHANNEL 分派 `5898 sub w0,w0,#0x9`（`w0=0x4004743c`）⇒ 比较 `cmd == 0x40047433`，命中 `62f8`；
  - case body：`down_read(&pch->chan_sem)`、`chan=pch->chan`、`chan->mtu` 条件写、`pch->ppp`、`ppp_lock`、`ppp->chan_min_mtu`（本布局 ppp+0x94）下调、`err=0`；`chan==NULL` 走 `-ENOTTY`。

### D6 Module.symvers — **PASS**

- 基线：`/tmp` 快照 + `$S/evidence/wp12f_Module.symvers_wp137`（543,731 B / `2eeaac34…`，= #137）。
- 新：`$S/evidence/wp12f_Module.symvers_k138`（567,990 B / `8d6da9db…`）。
- 对比：`$S/evidence/wp12f_symvers_diff.txt`（`8f71ce00870f469142ef7cd980dc3bae01e994b3c7ad4a438b3f6643e5a1eaba`）：
  - **baseline 9,466 行 → new 9,845 行；added=379，removed=0，changed=0。**
  - 新增全部为 `__SCK__tp_func_*` 等 TRACING/TRACEPOINTS 相关导出（另有 `__SCK__tp_func_kfree_skb` 等），CRC 0x00000000；**无任何既有符号行的 CRC/导出类型变化**。
- 结论：既有模块导入符号 CRC 不变，这是 out-of-tree 模块“源码不变即应重建一致”的前提；但该前提被 `struct module` 布局变化打破（D7/E）。

### D7 wireguard/crypto/udp tunnels 逐字节 — **FAIL（设计性，根因已证）**

| 模块 | #137（wp12e initrd 内实测） | #138（本波 $K 构建） | 
|---|---|---|
| `wireguard.ko` | 1,040,264 / `b97e1b90a9c0ca1a1e83783508910791eb63702fac8ed4b5c38ed9ac279decde` | 1,038,512 / `34adb17afe10338aa9d9cba51f02a1125a34ad506f3e681ea68b80ace14f44d6` |
| `udp_tunnel.ko` | 178,584 / `7c568b8b03e52af6dcdc1d4051786472c84678bb6941febdc6eb1ff22f13fbf7` | 179,096 / `4656e8182fc47043cd10c0329887d54827aa2440564598874b3634cfd5964f3a` |
| `ip6_udp_tunnel.ko` | 83,168 / `17e5a96bea5f1d5b1c0ffd803948dacb833f758a67ea8762ebccb06bd6f2f9a6` | 83,680 / `e7f690b33de5eec4dbd2656af725e971855fa0f43efb14a6ebdb3e5ad9c13204` |
| `libchacha20poly1305.ko` | 84,112 / `81d1902de502324b8d915658fac4c11d2da10834802711b55668a3795bee01a0` | 84,624 / `c7427d82cd2d3a4ec3e1a95dcd61483f43b2e85f80231a091c8b954bba1b6b46` |
| `libcurve25519.ko` | 274,216 / `3dcb3525819962c8350604deb9341582a13e46375d26be352ab1378f5d6f105e` | 274,728 / `957db39b227511b62aa80c25f063a57beddb85296b1aa8a1b9cc4eb9031e475f` |

**根因（两层，均已用二进制对照证实）**：

1. **`struct module` 布局变化（决定性）**：所有 `.ko` 的 `.gnu.linkonce.this_module` 由 **0x2C0 → 0x4C0（+0x200）**。`include/linux/module.h` 中 `CONFIG_TRACEPOINTS/CONFIG_TRACING/CONFIG_EVENT_TRACING/CONFIG_KPROBES` 的字段直接插入结构中部；且 `CONFIG_MODULES_TREE_LOOKUP`（因 `TRACING=y` 变 y）给 `struct module_memory` 增加 `mod_tree_node`，而 `struct module` 内嵌 `mem[MOD_MEM_NUM_TYPES]`。实测证据：`readelf -SW` 旧 `wireguard.ko` 0x2C0、新 0x4C0；pppox.ko 同步 64,448→64,960（+512）。
2. **加载器硬校验**：`kernel/module/main.c:2085-2114`（`elf_validity_cache_index_mod`）要求 `.gnu.linkonce.this_module` 的 `sh_size == sizeof(struct module)`，否则 `pr_err("… section size must match the kernel's built struct module size at run time")` 并返回 `-ENOEXEC`。因此：
   - 在 #138 内核上，initrd 中全部由 #135–#137 配置构建的 6.18.60 模块（不只 PPP）都会被拒绝加载；
   - 仅替换 `pppoe.ko`/`ppp_generic.ko` 为 #138 构建、其余保持 #137 的 initrd **不可能**满足 18/18 与数据面门。

3. **补充：tracepoint 内联代码变化**：`CONFIG_TRACEPOINTS` 使 `skbuff.h` 中等价 `kfree_skb/consume_skb` 辅助内联出真实 trace 调用（Module.symvers 新增 `__SCK__tp_func_kfree_skb` 等）；在 17 个模块中，`packet_hook`、`switch`、`l2tp`、`traffic_gen`、`en7581_fp` 的 `.text` 因此有 32–64 B 级别变化（函数如 `vrrp_rx`、`en7581_gsw_port_xmit`）。这进一步说明“源码不变 ⇒ 二进制不变”在本波配置下不成立。

---

## 7. Task E：17 模块重建与验证（含“假一致”陷阱）

### 7.1 第一次 `build_all.sh`（未 clean）——**字节一致是假象**

- 结果：17/17 `rc=0`，`verify.sh` `overall: PASS`（`wp12f_verify.txt`，`d3099402…`）。
- 但 `readelf` 检查发现 **17/17 仍是 `this_module=0x2C0`**（#137 布局）。原因：kbuild 对外部模块的增量构建不因内核 `.config` 变化而重编 `.mod.o`；只有依赖头文件变化（如 `if_pppox.h`）的模块重编了 `.o`，`.mod.o` 仍是旧对象。
- 结论：这批 `.ko` 在 #138 内核上会被 `-ENOEXEC` 拒绝；不能用“与 wp12e 哈希一致”冒充通过。

### 7.2 强制 clean 重建（本波最终状态）

先对 17 个模块目录执行 `make -C $K M=$W/<m> clean`，再 `build_all.sh` + `verify.sh`：

- `BUILD_ALL_RC=0`（17/17 `rc=0`）；`verify.sh` **`overall: PASS`**，日志 `$S/evidence/wp12f_verify_clean.txt`，`bd46c26129bb1a9243ce58cc648ea4144518ad2853c4ffe6d3d1dc8d40084f56`。
- **全部 `this_module=0x4C0`**，满足 #138 加载器校验。
- 新哈希表（`$S/evidence/wp12f_modules_k138.txt`，`b3fe0ca1b1c8fbfb6369a07a2dbea444c8db4209eb430361a30b25e37b1faad0`）：

| 模块 | 大小 (B) | SHA-256 (#138 clean) |
|---|---:|---|
| packet_hook | 1,293,808 | `85c8a815610c847da875242d92a57591f5d8fa63f97e5cd59b75d9ef01b5e804` |
| mpls_fp | 78,768 | `6d13aeeda6213b2c6d55ca9394b16a87d58444ade197dafa5890fe7845ff7dba` |
| cls_linear | 132,592 | `e56ba72facc8c026c4adafe8e0e78056b00516b59f0a1697795b5b73e489d3aa` |
| cls_fw | 117,600 | `1e752ba2859abda7bc7a610b429ca1a0184b353ed64ee94be9629a4fa62e52fd` |
| pppoefp | 72,288 | `85f10b1a9e75f8dd5d528f677f2a95cf2742e1d3d9e5044d69d2179e99b86afb` |
| xt_misc | 147,064 | `1b8bcb5cfd5fae24eeef977f0308fb91e18e725824ec3774eddf30c40984064d` |
| l2tp | 376,784 | `46302af1598b827f18b7086636b118c0ae8fb4b8a2a75a030fc08d5ef714b8db` |
| vxlan2 | 626,648 | `b4e4865d02ef2be49f3099f702d51b1e5f0d93119f84a6c9738adf559f5c0751` |
| unicl | 553,600 | `73c24d98fa9afa44f0621eb8232a80ebd2e9acf421fb41e1162883c578abb4b2` |
| phy_helper | 744,336 | `7b366130fba6bbc2eab141bce8242bee58f994619d298c753dd7aa47f9e4f524` |
| switch | 549,176 | `1803b466370e3d70134b4cf26cbedaf5c95a6a6b1bf9483063de8c1c8b028071` |
| traffic_gen | 217,256 | `27acc32f17c1e8f74e7f175fd05d99fb6fc8a52f753fcf5a09d670f4c9208a51` |
| dot1x | 95,352 | `aacc2d441055d4d92e05ef7d31c0f49358169820f11686931537863abb471013` |
| romon | 73,856 | `3e3bac03ac0121550b90d967ed24f82dcaa4671053e61895f7e220f8d2e35dc1` |
| alder_eth（构建不部署） | 1,389,360 | `10be9d31abbd95a9850b3ef59529c1d903fddf4a87635c19952bf4f961c1d28f` |
| en7581_fp | 1,195,120 | `09cd90f999d620dabb777f15274d44c10ce13aa3e257216e39923cd346e8050c` |
| imq | 104,208 | `909cec3b8a5ac47cc35910915a4b99a5e36428baf18c082634212b02dd0d4a0f` |

### 7.3 `.text` 对照（#137 initrd 旧件 vs #138 clean 新件）

`$S/evidence/wp12f_module_text_compare.txt`（`54505ac504ebe8d38524b75b367314f06e63c695d422bdefdbdd593725d5dc41`）：

- **`.text` 逐字节相同 11 个**：`mpls_fp、cls_linear、cls_fw、pppoefp、xt_misc、vxlan2、unicl、phy_helper、dot1x、romon、imq`；
- **`.text` 变化 5 个**（均为 tracepoint 内联所致，符号表不变）：`packet_hook`（55,320→55,256）、`switch`（30,072→30,040）、`l2tp`（同尺寸、内容变）、`traffic_gen`（同尺寸、内容变）、`en7581_fp`（同尺寸、内容变）；
- 所有 16 个部署件 `this_module` 均 0x2C0→0x4C0；`alder_eth` 构建但不部署（initrd 无此成员）。
- 源码零改动（`$W` 与 Windows manifest 均为 197 文件 / `09b86a3f…`）。

**Task E 验收结论**：简报的“17/17 且全部逐字节相同”在 #138 配置下**不可达**；本波以 clean 重建得到“17/17 rc=0 + verify PASS + 全部 #138 可加载（0x4C0）”为真实、可部署的模块集，并以 `.text` 对照证明无源码级漂移。

---

## 8. Windows 镜像（R-08）

- 服务器 `$W` 与 Windows `E:\project\ipq_router\XG-040G-MD\fwdfast\fwdfast_kmod` 规范化 manifest 均为 **197 文件**；
- 两侧 manifest 的 SHA-256 均为 `09b86a3f80d9c59ce8d25b8d0b0267f9a70128dff218a43af87e39e6ae9770f6`，`diff` 为空；
- 存档：`$S/evidence/wp12f_source_manifest_server.txt` 与 `wp12f_source_manifest_windows.txt`（均 `09b86a3f…`）；
- 本波 `$W` **源代码零改动**，Windows 镜像无需同步（仅 `.ko` 构建产物变化，按配方被排除）。

---

## 9. Task F/G：initrd / ITS / FIT —— **未执行（阻塞）**

按硬约束“gate 失败即停”，在 D7/E 暴露结构性阻塞后：
- **未生成** `$B/initrd-fp-p0-wp12f.cpio`；
- **未生成** `$B/xg-md-fwdfast-p0-wp12f.its` / `/srv/tftp/xg-md/xg-md-fwdfast-p0-wp12f.itb`；
- `/srv/tftp` 零写入：受保护文件哈希前后一致（`m22.itb a7e1c617…`、`wp11d 0e1cf3a4…`、`wp12b 9aa6a8aa…`、`wp12c 35d00cd3…`、`wp12d d7ccdb9f…`、`wp12e 9181f559…`、`wp9dbg.dtb 61c47d1d…`）；`ls /srv/tftp/xg-md | grep wp12f` 无结果。
- **原因**：initrd 内 148 个 `/6.18.60/` 模块条目（112 个不同 basename、113 个 (basename,sha) 组合）以及顶层 `ros/roscompat.ko`、`ros/air_en8811h.ko`、`ros/portinfo.ko`、`ros/sch_rate.ko` 均为 #135–#137 配置构建（0x2C0）；在 #138 内核（0x4C0）上会逐模块 `-ENOEXEC`。“仅 2 payload 替换”会产出不可用镜像，故不允许打包。

---

## 10. 修复路径（供主 agent / 用户裁决）

### 方案 A：保留 #138 全配置（VRF + kprobes + FTRACE），全量重打包

1. 全部 6.18.60 模块以 #138 头/配置重建：
   - `$K` 内建模块：本波 `make modules` 已产出（含 `roscompat.ko`、`air_en8811h.ko`、`pppox.ko`、`sch_htb.ko`、ebtables/隧道/act/cls/nft 系列等，均 0x4C0）；
   - 17 个自研模块：本波 clean 重建完成（§7.2）；
   - PON/外部构建件：`airoha-xpon/airoha-en7572/airoha-paged-bosa/airoha-pon-frontend-core`、`trex*`、`omciibc`、`sch_rate`、`portinfo` 需以其构建系统指向 #138 内核重建（约 32 个 basename 不在 `$K` 或需外部构建）；
   - 顶层 `ros/*.ko`（`roscompat`、`air_en8811h`、`portinfo`、`sch_rate`）同步替换。
2. initrd 重打包验收标准改为：**所有 6.18.60 模块条目 payload 均为 #138 构建、`this_module=0x4C0`、条目数 1,554 不变、5.6.3 官方 295 模块零改动、tc 两副本保持不变**；member diff 将远大于 2。
3. 之后再做 ITS/FIT（kernel=`d35d23db…`、ramdisk=新 cpio、fdt 不变、fdt load 0x8FC00000）与 6 组区间/余量、成员哈希、tftp 保护检查。

### 方案 B：仅 VRF 的 #138（放弃本波 kprobes/FTRACE）

- 关闭 `KPROBES/FTRACE/KPROBE_EVENTS`，保留 `NET_VRF=y`，重建内核与 17 模块；
- 预期 `struct module` 保持 0x2C0、无 tracepoint 内联变化，原“仅替换 pppoe/ppp_generic 两个 payload”方案重新可行（需重新实测 D7/E 逐字节门）；
- 代价：H1（VTU 触发者归因）的 kprobe 实验继续不可执行，与 Boot #6 相同。

**建议**：若 H1 必须在本轮闭环 → 方案 A（需要一个“全模块 #138 重打包”后续波，含 PON 构建系统适配）；若可继续延后 H1 → 方案 B（最小变更、保留原验收模型）。二者均需用户/主 agent 明确选择；本子代理不擅自扩大范围。

---

## 11. Boot #7 预检（延后；供最终镜像的上板波使用）

> 前置：只有当 §10 选定方案并产出合法 `wp12f` 镜像后才执行。纪律照旧：R-06 单飞、行为级身份验证、断电 ≥30 s、RAM-only `write-sect=0`、不在管理口 `lan4` 做破坏性测试、逐次台账与串口证据。

### 11.1 启动与基线

- `uname -a` 显示 `6.18.60 #138 SMP`；串口 banner 与 §5.2 精确串一致。
- 18/18 目标模块 Live：`packet_hook、phy_helper、switch、air_en8811h、en7581_fp、xt_misc、cls_linear、cls_fw、ebtables、ebtable_filter、ebtable_nat、portinfo_eth5、ipip、sit、ip6_tunnel、ip6_gre、sch_htb、imq`。
- `imq: 24 devices imq0..imq23, hooks=on, self-retained`。
- WireGuard `WireGuard 1.0.0 loaded` + 5 模块 auto-Live（`wireguard`、`ip6_udp_tunnel`、`udp_tunnel`、`libcurve25519`、`libchacha20poly1305`）。
- 诊断保留：`dmesg | grep 'wg_ros:'` 可捕获 SET 行（Q1/attr9 取证）；`SW_VLAN_*` 与 `TODO: implement …` 打印保留。

### 11.2 WG 路由闭环 G1–G9（`$S/wg/wp12e_wg_route_rea.md` §7）

| 门 | 步骤 | 通过判据 |
|---|---|---|
| G1 | boot / 18 模块 / banner / 管理面 | 与 #137 基线一致，0 oops |
| G2 | 抓 `RTM_NEWNEXTHOP`/`RTM_NEWROUTE`（`ip monitor route nexthop` 或 `/var/pckg/route-netlink-dump`） | 记录 `nh_flags=0x40` 被接受、`RTA_NH_ID` 指向真实 nexthop（非 blackhole 组） |
| G3 | `ip nexthop show` / `ip -d route show table all` | 10.220 前缀解析到 `dev wgN`，无 blackhole 折叠 |
| G4 | `ip route get 10.220.0.2` | 返回 `dev wgN`（非 EINVAL） |
| G5 | 容器 → 板 `ping 10.220.0.1 count=3` | 3/3 |
| G6 | ROS `/ping 10.220.0.2 count=3` | STATUS 0，3/3 |
| G7 | `/ip route print detail` | wg 前缀真实路由 active |
| G8 | 删 peer → 删 wg 接口 → 清理地址 | 路由/nexthop 全消失、`ip nexthop show` 无残留、`/export` diff 0、0 oops、`write-sect=0` |
| G9 | 回归 ether3 peer、管理面、容器清理 | 与 #137 一致 |

### 11.3 PPPoE 会话 T0–T4（`$S/ppp/wp12e_pppoe_rea.md` §7）

实验室状态（peer，只读登记）：OpenWrt peer 的 `pppoe-server` 运行中，`AC-Name=XG-LAB-AC`、`service=xg-lab`、`-L 10.70.0.1 -R 10.70.0.100 -N 4`，PAP 强制；**凭据仅在 peer 侧 env 文件 `/home/free/real/wp12e/ppp_test_secret.env`（600），不写入任何文档/仓库**；peer MAC `02:de:ad:be:ef:07`，eth4 carrier=1。

- **T0** `/interface pppoe-client/scan interface=ether3 service-name=xg-lab` → 列出 AC `XG-LAB-AC`（仅证明发现链路，不算会话 PASS）。
- **T0b（可选负结果确认，仅当需要复现旧 34/30 分歧时）** 建会话，预期 PADS 成功后 LCP 无回应、`/ppp active` 空；**#138 后不应再出现此现象**。
- **T1** `/interface pppoe-client add name=ppp-lab interface=ether3 user=$PPP_USER password=$PPP_PASS service-name=xg-lab ac-name=XG-LAB-AC profile=default add-default-route=no use-peer-dns=no keepalive-timeout=30`；期望 `/ppp active print detail` 出现会话（name/service/caller-id=`02:DE:AD:BE:EF:07`/address=10.70.0.100/uptime/session-id），`/ip address` 出现 10.70.0.100/32，peer `logread` 出现 PAP 成功与地址分配。
- **T2** 板 `/ping 10.70.0.1 count=5` 与 peer `ping -c 5 10.70.0.100` 双向 5/5；`/interface print stats` 与 peer `ppp0` 字节计数真实增长。
- **T3（负向对照）** 用错误口令建 `ppp-lab-bad`：期望无会话、`/ppp active` 空、无 10.70.0.100、peer 记录 PAP 失败；允许“发现成功但认证失败”。
- **T4** 删除 `ppp-lab`/`ppp-lab-bad`；`/export terse` 相对本 boot 基线 0 增 0 删；`write-sect-since-reboot=0`；0 新 Oops；单飞锁释放。
- 判据：只有“真实会话 + 双向数据面”算 PASS；`could not change channel MTU` 若仍出现且会话失败，按 SMTU 致命重新诊断（本波 D5 已证明 case 存在）。

### 11.4 VRF 双变体复测（`$S/wp12e_baseline_exemptions.md` §4.6）

- **变体 1（官方 parity 负向）**：`/ip vrf add name=tc-vrf interfaces=lo`。
  - 期望：VRF netdev 创建成功；`lo` enslave 被官方规则拒绝（`Can not enslave loopback device to a VRF` / `-EOPNOTSUPP`）。5.6.3 与 6.18 均拒绝 ⇒ **官方 parity，不是回归**，如实记录。
- **变体 2（物理接口）**：`/ip vrf add name=tc-vrf interfaces=ether2`（或 `lan2`，按当班接线选择；避开管理口 `lan4`）。
  - 期望：创建成功、`/ip vrf print detail` 可见、可删除。
- 验收范围：VRF netdev 创建/可见/可删除；VRF 数据面/路由泄漏不在本例范围。
- 若 `add` 仍报 `failed to create device`：按新失败重新诊断，不得回退为“基线豁免”。

### 11.5 B.4 `/switch` 两命令复测（正确语法）

```text
/interface ethernet switch rule reset-counters
/interface ethernet switch rule reset-counters-all
```

- 不得加 `print`（战役误用 `... print` 导致 `bad command name reset-counters` 假阴性）。
- 若出现交互确认，回答 `n`（只读优先、不改配置）。
- 判据：命令被接受、无 `bad command name`；结果与官方 parity 记录一致。

### 11.6 kprobe H1 归因序列（tracefs）

```sh
mount -t tracefs tracefs /sys/kernel/tracing 2>/dev/null || true
ls -l /sys/kernel/tracing/kprobe_events          # 本波 D4 的主要板上判据
grep -E ' en7581_gsw_port_(add_vlan|del_vlan|set_vlan_opts)$| gsw_vlan_update$' /proc/kallsyms
cd /sys/kernel/tracing
echo 'p:vtu_h1 en7581_fp:gsw_vlan_update vid=%x2 flags=%x3' >> kprobe_events
echo 'p:vtu_h1a en7581_fp:en7581_gsw_port_add_vlan vid=%x2 flags=%x3' >> kprobe_events
echo 'p:vtu_h1d en7581_fp:en7581_gsw_port_del_vlan vid=%x2' >> kprobe_events
echo 'p:vtu_h1o en7581_fp:en7581_gsw_port_set_vlan_opts flags=%x1' >> kprobe_events
echo 1 > events/kprobes/enable
echo 1 > options/stacktrace
# 重跑 bridge add / port add / set vlan-filtering / bridge vlan add / port remove 序列
cat trace | tail -200      # 关注 common_comm/common_pid/stack
```

- 判读：`common_comm/common_pid` 给出触发进程；若栈含 `do_vfs_ioctl → switch_port_ioctl_private` 则为用户态；若为 net/bridge2 的 tid 且静态语料无调用点，则支持 H2。
- 回到 #137 的回退证据方案（内置打印 + debugfs VTU 快照）仍适用，见 `wp12e_build_notes.md` §9.4。

### 11.7 既有回归

`IT-QOS-01`（simple/tree 双向、`reset-counters-all`）、`IT-FW-01`、`IT-BR-01/02`、管理面 3/3、`/export` diff 0、`write-sect=0`、0 Oops。

---

## 12. 回滚与当前可恢复状态

- **补丁回滚**（在 `$K`）：
  ```sh
  cd $K
  patch -p1 -R < $S/kernel/wp12f_f1_nexthop_vendor_flag.patch
  patch -p1 -R < $S/kernel/wp12f_pppoe_sockaddr.patch
  patch -p1 -R < $S/kernel/wp12f_pppgeneric_smtu.patch
  ```
  本波已对三个 patch 在 `$K` 做 `-R --dry-run`，全部通过（§3.5）。
- **配置回滚**：`cp $S/kernel/dotconfig_wp137_backup $K/.config && make … olddefconfig` 后重编；备份哈希 `b6cf0635…` 与 #137 完全一致。
- **当前状态**：`$K` 为 #138（补丁已应用、四配置已启用、已构建）；`$W` 17 模块为 #138 clean 重建（0x4C0）；initrd/ITS/FIT/tftp 均保持 wp12e 原状。
- 若要回到 #137 二进制基线：回滚补丁 + 恢复 `dotconfig_wp137_backup` + 重建内核与模块（预期回到 §2 各哈希；本波未执行该回退构建）。

---

## 13. 开放问题 / 偏差登记

| # | 项 | 结论/处理 |
|---|---|---|
| 1 | 简报假设“NO module source changes ⇒ 17 模块逐字节相同” | **不成立**：内核配置变更增大 `struct module` 并内联 tracepoint 调用；已在 §6/D7、§7 以二进制与源码证据记录 |
| 2 | “仅 2 个 initrd payload”与可加载性 | **冲突**：需全量 6.18.60 模块重打包（方案 A）或退回 VRF-only（方案 B）；未擅自扩大范围 |
| 3 | `build_all.sh` 不 clean 时的假一致 | **已识别**：14/17 旧对象仍 0x2C0；最终状态已 clean 重建，真实哈希见 §7.2 |
| 4 | D5 自动脚本以字面 `#0x22` 判据误报 | 编译器将 34 折叠为 `(len-0x1e)` 的 bit2；已改为指令级解码（§6/D5）并 PASS |
| 5 | `struct module` 变化的具体贡献 | 已证 TRACEPOINTS/TRACING/EVENT_TRACING/KPROBES 字段 + MODULES_TREE_LOOKUP 的 `mod_tree_node`（`struct module_memory` 内嵌数组）；总增量恰 0x200 |
| 6 | H1 kprobe 板上可用性 | 内核侧 D4 PASS；板上需在最终镜像上挂 tracefs 验证 `kprobe_events`（§11.6），本波未上板 |
| 7 | PON/外部模块 #138 重建 | 需 PON 构建系统指向 #138 内核；属方案 A 的前置工作量，本波未执行 |
| 8 | `wg_ros:` / `SW_VLAN_*` / `TODO` 诊断 | 按简报保留，未移除 |

---

## 14. 自校验

1. 本文件所有 SHA-256 均为服务器 `sha256sum` 实测（2026-12-01 16:2x–16:5x CST）。
2. `$S/kernel/SHA256SUMS.wp12f_build` 覆盖本波全部交付/证据（不含自身）；生成后 `sha256sum -c` 全部 OK。
3. `$K` 构建前后关键对象哈希（§2 vs §5.1）与 `.version` 138 一致；补丁可逆性 dry-run 通过。
4. `/srv/tftp` 受保护文件哈希前后一致；`grep wp12f` 无结果。
5. Windows 镜像 197/197，manifest `09b86a3f…` 两侧相同。
6. 既有 `SHA256SUMS.wp12*`、`SHA256SUMS.wp12d_k136`、`SHA256SUMS.wp12e_*` 均未修改。

（记录结束）

---

# 15. Option-A 完成轮（2026-12-01 17:05–17:15 CST）：全量 #138 模块刷新 + initrd wp12f + FIT

> 本节为追加内容，不修改 §0–§14 的任何既有记录。执行纪律：服务器端；未上板；未 git；`/srv/tftp` 仅新增 `xg-md/xg-md-fwdfast-p0-wp12f.itb`；未重编内核（`$K` 保持 #138 原样）。

## 15.0 结论速览

| 任务 | 状态 | 关键结果 |
|---|---|---|
| A initrd 6.18.60 模块清点 | **PASS** | wp12e 内 `.ko` payload 463 = 295 官方 5.6.3 + 168 非 5.6.3；168 分为 K 81、W 16（17 构建，alder_eth 不部署）、PON 16、sch_rate 1、portinfo 1（distinct）；其中 2 个 nf_reject 为内建配置遗留，不刷新 ⇒ **恰 166 个 payload 条目** |
| B 组(3) 对 #138 clean 重建 | **PASS** | 18/18 `rc=0`（PON 16 + sch_rate 1 + portinfo 1），全部 `.gnu.linkonce.this_module = 0x4C0`，vermagic `6.18.60 SMP mod_unload aarch64` |
| C initrd wp12f | **PASS** | `initrd-fp-p0-wp12f.cpio`；1,554 entries 不变；**166 payload 行替换**；metadata 0 变化；295 个 5.6.3 + tc 逐字节不变；独立 verifier `RESULT: PASS` |
| D ITS/FIT/tftp | **PASS** | ITS `xg-md-fwdfast-p0-wp12f.its`；ITB `xg-md-fwdfast-p0-wp12f.itb`（126,281,703 B）；6 区间全不相交；FIT 源末端→fdt 余量 **3,741,721 B**；成员哈希与输入逐一匹配；仅新增该 ITB |
| E staging | **完成** | 本节 + `SHA256SUMS.wp12f_build` 扩展 + `$S/evidence/wp12f_*` 全套证据 |

**关键发现（166 vs 168）**：#137/#138 配置均为 `CONFIG_NF_REJECT_IPV4=y`、`CONFIG_NF_REJECT_IPV6=y`（内建），但 wp12e initrd 中仍有 `nf_reject_ipv4.ko`/`nf_reject_ipv6.ko` 两个 `0x2C0` 旧件（`$K` 中同名 `.ko` 亦为 2026-11-17 的 `=m` 时代遗留，`.o` 已随 #138 重编但 `.ko`/`.mod.o` 未重链）。二者不属于 #138 模块部署集、无需也不能加载，因此**保留其 payload 不变**；实际替换恰为 **166** 个 payload 条目，与简报预期一致。

## 15.1 Task A：wp12e initrd 的 6.18.60 模块集

- 源：`/home/free/xg-ros/build/initrd-fp-p0-wp12e.cpio`，109,023,704 B，`517ccef8c789c0951d4db14d867c1afce14e93b54614ff159ce4b67f604eb2fb`，1,554 entries。
- 全部 `.ko` payload 463 个：官方 5.6.3 共 **295**；非 5.6.3 共 **168**（distinct 旧 payload **115**）。
- 168 个非 5.6.3 条目（按 distinct 来源）分区：

| 组 | distinct（刷新） | payload 条目（刷新） | 处理 |
|---|---:|---:|---|
| K 内核树（$K，#138 `make modules` 已产出） | 79 | 111 | 直接部署；另 2 个 nf_reject 内建遗留不刷新 |
| W 17 个自研模块（$W，上一波 clean 重建） | 16（部署）/17（构建） | 25 | 全部 0x4C0，直接部署；alder_eth 仅构建不部署 |
| PON（frontends/xpon/trex_compat/trexmods） | 16 | 24 | 本波 clean 重建 |
| sch_rate | 1 | 5 | 本波 clean 重建 |
| portinfo（portinfo_eth5） | 1 | 1 | 本波 clean 重建 |
| **合计（刷新）** | **113** | **166** | — |

> K 共 81 个 distinct 旧 payload = 79 个刷新 + 2 个 `nf_reject_ipv{4,6}` 内建遗留；同一旧 payload 在 initrd 中常有多份副本（如 `sch_htb` 5 处、`ebtables`/`ebtable_*` 各 3 处），故 79 个 K distinct 对应 111 个条目；W/PON/SR/PI 同理。权威逐条清单见 `$S/evidence/wp12f_deployment_166.tsv`（166 行 × 路径/旧新哈希/大小/来源）。

### 15.1.1 旧件与来源对应

| 旧 payload（basename） | 旧大小 | 旧 SHA-256 | 旧状态 | #138 来源 |
|---|---:|---|---|---|
| nf_reject_ipv4.ko | 93,264 | `8cddd3ead216345593a6034caf8a1082cff952f066a9a70ee4760ede3c3587cf` | 0x2C0，2026-11-17 遗留（#137/#138 均 `NF_REJECT_IPV4=y`） | **不刷新**（内建） |
| nf_reject_ipv6.ko | 93,056 | `4d60ba2421c3434c70369258fac13334bfa65174617571d969422cd5606c964c` | 0x2C0，2026-11-17 遗留（#137/#138 均 `NF_REJECT_IPV6=y`） | **不刷新**（内建） |

## 15.2 Task B：组(3) 对 #138 的 clean 重建

- 源树（上一波 #137 构建目录，含源码与 Makefile）：
  - `$B/wp12a/pon-k6/{frontends,xpon,trexmods,trex_compat}`（PON frontends/xpon/trex）
  - `$B/wp12a/sch_rate`、`$B/wp12a/portinfo-build/{portinfo,portinfo-board}`
- 方法：`rm -rf /home/free/xg-ros/build/wp12f2/group3` 后**仅复制源文件**（`Makefile`/`*.c`/`*.h`，排除 `*.mod.c`、`*.o`、`*.ko`、`.*.cmd`、`Module.symvers` 等构建产物），再以 `make -C $K M=<dir> ARCH=arm64 CROSS_COMPILE=$T/bin/aarch64-openwrt-linux-musl- -j12 modules` 重建。`frontends` 先建，`xpon` 传 `AIROHA_PON_FRONTEND_INCLUDE=<group3>/frontends` 与 `KBUILD_EXTRA_SYMBOLS=<group3>/frontends/Module.symvers`。
- 一次修正（非源码）：`portinfo_eth5.c` 以 `#include "../portinfo/portinfo.c"` 引用同包源码，重建时保留 `portinfo-build/{portinfo,portinfo-board}` 相对布局即可，`rc=0`。
- 构建日志与 rc：`$S/evidence/wp12f_group3_logs/`；源清单：`$S/evidence/wp12f_group3_sources.sha256`；构建脚本：`$S/evidence/wp12f_group3_build.sh`。
- 告警仅既有 `missing MODULE_DESCRIPTION()`，无 error/undefined。

### 15.2.1 组(3) #138 构建产物（18/18，全部 0x4C0）

| 模块（源路径） | 大小 (B) | this_module | vermagic | SHA-256 |
|---|---:|---|---|---|
| `frontends/airoha-en7572.ko` | 147,136 | 0x4C0 | `6.18.60 SMP mod_unload aarch64` | `20ccfe5a09773349feb003d0fd37be6d56f827f40030eb6cb05157296d3ee017` |
| `frontends/airoha-paged-bosa.ko` | 113,088 | 0x4C0 | `6.18.60 SMP mod_unload aarch64` | `f0d564ab786b8405e71193d4439894cf623c190e863f3babc5d10ec8792ace61` |
| `frontends/airoha-pon-frontend-core.ko` | 59,328 | 0x4C0 | `6.18.60 SMP mod_unload aarch64` | `6eb6a90ce535562cea68f80b82b0fe8957c5ae7772aa7575a325b6ccddbf6974` |
| `portinfo-build/portinfo-board/portinfo_eth5.ko` | 101,808 | 0x4C0 | `6.18.60 SMP mod_unload aarch64` | `260c0d312754cba8d35185b2711205528b767ee4d57cfd1bc64709ab485f3bbd` |
| `sch_rate/sch_rate.ko` | 60,424 | 0x4C0 | `6.18.60 SMP mod_unload aarch64` | `b23177ef2df752018a9b891ca627a204a0cd4e6cdfa79a2fa7a11d1b2646ceac` |
| `trex_compat/trex_compat.ko` | 79,184 | 0x4C0 | `6.18.60 SMP mod_unload aarch64` | `b2fbaedb6af6e8ca792426d681ce90f6c2129793b26f55d760fdb940ffabb6b3` |
| `trexmods/omciibc.ko` | 39,432 | 0x4C0 | `6.18.60 SMP mod_unload aarch64` | `b602a43a97866535b04511041da52addda9cd84bf351679cbf5e591a482abee7` |
| `trexmods/trex.ko` | 79,096 | 0x4C0 | `6.18.60 SMP mod_unload aarch64` | `d6bef0a2aa165ac53c40afd8b00524e54d3174aab799f870c9655d589f5760c2` |
| `trexmods/trex_ifomci.ko` | 37,784 | 0x4C0 | `6.18.60 SMP mod_unload aarch64` | `0229f787b58dc1b562d9b63cc87408edc03b09262678581fd355ab550f0de63e` |
| `trexmods/trex_iftrap.ko` | 37,784 | 0x4C0 | `6.18.60 SMP mod_unload aarch64` | `1a6291f1de4c692928a7a8753e7d96b35c294ce1aa923af5fedca65e0fffc273` |
| `trexmods/trex_mactab_ext.ko` | 37,848 | 0x4C0 | `6.18.60 SMP mod_unload aarch64` | `65191b6511dcf3d6937ebbad2e440a756128969b5a9460a098eab7c88b1066ab` |
| `trexmods/trex_os.ko` | 37,736 | 0x4C0 | `6.18.60 SMP mod_unload aarch64` | `8380c209f41cb637277208c72b4584679ac8d46d299cb0baa6b13a1c98b86ca5` |
| `trexmods/trex_otag.ko` | 37,760 | 0x4C0 | `6.18.60 SMP mod_unload aarch64` | `ab13c8da36fbdf174c7af9a9bdaafe6094c59cbe9d847654448b38ba0c06005b` |
| `trexmods/trex_sniffer.ko` | 37,816 | 0x4C0 | `6.18.60 SMP mod_unload aarch64` | `d68d14b10a4e3a9fd02805bd00e0afd1ca33e08cb5218b4ca6f7855f234057c1` |
| `trexmods/trex_syscall.ko` | 37,816 | 0x4C0 | `6.18.60 SMP mod_unload aarch64` | `19f49c118a064edb0066347c0e28755a178e2c84e401e47573c81e4d90a916f2` |
| `trexmods/trex_vtagid_ext.ko` | 37,848 | 0x4C0 | `6.18.60 SMP mod_unload aarch64` | `b1953d3a8095b96f4d067ff4ca8e3950be995c5d17eaa4c3159694f8fc262574` |
| `trexmods/trex_xge_ext.ko` | 37,816 | 0x4C0 | `6.18.60 SMP mod_unload aarch64` | `b3b722d32aff10fcc7ddc6d92b3f92049cf4888b3a59bab6b2bd793cfd7e2087` |
| `xpon/airoha-xpon.ko` | 887,496 | 0x4C0 | `6.18.60 SMP mod_unload aarch64` | `9eec60907493f72d2d32812df389aba0c40d62f61e1dda8cb51ef4b6abbc1998` |

依赖保持：`airoha-en7572`/`airoha-paged-bosa`/`airoha-xpon` → `airoha-pon-frontend-core`；其余 `depends` 为空（与 #137 一致）。

### 15.2.2 `$K` 未改动证明（构建前后实测）

| 对象 | 大小 (B) | SHA-256 | #138 记录 |
|---|---:|---|---|
| `$K/arch/arm64/boot/Image.gz` | 17,210,413 | `d35d23db68f8af8a8cffe4fb5cebb52effd9ff51e5086dce31e69008738d4781` | 一致 |
| `$K/arch/arm64/boot/Image` | 42,084,360 | `2537db55b15053dd6ba9d640d4d5618bc198cf84e9bb2ec12dca04e8c9553a74` | 一致 |
| `$K/vmlinux` | 116,451,888 | `5b81aa2f7e129d07d22c3f5961c2d0a423930f5853598e51053acf1bf0c41058` | 一致 |
| `$K/.config` | 135,052 | `7c5050306fa792d1ba1e61dc566f210c104f33a8ad6feae6d527977f2613da98` | 一致 |
| `$K/Module.symvers` | 567,990 | `8d6da9db5ce4ff59b5532d0db282842a2d023a1846e6c8a7a08d148c90476b7f` | 一致 |
| `$K/System.map` | 3,015,549 | `4aa03c1dee5b6264fedf68c823e27568480097089e3a8827909cf12395c7a1e8` | 一致 |
| `$K/.version` | — | 内容 `138` | 一致 |

## 15.3 Task C：initrd wp12f 重打包

| 对象 | 大小 (B) | SHA-256 |
|---|---:|---|
| 源 `initrd-fp-p0-wp12e.cpio` | 109,023,704 | `517ccef8c789c0951d4db14d867c1afce14e93b54614ff159ce4b67f604eb2fb` |
| 新 `initrd-fp-p0-wp12f.cpio` | 109,045,216 | `c7a0a42bc46e2a39ac662b075c9c1b55120535f12164079f318cd2f248b8790e` |

- 条目 1,554 → 1,554；名称/顺序/ino/mode/uid/gid/nlink/mtime 全部保持；仅 166 个 `.ko` payload 行变化（sha+size）。
- 295 个官方 5.6.3 `.ko` payload 逐字节不变；`sbin/tc`、`usr/sbin/tc`（`5d74b6f2…`）不变；所有非 `.ko` 条目不变。
- 166 个新 payload 全部 `.gnu.linkonce.this_module = 0x4C0` 且与 #138 源 `.ko` 逐字节相等；模块名审计 166/166 不变（`wp12f_module_name_audit.txt`）。
- 归档大小变化 `+21,512 B` = 166 个条目逐项 delta 之和（W 大件变小与其余 +512/+552 相抵）。
- 独立 verifier：`$S/evidence/wp12f_verify_initrd_wp12f.txt`，**RESULT: PASS**：

```text
src entries=1554 size=109023704 sha=517ccef8c789c0951d4db14d867c1afce14e93b54614ff159ce4b67f604eb2fb
dst entries=1554 size=109045216 sha=c7a0a42bc46e2a39ac662b075c9c1b55120535f12164079f318cd2f248b8790e
OK: entry count/order/names identical (1554 entries)
changed payload entries: 166
expected changed set: 166
OK: every entry keeps mode/uid/gid/nlink/mtime/ino
OK: non-.ko and 5.6.3 payloads byte-identical
5.6.3 .ko payload entries: 295
OK: ros/lib/modules/5.6.3/kernel/drivers/net/wireguard/wireguard.ko sha=af5c95365cf81498
OK: sbin/tc sha=5d74b6f24d9c6192
OK: usr/sbin/tc sha=5d74b6f24d9c6192
changed entries byte-equal to source: 166
changed entries this_module==0x4c0: 166
sum per-entry deltas: +21512; actual archive delta: +21512
skipped built-in artifact: ['ros/lib/modules/6.18.60/net/ipv4/netfilter/nf_reject_ipv4.ko'] sha unchanged: True
skipped built-in artifact: ['ros/lib/modules/6.18.60/net/ipv6/netfilter/nf_reject_ipv6.ko'] sha unchanged: True
RESULT: PASS
```

- member-manifest 差异证明：`$S/evidence/wp12f_member_diff.txt`（166 行 sha/size 变化，metadata 字段差异 0）；新旧成员清单 `wp12f_wp12e_members.txt` / `wp12f_wp12f_members.txt`。
- payload 编辑器：`$S/evidence/wp12f_patch_initrd.py`；新 manifest：`$S/evidence/initrd-wp12f-manifest.json`。

### 15.3.1 全量 166 条部署身份表（wp12f deployment identity）

> 逐条对应 initrd 内 166 个被替换的 6.18.60 payload 条目；旧/新 SHA-256 与来源均为实测。同一模块的多份副本在表中分行列出。

| 1 | PON | `lib/modules/6.18.60/airoha-en7572.ko` | `769a993a1dd7bd0ba904ee96edeff245c03a5a5cb120f3818c71307c0295d76f` | `20ccfe5a09773349feb003d0fd37be6d56f827f40030eb6cb05157296d3ee017` | 147136 | `/home/free/xg-ros/build/wp12f2/group3/frontends/airoha-en7572.ko` |
| 2 | PON | `lib/modules/6.18.60/airoha-paged-bosa.ko` | `ddb230fbef1969659cfeffca98710ade8bbc6b75aef6488141351d31fc63e8ea` | `f0d564ab786b8405e71193d4439894cf623c190e863f3babc5d10ec8792ace61` | 113088 | `/home/free/xg-ros/build/wp12f2/group3/frontends/airoha-paged-bosa.ko` |
| 3 | PON | `lib/modules/6.18.60/airoha-pon-frontend-core.ko` | `a01d1038dab7b4775cbbd5d9d1e62c208ec86929504a2da8af6d9f89cdbe17b7` | `6eb6a90ce535562cea68f80b82b0fe8957c5ae7772aa7575a325b6ccddbf6974` | 59328 | `/home/free/xg-ros/build/wp12f2/group3/frontends/airoha-pon-frontend-core.ko` |
| 4 | PON | `lib/modules/6.18.60/airoha-xpon.ko` | `847138a3289db8a3512e9309390b96ce3e61207b0f313699daeec5f658d5bcf3` | `9eec60907493f72d2d32812df389aba0c40d62f61e1dda8cb51ef4b6abbc1998` | 887496 | `/home/free/xg-ros/build/wp12f2/group3/xpon/airoha-xpon.ko` |
| 5 | K | `lib/modules/6.18.60/kernel/net/sched/sch_htb.ko` | `7481c3fe3b8d3c4913ac7673f596d98e8ad538da95c189a8f9b059aac843bf32` | `57769fdd0901129051fec38caf5f15afcf4f07398e680d6ee81a2278564f4a1a` | 242712 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/net/sched/sch_htb.ko` |
| 6 | SR | `lib/modules/6.18.60/kernel/net/sched/sch_rate.ko` | `c8914178c2617e08f6ac3cc525d4df464b187e84c10cbf39c609ef09327db698` | `b23177ef2df752018a9b891ca627a204a0cd4e6cdfa79a2fa7a11d1b2646ceac` | 60424 | `/home/free/xg-ros/build/wp12f2/group3/sch_rate/sch_rate.ko` |
| 7 | K | `lib/modules/6.18.60/net/sched/sch_htb.ko` | `7481c3fe3b8d3c4913ac7673f596d98e8ad538da95c189a8f9b059aac843bf32` | `57769fdd0901129051fec38caf5f15afcf4f07398e680d6ee81a2278564f4a1a` | 242712 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/net/sched/sch_htb.ko` |
| 8 | SR | `lib/modules/6.18.60/net/sched/sch_rate.ko` | `c8914178c2617e08f6ac3cc525d4df464b187e84c10cbf39c609ef09327db698` | `b23177ef2df752018a9b891ca627a204a0cd4e6cdfa79a2fa7a11d1b2646ceac` | 60424 | `/home/free/xg-ros/build/wp12f2/group3/sch_rate/sch_rate.ko` |
| 9 | K | `ros/air_en8811h.ko` | `2ea74247bd9f8ca94e9858da70412ad38212b1d1fd51a7b6ad7853d7c6b5d579` | `dd1d276c6821cca3c67cc0c1c877f2f97e4899f10275b8253b36f215fd690d73` | 109176 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/drivers/net/phy/air_en8811h.ko` |
| 10 | PON | `ros/bndl/pon/lib/modules/6.18.60/drivers/trex.ko` | `0c8adcdc6d11675e511f2218ffc92f81144ccda204f3121131549c242f5a265e` | `b2fbaedb6af6e8ca792426d681ce90f6c2129793b26f55d760fdb940ffabb6b3` | 79184 | `/home/free/xg-ros/build/wp12f2/group3/trex_compat/trex_compat.ko` |
| 11 | PON | `ros/bndl/pon/lib/modules/6.18.60/drivers/trex/misc/trex_sniffer.ko` | `18f202478861bbbb68dc9b5d08402b2b636879b99fd1319f62aaed4cb5ab8f18` | `d68d14b10a4e3a9fd02805bd00e0afd1ca33e08cb5218b4ca6f7855f234057c1` | 37816 | `/home/free/xg-ros/build/wp12f2/group3/trexmods/trex_sniffer.ko` |
| 12 | PON | `ros/bndl/pon/lib/modules/6.18.60/drivers/trex/net/omciibc.ko` | `2d8ab9ac0c724cc8786fd7b4918c1fad70487414da0d8fcaccbc2d466ecb18e8` | `b602a43a97866535b04511041da52addda9cd84bf351679cbf5e591a482abee7` | 39432 | `/home/free/xg-ros/build/wp12f2/group3/trexmods/omciibc.ko` |
| 13 | PON | `ros/bndl/pon/lib/modules/6.18.60/drivers/trex/net/trex_ifomci.ko` | `775abe746e6da347a703739f7cc3c705c60e0a52cdd11db94ffca136e648ba2d` | `0229f787b58dc1b562d9b63cc87408edc03b09262678581fd355ab550f0de63e` | 37784 | `/home/free/xg-ros/build/wp12f2/group3/trexmods/trex_ifomci.ko` |
| 14 | PON | `ros/bndl/pon/lib/modules/6.18.60/drivers/trex/net/trex_iftrap.ko` | `a04a62a5cc0768b3830e866aa56b28dff87d23435a22e8815c11bc64941077b4` | `1a6291f1de4c692928a7a8753e7d96b35c294ce1aa923af5fedca65e0fffc273` | 37784 | `/home/free/xg-ros/build/wp12f2/group3/trexmods/trex_iftrap.ko` |
| 15 | PON | `ros/bndl/pon/lib/modules/6.18.60/drivers/trex/pon/trex.ko` | `5548deb071ed9ceffb54460db7399f1160fe6c087caf5d2d3fa6d8eea9420153` | `d6bef0a2aa165ac53c40afd8b00524e54d3174aab799f870c9655d589f5760c2` | 79096 | `/home/free/xg-ros/build/wp12f2/group3/trexmods/trex.ko` |
| 16 | PON | `ros/bndl/pon/lib/modules/6.18.60/drivers/trex/pon/trex_mactab_ext.ko` | `e2534db49a865bbbadd2b51141ac12d2487961f72a497295d5112c11a7b2acde` | `65191b6511dcf3d6937ebbad2e440a756128969b5a9460a098eab7c88b1066ab` | 37848 | `/home/free/xg-ros/build/wp12f2/group3/trexmods/trex_mactab_ext.ko` |
| 17 | PON | `ros/bndl/pon/lib/modules/6.18.60/drivers/trex/pon/trex_os.ko` | `66ea1d76a79f6847b272d0c0dc45929951fcf74ce22d4c767211a0f57addd3bf` | `8380c209f41cb637277208c72b4584679ac8d46d299cb0baa6b13a1c98b86ca5` | 37736 | `/home/free/xg-ros/build/wp12f2/group3/trexmods/trex_os.ko` |
| 18 | PON | `ros/bndl/pon/lib/modules/6.18.60/drivers/trex/pon/trex_otag.ko` | `71c23aa5d9b92fb4faa7fe01499e318dbcc4429466b77f6a3cb4c673211059ee` | `ab13c8da36fbdf174c7af9a9bdaafe6094c59cbe9d847654448b38ba0c06005b` | 37760 | `/home/free/xg-ros/build/wp12f2/group3/trexmods/trex_otag.ko` |
| 19 | PON | `ros/bndl/pon/lib/modules/6.18.60/drivers/trex/pon/trex_syscall.ko` | `88f854e68c2e1c990ad63983673fb4afb81036b5d7494389e66067c85cad6aa0` | `19f49c118a064edb0066347c0e28755a178e2c84e401e47573c81e4d90a916f2` | 37816 | `/home/free/xg-ros/build/wp12f2/group3/trexmods/trex_syscall.ko` |
| 20 | PON | `ros/bndl/pon/lib/modules/6.18.60/drivers/trex/pon/trex_vtagid_ext.ko` | `5a8ed28231f72ce84382e7c0a3489d4d1b8d41a8916e9b4195c372677713b11c` | `b1953d3a8095b96f4d067ff4ca8e3950be995c5d17eaa4c3159694f8fc262574` | 37848 | `/home/free/xg-ros/build/wp12f2/group3/trexmods/trex_vtagid_ext.ko` |
| 21 | PON | `ros/bndl/pon/lib/modules/6.18.60/drivers/trex/pon/trex_xge_ext.ko` | `de185e2e820145883a8423567001654adbcc70ef505138d8df3ee2b1322a2d5d` | `b3b722d32aff10fcc7ddc6d92b3f92049cf4888b3a59bab6b2bd793cfd7e2087` | 37816 | `/home/free/xg-ros/build/wp12f2/group3/trexmods/trex_xge_ext.ko` |
| 22 | PON | `ros/bndl/pon/lib/modules/6.18.60/drivers/trex/trex.ko` | `0c8adcdc6d11675e511f2218ffc92f81144ccda204f3121131549c242f5a265e` | `b2fbaedb6af6e8ca792426d681ce90f6c2129793b26f55d760fdb940ffabb6b3` | 79184 | `/home/free/xg-ros/build/wp12f2/group3/trex_compat/trex_compat.ko` |
| 23 | PON | `ros/bndl/pon/lib/modules/6.18.60/drivers/trex/trextrex/trex.ko` | `0c8adcdc6d11675e511f2218ffc92f81144ccda204f3121131549c242f5a265e` | `b2fbaedb6af6e8ca792426d681ce90f6c2129793b26f55d760fdb940ffabb6b3` | 79184 | `/home/free/xg-ros/build/wp12f2/group3/trex_compat/trex_compat.ko` |
| 24 | PON | `ros/bndl/pon/lib/modules/6.18.60/drivers/trex_trex.ko` | `0c8adcdc6d11675e511f2218ffc92f81144ccda204f3121131549c242f5a265e` | `b2fbaedb6af6e8ca792426d681ce90f6c2129793b26f55d760fdb940ffabb6b3` | 79184 | `/home/free/xg-ros/build/wp12f2/group3/trex_compat/trex_compat.ko` |
| 25 | PON | `ros/bndl/pon/lib/modules/6.18.60/drivers/trextrex.ko` | `0c8adcdc6d11675e511f2218ffc92f81144ccda204f3121131549c242f5a265e` | `b2fbaedb6af6e8ca792426d681ce90f6c2129793b26f55d760fdb940ffabb6b3` | 79184 | `/home/free/xg-ros/build/wp12f2/group3/trex_compat/trex_compat.ko` |
| 26 | W | `ros/cls_fw.ko` | `c6b9e53bd97fdc38f0b1d34b8135472bcc4f372eedb84b2e9a974a2ea2fa9cb9` | `1e752ba2859abda7bc7a610b429ca1a0184b353ed64ee94be9629a4fa62e52fd` | 117600 | `/home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod/cls_fw/cls_fw.ko` |
| 27 | W | `ros/cls_linear.ko` | `3e9a0b869f4c2cb08dc2bb604d442a5808360a0cbdf894dc9be938a87517c68b` | `e56ba72facc8c026c4adafe8e0e78056b00516b59f0a1697795b5b73e489d3aa` | 132592 | `/home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod/cls_linear/cls_linear.ko` |
| 28 | K | `ros/ebtable_filter.ko` | `18648752fb35cfcf1b262c0c7fb2cce94c4dabd123725c3f1835a617e547efb0` | `a50ca01701724bf25f15faae5fb53ec22949cd7246f65f54e8f20736eb1dccf2` | 46680 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/net/bridge/netfilter/ebtable_filter.ko` |
| 29 | K | `ros/ebtable_nat.ko` | `2f94d923fc696a7229f929c650f8600698ab32c209624dbbea0409f2bc976c87` | `b38defbad002025f70d932e8b54341efed55ecba23da22fb825fc834288202a4` | 46584 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/net/bridge/netfilter/ebtable_nat.ko` |
| 30 | K | `ros/ebtables.ko` | `2f4d4153059c0ef26fcb02e73c70fffeb1060e42ab872c3ad4bd289de9964526` | `c4c9044e5c854ce930b548dd1437a48c5ea784dd71a81fcb9a38f039197b6750` | 325920 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/net/bridge/netfilter/ebtables.ko` |
| 31 | W | `ros/en7581_fp.ko` | `c833461fe5eff71e1010d201c24e4284c19a2742b133636b698f8f089ad60d75` | `09cd90f999d620dabb777f15274d44c10ce13aa3e257216e39923cd346e8050c` | 1195120 | `/home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod/en7581_fp/en7581_fp.ko` |
| 32 | W | `ros/imq.ko` | `3022f0320856f2798937d21d7c9d48f4660f6fb94899c00f76b9111158732d87` | `909cec3b8a5ac47cc35910915a4b99a5e36428baf18c082634212b02dd0d4a0f` | 104208 | `/home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod/imq/imq.ko` |
| 33 | K | `ros/ip6_gre.ko` | `2e46801b8253a74c34b581730ef71b3d992d5b36a31fc1c4bf4fcab703872608` | `94009439022b66dd5f738d52073976df3f69af4f66fc5cb5e01d99a20426661f` | 311032 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/net/ipv6/ip6_gre.ko` |
| 34 | K | `ros/ip6_tunnel.ko` | `dbe34debfa3521fa1e3cbd365461383c9f40ef44eebd92623d28ec63594d0362` | `386195f20d181ef55d0093193b7276016a0bd2faf4ea2037d0bcb264fdf24fbd` | 359128 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/net/ipv6/ip6_tunnel.ko` |
| 35 | K | `ros/ipip.ko` | `124ef7aa9f9aae772e8bd97a6846d670d6c5a1981b78306875b0c22aa6f33909` | `f9479dc60dd13f4755f7274eb94bf199f36e110cb4dd59b94133ffad4d815b48` | 117824 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/net/ipv4/ipip.ko` |
| 36 | PON | `ros/lib/modules/6.18.60/airoha-en7572.ko` | `769a993a1dd7bd0ba904ee96edeff245c03a5a5cb120f3818c71307c0295d76f` | `20ccfe5a09773349feb003d0fd37be6d56f827f40030eb6cb05157296d3ee017` | 147136 | `/home/free/xg-ros/build/wp12f2/group3/frontends/airoha-en7572.ko` |
| 37 | PON | `ros/lib/modules/6.18.60/airoha-paged-bosa.ko` | `ddb230fbef1969659cfeffca98710ade8bbc6b75aef6488141351d31fc63e8ea` | `f0d564ab786b8405e71193d4439894cf623c190e863f3babc5d10ec8792ace61` | 113088 | `/home/free/xg-ros/build/wp12f2/group3/frontends/airoha-paged-bosa.ko` |
| 38 | PON | `ros/lib/modules/6.18.60/airoha-pon-frontend-core.ko` | `a01d1038dab7b4775cbbd5d9d1e62c208ec86929504a2da8af6d9f89cdbe17b7` | `6eb6a90ce535562cea68f80b82b0fe8957c5ae7772aa7575a325b6ccddbf6974` | 59328 | `/home/free/xg-ros/build/wp12f2/group3/frontends/airoha-pon-frontend-core.ko` |
| 39 | PON | `ros/lib/modules/6.18.60/airoha-xpon.ko` | `847138a3289db8a3512e9309390b96ce3e61207b0f313699daeec5f658d5bcf3` | `9eec60907493f72d2d32812df389aba0c40d62f61e1dda8cb51ef4b6abbc1998` | 887496 | `/home/free/xg-ros/build/wp12f2/group3/xpon/airoha-xpon.ko` |
| 40 | W | `ros/lib/modules/6.18.60/drivers/net/imq.ko` | `3022f0320856f2798937d21d7c9d48f4660f6fb94899c00f76b9111158732d87` | `909cec3b8a5ac47cc35910915a4b99a5e36428baf18c082634212b02dd0d4a0f` | 104208 | `/home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod/imq/imq.ko` |
| 41 | W | `ros/lib/modules/6.18.60/drivers/net/mpls_fp.ko` | `6959693919b7dd950b2142c6edee596a5e91ab1aa58f2f831d4dca192755a858` | `6d13aeeda6213b2c6d55ca9394b16a87d58444ade197dafa5890fe7845ff7dba` | 78768 | `/home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod/mpls_fp/mpls_fp.ko` |
| 42 | W | `ros/lib/modules/6.18.60/drivers/net/packet_hook.ko` | `edc61bbab8e466aac326da3ba2e944073bc3d7d3e857b244971ba89d3be09099` | `85c8a815610c847da875242d92a57591f5d8fa63f97e5cd59b75d9ef01b5e804` | 1293808 | `/home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod/packet_hook/packet_hook.ko` |
| 43 | W | `ros/lib/modules/6.18.60/drivers/net/phy_helper.ko` | `c4aa9dd7c9151ac6b05e94cdb2c48a968163c1a35e808d9d6c8ffa229ba50115` | `7b366130fba6bbc2eab141bce8242bee58f994619d298c753dd7aa47f9e4f524` | 744336 | `/home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod/phy_helper/phy_helper.ko` |
| 44 | W | `ros/lib/modules/6.18.60/drivers/net/switch.ko` | `92681cf805fd20a0f7e494df6da6941b7a138dbd3c3e6fb728680cb48109bd9d` | `1803b466370e3d70134b4cf26cbedaf5c95a6a6b1bf9483063de8c1c8b028071` | 549176 | `/home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod/switch/switch.ko` |
| 45 | W | `ros/lib/modules/6.18.60/drivers/net/vxlan2.ko` | `d2ff893fbd36e954702ac29fab28935519057c3c67003d46d446c4f106a77d93` | `b4e4865d02ef2be49f3099f702d51b1e5f0d93119f84a6c9738adf559f5c0751` | 626648 | `/home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod/vxlan2/vxlan2.ko` |
| 46 | K | `ros/lib/modules/6.18.60/kernel/drivers/net/bonding/bonding.ko` | `7910dbd303723421b57767a6c19aaaafee8361e055815b75f21b87f00f1823ca` | `f52ec64091d82009ce987cd6d81ad8ec382b566ae549aec70b425b09914ca550` | 1275648 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/drivers/net/bonding/bonding.ko` |
| 47 | W | `ros/lib/modules/6.18.60/kernel/drivers/net/imq.ko` | `3022f0320856f2798937d21d7c9d48f4660f6fb94899c00f76b9111158732d87` | `909cec3b8a5ac47cc35910915a4b99a5e36428baf18c082634212b02dd0d4a0f` | 104208 | `/home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod/imq/imq.ko` |
| 48 | K | `ros/lib/modules/6.18.60/kernel/drivers/net/macvlan.ko` | `1db0cd2d8c2786514505be9ede106ccfe469ccbcad324b6927f16ecd587f4f2b` | `40cf4d41849ecade2be5bb394c2fa8f75e3a09d78744f65a0df5470af396083e` | 255744 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/drivers/net/macvlan.ko` |
| 49 | K | `ros/lib/modules/6.18.60/kernel/drivers/net/ppp/ppp_generic.ko` | `9ad8b8d446e7e4fad5675067eb4b98609504817defa37968215dc7660d07cecc` | `f3d54a6b3fdff65a0e78ac0f387fa8129de47c360863ab4841a254aa31a90207` | 555888 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/drivers/net/ppp/ppp_generic.ko` |
| 50 | K | `ros/lib/modules/6.18.60/kernel/drivers/net/ppp/pppoe.ko` | `171c46d4ab4add0bbe0d3a9899d1cc4030b39c9f1aa95512f8e6a0d0abc3b7ba` | `ce3d4ff705beab88fd8070d6180abd7a83dd7eaaa112b5584a40bfd140732ce4` | 227960 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/drivers/net/ppp/pppoe.ko` |
| 51 | K | `ros/lib/modules/6.18.60/kernel/drivers/net/ppp/pppox.ko` | `130751ab52874cf63014d08c4e872ed27b551e6294b5faf2d44bac97e2467859` | `5a89976487376dbf03f44c24f39b395a515859aa6aa47dba89d9f182ca5e5748` | 64960 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/drivers/net/ppp/pppox.ko` |
| 52 | K | `ros/lib/modules/6.18.60/kernel/drivers/net/slip/slhc.ko` | `5824e9001668b71733471c95f488b2c8c0141d2722f252627165631d0b2edc3b` | `fd1f58c04f8c975d7962c809f88fd2aa96bd986975a19cd86bb8fc883df77791` | 84736 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/drivers/net/slip/slhc.ko` |
| 53 | K | `ros/lib/modules/6.18.60/kernel/drivers/net/wireguard/wireguard.ko` | `b97e1b90a9c0ca1a1e83783508910791eb63702fac8ed4b5c38ed9ac279decde` | `34adb17afe10338aa9d9cba51f02a1125a34ad506f3e681ea68b80ace14f44d6` | 1038512 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/drivers/net/wireguard/wireguard.ko` |
| 54 | K | `ros/lib/modules/6.18.60/kernel/lib/crypto/libchacha20poly1305.ko` | `81d1902de502324b8d915658fac4c11d2da10834802711b55668a3795bee01a0` | `c7427d82cd2d3a4ec3e1a95dcd61483f43b2e85f80231a091c8b954bba1b6b46` | 84624 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/lib/crypto/libchacha20poly1305.ko` |
| 55 | K | `ros/lib/modules/6.18.60/kernel/lib/crypto/libcurve25519.ko` | `3dcb3525819962c8350604deb9341582a13e46375d26be352ab1378f5d6f105e` | `957db39b227511b62aa80c25f063a57beddb85296b1aa8a1b9cc4eb9031e475f` | 274728 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/lib/crypto/libcurve25519.ko` |
| 56 | K | `ros/lib/modules/6.18.60/kernel/net/bridge/netfilter/ebt_802_3.ko` | `9731f48fef08ded8dc466175d72d0bfe2627a43cb0db610eae117f7272ca08b6` | `a7643754c9545faab3dc6504e8e64e3dc4c1a6715783b3cb592e3c7208b81a98` | 44112 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/net/bridge/netfilter/ebt_802_3.ko` |
| 57 | K | `ros/lib/modules/6.18.60/kernel/net/bridge/netfilter/ebt_arp.ko` | `f5d65e8798c9a698cfd016da192f2321685bca3a8e328941f53fc351544ae3f6` | `f309178ddb976dac153c6072c194c7b041c75d268afd2643ec6e78ab7129e14a` | 49160 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/net/bridge/netfilter/ebt_arp.ko` |
| 58 | K | `ros/lib/modules/6.18.60/kernel/net/bridge/netfilter/ebt_arpreply.ko` | `a48c44ca115c70f0bda1d02df01d49a9832595a72c2e88ebbf079a8a98f91e50` | `c8db92a0eb360937c2f3cd3335f89c3dab49ae4b6f7ea80c3ab28e27be7a6a0d` | 46360 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/net/bridge/netfilter/ebt_arpreply.ko` |
| 59 | K | `ros/lib/modules/6.18.60/kernel/net/bridge/netfilter/ebt_dnat.ko` | `95717f8c291cf8928a3957ba232d01cf8a9b84f48ddc4d9c2090089f65e26057` | `2492a7b9b2224c77f205858e471e7877452c7b6a89775dcb45fa4afac6e1ad00` | 45512 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/net/bridge/netfilter/ebt_dnat.ko` |
| 60 | K | `ros/lib/modules/6.18.60/kernel/net/bridge/netfilter/ebt_ip.ko` | `c1c752c47afc0ad4361588d08669090d18b009c22d63ae692af76834af141c9f` | `29f2ecb326908b85e42fff801e8b8c57326a6e6385bbca9c9416efdc30535282` | 46320 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/net/bridge/netfilter/ebt_ip.ko` |
| 61 | K | `ros/lib/modules/6.18.60/kernel/net/bridge/netfilter/ebt_ip6.ko` | `90abf8473f8876c0c5ff8b65f5f17f5ba8501c7d6c017ccd315a5f78da9e8938` | `b4561764e9a0750b7e271282b517fec385a0a5dc790d52218719a9fad737e9c5` | 47736 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/net/bridge/netfilter/ebt_ip6.ko` |
| 62 | K | `ros/lib/modules/6.18.60/kernel/net/bridge/netfilter/ebt_limit.ko` | `7a2379b17316b45ea9ec44127518d6bf3913eb74391569db8b8572f38ffe269a` | `a88546971470f80a3b797717beab65fc01140f022b559d6a8281f64be55699d2` | 54904 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/net/bridge/netfilter/ebt_limit.ko` |
| 63 | K | `ros/lib/modules/6.18.60/kernel/net/bridge/netfilter/ebt_mark.ko` | `531f40637866b91c64146544902b36dceec17333c921e00fb363b502ca404e5e` | `799ceeb9d93ae464c10bd8fa90f3e072e7c148a38dce59963ca467c7eab73cee` | 62592 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/net/bridge/netfilter/ebt_mark.ko` |
| 64 | K | `ros/lib/modules/6.18.60/kernel/net/bridge/netfilter/ebt_mark_m.ko` | `0b05ea7476e9a6f4355446d76d2a525464d1ed381544f24490a68aa9023eb206` | `326cdddc142548ffd1b38f79570a67ad0f3f027494f69f598f1160ab80733221` | 73720 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/net/bridge/netfilter/ebt_mark_m.ko` |
| 65 | K | `ros/lib/modules/6.18.60/kernel/net/bridge/netfilter/ebt_pkttype.ko` | `70b4106f2bae563dae2f214048b0c8563ce607edc29ae3fc4e8a316943eee293` | `fca21ab2c6b4c1a8a6b263a8c2d37b85babd6521b9a27570dd54fc57c13b16c7` | 42392 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/net/bridge/netfilter/ebt_pkttype.ko` |
| 66 | K | `ros/lib/modules/6.18.60/kernel/net/bridge/netfilter/ebt_redirect.ko` | `46bcb248cddc4001310feab82d1db9b95880c3d619530147fafea7c81eef41e0` | `a0cdcbac7cbf6e38152d2a94618e18bcfd74c243fcff514909415e069c73dc3d` | 44760 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/net/bridge/netfilter/ebt_redirect.ko` |
| 67 | K | `ros/lib/modules/6.18.60/kernel/net/bridge/netfilter/ebt_snat.ko` | `d226a6a1c34bf707488616ae0fde7d228a42dc1bba0540a4f12cb06c8cfa5d52` | `54e3e308ca54c4e8ddc8fbf0de26cc45f1c41413a2a332c0f532144f8b92aaa3` | 43280 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/net/bridge/netfilter/ebt_snat.ko` |
| 68 | K | `ros/lib/modules/6.18.60/kernel/net/bridge/netfilter/ebt_stp.ko` | `ca35acc007bb1dd296bd20019ebb5114849ac37800dd69b5aeeb731349c78bce` | `da1465cf4a46fab843cbb21cf0c83b555aa405aa64487f403c13fa0f3008589f` | 55840 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/net/bridge/netfilter/ebt_stp.ko` |
| 69 | K | `ros/lib/modules/6.18.60/kernel/net/bridge/netfilter/ebt_vlan.ko` | `d1696faf6230419d4e6012c8a2fcfedc0bdedd04c0b85d4d626f06ad78c7d039` | `aaa628e576ce0b85123e5440d6560cefe177740956b3317fc4fa2dd12003e8f6` | 45752 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/net/bridge/netfilter/ebt_vlan.ko` |
| 70 | K | `ros/lib/modules/6.18.60/kernel/net/bridge/netfilter/ebtable_filter.ko` | `18648752fb35cfcf1b262c0c7fb2cce94c4dabd123725c3f1835a617e547efb0` | `a50ca01701724bf25f15faae5fb53ec22949cd7246f65f54e8f20736eb1dccf2` | 46680 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/net/bridge/netfilter/ebtable_filter.ko` |
| 71 | K | `ros/lib/modules/6.18.60/kernel/net/bridge/netfilter/ebtable_nat.ko` | `2f94d923fc696a7229f929c650f8600698ab32c209624dbbea0409f2bc976c87` | `b38defbad002025f70d932e8b54341efed55ecba23da22fb825fc834288202a4` | 46584 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/net/bridge/netfilter/ebtable_nat.ko` |
| 72 | K | `ros/lib/modules/6.18.60/kernel/net/bridge/netfilter/ebtables.ko` | `2f4d4153059c0ef26fcb02e73c70fffeb1060e42ab872c3ad4bd289de9964526` | `c4c9044e5c854ce930b548dd1437a48c5ea784dd71a81fcb9a38f039197b6750` | 325920 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/net/bridge/netfilter/ebtables.ko` |
| 73 | K | `ros/lib/modules/6.18.60/kernel/net/ipv4/ipip.ko` | `124ef7aa9f9aae772e8bd97a6846d670d6c5a1981b78306875b0c22aa6f33909` | `f9479dc60dd13f4755f7274eb94bf199f36e110cb4dd59b94133ffad4d815b48` | 117824 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/net/ipv4/ipip.ko` |
| 74 | K | `ros/lib/modules/6.18.60/kernel/net/ipv4/udp_tunnel.ko` | `7c568b8b03e52af6dcdc1d4051786472c84678bb6941febdc6eb1ff22f13fbf7` | `4656e8182fc47043cd10c0329887d54827aa2440564598874b3634cfd5964f3a` | 179096 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/net/ipv4/udp_tunnel.ko` |
| 75 | K | `ros/lib/modules/6.18.60/kernel/net/ipv6/ip6_gre.ko` | `2e46801b8253a74c34b581730ef71b3d992d5b36a31fc1c4bf4fcab703872608` | `94009439022b66dd5f738d52073976df3f69af4f66fc5cb5e01d99a20426661f` | 311032 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/net/ipv6/ip6_gre.ko` |
| 76 | K | `ros/lib/modules/6.18.60/kernel/net/ipv6/ip6_tunnel.ko` | `dbe34debfa3521fa1e3cbd365461383c9f40ef44eebd92623d28ec63594d0362` | `386195f20d181ef55d0093193b7276016a0bd2faf4ea2037d0bcb264fdf24fbd` | 359128 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/net/ipv6/ip6_tunnel.ko` |
| 77 | K | `ros/lib/modules/6.18.60/kernel/net/ipv6/ip6_udp_tunnel.ko` | `17e5a96bea5f1d5b1c0ffd803948dacb833f758a67ea8762ebccb06bd6f2f9a6` | `e7f690b33de5eec4dbd2656af725e971855fa0f43efb14a6ebdb3e5ad9c13204` | 83680 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/net/ipv6/ip6_udp_tunnel.ko` |
| 78 | K | `ros/lib/modules/6.18.60/kernel/net/ipv6/sit.ko` | `084fe0958ffe2ced59b43bff3a2a824b1a14a4ebcbb39949af307cb9ee42b9d4` | `b8b1e0757c5f9387c6b8e3054f94b555d0dbdc79233c57f15cf7f7b6eae9eee9` | 266624 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/net/ipv6/sit.ko` |
| 79 | W | `ros/lib/modules/6.18.60/kernel/net/sched/cls_linear.ko` | `3e9a0b869f4c2cb08dc2bb604d442a5808360a0cbdf894dc9be938a87517c68b` | `e56ba72facc8c026c4adafe8e0e78056b00516b59f0a1697795b5b73e489d3aa` | 132592 | `/home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod/cls_linear/cls_linear.ko` |
| 80 | K | `ros/lib/modules/6.18.60/kernel/net/sched/sch_htb.ko` | `7481c3fe3b8d3c4913ac7673f596d98e8ad538da95c189a8f9b059aac843bf32` | `57769fdd0901129051fec38caf5f15afcf4f07398e680d6ee81a2278564f4a1a` | 242712 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/net/sched/sch_htb.ko` |
| 81 | SR | `ros/lib/modules/6.18.60/kernel/net/sched/sch_rate.ko` | `c8914178c2617e08f6ac3cc525d4df464b187e84c10cbf39c609ef09327db698` | `b23177ef2df752018a9b891ca627a204a0cd4e6cdfa79a2fa7a11d1b2646ceac` | 60424 | `/home/free/xg-ros/build/wp12f2/group3/sch_rate/sch_rate.ko` |
| 82 | W | `ros/lib/modules/6.18.60/misc/dot1x.ko` | `64b8627c9742bf942091c289f454bfcc390e6a737bfc4cfa193dfd7bb400fd3a` | `aacc2d441055d4d92e05ef7d31c0f49358169820f11686931537863abb471013` | 95352 | `/home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod/dot1x/dot1x.ko` |
| 83 | W | `ros/lib/modules/6.18.60/misc/pppoefp.ko` | `b1b99cc736133707340937413c69e54d0729bdd3f779788804f255dd45e9f1b0` | `85f10b1a9e75f8dd5d528f677f2a95cf2742e1d3d9e5044d69d2179e99b86afb` | 72288 | `/home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod/pppoefp/pppoefp.ko` |
| 84 | W | `ros/lib/modules/6.18.60/misc/romon.ko` | `5944e4b8d343c0feb4c213da76231fa20819d729c068afaa6ccfb98603adba54` | `3e3bac03ac0121550b90d967ed24f82dcaa4671053e61895f7e220f8d2e35dc1` | 73856 | `/home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod/romon/romon.ko` |
| 85 | W | `ros/lib/modules/6.18.60/misc/traffic_gen.ko` | `275df9a20d894360daae0739d898c10968e9551e75e0c9a5db16cfd118a5c6e5` | `27acc32f17c1e8f74e7f175fd05d99fb6fc8a52f753fcf5a09d670f4c9208a51` | 217256 | `/home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod/traffic_gen/traffic_gen.ko` |
| 86 | K | `ros/lib/modules/6.18.60/net/bridge/netfilter/ebt_802_3.ko` | `9731f48fef08ded8dc466175d72d0bfe2627a43cb0db610eae117f7272ca08b6` | `a7643754c9545faab3dc6504e8e64e3dc4c1a6715783b3cb592e3c7208b81a98` | 44112 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/net/bridge/netfilter/ebt_802_3.ko` |
| 87 | K | `ros/lib/modules/6.18.60/net/bridge/netfilter/ebt_arp.ko` | `f5d65e8798c9a698cfd016da192f2321685bca3a8e328941f53fc351544ae3f6` | `f309178ddb976dac153c6072c194c7b041c75d268afd2643ec6e78ab7129e14a` | 49160 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/net/bridge/netfilter/ebt_arp.ko` |
| 88 | K | `ros/lib/modules/6.18.60/net/bridge/netfilter/ebt_arpreply.ko` | `a48c44ca115c70f0bda1d02df01d49a9832595a72c2e88ebbf079a8a98f91e50` | `c8db92a0eb360937c2f3cd3335f89c3dab49ae4b6f7ea80c3ab28e27be7a6a0d` | 46360 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/net/bridge/netfilter/ebt_arpreply.ko` |
| 89 | K | `ros/lib/modules/6.18.60/net/bridge/netfilter/ebt_dnat.ko` | `95717f8c291cf8928a3957ba232d01cf8a9b84f48ddc4d9c2090089f65e26057` | `2492a7b9b2224c77f205858e471e7877452c7b6a89775dcb45fa4afac6e1ad00` | 45512 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/net/bridge/netfilter/ebt_dnat.ko` |
| 90 | K | `ros/lib/modules/6.18.60/net/bridge/netfilter/ebt_ip.ko` | `c1c752c47afc0ad4361588d08669090d18b009c22d63ae692af76834af141c9f` | `29f2ecb326908b85e42fff801e8b8c57326a6e6385bbca9c9416efdc30535282` | 46320 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/net/bridge/netfilter/ebt_ip.ko` |
| 91 | K | `ros/lib/modules/6.18.60/net/bridge/netfilter/ebt_ip6.ko` | `90abf8473f8876c0c5ff8b65f5f17f5ba8501c7d6c017ccd315a5f78da9e8938` | `b4561764e9a0750b7e271282b517fec385a0a5dc790d52218719a9fad737e9c5` | 47736 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/net/bridge/netfilter/ebt_ip6.ko` |
| 92 | K | `ros/lib/modules/6.18.60/net/bridge/netfilter/ebt_limit.ko` | `7a2379b17316b45ea9ec44127518d6bf3913eb74391569db8b8572f38ffe269a` | `a88546971470f80a3b797717beab65fc01140f022b559d6a8281f64be55699d2` | 54904 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/net/bridge/netfilter/ebt_limit.ko` |
| 93 | K | `ros/lib/modules/6.18.60/net/bridge/netfilter/ebt_mark.ko` | `531f40637866b91c64146544902b36dceec17333c921e00fb363b502ca404e5e` | `799ceeb9d93ae464c10bd8fa90f3e072e7c148a38dce59963ca467c7eab73cee` | 62592 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/net/bridge/netfilter/ebt_mark.ko` |
| 94 | K | `ros/lib/modules/6.18.60/net/bridge/netfilter/ebt_mark_m.ko` | `0b05ea7476e9a6f4355446d76d2a525464d1ed381544f24490a68aa9023eb206` | `326cdddc142548ffd1b38f79570a67ad0f3f027494f69f598f1160ab80733221` | 73720 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/net/bridge/netfilter/ebt_mark_m.ko` |
| 95 | K | `ros/lib/modules/6.18.60/net/bridge/netfilter/ebt_pkttype.ko` | `70b4106f2bae563dae2f214048b0c8563ce607edc29ae3fc4e8a316943eee293` | `fca21ab2c6b4c1a8a6b263a8c2d37b85babd6521b9a27570dd54fc57c13b16c7` | 42392 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/net/bridge/netfilter/ebt_pkttype.ko` |
| 96 | K | `ros/lib/modules/6.18.60/net/bridge/netfilter/ebt_redirect.ko` | `46bcb248cddc4001310feab82d1db9b95880c3d619530147fafea7c81eef41e0` | `a0cdcbac7cbf6e38152d2a94618e18bcfd74c243fcff514909415e069c73dc3d` | 44760 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/net/bridge/netfilter/ebt_redirect.ko` |
| 97 | K | `ros/lib/modules/6.18.60/net/bridge/netfilter/ebt_snat.ko` | `d226a6a1c34bf707488616ae0fde7d228a42dc1bba0540a4f12cb06c8cfa5d52` | `54e3e308ca54c4e8ddc8fbf0de26cc45f1c41413a2a332c0f532144f8b92aaa3` | 43280 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/net/bridge/netfilter/ebt_snat.ko` |
| 98 | K | `ros/lib/modules/6.18.60/net/bridge/netfilter/ebt_stp.ko` | `ca35acc007bb1dd296bd20019ebb5114849ac37800dd69b5aeeb731349c78bce` | `da1465cf4a46fab843cbb21cf0c83b555aa405aa64487f403c13fa0f3008589f` | 55840 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/net/bridge/netfilter/ebt_stp.ko` |
| 99 | K | `ros/lib/modules/6.18.60/net/bridge/netfilter/ebt_vlan.ko` | `d1696faf6230419d4e6012c8a2fcfedc0bdedd04c0b85d4d626f06ad78c7d039` | `aaa628e576ce0b85123e5440d6560cefe177740956b3317fc4fa2dd12003e8f6` | 45752 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/net/bridge/netfilter/ebt_vlan.ko` |
| 100 | K | `ros/lib/modules/6.18.60/net/bridge/netfilter/ebtable_filter.ko` | `18648752fb35cfcf1b262c0c7fb2cce94c4dabd123725c3f1835a617e547efb0` | `a50ca01701724bf25f15faae5fb53ec22949cd7246f65f54e8f20736eb1dccf2` | 46680 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/net/bridge/netfilter/ebtable_filter.ko` |
| 101 | K | `ros/lib/modules/6.18.60/net/bridge/netfilter/ebtable_nat.ko` | `2f94d923fc696a7229f929c650f8600698ab32c209624dbbea0409f2bc976c87` | `b38defbad002025f70d932e8b54341efed55ecba23da22fb825fc834288202a4` | 46584 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/net/bridge/netfilter/ebtable_nat.ko` |
| 102 | K | `ros/lib/modules/6.18.60/net/bridge/netfilter/ebtables.ko` | `2f4d4153059c0ef26fcb02e73c70fffeb1060e42ab872c3ad4bd289de9964526` | `c4c9044e5c854ce930b548dd1437a48c5ea784dd71a81fcb9a38f039197b6750` | 325920 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/net/bridge/netfilter/ebtables.ko` |
| 103 | K | `ros/lib/modules/6.18.60/net/ipv4/ipip.ko` | `124ef7aa9f9aae772e8bd97a6846d670d6c5a1981b78306875b0c22aa6f33909` | `f9479dc60dd13f4755f7274eb94bf199f36e110cb4dd59b94133ffad4d815b48` | 117824 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/net/ipv4/ipip.ko` |
| 104 | K | `ros/lib/modules/6.18.60/net/ipv4/netfilter/nf_socket_ipv4.ko` | `0b93d1d3ef65ff97dfc810a52ccf7e8091d2df770cbb6ceb3ea9a7eb6990a1b4` | `be8dfec91224f7d5f770854cdde763b44bc2bd51d65f7b53c93d02cf7f93c216` | 63736 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/net/ipv4/netfilter/nf_socket_ipv4.ko` |
| 105 | K | `ros/lib/modules/6.18.60/net/ipv4/netfilter/nf_tproxy_ipv4.ko` | `0143f3f219ff627c06494c471c458ce0b510d19169d365e76e8100467c9f673c` | `0d0c997135763fb1625baaed72a708b476f0b13b07f6f94246579a6c3a38e9de` | 66024 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/net/ipv4/netfilter/nf_tproxy_ipv4.ko` |
| 106 | K | `ros/lib/modules/6.18.60/net/ipv4/netfilter/nft_fib_ipv4.ko` | `d4db40040dac1045d46d5691702633575bf27e89db605125efab6eee17304f60` | `0ccb203447c1fbac3218db9a3a364a85aebb579e97c1f9d4885e33b314d42d61` | 87104 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/net/ipv4/netfilter/nft_fib_ipv4.ko` |
| 107 | K | `ros/lib/modules/6.18.60/net/ipv4/netfilter/nft_reject_ipv4.ko` | `5acc430deb4ec5622fd13b9cb337f930c79a3c8ba41254c744d012dc31bf1fc1` | `f791d3e4b720272786f55dd21fc4d3d96d2359f17f0800077190e125630891b1` | 69224 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/net/ipv4/netfilter/nft_reject_ipv4.ko` |
| 108 | W | `ros/lib/modules/6.18.60/net/ipv4/unicl.ko` | `62aa35de218cc08a9b34577bd0326fcf759b9efc790b97ee2a1ccc24ca4ce47c` | `73c24d98fa9afa44f0621eb8232a80ebd2e9acf421fb41e1162883c578abb4b2` | 553600 | `/home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod/unicl/unicl.ko` |
| 109 | K | `ros/lib/modules/6.18.60/net/ipv6/ip6_gre.ko` | `2e46801b8253a74c34b581730ef71b3d992d5b36a31fc1c4bf4fcab703872608` | `94009439022b66dd5f738d52073976df3f69af4f66fc5cb5e01d99a20426661f` | 311032 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/net/ipv6/ip6_gre.ko` |
| 110 | K | `ros/lib/modules/6.18.60/net/ipv6/ip6_tunnel.ko` | `dbe34debfa3521fa1e3cbd365461383c9f40ef44eebd92623d28ec63594d0362` | `386195f20d181ef55d0093193b7276016a0bd2faf4ea2037d0bcb264fdf24fbd` | 359128 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/net/ipv6/ip6_tunnel.ko` |
| 111 | K | `ros/lib/modules/6.18.60/net/ipv6/netfilter/nf_socket_ipv6.ko` | `fa89c7f9336056e334962eefdd6871c1d1d7f8a4aad3ab85d4b9777d215feed8` | `857a8f95e795530bfe1373d119b16545096a1efde8869d30e726c97f246d451e` | 56032 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/net/ipv6/netfilter/nf_socket_ipv6.ko` |
| 112 | K | `ros/lib/modules/6.18.60/net/ipv6/netfilter/nf_tproxy_ipv6.ko` | `d0ecd6ca8ea34bd285e7754b4b330aba01d2bbc97f6b663d64660aad79969ef6` | `2db981d7ff58db6224c89f56f2a36cf2c9d22c105af94cad9958a3f837f05fba` | 66792 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/net/ipv6/netfilter/nf_tproxy_ipv6.ko` |
| 113 | K | `ros/lib/modules/6.18.60/net/ipv6/netfilter/nft_fib_ipv6.ko` | `d272215618d1cc0930c218f02300d531e5e1b892ee213e67ebe1e558ec80bd80` | `cdc2427ef77a534d94eb26f7db08a57a1bb6a7f651b51b299e4779dbe232c8b6` | 71376 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/net/ipv6/netfilter/nft_fib_ipv6.ko` |
| 114 | K | `ros/lib/modules/6.18.60/net/ipv6/netfilter/nft_reject_ipv6.ko` | `1621c351a09f938e1e981018fbd3be4ac172b529bdca0152a3339b3ae37e7949` | `e65026699eecc8d30a958dd74a4fdb288ed72f197954d895687bc5c5b666df26` | 68536 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/net/ipv6/netfilter/nft_reject_ipv6.ko` |
| 115 | K | `ros/lib/modules/6.18.60/net/ipv6/sit.ko` | `084fe0958ffe2ced59b43bff3a2a824b1a14a4ebcbb39949af307cb9ee42b9d4` | `b8b1e0757c5f9387c6b8e3054f94b555d0dbdc79233c57f15cf7f7b6eae9eee9` | 266624 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/net/ipv6/sit.ko` |
| 116 | W | `ros/lib/modules/6.18.60/net/l2tp.ko` | `7df17ea3753c1a9e781f67ec9a793fcf61a4aa056ed40289b3e8222392d47ccf` | `46302af1598b827f18b7086636b118c0ae8fb4b8a2a75a030fc08d5ef714b8db` | 376784 | `/home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod/l2tp/l2tp.ko` |
| 117 | K | `ros/lib/modules/6.18.60/net/netfilter/nf_flow_table.ko` | `a9b17194917be83daab1c11d266341dbf5783382c868da6698dfa18931a0cac5` | `627307781668ea64974179230da553e08837a1ee79e18a6b24f098c00a888480` | 533136 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/net/netfilter/nf_flow_table.ko` |
| 118 | K | `ros/lib/modules/6.18.60/net/netfilter/nf_flow_table_inet.ko` | `f86710e9c03660127a2041187069fefe266f06e8370a6c7dcde95fef18dd7e92` | `9ce37bc70468e1ce3a415b4608b7da2e2e50aa6a7b5f0bc4d43a8f4413a02766` | 54696 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/net/netfilter/nf_flow_table_inet.ko` |
| 119 | K | `ros/lib/modules/6.18.60/net/netfilter/nf_log_syslog.ko` | `910bb7df5fa7b9c5728967d7b8d39c8758ad5b43021ffe686ebe7bac5270c46a` | `6cc05e13489aec3f89573b740fe76e8858af3a9193cdf761f362ea049bad7030` | 116888 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/net/netfilter/nf_log_syslog.ko` |
| 120 | K | `ros/lib/modules/6.18.60/net/netfilter/nf_tables.ko` | `f0f2da01e4ebfc986c613b8e0399baeb8b4c4d43c2eb86da30ccf42400b46208` | `ad140a2b8162ee2ea92015cbf3118bfbec95721130a44688c7ed6b03bea785f6` | 2900776 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/net/netfilter/nf_tables.ko` |
| 121 | K | `ros/lib/modules/6.18.60/net/netfilter/nft_chain_nat.ko` | `a3e5386d5d161df14b018da68f7cdbb6f5d04c0eb74072a2df57cde7ff0c1c91` | `fb41db37f6dfa7487c062da38b86fb14e26c17f27c1360ac9fd4f3347027b35e` | 57736 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/net/netfilter/nft_chain_nat.ko` |
| 122 | K | `ros/lib/modules/6.18.60/net/netfilter/nft_ct.ko` | `b40acf34378ebc8905b1ba2e29bdc7def7f7cedfd0f338a170f0dc664e3bf405` | `c6176cde0f5556c8333d90c2c47944f873abe5c3d33110e7f4132c6ce639e6d7` | 160792 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/net/netfilter/nft_ct.ko` |
| 123 | K | `ros/lib/modules/6.18.60/net/netfilter/nft_fib.ko` | `93d0a0fb849f36ab16490852a51eb3b7344f165da90b0f033dc84a5b3696577e` | `91d7dbc112e1239a03afa4c42681c2c2e3b1c0c563ac8c0bf7bdda2f432fc376` | 78368 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/net/netfilter/nft_fib.ko` |
| 124 | K | `ros/lib/modules/6.18.60/net/netfilter/nft_fib_inet.ko` | `f6c3282f22051506499e2fd1c1fe1e1018b86796076113a26d3cd2014fdfca7d` | `eafcd5e48542617027392df04582d74b33f40ac589458d9748b2c74ba84acf78` | 68016 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/net/netfilter/nft_fib_inet.ko` |
| 125 | K | `ros/lib/modules/6.18.60/net/netfilter/nft_flow_offload.ko` | `e224322d892ad6096e9b7167a77e2375e28604e1e44ca6b2c47c124eb18a3c82` | `f2c2811db3386fa879989d22ef30faee37a7b803a9fcf4b4662b77cec11976e5` | 89360 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/net/netfilter/nft_flow_offload.ko` |
| 126 | K | `ros/lib/modules/6.18.60/net/netfilter/nft_hash.ko` | `377a11c811e118c0aacff7648c8ddf6e84711939670afb5cba5d94794192c0a7` | `a20e43be044dff182ba806945b47ecef880492442dfff16f0b69d1dacc914f85` | 80672 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/net/netfilter/nft_hash.ko` |
| 127 | K | `ros/lib/modules/6.18.60/net/netfilter/nft_limit.ko` | `53ed89e8a858c2265748857cd20310a98fd21b13bda996c9dc5bc8fb92da9f8a` | `c554870f7136f55f13b9c1a1291b3fc8f1b576ca8604af48e74f33210be18461` | 113176 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/net/netfilter/nft_limit.ko` |
| 128 | K | `ros/lib/modules/6.18.60/net/netfilter/nft_log.ko` | `9bc379c9f88b3d7d8b237e60093f5a8cd896b799b57aa657515d387eff06b42b` | `718b9c414b9661dd36d00f6ea808970952ee3295e3583a44bfc03f45eef698ad` | 85912 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/net/netfilter/nft_log.ko` |
| 129 | K | `ros/lib/modules/6.18.60/net/netfilter/nft_masq.ko` | `eb2c11c482d3fe64b0dce855a60cfb63b436b1f9736239ad67cea3f5f83bc9f1` | `e9d8330e01928b262566784f1c6b65b96620ac3c8e7a0bd079644d6f5d931d58` | 59320 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/net/netfilter/nft_masq.ko` |
| 130 | K | `ros/lib/modules/6.18.60/net/netfilter/nft_nat.ko` | `78b9b3c741d8e9d56a65c1f7c6ac57426963b138cf698c8896927930a343b0df` | `7f2878424a3fce4bb3d02fdeb12edf54ccbbcfef4b3e260b8bdad17dea843b6a` | 68784 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/net/netfilter/nft_nat.ko` |
| 131 | K | `ros/lib/modules/6.18.60/net/netfilter/nft_numgen.ko` | `a71ca4493750c5c1f4d5d12192bf56f12fcd08b1c7220f361e71ec2b85917874` | `acce5c040d3188cfb7695551c88a0590c110229dbff7cc43dbc3ada235e00a80` | 83792 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/net/netfilter/nft_numgen.ko` |
| 132 | K | `ros/lib/modules/6.18.60/net/netfilter/nft_quota.ko` | `0b556010c9ebfd227a921ffb759c414dac1bf2fe7a10fd130f41de4727b5a1aa` | `15244073edede5279e00bd12a672d0881263f1b9e0df890a168baeee01d3028a` | 94512 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/net/netfilter/nft_quota.ko` |
| 133 | K | `ros/lib/modules/6.18.60/net/netfilter/nft_redir.ko` | `3611ab1577bedd3e28e4a9aea59d1ab3f1d7303e3bcc3fc1f5afd1de4b2e2b14` | `1eb22f094acb8a901bc6ca76f0e9a582a7aa04ccc7845a83cddd796a0da8d06a` | 60376 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/net/netfilter/nft_redir.ko` |
| 134 | K | `ros/lib/modules/6.18.60/net/netfilter/nft_reject.ko` | `2dd9bdf5528c2a2ec33057954449b01de124ebf36a139cb1dc20558062f24af2` | `95b5e050a4bef56a80ab4f33feacb74c3eae7385e412e1751fd2ac885bf24172` | 71824 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/net/netfilter/nft_reject.ko` |
| 135 | K | `ros/lib/modules/6.18.60/net/netfilter/nft_reject_inet.ko` | `e67160e72087faf539948814dc3a6a963925ec1ed0313a56776f62680e3c316b` | `0c17fb174f242dd9f54e7e910b5e85c338963c39a24d947fce7ee7c2e3e09a62` | 71624 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/net/netfilter/nft_reject_inet.ko` |
| 136 | K | `ros/lib/modules/6.18.60/net/netfilter/nft_socket.ko` | `2c536bc1e4eb2fa7d1af35cf0b8457e8769af90a02a61c50810d03a698e335fc` | `73554ac2d49a90471b8067a754289640d9dbbe63fdded87f98ad36f2522e42f4` | 76008 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/net/netfilter/nft_socket.ko` |
| 137 | K | `ros/lib/modules/6.18.60/net/netfilter/nft_tproxy.ko` | `9156f67d544ff515a8bdef1c2887b2f9aac675310935a5eb6bcd8c74a278ffa0` | `dfe6ec94e775236ae673f0c07fa694f2266d06284a52f93ca866cce2d4543254` | 75936 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/net/netfilter/nft_tproxy.ko` |
| 138 | K | `ros/lib/modules/6.18.60/net/netfilter/xt_LOG.ko` | `4512e3a89dec58ed019e5d1b5d9a4bef2c724c2fa5a3fbee5df4c713299ca69c` | `8fe444cb195a9666fc8a853cb7a08695367b4d1e1aed246de423df0a4c49edc0` | 49696 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/net/netfilter/xt_LOG.ko` |
| 139 | K | `ros/lib/modules/6.18.60/net/netfilter/xt_mac.ko` | `1ca408c1194b8d2a1e1c7fd5d7f7d4ed8a44c158ba39fdc6ede5471099f8ad9d` | `6cedddd8c8cc103665280cef636539b194524ad92a0f0955780a621c6f02a041` | 51584 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/net/netfilter/xt_mac.ko` |
| 140 | W | `ros/lib/modules/6.18.60/net/netfilter/xt_misc.ko` | `52775a186031ac6ae126c4d0d9fe302b45b8d8418af9dda29d3348b91cc61d13` | `1b8bcb5cfd5fae24eeef977f0308fb91e18e725824ec3774eddf30c40984064d` | 147064 | `/home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod/xt_misc/xt_misc.ko` |
| 141 | K | `ros/lib/modules/6.18.60/net/sched/act_gact.ko` | `a3340f9d3384166b2a1c4bcaf004631c64bea89aefb3e0ce940d4b80b76ca457` | `c713d7995dc5a411350d3f9326fac39e0583b8b3e87ef53d0d67da3149c4746f` | 99168 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/net/sched/act_gact.ko` |
| 142 | K | `ros/lib/modules/6.18.60/net/sched/act_mirred.ko` | `900dce847ab4ed28f4d3c11a3ee9970db0e18c324567e79c60273269f45b0ae7` | `b64eeaf82601ef16c76f92a7651b553bf33ddf053d28223d478b6580aad1cca3` | 148560 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/net/sched/act_mirred.ko` |
| 143 | K | `ros/lib/modules/6.18.60/net/sched/act_skbedit.ko` | `1d704e4b051847530556b24d94f02d0c973faaa5deae3f6135638fdfabcae868` | `e720783c24e2c9b24d182d7f2e875f0dc31a07758f8297a04760275c355d5daf` | 125368 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/net/sched/act_skbedit.ko` |
| 144 | K | `ros/lib/modules/6.18.60/net/sched/cls_basic.ko` | `d0311ddba337b9d0d8f87204cec7b59be3e58b7fb4fe1a49ef14aab7485ed543` | `20778c19cf4229eaab51499ec3d635dd1b654374128c586783ccc50305d07c2d` | 107240 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/net/sched/cls_basic.ko` |
| 145 | K | `ros/lib/modules/6.18.60/net/sched/cls_flow.ko` | `32640107004ae362cef7457f52556f1f7df86ac03a26c129a9c9f7e65b7a1ac0` | `baa57e1f5869f582f5d0fdd1293cde78a71679b5e862b6f0011342b56c63d13a` | 136064 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/net/sched/cls_flow.ko` |
| 146 | W | `ros/lib/modules/6.18.60/net/sched/cls_fw.ko` | `c6b9e53bd97fdc38f0b1d34b8135472bcc4f372eedb84b2e9a974a2ea2fa9cb9` | `1e752ba2859abda7bc7a610b429ca1a0184b353ed64ee94be9629a4fa62e52fd` | 117600 | `/home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod/cls_fw/cls_fw.ko` |
| 147 | W | `ros/lib/modules/6.18.60/net/sched/cls_linear.ko` | `3e9a0b869f4c2cb08dc2bb604d442a5808360a0cbdf894dc9be938a87517c68b` | `e56ba72facc8c026c4adafe8e0e78056b00516b59f0a1697795b5b73e489d3aa` | 132592 | `/home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod/cls_linear/cls_linear.ko` |
| 148 | K | `ros/lib/modules/6.18.60/net/sched/cls_matchall.ko` | `127fc0195ea5ce8bcbdb7cca931739e3bc294d51b907f81fdbb5327d6d2b67b6` | `1c536f94c8570f7abbdf99d7c9f657a7753a8750681c5f900538deca96fccf92` | 101768 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/net/sched/cls_matchall.ko` |
| 149 | K | `ros/lib/modules/6.18.60/net/sched/cls_route.ko` | `7782e8202f7d3daf9a045aa8896da19c86897cffb9f72dbd1cc9e0c85ee63674` | `428b0aceb396bb05ecd0d75c5665bf67aac654f565a5ce57c0c66a22ac7c7c66` | 135016 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/net/sched/cls_route.ko` |
| 150 | K | `ros/lib/modules/6.18.60/net/sched/cls_u32.ko` | `feafeb0d5677b63b885e151323ed5b5c3a508a21f03fc618355d3792c3ec5d06` | `1428a6319da85a4a827de7fad9246157f8f6980aab8825645417b7da9efe229e` | 187576 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/net/sched/cls_u32.ko` |
| 151 | K | `ros/lib/modules/6.18.60/net/sched/em_u32.ko` | `086dab419594248b64843ae7400a43c4cb50ea409abe3449cc39cefb6546080f` | `86dc3af5fbe06fe88bb36cf9de761fefbfa075a7119b68849e9d3ad96e574a39` | 40160 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/net/sched/em_u32.ko` |
| 152 | K | `ros/lib/modules/6.18.60/net/sched/sch_cake.ko` | `e1e176a78f23cb3e21a1214bcb795ba05c235c6a1403da228aa3072d572231d4` | `b75b30e8c1c7cdb83eea9163ffaa71eb78c75a6b439be636c889a89663462c56` | 305200 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/net/sched/sch_cake.ko` |
| 153 | K | `ros/lib/modules/6.18.60/net/sched/sch_hfsc.ko` | `01ae44c4435a5f50745d6dc159792ba1b73721d58bed2bbe9b4554aa32b37cd6` | `ea93ec49512eacc0d28cf564a972f10fb5fc9d318f379587789c91c5dd25190f` | 177080 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/net/sched/sch_hfsc.ko` |
| 154 | K | `ros/lib/modules/6.18.60/net/sched/sch_htb.ko` | `7481c3fe3b8d3c4913ac7673f596d98e8ad538da95c189a8f9b059aac843bf32` | `57769fdd0901129051fec38caf5f15afcf4f07398e680d6ee81a2278564f4a1a` | 242712 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/net/sched/sch_htb.ko` |
| 155 | K | `ros/lib/modules/6.18.60/net/sched/sch_ingress.ko` | `1909ca46e4d331d9164087e55ce8da482bdc90229049b7ee26219950aa839ede` | `21a94eba497556bac657cdecfa3eb30d96e6ebe8f3a86d0ca123c9dfe403c14c` | 94448 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/net/sched/sch_ingress.ko` |
| 156 | SR | `ros/lib/modules/6.18.60/net/sched/sch_rate.ko` | `c8914178c2617e08f6ac3cc525d4df464b187e84c10cbf39c609ef09327db698` | `b23177ef2df752018a9b891ca627a204a0cd4e6cdfa79a2fa7a11d1b2646ceac` | 60424 | `/home/free/xg-ros/build/wp12f2/group3/sch_rate/sch_rate.ko` |
| 157 | K | `ros/lib/modules/6.18.60/net/sched/sch_tbf.ko` | `6b072fa22f997a2228072953f5d8b312a53f7fa926b3d4de481e5fbf33b03cd6` | `1c5cebdb44852d41143ba03fc9cba2c84d705500960ad2edcc4575e95344ab80` | 129864 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/net/sched/sch_tbf.ko` |
| 158 | W | `ros/packet_hook.ko` | `edc61bbab8e466aac326da3ba2e944073bc3d7d3e857b244971ba89d3be09099` | `85c8a815610c847da875242d92a57591f5d8fa63f97e5cd59b75d9ef01b5e804` | 1293808 | `/home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod/packet_hook/packet_hook.ko` |
| 159 | W | `ros/phy_helper.ko` | `c4aa9dd7c9151ac6b05e94cdb2c48a968163c1a35e808d9d6c8ffa229ba50115` | `7b366130fba6bbc2eab141bce8242bee58f994619d298c753dd7aa47f9e4f524` | 744336 | `/home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod/phy_helper/phy_helper.ko` |
| 160 | PI | `ros/portinfo.ko` | `ab272b88de3cedd361e147b7cf2e80b94c66ee0ba6752b79cdf2d03e2e9bcdeb` | `260c0d312754cba8d35185b2711205528b767ee4d57cfd1bc64709ab485f3bbd` | 101808 | `/home/free/xg-ros/build/wp12f2/group3/portinfo-build/portinfo-board/portinfo_eth5.ko` |
| 161 | K | `ros/sch_htb.ko` | `7481c3fe3b8d3c4913ac7673f596d98e8ad538da95c189a8f9b059aac843bf32` | `57769fdd0901129051fec38caf5f15afcf4f07398e680d6ee81a2278564f4a1a` | 242712 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/net/sched/sch_htb.ko` |
| 162 | SR | `ros/sch_rate.ko` | `c8914178c2617e08f6ac3cc525d4df464b187e84c10cbf39c609ef09327db698` | `b23177ef2df752018a9b891ca627a204a0cd4e6cdfa79a2fa7a11d1b2646ceac` | 60424 | `/home/free/xg-ros/build/wp12f2/group3/sch_rate/sch_rate.ko` |
| 163 | K | `ros/sit.ko` | `084fe0958ffe2ced59b43bff3a2a824b1a14a4ebcbb39949af307cb9ee42b9d4` | `b8b1e0757c5f9387c6b8e3054f94b555d0dbdc79233c57f15cf7f7b6eae9eee9` | 266624 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/net/ipv6/sit.ko` |
| 164 | W | `ros/switch.ko` | `92681cf805fd20a0f7e494df6da6941b7a138dbd3c3e6fb728680cb48109bd9d` | `1803b466370e3d70134b4cf26cbedaf5c95a6a6b1bf9483063de8c1c8b028071` | 549176 | `/home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod/switch/switch.ko` |
| 165 | W | `ros/xt_misc.ko` | `52775a186031ac6ae126c4d0d9fe302b45b8d8418af9dda29d3348b91cc61d13` | `1b8bcb5cfd5fae24eeef977f0308fb91e18e725824ec3774eddf30c40984064d` | 147064 | `/home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod/xt_misc/xt_misc.ko` |
| 166 | K | `roscompat.ko` | `6084135c74d14e3f3ab526272b2f6f11ac145a91b012fceef427c3cf753091d3` | `76849ce92f698c9e8df446aea712d667b57c9f1e3cf2ae3cdd53f6ce40ec38ab` | 375016 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/drivers/misc/roscompat/roscompat.ko` |

## 15.4 Task D：ITS / FIT / tftp

| 对象 | 大小 (B) | SHA-256 |
|---|---:|---|
| `$B/xg-md-fwdfast-p0-wp12f.its` | 1,186 | `a98ed31640d9958993faab05dc9cc5ebe2950e78a16fb9da116da604b9e5a5e7` |
| `/srv/tftp/xg-md/xg-md-fwdfast-p0-wp12f.itb` | 126,281,703 | `61939a7edb54fe568dcff95730070ba5f6a726114646cbb42178dc205406a043` |

- ITS 相对 wp12e 仅 2 行变化：`description` 与 ramdisk `data` 路径（`$S/evidence/wp12f_its.diff`）。kernel = #138 `Image.gz`（`d35d23db…`）；fdt = `xg-md-fp-p0-wp9dbg.dtb`（`61c47d1d…`）；ramdisk = wp12f cpio；load 分别 `0x82000000` / `0x8FC00000` / `0x90000000`。
- `mkimage -l` 与 `dumpimage -l` 输出逐字节相同（`wp12f_mkimage_l.txt` / `wp12f_dumpimage_l.txt`）。
- FIT 成员哈希与输入逐一匹配（`wp12f_fit_member_hashes.txt`）：fdt `61c47d1d…`、kernel `d35d23db…`、ramdisk `c7a0a42bc46e2a39ac662b075c9c1b55120535f12164079f318cd2f248b8790e`。

### 15.4.1 Layout（6 区间）

```text
FIT file: /srv/tftp/xg-md/xg-md-fwdfast-p0-wp12f.itb
FIT size: 126,281,703 B = 0x0786E7E7
DRAM: [0x80000000, 0xA0000000) 512 MiB

Region table (half-open intervals [start,end)):
region         start  end(excl)      end-1         size   2MiB-aligned  in DRAM
FIT src   0x88000000 0x8F86E7E7 0x8F86E7E6  126,281,703           True     True
kernel    0x82000000 0x84822808 0x84822807   42,084,360           True     True
fdt       0x8FC00000 0x8FC05ED9 0x8FC05ED8       24,281           True     True
ramdisk   0x90000000 0x967FE5E0 0x967FE5DF  109,045,216           True     True

Pairwise overlap matrix (OK = disjoint):
  FIT src  vs kernel  : OK
  FIT src  vs fdt     : OK
  FIT src  vs ramdisk : OK
  kernel   vs fdt     : OK
  kernel   vs ramdisk : OK
  fdt      vs ramdisk : OK

Key margins:
  FIT source end -> fdt load     : 3,741,721 B (0x00391819)
  fdt end -> ramdisk load        : 4,170,023 B (0x003FA127)
  ramdisk end -> DRAM top        : 159,390,240 B (0x09801A20)
  kernel end -> FIT source start : 58,578,936 B (0x037DD7F8)

Supplementary: FIT kernel member (gzip) destination:
  0x82000000 + 17,210,413 = 0x83069C2D; vs FIT base 0x88000000 -> OK (margin 0x04F963D3)

RESULT: PASS
```

- FIT 源末端 → fdt load：**3,741,721 B = 0x00391819（约 3.568 MiB）**，仍为充裕正值。
- 相比 wp12e：kernel gz `+436,849 B`、ramdisk `+21,512 B`，FIT `+458,364 B`（125,823,339 → 126,281,703），余量由 4,200,085 B 降至 3,741,721 B。

### 15.4.2 `/srv/tftp` 保护

- 前后快照（大小|mtime|sha256）：`wp12f_tftp_protected_before.txt` / `_after.txt`，diff 为空。
- `m22.itb`（`a7e1c617…`）、`wp11d`（`0e1cf3a4…`）、`wp12b`（`9aa6a8aa…`）、`wp12c`（`35d00cd3…`）、`wp12d`（`d7ccdb9f…`）、`wp12e`（`9181f559…`）、DTB（`61c47d1d…`）均未变；`/srv/tftp/xg-md` 仅新增 `xg-md-fwdfast-p0-wp12f.itb`。

## 15.5 回滚

- 直接启动未改动的 `/srv/tftp/xg-md/xg-md-fwdfast-p0-wp12e.itb`（`9181f559…`）即可回到 #137 基线镜像。
- 本次唯一 tftp 新增文件为 `xg-md-fwdfast-p0-wp12f.itb`，可按需删除；其余受保护文件均未触碰。
- 内核回滚路径仍按 §12（三个 patch 的 `-R` + `dotconfig_wp137_backup`）。

## 15.6 Boot #7 预检（wp12f 最终镜像版；扩展 §11）

> 前置已满足：wp12f 镜像已产出并验证；纪律照旧（R-06 单飞、行为级身份验证、断电 ≥30 s、RAM-only `write-sect=0`、避开管理口 `lan4`、逐次台账与串口证据）。

### 15.6.1 启动与基线

- `uname -a` 显示 `6.18.60 #138 SMP`；串口 banner 与 §5.2 一致（`#138 SMP Tue Dec  1 16:35:37 CST 2026`）。
- 18/18 目标模块 Live：`packet_hook、phy_helper、switch、air_en8811h、en7581_fp、xt_misc、cls_linear、cls_fw、ebtables、ebtable_filter、ebtable_nat、portinfo_eth5、ipip、sit、ip6_tunnel、ip6_gre、sch_htb、imq`；全部为 0x4C0 #138 构建。
- `imq: 24 devices imq0..imq23, hooks=on, self-retained`。
- WireGuard `WireGuard 1.0.0 loaded` + 5 模块 auto-Live（`wireguard`、`ip6_udp_tunnel`、`udp_tunnel`、`libcurve25519`、`libchacha20poly1305`）。
- 说明：`nf_reject_ipv4/6` 为内核内建（`=y`），不应也无法作为模块加载；initrd 中保留的旧 `.ko` 仅为历史遗留，不参与 `ros.insmod` 列表。
- 诊断保留：`dmesg | grep 'wg_ros:'`、`SW_VLAN_*`、`TODO: implement …` 均未移除。

### 15.6.2 WG 路由闭环 G1–G9（`$S/wg/wp12e_wg_route_rea.md` §7）

按该文档逐门执行 G1–G9：G2 抓 `RTM_NEWNEXTHOP`/`RTM_NEWROUTE` 验证 `nh_flags=0x40` 接受与 `RTA_NH_ID`；G3/G4 验证 10.220 前缀解析到 `dev wgN` 且 `ip route get` 不返回 EINVAL；G5/G6 容器与 ROS 双向 ping 3/3；G7 `/ip route print detail` 真实路由 active；G8 删除 peer/接口/地址后无残留、`/export` diff 0、`write-sect=0`；G9 ether3 peer 与管理面回归。

### 15.6.3 PPPoE 会话 T0–T4（`$S/ppp/wp12e_pppoe_rea.md` §7）

- 实验室 peer 保持运行：OpenWrt `pppoe-server`，`AC-Name=XG-LAB-AC`、`service=xg-lab`、`-L 10.70.0.1 -R 10.70.0.100 -N 4`、PAP；凭据仅在 peer 侧 env（600），不写入文档。
- T0 发现 AC（`/interface pppoe-client/scan interface=ether3 service-name=xg-lab`）→ 必须列出 `XG-LAB-AC`。
- T1 建会话 `ppp-lab`（`interface=ether3 user=$PPP_USER password=$PPP_PASS service-name=xg-lab ac-name=XG-LAB-AC profile=default add-default-route=no use-peer-dns=no keepalive-timeout=30`）：`/ppp active print detail` 出现会话、`/ip address` 出现 10.70.0.100/32、peer 记录 PAP 成功。
- T2 板↔peer 双向 ping 5/5，接口字节计数真实增长。
- **T3 错误口令负向对照**：建 `ppp-lab-bad`，期望无会话、`/ppp active` 空、无 10.70.0.100、peer 记录 PAP 失败（允许“发现成功但认证失败”）。
- T4 删除 `ppp-lab`/`ppp-lab-bad`；`/export terse` 相对本 boot 基线 0 增 0 删；`write-sect-since-reboot=0`；0 新 Oops；锁释放。
- 判据：只有“真实会话 + 双向数据面”算 PASS；若仍出现 `could not change channel MTU` 且会话失败，按 SMTU 致命重新诊断（#138 D5 已证明 case 存在）。

### 15.6.4 VRF 双变体复测（`$S/wp12e_baseline_exemptions.md` §4.6）

- 变体 1（官方 parity 负向）：`/ip vrf add name=tc-vrf interfaces=lo` → VRF netdev 创建成功，`lo` enslave 被官方规则拒绝（`Can not enslave loopback device to a VRF` / `-EOPNOTSUPP`），与 5.6.3 一致，不是回归。
- 变体 2（物理接口）：`/ip vrf add name=tc-vrf interfaces=ether2`（或 `lan2`，避开 `lan4`）→ 创建成功、`/ip vrf print detail` 可见、可删除。
- 若 `add` 报 `failed to create device`，按新失败重新诊断，不得回退为“基线豁免”。

### 15.6.5 B.4 `/switch` 两命令复测

```text
/interface ethernet switch rule reset-counters
/interface ethernet switch rule reset-counters-all
```

- 不得追加 `print`（历史误用导致 `bad command name reset-counters` 假阴性）；若出现交互确认回答 `n`。判据：命令被接受、无 `bad command name`。

### 15.6.6 kprobe H1 归因（tracefs；#138 首次可用）

```sh
mount -t tracefs tracefs /sys/kernel/tracing 2>/dev/null || true
ls -l /sys/kernel/tracing/kprobe_events          # 板上 mount-tracefs 检查（本波 D4）
grep -E ' en7581_gsw_port_(add_vlan|del_vlan|set_vlan_opts)$| gsw_vlan_update$' /proc/kallsyms
cd /sys/kernel/tracing
echo 'p:vtu_h1 en7581_fp:gsw_vlan_update vid=%x2 flags=%x3' >> kprobe_events
echo 'p:vtu_h1a en7581_fp:en7581_gsw_port_add_vlan vid=%x2 flags=%x3' >> kprobe_events
echo 'p:vtu_h1d en7581_fp:en7581_gsw_port_del_vlan vid=%x2' >> kprobe_events
echo 'p:vtu_h1o en7581_fp:en7581_gsw_port_set_vlan_opts flags=%x1' >> kprobe_events
echo 1 > events/kprobes/enable
echo 1 > options/stacktrace
# 重跑 bridge add / port add / set vlan-filtering / bridge vlan add / port remove 序列
cat trace | tail -200      # 判读 common_comm/common_pid/stack
```

- 判读：`common_comm/common_pid` 给出触发进程；若栈含 `do_vfs_ioctl → switch_port_ioctl_private` 则为用户态；若为 net/bridge2 的 tid 且静态语料无调用点，则支持 H2。
- **板上必检**：`mount -t tracefs tracefs /sys/kernel/tracing` 后存在 `/sys/kernel/tracing/kprobe_events`，且 `grep register_kprobe /proc/kallsyms` 有符号。

### 15.6.7 既有回归

`IT-QOS-01`（simple/tree 双向、`reset-counters-all`）、`IT-FW-01`、`IT-BR-01/02`、管理面 3/3、`/export` diff 0、`write-sect=0`、0 Oops。

## 15.7 开放问题 / 偏差登记（本轮）

| # | 项 | 结论/处理 |
|---|---|---|
| 1 | wp12e 非 5.6.3 payload 168 个，简报预期 166 | **已解释**：168 − 2 个 `nf_reject_ipv{4,6}.ko`（`=y` 内建遗留，0x2C0，2026-11-17） = 166；二者保留原 payload |
| 2 | `$K` 内 `nf_reject_ipv{4,6}.ko` 为 0x2C0 旧件 | #138 `.o` 已重编但 `.ko`/`.mod.o` 未重链；因配置内建、initrd 不加载，按“只部署 #138 模块”原则不纳入；未改 `$K` |
| 3 | 组(3) portinfo 首次构建失败 | `portinfo_eth5.c` 相对包含 `../portinfo/portinfo.c`；保留 `portinfo-build/{portinfo,portinfo-board}` 布局后 clean 重建 `rc=0`，非源码问题 |
| 4 | 组(3) 的构建系统 | 均为标准外部模块 kbuild（`make -C $K M=... modules`）；xpon 需 frontends include + symvers；trex 无外部依赖；未使用 PONWRT 整树编译 |
| 5 | 166 个新 payload 的 ABI | 全部 `this_module=0x4C0`、vermagic `6.18.60 SMP mod_unload`；满足 `kernel/module/main.c` 的 section-size 校验 |
| 6 | 镜像回退 | 启动 wp12e.itb（`9181f559…`）即可；wp12f.itb 为唯一新增 tftp 文件 |

## 15.8 自校验

1. 本节与 §15.1–§15.4 的所有哈希均为服务器 2026-12-01 17:0x–17:15 CST 实测。
2. `$S/kernel/SHA256SUMS.wp12f_build` 已追加本波全部新证据/产物条目，并更新本笔记的新哈希；`sha256sum -c` 全部 OK。
3. `$W` 源 manifest 重建结果 197 文件、`09b86a3f80d9c59ce8d25b8d0b0267f9a70128dff218a43af87e39e6ae9770f6`，与上一波一致；源码零改动，Windows 镜像无需同步。
4. `$K` 关键对象哈希与 §5.1 完全一致；本波未在 `$K` 内执行构建。
5. `/srv/tftp` 受保护文件哈希+mtime 前后一致；仅新增 wp12f.itb。

（Option-A 完成轮记录结束）

