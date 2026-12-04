# WP12 C4 — 组播 MDB 硬件卸载（`+0xd8` / `+0xe0` / `+0xe8`）+ QEMU 验证

- 日期：2026-12-03
- 角色：F4（C4 组播 MDB 卸载）
- 范围：只改私有工作副本 `$W = .../fwdfast_kmod/en7581_fp_work_c4` 的后端源码（4 个文件）；**冻结模块零改动**（`switch/` 未改）；官方 RouterOS 二进制零改动；**未上板**（板子 OFF）；零 git（R-09）
- 依据：`$S/switch/wp12ac_kernel_offload_gap_inventory.md`（C4 条目）、`$S/switch/wp12s_switch_contract_inventory.md`、冻结 `switch/switch_dev.c`、上游 `mt7530.c`、官方 `ath8327.ko` / `marvell_amethyst.ko`（REA）
- 约定：`$R = .../fwdfast_kmod`、`$S = $R/realdevice_merge/staging/wp12`、`$K = .../ros-kernel/linux-6.18.60-realdev`

---

## 0. 结论速览

| 项 | 结果 |
|---|---|
| 填充槽位 | `+0xd8 mdb_set`、`+0xe0 mdb_update`、`+0xe8 update_mc_flooding` **全部实现**（原三者均 NULL） |
| 算法 | `mdb_set` = 上游 `mt7530_port_mdb_add/del()` 原样：STATIC_EMP 探测 → FDB_READ 回读端口图 → OR/AND 端口位 → FDB_WRITE 提交（空图则 STATIC_EMP 擦除）；复用既有 `gsw_fdb_write/gsw_fdb_cmd/gsw_fdb_read` |
| `update_mc_flooding` | 按官方后端算法重建 `MT753X_MFC.UNM_FFP`（无 querier 走每口 `opts` 位 3；有 querier 走 `mdb->port_bitmap` 路由器口；CPU 口恒含） |
| 范围断言（R-10） | 编译期 `static_assert` + 运行期 `WARN_ON_ONCE`：本段只碰 ARL/ATU 块 `0x0000-0x0fff`（ATA1 0x74…ATRD 0x8c）与 MFC `0x10` |
| 补丁 | `$S/switch/patches/wp12c4_mdb_offload.patch`（`-p1` 相对 `en7581_fp/`），对共享 `$R/en7581_fp` 基线 apply→逐字节一致、revert→回 pristine，均实测（§5） |
| 新 `en7581_fp.ko` | sha256 `a4f3dd71dd28bbc227f8808aa32d8a0278feae125d66ff644250fbf202ab7bfd`，1,228,456 B（基线 `21435a37…`，1,211,736 B） |
| `$K/Module.symvers` | 构建前后 **`8d6da9db…6b7f`**，夹具脚本自证一致（未被单模块构建改写） |
| QEMU 门 | G0–G9 共 **11 项全 PASS**（`RESULT fails=0`），`dmesg` 零 Oops/BUG/panic/soft-lockup；含 G8 反证 |
| 回归 | wp12v `fdb_set`/`fdb_get` 自测仍 PASS（slot taken + vendor parity），G9 内嵌往返亦 PASS |
| 未做 | 板上 ATU 实读实写（QEMU 无 GSW，属板级专属，§7） |

---

## 1. 冻结契约映射（读 `switch/switch_dev.c` 得出结论）

冻结核心（`switch.ko`）自己维护 256 桶 MDB 哈希，并在 `switch_port_mdb_update()` 里把**条目指针原样**交给 `type->mdb_set()`。三个槽的调用点与语义：

| 槽位 | 冻结调用点 | 传入 | 语义 |
|---|---|---|---|
| `+0xd8 mdb_set` | `switch_dev.c:234`（空槽则整条链不启动）、`:291` 调用 | `mac, port, entry, add, is_new` | `add=1` 加入成员口、`add=0` 移除；`port==NULL` 表示来自桥主的对象 |
| `+0xe0 mdb_update` | `switch_dev.c:318`（空槽则返回 0）、`:326` 调用 | `mac, port, flags` | MROUTER 属性；核心已先行更新 `mdb->port_bitmap`，mac 级更新还写 `mdb->mc_disabled` |
| `+0xe8 update_mc_flooding` | `switch_dev.c:328`（`mdb_update` 内 mac 级更新）与 `:1073`（`switch_update_mc_flooding` 延迟工作） | `mac` | 重建组播泛洪 |

关键事实：

1. **`mac->mdb` 分配条件**是「三槽任一非 NULL」（`switch_type.c:441`）。本波填充三槽后，`switch_mdb_create()` 必然运行，容器字段（`+0x60 pending/active`、`+0x70 mc_disabled`、`+0x78 port_bitmap`）由冻结核维护。
2. **条目线格式**（`switch_dev.c` `struct switch_mdb_entry`，与官方后端一致）：`+0x10 key_lo`（MAC 前 8 字节，零填充）、`+0x20 vid_type`（`vid<<16`）、`+0x28` 128 位成员位图。`switch.h` 只说「保留 vendor 线格式」不导出该 struct，故后端本地镜像并用 `static_assert` 钉死偏移（`0x20`/`0x28`/`0x38`）。
3. **`port==NULL` 的官方语义**：官方后端（`ath8327_igmp_notify_group` 0x5028、`mv88e6xxx_igmp_notify_group` 0x2fc4）对桥主对象一律编程 **CPU 口**成员。本实现同：`port==NULL` 时成员位 = `BIT(EN7581_GSW_CPU_PORT)`。
4. **`add/is_new`**：`is_new` 仅核心内部「键刚建/最后成员消失」标记，无额外芯片动作，后端忽略之（与官方一致）。

---

## 2. 算法与寄存器使用

### 2.1 `mdb_set`（`en7581_gsw_mdb_set`，+0xd8）

严格照抄上游 `mt7530_port_mdb_add()`（`mt7530.c:1825`）/`mt7530_port_mdb_del()`（`:1852`）：

```
1) 探测：gsw_fdb_write(vid, mask=0, mac, aging=0, STATIC_EMP)；仅暂存，不发命令
2) 回读：gsw_fdb_cmd(FDB_READ) → 命中则 gsw_fdb_read() 取 ATRD 端口图，未命中 mask=0
3) 改图：add → mask |= BIT(port)；del → mask &= ~BIT(port)
4) 提交：gsw_fdb_write(vid, mask, mac, aging=-1, mask?STATIC_ENT:STATIC_EMP)
         gsw_fdb_cmd(FDB_WRITE)
```

- 单一 `fp->gsw_lock`（`spin_lock_irqsave`）贯穿 1–4，**不新增锁**，与 `en7581_gsw_fdb_get` 同纪律；全段无睡眠（`gsw_poll` 为 `readl_poll_timeout_atomic`）。
- 复用既有助手：`gsw_fdb_write`（已按 `mt7530_fdb_write` 打 `ATA2_IVL`/`ATA2_FID(BRIDGED)`）、`gsw_fdb_cmd`、`gsw_fdb_read`；`vid==0` 时按冻结 `fdb_set` 默认改 1。
- **回读端口图权威**（官方/上游一致），条目软件位图仅核心自用簿记；与上游逐字节同构。

### 2.2 `update_mc_flooding`（`en7581_gsw_update_mc_flooding`，+0xe8）

按官方 `ath8327_update_mc_flooding`(0x4ebc) / `mv88e6xxx_update_mc_flooding`(0x30e0) 反编译得出的算法：

```
no_querier = (mdb->active_ipv4 == 0 && mdb->active_ipv6 == 0)
mask = BIT(CPU)
for 每个前端口 p（跳过 CPU 口）:
    no_querier ? (p->opts & BIT(3) ? mask |= BIT(p->id) : 0)      # BR_MCAST_FLOOD
               : (mdb->port_bitmap[0] & BIT(p->id) ? mask |= BIT(p->id) : 0)  # 路由器口
gsw_rmw(MT753X_MFC, UNM_FFP_MASK, UNM_FFP(mask))
```

- 只动 `MT753X_MFC.UNM_FFP`（未知组播强转口图，`0x10`，上游驱动常量）；`BC_FFP`/`UNU_FFP` 不动（由冻结 `set_opts` 路径拥有）。
- CPU 口恒含，未解析组播仍可进桥。
- `mdb_update`（+0xe0）只做这一件事：核心已更新 `port_bitmap`/`mc_disabled`，本槽无独立路由器表可写，故改为重建泛洪（幂等，核心随后可能再调一次）。

### 2.3 R-10 范围断言

```c
#define EN7581_GSW_ARL_START 0x0000
#define EN7581_GSW_ARL_END   0x0fff
static_assert(MT7530_ATA1 >= EN7581_GSW_ARL_START && MT7530_ATRD <= EN7581_GSW_ARL_END);
static_assert(MT753X_MFC  >= EN7581_GSW_ARL_START && MT753X_MFC  <= EN7581_GSW_ARL_END);
static inline void gsw_mdb_assert_reg(u32 off) { WARN_ON_ONCE(off > EN7581_GSW_ARL_END); }
```

`gsw_mdb_atu_probe/commit` 入口逐寄存器调用运行期断言；本段不写任何窗口外地址。

### 2.4 改动文件（4 个，全部在 `$W`）

| 文件 | 改动 |
|---|---|
| `en7581_gsw.c` | 新增「multicast MDB」段（+314 行）：本地 struct 镜像、`gsw_mdb_key`、`gsw_mdb_atu_probe`、`gsw_mdb_atu_commit`、`en7581_gsw_mdb_set/update_mc_flooding/mdb_update`；`en7581_gsw_qemu_set_fp()` QEMU 专用缝（+12 行，C3 先例） |
| `en7581_gsw.h` | 三个新函数原型 |
| `en7581_fp.h` | `en7581_gsw_qemu_set_fp()` 原型（QEMU-only） |
| `en7581_switch_ops.c` | 三个 `en7581_ops_*` 包装 + ops 表 `.mdb_set/.mdb_update/.update_mc_flooding`，文件头 NULL 清单同步 |

槽位重定位实证（`readelf -r en7581_fp.ko` `.rela.data`）：`0x1d0→mdb_set`、`0x1d8→mdb_update`、`0x1e0→update_mc_flooding`，恰好对应 `+0xd8/+0xe0/+0xe8`（`switch_type` 起点 `+0xf8` 的 `.data` 段内偏移）。运行期 `%ps` 亦证实三槽指向 `en7581_ops_*`（QEMU READY 行）。

---

## 3. 与官方二进制的对齐（REA 证据）

| 项 | 官方来源 | 本实现 |
|---|---|---|
| 三槽位占用者 | `ath8327.ko` `.data` 重定位 `+0x2a0/0x2a8/0x2b0` = `igmp_notify_group/router/update_mc_flooding`；`marvell_amethyst.ko` `+0x288/0x290/0x298` 同构 | 同名三槽 |
| `mdb_set` 成员位 | `ath8327_igmp_notify_group`(0x5028)：`bridge` 时用 `mac->reserved_c0` 索引，`port` 时用 `port->id` | 同（桥主 = CPU 口） |
| `mdb_set` 写条目 | 官方走各自 FDB 写入器；本硅族 = 上游 `mt7530_port_mdb_add` | 上游原样 |
| 泛洪判定 | `ath8327_update_mc_flooding`(0x4ebc)：`#10112`(`+0x2780` opts) bit2/3 + `port_bitmap`；`no_querier = 0x68/0x6c == 0` | 同（bit3 = MCAST） |
| MFC 字段 | 上游 `mt7530.h`：`MT753X_MFC 0x10`、`UNM_FFP GENMASK(23,16)` | 同 |

> 说明：官方 `ath8327`/`mv88e6xxx` 的 `mdb_set` 载体是各自芯片的 FDB 写入器；本板硅族（EN7581/MT7530 家族）的等价物即上游 `mt7530_port_mdb_add/del()`，故取后者为算法基准（wp12ac C4 亦如此指定）。

---

## 4. 构建

夹具：`$S/switch/tools/build_backend_module.sh -d $W -n en7581_fp`（自带 `$K/Module.symvers` 保护）。

```
K symvers : 8d6da9db…6b7f (pre) == (post) == reference   PASS
ko        : en7581_fp.ko  1,228,456 B
ko sha256 : a4f3dd71dd28bbc227f8808aa32d8a0278feae125d66ff644250fbf202ab7bfd
modpost   : 仅基线同款 "missing MODULE_DESCRIPTION() in en7581_fp.o" 警告
RESULT    : OK
```

构建后 `sha256sum $K/Module.symvers` 实测 `8d6da9db5ce4ff59b5532d0db282842a2d023a1846e6c8a7a08d148c90476b7f`（与要求一致）。

---

## 5. 补丁（独立、可回退、`-p1`）

- 路径：`$S/switch/patches/wp12c4_mdb_offload.patch`（421 行，含 4 个文件 diff）
- 相对目录：`en7581_fp/`（即 `a/en7581_fp/...` → `b/en7581_fp/...`）
- 基线：共享 `$R/en7581_fp` 四文件（`en7581_gsw.c` `fdfeac30…`、`en7581_gsw.h` `cc1eb7dd…`、`en7581_switch_ops.c` `ed3cce24…`、`en7581_fp.h` `2ab8905b…`）
- 实测：
  - `patch -p1 --dry-run` 四文件全 `checking file`（无 reject）
  - 应用后与 `$W` 实树**逐字节一致**（4/4 `MATCH`）
  - 回退后与共享基线**逐字节一致**（4/4 `PRISTINE`）

---

## 6. QEMU 验证（S-5）

### 6.0 环境

| 项 | 值 |
|---|---|
| 内核 | `#140` `Image.gz` sha256 `14d27265…e92e73`（未改） |
| DTB | `virt-qemu-2g2c.dtb` sha256 `7c1859f6…4d14` |
| 基座 initrd | `/home/free/xg-ros/build/wp12z2/src.cpio` sha256 `56e2bcb9…f24984` |
| 本波 initrd | `/home/free/xg-ros/build/wp12c4/initrd-fp-p0-wp12c4-h.cpio` sha256 `aa27ce61…c4ea`，110,221,232 B，1,566 成员（仅替换 `ros/en7581_fp.ko` + 追加 `ros/wp12c4_harness.ko`） |
| 启动器 | `/home/free/xg-ros/qemu-xg/wp12c4_run.sh`（端口 SSH 10016 / dbgsh 15236 / HTTP 10012 / telnet 10015 / winbox 10013，与在跑的他代理实例不冲突） |
| 脚手架 | `$S/switch/wp12c4_qemu/wp12c4_harness.ko` sha256 `f8fba650…5062`（QEMU-only，不进板级镜像） |
| 证据 | `$S/switch/wp12c4_qemu/evidence/{10_console.log,20_gates.log,30_summary.txt,40_regression_wp12v.log}` |

### 6.1 为什么需要脚手架

`qemu -M virt` 无 `switch@1fb58000`，`en7581_fp` 的 platform probe 不运行 → `en7581_fp` 全局为 NULL、无 `switch_mac`。脚手架沿 wp12c8c3 已验证配方：

1. `alloc_switchdev()` + `register_netdevice()` + `switch_init_add_overhead()`（3 口 pmap）解析出 `switch_type id 51`；第一遍在真 `type->init()` 处 `-ENODEV` 失败（错误路径释放端口），清空簿记后，用去掉 `init/reset/check/stop/set_l2mtu` 的本地副本跑第二遍，真正注册前端 netdev（`eth1/eth2`，id 2/3，带 vendor 端口标记位 31）。
2. `vzalloc(0x8000)` 假窗口挂到 `fp->sw.base/size`，经 `en7581_gsw_qemu_set_fp()` 发布为模块全局 `en7581_fp`。
3. 一个内核线程（`wp12c4_atu`）模拟 GSW 的 **ATC 命令握手**：后端暂存 ATA1/ATA2/ATWD 并置 `ATC=BUSY|cmd`；模拟器按 `{vid,MAC}` 精确键执行 `FDB_WRITE`（STATIC_EMP 擦除）或 `FDB_READ`（命中填 TSRA1/TSRA2/ATRD，未命中置 `ATC_INVALID`），清 BUSY。后端的 `gsw_fdb_write()`/`gsw_fdb_cmd()` 打包与轮询**原样运行**，只替换硅。
4. `switch_pre_start()` 把冻结 notifier 与 `mac->mdb` 拉起，于是导出的 `switchdev_port_obj_add/del`、`switchdev_port_attr_set` 走到真实的 `switch_port_obj_add/del`、`switch_switchdev_attr_set`——与板上 bridge2 路径同构。
5. 判定在核内 RTNL 下逐项执行（`wc4_check`），末尾注销全部 netdev（避免 guest IPv6/MLD 向不存在的数据面发包）。

### 6.2 门结果（`20_gates.log`，最终运行）

```
[1.824] wp12c4_harness: READY wp12c4sw0 ports=2 p0=eth1 id2 p1=eth2 id3
        mdb_set=en7581_ops_mdb_set [en7581_fp] mdb_update=en7581_ops_mdb_update [en7581_fp]
        flood=en7581_ops_update_mc_flooding [en7581_fp]
G0  mac->mdb allocated (mdb_set non-NULL)                      PASS
G1  PORT_MDB add -> ATU insert                                 PASS  mask == BIT(p0)
G2  second PORT_MDB add -> read-back OR union                  PASS  mask == BIT(p0)|BIT(p1)
G3  PORT_MDB del -> remaining member persists                  PASS  mask == BIT(p1)
G4  last PORT_MDB del -> ATU entry erased                      PASS  no model entry
G5  HOST_MDB add -> CPU port bit                               PASS  mask == BIT(cpu)
G6  PORT_MROUTER -> UNM_FFP == BIT(p0)|BIT(cpu)                PASS  querier 路径
G7  PORT_MROUTER clear -> UNM_FFP == BIT(cpu)                  PASS
G7b no querier -> UNM_FFP follows port mcast-flood option      PASS  opts bit3
G8  negative control: non-switch dev -> -EOPNOTSUPP            PASS  no ATU write
G9  fdb_set/fdb_get round trip                                 PASS  fdb_get vid200 -> port id
RESULT fails=0
```

- **装载干净**：`Oops|Kernel panic|BUG:|soft lockup` 计数 **0**；`FAIL` 计数 **0**；唯一 `WARNING` 是基线同款 `dev_add_pack+0x104`（`packet_hook.ko` 装载告警，历次波次均有）。
- **G8 反证**：对不带 vendor 端口标记的普通 netdev 发 PORT_MDB，冻结 `switch_netdevice_is_port()` 拒绝，`switchdev_port_obj_add` 返回 `-EOPNOTSUPP`，模型 ATU 不变 → 证明 G1–G5 的写入确实经冻结分派到后端，而非恒真。
- **G9 回归**：同一冻结路径下 `fdb_set(vid200)` 后 `fdb_get`（0x89FE sub-11 契约）读回端口 id，说明既有 `+0x108/+0x110` 未受影响。

### 6.3 wp12v `fdb_set/fdb_get` 自测回归（`40_regression_wp12v.log`）

独立装载 `wp12v_selftest.ko`（不带 wp12c4 harness）：

```
type id=51 variant=39 fdb_set=en7581_ops_fdb_set [en7581_fp] fdb_get=en7581_ops_fdb_get [en7581_fp] (+0x108/+0x110)
sub11 key-fault ret=-22 -> PASS slot taken (key copy attempted)
sub11 mapped ret=0 desc=0000000b 00000000 out=a5a5a5a5 … -> PASS vendor-parity (ret 0, no ATU result: GSW absent)
```

→ 既有 FDB 槽位与冻结分派**无回归**。

### 6.4 QEMU 的证明边界

- 证明：三槽已填、`%ps` 指向后端真身、`mdb_set` 的 探测→回读→OR/AND→提交 序列在**真实冻结分派**下产生预期 ATU 写；`mdb_update`/`update_mc_flooding` 的 `UNM_FFP` 语义（querier/非 querier 两分支）；反证与 FDB 回归。
- 不证明：真实 EN7581 GSW 窗口下 ATU 命令的**实际可写/擦除时序**（QEMU 用 RAM 模型替代硅）；真实流量下的组播转发行为（数据面 qemu 不存在）。属板级任务（§7）。

---

## 7. 明确遗留与标记（gaps / marks）

| 编号 | 类型 | 内容 |
|---|---|---|
| C4-G1 | 板级待验 | 真实 ATU 命令（STATIC_EMP 探测是否破坏既有动态条目、STATIC_ENT 提交时序）仅板级可证；QEMU 为 RAM 模型 |
| C4-G2 | 语义标记 | 官方 `update_mc_flooding` 把每口结果折回自己的 opts 字并跨调用持久化；此处 `port->opts` 属冻结 `BR_MCAST_FLOOD` 路径，本后端只重编 `MFC.UNM_FFP`，故随后一次 0x89FE sub-8 `set_opts` 会重新断言该口配置值，直至下次路由器状态变化重算。无 MFC 地址猜测：`MT753X_MFC=0x10`、`UNM_FFP` 均取上游驱动常量 |
| C4-G3 | 契约歧义（已解决） | 冻结核心只接受 `PORT_MROUTER`（`switchdev_attr_set` 拒绝其余），`SWITCHDEV_ATTR_ID_BRIDGE_MC_DISABLED` 不会到达后端；`mdb->mc_disabled` 仅由核心在 mac 级 `mdb_update` 前写入。故 `update_mc_flooding` 的「无 querier」以 `active_ipv4/6` 为准，`mc_disabled` 不进判定（与官方后端一致） |
| C4-G4 | QEMU-only 缝 | `en7581_gsw_qemu_set_fp()`（`EXPORT_SYMBOL`）仅 QEMU 脚手架使用，板级路径无调用者；与 wp12c8c3 先例同 |
| C4-G5 | 保守子集 | `flush_vlan`（+0xd0）仍 NULL（非本波范围，`en7581_gsw_port_flush` 已覆盖 per-port VID 刷写） |

---

## 8. 回退

```sh
# 1) 回退源码（在 $R/en7581_fp 上，或 $W 上）
cd <en7581_fp 父目录>
patch -p1 -R < $S/switch/patches/wp12c4_mdb_offload.patch
# 2) 重建
$S/switch/tools/build_backend_module.sh -d <en7581_fp> -n en7581_fp
# 3) 期望 sha256 = 21435a37f0af8296b45a50d3b1a3ba270e2de464d9621ccef143a0c3b7cae2d0
```

回退后三槽回 NULL，`mac->mdb` 不再分配（`switch_type.c:441` 条件复原），行为与 wp12c3 基线一致。

---

## 9. 自检

| 检查 | 结果 |
|---|---|
| 冻结模块零改动 | `switch/` 全部文件未触碰（仅阅读） |
| 不碰他代理目录/共享 `$R/en7581_fp` | 只写 `$W` 四文件 + `$S` 交付物 + QEMU 资产；未写 `$R/en7581_fp` |
| `$K/Module.symvers` | `8d6da9db…6b7f`（前/后一致，夹具自证） |
| R-10 寄存器范围 | static_assert + WARN_ON_ONCE，仅 ARL/ATU `0x0000-0x0fff` 与 MFC `0x10` |
| 不重复加锁 | 复用 `fp->gsw_lock`，无新锁；全段 atomic 无睡眠 |
| QEMU 零 Oops | 计数 0（含 soft lockup）；仅基线 `dev_add_pack` WARN |
| 反证有效 | G8 `-EOPNOTSUPP` + 模型 ATU 不变 |
| 回归 | G9 + wp12v 独立自测均 PASS |
| 补丁可逆 | apply→逐字节一致、revert→pristine，实测 |
| 未同步 Windows | 是（仅服务器） |
| 零 git | 是 |
