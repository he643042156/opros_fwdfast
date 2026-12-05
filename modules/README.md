# modules/ — fwdfast_kmod 源码快照

## 1. 快照来源与时间

- 来源：实验服务器 `/home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod`
- 快照时间：**2026-12-04 S-10 战役终态（Boot #42）**；**2026-12-05 Boot #49 追加 `bridge2/`（WP12S11R7 bridge2 模块化）**；**2026-12-06 Boot #50 追加 `mesh/`、`ovpn/`（wp12s11r10 集成构建）**（服务器时间）
- 方式：按既有 mirror recipe 同步（排除 `*.o`、`*.ko`、`*.a`、`*.mod`、`*.mod.c`、
  `*.cmd`、`.*.cmd`、`*.d`、`.tmp_versions`、`modules.order`、`Module.symvers`、
  `*.tar.gz`、`*.log`、`__pycache__`、`*.pyc`）。
- 快照后复核：无符号链接、无构建产物泄漏；逐树 `sha256` 清单见 `SHA256SUMS.modules`。

## 2. 最终模块清单

| 目录 | 角色 | 文件数 |
|---|---|---:|
| `en7581_fp_work_lag/` | **最终 EN7581 后端**（模式门 + C19 teardown 修复；含 `patches/`） | 28 |
| `switch_work_c6/` | **冻结 switch 框架 + C6 FDB 删除修复** | 9 |
| `packet_hook/` | 内核静态键 hook / 快速路径 ABI（含 `patches/`） | 23 |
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
| `bridge2/` | **bridge2 独立模块树**（6.18 桥源码 + RouterOS vendor 增量；`bridge2.ko` `1937f186…`/3,241,824 B） | 43 |
| `mesh/` | **RouterOS mesh 恢复模块**（packet_hook raw-RX 客户端；`mesh.ko` `f12cb6d7…`/320,992 B，depends packet_hook） | 10 |
| `ovpn/` | **RouterOS ovpn 恢复模块**（/dev/ovpn + 每会话 ovpn-out netdev；`ovpn.ko` `e59b61cf…`/511,408 B） | 10 |
| `include/` | 公共 ABI 头（`fwdfast.h`） | 1 |
| `kernel/` | 内核 ABI 头/补丁辅助（`ros_fastpath.h`、DTS 助手） | 8 |
| 根（`Makefile.lab`、`build_*.sh`、`verify.sh`、说明） | 构建/验证脚本 | 7 |

合计 **233** 个文件（以 `modules/SHA256SUMS.modules` 行数为准），约 3.9 MB（不含构建产物）。

> **警告：绝不从旧基线 `en7581_fp/` 重建。** 该目录是历史基线，已被 `en7581_fp_work_lag/`
> 取代；本仓库 **有意不包含** `en7581_fp/` 以及 `en7581_fp_work_c*`、`en7581_fp_merge` 等
> 中间工作树，避免误构建。最终后端只有一个：`en7581_fp_work_lag/`。

## 3. 最终源码快照状态（与 Boot #42 对齐）

### 3.1 EN7581 后端（C19 teardown 修复）

Boot #42 前的 `wp12c19u` 波次修复了 Boot #41 暴露的 C19 teardown 缺陷：release 的
`dev_close()` 使 `switch_port_stop()` 清空 `port->stp_state`，而 `lag_port_reprogram()`
把 `stp_state & 3 = 0` 直接写进 SSP（DISABLED），导致最后离开成员端口不转发。
修复（`patches/wp12c19u_bond_del_reprogram.patch`，sha256
`ccbd0cf38671f0be2289046d338fc8cafab787083e968e286c51b65162f11c52`）：
① `lag_port_reprogram()` 按冻结核心 `switch_port_sync_stp()` 同一规则翻译 SSP
（`0→3`；仍处于 bond 且非 active 且有 isolation 组时 `→1`）；
② `bond_add(active=0)` 对**每个**离开成员无条件 `lag_port_reprogram(port)`
（含最后成员/组已空），幂等。

| 项 | 值 |
|---|---|
| 修复后源码 `en7581_gsw.c` sha256 | `907427d75272376ac4a85704616392b0c41952ed51b94a4d774819e9be896bed`（141,732 B） |
| 快照内 `en7581_gsw.c` 实测 sha256 | 同上（一致） |
| 修复后 `en7581_fp.ko` sha256 | `5b900d15a6c4d38b86903bd75bb66cc7370cf257115282e17c1b758dcb813ce0` |
| `.ko` 大小 | 1,355,264 B |
| QEMU（#141 合并门） | **PASS**（C19 42/0、C3 12/0、C1 47/0、C2 11/0、C4 11/0、C5 9/0、P4 23/0、Q1 34/0；teardown mode-1/mode-0 PASS；0 FAIL） |
| 真板 Boot #42 | mode-0 + mode-1×2 PASS：SSP3/4 `0xffff`（FID1=3）、PCR matrix `0x40`、flags `0x1003`、~32 s 掉线后 ~43 s 自愈 |

### 3.2 packet_hook（DHCP RX tap 修复）

`patches/wp12s10_packet_hook_rx_tap.patch`（sha256
`65e2a256c8c351e3f620ef7ee58d0d1b370cad3b3b414045f755ef8c0080927e`，182 行）
按 5.6.3 官方二进制 REA 恢复 DHCP 收包路径：包类型注册 `ETH_P_IP`（非 `ETH_P_ALL`）、
NETLINK 27 group 3 的厂商 RX UDP tap、`packet_hook_send_raw` 的 L2 起点与原生 id
字节序。

| 项 | 值 |
|---|---|
| 修复后源码 `main.c` sha256 | `23aa51b2e518ededa0cc0dd908038ac5f20e142da554d961fe80155f9e6c3547`（22,965 B） |
| 修复后 `packet_hook.ko` sha256 | `b6f4d15f812e7e6af33368b5f411f5c8224d2a6543be13d41243859763035a76` |
| `.ko` 大小 | 1,308,744 B（initrd 内两处路径同哈希） |
| QEMU | DHCP client `status=bound`、lease `bound`、四步 DISCOVER→OFFER→REQUEST→ACK pcap |
| 真板 Boot #42 | server（lan2）+ client（lan3，物理短接）：client `bound 192.168.99.150/24`、lease `bound`、`/log` assigned/got IP → **PASS** |

### 3.3 快照说明

该快照即为 Boot #42 上板所用模块源码（`en7581_fp=5b900d15…`、`packet_hook=b6f4d15f…`、
`switch=678f0e0d…`、`bonding=f684d450…`）。后续模块修订将另行提交，本快照不自动包含。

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
| `en7581_fp_work_lag/en7581_fp.ko` | `9b87d899dc4f8bf8e383cb7db14ea0dd5f8aa4edf1cc3c73599b973f1eaa6450` | 1,359,848 B |
| `en7581_fp_work_lag/en7581_gsw.c` | `0b19e2cffa6aad4441da1bc0deb06d062ffd33ff8ac73ff2e2680e6a66ed1705` | 源码（B-02 PVC ACC_FRM；补丁 `patches/wp12s11r4_b02_pvc_acc_frm.patch` `71673605…`） |
| `packet_hook/packet_hook.ko` | `b6f4d15f812e7e6af33368b5f411f5c8224d2a6543be13d41243859763035a76` | 1,308,744 B |
| patched `bonding.ko`（见 kernel/PATCHES.md） | `f684d450bb3f2853adb200fbb96e25c0836951f2f418972beafa527fbd372dac` | 1,280,216 B |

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
- 模块源码内的 `patches/` 保存该模块的独立可回退修复补丁（源码树已含修复后内容）。

## 6. 清单

`SHA256SUMS.modules` 覆盖本目录全部 168 个文件；仓库根 `SHA256SUMS` 覆盖全仓库。

### 3.4 bridge2（Boot #49 模块化）

- 背景：官方 RouterOS 5.6.3 以独立 `bridge2.ko`（`e492c37e…`/352,216 B）提供桥，而 6.18 基线把标准桥内建。Boot #49 以 `CONFIG_BRIDGE=n` 退出内建，从内核树抽取 6.18 桥源码+ RouterOS vendor 增量（`fast_path.c`、`br_dhcp_snooping.c`、`ctl.h`）构成 `modules/bridge2/`（41 源文件 + Makefile）。
- 导出面：21/21 对齐官方（1 普通 + 20 GPL；`br_forward` 为普通 `EXPORT_SYMBOL`，另含 3 个 MikroTik 私有 helper 的 S-1 实现）。官方链接期导入 packet_hook 13 符号与 switch.ko 2 符号，故装载位置在 switch 之后。
- 构建：`make -C <kernel> M=<repo>/modules/bridge2 ARCH=arm64 CROSS_COMPILE=aarch64-openwrt-linux-musl- modules`；产物 `bridge2.ko` `1937f1866a72da31bea012890a0eedaaafa2270d958717803a369b11ec5b6027`/3,241,824 B（未 strip；含 DEBUG_INFO）。
- 差异补丁：`bridge2-vs-intree.patch`（对内核树 `net/bridge/` 同名文件的 8 文件 delta，含 include 顺序修正、导出面调整）；配置补丁见 `kernel/patches/0004-kconfig-bridge2-module-deps.patch`。
- 真机：Boot #49 G1 83/83 证明两处模块哈希一致、装载顺序正确、dmesg 0 重复导出/未知符号；`fp_bridge_active`=1。
