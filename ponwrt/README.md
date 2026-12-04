# ponwrt/ — 对 PONWRT 树本身的修改

## 1. 结论

PONWRT 树 **不是 clean 的**。交付时 `git -C $P status --porcelain` 显示：

- 3 个已跟踪文件被修改：
  - `target/linux/airoha/an7581/config-6.18`
  - `target/linux/airoha/image/an7581.mk`
  - `target/linux/airoha/modules.mk`
- 11 个未跟踪新文件：
  - `target/linux/airoha/an7581/config-6.18.pre-ros`
  - `target/linux/airoha/base-files/usr/sbin/ros-pon`
  - `target/linux/airoha/patches-6.18/990..998-xg-040g-md-*.patch`（9 个）

以上全部导出为 **`patches/0001-xg040g-md-ponwrt-target-changes.patch`**（14 个 diff，
588 KB）。这是真实 diff：在 PONWRT base commit 的临时 shared clone 中重放已跟踪 diff、
拷入未跟踪文件后 `git add -A` + `git diff --cached --binary` 生成。

## 2. 验证

对干净的 PONWRT base commit 新 clone 执行：

```
git apply --check --verbose patches/0001-xg040g-md-ponwrt-target-changes.patch
```

结果：14 个文件全部 `Checking patch ...` 通过，**rc=0**。

## 3. 应用

```bash
git clone https://github.com/pbs05/ponwrt.git ponwrt
cd ponwrt
git checkout f6977f2947eb355b106470354feae3d14868fbdd
git apply <repo>/ponwrt/patches/0001-xg040g-md-ponwrt-target-changes.patch
```

应用后 PONWRT 构建系统会在解包内核时自动应用新增的 `990..998` 补丁，并生成
`build_dir/.../linux-6.18.60`（见 `base/README.md`）。

## 4. 文件内容说明

| 文件 | 作用 |
|---|---|
| `config-6.18` | 打开 QEMU virt、RouterOS 兼容、fwdfast/roscompat、netfilter 等内核配置 |
| `config-6.18.pre-ros` | 修改前的配置备份（PONWRT 侧留档） |
| `modules.mk` | 内核模块打包条目 |
| `image/an7581.mk` | 镜像打包调整 |
| `base-files/usr/sbin/ros-pon` | 板侧 PON 启动辅助脚本 |
| `990-...kernel-hooks.patch` | 内核快速路径 hook 骨架 |
| `991-...fwdfast-driver.patch` | PONWRT 内置 fwdfast 驱动（在 realdev 内核补丁中被移除，改用 out-of-tree 模块） |
| `992-...xt-fastpath.patch` | xtables fastpath |
| `993-...roscompat.patch` | RouterOS 兼容层 |
| `994-...roscompat-ipv6-helper.patch` | IPv6 helper |
| `995-...routeros-rtnl-compact-link.patch` | RTNL compact link |
| `996-...fwdfast-percpu-reserve.patch` | per-CPU reserve |
| `997-...mpls-fastpath.patch` | MPLS fastpath |
| `998-...xfrm-user-compat.patch` | XFRM 用户态兼容 |

## 5. 证据

- `evidence/ponwrt-status-porcelain.txt` — 交付时工作树状态。
- `evidence/ponwrt-tracked.diff` — 3 个已跟踪文件的原始 diff。
- `evidence/ponwrt-tracked-diffstat.txt` — diffstat。

> 未跟踪文件的内容已完整进入 `patches/0001-*.patch`；无需再从任何私有路径拷贝。
