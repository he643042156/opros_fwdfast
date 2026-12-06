# SPLIT — opros_fwdfast 原地重构记录

- 拆分日期：2026-12-06（服务器 `ax3lab`）
- 方式：**原地重构**——保留仓名与全部 campaign 历史；内容以普通 `git rm`/`git mv`
  提交移出，**不 rewrite、不 force-push**（设计 R-S9 / D11）。
- 源 HEAD：`f4effb48cfad41d19df95ddbe3e22346037aa5bc`（2278 tracked files）
- 设计：`wp12s11r6_split_design.md`（sha `cafb2db4…`）；按当前 HEAD 重算。

## 1. 保留（本仓，270 文件）

| 目录 | 文件数 | 内容 |
|---|---:|---|
| `modules/` | 188 | 通用模块 90 + bridge2 43 + mesh 10 + ovpn 10 + `modules/kernel` 2 + 模块根 5 + `bridge2/baseline` 27 + `bridge2/patches` 1 |
| `docs/campaign/bridge2_fidelity/` | 52 | bridge2 语义/模块化/官方奇偶验收与 wp12s11r7 证据 |
| `docs/notes/` | 27 | switch 9 + ppp 9 + cls_fw 2 + cls_linear 1 + imq 1 + pppoefp 1 + 根 4 |
| `docs/recovery/` | 3 | mesh/ovpn 恢复 dossier + ovpn add 根因 |
| **合计** | **270** | 另加拆分支持新增 5 文件：README/MANIFEST/SPLIT/.gitignore/SHA256SUMS |

### 1.1 仓内移动（保留历史）

| 原路径 | 新路径 | 原因 |
|---|---|---|
| `kernel/bridge2-source/`（27） | `modules/bridge2/baseline/` | R-S6：bridge2 源码随 fwdfast；baseline 是拆分前 6.18 vendor 基线 |
| `kernel/patches/0003-ros-bridge2-switch-group-16bit-sentinel.patch` | `modules/bridge2/patches/` | D2 裁定：sentinel 随 bridge2；语义已折叠进模块源码 |

## 2. 移出（2008 文件）

| 目标 | 文件数 | 内容 |
|---|---:|---|
| `opros_dev` | 180 | `modules/en7581_fp_work_lag`、`modules/alder_eth`、`kernel/`（PATCHES/config/dts/patches）、`ponwrt/`、`harness/gate/`、平台 notes 52、macsec 恢复 |
| `opros_build` | 1828 | `base/`、`build/`、`harness/`（非 gate）、`docs/`（board/campaign 治理/exemptions/handoff/qemu 等）、`modules/` 构建脚本 3、顶层 README/MANIFEST/SHA256SUMS/.gitignore |
| **合计** | **2008** | 270 + 2008 = 2278（拆分前 tracked 总数） |

关键移出项：

- **K1 `0002-ros-ppp-siocgpppstats-44b.patch` → `opros_dev/kernel/patches/`**
  （2026-12-05 主代理 D1 裁定；设计原建议留 fwdfast）。
- `kernel/patches/0001-*`（full-116，含 net/bridge 集成）→ `opros_dev`，并已生成
  reduced-98（bridge2 模块化后核内不再有 net/bridge）。
- `en7581_fp_work_lag/` → `opros_dev/modules/en7581_fp/`（D4 更名）。
- `harness/gate/` → `opros_dev/tests/wp12merge_gate/`（D5）。
- `docs/notes/` 的 dev/build 部分按设计 §2.6.4 分流。

移除提交的 message 与 `opros_dev/SPLIT.md`、`opros_build/SPLIT.md` 相互引用；本仓
不保留被移出文件的副本（历史仍在本仓 git 对象中，可追溯）。

## 3. 设计后新增内容的归属（重算说明）

设计按 `e37eceb`（1115 files）编制；本波按 `f4effb4`（2278 files）重算。新增内容中
归本仓的部分：

| 新内容 | 文件数 | 依据 |
|---|---:|---|
| `modules/bridge2/`（6.18 桥源码 + vendor 增量，模块化产物） | 43 | R-S6 / 2026-12-05 追加裁定 |
| `modules/mesh/` | 10 | R-S3 通用协议模块 |
| `modules/ovpn/` | 10 | R-S3 通用协议模块 |
| `docs/campaign/bridge2_fidelity/` 新增证据 | 48 | R-S1 代码与实现笔记同仓（原设计已含 4） |
| `docs/recovery/` mesh/ovpn/ovpn-add | 3 | R-S1 |
| `modules/README.md`/`build_all.sh`/`verify.sh`/`SHA256SUMS.modules` 的更新 | — | 随通用模块 |

## 4. 配平

| 项 | 文件数 |
|---|---:|
| 拆分前 monolith tracked | 2278 |
| 本仓保留（含仓内移动） | 270 |
| 移到 dev | 180 |
| 移到 build | 1828 |
| 校验 | 270 + 180 + 1828 = 2278 |

## 5. 构建相关指针

- 内核补丁与 defconfig：`opros_dev/kernel/PATCHES.md`；
- 多仓构建 runbook：`opros_build/README.md`；
- bridge2 构建顺序：`modules/bridge2/README.md`；
- K1 与 bonding 的 build-time 纪律：`opros_dev/kernel/PATCHES.md` §3/§6。
