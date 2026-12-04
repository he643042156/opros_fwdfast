# P-01…P-41 开放问题登记表（2026-12-01 收口更新）

- 文档 ID：`CLI-P-REG-20261201`
- 角色：战役收口——更新 `HANDOFF 20261201_0107 §4.5` 的 P-01..P-25，并追加本会话新 finding（P-26+）
- 日期：2026-12-01（UTC）
- 平台：Nokia XG-040G-MD（Airoha EN7581 / AN7581），官方 RouterOS 7.26beta7 用户态；6.18.60 realdev 内核 #140
- 路径变量：`$S=/home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod/realdevice_merge/staging/wp12`；`$C=/home/free/xg-040g-md/fwdfast_rea/work/cli_test_726`；`$K=/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev`
- 规则：R-01/R-10；状态只按证据更新，不把“未测”写成“CLOSED”。

> **使用说明**：P-01..P-25 为 QoS 数据面引擎契约问题（来源 `qos/CONTRACT_ENGINE_726.md` §5 与旧 HANDOFF §4.5）。本会话未重开 QoS 战役，但在 Boot #5/#6/#8/#12/#21 做了 spot 回归；P 表中的 CLOSED 项按“原闭环 + 本会话未回归”保留。P-26+ 为本会话（2026-12-01 wp12d–wp12i / Boot #5–#21）新增的操作面/工程面 finding 与延后对齐项。

---

## 0. 状态统计

| 状态 | P-01..P-25 | P-26..P-41 | 合计 |
|---|---:|---:|---:|
| CLOSED | 11（P-02/03/04/05/09/15/16/17/19/20/25） | 9（P-26..P-34） | 20 |
| 部分（PARTIAL） | 3（P-10/11/12） | 0 | 3 |
| 开放（OPEN，非阻塞） | 9（P-01/06/07/08/13/21/22/23/24） | 3（P-35/36/37） | 12 |
| 延后/不适用 | 2（P-14 延后；P-18 不适用/待观察） | 4（P-38..P-41） | 6 |
| **合计** | **25** | **16** | **41** |

> 注：P-07 为“开放（可选）”；P-18 为“不适用/待观察”；均不计入阻塞项。
> P-35（诊断打印去留决策）、P-36（T2a 计数边角）、P-37（生命周期偏差）为开放；
> P-38..P-41（T2b/T2c/T2d/T1）为延后官方对齐项。

> **2026-12-02 追加注记**：本表 §0 为 2026-12-01 收口时点快照，**原值保留**。
> 此后新增 P-42（候选 1，UNPROVEN）、P-43（server 角色 stats panic，CONFIRMED，
> 修复 in progress）、P-44（CLI 驱动操作纪律，CLOSED）、P-45（CHR 官方配对差分，
> 证据项），见 §2.3；截至该日累计 45 项。P-38..P-41 的“延后”实施状态不变，
> 仅追加“非成因/不可达”的因果性注记（见 §2.2 表后注记）。

---

## 1. P-01..P-25（原登记表，本会话复核）

| ID | 内容（摘要） | 本会话后状态 | 本会话证据/说明 |
|---|---|---|---|
| P-01 | linear/fw 键 +0x00/+0x04 语义名（iif/oif） | **开放（非阻塞）** | 本会话未专项验证；QoS spot 只用既有 simple/tree 路径，不触及键语义命名 |
| P-02 | 方向 1/2 与 upload/download（LOCAL_IN/POST_ROUTING）对应 | **CLOSED** | Boot #5 G5 四象限 `pair[0]=入口/上传、pair[1]=出口/下载`（`$S/board9_wp12d/40_simple/`）；Boot #6/#12/#21 spot 未回归 |
| P-03 | attr3 nextid 生产者源字段 / mark 键 | **CLOSED** | 根因 MARK rev3 缺失；E2 后 fw 树计数增长、fw filter handle/classid 命中；Boot #4/#5 证据保留 |
| P-04 | rate 叶子 `tcm_parent`：0xffffffff vs classid | **CLOSED** | Boot #5 simple queue netlink `htb 1:`/`1:2`/`1:3` 与 parent 形态对齐；`$S/board9_wp12d/40_simple/` |
| P-05 | queue tree 用 type0 imq 还是目标接口 ifindex | **CLOSED** | Boot #5 global→imq3 `7:8`；`parent=ether3`→eth1 `5:6`；fw handle `0:5`/`0:6` |
| P-06 | 嵌套队列 attr1=0xffffffff 私有 state 可达性 | **开放** | 本会话未触及；非阻塞 |
| P-07 | `NET:0xe7718` 的 imq 模块表项（0x14B） | **开放（可选）** | 本会话未定位；不阻塞 |
| P-08 | `0x9af54` 对象类型与 `+0x20` 语义 | **开放** | 本会话未验证 |
| P-09 | 根 HTB qdisc `tcm_parent` 来源 | **CLOSED** | Boot #5 imq3 `7:0`/`7:8`、eth1 `5:0`/`5:6`、imq8 `1:0`/`1:2`/`1:3` 均与官方形态一致 |
| P-10 | `imq_setup` 4 个 feature 字段名 / `tx_queue_len` | **部分** | 6.18 字段已设置、24 设备 UP；未做 `ip -d` 逐位对照；本会话未新增 |
| P-11 | 6.18 手工续跑 POST_ROUTING 钩子可行性 | **部分** | 钩子注册且双向整形成功；后续 conntrack confirm 未显式验证；本会话未新增 |
| P-12 | `layer7seen` 在 6.18 的位域位置 | **部分** | 构建期 offset 已核对；板上 oif 计算未专项；本会话未新增 |
| P-13 | linear 的 IPv4 src/dst 特殊分支 / extension 门控 | **开放** | 只实现主路径；本会话未新增 |
| P-14 | cls_linear sysfs 组/属性名 | **延后** | 未移植（非数据面）；本会话未新增 |
| P-15 | F-1 的板上确认 | **CLOSED** | D0 + Boot #3/#4 dmesg 真实 HTB 类；本会话 #136–#140 未回归 |
| P-16 | 7.26 全局 `qdisc_pkt_len()` 是否全为 `skb->len` | **CLOSED** | Boot #5 G5 100M UDP 比值 **0.9961（上）/0.9592（下）**；与 Boot #4 相同 |
| P-17 | `total-*` 的 net 聚合公式 | **CLOSED（负结果）** | 本 compat 镜像 `total-*` 恒 0；`reset-counters-all` 只清当前计数；Boot #5/#6/#8/#12/#21 一致，未伪造 |
| P-18 | `pcq-queues` 来源 | **不适用/待观察** | 本移植叶子为 rate，预期 0；本会话未出现 pcq 路径 |
| P-19 | `reset-counters` 是否纯 net 侧 | **CLOSED** | Boot #5 G5 reset 清零后再生；Boot #11/#12/#15/#19/#21 spot 复核 |
| P-20 | 插入后 6.18 `Qdisc_ops` 绝对偏移 | **CLOSED** | static_assert `dump_stats=0x80`、`dump_stats_ext=0x88`、`enqueue_classified=0x90`；本会话未改 qdisc 代码 |
| P-21 | 无 arg 提前旁路与 vendor 内部旁路等价性 | **开放** | 未回归；本会话未新增 |
| P-22 | C2b txq 停队列再入队竞态 | **开放** | 未拥塞测试；本会话未新增 |
| P-23 | `TCA_STATS_BASIC.packets` >2^32 时 net 忽略 PKT64 | **开放（长跑）** | 未长跑；本会话未新增 |
| P-24 | `0x9af54/0x9afc8` 的 imq 设备 +0x44/+0x48 赋值时序 | **开放** | 未 trace；本会话未新增 |
| P-25 | WP11 板上 filter 实际落地状态 | **CLOSED** | Boot #4 `IPT_SO_GET_ENTRIES` 显示 MARK rev3、fw filter handle/classid、qdisc/class/netlink dump 与 tc 文本一致；Boot #5/#6/#12/#21 spot 复核 MARK rev3 |

### 1.1 本会话 QoS spot 回归记录（供 P-02/03/04/05/09/15/16/17/19/20/25 复核）

| Boot / 镜像 | 证据 | 结果 |
|---|---|---|
| #5 / #136 / wp12d | `$S/board9_wp12d/30_tree/`、`30_tree_dl_tcp/`、`40_simple/` | Tree 全局 10.23 Mbps（丢 90.0%）、下行 UDP 9.175/TCP 10.64；Simple 10M 四向 10.23/10.71/10.66/10.78；1M 1.05/1.47；100M 102.03/102.51；P-16 0.9961/0.9592 |
| #6 / #137 / wp12e | `$S/board11_wp12e/70_regress/` | simple 10M **10.23 Mbps、丢 38,472**；reset 立即 0/0、再生 2,644,974/568；MARK rev3 |
| #8 / #138 / wp12f | `$S/board12_wp12f/70_regress/` | 10.23 Mbps、丢 38,467；reset 即时 0/0（1.7 s 后 328 B 环境流量）、20M 再生 2,645,302/5,020；MARK rev3 |
| #12 / #139 / wp12g | `$S/board13_wp12g/40_regress/` | 10.23 Mbps、丢 38,467；reset 0/0；20M 再生 2,649,262/5,184；MARK rev3 |
| #21 / #140 / wp12i | `$S/board15_wp12i/` G4 | 10.23 Mbps、丢 38,465；reset 6,392,642→328 B（功能性归零）；MARK rev3 size=48 |

> **对会话摘要的更正（R-10）**：会话摘要写 “spot regressions green on Boots #6/#10/#15/#19”；按 staging 板报，QoS spot 实际出现在 **#5/#6/#8/#12/#21**（Boot #10 跑 B.3/B.2，Boot #15/#19 未跑 QoS spot）。本表以板报为准，详见收口报告“discrepancies”。

---

## 2. P-26+（本会话新增 finding）

### 2.1 操作面/工程面 finding（P-26..P-34）

| ID | 内容 | 判定/规则 | 证据 |
|---|---|---|---|
| P-26 | **快路径观测禁预载 ppp 四件**：早期 `insmod` 预载 slhc→ppp_generic→pppox→pppoe 会抑制 `ppoefp` fast-path handler 注册；官方守护进程自动加载路径正常 | **CLOSED（操作规则）**：需要观察快路径时不要预载 ppp 核心模块；预载只用于提前布探针 | Boot #19（预载，`fp_dump` 无 prio-16 handler、回包走 `ppp_input`）vs Boot #20（自动加载，`16 ppoefp_rx [pppoefp]`、consumes 5/5、`ppp_input`=0）；`$S/board15_wp12i/` |
| P-27 | **`scan` 是交互式 UI**：`/interface pppoe-client scan interface=ether3` 需要 `q` 退出，否则会话锁死/脚本挂起 | **CLOSED（操作规则）**：脚本必须驱动 `q` 或使用超时 | Boot #15 `30_pppoe/t0_scan_raw.txt`；Boot #19 T0；`$S/board14_wp12h/`、`$S/board15_wp12i/` |
| P-28 | **`/ppp active` 不列 PPPoE 客户端**：7.26 的 PPPoE client 身份以 client `R` 标志 + 动态地址判定，不能靠 `/ppp active` | **CLOSED（验收口径）** | Boot #15 [5] 注记；Boot #19 G2；`$S/board14_wp12h/wp12_board15_wp12h_report.md` §5 |
| P-29 | **6.18 无 `net:net_dev_unregister` tracepoint**：`events/net/` 无该节点；改用 `unregister_netdevice_queue` kprobe（dev_unreg）覆盖 DELLINK/排队时序 | **CLOSED（环境事实）**：探针预检必须 fail-loud；不得假设 tracepoint 存在 | Boot #17 第一次 G3 fail-loud 中止（`g3_arm_aborted_b17/`）；第二次改用 dev_unreg；`$S/board14_wp12h/` |
| P-30 | **compat shell 内联 `$var` 展开 pitfall**：命令串在写入前被 shell 展开，脚本/日志中需 quote 或 SQL 化；否则变量值被替换、证据失真 | **CLOSED（脚本规则）**：所有 `$var` 在脚本内 quote/SQL-ize；证据中不得出现明文凭据 | Boot #19/#20 修正记录；`$S/board15_wp12i/` 自检 §6 |
| P-31 | **daemon 加载后模块 payload 文件从 `/lib/modules` 消失**：`/lib/modules/6.18.60/...` 的 `.ko` 文件在 ppp 守护进程加载后可能不可见；身份必须在 G1 冷启动采集 | **CLOSED（验收规则）**：G1 采集 `ppp_generic.ko`/`pppoe.ko`/`slhc.ko`/`ppoefp.ko`/`modules.dep` 哈希；后续不得以文件缺失判失败 | Boot #19 G1 身份采集（两份 `ppp_generic.ko` `8b264fff…`）；`$S/board15_wp12i/10_boot_verify/` |
| P-32 | **`build_all.sh` 无 `make clean` 会静默复用 stale `.mod.o`**：#138 配置变更后未 clean 的重建产生 0x2C0 旧对象，看似“逐字节一致”但不可加载 | **CLOSED（构建规则）**：内核配置/`struct module` 变化后必须 clean 全量重建；`verify.sh` 必须校验 `this_module` 大小/可加载性 | `$S/kernel/wp12f_build_notes.md` §0 D7/E、§7、§15；#138 教训 |
| P-33 | **启用 TRACING 会增长 `struct module`（0x2C0→0x4C0），强制全模块集刷新**：`kernel/module/main.c:2111` 的 section-size 检查使旧模块 `-ENOEXEC` | **CLOSED（ABI 规则）**：任何改变 `struct module` 的配置项都必须触发 166 模块全量刷新 + initrd 重打包；不得只替换少数 payload | `$S/kernel/wp12f_build_notes.md` D7；`$S/kernel/wp12f_build_notes.md` §15（166 payload）；#138 `Module.symvers` 变化 |
| P-34 | **已知良性 dmesg 清单**（不得误判为回归）：`packet_hook dev_add_pack` WARN；br0 注销 `symbol_get log_message`；`mpls_fp` sysfs WARN；roscompat watchdog 启动诊断；`packet_hook: inject on nonexisting dev`（VRF 删除相关） | **CLOSED（噪声登记）**：每次验收按清单比对，新增项才判回归 | Boot #5/#8/#9/#18/#21 卫生门；`$S/board9_wp12d/`、`$S/board12_wp12f/`、`$S/board14_wp12h/`、`$S/board15_wp12i/` |

### 2.2 决策/延后项（P-35..P-41）

| ID | 内容 | 状态 | 证据/说明 |
|---|---|---|---|
| P-35 | **最终镜像保留诊断打印**：`wg_ros:`、`SW_VLAN_*`、`TODO: implement en7581_gsw_port_set_vlan_opts` + kprobes/tracefs config | **开放（决策待定）** | 保留是 lab tooling 决策；若移除 kprobe 相关 config，需再做一次全模块刷新（P-33）；详见 HANDOFF §6 |
| P-36 | **T2a `ppp_unit_count` 边角**：创建后从未 SNPMODE 即释放的单元会使计数下溢为 -1；仅影响 `ppp_exit()` 模块卸载检查，RouterOS 从不卸载 `ppp_generic` | **开放（低风险）** | `$S/kernel/wp12i_build_notes.md` §3.4；按 REA 不额外改 destroy 路径 |
| P-37 | **`XG040G-PPP-LIFECYCLE-001`**：官方 ppp 守护进程在建立失败/已建立 client 移除后 unit fd 不退役；内核无官方 lever，强制即伪造事件 | **开放（known divergence）** | `$S/ppp/wp12i_lifecycle_rea.md` §6；HANDOFF §6.A；不得伪修复 |
| P-38 | **T2b：NP_BRIDGE=6 / NUM_NP=7 / 0x31 映射 / ETH_P_802_3** | **延后（官方对齐项）** | 改变 `struct ppp` 布局，需全量重建 ppp 相关模块（含 ppoefp）；FSM 不可见（返回值丢弃、无 GNPMODE 回读） |
| P-39 | **T2c：SC_CHANGE_MSS / SC_MASK `0x0fe00fff`** | **延后（官方对齐项）** | 厂商 `FUN_00102230`；只写不读，FSM 不可见 |
| P-40 | **T2d：npmode 初值 `NPMODE_DROP`** | **延后（官方对齐项）** | GPL 5.6.3；仅数据面初值 |
| P-41 | **T1：`ppp_release` 延迟注销** | **延后（后续窗口）** | 厂商 `FUN_00101b24`；需 `ppp_release` 先发生，本窗口不可及；在退役链走通后才可能生效 |

> **2026-12-02 wp12m 注记（R-10，不改上表原值）**：stop 链 REA 已把 T2b/T2c/T2d
> 判为 **CONFIRMED 非成因（FSM 不可见）**、T1 判为 **楔死窗口内不可达**；
> “延后（官方对齐项）”的**实施状态不变**（S-1 义务仍保留）。依据
> `$S/ppp/wp12m_rea_evidence/03_error_branches.txt`（8 处返回值丢弃、0 次 GNPMODE
> 回读）、`05_vendor_vs_618_kernel_inputs.txt`（G/H 段）。详见
> `$S/campaign/wp12m_delta_20261202.md` §3、§5。

### 2.3 wp12m 追加项（P-42..P-45，2026-12-02）

> 编号接续 §2.2，**不重排、不改写** P-01..P-41。证据指针与哈希见
> `$S/campaign/wp12m_delta_20261202.md` §6；本表只给结论与最短证据。

| ID | 内容 | 状态 | 证据/说明 |
|---|---|---|---|
| P-42 | **候选 1（用户态次序）**：`close(AF_PPPOX)` 先于 FSM state 9 ⇒ `FUN_00074850` 因 `state != 9` 直接返回 ⇒ serialize 永不入队 ⇒ unit fd 永不 close ⇒ 无 `ppp_release`；socket fd 已退役 + unit fd 永久就绪 ⇒ libumsg `ThinRunner::step` 不移除出错 fd ⇒ R 自旋 | **UNPROVEN（唯一未闭环项）** | `wp12m_rea_evidence/04_stop_chain_instruction_level.txt`（`0x337c4` close 后立即 `vtable+0xc8`；`0x74888` state==9 门；`0x6cb7c` unit fd 唯一 close 点）；`03_error_branches.txt` 第 5 条（step `0x458cc` 不移除 fd）；`07_candidate_matrix.txt` 候选 6。闭环需 Boot #19 fd 级 kprobe（`ksys_read`/`close_fd`/`do_sys_poll` + `/proc/<pid>/fd` 快照）。**禁止**内核伪造 DELLINK/cmdDevRemove 或替 daemon 调 stop（R-01/R-03、PON R1/R4） |
| P-43 | **server 角色 stats panic（新登记，独立缺陷）**：`ppp_receive_nonmp_frame+0x98`（`0x3a58`）为内联 `dev_sw_netstats_rx_add` 解引用 NULL `dev->tstats`；我方 `pcpu_stat_type=TSTATS` + T2a 懒注册，而 server 角色 pppd 从不发 SNPMODE ⇒ 未注册 netdev 先收 IP 帧即 panic。厂商 5.6.3 用 `__alloc_percpu(4)`（`FUN_001017b0`）+ `__percpu_offset` 算术，无此路径 | **CONFIRMED（根因）；修复 in progress（wp12n），未验收** | `wp12m_rea_evidence/06_server_mode_panic.txt` §1–§4；`$S/qemu/wp12k_pppoe_qemu_notes.md` §2.5-3。修复规格：统计前三处（rx `ppp_generic.c` `ppp_receive_nonmp_frame`、tx `:1877`、get_stats `:3416`）判 `dev->reg_state == NETREG_REGISTERED`，独立 patch + S-1 豁免；截至 2026-12-02 18:20 CST 未见 wp12n 产物，**不得标 CLOSED** |
| P-44 | **CLI 驱动操作纪律：禁止“每命令新建 TCP+认证”**：`rc=5/len=0` = SSH 认证失败（CHR sshd 速率锁定），不是“快响应”；必须复用 ControlMaster/长连接，`rc=5` 一律 UNKNOWN，空输出须由同一次 exec 内存活锚证明为 `empty_expected` | **CLOSED（操作规则）**，类 P-26 | `$M3B/scripts/e1b_chr.py`（`94e0e478…`）ControlMaster + `Cli.ok/auth_ok/text_ok/good` + 三态 `freeze_verdict` + `GOOD_SESSION_PRECONDITION`；假阳性证据 `wp12m-phase1-chr-20261202-080944/`、`081058/`（`rc=5 len=0` 6/6）；CHR `/log` 14 条 `user admin` 失败 + 3 条首启 `:put` 伪影，**无** PPP 用户渗漏 |
| P-45 | **CHR 官方配对差分结论（证据项）**：官方 5.6.3 内核 + 官方 7.26beta7 用户态下，Phase 1（PAP AuthNak）与 Phase 2（官方 CLI remove）两相位 CLI/协议/peer 三面均 HEALTHY，楔死签名不可复现；与 m2/#140 REPRODUCED 合并支持“配对属性”结论 | **CONFIRMED（证据项），不改变 P-37** | `$S/qemu/m3b/wp12m_chr_diff_notes.md`（`45157c0b…`）§4–§6；定稿批次 e1 16/16、phase1 18/18 ×2、phase2 16/16 ×2、control 8/8 ×2，目录哈希见 delta §1.2。边界：CHR 无 fd/kprobe/进程态，HEALTHY 仅覆盖 CLI/协议/peer 面 |

---

## 3. 引用与哈希

| 对象 | SHA-256 |
|---|---|
| `$C/results.jsonl` | `48c10eff346430a666402b6f71a776c6df083ddc6c0a7b0929bf4be57beb7c50` |
| `$S/ppp/wp12i_lifecycle_rea.md` | `c955bd0fcb0b47e42b4da77ea0f7b419308481c80193d6c99da60f3f1cd4bc9f` |
| `$S/kernel/wp12i_build_notes.md` | `04e3c2502155a2a47f6cc8baf62c9a9117927aa0052750df38fa42d919feaa02` |
| `$S/kernel/wp12f_build_notes.md` | `ddc2d7fb220b232862a12ffc31aa80883302d3d2bf855e894e1e1e4130dd6980` |
| `$S/kernel/wp12h_build_notes.md` | `eb2d1a86a9b5a77c7454d3e41e88c3b9a995aa132751d5db1a529c2e9490a34a` |
| `$S/board9_wp12d/wp12_board9_wp12d_report.md` | `d49216cc41e5a7a50baa2851e2aae535bf10ae6a73f713376f25dabb7ffecfeb` |
| `$S/board11_wp12e/wp12_board11_wp12e_report.md` | `2a49455d57fc659284114947d0dfa130f3b7796bb45ea2d4e16df6205c6eb20e` |
| `$S/board12_wp12f/wp12_board12_wp12f_report.md` | `b5273892c0aa9b18510235cfd1bcbba1ff252b6fa8ca6bc1c72fcf06114c8ce1` |
| `$S/board13_wp12g/wp12_board13_wp12g_report.md` | `1f024b6b898fef78a11594fbd93508914480cbe5f3352582d4f0314569ba005c` |
| `$S/board14_wp12h/wp12_board15_wp12h_report.md` | `81288980b14283921e5408d07c1e68da28e921919e6540daf3319ee6a36d832b` |
| `$S/board15_wp12i/wp12_board19_wp12i_report.md` | `8a6d9c0e9e97c527d8a07251b0c25798417d55d72489b1706e5eb10bcbf4d92e` |

---

*本登记表由战役收口 agent 生成；P-01..P-25 的 CLOSED 状态以原战役证据为准，本会话只做 spot 复核。*
