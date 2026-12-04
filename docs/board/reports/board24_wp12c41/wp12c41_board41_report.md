# wp12c41 板级报告 — Boot #41（D-3 `bond_release` 恢复 UP 对齐）

- 日期：2026-12-04
- 授权：用户 2026-12-04 明确指示修复 D-3；RAM-only 上板常设授权。
- 目的：在真硅上验收 S-1 D-3 对齐（stock 6.18 `bond_release` 释放后恢复从设备
  admin UP），覆盖 mode-0（默认 balance-rr，官方模式门后端静默）与 mode-1
  （active-backup，C19 后端活动）两种官方 CLI 流程，并复核官方奇偶与清理终态。

## 1. 镜像与成员证明

| 项 | 值 |
|---|---|
| FIT | `xg-md-fwdfast-p0-wp12c41-mem.itb` = **`00663149…`**，127,489,079 B（TFTP 实传 `tftp_bytes=127489079`） |
| initrd | `4df645fe25735e30981654636af96b97f42807a499eac8835eb82c4eb96354f3`，110,252,860 B |
| 唯一成员差异 | `ros/lib/modules/6.18.60/kernel/drivers/net/bonding/bonding.ko`：`6b806fa7…`→**`f684d450…`**/1,280,216 B |
| 不变成员 | `ros/en7581_fp.ko=2b03144e…`/1,354,936、`ros/switch.ko=678f0e0d…`/549,336、`ros/nova/lib/console/1073741824.mem=5a566ab8…`、5.6.3 `bonding.ko=a316a3a9…`/164,416 |
| kernel/fdt | 与 Boot #40 逐字节相同（`14d27265…`/`61c47d1d…`） |
| 成员证明 | `build/memberproof/{A0..B2}.bin`、`sha.txt`；initrd 成员级 diff = 1 |

## 2. 轮次（三次启动）

| 轮 | 时间（UTC） | 结果 |
|---|---|---|
| #41-1 | 02:48:42 → 03:03:53 | **夹具缺陷安全中止**：D-3 scheduler 未设一次性，每 30 s 重复 add/remove；mode-0 首周期有效，mode-1 被后续周期污染。证据 `attempts/41-1_fixture_defect/` |
| #41-2 | 03:06:05 → 03:21:13 | 一次性修复；G1 61/61、G2 36/36；**mode-0 D-3 PASS**（drop 32.0→back 43.7，flags 0x1003，无 OOB）；mode-1 后端 LAG enabled/disabled、无 crash，管理路径未恢复；OOB 未配 ether3 地址，admin 状态留待 #41-3。证据 `attempts/41-2_mgmt_anomaly/` |
| **#41-3** | **03:21:48 → 03:31:57** | **最终验收轮**：测试前用官方 CLI 配置 ether3 `192.168.70.1/24`（OOB 只读取证）；mode-1 无协助窗口 120 s；+180 s 预置官方端口重初始化（仅清理用）。G1 61/61、G2 36/36、cleanup 24/24；D-3 34/35（唯一 FAIL 为下述 C19 teardown 异常） |

## 3. G0 / G1 / G2

- **G0 preflight：24/24 PASS**（外部 flock 持有、板卡断电不可达、relay `c1 10`、
  FIT/initrd/工具身份、无并发 boot driver）。
- **G1：61/61 PASS**：`#140`；18 模块 Live；板侧 `en7581_fp=2b03144e…`、
  `switch=678f0e0d…`、**6.18.60 bonding=`f684d450…`/1,280,216 B**、5.6.3 bonding 未动；
  8 参数正确；`LAG ready`；`.mem=5a566ab8…`；write-sect **0/0**；0 crash。
- **G2：36/36 PASS**：unicast-fdb 快速空返回、五个官方 print、0x89FE ATU 命中、
  wp12v_ioctl、`/export` 对 Boot #28 基线 **0/0**、20 条 reject、0 crash。

## 4. D-3 gate — mode-0（默认 balance-rr，官方模式门后端静默）

- 官方 CLI（scheduler 一次性）`add name=b41-d3-m0 slaves=lan3,lan4; :delay 10s;
  remove`；管理口 lan4 为成员。
- **管理路径**：+32.0 s 随 enslave 下降，**+43.2 s 自行恢复**（无 OOB 协助）。
- **释放后 flags**：`eth3=0x1003`、`eth4=0x1003`；RouterOS print `0 R lan3` / `1 R lan4`
  （running、非 disabled）。
- **serial**：`bond9: (slave eth3/eth4): Enslaving as an active interface...` →
  `Releasing backup interface`×2 → `bond9 is being deleted...` →
  `Released all slaves`；**后端零 LAG 行**（模式门按官方语义静默）；0 crash。
- 判定：**PASS**（D-3 核心门）。

## 5. D-3 gate — mode-1（active-backup，C19 后端活动）

- 官方 CLI `add name=b41-d3-m1 mode=active-backup slaves=lan3,lan4; :delay 10s; remove`。
- **后端真硅触发**：`LAG member 3 present` → `LAG group 0 enabled: ports 3+4 (bond 1)`；
  释放：`LAG group 0 disabled (member 3 left); remaining member restored`。
- **释放后 flags（OOB 只读，经 ether3 dbgsh）**：`eth3=0x1003`、`eth4=0x1003`；
  `eth4` `state UP`、`LOWER_UP`，`inet 192.168.50.136/24`，路由
  `192.168.50.0/24 dev eth4` 均在 → **D-3 内核 admin UP 恢复成立**；0 crash/wedge。
- **管理路径异常（已复核）**：+32.0 s 下降，120 s 无协助窗口内**未恢复**
  （`back=None`）。此时内核接口与 IP/路由均正常，故判定为 **交换端口不转发**，
  而非 bonding/IP 问题（见 §6）。
- 清理补救（**晚于测量窗口、明确记录**）：+180 s 预置官方
  `disabled=yes/:delay/disabled=no`（lan3/lan4）→ `post_measure_reinit_recovered=True`
  （ping 2/2，SSH 恢复）；该动作只用于恢复管理面以完成 G6，不参与 D-3 判定。
- 判定：**内核 D-3 恢复 PASS**；管理路径未恢复记为 **C19 teardown 异常（后续项）**。

## 6. 异常分析 — C19 后端 LAG teardown 残留

- 源码：`en7581_fp_work_lag/en7581_gsw.c` `en7581_gsw_bond_del()`：
  - 组在使用中且配对不完整时：`lag_group_restore()` + 对“另一成员”
    `lag_flush_member(other)` + `lag_port_reprogram(other)`；
  - **最后离开的成员只 `lag_flush_member(port)`，不再 `lag_port_reprogram`**
    （`lag_group_used` 已为 false）。
- 结果：最后离开的成员（本例 lan4）若在冻结核心释放流程中被置为非转发
  `stp_state`/端口状态，其 SSP/PCR 停留在非转发；官方 disable/enable 重初始化
  后恢复 → 与 §5 实测完全一致。
- 边界：仅 mode-1（后端活动）出现；mode-0 受官方模式门保护（后端静默），
  #41-1/#41-2/#41-3 三轮 mode-0 均无协助恢复。
- 与本波关系：属 **C19 后端 teardown**，与 D-3（`bond_release` admin UP）独立；
  后端 `.ko` 为冻结件（`2b03144e…`，禁止改动），列入后续项。

## 7. G6 清理与终态

- 对象清理：bond/scheduler/script/address 全清；`residue_*` 全 PASS；
  `tmp_probes_clean` PASS。
- `write-sect-since-reboot / total = 0 / 0`；`/export terse` 对 Boot #28 基线 **0/0**。
- 串口：136,211 B，sha256 `3b4ef6412bcaa9b58b1c92c032f81d205c9d90bf19a726f738d0bbe9d93fe0f6`；
  0 Oops/panic/BUG/soft lockup（既有 packet_hook `dev_add_pack` WARN 为历史同型）。
- 断电：relay `D0 01` → `c1 10`，hold 32 s，ping 100% 丢包；**板卡 OFF**；单飞锁释放。
- `Module.symvers` 全程 `8d6da9db…`；`Image.gz=14d27265…`；零 git（本轮不写仓库）。
- 已知例外（如实登记）：`/ip address` 的 `b41-eth3` 为测试 OOB 地址，cleanup 已删除；
  mode-1 的 +180 s 端口重初始化属清理补救，已在 §5 标注。

## 8. 证据与哈希

| 项 | 路径 | sha256 |
|---|---|---|
| 本报告 | `$S/board24_wp12c41/wp12c41_board41_report.md` | 见 `SHA256SUMS.b41` |
| G1 结果 | `10_g1/result.json`（61 checks） | 见 `SHA256SUMS.b41` |
| G2 结果 | `20_g2/g2_result.json`（36 checks） | 同上 |
| D-3 结果 | `30_d3/d3_result.json`（35 checks，1 known FAIL） | 同上 |
| 清理结果 | `90_cleanup/final_cleanup_result.json`（24/24） | 同上 |
| 串口（#41-3） | `logs/serial_boot41_final.log` | `3b4ef641…` |
| 自校验 | `SHA256SUMS.b41`（34 项） | `sha256sum -c` 全 OK |
| 前两轮存档 | `attempts/41-1_fixture_defect/`、`attempts/41-2_mgmt_anomaly/` | 各自 `SHA256SUMS.attempt*` |

## 9. 遗留 / 后续项

1. **C19 teardown**：最后离开成员的端口未重放 standalone 配置 → mode-1 管理口
   不转发；建议 `bond_del` 对离开成员无条件 `lag_port_reprogram(port)`（幂等），
   待后端解冻窗口处理。
2. mode-0 管理路径恢复用时约 11 s（+32.0→+43.2）；如需更快，由用户态评估，
   内核侧已按官方语义实现。
3. 本次未改任何内核 Image/DTB/后端/switch；仅换 bonding.ko 一个成员。
