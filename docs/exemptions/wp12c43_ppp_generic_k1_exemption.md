# S-1 豁免条目：ppp_generic `SIOCGPPPSTATS` 响应长度 76 B → 44 B（K1）

- 波次：Boot #43 / wp12c43（2026-12-04）；模块：`ppp_generic.ko`（6.18.60，恢复模块/冻结面）
- 补丁：`$S/ppp_lifecycle/patches/K1_ppp_siocgpppstats_44b.patch`（单文件、可 `patch -R` 回退）
- 结论：**CONFIRMED 修复**。本条目按 `cls_fw` 的 R-03 忠实性例外格式登记。

## 1. 豁免理由

- 用户 2026-11-30 常设规则：冻结模块出现冲突时，一律向 RouterOS 官方 7.26beta7
  二进制对齐（R-01/R-03）。ppp_generic 属于恢复模块，本处即该规则的适用点。
- 逐处官方证据：
  1. **官方 7.26beta7 arm64 NPK `ppp_generic.ko`**（sha256 `970e0d3458c031ec76b51b666649e9f87cf9656fc8a57201cedcbdd910d0e77c`，
     44,440 B）在 `ppp_net_ioctl` 的 `SIOCGPPPSTATS` 分支执行
     `0x2ff8 mov x2,#0x2c`（44 B）后 `copy_to_user`；`ppp_get_stats` 亦只
     `memset 0x2c`。见 `$S/ppp_lifecycle/evidence2/module_compare/official_disasm.txt`
     （REA 语料 + objdump 交叉核对）。
  2. **GPL 5.6.3 源树** `/home/free/ros-work/linux-5.6.3/drivers/net/ppp/ppp_generic.c`
     使用 76 B `struct ppp_stats`；我方 6.18 移植沿用该语义，交付模块
     `8d580091…` 在 `0x37ec mov x2,#0x4c`。官方二进制与 GPL 源树在此函数上不一致，
     以官方二进制为准（G4 差异来源仍 待证，不影响修复）。
  3. **确定性 canary**：旧模块 `SIOCGPPPSTATS` 从 `ifr_data` 写入
     `[data, data+0x6b]`（76 B）；K1 后写入止于 `data+0x2b`（44 B），
     `data+0x2c..` 的 `0xAA` canary 全部存活；`SIOCGPPPCSTATS` 仍为 80 B。
     证据：`$S/ppp_lifecycle/evidence_k1/k1_qemu_verify.txt`（strict canary44）。
  4. **寄存器覆写链**：官方 ppp 守护进程 `FUN_0006dc38` 的 `ifr_data` 数据区只有
     `B+0x20..B+0x4b`（44 B）；保存的 `r4/r5/r6/LR` 位于 `B+0x4c/+0x50/+0x54/+0x58`。
     76 B 拷贝落到 `B+0x6b`，LR 槽被 `vjstat` 的 0 覆盖 → `pop {r4,r5,r6,pc}`
     弹出 PC=0 → SIGSEGV；libumsg 的 `siglongjmp` 将其放大为 ~900 次/s 常驻环。
     证据：`wp12s10_ppp_got_trigger.md` §5/§7、`wp12s10_ppp_lifecycle_wedge_rea.md` §5。
- 冻结模块编号：ppp_generic 属恢复模块（非 15 模块 verify 清单中的用户态后端）；
  本补丁为独立 diff，不夹带其他改动。

## 2. 影响面

- **仅** `ppp_net_siocdevprivate()` 的 `SIOCGPPPSTATS` 分支：`copy_to_user` 长度由
  `sizeof(struct ppp_stats)`（76 B）改为 `sizeof(struct pppstat)`（44 B）。
- 保留 76 B 局部 `struct ppp_stats stats` 与 `ppp_get_stats()` 的 76 B memset：
  - 不会引入内核栈越界（若把局部改为 44 B 而 `ppp_get_stats` 仍写 76 B 会越界）；
  - 内核内部统计语义不变（`dev->tstats` / T2a `reg_state` 守卫不变）。
- 用户态面：官方 ppp/ppp-worker 只读前 44 B（`ibytes@4, ipackets@12,
  obytes@24, opackets@32`），因此无回归；`/interface print stats` 数值连贯。
- 其他 PPP 协议/FSM/poll/channel/PPPoE 语义全部不动。

## 3. 验证

- 构建：`make -C $K ARCH=arm64 CROSS_COMPILE=aarch64-openwrt-linux-musl- modules`；
  新模块 `6f9851ace2f1bc3a6c1c304cbcb1c8f1e8c4cd65a20e991859981829695420cb` /
  556,816 B；反汇编 `0x37ec mov x2,#0x2c`，`access_ok` 边界常量同步由
  `0xffb4` 变为 `0xffd4`（76→44）；与交付 `8d580091…` 的 `.text` 逐字节比对
  仅这两处差异。`Module.symvers` 构建后已从备份恢复并复验
  `8d6da9db…`。
- QEMU（#141，S-5）：strict canary 44 B；会话建立后 T1/T10/TA 的
  `arm64_force_sig_fault` 计数 **0**（阳性对照 segv=1）；`/ppp active print`
  0.27–0.59 s；`server remove`（活会话）0.87 s；client/active/monitor/stats
  全部响应；merge gate `fail=0`。证据：
  `$S/ppp_lifecycle/evidence_k1/`。
- 板上（Boot #43，RAM-only）：见 `$S/board26_wp12c43/wp12c43_board43_report.md`；
  G1 双侧模块 sha、G2 36/36、PPPoE 生命周期门、G6 `write-sect 0/0` 与
  `/export` 0/0。
- 回退：`patch -p1 -R < K1_ppp_siocgpppstats_44b.patch`，重建
  `ppp_generic.ko`，替换 initrd 两处 6.18.60 成员（官方 5.6.3 成员不动）。
