# wp12s11r10 — mesh.ko / ovpn.ko 集成构建、Boot #50 FIT 与 QEMU 全量验收

- 文档 ID：`WP12S11R10-INTEGRATION-20261206`
- 日期：2026-12-06（服务器 `ax3lab` 本地时间 CST）
- 波次：wp12s11r10；角色：集成构建子代理；本报告即验收记录（S-3）
- 边界：**纯服务器侧；零上板、零 flock、零板卡访问**（板卡按任务书处于 OFF）；本波独占 kernel/module 构建树（无并行构建波次）；REA 为二进制分析唯一依据
- 路径别名：
  - `$S = /home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod/realdevice_merge/staging/wp12`
  - `$R = /home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod`
  - `$K = /home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev`（内核 #147）
  - `$I = $S/mom_impl/integration`（本波交付根）
  - `$D = $S/mom_impl/macsec`（macsec 波次交付）
- 权威输入：
  - mesh 恢复报告 `$S/mom_impl/mesh/wp12s11r9_mesh_recovery.md`（sha256 `cfd4c114…`）
  - ovpn 恢复报告 `$S/mom_impl/ovpn/wp12s11r9_ovpn_recovery.md`（sha256 `8addcbb0…`）
  - macsec 实施报告 `$S/mom_impl/macsec/wp12s11r9_macsec_impl.md`（sha256 `f8492b1a…`）
  - Boot #50 FIT 规格 `$S/mom_impl/macsec/fit/wp12s11r9_boot50_fit_spec.md`（sha256 `7c8788cd…`）

---

## 0. 结论摘要

| 项 | 结果 |
|---|---|
| packet_hook 重建 | **字节一致**：`315586dc…` / 1,308,744 B；vermagic 6.18.60 |
| **mesh.ko** | **构建成功**：`f12cb6d77b031159719c316db7a661ae95a527717f913dc310657d69a5f861b4` / **320,992 B**；`depends=packet_hook`；`vermagic=6.18.60 SMP mod_unload aarch64`；GPL |
| **ovpn.ko** | **构建成功**：`e59b61cf3e29d11a9bd20cd7d9b2dd846b85a302cb5c27da6166a9b094aeb141` / **511,408 B**；`depends=`（空）；vermagic 6.18.60；GPL |
| 构建期修复 | mesh：`io_port_del` 6 参签名（REA 0x101770 间接调用 / 0x1019b0 直调传 0）; ovpn：`ip6_route_output_flags()` 返回 `dst_entry *`（6.18）、`dev_addr_mod()` 取代直接写 `dev->dev_addr`（6.18 记账） |
| 运行期修复（REA 取证后） | mesh：`io_flood/io_send` 越界 `len` 钳制到 UAPI 512 B（vendor 缺陷，见 §3 D-3）；ovpn：EAGAIN/NOT-ACTIVE 路径补 `ovpn_socket_drain_rx()`（vendor 伪代码 `LAB_00102f2c`，恢复源码漏调，见 §3 D-6） |
| **Boot #50 FIT** | `xg-md-fwdfast-p0-wp12s11r10-boot50.itb` = **`c8986d491a6a97aba83a8091082dcb890303e9eff5f4ecdfb68268481e0317b8`** / **138,042,735 B**；kernel #147 `1d9d8c86…` + fdt `83ba0217…`（24,293 B）+ ramdisk `3383bcd4…`（120,927,380 B，1,578 成员） |
| **ITS 装载地址修复** | 建议 `tftpboot 0x86000000`（**禁止 0x88000000**）。FIT 尾 `0x8E3A5D6F` < fdt `0x8FC00000`（余量 **25,535,121 B**）；内核运行尾 `0x84850000` → FIT 基址余量 **24,838,144 B**；回退 `0x87000000`（FIT→fdt 余量 8,757,905 B，等价 PASS） |
| 6 区重叠检查 | **PASS**（FIT 源/内核/内核 gzip/fdt/ramdisk/U-Boot 低区，仅 kernel-gz 与 kernel 为同址相位包含，属设计允许） |
| QEMU (a) 模块 | 生产 12 模块顺序一致；mesh→packet_hook 依赖满足；ovpn/macsec 可加载；0 Unknown symbol / invalid module / exported twice / disagrees |
| QEMU (b) mesh | **官方 daemon 双实例真实跨宿主数据面 PASS**（两台 QEMU 客机经 socket L2 链路：A→B 4/5、B→A 5/5；MIO 1443/1426；FDB 256；stats 增长）；**0x9aaa 内核封装路径 PASS**（`mesh_probe`：线上 `ffffffffffff 021122334455 9aaa <seq> 88b5 "MESH-9AAA-PROBE"`，两端独立抓包一致） |
| QEMU (c) ovpn | **selftest `RESULT PASS: 0 failure(s)`**：0x144 ADD、TX/RX 双向、计数、控制帧 70 B、CHANGEMSS/IVPROTO/GIDLE、DEL 全通过 |
| QEMU (d) macsec 回归 | **PASS**：dot1x 自主 insmod；双接口 `open-encrypted`；genl id=26 v1；rawpair 20+20；线上 0x88E5、无明文 magic；对端 0x88B5 明文；宿主机抓包 78×0x88E5 + 33×0x888E、0 明文 magic |
| QEMU (e) merge gate | **123/123 PASS，0 FAIL**（gate 12、cli1 23、cli0 22、hub 66），内核身份 `1d9d8c86…` |
| QEMU (f) 最终 FIT | QEMU 8.2 **不能解析 FIT**（无输出）；以 loader-shim 在**精确 FIT 装载地址**完成整机 boot：banner `#147`、`/chosen` 命令行生效、initrd 自 `0x90000000` 启动、12 模块装载，且真实 138 MB FIT 占据 `0x86000000` 源区 |
| Boot #50 备料 | FIT 已放置 `/srv/tftp/xg-md/xg-md-fwdfast-p0-wp12s11r10-boot50.itb`（`c8986d49…`/138,042,735 B）；本报告 §6 给出预检、OOB、macsec/ovpn/mesh 三门文本与回退 |
| 仓库 | #147 defconfig 入库；`modules/mesh/`、`modules/ovpn/`、恢复 dossier、ITS、报告、RESEARCH-STATE/MANIFEST/SHA256SUMS 已提交并双远端推送（内容提交 `b7b96a5`，见 §7） |

---

## 1. 输入与基线

### 1.1 内核与工具链

| 对象 | 值 |
|---|---|
| 内核 | Linux 6.18.60 **#147**；banner `#147 SMP Sat Dec  5 23:41:18 CST 2026` |
| `Image.gz` | `1d9d8c86f71ce388c4511e8d8bf58f4e6eda9c73440a627c724d943cc1dc25a5` / 17,089,243 B |
| 未压缩 `Image` | `f7863e2eee8d334144626abd264a06b8b9b99a65b1455a12789c4a987bdb7fea` / 41,879,560 B（`gunzip -c Image.gz` 逐字节一致） |
| `.config`（=交付 defconfig） | `3751ad06a53c52f20f7953f4f01ff6eab583a14e091d52a9a4b6ff4e4e5a76d1` / 134,126 B（#147 精确态；入库前为未提交状态） |
| `Module.symvers` 基线 | `b2d2f7c81da1dc42e8ec57c07081a56504f136dcf1211a874a24f853e3b2754b` / 565,219 B（每次单模块构建后恢复并复核） |
| 工具链 | OpenWrt GCC 14.4.0（`aarch64-openwrt-linux-musl-gcc`，toolchain-0336f60730） |
| QEMU | 8.2.2；`-M virt -cpu cortex-a53`；DTB `virt-qemu-2g2c.dtb`（`7c1859f6…`） |

### 1.2 恢复源码身份（构建前核对）

`$R/mesh/` 与恢复报告 §9.1 的 9 个文件哈希逐项一致；`$R/ovpn/` 与报告 §6.1 的 10 个文件哈希逐项一致。构建前均为报告交付原样，未修改。

---

## 2. 构建记录

### 2.1 packet_hook（mesh 的前置依赖）

- 命令：`make -C $K ARCH=arm64 CROSS_COMPILE=aarch64-openwrt-linux-musl- M=$R/packet_hook modules -j8`
- 结果：rc=0；`packet_hook.ko` = **`315586dcec081f900657ea30405604c4345f3965ad45fe92e4719858a3899a4e`** / 1,308,744 B，与 #147 基线**字节一致**；`Module.symvers` 导出 `register_rx_handler` / `unregister_rx_handler`（GPL）。
- 纪律：构建前备份 `$K/Module.symvers`；构建后恢复并复核 `b2d2f7c8…`。
- 日志：`/tmp/build_packet_hook_k147.log`（本波服务器）。

### 2.2 mesh.ko

首次构建失败（诚实记录）：

```
mesh_ioctl.c:93:49: error: initialization of 'int (*)(struct mesh_priv *, struct net_device *, void *, u32, u32 *, u32)'
from incompatible pointer type 'int (*)(struct mesh_priv *, struct net_device *)'
```

- REA 取证：`mesh_ioctl` 0x101770 的 16 项表用 6 个参数间接调用每个 handler；`mesh_delport` 0x1019b0 的直调为 `io_port_del(port->mesh, port->dev, 0, 0, 0, 0)`。Ghidra 因 `io_port_del` 只使用前两参而推断成 2 参。
- 修复（与 REA 一致）：`io_port_del(priv, dev, data, len, out, outlen)`，未用参数显式 `(void)`；`mesh_delport` 传 `NULL, 0, NULL, 0`。见 `$I/evidence/` 与 §3 D-1。
- 重建 rc=0；产物：

| 项 | 值 |
|---|---|
| sha256 | **`f12cb6d77b031159719c316db7a661ae95a527717f913dc310657d69a5f861b4`** |
| 大小 | 320,992 B |
| modinfo | `license=GPL`；`depends=packet_hook`；`name=mesh`；`vermagic=6.18.60 SMP mod_unload aarch64` |
| 未解析符号 | 仅 packet_hook 两符号 + 内核导出符号（`dev_addr_mod`、`per_cpu_port`、`kmalloc_caches` 等） |
| 构建告警 | `eth_zero_addr(dev->dev_addr)` 的 const 丢弃告警（vendor 同语义；不改变行为）；`m_receive` 的 `enc` 未用变量（REA 0x1026a8 对照确认分支语义完整，仅冗余声明） |

- 日志：`/tmp/build_mesh_k147.log`（首跑失败）、`/tmp/build_mesh_k147_v2.log`（最终）。

### 2.3 ovpn.ko

首次构建失败：

```
ovpn_socket.c:217:20: error: assignment to 'struct rt6_info *' from incompatible pointer type 'struct dst_entry *'
```

- 6.18 `ip6_route_output_flags()` 返回 `struct dst_entry *`；改为先接 `dst`，再用 `dst_rt6_info(dst)` 得 `rt6_info`，保留 vendor 的 `dst->error`/`dst_release` 语义（`ip6_route.h` → `ip6_fib.h` 提供宏）。
- 构建通过后又发现 6.18 netdev 记账告警（见 §2.4）与 RX 丢包缺陷（见 §3 D-6），一并修复后最终产物：

| 项 | 值 |
|---|---|
| sha256 | **`e59b61cf3e29d11a9bd20cd7d9b2dd846b85a302cb5c27da6166a9b094aeb141`** |
| 大小 | 511,408 B |
| modinfo | `license=GPL`；`depends=`；`name=ovpn`；`vermagic=6.18.60 SMP mod_unload aarch64` |
| 未解析符号 | 全部为内核导出符号；无 packet_hook/switch 等冻结模块符号 |

- 日志：`/tmp/build_ovpn_k147.log`（首跑失败）、`/tmp/build_ovpn_v2.log`、`/tmp/build_ovpn_v3.log`（最终）。

### 2.4 ovpn 6.18 netdev 记账修复

QEMU 首跑在 `ovpn_netdev_reg` 与 DEL 时出现：

```
netdevice: ovpnst25: Incorrect netdev->dev_addr
Current addr: 02 00 00 00 00 01 ...
Expected addr: 00 00 00 00 00 00 ...
WARNING: ... dev_addr_check+0xa4/0x124
```

- 根因：恢复源码用 `memcpy(dev->dev_addr, ...)` 直接写 const 指针，绕过 6.18 的 `dev_addr_shadow` 记账。
- 修复：`dev_addr_mod(dev, 0, addr, ETH_ALEN)`（内核 `EXPORT_SYMBOL(dev_addr_mod)`，`Module.symvers` 可解析）。修复后同一 selftest **无任何 dev_addr 告警**。

### 2.5 Module.symvers 纪律

- 每次单模块 `modpost` 后立即从 `/tmp/Module.symvers.bak.k147` 恢复 `$K/Module.symvers`，并复核 `b2d2f7c8…`。
- 本波所有构建后复核均通过（packet_hook、mesh×2、ovpn×3）。

---

## 3. 相对恢复源码的偏离与修正（全部有 REA/6.18 证据）

| ID | 对象 | 偏离/修正 | 依据 | 回退方式 |
|---|---|---|---|---|
| D-1 | mesh | `io_port_del` 改为 6 参签名（未用参数忽略），`mesh_delport` 直调传 0 | REA 0x101770 间接调用、0x1019b0 直调 | 恢复 2 参声明（构建失败） |
| D-2 | mesh | dispatcher 对 `ioc.len > 512` 钳制并 `pr_warn_ratelimited`；`io_rexmit` 内层 `flen > len-4` 钳制 | 报告 §5.1/§5.3 + 用户态 wrapper 0x155cc：内核只拷 0x214，用户只拷 0x200 但 `len` 字段不钳；vendor 0x101550/0x10147c 直接 `memcpy(len)`。6.18 栈布局下越界读触发 Oops（实测 len 0x606），这是 vendor 缺陷的必要安全化 | 删除钳制块即恢复 vendor 行为（会 Oops，仅用于对照） |
| D-3 | mesh | `mesh_receive` 的 `port->dev == dev` 回指校验 | 恢复报告 D-2（安全守卫，非本波新增） | 删除校验 |
| D-4 | ovpn | `ip6_route_output_flags` 返回 `dst_entry *` 适配 | 6.18 `include/net/ip6_route.h:86` | 恢复旧赋值（构建失败） |
| D-5 | ovpn | `dev_addr_mod()` 取代直接 `memcpy(dev->dev_addr)` | 6.18 `dev_addr_check`/shadow 记账；`dev_addr_mod` 已导出 | 恢复 memcpy（触发 WARN） |
| D-6 | ovpn | `ovpn_read_udp` 在 EAGAIN 与 NOT-ACTIVE 早退前调用 `ovpn_socket_drain_rx()` | vendor 伪代码 0x102e80 `LAB_00102f2c: iVar8=-1; goto LAB_00102f30`（drain） | 删除两次调用（RX 数据永不到 netdev） |

> D-2/D-6 属于“恢复源码与官方伪代码不一致”的修正：D-6 使实现回到官方行为；D-2 是官方 UAPI 无法表示 >512 B 载荷时对官方越界缺陷的最小安全化，已在报告中如实登记为偏离而非 parity。

### 3.1 mesh 运行期 Oops 取证（D-2 的触发证据）

- 拓扑：单客机双 mesh 实例（s11ma/ether1、s11mb/ether2）同 hub；第二次加地址后 daemon 进入 FDB_ADD→RERECEIVE→FLOOD 循环。
- Oops：`io_flood+0x34` → `mesh_skb_ctrl+0xac`（payload memcpy）；`x20=0x606` 即 `len=1542`；源指针位于内核栈顶附近，越界读触发 `Unable to handle kernel paging request`。
- REA 交叉：`mesh_ioctl` 只 `copy_from_user(0x214)`；用户 wrapper `0x155cc` 只 memcpy `min(len,0x200)` 但把原 `len` 写入结构；vendor `io_flood` 0x101550 直接 `memcpy(param_4)`。

### 3.2 ovpn RX 丢包取证（D-6 的触发证据）

临时 `OVPN_DBG` 打印（修复前）：

```
OVPN_DBG rx op=9 len=18 first=48
OVPN_DBG queue op=9
OVPN_DBG dec ret=0 len=10
（无 drain / 无 deliver）
```

即解密成功但 `ovpn_read_udp` 在 EAGAIN 时直接 `return -1`，跳过了函数尾部的 `ovpn_socket_drain_rx()`。补调后 selftest RX 计数 0→1、rx_bytes 0→10。

---

## 4. Boot #50 FIT 与内存映射

### 4.1 FIT 身份

| 项 | 值 |
|---|---|
| FIT | **`c8986d491a6a97aba83a8091082dcb890303e9eff5f4ecdfb68268481e0317b8`** / 138,042,735 B（`0x083A5D6F`） |
| ITS | `$I/fit/xg-md-fwdfast-p0-wp12s11r10-boot50.its`（含内存映射注释；已入库） |
| kernel 成员 | `1d9d8c86…` / 17,089,243 B（#147；gzip） |
| fdt 成员 | `83ba0217c931c0115f9da549663cd678ee8fff9b0731c7c9ff303ab7d76f7d08` / 24,293 B（Boot #49 家族，未变） |
| ramdisk 成员 | **`3383bcd4a9a37e88d4ffe4e3fc2a2bc9728ba645d0ee45e2f84e5eb3dc9624b7`** / 120,927,380 B（newc，1,578 成员） |

### 4.2 initrd 成员规则（生产件 + 新增 10 个成员）

以 Boot #49 生产 initrd `c3d878e3…` / 116,771,640 B（1,568 个有效成员）为基，逐字节保留全部原成员，新增：

| 成员 | mode | 内容 |
|---|---|---|
| `lib/modules/6.18.60/mesh.ko` | 0644 | `f12cb6d7…`（内核命名空间路径） |
| `ros/lib/modules/6.18.60/mesh.ko` | 0644 | `f12cb6d7…`（**/ros chroot 路径，daemon 实际使用**） |
| `lib/modules/6.18.60/misc/ovpn.ko` | 0644 | `e59b61cf…` |
| `ros/lib/modules/6.18.60/misc/ovpn.ko` | 0644 | `e59b61cf…`（/ros chroot 路径） |
| `lib/modules/6.18.60/kernel/drivers/net/macsec.ko` | 0644 | `a985c919…` |
| `ros/lib/modules/6.18.60/kernel/drivers/net/macsec.ko` | 0644 | `a985c919…`（交付镜像） |
| `ros/macsec.ko` | 0644 | `a985c919…`（排障预载路径，正式 bootargs 不引用） |
| `ros/lib/macsec_probe` | 0755 | `12caae0d…`（macsec QEMU/板级 helper） |
| `ros/lib/ovpn_selftest` | 0755 | `e5fc4a6e…`（ovpn UAPI selftest） |
| `ros/lib/mesh_probe` | 0755 | `c6803156…`（mesh 0x9aaa 内核路径 probe） |

- **关键发现（run1）**：RouterOS loader 进程 `root -> /ros`（`ls -l /proc/652/root`）；其 `libumsg` insmod 解析 `/lib/modules/$(uname -r)/…` 实际落在 `/ros/lib/modules/6.18.60/…`。只放内核命名空间路径时，`/interface mesh add` 超时、`mesh.ko` 不加载；补齐 `/ros` 镜像后 0.8 s 成功。因此“官方路径”在 initrd 中必须落到 **`ros/lib/modules/…`**（macsec 波次的双路径做法同样必要）。
- 成员证明：`$I/evidence/initrd_member_proof.json` = **PASS**（1,568 个原成员 name/mode/mtime/sha256 全同；10 个新成员内容/模式与源一致；无多余成员）。

### 4.3 ITS 装载地址修复（Boot #49 `fdt overwritten` 的根治）

Boot #49 故障：133.9 MB FIT 从 `0x88000000` 装载，尾部 `0x8FFAF212` 越过 fdt 目的 `0x8FC00000`，U-Boot LMB 报 `Error: fdt overwritten`；当时以同一 FIT 改从 `0x87000000` 装载规避。Boot #50 FIT 更大（138,042,735 B），必须固化装载基址并核算余量。

**内存映射（512 MiB DRAM `0x80000000..0xA0000000`）**：

| 区域 | 起 | 止（不含） | 大小 | 说明 |
|---|---:|---:|---:|---|
| U-Boot 低区 | 0x80000000 | 0x82000000 | 33,554,432 | 内核 load 基址以下的 U-Boot 保留（假定上界） |
| kernel-gz | 0x82000000 | 0x8304C2DB | 17,089,243 | gzip 成员解压相位（与 kernel 同址包含） |
| kernel | 0x82000000 | 0x84850000 | 42,270,720 | arm64 header `image_size`（含 BSS；文件 Image 41,879,560 B） |
| **FIT 源** | **0x86000000** | **0x8E3A5D6F** | **138,042,735** | U-Boot `tftpboot/bootm` 地址 |
| fdt | 0x8FC00000 | 0x8FC05EE5 | 24,293 | 生产 DTB（不变） |
| ramdisk | 0x90000000 | 0x97353494 | 120,927,380 | 组合 newc cpio |

**余量**：

- kernel 运行尾 → FIT 基址：**24,838,144 B**（0x017B0000）
- FIT 尾 → fdt：**25,535,121 B**（0x0185A291）——Boot #49 的失败模式不再发生
- fdt 尾 → ramdisk：4,170,011 B（0x003FA11B）
- ramdisk 尾 → DRAM 顶：147,508,076 B（0x08CACB6C）

**装载命令（Boot #50 必须使用）**：

```
tftpboot 0x86000000
bootm 0x86000000
```

- **禁止 `0x88000000`**（Boot #49 实测失败）。
- 回退基址 `0x87000000`：FIT 尾 `0x8F3A5D6F` < fdt，余量 8,757,905 B，6 区检查同样 PASS（`$I/evidence/fit_layout_check_base87000000.txt`）；若 0x86000000 因 U-Boot 内存图异常失败，可立即改用。
- 6 区检查工具：`$I/tools/fit_layout_check.py`；最终输出 `RESULT: PASS`。唯一“重叠”为 kernel-gz 与 kernel 同址的相位包含（压缩成员在 load 地址就地展开），按设计允许并在矩阵中标注。

### 4.4 FIT 成员证明

- `dumpimage -T flat_dt -p 0/1/2` 独立提取：kernel/fdt/ramdisk 三者 sha256 与预期逐一相等；`$I/evidence/fit_members/fit_member_proof.json` = **PASS**。
- `Image.gz` 解压后与内核树 `Image` 一致（`f7863e2e…`），证明 FIT 内核成员与内存映射测试所用未压缩 Image 同源。

### 4.5 QEMU 对 FIT 的直接解析（限制记录）

`qemu-system-aarch64 -M virt … -kernel <final.itb>` 无任何串口输出，超时退出（`$I/qemu/fit_boot_qemu.log`）。QEMU 8.2 不解析 FIT；因此“最终 FIT 的 QEMU boot”以 §5.6 的 loader-shim 精确地址 boot 完成，并如实登记该工具限制。

---

## 5. QEMU (S-5) 全量验证

### 5.1 环境与拓扑

- 单客机 hub 拓扑（run1–run3/run5/run6）：`mgmt` slirp（SSH 24994 / dbgsh 24995）+ `hp2/hp3` 同一内部 hub（hubid=7），宿主 `filter-dump` 独立抓包；客机映射 `ether1=eth1(hp2)`、`ether2=eth0(hp3)`、`ether3=eth2(mgmt)`。
- 双客机链路拓扑（run4a/run4b）：两台 RouterOS 客机各 2 GB，QEMU `-netdev socket,listen/connect` L2 链路；`eth0=mgmt`、`eth1=link`；链路两端独立 `filter-dump`。
- 启动参数：生产 12 模块 `ros.insmod`；kernel #147；组合 initrd；`ros.keepinit=1` 等生产参数。

### 5.2 (a) 生产 12 模块顺序与新模块可加载

- run6 console：`compat: insmod` 顺序逐项等于
  `packet_hook → phy_helper → switch → bridge2 → air_en8811h → en7581_fp → xt_misc → cls_fw → ebtables → ebtable_filter → ebtable_nat → portinfo`；
  `/proc/modules` LIFO 复核一致；dmesg `Unknown symbol|invalid module|exported twice|disagrees|symbol_get` = **0**。
- mesh：`insmod /lib/modules/6.18.60/mesh.ko` rc=0，`/proc/modules` 显示 `mesh … packet_hook` 引用（depends 满足）；官方 daemon 场景下由 `/ros` 路径自加载（run2/run3/run4）。
- ovpn：`insmod /lib/modules/6.18.60/misc/ovpn.ko` rc=0，`/dev/ovpn` 10:251。
- macsec：官方 dot1x 在 `/interface macsec add` 时自主 insmod（`MACsec IEEE 802.1AE`），非预载。

### 5.3 (b) mesh

#### 5.3.1 官方 daemon 双实例真实数据面（run4a/run4b，两台 QEMU 客机）

- 拓扑：A `s11ma` on ether1(link) / 192.168.111.1/24；B `s11mb` on ether1(link) / 192.168.111.2/24；两端 mesh MAC 为 link 口克隆（36:01/36:02），`auto-mac=yes`。
- 结果：
  - A→B `ping 192.168.111.2 count=5`：**4/5**（首包为 HWMP/ARP 发现丢失），RTT 1.8–4.5 ms；
  - B→A `ping 192.168.111.1 count=5`：**5/5**，RTT 1.8–4.3 ms；
  - `mesh: MIO cmd` 计数 A=1443、B=1426；`/interface mesh fdb print count-only` = **256/256**；
  - 接口 stats 双向非零；无 Oops/BUG（唯一 `panic=0` 命中为 cmdline 假阳性）。
- **重要行为观察**：官方 daemon 对 `port-type=auto|ethernet`（active-port-type=`ethernet-bridge`）选择 cfg **0x18101**（bit8 明文路由 A + bit16 接受普通帧），数据面走**普通 L2 转发**；线上是明文 ARP/IPv4（源 MAC 为 mesh MAC），**不产生 0x9aaa shim**。`port-type=wireless`（active=`wireless`）在本 virtio 以太链路上 ping 100% 失败，仍未产生 0x9aaa。故“官方 daemon + 以太口 → 0x9aaa”这一恢复报告预期不成立，属官方按端口类型选择配置的行为，不是内核缺陷。
- 产物口径：run4 双客机使用 initrd `5acaab93…`（mesh.ko `f12cb6d7…` 与最终产物一致；ovpn.ko 为修复前版本，与本门无关）；最终 initrd `3383bcd4…` 相对其仅新增 helper 成员并更新 ovpn.ko，mesh.ko 与用户态 daemon 未变。run6 在最终 initrd 上复验了内核 0x9aaa 探针、ovpn 与 macsec。
- 单客机双实例（run2/run3）的 ping 是**本机地址短路**（`ip route get 192.168.111.2` → `local … dev lo`），不能作为数据面证据；已如实记录并改用双客机拓扑。

#### 5.3.2 0x9aaa 封装路径（`mesh_probe`，官方 UAPI）

工具 `$I/tools/mesh_probe.c`（静态 `c6803156…`）按官方 0x89f5/0x89f7 契约执行：

1. `0x89f5` 建实例 `s11k`；2. `PORT_ADD`(cmd 2) 绑定空闲口（run4b/run6: `eth0/eth1`）；3. `PORT_SETCFG`(cmd 4) = `0x23a02`（wireless/encap profile：bit9 encap、bit11 接受 shim、bit12/13/17）；4. `FDB_ADD`(cmd 5) 源 MAC `02:11:22:33:44:55` flags `0x20400`（FORWARD|ENCAP_US）；5. `REXMIT`(cmd 11) 广播探针（内层 0x88B5）。

- 全部 ioctl `PASS`（0 failures）。
- 线上抓包（run6 hub2/hub3 各一份，独立一致；run4a/run4b 链路两端同样一致）：

```
ff ff ff ff ff ff  02 11 22 33 44 55  9a aa  81 08 ec 2f  88 b5  "MESH-9AAA-PROBE"
```

即 wire EtherType **0x9AAA**（host 常量 0xAA9A 小端存储）、seq=0x2FEC0881、内层 0x88B5、载荷逐字节一致；帧长 35 B。run4 与 run5 的同类抓包 seq 不同、结构相同。
- 判据：0x9aaa 由 `m_encap_same` 0x1022f8 产生、按 `port_flags` bit1/bit0 选择，与报告 §7.2 一致；该路径在官方 daemon 的以太 profile 下不被使用，属 profile 选择问题（见 §5.3.1），内核实现本身正确。
- 清理：`mesh_probe cleanup`（PORT_DEL+IFACE_DEL）PASS；`rmmod mesh` rc=0；端口 promisc 与 `rx_handler_data` 复位。

#### 5.3.3 0x89f1 local-seqnum

- 用户态 `rtActivatePort` 会对端口发 0x89f1（“local seqnum”）。该语义不在 mesh.ko；vendor switch 0x107240/mtk_eth 0x10c5c4 提供，而本移植 en7581_fp 后端未实现（恢复报告 待证 2）。
- QEMU 中官方 daemon 未在 CLI/串口回显失败信息；数据面 ping 不受影响。板级门禁将显式记录 daemon 日志中的 `setting mesh local seqnum failed`（若出现），并作为 待证 2 的现场结论。

### 5.4 (c) ovpn（官方 `/dev/ovpn` UAPI selftest）

最终产物 run6 输出（`$I/qemu/run6/01_combined_gates.txt`）：

```
PASS open /dev/ovpn; PASS OVPN_IOC_ADD; netdev exists/up
PASS AF_PACKET inject (38 B) -> peer received 46 B; opcode=P_DATA_V2; IPv4 datagram; payload round-trip (offset 36)
PASS stats ioctl; RX crafted P_DATA_V2 -> rx_packets 0->1, rx_bytes 0->10
PASS control packet -> /dev/ovpn poll; read 70 B = [u32 fd][u16 64][64 B]
PASS CHANGEMSS; PASS CHANGEIVPROTO; PASS GIDLE; PASS DEL; netdev removed
RESULT PASS: 0 failure(s)
```

- 覆盖：0x144 ADD 结构逐字段、fd 作为 session id、tun netdev、P_DATA_V2（opcode 9）线格式、CBС+cipher_null 的 pid/明文布局、`0x89f0` 四计数、控制帧 `[fd][len][payload]`、GIDLE、删除回收。
- GIDLE 在本次空闲窗口返回 0/0 centisecond（单位与更新点见 待证 6）。
- **未构造**完整 ppp + OpenVPN 2.4.7 互通：服务器无 openvpn/easy-rsa（`which openvpn` 空、dpkg 无包）。按任务书“若不可构造则 selftest 为 S-5 证明、官方 CLI 路径交板级”执行；板级门禁 §6.4。

### 5.5 (d) macsec 回归（最终产物 run6）

- dot1x 自主 insmod `macsec.ko`（`a985c919…`）；两接口 `s11ma/ether1`、`s11mb/ether2`（hub 对）状态 **`open-encrypted`**；`macsec_probe family` = `FAMILY macsec FOUND id=26 version=1`。
- `monitor [find name=s11ma] once`：`key-server: yes`、`cipher-suite: aes-gcm-128`。
- `macsec_probe rawpair macsec5 macsec6 20`：

```
XFER A2B sent=20 wire_frames=22 plain_frames=20
XFER B2A sent=20 wire_frames=20 plain_frames=20
CHECK A2B wire_0x88e5=20 magic_in_wire=0 plain_0x88b5=20 magic_in_plain=1
CHECK B2A wire_0x88e5=20 magic_in_wire=0 plain_0x88b5=20 magic_in_plain=1
```

- RouterOS `print stats`（rawpair 前→后）：`tx-sc-encrypted-packet 5→38 / 4→20`，`rx-sc-ok 1→13 / 2→31`（含 20+20 探针与有机 IPv6/ND；双向增长，`rx_invalid=0`）。
- 宿主 hub 抓包（独立）：**78 × 0x88E5、33 × 0x888E（EAPOL-MKA）、0 明文 magic**；样本 0x88E5 载荷为密文。
- 清理：`/interface macsec remove [find]` rc=0；接口/地址消失；dmesg 0 crash。

### 5.6 (e) merge gate + hub 回归

使用 macsec 波次 `k1_merge_gate_k147.py` 的本波副本（输出目录改为 `$I/qemu/gate_results`），内核 `KERNEL_SHA=1d9d8c86…`（=FIT 内核成员），gate/keep initrd 原样：

| 流程 | 检查 | 结果 |
|---|---:|---|
| gate（C19/C1/C2/C3/C4/C5/P4/Q1/M*） | 12 | **12/12 PASS** |
| cli1（active-backup） | 23 | **23/23 PASS** |
| cli0（balance-rr） | 22 | **22/22 PASS** |
| hub（DHCP/VLAN/IPv6/IT-BR-02 V1/V2×5/V5） | 66 | **66/66 PASS** |
| **合计** | **123** | **0 FAIL**；四 JSON verdict=PASS；kernel 身份 `1d9d8c86…` |

### 5.7 (f) 最终 FIT 的内存映射 boot（QEMU loader-shim）

QEMU 8.2 不解析 FIT（§4.5），改用 QEMU `-device loader` 在**精确 FIT 装载地址**完成整机 boot：

- 装载：`Image`（`f7863e2e…`，由 FIT `Image.gz` 解压而来）→ `0x82000000`；`dtb-boot50-runtime.dtb`（QEMU virt DTB + U-Boot 式 `/chosen` bootargs/initrd 属性，`33155f00…`）→ `0x8FC00000`；组合 initrd → `0x90000000`；**真实最终 FIT（138,042,735 B）→ `0x86000000`**；`bootshim.bin`（`7a8025bc…`，24 B：设 x0=0x8FC00000，跳 0x82000000）→ `0x85000000` 并启动 CPU0。
- 结果（`$I/qemu/fit_map_boot_qemu.log`）：
  - `Linux version 6.18.60 … #147` banner；
  - `Kernel command line:` 完整等于 `/chosen` 中的生产 bootargs；
  - initrd 从 `0x90000000` 被识别并启动 RouterOS 用户态；
  - 12 个生产模块按序 `compat: insmod`；
  - 期间真实 FIT 一直占据 `0x86000000..0x8E3A5D6F`，未与内核/fdt/initrd 冲突。
- 结论：ITS 的 6 区内存映射在最终产物上可启动、可运行；QEMU 无法直接解析 FIT 的限制已如实登记。

### 5.8 结果表

| 门 | 结果 | 关键证据 |
|---|---|---|
| (a) 生产装载顺序 + 三新模块 | PASS | run6 console / `/proc/modules` / dmesg 0 符号错误 |
| (b) mesh 官方双实例数据面 | PASS（双客机） | run4a/4b ping 4/5+5/5、MIO 1443/1426、FDB 256 |
| (b) mesh 0x9aaa 内核封装 | PASS | run4/run6 线上 0x9aaa + 0x88B5 + 载荷 |
| (c) ovpn selftest | PASS | `RESULT PASS: 0 failure(s)` |
| (d) macsec 回归 | PASS | open-encrypted、rawpair、0x88E5/0x88B5、stats 增长 |
| (e) merge gate | PASS | 123/123，0 FAIL |
| (f) 最终 FIT 内存映射 boot | PASS（loader-shim） | banner #147、initrd@0x90000000、FIT@0x86000000 |
| 崩溃/未知符号扫描 | 0 | 全部 run 的 dmesg/console（`panic=0` 假阳性已排除） |

---

## 6. Boot #50 板级门禁文本（staged）

> 本波不上板；以下为下一波板级执行的**直接可照做**文本。板卡当前 OFF；执行波次须遵守 R-06 单飞（外部 flock）、断电 ≥30 s、RAM-only（write-sect=0）、串口全程留证、精确 PID 清理、不手工终止慢速 switch 操作。

### 6.1 拓扑预检（记录原文）

```
/interface ethernet monitor lan2 once
/interface ethernet monitor lan3 once
```

- 两者 `status=link-ok` 且速率一致 → lan2↔lan3 短接在位（mesh 方案 A）。
- ether3 ↔ peer eth4：板 `192.168.70.1`，peer `192.168.70.2`；
- lan4 管理链 `192.168.50.x`（本波不做任何破坏性操作，不加专用守卫，按 vendor 语义）；
- pon1 浮空；
- 板 ping 100% loss、relay 断电态、串口有真实 U-Boot 输出 → 行为级身份验证通过后再上电。

### 6.2 OOB 与上电/回退

- 串口：沿用板级 boot 驱动（`wp12y_boot50.pl` / `b49_kit` 家族）的 console 通道；全程 logfile 留证。
- 继电器：`C0 01` 上电、`D0 01` 断电；断电保持 **≥30 s**；上电后等待 U-Boot 提示符再 `tftpboot`。
- 装载：**`tftpboot 0x86000000` → `bootm 0x86000000`**；**禁止 0x88000000**。若 U-Boot 报内存冲突/异常，立即改用 **0x87000000**（同一 FIT，6 区检查同样 PASS）。
- FIT：`/srv/tftp/xg-md/xg-md-fwdfast-p0-wp12s11r10-boot50.itb`（`c8986d49…` / 138,042,735 B）。
- 失败恢复：串口停在 U-Boot 时可直接重新 `tftpboot/bootm`；Linux 崩溃/挂起时 `D0 01` 断电 ≥30 s 后重来；必要时回退 Boot #49 FIT（kernel #146 + bridge2，`/srv/tftp/xg-md/` 保留件）。
- 终态：relay `D0 01` 断电 ≥32 s → 板 OFF；外部锁释放（FREE）；ping 管理地址 100% loss。

### 6.3 macsec 门（TC-INTERFACE-MACSEC，板 ether3 ↔ peer eth4）

peer 侧（仪器变更需记录）：

1. `/var/run/wpa_supplicant-macsec-eth4.conf`：
   ```
   ctrl_interface=/var/run/wpa_supplicant-macsec-eth4
   eapol_version=3
   ap_scan=0
   network={
       key_mgmt=NONE
       mka_cak=00112233445566778899aabbccddeeff
       mka_ckn=0102030405060708090a0b0c0d0e0f10
       macsec_policy=1
       mka_priority=0
   }
   ```
2. `wpa_supplicant-macsec -D macsec_qca -i eth4 -c …` 启动；peer 防火墙临时放行 eth4 的 EAPOL（0x888E）与测试 ICMP（记录为测试仪器变更，事后恢复）。

板侧 CLI：

```
/interface macsec add name=b50ms interface=ether3 cak=00112233445566778899aabbccddeeff ckn=0102030405060708090a0b0c0d0e0f10
/interface macsec print detail where name=b50ms        # 期望 negotiating → open-encrypted
/interface macsec monitor [find name=b50ms] once        # key-server / cipher-suite
/interface macsec print stats                           # 基线
/ip address add address=192.168.71.1/24 interface=b50ms
/ping 192.168.71.2 count=5
/interface macsec print stats                           # tx-sc-encrypted-packet / rx-sc-ok 双向增长
```

peer 侧：macsec 接口 192.168.71.2/24；`ping 192.168.71.1 count=5`；`tcpdump -i eth4 -e` 只见 0x88E5 密文、不见 192.168.71.x 明文 ICMP；`tcpdump -i <peer-macsec>` 见 0x88B5 解密帧。
判据（全满足才 PASS）：`open-encrypted`；monitor 正常；双向 ping 5/5；peer 0x88E5 密文/明文对照；板 `print stats` 双向增长；清理后接口/地址消失、underlay 可达、`/export` 0/0、0 crash。
说明：EN7581 后端无 MACsec offload，板卡预期软件 SecY；若 dot1x 出现 `offload changed, reloading offload ops`，按 macsec 报告 待证 3 记录。

### 6.4 ovpn 门（TC-INTERFACE-OVPN-CLIENT，板 ether3 ↔ peer OpenWrt eth4）

peer：OpenVPN 2.4.7 服务端（UDP 1194，tun 192.168.99.1/24，easy-rsa CA/server/client，`auth SHA256`；CBC 与 GCM 各一轮）。peer 防火墙临时放行 UDP 1194（记录为测试仪器变更）。

板侧：

```
/tool fetch url="http://192.168.70.2/ca.crt" dst-path=ca.crt
/tool fetch url="http://192.168.70.2/client.crt" dst-path=client.crt
/tool fetch url="http://192.168.70.2/client.key" dst-path=client.key
/certificate import file-name=ca.crt passphrase=""
/certificate import file-name=client.crt passphrase=""
/certificate import file-name=client.key passphrase=""
/interface ovpn-client add name=b50oc connect-to=192.168.70.2 port=1194 mode=ip user=b50u password=<一次性> certificate=client.crt_0 auth=sha256 verify-server-certificate=yes
/ip address add address=192.168.99.2/24 interface=b50oc
/ping 192.168.99.1 count=5
/interface ovpn-client monitor [find name=b50oc] once
```

判据：建链成功；双向 ICMP 5/5；`ovpn-outN` rx/tx 计数增长（`0x89f0` 四计数）；peer `tcpdump -i any udp port 1194` 只见密文、`tun0` 见明文；GIDLE 空闲增长/有流量不增；清理后 netdev/地址/会话消失、peer 记录断开。
覆盖：CBC（aes256-cbc）与 GCM（aes256-gcm）各一轮；V1+GCM 不做门（恢复报告 待证 1）。

### 6.5 mesh 门（TC-INTERFACE-MESH，lan2↔lan3 短接）

```
/interface mesh add name=b50ma
/interface mesh add name=b50mb
/interface mesh port add interface=lan2 mesh=b50ma
/interface mesh port add interface=lan3 mesh=b50mb
/ip address add address=192.168.111.1/24 interface=b50ma
/ip address add address=192.168.111.2/24 interface=b50mb
/ping 192.168.111.2 count=5
/interface mesh print detail
/interface mesh fdb print
/interface print stats
/tool sniffer quick interface=lan2
```

判据：
1. `add`/`port add` 均秒级完成、无挂起；mesh.ko 已由 daemon 自加载（`/proc/modules` 有 `mesh`，deps 含 `packet_hook`）。
2. 双向 ping 5/5（本机地址短路问题在板级不存在：两实例在同一内核，192.168.111.2 仍是本机地址！——**执行时须用跨设备对端**：以 peer 侧地址或把其中一实例桥接到 peer；若沿用同板双地址，只能证明控制面与 FDB，不能证明封装数据面。已在本报告 §5.3.1 记录该拓扑陷阱）。
3. **sniffer 预期修正**：官方 daemon 对以太口（ethernet-bridge）使用明文 L2 转发（port cfg 0x18101），线上**不产生 0x9aaa**；应记录实际 EtherType（ARP/IPv4/IPv6）。0x9aaa 封装门用内核探针或 `port-type=wireless`（后者在 QEMU 以太链路未通过，板级若执行需记录结果）。
4. 0x9aaa 内核探针（可选但推荐，独立于 daemon）：在**空闲口 ether3**（先确保未被 macsec/ovpn 占用）执行
   `/ros/lib/mesh_probe encap eth3`（Linux 名 eth3），peer 侧 `tcpdump -i eth4 -e` 应见
   `ff:ff:ff:ff:ff:ff … 9a aa <seq> 88 b5 "MESH-9AAA-PROBE"`；随后 `/ros/lib/mesh_probe cleanup eth3`。
   （若端口名与 Linux 名映射不同，先 `ip -br link` 核对。）
5. stats/FDB 增长；dmesg `mesh: MIO cmd` 可见；0 crash。
6. 0x89f1：记录 daemon/CLI 是否出现 `setting mesh local seqnum failed`；本移植端口后端未实现 0x89f1（待证 2），不把它写成 PASS。
7. 清理：删除 mesh port/实例/地址；确认 lan2/lan3 链路恢复原状；必要时以 `mesh_probe cleanup` 清残留。

### 6.6 门禁顺序建议

1) G0 预检 + 上电 + 装载地址 0x86000000；2) G1 banner #147 + 12 模块 + 三新模块可加载；3) macsec（ether3）；4) ovpn（ether3，恢复 peer 服务）；5) mesh（lan2/lan3 + ether3 探针）；6) 终态清理/G6。

---

## 7. 仓库同步

- 提交内容：`kernel/config/xg-040g-md-realdev.config`（#147 精确态 `3751ad06…`）、`modules/mesh/`、`modules/ovpn/`（源快照，排除构建产物）、`docs/recovery/`（mesh/ovpn/macsec 恢复报告 + FIT 规格）、`build/fit/`（Boot #50 ITS + 布局/成员/initrd 校验脚本 + bootshim + 两个 QEMU launcher）、`docs/handoff/wp12s11r10_integration.md`（本报告）、`docs/exemptions/wp12s11r10_mesh_ovpn_deviations.md`（§3 偏离）、`docs/RESEARCH-STATE.md`、`MANIFEST.md`、`SHA256SUMS`、`modules/SHA256SUMS.modules`。
- credscan：对本波新增/修改文本执行凭据模式扫描（`sshpass -p`、`SSHPASS=`、`password=`、私钥头、token），预期 0 命中；结果记录 MANIFEST §4。
- 远端：`origin`（GitLab `git@192.168.50.112:free/opros_fwdfast.git`）+ `github`（`git@github.com:he643042156/opros_fwdfast.git`）；先 `git fetch && git pull --ff-only`，提交后双远端 push，`git ls-remote` 复核。
- 提交号：内容提交 `b7b96a5`（`b7b96a53588252be0cddd81bf9054ffc94c08cc8`）；本报告中的提交号回填提交为 `c9f1757`，其后仅文档微调；`origin`（GitLab）与 `github` 均已推送。

---

## 8. 待证（Explicit Unknowns）

| # | 待证项 | 影响 | 验证方式 |
|---:|---|---|---|
| 1 | 板级 Boot #50 全部门禁（本波零上板） | 最终验收 | 按 §6 执行；装载基址 0x86000000，回退 0x87000000 |
| 2 | mesh 0x89f1 local seqnum 不在 mesh.ko；en7581_fp/switch 后端未实现 | daemon 可能打印失败；数据面是否受影响未知 | 板级 daemon/CLI 日志；必要时按 REA 在端口驱动补 0x89f1（独立波次） |
| 3 | 官方 mesh 以太 profile 不产生 0x9aaa（明文 L2）；wireless profile 在 QEMU 以太链路 ping 失败 | 板级 sniffer 判据必须按实际 EtherType 记录；0x9aaa 需内核探针 | §6.5 第 3/4 条；板级记录 |
| 4 | `ioc.len > 512` 的 vendor 越界缺陷：我们钳制到 512（截断），>512 B 的 HWMP/数据 flood 不可表示 | 大 PREQ/大帧可能被截断；协议行为需现场观察 | 板级长拓扑/大量地址时的 dmesg `exceeds UAPI data` 与数据面连通性 |
| 5 | ovpn V1+GCM AAD（vendor 4 B vs OpenVPN 2.4 5 B）；TCP 流解析；异步 crypto | 旧 V1/GCM 互通、TCP 模式 | 板级按恢复报告 待证 1/2/3；GCM 以 IV_PROTO=2 路径为准 |
| 6 | ovpn GIDLE 单位/更新点（selftest 观测 0/0 centisecond） | monitor 空闲显示语义 | 板级空闲/有流量对照 monitor |
| 7 | 完整 ppp + OpenVPN 2.4.7 互通未在 QEMU 构造（服务器无 openvpn/easy-rsa） | 官方 CLI 路径的 S-5 覆盖 | 板级 §6.4；或在具备 OpenVPN 2.4.7 的环境补 QEMU 阶段 B |
| 8 | macsec 板级 MKA 与 peer `macsec_qca` 互通、XPN、UPD/DEL 路径 | 板级 macsec 门 | §6.3；macsec 报告 待证 1/4/5 |
| 9 | QEMU 8.2 不解析 FIT；最终 FIT 的 QEMU 证明以 loader-shim 精确地址 boot 完成 | 工具限制（已如实登记） | 若需直接 FIT boot，需 U-Boot 或支持 FIT 的 QEMU |
| 10 | mesh daemon 的 `/ros` chroot 路径依赖（`ros/lib/modules/…`） | 若 initrd 漏放 `/ros` 镜像，daemon insmod 失败 | 本波已证明；Boot #50 initrd 已含双路径，member proof 复核 |

---

## 9. 证据清单与自校验

- 交付根 `$I/`：
  - `fit/`：最终 FIT、组合 initrd、`Image.gz-k147`、`Image-k147`、`dtb-k146-br2.dtb`、`dtb-boot50-runtime.dtb`、ITS、`mkimage.log`；
  - `tools/`：`fit_layout_check.py`、`fit_member_proof.py`、`verify_initrd.py`、`bootshim.S/.bin`、`mesh_probe.c/.bin`、`run_boot50_qemu.sh`、`run_boot50_pair.sh`、`k1_merge_gate_boot50.py`；
  - `evidence/`：`fit_layout_check.txt`、`fit_layout_check_base87000000.txt`、`fit_member_proof.json`、`initrd_member_proof.json`、`fit_members/`；
  - `qemu/run1..run6`：console 与分步 transcript（产物身份、模块、mesh/ovpn/macsec 输出、pcap 分析）；
  - `qemu/gate_results/`：四流程日志/JSON（123/123）；
  - `qemu/fit_boot_qemu.log`、`qemu/fit_map_boot_qemu.log`。
- 自校验：`$I/SHA256SUMS` 由本波生成，`sha256sum -c` 全量通过（记录见 §9.1）。
- 服务器侧生成/校验命令：`cd $I && sha256sum -c SHA256SUMS`。

### 9.1 关键身份速查

| 对象 | sha256 | 大小 |
|---|---|---|
| FIT Boot #50 | `c8986d491a6a97aba83a8091082dcb890303e9eff5f4ecdfb68268481e0317b8` | 138,042,735 |
| initrd Boot #50 | `3383bcd4a9a37e88d4ffe4e3fc2a2bc9728ba645d0ee45e2f84e5eb3dc9624b7` | 120,927,380 |
| kernel #147 Image.gz | `1d9d8c86f71ce388c4511e8d8bf58f4e6eda9c73440a627c724d943cc1dc25a5` | 17,089,243 |
| fdt（不变） | `83ba0217c931c0115f9da549663cd678ee8fff9b0731c7c9ff303ab7d76f7d08` | 24,293 |
| mesh.ko | `f12cb6d77b031159719c316db7a661ae95a527717f913dc310657d69a5f861b4` | 320,992 |
| ovpn.ko | `e59b61cf3e29d11a9bd20cd7d9b2dd846b85a302cb5c27da6166a9b094aeb141` | 511,408 |
| macsec.ko | `a985c919bcc5280a61f370a0913d2b72d4b836423618387d77fd13e7fc5943dd` | 454,456 |
| packet_hook.ko | `315586dcec081f900657ea30405604c4345f3965ad45fe92e4719858a3899a4e` | 1,308,744 |
| mesh_probe | `c68031567b1a86f8477a5e6271daa419861da56b1973899e5c9f4f2e584e432d` | 408,520 |
| ovpn_selftest | `e5fc4a6ecc46cfff39207073a5253c90fda0d382ceff96aa7719dc0153691389` | 308,728 |
| Module.symvers 基线 | `b2d2f7c81da1dc42e8ec57c07081a56504f136dcf1211a874a24f853e3b2754b` | 565,219 |
| #147 defconfig | `3751ad06a53c52f20f7953f4f01ff6eab583a14e091d52a9a4b6ff4e4e5a76d1` | 134,126 |

---

## 10. 验收声明

- 本波交付：mesh.ko/ovpn.ko 构建与运行期修正、Boot #50 组合 FIT（含 ITS 装载地址根治）、最终产物的 QEMU (a)–(f) 全量验证、Boot #50 板级门禁文本、仓库入库与双远端推送。
- 所有结论可追溯：REA 函数/伪代码、6.18 源码行、构建日志、QEMU transcript/pcap、哈希与成员证明；未能证实事项全部列入 §8，未以猜测代替。
- 边界遵守：零上板、零 flock、零 board 访问；未改动其它波次交付目录（仅按任务书使用 macsec 波次产物并复制其 gate 脚本、修改输出目录）；单模块构建后 `Module.symvers` 全部恢复并复核。
- 诚实记录：run1 的 `/ros` chroot 路径缺失、run2 的 io_flood Oops、run3/单客机的本机地址短路、无线 profile 在以太链路失败、QEMU 不能解析 FIT——均已保留原始证据并如实写入本报告。
- 自校验：`$I/SHA256SUMS` 生成后 `sha256sum -c` 通过；仓库 `git ls-remote` 双远端与本地提交一致（见 §7 与文件尾注）。
