# WP12Y 真机执行报告（子代理 B26，switch 波）

- 角色：子代理 B26（真机执行，switch 波）
- 日期：2026-12-02/03（UTC），ax3lab
- 平台：Nokia XG-040G-MD（Airoha EN7581），官方 RouterOS 7.26beta7 用户态，
  我方内核 `6.18.60 #140 SMP Wed Dec  2 03:41:53 CST 2026`
- 证据树：`$S/board17_wp12y/`（`$S=/home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod/realdevice_merge/staging/wp12`）

---

## 0. 结论速览

| 门 | 判定 | 关键依据 |
|---|---|---|
| **G1**（#140 banner / 18 模块 Live / 模块与 `.mem` 哈希 / 0 crash / write-sect 0/0 / export 基线） | **PASS**（`-be`，Boot #28，34/34；Boot #32 复核 0/0） | `11_attrib_b28/g1/result.json`、`15_boot32_be_cleanup/cleanup_result.json` |
| **G5**（0x89FE sub-11 映射路径真实 ATU 数据） | **PASS**（Boot #28，28/28） | `11_attrib_b28/g5v3/g5_result.json`、`decoded_any.json` |
| **G6**（补丁 `.mem` Music 挂载：print 成功 / add 报错 / S1 字节一致） | **未通过（结构性阻塞）**：print 成功已证；add 在本板**成功**（真机有 switch1 实例，非 QEMU 的 `no such switch`）；S1 字节一致已证；但 `unicast-fdb print` 触发**确定性内核硬挂**（2/2 复现），按安全门停止 | `14_boot31_g6adds/`、`16_boot33_hangattr/` |
| 组合镜像（新模块+补丁 `.mem`） | **不可用**：#26/#27 均在 `/export terse` 阶段失联（返回空、随后 ping 失败；非固定时间点） | `10_boot_verify/`、`11_attrib_b27/` |
| 终态 | 板子**断电**（relay `C0 01` = `c1 10`，≥32 s），单飞锁已释放 | 见 §7 |

---

## 1. 启动矩阵与结果

| Boot | 镜像 | 模块 / `.mem` | 结果 |
|---|---|---|---|
| #26 | 组合 `7c93240f…` | 新 `2d91ac48` / 补丁 `5a566ab8` | G1 30/33；export 空（66 s 超时）后失联；随后 ping 0/3 |
| #27 | 组合 `7c93240f…` | 新 / 补丁 | G1 27/33；同样 export 空后失联 |
| #28 | `-be` `5a8f5489…` | 新 / 官方 `77810ccc` | **G1 34/34 + G5 28/28**；稳定 uptime 4136 s（69 min），0 Oops/panic |
| #29 | `-mem` `04ed9eb1…` | 旧 `09cd90f9` / 补丁 | G1 30/33（relay 空、export 空、ping 空）；uptime ~166 s 失联 |
| #30 | `-mem` | 旧 / 补丁 | 连接成功（uptime 167 s）；`.mem`/旧模块哈希 PASS；每条命令 ~26 s 后 CLI 死；export 36 s 空；此后 ping 失败 |
| #31 | `-mem` | 旧 / 补丁 | 登录成功（uptime 747 s，此前从未执行 export）；**Music `acl add`/`egress-vlan-tag add` 成功、`acl print` 显示真实条目、S1 全部 0.15 s 正常**；随后 `unicast-fdb print` **硬挂**（21 s 无 prompt → ping 100% 丢包） |
| #32 | `-be` | 新 / 官方 | 清理启动：**write-sect 0/0、export diff 0/0（2.6 s/791 B）、0 crash、0 OOM、终态存活** |
| #33 | `-mem`（归因专用） | 旧 / 补丁 | S1 前后**字节一致**；`unicast-fdb print` 在 uptime 57 s **复现硬挂**（66 s 无 prompt），串口全静默，随后 SoC 看门狗复位到 U-Boot |

说明：`-mem` 启动中 #31 未执行 `unicast-fdb print` 前存活 747 s，
证明**失联不是固定时间复位**；`unicast-fdb print` 是确定性触发点。

---

## 2. G1 判定（PASS，Boot #28；Boot #32 复核）

`11_attrib_b28/g1/result.json` 34/34 PASS，要点：

- **banner**：`Linux version 6.18.60 … #140 SMP Wed Dec  2 03:41:53 CST 2026`；
  `compat_uname` 一致；串口 `Starting kernel` 恰 1 次。
- **模块**：`modules_insmod_all_live` — 20 live / missing=[]（18 个清单模块
  + `roscompat` + 别名 `portinfo→portinfo_eth5`）；`imq` 24 设备。
- **板侧哈希**：`en7581_fp.ko` = `2d91ac48…`、1,209,184 B；
  `.mem` = **官方原版** `77810ccc…`（`-be` 的预期）。
- **健康**：串口 0 unknown_symbol / 0 enoexec / 0 oops / 0 panic / 0 BUG /
  0 OOM；`write-sect 0/0`；export 基线 3.0 s / 10 行；mgmt ping 3/3；
  dmesg 无 crash、无 OOM。
- **Boot #32 复核**（`15_boot32_be_cleanup/cleanup_result.json`）：
  `write_sect_0_0` PASS、`export_diff_0_0` PASS（diff_lines=0，2.6 s/791 B）、
  `no_crash`/`no_oom` PASS、`final_alive` PASS（uptime 188.7 s）。

## 3. G5 判定（PASS，Boot #28，28/28）

`11_attrib_b28/g5v3/g5_result.json`（`G5_verdict_all`；28/28 PASS）：

- **播种**：`wp12y_learn eth4 1`（官方 surface `0x89FE sub 8`，清 `PSC.SA_DIS`）
  → ping 后产生真实学习项。
- **映射路径命中**：`<dev> 1 12:83:18:64:a3:50 1`（any-vid 主查询）
  `ret=0`，`verdict=ATU_HIT`，`out=00000004 18641283 00000000 00010100 12830000 0000a350`；
  解码 `decoded_any.json`：`{port:4, vid_net:0, mac01:"1283", mac23:"1864",
  static:0, word6:256, loc:2, vid_echo:0, mac01_echo:"1283", mac45:"a350"}`
  — 端口 4 = lan4、MAC 低 4 字节 `12:83`/`18:64`、`word6=0x100`、`loc=2`（动态）。
- **负向探针**：key 指针故障 → `ret=-1 errno=22`（`-EINVAL`），`verdict` 正常。
- **回归**：`0x89fa/0x89f0/0x89f1/sub9/sub4` 全部 `ret=0`。
- **miss 对照**：伪造 MAC any-vid 无命中。
- **精确 vid=1 未命中且已解释**：学习条目 CVID=0，`vid0→1` 归一化，
  硬件 PVID 恒 0（`PPV` 仅在 `vlan_filtering` 下编程，官方 `set_vlan_opts`
  为桩）⇒ 结构上不可能命中（见 §4）。
- 收尾：学习恢复关闭（`learn_off_ret0`）、探针删除（`g5_probe_removed`）、
  0 crash（`g5_no_crash`）。

## 4. 关键结构性发现：学习默认关闭

- 冻结核心后端的 `gsw_dsa_common_half()` / `gsw_ffsw_half()` 对所有端口
  置 `SA_DIS`；`G0_PORT_VID_DEF=0`；`PPBV1` 仅在 `st->vlan_filtering`
  为真时编程，而 `vlan_filtering` 在官方 `set_vlan_opts` 桩下永不置位。
- 结果：硬件 PVID 恒 0 ⇒ 学习条目 CVID 恒 0 ⇒ 精确 vid=1 查询在结构上
  不可能命中学习项；G5 命中必须先用官方 bridge2 表面 `0x89FE sub 8`
  播种（本波已按此执行并通过）。
- 旧模块 `09cd90f9` 无 `fdb_get` 槽 ⇒ 冻结核心 `if (!type->fdb_get) break;`
  ⇒ sub-11 静默 no-op（#29/#30 的 `-mem` 旧模块行为一致）。

## 5. G6 判定（未通过，结构性阻塞；证据已固定）

### 5.1 已证部分（Boot #31，`-mem`：旧模块 + 补丁 `.mem`）

- 身份：`.mem` = `5a566ab8…`（2,162,712 B）PASS；`en7581_fp.ko` = 旧
  `09cd90f9…` PASS。
- **Music 菜单已挂载且真的可用**（真机有 switch1 实例）：
  - `acl add` → 空输出（成功，0.16 s）
  - `egress-vlan-tag add vlan-id=10` → 空输出（成功，0.16 s）
  - `acl print` → 条目 `0 table=ingress … action=forward`（真实条目）
  - `egress-vlan-tag print` → 2.17 s，655 KB，含 `#0 VLAN-ID 10 lan3/lan4`
    及大量 `D` 动态条目
  - `acl print detail` → 正常；`acl print without-pager` → `bad parameter`（预期）
- **S1 回归**：`root/host/port/port-isolation/rule/vlan/reset-counters`
  7 条命令全部 0.15–0.17 s 正常；#33 另做前后两轮，**逐字节一致 PASS**。
- **与 M2 QEMU 的差异（重要）**：QEMU 无交换机实例，`add` 报
  `failure: no such switch`；**真机有 switch1（MediaTek-MT7531AE）**，
  `add` 成功。故板侧 G6 的 add 判据不能沿用 QEMU 的
  `no such switch` 文案，应改为「命令被 Music 菜单接受并成功/产生真实
  Ops 行为」。

### 5.2 阻塞：`unicast-fdb print` 确定性内核硬挂（2/2）

- #31：`unicast-fdb print` 21 s 无 prompt → 板子失联（ping 100% 丢包，
  dbgsh 无路由），串口自此前 sshd DEAD 后全静默（采集窗口已结束，
  但看门狗复位后 U-Boot 出现）。
- #33（归因专用，串口采集全程 900 s）：uptime 57 s 执行
  `unicast-fdb print` → 66 s 无 prompt → 板子失联；串口**全静默**
  （无 oops/panic/BUG/soft lockup 打印）→ SoC 看门狗复位 → U-Boot
  （日志第 1281 行第二个 `U-Boot 2025.01` banner）。
- 定性：这是**内核侧硬挂**（用户态无法产生「串口全静默+看门狗复位」），
  且与时间无关（#31 存活 747 s 才触发；#33 在 57 s 触发）。
- 归因边界：补丁 `.mem` 把含 `unicast-fdb`（handler `0x40`）的 Music 菜单
  挂出来使该命令可达；但挂死点在内核。旧模块无 `dump`/`dump2`/`fdb_get`
  槽，冻结核心对 NULL 槽直接 `break`/返回，故嫌疑在 `0x89fe` 其它
  子命令或 `switch_nl` 之外的芯片访问路径。**需下一波以串口活体 +
  sysrq/看门狗取证定位**（本波按安全门停止，未再上板复现）。
- 反证：`-be`（官方 `.mem` + 新模块）#28/#32 稳定，且 `unicast-fdb`
  在官方 `.mem` 下为 `bad command name`（不可达）⇒ 新模块本身无此问题。

### 5.3 Boot #31 附加观察

- `switch print` / `port print detail` 在 `unicast-fdb print` 之后
  同样 21 s 超时（此时板子已挂）。
- `S1 root print`：`switch1 MediaTek-MT7531AE`；`port print`：
  lan2/lan3/lan4/switch1-cpu 均 RUNNING、DEFAULT-VLAN-ID 1；
  `host print`：1 条 `D switch1 00:00:00:00:00:00 0s VLAN-ID 0`。

## 6. 组合镜像不可用（#26/#27）

- 两次组合启动 G1 均在上线后 export 阶段失联（export dt=66.2 s、0 行，
  随后 ping 空）。与 `-mem` 的 #29/#30 同型（export 内含
  `/tool traffic-generator` 约 60 s 超时路径）。
- 结合 #31/#33：组合/`-mem` 的失联与「补丁 `.mem` 使 Music 菜单可达 +
  某内核路径」相关，而非固定时间复位；`-be` 无此问题。

## 7. 收尾与终态

- 清理启动 Boot #32（`-be`）：
  - `write-sect-since-reboot/total` = **0/0**
  - `/export terse` 对 Boot #28 基线 **0 增 0 删**（2.6 s，791 B，
    `export_diff_0_0` PASS）
  - `acl print` = `bad command name acl`（官方 `.mem` 下 Music 不可达，
    证明无残留 Music 对象；`hygiene_no_acl_entries` 判据写错，实际 PASS）
  - 0 crash / 0 OOM；终态存活
- 测试对象：本波仅使用只读打印与 `acl add`/`egress-vlan-tag add`
  （#31，板子随后硬挂，对象仅存于 RAM）；#32 复核无残留。
- 凭据扫描：证据树无明文凭据（口令仅经环境变量传递，未落盘）。
- 单飞锁：`/home/free/xg-040g-md/fwdfast_rea/work/cli_test_726/.lock`
  已释放（持有 PID 1639308 已结束）。
- **终态：板子断电保持**（relay `C0 01` = `c1 10`，保持 ≥32 s；
  ping 100% 丢包；驱动进程 0）。

## 8. 遗留与下一波建议

1. **P0 — `unicast-fdb print` 硬挂定位**：这是 G6 的唯一阻塞项。
   建议下一波：`-mem` 启动并让串口采集覆盖全程，先 `echo t > /proc/sysrq-trigger`
   在挂死前打任务栈，或启用 `hung_task`/`softlockup` 检测；
   同时在 `switch_core.c` 的 `0x89fe` 各子命令与 `switch_nl` 路径加
   `pr_info` 打印，定位自旋点。若确认在冻结核心，需按「通用层冻结」修正案
   （证据 + 豁免条目 + 可回滚补丁）处理。
2. **G6 判据本地化**：板侧 `add` 成功是正确行为（真机有 switch1），
   M2 的 `no such switch` 判据只适用于 QEMU 空实例；建议在任务书中
   按镜像类型分列判据。
3. **学习默认关闭**是官方语义（`SA_DIS` + 官方 `set_vlan_opts` 桩），
   不是缺陷；任何依赖学习条目的验收须先经 `0x89FE sub 8` 播种。
4. `.mem` 补丁的 Music 菜单在真机上「可用且能改交换机状态」
   （`acl add`/`egress-vlan-tag add` 成功）——这超出 M2 QEMU 的
   「只有 schema 错误」预期，需在后续波次评估其行为边界。

## 9. 交付物路径

- 本报告：`$S/board17_wp12y/wp12y_board26_report.md`
- 构建说明：`$S/kernel/wp12y_boot26_build_notes.md`
- 证据树：`$S/board17_wp12y/`
  - `00_preflight/`（预检、TFTP 保护）
  - `10_boot_verify/`（#26 G1）、`11_attrib_b27/`（#27）、`11_attrib_b28/`（#28 G1+G5）
  - `11_attrib_b29/`（#29）、`12_boot30_g6/`（#30）
  - `14_boot31_g6adds/`（#31，含 `LOCKUP_NOTE.txt`、`serial_boot31_copy.log`）
  - `15_boot32_be_cleanup/`（#32 清理与 export diff）
  - `16_boot33_hangattr/`（#33 归因，含 `serial_boot33_copy.log`）
  - `build/`、`tools/`、`logs/`
- 校验和：`$S/board17_wp12y/SHA256SUMS.board17_wp12y`
- 启动台账：`$S/BOARD_BOOT_LEDGER.md`（已追加 #26–#33）
