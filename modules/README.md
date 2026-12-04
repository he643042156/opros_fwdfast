# modules/ — fwdfast_kmod 源码快照

## 1. 快照来源与时间

- 来源：实验服务器 `/home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod`
- 快照时间：**2026-12-04 09:45 CST 左右**（服务器时间）
- 方式：按既有 mirror recipe rsync（排除 `*.o`、`*.ko`、`*.a`、`*.mod`、`*.mod.c`、
  `*.cmd`、`.*.cmd`、`*.d`、`.tmp_versions`、`modules.order`、`Module.symvers`、
  `*.tar.gz`、`*.log`、`__pycache__`、`*.pyc`）。
- 快照后复核：无符号链接、无构建产物泄漏；逐树 `sha256` 清单见 `SHA256SUMS.modules`。

## 2. 最终模块清单

| 目录 | 角色 | 文件数 |
|---|---|---:|
| `en7581_fp_work_lag/` | **最终 EN7581 后端**（含 Boot #40 模式门） | 27 |
| `switch_work_c6/` | **冻结 switch 框架 + C6 FDB 删除修复** | 9 |
| `packet_hook/` | 内核静态键 hook / 快速路径 ABI | 22 |
| `phy_helper/` | PHY helper 导出 | 21 |
| `xt_misc/` | xtables 兼容目标 | 2 |
| `mpls_fp/` | MPLS fastpath | 2 |
| `pppoefp/` | PPPoE fastpath | 2 |
| `cls_linear/` | 分类器 linear | 2 |
| `cls_fw/` | 分类器 fw | 2 |
| `imq/` | IMQ engine | 2 |
| `l2tp/` | L2TP | 2 |
| `vxlan2/` | VXLAN | 6 |
| `unicl/` | unicast 加速/兼容 | 8 |
| `traffic_gen/` | 流量生成 | 3 |
| `dot1x/` | 802.1X | 2 |
| `romon/` | RoMON | 2 |
| `alder_eth/` | IPQ9574 参考驱动（**仅参考，不用于 EN7581 板**） | 36 |
| `include/` | 公共 ABI 头（`fwdfast.h`） | 1 |
| `kernel/` | 内核 ABI 头/补丁辅助（`ros_fastpath.h`、DTS 助手） | 9 |

合计 164 个文件，约 3.3 MB（不含构建产物）。

> **警告：绝不从旧基线 `en7581_fp/` 重建。** 该目录是历史基线，已被 `en7581_fp_work_lag/`
> 取代；本仓库 **有意不包含** `en7581_fp/` 以及 `en7581_fp_work_c*`、`en7581_fp_merge` 等
> 中间工作树，避免误构建。最终后端只有一个：`en7581_fp_work_lag/`。

## 3. 最终后端快照状态（与 Boot #40 Phase P 对齐）

Boot #40 波次在 2026-12-04 07:41 CST 对 `en7581_fp_work_lag` 应用模式门补丁并重建：

| 项 | 值 |
|---|---|
| 模式门补丁 | `lag_bond_mode_offloaded()` 插入 `en7581_gsw.c`（仅 active-backup/xor/802.3ad 进入 C19 notifier） |
| 模式门后源码 `en7581_gsw.c` sha256 | `3678fccdfd1356a8a16545c77cc9debcb3a7dd2c2f209263188a1802c0d13b05` |
| 快照内 `en7581_gsw.c` 实测 sha256 | 同上（一致） |
| 模式门后 `en7581_fp.ko` sha256 | `2b03144e305af68ebfc10df7450149b02c4987ae3dd0c99296a1f67288d797e7` |
| `.ko` 大小 | 1,354,936 B |
| Phase P QEMU | **PASS**（`20_p2_qemu`: C3 12/0, C19 37/0, C1 47/0, C2 11/0, C4 11/0, C5 9/0, P4 23/0, Q1 34/0；crash reparse raw=1 remaining=0） |
| 快照时树状态 | 07:42 构建后无 mtime 变化（至 09:35 仍静默），可安全快照 |

该快照即为 Boot #40 上板所用模块源码。Boot #40 若产生后续模块修订，将另行提交，
本快照不自动包含。

## 4. 构建

### 4.1 推荐：`build_final.sh`

`build_final.sh` 是面向本仓库目录布局的最终构建脚本（`build_all.sh` 是实验服务器历史清单，
其中 `switch`/`en7581_fp` 目录名与本仓库不一致）。

```bash
export KDIR=<patched 6.18.60 kernel tree>
export TOOLCHAIN=<PONWRT>/staging_dir/toolchain-aarch64_cortex-a53_gcc-14.4.0_musl
export WORK=<repo>/modules
./build_final.sh
```

构建顺序（同时满足符号依赖）：

```
packet_hook → phy_helper → switch_work_c6 → cls_linear → cls_fw → imq → en7581_fp_work_lag → 其余
```

`en7581_fp_work_lag` 依赖 `switch_work_c6`、`phy_helper`、`packet_hook` 的
`Module.symvers`；`switch_work_c6` 依赖 `phy_helper`、`packet_hook`。

### 4.2 最终产物哈希（实验服务器基线）

| 产物 | sha256 | 大小 |
|---|---|---|
| `switch_work_c6/switch.ko` | `678f0e0d5a411cc49843566a5879099691b66d1dbcebfee0603ebe727aa9f039` | 549,336 B |
| `en7581_fp_work_lag/en7581_fp.ko` | `2b03144e305af68ebfc10df7450149b02c4987ae3dd0c99296a1f67288d797e7` | 1,354,936 B |
| patched `bonding.ko`（见 kernel/PATCHES.md） | `6b806fa7a9f7042e00a60587d8cf0fb05a8ac4a449c9f4bca2c403019e14c59d` | 1,280,080 B |

### 4.3 板侧加载顺序

```
packet_hook → phy_helper → switch → en7581_fp
```

`bonding.ko` 在需要 LAG 的场景由 RouterOS 用户态按需加载；它会通过
`__symbol_get("switch_bond_add")` 等符号进入冻结 switch 框架。

## 5. 构建纪律

- 外部模块构建（`make -C $K M=<module> modules`）不应改写 `$K/Module.symvers`；
  每次构建后核对基线 sha `8d6da9db…`。
- in-tree 单模块（如 bonding）可能改写 `Module.symvers`，构建前备份、构建后恢复。
- 不要在本仓库内保留 `*.ko`/`*.o`/`*.cmd`；它们被 `.gitignore` 与 credscan/artifact 检查排除。
- 旧基线 `en7581_fp/` 不在仓库中；不要从任何历史工作树复制模块冒充最终后端。

## 6. 清单

`SHA256SUMS.modules` 覆盖本目录全部 164 个文件；仓库根 `SHA256SUMS` 覆盖全仓库。
