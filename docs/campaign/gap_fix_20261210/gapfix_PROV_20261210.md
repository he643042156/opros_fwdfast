# W-PROV 缺口修复报告：平台 proc/sys 提供者（G17–G20）

- 日期：2026-12-10
- 波次：W-PROV（GAP-FIX 战役批次 2）
- 范围：G17 `/proc/net/arpn`、G18 `/sys/kernel/boot_part_size`、G19 `written_sectors`、G20 `ros_*prbs`
- 方法：S-7 步骤 ①②③（REA 伪代码 → 恢复源码 → QEMU 冒烟）。**无上板、无 git commit/push、未触碰其他波次目录与 AX3 QEMU（pid 162848）。**
- 证据基线：`userspace_contract_gap_audit_20261210.md`（sha256 `aab07f09…`）；官方 7.26beta7 内核镜像 `work/kernel726/Image726.elf`（sha256 `2c79f464b5857123443de79d5f8914e713441ae3d14deb6a0ffef4dc978baa86`，REA 语料 `work/kernel726/pseudo_*`）。运行时 VA 基址为 `0xffff800008080000`（ELF VA = 运行时 VA − 基址；由 seq_ops 指针 `0xffff8000086ab3c4` → `0x6ab3c4` 与 `arp_tbl` adrp `0xb239b8` 交叉核对）。
- GPL 核查：GPL 包仅含 `bridge2`、`l2tp`、`xt_misc` 三棵厂商源码（`gpl/`），**不含内核核心补丁**；四个提供者全部落在厂商内核核心/驱动补丁里，故以 7.26 官方 vmlinux REA 为唯一行为来源（R-01）。

---

## 0. 结论摘要

| 缺口 | 判定 | 我方落点 | QEMU |
|---|---|---|---|
| G17 `/proc/net/arpn` | **原本已存在（审计误判）**：`roscompat.ko` 自更早波次即提供，Boot 日志 `roscompat: … arpn/proc ready`；本波按厂商 REA 逐字段核对，并修复 proxy-ARP（pneigh）行缺陷 | `roscompat.ko`（补丁 `roscompat_arpn_pneigh.patch`）+ `ros_prov.ko` 无告警后备实现（`arpn=1`，默认 0） | PASS：6 列格式、state 0x2/0x8、pneigh 0x80 行均被消费者解析器接受 |
| G18 `/sys/kernel/boot_part_size` | 新提供 | `ros_prov.ko` | PASS：0644、`%d` 无换行、初值 0；写 4194304 通过，写 123 拒绝 |
| G19 `written_sectors` | 新提供 | `ros_prov.ko`（mtd notifier + `mtd_write_oob` kretprobe） | PASS：mtdram 写 8 KiB 后 `written_sectors=8`（writesize=1，回落 shift 10） |
| G20 `ros_prbs` / `ros_phy_prbs` | 新提供 ABI 与注册接口；**官方 EN7581 无提供者，按官方语义默认不建文件** | `ros_prov.ko`（默认无后端 → 无文件；`prbs_selftest=1` 仅 QEMU 验证格式） | PASS：默认 ENOENT（官方奇偶）；selftest 下内容 `1 1000000000 0 0` / `1 1250000000 0 0`，store 0/1/2 可用 |

关键修正（诚实记录）：**G17 并非缺失项**。审计报告 §G17–G20 的“内核树无”只检索了 `work/fwdfast_kmod` 与两棵内核树，未核对 `drivers/misc/roscompat/roscompat_fastpath.c`；#149 `roscompat.ko` 与现行 initrd 均带 `/proc/net/arpn`。本波没有重复造轮子，而是用 7.26 REA 验证其 ABI 并修掉一个真实缺陷（pneigh 行被误当成 `struct neighbour` 解析，可能读到垃圾字段）。

---

## 1. 证据源与方法

### 1.1 官方内核侧（REA）

对象：`work/kernel726/Image726.elf`（7.26beta7 arm64 vmlinux，非 stripped）。REA 会话模式：`REA_GHIDRA_CHECKPOINT_DIR=work/kernel726/prov_rea/checkpoint`、`REA_GHIDRA_STARTUP_TIMEOUT_MS=1800000`。伪代码与反汇编证据落在 `PROV/evidence/rea/`、`PROV/evidence/excerpts/`。

> 注：`pseudo_core` 既有语料对应早期 Image726.elf（sha `7d6c4071…`），本波关键函数另行对当前 sha `2c79f464…` 重新 REA；反汇编摘录同时标注为 objdump cross-check（R-07：先 REA，后交叉核对）。

| 项 | 厂商函数（ELF VA） | 证据文件 |
|---|---|---|
| G17 注册 | `arp_net_init` 0x6ab320；`proc_create_net_data` 参数 ops 表 0x8582f8（arp）/0x858318（arpn） | `excerpts/g17_arp_init_exit_start.dis` |
| G17 start | arpn 包装 0x6ab3a0（flags `0x10004`）；arp 包装 0x6ab3c4（flags `4`） | 同上 |
| G17 show | 共享 show 0x6ab948：`tst flags,#0x10000` 选 State/Flags；neigh 行 0x6abae4；pneigh 行 0x6ab9d8/0x6abb30 | `excerpts/g17_arpn_show.dis` |
| G18 show/store | `boot_part_size` show 0x541698（`sprintf("%d")`）；store 0x541634（kstrtoull + 范围/对齐/rb_nand 门） | `rea/decomp_0x541698.json`、`decomp_0x541634.json` |
| G18 创建/布局 | 创建 0x5416f0（两次 `sysfs_create_file_ns(kernel_kobj)`）；NAND 布局 0x541754（boot_part_size 作为 Boot 分区大小） | `rea/decomp_0x541754.json`、`excerpts/g18_nand_provider.dis` |
| G19 计数 | `mtd_write_oob` 0x52b31c：`mtd[0x3b8] += ops->retlen`（0x52b3a0..0x52b3ac） | `rea/decomp_0x52b31c.json`、`excerpts/g19_mtd_write_oob.dis` |
| G19 展示 | show 0x52a990：`sprintf("%llu\n", mtd[0x3b8] >> (mtd[0x30] ?: 10))` | `rea/decomp_0x52a990.json`、`excerpts/g19_written_show.dis` |
| G20 厂商 ABI | `prestera_dx_mac.ko`：`ros_prbs_show` 0x178cd0、`ros_phy_prbs_show` 0x1789e0、`ros_prbs_store` 0x177da0、`ros_phy_prbs_store` 0x178ba8 | `evidence/consumers/`（4 个 REA 伪代码） |

结构体布局依据：厂商 5.6.3 `struct mtd_info` 的 `writesize_shift` 位于 +0x30、`flags` 位于 +4（`/home/free/ros-work/linux-5.6.3/include/linux/mtd/mtd.h`；REA show 0x52a990 与 `mtd_write_oob` 的 `ldr w3,[x0,#4]; tbz #10` 完全吻合）。`mtd[+0x3b8]` 为厂商新增 u64 字段（字节计数）。

### 1.2 官方用户态消费者（ABI 由解析代码定义）

| 提供者 | 消费者与 REA 函数 | 解析行为 |
|---|---|---|
| G17 | `nova/bin/net` `FUN_00050858` | 开 `/proc/net/arpn`，失败回退 `/proc/net/arp`；`fgets` 丢弃首行；`sscanf("%s %s %s %s %s %s")` 必须 6 项；第 3 项 `sscanf("0x%x")`；由 `(flags&0xde)`/`(flags&0xc2)` 派生两个布尔字段 |
| G18 | `libumsg` `nv::getMainPartSize` 0x5eaa0；`sbin/sysinit` 0x17458；`partd` 0x1357c；`sys2` 0x1e5a4；`lcdstat` 0x2ddc8；`installer` 0x14194/0x29314（**写**）/0x30fd4；`nandfix` 0x10240；`mode` 0x1808c（stat `/sys/kernel/partitions`） | `readFile` 全文 + `atoi`；非 0 → 选 `/dev/mtd1`（否则 mtd0）；installer 用 `nv::writeFile` 写入靴分区大小 |
| G19 | `sys2` 0x1f304/0x1e5a4；`sysinit` 0x169d8；`lcdstat` 0x2ddc8；`installer` 0x30fd4；`nandfix` 0x10240 | 逐 mtd0..mtd19 读 `written_sectors`，空读即停，`strtoull(...,10)` 求和（u64）；sys2 另以 `/proc/diskstats` 第 10 字段回退 |
| G20 | `nova/bin/net` 0x661b0（写）/0x6cfb0（读）；路径格式串 `"phy_\0/sys/devices/virtual/net/%s/ros_%sprbs"`（net 文件偏移 1553431） | 读 4 个数字（`operator>>` 4 次）；写一个十进制整数 |

### 1.3 GPL 源码结论

`gpl/` 只有 `bridge2`、`l2tp`、`xt_misc`，无 `net/ipv4/arp.c`、`drivers/mtd/*`、`drivers/mtd/nand/*` 或以太网 PRBS 驱动补丁；`/home/free/ros-work/linux-5.6.3` 为 vanilla 5.6.3（无 `arpn`/`boot_part_size`/`written_sectors` 字样），只能用于结构体布局佐证。结论：四者均须按 7.26 vmlinux 行为恢复。

---

## 2. 逐提供者 ABI 与实现

### 2.1 G17 `/proc/net/arpn`

**厂商 ABI（Image726.elf）**

- 路径：`/proc/net/arpn`（0444；同批还注册 `/proc/net/arp`）。
- 首行（header，消费者丢弃）：`IP address       HW type     State       HW address            Mask     Device\n`（格式串 0x905da0 `"IP address       HW type     %s       HW address            Mask     Device\n"`，arpn 传 `"State"`@0x905d88；arp 传 `"Flags"`@0x905d90）。
- 邻居行（格式串 0x905e38）：`"%-16s 0x%-10x0x%-10x%-17s     *        %s\n"`；第 3 列 arpn = **原始 `n->nud_state`**，arp = `arp_state_to_flags()`。
- proxy（pneigh）行（格式串 0x905e10）：`"%-16s 0x%-10x0x%-10x%s     *        %s\n"`；第 3 列 arpn = `NUD_PERMANENT`（0x80），MAC 固定 `00:00:00:00:00:00`，设备名缺省 `*`。
- start 标志：arpn `NEIGH_SEQ_SKIP_NOARP|0x10000`；arp 仅 `NEIGH_SEQ_SKIP_NOARP`。

**我方现状与处置**

1. `roscompat.ko` 已提供 `/proc/net/arpn`（`drivers/misc/roscompat/roscompat_fastpath.c`，`proc_create_net`）。本波发现并修复其 pneigh 缺陷：原 `rs_arpn_show()` 不检查 `NEIGH_SEQ_IS_PNEIGH`，proxy 条目会被当作 `struct neighbour` 读取越界/垃圾字段。
2. 补丁：`PROV/src/roscompat_arpn_pneigh.patch`（+27 行，独立可回退）：新增 `rs_arpn_format_pneigh()`（state=0x80、零 MAC）并在 show 中按 `state->flags & NEIGH_SEQ_IS_PNEIGH` 分派。已应用到 #149 树与两棵参照树：
   - `work/kernel149/linux-6.18.60-149-src/.../roscompat_fastpath.c` → sha256 `a13ee005…`
   - `ros-kernel/linux-6.18.60-realdev/...` → sha256 `a13ee005…`（与 #149 完全一致）
   - `ros-kernel/linux-6.18.60/...` → sha256 `d270fd64…`
3. `ros_prov.ko` 内保留一份**无告警后备实现**：`arpn` 模块参数默认 0（roscompat 拥有该路径）；`arpn=1` 时先用 `kern_path("/proc/net/arpn")` 探测，存在则 defer，绝不触发 `proc_register()` 的重复名 `WARN(1)`（首轮 QEMU 曾触发该告警，已修正并留证）。

**QEMU 证据**（消费者镜像解析器 `prov_parse_test`，见 §3）：普通行 `state=0x2`（NUD_REACHABLE）、`state=0x8`（NUD_STALE）均被 6 列解析接受；执行 `ip neigh add proxy 10.0.2.88 dev eth0` 后出现
`10.0.2.88  0x1  0x80  00:00:00:00:00:00  *  eth0`，证明 pneigh 修复生效且与厂商 REA 一致。

### 2.2 G18 `/sys/kernel/boot_part_size`

**厂商 ABI（REA）**

- 位置/属性：`kernel_kobj` 下 `boot_part_size`，mode 0644（attr 结构 0xb06bb8，show 0x541698，store 0x541634）；同一路径还创建 `/sys/kernel/partitions`（**本波刻意不建**，见下）。
- show：`sprintf(buf, "%d", value)` —— **无尾随换行**（格式串 0x89b8de 为 `"%d"`）。
- store：`kstrtoull(buf, 0, &val)`；合法条件：`0x200000 ≤ val ≤ 0x1000000`（2–16 MiB，含端点）且 `val & 0x3ffff == 0`（256 KiB 对齐）且 RouterBOARD NAND 对象（`DAT_00bbbf70`）非空；成功后把 u32 写入全局并返回 count，否则 `-EINVAL`。
- 初值：BSS 初值 0；`0x541754` 的 NAND 布局函数把该值当作 Boot 分区字节大小（值非 0 才创建 `RouterBoard NAND %u Boot`），负值哨兵回落 4 MiB/6 MiB。官方 installer（0x29314）通过 `nv::writeFile` 写入该文件，随后操作 `/dev/flash`。

**我方实现（ros_prov.ko）**

- `sysfs_create_file(kernel_kobj, &boot_part_size)`，0644；show `sysfs_emit(buf, "%d", (int)value)`（保持无换行）；store 复用厂商全部校验；门控从 `rb_nand != NULL` 适配为「至少一个 MTD 已注册」（`ros_mtd_count > 0`，EN7581 的 spi-nand 即该对象）。
- 初值 0（与厂商 BSS 初值一致，不伪造）。本板 DTS（bl2/ubi）没有厂商 DTB 的 `boot_part_size` 属性，值保持 0 直到官方 installer 写入——消费者 `atoi("")`/`atoi("0")` 语义等价。
- **不创建 `/sys/kernel/partitions`**：`nova/bin/mode` 的 0x1808c 用 `stat("/sys/kernel/partitions")` 选择平台行为（存在→返回 1；否则读环境 `parts`）。在 EN7581 上伪造该文件会改变 mode 的分支，故只提供 `boot_part_size`，并在报告中显式记录该取舍。
- 官方规格的 `/sys/kernel/partitions`（show 0x5416c4、store 0x541914，值 1..8）已完整留证，若后续平台确需可再启用。

**QEMU 证据**：初值 `raw="0" len=1 last=0x30`（无换行，与厂商一致）；`echo 4194304 >` 成功并读回 `"4194304"`；`echo 123 >` 返回失败（EINVAL）。解析器镜像消费者逻辑给出 `atoi=4194304 -> /dev/mtd1`。

### 2.3 G19 `written_sectors`

**厂商 ABI（REA）**

- 位置：每个 `/sys/class/mtd/mtdN/written_sectors`，mode 0444（attr 表 0xb053f8，show 0x52a990，无 store）。
- 计数语义：`mtd_write_oob()` 在调用驱动写函数后执行 `mtd_info[+0x3b8] += ops->retlen`（**累加实际写出的字节数**；早退错误路径不计数；驱动错误但 retlen 非 0 时厂商仍累加）。
- 展示语义：`value = bytes >> writesize_shift`（`mtd_info+0x30`；为 0 时回落 shift 10）。即单位是 **writesize 单元**（NAND 2048 字节页 → 1 页 = 1；mtdram writesize=1 → 1 KiB 单元）。
- 消费者：sys2/sysinit/lcdstat/installer/nandfix 对 mtd0..mtd19 的空读停止求和（u64），不参与写语义。

**我方实现（ros_prov.ko）**

- `register_mtd_user()` 遍历既有 MTD 并跟踪后续增删；每设备 `device_create_file(&mtd->dev, &written_sectors)`，0444。
- 诚实计数：`register_kretprobe(&ros_mtd_krp)` 挂在 `mtd_write_oob`；entry 记录 `mtd`（arg0）与 `ops`（arg2），return 读取 `ops->retlen` 并 `atomic64_add` 到该 mtd 的私有计数。与厂商行为逐点等价（早退路径 `retlen` 已清零，故无条件累加亦等价）。**不伪造任何值**：RAM-only 启动且无真实 MTD 写时恒为 0；只有真实 `mtd_write_oob` 才推进。
- 展示：`writesize_shift ?: 10`，`sysfs_emit("%llu\n")`，与厂商一致。
- kretprobe 注册失败时仅告警并继续（计数保持 0，属诚实降级）。

**QEMU 证据**：mtdram 仅有 mtd0（writesize=1）；写 `/dev/mtdblock2`（devtmpfs 指向 mtd0）8 KiB 前 `written_sectors=0`，`dd bs=1024 count=8` 后为 `8`（8192>>10）。`prov_parse_test` 按 sys2 逻辑求和得到 8。

### 2.4 G20 `ros_prbs` / `ros_phy_prbs`

**厂商 ABI（REA：prestera_dx_mac.ko）**

- 路径：`/sys/devices/virtual/net/<if>/ros_prbs` 与 `.../ros_phy_prbs`（`net` 的格式串用前缀 `""` 与 `"phy_"` 拼接；README 中的 `%sprbs`）。
- 内容：`"%u %llu %llu %llu\n"` —— `state`（u32）、`speed/clock`（u64，按端口模式取 0 / 1.25e9 / 3.125e9 / 25.8e9 等）、`counter2`（u64）、`counter3`（u64）。phy 变体来自 Clause45 `4.0xf030/31/32/33/37/38/39` 的 TX/RX/ERR 统计；MAC 变体来自 Prestera 端口计数器。
- store：`sscanf("%d\n")`；0/1 = 关闭/开启 PRBS；2 = 锁存/查询计数；回调缺失时返回 `-ENODEV`（0x…ffed）。
- **官方 EN7581 现实**：7.26beta7 `Image726.elf` 与全部 295 个官方 `.ko` 中 **无任何 `ros_*prbs` 提供者**（全字节搜索 `prbs`/`ros_`：vmlinux 0 命中，模块仅 Marvell prestera/phy_helper 的打印字样）。因此官方 EN7581 的 `net` 诊断只会走 ifstream ENOENT 分支（不做读取、不写值）。

**我方实现（ros_prov.ko）**

- 完整实现 sysfs ABI（两文件、4 数字格式、store 整数）并导出后端注册接口（`ros_prov_prbs_register/unregister`，GPL）。
- **默认不创建任何文件**（`prbs_selftest=0`）：没有 PRBS 引擎时不建文件，与官方 EN7581 行为完全一致，且避免「文件存在但 read 失败」导致官方 `net` 使用未初始化栈值的风险（`FUN_0006cfb0` 只在 open 成功时读取）。
- `prbs_selftest=1` 为 **QEMU 专用**自检后端（固定 `state=1`、speed=1e9/1.25e9），仅用于验证格式；W-INTEG 上板加载**不得**带此参数。
- 未来若 EN7581 serdes/PHY PRBS 引擎驱动就绪，只需调用注册接口即可暴露真实计数器。

**QEMU 证据**：默认两个路径均 ENOENT（errno=2，官方奇偶）；`prbs_selftest=1` 时
- `/sys/class/net/eth0/ros_prbs` → `1 1000000000 0 0`
- `/sys/class/net/eth0/ros_phy_prbs` → `1 1250000000 0 0`
- `echo 2 > ros_prbs`、`echo 1 > ros_phy_prbs` 均成功；`prov_parse_test` 按 `operator>>` 4 数字解析通过。

---

## 3. 实现与构建

### 3.1 代码

- 模块：`PROV/src/ros_prov.c`（sha256 `c311589b…`），单文件 `ros_prov.ko`；`MODULE_LICENSE("GPL")`（依赖 GPL 导出：`proc_create_net_data`、`sysfs_create_file_ns`、`register_mtd_user`、`mtd_write_oob`、`kernel_kobj`、kretprobe）。
- 无 CONFIG 变更（纯模块，R-02 必要并集不增加）。
- 无对官方二进制/用户态的修改；未新增用户态可见协议（S-9 不触发）。
- roscompat 补丁：`PROV/src/roscompat_arpn_pneigh.patch`（+27/−2）。

### 3.2 构建命令与卫生

```
export STAGING_DIR=/home/free/xg-040g-md/src/ponwrt/staging_dir
export PATH=$STAGING_DIR/toolchain-aarch64_cortex-a53_gcc-14.4.0_musl/bin:$PATH
make -C work/kernel149/linux-6.18.60-149-src O=$PWD/work/kernel149/build149 \
     M=$PWD/work/fwdfast_kmod/realdevice_merge/staging/wp12/pon_campaign/gap_fix_20261210_work/PROV/src \
     ARCH=arm64 CROSS_COMPILE=aarch64-openwrt-linux-musl- modules
```

- 工具链与 #149 完全一致：`aarch64-openwrt-linux-musl-gcc (OpenWrt GCC 14.4.0 toolchain-0336f60730)`。
- `Module.symvers` 构建前备份、构建后恢复：sha256 `b2d2f7c8…`，**0-diff**。
- `ros_prov.ko`：101,384 B，sha256 `146eea672d7b4370dbca10bf34645bc3082d82f9e04c18f67a148042bd1848e5`，vermagic `6.18.60 SMP mod_unload aarch64`。
- roscompat 重建：`make -C linux-6.18.60-149-src O=build149 M=drivers/misc/roscompat modules`；`roscompat.ko` 380,200 B，sha256 `c1dd682a0c241cb8c65d2c2f05efb6d32d171e1785f6130256f7d512bb24a0e2`（产物在源树 `linux-6.18.60-149-src/drivers/misc/roscompat/roscompat.ko`，已复制到 `PROV/artifacts/roscompat-patched.ko`）。
- `modpost: missing MODULE_DESCRIPTION()` 为本 6.18 构建的普遍现象（同波 G34 `sch_pcq.ko` 同样无 description/author 且功能正常），非本模块特有。

### 3.3 QEMU 冒烟（S-5，自有实例）

- 内核：`build149/arch/arm64/boot/Image.gz` sha256 `5402b2ba…`（#149）；DTB `7c1859f6…`。
- initrd：`PROV/qemu/initrd-prov.cpio` sha256 `b55db7a8…` = k149 基线（`06f4bb05…`）替换 patched `roscompat.ko` + 新增 `/ros_prov.ko`、`/prov_parse_test`。
- 自有端口/socket：dbgsh 21722、SSH 21784 等；`/tmp/prov-wgprov-*`；未触碰 pid 162848（AX3）与 pid 196295（W16A）。
- 结果：`qemu_smoke_transcript.log` sha256 `61cdd592…`；控制台 `qemu_smoke_console.log` sha256 `8abe273e…`；**控制台 WARNING/BUG/Oops 计数 = 0**。
- 首轮曾因重复 `proc_create` 触发 `proc_register+0x198 WARN`（重复名），已通过默认 `arpn=0` + `kern_path` 探测修复；首轮证据保留为 `qemu_smoke_*_run1_procwarn.log`（R-10：失败也留证）。

消费者镜像解析器 `prov_parse_test`（静态 musl，sha256 `ef16db3e…`）逐条复刻 §1.2 的官方解析路径：arpn 6 列 + `0x%x` 第 3 列；boot_part `atoi`；written mtd0..19 求和；prbs 4 数字 + store。三次全量运行均 `0 failure(s)`。

---

## 4. 诚实限制与偏差登记

1. **G17 归属**：生产路径的 `/proc/net/arpn` 由 `roscompat.ko` 提供（先于本波）。`ros_prov.ko` 的后备实现默认关闭，仅 `arpn=1` 且路径不存在时启用；两种情况下输出格式相同。审计报告“内核树无”结论应更正为“roscompat 已提供，未核对”。
2. **G18 初值**：厂商在 BSS 中初值 0，由官方 installer 写入后才非 0；本实现保持 0。门控从 `rb_nand` 指针适配为「任一 MTD 存在」——这是 EN7581 平台适配点（厂商门控在没有 RouterBOARD NAND 时会拒绝写入；本板 installer 的写路径依赖我们的 `/dev/flash` 兼容层，故放宽门控并记录）。**不创建** `/sys/kernel/partitions` 以免改变 `mode` 0x1808c 的平台分支（取舍已登记）。
3. **G19 单位**：输出单位是 `writesize` 单元（`bytes >> writesize_shift`，shift=0 回落 10），不是 `/proc/diskstats` 的 512B 扇区；这是厂商 7.26 的实际展示语义。计数为真实 `retlen` 字节，RAM-only 板恒 0，无伪造。模块重载会清零（模块生命周期内累计）。
4. **G20 无硬件引擎**：官方 7.26 内核/模块对 EN7581 不提供任何 `ros_*prbs` 文件；本实现默认同样不建文件（精确奇偶）。`prbs_selftest=1` 的数值为合成值，仅用于 QEMU ABI 验证，**禁止上板启用**。真正 PRBS 数据需未来 EN7581 serdes/PHY 后端经 `ros_prov_prbs_register()` 注册。
5. **证据边界**：`pseudo_core` 与当前 Image726.elf sha 不同，关键函数已重新 REA；G17 show 因 Ghidra 未在该地址建函数，以 REA 反汇编视图（`excerpts/g17_arpn_show.dis`）+ 两处格式串交叉核对确认，符合 R-07(c) 的标注要求。

---

## 5. W-INTEG 集成说明

1. **initrd**：把 `PROV/artifacts/ros_prov.ko`（sha256 `146eea67…`）加入 initrd 根（`/ros_prov.ko`，0644），并在 `ros.insmod` 列表尾部追加 `/ros_prov.ko`（无参数；不得带 `prbs_selftest=1`；`arpn` 默认 0）。
2. **roscompat**：用 `PROV/artifacts/roscompat-patched.ko`（sha256 `c1dd682a…`）替换 initrd 的 `/roscompat.ko`；或由 W-INTEG 用补丁 `PROV/src/roscompat_arpn_pneigh.patch` 重建。补丁已应用到 #149 源树与两棵参照树；若 W-INTEG 从其他树构建，请确认该补丁在树内（`grep rs_arpn_format_pneigh`）。注意两点：(a) 本次重建的 `roscompat.ko`（380,200 B）源自当前 #149 源树，比 boot67 生产 initrd 内的旧件（375,016 B）多出既有源码演进；替换必须纳入 W-INTEG 的 QEMU 全回归（本波已用该新件完整启动官方用户态并通过全部冒烟项）。(b) in-tree 重建的产物落在 `linux-6.18.60-149-src/drivers/misc/roscompat/roscompat.ko`，`build149/drivers/misc/roscompat/roscompat.ko` 仍是旧件（375,016/380,120 B 历史副本），集成时勿取错。
3. **板级验收门（Boot #71+，RAM-only）**：
   - dmesg 应见 `ros_prov: written_sectors on mtdN`（NAND 分区）、`ros_prov: PRBS: no backend, no entries (official parity)`、`ros_prov: ready …`；
   - `/proc/net/arpn` 六列正常，proxy ARP 条目（如 CLI 可加）显示 `0x80` 且零 MAC，不 panic；
   - `/sys/kernel/boot_part_size` 读出 `0`（无换行）；installer 格式化流程中写入 2–16 MiB 对齐值应成功；
   - `/sys/class/mtd/mtdN/written_sectors` 可读，RAM-only 下 `write-sect-since-reboot` 应保持 0（真实 MTD 写才推进）；
   - `/sys/class/net/*/ros_prbs` 默认不存在（官方奇偶）。
4. **CONFIG**：无新增项，不参与 W-INTEG 的 config bump。若内核 bump 到 #150（配置/ABI 变化），必须重建 `ros_prov.ko` 与 `roscompat.ko`（vermagic/CRC）。
5. **回滚**：`rmmod ros_prov`；恢复原 `roscompat.ko`；`patch -R -p0 < roscompat_arpn_pneigh.patch`（三棵树）；无其他持久化改动。
6. **不触碰**：未改官方 ELF/.mem/loader；未动其他波次 staging 子目录、winbox/net_set_hook 目录；未动 AX3 QEMU；未 commit/push。

---

## 6. 文件与校验

- 报告：本文件（`staging/wp12/pon_campaign/gapfix_PROV_20261210.md`）。
- 工作目录：`staging/wp12/pon_campaign/gap_fix_20261210_work/PROV/`
  - `src/`：`ros_prov.c`、`Makefile`、`prov_parse_test.c`、`roscompat_arpn_pneigh.patch`、`roscompat_fastpath.c.orig`
  - `artifacts/`：`ros_prov.ko`、`roscompat-patched.ko`、`roscompat_fastpath.c.patched`、`initrd-prov.cpio`
  - `evidence/rea/`（8 个 REA JSON）、`evidence/consumers/`（16 个消费者/厂商伪代码）、`evidence/excerpts/`（6 个反汇编摘录 + `kernel_strings.txt`）
  - `qemu/`：`prov_run.sh`、`run_smoke.sh`、`prov_parse_test`、`initrd-prov*.cpio`、`console-prov.log`、`qemu_smoke_transcript*.log`、`qemu_smoke_console*.log`
  - `SHA256SUMS`（全目录）。
- R-08 Windows 镜像：`fwdfast_kmod/ros_prov/`（源码/补丁，0-diff，无构建产物）。
