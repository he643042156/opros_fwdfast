# MANIFEST — 交付清单、验证与排除记录

- 仓库名：`opros_fwdfast`（用户 2026-12-04 命名指令）
- 交付快照时间：2026-12-04（CST，服务器 `ax3lab`）
- 快照点：**Boot #40 真机矩阵完成、C19 用户裁定落盘、文档终态更新后**（2026-12-04）
- 文件总数：**408**；总字节：**9,534,136**（约 9.1 MiB；磁盘约 10.6 MB）
  —— 统计 **不含本文件 `MANIFEST.md` 与两份 `SHA256SUMS` 清单（顶层与 `modules/`）**
  （由交付流程生成）。`modules/` 的 166 个文件也不含其自身的 `SHA256SUMS.modules`。

## 1. 分节统计

| 分节 | 文件数 | 字节数 |
|---|---:|---:|
| `base/` | 2 | 3,037 |
| `kernel/` | 38 | 1,503,095 |
| `modules/` | 166 | 2,943,297 |
| `ponwrt/` | 6 | 612,092 |
| `build/` | 22 | 122,764 |
| `harness/` | 51 | 617,342 |
| `docs/` | 121 | 3,719,216 |
| 顶层（`README.md`、`.gitignore`） | 2 | 13,293 |
| **合计** | **408** | **9,534,136** |

文档分节：`docs/notes` 82（kernel 12 / switch 39 / ppp 7 / gsw 2 / qemu 5 / 其余分类）、
`docs/board` 23（reports 21）、`docs/campaign` 6、`docs/exemptions` 2、`docs/handoff` 3。

### 1.1 本次追加快照（Boot #40 收口，2026-12-04）变更文件

| 文件 | 变更 | sha256 |
|---|---|---|
| `docs/RESEARCH-STATE.md` | 重写为 Boot #40 终态（C19 CLOSED、wedge 不可复现、T9/T8、D-3） | `762f24bb761a9122ca2d96927e8abfc82d159f95e402252270148dcdfd398ba5` |
| `docs/NOTES_WP7_REALDEV.md` | 追加 `## WP12 — Boot #39/#40 …` 小节（至 Boot #40 终态） | `9ef853e3aca5de8b2d16429fdfd0c8cbc9218a0e688ce76d2829888c8538d359` |
| `docs/board/BOARD_BOOT_LEDGER.md` | 追加 Boot #40 条目（T 矩阵、SysRq、D-3、C19 裁定） | `e46856407aee5f6b3c5225fd370d498a46220dbf69d826f5daf14b94eb500a40` |
| `docs/SWITCH_OFFLOAD_CAPABILITY_MATRIX.md` | 替换为 2026-12-04 最终矩阵（与 Windows 两副本同哈希） | `a58abb4e233f04f1ce09a161b3d2158ae25c997d872e4d253b6b171e7a62a673` |
| `docs/board/reports/board23_wp12c40/wp12c40_board40_report.md` | **新增** Boot #40 板级报告（286 行，原文） | `433e9f005b2158f7553090e0033d444546c80f376feeecfe0abbe538b2e9502a` |
| `README.md` | §6 更新为 Boot #40 终态与 D-3/T8/T9 待办 | `98a2875b7a33d966126d9a58c1199258ecffc9e28419ab72e8804c57410b3c0e` |
| `docs/README.md` | 索引指向 2026-12-04 最终矩阵与终态快照 | `59606e3de6535f4cde177c8596f8e1434a5544781803fa811a93ec875577d15f` |

说明：`MANIFEST.md` 与 `SHA256SUMS` 由交付流程重新生成（哈希随生成内容而定，以
`sha256sum -c` 复核）。Boot #34–#40 的完整证据树（串口日志、原始 JSON、`attempts/`）
仍在实验室服务器 `$S`；仓库按既有结构仅保留文本报告。

## 2. 关键哈希

| 对象 | sha256 |
|---|---|
| 内核主补丁 `kernel/patches/0001-*.patch` | `57acfd07726617f9cb59c3672546bdb1d3180e97196dc0bd4dab1b1ed6d46802` |
| PONWRT 树补丁 `ponwrt/patches/0001-*.patch` | `7bcaadc7b8c9cf9d40929ec0fbc65395eaeb0b9643951942531cf929ec7f63df` |
| realdefconfig `kernel/config/xg-040g-md-realdev.config` | `7c5050306fa792d1ba1e61dc566f210c104f33a8ad6feae6d527977f2613da98` |
| 内核基线 `Image.gz`（外部产物，不在仓库） | `14d272659463982a4a84d2da1a46055e3d69b9bcdd88dd1bd61848d057e92e73` |
| 模式门后源码 `modules/en7581_fp_work_lag/en7581_gsw.c` | `3678fccdfd1356a8a16545c77cc9debcb3a7dd2c2f209263188a1802c0d13b05` |
| 最终后端 `en7581_fp.ko`（外部产物） | `2b03144e305af68ebfc10df7450149b02c4987ae3dd0c99296a1f67288d797e7` |
| 最终 `switch.ko`（外部产物） | `678f0e0d5a411cc49843566a5879099691b66d1dbcebfee0603ebe727aa9f039` |
| patched `bonding.ko`（外部产物） | `6b806fa7a9f7042e00a60587d8cf0fb05a8ac4a449c9f4bca2c403019e14c59d` |
| QEMU DTB fixture | `7c1859f68ea7ea73b70d207f0d8b630ec03554ceec5218d3190d0fdc2e049d14` |
| 能力矩阵 `docs/SWITCH_OFFLOAD_CAPABILITY_MATRIX.md`（2026-12-04 最终） | `a58abb4e233f04f1ce09a161b3d2158ae25c997d872e4d253b6b171e7a62a673` |
| Boot #40 FIT（外部产物，不在仓库） | `accb420a5c89b75b1644377d8506d9a6da41ba9d5dea3084450468ad976d8eb3` |
| Boot #40 initrd（外部产物，不在仓库） | `d30f688cdf6f7360303df4784e728709897688fa185aef5448e5e84617bb59bd` |
| Boot #40 报告 `docs/board/reports/board23_wp12c40/wp12c40_board40_report.md` | `433e9f005b2158f7553090e0033d444546c80f376feeecfe0abbe538b2e9502a` |
| 终态快照 `docs/RESEARCH-STATE.md` | `762f24bb761a9122ca2d96927e8abfc82d159f95e402252270148dcdfd398ba5` |
| NOTES `docs/NOTES_WP7_REALDEV.md` | `9ef853e3aca5de8b2d16429fdfd0c8cbc9218a0e688ce76d2829888c8538d359` |
| Boot 总账 `docs/board/BOARD_BOOT_LEDGER.md` | `e46856407aee5f6b3c5225fd370d498a46220dbf69d826f5daf14b94eb500a40` |

## 3. 验证记录

| 验证 | 命令 | 结果 |
|---|---|---|
| 内核主补丁 dry-run | `patch -p1 --dry-run --batch --forward -d <PONWRT-build_dir-kernel> < kernel/patches/0001-*.patch` | **rc=0**；116 个 `checking file`；`FAILED`/`Hunk` = **0**（日志 `kernel/patches/0001-dryrun-ponwrt-builddir.log`） |
| PONWRT 树补丁 | `git apply --check --verbose` 于 base commit 的干净 clone | **rc=0**；14 个文件全部通过（日志 `ponwrt/evidence/ponwrt-apply-check.log`） |
| bonding 对齐补丁 dry-run | `patch -p1 --dry-run --batch -d $K < kernel/patches/wp12c19r_bond_enslave_align.patch` | **rc=0**；`checking file drivers/net/bonding/bond_main.c`（日志 `kernel/patches/wp12c19r-bond-dryrun.log`） |
| 全仓库哈希 | `sha256sum -c SHA256SUMS` | **0 fail**（生成后复核） |
| 模块树哈希 | `cd modules && sha256sum -c SHA256SUMS.modules` | **0 fail**（生成后复核） |
| 构建产物扫描 | `find ... -name '*.o' -o -name '*.ko' -o -name '*.cmd' ...` | **0** |
| 大文件扫描 | `find ... -size +20M` | **0** |
| 符号链接扫描 | `find ... -type l` | **0** |
| 官方容器/镜像扫描 | `*.mem`、`*.npk`、`*.itb`、`*.cpio`、`*.gz` | **0** |
| ELF 二进制扫描 | `file` 全量扫描 | **0 个 ELF**；唯一二进制为 `harness/fixtures/virt-qemu-2g2c.dtb`（7,680 B，QEMU virt fixture） |

## 4. credscan 记录（零容忍）

扫描范围：仓库全部 408 个文件（另有本次增量复核，见 §4.4）。模式包括 `password`、`passwd`、`token`、`secret`、
`credential`、`ROS_PASSWORD`、`SSHPASS`、`sshpass -p`、`BEGIN ... PRIVATE KEY`、
`ADMIN_PW`、`PPP_PASS` 等。

### 4.1 命中并排除（未进入仓库）

| 文件/目录 | 命中内容 | 处置 |
|---|---|---|
| `harness/qemu/m3b/e1b_chr.py` | 硬编码 lab CHR 口令 `ADMIN_PW = "<redacted>"` | **排除**（整个 m3b 目录不交付） |
| `harness/qemu/m2/`（`m2lib.py`、`e2_baseline.py`、`e3_phase.py`、`planb_*`、`relay.py`、`peer_console.py`、`run_peer.sh`） | 读取 `/home/free/real/wp12e/ppp_test_secret.env` 中的 PPP 凭据 | **排除** |
| `harness/qemu/m3b/verify_no_secrets.py` | 读取上述 secret env | **排除** |
| `harness/qemu/ros_serial.py` | 从实验室私有文件正则派生 RouterOS 口令 | **排除** |
| `harness/qemu/validate_milestone1.sh` | 从 `ros_ffsw_50.py` 派生 `SSHPASS` | **排除** |
| `rosenv.sh`（未拷贝） | 凭据派生辅助 | **排除** |

### 4.2 保留但为假阳性（无凭据值）

- `docs/notes/**`、`docs/board/**`：使用 `$PPP_USER` / `$PPP_PASS` / `<REDACTED>` 等占位符，
  并明确写有“值不写入文档/仓库”；无明文。
- PONWRT `ros-pon`：`omci.loid-password` / `oam.loid-password` 是 CLI 配置键名，不是口令值。
- 模块源码：`token bucket`、`key[]`、`hash key` 等算法/字段名。
- README/规则文档：讨论“不包含凭据”。

### 4.3 结论

- **仓库内不存在任何实际凭据值、私钥、令牌、密钥文件**；
- `PRIVATE KEY` 标记扫描：**0**；`*.pem` / `*.key` / `id_rsa*`：**0**；
- 凭据读取/派生/硬编码文件已在提交前全部排除；
- 复核命令示例：

```bash
grep -rInE "BEGIN [A-Z ]*PRIVATE KEY|sshpass[[:space:]]+-p[[:space:]]+[^$<(%]|ADMIN_PW[[:space:]]*=" .
```

### 4.4 本次增量复核（Boot #40 收口，2026-12-04）

对本次新增/修改的 7 个文档（`README.md`、`docs/README.md`、`docs/RESEARCH-STATE.md`、
`docs/NOTES_WP7_REALDEV.md`、`docs/board/BOARD_BOOT_LEDGER.md`、
`docs/SWITCH_OFFLOAD_CAPABILITY_MATRIX.md`、
`docs/board/reports/board23_wp12c40/wp12c40_board40_report.md`）及重新生成的
`MANIFEST.md`/`SHA256SUMS` 执行同一模式扫描：

- 命中仅为 `$ROS_USER`/`$ROS_PASSWORD` 环境变量名（占位，文档明确“never hardcoded/
  never guess”）、`garbage-token`/bootargs token 等普通词，以及“凭据不写入仓库”的说明文字；
- 无任何口令值、私钥、令牌值、`sshpass -p` 或 `BEGIN ... PRIVATE KEY`；
- 结论：**本次增量 0 凭据命中（零容忍通过）**。

## 5. 明确排除的内容及原因

| 排除项 | 原因 |
|---|---|
| 官方 RouterOS 7.26beta7 bundle/rootfs（`/nova/bin`、`/nova/lib`、console `.mem` 原件） | 版权/许可；用户自备 |
| `.mem` 二进制 | 红线；仅保留 memtool 与结构文档 |
| FIT/ITB、initrd 成品（含官方 rootfs 成员） | 红线 + 体积；仅保留组装/替换工具 |
| 串口日志、QEMU 控制台、`evidence/`、`logs/` 目录 | 运行证据，体积大；仅保留文本报告 |
| 旧模块基线 `en7581_fp/`、`en7581_fp_work_c*`、`en7581_fp_merge`、各 `wp12c*_qemu` 工作树 | 避免误构建；最终后端只有 `en7581_fp_work_lag/` |
| `BOARD_BOOT_LEDGER.md.bak_*` | 历史备份，非当前记录 |
| PONWRT 根目录 `private-key.pem` / `public-key.pem` | 上游签名密钥，红线 |
| 凭据读取/派生 harness（见 §4.1） | 红线 |
| 构建产物（`*.o`、`*.ko`、`*.cmd`、`*.mod`、`Module.symvers`、`modules.order` 等） | 仓库卫生；`.gitignore` 持续防护 |
| 任何 >20 MB 二进制 | 红线 |

## 6. 复核命令

```bash
cd <repo>
sha256sum -c SHA256SUMS
cd modules
sha256sum -c SHA256SUMS.modules
```

## 7. 快照与后续

- 本快照为 **Boot #40 完成后的终态（2026-12-04）**：真机 11 次启动（10 个 T 轮每轮
  G1 61/61、cleanup 24/24；另有 1 次 SysRq DIAG 轻量身份检查），T6/T1/T1LIVE/T2/T4A/
  T4B/T5/T7 全部 SURVIVED；T9 不可执行；T8 推迟
  （`-dbg` FIT DO-NOT-BOOT）；D-3 待用户决定。
- `en7581_fp_work_lag` 在 2026-12-04 07:42 CST 完成模式门构建后无 mtime 变化；
  `en7581_gsw.c` sha 与 Boot #40 Phase P 记录一致（`3678fccd…`）。
- 后续若产生 D-3/T8 等模块修订，将以追加 commit 进入仓库，不改写本快照的历史结论。
- 未闭环事项（D-3、后端硬挂确切机制、T9 H-A/H-B、T8、Airoha 文档、构建逐字节复现条件、
  DTB 源缺失）详见 `docs/RESEARCH-STATE.md` 与 `README.md` §6。
