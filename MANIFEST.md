# MANIFEST — opros_fwdfast

- 仓库角色：RouterOS 内核**通用模块**实现（GENERIC / COMMON）。
- Provenance：单仓 `opros_fwdfast` **原地重构**（保留全部 campaign 历史）；
  拆分基线 `f4effb48cfad41d19df95ddbe3e22346037aa5bc`（2026-12-06）。
- 设计：`wp12s11r6_split_design.md`（sha `cafb2db4…`）；重算与逐路径映射见 `SPLIT.md`。
- 拆出目标：`opros_dev`（平台后端/内核补丁/PONWRT）180 文件；
  `opros_build`（构建环境/项目文档/板级证据）1828 文件。

## 内容统计

| 目录 | 文件数 |
|---|---:|
| `modules/`（通用模块 89 + bridge2 44 + baseline 28 + bridge2/patches 3 + bridge2_netfilter 3 + mesh 10 + ovpn 13 + kernel 2 + include 1 + 根 5） | 198 |
| `docs/campaign/bridge2_fidelity/` | 88 |
| `docs/notes/` | 27 |
| `docs/recovery/` | 6 |
| 顶层（README/MANIFEST/SPLIT/.gitignore/SHA256SUMS） | 5 |
| **合计（tracked）** | **324** |

- 保留自单仓的 tracked 内容：**270**（modules 188 + docs 82）；另加仓内移动后的 bridge2 README 2 篇。
- 拆分支持新增：**7**（README/MANIFEST/SPLIT/.gitignore + `modules/bridge2/README.md` + `modules/bridge2/baseline/README.md` + SHA256SUMS）。
- 拆分后功能新增：wp12s11r13 **2**（`modules/ovpn/tools/ovpn_realpeer.c`、`docs/recovery/wp12s11r13_ovpn_dataplane.md`）；
  wp12s11r14 **38**（bridge2_netfilter 3 源文件 + bridge2 链接补丁 1 + ovpn 回滚补丁 2 +
  `wp12s11r14_netfilter` 报告/REA 证据 30 + V1/TCP 修复报告 2）。
- 内容字节数（316 个内容文件，不含 `.git` 与 `SHA256SUMS`）：**5,007,430 B**。

## 校验

- `SHA256SUMS`：全部 tracked 内容文件（`SHA256SUMS` 自身除外）。
- `modules/SHA256SUMS.modules`：模块源码逐文件哈希（本波按拆分后模块集重生成）。
- credscan（2026-12-06）：**PASS** —— 高信号模式（glpat/私钥/SSH 公钥/ROS_PASSWORD/SSHPASS）与赋值型 secret 扫描 0 命中；本仓无硬编码凭据。

## 最近变更（2026-12-07 wp12s11r14 / 内核 #149 晋级）

- **bridge2**：`Makefile` 在 `CONFIG_BRIDGE_NETFILTER=y`（#149）时条件链入 `br_nf_core.o`
  （`4d49966b…`）；源码本身已是 6.18 上游宏内实现，故 S-1 豁免仅限 Makefile
  （证据与豁免条目见 `docs/campaign/bridge2_fidelity/wp12s11r14_netfilter/module_recovery_20261207.md` §7）；
  回滚补丁 `modules/bridge2/patches/0001-bridge2-link-br_nf_core-when-CONFIG_BRIDGE_NETFILTER.patch`
  （`497ff4c0…`）。21 导出与 `Module.symvers` 逐字节不变（`2362c43f…`）。
- **bridge2_netfilter**：新增官方 5.6.3 br_netfilter 对齐模块——
  `br_netfilter_hooks.c` `826e3e2b…`、`br_netfilter_ipv6.c` `b751975b…`、`Makefile` `bea57483…`；
  与官方 `bridge2_netfilter.ko`（`e492c37e…` 同源）对齐，依赖 bridge2。
- **ovpn V1/TCP**：两条修复——`ovpn_socket.c` `72181154…`（过早 `return` 不 drain RX ring）、
  `ovpn_crypto.c` `881c1f84…`（GCM/TCP AAD 跳过 2 B 长度前缀）；回滚补丁
  `modules/ovpn/patches/ex-ovpn-tcp-{rx-drain-01,gcm-aad-02}.patch`；豁免登记
  `opros_build/docs/exemptions/wp12s11r14_ovpn_v1tcp_exemptions.md`（`5857afd4…`）。
- **验收**：#149（`Image.gz 5402b2ba…`、config `0e24335f…`）Boot #55 真机 PASS
  （G1 28/28、硬件数据面 56/56、spot 13/13、ovpn 18/18）；板级证据
  `opros_build/docs/board/reports/board36_wp12s11r14_wave5b/`。
- **报告**：`docs/campaign/bridge2_fidelity/wp12s11r14_netfilter/`（recon `4959d99f…`、
  module_recovery `250dc0e1…`、integration_qemu `54919995…`、metrics_packaging `0d620cb1…`、
  S1_DECISION `31008078…`）；`docs/recovery/wp12s11r14_ovpn_v1tcp_{fix,qemu}.md`。
- #149 基线产物见下节；#147 历史值：packet_hook `315586dc…`、bridge2 `1937f186…`、
  switch `678f0e0d…`、mesh `f12cb6d7…`、ovpn `ea47284c…`。

## 关键去向（拆分后）

| 项 | 位置 |
|---|---|
| K1 PPP ABI `0002-…` | `opros_dev/kernel/patches/`（D1 裁定） |
| 内核 reduced 0001（98 文件） | `opros_dev/kernel/patches/` |
| bridge2 sentinel `0003-…` / br_nf_core 链接 `0001-…` | `modules/bridge2/patches/`（D2 裁定；sentinel 语义已折叠；链接补丁为 S-1 回滚件） |
| bridge2_netfilter 模块 | `modules/bridge2_netfilter/`（wp12s11r14） |
| bridge2 源码基线（27 文件） | `modules/bridge2/baseline/`（历史，不构建） |
| `en7581_fp` 后端 | `opros_dev/modules/en7581_fp/` |
| 构建 runbook | `opros_build/README.md` |

## #149 晋级基线产物（Boot #55 真机 PASS，2026-12-07）

| 产物 | sha256 | 大小 |
|---|---|---|
| `packet_hook.ko` | `10d7909bd17cda1fcb313991a52434121c80fc67341ef7b96e1f8aa86d184fd7` | 1,309,512 B |
| `bridge2.ko` | `adfb1157956619a243652c6b86defcb1350df6f64752d671ea48454200c177ba` | 3,282,392 B |
| `bridge2_netfilter.ko` | `630e08786e50e69a639143a5b7b01309332c21ef0e8c80d0144119a808d9417e` | 250,736 B |
| `switch.ko` | `eb1b254aabbe280f2038ec618b2f78c1faacd682a1da6af2d0fc0c9c3c63be2d` | 549,736 B |
| `mesh.ko` | `10eb30b5501b28f4aa3dcc56909b4f141bfbef83b45235f128f58ebc0f49d80c` | 321,248 B |
| `ovpn.ko` | `32b82f5f3e714bf08ec73218a8c00b0aa056609767b9d66f8c54abad24cecd9e` | 511,840 B |

## 最近变更（2026-12-10 IGMP 0x73 私有 ABI / S-7 第②–⑤步）

- **bridge2 RTM_NEWIGMP(0x73) 移植**：官方 7.26beta7 双向私有 ABI——内核
  `br_igmp_notify`（RTNLGRP_BRIGMP=34，nested MDBA_IGMP，PCKT=完整以太帧、
  PORT=端口 ifindex、VID）与 `(PF_BRIDGE,0x73)` flat 注入 doit
  `br_igmp_add`（BH disabled 调用 `br_multicast_rcv(..., inject=true)`，
  注入抑制再通知）。6.18 事实：0x73 空闲（msgindex 99<108）、组 34 可用
  （MCTP=n），无需 UAPI/core 改动。
- **源码 delta**：6 文件 **+236/−27**——`br_private.h`（`479d9443…`）、
  `br_mdb.c`（`acdd667a…`）、`br_multicast.c`（`3fb1c7fd…`）、
  `br_input.c`（`6ffed197…`）、`br_device.c`（`6d196c1b…`）、
  `br_netlink.c`（`c5b7310b…`）。
- **回滚补丁**：`modules/bridge2/patches/0002-bridge2-rtm-newigmp-abi.patch`
  （`c4c89f810e266dbbfec657f9855db5945ee584a90721493df7e2b469db18f36c`）；
  `git apply -R` 后六文件逐字节回到 §1 基线（B7 源码级 PASS）。
- **证据/报告**：`docs/campaign/bridge2_fidelity/igmp_rtm_newigmp_20261210/`
  —— 契约 `f611c2fc…`、实现/QEMU `924e394a…`、真机 Board #70
  `5e9a3656…`、S-1 豁免 `2560250b…`（原样保存）+ 板级状态 addendum。
- **验证**：QEMU 19/19 PASS（S-5）；真机 Boot #70（FIT `c5e0f463…`，
  initrd 仅换 `bridge2.ko` `adfb1157…`→`de5f646f…`，成员 diff=1）
  **PARTIAL**：B1 PASS；B2/B3/B4 PENDING-CREDENTIALS（板上无 ROS 桥、
  官方 bridge2 daemon 未运行、无 ROS_*）；B5/B6/B7 PARTIAL；官方二进制零改动；
  Q-USER-1 PENDING-USER。详见板级报告。
