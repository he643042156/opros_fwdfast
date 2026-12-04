# wp12n 真机回归 + P-42 fd 级 kprobe 闭环 — 板上执行报告

- 板卡：Nokia XG-040G-MD（Airoha EN7581），管理口 lan4 = **192.168.50.136/24**
- 镜像：RouterOS 7.26beta7 / 内核 **6.18.60 #140**（`#140 SMP Wed Dec 2 03:41:53 CST 2026`）
- ITB：`xg-md-fwdfast-p0-wp12n.itb` **469e9e66…** / 127,324,527 B
- 载体：`ppp_generic.ko` **8d580091571923bb89cbd9ab0d2e336f3a6b9e060a80cb44c72fdd3ebdbbfaa5** / 556,784 B
  （= wp12i T2a 懒注册 + wp12n stats `reg_state` 守卫）
- 纪律：RAM-only；`write-sect` 始终 0/0；未 `saveenv`/写 NAND；断电 ≥31 s；
  单飞锁持有至收尾
- 证据树：`$S/board16_wp12n/`（`00_preflight`、`10_boot_verify`、`30_pppoe`、
  `40_server`、`90_cleanup`、`logs`、`tools`）

## 0. 总判

| 门 | 结果 | 说明 |
|---|---|---|
| **G1 启动验收** | **PASS（12/12）** | Boot #25 修正判据后全通过 |
| **G2 client happy path** | **PASS** | Boot #22：双向 ping 5/5、字节计数增长 |
| **G3 A 组（T3 负向）** | **PASS** | Boot #23：peer `PAP AuthNak` + provider 退化 + `ppp_release=0` |
| **G3 B 组（已建立 client 移除）** | **PASS** | Boot #25：`file_close_fd` → `pppoe_release`(+9 µs) → `ppp_unregister_channel`(+6 µs) → `ppp_disconnect_channel`(+4 µs) |
| **G3 C 组（fd 退役）** | **不证伪（候选 1 成立）** | unit fd close = 0、`ppp_release` = 0；证伪分支未出现 |
| **G4 server 角色** | **PASS** | Boot #23 G4c：SNPMODE→register **Δ=8 µs**，首帧 +1.30 s |
| **P-42** | **CONFIRMED（候选 1）** | 见 §3，两次独立启动一致 |
| **wp12n 真机** | **PASS** | 全程 0 panic/Oops；`write-sect` 0/0 |

## 1. 启动与身份（G1）

Boot #25（干净实例）12 项全 PASS（`10_boot_verify/b25_verify_result.json`）：

- `#140` banner；串口 0 `Unable to handle` / `Kernel panic` / `Oops` / `BUG:` /
  `Out of memory` / `ppp_receive_nonmp_frame`
- `ppp_generic.ko` sha256 = `8d580091…`（两处副本一致）
- imq 24 个；启动时无 `pppN` netdev；free-memory **232.7 MiB**
- `write-sect-since-reboot` / `write-sect-total` = **0 / 0**
- 加入 192.168.70.1/24 后 mgmt ping 3/3
- **模块判据修正**：`ros.insmod` 清单中的 `portinfo` 实际 `.ko` 名为
  `portinfo_eth5`；`imq`/`traffic_gen` 由官方 daemon 延迟加载。
  改为「insmod 名 + 别名 + 12 s 重试窗口」后 **19 个模块全 Live = PASS**。

> Boot #24 首轮 9/12 的两处 FAIL（`modules_18of18`、`mgmt_ping_3of3`）
> 均为判据缺陷，不是镜像缺陷；修正后复测全通过。

## 2. 数据面（G2）与服务端（G4）

**G2 client happy path（Boot #22）**：会话建立、实际地址 **10.70.0.102/32**；
板→peer ping **5/5**（avg 885 µs）；peer→板 ping **5/5**（avg 942 µs）；
`ppp0` `rx_bytes 30 → 310`、`tx_packets 9 → 14`；`fp_dump` handlers=16。

**G4 server 角色（Boot #23 G4c，决定性）**：官方 `pppoe-server` + 专用 profile
（local 10.70.0.2 / remote 10.70.0.100），`addr=10.70.0.100` 达成。kprobe 时序：

```
first SNPMODE          2255.907312
register_netdevice     2255.907320   (+8 µs)
first inbound frame    2257.206607   (+1.30 s)
```

**官方 server 只在 NCP-up 发 SNPMODE，且 T2a 懒注册在其后 8 µs 完成注册**
——与 wp12o REA 结论一致，server 角色下 wp12n 亦成立。
计数：`ppp_ioctl=11`、`register_netdevice=1`、`ppp_release=0`、
`pppoe_rcv_core=15`、`ppp_input=15`、`nonmp=0`。

**未覆盖**：真机 IPCP 总在任何 IP 帧之前完成，故 **reg_state=0 守卫窗口在真机
未被触发**（QEMU probe 构建已实证其安全性）。

## 3. P-42 fd 级 kprobe 闭环（核心）

### 3.1 活体楔死签名（Boot #24，`30_pppoe/w24_live_spin_signature.json`）

官方 CLI remove 已建立 client 后，provider daemon（pid 1276）：

| 观测 | 数值 | 判读 |
|---|---|---|
| `/proc/1276/stat` 3.2 s | `stime +281`、`utime +22` tick；state **R**；1 线程 | 93% 内核态自旋 |
| `sys_enter`（pid 过滤）1.0 s | **21,216 次**，NR **175 = `ppoll`**，参数 `(2, …, 0, 8, …)` | 紧忙等轮询 |
| `sys_exit` 0.5 s | **51,287 次全部 `NR 175 = 0`** | 超时、零 fd 就绪、立即重 arm |
| `kprobe ppp_poll` 2.0 s | **0 命中** | unit fd **不在** poll 集合 |
| 阳性对照 `kprobe do_sys_poll` 1.0 s | **62 命中** | 探针机制有效，上项 0 为真实测量 |
| `kprobe ppp_release` 2.0 s | **0 命中** | 楔死期无 release |
| fd 8 / 11 | `/ros/dev/ppp` 全程保留 | unit fd 不退役 |

**结论**：事件循环紧忙等 `ppoll` 且 unit fd 从不进入 poll 集合 →
unit fd 永不 read/close → `ppp_release` 永不发生 → fd 永留。
候选 1 的**用户态半环成立**；证伪分支（close(unit fd) 且随后 release）未出现。

### 3.2 B 组移除链（Boot #25，`30_pppoe/p2b25_verdict.json`）

官方 CLI 移除**已建立**的 client 后，kprobe 时间戳（同一 daemon pid 1291）：

```
405.364476  file_close_fd        fd=10      (原 socket:[3056])
405.364485  pppoe_release                    (+9 µs)
405.364491  ppp_unregister_channel           (+6 µs)
405.364495  ppp_disconnect_channel           (+4 µs)
```

全链 **19 µs** 完成；**socket fd 退役、unit fd（8/11）保留**。

> 判据修正：按 fd 号比对新旧快照会误判为「未退役」，因为 fd 10 关闭后
> 号码被 `/ros/dev/log244` 复用。以 kprobe 为准。

### 3.3 C 组（同窗口）

`file_close_fd` 共 2 次（fd 10 = 会话 socket、fd 13 不在任何快照）；
**unit fd close = 0**、**`ppp_release` = 0** → **不证伪**。
`do_sys_poll`/`ksys_read` 在窗口内均可解释（握手期 `ppp_poll` 14 次）。

### 3.4 生命周期缺陷稳定复现

XG040G-PPP-LIFECYCLE-001 在 **Boot #24 与 #25 两次独立启动**上复现：
remove 后 daemon R 态自旋、`/ppp active print` 超时（#24：26.19 s；
#25：**51.23 s**）、残留 `pppN`、unit fd 不退役。**T2a 不是该楔死的修复**。

## 4. 事故与 harness 缺陷（如实记录）

| 项 | 性质 | 处置 |
|---|---|---|
| **Boot #23 OOM** | **我方 harness 缺陷**：写 `buffer_size_kb=20480`（≈80 MB）在 ~90 MB free 的板子上触发 **44 次 oom-killer、42 次击杀** | 立即 `enable=0 / tracing_on=0 / buffer_size_kb=1408` 恢复；**无 panic/Oops、`write-sect` 仍 0/0**；后续脚本禁止写 `buffer_size_kb` |
| Boot #24 探针全 0 | harness：tracefs 未挂载 + `dbgsh` 多行截断 | 修正后 Boot #25 探针正常 |
| Boot #24 G1 两项 FAIL | 判据缺陷（模块名/拓扑） | 已修正，Boot #25 12/12 |
| Boot #25 首次启动 `prompt=0` | 我方 `setsid cat /dev/ttyACM1` 抢占串口 | 停采集器后重跑成功 |
| Boot #23 G4 首轮解析 | RouterOS `print detail` 省略默认值 | 记录为解析假信号，以会话存在为准 |

## 5. 收尾（`90_cleanup/b25_closeout.json`，9/9 PASS）

- 非 PPP CLI 回归：identity / ethernet / ip settings / route / logging /
  interface 全部 <3–8 s，与基线一致
- 探针清空（`kprobe_events` 0 B、`tracing_on=0`）；拓扑与 client 移除
- `write-sect` **0 / 0**；`/export terse` 对基线 **0 增 0 删**
- dmesg 无 crash（仅已知良性 `dev_add_pack` WARN）
- 板子**断电保持**（relay `C0 01` 由 `c1 00` → `c1 10`，保持 ≥32 s）
- 凭据扫描：见 `SHA256SUMS.board16_wp12n` 同目录的扫描结果文件

## 6. 结论与遗留

1. **wp12n 真机 PASS**：G1 12/12、G2 双向 5/5、G4c server 角色 Δ=8 µs、
   全程 0 panic，`write-sect` 恒 0/0。
2. **P-42 CONFIRMED（候选 1）**：unit fd 从不进入 poll 集合、永不 close、
   `ppp_release=0`；B 组移除链完整且 socket fd 退役。
3. **XG040G-PPP-LIFECYCLE-001 保持 documented-divergence**：两次独立启动复现，
   与 Boot #19–#21 结论一致；T2a 不修复该楔死。
4. **遗留**：真机未覆盖 reg_state=0 守卫窗口（需对端非官方行为）；
   `imq`/`traffic_gen` 延迟加载需重试窗口。
