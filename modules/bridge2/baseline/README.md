# modules/bridge2/baseline — 拆分前 6.18 vendor 基线（历史）

本目录是单仓时代 `kernel/bridge2-source/`（27 文件）在拆分后的落点，按设计 R-S6
“bridge2 源码随 opros_fwdfast”迁入。

## 1. 来源与时间

- 来源：`opros_fwdfast` @ `f4effb4` 的 `kernel/bridge2-source/`；
  更早由 `42da591`（“kernel: anchor PONWRT f6977f2 and ship the 6.18.60 realdev
  kernel delta”）入库。
- 内容：GPL `bridge2/` 移植到 6.18 的 27 文件基线，含
  `bridge2.h`、`bridge_fastpath.c`、`bridge_multicast*.h`、`fast_path.c`、
  `ctl.h`、`br_dhcp_snooping.c` 以及 18 个 bridge 对象源；另有 `strings_dump.txt`
  （REA 字符串取证）与 `Makefile`（`ccflags -I../include -I../packet_hook`）。

## 2. 与当前规范树的关系

- **当前规范树**：上一级 `modules/bridge2/`（43 文件，Boot #49 模块化产物；
  导出面 21/21 对齐官方 `e492c37e…`）。
- **本目录是历史基线**：它不是当前构建源，**不随 `build_all.sh` 构建**；
  同名文件与规范树存在差异（`br.c`/`br_fdb.c`/`br_private.h`/`ctl.h`/`fast_path.c`
  均已演进）。
- 保留原因：provenance/审计（设计 §2.2.1 的“源码基线”）与过渡对照；删除会丢失
  早期 vendor 移植的 `bridge2.h`/`bridge_fastpath.c` 等未被新树继承的文件。

## 3. 使用纪律

- 不要从本目录构建 `bridge2.ko`；构建命令与顺序见 `../README.md`。
- 不要把本目录的 `ctl.h`/`br_private.h` 复制回规范树（sentinel 语义已折叠进规范树）。
