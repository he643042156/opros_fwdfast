# wp12s11r10 — mesh.ko / ovpn.ko 偏离与豁免登记

- 文档 ID：`WP12S11R10-EXEMPTIONS-20261206`
- 日期：2026-12-06
- 范围：本波对 `$R/mesh/`、`$R/ovpn/` 恢复源码所做的全部修改，以及为 QEMU 验收对 selftest/probe 的修改。
- 规则依据：R-03（冻结/官方二进制冲突时以官方为准；须证据 + 豁免条目 + 可回退 patch）、R-10（证据可溯源）；REA 伪代码为行为权威。
- 回退方式：每条均给出独立、可回退的修改点；删除/还原该修改即回到恢复报告交付原样。

## 1. 模块源码偏离

### D-1 mesh：`io_port_del` 6 参签名（构建修复）

- 现象：首次构建 `error: initialization of 'int (*)(...) 6 args' from incompatible pointer type 'int (*)(priv, dev)'`。
- 证据：REA `mesh_ioctl` 0x101770 对 16 项表统一以 6 参间接调用；REA `mesh_delport` 0x1019b0 直调 `io_port_del(port->mesh, port->dev, 0, 0, 0, 0)`。Ghidra 因未用后四参而推断为 2 参。
- 修改：`mesh.h`/`mesh_ioctl.c` 声明与定义改为 6 参（未用参数 `(void)`）；`mesh_main.c` 的 `mesh_delport` 传 `NULL, 0, NULL, 0`。
- 行为影响：无（vendor ABI 即 6 参；后四参被忽略）。
- 回退：恢复 2 参声明——模块无法编译，仅用于对照。

### D-2 mesh：`ioc.len > 512` 钳制（安全偏离，vendor 缺陷）

- 现象：官方 daemon 触发 `MIO cmd 10`（FLOOD）时 `len=0x606`；内核 `io_flood` 从 512 B 的 `struct mesh_ioc.data` 读取 1542 B，越过 6.18 内核栈顶，`Unable to handle kernel paging request`（`mesh_skb_ctrl+0xac`/`io_flood+0x34`）。
- 证据：
  - REA `mesh_ioctl` 0x101770 只 `copy_from_user(0x214)`，`data[512]`；
  - 用户态 wrapper `0x155cc` 只 `memcpy(min(len,0x200))`，但把**未钳制的 len** 写入结构；
  - vendor `io_send` 0x10147c / `io_flood` 0x101550 直接 `memcpy(param_4)`。
  - 即：官方 UAPI 只能表示 ≤512 B 载荷，>512 时官方实现本身越界读栈（恢复报告 待证 9）。
- 修改：
  - dispatcher 在长度校验后：`if (ioc.len > 512) { pr_warn_ratelimited(...); ioc.len = 512; }`；
  - `io_rexmit`：`if (flen > len - 4) flen = len - 4;`（内层长度不得越出 512 B 数据区）。
- 行为影响：>512 B 的 FLOOD/SEND 被截断到 512 B（官方为“越界读 + 发送栈垃圾”的不确定行为）。≤512 B 完全不变。
- 回退：删除两处钳制块，恢复 vendor 原样（会导致 6.18 下 Oops）。
- 说明：这是**安全化偏离**，不是 parity；板级需要观察大 PREQ/大帧场景（见集成报告 待证 4）。

### D-4 ovpn：`ip6_route_output_flags` 返回类型（6.18 API）

- 现象：构建错误 `assignment to 'struct rt6_info *' from incompatible pointer type 'struct dst_entry *'`。
- 证据：6.18 `include/net/ip6_route.h:86`；`dst_rt6_info()` 宏在 `include/net/ip6_fib.h:238`（`ip6_route.h` 已包含）。
- 修改：先接 `struct dst_entry *dst`，检查 `IS_ERR(dst) || dst->error` 并 `dst_release(dst)`；`rt = dst_rt6_info(dst)` 后按 vendor 比较 `rt6i_gateway`。
- 行为影响：等价（同一 dst 对象、同一释放路径）。
- 回退：恢复旧赋值——无法编译。

### D-5 ovpn：`dev_addr_mod` 记账（6.18 netdev）

- 现象：QEMU 在 `ovpn_netdev_reg` 与 DEL 时 `Incorrect netdev->dev_addr` WARN（Current `02 00 00 00 00 01` / Expected 全 0）。
- 证据：6.18 `dev_addr_check()`/`dev_addr_shadow` 记账；`dev_addr_mod()` 为 `EXPORT_SYMBOL`；`dev_addr_set()` 只复制 `dev->addr_len` 字节（tun 为 0），不能用于本场景。
- 修改：`ovpn_dev_set_mac_address()` 与 `ovpn_netdev_reg()` 中 `memcpy(dev->dev_addr, …)` → `dev_addr_mod(dev, 0, …, ETH_ALEN)`。
- 行为影响：等价且消除 WARN；对 tun（ARPHRD_NONE）仍写入 6 B MAC，与 vendor 一致。
- 回退：恢复 memcpy（触发 WARN，功能不受影响）。

### D-6 ovpn：RX EAGAIN/非 ACTIVE 路径补 drain（恢复源码缺陷，回到官方行为）

- 现象：selftest RX 数据包解密成功（`dec ret=0 len=10`）但 netdev 计数 0、无 deliver；控制帧路径正常。
- 证据：vendor `ovpn_socket_read` 0x102e80 伪代码 `LAB_00102f2c: iVar8 = -1; goto LAB_00102f30;`，`LAB_00102f30` 即 drain 循环；恢复源码在 EAGAIN 与非 ACTIVE 分支直接 `return -1`，跳过函数尾 drain。
- 修改：两个早退分支先调用 `ovpn_socket_drain_rx(s)` 再 `return -1`（仅 UDP 路径；TCP 路径保持原样）。
- 行为影响：修复数据面；与 vendor 一致。修复后 selftest `RESULT PASS`。
- 回退：删除两次 drain 调用（RX 数据永远不交付）。

## 2. 验收工具修改（非模块行为）

| 工具 | 修改 | 理由 |
|---|---|---|
| `ovpn/tools/ovpn_selftest.c` | RX/控制帧 `sendto` 目的地由 peer 改为 `local`（kernel socket 绑定地址） | 原实现把包发给 peer 自己，内核 socket 收不到 |
| 同上 | TX pid 改从 `rbuf+4..7` 读取；载荷校验改到 `rbuf+8+28`（IPv4/UDP 头之后） | 原偏移错位 |
| 同上 | stats ioctl 返回码检查；RX 计数改为最长 2 s 的有界轮询 | 避免时序假阴性并验证 ioctl |
| `mesh/tools/mesh_probe.c` | 新增（无 vendor 对应）：按官方 0x89f5/0x89f7 UAPI 配置 encap profile 并发送探针 | 官方 daemon 的以太 profile 不使用 0x9aaa；需要内核路径证据 |

## 3. 结论

- D-1/D-4 为纯构建适配；D-5 为 6.18 记账适配；D-6 为恢复源码缺陷修正（回到官方伪代码）；
- D-2 是唯一“行为偏离”，且偏离对象是官方自身的越界缺陷（UAPI 无法表示 >512 B），属于必要安全化，已在集成报告与板级门禁中标注；
- 全部修改均有独立回退点；恢复源码原样保留在波次前快照与恢复报告清单中。
