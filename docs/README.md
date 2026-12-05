# docs/ — 工程记录索引（纯文本）

本目录保留移植过程的工程记录、设计/实现说明、板级报告与豁免登记。**不含**原始串口
日志、QEMU 控制台转储、镜像/initrd、官方 RouterOS 二进制或 `.mem` 二进制。

## 顶层

| 文件 | 内容 |
|---|---|
| `AGENT_RULES.md` | 项目代理规则（R-01 REA-first、R-03 冻结、R-10 证据纪律、S-1 对齐、S-10 PARTIAL 清零等） |
| `NOTES_WP7_REALDEV.md` | realdev 长跑记录（WP1–WP12 主线；含 Boot #42/S-10 终态与 WireGuard 私钥语义更正） |
| `SWITCH_OFFLOAD_CAPABILITY_MATRIX.md` | 交换机卸载能力矩阵（2026-12-04 最终，`a58abb4e…`） |
| `RESEARCH-STATE.md` | **交付后终态快照**（S-11 + 短接线 + B-02/竞态统计 + bridge2 模块化，Boot #44–#49、内核 `#146` + 独立 `bridge2.ko`、G6 全净；S-10/K1 历史闭环保留） |

## `notes/` — 设计/实现笔记

- 根：`wp12_integration_notes.md`、`wp12c_*`、`wp12d_bridge_switch_rea.md`、
  `wp12c19r_bond_align_notes.md`、`wp12c19t_bond_release_align_notes.md`、
  `wp12c19u_bond_del_reprogram_notes.md`（C19 teardown 修复，Boot #42 验收）；
- `notes/kernel/`：wp12d–wp12y 内核构建/对齐笔记；
- `notes/switch/`：能力位图、寄存器、LAG/C1/C2/C4/C5/C6/C8、写守卫、`.mem` 菜单等；
- `notes/ppp/`：PPPoE/PPP 生命周期、server 角色、SNPMODE、teardown/wedge REA；新增 `wp12s10_ppp_lifecycle_wedge_rea.md`、`wp12s10_ppp_got_trigger.md`（K1 根因/触发器，Boot #43）；
- `notes/gsw/`、`notes/imq/`、`notes/cls_fw/`、`notes/cls_linear/`、`notes/pppoefp/`；
- `notes/qemu/`：QEMU harness、CHR 差分、官方 diff；
- `notes/airoha_binding/`：EN7581 后端设计、ffsw salvage、板级 DTS 事实、airoha_eth 清单；
- `notes/wp12s11r4_canonical_tree_consolidation.md`：B-02 canonical 树合并与字节复现记录（Boot #47）。

## `exemptions/` — S-1 / 基线豁免

- `wp12e_baseline_exemptions.md`：正式基线豁免登记册（B.7-1…B.7-5）；
- `wp12ai_classb_s1_design.md`：Class B 与 S-1 设计对齐记录；
- `wp12c43_ppp_generic_k1_exemption.md`：K1 `SIOCGPPPSTATS` 44 B 豁免（Boot #43）；
- `wp12s11r3_bridge2_frametypes_s1.md`、`wp12s11r4_b02_module_sentinel_s1.md`：B-02 模块 + bridge2 哨兵S-1 条目（Boot #47）；
- `acceptance/wp12s11_acceptance_plan.md`：S-11 官方 CLI 全面验收计划（Cat-A 96 项，Boot #44）。

## `handoff/` — 交接

- `HANDOFF_20261203_0735.md`、`AGENT_RULES_20261203.md`、`wp12_docmerge_report.md`。

## `board/` — 板级记录

- `BOARD_BOOT_LEDGER.md`：Boot 总账（文本，至 Boot #45；S-11/Boot #44 验收与 G6 复核条目）；
- `reports/`：各 Boot 波次报告（按 board 目录保留原名；含
  `board24_wp12c41/`、`board25_wp12c42/`、`board26_wp12c43/`、`board27_wp12c44/`、`board28_wp12c46/`、`board29_wp12c47/`、`board30_wp12c48/`、`board31_wp12c49/`）；
- `entries/`：Boot #37/#39 等总账条目。

## `campaign/` — 战役记录

- `KNOWN_GAPS_REGISTRY`、`P_REGISTER`、`wp12m_delta`、`wp12x_delta`；
- `campaign/wp12s10_partial_closure_20261204/`：S-10 PARTIAL 闭环战役全量文本交付
  （清点 `wp12s10_partial_inventory.md`、改判登记、IT-BR-01/02 REA/判别/修复设计、
  DHCP/IPv6 修复、重跑计划）；
- `campaign/bridge2_fidelity/`、`campaign/punt_race/`：B-02 frame-types/PVC 修复、IT-BR-01 CPU-punt 统计 harness 报告（Boot #47）与 bridge2 模块化验收 + 证据（Boot #49，`wp12s11r7_bridge2_moduleization.md`、`wp12s11r7_evidence/`）。

## 排除说明

- 原始串口/控制台日志、`evidence/` 目录、`logs/` 目录：属于运行证据，体量大且可能含
  环境细节，不随仓库提供；
- 官方 RouterOS 二进制、`.mem` 原件、FIT/initrd：红线禁止；
- 旧版 `BOARD_BOOT_LEDGER.md.bak_*`：历史备份，不随仓库提供；
- 文档中的绝对路径（`/home/free/...`）保留为实验环境出处，不构成仓库依赖。
