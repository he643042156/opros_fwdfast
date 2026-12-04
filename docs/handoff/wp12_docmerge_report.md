# WP12 文档合并报告（P1 波，SERVER-ONLY）

- 日期：2026-12-03 / 2026-12-04（CST）
- 角色：P1 文档合并子代理
- 范围：把 2026-12-03 会话的 staging 文档聚合成主 NOTES 的新增 dated 小节；
  **未上板、未取板卡 flock、零 git、未改任何源 staging 文档**。
- 路径缩写：`$S = /home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod/realdevice_merge/staging/wp12`；
  `$N = /home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod/realdevice_merge/NOTES_WP7_REALDEV.md`。
- 所有服务器访问均使用 `ssh -F C:/Users/hwb/.ssh/config ax3lab` / `scp -F ...`。

## 1. 交付物

| 交付物 | 路径 | 说明 |
|---|---|---|
| 主 NOTES（已更新） | `$N` | 新增 `## WP12 — …（2026-12-03）` 小节，位于 **第 2087–2598 行**（文件总计 2598 行 / 181,333 B）；追加前 2083 行 / 132,503 B |
| NOTES 追加前哈希 | `$S/docmerge_wp12/NOTES_WP7_REALDEV.md.pre-append.sha256` | `2d3bc6439b0f60a5471e69ce0e197a391b1b319642325216c26c3dfb1938c7f7`（2083 行） |
| NOTES 追加前备份 | `$S/docmerge_wp12/NOTES_WP7_REALDEV.md.pre-wp12merge` | 与追加前哈希一致（`2d3bc643…`），只读留档 |
| NOTES 最终哈希 | 同上文件 | **`063e44df0aefb873056725840f8c67dee5060772644f018eb8106f8f74fb04f9`**（2598 行 / 181,333 B） |
| 源文档清单（41 条） | `$S/docmerge_wp12/SOURCE_DOC_SHA256SUMS` | 合并后逐条 `sha256sum -c` **41/41 OK** |
| 本报告 | `$S/docmerge_wp12/wp12_docmerge_report.md` | 覆盖清单、主题核对、不可概括项登记、未修改证明 |

新增 NOTES 小节与行号：

| NOTES 小节 | 行号 |
|---|---|
| `## WP12 — 交换机卸载能力补齐（Class A/B）、H1 硬挂闭环与 Boot #34–#38 真机战役（2026-12-03）` | 2087 |
| §1 状态总表（2026-12-03 终态） | 2097–2115 |
| §2 H1 硬挂根因与修复（wp12z / wp12z2） | 2116–2134 |
| §3 特性波次 C1 / C2 / C3 / C4 / C8 | 2135–2172 |
| §4 合并波与守卫/基线治理（wp12merge / wp12ag / wp12aj / wp12ak / wp12p4） | 2173–2223 |
| §5 C5 — FDB 全表 dump | 2224–2239 |
| §6 C6 — FDB 删除：核心 `is_add` 修复 + P3 后端 | 2240–2264 |
| §7 C19 — LAG / 端口聚合 | 2265–2279 |
| §8 Q1 — 扩展守卫 `0x6000–0x6fff`（Boot #37） | 2280–2300 |
| §9 能力基线与实施计划（wp12aa–wp12ai） | 2301–2374 |
| §10 研究波 R1–R9（wp12al–wp12at） | 2375–2458 |
| §11 真机战役 Boot #34–#38 | 2459–2509 |
| §12 最终收敛与最终 FIT（wp12c38_prep） | 2510–2528 |
| §13 账本指针与交付物索引 | 2529–2570 |
| §14 假设 / 待证 / 未闭环（负结果保留） | 2571–2598 |

## 2. 覆盖清单（41 个源条目 = 40 份文档 + 1 份账本）

路径均相对 `$S`；sha256 为文档文件本身的全长哈希（合并后复核值）。

| # | 源文档路径 | sha256 | NOTES 小节 |
|---|---|---|---|
| 1 | `switch/wp12z_unicast_fdb_hang_rc.md` | `a0bedfa59fb4ccdfc0c15f48f6d403901aade30ba4256bd54c7a61b72b588a20` | §2 |
| 2 | `switch/wp12z2_h1_fix_qemu.md` | `99b0b281b649a469314d3f4257c0daa67b646eed0692837df1c786a15074fad1` | §2 |
| 3 | `switch/wp12c8_c3_impl.md` | `f0a3a9fe5918922198db236fd505369e6109ed7b11bd814e0c1f2dd43486811b` | §3 |
| 4 | `switch/wp12c1_mirror_impl.md` | `fb1c593eb76de3e58e2b9bcf662f943d9cb4804a693feedcd47fef45753be976` | §3 |
| 5 | `switch/wp12c2_rate_limit_impl.md` | `03ff589de27b1b92266b7c3e6c7a808929f809b37ea293d0fcc5e4bebb86004a` | §3 |
| 6 | `switch/wp12c4_mdb_impl.md` | `9a9aa76ffc8a132024687ed7450372cb5c3dbf1b5ee6147a1301b2ec25cba792` | §3 |
| 7 | `switch/wp12c5_fdb_dump_impl.md` | `06bbe308aded59a5905c48468e0745fc02a04c4e9b316e5a0fe2bf832ec5e587` | §5 |
| 8 | `switch/wp12p3_fdb_delete_backend.md` | `88880fdeea009ee0515e375687550980c042f80e0a84ec60038dc4ce492f7cfb` | §6 |
| 9 | `switch/wp12p4_write_guards.md` | `729a7310da8405aaf4f54cd8741b0d4f3148c5e39d1acd200e80ccfed924dd26` | §4 |
| 10 | `switch/wp12c19_lag_impl.md` | `b77ded0cd2313ff46d030f846dad5b9896adf2ae7973667b944b040484dc3473` | §7 |
| 11 | `switch/wp12c6_fdb_delete.md` | `8b913d389b163ed0b6936516310441d3dd02d09f4e1f599eb64525f7e5317588` | §6 |
| 12 | `switch/wp12aj_c6_divergence_note.md` | `afdf7430e86666303171f0adfd951c483b6dc814f19ceeb7f74c5bdd8a842944` | §4、§6 |
| 13 | `switch/wp12merge_five_patches.md` | `1b1042a223012377570b6f2ec910c0f65f528107456b36d6b0e14978c4cacf3c` | §4 |
| 14 | `switch/wp12ag_guard_extension_and_patch_cleanup.md` | `6ab8e2ca14d2ecd3b897fbcd12dd35ede197bb11f471f0fa940edc356fb429ce` | §4 |
| 15 | `switch/wp12aj_baseline_sync.md` | `9fd4a17037446b3ee653681c7a5d67e7b77ac5edd9479281e7be0aaea382d094` | §4 |
| 16 | `switch/wp12ak_unguarded_hang_risk_audit.md` | `e3522258bb666eb0d78bfbe5956c36b730dc774c9cc767078627c9ae1e438ec7` | §4 |
| 17 | `switch/wp12aa_ponwrt_offload_baseline.md` | `c0eb3d0a58e8cd22ab966fb73847913b1562a455a26a8d2a32233d0c7779b5db` | §9 |
| 18 | `switch/wp12ab_official_platform_extension.md` | `d94211ed330b617558067fe593c9b18aa8fb70092909bd0adaa167b3e7d6e999` | §9 |
| 19 | `switch/wp12ac_kernel_offload_gap_inventory.md` | `8eee5f3258b90c92dc22471959058152b1b3994970819937eab03df2c081b60d` | §9 |
| 20 | `switch/wp12ad_register_reference_sources.md` | `3b38ab328322c3634e1f5dd6469584a7fe0cab1b72196b38f1c0dec7fc5ba153` | §9 |
| 21 | `switch/wp12ae_workload_plan_v2.md` | `685567380081362130f8b56cb2948e512d93ab059528c67323d3dde4e4ee83ac` | §9 |
| 22 | `switch/wp12af_next_packages_register_facts.md` | `42ff9df2dc28b20fddb5b05953a98c351ce453bb74a6ddbb7187fc96e6ee4b73` | §9 |
| 23 | `switch/wp12ah_workload_plan_v3.md` | `26bf36d285d4466f890d24bb8541b09f91c409a2690e2146a3445ef57562f5c8` | §9 |
| 24 | `switch/wp12ai_classb_s1_design.md` | `ffa2c573c8212ea7683da7f949d124d5ccceee3b749f93a443e96a8b72488f6f` | §9 |
| 25 | `switch/wp12al_sub0_contract_facts.md` | `56b6e3f529b9c944634e9cb04daad8e1495322f37ec38c013546788ed80a5dd6` | §10 (R1) |
| 26 | `switch/wp12am_board_silicon_evidence.md` | `07b2af74a7170cbb6cdf088eff783b43e97b5f28f112bc62f0fdabdbfd15cca7` | §10 (R2) |
| 27 | `switch/wp12an_classb_userspace_reachability.md` | `d9e0d3353e951b97184e2a72e3f5de5c4b28e55644b979fd052f71b8b27097e8` | §10 (R3) |
| 28 | `switch/wp12ao_integration_debt_inventory.md` | `a55e804b36d467476afd8eb63e867c0918b5ace60cedefabd0bd6e364f8ef545` | §10 (R4) |
| 29 | `switch/wp12ap_0x6200_hazard_scope.md` | `dd7e2ca5da92bee499d2617cad6cb5dc1e144d56d3ea3f32ee5065026d7814f5` | §10 (R5)、§8 |
| 30 | `switch/wp12aq_capability_bitmap_decode.md` | `bc95eb240589aae3804ae0c58905de70d52aa533c4092384ea26c9d5b9723057` | §10 (R6) |
| 31 | `switch/wp12ar_classb_second_pass.md` | `45ae838f2024f8b267e3ac2b96b8f3540fdf576a1100e846c54a68eff133523a` | §10 (R7) |
| 32 | `switch/wp12as_s8_s9_feasibility.md` | `ffc7ec147c149c44418b3a5af8916ed6527f2775f52985a4e3b7fc5a777a2945` | §10 (R8) |
| 33 | `switch/wp12at_bridge_vlan_offload_audit.md` | `ea67013c8dd78846a0de22edd2c56d1df9c958480ac651c6647380f71cc8dde9` | §10 (R9) |
| 34 | `wp12c38_prep/wp12c38_prep_notes.md` | `48e9490f96b8fa148469d6f177503478c9f0cbf742f015d07025aad6dc83ed6e` | §12 |
| 35 | `board18_wp12z2/wp12z2_board34_report.md` | `b88d4b5577ae63a8390bfcb35524fc3b8fddae4518917671713bb7529eef0032` | §11 |
| 36 | `board19_wp12merge/wp12merge_board35_report.md` | `e9b8e9b82a3c78563392119221081a5cad91d27e30bb7ca2dfd39c54fc4992e2` | §11 |
| 37 | `board19_wp12merge/wp12merge_boot35_hang_0x6200.md` | `de122d3eccc76c02ccfeee9fecb60baa192f600b42cc3e0342c4c29ef45a65a1` | §8、§11 |
| 38 | `board20_wp12q1/wp12q1_board37_report.md` | `a6f87028cd21142b0acda17aa0d2f5c6ad00e7b876794935c9b4d6879bd68c5c` | §8、§11 |
| 39 | `board21_wp12c38/wp12c38_board38_report.md` | `e19517171e52de1fa0f0711a112ca389044bd89232779d9e8adec0b69b85cdb0` | §11 |
| 40 | `board21_wp12c38/55_g5diag/rea_vendor_bond_enslave.md` | `642d66453dbeff3d52e8f647b3f368fa498d85f02bbb9d715ca2f17375a41f0a` | §11 |
| 41 | `BOARD_BOOT_LEDGER.md` | `9519588cb7865a23efba93241e94d13d40503e1ee3b7f1b87beac93c2b8f6b24` | §13 |

## 3. 任务必需主题核对

| 任务要求 | NOTES 覆盖 | 结论 |
|---|---|---|
| 特性波 C1/C2/C3/C4/C8/P3/P4/Q1/C5/C6/C19 及 QEMU/板级状态 | §3、§4、§5、§6、§7、§8、§1 | 已覆盖；PROVEN 与 IMPLEMENTED/待上板逐项区分 |
| H1 硬挂根因修复 + Boot #34–#37 战役 | §2、§11 | H1 根因（0x6020 窗口）、修法（`gsw_valid_off` 拒绝）、#34 证伪闭环、#35/#36 五特性、#37 守卫扩展均覆盖 |
| R1–R9 结论 | §10 | 九份报告逐条 3–10 行结论，源路径 + 哈希齐全 |
| Class B 八包 INFEASIBLE | §10 (R3/R6/R7/R8)、§14.6 | 原文保留：能力位图在 net `.rodata`，命令级拒绝，`.mem`/内核改不到；八包为死代码（C20 仅菜单可见性可由 S-8 解决） |
| 桥 VLAN 卸载被冻结核心阻断 | §10 (R9)、§14.7 | attr/obj 两处白名单拒绝；官方 5.6.3 二进制同样拒绝，属超 parity |
| 能力位图是「位号数组」 | §10 (R6) | `{2,6,0x0e}` @0x1aef10 → 运行时 `0x4044`；已写明非位图字 |
| 最终收敛：FIT `d0a31489…`、QEMU 218 PASS/0 FAIL | §12 | 已覆盖，含 initrd `7bf2edfe…`、FIT 大小 127,478,375 B、A/B/C C6 三态 |
| Boot #38 终态 G0/G1/G2/G3/G4/G6 PASS | §11、§1 | 已覆盖（G1 56/56、G2 36/36、G3 34/34、G4 26/26、G6 收尾） |
| C5/C6 真硅 PROVEN（GAP-2/GAP-3 关闭） | §1、§11 | 已显式标注 C5=GAP-2、C6=GAP-3（按任务口径） |
| C19 两项已证根因 | §7、§11、§14.1 | (1) stock 6.18 bonding 拒 UP 从设备 vs 官方 `dev_close`；(2) PTGC `0x100–0x120` 读 0/写不保留；两项独立，均已保留 |
| 板子断电、账本 Boot #38 | §13、§11 | `BOARD_BOOT_LEDGER.md` Boot #1–#38（第 921 行起为 #38），板卡 `c1 10` 断电 ≥32 s、锁释放 |
| wp12* 文件库存索引 | §13 | 按实现/合并/基线计划/研究/收敛真机/补丁分组列出 |
| 负结果与 假设/待证 | §14 | 10 条保留（C19 阻断、C5 超时不可强制、C1 语义差、P4 板级边界、Class B、桥 VLAN、wp12ak 未守卫段、H1 适用边界、QEMU 边界） |

## 4. 不可忠实概括 / 需注意项（显式登记，不猜）

1. **Q1 无独立实现文档**：任务要求的 Q1 波没有 `wp12q1_*_impl.md`。NOTES §8 的实现细节
   取自 `board20_wp12q1/wp12q1_board37_report.md` §1.2/§1.4（守卫 END `0x61ff→0x6fff`、
   生产 ko `0c9553e5…`、QEMU 先验）与 `$S/switch/patches/wp12q1_guard_to_6fff.patch`，
   并明确标注了这一来源事实；未虚构独立实现报告。
2. **`wp12aj_baseline_sync.md` 内部哈希不一致**：该文 §1.2 表列 `en7581_gsw.c` 修复后
   哈希 `aabd5f66…`，而 §2.2 文字又写 `$M` 的 gsw.c 为 `4b91122f…`。本合并**不选边**：
   NOTES §4 只采用该文的核心结论（21 个源文件逐字节一致、新 ko `a2715681…`/1,287,632 B、
   两次构建可复现、与 `7138491c…` 仅调试信息/路径差异），未引用任一冲突哈希作为定论。
   建议属主后续核对。
3. **C19 的 QEMU 与真硅结论相反且都已保留**：QEMU 37/37 PASS，Boot #38 G5 FAIL；
   NOTES §7/§11/§14.1 同时记录，未用 QEMU 结果掩盖板级失败，也未反向否定 QEMU 门。
4. **GAP-2/GAP-3 标签来源**：staging 文档中未出现该编号（已 grep 全树零命中）；本合并按
   任务书口径标注（C5=GAP-2、C6=GAP-3）。这是任务级编号，不是源文档的新结论。
5. **产物哈希的复核边界**：本波仅独立重算了最终 FIT 与 initrd
   （`d0a31489dc30c0c2e279deda7a9633280f5f7e7402b35a0cb721f7edf1484599` /
   `7bf2edfe086ce3e20c07e6340d09cc85b79ce6957035fb46a5a53f1b645d9f4e`，与文档一致）；
   其余产物哈希均按源文档记录引用，未重新构建/复算。
6. **阅读深度**：每份源文档读取了标题/结论速览、QEMU/板级验证与遗留章节；未逐行重读
   全部证据附录。摘要均来自文档自身结论，未加入新结论；证据路径保留在源文档中。
7. **任务清单之外的补充文档**：为满足任务“H1 修复”“C6”“0x6200”“C19 证据”要求，
   额外覆盖了 `wp12z`、`wp12z2`、`wp12c6`、`wp12aj_c6`、`wp12ak`、
   `wp12merge_boot35_hang_0x6200`、`rea_vendor_bond_enslave`（后两者本就在 board19/21
   目录内）。未覆盖其它历史波次文档（wp12s/wp12e/wp12v 等），它们不是本会话的交付文档，
   只在摘要中作为先验被引用。

**结论：没有一份源文档被“无法概括而跳过”；上述 7 条为来源/口径/边界登记，全部显式说明。**

## 5. 源文档未被修改的证明

- 合并前后对 `SOURCE_DOC_SHA256SUMS` 中 41 条逐条执行 `cd $S && sha256sum -c`：
  **41/41 OK**（全部内容未变）。
- 本波写入仅限两处：
  1. `$N`（主 NOTES，append + 4 处 GAP 标签替换）；
  2. `$S/docmerge_wp12/`（本目录：备份、哈希清单、本报告）。
- 未创建/修改任何 `switch/`、`board*/`、`wp12c38_prep/` 源文档；未执行 git 操作；
  未接触板卡、串口、relay、电源或板卡 flock。

## 6. 方法与边界

- 合并结构沿用主 NOTES 既有模式：`## WPx — 标题（日期）` + `### N. 主题`，表格 + 哈希 +
  源路径；新增小节整体位于文件末尾，不改动 WP7–WP11 既有内容。
- 语言：按任务“Deliverables (Chinese)”以中文撰写；技术名、寄存器名、代码符号保持原文。
- QEMU 结论均带 S-5 证明边界声明；板级结论均带 Boot 编号与证据路径；未证项保留
  **假设/待证** 或 **IMPLEMENTED/待上板**。
- 账本未复制进 NOTES，只追加指针与终态摘要，避免双份维护漂移。

## 7. 验收自检

- [x] NOTES 新增 `## WP12` dated 小节，行号 2087–2598；文件 2598 行。
- [x] 41 个源条目全部在 NOTES 中有对应摘要与路径（逐文件 grep 检查通过）。
- [x] 每份源文档给出 sha256（NOTES 中为前缀，本报告为全长）。
- [x] 负结果保留：C19 两项阻断、H1 非官方 parity 缺口、0x6200 挂死、Class B 死代码、
      桥 VLAN 超 parity、C5 超时不可强制、wp12ak 9 段未守卫。
- [x] 账本指针更新至 Boot #38；板卡断电终态记录。
- [x] 源文档 41/41 哈希未变；无板级访问；零 git。
- [x] 不可概括/需注意项 7 条已显式登记，无猜测性补写。
