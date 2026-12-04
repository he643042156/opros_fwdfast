# wp12m — CHR 官方配对差分实验（里程碑 3b）交付

- 日期：2026-12-02（服务器本地 CST；证据时间为 UTC）
- 角色：QEMU 里程碑 3b——**CHR 官方配对差分**（官方 7.26beta7 arm64 CHR
  用户态 + 官方镜像内 5.6.3 内核），对 `XG040G-PPP-LIFECYCLE-001` 做
  Phase 1 / Phase 2 两相位差分（错误口令 PAP AuthNak / 官方 CLI 移除已建立
  client），并修复 wp12m 首轮出现的 **rc=5 假 HEALTHY** 判定缺陷。
- 范围：**仅服务器端**（ax3lab）。未上板、未 git、未写 `/srv/tftp`
  （504/504 path|size|mtime 逐行相同，见 §9）、未重建内核/模块；CHR 镜像
  `snapshot=on` 只读，全部 guest 状态 RAM-only。
- 运行目录（权威）：`/home/free/xg-ros/qemu-xg/m3b/`。
- 一句话结论：**CHR 官方配对在两相位均判 HEALTHY**——Phase 1 的 PAP
  AuthNak 触发后 provider CLI 未出现任何楔死/降级；Phase 2 官方 remove 后
  CLI 正常，且不存在 #140 内核上观测到的 `active`/`export` 楔死签名。即
  `XG040G-PPP-LIFECYCLE-001` 的两相位楔死在 **CHR 官方配对中不可复现**，
  与里程碑 2（#140 内核 + 通用 Linux peer）的 REPRODUCED 形成对照，
  与归档 REA 的“官方用户态 × 部署 #140 内核语义”配对属性结论一致。
  wp12m 首轮的假 HEALTHY 已定位为**测试装置假象**（每命令新建 SSH 认证
  通道触发 CHR sshd 认证锁定，rc=5 len=0 被误判为“快响应”），与 PPP 触发
  无关；修复后全部判据 0 次认证失败。

---

## 0. 结论速览

| 项 | 结果 | 证据（`$M3B` = `/home/free/xg-ros/qemu-xg/m3b`） |
|---|---|---|
| 预检（selftest） | PASS（fresh admin/1 认证、identity=CHR、good 地址、bad 不存在） | `evidence/wp12m-selftest-20261202-100445/` |
| E1 基线（官方 CHR client ↔ rp-pppoe peer，PAP） | **HEALTHY**：动态地址 10.70.0.101/32，双向 ping 5/5，relay 见 PADI/PADO/PADR/PADS + AC-Name | `evidence/wp12m-e1-20261202-100446/`（16/16 PASS） |
| Phase 1（错误口令 → PAP AuthNak） | **HEALTHY**（×2 可复现）：peer AuthNak 4 次；sampler 13/13 FAST（0.03–0.04 s）；print/active/export 全 rc==0 于基线包络内；无认证失败 | `evidence/wp12m-phase1-20261202-100043/`、`evidence/wp12m-phase1-20261202-100138/` |
| Phase 2（官方 CLI remove 已建立 client） | **HEALTHY**（×2 可复现）：remove rc=0；client/地址消失；PADT；peer 记录 `LCP TermReq "administrator request"`；active/export 判别性探针全 FAST | `evidence/wp12m-phase2-20261202-100231/`、`evidence/wp12m-phase2-20261202-100310/` |
| 无触发对照（control，×2） | **HEALTHY**：13/13 FAST，verb 全过，与触发后窗口同包络 | `evidence/wp12m-control-20261202-100351/`、`evidence/wp12m-control-20261202-100418/` |
| 对归档结论含义 | 两相位楔死 **CHR 官方配对不可复现**（≠“未楔死”，CHR 观测面缺失见 §7）；与 m2 REPRODUCED 合并后支持“官方用户态 × #140 内核语义”配对属性 | §6、§7 |
| `/srv/tftp` | 零写入：504/504 path\|size\|mtime 全同，快照 sha `ef2e2d9e…` | §9 |
| 凭据 | 交付件扫描 0 命中（807 文件，user/pass/wrong 三类） | §9；`scripts/verify_no_secrets.py` |

---

## 1. 目标、约束与验收执行

目标（任务书）：在 ax3lab 上以官方 CHR 7.26beta7（arm64，UEFI QEMU，
内核为镜像自带 5.6.3）复跑 m2/e3_phase 的两相位差分，回答“官方配对
（官方内核 + 官方用户态）是否复现楔死”；同时修复首轮驱动脚本的判定缺陷
（rc=5 假阳性），使每个结论可追溯到 rc/log/REA 语料。

执行约束核对：

| 约束 | 执行情况 |
|---|---|
| 仅 ax3lab、不触板/串口/继电器/管理 CLI | 满足；全程仅 ssh 到服务器 |
| 不 git commit/push | 满足（运行目录非 git 工作流操作） |
| 不写 `/srv/tftp` | 满足；快照 504/504 相同（§9） |
| 官方产物只读 | 满足；CHR 磁盘 `snapshot=on`，zip/img 哈希未变（§9） |
| 凭据不入盘/日志/文档 | 满足；`ppp_test_secret.env` 进程内读取，全部证据过 `m2lib.redact`，扫描 0 命中（§9） |
| R-07：ARM ELF/RE 仅在服务器 | 本波无新增 ELF 分析；内核版本串取自镜像内 `p1.img`（服务器本地 `grep -a`） |

---

## 2. 环境与“CHR 可观测面”

### 2.1 环境

- CHR：`chr-7.26beta7-arm64.img`（zip sha256 `e9f2f22c6d256986b460ed4974bc6e91af172b6df552b0f911bb018b880958e0`；
  img sha256 `c814fa30498964f9c8cfa586bd01aea1b0cc0c8b753b2e8956ef923d6a4cb467`，134,217,728 B），
  QEMU UEFI（edk2 2024.02）、virtio-net、`snapshot=on`。
- 镜像内核（从 `artifacts/chr726-unpacked/p1.img` 直接提取）：
  `Linux version 5.6.3 (gitlab-runner@cicd-a13.mt.lv) (gcc version 16.2.0 (GCC)) #2 SMP Thu Nov 19 12:30:17 EET 2026`
  ——即**与部署 #140 内核同源**的官方 5.6.3 构建（m2 的 #140 即该内核，见 wp12k notes §9 哈希表）。
- 管理面：slirp hostfwd `127.0.0.1:8894` → guest sshd；串口 console 作
  bootstrap/恢复通道（`chr_console.py`）。
- WAN 面：socket netdev + 用户态 L2 relay（端口 19030/19031，
  `logs/relay.log`），PPPoE 帧级可见。
- Peer：独立 OpenWrt guest，rp-pppoe 3.11 kernel-mode + pppd 2.5.4，
  AC-Name `XG-LAB-AC`、service `xg-lab`、地址池 10.70.0.1 本地 /
  10.70.0.100–.103 远端（`-L 10.70.0.1 -R 10.70.0.100 -N 4`，
  `m2/peer_init_openwrt.sh`），require-pap。

### 2.2 CHR 上不可观测的量（与 m2/#140 的观测面差异）

CHR 镜像内无 guest Linux shell、无法从外部读 guest `/proc`、无 tracefs/
kprobes；因此 m2 的内核级签名在 CHR 上**不可测**：

- daemon pid / R 态 / Δstime / utime（§6 表中“#140 内核”列的 stime 数字
  在 CHR 上不存在对应观测）；
- fd 表（socket fd / `/ros/dev/ppp` unit fd 退役）；
- `ppp_release`、`close_fd` 等 kprobe 事件计数；
- guest 内 `/proc/net/pppoe`。

CHR 上**可观测**的等价面：RouterOS CLI（新增：单一 ControlMaster 复用
通道）、relay pcap/逐帧日志（PPPoE tag 级）、peer 串口（pppd log、
`/proc/net/pppoe`、ppp0）。wp12m 的判定全部建立在这三者上；缺失项在
每个 `result.json` 的 `instrumentation.missing` 中显式记录。

---

## 3. 首轮假阳性：根因、证据与修复

### 3.1 现象

首轮（脚本 `2d89e477…` 一代）两次 phase1 均输出 **HEALTHY**，但其
`responsiveness_samples` 全部为 `rc=5, len=0`（08:09:44 与 08:10:58 两轮，
各 6/6 样本；081058 轮 `responsiveness_after.export` 亦为 `rc=5 len=0`）。
证据保留在 `evidence/phase1-chr-20261202-080944/`、`evidence/phase1-chr-20261202-081058/`。

### 3.2 根因（两层）

1. **判定层**：旧 `resp_ok()` 只看“rc != 0 或超时”，未把 `rc=5`
   （sshpass 的 SSH 认证失败）与“CLI 正常但输出为空”区分开；`rc=5 len=0`
   耗时 ~0.3 s，被当成“快响应”，于是 HEALTHY。
2. **装置层**：旧驱动**每条 CLI 命令新建一个 TCP+认证通道**。CHR sshd 对
   短时间大量新建认证有速率锁定：锁定期间**正确口令也返回 rc=5 len=0**，
   且 `/log` 通常**不记录**。08:09:44–08:12:00 约 2 分钟内 `/log` 记录
   “user admin logged in/out from 10.0.2.2 via ssh” 登录 27 次
   （≈13 次/分钟；整段保留日志 08:03–08:52 共 128 次登录），随后即出现
   成批 rc=5——这是**测试装置自伤**，与 PPP 触发无关。

### 3.3 凭据渗漏专项核查（任务书特别要求）

对 CHR `/log` 全窗口（保留于 `evidence/wp12m-phase1-20261202-085352/`
等 6 个 `phase1_chr_log.txt`）逐行核查：

- 所有 SSH 认证失败均为 `login failure for user admin from 10.0.2.2 via ssh`
  （08:07:16 ×3、08:15:13、08:26:10、08:29:26/27 大批、08:31:13/15/17/24）；
- 另有 3 条首启本地控制台伪影 `login failure for user :put M451466_B /
  M454977_B / M458487_B via local`（08:00:53/55/59，旧版
  `chr_console.py` 分帧把 `:put` 标记当用户名送入登录所致，已修复，不再出现）；
- **不存在**任何以 PPP 用户名出现的 `login failure`（扫描 `ppp` 关键字
  0 命中）。结论：**未发现 bad client 的 user/password 渗入 CHR SSH**；
  假阳性的唯一根因是“每命令新建认证通道 → sshd 速率锁定”。

### 3.4 修复（脚本 `df530fd5…` → `94e0e478…`）

1. **传输**：全部 CLI 走单一 SSH ControlMaster（`ControlPath $M3B/run/cm-8894`，
   `ControlPersist=300`）——一次认证、复用通道；实测触发窗口 0 次认证失败。
2. **判定**：`Cli` 区分 `ok`（rc==0 且未超时）/`auth_ok`（rc==0）/
   `text_ok`（输出非空）/`good`（ok 且 text_ok）。`rc==5` 一律记
   UNKNOWN，**永不**计为 FAST/健康；`sample()` 对每个样本给出
   timeout/auth/error/empty_expected/good/empty 六类；`run()` 增加
   `want="exec"`（enable/disable/remove 合法无输出）与 `want="text"`
   （回读必须非空）两种成功语义，全部 rc==0 + 非空守卫，带重试/退避并
   逐次记录 `cli_retries`。
3. **三态判定**：`freeze_verdict` 每样本 FAST/SLOW/UNKNOWN；冻结=连续
   ≥2 个 SLOW（>max(2×基线中位, 2 s) 或超时）；一次“首试失败+复查通过”
   只记为 transport wobble → INCONCLUSIVE，绝不 WEDGED；INCONCLUSIVE
   与 WEDGED 分离，HEALTHY 需全部 rc==0 非空且在基线包络内。
4. **空表锚**：Phase 2 移除后 `/interface pppoe-client print` 合法为空
   （rc==0, len==1）；用同一次 exec 内追加 `/system identity print` 作
   存活锚（`empty_expected`），避免“空=未知”的误判（此前曾致假 WEDGED）。
5. **预检门禁**：`--selftest`（fresh admin/1 认证、identity 含 CHR、
   good 有 10.70.0.x/32、bad 不存在）+ `GOOD_SESSION_PRECONDITION`
   （rc==0 且 len>0，带重试），任一失败 → INCONCLUSIVE + 非零退出，
   绝不写 HEALTHY。
6. **凭据**：`record()`/`finish()` 在源头与序列化两处过 `m2lib.redact`；
   证据目录最终扫描 0 命中。

---

## 4. 结果（定稿批次 `final_phase_runs4.log`，脚本 sha256 `94e0e478…`）

全部 8 次运行均带同一 `script_sha256 = 94e0e47809226b0d2120e302f137a687b98522d4e3186af04fcfa32cdaec63c9`。

| 运行（UTC） | 模式 | 判定 | 证据目录 | 文件数 | result.json sha256 | 目录清单 sha256 |
|---|---|---|---|---|---|---|
| 10:00:43 | phase1 #1 | **HEALTHY** | `evidence/wp12m-phase1-20261202-100043/` | 19 | `7792f338f6cfd9eeb319bb5e4d2bf3425e19ec3ac70f51d48fdb98b9e6035efe` | `65f1274b7596107417cb7f9d24772f52d1a66d1ae2e274f9e8f0fffc7091471d` |
| 10:01:38 | phase1 #2 | **HEALTHY** | `evidence/wp12m-phase1-20261202-100138/` | 19 | `b026eecb88f69d1f05dc5913f5d150e6aff4538f80406ba919b3080cf4dd0c67` | `97fc6cfa7e5dac71981bcc3c94e1cf74227efed793a1b7ee1ef0110cab978c50` |
| 10:02:31 | phase2 #1 | **HEALTHY** | `evidence/wp12m-phase2-20261202-100231/` | 15 | `6aa3c708ce117f3232e58a08c9545176e31190e7196b5e6f187f629d16889984` | `ebd29db26dc72f124829c8ac723d7f9f77c157d07b72565ae00f82f8b9482f35` |
| 10:03:10 | phase2 #2 | **HEALTHY** | `evidence/wp12m-phase2-20261202-100310/` | 15 | `9673d9c9ae3f99cb935fc26392a9d4c37e432c864bb3bb6d86d1d9c64d06ff6a` | `36070cb03374de8cd7af1ca07e516c357e381ede7f2932fb8c50653f01f78d8a` |
| 10:03:51 | control #1 | **HEALTHY** | `evidence/wp12m-control-20261202-100351/` | 7 | `52de04d99dc8bcb2c2a5da6df9cc2f10d0254dfc886fdf22d0e937328747205b` | `b1b66f42dbd4bdd9e973714bb1bff2f92e8c3a6930bc54a3e171dfe835015676` |
| 10:04:18 | control #2 | **HEALTHY** | `evidence/wp12m-control-20261202-100418/` | 7 | `674719778d72cd17784b8b8efba4c66cd7b9c7670b71e7b78121d2392cc8979b` | `2ad58f5aa08e5ef9c10736ab85949336852846ce5480e813697c94ccb8862dbf` |
| 10:04:45 | selftest | INCONCLUSIVE（仅预检，按设计） | `evidence/wp12m-selftest-20261202-100445/` | 3 | `c345411e469bbbd574800bafdfe58974953f48f29e2dd66f612890772d2b6dc5` | `3b157361333456758fd3271551de2f912e5baa47d909f51a76d2832e7746d6e9` |
| 10:04:46 | e1 | **HEALTHY**（16/16） | `evidence/wp12m-e1-20261202-100446/` | 14 | `476b7b1fe2fbaca4550288306ecb5b50f5478ead23c03c86856e69320428131b` | `21a42d1224fb274faf2d60da33bed437cbb29dc9b02510dc835c388f270bed06` |

说明：目录清单 sha256 = 目录内 `sha256sum * | sort -k2 | sha256sum`
（即按文件名排序的逐文件哈希清单再哈希），便于整目录复核。

### 4.1 三次重复内的一致性

- phase1 两轮 `signature` 完全相等；phase2 两轮 `signature` 完全相等；
  control 两轮 `signature` 完全相等（逐字节 JSON 相等，时间戳除外）。
- 各轮 `cli_retries` 仅含 `recovered@attempt=1`（无一次重试）；
  phase2 两轮各有 1 次 `run_bad`（`phase2:restore` 的 add 命令首试 rc==0
  len==0 —— add 合法无输出但该处用了 `want="text"`，重试即成功；
  属恢复路径、非被测相位，已在 §8 列为已知噪声）。
- 早前同脚本 `df530fd5…` 批次（09:46–09:50 UTC）同样 6×HEALTHY + e1 因
  地址断言缺陷 INCONCLUSIVE（见 §3.4/§8，缺陷已修复）；两批相位签名一致，
  可作额外复现性旁证。

---

## 5. 相位签名（CHR 观测面）

### 5.1 Phase 1（PAP AuthNak 触发）

| 观测量 | 轮 #1（100043） | 轮 #2（100138） |
|---|---|---|
| peer PAP AuthNak | 4 次 `PAP AuthNak "Login incorrect"` + `LCP TermReq "Authentication failed"` | 同（4 次） |
| bad client 存在/启用 | `name="ppp-lab-bad"` 在表（`X` 标志已清） | 同 |
| 触发前基线（print/active/export） | 0.02 s / 0.02 s / 1.97 s，全 rc==0 | 0.03 / 0.02 / 1.38 s |
| 1 Hz sampler（13×1 s，触发后） | 13/13 `good`，dt 0.03–0.04 s，UNKNOWN=0，max_consec SLOW=0 | 同 |
| 触发后 verb（print/active/export） | 0.03 s / 0.02 s / 1.73 s，全 rc==0 非空 | 0.03 / 0.02 / 1.95 s |
| 重试/认证失败 | 0 | 0 |
| relay 尝试周期 | PADI 6 / PADS 6 / PADT 18；PADI 间隔 2.76→5.83 s 递增 | PADI 6 / PADS 6 / PADT 18；2.46→5.84 s |
| 清理后恢复 | print/active/export 全 rc==0（0.03/0.02/1.87 s） | 同（0.03/0.02/1.46 s） |
| **判定** | **HEALTHY** | **HEALTHY** |

### 5.2 Phase 2（官方 CLI remove）

| 观测量 | 轮 #1（100231） | 轮 #2（100310） |
|---|---|---|
| remove 返回 | rc==0, dt 0.06 s, len 0（合法无输出） | rc==0, dt 0.06 s, len 0 |
| client 表 | ppp-lab 条目消失（`client_gone=True`） | 同 |
| 动态地址 | 消失（仅剩 10.0.2.15/24 mgmt） | 同 |
| relay | PADT ×3 | PADT ×3 |
| peer | `rcvd [LCP TermReq "administrator request"]` → `Connection terminated` → `Sent PADT`；ppp0 消失 | 同 |
| 1 Hz sampler（锚定空表） | 13/13 `empty_expected`，dt 0.02–0.03 s，UNKNOWN=0 | 同 |
| 判别性 verb（active / export） | 0.02 s（len=1 空表）/ 2.12 s（425 B） | 0.02 s / 2.00 s（425 B） |
| 恢复 good client | 成功（10.70.0.100，2 s 内） | 成功（10.70.0.100） |
| **判定** | **HEALTHY** | **HEALTHY** |

### 5.3 对照（无触发）

两轮 control 均 13/13 FAST、median 0.03 s、verb 全过、无冻结——与
Phase 1/2 触发后窗口同包络，说明触发后未见任何超出常态的 CLI 降级。

---

## 6. CHR（官方配对）vs #140（m2）对比表

| 观测量 | m2 / #140 内核（wp12k，REPRODUCED） | CHR 官方配对（本波） | 说明 |
|---|---|---|---|
| **Phase 1** CLI print | **8.01 s 超时** | 0.03 s rc==0 | CHR 无楔死 |
| Phase 1 `/ppp active print` | **8.01 s 超时** | 0.02 s rc==0（空表） | 同上 |
| Phase 1 `/export terse` | **15.0 s 超时**（496 B 部分） | 1.73–1.95 s（711 B 完整） | 同上 |
| Phase 1 daemon 状态 | pid R，3 s Δstime +2106 | 不可观测 | CHR 无 guest shell |
| Phase 1 退役链（pppoe_release/ppp_unregister_channel/ppp_disconnect_channel） | 1/1/1 | 不可观测 | 无 kprobes |
| Phase 1 `ppp_release` / `close_fd` | 0 / 0 | 不可观测 | 无 kprobes |
| Phase 1 fd 退役 | unit fds 8/11 保留 | 不可观测 | 无 fd 表 |
| Phase 1 pppN 残留 | ppp0 + ppp1 | peer 侧仅见失败会话 ppp1 建立→终止（无残留检查面） | — |
| Phase 1 `/proc/net/pppoe` | good 条目保留、失败会话消失 | 不可观测（guest 内） | — |
| Phase 1 PAP AuthNak | 有 | **有（4 次）** | 触发等价 |
| **Phase 2** CLI print | 0.28 s（快） | 0.02 s（快） | 一致 |
| Phase 2 `/ppp active print` | **8.0 s 超时** | 0.02 s rc==0 | **判别项：CHR 无楔死** |
| Phase 2 `/export terse` | **15.0 s 超时**（210 B 部分） | 2.00–2.12 s（425 B 完整） | **判别项：CHR 无楔死** |
| Phase 2 remove 语义 | 同（官方 CLI） | 同（官方 CLI，rc==0 len 0） | 一致 |
| Phase 2 PADT / peer 终止 | 有 | 有（`administrator request`） | 一致 |
| Phase 2 守护进程 R 自旋 / fd 退役 | R；socket fd 退役、unit fd 保留 | 不可观测 | — |

**结论**：在 CHR 官方配对中，m2 两相位的 CLI 楔死签名（Phase 1 三 verb
全超时；Phase 2 active/export 超时而 print 快）**均未出现**；两相位的
协议层触发（AuthNak、remove→PADT→peer 终止）均正常发生。结合 m2 的
REPRODUCED，可判定：楔死是**官方 RouterOS 用户态与部署 #140 内核语义的
配对属性**，而非 CHR 用户态本身或通用 PPPoE 协议行为；与归档 REA 结论
（CONFIRM）一致，本波不构成 revise 依据。

---

## 7. CHR 上明确“不可观测”的项（判定边界）

1. 无 guest Linux shell / 无法从外部读 guest `/proc`：`/proc/net/pppoe`
   的 good/失败条目状态不可测。
2. 无 tracefs/kprobes：`ppp_release`、`close_fd`、`pppoe_release`、
   `ppp_unregister_channel`、`ppp_disconnect_channel`、`unregister_netdevice_queue`、
   `dev_set_mtu`、`ppp_ioctl` 等 m2 事件计数不可测。
3. 无 fd 表：socket fd / `/ros/dev/ppp` unit fd 退役不可测。
4. 无进程状态面：daemon pid、R 态、Δstime/utime 不可测。
5. 因此本波的 HEALTHY 仅表示“**CLI 响应面 + 协议面 + peer 面**无楔死
   签名”，不覆盖 m2 的内核退役链签名；两者合并使用，不得互相替代。
   （每个 `result.json` 的 `instrumentation.missing` 均记录该缺口。）

---

## 8. 过程记录（含失败与负结果，R-10）

| 时间（UTC） | 事件 | 处置/结论 |
|---|---|---|
| 08:09–08:12 | 首轮 phase1 假 HEALTHY（rc=5 len=0 被判快响应）；CHR `/log` 2 分钟内 27 次 SSH 登录后进入认证锁定 | 根因=每命令新建认证（§3）；证据保留于 `evidence/phase1-chr-20261202-080944/`、`evidence/phase1-chr-20261202-081058/` |
| 08:35–09:00 | 引入 ControlMaster + rc 语义 + 三态判定；phase2 一度因“空表=未知”假 WEDGED（`wp12m-phase2-20261202-090437/`、`wp12m-phase2-20261202-090522/`） | 修复：锚定 `empty_expected` + wobble 不判 WEDGED；保留为负结果 |
| 09:41–09:44 | 中间脚本批次（`13a3f39b…`）全 HEALTHY | 因注释修订重跑定稿批次，避免多哈希混用 |
| 09:46–09:50 | 定稿批次 #3（`df530fd5…`）：6×HEALTHY；e1 因把 peer 地址硬编码为 `.100`（实际池轮转 `.102`）判 INCONCLUSIVE | 修复 e1 断言为“peer ppp0 == 客户端实际地址”；同时补 `GOOD_SESSION_PRECONDITION` 显式检查 → 脚本 `94e0e478…` |
| 10:00–10:05 | **定稿批次 #4（`94e0e478…`）**：6×HEALTHY + selftest INCONCLUSIVE（设计）+ e1 HEALTHY | 本交付 §4 |
| 全程 | 12 个早期目录的 result.json 曾含凭据（`cli_retries[].cmds` 的 PPP 用户名），已就地清洗并复扫 | 807 文件扫描 0 命中；删除了临时日志与含明文 PAP 的 `logs/relay.pcap` |

已知噪声（不影响判定）：phase2 恢复路径的 add 命令使用 `want="text"`，
合法空输出触发一次重试（`run_bad` → `run_ok_after_retry`）；恢复结果
`PHASE2_GOOD_SESSION_RESTORED` 在 2 s 内成功，后续轮次 preflight 均见
good 地址在线。

---

## 9. 合规核对（凭据 / `/srv/tftp` / 产物哈希）

- **凭据扫描**：`python3 scripts/verify_no_secrets.py scripts evidence logs`
  → `scanned=807 hits=0`（扫描 user/pass/wrong 三类，不打印明文）。
- **`/srv/tftp` 零写入**：运行前后 `find /srv/tftp -type f -printf
  "%p|%s|%T@\n" | sort` 快照逐行相同（504/504），sha256 均为
  `ef2e2d9ed37eb61a53013b4b65838e2c33a070141fcf35bf921946d2554f26ff`
  （`logs/tftp_before_wp12m.txt`、`logs/tftp_after_wp12m.txt`、
  `logs/tftp_before_wp12m_sorted.txt`；本波末次复核同样相同）。
- **官方产物只读**：zip/img sha256 未变（§2.1）。
- **脚本哈希**：
  - `scripts/e1b_chr.py`：`94e0e47809226b0d2120e302f137a687b98522d4e3186af04fcfa32cdaec63c9`
  - `scripts/chr_console.py`：`d19f55b6525e30d324b6c27a8d2c7514ba38367f6574c6afca6c826e4091135d`
  - `scripts/verify_no_secrets.py`：`1f167acc7c4b8e3de68c4aec9723f418fc0ba399c409517204b1eda90ad7e9e8`
  - `scripts/run_chr.sh` / `run_chr_native.sh`：`49f64873…` / `9c1d8758…`
- **交付根清单**：`SHA256SUMS.wp12m`（notes + scripts + 全部证据文件，
  891 项），已用 `sha256sum -c` 自检通过；服务器 staging 副本与 Windows
  镜像同表校验通过。
- **Windows 镜像复核**：staging `$S/qemu/m3b/`（895 文件，含 notes/SUMS/
  scripts/evidence/logs 摘录）与
  `E:\project\ipq_router\XG-040G-MD\fwdfast\fwdfast_kmod\qemu\m3b\`
  全量逐文件 sha256 清单比对：**C locale 排序后 0 差异**
  （清单 sha256 `b7737044…`，两侧相同）。注意 Windows 侧 `sha256sum`
  以二进制模式输出 `*` 前缀，比较时已归一化；文件内容本身一致。

---

## 10. 判定与移交含义

1. **两相位在 CHR 官方配对中均 HEALTHY**：Phase 1（AuthNak）与 Phase 2
   （官方 remove）后 CLI/协议/peer 三面均无楔死签名，且两次重复签名逐字节
   一致；无触发对照同包络。
2. **假阳性已闭环**：rc=5/len=0 永不判健康；每命令新建认证→sshd 锁定的
   装置自伤已被 ControlMaster 消除（触发窗口 0 次认证失败）；未发现 PPP
   凭据渗入 SSH 的证据（`/log` 仅 admin 失败与首启 `:put` 伪影）。
3. **对归档**：CHR 官方配对的“无楔死”与 m2 #140 内核的“有楔死”合并，
   支持 `XG040G-PPP-LIFECYCLE-001` 为“官方用户态 × #140 内核语义”配对
   属性；不改变 CONFIRM 结论，不构成 revise 依据。
4. **残余风险**：
   - CHR 观测面不含 fd/kprobe/进程态，HEALTHY 不能排除仅在内核侧可见的
     退役链异常（需 #140/m2 或板级观测补充）；
   - CHR sshd 速率锁定仍可能在任何“每命令新认证”的第三方脚本下重现，
     后续工具必须复用 ControlMaster（脚本已固化）；
   - QEMU TCG 时间尺度与真机不同，CLI 绝对时延不可直接外推；
   - peer 地址池轮转（.100–.103）意味着单会话固定地址断言不可再用，
     本轮已改为“peer ppp0 == 客户端实际地址”的动态断言。
5. **本波未上板**；按 S-5，任何后续变更先在 QEMU 复验，EN7581 平台语义
   仍以真机为准。
