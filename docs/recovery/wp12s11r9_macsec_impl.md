# wp12s11r9 · MACsec 配置启用实施与验收记录

- 文档 ID：`WP12S11R9-MACSEC-IMPL-20261205`
- 波次：wp12s11r9（2026-12-05 → 2026-12-06，服务器 ax3lab 本地时间 CST）
- 角色：实现/构建/QEMU 验收子代理；本报告即验收记录（S-3 口径）
- 边界：**纯服务器侧；零上板；零 flock；零 git commit/push**；未构建 mesh/ovpn（并行波次所有）；本波独占 kernel tree
- 路径别名：
  - `$S = /home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod/realdevice_merge/staging/wp12`
  - `$D = $S/mom_impl/macsec`（本波交付目录）
  - `$K = /home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev`（#146 → #147）
  - `$T = /home/free/xg-040g-md/src/ponwrt/staging_dir/toolchain-aarch64_cortex-a53_gcc-14.4.0_musl`
- 前置依据：`$S/mom_impl/wp12s11r8_mom_research.md`（sha256 `6279e46b…`，下称“r8 调研”）§2.2/§4/§7.1

---

## 0. 结论速览

| 项 | 结果 |
|---|---|
| 配置变更 | **仅 1 行**：`# CONFIG_MACSEC is not set` → `CONFIG_MACSEC=m`；`olddefconfig` rc=0，diff 仅此 1 行；四项 select 依赖（CRYPTO/AES/GCM/GRO_CELLS）原已 `=y` |
| 交付 defconfig | 同步更新官方交付 defconfig `opros_fwdfast/kernel/config/xg-040g-md-realdev.config`：`7c505030…` → **`3751ad06…`**（= bridge2 波 `xg-040g-md-realdev-bridge2-module.config` + MACSEC 1 行；旧件已备份，diff 已留档） |
| **内核 #147** | `Image.gz = 1d9d8c86f71ce388c4511e8d8bf58f4e6eda9c73440a627c724d943cc1dc25a5` / 17,089,243 B；banner `#147 SMP Sat Dec  5 23:41:18 CST 2026`；`.version=147`；`System.map = 1e99dc1c…`。构建 rc=0 |
| **Module.symvers** | **合法变化并已登记新基线**：`00124fcf…`（565,007 B / 9,798 条）→ `b2d2f7c8…`（565,219 B / 9,801 条）；delta = **+3 / -0 / 0 改动**，新增的 3 条全部是 macsec 模块自身的 `EXPORT_SYMBOL_GPL`（`macsec_get_real_dev`、`macsec_netdev_is_offloaded`、`macsec_pn_wrapped`）。vmlinux/既有模块 ABI 零变化；#146 期构建的 gate/keep initrd 模块（packet_hook/bridge2/xt_misc/phy_helper/switch/wp12merge_gate）在 #147 全部装载成功、0 错误（QEMU 直接证明） |
| **macsec.ko** | **`a985c919bcc5280a61f370a0913d2b72d4b836423618387d77fd13e7fc5943dd`** / 454,456 B；modinfo：`name=macsec`、`license=GPL v2`、`alias=net-pf-16-proto-16-family-macsec`、`alias=rtnl-link-macsec`、`depends=`、`vermagic=6.18.60 SMP mod_unload aarch64`；无重复导出冲突 |
| genl family | 运行时 **`macsec` FOUND id=26 version=1**（= `MACSEC_GENL_VERSION`），由本波静态 helper `macsec_probe family` 解析证实 |
| QEMU 官方路径（S-5 核心） | `/interface macsec add` → **dot1x 自主 insmod `macsec.ko`**（装载前 `/proc/modules` 无 macsec；add 后出现，dmesg `MACsec IEEE 802.1AE`）；两个软 MACsec 接口走 hub 对，MKA 完成，**双向 `status="open-encrypted"`**；原始 L2 帧往返：线上 0x88E5 密文（无明文 magic），对端解密交付 0x88B5 明文；**每-SAM 计数 +20/方向**（helper dump 与 RouterOS `print stats` 双口径一致） |
| QEMU 内核纯 genl 路径 | `macsec_probe prove eth0 eth1`：自建 `msx0/msx1`、自装 TXSA/RXSC/RXSA（全部 err=0），双向 20 帧，0x88E5/0x88B5 对照成立，计数 `tx_enc`/`rx_ok` 增长 |
| **merge gate #147 回归** | **gate 12/12、cli1 23/23、cli0 22/22、hub 66/66，合计 123 检查、0 FAIL**（bridge2-as-module + 全模块集，#146 期 initrd/模块原样在 #147 上运行） |
| monitor 语法（r8 待证 #3） | **已闭环**：`/interface macsec monitor [find name=<n>] once` 可用（输出 `key-server`、`cipher-suite: aes-gcm-128`）；`monitor <name> once` 语法错；`/interface macsec print stats` 提供完整每-SAM 计数视图 |
| Boot #50 备料 | 内核 #147 + `macsec.ko` + initrd 成员方案 + FIT 规格说明 + 板级门禁文本，全部落盘 `$D/fit/` 与 `$D/build/`（未上传 TFTP、未上板） |
| 一句话 | macsec 仅需开配置：官方 dot1x 的 MKA 用户态 + 标准 MACsec genl 在 6.18 主线模块上端到端工作；QEMU 已用官方 CLI 证明 MKA 与真实加密数据流，#147 全量回归零失败 |

---

## 1. 输入、基线与方法

### 1.1 输入基线（#146）

| 对象 | 值 |
|---|---|
| `.config` | `25e57caaf42b189a7eaac81e9c45098f4776e482ff2111cb663386707eab0964` / 134,137 B（= bridge2 波 `xg-040g-md-realdev-bridge2-module.config`，逐字节一致） |
| `.version` | `146` |
| `Module.symvers` | `00124fcfb2ab4d3896b38c84c1b10723ad74e3ba3fd2828a9a6f2a677a4b6c2a` / 565,007 B |
| `Image.gz` | `b73a1054b89991d22531066a2ed8c62d068a704830e765525d7b52f78ea2c8b3` / 17,088,750 B |
| `System.map` | `605cb5c1a9dc63a19cd529a57ca7bc52103a3ff53050ddc0338a5e0b2c76c48b` / 2,969,272 B |
| 工具链 | OpenWrt GCC 14.4.0（`aarch64-openwrt-linux-musl-gcc`，toolchain-0336f60730） |

`#146` 未被覆盖：`$S/bridge2_ko/build/Image.gz-k146` 哈希仍为 `b73a1054…`，Boot #49 FIT（`b4729890…`）亦保留。

### 1.2 r8 调研的决策复核

- r8 §2.2：官方 `macsec.ko`（`ed2f9d51…`）是 mainline `macsec.c` 的 5.6.3 回移版，UAPI 为标准 MACsec genetlink；`if_macsec.h` 5.6.3→6.18 为**追加式**（XPN 属性），`MACSEC_CMD_*` 枚举不变；`/nova/bin/dot1x` 为实际 genl 客户端。
- r8 §4：实施 = `CONFIG_MACSEC=m`，安装路径 `/lib/modules/6.18.60/kernel/drivers/net/macsec.ko`；`qca_nss_macsec` 与 EN7581 无关。
- 本波未做新的二进制 RE（无新增未知行为）；对官方模块只做了既有语料哈希复核与 `strings` 交叉核对（标注于 §4.4）。

---

## 2. 配置变更（`CONFIG_MACSEC=m`）

### 2.1 内核树 `.config`

```diff
--- dotconfig.k146
+++ dotconfig.k147
@@
-# CONFIG_MACSEC is not set
+CONFIG_MACSEC=m
```

- 工具链内执行：`make ARCH=arm64 CROSS_COMPILE=aarch64-openwrt-linux-musl- olddefconfig`，rc=0（`$D/build/olddefconfig_k147.log`，sha256 `4c62b087…`）。
- 变更后 `.config = 3751ad06a53c52f20f7953f4f01ff6eab583a14e091d52a9a4b6ff4e4e5a76d1` / **134,126 B**（较 #146 的 134,137 B 恰好 -11 B，即该 1 行替换的字符差）；diff 仅上述 1 行（`$D/prestate/dotconfig_k146_to_k147.diff`）。
- Kconfig（`drivers/net/Kconfig:325`）`select CRYPTO/CRYPTO_AES/CRYPTO_GCM/GRO_CELLS` 四项均已 `=y`，无级联配置变化。

### 2.2 交付 defconfig

官方交付 defconfig 位于 `…/git/opros_fwdfast/kernel/config/xg-040g-md-realdev.config`（repo_split 设计 §2.2 指定的 `opros_dev/kernel/config/` 权威件）。核查发现它仍是 **bridge2 之前**的状态（`CONFIG_BRIDGE=y`、MACSEC unset，`7c505030…`），而 bridge2 波另存了与 #146 树逐字节一致的 `xg-040g-md-realdev-bridge2-module.config`（`25e57caa…`）。

本波按用户指令“delivered defconfig too”将其更新为 **#147 精确态**：

- 旧件备份：`$D/prestate/delivered_defconfig.k146_prebridge2`（`7c505030…`）；
- 新件：`3751ad06…`，与 `$K/.config` 逐字节一致（`diff -q` 通过）；
- 组成 = bridge2 波 34 行变更（已由 `xg-040g-md-realdev-bridge2-module.config` 交付）+ 本波 1 行 `CONFIG_MACSEC=m`；完整 diff 见 `$D/prestate/delivered_defconfig_k146_to_k147.diff`；
- git 工作树状态：`M kernel/config/xg-040g-md-realdev.config`（**未 commit/push**，R-09；可用 `git checkout --` 回退）。
- **外部干扰记录（2026-12-06 00:10:24）**：并行 Boot #49 波次提交 `a3d89d0` 时，该工作树文件被复位为 `7c505030…`（HEAD 内该文件仍为 bridge2 前状态），本波随后重新落盘 `3751ad06…`（`git status` 复现 `M`）。为防共享仓库后续操作再次覆盖，另存独立交付件 **`$D/fit/xg-040g-md-realdev-k147.config`**（同哈希 `3751ad06…`）。集成/入库请以该独立件或 `$D/prestate/dotconfig.k147` 为准；若届时工作树再次被复位，直接以 `3751ad06…` 覆盖即可。

---

## 3. 内核 #147 构建

### 3.1 构建配方与结果

```bash
export PATH=$T/bin:$PATH STAGING_DIR=$T
cd $K
# 最终一次：先令 .version=146，touch init/version-timestamp.c 触发 UTS 重生成，
# 单次 make 内 build-version 自增到 147
make ARCH=arm64 CROSS_COMPILE=aarch64-openwrt-linux-musl- -j12 Image.gz modules
# BUILD_RC=0
```

> **构建版本号机制（S-10 记录）**：本树 `scripts/build-version` 在每次进入 `init/Makefile` 时把 `.version` 自增 1 并写入 UTS_VERSION。首次配置变更构建自动得到 **#148**（已废弃，未交付）；本波将其回卷并在**单次** make 中强制 `init/version-timestamp.c` 重编，最终交付 **#147**。过程日志：`build_k147.log`（首次 #148）、`build_k147_rewind*.log`（空转尝试）、`build_k147_final.log`（最终 #147，sha256 `2c7ea4a4…`）。

### 3.2 #147 身份

| 对象 | sha256 | 大小 |
|---|---|---|
| `Image.gz` | **`1d9d8c86f71ce388c4511e8d8bf58f4e6eda9c73440a627c724d943cc1dc25a5`** | 17,089,243 B |
| `System.map` | `1e99dc1cca91ec4af6937c58974658c887a4116867d94e4394c6cec2de279d56` | 2,970,103 B |
| `.config` | `3751ad06a53c52f20f7953f4f01ff6eab583a14e091d52a9a4b6ff4e4e5a76d1` | 134,126 B |
| `.version` | `147` | 4 B |
| `include/generated/utsversion.h` | `#define UTS_VERSION "#147 SMP Sat Dec  5 23:41:18 CST 2026"` | — |

QEMU 实测 `uname -a`：`Linux ax3-lab 6.18.60 #147 SMP Sat Dec 5 23:41:18 CST 2026 aarch64 GNU/Linux`（`$D/qemu/run3/console.log` 首行 banner 同）。

### 3.3 Module.symvers“期望不变”核验（重点）

r8 结论“`CONFIG_MACSEC=m` 不新增内核导出”对 **vmlinux/既有模块 ABI** 成立；但顶层 `Module.symvers` 由 modpost 汇总**全部内建模块自身的导出**，因此文件级出现**恰好 3 条**新增：

```
# k146: 9,798 条 / 565,007 B / 00124fcf…
# k147: 9,801 条 / 565,219 B / b2d2f7c8…
only-in-k147:
  macsec_get_real_dev        | 0x00000000  drivers/net/macsec  EXPORT_SYMBOL_GPL
  macsec_netdev_is_offloaded | 0x00000000  drivers/net/macsec  EXPORT_SYMBOL_GPL
  macsec_pn_wrapped          | 0x00000000  drivers/net/macsec  EXPORT_SYMBOL_GPL
only-in-k146: 0
changed-among-common: 0
```

- 证据：`$D/prestate/symvers_delta_k146_k147.txt`（逐符号解析、按 symbol 对比 module/export/namespace 字段全等）。
- `CONFIG_MODVERSIONS` 未开启（`.config:743`），故 symvers 的 CRC 字段恒为 `0x00000000`；比较口径为符号名 + 模块 + 导出 flavor + namespace。
- 结论：**无既有符号删除、无字段变化**；3 条新增均为新模块自身的 GPL 导出，属预期内的合法 delta，不是 ABI 漂移。
- **新基线已登记**：`$D/prestate/SYMVERS_BASELINE.k147.txt` + `$D/build/Module.symvers.k147`（`b2d2f7c8…`），供后续 mesh/ovpn/集成波使用；单模块 modpost 仍须遵守“先备份、后恢复”纪律。
- **兼容性直接证明**：#146 期构建的 gate/keep initrd 模块（`packet_hook`、`bridge2`、`xt_misc`、`phy_helper`、`switch`、`wp12merge_gate`）在 #147 上全部装载成功（§5.6），`Unknown symbol/invalid module/exported twice/disagrees = 0`。桥/VLAN 行为全门通过，说明既有模块导入的内核符号在 #147 均未漂移。

---

## 4. `macsec.ko` 构建与身份

### 4.1 身份

| 项 | 值 |
|---|---|
| 路径 | `$K/drivers/net/macsec.ko` → 交付 `$D/build/macsec.ko` |
| sha256 | **`a985c919bcc5280a61f370a0913d2b72d4b836423618387d77fd13e7fc5943dd`** |
| 大小 | 454,456 B |
| modinfo | `name=macsec`；`license=GPL v2`；`alias=net-pf-16-proto-16-family-macsec`；`alias=rtnl-link-macsec`；`depends=`（空）；`intree=Y`；`vermagic=6.18.60 SMP mod_unload aarch64` |
| 导出 | 3 条 GPL（见 §3.3）；无非 GPL 导出 |
| 安装路径 | `/lib/modules/6.18.60/kernel/drivers/net/macsec.ko`（官方 dot1x 的 libumsg insmod 路径） |

### 4.2 genl family（运行时）

`/ros/lib/macsec_probe family` 输出：`FAMILY macsec FOUND id=26 version=1`。这证明：
- 模块 init 的 `genl_register_family(&macsec_fam)` 成功；
- `name="macsec"`、`version=MACSEC_GENL_VERSION=1` 与 r8 §2.2 的官方 UAPI 判定一致。

### 4.3 命令集行为证明

官方 `/nova/bin/dot1x` 在本波 QEMU 中实际驱动了内核：两条 `/interface macsec add` 后，内核侧出现：
- `MACSEC_CMD_ADD_TXSA` 成功（每接口 `tx_sa=1 active=1 pn` 增长）；
- `MACSEC_CMD_ADD_RXSC` + `MACSEC_CMD_ADD_RXSA` 成功（`rx_sa=1`、`rx_ok` 增长、`rx_sci` 为对端 SCI）；
- `MACSEC_CMD_GET_TXSC`（本波 helper dump）成功，返回 SECY/TXSA/RXSC/RXSA 全量属性。

即 r8 §2.2 的“ADD/UPD/DEL_TXSA、ADD/DEL_RXSC、ADD/UPD/DEL_RXSA”命令族在 6.18 模块上按 5.6.3 官方语义工作（UPD/DEL 未单独触发，列 §7 待证）。

### 4.4 XPN 与诊断字符串（交叉核对）

- 6.18 源码含 XPN：`MACSEC_SA_ATTR_SSCI=8`/`SALT=9`、`MACSEC_CIPHER_ID_GCM_AES_XPN_128/256`、XPN 长度/互斥校验（r8 已引源码行）。
- 本波 `strings` 交叉核对：本模块含 `add_txsa/add_rxsa: bad key length / bad pn length` 等诊断；**不含**官方回移件中的自定义 `bad salt length` 字符串——6.18 通过 `NLA_POLICY_EXACT_LEN(MACSEC_SALT_LEN)` 在 netlink 策略层校验 salt 长度，属诊断呈现差异，UAPI/功能等价（非缺陷，登记为说明项）。
- 默认 profile 的实测 cipher 为 `aes-gcm-128`（非 XPN，见 §5.5），XPN 运行时路径未触发（§7）。

---

## 5. QEMU 验证（S-5）

### 5.1 环境

- QEMU 8.2.2：`-M virt -cpu cortex-a53 -m 2048 -smp 2`；DTB `virt-qemu-2g2c.dtb`（`7c1859f6…`）。
- 内核 #147（`1d9d8c86…`）；initrd **v4** `7113a84047ad2e001d8218121d3cc3667c598a324b8d1a91e99811a0ec46fc10` / 118,544,492 B。
- initrd v4 = 生产 initrd（Boot #49 家族，`c3d878e3…`）+ 4 个新成员（原 1,569 成员逐字节不变，已程序化核验）：
  - `lib/modules/6.18.60/kernel/drivers/net/macsec.ko`（官方 insmod 路径）
  - `ros/lib/modules/6.18.60/kernel/drivers/net/macsec.ko`（交付镜像）
  - `ros/macsec.ko`（可选预载路径）
  - `ros/lib/macsec_probe`（mode 0755，本波静态 helper `12caae0d…`）
- 网络：`mgmt` slirp（SSH 24894 / dbgsh 24895）+ **hp2/hp3 同为内部 hub（hubid=7）**；宿主对两个 hubport 各挂 `filter-dump` 独立抓包。
- 启动参数：生产 12 模块预载，`ros.insmod=/packet_hook.ko,/phy_helper.ko,/switch.ko,/bridge2.ko,/air_en8811h.ko,/en7581_fp.ko,/xt_misc.ko,/cls_fw.ko,/ebtables.ko,/ebtable_filter.ko,/ebtable_nat.ko,/portinfo.ko`。
- 脚本：`$D/tools/run_macsec_qemu.sh`（`3dc345b1…`）、`$D/tools/macsec_probe.c`（`58cbfc6d…`）。
- 证据权威目录：`$D/qemu/run3/`；monitor 语法补充：`$D/qemu/run4/`；run1/run2 为中间过程（`$D/qemu/history/`，不计入验收）。

### 5.2 生产装载顺序与 dot1x 驱动 insmod（必过项 a）

run3 冷启动：

1. 12 个生产模块按序装载（console：`compat: insmod …` × 12，顺序与 Boot #49 完全一致）；`Unknown symbol|invalid module|exported twice|disagrees = 0`；`/proc/modules` 中 **无 macsec**（`00_prestate.txt`）。
2. 官方 CLI 第一条：
   `/interface macsec add name=s11ma interface=ether1 cak=00112233445566778899aabbccddeeff ckn=0102030405060708090a0b0c0d0e0f10`
   → rc=0；随后 `/proc/modules` 出现 `macsec 53248 0 - Live`，dmesg `MACsec IEEE 802.1AE`（`02_after_add1.txt`）。
   **结论：模块由官方 dot1x 在需要时自主 insmod，非预载、非人工。**
3. 第二条 add（`s11mb` / `ether2`）后，两条接口状态 `negotiating` → **`open-encrypted`**（`03b_status_poll.txt`、`04_cli_print_detail.txt`）。

### 5.3 官方路径 MKA + 真实加密数据流（必过项 b 主方案）

**状态与 MKA**（`04_cli_print_detail.txt`）：

```
0  R name="s11ma" mtu=1468 interface=ether1 status="open-encrypted"  ckn=… profile=default
1  R name="s11mb" mtu=1468 interface=ether2 status="open-encrypted"  ckn=… profile=default
```

- 宿主 filter-dump（`$D/qemu/run3/hub2.pcap` / `hub3.pcap`，两个 hubport 各 283 帧）：**0x888E（EAPOL-MKA）81 帧**、**0x88E5（MACsec）142 帧**、明文 magic 命中 0——MKA 报文与加密数据帧均在物理线路上被独立捕获。

**原始 L2 数据流**（`06_rawpair_and_dump_after.txt`）：

```
PAIR devA=macsec5 lowerA=eth1 devB=macsec6 lowerB=eth0
XFER A2B sent=20 wire_frames=25 plain_frames=20
XFER B2A sent=20 wire_frames=20 plain_frames=20
CHECK A2B wire_0x88e5=25 magic_in_wire=0 plain_0x88b5=20 magic_in_plain=1
CHECK B2A wire_0x88e5=20 magic_in_wire=0 plain_0x88b5=20 magic_in_plain=1
```

- 线上（lower dev）只见到 EtherType `0x88E5`，载荷中 **看不到** `MACSEC-PROBE-PLAINTEXT` magic（已加密）；
- 对端 MACsec netdev 上收到 `0x88B5` 内层帧且 magic 完整（已解密）；
- 即：**用户态 dot1x 安装的 SA → 内核 SecY 加密 → hub 物理线 → 对端 SecY 解密 → 对端交付**，闭环成立。

**每-SAM 计数（helper dump，u32 语义）**：

| 设备 | 交换前 tx_enc / pn / rx_ok | 交换后 tx_enc / pn / rx_ok | delta |
|---|---|---|---|
| macsec5 | 14 / 17 / 9 | 38 / 41 / 33 | **+24 / +24 / +24** |
| macsec6 | 16 / 15 / 7 | 40 / 39 / 31 | **+24 / +24 / +24** |

（20 帧探针 + 4 帧 RouterOS 自身 IPv6/ND 有机流量；`rx_invalid=0`。）

**RouterOS 原生统计视图**（run4，`monitor_stats_traffic.txt`）：`/interface macsec print stats` 在 20+20 帧前后：

```
tx-sc-encrypted-packet:  18 → 38   17 → 37      (+20 / 方向)
rx-sc-ok:                10 → 30   11 → 31      (+20 / 方向)
tx-sa-encrypted:         18 → 38   17 → 37
```

**pcap 证据**（pcap 头为标准 24 B，magic `a1b2c3d4`，linktype 1）：

| 文件 | 帧数 | EtherType | 明文 magic |
|---|---:|---|---|
| `run3/macsec5_wire.pcap`（A→B 线上） | 25 | 0x88E5 ×25 | 0 |
| `run3/macsec5_wire_B2A.pcap`（B→A 线上） | 20 | 0x88E5 ×20 | 0 |
| `run3/macsec5_plain.pcap`（对端解密） | 20 | 0x88B5 ×20 | 20/20 |
| `run3/macsec5_plain_B2A.pcap`（对端解密） | 20 | 0x88B5 ×20 | 20/20 |

### 5.4 内核纯 genl 数据面（必过项 b 备选方案，也已执行）

`/ros/lib/macsec_probe prove eth0 eth1 20`（`07_kernel_prove.txt`）：

- `msx0`/`msx1` 建于 hub 对 `eth0`/`eth1`，显式 MAC `02:00:00:00:00:0a/0b`（避免与 dot1x 设备 SCI 冲突），`add_txsa/add_rxsc/add_rxsa` 六次调用**全部 err=0**；
- 双向 20 帧：线上 0x88E5 22/20 帧、magic 0；对端 0x88B5 20/20、magic 命中 20/20；
- 计数：`msx0` tx_enc 1→23、rx_ok 0→20；`msx1` tx_enc 1→26、rx_ok 0→20（多余帧为建链后内核自动 IPv6 ND）；
- pcap：`run3/prove_wire*.pcap` / `prove_plain*.pcap`。

该路径不依赖官方 MKA，单独证明 **6.18 内核 MACsec SecY + genl 配置面 + 加解密数据面**成立，可作为板级 dot1x 异常时的定位基线。

### 5.5 monitor 语法与统计视图（r8 待证 #3 关闭）

`run4/monitor_tests.txt`：

| 命令 | 结果 |
|---|---|
| `/interface macsec monitor [find name=s11ma] once` | **成功**，输出 `key-server: yes`、`cipher-suite: aes-gcm-128` |
| `/interface macsec monitor 0 once` | 成功（按序号） |
| `/interface macsec monitor [find] once` | 成功（两列：`key-server: yes no`，`cipher-suite: aes-gcm-128 aes-gcm-128`） |
| `/interface macsec monitor s11ma once` | `syntax error (line 1 column 27)`（先前的失败语法复现） |
| `/interface macsec print stats` | **成功**，输出完整每-SAM/SC 计数（见 §5.3） |

结论：板级门禁用 `monitor [find name=<n>] once`（状态/角色/密码套件）与 `print stats`（计数）即可；`monitor` 不含计数，计数看 `print stats`。

### 5.6 merge gate #147 回归（必过项 c）

使用 bridge2 波 #146 期 gate/keep initrd 与模块集，按 #147 内核重跑 `k1_merge_gate_k147.py`（`$D/tools/`，仅改内核 SHA 与版本断言；证据写本波目录）：

| 流程 | 结果 | 证据 |
|---|---|---|
| gate（C19/C1/C2/C3/C4/C5/P4/Q1 + M*） | **12/12 PASS，0 FAIL**；C19 42/0、C1 47/0、C2 11/0、C3 12/0、C4 11/0、C5 9/0、P4 23/0、Q1 34/0；M1 34/0 M3 12/0 M4 47/0 M5 11/0 M6 11/0 M7 9/0 | `gate_results/gate_k147.log`、`qemu/combined_gate.json` |
| cli1（active-backup） | **23/23 PASS，0 FAIL** | `gate_results/cli1_k147.log`、`combined_cli1.json` |
| cli0（balance-rr） | **22/22 PASS，0 FAIL** | `gate_results/cli0_k147.log`、`combined_cli0.json` |
| hub（DHCP/VLAN/IPv6/IT-BR-02 V1/V2×5/V5） | **66/66 PASS，0 FAIL** | `gate_results/hub_k147.log`、`combined_hub.json` |
| 合计 | **123 检查 / 0 FAIL** | 四个 JSON `verdict=PASS` |

hub 身份检查同步改为 `kernel_147`（`#147`），并核对 packet_hook `315586dc…`、bridge2 `1937f186…` 未变、装载顺序 bridge2 在 packet_hook 之后；桥/VLAN 行为门全通过。`/sys/kernel/fp_bridge_active` 本波未单独读取（bridge2 模块加载与全部桥门通过已证明其 packet_hook 符号解析成功）。

### 5.7 错误/崩溃扫描

- run3 console：`Unknown symbol|invalid module|exported twice|disagrees` = **0**；`Oops|BUG:|soft lockup|Call trace` 模式唯一命中为 cmdline 中的 `panic=0 panic_on_warn=0` 子串（假阳性），实际 **0 crash**。
- run4 同型扫描 0 crash（`run4/console.log`）。

---

## 6. Boot #50 备料

### 6.1 交付身份

| 对象 | sha256 | 大小 |
|---|---|---|
| 内核 #147 `Image.gz` | `1d9d8c86f71ce388c4511e8d8bf58f4e6eda9c73440a627c724d943cc1dc25a5` | 17,089,243 |
| `macsec.ko` | `a985c919bcc5280a61f370a0913d2b72d4b836423618387d77fd13e7fc5943dd` | 454,456 |
| QEMU initrd v4（macsec 安装示例） | `7113a84047ad2e001d8218121d3cc3667c598a324b8d1a91e99811a0ec46fc10` | 118,544,492 |
| 静态 helper `macsec_probe` | `12caae0dc19204d2d8932817ce701290a463c6d0a2575cb8f4db3785fad685c9` | 408,904 |
| `Module.symvers` 新基线 | `b2d2f7c81da1dc42e8ec57c07081a56504f136dcf1211a874a24f853e3b2754b` | 565,219 |
| 交付 defconfig | `3751ad06a53c52f20f7953f4f01ff6eab583a14e091d52a9a4b6ff4e4e5a76d1` | 134,126 |

- FIT/initrd 规格：`$D/fit/wp12s11r9_boot50_fit_spec.md`；
- 集成说明：mesh/ovpn 波次合并时，只需把 `macsec.ko` 放入最终 initrd 的官方路径；**不需要**改 `ros.insmod`（官方语义 = dot1x 在 add 时自主 insmod）。若为排障需要预载，initrd 已提供 `/ros/macsec.ko` 路径，可在测试 bootargs 临时加入。

### 6.2 板级门禁文本（Boot #50 用；源 r8 §7.1，已按 QEMU 实测校准）

**拓扑**：board `ether3`（underlay 192.168.70.1）↔ peer `eth4`（192.168.70.2）；MACsec 测试子网 192.168.71.0/24。
**peer 侧测试仪器（需记录）**：
1. `/var/run/wpa_supplicant-macsec-eth4.conf`：
   ```
   ctrl_interface=/var/run/wpa_supplicant-macsec-eth4
   eapol_version=3
   ap_scan=0
   network={
       key_mgmt=NONE
       mka_cak=00112233445566778899aabbccddeeff
       mka_ckn=0102030405060708090a0b0c0d0e0f10
       macsec_policy=1
       mka_priority=0
   }
   ```
   以 `wpa_supplicant-macsec -D macsec_qca -i eth4 -c …` 启动；peer 防火墙临时放行 eth4 入向 EAPOL（0x888E）与测试 ICMP。
**板级 CLI 序列**：
```
/interface macsec add name=b50ms interface=ether3 cak=00112233445566778899aabbccddeeff ckn=0102030405060708090a0b0c0d0e0f10
/interface macsec print detail where name=b50ms        # 期望 status 从 negotiating/negotiated 到 open-encrypted（QEMU 实测状态串）
/interface macsec monitor [find name=b50ms] once        # 期望 key-server/cipher-suite
/interface macsec print stats                           # 每-SAM 计数基线
/ip address add address=192.168.71.1/24 interface=b50ms
/ping 192.168.71.2 count=5
/interface macsec print stats                           # tx-sc-encrypted-packet / rx-sc-ok 应增长
```
**peer 侧**：macsec 接口配置 192.168.71.2/24；`ping 192.168.71.1 count=5`；`tcpdump -i eth4 -e` 应只见 EtherType `0x88e5` 密文帧、不见 192.168.71.x 明文 ICMP；`tcpdump -i <peer-macsec> -e` 应见解密 ICMP。
**判据（全满足才 PASS）**：
1. `status="open-encrypted"`（或官方等价成功态）且 `monitor … once` 正常返回（key-server/cipher-suite 有值）；
2. 双向 ping 5/5；
3. peer `tcpdump -i eth4`：0x88E5 帧存在、明文测试载荷不可见；peer macsec 接口可见解密报文；
4. 板卡 `print stats` 的 `tx-sc-encrypted-packet` 与 `rx-sc-ok` 双向增长，peer 侧计数亦增长；
5. 清理后接口/地址消失，underlay 192.168.70.1 恢复可达；`/export` 对基线 0/0；0 crash。

**说明**：EN7581 后端（`en7581_fp`）不提供 MACsec offload，板卡预期走**软件 SecY**；若 dot1x 日志出现 `offload changed, reloading offload ops`，需按 r8 待证 #1 记录并与 QEMU 行为对照。

---

## 7. 待证（Explicit Unknowns）

| # | 待证项 | 影响 | 验证方式 |
|---|---|---|---|
| 1 | peer `macsec_qca`（OpenWrt 4.4，`wpa_supplicant-macsec -D macsec_qca`）与板卡 dot1x 的 MKA-PSK 互通（`key_mgmt`/`mka_priority`/`macsec_policy` 组合） | 板级门能否成立 | Boot #50 peer 启动日志 + 板侧状态；必要时 hostapd-macsec 角色对调 |
| 2 | 板级真实数据流（ether3↔peer eth4）：MKA 完成、双向 ping、密文/明文对照、`print stats` 增长 | 最终验收 | Boot #50 按 §6.2 执行 |
| 3 | 官方 XG 生产路径是否使用 AL_ETH 硬件 MACsec offload；软件 SecY 与硬件 offload 的 parity | 行为 parity | Boot #50 dot1x 日志 + `monitor`/计数；QEMU 仅证明软件路径 |
| 4 | XPN 运行时路径（GCM-AES-XPN-128/256、SSCI/SALT）未在 QEMU 触发；默认 profile 实测为 `aes-gcm-128` | 若官方使用 XPN profile 则需复核 | 板级按 profile 实测；必要时用 helper 扩展 XPN 用例 |
| 5 | `MACSEC_CMD_UPD_*`/`DEL_*` 未被独立触发（dot1x 的 rekey/删除路径在 QEMU 短会话中未覆盖） | 密钥轮换/清理路径 | 板级长会话或强制 rekey 实测 |
| 6 | `macsec.ko` 诊断字符串与官方回移件存在呈现差异（6.18 用 netlink 策略校验 salt 长度，无 `bad salt length` 自定义 print） | 无功能影响（UAPI 等价） | 源码/`strings` 已核对；保留为说明项 |

**已闭环的 r8 待证**：
- r8 #3（monitor 语法/字段）→ §5.5 关闭（`[find name=…] once` + `print stats`）；
- r8 #4（QEMU 内两个 macsec 接口/两个 dot1x 实例同 CAK/CKN）→ §5.3 证明两实例均可 `open-encrypted` 并完成双向加密数据流；
- r8 #1 的 QEMU 部分（软件 SecY、无 offload）→ §5.3/§5.4 证明成立；硬件 offload 差异仍留板级（上表 #3）。

---

## 8. 证据清单与校验

- `$D/prestate/`：k146/k147 配置快照、`version.k146`、`k146_hashes.txt`、`Module.symvers.k146.baseline`、`SYMVERS_BASELINE.k147.txt`、`symvers_delta_k146_k147.txt`、交付 defconfig 旧件与完整 diff。
- `$D/build/`：构建日志（首次 #148 / 空转 / 最终 #147）、`olddefconfig_k147.log`、`Image.gz-k147`、`System.map-k147`、`Module.symvers.k147`、`macsec.ko`、`utsversion-k147.h`。
- `$D/tools/`：`macsec_probe.c` / `macsec_probe`（最终静态 helper）、`k1_merge_gate_k147.py`、`run_macsec_qemu.sh`。
- `$D/qemu/`：`initrd-macsec-k147-v4.cpio`（权威）、`run3/`（权威数据流证据）、`run4/`（monitor/print stats）、`gate_results/`（四流程日志与 JSON）、`history/`（中间过程，不计入验收）、`README.txt`。
- `$D/fit/`：`wp12s11r9_boot50_fit_spec.md`（Boot #50 FIT/initrd 规格）。
- 顶层 `SHA256SUMS`：对本目录全部验收文件生成并在服务器侧 `sha256sum -c` 自校验通过（生成记录见 §9）。

---

## 9. 验收声明

- 本波交付：`CONFIG_MACSEC=m` 配置启用、内核 **#147**、`macsec.ko`、QEMU 官方路径与内核路径真实数据流证据、#147 全量 merge gate 回归（123/123，0 FAIL）、Boot #50 输入与板级门禁文本。
- 所有结论可追溯到：r8 调研（sha `6279e46b…`）、6.18 源码/`if_macsec.h`、构建产物哈希、QEMU transcript/pcap、RouterOS 官方 CLI 输出。
- 未能证实事项全部列入 §7，未作为结论使用。
- 边界遵守：未上板、未持 flock、未 commit/push；未构建 mesh/ovpn；未改动他人波次交付目录（仅按用户指令更新官方交付 defconfig 并留备份/diff）。观察到一次外部 git 复位（§2.2），已记录并重放；独立交付件已固化。
- 自校验：`$D/SHA256SUMS` 由本波生成，`sha256sum -c` 全量通过。

---

## 附录 A：关键命令原文

```text
# 配置
bash scripts/config --file .config --module MACSEC
make ARCH=arm64 CROSS_COMPILE=aarch64-openwrt-linux-musl- olddefconfig

# 内核 #147
echo 146 > .version && touch init/version-timestamp.c
make ARCH=arm64 CROSS_COMPILE=aarch64-openwrt-linux-musl- -j12 Image.gz modules

# QEMU 官方路径（guest）
/interface macsec add name=s11ma interface=ether1 cak=00112233445566778899aabbccddeeff ckn=0102030405060708090a0b0c0d0e0f10
/interface macsec add name=s11mb interface=ether2 cak=00112233445566778899aabbccddeeff ckn=0102030405060708090a0b0c0d0e0f10
/interface macsec print detail
/interface macsec monitor [find name=s11ma] once
/interface macsec print stats
/ros/lib/macsec_probe dump
/ros/lib/macsec_probe rawpair macsec5 macsec6 20

# QEMU 内核路径（guest）
/ros/lib/macsec_probe prove eth0 eth1 20

# merge gate（宿主）
python3 $D/tools/k1_merge_gate_k147.py {gate|cli1|cli0|hub}
```

## 附录 B：QEMU 拓扑与端口

```
qemu-system-aarch64 -M virt -cpu cortex-a53 -m 2048 -smp 2
  -dtb virt-qemu-2g2c.dtb -kernel Image.gz(#147) -initrd initrd-macsec-k147-v4.cpio
  -append "... ros.insmod=<生产 12 模块>"
  -netdev user,id=mgmt,...hostfwd 24894(ssh)/24895(dbgsh)...
  -device virtio-net-device,netdev=mgmt,mac=52:54:00:12:34:56
  -netdev hubport,id=hp2,hubid=7  -device virtio-net-device,netdev=hp2,mac=52:54:00:12:35:02
  -netdev hubport,id=hp3,hubid=7  -device virtio-net-device,netdev=hp3,mac=52:54:00:12:35:03
  -object filter-dump,id=fd2,netdev=hp2,file=hub2.pcap
  -object filter-dump,id=fd3,netdev=hp3,file=hub3.pcap
```

guest 内实测映射：`ether1`→eth1（hp2，路由器将 MAC 克隆为 34:56），`ether2`→eth0（hp3），`ether3`→eth2（mgmt）；hub 对 = eth0↔eth1。
