# modules/ — RouterOS 通用内核模块

本目录是 `opros_fwdfast` 的通用模块集合（**不含** EN7581 平台后端与内核补丁；那些在
`opros_dev`）。模块源码来自单仓时代 `fwdfast_kmod` 快照与后续恢复/模块化波次，
逐文件哈希见 `SHA256SUMS.modules`。

## 1. 清单

| 目录 | 产物 | 文件数 | 角色 / 依赖 |
|---|---|---:|---|
| `packet_hook/` | `packet_hook.ko` | 24 | 内核静态键 hook / fast-path ABI（含 patches/）；无依赖 |
| `phy_helper/` | `phy_helper.ko` | 21 | PHY 抽象；Marvell 仅 ops stubs；依赖 packet_hook |
| `switch_work_c6/` | `switch.ko` | 9 | 冻结 switch 框架 + C6 FDB 删除修复；依赖 phy_helper/packet_hook |
| `bridge2/` | `bridge2.ko` | 43 + baseline 27 + patches 2 | 官方 5.6.3 bridge2 对齐的独立模块；依赖 packet_hook（官方位置在 switch 之后）；`patches/` 含 br_nf_core 条件链接回滚件 |
| `bridge2_netfilter/` | `bridge2_netfilter.ko` | 3 | 官方 5.6.3 br_netfilter 对齐（桥 iptables/arp/ip6 hooks、D-B 懒注册）；依赖 bridge2 |
| `cls_linear/` | `cls_linear.ko` | 2 | 分类器 linear |
| `cls_fw/` | `cls_fw.ko` | 2 | 分类器 fw |
| `imq/` | `imq.ko` | 2 | IMQ engine；依赖 cls_fw/cls_linear |
| `mpls_fp/` | `mpls_fp.ko` | 2 | MPLS fastpath |
| `pppoefp/` | `pppoefp.ko` | 2 | PPPoE fastpath |
| `xt_misc/` | `xt_misc.ko` | 2 | xtables 兼容目标 |
| `l2tp/` | `l2tp.ko` | 2 | L2TP |
| `vxlan2/` | `vxlan2.ko` | 6 | VXLAN |
| `unicl/` | `unicl.ko` | 8 | unicast 加速/兼容 |
| `traffic_gen/` | `traffic_gen.ko` | 3 | 流量生成 |
| `dot1x/` | `dot1x.ko` | 2 | 802.1X |
| `romon/` | `romon.ko` | 2 | RoMON |
| `mesh/` | `mesh.ko` | 10 | mesh 恢复模块；依赖 packet_hook |
| `ovpn/` | `ovpn.ko` | 13 | ovpn 恢复模块（/dev/ovpn + 每会话 netdev）；tools/ 含 UAPI selftest 与真实密文 QEMU harness；`patches/` 含 V1/TCP 两条修复回滚件 |
| `include/` | `fwdfast.h` | 1 | 公共 ABI 头 |
| `kernel/` | `ros_fastpath.h` | 2 | 内核 ABI 头参考（权威版在 opros_dev 主补丁） |
| 根 | — | 5 | `build_all.sh`、`verify.sh`、本 README、`INTEGRATION_TODO.md`、`SHA256SUMS.modules` |

## 2. 构建顺序

```
packet_hook -> phy_helper -> switch_work_c6 -> bridge2
  -> cls_linear -> cls_fw -> imq
  -> mpls_fp / pppoefp / xt_misc / l2tp / vxlan2 / unicl / traffic_gen / dot1x / romon
  -> mesh -> ovpn
```

官方派生**装载顺序**：`packet_hook → phy_helper → switch → bridge2 → air_en8811h →
en7581_fp → xt_misc → …`。bridge2 必须排在 packet_hook 之后；官方位置在 switch 之后
（链接期导入 switch 的 `switch_sched_mc_flood_update`/`per_cpu_xmit_switched`）。

## 3. 构建

```bash
export KDIR=<patched 6.18.60 kernel tree>
export TOOLCHAIN=<PONWRT>/staging_dir/toolchain-aarch64_cortex-a53_gcc-14.4.0_musl
./build_all.sh                 # 实际构建；产物在各模块目录
CHECK_ONLY=1 ./build_all.sh    # 只校验路径/打印 make 命令（多仓 layout 冒烟）
./verify.sh /tmp/verify.txt    # 构建 + modinfo + 哈希 + UND 检查
```

- `build_all.sh` 会为每个消费者设置 `KBUILD_EXTRA_SYMBOLS`（provider 的
  `Module.symvers`）；`switch_work_c6` 的产物名是 `switch.ko`。
- 单模块 modpost 会改写内核树 `Module.symvers`；构建前后按
  “备份 → 构建 → 恢复”纪律（#147 基线 `b2d2f7c8…`）。
- `en7581_fp`/`alder_eth` **不在本目录**；平台后端构建见
  `opros_dev/modules/build_backend.sh`。

## 4. 基线产物

### 4.1 #149 晋级（Boot #55 真机 PASS，2026-12-07）

| 产物 | sha256 | 大小 |
|---|---|---|
| `packet_hook.ko` | `10d7909bd17cda1fcb313991a52434121c80fc67341ef7b96e1f8aa86d184fd7` | 1,309,512 B |
| `bridge2.ko` | `adfb1157956619a243652c6b86defcb1350df6f64752d671ea48454200c177ba` | 3,282,392 B |
| `bridge2_netfilter.ko` | `630e08786e50e69a639143a5b7b01309332c21ef0e8c80d0144119a808d9417e` | 250,736 B |
| `switch.ko` | `eb1b254aabbe280f2038ec618b2f78c1faacd682a1da6af2d0fc0c9c3c63be2d` | 549,736 B |
| `mesh.ko` | `10eb30b5501b28f4aa3dcc56909b4f141bfbef83b45235f128f58ebc0f49d80c` | 321,248 B |
| `ovpn.ko` | `32b82f5f3e714bf08ec73218a8c00b0aa056609767b9d66f8c54abad24cecd9e` | 511,840 B |

> #147 历史基线：`packet_hook 315586dc…`、`bridge2 1937f186…`（Boot #49）、
> `switch 678f0e0d…`、`mesh f12cb6d7…`、`ovpn ea47284c…`（Boot #50–#52）。
> #149 重建件的差异与验收见 `docs/campaign/bridge2_fidelity/wp12s11r14_netfilter/`
> 与 `docs/recovery/wp12s11r14_ovpn_v1tcp_fix.md`。

## 5. 相关文档

- `../docs/campaign/bridge2_fidelity/`：bridge2 语义/模块化/官方 21 导出奇偶；
  `wp12s11r14_netfilter/`：br_nf_core 链接、bridge2_netfilter 恢复、#149 集成/QEMU、metrics S-1 裁定；
- `../docs/notes/`：switch 框架、PPP、分类器/IMQ；
- `../docs/recovery/`：mesh/ovpn 源码恢复 dossier、ovpn add REA、wp12s11r13/wp12s11r14 真实密文与 V1/TCP 修复报告；
- `bridge2/README.md`：bridge2 模块结构与 baseline/sentinel 说明；
- `INTEGRATION_TODO.md`：历史实现遗留清单。
