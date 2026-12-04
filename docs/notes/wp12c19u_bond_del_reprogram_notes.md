# wp12c19u — C19 bond teardown 恢复独立转发态（SSP 复位缺陷）修复与验收

- 日期：2026-12-04
- 角色：服务器侧波次 agent（C19 teardown 修复；**未接触真板**，板上验收留给 Boot #42）
- 内核：`6.18.60 #140`（`Image.gz 14d27265…`）；官方 RouterOS 7.26beta7
- 冻结纪律：零 git、官方二进制零改动、`$K/Module.symvers` 保护（`8d6da9db…`，两次构建后均复核）
- 结论：**根因已由源码+官方 REA+QEMU A/B 三方确认，补丁通过正向/反向 dry-run、QEMU 全部 PASS**；真板验收待 Boot #42。

---

## 0. 结论速览

| 项 | 结果 |
|---|---|
| Boot #41 现象 | mode-1 删除 bond 后 lan4（GSW4）不转发；内核 flags `0x1003`、IP/路由正常；+180 s 官方端口重初始化后恢复 |
| D-3 波次假设 | “最后离开成员跳过 `lag_port_reprogram`，冻结核心留下的非转发 SSP/PCR 未被恢复” |
| **本波源码裁定** | **部分不符（S-10 记录）**：冻结核心在 bond 删除路径**不写 SSP/PCR**；lan4 的非转发 SSP 是**我方 `lag_port_reprogram(other)` 自己写坏的**——release 的 `dev_close()` 先由 `switch_port_stop()` 把 `port->stp_state` 清 0，工作队列等 RTNL 之后才运行，`stp_state & 3 = 0` 被直接写进 SSP（0=DISABLED）。最后成员漏 reprogram 是**真实但次要**的缺陷；只加“无条件 reprogram”而不修 SSP 翻译会把**每个**离开成员都写坏 |
| 修复 | `wp12c19u_bond_del_reprogram.patch`（3 hunk，65 行）：① `lag_port_reprogram()` 按冻结核心 `switch_port_sync_stp()` 同一规则翻译 SSP（`0→3`；仍处于 bond 且非 active 且有 isolation 组时 `→1`）；② `bond_add(active=0)` 对**每个**离开成员无条件 `lag_port_reprogram(port)`（含最后成员/组已空） |
| 新后端模块 | `en7581_fp.ko` = **`5b900d15a6c4d38b86903bd75bb66cc7370cf257115282e17c1b758dcb813ce0`** / **1,355,264 B**（基线 `2b03144e…`/1,354,936） |
| QEMU（S-5，自有实例） | 修复前：C19.7 3 FAIL（SSP `0x0`/`0x4`/`0x0`）；官方 CLI mode-1 释放后 `ssp4=0xfff3`（FID1=0）。修复后：C19 **42/0**、合并门 0 FAIL；官方 CLI mode-1 释放后 `ssp3=ssp4=0xffff`（FID1=3）、PCR 仅 CPU、flags `0x1003`；mode-0 后端静默、寄存器不动 |
| Boot #42 | 仅换 FIT 成员 `ros/en7581_fp.ko`：`2b03144e…`→`5b900d15…`；bonding 仍 `f684d450…`、switch 仍 `678f0e0d…` |

---

## 1. 缺陷机制确认（源码 + 官方 REA）

### 1.1 修复前后端代码（`$W/en7581_gsw.c`，基线 `3678fccd…`）

删除路径（`en7581_gsw_bond_add(port, bond_idx, active=0)`）：

```c
lag_member[port->id] = false;
lag_flush_member(port);
if (lag_group_used && !(lag_member[pa] && lag_member[pb])) {
        lag_group_restore(mac, 0);
        lag_group_used = false;
        other = (port->id == pa) ? mac->ports_by_id[pb]
                                 : mac->ports_by_id[pa];
        if (other) {
                lag_flush_member(other);
                lag_port_reprogram(other);      /* 只恢复“另一成员” */
        }
}
/* 离开成员本身从不 reprogram；最后成员（组已空）也不 */
```

`lag_port_reprogram()` 直接写 SSP：

```c
gsw_rmw(fp, MT7530_SSP_P(id), FID_PST_MASK(EN7581_GSW_FID_BRIDGED),
        FID_PST(EN7581_GSW_FID_BRIDGED, port->stp_state & 0x3));
```

`FID_PST(fid=1, 0)` 即 `MT7530_STP_DISABLED`（`mt7530.h:274-280`：DISABLED=0、BLOCKING=1、LEARNING=2、FORWARDING=3）。板级硅证据基线 `SSP=0x0000ffff`（每 FID=3 forwarding，`switch/wp12am_board_silicon_evidence.md:178`）。因此该写入把 GSW4 的 FID1 置 0。

### 1.2 冻结核心：删除路径不碰 SSP/PCR

`work/fwdfast_kmod/switch/switch_dev.c`（由官方 5.6.3 `switch.ko` REA 重建）：

- `switch_bond_work_del()`（vendor `0x105b28` 删除分支，源码 861-914 行）：
  1. `port->bond = 0;`
  2. 清 bond slot 的成员位；
  3. 若 `!(mac->bridge_id & 0x800000)`：调用 `type->bond_add(port, idx, 0)`，再 `type->bond_flush(mac, idx, 0)`；
  4. netlink 通知、必要时释放 slot。
  **没有** `type->set_stp()`、**没有** `switch_port_set_isolation()`、**没有**任何 SSP/PCR 写入。
- `switch_bond_event_work()`（`0x105b28`；`0x104048` 入队）只做 action 分发。

官方 REA 直接佐证（`work/pseudocode/lib__modules__5.6.3__drivers__net__switch/`，target sha `f933371f…`，102,320 B）：

- `functions/0x105b28.c` 删除分支：只调用 `type+0xf8`（bond_add，active=0）与 `type+0xf0`（bond_flush），随后 netlink；全文无 `type+0x90`（set_stp）调用。
- `functions/0x105700.c`（`switch_port_set_isolation`，62-78 行）含官方 STP 翻译：
  `stp_state==0 → set_stp(...,3)`；`bond!=0 && !(bond_active&1)` 时 `iso_prev ? 1 : 3`；**0 表示“未显式配置”，必须写成 forwarding(3)**。
- `functions/0x104048.c`：构造 work 并入队，无寄存器访问。

### 1.3 release 时序：`stp_state` 被清 0，工作队列随后才跑

- stock 6.18 `__bond_release_one()`（`bond_main.c:2392`）：`bond_upper_dev_unlink()` → … → `dev_close(slave_dev)`（`:2540`）。
- `dev_close()` → `switch_port_stop()`（`switch_port.c:1130-1175`）**无条件** `port->stp_state = 0;`（`:1155`）并 `set_enabled(0)`。
- D-3 补丁随后 `dev_open(slave_dev)` → `switch_port_open()`，只重放矩阵/PVID/PMCR，**不恢复 `stp_state`，不写 SSP**。
- 删除工作项在 `switch_rtnl_lock_wait()` 中等待 RTNL；release 全程持 RTNL，故工作项必在 close/open 之后运行，读到 `stp_state==0`。

于是 `lag_port_reprogram(other)` 把 `0` 写进 SSP FID1；若 `other` 是最后成员，其自身离开时又因 `lag_group_used==false` 被跳过，坏值永久保留。Boot #41 的 lan4（GSW4）正是“先作为 other 被写坏、再作为最后成员被跳过”的那一个。

### 1.4 与 D-3 假设的差异（S-10 必记录）

| D-3 波次假设 | 本波确认 |
|---|---|
| 冻结核心把成员端口置为非转发 SSP/PCR | **否**：核心删除路径只清 `port->bond` 并调 bond_add(0)/bond_flush，不写 SSP/PCR |
| 最后离开成员漏 reprogram 是根因 | **不完整**：漏 reprogram 真实存在（离开成员/最后成员均未恢复），但 Boot #41 的 lan4 是被我方 `other` reprogram 写成 SSP=0 的 |
| “无条件 reprogram”即可修复 | **否**：只加无条件 reprogram 会把每个离开成员都写成 SSP=0，问题扩大；必须同时按核心 `switch_port_sync_stp()` 规则翻译 `stp_state` |
| PCR 矩阵残留 | **否**：QEMU A/B 两侧释放后 PCR matrix 均为 `0x40`（仅 CPU），正确；缺陷仅在 SSP |

上述差异已按 S-10 如实上报主 agent；补丁按**已证实的机制**实现，而非按原假设。

---

## 2. S-1 风格补丁（本后端模块，R-03 允许修改）

### 2.1 补丁内容

文件：`$S/switch/patches/wp12c19u_bond_del_reprogram.patch`
sha256 **`ccbd0cf38671f0be2289046d338fc8cafab787083e968e286c51b65162f11c52`**（65 行，3 hunk）。

1. `lag_port_reprogram()` 增加 `u32 state`，按冻结核心同一规则计算：
   ```c
   state = port->stp_state ? port->stp_state : 3;
   if (port->bond && !port->bond_active)
           state = port->iso_prev ? 1 : state;
   ```
   随后 SSP 写 `state & 0x3`。这使本函数真正成为“后端到处使用的同一套 per-port 原语”的忠实重放。
2. `en7581_gsw_bond_add(active=0)` 在组处理与“other”重放之后，**无条件**：
   ```c
   lag_port_reprogram(port);
   ```
   覆盖：普通成员离开、最后成员离开、组早已为空/从未使能。核心在本回调前已清 `port->bond=0`，故翻译按独立口语义求值；`bond_active` 的陈旧值因 `bond==0` 不参与。
3. 仅更新函数注释；**日志字符串、ABI、导出符号、模块参数、结构体均未变**。

### 2.2 顺序与幂等

- 先 `lag_flush_member(port)`（清离开成员的 ATU）；
- 再按原逻辑 `lag_group_restore()` + `lag_flush_member(other)` + `lag_port_reprogram(other)`；
- 最后 `lag_port_reprogram(port)`（离开成员）。
- `lag_port_reprogram()` 的 PCR 矩阵来自核心 isolation 快照、PVID/PVC/PSC 来自缓存、SSP 来自核心翻译，三者幂等；重复调用（成员 A 离开时恢复 A，随后 A 不再是 other）无副作用。
- 全程在 `lag_lock` 内、随后取 `fp->gsw_lock`，与既有加锁顺序一致，无睡眠。

### 2.3 dry-run 与回退

- 正向：以基线 `en7581_gsw.c.orig`（`3678fccd…`）为树，`patch -p1 --dry-run` OK；实打后与 `en7581_gsw.c.fixed`（`907427d7…`）逐字节相同 → `FORWARD_MATCH`。
- 反向：以 fixed 为树，`patch -R -p1 --dry-run` OK；实回后与 orig 逐字节相同 → `REVERSE_MATCH`。
- 回退：对 `$W` 执行 `patch -R -p1 < 补丁`，重建即回到基线源码；部署层面把 FIT 成员换回 Boot #41 的 `2b03144e…`/1,354,936。

### 2.4 影响面

- 仅 C19 mode-1/2/4（notifier 模式门之内）的 bond 删除路径；mode-0 后端不进入。
- 离开成员无论是否为本后端配置对：核心对所有 bond 成员回调 `bond_add`；本补丁让每个成员在离开时回到其独立口语义（`stp_state` 为 0 → forwarding；显式 1/2 保持；仍在 bond 的非 active 成员保留核心的 blocking 规则）。
- PCR/PVID/PSC 重放使用核心当前 isolation 快照，与 `set_switched` 同一模型；QEMU C1/C2/C4/C5/P4/Q1 与合并门均 0 FAIL。

---

## 3. 构建记录

### 3.1 命令与产物

```bash
S=$R/realdevice_merge/staging/wp12
W=$R/en7581_fp_work_lag
$S/switch/tools/build_backend_module.sh -d $W -n en7581_fp
```

| 项 | 值 |
|---|---|
| 构建日志 | `$S/wp12c19u/build_backend.log`，sha256 `1e907246…`，`RESULT: OK` |
| **新 `en7581_fp.ko`** | **`5b900d15a6c4d38b86903bd75bb66cc7370cf257115282e17c1b758dcb813ce0`**，**1,355,264 B** |
| 基线 | `2b03144e…`/1,354,936 B（Boot #41 成员） |
| vermagic | `6.18.60 SMP mod_unload aarch64` |
| depends | `switch,packet_hook,phy_helper` |
| 导出的新符号 | 0（源码/ko 均无新增 EXPORT_SYMBOL） |
| 模块参数 | 与基线一致（`block_music_win`、`probe_write_enable`、`probe_radius`、`block_aclq_win`、`block_qos_win` + LAG 三项） |
| 源文件基线 | `en7581_gsw.c = 3678fccd…`（与 `git/opros_fwdfast/modules/en7581_fp_work_lag/` 一致） |
| 源文件修复 | `en7581_gsw.c = 907427d7…`（快照 `$S/wp12c19u/en7581_gsw.c.fixed`） |
| 其余源文件 | 与基线逐字节相同（仅 `en7581_main.c` 在 QEMU gate 副本中有 `_orig` 改名，属夹具，不属交付） |

### 3.2 内核树保护（每次构建后复核）

| 项 | 构建前 | 构建后 |
|---|---|---|
| `$K/Module.symvers` | `8d6da9db…` | `8d6da9db…`（脚本自证 + 手动复核） |
| `$K/arch/arm64/boot/Image.gz` | `14d27265…` | `14d27265…` |
| 备份源 | `$S/evidence/wp12f_Module.symvers_k138`（`8d6da9db…`） | 未变 |

---

## 4. QEMU 验证（S-5，自有实例，无 bonding 预载）

### 4.1 夹具

- 内核 `$K/arch/arm64/boot/Image.gz`（`14d27265…`，17210138 B）；DTB `virt-qemu-2g2c.dtb`（`7c1859f6…`）。
- 启动器 `/home/free/xg-ros/qemu-xg/wp12c19r_run.sh`（沿用）；自有 tag 目录与端口 `10226/15436/10227/10228/10229`。
- 基础 initrd：Boot #41 keep `3653b736…`/114,821,152、gate `4a18908d…`/113,539,616。
- 启动参数 `ros.insmod=/packet_hook.ko,/xt_misc.ko,/phy_helper.ko,/switch.ko,/wp12merge_gate.ko`；**两次官方 CLI 运行均从 `/proc/cmdline` 复核无 `bonding.ko` 预载**（RouterOS 首次建 bond 时自行 insmod）。
- 端口映射：QEMU 合成口 `eth2/eth3` = GSW3/4 = RouterOS `ether3/ether4`；板级对应 `lan3/lan4`。
- 寄存器观测：后端 debugfs 一次性探针 `/sys/kernel/debug/en7581_gsw/probe`；读 `0x2300/0x2400`（SSP3/4）、`0x2304/0x2404`（PCR3/4）。QEMU 中为对照基线把 SSP 预置为板级 `0x0000ffff`（仅 QEMU 假窗口写；真板禁止任何 probe 写）。

### 4.2 构建件

| 项 | sha256 | 大小 |
|---|---|---|
| 修复前 gate（keep 默认） | `3761fccf…` | 1,847,408 B |
| 修复后 gate（keep 默认，官方 CLI 用） | `36b20bfe…` | 1,847,736 B |
| 修复后 gate（teardown 默认，合并门用） | `f9a696ce…` | 1,847,752 B |
| 修复前 keep initrd | `33623b48…` | 114,829,392 B |
| 修复后 keep initrd | `ff4d24a5…` | 114,836,184 B |
| 修复后 gate initrd | `3ba9ac2c…` | 113,555,856 B |

> 修复前后 gate 均由同一 `src/en7581_gsw.c` 编译；修复前为基线 `3678fccd…`，修复后为 `907427d7…`。initrd 仅替换 `ros/wp12merge_gate.ko` 与 `ros/en7581_fp.ko`（后者在 keep/gate 夹具中不被加载，仅为成员一致性）。

### 4.3 运行矩阵

| 运行 | initrd | 目的 | 结果 |
|---|---|---|---|
| 修复前 gate | keep-unfixed | C19 自检（内核门，含新增 C19.7） | **C19 39/3**；`C19.7` 实测：other=**0x0**、离开成员3=**0x4**、最后成员4=**0x0**（want 0xc）；PCR 3/4 均 PASS `0x40` |
| 修复前 CLI mode-1 | keep-unfixed | 官方 CLI active-backup add→remove + 探针 | **DIAG**（预期失败）：释放后 `ssp3=0xffff`、**`ssp4=0xfff3`（FID1=0，DISABLED）**；PCR 0x40；flags `0x1003`；后端 `LAG group 0 disabled`；0 crash |
| 修复后 gate | gate-fixed | C19 + 合并门回归 | **PASS**：C19 **42/0**；C19.7 全 PASS（SSP FID1=`0xc` ×3、PCR `0x40` ×2）；C1 47/0、C2 11/0、C4 11/0、C5 9/0、P4 23/0、Q1 34/0；`M1=34/0 M3=12/0 M4=47/0 M5=11/0 M6=11/0 M7=9/0`；0 FAIL；仅既有 packet_hook WARN 上下文被排除 |
| 修复后 CLI mode-1 | keep-fixed | 官方 CLI active-backup add→remove + 探针 | **PASS（25/25）**：释放后 `ssp3=ssp4=0xffff`（FID1=3）、PCR 3/4=`0x40`、flags `0x1003`、bond 消失、后端 disabled 行、0 crash、仍可应答；**全程未下发任何重初始化** |
| 修复后 CLI mode-0 | keep-fixed | 官方 CLI balance-rr 回归 | **PASS（24/24）**：后端零 LAG 行（模式门静默）；释放后 `ssp3=ssp4=0xffff`、PCR `0x40`、flags `0x1003`、0 crash |

证据：`$S/wp12c19u/qemu/` 下 5 个 JSON 与 5 个串口日志；JSON 内 `regs.{pre,bonded,post}` 保留原始读值。修复前 mode-1 JSON 为 `DIAG`（2 个预期 FAIL：`post_ssp4_fid1_fwd`、`ssp_baseline_set` 初版探针日志解析缺陷；后者已在最终驱动中用读回复核修正），修复后为 `PASS`。

### 4.4 关键 A/B（同一官方 CLI 流程）

| 观察点 | 修复前 | 修复后 |
|---|---|---|
| 删除前 SSP3/4 | `0xffff/0xffff` | `0xffff/0xffff` |
| bond 活动期 SSP3/4 | `0xffff/0xffff` | `0xffff/0xffff` |
| **删除后 SSP3/4** | **`0xffff` / `0xfff3`（FID1=0）** | **`0xffff` / `0xffff`（FID1=3）** |
| 删除后 PCR3/4 matrix | `0x40` / `0x40` | `0x40` / `0x40` |
| 删除后 eth2/eth3 flags | `0x1003` / `0x1003` | `0x1003` / `0x1003` |
| 后端日志 | `LAG group 0 disabled (member 3 left); remaining member restored` | 同左（文本未改，兼容既有判读） |

该 A/B 精确复现 Boot #41：lan4 对应 GSW4，释放后其 SSP FID1 被写 0 → 端口不转发；修复后保持 3 → 独立转发语义。QEMU 无真实数据面，故以寄存器语义 + 内核 flags 作为转发恢复的代理判据；真板转发面由 Boot #42 验收。

### 4.5 复现命令（服务器侧）

```bash
S=$R/realdevice_merge/staging/wp12
python3 $S/wp12c19u/tools/wp12c19u_qemu.py gate \
  $S/wp12c19u/initrd-wp12c19u-gate-fixed.cpio wp12c19u-gate-fixed --expect-c19=42
python3 $S/wp12c19u/tools/wp12c19u_qemu.py cli1 \
  $S/wp12c19u/initrd-wp12c19u-keep-fixed.cpio wp12c19u-cli1-fixed
python3 $S/wp12c19u/tools/wp12c19u_qemu.py cli0 \
  $S/wp12c19u/initrd-wp12c19u-keep-fixed.cpio wp12c19u-cli0-fixed
# 修复前诊断（预期 DIAG）：
python3 $S/wp12c19u/tools/wp12c19u_qemu.py diag \
  $S/wp12c19u/initrd-wp12c19u-keep-unfixed.cpio wp12c19u-cli1-unfixed --diagnostic
```

gate 构建：`make -C $K M=$R/wp12c19u_qemu ARCH=arm64 CROSS_COMPILE=aarch64-openwrt-linux-musl- modules`（`gate_keep_ports` 默认 1/0 各构建一次）；initrd 由 `mkinitrd2.py` 在 Boot #41 keep/gate cpio 上单成员替换。

---

## 5. Boot #42 输入（主 agent 组装；本波不建 FIT、不碰板）

### 5.1 FIT 成员交换规范

- 起点：Boot #41 FIT `xg-md-fwdfast-p0-wp12c41-mem.itb` = **`006631497988ed200e01bad2abb9c534e27fd438e7911a37a923c54cebea8886`** / 127,489,079 B（initrd `4df645fe…`/110,252,860 B）。
- **仅替换** `ros/en7581_fp.ko`：
  - 旧：`2b03144e305af68ebfc10df7450149b02c4987ae3dd0c99296a1f67288d797e7` / 1,354,936 B
  - 新：**`5b900d15a6c4d38b86903bd75bb66cc7370cf257115282e17c1b758dcb813ce0` / 1,355,264 B**
- 其余成员保持 Boot #41：`bonding.ko=f684d450…`/1,280,216、`switch.ko=678f0e0d…`/549,336、`.mem=5a566ab8…`、内核 `14d27265…`、fdt 与 Boot #41 逐字节相同。
- initrd 成员级 diff 应为 1（仅 `ros/en7581_fp.ko`）；建议沿用 Boot #41 的 memberproof 流程。

### 5.2 板级 teardown gate 文本（Boot #42）

```
C19U teardown gate（Boot #42）
前置：G0/G1/G2 同 Boot #41；确认 en7581_fp=5b900d15…/1,355,264、bonding=f684d450…、
      switch=678f0e0d…；Module.symvers=8d6da9db…；Image.gz=14d27265…。
mode-1（无重初始化协助）：
  1) 官方 CLI：/interface bonding add name=b42-c19u mode=active-backup slaves=lan3,lan4;
     :delay 10s; /interface bonding remove [find name=b42-c19u]
  2) 串口：LAG member 3 present → LAG group 0 enabled: ports 3+4 → 释放时
     LAG group 0 disabled (member 3 left)；0 crash/wedge。
  3) 离开口转发恢复（核心判定）：测量窗口 ≥120 s 内不得下发任何 disabled=yes/no、
     端口重初始化、脚本或 scheduler；离开口 lan4 的 ping/SSH 必须自行恢复
     （与 mode-0 同型，不依赖任何协助）——即“离开成员 RESUMES forwarding”。
  4) OOB 只读：eth3/eth4 flags=0x1003、IP/路由在；debugfs 只读探针读 GSW3/4：
     SSP(0x2300/0x2400) FID1 字段=3（板基线 0x0000ffff）、PCR(0x2304/0x2404)
     matrix=仅 CPU（0x40）。禁止任何 probe 写（probe_write_enable 保持 0）。
  5) 重复轮：再执行一轮 mode-1 add→remove，且**不预置 +180 s 重初始化**
     （不创建 b42-reinit scheduler），观察窗口 ≥120 s；两轮均须无协助恢复、
     寄存器终态同上。+180 s 重初始化只在测量窗口结束后、且管理确未恢复时作为
     记录在案的清理补救；其存在/缺失必须单独记录。
mode-0 回归：默认 balance-rr 同流程；后端零 LAG 行；flags 0x1003；管理自行恢复。
清理：write-sect 0/0；/export 对 Boot #28 基线 0/0；relay 断电。
判定：mode-1 管理路径无协助恢复 + 两个离开口 SSP FID1=3 + 0 crash = PASS。
若管理未恢复但寄存器已恢复：登记为待证，区分“交换转发面”与“寄存器语义”两层。
```

---

## 6. 证据基座与官方语义引用

| 类别 | 路径/身份 | 用途 |
|---|---|---|
| 官方 5.6.3 `switch.ko` | `pon/rootfs726/lib/modules/5.6.3/drivers/net/switch.ko`，sha256 `f933371f…`，102,320 B | 冻结核心契约 |
| REA 语料 | `work/pseudocode/lib__modules__5.6.3__drivers__net__switch/`（Ghidra 12.2，index `target_sha256=f933371f…`） | `0x105700.c`（STP 翻译）、`0x105b28.c`（删除分支）、`0x104048.c`（入队） |
| 冻结核心源码 | `work/fwdfast_kmod/switch/{switch_core.c,switch_dev.c,switch_port.c,switch.h}` | 重建实现与行号 |
| 6.18.60 源码 | `$K/drivers/net/bonding/bond_main.c`、`$K/drivers/net/dsa/mt7530.h` | release 时序、STP 枚举 |
| 板级 SSP 基线 | `$S/switch/wp12am_board_silicon_evidence.md:178` | `SSP=0x0000ffff` |
| Boot #41 | `$S/board24_wp12c41/`（FIT `00663149…`、串口 `3b4ef641…`） | 缺陷现象与 D-3 结论 |

官方语义裁定：bond 删除时冻结核心只清 `port->bond` 并调用后端 `bond_add(active=0)`/`bond_flush`，**不写 SSP/PCR**；后端必须自行把离开成员恢复到独立口状态。独立口 `stp_state==0` 在核心 `switch_port_sync_stp()`/vendor `0x105700` 中的唯一含义是 **forwarding(3)**，因此本补丁采用同一翻译。

---

## 7. 豁免/证据记录（S-1 精神，R-03 模块）

- 本改动属**我方后端模块**（`en7581_fp.ko`，非厂商二进制），R-03 允许编辑；仍按 S-1 逐项留证：机制、官方 REA 函数与行号、QEMU 正/反 A/B、真板 defer。
- 未改：官方二进制、内核 Image/DTB、冻结 `switch.ko`、`bonding.ko`、`.mem`、导出 ABI、模块参数名/权限。
- 影响面仅 bond 删除路径；无新增符号、无新增结构体、无日志格式变化（既有判读脚本兼容）。
- 回退路径见 §2.3；Boot #41 FIT 仍在 `$S/board24_wp12c41/build/`，可随时换回。

---

## 8. 遗留 / 待证

| 编号 | 类型 | 内容 |
|---|---|---|
| U-1 | 待证（Boot #42） | 真板 mode-1 删除后管理口 lan4 无协助自行恢复（本波以 SSP/PCR 寄存器 + QEMU flags 为代理判据） |
| U-2 | 待证（Boot #42） | 板级只读探针读 GSW3/4 SSP=0x0000ffff、PCR matrix=0x40 的实测值 |
| U-3 | 说明 | QEMU 夹具的 gate 内嵌后端源码；生产 `en7581_fp.ko` 与 gate 同一源文件（`907427d7…`）构建，未做“生产 ko 精确二进制”QEMU 重放（沿用 C19T 方法学） |
| U-4 | 说明 | 修复前 gate 运行中 `ssp_baseline_set` 因初版探针只保留最后一条 dmesg 而误报；最终驱动改为读回复核，不影响任何结论 |
| U-5 | 待证（低风险） | 多 isolation 组的复杂拓扑下，per-port 重放沿用的 group-1 快照语义与冻结核心 `set_switched` 一致；本板实测为单组/独立口 |

---

## 9. 交付物与哈希

| 项 | 路径 | sha256 |
|---|---|---|
| 本报告 | `$S/wp12c19u/wp12c19u_bond_del_reprogram_notes.md` | 见 `SHA256SUMS.wp12c19u` |
| S-1 风格补丁 | `$S/switch/patches/wp12c19u_bond_del_reprogram.patch` | **`ccbd0cf3…`**（65 行） |
| 新后端模块 | `$S/wp12c19u/en7581_fp.ko` | **`5b900d15…`**/1,355,264 B |
| 源码基线/修复 | `$S/wp12c19u/en7581_gsw.c.{orig,fixed}` | `3678fccd…` / `907427d7…` |
| 修复后 keep initrd | `$S/wp12c19u/initrd-wp12c19u-keep-fixed.cpio` | `ff4d24a5…`/114,836,184 B |
| 修复后 gate initrd | `$S/wp12c19u/initrd-wp12c19u-gate-fixed.cpio` | `3ba9ac2c…`/113,555,856 B |
| 修复前 keep initrd | `$S/wp12c19u/initrd-wp12c19u-keep-unfixed.cpio` | `33623b48…`/114,829,392 B |
| QEMU gate 模块（keep/teardown） | `$S/wp12c19u/gate_src/` | `36b20bfe…` / `f9a696ce…` |
| QEMU 驱动 | `$S/wp12c19u/tools/wp12c19u_qemu.py` | `8156db98…` |
| QEMU 结果/日志 | `$S/wp12c19u/qemu/` | `SHA256SUMS.wp12c19u` 内逐项 |
| 构建日志 | `$S/wp12c19u/build_*.log` | 同上 |
| 自校验 | `$S/wp12c19u/SHA256SUMS.wp12c19u` | `sha256sum -c` 全 OK |
