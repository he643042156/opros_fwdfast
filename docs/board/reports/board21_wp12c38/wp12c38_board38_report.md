# WP12c38 真机执行报告（Boot #38：C5 / C6 / C19 三特性门；最终并集镜像上板）

- 角色：板级波次 agent（Boot #38；本轮唯一持板）
- 日期：2026-12-03（UTC 16:10–16:45 / CST 次日 00:10–00:45）
- 平台：Nokia XG-040G-MD（Airoha EN7581），官方 RouterOS 7.26beta7 用户态 + 我方内核 `6.18.60 #140 SMP`
- 镜像：最终并集对 `-mem`（Lever B `.mem` `5a566ab8…`）：`en7581_fp.ko`=`ed6d7b80…`（work_lag，1,348,800 B）+ `switch.ko`=`678f0e0d…`（C6，549,336 B）
- 证据树：`$S/board21_wp12c38/`，`$S=/home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod/realdevice_merge/staging/wp12`
- 依据：`$S/wp12c38_prep/wp12c38_prep_notes.md`、`$S/switch/wp12p3_fdb_delete_backend.md`、`$S/switch/wp12c5_fdb_dump_impl.md`、`$S/switch/wp12c19_lag_impl.md`
- 规范：R-01/R-05/R-06/R-07/R-10、S-1/S-4/S-5；RAM-only；零 git（R-09）

---

## 0. 结论速览

| 门 | 判定 | 一句话 |
|---|---|---|
| **G0** 协议 | **PASS** | 独占锁外部持有；relay `C0 01`→`c1 10`（13 B）；断电 32 s 期间串口 0 字节；TFTP 实传 **127,478,375 B**（=FIT 大小）；PHY10 规避回读 OK |
| **G1** 基线健康 | **PASS 56/56** | `#140`；板侧 `en7581_fp.ko`=`ed6d7b80…`/1,348,800 B、`switch.ko`=`678f0e0d…`/549,336 B；8 个参数全对（`block_music_win`=Y 且 **0444**；`block_aclq_win`/`block_qos_win`=Y 且 0444；`lag_enable`=Y、pair 3/4）；`.mem`=`5a566ab8…`；write-sect **0/0**；`LAG ready (group 0 pair 3+4, notifier up)`；0 oops/panic/BUG/OOM |
| **G2** 官方奇偶回归 | **PASS 36/36** | `unicast-fdb print` **0.16 s 返回空**；五打印正常；`0x89FE sub-11` 真实 ATU 命中 port=4/lan4、MAC `12:83:18:64:a3:50`、static=0；`wp12v_ioctl` rc=0；`/export terse` 3.4 s/791 B 对 #28 **0/0**；20 条 `0x6020/0x6040` reject；0 crash |
| **G3** C6 FDB 删除（真硅） | **PASS 34/34** | `bridge host add` → ATU 快照 count 10→11，`02:dd:57:38:c6:01 VID 1 port_mask 0x04 static 1`；`bridge host remove` → 快照回 count 10、条目**消失**；再复做一轮同样成立；`0x89FE` 独立交叉命中 port=2 |
| **G4** C5 全表 dump | **PASS 26/26** | debugfs `en7581_gsw/atu` 三次读取 **0.043/0.043/0.044 s**，`count=10 table=2048 truncated=0`，`seq` 递增；与 G3 的加/删快照一致；无 `ATU search failed`、无 soft lockup |
| **G5** C19 LAG | **FAIL（阻断）** | 官方 CLI 建 bond 成功，但 stock 6.18 bonding 拒绝 enslave **up** 的 eth3/eth4（`-EPERM: Device can not be enslaved while up`）；C19 后端未收到事件 → PTGC0 未编程。追加诊断证明：**官方路径对 down 从设备可 enslave 且 C19 notifier/core/backend 链路正常触发**；但 **PTGC 寄存器块（0x100–0x120）在真硅上读回恒 0、文档复位值写入不保留**（同窗对照 0x10e0=0x118、0x7ffc=0x75300000 正常）。两个独立阻断项，见 §7 |
| **G6** 收尾 | **PASS** | 测试对象全清；write-sect **0/0**；export **0/0**（791 B）；relay `c1 10` 断电 ≥32 s；ping 100% 丢包；锁释放（外部 holder 停止后 verify_exit 复核）；板子**断电** |

> **总判**：C5 与 C6 在真硅上**通过**（C6 是首次上机的新 switch.ko，官方奇偶门 36/36 先行通过）。C19 **未通过**：根因不在本镜像的 C19 代码本身，而在（a）我方内核 bonding 与官方 5.6.3 的行为偏差（官方 `dev_close` up 从设备，stock 6.18 直接拒绝），以及（b）EN7581 上 MT7531 PTC/PTGC 寄存器块不可读写——两项均需后续内核/设计波次闭环。本波未改内核、未重建镜像、未做绕过性 hack。

### Boot 轮次

| 轮次 | UTC | 结果 | 性质 |
|---|---|---|---|
| #38-1 | 16:10:58 → 16:12 | G1 中止（13 项参数/权限读取为空） | **脚本/传输缺陷**：单条超长 compat-shell 命令在 `ID_END` 后中断；板侧模块哈希、dmesg、write-sect、CLI 均正常；stop 规则自动清理断电（20/20 PASS） |
| #38-2 | 16:18:53 → 16:20 | G1 54/55，仅 `block_aclq_win_mode_0444` FAIL | **脚本谓词缺陷**：`ls -l` 首行与 `~ #` 提示符粘连导致解析失败；实际权限正确（`-r--r--r--`）；stop 规则自动清理断电（20/20 PASS） |
| **#38-3（最终）** | **16:23:05 → 16:27:24** | **G1–G4 PASS，G5 FAIL，G6 PASS** | 最终验收轮 |
| #38-4（C19 诊断） | 16:42:24 → 16:45:24 | 诊断完成，板子安全断电 | 辅助调查（非验收门）：PTGC 块读写 + 官方 down-slave enslave 试验 |

三份失效轮次证据与串口均保留在 `attempt1_boot38_1/`、`attempt2_boot38_2/`、`attempt3_boot38_3/` 与 `logs/serial_boot38_attempt{1,2,3}.log`。

---

## 1. 镜像与启动身份

| 项 | 值 |
|---|---|
| FIT | `/srv/tftp/xg-md/xg-md-fwdfast-p0-wp12c38-mem.itb`，sha256 **`d0a31489dc30c0c2e279deda7a9633280f5f7e7402b35a0cb721f7edf1484599`**，**127,478,375 B**（preflight 复核；U-Boot `tftp_bytes=127478375` 实传同值） |
| initrd | `$S/wp12c38_prep/build/initrd-fp-p0-wp12c38-mem.cpio`，sha256 `7bf2edfe…d9f4e`，110,242,156 B |
| 后端 | `en7581_fp_work_lag/en7581_fp.ko` = `ed6d7b80…caf63`，1,348,800 B（板侧 `busybox sha256sum` 逐字节一致） |
| 核心 | `switch_work_c6/switch.ko` = `678f0e0d…f039`，549,336 B（板侧一致） |
| 内核/DTB | `Image.gz` `14d27265…`（#140）；`xg-md-fp-p0-wp9dbg.dtb`（未改） |
| 断电保持 | `power_off_hold=32s console_bytes_during_off=0`（三轮均同） |
| relay 身份 | pre `hex=c110…`（断电态 `c1 10`）；PHY10 `bmcr_ok=1 pmsr_link_down_ok=1` |
| 串口（最终轮） | `/home/free/real/wp11/wp12c38-boot38.log` 副本 `logs/serial_boot38_attempt3.log`，sha256 **`e38d72becdb1cbb267c231adcdb9364ed7927856dd0711fdc88dec08e4bfd03b`** |
| 串口（诊断轮） | `logs/serial_boot38_diag.log`，sha256 **`ab1a40ef934811f5865987a0ad3d5deca50d44e6056e8065cc3bb49a2794a9d7`** |
| 串口（#38-1/#38-2） | `attempt1: d30e39a5…`、`attempt2: 7be5e504…` |
| 串口崩溃计数 | 各轮 `Oops|kernel panic|BUG:` 均 **0** |

---

## 2. G0 协议门（PASS）

preflight 20/20 PASS（锁、断电 ping、relay 身份、FIT/initrd/两 ko 哈希、工具、无竞争驱动）。启动驱动日志（`10_g1/boot_driver_ev.txt`）：

```
relay_C001 wrote=2 reply_len=13 hex=c1100000000100000000000000
power_off_hold=32s console_bytes_during_off=0
phy10_readback_bmcr_ok=1 pmsr_link_down_ok=1
tftp_fit_ok / tftp_bytes=127478375
bootm_sent_drain_900s
```

单飞锁：本波由**外部持久 holder**（`flock … .lock sleep 86400`，PID 2662412）持有；飞行脚本只校验不重复加锁；收尾停止 holder 后由 `b21_verify_exit.py` 复核 `flock_free`。

---

## 3. G1 基线健康（PASS 56/56，最终轮）

证据：`10_g1/result.json`、`en7581_fp_identity.txt`、`param_*.txt`、`params_perms.txt`、`proc_modules.txt`、`resource_boot.txt`。

| 检查 | 结果 |
|---|---|
| banner / compat 内核 | `Linux version 6.18.60 … #140 SMP`，两侧一致 |
| 模块 | 18 个目标模块全 `Live`；依赖顺序：packet_hook 先于 xt_misc；packet_hook→phy_helper→switch→en7581_fp 依次；air_en8811h 先于 en7581_fp |
| 板侧 ko 哈希 | `ed6d7b80…`/1,348,800 与 `678f0e0d…`/549,336 均逐字节一致 |
| 参数 | `block_music_win=Y`(0444)、`probe_write_enable=N`、`probe_radius=Y`、`block_aclq_win=Y`(0444)、`block_qos_win=Y`(0444)、`lag_enable=Y`、`lag_port_a=3`、`lag_port_b=4` |
| `.mem` | `5a566ab8…`/2,162,712 |
| debugfs | `en7581_gsw/{atu,matrix,probe,vtu}` 均在 |
| dmesg | `loaded (switch_type id 51)`；`ready: switch0 id=51 variant=39`；**`LAG ready (group 0 pair 3+4, notifier up)`**；0 crash |
| CLI | 7.26beta7；`switch1 MediaTek-MT7531AE`；lan2/3/4；无桥、无 bond；write-sect **0/0** |
| 串口 | 单次 `Starting kernel`；0 unknown symbol/ENOEXEC/oops/panic/BUG/OOM |

> G1 口径纠正（R-10）：任务书列的“packet_hook → xt_misc → phy_helper → switch → en7581_fp”与内核 cmdline 实际加载顺序（`/packet_hook.ko,/phy_helper.ko,/switch.ko,/air_en8811h.ko,/en7581_fp.ko,/xt_misc.ko,…`）不同；本波按**依赖正确性**判定（xt_misc 在 packet_hook 之后即可），实际顺序与 Boot #35–#37 完全一致。

---

## 4. G2 官方奇偶回归（PASS 36/36，安全门）

证据：`20_g2/g2_result.json`、`unicast_fdb_print.txt`、`run_seed_anyvid.txt`、`export_final.txt`、`export_diff.txt`。

| 检查 | 值 |
|---|---|
| `unicast-fdb print` | **0.16 s**、len=0、err=None（H1 修复保持） |
| 触发后存活 + 同会话 `/system resource print` | PASS |
| 五个官方 print（switch/host/port/vlan/rule） | 全正常 |
| `0x89FE sub-11` ATU | `ATU_HIT`：port=4(lan4)、MAC `12:83:18:64:a3:50`、static=0、loc=0、word6=0x100 |
| key-fault / slot | `ret=-1 errno=22`，`PASS_SLOT_TAKEN` |
| `wp12v_ioctl` | `PROBE_RC=0`，`PASS_SLOT_TAKEN`，vendor-parity |
| `/export terse` | 3.4 s/791 B，对 Boot #28 基线 **0 增 0 删** |
| 串口 reject | **20 条**，偏移仅 `6020`/`6040`（官方 ufdb 家族，与 #34/#35/#37 同型） |
| 崩溃 | 0（串口与 dmesg） |

---

## 5. G3 C6 FDB 删除（PASS 34/34，真硅首次）

官方 CLI（仅 lan2 入桥，规避 lan2↔lan3 短接环；lan4 管理口不参与）：

```
/interface bridge add name=br-b38 protocol-mode=none comment=c38
/interface bridge port add bridge=br-b38 interface=lan2 comment=c38
/interface bridge host add mac-address=02:dd:57:38:c6:01 bridge=br-b38 interface=lan2 comment=c38
/interface bridge host remove [find mac-address=02:dd:57:38:c6:01]
```

ATU debugfs 快照（`30_g3/atu_*.txt`）：

```
before : count=10 table=2048 truncated=0 seq=1   (测试 MAC 不存在)
add    : count=11 …   02:dd:57:38:c6:01    1 0x04 255 1   ← VID 1, port_mask=lan2, static
remove : count=10 …   (条目消失)
add#2  : count=11 …   02:dd:57:38:c6:01    1 0x04 255 1
remove#2: count=10 …  (条目消失)
```

- 桥端口 `hw=yes`（switch_group 已置位，FDB notifier 路径已武装）。
- `0x89FE` 独立交叉：加后 `ATU_HIT` port=2；删后无命中。
- 对照组（旧冻结 switch.ko 删除留存）已在 QEMU A/B/C 证明；本机证明**修复对**（C6 switch.ko + work_lag 后端）在真硅上删除真正擦除。
- 测试对象（host/port/bridge）全部清理，无残留；0 crash。

---

## 6. G4 C5 ATU 全表 dump（PASS 26/26）

- debugfs `en7581_gsw/atu` 三次强制走表：**0.043 / 0.043 / 0.044 s**，`count=10 table=2048 truncated=0`，`seq=6/7/8` 严格递增。
- 行格式 `MAC VID port_mask aging static` 完整、逐行可解析；count==行数。
- 与 G3 一致性：G3 加后快照含静态条目（0x04/static），删后无；当前表无测试 MAC。
- 学到的动态条目正常：管理对端 `12:83:18:64:a3:50` → port_mask 0x10（lan4），static=0。
- 无 `ATU search failed`、无 soft lockup、无 crash；板子存活。
- `-ETIMEDOUT` 逃逸路径在健康硅上**无法强制**（SRCH_END 必达）；有界性由三重证据给出：读取墙钟 43 ms、源码硬上限 `EN7581_GSW_DUMP_ITER_MAX=2056`、QEMU C5.7（抑制 SRCH_END → `ret=-110`、仅 1 次 START）。硅上超时路径标记为**假设/待证**。

---

## 7. G5 C19 LAG（FAIL —— 两个独立阻断项）

### 7.1 现场（最终轮，`50_g5/`）

官方 CLI 序列执行成功（`bond38` 建立/删除、scheduler 安全网安装/删除、板子存活、0 crash），但：

```
[120.803502] bond10: (slave eth3): Error: Device can not be enslaved while up
[120.810864] bond10: (slave eth4): Error: Device can not be enslaved while up
```

- RouterOS 侧 `bonding print` 显示 `slaves=lan3,lan4`（配置意图），但内核从未入组；
- 内核串口 **0 条 LAG 事件**（无 `LAG member/enabled`）；
- PTGC0/1/2 读回 **0x00000000**（基线/建链后/删除后均同）。

### 7.2 根因 A：stock 6.18 bonding 拒绝 up 从设备（与我方内核偏差）

官方 5.6.3 `bonding.ko`（sha256 `a316a3a9…`）的 `bond_enslave`（REA/Ghidra 12.2，`0x1033fc`）对 up 从设备执行 `dev_close()` 后继续：

```c
uVar7 = *(uint *)(param_2 + 0x218);   /* slave flags */
uVar2 = uVar7 & 1;                    /* IFF_UP */
if ((uVar7 & 1) != 0) { dev_close(param_2); }
```

而我方 stock 6.18 `bond_main.c:1914` 直接 `return -EPERM`。RouterOS `net` 不会预先 down 从设备，因此真机上必失败。证据文件：`55_g5diag/rea_vendor_bond_enslave.md`。

### 7.3 诊断轮 #38-4（`55_g5diag/`，43/48）

为区分“内核行为阻断”与“C19 寄存器实现问题”，做了一次安全诊断（仅动 lan3，绝不动 lan4/管理口）：

1. **官方路径对 down 从设备可用**：`/interface ethernet disable [find name=lan3]` 后 eth3 flags `0x1003→0x1002`（IFF_UP 清除）；`/interface bonding add name=bond38 slaves=lan3,lan4` 后内核 `bond9` 的 `slaves` = **eth3**（down 的 eth3 成功入组），eth4 因 up 被拒；
2. **C19 事件链正常**：串口出现 `en7581_fp: LAG member 3 present, waiting for the other member of pair 3/4` —— 证明 `kernel bonding → NETDEV_CHANGEUPPER → frozen switch_bond_add → backend bond_add` 在真硅上工作；
3. **PTGC 寄存器块在真硅上不可读写**：同窗对照 `0x10e0=0x00000118`、`0x7ffc=0x75300000`、`0x1240=0x0` 全部正常；而 `0x100/0x104/0x108/0x10c/0x110/0x114/0x118/0x11c/0x120` **全部读 0**；以 `probe_write_enable=1` 写入文档复位值（PTHS=0xFFFF、PTGC0=0x1012、PTGC1=0x4312、PTGC2=0x6512、SPTC0=0x84F0012C）后读回仍全为 0（写入本身 `errno=0`）。
4. lan3 已恢复（`0x1002→0x1003`），bond 已删除，对象无残留，cleanup 20/20 PASS。

### 7.4 判定与后续

- **G5 FAIL**：任务书的验收值 `PTGC0=0x00004311` 未达成，且在当前镜像上不可达成。
- 阻断项 A（内核 bonding 行为偏差）与阻断项 B（EN7581 PTC/PTGC 块无效）**相互独立**：即使 A 修复，B 仍使硬件 trunking 无法被观测/生效（除非该块为“写生效、读恒 0”的只写实现——诊断不能排除这一可能，见下）。
- 后续波次建议（本波未实施，遵守镜像/内核不变约束）：
  1. 按 S-1 给 `drivers/net/bonding/bond_main.c` 打官方对齐补丁（up 从设备 `dev_close` 后继续），重建 bonding.ko → initrd → FIT，再复验官方 CLI；
  2. 对 EN7581 的 trunking 机制做 REA/资料核实：官方 `net` 是否经 `0x89F8/0x89F9` 自行写 GSW 寄存器、正确偏移/使能条件；MT7531AE 变体是否实现 PTC 块；
  3. 若确认块为**只写/读恒 0**，C19 验收判据应改为数据面（ATU `SA_LRN_PORT`→GRP_PORT0 的 port_mask、双成员哈希计数分布），而非 PTGC0 读值；
  4. 若确认块缺失，则 C19 需按“软件 LAG（无硬件分流）”重新界定交付边界。

---

## 8. G6 收尾（PASS）

最终轮 `90_cleanup/final_cleanup_result.json` + 诊断轮（修复后）20/20：

- 测试对象清理：bridge/host/port/bond/scheduler 全清；`/export terse` 791 B 对 #28 基线 **0/0**；无 lan3 disabled 残留。
- write-sect **0 / 0**（since/total）。
- 串口最终副本保存；0 oops/panic/BUG。
- relay `D0 01` → `c1 10`，dwell **≥32 s**，ping 100% 丢包。
- 外部锁 holder 于全部板级操作结束后停止；`verify_exit` 复核 `flock_free`、relay off、ping loss、无驱动进程。

> 说明：#38-3 的 cleanup 曾因 `/tmp/b21_atu`（G3 的 0x89FE 交叉工具，RAM-only）残留判 FAIL；
> 该轮断电后自动消失。诊断轮已把 cleanup 改为显式 `rm -f /tmp/b21_*`，20/20 通过。

---

## 9. 异常与事件（R-10 如实登记）

1. **#38-1 脚本缺陷**：单条超长 compat-shell 命令（多段 `cat`）在 `ID_END` 后中断，13 项参数/权限检查判空；板侧健康事实（哈希/dmesg/CLI/write-sect）全部正常；stop 规则断电，无板级影响。已改为“分次独立调用 + `|| true` + 重试”。
2. **#38-2 脚本缺陷**：`ls -l` 首行与 `~ #` 提示符粘连（`~ # -r--r--r-- … block_aclq_win`），解析取不到首个文件；实际权限正确。已修正提示符剥离，并做了合成数据单测。
3. **#38-3 cleanup 残留**：`/tmp/b21_atu` 未删（RAM-only，断电即失）；诊断轮已修正并 20/20。
4. **服务器操作事件（非板级）**：本 agent 在清理自建的 dry-run 进程时使用了过宽的 `pgrep "python3 -"`，误杀了同一服务器上另一个会话的 m3 QEMU 相关进程（PID 1194149，`/home/free/xg-ros/qemu-xg/m3/...` bash-init 测试）。此后所有进程清理仅使用精确 PID/专属模式。特此登记，建议该会话复核。
5. **G1 顺序口径**：见 §3 注（任务书顺序 vs 内核 cmdline 实际顺序）。

---

## 10. 遗留 / 假设 / 待证

| 编号 | 类型 | 内容 |
|---|---|---|
| F-38-01 | **阻断（C19）** | stock 6.18 bonding 拒绝 IFF_UP 从设备；官方 5.6.3 为 `dev_close` 后继续（REA 证据）。需内核对齐补丁 + 重建镜像 |
| F-38-02 | **阻断（C19）** | EN7581 上 MT7531 PTC/PTGC 块（0x100–0x120）读恒 0、文档复位值写后不保留；同窗对照正常。需机制核实或改判据 |
| F-38-03 | 假设/待证 | PTC 块是否可能为“写生效、读恒 0”的只写实现；诊断不能排除。数据面试验（双成员 + ATU SA 学习口）可判别 |
| F-38-04 | 待证 | 官方 `net` 是否自行经 `0x89F8/0x89F9` 写 trunking 寄存器及其偏移/使能条件（REA 后续） |
| F-38-05 | 说明 | C19 U-C19-1（LINK_DWN）在本硅上不可观测（寄存器读 0） |
| F-38-06 | 说明 | C5 的硅上 `-ETIMEDOUT` 逃逸无法强制；有界性由墙钟 + 2056 上限 + QEMU C5.7 三重证据 |

---

## 11. 交付物

| 项 | 路径 |
|---|---|
| 本报告 | `$S/board21_wp12c38/wp12c38_board38_report.md` |
| 工具 | `$S/board21_wp12c38/tools/`（preflight、g1–g5、g5diag、cleanup、verify_exit、finalize、flight、binary probes） |
| 证据 | `10_g1/`、`20_g2/`、`30_g3/`、`40_g4/`、`50_g5/`、`55_g5diag/`、`90_cleanup/`、`logs/`、`attempt{1,2,3}_*` |
| REA 证据 | `55_g5diag/rea_vendor_bond_enslave.md` |
| 自校验 | `SHA256SUMS.board21`（finalize 生成并自检） |

## 12. 终态

- 板卡：**断电**（relay `c1 10`，≥32 s，ping 100% loss）。
- 单飞锁：**已释放**（verify_exit 复核）。
- 零 git（R-09）；未改内核/镜像/官方二进制；RAM-only。
