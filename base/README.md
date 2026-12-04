# base/ — PONWRT 基线锚点

## 1. 基线提交

| 项 | 值 |
|---|---|
| 仓库 | `https://github.com/pbs05/ponwrt.git` |
| 提交 | `f6977f2947eb355b106470354feae3d14868fbdd` |
| 提交标题 | `ci: show the tag in release workflow runs` |
| 目标 | `airoha/an7581`（`CONFIG_TARGET_airoha_an7581=y`，MULTI_PROFILE） |
| 内核 | Linux 6.18.60（PONWRT target 内核） |
| 实验服务器 checkout | `/home/free/xg-040g-md/src/ponwrt` |

提交完整信息（`git show -s`）见同目录 `ponwrt-base-commit.txt`。

## 2. PONWRT 侧内核源码是如何产生的

PONWRT 是 ImmortalWrt/OpenWrt 风格的构建树。构建时 OpenWrt 构建系统会：

1. 解包 `linux-6.18.60` 源码；
2. 按顺序应用 `target/linux/airoha/patches-6.18/*.patch`；
3. 生成本仓库所基于的“已打补丁内核源码树”。

实验服务器上的产物位于：

```
/home/free/xg-040g-md/src/ponwrt/build_dir/target-aarch64_cortex-a53_musl/linux-airoha_an7581/linux-6.18.60
```

该树是 PONWRT 构建后的 post-patch 源码（包含 PONWRT 自己的 patch series 以及本项目的
`990..998` 号 PONWRT 侧补丁）。

**构建命令**：PONWRT README 的标准构建为 `make -j$(nproc)`（完整构建）。实验服务器上的
build_dir 即由该工程构建产生。若只需内核源码，可尝试 `make target/linux/prepare` /
`make target/linux/compile`；这两条最小路径未在服务器上单独留证，标为 **假设/待证**。

## 3. 复现顺序（关键）

我们的改动位于 **PONWRT 构建产物之上**，不是 PONWRT 基线本身：

```
PONWRT base commit f6977f2
        │
        ├── 应用本仓库 ponwrt/patches/0001-*.patch   （改 PONWRT 树：config、99x patches、ros-pon）
        │
        ├── PONWRT 构建 → build_dir/.../linux-6.18.60（post-patch 内核源码）
        │
        ├── 应用本仓库 kernel/patches/0001-*.patch   （内核树 delta：bridge2/ffsw 移除/DTS/驱动对齐）
        │
        └── 应用 kernel/config/xg-040g-md-realdev.config → 构建 6.18.60 realdev 内核
```

PONWRT 自己的 patch series 是 PONWRT 的事；本仓库只记录“从该基线到当前状态”的增量。

## 4. 基线证据

- `ponwrt-base-commit.txt` — `git show -s` 完整输出 + remote URL。
- `../ponwrt/evidence/ponwrt-status-porcelain.txt` — 交付时 PONWRT 工作树状态（3 个已跟踪修改 + 若干未跟踪新文件）。
- `../ponwrt/evidence/ponwrt-tracked.diff` — 已跟踪文件的原始 diff。
- `../ponwrt/evidence/ponwrt-tracked-diffstat.txt` — diffstat。

> 注意：PONWRT 源码根目录自带 `private-key.pem` / `public-key.pem`（上游 ImmortalWrt 的包签名密钥）。
> 本仓库 **不包含** 这些文件，也不包含任何密钥/凭据。
