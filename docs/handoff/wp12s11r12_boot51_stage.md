# Boot #51 装载输入（staging）— wp12s11r12 生产 FIT

- 日期：2026-12-06（CST，服务器 `ax3lab`）
- 产物根：`$S/mom_impl/fit_rebuild/`，
  `$S = /home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod/realdevice_merge/staging/wp12`
- 状态：**服务器侧构建 + QEMU 验证完成，等待板级 Boot #51**（本文件只列装载所需输入与判据）

## 1. 必装产物

| 项 | 路径 | SHA-256 | 大小 |
|---|---|---|---|
| **FIT（生产）** | `fit/xg-md-fwdfast-p0-wp12s11r12-boot51.itb` | `e9b97f202b37f81b6f60ff51f229b8cdca4df3a24496280580cc1b2922115c18` | 126,866,183 B |
| 内核成员 | （FIT 内）`Image.gz-k147` | `1d9d8c86f71ce388c4511e8d8bf58f4e6eda9c73440a627c724d943cc1dc25a5` | 17,089,243 B |
| fdt 成员 | （FIT 内）`dtb-k146-br2.dtb` | `83ba0217c931c0115f9da549663cd678ee8fff9b0731c7c9ff303ab7d76f7d08` | 24,293 B |
| ramdisk 成员 | （FIT 内）`initrd-boot51-k147-ovpnfix-trim563.cpio` | `b6c836f26a597af49a601e7f4e38ef2b03178f33cb7fc7286297e40bc5ecc658` | 109,750,828 B |
| ITS | `build/xg-md-fwdfast-p0-wp12s11r12-boot51.its` | `c46fa74c14b2ea6dd3780822a42e86847c32b87028eb1ad1b7c782ca0bcc6682` | 2,659 B |

成员证明：`evidence/fit_members/fit_member_proof.json` = **PASS**（三成员逐字节一致）；布局检查：`evidence/fit_layout_check_boot51.txt` = **PASS**。

## 2. 装载方式（U-Boot）

```
tftpboot 0x87000000 xg-md-fwdfast-p0-wp12s11r12-boot51.itb
bootm 0x87000000
```

- **0x87000000 为唯一允许基址**；`0x86000000` 在 Boot #50 尝试 1 已被 U-Boot LMB 拒绝（`trying to overwrite reserved memory`）。
- 新 FIT 源区 `[0x87000000, 0x8E8FD307)` **严格位于 Boot #50 已启动成功的区间** `[0x87000000, 0x8F3A5D6F)` 内；FIT→fdt 裕量 19,934,457 B（比 Boot #50 的 8,757,905 B 增加 11,176,552 B）。
- 内存映射（实际尺寸）：kernel `0x82000000..0x84850000`；fdt `0x8FC00000..0x8FC05EE5`；ramdisk `0x90000000..0x968AAA2C`。

## 3. 本镜像包含的修复（与 Boot #50 的差异）

1. **ovpn compat 修复（核心）**：`/init` = `a61e2478…`（847,120 B），compat init 开机静态创建 `/ros/dev/ovpn`（字符设备 10:251）。Boot #50 的官方 `/interface ovpn-client add` 60 s 超时根因即该 chroot 节点缺失（REA：官方 ppp `0x43c60` 打开失败 `exit(1)`）。QEMU 正式修复证明：同一条 add **0.40 s** 成功、客户端对象建立、ppp 存活、`ovpn.ko` refcount 1。
2. **initrd 裁剪**：移除 400 个从未加载的 5.6.3 参考模块成员（11,111,437 B 载荷），initrd 由 120,927,380 B 降至 109,750,828 B；其余成员逐字节不变（`evidence/initrd_member_proof_boot51.json` PASS）。板级 rootfs 预计可用 ≥ 11,760 KiB（Boot #50 RAM-only 修复的实测释放量；本波裁剪为超集）。
3. **ITS 基址**：见 §2。

## 4. Boot #51 板级判据（建议）

| 门 | 判据 |
|---|---|
| G0 身份 | FIT `e9b97f20…`/126,866,183 B；成员证明 PASS；`tftp_bytes=126,866,183` |
| 装载 | `tftpboot 0x87000000` 成功；banner `#147` |
| rootfs 容量 | `df` 可用 ≥ 11,760 KiB；0 `not enough space`/`cfg store ERROR`；`/ipv6` 菜单存在 |
| **ovpn 官方路径** | `TC-INTERFACE-OVPN-CLIENT` CBC/GCM 两轮：add < 2 s、无 `action timed out`、client 对象、ppp 存活、`ovpn.ko` refcount 1、`/ros/dev/ovpn` 10:251 |
| ppp 回归 | ppp/l2tp/pppoe 既有门回归（本镜像 `/dev/ppp` 108:0、`/dev/l2tp` 10:240 不变） |
| mesh/macsec spot | mesh 0x9aaa 探针；macsec `open-encrypted` + monitor；模块由 `/ros/lib/modules/6.18.60/...` 解析 |
| 19 模块 | `ros.insmod` 19 项按序 Live；`/proc/modules` 21 Live（+roscompat+ovpn） |
| G6 | `/export` 0/0、`write-sect` 0/0、0 crash、0 `symbol_get` |

## 5. 回退

- Boot #50 生产 FIT `c8986d49…` / 138,042,735 B + initrd `3383bcd4…` / 120,927,380 B（若上板 rootfs 仍紧，按 Boot #50 已登记的 RAM-only `rdinit=/bin/sh` 5.6.3 修复流程）。
- compat 修复回退：删除 `compat_init.c` 中 6 行补丁 → 重建 `/init`（回到 `7ea51b7a…`）→ 重打 initrd/FIT；无官方二进制改动。
