# IGMP 0x73 bridge2 真机复核报告 — XG-040G-MD / kernel 6.18.60 #149 / Boot #70

- 日期：2026-12-10（CST）；执行：BOARD 单飞 agent；设备：XG-040G-MD（Airoha EN7581）。
- 波次：IGMP 0x73 项目 S-7 第④步（RAM-only 上板复核）+ 第⑤步（提交入库，不推送）。
- 依据：实现报告 `pon_campaign/igmp_impl_20261210.md`（sha256 `924e394ab4b82a820ff300fe7e012427ee6c0e85c24641889bf363a57d6599b5`）§8 B1–B7；契约报告 `igmp_abi_contract_20261210.md`（`f611c2fcee110b74b0109ee9a0d30e5cfacd5c583a047c1d518250ba734a3248`）；S-1 豁免 `igmp_impl_20261210_exemptions.yaml`（`2560250b1455e26a4994905033814573a38f58ea5aeb0680dda904625b5cee0d`）。
- 规则：R-01/R-03/R-05(PON R1–R10)/R-06/R-07/R-10、S-1/S-5/S-6/S-7 全程遵守；RAM-only，未 saveenv、无 flash/NAND/U-Boot env 写。

## 0. 判定摘要

| 项 | 判定 | 说明 |
|---|---|---|
| FIT #70 构建 | **PASS** | 仅替换 initrd 内 `bridge2.ko`；成员 diff **=1**（`adfb1157…` → `de5f646f…`） |
| Boot #70（xg_boot.sh） | **PASS** | 122,040,631 B TFTP 全量；26 模块；0 Oops/WARN/BUG；ping 3/3、TCP 8291 OPEN |
| B1 加载/静态 | **PASS** | 新模块在真机 #149 Live；四个 `br_igmp_*` 符号可见；dmesg 0 crash / 0 Unknown symbol |
| B2 发射 | **PENDING-CREDENTIALS** | 板上无 ROS 桥、官方 bridge2 daemon 未运行、无 ROS_* 凭据，官方 CLI 建桥不可执行 |
| B3 MDB/转发 | **PENDING-CREDENTIALS** | 同上；MDB 依赖桥与官方 CLI |
| B4 注入受理 / Q-USER-1 | **PENDING-CREDENTIALS / PENDING-USER** | 官方用户态 hop 无法在无桥环境触发；内核侧注册已由 B1 证明 |
| B5 无回环/无风暴 | **PARTIAL** | 基线 20 s kprobe notify=0 / add=0；正向注入抑制待 B4 |
| B6 回归 | **PARTIAL** | 启动健康/官方哈希 PASS；VLAN/DHCP/fast-path/桥端口与 write-sect 待官方 CLI |
| B7 回退 | **PARTIAL** | 源码级回退精确回到 §1 基线；反向补丁可编译；行为 no-op 待 CLI |
| 官方二进制零改动 | **PASS** | net/loader/mproxy/libumsg//nova/bin/bridge2/console.mem 哈希全同 |
| write-sect=0 | **PENDING-CREDENTIALS** | 无 ROS_*，未执行官方 CLI；串口/台账证明瞬态 setenv、RAM-only |
| 总体 | **PARTIAL** | Boot PASS + B1 PASS；B2–B4 凭据受限；B5–B7 负向/静态证据充分 |

## 1. FIT #70 构建与成员级 diff

- 基准：Boot #67 FIT `xg-md-boot67-w14a.itb`（`5e40a32cd3ec82ec3dfbbc325b76daf4043450f0eeb204d275074f13b00c946f` / 122,025,035 B），kernel #149 + 同一 DTB + initrd `f4d91a38…`（104,910,920 B，cpio 条目 1332）。
- 构建：`mkimage 2025.10`；ITS `boot70.its`（`8e02721ee265f9d687ef33c74583f496b5911f7517b1a447988dd96eb611b8a0`），description `xg-md-boot70-igmp-s7-board`。
- 成员：

| FIT 成员 | Boot #70 值 | 与 #67 关系 |
|---|---|---|
| kernel | `5402b2baef0a377be21e0d56fc92d52a3ca6ef359882dc9f3978b6ee91f651ea` / 17,088,104 B | 逐字节不变 |
| fdt | `cd34284b5cb124adbef380bf435de08e5f9b21a445096fd618c9c59273cb1244` / 24,213 B | 逐字节不变 |
| ramdisk | `d98333de0fd6870ac1116bb3a5097ddf6fe3728521e2213ac931b2c39fdd792a` / 104,926,520 B | 仅 1 成员变化（+15,600 B） |

- initrd 成员替换：目标 `ros/lib/modules/6.18.60/net/bridge/bridge2.ko`；before `adfb1157956619a243652c6b86defcb1350df6f64752d671ea48454200c177ba`（3,282,392 B）→ after `de5f646f7401f1573f0365b90380886883c17f5d1e9c74b765171a1c4b9e53a3`（3,297,992 B）。
- 成员级 diff（`fit70/initrd_member_diff.json`）：before/after 均为 1332 条目；`only_a=[]`、`only_b=[]`、`changed_count=1`，唯一变化即上述 bridge2.ko（mode 0100755 不变）。GNU cpio 交叉核对：新 initrd 解包后该成员 sha256 同为 `de5f646f…`，条目 1332；`/ros/nova/bin/bridge2` 仍为 `38870f2c…`（官方用户态未触碰）。
- 工具：`tools/newc_swap.py`（newc 记录级替换，其余记录逐字节保留）；`tools/cpio_inventory.py`（全量成员清单）。
- FIT 结构核验：`dumpimage -l` 三成员 load/entry 与 #67 相同；三成员 `dumpimage -T flat_dt -p N` 提取哈希与上表一致（3/3）。
- 落盘：`/srv/tftp/xg-md/xg-md-boot70-igmp.itb`（TFTP 实测 `Bytes transferred = 122040631`）；已追加 `bin/fit_sha256.txt`（manifest 现 sha256 `de8e55bebd8f0012c24da4e01a401faba174950b062aeb5db74d892dfa4bd3b8`）。
- 构建记录：`board70_igmp_20261210/fit70/fit70_build_record.json`。

## 2. Boot #70 启动（xg_boot.sh 自动执行并记账）

| 项 | 值 |
|---|---|
| 命令 | `/home/free/xg-040g-md/bin/xg_boot.sh boot --fit xg-md-boot70-igmp.itb --purpose "IGMP 0x73 bridge2 board validation (S-7 step 4)"` |
| 单飞/身份 | 锁 `work/cli_test_726/.lock` 全程持有；relay `C0 01` 两次读取 13 B `c1000000000100000000000000`；断电 `D0 01` hold 32 s → `D0 00` |
| U-Boot/TFTP | `AN758X>`；PHY10 回读门；瞬态 setenv（959 B 行 `d6a2c608…`），**未 saveenv**；`tftpboot 0x87000000` → `tftp_bytes=122040631` → `bootm` |
| 串口 | `/home/free/xg-040g-md/logs/board/boot70_20261210_110302.log`；**77,019 B** sha256 `3c9673112d1ec07a9b93d20465b93a24423caf4fbbc4ed0e45e1278c566abbff`；marker sha256 `7db9bcbaeeafd391ba9797f9754ff53b80557881511b6fa1715dfe3656b221b1` |
| 启动标记 | banner `Linux version 6.18.60 #149`=1、`Starting kernel`=1、`PON data path uses the en7581_fp provider`=1、`PON resources bound to eth5`=1、`airoha-pond started`=1、`OMCI agent started`=1、`static(pon-provider)`=1；crash/Oops/WARN/BUG=0；`Unknown symbol`=0；`rtmsgindex`=0 |
| guest 只读 | 26 模块；dmesg crash=0；provider `hasHandler0=0x1`、`publish: explicit id inserted`、`AMap object publish sent` 各 ≥1（fix11 在线） |
| 网络 | ping 3/3；TCP 22/8291/2222 OPEN；`SSH-2.0-ROSSSH` |
| 板账 | `BOARD_BOOT_LEDGER.md` 追加 **Boot #70**，after sha256 `cedfa494dd9d5a0bd0bd4d89fb4aef366320feebc87b9aa262fb028fd9b05853` |
| 终态 | 板卡 **RUNNING**（Boot #70 FIT，未触发回滚）；单飞锁脚本退出后释放 |

- guest 侧新模块文件：`/ros/lib/modules/6.18.60/net/bridge/bridge2.ko` sha256 `de5f646f…`（330 万字节级 debug 模块）；`/proc/modules`：`bridge2 262144 1 bridge2_netfilter, Live`。
- 说明：Boot #70 只换 bridge2.ko，内核/DTB/PON provider/JG 与 #67 完全一致，故 PON 健康与 #67 基线同型；本波未改任何官方用户态文件。

## 3. 板级门 B1–B7

> 方法：PON R5 只读观测（dbgsh、/proc、/sys、dmesg、ps）；kprobe 使用 tracefs 动态探针，**未扩容 buffer**（Boot #23 OOM 教训），用后 `umount`。未使用 `ip/bridge/tc/ethtool -s` 做任何配置。

| 门 | 判定 | 关键证据 |
|---|---|---|
| B1 加载/静态 | **PASS** | `10_health/*`：module count 26；bridge2 Live；模块文件 `de5f646f…`；kallsyms `br_igmp_add/br_igmp_rtnl_init/br_igmp_rtnl_uninit/br_igmp_notify`；dmesg 0 crash/0 unknown；`/sys/module/bridge2/initstate=live`、refcnt=1、9 sections；官方 ELF 哈希全同 |
| B2 发射 | **PENDING-CREDENTIALS** | `20_gates/bridge_netdevs.txt`=无桥；`ps_official.txt`=官方 `/nova/bin/bridge2` 未运行；`00_preflight/pre_defconf_custom.txt`=stock defconf（仅 ether1 192.168.88.1/24，无桥）；kprobe `br_igmp_notify` 注册成功、20 s 计数 0 |
| B3 MDB/转发 | **PENDING-CREDENTIALS** | 无桥 ⇒ 无 MDB；`/interface bridge mdb` 为官方 CLI（无凭据） |
| B4 注入受理 / Q-USER-1 | **PENDING-CREDENTIALS** | `bridge2` daemon 未运行；官方 hop 无桥不可触发；kprobe `br_igmp_add` 注册成功、20 s 计数 0；内核侧受理为 QEMU 10/10 已证 |
| B5 无回环/无风暴 | **PARTIAL** | 20 s 基线 `NOTIFY_COUNT=0`、`ADD_COUNT=0`（无虚假通知/注入）；`proc_stat` 两采样 10 s 间隔、intr/softirq 正常；正向“注入不再触发通知”待 B4 |
| B6 回归 | **PARTIAL** | 启动健康、官方哈希、0 crash、26 模块、ping/TCP、PON/provider 在线 PASS；VLAN filtering / DHCP snooping / fast-path / 桥端口增删 / write-sect 需官方 CLI → PENDING-CREDENTIALS |
| B7 回退 | **PARTIAL** | `git apply -R` 后六文件源码哈希逐字节等于报告 §1 基线（且与 `src_base/`、repo baseline 相同，`ROLLBACK_SOURCE_IDENTICAL_TO_BASELINE`）；反向补丁在 #149 环境编译成功（`7dfc4a71f998a13fb21166304a5ed8e9103e9ad049c3069b5e9d110752c62c81` / 3,279,720 B / vermagic `6.18.60 SMP mod_unload aarch64`）；`build149/Module.symvers` 前后/恢复均 `b2d2f7c8…`；行为 no-op 待 CLI |

### 3.1 B1 细节
- `br_igmp_add`/`br_igmp_rtnl_init`/`br_igmp_rtnl_uninit`/`br_igmp_notify` 在 `/proc/kallsyms` 均为模块局部 `t` 符号并带 `[bridge2]`，说明新代码已进入运行内核。
- 模块 `initstate=live` 同时证明注册路径成功：`br_init → br_netlink_init → br_igmp_rtnl_init`，若 `rtnl_register_many` 失败则模块加载失败；板上模块 Live 即 0x73 doit 注册成功。`BUILD_BUG_ON(msgindex<RTM_NR_MSGTYPES)` 为编译期门，构建已通过。
- dmesg 中无 `WARN_ON(link->owner...)`、无 `rtmsgindex`、无 `Unknown symbol`、0 Oops/WARN/BUG。

### 3.2 B2/B3/B4 不可执行根因（诚实记录）
- 本波运行态**无任何 Linux bridge netdev**（`/sys/class/net/*/bridge` 全不存在）；官方 `/nova/bin/bridge2`（`38870f2c…`，未改动）**未运行**；`net` 仅在存在 ROS 桥对象时拉起 bridge2 daemon。
- 板卡每次 RAM-only 启动应用官方 stock `defconf-custom`（仅 `192.168.88.1/24 on ether1`），不包含桥；无 ROS_* 凭据，无法按 §8 用官方 CLI 建桥、发真实 IGMP 报告或读取 `/interface bridge mdb`。
- 因此 Q-USER-1（官方用户态注入 hop）在板上**无法触发**，不是模块失败；内核侧 emit/inject 已由 QEMU 19/19 与板上 B1 注册态支撑。
- kprobe 基线 0 计数说明：无桥、无 IGMP 镜像时模块不产生任何虚假通知/注入（B5 负向证据）。

## 4. Q-USER-1 官方用户态 hop 结论与用户动作

- **结论：PENDING-USER（不是 PASS，也不是 FAIL）**。阻断因子是环境前置条件（无 ROS 桥、无凭据），非实现缺陷。
- 用户侧最小动作（任一：提供 ROS_* 凭据供主 agent 执行，或用户以 WinBox/CLI 执行）：
  1. `/interface bridge add name=br-igmp igmp-snooping=yes`
  2. `/interface bridge port add bridge=br-igmp interface=<LAN 口>`（至少 1 个接测试仪/STB 的端口）
  3. 从该端口侧发送真实 IGMPv2/v3 report 与 leave（STB 或测试仪），同时保留串口/dmesg。
- 复跑判据（对应 B2–B5）：
  - kprobe `br_igmp_notify` 计数与 IGMP 报文数 1:1，组 34 通知为 nested 0x73；
  - `/interface bridge mdb` 出现组与端口，leave 后组老化消失；
  - 官方 `/nova/bin/bridge2` 日志无 `[ERR] inject igmp`/`tx nl:`，kprobe `br_igmp_add` 返回值 0；
  - 注入不再触发新的组 34 通知（注入抑制），CPU/softirq 无异常。
- 官方 `/nova/bin/bridge2` 哈希 `38870f2c054e1b476752a906e939d252795f7443a40af181091a6207a26d08a0` 与 Boot #67/#69 一致，零改动。

## 5. 官方面零改动与只读纪律

| 对象 | sha256（Boot #70 板上读取） | 与基线 |
|---|---|---|
| `/ros/nova/bin/net` | `fc7ab1e5a2ac23ad363a9239bd15ca71440932f12adda264653d894be9029c95` | 同 |
| `/ros/nova/bin/loader` | `50089c18cb8b32bf9ba8dcf43bf0cdfa319197e2a886321ad2a2a56944b81660` | 同 |
| `/ros/nova/bin/mproxy` | `e4cf19cdba48ac663a0de4e26bca4c06314e23d83e2790c14231cf9df8771751` | 同 |
| `/ros/lib/libumsg.so` | `e8182610977e056e1328df4811cf35da2a3ad6e4b841c82069103cd919de5394` | 同 |
| `/ros/nova/bin/bridge2` | `38870f2c054e1b476752a906e939d252795f7443a40af181091a6207a26d08a0` | 同 |
| `/ros/nova/lib/console/1073741824.mem` | `77810cccfd0b19d0a9d3e808de12cf4d2096296185898d178613968bd542f7e2` | 同 |

- 只读纪律：dbgsh 仅 `/proc`、`/sys`、`dmesg`、`ps`、文件只读；tracefs 为瞬时挂载（kprobe 注册/读取/清理/卸载），未改任何网络配置；无 `ip/bridge/tc/ethtool -s` 配置；无 flash/NAND/U-Boot env 写；无凭据落盘。

## 6. 台账与交付物

- `results.jsonl`（append-only）：新增 `XG040G-BR-IGMP-001`，status **PARTIAL**；work 副本与 `opros_build/docs/campaign/ledger/results.jsonl` 同步追加，`1505 → 1506` 行，sha256 `2bb591e2816979b360182e90e590763b6cd52d47457f65ecad1e87f953c20c20` → `7a97b08f1c46c88e2246f4f09d4bac40cde2cc224746eb4227b3f7bf155ae7f6`。
- 板账：`BOARD_BOOT_LEDGER.md` Boot #70 段（after sha256 `cedfa494…`），含 RAM-only 协议、串口哈希、健康计数。
- 证据目录：`staging/wp12/pon_campaign/board70_igmp_20261210/`（`00_preflight/`、`fit70/`、`10_health/`、`20_gates/`、`30_serial/`、`40_final/`、`tools/`），`SHA256SUMS` 见同目录。
- 报告/补丁/豁免：本报告 + `igmp_impl_20261210.md` + `igmp_abi_contract_20261210.md` + `igmp_impl_20261210_exemptions.yaml` + `bridge2_rtm_newigmp.patch` 提交至 `opros_fwdfast`；板级证据与台账提交至 `opros_build`（均不 push，R-09）。
- R-08 Windows 镜像：`E:\project\ipq_router\XG-040G-MD\fwdfast\fwdfast_kmod\bridge2\` 42 文件与服务器源码逐文件 sha256 **0 差异**（本波未改源码，无需重同步）。

## 7. 遗留/待证（诚实清单）

| 项 | 状态 | 说明 |
|---|---|---|
| write-sect=0 数值 | PENDING-CREDENTIALS | 官方 CLI 读取；本波串口/板账证明瞬态 setenv、无 saveenv、无 flash/NAND 写 |
| B2/B3/B4 官方 hop | PENDING-USER | 需 ROS 桥 + 凭据；动作见 §4 |
| B6 VLAN/DHCP/fast-path/桥端口回归 | PENDING-CREDENTIALS | 需官方 CLI 配置与负向对照 |
| B7 行为 no-op | PENDING-CREDENTIALS | 源码回退已精确闭合；二进制哈希因工具链（内核 0336f6 vs 模块 15f715）不等 `adfb1157…` |
| `republish on first getall` | OBSERVED-0 | Boot #70 健康观测为 0（#67 为 ≥1）；非本波门，可能为首个官方 getall 时序，不影响 IGMP 结论 |
| 无 OLT | 诚实空/0 | PON 状态延续 #67 诚实语义；与本波 bridge2 无关 |

## 8. 证据索引

| 对象 | 路径/哈希 |
|---|---|
| FIT #70 | `/srv/tftp/xg-md/xg-md-boot70-igmp.itb` `c5e0f463…` / 122,040,631 B |
| 构建记录 | `board70_igmp_20261210/fit70/fit70_build_record.json` |
| 成员 diff | `board70_igmp_20261210/fit70/initrd_member_diff.json`（changed_count=1） |
| 串口 | `30_serial/b70-boot70.log` `3c967311…` / 77,019 B；analysis `30_serial/serial_analysis_b70.json` |
| B1 | `10_health/`（kallsyms/dmesg/module hash/sys_module/official hashes） |
| B2–B5 | `20_gates/`（bridge_netdevs、ps_official、kprobe_setup/trace、gate_results.json） |
| B7 | `40_final/rollback_offline/`（source hashes、verdict、build log、module hash、symvers） |
| 台账 | `40_final/final_state.json`、`40_final/row_b70.json`、`40_final/result_b70.json` |
| 报告 | 本文件 `pon_campaign/igmp_board_20261210.md` |

（完）
