# modules/bridge2 — RouterOS bridge2 独立模块

本目录是 RouterOS 5.6.3 `bridge2.ko` 的 6.18.60 独立模块实现。标准桥在内核配置中
`CONFIG_BRIDGE=n` 退出内建，bridge2 以 `bridge2.ko` 在官方派生位置（switch 之后）装载。

## 1. 身份与官方对齐

| 项 | 值 |
|---|---|
| 官方 `bridge2.ko`（5.6.3） | sha256 `e492c37ed6e34279f7dc1750fb9a3f84a60d32b770044957425b629106e89ab7` / 352,216 B |
| 本模块产物（6.18.60） | sha256 `1937f1866a72da31bea012890a0eedaaafa2270d958717803a369b11ec5b6027` / 3,241,824 B |
| 导出面 | **21/21 同名同 flavor**（1 普通 `br_forward` + 20 GPL；含 3 个 MikroTik 私有 helper） |
| `__ksymtab`/`__ksymtab_gpl`/`__ksymtab_strings` | 12 / 240 / 466 B（与官方一致） |
| modinfo name/alias/license/depends | `bridge2` / `rtnl-link-bridge` / `GPL` / 空 |
| 装载顺序 | `packet_hook → phy_helper → switch → bridge2 → …`（官方链接期依赖 switch 与 packet_hook） |
| 构建 | `make -C $KDIR M=$PWD modules`；`obj-m := bridge2.o`；41 源文件 + Makefile |

官方二进制证据来自 REA（`docs/campaign/bridge2_fidelity/wp12s11r7_evidence/rea/`）；
本模块在 Boot #49 已板级 PROVEN（G1 83/83、G2 36/36、B-02/PVC/哨兵 PASS）。

## 2. 源码来源

- 由 6.18 `net/bridge/` 源码（含 RouterOS vendor 增量 `fast_path.c`、
  `br_dhcp_snooping.c`、`ctl.h` ABI）抽取 40 个 `.c/.h`，新增 `bridge_trace.c`
  （模块内实例化 bridge tracepoints，S-1 偏差），共 41 源文件 + `Makefile`。
- `br_netfilter_hooks.c`/`br_netfilter_ipv6.c` 不纳入：官方为独立
  `bridge2_netfilter.ko`（尚未移植）。
- `bridge2-vs-intree.patch`：本模块相对 6.18 内建 `net/bridge/` 的差异集合
  （导出面对齐 3 个 helper、`br_forward` 改普通导出、移除官方没有的 8 个导出等）。
- Makefile 用 `-DCONFIG_BRIDGE=1 -DCONFIG_BRIDGE_IGMP_SNOOPING=1
  -DCONFIG_BRIDGE_VLAN_FILTERING=1`，避免 `include/linux/if_bridge.h` 在
  `CONFIG_BRIDGE=n` 时退化为静态桩；不定义 `CONFIG_BRIDGE_NETFILTER`。

## 3. sentinel 补丁

`patches/0003-ros-bridge2-switch-group-16bit-sentinel.patch`（`0defc0b7…`）是
Boot #47 的 16 位 `switch_group` 对齐补丁（`BR_NOSWITCH=0xffff`、
`u16 switch_group`）。bridge2 模块化后，语义已折叠进本目录源码（`ctl.h`、
`br_private.h`），内核树不再应用该补丁；文件保留作 provenance。

## 4. baseline/

`baseline/` 是拆分前 `kernel/bridge2-source/` 的 27 文件基线（GPL bridge2 源码移植
到 6.18 的早期树，含 `bridge2.h`/`bridge_fastpath.c`/`strings_dump.txt`）。它**不是**
当前构建源：当前规范树是本目录（43 文件）。baseline 仅作审计/对照，不随
`build_all.sh` 构建。详见 `baseline/README.md`。

## 5. 构建与装载

```bash
# packet_hook + phy_helper + switch 先构建（Module.symvers 可见）
make -C $KDIR M=$PWD modules
# 产物 bridge2.ko；装载顺序在 switch 之后
```

`CONFIG_BRIDGE=n` 与 Kconfig 可见化补丁（`opros_dev/kernel/patches/0004-…`，
`LLC`/`STP`/`NETFILTER_FAMILY_BRIDGE`）成对使用。桥 iptables 过滤需官方独立的
`bridge2_netfilter.ko`，本模块未包含（S-1-05）。

## 6. 证据

- 设计/模块化验收：`docs/campaign/bridge2_fidelity/wp12s11r7_bridge2_moduleization.md`
- 语义/帧类型/VTU/B-02/FPBA：同目录 r3/r4/r5 文档与 `wp12s11r7_evidence/`
- 官方导出表/parity：`wp12s11r7_evidence/rea/`
- QEMU/Boot #49：`wp12s11r7_evidence/qemu/`；板级证据见 `opros_build/docs/board/`
