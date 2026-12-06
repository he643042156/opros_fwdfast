# MANIFEST — 交付清单、验证与排除记录

- 仓库名：`opros_fwdfast`（用户 2026-12-04 命名指令）
- 交付快照时间：2026-12-06（CST，服务器 `ax3lab`）
- 最新快照点：**Boot #51 三合一板级终验（2026-12-06，板级单飞）**
  （FIT `e9b97f20…`/126,866,183 B；装载 0x87000000；G1 **84/84**、G2 **37/37**；rootfs 可用 **15992 KiB**、0 ENOSPC；macsec 官方 标准 MKA 互通 **PASS**、ovpn 官方 add/控制面 **PASS**/数据面 **E**（EBADMSG，待修）、mesh/桥回归 **PASS**；G6 `/export` 0/0、write-sect 0/0、板卡 OFF、锁 FREE；台账 → `f2b6963300da368eb931a8c442d8a9e0b30acae3425710dd08e0727ea5b84538`（+10 行，`WP12S11R12`）；报告 `docs/board/reports/board33_wp12c51/`）
- 上一板级快照点：**Boot #50 上板验收（2026-12-06，板级单飞）**
  （FIT `c8986d49…`/138,042,735 B；kernel `#147`；实际装载 **0x87000000**（0x86000000 被 U-Boot LMB 拒绝）；G1 **91/91**、G2 **35/35**；mesh 真实 L2 + 0x9aaa **PASS**、0x89f1 **E**；macsec/ovpn 内核数据面 **PASS**、官方互通门 **E**（精确阶段留证）；G6 验证 boot **15/15**、write-sect 0/0、板卡 OFF、锁 FREE；台账 `8880507b…`→`139d74e4…`（+13 行，`WP12S11R10`）；报告 `docs/board/reports/board32_wp12c50/`）
- 上一备料快照点（Boot #50 集成，服务器侧）
  （内核 `#147` `1d9d8c86…`/17,089,243 B + `mesh.ko` `f12cb6d7…`/320,992 B + `ovpn.ko` `e59b61cf…`/511,408 B + macsec `a985c919…`/454,456 B；组合 initrd `3383bcd4…`/120,927,380 B（1,578 成员）；FIT `c8986d49…`/138,042,735 B，装载基址 0x86000000；QEMU：模块顺序 12/12 + 0 符号错误、mesh 双客机数据面 4/5+5/5 + 0x9aaa 内核探针、ovpn selftest PASS、macsec open-encrypted + 0x88E5/0x88B5、merge gate 123/123 0 FAIL、最终 FIT loader-shim 精确地址整机 boot；`Module.symvers` 基线 `b2d2f7c8…`/565,219 B；零上板、板卡 OFF）
- 上一快照点（Boot #49）：**bridge2 模块化上板**
  （生产 FIT `b4729890…`/133,886,483 B = 内核 `#146` `b73a1054…`/17,088,750 B（`CONFIG_BRIDGE=n`）+ 独立 `bridge2.ko` `1937f186…`/3,241,824 B（switch 之后装载）；`Module.symvers` 新基线 `00124fcf…`/565,007 B；G0 34/34、G1 83/83、G2 36/36；B-02 frame-types 矩阵 + PVC ACC_FRM + 哨兵 A/B、B-01/IF-07/SW-11/IT-BR-02 V1/V2×5/V5、C1/C2/C5、fp_bridge_active=1、PPP/monitor、C19（mode-0 silent + mode-1×2）全 PASS；G6 验证 boot `/export` 0/0、write-sect 0/0、板卡 OFF、锁 FREE；台账 → `WP12S11R7`）
- 更早快照点（Boot #48）：**items-2/3/4 终局闭环**
  （生产 FIT `6cd30b70…`/127,523,887 B = 内核 `#142` `44b7a414…` +
  packet_hook `315586dc…`（两处，GPL 导出修复）+ `en7581_fp 9b87d899…`；
  fp_bridge_active 板级门 **PASS**（桥 up 后 =1、实 punt 6 帧 →
  `fp_bridge_counter [6,636,0,0]`、dmesg 0 `failing symbol_get`）；
  G0 32/32、G1 74/74、G2 36/36；回归 B-01/IF-07/SW-11/IT-BR-02 V +
  C1/C2/C5 + C19（有界）PASS；IT-BR-01 两相前奏重建+E1 32/32、
  churn 320/320、steady 80/80、板内清洁探针 50/50，均未复现
  （NOT-CLOSED）；B-02(b) 台账行追加；G6 验证 boot `/export` 0/0、
  write-sect 0/0、板卡 OFF、锁 FREE；台账 `9804500e…` → `4c6cb174…`）

- 文件总数：**2266**；总字节：**40,109,156**（约 35.75 MiB）
  —— 统计 **不含本文件 `MANIFEST.md` 与各 `SHA256SUMS` 清单（顶层、`modules/`、报告目录）**（由交付流程生成）。`modules/` 的 233 个文件也不含其自身的 `SHA256SUMS.modules`。

## 1. 分节统计

| 分节 | 文件数 | 字节数 |
|---|---:|---:|
| `base/` | 2 | 3,037 |
| `kernel/` | 45 | 1,653,214 |
| `modules/` | 233 | 4,009,428 |
| `ponwrt/` | 6 | 612,092 |
| `build/` | 39 | 316,240 |
| `harness/` | 65 | 732,805 |
| `docs/` | 1874 | 32,765,680 |
| 顶层（`README.md`、`.gitignore`） | 2 | 16,660 |
| **合计** | **2266** | **40,109,156** |

文档分节（不含各 `SHA256SUMS` 清单）：`docs/notes` 88、`docs/board` 1290（含 board 报告）、`docs/campaign` 69、`docs/exemptions` 7、`docs/handoff` 5、`docs/recovery` 6、`docs/` 顶层 5。合计 1470 = `docs/` 表计 1470。

### 1.0 本次追加快照（Boot #51 三合一终验，2026-12-06）

| 文件 | 变更 | sha256 |
|---|---|---|
| `docs/board/reports/board33_wp12c51/wp12c51_board51_report.md` | **新增** Boot #51 三合一板级终验报告 | `ca7998b1545a308085f76aacd9cdb190fc8de75e991c15701932eb94e98b358e` |
| 同目录 `SHA256SUMS.board51` | **新增** 404 文件文本证据清单（排除 tools 二进制/构建产物；不含本清单） | `553e47500dbbab90d6c62fbb00e1aa86ec35b79e1809a63aa71e532bd226881d` |
| 同目录证据树（G0/G1/G2/macsec/ovpn/mesh/regress/G6 结果 JSON、串口、transcript、判据修正记录） | **新增** Boot #51 全量文本证据 | 见 `SHA256SUMS.board51` |
| 凭据脱敏 | 证据中一次性 ovpn 测试口令替换为 `password=REDACTED` | — |
| `docs/RESEARCH-STATE.md` | 更新 Boot #51 三合一终验判定/§5.3/§6 | 见 `SHA256SUMS` |
| `docs/board/BOARD_BOOT_LEDGER.md` | 追加 Boot #51 条目 | 见 `SHA256SUMS` |
| `docs/campaign/ledger/results.jsonl` | 台账副本（1475 行，batch `WP12S11R12`） | `f2b6963300da368eb931a8c442d8a9e0b30acae3425710dd08e0727ea5b84538` |

### 1.0 本次追加快照（Boot #51 备料，2026-12-06）

| 文件 | 变更 | sha256 |
|---|---|---|
| `build/compat/compat_init.c` | **新增** 修复后 compat init 源快照（新增 `/ros/dev/ovpn` 10:251 节点） | `99d90545350a1e8fe1e13783b3b1d0f150eb89b12f9f2393c29a57b52bbf24de` |
| `build/compat/compat_init_ovpn_node.patch`、`COMPAT_BUILD.txt` | **新增** 6 行补丁与可复现构建记录（改前/改后/对照二进制哈希） | 见 `SHA256SUMS` |
| `build/fit/xg-md-fwdfast-p0-wp12s11r12-boot51.its` | **新增** Boot #51 ITS（装载基址 **0x87000000**；6 区内存映射注释） | 见 `SHA256SUMS` |
| `build/fit/fit_layout_check_boot51.py`、`validate_boot51_qemu.py` | **新增** 6 区布局检查与 QEMU 三重验证脚本 | 见 `SHA256SUMS` |
| `build/initrd/mkinitrd_trim_ovpn.py`、`verify_initrd_boot51.py`、`TRIM_563_CONVENTION.md` | **新增** 5.6.3 裁剪工具、独立成员证明、强制构建约定 | 见 `SHA256SUMS` |
| `docs/recovery/wp12s11r11_ovpn_add_rea.md` | **新增** ovpn add 超时 REA 根因报告（ppp `0x43c60` exit(1)） | `ffce6eed1e0f4afd3e99282f71cffbf54e45f1a9a7e972878cc7ac80a14b07a8` |
| `docs/recovery/wp12s11r12_fit_rebuild.md` | **新增** 本波验收报告（三变更、QEMU 30/30、merge gate、待证） | 见 `SHA256SUMS` |
| `docs/handoff/wp12s11r12_boot51_stage.md` | **新增** Boot #51 装载输入与板级判据 | 见 `SHA256SUMS` |
| `build/README.md`、`docs/RESEARCH-STATE.md`、`MANIFEST.md` | 更新工具索引 / 状态快照 / 统计与 credscan | 见 `SHA256SUMS` |
| 排除 | FIT/initrd 成品（含官方 rootfs）与 QEMU 日志/证据不入库（红线 + 体积；`.gitignore` 防护） | — |

### 1.0 本次追加快照（Boot #50 上板验收，2026-12-06）

| 文件 | 变更 | sha256 |
|---|---|---|
| `docs/board/reports/board32_wp12c50/wp12c50_board50_report.md` | **新增** Boot #50 板级验收报告 | `4bdb7ccb70c6d3c8ec1c953c8dd538c84631ad0c9dbbc045eb8b6f00e19be565` |
| 同目录 `SHA256SUMS` / `SHA256SUMS.board50` | **新增** 293 文件文本证据清单（排除 tools 二进制/构建产物） | `90f9db7f551a2bda11a1e811ed391e2698869557a9d0f15294a018fcbe552cd8` |
| 同目录证据树（G0/G1/G2/macsec/ovpn/mesh/G6 结果 JSON、串口、transcript） | **新增** Boot #50 全量文本证据 | 见 `SHA256SUMS.board50` |
| 凭据脱敏 | 证据中一次性 ovpn 测试口令替换为 `password_REDACTED`（credscan 0 命中） | — |
| 凭据扫描 | `sshpass -p`/`SSHPASS=`/`password=`/私钥头 0 命中；唯一 `token` 命中为内核 dmesg 的 "MPTCP token hash table" 假阳性 | — |
| `docs/RESEARCH-STATE.md` | 更新 Boot #50 上板判定/§5.2/§6 | 见 `SHA256SUMS` |
| `docs/board/BOARD_BOOT_LEDGER.md` | 追加 Boot #50 条目 | 见 `SHA256SUMS` |
| `docs/campaign/ledger/results.jsonl` | 台账副本（1,465 行，batch `WP12S11R10`） | `139d74e47e73ac273a36946ceeb85f475b13ddc770d888333c1b2198d8b1e44d` |

### 1.0 本次追加快照（Boot #50 备料，2026-12-06）

| 文件 | 变更 | sha256 |
|---|---|---|
| `kernel/config/xg-040g-md-realdev.config` | **更新为 #147 精确态**（结束未提交状态） | `3751ad06a53c52f20f7953f4f01ff6eab583a14e091d52a9a4b6ff4e4e5a76d1` |
| `modules/mesh/`（9 源文件 + `tools/mesh_probe.c`） | **新增** 恢复源码树（含 D-1/D-2 修正） | 见 `modules/SHA256SUMS.modules` |
| `modules/ovpn/`（9 源文件 + `tools/ovpn_selftest.c`） | **新增** 恢复源码树（含 D-4/D-5/D-6 修正） | 见 `modules/SHA256SUMS.modules` |
| `docs/recovery/wp12s11r9_mesh_recovery.md` | **新增** mesh REA 恢复报告（`cfd4c114…`） | 见 `SHA256SUMS` |
| `docs/recovery/wp12s11r9_ovpn_recovery.md` | **新增** ovpn REA 恢复报告（`8addcbb0…`） | 见 `SHA256SUMS` |
| `docs/recovery/wp12s11r9_macsec_impl.md` | **新增** macsec 实施报告（`f8492b1a…`） | 见 `SHA256SUMS` |
| `docs/recovery/wp12s11r9_boot50_fit_spec.md` | **新增** Boot #50 FIT 规格（`7c8788cd…`） | 见 `SHA256SUMS` |
| `build/fit/xg-md-fwdfast-p0-wp12s11r10-boot50.its` | **新增** Boot #50 ITS（含 6 区内存映射注释；装载基址 0x86000000） | 见 `SHA256SUMS` |
| `build/fit/fit_layout_check.py`、`fit_member_proof.py`、`verify_initrd.py`、`bootshim.S`、`run_boot50_qemu.sh`、`run_boot50_pair.sh`、`k1_merge_gate_boot50.py` | **新增** FIT/initrd 校验、QEMU hub/双客机与 merge gate 工具 | 见 `SHA256SUMS` |
| `docs/handoff/wp12s11r10_integration.md` | **新增** 本波集成验收报告（构建/FIT/QEMU/门禁/待证） | `7a8484c6c38d5856ab06cda976764b6c8cc86884503df27e4f593a4c0875efb2` |
| `docs/exemptions/wp12s11r10_mesh_ovpn_deviations.md` | **新增** D-1…D-6 偏离/豁免登记（含 REA 证据与回退点） | `011370b8a35edc0e8bfa6a01c878c2bc14639752c343f7b05f88408335c723d0` |
| `docs/RESEARCH-STATE.md`、`MANIFEST.md` | 追加 Boot #50 备料快照与本节 | 见 `SHA256SUMS` |
| `modules/README.md`、`modules/SHA256SUMS.modules`、`SHA256SUMS` | 更新模块清单与校验 | 见文件 |

### 1.0 本次追加快照（Boot #49，2026-12-05）

| 文件 | 变更 | sha256 |
|---|---|---|
| `docs/board/reports/board31_wp12c49/wp12c49_board49_report.md` | **新增** Boot #49 板级验收报告 | 见 `SHA256SUMS.board49` |
| 同目录 `SHA256SUMS.board49` | **新增** 证据清单 | 见文件 |
| 同目录证据树（result JSON / dmesg / transcript / 串口文本） | **新增** Boot #49 全量文本证据（排除工具/构建产物） | 见 `SHA256SUMS.board49` |
| `modules/bridge2/`（41 源文件 + Makefile + `bridge2-vs-intree.patch`） | **新增** bridge2 独立模块树 | 见 `modules/SHA256SUMS.modules` |
| `kernel/patches/0004-kconfig-bridge2-module-deps.patch` | **新增** Kconfig 可见化补丁（`80ac502a…`） | 见 `SHA256SUMS` |
| `kernel/config/wp12s11r7_bridge_n.diff`、`kernel/config/xg-040g-md-realdev-bridge2-module.config` | **新增** `CONFIG_BRIDGE=n` config diff 与 #146 有效配置 | 见 `SHA256SUMS` |
| `docs/campaign/bridge2_fidelity/wp12s11r7_bridge2_moduleization.md` + `wp12s11r7_evidence/` | **新增** 模块化验收记录与 QEMU/REA 证据（47 文件，文本） | 见 `SHA256SUMS` |
| `docs/RESEARCH-STATE.md` | 追加 Boot #49 快照/§12 | 见 `SHA256SUMS` |
| `docs/board/BOARD_BOOT_LEDGER.md` | 追加 Boot #49 条目 | 见 `SHA256SUMS` |
| `docs/campaign/ledger/results.jsonl` | 台账副本（1452 行，batch `WP12S11R7`） | `8880507b9e40b266a65478afb34e43c98a59d95cd4fff0c9feefdf5d3547e067` |

### 1.0 本次追加快照（Boot #48，2026-12-05）

| 文件 | 变更 | sha256 |
|---|---|---|
| `docs/board/reports/board30_wp12c48/wp12c48_board48_report.md` | **新增** Boot #48 板级验收报告 | `e9747ca968a9ff13e3bed168f8785af237bed2fc6876f48850809bd66b68266e` |
| 同目录 `SHA256SUMS.board48` | **新增** 645 文件证据清单 | `cbf52093893a91b98baec5abebe898c30e8c2d5c73e1bc658d76402157c3879a` |
| 同目录证据树（serial logs / result JSON / transcripts / phase2 文本） | **新增** Boot #48 全量文本证据（排除大二进制） | 见 `SHA256SUMS.board48` |
| `docs/campaign/bridge2_fidelity/wp12s11r5_fp_bridge_active_fix.md` | **新增** item-3 fp_bridge_active 修复验收 | `8151bea01d6612b8b6d7373c2e71072dac628f9da631836c3f1c9095a6d18186` |
| `docs/campaign/bridge2_fidelity/wp12s11r5_vtu_semantics_recheck.md` | **新增** item-4 B-02(b) VTU 语义复核 | `c5be25bc8c8b1bf2551b723e99e49abb0302b645d0916b869bdc71ab7fe52c0f` |
| `docs/exemptions/wp12s11r5_fpba_gpl_export_s1.md` | **新增** S-1 条目 `S1-WP12S11R5-FPBA-01` | `0abc8e0e4f9c9082a9a9eaa25412af664879955578b22372d1b38812710a9393` |
| `modules/packet_hook/wp12s11r5_log_message_gpl_export.patch` | **新增** 单行 GPL 导出补丁 | `8bb7c7fa2cd48ac9fa132a8e9de13f7490e1b7dfc6cf621e1cf950254ee8b9f8` |
| `modules/packet_hook/log.c` | 更新 `EXPORT_SYMBOL(log_message)` → `_GPL` + 注释 | `d846badb8a683542e30498dda5b0fa13c656e49fec0d9cbd4c126a4d0bbe8c0f` |
| `docs/RESEARCH-STATE.md` | 追加 Boot #48 快照/§11 | `7bf88c538f9f87927cdc362432dd57778e8814c3738bbcf3e7fb9946e9e20087` |
| `docs/board/BOARD_BOOT_LEDGER.md` | 追加 Boot #48 条目 | `e574ddddf5726734702e6292d0da43c8a429b31ab3a1ee3479e8baad4d7de344` |
| `docs/campaign/ledger/results.jsonl` | 台账副本（1,441 行，batch `WP12S11R5`） | `4c6cb1746da6da7721dc9ff8bf39dfd201e6bfd6b093de16794c860d34d930aa` |

### 1.0 本次追加快照（Boot #47，2026-12-05）

| 文件 | 变更 | sha256 |
|---|---|---|
| `docs/board/reports/board29_wp12c47/wp12c47_board47_report.md` | **新增** Boot #47 板级报告 | `7209c05289793cc18d7f94c5fe8d59376f092411243b63b06854dbd275440c67` |
| 同目录 `SHA256SUMS.board47` | **新增** 315 文件证据清单（排除临时 __pycache__） | `7f9c4cc753672610c9a5e651fa367d2feeabfe8ee2406d0493b667dc66913f1e` |
| `docs/campaign/bridge2_fidelity/wp12s11r3_bridge2_frametypes_fix.md` | **新增** B-02 frame-types REA/修复设计 | `d9a782625e0fd94f84e6b466b8c6bed0554ee767f5ca82cadca0f82e6810367e` |
| `docs/campaign/bridge2_fidelity/wp12s11r4_b02_fix_impl.md` | **新增** B-02 实施与 QEMU 验收 | `dddfa23d813bb57ec80140f0ad21de960d10b258b19351e6716fc2f3eb4c367d` |
| `docs/campaign/punt_race/wp12s11r3_punt_harness.md` | **新增** IT-BR-01 统计 harness 交付 | `d63398fbf5ebc2f14c55ded131735f0c7197de354cf9a0a273d0ab256142c993` |
| `docs/notes/wp12s11r4_canonical_tree_consolidation.md` | **新增** canonical 树合并/字节复现记录 | `1f86364d70b7fda3d2c7eb3f133f8a731d032de50dc4cc057e0140569f07983e` |
| `docs/exemptions/wp12s11r3_bridge2_frametypes_s1.md` | **新增** S-1 条目（模块草稿） | `61546c3d38bb0702ac2de10b13b1f443f343c80a175b13f4718675a0b87307f5` |
| `docs/exemptions/wp12s11r4_b02_module_sentinel_s1.md` | **新增** S-1 条目 A 模块 + B 内核哨兵 | `e7238bbc29b06abe975a95c1923bd5ae9b1e961d57cfb9b63ff8bd8d342f7c9c` |
| `kernel/patches/0003-ros-bridge2-switch-group-16bit-sentinel.patch` | **新增** bridge2 16 位哨兵补丁（`#142`） | `0defc0b72fa92a29dcd9d9e1eb301130c611a57ce4e969e810f07d60d72be338` |
| `modules/en7581_fp_work_lag/patches/wp12s11r4_b02_pvc_acc_frm.patch` | **新增** B-02 模块补丁 | `71673605cde11113e9a0968f5295effd60217d6b402f0f29a4e8add9ca91569d` |
| `modules/en7581_fp_work_lag/en7581_gsw.c` | 更新到 B-02 PVC ACC_FRM 版 | `0b19e2cffa6aad4441da1bc0deb06d062ffd33ff8ac73ff2e2680e6a66ed1705` |
| `harness/punt_race/` | **新增** 板级 harness 脚本与仪器补丁（14 文件） | 见仓库 `SHA256SUMS` |
| `docs/campaign/ledger/results.jsonl` | 台账副本（1,432 行，batch `WP12S11R4`） | `9804500ea7431e9131213c20db350ce9ce53f3eb7df54f500e0835ae91196cad` |
| `docs/RESEARCH-STATE.md` / `docs/board/BOARD_BOOT_LEDGER.md` | 追加 Boot #47 终态/条目 | `8bd13818…` / `d37078b3…` |
| `kernel/PATCHES.md` / `modules/README.md` / `docs/README.md` / `README.md` | 基线/索引更新 | `813abc80…` / `a2257d83…` / `8e3c034a…` / `71ada3e6…` |

### 1.1 本次追加快照（S-10 战役收口，2026-12-04）变更文件

| 文件 | 变更 | sha256 |
|---|---|---|
| `kernel/patches/0001-ros-compact-link-notify.patch` | **新增** IT-BR-02 S-1 内核补丁（`#141`，1 行逻辑 + 注释） | `603e548e42a5baa91a085892b548e3dde3c7a514daa84dda9935280736a8be38` |
| `kernel/PATCHES.md` | 追加 §7（compact 通知补丁 + `#141` 基线说明/回退） | `9a07063ce97b57e54f73f7aa6489b2080cfefde1e533557e0c1bbf9e8eb53af4` |
| `modules/en7581_fp_work_lag/patches/wp12c19u_bond_del_reprogram.patch` | **新增** C19 teardown 后端补丁（3 hunk，SSP 翻译 + 无条件重放） | `ccbd0cf38671f0be2289046d338fc8cafab787083e968e286c51b65162f11c52` |
| `modules/packet_hook/patches/wp12s10_packet_hook_rx_tap.patch` | **新增** DHCP RX tap 修复补丁（182 行） | `65e2a256c8c351e3f620ef7ee58d0d1b370cad3b3b414045f755ef8c0080927e` |
| `modules/en7581_fp_work_lag/en7581_gsw.c` | 更新到 C19 teardown 修复版 | `907427d75272376ac4a85704616392b0c41952ed51b94a4d774819e9be896bed` |
| `modules/packet_hook/main.c` | 更新到 DHCP RX tap 修复版 | `23aa51b2e518ededa0cc0dd908038ac5f20e142da554d961fe80155f9e6c3547` |
| `modules/README.md` | 更新终态（168 文件、`5b900d15…`/`b6f4d15f…`、两处补丁说明） | `52116b278396f30891e7bb281b4e912f0d28469ddf36c5f69b41d61a251635a0` |
| `docs/RESEARCH-STATE.md` | 重写为 S-10 战役终态（`#141`、PARTIAL 0、四修复门、7 缺口、开放项） | `0de1c491fa85bd7c4388c849e744042a9aed340a630bb0480dd097b9de85c7b9` |
| `docs/NOTES_WP7_REALDEV.md` | 追加 Boot #42 终态小节 + S-10 WireGuard 私钥语义更正 | `b8b7da90d8339e5ff24de03f0b308b441423a35024a32fc28a85e18144846c38` |
| `docs/AGENT_RULES.md` | 更新到含 S-10 的规则版本 | `327ed0dc878611d9896dbf9ef9a7432da8e94e9406c6ca62d21afd032d2a69a2` |
| `docs/board/BOARD_BOOT_LEDGER.md` | 追加 Boot #42 条目 | `d5807fbae18a7bc3362a9f9d07244002203fa3140c1eafdade95b623fab81ded` |
| `docs/exemptions/wp12e_baseline_exemptions.md` | 追加附录 C（S-10-1/2/3 登记） | `6be251aaabe7a2af6596604e75be4135682d473fe04c0ab5a74c8aca3a93faf4` |
| `docs/README.md` | 索引更新（S-10 战役、Boot #42、wp12c19u） | `ca0a6925651fdf0c076b115a643cd7b2c41e1f68d9b2e980a417f483a4ac72c7` |
| `README.md` | runbook 更新（`#141`、最终模块哈希、bonding 并集、Boot #42 门禁） | `40887da4344173cc54eea3865267ae4dda9da4baa20a21d255fe138695294c2b` |
| `docs/notes/wp12c19u_bond_del_reprogram_notes.md` | **新增** C19 teardown REA/补丁/QEMU/真板报告 | `f146404a6b0cd73a670b7567f1c9b0ff7bd04c324f6a4505571d993794286fde` |
| `docs/board/reports/board25_wp12c42/wp12c42_board42_report.md` | **新增** Boot #42 板级报告（4 次启动、修复门、B42 批次） | `c2ef0663e9a6b31c9c45573eafcf60acfd5d6acee64d2841740be7b538057d1c` |
| `docs/campaign/campaign/wp12s10_partial_closure_20261204/wp12s10_partial_inventory.md` | **新增** 97 行 PARTIAL 清点/分类/处置 | `067365e644bd8f0506004f51e6b7ad6c1ac8bfb404964fc263fa87be14b34935` |
| 同目录 `wp12s10_reclass_register.md` | **新增** 34 行 B 类改判 + 3 行 C 类 SUPERSEDED 登记 | `703c08c112e726ee3e6ba97433cd24282646b5794dbceef9e6d9a802a7dfb166` |
| 同目录 `wp12s10_itbr01_rx_burst_rea.md` | **新增** IT-BR-01 根因复核 | `8f8403550527b203a6144c740084f3b3b8d7303e2ba6dd5385c6c0d8cec68f9b` |
| 同目录 `wp12s10_itbr02_vlan_addr_rea.md` | **新增** IT-BR-02 定因 | `e2260eb5bea5a35d7ebf36c18803f1e3dd231c49c59f76d5477b0f3ca2f04ea6` |
| 同目录 `wp12s10_itbr02_discriminator.md` | **新增** IT-BR-02 stock vs 我方判别实验 | `c02cb454ad2b141f452cfaf88c6fbc67f94ff9397318f903638e5effe92f2fac` |
| 同目录 `wp12s10_itbr02_fix_design.md` | **新增** IT-BR-02 修复设计/实施（S-1） | `f5115906798dbba3e1e77155398ff54db81433ccb4f026e42f1809928e5f6176` |
| 同目录 `wp12s10_dhcp_ipv6_fix.md` | **新增** IT-DHCP-01/IPv6-01 根因与 QEMU 复验 | `432d17cb790956081f546b1c077d97ed3f9347be9d836c31056a81e054043e6f` |
| 同目录 `wp12s10_rerun_campaign_plan.md` | **新增** A 类 58 行重跑计划与 QEMU 预验证 | `73b0d281d820011c465cc7b440b85faa55717990f406d468aaceb71e2ea2e62c` |

### 1.2 本次追加快照（K1 PPP 生命周期修复 / Boot #43，2026-12-04）

| 文件 | 变更 | sha256 |
|---|---|---|
| `kernel/patches/0002-ros-ppp-siocgpppstats-44b.patch` | **新增** K1 `SIOCGPPPSTATS` 44 B 对齐补丁 | `422700654356c0bc25c5c376f1a7eae51019f1db308c537254232ae11054b153` |
| `kernel/PATCHES.md` | 追加 §8（K1 补丁、官方证据、根因、验证、回退） | `0f06325c8ea8b75b482bcef0b856c1a09721b7100b0dd98284766aa537314ca8` |
| `docs/exemptions/wp12c43_ppp_generic_k1_exemption.md` | **新增** K1 S-1 豁免条目 | `84f6dcddf853b84b6ed3d611839a8be5f2d385dee06912b28f50dd96a2b4b453` |
| `docs/notes/ppp/wp12s10_ppp_lifecycle_wedge_rea.md` | **新增** 根因 REA（K1 权威输入） | `77bc67abb82ce6a50c6365adbc1e9abd975b868f24840565ce725991d9b17f4b` |
| `docs/notes/ppp/wp12s10_ppp_got_trigger.md` | **新增** 触发器定位/确定性复现（K1 权威输入） | `e85681d7c98545f00ca0d897c587fe3c941adef48be5e2e7d6dea3ea8ba9441d` |
| `docs/board/reports/board26_wp12c43/wp12c43_board43_report.md` | **新增** Boot #43 波次报告（QEMU+板级+台账+仓库） | `95acca9358a141903453ddd43b3b7d0835121c26e1e4b34d3c9afebd2ffdcfcd` |
| `docs/board/BOARD_BOOT_LEDGER.md` | 追加 Boot #43 条目 | `74eecc458b369cc3a89776c1a618ae57317b48fef45d74f3dd102349e761b8bc` |
| `docs/RESEARCH-STATE.md` | Boot #43/K1 终态：PPPoE 家族 CLOSED、5.1 小节、基线表 | `8227b4ace49af97d403d8142f8e8933a73d8f2ae491be6b1b81415b6355cb05e` |
| `docs/README.md` | 索引更新（K1、Boot #43、ledger 快照） | `a60d19934b1db0ecc929ba3a60c897da3f4796497f109f725b3a970f342475b2` |
| `docs/campaign/ledger/results.jsonl` | **新增** 台账全量快照（BOOT43 +4 行） | `7bdb95de95c126492119f8b9cb35dd80390769cd769457162454b9152475bffc` |
| `docs/campaign/ledger/README.md` | **新增** 台账快照说明（来源/哈希/追加行） | `7692339e9173625899facf953f03e84956961c8d7f8781a9b99d7eaa88519f25` |

制品（不入仓库，哈希登记）：K1 `ppp_generic.ko` =
`6f9851ac…`/556,816 B；Boot #43 FIT =
`13b17800…`/127,519,347 B；板级 initrd = `fc1a9c71…`/110,283,124 B；
QEMU initrd = `59376287…`/113,585,792 B。

说明：Boot #42 的完整证据树（串口日志、原始 JSON、`attempts/`、pcap）仍在实验室服务器
`$S/board25_wp12c42/` 与 `$S/partial_closure/`；仓库按既有结构仅保留文本报告。
`docs/board/reports/board24_wp12c41/` 未变（与服务器逐字节相同，`8aba6f9a…`）。

### 1.3 本次追加快照（S-11 验收，2026-12-05）

| 文件 | 变更 | sha256 |
|---|---|---|
| `docs/board/reports/board27_wp12c44/wp12c44_board44_report.md` | S-11 验收报告 | `44c6a21d520ecfbf4b951b7ef3b4a5a58d7d1306635f3d3bb8368e0d8a6bd072` |
| `docs/board/reports/board27_wp12c44/peer_caps.json` | PRE-01 对端能力 | `4ac46a645273e4ead302402a2b0145c1ad71300ce24d62c054b322ae5ff56275` |
| `docs/board/reports/board27_wp12c44/ledger_append.json` | 台账追加快照 | `de7f9c6af26e937c52d40f576291df862121164343b39cf484b4aa70ea3e0080` |
| `docs/board/reports/board27_wp12c44/g6_boot45_verify.json` | Boot #45 G6 复核 | `a6d9806abbd0c46499561a03138a3f33229d3e0ef44bdd228bec944d5b25b29d` |
| `docs/board/reports/board27_wp12c44/g6_result.json` | Boot #44 G6 | `f79bc2700c42fd19fe8c415f6c60939cbaa3638e4e21488edfbfb48537f0bb5a` |
| `docs/notes/acceptance/wp12s11_acceptance_plan.md` | S-11 验收计划 | `9371d9abd8edb2614c0e496cb6845269feb0b91490899bb056075d4fc98116b7` |
| `docs/campaign/ledger/results.jsonl` | 台账全量快照 | `c72c351f22fccdbcd8452b471e24928f430ca92148ffbb5f55f7c329542ebdbe` |
| `docs/campaign/ledger/README.md` | 台账快照说明 | `650a9f9709c6f4a7e1b2964caf2738ce21649100f2abb178edbc7f1f533ac224` |
| `docs/RESEARCH-STATE.md` | 追加 §8 + 快照点 | `c95790d8c8f3ea2d1f6a27337a581718b5dbe537e1986f46b32dc2d08f845c9c` |
| `docs/board/BOARD_BOOT_LEDGER.md` | 追加 Boot #44/#45 | `8df073c39dd2a87c429129bee67a436b197fe5aa5865e5cad0c06ffba09d8d5c` |

### 1.4 本次追加快照（短接线闭环 / Boot #46，2026-12-05）

| 文件 | 变更 | sha256 |
|---|---|---|
| `docs/board/reports/board28_wp12c46/wp12c46_board46_report.md` | Boot #46 板级报告（六 E 项、IT-BR-01 E1、重接线项、IP6-04、G6） | `1b83dc4a4f94cb41c650c53ca71e77495352737fddc0543961cd30bd85d1761b` |
| `docs/board/reports/board28_wp12c46/SHA256SUMS.board46` | 证据自校验清单（583 文件，`sha256sum -c` 0 fail） | `6d7e358efee49fe5a4ce56275262a01c58ccb44a8b6e9e2508cc537266cce82e` |
| `docs/campaign/ledger/results.jsonl` | 台账全量快照（含 REA 3 行 + 本波 15 行，append-only） | `5eab6aa67b70889144034369cab11b90a26bc92c7ddb293eba892f8a4d9a3505`（821,402 B，1,424 行） |
| `docs/RESEARCH-STATE.md` | 标题/快照点、§6 IT-BR-01、§8 E 注记、新增 §9 短接线闭环 | `bf207c37af7bb5df0b19cdea72f8959765f77e5b82952d8ca6693940142fd559` |
| `docs/board/BOARD_BOOT_LEDGER.md` | 追加 Boot #46 / #46b / #46c | `d5cef34cd8a0cdea84a5af42ec20ca8da3fc469a7d598fe922fefdeeeafe34e5` |

> 台账前置状态：本波开始时 canonical `$C/results.jsonl` = `c72c351f…`（1,406 行）；REA 波次 3 行（batch `WP12S11R2-REA`）此前只写入了 repo 副本。本波按 append-only 将 3 行补入 canonical（前缀 `sha256(pre[0:804733]) == c72c351f…` 验证通过），再追加 15 行（batch `WP12S11R2`），得到 `9f83d44f…`（1,409）→ `5eab6aa6…`（1,424）。

## 2. 关键哈希

| 对象 | sha256 |
|---|---|
| 内核主补丁 `kernel/patches/0001-*.patch` | `57acfd07726617f9cb59c3672546bdb1d3180e97196dc0bd4dab1b1ed6d46802` |
| IT-BR-02 内核补丁 `0001-ros-compact-link-notify.patch` | `603e548e42a5baa91a085892b548e3dde3c7a514daa84dda9935280736a8be38` |
| PONWRT 树补丁 `ponwrt/patches/0001-*.patch` | `7bcaadc7b8c9cf9d40929ec0fbc65395eaeb0b9643951942531cf929ec7f63df` |
| realdefconfig `kernel/config/xg-040g-md-realdev.config` | `7c5050306fa792d1ba1e61dc566f210c104f33a8ad6feae6d527977f2613da98` |
| 内核基线 `Image.gz`（`#141`，外部产物，不在仓库） | `6b8e4630bafb55866d84892e691b968b6c369879eb8eee0c320da38231cae007` |
| 上一内核 `Image.gz`（`#140`，外部产物，可回退） | `14d272659463982a4a84d2da1a46055e3d69b9bcdd88dd1bd61848d057e92e73` |
| 最终后端源码 `modules/en7581_fp_work_lag/en7581_gsw.c` | `907427d75272376ac4a85704616392b0c41952ed51b94a4d774819e9be896bed` |
| 最终后端 `en7581_fp.ko`（外部产物） | `5b900d15a6c4d38b86903bd75bb66cc7370cf257115282e17c1b758dcb813ce0` |
| packet_hook 源码 `modules/packet_hook/main.c` | `23aa51b2e518ededa0cc0dd908038ac5f20e142da554d961fe80155f9e6c3547` |
| `packet_hook.ko`（外部产物） | `b6f4d15f812e7e6af33368b5f411f5c8224d2a6543be13d41243859763035a76` |
| 最终 `switch.ko`（外部产物） | `678f0e0d5a411cc49843566a5879099691b66d1dbcebfee0603ebe727aa9f039` |
| patched `bonding.ko`（外部产物，C19R + D-3 并集） | `f684d450bb3f2853adb200fbb96e25c0836951f2f418972beafa527fbd372dac` |
| Boot #42 FIT（外部产物，不在仓库） | `96ea3aa1bc6806151d8e960127020ac203f46e3cff46354cc1f1a3c73e202e3d` |
| Boot #42 initrd（外部产物，不在仓库） | `d33ff97e11e386e96fd76e92b4af570bec7a49ae84fa80e2eae93a268da4ab90` |
| QEMU DTB fixture | `7c1859f68ea7ea73b70d207f0d8b630ec03554ceec5218d3190d0fdc2e049d14` |
| 验收台账 `results.jsonl`（外部输入，append-only） | `0df2f2496f185773efb787102ce13a267946574455d7a0b966980d68d28caa5c` |
| 能力矩阵 `docs/SWITCH_OFFLOAD_CAPABILITY_MATRIX.md` | `a58abb4e233f04f1ce09a161b3d2158ae25c997d872e4d253b6b171e7a62a673` |
| Boot 总账 `docs/board/BOARD_BOOT_LEDGER.md` | `d5807fbae18a7bc3362a9f9d07244002203fa3140c1eafdade95b623fab81ded` |
| 终态快照 `docs/RESEARCH-STATE.md` | `0de1c491fa85bd7c4388c849e744042a9aed340a630bb0480dd097b9de85c7b9` |
| NOTES `docs/NOTES_WP7_REALDEV.md` | `b8b7da90d8339e5ff24de03f0b308b441423a35024a32fc28a85e18144846c38` |
| 规则 `docs/AGENT_RULES.md` | `327ed0dc878611d9896dbf9ef9a7432da8e94e9406c6ca62d21afd032d2a69a2` |

## 3. 验证记录

| 验证 | 命令 | 结果 |
|---|---|---|
| 全仓库哈希 | `sha256sum -c SHA256SUMS` | **0 fail**（生成后复核） |
| 模块树哈希 | `cd modules && sha256sum -c SHA256SUMS.modules` | **0 fail**（生成后复核） |
| IT-BR-02 内核补丁反向 dry-run | `patch -p1 --dry-run -R -d $K < kernel/patches/0001-ros-compact-link-notify.patch` | **rc=0**；`checking file net/core/rtnetlink.c`；`$K` 中 `.version=141`、`rtnetlink.c:4526` 为 `0x80000000u`（正向 roundtrip 见战役 `patch_roundtrip.txt`） |
| C19 teardown 补丁字节复现 | 临时目录放基线 `en7581_gsw.c`（`3678fccd…`），`patch -p1` 应用 `wp12c19u_bond_del_reprogram.patch` | 产物 sha256 **`907427d7…`**，与修复快照逐字节相同；dry-run rc=0 |
| DHCP RX tap 补丁字节复现 | 临时目录放 `main.c.wp12s10.orig`，`patch -p7` 应用 `wp12s10_packet_hook_rx_tap.patch` | 产物 sha256 **`23aa51b2…`**，与修复源码逐字节相同；dry-run rc=0 |
| 构建产物扫描 | `find ... -name '*.o' -o -name '*.ko' -o -name '*.cmd' -o -name '*.mod' ...` | **0** |
| 大文件扫描 | `find ... -size +20M` | **0** |
| 符号链接扫描 | `find ... -type l` | **0** |
| ELF 二进制扫描 | `file` 全量扫描 | **0 个 ELF**；唯一二进制为 `harness/fixtures/virt-qemu-2g2c.dtb`（7,680 B，QEMU virt fixture） |
| 容器/镜像扫描 | `*.mem`、`*.npk`、`*.itb`、`*.cpio`、`*.qcow2` | **0** |

## 4. credscan 记录（零容忍）

扫描范围：本次新增/修改的全部文件（14 个文档/补丁 + 8 个战役文档 + 板级报告 +
规则/台账/清单）。模式包括 `password`、`passwd`、`token`、`secret`、`credential`、
`ROS_PASSWORD`、`SSHPASS`、`sshpass -p`、`BEGIN ... PRIVATE KEY`、`ADMIN_PW`、
`PPP_PASS` 等（大小写不敏感）。

### 4.1 命中并排除（未进入仓库）

| 文件/目录 | 命中内容 | 处置 |
|---|---|---|
| 服务器 `$W` / `$S` 下的原始证据 | 串口/transcript/pcap/qemu 控制台 | **不复制**（仓库只收文本报告） |
| 修复波临时凭据/密钥材料 | QEMU 互操作测试密钥 | **不复制**；报告只保留哈希/路径 |
| `cli_test_726` 台账/运行环境 | 凭据派生脚本、`rosenv.sh`、m3b harness | **不复制**（既有排除） |

### 4.2 保留但为假阳性（无凭据值）

- `docs/NOTES_WP7_REALDEV.md`：既有 `$ROS_USER`/`$ROS_PASSWORD` 环境变量名与
  `token`/`ctokens` 术语；文档明确“never hardcoded/never guess”，无明文值。
- `docs/AGENT_RULES.md`：规则文本中的 `GitLab token`、`SSHPASS`、“密码/私钥不得写入”
  等说明；无值。
- `docs/board/BOARD_BOOT_LEDGER.md`：`token` 术语（探针/命令解析）。
- `docs/campaign/.../wp12s10_rerun_campaign_plan.md`：`"BEGIN PRIVATE KEY"` 为
  PKCS#8 格式字符串要求；`secret` 为 PPPoE profile 命令术语；无密钥材料。
- `README.md`/`MANIFEST.md`：本文档自身的扫描模式说明。

### 4.3 结论

- 本次增量扫描 **35 行命中，全部为上述占位符/术语/说明**；
- `grep '-----BEGIN'` 除本 MANIFEST 自身的模式说明行外 **0 命中**；无任何私钥块；
- K1/Boot #43 增量扫描（11 个新增/修改文件 + ledger 快照）：13 行术语/说明命中，
  全部为占位符/文档文本；**0 真实凭据**（ledger 不含 PPP 测试口令，`password=` 0 处）；
  `(password|secret|token|key)[:=]<12+ 字符值` 形态 **0 命中**；
- `PRIVATE KEY` 实际材料：**0**；`*.pem` / `*.key` / `id_rsa*`：**0**；
- 短接线闭环增量扫描（Boot #46：`docs/board/reports/board28_wp12c46/`、
  `docs/RESEARCH-STATE.md`、`docs/campaign/ledger/results.jsonl`、
  `docs/board/BOARD_BOOT_LEDGER.md`）：**17 行命中，全部为既有台账中的
  RouterOS 测试 ID/术语/说明**（`TC-ROOT-PASSWORD`、`TC-PPP-SECRET`、
  `token`、`no credentials written`、`expire-password` 等），**0 真实凭据值**；
  `password=` / `SSHPASS=` / `rosenv` 赋值形态与 `BEGIN … PRIVATE KEY`
  实际材料 **0 命中**；
- **本次增量 0 凭据命中（零容忍通过）**。

### 4.4 Boot #48 增量扫描

- 范围：Boot #48 新增/修改（报告目录 645 文件、三份文档、packet_hook
  补丁与 `log.c`、`RESEARCH-STATE.md`、`BOARD_BOOT_LEDGER.md`、台账副本）。
- `grep -rInEi 'password|passwd|token|secret|credential|SSHPASS|sshpass|
  BEGIN.*PRIVATE KEY|ADMIN_PW|PPP_PASS'`：26 行命中，全部为既有术语/
  测试 ID/内核文案：`MPTCP token hash table`（内核 dmesg）、
  `/ppp secret remove`（清理命令词）、台账既有 `TC-ROOT-PASSWORD`/
  `TC-SYSTEM-SWOS-PASSWORD`/`TC-PPP-L2TP-SECRET` 测试 ID、
  `BOARD_BOOT_LEDGER` 的 `token` 术语；无任何真实凭据值。
- 强模式 `(password|passwd|secret|token)[[:space:]]*[:=][[:space:]]*
  [A-Za-z0-9_./+-]{12,}`：**0 命中**；`BEGIN ... PRIVATE KEY` 实际材料：
  **0**；`*.pem`/`*.key`/`id_rsa*`：**0**。
- 结论：本次增量 **0 真实凭据（零容忍通过）**。

### 4.5 Boot #49 增量扫描

- 范围：`modules/bridge2/`、`kernel/patches/0004-…patch`、两份 `kernel/config/` 文件、`docs/campaign/bridge2_fidelity/wp12s11r7_bridge2_moduleization.md` 与 `wp12s11r7_evidence/`（47 文件）、Boot #49 报告目录、`RESEARCH-STATE.md`、`BOARD_BOOT_LEDGER.md`、台账副本。
- 弱模式（`password|passwd|token|secret|credential|SSHPASS|sshpass|BEGIN.*PRIVATE KEY|ADMIN_PW|PPP_PASS`，大小写不敏感）：模块化证据增量 **5 行命中**，全部为内核文案/配置符号：`MPTCP token hash table`（QEMU 控制台 ×3）、`CONFIG_SECRETMEM is not set`（dotconfig ×2）；无任何真实凭据值。
- 强模式 `(password|passwd|secret|token)[[:space:]]*[:=][[:space:]]*[A-Za-z0-9_./+-]{12,}`：**0 命中**；`BEGIN … PRIVATE KEY` 实际材料：**0**；`*.pem`/`*.key`/`id_rsa*`：**0**。
- Boot #49 报告目录增量：串口/dmesg/transcript 中 `password`/`secret` 术语均为测试对象名或内核文案；台账行不含凭据值。
- 结论：本次增量 **0 真实凭据（零容忍通过）**。

### 4.4 本波增量（Boot #50 备料，2026-12-06）

- 扫描范围：本波新增/修改的源文件（`modules/mesh/`、`modules/ovpn/`）、恢复报告、集成报告、豁免记录、ITS/工具脚本与状态文档。
- 模式：`password`、`passwd`、`token`、`secret`、`credential`、`SSHPASS`、`ROS_PASSWORD`、`sshpass -p`、`BEGIN ... PRIVATE KEY`（大小写不敏感）。
- 结果：**0 条真实凭据命中**（共 9 行说明性术语/占位符：集成报告与 ovpn 恢复报告中的 `password=<一次性>`、扫描模式自身的文字、MANIFEST 假阳性说明；均不含任何值）；`-----BEGIN` 私钥块 **0**。
- 证据：`build/fit` 仅含脚本/ITS；未提交 FIT/initrd/日志/二进制（`.gitignore` 排除）。


### 4.6 本波增量（Boot #51 备料，2026-12-06）

- 范围：`build/compat/`、`build/fit/*boot51*`、`build/initrd/{mkinitrd_trim_ovpn.py,verify_initrd_boot51.py,TRIM_563_CONVENTION.md}`、`docs/recovery/wp12s11r11_ovpn_add_rea.md`、`docs/recovery/wp12s11r12_fit_rebuild.md`、`docs/handoff/wp12s11r12_boot51_stage.md`、`build/README.md`、`docs/RESEARCH-STATE.md`。
- 弱模式（`password|passwd|token|secret|credential|SSHPASS|ROS_PASSWORD|BEGIN.*PRIVATE KEY`，大小写不敏感）：**1 行**命中为 `validate_boot51_qemu.py` 的 `OVPN_TEST_PASSWORD` **环境变量名**（默认占位 `testonly`，无真实值）；REA 报告中 1 行为字段名列表（`user/password`），无值。
- 强模式 `(password|passwd|secret|token)[[:space:]]*[:=][[:space:]]*[A-Za-z0-9_./+-]{12,}`：**0**；实际 PEM 材料：**0**（`-----BEGIN` 仅出现在本 MANIFEST 的模式说明行）；`*.pem`/`*.key`/`id_rsa*`：**0**。
- 结论：本次增量 **0 真实凭据（零容忍通过）**。

## 5. 明确排除的内容及原因

| 排除项 | 原因 |
|---|---|
| 官方 RouterOS 7.26beta7 bundle/rootfs（`/nova/bin`、`/nova/lib`、console `.mem` 原件） | 版权/许可；用户自备 |
| `.mem` 二进制 | 红线；仅保留 memtool 与结构文档 |
| FIT/ITB、initrd 成品（含官方 rootfs 成员） | 红线 + 体积；仅保留组装/替换工具 |
| 串口日志、QEMU 控制台、`evidence/`、`logs/` 目录、pcap | 运行证据，体积大；仅保留文本报告 |
| 旧模块基线 `en7581_fp/`、`en7581_fp_work_c*`、`en7581_fp_merge`、各 `wp12c*_qemu` 工作树 | 避免误构建；最终后端只有 `en7581_fp_work_lag/` |
| `BOARD_BOOT_LEDGER.md.bak_*` | 历史备份，非当前记录 |
| PONWRT 根目录 `private-key.pem` / `public-key.pem` | 上游签名密钥，红线 |
| 凭据读取/派生 harness（见 §4.1） | 红线 |
| 构建产物（`*.o`、`*.ko`、`*.cmd`、`*.mod`、`Module.symvers`、`modules.order` 等） | 仓库卫生；`.gitignore` 持续防护 |
| 任何 >20 MB 二进制 | 红线 |

## 6. 复核命令

```bash
cd <repo>
sha256sum -c SHA256SUMS
cd modules
sha256sum -c SHA256SUMS.modules
```

## 7. 快照与后续

- 本快照为 **短接线闭环（Boot #46，2026-12-05）终态**：lan2↔lan3 短接在位；
  六 E 项关闭；IT-BR-01 NOT-CLOSED（(c) 扩展，交换机 CPU-punt 间歇失败，
  短接非确定性根因）；B-01/B-05 PASS、SW-07 官方 CLI parity PASS、B-02 FAIL
  （frame-types 快路径旁路）；IP6-04 F4 板级重跑 PASS；G0/G1/G2 =
  29/29、63/63、36/36；Boot #46c G6 `/export` 0/0、write-sect 0/0、板卡 OFF、
  锁 FREE；台账 `9f83d44f…` → `5eab6aa6…`（1,424 行，batch `WP12S11R2`）。
- S-10/K1 快照（Boot #42/#43）保留为上一终态：
  Boot #42 同一 FIT 4 次启动（G0 25/25、G1 64/64、G2 36/36）；Boot #43 K1 两次
  启动（G0、G1 fails=0、G2 36/36、PPPoE 生命周期全 PASS、G6 25/25）；
  latest-by-id PARTIAL = 0（台账 BOOT43 追加 4 行全 PASS）；四个修复门硬件
  PROVEN；7 个模块恢复缺口（mesh/ovpn/macsec）登记为后续工作项。
- 内核基线由 `#140`（`14d27265…`）提升为 `#141`（`6b8e4630…`），唯一增量是
  IT-BR-02 的 `0001-ros-compact-link-notify.patch`；`#140` 已从 Boot #41 FIT 提取保存，
  可按 §3 回退。
- 模块终态：`en7581_fp=5b900d15…`、`packet_hook=b6f4d15f…`、
  `bonding=f684d450…`、`switch=678f0e0d…`、`ppp_generic=6f9851ac…`（K1）。
- K1 制品：Boot #43 FIT `13b17800…`/127,519,347 B、initrd `fc1a9c71…`/
  110,283,124 B、补丁 `42270065…`；官方 5.6.3 ppp_generic `970e0d34…` 未动。
- 未闭环事项（SCEP RA renew、OVPN server export、IT-BR-01 交换机 CPU-punt
  间歇失败（Boot #46 (c) 扩展）、B-02 frame-types 快路径旁路、SSH/TELNET
  凭据交互、ACME/备份恢复、T8、T9、Airoha 文档；PPPoE 生命周期家族已由 K1
  关闭）详见
  `docs/RESEARCH-STATE.md` §6/§9 与 `docs/board/BOARD_BOOT_LEDGER.md`。
