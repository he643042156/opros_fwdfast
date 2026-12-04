# wp12y 构建说明（Boot #26–#33，内核 #140）

- 角色：子代理 B26（真机执行，switch 波）
- 日期：2026-12-02/03（UTC），ax3lab
- 平台：Nokia XG-040G-MD（Airoha EN7581）+ 官方 RouterOS 7.26beta7 用户态 +
  我方内核 `6.18.60 #140 SMP Wed Dec  2 03:41:53 CST 2026`
- 交付目录：`$S/board17_wp12y/`（`$S=/home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod/realdevice_merge/staging/wp12`）

## 1. 输入产物（构建前已验证）

| 产物 | sha256 | 大小 |
|---|---|---|
| `en7581_fp/en7581_fp.ko`（S3 交付，新模块） | `2d91ac488649c5f2eb02cc875a6d9497f5b0c41ef2d8c40039f3e59a216beb4d` | 1,209,184 |
| 官方原版 `1073741824.mem` | `77810cccfd0b19d0a9d3e808de12cf4d2096296185898d178613968bd542f7e2` | 2,162,712 |
| Lever B 补丁件 `switch/mem_experiment/1073741824.mem`（M2 交付） | `5a566ab8d959db12f317ed55a3b80462d2e18b94ac044a50f45b2f7619200b13` | 2,162,712 |
| 基线 initrd `initrd-fp-p0-wp12n-boot22.cpio` | `5e3f004c59d6481db683c7eb2d1679fdff264947da221226fea485a4fc09caee` | 110,088,316 |
| 内核 `Module.symvers` | `8d6da9db5ce4ff59b5532d0db282842a2d023a1846e6c8a7a08d148c90476b7f` | 567,990 |
| 内核守卫 `.config` / `Image.gz` / `Image` / `System.map` / `.version` / `vmlinux` | 见 `00_preflight/wp12y_prestate.txt` | — |

预检记录：`00_preflight/wp12y_prestate.txt`（含全部守卫哈希）、
`00_preflight/wp12y_tftp_protection.txt`（TFTP 目录仅新增 3 个文件、
0 删除、0 变更 → PASS）、`00_preflight/wp12y_tftp_before_raw.txt` /
`after_raw.txt`（505 → 508 文件）。

## 2. 三个 ITB（`/srv/tftp/xg-md/`，仅新增）

| ITB | sha256 | 大小 | 内容 |
|---|---|---|---|
| `xg-md-fwdfast-p0-wp12y.itb`（组合） | `7c93240ffd95e3ce249ad548ffc4c1c2dbc21a26ac1fe2dd6058e63fb4f6a6fa` | 127,338,591 | initrd 同时替换两成员：`ros/en7581_fp.ko`→新模块、`ros/nova/lib/console/1073741824.mem`→补丁 `.mem` |
| `xg-md-fwdfast-p0-wp12y-be.itb`（回退 A，仅后端） | `5a8f5489b958a9225221685220676b7328ba8658af767b832cc002ba27554a73` | 127,338,595 | 仅替换 `en7581_fp.ko`，`.mem` 保持官方原版 |
| `xg-md-fwdfast-p0-wp12y-mem.itb`（回退 B，仅 .mem） | `04ed9eb1956f9dc90ef52c06643f9b0878b077e4018698afcc3f2a753a6a74b7` | 127,324,531 | 仅替换 `.mem`，`en7581_fp.ko` 保持旧模块 `09cd90f9…` |

构建日志：`build/wp12y_patch_initrd_be.log`
（`target=ros/en7581_fp.ko old_size=1195120 new_size=1209184`）。
RAM 布局校验：`build/wp12y_layout_check.txt` — 三个 ITB 全部
`RESULT: PASS`（FIT/kernel/fdt/ramdisk 两两不重叠且全部在 512 MiB DRAM 内）。

## 3. 符号表再核验

- 新模块 `en7581_fp.ko`（2d91ac48）`readelf -sW`：含
  `en7581_ops_fdb_get @0xb1c0`（20 B）与 `en7581_ops_fdb_set @0xb1e0`；
  全局 `en7581_gsw_fdb_get @0xa200`（716 B）、`en7581_gsw_fdb_set @0xa0e8`。
- 旧模块（板上前一次交付 `09cd90f9…`，1,195,120 B）：
  **无** `en7581_ops_fdb_get` 符号 ⇒ ops 表 `fdb_get` 槽为 NULL；
  冻结核心 `if (!type->fdb_get) break;` ⇒ 旧模块下 sub-11 为静默 no-op。
- `Module.symvers`：本轮未再做单模块构建写入（S3 已交付并经
  cmp 校验）；执行前的 cmp 记录见会话前状态。**注意**：`en7581_fp/Module.symvers`
  现为空文件（历史单模块 modpost 覆盖所致），内核树的
  `ros-kernel/linux-6.18.60-realdev/Module.symvers`（567,990 B）为唯一有效版本；
  本波未改任何构建产物，仅使用既有 `.ko`/ITB。

## 4. 关键发现：学习（learning）默认关闭（S-4 learn-off）

- `en7581_gsw.c` 的 `gsw_dsa_common_half()` 与 `gsw_ffsw_half()` 均对
  所有端口置 `SA_DIS`；`G0_PORT_VID_DEF`=0；`PPBV1` 仅在
  `st->vlan_filtering` 为真时编程（`port_add_vlan` 内），而
  `vlan_filtering` 在官方 `set_vlan_opts` 桩下永不置位。
  ⇒ 硬件 PVID 恒 0，学习条目 CVID 恒 0，`vid0→1` 归一化后
  **精确 vid=1 查询在结构上不可能命中学习条目**。
- 因此 G5 的命中必须由官方 bridge2 表面 `0x89FE sub 8`
  （`set_opts` bit0=learning → 清 `PSC.SA_DIS`）先播种；本波 G5 工具
  `tools/g5_v3_backend_b28.py` 用 `wp12y_learn eth4 1` 播种后
  ping 产生真实学习项，再走 sub-11 映射路径取证。

## 5. `.mem` 补丁归因（本波新增结论）

- 补丁 `.mem`（5a566ab8）在 4 次 `-mem` 启动（#29/#30/#31/#33）中：
  - #31、#33：**执行 `/interface ethernet switch unicast-fdb print` 后
    确定性硬挂**（内核无 oops/panic 输出，串口全静默，SoC 看门狗随后
    复位 → U-Boot），#33 在 uptime 57 s 复现，**与时间无关**；
  - #29、#30：在 `/export terse`（其内部含 `/tool traffic-generator`
    约 60 s 超时路径）后 1–2 min 内失联；
  - #31 在未执行上述命令时存活至 uptime 747 s+，直到手工触发
    `unicast-fdb print` 才挂。
- 结论：`unicast-fdb print` 是**确定性触发点**；补丁 `.mem` 把 Music
  菜单（含 `unicast-fdb`，handler `0x40`）挂载出来，使该命令可达；
  但挂死点位于内核侧（用户态无法产生「串口全静默 + 看门狗复位」）。
  待定位：`net` handler `0x40` 的取值路径 → 某 ioctl/netlink 路径
  进入冻结核心或旧模块后自旋。旧模块无 `dump`/`dump2`/`fdb_get` 槽，
  冻结核心对这些槽为 NULL 时直接 `break`/返回，故嫌疑集中在
  `0x89fe` 其它子命令或 `switch_nl` 之外的芯片访问路径，
  **需下一波以串口活体 + sysrq/看门狗取证定位**（本波按安全门停止）。
- 反证：`-be`（官方 `.mem` + 新模块）#28/#32 均稳定（#28 uptime 4136 s，
  #32 完成 export diff 0/0 后仍活），说明新模块本身与 `unicast-fdb print`
  不可达（`bad command name unicast-fdb`）时无此问题。

## 6. 启动方式（可复现）

- 驱动：`/home/free/real/wp11/wp12y_boot27.pl`（容器 xgser 内，root）。
  `WP12I_ITB` 选择三个 ITB；`WP12I_POWER_OFF=31`（断电保持 ≥31 s）；
  `WP12I_POST` 为 bootm 后串口 drain 秒数；`WP12I_DRAIN_CR=1` 定期发 CR。
- PHY10 workaround（U-Boot 内）：`mw.l 0x1fb5f01c 0x80a51840`，
  回读 `1fb5f01c: 00a51840` 且 `1fb5b208: 00000000`。
- 启动参数含 `ros.insmod` 18 模块清单、`ros.dbgsh=2222`、
  `sysrq_always_enabled=1 panic=0 panic_on_warn=0`。
- 串口日志：`/home/free/real/wp11/wp12y-boot{29..33}-*.log`（+ `.marker`）；
  固化副本在 `board17_wp12y/1*/serial_*_copy.log`。

## 7. 安全与合规

- 全程 RAM-only：`write-sect-since-reboot`/`write-sect-total` 恒 0/0；
  无 `saveenv`、无 NAND/flash 写入；U-Boot 环境仅 RAM `setenv`。
- 未修改任何官方二进制；`.mem` 仅使用 M2 预构建补丁件（S-8）。
- 单飞锁：`/home/free/xg-040g-md/fwdfast_rea/work/cli_test_726/.lock`，
  持有 PID 1639308（`sleep 100000`）。
- 事故处理：`-mem` 硬挂两次（#31/#33）均先保证（串口、日志、JSON）
  再断电，符合「panic/OOM/lockout：停止、保证、上报」。
