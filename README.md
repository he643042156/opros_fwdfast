# opros_fwdfast — RouterOS 内核通用数据面模块（GENERIC / COMMON）

> **角色**：保留重写的 RouterOS 内核**通用模块**实现——`packet_hook` 静态键 hook 框架、
> PHY/switch 抽象、xtables/分类器/IMQ、协议模块（L2TP/VXLAN/MPLS/PPPoE/unicast/RoMON/
> dot1X/traffic-gen）、以及按官方 5.6.3 结构恢复的 `bridge2`、`mesh`、`ovpn`。
>
> **Provenance**：本仓由单仓 `opros_fwdfast` **原地重构**而来（保留全部 campaign 历史）。
> 拆分基线：`f4effb48cfad41d19df95ddbe3e22346037aa5bc`（2026-12-06，Boot #51）。
> 拆分设计：`wp12s11r6_split_design.md`（sha `cafb2db4…`）；逐路径映射见 `SPLIT.md`。
>
> 平台后端与内核补丁不在本仓：见 `opros_dev`；构建编排/项目文档见 `opros_build`。

## 1. 三仓关系

| 仓 | 职责 |
|---|---|
| `opros_build` | 镜像构建环境（FIT/initrd/memtool/harness/项目文档）；本仓是其子模块 |
| `opros_dev` | EN7581 平台后端 + 内核补丁/defconfig/DTS + PONWRT 子模块 |
| `opros_fwdfast`（本仓） | RouterOS 内核通用模块实现与模块级笔记 |

本仓**不包含**内核树补丁、defconfig、板级 DTS、`en7581_fp` 后端或 PONWRT 源码；
这些在 `opros_dev`。K1 PPP ABI 补丁（`0002-…`）按 2026-12-05 D1 裁定归 `opros_dev`。

## 2. 模块清单

| 目录 | 产物 | 角色 | 关键依赖 |
|---|---|---|---|
| `packet_hook/` | `packet_hook.ko` | 内核静态键 hook / fast-path ABI（含 patches/） | — |
| `phy_helper/` | `phy_helper.ko` | PHY 抽象层；Marvell 仅 ops stubs（用户裁定） | packet_hook |
| `switch_work_c6/` | `switch.ko` | 冻结 switch 框架 + C6 FDB 删除修复（保留目录名，D8） | phy_helper, packet_hook |
| `bridge2/` | `bridge2.ko` | 官方 5.6.3 `bridge2.ko` 对齐的独立桥模块（导出面 21/21）；含 `baseline/` 历史基线与 `patches/` sentinel 原件 | packet_hook（官方位置在 switch 之后） |
| `cls_linear/` | `cls_linear.ko` | 分类器 linear | — |
| `cls_fw/` | `cls_fw.ko` | 分类器 fw | — |
| `imq/` | `imq.ko` | IMQ engine | cls_fw, cls_linear |
| `mpls_fp/` | `mpls_fp.ko` | MPLS fastpath | packet_hook |
| `pppoefp/` | `pppoefp.ko` | PPPoE fastpath | packet_hook |
| `xt_misc/` | `xt_misc.ko` | xtables 兼容目标 | packet_hook |
| `l2tp/` | `l2tp.ko` | L2TP | packet_hook |
| `vxlan2/` | `vxlan2.ko` | VXLAN | packet_hook |
| `unicl/` | `unicl.ko` | unicast 加速/兼容 | packet_hook |
| `traffic_gen/` | `traffic_gen.ko` | 流量生成 | packet_hook |
| `dot1x/` | `dot1x.ko` | 802.1X | packet_hook |
| `romon/` | `romon.ko` | RoMON | packet_hook |
| `mesh/` | `mesh.ko` | RouterOS mesh 恢复模块（packet_hook raw-RX 客户端） | packet_hook |
| `ovpn/` | `ovpn.ko` | RouterOS ovpn 恢复模块（/dev/ovpn + 每会话 netdev） | —（packet_hook 可选） |
| `include/` | `fwdfast.h` | 公共 ABI 头 | — |
| `kernel/` | `ros_fastpath.h` 参考副本 | 内核 ABI 头参考；**权威版本在 `opros_dev` 主补丁** | — |

## 3. 构建

### 3.1 前置

- 已按 `opros_dev/kernel/PATCHES.md` 打好内核补丁并构建的内核树（`KDIR`）；
- PONWRT 工具链（`TOOLCHAIN`）；
- 通用模块先于平台后端构建。

```bash
export KDIR=<patched 6.18.60 kernel tree>
export TOOLCHAIN=<PONWRT>/staging_dir/toolchain-aarch64_cortex-a53_gcc-14.4.0_musl
./modules/build_all.sh
```

构建顺序（满足符号依赖与官方装载位置）：

```
packet_hook -> phy_helper -> switch_work_c6 -> bridge2
  -> cls_linear -> cls_fw -> imq
  -> mpls_fp / pppoefp / xt_misc / l2tp / vxlan2 / unicl / traffic_gen / dot1x / romon
  -> mesh -> ovpn
```

官方派生**装载顺序**：`packet_hook → phy_helper → switch → bridge2 → air_en8811h →
en7581_fp → xt_misc → …`（bridge2 链接期导入 packet_hook 13 个符号与 switch 的
`switch_sched_mc_flood_update`/`per_cpu_xmit_switched`，官方位置在 switch 之后）。

`CHECK_ONLY=1 ./modules/build_all.sh` 只解析路径并打印 make 命令，不调用编译器
（多仓 layout 冒烟用）。

### 3.2 #147 时代产品哈希（实验服务器基线）

| 产物 | sha256 | 大小 |
|---|---|---|
| `packet_hook.ko` | `315586dcec081f900657ea30405604c4345f3965ad45fe92e4719858a3899a4e` | 1,308,744 B |
| `bridge2.ko` | `1937f1866a72da31bea012890a0eedaaafa2270d958717803a369b11ec5b6027` | 3,241,824 B |
| `switch.ko`（`switch_work_c6`） | `678f0e0d5a411cc49843566a5879099691b66d1dbcebfee0603ebe727aa9f039` | 549,336 B |
| `mesh.ko` | `f12cb6d77b031159719c316db7a661ae95a527717f913dc310657d69a5f861b4` | 320,992 B |
| `ovpn.ko` | `e59b61cf3e29d11a9bd20cd7d9b2dd846b85a302cb5c27da6166a9b094aeb141` | 511,408 B |
| `en7581_fp.ko`（dev） | `9b87d899dc4f8bf8e383cb7db14ea0dd5f8aa4edf1cc3c73599b973f1eaa6450` | 1,359,848 B |
| `bonding.ko`（dev build-time） | `f684d450bb3f2853adb200fbb96e25c0836951f2f418972beafa527fbd372dac` | 1,280,216 B |
| `ppp_generic.ko`（dev K1） | `6f9851ace2f1bc3a6c1c304cbcb1c8f1e8c4cd65a20e991859981829695420cb` | 556,816 B |

## 4. 文档

| 路径 | 内容 |
|---|---|
| `docs/campaign/bridge2_fidelity/` | bridge2 模块化/语义/官方奇偶验收（52 文件，含 wp12s11r7 证据） |
| `docs/notes/`（27） | switch 框架 9、PPP 9、cls_fw 2、cls_linear 1、imq 1、pppoefp 1、根 4 |
| `docs/recovery/`（3） | mesh/ovpn 源码恢复与 ovpn add 根因 dossier |
| `modules/README.md` | 模块清单与构建说明 |
| `modules/INTEGRATION_TODO.md` | 模块实现遗留（历史） |
| `modules/bridge2/README.md` | bridge2 模块结构、官方对齐、sentinel 去向 |
| `modules/bridge2/baseline/README.md` | 拆分前 6.18 vendor 基线（历史） |

## 5. 外部输入（不包含）

官方 RouterOS 二进制/rootfs/`.mem`、FIT/initrd 成品、许可证/身份/密钥、构建产物
（`.o/.ko/.cmd/Module.symvers` 等）。官方 `bridge2.ko`/`mesh.ko`/`ovpn.ko` 仅作为
REA 证据引用，不以二进制形式入库。

## 6. 校验

- `SHA256SUMS`：本仓全部 tracked 内容文件；`sha256sum -c` 可验。
- `modules/SHA256SUMS.modules`：模块源码逐文件哈希。
- credscan：交付前扫描凭据模式；结果记录在 `MANIFEST.md` 与本波回执。
