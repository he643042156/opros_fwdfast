# WP12a Boot #1 板上报告（战役 QoS 数据面引擎移植）

- 日期：2026-11-30（UTC）
- 板卡：Nokia XG-040G-MD（Airoha EN7581），管理口 lan4=192.168.50.136/24
- 操作：单飞锁空闲、relay `C0 01` 身份验证通过（`C1 00 00 00 00 01 00…`，
  按 NOTES_WP7_REALDEV.md:465/474 为全部释放=板卡上电）、串口/relay 占用检查通过
- 基线：开机前板卡运行 WP11d（#133），管理面正常
- 预算：Boot #1 已消耗 1 次；回滚 Boot #2 按预案消耗 1 次（合计 2/12–18）
- 结论：**Boot #1 失败**（U-Boot `bootm` 阶段，内核未启动）；已按预案回滚 WP11d 且回滚成功（#133 启动、管理面 3/3 可达）。
  **F-1 本 boot 未判定**（内核未启动 + RouterOS CLI 凭据缺失，D 步 READY-TO-RUN）。

## 1. A1–A7 判定（本 boot 覆盖项）

判定表来源：`realdevice_merge/VENDOR_ENGINE_PORT_PLAN.md` §1.2。

| 编号 | 判定项 | 本 boot 结果 | 说明 / 证据 |
|---|---|---|---|
| A1 | 配置路径 | **未覆盖** | 内核未启动；且 ROS_* 凭据缺失，无法下发 queue simple。命令方案见 `board1/CLI_READY_TO_RUN.txt` |
| A2 | 规则下发等价 | **未覆盖** | 同上；imq8 的 linear filter 观测方案已列出 |
| A3 | 重定向生效 | **未覆盖** | 钩子注册前提是 imq8 UP（queue add）；本 boot 无 queue |
| A4 | 真实限速曲线 | **未覆盖** | 无数据面 |
| A5 | 计数与复位 | **未覆盖** | 无 queue、无流量 |
| A6 | 稳定性与回归 | **FAIL（WP12a）** | WP12a 内核未启动（无 Oops/BUG/panic 可言，因为内核没运行）；已回滚 WP11d 恢复管理面。write-sect/export 因凭据缺失未能读取 |
| A7 | 官方对齐 | **部分（仅构建级）** | FIT 三成员大小/加载地址与集成 notes §7.2 完全一致；bootargs 中 cls_linear 已正确插在 cls_fw 之前（sha256 3844e316…）；运行时加载顺序/钩子/统计未观测 |

## 2. Boot #1 过程与结果

- 启动命令（既定用法，容器 xgser 内 root）：
  `WP10_ITB=xg-md/xg-md-fwdfast-p0-wp12a.itb`
  `WP10_BOOTARGS=/home/free/real/wp11/wp12a_bootargs_dbg.txt`
  `WP10_LOG=/home/free/real/wp11/wp12-boot1.log perl /home/free/real/wp11/wp11_boot.pl`
- 时间：2026-11-30 07:05:37 UTC 启动 → 07:11:54 UTC 驱动退出（drain 结束）。
- 驱动事件：prompt=0 → relay D0 01 断电 30 s → D0 00 上电 → prompt2=1（51 s）→
  setenv → tftpboot 0x88000000（76 s，`Bytes transferred = 123101547 (756616b)`）
  → `bootm 0x88000000` → drain 300 s。
- U-Boot 结果：内核/ramdisk 子镜像均 `Verifying Hash Integrity ... OK`、
  ramdisk 从 0x89005cf0 拷到 0x90000000；随后加载 fdt 到 0x8f400000 时：
  **`Error: fdt overwritten` / `Could not find a valid device tree`**，返回 `AN758X>`。
  日志中该 bootm 序列出现两次，均同样失败；**无内核 banner、无 insmod、无 Login**。
- FIT 成员核对（与 notes §7.2 一致）：
  kernel 16,776,266 B @0x82000000；fdt 24,281 B @0x8f400000；ramdisk 106,299,208 B @0x90000000。
- 板卡状态（Boot #1 后）：停在 U-Boot；192.168.50.136 ping 0/2；console 空闲（随后已回滚，见 §9）。
- 串口日志：`/home/free/real/wp11/wp12-boot1.log`（16,202 B，
  sha256 `29769d2c…`），副本 `board1/01_boot/wp12-boot1.log`；事件 marker 同步保存。

## 3. 根因分析（镜像布局，不是 #134 内核代码）

- tftpboot 把整个 FIT 放在 0x88000000，WP12a FIT 大小 123,101,547 B = `0x756616B`，
  故 FIT 源区间为 `0x88000000..0x8F56616B`。
- FIT 内 fdt 子镜像 `load = <0x8f400000>`，落在 FIT 源区间内部 1,466,731 B 处；
  U-Boot 的覆盖检查直接拒绝（`fdt overwritten`），内核从未启动。
- WP11d FIT 为 121,060,971 B = `0x7373E6B`，结束于 `0x8F373E6B`，比 0x8F400000
  低 573,845 B，所以同一套加载地址在 WP11d 上正常。WP12a initrd 增大后越过了
  0x8F400000 边界（无重叠上限 = 0x8F400000-0x88000000 = 121,634,816 B）。
- 子镜像 hash 校验全部 OK，说明 FIT 内容本身完整；问题纯属加载地址布局。
- 修复建议（详见 `board1/01_boot/fix_recommendation.txt`）：ITS 中 fdt
  `load = <0x8f400000>` → `<0x8f800000>`（或 [0x8F570000,0x8FFFF000] 区间内任意
  安全值），重打 FIT 为新文件并用 `mkimage -l` 复核；不要降低 tftpboot 源地址
  （会与 gzip 内核解压目的地 0x82000000 冲突）。

## 4. F-1 判定

**未闭环 / 本 boot 未验证**。两层原因：
1. WP12a 内核未启动，D0（gen_estimator 放宽）根本没有机会运行；
2. ROS_HOST/ROS_USER/ROS_PASSWORD 在本地 Git Bash、ax3lab 非登录/登录 shell、
   xgser 容器内均为 MISSING，不能执行 `/queue simple add`，因此无法触发官方 net
   下发带 `TCA_RATE{ewma_log=0}` 的 class 消息。

判定证据位置：`board1/01_boot/`（启动失败）、`board1/CLI_READY_TO_RUN.txt`
（复测命令与判定标准）。F-1 闭环判据不变：修复 FIT 后加 `name=tc-qos1 target=lan3`
的 simple 队列，在 **imq8**（映射规则 type*n+num，n=max(8,ncpu)=8，type1=imq8..15；
WP11 轨迹 ifindex 49=imq8）上只读执行 `tc -s class show dev imq8`，看到 1:2/1:3
类即闭环；同时 `tc -s filter show` 应见 linear filter、`tc -s qdisc show` 应见 htb 根。

## 5. 类 / filter / 钩子观测摘要

- 本 boot 无任何观测：内核未启动，compat/dbgsh（TCP 2222）不可达；无 tc 输出。
- 预期状态（供下次 boot 对照）：无 queue 时 imq 设备不会 UP，`imq_open` 不注册 4 个
  NF 钩子，dmesg 不应出现 `imq: netfilter redirect hooks registered (4)`；
  imq 模块初始化应打印 `imq: 24 devices imq0..imq23, hooks=on, self-retained`。

## 6. 轻量流量探针

未执行（无内核、无 queue、无 CLI 凭据）。板卡对 peer 192.168.50.190 的 ping 与
`/queue print detail` 计数观测已列入 `CLI_READY_TO_RUN.txt` D13。

## 7. write-sect 与 export diff

未能取得：Boot #1 内核未启动（无法登录 RouterOS）；凭据缺失（不得猜口令）。
未执行任何 RouterOS 配置动作，因此从操作侧不存在配置漂移；但 R-10 要求的
`write-sect-since-reboot=0`、`/export terse` vs 基线（`staging/wp11/final-export.rsc`）
added 0 / removed 0 仍需在下次可登录的 boot 中补证。
受保护原件已复核未被改动：m22.itb `a7e1c617…`、wp11d.itb `0e1cf3a4…`、
wp11c bootargs `afaee99d…`、wp12a.itb `4900d662…`、wp12a bootargs `3844e316…`。

## 8. 问题清单

1. **P0-WP12a FIT 布局**：fdt load 0x8F400000 与 123.1 MB FIT 源区间重叠 →
   `fdt overwritten`。修复见 §3。
2. **启动脚本成功判据缺陷**：`wp11_boot.pl` 只等待 TFTP `Bytes transferred`，
   不检查 bootm 结果，本次 rc=0 为假阳性。建议下次驱动增加 bootm 失败检测
   （日志出现 `Error:`/`Could not find a valid device tree` 或 drain 后无
   `Starting kernel`/内核 banner 即判失败），或 drain 后 ping 管理口。
3. **CLI 凭据缺失**：D8–D14 全部 READY-TO-RUN（凭据只从环境变量读取，未猜、未重试旧口令）。
4. **陈旧 console 占有者**：开机前发现上一轮 WP11d 遗留的
   `cat /dev/ttyACM1 > wp11-live4-console.log`（PIDs 2172/2173，运行 4h40m），
   已记录其日志哈希后 SIGTERM 清理，console 才交给 boot 驱动。建议后续会话结束前
   不要遗留 console reader。
5. **既有 WARNING（非本次回归）**：WP11d 基线 dmesg 在 packet_hook_init 有
   `WARNING ... dev_add_pack+0x104`（OOT 模块），本次因内核未启动未复现；
   下次 boot 应作为已知基线对照，不计入 Oops/BUG/panic。

## 9. 回滚与板卡处置

回滚已执行并成功（记为预算内 Boot #2）：

- 2026-11-30 07:14:37 UTC 用 `wp11d.itb`（`0e1cf3a4…`）+ 原 `wp11c_bootargs_dbg.txt`
  （`afaee99d…`）启动；板卡已在 U-Boot，驱动 prompt=1，未再次断电。
- TFTP `Bytes transferred = 121060971 (7373e6b)`；`Starting kernel ...`（日志 L229）；
  内核 `6.18.60 #133`（L232）；`imq: registered 24 imq0..imq23 (types=3, self-retained)`；
  07:20:10 UTC drain 结束。
- 故障扫描：Oops=0、BUG:=0、kernel BUG=0、kernel panic=0；1 个 `cut here`/`WARNING: CPU`
  为 packet_hook `dev_add_pack+0x104` 既有基线（与 WP11d boot4 相同）。
- 只读 dbgsh（TCP 2222）：`/proc/version` #133；`/sys/class/net` 有 imq0..imq23（24 个）；
  `/proc/modules` 中 `imq 12288 1 - Live`（自持有），sch_htb/en7581_fp/switch/phy_helper/
  packet_hook 在，cls_linear 不在（WP11d 预期）。
- 管理面：ping 192.168.50.136 3/3，ttl=64；console 已释放且无遗留 reader。
- 注意：回滚日志开头约 40 行为 Boot #1 失败 bootm 的 U-Boot 缓冲残留（所以原始 grep
  `fdt overwritten`=1 是陈旧文本），回滚自身 bootm 由 #133 banner 证明。
- write-sect/export 仍未取得（凭据缺失）；本轮未做任何 RouterOS 配置动作。
- 板卡最终状态：**WP11d 运行中**，便于后续带修复 WP12a FIT 的下一次 boot。

## 10. 遗留清单与下一步建议

1. 构建侧：按 §3 修 ITS fdt load（建议 0x8f800000），重打新 FIT（新文件名，勿覆盖
   m22/wp11d 原件），`mkimage -l` 复核 fdt Load Address 与新 FIT 大小满足两条不等式，
   更新 SHA256SUMS.wp12。
2. 板卡侧：WP11d 回滚成功后保持运行；下一次 WP12a boot 前确认 console 空闲、无遗留 reader。
3. 下次 WP12a boot（Boot #3）需同时提供 ROS_* 凭据，按 `CLI_READY_TO_RUN.txt`
   执行 D8–D14，重点是 D10/D11 的 F-1 闭环（imq8 上 1:2/1:3 类）。
4. 建议改进 boot 驱动的成功判据（问题 2），避免“TFTP 成功但启动失败”被记为 rc=0。
5. 数据面（A3–A5、WP-E）仍待 WP12a 真正启动后验证；本 boot 未产生任何数据面结论。

## 11. 证据索引（服务器 `$W/realdevice_merge/staging/wp12/board1/`）

- `00_preflight/`：单飞锁、relay C0 01、串口/凭据存在性、FIT mkimage -l、保护件哈希
- `01_boot/`：wp12-boot1.log + sha256、serial_summary.json、transcript.txt、
  result.json、fix_recommendation.txt
- `02_smoke_serial/`：本 boot 未产出（内核未启动）
- `03_cli_resource/` … `09_cleanup_diff/`：CLI 步骤 READY-TO-RUN result.json
- `CLI_READY_TO_RUN.txt`：D8–D14 完整复测命令与判定标准
- `../BOARD_BOOT_LEDGER.md`：Boot #1 / Boot #2 台账
