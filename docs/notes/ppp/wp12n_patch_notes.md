# WP12N — T2a 懒注册下 ppp 每 CPU 统计的空 tstats 修复（S-1 豁免条目）

- 状态：**已实施、已构建、QEMU 验证通过**（server 角色不再 panic，client 角色基线不回退）
- 依据：`$S/ppp/wp12m_stop_chain_rea.md` §5；`$S/ppp/wp12m_rea_evidence/06_server_mode_panic.txt` §1–§4
  （sha256 `34b7db3f4eb5bfb0e36a21edd4528bd03bd67f6a4ff1c783fe2a97b3e3d21c03`）
- 关联：T2a 补丁 `$S/kernel/wp12i_t2a_lazy_register.patch`（本缺陷来源，**未改动**）
- 独立补丁：`$S/kernel/wp12n_ppp_stats_regstate.patch`（sha256 `c4dfef8ea76488350d22b0b5fbbbd59aca45214a8bd48cd48b0e00b6b03df2a4`，140 行）
- 适用对象：内核树模块 `drivers/net/ppp/ppp_generic.c`（非冻结 kmod 清单内，按 R-03 同等证据纪律处理）

## 1. 缺陷（已确证，不再重推）

T2a 把 `register_netdev()` 从 `PPPIOCNEWUNIT` 推迟到首个 `PPPIOCSNPMODE`。6.18 的 netdev
每 CPU 统计（`dev->pcpu_stat_type = NETDEV_PCPU_STAT_TSTATS`）只在
`register_netdevice() → netdev_do_alloc_pcpu_stats()` 内分配 `dev->tstats`。因此：

- 尚未收到 SNPMODE 的 ppp 单元 `dev->tstats == NULL`；
- PPPoE **server** 角色下，RouterOS 官方 ppp 守护进程从不下发 SNPMODE，
  首个入站 IP 帧即在 `ppp_receive_nonmp_frame` 内联的
  `dev_sw_netstats_rx_add()` 解引用空指针：
  `pc : ppp_receive_nonmp_frame+0x98/0x7ec [ppp_generic]`，
  `ldr x0,[x0,#160]`（`dev->tstats`）/`ldxr`（`u64_stats_add(&tstats->rx_bytes)`）。
- 负面对照：`$Q/m2/peer/console.log`（同 #140 内核、rp-pppoe 内核态 server）。

厂商 5.6.3 无此路径：`FUN_001017b0` 用 `__alloc_percpu(4)` 把计数块放在 `ppp+0x908`，
`FUN_00100454/thunk_FUN_001003d8` 用 `__per_cpu_offset` 偏移算术更新，根本没有
`dev->tstats` 指针可空。即这是"我方 T2a × 6.18 pcpu-netstats 模型"的组合缺陷。

## 2. 修改内容（选项 A，最小且可回退）

统一判据 `ppp->dev->reg_state == NETREG_REGISTERED`——它与 `tstats` 生命周期严格一致
（`netdev_do_alloc_pcpu_stats()` 在置 `NETREG_REGISTERED` 之前运行；
`netdev_do_free_pcpu_stats()` 在 `netdev_run_todo()` 置 `NETREG_UNREGISTERED` 之后运行，
见 `net/core/dev.c:11396/11427/11536/11893`），检查无竞态：

1. `ppp_get_stats64()`（`ndo_get_stats64`）：未注册时跳过 `dev_fetch_sw_netstats()`，
   避免 sock/route 在读统计时触发 NULL 解引用；
2. `ppp_send_frame()`：未注册窗口跳过 `dev_sw_netstats_tx_add()`；
3. `ppp_receive_nonmp_frame()`：未注册窗口跳过 `dev_sw_netstats_rx_add()`（**panic 点**）；
4. `ppp_get_stats()`（`SIOCGPPPSTATS`）：未注册时整段跳过 `per_cpu_ptr(ppp->dev->tstats, cpu)` 循环，
   报文计数报 0（`DEV_STATS_READ` 部分本安全，保留）。

不改 `struct ppp` 布局、不改导出符号、不改任何 `.config` 符号。

**未纳入本补丁**：厂商投递门（`ppp_generic.c:2622-2632`，厂商 `FUN_00102bc8` 在把帧交给
内核栈前先查 `dev+0x490`（reg_state）非零，为零则 `kfree_skb`）。这是独立的行为差异，
需单列 hunk/补丁与单独 REA 论证，本波不折叠。

## 3. S-1 豁免条目

- **原因**：T2a（对齐官方二进制的懒注册）与 6.18 的 pcpu-netstats 模型组合出空指针 panic；
  不修则 server 角色必然崩溃。修复方式是"在统计调用点加与分配/释放严格同界的
  reg_state 判据"，属于对既有补丁的必要配套，而非新增厂商语义。
- **影响**：仅影响未注册窗口内的统计计数（窗口内不累计 ppp 每 CPU 收发字节/包数；
  窗口通常只到首个 SNPMODE，官方 server 角色则始终不注册——与其 5.6.3 行为一致：
  厂商 server 角色也不会有该 netdev 的 pcpu 统计）。数据面转发、会话建立、
  地址分配、ping 均不受影响（QEMU 已证）。
- **验证**：`$S/ppp/wp12n_qemu_evidence/`（server 角色 17/17 PASS；client 角色会话+双向 ping 通过；
  probe 证据显示 6 帧在 `reg_state=0` 窗口被安全跳过、随后 20 帧在 `reg_state=1` 正常统计）。
- **回退**：删除 `$S/kernel/wp12n_ppp_stats_regstate.patch` 对应的 4 处 hunk（`patch -R` 已实测干净），
  重编 `ppp_generic.ko` 即可；T2a 与其余 wp12 补丁不受影响。

## 4. 构建与 ABI

- 工具链：`$T/bin/aarch64-openwrt-linux-musl-`（OpenWrt GCC 14.4.0 musl，toolchain-0336f60730）
- 命令：`touch drivers/net/ppp/ppp_generic.c && make ARCH=arm64 CROSS_COMPILE=$T/bin/aarch64-openwrt-linux-musl- KBUILD_MODPOST_WARN=1 -j12 drivers/net/ppp/ppp_generic.ko`
  - 必须 `KBUILD_MODPOST_WARN=1`：单模块 modpost 缺 `slhc.ko` 的导出表，否则 `slhc_*` 报 undefined；
    该开关只降级告警，产物与正常构建一致。
  - **注意（已发生并已恢复）**：单模块 modpost 会重写 `$K/Module.symvers`（丢掉非 ppp 模块的导出行）。
    本波每次构建后都用 `$S/evidence/wp12f_Module.symvers_k138`（即期望哈希的备份）恢复，
    最终 `$K/Module.symvers` 已回到 `8d6da9db…`。后续波次务必沿用此恢复步骤。
- 产物：`ppp_generic.ko` **sha256 `8d580091571923bb89cbd9ab0d2e336f3a6b9e060a80cb44c72fdd3ebdbbfaa5`，556,784 B**
  （相对 T2a 版 `8b264fff…`/556,160 增 624 B）
- ABI：`__this_module` = **0x4c0（1216 B）**；vermagic `6.18.60 SMP mod_unload aarch64`；导出符号集不变。
- 守卫哈希（构建前后一致）：
  - `.config` `7c5050306fa792d1ba1e61dc566f210c104f33a8ad6feae6d527977f2613da98`
  - `Module.symvers` `8d6da9db5ce4ff59b5532d0db282842a2d023a1846e6c8a7a08d148c90476b7f`
  - `System.map` `6f48382a81b9666242f14174585a8ca608c80bbc496d2123aa48dcefb9ccca3d`
  - `arch/arm64/boot/Image.gz` `14d272659463982a4a84d2da1a46055e3d69b9bcdd88dd1bd61848d057e92e73`
  - `pppoe.ko`/`pppox.ko` 未触碰（哈希同 wp12i 记录）。
- 源码：`$K/drivers/net/ppp/ppp_generic.c` 现为 `497a5aa5448dd3ac6d10a02b2213c2f1ecae6af65323661a621131f8213c7f73`（T2a+WP12N）。

## 5. QEMU 验证（S-5）

harness：隔离双 guest（#140 内核 + `initrd-fp-p0-wp12n.cpio`，sha256 `de2de46b…`/110,079,148 B，
仅替换两处 `ppp_generic.ko` 成员，Δ=2×624 B），relay 19040/19041，srv SSH 9994/dbgsh 14222，
cli SSH 9894/dbgsh 13222。脚本与原始日志见 `$S/ppp/wp12n_qemu_evidence/`。

- **server 角色**（RouterOS #140 guest 跑 rp-pppoe 3.11 内核态 server；对端为官方 RouterOS
  PPPoE client）：17/17 检查 PASS（`srv-role-20261202-110558/result.json`），
  会话 `10.70.0.100/32`，双向 ping 5/5，server 串口窗口与 dmesg 均无
  `Unable to handle kernel` / `Kernel panic` / `Oops` / `ppp_receive_nonmp_frame`。
- **guard 实证（probe 构建，仅诊断）**：在 rx 统计点加临时 `pr_info` 后复测，
  `WP12N_PROBE rx_reg_state=0` 6 帧（原 panic 窗口，被安全跳过），随后 `rx_reg_state=1` 20 帧
  （正常统计）。证据：`probe/wp12n_probe_rx.log`、`probe/wp12n_probe_distribution.txt`。
  probe 后已重建干净 release 模块（哈希回到 `8d580091…`，可复现）。
- **client 角色回归**：同一 WP12N 模块作为官方 client 正常建链（`R name="ppp-lab"`、
  `10.70.0.100/32`、`/proc/net/pppoe` 有会话、`ppp0` 统计非零、双向 ping 5/5），未见回退。
- **负面对照**：`$Q/m2/peer/console.log` 的 panic 签名（同内核、同 rp-pppoe 内核态 server、无本补丁）。


### 5.1 真机验证（2026-12-02，XG-040G-MD / Airoha EN7581，#140 / 7.26beta7）

同一 `ppp_generic.ko`（`8d580091…`/556,784 B）在真机四次启动
（Boot #22–#25，RAM-only，`write-sect` 恒 0/0）上的结论：

| 项 | 结果 | 关键证据 |
|---|---|---|
| G1 启动验收（Boot #25） | **12/12 PASS** | #140 banner；串口 0 Oops/panic/OOM；模块身份 `8d580091…`；imq 24；无 ppp netdev；free 232.7 MiB；mgmt ping 3/3 |
| G2 client happy path（Boot #22） | **PASS** | `10.70.0.102/32`；双向 ping 5/5；`ppp0` rx_bytes 30→310、tx_packets 9→14 |
| G4c server 角色（Boot #23） | **PASS** | SNPMODE `2255.907312` → `register_netdevice 2255.907320`（**Δ=8 µs**）→ 首入向帧 `2257.206607`；官方 server 只在 NCP-up 发 SNPMODE，与 wp12o REA 一致 |
| 串口 panic 串 | **0** | 四次启动日志（22/23/24/25）均无 `Unable to handle kernel`、`Kernel panic`、`Oops`、`ppp_receive_nonmp_frame` |

**未覆盖项**：真机上 IPCP 总是在任何 IP 帧之前完成，因此 wp12n 的
**reg_state=0 守卫窗口在真机未被触发**（QEMU probe 构建已实证该窗口
原本 panic、补丁后安全跳过 6 帧）。若要真机覆盖，需对端在 NCP-up 前
发送 IP 帧——非官方行为，未做。

### 5.2 真机 harness 教训（写入后续脚本硬约束）

1. **禁止写 `buffer_size_kb`**。Boot #23 写 `20480`（20 MB × 4 CPU ≈ 80 MB，
   板子仅 ~90 MB free）触发 **44 次 oom-killer、42 次击杀**（首个失败栈
   `tracing_entries_write → ring_buffer_resize → __rb_allocate_pages`）。
   默认 7 KB/CPU（合计 1408–5640 KB）足够。无 panic、`write-sect` 仍 0/0。
2. **必须先挂 tracefs**。Boot #24 的 `/sys/kernel/tracing` 是空目录，
   所有探针写入静默失败、计数全 0（误报「零事件」）。脚本须
   `mount -t tracefs nodev /sys/kernel/tracing` 并校验 `kprobe_events` 可写。
3. **`dbgsh` 单行约束**。TCP-2222 compat shell 以 `echo D_BEGIN; …;
   echo D_END` 包裹，多行 `for … done` 会被截断；每条探针操作用
   单行 `;` 串联。
4. **`pppoe-client` 显式 enable**。即使 `disabled=no`，官方 CLI 仍创建为
   disabled（Boot #24 两次复现），必须 `enable` 并用
   `'X name="ppp-lab"' not in print detail` 校验。
5. **模块清单按 insmod 名 + 别名**。`portinfo` 的 `.ko` 名为
   `portinfo_eth5`；`imq`/`traffic_gen` 由官方 daemon 延迟加载，
   校验需 ~12 s 重试窗口。
6. **板子存活判据用管理口** `192.168.50.136`（22/2222）；
   测试拓扑地址 `192.168.70.1` 的 ICMP 会由网关代答，**不可**作存活判据。

## 6. 残余风险

- 未注册窗口内 ppp 单元的 pcpu 统计不累计（与厂商 server 角色实际观测一致）；
  `SIOCGPPPSTATS` 在该窗口返回 0 报文计数。若后续确需统计，应走选项 B（注册前预分配 tstats），
  但那会改变分配/释放语义，需另立 REA 论证。
- 厂商投递门（§2 末）未纳入，server 角色在未注册窗口把帧交给内核栈这一行为仍与厂商二进制有差异；
  本波 QEMU 证明该差异不导致崩溃，但若官方语义要求"未注册即丢帧"，需另立补丁。
- 本波仅 QEMU 验证；真机（EN7581）行为按 S-5 仍以真机复核为准。
