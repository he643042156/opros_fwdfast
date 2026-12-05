# wp12s11r9 ovpn 厂商模块源码恢复（S-7 步骤 1–2）

- 日期：2026-12-06
- 范围：XG-040G-MD（Airoha EN7581）官方 RouterOS 7.26beta7 的 `ovpn.ko`（`bndl/ppp/lib/modules/5.6.3/misc/ovpn.ko`）服务器端 REA 全量分析与 C 源码恢复；**未构建、未上板、未 git**。
- 交付根：`$S/mom_impl/ovpn/`，`$S = /home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod/realdevice_merge/staging/wp12`。
- 恢复源码树：`$R/ovpn/`，`$R = /home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod`（Windows 镜像 `E:\project\ipq_router\XG-040G-MD\fwdfast\fwdfast_kmod\ovpn\`）。
- 本报告是验收记录：每个结论给出 REA 函数地址 + 语料路径 / 官方二进制数据 / 6.18 源码行；未能证实的一律列入第 11 节“待证”。

---

## 0. 结论摘要

| 项 | 结论 | 关键证据 |
|---|---|---|
| 模块身份 | 厂商私有 misc 字符设备模块；46,800 B；sha256 `e5d94acc00eec860a66e099e9286069362a35178750976b7778ba70ab8ffa2d2`；5.6.3 vermagic；无依赖/无别名/**无导出** | `evidence/inspect_ovpn.json`；`work/pseudocode/.../decompile-index.json` |
| `/dev/ovpn` 契约 | miscdevice `{minor=251, name="ovpn", fops}`；open 要求 `CAP_SYS_ADMIN`；read/poll；5 条 ioctl | `.data 0x104ab0`（miscdevice）、`0x104b00`（fops）、`ovpn_fopen 0x100480`、`ovpn_fioctl 0x1008ac` |
| ADD 结构 | 0x144 B，已逐字段恢复（fd/flags/auth/cipher/MAC/key_id/key_dir/name/2×128B 密钥/iv_proto + 网关/ifindex 输出） | `ovpn_fioctl 0x1008ac`、`ovpn_socket_create 0x10371c`、ppp `0x4c310` 栈布局 |
| 密钥/算法 | 两方向（RX/TX）× 两代密钥包装；cipher/auth 为 one-hot 位掩码；CBC=authenc(hmac,cbc)，GCM=gcm(aes)，CBC 前端 HMAC、GCM pid+tag 前端 | `FUN_00101a60 0x101a60`、`FUN_00101fb8 0x101fb8`、`FUN_00101180 0x101180` |
| 数据面 | 自包含 UDP/TCP 隧道 + AEAD + per-session `ovpn-out` netdev；不依赖 packet_hook/fastpath | `ovpn_socket_read 0x102e80`、`xmit_prep_cbc 0x102770`、`xmit_prep_gcm 0x102998`、`FUN_001016ec 0x1016ec` |
| 线格式 | CBC：`[opcode(+peerid)][HMAC][IV][pid][ciphertext]`；GCM：`[opcode(+peerid)][pid][tag][ciphertext]`；与 OpenVPN 2.4 `crypto.c` 对照一致（V1+GCM AAD 例外，见待证 1） | 同上 + 服务器 `/tmp/crypto24.c`（release/2.4，55,167 B，HTTP 200） |
| 恢复源码 | 9 个文件（7 C/H + Kbuild + Makefile）+ `tools/ovpn_selftest.c`；对 6.18.60-realdev 头文件做只读 `-fsyntax-only` 检查全绿 | 第 6 节 manifest（含 sha256） |
| 构建/上板 | 按硬规则**未执行**；构建计划、QEMU 真实数据流预验证设计、板级三门步骤见第 8–10 节 | — |

---

## 1. 方法与证据源

### 1.1 REA 环境与语料

- 服务器 REA CLI：`/home/free/xg-040g-md/fwdfast_rea/rea/bin/rea`（6.10.1），`JAVA_HOME=tools/jdk25`、`GHIDRA_INSTALL_DIR=tools/ghidra_tmp/ghidra_12.2_PUBLIC`，provider Ghidra 12.2。
- 模块语料：`work/pseudocode/bndl__ppp__lib__modules__5.6.3__misc__ovpn/`
  - `decompile-index.json`：`target_sha256=e5d94a…`，**307 条**（218 个有函数体 + 89 个外部符号）；218 个 `.c` 已写出；函数体合计 **17,023 B**；其中 132 个具名函数。
  - 语料文件路径形如 `functions/0x1008ac.c`。
- ppp 用户态语料：`work/pseudocode_user/bndl__ppp__nova__bin__ppp/`（2914 个函数；本报告引用 `0x43c60/0x4c310/0x49dac/0x484ec/0x48544/0x485c4/0x6dc38/0x43ce8/0x43d58/0x455c0`）。
- REA 补查：对关键歧义点用 `rea instructions` 读取原始指令（`0x1008ac`、`0x101a60`、`0x101fb8`、`0x10371c`、`0x103558`、`0x103c58`、`0x104570`、`0x102770`、`0x102998`、`0x102e80`、`0x100dc0`、`0x104960`），并用 `rea read-bytes` 读取 `.data/.rodata`（miscdevice/fops/netdev_ops/魔数常量/名字格式）；`rea search-bytes` 在 ppp 中定位两个控制魔数。
- 协议参考：OpenVPN 2.4 分支 `src/openvpn/crypto.c`（服务器 `/tmp/crypto24.c`，2026-12-06 通过服务器网络获取，HTTP 200，55,167 B），仅用于核对线格式；一切厂商行为仍以 REA 为准。
- 6.18 源码：`ros-kernel/linux-6.18.60-realdev`（内核 #142 基线）；本报告引用其头文件/源文件行号用于 API 漂移判定。

### 1.2 方法偏离（按 R-10）

1. **只读语法检查**：为在“禁止 kernel-tree 构建”约束下提高交付质量，把恢复源码复制到 `/tmp/ovpn_src`，用 `gcc -fsyntax-only` 对 6.18 头文件做解析检查（不写内核树、不产生目标文件、不运行 make）。结果为全绿；这不是构建，也不产生 `.ko`。
2. **未运行 objdump/readelf 作为分析依据**：仅用 REA 的 `address-to-file-offset` 结果做一次文件字节交叉核对（0x105900 → 文件偏移 22112，确认名字字面量为空串）。
3. **OpenVPN 2.4 源码**仅作线格式对照，不作为厂商行为依据；厂商 V1+GCM 的偏差如实保留并列待证。

---

## 2. 官方二进制身份与 UAPI 总览

### 2.1 模块身份

| 项 | 值 | 证据 |
|---|---|---|
| 路径 | `work/rootfs/bndl/ppp/lib/modules/5.6.3/misc/ovpn.ko` | 研究 §2.1 |
| 大小 / sha256 | 46,800 B / `e5d94acc00eec860a66e099e9286069362a35178750976b7778ba70ab8ffa2d2` | `inspect_ovpn.json` |
| vermagic | `5.6.3 SMP mod_unload aarch64` | modinfo（REA inspect） |
| depends / 别名 / license / description | 空 / 无 / 无 / 无 | 同上 |
| 导出符号 | **无**（无 `__ksymtab` 段） | `inspect_ovpn.json` `ksymtab.sections=[]` |
| 外部符号 | 89 个（crypto/net/skb/kthread/misc 等） | `decompile-index.json` |

### 2.2 `/dev/ovpn`（misc 字符设备）

REA `init_module 0x105950` 只做 `misc_register(&ovpn_miscdev)`；`cleanup_module 0x105990` 只做 `misc_deregister`。
`.data 0x104ab0` 解出 `struct miscdevice`：

| 字段 | 值 | 说明 |
|---|---|---|
| minor | **0xfb = 251** | 固定次设备号；devtmpfs 生成 `/dev/ovpn`（10:251） |
| name | `0x104ecc` → `"ovpn"` | — |
| fops | `0x104b00` | 见下表 |

`.data 0x104b00` `struct file_operations`（5.6.3 布局）：

| 偏移 | 成员 | 值 |
|---|---|---|
| 0x00 | owner | `0x1059c0`（__this_module） |
| 0x10 | read | `ovpn_read 0x1005d0` |
| 0x48 | poll | `ovpn_poll 0x1003d8` |
| 0x50 | unlocked_ioctl | `ovpn_fioctl 0x1008ac` |
| 0x58 | compat_ioctl | `ovpn_fioctl 0x1008ac` |
| 0x70 | open | `ovpn_fopen 0x100480` |
| 0x80 | release | `ovpn_frelease 0x100444` |

`ovpn_fopen`：`capable(0x15)` = **CAP_SYS_ADMIN**；失败 `-EPERM`。每次 open 分配 0xa8 B task、`ovpn_task_init`、`kthread_create_on_node(ovpn_thread, task, NUMA_NO_NODE, "ovpn")`、`wake_up_process`；失败清 private_data 并释放。
`ovpn_frelease`：`ovpn_task_cleanup`（逐个 destroy socket）→ `kthread_stop` → `kfree(task)`。

### 2.3 ioctl 命令

| 命令 | 值 | 参数字节 | 语义 | 证据 |
|---|---:|---:|---|---|
| `OVPN_IOC_ADD` | `0x41447301` | 0x144 | 新建/重建会话密钥；结构拷入后拷回（网关/名字/ifindex） | `0x1008ac`、ppp `0x4c310` |
| `OVPN_IOC_DEL` | `0x40047302` | 4 | 按 u32 session id **传值**删除 | `0x1008ac`、ppp `0x49dac` |
| `OVPN_IOC_CHANGEMSS` | `0x40087303` | 8 | `{u32 id,u32 mss}`，设置 TCP MSS 钳制值 | `0x1008ac`、ppp `0x484ec` |
| `OVPN_IOC_CHANGEIVPROTO` | `0x400c7304` | 12 | `{u32 id,u32 iv_proto,u32 peer_id}`，重算 data header 长度 | `0x1008ac`、`0x102c7c`、ppp `0x48544` |
| `OVPN_IOC_GIDLE` | `0x400c7305` | 12 | `{u32 id,u32 idle_tx,u32 idle_rx}`，单位 10 ms（jiffies/100） | `0x1008ac`、ppp `0x485c4` |

ioctl 返回码（REA 伪代码逐分支）：`-EFAULT(-0x0e)` 拷贝失败/ADD 加钥失败；`-EINVAL(-0x16)` 新建失败或 MSS/IVPROTO/GIDLE 找不到 socket；`-ENOTTY(-0x19)` 未知命令/无 task；`-ENOENT(-2)` DEL 找不到 id。

---

## 3. `OVPN_IOC_ADD` 结构逐字段（0x144 B）

证据：`ovpn_fioctl 0x1008ac`（`FUN_0010081c` 拷贝 0x144 字节）、`ovpn_socket_create 0x10371c`、`FUN_00101fb8 0x101fb8`、ppp `0x4c310` 的栈变量布局（`local_16c` 起）。

| 偏移 | 类型 | 方向 | 字段 | 语义与证据 |
|---:|---|---|---|---|
| 0x00 | u32 | in | `fd` | 已 connect 的 UDP/TCP socket fd；`fget`/`sockfd_lookup` 并检查 `S_IFSOCK`；同时作为 session id（ppp 用 UDP fd） |
| 0x04 | u32 | in/out | `flags` | in: bit0=1 表示 tap（`ether_setup`），0=tun（`ARPHRD_NONE`）；out: bit1=双向 crypto 均为 async/硬件实现（GCM 恒置），ppp 读回存 `param_1[0x33]` |
| 0x08 | u32 | in | `auth` | 认证选择子（见 3.1）；GCM 时 ppp 固定填 4（none） |
| 0x0c | u32 | in | `cipher` | 加密选择子（见 3.1） |
| 0x10 | u8[6] | in | `mac` | netdev `dev_addr` |
| 0x16 | u8 | in | `key_id` | 0..7，写入 `ci->rx.key_id`；TX 头与 RX 查找均用它 |
| 0x17 | u8 | in | `key_dir` | 0/1：选择哪 128 B 密钥半区作为 RX/TX（见 3.2） |
| 0x18 | u32 | out | `gateway` | IPv4 路由网关（仅当 `rt_gw4 != sk_daddr` 时输出） |
| 0x1c | u32 | out | `ifindex` | IPv4 路由出口 ifindex（网关等于目的地址时输出） |
| 0x20 | char[16] | in/out | `name` | 输入请求名（ppp `"ppp-o%x"`），输出 register 后的实际 `dev->name` |
| 0x30 | u8[128] | in | `key[0]` | 第一份 256 B OpenVPN key expansion 的前半 |
| 0xb0 | u8[128] | in | `key[1]` | 后半 |
| 0x130 | u8[16] | out | `gateway6` | IPv6 路由网关（不同时输出） |
| 0x140 | u32 | in | `iv_proto` | IV_PROTO 值；ppp CHANGEIVPROTO 固定 2（P_DATA_V2） |

每 128 B 密钥半区的内部布局（`FUN_00101a60 0x101a60`/`FUN_00101fb8 0x101fb8`）：

```
+0x00..0x3f  cipher key（AES 16/24/32 或 blowfish 16）
+0x40..0x4f  authenc 认证 key（digest 长度）或 GCM 8 字节 salt
```

### 3.1 cipher / auth 选择子

由 `FUN_00101a60` 的算法名选择、`FUN_00101180` 的摘要长度链、以及密钥长度位测试（`0x101a60` 指令 `tst w20,#3 / tbz #2 / tbnz #3 / tbnz #4 / tbnz #5 / ubfx #6`）确定：

| cipher 值 | 算法 | key 长度 |
|---:|---|---:|
| 0x01 | `cbc(blowfish)` | 16 |
| 0x02 | `cbc(aes)` | 16 |
| 0x04 | `cbc(aes)` | 24 |
| 0x08 | `cbc(aes)` | 32 |
| 0x10 | `gcm(aes)` | 16 |
| 0x20 | `gcm(aes)` | 24 |
| 0x40 | `gcm(aes)` | 32 |
| 0x80 | `ecb(cipher_null)` | 0 |

`cipher & 0x70 != 0` ⇒ GCM 分支；否则用 authenc。

| auth 值 | HMAC/摘要 | tag 长度 |
|---:|---|---:|
| 0x01 | `hmac(sha1)`（默认分支） | 20 |
| 0x02 | `hmac(md5)` | 16 |
| 0x04 | `digest_null` | 0 |
| 0x08 | `hmac(sha256)` | 32 |
| 0x10 | `hmac(sha512)` | 64 |
| 0x20 | `hmac(sha384)` | 48 |

（厂商使用优先级 if 链而非 switch；源码按同一顺序复现，见 `ovpn_auth_alg/ovpn_auth_len`。）

### 3.2 `key_dir` 与两方向密钥

`FUN_00101fb8(param_1=add, param_2=key_dir)`：

- `key_dir==0`：RX 用半区 2（+0xb0/+0xf0），TX 用半区 1（+0x30/+0x70）。
- `key_dir!=0`：RX 用半区 1，TX 用半区 2。

`ci` 内布局已逐字节恢复：

```
+0x00 struct ovpn_crypto_dir rx;  （key_id/transform/tfm/blocksize/ivsize/authsize/flags/cipher/salt）
+0x30 struct ovpn_crypto_dir tx;
+0x68 void __percpu *ivs;         （每 CPU 一块随机 CBC IV 缓冲）
```

---

## 4. 会话生命周期与内部状态机

### 4.1 task（每次 open 一个）

`ovpn_task_init 0x100fdc` 初始化：`+0x10` sockets 链表、`+0x20` dead 链表、`+0x30` readable、`+0x40` writable、`+0x50` skb 队列（count `+0x60`）、`+0x68` readable waitqueue、`+0x80` mutex、`+0xa0` 自旋锁。
标志：`BIT(0)=WORK`（有活）、`BIT(1)=SLEEP`（kthread 已睡）。
`ovpn_thread 0x100780` 循环：`kthread_should_stop` → 清 WORK → `ovpn_task_process` → 若无 WORK 则置 SLEEP、`TASK_INTERRUPTIBLE`、屏障后复查 WORK、`schedule`。`FUN_00102110 0x102110`：置 WORK；若 SLEEP 则清 SLEEP 并 `wake_up_process(task->thread)`。

### 4.2 socket 标志与 list

- `BIT(0)=ACTIVE`：create 末尾置位；destroy 用 `test_and_clear` 抢占。
- `BIT(1)=DYING`：kthread 处理 dead 链表后置位，destroy 等待它。
- `BIT(2)=NEWKEY`：add_key 置位，install 时 `test_and_clear`。
- 链表节点：`list`（task+0x10 全量）、`read_list`（task+0x30）、`write_list`（task+0x40）、dead 复用 `list`。

`ovpn_task_process 0x100dc0`（已按指令级核对）：
1. **dead 链表**：删除三个链表节点；`netif_tx_stop_queue(txq0)`（置 txq state bit0）；置 `DYING`。
2. **readable 链表**：每 socket `ovpn_install_crypto` → 解锁 → `ovpn_free_old_cryptos`（RCU）→ `ovpn_socket_read(s, min(budget,10), &budget)` → 加锁；若返回 >0 且 read_list 为空则尾插回 readable 并置 WORK。
3. **writable 链表**：同上但调用 `ovpn_socket_write`。

### 4.3 新建（ADD）

`ovpn_socket_create 0x10371c`：
1. 分配 0x640 B socket，写 task/fd/add_flags/iv_proto，`peer_id=0xffffff`，`pid_cur=1`。
2. 分配两指针包装 `{ci, NULL}` 存 `+0x108`；`ci=ovpn_crypto_alloc(add, key_dir)`。
3. `timer_setup(lame_timer)`；初始化 encrypt/decrypt 工作队列（每队列 1024 项 ptr_ring + 每 CPU work item）与 tx/rx skb 环（1024）。
4. `alloc_workqueue("ovpn-%x", WQ_MEM_RECLAIM|WQ_HIGHPRI, 0, ++global)`。
5. `sockfd_lookup`；检查 `sk_user_data == NULL`；`ovpn_netdev_reg` 创建 netdev 并把实际名字拷回 add。
6. 尾插 task->sockets；`sk_user_data=s`；保存并替换 `sk_data_ready/sk_write_space`。
7. `header_len = ovpn_calc_header_len()`；置 ACTIVE；调一次 `ovpn_data_ready(sk)`。
8. 清零 `gateway/gateway6`，做路由查询填 `gateway/ifindex/gateway6`（见 5.7）。

### 4.4 重建密钥（ADD 已存在）

`ovpn_socket_add_key 0x103558`：新建 `ci`；若 `ci->rx.flags & ASYNC` 置 add->flags bit1；`synchronize_rcu`；加 task 锁把 `ci` 放到 `+0x100`（pending），置 NEWKEY，释放旧 pending。

`ovpn_install_crypto 0x100ce0`（在 task 处理 readable/writable 时调用）：
- `test_and_clear(NEWKEY)` 成功时：`mod_timer(lame_timer, jiffies+50)`；分配新包装 `{cur=new_pending, prev=old_wrapper->cur}`，替换 `+0x108`；保存旧包装到 `+0x110`；`pid_old=pid_cur; pid_cur=1; lame=true`。
- `ovpn_free_old_cryptos 0x100c28`：`synchronize_rcu()` 后释放旧包装的 `prev` 与包装本身（`cur` 已被新包装引用）。
- `ovpn_lame_timer 0x1011bc`：50 jiffies 后清 `lame`。lame 期间 dev_xmit 用旧密钥 `wrapper->prev` 与 `pid_old` 发送，之后只用新密钥。

### 4.5 删除（DEL / release）

`ovpn_socket_destroy 0x103c58`：`test_and_clear(ACTIVE)` 失败即返回；`netif_tx_stop_queue`；task 锁内摘除全部链表、恢复 sk 回调、把 socket 挂到 dead，`ovpn_task_wake`；自旋等待 `DYING`；`synchronize_rcu`；`cancel_work_sync` 每 CPU work、销毁 crypt queue 与 tx/rx 环；`sockfd_put`；`timer_delete`；释放 pending、包装 cur/prev、旧包装；`unregister_netdev`（`needs_free_netdev=true` 由网络栈释放 netdev）；`kfree(socket)`。

### 4.6 与官方 ppp 的绑定：会话 = fd/session id，**没有** PPP channel 直连

这是本轮需要明确的“ovpn session 如何挂到 PPP channel”的答案：

- 内核模块**不包含任何 PPP 头文件、不引用 PPP 单元/通道号**；每个 OVPN 会话在内核侧就是一个 `struct ovpn_socket` + 一个 `ovpn-out` netdev。
- 绑定键是 **会话 id = 传给 ADD 的已 connect UDP/TCP socket fd**：
  - ppp 在 `0x43c60` 只 `open("/dev/ovpn",2)` 一次，把 fd 存 session+0x1c，并 `ThinRunner::addSocket` 注册可读回调；
  - 每个 OVPN 会话自建 UDP socket，ADD 时把该 fd 放进 `add->fd`（ppp `0x4c310`：`local_16c = param_1[0xe]`）；内核 `sockfd_lookup` 后与 ppp **共享同一个 socket**（内核用 `kernel_sendmsg`/`__skb_recv_udp`，ppp 仍可 `sendto` 发控制包）；
  - DEL/CHANGEMSS/CHANGEIVPROTO/GIDLE 的第一个 u32 都是同一个 fd（ppp `0x49dac`/`0x484ec`/`0x48544`/`0x485c4` 均取 session+0x38）；
  - `/dev/ovpn` read 返回的 6 字节头里第一个 u32 也是该 fd，ppp 据此把内核事件**解复用到对应 OVPN 会话**（`0x101400`/`0x1005d0`）。
- 数据面与控制面分离：加密数据走每会话 netdev（ppp 通过 `/ip address`/路由使用）；控制/keepalive/断开通知走 `/dev/ovpn` 读事件与 ppp 直接 `sendto` UDP（`0x43ce8` ping、`0x43d58` disconnect）。因此 **PPP 的 channel/接口管理完全在 ppp 用户态**，内核只按 fd（session id）服务。
- ADD 结构**不含对端地址**：peer 的 IP/端口来自 socket 的 `connect()`（内核路由查询读 `sk_daddr/sk_dport`）；ADD 也**不含 MSS**：MSS 由 `OVPN_IOC_CHANGEMSS` 单独下发；`iv_proto` 既可在 ADD+0x140 初始给出，也可由 `OVPN_IOC_CHANGEIVPROTO` 更新。
- 证据：ppp `0x43c60`、`0x4c310`、`0x49dac`、`0x484ec`、`0x48544`、`0x485c4`、`0x43ce8`、`0x43d58`；内核 `0x1008ac`、`0x10371c`、`0x101400`、`0x1005d0`。

### 4.7 read(2) 语义（内核 → ppp）

`ovpn_rx 0x100b40`：mutex 下把 skb 尾插 task->rxq，`wake_up` readable。
`ovpn_read 0x1005d0`：mutex；取队首 skb；拷贝 `min(count, skb->len)`；短读时 `skb_pull` 后回插队首；`O_NONBLOCK` 返回 `-EAGAIN`；被信号打断返回 `-ERESTARTSYS`。
队列内容由 `FUN_00101400 0x101400` 构造：`[u32 session_id (fd)][u16 长度, 网络序][payload]`。
`ovpn_poll 0x1003d8`：队列非空返回 `POLLIN|POLLRDNORM`（0x41）。
错误/丢弃事件由 `FUN_00102570 0x102570` 生成零长度 6 字节通知 `{fd,0}`。

---

## 5. 数据面

### 5.1 接收

`ovpn_socket_read 0x102e80`：
- socket 类型非 `SOCK_STREAM`（UDP）：
  - `__skb_recv_udp(sk, flags, &off, &err)` 非阻塞取包（5.6 为 `(sk,0,1,&off,&err)`；6.18 四参数，源码用 `MSG_DONTWAIT`）。
  - 线性化失败/长度为 0 丢弃。
  - 首字节 opcode=`data[0]>>3`；不在 `{6,9}` 的控制包：加 6 字节头后交 `/dev/ovpn` read 队列。
  - 数据包：无 crypto 则丢；opcode 9 要求 len≥4，opcode 6 先 `skb_pull(1)`；写 skb cb（rx_key_id、opcode、state=1、sock），先入 rx 环（保持交付顺序），再入 decrypt ptr_ring 并调度每 CPU 解密 work。
- socket 类型 `SOCK_STREAM`（TCP）：3 字节帧头（2 B 长度网络序 + 1 B opcode）流解析，重组 skb 后走同一数据/控制分流（细节见待证 3）。
- 尾部 `ovpn_socket_drain_rx`：从 rx 环取 skb；state==1 则 `schedule_timeout_uninterruptible(1)` 等；state!=2 丢弃；state==2 交 `ovpn_dev_deliver`。

### 5.2 CBC 线格式（opcode 6）

```
[TCP 2B len]? [opcode 1/4B] [HMAC authsize] [IV ivsize] [pid 4B] [ciphertext + PKCS#7 pad]
```

- 填充：`pad = blocksize - ((len+4) & (blocksize-1))`，每字节写入 pad 值（REA `FUN_00101318`: `memset(ptr, pad, pad)`），因此末字节=pad 长度；接收端按末字节裁剪。
- IV：每 CPU 随机缓冲（每密钥初始化一次）——厂商行为，非每包随机（见待证 12）。
- pid：明文内 4 字节大端，加密。
- HMAC：通过 authenc 的 SG 技巧实现“物理在前、逻辑在后”：
  - `sg0 = [IV][pid][ciphertext]`，`sg1 = [front HMAC]`；
  - `aead_request.assoclen = ivsize`，`cryptlen = padded_len + 4`；
  - authenc 认证 AAD(IV)+crypt，并把 tag 写到 SG 流末尾 = 物理上的前端 HMAC 区。
- 已与 OpenVPN 2.4 `openvpn_encrypt_v1` 对照：其 `mac_out` 在 opcode 之后预留、HMAC 覆盖 `IV+ciphertext`（不含 opcode）、IV 为伪随机、pid 写入明文后加密——逐项一致。

### 5.3 GCM 线格式（opcode 9，或旧 opcode 6）

```
[TCP 2B len]? [opcode(+peerid) 1/4B] [pid 4B] [tag 16B] [ciphertext]
```

- nonce = `pid(be32) || ci->tx.salt[8]`（salt 来自密钥半区 +0x40）。
- AAD：
  - **P_DATA_V2**：`[4B opcode|peerid][4B pid]` = 8 B（`sg0 = pkt+0, len 8`），与 OpenVPN 2.4 的 `work[0..BLEN-tag]` 完全一致。
  - **P_DATA_V1**：厂商 `sg0 = pkt+uVar1, len 4`，即 **仅 pid**；OpenVPN 2.4 该路径 AAD 为 opcode+pid（5 B）。两者不一致；RouterOS 对 GCM 协商 IV_PROTO=2，因此实际互通走 V2 路径。该分支按厂商原样复现并列待证 1。
- tag 物理位置在 pid 之后、密文之前（与 OpenVPN 2.4 的 `buf_write_alloc(mac_len)` 顺序一致）。
- CBC 的 `ovpn_crypto_lookup 0x101160` 与 GCM 相同：先比 `wrapper->cur->rx.key_id`，不同再比 `wrapper->prev`。

### 5.4 发送与队列

- `ovpn_dev_xmit 0x104570`：txq 停止/会话未 ACTIVE/无 crypto → 丢；按 `header_len` 对齐 4 与 CBC 尾 pad 做 `skb_copy_expand`；线性化；MSS 钳制；`egress_qlen>100` 时 `netif_tx_stop_queue`；统计 tx_packets/bytes（明文长度）；`skb_scrub_packet(skb,true)`；在 `tx_lock` 下选密钥（lame 且有 prev → prev/pid_old，否则 cur/pid_cur）；GCM pid 回绕报错并置 error；否则写 cb（state=1、seq=pid++、tx_key_id=ci->rx.key_id）；`queue_tx` + `queue_encrypt`。
- tx 环/加密环均为 1024 项；加密 work 完成后置 state=2/3，并把 socket 挂 writable、唤醒 task。
- `ovpn_socket_write 0x102d24`：从 tx 环取 state=2 的 skb，`setup_tx`；`kernel_sendmsg`（单 iovec，等价厂商的双 iovec 但第二段恒空）；部分发送更新指针/长度；成功更新 `tx_idle_jiffies`；错误除 `-EAGAIN/-EINTR` 外丢弃并送零长度事件；弹出时递减 `egress_qlen`，低于 101 且 ACTIVE 时 `netif_tx_wake_queue`。

### 5.5 MSS 钳制（`change_mss 0x104294`）

仅处理 **IPv4/TCP**：非 0x0800、非 IPv4、有分片、非 TCP 直接返回；IHL/doff 合法性检查；遍历 TCP 选项找 MSS（kind 2 len 4），若现值大于 `socket->mss` 则改写；若无 MSS 且 `doff<15` 且 tailroom≥4，则 `skb_put(4)`、选项右移 4 B、插入 `02 04 <mss>`、doff++、IP tot_len+4。校验和：厂商用 `inet_proto_csum_replace4` 增量更新；恢复源码采用“清零后 `tcp_v4_check`/`ip_send_check` 全量重算”，线值等价（待证 8）。

### 5.6 交付到 netdev 与控制魔数（`FUN_001014e0 0x1014e0`）

- `netif_running` 检查；`DEV_STATS_INC(rx_packets)/ADD(rx_bytes, skb->len)`。
- 魔数（`.rodata`）：
  - `0x104c00` 16 B = `2a187bf3641eb4cb07ed2d0a981fc748` → **RouterOS ping**，解密后命中即丢；
  - `0x104c10` 17 B = `287f346bd4ef7a812d56b8d3afc5459c06` → **explicit disconnect**，解密后（UDP、len!=16）加 6 字节头转 `/dev/ovpn`。
  - ppp 侧证据：`0x43ce8` 用 `sendto(...,0x10)` 发送 ping（perror "send ping"）；`0x43d58` 用 `0x11` 发送 disconnect（"send occ explicit disconnect"）；`0x455c0` 比较同一 17 B 魔数并报 "explicit peer disconnect"；ppp `.data 0xa5804/0xa5814` 与模块常量逐字节相同（REA `search-bytes`）。
- tun：`skb->protocol = (首半字节==6) ? htons(ETH_P_IPV6) : htons(ETH_P_IP)`；`skb->dev=dev`；重置 network header；清校验和状态；`skb_scrub_packet(skb,false)`；MSS 钳制；`netif_rx`。
- tap：`eth_type_trans` 后同上。

### 5.7 路由输出（ADD 拷回）

- IPv4：`ip_route_output_ports()` 等价于厂商在 `struct sock` 私有 scratch（`sk+0x368`）构造 flowi4 后调用 `ip_route_output_flow`；若 `rt_gw4 != inet_daddr` 输出 `gateway`，否则输出 `dst.dev->ifindex`。
- IPv6：`ip6_route_output_flags()`；若 `rt6i_gateway != sk_v6_daddr` 输出 16 B `gateway6`；不输出 ifindex（与厂商一致）。
- 输出字段供 ppp 建 `GW=`/`GW6=`/`iface=` 日志与路由。

### 5.8 netdev 统计与 `0x89f0`

- 名字：`alloc_netdev_mqs(8, "", NET_NAME_UNKNOWN, ovpn_dev_init, 1, 1)`，随后 `strncpy(dev->name, add->name, 16)`；`netdev_priv = socket`。
- tun 默认：`type=ARPHRD_NONE(0xfffe)`、`mtu=1500`、`flags|=IFF_NOARP`、`addr_len=0`；tap 走 `ether_setup`。
- 公共：`needed_headroom=0x98(152)`、`needed_tailroom=0x20(32)`、`needs_free_netdev=true`；5.6 的 `NETIF_F_LLTX`（0x1000）在 6.18 已删除，源码省略。
- `ndo` 表（`.data 0x104c28`，厂商结构偏移与 vanilla 不同，按行为识别）：open/stop/start_xmit/set_mac_address/do_ioctl(0x89f0)/change_mtu。
- `ovpn_dev_ioctl 0x10410c`：命令 `0x89f0`，`ifreq->ifr_data` 指向 0x2c B 缓冲；输出四个 u32：`+0x04=rx_bytes, +0x0c=rx_packets, +0x18=tx_bytes, +0x20=tx_packets`（64 位统计取低 32 位）。ppp `0x6dc38` 的栈布局（`ifr_name[16]` + `ifr_data` 指向 `auStack_3c`，读取 `+0x24/+0x2c/+0x38/+0x40` 对应的四个 u32）逐项吻合。

---

## 6. 恢复源码树

### 6.1 manifest（`$R/ovpn/`，同时镜像到 Windows）

| 文件 | 字节 | sha256 | 内容 |
|---|---:|---|---|
| `ovpn.h` | 15402 | `105c2596f08176323a0c6d13a6cdda259f03b79220e4884ad979e82534fc71c0` | UAPI 结构/命令/枚举、ABI static_assert、内部 task/socket/crypto/queue 结构、跨文件原型 |
| `ovpn_main.c` | 1711 | `f8bca1496c4db410a4930fc755301b7f05928fefdfc4261a4d1d41055ee92715` | miscdevice(minor 251)/fops/init/exit |
| `ovpn_file.c` | 6398 | `f74fa1defb8c24bc0aaac8401c5cbb35165bffc254f71df6b31ec068db73989b` | open/release/read/poll/5 ioctl |
| `ovpn_task.c` | 4729 | `26fcbe49c64963f4f8ef6bdc434c2ac09570c271dfd21f0f234edf7049bfd9c9` | task 初始化/kthread/4 链表/dead 握手 |
| `ovpn_socket.c` | 25408 | `6afdae0ebeb420be4fe9d729d8e5a36ac9141e2040599a432b539a668b524163` | 会话创建/销毁/加钥/IVPROTO/MSS/回调/队列/收发路由 |
| `ovpn_crypto.c` | 22110 | `dc00f8cc0238b87f218cdbbde2a5cd42a39e861e17474abf4b29cec91ba2f890` | 密钥上下文/authenc 与 GCM/CBC 组包/解密/两代安装 |
| `ovpn_netdev.c` | 13699 | `6bcd86986d769f60fd0d4ca1bba3cf76e23c4e214bc0c228b364eaf96b6bd58f` | netdev ops/xmit/统计 ioctl/MSS/交付/魔数 |
| `Kbuild` | 362 | `8c4172a46e5971a454c84bc2a2543326132a86f11266aa870a0e18e76994ab73` | `obj-m += ovpn.o`，`ovpn-y` 六个对象 |
| `Makefile` | 613 | `89cb4368b0c0a40f2941f30a5d5c09cd808b3faaaeb79ffcbd6a7d4aa4f23439` | out-of-tree `KDIR/M=` |
| `tools/ovpn_selftest.c` | 10867 | `6d097915be222ea3758d62aa0b0b7aa0cdb8017712275cd2677e060cc2f67fdf` | QEMU 用户态驱动（第 9 节） |

源码与 REA 的对应：每个文件头部列出所依据的函数地址；实现中保留厂商偏移注释（task/socket/crypto dir）以便逐字段回溯。

### 6.2 源码级实现选择（相对厂商的等价替换，均在第 7 节展开）

- `fget + SOCK_INODE` → `sockfd_lookup/sockfd_put`（内核已导出，保留 fd 引用语义）。
- 自研 ring（`0x1011c4/0x1011e4/0x101270`）→ 内核 `ptr_ring`（同一算法、同一 1024 深度）；tx/rx 保序环 → 带上限的 `sk_buff_head`。
- 手写 `work_struct` 初始化 → 每 CPU `INIT_WORK` + `queue_work_on`。
- 厂商在 `struct sock` 私有的 flowi4 scratch（`sk+0x368`）→ 标准 `ip_route_output_ports()`/`ip6_route_output_flags()`。
- 厂商 `dev->stats` 直接递增 → 6.18 `DEV_STATS_INC/ADD/READ`（atomic_long）。
- 厂商 `ndo_do_ioctl` → 6.18 `ndo_siocdevprivate`（ifr_data 由核心传入）。
- 厂商 crypto 请求手工分配 → `aead_request_alloc()` + `crypto_wait_req()`。

### 6.3 只读语法检查

命令（服务器，写 `/tmp`，不触碰内核树、不产生 `.o`）：

```
gcc -fsyntax-only -D__KERNEL__ -DMODULE -DKBUILD_MODNAME="ovpn" \
  -include <K>/include/linux/kconfig.h -include <K>/include/generated/autoconf.h \
  -I<K>/include -I<K>/arch/arm64/include -I<K>/arch/arm64/include/generated \
  -I<K>/include/generated -I<K>/arch/arm64/include/uapi \
  -I<K>/arch/arm64/include/generated/uapi -I<K>/include/generated/uapi \
  -I<K>/include/uapi -I. <file>
```

`<K>=ros-kernel/linux-6.18.60-realdev`；六个 C 文件均无 error（唯一被过滤的是宿主 glibc 与内核 `struct stat64` 的重复定义，属 x86 宿主伪差异）。这证明 6.18 头文件下的类型/字段/函数名可用，但它**不是构建**。

---

## 7. 5.6.3 → 6.18.60 API/结构漂移替换

| 5.6.3 用法 | 6.18 替换 | 依据 |
|---|---|---|
| `kzfree` | `kfree_sensitive` | 漂移表；6.18 `include/linux/slab.h:510` |
| `init_timer_key`/`del_timer` | `timer_setup`/`timer_delete` | 漂移表；6.18 `include/linux/timer.h:167` |
| `netif_rx_ni` | `netif_rx` | 漂移表；6.18 `net/core/dev.c:5907` |
| `__skb_recv_udp(sk,flags,noblock,&off,&err)` | `__skb_recv_udp(sk,flags,&off,&err)` + `MSG_DONTWAIT` | 6.18 `include/net/udp.h:404` |
| `ndo_do_ioctl`（netdev 0x89f0） | `ndo_siocdevprivate(dev,ifr,data,cmd)` | 6.18 `include/linux/netdevice.h:1449` |
| `fget`+`S_IFSOCK`+`inode-0x80` | `sockfd_lookup/sockfd_put` | 6.18 `net/socket.c:552` 导出 |
| `dev->stats.rx_packets++` 等 | `DEV_STATS_INC/ADD/READ` | 6.18 `include/linux/netdevice.h:5688` |
| `NETIF_F_LLTX`(0x1000) | 6.18 已删除该 feature；省略（本驱动本就无全局 tx 锁） | 6.18 `netdev_features.h` 无 LLTX |
| `flowi4_tos`/`flowi4` scratch | `ip_route_output_ports()`（内部做 dscp 转换） | 6.18 `include/net/route.h:201` |
| `rt->rt_gateway` | `rt->rt_gw4`（6.18 rtable union） | 6.18 `include/net/route.h:71` |
| `TCPOPT_MAXSEG/TCPOLEN_MAXSEG` | `TCPOPT_MSS` + 本地 `OVPN_TCPOLEN_MSS=4` | 6.18 `include/net/tcp.h:209` |
| 厂商 `crypto_aead` 内部布局（`crypto_destroy_tfm(tfm,tfm+0x80)`） | `crypto_free_aead()`；`crypto_aead_driver_name()` | 6.18 `include/crypto/aead.h:211` |
| 厂商 `tfm->authsize` 初始化语义 | `crypto_aead_authsize()`（authenc maxauthsize=digest） | 6.18 `crypto/aead.c:125`、`crypto/authenc.c:414` |
| `struct sock` 内 flowi4 scratch | 标准 flowi4/flowi6 局部变量 | 6.18 无该私有字段（GPL 7.25.1 patch 亦无 sock.h 变更） |
| 厂商 `from_timer` | `container_of` | 漂移表 |
| 厂商无 `MODULE_LICENSE` | 恢复源码声明 `GPL` | crypto_aead_* 为 EXPORT_SYMBOL_GPL；否则 6.18 loader 拒绝 |

---

## 8. 构建计划（内核 #147，待 macsec 波次释放内核树）

### 8.1 依赖与配置（只读核对 #142 基线）

`ros-kernel/linux-6.18.60-realdev/.config` 现状：

| 符号 | 值 | 对 ovpn 的意义 |
|---|---|---|
| `CONFIG_CRYPTO_AEAD/AES/GCM/CBC/AUTHENC/HMAC` | `=y` | CBC/GCM 主路径满足 |
| `CONFIG_CRYPTO_SHA256/SHA512` | `=y` | 板级门使用 sha256 |
| `CONFIG_CRYPTO_SHA1` | `=m` | 若使用 sha1 需确保 `sha1.ko` 可加载 |
| `CONFIG_CRYPTO_MD5` | **未设置** | MD5 认证不可用；如未来需要须 `=m/y` 并重建 |
| `CONFIG_CRYPTO_BLOWFISH` | `=y` | blowfish-cbc 可用 |
| `CONFIG_CRYPTO_NULL` | `=y` | QEMU selftest 的 cipher/auth none 可用 |
| `CONFIG_MODULES/MODULE_UNLOAD` | `=y` | 可加载/卸载 |
| `CONFIG_NET/INET/IPV6` | `=y` | — |

**无需** `CONFIG_OVPN`（保持 unset）；**无需** `CONFIG_MACSEC`（属并行波次）；不改内核树 Kconfig/Makefile。

### 8.2 构建步骤

```
# 仅在内核树释放后执行；先备份 Module.symvers（单模块 modpost 会改写）
cp <K>/Module.symvers /tmp/Module.symvers.bak
make -C <K> M=$R/ovpn modules
cp /tmp/Module.symvers.bak <K>/Module.symvers
# 校验
modinfo $R/ovpn/ovpn.ko        # vermagic 必须为 6.18.60
sha256sum $R/ovpn/ovpn.ko
```

安装目标（官方 ppp 的 `libumsg insmod("misc/ovpn.ko")` 解析为 `/lib/modules/<release>/misc/ovpn.ko`）：

```
/lib/modules/6.18.60/misc/ovpn.ko
```

initrd 中保留 5.6.3 官方 `ros/bndl/ppp/lib/modules/5.6.3/misc/ovpn.ko` 作参考；vermagic 不匹配且 `MODULE_FORCE_LOAD` 未开，不会误载。

### 8.3 构建门（未执行，交付给集成波次）

- `modinfo`：name=ovpn、vermagic=6.18.60、无 depends。
- `nm -u`：仅允许内核导出符号；不得出现 `packet_hook`/`switch` 等冻结模块符号（本模块无此依赖）。
- `dmesg`：加载后无 WARN/BUG；`ls -l /dev/ovpn` 为 10:251。
- 卸载：`rmmod ovpn` 干净（无残留 workqueue/timer）。

---

## 9. QEMU 验证设计（S-5：先 QEMU，后上板）

### 9.1 目标与拓扑

在 QEMU guest（内核 #147 + 恢复的 `ovpn.ko`）内，用 `tools/ovpn_selftest.c` 的**纯本地环回**拓扑验证 UAPI 与数据面管线；再用官方 ppp + 宿主 OpenVPN 2.4.7 服务端验证真实加密互通。二者均不依赖板卡。

### 9.2 阶段 A：最小用户态驱动（selftest）

selftest 使用 cipher=none(0x80)/auth=none(0x04)，即 `authenc(digest_null,ecb(cipher_null))`，线格式退化为 `[V2 头][pid][明文]`，可在无 crypto 库的情况下逐字节核对。

运行前提：guest root（CAP_SYS_ADMIN/CAP_NET_RAW）、`/dev/ovpn` 存在、`CONFIG_CRYPTO_NULL=y`。

```
cc -O2 -static -o /tmp/ovpn_selftest tools/ovpn_selftest.c
/tmp/ovpn_selftest
```

判据（输出 `PASS`，最终 `RESULT PASS`）：

1. `open /dev/ovpn` 成功；ADD 返回 0，打印 `name=ovpnstNN gateway=... ifindex=...`，`if_nametoindex(name)>0`（对应 REA `ovpn_netdev_reg 0x104960`、`ovpn_route_output`）。
2. AF_PACKET 注入 IPv4/UDP 帧 → peer UDP 收到；首字节 opcode=9、keyid=0、pid 大端，payload 在偏移 8 处逐字节一致（CBC+cipher_null：`0x102770`/`0x101318`）。
3. peer 发送构造的 P_DATA_V2：`[09|keyid][peerid 3B][pid 4B][明文]`；`0x89f0` 统计 `rx_packets` +1、`rx_bytes` +10（`0x1016ec`/`0x1014e0`/`0x10410c`）。
4. peer 发送 opcode 5 控制包；`poll(/dev/ovpn)=POLLIN`；`read()` 返回 `[u32 fd][u16 64][64 B]`，总长 70（`0x1005d0`/`0x101400`）。
5. CHANGEMSS/CHANGEIVPROTO/GIDLE 均返回 0；GIDLE 输出非负 centisecond 值（`0x1008ac`）。
6. DEL 返回 0；200 ms 后 `if_nametoindex(name)==0`（`0x103c58`、`0x104a40`）。
7. 全过程 `dmesg` 无 WARN/BUG/“no socket”/“queue is full”。

若 AF_PACKET 对 `ARPHRD_NONE` 拒绝发送，备选：`/ip address add 10.99.0.1/24 interface=<dev>` + `ip route add 10.99.0.2/32 dev <dev>` 后由 UDP send 触发 `ndo_start_xmit`，判据相同（多一次 ARP/邻居解析，需允许）。
若 `authenc(digest_null,ecb(cipher_null))` 在该内核不可用（ADD 失败），记录为环境缺口并直接进入阶段 B；不得以降级断言代替。

### 9.3 阶段 B：官方 ppp + OpenVPN 2.4.7 真实加密互通

- 宿主/QEMU 外网侧运行 OpenVPN 2.4.7 服务端（UDP 1194，tun 192.168.99.1/24，easy-rsa CA/server/client，`auth SHA256`）。
- guest 内用官方 RouterOS ppp：
  ```
  /tool fetch url="http://<host>/ca.crt" dst-path=ca.crt
  /tool fetch url="http://<host>/client.crt" dst-path=client.crt
  /tool fetch url="http://<host>/client.key" dst-path=client.key
  /certificate import file-name=ca.crt passphrase=""
  /certificate import file-name=client.crt passphrase=""
  /certificate import file-name=client.key passphrase=""
  /interface ovpn-client add name=s11oc connect-to=<host> port=1194 mode=ip user=s11u password=<一次性> certificate=client.crt_0 auth=sha256 verify-server-certificate=yes
  /ip address add address=192.168.99.2/24 interface=s11oc
  /ping 192.168.99.1 count=5
  /interface ovpn-client monitor [find name=s11oc] once
  ```
- 判据：
  - ppp 日志/`/interface ovpn-client print detail` 显示连接建立；dmesg 中 ovpn create 无错误；
  - 双向 ICMP 5/5；宿主 `tcpdump -i any udp port 1194` 只见密文，`tun0` 见明文 ICMP；
  - `0x89f0` 计数（经 monitor 显示）随流量增长；
  - `GIDLE` 在空闲期递增、有流量时不增；
  - 清理后 netdev/地址/会话消失，服务端记录断开。
- 该阶段覆盖 CBC（如选 aes256-cbc）与 GCM（aes256-gcm）两种 cipher；V1+GCM 不做门（待证 1）。

---

## 10. 板级验收门（ovpn×3，真实数据流）

拓扑与前置沿用研究 §7.2：board `ether3`(192.168.70.1) ↔ OpenWrt peer `eth4`(192.168.70.2)，peer 跑 OpenVPN 2.4.7 服务端（UDP 1194），隧道 192.168.99.0/24；peer 防火墙临时放行 UDP 1194（记录为测试仪器变更）。

| 门 | 动作 | 真实数据流判据 |
|---|---|---|
| `TC-INTERFACE-OVPN-CLIENT` | 导入 CA/client 证书；`/interface ovpn-client add ... connect-to=192.168.70.2`；加隧道地址 | 建链；双向 ICMP 5/5；`ovpn-outN` 的 rx/tx 计数增长；peer `tcpdump` 密文/明文对照 |
| `TC-INTERFACE-OVPN-CLIENT-IMPORT-OVPN-CONFIGURATION` | peer 生成 `.ovpn`（remote/ca/cert/key），`import-ovpn-configuration file-name=client.ovpn` 后建链 | 导入生成等价 client；同上数据流与计数 |
| `TC-INTERFACE-OVPN-CLIENT-MONITOR` | 活会话执行 `monitor [find] once` | 输出连接状态/用户/字节数；无挂起；计数与流量一致 |

CLI 序列、清理步骤与 peer 证据要求见研究 §7.2（本报告不再重复；执行时以本报告第 3 节字段语义解释 monitor/计数来源）。板级执行前必须先在 QEMU 阶段 A/B 通过（S-5）。

---

## 附录 A：REA 引用索引

模块语料根：`work/pseudocode/bndl__ppp__lib__modules__5.6.3__misc__ovpn/`（`decompile-index.json` target_sha256 `e5d94a…`；下列路径相对该根）。
ppp 语料根：`work/pseudocode_user/bndl__ppp__nova__bin__ppp/`。

| 地址 | 名称/作用 | 语料路径 |
|---|---|---|
| 0x100388–0x1003d0 | 原子/位操作内联辅助（ExclusiveMonitor） | `functions/0x100388.c` … `functions/0x1003d0.c` |
| 0x1003d8 | ovpn_poll | `functions/0x1003d8.c` |
| 0x100444 | ovpn_frelease | `functions/0x100444.c` |
| 0x100480 | ovpn_fopen（CAP_SYS_ADMIN、task、kthread） | `functions/0x100480.c` |
| 0x100570 / 0x10081c | copy_to_user / copy_from_user 包装 | `functions/0x100570.c`、`functions/0x10081c.c` |
| 0x1005d0 | ovpn_read（短读回插） | `functions/0x1005d0.c` |
| 0x100780 | ovpn_thread | `functions/0x100780.c` |
| 0x1008ac | ovpn_fioctl（5 条命令） | `functions/0x1008ac.c` |
| 0x100b40 | ovpn_rx（任务 rx 队列） | `functions/0x100b40.c` |
| 0x100ce0 | 安装 pending crypto（两代包装） | `functions/0x100ce0.c` |
| 0x100dc0 | ovpn_task_process（dead/readable/writable） | `functions/0x100dc0.c` |
| 0x100fdc | ovpn_task_init | `functions/0x100fdc.c` |
| 0x100fa8 | ovpn_task_findsocket | `functions/0x100fa8.c` |
| 0x101068 | ovpn_task_cleanup | `functions/0x101068.c` |
| 0x101160 | 按 key_id 选择密钥上下文 | `functions/0x101160.c` |
| 0x101180 | auth 选择子 → 摘要长度 | `functions/0x101180.c` |
| 0x1011bc | ovpn_lame_timer（清 +0x11c） | `functions/0x1011bc.c` |
| 0x1011c4/0x1011e4/0x101248/0x101270/0x1012c4/0x1012ec | 自研 ring 生产/消费/清理 | `functions/0x1011c4.c` 等 |
| 0x101318 | 预留 header / PKCS#7 填充 | `functions/0x101318.c` |
| 0x101400 | 加 `[fd][len]` 6 字节头 | `functions/0x101400.c` |
| 0x1014e0 | 解密后交付 netdev / 魔数 | `functions/0x1014e0.c` |
| 0x101678 | scatterlist 填页辅助 | `functions/0x101678.c` |
| 0x1016ec | 解密（process_rx） | `functions/0x1016ec.c` |
| 0x101a60 | 单方向 crypto_alloc/setkey/setauthsize | `functions/0x101a60.c` |
| 0x101e10 | crypto_transform 请求包装 | `functions/0x101e10.c` |
| 0x101f60 | skb 环初始化 | `functions/0x101f60.c` |
| 0x101fb8 | 密钥上下文（RX/TX + 每 CPU IV） | `functions/0x101fb8.c` |
| 0x102110 | task 唤醒 | `functions/0x102110.c` |
| 0x102210 | ovpn_decrypt_worker | `functions/0x102210.c` |
| 0x102280 / 0x102300 | write_space / data_ready 回调 | `functions/0x102280.c`、`functions/0x102300.c` |
| 0x1023d4 | kernel_sendmsg 发送 pending | `functions/0x1023d4.c` |
| 0x102540 | P_DATA_V2 头构造 | `functions/0x102540.c` |
| 0x102570 | 零长度事件 skb | `functions/0x102570.c` |
| 0x1025c8 | crypt queue 初始化（ptr_ring+每 CPU work） | `functions/0x1025c8.c` |
| 0x1026d8 / 0x102720 | GCM / CBC data header 长度 | `functions/0x1026d8.c`、`functions/0x102720.c` |
| 0x102770 | xmit_prep_cbc | `functions/0x102770.c` |
| 0x102998 | xmit_prep_gcm | `functions/0x102998.c` |
| 0x102ba8 | ovpn_encrypt_worker | `functions/0x102ba8.c` |
| 0x102c7c | ovpn_set_iv_proto | `functions/0x102c7c.c` |
| 0x102cf8 | setup_tx | `functions/0x102cf8.c` |
| 0x102d24 | ovpn_socket_write | `functions/0x102d24.c` |
| 0x102e80 | ovpn_socket_read（UDP/TCP） | `functions/0x102e80.c` |
| 0x1034a8 | 释放 cryptos | `functions/0x1034a8.c` |
| 0x103558 | ovpn_socket_add_key | `functions/0x103558.c` |
| 0x1035e0 | queue_encrypt | `functions/0x1035e0.c` |
| 0x1036a0 | queue_tx | `functions/0x1036a0.c` |
| 0x1036e0 | egress_queue_full（>100） | `functions/0x1036e0.c` |
| 0x10371c | ovpn_socket_create | `functions/0x10371c.c` |
| 0x103c58 | ovpn_socket_destroy（含 0x103e8c 尾部） | `functions/0x103c58.c`、`functions/0x103e8c.c` |
| 0x103fd8 | ovpn_dev_changemtu（68..4096） | `functions/0x103fd8.c` |
| 0x103ff8 | ovpn_dev_init（netdev_ops） | `functions/0x103ff8.c` |
| 0x1040d8 | ovpn_dev_set_mac_address | `functions/0x1040d8.c` |
| 0x10410c | ovpn_dev_ioctl（0x89f0 统计） | `functions/0x10410c.c` |
| 0x104240 / 0x104274 | open/stop（txq bit0） | `functions/0x104240.c`、`functions/0x104274.c` |
| 0x104294 | change_mss | `functions/0x104294.c` |
| 0x104570 | ovpn_dev_xmit | `functions/0x104570.c` |
| 0x104960 | ovpn_netdev_reg | `functions/0x104960.c` |
| 0x104a40 | ovpn_netdev_free | `functions/0x104a40.c` |
| 0x105950 / 0x105990 | init_module / cleanup_module | `functions/0x105950.c`、`functions/0x105990.c` |
| ppp 0x43c60 | open `/dev/ovpn` + ThinRunner::addSocket | `.../bndl__ppp__nova__bin__ppp/functions/0x43c60.c` |
| ppp 0x4c310 | ADD 0x144 栈布局与密钥扩展 | `.../functions/0x4c310.c` |
| ppp 0x49dac / 0x484ec / 0x48544 / 0x485c4 | DEL / CHANGEMSS / CHANGEIVPROTO / GIDLE | `.../functions/0x49dac.c` 等 |
| ppp 0x6dc38 | netdev 0x89f0 ifreq 统计读取 | `.../functions/0x6dc38.c` |
| ppp 0x43ce8 / 0x43d58 / 0x455c0 | ping / disconnect 发送与识别 | `.../functions/0x43ce8.c`、`0x43d58.c`、`0x455c0.c` |

静态数据（`rea read-bytes`）：

| 地址 | 内容 |
|---|---|
| 0x104ab0 | miscdevice：minor=0xfb，name=0x104ecc("ovpn")，fops=0x104b00 |
| 0x104b00 | file_operations（owner/read/poll/ioctl/open/release） |
| 0x104c28 | netdev_ops（open/stop/xmit/set_mac/ioctl/changemtu） |
| 0x104c00 / 0x104c10 | ping 16 B / disconnect 17 B 魔数 |
| 0x10590f | netdev 名字格式字面量（空串；实际名来自 ADD+0x20） |

---

## 11. 待证（Explicit Unknowns）

| # | 待证项 | 影响 | 验证方式 |
|---:|---|---|---|
| 1 | **V1+GCM AAD**：厂商 `0x102998` 对 P_DATA_V1 用 4 B（仅 pid）AAD，OpenVPN 2.4 为 opcode+pid（5 B）。V2 路径完全一致 | 仅影响旧 P_DATA_V1+GCM；RouterOS 协商 IV_PROTO=2 时不触发 | QEMU 强制 V1+GCM 与 OpenVPN 2.4 对打；或确认 ppp 永不发 iv_proto=0 的 GCM |
| 2 | TCP 流解析器：厂商 `0x102e80` 的 `+0x80/0x88/0x90/0x94` 状态值/半包处理未逐指令复现；恢复源码为等价清晰实现 | TCP 模式（`proto=tcp`）建链 | QEMU 以 `proto tcp` 建链 + 大包/半包注入；必要时再 REA 细化 |
| 3 | 异步 crypto 重试触发集：厂商用 `crypto_alg` 内部指针判断 qca_crypto/qcrypto/eip93/safexcel；恢复源码用 `crypto_aead_driver_name()` 字符串判断 | EN7581 上通常不触发 | 平台 `/proc/crypto` 核对；如触发以 QEMU/板级验证 |
| 4 | misc minor=251 为厂商固定值；若 #147 initrd 中已有其他 misc 设备占用 251，`misc_register` 会失败 | 模块加载 | QEMU 上电核对 `/proc/misc`；必要时改 `MISC_DYNAMIC_MINOR`（路径不变，ppp 只按路径打开） |
| 5 | netdev 字段推断：`dev+0x218=0x80`→`IFF_NOARP`、`dev+0x494=1`→`needs_free_netdev`、`0x242/0x244`→needed_headroom/tailroom=152/32 | tun/tap 行为、netdev 释放 | QEMU `ip -d link`、`/sys/class/net/<dev>/` 与卸载后内存检查 |
| 6 | 厂商 IPv4 路由 flowi4 写在 `struct sock` 私有 scratch（`sk+0x368`，7.26beta7 内核私有补丁）；6.18 无此字段 | 路由输出（gateway/ifindex） | QEMU 对比 ppp `GW=/iface=` 输出与 `ip route get`；板级复核 |
| 7 | `ovpn_dev_ioctl` 统计为 64 位计数低 32 位；超 4 GiB 回绕 | monitor 计数 | 长流量测试；如需要改为 `rtnl_link_stats64`（会改变 UAPI，不建议） |
| 8 | MSS 校验和：厂商增量 `inet_proto_csum_replace4`，恢复源码全量重算；线值应等价 | TCP over tunnel 校验 | QEMU `tcpdump -v` 校验和 + 大 MSS 选项插入用例 |
| 9 | 每 CPU CBC IV 缓冲在密钥生命周期内复用（非每包随机） | 安全性（非功能）；与厂商一致 | 代码审查；如需修复须评估与官方行为偏差 |
| 10 | 两代密钥包装的 RCU/worker 竞态：厂商依靠两代保留 + `synchronize_rcu`；恢复源码同构但未持有 RCU read 区 | 极端重配下 UAF 风险 | KASAN/Lockdep QEMU 压测（rekey 风暴） |
| 11 | dead 链表握手的等待时长与调度语义（`schedule_timeout_uninterruptible(1)`）在 6.18 的等价性 | DEL/release 时延 | QEMU DEL 压测 + 断点/耗时统计 |
| 12 | `ADD+0x16/+0x17` 的 ppp 来源：`key_id` 来自 key ctx `+0x10`，`key_dir` 来自 session `param_1[0x35]`；OpenVPN key-direction 语义 | 双向密钥方向 | 用 ppp 源码/日志核对；板级双向流量 |
| 13 | `ovpn_netdev_reg` 名字格式字面量为空串（`.rodata 0x10590f` 为 NUL），实际名字完全来自 ADD+0x20 | 设备命名 | QEMU 验证 `ppp-o%x` 名字；若 ADD 名为空则 register 失败（与厂商一致） |
| 14 | 厂商控制魔数（ping/disconnect）在 OpenVPN 2.4 对端场景中的触发条件（由 peer 侧实现决定） | 仅影响 RouterOS 专有 keepalive/断开优化 | peer 侧 RouterOS 对打；OpenVPN 2.4 对端不会发送这些魔数 |
| 15 | `GIDLE` 单位/更新点：`/100` 在 HZ=100/250/1000 下对应的真实时间 | monitor 空闲显示 | QEMU 计时核对；本内核 HZ 见 .config |

---

## 12. 验收记录声明

- 本报告所有内核行为结论均可追溯到官方 `ovpn.ko` 的 REA 函数地址与语料文件（`work/pseudocode/bndl__ppp__lib__modules__5.6.3__misc__ovpn/functions/`），用户态契约可追溯到 ppp REA 语料与官方二进制数据。
- 线格式结论额外与 OpenVPN 2.4 `crypto.c` 对照，但厂商特有偏差（V1+GCM AAD、CBC IV 复用等）如实保留并列待证，未按“上游应该如此”改写厂商行为。
- 恢复源码为行为等价重建，不是原始源码；所有不确定点均以 `待证` 标注，未以猜测填充。
- 本轮**未构建、未上板、未 flock、未 git push**；对 6.18 只做了 `/tmp` 下的只读 `-fsyntax-only` 检查。
- 本报告与 `SHA256SUMS` 一并交付，哈希自校验通过。
