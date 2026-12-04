# wp12c1 — 端口镜像（0x89F5 → `+0x158` / `+0x160`）实现报告（C1）

- 日期：2026-12-03
- 角色：F2（C1 port mirror）
- 范围：填补 `en7581_switch_type` 中原本为 NULL 的 `+0x158 set_mirror` 与
  `+0x160 set_mirror_port`，使 `net` 下发的 SIOCDEVPRIVATE `0x89F5` 真正到达硅片；
  构建 + QEMU 合同验证 + 回归。
- 结论先行：**两槽已实现、构建稳定、QEMU 46/46 PASS、0 Oops、fdb_get 回归 PASS**；
  冻结 `switch/` 零改动；内核 `Module.symvers` 与参考 sha256 一致。
- **修订 r2（2026-12-03，本版）**：按用户指令撤销 lan4 专门保护（§lan4 保护撤销）；
  `EXPORT_SYMBOL_GPL(en7581_fp)` 移出生产补丁，另立 staging-only 补丁
  `wp12c1_qemu_export.patch`。旧版 36/36 的表格与哈希保留供追溯，凡与 r2 冲突
  之处均已标注「已被 r2 取代」。
- 私有工作副本：`$W/en7581_fp_work_c1`（共享 `$R/en7581_fp` 未改动，本波不合并）。

路径约定：

| 符号 | 路径 |
|---|---|
| `$R` | `/home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod` |
| `$W` | `$R/en7581_fp_work_c1`（本波私有副本） |
| `$S` | `$R/realdevice_merge/staging/wp12` |
| `$K` | `/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev` |
| `$V` | `/home/free/xg-040g-md/fwdfast_rea/work/rootfs/lib/modules/5.6.3/drivers/net/switch.ko`（官方 7.26beta7） |

---

## §0 冻结契约：实际实现的槽签名

`$R/switch/switch.h:366-369`（冻结，未改）：

```c
int  (*set_mirror)(struct switch_mac *mac, u32 mirror, u32 flags);      /* +0x158 */
int  (*set_mirror_port)(struct switch_port *port, u32 enable,
                        u32 ingress, u32 mirror_port);                  /* +0x160 */
```

调用点（冻结，未改）：

| 调用点 | 文件:行 | 传参 |
|---|---|---|
| 主设备 `0x89F5` | `switch/switch_port.c:2255-2262` | 从 `ifr_data + 8` 取 `args[0]/args[1]` → `set_mirror(mac, args[0], args[1])`；**返回值被丢弃** |
| 端口设备 `0x89F5` | `switch/switch_port.c:1893-1897` | `desc[0]=sub`（bit0 enable、bit1 ingress），`desc[1]=arg` → `set_mirror_port(port, sub&1, (sub>>1)&1, arg)`；**返回值被丢弃** |

> **语义要点（影响验收口径）**：两条 ioctl 路径都**不回传后端返回值**，与
> 厂商 `$V` 的 `switch_ioctl`（0x74ec 段）/`switch_port_ioctl`（0x106800 段）逐字一致。
> 因此 `-EEXIST` / `-EINVAL` **只能**通过直接调用槽函数观测；ioctl 层只能验证
> 「分派到达 + 硅片状态改变」。QEMU 门禁据此分成 d（分派）/ r（返回码）两组。

---

## §1 寄存器用法（与上游 `mt7530.c:2076/2114` 对齐）

| 寄存器 | 偏移 | 字段 | 用途 |
|---|---|---|---|
| `MT7531_CFC` | `0x04`（ARL 块） | `MT7531_MIRROR_EN` = BIT(19)；`MT7531_MIRROR_PORT_MASK` = GENMASK(18,16) | 全芯片唯一监视口 |
| `MT7530_PCR_P(p)` | `0x2004 + p*0x100` | `PORT_TX_MIR` = BIT(9)；`PORT_RX_MIR` = BIT(8) | 每端口方向位 |

- 两者都是**读改写**：`CFC` 的 bit7..0 是 `MT7531_CPU_PMAP`，PCR 的其余字段
  （`PCR_MATRIX` bit16..23、`PORT_VLAN` bit0..1、`PORT_SPEC_TAG` bit5、
  `PORT_PRI` bit24..26、`EG_TAG` bit28..29）本文件其它代码在写，互不重叠；
  QEMU r17 用例专门断言 `CPU_PMAP` 在所有镜像读改写后保持不变。
- **EN7581 窗口**：`0x04` 与 `0x2004..0x2604` 都 < `EN7581_GSW_REG_MAX`(0x7ffc)，
  且**不在**受保护的 Music 窗口 `0x6000..0x60ff` 内；`gsw_valid_off()` 放行。
  实现使用 `gsw_rd/gsw_wr/gsw_rmw` + `fp->gsw_lock`，与本文件其它寄存器序列一致；
  `type->read/write`（0x89F8/0x89F9）路径的 `gsw_valid_off()` 闸门不受影响。
- 上游语义完整保留：**每芯片只有一个监视口**；重复项 `-EEXIST`；监视口冲突
  `-EEXIST`；最后一个源端口删除后自动清 `MIRROR_EN`。驱动侧状态
  `fp->mirror_rx` / `fp->mirror_tx` 位图与上游 `mt7530_priv.mirror_rx/tx` 同构。

### 1.1 管理口 / CPU 口保护

| 端口 | GSW id | 判据 | 处置 |
|---|---|---|---|
| CPU/管理汇聚 | 6 | `EN7581_GSW_CPU_PORT` | `-EINVAL` + `pr_info_ratelimited` |
| lan4（板级管理口） | 4 | `EN7581_GSW_MGMT_PORT`（本板 DTS `reg=4`，内部 PHY 12） | `-EINVAL` + `pr_info_ratelimited` |
| 其它越界 | ≥7 | `port >= EN7581_GSW_NUM_PORTS` | `-EINVAL` |

监视口与源端口两侧都做同一检查；QEMU r4/r5/r6/r7/r8/r11 覆盖。
> **已被 r2 取代**：上表 lan4 一行作废，见「§lan4 保护撤销」。

---

## §lan4 保护撤销（r2，2026-12-03）

### 用户指令（逐字）

> 「不用专门保护lan4，有问题定位可以走串口」

### 理由（与厂商一致性）

| 依据 | 说明 |
|---|---|
| 厂商后端无此判断 | 官方 alder `ppe_ops_set_mirror()`（`alder_eth.ko` 0x10234）只按端口参数编程，没有「管理口不可参与镜像」的检查 |
| R-01 官方行为为准 | 本项目的裁定原则是「未知行为 → 先 REA → 以官方 RouterOS 二进制行为为准」。板级额外加的保护会造成**永久性行为偏离**，且没有任何官方证据支持 |
| 可恢复性 | 板子只跑 RAM-only 镜像，最坏情况可用串口 + 继电器恢复；错误的镜像配置是可诊断的，不是致命的 |
| 结构性 vs 策略性 | CPU 口（6）是**结构性**拒绝：它是到主机的汇聚通道，DSA 从不把它注册成用户端口，镜像进/出它没有硅片语义。lan4 则纯属**策略**，用户已明示撤销 |

### 具体改动

| 位置 | 改动 |
|---|---|
| `en7581_gsw.c` 镜像段 | 删除 `EN7581_GSW_MGMT_PORT` 定义及其注释块 |
| `gsw_mirror_port_ok()` | 只剩 `port < EN7581_GSW_PORTS && port != EN7581_GSW_CPU_PORT`；lan4 与 lan2/lan3 同等对待 |
| `en7581_gsw_set_mirror()` | 删除 `sel == EN7581_GSW_MGMT_PORT` 分支；日志由 `CPU/management` 改为 `the CPU port` |
| `en7581_gsw_set_mirror_port()` | 同上改词；行为由 `gsw_mirror_port_ok()` 覆盖 |
| 注释 | 全部提到「management port / MGMT / lan4 受保护」的措辞改写：CPU = 结构性拒绝，lan4 = 按用户指令**故意不保护** |

### r2 门禁矩阵（lan4 放行、CPU 仍拒）

| # | 用例 | r2 期望 | r2 实测 |
|---|---|---|---|
| r4 | monitor = CPU6 | `-EINVAL` | **PASS** `-22` |
| r5 | 有源端口时 monitor = lan4(4) | `-EEXIST`（单监视口规则），**不是** `-EINVAL` | **PASS** `-17` |
| r6 | monitor = 7（越界） | `-EINVAL` | **PASS** `-22` |
| r7 | source selector = CPU6 | `-EINVAL` | **PASS** `-22` |
| r8 / r8b | source selector = lan4(4)，再经端口槽删除 | `0` + `PCR(4)` RX 置位/清除 | **PASS** `PCR(4)=0x00400100` → `0x00400000` |
| r11 / r11b | 端口槽 lan4 add/del ingress | `0` + `PCR(4)` RX 置位/清除 | **PASS** 同上 |
| r18 / r18b | 仅编程监视口 = lan4(4) | `0` + `CFC` enable mon4 | **PASS** `CFC=0x000c0040` |
| r19 | 端口槽传 CPU id 6（栈上描述符） | `-EINVAL`，`PCR(6)` 不动 | **PASS** `-22`、`PCR(6)=0x001c0001` |

> r5 的口径说明：lan4 作为**监视口**在已有监视目标且存在源端口时返回 `-EEXIST`，
> 这是上游 mt7530「每芯片单监视口」的通用规则，与端口保护无关；撤销保护后
> **不会再出现因 lan4 而返回的 `-EINVAL`**。

---

## §2 0x89F5 线协议（REA 依据）

| 来源 | 证据 |
|---|---|
| `net` 端口侧发送 | `nova/bin/net` `0x174f28`：`ifreqDataIoctl(ifname, {byte@+0xf4 \| byte@+0xf5<<1, monitor}, 0x89f5)`，`monitor` 来自 `FUN_00060d88`（交换机存储 `+0xf8` 为 0 时送 `-1`） |
| `net` 主设备侧发送 | 同函数 `0x174f28` 收尾；`FUN_000f5048` 走 `libumsg.so` 的 `nv::ifreqDataIoctl`，该函数把 `{u8 enable; u32 selector; u16 hw_port; u8 monitor}` 共 12 字节放在 `ifr_data+8`，命令字 `0x89f5` |
| 库实现 | `libumsg.so:0x4e7c4`：`strncpy(ifr_name)` → `ifr.ifr_data = user_ptr` → `ioctl(fd, cmd, &ifr)` |
| 厂商内核取参 | `$V` `switch_ioctl` `0x74ec`：`copy_from_user(sp+0x60, ifr_data+8, 8)` 后 `(*slot13)(mac, w1, w2)`；`switch_port_ioctl` `0x106800`：`desc[0]/desc[1]` |
| CLI 校验串 | `net` 内含 `mirror-source/-target/-egress-target does not belong to switch`、`port mirroring not supported`、`mirror settings not supported on cpu port` —— 说明 CPU 口在用户态就已被拒绝，内核侧再兜一层 |

**后端解码规则**（`en7581_gsw.c`）：

- `args[0]`：bit0 enable、bit1 ingress、bit8..15 源端口选择子（`sel`）。
- `args[1]`（监视口）：`0xffffffff` 或最高字节全 1 → **关闭镜像**；
  否则若高 24 位非零则取 bit24..31，否则取 bit0..7。
- `sel` 取值为 RouterOS **端口表索引/存储键**，不是 GSW 端口号
  （`en7581_main.c` 记录：前面板 id 是 DTS `reg` 2/3/4，而 net 存储用 5..7）。
  因此**只有落在 `EN7581_GSW_USER_PMAP`（bit2/3/4）内的选择子才当作源端口**；
  其余（含 0）按「仅编程全芯片监视口」处理 —— 这正是官方 alder
  `ppe_ops_set_mirror`（`$R/.../alder_eth.ko` 0x10234）对端口参数的用法。
- `sel` 为 6（CPU）时 `-EINVAL` 并打印（结构性拒绝）。
  > **r1 → r2 变更**：r1 曾把 `sel == 4`（lan4）一并拒绝，属板级额外保护；
  > r2 已按用户指令撤销，lan4 现为合法源端口，见「§lan4 保护撤销」。

> 端口设备路径的源端口无歧义（`port->id`），前面板镜像的正常入口在这里。

---

## §3 改动清单

补丁：`$S/switch/patches/wp12c1_port_mirror.patch`（`-p1`，相对 `en7581_fp/`；
基线 = 本私有副本的 C1 前状态，即已含 wp12v 的 `fdb_get`）。

| 文件 | 改动 |
|---|---|
| `en7581_gsw.c` | 新增「port mirroring」整段（约 240 行，含 interface 注释）：`gsw_mirror_port_ok()`、`gsw_mirror_monitor()`、`gsw_mirror_target_locked()`、`gsw_mirror_port_bit()`、`gsw_mirror_add_locked()`、`gsw_mirror_del_locked()`、`en7581_gsw_set_mirror()`、`en7581_gsw_set_mirror_port()`；`en7581_gsw_apply_static()` 末尾清零 `fp->mirror_rx/tx` |
| `en7581_gsw.h` | 两条原型 |
| `en7581_fp.h` | `struct en7581_fp` 增加 `u32 mirror_rx; u32 mirror_tx;`（`gsw_lock` 保护） |
| `en7581_switch_ops.c` | `en7581_ops_set_mirror()` / `en7581_ops_set_mirror_port()` 薄包装；ops 表填 `.set_mirror` / `.set_mirror_port`；文件头 NULL 槽清单更新 |
| `en7581_main.c` | **r2 起不再改动**：`EXPORT_SYMBOL_GPL(en7581_fp)` 已移出生产补丁，见下方 staging-only 补丁 |

生产补丁 `wp12c1_port_mirror.patch` 新增行中 **`EXPORT_SYMBOL*` 计数 = 0**（脚本断言）。
QEMU 门禁用到的唯一导出单独成文：

| 补丁 | 用途 | 新增 `EXPORT_SYMBOL*` |
|---|---|---|
| `wp12c1_port_mirror.patch` | 板级生产补丁 | **0** |
| `wp12c1_qemu_export.patch` | 仅 QEMU 门禁（staging-only，绝不进板级镜像） | 1（`en7581_fp`） |

门禁二进制与生产二进制的差异**恰好就是这一行导出**：生产 ko 无
`__ksymtab_en7581_fp`/`__kstrtab_en7581_fp`，门禁 ko 有；尺寸差 440 B。
板级构建只应用生产补丁，由真板构建来验证生产产物。

`struct en7581_fp` 无 ABI 断言（`en7581_abi_check.c` 只断言 `switch_*` 结构），
新增字段安全。

---

## §4 构建

构建器：`$S/switch/tools/build_backend_module.sh`（外部模块 Kbuild，`-K $K`）。

| 项 | 值 |
|---|---|
| `$W/en7581_fp.ko`（**r2 生产产物，无导出**） | **1,236,192 B**，sha256 **`0ab4026ee723b2b65172bc8bd7a8e28118d51d82cb87ebce0f4b5e0ac0ed94ab`** |
| 门禁 ko（生产 + `wp12c1_qemu_export.patch`） | 1,236,632 B，sha256 **`d70295373ffeeaea745dfc554cc99ef7016f9fc870096c59f852077d652eaccc`**（`/tmp/g1/gatetree` 隔离树构建，未污染 `$W`） |
| ~~旧版 ko~~ | ~~1,237,088 B / `891af346…`~~ 已被 r2 取代 |
| `$K/Module.symvers`（构建后复验） | `8d6da9db5ce4ff59b5532d0db282842a2d023a1846e6c8a7a08d148c90476b7f` ✔ |
| `$W/Module.symvers`（r2） | 0 行（无导出）；门禁树 1 行：`en7581_fp` |
| 冻结 `$R/switch/switch.ko` | `1803b466370e3d70134b4cf26cbedaf5c95a6a6b1bf9483063de8c1c8b028071`（未改） |

槽重定位实证（`readelf -r`）：`.rela.data` 偏移 `0x2d0` → `en7581_ops_set_mirror`、
`0x2d8` → `en7581_ops_set_mirror_port`（`en7581_switch_type` 在 `.data+0x178`，
`+0x158`/`+0x160` 对应 `0x2d0`/`0x2d8`）。

---

## §5 QEMU 验证（S-5）

### 5.1 环境

| 项 | 值 |
|---|---|
| 内核 | `6.18.60 #140`，`Image.gz` sha `14d27265…e92e73` |
| DTB | `virt-qemu-2g2c.dtb` sha `7c1859f6…2e049d14` |
| initrd | `initrd-fp-p0-wp12c1.cpio` sha **`951f48433666ddf0474aa432797f3878761acaeb95bd47e2d655fa605f63c020`**（110,621,388 B；基座 `src.cpio` sha `56e2bcb9…f24984`，由 `wp12v/patch.py` 注入 `ros/en7581_fp.ko`（门禁 ko）、`ros/wp12c1_mirror.ko`、`ros/wp12v_selftest.ko`、`ros/wp12v_ioctl`） |
| 启动 | `-M virt -cpu cortex-a53 -m 2048 -smp 2`，端口 19974/25222/19970/19973/19971（与 wp12v/m3b 不冲突） |
| 官方用户态 | 与 wp12v 同一 RouterOS 7.26beta7 根文件系统 |

### 5.2 脚手架 `wp12c1_mirror.ko`（QEMU 专用，不进板级镜像）

`qemu -M virt` 无 GSW 窗口，`en7581_fp` 的 probe 不运行。脚手架因此：

1. 用 `__get_free_pages(order 6, __GFP_ZERO)` 造 256 KiB 合成寄存器窗，
   覆盖静态初始化与镜像代码触到的全部偏移（最高 `MT7530_CREV` 0x7ffc）；
   **不调用** `en7581_gsw_init()`（它会写 `SYS_CTRL` 0x7000，真片上等于复位）；
2. 填 `fp->dev/pdev/mac` 后把合成对象发布为模块全局 `en7581_fp`，
   调用冻结 `switch_init_add_overhead()`（port map 2/3/4）→ 类型解析、
   静态初始化、端口 netdev 全部走真实冻结代码；
3. 主设备走真实 `switch_ioctl()`，端口走真实 `ndo_siocdevprivate`（冻结
   `switch_port_create()` 安装的 ndo 表）；
4. 描述符放在**用户页**（`vm_mmap` + `copy_to_user`）—— arm64 PAN 会拒绝内核
   指针，这一步是脚手架自身的坑，已记录；
5. 用例结束后 `rmmod`，`15 s` 内确认无 Oops。

### 5.3 PASS/FAIL 表（console 摘录，`wp12c1/console.log`）

| # | 用例 | 期望 | 实测 |
|---|---|---|---|
| m0 | `%ps` 打印两槽 | 均指向 `en7581_fp` | **PASS** `+0x158=en7581_ops_set_mirror`、`+0x160=en7581_ops_set_mirror_port` |
| d1 | 主设备 ioctl 0x89F5 add（sel2/ingress→mon3） | ret 0；`CFC` enable+mon3；`PCR(2)` RX 位 | **PASS** `CFC=0x000b0040`、`PCR(2)=0x00400100` |
| d2 | 端口 ioctl 0x89F5 add（p2/egress→mon3） | ret 0；`PCR(2)` TX 位 | **PASS** `PCR(2)=0x00400300` |
| d3 | 端口 ioctl 删除 egress | ret 0；TX 位清 | **PASS** `PCR(2)=0x00400100` |
| d4 | 主设备 ioctl 关闭（`-1`） | `CFC`/`PCR` 清 | **PASS** `CFC=0x00000040`、`PCR(2)=0x00400000` |
| r1 | `set_mirror` 合法 add | 0 + 寄存器 | **PASS** |
| r2 | 重复 add | `-EEXIST` | **PASS** `-17` |
| r3 | 有源端口时改监视口 | `-EEXIST` | **PASS** `-17` |
| r4 | monitor = CPU6 | `-EINVAL` | **PASS** `-22` |
| r5 | monitor = lan4(4) | `-EINVAL` | **PASS** `-22` |
| r6 | monitor = 7（越界） | `-EINVAL` | **PASS** `-22` |
| r7 | source = CPU6 | `-EINVAL` | **PASS** `-22` |
| r8 | source = lan4(4) | `-EINVAL` | **PASS** `-22` |
| r9 | `set_mirror_port` p2 egress add | 0 + TX 位 | **PASS** |
| r10 | 重复 egress add | `-EEXIST` | **PASS** `-17` |
| r11 | lan4 作为源端口 | `-EINVAL`；`PCR(4)` 不动 | **PASS** |
| r12 | 删 p2 ingress | 0；RX 清、TX 保留 | **PASS** `PCR(2)=0x00400200` |
| r13 | 删 p2 egress | 0；无源端口→`CFC` 关闭 | **PASS** `CFC=0x00000040` |
| r14 | 仅编程监视口（无选择子） | 0 + `CFC` enable mon3 | **PASS** |
| r15 | 关闭哨兵 | 0；`CFC`/全部 PCR 清零 | **PASS** |
| r16 | CPU 口 `PCR(6)` | 无镜像位 | **PASS** `0x001c0001` |
| r17 | `CFC` bit7..0 `CPU_PMAP` | 保持 `0x40` | **PASS** |

> **上表为 r1（36 项）历史记录，已被 r2 取代**；其中 r5/r8/r11 三条 lan4 用例的
> `-EINVAL` 期望作废。r2 的 46 项结果见 §5.5。

**r1 总计：`RESULT pass=36 fail=0 -> PASS`；`rmmod` 后 25 s 观察窗口内 Oops/panic = 0。**
console 中唯一 WARNING 是**历史既有**的 `dev_add_pack+0x104`（packet_hook 装载时，
wp12v/wp12w 各波同样存在，与本改动无关）。

### 5.4 回归（fdb_get / G5 等价自检）

同一启动中先装 `wp12v_selftest.ko` 再装镜像脚手架：

```
wp12v_selftest: type id=51 variant=39 fdb_set=en7581_ops_fdb_set fdb_get=en7581_ops_fdb_get (+0x108/+0x110)
wp12v_selftest: sub11 key-fault ret=-22 -> PASS slot taken (key copy attempted)
wp12v_selftest: sub11 mapped -> PASS vendor-parity (ret 0, no ATU result: GSW absent)
wp12c1_mirror: RESULT pass=36 fail=0 -> PASS
```

用户态探针 `/ros/wp12v_ioctl wp12vsw0`（真实 socket ioctl）：

```
cmd 0x89fa ret=0 desc=00000000 ffffffff
cmd 0x89f0 ret=0 desc=00000027
cmd 0x89f1 ret=0 desc=ffffffff
cmd 0x89fe sub=9 ret=0 / sub=4 ret=0
key-fault ret=-1 errno=22 -> PASS_SLOT_TAKEN
mapped ret=0 out=a5a5… -> PASS_VENDOR_PARITY
PROBE_RC=0
```

`dmesg | grep -c "Internal error"` = **0**；`lsmod | grep -c wp12c1` = **0**（已卸载）。

---

### 5.5 r2 门禁复跑（2026-12-03，46/46 PASS）

| 项 | 值 |
|---|---|
| 内核 / DTB | 同 §5.1（`#140`、`virt-qemu-2g2c.dtb`） |
| initrd | `951f4843…f63c020`（110,621,388 B） |
| 端口 | SSH 19974 / dbgsh 25222 / REST 19970 / telnet 19973 / winbox 19971（与 wp12v、wp12z2、wp12c8c3 均不冲突） |
| 装载顺序 | packet_hook → xt_misc → phy_helper → switch → en7581_fp（**门禁 ko**）→ wp12v_selftest → wp12c1_mirror |
| 脚手架驻留 | 本轮**不再提前卸载**：脚手架全程驻留到 RouterOS 起来之后（见下方「脚手架补强」） |

结果：**`RESULT pass=46 fail=0 -> PASS`**（`evidence/gate_results.txt`，47 行含 RESULT）。

**门禁二进制 vs 生产二进制**：两者只差 `wp12c1_qemu_export.patch` 的那一行
`EXPORT_SYMBOL_GPL(en7581_fp)`（生产 1,236,192 B / 门禁 1,236,632 B，Δ440 B）。
`nm` 实证：生产 ko 只有 `B en7581_fp`，门禁 ko 另有 `r __kstrtab_en7581_fp`、
`r __kstrtabns_en7581_fp`、`r __ksymtab_en7581_fp`。门禁通过了 46/46，说明该导出
对镜像逻辑零影响；板级构建只应用生产补丁，由真板构建验证生产产物。

- lan4 放行三条：r8 `source=lan4(4)` → `ret=0`、`PCR(4)=0x00400100`；r11 `lan4 port4 add` → `ret=0`；r18 `monitor-only lan4(4)` → `CFC=0x000c0040`。
- CPU 仍拒三条：r4 `monitor=CPU6` → `-22`；r7 `source=CPU6` → `-22`；r19 端口槽 CPU id → `-22` 且 `PCR(6)=0x001c0001` 不动。
- 其余 r1 时代的检查全部保留并通过：合法 add、重复 `-EEXIST`、监视口搬移 `-EEXIST`、删 ingress 保留 TX、删 egress 关目标、`PCR(6)` 不动、`CPU_PMAP` 保持、`fdb_get` 回归。

**脚手架补强（QEMU-only，不属于生产补丁）**：r1 的门禁是运行期手动驱动、并在 RouterOS
起来之前就 `rmmod`，所以主设备 `ndo_start_xmit` 为空从未暴露。r2 让脚手架驻留到
bring-up 之后，RouterOS 给合成端口配了 IPv6，MLD 发包经冻结端口 ndo 落到主设备，
触发 `dev_hard_start_xmit+0x94` 的空指针（`pc=0`）。已在脚手架里补一个
`c1_ndo_start_xmit()`（消费 skb、返回 `NETDEV_TX_OK`，等价于「交换机 CPU 口收下并丢弃」），
补强后整轮 bring-up 0 Oops。

**驻留 + 卸载复核**：RouterOS 完整起来（`MikroTik 7.26beta7` 横幅）后，
`lsmod` 显示 `wp12c1_mirror`、`wp12v_selftest` 仍在；随后 `rmmod wp12c1_mirror`（rc=0）、
`rmmod wp12v_selftest`（rc=0），`dmesg` 记录 `wp12c1_mirror: unloaded` /
`wp12v_selftest: unloaded`，`dmesg | grep -c "Internal error"` = **0**。
用户态 `wp12v_ioctl` 探针在同一轮内复跑：`0x89fa/0x89f0/0x89f1/0x89fe` 全 ret=0，
`PASS_SLOT_TAKEN`、`PASS_VENDOR_PARITY`（`evidence/fdb_get_regression.txt`）。

唯一 WARNING 仍是历史既有的 `dev_add_pack+0x104`（packet_hook 装载时，与前几波一致），
以及合成端口的 `Caught tx_queue_len zero misconfig`（脚手架端口未设 `tx_queue_len`，
QEMU-only，不影响门禁判定）。

---

## §6 回滚

1. 反向应用补丁：`cd <en7581_fp 副本> && patch -p1 -R < $S/switch/patches/wp12c1_port_mirror.patch`
   （已在 `/tmp/c1applytest` 实测：apply 后与 `$W` 逐字节一致，revert 后回到 C1 前状态）。
2. 恢复旧 ko：本波前的 `$W/en7581_fp.ko` sha256 为 `2d91ac488649c5f2eb02cc875a6d9497f5b0c41ef2d8c40039f3e59a216beb4d`
   （wp12v 产物，已记录于 `wp12v_switch_backend_impl.md` §6.2）。
3. 冻结 `switch/` 未改，无需回滚；内核 `Module.symvers` 已复验为参考值。

---

## §7 语义差与遗留（需 lead 裁定/知悉）

| 项 | 说明 | 影响 |
|---|---|---|
| ~~`EXPORT_SYMBOL_GPL(en7581_fp)`~~ | **r2 已解决**：该导出移出生产补丁，单独放在 staging-only 的 `wp12c1_qemu_export.patch`；生产补丁新增 `EXPORT_SYMBOL*` = 0 | 已关闭 |
| 端口选择子语义 | `args[0]` bit8..15 是 net 的端口表索引（存储键 5..7），不是 GSW id。后端只在选择子落在 `USER_PMAP` 时才当源端口，否则按「仅编程监视口」处理 | 中：若官方 net 在真实板上从不发端口设备路径，则 master 路径的「按端口镜像」可能不生效，需要 boot 级复核（QEMU 无法证明 net 的实际选择子） |
| ~~管理口 lan4 保护~~ | **r2 已撤销**：按用户指令 2026-12-03「不用专门保护lan4」，与官方 alder 行为对齐（官方本就无此检查）；lan4 现为普通前面板端口，见「§lan4 保护撤销」 | 已关闭 |
| `switch.ko` 屏蔽返回码 | 两条 ioctl 都不回传 `-EEXIST/-EINVAL`，RouterOS 侧只能看到 ret 0。这是厂商行为，**不是**本波引入 | 已按此口径验收 |
| 板级未验证 | 真片 `MT7531_CFC`/`PCR` 写入效果、`AGC LOCAL_EN`（本后端已在两处 setup 中置位）与镜像的实际转发效果，需 Boot 级复核 | 待上板 |

---

## §8 交付物与哈希

| 交付物 | 路径 | sha256 |
|---|---|---|
| 后端补丁（生产，**0 导出**） | `$S/switch/patches/wp12c1_port_mirror.patch` | 见 SHA256SUMS.wp12c1（r2） |
| staging-only 导出补丁 | `$S/switch/patches/wp12c1_qemu_export.patch` | 见 SHA256SUMS.wp12c1（r2） |
| 后端 ko（生产，无导出） | `$W/en7581_fp.ko`（1,236,192 B） | `0ab4026ee723b2b65172bc8bd7a8e28118d51d82cb87ebce0f4b5e0ac0ed94ab` |
| 门禁 ko（含导出） | `/tmp/g1/gatetree/en7581_fp/en7581_fp.ko`（1,236,632 B） | `d70295373ffeeaea745dfc554cc99ef7016f9fc870096c59f852077d652eaccc` |
| QEMU 脚手架源码 | `$S/switch/wp12c1_qemu/{Makefile,wp12c1_mirror.c}` | 见 `SHA256SUMS.wp12c1` |
| QEMU 脚手架 ko | `$S/switch/wp12c1_qemu/wp12c1_mirror.ko` | 见 SHA256SUMS.wp12c1（r2） |
| QEMU 启动脚本 | `$S/switch/wp12c1_qemu/wp12c1_run.sh` | 见 SHA256SUMS.wp12c1（r2） |
| QEMU 证据 | `$S/switch/wp12c1_qemu/evidence/{console.log,gate_results.txt,fdb_get_regression.txt,unload_tail.txt}` | 见 SHA256SUMS.wp12c1（r2） |
| ~~旧脚手架 ko~~ | ~~`ff40291f…`~~ 已被 r2 取代 | — |
| QEMU initrd | `/home/free/xg-ros/build/wp12c1/initrd-fp-p0-wp12c1.cpio` | `951f4843…f63c020` |
| console | `/home/free/xg-ros/qemu-xg/wp12c1/console.log` | 见 `SHA256SUMS.wp12c1` |

---

## §9 自检

| 项 | 结果 |
|---|---|
| `set_mirror` / `set_mirror_port` 非 NULL 且指向本后端 | ✔（QEMU m0 + `readelf -r`） |
| `CFC` / `PCR` 读改写不破坏 `CPU_PMAP` 与 PCR 其它字段 | ✔（r17；PCR 掩码互斥已核对） |
| 上游语义：单监视口、`-EEXIST`、删空自动关 | ✔（r2/r3/r10/r13） |
| CPU 口（6）拒绝 + 记日志 | ✔（r4/r7/r19，结构性拒绝） |
| lan4（4）放行（源/监视口/端口槽） | ✔（r8/r8b/r11/r11b/r18/r18b） |
| 生产补丁新增 `EXPORT_SYMBOL*` = 0 | ✔（生成脚本断言 + `nm` 无 `__ksymtab_en7581_fp`） |
| 越界端口拒绝 | ✔（r6） |
| 驱动侧 `mirror_rx/tx` 状态与硅片一致、随静态初始化清零 | ✔（代码 + r12/r13） |
| `Module.symvers` 参考 sha256 | ✔ `8d6da9db…476b7f` |
| 冻结 `switch/` 零改动 | ✔（`switch.ko` 哈希未变） |
| 补丁 apply/revert 可逆 | ✔（r2 重新验证：生产补丁单独 → 与 `$W` 逐字节一致、回退到 C1 前基线；叠加 staging 补丁 → 恰好 = `$W` + 一行导出；反向回退仍逐字节回到基线） |
| QEMU 0 Oops | ✔（含 `rmmod` 后 25 s 观察窗） |
| fdb_get 回归 | ✔（内核 selftest + 用户态探针） |
| 未同步 Windows、未改共享 `$R/en7581_fp` | ✔ |
| 冻结模块 / 官方二进制未改 | ✔（`switch/` 零改动，`switch.ko` 哈希不变） |
| 板子未上电、无 git | ✔ |
