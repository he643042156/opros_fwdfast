# opros_fwdfast — XG-040G-MD（Airoha EN7581）RouterOS 数据面移植复现仓库

> 一句话：本仓库把“从 PONWRT 原始树到当前 **6.18.60 realdev #141 + 最终模块集**”所需的
> 全部代码、补丁、构建/验证工具与工程记录收拢在一个独立仓库中，供第三方按序复现。

> **当前基线（Boot #49，2026-12-05）**：内核 `#146`（`b73a1054…`；`CONFIG_BRIDGE=n`）+ 独立 `bridge2.ko` （`1937f186…`/3,241,824 B，switch 之后装载）+ `en7581_fp` `9b87d899…`。以下历史章节保留其当时基线的描述；最新状态以 `docs/RESEARCH-STATE.md` 为准。

## 0. 命名与仓库关系（R-10 可追溯）

- **仓库名**：`opros_fwdfast`（全小写、单下划线）。
  依据：用户 **2026-12-04** 指令，覆盖早先的临时命名；GitLab 目标项目路径
  `<namespace>/opros_fwdfast.git`，namespace 与既有 `routeros-fwdfast` 相同。
- **与 `routeros-fwdfast` 的关系**：完全独立。历史仓库
  `/home/free/xg-040g-md/fwdfast_rea/git/routeros-fwdfast`（branch
  `fwdfast-restore-20261126`，HEAD `f501041`）保持不动；本仓库不是它的 fork，也不依赖它。
- **性质**：从 PONWRT 基线到当前状态的“可复现快照 + 工程记录”，不是上游项目。
- **GitHub 镜像（R-10 追溯）**：用户 **2026-12-04** 指令新增第二远端
  `github`（`git@github.com:he643042156/opros_fwdfast.git`）作为 GitHub 侧镜像/备份；
  首次同步 `main` = `55ec420b18ee74f9462618aa8cd527d33e598304`（与 GitLab `origin`
  `refs/heads/main` 同一提交）；本说明提交随后一并推送至两端。`origin`（GitLab）仍为
  主远端、远端配置未改。

## 1. 复现声明（先读）

我们的补丁位于 **PONWRT 构建产物之上**：

```
PONWRT base commit f6977f2
   └─ 应用 ponwrt/patches/0001-*        （PONWRT 树内改动：config、990–998 patches、ros-pon）
      └─ PONWRT 构建 → build_dir 内核树（linux-6.18.60，已含 PONWRT patch series）
         └─ 应用 kernel/patches/0001-*  （内核树 delta：bridge2 集成、ffsw/fwdfast 移除、DTS、驱动对齐）
            └─ 应用 kernel/config/xg-040g-md-realdev.config → 构建 realdev 内核
               └─ 构建 modules/（out-of-tree）+ build-time bonding 对齐 → initrd/FIT → QEMU/真机
```

PONWRT 自己的 patch series 是 PONWRT 的事；复现时必须先 checkout 该 commit 并完成
PONWRT 构建/内核解包，再应用本仓库的内核补丁。

## 2. 目录结构

| 目录 | 内容 |
|---|---|
| `base/` | PONWRT 基线 commit、remote、build_dir 内核产生方式 |
| `kernel/` | 内核树补丁（116 文件 delta）、realdefconfig、板级 DTS、build-time bonding 补丁 |
| `modules/` | fwdfast_kmod 源码快照（最终后端 `en7581_fp_work_lag`、`switch_work_c6`、全部协议模块、ABI 头、构建脚本） |
| `ponwrt/` | 对 PONWRT 树本身的真实 diff（14 个文件）与证据 |
| `build/` | FIT/initrd 组装、memtool、portinfo、`.mem` 结构/挂载记录 |
| `harness/` | QEMU 启动/门禁脚本、`wp12merge_gate` 源码、DTB fixture |
| `docs/` | 工程记录（规则、能力矩阵、实现笔记、S-1 豁免、板级报告、交接） |
| `README.md` | 本 runbook |
| `MANIFEST.md` | 交付清单：分节文件数/字节数、校验和、credscan 结果 |
| `SHA256SUMS` | 全仓库文件哈希（`sha256sum -c` 可验） |

## 3. 复现 runbook（按序执行）

### 3.1 前置

- Linux x86_64 构建机（实验环境为 Ubuntu），足够磁盘（内核源码 + 构建约 6 GB）；
- PONWRT 依赖与工具链：
  `<PONWRT>/staging_dir/toolchain-aarch64_cortex-a53_gcc-14.4.0_musl`
  （`CROSS_COMPILE=aarch64-openwrt-linux-musl-`）；
- `mkimage`（u-boot-tools）、`dtc`、`qemu-system-aarch64`、Python 3；
- 官方 RouterOS 7.26beta7 材料（见 §5，用户自备）。

### 3.2 Step 1 — PONWRT 基线

```bash
git clone https://github.com/pbs05/ponwrt.git ponwrt
cd ponwrt
git checkout f6977f2947eb355b106470354feae3d14868fbdd
```

### 3.3 Step 2 — 应用 PONWRT 树补丁

```bash
git apply --check <repo>/ponwrt/patches/0001-xg040g-md-ponwrt-target-changes.patch
git apply         <repo>/ponwrt/patches/0001-xg040g-md-ponwrt-target-changes.patch
```

该补丁新增 `target/linux/airoha/patches-6.18/990..998-*.patch`，修改
`config-6.18`、`modules.mk`、`image/an7581.mk`，并加入 `base-files/usr/sbin/ros-pon`。
详见 `ponwrt/README.md`。

### 3.4 Step 3 — 产生/提取 PONWRT 侧内核树

```bash
make -j$(nproc)          # PONWRT README 的标准构建
# 内核树出现在：
# build_dir/target-aarch64_cortex-a53_musl/linux-airoha_an7581/linux-6.18.60
```

该树已包含 PONWRT 自身 patch series 与本项目 `990–998` 补丁。
（只跑 `make target/linux/prepare` / `compile` 的最小路径为 **假设/待证**，未单独留证。）

### 3.5 Step 4 — 应用内核树补丁 + realdefconfig

```bash
cd build_dir/target-aarch64_cortex-a53_musl/linux-airoha_an7581/linux-6.18.60
patch -p1 -E < <repo>/kernel/patches/0001-xg040g-md-realdev-vs-ponwrt.patch
patch -p1    < <repo>/kernel/patches/0001-ros-compact-link-notify.patch
cp <repo>/kernel/config/xg-040g-md-realdev.config .config
```

主补丁为 116 个源码文件（5 新增、51 删除、60 修改），已对 PONWRT 侧参考树
`patch -p1 --dry-run` 验证 **rc=0 / 0 FAILED**（日志在 `kernel/patches/`）。
第二个补丁是 IT-BR-02 的 S-1 对齐（官方 5.6.3 的 compact link 通知），把内核
基线从 `#140` 提升为 `#141`，详见 `kernel/PATCHES.md` §7。

### 3.6 Step 5 — 构建内核

```bash
make ARCH=arm64 CROSS_COMPILE=aarch64-openwrt-linux-musl- -j$(nproc) Image.gz
```

预期（实验基线）：

| 项 | 值 |
|---|---|
| 版本 | 6.18.60，`#141`（`.version=141`，构建计数器） |
| `Image.gz` | 17,210,142 B，sha256 `6b8e4630bafb55866d84892e691b968b6c369879eb8eee0c320da38231cae007` |
| `.config` | sha256 `7c5050306fa792d1ba1e61dc566f210c104f33a8ad6feae6d527977f2613da98` |
| 上一基线 `#140`（可回退） | 17,210,138 B，sha256 `14d272659463982a4a84d2da1a46055e3d69b9bcdd88dd1bd61848d057e92e73`（从 Boot #41 FIT 提取保存） |

> 逐字节一致要求同工具链、同配置、同路径；不同 GCC/binutils 版本不保证相同哈希。

### 3.7 Step 6 — 构建模块

```bash
export KDIR=<patched kernel tree>
export TOOLCHAIN=<PONWRT>/staging_dir/toolchain-aarch64_cortex-a53_gcc-14.4.0_musl
export WORK=<repo>/modules
<repo>/modules/build_final.sh
```

构建顺序：`packet_hook → phy_helper → switch_work_c6 → cls_linear → cls_fw → imq →
en7581_fp_work_lag → 其余`。预期最终产物：

| 产物 | sha256 |
|---|---|
| `switch_work_c6/switch.ko` | `678f0e0d5a411cc49843566a5879099691b66d1dbcebfee0603ebe727aa9f039`（549,336 B） |
| `en7581_fp_work_lag/en7581_fp.ko`（模式门 + C19 teardown 修复） | `5b900d15a6c4d38b86903bd75bb66cc7370cf257115282e17c1b758dcb813ce0`（1,355,264 B） |
| `packet_hook/packet_hook.ko`（DHCP RX tap 修复） | `b6f4d15f812e7e6af33368b5f411f5c8224d2a6543be13d41243859763035a76`（1,308,744 B） |

**警告**：只从 `modules/en7581_fp_work_lag/` 重建；旧基线 `en7581_fp/` 以及各
`en7581_fp_work_c*` 中间树 **有意未收录**，不要从任何历史工作树复制模块。

### 3.8 Step 7 — patched bonding（build-time）

```bash
cp $KDIR/Module.symvers /tmp/Module.symvers.bak      # 保护基线 8d6da9db...
cd $KDIR
patch -p1 < <repo>/kernel/patches/wp12c19r_bond_enslave_align.patch
patch -p1 < <repo>/kernel/patches/wp12c19t_bond_release_reopen_align.patch
make -C $KDIR M=$KDIR/drivers/net/bonding ARCH=arm64 \
     CROSS_COMPILE=aarch64-openwrt-linux-musl- modules
# drivers/net/bonding/bonding.ko（C19R + D-3 并集）
# sha256 f684d450bb3f2853adb200fbb96e25c0836951f2f418972beafa527fbd372dac
# 1,280,216 B
patch -R -p1 < <repo>/kernel/patches/wp12c19t_bond_release_reopen_align.patch
patch -R -p1 < <repo>/kernel/patches/wp12c19r_bond_enslave_align.patch
cp /tmp/Module.symvers.bak $KDIR/Module.symvers
```

这两个补丁 **只在此构建步骤应用**；内核树本身保持 clean（`$K` 中 `bond_main.c` 不含
IFF_UP→dev_close / release 恢复对齐）。原因与证据见 `kernel/PATCHES.md` §5。

### 3.9 Step 8 — initrd / FIT

1. 用你自己的官方 RouterOS 7.26beta7 rootfs 转制基线 initrd（本仓库不提供）；
2. 用 `build/initrd/b18_patch_initrd.py` 替换成员（packet_hook/phy_helper/switch/
   en7581_fp/bonding/xt_misc 等）；
3. 用 `b18_verify_initrd.py` 校验成员差异与哈希；
4. 用 `build/fit/xg-md-fwdfast-p0-mem.its.template` + `mkimage -f` 组装 ITB，
   把模板中的绝对路径改成本机路径。

细节见 `build/README.md`。

### 3.10 Step 9 — QEMU 门禁

```bash
export INITRD=<your patched initrd.cpio>
<repo>/harness/qemu/wp12c19r_run.sh start
```

预期 Boot #42 合并门禁结果（已记录；同一镜像含 #141 + C19U 后端 + DHCP 修复）：

```
merge gate PASS (12 checks): C3 12/0  C19 42/0  C1 47/0  C2 11/0  C4 11/0
                             C5 9/0   P4 23/0  Q1 34/0
crash reparse: raw=1 remaining=0 -> PASS
```

详见 `harness/README.md`。

## 4. 预期产物汇总

| 产物 | 期望 |
|---|---|
| 内核 | `Image.gz` `6b8e4630…`，6.18.60 `#141`（上一基线 `#140` `14d27265…` 可回退） |
| 最终后端 | `en7581_fp.ko` `5b900d15…`（1,355,264 B） |
| packet_hook | `packet_hook.ko` `b6f4d15f…`（1,308,744 B） |
| 最终 switch | `switch.ko` `678f0e0d…`（549,336 B） |
| patched bonding | `bonding.ko` `f684d450…`（1,280,216 B；C19R + D-3） |
| Boot #42 FIT | `96ea3aa1…` / 127,519,283 B（外部产物，不在仓库） |
| 模块源码 | 每个目录的 `sha256` 清单见 `modules/SHA256SUMS.modules` |

## 5. 外部输入（**不包含**，必须由用户提供）

| 外部输入 | 原因 |
|---|---|
| 官方 RouterOS 7.26beta7 bundle / rootfs（`/nova/bin`、`/nova/lib`、console `.mem` 原件） | 版权/许可；用户自备 |
| 由官方 rootfs 转制的基线 initrd | 含官方用户态，不得入库 |
| 任何许可证/身份/密钥材料 | 红线 |
| 任何密码/令牌/SSH 凭据 | 红线；脚本只从环境变量读取 |
| `.mem` 二进制 | 红线；仓库只含解析工具与结构文档 |
| FIT/ITB、initrd 成品、串口原始日志/证据目录 | 体量与内容纪律；只保留工具与文本报告 |

本仓库 **不含** RouterOS 二进制、官方 `.mem`、FIT/initrd 成品、许可证/身份材料、
凭据/密钥、构建产物（`.o/.ko/.cmd/...`）或 >20 MB 的二进制。

## 6. 已知未闭环（诚实声明）

1. **Boot #42 / S-10 总攻已完成（2026-12-04）**：同一 FIT（`96ea3aa1…`）4 次启动，
   G0 25/25、G1 64/64、G2 36/36；最新-by-id PARTIAL 清零（追加 61 行：
   PASS 43 / E 15 / NOT-CLOSED 1 / PARTIAL-by-design 1 / H 1）。四个修复门真机 PROVEN：
   IT-BR-02（内核 `#141` compact 通知，V1/V2/V5 PASS）、C19 teardown
   （`en7581_fp=5b900d15…`，mode-0 + mode-1×2 PASS，SSP `0xffff`/PCR matrix `0x40`）、
   IT-DHCP-01（`packet_hook=b6f4d15f…`，lease `bound` + 四步 pcap）、IT-IPV6-01
   （`DAc` connected 路由 + 双向 ping6 3/3；判据修正）。板卡 OFF、`write-sect 0/0`、
   `/export` 对 Boot #28 基线 0/0。
2. **C19 — CLOSED（2026-12-04 用户裁定）**：EN7581 硬件 LAG 卸载不可用（未证实可用）→
   交付官方同型**软件 LAG**。模式门 + C19U 后端 `en7581_fp.ko=5b900d15…` 已上板；
   mode-1 真硅建组 `LAG group 0 enabled: ports 3+4`、释放后 `0xffff`/matrix `0x40`
   且管理路径 ~43 s 自愈；trunk 块 `0x100–0x120` 读恒 0，T9 无 write-effective 证据，
   H-A/H-B 保留。最终能力矩阵 `docs/SWITCH_OFFLOAD_CAPABILITY_MATRIX.md` 为
   `a58abb4e…`（与 Windows 两副本逐字节相同）。
3. **D-3 bonding 拆除对齐 — CLOSED（Boot #41，`bonding.ko=f684d450…`）**：
   `wp12c19t_bond_release_reopen_align.patch` 使 stock 6.18 `bond_release` 按官方
   5.6.3 `__bond_release_one @0x104dd8` 语义恢复 IFF_UP 从设备；mode-0/mode-1 释放后
   flags 0x1003。Boot #41 暴露的 lan4 不转发已由 C19U teardown 修复（Boot #42 闭环）。
   **S-10 模块缺口**：mesh×3、OVPN client×3、macsec×1 是真实的 6.18.60 模块恢复缺口
   （官方 7.26beta7 NPK 随包提供 5.6.3 对应 `.ko`；我方无 6.18.60 版本且
   `CONFIG_OVPN`/`CONFIG_MACSEC` 未开），本战役不恢复，用户决策待定。
4. **后端硬挂确切机制 — CLOSED（待证，用户 2026-12-04 决定关闭调查）**：唯一正例 #39-2；真硅差分把最小必要组合收敛为
   **mode-0 balance-rr enslave + C19 后端活动**；后端内部卡点（PTGC 写/工作队列/RTNL
   竞态）**待证**；T6 已排除基础端口关闭路径作为独立充分原因（H1 独立排除）。
5. **T9 H-A/H-B**：官方/冻结配置关闭 SA 学习（ATU `count=0`；PSC `SA_DIS`；官方无 learn
   控件），短接线功能探针**不可执行**；需 Airoha 文档或受控学习实验。
6. **T8 调试内核推迟**：最小 NMI 集需 `PERF_EVENTS=y`，配置增量与生产模块 ABI 不兼容
   （QEMU `roscompat` 在 `mod_sysfs_setup` Oops → init panic）；`-dbg` FIT `b9506a64…`
   已标 **DO-NOT-BOOT**；未来需一次性重建 roscompat + 18 个模块。
7. **Airoha EN7581 厂商文档**：待获取；未公开寄存器/trunking 结论只能标 **假设/待证**。
8. **构建逐字节可复现**：有条件（同工具链/配置/路径）；哈希是实验服务器基线。
9. **QEMU DTB fixture**：`virt-qemu-2g2c.dtb` 的 `.dts` 源未保存；若需重建需按 2G/2C
   重新生成并更新 `DTB_SHA`（**假设/待证**）。
10. **PONWRT 最小构建路径**：`target/linux/prepare`/`compile` 为 **假设/待证**；实验
   基线使用完整 `make -j$(nproc)`。

## 7. 验证与纪律

- **内核补丁**：`patch --dry-run` 对 PONWRT 侧参考树 116/116 通过（见
  `kernel/patches/0001-dryrun-ponwrt-builddir.log`）。
- **PONWRT 补丁**：`git apply --check` 对 base commit 通过（14/14）。
- **清单**：`SHA256SUMS`、`modules/SHA256SUMS.modules`，`sha256sum -c` 0 fail。
- **credscan**：交付前对全部 staged 内容扫描 password/token/secret/private key/
  SSHPASS/ROS_PASSWORD 等模式；结果记录在 `MANIFEST.md`。凭据派生脚本与任何命中文件
  均不进入仓库。
- **无构建产物**：`*.o/*.ko/*.cmd/*.mod/*.d/Module.symvers/modules.order` 均排除。

## 8. 快速命令

```bash
# 1) PONWRT
git clone https://github.com/pbs05/ponwrt.git ponwrt && cd ponwrt
git checkout f6977f2947eb355b106470354feae3d14868fbdd
git apply <repo>/ponwrt/patches/0001-xg040g-md-ponwrt-target-changes.patch
make -j$(nproc)

# 2) 内核
cd build_dir/target-aarch64_cortex-a53_musl/linux-airoha_an7581/linux-6.18.60
patch -p1 -E < <repo>/kernel/patches/0001-xg040g-md-realdev-vs-ponwrt.patch
cp <repo>/kernel/config/xg-040g-md-realdev.config .config
make ARCH=arm64 CROSS_COMPILE=aarch64-openwrt-linux-musl- -j$(nproc) Image.gz

# 3) 模块
KDIR=$PWD TOOLCHAIN=<ponwrt>/staging_dir/toolchain-aarch64_cortex-a53_gcc-14.4.0_musl \
  <repo>/modules/build_final.sh

# 4) bonding（build-time only，见 §3.8）

# 5) initrd/FIT（见 build/README.md）

# 6) QEMU（见 harness/README.md）
```
