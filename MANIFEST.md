# MANIFEST — 交付清单、验证与排除记录

- 仓库名：`opros_fwdfast`（用户 2026-12-04 命名指令）
- 交付快照时间：2026-12-04（CST，服务器 `ax3lab`）
- 快照点：Boot #40 Phase P 完成、`en7581_fp_work_lag` 静止后（源码 07:41 构建、07:42 后无变化）
- 文件总数：**407**；总字节：**9,483,781**（约 9.5 MB；磁盘 11 MB）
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
| `docs/` | 120 | 3,670,181 |
| 顶层（`README.md`、`.gitignore`） | 2 | 11,973 |
| **合计** | **407** | **9,483,781** |

文档分节：`docs/notes` 82（kernel 12 / switch 39 / ppp 7 / gsw 2 / qemu 5 / 其余分类）、
`docs/board` 22（reports 20）、`docs/campaign` 6、`docs/exemptions` 2、`docs/handoff` 3。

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
| 能力矩阵 `docs/SWITCH_OFFLOAD_CAPABILITY_MATRIX.md` | `da0a8e4a0af04066732c50e4f5374ba2d8b0e6ee6fc0a835093c6498b3462dd9` |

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

扫描范围：仓库全部 407 个文件。模式包括 `password`、`passwd`、`token`、`secret`、
`credential`、`ROS_PASSWORD`、`SSHPASS`、`sshpass -p`、`BEGIN ... PRIVATE KEY`、
`ADMIN_PW`、`PPP_PASS` 等。

### 4.1 命中并排除（未进入仓库）

| 文件/目录 | 命中内容 | 处置 |
|---|---|---|
| `harness/qemu/m3b/e1b_chr.py` | 硬编码 lab CHR 口令 `ADMIN_PW = "1"` | **排除**（整个 m3b 目录不交付） |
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

- `en7581_fp_work_lag` 在 2026-12-04 07:42 CST 完成模式门构建后无 mtime 变化（至 09:35
  仍静默），`en7581_gsw.c` sha 与 Boot #40 Phase P 记录一致（`3678fccd…`）。
- Boot #40 真机 G1 在交付时仍在进行；若产生后续模块修订，将以追加 commit 进入仓库，
  不改写本快照的历史。
- 未闭环事项（Boot #40 矩阵、C19 software-LAG 收口、wedge H1/H2/H3、Airoha 文档、
  构建逐字节复现条件、DTB 源缺失）详见 `docs/RESEARCH-STATE.md` 与 `README.md` §6。
