# GAP-FIX 战役记录 — 官方用户态契约审计缺口全量修复（2026-12-10）

## 0. 授权与方法论

- 用户授权原话（2026-12-10）：「将新缺口清单整理文档记录，并派发任务，把清单缺口全部修复」
- 证据基线：`userspace_contract_gap_audit_20261210.md`（sha256 `aab07f09e6a61f1914cdbfc96bc4a4aa32eed61a8ccf47e72f698cd2ac951d96`）及 `userspace_contract_gap_audit_20261210_work/`（crosscheck/gap_ledger.tsv 逐条 G01–G20；evidence/ 101 个 REA 函数；SHA256SUMS 252 条全过）。
- 修复纪律（逐缺口强制）：
  1. **S-7 五步**：REA 伪代码 → 恢复源码 → QEMU 冒烟 → 板级复核 → 入库提交（不推送，R-09）。
  2. **G01 属冻结模块（packet_hook）修订**：S-1 程序（逐处 REA 证据 + 豁免条目 理由/影响面/验证 + 独立可回退 patch）。
  3. 内核 CONFIG 变更走 R-02 必要并集（只加缺口所需项），集中到 W-INTEG 一次 bump（预计 kernel #150）。
  4. 板级验证单飞（R-06），由 W-INTEG 统一编排（Boot #71 起按域分批）；RAM-only（S-6）。
  5. 每波 R-08 镜像同步；每波 SHA256SUMS；失败/负结果照留（R-10）。
  6. 审计待证项（net 侧 sch_pcq/sch_sfq 引用函数地址）由 W-G34 闭合。

## 1. 缺口总表（G01–G20；详情/证据见审计报告与 gap_ledger.tsv）

| ID | 严重度 | 缺口 | 触发面 | 修复类型 | 波次 |
|---|---|---|---|---|---|
| G01 | 高 | packet_hook **tunnel 管理器**（0x89f1 添加/0x89f2 删除/0x89f3 修改；`tunnel_init@0x1230a0`/`tunnel_manag_ioctl@0x10d020`/0x58 描述符） | GRE/GRE6/IPIP/IPIPV6/EOIP/EOIPV6/6TO4 七种隧道 add（7 条 DIFF 真根因） | 冻结模块 S-1 修订 | W-G01 |
| G02 | 中高 | appmark.ko（/dev/appmark + 8 ioctl + xt match "appmark"，写 nf_conntrack app id） | apptraffic/resolver（均 live）应用识别；/app 防火墙 | 模块恢复 | W-G02 |
| G03 | 中 | sch_pcq.ko（kind=pcq；net 显式 insmod `net/sched/sch_pcq.ko`） | queue=pcq-download-default 等 | 模块恢复（vendor） | W-G34 |
| G04 | 中 | sfq / red / mq-pfifo（NET_SCH_SFQ/RED/MULTIQ not set） | wireless/hotspot/synchronous/multi-queue 队列 | config-only（mainline） | W-G34 |
| G05 | 中 | proto_agr.ko + sch_agr.ko（packet packing；discover 按 /nova/store/ppacker 加载） | packet packing | 模块恢复（vendor） | W-G05 |
| G06 | 中 | xt_REDIRECT | NAT action=redirect | config-only（mainline，待核） | W-NF |
| G07 | 中 | xt_NETMAP | NAT action=netmap | config-only（mainline，待核） | W-NF |
| G08 | 中 | ipt_SAME | NAT action=same | 恢复判定（可能 vendor/古件） | W-NF |
| G09 | 中低 | xt_tarpit | firewall tarpit 属性 | 恢复判定（可能 vendor） | W-NF |
| G10 | 中 | xt_layer7 | layer7-protocol 规则 | 模块恢复（vendor） | W-G10 |
| G11 | 低 | xt_tls | tls-host | 恢复判定 + net 用法待证 | W-NF |
| G12 | 中低 | xt_connbytes | firewall connbytes | config-only（mainline，待核） | W-NF |
| G13 | 中低 | xt_statistic | firewall statistic | config-only（mainline，待核） | W-NF |
| G14 | 中低 | xt_string | firewall string | config-only（mainline，待核） | W-NF |
| G15 | 中 | conntrack helpers（ftp/sip/h323/rtsp/irc/pptp/tftp） | /ip firewall service-port | config-only（mainline，待核） | W-NF |
| G16 | 中低 | pptp.ko + sstp.ko（initrd 无；最小 add 已 PASS，流量待复核） | PPTP/SSTP 数据面 | 模块恢复（vendor） | W-G16 |
| G17 | 低 | /proc/net/arpn provider | /ip arp 细节 | provider 恢复 | W-PROV |
| G18 | 低 | /sys/kernel/boot_part_size | /system resource | provider 恢复 | W-PROV |
| G19 | 低 | written_sectors 计数 | mtd 写计数 | provider 恢复 | W-PROV |
| G20 | 低 | ros_*prbs | PRBS 诊断 | provider 恢复 | W-PROV |

## 2. 派发批次

- **批次 1（立即并发）**：W-G01、W-G02、W-G34、W-G05 —— 恢复类重波（REA + 源码 + 构建 + QEMU 冒烟）。
- **批次 2（批次 1 返回后派发）**：W-NF（G06–G09/G11–G15）、W-G10、W-G16、W-PROV。
- **批次 3（依赖 1/2 全部完成）**：**W-INTEG** —— 内核 config 并集 bump + 全模块构建 + 合并 initrd + QEMU 全回归 + 板级 Boot 单飞分批 + results.jsonl/板账 + 分批提交（不推送）。

## 3. 验收口径

- 逐缺口：官方行为（REA 函数号 + 证据路径）↔ 我方恢复行为一致；模块构建哈希；QEMU 冒烟；W-INTEG 板级证据；results.jsonl 新行（ID 族 `XG040G-GAPFIX-Gxx`）；G01 另附 S-1 豁免条目。
- 终态：G01–G20 全部 PASS 或带诚实 PARTIAL（凭据/用户类挂账）；审计 9 条 DIFF 中 7 条（G01 域）应翻绿。

## 4. 与在飞工作面的关系

- WinBox W16-B（A/B 形态 + gpon 值）等用户拍板后另派；其板级行程与本战役 Boot 序列单飞协调。
- IGMP 0x73 已闭环（Boot #70 PASS；B2–B5 待用户建桥复跑；已 commit 未推送）。
- 板卡现 RUNNING Boot #70；GAP-FIX 板级验证从 Boot #71 起。

---

## 5. 战役闭环（W-INTEG 集成，2026-12-10）

- W-INTEG 完成并闭环：内核 #150、全模块重建、initrd/FIT #74、QEMU 全回归、板级 Boot #74/#75、账本与三仓提交（未推送，R-09）。
- 内核 #150：`#149 源码 + 0007–0010 + R-02 配置并集`；`Image.gz d1c0de6a…`、`vmlinux 45e45251…`、`Module.symvers d2af9a22…`（0-diff）、banner `#150`。
  - **acct 默认值 REA 裁决 = 1**：官方 `nf_conntrack_acct_pernet_init@0x66dec0` 读 `0xa0ec14=0x01` 写入 `net->ct.sysctl_acct`（net+0xcc8），已按 R-01 镜像。
  - **ABI 发现**：`NF_CONNTRACK_PPTP=m` select `NF_CT_PROTO_GRE=y` → `sizeof(netns_ct)` 128→152 B、`offsetof(struct net,gen)` 3032→3056；#149 时代 OOT 模块全部失效，本波已全量重建。
- 模块：34 OOT + 17 ebtables 家族 + 4 PON 外部重建 + 66 in-tree 替换；全部 0 unknown-symbol；板级 `/proc/modules`=64，60 个加载别名全部 insmod。
- 加载表：compat_init 256 B + U-Boot `CONFIG_SYS_CBSIZE=1024` 双约束下改为无扩展名数字别名 `/1…/60`（early 118 B / late 111 B，bootargs 892 B，setenv 910 B<1024）。
- QEMU（自有实例，已清理）：**24 PASS / 0 FAIL / 1 PENDING-CREDENTIALS**（官方 CLI 隧道门；无 `QEMU_ROS_PASSWORD`）。
- 板级（RAM-only，单飞，xg_boot.sh）：**Boot #74** 功能/机器门全绿（banner #150、64 模块、PON 三标记、0 crash），但脚本 26 模块死阈值误报 FAIL；**Boot #75** 同 FIT、`--expect-modules 64`，脚本判定 **PASS**；板卡 RUNNING Boot #75。`write-sect` 与官方 CLI/WinBox 业务门 PENDING-CREDENTIALS。
- 逐缺口：**G01–G20 全部 PASS**（模块/QEMU/板级机器门），业务级 CLI/WinBox 行按凭据如实挂账。
- 闭环报告：`gapfix_integ_20261210.md` sha256 `514faa30ae87de3a993e8e5511d3890e5959c0a14a5e77af2014c68847d67140`（350 行）。
- 证据：`opros_build/docs/board/reports/board74_gapfix_20261210/`；`results.jsonl` 追加 6 行（`XG040G-GAPFIX-*`）。
- 提交：`opros_dev`、`opros_fwdfast`、`opros_build` 三仓提交（commit id 见各仓 git log，提交信息前缀 `gapfix: W-INTEG`），未 push。
