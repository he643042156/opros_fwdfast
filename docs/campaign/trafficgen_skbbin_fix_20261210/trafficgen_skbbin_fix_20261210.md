# traffic_gen skb_bin 修复（S-1）— REA 契约、QEMU 矩阵与 Boot #81

- 日期：2026-12-10（CST）
- 波次：TRAFFICGEN-SKB-BIN（S-7 ①REA 复用→②③④⑤）
- 项目：XG-040G-MD（Airoha EN7581），官方 RouterOS 7.26beta7 用户态 + 我方内核 6.18.60 `#150 SMP Thu Dec 10 18:27:02 CST 2026`
- 镜像：FIT `xg-md-boot81-skbfix.itb` sha256 `7ba1fb1d1d3d06a90d852dcdaf782747ccc9221d21a2b4c663a21f5298c08a65`（124,903,655 B；基底 = boot #74 FIT 的同一 Image.gz-150/dtb + 只换 initrd 内 2 个模块成员）
- 板卡：Boot #81 **PASS**；终态 **RUNNING Boot #81**
- 规则：R-01（REA-first/官方二进制为准）、R-03/S-1（冻结模块证据+豁免+可回退）、R-05（PON R1–R10）、R-06（单飞）、R-07（服务器端 REA）、R-09（不推送）、R-10、S-5（QEMU 先验）、S-7（五步流水线）
- 交付语言：中文（S-2）

---

## 0. 结论摘要

| 项 | 判定 | 关键证据 |
|---|---|---|
| skb_bin 官方契约（REA） | **已确认/已文档化** | request 0x108028 32 槽注册表 + 重复 BUG；update_max_len 0x107d00 只增不减、增长时 close/open 其它设备并 per-CPU rebuild；release 0x108140 清槽重算但不降类、未知 iface BUG；见 `trafficgen_skbbin_fix_20261210_work/rea/REA_SKB_BIN_CONTRACT.md` |
| (a) traffic_gen 修正 | **完成** | 删除 `tg_init` 无条件 request；SET_PORT 复刻官方 RTNL release-first + request(dev->mtu+0xe) + 超限 -EINVAL；patch +119/−9 |
| (b) packet_hook release | **完成（低风险子集）** | 32 槽按名注册表 + 真实 release（清项、不降类）；增长数学不变；patch +122/−7 |
| S-1 可回退 | **PASS** | 2 个独立 git patch；`git apply -R` 往返字节校验（原/改/还原三哈希一致） |
| QEMU 矩阵 (i)–(iv) | **PASS** | 加载不 bump；两次 set-stream grow class 9408→16448（release 生效）；600×9500 B 流；旧模块负对照 65920 |
| Boot #81 /export 触发 | **PASS（不再泄漏）** | traffic_gen 在 uptime 255.894 s 加载，dmesg **无** `skb_bin: max frame length 65920`；全程仅启动 `max frame length 2112` |
| 内存门（SUnreclaim Δ<32 MB、MemAvailable>96 MB） | **PASS** | 基线 42,668 kB / 214,756 kB → 终态 44,656 kB / 211,824 kB（Δ≈1.9 MB，漂移量级） |
| 清理/写保护 | **PASS** | 稳定 export 对（33 s/63 s）body diff **0**；write-sect **0/0**；残留扫描空；ping 3/3 |
| 启动健康 | **PASS** | 64 模块、0 真实 crash（唯一 grep 命中为 `printk: debug:` 对 `BUG:` 的大小写误匹配）、PON marker 全 1 |

**总判**：根因（旧移植 `tg_init` 无条件 `skb_bin_request(65536)` → 全局 skb_bin 65920 → en7581 QDMA RX ring0 ≈ +129 MB 不可回收 slab）已按官方二进制行为修复：模块加载不再改变全局 skb_bin 尺寸，只有真实配置大帧流时才在 RTNL 下按官方 release-first 语义增长。Boot #81 上 traffic_gen 由官方用户态自然加载，dmesg 与内存门均证明泄漏消失。

---

## 1. 根因回顾（基线证据）

基线：`boot77_conntrack_slab_20261210.md`（sha256 `39a93502…`，Boot #77–#80）。

- 旧移植 `tg_init()` 无条件 `skb_bin_request(TG_NAME, 65536)`，全局 skb_bin `max frame length` 0x840（2112 B）→ 0x10180（65920 B，128 KiB 类）。
- `en7581_fp` 的 `en7581_qdma_rx_refill()` 对每个 RX 描述符调用 `skb_bin_alloc_buffer()`；报文驱动逐槽把 2 KB 缓冲换为 128 KB 类。ring0 1024 槽 ≈ +129 MB；全部 2400 槽最坏 ≈ +302 MB（512 MB 板卡 OOM 风险）。
- 因果闭合（Boot #79）：单次 `/export` 触发 traffic_gen 加载（uptime 574.5 s，dmesg `skb_bin 65920` + `traffic_gen: loaded`），SUnreclaim 44,824 → 181,372 kB（+136.5 MB）；Boot #78 独立复现 +132.7 MB。
- 官方 `traffic_gen.ko`（sha256 `432fc542…`）init_module 0x1024f8 **无** request；仅 set-stream 0x101430 在 RTNL 下 release-first + request(mtu+0xe)。

---

## 2. skb_bin 官方契约（REA）

完整文档：`trafficgen_skbbin_fix_20261210_work/rea/REA_SKB_BIN_CONTRACT.md`；活动 REA evidence id：

| 函数 | 地址 | evidence id |
|---|---|---|
| skb_bin_request | 0x108028 | `ev_f74aacf7fa55d3325245da5c37f9492ceb5e0c79be8cc0915e494e95f33d82a2` |
| skb_bin_release | 0x108140 | `ev_64c568bd66a3af44f14ab30f40397f9f7f3a9c4450a510a0cf4f31f8a8dca802` |
| skb_bin_update_max_len | 0x107d00 | `ev_28f96c3aaa4522fa73bfc3d51a82d5ed34054abc21966ab0743decce9d2210a9` |
| skb_bin_update_max_len_cpu | 0x1082a0 | `ev_7c9ca1cb7825e61276be839cb8f012e7e9cc0928643ef05fc3a232ba45b73a00` |

### 2.1 语义要点

1. **request（0x108028）**：32 槽 `{net_device *dev, u32 len}` 注册表；取所有槽长度的最大值。同设备同长度重复请求（非 resize 中）→ printk 后 `BUG_ON(0x800)`；同设备不同长度 → 同样 BUG。表满不越界。
2. **update_max_len（0x107d00）**：探测 `kmalloc(round_up(max,64)+0x180)` 的 `ksize`，`max_len = ksize−0x180`；**新值不大于当前类时直接返回（只增不减）**。增长时：关闭所有其它已注册 netdev（`dev_close`）、更新 max_len/mask（校验 2 的幂）、每 CPU `queue_work` + `flush_work` 执行 purge/重建、再 `dev_open` 重新打开被关闭设备。
3. **release（0x108140）**：resize 中直接返回；否则清槽 + 调 update_max_len(0)。由于只增不减，**release 永不缩小全局类、也不 drain bin**；未知 iface → printk + BUG。
4. **per-CPU rebuild（0x1082a0/0x1081f0）**：清空 sk_buff 队列与缓冲数组，`per_cpu_skb_bin+0x2034 = 全局 max_len`。
5. **官方 traffic_gen 调用点**：
   - `init_module 0x1024f8`：无 request；
   - `traffic_gen_ioctl 0x101430`：帧长超过当前 per-CPU 容量或设备 dummy MTU+0xe，且 `DAT_001034a8 < dev->mtu` 时：`rtnl_lock; if (DAT_001034a8) skb_bin_release("traffic_gen"); DAT_001034a8 = dev->mtu; skb_bin_request("traffic_gen", mtu+0xe); rtnl_unlock;`，仍超限 → `-EINVAL`（too big packet）；
   - `cleanup_module 0x1025a0`：官方不 release（厂商会留下指向模块 rodata 的槽）。

### 2.2 裁决

- (a) 必做，且是泄漏的唯一必要修复。
- (b) 可以做：官方 release 的真实语义只是“清槽+重算（不降类）”，不涉及异步 drain；drain/重建属于增长路径且本移植无 per-CPU 池。因此本波实现按名注册表 + 真实 release，**不改**增长数学与 ABI；关闭/重开其它设备与 per-CPU 重建登记为残余项。

---

## 3. 实现

### 3.1 (a) traffic_gen（S-1 冻结模块修订 #1）

文件：`work/fwdfast_kmod/traffic_gen/traffic_gen.c`（+119/−9）、`NOTES.md`（+28/−1）。

- 删除 `tg_init()` 无条件 `skb_bin_request(TG_NAME, 65536)`（官方 0x1024f8 无此调用）。
- 新增 `tg_bin_len`（官方 `DAT_001034a8`）与 `tg_bin_prepare()`，在 SET_PORT 解析配置后、存入流之前调用：
  - 帧长 ≤ 当前 `skb_bin_state.max_len` 且 ≤ `dev->mtu+0xe` → 不动；
  - 否则若 `dev->mtu > tg_bin_len`：`rtnl_lock(); if (tg_bin_len) skb_bin_release(TG_NAME); tg_bin_len = dev->mtu; printk("traffic_gen_set_stream: bigger dummy mtu %u"); skb_bin_request(TG_NAME, tg_bin_len+0xe); rtnl_unlock();`
  - 增长后仍超过 `max_len` 或 `dev->mtu+0xe` → `printk("too big packet for %s")`，返回 -EINVAL（官方 -0x16）。
- 安全扩展：`rxdev == NULL` 时官方跳过检查；本移植按 `frame_len` 自身增长，防 `tg_build()` 越界（残余/偏差登记）。
- `tg_exit()` 仅在本模块实际建立请求（`tg_bin_len != 0`）时 release（官方 exit 不 release；本移植避免模块 rodata 名指针悬空）。

### 3.2 (b) packet_hook（S-1 冻结模块修订 #2）

文件：`work/fwdfast_kmod/packet_hook/skb_bin.c`（+122/−7）。

- 新增 32 槽 **按名**注册表（存名字副本，避免 netdev 释放后悬空）+ mutex；`skb_bin_request()` 注册/刷新长度，按注册最大值增长全局类，增长数学与旧实现完全一致（`round_up(len+0x180,64)`，`max_len=请求−0x180`）。
- `skb_bin_release()` 真实清槽；**不缩小**全局类（复刻 0x107d00 的 early-return 语义）。
- 导出符号与 `skb_bin_state` 布局、`max_len/mask` 语义不变；仅 `skb_bin_state.iface[]` 保持未使用（消费者只读 `max_len`）。
- 安全性偏差（S-1 豁免已登记）：
  1. 重复 request（同名不同长）→ 更新 + 日志，不 BUG（en7581 MTU change 路径需要）；
  2. 未知 name release → pr_info，不 BUG；
  3. 增长时 close/open 其它设备 + per-CPU purge/重建未复刻（本移植无池，列为残余）；
  4. 官方按 `net_device*` 键控，本移植 ABI 以名字传参（fwdfast.h），注册表存名字副本。

### 3.3 补丁与回退（S-1 ③）

| patch | 文件 | 规模 | sha256 |
|---|---|---|---|
| `01_traffic_gen_skb_bin_official_grow.patch` | traffic_gen.c + NOTES.md | +147/−10 | `1a12934334930b4d5473ed8905834bea065405423bbe4653322c15355cb7fc9b` |
| `02_packet_hook_skb_bin_registry_release.patch` | skb_bin.c | +122/−7 | `35e3532c0a192b5268b0657336f2aff66a18c47ccc7c453b0101b915dcfecd54` |

回退往返（`git apply -R`，字节校验）：

| patch | 原始 sha256 | 应用后 sha256 | 反向还原 sha256 | 结论 |
|---|---|---|---|---|
| 01 | `989e692e…` | `0411ca09…` | `989e692e…` | 往返一致 |
| 02 | `39bf5cfd…` | `8f79a8c6…` | `39bf5cfd…` | 往返一致 |

（traffic_gen.c 原文件为 CRLF；补丁保留 CRLF，diff 已最小化。）

豁免条目：`trafficgen_skbbin_fix_20261210_work/trafficgen_skbbin_fix_20261210_exemptions.yaml`（2 条，理由/影响面/验证/回退/偏差齐全）。

---

## 4. 构建（#150）

- 内核：`work/kernel149/linux-6.18.60-150-src` + `O=work/kernel149/build150`；工具链 `openwrt-ppe-nss ... gcc-14.4.0 musl`。
- `Module.symvers` 卫生：构建前备份 `d2af9a22e33ced2d2ba1e5b3e7fd20851feff35819e6df5268ed16b4cd196530`，构建后 0-diff（未改写）。

| 模块 | 旧 sha256（boot #74 initrd 成员） | 新 sha256 | 大小 | vermagic |
|---|---|---|---|---|
| traffic_gen.ko | `f40c04473fd3e7ea9e26e9481dc528c58289361ebd86f9f989b3b7e34f144887` | `e599eda52aa37a725442bcf3ae68ab40869fec96147ea0c3f179508dbee21875` | 222,656 B | 6.18.60 SMP mod_unload aarch64 |
| packet_hook.ko | `2d6febbb0283a587e9c41cdc847d81ab7aba5473e0dceca22b92b09771f220b4` | `fd41b219c614210ec6be232f23abe1b2c1a3162306a8e7f6169fd740931d05c5` | 1,389,320 B | 6.18.60 SMP mod_unload aarch64 |

- 构建日志：`build/build_packet_hook.log`、`build/build_traffic_gen.log`、`build/build_traffic_gen_crlf.log`（CRLF 恢复后重建，产物哈希与 QEMU 验证件一致 `e599eda5…`）。

---

## 5. QEMU 验证（S-5；自有实例，已清理）

完整矩阵：`trafficgen_skbbin_fix_20261210_work/qemu/QEMU_MATRIX.md`；证据：`console.log`（新模块）、`console_old.log`（负对照）、`initrd-tg*.cpio`、`tg_test.c`、`SHA256SUMS.qemu`。内核 build150 `Image.gz` sha256 `d1c0de6a…`；QEMU 8.2.2 aarch64 virt，host_mtu=16000。

| 用例 | 结果 |
|---|---|
| (i) insmod 新 packet_hook + 新 traffic_gen | **PASS**：dmesg 仅 `traffic_gen: loaded (2 CPUs)`；65920 计数 0（全局类保持 0x800/初始 2 KB 类） |
| (ii) SET_PORT frame 4000 @ mtu 9000 | **PASS**：`bigger dummy mtu 9000` + `skb_bin: max frame length 9408`（= round_up(9014+0x180,64)） |
| (ii-b) mtu 16000；SET_PORT frame 9500（> 当前帧容量 9024） | **PASS**：`bigger dummy mtu 16000` + `max frame length 16448`；无 `(update)` 日志 → release 已清项、request 重新注册 |
| (iii) ALL_CTL start 3 s | **PASS**：GET_COUNTERS `PKTS=600 BYTES=5,700,000`（600×9500）；GET_STATS 完全一致 |
| (iv) 负对照：旧 packet_hook `2d6febbb` + 旧 traffic_gen `f40c0447` | **PASS（复现根因）**：insmod 即 `skb_bin: max frame length 65920`（count=1） |

- 崩溃扫描 0（`Oops|BUG:|Kernel panic|Call trace`；唯一历史命中是内核命令行 `panic=-1`，已排除）。
- 说明：SET_PORT 驱动使用本移植已恢复的 ioctl ABI（idx==ifindex 槽），非官方 userspace 调用路径；仅用于模块数据面回归。

---

## 6. Boot #81（RAM-only；板账自动编号）

### 6.1 镜像与成员差异

- FIT：`xg-md-boot81-skbfix.itb` sha256 `7ba1fb1d…`，124,903,655 B；基底与 boot #74 同一 `Image.gz-150`（`d1c0de6a…`）、`leds-fix-nvmem.dtb`（`cd34284b…`）；bootargs 沿用 `bootargs_boot77.txt`（行 sha `7c947e3b…`，`nf_conntrack.enable_hooks=1`）。
- initrd：`initrd-boot81-skbfix.cpio` sha256 `a5ca42a5715514e29f15e47417bad087db2b13c8f113c165eec3bf534557d8d6`，107,789,088 B。
- 成员差异（1684 条目逐项比对）：**仅 2 个普通文件成员变化**，符号链接与其它成员逐字节不变：
  - `ros/lib/modules/6.18.60/misc/traffic_gen.ko`：`f40c0447…` → `e599eda5…`；
  - `ros/lib/modules/6.18.60/drivers/net/packet_hook.ko`：`2d6febbb…` → `fd41b219…`。

### 6.2 启动健康

- 单飞锁全程持有；relay `C0 01` 身份验证；断电 32 s；U-Boot 瞬态 setenv；TFTP 字节数 = FIT 大小。
- **Boot #81 PASS**：串口 78,796 B sha256 `6fd7d2da4ae56262e03cfd552418bb4ab02947211b984e5e7976c6cdf8704758`；banner #149、Starting kernel；串口 crash **0**；PON provider/bound/pond/OMCI marker 全 1；**64 模块**；guest dmesg crash 0；ping 3/3；TCP 8291 OPEN。
- 板账：`git/opros_build/docs/board/BOARD_BOOT_LEDGER.md` 追加 Boot #81 后 sha256 `adb1c94b94c8fdcf3c6beb8fd843fce4d3c3fc38ce92930cba9f11c92a9c1f7a`。

### 6.3 泄漏验证（关键）

- uptime **255.894 s**：`traffic_gen: loaded (4 CPUs)`（官方用户态自然加载，先于本波第一次 `/export`）；dmesg 在其前后**没有任何** `skb_bin: max frame length` 新行。
- 全 boot 唯一 skb_bin 行：`[12.358383] skb_bin: max frame length 2112`（en7581 open 的启动请求，与 boot #77 基线一致）。
- 多次 `/export`（触发前后、稳定门 A/B/C/D）后：`dmesg | grep -c "skb_bin: max frame length 65920"` = **0**；`max frame length` 总行数 = 1（仅 2112）。
- 对照：旧模块在 QEMU 中同一加载路径立即产生 65920（见 §5(iv)），板上 boot #77/#78/#79 已实测定量 +132.7/+136.5 MB。

### 6.4 内存门

| 采样 | UTC | uptime | MemAvailable (kB) | SUnreclaim (kB) | 模块 | 65920 |
|---|---|---|---|---|---|---|
| 基线（traffic_gen 已加载） | 14:49:19 | 4m29s | 214,756 | 42,668 | 65 | 0 |
| S1（/export 后 +10 s） | 14:49:33 | — | 213,260 | 43,188 | 65 | 0 |
| S2（+70 s） | 14:50:24 | — | 215,512 | 44,072 | 65 | 0 |
| 终态（清理） | 14:51:09 | 6m20s | 211,824 | 44,656 | 65 | 0 |
| 稳定门 B 后复核 | ~14:53 | 8m07s | 213,132 | 46,624 | 65 | 0 |

- **SUnreclaim Δ（基线→终态）= +1,988 kB（≈1.9 MB）< 32 MB 门限**；MemAvailable 全程 > 96 MB（最低 211,824 kB）。增长量与 boot #77 观测的空闲漂移（约 9.5–15 KB/s）同量级，**无 +129 MB 级跳跃**。
- 模块数：启动基线 64（健康检查）；traffic_gen 加载后 65（+1）。`/proc/modules` 中 `grep -c traffic_gen` = 2 行是 `packet_hook` 的 used-by 列表包含 traffic_gen，非重复加载。

### 6.5 清理/写保护/管理面

- `write-sect-since-reboot: 0`、`write-sect-total: 0`（CLI `/system resource print`，14:49 与 14:51 两次）。
- 残留扫描：`/interface print where name~"tst-"`、`/interface bridge print`、`/queue type`、`/ip firewall filter`、`/interface pptp-client` 全空。
- **稳定 export body diff = 0**：A/B（间隔 33 s）与 C/D（间隔 63 s，`gate_c.body` vs `gate_d.body`）均 0。
- 说明：首对 export（14:49:23 / 14:51:04）body diff NONZERO，差异是 `/interface bridge add ... br-igmp` 与 `/interface bridge port add ... ether3` 两行消失——dmesg `[322.699625] traffic_gen: unregister device: br0` 与 `[266–322 s] br0/eth1` 事件表明这是官方用户态在开机后把瞬态 br-igmp 桥移除（本波操作全部为只读 CLI/export，未做任何配置改动）；配置稳定后 A/B、C/D 均 0。
- 管理面：全程 ping 3/3、SSH CLI 可用、TCP 8291 OPEN。

---

## 7. S-1 豁免条目

`trafficgen_skbbin_fix_20261210_work/trafficgen_skbbin_fix_20261210_exemptions.yaml`：

- `TG-SKB-BIN-GROW`（traffic_gen）：理由 = 官方 0x1024f8 无 request、0x101430 release-first grow/reject；影响面 = init/exit/SET_PORT；验证 = QEMU 矩阵 + Boot #81；回退 patch 01。
- `PH-SKB-BIN-RELEASE`（packet_hook）：理由 = 官方 0x108028 注册表 / 0x108140 release / 0x107d00 只增不减；影响面 = skb_bin.c 内部注册表，ABI 不变；验证 = QEMU 矩阵 + Boot #81；回退 patch 02。

---

## 8. 台账与提交

- `work/cli_test_726/results.jsonl` 与 `git/opros_build/docs/campaign/ledger/results.jsonl`：新增 3 行（`XG040G-TGKOM-REA`、`XG040G-TGKOM-FIX`、`XG040G-BOOT81-GATES`），两份同步。
- 提交（**未 push**，R-09）：
  - `opros_fwdfast`：模块源码 + `docs/campaign/trafficgen_skbbin_fix_20261210/`（本报告 + 豁免 + 补丁）+ SHA256SUMS 重算；
  - `opros_build`：`docs/board/reports/trafficgen_skbbin_fix_20261210/`（全量证据）+ 板账 Boot #81 + results.jsonl。
- 提交哈希见交接记录（提交后由主 agent 以 `git log` 为准）。

---

## 9. 残余项

1. **增长路径的 close/open 与 per-CPU bin 重建未复刻**（官方 0x107d00 尾部）：本移植无 per-CPU 池，消费者每次从当前全局类分配；增长时其它 en7581 设备不会像官方那样被 dev_close/dev_open 重启，已有 RX 槽保持旧尺寸、后续 refill 用新类（与 en7581 WP2 既有口径一致）。列为后续 S-1 候选（触发条件：真实大帧 traffic-generator 配置）。
2. **官方 BUG 语义改为容忍**：重复 request（不同长）与未知 release 不 BUG；原因见豁免条目（板级安全）。
3. **rxdev==NULL 的 grow 安全扩展**：官方跳过检查；本移植按 frame_len 自身增长以防越界。
4. **exit release 的偏差**：官方 exit 不 release；本移植仅在自身建立过请求时释放。
5. **SET_PORT ioctl ABI 的测试口径**：QEMU 使用本移植恢复的 idx==ifindex 槽位驱动，未使用官方 userspace 的 /tool traffic-generator 配置路径；板上也仅验证“加载不 bump”，未触发真实 SET_PORT grow（板卡 MTU 场景不具备 >1664 的 dummy MTU 前提）。该路径的官方 ABI 字段偏移（官方 __src[1]/[2]/[4] vs 本移植 raw+0/4）属于既有恢复差异，不在本波范围。
6. 空闲 SUnreclaim 漂移约 10–15 KB/s（boot #77 为 9.5 KB/s），与本次修复无关，持续观察。

---

## 附录 A：关键哈希

| 对象 | sha256 |
|---|---|
| 官方 traffic_gen.ko | `432fc5429640c20660dfc8baee1c20ad38d142ea629fdd4ad8be73a9a3527366` |
| FIT `xg-md-boot81-skbfix.itb` | `7ba1fb1d1d3d06a90d852dcdaf782747ccc9221d21a2b4c663a21f5298c08a65` |
| initrd `initrd-boot81-skbfix.cpio` | `a5ca42a5715514e29f15e47417bad087db2b13c8f113c165eec3bf534557d8d6` |
| 串口 `boot81_20261210_224852.log` | `6fd7d2da4ae56262e03cfd552418bb4ab02947211b984e5e7976c6cdf8704758` |
| 板账（Boot #81 追加后） | `adb1c94b94c8fdcf3c6beb8fd843fce4d3c3fc38ce92930cba9f11c92a9c1f7a` |
| traffic_gen.ko 新 | `e599eda52aa37a725442bcf3ae68ab40869fec96147ea0c3f179508dbee21875` |
| packet_hook.ko 新 | `fd41b219c614210ec6be232f23abe1b2c1a3162306a8e7f6169fd740931d05c5` |
| patch 01 / 02 | `1a129343…` / `35e3532c…` |
| build150 Module.symvers（前后一致） | `d2af9a22e33ced2d2ba1e5b3e7fd20851feff35819e6df5268ed16b4cd196530` |

完整证据哈希：`trafficgen_skbbin_fix_20261210_work/SHA256SUMS`；本报告自身哈希见同目录 `.sha256`（避免自引用）。
