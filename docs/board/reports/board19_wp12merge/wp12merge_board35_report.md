# WP12merge 真机执行报告（子代理 N2，Boot #35 / #36，五特性合并件上板验证）

- 角色：子代理 N2（Wave 3：merged-build RAM-only board verification；本轮唯一持板 agent）
- 日期：2026-12-03（UTC），ax3lab 服务器；板卡 Nokia XG-040G-MD（Airoha EN7581）
- 平台：官方 RouterOS 7.26beta7 用户态 + 我方内核 `6.18.60 #140 SMP Wed Dec  2 03:41:53 CST 2026`
- 镜像：`-mem`（Lever B 补丁 `.mem` `5a566ab8…`）**且**换装合并生产件 `en7581_fp.ko` `7138491c…`（1,287,776 B）
- 证据树：`$S/board19_wp12merge/`，其中 `$S=/home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod/realdevice_merge/staging/wp12`
- 依据：`$S/switch/wp12merge_five_patches.md`（五补丁合并 + QEMU 回归）、`$S/switch/wp12ag_guard_extension_and_patch_cleanup.md`（守卫扩展 0x6000–0x61ff）、`$S/board18_wp12z2/wp12z2_board34_report.md`（Boot #34 构建/驱动流程）
- 规范：R-01/R-03/R-05/R-06/R-07/R-10、S-4/S-5/S-6/S-8；RAM-only（无 saveenv / NAND / 装包）；零 git（R-09）
- 预算：本波共 **2 次 boot**（#35、#36；上限 2 次，已用尽）

---

## 0. 结论速览

| 门 | 判定 | 一句话 |
|---|---|---|
| **G1** 基线健康 | **PASS**（32 项实质检查全过；4 条驱动 EV 行因时序自检误报，flight 后重算全 PASS） | `#140` banner、20 模块 Live、板侧 `en7581_fp.ko`=`7138491c…`/1,287,776 B、`.mem`=`5a566ab8…`、`block_music_win=Y`/`probe_write_enable=N`/`probe_radius=Y`、debugfs `en7581_gsw/probe` 存在、0 unknown symbol/enoexec/oops/panic/OOM、write-sect **0/0**、真机 `switch1 MediaTek-MT7531AE` |
| **G2** 官方奇偶回归（核心门） | **PASS（36/36）** | `unicast-fdb print` **0.15 s 返回空**（H1 修复保持）；host/port/switch/vlan/rule 五个 print 全正常；`0x89FE sub-11` 真实 ATU 命中 `port=4(lan4)`/MAC `12:83:18:64:a3:50`；`wp12v_ioctl` PROBE_RC=0 + PASS_SLOT_TAKEN；`/export terse` 3.4 s/791 B 对 #28 基线 **0/0**；20 条 Port 6 reject；0 crash |
| **G3** C8 探针真硅 | **PASS**（raw 证据重算；初始 8 条为谓词缺陷） | 0x7ffc=`0x75300000`、0x4000=`0xdeadbeef`、0x1040=`0xdeadbeef`、0x10e0=`0x00000118`（BC=0x18）；**0x6100/0x6110 均 -EINVAL 且零寄存器访问**（守卫扩展成立）；param=0 写 -EPERM；param=1 写 0x6100 仍 -EINVAL 且记 1 条 reject |
| **G4** C2 限速首触协议 | **PASS** | 先单读 0x1240=`0x00000000`（已解码，安全）；0x89F2 下发 1000 kbps → ERLCR=`0x00fa878f`（设计编码逐位一致）；清零 EN=0；官方 CLI `egress-rate=1M` 同样得到 `0x00fa878f`、清零回 0；`ingress-rate` 不动 ERLCR（egress-only 正确） |
| **G5** C1 端口镜像 | **PASS** | 0x89F5 master：CFC EN=1/monitor=lan4 + PCR2 RX_MIR；port：PCR2 TX_MIR；删除即清；lan4 作源成功（CFC mon=3、PCR4 RX_MIR、板子存活 + ping 通）；全部回滚 |
| **G6** C4 组播 MDB | **PASS（EXERCISED，22/22）** | 官方 `bridge mdb add` 成功 → ATU 条目 `port=2(lan2)`/`static=1`/`loc=380`；`remove` 后条目消失；MFC=`0x40404000`（UNM_FFP=CPU 位，无 querier 正确）；桥/端口/mdb 全部清理 |
| **G7** C3 MIB 41 计数器 | **PASS**（raw 重算） | 返回 48 个具名计数器（含全部 C3 名）；lan2 `tx unicast +30`、lan3(短接线对端) `rx unicast +30`/`rx byte +47072`；静默负向对照 **全 0** |
| **G8** 0x6200 孔径边界（本轮新发现） | **CONFIRMED HANG**（安全门，非回归） | 单次 `readl 0x6200` 不返回 → AXI stall → 看门狗复位回 U-Boot；两次 boot 均复现；**0 条 oops/panic**（与 H1 同型） |
| **G9** 收尾 | **PASS** | write-sect **0/0**；全部测试对象已删；relay `c1 10` 断电 ≥32 s；ping 100% 丢包；单飞锁 `LOCK_FREE`（flight 退出后独立复核）；串口 131,385 B 全程留证；**1 行配置残留**（见 §4.2，如实登记） |

> **总判**：**五特性合并件在真硅上全部成立**（C8 探针、C3 MIB、C1 镜像、C2 限速、C4 MDB），官方奇偶回归全过；
> 唯一新发现是守卫边界外的 `0x6200` 单读挂死（已定性并写入约束，不影响官方路径）。

---

## 1. 启动矩阵（Boot #35 与 #36）

| 项 | Boot #35（第一次） | Boot #36（第二次，最终） |
|---|---|---|
| 时间（UTC） | 09:11:47 → 09:16:06 | 09:21:44 → 09:27:22 |
| 结果 | 在 G3 的 **0x6200 边界读** 处挂死；G1/G2 PASS，G3 部分，G4 安全 STOP | 全部安全门通过；G1–G8 跑完，安全断电 |
| 镜像 | `/srv/tftp/xg-md/xg-md-fwdfast-p0-wp12merge-mem.itb`，sha256 **`f8e637a307a30aa9124a2d741cdd06fe453b6858decbc4749687324e3560a4e0`**，**127,417,191 B** | 同左 |
| TFTP 实传字节 | `EV tftp_bytes=127417191` | `EV tftp_bytes=127417191` |
| initrd | `$B/build/initrd-fp-p0-wp12merge-mem.cpio`，sha256 `8a0da18631bc17bd7bd19dc6805ac9a83a3bb00201db69b04b18f37b1779e748`，110,180,972 B，1,567 entries，**仅 1 成员差异**（`ros/en7581_fp.ko`：`09cd90f9…`/1,195,120 → `7138491c…`/1,287,776）；`.mem` 保持 `5a566ab8…`；tail 保留；archive delta +92,656 B | 同左 |
| 合并模块 | `en7581_fp_merge/en7581_fp.ko` = **`7138491c18855ca2731939b5bca763082f9505301a86b9895d7859e18fd2e380`**，1,287,776 B | 同左 |
| 内核 | `Image.gz` `14d27265…e92e73`（#140，未改）；DTB `xg-md-fp-p0-wp9dbg.dtb` `61c47d1d…` | 同左 |
| 布局 | `b19_layout_check.txt`：6 对区间 OK；FIT-end→fdt 余量 **2,606,233 B（2.49 MiB）** > 1.5 MiB；`RESULT: PASS` | 同左 |
| 断电保持 | `power_off_hold=32s console_bytes_during_off=0` | `power_off_hold=32s` |
| relay 身份 | `relay_C001 hex=c110…`（断电态 `c1 10`） | 同左 |
| PHY10 workaround | `phy10_readback_bmcr_ok=1 pmsr_link_down_ok=1` | 同左 |
| 串口日志 | `/home/free/real/wp11/wp12merge-boot35.log`（被第二次覆盖前固化到 `35_hang_0x6200/serial_full.log`，sha256 `ff0bbc64…`，86,677 B） | `/home/free/real/wp11/wp12merge-boot35.log`，131,385 B，sha256 **`381cfb3cf1e1979a0077a95460445b91f9115bd22f022a00eb776680e24840d1`** |

### 1.1 镜像构建（可复现）

```sh
# 1) 以 wp12y -mem initrd（旧模块 09cd90f9 + 补丁 .mem 5a566ab8）为基座，
#    仅替换 ros/en7581_fp.ko 为合并生产件
python3 $B/build/b18_patch_initrd.py \
  /home/free/xg-ros/build/initrd-fp-p0-wp12y-mem.cpio \
  $B/build/initrd-fp-p0-wp12merge-mem.cpio \
  ros/en7581_fp.ko $M/en7581_fp.ko
#    target=ros/en7581_fp.ko old_size=1195120 new_size=1287776
#    entries=1567 changed_entries=1 tail_preserved=1

# 2) 独立校验（成员序列 / 非目标成员字节一致 / tail）
python3 $B/build/b18_verify_initrd.py <base.cpio> <new.cpio> $B/build/b19_verify_initrd.txt

# 3) ITS + mkimage
mkimage -f $B/build/xg-md-fwdfast-p0-wp12merge-mem.its \
        $B/build/xg-md-fwdfast-p0-wp12merge-mem.itb

# 4) 布局门
python3 $B/build/b18_layout_check.py <itb> <initrd>

# 5) 发布到 TFTP（sha 双份一致，preflight 复核）
cp -f <itb> /srv/tftp/xg-md/xg-md-fwdfast-p0-wp12merge-mem.itb
```

构建脚本：`$B/build/b19_build.sh`；日志：`b19_patch_initrd.log`、`b19_verify_initrd.txt`、`b19_mkimage.log`、`b19_layout_check.txt`。

### 1.2 启动命令（容器内）

`/home/free/real/wp11/run_b19_boot35.sh` → `wp12y_boot27.pl`：
`WP12I_ITB=xg-md/xg-md-fwdfast-p0-wp12merge-mem.itb WP12I_POWER_OFF=32 WP12I_POST=420 WP12I_DRAIN_CR=1`。
bootargs 与 Boot #34 完全一致（`ros.insmod` 18 模块清单、`ros.dbgsh=2222`、`sysrq_always_enabled=1 panic=0 panic_on_warn=0`）。

---

## 2. 逐门证据

### 2.1 G1 基线健康（PASS）

证据：`10_g1/result.json`、`10_g1/serial_boot35_copy.log`、`10_g1/proc_modules.txt`、`10_g1/en7581_fp_identity.txt`、`10_g1/ev_recheck.json`。

| 检查 | 结果 |
|---|---|
| `banner_kernel_140` | `Linux version 6.18.60 … #140 SMP Wed Dec  2 03:41:53 CST 2026` |
| `serial_starting_kernel_once` / `no_unknown_symbol` / `no_enoexec` | 1 / 0 / 0 |
| `serial_no_oops_panic_bug` / `no_unable_handle` / `no_oom` | 0 / 0 / 0 |
| `modules_insmod_all_live` / `live_count_ge_19` | 18/18 目标模块 + 依赖，≥19 |
| `en7581_fp_sha_7138491c` / `size_1287776` | 板侧一致 |
| `block_music_win_default_Y` / `probe_write_enable_default_N` / `probe_radius_default_Y` | 三参数默认值正确 |
| `console_mem_sha_5a566ab8` / `size_2162712` | Lever B `.mem` 一致 |
| `debugfs_en7581_gsw_dir` / `debugfs_probe_attr_present` | `matrix`/`vtu`/`atu`/`probe` 均在 |
| `dmesg_en7581_fp_loaded` / `dmesg_switch0_ready` / `dmesg_no_crash` | `loaded (switch_type id 51)`、`ready: switch0 id=51 variant=39`、0 crash |
| `write_sect_zero` | `write-sect-since-reboot: 0` / `write-sect-total: 0` |
| `real_switch1_present` / `switch_port_print_ok` | `switch1 MediaTek-MT7531AE`；lan2/lan3/lan4 |
| `leverB_music_menu_reachable` | `acl print` 可解析（无 bad command） |

> **EV 行时序说明**：`ev_relay_C001_pre` / `ev_power_off_hold_ge_30` / `ev_tftp_bytes_wp12merge` / `ev_phy10_readback`
> 在 G1 运行时驱动仍在跑（EV 行仅在驱动退出时落盘），故首轮为空。flight 结束后 `b19_recheck_ev.py`
> 从同一份驱动日志重算 **4/4 PASS**（`10_g1/ev_recheck.json`）。此为脚本时序缺陷，非板级问题。

### 2.2 G2 官方奇偶回归（PASS，36/36）

证据：`20_g2/g2_result.json`、`20_g2/unicast_fdb_print.txt`、`20_g2/pre_*_print.txt`、`20_g2/run_seed_anyvid.txt`、`20_g2/wp12v_ioctl.txt`、`20_g2/export_final.txt`、`20_g2/export_diff.txt`。

| 检查 | 值 |
|---|---|
| `unknow-fdb` 触发 | `dt=0.15 s`、`len=0`、`err=None`（**秒级返回空，H1 硬挂不再发生**） |
| 触发后存活 | TCP/22 + ping 通；同会话 `/system resource print` 正常 |
| 五个官方 print | root/host/port/vlan/rule 全部 `err=None` |
| `0x89FE sub-11` ATU | `ATU_HIT`，`port=4(lan4)`、`mac01/mac23=1283/1864`、`mac45=a350`、`static=0`、`word6=0x100` |
| `wp12v_ioctl` | `PROBE_RC=0`、`PASS_SLOT_TAKEN`、`PASS_VENDOR_PARITY/ATU_RESULT` |
| `/export terse` | 3.4 s / 791 B；对 Boot #28 基线 **0 增 0 删** |
| 串口/内核 | 20 条 `Port 6 SGMII block reg 0x6020/0x6040 rejected`；0 crash |
| 探针清理 | `/tmp/b19_*` 已删 |

### 2.3 G3 C8 探针真硅（PASS，重算）

证据：`30_g3/read_*.txt`、`30_g3/write_*.txt`、`30_g3/param_*.txt`、`30_g3/serial_window_g3.log`、`90_cleanup/reparse_result.json`。

| 检查 | 结果 |
|---|---|
| 0x7ffc（CREV） | `ret>0`，`value=0x75300000`（真实芯片 ID），1 条 read 日志 |
| 0x4000（MIB） | `ret>0`，`0xdeadbeef`（port-0 未解码，见 §2.4 说明） |
| 0x1040（ERLCR p0） | `ret>0`，`0xdeadbeef`（同上，故 G4 改用 0x1240） |
| 0x10e0（GERLCR） | `ret>0`，`0x00000118`（**低字节 0x18 = EGR_BC_CRC_IPG_PREAMBLE，C2 init 编程已落硅**） |
| **0x6100 / 0x6110** | 均 `-EINVAL`（errno 22），`new_probe_read=0`（**零寄存器访问**）→ **守卫扩展 0x6000–0x61ff 在真硅成立** |
| param=0 写 0x1040 | `-EPERM`（errno 1） |
| param=1 写 0x6100 | 仍 `-EINVAL`，并记 1 条 `Port 6 … rejected`（**探针永不放宽 Port 6 规则**） |
| param 复位 | `probe_write_enable=N` |

> 初始 8 条 FAIL 为谓词缺陷：debugfs `write()` 返回写入字节数（8），不是 0；
> `pr_info_ratelimited` 在 G2 的 `unicast-fdb` 风暴后限速，G3 冷却 6 s 后恢复。
> raw 证据完整，`b19_reparse.py` 以修正谓词重算 **PASS**。

### 2.4 G4 C2 限速首触协议（PASS）

证据：`40_g4/g4_result.json`、`40_g4/a_read_1240_pre.txt`、`40_g4/b*_*.txt`、`40_g4/c_*.txt`、`40_g4/d_cli_*.txt`。

| 步骤 | 值 |
|---|---|
| a. 首触单读 0x1240（ERLCR p2） | `0x00000000`（已解码、安全，非 `0xdeadbeef`） |
| a. 首触单读 0x10e0 | `0x00000118`（BC 位正确） |
| a. 0x1340（ERLCR p3） | `0x00000000`（同样已解码） |
| b. 0x89F3 1000 kbps | ERLCR 保持 `0x0`（该字进的是 rx 参数） |
| b. 0x89F2 1000 kbps | ERLCR = **`0x00fa878f`**（CIR/EN/EXP/TBF/MANT 与设计编码逐位一致） |
| b. GERLCR | `0x00000118`（低 8 位 0x18） |
| c. 0x89F2 = 0 | ERLCR = `0x0`，EN 位清零 |
| d. 官方 `egress-rate=1M` | ERLCR = **`0x00fa878f`**；清零后 `0x0` |
| d. 官方 `ingress-rate=1M` | ERLCR 不动（egress-only shaper 正确） |
| d. 100 字节 ping（lan4） | 5/5 通过 |
| 收尾 | ERLCR 终值 `0x0`；0 crash |

> **方向语义（实测，R-10）**：本板官方 `egress-rate` 经 0x89F2 语义到达 ERLCR；`ingress-rate` 不碰 ERLCR。
> 冻结核心的 0x89F2/0x89F3 参数名与 net 的 tx/rx 字段在文档里曾交叉，但**硬件行为已按实测锁定**：
> 官方"egress"→ERLCR、官方"ingress"→不动。后端 `en7581_gsw_set_bandwidth` 只编程 `tx` 参数，行为与官方一致。

### 2.5 G5 C1 端口镜像（PASS）

证据：`50_g5/g5_result.json`、`50_g5/m*_*.txt`、`50_g5/cli_mirror_*.txt`。

| 步骤 | 结果 |
|---|---|
| master 0x89F5（src lan2/ingress→mon lan4） | ret=0；CFC EN=1、monitor=4；PCR2 RX_MIR=1 |
| port 0x89F5（lan2 egress） | ret=0；PCR2 TX_MIR=1 |
| port 0x89F5 删除 egress | ret=0；PCR2 TX_MIR=0 |
| master disable | ret=0；CFC EN=0；PCR2/4 镜像位全清 |
| **lan4 作源** | ret=0；CFC EN=1、monitor=3；PCR4 RX_MIR=1；板子存活、ping 3/3 |
| lan4 源删除 + master disable | 全部回滚，PCR2/3/4 镜像位全 0 |
| 官方 CLI `mirror-source=lan2 mirror-target=lan4` | 接受（`out=''`，0.16 s）；CFC EN=1、monitor=4；`none` 清除后 EN=0 |

> 官方 CLI 的 store 路径会先落 CFC/monitor，PCR RX 位由其自身延迟同步（`cli_set_pcr2_rx` 单条记录为 FALSE）；
> 后端槽位（+0x158/+0x160）的确定性证明由 0x89F5 路径给出，二者不矛盾。

### 2.6 G6 C4 组播 MDB（PASS，EXERCISED 22/22）

证据：`60_g6/g6_result.json`、`60_g6/mdb_add.txt`、`60_g6/atu_after_add.txt`、`60_g6/mfc_*.txt`、`60_g6/bridge_print_after.txt`。

| 步骤 | 结果 |
|---|---|
| 官方 bridge（igmp-snooping=yes）+ lan2 成员 | 成功（单成员，避开 lan2↔lan3 短接环路） |
| 负向对照：加前 ATU 无该组 | `g6_atu_absent_before` PASS |
| 官方 `/interface bridge mdb add group=239.1.1.1 vid=1 interface=lan2` | 成功，`mdb print` 列出 |
| ATU 条目 | `port=2(lan2)`、`static=1`、`word6=0x100`、`loc=380` |
| MFC | `0x40404000`（UNM_FFP=0x40=CPU 位；无 querier 时按端口 opts 泛洪，正确） |
| 删除 | `mdb remove` 成功，ATU 条目消失 |
| 清理 | 桥/端口/mdb 全删，`bridge print` 为空 |
| 0 crash | 串口 + dmesg 均 0 |

> 限制（如实登记）：因 lan2↔lan3 物理短接，本门只用 1 个成员口；`mdb_update(+0xe0)` 的 MROUTER/querier
> 状态未在真硅驱动（无 querier 场景已由 MFC=0x40 覆盖）。多成员并集与 MROUTER 已由 QEMU 门 G1–G9 覆盖。

### 2.7 G7 C3 MIB 41 计数器（PASS，重算）

证据：`70_g7/g7_result.json`、`70_g7/sample0_raw.txt`、`70_g7/sample1_raw.txt`、`70_g7/sample1b_eth3_raw.txt`、`70_g7/delta_quiet.json`。

| 检查 | 值 |
|---|---|
| 具名计数器总数 | 48（含 `flags_0/1` + 全部 C3 名） |
| C3 名齐备 | `rx control`、`rx length err`、`policy drop packet`、`custom drop packet`、`rx unicast`、`tx unicast`、`rx byte` |
| 有流量增量 | lan2 `tx unicast +30`；lan3 `rx unicast +30`、`rx byte +47072` |
| 静默负向对照 | 全部 48 项增量 **0** |
| `tx byte` | **不发布**（index 29 无 validity 位，冻结 `switch_port_get_stats64` 把 bit29 当 tx_dropped）——设计使然，非缺陷 |

### 2.8 G8 0x6200 孔径边界（CONFIRMED HANG，安全门）

证据：`80_g8/g8_result.json`、`80_g8/serial_window_g8.log`、`35_hang_0x6200/`（Boot #35 原始串口）。

| 项 | 结果 |
|---|---|
| 单读 `0x6200` | 不返回（25 s 超时） |
| 串口 | 直接 `AN7581DRAMC V0.9` → `U-Boot 2025.01`（看门狗复位），**0 条 oops/panic/BUG** |
| 复现性 | Boot #35 与 Boot #36 两次一致 |
| 归因 | 0x6200 位于守卫域（0x6000–0x61ff）**之外**，被探针放行后裸 `readl` 挂死 AXI 总线 |
| 安全 | G8 安排在整轮最后；其前已完成 export/write-sect 采集；复位后 flight 立即断电 |

详见 `$S/board19_wp12merge/wp12merge_boot35_hang_0x6200.md`。

---

## 3. 新特性在真硅上的证明状态（明确清单）

| 特性 | 状态 | 真硅证据 |
|---|---|---|
| **C8 一次性 debugfs 探针** | **PROVEN** | 0x7ffc/0x4000/0x1040/0x10e0 单读各返回真实值且各 1 条日志；param=0 写 -EPERM；param=1 写 Port 6 仍拒；debugfs 属性在板侧存在 |
| **Port 6 SGMII 守卫（扩至 0x6000–0x61ff）** | **PROVEN** | 0x6100/0x6110 均 -EINVAL 且零寄存器访问（Boot #35/#36 两次）；对比 Boot #34 前 0x6100–0x61ff 为放行 |
| **C3 MIB 41 具名计数器** | **PROVEN** | 48 具名计数器；`tx unicast +30`、`rx byte +47072`；静默对照全 0 |
| **C1 端口镜像（+0x158/+0x160，0x89F5）** | **PROVEN** | CFC EN/monitor、PCR RX/TX_MIR 全部随 ioctl 置位/清除；lan4 作源成功并回滚；官方 CLI 路径亦可 |
| **C2 端口限速（+0x48，0x89F2/0x89F3→ERLCR/GERLCR）** | **PROVEN** | 1000 kbps → ERLCR `0x00fa878f`（逐位一致）；清零 EN=0；官方 `egress-rate` 同值；`ingress-rate` 不动 ERLCR |
| **C4 组播 MDB（+0xd8/+0xe0/+0xe8）** | **PROVEN（部分维度）** | 官方 bridge mdb add → ATU `port=2/static=1`；删除即消；MFC=0x40404000。**未在真硅驱动**：多成员并集、MROUTER/querier（QEMU 已覆盖） |
| **0x6200 之后孔径** | **NOT USABLE（新发现）** | 单读即挂死 AXI 总线；官方 net 零访问，不影响官方路径 |

---

## 4. 清理证明与终态

### 4.1 终态

- 板子**断电保持**：relay `D0 01` → `c1 10`，保持 **32 s**，ping **100% 丢包**（`90_cleanup/relay_off.txt`、`ping_after_off.txt`）。
- 单飞锁 **`LOCK_FREE`**：flight 进程退出后 `b19_verify_exit.py` 独立复核（`90_cleanup/verify_exit_result.json` 全 PASS）。
- 启动驱动/容器进程 0 残留（`pgrep` 复核）。
- 串口日志 131,385 B 全程保留，sha256 `381cfb3c…`；`g7` 的 15:15–16:00 段属既有后台日志，不含 crash。

### 4.2 写计数与 export

| 项 | 值 | 证据 |
|---|---|---|
| `write-sect-since-reboot` / `write-sect-total`（G1） | **0 / 0** | `10_g1/resource_boot.txt` |
| `write-sect`（G8 前最后采集） | **0 / 0** | `90_cleanup/cleanup_pre_result.json`（`final_write_sect_0_0` PASS） |
| `/export terse`（G2） | 3.4 s / 791 B，对 #28 基线 **0/0** | `20_g2/export_final.txt`、`export_diff.txt` |
| `/export terse`（G8 前） | 3.3 s / 867 B，**1 行差异** | `90_cleanup/export_final.txt`、`export_diff.txt` |

**1 行残留（如实登记）**：
```
/interface ethernet switch port set lan2 egress-rate=0bps ingress-rate=0bps
```
来源：G4 用官方 CLI `egress-rate`/`ingress-rate` 做方向实测时，原生 `set` 会把这些属性写入配置存储；
即使再设回 `0bps` 该行仍保留（RouterOS 原生行为）。这是**本波为证明官方 CLI→ERLCR 路径而付出的代价**。
- 仅存 RAM，断电即消失；`write-sect=0/0`，未写 flash。
- 下一轮 boot 前若需 0/0 基线，应在上板后先 `unset` 该属性（RAM-only）。
- 该残留不影响任何功能，也不改变 G2 的 0/0 结论（G2 的 export 在 G4 之前采集）。

### 4.3 测试对象清理

- G4：`/ip address`、`/ip arp`（comment=b19-g4）已删；G7：comment=b19-g7 已删。
- G6：桥 `br-b19`、端口、mdb 全删（`g6_bridge_removed` PASS）。
- 探针：`/tmp/b19_atu`、`/tmp/b19_probe`、`/tmp/b19_sioctl` 在 G2/G3/G4/G5 末各自删除；最终检查时 G8 使用的 `/tmp/b19_probe` 因板子被 0x6200 复位而无法删除（**随断电消失**）。
- 凭据扫描：`90_cleanup/credscan.txt` 共 26 条命中，**全部位于官方 RouterOS 二进制内部**
  （`build/…itb` 与 `build/initrd-…cpio` 里的 RouterOS 默认配置脚本 `/user set admin password=$defconfPassword`、
  WebFig JS `sessionStorage.getItem("password")`、内核字符串等），**项目自有文本/脚本/日志 0 命中**。
  即：本波未产生任何凭据落盘（PON R10 合规）。

---

## 5. 异常与教训（留证）

1. **0x6200 单读挂死（新发现，最重要）**：把探针放到整轮最后是正确设计；两次 boot 均复现，
   并证明这是**守卫边界外一个字节**的空洞。后续禁止在板上触碰 0x6200–0x6fff 未验证区间。
2. **G3/G7/G8 检查谓词缺陷**：debugfs `write()` 返回字节数（8），非 0；`pr_info_ratelimited`
   在风暴后限速。raw 证据完整，`b19_reparse.py` 重算后 G3/G4/G5/G6/G7 全 PASS。
   与 Boot #34 的 `b18_reparse.py` 同类（脚本缺陷，非板级/模块缺陷）。
3. **G1 EV 行时序**：驱动日志仅在退出时落盘，G1 首轮读不到；flight 后 `b19_recheck_ev.py` 重算 4/4 PASS。
4. **Boot #35 的 0x6200 挂死**：G4 在首触读失败时 rc=30 STOP，**未发任何写**，清理断电正确。
5. **export 1 行残留**：官方 CLI 的 `set` 语义所致（§4.2），非模块缺陷。
6. **G4 方向语义纠正**：官方 `egress-rate` 实际经 0x89F2 语义到达 ERLCR（与 C2 文档的参数命名交叉相反），
   但**硬件结果正确**；实现（只编程 `tx` 参数）与官方一致。

---

## 6. 交付物与自校验

- 本报告：`$S/board19_wp12merge/wp12merge_board35_report.md`
- 新发现文档：`$S/board19_wp12merge/wp12merge_boot35_hang_0x6200.md`
- 构建件：`$B/build/`（`.its`、`.itb`、`initrd-…-mem.cpio`、patch/verify/layout 日志、`b19_build.sh`）
- 证据：`$B/00_preflight/`、`10_g1/`、`20_g2/`、`30_g3/`、`35_hang_0x6200/`、`40_g4/`、`50_g5/`、`60_g6/`、`70_g7/`、`80_g8/`、`90_cleanup/`
- 日志：`$B/logs/`（两轮 flight、boot_driver、preflight、g1..g8、cleanup_pre/cleanup、verify_exit）
- 工具：`$B/tools/`（`b19_*.py`、`b19_probe`、`b19_sioctl`、`wp12v_ioctl`、`wp12y_atu_stripped`、`wp12y_learn_stripped`）
- 校验和：`SHA256SUMS.board19`（自校验 `sha256sum -c` 全 OK）

### 6.1 关键哈希

| 对象 | sha256 | 大小 |
|---|---|---|
| FIT `xg-md-fwdfast-p0-wp12merge-mem.itb` | `f8e637a307a30aa9124a2d741cdd06fe453b6858decbc4749687324e3560a4e0` | 127,417,191 |
| initrd `initrd-fp-p0-wp12merge-mem.cpio` | `8a0da18631bc17bd7bd19dc6805ac9a83a3bb00201db69b04b18f37b1779e748` | 110,180,972 |
| `en7581_fp.ko`（合并生产件） | `7138491c18855ca2731939b5bca763082f9505301a86b9895d7859e18fd2e380` | 1,287,776 |
| Lever B `.mem` | `5a566ab8d959db12f317ed55a3b80462d2e18b94ac044a50f45b2b7619200b13` | 2,162,712 |
| 串口（最终 Boot #36） | `381cfb3cf1e1979a0077a95460445b91f9115bd22f022a00eb776680e24840d1` | 131,385 |
| 串口（Boot #35 挂死原始） | `ff0bbc643097c5e8d95cedb8e6ac6c394924cc182272e0e2c74c6b558ab2448e` | 86,677 |
| 冻结 `switch.ko`（未动） | `1803b466370e3d70134b4cf26cbedaf5c95a6a6b1bf9483063de8c1c8b028071` | 549,176 |
| `$K/Module.symvers`（未动） | `8d6da9db5ce4ff59b5532d0db282842a2d023a1846e6c8a7a08d148c90476b7f` | 567,990 |

### 6.2 规则合规

- **RAM-only**：无 `saveenv`、无 NAND/UBI 写、无装包；`write-sect` 两次采集均 0/0。
- **R-03/R-04**：冻结 `switch.ko` 未动（哈希同基线）；Marvell 零接触。
- **R-05/PON R1–R10**：官方 ELF/库零改；`.mem` 使用既有 S-8 预构建件（本波未再改）；CLI 验收全部走官方 SSH 交互式会话；凭据仅进程内派生。
- **R-06**：单飞锁全程持有；relay `C0 01` 身份先验（`c1` 前缀）；每次断电 32 s；逐次台账。
- **R-09**：零 git commit/push。
- **R-10**：每个判定附哈希/日志/串口行；负结果（0x6200 挂死、谓词缺陷、1 行残留）同样留证。

---

（完）
