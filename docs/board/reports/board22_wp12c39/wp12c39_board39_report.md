# WP12c39 真机执行报告（Boot #39：官方对齐 bonding.ko 上板；C19 分支探针；G5' 硬挂阻断）

- 角色：板级波次 agent（Boot #39；本波唯一持板）
- 日期：2026-12-03（UTC 18:10–18:38 / CST 次日 02:10–02:38）
- 平台：Nokia XG-040G-MD（Airoha EN7581），官方 RouterOS 7.26beta7 用户态 + 我方内核 `6.18.60 #140 SMP`
- 镜像：Boot #38 最终并集 `-mem` 镜像，**仅替换 initrd 内 1 个成员**：
  `ros/lib/modules/6.18.60/kernel/drivers/net/bonding/bonding.ko`
  `f52ec640…/1,275,648 B` → **`6b806fa7…/1,280,080 B`**（wp12c19r S-1 对齐件，QEMU 已验证）
- 证据树：`$S/board22_wp12c39/`，`$S=/home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod/realdevice_merge/staging/wp12`
- 规范：R-01/R-05/R-06/R-07/R-09/R-10、S-1/S-3/S-4/S-5；RAM-only；零 git

---

## 0. 结论速览

| 门 | 判定 | 一句话 |
|---|---|---|
| **G0** 协议 | **PASS 24/24** | 外部单飞锁持有；板卡断电（ping 100% 丢包）；relay `C0 01`→`c1 10`（13 B）；TFTP 实传 **127,482,807 B**（=FIT 大小）；PHY10 规避回读 OK |
| **G1** 基线健康 | **PASS 61/61** | `#140`；板侧 `en7581_fp.ko`=`ed6d7b80…`/1,348,800、`switch.ko`=`678f0e0d…`/549,336；**6.18.60 `bonding.ko`=`6b806fa7…`/1,280,080**；**5.6.3 官方 `bonding.ko` 未动=`a316a3a9…`/164,416**；8 参数正确；`LAG ready (group 0 pair 3+4, notifier up)`；`.mem`=`5a566ab8…`；write-sect **0/0**；0 crash |
| **G2** 官方奇偶回归 | **PASS 36/36** | `unicast-fdb print` 0.16 s 空；五打印正常；`0x89FE sub-11` 命中 lan4/`12:83:18:64:a3:50`；`wp12v_ioctl` rc=0；export 对 #28 **0/0**；20 条 `0x6020/0x6040` reject；0 crash |
| **P0** 探针对照 | **PASS** | `0x10e0`=`0x118`、`0x7ffc`=`0x75300000`、`0x1240`=`0`；`0x100–0x120` 九项全 `0`（复现 #38） |
| **P1** W2 写/读回 | **完成（非 A）** | 6 次写全部 `errno=0`；6 次读回全 `0x00000000` → **分支 A 不成立** |
| **P2** lan2 SA 学习 | **SKIPPED（有记录）** | 无外部 lan2 帧源：lab peer 仅在 ether3（GDM4），lan2↔lan3 为物理短接线（#10/#4 拓扑证据） |
| **P4** `r 0x00` | **记录** | `ret=6 errno=0 new_read=1`，值 `0x00000000` → **无鉴别力**（非 sentinel） |
| **分支判定** | **C（PROPOSED）** | P1 全零 + P2 不可执行；B/C 歧义已记录；C19 重新定位声明见 §10（**待用户裁定，不静默采纳**） |
| **G5'** C19 官方建链 | **FAIL（硬挂，安全停）** | 官方 CLI 以 lan3 建 bond 成功、`LAG member 3 present`；经官方 `set slaves=lan3,lan4` 加入管理口 lan4 后，`dev_close(lan4)` 瞬间内核硬挂：**无 `eth4: bond add`、无 `LAG group 0 enabled`、无 `LAG group 0 disabled`**；串口 18:22:33Z 后静默；管理 100% 丢包；断电恢复 |
| **G6** 收尾 | **PASS（最后一轮 live）** | 探针轮 live 清理：对象 0 残留、write-sect **0/0**、export 对 #28 **0/0**、relay `c1 10` 断电 ≥32 s、ping 100% 丢包；硬挂轮的 live 清理不可得（已如实登记，见 §8/§9） |
| **终态** | **板子断电** | relay `c1 10`；ping 100% 丢包；单飞锁释放；`Module.symvers`=`8d6da9db…` 不变；零 git；零构建 |

> **总判**：**G0/G1/G2/P0/P1/P4 与探针轮 G6 成立**；**G5' 因真硅硬挂而 FAIL**。本波既证明了官方对齐 `bonding.ko` 能通过官方奇偶回归（G2 36/36），也首次暴露了“**在活动管理口上执行 up 从设备的 bond_enslave**”会硬挂的新阻断项。**C19 的硬件 LAG 仍不可用**（P1 读回全零），且**软件 LAG 的官方建链路径在该板上尚不安全**，需先做 REA/QEMU 差分定位。

---

## 1. 镜像与成员证明

| 项 | 值 |
|---|---|
| FIT | `/srv/tftp/xg-md/xg-md-fwdfast-p0-wp12c39-mem.itb`，sha256 **`606301b262acdc4fb582837574d3cb37627f3eefec8efe011e1c5f782a1c8ef7`**，**127,482,807 B**（服务器双份与 U-Boot `tftp_bytes` 三方同值） |
| initrd | `$S/board22_wp12c39/build/initrd-fp-p0-wp12c39-mem.cpio`，sha256 **`21434cc4cac74f3c5c0e87176002e391da8a62451996883ae490a906385eff7f`**，110,246,588 B，1,567 成员 |
| 源基座 | Boot #38 initrd `7bf2edfe…`/110,242,156 B；Boot #38 FIT `d0a31489…`/127,478,375 B |
| 成员替换 | `b18_patch_initrd.py`：唯一目标 `ros/lib/modules/6.18.60/.../bonding.ko`，`old=1,275,648 new=1,280,080`，`entries=1567 changed_entries=1 tail_preserved=1` |
| 独立校验 | `b18_verify_initrd.py`：`DIFF_MEMBERS=1`，仅 bonding.ko；`KEY ros/en7581_fp.ko dst_sha=ed6d7b80…/1,348,800`；`KEY ros/nova/.../1073741824.mem=5a566ab8…/2,162,712`；`TAIL_PRESERVED=1` |
| FIT 成员 | kernel `14d27265…`（17,210,138 B）**与 #38 逐字节相同**；fdt `61c47d1d…`（24,281 B）**逐字节相同**；ramdisk 不同且等于新 initrd `21434cc4…` |
| 布局门 | `RESULT: PASS`（4 区 6 对区间 OK；FIT 源尾→fdt load 2,540,617 B > 1.5 MiB） |
| ITS | `9b49b33c…`（仅 description 与 ramdisk 路径相对 #38 改变） |
| 官方 5.6.3 成员 | **未替换**（任务红线）：initrd 内 `ros/lib/modules/5.6.3/.../bonding.ko`=`a316a3a9…`/164,416 B，板侧复核同值 |

---

## 2. 启动轮次

| 轮次 | UTC | 结果 | 性质 |
|---|---|---|---|
| **#39-1** | 18:10:35 → 18:12 | G1 60/61，仅 `bonding_536_size_164416` FAIL | **脚本谓词缺陷**：命令只对 5.6.3 件做了 sha256、未 `ls -l`，尺寸字符串从未打印；板侧事实全对（6b806fa7/1280080、a316a3a9/164416、LAG ready）。stop 规则自动清理断电（24/24 PASS） |
| **#39-2** | 18:17:56 → 18:27:49 | G1 61/61 PASS、G2 36/36 PASS、探针脚本崩溃、**G5' 硬挂** | G5 前置与建链前检查全 PASS；bond 以 lan3 建立；加 lan4 时管理口 `dev_close` 后内核硬挂；进程按精确 PID 停止，cleanup 断电 |
| **#39-3** | 18:30:09 → 18:33:26 | G1 PASS、G2 PASS、P1 中途脚本崩溃 | **探针字典键缺陷**：首项 PTC 写/读回完成后 `res["writes"]["ptc"]` KeyError；`finally` 已把 `probe_write_enable` 恢复 N；cleanup live 全 PASS（export 0/0、write-sect 0/0） |
| **#39-4** | 18:34:57 → 18:37:38 | 探针 P0/P1/P2/P4 全部完成；**终局 NameError** | 探针走到分支判定后，最终 all() 使用未定义变量 `k` 崩溃（未写 JSON）；原始逐访问文件完整，**reparse 重建** `probes_result.json`（R-10 记录）；cleanup live 全 PASS |

四轮串口证据均保存；#39-2 的硬挂现场串口为关键证据（§7）。

---

## 3. G0 协议门（PASS 24/24）

- 外部持久 flock holder（PID 2704797，`nohup flock … sleep 86400`）持有全程；飞行脚本只校验不重复加锁。
- 板卡断电：`ping -c 2` → 100% 丢包；relay `C0 01` → `c1 10 00…`（13 B，断电态）。
- TFTP：U-Boot 实传 `tftp_bytes=127482807`，与服务器 FIT 哈希/尺寸双份一致。
- PHY10 规避：`bmcr_ok=1 pmsr_link_down_ok=1`；断电保持 32 s，窗口内串口 0 字节。
- 无竞争驱动（`xgser` 内无 `wp12y_boot`/`b11_boot`/`b39_boot` 进程）。

---

## 4. G1 基线健康（PASS 61/61；#39-3 轮）

| 检查组 | 结果 |
|---|---|
| banner / compat | `Linux version 6.18.60 … #140 SMP`；`compat_kernel_140` |
| 模块 | 18 个目标模块全 Live；依赖序 `packet_hook > xt_misc` 且 `packet_hook > phy_helper > switch > en7581_fp`；`air_en8811h > en7581_fp` |
| 板侧 ko | `en7581_fp.ko`=`ed6d7b80…`/1,348,800；`switch.ko`=`678f0e0d…`/549,336；**6.18.60 bonding.ko=`6b806fa7…`/1,280,080**；**5.6.3 bonding.ko=`a316a3a9…`/164,416** |
| 参数 | `block_music_win=Y`(0444)、`probe_write_enable=N`(0644)、`probe_radius=Y`、`block_aclq_win=Y`(0444)、`block_qos_win=Y`(0444)、`lag_enable=Y`、`lag_port_a=3`、`lag_port_b=4` |
| `.mem` | `5a566ab8…`/2,162,712 |
| debugfs | `en7581_gsw/{atu,matrix,probe,vtu}` 全在 |
| dmesg | `loaded (switch_type id 51)`、`ready: switch0 id=51 variant=39`、**`LAG ready (group 0 pair 3+4, notifier up)`**；0 crash |
| CLI | 7.26beta7；`switch1 MediaTek-MT7531AE`；lan2/3/4；无桥、无 bond；write-sect **0/0** |
| 串口 | 单次 `Starting kernel`；0 unknown symbol/ENOEXEC/oops/panic/OOM |

> 口径说明（R-10）：任务书的加载顺序写作 packet_hook→xt_misc→phy_helper→switch→en7581_fp，内核 cmdline 实际为 `packet_hook,phy_helper,switch,air_en8811h,en7581_fp,xt_misc,…`；按**依赖正确性**判定，实际顺序与 #35–#38 一致。

---

## 5. G2 官方奇偶回归（PASS 36/36）

新 `bonding.ko` 首次上板的安全门，在 #39-2 与 #39-3 各跑一次，均 36/36：

| 检查 | 值 |
|---|---|
| `unicast-fdb print` | 0.16 s、空、无挂 |
| 触发后存活 + 同会话 `/system resource print` | PASS |
| 五个官方 print（switch/host/port/vlan/rule） | 全正常 |
| `0x89FE sub-11` ATU | `ATU_HIT`：port=4(lan4)、MAC `12:83:18:64:a3:50`、static=0 |
| `wp12v_ioctl` | `PROBE_RC=0`、`PASS_SLOT_TAKEN`、vendor-parity |
| `/export terse` | 对 Boot #28 基线 **0 增 0 删**（791 B） |
| 串口 reject | 20 条，仅 `0x6020/0x6040`（官方 ufdb 家族） |
| 崩溃 | 0（串口与 dmesg） |

**结论**：官方对齐 `bonding.ko` 的加载不破坏任何官方用户态路径；G2 安全门成立。

---

## 6. 探针 P0 / P1 / P2 / P4（#39-4；原始证据 + reparse）

### 6.1 P0 对照（全部 PASS）

| 访问 | 期望 | 实测 |
|---|---|---|
| `r 0x10e0` | `0x00000118` | `0x00000118` |
| `r 0x7ffc` | `0x75300000` | `0x75300000` |
| `r 0x1240` | `0` | `0x00000000` |
| `r 0x100/104/108/10c/110/114/118/11c/120` | 全 `0` | 全 `0x00000000`（9/9） |

每条均 `ret≥0 errno=0 new_probe_read=1`；与 Boot #38 复现一致。

### 6.2 P1 W2 写/读回（6 写 6 读）

| # | 写 | 写返回 | 读回 |
|---|---|---|---|
| 1 | `w 0x100 0xfe00` | `ret=14 errno=0` | `0x00000000` |
| 2 | `w 0x104 0xffff` | `ret=14 errno=0` | `0x00000000` |
| 3 | `w 0x108 0x1012` | `ret=14 errno=0` | `0x00000000` |
| 4 | `w 0x114 0xfff8` | `ret=14 errno=0` | `0x00000000` |
| 5 | `w 0x120 0x84f0012c` | `ret=18 errno=0` | `0x00000000` |
| 6 | `w 0x108 0x1012` | `ret=14 errno=0` | `0x00000000` |

`probe_write_enable=Y` 先行、结束恢复 `N`（`param 1`→`param 0`，两次调用均 `errno=0`；run log 的 `paramread` 分别 PASS）。**判据：任一读回等于写入值 → 分支 A；实测全零 → A 不成立。**

### 6.3 P2（SKIPPED，有证据）

- 无 lan2 外部帧源：唯一 lab peer（OpenWrt）在 **ether3（GDM4）**；**lan2 与 lan3 为物理直连短接线**（`board7_wp12c` 报告 §2：ether3=peer 192.168.70.2、lan4=ax3lab .112、lan2↔lan3 short）。
- 因此 P2 的“外部源→lan2→SA 学习口注入”在不动线缆的前提下不可执行；按任务书回退：**跑 P4、分支默认 C**，B/C 歧义记录于 `30_probes/p2_skip.json`。
- P3 依赖 P2 为正或歧义 + 对端 LAG/第二 peer；不执行。

### 6.4 P4（`r 0x00`）

```
B20P mode=r off=0x00 ret=6 errno=0 new_probe_read=1 new_port6=0
B20P value=0x00000000
```

值 `0x0`：**无鉴别力**（既非 `0xdeadbeef` sentinel，也未观察到非零解码），不改变分支 C；未发生挂死、未重试。

### 6.5 分支判定

**C（PROPOSED）**：P1 全零 + P2 不可执行。B（写生效但读恒 0）与 C（块无效/仅软件 LAG）在本波无法用 P2 区分，按任务书默认 C 并保留该歧义。

> 证据口径（R-10）：#39-4 探针在写出分支判定后因终局 `all()` 的未定义变量 `k` 崩溃，未写 `probes_result.json`；本报告与 reparse 使用当轮逐访问原始文件（`read_*`/`write_*`/`param_*`）重建，run log 的逐项 PASS/FAIL 与原始文件一致。B39-4 的“expected branch-C fails”（6 条读回 + `p1_any_readback_matches` + 汇总）是**硅片行为证据**，不是缺失。

---

## 7. G5' C19 官方建链（FAIL：真硅硬挂）

### 7.1 设计与必要的适配（记录，非偏离验收语义）

任务书假设“串口是控制/恢复路径”；实际**板级 debug 镜像无串口 Login**（`qemu/wp12j_qemu_harness_notes.md`：“板级 debug 镜像无串口 Login，QEMU 下 flashseed 的 serial-login 才生效”；本波串口日志亦无 `login:`/`Password:` 提示）。因此本波采用：

1. **串口 = 内核证据**（整轮原始捕获，含 `LAG member`/`LAG group 0` 行）；
2. **带外控制 = OpenWrt peer（/dev/ttyUSB2 → ether3 → 板卡 192.168.70.1:2222 dbgsh）**：演练 PASS（`g5_oob_rehearsal_peer_ping`、`g5_oob_rehearsal_peer_dbgsh`），可在 lan4 被 enslave 期间做 Linux 侧观察（bond sysfs/PTGC0/MIB/ATU/matrix）；
3. **丢管理口期间的官方命令 = 预置 RouterOS 脚本 + 官方 scheduler**：guard 脚本在 90 s 后执行 `/interface bonding remove` 并重新 enable lan4/lan3；snapshot 脚本每 10 s 用官方 `/interface bonding get` 记录 slaves/running。两者均先于触发安装，语法在板上实测可用（multi-command 脚本 PASS）。
4. **bond 先以 lan3 单成员建立**（管理口 lan4 保持 UP），再经官方 `set slaves=lan3,lan4` 加入 lan4 —— 这一步即“管理口 drop”触发点；也消除了“空 bond 是否合法”的不确定性。

### 7.2 现场（#39-2；`attempt2_boot39_2/`）

**前置（全部 PASS，官方 CLI + 带外 + 探针路径）**：ether3 `192.168.70.1/24` 配置；peer→板 3/3；peer→dbgsh `uid=0`；`ssh` exec 模式可用；marker/get/multi-command 脚本语法通过；`probe` 上传/挂载；pre-bond `PTGC0=0x00000000`；ATU `count=8`；MIB 基线；NAT masquerade 规则；**peer→server 基线 ping 10/10，0% loss**。

**建链与硬挂**：

- 官方 `add name=bond-c19 slaves=lan3` → kernel `bond9` 建立；串口：
  ```
  [  135.050278] bond9: (slave eth3): Enslaving as an active interface with a down link
  [  135.061297] en7581_fp: LAG member 3 present, waiting for the other member of pair 3/4
  [  138.153414] bond9: (slave eth3): link status definitely up, 1000 Mbps full duplex
  [  138.164073] bond9: active interface up!
  ```
- 官方 `set slaves=lan3,lan4` 触发 lan4（=eth4）enslave。**管理口立即失联**（TCP 22/ICMP 100% 丢包；串口出现 sshd 因链路消失的 TERM 日志）。
- 此后**没有任何后续内核日志**：无 `bond9: (slave eth4): Enslaving…`、无 `eth4: bond add id 1`、无 `LAG group 0 enabled: ports 3+4`、无 `LAG group 0 disabled`、无第二 `U-Boot` banner。
- 串口文件最后写入时间 **2026-12-04 02:22:33 +0800（18:22:33Z）**；最后一条内核时间是 `[138.164073]`（早于触发）；之后仅剩 RouterOS 用户态 sshd 终止日志，随后全静默。
- 板卡不再 ping/TCP；带外 peer 也无法通过板卡转发（板卡内核已挂）。按安全规则停止（G5 进程精确 PID 2706979 TERM 停止），cleanup 断电 ≥32 s。

### 7.3 时间线与排除

- 独立时序实验（#39-2 内）：`interval=10s` 的 scheduler 在创建后 **+10 s** 首跳（日志 12:15:02、12:15:12），即 RouterOS interval scheduler 的**首跳 = 创建 + interval**。
- guard 为 `interval=1m30s`，创建于 bond 之后；其首跳应在创建后 90 s。现场在 guard 首跳前即已静默，**故本硬挂不是 guard 的 remove 路径造成**（那些命令从未有机会执行）。
- 触发点唯一新增动作 = **在活动的管理口 lan4 上执行 bond_enslave**：`dev_close(eth4)`（管理断）→ 后续 `dev_set_mac_address(eth4, bond MAC)` → `dev_open(eth4)` → `netdev_master_upper_dev_link`。串口无 `eth4: phy link up`（dev_open 的驱动日志）也无 `eth4: bond add`（冻结核心 notifier 日志），故挂点在 **dev_close 之后、上层链路通知之前**。根因（驱动 stop/open、MAC 设置、RTNL/锁序、或冻结 switch core 交互）**待证**，需 REA + QEMU 活动管理口差分。

### 7.4 判定

**G5' FAIL（安全停，不重试）**。本波**未**得到：`/interface bonding print` 双成员快照、PTGC0 under-bond 序列、under-bond MIB/ATU 数据、guard 拆除与“管理 SSH 恢复”证据。已得到的硬事实是：**官方对齐 bonding.ko 能接受 up 从设备并进入 dev_close（管理口 drop 是直接证据），但该平台上的 lan4 enslavement 路径会硬挂。**

> 证据损失（R-10）：G5 python 进程被停止前只把 pre-bond 文件写盘；cycle 的内存证据（under-bond dbgsh 结果、RouterOS snapshot 日志）随杀进程丢失，`g5_result.json` 未生成。硬挂现场以串口与宿主观测为准；**不补造任何 under-bond 读数**。

---

## 8. G6 收尾

| 轮次 | 结果 |
|---|---|
| #39-1 | live 清理 PASS 24/24；write-sect 0/0；export 0/0；断电 |
| #39-2（硬挂轮） | 板卡不可达：live 清理/export 不可得；cleanup 断电 ≥32 s、ping 100% 丢包、relay `c1 10` PASS。**如实登记**：该轮 cleanup 曾因 `90_cleanup/export_final.txt` 沿用 #39-1 的旧文件而误得 export 0/0；本波已定位并修复（cleanup 开始时删除旧 export，不可达时明确 FAIL），**#39-2 不主张 live export 证据** |
| #39-3 | live 清理全 PASS：对象 0 残留、write-sect **0/0**、export **0/0**、tmp 探针清除、断电 |
| #39-4（最终） | 同上：write-sect **0/0**、export **0/0**（对 Boot #28 基线）、residue 全 clean、`/tmp/b39_*` 清除、relay `c1 10`、32 s、ping 100% 丢包 |

- 终态：板子**断电**；单飞锁释放（verify_exit 复核）；`Module.symvers`=`8d6da9db…`；零构建、零 git。

---

## 9. 异常与脚本缺陷（R-10 如实登记）

1. **#39-1 G1 谓词缺陷**：5.6.3 bonding 只算 sha 未打印尺寸 → `bonding_536_size_164416` 假 FAIL；板侧事实全对。已修（加 `ls -l`）。属脚本缺陷，非板级/模块。
2. **#39-2/#39-3 探针崩溃**：`probe_param_read()`/`probe_param()` 返回 dict 被错误解包为两个值（`pro_ = dict` 得到键字符串）→ #39-2 在 P0 前崩溃；#39-3 在 P1 首项后 `res["writes"][tag]` 键错（`p1_` 前缀）→ KeyError。两次均未发生任何越界寄存器访问；#39-3 的 `finally` 已恢复 `probe_write_enable=N`；两轮 cleanup live PASS。
3. **#39-4 终局 NameError**：最终 `all(...)` 生成器引用未定义 `k`，在分支判定之后崩溃；逐访问原始文件完整，已 reparse 重建 JSON。**该缺陷不影响任何探针值**。
4. **stale-export 缺陷**（#39-2 cleanup）：上一轮 `export_final.txt` 被当成本轮 live 导出参与 diff，导致硬挂轮 cleanup rc=0。已修复（清理开始先删旧文件；板不可达时明确 FAIL）。本报告**不采纳**该轮的 export 0/0。
5. **板级硬挂（安全事件）**：lan4 加入 bond 的 `dev_close` 后内核硬挂；无 oops/panic/BUG、无 watchdog 复位 banner、无 hung-task 输出。按规则立即停止并断电；没有第二次重试（同一路径不再触碰）。
6. **凭据扫描口径**：首版全文件扫描在 FIT/initrd/成员二进制内命中 52 条厂方默认配置的 password 赋值/占位符文本（非本波凭据）；扫描已收窄为文本工件（`.py/.sh/.md/.txt/.log/.json/.pl/.c/.h/.its/.verify`），排除扫描自身输出与厂方占位符行后，本波自有工件命中 **0**。
7. **单飞锁释放口径**：外部 holder 为 `flock .lock sleep 86400` 的父子结构；按 PID 文件杀 `flock` 父进程后，`sleep` 子进程仍持有锁 fd（`lsof`/`/proc/*/fd` 定位到精确 PID **2704799**）。按精确 PID 停止子进程后 `flock -n` 实测 `LOCK_FREE`，`b39_verify_exit.py` 5/5 PASS。登记为后续 holder 管理的操作口径。
8. **探针脚本单元测试不足**：连续三轮不同缺陷说明本地对 b39_probes/b39_g5 的路径覆盖不足；后续波次应在 QEMU 以“板卡离线”桩先跑通脚本全路径（本轮未做，登记为流程改进项）。

---

## 10. 分支结论与 C19 重新定位（PROPOSED，交用户裁定）

**分支证据（本波）**：

- P0 对照健康；P1 六写全 `errno=0`、六读回全 `0x00000000`；P4 `0x00`=`0x0`；P2 不可执行。→ **A 不成立，默认 C；B/C 歧义保留**。
- 与 Boot #38 诊断（0x100–0x120 全 0、文档复位值写入不保留）一致。

**C19 重新定位声明（PROPOSED，不静默采纳）**：

> **“PTGC0=0x4311 read-back is NOT a failure criterion on this silicon; hardware LAG offload unavailable per probe evidence; software bonding is the official-parity delivery (official net never programs 0x100–0x120).”**
>
> 附加新事实：本波在真硅上证实，**当前官方对齐 bonding.ko + 现有冻结 switch/C19 后端组合，在活动管理口 lan4 上执行 up 从设备 enslave 会硬挂**；“软件 bonding 即官方奇偶交付”在**配置面**上尚未安全闭环，C19 的最终重新定位（硬件 LAG 不可用 / 软件 LAG 修复后再交付 / 其他）需用户裁定。

**建议的下一步（不在本波实施）**：

1. **REA（R-01）**：对官方 5.6.3 bond_enslave 的 `dev_set_mac_address`/`dev_open` 顺序与错误尾、以及冻结 `switch_core`/`switch_dev` 的 `NETDEV_CHANGEUPPER`/`rx_handler` 路径做逐函数对照；重点排查 `dev_close(lan4)` 后的驱动 stop/open、MAC 设置与 RTNL/工作队列锁序。
2. **QEMU 差分**：在 QEMU 夹具中给管理口持续 SSH/TCP 流量，复现“活动 up 从设备” enslave；对比“无流量”与“有流量”，定位是否与 dev_close 的 TX/RX quiesce 相关。
3. **S-1 扩展**：评估是否需同时镜像官方 `bond_release`（D-3：release 后恢复 up）与错误尾 `dev_open`（D-4），避免 release/异常路径留下 down 的管理口。
4. **板级重试前的安全网**：需一个**不依赖 lan4** 的官方 CLI 控制通道（串口 Login 或带外可认证通道），否则任何 lan4 enslave 实验都只能以断电收场。
5. 探针脚本在 QEMU/离线桩上跑通全路径后再上板（流程改进）。

---

## 11. 交付物与哈希

| 交付物 | 路径 | sha256 |
|---|---|---|
| FIT | `$S/board22_wp12c39/build/xg-md-fwdfast-p0-wp12c39-mem.itb`（TFTP 同名） | `606301b2…8ef7` |
| initrd | `$S/board22_wp12c39/build/initrd-fp-p0-wp12c39-mem.cpio` | `21434cc4…ff7f` |
| ITS | `$S/board22_wp12c39/build/xg-md-fwdfast-p0-wp12c39-mem.its` | `9b49b33c…c21a` |
| 成员证明 | `build/memberproof/`（A0/A1/A2 vs B0/B1/B2） | 见目录 |
| 预检/门证据 | `00_preflight/`、`10_g1/`、`20_g2/`、`30_probes/`、`50_g5/`、`90_cleanup/` | 见 `SHA256SUMS.board22` |
| 探针原始证据 | `30_probes/{read_*,write_*,param_*,p2_skip.json}` + reparse JSON | 见上 |
| 串口（#39-2 硬挂） | `attempt2_boot39_2/90_cleanup/serial_boot39_final.log` | `deb20241…83ac`（99,056 B） |
| 串口（#39-3） | `attempt3_boot39_3/90_cleanup/serial_boot39_final.log` | `e232c613…ca3b`（101,386 B） |
| 串口（#39-4 最终） | `90_cleanup/serial_boot39_final.log` | `5c98d77b…0fa6`（83,771 B） |
| 串口（#39-1 G1 时点） | `attempt1_boot39_1/10_g1/serial_boot39_copy.log` | `a9441717…fe3d`（60,453 B） |
| 报告 | 本文件 | 见 `SHA256SUMS.board22` |
| 自校验 | `SHA256SUMS.board22` + `.verify` | `sha256sum -c` 全清洁 |

## 12. 终态声明

- 板卡：**断电**（relay `C0 01`=`c1 10`，≥32 s；ping 100% 丢包）。
- 单飞锁：外部 holder 停止后由 `b39_verify_exit.py` 复核 `flock_free`。
- 服务器：仅本波 `board22_wp12c39/`、TFTP 新 FIT、`/home/free/real/wp11/run_b39_boot.sh` 与串口日志；**Windows 镜像树未写**。
- 冻结模块源码：零改动；官方二进制：零改动；内核树：零改动；`Module.symvers`=`8d6da9db…`；零 git（R-09）。
