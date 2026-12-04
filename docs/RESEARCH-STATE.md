# RESEARCH-STATE — 交付时（2026-12-04）的工程状态

本文件是仓库的“当前状态快照”，优先级高于各历史报告中的旧结论。历史文档保留原样，
以保留审计链；冲突时以本文件 + 最新 Boot 记录为准。

## 1. 平台与基线

| 项 | 值 |
|---|---|
| 板卡 | Nokia XG-040G-MD（Airoha EN7581 / AN7581） |
| 官方用户态 | RouterOS 7.26beta7 arm64 |
| 内核 | Linux 6.18.60 realdev，`#140`（`.version=140`） |
| 内核 `Image.gz` | `14d272659463982a4a84d2da1a46055e3d69b9bcdd88dd1bd61848d057e92e73` |
| PONWRT 基线 | `f6977f2947eb355b106470354feae3d14868fbdd` |
| 最终后端 | `en7581_fp_work_lag`，模式门后源码 `en7581_gsw.c` = `3678fccd…` |
| 最终后端 `.ko` | `en7581_fp.ko` = `2b03144e305af68ebfc10df7450149b02c4987ae3dd0c99296a1f67288d797e7` |
| 最终 switch | `switch_work_c6/switch.ko` = `678f0e0d5a411cc49843566a5879099691b66d1dbcebfee0603ebe727aa9f039` |
| patched bonding | `bonding.ko` = `6b806fa7a9f7042e00a60587d8cf0fb05a8ac4a449c9f4bca2c403019e14c59d` |

## 2. 已闭环

### 2.1 C5 / C6 — 真机 Boot #38 证明

- **C6（FDB 删除）**：真硅 **PASS 34/34**。`bridge host add` 后 ATU 快照 count 10→11，
  `02:dd:57:38:c6:01 VID 1 port_mask 0x04 static 1`；`bridge host remove` 后条目消失、
  count 回 10；重复一轮仍成立；`0x89FE` 独立交叉命中 port=2。
- **C5（ATU 全表 dump）**：真硅 **PASS 26/26**。debugfs `en7581_gsw/atu` 三次读取
  0.043/0.043/0.044 s，`count=10 table=2048 truncated=0`，`seq` 递增；无
  `ATU search failed`、无 soft lockup。
- 证据：`docs/board/reports/board21_wp12c38/wp12c38_board38_report.md`。
- 注意：C5 的“硅上 `-ETIMEDOUT` 逃逸路径”无法在健康硅上强制，其有界性由墙钟 + 源码
  上限 + QEMU C5.7 三重证据给出（标记 **假设/待证**，见 F-38-06）。

### 2.2 C19 — bonding 对齐已修复且 QEMU 证明（真机矩阵待 Boot #40）

- stock 6.18 `bond_enslave` 对 IFF_UP 从设备返回 `-EPERM`，与官方 RouterOS 5.6.3
  `bonding.ko`（`bond_enslave @0x1033fc`：`dev_close` 后继续）不一致。
- 修复：`wp12c19r_bond_enslave_align.patch`（build-time，见 `kernel/PATCHES.md`）。
- QEMU：patched `bonding.ko`（`6b806fa7…`）+ C19 门禁 **PASS**；C19 回归门 37/0（Boot #40
  Phase P）。
- 真机 Boot #38 的 C19 未通过，根因有两项且相互独立：
  1. 上述内核 bonding 行为偏差（现已修复）；
  2. EN7581 上 MT7531 PTC/PTGC 寄存器块探测不可读写（trunking 无法被观测/生效）。
- **2026-12-04 用户原则性批准软件 LAG 重定位**（software-LAG repositioning）：不再把
  硬件 trunking 作为唯一路径；最终形态在 Boot #40 收口。
- 结论口径：C19 = **内核对齐已修 + QEMU 已证；真机最终判定待 Boot #40**。

## 3. 进行中

### 3.1 lan4-enslave wedge 根因（H1 > H2 > H3）

真机在 `lan4` 参与 bonding/端口关闭序列时出现板级挂死，QEMU 用同一二进制三场景均为阴性；
根因待证。候选排序：

- **H1（最高）**：端口关闭序列中的真实 GSW/MDIO 寄存器访问（`gsw_lock`/`mdio_lock`，
  关中断自旋锁内不返回）；
- **H2（次高）**：QDMA/FE 数据面在 `dev_deactivate`/`netif_tx_disable` 窗口的硬件等待；
- **H3（第三）**：控制台锁死亡 / GSW-QDMA 中断风暴掩盖有限故障。

Boot #40 使用 NMI hardlockup + lockdep + DEBUG_ATOMIC_SLEEP 调试内核，按 T6/T8 计划
采集 NMI 栈/lockdep 环/hung_task 栈。相关文档：
`docs/board/reports/board22_wp12c39/`（wedge 报告）与 `docs/notes/`。

### 3.2 Airoha 文档待办

Airoha EN7581（AN7581）交换/寄存器与 trunking 机制的厂商文档仍 **待获取/待核实**。
现有 MT7531 公开 RM 只能部分参考（0x6000–0x61ff 为 Port 6 SGMII，不是通用 trunk 块），
不能替代 EN7581 事实。在该文档到位前，涉及 PTC/PTGC 与未公开寄存器的结论一律标
**假设/待证**，不得写成已验证。

## 4. Boot #40 状态（交付快照点）

- Phase P（模式门 + 模块重建 + QEMU）：**PASS**（`en7581_fp.ko` = `2b03144e…`）。
- Phase G1（真机）：交付时仍在进行中（`10_g1` 已有 dmesg/模块/CLI 采集）。
- **Boot #40 最终矩阵未完成**；本仓库不预判其结果。若 G1 产生后续模块修订，将作为
  后续 commit 追加，不修改本快照的历史结论。

## 5. 已知未闭环 / 待证清单

| 项 | 状态 | 说明 |
|---|---|---|
| Boot #40 真机矩阵（C1–C6/C19/P4/Q1） | **进行中** | QEMU 已 PASS；真机结果待出 |
| C19 真机最终判定 / software-LAG 收口 | **待 Boot #40** | 用户已原则性批准软件 LAG 方向 |
| lan4-enslave wedge 根因 | **待证** | H1 > H2 > H3；需调试内核 NMI/lockdep 证据 |
| Airoha EN7581 厂商文档 | **待获取** | 未公开寄存器/trunking 结论只能标假设 |
| C5 `-ETIMEDOUT` 硅上逃逸 | **假设/待证** | 健康硅无法强制，三重间接证据 |
| `0x89FE sub-11` / `0x89F1` 等官方协议面 | 见历史文档 | 部分为基线豁免，见 `docs/exemptions/` |
| 构建逐字节可复现 | **有条件** | 需同工具链/同配置/同路径；哈希为实验基线 |

## 6. 状态口径

- **PROVEN**：真机实测通过；
- **IMPLEMENTED**：已实现且 QEMU 通过、待真机；
- **GAP/BLOCKED**：缺口/官方用户态门控；
- **假设/待证**：证据不足，不得对外表述为已验证。

历史能力矩阵见 `docs/SWITCH_OFFLOAD_CAPABILITY_MATRIX.md`（2026-12-03 快照）；该表
在 C5/C6/C19 上的状态已由本文件更新，阅读时以本文件为准。
