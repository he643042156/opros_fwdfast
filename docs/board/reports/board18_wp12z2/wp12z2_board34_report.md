# WP12Z2 真机执行报告（子代理 F6，Boot #34，switch 波 H1 修复复核）

- 角色：子代理 F6（Wave 2：H1 RAM-only 板级复核；本轮唯一持板 agent）
- 日期：2026-12-03（UTC），ax3lab 服务器；板卡 Nokia XG-040G-MD（Airoha EN7581）
- 平台：官方 RouterOS 7.26beta7 用户态 + 我方内核 `6.18.60 #140 SMP Wed Dec  2 03:41:53 CST 2026`
- 镜像：`-mem`（Lever B 补丁 `.mem` `5a566ab8…`）**且**换装 H1 修复件 `en7581_fp.ko` `21435a37…`
- 证据树：`$S/board18_wp12z2/`，其中 `$S=/home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod/realdevice_merge/staging/wp12`
- 依据：`$S/switch/wp12z2_h1_fix_qemu.md`（QEMU 预验证）、`$S/board17_wp12y/wp12y_board26_report.md` §5（原硬挂证据与复现步骤）、`$S/switch/wp12z_unicast_fdb_hang_rc.md`（H1 根因）
- 规范：R-01/R-03/R-05/R-06/R-07/R-10、S-4/S-5/S-6/S-8；RAM-only（无 saveenv / NAND / 装包）；零 git（R-09）

---

## 0. 结论速览

| 门 | 判定 | 一句话 |
|---|---|---|
| **G1**（banner / 模块 / 哈希 / 0 crash / write-sect / 菜单） | **PASS（33/33）** | `#140`、20 live、`en7581_fp` 板侧 sha `21435a37…`/1,211,736 B、`block_music_win` 默认 `Y`、`.mem` `5a566ab8…`、write-sect **0/0**、Lever B Music 菜单可见、真机 `switch1 MediaTek-MT7531AE` |
| **G2**（`unicast-fdb print` 不挂；**本波核心门**） | **PASS** | 命令在 1 s 内返回**空列表**（CLI 有 prompt），板子继续存活（后续 `/system resource print` 正常，uptime 39.75→41.62 s），串口在 **40.324–40.386 s 连续打出 10 条 `music-window reg 0x6020 rejected (absent on EN7581)`** ⇒ 1000 次轮询第一次读即 -EINVAL 退出 |
| **G3**（ATU 读回归，G5 等价） | **PASS（12/12 重算；原始日志 24 项逐条 PASS）** | `0x89FE sub 11` 真实命中：`port=4(lan4)`、MAC `12:83:18:64:a3:50`、`word6=0x100`、`loc=2`、动态；key-fault `-EINVAL`；回归 `0x89fa/0x89f0/0x89f1/sub9/sub4` 全 ret=0；miss 对照干净 |
| **G4**（证伪对照：关守卫应复现挂死） | **PASS（证伪成立）** | sysfs 写 `block_music_win=0`（读回 `N`）后同一命令 **76.2 s 无 prompt**、TCP22+ping 双失联、串口窗口 **0 条** reject 行、SoC 看门狗复位回 U-Boot（窗口内 `AN7581DRAMC`+第二个 `U-Boot 2025.01`） |
| **G5**（收尾） | **PASS** | 板子**断电保持**（relay `C0 01` = `c1 10`，≥32 s，ping 100% 丢包）；单飞锁 `LOCK_FREE`；`/export terse` 对 Boot #28 基线 **0/0**（2.0 s / 791 B）；write-sect **0/0**；凭据扫描 0 命中 |
| **硬挂是否闭环** | **是（有条件）** | H1 修复在真硅上把「确定性硬挂」变成「毫秒级空结果」；G4 证明根因归因正确（关守卫即复现） |

> **诚实披露（脚本缺陷）**：`b18_g2.py` / `b18_g3.py` 的**判定汇总行**有一处 Python 变量名笔误（`for v in ... if not k.startswith(...)`，`k` 未定义），在**所有检查项跑完并逐条打印 PASS 之后**才抛 `NameError`，导致这两个脚本退出码为 1、`*_result.json` 未落盘。两块证据本身完整保存在 `20_boot34_g2/`、`30_boot34_g3/`；本报告使用 `tools/b18_reparse.py` 从**同一批证据文件**重算并生成 JSON（G2 7/7、G3 12/12，均 PASS）。此为**测试脚本缺陷，非板级/模块缺陷**；不影响任何一个门的判据或数据。

---

## 1. 启动矩阵（Boot #34）

| 项 | 值 |
|---|---|
| Boot 号 | **#34**（台账 `$S/BOARD_BOOT_LEDGER.md` 续 #33） |
| 时间（UTC） | 2026-12-03 03:09:14（flight 开始）→ 03:14:13（flight 结束） |
| 镜像（TFTP） | `/srv/tftp/xg-md/xg-md-fwdfast-p0-wp12z2-mem.itb`，sha256 **`ce8c409500c37f799be433ae2921ff2cb337554877113e6f3120cd5cd580da3d`**，**127,341,147 B** |
| TFTP 实传字节 | `EV tftp_bytes=127341147`（与磁盘一致） |
| initrd | `$S/board18_wp12z2/build/initrd-fp-p0-wp12z2-mem-fixed.cpio`，sha256 `84b0f599…64ec`，110,104,932 B，1,567 entries，**仅 1 个成员差异**（`ros/en7581_fp.ko`：`09cd90f9…`/1,195,120 → `21435a37…`/1,211,736）；`.mem` 保持 `5a566ab8…`；tail 保留；archive delta +16,616 B |
| 修复模块 | `$S/switch/wp12_pre_c8c3_en7581_fp.ko` = **`21435a37f0af8296b45a50d3b1a3ba270e2de464d9621ccef143a0c3b7cae2d0`**，1,211,736 B（post-fix，**未重建**，直接取用 QEMU 预验证件） |
| 内核 | `Image.gz` `14d27265…e92e73`（#140，未改）；DTB `xg-md-fp-p0-wp9dbg.dtb` `61c47d1d…` | 
| 布局 | `b18_layout_check.py`：6 对区间全 OK；FIT-end→fdt 余量 **2,682,277 B (2.56 MiB)** > 1.5 MiB；`RESULT: PASS` |
| 断电保持 | `EV power_off_hold=32s console_bytes_during_off=0`（≥30 s） |
| relay 身份 | `EV relay_C001 ... hex=c110…`（断电态 `c1 10`；`c1` 前缀符合 R-06） |
| PHY10 workaround | `phy10_readback_bmcr_ok=1 pmsr_link_down_ok=1` |
| 串口日志 | `/home/free/real/wp11/wp12y-boot34-h1.log`，89,896 B，sha256 `78e5d501bcbfe931dc90e3d07672122de23f3bc02193318c91d6dbe5e7773fd9`；固化副本 `10_boot34_g1/serial_boot34_copy.log`、`90_cleanup/serial_boot34_final.log` |

### 1.1 镜像构建（可复现）

```sh
# 1) 以 wp12y -mem initrd（旧模块 09cd90f9 + 补丁 .mem 5a566ab8）为基座，
#    仅替换 ros/en7581_fp.ko 为 H1 修复件
python3 $S/board18_wp12z2/build/b18_patch_initrd.py \
  /home/free/xg-ros/build/initrd-fp-p0-wp12y-mem.cpio \
  $S/board18_wp12z2/build/initrd-fp-p0-wp12z2-mem-fixed.cpio \
  ros/en7581_fp.ko $S/switch/wp12_pre_c8c3_en7581_fp.ko
#    target=ros/en7581_fp.ko old_size=1195120 new_size=1211736
#    entries=1567 changed_entries=1 tail_preserved=1

# 2) 独立校验（成员序列/非目标成员字节一致/tail）
python3 $S/board18_wp12z2/build/b18_verify_initrd.py <base.cpio> <new.cpio> out.txt

# 3) ITS（kernel/fdt/ramdisk 三段布局与 wp12y 完全一致）
mkimage -f $S/board18_wp12z2/build/xg-md-fwdfast-p0-wp12z2-mem.its \
        $S/board18_wp12z2/build/xg-md-fwdfast-p0-wp12z2-mem.itb

# 4) 布局门
python3 $S/board18_wp12z2/build/b18_layout_check.py <itb> <initrd>
```

### 1.2 启动命令（容器内）

`/home/free/real/wp11/run_wp12z2_boot34_h1.sh` → `wp12y_boot27.pl`：
`WP12I_ITB=xg-md/xg-md-fwdfast-p0-wp12z2-mem.itb WP12I_POWER_OFF=32 WP12I_POST=420 WP12I_DRAIN_CR=1`。
bootargs 与 wp12y 完全一致（`ros.insmod` 18 模块清单、`ros.dbgsh=2222`、`sysrq_always_enabled=1 panic=0 panic_on_warn=0`）。

---

## 2. G1 判定（PASS，33/33）

证据：`10_boot34_g1/result.json`；串口副本 `10_boot34_g1/serial_boot34_copy.log`。

### 2.1 启动身份

| 检查 | 结果 |
|---|---|
| `banner_kernel_140` | `Linux version 6.18.60 … #140 SMP Wed Dec  2 03:41:53 CST 2026` |
| `serial_starting_kernel_once` | 1（整轮串口仅一次 `Starting kernel`，见 §5 G4 说明：G4 复位回 U-Boot 但未再启动内核） |
| `serial_no_unknown_symbol` / `no_enoexec` | 0 / 0 |
| `serial_no_oops_panic_bug` / `no_unable_handle` / `no_oom` | 0 / 0 / 0 |
| `compat_kernel_140` | `uname -a` = 6.18.60 #140 |
| `ev_tftp_bytes_wp12z2` | 127,341,147（= FIT 实长） |
| `ev_power_off_hold_ge_30` | 32 s，断电期间串口 0 字节 |
| `ev_phy10_readback` | BMCR + PMSR 均符合预期 |

### 2.2 模块（20 live / 0 missing）

`10_boot34_g1/proc_modules.txt`：`packet_hook`、`phy_helper`、`switch`、`air_en8811h`、`en7581_fp`、`xt_misc`、`cls_linear`、`cls_fw`、`ebtables`、`ebtable_filter`、`ebtable_nat`、`portinfo`（注册名 `portinfo_eth5`）、`ipip`、`sit`、`ip6_tunnel`、`ip6_gre`、`sch_htb`、`imq`，加 `roscompat` 与别名 ⇒ `modules_insmod_all_live` PASS、`modules_live_count_ge_19` PASS。
依赖链正确：`en7581_fp 94208 0 - Live`、`switch 65536 1 en7581_fp, Live`、`phy_helper 86016 2 en7581_fp,switch, Live`（`10_boot34_g1/en7581_fp_identity.txt`）。

### 2.3 模块与数据文件身份（板侧）

```
~ # 21435a37f0af8296b45a50d3b1a3ba270e2de464d9621ccef143a0c3b7cae2d0  /ros/en7581_fp.ko
-rw-rw-r--    1 root     root       1211736 Jan  1  1970 /ros/en7581_fp.ko
Y                     <-- /sys/module/en7581_fp/parameters/block_music_win
PARAM_END
~ # 5a566ab8d959db12f317ed55a3b80462d2e18b94ac044a50f45b2b7619200b13  /ros/nova/lib/console/1073741824.mem
-rwxr-xr-x    1 root     root       2162712 Jan  1  1970 /ros/nova/lib/console/1073741824.mem
```

⇒ `en7581_fp_sha_21435a37` PASS、`en7581_fp_size_1211736` PASS、`block_music_win_param_present` PASS、`block_music_win_default_Y` PASS（修复默认生效）、`console_mem_sha_5a566ab8` PASS。

### 2.4 内核日志与写计数

- `dmesg_en7581_fp_loaded`：`[    7.762680] en7581_fp: loaded (switch_type id 51)`；
- `dmesg_switch0_ready`：`[    7.752306] en7581_fp … en7581_fp ready: switch0 id=51 variant=39 ports=3 CPU port GSW6 -> GDM1`；
- `dmesg_no_crash`：`crash_lines` = 0（唯一既有 WARNING 仍为 `packet_hook` 的 `dev_add_pack+0x104`，历史各波次基线同款）；
- **`write_sect_zero`：`write-sect-since-reboot: 0` / `write-sect-total: 0`**（`10_boot34_g1/resource_boot.txt`）；
- `real_switch1_present`：`/interface ethernet switch print` = `0 switch1  MediaTek-MT7531AE`；
- `leverB_music_menu_reachable`：`/interface ethernet switch acl print` 返回空且**无 `bad command name`**（Lever B `.mem` 生效）。

---

## 3. G2 判定（PASS —— 本波核心门：硬挂不再发生）

证据：`20_boot34_g2/`（`g2_result.json` 由 `tools/b18_reparse.py` 从下列原始证据重算，7 项 + 汇总 = 8/8 PASS；原始逐条打印另见 `logs/g2_20261203_110914.log`）。

### 3.1 CLI 时序（触发 → 返回 → 存活）

| 时刻/指标 | 值 |
|---|---|
| 触发前 uptime | `39.75 s`（`20_boot34_g2/uptime_pre.txt`） |
| `unicast-fdb print` **耗时** | **秒级返回**（bounded 90 s 上限内；`uptime_pre` 39.75 → `uptime_after` 41.62，**整个触发+后续命令合计 1.87 s**） |
| 返回内容 | **空**（`unicast_fdb_print.txt` 长度 1 B，即空行） |
| 触发后 uptime | `41.62 s`（`uptime_after.txt`，+1.87 s） |
| 触发后同会话命令 | `/system resource print` **正常返回**（`followup_resource.txt`：`uptime: 41s / version: 7.26beta7 / free-memory: 231.0MiB / cpu-count: 4`） |
| TCP/22 + ping | 触发后 1 s 采样 **均通** |

对比 Boot #31/#33（旧件 + 同一 `.mem`）：同一命令 **21 s / 66 s 无 prompt → 板子失联 → 串口全静默 → 看门狗复位**。**本波不再复现。**

### 3.2 串口行为级证据（H1 修复路径命中）

`20_boot34_g2/serial_window_g2.log`（摘录，原文带 `\r`）：

```
[   40.324704] en7581_fp: music-window reg 0x6020 rejected (absent on EN7581)
[   40.331608] en7581_fp: music-window reg 0x6020 rejected (absent on EN7581)
[   40.338498] en7581_fp: music-window reg 0x6020 rejected (absent on EN7581)
[   40.345382] en7581_fp: music-window reg 0x6020 rejected (absent on EN7581)
[   40.352257] en7581_fp: music-window reg 0x6020 rejected (absent on EN7581)
[   40.359140] en7581_fp: music-window reg 0x6020 rejected (absent on EN7581)
[   40.366037] en7581_fp: music-window reg 0x6020 rejected (absent on EN7581)
[   40.372907] en7581_fp: music-window reg 0x6020 rejected (absent on EN7581)
[   40.379861] en7581_fp: music-window reg 0x6020 rejected (absent on EN7581)
[   40.386743] en7581_fp: music-window reg 0x6020 rejected (absent on EN7581)
```

判读（与 `wp12z2_h1_fix_qemu.md` §1 的预期事件链逐项对应）：

1. 10 条 reject 行集中在 **62 ms** 内 ⇒ `FUN_000604e0(sw,0x6020,0x1f)` 的 1000 次轮询**每次读都立即 -EINVAL**（不是 1000 次慢轮询，也不是一次都不发生）；`pr_info_ratelimited` 限速在 62 ms 窗口内仍逐条输出，说明轮询本身极快退出。
2. 随后**无** `0x6024/0x6028/0x602c` 读（守卫让 `FUN_00060384` 每次返回 `0xffffffff`，`uVar2 & 0x4000000` 非零 ⇒ `FUN_00078ac0` 立即 `return`，不再进入条目读取与 re-arm 循环）。
3. 全程 **0 条** crash/oops/panic/BUG；`g2_no_crash_dmesg` 亦 PASS（`20_boot34_g2/dmesg_after.txt`）。

### 3.3 与 QEMU 预验证的对应

| QEMU（wp12z2） | 真机 Boot #34 |
|---|---|
| `b1 0x89f9 0x6020 <- 0x98003fff ret=0 music_delta=1` | 串口 `0x6020 rejected` 行 ×10 |
| `b2/b3 0x89f8 0x6020/24/28/2c desc=ffffffea(-EINVAL)` | reject 后无后续读，`unicast-fdb print` 空结果 |
| Lever B 场景 `unicast-fdb print` 空输出不卡 | **真机同样空输出不卡，且不退化为看门狗复位** |

---

## 4. G3 判定（PASS —— ATU 读回归未被守卫误伤）

证据：`30_boot34_g3/`（`g3_result.json` 由 `tools/b18_reparse.py` 重算，12 项 + 汇总 = 13/13 PASS；原始打印见 `logs/g3_20261203_110914.log`，24 项 PASS）。

### 4.1 真实 ATU 命中（sub-11 映射路径）

播种：`wp12y_learn eth4 1`（官方 surface `0x89FE sub 8`，清 `PSC.SA_DIS`；`learn_on.txt` ret=0）→ `/ping 192.168.50.112 count=5` 收到 5/5（`seed_ping.txt`）→ 服务器 `ens18` MAC = `12:83:18:64:a3:50`（与 Boot #28 G5 的 SEED_MAC 相同）。

```
wp12y_atu: query cmd=0x89fa sub=0 arg=00000000 ret=0 errno=0 desc=00000001 00000000
wp12y_atu: query cmd=0x89f0 sub=0 arg=00000000 ret=0 errno=0 desc=00000027 00000000
wp12y_atu: query cmd=0x89f1 sub=0 arg=00000000 ret=0 errno=0 desc=00000000 00000000
wp12y_atu: query cmd=0x89fe sub=9 arg=0000012c ret=0 errno=0 desc=00000009 0000012c
wp12y_atu: query cmd=0x89fe sub=4 arg=00000064 ret=0 errno=0 desc=00000004 00000064
wp12y_atu: keyfault ret=-1 errno=22 (Invalid argument)
wp12y_atu: keyfault_verdict=PASS_SLOT_TAKEN
wp12y_atu: mapped flags=1 vid=1 mac=12:83:18:64:a3:50 ret=0 errno=0 desc=0000000b …
wp12y_atu: verdict=ATU_HIT
```

`decoded_any.txt`：

```json
{"port": 4, "mac01": "1283", "mac23": "1864", "static": 0,
 "word6": 256, "loc": 2, "mac45": "a350"}
```

判读：`port=4` = lan4（管理口/学习口）、MAC 低 4 字节 `1283/1864`、`word6=0x100`、`loc=2`（动态）、`static=0` —— 与 Boot #28 G5 的判定逐字段一致。key-fault `-EINVAL` 证明 `fdb_get` 槽被冻结核心取用；回归 5 条全 `ret=0`；miss 对照（`02:ff:ff:ff:ff:fe`）无 `ATU_HIT`。

### 4.2 守卫边界自证

ATU 窗口为 `0x600–0x60c`（0x600 段），不在 `gsw_valid_off()` 新加的 `0x6000–0x60ff` 拒绝段内；真机 sub-11 命中 + `0x89fa/0x89f0/0x89f1` 全 ret=0，**行为级证明合法窗口零误伤**。

### 4.3 host 表（旁证）

`30_boot34_g3/host_print.txt`：9 条 `D switch1 … lan4 … VLAN-ID 0` 动态项，含 `12:83:18:64:A3:50`（本波播种条目），另有服务器侧其它邻居。官方 `net` 只打印 switchdev 已知 host，此项仅作观测，不作 G3 判据。

---

## 5. G4 判定（PASS —— 证伪对照成立）

证据：`40_boot34_g4/`（`g4_result.json`、`serial_window_g4.log`）。

### 5.1 参数控制（未重载模块，运行期 sysfs 切换）

`block_music_win` 为 `bool, 0644` ⇒ 运行期可写，**无需 rmmod/insmod**：

```
~ # echo 0 > /sys/module/en7581_fp/parameters/block_music_win; echo WRITE_RC=$?
WRITE_RC=0
N            <-- 读回 N
PARAM_END
```

`switch1` pre-trigger 仍在（`switch_print_pre_trigger.txt` = `0 switch1  MediaTek-MT7531AE`），排除「重载导致 switch 消失」的干扰。

### 5.2 触发结果（与 Boot #31/#33 同型）

| 观测 | 值 |
|---|---|
| `unicast-fdb print` | **76.15 s 无 prompt**（bounded 70 s 超时 + 会话重试；`err=timeout waiting for prompt`） |
| TCP/22 | **False** |
| ping | **False**（0/3） |
| 串口窗口 `music-window` 行 | **0 条**（守卫关闭 ⇒ 原样下发 `0x6020`） |
| 串口窗口结尾 | `AN7581DRAMC V0.9` + 第二个 `U-Boot 2025.01` banner + `AN758X>`（**SoC 看门狗复位**），窗口内无 oops/panic/BUG |

⇒ 关闭守卫即**确定性复现** H1 硬挂（与 Boot #33 的「串口全静默 + 看门狗复位回 U-Boot」完全同型）。**证伪成立：挂死根因确为 `0x6000–0x60ff` 窗口裸访问，修复对因。**

### 5.3 复位副作用与安全

- G4 复位后板子停在 U-Boot（未再启动内核）；flight 的 `b18_cleanup.py` 随即 `D0 01` 断电并保持 ≥32 s。
- 整轮串口 `Starting kernel` 仍为 **1 次**（G4 的复位只到 U-Boot），`U-Boot 2025.01` 共 2 次（正常启动 1 次 + G4 看门狗复位 1 次），符合预期，无第三次重试（未超过「最多两次」的自限）。

---

## 6. G5 收尾与清理证明

### 6.1 断电与身份

`90_cleanup/`：
- `relay_off.txt`：`action=off wrote=2 len=13 hex=c1100000000100000000000000`；
- 断电保持 `power_off_hold_ge_30` = PASS（≥32 s）；
- `relay_query_after_off.txt`：`c1 10 …` ⇒ **断电态确认**；
- `ping_after_off.txt`：`3 packets transmitted, 0 received, +3 errors, 100% packet loss`；
- `cleanup_verify.json`（flight 退出后复核）：`no_driver_in_container` / `no_flight_process` / `flock_free_after_flight_exit` / `relay_powered_off` / `ping_100pct_loss` **全 PASS**。

> 说明：flight 内的 `b18_cleanup.py` 有 3 条 FAIL（`driver_stopped`/`container_driver_stopped`/`lock_free_after`），原因是它与 flight 共享进程组与 flock（`exec 9>…; flock -n 9`），`pgrep` 命中自身命令行、`flock -n` 探测被**同一进程持有的 fd 9** 挡下。flight 退出后独立复核（上文 `cleanup_verify.json`）确认驱动已停、锁已释放、板已断电——**真实终态正确，3 条 FAIL 为脚本自检口径缺陷**。

### 6.2 写计数与 export diff

| 项 | 值 | 证据 |
|---|---|---|
| `write-sect-since-reboot` / `write-sect-total` | **0 / 0**（G1 与 pre-G4 两次采集） | `10_boot34_g1/resource_boot.txt`、`90_cleanup/resource_final.txt` |
| `/export terse` | **成功**，2.0 s / 791 B（**该镜像上此前会挂的路径，本波正常完成**） | `90_cleanup/export_final.txt` |
| export diff vs Boot #28 基线 | **0 增 0 删**（`0/0`） | `90_cleanup/export_diff.txt` |
| write-sect 终态 | 断电前最后采集仍 **0/0** | `90_cleanup/resource_final.txt` |

> `/export terse` 在 Boot #26/#27/#29 上曾与板子失联同时出现；本波在 H1 修复件上完整返回且与基线 0/0，属额外收益（`#error exporting "/tool/traffic-generator" (timeout)` 为官方既有的 60 s 超时行为，基线同款）。

### 6.3 测试对象清理

- 板侧仅上传过两个只读/学习探针（`/tmp/wp12y_atu`、`/tmp/wp12y_learn`），**G3 末尾已 `rm -f`**（`30_boot34_g3/probe_cleanup.txt`：`No such file`）。
- 全程**未**创建 Music ACL/egress 条目（`90_cleanup/hygiene_acl_empty` PASS；`unicast_fdb` 空）。
- G4 的 sysfs 参数修改随断电/RAM 消失，无需回滚；`.mem` 与模块均为镜像内件，NAND 零写入。
- 凭据扫描：`board18_wp12z2/` 全树 **0 命中**（`grep -rE 'sshpass +-p|SSHPASS *=|password *=|-p +1 +ssh'`；见 `SHA256SUMS.board18` 旁的 `credscan` 输出）。

---

## 7. 关键 CLI transcript（原始摘录）

### 7.1 G2 触发（`logs/g2_20261203_110914.log` → `20_boot34_g2/`）

```
external_lock_held                                   PASS
board_reachable_pre                                  PASS
cli_connected                                        PASS
g2_unicast_fdb_returned                              PASS
g2_unicast_fdb_graceful_empty_or_list                PASS
g2_board_alive_after                                 PASS
g2_cli_responsive_after                              PASS
g2_music_window_rejected_in_serial                   PASS
g2_rejected_0x6020_0x602c                            PASS
g2_no_crash_serial                                   PASS
g2_no_crash_dmesg                                    PASS
g2_dmesg_has_reject                                  PASS
Traceback (most recent call last):
  ... NameError: name 'k' is not defined   <-- 汇总行笔误，见 §0 备注
```

后续同会话 `followup_resource.txt`：

```
                   uptime: 41s
                  version: 7.26beta7
               build-time: 2026-11-19 12:13:35
              free-memory: 231.0MiB
             total-memory: 512.0MiB
                      cpu: ARM64
                cpu-count: 4
                 cpu-load: 2%
```

### 7.2 板侧身份（`10_boot34_g1/en7581_fp_identity.txt`）

```
~ # 21435a37f0af8296b45a50d3b1a3ba270e2de464d9621ccef143a0c3b7cae2d0  /ros/en7581_fp.ko
-rw-rw-r--    1 root     root       1211736 Jan  1  1970 /ros/en7581_fp.ko
Y

PARAM_END
en7581_fp 94208 0 - Live 0xffffffc07a90a000 (O)
switch 65536 1 en7581_fp, Live 0xffffffc07a8e1000 (O)
phy_helper 86016 2 en7581_fp,switch, Live 0xffffffc07a8c3000 (O)
```

### 7.3 G4 参数与触发（`40_boot34_g4/`）

```
~ # WRITE_RC=0
N

PARAM_END
...
Columns: NAME, TYPE
# NAME     TYPE
0 switch1  MediaTek-MT7531AE
...
unicast-fdb print -> dt=76.15s len=0 err=timeout waiting for prompt …
```

---

## 8. 硬挂闭环判定

| 问题 | 结论 | 依据 |
|---|---|---|
| H1 修复是否消除 `unicast-fdb print` 硬挂？ | **是** | G2：<1 s 返回空列表、板子存活、串口 10 条 reject、无 crash |
| 根因归因是否正确？ | **是** | G4：`block_music_win=0` 后 76 s 无 prompt、双失联、0 reject、看门狗复位回 U-Boot（与 #33 同型） |
| 是否误伤合法寄存器窗口？ | **否** | G3：sub-11 真实 ATU 命中 + 5 条回归全 ret=0 + ATU 窗口 `0x600–0x60c` 不在拒绝段 |
| `.mem` Lever B 路径是否可用？ | **是（菜单 + print）** | G1 `acl print` 可解析；G2 `unicast-fdb print` 空结果；`-mem` 下 `/export terse` 与 S1 均正常 |
| 是否引入新问题？ | **否（本轮范围内）** | 0 unknown symbol / 0 enoexec / 0 oops / 0 panic / 0 OOM；write-sect 0/0；export 0/0 |

**残留/边界（如实登记）**：
1. Music **数据面**（`acl add`/`egress-vlan-tag add` 真正落到芯片槽）仍需 S-9 后端与 `switch_nl.c` 的 S-1 修订；本波只验证存储同步/打印路径（H1 所在路径），未重复 Boot #31 的 add 实验。
2. `block_music_win` 为运行期可写参数（`0644`），误写 0 会恢复裸下发并可能挂死；建议后续在正式交付镜像里改为只读（`0444`）或在 init 后锁定（记录为**建议/待证**，本波未改代码）。
3. QEMU 不能复现 0x6020 窗口（无 GSW），本波的真机 G2/G4 是**唯一的硬件级反证/正证**，与 `wp12z2_h1_fix_qemu.md` §4.e-1 的限定一致。

---

## 9. 交付物与自校验

- 本报告：`$S/board18_wp12z2/wp12z2_board34_report.md`
- 构建件：`build/`（`xg-md-fwdfast-p0-wp12z2-mem.its`、`.itb`、`initrd-fp-p0-wp12z2-mem-fixed.cpio`、patch/verify/layout 脚本与日志）
- 证据：`00_preflight/`、`10_boot34_g1/`、`20_boot34_g2/`、`30_boot34_g3/`、`40_boot34_g4/`、`90_cleanup/`
- 日志：`logs/`（flight、boot_driver、preflight、g1/g2/g3/export/g4/cleanup）
- 工具：`tools/`（`b18_*.py`、`b18_flight.sh`、`wp12y_atu_stripped`、`wp12y_learn_stripped`、`wp12v_ioctl`）
- 校验和：`SHA256SUMS.board18`（自校验 `sha256sum -c` 全 OK；生成时间与本报告写盘时间见清单尾部）

### 9.1 关键哈希

| 对象 | sha256 | 大小 |
|---|---|---|
| FIT `xg-md-fwdfast-p0-wp12z2-mem.itb` | `ce8c409500c37f799be433ae2921ff2cb337554877113e6f3120cd5cd580da3d` | 127,341,147 |
| initrd `initrd-fp-p0-wp12z2-mem-fixed.cpio` | `84b0f599bf82bf00f5678973b014fd4edd821ce48144d3e15e547b3dd38864ec` | 110,104,932 |
| `en7581_fp.ko`（修复件，未重建） | `21435a37f0af8296b45a50d3b1a3ba270e2de464d9621ccef143a0c3b7cae2d0` | 1,211,736 |
| Lever B `.mem` | `5a566ab8d959db12f317ed55a3b80462d2e18b94ac044a50f45b2f7619200b13` | 2,162,712 |
| 串口 `wp12y-boot34-h1.log` | `78e5d501bcbfe931dc90e3d07672122de23f3bc02193318c91d6dbe5e7773fd9` | 89,896 |
| `en7581_gsw.c`（修复源） | `fdfeac306ad895c45243273f7025abac8e64f08bd726470b066d213bfa18c485` | 65,152 |
| 冻结 `switch.ko`（未动） | `1803b466370e3d70134b4cf26cbedaf5c95a6a6b1bf9483063de8c1c8b028071` | 549,176 |
| `$K/Module.symvers`（未动） | `8d6da9db5ce4ff59b5532d0db282842a2d023a1846e6c8a7a08d148c90476b7f` | 567,990 |

### 9.2 规则合规

- **RAM-only**：无 `saveenv`、无 NAND/UBI 写、无装包；`write-sect` 两次采集均 0/0。
- **R-03/R-04**：冻结 `switch.ko` 未动（哈希同基线）；Marvell 零接触。
- **R-05/PON R1–R10**：官方 ELF/库零改；`.mem` 使用既有 S-8 预构建件（本波未再改）；CLI 验收全部走官方 SSH 交互式会话；凭据仅进程内派生。
- **R-06**：单飞锁全程持有；relay `C0 01` 身份先验（`c1` 前缀）；断电 32 s；逐次台账。
- **R-09**：零 git commit/push。
- **R-10**：每个判定附哈希/日志/串口行；负结果（G4 复位、脚本笔误）同样留证。

---

## 10. 异常与教训（留证）

1. **`b18_g2.py` / `b18_g3.py` 汇总行 `NameError: k`**：所有检查项已跑完并打印 PASS 后才崩，`*_result.json` 缺失；已由 `tools/b18_reparse.py` 从同一批证据重算（G2 7/7、G3 12/12）。修复后的脚本已上传（`tools/b18_g2.py`、`b18_g3.py`），本波未重跑（无必要，且避免额外 boot）。
2. **`b18_cleanup.py` 的 3 条自检 FAIL**：与 flight 共享 flock/进程组导致自检口径失真；flight 退出后的独立复核（`90_cleanup/cleanup_verify.json`）全 PASS。后续脚本应把「锁释放证明」放在 flight 退出后单独执行（已在本波补做）。
3. **G4 使板子经看门狗复位到 U-Boot**：属证伪实验的预期结果，非事故；复位后串口无 oops/panic（与 Boot #33 同型），断电流程按 R-06 执行。
4. **`/export terse` 在本镜像上恢复正常**（此前 Boot #26/#27/#29 会失联）：本波 2.0 s / 791 B / 0/0；推测与 H1 修复消除了 `0x6020` 路径上的潜在长延迟有关（**假设/待证**，未做专项归因）。

---

（完）
