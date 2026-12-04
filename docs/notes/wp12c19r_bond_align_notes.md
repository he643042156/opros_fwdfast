# WP12c19r — C19 阻断项 1：bonding up-从设备官方对齐（S-1）研究报告与 QEMU 验证

- 角色：服务器侧波次 agent（C19 blocker 1；**未接触真板**，板保持断电）
- 日期：2026-12-04（CST）/ 2026-12-03（UTC）
- 内核：`6.18.60 #140`（`Image.gz 14d27265…`）；官方用户态 RouterOS 7.26beta7
- 冻结纪律：零 git、官方二进制零改动、`$K/Module.symvers` 保护（`8d6da9db…`）每次构建后已恢复
- 结论：**服务器侧/QEMU PASS**；真板复验留给下一上板波次（本波不持板）

---

## 0. 结论速览

| 项 | 判定 | 一句话 |
|---|---|---|
| 官方 5.6.3 `bond_enslave` 语义 | **已裁决** | up 从设备：入口快照 IFF_UP → `dev_close()` → 设置主体前 `dev_open()` 重新打开；成功保持 up；失败尾 `if (was_up) dev_open()` 恢复。**不存在** "Device can not be enslaved while up" 分支 |
| 官方 `bond_release` 语义（对照） | 已裁决 | 入口快照 IFF_UP，release 尾部 `dev_close()`，若入口 up 则 `dev_open()` 恢复（与 stock 不同，见 D-3） |
| stock 6.18 漂移 | **D-1 为阻断** | `bond_main.c:1914–1918` 对 IFF_UP 直接 `-EPERM`；其余 D-2…D-14 逐点清点，均非 C19 enslave 阻断 |
| S-1 patch | **已交付** | 单 hunk：`if (IFF_UP) dev_close(slave_dev);`，删除 `-EPERM`；文件 `$S/switch/patches/wp12c19r_bond_enslave_align.patch`（`177dfc0a…`） |
| `CONFIG_BONDING` | **=m** | 可独立重建 `bonding.ko`，未触碰 `Image.gz` |
| 构建 | **PASS** | patched `bonding.ko` = `6b806fa7…`（1,280,080 B），vermagic `6.18.60 SMP mod_unload aarch64` |
| QEMU 回归 | **0 FAIL** | 5 个 boot 的合并门全部 `RESULT … /0`；C19 gate **37/37**；仅见既有 `packet_hook` WARN trace（非本波引入） |
| QEMU 官方 CLI A/B | **PASS** | 同一 keep-ports 夹具：patched → CLI 建 bond/加 up 从设备全部成功、`LAG group 0 enabled: ports 3+4`、`PTGC0=0x00004311`；stock → 复现板级 `-EPERM`、`PTGC0=0x00001012` |
| 内核树终态 | **patch 已回退** | `bond_main.c` 恢复 `16005e43…`；`Module.symvers` 恢复 `8d6da9db…`；树内 `bonding.ko` 保留 patched 构建件 `6b806fa7…`（权威副本在 staging） |
| 真板 | **待下一波** | F-38-02（EN7581 PTC/PTGC 真硅读恒 0）与本阻断项相互独立，仍未闭环 |

---

## 1. 证据基座

| 类别 | 路径 | 哈希/身份 |
|---|---|---|
| 官方 5.6.3 `bonding.ko` | `work/rootfs/lib/modules/5.6.3/kernel/drivers/net/bonding/bonding.ko` | sha256 `a316a3a964025f60ca383b0ba3c5471d6425171259e4ce402932f3c31132b42c`，164,416 B |
| 官方 bonding REA 语料 | `work/pseudocode/lib__modules__5.6.3__kernel__drivers__net__bonding__bonding/`（REA/Ghidra 12.2） | `decompile-index.json` `target_sha256=a316a3a9…` |
| 官方 `net` 用户态 | `work/rootfs/nova/bin/net` | sha256 `fc7ab1e5a2ac23ad363a9239bd15ca71440932f12adda264653d894be9029c95`，1,846,012 B |
| net REA 语料 | `work/pseudocode_user/nova__bin__net/`（REA/Ghidra 12.2，8329 函数） | `target_sha256=fc7ab1e5…` |
| 板级证据（Boot #38） | `$S/board21_wp12c38/`；报告 `wp12c38_board38_report.md`（`e1951717…`）、REA 注记 `55_g5diag/rea_vendor_bond_enslave.md`（`642d6645…`）、串口 `logs/serial_boot38_attempt3.log`（`e38d72be…`）、`55_g5diag/dmesg_after.txt`（`4127d295…`） | 见上 |
| 最终 board initrd（Boot #38） | `$S/wp12c38_prep/build/initrd-fp-p0-wp12c38-mem.cpio` | 成员 `ros/lib/modules/6.18.60/.../bonding.ko` = **stock** `f52ec640…`（1,275,648 B） |
| 内核源码 | `$K/drivers/net/bonding/bond_main.c` | 原始 `16005e43…`；本波改动 `0a51f5dd…`（已回退） |

> 说明：官方 `bonding.ko` 的 REA 函数名来自模块符号表；语料地址为 VA。net 语料同理（ARM32 PIE，地址空间见 `decompile-index.json`）。

---

## 2. 官方 5.6.3 `bond_enslave` 语义裁决（REA 主体，地址+行号）

函数：`bond_enslave` @ **`0x1033fc`**（body `0x1033fc–0x103e67`），语料文件
`functions/0x1033fc.c`（sha256 `1e103dc7ebb94170090cb0d9dea76ef8b0b49d7a6246abb4293f2fb3dc09c4b6`）。

### 2.1 入口与 up-从设备路径

| 行 | 伪代码（节选） | 语义 |
|---:|---|---|
| 38 | `uVar7 = *(uint *)(param_2 + 0x218);` | 读取 `slave_dev->flags`（`net_device+0x218`；偏移解释为高置信推断，见 §11） |
| 78 | `uVar2 = uVar7 & 1;` | `was_up = flags & IFF_UP` |
| 79–80 | `if ((uVar7 & 1) != 0) { dev_close(param_2); }` | **up 从设备先 `dev_close()`，随后继续** |
| 183 | `if ((uVar2 == 0) \|\| (iVar8 = dev_open(param_2,0), iVar8 == 0)) {` | `was_up` 时在设置主体前 **重新 `dev_open()`**；down 从设备则不打开 |
| 344 | `netdev_info(param_1,"(slave %s): Enslaving as %s interface with %s link\n", ...)` | 成功日志；**没有** up 拒绝文本 |
| 346–347 | `bond_queue_slave_event(plVar10); return 0;` | 成功返回，从设备保持打开（若 was_up） |

### 2.2 预检与错误路径（RouterOS net 流程可能命中的点）

按执行顺序（伪代码行号）：

1. 无链路监控能力 → `netdev_warn("(slave %s): no link monitoring support")`（行 40–44）。
2. `netdev_is_rx_handler_busy()` → `-EBUSY`（`-0x10`），文本 "Device is in use and cannot be enslaved"（行 46–56）。
3. `bond == slave` → `-EPERM`（行 58–64）。
4. VLAN challenged 且 bond 已启用 VLAN → `-EPERM`（行 66–77）。
5. **IFF_UP → `dev_close`（行 78–80）**。
6. 首从设备类型切换：`NETDEV_PRE_TYPE_CHANGE(0xf)` → `dev_uc_flush`/`dev_mc_flush` → `ether_setup` 或复制 type → `NETDEV_POST_TYPE_CHANGE(0x10)`；通知器拒绝 → "refused to change device type"（行 81–108）。
7. 与既有从设备类型不同 → `-EINVAL`（行 109–120）。
8. Infiniband 且非 active-backup → `-EOPNOTSUPP`（行 121–133）。
9. 从设备不支持设置 MAC：告警；active-backup 且 fail_over_mac 未激活时按 stock 同族逻辑处理（行 134–160）。
10. `NETDEV_JOIN(0x14)`；首从设备且 `addr_assign_type==NET_ADDR_RANDOM(1)` → `FUN_001010ac`（bond_set_dev_addr）；失败转错误尾（行 162–169）。
11. 分配 slave、`slave_dev->flags |= IFF_SLAVE(0x800)`、`dev_open()`（见 2.1）。
12. 主体：vlan ids → stats → 模式相关（RR/AB/802.3ad/TLB/ALB）→ 关 LRO → `netdev_rx_handler_register` → `netdev_master_upper_dev_link(...,&lag_upper_info,...)` → promisc/allmulti → mc/uc sync → `slave_cnt++` → carrier → active 选择 → 成功日志/事件（行 170–347）。

错误尾（行 348–411）：`dev_open` 失败 → `netdev_err("(slave %s): Opening slave failed\n")`；清 IFF_SLAVE；释放 slave；首从设备回退 bond 类型；**`if (uVar2 != 0) dev_open(param_2,0);`（行 410）恢复原 up 状态**。

**裁决**：官方 5.6.3 对 up 从设备的行为是
**`dev_close` → 设置 → `dev_open` → 成功保持 up**；错误时**恢复 up**。其日志面只有成功 `Enslaving as …` 与失败 `Opening slave failed`，**不存在** "Device can not be enslaved while up"。这与板级 Boot #38 的 stock 行为（直接 `-EPERM`）形成明确对照。

### 2.3 与 bond master IFF_UP 的关系

官方 `bond_enslave` **不检查** bond master 的 IFF_UP；up/down 的 master 均可 enslave。从设备 `dev_open()` 与 master 状态无关。RouterOS net 在 enslave 之后才把 bond 打开（板级/QEMU 均见 `8021q: adding VLAN 0 to HW filter on device bondN`，即 bond `dev_open`）。

### 2.4 官方 `bond_release`（对照，未纳入本 patch）

`bond_release` @`0x105420` 是薄封装，实体 `FUN_00104dd8` @`0x104dd8`
（语料 sha256 `8f7d06d20300411d6507c2fca401d8669e25b64e93ad2694affdf8fe0fd182b2`）：

| 行 | 伪代码 | 语义 |
|---:|---|---|
| 26 | `uVar3 = *(uint *)(param_2 + 0x218);` | 入口快照 flags |
| 116 | `dev_close(param_2);` | release 尾部关闭从设备 |
| 123–124 | `if ((uVar3 & 1) != 0) { dev_open(param_2,0); }` | 入口 up → 恢复 up |

→ stock 6.18 `__bond_release_one()` 只 `dev_close()` 不恢复（D-3）。

### 2.5 官方选项/模块装载路径（net 实际使用的三个 sysfs 入口）

| 入口 | 官方函数/证据 | 行为 |
|---|---|---|
| `/sys/class/net/bonding_masters` store | `bonding_store_bonds` @`0x109cbc`（`4d102657…`），行 42/52/74 | `+name` → `bond_create`；`-name` → `unregister_netdevice_queue` |
| `.../bonding/slaves` store | `bond_option_slaves_set` @`0x10bf30`（`ab28bbc7…`），行 39/49/53 | `%16s` 解析；`+ifname` → `bond_enslave`；`-ifname` → `bond_release` |
| 任意 `.../bonding/<opt>` store | `bonding_sysfs_store_option` @`0x10a228`（`5472c0cd…`），行 23/34 | `bond_opt_get_by_name` + `bond_opt_tryset_rtnl` → `__bond_opt_set` |
| 选项依赖检查 | `__bond_opt_set` @`0x10cca4`（`0564e6b6…`），行 44–57 | unsuppmodes（模式依赖）/NOSLAVES/IFDOWN 检查；失败打印 "option %s: …" |

`bond_option_ad_actor_system_set` @`0x10c428`（`3481a234…`）本身**不做模式检查**；balance-rr 下的
`EACCES` 来自选项表的 unsuppmodes（与 stock 6.18 `bond_options.c:721` 的
`mode dependency failed, not supported in mode %s(%llu)` 完全同型）。

---

## 3. RouterOS net 的 bonding 使用面（REA + 板级/QEMU 实测）

### 3.1 结论：net 使用**传统 sysfs 接口**，不是 bonding rtnetlink

net 语料（`nova/bin/net`，sha `fc7ab1e5…`）中 bonding 相关函数均为
`nv::writeFile()` 写 sysfs；**未发现** `IFLA_BOND_*` netlink 属性构造：

| 函数（VA） | 语料文件 sha256 | 作用 |
|---|---|---|
| `0x53330` | `6f81f9f0…` | 创建 bond：写 `bonding_masters` `+<内核 bond 名>`；首次改为 `insmod("kernel/drivers/net/bonding/bonding.ko", "tx_queues=1 devname=<名>")` |
| `0x5348c` | `21f03c27…` | 删除 bond：写 `-<名>` 到 `bonding_masters`；Masters 计数 <2 时 `rmmod("bonding")` |
| `0x529bc` | `f45084ef…` | 加单个从设备：写 `+<ifname>` 到 `/sys/class/net/<bond>/bonding/slaves`；按模式写 `primary`；未手工设 MAC 时 `kernelSetMacAddr(bond, slave_mac)` |
| `0x52bf8` | `958b3204…` | 批量加从设备（循环 0x529bc） |
| `0x52d38` | `de9f9965…` | 删单个从设备：写 `-<ifname>` 到 `slaves`，随后调用接口状态回调 |
| `0x52ec4` | `7bcda3b8…` | 批量删从设备 |
| `0x4ccb4` | `845a09bb…` | 选项下发：`mode`；按 link-monitoring 写 `arp_interval/miimon/use_carrier/updelay/downdelay`（mii）或 `miimon=0 + arp_interval + arp_ip_target(+IP)`（arp）或两者=0（none）；`mode==4` 时写 `lacp_active/lacp_rate/lacp_strict/ad_user_port_key/ad_actor_sys_prio`；始终写 `xmit_hash_policy`、`min_links` |
| `0x4cb84` | `c0aa4a20…` | 写 `ad_actor_system`（条件） |
| `0x4c3c8` | `ce6754af…` | 解析 `/proc/net/bonding/<bond>` 做显示 |
| `0x4c978` | `9b573d6d…` | 内部消息序列化；802.3ad 必须使用 mii 监控的校验 |

路径常量（REA 用法 + 字符串交叉核对，R-07 标注为交叉核对）：
`/sys/class/net/`（文件偏移 `0x17979c`，由 `DAT_001d39e4` 指针引用）、
`kernel/drivers/net/bonding/bonding.ko`（`0x17a20c`）、`bonding_masters`（`0x17a232`）、
`/proc/net/bonding/`（`0x17a2af`）、`/sys/class/net/%s/queues`（`0x1805c0`）。

### 3.2 bond 内核名 vs RouterOS 配置名

net 在内部把 RouterOS 配置名（如 `bondq`/`bond38`）映射到内核 bond 名（如 `bond8`/`bond10`），
sysfs 写操作使用**内核名**；QEMU 官方 CLI 实测 config `bondq` → kernel `bond8`，
板级 Boot #38 为 `bond38` → kernel `bond10`。二者通过 ifindex 关联，属 RouterOS 自身语义。

### 3.3 板级证据（Boot #38，官方 CLI）

`/interface bonding add`（`bond38`，`slaves=lan3,lan4`，默认参数）成功建立配置面，但内核（stock 6.18）拒绝：

```
bond10: option ad_actor_system: mode dependency failed, not supported in mode balance-rr(0)
bond10: (slave eth3): Error: Device can not be enslaved while up
bond10: (slave eth4): Error: Device can not be enslaved while up
8021q: adding VLAN 0 to HW filter on device bond10
```

配置打印（板级 `55_g5diag/bond_print.txt`）：
`mode=balance-rr … link-monitoring=mii mii-interval=100ms … transmit-hash-policy=layer-2 … min-links=0`。

诊断轮（#38-4）把 lan3 disable 后 eth3 为 `0x1002`（IFF_UP 清除），stock 6.18 成功 enslave
（`Enslaving as an active interface with a down link`），C19 notifier 链触发
`en7581_fp: LAG member 3 present, waiting for the other member of pair 3/4`——
证明后端事件链本身正常，阻断只在 up 从设备检查。

---

## 4. 官方 5.6.3 vs stock 6.18.60 漂移清单（net bonding 流）

> 判定口径：**命中**=RouterOS net 的 `/interface bonding` 流程会走到；
> **处置**=本 S-1 patch 是否修改。

| ID | 点 | 官方 5.6.3 | stock 6.18.60 | 命中 | 处置/结论 |
|---|---|---|---|---|---|
| **D-1** | **enslave 时从设备 IFF_UP** | `dev_close()` 后继续；`dev_open()` 重新打开；成功保持 up（0x1033fc 行 78–80/183/344） | `bond_main.c:1914–1918` 直接 `-EPERM` "Device can not be enslaved while up" | **是（阻断）** | **本 patch 修复** |
| D-2 | enslave 时从设备为 down | `was_up==0` 时**不** `dev_open`，保持 down（0x1033fc 行 183 短路） | `dev_open` 无条件执行，down 从设备被打开 | 条件命中（RouterOS disable 端口后 enslave；板级诊断轮即此场景） | 不改（超出本阻断最小补丁）；记录为残留偏差 |
| D-3 | release 时从设备为 up | 快照 IFF_UP，`dev_close` 后 `dev_open` 恢复（0x104dd8 行 26/116/124） | 只 `dev_close`，不恢复（`__bond_release_one`） | 是（移除成员/删除 bond；QEMU 实测 release 后 `0x1002`） | 不改；net 的 0x52d38 在写 `-ifname` 后有接口状态回调，板级/后续评估 |
| D-4 | enslave 失败时 up 状态恢复 | 错误尾 `if (was_up) dev_open()` 恢复（0x1033fc 行 410） | 补丁后失败路径不恢复（早失败留 down；晚失败 `err_close` 关） | 仅失败时（rx_handler busy/类型/alloc/mtu/mac/dev_open/upper link 失败） | 不改；net 忽略 sysfs 错误并按自身状态机处理；记录 |
| D-5 | enslave 时 MTU/MAC/addrconf | 0x1033fc 全文**无** `dev_set_mtu`/`dev_set_mac_address` | 设 slave MTU=bond MTU、MAC=bond MAC、`IFF_NO_ADDRCONF`、extack | 是（每次 enslave） | 非阻断：默认 1500 等价；RouterOS 在 enslave 后 `kernelSetMacAddr`；ADDRCONF 抑制对 RouterOS 可接受 |
| D-6 | stock 额外拒绝条件 | 无 CAN/master/802.3ad-Ethernet/XDP/netpoll 检查 | 有 | 否（lan 口/balance-rr 不命中） | 非阻断 |
| D-7 | 选项名与模式依赖 | 全部存在（`lacp_strict` 为厂商选项） | 全部存在；`lacp_strict` 已在 6.18 主线（`bond_options.c:375`） | 是 | **无漂移**；QEMU 实测 `ad_actor_system` 在 balance-rr 下 `EACCES`，dmesg 文本与板级一致 |
| D-8 | `bonding_masters` 建/删 | 0x109cbc | 同型（`bond_sysfs.c`） | 是 | **无漂移**；QEMU 官方 CLI 建/删通过 |
| D-9 | `slaves` 解析/移除非成员 | 0x10bf30：`%16s`、`+/-`、`-ENODEV`/`bond_release` 返回值 | 同型 | 是 | **无漂移**；板级 `option slaves: invalid value (-eth4)` 与 stock 的 `-EINVAL` 解释一致 |
| D-10 | 模块装载 | net：`insmod("kernel/drivers/net/bonding/bonding.ko","tx_queues=1 devname=<名>")`（0x53330） | 6.18 保留 `tx_queues`/`devname` 参数；QEMU 实测 net 成功装载 patched 6.18.60 模块 | 是 | **无漂移**（QEMU 官方 CLI 首次建 bond 实测） |
| D-11 | 内核 bond 名映射 | — | — | 是 | **无漂移**（§3.2） |
| D-12 | `/proc/net/bonding` 解析 | 0x4c3c8 解析固定字段 | 6.18 字段集合更新（新增若干行） | 是（显示路径） | 未逐字段审计；QEMU CLI print 正常；列为**假设/待证**（低风险） |
| D-13 | `netdev_lag_upper_info` | 传 lag upper_info | 传 lag upper_info | 是 | 我方 notifier 不消费该字段；非阻断 |
| D-14 | `dev_close/dev_open` 的 NETDEV_* 事件 | 官方同样产生 | 同样产生 | 是 | 我方 notifier 只消费 `NETDEV_CHANGEUPPER`/`NETDEV_CHANGELOWERSTATE`；QEMU 实测无副作用 |

**结论**：C19 enslave 的**唯一阻断**是 D-1；D-2/D-3/D-4 是真实残留偏差但不在
RouterOS 正常 up-端口建链路径上，且不改变本波验收；D-5…D-14 为语义差异或已对齐。

---

## 5. S-1 对齐补丁

### 5.1 设计原则

- 只镜像官方 up-从设备行为：**关闭后继续**；不引入新变量、不改选项/模式/数据结构；
- stock 6.18 在设置主体前已有无条件 `dev_open(slave_dev, extack)`（`bond_main.c:2058`，
  注释 "open the slave since the application closed it"），因此 up 从设备
  **close→setup→reopen** 的官方序列由现有代码自然完成；
- 不改 `bond_release`/错误尾（D-2/D-3/D-4 见 §4）。

### 5.2 patch 内容（单 hunk，`bond_main.c`）

`$S/switch/patches/wp12c19r_bond_enslave_align.patch`（sha256 `177dfc0a…`）：

```diff
@@ -1906,16 +1906,15 @@
-	/* Old ifenslave binaries are no longer supported.  These can
-	 * be identified with moderate accuracy by the state of the slave:
-	 * the current ifenslave will set the interface down prior to
-	 * enslaving it; the old ifenslave will not.
+	/* S-1 alignment to official RouterOS 5.6.3 bonding.ko (bond_enslave
+	 * @0x1033fc): an IFF_UP slave is closed here and enslavement proceeds;
+	 * the dev_open() later in this function reopens it.  RouterOS net never
+	 * downs the ports before writing +ifname to .../bonding/slaves, so the
+	 * stock -EPERM made every /interface bonding add fail at enslavement.
+	 * Keep only the official side effect.
 	 */
-	if (slave_dev->flags & IFF_UP) {
-		SLAVE_NL_ERR(bond_dev, slave_dev, extack,
-			     "Device can not be enslaved while up");
-		return -EPERM;
-	}
+	if (slave_dev->flags & IFF_UP)
+		dev_close(slave_dev);
```

- 已在临时树 `patch -p1 --dry-run` + 实打 + `cmp` 验证；在 `$K` 实打后构建，再 `patch -R` 回退。
- 应用：`cd $K && patch -p1 < $S/switch/patches/wp12c19r_bond_enslave_align.patch`
- 回退：`cd $K && patch -R -p1 < $S/switch/patches/wp12c19r_bond_enslave_align.patch`

### 5.3 为什么不是更多改动

官方错误尾的 `dev_open(was_up)`（D-4）与 release 的恢复（D-3）若一并镜像，会扩大
S-1 面并改变 stock 对 down 从设备（D-2）的既有行为；本波按任务书"close the slave,
proceed"的最小边界执行，其余记录为残留偏差（§4/§11）。

---

## 6. 豁免条目（R-03 忠实性例外格式，参照 `cls_fw/wp12_clsfw_notes.md` §3）

### 6.1 豁免理由

- 用户 2026-11-30 常设规则：冻结模块出现冲突时，一律向 RouterOS 官方 7.26beta7 二进制对齐
  （S-1：证据 + 豁免条目 + 独立可回退 patch）。
- 逐处厂商证据：
  ① 官方 5.6.3 `bonding.ko`（sha `a316a3a9…`）REA `bond_enslave` @`0x1033fc`：
  `IFF_UP → dev_close()`（行 78–80）、设置主体前 `dev_open()`（行 183）、成功保持 up；
  ② 同函数错误尾 `if (was_up) dev_open()`（行 410）；
  ③ 官方 `bond_option_slaves_set` @`0x10bf30` 确认 net 的 `+ifname` 直达 `bond_enslave`；
  ④ 官方 `bonding_store_bonds` @`0x109cbc`、`bonding_sysfs_store_option` @`0x10a228`
  确认 net 走 sysfs；
  ⑤ 板级 Boot #38 串口 `bond10: (slave eth3/eth4): Error: Device can not be enslaved while up`
  与 PTGC0 未编程；
  ⑥ QEMU 阴性对照（stock `f52ec640…`）逐字复现板级错误；patched（`6b806fa7…`）全链路成功。
- 冻结模块清单编号：bonding 属 R-03 通用架构/协议模块；本 patch 只改
  `drivers/net/bonding/bond_main.c` 一处 up-从设备处理，不改选项表/模式/结构体/ABI/符号。

### 6.2 影响面

- **RouterOS net 全流程**：`/interface bonding add/set/remove` 的 enslave 不再被
  stock `-EPERM` 阻断；up 从设备在 `bond_enslave` 内 close→reopen，最终保持 IFF_UP+IFF_SLAVE。
- **netdev 事件面**：enslave 期间新增 `NETDEV_GOING_DOWN/DOWN/UP` 事件（官方 5.6.3 同样产生）；
  我方 C19 后端 notifier 只消费 `NETDEV_CHANGEUPPER`/`NETDEV_CHANGELOWERSTATE`，不受影响。
- **错误路径**：up 从设备在 enslave 失败时可能保持 down（官方会恢复，D-4）；RouterOS 忽略
  sysfs 写错误并由自身状态机处理；未在本波路径上观测。
- **release 路径**：未改；up 成员 release 后掉 down（D-3），QEMU 官方 CLI 移除实测 `0x1002`。
- **down 从设备**：stock 行为不变（仍会 `dev_open`，D-2）；与官方不同，但非 C19 正常路径。
- **ABI**：无导出符号/结构体/参数变化；其它模块零影响（重建只涉 bonding 目录）。

### 6.3 验证

- 构建：`CONFIG_BONDING=m`；vermagic `6.18.60 SMP mod_unload aarch64`；`Module.symvers`
  构建后立即从 `$S/evidence/wp12f_Module.symvers_k138` 恢复并复核 `8d6da9db…`。
- QEMU（S-5）：5 个 boot，合并门 **0 FAIL**（C19 37/37）；up-从设备 enslave 成功、
  两成员入组、notifier 触发、`PTGC0=0x00004311`；官方 CLI 建/删全通过；
  stock 阴性对照复现 `-EPERM`、`PTGC0=0x00001012`。详见 §8。
- 真板：**待下一波**（本波不持板；板必须保持断电）。

### 6.4 回退

- 源码：`patch -R` 即恢复原 `bond_main.c`；重建 `bonding.ko` 得 stock。
- 部署：把 board initrd 的 `ros/lib/modules/6.18.60/.../bonding.ko` 换回
  `$S/wp12c19r/bonding.ko.stock_initrd`（`f52ec640…`，即 Boot #38 原件）。
- 模块不部署即无影响；本 patch 不改变内核 Image/DTB。

---

## 7. 构建记录

### 7.1 配置与工具链

- `$K/.config`：`CONFIG_BONDING=m`（**可独立重建**；未触发内核 Image 构建）。
- 工具链：`/home/free/xg-040g-md/src/ponwrt/staging_dir/toolchain-aarch64_cortex-a53_gcc-14.4.0_musl`
  （`aarch64-openwrt-linux-musl-gcc` 14.4.0）；`ARCH=arm64`。
- `CONFIG_MODVERSIONS` 未开（`bonding.ko` 无 `__versions` 段），无 CRC 约束；
  `CONFIG_DEBUG_INFO=y`。

### 7.2 命令（绝对路径，未使用 `-d .`）

```bash
export PATH=/home/free/xg-040g-md/src/ponwrt/staging_dir/toolchain-aarch64_cortex-a53_gcc-14.4.0_musl/bin:$PATH
export STAGING_DIR=/home/free/xg-040g-md/src/ponwrt/staging_dir/toolchain-aarch64_cortex-a53_gcc-14.4.0_musl
K=/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev
make -C "$K" M="$K/drivers/net/bonding" ARCH=arm64 \
     CROSS_COMPILE=aarch64-openwrt-linux-musl- modules
```

构建日志 `/tmp/wp12c19r/build.log`（sha256 `e870521c…`）：`bond_main.o … LD bonding.ko`，`BUILD_RC=0`；
仅有既有 `missing MODULE_DESCRIPTION() in bonding.o` 警告。

### 7.3 产物

| 项 | 值 |
|---|---|
| patched `bonding.ko` | sha256 **`6b806fa7a9f7042e00a60587d8cf0fb05a8ac4a449c9f4bca2c403019e14c59d`**，1,280,080 B |
| staging 路径 | `$S/wp12c19r/bonding.ko`（权威副本；`$K/drivers/net/bonding/bonding.ko` 同哈希） |
| stock `bonding.ko`（树内旧构建，A/B 用） | `c235601c…`，1,280,888 B |
| stock `bonding.ko`（board initrd 原件，阴性对照用） | **`f52ec64091d82009ce987cd6d81ad8ec382b566ae549aec70b425b09914ca550`**，1,275,648 B（`$S/wp12c19r/bonding.ko.stock_initrd`） |
| 补丁前后 `bond_main.c` | `16005e43…` → `0a51f5dd…`（构建后已回退到 `16005e43…`） |
| patch 文件 | `$S/switch/patches/wp12c19r_bond_enslave_align.patch`，`177dfc0a…` |

> 说明：board initrd 的 6.18.60 成员（`f52ec640…`）与本树当前构建（`c235601c…`）不同源
> （大小差 5,240 B；`intree: Y` 标记也不同），但两者 vermagic 相同；QEMU 官方 CLI 已实测
> 本树构建的 patched 模块可被 RouterOS net 正常 insmod 并工作。FIT 集成以 staging 的
> `6b806fa7…` 为准。

### 7.4 `Module.symvers` 保护

每次模块构建后立即：

```bash
cp $S/evidence/wp12f_Module.symvers_k138 $K/Module.symvers
sha256sum $K/Module.symvers   # 8d6da9db5ce4ff59b5532d0db282842a2d023a1846e6c8a7a08d148c90476b7f
```

本波共构建 2 次（bonding、QEMU gate），两次均恢复并复核通过。`Image.gz` 未触碰
（`14d27265…`，QEMU 启动器每次校验通过）。

---

## 8. QEMU 验证（S-5）

### 8.1 夹具

- 内核 `$K/arch/arm64/boot/Image.gz`（`14d27265…`）；DTB `virt-qemu-2g2c.dtb`（`7c1859f6…`）。
- 基础 initrd：`$S/wp12c38_prep/qemu/initrd-wp12c38-gate.cpio`（`d93e66b7…`，最终 board 模块集 +
  QEMU 夹具：`switch.ko=678f0e0d…`、`en7581_fp.ko=ed6d7b80…`、`wp12merge_gate.ko=b6042945…`）。
- 本波新建 initrd（`mk_initrd_edit.py` 字节保持式成员替换）：
  - `initrd-fp-p0-wp12c19r-gate.cpio`（`c02a7c4a…`）：仅替换 6.18.60 `bonding.ko` 为 patched；
  - `initrd-fp-p0-wp12c19r-keep.cpio`（`e9c67035…`）：另替换 QEMU-only gate 为 keep-ports 构建，
    并插入 `ros/bonding.ko`（预载便利件，仅 QEMU 用）；
  - `initrd-fp-p0-wp12c19r-stock.cpio`（`17006a2b…`）：keep-ports gate + **board 原件 stock**
    `f52ec640…`（阴性对照）。
- QEMU-only gate 修改（**不改 staging 源**；私有副本 `$R/wp12c19r_qemu`）：新增
  `gate_keep_ports`（默认 true）——gate 跑完 C19 后不 `mg_teardown_ports()`，使 synthetic
  switch 端口 netdev 保留到用户态（真 bonding 测试所需）。构建件 `0ddfb168…`；
  合并门结果与默认 teardown 完全一致（0 FAIL）。

### 8.2 boot 矩阵

| Boot | 目录 | initrd | 目的 | 结果 |
|---|---|---|---|---|
| A | `$Q/wp12c19r` | gate `c02a7c4a…` | 回归：patched bonding 在 initrd 内（未加载） | **0 FAIL**；C19 37/37；`RESULT M1=34/0 M3=12/0 M4=47/0 M5=11/0 M6=11/0 M7=9/0` |
| B | `$Q/wp12c19r-keep` | keep v1（参数未送达） | 方法学步骤：确认 cmdline 模块参数不会送达 loadable gate | 0 FAIL；端口 teardown（参数=N） |
| C | `$Q/wp12c19r-keep2` | keep `e9c67035…` | **sysfs 路径**：预载 patched bonding；端口 UP 后写 `+eth3/+eth4` 与 `+eth2/+eth3` | **0 FAIL**；enslave RC=0；slaves=`eth2 eth3`；flags `0x1803`；`LAG group 0 enabled: ports 3+4`；`PTGC0=0x00004311` |
| D | `$Q/wp12c19r-cli` | keep `e9c67035…`（不预载 bonding） | **官方 CLI 金标准**：`/interface bonding add name=bondq slaves=ether3,ether4` | **0 FAIL**；CLI RC=0；内核 `bond8` slaves=`eth2 eth3`；无 up 拒绝；LAG enabled；`PTGC0=0x00004311`；remove 后 `PTGC0=0x00001012` |
| E | `$Q/wp12c19r-neg` | stock `17006a2b…` | **阴性对照**：同一 keep-ports gate + board stock bonding | **0 FAIL**；CLI RC=0 但内核 `-EPERM`×2；无 LAG；`PTGC0=0x00001012`（复现板级 F-38-01） |

> 端口映射（QEMU 夹具特性）：gate 的 synthetic 端口 netdev 命名 `eth1..eth5` 对应 GSW ID
> **2..6**；RouterOS 暴露为 `ether2..ether6`。配置对 **3+4** = 内核 `eth2/eth3` =
> RouterOS `ether3/ether4`。板级命名是 `lan3/lan4` = GSW 3/4。Boot C 先 enslave
> `eth3/eth4`（ID 4/5）验证 up-enslave 成功但不成对；释放后 enslave `eth2/eth3`（ID 3/4）
> 才完成配置对。Boot D 直接命中 3+4。

### 8.3 板级 → QEMU A/B/C 对照（同一官方 CLI 语义）

| 观察 | 板级 stock（Boot #38） | QEMU stock（Boot E） | QEMU patched（Boot D） |
|---|---|---|---|
| `option ad_actor_system: mode dependency failed … balance-rr(0)` | 有 | **有（逐字）** | 有（同文本；net 忽略） |
| up 从设备 enslave | `bond10: (slave eth3/eth4): Error: Device can not be enslaved while up` | **`bond8: (slave eth2/eth3): Error: Device can not be enslaved while up`** | **无错误；`Enslaving as …` 两条** |
| slaves 文件/内核记账 | 空 | 空 | `eth2 eth3`；flags `0x1803` |
| C19 notifier | 无事件（PTGC0 未编程） | 无事件 | `LAG member 3 present` → `LAG group 0 enabled: ports 3+4` |
| PTGC0 | `0x00000000`（真硅读；另有 F-38-02） | `0x00001012`（复位/EN=0） | **`0x00004311`**（EN=1、3/4、SA_LRN=01） |
| 移除 | — | — | `Releasing…`、`bond8 is being deleted…`、`LAG group 0 disabled…`、`PTGC0=0x00001012` |

### 8.4 验收映射

| 任务书判据 | 证据 | 判定 |
|---|---|---|
| up 从设备 enslave 成功（无预关闭） | C：slaves 写 RC=0；D：CLI add RC=0，内核无拒绝；E 阴性对照证明端口确为 up | **PASS** |
| 两成员加入 | C：`slaves=eth2 eth3`（另 `eth3 eth4`）；D：`bond8/bonding/slaves=eth2 eth3` | **PASS** |
| 后端 notifier 触发 | C/D dmesg `en7581_fp: LAG member 3 present…` → `LAG group 0 enabled: ports 3+4 (bond 1)` | **PASS** |
| bond pair 被编程 | C/D `PTGC0=0x00004311`；remove 后 `0x00001012` | **PASS** |
| C19 回归 | 5 boot 合并门 0 FAIL；C19 37/37 | **PASS** |
| 官方 parity 子集 | `/interface ethernet print`、`/interface bonding print detail`、`/export terse`（RC=0）、建/删 bond | **PASS** |
| 0 FAIL | 所有 boot `RESULT … /0`；无 `wp12merge_gate: FAIL` | **PASS** |

### 8.5 崩溃/异常扫描（R-10）

- 5 个 boot 的 console 对 `Oops|kernel panic|BUG:|soft lockup|Call trace` 扫描：仅
  **既有 `packet_hook_init → dev_add_pack` WARN trace**（全部 boot，包括 stock 对照；非本波引入）；
  0 Oops/panic/BUG/soft lockup。
- 真板零接触：未取板锁、未接触 relay/串口/TFTP；板保持断电。

---

## 9. 交付物

| 项 | 路径 | sha256 |
|---|---|---|
| 本报告 | `$S/wp12c19r/wp12c19r_bond_align_notes.md` | 见 SHA256SUMS |
| S-1 patch | `$S/switch/patches/wp12c19r_bond_enslave_align.patch` | `177dfc0a8d1e6f84a276bd13b2cbb9ce4fb72135f6b15b8237b945d967d849ca` |
| patched `bonding.ko` | `$S/wp12c19r/bonding.ko`（FIT 集成用） | **`6b806fa7a9f7042e00a60587d8cf0fb05a8ac4a449c9f4bca2c403019e14c59d`** |
| stock 对照 ko | `$S/wp12c19r/bonding.ko.stock_initrd` | `f52ec640…` |
| QEMU initrds | `$S/wp12c19r/initrd-fp-p0-wp12c19r-{gate,keep,stock}.cpio` | `c02a7c4a…` / `e9c67035…` / `17006a2b…` |
| QEMU gate（keep-ports） | `$S/wp12c19r/wp12merge_gate_keep.ko`（源副本 `$R/wp12c19r_qemu`） | `0ddfb168f8fa8dbc34f810888c444351a5e63135adbb97a5465b938d42366dce` |
| QEMU gate 源码改动（QEMU-only） | `$S/wp12c19r/wp12c19r_qemu_keep_ports.patch`（相对 staging gate 源） | `314e470343d7049a837a4425e5e8e8e8c5d7d0054dc71b9356a96badeba483e5` |
| QEMU 启动器 | `$S/wp12c19r/wp12c19r_run.sh`（原件 `$Q/wp12c19r_run.sh`） | `659038e9…` |
| QEMU 日志 | `$S/wp12c19r/qemu_{gate,keep_teardown,keep_sysfs,cli_patched,cli_stock_control}_console.log` | 见 SHA256SUMS |
| 构建日志（副本） | `$S/wp12c19r/build_{bonding,gate,gate2}.log` | `e870521c…` / `23bf3bf8…` |
| 源码快照 | `$S/wp12c19r/bond_main.c.{orig,new}` | `16005e43…` / `0a51f5dd…` |
| 自校验 | `$S/wp12c19r/SHA256SUMS`（20 项） | `cd $S && sha256sum -c wp12c19r/SHA256SUMS` → 全部 OK |

**FIT 集成建议**（下一上板波次）：以 `mk_initrd_edit.py` 把 board initrd 的
`ros/lib/modules/6.18.60/kernel/drivers/net/bonding/bonding.ko` 替换为
`$S/wp12c19r/bonding.ko`（`6b806fa7…`）；**不要**替换 `5.6.3` 副本（当前内核下 net 装载的是
6.18.60 成员，板级/QEMU 均证实）；**不要**添加 `ros/bonding.ko`（仅 QEMU 预载测试用）。
`Image.gz`/DTB/其他模块不变。

---

## 10. 内核树终态与回退/重放

**终态（本波结束时）**：

| 项 | 状态 |
|---|---|
| `$K/drivers/net/bonding/bond_main.c` | **已回退到原始** `16005e437faaee5ad1583f3326625fb294693ae5fc81a82a5fcf08010eb6a896`（patch 未驻留） |
| `$K/Module.symvers` | **受保护哈希** `8d6da9db5ce4ff59b5532d0db282842a2d023a1846e6c8a7a08d148c90476b7f` |
| `$K/drivers/net/bonding/bonding.ko` | patched 构建件 `6b806fa7…`（源码已回退；**若从该树直接重建会得 stock**，必须先用 patch 文件重放） |
| `$K/arch/arm64/boot/Image.gz` | 未触碰（`14d27265…`） |
| 冻结模块源码（`$S/switch`、`$R/switch` 等） | 未改动；gate 修改只在私有副本 `$R/wp12c19r_qemu` |
| git | 零操作 |

**重放步骤**：

```bash
K=/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev
S=/home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod/realdevice_merge/staging/wp12
cd $K && patch -p1 < $S/switch/patches/wp12c19r_bond_enslave_align.patch
export PATH=/home/free/xg-040g-md/src/ponwrt/staging_dir/toolchain-aarch64_cortex-a53_gcc-14.4.0_musl/bin:$PATH
export STAGING_DIR=/home/free/xg-040g-md/src/ponwrt/staging_dir/toolchain-aarch64_cortex-a53_gcc-14.4.0_musl
make -C "$K" M="$K/drivers/net/bonding" ARCH=arm64 CROSS_COMPILE=aarch64-openwrt-linux-musl- modules
cp $S/evidence/wp12f_Module.symvers_k138 $K/Module.symvers
sha256sum $K/Module.symvers   # 必须 = 8d6da9db…
```

**回退步骤**：

```bash
cd $K && patch -R -p1 < $S/switch/patches/wp12c19r_bond_enslave_align.patch
cp $S/evidence/wp12f_Module.symvers_k138 $K/Module.symvers
# 或直接使用 staging 的已知产物（无需重建）：
#   patched: $S/wp12c19r/bonding.ko (6b806fa7…)
#   stock:   $S/wp12c19r/bonding.ko.stock_initrd (f52ec640…)
```

---

## 11. 遗留 / 假设 / 待证

| 编号 | 类型 | 内容 |
|---|---|---|
| R-1 | **待下一上板波次** | 真板复验：以 `6b806fa7…` 替换 board initrd 6.18.60 成员后重跑官方 CLI `/interface bonding add slaves=lan3,lan4`；判据：无 `-EPERM`、两成员入组、LAG 事件、PTGC0 读值（注意 F-38-02） |
| R-2 | 阻断（独立） | **F-38-02 仍在**：EN7581 上 MT7531 PTC/PTGC 块（0x100–0x120）真硅读恒 0、复位值写后不保留；与本 bonding 阻断相互独立（QEMU 假窗口无法判定真硅） |
| R-3 | 残留偏差（未改） | D-3 release 时 up 从设备：stock 关闭不恢复；QEMU 官方 CLI 移除后 `eth2/eth3=0x1002`。RouterOS 是否自动恢复由 net 的 0x52d38 状态回调决定，需板级观察 |
| R-4 | 残留偏差（未改） | D-2 down 从设备：stock 会 `dev_open`（官方不打开）；板级诊断轮曾利用该 stock 行为 |
| R-5 | 残留偏差（未改） | D-4 失败路径 up 状态不恢复（官方恢复）；RouterOS 忽略 sysfs 错误 |
| R-6 | 假设/待证 | D-12 `/proc/net/bonding` 字段级兼容性未逐字段审计；QEMU 官方 CLI `print detail` 正常 |
| R-7 | 说明 | QEMU 端口命名/映射（ethN↔GSW ID N+1；RouterOS etherN）是夹具特性；板级为 lan3/lan4 |
| R-8 | 说明 | `net_device+0x218`=flags、`+0x266`=addr_assign_type 等偏移由 `(x&1)+dev_close/dev_open` 语义与官方 5.6.x 源码结构高置信推断，非 DWARF 证明 |
| R-9 | 说明 | 本树 `bonding.ko` 构建缺 `intree: Y` 标记（外部目录构建），不影响加载（QEMU 已实测）；FIT 以 staging 件为准 |
| R-10 | 说明 | QEMU gate 的 keep-ports 参数无法通过 cmdline 送达 loadable 模块（Boot B 已证实）；故在私有 gate 副本把默认值置 true；staging 源未改 |

---

## 附录 A：REA 引用表

| 主张 | 证据（函数@地址；语料文件 sha256；关键行） |
|---|---|
| 官方 up-从设备 dev_close 后继续 | `bond_enslave` @`0x1033fc`；`1e103dc7…`；行 38/78–80/183/344/346 |
| 官方失败恢复 up | 同上；行 392/410 |
| 官方 release 恢复 up | `FUN_00104dd8` @`0x104dd8`；`8f7d06d2…`；行 26/116/124 |
| 官方 slaves sysfs 入口 | `bond_option_slaves_set` @`0x10bf30`；`ab28bbc7…`；行 39/49/53 |
| 官方 bonding_masters 入口 | `bonding_store_bonds` @`0x109cbc`；`4d102657…`；行 42/52/74 |
| 官方选项 sysfs 入口 | `bonding_sysfs_store_option` @`0x10a228`；`5472c0cd…`；行 23/34 |
| 官方选项依赖检查 | `__bond_opt_set` @`0x10cca4`；`0564e6b6…`；行 44–57 |
| 官方 ad_actor_system setter 无模式检查 | `bond_option_ad_actor_system_set` @`0x10c428`；`3481a234…` |
| net 创建 bond（sysfs/insmod） | `0x53330`；`6f81f9f0…` |
| net 删除 bond | `0x5348c`；`21f03c27…` |
| net 加从设备（slaves +ifname） | `0x529bc`；`f45084ef…`；批量 `0x52bf8`；`958b3204…` |
| net 删从设备（slaves -ifname） | `0x52d38`；`de9f9965…`；批量 `0x52ec4`；`7bcda3b8…` |
| net 选项下发 | `0x4ccb4`；`845a09bb…`；ad_actor_system `0x4cb84`；`c0aa4a20…` |
| net /proc 解析与 802.3ad 校验 | `0x4c3c8`；`ce6754af…`；`0x4c978`；`9b573d6d…` |
| 板级失败现场 | `board21_wp12c38/wp12c38_board38_report.md`（`e1951717…`）、`55_g5diag/rea_vendor_bond_enslave.md`（`642d6645…`）、`logs/serial_boot38_attempt3.log`（`e38d72be…`）、`55_g5diag/dmesg_after.txt`（`4127d295…`） |

> 合规：R-07 #4 —— 所有二进制分析以 REA 为主；`strings`/`readelf` 仅作标注交叉核对
> （见 §3.1 路径常量）。

## 附录 B：关键日志摘录

**B.1 QEMU 官方 CLI patched（Boot D）**

```
bond8: option ad_actor_system: mode dependency failed, not supported in mode balance-rr(0)
bond8: (slave eth2): Enslaving as an active interface with a down link
en7581_fp: LAG member 3 present, waiting for the other member of pair 3/4
bond8: (slave eth3): Enslaving as an active interface with a down link
8021q: adding VLAN 0 to HW filter on device bond8
bond8: (slave eth2): link status definitely up, 1000 Mbps full duplex
bond8: (slave eth3): link status definitely up, 1000 Mbps full duplex
bond8: active interface up!
en7581_fp: LAG group 0 enabled: ports 3+4 (bond 1)
en7581_fp: probe read 0x108 = 0x00004311
...
bond8: (slave eth2): Releasing backup interface
bond8: (slave eth3): Releasing backup interface
bonding: bond8 is being deleted...
bond8 (unregistering): Released all slaves
en7581_fp: LAG group 0 disabled (member 3 left); remaining member restored
en7581_fp: probe read 0x108 = 0x00001012
```

**B.2 QEMU 官方 CLI stock 对照（Boot E）**

```
bond8: option ad_actor_system: mode dependency failed, not supported in mode balance-rr(0)
bond8: (slave eth2): Error: Device can not be enslaved while up
bond8: (slave eth3): Error: Device can not be enslaved while up
8021q: adding VLAN 0 to HW filter on device bond8
en7581_fp: probe read 0x108 = 0x00001012
```

**B.3 QEMU 优化门（Boot A/C/D/E）**

```
wp12merge_gate: C19 RESULT pass=37 fail=0
wp12merge_gate: RESULT M1=34/0 M3=12/0 M4=47/0 M5=11/0 M6=11/0 M7=9/0
```

**B.4 板级 Boot #38（对照）**

```
bond10: option ad_actor_system: mode dependency failed, not supported in mode balance-rr(0)
bond10: (slave eth3): Error: Device can not be enslaved while up
bond10: (slave eth4): Error: Device can not be enslaved while up
8021q: adding VLAN 0 to HW filter on device bond10
```
