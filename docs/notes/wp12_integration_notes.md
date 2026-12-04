# WP12 集成轮 — C3 上树 / 全量重建 / WP12a 冒烟镜像组装（构建级）

- 日期：2026-11-30
- 状态：**构建级完成，未上板**。未对 192.168.50.136 做任何访问；未 git commit/push。
- 基线：内核 `#134`（`/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev`）；WP11d initrd/FIT；15 冻结模块与 cls_linear/imq 源码。
- 本文件是 WP12 集成轮的权威记录；逐模块哈希明细见 §4 全表与 `SHA256SUMS.wp12`。

## 0. 结论速览

| 项 | 结果 |
|---|---|
| C3 上树 | 完成；`patch -p1` dry-run rc=0、实打 rc=0；`cls_fw/cls_fw.c` 708 行 / `2571efbb6c4a4d3b00640b37f56e053973d3378a6beb69a8da2b6e9d851b17cc` |
| 构建脚本接线 | 完成；新增 cls_linear/imq，switch 补 phy_helper symvers 并前置，imq 用两个分类器 symvers |
| 全量构建 | 17/17 模块 rc=0（15 冻结 + cls_linear + imq），对 #134 头构建 |
| verify.sh | `overall: PASS`（`/tmp/wp12_verify_final.txt`） |
| 导出符号 | `fw_lockless_classify` / `linear_lockless_classify` 均在 `__ksymtab`（非 GPL），namespace 空，`Module.symvers` 有对应行 |
| initrd 重编 | 163 个 6.18.60 模块全部替换为 #134 构建；新增 3 个 cls_linear 副本；295 个官方 5.6.3 模块零改动 |
| HZ 结论 | 官方 7.26 Image 实测 `jiffies_to_msecs=×10` ⇒ **HZ=100**；cls_linear 字面 100/1000 tick 即官方 1 s/10 s，不改 |
| P-13 | 主路径对 WP12 的 mark/接口类 queue tree 足够；IPv4 地址约束/NAT/桥/IPsec 特例仍待板上验证（§6） |
| WP12a FIT | `/srv/tftp/xg-md/xg-md-fwdfast-p0-wp12a.itb`，123,101,547 B，`4900d662d2589107766493db1dadaf5b24940355e8dedaedafaa527d513d94a9` |
| bootargs | 新文件 `wp12a_bootargs_dbg.txt`；仅在 cls_fw 前插入 cls_linear；原件未动 |
| SHA256SUMS | `staging/wp12/SHA256SUMS.wp12` 141 项，`sha256sum -c` 全 OK |
| Windows 镜像 | 209 个源文件逐文件一致（C-locale），无 `.ko/.o/.cmd/.mod` 残留 |
| 板上 | 未执行（按指令） |

## 1. 任务 1：C3 上树

- patch：`/home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod/realdevice_merge/staging/wp12/cls_fw/cls_fw_c3.patch`，SHA-256 `4fc8ae625e1f57ecea4bf3229ede368620ba32d04d65f70264ae7ee96d1a7ab5`。
- 源文件：打前 `8218f279577da9fe657238d3ac8b81ba40f21f81f9bea24b534e8fd88190f0a9`（579 行）
  → 打后 `2571efbb6c4a4d3b00640b37f56e053973d3378a6beb69a8da2b6e9d851b17cc`（708 行），与 C3 notes §0 预期一致。
- 应用：`cd $W && patch -p1 --dry-run < ...` rc=0（checking file cls_fw/cls_fw.c）；实打 rc=0；无 `.rej/.orig`。
- 豁免条目：`cls_fw/wp12_clsfw_notes.md` §3 的四处厂商对齐（① 导出/规范原型、② res.qdisc、③ filter 布局、④ imq 全局头）
  仍逐条有效；patch 自带 REA 证据（CF726:0x100398/0x1004f0/0x10066c/0x100730/0x1008a0 与 KO726 ksymtab）。
- 内核 agent 发现 #3 复核：C3 后 `cls_fw.c` 自带 canonical extern
  `extern dev_lockless_classify_t dev_lockless_classify;`，而 `linux/ros_fastpath.h` 有意不声明该对象、只保留 typedef；
  `net/core/dev.c` 的 C2 本地 extern 继续保留即可。**内核树无需任何追加修改**（最小动作），cls_fw 编译 + modpost + imq 链接全绿，
  16 B `ll_classify_result` 布局契约不变。

## 2. 任务 2：构建脚本接线

- 原始脚本备份：`/tmp/wp12/scripts_orig/`，sha256 `6ee276b6…`（build_all.sh）、`e64007a7…`（verify.sh）。
- 新脚本：`/home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod/build_all.sh`，SHA-256 `9e2792e2ad6c493690691d40a2be291b999265d80c9b36b67cf0c92f73697247`；`/home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod/verify.sh`，SHA-256 `b1465dd18f7671c61ecf216ce6597724820294b35c6b7766f787315e7dedb2ab`。
- 改动：
  1. 模块清单 15 → 17：新增 `cls_linear`、`imq`；
  2. 构建顺序 `… cls_linear → cls_fw → … → imq`（imq 依赖两个分类器导出）；
  3. switch 分支补 `KBUILD_EXTRA_SYMBOLS=$W/phy_helper/Module.symvers`，并把 `phy_helper` 排到 `switch` 之前（INTEGRATION_TODO 15/60–61）；
  4. imq 分支传 `$W/cls_fw/Module.symvers $W/cls_linear/Module.symvers`；alder_eth/en7581_fp 分支维持 switch+phy_helper+packet_hook。
- diff 证据：`staging/wp12/evidence/build_all.sh.diff`、`verify.sh.diff`；脚本副本 `evidence/*.wp12`。
- 注意：脚本默认 `KDIR` 仍是 `linux-6.18.60`（plain）；本波按环境变量 `KDIR=$K` 运行，未改默认值。

## 3. 任务 3：全量重建 + verify

执行：`KDIR=/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev WORK=/home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod TOOLCHAIN=/home/free/xg-040g-md/src/ponwrt/staging_dir/toolchain-aarch64_cortex-a53_gcc-14.4.0_musl /home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod/build_all.sh` → **17/17 rc=0**；
`verify.sh /tmp/wp12_verify_final.txt` → **overall: PASS**，rc=0。17 个构建日志 error/warning 均为 0。

| 模块 | 大小 (B) | SHA-256 |
|---|---:|---|
| packet_hook | 1311000 | `edc61bbab8e466aac326da3ba2e944073bc3d7d3e857b244971ba89d3be09099` |
| mpls_fp | 78256 | `6959693919b7dd950b2142c6edee596a5e91ab1aa58f2f831d4dca192755a858` |
| cls_linear | 132080 | `3e9a0b869f4c2cb08dc2bb604d442a5808360a0cbdf894dc9be938a87517c68b` |
| cls_fw | 117584 | `c911e262b7d6b9ec451b9c2bc9e0c9b0c5dc61b803dcb4462da210da9cb32cac` |
| pppoefp | 71776 | `b1b99cc736133707340937413c69e54d0729bdd3f779788804f255dd45e9f1b0` |
| xt_misc | 104832 | `c67aa37d20222eed8e7ba0f8e0ad0d1e06efd79ef8709b4cc9f9bff19c0464f6` |
| l2tp | 377008 | `7df17ea3753c1a9e781f67ec9a793fcf61a4aa056ed40289b3e8222392d47ccf` |
| vxlan2 | 626136 | `d2ff893fbd36e954702ac29fab28935519057c3c67003d46d446c4f106a77d93` |
| unicl | 553088 | `62aa35de218cc08a9b34577bd0326fcf759b9efc790b97ee2a1ccc24ca4ce47c` |
| phy_helper | 743824 | `c4aa9dd7c9151ac6b05e94cdb2c48a968163c1a35e808d9d6c8ffa229ba50115` |
| switch | 557792 | `92681cf805fd20a0f7e494df6da6941b7a138dbd3c3e6fb728680cb48109bd9d` |
| traffic_gen | 225232 | `275df9a20d894360daae0739d898c10968e9551e75e0c9a5db16cfd118a5c6e5` |
| dot1x | 94840 | `64b8627c9742bf942091c289f454bfcc390e6a737bfc4cfa193dfd7bb400fd3a` |
| romon | 73344 | `5944e4b8d343c0feb4c213da76231fa20819d729c068afaa6ccfb98603adba54` |
| alder_eth | 1388848 | `eb368e09a2957a4a1c3212044b68420fc5ba4bfa982689b3d6136a36c88ef76d` |
| en7581_fp | 1179840 | `10bdb7e46c691b5d5534a8438978166eeca0bbbefe4093742f3c460a99ba4b14` |
| imq | 103696 | `3022f0320856f2798937d21d7c9d48f4660f6fb94899c00f76b9111158732d87` |

| 额外部署模块 | 大小 (B) | SHA-256 |
|---|---:|---|
| sch_rate (WP11 源, #134 重编) | 59864 | `c8914178c2617e08f6ac3cc525d4df464b187e84c10cbf39c609ef09327db698` |
| portinfo_eth5 (pon/compat 源, #134 重编) | 101248 | `ab272b88de3cedd361e147b7cf2e80b94c66ee0ba6752b79cdf2d03e2e9bcdeb` |

- 与内核 agent 记录对比：15 个冻结模块哈希逐项一致（例如 packet_hook `edc61bba…`、switch `92681cf8…`、
  en7581_fp `10bdb7e4…`），说明同一树/工具链结果确定。`cls_fw` 因 C3 源改动为 `c911e262…`（agent 预 C3 记录为 `c749c5b7…`），符合预期。
- **导出检查（readelf，toolchain readelf）**：
  - `cls_fw.ko`：`GLOBAL FUNC fw_lockless_classify`；`__ksymtab` 0xc，`.rela__ksymtab` 3×`R_AARCH64_PREL32`（函数/名字/空 namespace）；
    `__ksymtab_strings` 含 `fw_lockless_classify\0\0`；无 `__ksymtab_gpl` 分区；`Module.symvers` 行 `0x00000000 fw_lockless_classify cls_fw EXPORT_SYMBOL`。
  - `cls_linear.ko`：同上，符号 `linear_lockless_classify`，`__ksymtab` 0xc，`Module.symvers` 为 `EXPORT_SYMBOL`。
  - `imq.ko`：`depends: cls_linear,cls_fw`；UND 中两个分类器符号可由加载顺序解析。
- **static_assert**：`cls_linear.c` 的 0x50/0x28/0x40/0xb0(+key/classid/qdisc 偏移)/0x90 与 `cls_fw.c` 的 fw_head.ht=0x10、
  fw_filter.id/classid/qdisc=0x10/0x18/0x20 全部编译通过。K6 `.config` 中 `CONFIG_LOCKDEP/DEBUG_SPINLOCK` 未置（仅 `LOCKDEP_SUPPORT=y`），
  且 `CONFIG_HZ=100`。
- stock in-tree `cls_fw.ko` 仍未编译（`CONFIG_NET_CLS_FW` 未开）；部署使用 out-of-tree `cls_fw.ko`。

### 3.1 cls_linear 的 6.18 定时器 API 适配（本轮源码修正，非冻结模块）

首次构建报 `del_timer_sync`/`from_timer` 隐式声明：本 6.18.60 树已删除旧名，只保留 `timer_delete_sync()` / `timer_container_of()`。
最小修正 2 处（+文件头版本注释 #133→#134）：

```c
- del_timer_sync(&st->timer);         + timer_delete_sync(&st->timer);
- from_timer(st, timer, timer)         + timer_container_of(st, timer, timer)
```

- 修正后 `cls_linear.c` SHA-256 `6f0a6c552bf309cfaf2120009520bd5c8a33e4c8c4e421ae162a86a16c725807`；diff：`staging/wp12/evidence/cls_linear_timerfix.diff`。
- 语义不变（RCU 清理仍先停 timer）；不影响字段布局/分类结果。

## 4. 任务 4：initrd 部署集全量对 #134 重编

### 4.1 方法与审计

采用字节保真的 cpio 编辑器（`staging/wp12/evidence/wp12_patch_initrd.py`）：
解析 WP11d newc cpio，仅替换 `.ko` 条目数据，其余条目（header/数据/顺序）逐字节保留，再补 3 个 cls_linear 条目。

- 输入：`/home/free/xg-ros/build/initrd-fp-p0-wp11d.cpio`，`05d54b423966a54d8c3a676738b7d931a6b8122bda6609a50448c1bfbcf57905`（104,259,280 B）
- 输出：`/home/free/xg-ros/build/initrd-fp-p0-wp12a.cpio`，`b0825acb87a3a071ed180bfdcd14fc928baa66e7843a27a37100e2b616d3868d`（106299208 B）
- 条目：1544 → 1547；`ko_entries=458`，`skipped_5.6.3=295`，`replaced_6.18.60=163`，`added=3`。
- 分类：`ros/lib/modules/6.18.60/kernel/*` 33；`ros/lib/modules/6.18.60/*`（其余）87；`lib/modules/6.18.60/*` 8；
  PON bundle 16；top-level `/ros/*.ko` 18；`roscompat.ko` 1。
- 独立校验（`verify_initrd_diff.py`）：`problems: []`；
  - 仅新增 3 个名字（cls_linear 三副本），无条目丢失；
  - metadata diff = 0；非 `.ko` 数据 diff = 0；
  - 295 个官方 5.6.3 模块数据全未变；
  - 163 个替换条目逐项等于其 #134 源文件，且 old hash 与 manifest 记录一致。
- 模块身份审计（`evidence/audit_module_names.py`）：对每个替换条目比较新旧 `modinfo -F name`，**163/163 名称不变**。
  - 初版曾把 `ros/bndl/pon/.../drivers/trex/trex.ko`（实为 `trex_compat.ko` 的别名副本）误映射到真正的 `trex.ko`；
    审计发现后已把该路径加入 TREX_COMPAT 别名表，重生成 initrd、重打 FIT；本节所有哈希为修正后最终值。
- 15 个 stock 模块的 #134 构建与旧 WP11d 副本**字节相同**（其代码不触及本次布局变化，确定性构建）：
  - `ros/lib/modules/6.18.60/kernel/drivers/net/slip/slhc.ko`
  - `ros/lib/modules/6.18.60/net/ipv4/netfilter/nf_reject_ipv4.ko`
  - `ros/lib/modules/6.18.60/net/ipv4/netfilter/nft_reject_ipv4.ko`
  - `ros/lib/modules/6.18.60/net/ipv6/netfilter/nf_reject_ipv6.ko`
  - `ros/lib/modules/6.18.60/net/ipv6/netfilter/nft_reject_ipv6.ko`
  - `ros/lib/modules/6.18.60/net/netfilter/nft_fib.ko`
  - `ros/lib/modules/6.18.60/net/netfilter/nft_fib_inet.ko`
  - `ros/lib/modules/6.18.60/net/netfilter/nft_log.ko`
  - `ros/lib/modules/6.18.60/net/netfilter/nft_masq.ko`
  - `ros/lib/modules/6.18.60/net/netfilter/nft_numgen.ko`
  - `ros/lib/modules/6.18.60/net/netfilter/nft_redir.ko`
  - `ros/lib/modules/6.18.60/net/netfilter/nft_reject.ko`
  - `ros/lib/modules/6.18.60/net/netfilter/nft_reject_inet.ko`
  - `ros/lib/modules/6.18.60/net/netfilter/nft_socket.ko`
  - `ros/lib/modules/6.18.60/net/netfilter/xt_LOG.ko`
  这些条目仍是用 #134 树产物替换后的结果，manifest 的 source 均指向 `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev` 的 #134 输出。

### 4.2 关键部署模块新旧哈希

| 模块 | initrd 路径 | 旧 SHA-256 | 新 SHA-256 |
|---|---|---|---|
| sch_htb | `ros/sch_htb.ko` | `b5598275276d6eef51061d660d72d806dd2decdb49b01ee928f8090a08503e9f` | `7481c3fe3b8d3c4913ac7673f596d98e8ad538da95c189a8f9b059aac843bf32` |
| sch_rate | `ros/sch_rate.ko` | `a6718f8ee0d8641d697b4b10e7ead0df97ac2c9a3fa338995f5bff06e4c386b0` | `c8914178c2617e08f6ac3cc525d4df464b187e84c10cbf39c609ef09327db698` |
| imq | `ros/imq.ko` | `638571ff269000cd8593251c12812079273bf61abd2158a54af1d72dbf2f3e10` | `3022f0320856f2798937d21d7c9d48f4660f6fb94899c00f76b9111158732d87` |
| cls_fw | `ros/cls_fw.ko` | `e17669891e25b58349572ac51fff42b32476c669edf8cf8d1bd3e86db329ff1c` | `c911e262b7d6b9ec451b9c2bc9e0c9b0c5dc61b803dcb4462da210da9cb32cac` |
| cls_linear (新增) | `ros/cls_linear.ko` | `—` | `3e9a0b869f4c2cb08dc2bb604d442a5808360a0cbdf894dc9be938a87517c68b` |
| ppp_generic | `ros/lib/modules/6.18.60/kernel/drivers/net/ppp/ppp_generic.ko` | `87575cc1bc348e4c9658963d3ef5517c4ea4930b9ac0e59902fd37e6ebdfbc7f` | `9ad8b8d446e7e4fad5675067eb4b98609504817defa37968215dc7660d07cecc` |
| macvlan | `ros/lib/modules/6.18.60/kernel/drivers/net/macvlan.ko` | `8bb7a2223779011166a3a131a650aed8e8a6e89bf24a3493f80e5a0f7b214294` | `1db0cd2d8c2786514505be9ede106ccfe469ccbcad324b6927f16ecd587f4f2b` |
| bonding | `ros/lib/modules/6.18.60/kernel/drivers/net/bonding/bonding.ko` | `b3ed42855fd71bff67fa3bdea86b0d2b49c6ed8d67e4ed0674474755ae78544a` | `7910dbd303723421b57767a6c19aaaafee8361e055815b75f21b87f00f1823ca` |
| packet_hook | `ros/packet_hook.ko` | `5f0a4793661b00c76815daefc66197fbf2e84055645bba962e925c596cf4195a` | `edc61bbab8e466aac326da3ba2e944073bc3d7d3e857b244971ba89d3be09099` |
| phy_helper | `ros/phy_helper.ko` | `6551c65fe088bb57533a4886d567edee6e9968623dc9815731be3e6f56b5c7ac` | `c4aa9dd7c9151ac6b05e94cdb2c48a968163c1a35e808d9d6c8ffa229ba50115` |
| switch | `ros/switch.ko` | `11327874df93bee7542963b6d982690d8b8d635e007cbead6ffaf8d6f133b9e1` | `92681cf805fd20a0f7e494df6da6941b7a138dbd3c3e6fb728680cb48109bd9d` |
| en7581_fp | `ros/en7581_fp.ko` | `d8721b92da258064c237deada12b091cebb13c86f89e68b5a863139fd07ee60a` | `10bdb7e46c691b5d5534a8438978166eeca0bbbefe4093742f3c460a99ba4b14` |
| xt_misc | `ros/xt_misc.ko` | `2c93920e0f70d9105710223ce7bb2f7a48cbeeb24680185df9a970d745ba26ee` | `c67aa37d20222eed8e7ba0f8e0ad0d1e06efd79ef8709b4cc9f9bff19c0464f6` |
| air_en8811h | `ros/air_en8811h.ko` | `302d0b76611c2e01d144432b2af5a90c432b89bce3b29041c4bfaa0d58b0c5c0` | `2ea74247bd9f8ca94e9858da70412ad38212b1d1fd51a7b6ad7853d7c6b5d579` |
| portinfo | `ros/portinfo.ko` | `7f2d43efa97506db8482652c90536e59a76e3d2add21cfde978a63c88234362a` | `ab272b88de3cedd361e147b7cf2e80b94c66ee0ba6752b79cdf2d03e2e9bcdeb` |
| roscompat | `roscompat.ko` | `c21fe9c296d363617bb84196f2a019b22ed18da2f2165080dca58da9a1b23c4e` | `6084135c74d14e3f3ab526272b2f6f11ac145a91b012fceef427c3cf753091d3` |
| airoha-xpon | `ros/lib/modules/6.18.60/airoha-xpon.ko` | `a6399539dc2152313f0b8d1b751af28a4e7198859a6de416dc70918f6d4fc3db` | `847138a3289db8a3512e9309390b96ce3e61207b0f313699daeec5f658d5bcf3` |
| airoha-en7572 | `ros/lib/modules/6.18.60/airoha-en7572.ko` | `898469d85a12a32d7ab80f670b4d4c1e68951da0dd90be4583e041b56062dca2` | `769a993a1dd7bd0ba904ee96edeff245c03a5a5cb120f3818c71307c0295d76f` |
| airoha-pon-frontend-core | `ros/lib/modules/6.18.60/airoha-pon-frontend-core.ko` | `8958442600c4f4d3bd2739fed6a321b26c70077911fb7ec3a8f6b72c2128b0d4` | `a01d1038dab7b4775cbbd5d9d1e62c208ec86929504a2da8af6d9f89cdbe17b7` |
| airoha-paged-bosa | `ros/lib/modules/6.18.60/airoha-paged-bosa.ko` | `7831e0e77be841b53a97b358c4cfb1adf17f46b0f508001222bbd59e794668b7` | `ddb230fbef1969659cfeffca98710ade8bbc6b75aef6488141351d31fc63e8ea` |
| trex_compat | `ros/bndl/pon/lib/modules/6.18.60/drivers/trex.ko` | `75c395f276e33692833aa7f17f4fa4cefa187439f0a749159fcbd7ecd34c8bf7` | `0c8adcdc6d11675e511f2218ffc92f81144ccda204f3121131549c242f5a265e` |
| trex | `ros/bndl/pon/lib/modules/6.18.60/drivers/trex/pon/trex.ko` | `4c9e0844eae7790da079c42e88b99c7656373aa4da563f568c1570c6b142d7fa` | `5548deb071ed9ceffb54460db7399f1160fe6c087caf5d2d3fa6d8eea9420153` |

### 4.3 全量部署模块表（163 替换 + 3 新增）

`source` 中 `$K` = `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev`，`$W` = `/home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod`，`$B` = `/home/free/xg-ros/build/wp12a`。

| # | initrd 路径 | 旧 SHA-256 | 新 SHA-256 | 来源 |
|---:|---|---|---|---|
| 1 | `lib/modules/6.18.60/airoha-en7572.ko` | `898469d85a12a32d7ab80f670b4d4c1e68951da0dd90be4583e041b56062dca2` | `769a993a1dd7bd0ba904ee96edeff245c03a5a5cb120f3818c71307c0295d76f` | `$B/pon-k6/frontends/airoha-en7572.ko` |
| 2 | `lib/modules/6.18.60/airoha-paged-bosa.ko` | `7831e0e77be841b53a97b358c4cfb1adf17f46b0f508001222bbd59e794668b7` | `ddb230fbef1969659cfeffca98710ade8bbc6b75aef6488141351d31fc63e8ea` | `$B/pon-k6/frontends/airoha-paged-bosa.ko` |
| 3 | `lib/modules/6.18.60/airoha-pon-frontend-core.ko` | `8958442600c4f4d3bd2739fed6a321b26c70077911fb7ec3a8f6b72c2128b0d4` | `a01d1038dab7b4775cbbd5d9d1e62c208ec86929504a2da8af6d9f89cdbe17b7` | `$B/pon-k6/frontends/airoha-pon-frontend-core.ko` |
| 4 | `lib/modules/6.18.60/airoha-xpon.ko` | `a6399539dc2152313f0b8d1b751af28a4e7198859a6de416dc70918f6d4fc3db` | `847138a3289db8a3512e9309390b96ce3e61207b0f313699daeec5f658d5bcf3` | `$B/pon-k6/xpon/airoha-xpon.ko` |
| 5 | `lib/modules/6.18.60/kernel/net/sched/sch_htb.ko` | `b5598275276d6eef51061d660d72d806dd2decdb49b01ee928f8090a08503e9f` | `7481c3fe3b8d3c4913ac7673f596d98e8ad538da95c189a8f9b059aac843bf32` | `$K/net/sched/sch_htb.ko` |
| 6 | `lib/modules/6.18.60/kernel/net/sched/sch_rate.ko` | `a6718f8ee0d8641d697b4b10e7ead0df97ac2c9a3fa338995f5bff06e4c386b0` | `c8914178c2617e08f6ac3cc525d4df464b187e84c10cbf39c609ef09327db698` | `$B/sch_rate/sch_rate.ko` |
| 7 | `lib/modules/6.18.60/net/sched/sch_htb.ko` | `b5598275276d6eef51061d660d72d806dd2decdb49b01ee928f8090a08503e9f` | `7481c3fe3b8d3c4913ac7673f596d98e8ad538da95c189a8f9b059aac843bf32` | `$K/net/sched/sch_htb.ko` |
| 8 | `lib/modules/6.18.60/net/sched/sch_rate.ko` | `a6718f8ee0d8641d697b4b10e7ead0df97ac2c9a3fa338995f5bff06e4c386b0` | `c8914178c2617e08f6ac3cc525d4df464b187e84c10cbf39c609ef09327db698` | `$B/sch_rate/sch_rate.ko` |
| 9 | `ros/air_en8811h.ko` | `302d0b76611c2e01d144432b2af5a90c432b89bce3b29041c4bfaa0d58b0c5c0` | `2ea74247bd9f8ca94e9858da70412ad38212b1d1fd51a7b6ad7853d7c6b5d579` | `$K/drivers/net/phy/air_en8811h.ko` |
| 10 | `ros/bndl/pon/lib/modules/6.18.60/drivers/trex.ko` | `75c395f276e33692833aa7f17f4fa4cefa187439f0a749159fcbd7ecd34c8bf7` | `0c8adcdc6d11675e511f2218ffc92f81144ccda204f3121131549c242f5a265e` | `$B/pon-k6/trex_compat/trex_compat.ko` |
| 11 | `ros/bndl/pon/lib/modules/6.18.60/drivers/trex/misc/trex_sniffer.ko` | `7dfca23f694f9101a39f2635a15ee9297592785e40b9a1d7956633e32fbdfaab` | `18f202478861bbbb68dc9b5d08402b2b636879b99fd1319f62aaed4cb5ab8f18` | `$B/pon-k6/trexmods/trex_sniffer.ko` |
| 12 | `ros/bndl/pon/lib/modules/6.18.60/drivers/trex/net/omciibc.ko` | `57c5bdc42f944d0eb8d9d80b89818e5ca79b7cfc1a5bea8dcf663ab7e51588a6` | `2d8ab9ac0c724cc8786fd7b4918c1fad70487414da0d8fcaccbc2d466ecb18e8` | `$B/pon-k6/trexmods/omciibc.ko` |
| 13 | `ros/bndl/pon/lib/modules/6.18.60/drivers/trex/net/trex_ifomci.ko` | `15a198c248faca1b82045b8e0e197b4cf2d377669d8f7b50ae942c1a53329f06` | `775abe746e6da347a703739f7cc3c705c60e0a52cdd11db94ffca136e648ba2d` | `$B/pon-k6/trexmods/trex_ifomci.ko` |
| 14 | `ros/bndl/pon/lib/modules/6.18.60/drivers/trex/net/trex_iftrap.ko` | `daa7736d62f9008015cb1abe35a6e9c7229e0ea0e22f8ba4c2e9db3d6cb1e46c` | `a04a62a5cc0768b3830e866aa56b28dff87d23435a22e8815c11bc64941077b4` | `$B/pon-k6/trexmods/trex_iftrap.ko` |
| 15 | `ros/bndl/pon/lib/modules/6.18.60/drivers/trex/pon/trex.ko` | `4c9e0844eae7790da079c42e88b99c7656373aa4da563f568c1570c6b142d7fa` | `5548deb071ed9ceffb54460db7399f1160fe6c087caf5d2d3fa6d8eea9420153` | `$B/pon-k6/trexmods/trex.ko` |
| 16 | `ros/bndl/pon/lib/modules/6.18.60/drivers/trex/pon/trex_mactab_ext.ko` | `a4ae9e8b0e10e5d10a0d554b483737948b15981daa54938747a2b6550329c54a` | `e2534db49a865bbbadd2b51141ac12d2487961f72a497295d5112c11a7b2acde` | `$B/pon-k6/trexmods/trex_mactab_ext.ko` |
| 17 | `ros/bndl/pon/lib/modules/6.18.60/drivers/trex/pon/trex_os.ko` | `795d919bd4beb9350255b93bc9520b1514e005a2517baec9a7fab043ce543bc4` | `66ea1d76a79f6847b272d0c0dc45929951fcf74ce22d4c767211a0f57addd3bf` | `$B/pon-k6/trexmods/trex_os.ko` |
| 18 | `ros/bndl/pon/lib/modules/6.18.60/drivers/trex/pon/trex_otag.ko` | `0bd285d6271db2f4716e81614824e00dcfc7b870f99a2c482e2c98206383b30a` | `71c23aa5d9b92fb4faa7fe01499e318dbcc4429466b77f6a3cb4c673211059ee` | `$B/pon-k6/trexmods/trex_otag.ko` |
| 19 | `ros/bndl/pon/lib/modules/6.18.60/drivers/trex/pon/trex_syscall.ko` | `46f22001e89469f219f6400d11e6b50eb9e93959b0743d986992889f00914500` | `88f854e68c2e1c990ad63983673fb4afb81036b5d7494389e66067c85cad6aa0` | `$B/pon-k6/trexmods/trex_syscall.ko` |
| 20 | `ros/bndl/pon/lib/modules/6.18.60/drivers/trex/pon/trex_vtagid_ext.ko` | `346e9a09ecde325c8effb2a7ff289e946760aa6d483a36b93bd7894c59b9f5be` | `5a8ed28231f72ce84382e7c0a3489d4d1b8d41a8916e9b4195c372677713b11c` | `$B/pon-k6/trexmods/trex_vtagid_ext.ko` |
| 21 | `ros/bndl/pon/lib/modules/6.18.60/drivers/trex/pon/trex_xge_ext.ko` | `65ecb10855fea242122a5c48e7a927d97ca89de3163032450952af1a0aed01e4` | `de185e2e820145883a8423567001654adbcc70ef505138d8df3ee2b1322a2d5d` | `$B/pon-k6/trexmods/trex_xge_ext.ko` |
| 22 | `ros/bndl/pon/lib/modules/6.18.60/drivers/trex/trex.ko` | `75c395f276e33692833aa7f17f4fa4cefa187439f0a749159fcbd7ecd34c8bf7` | `0c8adcdc6d11675e511f2218ffc92f81144ccda204f3121131549c242f5a265e` | `$B/pon-k6/trex_compat/trex_compat.ko` |
| 23 | `ros/bndl/pon/lib/modules/6.18.60/drivers/trex/trextrex/trex.ko` | `75c395f276e33692833aa7f17f4fa4cefa187439f0a749159fcbd7ecd34c8bf7` | `0c8adcdc6d11675e511f2218ffc92f81144ccda204f3121131549c242f5a265e` | `$B/pon-k6/trex_compat/trex_compat.ko` |
| 24 | `ros/bndl/pon/lib/modules/6.18.60/drivers/trex_trex.ko` | `75c395f276e33692833aa7f17f4fa4cefa187439f0a749159fcbd7ecd34c8bf7` | `0c8adcdc6d11675e511f2218ffc92f81144ccda204f3121131549c242f5a265e` | `$B/pon-k6/trex_compat/trex_compat.ko` |
| 25 | `ros/bndl/pon/lib/modules/6.18.60/drivers/trextrex.ko` | `75c395f276e33692833aa7f17f4fa4cefa187439f0a749159fcbd7ecd34c8bf7` | `0c8adcdc6d11675e511f2218ffc92f81144ccda204f3121131549c242f5a265e` | `$B/pon-k6/trex_compat/trex_compat.ko` |
| 26 | `ros/cls_fw.ko` | `e17669891e25b58349572ac51fff42b32476c669edf8cf8d1bd3e86db329ff1c` | `c911e262b7d6b9ec451b9c2bc9e0c9b0c5dc61b803dcb4462da210da9cb32cac` | `$W/cls_fw/cls_fw.ko` |
| 27 | `ros/ebtable_filter.ko` | `667ecae126781b3d229220577ad0ed050b5163ef261a7acfe84cdf863d89e041` | `18648752fb35cfcf1b262c0c7fb2cce94c4dabd123725c3f1835a617e547efb0` | `$K/net/bridge/netfilter/ebtable_filter.ko` |
| 28 | `ros/ebtable_nat.ko` | `a7bbea5c542a42663eada571f870f712516c786352fbb8c402a38b80c7280f69` | `2f94d923fc696a7229f929c650f8600698ab32c209624dbbea0409f2bc976c87` | `$K/net/bridge/netfilter/ebtable_nat.ko` |
| 29 | `ros/ebtables.ko` | `50f3ae641e3957e5af36729226fcfeb5c909df75bb9f9a50a11aad9dbf970420` | `2f4d4153059c0ef26fcb02e73c70fffeb1060e42ab872c3ad4bd289de9964526` | `$K/net/bridge/netfilter/ebtables.ko` |
| 30 | `ros/en7581_fp.ko` | `d8721b92da258064c237deada12b091cebb13c86f89e68b5a863139fd07ee60a` | `10bdb7e46c691b5d5534a8438978166eeca0bbbefe4093742f3c460a99ba4b14` | `$W/en7581_fp/en7581_fp.ko` |
| 31 | `ros/imq.ko` | `638571ff269000cd8593251c12812079273bf61abd2158a54af1d72dbf2f3e10` | `3022f0320856f2798937d21d7c9d48f4660f6fb94899c00f76b9111158732d87` | `$W/imq/imq.ko` |
| 32 | `ros/ip6_gre.ko` | `672da02acc7472fccb2edf9bd21dbea76f65c4be254853dee0fab72ff9871d2b` | `2e46801b8253a74c34b581730ef71b3d992d5b36a31fc1c4bf4fcab703872608` | `$K/net/ipv6/ip6_gre.ko` |
| 33 | `ros/ip6_tunnel.ko` | `525726601ce13dda254ab40033b8520927b97cda08d4f6765bc0e4c92d39887c` | `dbe34debfa3521fa1e3cbd365461383c9f40ef44eebd92623d28ec63594d0362` | `$K/net/ipv6/ip6_tunnel.ko` |
| 34 | `ros/ipip.ko` | `a22d6b8eb7f6beabec1dcf3daefc9fe8afbc7d2a689aed10f5c63b5714a4890b` | `124ef7aa9f9aae772e8bd97a6846d670d6c5a1981b78306875b0c22aa6f33909` | `$K/net/ipv4/ipip.ko` |
| 35 | `ros/lib/modules/6.18.60/airoha-en7572.ko` | `898469d85a12a32d7ab80f670b4d4c1e68951da0dd90be4583e041b56062dca2` | `769a993a1dd7bd0ba904ee96edeff245c03a5a5cb120f3818c71307c0295d76f` | `$B/pon-k6/frontends/airoha-en7572.ko` |
| 36 | `ros/lib/modules/6.18.60/airoha-paged-bosa.ko` | `7831e0e77be841b53a97b358c4cfb1adf17f46b0f508001222bbd59e794668b7` | `ddb230fbef1969659cfeffca98710ade8bbc6b75aef6488141351d31fc63e8ea` | `$B/pon-k6/frontends/airoha-paged-bosa.ko` |
| 37 | `ros/lib/modules/6.18.60/airoha-pon-frontend-core.ko` | `8958442600c4f4d3bd2739fed6a321b26c70077911fb7ec3a8f6b72c2128b0d4` | `a01d1038dab7b4775cbbd5d9d1e62c208ec86929504a2da8af6d9f89cdbe17b7` | `$B/pon-k6/frontends/airoha-pon-frontend-core.ko` |
| 38 | `ros/lib/modules/6.18.60/airoha-xpon.ko` | `a6399539dc2152313f0b8d1b751af28a4e7198859a6de416dc70918f6d4fc3db` | `847138a3289db8a3512e9309390b96ce3e61207b0f313699daeec5f658d5bcf3` | `$B/pon-k6/xpon/airoha-xpon.ko` |
| 39 | `ros/lib/modules/6.18.60/drivers/net/imq.ko` | `638571ff269000cd8593251c12812079273bf61abd2158a54af1d72dbf2f3e10` | `3022f0320856f2798937d21d7c9d48f4660f6fb94899c00f76b9111158732d87` | `$W/imq/imq.ko` |
| 40 | `ros/lib/modules/6.18.60/drivers/net/mpls_fp.ko` | `f9715403161fa07121a54f218d964906cf2a1a94631e21907c409eb65e1aa3cf` | `6959693919b7dd950b2142c6edee596a5e91ab1aa58f2f831d4dca192755a858` | `$W/mpls_fp/mpls_fp.ko` |
| 41 | `ros/lib/modules/6.18.60/drivers/net/packet_hook.ko` | `5f0a4793661b00c76815daefc66197fbf2e84055645bba962e925c596cf4195a` | `edc61bbab8e466aac326da3ba2e944073bc3d7d3e857b244971ba89d3be09099` | `$W/packet_hook/packet_hook.ko` |
| 42 | `ros/lib/modules/6.18.60/drivers/net/phy_helper.ko` | `6551c65fe088bb57533a4886d567edee6e9968623dc9815731be3e6f56b5c7ac` | `c4aa9dd7c9151ac6b05e94cdb2c48a968163c1a35e808d9d6c8ffa229ba50115` | `$W/phy_helper/phy_helper.ko` |
| 43 | `ros/lib/modules/6.18.60/drivers/net/switch.ko` | `11327874df93bee7542963b6d982690d8b8d635e007cbead6ffaf8d6f133b9e1` | `92681cf805fd20a0f7e494df6da6941b7a138dbd3c3e6fb728680cb48109bd9d` | `$W/switch/switch.ko` |
| 44 | `ros/lib/modules/6.18.60/drivers/net/vxlan2.ko` | `1097afc1c1146b0b3e081e1c1640c855804e0d8b88478c92c3da2f940b82d3b4` | `d2ff893fbd36e954702ac29fab28935519057c3c67003d46d446c4f106a77d93` | `$W/vxlan2/vxlan2.ko` |
| 45 | `ros/lib/modules/6.18.60/kernel/drivers/net/bonding/bonding.ko` | `b3ed42855fd71bff67fa3bdea86b0d2b49c6ed8d67e4ed0674474755ae78544a` | `7910dbd303723421b57767a6c19aaaafee8361e055815b75f21b87f00f1823ca` | `$K/drivers/net/bonding/bonding.ko` |
| 46 | `ros/lib/modules/6.18.60/kernel/drivers/net/imq.ko` | `638571ff269000cd8593251c12812079273bf61abd2158a54af1d72dbf2f3e10` | `3022f0320856f2798937d21d7c9d48f4660f6fb94899c00f76b9111158732d87` | `$W/imq/imq.ko` |
| 47 | `ros/lib/modules/6.18.60/kernel/drivers/net/macvlan.ko` | `8bb7a2223779011166a3a131a650aed8e8a6e89bf24a3493f80e5a0f7b214294` | `1db0cd2d8c2786514505be9ede106ccfe469ccbcad324b6927f16ecd587f4f2b` | `$K/drivers/net/macvlan.ko` |
| 48 | `ros/lib/modules/6.18.60/kernel/drivers/net/ppp/ppp_generic.ko` | `87575cc1bc348e4c9658963d3ef5517c4ea4930b9ac0e59902fd37e6ebdfbc7f` | `9ad8b8d446e7e4fad5675067eb4b98609504817defa37968215dc7660d07cecc` | `$K/drivers/net/ppp/ppp_generic.ko` |
| 49 | `ros/lib/modules/6.18.60/kernel/drivers/net/ppp/pppoe.ko` | `3059edcd5acb556aa2c8526b5d87913d9abb39b55c5ea5fe8319722f97aab741` | `171c46d4ab4add0bbe0d3a9899d1cc4030b39c9f1aa95512f8e6a0d0abc3b7ba` | `$K/drivers/net/ppp/pppoe.ko` |
| 50 | `ros/lib/modules/6.18.60/kernel/drivers/net/ppp/pppox.ko` | `ff5c3c1268ac1c228e7e4a708c391829350f18a2b735240026ebcdb41ad3afd0` | `130751ab52874cf63014d08c4e872ed27b551e6294b5faf2d44bac97e2467859` | `$K/drivers/net/ppp/pppox.ko` |
| 51 | `ros/lib/modules/6.18.60/kernel/drivers/net/slip/slhc.ko` | `5824e9001668b71733471c95f488b2c8c0141d2722f252627165631d0b2edc3b` | `5824e9001668b71733471c95f488b2c8c0141d2722f252627165631d0b2edc3b` | `$K/drivers/net/slip/slhc.ko` |
| 52 | `ros/lib/modules/6.18.60/kernel/drivers/net/wireguard/wireguard.ko` | `87f9fed1aeb0b876734a32ab7bc77bf38ec29a48227cc967482f47e280be3ecc` | `615bdfe6f35272af8728cf736f36859e3464f0ccc824ca3528d935a3d5c6d25a` | `$K/drivers/net/wireguard/wireguard.ko` |
| 53 | `ros/lib/modules/6.18.60/kernel/net/bridge/netfilter/ebt_802_3.ko` | `6a481f593c6eecb59e4f36a56b85f6e6c460a670687afd59e47af110a27a7cde` | `9731f48fef08ded8dc466175d72d0bfe2627a43cb0db610eae117f7272ca08b6` | `$K/net/bridge/netfilter/ebt_802_3.ko` |
| 54 | `ros/lib/modules/6.18.60/kernel/net/bridge/netfilter/ebt_arp.ko` | `c2364f9b121db80745b4244e40b3f4b09f7427f426b9c09950072e9add3ce907` | `f5d65e8798c9a698cfd016da192f2321685bca3a8e328941f53fc351544ae3f6` | `$K/net/bridge/netfilter/ebt_arp.ko` |
| 55 | `ros/lib/modules/6.18.60/kernel/net/bridge/netfilter/ebt_arpreply.ko` | `9485943d5f1ccb1f930b88f650c54c06670e162288d01592394be4a7e85eca82` | `a48c44ca115c70f0bda1d02df01d49a9832595a72c2e88ebbf079a8a98f91e50` | `$K/net/bridge/netfilter/ebt_arpreply.ko` |
| 56 | `ros/lib/modules/6.18.60/kernel/net/bridge/netfilter/ebt_dnat.ko` | `fe86ea4cb133e72bfc772e0ea654b4479eaba29498d34f7e65634bb43eea6f7c` | `95717f8c291cf8928a3957ba232d01cf8a9b84f48ddc4d9c2090089f65e26057` | `$K/net/bridge/netfilter/ebt_dnat.ko` |
| 57 | `ros/lib/modules/6.18.60/kernel/net/bridge/netfilter/ebt_ip.ko` | `c6879dc7a36f1422b4d65558eccb65bd85e03b36b1a5bbd9b3efe3036e71f06d` | `c1c752c47afc0ad4361588d08669090d18b009c22d63ae692af76834af141c9f` | `$K/net/bridge/netfilter/ebt_ip.ko` |
| 58 | `ros/lib/modules/6.18.60/kernel/net/bridge/netfilter/ebt_ip6.ko` | `f3c0d6bb743eaa6779b2f8af2dfa3f575b6488aa1fce90dfbb639322dc770c41` | `90abf8473f8876c0c5ff8b65f5f17f5ba8501c7d6c017ccd315a5f78da9e8938` | `$K/net/bridge/netfilter/ebt_ip6.ko` |
| 59 | `ros/lib/modules/6.18.60/kernel/net/bridge/netfilter/ebt_limit.ko` | `caa783ef282fa3217961b74dd54b09b3f65c924f2e9633b07b675cbe832bf2e5` | `7a2379b17316b45ea9ec44127518d6bf3913eb74391569db8b8572f38ffe269a` | `$K/net/bridge/netfilter/ebt_limit.ko` |
| 60 | `ros/lib/modules/6.18.60/kernel/net/bridge/netfilter/ebt_mark.ko` | `e8d82efad91f4dc3a7a35984d8f6f60399b8c5c32974c285fbf20c3016fb76f3` | `531f40637866b91c64146544902b36dceec17333c921e00fb363b502ca404e5e` | `$K/net/bridge/netfilter/ebt_mark.ko` |
| 61 | `ros/lib/modules/6.18.60/kernel/net/bridge/netfilter/ebt_mark_m.ko` | `43cbd783781ad935dd989996de982ba3aa501b0cb69b81220eb513f2d1983cd5` | `0b05ea7476e9a6f4355446d76d2a525464d1ed381544f24490a68aa9023eb206` | `$K/net/bridge/netfilter/ebt_mark_m.ko` |
| 62 | `ros/lib/modules/6.18.60/kernel/net/bridge/netfilter/ebt_pkttype.ko` | `40f4f2571ccbe170428bcb12d221c28bdc9965e185419c72b1e9c3e8628c70a1` | `70b4106f2bae563dae2f214048b0c8563ce607edc29ae3fc4e8a316943eee293` | `$K/net/bridge/netfilter/ebt_pkttype.ko` |
| 63 | `ros/lib/modules/6.18.60/kernel/net/bridge/netfilter/ebt_redirect.ko` | `d53a3aa654e806bb496a5682c3cfe913e2f33752318f2936d8cb57114f43f1a8` | `46bcb248cddc4001310feab82d1db9b95880c3d619530147fafea7c81eef41e0` | `$K/net/bridge/netfilter/ebt_redirect.ko` |
| 64 | `ros/lib/modules/6.18.60/kernel/net/bridge/netfilter/ebt_snat.ko` | `5931c9be80668090c48feb73219dd10a6c5627ad4623e17839f98522411b2edc` | `d226a6a1c34bf707488616ae0fde7d228a42dc1bba0540a4f12cb06c8cfa5d52` | `$K/net/bridge/netfilter/ebt_snat.ko` |
| 65 | `ros/lib/modules/6.18.60/kernel/net/bridge/netfilter/ebt_stp.ko` | `ace15d3e18d8c373b0088ad90614475e26341590b6ba5a8264d2a24c691d07bd` | `ca35acc007bb1dd296bd20019ebb5114849ac37800dd69b5aeeb731349c78bce` | `$K/net/bridge/netfilter/ebt_stp.ko` |
| 66 | `ros/lib/modules/6.18.60/kernel/net/bridge/netfilter/ebt_vlan.ko` | `5cd0ce6dad0a9cd307178aa9082f3dbfe5b468e30ac4775dc81618915c4a42fb` | `d1696faf6230419d4e6012c8a2fcfedc0bdedd04c0b85d4d626f06ad78c7d039` | `$K/net/bridge/netfilter/ebt_vlan.ko` |
| 67 | `ros/lib/modules/6.18.60/kernel/net/bridge/netfilter/ebtable_filter.ko` | `667ecae126781b3d229220577ad0ed050b5163ef261a7acfe84cdf863d89e041` | `18648752fb35cfcf1b262c0c7fb2cce94c4dabd123725c3f1835a617e547efb0` | `$K/net/bridge/netfilter/ebtable_filter.ko` |
| 68 | `ros/lib/modules/6.18.60/kernel/net/bridge/netfilter/ebtable_nat.ko` | `a7bbea5c542a42663eada571f870f712516c786352fbb8c402a38b80c7280f69` | `2f94d923fc696a7229f929c650f8600698ab32c209624dbbea0409f2bc976c87` | `$K/net/bridge/netfilter/ebtable_nat.ko` |
| 69 | `ros/lib/modules/6.18.60/kernel/net/bridge/netfilter/ebtables.ko` | `50f3ae641e3957e5af36729226fcfeb5c909df75bb9f9a50a11aad9dbf970420` | `2f4d4153059c0ef26fcb02e73c70fffeb1060e42ab872c3ad4bd289de9964526` | `$K/net/bridge/netfilter/ebtables.ko` |
| 70 | `ros/lib/modules/6.18.60/kernel/net/ipv4/ipip.ko` | `a22d6b8eb7f6beabec1dcf3daefc9fe8afbc7d2a689aed10f5c63b5714a4890b` | `124ef7aa9f9aae772e8bd97a6846d670d6c5a1981b78306875b0c22aa6f33909` | `$K/net/ipv4/ipip.ko` |
| 71 | `ros/lib/modules/6.18.60/kernel/net/ipv4/udp_tunnel.ko` | `131245133692711754b485707ab6143d84a8fe7b2fdff2ef47187e3f480b0213` | `7c568b8b03e52af6dcdc1d4051786472c84678bb6941febdc6eb1ff22f13fbf7` | `$K/net/ipv4/udp_tunnel.ko` |
| 72 | `ros/lib/modules/6.18.60/kernel/net/ipv6/ip6_gre.ko` | `672da02acc7472fccb2edf9bd21dbea76f65c4be254853dee0fab72ff9871d2b` | `2e46801b8253a74c34b581730ef71b3d992d5b36a31fc1c4bf4fcab703872608` | `$K/net/ipv6/ip6_gre.ko` |
| 73 | `ros/lib/modules/6.18.60/kernel/net/ipv6/ip6_tunnel.ko` | `525726601ce13dda254ab40033b8520927b97cda08d4f6765bc0e4c92d39887c` | `dbe34debfa3521fa1e3cbd365461383c9f40ef44eebd92623d28ec63594d0362` | `$K/net/ipv6/ip6_tunnel.ko` |
| 74 | `ros/lib/modules/6.18.60/kernel/net/ipv6/ip6_udp_tunnel.ko` | `b5cfe2d427ca1d40ff0c027b47d5c40dd2a27070819d56c84873f82e3824213a` | `17e5a96bea5f1d5b1c0ffd803948dacb833f758a67ea8762ebccb06bd6f2f9a6` | `$K/net/ipv6/ip6_udp_tunnel.ko` |
| 75 | `ros/lib/modules/6.18.60/kernel/net/ipv6/sit.ko` | `72ce7089574e63d202383bbfd9c79b45bce2f5b813d9634a03d33596afa2d01b` | `084fe0958ffe2ced59b43bff3a2a824b1a14a4ebcbb39949af307cb9ee42b9d4` | `$K/net/ipv6/sit.ko` |
| 76 | `ros/lib/modules/6.18.60/kernel/net/sched/sch_htb.ko` | `b5598275276d6eef51061d660d72d806dd2decdb49b01ee928f8090a08503e9f` | `7481c3fe3b8d3c4913ac7673f596d98e8ad538da95c189a8f9b059aac843bf32` | `$K/net/sched/sch_htb.ko` |
| 77 | `ros/lib/modules/6.18.60/kernel/net/sched/sch_rate.ko` | `a6718f8ee0d8641d697b4b10e7ead0df97ac2c9a3fa338995f5bff06e4c386b0` | `c8914178c2617e08f6ac3cc525d4df464b187e84c10cbf39c609ef09327db698` | `$B/sch_rate/sch_rate.ko` |
| 78 | `ros/lib/modules/6.18.60/misc/dot1x.ko` | `f2a5b61ec02e698614621a5814c3b8c95ae4d4d3bebe40c32b9def6faea1aad2` | `64b8627c9742bf942091c289f454bfcc390e6a737bfc4cfa193dfd7bb400fd3a` | `$W/dot1x/dot1x.ko` |
| 79 | `ros/lib/modules/6.18.60/misc/pppoefp.ko` | `a2eb1e193c7162d20f86c86459651e15f5dc0e51820d0baf3f120ebdc6098775` | `b1b99cc736133707340937413c69e54d0729bdd3f779788804f255dd45e9f1b0` | `$W/pppoefp/pppoefp.ko` |
| 80 | `ros/lib/modules/6.18.60/misc/romon.ko` | `65a50f9124d2db420540c6b04dddccc9e58d9c9efde47f212731c328cdb21bd1` | `5944e4b8d343c0feb4c213da76231fa20819d729c068afaa6ccfb98603adba54` | `$W/romon/romon.ko` |
| 81 | `ros/lib/modules/6.18.60/misc/traffic_gen.ko` | `a16c394e4bb1781521594b7d9fdc497f13531fd7b537668539249bdaaa80bf6a` | `275df9a20d894360daae0739d898c10968e9551e75e0c9a5db16cfd118a5c6e5` | `$W/traffic_gen/traffic_gen.ko` |
| 82 | `ros/lib/modules/6.18.60/net/bridge/netfilter/ebt_802_3.ko` | `6a481f593c6eecb59e4f36a56b85f6e6c460a670687afd59e47af110a27a7cde` | `9731f48fef08ded8dc466175d72d0bfe2627a43cb0db610eae117f7272ca08b6` | `$K/net/bridge/netfilter/ebt_802_3.ko` |
| 83 | `ros/lib/modules/6.18.60/net/bridge/netfilter/ebt_arp.ko` | `c2364f9b121db80745b4244e40b3f4b09f7427f426b9c09950072e9add3ce907` | `f5d65e8798c9a698cfd016da192f2321685bca3a8e328941f53fc351544ae3f6` | `$K/net/bridge/netfilter/ebt_arp.ko` |
| 84 | `ros/lib/modules/6.18.60/net/bridge/netfilter/ebt_arpreply.ko` | `9485943d5f1ccb1f930b88f650c54c06670e162288d01592394be4a7e85eca82` | `a48c44ca115c70f0bda1d02df01d49a9832595a72c2e88ebbf079a8a98f91e50` | `$K/net/bridge/netfilter/ebt_arpreply.ko` |
| 85 | `ros/lib/modules/6.18.60/net/bridge/netfilter/ebt_dnat.ko` | `fe86ea4cb133e72bfc772e0ea654b4479eaba29498d34f7e65634bb43eea6f7c` | `95717f8c291cf8928a3957ba232d01cf8a9b84f48ddc4d9c2090089f65e26057` | `$K/net/bridge/netfilter/ebt_dnat.ko` |
| 86 | `ros/lib/modules/6.18.60/net/bridge/netfilter/ebt_ip.ko` | `c6879dc7a36f1422b4d65558eccb65bd85e03b36b1a5bbd9b3efe3036e71f06d` | `c1c752c47afc0ad4361588d08669090d18b009c22d63ae692af76834af141c9f` | `$K/net/bridge/netfilter/ebt_ip.ko` |
| 87 | `ros/lib/modules/6.18.60/net/bridge/netfilter/ebt_ip6.ko` | `f3c0d6bb743eaa6779b2f8af2dfa3f575b6488aa1fce90dfbb639322dc770c41` | `90abf8473f8876c0c5ff8b65f5f17f5ba8501c7d6c017ccd315a5f78da9e8938` | `$K/net/bridge/netfilter/ebt_ip6.ko` |
| 88 | `ros/lib/modules/6.18.60/net/bridge/netfilter/ebt_limit.ko` | `caa783ef282fa3217961b74dd54b09b3f65c924f2e9633b07b675cbe832bf2e5` | `7a2379b17316b45ea9ec44127518d6bf3913eb74391569db8b8572f38ffe269a` | `$K/net/bridge/netfilter/ebt_limit.ko` |
| 89 | `ros/lib/modules/6.18.60/net/bridge/netfilter/ebt_mark.ko` | `e8d82efad91f4dc3a7a35984d8f6f60399b8c5c32974c285fbf20c3016fb76f3` | `531f40637866b91c64146544902b36dceec17333c921e00fb363b502ca404e5e` | `$K/net/bridge/netfilter/ebt_mark.ko` |
| 90 | `ros/lib/modules/6.18.60/net/bridge/netfilter/ebt_mark_m.ko` | `43cbd783781ad935dd989996de982ba3aa501b0cb69b81220eb513f2d1983cd5` | `0b05ea7476e9a6f4355446d76d2a525464d1ed381544f24490a68aa9023eb206` | `$K/net/bridge/netfilter/ebt_mark_m.ko` |
| 91 | `ros/lib/modules/6.18.60/net/bridge/netfilter/ebt_pkttype.ko` | `40f4f2571ccbe170428bcb12d221c28bdc9965e185419c72b1e9c3e8628c70a1` | `70b4106f2bae563dae2f214048b0c8563ce607edc29ae3fc4e8a316943eee293` | `$K/net/bridge/netfilter/ebt_pkttype.ko` |
| 92 | `ros/lib/modules/6.18.60/net/bridge/netfilter/ebt_redirect.ko` | `d53a3aa654e806bb496a5682c3cfe913e2f33752318f2936d8cb57114f43f1a8` | `46bcb248cddc4001310feab82d1db9b95880c3d619530147fafea7c81eef41e0` | `$K/net/bridge/netfilter/ebt_redirect.ko` |
| 93 | `ros/lib/modules/6.18.60/net/bridge/netfilter/ebt_snat.ko` | `5931c9be80668090c48feb73219dd10a6c5627ad4623e17839f98522411b2edc` | `d226a6a1c34bf707488616ae0fde7d228a42dc1bba0540a4f12cb06c8cfa5d52` | `$K/net/bridge/netfilter/ebt_snat.ko` |
| 94 | `ros/lib/modules/6.18.60/net/bridge/netfilter/ebt_stp.ko` | `ace15d3e18d8c373b0088ad90614475e26341590b6ba5a8264d2a24c691d07bd` | `ca35acc007bb1dd296bd20019ebb5114849ac37800dd69b5aeeb731349c78bce` | `$K/net/bridge/netfilter/ebt_stp.ko` |
| 95 | `ros/lib/modules/6.18.60/net/bridge/netfilter/ebt_vlan.ko` | `5cd0ce6dad0a9cd307178aa9082f3dbfe5b468e30ac4775dc81618915c4a42fb` | `d1696faf6230419d4e6012c8a2fcfedc0bdedd04c0b85d4d626f06ad78c7d039` | `$K/net/bridge/netfilter/ebt_vlan.ko` |
| 96 | `ros/lib/modules/6.18.60/net/bridge/netfilter/ebtable_filter.ko` | `667ecae126781b3d229220577ad0ed050b5163ef261a7acfe84cdf863d89e041` | `18648752fb35cfcf1b262c0c7fb2cce94c4dabd123725c3f1835a617e547efb0` | `$K/net/bridge/netfilter/ebtable_filter.ko` |
| 97 | `ros/lib/modules/6.18.60/net/bridge/netfilter/ebtable_nat.ko` | `a7bbea5c542a42663eada571f870f712516c786352fbb8c402a38b80c7280f69` | `2f94d923fc696a7229f929c650f8600698ab32c209624dbbea0409f2bc976c87` | `$K/net/bridge/netfilter/ebtable_nat.ko` |
| 98 | `ros/lib/modules/6.18.60/net/bridge/netfilter/ebtables.ko` | `50f3ae641e3957e5af36729226fcfeb5c909df75bb9f9a50a11aad9dbf970420` | `2f4d4153059c0ef26fcb02e73c70fffeb1060e42ab872c3ad4bd289de9964526` | `$K/net/bridge/netfilter/ebtables.ko` |
| 99 | `ros/lib/modules/6.18.60/net/ipv4/ipip.ko` | `a22d6b8eb7f6beabec1dcf3daefc9fe8afbc7d2a689aed10f5c63b5714a4890b` | `124ef7aa9f9aae772e8bd97a6846d670d6c5a1981b78306875b0c22aa6f33909` | `$K/net/ipv4/ipip.ko` |
| 100 | `ros/lib/modules/6.18.60/net/ipv4/netfilter/nf_reject_ipv4.ko` | `8cddd3ead216345593a6034caf8a1082cff952f066a9a70ee4760ede3c3587cf` | `8cddd3ead216345593a6034caf8a1082cff952f066a9a70ee4760ede3c3587cf` | `$K/net/ipv4/netfilter/nf_reject_ipv4.ko` |
| 101 | `ros/lib/modules/6.18.60/net/ipv4/netfilter/nf_socket_ipv4.ko` | `13dc9f5828b0a7cb04b5bc70df52f278d746e7b62628803d15651ccd67bf443d` | `0b93d1d3ef65ff97dfc810a52ccf7e8091d2df770cbb6ceb3ea9a7eb6990a1b4` | `$K/net/ipv4/netfilter/nf_socket_ipv4.ko` |
| 102 | `ros/lib/modules/6.18.60/net/ipv4/netfilter/nf_tproxy_ipv4.ko` | `6e57d7d2f2fc82792d22e2c1eae8b84ab4e78464aad794c2a5aa4c165dc93105` | `0143f3f219ff627c06494c471c458ce0b510d19169d365e76e8100467c9f673c` | `$K/net/ipv4/netfilter/nf_tproxy_ipv4.ko` |
| 103 | `ros/lib/modules/6.18.60/net/ipv4/netfilter/nft_fib_ipv4.ko` | `616ebb6547e51ed06151a6f8118be385ee89e798b6e5eff9a74bd9ec23075e90` | `d4db40040dac1045d46d5691702633575bf27e89db605125efab6eee17304f60` | `$K/net/ipv4/netfilter/nft_fib_ipv4.ko` |
| 104 | `ros/lib/modules/6.18.60/net/ipv4/netfilter/nft_reject_ipv4.ko` | `5acc430deb4ec5622fd13b9cb337f930c79a3c8ba41254c744d012dc31bf1fc1` | `5acc430deb4ec5622fd13b9cb337f930c79a3c8ba41254c744d012dc31bf1fc1` | `$K/net/ipv4/netfilter/nft_reject_ipv4.ko` |
| 105 | `ros/lib/modules/6.18.60/net/ipv4/unicl.ko` | `2f36dfb4ab08fefbcdeb0170786a6599dbc84ccbc3500c18bd0183cc54f7eee1` | `62aa35de218cc08a9b34577bd0326fcf759b9efc790b97ee2a1ccc24ca4ce47c` | `$W/unicl/unicl.ko` |
| 106 | `ros/lib/modules/6.18.60/net/ipv6/ip6_gre.ko` | `672da02acc7472fccb2edf9bd21dbea76f65c4be254853dee0fab72ff9871d2b` | `2e46801b8253a74c34b581730ef71b3d992d5b36a31fc1c4bf4fcab703872608` | `$K/net/ipv6/ip6_gre.ko` |
| 107 | `ros/lib/modules/6.18.60/net/ipv6/ip6_tunnel.ko` | `525726601ce13dda254ab40033b8520927b97cda08d4f6765bc0e4c92d39887c` | `dbe34debfa3521fa1e3cbd365461383c9f40ef44eebd92623d28ec63594d0362` | `$K/net/ipv6/ip6_tunnel.ko` |
| 108 | `ros/lib/modules/6.18.60/net/ipv6/netfilter/nf_reject_ipv6.ko` | `4d60ba2421c3434c70369258fac13334bfa65174617571d969422cd5606c964c` | `4d60ba2421c3434c70369258fac13334bfa65174617571d969422cd5606c964c` | `$K/net/ipv6/netfilter/nf_reject_ipv6.ko` |
| 109 | `ros/lib/modules/6.18.60/net/ipv6/netfilter/nf_socket_ipv6.ko` | `de31ac7e6e425dc93a06261022391c461c46689897d97ead37cd116845f9e5e1` | `fa89c7f9336056e334962eefdd6871c1d1d7f8a4aad3ab85d4b9777d215feed8` | `$K/net/ipv6/netfilter/nf_socket_ipv6.ko` |
| 110 | `ros/lib/modules/6.18.60/net/ipv6/netfilter/nf_tproxy_ipv6.ko` | `889a8819f1a0c2e326a71d5ec9c51c71aa1213d88502e4eea10320c7835aadd6` | `d0ecd6ca8ea34bd285e7754b4b330aba01d2bbc97f6b663d64660aad79969ef6` | `$K/net/ipv6/netfilter/nf_tproxy_ipv6.ko` |
| 111 | `ros/lib/modules/6.18.60/net/ipv6/netfilter/nft_fib_ipv6.ko` | `554747a767d370f242415889959f4c863bf8ba4712ad7e01d38a459c8b238ce7` | `d272215618d1cc0930c218f02300d531e5e1b892ee213e67ebe1e558ec80bd80` | `$K/net/ipv6/netfilter/nft_fib_ipv6.ko` |
| 112 | `ros/lib/modules/6.18.60/net/ipv6/netfilter/nft_reject_ipv6.ko` | `1621c351a09f938e1e981018fbd3be4ac172b529bdca0152a3339b3ae37e7949` | `1621c351a09f938e1e981018fbd3be4ac172b529bdca0152a3339b3ae37e7949` | `$K/net/ipv6/netfilter/nft_reject_ipv6.ko` |
| 113 | `ros/lib/modules/6.18.60/net/ipv6/sit.ko` | `72ce7089574e63d202383bbfd9c79b45bce2f5b813d9634a03d33596afa2d01b` | `084fe0958ffe2ced59b43bff3a2a824b1a14a4ebcbb39949af307cb9ee42b9d4` | `$K/net/ipv6/sit.ko` |
| 114 | `ros/lib/modules/6.18.60/net/l2tp.ko` | `b8587f60da8e405ab19b57f8480d1b1bb8555fc0058eb0f33b568ebebce95cb1` | `7df17ea3753c1a9e781f67ec9a793fcf61a4aa056ed40289b3e8222392d47ccf` | `$W/l2tp/l2tp.ko` |
| 115 | `ros/lib/modules/6.18.60/net/netfilter/nf_flow_table.ko` | `5938c827f72b630044be5e3a4c51b1781dda423e0a74ac41c7dee39d60d14cda` | `a9b17194917be83daab1c11d266341dbf5783382c868da6698dfa18931a0cac5` | `$K/net/netfilter/nf_flow_table.ko` |
| 116 | `ros/lib/modules/6.18.60/net/netfilter/nf_flow_table_inet.ko` | `05ceb94704fc2d66481bede9292db0722a10a55c35bdd697d8cbb4f47644f68a` | `f86710e9c03660127a2041187069fefe266f06e8370a6c7dcde95fef18dd7e92` | `$K/net/netfilter/nf_flow_table_inet.ko` |
| 117 | `ros/lib/modules/6.18.60/net/netfilter/nf_log_syslog.ko` | `1ebaf993e0aa29a2fe43777bae929af6d0bb134ba2c8544a6da10fbfdff11e9e` | `910bb7df5fa7b9c5728967d7b8d39c8758ad5b43021ffe686ebe7bac5270c46a` | `$K/net/netfilter/nf_log_syslog.ko` |
| 118 | `ros/lib/modules/6.18.60/net/netfilter/nf_tables.ko` | `4f89f7b80a1bda3dfbcaf55acf0ee912bed078299a3ea329a8c1c5fda38fb7f3` | `f0f2da01e4ebfc986c613b8e0399baeb8b4c4d43c2eb86da30ccf42400b46208` | `$K/net/netfilter/nf_tables.ko` |
| 119 | `ros/lib/modules/6.18.60/net/netfilter/nft_chain_nat.ko` | `a462e522833f02d50293004a02455112d74e4b1d594276bb09b622ce98ef9992` | `a3e5386d5d161df14b018da68f7cdbb6f5d04c0eb74072a2df57cde7ff0c1c91` | `$K/net/netfilter/nft_chain_nat.ko` |
| 120 | `ros/lib/modules/6.18.60/net/netfilter/nft_ct.ko` | `af50a605b992a3743db4efea05ad6691499b11caa13addfd07300b644264fa4f` | `b40acf34378ebc8905b1ba2e29bdc7def7f7cedfd0f338a170f0dc664e3bf405` | `$K/net/netfilter/nft_ct.ko` |
| 121 | `ros/lib/modules/6.18.60/net/netfilter/nft_fib.ko` | `93d0a0fb849f36ab16490852a51eb3b7344f165da90b0f033dc84a5b3696577e` | `93d0a0fb849f36ab16490852a51eb3b7344f165da90b0f033dc84a5b3696577e` | `$K/net/netfilter/nft_fib.ko` |
| 122 | `ros/lib/modules/6.18.60/net/netfilter/nft_fib_inet.ko` | `f6c3282f22051506499e2fd1c1fe1e1018b86796076113a26d3cd2014fdfca7d` | `f6c3282f22051506499e2fd1c1fe1e1018b86796076113a26d3cd2014fdfca7d` | `$K/net/netfilter/nft_fib_inet.ko` |
| 123 | `ros/lib/modules/6.18.60/net/netfilter/nft_flow_offload.ko` | `1e46e9a08f2b37bb634387d2b84ea90106996e2108a37a5cc4af421f4a150bf7` | `e224322d892ad6096e9b7167a77e2375e28604e1e44ca6b2c47c124eb18a3c82` | `$K/net/netfilter/nft_flow_offload.ko` |
| 124 | `ros/lib/modules/6.18.60/net/netfilter/nft_hash.ko` | `2ddb44015496b5bec9586612ef0cba8e5f7491f550f4cdd2cdd5085875aa4e6a` | `377a11c811e118c0aacff7648c8ddf6e84711939670afb5cba5d94794192c0a7` | `$K/net/netfilter/nft_hash.ko` |
| 125 | `ros/lib/modules/6.18.60/net/netfilter/nft_limit.ko` | `4274a3064e839d52c3553634fa1147d239c6ba83624f4333297c0905eee339a6` | `53ed89e8a858c2265748857cd20310a98fd21b13bda996c9dc5bc8fb92da9f8a` | `$K/net/netfilter/nft_limit.ko` |
| 126 | `ros/lib/modules/6.18.60/net/netfilter/nft_log.ko` | `9bc379c9f88b3d7d8b237e60093f5a8cd896b799b57aa657515d387eff06b42b` | `9bc379c9f88b3d7d8b237e60093f5a8cd896b799b57aa657515d387eff06b42b` | `$K/net/netfilter/nft_log.ko` |
| 127 | `ros/lib/modules/6.18.60/net/netfilter/nft_masq.ko` | `eb2c11c482d3fe64b0dce855a60cfb63b436b1f9736239ad67cea3f5f83bc9f1` | `eb2c11c482d3fe64b0dce855a60cfb63b436b1f9736239ad67cea3f5f83bc9f1` | `$K/net/netfilter/nft_masq.ko` |
| 128 | `ros/lib/modules/6.18.60/net/netfilter/nft_nat.ko` | `e2b259967896944e50066c142140da79532c520973f35744e7fb560f69ce749e` | `78b9b3c741d8e9d56a65c1f7c6ac57426963b138cf698c8896927930a343b0df` | `$K/net/netfilter/nft_nat.ko` |
| 129 | `ros/lib/modules/6.18.60/net/netfilter/nft_numgen.ko` | `a71ca4493750c5c1f4d5d12192bf56f12fcd08b1c7220f361e71ec2b85917874` | `a71ca4493750c5c1f4d5d12192bf56f12fcd08b1c7220f361e71ec2b85917874` | `$K/net/netfilter/nft_numgen.ko` |
| 130 | `ros/lib/modules/6.18.60/net/netfilter/nft_quota.ko` | `e98b093e1c38fd77391a94cb2c4963b4208c90183d3345495832ab0cb6a1b65b` | `0b556010c9ebfd227a921ffb759c414dac1bf2fe7a10fd130f41de4727b5a1aa` | `$K/net/netfilter/nft_quota.ko` |
| 131 | `ros/lib/modules/6.18.60/net/netfilter/nft_redir.ko` | `3611ab1577bedd3e28e4a9aea59d1ab3f1d7303e3bcc3fc1f5afd1de4b2e2b14` | `3611ab1577bedd3e28e4a9aea59d1ab3f1d7303e3bcc3fc1f5afd1de4b2e2b14` | `$K/net/netfilter/nft_redir.ko` |
| 132 | `ros/lib/modules/6.18.60/net/netfilter/nft_reject.ko` | `2dd9bdf5528c2a2ec33057954449b01de124ebf36a139cb1dc20558062f24af2` | `2dd9bdf5528c2a2ec33057954449b01de124ebf36a139cb1dc20558062f24af2` | `$K/net/netfilter/nft_reject.ko` |
| 133 | `ros/lib/modules/6.18.60/net/netfilter/nft_reject_inet.ko` | `e67160e72087faf539948814dc3a6a963925ec1ed0313a56776f62680e3c316b` | `e67160e72087faf539948814dc3a6a963925ec1ed0313a56776f62680e3c316b` | `$K/net/netfilter/nft_reject_inet.ko` |
| 134 | `ros/lib/modules/6.18.60/net/netfilter/nft_socket.ko` | `2c536bc1e4eb2fa7d1af35cf0b8457e8769af90a02a61c50810d03a698e335fc` | `2c536bc1e4eb2fa7d1af35cf0b8457e8769af90a02a61c50810d03a698e335fc` | `$K/net/netfilter/nft_socket.ko` |
| 135 | `ros/lib/modules/6.18.60/net/netfilter/nft_tproxy.ko` | `685f09ae7101c3a9d69a531b136f87edcdfedd98ab655f1cce48956dda6cc201` | `9156f67d544ff515a8bdef1c2887b2f9aac675310935a5eb6bcd8c74a278ffa0` | `$K/net/netfilter/nft_tproxy.ko` |
| 136 | `ros/lib/modules/6.18.60/net/netfilter/xt_LOG.ko` | `4512e3a89dec58ed019e5d1b5d9a4bef2c724c2fa5a3fbee5df4c713299ca69c` | `4512e3a89dec58ed019e5d1b5d9a4bef2c724c2fa5a3fbee5df4c713299ca69c` | `$K/net/netfilter/xt_LOG.ko` |
| 137 | `ros/lib/modules/6.18.60/net/netfilter/xt_mac.ko` | `bfc60af89b18213908bb19f094830c6c4da0b57dc01f941bd5757001b0694314` | `1ca408c1194b8d2a1e1c7fd5d7f7d4ed8a44c158ba39fdc6ede5471099f8ad9d` | `$K/net/netfilter/xt_mac.ko` |
| 138 | `ros/lib/modules/6.18.60/net/netfilter/xt_misc.ko` | `2c93920e0f70d9105710223ce7bb2f7a48cbeeb24680185df9a970d745ba26ee` | `c67aa37d20222eed8e7ba0f8e0ad0d1e06efd79ef8709b4cc9f9bff19c0464f6` | `$W/xt_misc/xt_misc.ko` |
| 139 | `ros/lib/modules/6.18.60/net/sched/act_gact.ko` | `db1e66eb7c30e74d3a9ea13cc7814d927867dc2c447cccafc9ffbdf6919ae900` | `a3340f9d3384166b2a1c4bcaf004631c64bea89aefb3e0ce940d4b80b76ca457` | `$K/net/sched/act_gact.ko` |
| 140 | `ros/lib/modules/6.18.60/net/sched/act_mirred.ko` | `3b98394dc4a4e44ac79023818a4aca62699729ec49e9e4b307cfa2e3d0a67ed9` | `900dce847ab4ed28f4d3c11a3ee9970db0e18c324567e79c60273269f45b0ae7` | `$K/net/sched/act_mirred.ko` |
| 141 | `ros/lib/modules/6.18.60/net/sched/act_skbedit.ko` | `1b83184a7fffe60a029142d0e55347046b43a9e20813a3e7cb2fd614b275d6f8` | `1d704e4b051847530556b24d94f02d0c973faaa5deae3f6135638fdfabcae868` | `$K/net/sched/act_skbedit.ko` |
| 142 | `ros/lib/modules/6.18.60/net/sched/cls_basic.ko` | `5bae36ef41231586ae806a86975f80a62e66d36e54fbfa0e0c25b0aabb2d84f7` | `d0311ddba337b9d0d8f87204cec7b59be3e58b7fb4fe1a49ef14aab7485ed543` | `$K/net/sched/cls_basic.ko` |
| 143 | `ros/lib/modules/6.18.60/net/sched/cls_flow.ko` | `ceae121854e07bbd8f8e4c92e06e9b64e8d5828e6fb568e91a015a3d17af7519` | `32640107004ae362cef7457f52556f1f7df86ac03a26c129a9c9f7e65b7a1ac0` | `$K/net/sched/cls_flow.ko` |
| 144 | `ros/lib/modules/6.18.60/net/sched/cls_fw.ko` | `e17669891e25b58349572ac51fff42b32476c669edf8cf8d1bd3e86db329ff1c` | `c911e262b7d6b9ec451b9c2bc9e0c9b0c5dc61b803dcb4462da210da9cb32cac` | `$W/cls_fw/cls_fw.ko` |
| 145 | `ros/lib/modules/6.18.60/net/sched/cls_matchall.ko` | `5267642199bb10b70f6a2f0e55892d44db7facdab7af13cc2b3181e6d3482abc` | `127fc0195ea5ce8bcbdb7cca931739e3bc294d51b907f81fdbb5327d6d2b67b6` | `$K/net/sched/cls_matchall.ko` |
| 146 | `ros/lib/modules/6.18.60/net/sched/cls_route.ko` | `bdba8efc383acdd29eb56d47a1c2938fd70d065e9ab1d9ce7892441c2d71206e` | `7782e8202f7d3daf9a045aa8896da19c86897cffb9f72dbd1cc9e0c85ee63674` | `$K/net/sched/cls_route.ko` |
| 147 | `ros/lib/modules/6.18.60/net/sched/cls_u32.ko` | `5fb0ffe6edfe5257668a9493ed7fbe9a10550e10b6e059b55bf653b56f305c80` | `feafeb0d5677b63b885e151323ed5b5c3a508a21f03fc618355d3792c3ec5d06` | `$K/net/sched/cls_u32.ko` |
| 148 | `ros/lib/modules/6.18.60/net/sched/em_u32.ko` | `6fa66a51e4c1d71102464a27d5ef1efd540919e84cfb71e082440f190ae35180` | `086dab419594248b64843ae7400a43c4cb50ea409abe3449cc39cefb6546080f` | `$K/net/sched/em_u32.ko` |
| 149 | `ros/lib/modules/6.18.60/net/sched/sch_cake.ko` | `90a6be36c334f2a4da0142a03414ec60835c89a7eca95e98429ac2833f7770ab` | `e1e176a78f23cb3e21a1214bcb795ba05c235c6a1403da228aa3072d572231d4` | `$K/net/sched/sch_cake.ko` |
| 150 | `ros/lib/modules/6.18.60/net/sched/sch_hfsc.ko` | `2faf31464af054c101f7718dfc32e950a649d9410445a55bad667c6b20402c16` | `01ae44c4435a5f50745d6dc159792ba1b73721d58bed2bbe9b4554aa32b37cd6` | `$K/net/sched/sch_hfsc.ko` |
| 151 | `ros/lib/modules/6.18.60/net/sched/sch_htb.ko` | `b5598275276d6eef51061d660d72d806dd2decdb49b01ee928f8090a08503e9f` | `7481c3fe3b8d3c4913ac7673f596d98e8ad538da95c189a8f9b059aac843bf32` | `$K/net/sched/sch_htb.ko` |
| 152 | `ros/lib/modules/6.18.60/net/sched/sch_ingress.ko` | `6cf7d0f2fff0d9fb915821f3442329d2488e60aac92788f62004380ed788b23f` | `1909ca46e4d331d9164087e55ce8da482bdc90229049b7ee26219950aa839ede` | `$K/net/sched/sch_ingress.ko` |
| 153 | `ros/lib/modules/6.18.60/net/sched/sch_rate.ko` | `a6718f8ee0d8641d697b4b10e7ead0df97ac2c9a3fa338995f5bff06e4c386b0` | `c8914178c2617e08f6ac3cc525d4df464b187e84c10cbf39c609ef09327db698` | `$B/sch_rate/sch_rate.ko` |
| 154 | `ros/lib/modules/6.18.60/net/sched/sch_tbf.ko` | `9d3ebc785b91d17ef0b6dff450bf1a563ed5f94816010cb433281c8ed712ce0d` | `6b072fa22f997a2228072953f5d8b312a53f7fa926b3d4de481e5fbf33b03cd6` | `$K/net/sched/sch_tbf.ko` |
| 155 | `ros/packet_hook.ko` | `5f0a4793661b00c76815daefc66197fbf2e84055645bba962e925c596cf4195a` | `edc61bbab8e466aac326da3ba2e944073bc3d7d3e857b244971ba89d3be09099` | `$W/packet_hook/packet_hook.ko` |
| 156 | `ros/phy_helper.ko` | `6551c65fe088bb57533a4886d567edee6e9968623dc9815731be3e6f56b5c7ac` | `c4aa9dd7c9151ac6b05e94cdb2c48a968163c1a35e808d9d6c8ffa229ba50115` | `$W/phy_helper/phy_helper.ko` |
| 157 | `ros/portinfo.ko` | `7f2d43efa97506db8482652c90536e59a76e3d2add21cfde978a63c88234362a` | `ab272b88de3cedd361e147b7cf2e80b94c66ee0ba6752b79cdf2d03e2e9bcdeb` | `$B/portinfo-build/portinfo-board/portinfo_eth5.ko` |
| 158 | `ros/sch_htb.ko` | `b5598275276d6eef51061d660d72d806dd2decdb49b01ee928f8090a08503e9f` | `7481c3fe3b8d3c4913ac7673f596d98e8ad538da95c189a8f9b059aac843bf32` | `$K/net/sched/sch_htb.ko` |
| 159 | `ros/sch_rate.ko` | `a6718f8ee0d8641d697b4b10e7ead0df97ac2c9a3fa338995f5bff06e4c386b0` | `c8914178c2617e08f6ac3cc525d4df464b187e84c10cbf39c609ef09327db698` | `$B/sch_rate/sch_rate.ko` |
| 160 | `ros/sit.ko` | `72ce7089574e63d202383bbfd9c79b45bce2f5b813d9634a03d33596afa2d01b` | `084fe0958ffe2ced59b43bff3a2a824b1a14a4ebcbb39949af307cb9ee42b9d4` | `$K/net/ipv6/sit.ko` |
| 161 | `ros/switch.ko` | `11327874df93bee7542963b6d982690d8b8d635e007cbead6ffaf8d6f133b9e1` | `92681cf805fd20a0f7e494df6da6941b7a138dbd3c3e6fb728680cb48109bd9d` | `$W/switch/switch.ko` |
| 162 | `ros/xt_misc.ko` | `2c93920e0f70d9105710223ce7bb2f7a48cbeeb24680185df9a970d745ba26ee` | `c67aa37d20222eed8e7ba0f8e0ad0d1e06efd79ef8709b4cc9f9bff19c0464f6` | `$W/xt_misc/xt_misc.ko` |
| 163 | `roscompat.ko` | `c21fe9c296d363617bb84196f2a019b22ed18da2f2165080dca58da9a1b23c4e` | `6084135c74d14e3f3ab526272b2f6f11ac145a91b012fceef427c3cf753091d3` | `$K/drivers/misc/roscompat/roscompat.ko` |
| 164 | `ros/cls_linear.ko` | `—` | `3e9a0b869f4c2cb08dc2bb604d442a5808360a0cbdf894dc9be938a87517c68b` | `$W/cls_linear/cls_linear.ko` |
| 165 | `ros/lib/modules/6.18.60/kernel/net/sched/cls_linear.ko` | `—` | `3e9a0b869f4c2cb08dc2bb604d442a5808360a0cbdf894dc9be938a87517c68b` | `$W/cls_linear/cls_linear.ko` |
| 166 | `ros/lib/modules/6.18.60/net/sched/cls_linear.ko` | `—` | `3e9a0b869f4c2cb08dc2bb604d442a5808360a0cbdf894dc9be938a87517c68b` | `$W/cls_linear/cls_linear.ko` |

### 4.4 PON 模块 #134 重编

PON 模块此前是 PONWRT `linux-6.18.60`（#113，无 ROS skb 补丁）构建，与 K6 #134 ABI 不一致。
本轮将源码复制到 `$B/pon-k6/` 并用 K6 #134 头重编（frontends 含 `-I$(src)`；xpon 传
`AIROHA_PON_FRONTEND_INCLUDE=$B/pon-k6/frontends` 与 frontends symvers；trex 无外部依赖），全部 rc=0。

| 模块 | 大小 (B) | SHA-256 |
|---|---:|---|
| frontends/airoha-pon-frontend-core.ko | 58808 | `a01d1038dab7b4775cbbd5d9d1e62c208ec86929504a2da8af6d9f89cdbe17b7` |
| frontends/airoha-en7572.ko | 146616 | `769a993a1dd7bd0ba904ee96edeff245c03a5a5cb120f3818c71307c0295d76f` |
| frontends/airoha-paged-bosa.ko | 112568 | `ddb230fbef1969659cfeffca98710ade8bbc6b75aef6488141351d31fc63e8ea` |
| xpon/airoha-xpon.ko | 886944 | `847138a3289db8a3512e9309390b96ce3e61207b0f313699daeec5f658d5bcf3` |
| trex_compat/trex_compat.ko | 78664 | `0c8adcdc6d11675e511f2218ffc92f81144ccda204f3121131549c242f5a265e` |
| trexmods/omciibc.ko | 38912 | `2d8ab9ac0c724cc8786fd7b4918c1fad70487414da0d8fcaccbc2d466ecb18e8` |
| trexmods/trex_os.ko | 37216 | `66ea1d76a79f6847b272d0c0dc45929951fcf74ce22d4c767211a0f57addd3bf` |
| trexmods/trex.ko | 78584 | `5548deb071ed9ceffb54460db7399f1160fe6c087caf5d2d3fa6d8eea9420153` |
| trexmods/trex_syscall.ko | 37296 | `88f854e68c2e1c990ad63983673fb4afb81036b5d7494389e66067c85cad6aa0` |
| trexmods/trex_xge_ext.ko | 37296 | `de185e2e820145883a8423567001654adbcc70ef505138d8df3ee2b1322a2d5d` |
| trexmods/trex_mactab_ext.ko | 37328 | `e2534db49a865bbbadd2b51141ac12d2487961f72a497295d5112c11a7b2acde` |
| trexmods/trex_vtagid_ext.ko | 37328 | `5a8ed28231f72ce84382e7c0a3489d4d1b8d41a8916e9b4195c372677713b11c` |
| trexmods/trex_sniffer.ko | 37296 | `18f202478861bbbb68dc9b5d08402b2b636879b99fd1319f62aaed4cb5ab8f18` |
| trexmods/trex_otag.ko | 37240 | `71c23aa5d9b92fb4faa7fe01499e318dbcc4429466b77f6a3cb4c673211059ee` |
| trexmods/trex_ifomci.ko | 37272 | `775abe746e6da347a703739f7cc3c705c60e0a52cdd11db94ffca136e648ba2d` |
| trexmods/trex_iftrap.ko | 37272 | `a04a62a5cc0768b3830e866aa56b28dff87d23435a22e8815c11bc64941077b4` |

`airoha-xpon.ko` 的 `depends: airoha-pon-frontend-core`；K6 `Module.symvers` 提供 `airoha_eth_pon_*`/`airoha_pcs_pon_*` 等。
**PON 仍为 gated，不在 WP12a 启动路径预加载**；此处仅保证 initrd 内 6.18.60 模块 ABI 一致。

## 5. 任务 5：HZ 语义核对（cls_linear）

**结论：官方 7.26 内核 HZ=100；cls_linear 字面 `jiffies+100`/`+1000` 即官方 1 s/10 s，源码不改。**

- 首选证据（官方二进制，权威）：`/home/free/xg-040g-md/fwdfast_rea/work/kernel726/Image726.elf`（7.26beta7 destuffed Image，`Linux version 5.6.3 #2`）。
  - `jiffies_to_msecs` @0x9ec44：`mov w1,#0xa; mul w0,w1,w0` ⇒ 每 jiffy 10 ms ⇒ **HZ=100**；
  - `jiffies_to_usecs` @0x9ec50：`mov w1,#0x2710; mul` ⇒ 10000 µs/jiffy；
  - `__msecs_to_jiffies` @0x9ed20：`add #9; udiv #10` ⇒ HZ=100。
- 次选（GPL 7.25.1 配置）出现分歧：服务器 `/home/free/ros-work/linux-5.6.3/.config` 为 `CONFIG_HZ_250=y`（且 `BRIDGE_NETFILTER` 未开），
  而 `/home/free/ros-work/linux-5.6.3-mtk/.config` 为 `CONFIG_HZ_100=y`；两者均不能代表 7.26 Image（二进制实测 HZ=100）。按既定原则以官方二进制为准。
- K6 `.config` 亦为 `CONFIG_HZ_100=y`、`CONFIG_HZ=100`，与官方一致。
- 因此 `cls_linear.c` 的 `jiffies + 100` / `last+1000 < jiffies` 保持字面值；不动源码、不重编（本轮构建即为该源码）。

## 6. 任务 6：P-13 次级核对（active_extensions / _nfct）

对 CL726 `0x1005c0`（linear_lookup，5.6 vendor）逐字段核对：

- `skb+0x68` 是 `_nfct`（用 GPL 5.6.3 头编译 offset probe 复核：`_nfct=0x68`；`_skb_refdst=0x58`）。
- `_nfct >= 8` 表示 conntrack 存在。vendor 读取 `tuplehash[0].tuple.src.u3.ip`（ct+0x20）与
  `tuplehash[1].tuple.src.u3.ip`（ct+0x58，即原方向目的地址）；按 `_nfct & 7` 的方向位（<3 为原方向）决定是否交换。
  即：**IPv4 且已被 conntrack 的包，vendor 用 conntrack 原始方向 tuple 的 src/dst 填键**（NAT/双向流保持原方向）。
- `active_extensions`：bit0 = `SKB_EXT_BRIDGE_NF`（vendor 配置启用 bridge netfilter）时，用
  `nf_bridge_info.physindev/physoutdev->ifindex` 覆盖 iif/oif；bit1 = `SKB_EXT_SEC_PATH` 时把 iif 置 0（桥扩展存在时再覆盖）。
- 本 port（D7）只走主路径：IPv4/IPv6 报文头 + `skb_iif` + `layer7seen && skb_dst && !dst_xfrm` 的 `dst->dev->ifindex`。

**结论（一句话）**：主路径对 WP12 的 imq 消费场景足够——imq 的 classid/qdisc 消费与 mark12/接口类 queue tree 在普通路由流量上一致；
仅当 IPv4 filter 约束 src/dst（NAT/双向流）或包带 bridge/physdev、IPsec secpath 扩展时与 vendor 有差异，保留为 P-13 板上验证项，不阻塞 WP12a。

## 7. 任务 7：WP12a 冒烟镜像组装（只构建）

### 7.1 bootargs

- 新文件：`/home/free/real/wp11/wp12a_bootargs_dbg.txt`，845 B，SHA-256 `3844e316d668ecfc529deea49ec03c57fac96dee17c34415e7a4ba5e85045f8d`。
- 由原 `wp11c_bootargs_dbg.txt` 复制；唯一 delta：`ros.insmod` 中在 `/cls_fw.ko` 前插入 `/cls_linear.ko`。
  其余参数（mtdparts/ros.netlater=10/panic=0/panic_on_warn=0/sysrq 等）原样。
- 长度核对：文件 830 → 845 B（去行尾换行 829 → 844 B）；`ros.insmod` 值 219 → 234 字符。
  - 部署 init 二进制的 `load_module_list()` 使用 256 B 栈缓冲（`__snprintf(...,#0x100,...)`），234 < 255，安全；
  - `cmdline_val()` 实际读 2047 B（`mov x2,#0x7ff`），844 远低于上限（注意：仓库 `compat_init.c` 源文件中的 512 B 是旧版，二进制为准）。
- 原件 `wp11c_bootargs_dbg.txt` 未改，SHA-256 仍 `afaee99d6c5a0a5258b77e237a1d3b4f0798d2fefbad234ac7da3d569942a23e`。

### 7.2 ITS / FIT

- ITS 新文件：`/home/free/xg-ros/build/xg-md-fwdfast-p0-wp12a.its`，SHA-256 `63e347e797cec5c51fad182de5db3c50033a92e93ddda21d87f7b4e05a5764d0`。
- kernel = `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev/arch/arm64/boot/Image.gz`（#134，SHA-256 `1b500f3ca23f3bfaef07fb54ffc4452b68b89a911905a7d5ced8454dc9ca505b`，16776266 B）；fdt = `xg-md-fp-p0-wp9dbg.dtb`（沿用，`61c47d1d…`，24,281 B）；
  ramdisk = `initrd-fp-p0-wp12a.cpio`（`b0825acb87a3a071ed180bfdcd14fc928baa66e7843a27a37100e2b616d3868d`，106,299,208 B）。
- mkimage 2025.10：`mkimage -f $ITS $FIT`；输出 **新文件** `/srv/tftp/xg-md/xg-md-fwdfast-p0-wp12a.itb`，
  123101547 B，SHA-256 `4900d662d2589107766493db1dadaf5b24940355e8dedaedafaa527d513d94a9`。
- `mkimage -l` 成员：kernel Data Size 16,776,266 / fdt 24,281 / ramdisk 106,299,208，load 0x82000000 / 0x8f400000 / 0x90000000。
- 成员哈希（直接从 FIT FDT 的 `/images/*/data` 属性解析，`evidence` 内脚本可复现）：
  - kernel：`1b500f3ca23f3bfaef07fb54ffc4452b68b89a911905a7d5ced8454dc9ca505b`（等于 Image-fp-p0-wp12a.gz）
  - fdt：`61c47d1d795671114a56c814cfc4c75f46567ffdaf395da9b7b7a4232caa60e2`（等于 wp9dbg.dtb）
  - ramdisk：`b0825acb87a3a071ed180bfdcd14fc928baa66e7843a27a37100e2b616d3868d`（等于 initrd WP12a）
- 受保护文件未覆盖：`/srv/tftp/m22.itb` 仍 `a7e1c617…`；`xg-md-fwdfast-p0-wp11d.itb` 仍 `0e1cf3a4…`；
  `initrd-fp-p0-wp11d.cpio` 仍 `05d54b42…`；`xg-md-fwdfast-p0-wp11d.its` 仍 `4f756883…`。
- 注：本 FIT 与 WP11d 一样不含 hash/signature 节点；系统 `dumpimage` 提取会报 `failed to verify header`（WP11d 同样如此），
  非镜像缺陷；成员完整性用 FDT 解析校验（见上）。

## 8. 任务 8：哈希与镜像同步

### 8.1 SHA256SUMS.wp12

- 新文件：`staging/wp12/SHA256SUMS.wp12`（141 行，绝对路径），SHA-256 `381fff803e59078b2df063a7b4dc963d2f2045e67d24b11ea6cb70bb2a54c9af`。
- 覆盖：内核 #134 Image.gz/vmlinux/.config/Module.symvers/System.map；17 个工作树 `.ko`；sch_rate/portinfo；15 个 PON `.ko`；
  initrd/ITS/FIT/bootargs；C3 patch/各 notes/修正 diff/脚本副本/patcher/manifest；initrd manifest 引用的全部唯一 #134 源 `.ko`（112 个）与源文件。
- `sha256sum -c`：141/141 OK。

### 8.2 R-08 Windows 镜像同步

- 目标：`E:\project\ipq_router\XG-040G-MD\fwdfast\fwdfast_kmod\`（服务器 `$W` 为权威）。
- 方法：tar pipe（`--exclude` 构建产物：`*.o/*.ko/*.cmd/*.d/*.mod/*.mod.c/modules.order/Module.symvers/*.symvers/*.tar.gz/.tmp_versions`，
  并排除 `realdevice_merge/staging`）。
- 结果：服务器 209 个文件 vs Windows 209 个文件，C-locale 排序后逐行 sha256 完全一致；符号链接/目录集合一致；
  Windows 侧 `.ko/.o/.cmd/.mod/.d/Module.symvers` 残留为 0。新增 `cls_linear/`、`imq/` 更新、`cls_fw/cls_fw.c` 与 build_all/verify 脚本已同步。
- 说明：按任务要求 staging 不进入源码镜像；WP12 notes/SHA256SUMS 仅存于服务器 staging。

## 9. 板上验证建议（下次授权重启后；本轮未执行）

1. **P-15 / F-1**：`tc class add dev <eth> parent 1: classid 1:2 htb rate 1mbit`（以及 1:0/1:3），
   `tc -s class show` 验证 estimator `TCA_RATE{interval=2, ewma_log=0}` 不再被拒；确认 D0 生效。
2. **P-25 / C3**：`tc filter add dev imq0 parent 1: protocol all prio 1 fw classid 1:2`；
   `tc -s filter show dev imq0` 看 handle(classid) 落地；kprobe/调试确认 `q->lockless_classify_arg == &fw_default_head`；queue tree 打流看 imq 命中与 HTB `enqueue_classified`。
3. **P-16 / C2p A/B**：lan3 上 TCP/UDP 打流，记录 qdisc backlog/`tc -s`；以 revert `C2p.patch` 的镜像做 A/B，确认 backlog=Σskb->len 不破坏吞吐/统计。
4. **P-04 / sch_rate**：按需 `insmod sch_rate.ko`（勿预加载），`tc qdisc add dev <if> root handle 1: rate <bytes/s>`，
   验证 `tcm_parent` 0xffffffff 与 classid 两种下发的 dequeue/节流；观察 1 jiffy timer 重调度。
5. **cls_linear**：attr1=0/1/0xffffffff、attr3 0/非 0、attr4 精确 0x50 的增删/dump；IPv4/IPv6、通配/掩码矩阵；删除后继续打流验证 cache generation/dead 清理；
   加载顺序必须 cls_linear → cls_fw → imq（imq UND 两符号；rmmod 逆序）。
6. **imq**：确认 24 个 imq0..imq23；4 个 hook 注册；IPv4 POST_ROUTING 手工续跑后 conntrack confirm 仍执行；`enable_hooks=0` 回退只建模。
7. **HZ/定时器**：用 imq 调试计数或 linear 两个全局 state 的失效回调观察节奏，应约 1 s / 10 s（HZ=100）。
8. **P-13 专项**：IPv4 SNAT/DNAT 双向、filter 约束 src/dst；桥接流量 physdev；IPsec secpath；确认主路径差异的实际影响。
9. **ABI 冒烟**：全部 ros.insmod 模块 + roscompat 装载，dmesg 0 Oops/BUG/panic；`/proc/modules` 依赖顺序正确。

## 10. 遗留/待证

- **P-13 残差**：IPv4 conntrack 原始 tuple、bridge physdev、IPsec secpath 分支未实现；主路径按 §6 结论仅覆盖普通路由/mark/接口类匹配。
- **P-03/U3**：cls_fw `handle==0 → classid` 旧兼容仍在；官方 net 正常下发 mark handle 时不触发；板上 `tc -s filter` 观察。
- **P-05/P-06**：imq type0 分支与嵌套队列 attr1=0xffffffff 的可达性未板上闭环。
- **P-25**：静态证据高置信；板上 filter 落地/全局头命中待测。
- **P-22/C2b**、**P-16/C2p**、**P-04**：均需板上 A/B；各自 patch 可独立 revert。
- **PON**：模块已 #134 重编，但 PON 数据面仍 gated，未做 OLT/光纤验证。
- **alder_eth**：IPQ9574 参考模块，本波构建但不部署、不写入 initrd。
- **FIT hash 节点**：ITS 沿用 WP11d 风格（无 hash/signature）；若后续需要 U-Boot 校验，再加 hash 节点并重打（会改变成员偏移）。
- **GPL 配置分歧**：`linux-5.6.3/.config` HZ=250 vs 二进制 HZ=100；以二进制为准，建议后续在 RE 语料中注明该 config 非 7.26 XG 构建配置。
- 未 git commit/push；所有改动在工作树与 staging，可回退（见 §11）。

## 11. 产物与回退

**新增文件（服务器）**：
- `/home/free/xg-ros/build/initrd-fp-p0-wp12a.cpio`（initrd WP12a）
- `/home/free/xg-ros/build/xg-md-fwdfast-p0-wp12a.its`（ITS WP12a）
- `/srv/tftp/xg-md/Image-fp-p0-wp12a.gz`（#134 Image 新副本）
- `/srv/tftp/xg-md/xg-md-fwdfast-p0-wp12a.itb`（FIT WP12a）
- `/home/free/real/wp11/wp12a_bootargs_dbg.txt`（bootargs WP12a）
- `staging/wp12/SHA256SUMS.wp12`、`staging/wp12/wp12_integration_notes.md`、`staging/wp12/evidence/`
- `/home/free/xg-ros/build/wp12a/`（sch_rate、portinfo、pon-k6 构建目录与 manifest）

**修改文件**：`$W/cls_fw/cls_fw.c`（C3 patch）、`$W/cls_linear/cls_linear.c`（timer API 适配）、`$W/build_all.sh`、`$W/verify.sh`。

**回退**：
- 镜像：继续使用 m22.itb 或 wp11d.itb（均未改动）。
- cls_fw：`cd $W && patch -R -p1 < staging/wp12/cls_fw/cls_fw_c3.patch` 后重建。
- cls_linear timer：`patch -R` `evidence/cls_linear_timerfix.diff` 或从 `/tmp/wp12/cls_linear.c.pre_timerfix` 恢复。
- 脚本：`cp /tmp/wp12/scripts_orig/{build_all.sh,verify.sh} $W/`。
- initrd：WP11d 原件未动，可直接作为回退 ramdisk。

## 12. 验收门对照

| 验收门 | 状态 | 证据 |
|---|---|---|
| build_all/verify 全绿（含 cls_linear/imq） | 通过 | 17/17 rc=0；overall PASS |
| 导出符号 readelf 确认 | 通过 | §3 `__ksymtab`/rela/strings/symvers |
| initrd 模块集全为 #134 构建 | 通过 | 163/163 替换 + 3 新增；manifest + diff 校验 |
| FIT 新文件名、成员哈希齐 | 通过 | wp12a.itb + §7.2 |
| Windows 镜像一致、无残留 | 通过 | 209/209、C-locale 逐行一致、残留 0 |
| notes + SHA256SUMS 完整 | 通过 | 本文件 + 141 项 sums |
| 不上板、R-09/R-10、保护文件不动 | 通过 | §0/§7.2/§8 |


## 13. WP12b addendum：FIT fdt 加载地址重叠修复（只构建，未上板）

- 日期（UTC）：2026-11-30 07:28–07:30；执行者：构建侧 agent。
- 背景：WP12a Boot #1 在 `bootm 0x88000000` 阶段报 `Error: fdt overwritten` / `Could not find a valid device tree`，内核未启动。
  WP12a FIT 大小 123,101,547 B，源区间 `[0x88000000, 0x8F56616B)`；fdt `load=0x8F400000` 落在源区内 1,466,731 B。
  WP11d FIT 121,060,971 B，末端 `0x8F373E6B` 比 0x8F400000 低 573,845 B，故同布局在 WP11d 可用。
- 修复：复制 WP12a ITS 为 wp12b ITS，**仅**将 fdt 成员 `load = <0x8f400000>;` 改为 `load = <0x8f800000>;`，其余字段零改动。
  因此 root `description` 仍为 `xg-md-fwdfast-p0-wp12a`，`mkimage -l` 的 FIT description 仍显示 wp12a；这是“零改动”约束的预期结果，不是缺陷。

### 13.1 地址布局数学核验（输入：wp12b 实 FIT 大小 123,101,547 B）

半开区间 `[start, end)`；DRAM 512 MiB = `[0x80000000, 0xA0000000)`。

| 区域 | start | end（独占） | end-1 | size (B) | 2 MiB 对齐 | 在 DRAM 内 |
|---|---|---|---|---|---|---|
| FIT 源（tftpboot 0x88000000） | 0x88000000 | 0x8F56616B | 0x8F56616A | 123,101,547 | 是 | 是 |
| kernel 目的地（gzip） | 0x82000000 | 0x82FFFC4A | 0x82FFFC49 | 16,776,266 | 是 | 是 |
| fdt 目的地 | 0x8F800000 | 0x8F805ED9 | 0x8F805ED8 | 24,281 | 是 | 是 |
| ramdisk 目的地 | 0x90000000 | 0x9655FF48 | 0x9655FF47 | 106,299,208 | 是 | 是 |

两两重叠检查（6 对，全部 OK=不相交）：FIT 源 vs kernel / fdt / ramdisk；kernel vs fdt / ramdisk；fdt vs ramdisk。
关键间距：
- FIT 源末端 `0x8F56616B` → fdt load `0x8F800000`：**2,727,573 B**（0x00299E95）；
- fdt 末端 `0x8F805ED9` → ramdisk load `0x90000000`：**8,364,327 B**（0x007FA127）；
- ramdisk 末端 `0x9655FF48` → DRAM 顶 `0xA0000000`：**162,136,248 B**（0x09AA00B8）；
- kernel 末端 `0x82FFFC4A` → FIT 源起点 `0x88000000`：83,887,030 B。
- 补充（非硬门）：以既有 m22 未压缩 Image 40,607,752 B 作解压后内核上界代理，`0x82000000+40,607,752=0x846BA008 < 0x88000000`，解压区与 FIT 源不重叠（余量 0x03945FF8）。
- 结论：**PASS**，无任何新冲突；脚本 `evidence/wp12b_layout_check.py`，输出 `evidence/wp12b_layout_check.txt` 可复现。

数值订正（均为尾数笔误，不改变结论）：
- 任务书中 fdt 末端 `0x8F805EF1` 有误：24,281 B = 0x5ED9，实际 end（独占）= `0x8F805ED9`（相差 24 B）；`fix_recommendation.txt` 中的 0x8F805ED9 正确。
- 任务书中 ramdisk 末端 `0x9655E1E8` 有误：实际 `0x90000000 + 106,299,208 = 0x9655FF48`（相差 7,520 B）。
- `fix_recommendation.txt` 中 “8,380,711 B margin” 实际为 8,364,327 B（0x007FA127），仍远大于 0，不影响安全性。

### 13.2 产物与核验

- ITS：`/home/free/xg-ros/build/xg-md-fwdfast-p0-wp12b.its`，1,131 B，
  SHA-256 `f8de12e3f9521ca48239dd1b05c6bc6fef87141c8bc91267b3c7e199cf76207f`；
  diff 仅 1 行（`evidence/wp12b_its.diff`）。
- FIT：`/srv/tftp/xg-md/xg-md-fwdfast-p0-wp12b.itb`，123,101,547 B，
  SHA-256 `9aa6a8aada7547a53f39c604d8208c80d0d5f508cefb3d7eccf2ba80dc78a66e`。
- `mkimage -l` 逐成员（`evidence/wp12b_mkimage_l.txt`）：
  - kernel：16,776,266 B，Load 0x82000000，Entry 0x82000000，gzip；
  - fdt：24,281 B，Load **0x8f800000**；
  - ramdisk：106,299,208 B，Load 0x90000000，Entry unavailable；
  - Default Configuration `conf`（kernel=kernel/fdt=fdt/ramdisk=ramdisk）。
- 成员哈希（直接解析 FIT FDT `/images/*/data`，`evidence/fit_member_hashes.py`，输出 `evidence/wp12b_member_hashes.txt`）
  与 WP12a **逐成员完全一致**（重打未改变成员内容）：
  - kernel `1b500f3ca23f3bfaef07fb54ffc4452b68b89a911905a7d5ced8454dc9ca505b`
  - fdt `61c47d1d795671114a56c814cfc4c75f46567ffdaf395da9b7b7a4232caa60e2`
  - ramdisk `b0825acb87a3a071ed180bfdcd14fc928baa66e7843a27a37100e2b616d3868d`
- 保护件未改动（构建前后哈希一致，`evidence/wp12b_artifacts.txt`）：
  m22.itb `a7e1c617…`；wp11d.itb `0e1cf3a4…`；wp12a.itb `4900d662…`；
  wp12a_bootargs_dbg.txt `3844e316…`；wp11c_bootargs_dbg.txt `afaee99d…`；wp12a ITS `63e347e7…`。
- `SHA256SUMS.wp12`：原 141 项基线 `sha256sum -c` **141/141 OK, FAILED=0**；
  追加 11 项（wp12b ITS/FIT + ITS diff + 布局脚本/输出 + mkimage -l + 成员哈希脚本/输出 + 产物哈希记录 + 原 sums 副本 + 基线校验日志）后
  **152/152 OK, FAILED=0**（`evidence/sha256sums_pre_wp12b_check.txt`、`evidence/sha256sums_post_wp12b_check.txt`）。
  更新后 sums 文件 SHA-256 `2f84c3d439d4955c1ff378954a7523607d129c841e43b43a107c1d003a9e9a4d`。

### 13.3 Boot #1 教训与验收门修正

- **镜像组装验收门必须含成员地址布局重叠检查**：不能只核对 `mkimage -l` 的成员尺寸/load 字段与成员哈希；
  必须对 FIT 源区间与每个成员的目的地、以及成员彼此之间做半开区间两两重叠检查，并检查 DRAM 上限与对齐。
  今后每次 FIT 组装后先跑 `evidence/wp12b_layout_check.py <实际 FIT>`，PASS 才允许进入 TFTP。
- **`wp11_boot.pl` 假阳性**：Boot #1 中 U-Boot `bootm` 已失败，但脚本仅以 TFTP `Bytes transferred` 为成功判据，返回 rc=0。
  对策：下次 boot 以**串口证据**为验收判据——日志必须出现 `Starting kernel` / 内核 banner（#134），
  且不得出现 `Error:` / `Could not find a valid device tree`；建议驱动同时增加 bootm 失败检测，并在 drain 后 ping 管理口。
  不得仅凭脚本 rc 判定启动成功。

### 13.4 板卡与台账

- 本任务**未访问板卡**（未访问 192.168.50.136，未触碰 `/home/free/real` 串口/电源脚本），未产生 boot 事件，
  故 `BOARD_BOOT_LEDGER.md` **不更新**（台账只记 boot 事件）。
- 待 **Boot #3 使用 wp12b**，配 `wp12a_bootargs_dbg.txt`（SHA-256 `3844e316…`，未改动）；板卡当前运行 WP11d。
