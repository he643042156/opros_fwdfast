# wp12c2 — C2 端口限速（`+0x48 set_bandwidth`）实现与验证

状态：**实现完成 + QEMU PASS + 负向对照 PASS**。真机未上板（板子 OFF/禁止）。
判据：官方二进制行为为准（R-01）；本波首轮对 `net` 的 units 判读**有误并已纠正**（见 §2）。

---

## 1. 目标与现状

- 官方 `net`（RouterOS 7.26beta7，variant 0x27 = `MediatekSwitchOps`）在端口上通过
  `SIOCDEVPRIVATE 0x89F2`（收）/`0x89F3`（发）下发速率；冻结核心 `switch_port_ioctl`
  把 payload 原样存进 `port->tx_bandwidth(+0x718)` / `port->rx_bandwidth(+0x71c)` 并回调
  `type->set_bandwidth(+0x48)`。
- 在此之前 `+0x48` 槽为 **NULL**，因此这两条 ioctl 在内核侧是**静默 no-op**。
- 本波在 `en7581_gsw.c` 实现 `en7581_gsw_set_bandwidth()`，把 tx 速率编码进 MT7531
  Scheduler 的每端口 egress 限速寄存器 `ERLCR_P(p)`，并在 init 时把全局
  `GERLCR.EGR_BC` 设为上游参考值。

## 2. 单位分析（关键；首轮错误已纠正）

### 2.1 冻结核心传入什么

`switch_port.c`：
```c
case 0x89f3: type->set_bandwidth(port, port->tx_bandwidth, sub);
             port->rx_bandwidth = sub; break;
case 0x89f2: type->set_bandwidth(port, sub, port->rx_bandwidth);
             port->tx_bandwidth = sub; break;
```
即传给后端的是**原始 u32 ioctl 字**（`sub`），没有任何内核侧换算。所以「单位」完全由
官方 `net` 决定 —— 必须 REA 求 `net`。

### 2.2 官方 `net` 实际发送的单位 = **kbit/s**

本板端口类 = `variant 0x27 → MediatekSwitchOps`（族工厂 `FUN_000927ec`，谓词
`FUN_00067f7c`；端口工厂 `FUN_00092188` → 端口虚表 **`0x1af524`**）。该表 slot 3 =
`0x8e80c`，尾跳 `0x8e740`。**直接反汇编**（`objdump -d net`，地址 0x8e760..0x8e7f0）：

```
8e76c: ldrd r0,[r7,#72]      ; port->tx (+0x48, 64-bit bps)
8e770: mov  r2,#1000         ; divisor = 1000
8e774: mov  r3,#0
8e778: bl   1866b4           ; FUN_001866b4(tx, 1000)  -> 64-bit DIVIDE
8e77c: mov  r6,r0            ; r6 = tx/1000 = kbps
...
8e78c: ldrd r0,[r7,#80]      ; port->rx (+0x50)
8e790: mov  r2,#1000
8e798: bl   1866b4           ; FUN_001866b4(rx, 1000) -> rx kbps
8e79c: mov  r4,r0
8e7b0: mov  r3,r6  ; value = tx_kbps
8e7b4: movw r2,#0x89f3        ; ioctl 0x89F3  <- tx
8e7c4: bl   29d90
8e7e0: mov  r3,r4  ; value = rx_kbps
8e7ec: movw r2,#0x89f2        ; ioctl 0x89F2  <- rx
8e7f0: bl   29d90
```

`FUN_001866b4` 尾跳 `FUN_00186700`，后者是标准的 64/64 硬件除法序列
（`LZCOUNT`+移位减法，`param_3=1000` 为除数），结果是 **rate_bps ÷ 1000 = kbit/s**。
`net` 里对应 64 位速率字段由 CLI 以 **u64 bit/s** 写入（`net` 0x6b168/0x6b194
`nv::message::get<u64>`），所以代码侧速率是 bps，**发出的 ioctl 是 kbps**。

速率码表 `DAT_001aed58`（kbps）配合 `FUN_0008d618` 只服务于 **ICPlus/Amth 端口类**
（`net` 0x8e614，其 slot 3 = `0x8e80c`→该函数只发**码值 0/4/5/6/7**）。`variant 0x27`
不选该类，故码值语义**不适用**于本板。

**交叉验证（官方 6.x 后端 ABI）**：
- `ath8327_set_bandwidth(port, tx=w1, rx=w2)`：`udiv tx/32` 或 `/80` 得寄存器值 —— 是**速率**不是码。
- `amethyst_set_bandwidth(port, tx, rx)`：把 rx 当 `{rate<<16 | rate}` 打包 —— 也是速率。
- 上游 DSA 参考 `mt753x_tc_setup_qdisc_tbf()`：`rate = rate_bytes_ps/1000*8` —— 同为速率换算。

### 2.3 硬件编码（上游参考，作用于 tx）

`mt7530.c:3298 mt753x_tc_setup_qdisc_tbf()`：
```
rate_kbps = (rate_bytes_ps/1000) << 3          // 单位换算（*8）
tick      = rate_kbps > 10000 ? 2 : 7          // 1/32ms vs 1ms
ERLCR = CIR(rate_kbps>>5) | EN(!!rate) | EXP(tick) | TBF_MODE | MANT(0xf)
rate==0 -> EN=0（关闭，对应 TC_TBF_DESTROY）
```
本实现里 `rate_bytes_ps` 取 `tx_kbps*1000`，故 `rate_kbps = (tx_kbps*1000/1000)<<3 =
tx_kbps<<3`，与参考完全一致。

**ERLCR 是 egress（出口）整形**：只有 tx 有意义；rx 字仅为 ABI 对齐接收、**不碰硬件**
（该 block 无 ingress-rate 寄存器）。这正是 §2.2 中 net 命令的语义（0x89F3 走 tx、
0x89F2 走 rx，但只有出口整形）。

## 3. 编码表（本波 QEMU 实测值，与手算一致）

| net 下发 (kbps) | 等价速率 | rate_kbps=<<3 | tick | ERLCR 值 |
|---|---|---|---|---|
| 0（关闭） | — | — | — | `0x00000000`（EN=0） |
| 1000 | 1 Mbps | 8000 | 7 | `0x00fa878f` |
| 10000 | 10 Mbps | 80000 | 2 | `0x09c4828f` |
| 100000 | 100 Mbps | 800000 | 2 | `0x61a8828f` |
| 500000 | 500 Mbps | 4000000 | 2 | `0xe848828f` |

全局 `GERLCR(0x10e0)` 低 8 位在 init 与每次限速编程时统一为 `EGR_BC_CRC_IPG_PREAMBLE=0x18`。

## 4. 实现要点（补丁文件）

`patches/wp12c2_port_rate_limit.patch`（`-p1` from `en7581_fp/`，独立、可回滚）：

1. `en7581_gsw_regs.h`：新增 `MT753X_ERLCR_P(x)=0x1040+0x100x`、`MT753X_GERLCR=0x10e0`、
   `ERLCR_CIR/EN/EXP/TBF_MODE/MANT`、`EGR_BC_*`、Scheduler 区间守卫常量
   `EN7581_GSW_SCHED_START/END=0x1000/0x16ff`，并加 `static_assert` 断言
   `ERLCR_P(0)=0x1040`、`ERLCR_P(6)=0x1640`（Scheduler 块实际跨度 0x1000-0x16ff）。
2. `en7581_gsw.c`：
   - `en7581_gsw_bw_program()`：**显式区间守卫**（`reg` 必须落在 0x1000-0x16ff 且 4 字节对齐，
     否则 `-ERANGE`，绝不依赖 `gsw_valid_off()`——后者只服务 0x89F8/0x89F9 窗口）；
     `rate_word==0` → 写 0（关闭）；否则按 §2.3 编码后写 `ERLCR_P(id)`，并顺带把
     `GERLCR.EGR_BC` 置参考值。
   - `en7581_gsw_set_bandwidth(port, tx, rx)`：取 `port->id & 7`；**CPU 口直接
     `-EOPNOTSUPP`**（无面板整形）；仅用 `tx` 编程；错误向上返回。
   - `en7581_gsw_apply_static()`：init 时一次性把 `GERLCR.EGR_BC` 设为 `0x18`
     （`en7581_gsw_init()` 经此路径，满足要求 2）。
3. `en7581_switch_ops.c`：`+0x48` 槽接入 `en7581_ops_set_bandwidth` 包装；从文件头
   的「故意留 NULL」清单移除 `set_bandwidth`。

## 5. 验证

### 5.1 构建

- 工具链：OpenWrt `aarch64-openwrt-linux-musl-gcc 14.4.0`（内核 #140 同源）。
- `make -C $K M=$W ARCH=arm64 CROSS_COMPILE=... modules`，0 error / 仅
  `MODULE_DESCRIPTION` 警告（与既有构建一致）。
- 构建后按纪律恢复 `$K/Module.symvers` 并校验：
  `sha256 = 8d6da9db5ce4ff59b5532d0db282842a2d023a1846e6c8a7a08d148c90476b7f`（**一致**）。

**新 ko sha256**：`31a83c7227f043e4488cc74920151a7806317b6521541da0f859963626d030f2`
（`en7581_fp_work_c2/en7581_fp.ko`，1,225,xxx B）。

### 5.2 QEMU（S-5 预验证）

QEMU `-M virt` 无 EN7581 GSW 窗口，故用 **QEMU-only 门控模块**（`gate/wp12c2_gate.ko`，
从一个 en7581_fp 源码副本 + gate 文件独立编出，**不进板级镜像**）：
- 用 `vzalloc(0x8000)` 造一个 RAM 后备的 GSW 窗口，填 CREV=0x7581；
- 驱动**真实**的冻结核心路径：`alloc_switchdev`+`switch_init_add_overhead`（5 个前置端口
  netdev）→ 端口 `ndo_siocdevprivate` → `switch_port_ioctl 0x89F2` → `type->set_bandwidth`
  → `en7581_gsw_set_bandwidth`；
- 读回 RAM ERLCR / GERLCR 与手算期望逐字节比对。

结果（`gate/evidence/final_kbps_gate_lines.txt`，10/10 PASS，0 Oops）：

```
CASE port=2 tx_kbps=1000   ERLCR=0x00fa878f exp=0x00fa878f PASS
CASE port=2 tx_kbps=10000  ERLCR=0x09c4828f exp=0x09c4828f PASS
CASE port=2 tx_kbps=100000 ERLCR=0x61a8828f exp=0x61a8828f PASS
CASE port=2 tx_kbps=0      ERLCR=0x00000000 exp=0x00000000 PASS   (关闭)
CASE port=2 tx_kbps=500000 ERLCR=0xe848828f exp=0xe848828f PASS
GERLCR=0x00000018 PASS
GUARD port7 ret=-34(-ERANGE) ERLCR0x1740 未被写 PASS
EDGE  port5 ret=0 ERLCR0x1540 与期望一致 PASS
CPU   port6 ret=-95(-EOPNOTSUPP) ERLCR0x1640 未被写 PASS
PASS (0 failures)
```

### 5.3 负向对照（旧 ko = no-op）

把 gate 树里的 `.set_bandwidth` 槽改回 **NULL** 重编同一 gate（复刻旧生产 ko 的槽状态），
启动结果：
```
set_bandwidth=0x0
FAIL set_bandwidth NULL
```
即没有该槽时 `net` 的 0x89F2/0x89F3 在内核侧**静默 no-op**，与「今日现状」一致；
证明本波 PASS 确实来自新实现的槽，而不是测试脚手架自身。

## 6. 与上游参考的差异 / 说明

1. **单位来源**：上游参考 `mt753x_tc_setup_qdisc_tbf()` 收的是 `rate_bytes_ps`（bytes/s）；
   本板官方 `net` 发的是 **kbps**（§2.2）。本实现把 `tx_kbps` 先还原成 bps 再走同一换算，
   因此最终 `rate_kbps = tx_kbps<<3`，与参考公式等价；差异仅在入口单位，已在代码注释写明。
2. **双字 ABI**：参考只有单向（egress TBF）；本板 ABI 带 tx/rx 两个字，本实现只用 tx。
3. **GERLCR 时机**：参考在每次 TBF 前后都写 GERLCR；本实现在 init 写一次、每次限速再写一次
   （等价，且满足要求 2）。
4. 官方 6.x/7.x 栈**没有任何模块**在 EN7581/MT7531 上实现过 `set_bandwidth`
   （`alder_eth.ko` 的 `ppe_ops_set_bandwidth` 是空函数；`mtk_eth.ko` 不注册 switch_type），
   所以本波属于**新增硬件能力启用**，不违背「对齐官方二进制」——硬件编码依据上游 DSA 驱动
   （GPL 源）+ MT7531 RM §3。
5. 风险：`0x1040/0x10e0` 在本板任何官方模块中都未被访问过；真机首次上板仍建议先做**单次读探针**
   （C8），确认不挂死后再放开写入。QEMU 只证明编码与调用链，不证明硅片行为。

## 7. 回滚

```
cd <en7581_fp 的父目录>
patch -p1 -R < $S/switch/patches/wp12c2_port_rate_limit.patch
```
或直接把 `en7581_gsw.c/.h`、`en7581_gsw_regs.h`、`en7581_switch_ops.c` 还原到备份
（`/tmp/c2_gswc.bak` 等，仅本次会话可见；长期以本补丁的反向应用为准）。
回滚后 `+0x48` 恢复 NULL，0x89F2/0x89F3 回到静默 no-op。

## 8. 自检表

| 要求 | 结果 |
|---|---|
| 1 实现 `en7581_gsw_set_bandwidth`，按官方 net units 翻译 | ✅ kbps（§2.2 反汇编证明），已纠首轮 bucket 误判 |
| 2 init 时设 GERLCR EGR_BC = 参考值 | ✅ `en7581_gsw_apply_static()` 写 `0x18` |
| 3 rate=0 视为 disable（EN=0） | ✅ 写 `ERLCR=0` |
| 4 显式 Scheduler 区间守卫（0x1000-0x16ff） | ✅ `-ERANGE`，QEMU GUARD 用例验证 |
| 5 $W 内构建；恢复并校验 symvers | ✅ 哈希一致 `8d6da9…` |
| 6 QEMU 加载无 Oops；0x89F2/0x89F3 打后端；多速率编码比对；负向对照 | ✅ 10/10 PASS + 负向 PASS |
| 交付 patch（可 -p1 可回滚） | ✅ `patches/wp12c2_port_rate_limit.patch` |
| 交付本 md + SHA256SUMS | ✅ |
| CPU 口/越界口安全 | ✅ port6 `-EOPNOTSUPP`、port7 `-ERANGE`，均不写 MMIO |

## 9. 产物哈希

见 `SHA256SUMS.wp12c2`。
