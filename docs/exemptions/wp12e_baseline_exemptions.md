# WP12e / B.7 — 基线豁免登记册（正式）

- 文档 ID：`WP12E-B7-REGISTRY-20261201`
- 角色：B.7 基线豁免收尾（正式登记）；本波只做 REA 与文档，**零源码改动、零构建、零上板、零 git**
- 日期：2026-12-01（UTC）
- 平台：Nokia XG-040G-MD（Airoha EN7581 / AN7581），官方 RouterOS **7.26beta7** arm64 用户态；我方 6.18.60 realdev 内核（当前板载 `#135`）
- 路径变量：`$S=/home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod/realdevice_merge/staging/wp12`；`$K=/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev`
- 输入：0305 波 CLI 验收战役 1,135 例（`work/cli_test_726/`）、HANDOFF §6.B.5、B.1/B.4 分察文档、官方 7.26beta7/7.25.2 NPK 与内核镜像、官方 `net` 反编译语料
- 规则：R-01（REA-first / 官方二进制为准）、R-03（冻结与平台动作）、R-10（证据纪律）、S-1（冻结冲突向官方二进制对齐）

> **本登记册的效力边界**：登记“豁免”表示**不把该差异判为我方移植缺陷**，并不表示功能已实现、不把 FAIL/DIFF 改写为 PASS、不豁免未来版本的同名差异。任何超出官方二进制行为的扩展，必须由用户单独授权，另立扩展项。

---

## 0. 结论速览

| 编号 | 条目 | 案例数 | 战役状态 | 登记结论 | 行动 |
|---|---|---|---:|---|---|
| B.7-1 | B.1 隧道创建 `0x89f1` | 7 | DIFF ×7 | **正式豁免**：官方 7.26/7.25.2 arm64 基线同样不具备 | 不实现 compat shim |
| B.7-2 | DHCP-option ×7 | 7 | FAIL ×7 | **正式豁免**：7.23.8 基线已知用户态/数据类型缺陷，7.26 未变 | 不实现 serializer；如未来实现则重开 |
| B.7-3 | `/ip vrf` ×1 | 1 | FAIL ×1 | **不豁免**：官方 7.26 内核内建 VRF；改判为 #138 官方对齐修复项 | `CONFIG_NET_VRF=y` 后重测 |
| B.7-4 | 环境受限 E/H 项 | 8 项 | E/H/PARTIAL | **诚实记录**，不作为缺陷豁免，也不得伪造 PASS | 保持记录；具备条件后复测 |
| B.7-5 | B.4 `/switch` 子菜单 ×40 | 40 + 2 | DIFF-V ×40；DIFF ×2 | **38 项平台不适用归档 + 2 项 parity-error 归档 + 2 项待复测** | 复测 2 项；默认不实现 |

**关键改判**：原 HANDOFF §6.B.5 将 `/ip vrf` 与 DHCP-option 同列为“7.23.8 基线已知”。本波 REA 证明**官方 7.26beta7 arm64 内核内建 VRF 驱动**；`/ip vrf` 的失败是我方 6.18.60 内核 `CONFIG_NET_VRF` 未开，而不是官方基线能力缺失。因此：

- DHCP-option ×7：维持基线豁免；
- `/ip vrf` ×1：**撤销基线豁免**，转为 #138 官方对齐修复项；
- 8 个 FAIL 的账面不变（7 豁免 + 1 修复待办），不得用“新功能 FAIL=0”掩盖。

---

## 1. 登记口径与判定原则

### 1.1 什么算“基线豁免”

一个差异同时满足以下三条，才可登记为基线豁免：

1. **官方同平台行为对照**：官方 7.26beta7（或任务指定的 7.23.8 基线记录）在同一用户态/内核组合下表现相同或等价；
2. **证据可溯源**：官方二进制 REA（函数/地址/字符串/符号）、官方 rootfs 模块清单，或战役基线记录，三者至少其一，且能给出路径与哈希；
3. **不掩盖我方缺陷**：豁免理由不能是“先让它过”；若差异根因在我方内核/兼容层，必须转为修复项。

### 1.2 证据层级

| 层级 | 证据类型 | 本册用法 |
|---|---|---|
| L1 | 官方内核/根文件系统二进制（字符串、符号、反汇编、REA 伪代码） | VRF、隧道、switch 家族判定的决定性证据 |
| L2 | 官方 `net`/`libumsg` 用户态二进制与 console `.mem` | 用户态预期与菜单挂载判定 |
| L3 | 战役 `results.jsonl` / `evidence/<case>/` / `plan726/inventory.csv` | 案例状态、基线状态、回归对照 |
| L4 | 战役报告与分察文档（B2/B4/FINAL/HANDOFF/WP12c/WP12e） | 索引与交叉引用，不单独作为能力结论 |

### 1.3 全局“不声称”事项

- 不声称任何被豁免功能已经可用；
- 不声称被豁免案例在官方真实硬件上有过 transcript（本语料库没有官方 7.26 硬件 CLI transcript；官方能力判据来自官方二进制与验收套件定义）；
- 不声称 `FAIL`/`DIFF` 已被改写为 `PASS`；登记册只解释“为什么不计为我方回归”；
- 不声称未来版本（7.27+、其他架构、其他交换机家族）仍适用本册；
- 不授权修改官方 `/nova/bin`、`/nova/lib`、console `.mem`（PON R1）；
- 不授权在管理口 `lan4` 做破坏性测试，不授权写 flash/NAND（R-05/R-06）。

---

## 2. B.7-1 — B.1 隧道创建 `0x89f1` ×7（正式豁免）

### 2.1 案例

| # | Case ID | 路径 | 战役状态 | 板上 failure |
|---:|---|---|---|---|
| 1 | `TC-INTERFACE-GRE` | `/interface/gre` | DIFF | `adding tunnel failed` |
| 2 | `TC-INTERFACE-GRE6` | `/interface/gre6` | DIFF | `adding tunnel failed` |
| 3 | `TC-INTERFACE-IPIP` | `/interface/ipip` | DIFF | `adding tunnel failed` |
| 4 | `TC-INTERFACE-IPIPV6` | `/interface/ipipv6` | DIFF | `adding tunnel failed` |
| 5 | `TC-INTERFACE-6TO4` | `/interface/6to4` | DIFF | `adding tunnel failed` |
| 6 | `TC-INTERFACE-EOIP` | `/interface/eoip` | DIFF | `failed to add tunnel` |
| 7 | `TC-INTERFACE-EOIPV6` | `/interface/eoipv6` | DIFF | `failed to add tunnel` |

证据：`cli_test_726/results.jsonl`（7 条 `DIFF`）、`evidence/TC-INTERFACE-*/transcript.txt`、`wp12c_companion_gaps_rea.md` §2.1（7 例与 `net` 函数家族对应表）。

### 2.2 豁免理由（官方同平台同样失败）

1. **用户态契约**：官方 `net` 的 tunnel add 走 `ifreqDataIoctl(..., 0x89f1)`，`ifr_name` 取**用户新建接口名**，payload 为 **88 B 私有结构**（name@+4、laddr/raddr@+0x18/+0x28）；不是 Linux `struct ip_tunnel_parm`（52 B、name@0）。
2. **官方内核无工厂**：官方 7.26beta7 vmlinux 的 `dev_ifsioc`（`FUN_0062c2d0`）先 `__dev_get_by_name()`；设备不存在直接 `-ENODEV`，官方没有“按名字创建 tunnel”的私有工厂；`0x89f1` 只能落到已存在 netdev 的 `ndo_do_ioctl`。
3. **官方无驱动/模块**：7.26beta7 rootfs 共 **268** 个 `.ko`，7.25.2 rootfs 共 **260** 个 `.ko`，均无 `ip_gre/gre/ipip/sit/ip6_tunnel/ip6_gre` 驱动；官方 vmlinux 无 tunnel 类 `rtnl_link_ops`。官方 `ip_tunnel.ko` 只是 stock 5.6.3 helper，必须由缺失的 tunnel 驱动调用。
4. **我方 compat 链路不是根因**：6.18.60 的 `compat_sock_ioctl_trans → sock_ioctl → get_user_ifreq → dev_ioctl → dev_ifsioc → ndo_siocdevprivate` 完整；即使把隧道模块装进 initrd，名字不匹配 + payload 不兼容 + `0x89f2/0x89f3` 语义相反仍然导致失败。

### 2.3 证据指针

| 证据 | 路径 / 标识 |
|---|---|
| 分察文档 | `$S/wp12c_companion_gaps_rea.md` §2（sha256 `9a4696e91016a1f70b112f5558e34e9abefd126b1dbc6b8fa269e443b7ec3bf7`） |
| 官方 vmlinux | `work/kernel726/Image726.elf`（sha256 `2c79f464b5857123443de79d5f8914e713441ae3d14deb6a0ffef4dc978baa86`），`dev_ifsioc=FUN_0062c2d0`，`0x89f1` 站点 `0x6ceb50`、`0x6fbea0` |
| 官方 rootfs | `/home/free/rosroot-726b7/lib/modules/5.6.3`（268 `.ko`）、`/home/free/rosroot-7252/lib/modules/5.6.3`（260 `.ko`） |
| 战役记录 | `cli_test_726/results.jsonl`（7 条 DIFF）、`evidence/TC-INTERFACE-{GRE,GRE6,IPIP,IPIPV6,6TO4,EOIP,EOIPV6}/` |
| 本册证据摘录 | `$S/b7_evidence/06_tunnel_baseline_cite.txt` |

### 2.4 不声称 / 决定

- 不声称 GRE/IPIP/SIT/EoIP 隧道可用；
- 不声称我方 6.18 已装隧道模块就等价于官方能力；
- 不实现 `0x89f1` compat shim（HANDOFF §3.4 决定；官方同平台同样失败）；若用户要求“超出官方奇偶”的隧道扩展，另立显式扩展项，不混入本豁免。

---

## 3. B.7-2 — DHCP-option ×7（正式豁免）

### 3.1 案例

| # | Case ID | 路径 | 战役状态 | 失败串 |
|---:|---|---|---|---|
| 1 | `TC-IP-DHCP-CLIENT-OPTION` | `/ip/dhcp-client/option` | FAIL | `failure: Unknown data type!` |
| 2 | `TC-IP-DHCP-SERVER-OPTION` | `/ip/dhcp-server/option` | FAIL | `failure: Unknown data type!` |
| 3 | `TC-IP-DHCP-SERVER-OPTION-SETS` | `/ip/dhcp-server/option/sets` | FAIL | 依赖 option add；`Unknown data type!` |
| 4 | `TC-IPV6-DHCP-CLIENT-OPTION` | `/ipv6/dhcp-client/option` | FAIL | `failure: Unknown data type!` |
| 5 | `TC-IPV6-DHCP-RELAY-OPTION` | `/ipv6/dhcp-relay/option` | FAIL | `failure: Unknown data type!` |
| 6 | `TC-IPV6-DHCP-SERVER-OPTION` | `/ipv6/dhcp-server/option` | FAIL | `failure: Unknown data type!` |
| 7 | `TC-IPV6-DHCP-SERVER-OPTION-SETS` | `/ipv6/dhcp-server/option/sets` | FAIL | 依赖 option add；`Unknown data type!` |

### 3.2 豁免理由（7.23.8 基线已知，7.26 未变）

1. 战役计划 `plan726/inventory.csv` 的 7 行均带 `old_status=FAIL`、`old_reason="7.23.8 Unknown data type; watch"`；这是战役对 7.23.8 基线的权威记录。
2. `B2_REPORT.md` 的“Baseline comparison vs 7.23.8”明确：8 个 DHCP-option/VRF FAIL 在 7.23.8 → 7.26 保持不变；并给出“CLI/data-type 层问题，不是内核/fwdfast 回归”的定性。
3. `CLI_ACCEPTANCE_FINAL_REPORT.md` §7 将 7 个 DHCP-option 列为“known baseline FAILs”；§9 要求“解决或正式豁免”。
4. `OPTION-SETS` 两例是 option add 的依赖链，option add 失败即失败，不是独立缺陷。

### 3.3 证据指针

| 证据 | 路径 / 标识 |
|---|---|
| 战役结果 | `cli_test_726/results.jsonl`（sha256 `48c10eff346430a666402b6f71a776c6df083ddc6c0a7b0929bf4be57beb7c50`），7 行 `baseline_status=FAIL` |
| 基线计划 | `cli_test_726/plan726/inventory.csv`（sha256 `66b716fb997bf3a8a080c619becba2bdee959019185354a94b3b7909259829b8`），`old_status/old_reason` 列 |
| B2 报告 | `cli_test_726/B2_REPORT.md`（sha256 `85aeaed8e652844cc011ae7cd50dc71ecaa24cea9b11d01a5a8d3a19e74c94e3`）§Failure list + §Baseline comparison |
| 案例证据 | `evidence/<7 个 Case ID>/{result.json,transcript.txt}` |
| 快照报告 | `E:\project\ipq_router\XG-040G-MD\fwdfast\doc\20261201_0107\realdevice\CLI_ACCEPTANCE_FINAL_REPORT.md`（sha256 `cd48f5b857a6d0ec5f053f37db6f0692f082f9ee07c2bec96e778322d7d85ec6`）§6/§7 |
| 本册证据摘录 | `$S/b7_evidence/05_dhcp_baseline_records.txt` |

### 3.4 不声称 / 决定

- 不声称 7.26beta7 官方真实硬件也必然复现 `Unknown data type!`（本语料库没有官方 7.26 硬件 transcript）；豁免依据是**7.23.8 基线记录 + 7.26 未变的行为对照**，不是对官方硬件的推断。
- 不声称该缺陷“不是缺陷”；它只是**不计为我方移植回归**。
- 不实现 option serializer（HANDOFF §6.B.5 的“先正式豁免或实现 serializer”二选一，本册选择正式豁免）；若未来实现 serializer，必须重开这 7 例并重新验收。
- 证据保留限制：`cli_test_726` 树内未发现独立的 7.23.8 transcript（`find` 无结果）；7.23.8 状态以 `inventory.csv` 的基线列与 B2 报告为准。此限制如实登记，不抬高证据等级。

---

## 4. B.7-3 — `/ip vrf` ×1（不豁免；改判 #138 官方对齐修复项）

### 4.1 Q1 判决

**OFFICIAL_HAS_VRF = YES（官方 7.26beta7 arm64 内核内建 VRF 驱动，非模块）。**

因此：`/ip vrf` 的 FAIL **不是我方移植回归**，也**不是官方基线能力缺失**；它是**我方 6.18.60 内核配置缺口**。正确处理不是登记豁免，而是在 #138 打开 `CONFIG_NET_VRF` 并按官方行为重测。

### 4.2 官方内核证据（L1）

| 证据 | 观测 |
|---|---|
| 内核身份 | `Image726.elf`，ELF64 aarch64，`Linux version 5.6.3 (gitlab-runner@cicd-a13.mt.lv) #2 SMP Thu Nov 19 12:30:17 EET 2026`；sha256 `2c79f464b5857123443de79d5f8914e713441ae3d14deb6a0ffef4dc978baa86`；原始 `Image726` sha256 `fc16f87b40589c153c4b47282efcf4a5b8f11b8c1ade1f693be7a6b6ae8a4afa` |
| `vrf.c` 错误串 | `0x83f40a "Can not enslave an L3 master device to a VRF"`；`0x83f437 "Can not enslave loopback device to a VRF"`；`0x83f878 "VRF table id is missing"`；`0x83f890 "Invalid VRF table id"` |
| rtnl kind 字面量 | `0x8eb586 "vrf"`（独立 NUL 结尾字符串） |
| 内建 modinfo | `0x925982 vrf.version=1.0`；`0x925992 vrf.alias=rtnl-link-vrf`；`0x9259ba vrf.file=drivers/net/vrf`；`0x9259d3 vrf.description=Device driver to instantiate VRF domains`；`0x925a0c vrf.author=Shrijeet Mukherjee, David Ahern` |
| 活代码 xref | `0x574e00 adrp x1,0x8eb000` + `0x574e04 add x1,x1,#0x586` → `"vrf"`；`0x574e08 bl strlcpy` |
| REA 伪代码 | 过程 `0x574de8` → `strlcpy(param_2+4,&DAT_008eb586,0x20); strlcpy(param_2+0x24,&DAT_00894cc4,0x20);`；`DAT_00894cc4="1.0"`。与 GPL 5.6.3 `drivers/net/vrf.c:1124-1130` 的 `vrf_get_drvinfo()` 逐句对应（ethtool_drvinfo: driver@+4、version@+0x24） |
| L3 master 导出符号 | `0x736304 l3mdev_master_ifindex_rcu`、`0x7362d0 l3mdev_master_upper_ifindex_by_index_rcu`（`T`，已导出） |
| 模块清单 | 7.26beta7 rootfs 共 **268** 个 `.ko`，`find -iname '*vrf*'` 为空；7.25.2 rootfs 共 **260** 个 `.ko`，同样无 `vrf.ko`。7.25.2 内核 `Image`（sha256 `f5e8f34ba098a7320b7e9cb422a85a0086011515e1862a3d70faa918ea4865bb`）同样含 `vrf` 字面量与 `vrf.version=1.0` 等 4 处标记 |

**判定逻辑**：官方 vmlinux 含活 `vrf.c` 代码（不是只言片语：有 `vrf_get_drvinfo` 的完整可反编译函数与 `"vrf"` 字面量引用），且 7.26/7.25.2 rootfs 均不随包 `vrf.ko`；因此 VRF 是**内核内建（=y）**，不是模块。官方内核镜像未嵌入 IKCONFIG，无法直接读 `CONFIG_NET_VRF=y` 行；上述“代码在核 + 模块不在包”的组合是该结论的最强可得证据。

**内建 modinfo 对照**：同一 modinfo 区块（`0x925xxx`）还含 `fixed_phy.*`、`mdio_gpio.*`、`net_failover.*`；GPL 5.6.3 `.config` 明确 `CONFIG_FIXED_PHY=y`、`CONFIG_NET_FAILOVER=y`。这证明官方把内建驱动的 modinfo 也写进 vmlinux；`vrf.*` modinfo 与这些 `=y` 驱动同区，进一步支持 `vrf` 为内建而非残留模块元数据。

### 4.3 对照：GPL 5.6.3 `.config` 为什么不能作为反证

- `/home/free/ros-work/linux-5.6.3/.config`：`# CONFIG_NET_L3_MASTER_DEV is not set`，且无 `CONFIG_NET_VRF` 行。
- 该 `.config` 已知有 HZ=250 erratum（官方二进制实测 HZ=100）；本波进一步证明它在 VRF 上也**不代表官方 7.26 构建**：官方内核二进制明明含 vrf.c，而该 `.config` 却显示未启用。故按任务口径，只把 GPL `.config` 当“提示”，不当权威。
- 历史上下文：官方 7.14.2/7.20.8 rootfs 曾随包 `vrf.ko`（`/home/free/ros-work/root7142`、`root7208`）；7.23.8 rootfs（`root238mod`，257 `.ko`）与 7.25.2/7.26 均不再随包 `vrf.ko`。这与“后期改为内建”一致；但 7.23.8 内核本波未复核，不对其下能力结论。

### 4.4 官方用户态预期

- 验收套件 `TC-IP-VRF`：路径 `/ip/vrf`，action `A`（add），applicability `Y`，参数 `name*`、`interfaces*`；即**官方预期该命令成功**。
- 官方 `net`（sha256 `fc7ab1e5a2ac23ad363a9239bd15ca71440932f12adda264653d894be9029c95`）含：`/nova/store/net/vrf`、`VRF: failed to add kernel interface`、`vrf's supported`、`VRF: could not add vrf dev`、`vrf devices cannot be removed directly` 等字符串；说明用户态已有完整 VRF provider，只缺内核侧 `kind="vrf"` 的 netdev 支持。
- 我方板上（`#131`，`CONFIG_NET_VRF` 未开）实际失败：`/ip vrf add name=tc-vrf interfaces=lo` → `failure: failed to create device`；`/ip vrf print detail` 仍只有 builtin `main`；cleanup empty。
- 语料库限制：**没有**官方 7.26 硬件 CLI transcript；官方预期由套件定义 + 官方用户态/内核二进制证据构成。此点如实登记。

### 4.5 基线标签为何被撤销

`plan726/inventory.csv` 中 `TC-IP-VRF` 的基线理由是 `CONFIG_NET_VRF is not set; expected baseline FAIL again`。这句话描述的是**我方 6.18 内核配置**，不是官方 7.23.8/7.26 的能力观测。把它当作“官方基线已知”属于证据层级混用；本册按 R-01/R-10 改判：

- 原 7.23.8 基线 FAIL 记录保留为历史事实；
- 对 7.26beta7 的官方能力判定以官方内核二进制为准：**有 VRF**；
- 因此该案例不再是“豁免”，而是“**我方配置缺口，待 #138 修复**”。

### 4.6 #138 组成建议（明确）

**建议：ENABLE + RETEST。在 #138 将 `CONFIG_NET_VRF=y`，然后重跑 `TC-IP-VRF`；不要把该例登记为基线豁免。**

#### 4.6.1 配置与依赖

| 项 | 当前值（`$K/.config`） | #138 建议 |
|---|---|---|
| `CONFIG_NET_VRF` | 未设置（`# CONFIG_NET_VRF is not set`） | **`=y`**（与官方内建对齐） |
| `CONFIG_NET_L3_MASTER_DEV` | `=y` | 保持 |
| `CONFIG_IP_MULTIPLE_TABLES` | `=y` | 保持 |
| `CONFIG_IPV6` / `CONFIG_IPV6_MULTIPLE_TABLES` | `=y` / `=y` | 保持 |
| `CONFIG_NET_NS` | `=y` | 保持 |
| `CONFIG_MODULES` | `=y` | 保持（VRF 不需要模块化） |

Kconfig 依赖链（`$K/drivers/net/Kconfig:476-484`）：`NET_VRF` 依赖 `IP_MULTIPLE_TABLES`、`NET_L3_MASTER_DEV`、`IPV6 || IPV6=n`、`IPV6_MULTIPLE_TABLES || IPV6=n`。**全部已满足**，无新增依赖。

#### 4.6.2 为什么选 `=y` 而不是 `=m`

- 官方 7.26beta7：vrf 代码在核、rootfs 无 `vrf.ko` → 内建；
- `=m` 需要把 `vrf.ko` 放进 initrd 并预加载，还要依赖 `rtnl-link-vrf` 别名自动 modprobe（initramfs 环境下不可靠），且增加 `ros.insmodlate` 预算与 initrd 清单变更；
- `=y` 只改一行配置，与官方行为一致，风险最低。

#### 4.6.3 是否需要用户态改动

**不需要。** 官方 `net` 的 VRF provider、console 菜单与 `/nova/store/net/vrf` 均为官方原样；内核补上 `kind="vrf"` 的 netdev 后，`/ip vrf add/print/remove` 走既有 rtnetlink 路径。本项不涉及 `/nova/bin`、`/nova/lib`、console `.mem` 或独立 provider（PON R1 零改动）。

#### 4.6.4 工作量与风险

| 项 | 评估 |
|---|---|
| 源码改动 | 无；`$K/drivers/net/vrf.c` 为 6.18.60 stock，未改冻结模块 |
| 构建改动 | 一行内核配置 + 重编 #138；vrf.c 约 46.7 KB 源文件，内建增量小 |
| initrd/用户态 | 无变更 |
| 运行时风险 | 低：新增一个 netdev kind 与 pernet 注册；需确认 packet_hook 对新 vrf netdev 无异常（启动/增删时看串口 0 Oops） |
| 回滚 | 删除 `CONFIG_NET_VRF=y` 重编即可；无持久化副作用 |
| 验收动作 | `/ip vrf add` / `print detail` / `remove`；RAM-only、`write-sect=0`、export diff 0 |

#### 4.6.5 复测注意事项（重要）

战役命令用 `interfaces=lo`。官方 5.6.3 与 6.18 的 `vrf_add_slave()` 都明确拒绝把 netns loopback  enslave 到 VRF：

```
if (port_dev == dev_net(dev)->loopback_dev) {
    NL_SET_ERR_MSG(extack, "Can not enslave loopback device to a VRF");
    return -EOPNOTSUPP;
}
```

因此 `#138` 后可能出现两种情况：

1. **设备创建成功、`lo` enslave 失败**：这是官方同源行为，不是回归；应改用物理接口（如 `ether2`/`lan2`）做 enslave 复测，并把 `interfaces=lo` 的官方限制如实记录；
2. `add` 仍报 `failed to create device`：说明内核 VRF 未生效或用户态路径另有问题，按新失败重新诊断，不得回退为“基线豁免”。

验收判据建议由用户确认：至少验证“VRF netdev 创建 + `/ip vrf print` 可见 + 可删除”；数据面 VRF 路由不在本例范围。

### 4.7 不声称

- 不声称当前 `#135` 已支持 VRF（它没有）；
- 不声称 VRF 数据面/路由泄漏/多表转发已验收；
- 不声称官方真实硬件 transcript 存在；
- 不声称 `interfaces=lo` 的 enslave 会成功（官方内核明确拒绝）。

---

## 5. B.7-4 — 环境受限（E/H）诚实记录

本组**不是缺陷豁免**；它们必须保持原始状态码与注释，禁止为了提高通过率而改判 PASS。

| # | 项 | 案例 / 记录 | 状态 | 记录要点 | 证据指针 |
|---:|---|---|---|---|---|
| 1 | 2.5G 对端能力未确认 | `IT-DP-02` | **E** | ether2/ether3/lan2 无 2.5G 对端（peer 1G、server lan4）；历史 591.2/549.4 Mbps 仅参考，本轮未复测 | `evidence/IT-DP-02/result.json`；B4 §5.1(5) |
| 2 | PON 无光纤/OLT | `IT-PON-01` | **PASS（CLI 语义）/ 数据面 H** | pon1 作为普通以太口、无自定义 `/interface pon`；carrier off `waiting-for-link-up`，数据面如实记 H | `evidence/IT-PON-01/result.json`；HANDOFF §6.C |
| 3 | CMR 子树 ×27 | `TC-CMR-*` ×27 | **DIFF-V** | 7.26beta7 bundle 无 cmr 包；只暴露 `/cmr` 与 `/cmr/client`；不排期 | `results.jsonl`（27 条 DIFF-V）；FINAL §3.7/§6 |
| 4 | IPv6 connected-route 自愈缺口 | `IT-IPV6-01` | **PARTIAL** | router 地址镜像为 `blackhole fd00:91::/64`，无 connected prefix route；peer ping6 0/3；`ros.kroute` 仅 IPv4 一次性 | `evidence/IT-IPV6-01/result.json`；B4 §5.1(3)；B4 §6 |
| 5 | DHCP 守护进程 lease 消费 | `IT-DHCP-01` | **PARTIAL** | 配置对象有效，但 dhcp daemon 不消费 CLI 配置；udhcpc 无 lease、lease 表空、无 dhcp 日志 | `evidence/IT-DHCP-01/result.json`；B4 §5.1(7) |
| 6 | filter/NAT 计数归因不精确 | B4 观测项（`IT-FW-01` 以行为判 PASS） | 记录为限制 | 计数数量级/规则映射不可信；验收改用规则存在性 + 数据面命中行为，不使用计数器作为唯一证据 | B4 §5.1(8)；`evidence/IT-FW-01/` |
| 7 | P-17 `total-*` 字段 | WP12e QoS 负结果（非 TC） | **负结果（已记录）** | 本 compat 镜像不实现 `total-bytes/total-packets/total-rate/total-queued-*` 累计字段，恒 0；`reset-counters-all` 只清当前计数后可再生；未伪造 | `$S/board7_wp12c/wp12_board7_wp12c_report.md` §4.5（sha256 `335a1fd9…8070`）；HANDOFF §3.3 |
| 8 | `TC-QUEUE-MONITOR` / queue simple monitor 能力边界 | `TC-QUEUE-MONITOR`（`/queue/monitor`）与 WP12e `/queue simple monitor` | 战役 **PASS**；WP12e 记录 **E** | 战役 `/queue/monitor` 2 s 后 Ctrl-C，PASS；WP12e 复核 `/queue simple monitor <name> once` → `bad command name monitor`（board4/6/7 一致），作为 E 保留。二者路径不同，按最保守口径记录“monitor 能力受限” | `evidence/TC-QUEUE-MONITOR/result.json`；board7 report §A1/§4.6/§7 |

**不声称**：以上任何一项已具备数据面能力；任何 E/H/PARTIAL 都不得在汇总中计为 PASS。

---

## 6. B.7-5 — B.4 `/switch` 子菜单 ×40（38 平台不适用 + 2 待复测）与 2 项 parity-error

### 6.1 分察结论（引用 WP12e 批次一）

来源：`$S/switch/wp12e_switch_submenus_rea.md`（sha256 `ae40ae711ed8deafef23c1f67363c90d8f37aca3619792d4592c63365ad55629`），证据 `$S/switch/rea_evidence/01..07`，案例 TSV `06_cli_switch_diffv_cases.tsv`。

| 问题 | 结论 |
|---|---|
| 40 个 `/switch` DIFF-V 中本平台真实缺口 | **0 个已证实** |
| 平台不适用（IA-MUSIC 21 + IA-PROV 17） | **38 个** |
| 需按正确语法复测（RETEST） | **2 个**：`rule/reset-counters`、`rule/reset-counters-all` |
| 伴随 2 个 DIFF（`switch/vlan add`、`switch/rule add`） | **官方有意不支持 / parity-error**，非我方缺口 |
| 厂商 `MediatekSwitchOps` 是否暴露 Music/CRS 菜单 | **否**；官方 `net` 将 `variant 0x27` 固定映射到 `MediatekSwitchOps` |

### 6.2 判定理由

1. 板级 DTS 唯一匹配 `rb,switch-mt7531ae`；厂商 `switch.ko` 表 `switch_cfg_mt7531ae={51,39}`；运行期打印 `switch0 id=51 variant=39`。
2. 官方 `net` 的 Ops 工厂 `FUN_000927ec`：`variant 0x27` → `MediatekSwitchOps`；Music 家族走 `variant ∈ {9,0xb,0xc}`。官方 console `.mem` 中同名 `switch` 有三套架构（S1/S2/S3），S2/S3 是 Music 家族，S1 扩展页需要对应 provider；本板只挂载 S1 的 `host/port/port-isolation/rule/vlan/reset-counters`。
3. 38 项 IA 属于“把其它交换机家族（Music/CRS）的菜单并集当成此板应得功能”；按 R-01 应以官方二进制行为为准，不能靠改 `switch.ko` 让菜单出现。
4. 2 项 RETEST 是命令条目（非菜单），战役用 `... print` 探针把命令当菜单，得到 `bad command name reset-counters`，属探针语法假阴性候选；正确复测命令为 `/interface ethernet switch rule reset-counters`（若交互确认则回答 `n`）。
5. 2 项 parity-error：`vlan add` 与 `rule add` 均返回 `failure: not supported for this switch`；官方 `net` 在 variant 39 上无 VLAN/ACL 硬件路径，`switch.ko`/`en7581_fp` 也无对应引擎；属官方有意不支持。

### 6.3 登记状态

| 类别 | 数量 | 登记 | 是否可关闭 |
|---|---:|---|---|
| IA-MUSIC / IA-PROV | 38 | **平台不适用归档**（非豁免、非缺陷） | 可随 B.4 关闭 |
| RETEST `rule/reset-counters` 两例 | 2 | **待复测**（未复测前不判缺口、也不判豁免） | 复测后关闭 |
| parity-error `vlan add` / `rule add` | 2 | **行为奇偶归档**（官方有意不支持） | 可随 B.4 关闭 |

### 6.4 不声称 / 决定

- 不声称 `switch.ko` 已实现 Music/CRS 扩展页；
- 不声称 2 个 RETEST 的结果（复测前不下结论）；
- 不声称 VLAN/ACL `add` 可用；
- 默认采用 WP12e 的 **D0：按官方奇偶归档，不实现 40 项**；如用户授权 D1（超出官方奇偶的桥 VLAN 硬件卸载扩展），另立扩展项，且不会让 40 个 CLI 菜单出现。

### 6.5 40 例分类明细

前缀统一为 `TC-INTERFACE-ETHERNET-SWITCH-`。依据编号 E1–E7 沿用 `wp12e_switch_submenus_rea.md` §1.3（E1 console `.mem` 解析、E3 `net` Music/Ops、E4 VLAN/rule 路径、E6 战役 TSV）。

| # | 后缀（Case ID 去掉前缀） | 判定 | 依据 |
|---:|---|---|---|
| 1 | `ACL` | IA-MUSIC | E1/E3/E6 |
| 2 | `DSCP-QOS-MAP` | IA-MUSIC | E1/E3/E6 |
| 3 | `DSCP-TO-DSCP` | IA-MUSIC | E1/E3/E6 |
| 4 | `EGRESS-VLAN-TAG` | IA-MUSIC | E1/E3/E6 |
| 5 | `EGRESS-VLAN-TRANSLATION` | IA-MUSIC | E1/E3/E6 |
| 6 | `INGRESS-PORT-POLICER` | IA-MUSIC | E1/E3/E6 |
| 7 | `INGRESS-VLAN-TRANSLATION` | IA-MUSIC | E1/E3/E6 |
| 8 | `L3HW-SETTINGS` | IA-PROV | E1/E6 |
| 9 | `MAC-BASED-VLAN` | IA-MUSIC | E1/E3/E6 |
| 10 | `MULTICAST-FDB` | IA-MUSIC | E1/E3/E6 |
| 11 | `ONE2ONE-VLAN-SWITCHING` | IA-MUSIC | E1/E3/E6 |
| 12 | `POLICER-QOS-MAP` | IA-MUSIC | E1/E3/E6 |
| 13 | `PORT-LEAKAGE` | IA-MUSIC | E1/E3/E6 |
| 14 | `PROTOCOL-BASED-VLAN` | IA-MUSIC | E1/E3/E6 |
| 15 | `QOS` | IA-PROV | E1/E6 |
| 16 | `QOS-GROUP` | IA-MUSIC | E1/E3/E6 |
| 17 | `RESERVED-FDB` | IA-MUSIC | E1/E3/E6 |
| 18 | `SHAPER` | IA-MUSIC | E1/E3/E6 |
| 19 | `STATS` | IA-MUSIC（ext 页） | E1/E6 |
| 20 | `TRUNK` | IA-MUSIC | E1/E3/E6 |
| 21 | `UNICAST-FDB` | IA-MUSIC | E1/E3/E6 |
| 22 | `ACL-POLICER` | IA-MUSIC | E1/E3/E6 |
| 23 | `L3HW-SETTINGS-ADVANCED` | IA-PROV | E1/E6 |
| 24 | `L3HW-SETTINGS-MONITOR` | IA-PROV | E1/E6 |
| 25 | `QOS-MAP` | IA-PROV | E1/E6 |
| 26 | `QOS-MONITOR` | IA-PROV | E1/E6 |
| 27 | `QOS-PORT` | IA-PROV | E1/E6 |
| 28 | `QOS-PRIORITY-FLOW-CONTROL` | IA-PROV | E1/E6 |
| 29 | `QOS-PROFILE` | IA-PROV | E1/E6 |
| 30 | `QOS-RESET-COUNTERS` | IA-PROV | E1/E6 |
| 31 | `QOS-SETTINGS` | IA-PROV | E1/E6 |
| 32 | `QOS-TX-MANAGER` | IA-PROV | E1/E6 |
| 33 | `RULE-RESET-COUNTERS` | **RETEST** | E1/E4/E6 |
| 34 | `UNICAST-FDB-FLUSH` | IA-MUSIC + 探针备注 | E1/E6 |
| 35 | `L3HW-SETTINGS-ADVANCED-MONITOR` | IA-PROV | E1/E6 |
| 36 | `QOS-MAP-IP` | IA-PROV | E1/E6 |
| 37 | `QOS-MAP-VLAN` | IA-PROV | E1/E6 |
| 38 | `QOS-PORT-RESET-COUNTERS` | IA-PROV | E1/E6 |
| 39 | `QOS-TX-MANAGER-QUEUE` | IA-PROV | E1/E6 |
| 40 | `RULE-RESET-COUNTERS-ALL` | **RETEST** | E1/E4/E6 |

计数核对：IA-MUSIC/IA-PROV = 38；RETEST = 2；合计 40。另有 2 个 DIFF（`...-VLAN`、`...-RULE`）为 parity-error。

---

## 7. 汇总与验收口径

### 7.1 本册覆盖的案例计数

| 类别 | 数量 | 账面 | 处理 |
|---|---:|---|---|
| 隧道基线豁免 | 7 | DIFF | 关闭为官方基线限制 |
| DHCP-option 基线豁免 | 7 | FAIL | 关闭为 7.23.8 基线豁免 |
| VRF 修复待办 | 1 | FAIL | **保持 FAIL**，待 #138 修复重测后关闭 |
| switch IA 归档 | 38 | DIFF-V | 平台不适用，非缺陷 |
| switch parity 归档 | 2 | DIFF | 官方有意不支持 |
| switch 待复测 | 2 | DIFF-V | 未关闭，复测后定 |
| 环境受限记录 | 8 项 | E/H/PARTIAL | 保持原始状态 |

### 7.2 与 1,135 例战役总账的和解

- **报告发布时账簿**（`CLI_ACCEPTANCE_FINAL_REPORT.md` §0/§2/附录 A）：PASS 419 / PARTIAL 96 / DIFF-V 89 / DIFF 9 / FAIL 8 / FAIL-STAB 6 / E 96 / H 240 / P 127 / N 17 / X 25 / D 3。
- **当前 `results.jsonl` 归并账簿**（1,140 行、1,135 个 id；4 个 id 有复跑行，按 id 最新时间归并）：PASS 421 / PARTIAL 97 / DIFF-V 89 / DIFF 9 / FAIL 8 / **FAIL-STAB 3** / E 96 / H 240 / P 127 / N 17 / X 25 / D 3。差额来自 WP10/WP11 复跑：`IT-BR-03` FAIL-STAB→PASS、`IT-VPN-01` FAIL-STAB→PARTIAL、`TC-QUEUE-SIMPLE` FAIL-STAB→PASS；仍为 FAIL-STAB 的 3 例是 `TC-INTERFACE-BRIDGE-PORT-MONITOR`、`...-MST-OVERRIDE`、`...-MST-OVERRIDE-MONITOR`。
- 本册的所有豁免判定只依赖 **FAIL 8 / DIFF 9 / DIFF-V 89**，这三项在报告账簿与当前归并中完全一致；PASS/PARTIAL/FAIL-STAB 的差额不影响 B.7 结论。报告 §0 与 §7 对该差额的表述不一致，作为残留不确定项登记（见 §8.4）。
- `FAIL 8` = 7 DHCP-option + 1 VRF；本册豁免 7、留 1 修复待办。
- `DIFF 9` = 7 隧道 + 2 switch parity；本册全部归档。
- `DIFF-V 89` 包含 40 switch + 27 CMR + 22 其他；switch 40 中 38 归档、2 待复测。
- `E 96` 包含 `IT-DP-01/02` 等；`IT-PON-01` 状态为 PASS，但数据面 H 的注记保留。

### 7.3 验收口径

1. **不得**把本册的“豁免/归档”写成新增 PASS；
2. **不得**在汇总中把 VRF 继续标为“基线已知”；应标为“`#138` 官方对齐修复待办”；
3. **不得**在 2 个 switch RETEST 未执行前宣称 B.4 全部关闭；
4. 任何后续实现（VRF 之外）若得到用户授权，必须另立扩展条目，并重开对应案例；
5. B.7 关闭条件：7 隧道 + 7 DHCP 豁免登记完成；VRF 进入 #138 修复轨道；38 IA + 2 parity 归档；2 RETEST 有明确结论；E/H 记录完整。

---

## 8. 自检

### 8.1 计数自检（机器校验）

| 检查 | 命令/方法 | 期望 |
|---|---|---|
| FAIL = 8，其中 DHCP 7 + VRF 1 | `results.jsonl` 去重后按 id/status 统计 | 7 + 1 |
| 隧道 DIFF = 7 | 指定 7 个 Case ID 的状态查询 | 7 × DIFF |
| switch = 48（6 PASS + 40 DIFF-V + 2 DIFF） | 路径含 `ethernet/switch` 的去重统计 | 48 / 6 / 40 / 2 |
| switch IA = 38、RETEST = 2 | B.4 TSV 与分察表 | 38 + 2 |
| CMR DIFF-V = 27 | 路径前缀 `/cmr` + 状态 DIFF-V | 27 |
| VRF 官方能力 | 官方镜像字符串 + REA 伪代码 + rootfs 无 vrf.ko | 全部命中 |
| 总账簿一致性 | `results.jsonl` 按 id 最新时间归并 vs FINAL 报告 | FAIL 8 / DIFF 9 / DIFF-V 89 一致；PASS/PARTIAL/FAIL-STAB 有复跑差额（§7.2） |

### 8.2 哈希自检

- `$S/SHA256SUMS.wp12e_b7` 覆盖本文件与 `$S/b7_evidence/` 下全部交付证据（不含 sums 自身）；
- 生成后在服务器执行 `sha256sum -c SHA256SUMS.wp12e_b7`，要求全部 `OK`；
- 关键源哈希：`Image726.elf 2c79f464…baa86`、`Image726 fc16f87b…8a4afa`、`Image7252 f5e8f34b…4865bb`、官方 `net fc7ab1e5…029c95`、`results.jsonl 48c10eff…b7c50`、`inventory.csv 66b716fb…829b8`、`B2_REPORT.md 85aeaed8…c94e3`、`wp12c_companion_gaps_rea.md 9a4696e9…3bf7`、`wp12e_switch_submenus_rea.md ae40ae71…5629`、`board7 report 335a1fd9…8070`。

### 8.3 范围自检

- [x] 零源码改动（未编辑 `$S` 下任何源码/文档；仅新增 `$S/b7_evidence/` 与本文件）；
- [x] 零构建；
- [x] 零上板；
- [x] 零 git；
- [x] 未触碰并行 agent 的 `$S/wg/`、`$S/ppp/`；只读取完整的 `$S/switch/`；
- [x] ARM ELF 分析全部在服务器端 REA 完成（R-07）；ssh 全部带 `-F`；
- [x] 未写入凭据；未修改官方 `/nova/bin`、`/nova/lib`、console `.mem`。

### 8.4 残留不确定性（R-10）

1. 官方 7.26 内核未嵌入 IKCONFIG；“VRF=内建”由“代码在核 + rootfs 无 `vrf.ko`”推断，非直接读取配置行；置信度高但非配置级直证。
2. 官方真实硬件 CLI transcript 不在语料库；官方预期由套件定义 + 官方二进制证据构成。
3. 7.23.8 基线状态来自 `inventory.csv` 记录，未在 `cli_test_726` 树内找到独立 7.23.8 transcript；7.23.8 内核能力未复核。
4. VRF 复测的 `interfaces=lo` 会触发官方同源的 loopback 限制；PASS 判据需按 §4.6.5 由用户确认。
5. switch 2 个 RETEST 尚未上板执行；本册不预判结果。
6. `results.jsonl` 当前归并（PASS 421 / PARTIAL 97 / FAIL-STAB 3）与 FINAL 报告发布时账簿（PASS 419 / PARTIAL 96 / FAIL-STAB 6）存在复跑差额；FAIL 8 / DIFF 9 / DIFF-V 89 不变。报告 §0 的“FAIL-STAB 6（6 closed）”措辞与 §7 的“3 B1 已复跑 PASS”亦不完全自洽。本册不修正战役报告，只如实登记该差异，避免 B.7 汇总被误读。

---

## 附录 A — 证据文件索引

| 文件 | 内容 |
|---|---|
| `$S/b7_evidence/01_official_726_vrf_kernel.txt` | 7.26 官方内核 VRF 字符串/符号/反汇编/REA 伪代码/rootfs 清单 |
| `$S/b7_evidence/02_official_7252_vrf_kernel.txt` | 7.25.2 官方内核 VRF 标记与 rootfs 清单 |
| `$S/b7_evidence/03_6160_vrf_config_and_deps.txt` | `$K/.config`、Kconfig 依赖、loopback 限制、官方 net VRF 字符串 |
| `$S/b7_evidence/04_cli_vrf_case.txt` | `TC-IP-VRF` 套件定义、result/transcript、基线列、复测注意 |
| `$S/b7_evidence/05_dhcp_baseline_records.txt` | 7 个 DHCP-option 的 results/inventory/B2 基线证据 |
| `$S/b7_evidence/06_tunnel_baseline_cite.txt` | B.1 隧道分察 §2.2/§2.3 摘录、7 例状态、官方模块清单 |
| `$S/b7_evidence/07_switch_triage_cite.txt` | B.4 分察结论、40 例表、RETEST/parity、机器计数 |
| `$S/b7_evidence/08_env_limited_cite.txt` | IT-DP-02/IT-PON-01/IT-IPV6-01/IT-DHCP-01、B4 限制、P-17、monitor、CMR |
| `$S/b7_evidence/rea_vrf_getdrvinfo.out.json` | REA 6.10.1/Ghidra 12.2 伪代码输出（`evidence_id ev_a2aa121a…13abd`） |
| `$S/b7_evidence/rea_vrf_getdrvinfo.evidence.json` | REA 完整 Evidence 包（subject sha256 `2c79f464…`） |
| `$S/SHA256SUMS.wp12e_b7` | 本文件与全部证据的 SHA-256 清单（自校验） |

## 附录 B — 引用文档与哈希

| 文档 | 路径 | SHA-256 |
|---|---|---|
| HANDOFF 快照 | `E:\project\ipq_router\XG-040G-MD\fwdfast\doc\20261201_0107\HANDOFF.md` | `be76da5431390c5cc70932f8e949bfcae8df1e9c9b3062a286be587d6d3ddeda` |
| FINAL 报告快照 | `...\realdevice\CLI_ACCEPTANCE_FINAL_REPORT.md` | `cd48f5b857a6d0ec5f053f37db6f0692f082f9ee07c2bec96e778322d7d85ec6` |
| B.1 伴随缺口分察 | `$S/wp12c_companion_gaps_rea.md` | `9a4696e91016a1f70b112f5558e34e9abefd126b1dbc6b8fa269e443b7ec3bf7` |
| B.4 switch 分察 | `$S/switch/wp12e_switch_submenus_rea.md` | `ae40ae711ed8deafef23c1f67363c90d8f37aca3619792d4592c63365ad55629` |
| WP12e board7 报告 | `$S/board7_wp12c/wp12_board7_wp12c_report.md` | `335a1fd90f1491d7897c39ef9a49ac5561de2cee9227a244473ade0dc1348070` |

---

*本登记册由 WP12e/B.7 子 agent 生成并自校验；所有结论以服务器规范化源与官方二进制证据为准。*

---

## 附录 C — S-10 补充登记（2026-12-04，Boot #42）

> 本附录为 S-10 战役后的追加登记，不修改前文 B.7-1…B.7-5 的既有结论；
> 三处改动均以官方 5.6.3 / 7.26beta7 二进制 REA 证据为准（R-01/R-10/S-1）。

### C.1 S-10-1 — IT-BR-02：内核 compact link 通知（S-1，冻结通用路径）

- **条目**：`net/core/rtnetlink.c:rtmsg_ifinfo_build_skb()` 通知路径
  `ext_filter_mask 0 → 0x80000000u`（补丁
  `kernel/patches/0001-ros-compact-link-notify.patch`，`603e548e…`）。内核基线由
  `#140` 提升为 `#141`。
- **官方证据**：官方 5.6.3 CHR 精确内核（`BOOTAA64.EFI` `57e5555c…`，Linux 5.6.3 #2
  SMP 2026-11-19）实测 `RTM_NEWLINK` 通知无条件为 156 B compact 记录；官方 `net`
  的 ifaces 严格解析器 `FUN_0002b62c` 要求 `nlmsg_len==0x9c`、attr1 type==1 等，
  标准属性通知被丢弃。
- **我方分歧**：`#140` 通知为标准属性集（1508–1920 B，首 attr `IFLA_IFNAME`），
  导致桥重建后地址被判 `"interface down"`（`I - INVALID`）。
- **S-1 理由**：为对齐官方二进制行为，允许修改通用 rtnetlink 通知路径；影响面仅
  通知构造（dump 不变），板级生产消费者为 RouterOS 用户态（预期即 compact）。
- **回退**：反向应用补丁 → 重建 `Image.gz`；FIT 内核成员换回 `Image.gz.k140`
  （`14d27265…`）。
- **验收**：QEMU `#141` V0/V1/V2/V4/V5 自愈、V2 5/5、合并门 0 FAIL；真板 Boot #42
  V1/V2/V5 PASS。证据：`wp12s10_itbr02_fix_design.md`（`f5115906…`）§5–§6。

### C.2 S-10-2 — C19 teardown：`lag_port_reprogram` SSP 翻译（我方后端缺陷修复）

- **条目**：`en7581_fp_work_lag/en7581_gsw.c` 的 `lag_port_reprogram()` 按冻结核心
  `switch_port_sync_stp()` 同一规则翻译 SSP（`stp_state 0 → 3`；bond 非 active 且有
  isolation 组时 `→1`），并对每个离开成员无条件重放（补丁
  `modules/en7581_fp_work_lag/patches/wp12c19u_bond_del_reprogram.patch`，
  `ccbd0cf3…`）。
- **性质**：不是基线豁免，而是我方后端缺陷修复（Boot #41 lan4 不转发）；登记以便
  追溯。源码 `907427d7…` → `en7581_fp.ko=5b900d15…`/1,355,264 B。
- **官方对齐**：release 的 `dev_close()` 先由 `switch_port_stop()` 清 `stp_state`，
  工作队列在 RTNL 之后运行；原实现把 0 直接写进 SSP（DISABLED）。冻结核心自身
  `switch_port_sync_stp()` 的 0→forwarding 规则是唯一正确翻译。
- **验收**：QEMU C19 42/0 + teardown mode-1/mode-0 PASS；真板 Boot #42 mode-0 +
  mode-1×2 PASS（SSP `0xffff`、PCR matrix `0x40`、flags `0x1003`、~43 s 自愈）。
  证据：`docs/notes/wp12c19u_bond_del_reprogram_notes.md`（`f146404a…`）。

### C.3 S-10-3 — packet_hook DHCP RX tap（我方移植缺口修复）

- **条目**：`packet_hook/main.c` 恢复官方 5.6.3 的 DHCP 收包路径：包类型注册
  `ETH_P_IP`（非 `ETH_P_ALL`）、NETLINK 27 group 3 的 RX UDP tap、
  `packet_hook_send_raw` 的 L2 起点与原生 id（补丁
  `modules/packet_hook/patches/wp12s10_packet_hook_rx_tap.patch`，`65e2a256…`，
  182 行）。
- **性质**：我方移植缺口修复（IT-DHCP-01 真实缺陷），非基线豁免；源码
  `23aa51b2…` → `packet_hook.ko=b6f4d15f…`/1,308,744 B。
- **官方证据**：`packet_hook.ko` 5.6.3 `FUN_0010117c`（UDP tap 规则）、
  `FUN_00100de0`（send_raw）、`init_module 0x122700`（`ETH_P_IP` packet_type）；
  `dhcp` 7.26beta7 `0x478bc`（`createPacketHookListener(cb,4)`）。
- **验收**：QEMU DHCP client `bound` + 四步 pcap；真板 Boot #42 server/client
  lease `bound`、`/log` assigned/got IP。证据：
  `wp12s10_dhcp_ipv6_fix.md`（`432d17cb…`）。
