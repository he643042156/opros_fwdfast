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
| `bridge2/` | `bridge2.ko` | 官方 5.6.3 `bridge2.ko` 对齐的独立桥模块（导出面 21/21）；含 `baseline/` 历史基线与 `patches/` sentinel/br_nf_core 链接原件 | packet_hook（官方位置在 switch 之后） |
| `bridge2_netfilter/` | `bridge2_netfilter.ko` | 官方 5.6.3 br_netfilter 对齐（桥 iptables/arp/ipv6 hooks、D-B 懒注册） | bridge2 |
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

### 3.2 #149 晋级产品哈希（Boot #55 真机 PASS，2026-12-07）

| 产物 | sha256 | 大小 |
|---|---|---|
| `packet_hook.ko` | `10d7909bd17cda1fcb313991a52434121c80fc67341ef7b96e1f8aa86d184fd7` | 1,309,512 B |
| `bridge2.ko` | `adfb1157956619a243652c6b86defcb1350df6f64752d671ea48454200c177ba` | 3,282,392 B |
| `bridge2_netfilter.ko` | `630e08786e50e69a639143a5b7b01309332c21ef0e8c80d0144119a808d9417e` | 250,736 B |
| `switch.ko`（`switch_work_c6`） | `eb1b254aabbe280f2038ec618b2f78c1faacd682a1da6af2d0fc0c9c3c63be2d` | 549,736 B |
| `mesh.ko` | `10eb30b5501b28f4aa3dcc56909b4f141bfbef83b45235f128f58ebc0f49d80c` | 321,248 B |
| `ovpn.ko` | `32b82f5f3e714bf08ec73218a8c00b0aa056609767b9d66f8c54abad24cecd9e` | 511,840 B |
| `en7581_fp.ko`（dev） | `5718d9c4432f1ab9d2e3738d346962ea751f24326173ec2b5592de0d95a52091` | 1,360,416 B |
| `bonding.ko`（dev build-time） | `f063fdd3609403f8dfec722fce2abb61cd216f173ba89b0c858a5689cb27d950` | 1,282,456 B |
| `ppp_generic.ko`（dev K1） | `912134929a6c73fed4e577dca6b76e984c8896b30109a61d193c7ccc78195bf1` | 558,360 B |

> #147 历史基线：packet_hook `315586dc…`、bridge2 `1937f186…`、switch `678f0e0d…`、
> mesh `f12cb6d7…`、ovpn `ea47284c…`。`.config` #149 = `0e24335f…`；
> `Module.symvers` 维持 `b2d2f7c8…`（导出面零变化）。

## 4. 文档

| 路径 | 内容 |
|---|---|
| `docs/campaign/bridge2_fidelity/` | bridge2 模块化/语义/官方奇偶验收（含 wp12s11r7 证据与 wp12s11r14 br_nf_core/bridge2_netfilter 报告） |
| `docs/notes/`（27） | switch 框架 9、PPP 9、cls_fw 2、cls_linear 1、imq 1、pppoefp 1、根 4 |
| `docs/recovery/`（6） | mesh/ovpn 源码恢复、ovpn add 根因、wp12s11r13 真实密文与 wp12s11r14 V1/TCP 修复 dossier |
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
