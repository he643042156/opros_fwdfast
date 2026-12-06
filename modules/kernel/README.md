# modules/kernel — 内核 ABI 头参考（权威版在 opros_dev）

本目录只保留 **参考副本** `ros_fastpath.h`；内核树所需的私有 ABI 由
`opros_dev/kernel/patches/0001-xg040g-md-realdev-vs-ponwrt.patch`（reduced）新增/修改，
权威文件是补丁中的 `include/linux/ros_fastpath.h`。

## 1. 归属（拆分后）

| 内容 | 归属 | 说明 |
|---|---|---|
| `include/linux/ros_fastpath.h`（权威） | `opros_dev` 主补丁 | 应用 0001 后出现在内核树 |
| `ros_fastpath.h`（本目录） | `opros_fwdfast` | 参考副本，便于模块开发时查 ABI；哈希与补丁内权威版可能不同（T-11） |
| `apply_kernel_support.py` | `opros_dev/kernel/tools/legacy/` | 历史准备脚本，已被主补丁取代，不进构建路径 |
| DTS 助手/说明 | `opros_dev/kernel/dts/` | 板级 DTS 属平台 |

## 2. 纪律

- **不要**在本仓运行内核树准备脚本或修改内核树；内核补丁/配置全部由 `opros_dev` 维护。
- 模块构建以 `KDIR` 中已应用补丁的内核树为准；本目录头文件仅作阅读参考。
- 若发现参考副本与补丁内权威版不一致，以 `opros_dev` 主补丁为准并在本文件登记。

## 3. 相关

- `opros_dev/kernel/PATCHES.md`：补丁清单、应用顺序、#147 基线；
- `opros_dev/kernel/config/xg-040g-md-realdev.config`：`CONFIG_BRIDGE=n`、`CONFIG_MACSEC=m`。
