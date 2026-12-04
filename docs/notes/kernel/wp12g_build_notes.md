# WP12g：内核 #139（P0-1 PPPoE notifier 对齐 + F2 构建）构建笔记与 Boot #10 预检

> 波次：wp12g（#139）。服务器端执行；未上板、未 git；`/srv/tftp` 仅新增 `xg-md/xg-md-fwdfast-p0-wp12g.itb`。

> 权威：`$S/ppp/wp12g_ppp_wedge_rea.md`（sha256 `f07d2120…`）仅实现 **P0-1**；P0-2 明确延后；`$S/kernel/wp12g_f2_notes.md`（F2 已在树内，本波仅随 #139 构建）；`$S/kernel/wp12f_build_notes.md`（打包流程与 166 payload 基线）。


## 0. 结论速览

| 项 | 结果 | 摘要 |
|---|---|---|
| A P0-1 vendor 对齐 | **PASS** | 去掉 `NETDEV_CHANGEMTU` flush；事件掩码 `0x584→0x504`（指令级证明）；patch `wp12g_p01_pppoe_notifier.patch` 正向/反向均干净 |
| B 内核 #139 | **PASS** | banner `#139`；B1–B6 全过；`Module.symvers` 逐字节不变 |
| C 17 模块 | **PASS** | `build_all` rc=0；`verify.sh` overall PASS（17/17 rc=0）；17/17 与 #138 逐字节相同 |
| D initrd wp12g | **PASS** | 1,554 条目；**恰 1** 个 payload 变化（6.18.60 `pppoe.ko`）；295 个 5.6.3 模块与 tc 不变；metadata 全保持 |
| E ITS/FIT | **PASS** | ITB 126,281,431 B；6 组区间两两不相交；FIT 源末端→fdt 余量 3,741,993 B；成员哈希与输入一致 |
| F 交付 | **PASS** | 本笔记 + `SHA256SUMS.wp12g_build`（`sha256sum -c` 自校验全 OK）；Windows 镜像 197/197、manifest `09b86a3f…`（与服务器相同，无需同步） |

**一句话**：P0-1 已按官方二进制 `0x504` 语义落地并构建为 #139；除 `pppoe.ko` 外内核/模块/initrd 内容全部逐字节保持 #138/wp12f 基线；wp12g ITB 已就位，可进入 Boot #10。


## 1. 纪律声明

- 全程服务器端（`ssh -F C:/Users/hwb/.ssh/config ax3lab`）；**未上板、未 git、未改官方用户态**。
- `/srv/tftp` 仅新增 `xg-md/xg-md-fwdfast-p0-wp12g.itb`；其余受保护文件哈希前后一致（§7.4）。
- 内核构建仅本波执行；`$W` 源代码零改动（197 文件 / `09b86a3f…`，§12）。
- P0-2 未实现（`NUM_NP`/`struct ppp`/MSS/npmode 均未动）；等待 Boot #10 kprobe 归因。


## 2. 预状态（构建前实测）

| 对象 | 值 |
|---|---|
| `$K` .version | `138` |
| `$K/arch/arm64/boot/Image.gz` | 17,210,413 B / `d35d23db68f8af8a8cffe4fb5cebb52effd9ff51e5086dce31e69008738d4781` |
| `$K/.config` | 135,052 B / `7c5050306fa792d1ba1e61dc566f210c104f33a8ad6feae6d527977f2613da98` |
| `$K/Module.symvers` | 567,990 B / `8d6da9db5ce4ff59b5532d0db282842a2d023a1846e6c8a7a08d148c90476b7f` |
| `$K/drivers/net/ppp/pppoe.c` | `d6318ee19f0ee1c30e203a3ad957533e5f035155cc3746b0392a58e36a742f0f`（#138/A2 态） |
| F2 反向 dry-run | `patch -p1 -R --dry-run < wp12g_f2_nexthop_attr12.patch` → rc=0（两文件均通过） |
| `net/ipv4/nexthop.c` / `fib_semantics.c` | `7595e90e…` / `d2f60ee7…`（F2 态） |
| initrd 基线 | `initrd-fp-p0-wp12f.cpio` 109,045,216 B / `c7a0a42b…`，1,554 条目 |
| ITB 基线 | `xg-md-fwdfast-p0-wp12f.itb` 126,281,703 B / `61939a7e…` |
| DTB | `61c47d1d795671114a56c814cfc4c75f46567ffdaf395da9b7b7a4232caa60e2`（24,281 B，未变） |

## 3. Task A：P0-1 `pppoe_device_event` 去 `NETDEV_CHANGEMTU` flush

### 3.1 权威与厂商证据

- 权威：`$S/ppp/wp12g_ppp_wedge_rea.md` §3.6/§5.1，sha256 `f07d21204e1ebb80cbabbf2c3077f016a12428428335a49785c7c8ab4c1e3dea`。
- 厂商 7.26/5.6.3 `pppoe.ko`（`cd397544d58c82356207aa425200bcdf6d8b316da8caf540305daefc144ed31b`）`pppoe_device_event @0x1014f8` 首指令即事件位图过滤：
  `if (event > 10 || !((0x504 >> event) & 1)) return 0;`
  `0x504 = bit2|bit8|bit10 = NETDEV_DOWN(2) | NETDEV_CHANGEADDR(8) | NETDEV_GOING_DOWN(10)`，**无 NETDEV_CHANGEMTU(7)**。原始证据：`$S/ppp/rea_evidence_wedge/04_vendor_notifier_changemtu.txt`。
- RouterOS GPL `linux-5.6.3.patch` 同一处：
  ```c
  case NETDEV_CHANGEADDR:
  #if 0
  // XXX: pppoe sessions will be reconnected by userspace on mtu changes to lesser value
  case NETDEV_CHANGEMTU:
  #endif
  ```
- 本波按该 hunk **逐字镜像**（保留同名注释），未做任何额外改动。

### 3.2 补丁与改动

| 项 | 值 |
|---|---|
| 补丁 | `$S/kernel/wp12g_p01_pppoe_notifier.patch` |
| 补丁大小/SHA | 2126 B / `de9821bf6694a9dc490f214fb911c3276253191ac071822c47fa9d6539ac0f5d` |
| 目标文件 | `drivers/net/ppp/pppoe.c` |
| 改前 SHA | `d6318ee19f0ee1c30e203a3ad957533e5f035155cc3746b0392a58e36a742f0f` |
| 改后 SHA | `632c6dd28bc874a9f4ab7323bb21218bf84a317c5efc2dde104e4ecce8b1ec42` |
| 影响面 | 无结构体/导出/ABI 变化；仅 notifier 事件集合 |
| 回退 | `cd $K && patch -p1 -R < wp12g_p01_pppoe_notifier.patch`（已验证干净） |

### 3.3 apply / reverse 证明

完整 transcript：`$S/evidence/wp12g_p01_apply_reverse.txt`。摘要：
```text
forward apply on pristine sandbox : checking file → patching file → APPLY-MATCH = kernel tree file
reverse apply on the patched file: checking file → patching file → REVERSE-MATCH = pristine
kernel tree remains patched      : 632c6dd2…（未回退）
RESULT: PASS (clean forward apply, clean reverse revert)
```

### 3.4 F2 状态确认（构建前）

- `wp12g_f2_nexthop_attr12.patch` 对 `$K` 反向 `--dry-run` rc=0；两文件哈希 `7595e90e…` / `d2f60ee7…`，与 F2 记录一致。
- 说明：F2 于 #138 构建之后落入源码、此前从未编译；本波 #139 构建同时把 F2 编入 vmlinux（见 B3）。


## 4. Task B：内核 #139 构建

### 4.1 构建记录

| 项 | 值 |
|---|---|
| 命令 | `export PATH=$T/bin:$PATH STAGING_DIR=$T; cd $K && make ARCH=arm64 CROSS_COMPILE=$T/bin/aarch64-openwrt-linux-musl- -j12 Image.gz modules` |
| 起止 (UTC) | `2026-12-01T12:28:39Z` → `2026-12-01T12:29:17Z` |
| BUILD_RC | **0** |
| 日志 | `$S/evidence/wp12g_build_k139.log`，10,435 B / `a8e5b594…`；`error:` 0 |
| 告警 | 1 条既有告警：`pppoe.c:1055:5: warning: no previous prototype for 'pppoe_xmit'`（#138 同类） |

### 4.2 产物

| 对象 | 大小 (B) | SHA-256 |
|---|---:|---|
| `Image.gz` | 17210151 | `c1a255a483db11cccaefc6bfd278f271016e0e97fdcc23e1e88a1cd6dbe5a751` |
| `Image` | 42084360 | `196ad9c51e7d1cf73f718835b24def393c0504dc894ac4f8ffdc1c7dcce2f4f4` |
| `vmlinux` | 116453032 | `65a17edae0beb74bb49173e59409d94df52bf5f1b7228fbe5ded510f5e39dd15` |
| `.config` | 135052 | `7c5050306fa792d1ba1e61dc566f210c104f33a8ad6feae6d527977f2613da98` |
| `Module.symvers` | 567990 | `8d6da9db5ce4ff59b5532d0db282842a2d023a1846e6c8a7a08d148c90476b7f` |
| `System.map` | 3015590 | `6f48382a81b9666242f14174585a8ca608c80bbc496d2123aa48dcefb9ccca3d` |
| `pppoe.ko (#139)` | 227952 | `8fc1794d11d2923e89cd1ef7c2f477eec1fec0c84ed6743a625ba99601a1a01b` |
| `initrd-fp-p0-wp12g.cpio` | 109045208 | `a0b1b2110c7219a2dffb60b334671eb9c81f0aca998c923e82e998b175edcf09` |
| `xg-md-fwdfast-p0-wp12g.its` | 1186 | `d63c93476360b5564da812b1802fa6940ba2e47d6eba23065d2798b42e5ee560` |
| `xg-md-fwdfast-p0-wp12g.itb` | 126281431 | `0c21bcd5242eca3041618d6ba9bc8ceb9e7eef09c8c32c33b946b6a9db657f58` |
| `xg-md-fp-p0-wp9dbg.dtb` | 24281 | `61c47d1d795671114a56c814cfc4c75f46567ffdaf395da9b7b7a4232caa60e2` |

注：`.version` = `139`；`include/generated/utsversion.h` = `#139 SMP …`（由 `scripts/build-version` 自动递增）。

### 4.3 内核门 B1–B6

| 门 | 结果 | 证据 |
|---|---|---|
| B1 banner | **PASS** | `.version=139`；`linux_banner` 符号解码：`Linux version 6.18.60 (free@ubuntu) (aarch64-openwrt-linux-musl-gcc (OpenWrt GCC 14.4.0 toolchain-0336f60730) 14.4.0, GNU ld (GNU Binutils) 2.46.1) #139 SMP Tue Dec  1 20:29:05 CST 2026` |
| B2 `mark_tg_reg` 回归 | **PASS** | 4 项，与 #138 相同：MARK rev2/rev3 × IPv4/IPv6；`wp12g_xt_regs_decode.txt` |
| B3 F2 存在性 | **PASS** | `rtm_nh_policy_new_ros`/`rtm_nh_policy_new` 符号存在；slot12 = 3(NLA_U32) vs 8(NLA_NESTED)；`rtm_new_nexthop` 内联形状预扫描 + 策略选择（见下） |
| B4 pppoe.ko 解码 | **PASS** | 新件 227952 B / `8fc1794d11d2923e89cd1ef7c2f477eec1fec0c84ed6743a625ba99601a1a01b`；notifier 掩码 `0x584→0x504`（指令级，见 §4.4） |
| B5 Module.symvers | **PASS** | 567,990 B / `8d6da9db…`，与 #138 **逐字节相同** |
| B6 同族模块不变 | **PASS** | 7 个模块逐字节一致（见下表） |

B6 明细：

| 模块 | 大小 (B) | SHA-256 | 与 #138 |
|---|---:|---|---|
| `ppp_generic.ko` | 555888 | `f3d54a6b3fdff65a0e78ac0f387fa8129de47c360863ab4841a254aa31a90207` | 一致 |
| `pppox.ko` | 64960 | `5a89976487376dbf03f44c24f39b395a515859aa6aa47dba89d9f182ca5e5748` | 一致 |
| `wireguard.ko` | 1038512 | `34adb17afe10338aa9d9cba51f02a1125a34ad506f3e681ea68b80ace14f44d6` | 一致 |
| `libcurve25519.ko` | 274728 | `957db39b227511b62aa80c25f063a57beddb85296b1aa8a1b9cc4eb9031e475f` | 一致 |
| `libchacha20poly1305.ko` | 84624 | `c7427d82cd2d3a4ec3e1a95dcd61483f43b2e85f80231a091c8b954bba1b6b46` | 一致 |
| `udp_tunnel.ko` | 179096 | `4656e8182fc47043cd10c0329887d54827aa2440564598874b3634cfd5964f3a` | 一致 |
| `ip6_udp_tunnel.ko` | 83680 | `e7f690b33de5eec4dbd2656af725e971855fa0f43efb14a6ebdb3e5ad9c13204` | 一致 |

B3 细节（`wp12g_f2_presence.txt`）：
- `rtm_nh_policy_new_ros @0xffffffc080aaf740`（0x110 B/17 slots），slot 12 type=3（NLA_U32）；stock `rtm_nh_policy_new @0xffffffc080aaf630` slot 12 type=8（NLA_NESTED）。
- `rtm_new_nexthop @0xffffffc080889da4`（0x1b90 B）内：`0x889ec4 ldrh w4,[x0,#2]`（nla_type）→ `and w6,w4,#0xffff3fff`（nla_type()）→ `cmp w6,#0xc`；命中路径 `0x88ac14 tst x4,#0x8000`（非 NESTED）+ `ccmp w2,#0x8`（nla_len==8）→ `add x4,x20,#0x880`（=0xaaf740 厂商表）；未命中 → `#0x770`（=0xaaf630 原表）。
- 结论：F2 的“解析→存储→传播”在 #139 vmlinux 中真实存在，且普通 6.18 消息仍走原表。

### 4.4 B4 notifier 指令级解码（#138 旧件 vs #139 新件）

方法同 D5：`aarch64-openwrt-linux-musl-objdump -d --no-show-raw-insn`，符号 `pppoe_device_event`。旧件从 wp12f initrd 提取（`ce3d4ff7…`，227,960 B）。

| 版本 | 事件掩码指令 | 含义 |
|---|---|---|
| #138 旧 | `126c: mov x0,#0x584; 1270: lsr x0,x0,x1; 1274: tbnz w0,#0,1280` | `0x584 = 0x504 | (1<<7)`，bit7=CHANGEMTU **会**跳入 1280 flush 路径 |
| #139 新 | `126c: mov x0,#0x504; 1270: lsr x0,x0,x1; 1274: tbnz w0,#0,1280` | `0x504` = DOWN/CHANGEADDR/GOING_DOWN；事件 7 → `(0x504>>7)&1=0` → `tbnz` 不跳 → `1278 mov w0,#0; ret` |

- 两条版本函数入口均为 `0x1264`，flush 体起点均为 `0x1280`；唯一差异即掩码立即数（0x584→0x504）。
- 结论：`NETDEV_CHANGEMTU(7)` 不再路由到 `pppoe_flush_dev()`，与厂商 `0x504` 位图逐位一致。
- 导出契约保持：`pppoe_xmit`(T)、`pppoe_chan_ops`(R)、`pppoe_net_id`(D) 均在（`wp12g_pppoe_exports.txt`）；`.gnu.linkonce.this_module=0x4C0`。
- 完整反汇编：`wp12g_b4_old_pppoe_device_event.txt` / `wp12g_b4_new_pppoe_device_event.txt`。


## 5. Task C：17 模块重建与验证

### 5.1 构建与 verify

- 命令：`KDIR=$K WORK=$W TOOLCHAIN=$T $W/build_all.sh` → `BUILD_ALL_RC=0`（17/17 rc=0），日志 `wp12g_build_all.txt`。
- `KDIR=$K WORK=$W TOOLCHAIN=$T $W/verify.sh wp12g_verify.txt` → **`overall: PASS`**（17/17 `build rc=0`）。
- 说明：首次 verify 误用默认 `KDIR`（非 realdev 树）导致 cls_linear/cls_fw/imq 三处编译失败；以正确 `KDIR=$K` 重跑后全过。失败尝试未产生任何 .ko 变化（编译在链接前失败，旧 .ko 保留），随后 17 个哈希与构建前完全一致（互为佐证）。

### 5.2 17 模块逐字节（与 #138/wp12f 构建集相同）

| 模块 | 大小 (B) | SHA-256 |
|---|---:|---|
| packet_hook | 1293808 | `85c8a815610c847da875242d92a57591f5d8fa63f97e5cd59b75d9ef01b5e804` |
| mpls_fp | 78768 | `6d13aeeda6213b2c6d55ca9394b16a87d58444ade197dafa5890fe7845ff7dba` |
| cls_linear | 132592 | `e56ba72facc8c026c4adafe8e0e78056b00516b59f0a1697795b5b73e489d3aa` |
| cls_fw | 117600 | `1e752ba2859abda7bc7a610b429ca1a0184b353ed64ee94be9629a4fa62e52fd` |
| pppoefp | 72288 | `85f10b1a9e75f8dd5d528f677f2a95cf2742e1d3d9e5044d69d2179e99b86afb` |
| xt_misc | 147064 | `1b8bcb5cfd5fae24eeef977f0308fb91e18e725824ec3774eddf30c40984064d` |
| l2tp | 376784 | `46302af1598b827f18b7086636b118c0ae8fb4b8a2a75a030fc08d5ef714b8db` |
| vxlan2 | 626648 | `b4e4865d02ef2be49f3099f702d51b1e5f0d93119f84a6c9738adf559f5c0751` |
| unicl | 553600 | `73c24d98fa9afa44f0621eb8232a80ebd2e9acf421fb41e1162883c578abb4b2` |
| phy_helper | 744336 | `7b366130fba6bbc2eab141bce8242bee58f994619d298c753dd7aa47f9e4f524` |
| switch | 549176 | `1803b466370e3d70134b4cf26cbedaf5c95a6a6b1bf9483063de8c1c8b028071` |
| traffic_gen | 217256 | `27acc32f17c1e8f74e7f175fd05d99fb6fc8a52f753fcf5a09d670f4c9208a51` |
| dot1x | 95352 | `aacc2d441055d4d92e05ef7d31c0f49358169820f11686931537863abb471013` |
| romon | 73856 | `3e3bac03ac0121550b90d967ed24f82dcaa4671053e61895f7e220f8d2e35dc1` |
| alder_eth | 1389360 | `10be9d31abbd95a9850b3ef59529c1d903fddf4a87635c19952bf4f961c1d28f` |
| en7581_fp | 1195120 | `09cd90f999d620dabb777f15274d44c10ce13aa3e257216e39923cd346e8050c` |
| imq | 104208 | `909cec3b8a5ac47cc35910915a4b99a5e36428baf18c082634212b02dd0d4a0f` |

- 全部 17 个 `.ko` 与构建前快照（#138 clean 重建集）逐字节相同；其中 14 个部署件与 wp12f 部署表数值一致，`l2tp`/`unicl`/`alder_eth` 为构建但不部署。
- 本波内核改动为 `=y` 仅 pppoe.c（不进任何外部模块头/导出），因此外部模块 ABI 无变化。

### 5.3 group3/PON 模块抽查（内核树无关构建）

| 模块 | 大小 (B) | SHA-256 |
|---|---:|---|
| sch_rate | 60424 | `b23177ef2df752018a9b891ca627a204a0cd4e6cdfa79a2fa7a11d1b2646ceac` |
| airoha-xpon | 887496 | `9eec60907493f72d2d32812df389aba0c40d62f61e1dda8cb51ef4b6abbc1998` |
| trex_compat | 79184 | `b2fbaedb6af6e8ca792426d681ce90f6c2129793b26f55d760fdb940ffabb6b3` |
| airoha-en7572 | 147136 | `20ccfe5a09773349feb003d0fd37be6d56f827f40030eb6cb05157296d3ee017` |
| portinfo_eth5 | 101808 | `260c0d312754cba8d35185b2711205528b767ee4d57cfd1bc64709ab485f3bbd` |

- 上述 5 个与 wp12f 表数值一致（`sch_rate b23177ef…`、`airoha-xpon 9eec6090…`、`trex_compat b2fbaedb…`、`airoha-en7572 20ccfe5a…`；portinfo 未重建）。


## 6. Task D：initrd wp12g 重打包

### 6.1 结果

| 对象 | 大小 (B) | SHA-256 |
|---|---:|---|
| 源 `initrd-fp-p0-wp12f.cpio` | 109,045,216 | `c7a0a42bc46e2a39ac662b075c9c1b55120535f12164079f318cd2f248b8790e` |
| 新 `initrd-fp-p0-wp12g.cpio` | 109,045,208 | `a0b1b2110c7219a2dffb60b334671eb9c81f0aca998c923e82e998b175edcf09` |

- 条目 1,554 → 1,554；名称/顺序/ino/mode/uid/gid/nlink/mtime 全部保持；仅 **1** 个 payload 行变化。
- 归档大小变化 `-8 B` = 被替换条目大小差（227,960→227,952）。
- 编辑器：`$S/evidence/wp12g_patch_initrd.py`；manifest：`$S/evidence/initrd-wp12g-manifest.json`。

### 6.2 member diff 证明（恰 1 行）

`$S/evidence/wp12g_member_diff.txt`：
```text
member-manifest diff: 1 changed line(s)
ros/lib/modules/6.18.60/kernel/drivers/net/ppp/pppoe.ko  old=ce3d4ff705beab88fd8070d6180abd7a83dd7eaaa112b5584a40bfd140732ce4/227960  new=8fc1794d11d2923e89cd1ef7c2f477eec1fec0c84ed6743a625ba99601a1a01b/227952
```

独立 verifier（`wp12g_verify_initrd.py`，`RESULT: PASS`）：条目数/顺序/名称相同；恰 1 个变化且为该 `pppoe.ko`；所有非目标条目逐字节相同；295 个 5.6.3 `.ko` 与 `sbin/tc`、`usr/sbin/tc`（`5d74b6f2…`）不变；metadata 全保持；逐条 delta 和 = 归档 delta（-8）；目标 payload 与 #139 源 `.ko` 逐字节相等。完整输出：`wp12g_verify_initrd.txt`。


## 7. Task E：ITS / FIT / tftp

### 7.1 ITS

- `$B/xg-md-fwdfast-p0-wp12g.its`，1186 B / `d63c93476360b5564da812b1802fa6940ba2e47d6eba23065d2798b42e5ee560`。
- 相对 wp12f ITS 仅 2 行变化（`description` 与 ramdisk `data` 路径）：
```diff
-    description = "xg-md-fwdfast-p0-wp12f";
+    description = "xg-md-fwdfast-p0-wp12g";
-            data = /incbin/("/home/free/xg-ros/build/initrd-fp-p0-wp12f.cpio");
+            data = /incbin/("/home/free/xg-ros/build/initrd-fp-p0-wp12g.cpio");
```
（完整 `diff -u` 见 `wp12g_its.diff`；kernel `data` 路径不变，内容为 #139 `Image.gz`；fdt 仍为 `xg-md-fp-p0-wp9dbg.dtb`，load 0x8FC00000。）

### 7.2 ITB 与成员

| 对象 | 大小 (B) | SHA-256 |
|---|---:|---|
| `/srv/tftp/xg-md/xg-md-fwdfast-p0-wp12g.itb` | 126281431 | `0c21bcd5242eca3041618d6ba9bc8ceb9e7eef09c8c32c33b946b6a9db657f58` |

- `mkimage -l` 与 `dumpimage -l` 输出相同（`wp12g_mkimage_l.txt` / `wp12g_dumpimage_l.txt`）。
- FIT 成员哈希（`wp12g_fit_member_hashes.txt`）：
  - kernel：17,210,151 B / `c1a255a4…`（= #139 `Image.gz`）
  - fdt：24,281 B / `61c47d1d…`（未变）
  - ramdisk：109,045,208 B / `a0b1b2110c7219a2dffb60b334671eb9c81f0aca998c923e82e998b175edcf09`（= wp12g initrd）

### 7.3 Layout（6 组区间）与余量

完整输出：`$S/evidence/wp12g_layout_check.txt`（`RESULT: PASS`）。
```text
region         start      end(excl)  size
FIT src        0x88000000 0x8F86E6D7 126,281,431
kernel         0x82000000 0x84822808  42,084,360
fdt            0x8FC00000 0x8FC05ED9      24,281
ramdisk        0x90000000 0x967FE5D8 109,045,208
6 组两两检查：全部 OK（不相交）
FIT 源末端 -> fdt load      : 3,741,993 B (0x00391929)
fdt 末端   -> ramdisk load  : 4,170,023 B (0x003FA127)
ramdisk 末端 -> DRAM top    : 159,390,248 B (0x09801A28)
kernel 末端 -> FIT 源起点   : 58,578,936 B (0x037DD7F8)
```
- 相比 wp12f：ITB `-272 B`（126,281,703→126,281,431），余量 `+272 B`（3,741,721→3,741,993），仍充裕。

### 7.4 `/srv/tftp` 保护

| 文件 | SHA-256 | 状态 |
|---|---|---|
| `/srv/tftp/m22.itb` | `a7e1c6172689252bac7a760fca24beda87fb88b495367038d2bb0ad8dceea3aa` | 未变 |
| `/srv/tftp/xg-md/xg-md-fwdfast-p0-wp11d.itb` | `0e1cf3a411c3ba14b2249429d77b87c803f63f4e057b64615eca719dce36d428` | 未变 |
| `/srv/tftp/xg-md/xg-md-fwdfast-p0-wp12b.itb` | `9aa6a8aada7547a53f39c604d8208c80d0d5f508cefb3d7eccf2ba80dc78a66e` | 未变 |
| `/srv/tftp/xg-md/xg-md-fwdfast-p0-wp12c.itb` | `35d00cd3f7f9d49664cb40ceb878d46b333df3fb60c4e4c16c0d9c43192685cb` | 未变 |
| `/srv/tftp/xg-md/xg-md-fwdfast-p0-wp12d.itb` | `d7ccdb9fd59b0192d9d954456e8aadf1f027643e3b6dd32ec45065a6205f5fa0` | 未变 |
| `/srv/tftp/xg-md/xg-md-fwdfast-p0-wp12e.itb` | `9181f559b408355ec7c63178e4acac1b11cd7ae8d2b7079022ef522a936a24b4` | 未变 |
| `/srv/tftp/xg-md/xg-md-fwdfast-p0-wp12f.itb` | `61939a7edb54fe568dcff95730070ba5f6a726114646cbb42178dc205406a043` | 未变 |
| `/srv/tftp/xg-md/xg-md-fp-p0-wp9dbg.dtb` | `61c47d1d795671114a56c814cfc4c75f46567ffdaf395da9b7b7a4232caa60e2` | 未变 |

- 前后快照（`wp12g_tftp_before.txt` / `_after.txt`）diff：仅新增 `xg-md/xg-md-fwdfast-p0-wp12g.itb` 及其 sha 行；目录 `total`/mtime 自然变化。
- 根目录受保护件 `/srv/tftp/m22.itb` 亦为 `a7e1c617…`（与历史记录一致；注意 `/srv/tftp/xg-md/m22.itb` 是另一文件，本波同样未动）。


## 8. wp12g 部署身份表（166 payload）

> 166 行 = wp12f 已部署的 166 个 6.18.60 payload 条目；本波仅 `pppoe.ko` 对应的一行变化，其余 165 行与 wp12f 部署表逐字节相同（verifier 已对整档证明）。另有 2 个 `nf_reject_ipv{4,6}.ko` 仍为 `=m` 时代遗留、内核为 `=y` 内建，故意不替换。

| # | 组 | initrd 内路径 | wp12g SHA-256 | 大小 | 构建源 |
|---|---|---|---|---:|---|
| 1 | PON | `lib/modules/6.18.60/airoha-en7572.ko` | `20ccfe5a09773349feb003d0fd37be6d56f827f40030eb6cb05157296d3ee017` | 147136 | `/home/free/xg-ros/build/wp12f2/group3/frontends/airoha-en7572.ko` |
| 2 | PON | `lib/modules/6.18.60/airoha-paged-bosa.ko` | `f0d564ab786b8405e71193d4439894cf623c190e863f3babc5d10ec8792ace61` | 113088 | `/home/free/xg-ros/build/wp12f2/group3/frontends/airoha-paged-bosa.ko` |
| 3 | PON | `lib/modules/6.18.60/airoha-pon-frontend-core.ko` | `6eb6a90ce535562cea68f80b82b0fe8957c5ae7772aa7575a325b6ccddbf6974` | 59328 | `/home/free/xg-ros/build/wp12f2/group3/frontends/airoha-pon-frontend-core.ko` |
| 4 | PON | `lib/modules/6.18.60/airoha-xpon.ko` | `9eec60907493f72d2d32812df389aba0c40d62f61e1dda8cb51ef4b6abbc1998` | 887496 | `/home/free/xg-ros/build/wp12f2/group3/xpon/airoha-xpon.ko` |
| 5 | K | `ros/air_en8811h.ko` | `dd1d276c6821cca3c67cc0c1c877f2f97e4899f10275b8253b36f215fd690d73` | 109176 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/drivers/net/phy/air_en8811h.ko` |
| 6 | PON | `ros/bndl/pon/lib/modules/6.18.60/drivers/trex.ko` | `b2fbaedb6af6e8ca792426d681ce90f6c2129793b26f55d760fdb940ffabb6b3` | 79184 | `/home/free/xg-ros/build/wp12f2/group3/trex_compat/trex_compat.ko` |
| 7 | PON | `ros/bndl/pon/lib/modules/6.18.60/drivers/trex/misc/trex_sniffer.ko` | `d68d14b10a4e3a9fd02805bd00e0afd1ca33e08cb5218b4ca6f7855f234057c1` | 37816 | `/home/free/xg-ros/build/wp12f2/group3/trexmods/trex_sniffer.ko` |
| 8 | PON | `ros/bndl/pon/lib/modules/6.18.60/drivers/trex/net/omciibc.ko` | `b602a43a97866535b04511041da52addda9cd84bf351679cbf5e591a482abee7` | 39432 | `/home/free/xg-ros/build/wp12f2/group3/trexmods/omciibc.ko` |
| 9 | PON | `ros/bndl/pon/lib/modules/6.18.60/drivers/trex/net/trex_ifomci.ko` | `0229f787b58dc1b562d9b63cc87408edc03b09262678581fd355ab550f0de63e` | 37784 | `/home/free/xg-ros/build/wp12f2/group3/trexmods/trex_ifomci.ko` |
| 10 | PON | `ros/bndl/pon/lib/modules/6.18.60/drivers/trex/net/trex_iftrap.ko` | `1a6291f1de4c692928a7a8753e7d96b35c294ce1aa923af5fedca65e0fffc273` | 37784 | `/home/free/xg-ros/build/wp12f2/group3/trexmods/trex_iftrap.ko` |
| 11 | PON | `ros/bndl/pon/lib/modules/6.18.60/drivers/trex/pon/trex.ko` | `d6bef0a2aa165ac53c40afd8b00524e54d3174aab799f870c9655d589f5760c2` | 79096 | `/home/free/xg-ros/build/wp12f2/group3/trexmods/trex.ko` |
| 12 | PON | `ros/bndl/pon/lib/modules/6.18.60/drivers/trex/pon/trex_mactab_ext.ko` | `65191b6511dcf3d6937ebbad2e440a756128969b5a9460a098eab7c88b1066ab` | 37848 | `/home/free/xg-ros/build/wp12f2/group3/trexmods/trex_mactab_ext.ko` |
| 13 | PON | `ros/bndl/pon/lib/modules/6.18.60/drivers/trex/pon/trex_os.ko` | `8380c209f41cb637277208c72b4584679ac8d46d299cb0baa6b13a1c98b86ca5` | 37736 | `/home/free/xg-ros/build/wp12f2/group3/trexmods/trex_os.ko` |
| 14 | PON | `ros/bndl/pon/lib/modules/6.18.60/drivers/trex/pon/trex_otag.ko` | `ab13c8da36fbdf174c7af9a9bdaafe6094c59cbe9d847654448b38ba0c06005b` | 37760 | `/home/free/xg-ros/build/wp12f2/group3/trexmods/trex_otag.ko` |
| 15 | PON | `ros/bndl/pon/lib/modules/6.18.60/drivers/trex/pon/trex_syscall.ko` | `19f49c118a064edb0066347c0e28755a178e2c84e401e47573c81e4d90a916f2` | 37816 | `/home/free/xg-ros/build/wp12f2/group3/trexmods/trex_syscall.ko` |
| 16 | PON | `ros/bndl/pon/lib/modules/6.18.60/drivers/trex/pon/trex_vtagid_ext.ko` | `b1953d3a8095b96f4d067ff4ca8e3950be995c5d17eaa4c3159694f8fc262574` | 37848 | `/home/free/xg-ros/build/wp12f2/group3/trexmods/trex_vtagid_ext.ko` |
| 17 | PON | `ros/bndl/pon/lib/modules/6.18.60/drivers/trex/pon/trex_xge_ext.ko` | `b3b722d32aff10fcc7ddc6d92b3f92049cf4888b3a59bab6b2bd793cfd7e2087` | 37816 | `/home/free/xg-ros/build/wp12f2/group3/trexmods/trex_xge_ext.ko` |
| 18 | PON | `ros/bndl/pon/lib/modules/6.18.60/drivers/trex/trex.ko` | `b2fbaedb6af6e8ca792426d681ce90f6c2129793b26f55d760fdb940ffabb6b3` | 79184 | `/home/free/xg-ros/build/wp12f2/group3/trex_compat/trex_compat.ko` |
| 19 | PON | `ros/bndl/pon/lib/modules/6.18.60/drivers/trex/trextrex/trex.ko` | `b2fbaedb6af6e8ca792426d681ce90f6c2129793b26f55d760fdb940ffabb6b3` | 79184 | `/home/free/xg-ros/build/wp12f2/group3/trex_compat/trex_compat.ko` |
| 20 | PON | `ros/bndl/pon/lib/modules/6.18.60/drivers/trex_trex.ko` | `b2fbaedb6af6e8ca792426d681ce90f6c2129793b26f55d760fdb940ffabb6b3` | 79184 | `/home/free/xg-ros/build/wp12f2/group3/trex_compat/trex_compat.ko` |
| 21 | PON | `ros/bndl/pon/lib/modules/6.18.60/drivers/trextrex.ko` | `b2fbaedb6af6e8ca792426d681ce90f6c2129793b26f55d760fdb940ffabb6b3` | 79184 | `/home/free/xg-ros/build/wp12f2/group3/trex_compat/trex_compat.ko` |
| 22 | W | `ros/cls_fw.ko` | `1e752ba2859abda7bc7a610b429ca1a0184b353ed64ee94be9629a4fa62e52fd` | 117600 | `/home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod/cls_fw/cls_fw.ko` |
| 23 | K | `ros/ebtable_filter.ko` | `a50ca01701724bf25f15faae5fb53ec22949cd7246f65f54e8f20736eb1dccf2` | 46680 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/net/bridge/netfilter/ebtable_filter.ko` |
| 24 | K | `ros/ebtable_nat.ko` | `b38defbad002025f70d932e8b54341efed55ecba23da22fb825fc834288202a4` | 46584 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/net/bridge/netfilter/ebtable_nat.ko` |
| 25 | K | `ros/ebtables.ko` | `c4c9044e5c854ce930b548dd1437a48c5ea784dd71a81fcb9a38f039197b6750` | 325920 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/net/bridge/netfilter/ebtables.ko` |
| 26 | W | `ros/en7581_fp.ko` | `09cd90f999d620dabb777f15274d44c10ce13aa3e257216e39923cd346e8050c` | 1195120 | `/home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod/en7581_fp/en7581_fp.ko` |
| 27 | K | `ros/ip6_gre.ko` | `94009439022b66dd5f738d52073976df3f69af4f66fc5cb5e01d99a20426661f` | 311032 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/net/ipv6/ip6_gre.ko` |
| 28 | K | `ros/ip6_tunnel.ko` | `386195f20d181ef55d0093193b7276016a0bd2faf4ea2037d0bcb264fdf24fbd` | 359128 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/net/ipv6/ip6_tunnel.ko` |
| 29 | K | `ros/ipip.ko` | `f9479dc60dd13f4755f7274eb94bf199f36e110cb4dd59b94133ffad4d815b48` | 117824 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/net/ipv4/ipip.ko` |
| 30 | PON | `ros/lib/modules/6.18.60/airoha-en7572.ko` | `20ccfe5a09773349feb003d0fd37be6d56f827f40030eb6cb05157296d3ee017` | 147136 | `/home/free/xg-ros/build/wp12f2/group3/frontends/airoha-en7572.ko` |
| 31 | PON | `ros/lib/modules/6.18.60/airoha-paged-bosa.ko` | `f0d564ab786b8405e71193d4439894cf623c190e863f3babc5d10ec8792ace61` | 113088 | `/home/free/xg-ros/build/wp12f2/group3/frontends/airoha-paged-bosa.ko` |
| 32 | PON | `ros/lib/modules/6.18.60/airoha-pon-frontend-core.ko` | `6eb6a90ce535562cea68f80b82b0fe8957c5ae7772aa7575a325b6ccddbf6974` | 59328 | `/home/free/xg-ros/build/wp12f2/group3/frontends/airoha-pon-frontend-core.ko` |
| 33 | PON | `ros/lib/modules/6.18.60/airoha-xpon.ko` | `9eec60907493f72d2d32812df389aba0c40d62f61e1dda8cb51ef4b6abbc1998` | 887496 | `/home/free/xg-ros/build/wp12f2/group3/xpon/airoha-xpon.ko` |
| 34 | W | `ros/lib/modules/6.18.60/drivers/net/mpls_fp.ko` | `6d13aeeda6213b2c6d55ca9394b16a87d58444ade197dafa5890fe7845ff7dba` | 78768 | `/home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod/mpls_fp/mpls_fp.ko` |
| 35 | W | `ros/lib/modules/6.18.60/drivers/net/packet_hook.ko` | `85c8a815610c847da875242d92a57591f5d8fa63f97e5cd59b75d9ef01b5e804` | 1293808 | `/home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod/packet_hook/packet_hook.ko` |
| 36 | W | `ros/lib/modules/6.18.60/drivers/net/phy_helper.ko` | `7b366130fba6bbc2eab141bce8242bee58f994619d298c753dd7aa47f9e4f524` | 744336 | `/home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod/phy_helper/phy_helper.ko` |
| 37 | W | `ros/lib/modules/6.18.60/drivers/net/switch.ko` | `1803b466370e3d70134b4cf26cbedaf5c95a6a6b1bf9483063de8c1c8b028071` | 549176 | `/home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod/switch/switch.ko` |
| 38 | W | `ros/lib/modules/6.18.60/drivers/net/vxlan2.ko` | `b4e4865d02ef2be49f3099f702d51b1e5f0d93119f84a6c9738adf559f5c0751` | 626648 | `/home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod/vxlan2/vxlan2.ko` |
| 39 | K | `ros/lib/modules/6.18.60/kernel/drivers/net/bonding/bonding.ko` | `f52ec64091d82009ce987cd6d81ad8ec382b566ae549aec70b425b09914ca550` | 1275648 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/drivers/net/bonding/bonding.ko` |
| 40 | K | `ros/lib/modules/6.18.60/kernel/drivers/net/macvlan.ko` | `40cf4d41849ecade2be5bb394c2fa8f75e3a09d78744f65a0df5470af396083e` | 255744 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/drivers/net/macvlan.ko` |
| 41 | K | `ros/lib/modules/6.18.60/kernel/drivers/net/ppp/ppp_generic.ko` | `f3d54a6b3fdff65a0e78ac0f387fa8129de47c360863ab4841a254aa31a90207` | 555888 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/drivers/net/ppp/ppp_generic.ko` |
| 42 | K | `ros/lib/modules/6.18.60/kernel/drivers/net/ppp/pppoe.ko` | `8fc1794d11d2923e89cd1ef7c2f477eec1fec0c84ed6743a625ba99601a1a01b` | 227952 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/drivers/net/ppp/pppoe.ko` |
| 43 | K | `ros/lib/modules/6.18.60/kernel/drivers/net/ppp/pppox.ko` | `5a89976487376dbf03f44c24f39b395a515859aa6aa47dba89d9f182ca5e5748` | 64960 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/drivers/net/ppp/pppox.ko` |
| 44 | K | `ros/lib/modules/6.18.60/kernel/drivers/net/slip/slhc.ko` | `fd1f58c04f8c975d7962c809f88fd2aa96bd986975a19cd86bb8fc883df77791` | 84736 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/drivers/net/slip/slhc.ko` |
| 45 | K | `ros/lib/modules/6.18.60/kernel/drivers/net/wireguard/wireguard.ko` | `34adb17afe10338aa9d9cba51f02a1125a34ad506f3e681ea68b80ace14f44d6` | 1038512 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/drivers/net/wireguard/wireguard.ko` |
| 46 | K | `ros/lib/modules/6.18.60/kernel/net/bridge/netfilter/ebt_802_3.ko` | `a7643754c9545faab3dc6504e8e64e3dc4c1a6715783b3cb592e3c7208b81a98` | 44112 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/net/bridge/netfilter/ebt_802_3.ko` |
| 47 | K | `ros/lib/modules/6.18.60/kernel/net/bridge/netfilter/ebt_arp.ko` | `f309178ddb976dac153c6072c194c7b041c75d268afd2643ec6e78ab7129e14a` | 49160 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/net/bridge/netfilter/ebt_arp.ko` |
| 48 | K | `ros/lib/modules/6.18.60/kernel/net/bridge/netfilter/ebt_arpreply.ko` | `c8db92a0eb360937c2f3cd3335f89c3dab49ae4b6f7ea80c3ab28e27be7a6a0d` | 46360 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/net/bridge/netfilter/ebt_arpreply.ko` |
| 49 | K | `ros/lib/modules/6.18.60/kernel/net/bridge/netfilter/ebt_dnat.ko` | `2492a7b9b2224c77f205858e471e7877452c7b6a89775dcb45fa4afac6e1ad00` | 45512 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/net/bridge/netfilter/ebt_dnat.ko` |
| 50 | K | `ros/lib/modules/6.18.60/kernel/net/bridge/netfilter/ebt_ip.ko` | `29f2ecb326908b85e42fff801e8b8c57326a6e6385bbca9c9416efdc30535282` | 46320 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/net/bridge/netfilter/ebt_ip.ko` |
| 51 | K | `ros/lib/modules/6.18.60/kernel/net/bridge/netfilter/ebt_ip6.ko` | `b4561764e9a0750b7e271282b517fec385a0a5dc790d52218719a9fad737e9c5` | 47736 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/net/bridge/netfilter/ebt_ip6.ko` |
| 52 | K | `ros/lib/modules/6.18.60/kernel/net/bridge/netfilter/ebt_limit.ko` | `a88546971470f80a3b797717beab65fc01140f022b559d6a8281f64be55699d2` | 54904 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/net/bridge/netfilter/ebt_limit.ko` |
| 53 | K | `ros/lib/modules/6.18.60/kernel/net/bridge/netfilter/ebt_mark.ko` | `799ceeb9d93ae464c10bd8fa90f3e072e7c148a38dce59963ca467c7eab73cee` | 62592 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/net/bridge/netfilter/ebt_mark.ko` |
| 54 | K | `ros/lib/modules/6.18.60/kernel/net/bridge/netfilter/ebt_mark_m.ko` | `326cdddc142548ffd1b38f79570a67ad0f3f027494f69f598f1160ab80733221` | 73720 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/net/bridge/netfilter/ebt_mark_m.ko` |
| 55 | K | `ros/lib/modules/6.18.60/kernel/net/bridge/netfilter/ebt_pkttype.ko` | `fca21ab2c6b4c1a8a6b263a8c2d37b85babd6521b9a27570dd54fc57c13b16c7` | 42392 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/net/bridge/netfilter/ebt_pkttype.ko` |
| 56 | K | `ros/lib/modules/6.18.60/kernel/net/bridge/netfilter/ebt_redirect.ko` | `a0cdcbac7cbf6e38152d2a94618e18bcfd74c243fcff514909415e069c73dc3d` | 44760 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/net/bridge/netfilter/ebt_redirect.ko` |
| 57 | K | `ros/lib/modules/6.18.60/kernel/net/bridge/netfilter/ebt_snat.ko` | `54e3e308ca54c4e8ddc8fbf0de26cc45f1c41413a2a332c0f532144f8b92aaa3` | 43280 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/net/bridge/netfilter/ebt_snat.ko` |
| 58 | K | `ros/lib/modules/6.18.60/kernel/net/bridge/netfilter/ebt_stp.ko` | `da1465cf4a46fab843cbb21cf0c83b555aa405aa64487f403c13fa0f3008589f` | 55840 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/net/bridge/netfilter/ebt_stp.ko` |
| 59 | K | `ros/lib/modules/6.18.60/kernel/net/bridge/netfilter/ebt_vlan.ko` | `aaa628e576ce0b85123e5440d6560cefe177740956b3317fc4fa2dd12003e8f6` | 45752 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/net/bridge/netfilter/ebt_vlan.ko` |
| 60 | K | `ros/lib/modules/6.18.60/kernel/net/bridge/netfilter/ebtable_filter.ko` | `a50ca01701724bf25f15faae5fb53ec22949cd7246f65f54e8f20736eb1dccf2` | 46680 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/net/bridge/netfilter/ebtable_filter.ko` |
| 61 | K | `ros/lib/modules/6.18.60/kernel/net/bridge/netfilter/ebtable_nat.ko` | `b38defbad002025f70d932e8b54341efed55ecba23da22fb825fc834288202a4` | 46584 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/net/bridge/netfilter/ebtable_nat.ko` |
| 62 | K | `ros/lib/modules/6.18.60/kernel/net/bridge/netfilter/ebtables.ko` | `c4c9044e5c854ce930b548dd1437a48c5ea784dd71a81fcb9a38f039197b6750` | 325920 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/net/bridge/netfilter/ebtables.ko` |
| 63 | K | `ros/lib/modules/6.18.60/kernel/net/ipv4/ipip.ko` | `f9479dc60dd13f4755f7274eb94bf199f36e110cb4dd59b94133ffad4d815b48` | 117824 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/net/ipv4/ipip.ko` |
| 64 | K | `ros/lib/modules/6.18.60/kernel/net/ipv4/udp_tunnel.ko` | `4656e8182fc47043cd10c0329887d54827aa2440564598874b3634cfd5964f3a` | 179096 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/net/ipv4/udp_tunnel.ko` |
| 65 | K | `ros/lib/modules/6.18.60/kernel/net/ipv6/ip6_gre.ko` | `94009439022b66dd5f738d52073976df3f69af4f66fc5cb5e01d99a20426661f` | 311032 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/net/ipv6/ip6_gre.ko` |
| 66 | K | `ros/lib/modules/6.18.60/kernel/net/ipv6/ip6_tunnel.ko` | `386195f20d181ef55d0093193b7276016a0bd2faf4ea2037d0bcb264fdf24fbd` | 359128 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/net/ipv6/ip6_tunnel.ko` |
| 67 | K | `ros/lib/modules/6.18.60/kernel/net/ipv6/ip6_udp_tunnel.ko` | `e7f690b33de5eec4dbd2656af725e971855fa0f43efb14a6ebdb3e5ad9c13204` | 83680 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/net/ipv6/ip6_udp_tunnel.ko` |
| 68 | K | `ros/lib/modules/6.18.60/kernel/net/ipv6/sit.ko` | `b8b1e0757c5f9387c6b8e3054f94b555d0dbdc79233c57f15cf7f7b6eae9eee9` | 266624 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/net/ipv6/sit.ko` |
| 69 | W | `ros/lib/modules/6.18.60/misc/dot1x.ko` | `aacc2d441055d4d92e05ef7d31c0f49358169820f11686931537863abb471013` | 95352 | `/home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod/dot1x/dot1x.ko` |
| 70 | W | `ros/lib/modules/6.18.60/misc/pppoefp.ko` | `85f10b1a9e75f8dd5d528f677f2a95cf2742e1d3d9e5044d69d2179e99b86afb` | 72288 | `/home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod/pppoefp/pppoefp.ko` |
| 71 | W | `ros/lib/modules/6.18.60/misc/romon.ko` | `3e3bac03ac0121550b90d967ed24f82dcaa4671053e61895f7e220f8d2e35dc1` | 73856 | `/home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod/romon/romon.ko` |
| 72 | W | `ros/lib/modules/6.18.60/misc/traffic_gen.ko` | `27acc32f17c1e8f74e7f175fd05d99fb6fc8a52f753fcf5a09d670f4c9208a51` | 217256 | `/home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod/traffic_gen/traffic_gen.ko` |
| 73 | K | `ros/lib/modules/6.18.60/net/bridge/netfilter/ebt_802_3.ko` | `a7643754c9545faab3dc6504e8e64e3dc4c1a6715783b3cb592e3c7208b81a98` | 44112 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/net/bridge/netfilter/ebt_802_3.ko` |
| 74 | K | `ros/lib/modules/6.18.60/net/bridge/netfilter/ebt_arp.ko` | `f309178ddb976dac153c6072c194c7b041c75d268afd2643ec6e78ab7129e14a` | 49160 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/net/bridge/netfilter/ebt_arp.ko` |
| 75 | K | `ros/lib/modules/6.18.60/net/bridge/netfilter/ebt_arpreply.ko` | `c8db92a0eb360937c2f3cd3335f89c3dab49ae4b6f7ea80c3ab28e27be7a6a0d` | 46360 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/net/bridge/netfilter/ebt_arpreply.ko` |
| 76 | K | `ros/lib/modules/6.18.60/net/bridge/netfilter/ebt_dnat.ko` | `2492a7b9b2224c77f205858e471e7877452c7b6a89775dcb45fa4afac6e1ad00` | 45512 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/net/bridge/netfilter/ebt_dnat.ko` |
| 77 | K | `ros/lib/modules/6.18.60/net/bridge/netfilter/ebt_ip.ko` | `29f2ecb326908b85e42fff801e8b8c57326a6e6385bbca9c9416efdc30535282` | 46320 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/net/bridge/netfilter/ebt_ip.ko` |
| 78 | K | `ros/lib/modules/6.18.60/net/bridge/netfilter/ebt_ip6.ko` | `b4561764e9a0750b7e271282b517fec385a0a5dc790d52218719a9fad737e9c5` | 47736 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/net/bridge/netfilter/ebt_ip6.ko` |
| 79 | K | `ros/lib/modules/6.18.60/net/bridge/netfilter/ebt_limit.ko` | `a88546971470f80a3b797717beab65fc01140f022b559d6a8281f64be55699d2` | 54904 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/net/bridge/netfilter/ebt_limit.ko` |
| 80 | K | `ros/lib/modules/6.18.60/net/bridge/netfilter/ebt_mark.ko` | `799ceeb9d93ae464c10bd8fa90f3e072e7c148a38dce59963ca467c7eab73cee` | 62592 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/net/bridge/netfilter/ebt_mark.ko` |
| 81 | K | `ros/lib/modules/6.18.60/net/bridge/netfilter/ebt_mark_m.ko` | `326cdddc142548ffd1b38f79570a67ad0f3f027494f69f598f1160ab80733221` | 73720 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/net/bridge/netfilter/ebt_mark_m.ko` |
| 82 | K | `ros/lib/modules/6.18.60/net/bridge/netfilter/ebt_pkttype.ko` | `fca21ab2c6b4c1a8a6b263a8c2d37b85babd6521b9a27570dd54fc57c13b16c7` | 42392 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/net/bridge/netfilter/ebt_pkttype.ko` |
| 83 | K | `ros/lib/modules/6.18.60/net/bridge/netfilter/ebt_redirect.ko` | `a0cdcbac7cbf6e38152d2a94618e18bcfd74c243fcff514909415e069c73dc3d` | 44760 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/net/bridge/netfilter/ebt_redirect.ko` |
| 84 | K | `ros/lib/modules/6.18.60/net/bridge/netfilter/ebt_snat.ko` | `54e3e308ca54c4e8ddc8fbf0de26cc45f1c41413a2a332c0f532144f8b92aaa3` | 43280 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/net/bridge/netfilter/ebt_snat.ko` |
| 85 | K | `ros/lib/modules/6.18.60/net/bridge/netfilter/ebt_stp.ko` | `da1465cf4a46fab843cbb21cf0c83b555aa405aa64487f403c13fa0f3008589f` | 55840 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/net/bridge/netfilter/ebt_stp.ko` |
| 86 | K | `ros/lib/modules/6.18.60/net/bridge/netfilter/ebt_vlan.ko` | `aaa628e576ce0b85123e5440d6560cefe177740956b3317fc4fa2dd12003e8f6` | 45752 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/net/bridge/netfilter/ebt_vlan.ko` |
| 87 | K | `ros/lib/modules/6.18.60/net/bridge/netfilter/ebtable_filter.ko` | `a50ca01701724bf25f15faae5fb53ec22949cd7246f65f54e8f20736eb1dccf2` | 46680 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/net/bridge/netfilter/ebtable_filter.ko` |
| 88 | K | `ros/lib/modules/6.18.60/net/bridge/netfilter/ebtable_nat.ko` | `b38defbad002025f70d932e8b54341efed55ecba23da22fb825fc834288202a4` | 46584 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/net/bridge/netfilter/ebtable_nat.ko` |
| 89 | K | `ros/lib/modules/6.18.60/net/bridge/netfilter/ebtables.ko` | `c4c9044e5c854ce930b548dd1437a48c5ea784dd71a81fcb9a38f039197b6750` | 325920 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/net/bridge/netfilter/ebtables.ko` |
| 90 | K | `ros/lib/modules/6.18.60/net/ipv4/ipip.ko` | `f9479dc60dd13f4755f7274eb94bf199f36e110cb4dd59b94133ffad4d815b48` | 117824 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/net/ipv4/ipip.ko` |
| 91 | K | `ros/lib/modules/6.18.60/net/ipv4/netfilter/nf_socket_ipv4.ko` | `be8dfec91224f7d5f770854cdde763b44bc2bd51d65f7b53c93d02cf7f93c216` | 63736 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/net/ipv4/netfilter/nf_socket_ipv4.ko` |
| 92 | K | `ros/lib/modules/6.18.60/net/ipv4/netfilter/nf_tproxy_ipv4.ko` | `0d0c997135763fb1625baaed72a708b476f0b13b07f6f94246579a6c3a38e9de` | 66024 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/net/ipv4/netfilter/nf_tproxy_ipv4.ko` |
| 93 | K | `ros/lib/modules/6.18.60/net/ipv4/netfilter/nft_fib_ipv4.ko` | `0ccb203447c1fbac3218db9a3a364a85aebb579e97c1f9d4885e33b314d42d61` | 87104 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/net/ipv4/netfilter/nft_fib_ipv4.ko` |
| 94 | K | `ros/lib/modules/6.18.60/net/ipv4/netfilter/nft_reject_ipv4.ko` | `f791d3e4b720272786f55dd21fc4d3d96d2359f17f0800077190e125630891b1` | 69224 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/net/ipv4/netfilter/nft_reject_ipv4.ko` |
| 95 | W | `ros/lib/modules/6.18.60/net/ipv4/unicl.ko` | `73c24d98fa9afa44f0621eb8232a80ebd2e9acf421fb41e1162883c578abb4b2` | 553600 | `/home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod/unicl/unicl.ko` |
| 96 | K | `ros/lib/modules/6.18.60/net/ipv6/ip6_gre.ko` | `94009439022b66dd5f738d52073976df3f69af4f66fc5cb5e01d99a20426661f` | 311032 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/net/ipv6/ip6_gre.ko` |
| 97 | K | `ros/lib/modules/6.18.60/net/ipv6/ip6_tunnel.ko` | `386195f20d181ef55d0093193b7276016a0bd2faf4ea2037d0bcb264fdf24fbd` | 359128 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/net/ipv6/ip6_tunnel.ko` |
| 98 | K | `ros/lib/modules/6.18.60/net/ipv6/netfilter/nf_socket_ipv6.ko` | `857a8f95e795530bfe1373d119b16545096a1efde8869d30e726c97f246d451e` | 56032 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/net/ipv6/netfilter/nf_socket_ipv6.ko` |
| 99 | K | `ros/lib/modules/6.18.60/net/ipv6/netfilter/nf_tproxy_ipv6.ko` | `2db981d7ff58db6224c89f56f2a36cf2c9d22c105af94cad9958a3f837f05fba` | 66792 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/net/ipv6/netfilter/nf_tproxy_ipv6.ko` |
| 100 | K | `ros/lib/modules/6.18.60/net/ipv6/netfilter/nft_fib_ipv6.ko` | `cdc2427ef77a534d94eb26f7db08a57a1bb6a7f651b51b299e4779dbe232c8b6` | 71376 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/net/ipv6/netfilter/nft_fib_ipv6.ko` |
| 101 | K | `ros/lib/modules/6.18.60/net/ipv6/netfilter/nft_reject_ipv6.ko` | `e65026699eecc8d30a958dd74a4fdb288ed72f197954d895687bc5c5b666df26` | 68536 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/net/ipv6/netfilter/nft_reject_ipv6.ko` |
| 102 | K | `ros/lib/modules/6.18.60/net/ipv6/sit.ko` | `b8b1e0757c5f9387c6b8e3054f94b555d0dbdc79233c57f15cf7f7b6eae9eee9` | 266624 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/net/ipv6/sit.ko` |
| 103 | W | `ros/lib/modules/6.18.60/net/l2tp.ko` | `46302af1598b827f18b7086636b118c0ae8fb4b8a2a75a030fc08d5ef714b8db` | 376784 | `/home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod/l2tp/l2tp.ko` |
| 104 | K | `ros/lib/modules/6.18.60/net/netfilter/nf_flow_table.ko` | `627307781668ea64974179230da553e08837a1ee79e18a6b24f098c00a888480` | 533136 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/net/netfilter/nf_flow_table.ko` |
| 105 | K | `ros/lib/modules/6.18.60/net/netfilter/nf_flow_table_inet.ko` | `9ce37bc70468e1ce3a415b4608b7da2e2e50aa6a7b5f0bc4d43a8f4413a02766` | 54696 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/net/netfilter/nf_flow_table_inet.ko` |
| 106 | K | `ros/lib/modules/6.18.60/net/netfilter/nf_log_syslog.ko` | `6cc05e13489aec3f89573b740fe76e8858af3a9193cdf761f362ea049bad7030` | 116888 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/net/netfilter/nf_log_syslog.ko` |
| 107 | K | `ros/lib/modules/6.18.60/net/netfilter/nf_tables.ko` | `ad140a2b8162ee2ea92015cbf3118bfbec95721130a44688c7ed6b03bea785f6` | 2900776 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/net/netfilter/nf_tables.ko` |
| 108 | K | `ros/lib/modules/6.18.60/net/netfilter/nft_chain_nat.ko` | `fb41db37f6dfa7487c062da38b86fb14e26c17f27c1360ac9fd4f3347027b35e` | 57736 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/net/netfilter/nft_chain_nat.ko` |
| 109 | K | `ros/lib/modules/6.18.60/net/netfilter/nft_ct.ko` | `c6176cde0f5556c8333d90c2c47944f873abe5c3d33110e7f4132c6ce639e6d7` | 160792 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/net/netfilter/nft_ct.ko` |
| 110 | K | `ros/lib/modules/6.18.60/net/netfilter/nft_fib.ko` | `91d7dbc112e1239a03afa4c42681c2c2e3b1c0c563ac8c0bf7bdda2f432fc376` | 78368 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/net/netfilter/nft_fib.ko` |
| 111 | K | `ros/lib/modules/6.18.60/net/netfilter/nft_fib_inet.ko` | `eafcd5e48542617027392df04582d74b33f40ac589458d9748b2c74ba84acf78` | 68016 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/net/netfilter/nft_fib_inet.ko` |
| 112 | K | `ros/lib/modules/6.18.60/net/netfilter/nft_flow_offload.ko` | `f2c2811db3386fa879989d22ef30faee37a7b803a9fcf4b4662b77cec11976e5` | 89360 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/net/netfilter/nft_flow_offload.ko` |
| 113 | K | `ros/lib/modules/6.18.60/net/netfilter/nft_hash.ko` | `a20e43be044dff182ba806945b47ecef880492442dfff16f0b69d1dacc914f85` | 80672 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/net/netfilter/nft_hash.ko` |
| 114 | K | `ros/lib/modules/6.18.60/net/netfilter/nft_limit.ko` | `c554870f7136f55f13b9c1a1291b3fc8f1b576ca8604af48e74f33210be18461` | 113176 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/net/netfilter/nft_limit.ko` |
| 115 | K | `ros/lib/modules/6.18.60/net/netfilter/nft_log.ko` | `718b9c414b9661dd36d00f6ea808970952ee3295e3583a44bfc03f45eef698ad` | 85912 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/net/netfilter/nft_log.ko` |
| 116 | K | `ros/lib/modules/6.18.60/net/netfilter/nft_masq.ko` | `e9d8330e01928b262566784f1c6b65b96620ac3c8e7a0bd079644d6f5d931d58` | 59320 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/net/netfilter/nft_masq.ko` |
| 117 | K | `ros/lib/modules/6.18.60/net/netfilter/nft_nat.ko` | `7f2878424a3fce4bb3d02fdeb12edf54ccbbcfef4b3e260b8bdad17dea843b6a` | 68784 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/net/netfilter/nft_nat.ko` |
| 118 | K | `ros/lib/modules/6.18.60/net/netfilter/nft_numgen.ko` | `acce5c040d3188cfb7695551c88a0590c110229dbff7cc43dbc3ada235e00a80` | 83792 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/net/netfilter/nft_numgen.ko` |
| 119 | K | `ros/lib/modules/6.18.60/net/netfilter/nft_quota.ko` | `15244073edede5279e00bd12a672d0881263f1b9e0df890a168baeee01d3028a` | 94512 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/net/netfilter/nft_quota.ko` |
| 120 | K | `ros/lib/modules/6.18.60/net/netfilter/nft_redir.ko` | `1eb22f094acb8a901bc6ca76f0e9a582a7aa04ccc7845a83cddd796a0da8d06a` | 60376 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/net/netfilter/nft_redir.ko` |
| 121 | K | `ros/lib/modules/6.18.60/net/netfilter/nft_reject.ko` | `95b5e050a4bef56a80ab4f33feacb74c3eae7385e412e1751fd2ac885bf24172` | 71824 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/net/netfilter/nft_reject.ko` |
| 122 | K | `ros/lib/modules/6.18.60/net/netfilter/nft_reject_inet.ko` | `0c17fb174f242dd9f54e7e910b5e85c338963c39a24d947fce7ee7c2e3e09a62` | 71624 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/net/netfilter/nft_reject_inet.ko` |
| 123 | K | `ros/lib/modules/6.18.60/net/netfilter/nft_socket.ko` | `73554ac2d49a90471b8067a754289640d9dbbe63fdded87f98ad36f2522e42f4` | 76008 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/net/netfilter/nft_socket.ko` |
| 124 | K | `ros/lib/modules/6.18.60/net/netfilter/nft_tproxy.ko` | `dfe6ec94e775236ae673f0c07fa694f2266d06284a52f93ca866cce2d4543254` | 75936 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/net/netfilter/nft_tproxy.ko` |
| 125 | K | `ros/lib/modules/6.18.60/net/netfilter/xt_LOG.ko` | `8fe444cb195a9666fc8a853cb7a08695367b4d1e1aed246de423df0a4c49edc0` | 49696 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/net/netfilter/xt_LOG.ko` |
| 126 | K | `ros/lib/modules/6.18.60/net/netfilter/xt_mac.ko` | `6cedddd8c8cc103665280cef636539b194524ad92a0f0955780a621c6f02a041` | 51584 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/net/netfilter/xt_mac.ko` |
| 127 | W | `ros/lib/modules/6.18.60/net/netfilter/xt_misc.ko` | `1b8bcb5cfd5fae24eeef977f0308fb91e18e725824ec3774eddf30c40984064d` | 147064 | `/home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod/xt_misc/xt_misc.ko` |
| 128 | K | `ros/lib/modules/6.18.60/net/sched/act_gact.ko` | `c713d7995dc5a411350d3f9326fac39e0583b8b3e87ef53d0d67da3149c4746f` | 99168 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/net/sched/act_gact.ko` |
| 129 | K | `ros/lib/modules/6.18.60/net/sched/act_mirred.ko` | `b64eeaf82601ef16c76f92a7651b553bf33ddf053d28223d478b6580aad1cca3` | 148560 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/net/sched/act_mirred.ko` |
| 130 | K | `ros/lib/modules/6.18.60/net/sched/act_skbedit.ko` | `e720783c24e2c9b24d182d7f2e875f0dc31a07758f8297a04760275c355d5daf` | 125368 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/net/sched/act_skbedit.ko` |
| 131 | K | `ros/lib/modules/6.18.60/net/sched/cls_basic.ko` | `20778c19cf4229eaab51499ec3d635dd1b654374128c586783ccc50305d07c2d` | 107240 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/net/sched/cls_basic.ko` |
| 132 | K | `ros/lib/modules/6.18.60/net/sched/cls_flow.ko` | `baa57e1f5869f582f5d0fdd1293cde78a71679b5e862b6f0011342b56c63d13a` | 136064 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/net/sched/cls_flow.ko` |
| 133 | W | `ros/lib/modules/6.18.60/net/sched/cls_fw.ko` | `1e752ba2859abda7bc7a610b429ca1a0184b353ed64ee94be9629a4fa62e52fd` | 117600 | `/home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod/cls_fw/cls_fw.ko` |
| 134 | K | `ros/lib/modules/6.18.60/net/sched/cls_matchall.ko` | `1c536f94c8570f7abbdf99d7c9f657a7753a8750681c5f900538deca96fccf92` | 101768 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/net/sched/cls_matchall.ko` |
| 135 | K | `ros/lib/modules/6.18.60/net/sched/cls_route.ko` | `428b0aceb396bb05ecd0d75c5665bf67aac654f565a5ce57c0c66a22ac7c7c66` | 135016 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/net/sched/cls_route.ko` |
| 136 | K | `ros/lib/modules/6.18.60/net/sched/cls_u32.ko` | `1428a6319da85a4a827de7fad9246157f8f6980aab8825645417b7da9efe229e` | 187576 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/net/sched/cls_u32.ko` |
| 137 | K | `ros/lib/modules/6.18.60/net/sched/em_u32.ko` | `86dc3af5fbe06fe88bb36cf9de761fefbfa075a7119b68849e9d3ad96e574a39` | 40160 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/net/sched/em_u32.ko` |
| 138 | K | `ros/lib/modules/6.18.60/net/sched/sch_cake.ko` | `b75b30e8c1c7cdb83eea9163ffaa71eb78c75a6b439be636c889a89663462c56` | 305200 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/net/sched/sch_cake.ko` |
| 139 | K | `ros/lib/modules/6.18.60/net/sched/sch_hfsc.ko` | `ea93ec49512eacc0d28cf564a972f10fb5fc9d318f379587789c91c5dd25190f` | 177080 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/net/sched/sch_hfsc.ko` |
| 140 | K | `ros/lib/modules/6.18.60/net/sched/sch_htb.ko` | `57769fdd0901129051fec38caf5f15afcf4f07398e680d6ee81a2278564f4a1a` | 242712 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/net/sched/sch_htb.ko` |
| 141 | K | `ros/lib/modules/6.18.60/net/sched/sch_ingress.ko` | `21a94eba497556bac657cdecfa3eb30d96e6ebe8f3a86d0ca123c9dfe403c14c` | 94448 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/net/sched/sch_ingress.ko` |
| 142 | K | `ros/lib/modules/6.18.60/net/sched/sch_tbf.ko` | `1c5cebdb44852d41143ba03fc9cba2c84d705500960ad2edcc4575e95344ab80` | 129864 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/net/sched/sch_tbf.ko` |
| 143 | W | `ros/packet_hook.ko` | `85c8a815610c847da875242d92a57591f5d8fa63f97e5cd59b75d9ef01b5e804` | 1293808 | `/home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod/packet_hook/packet_hook.ko` |
| 144 | W | `ros/phy_helper.ko` | `7b366130fba6bbc2eab141bce8242bee58f994619d298c753dd7aa47f9e4f524` | 744336 | `/home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod/phy_helper/phy_helper.ko` |
| 145 | PI | `ros/portinfo.ko` | `260c0d312754cba8d35185b2711205528b767ee4d57cfd1bc64709ab485f3bbd` | 101808 | `/home/free/xg-ros/build/wp12f2/group3/portinfo-build/portinfo-board/portinfo_eth5.ko` |
| 146 | K | `ros/sit.ko` | `b8b1e0757c5f9387c6b8e3054f94b555d0dbdc79233c57f15cf7f7b6eae9eee9` | 266624 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/net/ipv6/sit.ko` |
| 147 | W | `ros/switch.ko` | `1803b466370e3d70134b4cf26cbedaf5c95a6a6b1bf9483063de8c1c8b028071` | 549176 | `/home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod/switch/switch.ko` |
| 148 | W | `ros/xt_misc.ko` | `1b8bcb5cfd5fae24eeef977f0308fb91e18e725824ec3774eddf30c40984064d` | 147064 | `/home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod/xt_misc/xt_misc.ko` |
| 149 | K | `roscompat.ko` | `76849ce92f698c9e8df446aea712d667b57c9f1e3cf2ae3cdd53f6ce40ec38ab` | 375016 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/drivers/misc/roscompat/roscompat.ko` |
| 150 | K | `ros/sch_htb.ko` | `57769fdd0901129051fec38caf5f15afcf4f07398e680d6ee81a2278564f4a1a` | 242712 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/net/sched/sch_htb.ko` |
| 151 | K | `lib/modules/6.18.60/kernel/net/sched/sch_htb.ko` | `57769fdd0901129051fec38caf5f15afcf4f07398e680d6ee81a2278564f4a1a` | 242712 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/net/sched/sch_htb.ko` |
| 152 | K | `lib/modules/6.18.60/net/sched/sch_htb.ko` | `57769fdd0901129051fec38caf5f15afcf4f07398e680d6ee81a2278564f4a1a` | 242712 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/net/sched/sch_htb.ko` |
| 153 | SR | `ros/sch_rate.ko` | `b23177ef2df752018a9b891ca627a204a0cd4e6cdfa79a2fa7a11d1b2646ceac` | 60424 | `/home/free/xg-ros/build/wp12f2/group3/sch_rate/sch_rate.ko` |
| 154 | SR | `ros/lib/modules/6.18.60/net/sched/sch_rate.ko` | `b23177ef2df752018a9b891ca627a204a0cd4e6cdfa79a2fa7a11d1b2646ceac` | 60424 | `/home/free/xg-ros/build/wp12f2/group3/sch_rate/sch_rate.ko` |
| 155 | SR | `ros/lib/modules/6.18.60/kernel/net/sched/sch_rate.ko` | `b23177ef2df752018a9b891ca627a204a0cd4e6cdfa79a2fa7a11d1b2646ceac` | 60424 | `/home/free/xg-ros/build/wp12f2/group3/sch_rate/sch_rate.ko` |
| 156 | SR | `lib/modules/6.18.60/net/sched/sch_rate.ko` | `b23177ef2df752018a9b891ca627a204a0cd4e6cdfa79a2fa7a11d1b2646ceac` | 60424 | `/home/free/xg-ros/build/wp12f2/group3/sch_rate/sch_rate.ko` |
| 157 | SR | `lib/modules/6.18.60/kernel/net/sched/sch_rate.ko` | `b23177ef2df752018a9b891ca627a204a0cd4e6cdfa79a2fa7a11d1b2646ceac` | 60424 | `/home/free/xg-ros/build/wp12f2/group3/sch_rate/sch_rate.ko` |
| 158 | K | `ros/lib/modules/6.18.60/kernel/net/sched/sch_htb.ko` | `57769fdd0901129051fec38caf5f15afcf4f07398e680d6ee81a2278564f4a1a` | 242712 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/net/sched/sch_htb.ko` |
| 159 | W | `ros/lib/modules/6.18.60/drivers/net/imq.ko` | `909cec3b8a5ac47cc35910915a4b99a5e36428baf18c082634212b02dd0d4a0f` | 104208 | `/home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod/imq/imq.ko` |
| 160 | W | `ros/lib/modules/6.18.60/kernel/drivers/net/imq.ko` | `909cec3b8a5ac47cc35910915a4b99a5e36428baf18c082634212b02dd0d4a0f` | 104208 | `/home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod/imq/imq.ko` |
| 161 | W | `ros/imq.ko` | `909cec3b8a5ac47cc35910915a4b99a5e36428baf18c082634212b02dd0d4a0f` | 104208 | `/home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod/imq/imq.ko` |
| 162 | W | `ros/cls_linear.ko` | `e56ba72facc8c026c4adafe8e0e78056b00516b59f0a1697795b5b73e489d3aa` | 132592 | `/home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod/cls_linear/cls_linear.ko` |
| 163 | W | `ros/lib/modules/6.18.60/net/sched/cls_linear.ko` | `e56ba72facc8c026c4adafe8e0e78056b00516b59f0a1697795b5b73e489d3aa` | 132592 | `/home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod/cls_linear/cls_linear.ko` |
| 164 | W | `ros/lib/modules/6.18.60/kernel/net/sched/cls_linear.ko` | `e56ba72facc8c026c4adafe8e0e78056b00516b59f0a1697795b5b73e489d3aa` | 132592 | `/home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod/cls_linear/cls_linear.ko` |
| 165 | K | `ros/lib/modules/6.18.60/kernel/lib/crypto/libchacha20poly1305.ko` | `c7427d82cd2d3a4ec3e1a95dcd61483f43b2e85f80231a091c8b954bba1b6b46` | 84624 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/lib/crypto/libchacha20poly1305.ko` |
| 166 | K | `ros/lib/modules/6.18.60/kernel/lib/crypto/libcurve25519.ko` | `957db39b227511b62aa80c25f063a57beddb85296b1aa8a1b9cc4eb9031e475f` | 274728 | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/lib/crypto/libcurve25519.ko` |

组注：K = `$K` 内核树；W = `$W` 17 模块；PON = group3 PON/trex 件；SR = group3 `sch_rate`；PI = group3 `portinfo_eth5`。


## 9. Boot #10 上板预检

> 本波未上板；以下为下一波（有板权限）的执行单。R-06/S-4：单飞锁、行为级身份验证、断电 ≥30 s、RAM-only `write-sect=0`、不在管理口 lan4 做破坏性测试、逐次台账与串口证据；boot 次数不设上限。

### 9.0 启动判据

- 串口 banner 精确串：`Linux version 6.18.60 (free@ubuntu) (aarch64-openwrt-linux-musl-gcc (OpenWrt GCC 14.4.0 toolchain-0336f60730) 14.4.0, GNU ld (GNU Binutils) 2.46.1) #139 SMP Tue Dec  1 20:29:05 CST 2026`
- `uname -a` 显示 `6.18.60 #139 SMP`；18/18 目标模块 Live（`/proc/modules`）；`imq: 24 devices imq0..imq23, hooks=on, self-retained`；WireGuard 1.0.0 + 5 模块 auto-Live；`tc -V` = `tc utility, iproute2-7.3.0, libbpf 1.8.0`。
- 板侧 `sha256sum /ros/lib/modules/6.18.60/kernel/drivers/net/ppp/pppoe.ko` 必须等于 `8fc1794d11d2923e89cd1ef7c2f477eec1fec0c84ed6743a625ba99601a1a01b`（image 内 payload 与构建件一致）。

### 9.1 (a) WG 路由闭环复验 G2（`$S/wg/wp12e_wg_route_rea.md` §7）

| 门 | 步骤 | 通过判据 |
|---|---|---|
| G1 | boot/18 模块/banner/mgmt 3/3 | 与 #138 基线一致，0 oops |
| G2 | 上传/运行 iproute2 7.3.0 `ip monitor route nexthop`（或启用 `/var/pckg/route-netlink-dump`），复现“建 wg + peer + 地址” | `RTM_NEWNEXTHOP`（`nh_flags=0x40` 被接受，attr 12 非嵌套 4B 被接受 ret=0）与 `RTM_NEWROUTE`（`RTA_NH_ID` 指向真实 nexthop，非 blackhole 组）；保存原始 pcap/日志 |
| G3 | `ip nexthop show` / `ip -d route show table all` | 10.220 前缀解析到 `dev wgN` 的真实 nexthop；无 blackhole / 单成员 blackhole 组 |
| G4 | `ip route get 10.220.0.2` | 正常返回 `dev wgN`（非 EINVAL） |
| G5 | 容器 → 板 `ping 10.220.0.1 count=3` | 3/3，0% loss |
| G6 | ROS `/ping 10.220.0.2 count=3` | STATUS 0，3/3，0% loss |
| G7 | `/ip route print detail` | wg 前缀真实路由存在且 active，与内核一致 |
| G8 | 删 peer → 删 wg 接口 → 清地址 | 路由/nexthop 全消失、无残留；`/export` diff 0；`write-sect=0`；0 oops |
| G9 | ether3 peer 转发、管理面 ping、容器清理 | 与 #138 逐项一致 |

本波新增点：F2 已在 #139 vmlinux 内（B3）；G2 抓包应能直接看到设备型 nexthop 的 attr 12 被接受。任一门失败：保留现场（pcap/串口/`ip nexthop show`/dmesg），先证据后补丁，不得改用户态或加 bootarg 绕过。

### 9.2 (b) PPPoE T1–T4 + P0-3 诊断包（必须先布探针，后 `enable`）

**探针布设（compat shell，Linux 侧；在 `/interface pppoe-client enable` 之前）**：

```sh
# 1) 预加载 PPP 模块（RAM-only）
modprobe ppp_generic; modprobe pppox; modprobe pppoe
# 若无 modprobe，按依赖顺序 insmod /ros/lib/modules/6.18.60/.../ppp_generic.ko 等

# 2) tracefs
mount -t tracefs nodev /sys/kernel/tracing 2>/dev/null || true
cd /sys/kernel/tracing || exit 1
echo 0 > tracing_on; : > trace; : > kprobe_events
echo 'p:ppp_ioctl ppp_ioctl cmd=%x1 arg=%x2 file=%x0' >> kprobe_events
echo 'r:ppp_ioctl_ret ppp_ioctl ret=$retval' >> kprobe_events
echo 'p:pppoe_ev pppoe_device_event event=%x1 info=%x2' >> kprobe_events
echo 'p:pppoe_con pppoe_connect' >> kprobe_events
echo 'r:pppoe_con_ret pppoe_connect ret=$retval' >> kprobe_events
echo 'p:pppoe_rel pppoe_release' >> kprobe_events
echo 'p:pppoe_flush pppoe_flush_dev dev=%x0' >> kprobe_events
echo 'p:ppp_con ppp_connect_channel unit=%x1' >> kprobe_events
echo 'r:ppp_con_ret ppp_connect_channel ret=$retval' >> kprobe_events
echo 'p:ppp_disc ppp_disconnect_channel' >> kprobe_events
echo 'p:ppp_unreg ppp_unregister_channel chan=%x0' >> kprobe_events
echo 'p:ppp_in ppp_input chan=%x0 skb=%x1' >> kprobe_events
echo 'p:pppoe_xmit __pppoe_xmit sk=%x0' >> kprobe_events
echo 'r:pppoe_xmit_ret __pppoe_xmit ret=$retval' >> kprobe_events
echo 1 > events/kprobes/enable; echo 1 > tracing_on

# 3) 后台捕获（RAM）
cat trace_pipe > /tmp/wp12g_trace.log &
dmesg -w > /tmp/wp12g_dmesg.log &

# 4) 基线快照
cat /proc/net/pppoe > /tmp/wp12g_pre_pppoe.txt 2>&1
cat /sys/class/net/ether3/{mtu,address,flags} > /tmp/wp12g_pre_eth3.txt 2>&1
```

**触发（RouterOS CLI，短命令、避免 PTY 折行；凭据只经环境变量，不落盘）**：

```text
/interface pppoe-client add name=ppp-lab interface=ether3 service-name=xg-lab ac-name=XG-LAB-AC profile=default add-default-route=no use-peer-dns=no keepalive-timeout=30 disabled=yes
/interface pppoe-client set [find name=ppp-lab] user=$PPP_USER
/interface pppoe-client set [find name=ppp-lab] password=$PPP_PASS
/interface pppoe-client enable [find name=ppp-lab]
```

**楔死瞬间（不要用 RouterOS ppp CLI，会阻塞；从 compat shell 立即快照）**：

```sh
ps w | grep -E 'ppp|nova' > /tmp/wp12g_post_ps.txt
for p in $(pidof ppp); do
  cat /proc/$p/stat /proc/$p/status /proc/$p/wchan /proc/$p/syscall >> /tmp/wp12g_post_proc.txt 2>&1
  cat /proc/$p/stack >> /tmp/wp12g_post_stack.txt 2>&1
done
cat /proc/net/pppoe >> /tmp/wp12g_post_pppoe.txt 2>&1
cat /sys/class/net/ppp0/{mtu,flags,operstate,address} >> /tmp/wp12g_post_ppp0.txt 2>&1
cat /sys/class/net/ether3/{mtu,address,flags} >> /tmp/wp12g_post_eth3.txt 2>&1
cp /sys/kernel/tracing/trace /tmp/wp12g_trace_snapshot.log
tail -200 /tmp/wp12g_trace.log > /tmp/wp12g_trace_tail.log
dmesg | tail -200 > /tmp/wp12g_dmesg_tail.log
```

**T1–T4（`$S/ppp/wp12e_pppoe_rea.md` §7.1）**：
- T0：`/interface pppoe-client/scan interface=ether3 service-name=xg-lab` → 列出 AC `XG-LAB-AC`（仅证明发现链路，不算会话 PASS）。
- T1：按上述 add/set/enable 后 10–30 s，采集 `/interface pppoe-client print detail`、`/ppp active print detail`、`/ip address print detail`、`/log print where topics~"ppp"`；期望会话出现（name/service/caller-id=`02:DE:AD:BE:EF:07`/address=10.70.0.100/session-id/uptime 增长），`10.70.0.100/32` 动态地址，peer 日志 PAP 成功与地址分配。
- T2：板 `/ping 10.70.0.1 count=5`、`/interface print stats where name=ppp-lab`；peer `ping -c 5 10.70.0.100`、`ifconfig ppp0`；判据双向 5/5、0% loss、双方字节计数有真实增量。
- T3（负向）：错误口令重建 `ppp-lab-bad` → 无会话、无地址、peer 日志 `PAP authentication failed`。
- T4（清理）：remove 两个 client；`/ppp active print` 空；`/export terse` 相对本 boot 基线 0 增 0 删；`write-sect-since-reboot=0`；0 新 Oops。

### 9.3 (c) Peer 侧 `debug` 准备（最终判别器）

- peer 的选项文件为 `/tmp/wp12e/pppoe-server-options`（tmpfs）。**先记录旧哈希**，再追加一行 `debug`：
```text
require-pap
lcp-echo-interval 10
lcp-echo-failure 3
debug
```
- 记录新 options 的 `sha256sum`（期望旧值 `744b72172c9fec7afdffd6fe212e9db6ddeeb3fe00d465acf3acef4b3ed75877` 变化）；
- 重启服务器（文档化流程）：`kill $(cat /tmp/wp12e/pppoe-server.pid)` → 确认进程退出 → 原命令重启：
```text
/usr/sbin/pppoe-server -I eth4 -C XG-LAB-AC -S xg-lab -L 10.70.0.1 -R 10.70.0.100 -N 4 \
    -O /tmp/wp12e/pppoe-server-options -X /tmp/wp12e/pppoe-server.pid
```
- 记录**新 PID**与 options 哈希；`logread -f > /tmp/wp12g_peer.log &` 抓会话窗口。判据：日志出现 `sent [LCP ConfReq ...]` / `rcvd [LCP ConfAck ...]`（以及 PAP/IPCP 行）。
- 凭据只在 peer env 文件 `/home/free/real/wp12e/ppp_test_secret.env`（600）；不写入文档/仓库。

### 9.4 (d) 验收判据与归因目标

**PASS 判据（全部满足）**：peer `debug` 日志出现 LCP ConfReq/ConfAck；PAP+IPCP 完成；`/ppp active` 会话 + `10.70.0.100`；双向 ping 5/5；daemon 不 R 态自旋；ppp provider CLI 正常响应；`write-sect 0/0`；export diff 0；无新 Oops/BUG/panic。

**若楔死仍存在，trace 必须回答“哪条 kill 路径触发”**：
- **H-notifier（P0-1 目标）**：ether3 上出现 `pppoe_ev(event=7)` 且紧随 `pppoe_flush`/`ppp_unreg`。P0-1 后正常情况下**不应再出现 event 7 进入 flush**；若出现，说明 P0-1 未生效或另有来源，保留现场。
- **H-npmode（P0-2，延后）**：`ppp_ioctl(0x4008744b)`（SNPMODE）返回 `-EINVAL` 且 protocol=0x0031 → NP_BRIDGE/懒注册契约，属 P0-2。
- **SC_CHANGE_MSS / 懒 netdev 契约**：`ppp_ioctl` 首个非 0 返回 cmd + `ppp_connect_channel` 返回码；若 attach 前失败或 `register_netdev` 状态不符，归因 P0-2。
- **用户态 close 路径**：`ppp_unreg` 由 `pppoe_release`（daemon close）触发 → 触发在用户态 setup 决策，按 `ppp_ioctl` 首个非 0 cmd 继续定位。
- 可能的归因结论：CHANGEMTU flush（P0-1 修复）vs NP_BRIDGE/SC_CHANGE_MSS/lazy-netdev（P0-2 待做）。

### 9.5 (e) 楔死恢复（R-06）

- 立即停止 CLI 操作；compat shell 完成快照（§9.2）；单飞锁保持。
- 断电 **≥30 s** 后重新上电到同一镜像（或回滚镜像）；`BOARD_BOOT_LEDGER.md` 记录：第几次、目的、结果、串口日志路径、`write-sect`、export diff。
- 复电后确认 `write-sect-since-reboot=0`、`write-sect-total=0`、0 Oops/BUG/panic；`/export terse` 与基线 0 增 0 删。

### 9.6 (f) 诊断保留

- `dmesg | grep 'wg_ros:'`、`SW_VLAN_*`、`TODO: implement …` 均**保留**，本波未移除任何诊断打印。


## 10. 回滚

- **P0-1**：`cd $K && patch -p1 -R < $S/kernel/wp12g_p01_pppoe_notifier.patch`，`pppoe.c` 回到 `d6318ee1…`；重建内核即可。
- **镜像**：直接启动未改动的 `/srv/tftp/xg-md/xg-md-fwdfast-p0-wp12f.itb`（`61939a7e…`）回到 #138/wp12f。
- **tftp**：本波唯一新增 `xg-md-fwdfast-p0-wp12g.itb`，可按需删除；其余受保护文件均未触碰。
- **initrd/ITS**：`initrd-fp-p0-wp12f.cpio`（`c7a0a42b…`）与 wp12f ITS（`a98ed316…`）原样保留；wp12g ITS/initrd 为新增文件。


## 11. 自校验

- `SHA256SUMS.wp12g_build` 覆盖本笔记、P0-1 patch、全部证据件与关键产物；在 `$S/kernel` 下 `sha256sum -c SHA256SUMS.wp12g_build` 全 OK（见生成时自检输出）。
- 本笔记内所有哈希均由生成脚本在交付时**重新计算**并与预期值断言，非手工抄录。


## 12. Windows 镜像（R-08）

- 服务器 `$W` 与 Windows `E:\project\ipq_router\XG-040G-MD\fwdfast\fwdfast_kmod` 规范化 manifest 均为 **197 文件**，SHA-256 均为 `09b86a3f80d9c59ce8d25b8d0b0267f9a70128dff218a43af87e39e6ae9770f6`，diff 为空。
- 本波 `$W` **源代码零改动**（只重建了模块），Windows 镜像无需同步；构建产物按配方排除。
- 存档：`$S/evidence/wp12g_source_manifest_server.txt` / `wp12g_source_manifest_windows.txt`。

