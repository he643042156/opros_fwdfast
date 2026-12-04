# wp12c19t — D-3 `bond_release` 恢复 UP 对齐（S-1）与 Boot #41 验收

- 日期：2026-12-04
- 权限：用户 2026-12-04 明确指示修复 D-3（S-1 扩展：证据 + 豁免条目 + 可回退 patch）。
- 范围：仅 `drivers/net/bonding/bond_main.c` 的 release 路径；不改 enslave/选项/结构体/ABI。
- 结论：**D-3 CLOSED（真机 Boot #41 证明）**；QEMU 正/负/模式-1/合并门全部 PASS。

## 0. 结论速览

| 项 | 结果 |
|---|---|
| 官方语义 | `__bond_release_one @0x104dd8` 入口快照从设备 `flags`，`dev_close()` 后**仅当快照 IFF_UP 时** `dev_open()`；该恢复不区分 `all/unregister` |
| stock 6.18 | `dev_close()` 后不恢复 → 被释放成员保持 admin DOWN |
| 补丁 | `wp12c19t_bond_release_reopen_align.patch`（2 hunk，12 行） |
| 交付模块 | `bonding.ko` = `f684d450…`/1,280,216 B = **C19R enslave 对齐 + D-3 release 恢复** 并集构建 |
| QEMU | pos0 PASS（释放后 0x1003）；neg0 阴性对照 PASS（0x1002）；pos1 mode-1 PASS（LAG enabled→disabled + 0x1003）；合并门 0 FAIL |
| 真板 | Boot #41：G1 61/61、G2 36/36；D-3 mode-0 **无 OOB 协助**恢复管理；mode-1 内核恢复 flags 0x1003（OOB 只读取证），管理路径异常归因 C19 teardown；清理 PASS |
| FIT | `xg-md-fwdfast-p0-wp12c41-mem.itb` = `00663149…`/127,489,079 B；唯一成员差异 `bonding.ko` |

## 1. REA 证据基座

官方 5.6.3 `bonding.ko`（sha256 `a316a3a964025f60ca383b0ba3c5471d6425171259e4ce402932f3c31132b42c`，164,416 B）
语料：`work/pseudocode/lib__modules__5.6.3__kernel__drivers__net__bonding__bonding/`。

### 1.1 官方 release 主体（FUN_00104dd8 @ `0x104dd8`）

语料文件 `functions/0x104dd8.c`，sha256 `8f7d06d20300411d6507c2fca401d8669e25b64e93ad2694affdf8fe0fd182b2`。

| 行 | 证据 | 语义 |
|---|---|---|
| 26 | `uVar3 = *(uint *)(param_2 + 0x218);` | 入口快照 `slave_dev->flags`（+0x218 = `flags`；同函数 `>>0xb & 1` = IFF_SLAVE，交叉核对 stock 结构） |
| 27 | `if ((uVar3 >> 0xb & 1) != 0)` | 仅 IFF_SLAVE 才进入 release；否则返回 `0xffffffea` (-EINVAL) |
| 30 | `netdev_has_upper_dev(slave_dev, bond_dev)` | 上层关系校验；失败走 line 128 日志 + -EINVAL |
| 116 | `dev_close(param_2);` | 无条件关闭从设备 |
| 118–121 | 清 `priv_flags` 的 NO_ADDRCONF 位 | 官方额外健壮性（与本修复无关） |
| 122 | `FUN_00100af0(plVar6)` = `kfree(slave)` | 释放 slave 私有结构（官方先释放、后 open） |
| 123–125 | `if ((uVar3 & 1) != 0) { dev_open(param_2,0); }` | **仅当入口快照 IFF_UP 时重开**；`uVar3` 是 line 26 快照，关闭后不重读 |
| 126 | `return 0;` | 成功 |

关键判定：
- 恢复条件只看 **入口 IFF_UP**，与 `param_3`（`all`）无关；因此同样作用于：
  - `bond_release()` @`0x105420`（`FUN_00104dd8(...,0)`）→ sysfs 删除单个成员；
  - `bond_uninit()` @`0x10537c`（`FUN_00104dd8(...,1)`，删除 bond 时逐个释放）→ `/interface bonding remove`。
- 官方释放顺序：`bond_upper_dev_unlink`（早于 dev_close，清 IFF_SLAVE）→ ... → `dev_close` →
  释放 slave → 条件 `dev_open`；重开在从设备已不属于 bond 之后，不触发 bond 侧事件。
- 错误尾：非 slave / 无 upper 关系 → `-EINVAL`；本补丁不触碰错误尾。

### 1.2 net 侧触发（nova/bin/net `0x52d38`）

语料 `work/pseudocode_user/nova__bin__net/functions/0x52d38.c`，sha256
`de9f99653ee472f741554d2b3c8ee797c1b7e681b886b264e7e20d98f100e402`。

- 行 59：`FUN_0001ffd8(auStack_28, param_1 + 0x1c, "slaves")` 构造 `<bond>/bonding/slaves` 路径；
- 行 60：`FUN_0002a0cc(&local_24, &DAT_001881fa, ifname)` 前置常量；`DAT_001881fa` 在
  net ELF 的 VA `0x1881fa`（文件偏移 `0x1781fa`，第一 LOAD `off=0, vaddr=0x10000`）为
  单字节 **`"-"`**（R-07 标注：字符串/字节交叉核对；同函数 0x529bc 加成员用字面量 `"+"`）；
- 行 63：`nv::writeFile(...)` 写 `-<ifname>`；
- 行 67–71：摘除配置树节点并调用接口状态回调（`(**(code**)(...+0x40))(...)`）。

内核侧对应：`bond_option_slaves_set()`（6.18 `bond_options.c:1784`）解析 `-ifname` →
`bond_release()` → `__bond_release_one()`。因此 D-3 在 RouterOS `/interface bonding remove`
的成员删除与整 bond 删除两条路径上都会命中。

### 1.3 stock 6.18 差异（6.18.60 #140）

- `__bond_release_one()`（`bond_main.c:2392`）只快照 `bond_dev->flags`（用于 promisc/allmulti），
  **没有**从设备 IFF_UP 快照；
- 末尾 `dev_close(slave_dev)`（`bond_main.c:2540`）后恢复 MAC/MTU，`kobject_put()` 结束，
  **无 `dev_open()`**；
- 结果：被释放成员保持 admin DOWN（Boot #40 T1 实测 lan4 `0x1002`，需 OOB `ip link set eth4 up`）。
- 安全性交叉核对（6.18 源码）：`unregister_netdevice_many_notify()` 先关闭设备（清 IFF_UP）
  再发 `NETDEV_UNREGISTER`；因此从设备自身注销路径的快照必为 0，补丁不会对正在注销的设备
  `dev_open()`。

## 2. S-1 补丁

文件：`switch/patches/wp12c19t_bond_release_reopen_align.patch`
sha256 `3d7718bcfe79bc615069aa1e29bf823916af0968797e0732c32b30a22c20afd6`（29 行，2 hunk）。

```diff
@@ -2398,6 +2398,7 @@
 	struct sockaddr_storage ss;
 	int old_flags = bond_dev->flags;
 	netdev_features_t old_features = bond_dev->features;
+	bool slave_was_up = slave_dev->flags & IFF_UP;

@@ -2564,6 +2565,18 @@
 	bond_xdp_set_features(bond_dev);
 	kobject_put(&slave->kobj);

+	/* S-1 alignment to official RouterOS 5.6.3 bonding.ko
+	 * (__bond_release_one @0x104dd8 ...): ...
+	 */
+	if (slave_was_up)
+		dev_open(slave_dev, NULL);
+
 	return 0;
 }
```

- `slave_was_up` 在函数入口（任何 `dev_close` 之前）取 `IFF_UP`，与官方 line 26 一致；
- `dev_open()` 位于 `kobject_put(&slave->kobj)` 之后（官方同为“释放 slave 后 open”）；不使用
  `slave` 指针，仅用 `slave_dev`；RTNL 已由 release 调用者持有（`dev_open()` 只 ASSERT_RTNL）；
- down 从设备：快照为 0，不 open（stock 原有行为不变）；
- `unregister=true` 路径：从设备已由注销流程关闭，快照为 0，不 open（见 §1.3）；
- 不改导出符号/结构体/参数/vermagic。

**构建并集**：交付模块必须同时含 C19R enslave 对齐与 D-3；构建顺序为
`wp12c19r_bond_enslave_align.patch` → `wp12c19t_bond_release_reopen_align.patch`，
此时 D-3 hunk 偏移 -1（由 `patch` 自动处理，已记录）。

## 3. 豁免条目（R-03 忠实性例外格式，参照 `cls_fw/wp12_clsfw_notes.md` §3）

### 3.1 豁免理由

- 用户 2026-11-30 常设规则：冻结模块冲突一律向 RouterOS 官方 7.26beta7 二进制对齐；
  用户 2026-12-04 明确要求修复 D-3。
- 逐处厂商证据：§1.1 的 `FUN_00104dd8` 行 26/116/123–125（快照、close、条件 open，且不受
  `all` 门控）；`bond_release @0x105420`/`bond_uninit @0x10537c` 调用点；net `0x52d38`
  行 59–63/67–71（写 `-ifname` 到 `slaves`）。
- 冻结模块编号：bonding 属 R-03 通用架构/协议模块；本 patch 仅 release 尾一处行为。

### 3.2 影响面

- **成员删除**（`/interface bonding set slaves=...` / sysfs `-ifname`）：IFF_UP 成员释放后恢复
  UP —— 与官方一致；down 成员保持 down。
- **整 bond 删除**（`/interface bonding remove` → `bonding_masters -name` → `bond_uninit`）：
  所有 IFF_UP 成员在释放后恢复 UP，管理口不再滞留 down（D-3 缺陷的直接修复）。
- **从设备注销**：不受影响（先 close 后 notify）。
- **ABI/事件**：无导出符号变化；`dev_open` 产生 NETDEV_UP（官方同样产生）；我方 C19
  notifier 只消费 CHANGEUPPER/CHANGELOWERSTATE，且事件发生时从设备已 unlink。
- **错误路径**：`dev_open` 返回值忽略（官方同）；打开失败时设备保持 down 并打印内核错误。

### 3.3 验证

- 构建：`CONFIG_BONDING=m`；vermagic `6.18.60 SMP mod_unload aarch64`；`Module.symvers`
  构建后立即从 `$S/evidence/wp12f_Module.symvers_k138` 恢复并复核 `8d6da9db…`。
- QEMU（S-5，官方 CLI over SSH）：pos0/neg0/pos1/合并门，见 §5。
- 真板：Boot #41 D-3 gate（mode-0 + mode-1），见 §6。

### 3.4 回退

- 源码：`patch -R` 两个补丁即恢复 stock；重建得 stock `bonding.ko`。
- 部署：把 board initrd 的 6.18.60 成员换回 `6b806fa7…`（C19R-only）或 `f52ec640…`（stock）。
- 本补丁不改内核 Image/DTB；不部署即无影响。

## 4. 构建记录

### 4.1 命令（绝对路径，未用 `-d .`）

```bash
export PATH=/home/free/xg-040g-md/src/ponwrt/staging_dir/toolchain-aarch64_cortex-a53_gcc-14.4.0_musl/bin:$PATH
export STAGING_DIR=/home/free/xg-040g-md/src/ponwrt/staging_dir/toolchain-aarch64_cortex-a53_gcc-14.4.0_musl
K=/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev
S=/home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod/realdevice_merge/staging/wp12
cd $K
patch -p1 < $S/switch/patches/wp12c19r_bond_enslave_align.patch
patch -p1 < $S/switch/patches/wp12c19t_bond_release_reopen_align.patch
make -C "$K" M="$K/drivers/net/bonding" ARCH=arm64 \
     CROSS_COMPILE=aarch64-openwrt-linux-musl- modules
cp $S/evidence/wp12f_Module.symvers_k138 $K/Module.symvers
sha256sum $K/Module.symvers     # 8d6da9db…
```

### 4.2 产物

| 项 | 值 |
|---|---|
| 并集源码 `bond_main.c` | `1aec161644ebffb901819089378d1aacb0bc6c9a5e5b932f9e74f5f8afada731`（6,659 行） |
| 并集 `bonding.ko` | **`f684d450bb3f2853adb200fbb96e25c0836951f2f418972beafa527fbd372dac`**，1,280,216 B |
| staging | `$S/wp12c19t/bonding.ko`（权威副本） |
| QEMU-only 构建（仅 D-3，无 C19R） | `dc2f6b67…`/1,280,704 B（第一次构建，发现缺 C19R 后废弃；中间产物已被并集构建覆盖，失败现象见 §5 文字记录） |
| 构建日志 | `$S/wp12c19t/build_bonding_union.log`，sha256 `2a034e03…`；`BUILD_RC=0` |
| 补丁前源码 | `16005e43…`（构建后已回退；`$K` 保持 stock） |
| `Image.gz` | 未触碰，`14d27265…` |

### 4.3 内核树终态

| 项 | 状态 |
|---|---|
| `$K/drivers/net/bonding/bond_main.c` | **已回退 stock** `16005e43…`（两个补丁均未驻留） |
| `$K/Module.symvers` | 受保护哈希 `8d6da9db…` |
| `$K/drivers/net/bonding/bonding.ko` | 并集构建件 `f684d450…`（源码已回退；重放步骤见 §8） |
| `Image.gz` | `14d27265…` |

重放：依次应用两个 patch → `make ... modules` → 恢复 `Module.symvers`。
回退：`patch -R` 反向顺序（先 D-3 后 C19R）→ 恢复 `Module.symvers`。

## 5. QEMU 验证（S-5）

夹具：kernel `14d27265…`；DTB `7c1859f6…`；keep-ports gate（QEMU-only）；官方 CLI over SSH
（凭据仅经子进程环境传递，不进入 argv/仓库；串口仅作 dmesg 观测）。端口映射：
RouterOS ether3/ether4 = 内核 eth2/eth3 = GSW3/4。

| 运行 | initrd | 目的 | 结果 |
|---|---|---|---|
| pos0 | `initrd-fp-p0-wp12c19t-keep.cpio`（`f684d450…`） | mode-0 官方 CLI add（成员 UP）→ remove | **PASS**：`0x1003→0x1803→0x1003`；slaves=`eth2 eth3`；`Releasing`×2 + `Released all slaves`；无 crash |
| neg0 | `initrd-fp-p0-wp12c19r-keep.cpio`（原 `6b806fa7…`，pre-D-3） | 阴性对照：同一 CLI 流 | **PASS（对照）**：`0x1003→0x1803→0x1002`（释放后停留 DOWN，复现 D-3） |
| pos1 | `initrd-fp-p0-wp12c19t-keep.cpio` | mode-1 active-backup（后端活动） | **PASS**：LAG `member 3 present`→`group 0 enabled`→remove→`group 0 disabled`；`0x1003→0x1803→0x1003`；无 wedge/crash |
| gate | `initrd-fp-p0-wp12c19t-gate.cpio` | 全合并门回归 | **PASS 0 FAIL**：C19 37/0、C1 47/0、C2 11/0、C4 11/0、C5 9/0、P4 23/0、Q1 34/0；`RESULT M1=34/0 M3=12/0 M4=47/0 M5=11/0 M6=11/0 M7=9/0`；唯一 `Call trace` 为既有 `packet_hook_init→dev_add_pack` WARN（历史同型，已按上下文排除） |

证据：`$S/board24_wp12c41/qemu/b41_qemu_*.json`（`dbd13bff…`/`223eb932…`/`60706983…`/`9bf9d5dd…`）
与 `console_*.log`（`ab3bf4db…`/`a10496d1…`/`3e27148d…`/`7e3e38b2…`）；
自校验 `qemu/SHA256SUMS.qemu`。

> 说明：pos0 第一次运行使用仅 D-3（缺 C19R）模块，官方 add 因 stock -EPERM 失败——该负结果
> 证明交付模块必须为并集，随后重建为并集件。另：QEMU 前端串口登录有已知竞态，
> 改用官方 SSH CLI 后稳定；该调整仅影响 QEMU 夹具，不涉及板级验收通道。

## 6. 真板 Boot #41（D-3 gate）

### 6.1 镜像与轮次

- FIT `00663149…`/127,489,079 B（TFTP 实传同值）；initrd `4df645fe…`/110,252,860 B；
  唯一成员差异 `ros/lib/modules/6.18.60/kernel/drivers/net/bonding/bonding.ko`
  `6b806fa7…`→`f684d450…`；fp/switch/.mem/5.6.3 bonding 不变；kernel/fdt 与 #40 逐字节相同。
- 三次启动：
  - **#41-1**（02:48:42→03:03:53Z）：夹具缺陷（scheduler 未一次性，重复 add/remove）→
    安全中止；mode-0 首周期有效，mode-1 被后续周期污染；证据存档
    `attempts/41-1_fixture_defect/`。
  - **#41-2**（03:06:05→03:21:13Z）：一次性修复；mode-0 D-3 PASS（drop 32.0→back 43.7，
    flags 0x1003，无 OOB）；mode-1 后端 LAG enabled/disabled、无 crash，管理路径未恢复；
    OOB 未配置 ether3 地址 → admin 状态留待 #41-3；存档 `attempts/41-2_mgmt_anomaly/`。
  - **#41-3**（03:21:48→03:31:57Z，最终验收）：测试前官方 CLI 配置 ether3
    `192.168.70.1/24`（OOB 只读取证）；mode-1 无协助窗口 120 s；+180 s 预置官方端口
    重初始化（仅清理用）。

### 6.2 G0 / G1 / G2

- preflight **24/24**；G1 **61/61**（板侧 6.18.60 bonding=`f684d450…`/1,280,216 B，
  5.6.3 保持 `a316a3a9…`）；G2 **36/36**（`/export` 对 #28 基线 0/0）。

### 6.3 D-3 gate — mode-0（默认 balance-rr，官方模式门后端静默）

- 管理路径：+32.0 s 下降、**+43.2 s 自行恢复**（无 OOB 协助）。
- 释放后 flags：`eth3=0x1003`、`eth4=0x1003`；RouterOS print `0 R lan3` / `1 R lan4`。
- serial：`Enslaving as`×2 → `Releasing backup interface`×2 → `is being deleted` →
  `Released all slaves`；**后端零 LAG 行**；0 crash。**PASS**。

### 6.4 D-3 gate — mode-1（active-backup，C19 后端活动）

- 后端真硅触发：`LAG member 3 present` → `LAG group 0 enabled: ports 3+4 (bond 1)`；
  释放：`LAG group 0 disabled (member 3 left); remaining member restored`。
- serial：`Enslaving as`×2 → `Releasing backup interface`×2 → `Released all slaves`；0 crash。
- 释放后 **OOB flags（经 armed ether3 dbgsh）**：`eth3=0x1003`、`eth4=0x1003`；
  `eth4` `state UP`/`LOWER_UP`，`inet 192.168.50.136/24`，`192.168.50.0/24 dev eth4`
  → **D-3 内核 admin UP 恢复成立**。
- 管理路径：+32.0 s 下降，120 s 无协助窗口内未恢复（`back=None`）；但内核接口/IP/路由
  均正常 → 判定为**交换端口不转发**（C19 teardown，见 §6.5）。
- 清理补救（明确记录，晚于测量窗口）：+180 s 预置官方
  `disabled=yes/:delay/disabled=no`（lan3/lan4）→ `post_measure_reinit_recovered=True`
  （ping 2/2，SSH 恢复），仅用于恢复管理面完成 G6，不参与 D-3 判定。

### 6.5 C19 teardown 异常（D-3 之外）

- 源码：`en7581_gsw.c` `en7581_gsw_bond_del()`：配对不完整时对“另一成员”执行
  `lag_flush_member(other)` + `lag_port_reprogram(other)`；**最后离开的成员只
  `lag_flush_member(port)`，不再 reprogram**（`lag_group_used` 已为 false）。
- 若冻结核心在释放前已把该端口置为非转发状态，SSP/PCR 会停留非转发；官方
  disable/enable 重初始化后恢复——与 §6.4 实测一致。
- 仅 mode-1（后端活动）出现；mode-0 受官方模式门保护，三轮均无协助恢复。
- 与 D-3 独立；后端 `.ko` 为冻结件（`2b03144e…`，禁止改动），列入后续项。

### 6.6 G6 清理与终态

- `write-sect 0/0`；`/export terse` 对 Boot #28 基线 **0/0**；residue/tmp 全清。
- 串口 136,211 B，sha256 `3b4ef641…`；0 Oops/panic/BUG/soft lockup。
- relay `D0 01`→`c1 10`，hold 32 s，ping 100% 丢包；**板卡 OFF**；单飞锁释放。
- `Module.symvers=8d6da9db…`；`Image.gz=14d27265…`；零 NAND/saveenv/packages 写。

### 6.7 判定

**D-3 CLOSED**：mode-0 与 mode-1 的 ex-slave admin UP 恢复均在真硅成立（flags 0x1003）；
mode-0 管理路径无协助恢复；mode-1 管理路径异常归因 C19 teardown（后续项），
不改变 D-3 结论。QEMU 正/负/模式-1/合并门与真板 G1/G2/G6 均达标。

## 7. 交付物与哈希

| 项 | 路径 | sha256 |
|---|---|---|
| 本报告 | `$S/wp12c19t/wp12c19t_bond_release_align_notes.md` | 见 `SHA256SUMS` |
| S-1 patch | `$S/switch/patches/wp12c19t_bond_release_reopen_align.patch` | `3d7718bc…` |
| 并集 `bonding.ko` | `$S/wp12c19t/bonding.ko` | **`f684d450…`**/1,280,216 B |
| 源码快照 | `$S/wp12c19t/bond_main.c.{orig,new,union}` | `16005e43…`/`a8aeaa20…`/`1aec1616…` |
| QEMU initrds | `$S/board24_wp12c41/build/initrd-fp-p0-wp12c19t-{keep,gate}.cpio` | `3653b736…`/`4a18908d…` |
| Boot #41 initrd | `$S/board24_wp12c41/build/initrd-fp-p0-wp12c41-mem.cpio` | `4df645fe…`/110,252,860 B |
| Boot #41 FIT | `$S/board24_wp12c41/build/xg-md-fwdfast-p0-wp12c41-mem.itb`（TFTP 同值） | **`00663149…`**/127,489,079 B |
| 成员证明 | `$S/board24_wp12c41/build/memberproof/` | `sha.txt` |
| QEMU 结果/日志 | `$S/board24_wp12c41/qemu/` | `SHA256SUMS.qemu` |
| 板级证据 | `$S/board24_wp12c41/` | `SHA256SUMS.b41` |

## 8. 遗留 / 假设 / 待证

| 编号 | 类型 | 内容 |
|---|---|---|
| T-1 | 说明 | `net_device+0x218=flags` 由官方 pseudocode 语义（IFF_SLAVE/IFF_UP 位）与 stock 结构交叉核对得出，非 DWARF 证明 |
| T-2 | 说明 | QEMU 串口登录竞态为夹具问题；官方 SSH CLI 为稳定通道（板级本就使用 SSH） |
| T-3 | 待证 | 官方 `dev_open` 失败时的用户态表现未单独构造；按官方同语义忽略返回值 |
| T-4 | 说明 | `bonding.ko` 外部目录构建缺 `intree: Y` 标记（历史同型）；QEMU/真板均已实测可加载 |
| T-5 | 已关闭 | wedge 微机制（D-3 之外的 #39-2 硬挂）按用户 2026-12-04 决定**关闭为“待证”**；SysRq 双通道已证，供未来窗口使用 |
