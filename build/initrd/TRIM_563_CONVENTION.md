# initrd 构建约定：排除 5.6.3 参考模块树（永久）

- 立规日期：2026-12-06（wp12s11r12）
- 适用范围：所有 XG-040G-MD 生产 initrd / FIT 重建
- 依据：Boot #50 板级 ENOSPC 缺陷 + 官方 loader 模块解析路径 REA

## 1. 规则

生产 initrd 构建**必须排除**以下成员（成员名包含 `/lib/modules/5.6.3` 或以
`/lib/modules/5.6.3` 结尾者）：

```
ros/lib/modules/5.6.3/
ros/bndl/ppp/lib/modules/5.6.3/
ros/bndl/security/lib/modules/5.6.3/
ros/bndl/wifi/lib/modules/5.6.3/
ros/bndl/hotspot/lib/modules/5.6.3/
```

Boot #50 initrd 中这些树共 **400 个成员 / 11,111,437 B 载荷**（按块取整约 11.7 MiB）。
裁剪后保留其空父目录 `ros/bndl/*/lib/modules`（与板级 `rm -rf <tree>` 语义一致）。

## 2. 为什么安全（证据）

1. **运行系统从不加载它们**：官方 libumsg `insmod`（REA 0x52c40）解析
   `/lib/modules/$(uname -r)/<name>`；我们的内核 `uname -r` = `6.18.60`，chroot 内即
   `ros/lib/modules/6.18.60/…`。生产 19 模块集合全部为 6.18.60（vermagic 审计
   182/182 = `6.18.60 SMP mod_unload aarch64`）。
2. **无路径引用**：对裁剪后的 1,178 个成员全量扫描，唯一含字面量 `5.6.3` 的剩余文件是
   `probe/probe_ctl.sh` 的 API 漂移注释（`__close_fd (5.6.3) -> close_fd (6.18 …)`），
   非路径；无符号链接指向 5.6.3。
3. **板级缺陷**：Boot #50 initrd 120,927,380 B 使板级 147.3 MiB rootfs 100% 满
   （GC/cfg-store ENOSPC、`mode`/`crossfig` 退出、`/ipv6` 菜单缺失）。RAM-only 修复
   只删除其中 2 棵 5.6.3 树即释放 11,760 KiB 并恢复全功能；本约定把该修复固化进镜像。
4. **官方 5.6.3 树只是参考副本**：6.18.60 内核无法加载 5.6.3 vermagic 模块；若未来
   需要某个官方 5.6.3 驱动，必须走「REA → 恢复源码 → 6.18.60 重编」流程，而不是把
   5.6.3 `.ko` 放进 initrd。

## 3. 构建与校验

- 工具：`build/initrd/mkinitrd_trim_ovpn.py`
  - 输入：基座 initrd（本波为 Boot #50 `3383bcd4…`）、新 `/init`；
  - 校验并移除 `*/lib/modules/5.6.3` 成员，其他成员 raw-identical 复制；
  - 输出 JSON 证明（移除集合名/载荷哈希、保留成员逐字节相同、大小差）。
- 独立复核：`build/initrd/verify_initrd_boot51.py`（第二实现）。
- 每次重建后必须运行：
  1. 成员证明（保留成员不变 + 移除集合 = 400 或按新基座重算）；
  2. 全量审计：剩余成员名/内容/符号链接无 5.6.3；`.ko` vermagic 均为 6.18.60；
  3. 19 个生产 `ros.insmod` 模块路径存在。

## 4. 回退

如某次实验需要 5.6.3 参考树（仅限参考/取证，不是运行依赖），从官方 7.26beta7 rootfs
重新加入同名路径即可；生产镜像不得包含。回退不需改任何官方二进制。
