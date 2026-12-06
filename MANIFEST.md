# MANIFEST — opros_fwdfast

- 仓库角色：RouterOS 内核**通用模块**实现（GENERIC / COMMON）。
- Provenance：单仓 `opros_fwdfast` **原地重构**（保留全部 campaign 历史）；
  拆分基线 `f4effb48cfad41d19df95ddbe3e22346037aa5bc`（2026-12-06）。
- 设计：`wp12s11r6_split_design.md`（sha `cafb2db4…`）；重算与逐路径映射见 `SPLIT.md`。
- 拆出目标：`opros_dev`（平台后端/内核补丁/PONWRT）180 文件；
  `opros_build`（构建环境/项目文档/板级证据）1828 文件。

## 内容统计

| 目录 | 文件数 |
|---|---:|
| `modules/`（通用模块 90 + bridge2 43 + mesh 10 + ovpn 10 + kernel 2 + 根 5 + baseline 28 + patches 1 + bridge2 README） | 190 |
| `docs/campaign/bridge2_fidelity/` | 52 |
| `docs/notes/` | 27 |
| `docs/recovery/` | 3 |
| 顶层（README/MANIFEST/SPLIT/.gitignore/SHA256SUMS） | 5 |
| **合计（tracked）** | **277** |

- 保留自单仓的 tracked 内容：**270**（modules 188 + docs 82）；另加仓内移动后的 bridge2 README 2 篇。
- 拆分支持新增：**7**（README/MANIFEST/SPLIT/.gitignore + `modules/bridge2/README.md` + `modules/bridge2/baseline/README.md` + SHA256SUMS）。
- 内容字节数（276 个内容文件，不含 `.git`）：**4,593,064 B**。

## 校验

- `SHA256SUMS`：全部 tracked 内容文件（`SHA256SUMS` 自身除外）。
- `modules/SHA256SUMS.modules`：模块源码逐文件哈希（本波按拆分后模块集重生成）。
- credscan（2026-12-06）：**PASS** —— 高信号模式（glpat/私钥/SSH 公钥/ROS_PASSWORD/SSHPASS）与赋值型 secret 扫描 0 命中；本仓无硬编码凭据。

## 关键去向（拆分后）

| 项 | 位置 |
|---|---|
| K1 PPP ABI `0002-…` | `opros_dev/kernel/patches/`（D1 裁定） |
| 内核 reduced 0001（98 文件） | `opros_dev/kernel/patches/` |
| bridge2 sentinel `0003-…` | `modules/bridge2/patches/`（D2 裁定；语义已折叠） |
| bridge2 源码基线（27 文件） | `modules/bridge2/baseline/`（历史，不构建） |
| `en7581_fp` 后端 | `opros_dev/modules/en7581_fp/` |
| 构建 runbook | `opros_build/README.md` |

## #147 基线产物

| 产物 | sha256 |
|---|---|
| `packet_hook.ko` | `315586dcec081f900657ea30405604c4345f3965ad45fe92e4719858a3899a4e` |
| `bridge2.ko` | `1937f1866a72da31bea012890a0eedaaafa2270d958717803a369b11ec5b6027` |
| `switch.ko` | `678f0e0d5a411cc49843566a5879099691b66d1dbcebfee0603ebe727aa9f039` |
| `mesh.ko` | `f12cb6d77b031159719c316db7a661ae95a527717f913dc310657d69a5f861b4` |
| `ovpn.ko` | `e59b61cf3e29d11a9bd20cd7d9b2dd846b85a302cb5c27da6166a9b094aeb141` |
