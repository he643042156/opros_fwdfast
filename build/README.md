# build/ — 集成与打包工具

本目录只放 **工具与记录**，不放任何官方 RouterOS 内容、`.mem` 二进制、FIT/initrd 镜像
或大体积证据。

## 1. `fit/` — FIT/ITB 组装

| 文件 | 说明 |
|---|---|
| `xg-md-fwdfast-p0.its` | wp6 时代的 FIT 源文件（kernel + fdt + ramdisk，含 `ros.insmod` 约定） |
| `xg-md-fwdfast-p0-mem.its.template` | Boot #39/#40 使用的 `-mem` 变体模板（Lever B `.mem` 数据面） |
| `ITB-LISTING.txt` | FIT 成员清单快照 |
| `pon_powerboot_fp.py` | PON 电源/启动辅助脚本 |
| `xg-md-fwdfast-p0-wp12s11r12-boot51.its` | Boot #51 生产 ITS（装载基址 **0x87000000**；6 区内存映射注释） |
| `fit_layout_check_boot51.py` | Boot #51 六区布局/重叠/裕量检查（含 Boot #50 已证明区间包含判定） |
| `validate_boot51_qemu.py` | Boot #51 生产镜像 QEMU 三重验证（ovpn 修复/容量/19 模块/mesh/macsec） |

组装（在实验服务器上由 `mkimage` 完成）：

```bash
mkimage -f xg-md-fwdfast-p0-mem.its.template xg-md-fwdfast-p0-mem.itb
```

模板中的绝对路径需要改成你的环境：

- `kernel` = `arch/arm64/boot/Image.gz`（本仓库预期 sha `14d27265…`）；
- `fdt` = 板级 DTB（由 `kernel/dts/en7581-xg-040g-md-fp.dts` 编译）；
- `ramdisk` = 打好补丁的 initrd（见下节），加载地址 `0x90000000`；
- `description`、输出文件名按需替换。

> FIT/ITB 中通常包含官方 RouterOS 用户态 rootfs 的 ramdisk。**本仓库不提供该 ramdisk**；
> 用户必须用自己的官方 7.26beta7 材料生成。仓库只提供成员替换与校验工具。

## 2. `initrd/` — cpio 成员替换与校验

| 文件 | 说明 |
|---|---|
| `b18_patch_initrd.py` | 按成员名替换 payload，逐字节保留其他成员（newc cpio） |
| `b18_verify_initrd.py` | 独立校验：成员表、哈希、差异归因 |
| `b18_layout_check.py` | 归档布局/成员顺序检查 |
| `mkinitrd2.py` | 单成员替换的早期实现（保留作交叉复核） |
| `OPS-*.txt` | initrd 增/删/替换/加目录的操作记录 |
| `ROS_INSMOD_RESOLUTION.txt` | `ros.insmod` 列表与模块解析规则 |
| `mkinitrd_trim_ovpn.py` | 生产 initrd 裁剪工具：移除 `*/lib/modules/5.6.3` 成员 + 替换 `/init`，逐字节保留其余成员 |
| `verify_initrd_boot51.py` | 独立成员证明（保留成员 raw-identical / 移除集合精确 / 载荷哈希） |
| `TRIM_563_CONVENTION.md` | **构建约定**：生产 initrd 必须排除 5.6.3 参考模块树（依据/安全性/校验） |

用法：

```bash
python3 b18_patch_initrd.py <base.cpio> <out.cpio> \
    /packet_hook.ko=modules/packet_hook/packet_hook.ko \
    /phy_helper.ko=modules/phy_helper/phy_helper.ko \
    /switch.ko=modules/switch_work_c6/switch.ko \
    /en7581_fp.ko=modules/en7581_fp_work_lag/en7581_fp.ko \
    /bonding.ko=<patched bonding.ko>
python3 b18_verify_initrd.py <base.cpio> <out.cpio> verify.txt
```

- 基线 initrd 必须来自用户自己的官方 RouterOS 7.26beta7 rootfs 转制；
- 替换是 **增量** 的：只改指定成员，其他成员 raw-identical；
- `b18_verify_initrd.py` 会列出差异成员并给出逐成员哈希。

> **5.6.3 裁剪约定（2026-12-06 起，强制）**：生产 initrd 构建必须排除 `*/lib/modules/5.6.3`
> 参考模块树（Boot #50 板级 ENOSPC 根因处置；400 成员 / 11,111,437 B）。详见
> `initrd/TRIM_563_CONVENTION.md`。官方 loader 只解析 `/lib/modules/6.18.60/…`，5.6.3 树
> 从不加载。

## 3. `memtool/` — console `.mem` 结构分析工具（Lever B）

| 文件 | 说明 |
|---|---|
| `memtool.py` | `.mem` 容器解析/往返工具（parse→rewrite 逐字节相同） |
| `wp12t_console_mem_structure.md` | `.mem` 容器格式、菜单挂载判据、无损工具 |
| `06_mount_edit_draft.md` | 菜单挂载数据编辑草案 |
| `wp12w_music_handler_gate_and_mem_mount.md` | MUSIC handler 无条件注册与 Lever B 挂载记录 |

**不包含** 官方 `console/*.mem` 二进制；工具只处理用户自己提供的 `.mem`。
核心结论：`.mem` 是加载地址上的内存镜像（VA = file offset + base），记录长度随 class
变化；菜单是否可达由“父向量同名记录顺序 + 容器位 + 程序标记”的数据条件决定，不是平台
剖面代码门控。Lever B 在 QEMU 18/18 菜单可见；数据面仍 `no such switch`（见 RESEARCH-STATE）。

## 4. `portinfo/` — 板侧 portinfo 探针

| 文件 | 说明 |
|---|---|
| `portinfo.c` | PON 项目 portinfo 源（未修改） |
| `portinfo_eth5.c` | 板级 eth5 变体（thin wrapper） |
| `build_portinfo.sh.lab-original` | 实验服务器原始构建脚本（路径为 lab 绝对路径） |
| `build_portinfo.sh` | 本仓库适配版（相对 `KDIR`/`TOOLCHAIN`） |

```bash
KDIR=<patched kernel> TOOLCHAIN=<PONWRT toolchain> ./build_portinfo.sh
```

产出 `portinfo_eth5.ko`，供 Bring-up 阶段读取端口状态。它是诊断模块，不是数据面必需模块。

## 5. 外部输入（不包含，必须由用户提供）

- 官方 RouterOS 7.26beta7 bundle / rootfs（`/nova/bin`、`/nova/lib`、console `.mem` 原件）；
- 由该 rootfs 转制的基线 initrd；
- 板级 DTB 编译所需的官方/厂商 DTS 参考（如未使用本仓库 `kernel/dts/`）；
- 串口/继电器/TFTP 等板侧基础设施（本仓库不含凭据、不含板控脚本的私有路径）。

本仓库不含：RouterOS 二进制、许可证/身份材料、任何密码/令牌/密钥、`.mem` 二进制、
FIT/initrd 成品、串口原始日志。
