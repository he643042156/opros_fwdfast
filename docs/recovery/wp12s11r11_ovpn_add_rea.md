# wp12s11r11 — 官方 `/interface ovpn-client add` 动作超时根因：chroot `/ros/dev/ovpn` 缺失导致 ppp `exit(1)`

- 文档 ID：`WP12S11R11-OVPN-ADD-REA-20261206`
- 日期：2026-12-06（CST，服务器 `ax3lab`）
- 波次：wp12s11r11（ovpn-client add 超时根因）；**仅服务器侧**：REA 语料 + 全栈 QEMU 复现；**未上板、未 flock、未 git push**
- 板卡背景：Nokia XG-040G-MD（Airoha EN7581），官方 RouterOS 7.26beta7 用户态，内核 #147，Boot #50 生产 FIT
- 交付根：`$S/mom_impl/ovpn_add_rea/`，其中
  `$S = /home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod/realdevice_merge/staging/wp12`
- 本报告即验收记录：每个结论给出 REA 函数地址 + 语料路径 / 运行时证据；未能钉死的一律列入第 8 节「待证」。

---

## 0. 结论摘要

| 项 | 结论 | 关键证据 |
|---|---|---|
| **超时发生点** | 不是 `net` 或 `ppp` 内部某个无限循环；`/interface/ovpn-client add` 由 parser 动作层同步等待 `net` 完成该动作，`net` 把 type 44（ovpn-out）作为 remote provider 转发给 ppp（程序 27），**ppp 在应答前 `exit(1)` 退出**，动作永不完成，约 60 s 后 parser 打印 `action timed out … (13)` | parser 字符串 `0xc139a`（REA search）；QEMU 实测 60.3/60.4 s；RouterOS log 与板级原文逐字一致 |
| **ppp 为什么退出** | 官方 ppp 首次构造 OVPN 会话时（`FUN_0004ef6c`）惰性调用 `FUN_00043bc8`+`FUN_00043c60`；`FUN_00043c60` 执行 `open("/dev/ovpn", O_RDWR)`，失败即打印 `failed to open /dev/ovpn` 并 **`exit(1)`**。此时 `ovpn.ko` 已由同一 ppp 的模块组加载（host devtmpfs `/dev/ovpn` 10:251 已出现），但 **ppp 的 chroot `/ros` 内 `/ros/dev/ovpn` 不存在** → `ENOENT` → `exit(1)` | REA `0x4ef6c`、`0x43bc8`、`0x43c60`；QEMU loader 日志 `SIGCHLD, status 0x100`（= exit 1） |
| **缺失输入** | Boot #50 initrd 的 `/ros/dev` 由本项目 compat init 在启动时**静态构建**（`make_node`/`mirror_dev_nodes`），其中只有 `ppp`(108:0)、`l2tp`(10:240) 等，**没有 `ovpn`(10:251)**；`mirror_dev_nodes()` 只镜像启动时已存在于 host `/dev` 的节点，ovpn.ko 是运行期由 ppp 惰性加载的，因此该节点永远不会进入 chroot | 源码 `ros-compat/tools/compat_init.c`（`make_node` L625、`make_misc_node` L641、`mirror_dev_nodes` L672、ppp/l2tp 节点 L2990/L2994、mirror 调用 L3018）；板级串口 mirror 清单；QEMU `/ros/dev` 实测 |
| **修复** | 最小修复：在 compat init 的 chroot 设备节点表中增加一行 `make_node("/ros/dev/ovpn", S_IFCHR | 0600, 10, 251);`。`make_node` 已存在、幂等（EEXIST 忽略），与 `ppp`/`l2tp` 的既有做法完全同型；不改任何官方二进制 | QEMU 因果验证：`mknod /ros/dev/ovpn c 10 251` 后，同一条 add 从 60.3 s 超时变为 **0.4 s 成功**；客户端对象建立、ppp 存活、ovpn.ko refcount 1 |
| **判定** | **CONFIRMED（机制钉死）**：QEMU 全栈完整复现（同一条 RouterOS 错误原文、同一 ppp exit 码、同一模块/设备状态），并通过「去掉节点→失败 / 补上节点→成功」的因果对照。板级复核（同一修复的 FIT + `TC-INTERFACE-OVPN-CLIENT` CBC/GCM）在下一构建波执行 | 本报告 §5、`evidence/qemu_repro/` |

> 一句话：**不是 ovpn.ko 数据面问题，也不是模块路径问题；是我们的 compat init 给 RouterOS chroot 造 `/dev` 时漏了 ovpn 字符设备。** 官方 ppp 对 `open("/dev/ovpn")` 失败采取 `exit(1)` 的硬失败语义，于是 add 动作永远等不到 ppp 的应答。

---

## 1. 证据来源与方法

### 1.1 板级（只读引用，未接触板卡）

| 证据 | 路径 / 标识 |
|---|---|
| Boot #50 验收报告 | `$S/board32_wp12c50/wp12c50_board50_report.md`（sha `4bdb7ccb…`），§4.3、§7.5 |
| 官方 add 超时原文（CBC/GCM） | `$S/board32_wp12c50/40_ovpn/cbc_ros_log.txt`、`gcm_ros_log.txt`：`action timed out - try again, if error continues contact MikroTik support and send a supout file (13) (/interface/ovpn-client/add; line 1)` |
| 验收 boot 串口 | `$S/board32_wp12c50/10_g1/serial_boot50_copy.log`：ppp 首次启动 pid 1247；compat init 的 `/dev` 镜像清单（L607–618） |
| G1 ovpn 模块装载证明 | `$S/board32_wp12c50/10_g1/result.json` `load_ovpn_insmod_rc0`：`INS_RC=0`、`/dev/ovpn` 10:251、`251 ovpn` |
| initrd 成员证明 | `$S/board32_wp12c50/00_preflight/initrd_member_proof.json`；最终 initrd `3383bcd4…` / 120,927,380 B |

### 1.2 QEMU 全栈（服务器侧，本次新增）

- 内核：`Image.gz-k147`，sha `1d9d8c86…`（= Boot #50 FIT 内核成员）
- initrd：`initrd-boot50-k147-mesh-ovpn-macsec.cpio`，sha `3383bcd4…`（= Boot #50 生产 initrd）
- 机器：`qemu-system-aarch64 -M virt -cpu cortex-a53 -m 2048 -smp 2`，QEMU 8.2（ax3lab）
- 启动器：`$S/mom_impl/integration/tools/run_boot50_qemu.sh`（本次实例目录 `/tmp/ovpnrepro2`，SSH 24984 / dbgsh 24985）
- 证据：`evidence/qemu_repro/` 全套 CLI/dbgsh 转录；`evidence/qemu_console_ppp_lifecycle.txt` 串口摘录

### 1.3 REA 语料与直查

- 服务器 REA 6.10.1：`JAVA_HOME=$R/tools/jdk25`、`GHIDRA_INSTALL_DIR=$R/tools/ghidra_tmp/ghidra_12.2_PUBLIC`、`$R/rea/bin/rea`（`$R = /home/free/xg-040g-md/fwdfast_rea`）
- 用户态语料（REA decompile-all 产物）：

| 目标 | sha256 | 语料 |
|---|---|---|
| `/nova/bin/net` | `fc7ab1e5…` | `work/pseudocode_user/nova__bin__net/`（7,669 函数） |
| `/bndl/ppp/nova/bin/ppp` | `5f88a4c8…` | `work/pseudocode_user/bndl__ppp__nova__bin__ppp/`（2,914 函数） |
| `/lib/libumsg.so` | `e8182610…` | `work/pseudocode_user/lib__libumsg.so/`（3,070 函数） |
| `/nova/bin/parser` | `7d5843e0…` | 无现成语料；本次 REA 直查 |

- 本次直查（evidence 内均留输出）：net 字符串 `/nova/etc/net-remote` @ `0x186930` 与 xref `0x21c40`；net remote-provider vtable @ `0x1a01a4`；libumsg `nv::Handler` 基类 vtable @ `0x9ba3c`；parser 超时字符串 @ `0xc139a`；init `mirror_dev_nodes` @ `0x405690`。
- 无 objdump/readelf 作为分析依据；REA 为主，未运行裸 binutils。

---

## 2. 官方路径 REA 追踪

### 2.1 parser：`/interface/ovpn-client add` 是「同步动作」，超时预算在动作层

- REA search 在 `/nova/bin/parser` 定位到唯一字面量：
  - `0xc139a`：`"action timed out - try again, if error continues contact MikroTik support and send a supout file"`
  - 该字符串的 xref 仅报告 `0xc980c`，REA 未在该地址识别出函数（可能是静态消息表的数据指针项），因此不能把 `0xc980c` 当作动作超时函数入口；精确的调用点/计时器实现在第 8 节列为待证。
- 运行时（QEMU，干净启动，无任何既有 ovpn 对象）实测：命令在 **60.3 s / 60.4 s** 后返回，输出与板级**逐字相同**：

```
action timed out - try again, if error continues contact MikroTik support and send a supout file (13) (/interface/ovpn-client/add; line 1)
```

- RouterOS `/log` 同步记下（QEMU，`evidence/qemu_repro/11_ros_log.txt`）：

```
script,error executing script from sshd failed, please check it manually
script,error,debug (ssh-cmd:admin@10.0.2.2) action timed out - try again, if error continues
  contact MikroTik support and send a supout file (13) (/interface/ovpn-client/add; line 1)
```

与板级 `cbc_ros_log.txt` / `gcm_ros_log.txt` 的行文、代码 `(13)`、命令上下文完全一致。

### 2.2 net：没有 ovpn 专有代码；ovpn-client 走 `/nova/etc/net-remote` 的 remote provider 机制

- REA search `net` 的 `"ovpn"`（literal）**零命中**——`net` 不知道 ovpn 这个名字，只按「接口 type」做通用转发。
- `net` 启动时读取 `/nova/etc/net-remote`（字符串 @ `0x186930`，xref @ `0x21c40`，所在函数 `FUN_00021c3c`，语料 `functions/0x21c3c.c`），解析 XML 二进制 `.x3`，对每个条目打印并注册：

```
registering remote provider:  type:<uVar4> ustring:<...> lnameprefix:<...> defqueue:<uVar5> addable:<...> status:<...>
```

  注册对象 vtable @ `0x1a01a4`（REA read-bytes 128 B），经 `FUN_0003503c` 存入 `net+0x5dc` 的 provider 表。
- ppp bundle 的映射文件 `work/rootfs/bndl/ppp/nova/etc/net-remote/ppp.x3` 明确列出（文件内偏移/字面量）：

```
04da 45       04f8 27,51     0533 ovpn-in
0578 44       0596 27,52     05d1 ovpn-out
```

  即：**type 44（ovpn-out/client）→ 程序 27（ppp），消息号 52（0x34）**；type 45（ovpn-in/server）→ 27,51。ppp 在 loader 日志中的 peer 号正是 `27`（`static(ppp)…peer(27…)`）。
- 转发语义是异步请求/回调：libumsg `nv::RemoteObjectBackend::sendUnlockedRequest`（0x684a4，语料 `lib__libumsg.so/functions/0x684a4.c`）把请求 `postMessage(..., 6000 ms)` 后即返回；应答由 `ReplyHandler` 收口，超时路径 `0x449dc` 生成 `0xfe000d` 错误。**因此 ppp 不应答时，net 侧动作保持 pending，由 parser 的动作层在约 60 s 处判超时**。

### 2.3 ppp：模块组加载 → 首次会话惰性 open `/dev/ovpn` → 失败 `exit(1)`

1. **type 44 处理器注册**：ppp 初始化 `FUN_0005a234`（语料 `functions/0x5a234.c`）建立模块 DAG，其中 ovpn 组的条目顺序为：

```
FUN_000562c8(puVar7,"misc/ovpn.ko", …);
FUN_000562c8(puVar7,"kernel/crypto/echainiv.ko","echainiv");
FUN_000562c8(puVar7,"kernel/crypto/sha1_generic.ko","sha1_generic");
FUN_000562c8(puVar7,"kernel/crypto/blowfish_common.ko",…);
FUN_000562c8(puVar7,"kernel/crypto/blowfish_generic.ko",…);
FUN_000562c8(puVar7,"kernel/crypto/crypto_null.ko",…);
FUN_000562c8(puVar7,"kernel/crypto/sha512_generic.ko",…);
```

   ppp 主初始化 `FUN_0005e38c`（0x5e38c，语料 `functions/0x5e38c.c`）中 `FUN_0007d368(DAT_000a63c4,0x2c)` 把 ovpn-out（44）处理器注册到配置层；`0x2d`（ovpn-in）另有 server handler。
2. **模块组加载**：节点是引用计数对象；`FUN_0002ff28`（0x2ff28）首次 acquire 时调用 `vtable[0]`，即 `FUN_0007bd64`（0x7bd64）——按插入顺序对每个名字执行 `insmod(name, "")`。启用/设置路径 `FUN_0003b4e4`（0x3b4e4）在对象变为 enabled 时执行 `FUN_0002ff28(*(param_2 + 0x178))`。
3. **模块路径解析**：`insmod` 是 libumsg 的 `insmod(char const*, char const*)`（0x52c40，语料 `lib__libumsg.so/functions/0x52c40.c`）：`uname()` → `"/lib/modules/" + release + "/" + name` → `nv::findFile` → `open` → `finit_module`。ppp 的 root 是 `/ros`，因此 `misc/ovpn.ko` 实际解析为 **`/ros/lib/modules/6.18.60/misc/ovpn.ko`**（Boot #50 initrd 中存在，sha `e59b61cf…`）。
4. **首次会话惰性 open**：`FUN_0004ef6c`（ovpn 会话构造，0x4ef6c）开头：

```c
if (DAT_000a62e0 == '\0') {
  FUN_00043bc8();
  FUN_00043c60();       /* open /dev/ovpn */
  DAT_000a62e0 = '\x01';
}
```

   `FUN_00043bc8` 建 AF_PACKET raw socket（失败也 `exit(1)`）；`FUN_00043c60`：

```c
iVar3 = open("/dev/ovpn",2);
*(int *)(param_1 + 0x1c) = iVar3;
if (iVar3 < 0) {
  operator<<(cout,"failed to open /dev/ovpn"); endl();
  exit(1);              /* 不进 return */
}
```

   处理器 vtable `0x9b4a4` 中同一组方法（REA read-bytes）也包含 `0x48f4c`（43bc8+43c60）、`0x49890`（引用计数归零时 close `/dev/ovpn`），互为佐证。

**官方流期望**：ppp 先加载 ovpn 模块组（host devtmpfs 出现 `/dev/ovpn` 10:251），随后在同一进程的 `/dev/ovpn` 上 open/ADD。官方 RouterOS 的 `/dev` 就是 devtmpfs，所以这串操作天然成立。

### 2.4 官方 ppp 还打开哪些 `/dev`（审计线索）

对 ppp 语料做 `"/dev/…"` 字面量全扫，仅 5 个：

| 路径 | 打开位置 | 失败语义 | 我们的 `/ros/dev` |
|---|---|---|---|
| `/dev/ovpn` | `0x43c60` | **`exit(1)`（致命）** | **缺失（本 bug）** |
| `/dev/ppp` | `0x6c6e0` | 打印错误后返回 false（非致命） | 有（108:0） |
| `/dev/l2tp` | `0x38d6c` | `perror` 后返回（非致命） | 有（10:240） |
| `/dev/pptp` | `0x360d4` | `can't open tty` 后返回（非致命） | **缺失（功能缺口）** |
| `/dev/sstp` | `0x62c10` | 未检查返回值（非致命） | **缺失（功能缺口）** |

即：只有 ovpn 的缺失会杀死 ppp；pptp/sstp 是后续待补的功能缺口（第 8 节）。

---

## 3. 阻断机制（钉死）

### 3.1 事件序列（每一步都有 REA 或运行时证据）

1. `/interface/ovpn-client add` 在 parser 中作为一个**同步动作**执行；parser 等 `net` 回执，预算约 60 s（§2.1）。
2. `net` 按 type 44 查 remote provider 表（`/nova/etc/net-remote`，§2.2），把 add 以异步请求转发给 **ppp（程序 27, msg 0x34）**。
3. ppp 处理该对象：模块组加载路径执行 `insmod("misc/ovpn.ko")` → `finit_module` 成功 → **host devtmpfs 创建 `/dev/ovpn`（10:251）**；随后首次会话构造进入 `FUN_00043c60`。
4. ppp 的 root 是 `/ros`；内核在 chroot 视角解析 `open("/dev/ovpn")` → **`/ros/dev/ovpn`**。该目录是本项目 compat init 的**静态节点集合**，没有 ovpn 节点；`mirror_dev_nodes()` 只在启动时镜像当时已存在的 host `/dev` 节点，运行期新出现的 ovpn 节点不会同步 → **ENOENT**。
5. 官方 ppp 代码在 open 失败处 `exit(1)`（REA 0x43c60）。loader 收到 `SIGCHLD, status 0x100`（exit code 1），把 ppp 置 DEAD。
6. ppp 已死，net 的 remote 请求永远等不到应答；parser 的 60 s 动作计时到期，打印 `action timed out … (13)`。**客户端对象、netdev、UDP 会话都没有机会产生。**

### 3.2 QEMU 干净复现（无任何既有对象、无预置节点）

实例：内核 #147 + Boot #50 最终 initrd，QEMU virt 2G/2cpu。证据：`evidence/qemu_repro/`。

- 启动后 pre-state（`00_pre_dbg.txt`）：`/dev/ovpn` 不存在、`/ros/dev/ovpn` 不存在、ovpn 模块未加载、无 ovpn-client 对象。
- 通过访问 ppp 菜单让 loader 拉起 ppp（`03_ppp_up_dbg.txt`）：`pid=760`、`ROOT=/ros`、`/ros/dev/ovpn` 仍不存在。
- 执行官方 add（`04_add_fail_transcript.txt`）：

```
rc=0 timed_out=False dt=60.3
action timed out - try again, if error continues contact MikroTik support and send a supout file (13) (/interface/ovpn-client/add; line 1)
```

- 失败后立即状态（`05_after_fail_dbg.txt`）：

```
ls: /ros/dev/ovpn: No such file or directory
crw------- 1 root root 10, 251 Nov 18 12:13 /dev/ovpn        ← 模块已由 ppp 加载
ovpn 45056 0 - Live 0xffffffdad5351000 (O)                   ← Live，refcount 0（ppp 已退出）
```

- 串口同时刻（`evidence/qemu_console_ppp_lifecycle.txt`，console L692）：

```
read failed (EOF)
static(ppp)local(WAITSIG)peer(27,ffffffff,,BADID)  SIGCHLD, status 0x100
static(ppp)local(WAITSIG)peer(1b,ffffffff,,BADID)  entering DEAD
static(ppp)local(DEAD)peer(27,ffffffff,,BADID)  have to start again
```

`status 0x100` = 子进程 exit code 1，与 `FUN_00043c60` 的 `exit(1)` 精确对应。

### 3.3 因果对照（同一环境，只改一个变量）

- 第二次拉起 ppp（pid 874，`07_fix_pre_dbg.txt`）：`ROOT=/ros`；`/proc/874/root/dev/ovpn` 不存在；执行 `mknod /ros/dev/ovpn c 10 251` → `MKNOD_OK`。
- **同一条** add（`08_add_fix_transcript.txt`）：`dt=0.4`，无超时；`09_after_fix_dbg.txt`：ppp 存活、ovpn 模块 refcount 1（`ovpn 45056 1 - Live`）、host 与 chroot 节点都在。
- 客户端对象（`10_client_print.txt`）：

```
0  name="qtoc" ... connect-to=192.168.70.2 port=1194 mode=ip protocol=tcp user="qu"
   profile=default certificate=none verify-server-certificate=no auth=sha256 cipher=aes256-cbc ...
```

- RouterOS log（`11_ros_log.txt`）：失败时刻的 `script,error … action timed out … (13)`；修复后的 `system,info device added … (*6 = /interface ovpn-client add …)` 与 `ovpn,info qtoc: initializing... / connecting...`（QEMU slirp 下 192.168.70.2 不可达，连接失败属预期，动作层行为已正常）。

### 3.4 与 Boot #50 板级现象的逐项对齐

| 板级现象（Boot #50 §4.3/§7.5） | 本机制解释 | 一致性 |
|---|---|---|
| `action timed out … (/interface/ovpn-client/add; line 1)`，四种调用方式均复现 | parser 动作层超时；ppp 每次处理 add 都在同一处 exit(1)，与调用方式无关 | ✅ 逐字一致 |
| 无 client 对象、无 ovpn netdev、无 UDP 1194 流量 | ppp 在会话建立前退出，net 动作不提交 | ✅ |
| 证书含私钥、peer 服务端正常，仍失败 | 与证书/网络无关，失败在本地设备节点 | ✅ |
| `ovpn.ko` refcount 0 | 模块由 ppp 的模块组加载后为 Live、refcount 0（ppp 退出后无人持有）；板级观测口径与 QEMU 一致 | ✅ |
| `无 /nova/bin/ppp 进程` | 第一次 add 触发 ppp `exit(1)`；loader 只在按需拉起时重启 ppp，故检查时可能看不到进程 | ✅（板级未留 `ps` 原始记录，机理由 QEMU 直接证明） |
| disabled 对象可创建 | disabled 不触发 enable/会话构造，不经过 `0x43c60` | ✅ |
| 内核 UAPI selftest 全 PASS | selftest 在 **host 命名空间**直接 open `/dev/ovpn`，不经过 `/ros` chroot，当然 PASS | ✅ 不矛盾 |

---

## 4. 必需输入清单与 initrd 审计

### 4.1 审计结果

| 输入 | 官方期望/来源 | Boot #50 initrd 实际 | 判定 |
|---|---|---|---|
| `misc/ovpn.ko`（ppp insmod 名） | libumsg `insmod` 0x52c40：`/lib/modules/$(uname -r)/misc/ovpn.ko`，ppp root=/ros → `/ros/lib/modules/6.18.60/misc/ovpn.ko` | 存在（成员 1572，sha `e59b61cf…`）；另有根 `/lib/modules/6.18.60/misc/ovpn.ko` 副本（成员 1571） | **PASS** |
| 模块可装载性 | vermagic 6.18.60、GPL、无依赖 | G1 板上 `INS_RC=0`；QEMU 本次 add 中模块 Live | **PASS** |
| ppp 程序与 bundle | `/ros/bndl/ppp/nova/bin/ppp`，loader 可执行并在 root=/ros 下运行 | 存在；板上 ppp pid 1247（开机）；QEMU 按需 pid 760/874 | **PASS** |
| ppp 配置命名空间 | loader 从 store 读取 `ppp/profile` 等 | 板级/QEMU 串口均见 `loaded 2 entries from [ppp/profile]` | **PASS** |
| remote 映射 | `/ros/nova/etc/net-remote/ppp.x3`：type 44/45 → 27,52/27,51 | 存在（1974 B） | **PASS** |
| **`/dev/ovpn`（chroot 内）** | 官方 devtmpfs 在模块注册时创建 10:251；ppp 在 `/ros` 内 open | **不存在**：initrd 只有空目录 `ros/dev`（成员 728）；compat init 静态节点表无 ovpn；`mirror_dev_nodes()` 不覆盖运行期节点 | **FAIL（根因）** |
| host `/dev/ovpn` | misc_register 产生 | 模块加载后出现 10:251（QEMU 实测） | PASS（但不进 chroot） |
| ovpn 模块组的 crypto `.ko` | ppp 组列表要求 echainiv / sha1_generic / blowfish_common / blowfish_generic / crypto_null / sha512_generic | 6.18.60 树**均无这些 .ko**（只有 kernel/lib/crypto 的 chacha20poly1305/curve25519） | **次要缺口**：内核 `.config` 中除 `CONFIG_CRYPTO_SHA1=m` 外均为 `=y`，算法本身可用；SHA1 认证需要 `sha1_generic.ko`，而 RouterOS ovpn-client 默认 `auth=sha1`（disabled 对象打印可见）。见 §8 待证/后续 |
| `/dev/ppp`、`/dev/l2tp` | ppp 打开 | compat init 静态创建 108:0、10:240（QEMU 实测） | PASS |
| `/dev/pptp`、`/dev/sstp` | ppp 打开（非致命） | 无 | 功能缺口（非本波阻断） |

### 4.2 `/ros/dev` 的构建语义（源码级）

本项目 compat init 源码（本地工作副本，`XG-040G-MD/ros-compat/tools/compat_init.c`；Boot #50 initrd 内 init 二进制 sha `7ea51b7a…`，带同名符号）：
- `make_node(path, mode, maj, min)`（L625）：`mknod`，EEXIST 忽略。
- `make_misc_node(path, name, mode)`（L641）：读 `/proc/misc` 按名字取动态 minor 后 `make_node`——只适用于「模块已加载」的时机。
- `mirror_dev_nodes()`（L672）：固定名单 `util, flash, jiffies, rb, ticker, watchdog, fast_path_rps, fast_path_sniffer, addrlist, vrrp, log0, log244, btest, vport*`，**只镜像此刻 host `/dev` 已存在的字符设备**，且 `/ros/dev/<name>` 不存在才创建。
- 静态节点：ppp L2990（108:0）、l2tp L2994（10:240）；mirror 调用 L3018；随后 mkdir `/ros/dev` 与 tty/ptmx 等（L3019+）。
- **结论**：`/ros/dev` 是「启动时快照 + 静态补充」，不是 devtmpfs；任何运行期才出现的设备节点（本案例的 ovpn）都不会自动出现。这是兼容层的结构性偏差，不是竞态。

---

## 5. QEMU 复现记录（S-5 预验证）

- 环境与启动器：见 §1.2；实例 `/tmp/ovpnrepro2`，脚本 `evidence/repro_harness.py`。
- 复现步骤（全部服务器侧、RAM-only）：
  1. 通过 `/ppp profile print` 让 loader 按需拉起 ppp（板级对应「ppp 已在开机时由配置拉起」，见 §3.4）；
  2. 确认 `/ros/dev/ovpn` 不存在；
  3. 执行官方 add（`name/connect-to/port/mode/user/password/auth=sha256/cipher=aes256-cbc/verify-server-certificate=no`）；
  4. 观察 CLI 时延、RouterOS log、ppp 进程、模块、`/dev/ovpn`（host/chroot 两视角）；
  5. `mknod /ros/dev/ovpn c 10 251` 后重复同一条 add。
- 结果：步骤 3 **60.3 s 超时**、ppp exit(1)、模块 Live/refcount 0、chroot 节点仍缺；步骤 5 **0.4 s 成功**、客户端对象建立、ppp 存活、模块 refcount 1。
- 结论：该超时**不是板卡硬件/EN7581 特有**；在完全相同的内核+initrd 用户态栈上可稳定复现，且由单一变量（chroot 设备节点）决定。
- QEMU 与板级的已知环境差异（如实记录）：
  - QEMU 的持久配置里没有板级开机时拉起 ppp 的配置项，故本次用 ppp 菜单触发按需启动；板级串口证明 ppp 在 Boot #50 第一波（pid 1247）已启动。
  - QEMU 无真实 PON/交换硬件，但这些与本失败链无关（失败发生在 ppp 打开字符设备之前/之处）。
  - QEMU 无 peer OpenVPN 可达路径，故修复后只验证「动作完成/对象建立/模块与 ppp 状态」，隧道数据流仍以板级门为准。

---

## 6. 修复设计（分阶段；实现放下一构建波，与 FIT 基础设施修复同批）

### 6.1 F1（推荐，最小且与既有模式同型）：compat init 静态创建 `/ros/dev/ovpn`

在 `compat_init.c` 的 chroot 设备节点区（ppp/l2tp 之后，L2994 后）加入一行：

```c
/* S11: vendor ovpn.ko is a misc device with fixed minor 251, loaded lazily by
 * the ppp daemon.  Its devtmpfs node in host /dev never reaches the chroot's
 * plain /ros/dev; ppp open()s /dev/ovpn right after insmod and exits(1) on
 * ENOENT (vendor ppp 0x43c60). */
make_node("/ros/dev/ovpn", S_IFCHR | 0600, 10, 251);
```

- 依据：ovpn.ko 的 `struct miscdevice` 固定 `minor=251`（REA 语料 `bndl__ppp__lib__modules__5.6.3__misc__ovpn`：`.data 0x104ab0`，`init_module 0x105950` 仅 `misc_register`；恢复报告 §2.2）；板级 G1 `/dev/ovpn` 10:251；QEMU 同。
- 为什么静态节点安全：节点先于驱动存在时，`open` 返回 `ENXIO` 而非 `ENOENT`；官方 ppp 的路径是先加载模块组（`0x3b4e4 → 0x2ff28 → 0x7bd64` 的 `insmod`）再 `open`（`0x4ef6c → 0x43c60`），QEMU 实测模块先 Live、随后才 open。其他组件不打开 `/dev/ovpn`。
- 幂等：`make_node` 对 EEXIST 静默；若未来改成动态同步也不会冲突。
- 放置位置备选：若担心 `/ros/dev` 目录尚未建立，可放在 L3018 `mirror_dev_nodes()` 之后（该函数开头已 `mkdir("/ros/dev")`）；与 ppp/l2tp 同放更符合现有代码组织，且 initrd 已含 `ros/dev` 目录。
- 不改官方二进制、不改内核、不改 ovpn.ko。

### 6.2 F2（可选，纵深防御）：让 chroot `/dev` 对运行期节点可见

- 方案：在 compat init 中把 devtmpfs 挂到 `/ros/dev`（或等价的动态同步），再在挂载点内补建 RouterOS 需要的静态节点（`ppp` 108:0、tty 系列、`serial0/1` 符号链接等）与 curated 名字。
- 优点：一劳永逸覆盖 `ovpn`、`pptp`、`sstp` 以及未来任何惰性加载的字符设备。
- 风险：`/ros/dev` 现有布局被 RouterOS 各 daemon 依赖（`log*` 字符设备、`mtdblock2`、`xcon0`/`serial*` 符号链接、devpts 子挂载、以及 `log55` 这类普通文件）；整体切换需完整回归（ppp/l2tp/pppoe、console/telnet/ssh/WinBox、日志、sermgr），不宜与本修复同批上线。建议作为后续独立波次评估。

### 6.3 F3（次要缺口，建议同批评估）

1. **crypto 模块补齐**：把 6.18.60 的 `sha1_generic.ko`（`CONFIG_CRYPTO_SHA1=m`）放入 `/ros/lib/modules/6.18.60/kernel/crypto/`，或把 `CONFIG_CRYPTO_SHA1` 改为 `=y`；其余组内模块在内核中已 `=y`，ppp 的 insmod 失败可忽略。目标：默认 `auth=sha1` 的 ovpn-client（以及使用 blowfish/sha1 的 PPP 场景）可达。需要用 QEMU/板级 `auth=sha1` 用例验证。
2. **`/dev/pptp`、`/dev/sstp`**：ppp 会打开但失败非致命；若官方 userspace 的 PPTP/SSTP 接口在验收范围内，需按驱动实际 major/minor 在 `/ros/dev` 补节点（另立小项，先 REA 对应驱动/模块的注册方式）。
3. **initrd 空间**：Boot #50 的 147.3 MiB 满盘缺陷与本 bug 无关，但下一波重建 initrd 时应同批解决（删除从不加载的 5.6.3 参考树或扩容），避免每次上板都要 rdinit 修复。

### 6.4 验证门（下一波）

- **构建/身份**：新 init → 新 initrd → 新 FIT；G0 成员证明新增 `ros/dev/ovpn` 节点项（若走 initrd 路线）或记录 init 二进制新 sha；`initrd_member_proof` 全量通过。
- **QEMU（先于板）**：dbgsh `ls -l /ros/dev/ovpn` = `c 10 251`；官方 add < 2 s 返回；ppp 存活；ovpn.ko refcount 1；`/log` 有 `device added` 与 `ovpn,info … initializing/connecting`；负对照（运行期 `rm /ros/dev/ovpn` 后 add 超时）已在本报告完成。
- **板级**：`TC-INTERFACE-OVPN-CLIENT`（CBC/GCM 两轮，peer OpenVPN 2.4.7）恢复执行；`disabled` 对象/print/monitor 回归；ppp/l2tp/pppoe 既有门回归；`/export` 0/0、`write-sect 0/0`、0 crash。
- **回滚**：删除该一行、重建 init/initrd/FIT；无官方二进制改动，无需 S-1 豁免。

---

## 7. 为什么这不是「模块没放对」或「加载器状态」

- 模块文件在 `/ros` 与根 `/lib` 双路径均存在且哈希一致；ppp 的 libumsg `insmod` 解析路径与之一致（§2.3/§4.1）。
- QEMU 实测：add 期间 **ovpn.ko 确实被 ppp 加载成功**（Live、host `/dev/ovpn` 出现）——模块加载器、moduler、loader 包状态都没有问题。
- 唯一缺的是 chroot 设备节点；补上后同一条命令 0.4 s 完成，证明链路其余部分（net remote 转发、ppp 配置处理、ovpn.ko UAPI、netdev/会话建立）全部可用。
- 因此修复不动 loader/模块路径，也不预载模块。

---

## 8. 待证（Explicit Unknowns）

| # | 待证项 | 现状 | 下一步 |
|---:|---|---|---|
| 1 | parser 动作超时的精确函数/计时器常量 | 字面量 @ `0xc139a`；xref 仅报告 `0xc980c`，REA 未在该地址识别出函数；实测预算 60.3–60.4 s | 对 `0xc980c` 再做 xrefs 定位使用点；或用 REA_GHIDRA_SEED_FILE 播种后反编译（本次播种未命中，可能因该地址不在可分析代码区）。不影响机制判定 |
| 2 | net→ppp 应答缺失的精确回调收口 | remote provider 注册（0x21c3c / vtable 0x1a01a4）与 libumsg 异步请求/应答层（0x684a4/0x449dc）已 REA；运行时不回执已由 60 s pending 证明 | 如需逐指令，继续 REA net remote-provider 方法（0x3582c/0x3389c 回调链） |
| 3 | 板级失败瞬间的实际 `/ros/dev` 与 ppp 状态 | 本波无板卡访问；由相同 init 二进制/initrd 的 QEMU 直接观测 + 板级串口 mirror 清单推断 | 下一波板级 dbgsh 复核 `ls -l /ros/dev` 与 ppp 状态（修复前/后） |
| 4 | 板级「无 ppp 进程」的原始测量 | 报告结论与 QEMU 的 exit(1) 一致，但板级未留 `ps` 原始记录 | 下一波在失败后立刻 `ps`/`/proc` 取证 |
| 5 | crypto 组缺失模块的影响矩阵 | 6.18.60 initrd 无 echainiv/sha1_generic/blowfish*/crypto_null/sha512_generic；内核多数 `=y`，仅 SHA1=`m`；默认 auth=sha1 可能受影响 | QEMU/板级 `auth=sha1`、`cipher=blowfish128` 用例；补 `sha1_generic.ko` 或改 `CONFIG_CRYPTO_SHA1=y` |
| 6 | `/dev/pptp`、`/dev/sstp` 的官方节点语义 | ppp 打开但失败非致命；我们的 `/ros/dev` 无这两个节点 | REA 对应驱动注册（major/minor/名字）后决定是否补 |
| 7 | 官方硬件对照 | 官方 RouterOS 的 `/dev` 为 devtmpfs；我们的 chroot mirror 是兼容层偏差 | 如有官方同平台镜像，核对 `/proc/mounts` 与 `/dev` 布局；本修复对 ovpn 语义等价 |
| 8 | compat init 源码版本与二进制对齐 | 本地工作副本含 `mirror_dev_nodes` 等符号，Boot #50 init 二进制 sha `7ea51b7a…`；下一波重建需用同一修订 | 重建时记录源码 sha 与 init 二进制 sha，纳入 G0 |

---

## 9. 交付清单与自校验

交付根：`$S/mom_impl/ovpn_add_rea/`

```
wp12s11r11_ovpn_add_rea.md            本报告
SHA256SUMS                            本目录自校验
evidence/init_source_fix_point.txt    compat_init.c 关键函数与插入点（L625/641/672/2990/2994/3018）
evidence/initrd_audit.txt             Boot #50 initrd 成员审计（模块/dev/crypto）
evidence/kernel_crypto_config.txt     #147 构建树 crypto .config
evidence/board_serial_mirror.txt      板级串口：compat init 的 /dev 镜像清单
evidence/qemu_console_ppp_lifecycle.txt  QEMU 串口：ppp SIGCHLD status 0x100 等
evidence/qemu_launcher_identity.txt   QEMU 启动器与实例身份
evidence/qemu_repro/                  干净复现全套转录（00..12）
evidence/rea_net_netremote.txt        net-remote 注册 REA（0x21c3c、0x186930、ppp.x3、vtable 0x1a01a4）
evidence/rea_ppp_ovpn_path.txt        ppp 模块组/加载/惰性 open/exit(1) REA（0x5a234/0x7bd64/0x2ff28/0x3b4e4/0x4ef6c/0x43bc8/0x43c60…）
evidence/rea_umsg_remote.txt          libumsg insmod 0x52c40、remote 请求 0x684a4、ReplyHandler timeout 0x449dc、Handler vtable 槽位
evidence/repro_harness.py             复现脚本（端口 24984/24985）
```

### 验收声明

- 本波**未接触板卡、未使用 flock、未 git push**；所有运行时实验均在服务器 QEMU 上完成（RAM-only），不改变任何官方二进制或板级状态。
- 所有二进制行为结论均基于 REA（Ghidra 12.2）语料或本次 REA 直查，并给出函数地址与语料路径；未以 objdump/readelf 作为分析依据。
- 机制已由「REA 链路 + 板级现象对齐 + QEMU 完整复现 + 单变量因果对照」四重证据钉死；未证实项已列入第 8 节「待证」，未以猜测填充。
- 本报告与 `SHA256SUMS` 一并交付，服务器侧 `sha256sum -c` 自校验通过。

---

## 附录 A：REA 引用索引

| 地址 | 作用 | 语料路径（相对 `work/pseudocode_user/`） |
|---|---|---|
| net 0x21c3c | 读取 `/nova/etc/net-remote`，注册 remote provider（字符串 @0x186930，xref @0x21c40） | `nova__bin__net/functions/0x21c3c.c` |
| net 0x1a01a4 | remote provider 对象 vtable（REA read-bytes） | 数据 |
| net 0x3582c / 0x3389c | remote provider 请求与完成回调链（部分） | `nova__bin__net/functions/0x3582c.c` 等 |
| ppp 0x5a234 | 模块 DAG：`misc/ovpn.ko` + crypto 组；type 44 处理器注册 | `bndl__ppp__nova__bin__ppp/functions/0x5a234.c` |
| ppp 0x7bd64 | 模块节点 load：逐项 `insmod(name,"")` | 同左 `0x7bd64.c` |
| ppp 0x2ff28 | 引用计数 acquire → `vtable[0]` | 同左 `0x2ff28.c` |
| ppp 0x3b4e4 | enable/set 路径 `FUN_0002ff28(node+0x178)` | 同左 `0x3b4e4.c` |
| ppp 0x4ef6c | 首次 OVPN 会话构造：惰性 `43bc8+43c60` | 同左 `0x4ef6c.c` |
| ppp 0x43bc8 | AF_PACKET raw socket，失败 `exit(1)` | 同左 `0x43bc8.c` |
| ppp 0x43c60 | `open("/dev/ovpn")`，失败打印并 `exit(1)` | 同左 `0x43c60.c` |
| ppp 0x48f4c / 0x49890 | handler vtable 槽 54/55：open/close `/dev/ovpn` | 同左 `0x48f4c.c`、`0x49890.c` |
| ppp 0x4f32c / 0x4f474 / 0x4f4f8 | ovpn-out 配置对象构造/序列化 | 同左 |
| ppp 0x38d6c / 0x62c10 / 0x360d4 / 0x6c6e0 | l2tp/sstp/pptp/ppp 设备 open（非致命） | 同左 |
| libumsg 0x52c40 | `insmod(name,args)`：`/lib/modules/<uname>/<name>` + `finit_module` | `lib__libumsg.so/functions/0x52c40.c` |
| libumsg 0x684a4 | `RemoteObjectBackend::sendUnlockedRequest`（postMessage 6000） | 同左 `0x684a4.c` |
| libumsg 0x449dc | `Handler::ReplyHandler::timeout`（0xfe000d） | 同左 `0x449dc.c` |
| libumsg 0x9ba3c | `Handler` 基类 vtable；槽 18 = `cmdAddObj` 0x448ac（REA read-bytes） | 数据 |
| parser 0xc139a | `action timed out … supout file` 字面量（REA search） | 直查 |
| init 0x405690 | `mirror_dev_nodes()`：固定名单、仅镜像启动时存在的 host 节点（REA function） | 直查 |

## 附录 B：关键运行时证据位置

- 干净复现 transcript：`evidence/qemu_repro/04_add_fail_transcript.txt`（60.3 s 超时）
- 失败后状态：`evidence/qemu_repro/05_after_fail_dbg.txt`（chroot 无节点、host 有节点、模块 Live/0）
- 修复预置：`evidence/qemu_repro/07_fix_pre_dbg.txt`（ppp root=/ros、mknod 10:251）
- 修复后 transcript：`evidence/qemu_repro/08_add_fix_transcript.txt`（0.4 s 成功）
- 客户端对象：`evidence/qemu_repro/10_client_print.txt`
- RouterOS log：`evidence/qemu_repro/11_ros_log.txt`
- 串口 ppp 生命周期：`evidence/qemu_console_ppp_lifecycle.txt`（`SIGCHLD, status 0x100`）
