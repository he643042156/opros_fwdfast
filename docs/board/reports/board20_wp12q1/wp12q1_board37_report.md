# WP12q1 真机执行报告（Boot #37：扩展守卫 0x6000–0x6fff 验证 + secmap 可达性探针）

- 角色：子代理 Q1（Boot #37；本轮唯一持板 agent）
- 日期：2026-12-03（UTC 10:51–11:01 / CST 18:51–19:01）
- 平台：Nokia XG-040G-MD（Airoha EN7581），官方 RouterOS 7.26beta7 用户态 + 我方内核 `6.18.60 #140 SMP Wed Dec 2 03:41:53 CST 2026`
- 镜像：`-mem`（Lever B `.mem` `5a566ab8…`）且换装 wp12q1 扩展守卫件 `en7581_fp.ko` `0c9553e5…`（1,312,240 B）
- 证据树：`$S/board20_wp12q1/`，`$S=/home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod/realdevice_merge/staging/wp12`
- 依据：`$S/switch/wp12ap_0x6200_hazard_scope.md`（R2 建议）、`$S/switch/wp12ao_integration_debt_inventory.md`（并集重建）、`$S/board19_wp12merge/wp12merge_board35_report.md`（流程模板）
- 规范：R-01/R-05/R-06/R-07/R-10、S-4/S-5/S-6；RAM-only；零 git（R-09）
- Boot 预算：计划 2 次，实际 **2 次**（#37-1 为脚本谓词缺陷，非板级失败；#37-2 为最终轮）

---

## 0. 结论速览

| 门 | 判定 | 一句话 |
|---|---|---|
| **G1** 基线健康 | **PASS 39/39** | `#140`、模块全 Live（含 5 个 module_param）、板侧 ko=`0c9553e5…`/1,312,240 B、`.mem`=`5a566ab8…`、write-sect 0/0、真机 `switch1 MediaTek-MT7531AE`、0 未知符号/ENOEXEC/oops/panic/OOM |
| **G2** 官方奇偶回归 | **PASS 36/36** | `unicast-fdb print` 0.17 s 返回空（H1 修复保持）；五打印正常；`0x89FE sub-11` 真实 ATU 命中（port=4/lan4、MAC 1283:1864:a350、static=0）；`wp12v_ioctl` PROBE_RC=0；export 3.4 s/791 B 对 #28 **0/0**；20 条 `0x6020/0x6040` reject（官方 ufdb 家族，与 Boot #34/#35 同型） |
| **G3** 扩展守卫真硅证明（本轮核心门） | **PASS 36/36** | **0x6200/0x6800/0x6fff 均 -EINVAL、每条仅 1 条 reject 日志、0 次寄存器访问，板子存活**；0x7000=`0x00717fc0`、0x701c=`0x3af90028`、0x7ffc=`0x75300000` 全部可读；0x5ffc=`0x0` 可读（下边界精确）；写 0x6200 即使 `probe_write_enable=Y` 仍 -EINVAL |
| **G4** secmap 可达性探针 | **PASS（reparse）** | 15 条 print 全正常；串口与整轮启动日志中 `alloc num:`=0、`purge`=0、`write tpid`=0 → **SAFE_SECMAP_UNREACHABLE**；板子存活、0 crash |
| **G5** 守卫后菜单回归 | **PASS（reparse）** | 8 条 Boot #34 菜单命令全部秒回；串口窗口内 **0 条 ≥0x6200 的 reject**；10 条 reject 全部是 `0x6020`（官方 ufdb 家族，已知）；0 crash |
| **G6** 收尾 | **PASS** | write-sect **0/0**；export **0/0**；对象残留 0；relay `c1 10` 断电 32 s；ping 100% 丢包；锁 `LOCK_FREE`（flight 退出后独立复核）；串口 109,558 B |

> **总判**：**扩展守卫在真硅上成立且边界精确**：`0x6000–0x6fff` 整段读/写均被零访问拒绝，`0x7000` 起的 SYS 块与 `0x5ffc` 以下完全不受影响；secmap `0x6800` 计算族在 variant 39 上**不可达**（零 `alloc num:`/`purge`），扩展守卫纯属防御且**已证明足够**。

---

## 1. 构建（PART A，QEMU 先验）

### 1.1 并集树重建

基线 `$R/en7581_fp`（板级证明件 `7138491c…` 同源）→ 新建 `$R/en7581_fp_work_q1`，按序应用：

| 补丁 | sha256（前 16） | 结果 |
|---|---|---|
| `wp12p3_fdb_delete_backend.patch` | `30f88f5e0a7b696f` | CLEAN |
| `wp12p4_write_guards.patch` | `3ddae2d4dac22d51` | CLEAN（Hunk 6/7 offset 30） |
| `wp12c5_fdb_dump.patch` | `79f9334f16b60bd8` | CLEAN（Hunk 1/2 offset 148/174） |

并集源哈希与 `wp12ao` §0.4 期望值逐字节一致：`en7581_gsw.c`=`cbfffd32…`、`en7581_gsw.h`=`ae010de9…`、`en7581_switch_ops.c`=`a6e04aad…`、`en7581_fp.h`=`8d45b176…`、`en7581_gsw_regs.h`=`d0b3ad72…`、`module_param`=5。

### 1.2 守卫扩展（wp12q1 增量）

改动仅 `en7581_gsw.c`：`EN7581_GSW_MUSIC_WIN_END` `0x61ff`→`0x6fff`，并同步注释/日志文本为 "Port 6 SGMII + undecoded hole"（含 0x6200–0x6fff 的 Boot #35/#36 证据说明）。`block_aclq_win`/`block_qos_win` 参数保持不变。独立可回退补丁：`$S/switch/patches/wp12q1_guard_to_6fff.patch`（`ebe557ba…`，145 行 diff，对并集树 `patch -p1` 往返 `cmp` 一致）。

### 1.3 构建结果

```
ko sha256 : 0c9553e543f7a0612aa6c44cba204624a2d55a0b42cfa66b03a83c2081825f5c
ko size   : 1,312,240 bytes
depends   : switch,packet_hook,phy_helper
vermagic  : 6.18.60 SMP mod_unload aarch64
parm      : block_music_win / probe_write_enable / probe_radius / block_aclq_win / block_qos_win
K symvers : 8d6da9db5ce4ff59b5532d0db282842a2d023a1846e6c8a7a08d148c90476b7f（与参考一致，构建后未被改写）
EXPORT_SYMBOL 新增：0（源码仅注释提及；无 __ksymtab 段条目）
```

### 1.4 QEMU 先验（S-5，全部通过后才上板）

- 门控模块：并集源 + 统一 gate + p4 gate + c5 gate + **新增 Q1 gate**，`wp12merge_gate.ko` `44274f03…`（1,766,552 B）
- 结果：`RESULT M1=34/0 M3=12/0 M4=47/0 M5=11/0 M6=11/0 M7=9/0`，`P4 RESULT pass=23 fail=0`，`Q1 RESULT pass=34 fail=0`，**0 Oops/BUG/panic**
- 用户态：`wp12q1_probe` **12/12 PASS**（0x6200/0x6800/0x6fff -EINVAL 且 `d_read=0`、`d_guard=1`；0x7000/0x701c/0x7ffc/0x5ffc 读到 fake window 模式值）；`wp12p4_probe` **8/8 PASS**
- 生产 ko 的 `MODE=prod` 启动：`en7581_fp: loaded (switch_type id 51)`、三参数 `Y/Y/Y`、`wp12v_selftest` PASS
- 注：C4 G9 在并集树上按 p3 文档 §6 的既定适配补 `k2.is_add=1`（QEMU 门专用；产品代码未改）

证据：`$S/board20_wp12q1/logs/qemu_gate_console.log`（`sha256` 见 SHA256SUMS）、`qemu_gate_q1_probe.log`、`qemu_prod_console.log`。

---

## 2. 镜像与启动矩阵

| 项 | 值 |
|---|---|
| FIT | `xg-md-fwdfast-p0-wp12q1-mem.itb`，sha256 **`926613ed78c62fd6b9d4b54edc4ddc56c49a0e781417674388a66f393bd917d6`**，**127,441,651 B**（TFTP 实传同值） |
| initrd | `$B/build/initrd-fp-p0-wp12q1-mem.cpio`，sha256 `2674eebd702c85f7…`，110,205,436 B，1,567 成员，**仅 1 个成员差异**（`ros/en7581_fp.ko`：`7138491c…`/1,287,776 → `0c9553e5…`/1,312,240），`.mem` 保持 `5a566ab8…`，tail 保留，archive delta +24,464 B |
| 内核/DTB | `Image.gz` `14d27265…`（#140，未改）；`xg-md-fp-p0-wp9dbg.dtb`（未改） |
| 布局门 | 6 对区间 OK；FIT-end→fdt 余量 **2,581,773 B** > 1.5 MiB；`RESULT: PASS` |
| 断电保持 | `power_off_hold=32s console_bytes_during_off=0` |
| relay 身份 | pre `hex=c110…`（断电态 `c1 10`，13 字节） |
| PHY10 规避 | `phy10_readback_bmcr_ok=1 pmsr_link_down_ok=1` |
| 串口日志 | `/home/free/real/wp11/wp12q1-boot37.log`，**109,558 B**，sha256 **`1230c0fb0a090d4f97d7a09ad9a3429909074e7fcd14b283907d236a3324db20`**；副本 `10_g1/serial_boot37_copy.log`、`90_cleanup/serial_boot37_final.log` |

Boot #37-1（18:51:16Z 起）：G1/G2 全过，G3 因脚本谓词缺陷（3 条写路径检查）返回 30，`STOP g3` → 自动清理断电（全部 PASS）。该轮**读路径 25 项全过**，与 Boot #35 的同类脚本缺陷（当时也是 2 条写谓词 FAIL、后 reparse 通过）同型。

Boot #37-2（18:57:17Z 起，最终轮）：G1→G5 全跑，清理 PASS，断电。

---

## 3. 逐门证据（最终轮 #37-2）

### 3.1 G1 基线健康（PASS 39/39）

证据：`10_g1/result.json`、`en7581_fp_identity.txt`、`proc_modules.txt`、`resource_boot.txt`、`serial_meta.txt`。

| 检查 | 结果 |
|---|---|
| banner_kernel_140 | `Linux version 6.18.60 … #140 SMP Wed Dec 2 03:41:53 CST 2026` |
| modules_insmod_all_live / count_ge_19 | 18/18 目标模块 + 依赖，全部 `Live` |
| en7581_fp_sha_0c9553e5 / size_1312240 | 板侧逐字节一致 |
| block_music_win_default_Y / probe_write_enable_default_N / probe_radius_default_Y / **block_aclq_win_default_Y** / **block_qos_win_default_Y** | 五参数默认值正确 |
| console_mem_sha_5a566ab8 / size_2162712 | Lever B `.mem` 一致 |
| debugfs_en7581_gsw_dir / probe_attr_present | `atu/matrix/probe/vtu` 均在 |
| dmesg_en7581_fp_loaded / switch0_ready | `loaded (switch_type id 51)`、`ready: switch0 id=51 variant=39` |
| write_sect_zero | `0 / 0` |
| real_switch1_present / switch_port_print_ok | `switch1 MediaTek-MT7531AE`；lan2/lan3/lan4 |
| serial no_oops/panic/bug/unknown_symbol/enoexec/oom | 全 0 |

### 3.2 G2 官方奇偶回归（PASS 36/36，核心回归门）

证据：`20_g2/g2_result.json`、`unicast_fdb_print.txt`、`run_seed_anyvid.txt`、`wp12v_ioctl.txt`、`export_final.txt`、`export_diff.txt`（0/0）。

| 检查 | 值 |
|---|---|
| `unicast-fdb print` | **0.17 s**、`len=0`、`err=None`（H1 硬挂不再） |
| 触发后存活 + 同会话 `/system resource print` | PASS |
| 五个官方 print（root/host/port/vlan/rule） | 全 `err=None` |
| `0x89FE sub-11` ATU | `verdict=ATU_HIT`，`out=00000004 18641283 00000000 00020100 12830000 0000a350` → port=4(lan4)、MAC 12:83:18:64:a3:50、static=0、loc=2、word6=0x100 |
| key-fault | `ret=-1 errno=22`、`PASS_SLOT_TAKEN` |
| `wp12v_ioctl` | PROBE_RC=0、PASS_SLOT_TAKEN |
| `/export terse` | 3.4 s / 791 B，对 Boot #28 基线 **0 增 0 删** |
| 串口 reject | 20 条，偏移仅 `6020`/`6040`（官方 ufdb 家族，0x6000–0x61ff 内，与 Boot #34/#35 同型） |

### 3.3 G3 扩展守卫真硅证明（PASS 36/36 —— 本轮核心门）

证据：`30_g3/g3_result.json`、`serial_window_g3.log`、`read_*.txt`、`write_*.txt`。原始串口摘录（`serial_window_g3.log`）：

```
[62.110438] en7581_fp: Port 6 SGMII + undecoded hole reg 0x6200 rejected (absent on EN7581)
[62.154317] en7581_fp: Port 6 SGMII + undecoded hole reg 0x6800 rejected (absent on EN7581)
[62.198049] en7581_fp: Port 6 SGMII + undecoded hole reg 0x6fff rejected (absent on EN7581)
[63.244720] en7581_fp: probe read 0x7000 = 0x00717fc0
[63.288154] en7581_fp: probe read 0x701c = 0x3af90028
[63.332060] en7581_fp: probe read 0x7ffc = 0x75300000
[63.378257] en7581_fp: probe read 0x5ffc = 0x00000000
[63.465875] en7581_fp: Port 6 SGMII + undecoded hole reg 0x6200 rejected (absent on EN7581)
[63.596729] en7581_fp: Port 6 SGMII + undecoded hole reg 0x6200 rejected (absent on EN7581)
```

| 偏移 | 结果 | 值 | 寄存器访问 |
|---|---|---|---|
| **0x6200** | **-EINVAL（ret=-22, errno=22）** | 无 | **0 次**（`new_probe_read=0`，`new_port6=1`） |
| **0x6800** | **-EINVAL** | 无 | **0 次** |
| **0x6fff** | **-EINVAL** | 无 | **0 次** |
| 0x7000 | 接受（ret=8=写入字节数） | **0x00717fc0** | 1 次 |
| 0x701c | 接受 | **0x3af90028** | 1 次 |
| 0x7ffc | 接受 | **0x75300000**（=CreV 0x7530，identify 值） | 1 次 |
| 0x5ffc | 接受 | **0x00000000** | 1 次 |

- **决定性命中**：Boot #35/#36 在 0x6200 单读即 AXI 停摆、看门狗复位；本轮同一偏移被守卫在 `readl` 之前拒绝，**板子全程存活**（每次拒绝后 `tcp22+ping` 均通）。
- 写路径：`probe_write_enable=N` 时写 0x6200 → -EINVAL；置 `Y` 后仍 -EINVAL 且零访问；参数已恢复 `N`。
- 串口窗口 0 crash；`dmesg` 0 crash。
- **边界结论**：守卫上边界 = 0x6fff（含），下边界 = 0x6000（含），0x5ffc 与 0x7000 均不受影响 —— **与设计完全一致，未吞掉 SYS 块**。

### 3.4 G4 secmap 可达性探针（PASS，reparse）

证据：`40_g4/g4_result.json`、`g4_reparse.json`、`serial_window_g4.log`、`menu_*.txt`。

- 15 条 print（S1 全树 + Music 家族）全部正常返回、板子存活。
- 串口窗口与整轮启动日志中：`alloc num:`=**0**、`purge`=**0**、`write tpid`=**0**。
- **判定：SAFE_SECMAP_UNREACHABLE** —— `0x6800+n*0x10`（ASecMap load/purge）计算族在 variant 39 上不可达；扩展守卫对官方路径纯属防御，**已在真硅上证明足够**。
- 说明（如实登记）：首轮 `g4_dmesg_no_needles` 谓词读到了 compat shell 的提示行（`~ # ~ # D_END`），非板级问题；reparse 以串口窗口 + 整轮日志二进制 grep 为准（0 命中）。

### 3.5 G5 守卫后菜单回归（PASS，reparse）

证据：`50_g5/g5_result.json`、`g5_reparse.json`、`serial_window_g5.log`、`cmd_*.txt`。

- 8 条命令（switch/all + acl + egress-vlan-tag + host + port + vlan + rule + unicast-fdb）全部秒回、板子存活、0 crash。
- 串口窗口内 reject 共 10 条，**偏移全部为 0x6020**（官方 ufdb 同步族，位于旧 Port 6 块 0x6000–0x61ff，Boot #34 起即为已知并受守卫）；**0 条 ≥0x6200** → 与 wp12ap 的「官方零字面量访问洞」普查一致，官方路径未被扩展守卫误伤。
- 说明（如实登记）：首轮谓词把 `0x6020` 也计入 "hole reject" 而误判；reparse 按「新洞区间 ≥0x6200」重判为 0。

### 3.6 G6 收尾（PASS）

证据：`90_cleanup/final_cleanup_result.json`、`verify_exit_result.json`、`export_diff.txt`、`resource_final.txt`、`relay_*.txt`、`ping_after_off.txt`。

| 项 | 值 |
|---|---|
| write-sect-since-reboot / total | **0 / 0**（G1 与清理前两次采集） |
| `/export terse` | 3.3 s / 791 B，对 #28 基线 **0/0** |
| 测试对象残留 | `/ip address`、`/ip arp`、`/interface bridge`、`mdb` 全部 0 残留；`/tmp/b20_*` 已删 |
| 断电 | relay `D0 01` → `c1 10`，保持 32 s，ping **100% 丢包** |
| 锁 | flight 退出后 `flock -n` 成功 → `LOCK_FREE` |
| 驱动进程 | 主机与容器内均 0 残留 |

---

## 4. 扩展守卫在真硅上的充分性结论（明确表述）

**已证明**：
1. `0x6000–0x6fff` 整段（含 0x6200/0x6800/0x6fff 三个代表点）在官方 0x89F8/0x89F9 ioctl 路径与 debugfs 探针路径上均被**零寄存器访问**拒绝（-EINVAL），板子不挂。
2. `0x7000`/`0x701c`/`0x7ffc`（SYS 块与 CreV）与 `0x5ffc` 以下正常可读，守卫边界与设计一致。
3. 官方 `net` 在 variant 39 上**不执行** 0x6800 计算族（零 `alloc num:`/`purge`），Boot #34 菜单集不触碰新洞区间（0 条 ≥0x6200 reject）。

**结论**：对**官方二进制路径**，扩展守卫已证明足够且无行为偏差（R-01 对齐：官方零访问 → 守卫无可观察差异）；对**任何**未来板级探针/用户态工具，0x6000–0x6fff 现在是硬拒绝而非挂板。除守卫外仍建议保留「禁止在板上触碰该区间」的运维约束作为第二道防线（守卫为软件层，若被 `block_music_win=0` 加载期清除则失效——该参数为 0444，仅加载期可改）。

---

## 5. 异常与教训（留证）

1. **G3 写路径谓词缺陷（首轮）**：探针先经 `gsw_valid_off()` 再判 `probe_write_enable`，故洞内写返回 -EINVAL 而非 -EPERM；且 `probe.c` 的 `param` 模式返回写入字节数（1）而非 0。已按原始证据修正谓词并在最终轮全过。Boot #35 的同类 2 条 FAIL 亦为同一谓词缺陷（历史一致）。
2. **G4 dmesg 谓词**：`ros_dbgsh` 在 grep 无命中时回显提示行，被误当内容；以串口窗口为准（0 命中）。
3. **G5 reject 口径**：`0x6020` 属旧 Port 6 块（官方 ufdb 家族），不应计入「新洞」；reparse 以 ≥0x6200 重判。
4. **cleanup 自匹配**：`pkill -f b20_boot` 会匹配 cleanup 自身命令行；已锚定为 `wp12y_boot27[.]pl`。
5. **两次 boot 的使用**：第 1 次为脚本缺陷（非板级失败、非 hang、非 oops），第 2 次为最终轮；两次均 RAM-only、write-sect 0/0、断电合规。

---

## 6. 交付物与自校验

| 交付物 | 路径 | sha256 |
|---|---|---|
| 扩展守卫 ko | `$R/en7581_fp_work_q1/en7581_fp.ko` | `0c9553e543f7a0612aa6c44cba204624a2d55a0b42cfa66b03a83c2081825f5c` |
| 守卫增量补丁 | `$S/switch/patches/wp12q1_guard_to_6fff.patch` | `ebe557ba98b52a2f27239e1fd57fe51d64c94e512417cd456779a0bf2219cf62` |
| FIT | `$B/build/xg-md-fwdfast-p0-wp12q1-mem.itb` | `926613ed78c62fd6b9d4b54edc4ddc56c49a0e781417674388a66f393bd917d6` |
| initrd | `$B/build/initrd-fp-p0-wp12q1-mem.cpio` | `2674eebd702c85f71007d5697e3b08ef82c3f0bbc7c17f5b570f8ceba2784519` |
| 串口 | `/home/free/real/wp11/wp12q1-boot37.log` | `1230c0fb0a090d4f97d7a09ad9a3429909074e7fcd14b283907d236a3324db20` |
| QEMU 门控 ko | `$S/switch/wp12q1_qemu/wp12merge_gate.ko` | `44274f031c3e434e597d43524b37daa4a91ae294f892825afc19577f8ce52271` |
| 报告 | `$S/board20_wp12q1/wp12q1_board37_report.md` | 见 `SHA256SUMS.board20` |
| 总账 | `$S/board20_wp12q1/SHA256SUMS.board20` | 自校验 |

- 终态：板子**断电**（`c1 10`，≥32 s）；单飞锁释放；零 git（R-09）；`write-sect 0/0`；export 0/0。
- 凭据：仅进程内派生，零落盘（PON R10）。
