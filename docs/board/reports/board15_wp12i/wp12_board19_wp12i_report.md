# XG-040G-MD Boot #19 报告（wp12i / 内核 #140 / T2a 懒注册；B.2-lifecycle FINAL 判别）

- 执行角色：Boot #19 板级操作子 agent（wp12i 波次；单飞锁 holder PID 1134586，已释放）。
- 镜像：`/srv/tftp/xg-md/xg-md-fwdfast-p0-wp12i.itb` — 127,314,111 B，sha256 `73e9844e8bfc11dbc5f3fb62d16de47fb8cf3c0d6e2634e77b3bdf7d9e9f52f1`（kernel #140 `14d272659463982a4a84d2da1a46055e3d69b9bcdd88dd1bd61848d057e92e73`；initrd `e4a5b7ea…`；fdt `61c47d1d…`；bootargs `3844e316…` 不变）。
- 本波共 **3 次 RAM-only 上电**（#19 主波、#20 恢复+Phase 2、#21 恢复+G4/终态）；全部 R-06：断电 **31 s**、`console_bytes_during_off=0`、未 saveenv/未写 NAND、`write-sect=0`、lan4 未做破坏性测试、串口留证、未 git。
- `$S=/home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod/realdevice_merge/staging/wp12`；证据根 `$S/board15_wp12i/`；台账 `$S/BOARD_BOOT_LEDGER.md`。
- 凭据纪律：RouterOS 登录仅进程内派生（`$S/board12_wp12f/tools/rosenv.sh`）；PPP 口令仅 `/home/free/real/wp12e/ppp_test_secret.env`（600）进程内读取；证据凭据扫描 user/pass/wrong = **0/0/0**。
- 本文件由主 agent 按 R-00 落盘子 agent 交付正文（其运行环境禁止直接写报告类 .md）。

## 1. Boot #19 结果与串口证据

**启动判定：PASS。**

- 时间线（UTC）：launch `2026-12-01T20:26:50Z`；`D0 01` 断电 **31 s**（console_bytes_during_off=0）→ `D0 00` → `AN758X>`；PHY10 workaround `mw.l 0x1fb5f01c 0x80a51840` 回读 `1fb5f01c: 00a51840`、PMSR `1fb5b208: 00000000`（port2 down）；`tftpboot 0x88000000 xg-md/xg-md-fwdfast-p0-wp12i.itb` → **`Bytes transferred = 127314111`** → `bootm`；drain 330 s 完成，driver rc=0。
- 串口：`/home/free/real/wp11/wp12i-boot19.log` — 67,412 B，sha256 `fb447e9055b14ebb6a4f909798b77fb1bd01577c133aad21ac022c98df1d669e`。
- banner（串口实测，精确匹配）：`Linux version 6.18.60 (free@ubuntu) (aarch64-openwrt-linux-musl-gcc (OpenWrt GCC 14.4.0 toolchain-0336f60730) 14.4.0, GNU ld (GNU Binutils) 2.46.1) #140 SMP Wed Dec  2 03:41:53 CST 2026`。
- 计数：`Starting kernel`×1；0 Unknown symbol / ENOEXEC / Oops / panic；1 条已知 `packet_hook dev_add_pack` WARN（3 行 Call trace）。
- 模块：**18/18 Live**；`imq: 24 devices … self-retained`；`tc` = `iproute2-7.3.0`；`write-sect-since-reboot=0`、`write-sect-total=0`。
- 身份（板侧）：`ppp_generic.ko` **两份均** `8b264ffff51068bab860aa44db11b9ce97a87733e978c3aca54c070ec9f2ecf4` / **556,160 B**；`pppoe.ko` `8fc1794d…`；`slhc.ko` `fd1f58c0…`；`ppoefp.ko` `a0c4493a…`；`modules.dep` `48cfe402…`。
- P1 冷启动早门（任何 PPP 活动前）：section-size 告警 0、`module slhc` 0、ppp 系模块未加载。
- 连通：mgmt ping 3/3、TCP 22/2222；ports monitor 5× `link-ok`；加 `192.168.70.1/24`（ether3）+ srcnat（lan4，comment tc-b19）后板↔peer 3/3、peer→ax3lab `.112` 3/3；tracefs/debugfs 挂载（只读使用）。
- G1：`$S/board15_wp12i/10_boot_verify/result.json` — **44/44 PASS**。

## 2. G2 — T2a 回归检查 + happy-path 复验

**判定：PASS（T2a 未回归会话/数据面建立）。**

| 判据 | 结果 | 证据/数字 |
|---|---|---|
| T0 `scan interface=ether3`（交互 `q` 退出） | PASS | `XG-LAB-AC`/`xg-lab` |
| 会话建立（client+实际地址） | PASS | 实际动态地址 **10.70.0.100/32**（peer log remote 同值；非硬编码） |
| ppoefp 自动加载 + refcount | PASS | `pppoe 24576 3 ppoefp`、`ppp_generic 49152 7 ppoefp,…` |
| LCP 双向 ConfReq/ConfAck | PASS | `t1_peer_log.txt` |
| PAP 成功 | PASS | `PAP peer authentication succeeded` |
| IPCP 完成并获址 | PASS | peer `remote IP address 10.70.0.100` |
| 板→peer ping 5/5、peer→板 5/5 | PASS | 计数与字节增长均有 |
| **T2a 懒注册判别** | **PASS** | 首个 PPPIOCSNPMODE `583.801582` → `register_netdev` `583.801586`（**Δ=4.0 µs**）；窗口内 register_netdev 恰 1 次且位于首个 SNPMODE 之后 |
| happy path 无 ppp_release | PASS | `ppp_release`=0、`close_fd`=0；`ksys_read`=12、`do_sys_poll`=33（pid 过滤） |
| provider 建立后响应 | PASS | `print` 0.x s、`/export terse` < 12 s |
| 凭据零泄漏 | PASS | user/pass/wrong = 0/0/0 |

- 探针 kit（FAIL-LOUD）：insmod 6.18.60 四件（slhc→ppp_generic→pppox→pppoe，SLHC_WARN=0），17 条探针全部 `ADD_RC=0`；tracefs enable 读为 `X`=mixed —— 按 per-event enable 判定，已记录。
- **快路径观察（非 G2 判据）**：Boot #19 ppoefp 已加载但 `fp_dump` 无 prio-16 handler、回包全走 `ppp_input`、`ppoefp_rx`=0。归因见 §3.1（Boot #20：**与 insmod 预载相关，非 T2a**）。

## 3. G3 — B.2-lifecycle 判别（决定性）

### 3.1 快路径异常归因（Boot #20，无预载、守护自动加载）

- ppoefp 自动加载后 `fp_dump` 含 **`16 ppoefp_rx [pppoefp]`**（Boot #19 无此条）。
- 正确 arm 后 ping 窗口：`ppoefp_rx`=89 命中、**consumes=5**、`ppp_input`=0、`pppoe_rcv`=0；双向 ping 5/5。
- 结论：**#140/T2a 在官方自动加载路径下快路径正常（5/5 消费）**；Boot #19 handler 缺失与"为提早 arm 而 insmod 预载 ppp 四件"相关，**非 T2a 回归**（操作面 finding：需要快路径观测时不要预载 ppp 核心模块）。

### 3.2 Phase 1 — T3 错误口令负向对照（Boot #19；good session 保留，新增错误口令 client）

| 观测量 | 结果 |
|---|---|
| peer 失败证据 | `PAP peer authentication failed` / AuthNak |
| provider 状态 | pid 32197：**R 态**；3 s 内 **stime +1530**、utime +85 |
| CLI 响应 | same print 5.64 s；same `/ppp active print` **14.17 s 超时**；fresh print **14.17 s 超时**；fresh `/export terse` **18.31 s 超时** |
| 事件序列（117 事件） | 首个 SNPMODE `1751.215977` → `register_netdev` `1751.215982`（失败单元 ppp1 亦由 T2a 懒注册）；4× SNPMODE（第 3 个 ret=`-EINVAL`/0x31，T2b 未实施）；**`pppoe_release`=1 → `ppp_unregister_channel`=1 → `ppp_disconnect_channel`=1**；**`close_fd`=0、`ppp_release`=0、`unregister_netdevice_queue`=0**；`dev_set_mtu`=0 |
| fd 退役 | **无**：before fds 7/11 `/ros/dev/ppp` 全部保留；失败单元新增 fds 12/14 亦保留 |
| 残留 | `/sys/class/net` 残留 **ppp0+ppp1**；`/proc/net/pppoe` 空 |
| MTU flush | 无（P0-1 已对齐） |

### 3.3 Phase 2 — 已建立 client 移除（Boot #20，官方 CLI；会话 10.70.0.101）

| 观测量 | 结果 |
|---|---|
| provider 状态 | pid 1277：**R 态**；3 s 内 **stime +578**、utime +39 |
| CLI 响应 | same/fresh print 各 0.16 s；same `/ppp active print` **14.17 s 超时**；fresh `/export terse` **18.18 s 超时**（`#error exporting "/ppp/profile" (timeout)`） |
| 事件序列（1030 事件） | `pppoe_release`=1、`ppp_unregister_channel`=1、`ppp_disconnect_channel`=1；**`close_fd`=0、`ppp_release`=0、`unregister_netdevice_queue`=0**；`ppoefp_rx`=491（本 boot 快路径活跃） |
| fd 退役 | **关键单元 fd 未退役**：fds 8/11 `/ros/dev/ppp` 保留；仅 1 个 socket fd（10）消失。首轮脚本仅以"任一 fd 消失"判 PASS，**按关键 fd 修正为未退役**；`close_fd` 探针 0 事件（pid 过滤；daemon 可能在其它线程 close，记录为观测限制） |
| 残留 | `/sys/class/net` 残留 **ppp0**；`/proc/net/pppoe` 空；pppoe-client 无残留 |

### 3.4 判定

**BOTH phases 楔死** → **XG040G-PPP-LIFECYCLE-001（documented divergence）**；**T2a 不是该生命周期楔死的修复**。T2a 只把 netdev 注册移到首个 SNPMODE（实测 Δ=4.0 µs，官方对齐正确），退役链仍停在 `stop → state 9 → close unit fd → ppp_release`；官方内核语义输入（SNPMODE/GFLAGS 返回值被丢弃、无 GNPMODE 回读、EOF/poll 一致、CHANGEMTU 已对齐）无法驱动该链，强制即伪造事件（违反 R-01/R-03、PON R1/R4）。**B.2 以 "session/data-plane PASS + lifecycle documented-divergence" 收口。**

## 4. G4 spot + hygiene（Boot #21）

- **MARK rev3**：`IPT_TARGET table=mangle idx=0 name=MARK rev=3 size=48`；mangle 规则计数 3 pkts/252 B。
- **IT-QOS-01 spot**：simple queue 10M → UDP 100M 实测 **10.23 Mbps**、dropped 38,465；reset 后 6,392,642 B → 328 B（ambient 同值，功能性归零）。
- **IT-FW-01 spot**：NAT 3/3、drop 阻断 3/3、恢复 3/3。
- 首轮 4 处 FAIL 均为解析/期望假信号（`print stats` 列格式、严格零 vs ambient 328 B）——已修正登记，功能判定 **PASS**。无 crash/NETDEV WATCHDOG/restart_task。
- **卫生终态**：`write-sect 0/0`；`/export terse` 对 Boot #21 新基线 **0 增 0 删**；dmesg 0 Oops/BUG/panic/Unknown/ENOEXEC/restart_task/port-audit；2 条已知良性 roscompat 启动诊断 + 1 条已知 `dev_add_pack` WARN；section-size/`module slhc` 告警 **0**；诊断保留；tracefs/debugfs 已卸载；凭据扫描 0/0/0。

## 5. 清理、台账与终态

- 清理：pppoe-client/ppp active/`tc-b19` address/NAT/filter/mangle/queue 全部移除；residual 检查全 PASS。
- 台账：`$S/BOARD_BOOT_LEDGER.md` 追加 **Boot #19/#20/#21** 三段与战役状态（623 行，sha256 `24af62b73c4247bb197b36f13bfcf02ff2293e6ba14bfd08ea5251cb8549ed1c`）。
- 恢复链：Phase 1 楔死 → Boot #20（串口 `fc496d50…`/86,523 B）；Phase 2 楔死 → Boot #21（串口 `ade0e3b6…`/114,230 B）。每次均 #140、TFTP 127314111、write-sect 0/0、P1 clean。
- 终态实例：**Boot #21 / 内核 #140 运行**，mgmt ping 3/3、TCP 22/2222，version 7.26beta7，无 pppoe 对象，tracefs 未挂载。
- 单飞锁：holder PID 1134586 已释放，**LOCK_FREE**（UTC 2026-12-01T21:21:55Z）。

## 6. 证据、报告与自校验

- 证据根：`$S/board15_wp12i/` — **234 文件 / 1,345,650 B**：`00_preflight`、`10_boot_verify`、`30_pppoe`、`90_cleanup`、`logs`、`tools`。
- 清单：`SHA256SUMS.board15_wp12i`，`sha256sum -c` **234/234 OK，0 失败**。
- 关键件：G1 result.json（`4f90696d…`）、G2 `g2_result.json`（`83e02c7a…`）、Phase 1（`9bcb59bf…`）、Phase 2（`32322925…`）、Boot #20 快路径（`b20_diag2_result.json` `0e7ae459…`）、终态（`finalize_b19.json` `e72d3f82…`）。
- 自校验：R-06 单飞/行为级身份/断电 ≥31 s/逐次台账/串口证据齐全；未 saveenv/未写 NAND、write-sect 0/0；lan4 未 enslave；官方用户态零改动；未 offload 虚报；未 git；凭据零泄漏。已知修正如实登记：tracefs `X`=mixed 语义、compat shell 内联 `$var` 展开（脚本内 SQL 化）、模块 payload 文件在 daemon 加载后从 `/lib/modules` 消失（身份须 G1 采集）、Phase 2 fd 退役判据修正、G4 解析假信号、recovery power-off 竞态。

## 7. 战役状态（B.2 判定分解 + 收口）

- **B.2 session/data-plane（核心）：PASS** — #140 T2a：T0/LCP 双向/PAP/IPCP（实际 10.70.0.100）、双向 5/5、字节计数；T2a 懒注册实测 Δ=4.0 µs；#140 自动加载路径快路径 5/5 消费。
- **B.2 lifecycle：documented-divergence `XG040G-PPP-LIFECYCLE-001`** — 两阶段均复现 R-spin（Δstime +1530/+578 per 3 s）、unit fd 不退役、无 `ppp_release`、pppN 残留、provider `/export` 超时；T2a 不是该楔死的修复。
- **T2a**：按厂商 REA 实施且实测生效，保留为官方对齐项（S-1 证据：`FUN_00103650`/`FUN_00101b24`/`FUN_001017b0`）；T2b/T2c/T2d/T1 仍未实施，作为独立官方对齐项保留。
- **新 finding（操作面）**：早期 insmod 预载 ppp 四件会抑制 ppoefp 快路径 handler 注册；#140 自动加载路径正常——非 T2a 回归。
- **收口波（战役记录 + P-table + handoff 重写）可以继续。**
